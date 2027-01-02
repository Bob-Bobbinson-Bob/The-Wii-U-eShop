#include "store_pack.h"
#include "store_pack_data.h"
#include "store_pack_format.h"
#include "config.h"
#include "https.h"
#include "i18n.h"
#include "sdfs.h"
#include "sha256.h"

#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <notifications/notifications.h>

#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

#define FS_ROOT "fs:/vol/external01/"
#define PACK_STACK_SIZE 0x10000

struct PackDesc {
    const char *name;
    const char *finalFs;
    const char *partFs;
    const char *markerFs;
    const char *host;
    const char *urlPath;
    uint32_t size;
    uint32_t files;
    uint32_t buckets;
    const char *sha;
};

static const PackDesc CORE = {
        "core",
        FS_ROOT STORE_CORE_PACK_REL,
        FS_ROOT STORE_CORE_PART_REL,
        FS_ROOT STORE_CORE_MARKER_REL,
        STORE_PACK_HOST, STORE_CORE_PATH, (uint32_t) STORE_CORE_SIZE, STORE_CORE_FILES, STORE_CORE_HASH_BUCKETS,
        STORE_CORE_SHA256,
};
static const PackDesc ART = {
        "art",
        FS_ROOT STORE_ART_PACK_REL,
        FS_ROOT STORE_ART_PART_REL,
        FS_ROOT STORE_ART_MARKER_REL,
        STORE_PACK_HOST, STORE_ART_PATH, (uint32_t) STORE_ART_SIZE, STORE_ART_FILES, STORE_ART_HASH_BUCKETS,
        STORE_ART_SHA256,
};

static bool file_size(const char *path, uint32_t *out) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < 0) return false;
    *out = (uint32_t) st.st_size;
    return true;
}

static bool pack_header_ok(const PackDesc &p) {
    FILE *f = fopen(p.finalFs, "rb");
    if (!f) return false;
    uint8_t raw[STORE_PACK_HEADER_SIZE];
    bool ok = fread(raw, 1, sizeof(raw), f) == sizeof(raw);
    fclose(f);
    StorePackHeader h;
    return ok && store_pack_header_parse(raw, &h) && store_pack_header_matches(&h, p.size, p.files, p.buckets);
}

static bool marker_matches(const PackDesc &p) {
    FILE *f = fopen(p.markerFs, "rb");
    if (!f) return false;
    char buf[96];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    char *nl = strpbrk(buf, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(buf, p.sha) != 0) return false;
    uint32_t sz = 0;
    return file_size(p.finalFs, &sz) && sz == p.size && pack_header_ok(p);
}

static bool write_marker(const PackDesc &p) {
    mkdir(FS_ROOT "wiiu", 0777);
    mkdir(FS_ROOT STORE_PACK_BASE_REL, 0777);
    FILE *f = fopen(p.markerFs, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "%s\n", p.sha) > 0;
    ok = fclose(f) == 0 && ok;
    return ok;
}

static void remove_file(const char *path) {
    if (path && path[0]) remove(path);
}

// ---------------------------------------------------------------------------
// Thread state (shared plugin memory: the eShop progress helpers update it)
// ---------------------------------------------------------------------------
static OSThread s_thread __attribute__((aligned(16)));
static uint8_t *s_stack = nullptr;
static volatile bool s_run = false, s_started = false, s_paused = false, s_busy = false, s_ready = false;
static volatile bool s_artReady = false, s_failed = false, s_stageArt = false, s_artNotifyPending = false;
static volatile uint32_t s_got = 0, s_etaSec = 0, s_dlTotal = 0;
static volatile int s_phase = STORE_PACK_PHASE_IDLE;
static volatile uint32_t s_phaseDone = 0, s_phaseTotal = 0, s_phasePct = 0;
static OSTime s_attemptT0 = 0;
static uint32_t s_attemptGot0 = 0;
static NotificationModuleHandle s_note = 0;
static bool s_noteOn = false;
static OSTime s_noteT = 0;
static int s_notePhase = -1;
static bool s_noteStage = false;
static uint32_t s_notePc = 0xFFFFFFFFu, s_noteMin = 0xFFFFFFFFu;

static bool keep_going() { return s_run && !s_paused; }

struct PausedFileCtx {
    FILE *f;
    bool aborted;
};

// Read callback for index validation and resume checks: stops as soon as the Menu loses the
// foreground, so the eShop never starts while the Menu is still reading the SD card.
static bool file_read_at_pause(void *ctx, uint32_t off, void *out, uint32_t len) {
    PausedFileCtx *c = (PausedFileCtx *) ctx;
    if (!keep_going()) {
        c->aborted = true;
        return false;
    }
    FILE *f = c->f;
    if (!f || fseek(f, (long) off, SEEK_SET) != 0) return false;
    if (fread(out, 1, len, f) != len) return false;
    if (!keep_going()) {
        c->aborted = true;
        return false;
    }
    return true;
}

static void wait_ms(uint32_t ms) {
    uint32_t waited = 0;
    while (s_run && !s_paused && waited < ms) { // an applet taking the screen ends the wait
        OSSleepTicks(OSMillisecondsToTicks(100));
        waited += 100;
    }
}

// ---------------------------------------------------------------------------
// Setup progress and live notification
// ---------------------------------------------------------------------------
static void phase_set(int phase, uint32_t done, uint32_t total) {
    if (total == 0) total = 1;
    if (done > total) done = total;
    __atomic_store_n(&s_phase, phase, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_phaseDone, done, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_phaseTotal, total, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_phasePct, (uint32_t) ((uint64_t) done * 100ull / total), __ATOMIC_SEQ_CST);
}

static void progress_set(uint32_t got, uint32_t total) {
    if (total == 0) total = 1;
    if (got > total) got = total;
    __atomic_store_n(&s_dlTotal, total, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_got, got, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_DOWNLOAD, got, total);
}

static void progress_clear() {
    __atomic_store_n(&s_got, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_IDLE, 0, 1);
}

static void note_forget() {
    s_noteOn = false;
    s_note = 0;
    s_notePhase = -1;
    s_noteStage = false;
    s_notePc = 0xFFFFFFFFu;
    s_noteMin = 0xFFFFFFFFu;
}

static void note_show(const char *text) {
    if (!text || !text[0]) return;
    if (!s_noteOn) {
        s_note = 0;
        if (NotificationModule_AddDynamicNotification(text, &s_note) == NOTIFICATION_MODULE_RESULT_SUCCESS) s_noteOn = true;
    } else if (NotificationModule_UpdateDynamicNotificationText(s_note, text) != NOTIFICATION_MODULE_RESULT_SUCCESS) {
        // The eShop (or another app) took the foreground and removed the notification.
        s_noteOn = false;
        s_note = 0;
        if (NotificationModule_AddDynamicNotification(text, &s_note) == NOTIFICATION_MODULE_RESULT_SUCCESS) s_noteOn = true;
    }
}

static void note_update(bool force) {
    if (s_paused || !s_run) return;
    const int phase = s_phase;
    const bool art = s_stageArt;
    const uint32_t pc = s_phasePct;
    const uint32_t mins = phase == STORE_PACK_PHASE_DOWNLOAD && s_etaSec ? (s_etaSec + 59) / 60 : 0;
    OSTime now = OSGetTime();
    if (!force && art == s_noteStage && phase == s_notePhase && pc == s_notePc && mins == s_noteMin) return;
    if (!force && s_noteT != 0 && OSTicksToMilliseconds(now - s_noteT) < 1000) return;
    char t[192];
    if (art) {
        if (phase == STORE_PACK_PHASE_READY || phase == STORE_PACK_PHASE_FINISH)
            snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_ART_READY));
        else if (phase == STORE_PACK_PHASE_CHECK)
            snprintf(t, sizeof(t), tr(STR_NOTE_STORE_ART_CHECK), (unsigned) pc);
        else if (phase == STORE_PACK_PHASE_DOWNLOAD && mins > 0)
            snprintf(t, sizeof(t), tr(STR_NOTE_STORE_ART_PROGRESS), (unsigned) pc, (unsigned) mins);
        else if (phase == STORE_PACK_PHASE_DOWNLOAD)
            snprintf(t, sizeof(t), tr(STR_NOTE_STORE_ART_DOWNLOAD), (unsigned) pc);
        else
            snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_ART_START));
    } else if (phase == STORE_PACK_PHASE_FINISH || phase == STORE_PACK_PHASE_READY)
        snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_FINISH));
    else if (phase == STORE_PACK_PHASE_CHECK)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_CHECK), (unsigned) pc);
    else if (phase == STORE_PACK_PHASE_DOWNLOAD && mins > 0)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_PROGRESS), (unsigned) pc, (unsigned) mins);
    else if (phase == STORE_PACK_PHASE_DOWNLOAD)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_DOWNLOAD), (unsigned) pc);
    else
        snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_START));
    note_show(t);
    s_noteT = now;
    s_noteStage = art;
    s_notePhase = phase;
    s_notePc = pc;
    s_noteMin = mins;
}

static void note_failed() {
    char t[192];
    snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_FAILED));
    s_noteT = OSGetTime();
    s_notePhase = -1;
    s_noteStage = s_stageArt;
    s_notePc = 0xFFFFFFFFu;
    s_noteMin = 0xFFFFFFFFu;
    note_show(t);
}

static void note_art_retry() {
    if (s_paused || !s_run) return;
    char t[192];
    snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_ART_RETRY));
    s_noteT = OSGetTime();
    s_notePhase = -1;
    s_noteStage = true;
    s_notePc = 0xFFFFFFFFu;
    s_noteMin = 0xFFFFFFFFu;
    note_show(t);
}

static void note_finish() {
    if (!s_noteOn) return;
    NotificationModule_FinishDynamicNotification(s_note, 0.2f);
    s_noteOn = false;
    s_note = 0;
}

// Shown when another applet takes the screen before the core pack is ready: held until it can
// be shown, so the user sees it even if the eShop stays on its own loading screen.
static void note_paused() {
    char t[192];
    const int phase = s_phase;
    if (phase == STORE_PACK_PHASE_CHECK) {
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_PAUSED_CHECK), (unsigned) s_phasePct);
    } else if (phase == STORE_PACK_PHASE_DOWNLOAD && s_etaSec) {
        const uint32_t mins = (s_etaSec + 59) / 60;
        if (mins > 0) snprintf(t, sizeof(t), tr(STR_NOTE_STORE_PAUSED), (unsigned) s_phasePct, (unsigned) mins);
        else snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_PAUSED_PLAIN));
    } else {
        snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_PAUSED_PLAIN));
    }
    NMColor tc{255, 255, 255, 255};
    NMColor bg{32, 32, 32, 235};
    NotificationModule_AddInfoNotificationEx(t, 10.0f, tc, bg, nullptr, nullptr, true);
}

static void pack_progress_cb(uint32_t got, void *) {
    const uint32_t total = s_dlTotal;
    progress_set(got, total);
    if (got < s_attemptGot0) { // the server sent the file from the start again
        s_attemptGot0 = 0;
        s_attemptT0 = OSGetTime();
    }
    const uint32_t db = got > s_attemptGot0 ? got - s_attemptGot0 : 0;
    const uint64_t ms = s_attemptT0 ? OSTicksToMilliseconds(OSGetTime() - s_attemptT0) : 0;
    if (db >= 32768 && ms >= 1000) {
        const uint64_t remain = total > got ? total - got : 0;
        uint64_t eta = remain * (ms / 1000) / db;
        if (eta > 0) eta++;
        if (eta > 86400) eta = 86400;
        __atomic_store_n(&s_etaSec, (uint32_t) eta, __ATOMIC_SEQ_CST);
    }
    note_update(false);
}

static bool sha256_file(const char *path, uint32_t total, char out[65], bool *paused) {
    if (paused) *paused = false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (total == 0) {
        uint32_t sz = 0;
        if (file_size(path, &sz) && sz > 0) total = sz;
    }
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_CHECK, 0, total);
    note_update(true);
    Sha256 c;
    sha256_init(c);
    uint8_t buf[8192];
    bool ok = true;
    uint32_t done = 0, last = 0;
    for (;;) {
        if (!keep_going()) {
            if (paused) *paused = true;
            ok = false;
            break;
        }
        size_t n = fread(buf, 1, sizeof(buf), f);
        if (n > 0) {
            sha256_update(c, buf, n);
            done += (uint32_t) n;
            if (done - last >= 262144u) { // update the check bar about every 256 KiB
                last = done;
                phase_set(STORE_PACK_PHASE_CHECK, done, total);
                note_update(false);
            }
        }
        if (n < sizeof(buf)) {
            if (ferror(f)) ok = false;
            break;
        }
    }
    fclose(f);
    if (ok) {
        phase_set(STORE_PACK_PHASE_CHECK, total, total);
        sha256_hex(c, out);
    }
    return ok;
}

static bool sha256_matches(const char *path, uint32_t total, const char *want, bool *paused) {
    char hex[65];
    if (!sha256_file(path, total, hex, paused)) return false;
    return strcmp(hex, want) == 0;
}

// Returns 1 = valid, 0 = paused (try again when foreground returns), -1 = invalid.
static int validate_pack_file(const PackDesc &p, const char *path, bool *pausedOut) {
    if (pausedOut) *pausedOut = false;
    if (!keep_going()) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t raw[STORE_PACK_HEADER_SIZE];
    bool ok = fread(raw, 1, sizeof(raw), f) == sizeof(raw);
    StorePackHeader h;
    ok = ok && store_pack_header_parse(raw, &h) && store_pack_header_matches(&h, p.size, p.files, p.buckets);
    if (ok) {
        uint32_t cap = h.hashBuckets * 2u;
        uint8_t *hash = (uint8_t *) malloc(cap);
        if (!hash) ok = false;
        else {
            PausedFileCtx pc{f, false};
            ok = store_pack_validate(file_read_at_pause, &pc, &h, hash, cap);
            free(hash);
            if (pc.aborted) {
                fclose(f);
                if (pausedOut) *pausedOut = true;
                return 0;
            }
        }
    }
    fclose(f);
    return ok ? 1 : -1;
}

// Returns 1 = pack ready, 0 = paused (try again when foreground returns), -1 = retry later.
static int setup_pack(const PackDesc &p, bool *pausedOut) {
    if (pausedOut) *pausedOut = false;
    if (marker_matches(p)) return 1;
    if (!keep_going()) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    mkdir(FS_ROOT "wiiu", 0777);
    mkdir(FS_ROOT STORE_PACK_BASE_REL, 0777);

    // A complete final pack without a valid marker (power loss after rename, or a damaged
    // marker): check it again and rewrite the marker instead of downloading it again.
    uint32_t finalSize = 0;
    if (file_size(p.finalFs, &finalSize)) {
        if (finalSize == p.size) {
            bool paused = false;
            bool hashOk = sha256_matches(p.finalFs, p.size, p.sha, &paused);
            if (paused) {
                if (pausedOut) *pausedOut = true;
                return 0;
            }
            if (hashOk) {
                bool vpaused = false;
                int vr = validate_pack_file(p, p.finalFs, &vpaused);
                if (vr == 0) {
                    if (pausedOut) *pausedOut = true;
                    return 0;
                }
                if (vr == 1) {
                    if (!keep_going()) {
                        if (pausedOut) *pausedOut = true;
                        return 0;
                    }
                    if (write_marker(p)) return 1;
                    diag("store-pack: cannot write the %s ready marker", p.name);
                    return -1;
                }
                diag("store-pack: %s index check failed after a valid SHA-256; keeping the file for retry", p.name);
                return -1;
            }
        }
        remove_file(p.finalFs);
        remove_file(p.markerFs);
    }

    uint32_t partSize = 0;
    if (!file_size(p.partFs, &partSize)) partSize = 0;
    if (partSize > p.size) {
        remove_file(p.partFs);
        partSize = 0;
    }
    if (partSize == p.size) {
        bool paused = false;
        bool hashOk = sha256_matches(p.partFs, p.size, p.sha, &paused);
        if (paused) {
            if (pausedOut) *pausedOut = true;
            return 0;
        }
        if (!keep_going()) {
            if (pausedOut) *pausedOut = true;
            return 0;
        }
        if (hashOk) {
            bool vpaused = false;
            int vr = validate_pack_file(p, p.partFs, &vpaused);
            if (vr == 0) {
                if (pausedOut) *pausedOut = true;
                return 0;
            }
            if (vr == 1) {
                if (!keep_going()) {
                    if (pausedOut) *pausedOut = true;
                    return 0;
                }
                remove_file(p.finalFs);
                if (rename(p.partFs, p.finalFs) == 0) {
                    if (write_marker(p)) return 1;
                    diag("store-pack: cannot write the %s ready marker", p.name);
                    return -1;
                }
                diag("store-pack: cannot rename the %s download", p.name);
                return -1;
            }
            diag("store-pack: %s index check failed after a valid SHA-256; keeping the part for retry", p.name);
            return -1;
        }
        diag("store-pack: %s download failed the check; downloading it again", p.name);
        remove_file(p.partFs);
        progress_clear();
        partSize = 0;
    }

    if (!keep_going()) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    uint32_t resume = 0;
    if (partSize > 0) {
        FILE *pf = fopen(p.partFs, "rb");
        if (pf) {
            PausedFileCtx pc{pf, false};
            int rr = store_pack_resume_offset(file_read_at_pause, &pc, p.size, partSize, &resume, nullptr);
            fclose(pf);
            if (pc.aborted) {
                if (pausedOut) *pausedOut = true;
                return 0;
            }
            if (rr < 0) {
                remove_file(p.partFs);
                partSize = 0;
                resume = 0;
            }
        } else {
            partSize = 0;
        }
    }
    (void) partSize; // resume may be earlier than the file size when a torn tail is dropped

    s_attemptT0 = OSGetTime();
    s_attemptGot0 = resume;
    progress_set(resume, p.size);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    note_update(true);
    int status = 0, detail = 0;
    int r = https_download_file(p.host, p.urlPath, p.partFs, resume, p.size, keep_going, pack_progress_cb, nullptr,
                                &status, &detail);
    if (r == HTTPS_FILE_PAUSED) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    if (r != HTTPS_FILE_OK) {
        // A partial file from a different pack can make the server reject the Range request.
        if (resume > 0 && (status == 416 || r == HTTPS_FILE_TOO_BIG)) {
            remove_file(p.partFs);
            progress_clear();
        }
        diag("store-pack: %s download failed (%d, HTTP %d, detail %d)", p.name, r, status, detail);
        return -1;
    }
    uint32_t got = 0;
    if (!file_size(p.partFs, &got) || got != p.size) {
        if (got > 0 && got < p.size) progress_set(got, p.size);
        else progress_clear();
        __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
        diag("store-pack: %s size mismatch (%u of %u bytes)", p.name, got, p.size);
        return -1;
    }
    progress_set(p.size, p.size);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    if (!keep_going()) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    bool hashPaused = false;
    bool hashOk = sha256_matches(p.partFs, p.size, p.sha, &hashPaused);
    if (hashPaused) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    if (!hashOk) {
        diag("store-pack: %s SHA-256 mismatch after download", p.name);
        remove_file(p.partFs);
        progress_clear();
        return -1;
    }
    if (!keep_going()) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    phase_set(STORE_PACK_PHASE_FINISH, 1, 1);
    note_update(true);
    bool vpaused = false;
    int vr = validate_pack_file(p, p.partFs, &vpaused);
    if (vr == 0) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    if (vr < 0) {
        diag("store-pack: %s index validation failed after a valid SHA-256; keeping the part for retry", p.name);
        return -1;
    }
    if (!keep_going()) {
        if (pausedOut) *pausedOut = true;
        return 0;
    }
    remove_file(p.finalFs);
    if (rename(p.partFs, p.finalFs) != 0) {
        diag("store-pack: cannot rename the %s download", p.name);
        return -1;
    }
    if (!write_marker(p)) {
        diag("store-pack: cannot write the %s ready marker", p.name);
        return -1;
    }
    return 1;
}

static void note_core_ready() {
    note_finish();
    note_forget();
    NotificationModule_AddInfoNotification(tr(STR_NOTE_STORE_READY));
}

static void note_art_ready() {
    note_finish();
    note_forget();
    NotificationModule_AddInfoNotification(tr(STR_NOTE_STORE_ART_READY));
}

// Returns 1 = both packs ready, 0 = paused, -1 = retry later.
static int setup_once() {
    bool coreWasReady = __atomic_load_n(&s_ready, __ATOMIC_SEQ_CST);
    if (!coreWasReady) {
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_stageArt, false, __ATOMIC_SEQ_CST);
        if (marker_matches(CORE)) {
            __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
            coreWasReady = true;
        } else {
            bool paused = false;
            int r = setup_pack(CORE, &paused);
            if (r == 0) return 0;
            if (r < 0) return -1;
            __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
            __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
            __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
            phase_set(STORE_PACK_PHASE_READY, 1, 1);
            diag("store-pack: core pack ready (%u files, %u bytes)", (unsigned) CORE.files, (unsigned) CORE.size);
            note_core_ready();
        }
    }

    if (!__atomic_load_n(&s_artReady, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&s_stageArt, true, __ATOMIC_SEQ_CST);
        if (marker_matches(ART)) {
            __atomic_store_n(&s_artReady, true, __ATOMIC_SEQ_CST);
            phase_set(STORE_PACK_PHASE_READY, 1, 1);
            note_art_ready();
            s_artNotifyPending = false;
            return 1;
        }
        bool paused = false;
        int r = setup_pack(ART, &paused);
        if (r == 0) return 0;
        if (r < 0) return -1;
        __atomic_store_n(&s_artReady, true, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
        phase_set(STORE_PACK_PHASE_READY, 1, 1);
        diag("store-pack: artwork pack ready (%u files, %u bytes)", (unsigned) ART.files, (unsigned) ART.size);
        note_art_ready();
        s_artNotifyPending = false;
    } else if (s_artNotifyPending && coreWasReady) {
        // Artwork finished in the eShop's background downloader while the Menu was paused.
        s_artNotifyPending = false;
        note_art_ready();
    }
    return 1;
}

static int store_pack_main(int, const char **) {
    wait_ms(10000);
    unsigned tries = 0;
    while (s_run) {
        if (s_paused) {
            OSSleepTicks(OSMillisecondsToTicks(250));
            continue;
        }
        __atomic_store_n(&s_busy, true, __ATOMIC_SEQ_CST);
        if (s_paused || !s_run) {
            __atomic_store_n(&s_busy, false, __ATOMIC_SEQ_CST);
            continue;
        }
        int r = setup_once();
        __atomic_store_n(&s_busy, false, __ATOMIC_SEQ_CST);
        if (r == 1) {
            // Stay alive after both packs are ready. If the eShop found a damaged core or
            // artwork pack, its local server cleared the shared ready flag and removed the
            // marker; the next menu-resume loop verifies and repairs the pack. This also
            // covers an invalidation while an artwork download/setup was still running.
            tries = 0;
            while (s_run && !s_paused && __atomic_load_n(&s_ready, __ATOMIC_SEQ_CST) &&
                   __atomic_load_n(&s_artReady, __ATOMIC_SEQ_CST))
                OSSleepTicks(OSMillisecondsToTicks(200));
            continue;
        }
        if (r == 0) {
            wait_ms(1000);
            continue;
        }
        if (!__atomic_load_n(&s_ready, __ATOMIC_SEQ_CST)) {
            __atomic_store_n(&s_failed, true, __ATOMIC_SEQ_CST);
            note_failed();
        } else {
            diag("store-pack: artwork attempt failed (kept the partial download for retry)");
            note_art_retry();
        }
        tries++;
        wait_ms(tries < 4 ? 15000 : 60000);
    }
    s_run = false;
    return 0;
}

static void clean_legacy_files() {
    // Files from the old extraction setup. The old store/ folder is left alone: it is unused.
    remove_file(FS_ROOT STORE_PACK_BASE_REL "/store.pack");
    remove_file(FS_ROOT STORE_PACK_BASE_REL "/store.pack.part");
    remove_file(FS_ROOT STORE_PACK_BASE_REL "/.store-unpack-a");
    remove_file(FS_ROOT STORE_PACK_BASE_REL "/.store-unpack-b");
}

void store_pack_start() {
    if (!g_cfg.enabled) return;
    if (__atomic_load_n(&s_ready, __ATOMIC_SEQ_CST) && __atomic_load_n(&s_artReady, __ATOMIC_SEQ_CST)) return;
    if (s_started) return;
    clean_legacy_files();
    bool coreReady = marker_matches(CORE);
    bool artReady = coreReady && marker_matches(ART);
    __atomic_store_n(&s_ready, coreReady, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_artReady, artReady, __ATOMIC_SEQ_CST);
    if (coreReady && artReady) {
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_got, (uint32_t) STORE_CORE_SIZE, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
        phase_set(STORE_PACK_PHASE_READY, 1, 1);
        s_artNotifyPending = false;
        return;
    }
    if (coreReady) {
        __atomic_store_n(&s_stageArt, true, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_got, 0, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
        phase_set(STORE_PACK_PHASE_IDLE, 0, 1);
    } else {
        __atomic_store_n(&s_stageArt, false, __ATOMIC_SEQ_CST);
        s_attemptT0 = 0;
        s_attemptGot0 = 0;
        progress_clear();
    }
    note_forget();
    if (!s_stack) s_stack = (uint8_t *) memalign(16, PACK_STACK_SIZE);
    if (!s_stack) return;
    s_run = true;
    s_paused = false;
    if (!OSCreateThread(&s_thread, (OSThreadEntryPointFn) store_pack_main, 0, nullptr, s_stack + PACK_STACK_SIZE,
                        PACK_STACK_SIZE, 25, OS_THREAD_ATTRIB_AFFINITY_ANY)) {
        s_run = false;
        return;
    }
    OSSetThreadName(&s_thread, "The Wii U eShop store pack");
    s_started = true;
    OSResumeThread(&s_thread);
    note_update(true); // show the setup (or extra artwork) notice as soon as the Menu is ready
}

void store_pack_stop() {
    if (!s_started) return;
    s_run = false;
    int r;
    OSJoinThread(&s_thread, &r);
    s_started = false;
    s_artNotifyPending = false;
    note_forget();
}

void store_pack_pause(bool paused) {
    bool was = __atomic_load_n(&s_paused, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_paused, paused, __ATOMIC_SEQ_CST);
    if (paused) {
        if (!was && s_started) {
            note_forget();
            if (!__atomic_load_n(&s_ready, __ATOMIC_SEQ_CST)) note_paused(); // held until shown
            else if (!__atomic_load_n(&s_artReady, __ATOMIC_SEQ_CST)) s_artNotifyPending = true;
        }
        // Let an in-flight download observe the pause before the applet takes the SD card.
        OSTime start = OSGetTime();
        while (__atomic_load_n(&s_busy, __ATOMIC_SEQ_CST) && OSTicksToMilliseconds(OSGetTime() - start) < 1000)
            OSSleepTicks(OSMillisecondsToTicks(10));
    } else if (was) {
        note_forget();
        // A damaged pack may have cleared its shared ready flag while the eShop was open
        // (local_server pack_invalidate_locked): restart setup/repair if no thread is running.
        // A running thread checks the shared flags on its next loop (the idle loop wakes when
        // a flag becomes false), so a core repair also happens while artwork work is active.
        if (!s_started && g_cfg.enabled && (!__atomic_load_n(&s_ready, __ATOMIC_SEQ_CST) ||
                                             !__atomic_load_n(&s_artReady, __ATOMIC_SEQ_CST)))
            store_pack_start();
    }
}

bool store_pack_ready() {
    return __atomic_load_n(&s_ready, __ATOMIC_SEQ_CST);
}

bool store_pack_art_ready() {
    return __atomic_load_n(&s_artReady, __ATOMIC_SEQ_CST);
}

bool store_pack_failed() {
    return __atomic_load_n(&s_failed, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_got_bytes() {
    return __atomic_load_n(&s_got, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_total_bytes() {
    return (uint32_t) STORE_CORE_SIZE;
}

uint32_t store_pack_eta_seconds() {
    return __atomic_load_n(&s_etaSec, __ATOMIC_SEQ_CST);
}

int store_pack_phase() {
    return __atomic_load_n(&s_phase, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_phase_done() {
    return __atomic_load_n(&s_phaseDone, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_phase_percent() {
    return __atomic_load_n(&s_phasePct, __ATOMIC_SEQ_CST);
}

// eShop process: the local server's low-priority artwork downloader updates the same shared
// progress fields, so the Menu shows the current state when it gets the screen back.
void store_pack_eshop_art_download(uint32_t got) {
    __atomic_store_n(&s_stageArt, true, __ATOMIC_SEQ_CST);
    progress_set(got, (uint32_t) STORE_ART_SIZE);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
}

void store_pack_eshop_art_check(uint32_t done, uint32_t total) {
    __atomic_store_n(&s_stageArt, true, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_CHECK, done, total);
}

void store_pack_eshop_art_ready() {
    __atomic_store_n(&s_stageArt, true, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_artReady, true, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_got, (uint32_t) STORE_ART_SIZE, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_READY, 1, 1);
}

void store_pack_eshop_core_bad() {
    __atomic_store_n(&s_ready, false, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_IDLE, 0, 1);
}

void store_pack_eshop_art_bad() {
    __atomic_store_n(&s_stageArt, true, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_artReady, false, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
}
