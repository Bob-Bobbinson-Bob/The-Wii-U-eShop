#include "store_pack.h"
#include "store_pack_data.h"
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

#define PACK_BASE_FS   "fs:/vol/external01/wiiu/wiiu-eshop"
#define PACK_STORE_FS  PACK_BASE_FS "/store"
#define PACK_FILE_FS   PACK_BASE_FS "/store.pack"
#define PACK_PART_FS   PACK_BASE_FS "/store.pack.part"
#define PACK_MARKER_FS PACK_STORE_FS "/.pack-ready"
#define PACK_CP_A_FS   PACK_BASE_FS "/.store-unpack-a"
#define PACK_CP_B_FS   PACK_BASE_FS "/.store-unpack-b"
#define PACK_STACK_SIZE 0x10000

// Same rules as store_rel_ok() in local_server.cpp: plain relative path below store/.
static bool pack_path_ok(const char *rel) {
    size_t n = strlen(rel);
    if (n == 0 || n > 120 || rel[0] == '.' || rel[0] == '/') return false;
    for (size_t i = 0; i < n; i++) {
        char ch = rel[i];
        bool plain = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                     ch == '.' || ch == '_' || ch == '-' || ch == '/';
        if (!plain) return false;
        if (ch == '/' && (i + 1 == n || rel[i + 1] == '/' || rel[i + 1] == '.')) return false;
    }
    return true;
}

static bool file_size(const char *path, uint32_t *out) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < 0) return false;
    *out = (uint32_t) st.st_size;
    return true;
}

static bool file_nonempty(const char *path) {
    uint32_t size = 0;
    return file_size(path, &size) && size > 0;
}

static bool marker_matches() {
    FILE *f = fopen(PACK_MARKER_FS, "rb");
    if (!f) return false;
    char buf[96];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    char *nl = strpbrk(buf, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(buf, STORE_PACK_SHA256) != 0) return false;
    return file_nonempty(PACK_STORE_FS "/css/minified/index.css") &&
           file_nonempty(PACK_STORE_FS "/meta/index.json") &&
           file_nonempty(PACK_STORE_FS "/data/videos.json");
}

static bool write_marker() {
    FILE *f = fopen(PACK_MARKER_FS, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "%s\n", STORE_PACK_SHA256) > 0;
    ok = fclose(f) == 0 && ok;
    return ok;
}

// ---------------------------------------------------------------------------
// Thread state (same pattern as assets.cpp)
// ---------------------------------------------------------------------------
static OSThread s_thread __attribute__((aligned(16)));
static uint8_t *s_stack = nullptr;
static volatile bool s_run = false, s_started = false, s_paused = false, s_busy = false, s_ready = false;
static volatile bool s_failed = false;
static volatile uint32_t s_got = 0, s_etaSec = 0;
static volatile int s_phase = STORE_PACK_PHASE_IDLE;
static volatile uint32_t s_phaseDone = 0, s_phaseTotal = 0, s_phasePct = 0;
static OSTime s_attemptT0 = 0;
static uint32_t s_attemptGot0 = 0;
static NotificationModuleHandle s_note = 0;
static bool s_noteOn = false;
static OSTime s_noteT = 0;
static int s_notePhase = -1;
static uint32_t s_notePc = 0xFFFFFFFFu, s_noteMin = 0xFFFFFFFFu, s_noteDone = 0xFFFFFFFFu;

static bool keep_going() { return s_run && !s_paused; }

static void wait_ms(uint32_t ms) {
    uint32_t waited = 0;
    while (s_run && !s_paused && waited < ms) { // an applet taking the screen ends the wait
        OSSleepTicks(OSMillisecondsToTicks(100));
        waited += 100;
    }
}

// ---------------------------------------------------------------------------
// Setup progress and live notification (shared plugin memory)
// ---------------------------------------------------------------------------
static void phase_set(int phase, uint32_t done, uint32_t total) {
    if (total == 0) total = 1;
    if (done > total) done = total;
    __atomic_store_n(&s_phase, phase, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_phaseDone, done, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_phaseTotal, total, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_phasePct, (uint32_t) ((uint64_t) done * 100ull / total), __ATOMIC_SEQ_CST);
}

static void progress_set(uint32_t got) {
    const uint32_t total = (uint32_t) STORE_PACK_SIZE;
    if (got > total) got = total;
    __atomic_store_n(&s_got, got, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_DOWNLOAD, got, total);
}

static void progress_ready() {
    __atomic_store_n(&s_got, (uint32_t) STORE_PACK_SIZE, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_READY, 1, 1);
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
    s_notePc = 0xFFFFFFFFu;
    s_noteMin = 0xFFFFFFFFu;
    s_noteDone = 0xFFFFFFFFu;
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
    const uint32_t pc = s_phasePct;
    const uint32_t done = s_phaseDone;
    const bool hasEta = phase == STORE_PACK_PHASE_DOWNLOAD || phase == STORE_PACK_PHASE_UNPACK;
    const uint32_t mins = hasEta && s_etaSec ? (s_etaSec + 59) / 60 : 0;
    OSTime now = OSGetTime();
    if (!force && phase == s_notePhase && pc == s_notePc && mins == s_noteMin && done == s_noteDone) return;
    if (!force && s_noteT != 0 && OSTicksToMilliseconds(now - s_noteT) < 1000) return;
    char t[192];
    if (phase == STORE_PACK_PHASE_FINISH || phase == STORE_PACK_PHASE_READY)
        snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_FINISH));
    else if (phase == STORE_PACK_PHASE_CHECK)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_CHECK), (unsigned) pc);
    else if (phase == STORE_PACK_PHASE_UNPACK && mins > 0)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_UNPACK_ETA), (unsigned) pc, (unsigned) done, (unsigned) s_phaseTotal,
                 (unsigned) mins);
    else if (phase == STORE_PACK_PHASE_UNPACK)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_UNPACK), (unsigned) pc, (unsigned) done, (unsigned) s_phaseTotal);
    else if (phase == STORE_PACK_PHASE_DOWNLOAD && mins > 0)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_PROGRESS), (unsigned) pc, (unsigned) mins);
    else if (phase == STORE_PACK_PHASE_DOWNLOAD)
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_DOWNLOAD), (unsigned) pc);
    else
        snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_START));
    note_show(t);
    s_noteT = now;
    s_notePhase = phase;
    s_notePc = pc;
    s_noteMin = mins;
    s_noteDone = done;
}

static void note_failed() {
    char t[192];
    snprintf(t, sizeof(t), "%s", tr(STR_NOTE_STORE_FAILED));
    s_noteT = OSGetTime();
    s_notePhase = -1;
    s_notePc = 0xFFFFFFFFu;
    s_noteMin = 0xFFFFFFFFu;
    s_noteDone = 0xFFFFFFFFu;
    note_show(t);
}

static void note_finish() {
    if (!s_noteOn) return;
    NotificationModule_FinishDynamicNotification(s_note, 0.2f);
    s_noteOn = false;
    s_note = 0;
}

// Shown when another applet takes the screen: held until it can be shown, so the user sees it
// even if the eShop stays on its own loading screen.
static void note_paused() {
    char t[192];
    const int phase = s_phase;
    if (phase == STORE_PACK_PHASE_CHECK) {
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_PAUSED_CHECK), (unsigned) s_phasePct);
    } else if (phase == STORE_PACK_PHASE_UNPACK) {
        snprintf(t, sizeof(t), tr(STR_NOTE_STORE_PAUSED_UNPACK), (unsigned) s_phasePct);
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
    progress_set(got);
    if (got < s_attemptGot0) { // the server sent the file from the start again
        s_attemptGot0 = 0;
        s_attemptT0 = OSGetTime();
    }
    const uint32_t total = (uint32_t) STORE_PACK_SIZE;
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

static bool sha256_file(const char *path, char out[65], bool *paused) {
    if (paused) *paused = false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint32_t total = (uint32_t) STORE_PACK_SIZE;
    uint32_t size = 0;
    if (file_size(path, &size) && size > 0) total = size;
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

static bool sha256_matches(const char *path, bool *paused) {
    char hex[65];
    if (!sha256_file(path, hex, paused)) return false;
    return strcmp(hex, STORE_PACK_SHA256) == 0;
}

// ---------------------------------------------------------------------------
// Pack extraction
// ---------------------------------------------------------------------------
static char s_lastDir[128];

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t) ((uint16_t) p[0] | ((uint16_t) p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static bool ensure_parent_dirs(const char *rel) {
    const char *slash = strrchr(rel, '/');
    if (!slash) {
        s_lastDir[0] = '\0';
        return true;
    }
    size_t dl = (size_t) (slash - rel);
    if (dl >= sizeof(s_lastDir)) return false;
    if (s_lastDir[0] && strlen(s_lastDir) == dl && memcmp(s_lastDir, rel, dl) == 0) return true;
    char p[256];
    int n = snprintf(p, sizeof(p), PACK_STORE_FS "/%.*s", (int) dl, rel);
    if (n <= 0 || n >= (int) sizeof(p)) return false;
    size_t base = strlen(PACK_STORE_FS);
    for (size_t i = base + 1; p[i]; i++) {
        if (p[i] == '/') {
            p[i] = '\0';
            mkdir(p, 0777);
            p[i] = '/';
        }
    }
    mkdir(p, 0777);
    memcpy(s_lastDir, rel, dl);
    s_lastDir[dl] = '\0';
    return true;
}

// Unpack checkpoints: two small files are written in turn, so a power loss or a failed
// write keeps the other (last good) checkpoint. Each stores the pack SHA, completed file
// count, the pack position after that file, and that file's size and path. A checkpoint is
// only used when its record is complete (newlines and END marker) and the file it names
// still exists on the SD card with the same size.
static int s_cpNext = 0;

static bool checkpoint_load_slot(const char *path, uint32_t *count, uint32_t *offset,
                                 uint32_t *lastSize, char *lastRel, size_t relCap) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char sha[96], nums[256], end[16];
    bool ok = fgets(sha, sizeof(sha), f) != nullptr && fgets(nums, sizeof(nums), f) != nullptr &&
              fgets(end, sizeof(end), f) != nullptr;
    fclose(f);
    if (!ok || !strchr(sha, '\n') || !strchr(nums, '\n') || !strchr(end, '\n')) return false;
    char *nl = strpbrk(sha, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(sha, STORE_PACK_SHA256) != 0) return false;
    nl = strpbrk(end, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(end, "END") != 0) return false;
    unsigned c = 0, o = 0, sz = 0;
    char rel[128] = "";
    if (sscanf(nums, "%u %u %u %127s", &c, &o, &sz, rel) != 4) return false;
    if (c > (unsigned) STORE_PACK_FILES || o > (unsigned) STORE_PACK_SIZE) return false;
    if (c == 0) {
        if (o != 8 || sz != 0 || strcmp(rel, "-") != 0) return false;
    } else {
        if (o <= 8 || !pack_path_ok(rel)) return false;
        char fp[256];
        if (snprintf(fp, sizeof(fp), PACK_STORE_FS "/%s", rel) >= (int) sizeof(fp)) return false;
        struct stat st;
        if (stat(fp, &st) != 0 || st.st_size < 0 || (uint32_t) st.st_size != sz) return false;
    }
    if (lastRel && relCap) snprintf(lastRel, relCap, "%s", rel);
    *count = c;
    *offset = o;
    *lastSize = sz;
    return true;
}

static bool checkpoint_best(uint32_t *count, uint32_t *offset, uint32_t *lastSize,
                            char *lastRel, size_t relCap) {
    uint32_t ca = 0, oa = 0, sa = 0, cb = 0, ob = 0, sb = 0;
    char ra[128] = "", rb[128] = "";
    bool va = checkpoint_load_slot(PACK_CP_A_FS, &ca, &oa, &sa, ra, sizeof(ra));
    bool vb = checkpoint_load_slot(PACK_CP_B_FS, &cb, &ob, &sb, rb, sizeof(rb));
    if (!va && !vb) {
        s_cpNext = 0;
        return false;
    }
    if (va && (!vb || ca >= cb)) {
        *count = ca;
        *offset = oa;
        *lastSize = sa;
        if (lastRel && relCap) snprintf(lastRel, relCap, "%s", ra);
        s_cpNext = 1; // write the next checkpoint to the other slot
    } else {
        *count = cb;
        *offset = ob;
        *lastSize = sb;
        if (lastRel && relCap) snprintf(lastRel, relCap, "%s", rb);
        s_cpNext = 0;
    }
    return true;
}

static bool checkpoint_save(uint32_t count, uint32_t offset, uint32_t lastSize, const char *lastRel) {
    if (count > (uint32_t) STORE_PACK_FILES || offset > (uint32_t) STORE_PACK_SIZE) return false;
    const char *rel = "-";
    if (count > 0) {
        if (!lastRel || !pack_path_ok(lastRel)) return false;
        rel = lastRel;
    }
    const char *path = s_cpNext ? PACK_CP_B_FS : PACK_CP_A_FS;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "%s\n%u %u %u %s\nEND\n", STORE_PACK_SHA256, (unsigned) count, (unsigned) offset,
                      (unsigned) lastSize, rel) > 0;
    ok = fclose(f) == 0 && ok;
    if (ok) s_cpNext ^= 1;
    return ok;
}

static bool checkpoint_flush(uint32_t *savedCount, uint32_t *savedOff, uint32_t count, uint32_t offset,
                             uint32_t lastSize, const char *lastRel) {
    if (count == *savedCount && offset == *savedOff) return true;
    if (!checkpoint_save(count, offset, lastSize, lastRel)) return false;
    *savedCount = count;
    *savedOff = offset;
    return true;
}

static void checkpoint_clear() {
    remove(PACK_CP_A_FS);
    remove(PACK_CP_B_FS);
    s_cpNext = 0;
}

static bool extract_pack_pass(bool *paused, bool *restart) {
    if (paused) *paused = false;
    if (restart) *restart = false;
    FILE *in = fopen(PACK_FILE_FS, "rb");
    if (!in) return false;
    uint8_t head[8];
    bool ok = fread(head, 1, 8, in) == 8 && memcmp(head, STORE_PACK_MAGIC, 8) == 0;
    uint8_t tmp[8192];
    s_lastDir[0] = '\0';
    const uint32_t totalFiles = (uint32_t) STORE_PACK_FILES;
    uint32_t resumeCount = 0, resumeOffset = 8, lastSize = 0;
    char lastRel[128] = "";
    if (ok && checkpoint_best(&resumeCount, &resumeOffset, &lastSize, lastRel, sizeof(lastRel))) {
        if (fseek(in, (long) resumeOffset, SEEK_SET) != 0) {
            checkpoint_clear();
            resumeCount = 0;
            resumeOffset = 8;
            lastSize = 0;
            lastRel[0] = '\0';
            fseek(in, 8, SEEK_SET);
        }
    }
    uint32_t doneCount = resumeCount;
    uint32_t doneOff = resumeOffset; // pack position after the last completed file
    uint32_t savedCount = resumeCount, savedOff = resumeOffset;
    OSTime lastSaveT = OSGetTime();
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_UNPACK, doneCount, totalFiles);
    note_update(true);
    OSTime t0 = OSGetTime();
    bool parseError = false;
    while (ok) {
        if (!keep_going()) {
            checkpoint_flush(&savedCount, &savedOff, doneCount, doneOff, lastSize, lastRel);
            if (paused) *paused = true;
            ok = false;
            break;
        }
        uint8_t lenb[2], sizeb[4];
        if (fread(lenb, 1, 2, in) != 2) {
            parseError = true;
            ok = false;
            break;
        }
        uint16_t plen = rd16(lenb);
        if (plen == 0) {
            if (fgetc(in) != EOF) {
                parseError = true;
                ok = false;
            }
            break;
        }
        char rel[128];
        if (plen >= sizeof(rel) || fread(rel, 1, plen, in) != plen) {
            parseError = true;
            ok = false;
            break;
        }
        rel[plen] = '\0';
        if (!pack_path_ok(rel)) {
            parseError = true;
            ok = false;
            break;
        }
        if (fread(sizeb, 1, 4, in) != 4) {
            parseError = true;
            ok = false;
            break;
        }
        uint32_t size = rd32(sizeb);
        if (size > 16u * 1024u * 1024u) {
            parseError = true;
            ok = false;
            break;
        }
        if (!ensure_parent_dirs(rel)) {
            ok = false;
            break;
        }
        char dest[256];
        if (snprintf(dest, sizeof(dest), PACK_STORE_FS "/%s", rel) >= (int) sizeof(dest)) {
            parseError = true;
            ok = false;
            break;
        }
        FILE *out = fopen(dest, "wb");
        if (!out) {
            ok = false;
            break;
        }
        uint32_t left = size;
        bool wok = true;
        while (left > 0) {
            if (!keep_going()) {
                // This file is only partly written and is not in the checkpoint yet.
                checkpoint_flush(&savedCount, &savedOff, doneCount, doneOff, lastSize, lastRel);
                if (paused) *paused = true;
                wok = false;
                break;
            }
            uint32_t want = left < (uint32_t) sizeof(tmp) ? left : (uint32_t) sizeof(tmp);
            if (fread(tmp, 1, want, in) != want) {
                parseError = true;
                wok = false;
                break;
            }
            if (fwrite(tmp, 1, want, out) != want) {
                wok = false;
                break;
            }
            left -= want;
        }
        if (fclose(out) != 0) wok = false;
        if (!wok) {
            ok = false;
            break;
        }
        doneCount++;
        snprintf(lastRel, sizeof(lastRel), "%s", rel);
        lastSize = size;
        long pos = ftell(in);
        if (pos >= 0) doneOff = (uint32_t) pos;
        OSTime now = OSGetTime();
        if (doneCount == totalFiles) {
            __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
        } else {
            const uint32_t sessionDone = doneCount - resumeCount;
            if (sessionDone >= 16) { // estimate from the average speed of this attempt
                const uint64_t ms = OSTicksToMilliseconds(now - t0);
                if (ms >= 1000) {
                    const uint64_t remain = totalFiles > doneCount ? totalFiles - doneCount : 0;
                    uint64_t eta = remain * (ms / 1000) / sessionDone;
                    if (eta > 0) eta++;
                    if (eta > 86400) eta = 86400;
                    __atomic_store_n(&s_etaSec, (uint32_t) eta, __ATOMIC_SEQ_CST);
                }
            }
        }
        phase_set(STORE_PACK_PHASE_UNPACK, doneCount, totalFiles);
        note_update(false);
        if (doneCount < totalFiles &&
            (doneCount - savedCount >= 32 || OSTicksToMilliseconds(now - lastSaveT) >= 2000)) {
            if (checkpoint_flush(&savedCount, &savedOff, doneCount, doneOff, lastSize, lastRel)) lastSaveT = now;
        }
    }
    fclose(in);
    if (ok && doneCount != totalFiles) {
        parseError = true;
        ok = false;
    }
    if (!ok) checkpoint_flush(&savedCount, &savedOff, doneCount, doneOff, lastSize, lastRel);
    if (restart) {
        *restart = (!ok && !(paused && *paused) && parseError && resumeCount > 0 && doneCount == resumeCount);
    }
    return ok;
}

static bool extract_pack(bool *paused) {
    bool restart = false;
    bool ok = extract_pack_pass(paused, &restart);
    if (!ok && restart) {
        diag("store-pack: unpack checkpoint did not match, unpacking from the start");
        checkpoint_clear();
        if (paused) *paused = false;
        ok = extract_pack_pass(paused, &restart); // fresh start
    }
    return ok;
}

// Returns 1 = ready, 0 = paused (try again when foreground returns), -1 = retry later.
static int finish_setup() {
    if (!keep_going()) return 0;
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    phase_set(STORE_PACK_PHASE_FINISH, 1, 1);
    note_update(true);
    if (!write_marker()) {
        diag("store-pack: cannot write marker");
        return -1;
    }
    remove(PACK_FILE_FS);
    remove(PACK_PART_FS);
    checkpoint_clear();
    __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
    progress_ready();
    __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
    note_finish();
    NotificationModule_AddInfoNotification(tr(STR_NOTE_STORE_READY));
    diag("store-pack: ready (%u files)", (unsigned) STORE_PACK_FILES);
    return 1;
}

static volatile bool s_packVerified = false;

static int setup_once() {
    if (marker_matches()) {
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        progress_ready();
        __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
        return 1;
    }
    __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST); // a new attempt: the page shows progress again

    mkdir("fs:/vol/external01/wiiu", 0777);
    mkdir(PACK_BASE_FS, 0777);
    mkdir(PACK_STORE_FS, 0777);

    if (!keep_going()) return 0;
    uint32_t packSize = 0;
    if (file_size(PACK_FILE_FS, &packSize)) {
        if (packSize == (uint32_t) STORE_PACK_SIZE) {
            bool hashOk = __atomic_load_n(&s_packVerified, __ATOMIC_SEQ_CST);
            if (!hashOk) {
                bool paused = false;
                hashOk = sha256_matches(PACK_FILE_FS, &paused);
                if (paused) return 0;
                if (hashOk) __atomic_store_n(&s_packVerified, true, __ATOMIC_SEQ_CST);
            }
            if (hashOk) {
                if (!keep_going()) return 0;
                bool exPaused = false;
                bool extracted = extract_pack(&exPaused);
                if (exPaused) return 0;
                if (extracted) return finish_setup();
                diag("store-pack: extraction failed (kept downloaded pack for retry)");
                return -1;
            }
        }
        __atomic_store_n(&s_packVerified, false, __ATOMIC_SEQ_CST);
        remove(PACK_FILE_FS);
        checkpoint_clear();
        progress_clear();
    }

    if (!keep_going()) return 0;
    uint32_t partSize = 0;
    if (!file_size(PACK_PART_FS, &partSize)) partSize = 0;
    if (partSize >= (uint32_t) STORE_PACK_SIZE) {
        if (partSize == (uint32_t) STORE_PACK_SIZE) {
            bool paused = false;
            bool hashOk = sha256_matches(PACK_PART_FS, &paused);
            if (paused) return 0;
            if (hashOk) {
                if (!keep_going()) return 0;
                remove(PACK_FILE_FS);
                if (rename(PACK_PART_FS, PACK_FILE_FS) == 0) {
                    __atomic_store_n(&s_packVerified, true, __ATOMIC_SEQ_CST);
                    bool exPaused = false;
                    bool extracted = extract_pack(&exPaused);
                    if (exPaused) return 0;
                    if (extracted) return finish_setup();
                    diag("store-pack: extraction failed after resume (kept downloaded pack)");
                    return -1;
                }
                diag("store-pack: cannot rename download");
                return -1;
            }
        }
        // A full-size file that failed the check, or a file that is too big,
        // cannot be resumed. A smaller .part file stays for Range resume.
        remove(PACK_PART_FS);
        checkpoint_clear();
        partSize = 0;
        progress_clear();
    }

    if (!keep_going()) return 0;
    s_attemptT0 = OSGetTime();
    s_attemptGot0 = partSize;
    progress_set(partSize);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    note_update(true);
    int status = 0, detail = 0;
    int r = https_download_file(STORE_PACK_HOST, STORE_PACK_PATH, PACK_PART_FS, partSize, (uint32_t) STORE_PACK_SIZE,
                                keep_going, pack_progress_cb, nullptr, &status, &detail);
    if (r == HTTPS_FILE_PAUSED) return 0;
    if (r != HTTPS_FILE_OK) {
        // A partial file from an older/different pack can make the server reject the Range request.
        if (partSize > 0 && (status == 416 || r == HTTPS_FILE_TOO_BIG)) {
            remove(PACK_PART_FS);
            checkpoint_clear();
            progress_clear();
        }
        diag("store-pack: download failed (%d, HTTP %d, detail %d)", r, status, detail);
        return -1;
    }
    uint32_t got = 0;
    if (!file_size(PACK_PART_FS, &got) || got != (uint32_t) STORE_PACK_SIZE) {
        if (got > 0 && got < (uint32_t) STORE_PACK_SIZE) progress_set(got);
        else progress_clear();
        __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
        diag("store-pack: size mismatch (%u of %llu bytes)", got, (unsigned long long) STORE_PACK_SIZE);
        return -1;
    }
    progress_set((uint32_t) STORE_PACK_SIZE);
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    if (!keep_going()) return 0;
    bool hashPaused = false;
    bool hashOk = sha256_matches(PACK_PART_FS, &hashPaused);
    if (hashPaused) return 0;
    if (!hashOk) {
        diag("store-pack: SHA-256 mismatch after download");
        remove(PACK_PART_FS);
        checkpoint_clear();
        progress_clear();
        return -1;
    }
    if (!keep_going()) return 0;
    remove(PACK_FILE_FS);
    if (rename(PACK_PART_FS, PACK_FILE_FS) != 0) {
        diag("store-pack: cannot rename download");
        return -1;
    }
    __atomic_store_n(&s_packVerified, true, __ATOMIC_SEQ_CST);
    bool exPaused = false;
    bool extracted = extract_pack(&exPaused);
    if (exPaused) return 0;
    if (!extracted) {
        diag("store-pack: extraction failed (kept downloaded pack for retry)");
        return -1;
    }
    return finish_setup();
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
        if (r == 1) break;
        if (r == 0) {
            wait_ms(1000);
            continue;
        }
        __atomic_store_n(&s_failed, true, __ATOMIC_SEQ_CST);
        note_failed();
        tries++;
        wait_ms(tries < 4 ? 15000 : 60000);
    }
    s_run = false;
    return 0;
}

void store_pack_start() {
    if (!g_cfg.enabled) return;
    if (__atomic_load_n(&s_ready, __ATOMIC_SEQ_CST)) return;
    if (marker_matches()) {
        remove(PACK_FILE_FS);
        remove(PACK_PART_FS);
        checkpoint_clear();
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        progress_ready();
        __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
        return;
    }
    if (s_started) return;
    uint32_t part = 0;
    if (!file_size(PACK_PART_FS, &part) || part > (uint32_t) STORE_PACK_SIZE) part = 0;
    s_attemptT0 = 0;
    s_attemptGot0 = part;
    __atomic_store_n(&s_etaSec, 0, __ATOMIC_SEQ_CST);
    if (part > 0) progress_set(part); // resumes: show download progress at once
    else progress_clear();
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
    OSSetThreadName(&s_thread, "The Wii U Eshop store pack");
    s_started = true;
    OSResumeThread(&s_thread);
    note_update(true); // show the setup notice as soon as the Menu is ready
}

void store_pack_stop() {
    if (!s_started) return;
    s_run = false;
    int r;
    OSJoinThread(&s_thread, &r);
    s_started = false;
    note_forget();
}

void store_pack_pause(bool paused) {
    bool was = __atomic_load_n(&s_paused, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_paused, paused, __ATOMIC_SEQ_CST);
    if (paused) {
        if (!was && s_started && !__atomic_load_n(&s_ready, __ATOMIC_SEQ_CST)) {
            note_forget();
            note_paused(); // held until the new applet can show it
        }
        // Let an in-flight download/extract observe the pause before the applet takes the SD card.
        OSTime start = OSGetTime();
        while (__atomic_load_n(&s_busy, __ATOMIC_SEQ_CST) && OSTicksToMilliseconds(OSGetTime() - start) < 1000)
            OSSleepTicks(OSMillisecondsToTicks(10));
    } else if (was) {
        note_forget();
    }
}

bool store_pack_ready() {
    return __atomic_load_n(&s_ready, __ATOMIC_SEQ_CST);
}

bool store_pack_failed() {
    return __atomic_load_n(&s_failed, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_got_bytes() {
    return __atomic_load_n(&s_got, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_total_bytes() {
    return (uint32_t) STORE_PACK_SIZE;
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

uint32_t store_pack_phase_total() {
    return __atomic_load_n(&s_phaseTotal, __ATOMIC_SEQ_CST);
}

uint32_t store_pack_phase_percent() {
    return __atomic_load_n(&s_phasePct, __ATOMIC_SEQ_CST);
}
