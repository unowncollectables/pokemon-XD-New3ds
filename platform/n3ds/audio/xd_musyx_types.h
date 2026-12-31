/*
 * Put this in front of every file of the game's sound library, and of xd_musyx.c, with the
 * compiler's -include switch.
 *
 * The library's own header makes u32 an unsigned long. The port's dolphin/types.h makes it
 * an unsigned int, because the game needs that. A file that sees both does not compile. The
 * two are the same size on the ARM11 and in every call between C files, so for these files
 * only, the port's names are made the library's way and its header is told it has been read.
 */
#ifndef XD_MUSYX_TYPES_H
#define XD_MUSYX_TYPES_H
#define XD_DOLPHIN_TYPES_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef signed char s8;
typedef unsigned char u8;
typedef signed short s16;
typedef unsigned short u16;
typedef signed long s32;
typedef unsigned long u32;
typedef signed long long s64;
typedef unsigned long long u64;
typedef float f32;
typedef double f64;
typedef volatile s8 vs8;
typedef volatile u8 vu8;
typedef volatile s16 vs16;
typedef volatile u16 vu16;
typedef volatile s32 vs32;
typedef volatile u32 vu32;
typedef volatile s64 vs64;
typedef volatile u64 vu64;
typedef volatile f32 vf32;
typedef volatile f64 vf64;
typedef char *Ptr;
typedef int BOOL;

_Static_assert(sizeof(u32) == 4, "this only works where a long has 32 bits");

#ifndef FALSE
#define FALSE 0
#endif
#ifndef TRUE
#define TRUE 1
#endif
#define DECL_WEAK __attribute__((weak))
#define ATTRIBUTE_ALIGN(n) __attribute__((aligned(n)))

/* The library's reverb is set up, changed and taken down on the game's thread while the sound
 * thread runs it, and has no lock of its own. So the library's three functions for that get
 * other names here, and xd_musyx.c gives the game ones that take the lock first. */
#define sndAuxCallbackPrepareReverbHI        xd_library_reverb_prepare
#define sndAuxCallbackUpdateSettingsReverbHI xd_library_reverb_update
#define sndAuxCallbackShutdownReverbHI       xd_library_reverb_shutdown
#endif
