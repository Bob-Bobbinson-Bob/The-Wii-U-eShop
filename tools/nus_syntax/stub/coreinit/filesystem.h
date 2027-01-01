#pragma once
// Minimal declarations of the wut API used by the NUS backend, for a host-side syntax check
// (tools/nus_syntax/check.sh). Signatures follow wut; this is NOT a build of the plugin.
#include <cstdint>
#include <cstddef>

typedef int32_t FSStatus;
typedef int32_t FSError;
typedef uint32_t FSErrorFlag;
typedef uint32_t FSFileHandle;
typedef uint32_t FSDirectoryHandle;

#define FS_ERROR_FLAG_ALL 0u
#define FS_ERROR_OK 0
#define FS_STATUS_OK 0
#define FS_STATUS_EXISTS 1
#define FS_STAT_DIRECTORY 0x80000000u

struct FSClient {
    uint8_t opaque[0x100];
};
struct FSCmdBlock {
    uint8_t opaque[0x100];
};
struct FSStat {
    uint32_t flags;
    uint32_t attributes;
    uint32_t size;
};
struct FSDirectoryEntry {
    FSStat info;
    char name[256];
};
struct FSMountSource {
    uint8_t opaque[0x100];
};

#define FS_MOUNT_SOURCE_SD 1

FSStatus FSAddClient(FSClient *c, FSErrorFlag f);
FSStatus FSDelClient(FSClient *c, FSErrorFlag f);
void FSInitCmdBlock(FSCmdBlock *b);
FSStatus FSGetMountSource(FSClient *c, FSCmdBlock *b, int type, FSMountSource *out, FSErrorFlag f);
FSStatus FSMount(FSClient *c, FSCmdBlock *b, FSMountSource *s, char *out, int len, FSErrorFlag f);
FSStatus FSOpenFile(FSClient *c, FSCmdBlock *b, const char *path, const char *mode, FSFileHandle *h, FSErrorFlag f);
FSStatus FSCloseFile(FSClient *c, FSCmdBlock *b, FSFileHandle h, FSErrorFlag f);
FSStatus FSReadFile(FSClient *c, FSCmdBlock *b, uint8_t *buf, uint32_t size, uint32_t count, FSFileHandle h,
                    uint32_t pos, FSErrorFlag f);
FSStatus FSWriteFile(FSClient *c, FSCmdBlock *b, const uint8_t *buf, uint32_t size, uint32_t count, FSFileHandle h,
                     uint32_t pos, FSErrorFlag f);
FSStatus FSReadFileWithPos(FSClient *c, FSCmdBlock *b, uint8_t *buf, uint32_t size, uint32_t count, uint32_t pos,
                           FSFileHandle h, uint32_t unk, FSErrorFlag f);
FSStatus FSRemove(FSClient *c, FSCmdBlock *b, const char *path, FSErrorFlag f);
FSStatus FSRename(FSClient *c, FSCmdBlock *b, const char *from, const char *to, FSErrorFlag f);
FSStatus FSMakeDir(FSClient *c, FSCmdBlock *b, const char *path, FSErrorFlag f);
FSStatus FSGetStat(FSClient *c, FSCmdBlock *b, const char *path, FSStat *out, FSErrorFlag f);
FSStatus FSGetStatFile(FSClient *c, FSCmdBlock *b, FSFileHandle h, FSStat *out, FSErrorFlag f);
FSStatus FSOpenDir(FSClient *c, FSCmdBlock *b, const char *path, FSDirectoryHandle *h, FSErrorFlag f);
FSStatus FSReadDir(FSClient *c, FSCmdBlock *b, FSDirectoryHandle h, FSDirectoryEntry *e, FSErrorFlag f);
FSStatus FSCloseDir(FSClient *c, FSCmdBlock *b, FSDirectoryHandle h, FSErrorFlag f);
FSStatus FSGetFreeSpaceSize(FSClient *c, FSCmdBlock *b, const char *path, uint64_t *out, FSErrorFlag f);
