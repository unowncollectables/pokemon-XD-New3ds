// Exact against fast fused multiply-add: correctness of the exact forms, size of the
// difference by kind of value, how often a truncated integer changes, and how the
// difference grows over long runs. Every input is made up here. No game data.
//
// Part 4 uses textbook versions of the kinds of sum the game does: a step along an angle, an
// eased camera, a cubic key-frame curve, a blended skin, a ripple, a turning particle.
#include "xd_fused.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { if (fails++ < 20) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t r64() { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static double u01() { return (double)(r64() >> 11) * 0x1p-53; }
static float rf(float lo, float hi) { return (float)(lo + (hi - lo) * u01()); }
template <typename To, typename From> static To same_bits(From from)
{ static_assert(sizeof(To) == sizeof(From), "sizes"); To to; memcpy(&to, &from, sizeof to); return to; }
static bool equal(float x, float y) { return same_bits<uint32_t>(x) == same_bits<uint32_t>(y); }
static bool equal(double x, double y) { return same_bits<uint64_t>(x) == same_bits<uint64_t>(y); }
static float wide_f(int e) { return same_bits<float>(((uint32_t)r64() & 0x807FFFFFu) | (uint32_t)(127 - e + (int)(r64() % (2 * e + 1))) << 23); }
static double wide_d(int e) { return same_bits<double>((r64() & 0x800FFFFFFFFFFFFFull) | (uint64_t)(1023 - e + (int)(r64() % (2 * e + 1))) << 52); }

// ---- 1. the exact forms, against the host's fused instruction ---------------------------
static void part1()
{
    const long N = 60000000;
    long plain_diff = 0, narrow_diff = 0;
    for (long i = 0; i < N; i++) {
        float a = wide_f(20), b = wide_f(20), c = wide_f(20);
        if (i & 1) { c = -(a * b); c = std::nextafterf(c, (i & 2) ? 1e30f : -1e30f); } // cancelling
        float want = (float)std::fma((double)a, (double)b, (double)c);
        CHECK(equal(xd_exact_mla_f(a, b, c), want), "a*b+c %a %a %a", a, b, c);
        plain_diff += !equal(xd_fast_mla_f(a, b, c), want);
        narrow_diff += !equal(std::fmaf(a, b, c), want);
    }
    printf("1a single: %ld cases, exact form always matched; plain a*b+c differed in %.2f %%, a one-rounding fmaf in %ld\n",
           N, 100.0 * plain_diff / N, narrow_diff);
    const long M = 40000000;
    long pd = 0;
    for (long i = 0; i < M; i++) {
        double a = wide_d(200), b = wide_d(200), c;
        switch (i & 3) {
        case 0: c = wide_d(200); break;
        case 1: c = -(a * b); break;                              // leaves only the rounding error
        case 2: c = a * b * std::ldexp(1.0, -53) * ((i & 4) ? 1 : -1) * (1 + (i & 8 ? 0x1p-52 : 0)); break; // ties
        default: c = std::nextafter(-(a * b), 0) * (1 + 0x1p-30 * (double)(r64() % 64)); break;
        }
        CHECK(equal(xd_fma64(a, b, c), std::fma(a, b, c)), "fma64 %a %a %a: %a want %a", a, b, c, xd_fma64(a, b, c), std::fma(a, b, c));
        pd += !equal(a * b + c, std::fma(a, b, c));
    }
    printf("1b double: %ld cases, xd_fma64 always matched the host's fma; plain differed in %.2f %%\n", M, 100.0 * pd / M);

    // the two weighted sums in the trainer AI: 0.5 * ratio * power with ratio a single and power a byte
    long n = 0;
    for (int v0 = 0; v0 < 256; v0++)
        for (int k = 0; k < 20000; k++, n++) {
            float r0 = (k & 1) ? rf(0, 1) : (float)(r64() % 700) / (float)(1 + r64() % 700), r1 = rf(0, 1);
            if (r0 > 1) r0 = 1;
            double w = (k & 2) ? 0.5 : 0.25; int v1 = (int)(r64() % 256);
            double e = std::fma(w * r0, (double)v0, w * r1 * v1), p = (w * r0) * v0 + w * r1 * v1;
            CHECK(equal(e, p), "ai sum");
        }
    printf("1c trainer AI sums: %ld cases, fused and plain identical (the product is exact)\n", n);
}

// ---- 2. size of one difference ------------------------------------------------------------
struct Dist { double ma = 0, sum = 0, mu = 0; long n = 0, nz = 0; std::vector<float> v;
    void add(float e, float f) {
        double d = std::fabs((double)e - f);
        ma = std::max(ma, d); sum += d; n++; nz += d != 0;
        double ulp = std::fabs((double)std::nextafterf(std::fabs(e), INFINITY) - std::fabs((double)e));
        double u = d / ulp; mu = std::max(mu, u); if (v.size() < 2000000) v.push_back((float)u); } };
static void row(const char *name, Dist &d)
{
    std::sort(d.v.begin(), d.v.end());
    printf("   %-46s %6.2f %% %10.2e %10.2e %7.1f %9.0f\n", name, 100.0 * d.nz / d.n, d.sum / d.n, d.ma,
           d.v[(size_t)(d.v.size() * 0.999)], d.mu);
}
static void part2()
{
    const int N = 4000000;
    printf("2  one operation, %d random cases each     differ   mean abs    max abs  p99.9ulp  max ulp\n", N);
    #define RUN(name, A, B, C) do { Dist d; for (int i = 0; i < N; i++) { float a = A, b = B, c = C; d.add(xd_exact_mla_f(a, b, c), xd_fast_mla_f(a, b, c)); } row(name, d); } while (0)
    float t = 0;
    RUN("lerp t*(b-a)+a, colour 0..255", (t = rf(0, 1)), rf(-255, 255), rf(0, 255));
    RUN("lerp, screen position 0..640", rf(0, 1), rf(-640, 640), rf(0, 640));
    RUN("world position += step*sin, +-2000", rf(0, 20), rf(-1, 1), rf(-2000, 2000));
    RUN("timer range*rand+base, seconds", rf(0, 10), (float)(r64() % 65536) / 65536.0f, rf(0, 20));
    RUN("rotation x*c + z*s, unit", rf(-1, 1), rf(-1, 1), rf(-1, 1) * rf(-1, 1));
    RUN("matrix cell, translation +-2000", rf(-1, 1), rf(-2000, 2000), rf(-2000, 2000));
    #undef RUN
    (void)t;
    Dist d; // plane side: (n . p), which is a difference of nearly equal terms close to the plane
    long flips = 0, nearflips = 0, near = 0;
    for (int i = 0; i < N; i++) {
        float nx = rf(-1, 1), ny = rf(-1, 1), nz = rf(-1, 1), l = std::sqrt(nx * nx + ny * ny + nz * nz);
        nx /= l; ny /= l; nz /= l;
        float x = rf(-500, 500), z = rf(-500, 500), y = std::fabs(ny) > 0.1f ? (float)((-(double)nx * x - (double)nz * z) / ny) : 0;
        if (i & 1) y += rf(-1, 1);
        float s = ny * y, e = xd_exact_mla_f(nz, z, xd_exact_mla_f(nx, x, s)), f = nx * x + s + nz * z;
        d.add(e, f); bool fl = (e < 0) != (f < 0); flips += fl; if (!(i & 1)) { near++; nearflips += fl; }
    }
    row("plane side n.(p-a), half the points on the plane", d);
    printf("   plane side sign flips: %ld of %d random points off the plane; %.1f %% of points placed on it by rounding\n",
           flips - nearflips, N - (int)near, 100.0 * nearflips / near);
}

// ---- 3. values that are cut to an integer --------------------------------------------------
static void part3()
{
    const int N = 20000000;
    long c = 0, a = 0, t = 0;
    for (int i = 0; i < N; i++) {
        int s0 = (int)(r64() % 256), s1 = (int)(r64() % 256); float f = (float)(r64() % 61) / 60.0f;
        c += (int)xd_exact_mla_f(f, (float)(s1 - s0), (float)s0) != (int)xd_fast_mla_f(f, (float)(s1 - s0), (float)s0);
        float r = rf(0, 1);
        a += (int)xd_exact_mla_f(205.0f, r, 50.0f) != (int)xd_fast_mla_f(205.0f, r, 50.0f);
        float dt = 1.0f / 30 + rf(-1e-4f, 1e-4f); float m = (float)(r64() % 1000);
        t += (int)xd_exact_mla_f(60.0f, dt, m) != (int)xd_fast_mla_f(60.0f, dt, m);
    }
    printf("3  cut to an integer, %d cases each: colour channel over a 60-step fade changes by 1 in %.3f %%,\n"
           "   alpha 205*r+50 in %.5f %%, menu frame counter in %.4f %%\n", N, 100.0 * c / N, 100.0 * a / N, 100.0 * t / N);
}

// ---- 4. long runs ---------------------------------------------------------------------------
struct V3 { float x, y, z; };
static double dist(V3 a, V3 b) { return std::sqrt(std::pow((double)a.x - b.x, 2) + std::pow((double)a.y - b.y, 2) + std::pow((double)a.z - b.z, 2)); }

static void walk()
{
    // a walker: position += speed * sin/cos(angle), turning at random, turned back at a wall
    double w1 = 0, w10 = 0, w60 = 0;
    for (int run = 0; run < 200; run++) {
        float ex = 0, ez = 0, fx = 0, fz = 0, ang = rf(0, 6.28f);
        for (int i = 1; i <= 108000; i++) { // one hour at 30 frames a second
            if (i % 45 == 0) ang += rf(-1.5f, 1.5f);
            if (std::fabs(ex) > 300 || std::fabs(ez) > 300) ang = (float)std::atan2(-ex, -ez);
            float s = std::sin(ang), c = std::cos(ang), v = 1.3f;
            ex = xd_exact_mla_f(v, s, ex); ez = xd_exact_mla_f(v, c, ez);
            fx = xd_fast_mla_f(v, s, fx); fz = xd_fast_mla_f(v, c, fz);
            double d = std::hypot((double)ex - fx, (double)ez - fz);
            if (i <= 1800) w1 = std::max(w1, d);
            if (i <= 18000) w10 = std::max(w10, d);
            w60 = std::max(w60, d);
        }
    }
    printf("4a walking, same inputs, worst of 200 runs: apart by %.2e after 1 min, %.2e after 10 min, %.2e after 1 hour (units, room +-300)\n", w1, w10, w60);
}
static void camera()
{
    // x += k * (target - x): pulls both versions back together, so it cannot run away
    double w = 0, end = 0;
    for (int run = 0; run < 200; run++) {
        float e = 0, f = 0, tgt = rf(-300, 300);
        for (int i = 0; i < 108000; i++) {
            if (i % 200 == 0) tgt = rf(-300, 300);
            float k = 0.12f;
            e = xd_exact_mla_f(k, tgt - e, e); f = xd_fast_mla_f(k, tgt - f, f);
            w = std::max(w, std::fabs((double)e - f)); end = std::fabs((double)e - f);
        }
    }
    printf("4b camera easing, 200 runs of 1 hour: worst %.2e, no growth (last frame of the last run %.2e)\n", w, end);
}
// The cubic through two keys with given slopes, from the four Hermite weights.
static float hermite(bool exact, float len, float t, float p0, float p1, float d0, float d1)
{
    const float u = t / len, v = 1.0f - u;
    const float weight[4] = { v * v * (1.0f + 2.0f * u), u * u * (3.0f - 2.0f * u), u * v * v * len, -u * u * v * len };
    const float key[4] = { p0, p1, d0, d1 };
    float sum = 0;
    for (int i = 0; i < 4; i++) sum = exact ? xd_exact_mla_f(key[i], weight[i], sum) : xd_fast_mla_f(key[i], weight[i], sum);
    return sum;
}
static void keys()
{
    // a key track is evaluated from its keys each frame, so nothing carries over
    double wa = 0, wt = 0; long n = 0;
    for (int i = 0; i < 6000000; i++, n++) {
        float len = (float)(1 + r64() % 60), t = rf(0, len);
        float p0 = rf(-3.15f, 3.15f), p1 = rf(-3.15f, 3.15f), d0 = rf(-0.3f, 0.3f), d1 = rf(-0.3f, 0.3f);
        wa = std::max(wa, std::fabs((double)hermite(true, len, t, p0, p1, d0, d1) - hermite(false, len, t, p0, p1, d0, d1)));
        p0 *= 10; p1 *= 10; d0 *= 10; d1 *= 10;
        wt = std::max(wt, std::fabs((double)hermite(true, len, t, p0, p1, d0, d1) - hermite(false, len, t, p0, p1, d0, d1)));
    }
    printf("4c key-frame curves, %ld samples: worst %.2e rad on an angle, %.2e units on a +-30 offset, nothing accumulates\n", n, wa, wt);
}
static void skin()
{
    // up to 4 weighted bone matrices added cell by cell, a vertex through the sum, a 400-pixel view
    double wv = 0, wp = 0, mean = 0; const int N = 2000000;
    for (int i = 0; i < N; i++) {
        float e[4] = {0}, f[4] = {0}, w[4], sum = 0; int nb = 2 + (int)(r64() % 3);
        for (int b = 0; b < nb; b++) { w[b] = rf(0.05f, 1); sum += w[b]; }
        for (int b = 0; b < nb; b++) {
            float m[4] = { rf(-1, 1), rf(-1, 1), rf(-1, 1), rf(-60, 60) };
            for (int k = 0; k < 4; k++) { e[k] = xd_exact_mla_f(m[k], w[b] / sum, e[k]); f[k] = xd_fast_mla_f(m[k], w[b] / sum, f[k]); }
        }
        float x = rf(-10, 10), y = rf(-10, 10), z = rf(-10, 10);
        double de = (double)e[0] * x + (double)e[1] * y + (double)e[2] * z + e[3], df = (double)f[0] * x + (double)f[1] * y + (double)f[2] * z + f[3];
        double d = std::fabs(de - df); wv = std::max(wv, d); mean += d;
        wp = std::max(wp, d / (2 * 30.0 * std::tan(0.35)) * 400); // 30 units away, 40 degree view
    }
    printf("4d blended skin matrices, %d vertices: worst %.2e units, mean %.2e; at most %.1e of a pixel at 30 units\n", N, wv, mean / N, wp);
}
static void ripple()
{
    // the screen-ripple fade: a damped height field, 40 x 30, disturbed at random
    const int W = 41, H = 31; double w = 0, peak = 0;
    std::vector<float> e[2] = { std::vector<float>(W * H), std::vector<float>(W * H) }, f[2] = { e[0], e[1] };
    int s = 0; const float ac = 0.98f, da = -0.98f, nb = 0.255f;
    for (int step = 0; step < 1800; step++) {
        if (step % 20 == 0 && step < 1200) { int i = (3 + r64() % (H - 6)) * W + 3 + r64() % (W - 6); float k = rf(5, 30); e[s][i] -= k; f[s][i] -= k; }
        for (int y = 1; y < H - 1; y++) for (int x = 1; x < W - 1; x++) {
            int i = y * W + x;
            float se = e[s][i + 1] + e[s][i - 1] + e[s][i + W] + e[s][i - W], sf = f[s][i + 1] + f[s][i - 1] + f[s][i + W] + f[s][i - W];
            e[1 - s][i] = xd_exact_mla_f(nb, se, xd_exact_mla_f(ac * 0.98f, e[s][i], da * e[1 - s][i]));
            f[1 - s][i] = nb * sf + (ac * 0.98f * f[s][i] + da * f[1 - s][i]);
            w = std::max(w, std::fabs((double)e[1 - s][i] - f[1 - s][i])); peak = std::max(peak, (double)std::fabs(e[1 - s][i]));
        }
        s = 1 - s;
    }
    printf("4e ripple field, 60 s: worst height difference %.2e against a peak of %.1f\n", w, peak);
}
static void swirl()
{
    // a particle whose velocity is turned every frame: nothing pulls it back
    double w = 0;
    for (int run = 0; run < 20000; run++) {
        V3 v = { rf(-2, 2), rf(-2, 2), rf(-2, 2) }, g = v, pe = {0, 0, 0}, pf = pe; float a = rf(0, 0.3f), s = std::sin(a), c = std::cos(a);
        for (int i = 0; i < 300; i++) { // ten seconds, far longer than most effects
            V3 n = { xd_exact_mla_f(v.x, c, v.z * s), v.y, xd_exact_mla_f(-v.x, s, v.z * c) }; v = n;
            V3 m = { g.x * c + g.z * s, g.y, -g.x * s + g.z * c }; g = m;
            pe.x += v.x; pe.y += v.y; pe.z += v.z; pf.x += g.x; pf.y += g.y; pf.z += g.z;
        }
        w = std::max(w, dist(pe, pf));
    }
    printf("4f turned particles, 20000 x 10 s: worst %.2e units apart\n", w);
}
static void emitter()
{
    // count += range * rand; each whole count makes a particle, and each particle draws more
    // random numbers from the generator the battle code also uses
    struct Rng { uint32_t s; float next() { s = s * 214013u + 2531011u; return (float)(s >> 16) / 65536.0f; } };
    long parted = 0, frames = 0; const int RUNS = 20000, LEN = 1800; double first = 0;
    for (int run = 0; run < RUNS; run++) {
        Rng e = { (uint32_t)r64() }, f = e; float rate = rf(0.05f, 3), ce = 0, cf = 0;
        for (int i = 0; i < LEN; i++, frames++) {
            ce = xd_exact_mla_f(rate, e.next(), ce); while (ce >= 1) { ce -= 1; e.next(); e.next(); e.next(); }
            cf = xd_fast_mla_f(rate, f.next(), cf); while (cf >= 1) { cf -= 1; f.next(); f.next(); f.next(); }
            if (e.s != f.s) { parted++; first += i; break; }
        }
    }
    printf("4g emitters sharing the battle's random numbers: %ld of %d one-minute runs left the console's sequence (1 in %.0f frames)\n",
           parted, RUNS, parted ? (double)frames / parted : 0.0);
}

int main()
{
    part1(); part2(); part3(); walk(); camera(); keys(); skin(); ripple(); swirl(); emitter();
    puts(fails ? "FAIL" : "PASS");
    return fails != 0;
}
