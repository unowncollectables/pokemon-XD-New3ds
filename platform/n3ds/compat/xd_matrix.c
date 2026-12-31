/* The console's matrix, vector and quaternion functions, as the game calls them.
 *
 * Textbook formulas in plain C. The console has most of them twice, in C (C_...) and
 * written for its processor's paired numbers (PS...); here both names are one function.
 * They round where a single float does, which is not always where the console's
 * did, so the last bit of a result can differ: right for drawing, but not a way to
 * play a recorded game back (docs/exact-math.md).
 *
 * A matrix has 3 rows of 4, or 4 of 4 for a projection. The result may be written over
 * an argument everywhere. */
#include <math.h>
#include <string.h>

typedef float Rows[4];
typedef struct { float x, y, z; } V;
typedef struct { float x, y, z, w; } Q;

/* One body, two names. */
#define BOTH(ret, name, args) \
    ret PS##name args __attribute__((alias("C_" #name))); \
    ret C_##name args

/* Nobody else has declarations for these; the game's files bring their own. */
#pragma GCC diagnostic ignored "-Wmissing-prototypes"

static void set(Rows* m, float a, float b, float c, float d, float e, float f, float g, float h, float i, float j, float k, float l) {
    const float v[12] = {a, b, c, d, e, f, g, h, i, j, k, l};
    memcpy(m, v, sizeof v);
}

/* ---- matrices ---- */

BOTH(void, MTXIdentity, (Rows* m)) { set(m, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0); }
BOTH(void, MTXCopy, (const Rows* m, Rows* to)) { if (m != to) memmove(to, m, 48); }

BOTH(void, MTXConcat, (const Rows* a, const Rows* b, Rows* ab)) {
    float t[3][4];
    int r, c;
    for (r = 0; r < 3; r++)
        for (c = 0; c < 4; c++) t[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0);
    memcpy(ab, t, sizeof t);
}

/* The turned part flips; what the 4th column holds is gone. */
BOTH(void, MTXTranspose, (const Rows* m, Rows* to)) {
    set(to, m[0][0], m[1][0], m[2][0], 0, m[0][1], m[1][1], m[2][1], 0, m[0][2], m[1][2], m[2][2], 0);
}

/* Cofactors of the 3 by 3 part, not yet divided by the determinant, which is returned. */
static float cofactors(const Rows* m, float c[3][3]) {
    int r, k;
    for (r = 0; r < 3; r++)
        for (k = 0; k < 3; k++) {
            const int r1 = (r + 1) % 3, r2 = (r + 2) % 3, k1 = (k + 1) % 3, k2 = (k + 2) % 3;
            c[r][k] = m[r1][k1] * m[r2][k2] - m[r1][k2] * m[r2][k1];
        }
    return m[0][0] * c[0][0] + m[0][1] * c[0][1] + m[0][2] * c[0][2];
}

/* Nonzero if there is an inverse; without one nothing is written. */
BOTH(unsigned, MTXInverse, (const Rows* m, Rows* to)) {
    float c[3][3], t[3][4];
    const float det = cofactors(m, c);
    int r, k;
    if (det == 0) return 0;
    for (r = 0; r < 3; r++) for (k = 0; k < 3; k++) t[r][k] = c[k][r] / det;
    for (r = 0; r < 3; r++) t[r][3] = -(t[r][0] * m[0][3] + t[r][1] * m[1][3] + t[r][2] * m[2][3]);
    memcpy(to, t, sizeof t);
    return 1;
}

/* For normals: the inverse of the 3 by 3 part, flipped, with no shift. */
BOTH(unsigned, MTXInvXpose, (const Rows* m, Rows* to)) {
    float c[3][3];
    const float det = cofactors(m, c);
    if (det == 0) return 0;
    set(to, c[0][0] / det, c[0][1] / det, c[0][2] / det, 0, c[1][0] / det, c[1][1] / det, c[1][2] / det, 0,
        c[2][0] / det, c[2][1] / det, c[2][2] / det, 0);
    return 1;
}

BOTH(void, MTXTrans, (Rows* m, float x, float y, float z)) { set(m, 1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z); }
BOTH(void, MTXScale, (Rows* m, float x, float y, float z)) { set(m, x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0); }
/* Shift and scale put in front of a matrix. */
BOTH(void, MTXTransApply, (const Rows* m, Rows* to, float x, float y, float z)) {
    if (m != to) memmove(to, m, 48);
    to[0][3] += x; to[1][3] += y; to[2][3] += z;
}
BOTH(void, MTXScaleApply, (const Rows* m, Rows* to, float x, float y, float z)) {
    int c;
    for (c = 0; c < 4; c++) { to[0][c] = m[0][c] * x; to[1][c] = m[1][c] * y; to[2][c] = m[2][c] * z; }
}

BOTH(void, MTXRotTrig, (Rows* m, char axis, float s, float c)) {
    switch (axis | 0x20) {
    case 'x': set(m, 1, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0); break;
    case 'y': set(m, c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0); break;
    case 'z': set(m, c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0); break;
    }
}
BOTH(void, MTXRotRad, (Rows* m, char axis, float a)) { C_MTXRotTrig(m, axis, sinf(a), cosf(a)); }

/* Every turn about v is a part of v that stays, a part across it that shrinks and one
 * at right angles to both that grows: keep * p + along * v (v . p) + across * (v x p). */
static void turn(Rows* m, float vx, float vy, float vz, float keep, float along, float across) {
    const float v[3] = {vx, vy, vz};
    int r, k;
    for (r = 0; r < 3; r++) {
        const int r1 = (r + 1) % 3, r2 = (r + 2) % 3;
        for (k = 0; k < 3; k++) m[r][k] = along * v[r] * v[k];
        m[r][r] += keep;
        m[r][r1] -= across * v[r2];
        m[r][r2] += across * v[r1];
        m[r][3] = 0;
    }
}
/* About an axis of any length but 0. */
BOTH(void, MTXRotAxisRad, (Rows* m, const V* axis, float a)) {
    const float square = axis->x * axis->x + axis->y * axis->y + axis->z * axis->z;
    turn(m, axis->x, axis->y, axis->z, cosf(a), (1 - cosf(a)) / square, sinf(a) / sqrtf(square));
}
/* A quaternion of any length but 0. Its first three parts are the axis, times the sine of half the angle. */
BOTH(void, MTXQuat, (Rows* m, const Q* q)) {
    const float v2 = q->x * q->x + q->y * q->y + q->z * q->z, w2 = q->w * q->w, all = v2 + w2;
    turn(m, q->x, q->y, q->z, (w2 - v2) / all, 2 / all, 2 * q->w / all);
}

/* A point, and a direction, which the 4th column doesn't move. */
BOTH(void, MTXMultVec, (const Rows* m, const V* v, V* to)) {
    const V a = *v;
    to->x = m[0][0] * a.x + m[0][1] * a.y + m[0][2] * a.z + m[0][3];
    to->y = m[1][0] * a.x + m[1][1] * a.y + m[1][2] * a.z + m[1][3];
    to->z = m[2][0] * a.x + m[2][1] * a.y + m[2][2] * a.z + m[2][3];
}
BOTH(void, MTXMultVecSR, (const Rows* m, const V* v, V* to)) {
    const V a = *v;
    to->x = m[0][0] * a.x + m[0][1] * a.y + m[0][2] * a.z;
    to->y = m[1][0] * a.x + m[1][1] * a.y + m[1][2] * a.z;
    to->z = m[2][0] * a.x + m[2][1] * a.y + m[2][2] * a.z;
}

/* ---- cameras. Depth comes out from -1 (near) to 0 (far) times w. ---- */

void C_MTXFrustum(Rows* m, float t, float b, float l, float r, float n, float f) {
    memset(m, 0, 64);
    m[0][0] = 2 * n / (r - l); m[0][2] = (r + l) / (r - l);
    m[1][1] = 2 * n / (t - b); m[1][2] = (t + b) / (t - b);
    m[2][2] = -n / (f - n); m[2][3] = -(f * n) / (f - n);
    m[3][2] = -1;
}
static float cotangent(float degrees) { return 1 / tanf(degrees * 0.5f * 0.017453293f); }
void C_MTXPerspective(Rows* m, float fovY, float aspect, float n, float f) {
    const float c = cotangent(fovY);
    memset(m, 0, 64);
    m[0][0] = c / aspect;
    m[1][1] = c;
    m[2][2] = -n / (f - n); m[2][3] = -(f * n) / (f - n);
    m[3][2] = -1;
}
void C_MTXOrtho(Rows* m, float t, float b, float l, float r, float n, float f) {
    memset(m, 0, 64);
    m[0][0] = 2 / (r - l); m[0][3] = -(r + l) / (r - l);
    m[1][1] = 2 / (t - b); m[1][3] = -(t + b) / (t - b);
    m[2][2] = -1 / (f - n); m[2][3] = -f / (f - n);
    m[3][3] = 1;
}
/* The same three for texture coordinates: a picture thrown by a light. The scale and shift
 * take -1..1 to where the texture lies. */
void C_MTXLightFrustum(Rows* m, float t, float b, float l, float r, float n, float sS, float sT, float tS, float tT) {
    set(m, 2 * n / (r - l) * sS, 0, (r + l) / (r - l) * sS - tS, 0, 0, 2 * n / (t - b) * sT, (t + b) / (t - b) * sT - tT, 0, 0, 0, -1, 0);
}
void C_MTXLightPerspective(Rows* m, float fovY, float aspect, float sS, float sT, float tS, float tT) {
    const float c = cotangent(fovY);
    set(m, c / aspect * sS, 0, -tS, 0, 0, c * sT, -tT, 0, 0, 0, -1, 0);
}
void C_MTXLightOrtho(Rows* m, float t, float b, float l, float r, float sS, float sT, float tS, float tT) {
    set(m, 2 / (r - l) * sS, 0, 0, -(r + l) / (r - l) * sS + tS, 0, 2 / (t - b) * sT, 0, -(t + b) / (t - b) * sT + tT, 0, 0, 0, 1);
}

/* ---- vectors ---- */

BOTH(void, VECAdd, (const V* a, const V* b, V* to)) { const V t = {a->x + b->x, a->y + b->y, a->z + b->z}; *to = t; }
BOTH(void, VECSubtract, (const V* a, const V* b, V* to)) { const V t = {a->x - b->x, a->y - b->y, a->z - b->z}; *to = t; }
BOTH(void, VECScale, (const V* a, V* to, float s)) { const V t = {a->x * s, a->y * s, a->z * s}; *to = t; }
BOTH(float, VECDotProduct, (const V* a, const V* b)) { return a->x * b->x + a->y * b->y + a->z * b->z; }
BOTH(void, VECCrossProduct, (const V* a, const V* b, V* to)) {
    const V t = {a->y * b->z - a->z * b->y, a->z * b->x - a->x * b->z, a->x * b->y - a->y * b->x};
    *to = t;
}
BOTH(float, VECSquareMag, (const V* a)) { return C_VECDotProduct(a, a); }
BOTH(float, VECMag, (const V* a)) { return sqrtf(C_VECDotProduct(a, a)); }
BOTH(float, VECSquareDistance, (const V* a, const V* b)) {
    const V t = {a->x - b->x, a->y - b->y, a->z - b->z};
    return C_VECDotProduct(&t, &t);
}
BOTH(float, VECDistance, (const V* a, const V* b)) { return sqrtf(C_VECSquareDistance(a, b)); }
/* Of a vector of length 0 this makes no numbers, as on the console. */
BOTH(void, VECNormalize, (const V* a, V* to)) { C_VECScale(a, to, 1 / sqrtf(C_VECDotProduct(a, a))); }

/* From the world to a camera that looks along its own -z. */
void C_MTXLookAt(Rows* m, const V* eye, const V* up, const V* target) {
    V look, side, top;
    C_VECSubtract(eye, target, &look);
    C_VECNormalize(&look, &look);
    C_VECCrossProduct(up, &look, &side);
    C_VECNormalize(&side, &side);
    C_VECCrossProduct(&look, &side, &top);
    set(m, side.x, side.y, side.z, -C_VECDotProduct(eye, &side), top.x, top.y, top.z, -C_VECDotProduct(eye, &top),
        look.x, look.y, look.z, -C_VECDotProduct(eye, &look));
}

/* ---- quaternions ---- */

BOTH(void, QUATMultiply, (const Q* p, const Q* q, Q* to)) {
    const Q t = {p->w * q->x + p->x * q->w + p->y * q->z - p->z * q->y, p->w * q->y + p->y * q->w + p->z * q->x - p->x * q->z,
                 p->w * q->z + p->z * q->w + p->x * q->y - p->y * q->x, p->w * q->w - p->x * q->x - p->y * q->y - p->z * q->z};
    *to = t;
}
BOTH(void, QUATInverse, (const Q* q, Q* to)) {
    float n = q->x * q->x + q->y * q->y + q->z * q->z + q->w * q->w;
    if (n == 0) n = 1;
    const Q t = {-q->x / n, -q->y / n, -q->z / n, q->w / n};
    *to = t;
}
void C_QUATRotAxisRad(Q* q, const V* axis, float a) {
    V n;
    C_VECNormalize(axis, &n);
    const float s = sinf(a * 0.5f);
    q->x = s * n.x; q->y = s * n.y; q->z = s * n.z; q->w = cosf(a * 0.5f);
}
/* Each product of two of the four parts can be read off the matrix. The largest part comes from its
 * own square and the others from it, so nothing small is divided by. Of the two answers, the
 * one with w above 0 where the turn is under 120 degrees, and otherwise with the largest part above 0:
 * the game mixes joints' turns, so the sign counts. */
void C_QUATMtx(Q* q, const Rows* m) {
    const float a = m[0][0], b = m[1][1], c = m[2][2];
    const float xy = m[0][1] + m[1][0], xz = m[0][2] + m[2][0], yz = m[1][2] + m[2][1];
    const float xw = m[2][1] - m[1][2], yw = m[0][2] - m[2][0], zw = m[1][0] - m[0][1];
    const float four[4][4] = {{1 + a - b - c, xy, xz, xw}, {xy, 1 - a + b - c, yz, yw}, {xz, yz, 1 - a - b + c, zw}, {xw, yw, zw, 1 + a + b + c}};
    int i, big = 0;
    float s;
    for (i = 1; i < 4; i++) if (four[i][i] > four[big][big]) big = i;
    s = 0.5f / sqrtf(four[big][big]);
    if (a + b + c > 0 && four[big][3] < 0) s = -s;
    q->x = four[big][0] * s; q->y = four[big][1] * s; q->z = four[big][2] * s; q->w = four[big][3] * s;
}
static void mix(const Q* p, const Q* q, float a, float b, Q* to) {
    const Q t = {a * p->x + b * q->x, a * p->y + b * q->y, a * p->z + b * q->z, a * p->w + b * q->w};
    *to = t;
}
void C_QUATLerp(const Q* p, const Q* q, Q* to, float t) { mix(p, q, 1 - t, t, to); }
/* Along the shorter arc; in a straight line where the two are almost the same. */
void C_QUATSlerp(const Q* p, const Q* q, Q* to, float t) {
    float c = p->x * q->x + p->y * q->y + p->z * q->z + p->w * q->w, a = 1 - t, b = t;
    const float sign = c < 0 ? -1.0f : 1.0f;
    c *= sign;
    if (c < 1 - 1e-5f) {
        const float angle = acosf(c), s = sinf(angle);
        a = sinf(a * angle) / s;
        b = sinf(b * angle) / s;
    }
    mix(p, q, a, b * sign, to);
}
