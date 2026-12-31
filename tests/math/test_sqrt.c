/* Checks xd_sqrtf()'s claim: the game's square root (reciprocal estimate, three Newton
 * steps in double, x * estimate rounded to single) equals a correctly rounded square root
 * for every normal single.
 *
 * Scaling x by 4 only moves exponents, so the 2^24 singles in [1, 4) cover all of them.
 * The estimate's table is not reproduced here. The console's estimate is within 1/4096 of
 * the true reciprocal root, so three steps are run from nine starting points spread over
 * that band, and none may miss. The last two rows start from 1/32, the looser bound the
 * architecture allows other chips: those do miss now and then, which shows that the test
 * can tell the difference. Steps are run fused, fused by xd_fma64, and plain.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "xd_fused.h"

static float newton(double x, double g, int kind)
{
    int i;
    for (i = 0; i < 3; i++) {
        double gg = g * g, r;
        if (kind == 0)      r = -fma(gg, x, -3.0);
        else if (kind == 1) r = -xd_fma64(gg, x, -3.0);
        else                { double p = gg * x; r = 3.0 - p; }
        g = 0.5 * g * r;
    }
    return (float)(x * g);
}

int main(void)
{
    static const double band[] = { -1.0/4096, -3.0/16384, -1.0/8192, -1.0/16384, 0.0,
                                   1.0/16384, 1.0/8192, 3.0/16384, 1.0/4096, -1.0/32, 1.0/32 };
    const int nband = (int)(sizeof band / sizeof band[0]);
    long bad[3][11] = {{0}}, total = 0;
    uint32_t u;
    int k, j, fail = 0;
    for (u = 0x3F800000u; u < 0x40800000u; u++) {
        float x, want;
        double r;
        memcpy(&x, &u, 4);
        want = xd_sqrtf(x);
        r = 1.0 / sqrt((double)x);
        for (j = 0; j < nband; j++) {
            double g = r * (1.0 + band[j]);
            for (k = 0; k < 3; k++)
                if (k != 1 || (u & 63u) == 0) /* the software fma is slow: 1 in 64 */
                    bad[k][j] += newton((double)x, g, k) != want;
        }
        total++;
    }
    printf("singles checked: %ld (all of [1,4))\n", total);
    printf("start error     fused   xd_fma64(1/64)  plain   <- results that are not the rounded root\n");
    for (j = 0; j < nband; j++)
        printf("%+9.6f %10ld %14ld %8ld\n", band[j], bad[0][j], bad[1][j], bad[2][j]);
    printf("sqrt(0) = %g, sqrt(-2) = %g (returned unchanged)\n", xd_sqrtf(0.0f), xd_sqrtf(-2.0f));
    for (k = 0; k < 3; k++) for (j = 0; j < 9; j++) fail |= bad[k][j] != 0;
    if (!bad[0][9] || !bad[0][10]) fail = 1; /* the control rows must miss */
    puts(fail ? "FAIL" : "PASS");
    return fail;
}
