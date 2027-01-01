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

static bool keep_going() { return s_run && !s_paused; }

static void wait_ms(uint32_t ms) {
    uint32_t waited = 0;
    while (s_run && waited < ms) {
        OSSleepTicks(OSMillisecondsToTicks(100));
        waited += 100;
    }
}

static bool sha256_file(const char *path, char out[65], bool *paused) {
    if (paused) *paused = false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    Sha256 c;
    sha256_init(c);
    uint8_t buf[8192];
    bool ok = true;
    for (;;) {
        if (!keep_going()) {
            if (paused) *paused = true;
            ok = false;
            break;
        }
        size_t n = fread(buf, 1, sizeof(buf), f);
        if (n > 0) sha256_update(c, buf, n);
        if (n < sizeof(buf)) {
            if (ferror(f)) ok = false;
            break;
        }
    }
    fclose(f);
    if (ok) sha256_hex(c, out);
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

static bool extract_pack(bool *paused) {
    if (paused) *paused = false;
    FILE *in = fopen(PACK_FILE_FS, "rb");
    if (!in) return false;
    uint8_t head[8];
    bool ok = fread(head, 1, 8, in) == 8 && memcmp(head, STORE_PACK_MAGIC, 8) == 0;
    uint8_t tmp[8192];
    s_lastDir[0] = '\0';
    int count = 0;
    while (ok) {
        if (!keep_going()) {
            if (paused) *paused = true;
            ok = false;
            break;
        }
        uint8_t lenb[2], sizeb[4];
        if (fread(lenb, 1, 2, in) != 2) {
            ok = false;
            break;
        }
        uint16_t plen = rd16(lenb);
        if (plen == 0) {
            if (fgetc(in) != EOF) ok = false;
            break;
        }
        char rel[128];
        if (plen >= sizeof(rel) || fread(rel, 1, plen, in) != plen) {
            ok = false;
            break;
        }
        rel[plen] = '\0';
        if (!pack_path_ok(rel)) {
            ok = false;
            break;
        }
        if (fread(sizeb, 1, 4, in) != 4) {
            ok = false;
            break;
        }
        uint32_t size = rd32(sizeb);
        if (size > 16u * 1024u * 1024u) {
            ok = false;
            break;
        }
        if (!ensure_parent_dirs(rel)) {
            ok = false;
            break;
        }
        char dest[256];
        if (snprintf(dest, sizeof(dest), PACK_STORE_FS "/%s", rel) >= (int) sizeof(dest)) {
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
                if (paused) *paused = true;
                wok = false;
                break;
            }
            uint32_t want = left < (uint32_t) sizeof(tmp) ? left : (uint32_t) sizeof(tmp);
            if (fread(tmp, 1, want, in) != want || fwrite(tmp, 1, want, out) != want) {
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
        count++;
    }
    fclose(in);
    if (ok && count != STORE_PACK_FILES) ok = false;
    return ok;
}

// Returns 1 = ready, 0 = paused (try again when foreground returns), -1 = retry later.
static int finish_setup() {
    if (!keep_going()) return 0;
    if (!write_marker()) {
        diag("store-pack: cannot write marker");
        return -1;
    }
    remove(PACK_FILE_FS);
    remove(PACK_PART_FS);
    __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
    __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
    NotificationModule_AddInfoNotification(tr(STR_NOTE_STORE_READY));
    diag("store-pack: ready (%u files)", (unsigned) STORE_PACK_FILES);
    return 1;
}

static volatile bool s_packVerified = false;

static int setup_once() {
    if (marker_matches()) {
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
        return 1;
    }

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
    }

    if (!keep_going()) return 0;
    uint32_t partSize = 0;
    if (file_size(PACK_PART_FS, &partSize)) {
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
        remove(PACK_PART_FS);
        partSize = 0;
    }

    if (!keep_going()) return 0;
    int status = 0, detail = 0;
    int r = https_download_file(STORE_PACK_HOST, STORE_PACK_PATH, PACK_PART_FS, partSize, (uint32_t) STORE_PACK_SIZE,
                                keep_going, &status, &detail);
    if (r == HTTPS_FILE_PAUSED) return 0;
    if (r != HTTPS_FILE_OK) {
        // A partial file from an older/different pack can make the server reject the Range request.
        if (partSize > 0 && (status == 416 || r == HTTPS_FILE_TOO_BIG)) remove(PACK_PART_FS);
        diag("store-pack: download failed (%d, HTTP %d, detail %d)", r, status, detail);
        return -1;
    }
    uint32_t got = 0;
    if (!file_size(PACK_PART_FS, &got) || got != (uint32_t) STORE_PACK_SIZE) {
        diag("store-pack: size mismatch (%u of %llu bytes)", got, (unsigned long long) STORE_PACK_SIZE);
        return -1;
    }
    if (!keep_going()) return 0;
    bool hashPaused = false;
    bool hashOk = sha256_matches(PACK_PART_FS, &hashPaused);
    if (hashPaused) return 0;
    if (!hashOk) {
        diag("store-pack: SHA-256 mismatch after download");
        remove(PACK_PART_FS);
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
        __atomic_store_n(&s_failed, false, __ATOMIC_SEQ_CST);
        __atomic_store_n(&s_ready, true, __ATOMIC_SEQ_CST);
        return;
    }
    if (s_started) return;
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
}

void store_pack_stop() {
    if (!s_started) return;
    s_run = false;
    int r;
    OSJoinThread(&s_thread, &r);
    s_started = false;
}

void store_pack_pause(bool paused) {
    __atomic_store_n(&s_paused, paused, __ATOMIC_SEQ_CST);
    if (!paused) return;
    // Let an in-flight download/extract observe the pause before the applet takes the SD card.
    OSTime start = OSGetTime();
    while (__atomic_load_n(&s_busy, __ATOMIC_SEQ_CST) && OSTicksToMilliseconds(OSGetTime() - start) < 1000)
        OSSleepTicks(OSMillisecondsToTicks(10));
}

bool store_pack_ready() {
    return __atomic_load_n(&s_ready, __ATOMIC_SEQ_CST);
}

bool store_pack_failed() {
    return __atomic_load_n(&s_failed, __ATOMIC_SEQ_CST);
}
