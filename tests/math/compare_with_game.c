/* Runs real game functions built three ways and compares their results:
 *   ref   the game's sources with the game's own fused header
 *   mine  the same sources with this port's header, exact mode
 *   fast  the same sources with this port's header, fast mode
 * The game's sources are read from a decompilation checkout at build time by
 * tests/math/compare_with_game.sh. Nothing from them is stored here. Inputs are made up. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xd_kernels.h"
#include "xd_fused.h"

/* the console helpers those files call, plain versions good enough for a comparison */
float __float_epsilon[1] = { 1.1920929e-07f }, __float_min[1] = { 1.17549435e-38f }, __float_nan[1] = { __builtin_nanf("") };
double __frsqrte(double x) { return 1.0 / sqrt(x) * (1.0 + 1.0 / 8192); }
void PSVECSubtract(const float *a, const float *b, float *o) { int i; for (i = 0; i < 3; i++) o[i] = a[i] - b[i]; }
void PSVECAdd(const float *a, const float *b, float *o) { int i; for (i = 0; i < 3; i++) o[i] = a[i] + b[i]; }
void PSVECScale(const float *a, float *o, float s) { int i; for (i = 0; i < 3; i++) o[i] = a[i] * s; }
float PSVECSquareMag(const float *a) { return a[0] * a[0] + a[1] * a[1] + a[2] * a[2]; }
float PSVECMag(const float *a) { return sqrtf(PSVECSquareMag(a)); }
float PSVECDotProduct(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void PSVECNormalize(const float *a, float *o) { float m = PSVECMag(a); int i; for (i = 0; i < 3; i++) o[i] = a[i] / m; }
void PSVECCrossProduct(const float *a, const float *b, float *o)
{ float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0]; o[0] = x; o[1] = y; o[2] = z; }

static uint64_t rs = 88172645463325252ull;
static float rf(float lo, float hi) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (float)(lo + (hi - lo) * ((double)(rs >> 11) * 0x1p-53)); }

typedef struct { long n, mine_bad, fast_diff; double worst; } Res;
static void cmp(Res *r, const float *ref, const float *mine, const float *fast, int n)
{
    int i;
    r->n++;
    r->mine_bad += memcmp(ref, mine, 4 * (size_t)n) != 0;
    r->fast_diff += memcmp(ref, fast, 4 * (size_t)n) != 0;
    for (i = 0; i < n; i++) { double d = fabs((double)ref[i] - fast[i]); if (d > r->worst) r->worst = d; }
}
static int show(const char *name, Res r)
{
    printf("%-34s %9ld calls  port exact differs: %ld   fast differs: %5.1f %%  worst %.2e\n", name, r.n, r.mine_bad, 100.0 * r.fast_diff / r.n, r.worst);
    return r.mine_bad != 0;
}

int main(int argc, char **argv)
{
    void *h[3]; int k, i, j, fail = 0; const int N = 400000;
    float o[3][16];
    if (argc != 4) return 2;
    for (k = 0; k < 3; k++) if (!(h[k] = dlopen(argv[k + 1], RTLD_LAZY | RTLD_LOCAL))) { puts(dlerror()); return 2; }
#define FN(ret, name, ...) ret (*name[3])(__VA_ARGS__); for (k = 0; k < 3; k++) *(void **)&name[k] = dlsym(h[k], #name)
    FN(void, HSD_MtxScaledAdd, float *, float *, float *, float);
    FN(void, HSD_MkRotationMtx, float *, float *);
    FN(void, EulerToQuat, float *, float *);
    FN(void, GSvecTransformQuat, float *, float *, float *);
    FN(void, GSvecMakeFromQuat, float *, float *);
    FN(float, splGetHelmite, float, float, float, float, float, float);
    FN(float, GSlerpGetLinearInterpolationFloat, float, float, float);
    FN(int, GScolsys2UtilGetCpPlaneLine, float *, float *, float *, float *, float *, float *);
    FN(float, GScolsys2UtilGetCpLinePoint, float *, float *, float *, float *);
    FN(int, GScolsy2UtilChkInTri, float *, float *, float *);
    { Res r = {0}, rk = {0};
      for (i = 0; i < N; i++) { float a[12], b[12], w = rf(0, 1), d[12]; for (j = 0; j < 12; j++) { a[j] = rf(-3, 3) * ((j & 3) == 3 ? 100 : 1); b[j] = rf(-3, 3); }
        for (k = 0; k < 3; k++) { memcpy(o[k], b, 48); HSD_MtxScaledAdd[k](a, o[k], o[k], w); } cmp(&r, o[0], o[1], o[2], 12);
        memcpy(d, b, 48); xd_mtx_scaled_add((const float (*)[4])a, (const float (*)[4])d, (float (*)[4])d, w); cmp(&rk, o[0], d, o[2], 12); }
      fail |= show("blend one bone matrix", r); fail |= show("  same, xd_mtx_scaled_add", rk); }
    { Res r = {0}; for (i = 0; i < N; i++) { float e[3] = { rf(-3.2f, 3.2f), rf(-3.2f, 3.2f), rf(-3.2f, 3.2f) }; for (k = 0; k < 3; k++) { memset(o[k], 0, 48); HSD_MkRotationMtx[k](o[k], e); } cmp(&r, o[0], o[1], o[2], 12); } fail |= show("rotation matrix from angles", r); }
    { Res r = {0}; for (i = 0; i < N; i++) { float e[3] = { rf(-3.2f, 3.2f), rf(-3.2f, 3.2f), rf(-3.2f, 3.2f) }; for (k = 0; k < 3; k++) EulerToQuat[k](e, o[k]); cmp(&r, o[0], o[1], o[2], 4); } fail |= show("quaternion from angles", r); }
    { Res r = {0}, r2 = {0}; for (i = 0; i < N; i++) { float q[4], v[3] = { rf(-500, 500), rf(-500, 500), rf(-500, 500) }, l = 0; for (j = 0; j < 4; j++) { q[j] = rf(-1, 1); l += q[j] * q[j]; } l = sqrtf(l); for (j = 0; j < 4; j++) q[j] /= l;
        for (k = 0; k < 3; k++) GSvecTransformQuat[k](o[k], q, v); cmp(&r, o[0], o[1], o[2], 3); for (k = 0; k < 3; k++) GSvecMakeFromQuat[k](o[k], q);
        for (j = 0; j < 3; j++) if (!isfinite(o[0][j])) break; if (j == 3) cmp(&r2, o[0], o[1], o[2], 3); } fail |= show("rotate a point by a quaternion", r); fail |= show("angles from a quaternion", r2); }
    { Res r = {0}; for (i = 0; i < N; i++) { float len = 1 + floorf(rf(0, 60)), a[5] = { rf(0, len), rf(-30, 30), rf(-30, 30), rf(-3, 3), rf(-3, 3) }; for (k = 0; k < 3; k++) o[k][0] = splGetHelmite[k](1 / len, a[0], a[1], a[2], a[3], a[4]); cmp(&r, o[0], o[1], o[2], 1); } fail |= show("key-frame curve", r); }
    { Res r = {0}; for (i = 0; i < N; i++) { float a = rf(-500, 500), b = rf(-500, 500), t = rf(0, 1); for (k = 0; k < 3; k++) o[k][0] = GSlerpGetLinearInterpolationFloat[k](a, b, t); cmp(&r, o[0], o[1], o[2], 1); } fail |= show("linear blend", r); }
    { Res r = {0}, r2 = {0}; long hit[3] = {0}, tri[2] = {0}, tested = 0;
      for (i = 0; i < N; i++) { float v[9], n[3], e1[3], e2[3], a[3], b[3], c[3]; int ok[3];
        for (j = 0; j < 9; j++) v[j] = rf(-60, 60); PSVECSubtract(v + 3, v, e1); PSVECSubtract(v + 6, v, e2); PSVECCrossProduct(e1, e2, n); if (PSVECMag(n) < 1) continue; PSVECNormalize(n, n);
        for (j = 0; j < 3; j++) { a[j] = rf(-60, 60); b[j] = rf(-60, 60); c[j] = rf(-60, 60); }
        for (k = 0; k < 3; k++) { memset(o[k], 0, 64); ok[k] = GScolsys2UtilGetCpPlaneLine[k](o[k], o[k] + 3, n, v, a, b); }
        hit[0]++; hit[1] += (ok[0] != 0) != (ok[1] != 0); hit[2] += (ok[0] != 0) != (ok[2] != 0);
        if (ok[0] && ok[1] && ok[2] && fabsf(o[0][3]) < 100) { int in[3]; cmp(&r, o[0], o[1], o[2], 4);
          for (k = 0; k < 3; k++) in[k] = GScolsy2UtilChkInTri[k](n, v, o[k]) != 0; tested++; tri[0] += in[0] != in[1]; tri[1] += in[0] != in[2]; }
        for (k = 0; k < 3; k++) { memset(o[k], 0, 64); o[k][3] = GScolsys2UtilGetCpLinePoint[k](o[k], a, b, c); } cmp(&r2, o[0], o[1], o[2], 4); }
      fail |= show("collision: line through a plane", r); fail |= show("collision: nearest point on a line", r2);
      printf("  hit/miss of the plane changed in %ld (exact) and %ld (fast) of %ld; inside-triangle changed in %ld and %ld of %ld\n", hit[1], hit[2], hit[0], tri[0], tri[1], tested);
      fail |= hit[1] || tri[0]; }
    puts(fail ? "FAIL" : "PASS");
    return fail;
}
