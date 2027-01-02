/*
 * Handoff to the Wii U Download Management (nn::nim), after NUSspli PR #500
 * (src/ticket.c, src/nim.c, src/filesystem.c), GPLv3.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_system.h"

#include "config.h"
#include "nus_install.h"
#include "nus_tmd.h"
#include "sdfs.h"

#include <coreinit/dynload.h>
#include <coreinit/time.h>
#include <mbedtls/sha1.h>
#include <mocha/mocha.h>
#include <nn/result.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// The ticket store, as NUSspli initFS() mounts it: an unlocked FSA client with /dev/slc01 at
// /vol/slc. Mocha_MountFSEx() does those steps (FSAAddClient, Mocha_UnlockFSClientEx,
// FSAMount) and also adds the newlib devoptab "wiueshop_slc:/" for the same mount.
#define TICKET_VIRT      "wiueshop_slc"
#define TICKET_MOUNT     "/vol/slc"
#define TICKET_BUCKET    TICKET_VIRT ":/sys/rights/ticket/apps"
#define TICKET_BACKUP    "wiiu/wiiu-eshop/tickets"
#define TICKET_MAX_FILE  0x100000u // sanity limit for a bucket file read into memory

// ---------------------------------------------------------------------------
// Ticket records in a bucket file (NUSspli PR #500 ticketRecordSize()/hasTicket())
// ---------------------------------------------------------------------------
static uint32_t ticket_record_size(const uint8_t *buf, uint32_t avail) {
    if (!buf || avail < sizeof(NusTicket)) return 0;
    const NusTicket *t = (const NusTicket *) buf;
    uint32_t hdr  = nus_rd32(t->total_hdr_size);
    uint64_t size = (uint64_t) sizeof(NusTicket);
    if (hdr > 0x14) size += (uint64_t) hdr - 0x14;
    return (size <= avail && size <= 0x1000) ? (uint32_t) size : 0;
}

uint32_t nus_system_public_ticket_size(const uint8_t *cetk, uint32_t cetk_size, uint64_t tid) {
    uint32_t size = ticket_record_size(cetk, cetk_size);
    if (!size) return 0;
    const NusTicket *t = (const NusTicket *) cetk;
    // TICKET_SIG_RSA, TICKET_ISSUER, title ID, device_id and account_id of a public ticket.
    if (nus_rd32(t->header.sig_type) != 0x00010004) return 0;
    if (memcmp(t->issuer, "Root-CA00000003-XS0000000c", 26) != 0) return 0;
    if (nus_rd64(t->tid) != tid) return 0;
    if (nus_rd32(t->device_id) != 0) return 0;
    if (nus_rd32(t->account_id) != 0) return 0;
    return size;
}

// One bucket file is a row of tickets: header sections behind a ticket follow total_hdr_size.
static bool ticket_file_has(const uint8_t *buf, uint32_t size, uint64_t tid) {
    uint32_t off = 0;
    while (off + (uint32_t) sizeof(NusTicket) <= size) {
        const NusTicket *t = (const NusTicket *) (buf + off);
        if (nus_rd64(t->tid) == tid) return true;
        uint32_t hdr  = nus_rd32(t->total_hdr_size);
        uint64_t step = (uint64_t) sizeof(NusTicket) + (hdr > 0x14 ? (uint64_t) hdr - 0x14 : 0);
        if (step < sizeof(NusTicket) || step > 0x1000 || off + step > size) break;
        off += (uint32_t) step;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Small file helpers on the mounted ticket store (newlib devoptab of libmocha)
// ---------------------------------------------------------------------------
// stat() with the reason kept: 1 = exists, 0 = absent (errno ENOENT), -1 = other error (errno
// set). "Absent" must be ENOENT only: a bucket file that cannot be checked must never be
// treated as missing (the failure path would remove it without a backup).
static int slc_stat_ex(const char *path, uint32_t *size, bool *isDir) {
    errno = 0;
    struct stat st;
    if (stat(path, &st) == 0) {
        if (size) *size = (uint32_t) st.st_size;
        if (isDir) *isDir = S_ISDIR(st.st_mode) ? true : false;
        return 1;
    }
    return errno == ENOENT ? 0 : -1;
}

static bool slc_stat(const char *path, uint32_t *size, bool *isDir) {
    return slc_stat_ex(path, size, isDir) == 1;
}

// Whole file into a malloc'd buffer. A zero-byte file succeeds with *outSize = 0.
static bool slc_read(const char *path, uint8_t **out, uint32_t *outSize) {
    *out     = nullptr;
    *outSize = 0;
    uint32_t sz = 0;
    bool dir    = false;
    if (!slc_stat(path, &sz, &dir) || dir || sz > TICKET_MAX_FILE) return false;
    uint8_t *buf = (uint8_t *) malloc(sz ? sz : 1);
    if (!buf) return false;
    if (sz) {
        FILE *f = fopen(path, "rb");
        if (!f) {
            free(buf);
            return false;
        }
        size_t got = fread(buf, 1, sz, f);
        fclose(f);
        if (got != sz) {
            free(buf);
            return false;
        }
    }
    *out     = buf;
    *outSize = sz;
    return true;
}

// append = true only adds bytes at the end ("ab"); false replaces the file ("wb"). A failure
// leaves a diag line with the stage and errno (the ticket folder may be missing: see below).
static bool slc_write(const char *path, const uint8_t *data, uint32_t size, bool append) {
    errno = 0;
    FILE *f = fopen(path, append ? "ab" : "wb");
    if (!f) {
        diag("nus-system: %s %s failed: errno %d", append ? "append-open" : "write-open", path, errno);
        return false;
    }
    bool ok = true;
    errno = 0;
    if (size && fwrite(data, 1, size, f) != size) {
        ok = false;
        diag("nus-system: write %s failed: errno %d", path, errno);
    }
    errno = 0;
    if (fclose(f) != 0) {
        ok = false;
        diag("nus-system: close %s failed: errno %d", path, errno);
    }
    return ok;
}

// Folder part of a bucket path (".../apps/0008/00000018.tik" -> ".../apps/0008").
static bool bucket_parent(const char *path, char *dir, int cap) {
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path) return false;
    size_t n = (size_t) (slash - path);
    if (n >= (size_t) cap) return false;
    memcpy(dir, path, n);
    dir[n] = 0;
    return true;
}

// The bucket has two levels: apps/<4 hex>/<12 hex>.tik. A title with no ticket yet can map to a
// folder that the console does not have (NUSspli PR #500 never makes it: its test console had
// the folder). Make it with the devoptab mkdir, mode 0x660 (the FSAMakeDir mode NUSspli uses).
// *made tells the caller that the folder is new, so a failed write can remove it again.
static bool slc_ensure_parent(const char *path, bool *made) {
    *made = false;
    char dir[256];
    if (!bucket_parent(path, dir, sizeof(dir))) return false;
    bool isDir = false;
    int st     = slc_stat_ex(dir, nullptr, &isDir);
    if (st == 1) return isDir;
    if (st < 0) {
        diag("nus-system: stat %s failed: errno %d", dir, errno);
        return false;
    }
    errno = 0;
    if (mkdir(dir, 0660) == 0) {
        *made = true; // the folder is new: the caller removes it again if the write fails
        return true;
    }
    int mkErr = errno;
    // The folder may have appeared in between: use it, but it is not ours to remove.
    if (slc_stat_ex(dir, nullptr, &isDir) == 1 && isDir) return true;
    diag("nus-system: mkdir %s failed: errno %d", dir, mkErr);
    return false;
}

// NUSspli hasTicket(): walk folders of four characters and files of twelve, every file a row
// of tickets. *bucketOk tells "no ticket" apart from "the bucket folder did not open".
static bool has_ticket(uint64_t tid, bool *bucketOk) {
    *bucketOk = false;
    DIR *d    = opendir(TICKET_BUCKET);
    if (!d) return false;
    *bucketOk = true;
    bool found = false;
    struct dirent *e;
    while (!found && (e = readdir(d)) != nullptr) {
        if (strlen(e->d_name) != 4) continue;
        char dirp[256], fp[320];
        snprintf(dirp, sizeof(dirp), "%s/%s", TICKET_BUCKET, e->d_name);
        bool isDir = false;
        if (!slc_stat(dirp, nullptr, &isDir) || !isDir) continue;
        DIR *d2 = opendir(dirp);
        if (!d2) continue;
        struct dirent *e2;
        while (!found && (e2 = readdir(d2)) != nullptr) {
            if (strlen(e2->d_name) != 12) continue;
            snprintf(fp, sizeof(fp), "%s/%s", dirp, e2->d_name);
            bool fileDir = false;
            if (slc_stat(fp, nullptr, &fileDir) && fileDir) continue;
            uint8_t *buf = nullptr;
            uint32_t sz  = 0;
            if (!slc_read(fp, &buf, &sz)) continue;
            found = ticket_file_has(buf, sz, tid);
            free(buf);
        }
        closedir(d2);
    }
    closedir(d);
    return found;
}

// NUSspli ticketPath(): low nibble of the third SHA-1 byte names the folder, low five bits of
// the fourth name the file. The hash is over the title ID in big-endian byte order.
static void ticket_path(uint64_t tid, char *path, int pathCap, char *backupName, int backupCap) {
    uint8_t be[8];
    for (int i = 0; i < 8; i++) be[i] = (uint8_t) (tid >> (56 - i * 8));
    uint8_t hash[20];
    memset(hash, 0, sizeof(hash));
    mbedtls_sha1_ret(be, sizeof(be), hash);
    unsigned a = hash[2] & 0x0F, b = hash[3] & 0x1F;
    snprintf(path, pathCap, TICKET_BUCKET "/%04x/%08x.tik", a, b);
    snprintf(backupName, backupCap, "%04x-%08x.tik", a, b);
}

// Copy of a bucket file to the SD card (through the job's open SD session).
static bool sd_write_backup(SdSession &sd, const char *rel, const uint8_t *data, uint32_t len) {
    sd_mkdirs(sd, TICKET_BACKUP);
    FSFileHandle h;
    if (!sd_open_write(sd, rel, &h)) return false;
    static uint8_t aligned[0x1000] __attribute__((aligned(0x40)));
    bool ok      = true;
    uint32_t off = 0;
    while (off < len) {
        uint32_t n = len - off;
        if (n > sizeof(aligned)) n = sizeof(aligned);
        memcpy(aligned, data + off, n);
        if (!sd_write_chunk(sd, h, aligned, n)) {
            ok = false;
            break;
        }
        off += n;
    }
    sd_close(sd, h);
    return ok;
}

// ---------------------------------------------------------------------------
// nn::nim (Download Management), called through OSDynLoad like NUSspli PR #500
// ---------------------------------------------------------------------------
// nn::nim::TitlePackageTaskConfig as Cemu fills it for the eShop. The fields are native
// endian (the console is big-endian); titleType is nn::Cafe::TitleType, not the title ID byte.
struct NusNimConfig {
    uint64_t titleId;
    uint32_t titleVersion;
    uint8_t titleType;
    uint8_t device1;
    uint8_t pad1;
    uint8_t device2;
    uint8_t pad2[5];
    uint8_t unknown15;
    uint8_t postDownload;
    uint8_t pad3;
} __attribute__((packed));
static_assert(sizeof(NusNimConfig) == 0x18, "nn::nim TitlePackageTaskConfig size");
static_assert(offsetof(NusNimConfig, titleVersion) == 0x08, "config titleVersion");
static_assert(offsetof(NusNimConfig, titleType) == 0x0C, "config titleType");
static_assert(offsetof(NusNimConfig, device2) == 0x0F, "config device2");
static_assert(offsetof(NusNimConfig, unknown15) == 0x15, "config unknown15");
static_assert(offsetof(NusNimConfig, postDownload) == 0x16, "config postDownload");

typedef NNResult (*NimInitFn)(void);
typedef NNResult (*NimFinalizeFn)(void);
typedef NNResult (*NimRegisterFn)(const NusNimConfig *, const void *, uint32_t);
typedef void (*NimErrorConstructFn)(void *, const NNResult *, int32_t);
typedef int32_t (*NimErrorCodeFn)(const void *);
typedef uint32_t (*NimGetNumFn)(void);
typedef NNResult (*NimListFn)(uint64_t *, uint32_t);
typedef NNResult (*NimGetInfosFn)(void *, const uint64_t *, uint32_t);
typedef NNResult (*NimUnregisterFn)(uint64_t);

struct NimApi {
    OSDynLoad_Module mod;
    NimInitFn init;
    NimFinalizeFn fini;
    NimRegisterFn reg;
    NimErrorConstructFn errMake;
    NimErrorCodeFn errCode;
    NimGetNumFn getNum;
    NimListFn list;
    NimGetInfosFn getInfos;
    NimUnregisterFn unreg;
};

static const char NIM_INIT_SYM[]       = "Initialize__Q2_2nn3nimFv";
static const char NIM_FINALIZE_SYM[]   = "Finalize__Q2_2nn3nimFv";
static const char NIM_REGISTER_SYM[]   = "RegisterTitlePackageTask__Q2_2nn3nimFRCQ3_2nn3nim22TitlePackageTaskConfigPCUsUi";
static const char NIM_ERRMAKE_SYM[]    = "Construct__Q3_2nn3nim11ResultErrorFQ2_2nn6Resulti";
static const char NIM_ERRCODE_SYM[]    = "GetErrorCode__Q3_2nn3nim11ResultErrorCFv";
static const char NIM_GETNUM_SYM[]     = "GetNumTitlePackages__Q2_2nn3nimFv";
static const char NIM_LIST_SYM[]       = "ListTitlePackagesStatically__Q2_2nn3nimFPULUi";
static const char NIM_GETINFOS_SYM[]   = "GetTitlePackageInfos__Q2_2nn3nimFPQ3_2nn3nim16TitlePackageInfoPCULUi";
static const char NIM_UNREGISTER_SYM[] = "UnregisterTitlePackageTask__Q2_2nn3nimFUL";

static bool nim_find(NimApi &a, const char *name, void **addr, char *missing, int missingCap) {
    OSDynLoad_Error e = OSDynLoad_FindExport(a.mod, OS_DYNLOAD_EXPORT_FUNC, name, addr);
    if (e != OS_DYNLOAD_OK || !*addr) {
        snprintf(missing, missingCap, "export %.60s failed (%d)", name, (int) e);
        return false;
    }
    return true;
}

// Resolves the exports of nn_nim.rpl. The package list calls are resolved only when withPackages
// is set (nus_system_remove(), nus_system_task_report() and, since run 27, the handoff: task
// list before and after the register call); a partial failure releases the acquired module
// again.
static bool nim_resolve(NimApi &a, bool withPackages, char *missing, int missingCap) {
    memset(&a, 0, sizeof(a));
    OSDynLoad_Error e = OSDynLoad_Acquire("nn_nim.rpl", &a.mod);
    if (e != OS_DYNLOAD_OK || !a.mod) {
        a.mod = nullptr;
        snprintf(missing, missingCap, "acquire nn_nim.rpl failed (%d)", (int) e);
        return false;
    }
    void *pInit = nullptr, *pFini = nullptr, *pReg = nullptr, *pMake = nullptr, *pCode = nullptr;
    void *pNum = nullptr, *pList = nullptr, *pInfos = nullptr, *pUnreg = nullptr;
    bool ok = nim_find(a, NIM_INIT_SYM, &pInit, missing, missingCap) &&
              nim_find(a, NIM_FINALIZE_SYM, &pFini, missing, missingCap) &&
              nim_find(a, NIM_REGISTER_SYM, &pReg, missing, missingCap) &&
              nim_find(a, NIM_ERRMAKE_SYM, &pMake, missing, missingCap) &&
              nim_find(a, NIM_ERRCODE_SYM, &pCode, missing, missingCap);
    if (ok && withPackages) {
        ok = nim_find(a, NIM_GETNUM_SYM, &pNum, missing, missingCap) && nim_find(a, NIM_LIST_SYM, &pList, missing, missingCap) &&
             nim_find(a, NIM_GETINFOS_SYM, &pInfos, missing, missingCap) &&
             nim_find(a, NIM_UNREGISTER_SYM, &pUnreg, missing, missingCap);
    }
    if (!ok) {
        OSDynLoad_Release(a.mod);
        a.mod = nullptr;
        return false;
    }
    a.init     = (NimInitFn) pInit;
    a.fini     = (NimFinalizeFn) pFini;
    a.reg      = (NimRegisterFn) pReg;
    a.errMake  = (NimErrorConstructFn) pMake;
    a.errCode  = (NimErrorCodeFn) pCode;
    a.getNum   = (NimGetNumFn) pNum;
    a.list     = (NimListFn) pList;
    a.getInfos = (NimGetInfosFn) pInfos;
    a.unreg    = (NimUnregisterFn) pUnreg;
    return true;
}

// nn::nim::ResultError turns a result into the code the system shows (1050583 -> 105-0583).
// Must be called between Initialize() and Finalize().
static int32_t nim_error_code(const NimApi &a, NNResult res) {
    uint32_t resultError[16] __attribute__((aligned(0x40)));
    memset(resultError, 0, sizeof(resultError));
    a.errMake(resultError, &res, 0);
    return a.errCode(resultError);
}

static void set_out(NusSystemOutcome &o, const char *err, const char *msg) {
    snprintf(o.err, sizeof(o.err), "%s", err ? err : "");
    snprintf(o.msg, sizeof(o.msg), "%s", msg ? msg : "");
}

// Error codes the PR ran into on a 5.5.5E console, plus the package-not-found code of a removal.
// iconNote: "N repaired, N already, N unknown [detail]" of the Inkay icon host repair (or NULL).
static void set_nim_failure(NusSystemOutcome &out, int32_t code, NNResult res, const char *iconNote = nullptr) {
    if (code == 1050583) { // TITLE_PACKAGE_ALREADY_REGISTERED
        set_out(out, "sys-registered", "105-0583 already in the Download Management");
    } else if (code == 1050601) { // NEW_TITLE_ALREADY_EXISTS
        set_out(out, "sys-installed", "105-0601 already installed");
    } else if (code == 1050955) { // BOSS_HTTP_ERROR_404_NOT_FOUND
        set_out(out, "sys-gone", "105-0955 a file of this title is no longer on Nintendo's servers");
    } else if (code == 1051017) { // IDBE_FAILED_TO_DOWNLOAD
        char m[sizeof(out.msg)];
        if (iconNote && iconNote[0]) snprintf(m, sizeof(m), "105-1017 icon download failed (icon host %s)", iconNote);
        else snprintf(m, sizeof(m), "105-1017 icon download failed (icon server unreachable)");
        set_out(out, "sys-icon", m);
    } else if (code == 1050229) { // EC_CONNECT: NIM's eShop (EC) connection failed
        // Run 12: all five probes are '+', NIM sends no HTTP request to the 13 repaired shop slots
        // and NIM's EC client fails anyway. Run 22 forces the connected flag of the EC object
        // before the register call (see nus_system_handoff()); a 105-0229 after that means the
        // EC command still refused.
        set_out(out, "sys-shop",
                "105-0229 EC_CONNECT: NIM's eShop connect refused the register call even with the EC "
                "object's connected flag set");
    } else if (code == 1050259) { // TITLE_PACKAGE_NOT_FOUND
        set_out(out, "sys-not-in", "105-0259 no Download Management task for this title");
    } else if (code == 1053543) { // BOSS_TASK_INVALID_TASKRECORD_VALUE
        set_out(out, "sys-refused", "105-3543 the Download Management task record check failed");
    } else {
        char m[96];
        if (code >= 1000000) snprintf(m, sizeof(m), "Download Management refused it: %03d-%04d", (int) (code / 10000), (int) (code % 10000));
        else snprintf(m, sizeof(m), "Download Management refused it: %#010x", (unsigned) res.value);
        set_out(out, "sys-refused", m);
    }
}

// ---------------------------------------------------------------------------
// URL repair for Inkay (Pretendo)
// ---------------------------------------------------------------------------
// Inkay (src/iosu_url_patches.h) writes Pretendo hosts over Nintendo's hosts in IOSU memory
// (nim-boss). Pretendo has no DNS record for any of the shop or icon hosts, so NIM works only
// until it first talks to them:
//  - icon hosts (idbe-wup / idbe-ctr.cdn.pretendo.cc): the icon fetch fails and
//    RegisterTitlePackageTask answers 105-1017 (Inkay issue #90);
//  - shop hosts: NIM's e-commerce (EC) client uses the shop servers and RegisterTitlePackageTask
//    answers 105-0229 (EC_CONNECT, console runs 2025-12-25/26).
// Nintendo still serves the real hosts, and NUSspli PR #500 worked with Inkay off. Put the
// Nintendo strings back in IOSU memory before the handoff. The addresses are the ones Inkay
// v3.0.0 and v3.1.0 patch on 5.5.5 (OSv10 00050010-1000400A is shared by EUR, USA and JPN;
// 5.5.6 does not change it). Each slot is verified before a write, so another version or
// region is left untouched. Each Nintendo string with its NUL ends before the next
// slot Inkay patches (the host test checks it for every candidate) and a write uses only the
// Nintendo string length, so a write never touches a neighbour. A slot with neither text is left
// alone (Inkay off: Nintendo is there already). The change lasts until the next boot; Inkay
// patches the hosts again at boot.
//
// nim-boss has two shop URL groups, both patched by Inkay (13 slots in total):
//  - the eight *.wup.shop hosts (ecs, nus, tagaya, pushmo, pushmore): runs 4 and 5 found three
//    of them with another Nintendo original behind Inkay's NUL (tagaya %s/%s/%s =
//    ".../latest_version" full 0x50 slot; pushmo d / c use https:// and fill their 0x34
//    slots). SHOP_HOSTS holds those originals, so all eight write their Nintendo strings;
//  - the five *.c.shop slots (ecs base, ecs, ias, cas, nus): the SOAP service set of NIM's EC
//    library. Each of these slots names two candidates: the 3DS-style URL and the Wii U
//    *.wup.shop.nintendo.net URL of the same service. Inkay writes strlen+1 bytes only, so
//    behind its shorter Pretendo string the tail of the Nintendo string stays in memory
//    (".net\0" / "SOAP\0" of the 3DS-style URL, "et\0" / "AP\0" of the wup URL).
//    repair_url_slots() writes only a candidate whose tail matches; a slot with neither tail
//    stays as it is, and its address and bytes go to the diag log and the store's error note.
struct NusUrlSlot {
    uint32_t addr;
    const char *pretendo;
    const char *nintendo;    // Nintendo string of the same service (3DS-style URL on the c.shop slots)
    const char *nintendoAlt; // other Nintendo string of the same service (Wii U wup URL), or NULL
};
static const NusUrlSlot ICON_HOSTS[4] = {
    {0xE22AB2D8u, "https://idbe-wup.cdn.pretendo.cc/icondata/%02X/%016llX.idbe",
     "https://idbe-wup.cdn.nintendo.net/icondata/%02X/%016llX.idbe", nullptr},
    {0xE22AB318u, "https://idbe-ctr.cdn.pretendo.cc/icondata/%02X/%016llX.idbe",
     "https://idbe-ctr.cdn.nintendo.net/icondata/%02X/%016llX.idbe", nullptr},
    {0xE22AB358u, "https://idbe-wup.cdn.pretendo.cc/icondata/%02X/%016llX-%d.idbe",
     "https://idbe-wup.cdn.nintendo.net/icondata/%02X/%016llX-%d.idbe", nullptr},
    {0xE22AB398u, "https://idbe-ctr.cdn.pretendo.cc/icondata/%02X/%016llX-%d.idbe",
     "https://idbe-ctr.cdn.nintendo.net/icondata/%02X/%016llX-%d.idbe", nullptr},
};
// The nim-boss shop URLs Inkay patches. NIM's ECS (e-commerce) client uses the ECS strings,
// the version list uses tagaya, and update checks use NUS. pushmo/pushmore are the rest of
// the same shop host group and go back to Nintendo with them. The last five entries are the
// *.c.shop slots with their two candidates.
static const NusUrlSlot SHOP_HOSTS[13] = {
    {0xE2282DB4u, "https://ecs.wup.shop.pretendo.cc/ecs/services/ECommerceSOAP",
     "https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP", nullptr},
    {0xE22830A0u, "https://ecs.wup.shop.pretendo.cc/ecs/services/ECommerceSOAP",
     "https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP", nullptr},
    {0xE22830E0u, "https://nus.wup.shop.pretendo.cc/nus/services/NetUpdateSOAP",
     "https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP", nullptr},
    {0xE2281964u, "https://tagaya.wup.shop.pretendo.cc/tagaya/versionlist/%s/%s/%s",
     "https://tagaya.wup.shop.nintendo.net/tagaya/versionlist/%s/%s/%s/latest_version", nullptr},
    {0xE22819B4u, "https://tagaya.wup.shop.pretendo.cc/tagaya/versionlist/%s/%s/latest_version",
     "https://tagaya.wup.shop.nintendo.net/tagaya/versionlist/%s/%s/latest_version", nullptr},
    {0xE2282550u, "http://pushmore.wup.shop.pretendo.cc/pushmore/r/%s",
     "http://pushmore.wup.shop.nintendo.net/pushmore/r/%s", nullptr},
    {0xE2282584u, "http://pushmo.wup.shop.pretendo.cc/pushmo/d/%s/%u",
     "https://pushmo.wup.shop.nintendo.net/pushmo/d/%s/%u", nullptr},
    {0xE22825B8u, "http://pushmo.wup.shop.pretendo.cc/pushmo/c/%u/%u",
     "https://pushmo.wup.shop.nintendo.net/pushmo/c/%u/%u", nullptr},
    {0xE22B3EF8u, "https://ecs.c.shop.pretendo.cc",
     "https://ecs.c.shop.nintendowifi.net", "https://ecs.wup.shop.nintendo.net"},
    {0xE22B3F30u, "https://ecs.c.shop.pretendo.cc/ecs/services/ECommerceSOAP",
     "https://ecs.c.shop.nintendowifi.net/ecs/services/ECommerceSOAP",
     "https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP"},
    {0xE22B3F70u, "https://ias.c.shop.pretendo.cc/ias/services/IdentityAuthenticationSOAP",
     "https://ias.c.shop.nintendowifi.net/ias/services/IdentityAuthenticationSOAP",
     "https://ias.wup.shop.nintendo.net/ias/services/IdentityAuthenticationSOAP"},
    {0xE22B3FBCu, "https://cas.c.shop.pretendo.cc/cas/services/CatalogingSOAP",
     "https://cas.c.shop.nintendowifi.net/cas/services/CatalogingSOAP",
     "https://cas.wup.shop.nintendo.net/cas/services/CatalogingSOAP"},
    {0xE22B3FFCu, "https://nus.c.shop.pretendo.cc/nus/services/NetUpdateSOAP",
     "https://nus.c.shop.nintendowifi.net/nus/services/NetUpdateSOAP",
     "https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP"},
};

// IOSU kernel memory through Mocha, one 32-bit word at a time (what Inkay uses).
static bool iosu_read(uint32_t addr, uint8_t *buf, uint32_t len) {
    for (uint32_t off = 0; off < len; off += 4) {
        uint32_t w = 0;
        if (Mocha_IOSUKernelRead32(addr + off, &w) != MOCHA_RESULT_SUCCESS) return false;
        memcpy(buf + off, &w, 4);
    }
    return true;
}

// Writes len bytes; a last partial word keeps the bytes behind it (like Inkay's write_string).
static bool iosu_write(uint32_t addr, const uint8_t *buf, uint32_t len) {
    for (uint32_t off = 0; off < len; off += 4) {
        uint32_t w = 0, n = (len - off >= 4) ? 4 : len - off;
        if (n < 4 && Mocha_IOSUKernelRead32(addr + off, &w) != MOCHA_RESULT_SUCCESS) return false;
        memcpy(&w, buf + off, n);
        if (Mocha_IOSUKernelWrite32(addr + off, w) != MOCHA_RESULT_SUCCESS) return false;
    }
    return true;
}

// Longest string a slot holds: the second tagaya URL, 76 characters and its NUL (77 bytes; the
// tagaya slots are 0x50 bytes apart, the icon slots 0x40). A read of this many bytes may pass
// the end of a shorter slot into its neighbour, which is read-only; every write stops at the
// NUL of the Nintendo string and stays inside the slot.
#define URL_SLOT_BUF 80u
// Bytes of an unknown slot shown in the store's error note (the diag log shows 16).
#define URL_DETAIL_BYTES 6u
// Bytes of a slot with other text shown in the note, after the "https://" / "http://" scheme.
#define URL_CUR_BYTES 10u

static void url_hex(const uint8_t *p, uint32_t n, uint32_t maxBytes, char *out, int cap) {
    int h = 0;
    if (cap > 0) out[0] = 0;
    if (n > maxBytes) n = maxBytes;
    for (uint32_t i = 0; i < n && h + 3 <= cap; i++) h += snprintf(out + h, cap - h, "%02x", p[i]);
}

// Appends ", <entry>" to the detail text of an error note; drops the entry when it is full.
static void detail_append(char *detail, int cap, const char *entry) {
    if (!detail || cap <= 1) return;
    int n = (int) strlen(detail);
    if (n) {
        if (n + 2 >= cap) return;
        detail[n++] = ',';
        detail[n++] = ' ';
        detail[n]   = 0;
    }
    snprintf(detail + n, cap - n, "%s", entry);
}

// The Nintendo string a candidate index names (0 = nintendo, 1 = nintendoAlt).
static const char *slot_candidate(const NusUrlSlot &s, int idx) {
    return idx == 0 ? s.nintendo : s.nintendoAlt;
}

// True when the bytes behind Inkay's NUL are the tail of cand. A tail exists only when cand is
// longer than the Pretendo string (Inkay wrote strlen(Pretendo)+1 bytes, no more).
static bool tail_is(const uint8_t *cur, uint32_t plen, const char *cand) {
    uint32_t clen = (uint32_t) strlen(cand) + 1;
    return clen > plen && clen <= URL_SLOT_BUF && memcmp(cur + plen, cand + plen, clen - plen) == 0;
}

// Offset of the text behind the URL scheme: "https://" or "http://" says nothing about the host.
static uint32_t url_body(const uint8_t *cur) {
    if (memcmp(cur, "https://", 8) == 0) return 8;
    if (memcmp(cur, "http://", 7) == 0) return 7;
    return 0;
}

// *repaired: slots changed to Nintendo; *already: slots that hold a Nintendo candidate already;
// *unknown: slots with another text, a failed Mocha call, or a slot whose bytes behind the
// Pretendo NUL match no candidate tail. Never writes to an unknown slot. detail (optional) gets
// "<low 16 bits of addr>:tail <hex>" / ":cur <hex>" / ":read" / ":write" for unknown slots.
static void repair_url_slots(const NusUrlSlot *slots, int count, int *repaired, int *already, int *unknown,
                             char *detail, int detailCap) {
    *repaired = 0;
    *already  = 0;
    *unknown  = 0;
    if (detail && detailCap > 0) detail[0] = 0;
    for (int i = 0; i < count; i++) {
        uint8_t cur[URL_SLOT_BUF], back[URL_SLOT_BUF];
        memset(cur, 0, sizeof(cur));
        memset(back, 0, sizeof(back));
        uint32_t plen = (uint32_t) strlen(slots[i].pretendo) + 1;
        if (plen > sizeof(cur) || !iosu_read(slots[i].addr, cur, sizeof(cur))) {
            char e[32];
            snprintf(e, sizeof(e), "%04x:read", (unsigned) (slots[i].addr & 0xFFFFu));
            detail_append(detail, detailCap, e);
            diag("nus-system: url slot %08x read failed", (unsigned) slots[i].addr);
            (*unknown)++;
            continue;
        }
        if (memcmp(cur, slots[i].pretendo, plen) == 0) {
            // Inkay is on.
            // Choose the Nintendo candidate whose tail is behind Inkay's NUL. A candidate that
            // is not longer than the Pretendo string has no tail (Inkay overwrote its end): it
            // is the fallback when no tail matches.
            const char *chosen = nullptr, *fallback = nullptr;
            for (int k = 0; k < 2; k++) {
                const char *cand = slot_candidate(slots[i], k);
                if (!cand) continue;
                uint32_t clen = (uint32_t) strlen(cand) + 1;
                if (clen > sizeof(cur)) continue;
                if (clen <= plen) {
                    if (!fallback) fallback = cand;
                } else if (!chosen && tail_is(cur, plen, cand)) {
                    chosen = cand;
                }
            }
            if (!chosen) chosen = fallback;
            if (!chosen) {
                // Unknown slot: no write. The address and the bytes behind the Pretendo NUL
                // go to the diag log and the store's error note.
                char hex[3 * 16 + 1], dhex[3 * URL_DETAIL_BYTES + 1], e[48];
                uint32_t avail = (uint32_t) sizeof(cur) - plen;
                url_hex(cur + plen, avail, 16, hex, sizeof(hex));
                url_hex(cur + plen, avail, URL_DETAIL_BYTES, dhex, sizeof(dhex));
                snprintf(e, sizeof(e), "%04x:tail %s", (unsigned) (slots[i].addr & 0xFFFFu), dhex);
                detail_append(detail, detailCap, e);
                diag("nus-system: url slot %08x tail %s", (unsigned) slots[i].addr, hex);
                (*unknown)++;
                continue;
            }
            uint32_t clen = (uint32_t) strlen(chosen) + 1;
            if (iosu_write(slots[i].addr, (const uint8_t *) chosen, clen) && iosu_read(slots[i].addr, back, sizeof(back)) &&
                memcmp(back, chosen, clen) == 0) {
                if (chosen != slots[i].nintendo)
                    diag("nus-system: url slot %08x repaired with alt URL", (unsigned) slots[i].addr);
                (*repaired)++;
            } else {
                char e[32];
                snprintf(e, sizeof(e), "%04x:write", (unsigned) (slots[i].addr & 0xFFFFu));
                detail_append(detail, detailCap, e);
                diag("nus-system: url slot %08x write failed", (unsigned) slots[i].addr);
                (*unknown)++;
            }
            continue;
        }
        bool nintendo = false;
        for (int k = 0; k < 2 && !nintendo; k++) {
            const char *cand = slot_candidate(slots[i], k);
            if (!cand) continue;
            uint32_t clen = (uint32_t) strlen(cand) + 1;
            if (clen <= sizeof(cur) && memcmp(cur, cand, clen) == 0) nintendo = true;
        }
        if (nintendo) {
            (*already)++;
        } else {
            char hex[3 * 16 + 1], dhex[3 * URL_CUR_BYTES + 1], e[64];
            uint32_t start = url_body(cur), avail = (uint32_t) sizeof(cur) - start;
            url_hex(cur + start, avail, 16, hex, sizeof(hex));
            url_hex(cur + start, avail, URL_CUR_BYTES, dhex, sizeof(dhex));
            snprintf(e, sizeof(e), "%04x:cur %s", (unsigned) (slots[i].addr & 0xFFFFu), dhex);
            detail_append(detail, detailCap, e);
            diag("nus-system: url slot %08x cur %s", (unsigned) slots[i].addr, hex);
            (*unknown)++;
        }
    }
}

static void nim_icon_host_fix(int *repaired, int *already, int *unknown, char *detail, int detailCap) {
    repair_url_slots(ICON_HOSTS, 4, repaired, already, unknown, detail, detailCap);
}

static void nim_shop_host_fix(int *repaired, int *already, int *unknown, char *detail, int detailCap) {
    repair_url_slots(SHOP_HOSTS, (int) (sizeof(SHOP_HOSTS) / sizeof(SHOP_HOSTS[0])), repaired, already, unknown, detail,
                     detailCap);
}

// "N repaired, N already, N unknown [detail]" for the error note (the diag log may be lost).
static void make_note(char *out, int cap, int repaired, int already, int unknown, const char *detail) {
    bool has = unknown > 0 && detail && detail[0];
    snprintf(out, cap, "%d repaired, %d already, %d unknown%s%s%s", repaired, already, unknown, has ? " [" : "",
             has ? detail : "", has ? "]" : "");
}

// ---------------------------------------------------------------------------
// Early host repair (Wii U Menu start, eShop start, eShop open)
// ---------------------------------------------------------------------------
// Console runs 10-12 showed that NIM's eCommerce client does not take its shop hosts from the
// slots at the register call: it kept Inkay's dead Pretendo hosts from an earlier time in the
// boot. This repair therefore runs as early as the plugin can get control, all in the same
// boot:
//  - Wii U Menu start: ON_APPLICATION_START in main.cpp, after Inkay's INITIALIZE_PLUGIN
//    (which patches the hosts) and before the Menu's own network work;
//  - first socket_lib_init of the eShop process (function patch in main.cpp);
//  - when the eShop opens initial.oma (after_open() in main.cpp);
//  - and before the register call in the handoff (this file).
// WUPS lifecycle hooks do not run in the eShop process; the FSOpenFile and socket_lib_init
// hooks do. Every call is idempotent: a call after the first reports "0 repaired, N already".
// "when" names the call site in the diag text ("menu start", "first sockets", "eShop open").
//
// diag_reset() at eShop open clears the diag text, so the results of the calls made before the
// eShop opened are kept in s_beforeOpen (shared plugin memory) and nus_system_early_report()
// writes them into the diag text of the new session as one "before eShop" line.
static char s_beforeOpen[256];
void nus_system_early_host_fix(const char *when) {
    if (!when) when = "early";
    if (Mocha_InitLibrary() != MOCHA_RESULT_SUCCESS) {
        diag("nus-system: %s host fix: Mocha unavailable", when);
        return;
    }
    char iconDetail[128] = "", shopDetail[150] = "", iconNote[192], shopNote[192];
    int iconFixed = 0, iconAlready = 0, iconUnknown = 0;
    int shopFixed = 0, shopAlready = 0, shopUnknown = 0;
    nim_icon_host_fix(&iconFixed, &iconAlready, &iconUnknown, iconDetail, sizeof(iconDetail));
    nim_shop_host_fix(&shopFixed, &shopAlready, &shopUnknown, shopDetail, sizeof(shopDetail));
    make_note(iconNote, sizeof(iconNote), iconFixed, iconAlready, iconUnknown, iconDetail);
    make_note(shopNote, sizeof(shopNote), shopFixed, shopAlready, shopUnknown, shopDetail);
    diag("nus-system: %s icon host: %s", when, iconNote);
    diag("nus-system: %s shop host: %s", when, shopNote);
    if (strcmp(when, "eShop open") != 0) {
        char entry[224];
        snprintf(entry, sizeof(entry), "%s: icon %.90s; shop %.90s", when, iconNote, shopNote);
        int k = (int) strlen(s_beforeOpen), e = (int) strlen(entry);
        if (k + e + (k ? 4 : 1) <= (int) sizeof(s_beforeOpen)) {
            if (k) {
                s_beforeOpen[k++] = ' ';
                s_beforeOpen[k++] = '|';
                s_beforeOpen[k++] = ' ';
            }
            memcpy(s_beforeOpen + k, entry, (size_t) e + 1);
        }
    }
    Mocha_DeInitLibrary();
}

// One diag line with the repairs made before this eShop opened (call after diag_reset()).
void nus_system_early_report() {
    if (!s_beforeOpen[0]) return;
    diag("nus-system: before eShop: %s", s_beforeOpen);
    s_beforeOpen[0] = 0;
}

// ---------------------------------------------------------------------------
// IOSU syslog over TCP (MochaPayload), diagnostic for the PC
// ---------------------------------------------------------------------------
// Mocha_StartTCPSyslogLogging() tells the MCP in IOSU to wait for a beacon on UDP port 4445.
// When a PC sends the text "WIIU_TCP_SYSLOG_BEACON_V1" there, the console connects to that PC
// on TCP port 7965 and sends its IOSU syslog to it (NIM, EC, NSEC, ...; the syslog history
// buffer first). limitToIp = false accepts a beacon from any PC on the local network. The
// syslog stays on until the console powers off or Mocha_StopTCPSyslogLogging() is called; a
// second start call with the same settings keeps the running server.
// The job thread must never call Mocha_IOSUMemoryRead(): on this console the first read call
// never returned and kept the job in NUS_SYSTEM ("Adding to Download Management..." forever,
// console run 11).
int nus_system_syslog_start() {
    MochaUtilsStatus ms = Mocha_InitLibrary();
    if (ms != MOCHA_RESULT_SUCCESS) return (int) ms;
    MochaUtilsStatus r = Mocha_StartTCPSyslogLogging(false, 0);
    Mocha_DeInitLibrary();
    return (int) r;
}

int nus_system_syslog_stop() {
    MochaUtilsStatus ms = Mocha_InitLibrary();
    if (ms != MOCHA_RESULT_SUCCESS) return (int) ms;
    MochaUtilsStatus r = Mocha_StopTCPSyslogLogging();
    Mocha_DeInitLibrary();
    return (int) r;
}

// ---------------------------------------------------------------------------
// Diagnostic marks for 105-0229 (EC_CONNECT)
// ---------------------------------------------------------------------------
// Copies the diag text to the SD card now (wiiu/wiiu-eshop/wiiu-eshop-diag.txt, diag_snapshot() in sdfs.cpp),
// when the handoff has an open SD session. The diag text lives in memory while the eShop runs;
// if the console hangs hard, the Wii U Menu never writes it to the card. These marks show on the
// card how far the handoff got. A failed write is ignored: the marks are best effort and must
// not stop the handoff.
static void diag_flush(SdSession *sd) {
    if (sd && sd->open) diag_snapshot(*sd);
}

// The same copy plus the job copy (wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt): the next eShop session
// replaces wiiu/wiiu-eshop/wiiu-eshop-diag.txt, the job copy keeps the diag text of this job (run 19: the task state
// lines survive an early eShop close).
static void diag_flush_job(SdSession *sd) {
    if (!sd || !sd->open) return;
    diag_snapshot(*sd);
    diag_snapshot_to(*sd, WIIUESHOP_DIAG_JOB_SD_REL);
}

// One diag line for a 0x50-byte TitlePackageInfo block (docs/DM_SCOPE_NOTES.md 4.1): the first
// 0x18 bytes repeat the task config (title ID, version, type, device bytes); +0x18/+0x1c is the
// total size, +0x20/+0x24 the bytes done, +0x40 an 8-byte ResultError, +0x48 the NIM task state
// (0 Pending, 1 Downloading, 2 Download complete, 3 Pending, 4 Installing, 5 Installed, 6/7
// Error; the Download Management applet shows these states). code is 0 when both error words are
// 0 (ResultError::GetErrorCode returns 0x12C9F for an empty ResultError); otherwise it is
// ResultError::GetErrorCode() (api.errCode) of the block's ResultError.
static void nim_diag_info(const NimApi &api, uint32_t idx, uint64_t packageId, const uint8_t *info) {
    uint64_t tid = 0, total = 0, done = 0;
    uint32_t ver = 0, err0 = 0, err1 = 0;
    memcpy(&tid, info + 0x00, 8);
    memcpy(&ver, info + 0x08, 4);
    memcpy(&total, info + 0x18, 8);
    memcpy(&done, info + 0x20, 8);
    memcpy(&err0, info + 0x40, 4);
    memcpy(&err1, info + 0x44, 4);
    int32_t code = (err0 || err1) && api.errCode ? api.errCode(info + 0x40) : 0;
    diag("nus-system: task %u pkg=%016llx tid=%016llx ver=%u type=%u d1=%u b0e=%u d2=%u b14=%u state=%u err=%08x/%08x code=%d total=%llu done=%llu",
         (unsigned) idx, (unsigned long long) packageId, (unsigned long long) tid, (unsigned) ver, (unsigned) info[0x0c],
         (unsigned) info[0x0d], (unsigned) info[0x0e], (unsigned) info[0x0f], (unsigned) info[0x14], (unsigned) info[0x48],
         (unsigned) err0, (unsigned) err1, (int) code, (unsigned long long) total, (unsigned long long) done);
}

// Task-list buffers: 0x50 bytes per TitlePackageInfo (docs/DM_SCOPE_NOTES.md 4.1); one owner,
// used by nus_system_remove(), the handoff (run 27: "pre" and "after fail" lists) and
// nus_system_task_report() one after the other.
static uint64_t s_pkgIds[16] __attribute__((aligned(0x40)));
static uint8_t s_pkgInfos[16][0x50] __attribute__((aligned(0x40)));

// Reads the Download Management task list: GetNumTitlePackages, ListTitlePackagesStatically,
// GetTitlePackageInfos, then one nim_diag_info() line per task when both calls succeed. Returns
// the package count (clamped to 16) and fills s_pkgIds / s_pkgInfos; lr and ir get the two
// nn::nim results. @p tag ("remove", "task report", "pre", "after fail") prefixes the marks:
// there is a diag line before every call, so a blocked call is the last line without a result
// line.
static uint32_t nim_list_infos(const NimApi &api, const char *tag, NNResult &lr, NNResult &ir, bool log = true) {
    memset(&lr, 0, sizeof(lr));
    memset(&ir, 0, sizeof(ir));
    if (log) diag("nus-system: %s: GetNumTitlePackages ...", tag);
    uint32_t num = api.getNum();
    if (log) diag("nus-system: %s: GetNumTitlePackages -> %u", tag, (unsigned) num);
    if (num > 16) num = 16;
    if (num == 0) return 0;
    memset(s_pkgIds, 0, sizeof(s_pkgIds));
    memset(s_pkgInfos, 0, sizeof(s_pkgInfos));
    if (log) diag("nus-system: %s: ListTitlePackagesStatically(%u) ...", tag, (unsigned) num);
    lr = api.list(s_pkgIds, num);
    if (log) diag("nus-system: %s: ListTitlePackagesStatically -> %#010x", tag, (unsigned) lr.value);
    if (log) diag("nus-system: %s: GetTitlePackageInfos(%u) ...", tag, (unsigned) num);
    ir = api.getInfos(s_pkgInfos, s_pkgIds, num);
    if (log) diag("nus-system: %u packages, list=%#010x infos=%#010x", (unsigned) num, (unsigned) lr.value, (unsigned) ir.value);
    if (log && !NNResult_IsFailure(lr) && !NNResult_IsFailure(ir)) {
        for (uint32_t i = 0; i < num; i++) nim_diag_info(api, i, s_pkgIds[i], s_pkgInfos[i]);
    }
    return num;
}

// Run 19 diagnostic, run 27: follows the task state after the register (a 0x50-byte info block
// every 500 ms). The first sample always logs one line; later lines follow when the state or the
// two error words change, or (state 1, Downloading, at most twelve lines, 3 s apart) when the
// "done" size changes. Every line goes to both SD copies (diag_flush_job()), so an early eShop
// close keeps what was seen. The follow is 8 s (run 27 used 45 s): nus_job_busy() stays true
// while the report runs, and /nus/task waits for it so the store sees the real task progress.
static void nim_follow_task(const NimApi &api, SdSession *sd, uint32_t num) {
    uint8_t lastState[16];
    uint32_t lastErr0[16], lastErr1[16];
    uint64_t lastDone[16];
    for (uint32_t i = 0; i < num && i < 16; i++) {
        lastState[i] = s_pkgInfos[i][0x48];
        memcpy(&lastErr0[i], s_pkgInfos[i] + 0x40, 4);
        memcpy(&lastErr1[i], s_pkgInfos[i] + 0x44, 4);
        memcpy(&lastDone[i], s_pkgInfos[i] + 0x20, 8);
    }
    uint32_t t0       = (uint32_t) OSTicksToMilliseconds(OSGetTime());
    uint32_t lastLine = 0;
    int progLines     = 0;
    for (int step = 0; step < 16; step++) {
        OSSleepTicks(OSMillisecondsToTicks(500));
        NNResult r  = api.getInfos(s_pkgInfos, s_pkgIds, num);
        uint32_t now = (uint32_t) OSTicksToMilliseconds(OSGetTime()) - t0;
        if (NNResult_IsFailure(r)) {
            diag("nus-system: follow: GetTitlePackageInfos -> %#010x at t=%ums", (unsigned) r.value, (unsigned) now);
            diag_flush_job(sd);
            return;
        }
        bool wrote = false;
        for (uint32_t i = 0; i < num && i < 16; i++) {
            uint8_t st = s_pkgInfos[i][0x48];
            uint32_t e0, e1;
            uint64_t done;
            memcpy(&e0, s_pkgInfos[i] + 0x40, 4);
            memcpy(&e1, s_pkgInfos[i] + 0x44, 4);
            memcpy(&done, s_pkgInfos[i] + 0x20, 8);
            bool changed  = st != lastState[i] || e0 != lastErr0[i] || e1 != lastErr1[i];
            bool progress = st == 1 && done != lastDone[i] && (now - lastLine) >= 3000 && progLines < 12;
            if (!changed && !progress && step > 0) continue;
            int32_t code = (e0 || e1) && api.errCode ? api.errCode(s_pkgInfos[i] + 0x40) : 0;
            diag("nus-system: follow t=%ums %u st=%u e=%08x/%08x c=%d done=%llu", (unsigned) now, (unsigned) i,
                 (unsigned) st, (unsigned) e0, (unsigned) e1, (int) code, (unsigned long long) done);
            lastState[i] = st;
            lastErr0[i]  = e0;
            lastErr1[i]  = e1;
            lastDone[i]  = done;
            lastLine     = now;
            if (progress) progLines++;
            wrote = true;
        }
        if (wrote) diag_flush_job(sd);
    }
    diag("nus-system: follow: end at t=%ums", (unsigned) ((uint32_t) OSTicksToMilliseconds(OSGetTime()) - (uint32_t) t0));
}

// ---------------------------------------------------------------------------
// eShop account (EC) state of IOSU NIM: probe and forced "connected" (run 22)
// ---------------------------------------------------------------------------
// NIM's EC library (text 0xE21D0000.., see docs/IOSU_NIM_NOTES.md):
//  - EC object pointers: *(0xE23086A4) (used by runs 22-25) and *(0xE23085D0) = nupObj + 0x58
//    (what the nup EC wrappers load, see ec_obj_nup() below);
//  - +0x3ea connected flag: 0 when the last Connect() failed. Every EC command that needs the
//    connection returns -4069 (0xFFFFF01B, mapped to 0xC0507280 = 105-0229 by FUN_e204fa20)
//    while the flag is 0. nup.Connect (FUN_e21d31a0) forces the flag to 1 and returns
//    EC_ERROR_OK when the service URLs +0x97c/+0x988/+0x98c are filled (FUN_e21d0810);
//  - +0x3eb connecting flag, +0x3f8 standby flag, +0x4a7 state character ('P'..'U'),
//  - +0x004 last error, +0x6c8/+0x6cc account ID, +0x6d4/+0x6d8 tokens,
//  - +0x970..+0x98c: eight service URL string pointers (names found in the EC rodata:
//    UncachedContentPrefixURL, EcsURL, IasURL, CasURL, NusURL, SystemContentPrefixURL,
//    SystemUncachedContentPrefixURL, ...) filled from the GetAccountStatus response.
static uint32_t ec_obj() {
    uint32_t p = 0;
    if (!iosu_read(0xE23086A4u, (uint8_t *) &p, 4)) return 0;
    if (p < 0xE0000000u || p >= 0xE3000000u) return 0;
    return p;
}

// Run 26: the nup EC wrappers (for example FUN_e203dce0 -> FUN_e21d0444) take the EC object
// from *(nupObj + 0x58) (nupObj = 0xE22F7000 + 0x11578 = 0xE2308578, see
// docs/IOSU_NIM_NOTES.md), not from *(0xE23086A4) (nupObj + 0x12C, the pointer used so far).
// If the two pointers differ, the register call works on the nup one. Both get probed, forced
// connected and filled with the service URLs.
#define EC_NUP_ECOBJ_PTR 0xE23085D0u // 0xE2308578 + 0x58
static uint32_t ec_obj_nup() {
    uint32_t p = 0;
    if (!iosu_read(EC_NUP_ECOBJ_PTR, (uint8_t *) &p, 4)) return 0;
    if (p < 0xE0000000u || p >= 0xE3000000u) return 0;
    return p;
}

// Sanity gate before any read or write on an EC object other than *(0xE23086A4): it must look
// like the EC object (error word 0 or negative/mapped with the top bit set, connected and
// connecting bytes 0/1, state byte 0 or printable, URL pointers 0 or 0xE0000000..0xE3000000).
// A stale or foreign nup slot is logged and skipped, never written.
static bool ec_sane(uint32_t ec) {
    if (ec < 0xE0000000u || ec >= 0xE3000000u) return false;
    uint32_t err = 0, u = 0;
    uint8_t fl[4] = {0, 0, 0, 0}, ch[4] = {0, 0, 0, 0};
    if (!iosu_read(ec + 0x004u, (uint8_t *) &err, 4) || !iosu_read(ec + 0x3e8u, fl, 4) ||
        !iosu_read(ec + 0x4a4u, ch, 4))
        return false;
    if (err != 0 && (err & 0x80000000u) == 0) return false;
    if (fl[2] > 1 || fl[3] > 1) return false;
    if (ch[3] != 0 && (ch[3] < 0x20 || ch[3] >= 0x7f)) return false;
    for (int i = 0; i < 8; i++) {
        if (!iosu_read(ec + 0x970u + 4u * (uint32_t) i, (uint8_t *) &u, 4)) return false;
        if (u != 0 && (u < 0xE0000000u || u >= 0xE3000000u)) return false;
    }
    return true;
}

// One summary line with the flags/account/tokens and one compact line with the eight service
// URL pointers (before the forced connect and after the register call), copied to the SD card.
static void ec_probe_at(const char *tag, uint32_t ec, SdSession *sd) {
    uint32_t err = 0, a0 = 0, a1 = 0, t0 = 0, t1 = 0;
    uint32_t f0 = 0, f4 = 0, b8 = 0, bc = 0, c0 = 0; // +0x3f0/+0x3f4 and +0x4b8/+0x4bc/+0x4c0
    uint8_t fl[4] = {0, 0, 0, 0}; // +0x3e8 .. +0x3eb: +0x3ea connected, +0x3eb connecting
    uint8_t sb[4] = {0, 0, 0, 0}; // +0x3f8 .. +0x3fb: +0x3f8 standby
    uint8_t ch[4] = {0, 0, 0, 0}; // +0x4a4 .. +0x4a7: +0x4a7 state character
    bool ok = iosu_read(ec + 0x004u, (uint8_t *) &err, 4) && iosu_read(ec + 0x3e8u, fl, 4) &&
              iosu_read(ec + 0x3f8u, sb, 4) && iosu_read(ec + 0x4a4u, ch, 4) &&
              iosu_read(ec + 0x6c8u, (uint8_t *) &a0, 4) && iosu_read(ec + 0x6ccu, (uint8_t *) &a1, 4) &&
              iosu_read(ec + 0x6d4u, (uint8_t *) &t0, 4) && iosu_read(ec + 0x6d8u, (uint8_t *) &t1, 4) &&
              iosu_read(ec + 0x3f0u, (uint8_t *) &f0, 4) && iosu_read(ec + 0x3f4u, (uint8_t *) &f4, 4) &&
              iosu_read(ec + 0x4b8u, (uint8_t *) &b8, 4) && iosu_read(ec + 0x4bcu, (uint8_t *) &bc, 4) &&
              iosu_read(ec + 0x4c0u, (uint8_t *) &c0, 4);
    char st = (ch[3] >= 0x20 && ch[3] < 0x7f) ? (char) ch[3] : '?';
    diag("nus-system: ec %s: obj=%08x read=%d err=%08x connected=%u connecting=%u standby=%u state=%c "
         "acct=%08x%08x tok=%08x%08x f0=%08x/%08x b8=%08x/%08x/%08x",
         tag, (unsigned) ec, ok ? 1 : 0, (unsigned) err, (unsigned) fl[2], (unsigned) fl[3], (unsigned) sb[0],
         st, (unsigned) a0, (unsigned) a1, (unsigned) t0, (unsigned) t1, (unsigned) f0, (unsigned) f4,
         (unsigned) b8, (unsigned) bc, (unsigned) c0);
    uint32_t u[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    bool uok     = true;
    for (int i = 0; i < 8; i++) {
        if (!iosu_read(ec + 0x970u + 4u * (uint32_t) i, (uint8_t *) &u[i], 4)) {
            u[i] = 0;
            uok  = false;
        }
    }
    diag("nus-system: ec %s urls %s%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x", tag, uok ? "" : "read-fail ",
         (unsigned) u[0], (unsigned) u[1], (unsigned) u[2], (unsigned) u[3], (unsigned) u[4], (unsigned) u[5],
         (unsigned) u[6], (unsigned) u[7]);
    diag_flush(sd);
}

static void ec_probe(const char *tag, SdSession *sd) {
    uint32_t ec   = ec_obj();
    uint32_t raw2 = 0;
    bool rok2     = iosu_read(EC_NUP_ECOBJ_PTR, (uint8_t *) &raw2, 4);
    uint32_t en   = ec_obj_nup();
    bool sane     = en != 0 && en != ec && ec_sane(en);
    diag("nus-system: ec %s nup: [%08x]=%08x read=%d usable=%08x sane=%d same=%d", tag,
         (unsigned) EC_NUP_ECOBJ_PTR, (unsigned) raw2, rok2 ? 1 : 0, (unsigned) en, sane ? 1 : 0,
         en != 0 && en == ec ? 1 : 0);
    if (!ec) {
        uint32_t raw = 0;
        bool rok     = iosu_read(0xE23086A4u, (uint8_t *) &raw, 4);
        diag("nus-system: ec %s: ECobj pointer (0xE23086A4) not usable: read=%d value=%08x", tag, rok ? 1 : 0,
             (unsigned) raw);
    } else {
        ec_probe_at(tag, ec, sd);
    }
    if (sane) {
        char t2[24];
        snprintf(t2, sizeof(t2), "%s+nup", tag);
        ec_probe_at(t2, en, sd);
    }
    diag_flush(sd);
}

// Sets the connected flag (+0x3ea = 1) and clears the connecting flag (+0x3eb = 0) in the EC
// object through Mocha. Nothing else in the object changes: the register call then runs with
// the real EC state fields (service URLs, account ID, tokens are whatever the failed connect
// left).
static bool ec_force_at(uint32_t ec, const char *tag, SdSession *sd) {
    uint8_t b[4] = {0, 0, 0, 0}, back[4] = {0, 0, 0, 0};
    bool ok = iosu_read(ec + 0x3e8u, b, 4);
    uint8_t old2 = b[2], old3 = b[3];
    if (ok) {
        b[2] = 1; // +0x3ea connected
        b[3] = 0; // +0x3eb connecting
        ok = iosu_write(ec + 0x3e8u, b, 4) && iosu_read(ec + 0x3e8u, back, 4) && back[2] == 1 && back[3] == 0;
    }
    diag("nus-system: ec force%s at %08x+3e8: connected %u->%u connecting %u->%u ok=%d", tag, (unsigned) ec,
         (unsigned) old2, (unsigned) back[2], (unsigned) old3, (unsigned) back[3], ok ? 1 : 0);
    return ok;
}

static bool ec_force_connected(SdSession *sd) {
    uint32_t ec   = ec_obj();
    uint32_t en   = ec_obj_nup();
    bool sane     = en != 0 && en != ec && ec_sane(en);
    if (!ec && !sane) {
        uint32_t raw = 0;
        bool rok     = iosu_read(0xE23086A4u, (uint8_t *) &raw, 4);
        diag("nus-system: ec force: no usable EC object (0xE23086A4 read=%d value=%08x, nup %08x)",
             rok ? 1 : 0, (unsigned) raw, (unsigned) en);
        diag_flush(sd);
        return false;
    }
    bool ok = true;
    if (ec) ok = ec_force_at(ec, "", sd);
    if (sane) ok = ec_force_at(en, " nup", sd) && ok;
    diag_flush(sd);
    return ok;
}

// Runs 22-27: the eShop (EC) library commands of the register path read the eight service
// URL fields (+0x970..+0x98c) and the connected flag. With a Pretendo account the eShop
// connect fails (-4069 / 105-0229), so the handoff fills both itself. The URL strings are
// written into the EC object's own URL buffers (0x100 bytes each; these are the buffers the
// image helper FUN_e21e6b74 optionalAdjustUrlsForTest copies into):
//   +0x990 ECS, +0xa90 IAS, +0xb90 CAS, +0xc90 NUS, +0xe90 and +0x1090 content prefixes;
// pointers: +0x970 -> +0x990 (ECS), +0x974 -> +0xa90 (IAS), +0x978 -> +0xb90 (CAS),
//   +0x97c -> +0xc90 (NUS), +0x980 and +0x984 -> +0xe90, +0x988 and +0x98c -> +0x1090.
// The values are Nintendo's real service URLs. The four content prefixes use the plain-HTTP
// CCS download URL: the register path builds <prefix>/<tid>/tmd.<version>?deviceId=..&
// accountId=.. from +0x984 and the NIM worker builds <prefix>/<tid>/<cid> and <cid>.h3 from
// +0x980, so the Download Management fetches the TMD and the contents from Nintendo NUS
// itself, for every title. (Runs 24-27 pointed these URLs at a debug server on the PC,
// tools/fake_ecs_server.py. It served one title only, so other titles got a 404 for their
// TMD and the register call answered 105-0955.) No masks; stock NIM error codes.
#define EC_CCS_PREFIX "http://ccs.cdn.wup.shop.nintendo.net/ccs/download"
static const char *const s_ec_url[6] = {
    "https://ecs.wup.shop.nintendo.net/ecs/services/ECommerceSOAP",
    "https://ias.wup.shop.nintendo.net/ias/services/IdentityAuthenticationSOAP",
    "https://cas.wup.shop.nintendo.net/cas/services/CatalogingSOAP",
    "https://nus.wup.shop.nintendo.net/nus/services/NetUpdateSOAP",
    EC_CCS_PREFIX,
    EC_CCS_PREFIX,
};
static const uint32_t s_ec_url_buf[6] = {0x990u, 0xa90u, 0xb90u, 0xc90u, 0xe90u, 0x1090u};
static const uint8_t s_ec_url_ptr[8]  = {0u, 1u, 2u, 3u, 4u, 4u, 5u, 5u};

static bool ec_point_at(uint32_t ec, const char *tag, SdSession *sd) {
    bool all        = true;
    uint32_t buf[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 6; i++) {
        uint32_t addr = ec + s_ec_url_buf[i];
        uint8_t s[0x100];
        memset(s, 0, sizeof(s));
        size_t len = strlen(s_ec_url[i]);
        if (len > sizeof(s) - 5) len = sizeof(s) - 5;
        memcpy(s, s_ec_url[i], len);
        uint32_t n = ((uint32_t) len + 4u) & ~3u; // string, NUL and zero bytes to the next word
        uint8_t back[0x100];
        memset(back, 0xff, sizeof(back));
        bool ok = iosu_write(addr, s, n) && iosu_read(addr, back, n) && memcmp(back, s, len + 1) == 0;
        buf[i] = addr;
        diag("nus-system: ec %s buf%d at %08x ok=%d", tag, i, (unsigned) addr, ok ? 1 : 0);
        if (!ok) all = false;
    }
    for (int i = 0; i < 8; i++) {
        uint32_t addr = ec + 0x970u + 4u * (uint32_t) i, back = 0, val = buf[s_ec_url_ptr[i]];
        bool ok = iosu_write(addr, (const uint8_t *) &val, 4) && iosu_read(addr, (uint8_t *) &back, 4) &&
                  back == val;
        if (!ok) {
            diag("nus-system: ec %s ptr%d at %08x: %08x->%08x ok=0", tag, i, (unsigned) addr, (unsigned) val,
                 (unsigned) back);
            all = false;
        }
    }
    diag("nus-system: ec %s ptrs %08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x ok=%d", tag, (unsigned) buf[0],
         (unsigned) buf[1], (unsigned) buf[2], (unsigned) buf[3], (unsigned) buf[4], (unsigned) buf[4],
         (unsigned) buf[5], (unsigned) buf[5], all ? 1 : 0);
    diag("nus-system: ec %s host %s", tag, EC_CCS_PREFIX);
    return all;
}

static bool ec_point_urls_to_nintendo(SdSession *sd) {
    uint32_t ec  = ec_obj();
    uint32_t en  = ec_obj_nup();
    bool sane    = en != 0 && en != ec && ec_sane(en);
    if (!ec && !sane) {
        uint32_t raw = 0;
        bool rok     = iosu_read(0xE23086A4u, (uint8_t *) &raw, 4);
        diag("nus-system: ec url: no usable EC object (0xE23086A4 read=%d value=%08x, nup %08x)", rok ? 1 : 0,
             (unsigned) raw, (unsigned) en);
        diag_flush(sd);
        return false;
    }
    bool all = true;
    if (ec) all = ec_point_at(ec, "url", sd);
    if (sane) all = ec_point_at(en, "urln", sd) && all;
    diag_flush(sd);
    return all;
}

// ---------------------------------------------------------------------------
// Handoff
// ---------------------------------------------------------------------------
NusSystemOutcome nus_system_handoff(uint64_t tid, uint16_t version, uint8_t title_type, bool to_usb,
                                    const uint8_t *tik, uint32_t tik_size, bool is_public, SdSession *sd) {
    NusSystemOutcome out;
    memset(&out, 0, sizeof(out));
    char tid_s[17];
    nus_format_tid(tid, tid_s);
    diag("nus-system: %s v%u type=%u usb=%d ticket=%s len=%u", tid_s, (unsigned) version, (unsigned) title_type,
         to_usb ? 1 : 0, is_public ? "public" : "fake", (unsigned) tik_size);

    // Run 20 diagnostic (the USB refusal for a missing drive is in job_system(), before the
    // ticket fetch): log what the filesystem says about both target storages.
    uint64_t mlcFree = 0, usbFree = 0;
    bool mlcOk = nus_free_space(false, &mlcFree);
    bool usbOk = nus_free_space(true, &usbFree);
    diag("nus-system: target storage: mlc query=%d free=%llu, usb query=%d free=%llu", mlcOk ? 1 : 0,
         (unsigned long long) mlcFree, usbOk ? 1 : 0, (unsigned long long) usbFree);
    diag_flush(sd);

    // 0. Mount the SLC ticket store (NUSspli initFS()). Mocha_MountFSEx() adds the devoptab
    //    "wiueshop_slc:/". Console run 10: a second handoff in the same eShop session failed here
    //    with "SLC mount failed: MOCHA_RESULT_ALREADY_EXISTS (-4)". Mocha_UnmountFS() does not
    //    free "/vol/slc" (FSAMount of the same path answers 0xFFFCFFEA again), so the mount is
    //    made once and kept for the rest of the eShop process: the devoptab and the FSA client
    //    of the first mount stay valid, and ALREADY_EXISTS then means the store is up already
    //    (Mocha frees only the new entry it tried to mount). Only the /dev/mocha handle is
    //    closed on every exit (MochaHold): libmocha keeps its state in this plugin's shared
    //    memory, so the Menu and the next eShop session must find it closed. Closing the handle
    //    does not touch the mount.
    MochaUtilsStatus ms = Mocha_InitLibrary();
    if (ms != MOCHA_RESULT_SUCCESS) {
        char m[96];
        snprintf(m, sizeof(m), "Mocha unavailable: %s (%d)", Mocha_GetStatusStr(ms), (int) ms);
        set_out(out, "sys-slc", m);
        return out;
    }
    struct MochaHold {
        ~MochaHold() { Mocha_DeInitLibrary(); }
    } mochaHold;
    ms = Mocha_MountFSEx(TICKET_VIRT, "/dev/slc01", TICKET_MOUNT, FSA_MOUNT_FLAG_LOCAL_MOUNT, nullptr, 0);
    if (ms == MOCHA_RESULT_ALREADY_EXISTS) {
        diag("nus-system: SLC store already mounted, using it");
    } else if (ms != MOCHA_RESULT_SUCCESS) {
        char m[96];
        snprintf(m, sizeof(m), "SLC mount failed: %s (%d)", Mocha_GetStatusStr(ms), (int) ms);
        set_out(out, "sys-slc", m);
        return out;
    }

    // 1. Ticket: never touch one that is there already (it may be the one the console was sold
    //    with). Otherwise append the ticket to the bucket and verify the console finds it.
    bool bucketOk = false;
    bool have     = has_ticket(tid, &bucketOk);
    diag("nus-system: ticket bucket %s, ticket %s", bucketOk ? "ok" : "open failed", have ? "present" : "absent");
    if (!bucketOk) {
        set_out(out, "sys-slc", "ticket bucket /sys/rights/ticket/apps is not readable");
        return out;
    }
    if (have) {
        out.already_ticket = true;
    } else {
        if (!tik || tik_size == 0) {
            set_out(out, "sys-ticket", "no ticket to plant");
            return out;
        }
        char path[256], bkName[32];
        ticket_path(tid, path, sizeof(path), bkName, sizeof(bkName));
        uint32_t existingSize = 0;
        bool existed = false, isDir = false;
        int st = slc_stat_ex(path, &existingSize, &isDir);
        if (st < 0) {
            int se = errno;
            char m[96];
            snprintf(m, sizeof(m), "the ticket file could not be checked (errno %d)", se);
            diag("nus-system: stat %s failed: errno %d", path, se);
            set_out(out, "sys-slc", m);
            return out;
        }
        existed = (st == 1);
        diag("nus-system: ticket file %s %s", path, existed ? "present" : "absent");
        if (existed && isDir) {
            set_out(out, "sys-slc", "ticket path is a directory");
            return out;
        }
        bool madeDir = false;
        if (!existed && !slc_ensure_parent(path, &madeDir)) {
            set_out(out, "sys-plant", "the ticket folder could not be created");
            return out;
        }
        uint8_t *existing = nullptr;
        uint32_t existingLen = 0;
        if (existed) {
            if (!slc_read(path, &existing, &existingLen)) {
                set_out(out, "sys-plant", "existing ticket file could not be read; left unchanged");
                return out;
            }
            char rel[96];
            snprintf(rel, sizeof(rel), TICKET_BACKUP "/%s", bkName);
            if (!sd || !sd->open || !sd_write_backup(*sd, rel, existing, existingLen)) {
                free(existing);
                set_out(out, "sd", "could not write the ticket backup to the SD card");
                return out;
            }
        }
        // Append only: the tickets already in the file keep their bytes.
        bool wrote = slc_write(path, tik, tik_size, true);
        bool took  = false;
        if (wrote) {
            bool ok2 = false;
            took     = has_ticket(tid, &ok2) && ok2;
        }
        if (!wrote || !took) {
            // Put the file back the way it was (NUSspli restoreBucket()). A new folder goes away
            // again when it is empty; a ticket file that was never made needs no restore.
            const char *how = "restore FAILED";
            if (existed) {
                if (slc_write(path, existing, existingLen, false)) how = "ticket file restored";
            } else {
                int chk = slc_stat_ex(path, nullptr, nullptr);
                if (chk == 0) {
                    how = "no ticket file left";
                } else if (chk > 0) {
                    errno = 0;
                    if (remove(path) == 0 && slc_stat_ex(path, nullptr, nullptr) != 1) how = "new ticket file removed";
                    else diag("nus-system: remove %s failed: errno %d", path, errno);
                } else {
                    diag("nus-system: stat %s failed: errno %d", path, errno);
                }
            }
            if (madeDir) {
                char dir[256];
                if (bucket_parent(path, dir, sizeof(dir))) {
                    if (rmdir(dir) == 0) diag("nus-system: removed new folder %s", dir);
                    else diag("nus-system: rmdir %s failed: errno %d", dir, errno);
                }
            }
            char m[96];
            snprintf(m, sizeof(m), "%s; %s", !wrote ? "append failed" : "ticket did not take", how);
            diag("nus-system: %s", m);
            free(existing);
            set_out(out, "sys-plant", m);
            return out;
        }
        free(existing);
        out.fake_ticket = !is_public;
        diag("nus-system: %s ticket planted", out.fake_ticket ? "fake" : "public");
    }

    // 2. Register the task with the Download Management. First put Nintendo's hosts back if
    //    Inkay redirected them: the dead icon hosts fail the icon fetch (105-1017) and the dead
    //    shop hosts are no use to NIM's EC client or its content downloads. The same repair
    //    runs at Wii U Menu start, at the eShop's first socket_lib_init and when the eShop opens
    //    (nus_system_early_host_fix()); this call covers a slot that changed since, and logs
    //    "already Nintendo" when an early repair did the work.
    char iconDetail[128] = "", shopDetail[150] = "";
    int iconFixed = 0, iconNintendo = 0, iconUnknown = 0;
    nim_icon_host_fix(&iconFixed, &iconNintendo, &iconUnknown, iconDetail, sizeof(iconDetail));
    diag("nus-system: icon host: %d repaired, %d already Nintendo, %d unknown", iconFixed, iconNintendo, iconUnknown);
    int shopFixed = 0, shopNintendo = 0, shopUnknown = 0;
    nim_shop_host_fix(&shopFixed, &shopNintendo, &shopUnknown, shopDetail, sizeof(shopDetail));
    diag("nus-system: shop host: %d repaired, %d already Nintendo, %d unknown", shopFixed, shopNintendo, shopUnknown);

    NimApi api;
    char missing[96] = "";
    if (!nim_resolve(api, true, missing, sizeof(missing))) { // run 27: with the task list calls
        char m[96];
        snprintf(m, sizeof(m), "nn_nim: %s", missing);
        set_out(out, "sys-nim", m);
        return out;
    }
    struct NimHold {
        OSDynLoad_Module mod;
        ~NimHold() {
            if (mod) OSDynLoad_Release(mod);
        }
    } hold = {api.mod};

    // Diagnostic (ini iosu_syslog=1): start the Mocha TCP syslog server in the MCP if it is not
    // running yet (a PC on the local network sends the beacon; see nus_system_syslog_start()).
    // Mocha is held here (mochaHold), so call the library function directly.
    if (g_cfg.logging && g_cfg.iosu_syslog) {
        diag("nus-system: IOSU syslog over TCP -> %d", (int) Mocha_StartTCPSyslogLogging(false, 0));
        diag_flush(sd);
    }
    NNResult res = api.init();
    diag("nus-system: nn_nim Initialize -> %#010x", (unsigned) res.value);
    diag_flush(sd);
    if (NNResult_IsFailure(res)) {
        // No Finalize here: the PR leaves nn_nim alone when Initialize itself failed, and the
        // eShop applet may own the library already.
        char m[96];
        snprintf(m, sizeof(m), "nn_nim Initialize failed: %#010x", (unsigned) res.value);
        set_out(out, "sys-nim", m);
        return out;
    }

    NusNimConfig cfg __attribute__((aligned(0x40)));
    memset(&cfg, 0, sizeof(cfg));
    cfg.titleId       = tid;
    cfg.titleVersion  = version;
    cfg.titleType     = title_type;
    cfg.device1       = to_usb ? 2 : 1; // NIM_DEVICE_USB / NIM_DEVICE_INTERNAL
    cfg.device2       = cfg.device1;
    cfg.unknown15     = 1;
    cfg.postDownload  = 1; // NIM_POST_DOWNLOAD_INSTALL: install as soon as it is downloaded
    diag("nus-system: config tid=%016llx ver=%u type=%u dev=%u/%u", (unsigned long long) tid, (unsigned) version,
         (unsigned) title_type, (unsigned) cfg.device1, (unsigned) cfg.device2);
    diag_flush(sd);

    // Run 27: a task that is still in the list for this title makes RegisterTitlePackageTask
    // answer 105-0583 (already exists), for example a task left over from an earlier failed
    // handoff. List the tasks first and remove a same-title task; every step is logged, and a
    // failed remove does not stop the register call. The list itself is logged in every case.
    {
        NNResult lr, ir;
        uint32_t num = nim_list_infos(api, "pre", lr, ir);
        diag_flush(sd);
        if (!NNResult_IsFailure(lr) && !NNResult_IsFailure(ir)) {
            for (uint32_t i = 0; i < num; i++) {
                uint64_t ptid = 0;
                memcpy(&ptid, s_pkgInfos[i], sizeof(ptid));
                if (ptid != tid) continue;
                uint64_t packageId = s_pkgIds[i];
                diag("nus-system: pre: remove old task %016llx of this title", (unsigned long long) packageId);
                diag_flush(sd);
                NNResult ur   = api.unreg(packageId);
                bool ufailed  = NNResult_IsFailure(ur) ? true : false;
                int32_t ucode = ufailed ? nim_error_code(api, ur) : 0;
                diag("nus-system: pre: UnregisterTitlePackageTask(%016llx) -> %#010x code=%d",
                     (unsigned long long) packageId, (unsigned) ur.value, (int) ucode);
                diag_flush(sd);
            }
        }
    }

    // Runs 22-27: no result masks. Console runs 14-17 masked four result-table words in the NIM
    // image (EC 0xC0507280, BOSS record 0xE056EB80, MCP ES 0xE0573980, FS 0xE055E200) to get a
    // register call through; runs 19-21 showed the worker then had nothing to install
    // (105-3699). The route since run 22: read both EC objects (the primary one and the one the
    // nup wrappers take from *(0xE23085D0)), set the connected flag (+0x3ea = 1, +0x3eb = 0)
    // and write the eight service URL fields, so the EC commands of the register handler run
    // for real instead of stopping at the -4069 "not connected" check (105-0229).
    // Runs 24-27 pointed the URL fields at a debug server on the PC. It served one title only,
    // so NIM got a 404 for the TMD of every other title (105-0955). Run 28 points the fields at
    // Nintendo's real service URLs (ec_point_urls_to_nintendo()): the content prefix is the
    // plain-HTTP CCS URL, so NIM fetches tmd.<version>, the contents and the .h3 files from
    // Nintendo NUS itself, for every title. The diagnostic error-code labels of runs 25/26 are
    // removed again (stock NIM error codes). Run 27 also removes a same-title task before the
    // register call, lists the tasks after a failed register, and follows the task for 45 s.
    // See docs/IOSU_NIM_NOTES.md ("Run 22" to "Run 28").
    ec_probe("before", sd);
    ec_force_connected(sd);
    ec_point_urls_to_nintendo(sd);

    // No content list: a TMD content list was refused (0xC0512E80) on 5.5.5E, and no list got
    // past that check (NUSspli PR #500). Build 3b3ab7 also called GetAccountId,
    // IsECommerceInfrastructureStandbyMode and UnregisterECommerceAccount after a 105-0229
    // failure, with a second RegisterTitlePackageTask; console run 7 froze at that point (no SD
    // note, no new diag file). Those calls stay out.
    res = api.reg(&cfg, nullptr, 0);
    bool failed = NNResult_IsFailure(res) ? true : false;
    int32_t code = failed ? nim_error_code(api, res) : 0;
    diag("nus-system: RegisterTitlePackageTask -> %#010x code=%d", (unsigned) res.value, (int) code);
    diag_flush(sd);
    ec_probe("after", sd);
    // Run 27: on a failed register, list the tasks (before Finalize) to see whether a task was
    // made anyway or an old one is still there. Diagnostic only: the result does not change.
    if (failed) {
        NNResult lr, ir;
        nim_list_infos(api, "after fail", lr, ir);
        diag_flush(sd);
    }
    diag("nus-system: nn_nim Finalize ...");
    diag_flush(sd);
    api.fini();
    diag("nus-system: nn_nim Finalize done");
    diag_flush(sd);

    if (failed) {
        char note[192];
        make_note(note, sizeof(note), iconFixed, iconNintendo, iconUnknown, iconDetail);
        set_nim_failure(out, code, res, note);
        return out;
    }

    out.ok = true;
    snprintf(out.msg, sizeof(out.msg), "added to the Download Management (%s ticket)",
             out.fake_ticket ? "fake" : (out.already_ticket ? "existing" : "public"));
    return out;
}

NusSystemOutcome nus_system_remove(uint64_t tid) {
    NusSystemOutcome out;
    memset(&out, 0, sizeof(out));
    char tid_s[17];
    nus_format_tid(tid, tid_s);
    diag("nus-system: remove %s from the Download Management", tid_s);

    NimApi api;
    char missing[96] = "";
    if (!nim_resolve(api, true, missing, sizeof(missing))) {
        char m[96];
        snprintf(m, sizeof(m), "nn_nim: %s", missing);
        set_out(out, "sys-nim", m);
        return out;
    }
    struct NimHold {
        OSDynLoad_Module mod;
        ~NimHold() {
            if (mod) OSDynLoad_Release(mod);
        }
    } hold = {api.mod};

    NNResult res = api.init();
    diag("nus-system: nn_nim Initialize -> %#010x", (unsigned) res.value);
    if (NNResult_IsFailure(res)) {
        char m[96];
        snprintf(m, sizeof(m), "nn_nim Initialize failed: %#010x", (unsigned) res.value);
        set_out(out, "sys-nim", m);
        return out;
    }

    // NUSspli nimListPackages() / nimFindPackage(): the info block of a package (0x50 bytes)
    // starts with the config the task was registered with, so with its title ID. The system
    // call takes the package ID, not the title ID. Run 17: the remove of a real task stopped
    // right after Initialize; nim_list_infos() writes a diag mark before every nn::nim call, so
    // the line without a result line names the call that blocked.
    NNResult lr, ir;
    uint32_t num = nim_list_infos(api, "remove", lr, ir);
    bool found = false;
    uint64_t packageId = 0;
    if (!NNResult_IsFailure(lr) && !NNResult_IsFailure(ir)) {
        for (uint32_t i = 0; i < num; i++) {
            uint64_t ptid = 0;
            memcpy(&ptid, s_pkgInfos[i], sizeof(ptid));
            if (ptid == tid) {
                packageId = s_pkgIds[i];
                found = true;
                diag("nus-system: package of %016llx is %016llx", (unsigned long long) tid, (unsigned long long) packageId);
                break;
            }
        }
    }
    if (!found) {
        api.fini();
        set_out(out, "sys-not-in", num ? "no Download Management task for this title" : "the Download Management has no tasks");
        return out;
    }

    diag("nus-system: remove: UnregisterTitlePackageTask(%016llx) ...", (unsigned long long) packageId);
    res          = api.unreg(packageId);
    bool failed  = NNResult_IsFailure(res) ? true : false;
    int32_t code = failed ? nim_error_code(api, res) : 0;
    api.fini();
    diag("nus-system: UnregisterTitlePackageTask(%016llx) -> %#010x code=%d", (unsigned long long) packageId, (unsigned) res.value,
         (int) code);
    if (failed) {
        set_nim_failure(out, code, res);
        return out;
    }
    out.ok = true;
    snprintf(out.msg, sizeof(out.msg), "removed from the Download Management");
    return out;
}

// Reads one Download Management task, for the store's /nus/task endpoint (download status
// screens and recovery after a restart). Silent on the diag log: the front-end polls it while a
// task is active. Caller: one thread at a time, no NUS job running (nus_job_busy()).
NusTaskInfo nus_system_task_query(uint64_t tid) {
    NusTaskInfo out;
    memset(&out, 0, sizeof(out));
    NimApi api;
    char missing[96] = "";
    if (!nim_resolve(api, true, missing, sizeof(missing))) {
        snprintf(out.err, sizeof(out.err), "sys-nim");
        snprintf(out.msg, sizeof(out.msg), "nn_nim: %s", missing);
        return out;
    }
    struct NimHold {
        OSDynLoad_Module mod;
        ~NimHold() {
            if (mod) OSDynLoad_Release(mod);
        }
    } hold = {api.mod};
    NNResult res = api.init();
    if (NNResult_IsFailure(res)) {
        snprintf(out.err, sizeof(out.err), "sys-nim");
        snprintf(out.msg, sizeof(out.msg), "nn_nim Initialize failed: %#010x", (unsigned) res.value);
        return out;
    }
    NNResult lr, ir;
    uint32_t num = nim_list_infos(api, "query", lr, ir, false);
    out.ok      = !NNResult_IsFailure(lr) && !NNResult_IsFailure(ir);
    if (out.ok) {
        for (uint32_t i = 0; i < num && i < 16; i++) {
            uint64_t ptid = 0;
            memcpy(&ptid, s_pkgInfos[i], sizeof(ptid));
            if (ptid != tid) continue;
            uint32_t ver = 0, e0 = 0, e1 = 0;
            memcpy(&ver, s_pkgInfos[i] + 0x08, 4);
            memcpy(&out.total, s_pkgInfos[i] + 0x18, 8);
            memcpy(&out.done, s_pkgInfos[i] + 0x20, 8);
            memcpy(&e0, s_pkgInfos[i] + 0x40, 4);
            memcpy(&e1, s_pkgInfos[i] + 0x44, 4);
            out.found   = true;
            out.version = (uint16_t) ver;
            out.state   = s_pkgInfos[i][0x48];
            if ((e0 || e1) && api.errCode) out.code = api.errCode(s_pkgInfos[i] + 0x40);
            break;
        }
    } else {
        snprintf(out.err, sizeof(out.err), "sys-nim");
        snprintf(out.msg, sizeof(out.msg), "GetTitlePackageInfos list=%#010x infos=%#010x", (unsigned) lr.value,
                 (unsigned) ir.value);
    }
    api.fini();
    return out;
}

// Diagnostic after a successful handoff (run 18, extended in run 19 and 27): opens nn::nim,
// lists the title package tasks and writes one diag line per 0x50-byte TitlePackageInfo
// (nim_diag_info(): config, state, error, sizes), then follows the task state for up to 45 s
// (nim_follow_task()).
// It also copies the diag text to wiiu/wiiu-eshop/wiiu-eshop-diag.txt and
// wiiu/wiiu-eshop/wiiu-eshop-diag-job.txt (when logging is on). A failed
// step is one diag line; if an nn::nim call blocks, the last "task report: ..." line on the
// card names it.
void nus_system_task_report(SdSession *sd) {
    diag("nus-system: task report: start");
    if (sd && sd->open) {
        diag_snapshot(*sd);
        diag_snapshot_to(*sd, WIIUESHOP_DIAG_JOB_SD_REL);
    }
    NimApi api;
    char missing[96] = "";
    if (!nim_resolve(api, true, missing, sizeof(missing))) {
        diag("nus-system: task report: nn_nim: %s", missing);
        return;
    }
    struct NimHold {
        OSDynLoad_Module mod;
        ~NimHold() {
            if (mod) OSDynLoad_Release(mod);
        }
    } hold = {api.mod};
    diag("nus-system: task report: nn_nim Initialize ...");
    NNResult res = api.init();
    diag("nus-system: task report: Initialize -> %#010x", (unsigned) res.value);
    if (NNResult_IsFailure(res)) return;
    NNResult lr, ir;
    uint32_t num = nim_list_infos(api, "task report", lr, ir);
    diag_flush_job(sd); // the task line in both SD copies before the follow starts
    if (!NNResult_IsFailure(lr) && !NNResult_IsFailure(ir) && num > 0) nim_follow_task(api, sd, num);
    api.fini();
    diag("nus-system: task report: done");
    if (sd && sd->open) {
        diag_snapshot(*sd);
        diag_snapshot_to(*sd, WIIUESHOP_DIAG_JOB_SD_REL);
    }
}
