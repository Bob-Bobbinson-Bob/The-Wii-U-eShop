#pragma once
#include <cstdint>

typedef int64_t OSTime;
typedef int64_t OSTick;

typedef struct OSCalendarTime {
    int32_t tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday;
    int32_t tm_msec, tm_usec;
} OSCalendarTime;

OSTime OSGetTime(void);
OSTime OSGetSystemTime(void);
OSTick OSGetTick(void);
OSTick OSGetSystemTick(void);
void OSTicksToCalendarTime(OSTime ticks, OSCalendarTime *out);
int32_t OSTicksToMilliseconds(int64_t ticks);
int64_t OSSleepTicks(int64_t ticks);
int64_t OSSecondsToTicks(int64_t s);
int64_t OSMillisecondsToTicks(int64_t ms);
