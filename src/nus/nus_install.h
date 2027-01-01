#pragma once
/**
 * Installation of a staged NUS title set through MCP.
 *
 * NUSspli src/installer.c, install(), without the screen: the same MCP sequence (remove the
 * previous copy, set the target device, MCP_InstallGetInfo, MCP_InstallTitleAsync, wait for
 * MCP_InstallGetProgress, confirm with MCP_GetTitleInfo) and the same error classification.
 */
#include "nus_types.h"

#include <cstdint>

struct NusInstallProgress {
    uint64_t got;
    uint64_t total;
};

typedef void (*NusInstallProgressFn)(void *ctx, const NusInstallProgress &p);
typedef bool (*NusInstallKeepGoing)(void *ctx);

/**
 * Installs the title staged in @p rel_dir ("install/<dir>" under the SD root, holding
 * title.tmd, title.tik, title.cert and the .app/.h3 contents).
 *
 * @param to_usb   install to the USB drive instead of the internal memory
 * @param progress called about four times a second while MCP works (may be null)
 * @param keep     called before each poll; false cancels (may be null)
 * @param err      machine readable error, e.g. "mcp", "info", "space", "ticket", "usb"
 * @param msg      human readable detail (the NUSspli error text)
 * @return 0 on success, negative on failure
 */
int nus_install_title(const char *rel_dir, uint64_t tid, bool to_usb, NusInstallProgressFn progress, void *ctx,
                      NusInstallKeepGoing keep, char *err, int err_size, char *msg, int msg_size);

/** Removes an installed title (NUSspli deinstaller.c: MCP_DeleteTitleAsync + progress). */
bool nus_uninstall_title(uint64_t tid, bool *removed, char *msg, int msg_size);

/** True when MCP reports the title as installed; fills version and device when asked. */
bool nus_title_installed(uint64_t tid, uint16_t *version, char *device, int device_size);

/** Free space of the internal memory or of the USB drive, in bytes. */
bool nus_free_space(bool usb, uint64_t *bytes);
