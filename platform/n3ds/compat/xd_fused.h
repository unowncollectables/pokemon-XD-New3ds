/* Fused multiply-add for a processor without one, and the game's square root. The game's own
 * files reach this through game/gc_fused.h. */
#ifndef XD_FUSED_H
#define XD_FUSED_H
#ifdef __cplusplus
extern "C" {
#endif

/* a * b + c with one rounding, for finite inputs whose products and sums stay between 2^-900
 * and 2^900 in size (or are zero). */
double xd_fma64(double a, double b, double c);

/* The two ways to do a single-precision a * b + c. The exact one gives the console's result
 * bit for bit: the product of two singles fits a double, so only the sum is rounded. */
static inline float xd_exact_mla_f(float a, float b, float c) { return (float)((double)a * b + c); }
static inline float xd_fast_mla_f(float a, float b, float c)  { const float p = a * b; return p + c; }

/* The game carries seven private copies of one square root: the console's reciprocal
 * estimate, three Newton steps in double, then x * estimate rounded to single. As long as
 * the estimate is within 1/4096, which the console's is, the outcome equals a correctly
 * rounded square root for every normal single (tests/math/test_sqrt.c checks all 2^24 distinct
 * cases), and that is one instruction on the ARM11. Zero and
 * negative inputs return x, as the game's copies do. */
static inline float xd_sqrtf(float x)
{
    if (x > 0.0f) {
#if defined(__arm__) && defined(__VFP_FP__) && !defined(__SOFTFP__)
        float r;
        __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
        return r;
#else
        return __builtin_sqrtf(x);
#endif
    }
    return x;
}

#ifdef __cplusplus
}
#endif
#endif
