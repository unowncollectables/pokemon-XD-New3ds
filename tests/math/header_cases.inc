/* Uses every name of platform/n3ds/compat/game/gc_fused.h, in C and in C++, and compares the
 * bits with what the chosen mode promises. Built once a mode and language (check_header.sh). */
#include "game/gc_fused.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint64_t seed = 0x2545F4914F6CDD1Dull;
static double value(void) /* -1000 to 1000, all bits in use */
{
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return ((double)(seed >> 11) * 0x1p-52 - 1.0) * 1000.0;
}
static long wrong, told_apart;
static void same_f(float got, float want) { wrong += memcmp(&got, &want, sizeof got) != 0; }
static void same_d(double got, double want) { wrong += memcmp(&got, &want, sizeof got) != 0; }

/* what the mode promises for a * b + c */
static float want_f(float a, float b, float c)
{
#if XD_FUSED_MODE == XD_FUSED_FAST
    const float p = a * b;
    return p + c;
#else
    return (float)fma(a, b, c);
#endif
}
static double want_d(double a, double b, double c)
{
#if XD_FUSED_MODE == XD_FUSED_FAST || XD_FUSED_PLAIN_DOUBLE
    const double p = a * b;
    return p + c;
#else
    return fma(a, b, c);
#endif
}

int main(void)
{
    long i;
    for (i = 0; i < 2000000; i++) {
        const double a = value(), b = value(), c = i & 1 ? value() : -(a * b) * (1 + value() * 0x1p-40);
        const float fa = (float)a, fb = (float)b, fc = i & 1 ? (float)c : -(fa * fb) * (1 + (float)c * 0x1p-30f);
        const float product = fa * fb;
        float x = fc;
        double y = c;
        same_f(GC_MADD(fa, fb, fc), want_f(fa, fb, fc));
        same_f(GC_MADDR(fc, fa, fb), want_f(fa, fb, fc));
        same_f(GC_MSUB(fa, fb, fc), want_f(fa, fb, -fc));
        same_f(GC_MSUBR(fc, fa, fb), want_f(-fa, fb, fc));
        GC_MADD_TO(x, fa, fb);
        same_f(x, want_f(fa, fb, fc));
        x = fc;
        GC_MSUB_FROM(x, fa, fb);
        same_f(x, want_f(-fa, fb, fc));
        same_d(GC_MADD(a, b, c), want_d(a, b, c));
        same_d(GC_MADDR(c, a, b), want_d(a, b, c));
        same_d(GC_MSUB(a, b, c), want_d(a, b, -c));
        same_d(GC_MSUBR(c, a, b), want_d(-a, b, c));
        GC_MADD_TO(y, a, b);
        same_d(y, want_d(a, b, c));
        /* a single product added to a double: rounded to a single first, then nothing is fused */
        same_d(GC_MADD(fa, fb, c), (double)product + c);
#ifdef __cplusplus
        same_f(GC_FUSED(fa, fb) + fc, want_f(fa, fb, fc));
        same_f(fc - GC_FUSED(fa, fb), want_f(-fa, fb, fc));
        same_f(-GC_FUSED(fa, fb), -product);
        same_d(c + GC_FUSED(a, b), want_d(a, b, c));
        x = fc;
        x += GC_FUSED(fa, fb);
        same_f(x, want_f(fa, fb, fc));
#endif
        told_apart += want_d(a, b, c) != (double)(a * b) + c;
    }
    printf("%ld wrong; fused and plain doubles differed %ld times\n", wrong, told_apart);
#if XD_FUSED_MODE == XD_FUSED_EXACT && !XD_FUSED_PLAIN_DOUBLE
    if (!told_apart) wrong = 1; /* then this could not have noticed a missing fuse */
#endif
    return wrong != 0;
}
