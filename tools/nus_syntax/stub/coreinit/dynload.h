#pragma once
// Minimal declarations of the wut dynamic loader API used by the NUS backend (host check only).
#include <cstdint>

typedef int32_t OSDynLoad_Error;
typedef void *OSDynLoad_Module;
#define OS_DYNLOAD_OK 0
#define OS_DYNLOAD_EXPORT_FUNC 1

OSDynLoad_Error OSDynLoad_Acquire(const char *name, OSDynLoad_Module *outModule);
OSDynLoad_Error OSDynLoad_FindExport(OSDynLoad_Module module, int isData, const char *name, void **address);
void OSDynLoad_Release(OSDynLoad_Module module);
