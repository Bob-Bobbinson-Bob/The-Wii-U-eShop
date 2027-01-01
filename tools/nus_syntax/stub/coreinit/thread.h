#pragma once
#include <cstdint>
#include <cstddef>

struct OSThread {
    uint8_t opaque[0x200];
};
typedef int (*OSThreadEntryPointFn)(int argc, const char **argv);
typedef uint32_t OSThreadAttributes;

#define OS_THREAD_ATTRIB_AFFINITY_ANY 0x2u
#define OS_THREAD_ATTRIB_DETACHED 0x8u
#define OS_THREAD_ATTRIB_AFFINITY_CPU0 0x1u

bool OSCreateThread(OSThread *t, OSThreadEntryPointFn fn, int argc, const char **argv, void *stackEnd, uint32_t stackSize,
                    int priority, OSThreadAttributes attrib);
void OSSetThreadName(OSThread *t, const char *name);
int OSResumeThread(OSThread *t);
OSThread *OSGetCurrentThread(void);
