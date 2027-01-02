/**
 * dm-tracer - Phase 2 diagnostic WUPS plugin for Download Management
 *
 * Logs, to the SD card:
 *  - selected nn_nim / nn_ndm calls in the eShop and Download Management
 *    processes: arguments, the 0x18 task config bytes, 0x50 info blocks,
 *    output and result;
 *  - three Download Management manager functions, hooked by address in
 *    scope.rpx (EUR v96): list load, setSched, TitlePackageTask;
 *  - a permission probe (ticket bucket folder and nn_nim.rpl acquire) in the
 *    Wii U Menu, eShop and Download Management processes.
 *
 * How the logging works (v1.1):
 *  - WUPS lifecycle hooks only run in the Wii U Menu (title 00050010-10040200)
 *    and in game / Health and Safety titles (upid 15). The eShop (upid 10) and
 *    Download Management (upid 12) never get lifecycle hooks. Plugin memory is
 *    shared by all processes, so every process appends its log lines to its
 *    own slot in shared memory and never touches the SD card.
 *  - Only the Wii U Menu process writes the SD card. Its writer thread appends
 *    the Menu and "other" slot lines with fopen("fs:/..."):
 *    dm-tracer-menu.log and dm-tracer-other.log. When the Menu gets the screen
 *    back from an applet (ON_ACQUIRED_FOREGROUND), it unlocks and flushes the
 *    eShop and DM slots to dm-tracer-eshop.log / dm-tracer-dm.log, then resets
 *    those slots for the next launch.
 *  - FunctionPatcher applies a patch when the target library is loaded in a
 *    Menu or game process. coreinit is always loaded there, so the eShop / DM
 *    coreinit hooks (FSOpenFile) work. nn_nim.rpl and nn_ndm.rpl are not loaded
 *    in the Menu by default: the Menu probe acquires them and keeps them
 *    loaded, so FunctionPatcher resolves and patches them, and the eShop / DM
 *    nn_nim / nn_ndm hooks then run in the applet processes (the patch
 *    trampoline checks OSGetUPID).
 *  - The DM internal hooks (scope.rpx by address) need the current process to
 *    be Download Management. They are added from the DM process itself, from
 *    the first DM coreinit FSOpenFile hook or the first DM nn_nim hook.
 *
 * Log files: sd:/wiiu/dm-tracer-menu.log, dm-tracer-eshop.log,
 *            dm-tracer-dm.log, dm-tracer-other.log
 * Console steps: docs/DM_PHASE2_TRACE.md
 */

#include <wups.h>
#include <wups/function_patching.h>
#include <function_patcher/function_patching.h>

#include <coreinit/dynload.h>
#include <coreinit/filesystem.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/title.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

WUPS_PLUGIN_NAME("DM tracer");
WUPS_PLUGIN_DESCRIPTION("Phase 2 diagnostic tracer for Download Management");
WUPS_PLUGIN_VERSION("v1.1");
WUPS_PLUGIN_AUTHOR("The Wii U eShop research");
WUPS_PLUGIN_LICENSE("GPL-3.0");

WUPS_USE_WUT_DEVOPTAB();

// ---------------------------------------------------------------------------
// Process slots
//
// The plugin's memory is shared by all processes (the same way The Wii U eShop shares
// data between the Wii U Menu and the eShop). Each process appends its lines
// to its own slot here; only the Menu process writes the SD card. The slots
// are plain arrays in BSS: no heap allocation, no FS client, no pointers into
// plugin memory, so they are safe to use from any process at any time.
// ---------------------------------------------------------------------------
#define SLOT_MENU  0
#define SLOT_ESHOP 1
#define SLOT_DM    2
#define SLOT_OTHER 3
#define SLOT_COUNT 4
#define SLOT_BUF_CAP 32768
#define TRACER_STACK_SIZE 0x4000

struct DedupState {
    uint32_t valid;
    uint32_t hash;
    uint32_t repeats;
    uint32_t total;
};

struct ProcSlot {
    char buf[SLOT_BUF_CAP];
    volatile uint32_t len;           // bytes in buf
    volatile uint32_t dropped;       // lines lost because buf was full
    volatile uint32_t lock;          // spin lock for buf/len/dropped
    volatile uint32_t banner;        // 1 = banner line already added for this process instance
    volatile uint32_t probe_started; // probe thread created for this process instance
    volatile uint32_t dm_setup_done; // DM internal hooks added for this process instance
    DedupState dd_infos;
    DedupState dd_icons;
    DedupState dd_daemon;
    uint64_t tid; // title ID of this slot (set with the banner)
};

struct ProbeFs {
    FSClient client __attribute__((aligned(0x40)));
    FSCmdBlock block __attribute__((aligned(0x40)));
};

static ProcSlot s_slots[SLOT_COUNT] __attribute__((aligned(0x40)));
static ProbeFs s_probe_fs[SLOT_COUNT] __attribute__((aligned(0x40)));
static OSThread s_probe_threads[SLOT_COUNT] __attribute__((aligned(16)));
static uint8_t s_probe_stacks[SLOT_COUNT][TRACER_STACK_SIZE] __attribute__((aligned(16)));

static OSThread s_writer_thread __attribute__((aligned(16)));
static uint8_t s_writer_stack[TRACER_STACK_SIZE] __attribute__((aligned(16)));
static volatile uint32_t s_writer_started = 0;
static volatile uint32_t s_flush_lock    = 0;
static char s_tx[SLOT_BUF_CAP]; // only used while s_flush_lock is held

static bool is_eshop_title(uint64_t tid) { return (tid & 0xFFFFFFFFFFFFF0FFull) == 0x000500301001400Aull; }
static bool is_dm_title(uint64_t tid) { return (tid & 0xFFFFFFFFFFFFF0FFull) == 0x000500301001800Aull; }
static bool is_menu_title(uint64_t tid) { return (tid & 0xFFFFFFFFFFFFF0FFull) == 0x0005001010040000ull; }
static bool in_menu_process() { return is_menu_title(OSGetTitleID()); }

static int slot_for_title(uint64_t tid) {
    if (is_eshop_title(tid)) return SLOT_ESHOP;
    if (is_dm_title(tid)) return SLOT_DM;
    if (is_menu_title(tid)) return SLOT_MENU;
    return SLOT_OTHER;
}

static const char *slot_tag(int si) {
    switch (si) {
        case SLOT_MENU: return "menu";
        case SLOT_ESHOP: return "eshop";
        case SLOT_DM: return "dm";
        default: return "other";
    }
}

static const char *slot_rel(int si) {
    switch (si) {
        case SLOT_MENU: return "wiiu/dm-tracer-menu.log";
        case SLOT_ESHOP: return "wiiu/dm-tracer-eshop.log";
        case SLOT_DM: return "wiiu/dm-tracer-dm.log";
        default: return "wiiu/dm-tracer-other.log";
    }
}

// ---------------------------------------------------------------------------
// Log lines (shared memory only)
// ---------------------------------------------------------------------------
static bool slot_try_lock(ProcSlot *s, int tries) {
    for (int i = 0; i < tries; i++) {
        if (__atomic_exchange_n(&s->lock, 1, __ATOMIC_ACQUIRE) == 0) return true;
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
    return false;
}

static void slot_unlock(ProcSlot *s) { __atomic_store_n(&s->lock, 0, __ATOMIC_RELEASE); }

// Waits for a slot lock that is held only for short memcpy calls.
static void slot_lock_wait(ProcSlot *s) {
    while (!slot_try_lock(s, 100)) {
        // keep waiting: the owner finishes its short copy and releases the lock
    }
}

static bool slot_append_line(int si, const OSCalendarTime *ct, const char *fmt, va_list args) {
    ProcSlot *s = &s_slots[si];
    char line[2048];
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d %s] ", ct->tm_hour, ct->tm_min, ct->tm_sec, ct->tm_msec,
                     slot_tag(si));
    if (n < 0 || (size_t) n >= sizeof(line) - 2) return false;
    int m = vsnprintf(line + n, sizeof(line) - (size_t) n - 1, fmt, args);
    if (m < 0) return false;
    size_t room = sizeof(line) - (size_t) n - 2; // room for '\n' and '\0'
    size_t used = (size_t) n + ((size_t) m <= room ? (size_t) m : room);
    line[used++] = '\n';

    if (!slot_try_lock(s, 20)) {
        __atomic_fetch_add(&s->dropped, 1, __ATOMIC_RELAXED);
        return false; // never stall a hooked console function
    }
    if (!s->banner) {
        if (s->tid == 0) s->tid = OSGetTitleID();
        char banner[160];
        int b = snprintf(banner, sizeof(banner), "[%02d:%02d:%02d.%03d %s] ==== dm-tracer v1.1 loaded: title=%016llX (%s) ====\n",
                         ct->tm_hour, ct->tm_min, ct->tm_sec, ct->tm_msec, slot_tag(si),
                         (unsigned long long) s->tid, slot_tag(si));
        if (b <= 0 || (uint32_t) b > SLOT_BUF_CAP - s->len) {
            __atomic_fetch_add(&s->dropped, 1, __ATOMIC_RELAXED);
            slot_unlock(s);
            return false;
        }
        memcpy(s->buf + s->len, banner, (size_t) b);
        s->len += (uint32_t) b;
        s->banner = 1;
    }
    if (used > SLOT_BUF_CAP - s->len) {
        __atomic_fetch_add(&s->dropped, 1, __ATOMIC_RELAXED);
        slot_unlock(s);
        return false;
    }
    memcpy(s->buf + s->len, line, used);
    s->len += (uint32_t) used;
    slot_unlock(s);
    return true;
}

// Appends a line to the slot of the current process.
static bool log_line(const char *fmt, ...) {
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    va_list args;
    va_start(args, fmt);
    bool ok = slot_append_line(slot_for_title(OSGetTitleID()), &ct, fmt, args);
    va_end(args);
    return ok;
}

// Appends a line to the slot of another process. Only the Menu process uses
// this (for the dedup note of a closed applet), when that applet cannot run.
static bool log_line_to(int si, const char *fmt, ...) {
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    va_list args;
    va_start(args, fmt);
    bool ok = slot_append_line(si, &ct, fmt, args);
    va_end(args);
    return ok;
}

// ---------------------------------------------------------------------------
// Rate limit for functions that DM calls every 100 ms.
// The call is logged when the result or output changes; identical calls in
// between are counted and written on the next change or when the applet ends.
// The state lives in the process slot, so each applet launch starts at zero.
// ---------------------------------------------------------------------------
#define DD_SKIP 0xFFFFFFFFu

// Returns DD_SKIP when the call is a repeat, otherwise the number of repeats
// of the previous signature (to print before the new line).
static uint32_t dedup_check(DedupState *d, uint32_t h) {
    d->total++;
    if (d->valid && d->hash == h) {
        d->repeats++;
        return DD_SKIP;
    }
    uint32_t prev = d->repeats;
    d->valid      = 1;
    d->hash       = h;
    d->repeats    = 0;
    return prev;
}

static void dedup_prefix(int si, const char *name, uint32_t prev) {
    if (prev) log_line_to(si, "%s: %u identical call(s) since the last change", name, prev);
}

static void dedup_note(int si, DedupState *d, const char *name) {
    if (d->valid && d->repeats) {
        log_line_to(si, "%s: %u identical call(s) since the last logged change (total calls %u)", name, d->repeats, d->total);
        d->repeats = 0;
    }
}

static void flush_dedup(int si) {
    ProcSlot *s = &s_slots[si];
    if (si == SLOT_ESHOP) {
        dedup_note(si, &s->dd_infos, "eShop GetTitlePackageInfos");
    } else if (si == SLOT_DM) {
        dedup_note(si, &s->dd_infos, "DM GetTitlePackageInfos");
        dedup_note(si, &s->dd_icons, "DM GetIconDatabaseEntries");
        dedup_note(si, &s->dd_daemon, "DM GetDaemonStatus");
    }
}

// ---------------------------------------------------------------------------
// Byte helpers
// ---------------------------------------------------------------------------
static uint16_t be16(const uint8_t *p) { return (uint16_t) (((uint16_t) p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) {
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | (uint32_t) p[3];
}
static uint64_t be64(const uint8_t *p) { return ((uint64_t) be32(p) << 32) | (uint64_t) be32(p + 4); }

static void bytes_hex(char *out, size_t cap, const void *data, size_t len) {
    static const char H[] = "0123456789abcdef";
    const uint8_t *p      = (const uint8_t *) data;
    size_t o              = 0;
    if (cap == 0) return;
    for (size_t i = 0; i < len && o + 1 < cap; i++) {
        out[o++] = H[p[i] >> 4];
        out[o++] = H[p[i] & 0x0F];
    }
    out[o] = '\0';
}

static uint32_t fnv1a(uint32_t h, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *) data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

// ---------------------------------------------------------------------------
// Types shared with nn_nim (see the plan and docs/DM_SCOPE_NOTES.md)
// ---------------------------------------------------------------------------
// Result: two words are kept so the wrapper returns r3 and r4 exactly as the
// real function left them (the eShop stores both words of some results).
struct NimResult {
    uint32_t value;
    uint32_t extra;
};
static_assert(sizeof(NimResult) == 8, "NimResult size");

// nn::nim::TitlePackageTaskConfig, 0x18 bytes.
struct NimConfig {
    uint8_t b[0x18];
};
static_assert(sizeof(NimConfig) == 0x18, "NimConfig size");

static void log_config(const char *label, const NimConfig *cfg) {
    if (!cfg) {
        log_line("%s: config=NULL", label);
        return;
    }
    const uint8_t *b = cfg->b;
    char hex[0x18 * 2 + 1];
    bytes_hex(hex, sizeof(hex), b, 0x18);
    log_line("%s: tid=%016llX ver=%u type=%u dev1=%u b0e=%u dev2=%u u32_10=%u (0x%08X) b14=%u b15=%u action=%u b17=%u raw=%s",
             label, (unsigned long long) be64(b + 0x00), be32(b + 0x08), b[0x0c], b[0x0d], b[0x0e], b[0x0f], be32(b + 0x10),
             be32(b + 0x10), b[0x14], b[0x15], b[0x16], b[0x17], hex);
}

// ---------------------------------------------------------------------------
// Download Management internal hooks (scope.rpx, EUR v96, by address)
//
// The RPX text region starts at 0x02000000 (.syscall at 0x02000000, .text at
// 0x02000020), so OSDynLoad_NotifyData.textAddr is the base of that region.
// FunctionPatcher's RPX-by-address path adds the offset to the loaded text
// address and checks the title ID and version (96..96). FunctionPatcher only
// applies these in the DM process, so the patches are added from the DM
// process itself (dm_setup_hooks_once).
// ---------------------------------------------------------------------------
static const uint64_t DM_TITLE_IDS[] = {
        0x000500301001820Aull, // EUR
        0x000500301001810Aull, // USA
        0x000500301001800Aull, // JPN
};

#define TEXT_BASE 0x02000000u

DECL_FUNCTION(uint32_t, DM_LoadList, void *self) {
    log_line("DM load_list(0x200247c): call self=%p", self);
    uint32_t r = real_DM_LoadList(self);
    if (self) {
        const uint8_t *m = (const uint8_t *) self;
        log_line("DM load_list(0x200247c): done r3=0x%08X loaded=%u count=%u infoReady=%u", r,
                 *(volatile uint8_t *) (m + 0x36f12), *(volatile uint32_t *) (m + 0x36f08),
                 *(volatile uint8_t *) (m + 0x36f15));
    }
    return r;
}

DECL_FUNCTION(uint32_t, DM_SetSched, void *self, uint32_t flag) {
    log_line("DM setSched(0x2003628): call self=%p flag=%u (0x%08X)", self, flag & 0xFF, flag);
    uint32_t r = real_DM_SetSched(self, flag);
    if (self) {
        const uint8_t *m = (const uint8_t *) self;
        log_line("DM setSched(0x2003628): done r3=0x%08X active=%u", r, *(volatile uint8_t *) (m + 0x36f10));
    }
    return r;
}

DECL_FUNCTION(uint32_t, DM_TitlePackageTask, void *self, void *item) {
    uint64_t tid = 0, pkg = 0;
    if (item) {
        const uint8_t *it = (const uint8_t *) item;
        tid = ((uint64_t) be32(it + 0x00) << 32) | be32(it + 0x04);
        pkg = ((uint64_t) be32(it + 0x08) << 32) | be32(it + 0x0c);
    }
    log_line("DM pkgTask(0x2003cf0, vtable+0x6c): call self=%p item=%p tid=%016llX pkg=%016llX", self, item,
             (unsigned long long) tid, (unsigned long long) pkg);
    uint32_t r = real_DM_TitlePackageTask(self, item);
    log_line("DM pkgTask(0x2003cf0, vtable+0x6c): done r3=0x%08X", r);
    return r;
}

static function_replacement_data_t s_dm_patch_load =
        REPLACE_FUNCTION_OF_EXECUTABLE_BY_ADDRESS_WITH_VERSION(DM_LoadList, DM_TITLE_IDS, 3, "scope.rpx", 0x200247c - TEXT_BASE,
                                                              96, 96);
static function_replacement_data_t s_dm_patch_setsched =
        REPLACE_FUNCTION_OF_EXECUTABLE_BY_ADDRESS_WITH_VERSION(DM_SetSched, DM_TITLE_IDS, 3, "scope.rpx",
                                                              0x2003628 - TEXT_BASE, 96, 96);
static function_replacement_data_t s_dm_patch_task =
        REPLACE_FUNCTION_OF_EXECUTABLE_BY_ADDRESS_WITH_VERSION(DM_TitlePackageTask, DM_TITLE_IDS, 3, "scope.rpx",
                                                              0x2003cf0 - TEXT_BASE, 96, 96);

static uint32_t dm_find_scope_text() {
    uint32_t num = OSDynLoad_GetNumberOfRPLs();
    log_line("DM RPL list: %u entries", num);
    if (num == 0) return 0;
    static OSDynLoad_NotifyData infos[128];
    uint32_t n = num < 128 ? num : 128;
    memset(infos, 0, sizeof(infos));
    if (!OSDynLoad_GetRPLInfo(0, n, infos)) {
        log_line("DM RPL list: OSDynLoad_GetRPLInfo failed");
        return 0;
    }
    uint32_t textAddr = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!infos[i].name) continue;
        if (strstr(infos[i].name, "scope.rpx")) {
            log_line("DM RPL: name=%s textAddr=0x%08X textOffset=0x%08X textSize=0x%08X dataAddr=0x%08X dataSize=0x%08X",
                     infos[i].name, infos[i].textAddr, infos[i].textOffset, infos[i].textSize, infos[i].dataAddr, infos[i].dataSize);
            if (!textAddr) textAddr = infos[i].textAddr;
        }
    }
    return textAddr;
}

struct DmHookSpec {
    function_replacement_data_t *data;
    uint32_t expect0;
    uint32_t expect1;
    const char *name;
};

// First words of these functions in scope.elf (EUR v96), checked before patching.
static DmHookSpec s_dm_hooks[] = {
        {&s_dm_patch_load, 0x9421ffc0, 0xbee1001c, "load_list(0x200247c)"},
        {&s_dm_patch_setsched, 0x7c0802a6, 0x9421ffe8, "setSched(0x2003628)"},
        {&s_dm_patch_task, 0x7c0802a6, 0x9421ffe8, "pkgTask(0x2003cf0)"},
};

static void add_dm_patch(function_replacement_data_t *data, uint32_t expect0, uint32_t expect1, const char *name,
                         uint32_t textAddr) {
    if (!textAddr) {
        log_line("DM hook %s: SKIP (scope.rpx not found)", name);
        return;
    }
    uint32_t offset = data->ReplaceInRPX.textOffset;
    uint32_t addr   = textAddr + offset;
    uint32_t w0     = *(volatile uint32_t *) addr;
    uint32_t w1     = *(volatile uint32_t *) (addr + 4);
    log_line("DM hook %s: scope text=0x%08X offset=0x%X addr=0x%08X code=%08X %08X (expect %08X %08X)", name, textAddr, offset,
             addr, w0, w1, expect0, expect1);
    if (w0 != expect0 || w1 != expect1) {
        log_line("DM hook %s: SKIP (code does not match DM EUR v96)", name);
        return;
    }
    PatchedFunctionHandle handle = 0;
    bool patchedNow              = false;
    FunctionPatcherStatus st     = FunctionPatcher_AddFunctionPatch(data, &handle, &patchedNow);
    log_line("DM hook %s: AddFunctionPatch -> %s (%d) handle=%u patchedNow=%d", name, FunctionPatcher_GetStatusStr(st), (int) st,
             (unsigned) handle, patchedNow ? 1 : 0);
}

// Adds the three scope.rpx hooks once per DM process instance. Must run in the
// Download Management process (FunctionPatcher checks the current title ID).
static void dm_setup_hooks_once() {
    ProcSlot *s       = &s_slots[SLOT_DM];
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&s->dm_setup_done, &expected, 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;
    if (!is_dm_title(OSGetTitleID())) {
        log_line("DM hooks: skipped (not the Download Management process)");
        return;
    }
    uint32_t textAddr        = dm_find_scope_text();
    FunctionPatcherStatus st = FunctionPatcher_InitLibrary();
    log_line("DM hooks: FunctionPatcher_InitLibrary -> %s (%d)", FunctionPatcher_GetStatusStr(st), (int) st);
    if (st != FUNCTION_PATCHER_RESULT_SUCCESS) return;
    for (auto &hook : s_dm_hooks) add_dm_patch(hook.data, hook.expect0, hook.expect1, hook.name, textAddr);
}

// ---------------------------------------------------------------------------
// Permission probe (Phase 2, step 6): ticket bucket folder and nn_nim.rpl
//
// Runs on its own thread so a slow call never blocks a hook. In the Menu the
// nn_nim.rpl and nn_ndm.rpl handles are NOT released: keeping the libraries
// loaded lets FunctionPatcher apply the nn_nim / nn_ndm hooks (see the top).
// ---------------------------------------------------------------------------
static void probe_permissions(int si) {
    ProbeFs *pfs = &s_probe_fs[si];
    memset(&pfs->client, 0, sizeof(pfs->client));
    memset(&pfs->block, 0, sizeof(pfs->block));
    FSStatus added = FSAddClient(&pfs->client, FS_ERROR_FLAG_ALL);
    FSInitCmdBlock(&pfs->block);
    log_line("probe: FSAddClient -> %d (0x%08X)", (int) added, (uint32_t) added);
    if (added != FS_STATUS_OK) {
        log_line("probe: FSOpenDir/FSGetStat skipped (FSAddClient failed)");
    } else {
        FSDirectoryHandle dir = 0;
        FSStatus opened       = FSOpenDir(&pfs->client, &pfs->block, "/vol/slc/sys/rights/ticket/apps", &dir, FS_ERROR_FLAG_ALL);
        log_line("probe: FSOpenDir(/vol/slc/sys/rights/ticket/apps) -> %d (0x%08X)", (int) opened, (uint32_t) opened);
        if (opened == FS_STATUS_OK) FSCloseDir(&pfs->client, &pfs->block, dir, FS_ERROR_FLAG_ALL);
        FSStat statBuf;
        memset(&statBuf, 0, sizeof(statBuf));
        FSStatus statRes = FSGetStat(&pfs->client, &pfs->block, "/vol/slc/sys/rights/ticket/apps", &statBuf, FS_ERROR_FLAG_ALL);
        log_line("probe: FSGetStat(/vol/slc/sys/rights/ticket/apps) -> %d (0x%08X)", (int) statRes, (uint32_t) statRes);
        FSDelClient(&pfs->client, FS_ERROR_FLAG_ALL);
    }

    OSDynLoad_Module mod = nullptr;
    OSDynLoad_Error err  = OSDynLoad_Acquire("nn_nim.rpl", &mod);
    log_line("probe: OSDynLoad_Acquire(nn_nim.rpl) -> %d handle=%p", (int) err, (void *) mod);
    if (err == OS_DYNLOAD_OK && mod) {
        void *addr         = nullptr;
        OSDynLoad_Error e2 = OSDynLoad_FindExport(mod, OS_DYNLOAD_EXPORT_FUNC, "Initialize__Q2_2nn3nimFv", &addr);
        log_line("probe: OSDynLoad_FindExport(nn_nim Initialize) -> %d addr=%p", (int) e2, addr);
        if (si == SLOT_MENU) log_line("probe: nn_nim.rpl kept loaded in the Menu so FunctionPatcher applies the nn_nim hooks");
        else OSDynLoad_Release(mod);
    }
    OSDynLoad_Module ndm = nullptr;
    OSDynLoad_Error e3   = OSDynLoad_Acquire("nn_ndm.rpl", &ndm);
    log_line("probe: OSDynLoad_Acquire(nn_ndm.rpl) -> %d handle=%p", (int) e3, (void *) ndm);
    if (e3 == OS_DYNLOAD_OK && ndm) {
        if (si == SLOT_MENU) log_line("probe: nn_ndm.rpl kept loaded in the Menu so FunctionPatcher applies the nn_ndm hook");
        else OSDynLoad_Release(ndm);
    }
}

static int probe_entry(int argc, void *argv) {
    (void) argc;
    int si = (int) (intptr_t) argv;
    if (si == SLOT_MENU) {
        OSSleepTicks(OSMillisecondsToTicks(6000)); // let the Menu finish its boot
    } else {
        OSSleepTicks(OSMillisecondsToTicks(1000)); // let the applet finish its start
        if (si == SLOT_DM) dm_setup_hooks_once();
    }
    probe_permissions(si);
    return 0;
}

static void start_probe(int si) {
    ProcSlot *s       = &s_slots[si];
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&s->probe_started, &expected, 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;
    memset(&s_probe_threads[si], 0, sizeof(s_probe_threads[si]));
    if (OSCreateThread(&s_probe_threads[si], probe_entry, 0, (void *) (intptr_t) si,
                       s_probe_stacks[si] + sizeof(s_probe_stacks[si]), sizeof(s_probe_stacks[si]), 30,
                       (OSThreadAttributes) (OS_THREAD_ATTRIB_AFFINITY_ANY | OS_THREAD_ATTRIB_DETACHED))) {
        OSResumeThread(&s_probe_threads[si]);
    } else {
        log_line("probe: OSCreateThread failed");
        __atomic_store_n(&s->probe_started, 0, __ATOMIC_RELEASE);
    }
}

// Starts the applet's probe (and, for DM, the internal scope.rpx hooks) on the
// first hook call of this process instance. Cheap after the first call.
static void applet_ensure_started(int si) {
    if (__atomic_load_n(&s_slots[si].probe_started, __ATOMIC_ACQUIRE)) return;
    if (si == SLOT_DM) dm_setup_hooks_once();
    start_probe(si);
}

// ---------------------------------------------------------------------------
// Shared loggers for the nn_nim hooks
// ---------------------------------------------------------------------------
static void log_ids(const char *who, NimResult r, const uint64_t *ids, uint32_t max) {
    char buf[16 * 17 + 8];
    buf[0]     = '\0';
    size_t o   = 0;
    uint32_t n = max < 16 ? max : 16;
    if (r.value == 0 && ids) {
        for (uint32_t i = 0; i < n; i++) {
            int k = snprintf(buf + o, sizeof(buf) - o, "%s%016llX", i ? "," : "", (unsigned long long) ids[i]);
            if (k < 0 || o + (size_t) k >= sizeof(buf)) break;
            o += (size_t) k;
        }
    }
    log_line("%s(max=%u): -> res=0x%08X r4=0x%08X ids=[%s]%s", who, max, r.value, r.extra, buf, max > n ? " ..." : "");
}

static void log_infos(const char *who, NimResult r, const uint8_t *infos, const uint64_t *ids, uint32_t count) {
    char idbuf[16 * 17 + 8];
    idbuf[0]     = '\0';
    size_t o     = 0;
    uint32_t n   = count < 16 ? count : 16;
    for (uint32_t i = 0; i < n && ids; i++) {
        int k = snprintf(idbuf + o, sizeof(idbuf) - o, "%s%016llX", i ? "," : "", (unsigned long long) ids[i]);
        if (k < 0 || o + (size_t) k >= sizeof(idbuf)) break;
        o += (size_t) k;
    }
    log_line("%s: res=0x%08X r4=0x%08X count=%u ids=[%s]%s", who, r.value, r.extra, count, idbuf, count > n ? " ..." : "");
    if (r.value != 0) {
        log_line("  info blocks not read (result is not 0)");
        return;
    }
    for (uint32_t i = 0; i < n && infos; i++) {
        const uint8_t *p = infos + (size_t) i * 0x50;
        char hex[0x50 * 2 + 1];
        bytes_hex(hex, sizeof(hex), p, 0x50);
        log_line("  info[%u] tid=%016llX ver=%u type=%u dev1=%u b0e=%u dev2=%u b14=%u b15=%u act=%u b17=%u "
                 "total=%016llX done=%016llX err=%08X%08X state=%u raw=%s",
                 i, (unsigned long long) be64(p + 0x00), be32(p + 0x08), p[0x0c], p[0x0d], p[0x0e], p[0x0f], p[0x14],
                 p[0x15], p[0x16], p[0x17], (unsigned long long) be64(p + 0x18), (unsigned long long) be64(p + 0x20),
                 be32(p + 0x40), be32(p + 0x44), p[0x48], hex);
    }
    if (count > n) log_line("  ... %u more info blocks not shown", count - n);
}

static uint32_t hash_infos(uint32_t res, const void *infos, const uint64_t *ids, uint32_t count) {
    uint32_t h = 2166136261u;
    h          = fnv1a(h, &res, 4);
    h          = fnv1a(h, &count, 4);
    uint32_t n = count < 64 ? count : 64;
    if (ids && n) h = fnv1a(h, ids, (size_t) n * 8);
    if (res == 0 && infos && n) h = fnv1a(h, infos, (size_t) n * 0x50);
    return h;
}

// ---------------------------------------------------------------------------
// eShop process (10): wiiuEC bridge -> nn_nim
// ---------------------------------------------------------------------------
DECL_FUNCTION(NimResult, RegisterTitlePackageTask_eShop, const NimConfig *config, const uint16_t *contents,
              uint32_t numContents) {
    applet_ensure_started(SLOT_ESHOP);
    log_config("eShop RegisterTitlePackageTask: call", config);
    if (contents && numContents) {
        char buf[16 * 6 + 4];
        buf[0]   = '\0';
        size_t o = 0;
        uint32_t n = numContents < 12 ? numContents : 12;
        for (uint32_t i = 0; i < n; i++) {
            int k = snprintf(buf + o, sizeof(buf) - o, "%s%04X", i ? "," : "", be16((const uint8_t *) (contents + i)));
            if (k < 0 || o + (size_t) k >= sizeof(buf)) break;
            o += (size_t) k;
        }
        log_line("eShop RegisterTitlePackageTask: contents=%p numContents=%u first=[%s]%s", (const void *) contents, numContents,
                 buf, numContents > n ? " ..." : "");
    } else {
        log_line("eShop RegisterTitlePackageTask: contents=%p numContents=%u", (const void *) contents, numContents);
    }
    NimResult r = real_RegisterTitlePackageTask_eShop(config, contents, numContents);
    log_line("eShop RegisterTitlePackageTask: -> res=0x%08X r4=0x%08X", r.value, r.extra);
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(RegisterTitlePackageTask_eShop, WUPS_LOADER_LIBRARY_NN_NIM,
                              RegisterTitlePackageTask__Q2_2nn3nimFRCQ3_2nn3nim22TitlePackageTaskConfigPCUsUi,
                              WUPS_FP_TARGET_PROCESS_ESHOP);

DECL_FUNCTION(NimConfig, MakeTitlePackageTaskConfig_eShop, uint64_t titleId, int32_t arg2, int32_t arg3) {
    applet_ensure_started(SLOT_ESHOP);
    log_line("eShop MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy: call tid=%016llX arg2=%d (0x%08X) arg3=%d (0x%08X)",
             (unsigned long long) titleId, arg2, (uint32_t) arg2, arg3, (uint32_t) arg3);
    NimConfig cfg = real_MakeTitlePackageTaskConfig_eShop(titleId, arg2, arg3);
    log_config("eShop MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy: returned", &cfg);
    return cfg;
}
WUPS_MUST_REPLACE_FOR_PROCESS(MakeTitlePackageTaskConfig_eShop, WUPS_LOADER_LIBRARY_NN_NIM,
                              MakeTitlePackageTaskConfigAutoUsingBgInstallPolicy__Q3_2nn3nim4utilFULiQ3_2nn4Cafe9TitleType,
                              WUPS_FP_TARGET_PROCESS_ESHOP);

DECL_FUNCTION(NimResult, GetTitlePackageInfos_eShop, void *infos, const uint64_t *ids, uint32_t count) {
    applet_ensure_started(SLOT_ESHOP);
    NimResult r                   = real_GetTitlePackageInfos_eShop(infos, ids, count);
    uint32_t prev                 = dedup_check(&s_slots[SLOT_ESHOP].dd_infos, hash_infos(r.value, infos, ids, count));
    if (prev != DD_SKIP) {
        dedup_prefix(SLOT_ESHOP, "eShop GetTitlePackageInfos", prev);
        log_infos("eShop GetTitlePackageInfos", r, (const uint8_t *) infos, ids, count);
    }
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(GetTitlePackageInfos_eShop, WUPS_LOADER_LIBRARY_NN_NIM,
                              GetTitlePackageInfos__Q2_2nn3nimFPQ3_2nn3nim16TitlePackageInfoPCULUi,
                              WUPS_FP_TARGET_PROCESS_ESHOP);

DECL_FUNCTION(NimResult, UnregisterTitlePackageTask_eShop, uint64_t packageId) {
    applet_ensure_started(SLOT_ESHOP);
    log_line("eShop UnregisterTitlePackageTask: call packageId=%016llX", (unsigned long long) packageId);
    NimResult r = real_UnregisterTitlePackageTask_eShop(packageId);
    log_line("eShop UnregisterTitlePackageTask: packageId=%016llX -> res=0x%08X r4=0x%08X", (unsigned long long) packageId, r.value,
             r.extra);
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(UnregisterTitlePackageTask_eShop, WUPS_LOADER_LIBRARY_NN_NIM,
                              UnregisterTitlePackageTask__Q2_2nn3nimFUL, WUPS_FP_TARGET_PROCESS_ESHOP);

DECL_FUNCTION(uint32_t, GetNumTitlePackages_eShop, void) {
    applet_ensure_started(SLOT_ESHOP);
    uint32_t n = real_GetNumTitlePackages_eShop();
    log_line("eShop GetNumTitlePackages: -> %u", n);
    return n;
}
WUPS_MUST_REPLACE_FOR_PROCESS(GetNumTitlePackages_eShop, WUPS_LOADER_LIBRARY_NN_NIM, GetNumTitlePackages__Q2_2nn3nimFv,
                              WUPS_FP_TARGET_PROCESS_ESHOP);

DECL_FUNCTION(NimResult, ListTitlePackages_eShop, uint64_t *ids, uint32_t max) {
    applet_ensure_started(SLOT_ESHOP);
    NimResult r = real_ListTitlePackages_eShop(ids, max);
    log_ids("eShop ListTitlePackages", r, ids, max);
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(ListTitlePackages_eShop, WUPS_LOADER_LIBRARY_NN_NIM, ListTitlePackages__Q2_2nn3nimFPULUi,
                              WUPS_FP_TARGET_PROCESS_ESHOP);

// ---------------------------------------------------------------------------
// Download Management process (12): nn_nim / nn_ndm calls
// ---------------------------------------------------------------------------
DECL_FUNCTION(NimResult, GetTitlePackageInfos_DM, void *infos, const uint64_t *ids, uint32_t count) {
    applet_ensure_started(SLOT_DM);
    NimResult r = real_GetTitlePackageInfos_DM(infos, ids, count);
    uint32_t prev = dedup_check(&s_slots[SLOT_DM].dd_infos, hash_infos(r.value, infos, ids, count));
    if (prev != DD_SKIP) {
        dedup_prefix(SLOT_DM, "DM GetTitlePackageInfos", prev);
        log_infos("DM GetTitlePackageInfos", r, (const uint8_t *) infos, ids, count);
    }
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(GetTitlePackageInfos_DM, WUPS_LOADER_LIBRARY_NN_NIM,
                              GetTitlePackageInfos__Q2_2nn3nimFPQ3_2nn3nim16TitlePackageInfoPCULUi,
                              WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

DECL_FUNCTION(NimResult, ListTitlePackagesStatically_DM, uint64_t *ids, uint32_t max) {
    applet_ensure_started(SLOT_DM);
    NimResult r = real_ListTitlePackagesStatically_DM(ids, max);
    log_ids("DM ListTitlePackagesStatically", r, ids, max);
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(ListTitlePackagesStatically_DM, WUPS_LOADER_LIBRARY_NN_NIM,
                              ListTitlePackagesStatically__Q2_2nn3nimFPULUi, WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

DECL_FUNCTION(NimResult, QuerySchedulerStatus_DM, void *status) {
    applet_ensure_started(SLOT_DM);
    NimResult r = real_QuerySchedulerStatus_DM(status);
    if (r.value == 0 && status) {
        const uint8_t *p = (const uint8_t *) status;
        log_line("DM QuerySchedulerStatus: res=0x%08X bytes=%02X %02X %02X %02X (%u,%u,%u,%u)", r.value, p[0], p[1], p[2], p[3],
                 p[0], p[1], p[2], p[3]);
    } else {
        log_line("DM QuerySchedulerStatus: res=0x%08X r4=0x%08X", r.value, r.extra);
    }
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(QuerySchedulerStatus_DM, WUPS_LOADER_LIBRARY_NN_NIM,
                              QuerySchedulerStatus__Q2_2nn3nimFPQ3_2nn3nim15SchedulerStatus,
                              WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

DECL_FUNCTION(NimResult, GetIconDatabaseEntries_DM, void *entries, const uint64_t *ids, uint32_t count) {
    applet_ensure_started(SLOT_DM);
    NimResult r = real_GetIconDatabaseEntries_DM(entries, ids, count);
    uint32_t n  = count < 4 ? count : 4;
    uint32_t h  = 2166136261u;
    h           = fnv1a(h, &r.value, 4);
    h           = fnv1a(h, &count, 4);
    if (ids && count) h = fnv1a(h, ids, (size_t) (count < 16 ? count : 16) * 8);
    if (r.value == 0 && entries && n) h = fnv1a(h, entries, (size_t) n * 0x12060);
    uint32_t prev = dedup_check(&s_slots[SLOT_DM].dd_icons, h);
    if (prev != DD_SKIP) {
        dedup_prefix(SLOT_DM, "DM GetIconDatabaseEntries", prev);
        log_line("DM GetIconDatabaseEntries: res=0x%08X r4=0x%08X count=%u id0=%016llX", r.value, r.extra, count,
                 (unsigned long long) (ids && count ? ids[0] : 0));
        if (r.value == 0 && entries) {
            for (uint32_t i = 0; i < n; i++) {
                char hex[0x40 * 2 + 1];
                bytes_hex(hex, sizeof(hex), (const uint8_t *) entries + (size_t) i * 0x12060, 0x40);
                log_line("  entry[%u] id=%016llX first40=%s", i, (unsigned long long) (ids && i < count ? ids[i] : 0), hex);
            }
        }
    }
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(GetIconDatabaseEntries_DM, WUPS_LOADER_LIBRARY_NN_NIM,
                              GetIconDatabaseEntries__Q2_2nn3nimFPQ3_2nn3nim17IconDatabaseEntryPCULUi,
                              WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

DECL_FUNCTION(NimResult, UnregisterTitlePackageTask_DM, uint64_t packageId) {
    applet_ensure_started(SLOT_DM);
    log_line("DM UnregisterTitlePackageTask: call packageId=%016llX", (unsigned long long) packageId);
    NimResult r = real_UnregisterTitlePackageTask_DM(packageId);
    log_line("DM UnregisterTitlePackageTask: packageId=%016llX -> res=0x%08X r4=0x%08X", (unsigned long long) packageId, r.value,
             r.extra);
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(UnregisterTitlePackageTask_DM, WUPS_LOADER_LIBRARY_NN_NIM,
                              UnregisterTitlePackageTask__Q2_2nn3nimFUL, WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

DECL_FUNCTION(uint32_t, GetNumTitlePackages_DM, void) {
    applet_ensure_started(SLOT_DM);
    uint32_t n = real_GetNumTitlePackages_DM();
    log_line("DM GetNumTitlePackages: -> %u", n);
    return n;
}
WUPS_MUST_REPLACE_FOR_PROCESS(GetNumTitlePackages_DM, WUPS_LOADER_LIBRARY_NN_NIM, GetNumTitlePackages__Q2_2nn3nimFv,
                              WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

DECL_FUNCTION(NimResult, GetDaemonStatus_DM, void *status, uint32_t daemonName) {
    applet_ensure_started(SLOT_DM);
    NimResult r          = real_GetDaemonStatus_DM(status, daemonName);
    uint32_t statusValue = 0xFFFFFFFFu;
    if (r.value == 0 && status) statusValue = *(volatile uint32_t *) status;
    uint32_t h = 2166136261u;
    h          = fnv1a(h, &r.value, 4);
    h          = fnv1a(h, &daemonName, 4);
    h          = fnv1a(h, &statusValue, 4);
    uint32_t prev = dedup_check(&s_slots[SLOT_DM].dd_daemon, h);
    if (prev != DD_SKIP) {
        dedup_prefix(SLOT_DM, "DM GetDaemonStatus", prev);
        if (r.value == 0)
            log_line("DM GetDaemonStatus(daemon=%u): -> res=0x%08X status=%u (0x%08X)", daemonName, r.value, statusValue, statusValue);
        else
            log_line("DM GetDaemonStatus(daemon=%u): -> res=0x%08X r4=0x%08X (status not read)", daemonName, r.value, r.extra);
    }
    return r;
}
WUPS_MUST_REPLACE_FOR_PROCESS(GetDaemonStatus_DM, WUPS_LOADER_LIBRARY_NN_NDM,
                              GetDaemonStatus__Q2_2nn3ndmFPQ4_2nn3ndm7IDaemon6StatusQ4_2nn3ndm4Cafe10DaemonName,
                              WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

// ---------------------------------------------------------------------------
// Applet start trigger (coreinit FSOpenFile)
//
// WUPS lifecycle hooks never run in the eShop or DM process, so these hooks
// start the applet probe (and, in DM, the scope.rpx hooks) on the first file
// open of the applet. They call the real function and return its result.
// ---------------------------------------------------------------------------
DECL_FUNCTION(FSStatus, FSOpenFile_ProbeEShop, FSClient *client, FSCmdBlock *block, const char *path, const char *mode,
              FSFileHandle *handle, FSErrorFlag errorMask) {
    FSStatus res = real_FSOpenFile_ProbeEShop(client, block, path, mode, handle, errorMask);
    if (is_eshop_title(OSGetTitleID())) applet_ensure_started(SLOT_ESHOP);
    return res;
}
WUPS_MUST_REPLACE_FOR_PROCESS(FSOpenFile_ProbeEShop, WUPS_LOADER_LIBRARY_COREINIT, FSOpenFile, WUPS_FP_TARGET_PROCESS_ESHOP);

DECL_FUNCTION(FSStatus, FSOpenFile_ProbeDM, FSClient *client, FSCmdBlock *block, const char *path, const char *mode,
              FSFileHandle *handle, FSErrorFlag errorMask) {
    FSStatus res = real_FSOpenFile_ProbeDM(client, block, path, mode, handle, errorMask);
    if (is_dm_title(OSGetTitleID())) applet_ensure_started(SLOT_DM);
    return res;
}
WUPS_MUST_REPLACE_FOR_PROCESS(FSOpenFile_ProbeDM, WUPS_LOADER_LIBRARY_COREINIT, FSOpenFile, WUPS_FP_TARGET_PROCESS_DOWNLOAD_MANAGER);

// ---------------------------------------------------------------------------
// SD writer (Wii U Menu process only)
//
// The Menu has the normal "fs:/" devoptab. File writes happen only from the
// writer thread (Menu / other slots), from ON_ACQUIRED_FOREGROUND (eShop / DM
// slots, after the applet closed) and from the exit hooks of the Menu process.
// ---------------------------------------------------------------------------
static bool flush_lock_take() {
    for (int i = 0; i < 300; i++) {
        if (__atomic_exchange_n(&s_flush_lock, 1, __ATOMIC_ACQUIRE) == 0) return true;
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
    return false;
}

static void flush_lock_give() { __atomic_store_n(&s_flush_lock, 0, __ATOMIC_RELEASE); }

static bool file_append(const char *rel, const char *data, size_t len) {
    char path[160];
    snprintf(path, sizeof(path), "fs:/vol/external01/%s", rel);
    FILE *f = fopen(path, "a");
    if (!f) return false;
    size_t w = fwrite(data, 1, len, f);
    int rc   = fclose(f);
    return w == len && rc == 0;
}

static bool write_dropped_note(int si, uint32_t dropped) {
    OSCalendarTime ct;
    OSTicksToCalendarTime(OSGetTime(), &ct);
    char line[160];
    int n = snprintf(line, sizeof(line), "[%02d:%02d:%02d.%03d %s] dm-tracer: %u line(s) dropped (buffer full)\n", ct.tm_hour,
                     ct.tm_min, ct.tm_sec, ct.tm_msec, slot_tag(si), dropped);
    if (n <= 0 || n >= (int) sizeof(line)) return false;
    return file_append(slot_rel(si), line, (size_t) n);
}

// Writes complete lines of one slot (a partial line waits for the next try).
// Returns true when nothing complete is left to write.
static bool flush_slot_unlocked(int si) {
    ProcSlot *s = &s_slots[si];
    for (int rounds = 0; rounds < 16; rounds++) {
        if (!slot_try_lock(s, 20)) return false;
        uint32_t n    = s->len;
        uint32_t upto = n;
        while (upto > 0 && s->buf[upto - 1] != '\n') upto--; // complete lines only
        uint32_t dropped = s->dropped;
        if (upto > (uint32_t) sizeof(s_tx)) {
            upto = (uint32_t) sizeof(s_tx);
            while (upto > 0 && s->buf[upto - 1] != '\n') upto--;
        }
        if (upto == 0 && dropped == 0) {
            slot_unlock(s);
            return true;
        }
        if (upto) memcpy(s_tx, s->buf, upto);
        slot_unlock(s);
        if (upto) {
            if (!file_append(slot_rel(si), s_tx, upto)) return false;
            // The bytes are on the SD card now: wait for the lock and remove
            // them, so a retry can never write the same lines again.
            slot_lock_wait(s);
            if (s->len >= upto) {
                if (s->len > upto) memmove(s->buf, s->buf + upto, s->len - upto);
                s->len -= upto;
            }
            slot_unlock(s);
            continue;
        }
        // No complete line is waiting, but lines were dropped: report that once.
        if (!write_dropped_note(si, dropped)) return false;
        slot_lock_wait(s);
        if (s->dropped >= dropped) s->dropped -= dropped;
        else s->dropped = 0;
        slot_unlock(s);
    }
    return false;
}

static bool flush_slot(int si) {
    if (!flush_lock_take()) return false;
    bool ok = flush_slot_unlocked(si);
    flush_lock_give();
    return ok;
}

// The applet process is gone: get ready for the next launch. The flags and
// dedup state are always cleared; lines that could not be written stay in the
// buffer for the next flush.
static void reset_applet_slot(int si) {
    ProcSlot *s = &s_slots[si];
    s->banner        = 0;
    s->probe_started = 0;
    s->dm_setup_done = 0;
    memset(&s->dd_infos, 0, sizeof(s->dd_infos));
    memset(&s->dd_icons, 0, sizeof(s->dd_icons));
    memset(&s->dd_daemon, 0, sizeof(s->dd_daemon));
    if (__atomic_load_n(&s->len, __ATOMIC_ACQUIRE) == 0) s->dropped = 0;
}

// Handles one closed applet slot: release a lock the dead process could have
// left held, add the last dedup note, write the slot to the SD card and get it
// ready for the next launch. Call only from the Menu process when the applet
// is closed (ON_ACQUIRED_FOREGROUND).
static void applet_closed(int si) {
    __atomic_store_n(&s_slots[si].lock, 0, __ATOMIC_RELEASE);
    flush_dedup(si);
    flush_slot(si);
    reset_applet_slot(si);
}

static int writer_entry(int argc, void *argv) {
    (void) argc;
    (void) argv;
    OSSleepTicks(OSMillisecondsToTicks(4000)); // let the Menu settle after boot
    for (;;) {
        bool ok = flush_slot(SLOT_MENU);
        ok      = flush_slot(SLOT_OTHER) && ok;
        OSSleepTicks(OSMillisecondsToTicks(ok ? 100 : 500));
    }
    return 0;
}

static void start_writer() {
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&s_writer_started, &expected, 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;
    memset(&s_writer_thread, 0, sizeof(s_writer_thread));
    if (!OSCreateThread(&s_writer_thread, writer_entry, 0, nullptr, s_writer_stack + sizeof(s_writer_stack),
                        sizeof(s_writer_stack), 30, (OSThreadAttributes) (OS_THREAD_ATTRIB_AFFINITY_ANY | OS_THREAD_ATTRIB_DETACHED))) {
        log_line("dm-tracer: writer thread creation failed");
        __atomic_store_n(&s_writer_started, 0, __ATOMIC_RELEASE);
        return;
    }
    OSResumeThread(&s_writer_thread);
}

// ---------------------------------------------------------------------------
// Lifecycle (Wii U Menu and game / Health and Safety processes only)
// ---------------------------------------------------------------------------
INITIALIZE_PLUGIN() {
    // Runs once per boot, in the first process that loads the plugins
    // (Health and Safety Information, title 000500101004E200).
    log_line("dm-tracer: INITIALIZE_PLUGIN");
}

ON_APPLICATION_START() {
    log_line("dm-tracer: ON_APPLICATION_START");
    if (in_menu_process()) {
        start_writer();
        start_probe(SLOT_MENU);
    }
}

// The Wii U Menu gives the screen to an applet (the eShop, Download
// Management, HOME Menu...). Nothing is written here: the Menu's writer thread
// waits until the Menu has the screen again.
ON_RELEASE_FOREGROUND() {
    if (in_menu_process()) log_line("dm-tracer: ON_RELEASE_FOREGROUND");
}

// The Menu has the screen again: the applet closed and its process is gone.
ON_ACQUIRED_FOREGROUND() {
    if (!in_menu_process()) return;
    log_line("dm-tracer: ON_ACQUIRED_FOREGROUND");
    // The applets are closed: write their slots and reset them (wiiu-eshop writes
    // its files here too, so the Menu has the SD devoptab and no applet runs).
    applet_closed(SLOT_ESHOP);
    applet_closed(SLOT_DM);
    flush_slot(SLOT_MENU);
}

ON_APPLICATION_REQUESTS_EXIT() {
    flush_dedup(slot_for_title(OSGetTitleID()));
    log_line("dm-tracer: ON_APPLICATION_REQUESTS_EXIT");
    if (in_menu_process()) {
        flush_slot(SLOT_MENU);
        flush_slot(SLOT_OTHER);
    }
}

ON_APPLICATION_ENDS() {
    flush_dedup(slot_for_title(OSGetTitleID()));
    log_line("dm-tracer: ON_APPLICATION_ENDS");
    if (in_menu_process()) {
        flush_slot(SLOT_MENU);
        flush_slot(SLOT_OTHER);
    }
}

DEINITIALIZE_PLUGIN() {
    log_line("dm-tracer: DEINITIALIZE_PLUGIN");
    if (in_menu_process()) {
        flush_slot(SLOT_MENU);
        flush_slot(SLOT_OTHER);
    }
}
