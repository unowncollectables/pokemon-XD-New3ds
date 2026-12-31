/* Basic types for the game code on the 3DS.
 *
 * u32 is `unsigned int`, not uint32_t. On devkitARM uint32_t is `unsigned long`
 * and size_t is `unsigned int`; the game redeclares memcpy, memset and others
 * with u32 lengths, so the wrong choice here is a hard compile error in about
 * a quarter of the game's files.
 *
 * libctru has its own u32. Never include <3ds.h> and this header in one file. */
#ifndef XD_DOLPHIN_TYPES_H
#define XD_DOLPHIN_TYPES_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef signed char s8;
typedef unsigned char u8;
typedef short s16;
typedef unsigned short u16;
typedef int s32;
typedef unsigned int u32;
typedef long long s64;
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

typedef char* Ptr;
typedef int BOOL;

#ifndef FALSE
#define FALSE 0
#endif
#ifndef TRUE
#define TRUE 1
#endif

#if !defined(__cplusplus) && !defined(nullptr)
#define nullptr NULL
#endif

#define ATTRIBUTE_ALIGN(n) __attribute__((aligned(n)))
#define AT_ADDRESS(addr)
#ifndef DECL_WEAK
#define DECL_WEAK __attribute__((weak))
#endif
#ifdef __cplusplus
#define NORETURN [[noreturn]]
#else
#define NORETURN
#endif

#endif
