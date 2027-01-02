/*
 * Derived from NUSspli (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_api.h"

#include "nus_gtitles.h"

#include "nus_crypto.h"
#include "nus_install.h"
#include "nus_job.h"
#include "nus_net.h"
#include "nus_system.h"
#include "nus_tmd.h"
#include "sdfs.h"

#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static int hexv(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

// Value of ?key= in the query string, URL-decoded (same shape as local_server.cpp's qparam).
static bool qparam(const char *query, const char *key, char *out, int outSize) {
    size_t kl = strlen(key);
    const char *p = query;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            p += kl + 1;
            int n = 0;
            while (*p && *p != '&') {
                char ch = *p++;
                if (ch == '+') ch = ' ';
                else if (ch == '%' && hexv(p[0]) >= 0 && hexv(p[1]) >= 0) {
                    ch = (char) (hexv(p[0]) * 16 + hexv(p[1]));
                    p += 2;
                }
                if (n >= outSize - 1) return false;
                out[n++] = ch;
            }
            out[n] = '\0';
            return true;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return false;
}

// Appends JSON-safe text (the error messages can quote paths).
static void json_str(char *out, int cap, const char *s) {
    int n = (int) strlen(out);
    for (; s && *s && n < cap - 8; s++) {
        unsigned char c = (unsigned char) *s;
        if (c == '"' || c == '\\') {
            out[n++] = '\\';
            out[n++] = (char) c;
        } else if (c < 0x20) {
            out[n++] = ' ';
        } else {
            out[n++] = (char) c;
        }
    }
    out[n] = '\0';
}

// ---------------------------------------------------------------------------
// /nus/info - real metadata out of the NUS (NUSspli downloadTitle() + titles.c)
// ---------------------------------------------------------------------------
static uint8_t s_infoTmd[0x10000] __attribute__((aligned(0x40)));
static volatile int s_infoBusy = 0;

static void info_reply_busy(NusReplyJsonFn reply, int c) { reply(c, "{\"ok\":0,\"err\":\"busy\"}"); }

static bool fetch_tmd_into(uint8_t *buf, uint32_t cap, uint64_t tid, uint32_t *len, int *net_err) {
    char host[64];
    int port;
    snprintf(host, sizeof(host), "%s", g_cfg.nus_host[0] ? g_cfg.nus_host : NUS_DEFAULT_HOST);
    port = (g_cfg.nus_port > 0 && g_cfg.nus_port <= 65535) ? g_cfg.nus_port : NUS_DEFAULT_PORT;

    char path[64], tid_s[17];
    nus_format_tid(tid, tid_s);
    snprintf(path, sizeof(path), NUS_URL_PREFIX "%s/tmd", tid_s);

    struct Ctx {
        uint8_t *buf;
        uint32_t cap;
        uint32_t len;
    } ctx = {buf, cap, 0};

    auto sink = [](void *c, const uint8_t *data, uint32_t len) -> bool {
        Ctx *x = (Ctx *) c;
        if (x->len + len > x->cap) return false;
        memcpy(x->buf + x->len, data, len);
        x->len += len;
        return true;
    };
    auto keep = [](void *) -> bool { return true; };

    uint64_t got = 0, total = 0;
    int status = 0;
    int r = nus_net_get(host, port, path, 0, sink, &ctx, keep, &got, &total, &status);
    *net_err = r;
    *len     = ctx.len;
    return r == NUS_NET_OK;
}

static void handle_info(int c, const char *q, NusReplyJsonFn reply) {
    char tid_s[24];
    if (!qparam(q, "tid", tid_s, sizeof(tid_s))) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }
    uint64_t tid;
    if (!nus_parse_tid(tid_s, &tid)) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }
    if (__sync_lock_test_and_set(&s_infoBusy, 1)) {
        info_reply_busy(reply, c);
        return;
    }

    uint32_t len = 0;
    int net_err  = 0;
    bool got = fetch_tmd_into(s_infoTmd, sizeof(s_infoTmd), tid, &len, &net_err);
    NusTitleMeta meta;
    const char *why = nullptr;
    bool ok = got && nus_tmd_parse(s_infoTmd, len, &meta, &why);

    char j[1024];
    if (!ok) {
        const char *err = "tmd";
        if (!got) err = net_err == NUS_NET_HTTP404 ? "not-available" : "net";
        snprintf(j, sizeof(j), "{\"ok\":0,\"err\":\"%s\",\"why\":\"%s\"}", err, got ? (why ? why : "?") : "net");
        s_infoBusy = 0;
        reply(c, j);
        return;
    }

    uint16_t inst_ver = 0;
    char dev[16]      = "";
    bool installed    = nus_title_installed(meta.tid, &inst_ver, dev, sizeof(dev));

    snprintf(j, sizeof(j),
             "{\"ok\":1,\"tid\":\"%016llx\",\"ver\":%u,\"type\":%u,\"contents\":%u,\"app\":%llu,\"h3\":%llu,"
             "\"size\":%llu,\"tmd\":%u,\"avail\":1,\"installed\":%d,\"inst_ver\":%u,\"dev\":\"%s\",\"installable\":%d}",
             (unsigned long long) meta.tid, (unsigned) meta.version, (unsigned) meta.type,
             (unsigned) meta.num_contents, (unsigned long long) meta.size_contents,
             (unsigned long long) meta.size_h3, (unsigned long long) meta.size_total, (unsigned) meta.raw_size,
             installed ? 1 : 0, (unsigned) inst_ver, dev, nus_tid_installable(meta.tid) ? 1 : 0);
    s_infoBusy = 0;
    reply(c, j);
}

// ---------------------------------------------------------------------------
// /nus/download
// ---------------------------------------------------------------------------
static bool parse_key(const char *text, uint8_t *kind, uint8_t *raw, uint8_t *use_raw) {
    *use_raw = 0;
    if (!text || !*text) {
        *kind = NUS_KEY_mypass;
        return true;
    }
    // 32 hex digits: an explicit title key.
    if (strlen(text) == 32) {
        for (int i = 0; i < 16; i++) {
            int hi = hexv(text[i * 2]), lo = hexv(text[i * 2 + 1]);
            if (hi < 0 || lo < 0) return false;
            raw[i] = (uint8_t) (hi * 16 + lo);
        }
        *use_raw = 1;
        return true;
    }
    if (strcmp(text, "mypass") == 0) *kind = NUS_KEY_mypass;
    else if (strcmp(text, "nintendo") == 0) *kind = NUS_KEY_nintendo;
    else if (strcmp(text, "test") == 0) *kind = NUS_KEY_test;
    else if (strcmp(text, "1234567890") == 0) *kind = NUS_KEY_1234567890;
    else if (strcmp(text, "Lucy131211") == 0) *kind = NUS_KEY_Lucy131211;
    else if (strcmp(text, "fbf10") == 0) *kind = NUS_KEY_fbf10;
    else if (strcmp(text, "5678") == 0) *kind = NUS_KEY_5678;
    else if (strcmp(text, "1234") == 0) *kind = NUS_KEY_1234;
    else if (strcmp(text, "none") == 0) *kind = NUS_KEY_none;
    else return false;
    return true;
}

// /nus/download starts the local NUSspli job; /nus/system (system=true) hands the title to the
// Download Management (NUSspli PR #500: ticket plant + RegisterTitlePackageTask, job_system()
// in nus_job.cpp).
static void handle_job(int c, const char *q, NusReplyJsonFn reply, bool system) {
    char tid_s[24], to[8] = "", key[40] = "", v[8] = "";
    if (!qparam(q, "tid", tid_s, sizeof(tid_s))) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }
    uint64_t tid;
    if (!nus_parse_tid(tid_s, &tid)) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }

    NusJobRequest req;
    memset(&req, 0, sizeof(req));
    req.tid      = tid;
    req.system   = system;
    req.to_usb   = qparam(q, "to", to, sizeof(to)) && strcmp(to, "usb") == 0;
    req.install  = !(qparam(q, "install", to, sizeof(to)) && atoi(to) == 0);
    req.keep_files = qparam(q, "keep", to, sizeof(to)) && atoi(to) != 0;
    req.version  = qparam(q, "ver", v, sizeof(v)) ? (uint16_t) atoi(v) : 0;
    // No key in the request: pick the keygen password from NUSspli's title key database. This is
    // what makes a key unnecessary in NUSspli, and why a catalogue entry normally needs none.
    if (!qparam(q, "key", key, sizeof(key))) {
        req.key_kind = nus_title_key_kind(tid);
        if (req.key_kind == NUS_KEY_UNKNOWN) {
            reply(c, "{\"ok\":0,\"err\":\"key\",\"msg\":\"this title has no known title key\"}");
            return;
        }
    } else if (!parse_key(key, &req.key_kind, req.key, &req.use_key)) {
        reply(c, "{\"ok\":0,\"err\":\"key\"}");
        return;
    }
    if (!nus_tid_installable(tid)) {
        reply(c, "{\"ok\":0,\"err\":\"not-allowed\"}");
        return;
    }

    // Download Management handoff with a known title size: check the chosen storage again here,
    // so a full destination is refused before any ticket is planted or task is registered.
    if (system) {
        char need_s[24];
        if (qparam(q, "need", need_s, sizeof(need_s))) {
            unsigned long long need = strtoull(need_s, nullptr, 10);
            if (need > 0) {
                uint64_t freeB = 0;
                if (!nus_free_space(req.to_usb, &freeB)) {
                    reply(c, req.to_usb
                                 ? "{\"ok\":0,\"err\":\"sys-nodev\",\"msg\":\"No USB storage device is connected.\"}"
                                 : "{\"ok\":0,\"err\":\"space\",\"msg\":\"Could not read the free space.\"}");
                    return;
                }
                if (freeB < need) {
                    char j[256];
                    snprintf(j, sizeof(j),
                             "{\"ok\":0,\"err\":\"space\",\"msg\":\"Required %llu MB; free %llu MB.\"}",
                             need / 1048576ull, (unsigned long long) (freeB / 1048576ull));
                    reply(c, j);
                    return;
                }
            }
        }
    }

    if (!nus_job_start(req)) {
        reply(c, "{\"ok\":0,\"err\":\"busy\"}");
        return;
    }
    reply(c, "{\"ok\":1}");
}

static void handle_download(int c, const char *q, NusReplyJsonFn reply) { handle_job(c, q, reply, false); }
static void handle_system(int c, const char *q, NusReplyJsonFn reply) { handle_job(c, q, reply, true); }

// /nus/system?tid=&remove=1: takes the title out of the Download Management again (NUSspli PR
// #500 nimFindPackage()/nimUnregister()). Runs on the server thread: nn_nim calls block briefly.
static volatile int s_sysRemoveBusy = 0;
static volatile int s_sysTaskBusy = 0;
static void handle_system_remove(int c, const char *q, NusReplyJsonFn reply) {
    char tid_s[24];
    uint64_t tid;
    if (!qparam(q, "tid", tid_s, sizeof(tid_s)) || !nus_parse_tid(tid_s, &tid)) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }
    if (__sync_lock_test_and_set(&s_sysRemoveBusy, 1)) {
        reply(c, "{\"ok\":0,\"err\":\"busy\"}");
        return;
    }
    // Never touch nn_nim while a NUS job is active (a handoff holds the library while it runs),
    // nor while a timed-out handoff thread may still be inside nn::nim (nus_job_busy()).
    NusStatus st;
    nus_job_status(&st);
    if (s_sysTaskBusy || nus_job_busy() || (st.state != NUS_IDLE && st.state != NUS_DONE && st.state != NUS_ERROR && st.state != NUS_CANCELLED)) {
        s_sysRemoveBusy = 0;
        reply(c, "{\"ok\":0,\"err\":\"busy\"}");
        return;
    }
    NusSystemOutcome out = nus_system_remove(tid);
    char j[640], msg[288] = "";
    json_str(msg, sizeof(msg), out.msg);
    if (out.ok) snprintf(j, sizeof(j), "{\"ok\":1}");
    else snprintf(j, sizeof(j), "{\"ok\":0,\"err\":\"%s\",\"msg\":\"%s\"}", out.err, msg);
    s_sysRemoveBusy = 0;
    reply(c, j);
}

// /nus/task?tid=: state and progress of one Download Management task (the store's download
// status screens, live progress and recovery after a restart). Same nn::nim safety rules as
// handle_system_remove(): never while a NUS job is running (nus_job_busy() also covers the
// handoff's task report), one query at a time. Answers {"ok":1,"busy":1} while a job holds
// the library, so the page keeps polling instead of treating it as an error.
static void handle_task(int c, const char *q, NusReplyJsonFn reply) {
    char tid_s[24];
    uint64_t tid;
    if (!qparam(q, "tid", tid_s, sizeof(tid_s)) || !nus_parse_tid(tid_s, &tid)) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }
    if (__sync_lock_test_and_set(&s_sysTaskBusy, 1)) {
        reply(c, "{\"ok\":1,\"busy\":1}");
        return;
    }
    NusStatus st;
    nus_job_status(&st);
    if (s_sysRemoveBusy || nus_job_busy() ||
        (st.state != NUS_IDLE && st.state != NUS_DONE && st.state != NUS_ERROR && st.state != NUS_CANCELLED)) {
        s_sysTaskBusy = 0;
        reply(c, "{\"ok\":1,\"busy\":1}");
        return;
    }
    NusTaskInfo info = nus_system_task_query(tid);
    char j[512], msg[160] = "";
    json_str(msg, sizeof(msg), info.msg);
    if (!info.ok) {
        snprintf(j, sizeof(j), "{\"ok\":0,\"err\":\"%s\",\"msg\":\"%s\"}", info.err[0] ? info.err : "sys-nim", msg);
    } else if (!info.found) {
        snprintf(j, sizeof(j), "{\"ok\":1,\"busy\":0,\"found\":0}");
    } else {
        snprintf(j, sizeof(j),
                 "{\"ok\":1,\"busy\":0,\"found\":1,\"state\":%u,\"ver\":%u,\"total\":%llu,\"done\":%llu,\"code\":%d}",
                 (unsigned) info.state, (unsigned) info.version, (unsigned long long) info.total,
                 (unsigned long long) info.done, (int) info.code);
    }
    s_sysTaskBusy = 0;
    reply(c, j);
}

// ---------------------------------------------------------------------------
// /nus/status
// ---------------------------------------------------------------------------
static const char *state_name(NusState s) {
    switch (s) {
        case NUS_IDLE: return "idle";
        case NUS_INFO: return "info";
        case NUS_DOWNLOAD: return "download";
        case NUS_INSTALL: return "install";
        case NUS_SYSTEM: return "system";
        case NUS_DONE: return "done";
        case NUS_ERROR: return "error";
        case NUS_CANCELING: return "canceling";
        case NUS_CANCELLED: return "cancelled";
    }
    return "idle";
}

static void handle_status(int c, NusReplyJsonFn reply) {
    NusStatus st;
    nus_job_status(&st);
    char j[768];
    char msg[288] = "";
    json_str(msg, sizeof(msg), st.msg);
    snprintf(j, sizeof(j),
             "{\"state\":\"%s\",\"phase\":\"%s\",\"tid\":\"%016llx\",\"ver\":%u,\"got\":%llu,\"total\":%llu,"
             "\"contents\":%u,\"current\":%u,\"igot\":%u,\"itotal\":%u,\"usb\":%d,\"install\":%d,\"system\":%d,\"file\":\"%s\",\"err\":\"%s\","
             "\"msg\":\"%s\"}",
             state_name(st.state), st.phase, (unsigned long long) st.tid, (unsigned) st.version,
             (unsigned long long) st.got, (unsigned long long) st.total, (unsigned) st.contents,
             (unsigned) st.current, (unsigned) st.install_got, (unsigned) st.install_total, st.to_usb ? 1 : 0,
             st.install ? 1 : 0, st.system ? 1 : 0,
             st.file, st.err, msg);
    reply(c, j);
}

static void handle_cancel(int c, NusReplyJsonFn reply) {
    NusStatus st;
    nus_job_status(&st);
    if (st.state != NUS_INFO && st.state != NUS_DOWNLOAD) {
        reply(c, "{\"ok\":0,\"err\":\"not-cancellable\"}");
        return;
    }
    nus_job_cancel();
    reply(c, "{\"ok\":1}");
}

static void handle_installed(int c, const char *q, NusReplyJsonFn reply) {
    char tid_s[24];
    uint64_t tid;
    if (!qparam(q, "tid", tid_s, sizeof(tid_s)) || !nus_parse_tid(tid_s, &tid)) {
        reply(c, "{\"ok\":0,\"err\":\"params\"}");
        return;
    }
    uint16_t ver = 0;
    char dev[16] = "";
    bool installed = nus_title_installed(tid, &ver, dev, sizeof(dev));
    char j[160];
    snprintf(j, sizeof(j), "{\"ok\":1,\"installed\":%d,\"ver\":%u,\"dev\":\"%s\"}", installed ? 1 : 0,
             (unsigned) ver, dev);
    reply(c, j);
}

static void handle_version(int c, NusReplyJsonFn reply) {
    uint8_t probe[16];
    bool otp = nus_common_key(probe);
    char j[256];
    snprintf(j, sizeof(j),
             "{\"ok\":1,\"backend\":\"nusspli\",\"v\":\"1.6.0\",\"host\":\"%s\",\"port\":%d,\"otp\":%d}",
             g_cfg.nus_host[0] ? g_cfg.nus_host : NUS_DEFAULT_HOST, g_cfg.nus_port > 0 ? g_cfg.nus_port : NUS_DEFAULT_PORT,
             otp ? 1 : 0);
    reply(c, j);
}

// ---------------------------------------------------------------------------
// Dispatch
// ---------------------------------------------------------------------------
bool nus_api_dispatch(int client, const char *path, const char *query, NusReplyJsonFn reply) {
    if (strncmp(path, "/nus/", 5) != 0) return false;
    const char *what = path + 5;
    const char *q = query ? query : "";

    if (strcmp(what, "info") == 0) handle_info(client, q, reply);
    else if (strcmp(what, "download") == 0) handle_download(client, q, reply);
    else if (strcmp(what, "system") == 0) {
        char rm[4];
        if (qparam(q, "remove", rm, sizeof(rm)) && atoi(rm) != 0) handle_system_remove(client, q, reply);
        else handle_system(client, q, reply);
    }
    else if (strcmp(what, "status") == 0) handle_status(client, reply);
    else if (strcmp(what, "task") == 0) handle_task(client, q, reply);
    else if (strcmp(what, "cancel") == 0) handle_cancel(client, reply);
    else if (strcmp(what, "installed") == 0) handle_installed(client, q, reply);
    else if (strcmp(what, "version") == 0) handle_version(client, reply);
    else {
        reply(client, "{\"ok\":0,\"err\":\"path\"}");
    }
    return true;
}

bool nus_api_own_thread() { return nus_job_own_thread(); }

void nus_api_closing() {
    nus_job_closing();
    nus_net_closing(); // wake the job out of recv() before socket_lib_finish()
    nus_job_cancel();
}

void nus_api_forget() {
    // The applet that may have been inside a remove is gone (console run 17: the remove of the
    // registered task blocked in nn::nim, and the flag stayed set for the next eShop session).
    // The same can happen to a /nus/info request cut off while its TMD was downloading.
    s_infoBusy      = 0;
    s_sysRemoveBusy = 0;
    s_sysTaskBusy   = 0;
    nus_job_forget();
}

const char *nus_api_summary() {
    NusStatus st;
    nus_job_status(&st);
    return state_name(st.state);
}
