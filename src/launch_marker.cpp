// Per-instance launch marker. See launch_marker.h.
//
// The Wii U Menu pauses while an applet is in front, so it cannot flush anything while the
// eShop hangs. All lines are first collected in the shared plugin BSS buffer; the first eShop
// hook starts a low-priority thread with its own SD session that appends complete lines to
// the marker file. The hooks themselves only touch memory, never the SD card.
#include "launch_marker.h"
#include "config.h"
#include "local_server.h"
#include "sdfs.h"

#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sys/stat.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

#define MARK_DIR_FS  "fs:/vol/external01/wiiu/wiiu-eshop"
#define MARK_DIR_REL "wiiu/wiiu-eshop"
#define MARK_REL_FMT "wiiu/wiiu-eshop/wiiu-eshop-launch-%u.txt"
#define MARK_BUF_CAP 4096

static char s_markBuf[MARK_BUF_CAP];
static volatile int s_markLen = 0;
static volatile int s_markSaved = 0;
static volatile uint32_t s_markInst = 0;
static volatile int s_markLock = 0;
static volatile uint32_t s_markOpenCount = 0;
static volatile uint32_t s_markConnCount = 0;
static volatile int s_markFull = 0;
static volatile int s_markThreadStarted = 0;

static OSThread s_markThread __attribute__((aligned(16)));
static uint8_t s_markStack[0x8000] __attribute__((aligned(16)));
static SdSession s_markSd;

static bool mark_lock(int tries) {
    for (int i = 0; i < tries; i++) {
        if (__atomic_exchange_n(&s_markLock, 1, __ATOMIC_ACQUIRE) == 0) return true;
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
    return false;
}

static void mark_unlock() { __atomic_store_n(&s_markLock, 0, __ATOMIC_RELEASE); }

static int mark_format(char *out, size_t cap, const char *fmt, va_list ap) {
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    int n = snprintf(out, cap, "[%02d:%02d:%02d.%03d] ", ct.tm_hour, ct.tm_min, ct.tm_sec, ct.tm_msec);
    if (n < 0 || (size_t) n >= cap) return 0;
    int m = vsnprintf(out + n, cap - (size_t) n - 1, fmt, ap);
    if (m < 0) m = 0;
    if ((size_t) (n + m) >= cap - 1) m = (int) cap - n - 2;
    int len = n + m;
    if (len > 0 && out[len - 1] != '\n') out[len++] = '\n';
    out[len] = '\0';
    return len;
}

// Shared-memory append. Only complete lines are written by the marker thread.
static void mark_append(const char *line, int n) {
    if (!line || n <= 0 || !mark_lock(80)) return;
    if (s_markLen + n < MARK_BUF_CAP) {
        memcpy(s_markBuf + s_markLen, line, (size_t) n);
        s_markLen += n;
    } else if (!s_markFull) {
        static const char full[] = "... marker buffer full; later lines omitted\n";
        int fl = (int) sizeof(full) - 1;
        if (s_markLen + fl < MARK_BUF_CAP) {
            memcpy(s_markBuf + s_markLen, full, (size_t) fl);
            s_markLen += fl;
        }
        s_markFull = 1;
    }
    mark_unlock();
}

static int mark_thread_main(int argc, const char **argv);

static void mark_start_thread() {
    if (g_es_instance == 0) return;
    if (__atomic_load_n(&s_markInst, __ATOMIC_ACQUIRE) != (uint32_t) g_es_instance) {
        // No Menu header for this instance (for example a direct start): start a fresh buffer.
        __atomic_store_n(&s_markLock, 0, __ATOMIC_RELEASE);
        s_markInst = g_es_instance;
        s_markSaved = 0;
        s_markOpenCount = 0;
        s_markConnCount = 0;
        s_markFull = 0;
        __atomic_store_n(&s_markThreadStarted, 0, __ATOMIC_RELEASE);
        OSCalendarTime ct;
        OSTicksToCalendarTime(OSGetTime(), &ct);
        s_markLen = snprintf(s_markBuf, sizeof(s_markBuf),
                             "[%02d:%02d:%02d.%03d] instance %u: eShop hook activity (no Menu release marker)\n",
                             ct.tm_hour, ct.tm_min, ct.tm_sec, ct.tm_msec, (unsigned) g_es_instance);
        if (s_markLen < 0) s_markLen = 0;
    }
    if (__atomic_load_n(&s_markThreadStarted, __ATOMIC_ACQUIRE)) return;
    int expected = 0;
    if (!__atomic_compare_exchange_n(&s_markThreadStarted, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    memset(&s_markThread, 0, sizeof(s_markThread));
    if (!OSCreateThread(&s_markThread, (OSThreadEntryPointFn) mark_thread_main, 0, nullptr, s_markStack + sizeof(s_markStack),
                        sizeof(s_markStack), 12,
                        (OSThreadAttributes) (OS_THREAD_ATTRIB_AFFINITY_ANY | OS_THREAD_ATTRIB_DETACHED))) {
        __atomic_store_n(&s_markThreadStarted, 0, __ATOMIC_RELEASE);
        return;
    }
    OSSetThreadName(&s_markThread, "The Wii U eShop launch marker");
    OSResumeThread(&s_markThread);
}

void launch_marker_release(uint32_t instance) {
    if (!g_cfg.logging) return;
    // Reset shared state first so the eShop writer sees a clean buffer for this instance.
    __atomic_store_n(&s_markLock, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_markThreadStarted, 0, __ATOMIC_RELEASE);
    s_markInst = instance;
    s_markSaved = 0;
    s_markOpenCount = 0;
    s_markConnCount = 0;
    s_markFull = 0;
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    int n = snprintf(s_markBuf, sizeof(s_markBuf),
                     "[%02d:%02d:%02d.%03d] instance %u: applet launch requested (Wii U Menu released foreground); "
                     "waiting for eShop hooks (lines below are written only by the eShop process)\n",
                     ct.tm_hour, ct.tm_min, ct.tm_sec, ct.tm_msec, (unsigned) instance);
    if (n < 0) n = 0;
    if (n >= (int) sizeof(s_markBuf)) n = (int) sizeof(s_markBuf) - 1;
    s_markLen = n;
    mkdir("fs:/vol/external01/wiiu", 0777);
    mkdir(MARK_DIR_FS, 0777);
    char path[160];
    snprintf(path, sizeof(path), "fs:/vol/external01/" MARK_REL_FMT, (unsigned) instance);
    bool ok = false;
    if (FILE *f = fopen(path, "w")) {
        ok = fwrite(s_markBuf, 1, (size_t) n, f) == (size_t) n;
        ok = fclose(f) == 0 && ok;
    }
    // If the Menu write failed, the eShop writer starts the file from the full buffer itself.
    s_markSaved = ok ? n : 0;
}

void launch_marker_menu_closed(uint32_t closedInstance) {
    if (!g_cfg.logging || closedInstance == 0) return;
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    char line[160];
    int n = snprintf(line, sizeof(line),
                     "[%02d:%02d:%02d.%03d] Wii U Menu regained foreground: applet closed; next instance %u\n",
                     ct.tm_hour, ct.tm_min, ct.tm_sec, ct.tm_msec, (unsigned) g_es_instance);
    if (n <= 0 || n >= (int) sizeof(line)) return;
    char path[160];
    snprintf(path, sizeof(path), "fs:/vol/external01/" MARK_REL_FMT, (unsigned) closedInstance);
    if (FILE *f = fopen(path, "a")) {
        fwrite(line, 1, (size_t) n, f);
        fclose(f);
    }
}

void launch_marker_mark(const char *fmt, ...) {
    if (!g_cfg.logging || !fmt) return;
    mark_start_thread();
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = mark_format(line, sizeof(line), fmt, ap);
    va_end(ap);
    mark_append(line, n);
}

void launch_marker_open(char kind, const char *path) {
    if (!g_cfg.logging) return;
    bool initial = path && strstr(path, "initial.oma") != nullptr;
    if (!initial) {
        uint32_t i = __atomic_fetch_add(&s_markOpenCount, 1u, __ATOMIC_RELAXED);
        if (i >= 24u) return;
    }
    char sp[140];
    if (path) snprintf(sp, sizeof(sp), "%s", path);
    else snprintf(sp, sizeof(sp), "-");
    launch_marker_mark("hook FSOpenFile(%c) entered: %s", kind, sp);
}

void launch_marker_connect(uint32_t port) {
    if (!g_cfg.logging) return;
    uint32_t i = __atomic_fetch_add(&s_markConnCount, 1u, __ATOMIC_RELAXED);
    if (i >= 8u) return;
    launch_marker_mark("hook connect 127.0.0.1:%u entered", (unsigned) port);
}

bool launch_marker_own_thread() {
    return __atomic_load_n(&s_markThreadStarted, __ATOMIC_ACQUIRE) && OSGetCurrentThread() == &s_markThread;
}

static int mark_thread_main(int, const char **) {
    uint32_t inst = __atomic_load_n(&s_markInst, __ATOMIC_ACQUIRE);
    if (inst == 0) inst = (uint32_t) g_es_instance;
    if (inst == 0) return 0;
    char rel[96];
    snprintf(rel, sizeof(rel), MARK_REL_FMT, (unsigned) inst);
    bool haveSession = false, removed = false;
    for (;;) {
        if ((uint32_t) g_es_instance != inst || __atomic_load_n(&s_markInst, __ATOMIC_ACQUIRE) != inst) break;
        char chunk[512];
        int take = 0, start = 0;
        if (mark_lock(4)) {
            start = __atomic_load_n(&s_markSaved, __ATOMIC_ACQUIRE);
            int end = s_markLen;
            if (start < 0) start = 0;
            if (end > MARK_BUF_CAP) end = MARK_BUF_CAP;
            while (end > start && s_markBuf[end - 1] != '\n') end--;
            if (end > start) {
                take = end - start;
                if (take > (int) sizeof(chunk)) {
                    take = (int) sizeof(chunk);
                    while (take > 0 && s_markBuf[start + take - 1] != '\n') take--;
                }
                if (take > 0) memcpy(chunk, s_markBuf + start, (size_t) take);
            }
            mark_unlock();
        } else {
            OSSleepTicks(OSMillisecondsToTicks(20));
            continue;
        }
        if (take <= 0) {
            OSSleepTicks(OSMillisecondsToTicks(25));
            continue;
        }
        if (!haveSession) {
            haveSession = sd_begin(s_markSd);
            if (haveSession) sd_mkdirs(s_markSd, MARK_DIR_REL);
        }
        if (haveSession) {
            // No Menu header was written for this instance: replace an old file for this number.
            if (start == 0 && !removed) {
                sd_remove(s_markSd, rel);
                removed = true;
            }
            if (sd_append_small(s_markSd, rel, chunk, take)) {
                __atomic_store_n(&s_markSaved, start + take, __ATOMIC_RELEASE);
                continue;
            }
            sd_end(s_markSd);
            haveSession = false;
            removed = false;
        }
        OSSleepTicks(OSMillisecondsToTicks(200));
    }
    if (haveSession) sd_end(s_markSd);
    return 0;
}
