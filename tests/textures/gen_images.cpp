#include "gen_images.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace xd::tex::gen {

namespace {

Bitmap blank(u32 w, u32 h)
{
    Bitmap b;
    b.w = w;
    b.h = h;
    b.px.resize(std::size_t(w) * h);
    return b;
}
u8 byte(double v)
{
    return u8(v < 0 ? 0 : v > 255 ? 255 : v + 0.5);
}
double cell(s32 x, s32 y, u32 seed)
{
    u32 h = u32(x) * 1408402875u + u32(y) * 238755725u + seed * 62096995u;
    h = (h ^ h >> 13) * 1583992811u;
    return double((h ^ h >> 16) & 0xFFFF) / 65535.0;
}
double noise(double x, double y, u32 seed)
{
    const double fx = std::floor(x), fy = std::floor(y);
    double u = x - fx, v = y - fy;
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    const s32 i = s32(fx), j = s32(fy);
    const double a = cell(i, j, seed), b = cell(i + 1, j, seed), c = cell(i, j + 1, seed), d = cell(i + 1, j + 1, seed);
    return (a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v;
}
double octaves(double x, double y, u32 seed, u32 n)
{
    double sum = 0, size = 0.5;
    for (u32 i = 0; i < n; i++) {
        sum += noise(x, y, seed + i) * size;
        x *= 2;
        y *= 2;
        size /= 2;
    }
    return sum;
}
double step(double edge, double soft, double v)  // 0 below, 1 above
{
    return std::min(1.0, std::max(0.0, (v - edge) / soft + 0.5));
}

u32 down(u32 v, u32 top)
{
    return (v * top + 127) / 255;
}
u16 to16(Rgba c, GxTlutFormat f)
{
    switch (f) {
    case GxTlutFormat::IA8: return u16(c.a << 8 | c.r);
    case GxTlutFormat::RGB565: return u16(down(c.r, 31) << 11 | down(c.g, 63) << 5 | down(c.b, 31));
    default: break;
    }
    const u32 a = down(c.a, 7);
    return a == 7 ? u16(0x8000 | down(c.r, 31) << 10 | down(c.g, 31) << 5 | down(c.b, 31))
                  : u16(a << 12 | down(c.r, 15) << 8 | down(c.g, 15) << 4 | down(c.b, 15));
}

// CMPR from the box around the colors, shrunk a little: what a plain compressor makes
void cmprBlock(const Rgba px[16], u8* out)
{
    s32 lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0}, mean[3] = {0, 0, 0}, n = 0;
    bool clear = false;
    for (u32 i = 0; i < 16; i++) {
        if (px[i].a < 128) {
            clear = true;
            continue;
        }
        const s32 c[3] = {px[i].r, px[i].g, px[i].b};
        n++;
        for (u32 k = 0; k < 3; k++) {
            lo[k] = std::min(lo[k], c[k]);
            hi[k] = std::max(hi[k], c[k]);
            mean[k] += c[k];
        }
    }
    if (!n) {
        const u8 none[8] = {0, 0, 0, 0, 255, 255, 255, 255};
        std::copy(none, none + 8, out);
        return;
    }
    s32 cov[3] = {0, 0, 0};  // signs of red and blue against green
    for (u32 i = 0; i < 16; i++) {
        const s32 c[3] = {px[i].r, px[i].g, px[i].b};
        for (u32 k = 0; k < 3 && px[i].a >= 128; k++) {
            cov[k] += (c[k] - mean[k] / n) * (c[1] - mean[1] / n);
        }
    }
    Rgba e[2];
    s32 a[3], b[3];
    for (u32 k = 0; k < 3; k++) {
        const s32 inset = (hi[k] - lo[k]) / 16;
        a[k] = cov[k] < 0 ? lo[k] + inset : hi[k] - inset;
        b[k] = cov[k] < 0 ? hi[k] - inset : lo[k] + inset;
    }
    e[0] = {u8(a[0]), u8(a[1]), u8(a[2]), 255};
    e[1] = {u8(b[0]), u8(b[1]), u8(b[2]), 255};
    u16 c0 = to16(e[0], GxTlutFormat::RGB565), c1 = to16(e[1], GxTlutFormat::RGB565);
    if (clear ? c0 > c1 : c0 < c1) {
        std::swap(c0, c1);
    }
    u8 head[8] = {u8(c0 >> 8), u8(c0), u8(c1 >> 8), u8(c1), 0x1B, 0x1B, 0x1B, 0x1B};
    Rgba pal[16];
    gxCmprBlock(head, pal);  // indices 0 1 2 3 in the first row
    for (u32 y = 0; y < 4; y++) {
        u32 bits = 0;
        for (u32 x = 0; x < 4; x++) {
            const Rgba c = px[y * 4 + x];
            u32 best = 0, low = ~0u;
            for (u32 i = 0; i < 4; i++) {
                if ((pal[i].a < 128) != (c.a < 128)) {
                    continue;
                }
                const s32 dr = c.r - pal[i].r, dg = c.g - pal[i].g, db = c.b - pal[i].b;
                const u32 d = u32(dr * dr + dg * dg + db * db);
                if (d < low) {
                    low = d;
                    best = i;
                }
            }
            bits = bits << 2 | (c.a < 128 ? 3 : best);
        }
        head[4 + y] = u8(bits);
    }
    std::copy(head, head + 8, out);
}

template <class Fn>
Bitmap paint(u32 w, u32 h, Fn fn)
{
    Bitmap b = blank(w, h);
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            b.at(x, y) = fn((x + 0.5) / w, (y + 0.5) / h);
        }
    }
    return b;
}

}  // namespace

std::vector<u8> randomBytes(std::size_t n, u32 seed)
{
    Random r(seed);
    std::vector<u8> v(n);
    for (u8& b : v) {
        b = u8(r.next() >> 11);
    }
    return v;
}

Bitmap ground(u32 w, u32 h, u32 seed)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const double n = octaves(x * 8, y * 8, seed, 6), m = octaves(x * 4 + 9, y * 4, seed + 50, 3);
        const double l = 60 + 150 * n;
        return {byte(l * (0.95 + 0.25 * m)), byte(l * 0.85), byte(l * (0.75 - 0.4 * m)), 255};
    });
}
Bitmap sky(u32 w, u32 h)
{
    return paint(w, h, [](double x, double y) -> Rgba {
        return {byte(60 + 150 * y + 10 * x), byte(110 + 110 * y), byte(200 + 50 * y - 15 * x), 255};
    });
}
Bitmap skin(u32 w, u32 h, u32 seed)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const double wob = octaves(x * 3, y * 3, seed, 2) * 0.35;
        const double belly = step(0.30, 0.02, std::hypot(x - 0.5, y - 0.62) + wob - 0.12);
        const double shade = 0.78 + 0.3 * noise(x * 2, y * 2, seed + 9);
        const double line = 1 - 0.75 * (1 - step(0.012, 0.014, std::fabs(y - 0.25 - 0.1 * std::sin(x * 9))));
        return {byte((240 * (1 - belly) + 235 * belly) * shade * line),
                byte((225 * (1 - belly) + 130 * belly) * shade * line),
                byte((180 * (1 - belly) + 45 * belly) * shade * line), 255};
    });
}
Bitmap eye(u32 w, u32 h)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const double soft = 1.2 / w, d = std::hypot(x - 0.5, y - 0.5), g = std::hypot(x - 0.42, y - 0.38);
        const double white = 1 - step(0.42, soft, d), iris = 1 - step(0.27, soft, d), pupil = 1 - step(0.13, soft, d);
        const double gleam = 1 - step(0.07, soft, g);
        double c[3] = {20, 20, 60};
        const double w3[3] = {250, 250, 250}, i3[3] = {210, 20, 30}, p3[3] = {10, 10, 10};
        for (int k = 0; k < 3; k++) {
            c[k] += (w3[k] - c[k]) * white;
            c[k] += (i3[k] - c[k]) * iris;
            c[k] += (p3[k] - c[k]) * pupil;
            c[k] += (255 - c[k]) * gleam;
        }
        return {byte(c[0]), byte(c[1]), byte(c[2]), 255};
    });
}
Bitmap leaves(u32 w, u32 h, u32 seed)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const double n = octaves(x * 6, y * 6, seed, 4), l = 0.6 + 0.8 * octaves(x * 12, y * 12, seed + 7, 3);
        return {byte(60 * l), byte(140 * l), byte(40 * l), u8(n > 0.45 ? 255 : 0)};
    });
}
Bitmap icon(u32 w, u32 h)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const double soft = 2.5 / w, d = std::max(std::fabs(x - 0.5), std::fabs(y - 0.5));
        const double body = 1 - step(0.36, soft, d), alpha = 1 - step(0.45, 4.0 / w, d);
        const bool half = x + y > 1;
        return {byte(body * (half ? 255 : 30)), byte(body * (half ? 200 : 90)), byte(body * (half ? 20 : 220)),
                byte(255 * alpha)};
    });
}
Bitmap glow(u32 w, u32 h)
{
    return paint(w, h, [](double x, double y) -> Rgba {
        const double d = std::min(1.0, 2 * std::hypot(x - 0.5, y - 0.5));
        return {255, 255, 255, byte(255 * (1 - d) * (1 - d))};
    });
}
Bitmap text(u32 w, u32 h, u32 seed)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const double n = std::fabs(noise(x * w / 6, y * h / 9, seed) - 0.5);
        const u8 v = u8(u32(15.999 * (1 - step(0.09, 0.08, n))) * 17);
        return {v, v, v, v};
    });
}
Bitmap metal(u32 w, u32 h, u32 seed)
{
    return paint(w, h, [&](double x, double y) -> Rgba {
        const u8 v = byte(90 + 120 * octaves(x * 3, y * 40, seed, 4));
        return {v, v, v, 255};
    });
}

std::vector<u8> gxEncode(const Bitmap& b, GxFormat f)
{
    const GxBlock blk = gxBlock(f);
    std::vector<u8> out(gxLevelBytes(f, b.w, b.h));
    u8* o = out.data();
    for (u32 by = 0; by < b.h; by += blk.h) {
        for (u32 bx = 0; bx < b.w; bx += blk.w, o += blk.bytes) {
            Rgba px[64];
            for (u32 y = 0; y < blk.h; y++) {
                for (u32 x = 0; x < blk.w; x++) {
                    px[y * blk.w + x] = b.at(std::min(bx + x, b.w - 1), std::min(by + y, b.h - 1));
                }
            }
            const u32 n = u32(blk.w) * blk.h;
            for (u32 i = 0; i < n && f != GxFormat::CMPR; i++) {
                const Rgba c = px[i];
                switch (f) {
                case GxFormat::I4: o[i >> 1] = u8(o[i >> 1] | down(c.r, 15) << (i & 1 ? 0 : 4)); break;
                case GxFormat::I8: o[i] = c.r; break;
                case GxFormat::IA4: o[i] = u8(down(c.a, 15) << 4 | down(c.r, 15)); break;
                case GxFormat::RGBA8:
                    o[i * 2] = c.a;
                    o[i * 2 + 1] = c.r;
                    o[32 + i * 2] = c.g;
                    o[33 + i * 2] = c.b;
                    break;
                default: {
                    const u16 v = to16(c, f == GxFormat::IA8      ? GxTlutFormat::IA8
                                          : f == GxFormat::RGB565 ? GxTlutFormat::RGB565
                                                                  : GxTlutFormat::RGB5A3);
                    o[i * 2] = u8(v >> 8);
                    o[i * 2 + 1] = u8(v);
                    break;
                }
                }
            }
            for (u32 sub = 0; sub < 4 && f == GxFormat::CMPR; sub++) {
                Rgba q[16];
                for (u32 i = 0; i < 16; i++) {
                    q[i] = px[((sub >> 1) * 4 + (i >> 2)) * 8 + (sub & 1) * 4 + (i & 3)];
                }
                cmprBlock(q, o + sub * 8);
            }
        }
    }
    return out;
}

Palettized gxPalettize(const Bitmap& b, GxFormat f, GxTlutFormat tf)
{
    // The most frequent 16-bit values, everything else to the nearest of them
    std::map<u16, u32> seen;
    for (const Rgba& c : b.px) {
        seen[to16(c, tf)]++;
    }
    std::vector<std::pair<u32, u16>> order;
    for (const auto& e : seen) {
        order.push_back({e.second, e.first});
    }
    std::sort(order.rbegin(), order.rend());
    const u32 limit = f == GxFormat::C14X2 ? 1024 : gxPaletteLimit(f);
    if (order.size() > limit) {
        order.resize(limit);
    }
    Palettized p;
    p.entries = u32(order.size());
    std::vector<Rgba> colors;
    for (const auto& e : order) {
        p.tlut.push_back(u8(e.second >> 8));
        p.tlut.push_back(u8(e.second));
        colors.push_back(gxTexel16(tf, e.second));
    }
    const auto nearest = [&](Rgba c) {
        u32 best = 0, low = ~0u;
        for (u32 i = 0; i < colors.size(); i++) {
            const s32 dr = c.r - colors[i].r, dg = c.g - colors[i].g, db = c.b - colors[i].b, da = c.a - colors[i].a;
            const u32 d = u32(dr * dr + dg * dg + db * db + 2 * da * da);
            if (d < low) {
                low = d;
                best = i;
            }
        }
        return best;
    };
    const GxBlock blk = gxBlock(f);
    p.texels.assign(gxLevelBytes(f, b.w, b.h), 0);
    u8* o = p.texels.data();
    for (u32 by = 0; by < b.h; by += blk.h) {
        for (u32 bx = 0; bx < b.w; bx += blk.w, o += blk.bytes) {
            for (u32 i = 0; i < u32(blk.w) * blk.h; i++) {
                const u32 v = nearest(b.at(std::min(bx + i % blk.w, b.w - 1), std::min(by + i / blk.w, b.h - 1)));
                if (f == GxFormat::C4) {
                    o[i >> 1] = u8(o[i >> 1] | v << (i & 1 ? 0 : 4));
                } else if (f == GxFormat::C8) {
                    o[i] = u8(v);
                } else {
                    o[i * 2] = u8(v >> 8);
                    o[i * 2 + 1] = u8(v);
                }
            }
        }
    }
    return p;
}

Bitmap shrink(const Bitmap& b)
{
    Bitmap o = blank(std::max<u32>(1, b.w / 2), std::max<u32>(1, b.h / 2));
    for (u32 y = 0; y < o.h; y++) {
        for (u32 x = 0; x < o.w; x++) {
            u32 s[4] = {0, 0, 0, 0};
            for (u32 i = 0; i < 4; i++) {
                const Rgba& c = b.at(std::min(x * 2 + (i & 1), b.w - 1), std::min(y * 2 + (i >> 1), b.h - 1));
                s[0] += c.r;
                s[1] += c.g;
                s[2] += c.b;
                s[3] += c.a;
            }
            o.at(x, y) = {u8(s[0] / 4), u8(s[1] / 4), u8(s[2] / 4), u8(s[3] / 4)};
        }
    }
    return o;
}

std::vector<u8> gxEncodeChain(const Bitmap& b, GxFormat f, u32 levels)
{
    std::vector<u8> out;
    Bitmap cur = b;
    for (u32 l = 0; l < levels; l++) {
        const std::vector<u8> e = gxEncode(cur, f);
        out.insert(out.end(), e.begin(), e.end());
        cur = shrink(cur);
    }
    return out;
}

}  // namespace xd::tex::gen
