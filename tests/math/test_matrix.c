/* The matrix, vector and quaternion functions, held against what they have to do,
 * worked out here in double precision. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef float M[4];
typedef struct { float x, y, z; } V;
typedef struct { float x, y, z, w; } Q;
void PSMTXIdentity(M*), PSMTXConcat(const M*, const M*, M*), C_MTXConcat(const M*, const M*, M*), PSMTXTranspose(const M*, M*), PSMTXCopy(const M*, M*);
unsigned PSMTXInverse(const M*, M*), PSMTXInvXpose(const M*, M*);
void PSMTXTrans(M*, float, float, float), PSMTXScale(M*, float, float, float), PSMTXTransApply(const M*, M*, float, float, float), PSMTXScaleApply(const M*, M*, float, float, float);
void PSMTXRotRad(M*, char, float), PSMTXRotAxisRad(M*, const V*, float), PSMTXQuat(M*, const Q*), PSMTXMultVec(const M*, const V*, V*), PSMTXMultVecSR(const M*, const V*, V*);
void C_MTXFrustum(M*, float, float, float, float, float, float), C_MTXPerspective(M*, float, float, float, float), C_MTXOrtho(M*, float, float, float, float, float, float);
void C_MTXLightFrustum(M*, float, float, float, float, float, float, float, float, float), C_MTXLightPerspective(M*, float, float, float, float, float, float);
void C_MTXLightOrtho(M*, float, float, float, float, float, float, float, float), C_MTXLookAt(M*, const V*, const V*, const V*);
void PSVECAdd(const V*, const V*, V*), PSVECSubtract(const V*, const V*, V*), PSVECScale(const V*, V*, float), PSVECCrossProduct(const V*, const V*, V*), PSVECNormalize(const V*, V*);
float PSVECDotProduct(const V*, const V*), PSVECMag(const V*), PSVECSquareMag(const V*), PSVECDistance(const V*, const V*), PSVECSquareDistance(const V*, const V*);
void PSQUATMultiply(const Q*, const Q*, Q*), PSQUATInverse(const Q*, Q*), C_QUATRotAxisRad(Q*, const V*, float), C_QUATMtx(Q*, const M*), C_QUATLerp(const Q*, const Q*, Q*, float), C_QUATSlerp(const Q*, const Q*, Q*, float);

static int checks, failed;
static double worst;
static void near(const char* what, double got, double want, double within) {
    const double e = fabs(got - want) / (fabs(want) > 1 ? fabs(want) : 1);
    checks++;
    if (e > worst) worst = e;
    if (!(e <= within) && failed++ < 20) printf("  FAIL %s: %.9g, not %.9g\n", what, got, want);
}
static void same(const char* what, const float* a, const float* b, int n, double within) { while (n--) near(what, a[n], b[n], within); }
static uint32_t seed = 5;
static float u(float lo, float hi) { seed = seed * 1664525u + 1013904223u; return lo + (hi - lo) * (float)(seed >> 8) / 16777216.0f; }
static V vec(void) { V v = {u(-5, 5), u(-5, 5), u(-5, 5)}; if (fabsf(v.x) < 0.1f) v.x = 1; return v; }
static void move(const M* m, const double p[3], double out[3]) {
    int r;
    for (r = 0; r < 3; r++) out[r] = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3];
}

int main(void) {
    static const M one[3] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    int n, i;
    for (n = 0; n < 20000; n++) {
        M a[3], b[3], c[3], d[3];
        V v = vec(), w = vec(), x, y;
        double p[3], q[3], s[3];
        for (i = 0; i < 12; i++) { a[i / 4][i % 4] = u(-3, 3); b[i / 4][i % 4] = u(-3, 3); }
        p[0] = v.x; p[1] = v.y; p[2] = v.z;
        /* One after the other is the same as the two joined, also over an argument. */
        move(b, p, q); move(a, q, s);
        PSMTXConcat(a, b, c);
        PSMTXMultVec(c, &v, &x);
        near("concat", x.x, s[0], 1e-4); near("concat", x.y, s[1], 1e-4); near("concat", x.z, s[2], 1e-4);
        memcpy(d, a, 48); PSMTXConcat(d, b, d); same("concat over the left", d[0], c[0], 12, 0);
        memcpy(d, b, 48); C_MTXConcat(a, d, d); same("concat over the right", d[0], c[0], 12, 0);
        PSMTXMultVecSR(a, &v, &x); PSMTXMultVec(a, &v, &y);
        near("without the shift", x.y + a[1][3], y.y, 1e-5);
        /* A turn, a scale and a shift, and the way back. */
        const float angle = u(-6, 6);
        PSMTXRotAxisRad(a, &w, angle);
        PSMTXScaleApply(a, b, 0.5f + (float)n / 20000, 2, 3); PSMTXTransApply(b, b, v.x, v.y, v.z);
        near("inverse there", PSMTXInverse(b, c), 1, 0); PSMTXConcat(c, b, d); same("inverse", d[0], one[0], 12, 2e-5);
        near("for normals there", PSMTXInvXpose(b, c), 1, 0); PSMTXTranspose(c, c); b[0][3] = b[1][3] = b[2][3] = 0; PSMTXConcat(c, b, d); same("for normals", d[0], one[0], 12, 1e-5);
        PSMTXTranspose(a, c); PSMTXConcat(a, c, d); same("a turn keeps lengths", d[0], one[0], 12, 2e-6);
        PSMTXMultVec(a, &w, &x); same("a turn leaves its axis", &x.x, &w.x, 3, 1e-5);
        /* About each axis: a quarter turn takes the next axis to the one after. */
        for (i = 0; i < 3; i++) {
            V e = {i == 2, i == 0, i == 1}, f = {i == 1, i == 2, i == 0}, ax = {i == 0, i == 1, i == 2};
            PSMTXRotRad(c, "xyz"[i], 1.57079633f); PSMTXMultVec(c, &e, &x); same("quarter turn", &x.x, &f.x, 3, 1e-6);
            PSMTXRotRad(c, "XYZ"[i], angle); PSMTXRotAxisRad(d, &ax, angle); same("both kinds of turn", c[0], d[0], 12, 1e-6);
        }
        /* Quaternions say the same as matrices. */
        Q g, h, k, l;
        C_QUATRotAxisRad(&g, &w, angle); PSMTXQuat(c, &g); same("quaternion", c[0], a[0], 12, 2e-6);
        C_QUATMtx(&h, a);
        near("and back", fabs((double)g.x * h.x + (double)g.y * h.y + (double)g.z * h.z + (double)g.w * h.w), 1, 1e-5);
        if (a[0][0] + a[1][1] + a[2][2] > 0) near("w above 0", h.w > 0, 1, 0);
        C_QUATRotAxisRad(&h, &v, 1.1f); PSQUATMultiply(&g, &h, &k); PSMTXQuat(b, &k); PSMTXQuat(d, &h); PSMTXConcat(c, d, d); same("one turn after the other", b[0], d[0], 12, 3e-6);
        PSQUATInverse(&g, &k); PSQUATMultiply(&g, &k, &l); { const Q unit = {0, 0, 0, 1}; same("quaternion's inverse", &l.x, &unit.x, 4, 1e-6); }
        /* Halfway from no turn to a turn about an axis is half that turn, by the shorter way. */
        const float half = u(0.05f, 3.0f), t = u(0, 1);
        const Q none = {0, 0, 0, 1};
        C_QUATRotAxisRad(&g, &w, half); C_QUATRotAxisRad(&h, &w, half * t);
        C_QUATSlerp(&none, &g, &k, t); same("part of a turn", &k.x, &h.x, 4, 3e-5);
        { const Q away = {-g.x, -g.y, -g.z, -g.w}; C_QUATSlerp(&none, &away, &k, t); same("by the shorter way", &k.x, &h.x, 4, 3e-5); }
        C_QUATLerp(&none, &g, &k, t); near("in a line", k.x, g.x * t, 1e-6); near("in a line", k.w, 1 - t + g.w * t, 1e-6);
        /* Vectors. */
        PSVECCrossProduct(&v, &w, &x); near("cross", PSVECDotProduct(&x, &v), 0, 2e-4); near("cross", PSVECSquareMag(&x) + pow(PSVECDotProduct(&v, &w), 2), (double)PSVECSquareMag(&v) * PSVECSquareMag(&w), 1e-5);
        PSVECNormalize(&v, &x); near("length 1", PSVECMag(&x), 1, 1e-6); PSVECScale(&x, &x, PSVECMag(&v)); same("same way", &x.x, &v.x, 3, 1e-6);
        PSVECSubtract(&v, &w, &x); near("distance", PSVECDistance(&v, &w), PSVECMag(&x), 1e-6); near("distance", PSVECSquareDistance(&v, &w), PSVECSquareMag(&x), 1e-6);
        PSVECAdd(&x, &w, &x); same("there and back", &x.x, &v.x, 3, 1e-5);
        /* The camera looks at its target along -z. */
        const V up = {0, 1, 0};
        C_MTXLookAt(a, &v, &up, &w); PSMTXMultVec(a, &w, &x); PSMTXMultVec(a, &v, &y);
        near("ahead", x.x, 0, 1e-4); near("ahead", x.y, 0, 1e-4); near("ahead", x.z, -PSVECDistance(&v, &w), 1e-4); near("at the eye", PSVECMag(&y), 0, 1e-4);
        near("upright", a[1][1] >= 0, 1, 0);
        /* The corners of what a camera sees come out at the edges, and near and far at -1 and 0. */
        M m[4], z[4];
        const float near_ = u(0.1f, 2), far_ = near_ + u(1, 500), l_ = u(-3, -1), r_ = u(1, 4), t_ = u(1, 3), b_ = u(-4, -1);
        C_MTXFrustum(m, t_, b_, l_, r_, near_, far_);
        near("left", (m[0][0] * l_ - m[0][2] * near_) / near_, -1, 1e-5); near("top", (m[1][1] * t_ - m[1][2] * near_) / near_, 1, 1e-5);
        near("near", (-m[2][2] * near_ + m[2][3]) / near_, -1, 1e-5); near("far", (-m[2][2] * far_ + m[2][3]) / far_, 0, 1e-5); near("w", m[3][2], -1, 0);
        const float fov = u(20, 120), aspect = u(0.5f, 2), th = tanf(fov * 0.5f * 0.017453293f) * near_;
        C_MTXFrustum(m, th, -th, -th * aspect, th * aspect, near_, far_); C_MTXPerspective(z, fov, aspect, near_, far_); same("both kinds of camera", z[0], m[0], 16, 1e-5);
        C_MTXOrtho(m, t_, b_, l_, r_, near_, far_);
        near("flat right", m[0][0] * r_ + m[0][3], 1, 1e-5); near("flat bottom", m[1][1] * b_ + m[1][3], -1, 1e-5); near("flat near", -m[2][2] * near_ + m[2][3], -1, 1e-5); near("flat far", -m[2][2] * far_ + m[2][3], 0, 1e-5); near("flat w", m[3][3], 1, 0);
        /* Light: the same corners land where the scale and shift say, 0.5 and 0.5 being the whole texture. */
        C_MTXLightFrustum(c, t_, b_, l_, r_, near_, 0.5f, -0.5f, 0.5f, 0.5f);
        near("light left", (c[0][0] * l_ - c[0][2] * near_) / near_, 0, 1e-5); near("light top", (c[1][1] * t_ - c[1][2] * near_) / near_, 0, 1e-5); near("light w", c[2][2], -1, 0);
        C_MTXLightFrustum(c, th, -th, -th * aspect, th * aspect, near_, 0.5f, -0.5f, 0.5f, 0.5f); C_MTXLightPerspective(d, fov, aspect, 0.5f, -0.5f, 0.5f, 0.5f); same("both kinds of light", d[0], c[0], 12, 1e-5);
        C_MTXLightOrtho(c, t_, b_, l_, r_, 0.5f, -0.5f, 0.5f, 0.5f); near("flat light right", c[0][0] * r_ + c[0][3], 1, 1e-5); near("flat light bottom", c[1][1] * b_ + c[1][3], 1, 1e-5); near("flat light w", c[2][3], 1, 0);
    }
    {
        const M flat[3] = {{1, 2, 3, 0}, {2, 4, 6, 0}, {0, 0, 1, 0}};
        M keep[3] = {{7}};
        near("no inverse", PSMTXInverse(flat, keep), 0, 0); near("left alone", keep[0][0], 7, 0); near("no inverse", PSMTXInvXpose(flat, keep), 0, 0);
        PSMTXIdentity(keep); same("one", keep[0], one[0], 12, 0); PSMTXScale(keep, 2, 3, 4); near("scale", keep[1][1], 3, 0); PSMTXTrans(keep, 2, 3, 4); near("shift", keep[1][3], 3, 0); PSMTXCopy(one, keep); same("copy", keep[0], one[0], 12, 0);
    }
    printf("%d checks, %d failed; at most %.2g off\n", checks, failed, worst);
    return failed != 0;
}
