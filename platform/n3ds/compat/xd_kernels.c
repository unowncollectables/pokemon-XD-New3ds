#include "xd_kernels.h"

/* The straightforward loop finishes one cell before it starts the next, because the
 * compiler must assume dst overlaps the inputs, and the ARM11 then waits out the full
 * latency of every step. Here one row (four cells) is read into locals first, so the
 * four chains run interleaved. Doubles hold the product of two singles exactly. */
static inline void row(const float *s, const float *b, float *d, double w)
{
    double s0 = s[0], s1 = s[1], s2 = s[2], s3 = s[3];
    double b0 = b[0], b1 = b[1], b2 = b[2], b3 = b[3];
    s0 *= w; s1 *= w; s2 *= w; s3 *= w;
    s0 += b0; s1 += b1; s2 += b2; s3 += b3;
    {
        float f0 = (float)s0, f1 = (float)s1, f2 = (float)s2, f3 = (float)s3;
        d[0] = f0; d[1] = f1; d[2] = f2; d[3] = f3;
    }
}

void xd_mtx_scaled_add(const float src[3][4], const float base[3][4], float dst[3][4], float w)
{
    const double wd = w;
    row(src[0], base[0], dst[0], wd);
    row(src[1], base[1], dst[1], wd);
    row(src[2], base[2], dst[2], wd);
}
