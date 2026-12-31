/* The OS calls the game and MusyX use, declared by this port. */
#ifndef XD_DOLPHIN_OS_H
#define XD_DOLPHIN_OS_H
#include <stdio.h>
#include <dolphin/types.h>
/* Game files count on this header to bring the graphics structures along. */
#if __has_include(<dolphin/gx/GXStruct.h>)
#include <dolphin/gx/GXStruct.h>
#endif
#include <dolphin/os/OSCache.h>
#include <dolphin/os/OSThread.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef s64 OSTime;
typedef u32 OSTick;

/* The console's clock ticks 40.5 times a microsecond. The names are the ones the
 * game uses. They keep the type of their argument, as unsigned numbers. */
#define OS_BUS_CLOCK 162000000u
#define OS_CORE_CLOCK 486000000u
#define OS_TIMER_CLOCK 40500000u
#define XD_TICKS_PER_MS 40500u
#define OSSecondsToTicks(s) ((s) * OS_TIMER_CLOCK)
#define OSMillisecondsToTicks(ms) ((ms) * XD_TICKS_PER_MS)
#define OSMicrosecondsToTicks(us) ((us) * 81u / 2u)
#define OSTicksToSeconds(t) ((t) / OS_TIMER_CLOCK)
#define OSTicksToMilliseconds(t) ((t) / XD_TICKS_PER_MS)
#define OSTicksToMicroseconds(t) ((t) * 2u / 81u)

/* Heap arena */
void* OSGetArenaLo(void);
void* OSGetArenaHi(void);
void OSSetArenaLo(void* lo);
void OSSetArenaHi(void* hi);
u32 OSGetPhysicalMemSize(void);
u32 OSGetConsoleSimulatedMemSize(void);

/* The GameCube has a cached and an uncached view of memory; here they are one. */
#define OSRoundUp32B(x) (((uintptr_t)(x) + 31) & ~(uintptr_t)31)
#define OSRoundDown32B(x) ((uintptr_t)(x) & ~(uintptr_t)31)
#define OSCachedToUncached(p) ((void*)(p))
#define OSUncachedToCached(p) ((void*)(p))
/* What the sound library hands to ARAM transfers: just the address again. */
#define OSCachedToPhysical(p) ((uintptr_t)(p))
#define OSPhysicalToCached(a) ((void*)(uintptr_t)(a))

/* Interrupts */
BOOL OSDisableInterrupts(void);
BOOL OSEnableInterrupts(void);
BOOL OSRestoreInterrupts(BOOL level);

/* Time */
typedef struct OSCalendarTime {
    int sec, min, hour, mday, mon, year, wday, yday, msec, usec;
} OSCalendarTime;
OSTime OSGetTime(void);
OSTick OSGetTick(void);
void OSTicksToCalendarTime(OSTime ticks, OSCalendarTime* td);
OSTime OSCalendarTimeToTicks(OSCalendarTime* td);

/* Alarms */
typedef struct OSAlarm OSAlarm;
typedef void (*OSAlarmHandler)(OSAlarm* alarm, OSContext* context);
struct OSAlarm {
    OSAlarmHandler handler;
    OSAlarm* next;
    OSTime fire;
    OSTime period;
    OSTime start;
    u32 tag;
    u32 armed;
};
void OSCreateAlarm(OSAlarm* alarm);
void OSSetAlarm(OSAlarm* alarm, OSTime tick, OSAlarmHandler handler);
void OSSetAbsAlarm(OSAlarm* alarm, OSTime time, OSAlarmHandler handler);
void OSSetPeriodicAlarm(OSAlarm* alarm, OSTime start, OSTime period, OSAlarmHandler handler);
void OSCancelAlarm(OSAlarm* alarm);

/* Text output and errors */
void OSReport(const char* msg, ...);
void OSVReport(const char* msg, va_list list);
void OSPanic(const char* file, int line, const char* msg, ...) __attribute__((noreturn));
typedef u16 OSError;
typedef void (*OSErrorHandler)(OSError error, OSContext* context, ...);
OSErrorHandler OSSetErrorHandler(OSError error, OSErrorHandler handler);

/* Float exceptions the game would like to have; kept, never used. */
extern s32 __OSFpscrEnableBits;
/* Set up the console's fast float-to-short registers. The portable code
 * converts in plain C, so there is nothing to set. */
static inline void OSInitFastCast(void) {}

/* Console settings and reset */
u32 OSGetSoundMode(void);
void OSSetSoundMode(u32 mode);
u32 OSGetProgressiveMode(void);
void OSSetProgressiveMode(u32 on);
u32 OSGetResetCode(void);
BOOL OSGetResetButtonState(void);
void OSResetSystem(int reset, u32 resetCode, BOOL forceMenu);

/* Relocatable modules */
BOOL OSLinkFixed(void* module, void* bss);
BOOL OSUnlink(void* module);

#ifdef __cplusplus
}
#endif
#endif
