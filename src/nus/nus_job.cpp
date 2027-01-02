/*
 * Derived from NUSspli (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_job.h"

#include "nus_crypto.h"
#include "nus_install.h"
#include "nus_net.h"
#include "nus_system.h"
#include "nus_ticket.h"
#include "nus_tmd.h"
#include "sdfs.h"

#include "config.h"

#include <coreinit/filesystem.h>
#include <coreinit/systeminfo.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------------------
// State (one job at a time, like NUSspli's single download screen)
// ---------------------------------------------------------------------------
static OSThread s_thread __attribute__((aligned(16)));
static uint8_t s_stack[0x10000] __attribute__((aligned(16)));
static SdSession s_sd;

static NusJobRequest s_req;
static volatile int s_running = 0;   // a job thread exists
static volatile int s_cancel = 0;    // cancel requested
static volatile int s_closing = 0;   // the eShop is shutting its sockets down
static volatile uint32_t s_sysAtMs = 0; // OSTicksToMilliseconds(OSGetTime()) at NUS_SYSTEM start, 0 = not in it
static volatile int s_sysTimedOut = 0;  // the NUS_SYSTEM wait passed NUS_SYSTEM_LIMIT_MS (sticky)
static volatile int s_homeLocked = 0;   // this job disabled the HOME button menu (system job only)
static volatile uint32_t s_homeAtMs = 0; // OSTicksToMilliseconds(OSGetTime()) at the HOME lock, 0 = unlocked
static NusStatus s_st;               // written by the job thread, read by the server

// ---------------------------------------------------------------------------
// HOME button lock while the Download Management handoff runs
// ---------------------------------------------------------------------------
// The store shows "Adding to Download Management..." while job_system() registers the title
// with nn::nim. Pressing HOME then sends the eShop applet to the background and the handoff
// does not finish (the title never reaches Download Management). Disable the HOME button menu
// for exactly this job: from nus_job_start() (/nus/system) until the handoff ends (NUS_DONE,
// NUS_ERROR, cancel), the 60 s NUS_SYSTEM timeout or the watchdog. Downloading and installing
// in Download Management, and every other page, leave HOME enabled.
static void home_lock_set(int lock) {
    if (lock) {
        if (__sync_lock_test_and_set(&s_homeLocked, 1)) return;
        s_homeAtMs = (uint32_t) OSTicksToMilliseconds(OSGetTime());
        OSEnableHomeButtonMenu(FALSE);
        diag("nus-job: HOME button menu locked (adding to Download Management)");
    } else {
        if (!__sync_lock_test_and_set(&s_homeLocked, 0)) return;
        s_homeAtMs = 0;
        OSEnableHomeButtonMenu(TRUE);
        diag("nus-job: HOME button menu unlocked");
    }
}

// Keeps the HOME lock from outliving the handoff: clears it when the job ended, when the
// NUS_SYSTEM wait passed its limit, or when the whole job passed NUS_HOME_LIMIT_MS (a hang
// before NUS_SYSTEM). Called by nus_job_status() and by the server loop (nus_job_watchdog()).
static void home_lock_check(void) {
    if (!s_homeLocked) return;
    NusState state = s_st.state;
    if (!s_running || state == NUS_IDLE || state == NUS_DONE || state == NUS_ERROR || state == NUS_CANCELLED) {
        home_lock_set(0);
        return;
    }
    uint32_t now = (uint32_t) OSTicksToMilliseconds(OSGetTime());
    if (state == NUS_SYSTEM && !s_sysTimedOut && s_sysAtMs && (uint32_t) (now - s_sysAtMs) > NUS_SYSTEM_LIMIT_MS)
        s_sysTimedOut = 1;
    if (s_sysTimedOut || (s_homeAtMs && (uint32_t) (now - s_homeAtMs) > NUS_HOME_LIMIT_MS)) home_lock_set(0);
}

// title.tmd is a few KB for retail titles (0x0B04 + 0x30 per content + 0x700 certificates).
// 64 KB covers >1000 contents without a heap allocation in the eShop process.
static uint8_t s_tmd[0x10000] __attribute__((aligned(0x40)));
static uint32_t s_tmd_len = 0;
static uint8_t s_cetk[0x2000] __attribute__((aligned(0x40)));
// NUSspli getDefaultCert(): the XS certificate of the OS title, used when a generated ticket has
// no certificate chain of its own (the cetk 404 case). 0x300 bytes at cetk offset 0x350.
static uint8_t s_default_xs[sizeof(NusOtherCert)] __attribute__((aligned(0x40)));
static bool s_have_default_xs = false;

// Ticket built in memory for a Download Management handoff (0x2B8, 0x350 for DLC).
static uint8_t s_sysTik[0x400] __attribute__((aligned(0x40)));

static bool keep_going(void *) { return s_cancel == 0 && s_closing == 0; }

// Writes the dialog note (title, version, time, error token, text) to
// wiiu/wiiu-eshop/wiiu-eshop-note.txt and copies the diag text to wiiu/wiiu-eshop/wiiu-eshop-diag.txt,
// when logging is on and the job's SD session is open (the note is
// at most 512 bytes, the diag text at most 0x1800, the session buffer 0x2000; see
// diag_snapshot() in sdfs.cpp). Called at every job failure, so the note and the diag lines are
// on the SD card before the store gets the result. Without this the note existed only in the dialog and in the memory log that the
// Wii U Menu writes when it gets the screen back; console runs 3, 4 and 6 ended before that and
// had no new diag file. The time line shows how old the note is (a failure before the SD
// session opens leaves the note of an older run in place).
static void save_note_diag(const char *errTok, const char *msg) {
    if (!s_sd.open || !g_cfg.logging) return;
    char tid_s[17];
    nus_format_tid(s_st.tid, tid_s);
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    char note[512];
    int n = snprintf(note, sizeof(note), "tid: %s\nver: %u\ntime: %02d:%02d:%02d\nerr: %s\nmsg: %s\n", tid_s,
                     (unsigned) s_st.version, ct.tm_hour, ct.tm_min, ct.tm_sec,
                     errTok && errTok[0] ? errTok : "(none)", msg && msg[0] ? msg : "(no note)");
    bool saved = false;
    if (n > 0 && n < (int) sizeof(note)) {
        sd_mkdirs(s_sd, "wiiu/wiiu-eshop");
        saved = sd_write_small(s_sd, WIIUESHOP_NOTE_SD_REL, note, n);
    }
    diag("nus-system: note written to %s: %s", WIIUESHOP_NOTE_SD_REL, saved ? "yes" : "no");
    if (!diag_snapshot(s_sd)) diag("nus-system: diag copy to %s failed", WIIUESHOP_DIAG_SD_REL);
    // Second copy for this job: the next eShop session resets the diag text (diag_reset()), and
    // its own lines then replace wiiu/wiiu-eshop/wiiu-eshop-diag.txt (run 17: the next session's remove
    // attempt overwrote the diag text of the successful handoff).
    if (!diag_snapshot_to(s_sd, WIIUESHOP_DIAG_JOB_SD_REL)) diag("nus-system: diag copy to %s failed", WIIUESHOP_DIAG_JOB_SD_REL);
}

static void set_err(const char *code, const char *msg) {
    snprintf(s_st.err, sizeof(s_st.err), "%s", code ? code : "");
    if (msg) snprintf(s_st.msg, sizeof(s_st.msg), "%s", msg);
    diag("nus-job: fail %s: %s", code ? code : "", msg ? msg : "");
    save_note_diag(code, msg); // note and diag copy first, so the dialog never shows an old note
    s_st.state = NUS_ERROR;
    home_lock_set(0);
}

static void set_phase(const char *phase, const char *file) {
    snprintf(s_st.phase, sizeof(s_st.phase), "%s", phase ? phase : "");
    if (file) snprintf(s_st.file, sizeof(s_st.file), "%s", file);
}

// The NUS serves a content at <tid>/<content id>, with NO file extension: the CDN answers
// "<content id>.app" with 401 Unauthorized, which surfaced as "the NUS refused the download" for
// every title. The ".app"/".h3" suffixes are only the local names MCP expects in the folder.
static void content_url(char *out, int cap, const char *tid, uint32_t cid, const char *ext) {
    snprintf(out, cap, NUS_URL_PREFIX "%s/%08x%s", tid, cid, ext ? ext : "");
}

static void content_name(char *out, int cap, uint32_t cid, const char *ext) {
    snprintf(out, cap, "%08x%s", cid, ext ? ext : "");
}

// Closes the SD session on every exit path of the job.
struct SdGuard {
    ~SdGuard() {
        if (s_sd.open) sd_end(s_sd);
    }
};

// ---------------------------------------------------------------------------
// HTTP helpers
// ---------------------------------------------------------------------------
struct RamSink {
    uint8_t *buf;
    uint32_t cap;
    uint32_t len;
    bool overflow;
};

static bool ram_sink(void *ctx, const uint8_t *data, uint32_t len) {
    RamSink *r = (RamSink *) ctx;
    if (r->len + len > r->cap) {
        r->overflow = true;
        return false;
    }
    memcpy(r->buf + r->len, data, len);
    r->len += len;
    return true;
}

static void nus_host(char *host, int host_size, int *port) {
    snprintf(host, host_size, "%s", g_cfg.nus_host[0] ? g_cfg.nus_host : NUS_DEFAULT_HOST);
    *port = (g_cfg.nus_port > 0 && g_cfg.nus_port <= 65535) ? g_cfg.nus_port : NUS_DEFAULT_PORT;
}

// Net result -> job result (0 ok, -9 cancelled, everything else is an error).
static int net_to_job(int net) {
    switch (net) {
        case NUS_NET_OK: return 0;
        case NUS_NET_HTTP404: return -6;
        case NUS_NET_CANCELLED: return -9;
        // Distinct values well outside this file's own codes (-2..-12, -21..-24). The old
        // net - 1 mapping turned NUS_NET_PROTOCOL (-5) into the 404 code and NUS_NET_WRITE
        // (-8) into the cancellation code.
        default: return -40 + net;
    }
}

// HTTP status of the last request, so a refusal can name the answer it got ("HTTP 401").
static int s_http = 0;

// Fetches a small metadata file (title.tmd, cetk, the shared default certificate) into memory.
// These do not move the progress bar: s_st.got / s_st.total count the .app and .h3 files only, so
// 100% really means "every content is on the card" and a resumed or skipped file is counted once.
static int fetch_ram(const char *path, uint8_t *buf, uint32_t cap, uint32_t *len) {
    char host[64];
    int port;
    nus_host(host, sizeof(host), &port);
    RamSink r = {buf, cap, 0, false};
    uint64_t got = 0, total = 0;
    int status = 0;
    *len = 0;
    int res = nus_net_get(host, port, path, 0, ram_sink, &r, keep_going, &got, &total, &status);
    s_http = status;
    if (res == NUS_NET_OK && r.overflow) res = NUS_NET_WRITE;
    if (res == NUS_NET_OK) *len = r.len;
    return net_to_job(res);
}

static const uint8_t *default_xs_cert() {
    if (s_have_default_xs) return s_default_xs;
    char url[96];
    snprintf(url, sizeof(url), NUS_URL_PREFIX "000500101000400a/cetk");
    uint32_t len = 0;
    // s_cetk is free here: this runs only when the title's own cetk was missing or too short.
    if (fetch_ram(url, s_cetk, sizeof(s_cetk), &len) != 0) return nullptr;
    if (len < NUS_CETK_CERTS_OFFSET + sizeof(NusOtherCert)) return nullptr;
    memcpy(s_default_xs, s_cetk + NUS_CETK_CERTS_OFFSET, sizeof(s_default_xs));
    s_have_default_xs = true;
    return s_default_xs;
}

// ---------------------------------------------------------------------------
// SD helpers (paths relative to the SD root)
// ---------------------------------------------------------------------------
static bool file_size(const char *rel, uint32_t *size) { return sd_exists(s_sd, rel, size); }

static bool write_whole(const char *rel, uint8_t *data, uint32_t len) {
    // sd_write_small() goes through the session buffer; title.tmd can be larger.
    char p[256];
    sd_path(s_sd, rel, p, sizeof(p));
    FSFileHandle h;
    if (FSOpenFile(&s_sd.cli, &s_sd.blk, p, "w", &h, FS_ERROR_FLAG_ALL) != FS_STATUS_OK) return false;
    bool ok = FSWriteFile(&s_sd.cli, &s_sd.blk, data, 1, len, h, 0, FS_ERROR_FLAG_ALL) == (FSStatus) len;
    FSCloseFile(&s_sd.cli, &s_sd.blk, h, FS_ERROR_FLAG_ALL);
    return ok;
}

struct FileSink {
    FSFileHandle h;
    bool failed;
};

// FSWriteFile needs a 0x40-aligned buffer (sdfs.h). nus_net_get() hands out an aligned one, but
// never bet a whole download on it: copy anything else through here instead of failing.
static uint8_t s_align[0x8000] __attribute__((aligned(0x40)));

static bool file_sink(void *ctx, const uint8_t *data, uint32_t len) {
    FileSink *f = (FileSink *) ctx;
    if ((((uintptr_t) data) & 0x3F) != 0) {
        if (len > sizeof(s_align)) {
            f->failed = true;
            return false;
        }
        memcpy(s_align, data, len);
        data = s_align;
    }
    if (!sd_write_chunk(s_sd, f->h, data, len)) {
        f->failed = true;
        return false;
    }
    s_st.got += len;
    return true;
}

// Why a transfer failed, in the words the store shows under "the download failed".
// Codes: -6 and the -2x values are fetch_file's own, the rest come from net_to_job().
static const char *job_reason(int r) {
    switch (r) {
        case -6:  return "the NUS does not have this file (404)";
        case -21: return "could not create the file on the SD card";
        case -22: return "the NUS ignored the resume request";
        case -23: return "the file was incomplete after the transfer";
        case -24: return "the download kept failing";
        case -41: return "the NUS name could not be resolved";
        case -42: return "no network socket could be opened";
        case -43: return "could not connect to the NUS";
        case -44: return "the request could not be sent";
        case -45: return "unexpected answer from the NUS";
        case -47: return "the NUS refused the download";
        case -48: return "writing to the SD card failed (full or removed?)";
        case -50: return "the transfer stopped before the file was complete";
        default:  return "download failed";
    }
}

// "<what>: <why>" for the store's error note, naming the CDN's answer when it refused the request.
static void net_err(const char *code, const char *what, int r) {
    char m[96], tail[24] = "";
    if (r == -47 && s_http) snprintf(tail, sizeof(tail), " (HTTP %d)", s_http);
    snprintf(m, sizeof(m), "%s: %s%s", what, job_reason(r), tail);
    set_err(code, m);
}

// A dropped connection or a stalled transfer is worth another try; a bad write or a 404 is not.
static bool transient_net(int res) {
    return res == NUS_NET_CONNECT || res == NUS_NET_SEND || res == NUS_NET_SOCKET || res == NUS_NET_TIMEOUT;
}

// NUSspli downloadFile(): fetch @p path into <dir>/<name>, resuming a partial file
// (CURLOPT_RESUME_FROM_LARGE) and skipping a file that is already complete.
static int fetch_file(const char *dir_rel, const char *name, const char *url_path, uint64_t expected,
                      bool allow_resume) {
    char rel[160];
    snprintf(rel, sizeof(rel), "%s/%s", dir_rel, name);

    uint32_t have = 0;
    bool exists = file_size(rel, &have);
    if (exists && expected && have == expected) {
        s_st.got += have; // NUSspli: "Download <name> skipped!"
        return 0;
    }

    char host[64];
    int port;
    nus_host(host, sizeof(host), &port);

    const uint64_t base = s_st.got; // bytes of the files downloaded before this one
    int last            = -24;
    for (int attempt = 0; attempt < 3; attempt++) {
        if (attempt) exists = file_size(rel, &have); // a retry resumes what already reached the card
        uint32_t resume = (exists && allow_resume && have > 0 && (!expected || have < expected)) ? have : 0;
        s_st.got        = base + resume;
        FSFileHandle h  = 0;
        if (resume) {
            char p[256];
            sd_path(s_sd, rel, p, sizeof(p));
            if (FSOpenFile(&s_sd.cli, &s_sd.blk, p, "a", &h, FS_ERROR_FLAG_ALL) != FS_STATUS_OK) return -21;
        } else if (!sd_open_write(s_sd, rel, &h)) {
            return -21;
        }

        FileSink fs = {h, false};
        uint64_t got = 0, total = 0;
        int status = 0;
        int res = nus_net_get(host, port, url_path, resume, file_sink, &fs, keep_going, &got, &total, &status);
        s_http     = status;
        sd_close(s_sd, h);

        if (res == NUS_NET_OK && resume > 0 && status == 200) {
            // The CDN ignored the range request: start over instead of appending twice.
            sd_remove(s_sd, rel);
            exists = false;
            have   = 0;
            last   = -22;
            continue;
        }
        if (res == NUS_NET_OK) {
            uint32_t now = 0;
            if (expected && (!file_size(rel, &now) || now != expected)) {
                // A complete HTTP answer with the wrong size cannot be resumed safely: drop the
                // file so the next try starts clean instead of appending to corrupted data.
                sd_remove(s_sd, rel);
                diag("nus-job: %s size mismatch (%u of %llu bytes); partial file removed", name, (unsigned) now,
                     (unsigned long long) expected);
                return -23;
            }
            return 0;
        }
        if (res == NUS_NET_CANCELLED) return net_to_job(res);
        last = net_to_job(res);
        if (!transient_net(res)) return last; // a bad write or a 404 will not fix itself
    }
    return last;
}

static void remove_tree(const char *rel_dir) {
    char p[512];
    sd_path(s_sd, rel_dir, p, sizeof(p));
    FSDirectoryHandle d;
    if (FSOpenDir(&s_sd.cli, &s_sd.blk, p, &d, FS_ERROR_FLAG_ALL) != FS_STATUS_OK) return;
    FSDirectoryEntry e;
    while (FSReadDir(&s_sd.cli, &s_sd.blk, d, &e, FS_ERROR_FLAG_ALL) == FS_STATUS_OK) {
        if (e.name[0] == '.' && (e.name[1] == '\0' || (e.name[1] == '.' && e.name[2] == '\0'))) continue;
        char child[400];
        snprintf(child, sizeof(child), "%s/%s", rel_dir, e.name);
        if (e.info.flags & FS_STAT_DIRECTORY) remove_tree(child);
        else sd_remove(s_sd, child);
    }
    FSCloseDir(&s_sd.cli, &s_sd.blk, d, FS_ERROR_FLAG_ALL);
    sd_remove(s_sd, rel_dir);
}

// ---------------------------------------------------------------------------
// The job
// ---------------------------------------------------------------------------
static void job_progress(void *, const NusInstallProgress &p) {
    s_st.install_got   = (uint32_t) p.got;
    s_st.install_total = (uint32_t) p.total;
}

// nn::Cafe::TitleType of the task config (NUSspli PR #500 nimMakeConfig()): 0 game/demo,
// 1 update, 2 DLC. Not the category byte of the title ID.
static uint8_t system_title_type(uint64_t tid) {
    if (nus_is_update(tid)) return 1;
    if (nus_is_dlc(tid)) return 2;
    return 0;
}

// Download Management handoff (NUSspli PR #500): the system downloads and installs the title.
// Only title.tmd, the ticket and the nn::nim calls happen here; the contents are the system's.
static int job_system(const NusTitleMeta &meta) {
    char tid[17];
    nus_format_tid(meta.tid, tid);
    s_st.tid     = meta.tid;
    s_st.version = meta.version;
    s_st.to_usb  = s_req.to_usb;
    s_st.install = true;

    // The SD session is for the ticket backup (wiiu/wiiu-eshop/tickets) and for the note and diag
    // copy at the end of the handoff. It opens first, so a failure at any step writes the note.
    if (!sd_begin(s_sd)) {
        set_err("sd", "the SD card is not available");
        return -5;
    }
    SdGuard guard;

    // A USB send needs USB storage: refuse it here, before the ticket fetch and nn::nim, with a
    // clear reason; nothing is planted or registered in that case. (Run 19: NIM's worker
    // answered 105-3699 for a USB target; run 20 showed the same with the NAND target and the
    // USB drive attached, so a missing drive is not the cause of that error, but a USB send
    // without USB storage still cannot install.)
    if (s_req.to_usb) {
        uint64_t usbFree = 0;
        bool usbOk      = nus_free_space(true, &usbFree);
        diag("nus-system: target storage: usb query=%d free=%llu", usbOk ? 1 : 0, (unsigned long long) usbFree);
        if (!usbOk) {
            set_err("sys-nodev", "no USB storage is connected; connect a USB drive");
            return -5;
        }
    }
    if (!keep_going(nullptr)) return -9; // a cancel accepted during the TMD phase

    // 1. Ticket: the public ticket of the NUS when the cetk carries one, else the generated
    //    ticket NUSspli makes for its own installs (generateTik()).
    s_st.state = NUS_INFO;
    set_phase("tik", "title.tik");
    char url[96];
    snprintf(url, sizeof(url), NUS_URL_PREFIX "%s/cetk", tid);
    uint32_t cetk_len = 0;
    int r             = fetch_ram(url, s_cetk, sizeof(s_cetk), &cetk_len);
    if (r == -9) return -9;
    const uint8_t *tik = nullptr;
    uint32_t tik_len   = 0;
    bool is_public     = false;
    if (r == 0) {
        uint32_t pub = nus_system_public_ticket_size(s_cetk, cetk_len, meta.tid);
        if (pub) {
            tik       = s_cetk;
            tik_len   = pub;
            is_public = true;
        }
    } else if (r != -6) { // -6 = no cetk for this title: generate the ticket
        net_err("net", "title.tik", r);
        return r;
    }
    if (!tik) {
        const char *twhy = nullptr;
        if (!nus_ticket_build(meta.tid, meta.version, s_req.key_kind, s_req.use_key ? s_req.key : nullptr, s_sysTik,
                              sizeof(s_sysTik), &tik_len, nullptr, &twhy)) {
            if (s_req.key_kind == NUS_KEY_UNKNOWN)
                set_err("key", "the title key database has no key for this title");
            else
                set_err(twhy ? twhy : "ticket", "could not generate a ticket (title key / OTP)");
            return -7;
        }
        tik = s_sysTik;
    }
    if (!keep_going(nullptr)) return -9;

    // 2. Plant the ticket (if needed) and register the title with nn::nim. This blocks while
    //    the system registers the task.
    s_st.state    = NUS_SYSTEM;
    s_sysAtMs     = (uint32_t) OSTicksToMilliseconds(OSGetTime());
    s_sysTimedOut = 0;
    set_phase("system", "");
    NusSystemOutcome out = nus_system_handoff(meta.tid, meta.version, system_title_type(meta.tid), s_req.to_usb, tik,
                                              tik_len, is_public, &s_sd);
    if (!out.ok) {
        char m[sizeof(out.msg)];
        snprintf(m, sizeof(m), "%s", out.msg[0] ? out.msg : "system handoff failed");
        set_err(out.err[0] ? out.err : "sys-refused", m); // logs the note and saves note + diag to the SD card
        return -14;
    }
    diag("nus-system: job done: %s", out.msg);
    save_note_diag("(none)", out.msg); // note and diag copy on the SD card before the store sees "done"
    s_st.state = NUS_DONE;
    set_phase("done", "");
    home_lock_set(0); // the title is in Download Management: HOME works again while the report runs
    // Run 18/19 diagnostic: the state of the new task in NIM (config, state byte, error code,
    // sizes), the NIM title folder on the internal memory, and the task state followed for up to
    // 45 s (run 27), written to the diag text and to the SD card. Runs after the store can see "done"
    // and after the note is on the card, so a blocking nn::nim call cannot take the success
    // result away.
    nus_system_task_report(&s_sd);
    return 0;
}

// Returns 0 on success, -9 when cancelled, anything else on error (already reported).
static int job_run() {
    char tid[17];
    nus_format_tid(s_req.tid, tid);

    // 1. title.tmd (NUSspli downloadTitle(): the TMD is always fetched first).
    s_st.state = NUS_INFO;
    set_phase("tmd", "title.tmd");
    char url[96];
    snprintf(url, sizeof(url), NUS_URL_PREFIX "%s/tmd", tid);
    s_tmd_len = 0;
    int r = fetch_ram(url, s_tmd, sizeof(s_tmd), &s_tmd_len);
    if (r == -6) {
        set_err("not-available", "the title has no title.tmd on the NUS");
        return -6;
    }
    if (r != 0) {
        if (r == -9) return -9;
        net_err("net", "title.tmd", r);
        return r;
    }

    NusTitleMeta meta;
    const char *why = nullptr;
    if (!nus_tmd_parse(s_tmd, s_tmd_len, &meta, &why)) {
        char m[64];
        snprintf(m, sizeof(m), "invalid title.tmd (%s)", why ? why : "?");
        set_err("tmd", m);
        return -2;
    }
    if (meta.tid != s_req.tid) {
        set_err("tmd", "title.tmd belongs to another title id");
        return -2;
    }
    if (s_req.version && meta.version != s_req.version) {
        char m[64];
        snprintf(m, sizeof(m), "the NUS serves version %u, not %u", (unsigned) meta.version, (unsigned) s_req.version);
        set_err("version", m);
        return -3;
    }

    if (s_req.system) return job_system(meta);

    s_st.tid      = meta.tid;
    s_st.version  = meta.version;
    s_st.to_usb   = s_req.to_usb;
    s_st.install  = s_req.install;
    // The progress bar measures the contents only, and so does the file count next to it: every
    // .app the TMD lists plus a .h3 for each content that carries a hash tree.
    s_st.total    = meta.size_total;
    s_st.contents = 0;
    for (uint16_t i = 0; i < meta.num_contents; i++) {
        const NusTmdContent *c = nus_tmd_content(s_tmd, i);
        if (!c) break;
        s_st.contents += nus_content_hashed(c) ? 2 : 1;
    }

    // 2. Free space where the title would go (NUSspli checkFreeSpace()). A download-only job
    // installs nothing, so the SD-card check below is the only one that applies to it.
    uint64_t free_bytes = 0;
    if (s_req.install && nus_free_space(s_req.to_usb, &free_bytes) && free_bytes < meta.size_contents + 0x1000000) {
        set_err("space", "not enough free space on the target device");
        return -4;
    }

    if (!sd_begin(s_sd)) {
        set_err("sd", "the SD card is not available");
        return -5;
    }
    SdGuard guard;

    // The staging folder is on the SD card, so that is where the room has to be. Without this a
    // full card only showed up after megabytes as "00000000.app: download failed".
    uint64_t sd_free = 0;
    if (FSGetFreeSpaceSize(&s_sd.cli, &s_sd.blk, s_sd.mount, &sd_free, FS_ERROR_FLAG_ALL) == FS_STATUS_OK &&
        meta.size_total + 0x1000000 > sd_free) {
        set_err("space", "not enough free space on the SD card");
        return -4;
    }

    // 3. Staging folder (NUSspli: INSTALL_DIR_* "<name> [<tid>] v<ver>"). The front-end has no
    // folder name to reuse, so the title id names it.
    char dir_rel[96];
    snprintf(dir_rel, sizeof(dir_rel), NUS_INSTALL_ROOT "nus-%s-v%u", tid, (unsigned) meta.version);
    sd_mkdirs(s_sd, NUS_INSTALL_ROOT);
    sd_mkdirs(s_sd, dir_rel);

    char rel[160];
    snprintf(rel, sizeof(rel), "%s/title.tmd", dir_rel);
    // The TMD is stored as downloaded: MCP expects the certificate chain that travels behind
    // the content table (NUSspli keeps the same bytes).
    if (!write_whole(rel, s_tmd, s_tmd_len)) {
        set_err("sd", "could not write title.tmd");
        return -13; // not -6: that is net_to_job's code for a 404
    }

    // 4. Ticket: a real cetk when the CDN has one, a generated one otherwise
    //    (NUSspli: downloadFile() returns 2 on a 404 for title.tik).
    if (!keep_going(nullptr)) return -9;
    set_phase("tik", "title.tik");
    snprintf(rel, sizeof(rel), "%s/title.tik", dir_rel);
    uint32_t tik_len = 0;
    if (!file_size(rel, &tik_len) || tik_len == 0) {
        snprintf(url, sizeof(url), NUS_URL_PREFIX "%s/cetk", tid);
        uint32_t cetk_len = 0;
        r = fetch_ram(url, s_cetk, sizeof(s_cetk), &cetk_len);
        if (r == 0 && cetk_len >= sizeof(NusTicket)) {
            if (!write_whole(rel, s_cetk, cetk_len)) {
                set_err("sd", "could not write title.tik");
                return -7;
            }
        } else if (r == -6 || r == 0) {
            const char *twhy = nullptr;
            if (!nus_ticket_generate_tik(s_sd, rel, meta.tid, meta.version, s_req.key_kind,
                                         s_req.use_key ? s_req.key : nullptr, &twhy)) {
                if (s_req.key_kind == NUS_KEY_UNKNOWN)
                    set_err("key", "the title key database has no key for this title");
                else
                    set_err(twhy ? twhy : "ticket", "could not generate title.tik (title key / OTP)");
                return -7;
            }
        } else {
            if (r == -9) return -9;
            net_err("net", "title.tik", r);
            return r;
        }
    }

    // 5. Certificate chain (NUSspli generateCert(), fed with the ticket just stored).
    if (!keep_going(nullptr)) return -9;
    set_phase("cert", "title.cert");
    snprintf(rel, sizeof(rel), "%s/title.cert", dir_rel);
    uint32_t cert_len = 0;
    if (!file_size(rel, &cert_len) || cert_len == 0) {
        snprintf(rel, sizeof(rel), "%s/title.tik", dir_rel);
        static char s_tik[0x2000];
        int tl = sd_read_small(s_sd, rel, s_tik, sizeof(s_tik));
        const char *cwhy = nullptr;
        const uint8_t *dxs = nullptr;
        // A real cetk carries cert3 at 0x350; a generated ticket (0x2B8, or 0x350 for DLC) does
        // not, and NUSspli then borrows the OS title's XS certificate before falling back to a
        // random chain.
        if (tl < (int) (NUS_CETK_CERTS_OFFSET + sizeof(NusOtherCert))) dxs = default_xs_cert();
        snprintf(rel, sizeof(rel), "%s/title.cert", dir_rel);
        if (!nus_ticket_generate_cert(s_sd, rel, s_tmd, s_tmd_len, meta.num_contents,
                                      tl >= (int) sizeof(NusTicket) ? (const uint8_t *) s_tik : nullptr,
                                      tl > 0 ? (uint32_t) tl : 0, dxs, &cwhy)) {
            set_err(cwhy ? cwhy : "cert", "could not write title.cert");
            return -8;
        }
    }

    // 6. Contents: every .app and, when the content is hashed, its .h3 (NUSspli downloadTitle()).
    s_st.state = NUS_DOWNLOAD;
    char name[16]; // "XXXXXXXX.app" / "XXXXXXXX.h3"
    for (uint16_t i = 0; i < meta.num_contents; i++) {
        if (!keep_going(nullptr)) return -9;
        const NusTmdContent *c = nus_tmd_content(s_tmd, i);
        if (!c) break;

        s_st.current = (uint32_t) i + 1;
        content_name(name, sizeof(name), nus_content_cid(c), ".app");
        content_url(url, sizeof(url), tid, nus_content_cid(c), nullptr);
        set_phase("app", name);
        r = fetch_file(dir_rel, name, url, nus_content_size(c), true);
        if (r == -9) return -9;
        if (r != 0) {
            net_err("content", name, r);
            return -10;
        }

        if (nus_content_hashed(c)) {
            if (!keep_going(nullptr)) return -9;
            content_name(name, sizeof(name), nus_content_cid(c), ".h3");
            content_url(url, sizeof(url), tid, nus_content_cid(c), ".h3");
            set_phase("h3", name);
            r = fetch_file(dir_rel, name, url, nus_h3_size(nus_content_size(c)), true);
            if (r == -9) return -9;
            if (r != 0) {
                net_err("content", name, r);
                return -11;
            }
        }
    }

    // 7. Installation through MCP (NUSspli install()).
    if (s_req.install) {
        if (!keep_going(nullptr)) return -9;
        s_st.state = NUS_INSTALL;
        set_phase("install", "");
        char ierr[24] = "", imsg[96] = "";
        int ir = nus_install_title(dir_rel, meta.tid, s_req.to_usb, job_progress, nullptr, keep_going, ierr,
                                   sizeof(ierr), imsg, sizeof(imsg));
        if (ir != 0) {
            set_err(ierr[0] ? ierr : "install", imsg);
            return -12;
        }
        if (!s_req.keep_files) {
            set_phase("cleanup", "");
            remove_tree(dir_rel);
        }
    }

    s_st.state = NUS_DONE;
    set_phase("done", "");
    return 0;
}

static int thread_main(int arg, const char **argv) {
    (void) arg;
    (void) argv;
    set_phase("tmd", "");

    if (!nus_tid_installable(s_req.tid)) {
        set_err("not-allowed", "only games, demos, updates and DLC can be installed");
    } else {
        int rc = job_run();
        if (rc == -9) {
            s_st.state = NUS_CANCELLED;
            snprintf(s_st.err, sizeof(s_st.err), "cancelled");
            set_phase("cancelled", "");
        }
    }
    if (s_req.system) home_lock_set(0); // cancelled or early exit before set_err / NUS_DONE
    __sync_lock_release(&s_running);
    return 0;
}

bool nus_job_start(const NusJobRequest &req) {
    // Atomic claim: two server workers can receive /nus/download at the same time.
    if (__sync_lock_test_and_set(&s_running, 1)) return false;
    s_cancel  = 0;
    s_closing = 0;
    s_req     = req;
    s_sysAtMs = 0;
    s_sysTimedOut = 0;

    memset(&s_st, 0, sizeof(s_st));
    s_st.state  = NUS_INFO;
    s_st.tid     = req.tid;
    s_st.to_usb  = req.to_usb;
    s_st.install = req.system ? true : req.install;
    s_st.system  = req.system;

    nus_crypto_init(); // fresh entropy for this operation

    memset(&s_thread, 0, sizeof(s_thread));
    if (!OSCreateThread(&s_thread, (OSThreadEntryPointFn) thread_main, 0, nullptr, s_stack + sizeof(s_stack), sizeof(s_stack), 13,
                        (OSThreadAttributes) (OS_THREAD_ATTRIB_AFFINITY_ANY | OS_THREAD_ATTRIB_DETACHED))) {
        __sync_lock_release(&s_running);
        return false;
    }
    OSSetThreadName(&s_thread, "The Wii U eShop NUS");
    // /nus/system: the store enters "Adding to Download Management..." and HOME must not send
    // the applet to the background until the handoff is over (job thread / watchdog unlock).
    if (req.system) home_lock_set(1);
    OSResumeThread(&s_thread);
    return true;
}

void nus_job_cancel() {
    if (!s_running) return;
    NusState st = s_st.state;
    if (st == NUS_INFO || st == NUS_DOWNLOAD) {
        s_st.state = NUS_CANCELING;
        s_cancel   = 1;
    }
}

void nus_job_closing() { s_closing = 1; }

void nus_job_forget() {
    home_lock_set(0);
    __sync_lock_release(&s_running);
    s_cancel  = 0;
    s_closing = 0;
    s_sysAtMs = 0;
    s_sysTimedOut = 0;
    memset(&s_st, 0, sizeof(s_st));
    s_st.state = NUS_IDLE;
}

void nus_job_status(NusStatus *out) {
    if (!out) return;
    memcpy(out, &s_st, sizeof(s_st));
    // The handoff normally takes 10-25 s. When nn::nim stays in the register call (console run
    // 11: the job thread hung and the page said "Adding to Download Management..." forever),
    // report an error after 60 s. The job thread keeps its call; closing the eShop frees the
    // job (nus_job_forget()). The flag is sticky, so every reader sees the same state.
    if (out->state == NUS_SYSTEM && !s_sysTimedOut && s_sysAtMs) {
        uint32_t now = (uint32_t) OSTicksToMilliseconds(OSGetTime());
        if ((uint32_t) (now - s_sysAtMs) > NUS_SYSTEM_LIMIT_MS) s_sysTimedOut = 1;
    }
    if (out->state == NUS_SYSTEM && s_sysTimedOut) {
        out->state = NUS_ERROR;
        snprintf(out->err, sizeof(out->err), "sys-timeout");
        snprintf(out->msg, sizeof(out->msg), "no answer from the Download Management after 60 s; the task may still be added");
    }
    home_lock_check(); // releases HOME after the handoff timeout (or when the job ended)
}

// Called from the local server loop every ~0.5 s so a hung job cannot keep the HOME button
// menu disabled while no page polls /nus/status.
void nus_job_watchdog() { home_lock_check(); }

bool nus_job_busy() { return s_running != 0; }

bool nus_job_own_thread() { return OSGetCurrentThread() == &s_thread; }
