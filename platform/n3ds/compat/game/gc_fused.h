/*
 * Decides, for each of the game's source files, how its fused multiply-adds are done.
 *
 * The GameCube works out a * b + c with one rounding. The decompilation marks each place
 * with a macro from a header of this name. Put platform/n3ds/compat in front of the game's
 * include folder and this file is read instead. It holds none of the game's header: in the
 * exact modes it reads the one in your own checkout, after putting our arithmetic under it.
 *
 *   XD_FUSED_EXACT  The game's header as it is. For single precision it already works on the
 *                   ARM11: the product of two singles is exact in a double. For doubles it
 *                   asks the compiler for a fused operation, which this processor lacks and
 *                   a C library may only imitate, so xd_fma64() answers instead.
 *                   With XD_FUSED_PLAIN_DOUBLE=1 a plain a * b + c answers for doubles. The
 *                   policy sets it for the eight files that fuse doubles, because at each of
 *                   those 23 places the bits come out the same: 21 are square roots
 *                   (tests/math/test_sqrt.c) and in 2 the product is exact
 *                   (tests/math/test_fused.cpp).
 *   XD_FUSED_FAST   Ordinary arithmetic. The product is rounded first.
 *
 * XD_FUSED_MODE is set on the compiler's command line, file by file, by
 * tools/fused_policy.py. With nothing set a file is exact.
 */
#ifndef XD_N3DS_GC_FUSED_H
#define XD_N3DS_GC_FUSED_H

#include "xd_fused.h"

#define XD_FUSED_EXACT 1
#define XD_FUSED_FAST  2

#ifndef XD_FUSED_MODE
#define XD_FUSED_MODE XD_FUSED_EXACT
#endif
#ifndef XD_FUSED_PLAIN_DOUBLE
#define XD_FUSED_PLAIN_DOUBLE 0
#endif

#if XD_FUSED_MODE == XD_FUSED_EXACT

#if XD_FUSED_PLAIN_DOUBLE
#define __builtin_fma(a, b, c) ((a) * (b) + (c))
#else
#define __builtin_fma(a, b, c) xd_fma64((a), (b), (c))
#endif
#include_next "game/gc_fused.h"
#undef __builtin_fma

#elif XD_FUSED_MODE == XD_FUSED_FAST

/* The seven names the game uses, each as the plain sum it stands for. */
#define GC_FUSED(a, b)        ((a) * (b))
#define GC_MADD(a, b, c)      (GC_FUSED(a, b) + (c))
#define GC_MADDR(c, a, b)     ((c) + GC_FUSED(a, b))
#define GC_MSUB(a, b, c)      (GC_FUSED(a, b) - (c))
#define GC_MSUBR(c, a, b)     ((c) - GC_FUSED(a, b))
#define GC_MADD_TO(x, a, b)   ((x) += GC_FUSED(a, b))
#define GC_MSUB_FROM(x, a, b) ((x) -= GC_FUSED(a, b))

#else
#error "XD_FUSED_MODE must be XD_FUSED_EXACT or XD_FUSED_FAST"
#endif

#endif
