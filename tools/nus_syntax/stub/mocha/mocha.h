#pragma once
#include <cstdint>
#include <cstddef>

typedef int32_t MochaUtilsStatus;
typedef uint32_t MochaResult;

#define MOCHA_RESULT_SUCCESS 0
#define MOCHA_RESULT_ALREADY_EXISTS (-0x04)

struct WiiUBank {
    uint8_t wiiUCommonKey[16];
    uint8_t pad[0x100];
};
struct WiiUConsoleOTP {
    uint8_t pad0[0x100];
    WiiUBank wiiUBank;
    uint8_t pad1[0x100];
};

MochaUtilsStatus Mocha_InitLibrary(void);
void Mocha_DeInitLibrary(void);
const char *Mocha_GetStatusStr(MochaUtilsStatus status);
MochaUtilsStatus Mocha_ReadOTP(WiiUConsoleOTP *out);
MochaUtilsStatus Mocha_MountFS(const char *mount, const char *device, const char *volume);
MochaUtilsStatus Mocha_MountFSEx(const char *virt, const char *dev_path, const char *mount_path, uint32_t flags, void *arg,
                               int argLen);
MochaUtilsStatus Mocha_UnmountFS(const char *mount);
MochaUtilsStatus Mocha_UnlockFSClientEx(int clientHandle);
MochaUtilsStatus Mocha_IOSUKernelRead32(uint32_t address, uint32_t *out_buffer);
MochaUtilsStatus Mocha_IOSUMemoryRead(uint32_t address, uint8_t *out_buffer, uint32_t size);
MochaUtilsStatus Mocha_IOSUKernelWrite32(uint32_t address, uint32_t value);
MochaUtilsStatus Mocha_StartTCPSyslogLogging(bool limitToIp, uint32_t ipFilter);
MochaUtilsStatus Mocha_StopTCPSyslogLogging();
#define FSA_MOUNT_FLAG_LOCAL_MOUNT 0u

struct FSClient;
MochaUtilsStatus Mocha_UnlockFSClient(FSClient *client);
