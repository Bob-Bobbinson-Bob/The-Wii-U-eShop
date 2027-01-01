#pragma once
#include <cstdint>

typedef uint32_t MCPError;
typedef uint32_t MCPRegion;
typedef uint32_t MCPInstallTarget;
typedef uint32_t MCPAppType;

#define MCP_INSTALL_TARGET_MLC 0u
#define MCP_INSTALL_TARGET_USB 1u

struct MCPTitleListType {
    uint64_t titleId;
    uint32_t appType;
    uint16_t titleVersion;
    char indexedDevice[10];
    char path[64];
};
struct MCPInstallInfo {
    uint8_t opaque[0x40];
};
struct MCPInstallTitleInfo {
    uint8_t opaque[0x40];
};
struct MCPInstallProgress {
    uint32_t inProgress;
    uint32_t sizeTotal;
    uint32_t sizeProgress;
};
struct MCPSystemVersion {
    uint8_t opaque[0x10];
};

int MCP_Open(void);
void MCP_Close(int h);
MCPError MCP_GetTitleInfo(int h, uint64_t tid, MCPTitleListType *out);
MCPError MCP_InstallGetInfo(int h, const char *path, MCPInstallInfo *out);
MCPError MCP_InstallTitleAsync(int h, const char *path, MCPInstallTitleInfo *info);
MCPError MCP_UninstallTitleAsync(int h, const char *path, MCPInstallTitleInfo *info);
MCPError MCP_InstallGetProgress(int h, MCPInstallProgress *out);
MCPError MCP_InstallSetTargetDevice(int h, MCPInstallTarget target);
MCPError MCP_InstallSetTargetUsb(int h, int usb);
