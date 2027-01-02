// Account-free eShop launch compatibility (merged from eshop-account-compat).
// Hooks are registered for the Wii U Menu process (launch checks, launch
// metadata, meta XML, FS meta.xml reads, nn::act), for the HOME Menu process
// (its eShop launch checks, launch/title meta XML, eShop switch, a direct SD
// log and process probes), and for the eShop process (network time). All hooks
// pass the real result through unless it is an eShop
// account/network gate, so region, age rating, parental PIN and other launch
// checks stay in force. Logging and Menu launch-state reads run only for eShop
// calls or while an eShop launch is in progress; other games pass through silently.

#include "account_compat.h"

#include "config.h"
#include "local_server.h"
#include "launch_marker.h"
#include "sdfs.h"

#include <wups.h>
#include <wups/function_patching.h>

#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <coreinit/dynload.h>
#include <coreinit/mcp.h>
#include <coreinit/memorymap.h>
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <kernel/kernel.h>
#include <nn/acp/title.h>

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Defined in main.cpp: early launch setup for the eShop process (URL rewrite + local server).
void eshop_launch_probe(const char *trigger);

namespace {

// Nintendo eShop system applet title IDs (WiiUBrew Title database).
constexpr uint64_t kEshopTitleJpn = 0x000500301001400AULL; // JPN, WUP-N-HAEJ
constexpr uint64_t kEshopTitleUsa = 0x000500301001410AULL; // USA, WUP-N-HAEE
constexpr uint64_t kEshopTitleEur = 0x000500301001420AULL; // EUR, WUP-N-HAEP
constexpr uint64_t kEshopPrefix    = 0x0005003000000000ULL;

bool active() { return g_cfg.enabled && g_cfg.account_compat; }

// Short window around an eShop launch attempt. The Wii U Menu's AppStartDialog
// looks at nn::act account status after the ACP launch/meta checks. Inside this
// window the Menu-only nn::act hooks below answer "network account present" so
// the NNID registration prompt is skipped; outside it every result is unchanged.
constexpr uint32_t kEshopLaunchWindowMs = 8000;
uint32_t s_eshopLaunchWindowUntilMs   = 0; // volatile through __atomic builtins
uint32_t s_menuActLogCount            = 0;
constexpr uint32_t kMenuActLogLimit   = 128;

uint32_t currentMs() { return static_cast<uint32_t>(OSTicksToMilliseconds(OSGetTime())); }

// The eShop title launch checks are the proven Menu path that runs right before the eShop
// starts. Refresh the copied account here so the store shows the user that launched it
// (the user can change without the Wii U Menu restarting). Several checks run together:
// one refresh per 2 s is enough.
uint32_t s_profileRefreshAtMs = 0;
void refreshProfileForLaunch() {
    const uint32_t now  = currentMs();
    const uint32_t last = __atomic_load_n(&s_profileRefreshAtMs, __ATOMIC_RELAXED);
    if (last != 0 && static_cast<int32_t>(now - last) >= 0 && static_cast<int32_t>(now - last) < 2000) return;
    __atomic_store_n(&s_profileRefreshAtMs, now, __ATOMIC_RELAXED);
    const int n = local_server_cache_mii();
    account_compat_log("Menu eShop launch: account refreshed: slot %d, Mii %d bytes", local_server_account_slot(), n);
}

void armEshopLaunchWindow() {
    __atomic_store_n(&s_eshopLaunchWindowUntilMs, currentMs() + kEshopLaunchWindowMs, __ATOMIC_RELAXED);
}

bool eshopLaunchWindowActive() {
    const uint32_t until = __atomic_load_n(&s_eshopLaunchWindowUntilMs, __ATOMIC_RELAXED);
    return static_cast<int32_t>(until - currentMs()) > 0;
}

bool menuLogAllow() {
    if (__atomic_load_n(&s_menuActLogCount, __ATOMIC_RELAXED) >= kMenuActLogLimit) return false;
    __atomic_add_fetch(&s_menuActLogCount, 1, __ATOMIC_RELAXED);
    return true;
}

bool isEshopTitle(uint64_t titleId) {
    return titleId == kEshopTitleJpn || titleId == kEshopTitleUsa || titleId == kEshopTitleEur;
}

bool isEshopLow(uint32_t titleId) {
    return titleId == 0x1001400Au || titleId == 0x1001410Au || titleId == 0x1001420Au;
}

// True when a 32-bit value looks like a readable, aligned pointer in MEM2.
bool readableRange(uint32_t addr, size_t len) {
    return addr >= 0x10000000u && addr < 0x20000000u && (addr & 3u) == 0 && len <= 0x20000000u - addr;
}

// ---------------------------------------------------------------------------
// Wii U Menu launch state (men.rpx, link address 0x02000000, relocated at runtime).
//
// The Menu is loaded at a runtime base; the link addresses below need a delta
// (observed 0x0BD00000 for the 10040200 Menu). The delta is found from the
// caller LR of the Menu account manager (link 0x020B1F6C / 0x020B1F88) and
// checked against the first instruction of the Menu launch worker (mflr r0 at
// link 0x020D8110). The known 0x0BD00000 delta is a validated fallback.
//
// Launch worker target:
//   DAT_100f5bbc -> +0x20 holder -> +0x0c worker -> +0x200/+0x204 title ID.
// All reads are range-checked; on any unexpected layout the result is "pass".
constexpr uint32_t kMenuLaunchCheckControllerGlobal   = 0x100f5bbcu;
constexpr uint32_t kMenuLaunchCheckStateOffset        = 0x48u;
constexpr uint32_t kMenuLaunchCheckErrorOffset        = 0x4cu;
constexpr uint32_t kMenuLaunchCheckHolderOffset       = 0x20u;
constexpr uint32_t kMenuLaunchCheckHolderWorkerOffset = 0x0cu;
constexpr uint32_t kMenuLaunchCheckWorkerTitleOffset  = 0x200u;
constexpr uint32_t kMenuLaunchCheckWorkerTitleSize    = 8u;
constexpr uint32_t kMenuLaunchWorkerFunction          = 0x020d8110u; // mflr r0 ...
constexpr uint32_t kMenuLaunchWorkerFirstInsn         = 0x7C0802A6u;
constexpr uint32_t kMenuAccountManagerLr1             = 0x020b1f6cu;
constexpr uint32_t kMenuAccountManagerLr2             = 0x020b1f88u;
constexpr uint32_t kMenuAccountManagerCall1           = 0x485BE269u; // bl at link 0x020B1F68
constexpr uint32_t kMenuAccountManagerCall2           = 0x485BE24Du; // bl at link 0x020B1F84
constexpr uint32_t kMenuKnownDelta                    = 0x0BD00000u;
uint32_t s_menuDelta                                  = 0;

struct MenuLaunchInfo {
    uint32_t delta = 0;
    bool controllerFound = false;
    uint32_t controllerState = 0;
    int32_t controllerError = 0;
    bool workerFound = false;
    uint64_t workerTitle = 0;
};

uint32_t menuRead32(uint32_t addr) {
    uint32_t value = 0;
    memcpy(&value, reinterpret_cast<const void *>(static_cast<uintptr_t>(addr)), sizeof(value));
    return value;
}

bool isReadableMenuCode(uint32_t addr) {
    return addr >= 0x08000000u && addr < 0x10000000u && (addr & 3u) == 0;
}

bool validateMenuDelta(uint32_t delta) {
    if (delta < 0x08000000u || delta > 0x0F000000u || (delta & 0xFFFu) != 0) return false;
    const uint32_t fn = kMenuLaunchWorkerFunction + delta;
    if (!isReadableMenuCode(fn) || menuRead32(fn) != kMenuLaunchWorkerFirstInsn) return false;
    if (!readableRange(kMenuLaunchCheckControllerGlobal + delta, 4)) return false;
    return true;
}

uint32_t ensureMenuDelta(uint32_t callerLr) {
    const uint32_t cached = __atomic_load_n(&s_menuDelta, __ATOMIC_RELAXED);
    if (cached != 0) return cached;
    struct Anchor {
        uint32_t lr;
        uint32_t callInsn;
    };
    const Anchor anchors[2] = {{kMenuAccountManagerLr1, kMenuAccountManagerCall1},
                               {kMenuAccountManagerLr2, kMenuAccountManagerCall2}};
    for (const Anchor &anchor : anchors) {
        if (callerLr < anchor.lr) continue;
        // The actual caller executes at callerLr; its call instruction must be the
        // known Menu account-manager call before any other Menu address is probed.
        if (!isReadableMenuCode(callerLr - 4) || menuRead32(callerLr - 4) != anchor.callInsn) continue;
        const uint32_t delta = callerLr - anchor.lr;
        if (!validateMenuDelta(delta)) continue;
        __atomic_store_n(&s_menuDelta, delta, __ATOMIC_RELAXED);
        return delta;
    }
    if (validateMenuDelta(kMenuKnownDelta)) {
        __atomic_store_n(&s_menuDelta, kMenuKnownDelta, __ATOMIC_RELAXED);
        return kMenuKnownDelta;
    }
    return 0;
}

bool menuWorkerIsEshop(const MenuLaunchInfo &info) { return info.workerFound && isEshopTitle(info.workerTitle); }

MenuLaunchInfo readMenuLaunchInfo() {
    MenuLaunchInfo info;
    info.delta = __atomic_load_n(&s_menuDelta, __ATOMIC_RELAXED);
    if (info.delta == 0) return info;
    const uint32_t controllerGlobal = kMenuLaunchCheckControllerGlobal + info.delta;
    if (!readableRange(controllerGlobal, 4)) return info;
    const uint32_t controller = menuRead32(controllerGlobal);
    if (!readableRange(controller, kMenuLaunchCheckErrorOffset + 4)) return info;
    info.controllerFound = true;
    info.controllerState = menuRead32(controller + kMenuLaunchCheckStateOffset);
    info.controllerError = static_cast<int32_t>(menuRead32(controller + kMenuLaunchCheckErrorOffset));
    const uint32_t holder = menuRead32(controller + kMenuLaunchCheckHolderOffset);
    if (!readableRange(holder, kMenuLaunchCheckHolderWorkerOffset + 4)) return info;
    const uint32_t worker = menuRead32(holder + kMenuLaunchCheckHolderWorkerOffset);
    if (!readableRange(worker, kMenuLaunchCheckWorkerTitleOffset + kMenuLaunchCheckWorkerTitleSize)) return info;
    const uint32_t hi = menuRead32(worker + kMenuLaunchCheckWorkerTitleOffset);
    const uint32_t lo = menuRead32(worker + kMenuLaunchCheckWorkerTitleOffset + 4);
    if (hi != 0 || lo != 0) {
        info.workerFound = true;
        info.workerTitle = (static_cast<uint64_t>(hi) << 32) | lo;
    }
    return info;
}

// Recognises the eShop title in the register arguments of launch/meta calls whose
// exact signature is not public: a1 may point to an MCPTitleListType (titleId is
// the first 8 bytes), or the 64-bit title ID may be split over a1/a2, or a1/a2
// may hold the low 32 bits of an eShop title ID.
bool detectEshopTitleInArgs(uint32_t a1, uint32_t a2, uint64_t *outId) {
    if (readableRange(a1, sizeof(uint64_t))) {
        uint64_t titleId = 0;
        memcpy(&titleId, reinterpret_cast<const void *>(static_cast<uintptr_t>(a1)), sizeof(titleId));
        if (isEshopTitle(titleId)) {
            if (outId) *outId = titleId;
            return true;
        }
    }
    const uint64_t pair = (static_cast<uint64_t>(a1) << 32) | a2;
    if (isEshopTitle(pair)) {
        if (outId) *outId = pair;
        return true;
    }
    if (isEshopLow(a1)) {
        if (outId) *outId = kEshopPrefix | a1;
        return true;
    }
    if (isEshopLow(a2)) {
        if (outId) *outId = kEshopPrefix | a2;
        return true;
    }
    return false;
}

/*
 * True only for the results that mean "a network connection or a network account
 * is required":
 *
 *   -1005 ACP_RESULT_NET_SETTING_REQUIRED
 *   -1006 ACP_RESULT_NET_ACCOUNT_REQUIRED
 *   -1007 ACP_RESULT_NET_ACCOUNT_ERROR
 *
 * Also accepts the positive ACPStatus values of the Wii U Menu 157-0111/0112/0113
 * and 157-1111/1112/1113 messages, and the raw nn::Result encoding of the same
 * ACP errors (module 3, level 5, descriptions 0x1F680..0x1F7FF).
 *
 * Region, age rating, PIN, missing title and all other results are left as they
 * are, so the plugin never overrides unrelated access controls.
 */
bool isAccountOrNetworkGateResult(int32_t result) {
    switch (result) {
        case -1005:
        case -1006:
        case -1007:
            return true;
        default:
            break;
    }
    const uint32_t status = static_cast<uint32_t>(result);
    if (status == 0x0111u || status == 0x0112u || status == 0x0113u || status == 0x1111u || status == 0x1112u ||
        status == 0x1113u) {
        return true;
    }
    if ((status >> 29) == 5u && ((status >> 20) & 0x1FFu) == 3u) {
        const uint32_t desc = status & 0xFFFFFu;
        if (desc >= 0x1F680u && desc < 0x1F800u) return true;
    }
    return false;
}

/*
 * Sets the account/network requirements to "optional" in the caller's in-memory
 * meta XML copy. meta.xml on the console is never written.
 * Values: 0 = not used, 1 = optional, 2 = required (convention used by the
 * community MetaParserU tool and homebrew_on_menu_plugin).
 */
void relaxLaunchMeta(ACPMetaXml *meta, const char *source) {
    if (meta == nullptr || !active()) return;
    if (!isEshopTitle(meta->title_id)) return;

    const uint32_t oldNetwork = meta->network_use;
    const uint32_t oldAccount = meta->online_account_use;
    if (meta->network_use > 1) meta->network_use = 1;
    if (meta->online_account_use > 1) meta->online_account_use = 1;

    account_compat_log("%s: eShop %016llX meta copy network_use %u -> %u, online_account_use %u -> %u (memory copy only)",
                       source, static_cast<unsigned long long>(meta->title_id), static_cast<unsigned>(oldNetwork),
                       static_cast<unsigned>(meta->network_use), static_cast<unsigned>(oldAccount),
                       static_cast<unsigned>(meta->online_account_use));
}

int32_t handleLaunchCheck(const char *fn, uint64_t titleId, int32_t result) {
    refreshProfileForLaunch();
    if (!active()) {
        account_compat_log("%s: eShop %016llX result %d (0x%08X) (account_compat=0, unchanged)", fn,
                           static_cast<unsigned long long>(titleId), result, static_cast<unsigned>(result));
        return result;
    }
    armEshopLaunchWindow();
    if (result == 0) {
        account_compat_log("%s: eShop %016llX allowed by the system", fn, static_cast<unsigned long long>(titleId));
        return result;
    }
    if (isAccountOrNetworkGateResult(result)) {
        account_compat_log("%s: eShop %016llX blocked by account/network gate (result %d, 0x%08X) -> returning 0 (allowed)",
                           fn, static_cast<unsigned long long>(titleId), result, static_cast<unsigned>(result));
        return 0;
    }
    account_compat_log("%s: eShop %016llX failed with unrelated result %d (0x%08X), left unchanged", fn,
                       static_cast<unsigned long long>(titleId), result, static_cast<unsigned>(result));
    return result;
}

// ---------------------------------------------------------------------------
// Menu-process eShop path helper
// ---------------------------------------------------------------------------
char lowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equalNoCaseN(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (lowerAscii(a[i]) != lowerAscii(b[i])) return false;
        if (a[i] == '\0') return true;
    }
    return true;
}

bool containsNoCase(const char *hay, const char *needle) {
    const size_t n = strlen(needle);
    if (n == 0) return true;
    for (const char *p = hay; *p; p++) {
        if (equalNoCaseN(p, needle, n)) return true;
    }
    return false;
}

bool isEshopPath(const char *path) {
    if (path == nullptr) return false;
    return containsNoCase(path, "1001400a") || containsNoCase(path, "1001410a") || containsNoCase(path, "1001420a");
}

// ---------------------------------------------------------------------------
// Menu eShop launch trace
//
// Only eShop calls and calls made while an eShop launch is in progress (launch
// window armed or launch worker target is the eShop) are logged. Calls for
// other titles pass through without logging. Trace lines have their own limit
// (1024 per boot) and do not use the nn::act log limit.
// ---------------------------------------------------------------------------
constexpr uint32_t kMenuTraceLogLimit = 1024;
uint32_t s_menuTraceLogCount       = 0;

bool menuTraceAllow() {
    const uint32_t n = __atomic_add_fetch(&s_menuTraceLogCount, 1, __ATOMIC_RELAXED);
    if (n <= kMenuTraceLogLimit) return true;
    if (n == kMenuTraceLogLimit + 1) {
        account_compat_log("Menu trace: limit of %u lines reached, more launch-path calls are not logged",
                           static_cast<unsigned>(kMenuTraceLogLimit));
    }
    return false;
}

void menuTrace(const char *fmt, ...) {
    if (!active() || !menuTraceAllow()) return;
    char msg[400];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    msg[sizeof(msg) - 1] = '\0';
    account_compat_log("%s", msg);
}

bool inMenuMem(uint32_t addr) { return addr >= 0x10000000u && addr < 0x20000000u; }

bool readAsciiString(uint32_t addr, char *out, size_t outSize) {
    if (out == nullptr || outSize == 0) return false;
    out[0] = '\0';
    if (!inMenuMem(addr)) return false;
    const size_t limit = outSize - 1 < 72 ? outSize - 1 : 72;
    size_t i = 0;
    while (i < limit) {
        if (!inMenuMem(addr + static_cast<uint32_t>(i))) break;
        char c = 0;
        memcpy(&c, reinterpret_cast<const void *>(static_cast<uintptr_t>(addr + i)), 1);
        if (c == '\0') break;
        if (c < 0x20 || c > 0x7E) {
            if (i == 0) return false;
            break;
        }
        out[i++] = c;
    }
    out[i] = '\0';
    return i > 0;
}

uint64_t readTitleAt(uint32_t addr) {
    uint64_t title = 0;
    if (!readableRange(addr, sizeof(title))) return 0;
    memcpy(&title, reinterpret_cast<const void *>(static_cast<uintptr_t>(addr)), sizeof(title));
    return title;
}

bool looksLikeTitleId(uint64_t title) {
    const uint32_t hi = static_cast<uint32_t>(title >> 32);
    return hi >= 0x00050000u && hi < 0x00050100u;
}

void formatTitlePtr(char *out, size_t n, const void *ptr) {
    if (ptr == nullptr) {
        snprintf(out, n, "title=NULL");
        return;
    }
    const uint32_t p = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ptr));
    if (readableRange(p, 8)) {
        snprintf(out, n, "title=%016llX ptr=%08X",
                 static_cast<unsigned long long>(readTitleAt(p)), p);
    } else {
        snprintf(out, n, "title ptr=%08X (unreadable)", p);
    }
}

void formatRawArgs(char *out, size_t n, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    if (out == nullptr || n == 0) return;
    int w = snprintf(out, n, "args=%08X/%08X/%08X/%08X", a1, a2, a3, a4);
    size_t used = w > 0 ? static_cast<size_t>(w) : 0;
    if (used >= n) return;
    const uint64_t pair = (static_cast<uint64_t>(a1) << 32) | a2;
    if (looksLikeTitleId(pair)) {
        w = snprintf(out + used, n - used, " title=%016llX", static_cast<unsigned long long>(pair));
        if (w > 0) used += static_cast<size_t>(w);
        if (used >= n) return;
    } else if (readableRange(a1, 8)) {
        const uint64_t title = readTitleAt(a1);
        if (looksLikeTitleId(title)) {
            w = snprintf(out + used, n - used, " title@%08X=%016llX", a1,
                         static_cast<unsigned long long>(title));
            if (w > 0) used += static_cast<size_t>(w);
            if (used >= n) return;
        }
    }
    const uint32_t vals[4] = {a1, a2, a3, a4};
    char str[80];
    for (int i = 0; i < 4; i++) {
        if (readAsciiString(vals[i], str, sizeof(str))) {
            snprintf(out + used, n - used, " str@%d=\"%s\"", i + 1, str);
            return;
        }
    }
}

void traceMenuResult(const char *fn, const char *detail, int32_t result, uint32_t callerLr) {
    if (!active()) return;
    ensureMenuDelta(callerLr);
    const MenuLaunchInfo info = readMenuLaunchInfo();
    const bool window         = eshopLaunchWindowActive();
    menuTrace(
            "Menu %s: %s; result=%d (0x%08X), caller=0x%08X, delta=0x%08X, launch state=%u err=%d, worker=%016llX, "
            "window=%u",
            fn, detail, result, static_cast<unsigned>(result), callerLr, info.delta,
            static_cast<unsigned>(info.controllerState), info.controllerError,
            static_cast<unsigned long long>(info.workerTitle), window ? 1u : 0u);
}

void traceMenuEvent(const char *fn, const char *detail, uint32_t callerLr) {
    if (!active()) return;
    ensureMenuDelta(callerLr);
    const MenuLaunchInfo info = readMenuLaunchInfo();
    const bool window         = eshopLaunchWindowActive();
    menuTrace(
            "Menu %s: %s; caller=0x%08X, delta=0x%08X, launch state=%u err=%d, worker=%016llX, window=%u", fn, detail,
            callerLr, info.delta, static_cast<unsigned>(info.controllerState), info.controllerError,
            static_cast<unsigned long long>(info.workerTitle), window ? 1u : 0u);
}

void traceTitleCheck(const char *fn, const void *title, uint32_t extra1, uint32_t extra2, int32_t result,
                     uint32_t callerLr) {
    char titlePart[64];
    char detail[144];
    formatTitlePtr(titlePart, sizeof(titlePart), title);
    if (extra1 != 0 || extra2 != 0) {
        snprintf(detail, sizeof(detail), "%s extra=%08X/%08X", titlePart, extra1, extra2);
    } else {
        snprintf(detail, sizeof(detail), "%s", titlePart);
    }
    traceMenuResult(fn, detail, result, callerLr);
}

void traceRawCheck(const char *fn, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, int32_t result,
                   uint32_t callerLr) {
    char detail[192];
    formatRawArgs(detail, sizeof(detail), a1, a2, a3, a4);
    traceMenuResult(fn, detail, result, callerLr);
}

// ---------------------------------------------------------------------------
// HOME Menu process: eShop launch checks and trace ring
//
// HOME Menu (process ID 5, title 00050030-1001020A) has its own AppStart
// launch-check framework. It calls the public nn_acp launch-check functions
// and shows appStart_account_001 when a check returns -1006. HOME Menu gets no
// WUPS lifecycle callbacks and cannot write the SD log, so the hooks below only
// touch plugin memory. The Wii U Menu logger writes the ring to
// wiiu/wiiu-eshop/wiiu-eshop.log at its next start or foreground return. With
// logging=0 the ring, the probes and the direct SD log are all off.
//
// Only eShop titles are changed. Region, age rating, parental PIN, DRC and
// unrelated results pass through unchanged. No IOSU, nn::act (only a logging
// hook) or Menu launch-state reads happen here. The direct SD log uses a raw
// FS client and Mocha unlock; failures keep the ring fallback.
// ---------------------------------------------------------------------------
constexpr uint32_t kHomeAppMemStart     = 0x10000000u;
constexpr uint32_t kHomeAppMemEnd       = 0x50000000u;
constexpr uint32_t kHomeTraceSlots      = 64;
constexpr uint32_t kHomePendingWindowMs = 8000;

enum HomeTraceEvent : uint32_t {
    kHomeEventCheckTitleListEx = 1,
    kHomeEventCheckTitleList   = 2,
    kHomeEventCheckRaw         = 3,
    kHomeEventCheckRawEx       = 4,
    kHomeEventCheckNotRefer    = 5,
    kHomeEventCheckNotReferDrc = 6,
    kHomeEventLaunchMetaData   = 7,
    kHomeEventLaunchMetaXml    = 8,
    kHomeEventSwitchEshopHbm   = 9,
    kHomeEventTitleMetaXml     = 10,
    kHomeEventTitleMetaXmlDev  = 11,
    kHomeEventTitleSaveMetaXml = 12,
    kHomeEventActNetworkEx     = 13,
    kHomeEventProbeProcUi      = 14,
    kHomeEventProbeVpad        = 15,
    kHomeEventProbeGx2         = 16,
    kHomeEventPatchHomeAcp     = 17,
};

constexpr uint32_t kHomeFlagEshopTitle = 1u << 0;
constexpr uint32_t kHomeFlagGate       = 1u << 1; // raw result is -1006
constexpr uint32_t kHomeFlagOverride   = 1u << 2;
constexpr uint32_t kHomeFlagMetaTitle  = 1u << 3;
constexpr uint32_t kHomeFlagMetaRelax  = 1u << 4;
constexpr uint32_t kHomeFlagTitleRegs  = 1u << 5;
constexpr uint32_t kHomeFlagTitlePtr   = 1u << 6;
constexpr uint32_t kHomeFlagUnreadable = 1u << 7;
constexpr uint32_t kHomeFlagPending    = 1u << 8; // eShop pending flag active

struct HomeTraceEntry {
    uint32_t seq = 0;
    uint32_t event = 0;
    uint32_t callerLr = 0;
    uint32_t arg1 = 0;
    uint32_t arg2 = 0;
    uint32_t arg3 = 0;
    uint32_t arg4 = 0;
    uint64_t title = 0;
    int32_t rawResult = 0;
    int32_t finalResult = 0;
    uint32_t flags = 0;
};

HomeTraceEntry s_homeTrace[kHomeTraceSlots];
uint32_t s_homeTraceWritten = 0; // HOME Menu writes; the Menu logger reads and flushes
uint32_t s_homeTraceFlushed = 0;

// Direct SD log and probes (HOME Menu process).
SdSession s_homeSd __attribute__((aligned(0x40)));
uint32_t s_homeSdAttempts = 0;
bool s_homeSdReady = false;
uint32_t s_homeSdBusy = 0;
uint32_t s_homeLogDisabled = 0; // set from wiiu-eshop.ini (logging=0) in the HOME Menu process
uint32_t s_homeLogRequested = 0;
uint32_t s_homeProbeMask = 0;
uint32_t s_homeEshopPendingUntilMs = 0;
char s_homeLogText[8190] __attribute__((aligned(0x40)));

// HOME Menu uses its own nn_acp mapping in this test, so the WUPS
// FunctionPatcher target-5 entries do not reach its code. VPADRead and
// GX2SwapScanBuffers hooks do run in HOME; they call the runtime patch below.
typedef int32_t (*HomeCheckListExFn)(MCPTitleListType *, uint32_t);
typedef int32_t (*HomeRawCheckFn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
typedef int32_t (*HomeMetaDataFn)(void *);
typedef int32_t (*HomeMetaXmlFn)(ACPMetaXml *);
typedef int32_t (*HomeTitleMetaXmlFn)(uint32_t, uint32_t, ACPMetaXml *, uint32_t, uint32_t);

uint32_t s_homeRealAcpCheckListEx = 0;
uint32_t s_homeRealAcpCheckRawEx = 0;
uint32_t s_homeRealAcpCheckNotRefer = 0;
uint32_t s_homeRealAcpCheckNotReferDrc = 0;
uint32_t s_homeRealAcpLaunchMetaData = 0;
uint32_t s_homeRealAcpLaunchMetaXml = 0;
uint32_t s_homeRealAcpTitleMetaXmlDev = 0;
uint32_t s_homeRealAcpTitleMetaXml = 0;
uint32_t s_homeRealAcpTitleSaveMetaXml = 0;
uint32_t s_homeAcpPatchDone = 0;
uint32_t s_homeAcpPatchBusy = 0;
uint32_t s_homeAcpPatchAttempts = 0;

void homeSdWriteNow();
void homeAppendText(char *buf, size_t cap, size_t *used, const char *fmt, ...) {
    if (*used >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    const size_t avail = cap - *used;
    const int n        = vsnprintf(buf + *used, avail, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (static_cast<size_t>(n) >= avail) {
        *used = cap - 1;
    } else {
        *used += static_cast<size_t>(n);
    }
}

bool homeReadable(uint32_t addr, size_t len) {
    return addr >= kHomeAppMemStart && addr < kHomeAppMemEnd && (addr & 3u) == 0 &&
           len <= static_cast<size_t>(kHomeAppMemEnd - addr);
}

uint64_t homeReadTitle(uint32_t addr) {
    uint64_t title = 0;
    if (!homeReadable(addr, sizeof(title))) return 0;
    memcpy(&title, reinterpret_cast<const void *>(static_cast<uintptr_t>(addr)), sizeof(title));
    return title;
}

bool homeTitleInArgs(uint32_t a1, uint32_t a2, uint64_t *outTitle, uint32_t *outFlags) {
    if (outTitle) *outTitle = 0;
    if (outFlags) *outFlags = 0;
    const uint64_t pair = (static_cast<uint64_t>(a1) << 32) | a2;
    if (isEshopTitle(pair)) {
        if (outTitle) *outTitle = pair;
        if (outFlags) *outFlags |= kHomeFlagTitleRegs;
        return true;
    }
    if (isEshopLow(a1)) {
        if (outTitle) *outTitle = kEshopPrefix | a1;
        if (outFlags) *outFlags |= kHomeFlagTitleRegs;
        return true;
    }
    if (isEshopLow(a2)) {
        if (outTitle) *outTitle = kEshopPrefix | a2;
        if (outFlags) *outFlags |= kHomeFlagTitleRegs;
        return true;
    }
    if (homeReadable(a1, sizeof(uint64_t))) {
        const uint64_t title = homeReadTitle(a1);
        if (isEshopTitle(title)) {
            if (outTitle) *outTitle = title;
            if (outFlags) *outFlags |= kHomeFlagTitlePtr;
            return true;
        }
    }
    return false;
}

uint64_t homeAnyTitleInArgs(uint32_t a1, uint32_t a2) {
    const uint64_t pair = (static_cast<uint64_t>(a1) << 32) | a2;
    if (looksLikeTitleId(pair)) return pair;
    if (homeReadable(a1, sizeof(uint64_t))) {
        const uint64_t title = homeReadTitle(a1);
        if (looksLikeTitleId(title)) return title;
    }
    return 0;
}

void homeTraceRecord(uint32_t event, uint64_t title, int32_t rawResult, int32_t finalResult, uint32_t a1, uint32_t a2,
                     uint32_t a3, uint32_t a4, uint32_t flags, uint32_t callerLr) {
    if (!g_cfg.logging || __atomic_load_n(&s_homeLogDisabled, __ATOMIC_RELAXED) != 0) return;
    const uint32_t seq = __atomic_fetch_add(&s_homeTraceWritten, 1u, __ATOMIC_ACQ_REL);
    HomeTraceEntry &e  = s_homeTrace[seq % kHomeTraceSlots];
    __atomic_store_n(&e.seq, 0xFFFFFFFFu, __ATOMIC_RELEASE);
    e.event       = event;
    e.callerLr    = callerLr;
    e.arg1        = a1;
    e.arg2        = a2;
    e.arg3        = a3;
    e.arg4        = a4;
    e.title       = title;
    e.rawResult   = rawResult;
    e.finalResult = finalResult;
    e.flags       = flags;
    __atomic_store_n(&e.seq, seq, __ATOMIC_RELEASE);
}

void homeTraceAndLog(uint32_t event, uint64_t title, int32_t rawResult, int32_t finalResult, uint32_t a1, uint32_t a2,
                     uint32_t a3, uint32_t a4, uint32_t flags, uint32_t callerLr) {
    if (!g_cfg.logging) return;
    homeTraceRecord(event, title, rawResult, finalResult, a1, a2, a3, a4, flags, callerLr);
    homeSdWriteNow(); // also re-reads the ini while disabled, so logging=1 works again without a reboot
}

void homeMarkEshopPending() {
    __atomic_store_n(&s_homeEshopPendingUntilMs, currentMs() + kHomePendingWindowMs, __ATOMIC_RELEASE);
}

void homeClearEshopPending() { __atomic_store_n(&s_homeEshopPendingUntilMs, 0u, __ATOMIC_RELEASE); }

bool homeEshopPendingActive() {
    const uint32_t until = __atomic_load_n(&s_homeEshopPendingUntilMs, __ATOMIC_ACQUIRE);
    if (until == 0) return false;
    if (static_cast<int32_t>(until - currentMs()) > 0) return true;
    __atomic_store_n(&s_homeEshopPendingUntilMs, 0u, __ATOMIC_RELAXED);
    return false;
}

int32_t handleHomeLaunchCheck(uint32_t event, uint64_t title, bool titleKnown, uint32_t a1, uint32_t a2, uint32_t a3,
                              uint32_t a4, uint32_t titleFlags, int32_t rawResult, uint32_t callerLr) {
    const bool eshop = titleKnown && isEshopTitle(title);
    if (eshop && (rawResult == 0 || rawResult == -1006)) {
        homeMarkEshopPending();
    } else if (!eshop) {
        homeClearEshopPending();
    }
    // HOME Menu maps raw -1006 to appStart_account_001. Other results
    // (-1005 network setting, -1007 account error, region, PIN, DRC...) stay.
    const bool gate           = rawResult == -1006;
    const bool override       = eshop && gate;
    const int32_t finalResult = override ? 0 : rawResult;
    if (eshop || gate) {
        const uint32_t flags = titleFlags | (eshop ? kHomeFlagEshopTitle : 0u) | (gate ? kHomeFlagGate : 0u) |
                               (override ? kHomeFlagOverride : 0u);
        homeTraceAndLog(event, title, rawResult, finalResult, a1, a2, a3, a4, flags, callerLr);
    }
    return finalResult;
}

int32_t handleHomeRawCheck(uint32_t event, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, int32_t result,
                           uint32_t callerLr) {
    if (!active()) return result;
    uint64_t title  = 0;
    uint32_t flags  = 0;
    const bool eshop = homeTitleInArgs(a1, a2, &title, &flags);
    if (!eshop) {
        const uint64_t any = homeAnyTitleInArgs(a1, a2);
        return handleHomeLaunchCheck(event, any, any != 0, a1, a2, a3, a4, flags, result, callerLr);
    }
    return handleHomeLaunchCheck(event, title, true, a1, a2, a3, a4, flags, result, callerLr);
}

int32_t handleHomeTitleListCheck(uint32_t event, const void *titlePtr, uint32_t a2, uint32_t a3, uint32_t a4,
                                 int32_t result, uint32_t callerLr) {
    if (!active()) return result;
    const uint32_t p       = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(titlePtr));
    const bool readable    = homeReadable(p, sizeof(uint64_t));
    const uint64_t title   = readable ? homeReadTitle(p) : 0;
    const bool known       = readable && looksLikeTitleId(title);
    const uint32_t flags   = kHomeFlagTitlePtr | (readable ? 0u : kHomeFlagUnreadable);
    return handleHomeLaunchCheck(event, title, known, p, a2, a3, a4, flags, result, callerLr);
}

bool relaxHomeLaunchMeta(ACPMetaXml *meta) {
    if (meta == nullptr || !active()) return false;
    const uint32_t p = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(meta));
    if (!homeReadable(p, sizeof(ACPMetaXml))) return false;
    if (!isEshopTitle(meta->title_id)) return false;
    bool changed = false;
    if (meta->network_use > 1) {
        meta->network_use = 1;
        changed           = true;
    }
    if (meta->online_account_use > 1) {
        meta->online_account_use = 1;
        changed                  = true;
    }
    return changed;
}

int32_t handleHomeLaunchMetaEvent(uint32_t event, void *buf, bool relaxXml, int32_t result, uint32_t callerLr) {
    if (!active()) return result;
    const uint32_t p         = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buf));
    const bool readable      = homeReadable(p, sizeof(uint64_t));
    const uint64_t metaTitle = readable ? homeReadTitle(p) : 0;
    const bool eshopTitle    = isEshopTitle(metaTitle);
    const bool pending       = homeEshopPendingActive();
    const bool otherTitle    = looksLikeTitleId(metaTitle) && !eshopTitle;
    const bool eshopContext  = eshopTitle || (pending && !otherTitle);
    const bool gate          = result == -1006;
    const bool override      = gate && eshopContext;
    const bool relaxed =
            relaxXml && result >= 0 && eshopContext && relaxHomeLaunchMeta(static_cast<ACPMetaXml *>(buf));
    const int32_t finalResult = override ? 0 : result;
    if (eshopContext || gate) {
        const uint32_t flags = (eshopTitle ? (kHomeFlagEshopTitle | kHomeFlagMetaTitle) : 0u) |
                               (pending ? kHomeFlagPending : 0u) | (gate ? kHomeFlagGate : 0u) |
                               (override ? kHomeFlagOverride : 0u) | (relaxed ? kHomeFlagMetaRelax : 0u) |
                               (readable ? 0u : kHomeFlagUnreadable);
        homeTraceAndLog(event, metaTitle, result, finalResult, p, 0, 0, 0, flags, callerLr);
    }
    return finalResult;
}

int32_t handleHomeTitleMetaEvent(uint32_t event, uint32_t titleHi, uint32_t titleLo, ACPMetaXml *metaxml, uint32_t extra,
                                 int32_t result, uint32_t callerLr) {
    if (!active()) return result;
    const uint64_t titleId = (static_cast<uint64_t>(titleHi) << 32) | titleLo;
    if (!isEshopTitle(titleId)) return result;
    const uint32_t p         = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml));
    const bool readable      = homeReadable(p, sizeof(uint64_t));
    const uint64_t metaTitle = readable ? homeReadTitle(p) : 0;
    const bool metaEshop     = isEshopTitle(metaTitle);
    const bool relaxed       = result >= 0 && relaxHomeLaunchMeta(metaxml);
    const uint32_t flags     = kHomeFlagEshopTitle | (metaEshop ? kHomeFlagMetaTitle : 0u) |
                           (relaxed ? kHomeFlagMetaRelax : 0u);
    homeTraceAndLog(event, titleId, result, result, titleHi, titleLo, p, extra, flags, callerLr);
    return result;
}

const char *homeEventName(uint32_t event) {
    switch (event) {
        case kHomeEventCheckTitleListEx:
            return "ACPCheckTitleLaunchByTitleListTypeEx";
        case kHomeEventCheckTitleList:
            return "ACPCheckTitleLaunchByTitleListType";
        case kHomeEventCheckRaw:
            return "ACPCheckTitleLaunch";
        case kHomeEventCheckRawEx:
            return "ACPCheckTitleLaunchEx";
        case kHomeEventCheckNotRefer:
            return "ACPCheckTitleNotReferAccountLaunch";
        case kHomeEventCheckNotReferDrc:
            return "ACPCheckTitleNotReferAccountLaunchAndDRC";
        case kHomeEventLaunchMetaData:
            return "ACPGetLaunchMetaData";
        case kHomeEventLaunchMetaXml:
            return "ACPGetLaunchMetaXml";
        case kHomeEventSwitchEshopHbm:
            return "_SYSSwitchToEShopFromHBM";
        case kHomeEventTitleMetaXml:
            return "ACPGetTitleMetaXml";
        case kHomeEventTitleMetaXmlDev:
            return "ACPGetTitleMetaXmlByDevice";
        case kHomeEventTitleSaveMetaXml:
            return "ACPGetTitleSaveMetaXml";
        case kHomeEventActNetworkEx:
            return "nn::act::IsNetworkAccountEx";
        case kHomeEventProbeProcUi:
            return "probe ProcUIProcessMessages";
        case kHomeEventProbeVpad:
            return "probe VPADRead";
        case kHomeEventProbeGx2:
            return "probe GX2SwapScanBuffers";
        case kHomeEventPatchHomeAcp:
            return "nn_acp runtime patch";
        default:
            return "home?";
    }
}

// Reads logging= from wiiu-eshop.ini with the HOME Menu SD session. HOME Menu has no
// WUPS configuration callback, so the file is the only source of the setting there.
bool homeIniLoggingOn() {
    const int n = sd_read_small(s_homeSd, INI_REL, s_homeLogText, static_cast<int>(sizeof(s_homeLogText)));
    if (n <= 0) return true; // no ini: default logging is on
    const char *p = s_homeLogText;
    while (*p != '\0') {
        const char *eol  = strchr(p, '\n');
        const size_t len = eol ? static_cast<size_t>(eol - p) : strlen(p);
        const char *l    = p;
        while (l < p + len && (*l == ' ' || *l == '\t')) l++;
        if (l < p + len && *l != '#' && *l != ';') {
            const char *eq = static_cast<const char *>(memchr(l, '=', static_cast<size_t>(p + len - l)));
            if (eq != nullptr) {
                const char *ke = eq;
                while (ke > l && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
                if (static_cast<size_t>(ke - l) == 7u && memcmp(l, "logging", 7u) == 0) {
                    const char *v = eq + 1;
                    while (v < p + len && (*v == ' ' || *v == '\t')) v++;
                    int value = 0;
                    while (v < p + len && *v >= '0' && *v <= '9') {
                        value = value * 10 + (*v - '0');
                        v++;
                    }
                    return value != 0;
                }
            }
        }
        if (eol == nullptr) break;
        p = eol + 1;
    }
    return true;
}

void homeSdWriteNow() {
    if (!g_cfg.logging) {
        __atomic_store_n(&s_homeLogRequested, 0u, __ATOMIC_RELEASE);
        return;
    }
    if (__atomic_exchange_n(&s_homeSdBusy, 1u, __ATOMIC_ACQUIRE) != 0) return;
    if (!__atomic_load_n(&s_homeSdReady, __ATOMIC_RELAXED)) {
        const uint32_t attempts = __atomic_load_n(&s_homeSdAttempts, __ATOMIC_RELAXED);
        if (attempts < 6u) {
            __atomic_store_n(&s_homeSdAttempts, attempts + 1u, __ATOMIC_RELAXED);
            if (sd_begin(s_homeSd)) __atomic_store_n(&s_homeSdReady, true, __ATOMIC_RELEASE);
        }
    }
    if (__atomic_load_n(&s_homeSdReady, __ATOMIC_RELAXED)) {
        if (!homeIniLoggingOn()) {
            // Keep the SD session open but write nothing; the next event re-reads the ini, so
            // logging=1 works again without a reboot.
            __atomic_store_n(&s_homeLogDisabled, 1u, __ATOMIC_RELEASE);
            __atomic_store_n(&s_homeLogRequested, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&s_homeSdBusy, 0u, __ATOMIC_RELEASE);
            return;
        }
        __atomic_store_n(&s_homeLogDisabled, 0u, __ATOMIC_RELEASE);
        size_t used = 0;
        const uint32_t written = __atomic_load_n(&s_homeTraceWritten, __ATOMIC_ACQUIRE);
        homeAppendText(s_homeLogText, sizeof(s_homeLogText), &used, "The Wii U eShop v1.0.0 HOME Menu direct log\n");
        homeAppendText(s_homeLogText, sizeof(s_homeLogText), &used,
                       "upid=%u title=%016llX enabled=%u account_compat=%u active=%u sd_attempts=%u\n",
                       static_cast<unsigned>(OSGetUPID()), static_cast<unsigned long long>(OSGetTitleID()),
                       static_cast<unsigned>(g_cfg.enabled ? 1u : 0u),
                       static_cast<unsigned>(g_cfg.account_compat ? 1u : 0u), active() ? 1u : 0u,
                       static_cast<unsigned>(__atomic_load_n(&s_homeSdAttempts, __ATOMIC_RELAXED)));
        homeAppendText(s_homeLogText, sizeof(s_homeLogText), &used, "probe_mask=0x%X trace_written=%u\n",
                       static_cast<unsigned>(__atomic_load_n(&s_homeProbeMask, __ATOMIC_RELAXED)),
                       static_cast<unsigned>(written));
        homeAppendText(s_homeLogText, sizeof(s_homeLogText), &used,
                       "flags 1=eShop-title 2=result-1006 4=changed-to-0 8=meta-title 16=meta-relaxed "
                       "32=title-regs 64=title-ptr 128=pointer-unreadable 256=pending-eShop\n");
        uint32_t start = written > kHomeTraceSlots ? written - kHomeTraceSlots : 0u;
        if (written - start > 32u) start = written - 32u;
        for (uint32_t seq = start; seq < written; seq++) {
            const HomeTraceEntry &e = s_homeTrace[seq % kHomeTraceSlots];
            if (__atomic_load_n(&e.seq, __ATOMIC_ACQUIRE) != seq) continue;
            homeAppendText(s_homeLogText, sizeof(s_homeLogText), &used,
                           "HOME[%u] %s: title=%016llX args=%08X/%08X/%08X/%08X raw=%d -> %d flags=0x%03X "
                           "caller=0x%08X\n",
                           static_cast<unsigned>(seq), homeEventName(e.event),
                           static_cast<unsigned long long>(e.title), e.arg1, e.arg2, e.arg3, e.arg4, e.rawResult,
                           e.finalResult, static_cast<unsigned>(e.flags), e.callerLr);
        }
        sd_mkdirs(s_homeSd, "wiiu/wiiu-eshop");
        const bool wrote = sd_write_small(s_homeSd, "wiiu/wiiu-eshop/wiiu-eshop-home.log", s_homeLogText, static_cast<int>(used));
        if (!wrote) {
            sd_end(s_homeSd);
            __atomic_store_n(&s_homeSdReady, false, __ATOMIC_RELEASE);
        }
    }
    __atomic_store_n(&s_homeLogRequested, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&s_homeSdBusy, 0u, __ATOMIC_RELEASE);
}

void homeProbe(uint32_t event, uint32_t extra) {
    if (!g_cfg.logging || __atomic_load_n(&s_homeLogDisabled, __ATOMIC_RELAXED) != 0) return;
    const uint32_t bit = 1u << (event - kHomeEventProbeProcUi);
    const uint32_t old = __atomic_fetch_or(&s_homeProbeMask, bit, __ATOMIC_ACQ_REL);
    if ((old & bit) == 0u) {
        homeTraceRecord(event, 0, 0, 0, static_cast<uint32_t>(OSGetUPID()), extra,
                        static_cast<uint32_t>(g_cfg.enabled ? 1u : 0u),
                        static_cast<uint32_t>(g_cfg.account_compat ? 1u : 0u), 0, 0);
        __atomic_store_n(&s_homeLogRequested, 1u, __ATOMIC_RELEASE);
    }
}

} // namespace

// ===========================================================================
// Wii U Menu process: meta XML copies
// ===========================================================================

uint64_t metaBufferTitle(const void *buf) {
    uint64_t title = 0;
    if (buf == nullptr) return 0;
    const uint32_t addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buf));
    if (!readableRange(addr, sizeof(title))) return 0;
    memcpy(&title, buf, sizeof(title));
    return title;
}

void logMetaXmlFailure(const char *fn, int32_t result, const void *buf, uint32_t callerLr) {
    if (!active() || result >= 0) return;
    const uint64_t metaTitle = metaBufferTitle(buf);
    if (!isEshopTitle(metaTitle) && !eshopLaunchWindowActive()) return;
    ensureMenuDelta(callerLr);
    const MenuLaunchInfo launch = readMenuLaunchInfo();
    const bool window = eshopLaunchWindowActive();
    if (!menuLogAllow()) return;
    account_compat_log("%s: result %d (0x%08X), meta title=%016llX, worker=%016llX state=%u error=%d delta=0x%08X, window=%u, caller=0x%08X (unchanged)",
                       fn, result, static_cast<unsigned>(result), static_cast<unsigned long long>(metaTitle),
                       static_cast<unsigned long long>(launch.workerTitle), static_cast<unsigned>(launch.controllerState),
                       launch.controllerError, launch.delta, window ? 1u : 0u, callerLr);
}

// Launch metadata for the Menu launch worker (FUN_020d8110 calls this after the
// ACP launch checks). It was not hooked before v1.8.3.
DECL_FUNCTION(int32_t, ACPGetLaunchMetaData, void *metaData) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    ensureMenuDelta(callerLr);
    const int32_t result = real_ACPGetLaunchMetaData(metaData);
    if (!active()) return result;
    const uint64_t metaTitle      = metaBufferTitle(metaData);
    const MenuLaunchInfo launch   = readMenuLaunchInfo();
    const bool windowFallback     = eshopLaunchWindowActive() && !launch.workerFound;
    const bool target             = isEshopTitle(metaTitle) || menuWorkerIsEshop(launch);
    if (!target && !windowFallback) return result;
    // A Menu from another region or version has a different layout (no worker match):
    // inside the eShop launch window the account/network gate still applies.
    const bool gate               = result != 0 && (target || windowFallback) && isAccountOrNetworkGateResult(result);
    char detail[96];
    snprintf(detail, sizeof(detail), "meta=%08X meta title=%016llX",
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaData)),
             static_cast<unsigned long long>(metaTitle));
    traceMenuResult("ACPGetLaunchMetaData", detail, result, callerLr);
    if (gate) {
        armEshopLaunchWindow();
        menuTrace(
                "Menu ACPGetLaunchMetaData: eShop %016llX blocked by account/network gate (result %d, 0x%08X) -> "
                "returning 0 (allowed), worker=%016llX state=%u error=%d delta=0x%08X",
                static_cast<unsigned long long>(isEshopTitle(metaTitle) ? metaTitle : launch.workerTitle), result,
                static_cast<unsigned>(result), static_cast<unsigned long long>(launch.workerTitle),
                static_cast<unsigned>(launch.controllerState), launch.controllerError, launch.delta);
        return 0;
    }
    return result;
}

DECL_FUNCTION(int32_t, ACPGetLaunchMetaXml, ACPMetaXml *metaxml) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result = real_ACPGetLaunchMetaXml(metaxml);
    if (!active()) return result;
    const uint64_t metaTitle = metaBufferTitle(metaxml);
    if (isEshopTitle(metaTitle) || eshopLaunchWindowActive()) {
        char detail[96];
        snprintf(detail, sizeof(detail), "metaxml=%08X meta title=%016llX",
                 static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)),
                 static_cast<unsigned long long>(metaTitle));
        traceMenuResult("ACPGetLaunchMetaXml", detail, result, callerLr);
    }
    if (result >= 0) {
        relaxLaunchMeta(metaxml, "Menu ACPGetLaunchMetaXml");
    } else {
        logMetaXmlFailure("Menu ACPGetLaunchMetaXml", result, metaxml, callerLr);
    }
    return result;
}

// C++ wrapper for the launch meta XML (nn::acp::GetMetaXml).
DECL_FUNCTION(int32_t, GetMetaXml_Cpp, ACPMetaXml *metaxml) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result = real_GetMetaXml_Cpp(metaxml);
    if (!active()) return result;
    const uint64_t metaTitle = metaBufferTitle(metaxml);
    if (isEshopTitle(metaTitle) || eshopLaunchWindowActive()) {
        char detail[96];
        snprintf(detail, sizeof(detail), "metaxml=%08X meta title=%016llX",
                 static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)),
                 static_cast<unsigned long long>(metaTitle));
        traceMenuResult("nn::acp::GetMetaXml", detail, result, callerLr);
    }
    if (result >= 0) {
        relaxLaunchMeta(metaxml, "Menu nn::acp::GetMetaXml");
    } else {
        logMetaXmlFailure("Menu nn::acp::GetMetaXml", result, metaxml, callerLr);
    }
    return result;
}

// ACPGetTitleMetaXml(uint64 titleId, ACPMetaXml *meta): the 64-bit title ID
// occupies two 32-bit registers on the 32-bit PowerPC ABI.
DECL_FUNCTION(int32_t, ACPGetTitleMetaXml, uint32_t titleid_upper, uint32_t titleid_lower, ACPMetaXml *metaxml,
              uint32_t a4, uint32_t a5) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPGetTitleMetaXml(titleid_upper, titleid_lower, metaxml, a4, a5);
    const uint64_t titleId  = (static_cast<uint64_t>(titleid_upper) << 32) | titleid_lower;
    if (!active() || !isEshopTitle(titleId)) return result;
    char detail[128];
    snprintf(detail, sizeof(detail), "title=%016llX metaxml=%08X a4=%08X a5=%08X",
             static_cast<unsigned long long>(titleId),
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)), a4, a5);
    traceMenuResult("ACPGetTitleMetaXml", detail, result, callerLr);
    if (result < 0) return result;
    relaxLaunchMeta(metaxml, "Menu ACPGetTitleMetaXml");
    return result;
}

DECL_FUNCTION(int32_t, ACPGetTitleMetaXmlByDevice, uint32_t titleid_upper, uint32_t titleid_lower, ACPMetaXml *metaxml,
              uint32_t device, uint32_t u1) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPGetTitleMetaXmlByDevice(titleid_upper, titleid_lower, metaxml, device, u1);
    const uint64_t titleId  = (static_cast<uint64_t>(titleid_upper) << 32) | titleid_lower;
    if (!active() || !isEshopTitle(titleId)) return result;
    char detail[128];
    snprintf(detail, sizeof(detail), "title=%016llX metaxml=%08X device=%u u1=%08X",
             static_cast<unsigned long long>(titleId),
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)), device, u1);
    traceMenuResult("ACPGetTitleMetaXmlByDevice", detail, result, callerLr);
    if (result < 0) return result;
    relaxLaunchMeta(metaxml, "Menu ACPGetTitleMetaXmlByDevice");
    return result;
}

DECL_FUNCTION(int32_t, ACPGetTitleMetaXmlByTitleListType, MCPTitleListType *title, ACPMetaXml *metaxml, uint32_t a3,
              uint32_t a4) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPGetTitleMetaXmlByTitleListType(title, metaxml, a3, a4);
    if (!active() || title == nullptr) return result;
    const uint64_t titleId = title->titleId;
    if (!isEshopTitle(titleId)) return result;
    char titlePart[64];
    char detail[160];
    formatTitlePtr(titlePart, sizeof(titlePart), title);
    snprintf(detail, sizeof(detail), "%s metaxml=%08X a3=%08X a4=%08X", titlePart,
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)), a3, a4);
    traceMenuResult("ACPGetTitleMetaXmlByTitleListType", detail, result, callerLr);
    if (result < 0) return result;
    relaxLaunchMeta(metaxml, "Menu ACPGetTitleMetaXmlByTitleListType");
    return result;
}

DECL_FUNCTION(int32_t, ACPGetTitleMetaXmlByPath, const char *path, ACPMetaXml *metaxml, uint32_t a3, uint32_t a4) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPGetTitleMetaXmlByPath(path, metaxml, a3, a4);
    if (!active()) return result;
    const bool eshopPath = isEshopPath(path);
    const uint64_t metaTitle = metaBufferTitle(metaxml);
    if (!eshopPath && !isEshopTitle(metaTitle)) return result;
    char pstr[80]           = "";
    const uint32_t pptr     = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(path));
    if (!readAsciiString(pptr, pstr, sizeof(pstr))) snprintf(pstr, sizeof(pstr), "(ptr %08X)", pptr);
    char detail[180];
    snprintf(detail, sizeof(detail), "path=\"%s\" metaxml=%08X a3=%08X a4=%08X", pstr,
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)), a3, a4);
    traceMenuResult("ACPGetTitleMetaXmlByPath", detail, result, callerLr);
    if (result < 0) return result;
    relaxLaunchMeta(metaxml, "Menu ACPGetTitleMetaXmlByPath");
    return result;
}

// Save meta XML is a meta XML call too; it is logged and passes through unchanged.
DECL_FUNCTION(int32_t, ACPGetTitleSaveMetaXml_Hook, uint32_t titleid_upper, uint32_t titleid_lower,
              ACPMetaXml *metaxml, uint32_t deviceType) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result =
            real_ACPGetTitleSaveMetaXml_Hook(titleid_upper, titleid_lower, metaxml, deviceType);
    const uint64_t titleId = (static_cast<uint64_t>(titleid_upper) << 32) | titleid_lower;
    if (!active() || !isEshopTitle(titleId)) return result;
    char detail[144];
    snprintf(detail, sizeof(detail), "title=%016llX metaxml=%08X meta title=%016llX device=%u",
             static_cast<unsigned long long>(titleId),
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(metaxml)),
             static_cast<unsigned long long>(metaBufferTitle(metaxml)), deviceType);
    traceMenuResult("ACPGetTitleSaveMetaXml", detail, result, callerLr);
    return result;
}

// ===========================================================================
// Wii U Menu process: launch checks
// ===========================================================================
// Calls for other titles pass through silently. eShop calls and raw checks during
// the eShop launch window are traced; only eShop results change.

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchByTitleListTypeEx, MCPTitleListType *title, uint32_t u2) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleLaunchByTitleListTypeEx(title, u2);
    if (!active() || title == nullptr) return result;
    const uint64_t titleId = title->titleId;
    if (!isEshopTitle(titleId)) return result;
    traceTitleCheck("ACPCheckTitleLaunchByTitleListTypeEx", title, u2, 0, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleLaunchByTitleListTypeEx", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchByTitleListType, MCPTitleListType *title, uint32_t a2, uint32_t a3, uint32_t a4,
              uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleLaunchByTitleListType(title, a2, a3, a4, a5, a6, a7, a8);
    if (!active() || title == nullptr) return result;
    const uint64_t titleId = title->titleId;
    if (!isEshopTitle(titleId)) return result;
    traceTitleCheck("ACPCheckTitleLaunchByTitleListType", title, a2, a3, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleLaunchByTitleListType", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleLaunch, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6,
              uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleLaunch(a1, a2, a3, a4, a5, a6, a7, a8);
    uint64_t titleId        = 0;
    const bool eshop        = detectEshopTitleInArgs(a1, a2, &titleId);
    if (!active()) return result;
    if (!eshop) {
        if (eshopLaunchWindowActive()) traceRawCheck("ACPCheckTitleLaunch", a1, a2, a3, a4, result, callerLr);
        return result;
    }
    traceRawCheck("ACPCheckTitleLaunch", a1, a2, a3, a4, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleLaunch", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchEx, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6,
              uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleLaunchEx(a1, a2, a3, a4, a5, a6, a7, a8);
    uint64_t titleId        = 0;
    const bool eshop        = detectEshopTitleInArgs(a1, a2, &titleId);
    if (!active()) return result;
    if (!eshop) {
        if (eshopLaunchWindowActive()) traceRawCheck("ACPCheckTitleLaunchEx", a1, a2, a3, a4, result, callerLr);
        return result;
    }
    traceRawCheck("ACPCheckTitleLaunchEx", a1, a2, a3, a4, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleLaunchEx", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleNotReferAccountLaunch, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
              uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleNotReferAccountLaunch(a1, a2, a3, a4, a5, a6, a7, a8);
    uint64_t titleId        = 0;
    const bool eshop        = detectEshopTitleInArgs(a1, a2, &titleId);
    if (!active()) return result;
    if (!eshop) {
        if (eshopLaunchWindowActive()) traceRawCheck("ACPCheckTitleNotReferAccountLaunch", a1, a2, a3, a4, result, callerLr);
        return result;
    }
    traceRawCheck("ACPCheckTitleNotReferAccountLaunch", a1, a2, a3, a4, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleNotReferAccountLaunch", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleNotReferAccountLaunchByTitleListType, MCPTitleListType *title, uint32_t a2,
              uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleNotReferAccountLaunchByTitleListType(title, a2, a3, a4, a5, a6, a7, a8);
    if (!active() || title == nullptr) return result;
    const uint64_t titleId = title->titleId;
    if (!isEshopTitle(titleId)) return result;
    traceTitleCheck("ACPCheckTitleNotReferAccountLaunchByTitleListType", title, a2, 0, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleNotReferAccountLaunchByTitleListType", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleNotReferAccountLaunchAndDRC, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
              uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleNotReferAccountLaunchAndDRC(a1, a2, a3, a4, a5, a6, a7, a8);
    uint64_t titleId        = 0;
    const bool eshop        = detectEshopTitleInArgs(a1, a2, &titleId);
    if (!active()) return result;
    if (!eshop) {
        if (eshopLaunchWindowActive()) traceRawCheck("ACPCheckTitleNotReferAccountLaunchAndDRC", a1, a2, a3, a4, result, callerLr);
        return result;
    }
    traceRawCheck("ACPCheckTitleNotReferAccountLaunchAndDRC", a1, a2, a3, a4, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleNotReferAccountLaunchAndDRC", titleId, result);
}

DECL_FUNCTION(int32_t, ACPCheckTitleNotReferAccountLaunchAndDRCByTitleListType, MCPTitleListType *title, uint32_t a2,
              uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result = real_ACPCheckTitleNotReferAccountLaunchAndDRCByTitleListType(title, a2, a3, a4, a5, a6, a7, a8);
    if (!active() || title == nullptr) return result;
    const uint64_t titleId = title->titleId;
    if (!isEshopTitle(titleId)) return result;
    traceTitleCheck("ACPCheckTitleNotReferAccountLaunchAndDRCByTitleListType", title, a2, 0, result, callerLr);
    return handleLaunchCheck("Menu ACPCheckTitleNotReferAccountLaunchAndDRCByTitleListType", titleId, result);
}

DECL_FUNCTION(int32_t, CheckTitleLaunchByTitleListType_Cpp, MCPTitleListType *title, void *authInfo) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_CheckTitleLaunchByTitleListType_Cpp(title, authInfo);
    if (!active() || title == nullptr) return result;
    const uint64_t titleId = title->titleId;
    if (!isEshopTitle(titleId)) return result;
    traceTitleCheck("nn::acp::CheckTitleLaunchByTitleListType", title,
                    static_cast<uint32_t>(reinterpret_cast<uintptr_t>(authInfo)), 0, result, callerLr);
    return handleLaunchCheck("Menu nn::acp::CheckTitleLaunchByTitleListType", titleId, result);
}

DECL_FUNCTION(int32_t, CheckTitleLaunch_Cpp, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_CheckTitleLaunch_Cpp(a1, a2, a3, a4);
    uint64_t titleId        = 0;
    const bool eshop        = detectEshopTitleInArgs(a1, a2, &titleId);
    if (!active()) return result;
    if (!eshop) {
        if (eshopLaunchWindowActive()) traceRawCheck("nn::acp::CheckTitleLaunch", a1, a2, a3, a4, result, callerLr);
        return result;
    }
    traceRawCheck("nn::acp::CheckTitleLaunch", a1, a2, a3, a4, result, callerLr);
    return handleLaunchCheck("Menu nn::acp::CheckTitleLaunch", titleId, result);
}

// ===========================================================================
// Wii U Menu process: nn::act account status during an eShop launch
// ===========================================================================
// The Menu's AppStartDialog shows appStart_account_001 ("To use this software,
// you need to register a Nintendo Network ID") when it decides the selected
// local user has no network account. These hooks are Menu-only and answer
// "present" only inside the eShop launch flow: the launch window armed by the
// ACP/launch hooks above, or the AppStart account-check task when its pending
// launch target is the eShop. Real results are logged; outside the eShop flow
// (or with account_compat=0) they pass through unchanged. Tokens, passwords and
// account databases are never touched.

uint32_t handleMenuAccountQuery(const char *fn, int slot, uint32_t realValue, bool mayOverride, uint32_t callerLr = 0) {
    if (!active()) return realValue;
    const bool window = eshopLaunchWindowActive();
    MenuLaunchInfo launch;
    bool pendingEshop = false;
    if (window || (mayOverride && realValue == 0)) {
        if (__atomic_load_n(&s_menuDelta, __ATOMIC_RELAXED) == 0) ensureMenuDelta(callerLr);
        launch       = readMenuLaunchInfo();
        pendingEshop = menuWorkerIsEshop(launch);
    }
    // A stale eShop window must not change the answer for another launch target.
    const bool otherTarget   = launch.workerFound && !isEshopTitle(launch.workerTitle);
    const bool windowForEshop = window && !otherTarget;
    bool override = false;
    const char *kind = mayOverride ? "pass" : "log only";
    if (mayOverride && realValue == 0) {
        if (windowForEshop) {
            override = true;
            kind     = "override: window";
        } else if (pendingEshop) {
            override = true;
            kind     = "override: pending eShop launch";
            armEshopLaunchWindow();
        }
    }
    // Log only for the eShop launch flow; normal Menu and game account checks stay silent.
    if ((windowForEshop || pendingEshop) && menuLogAllow()) {
        const uint32_t returned = override ? 1u : realValue;
        const unsigned long long workerTitle = static_cast<unsigned long long>(launch.workerTitle);
        if (slot >= 0) {
            account_compat_log(
                    "Menu %s(slot %d): real=%u, eShop launch window=%u -> %u (%s), caller=0x%08X, launch state=%u error=%d, worker=%016llX, delta=0x%08X",
                    fn, slot, static_cast<unsigned>(realValue), windowForEshop ? 1u : 0u, static_cast<unsigned>(returned), kind,
                    callerLr, static_cast<unsigned>(launch.controllerState), launch.controllerError, workerTitle, launch.delta);
        } else {
            account_compat_log(
                    "Menu %s: real=%u, eShop launch window=%u -> %u (%s), caller=0x%08X, launch state=%u error=%d, worker=%016llX, delta=0x%08X",
                    fn, static_cast<unsigned>(realValue), windowForEshop ? 1u : 0u, static_cast<unsigned>(returned), kind, callerLr,
                    static_cast<unsigned>(launch.controllerState), launch.controllerError, workerTitle, launch.delta);
        }
    }
    return override ? 1u : realValue;
}

DECL_FUNCTION(uint32_t, IsNetworkAccount__Q2_2nn3actFv) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const uint32_t real     = real_IsNetworkAccount__Q2_2nn3actFv();
    return handleMenuAccountQuery("nn::act::IsNetworkAccount", -1, real, true, callerLr);
}

DECL_FUNCTION(uint32_t, IsNetworkAccountEx__Q2_2nn3actFUc, uint8_t slot) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const uint32_t real     = real_IsNetworkAccountEx__Q2_2nn3actFUc(slot);
    return handleMenuAccountQuery("nn::act::IsNetworkAccountEx", static_cast<int>(slot), real, true, callerLr);
}

DECL_FUNCTION(uint32_t, IsServerAccountActive__Q2_2nn3actFv) {
    const uint32_t real = real_IsServerAccountActive__Q2_2nn3actFv();
    return handleMenuAccountQuery("nn::act::IsServerAccountActive", -1, real, false);
}

DECL_FUNCTION(uint32_t, IsServerAccountActiveEx__Q2_2nn3actFUc, uint8_t slot) {
    const uint32_t real = real_IsServerAccountActiveEx__Q2_2nn3actFUc(slot);
    return handleMenuAccountQuery("nn::act::IsServerAccountActiveEx", static_cast<int>(slot), real, false);
}

DECL_FUNCTION(uint32_t, HasNfsAccount__Q2_2nn3actFv) {
    const uint32_t real = real_HasNfsAccount__Q2_2nn3actFv();
    return handleMenuAccountQuery("nn::act::HasNfsAccount", -1, real, false);
}

DECL_FUNCTION(int32_t, GetAccountId__Q2_2nn3actFPc, char *out) {
    const int32_t result = real_GetAccountId__Q2_2nn3actFPc(out);
    if (active() && eshopLaunchWindowActive() && menuLogAllow()) {
        account_compat_log("Menu nn::act::GetAccountId: result %d (0x%08X), eShop launch window=1 (logging only)", result,
                           static_cast<uint32_t>(result));
    }
    return result;
}

DECL_FUNCTION(int32_t, GetAccountIdEx__Q2_2nn3actFPcUc, char *out, uint8_t slot) {
    const int32_t result = real_GetAccountIdEx__Q2_2nn3actFPcUc(out, slot);
    if (active() && eshopLaunchWindowActive() && menuLogAllow()) {
        account_compat_log("Menu nn::act::GetAccountIdEx(slot %u): result %d (0x%08X), eShop launch window=1 (logging only)",
                           static_cast<unsigned>(slot), result, static_cast<uint32_t>(result));
    }
    return result;
}

// ===========================================================================
// Wii U Menu process: applet launch and switch path
// ===========================================================================
// Only eShop launches arm the account window. Other launches pass through with
// no logging and no state reads; no result is changed here.

DECL_FUNCTION(uint32_t, MCP_RightCheckLaunchable, uint32_t *u1, uint32_t *u2, uint32_t u3, uint32_t u4,
              uint32_t u5) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const uint32_t result   = real_MCP_RightCheckLaunchable(u1, u2, u3, u4, u5);
    if (!active()) return result;
    const bool eshop        = u3 == static_cast<uint32_t>(kEshopPrefix >> 32) && isEshopLow(u4);
    if (eshop) armEshopLaunchWindow();
    if (!eshop) return result;
    char detail[160];
    snprintf(detail, sizeof(detail), "u1=%08X u2=%08X u3=%08X u4=%08X u5=%08X%s",
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(u1)),
             static_cast<uint32_t>(reinterpret_cast<uintptr_t>(u2)), u3, u4, u5,
             eshop ? " (eShop, window armed)" : "");
    traceMenuResult("MCP_RightCheckLaunchable", detail, static_cast<int32_t>(result), callerLr);
    return result;
}

DECL_FUNCTION(void, _SYSLaunchTitleByPathFromLauncher, const char *path, uint32_t unused) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const bool eshop        = active() && isEshopPath(path);
    if (eshop) armEshopLaunchWindow();
    if (active() && eshop) {
        char pstr[80]          = "";
        const uint32_t pathPtr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(path));
        if (!readAsciiString(pathPtr, pstr, sizeof(pstr))) snprintf(pstr, sizeof(pstr), "(ptr %08X)", pathPtr);
        char detail[200];
        snprintf(detail, sizeof(detail), "path=\"%s\" arg=0x%08X%s", pstr, unused,
                 eshop ? " (eShop, window armed)" : "");
        traceMenuEvent("_SYSLaunchTitleByPathFromLauncher", detail, callerLr);
    }
    real__SYSLaunchTitleByPathFromLauncher(path, unused);
}

DECL_FUNCTION(int32_t, SYSSwitchToEShop, uint32_t argsPtr) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    if (active()) armEshopLaunchWindow();
    uint32_t argString = 0, argSize = 0, queryPtr = 0, querySize = 0;
    char queryStr[64] = "";
    if (readableRange(argsPtr, 0x10)) {
        memcpy(&argString, reinterpret_cast<const void *>(static_cast<uintptr_t>(argsPtr)), 4);
        memcpy(&argSize, reinterpret_cast<const void *>(static_cast<uintptr_t>(argsPtr + 4)), 4);
        memcpy(&queryPtr, reinterpret_cast<const void *>(static_cast<uintptr_t>(argsPtr + 8)), 4);
        memcpy(&querySize, reinterpret_cast<const void *>(static_cast<uintptr_t>(argsPtr + 12)), 4);
        readAsciiString(queryPtr, queryStr, sizeof(queryStr));
    }
    char detail[220];
    snprintf(detail, sizeof(detail),
             "args=%08X argString=%08X size=%u query=%08X querySize=%u queryStr=\"%s\" (calling)", argsPtr,
             argString, argSize, queryPtr, querySize, queryStr);
    traceMenuEvent("SYSSwitchToEShop", detail, callerLr);
    const int32_t result = real_SYSSwitchToEShop(argsPtr);
    snprintf(detail, sizeof(detail), "args=%08X", argsPtr);
    traceMenuResult("SYSSwitchToEShop", detail, result, callerLr);
    return result;
}

DECL_FUNCTION(void, _SYSLaunchTitleWithStdArgsInNoSplash, uint32_t titleid_upper, uint32_t titleid_lower,
              uint32_t stdArgs) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const uint64_t titleId  = (static_cast<uint64_t>(titleid_upper) << 32) | titleid_lower;
    const bool eshop        = isEshopTitle(titleId);
    if (active() && eshop) {
        armEshopLaunchWindow();
        char str[80]             = "";
        uint32_t argString = 0, argSize = 0;
        if (readableRange(stdArgs, 8)) {
            memcpy(&argString, reinterpret_cast<const void *>(static_cast<uintptr_t>(stdArgs)), 4);
            memcpy(&argSize, reinterpret_cast<const void *>(static_cast<uintptr_t>(stdArgs + 4)), 4);
            readAsciiString(argString, str, sizeof(str));
        }
        char detail[220];
        snprintf(detail, sizeof(detail), "title=%016llX stdArgs=%08X argString=%08X size=%u str=\"%s\"",
                 static_cast<unsigned long long>(titleId), stdArgs, argString, argSize, str);
        traceMenuEvent("_SYSLaunchTitleWithStdArgsInNoSplash", detail, callerLr);
    }
    real__SYSLaunchTitleWithStdArgsInNoSplash(titleid_upper, titleid_lower, stdArgs);
}

DECL_FUNCTION(int32_t, SYSSwitchTo, uint32_t pfid) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const bool eshop        = pfid == 10u; // SYSAPP_PFID_ESHOP
    if (active() && eshop) armEshopLaunchWindow();
    if (active() && eshop) {
        char detail[64];
        snprintf(detail, sizeof(detail), "pfid=%u%s", pfid, eshop ? " (eShop, window armed)" : "");
        traceMenuEvent("SYSSwitchTo", detail, callerLr);
        const int32_t result = real_SYSSwitchTo(pfid);
        traceMenuResult("SYSSwitchTo", detail, result, callerLr);
        return result;
    }
    return real_SYSSwitchTo(pfid);
}

// ===========================================================================
// HOME Menu process: eShop launch checks, launch metadata and switch trace
// ===========================================================================
// These hooks run only in HOME Menu (UPID 5). They change only an eShop raw
// -1006 check result to 0 and relax the eShop meta XML copy in caller memory.
// Events go to the pure-memory ring (the Menu logger flushes it later) and the
// hooks try a direct write to wiiu/wiiu-eshop/wiiu-eshop-home.log (off when
// logging=0 in wiiu-eshop.ini).

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchByTitleListTypeEx_Home, MCPTitleListType *title, uint32_t u2) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeCheckListExFn fn = reinterpret_cast<HomeCheckListExFn>(static_cast<uintptr_t>(s_homeRealAcpCheckListEx));
    const int32_t result    = fn ? fn(title, u2) : real_ACPCheckTitleLaunchByTitleListTypeEx_Home(title, u2);
    return handleHomeTitleListCheck(kHomeEventCheckTitleListEx, title, u2, 0, 0, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchByTitleListType_Home, MCPTitleListType *title, uint32_t a2, uint32_t a3,
              uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleLaunchByTitleListType_Home(title, a2, a3, a4, a5, a6, a7, a8);
    return handleHomeTitleListCheck(kHomeEventCheckTitleList, title, a2, a3, a4, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPCheckTitleLaunch_Home, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
              uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const int32_t result    = real_ACPCheckTitleLaunch_Home(a1, a2, a3, a4, a5, a6, a7, a8);
    return handleHomeRawCheck(kHomeEventCheckRaw, a1, a2, a3, a4, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPCheckTitleLaunchEx_Home, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5,
              uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeRawCheckFn fn = reinterpret_cast<HomeRawCheckFn>(static_cast<uintptr_t>(s_homeRealAcpCheckRawEx));
    const int32_t result    = fn ? fn(a1, a2, a3, a4, a5, a6, a7, a8) : real_ACPCheckTitleLaunchEx_Home(a1, a2, a3, a4, a5, a6, a7, a8);
    return handleHomeRawCheck(kHomeEventCheckRawEx, a1, a2, a3, a4, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPCheckTitleNotReferAccountLaunch_Home, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
              uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeRawCheckFn fn = reinterpret_cast<HomeRawCheckFn>(static_cast<uintptr_t>(s_homeRealAcpCheckNotRefer));
    const int32_t result    = fn ? fn(a1, a2, a3, a4, a5, a6, a7, a8) : real_ACPCheckTitleNotReferAccountLaunch_Home(a1, a2, a3, a4, a5, a6, a7, a8);
    return handleHomeRawCheck(kHomeEventCheckNotRefer, a1, a2, a3, a4, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPCheckTitleNotReferAccountLaunchAndDRC_Home, uint32_t a1, uint32_t a2, uint32_t a3,
              uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeRawCheckFn fn = reinterpret_cast<HomeRawCheckFn>(static_cast<uintptr_t>(s_homeRealAcpCheckNotReferDrc));
    const int32_t result    = fn ? fn(a1, a2, a3, a4, a5, a6, a7, a8) : real_ACPCheckTitleNotReferAccountLaunchAndDRC_Home(a1, a2, a3, a4, a5, a6, a7, a8);
    return handleHomeRawCheck(kHomeEventCheckNotReferDrc, a1, a2, a3, a4, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPGetLaunchMetaData_Home, void *metaData) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeMetaDataFn fn = reinterpret_cast<HomeMetaDataFn>(static_cast<uintptr_t>(s_homeRealAcpLaunchMetaData));
    const int32_t result    = fn ? fn(metaData) : real_ACPGetLaunchMetaData_Home(metaData);
    return handleHomeLaunchMetaEvent(kHomeEventLaunchMetaData, metaData, false, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPGetLaunchMetaXml_Home, ACPMetaXml *metaxml) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeMetaXmlFn fn = reinterpret_cast<HomeMetaXmlFn>(static_cast<uintptr_t>(s_homeRealAcpLaunchMetaXml));
    const int32_t result    = fn ? fn(metaxml) : real_ACPGetLaunchMetaXml_Home(metaxml);
    return handleHomeLaunchMetaEvent(kHomeEventLaunchMetaXml, metaxml, true, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPGetTitleMetaXml_Home, uint32_t titleid_upper, uint32_t titleid_lower, ACPMetaXml *metaxml,
              uint32_t a4, uint32_t a5) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeTitleMetaXmlFn fn = reinterpret_cast<HomeTitleMetaXmlFn>(static_cast<uintptr_t>(s_homeRealAcpTitleMetaXml));
    const int32_t result    = fn ? fn(titleid_upper, titleid_lower, metaxml, a4, a5) : real_ACPGetTitleMetaXml_Home(titleid_upper, titleid_lower, metaxml, a4, a5);
    return handleHomeTitleMetaEvent(kHomeEventTitleMetaXml, titleid_upper, titleid_lower, metaxml, a4, result, callerLr);
}

DECL_FUNCTION(int32_t, ACPGetTitleMetaXmlByDevice_Home, uint32_t titleid_upper, uint32_t titleid_lower,
              ACPMetaXml *metaxml, uint32_t device, uint32_t u1) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeTitleMetaXmlFn fn = reinterpret_cast<HomeTitleMetaXmlFn>(static_cast<uintptr_t>(s_homeRealAcpTitleMetaXmlDev));
    const int32_t result = fn ? fn(titleid_upper, titleid_lower, metaxml, device, u1) : real_ACPGetTitleMetaXmlByDevice_Home(titleid_upper, titleid_lower, metaxml, device, u1);
    return handleHomeTitleMetaEvent(kHomeEventTitleMetaXmlDev, titleid_upper, titleid_lower, metaxml, device, result,
                                    callerLr);
}

DECL_FUNCTION(int32_t, ACPGetTitleSaveMetaXml_Home, uint32_t titleid_upper, uint32_t titleid_lower, ACPMetaXml *metaxml,
              uint32_t deviceType) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const HomeTitleMetaXmlFn fn = reinterpret_cast<HomeTitleMetaXmlFn>(static_cast<uintptr_t>(s_homeRealAcpTitleSaveMetaXml));
    const int32_t result    = fn ? fn(titleid_upper, titleid_lower, metaxml, deviceType, 0) : real_ACPGetTitleSaveMetaXml_Home(titleid_upper, titleid_lower, metaxml, deviceType);
    return handleHomeTitleMetaEvent(kHomeEventTitleSaveMetaXml, titleid_upper, titleid_lower, metaxml, deviceType, result,
                                    callerLr);
}

DECL_FUNCTION(int32_t, _SYSSwitchToEShopFromHBM_Home, const void *args) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const uint32_t p        = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(args));
    const int32_t result    = real__SYSSwitchToEShopFromHBM_Home(args);
    if (active()) {
        homeTraceAndLog(kHomeEventSwitchEshopHbm, 0, result, result, p, 0, 0, 0, 0, callerLr);
    }
    homeClearEshopPending();
    return result;
}

DECL_FUNCTION(uint32_t, IsNetworkAccountEx_Home, uint8_t slot) {
    const uint32_t callerLr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    const uint32_t result   = real_IsNetworkAccountEx_Home(slot);
    if (active()) {
        homeTraceAndLog(kHomeEventActNetworkEx, 0, static_cast<int32_t>(result), static_cast<int32_t>(result),
                        static_cast<uint32_t>(slot), 0, 0, 0, 0, callerLr);
    }
    return result;
}

namespace {

uint32_t s_homeStubAcpCheckListEx[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpCheckRawEx[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpCheckNotRefer[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpCheckNotReferDrc[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpLaunchMetaData[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpLaunchMetaXml[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpTitleMetaXmlDev[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpTitleMetaXml[12] __attribute__((aligned(0x40)));
uint32_t s_homeStubAcpTitleSaveMetaXml[12] __attribute__((aligned(0x40)));

struct HomeAcpPatchTarget {
    const char *name;
    uint32_t *realSlot;
    uint32_t *stub;
    const void *wrapper;
};

bool homeWriteCode(uint32_t addr, const uint32_t *words, uint32_t count) {
    const uint32_t phys    = OSEffectiveToPhysical(addr);
    const uint32_t srcPhys = OSEffectiveToPhysical(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(words)));
    if (phys == 0 || srcPhys == 0) return false;
    DCFlushRange(const_cast<uint32_t *>(words), count * 4u);
    KernelCopyData(phys, srcPhys, count * 4u);
    ICInvalidateRange(reinterpret_cast<void *>(static_cast<uintptr_t>(addr)), count * 4u);
    DCFlushRange(reinterpret_cast<void *>(static_cast<uintptr_t>(addr)), count * 4u);
    return memcmp(reinterpret_cast<const void *>(static_cast<uintptr_t>(addr)), words, count * 4u) == 0;
}

bool homeIsOwnJump(const uint32_t *ins, uint32_t wrapperAddr) {
    if ((ins[0] & 0xFFFF0000u) != 0x3D600000u || (ins[1] & 0xFFFF0000u) != 0x616B0000u ||
        ins[2] != 0x7D6903A6u || ins[3] != 0x4E800420u) {
        return false;
    }
    const uint32_t target = ((ins[0] & 0xFFFFu) << 16) | (ins[1] & 0xFFFFu);
    return target == wrapperAddr;
}

bool homeBuildStub(uint32_t fnAddr, const uint32_t *orig, uint32_t *stub) {
    // The first three instructions must be plain prologue instructions.
    for (int i = 0; i < 3; i++) {
        if ((orig[i] >> 26) == 18u || (orig[i] >> 26) == 16u || (orig[i] >> 26) == 19u) return false;
    }
    uint32_t count = 0;
    for (int i = 0; i < 3; i++) stub[count++] = orig[i];
    const uint32_t resume = fnAddr + 16u;
    const uint32_t fourth = orig[3];
    const uint32_t op4    = fourth >> 26;
    if (op4 == 18u && (fourth & 1u) != 0u && (fourth & 2u) == 0u) {
        // Relative bl: call the same target from the stub, then continue at func+16.
        int32_t diff = static_cast<int32_t>(fourth & 0x03FFFFFCu);
        if ((diff & 0x02000000) != 0) diff -= 0x04000000;
        const uint32_t target = fnAddr + 12u + static_cast<uint32_t>(diff);
        stub[count++] = 0x3d800000u | ((target >> 16) & 0xFFFFu); // lis r12, hi
        stub[count++] = 0x618c0000u | (target & 0xFFFFu);         // ori r12, r12, lo
        stub[count++] = 0x7d8903a6u;                              // mtctr r12
        stub[count++] = 0x4e800421u;                              // bctrl
    } else if (op4 == 18u || op4 == 16u || op4 == 19u) {
        return false;
    } else {
        stub[count++] = fourth;
    }
    stub[count++] = 0x3d800000u | ((resume >> 16) & 0xFFFFu); // lis r12, hi
    stub[count++] = 0x618c0000u | (resume & 0xFFFFu);         // ori r12, r12, lo
    stub[count++] = 0x7d8903a6u;                              // mtctr r12
    stub[count++] = 0x4e800420u;                              // bctr
    return count <= 12u;
}

void homeEnsureHomeNnAcpPatched() {
    if (!active()) return;
    if (__atomic_load_n(&s_homeAcpPatchDone, __ATOMIC_ACQUIRE) != 0u) return;
    if (__atomic_exchange_n(&s_homeAcpPatchBusy, 1u, __ATOMIC_ACQUIRE) != 0u) return;
    if (s_homeAcpPatchDone != 0u || s_homeAcpPatchAttempts >= 3u) {
        __atomic_store_n(&s_homeAcpPatchBusy, 0u, __ATOMIC_RELEASE);
        return;
    }
    s_homeAcpPatchAttempts++;
    OSDynLoad_Module mod = nullptr;
    const OSDynLoad_Error acq = OSDynLoad_Acquire("nn_acp.rpl", &mod);
    if (acq != OS_DYNLOAD_OK || mod == nullptr) {
        homeTraceAndLog(kHomeEventPatchHomeAcp, 0, static_cast<int32_t>(acq), 0, 0, 0, 0xFFFFFFFFu, 0, 0, 0);
        __atomic_store_n(&s_homeAcpPatchBusy, 0u, __ATOMIC_RELEASE);
        return;
    }
    const HomeAcpPatchTarget targets[] = {
            {"ACPCheckTitleLaunchByTitleListTypeEx", &s_homeRealAcpCheckListEx, s_homeStubAcpCheckListEx,
             reinterpret_cast<const void *>(&my_ACPCheckTitleLaunchByTitleListTypeEx_Home)},
            {"ACPCheckTitleLaunchEx", &s_homeRealAcpCheckRawEx, s_homeStubAcpCheckRawEx,
             reinterpret_cast<const void *>(&my_ACPCheckTitleLaunchEx_Home)},
            {"ACPCheckTitleNotReferAccountLaunch", &s_homeRealAcpCheckNotRefer, s_homeStubAcpCheckNotRefer,
             reinterpret_cast<const void *>(&my_ACPCheckTitleNotReferAccountLaunch_Home)},
            {"ACPCheckTitleNotReferAccountLaunchAndDRC", &s_homeRealAcpCheckNotReferDrc,
             s_homeStubAcpCheckNotReferDrc,
             reinterpret_cast<const void *>(&my_ACPCheckTitleNotReferAccountLaunchAndDRC_Home)},
            {"ACPGetLaunchMetaData", &s_homeRealAcpLaunchMetaData, s_homeStubAcpLaunchMetaData,
             reinterpret_cast<const void *>(&my_ACPGetLaunchMetaData_Home)},
            {"ACPGetLaunchMetaXml", &s_homeRealAcpLaunchMetaXml, s_homeStubAcpLaunchMetaXml,
             reinterpret_cast<const void *>(&my_ACPGetLaunchMetaXml_Home)},
            {"ACPGetTitleMetaXmlByDevice", &s_homeRealAcpTitleMetaXmlDev, s_homeStubAcpTitleMetaXmlDev,
             reinterpret_cast<const void *>(&my_ACPGetTitleMetaXmlByDevice_Home)},
            {"ACPGetTitleMetaXml", &s_homeRealAcpTitleMetaXml, s_homeStubAcpTitleMetaXml,
             reinterpret_cast<const void *>(&my_ACPGetTitleMetaXml_Home)},
            {"ACPGetTitleSaveMetaXml", &s_homeRealAcpTitleSaveMetaXml, s_homeStubAcpTitleSaveMetaXml,
             reinterpret_cast<const void *>(&my_ACPGetTitleSaveMetaXml_Home)},
    };
    uint32_t patchedMask = 0;
    uint32_t preMask     = 0;
    uint32_t failMask    = 0;
    uint32_t restoreFailMask = 0;
    uint32_t firstAddr   = 0;
    for (uint32_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        const HomeAcpPatchTarget &t = targets[i];
        const uint32_t bit = 1u << i;
        void *exportAddr = nullptr;
        const OSDynLoad_Error err = OSDynLoad_FindExport(mod, OS_DYNLOAD_EXPORT_FUNC, t.name, &exportAddr);
        if (err != OS_DYNLOAD_OK || exportAddr == nullptr) {
            failMask |= bit;
            continue;
        }
        uint32_t fnAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(exportAddr));
        for (int k = 0; k < 4; k++) {
            const uint32_t ins = *reinterpret_cast<volatile uint32_t *>(static_cast<uintptr_t>(fnAddr));
            if ((ins & 0xFC000003u) == 0x48000000u) {
                int32_t diff = static_cast<int32_t>(ins & 0x03FFFFFCu);
                if ((diff & 0x02000000) != 0) diff -= 0x04000000;
                fnAddr = static_cast<uint32_t>(static_cast<int32_t>(fnAddr) + diff);
            } else {
                break;
            }
        }
        if (firstAddr == 0) firstAddr = fnAddr;
        uint32_t orig[4];
        for (int k = 0; k < 4; k++) {
            orig[k] = *reinterpret_cast<volatile uint32_t *>(static_cast<uintptr_t>(fnAddr + static_cast<uint32_t>(k) * 4u));
        }
        const uint32_t wrapperAddr =
                static_cast<uint32_t>(reinterpret_cast<uintptr_t>(t.wrapper));
        if (homeIsOwnJump(orig, wrapperAddr)) {
            *t.realSlot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(t.stub));
            patchedMask |= bit;
            continue;
        }
        if ((orig[0] >> 26) == 18u) {
            preMask |= bit;
            continue;
        }
        uint32_t built[12];
        memset(built, 0, sizeof(built));
        if (!homeBuildStub(fnAddr, orig, built)) {
            failMask |= bit;
            continue;
        }
        uint32_t *stub = t.stub;
        memcpy(stub, built, sizeof(built));
        DCFlushRange(stub, 12u * sizeof(uint32_t));
        ICInvalidateRange(stub, 12u * sizeof(uint32_t));
        const uint32_t patch[4] = {
                0x3d600000u | ((wrapperAddr >> 16) & 0xFFFFu), // lis r11, hi
                0x616b0000u | (wrapperAddr & 0xFFFFu),         // ori r11, r11, lo
                0x7d6903a6u,                                   // mtctr r11
                0x4e800420u,                                   // bctr
        };
        *t.realSlot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(stub));
        if (homeWriteCode(fnAddr, patch, 4u)) {
            patchedMask |= bit;
        } else {
            failMask |= bit;
            // Keep the real-slot set to the stub: if the entry patch was not
            // written, the stub is still a valid copy of the original code.
            // Try to restore the original instructions to leave the entry clean.
            if (!homeWriteCode(fnAddr, orig, 4u)) restoreFailMask |= bit;
        }
    }
    OSDynLoad_Release(mod);
    // One pass per loaded module. Retries happen only when OSDynLoad_Acquire
    // fails above, so a partial write failure cannot corrupt a live stub.
    __atomic_store_n(&s_homeAcpPatchDone, 1u, __ATOMIC_RELEASE);
    homeTraceAndLog(kHomeEventPatchHomeAcp, 0, 0, 0, patchedMask, preMask, failMask, firstAddr, restoreFailMask, 0);
    __atomic_store_n(&s_homeAcpPatchBusy, 0u, __ATOMIC_RELEASE);
}

} // namespace

DECL_FUNCTION(int32_t, ProcUIProcessMessages_Home, int32_t block) {
    const int32_t result = real_ProcUIProcessMessages_Home(block);
    homeProbe(kHomeEventProbeProcUi, static_cast<uint32_t>(result));
    if (__atomic_load_n(&s_homeLogRequested, __ATOMIC_ACQUIRE) != 0u) homeSdWriteNow();
    return result;
}

DECL_FUNCTION(int32_t, VPADRead_Home, int32_t chan, void *buffers, uint32_t count, void *outError) {
    const int32_t result = real_VPADRead_Home(chan, buffers, count, outError);
    homeProbe(kHomeEventProbeVpad, static_cast<uint32_t>(result));
    homeEnsureHomeNnAcpPatched();
    return result;
}

DECL_FUNCTION(void, GX2SwapScanBuffers_Home) {
    real_GX2SwapScanBuffers_Home();
    homeProbe(kHomeEventProbeGx2, 0);
    homeEnsureHomeNnAcpPatched();
    if (__atomic_load_n(&s_homeLogRequested, __ATOMIC_ACQUIRE) != 0u) homeSdWriteNow();
}

// Called only from the Wii U Menu logger (process ID 2). The HOME Menu hooks
// also write wiiu/wiiu-eshop/wiiu-eshop-home.log directly since v1.8.6; this flush
// keeps the pure-memory ring for cases where the direct SD write fails.
void account_compat_flush_home_trace() {
    if (!g_cfg.logging) return;
    const uint32_t total = __atomic_load_n(&s_homeTraceWritten, __ATOMIC_ACQUIRE);
    uint32_t start       = __atomic_load_n(&s_homeTraceFlushed, __ATOMIC_RELAXED);
    if (total <= start) return;
    if (total - start > kHomeTraceSlots) {
        const uint32_t skipped = total - start - kHomeTraceSlots;
        account_compat_log("HOME Menu trace: %u older event(s) not shown", static_cast<unsigned>(skipped));
        start = total - kHomeTraceSlots;
    }
    account_compat_log(
            "HOME Menu trace: %u event(s), flags 1=eShop-title 2=result-1006 4=changed-to-0 8=meta-title 16=meta-relaxed "
            "32=title-regs 64=title-ptr 128=pointer-unreadable 256=pending-eShop",
            static_cast<unsigned>(total - start));
    for (uint32_t seq = start; seq < total; seq++) {
        const HomeTraceEntry &e = s_homeTrace[seq % kHomeTraceSlots];
        if (__atomic_load_n(&e.seq, __ATOMIC_ACQUIRE) != seq) continue;
        account_compat_log(
                "HOME[%u] %s: title=%016llX args=%08X/%08X/%08X/%08X raw=%d (0x%08X) -> %d (0x%08X) flags=0x%03X "
                "caller=0x%08X",
                static_cast<unsigned>(seq), homeEventName(e.event), static_cast<unsigned long long>(e.title), e.arg1, e.arg2,
                e.arg3, e.arg4, e.rawResult, static_cast<unsigned>(e.rawResult), e.finalResult,
                static_cast<unsigned>(e.finalResult), static_cast<unsigned>(e.flags), e.callerLr);
    }
    __atomic_store_n(&s_homeTraceFlushed, total, __ATOMIC_RELEASE);
}

// ===========================================================================
// eShop process: a valid network time even without a saved online clock sync
// ===========================================================================
/*
 * ACPGetNetworkTime(uint32_t timestamp64[2], uint32_t *validFlag)
 *   timestamp64: 64-bit microsecond count since 2000-01-01 (two big-endian
 *                32-bit words, high word first)
 *   validFlag:   nonzero when the time is usable
 *   return:      negative on error
 *
 * wave.elf checks both outputs (FUN_020eb934): it divides the time by 1000 to get
 * milliseconds, then adds 946684800000 to get Unix epoch milliseconds. It treats
 * result < 0 or validFlag == 0 as an error.
 *
 * Keep the real value whenever it is valid. Only when the real call fails or
 * returns zero/invalid, return the console clock in the same unit and format.
 */
DECL_FUNCTION(int32_t, ACPGetNetworkTime, uint32_t *timestamp64, uint32_t *validFlag) {
    launch_marker_mark("hook ACPGetNetworkTime entered");
    if (timestamp64 == nullptr || validFlag == nullptr) {
        return real_ACPGetNetworkTime(timestamp64, validFlag);
    }

    const int32_t result = real_ACPGetNetworkTime(timestamp64, validFlag);
    eshop_launch_probe("network time");

    if (!active()) return result;

    uint32_t realFlag = 0;
    uint64_t realTime = 0;
    if (result >= 0) {
        realFlag = *validFlag;
        realTime = (static_cast<uint64_t>(timestamp64[0]) << 32) | timestamp64[1];
        if (realFlag != 0 && realTime != 0) {
            account_compat_log_eshop("eShop ACPGetNetworkTime: real value valid (time %016llX, flag %u) -> passed through",
                                     static_cast<unsigned long long>(realTime), static_cast<unsigned>(realFlag));
            return result;
        }
    }

    const uint64_t nowMicroseconds = OSTicksToMicroseconds(OSGetTime());
    timestamp64[0] = static_cast<uint32_t>(nowMicroseconds >> 32);
    timestamp64[1] = static_cast<uint32_t>(nowMicroseconds & 0xFFFFFFFFu);
    *validFlag     = 1;

    if (result < 0) {
        account_compat_log_eshop("eShop ACPGetNetworkTime: real call failed (result %d) -> using console clock %016llX us since 2000",
                                 result, static_cast<unsigned long long>(nowMicroseconds));
    } else {
        account_compat_log_eshop(
                "eShop ACPGetNetworkTime: real value invalid (time %016llX, flag %u) -> using console clock %016llX us since 2000",
                static_cast<unsigned long long>(realTime), static_cast<unsigned>(realFlag),
                static_cast<unsigned long long>(nowMicroseconds));
    }
    return 0;
}

// ===========================================================================
// Function patch registrations
// ===========================================================================
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchByTitleListTypeEx, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleLaunchByTitleListTypeEx, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchByTitleListType, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleLaunchByTitleListType, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunch, WUPS_LOADER_LIBRARY_NN_ACP, ACPCheckTitleLaunch,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchEx, WUPS_LOADER_LIBRARY_NN_ACP, ACPCheckTitleLaunchEx,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleNotReferAccountLaunch, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleNotReferAccountLaunch, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleNotReferAccountLaunchByTitleListType, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleNotReferAccountLaunchByTitleListType, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleNotReferAccountLaunchAndDRC, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleNotReferAccountLaunchAndDRC, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleNotReferAccountLaunchAndDRCByTitleListType, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleNotReferAccountLaunchAndDRCByTitleListType, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(CheckTitleLaunchByTitleListType_Cpp, WUPS_LOADER_LIBRARY_NN_ACP,
                              CheckTitleLaunchByTitleListType__Q2_2nn3acpFPC17MCP_TitleListTypePC13ACPPCAuthInfo,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(CheckTitleLaunch_Cpp, WUPS_LOADER_LIBRARY_NN_ACP,
                              CheckTitleLaunch__Q2_2nn3acpFULPC13ACPPCAuthInfo, WUPS_FP_TARGET_PROCESS_WII_U_MENU);

WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetLaunchMetaData, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetLaunchMetaData,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetLaunchMetaXml, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetLaunchMetaXml,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(GetMetaXml_Cpp, WUPS_LOADER_LIBRARY_NN_ACP, GetMetaXml__Q2_2nn3acpFP11_ACPMetaXml,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleMetaXml, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetTitleMetaXml,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleMetaXmlByDevice, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetTitleMetaXmlByDevice,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleMetaXmlByTitleListType, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPGetTitleMetaXmlByTitleListType, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleMetaXmlByPath, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPGetTitleMetaXmlByPath, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleSaveMetaXml_Hook, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPGetTitleSaveMetaXml, WUPS_FP_TARGET_PROCESS_WII_U_MENU);


WUPS_MUST_REPLACE_FOR_PROCESS(IsNetworkAccount__Q2_2nn3actFv, WUPS_LOADER_LIBRARY_NN_ACT, IsNetworkAccount__Q2_2nn3actFv,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(IsNetworkAccountEx__Q2_2nn3actFUc, WUPS_LOADER_LIBRARY_NN_ACT, IsNetworkAccountEx__Q2_2nn3actFUc,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(IsServerAccountActive__Q2_2nn3actFv, WUPS_LOADER_LIBRARY_NN_ACT,
                              IsServerAccountActive__Q2_2nn3actFv, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(IsServerAccountActiveEx__Q2_2nn3actFUc, WUPS_LOADER_LIBRARY_NN_ACT,
                              IsServerAccountActiveEx__Q2_2nn3actFUc, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(HasNfsAccount__Q2_2nn3actFv, WUPS_LOADER_LIBRARY_NN_ACT, HasNfsAccount__Q2_2nn3actFv,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(GetAccountId__Q2_2nn3actFPc, WUPS_LOADER_LIBRARY_NN_ACT, GetAccountId__Q2_2nn3actFPc,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(GetAccountIdEx__Q2_2nn3actFPcUc, WUPS_LOADER_LIBRARY_NN_ACT, GetAccountIdEx__Q2_2nn3actFPcUc,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(MCP_RightCheckLaunchable, WUPS_LOADER_LIBRARY_COREINIT, MCP_RightCheckLaunchable,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(_SYSLaunchTitleByPathFromLauncher, WUPS_LOADER_LIBRARY_SYSAPP,
                              _SYSLaunchTitleByPathFromLauncher, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(SYSSwitchToEShop, WUPS_LOADER_LIBRARY_SYSAPP, SYSSwitchToEShop,
                              WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(SYSSwitchTo, WUPS_LOADER_LIBRARY_SYSAPP, SYSSwitchTo, WUPS_FP_TARGET_PROCESS_WII_U_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(_SYSLaunchTitleWithStdArgsInNoSplash, WUPS_LOADER_LIBRARY_SYSAPP,
                              _SYSLaunchTitleWithStdArgsInNoSplash, WUPS_FP_TARGET_PROCESS_WII_U_MENU);

// HOME Menu process (UPID 5): the six launch-check exports that HOME Menu imports,
// its launch metadata, launch/title meta XML calls, and its eShop switch call.
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchByTitleListTypeEx_Home, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleLaunchByTitleListTypeEx, WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchByTitleListType_Home, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleLaunchByTitleListType, WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunch_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPCheckTitleLaunch,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleLaunchEx_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPCheckTitleLaunchEx,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleNotReferAccountLaunch_Home, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleNotReferAccountLaunch, WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPCheckTitleNotReferAccountLaunchAndDRC_Home, WUPS_LOADER_LIBRARY_NN_ACP,
                              ACPCheckTitleNotReferAccountLaunchAndDRC, WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetLaunchMetaData_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetLaunchMetaData,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetLaunchMetaXml_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetLaunchMetaXml,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleMetaXml_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetTitleMetaXml,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleMetaXmlByDevice_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetTitleMetaXmlByDevice,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetTitleSaveMetaXml_Home, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetTitleSaveMetaXml,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(_SYSSwitchToEShopFromHBM_Home, WUPS_LOADER_LIBRARY_SYSAPP, _SYSSwitchToEShopFromHBM,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(IsNetworkAccountEx_Home, WUPS_LOADER_LIBRARY_NN_ACT, IsNetworkAccountEx__Q2_2nn3actFUc,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(ProcUIProcessMessages_Home, WUPS_LOADER_LIBRARY_PROC_UI, ProcUIProcessMessages,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(VPADRead_Home, WUPS_LOADER_LIBRARY_VPAD, VPADRead, WUPS_FP_TARGET_PROCESS_HOME_MENU);
WUPS_MUST_REPLACE_FOR_PROCESS(GX2SwapScanBuffers_Home, WUPS_LOADER_LIBRARY_GX2, GX2SwapScanBuffers,
                              WUPS_FP_TARGET_PROCESS_HOME_MENU);

WUPS_MUST_REPLACE_FOR_PROCESS(ACPGetNetworkTime, WUPS_LOADER_LIBRARY_NN_ACP, ACPGetNetworkTime,
                              WUPS_FP_TARGET_PROCESS_ESHOP);
