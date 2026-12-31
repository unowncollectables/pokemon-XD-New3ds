/* Software fused multiply-add for the ARM11. */
#include "xd_fused.h"

#include <stdint.h>
#include <string.h>

/* All steps below need plain IEEE double arithmetic with no contraction. Build this
 * file with -ffp-contract=off and without -ffast-math. */

typedef struct { double hi, lo; } Pair;

static Pair two_sum(double a, double b)
{
    Pair r;
    double bb;
    r.hi = a + b;
    bb = r.hi - a;
    r.lo = (a - (r.hi - bb)) + (b - bb);
    return r;
}

static Pair split(double a) /* into two halves of at most 26 bits */
{
    Pair r;
    double t = 134217729.0 * a; /* 2^27 + 1 */
    r.hi = t - (t - a);
    r.lo = a - r.hi;
    return r;
}

static Pair two_prod(double a, double b)
{
    Pair r, x = split(a), y = split(b);
    r.hi = a * b;
    r.lo = ((x.hi * y.hi - r.hi) + x.hi * y.lo + x.lo * y.hi) + x.lo * y.lo;
    return r;
}

/* a + b rounded so that an inexact result always has an odd last bit. That keeps the
 * information a second rounding needs, so rounding twice equals rounding once. */
static double add_to_odd(double a, double b)
{
    Pair s = two_sum(a, b);
    if (s.lo != 0.0) {
        uint64_t u;
        memcpy(&u, &s.hi, sizeof u);
        if ((u & 1u) == 0) {
            /* step one unit toward the discarded part */
            if ((s.lo > 0.0) == (s.hi > 0.0)) u++; else u--;
            memcpy(&s.hi, &u, sizeof u);
        }
    }
    return s.hi;
}

double xd_fma64(double a, double b, double c)
{
    Pair p, t, v;
    if (a == 0.0 || b == 0.0 || c == 0.0) return a * b + c; /* one rounding at most */
    p = two_prod(a, b);
    t = two_sum(c, p.lo);
    v = two_sum(p.hi, t.hi);
    return v.hi + add_to_odd(t.lo, v.lo);
}
