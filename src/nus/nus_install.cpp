/*
 * Derived from NUSspli (https://github.com/V10lator/NUSspli), GPLv3.
 * Copyright (c) 2019-2020 Pokes303, 2020-2024 V10lator.
 * This file is part of The Wii U eShop, distributed under the GNU GPLv3.
 */
#include "nus_install.h"

#include "sdfs.h"

#include <coreinit/filesystem.h>
#include <coreinit/mcp.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <mocha/mocha.h>

#include <cstdio>
#include <cstring>

// NUSspli installs from a folder holding title.tmd/title.tik/title.cert and the contents.
// The Wii U eShop stages on the SD card; IOSU reads it through /vol/external01, and when that volume
// is not visible to MCP the SD is mounted a second time under a Mocha name (the same trick
// The Wii U eShop already uses when it installs through MCP).
#define NUS_MOUNT_NAME "wiueshop_nus"
#define NUS_MOUNT_VOL  "/vol/wiueshop_nus"

static int mcp_open() { return MCP_Open(); }

bool nus_title_installed(uint64_t tid, uint16_t *version, char *device, int device_size) {
    int h = mcp_open();
    if (h < 0) return false;
    MCPTitleListType ti __attribute__((aligned(0x40)));
    memset(&ti, 0, sizeof(ti));
    MCPError r = MCP_GetTitleInfo(h, tid, &ti);
    MCP_Close(h);
    if (r != 0) return false;
    if (version) *version = ti.titleVersion;
    if (device && device_size > 0) {
        char dev[11];
        memcpy(dev, ti.indexedDevice, 10);
        dev[10] = '\0';
        snprintf(device, device_size, "%s", dev);
    }
    return true;
}

bool nus_uninstall_title(uint64_t tid, bool *removed, char *msg, int msg_size) {
    if (removed) *removed = false;
    int h = mcp_open();
    if (h < 0) {
        if (msg) snprintf(msg, msg_size, "MCP_Open failed: %d", h);
        return false;
    }
    MCPTitleListType ti __attribute__((aligned(0x40)));
    memset(&ti, 0, sizeof(ti));
    if (MCP_GetTitleInfo(h, tid, &ti) != 0) {
        MCP_Close(h);
        return true; // nothing installed: nothing to remove
    }

    // NUSspli deinstaller.c uninstalls through MCP; wut exposes this as
    // MCP_UninstallTitleAsync (the source was written against a newer name).
    MCPInstallTitleInfo info __attribute__((aligned(0x40)));
    memset(&info, 0, sizeof(info));
    MCPError err = MCP_UninstallTitleAsync(h, ti.path, &info);
    if (err != 0) {
        if (msg) snprintf(msg, msg_size, "MCP_UninstallTitleAsync: %#010x", (unsigned) err);
        MCP_Close(h);
        return false;
    }

    // Wait for MCP. The progress struct is the one MCP_InstallGetProgress reports through.
    bool started = false;
    MCPInstallProgress prog __attribute__((aligned(0x40)));
    for (int waited = 0; waited < 120000; waited += 250) {
        OSSleepTicks(OSMillisecondsToTicks(250));
        memset(&prog, 0, sizeof(prog));
        if (MCP_InstallGetProgress(h, &prog) < 0) break;
        if (prog.inProgress) {
            started = true;
        } else if (started || waited > 4000) {
            break;
        }
    }

    MCPTitleListType after __attribute__((aligned(0x40)));
    memset(&after, 0, sizeof(after));
    bool gone = MCP_GetTitleInfo(h, tid, &after) != 0;
    MCP_Close(h);
    if (removed) *removed = gone;
    if (!gone && msg) snprintf(msg, msg_size, "title %016llx still installed", (unsigned long long) tid);
    return gone;
}

bool nus_free_space(bool usb, uint64_t *bytes) {
    if (!bytes) return false;
    *bytes   = 0;
    SdSession sd;
    if (!sd_begin(sd)) return false;
    sd_unlock(sd); // /vol/storage_mlc01 and /vol/storage_usb01 are not ours
    const char *vol = usb ? "/vol/storage_usb01" : "/vol/storage_mlc01";
    uint64_t n = 0;
    FSStatus st = FSGetFreeSpaceSize(&sd.cli, &sd.blk, vol, &n, FS_ERROR_FLAG_ALL);
    sd_end(sd);
    // Never answer a USB question with MLC numbers: a failed query means "unknown", and the
    // caller then lets MCP refuse a too-large install instead of checking the wrong device.
    if (st != FS_STATUS_OK) return false;
    *bytes = n;
    return true;
}

// NUSspli's error texts for the MCP results it classifies (installer.c).
static const char *mcp_hint(uint32_t err) {
    switch (err) {
        case 0xFFFCFFE9:
            return "Install the main game to the same storage medium first, and check the USB drive";
        case 0xFFFBF446:
        case 0xFFFBF43F:
            return "Possible missing or bad title.tik file";
        case 0xFFFBF440:
            return "Missing title.cert file";
        case 0xFFFBF441:
            return "Possible incorrect console for DLC title.tik file";
        case 0xFFFBF442:
            return "Invalid title.cert file";
        case 0xFFFCFFE4:
            return "Not enough free space on the target device";
        case 0xFFFFF825:
        case 0xFFFFF82E:
            return "Files might be corrupt or the storage medium is bad: redownload or replace it";
        default:
            if ((err & 0xFFFF0000) == 0xFFFB0000) return "Files might be corrupt (or a USB failure)";
            return "Unknown MCP error";
    }
}

static const char *mcp_code(uint32_t err) {
    switch (err) {
        case 0xFFFCFFE9: return "deps";
        case 0xFFFBF446:
        case 0xFFFBF43F: return "ticket";
        case 0xFFFBF440: return "cert";
        case 0xFFFBF441: return "ticket-console";
        case 0xFFFBF442: return "cert-invalid";
        case 0xFFFCFFE4: return "space";
        case 0xFFFFF825:
        case 0xFFFFF82E: return "corrupt";
        default: return (err & 0xFFFF0000) == 0xFFFB0000 ? "corrupt" : "mcp";
    }
}

int nus_install_title(const char *rel_dir, uint64_t tid, bool to_usb, NusInstallProgressFn progress, void *ctx,
                      NusInstallKeepGoing keep, char *err, int err_size, char *msg, int msg_size) {
    if (err && err_size > 0) err[0] = '\0';
    if (msg && msg_size > 0) msg[0] = '\0';

    int h = mcp_open();
    if (h < 0) {
        if (err) snprintf(err, err_size, "mcp");
        if (msg) snprintf(msg, msg_size, "MCP_Open failed: %d", h);
        return -1;
    }

    // A reinstall/update replaces the title that is there (NUSspli install() does the same).
    MCPTitleListType existing __attribute__((aligned(0x40)));
    memset(&existing, 0, sizeof(existing));
    if (MCP_GetTitleInfo(h, tid, &existing) == 0) {
        MCP_Close(h);
        bool removed = false;
        char umsg[96] = "";
        nus_uninstall_title(tid, &removed, umsg, sizeof(umsg));
        if (!removed) {
            if (err) snprintf(err, err_size, "uninstall");
            if (msg) snprintf(msg, msg_size, "could not replace the installed copy: %s", umsg);
            return -2;
        }
        h = mcp_open();
        if (h < 0) {
            if (err) snprintf(err, err_size, "mcp");
            return -1;
        }
    }

    MCPInstallTarget target = to_usb ? MCP_INSTALL_TARGET_USB : MCP_INSTALL_TARGET_MLC;
    MCPError r = MCP_InstallSetTargetDevice(h, target);
    if (r == 0 && to_usb) r = MCP_InstallSetTargetUsb(h, 1);
    if (r != 0) {
        MCP_Close(h);
        if (err) snprintf(err, err_size, to_usb ? "usb" : "nand");
        if (msg) snprintf(msg, msg_size, "MCP_InstallSetTargetDevice: %#010x", (unsigned) r);
        return -3;
    }

    // The staging folder as IOSU sees it.
    char path[128];
    snprintf(path, sizeof(path), "/vol/external01/%s", rel_dir);
    MCPInstallInfo info __attribute__((aligned(0x40)));
    memset(&info, 0, sizeof(info));
    MCPInstallTitleInfo ti __attribute__((aligned(0x40)));
    memset(&ti, 0, sizeof(ti));

    r = MCP_InstallGetInfo(h, path, &info);
    bool mounted = false, mochaInit = false;
    if (r != 0) {
        if (Mocha_InitLibrary() == MOCHA_RESULT_SUCCESS) {
            mochaInit = true;
            if (Mocha_MountFS(NUS_MOUNT_NAME, "/dev/sdcard01", NUS_MOUNT_VOL) == MOCHA_RESULT_SUCCESS) {
                mounted = true;
                snprintf(path, sizeof(path), NUS_MOUNT_VOL "/%s", rel_dir);
                r = MCP_InstallGetInfo(h, path, &info);
            }
        }
        if (r != 0) {
            if (mounted) Mocha_UnmountFS(NUS_MOUNT_NAME);
            if (mochaInit) Mocha_DeInitLibrary(); // also when MountFS failed
            MCP_Close(h);
            if (err) snprintf(err, err_size, "info");
            if (msg) snprintf(msg, msg_size, "MCP_InstallGetInfo(%s): %#010x", path, (unsigned) r);
            return -4;
        }
    }

    r = MCP_InstallTitleAsync(h, path, &ti);
    if (r != 0) {
        if (mounted) Mocha_UnmountFS(NUS_MOUNT_NAME);
        if (mochaInit) Mocha_DeInitLibrary();
        MCP_Close(h);
        if (err) snprintf(err, err_size, "install");
        if (msg) snprintf(msg, msg_size, "MCP_InstallTitleAsync: %#010x", (unsigned) r);
        return -5;
    }

    // Wait for MCP. It may take a moment before it reports that it started.
    bool started = false;
    MCPInstallProgress prog __attribute__((aligned(0x40)));
    for (int waited = 0;; waited += 250) {
        if (keep && !keep(ctx)) break; // the caller closed the shop: leave MCP alone
        OSSleepTicks(OSMillisecondsToTicks(250));
        memset(&prog, 0, sizeof(prog));
        if (MCP_InstallGetProgress(h, &prog) < 0) break;
        if (prog.inProgress) {
            started = true;
            if (progress) progress(ctx, NusInstallProgress{prog.sizeProgress, prog.sizeTotal});
        } else if (started || waited > 5000) {
            break;
        }
        if (waited > 30 * 60 * 1000) break; // 30 min: give up waiting for MCP
    }

    // Installed = MCP knows the title now (NUSspli checks the same way).
    MCPTitleListType after __attribute__((aligned(0x40)));
    memset(&after, 0, sizeof(after));
    bool ok = MCP_GetTitleInfo(h, tid, &after) == 0;
    MCP_Close(h);
    if (mounted) Mocha_UnmountFS(NUS_MOUNT_NAME);
    if (mochaInit) Mocha_DeInitLibrary();
    if (!ok) {
        if (err) snprintf(err, err_size, "not-installed");
        if (msg) snprintf(msg, msg_size, "MCP did not report %016llx as installed", (unsigned long long) tid);
        return -6;
    }
    return 0;
}
