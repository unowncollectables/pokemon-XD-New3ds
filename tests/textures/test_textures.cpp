// Tests for the texture path. No arguments: all of them; exit code 1 if any check fails.
// `--part K N` runs every Nth of them from the Kth on (0-based), to spread them over cores.
// `--dump DIR` writes random GX data and what the decoder makes of it for check_decoder.py.
#include "gen_images.h"
#include "tex_cache.h"
#include "../small_stack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <utility>

using namespace xd::tex;
using namespace xd::tex::gen;

namespace {

u32 g_checks, g_failed;

void check(bool ok, const char* what, const char* file, int line)
{
    g_checks++;
    if (!ok) {
        g_failed++;
        if (g_failed <= 40) {
            std::printf("  FAILED %s:%d: %s\n", file, line, what);
        }
    }
}
#define CHECK(c) check((c), #c, __FILE__, __LINE__)

const GxFormat kAll[] = {GxFormat::I4,    GxFormat::I8, GxFormat::IA4, GxFormat::IA8,   GxFormat::RGB565, GxFormat::RGB5A3,
                         GxFormat::RGBA8, GxFormat::C4, GxFormat::C8,  GxFormat::C14X2, GxFormat::CMPR};
const GxTlutFormat kTluts[] = {GxTlutFormat::IA8, GxTlutFormat::RGB565, GxTlutFormat::RGB5A3};

// GX data in memory of exactly the size it needs, so that the address sanitizer sees any read beyond it
struct Data {
    std::vector<u8> texels, tlut;
    GxImage img;
};
Data randomImage(GxFormat f, u32 w, u32 h, u32 levels, GxTlutFormat tf, u32 entries, u32 seed)
{
    Data d;
    d.texels = randomBytes(gxChainBytes(f, w, h, levels), seed);
    d.img.width = u16(w);
    d.img.height = u16(h);
    d.img.format = f;
    d.img.levels = u8(levels);
    if (gxIsPaletted(f)) {
        d.tlut = randomBytes(entries * 2, seed + 1);
        d.img.tlutEntries = entries;
        d.img.tlutFormat = tf;
        if (f == GxFormat::C14X2) {  // indices the palette has
            for (std::size_t i = 0; i < d.texels.size(); i += 2) {
                const u32 v = (u32(d.texels[i]) << 8 | d.texels[i + 1]) % entries;
                d.texels[i] = u8(v >> 8);
                d.texels[i + 1] = u8(v);
            }
        }
    }
    d.img.data = d.texels.data();
    d.img.bytes = d.texels.size();
    d.img.tlut = d.tlut.empty() ? nullptr : d.tlut.data();
    return d;
}
Data fromPicture(const Bitmap& b, GxFormat f, u32 levels = 1)
{
    Data d;
    d.texels = gxEncodeChain(b, f, levels);
    d.img.data = d.texels.data();
    d.img.bytes = d.texels.size();
    d.img.width = u16(b.w);
    d.img.height = u16(b.h);
    d.img.format = f;
    d.img.levels = u8(levels);
    return d;
}

Rgba firstTexel(GxFormat f, std::vector<u8> bytes, u32 x = 0, u32 y = 0, u32 w = 8, u32 h = 8)
{
    bytes.resize(gxLevelBytes(f, w, h));
    GxImage img;
    img.data = bytes.data();
    img.bytes = bytes.size();
    img.width = u16(w);
    img.height = u16(h);
    img.format = f;
    Bitmap b;
    CHECK(gxDecode(img, 0, b) == DecodeResult::Ok);
    return b.at(x, y);
}

// ---- GX formats: values worked out by hand from the format's bit layout ----

void testGxByHand()
{
    CHECK((firstTexel(GxFormat::I4, {0x1F}) == Rgba{0x11, 0x11, 0x11, 0x11}));
    CHECK((firstTexel(GxFormat::I4, {0x1F}, 1) == Rgba{255, 255, 255, 255}));
    CHECK((firstTexel(GxFormat::I8, {0x5A}) == Rgba{0x5A, 0x5A, 0x5A, 0x5A}));
    CHECK((firstTexel(GxFormat::IA4, {0xA3}) == Rgba{0x33, 0x33, 0x33, 0xAA}));
    CHECK((firstTexel(GxFormat::IA8, {0x40, 0x80}) == Rgba{0x80, 0x80, 0x80, 0x40}));
    CHECK((firstTexel(GxFormat::RGB565, {0xF8, 0x00}) == Rgba{255, 0, 0, 255}));
    CHECK((firstTexel(GxFormat::RGB565, {0x04, 0x10}) == Rgba{0, 130, 132, 255}));  // g 32, b 16
    CHECK((firstTexel(GxFormat::RGB5A3, {0xFC, 0x00}) == Rgba{255, 0, 0, 255}));
    CHECK((firstTexel(GxFormat::RGB5A3, {0x31, 0x23}) == Rgba{0x11, 0x22, 0x33, 109}));
    CHECK((firstTexel(GxFormat::RGB5A3, {0x0F, 0xFF}) == Rgba{255, 255, 255, 0}));
    std::vector<u8> rgba(64);
    rgba[0] = 1, rgba[1] = 2, rgba[32] = 3, rgba[33] = 4;
    CHECK((firstTexel(GxFormat::RGBA8, rgba) == Rgba{2, 3, 4, 1}));

    // where the second block begins
    std::vector<u8> far(64);
    far[32] = 0xF0;
    CHECK(firstTexel(GxFormat::I4, far, 8, 0, 16, 8).r == 255);
    CHECK(firstTexel(GxFormat::I8, far, 8, 0, 16, 4).r == 0xF0);
    CHECK(firstTexel(GxFormat::I8, far, 0, 4, 8, 8).r == 0xF0);
    CHECK(firstTexel(GxFormat::IA8, far, 4, 0, 8, 4).a == 0xF0);

    // CMPR: red to blue, one texel of each index, then the form with a transparent entry
    const std::vector<u8> four = {0xF8, 0x00, 0x00, 0x1F, 0x1B, 0, 0, 0}, three = {0x00, 0x1F, 0xF8, 0x00, 0x1B, 0, 0, 0};
    CHECK((firstTexel(GxFormat::CMPR, four, 0) == Rgba{255, 0, 0, 255}));
    CHECK((firstTexel(GxFormat::CMPR, four, 1) == Rgba{0, 0, 255, 255}));
    CHECK((firstTexel(GxFormat::CMPR, four, 2) == Rgba{159, 0, 95, 255}));
    CHECK((firstTexel(GxFormat::CMPR, four, 3) == Rgba{95, 0, 159, 255}));
    CHECK((firstTexel(GxFormat::CMPR, three, 2) == Rgba{127, 0, 127, 255}));
    CHECK((firstTexel(GxFormat::CMPR, three, 3) == Rgba{127, 0, 127, 0}));
    std::vector<u8> sub(32);
    sub[8] = 0xFF, sub[9] = 0xFF;  // the second sub-block is the upper right one
    CHECK(firstTexel(GxFormat::CMPR, sub, 4, 0).r == 255 && firstTexel(GxFormat::CMPR, sub, 0, 4).r == 0);
}

void testGxSizes()
{
    CHECK(gxLevelBytes(GxFormat::I4, 512, 512) == 131072);  // the text textures
    CHECK(gxLevelBytes(GxFormat::C8, 42, 84) == 6 * 21 * 32);
    CHECK(gxLevelBytes(GxFormat::RGBA8, 5, 5) == 256);
    CHECK(gxChainBytes(GxFormat::CMPR, 16, 16, 5) == 128 + 32 + 32 + 32 + 32);
    CHECK(gxLevelsFor(64, 32, true, 10.0f) == 7);
    CHECK(gxLevelsFor(64, 32, true, 2.5f) == 4);
    CHECK(gxLevelsFor(64, 32, true, 0.0f) == 1);
    CHECK(gxLevelsFor(64, 32, false, 5.0f) == 1);
    CHECK(!gxFormatValid(7) && !gxFormatValid(11) && !gxFormatValid(0x27) && gxFormatValid(14));
    CHECK(picaMaxLevels(256, 64) == 4 && picaMaxLevels(8, 1024) == 1);
    CHECK(picaChainBytes(PicaFormat::ETC1, 64, 64, 4) == 2048 + 512 + 128 + 32);
}

// ---- PICA layout, by hand ----

void testPicaByHand()
{
    Bitmap b;
    b.w = b.h = 16;
    b.px.resize(256);
    for (u32 y = 0; y < 16; y++) {
        for (u32 x = 0; x < 16; x++) {
            b.at(x, y) = {u8(x), u8(y), 0x77, 0x99};
        }
    }
    std::vector<u8> out(16 * 16 * 4);
    picaEncodeLevel(b, PicaFormat::RGBA8, EtcEffort::Fast, false, out.data());
    const auto at = [&](u32 i) { return std::array<u32, 2>{out[i * 4 + 3], out[i * 4 + 2]}; };
    CHECK(out[0] == 0x99 && out[1] == 0x77);           // A B G R in memory
    CHECK((at(0) == std::array<u32, 2>{0, 15}));       // the first texel is the bottom left one
    CHECK((at(1) == std::array<u32, 2>{1, 15}));
    CHECK((at(2) == std::array<u32, 2>{0, 14}));
    CHECK((at(4) == std::array<u32, 2>{2, 15}));
    CHECK((at(8) == std::array<u32, 2>{0, 13}));
    CHECK((at(63) == std::array<u32, 2>{7, 8}));
    CHECK((at(64) == std::array<u32, 2>{8, 15}));      // next tile: to the right
    CHECK((at(128) == std::array<u32, 2>{0, 7}));      // then up

    const auto one = [](PicaFormat f, Rgba c) {
        Bitmap s;
        s.w = s.h = 8;
        s.px.assign(64, c);
        s.at(1, 7) = {255, 255, 255, 255};
        std::vector<u8> o(picaLevelBytes(f, 8, 8));
        picaEncodeLevel(s, f, EtcEffort::Fast, false, o.data());
        return o;
    };
    CHECK(one(PicaFormat::RGB565, {255, 0, 0, 255})[1] == 0xF8);
    CHECK(one(PicaFormat::RGBA5551, {0, 0, 0, 255})[0] == 0x01);
    CHECK(one(PicaFormat::RGBA4, {0x11, 0x22, 0x33, 0x44})[0] == 0x34 && one(PicaFormat::RGBA4, {0x11, 0x22, 0x33, 0x44})[1] == 0x12);
    CHECK(one(PicaFormat::LA8, {0x12, 0x12, 0x12, 0x34})[0] == 0x34 && one(PicaFormat::LA8, {0x12, 0x12, 0x12, 0x34})[1] == 0x12);
    CHECK(one(PicaFormat::LA4, {0x55, 0x55, 0x55, 0xAA})[0] == 0x5A);
    CHECK(one(PicaFormat::L4, {0x55, 0x55, 0x55, 0xAA})[0] == 0xF5);  // the first texel in the low half
    CHECK(one(PicaFormat::A4, {0x55, 0x55, 0x55, 0xAA})[0] == 0xFA);
    CHECK(one(PicaFormat::RGB8, {1, 2, 3, 4})[0] == 3 && one(PicaFormat::RGB8, {1, 2, 3, 4})[2] == 1);
    CHECK((one(PicaFormat::ETC1A4, {0, 0, 0, 0x66})[0] & 15) == 6 && one(PicaFormat::ETC1A4, {0, 0, 0, 0x66})[2] == 0x6F);  // texel (1, 0) is the fifth: column by column

    std::set<u32> seen;
    for (u32 i = 0; i < 64; i++) {
        seen.insert(picaTilePos(i & 7, i >> 3));
    }
    CHECK(seen.size() == 64 && *seen.rbegin() == 63);

    // Every value a format can hold comes back as it was
    for (u32 v = 0; v < 65536; v++) {
        for (const PicaFormat f : {PicaFormat::RGB565, PicaFormat::RGBA5551, PicaFormat::RGBA4, PicaFormat::LA8}) {
            Bitmap t;
            u8 raw[128] = {u8(v), u8(v >> 8)};
            picaDecodeLevel(raw, f, 8, 8, AlphaFrom::Texture, t);
            if (picaTexel(f, t.at(0, 7)) != v) {
                CHECK(!"16-bit texel round trip");
                return;
            }
        }
        v += v % 7;  // about a quarter of them, unevenly spread
    }
}

// ---- ETC1 ----

// Making a texture must not need more stack than a draw may still have left.
void testStack()
{
    std::size_t most = 0, size = 0;
    const std::vector<u8> data(gxLevelBytes(GxFormat::CMPR, 64, 64), 0x5A);
    GxImage img;
    img.data = data.data();
    img.bytes = u32(data.size());
    img.width = img.height = 64;
    img.format = GxFormat::CMPR;
    DirectPlan plan;
    CHECK(planDirect(img, GxSampler(), Policy(), false, plan) == DecodeResult::Ok);
    CHECK(plan.format == PicaFormat::ETC1 || plan.format == PicaFormat::ETC1A4);
    std::vector<u8> out(directBytes(plan));
    for (const EtcEffort effort : {EtcEffort::Fast, EtcEffort::Best}) {
        const small_stack::Use use = small_stack::run(4 * 1024, [&] { runDirect(img, plan, effort, out.data()); });
        most = std::max(most, use.used);
        size = use.size;
    }
    std::printf("  ETC1: %zu of %zu bytes of stack\n", most, size);
}

void testEtc1()
{
    Etc1Encoder encoder;
    // Individual mode, worked out from the specification: left half base 0x88,0x44,0x00 table 1, right half base
    // 0x44,0xCC,0xFF table 7, texel a (0,0) index 3, texel m (3,0) index 1, texel h (1,3) index 2, others 0
    u64 v = 0x844C0Full << 40 | u64(1) << 37 | u64(7) << 34;
    v |= u64(1) << 16 | u64(1) << 0;   // a: -17
    v |= u64(1) << 12;                 // m: +183
    v |= u64(1) << (16 + 7);           // h: -5
    Rgba px[16];
    etc1Decode(v, px);
    CHECK((px[0] == Rgba{0x88 - 17, 0x44 - 17, 0, 255}));
    CHECK((px[1] == Rgba{0x88 + 5, 0x44 + 5, 5, 255}));
    CHECK((px[3 * 4 + 1] == Rgba{0x88 - 5, 0x44 - 5, 0, 255}));
    CHECK((px[3] == Rgba{0x44 + 183, 255, 255, 255}));
    CHECK((px[2] == Rgba{0x44 + 47, 0xCC + 47, 255, 255}));
    // Differential, turned over: base 16,31,0 and deltas -4,-1,+3, table 0 above and 2 below
    v = u64(16 << 3 | 4) << 56 | u64(31 << 3 | 7) << 48 | u64(0 << 3 | 3) << 40 | u64(0) << 37 | u64(2) << 34 |
        u64(1) << 33 | u64(1) << 32;
    etc1Decode(v, px);
    CHECK((px[0] == Rgba{134, 255, 2, 255}));
    CHECK((px[4 + 3] == Rgba{134, 255, 2, 255}));
    CHECK((px[8] == Rgba{99 + 9, 247 + 8, 24 + 9, 255}));

    const auto error = [](const Rgba* a, const Rgba* b) {
        u64 e = 0;
        for (u32 i = 0; i < 16; i++) {
            const s32 r = a[i].r - b[i].r, g = a[i].g - b[i].g, c = a[i].b - b[i].b;
            e += u64(r * r + g * g + c * c);
        }
        return e;
    };
    // Blocks that ETC1 can hold exactly come back exactly at Best
    Random rnd(5);
    u32 exact = 0;
    u64 sums[3] = {0, 0, 0};
    for (u32 n = 0; n < 600; n++) {
        Rgba want[16], got[16];
        if (n < 300) {  // one flat color of 5 bits, off by the smallest modifier
            const s32 q[3] = {s32(rnd.below(30)) + 1, s32(rnd.below(30)) + 1, s32(rnd.below(30)) + 1};
            const s32 m = rnd.below(2) ? 2 : -2;
            const auto c = [&](s32 k) { return u8((q[k] << 3 | q[k] >> 2) + m); };
            for (Rgba& p : want) {
                p = {c(0), c(1), c(2), 255};
            }
            etc1Decode(encoder.encode(want, EtcEffort::Best), got);
            exact += error(want, got) == 0;
        } else {
            const Rgba base = {u8(rnd.below(256)), u8(rnd.below(256)), u8(rnd.below(256)), 255};
            const u32 span = 1 + rnd.below(90);
            for (Rgba& p : want) {
                const auto j = [&](u8 x) { return u8(std::min(255u, x + rnd.below(span))); };
                p = {j(base.r), j(base.g), j(base.b), 255};
            }
            u64 e[3];
            for (u32 k = 0; k < 3; k++) {
                etc1Decode(encoder.encode(want, EtcEffort(k)), got);
                e[k] = error(want, got);
                sums[k] += e[k];
            }
            CHECK(e[1] <= e[0] && e[2] <= e[1]);  // more effort is never worse
        }
    }
    CHECK(exact == 300);
    std::printf("  ETC1 squared error on random blocks: fast %llu, normal %.1f%%, best %.1f%%\n",
                static_cast<unsigned long long>(sums[0]), 100.0 * double(sums[1]) / double(sums[0]), 100.0 * double(sums[2]) / double(sums[0]));
    // Alpha 0 texels left out
    Rgba part[16], got[16];
    for (u32 i = 0; i < 16; i++) {
        part[i] = i & 1 ? Rgba{255, 0, 255, 0} : Rgba{41, 82, 123, 255};
    }
    etc1Decode(encoder.encode(part, EtcEffort::Best, true), got);
    for (u32 i = 0; i < 16; i += 2) {
        CHECK(std::abs(got[i].r - 41) <= 4 && std::abs(got[i].g - 82) <= 4 && std::abs(got[i].b - 123) <= 4);
    }
}

// ---- the quick way against decode + encode ----

Bitmap padded(const Bitmap& b, u32 w, u32 h)
{
    Bitmap o;
    o.w = w;
    o.h = h;
    o.px.resize(std::size_t(w) * h);
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            o.at(x, y) = b.at(std::min(x, b.w - 1), std::min(y, b.h - 1));
        }
    }
    return o;
}

void testDirect()
{
    const u32 sizes[][2] = {{8, 8}, {64, 32}, {16, 128}, {42, 84}, {20, 12}, {9, 9}, {30, 61}, {640, 480}, {4, 4}, {1, 1}};
    u32 seed = 100;
    for (const GxFormat f : kAll) {
        for (const GxTlutFormat tf : kTluts) {
            if (!gxIsPaletted(f) && tf != GxTlutFormat::IA8) {
                continue;
            }
            for (const auto& size : sizes) {
                for (u32 mode = 0; mode < 4; mode++) {
                    const bool pow2 = !(size[0] & (size[0] - 1)) && !(size[1] & (size[1] - 1));
                    const u32 levels = pow2 ? gxLevelsFor(size[0], size[1], true, 10) : 1;
                    const Data d = randomImage(f, size[0], size[1], levels, tf,
                                               f == GxFormat::C14X2 ? 700 : gxPaletteLimit(f), seed++);
                    Policy p;
                    p.alphaFromRed = mode & 1;
                    p.etc1 = mode & 2;
                    p.effort = EtcEffort::Fast;
                    PicaTexture t;
                    CHECK(convertDirect(d.img, GxSampler{}, p, t) == DecodeResult::Ok);
                    CHECK(t.levels <= levels && t.data.size() == picaChainBytes(t.format, t.width, t.height, t.levels));
                    std::size_t at = 0;
                    for (u32 l = 0; l < t.levels; l++) {
                        Bitmap want, got;
                        CHECK(gxDecode(d.img, l, want) == DecodeResult::Ok);
                        const u32 w = u32(t.width) >> l, h = u32(t.height) >> l;
                        want = padded(want, w, h);
                        // Byte for byte what the plain route makes
                        std::vector<u8> plain(picaLevelBytes(t.format, w, h));
                        picaEncodeLevel(want, t.format, EtcEffort::Fast, false, plain.data());
                        CHECK(std::memcmp(plain.data(), t.data.data() + at, plain.size()) == 0);
                        picaDecodeLevel(t.data.data() + at, t.format, w, h, t.alphaFrom, got);
                        const ErrorStats e = compareBitmaps(want, got, true);
                        switch (f) {
                        case GxFormat::I4:
                        case GxFormat::I8:
                        case GxFormat::IA4:
                        case GxFormat::IA8:
                        case GxFormat::RGB565:
                        case GxFormat::RGBA8: CHECK(e.exact); break;
                        case GxFormat::C4:
                        case GxFormat::C8:
                        case GxFormat::C14X2: CHECK(tf == GxTlutFormat::RGB5A3 || e.exact); break;
                        default: break;
                        }
                        at += plain.size();
                    }
                }
            }
        }
    }
}

void testRgb5a3Choice()
{
    const auto make = [](std::vector<u16> kinds) {
        Data d = randomImage(GxFormat::RGB5A3, 32, 32, 1, GxTlutFormat::IA8, 0, 7);
        Random r(3);
        for (std::size_t i = 0; i < d.texels.size(); i += 2) {
            const u16 v = kinds[r.below(u32(kinds.size()))];
            d.texels[i] = u8((v >> 8) | (d.texels[i] & (v & 0x8000 ? 0x7F : 0x0F)));
        }
        d.img.data = d.texels.data();
        return d;
    };
    const struct {
        std::vector<u16> kinds;
        PicaFormat want;
        bool exact;
    } cases[] = {
        {{0x8000}, PicaFormat::RGBA5551, true},           // opaque only
        {{0x7000, 0x0000}, PicaFormat::RGBA4, true},      // 4-bit colors, alpha on or off
        {{0x8000, 0x0000}, PicaFormat::RGBA5551, false},  // cut-out: only the hidden colors change
        {{0x3000, 0x5000}, PicaFormat::RGBA4, false},     // soft alpha: alpha off by 8 at most
        {{0x8000, 0x3000}, PicaFormat::RGBA4, false},     // both: 5-bit colors lose a bit
    };
    for (const auto& c : cases) {
        const Data d = make(c.kinds);
        PicaTexture t;
        CHECK(convertDirect(d.img, GxSampler{}, Policy{}, t) == DecodeResult::Ok);
        CHECK(t.format == c.want);
        Bitmap want, got;
        gxDecode(d.img, 0, want);
        picaDecodeLevel(t.data.data(), t.format, 32, 32, t.alphaFrom, got);
        const ErrorStats e = compareBitmaps(want, got, true);
        CHECK(e.exact == c.exact && e.maxAlpha <= 8);
        // The offline way at Exact finds something without any error for every one of them
        Policy p;
        p.goal = Policy::Goal::Exact;
        ConvertReport rep;
        CHECK(convertBest(d.img, GxSampler{}, p, t, &rep) == DecodeResult::Ok && rep.error.exact);
    }
}

// ---- wrap modes and odd sizes: sample both the way each GPU does ----

s32 wrapIndex(s32 i, s32 n, u32 mode)  // 0 clamp, 1 repeat, 2 mirror
{
    if (mode == 0) {
        return i < 0 ? 0 : i >= n ? n - 1 : i;
    }
    const s32 m = ((i % n) + n) % n;
    return mode == 2 && ((i - m) / n) & 1 ? n - 1 - m : m;
}
void sampleAt(const Bitmap& b, u32 ws, u32 wt, double s, double t, bool linear, double out[4])
{
    const double x = s * b.w - (linear ? 0.5 : 0), y = t * b.h - (linear ? 0.5 : 0);
    const double fx = std::floor(x), fy = std::floor(y), u = linear ? x - fx : 0, v = linear ? y - fy : 0;
    for (u32 k = 0; k < 4; k++) {
        out[k] = 0;
    }
    for (u32 i = 0; i < 4; i++) {
        const Rgba& c = b.at(u32(wrapIndex(s32(fx) + s32(i & 1), s32(b.w), ws)), u32(wrapIndex(s32(fy) + s32(i >> 1), s32(b.h), wt)));
        const double w = (i & 1 ? u : 1 - u) * (i >> 1 ? v : 1 - v);
        const double q[4] = {double(c.r), double(c.g), double(c.b), double(c.a)};
        for (u32 k = 0; k < 4; k++) {
            out[k] += q[k] * w;
        }
    }
}

void testWraps()
{
    const u32 sides[] = {1, 2, 4, 8, 16, 42, 20, 100};
    u32 seed = 900, compared = 0;
    double worst = 0;
    for (const u32 w : sides) {
        for (const u32 h : sides) {
            for (u32 ws = 0; ws < 3; ws++) {
                for (u32 wt = 0; wt < 3; wt++) {
                    const bool oddRepeat = (ws && (w & (w - 1))) || (wt && (h & (h - 1)));
                    const Data d = randomImage(GxFormat::RGBA8, w, h, 1, GxTlutFormat::IA8, 0, seed++);
                    GxSampler s;
                    s.wrapS = GxWrap(ws);
                    s.wrapT = GxWrap(wt);
                    PicaTexture t;
                    CHECK(convertDirect(d.img, s, Policy{}, t) == DecodeResult::Ok);
                    CHECK(t.width >= 8 && t.height >= 8 && !(t.width & (t.width - 1)) && !(t.height & (t.height - 1)));
                    Policy exact;
                    exact.goal = Policy::Goal::Exact;
                    PicaTexture o;
                    ConvertReport rep;
                    CHECK(convertBest(d.img, s, exact, o, &rep) == DecodeResult::Ok);
                    CHECK(rep.approximateSize == oddRepeat);
                    CHECK(o.width == t.width && o.height == t.height && o.scaleS == t.scaleS && o.scaleT == t.scaleT);
                    if (oddRepeat) {
                        continue;  // stretched: no claim of sameness
                    }
                    Bitmap gx, pica;
                    gxDecode(d.img, 0, gx);
                    picaDecodeLevel(t.data.data(), t.format, t.width, t.height, t.alphaFrom, pica);
                    const PicaSampler ps = convertSampler(s, planAxis(w, s.wrapS), planAxis(h, s.wrapT), 1);
                    const auto mode = [](PicaWrap m) { return m == PicaWrap::ClampEdge ? 0u : m == PicaWrap::Repeat ? 1u : 2u; };
                    Random r(seed);
                    for (u32 n = 0; n < 60; n++) {
                        const double u = r.below(4000) / 1000.0 - 1.5 + 1e-5, v = r.below(4000) / 1000.0 - 1.5 + 1e-5;
                        for (u32 linear = 0; linear < 2; linear++) {
                            double a[4], b[4];
                            sampleAt(gx, ws, wt, u, v, linear, a);
                            sampleAt(pica, mode(ps.wrapS), mode(ps.wrapT), u * double(t.scaleS), v * double(t.scaleT), linear, b);
                            for (u32 k = 0; k < 4; k++) {
                                worst = std::max(worst, std::fabs(a[k] - b[k]));
                            }
                            compared++;
                        }
                    }
                }
            }
        }
    }
    CHECK(worst < 0.01);
    std::printf("  wrap: %u samples through both, largest difference %.5f of 255\n", compared, worst);
}

// ---- mipmaps and samplers ----

void testMips()
{
    const Bitmap b = ground(128, 32, 4);
    for (const GxFormat f : {GxFormat::CMPR, GxFormat::RGB565, GxFormat::I8}) {
        const Data d = fromPicture(b, f, gxLevelsFor(128, 32, true, 10));
        CHECK(d.img.levels == 8);
        PicaTexture t;
        ConvertReport rep;
        Policy p;
        p.effort = EtcEffort::Normal;
        CHECK(convertBest(d.img, GxSampler{}, p, t, &rep) == DecodeResult::Ok);
        CHECK(t.levels == 3 && rep.levelsDropped == 5);  // 128x32, 64x16, 32x8
        // A level the game made itself (not a shrunk copy) is kept as it is
        Data odd = d;
        const std::size_t at = gxLevelBytes(f, 128, 32), n = gxLevelBytes(f, 64, 16);
        const std::vector<u8> other = gxEncode(sky(64, 16), f);
        std::copy(other.begin(), other.begin() + std::ptrdiff_t(n), odd.texels.begin() + std::ptrdiff_t(at));
        odd.img.data = odd.texels.data();
        CHECK(convertDirect(odd.img, GxSampler{}, Policy{}, t) == DecodeResult::Ok);
        Bitmap want, got;
        gxDecode(odd.img, 1, want);
        picaDecodeLevel(t.data.data() + picaLevelBytes(t.format, 128, 32), t.format, 64, 16, t.alphaFrom, got);
        CHECK(compareBitmaps(want, got, false).psnr > 30);
        // Smaller on request: the top level goes, the next one takes its place
        p.maxDim = 64;
        CHECK(convertBest(d.img, GxSampler{}, p, t, &rep) == DecodeResult::Ok && t.width == 64 && t.height == 16 && t.levels == 2);
    }
    // No mipmaps: halved, or given a chain
    const Data d = fromPicture(ground(256, 256, 9), GxFormat::RGBA8);
    Policy p;
    p.goal = Policy::Goal::Exact;
    p.maxDim = 128;
    p.buildMips = true;
    PicaTexture t;
    ConvertReport rep;
    CHECK(convertBest(d.img, GxSampler{}, p, t, &rep) == DecodeResult::Ok && t.width == 128 && t.levels == 5 && rep.approximateSize);

    GxSampler s;
    s.minFilter = GxFilter::LinMipLin;
    s.maxLod = 7;
    s.minLod = 1;
    s.lodBias = -9;
    s.wrapS = GxWrap::Mirror;
    PicaSampler o = convertSampler(s, planAxis(128, s.wrapS), planAxis(32, s.wrapT), 3);
    CHECK(o.maxLevel == 2 && o.minLevel == 1 && o.mipLinear && o.minLinear && o.lodBias == -4.0f);
    CHECK(o.wrapS == PicaWrap::Mirror && o.wrapT == PicaWrap::ClampEdge);
    s.minFilter = GxFilter::Near;
    o = convertSampler(s, planAxis(128, s.wrapS), planAxis(32, s.wrapT), 3);
    CHECK(o.maxLevel == 0 && !o.mipLinear && !o.minLinear);
}

void testBadInput()
{
    Data d = randomImage(GxFormat::C8, 32, 32, 1, GxTlutFormat::RGB565, 256, 1);
    PicaTexture t;
    Bitmap b;
    GxImage i = d.img;
    i.bytes--;
    CHECK(gxDecode(i, 0, b) == DecodeResult::ShortData && convertDirect(i, {}, {}, t) == DecodeResult::ShortData);
    i = d.img;
    i.tlut = nullptr;
    CHECK(convertBest(i, {}, {}, t) == DecodeResult::NoPalette);
    i = d.img;
    i.format = GxFormat(0x27);  // a copy format is no texture format
    CHECK(convertDirect(i, {}, {}, t) == DecodeResult::BadFormat && gxDecode(i, 0, b) == DecodeResult::BadFormat);
    i = d.img;
    i.width = 0;
    CHECK(convertDirect(i, {}, {}, t) == DecodeResult::BadSize);
    i = d.img;
    i.tlutEntries = 10;  // indices beyond the palette
    ConvertReport rep;
    Policy exact;
    exact.goal = Policy::Goal::Exact;
    CHECK(convertBest(i, {}, exact, t, &rep) == DecodeResult::Ok && rep.badPaletteIndices > 0);
    CHECK(convertDirect(i, {}, {}, t) == DecodeResult::Ok);
}

// ---- hash and pack ----

void testHash()
{
    std::vector<u8> v = randomBytes(4099, 11);
    std::set<u64> seen;
    u32 n = 0;
    for (std::size_t len = 0; len <= 64; len++, n++) {
        seen.insert(hashBytes(v.data(), len));
    }
    for (std::size_t bit = 0; bit < v.size() * 8; bit += 3, n++) {
        v[bit >> 3] ^= u8(1u << (bit & 7));
        seen.insert(hashBytes(v.data(), v.size()));
        v[bit >> 3] ^= u8(1u << (bit & 7));
    }
    std::vector<u8> flat(1024, 0);
    for (u32 i = 0; i < 200000; i++, n++) {  // nearly empty images that differ in two places
        flat[i % 1021] = u8(i);
        flat[(i / 1021) * 5 % 1024] ^= u8(i >> 9);
        seen.insert(hashBytes(flat.data(), flat.size()) ^ 0);
    }
    // the walk may come back to the same bytes now and then, so compare with a count of different contents
    std::set<std::vector<u8>> contents;
    std::fill(flat.begin(), flat.end(), 0);
    std::set<u64> hashes;
    for (u32 i = 0; i < 20000; i++) {
        flat[i % 1021] = u8(i);
        flat[(i / 1021) * 5 % 1024] ^= u8(i >> 9);
        contents.insert(flat);
        hashes.insert(hashBytes(flat.data(), flat.size()));
    }
    CHECK(contents.size() == hashes.size());
    // each half on its own spreads too
    std::set<u32> high, low;
    for (const u64 h : hashes) {
        high.insert(u32(h >> 32));
        low.insert(u32(h));
    }
    CHECK(high.size() + 3 >= hashes.size() && low.size() + 3 >= hashes.size());
}

struct Memory final : PackSource {
    std::vector<u8> bytes;
    bool read(u32 offset, void* out, std::size_t n) override
    {
        if (offset > bytes.size() || n > bytes.size() - offset) {
            return false;
        }
        std::memcpy(out, bytes.data() + offset, n);
        return true;
    }
};

void testPack()
{
    std::vector<PackItem> items;
    std::vector<Data> keep;
    for (u32 i = 0; i < 40; i++) {
        keep.push_back(randomImage(kAll[i % 11], 8u << (i % 4), 16, 1, GxTlutFormat::RGB5A3, 256, 500 + i));
        PackItem it;
        it.key = makeKey(keep.back().img, {});
        convertDirect(keep.back().img, {}, {}, it.texture);
        items.push_back(it);
    }
    items.push_back(items[3]);
    const std::vector<PackItem> before = items;
    Memory m;
    m.bytes = buildPack(items, kPackAlphaFromRed);
    const u32 size = u32(m.bytes.size());
    PackReader r;
    CHECK(r.open(m, kPackAlphaFromRed, size) == PackReader::State::Open && r.count() == 40);
    for (u32 i = 0; i < 40; i++) {
        const PackEntry* e = r.find(makeKey(keep[i].img, {}));
        CHECK(e && e->offset % kPackAlign == 0 && e->bytes == before[i].texture.data.size());
        if (e) {
            std::vector<u8> t(e->bytes);
            CHECK(r.load(*e, t.data()) && t == before[i].texture.data);
        }
    }
    GxSampler mirror;
    mirror.wrapS = GxWrap::Mirror;
    Data small = randomImage(GxFormat::I8, 4, 8, 1, GxTlutFormat::IA8, 0, 1);
    CHECK(!(makeKey(small.img, mirror) == makeKey(small.img, {})));  // needs another shape
    CHECK(!r.find(makeKey(small.img, {})));
    CHECK(r.open(m, 0, size) == PackReader::State::OtherFlags);
    for (u32 i = 0; i < 400; i++) {  // damage anywhere in header or index is noticed
        Memory bad = m;
        const u32 at = i * 7919 % u32(sizeof(PackHeader) + 40 * sizeof(PackEntry) - 8);
        if (at >= 24 && at < 32) {
            continue;  // not read back
        }
        bad.bytes[at] ^= u8(1u << (i % 8));
        CHECK(r.open(bad, kPackAlphaFromRed, size) != PackReader::State::Open);
    }
    Memory cut = m;
    cut.bytes.resize(500);
    CHECK(r.open(cut, kPackAlphaFromRed, 500) != PackReader::State::Open);
}

// ---- cache ----

struct FakeGpu final : GpuMemory {
    std::map<void*, std::size_t> live;
    std::size_t limit = ~std::size_t(0), used = 0, writtenBytes = 0;
    std::set<void*> inFlight;  // must not be released or written
    void* allocate(std::size_t n) override
    {
        if (used + n > limit) {
            return nullptr;
        }
        void* p = std::malloc(n);
        std::memset(p, 0xCD, n);
        live[p] = n;
        used += n;
        return p;
    }
    void release(void* p) override
    {
        CHECK(live.count(p) == 1 && !inFlight.count(p));
        used -= live[p];
        live.erase(p);
        std::free(p);
    }
    void written(void* p, std::size_t n) override
    {
        auto it = live.upper_bound(p);
        CHECK(it != live.begin());
        --it;
        CHECK(static_cast<u8*>(p) + n <= static_cast<u8*>(it->first) + it->second);
        writtenBytes += n;
    }
};

// Channels swapped as a TEV swap table asks: every format, by the quick way and the thorough one
void testOrder()
{
    const u8 orders[] = {gxOrder(2, 1, 0, 3), gxOrder(1, 2, 0, 3), gxOrder(0, 0, 0, 3), gxOrder(3, 3, 3, 3), gxOrder(0, 3, 1, 2)};
    u32 seed = 3000;
    for (const GxFormat f : kAll) {
        for (const GxTlutFormat tf : kTluts) {
            for (const u8 order : orders) {
                for (const u32 w : {32u, 42u}) {
                    const u32 levels = w == 32 ? 3 : 1;
                    Data d = randomImage(f, w, 32, levels, tf, f == GxFormat::C14X2 ? 300 : gxPaletteLimit(f), seed++);
                    Bitmap plain, want, got;
                    gxDecode(d.img, levels - 1, plain);
                    d.img.order = order;
                    gxDecode(d.img, levels - 1, want);
                    CHECK((want.at(1, 2) == reorder(plain.at(1, 2), order)));
                    CHECK((reorder(Rgba{1, 2, 3, 4}, gxOrder(2, 1, 0, 3)) == Rgba{3, 2, 1, 4}));
                    PicaTexture t;
                    Policy p;
                    p.effort = EtcEffort::Fast;
                    p.alphaFromRed = seed & 1;
                    CHECK(convertDirect(d.img, {}, p, t) == DecodeResult::Ok);
                    gxDecode(d.img, 0, want);
                    want = padded(want, t.width, t.height);
                    picaDecodeLevel(t.data.data(), t.format, t.width, t.height, t.alphaFrom, got);
                    const ErrorStats e = compareBitmaps(want, got, true);
                    CHECK(t.format != PicaFormat::RGBA8 || e.exact);
                    CHECK(e.exact || t.format == PicaFormat::ETC1A4 || t.format == PicaFormat::ETC1 ||
                          t.format == PicaFormat::RGB565 || t.format == PicaFormat::RGBA4 || t.format == PicaFormat::RGBA5551);
                    CHECK(e.exact || t.format == PicaFormat::ETC1A4 || (e.psnr > 30 && e.maxAlpha <= 8));
                    p.goal = Policy::Goal::Exact;
                    ConvertReport rep;
                    CHECK(convertBest(d.img, {}, p, t, &rep) == DecodeResult::Ok && rep.error.exact);
                    GxImage back = d.img;
                    back.order = kPlainOrder;
                    CHECK(!(makeKey(back, {}) == makeKey(d.img, {})));
                }
            }
        }
    }
    FakeGpu gpu;
    TextureCache::Config cfg;
    cfg.auditBytes = 0;
    TextureCache c(gpu, cfg);
    Data d = randomImage(GxFormat::RGB565, 32, 32, 1, GxTlutFormat::IA8, 0, 1);
    Bound a, b;
    CHECK(c.bind(d.img, {}, true, a));
    d.img.order = gxOrder(2, 1, 0, 3);
    CHECK(c.bind(d.img, {}, true, b) && a.texture != b.texture && c.stats().made == 2);
}

Bitmap shown(const GpuTexture* t)
{
    Bitmap b;
    picaDecodeLevel(static_cast<const u8*>(t->texels), t->format, t->width, t->height, t->alphaFrom, b);
    return b;
}
bool showsImage(const GpuTexture* t, const GxImage& img)
{
    Bitmap want;
    gxDecode(img, 0, want);
    return compareBitmaps(padded(want, t->width, t->height), shown(t), true).exact;
}

void testCacheBasics()
{
    FakeGpu gpu;
    TextureCache::Config cfg;
    cfg.auditBytes = 0;
    TextureCache c(gpu, cfg);
    Data a = randomImage(GxFormat::RGB565, 32, 32, 1, GxTlutFormat::IA8, 0, 1);
    Bound b;
    CHECK(c.bind(a.img, {}, true, b) && showsImage(b.texture, a.img));
    const GpuTexture* first = b.texture;
    const std::vector<u8> old = a.texels;
    const u64 hashed = c.stats().hashedBytes;
    for (u32 i = 0; i < 10; i++) {
        c.commit();
        c.beginFrame(c.frame());
        CHECK(c.bind(a.img, {}, true, b) && b.texture == first);
    }
    CHECK(c.stats().hashedBytes == hashed && c.stats().made == 1);  // untouched images are not read again

    // A write elsewhere, next to it, and in it
    c.noteWrite(a.texels.data() + a.texels.size(), 64);
    CHECK(c.bind(a.img, {}, true, b) && c.stats().hashedBytes == hashed);
    c.noteWrite(a.texels.data() + 100, 4);  // the same bytes again
    CHECK(c.bind(a.img, {}, true, b) && b.texture == first && c.stats().hashedBytes > hashed && c.stats().made == 1);
    const Bitmap before = shown(first);
    a.texels[100] ^= 0xFF;
    c.noteWrite(a.texels.data() + 96, 32);
    CHECK(c.bind(a.img, {}, true, b) && b.texture != first && showsImage(b.texture, a.img));
    CHECK(compareBitmaps(before, shown(first), true).exact);  // what the GPU may still read is left alone

    // Back to the old bytes: found again, not made again
    a.texels = old;
    a.img.data = a.texels.data();
    c.noteWrite(a.texels.data(), a.texels.size());
    CHECK(c.bind(a.img, {}, true, b) && b.texture == first && c.stats().made == 2);

    // The same bytes at another address share one texture
    Data twin = a;
    twin.img.data = twin.texels.data();
    CHECK(c.bind(twin.img, {}, true, b) && b.texture == first && c.stats().made == 2);

    // One image under two palettes, and a palette changed after loading it
    Data p = randomImage(GxFormat::C8, 16, 16, 1, GxTlutFormat::RGB565, 256, 3);
    TlutSlots slots;
    CHECK(slots.load(0, p.tlut.data(), GxTlutFormat::RGB565, 256));
    GxImage img = p.img;
    slots.apply(0, img);
    CHECK(c.bind(img, {}, true, b) && showsImage(b.texture, p.img));
    const GpuTexture* red = b.texture;
    const std::vector<u8> was = p.tlut;
    std::fill(p.tlut.begin(), p.tlut.end(), 0x55);
    CHECK(c.bind(img, {}, true, b) && b.texture == red);  // GX keeps the loaded copy
    slots.load(0, p.tlut.data(), GxTlutFormat::RGB565, 256);
    slots.apply(0, img);
    CHECK(c.bind(img, {}, true, b) && b.texture != red && showsImage(b.texture, p.img));
    CHECK(!slots.load(20, p.tlut.data(), GxTlutFormat::IA8, 16) && !slots.load(0, p.tlut.data(), GxTlutFormat::IA8, 0));

    GxImage bad = a.img;
    bad.format = GxFormat(12);
    CHECK(!c.bind(bad, {}, true, b) && b.texture == nullptr);
}

void testCacheMissedWrite()
{
    FakeGpu gpu;
    TextureCache::Config cfg;
    cfg.auditBytes = 4096;
    TextureCache c(gpu, cfg);
    std::vector<Data> many;
    for (u32 i = 0; i < 20; i++) {
        many.push_back(randomImage(GxFormat::RGB565, 32, 32, 1, GxTlutFormat::IA8, 0, 60 + i));
    }
    Bound b;
    const auto frame = [&] {
        c.beginFrame(c.frame());
        for (const Data& d : many) {
            c.bind(d.img, {}, true, b);
        }
        c.commit();
    };
    frame();
    many[7].texels[9] ^= 1;  // nobody tells
    u32 frames = 0;
    for (; frames < 40; frames++) {
        frame();
        c.bind(many[7].img, {}, true, b);
        if (showsImage(b.texture, many[7].img)) {
            break;
        }
    }
    CHECK(frames < 15 && c.stats().missedWrites == 1 && c.stats().lastMissed == many[7].texels.data());
    std::printf("  a write nobody announced was found after %u frames (20 textures, 4 KB checked a frame)\n", frames + 1);
}

// The text writer's pattern: two I4 textures of 512x512 in turn, glyphs written between draws of the same texture
void testCacheWriting()
{
    FakeGpu gpu;
    TextureCache::Config cfg;
    cfg.auditBytes = 0;
    cfg.alphaFromRed = true;
    TextureCache c(gpu, cfg);
    Data pages[2] = {randomImage(GxFormat::I4, 512, 512, 1, GxTlutFormat::IA8, 0, 1),
                     randomImage(GxFormat::I4, 512, 512, 1, GxTlutFormat::IA8, 0, 2)};
    Random r(8);
    std::set<const GpuTexture*> used;
    std::size_t steady = 0;
    for (u32 f = 0; f < 40; f++) {
        Data& page = pages[f & 1];
        c.beginFrame(c.frame() - 1);  // the GPU is one frame behind
        c.setWriting(page.img.data, true);
        Bound b, again;
        CHECK(c.bind(page.img, {}, true, b));
        const std::size_t start = gpu.writtenBytes;
        for (u32 glyph = 0; glyph < 30; glyph++) {
            const std::size_t at = 32 * 64 * (glyph / 8) + 32 * (glyph % 8) * 3;  // within the first four strips
            for (u32 i = 0; i < 32; i++) {
                page.texels[at + i] = f < 30 ? u8(r.next()) : page.texels[at + i];
            }
            CHECK(c.bind(page.img, {}, true, again) && again.texture == b.texture);
        }
        c.setWriting(page.img.data, false);
        c.noteWrite(page.texels.data(), page.texels.size());
        CHECK(c.bind(page.img, {}, true, again) && again.texture == b.texture);  // still the same frame's draw
        c.commit();
        CHECK(showsImage(b.texture, page.img) && b.texture->format == PicaFormat::L4);
        used.insert(b.texture);
        if (f >= 4) {
            const std::size_t sent = gpu.writtenBytes - start;
            CHECK(sent <= 4 * 512 * 8 / 2);  // four strips of 64
            steady = f >= 32 ? steady + sent : steady;
        }
    }
    CHECK(used.size() == 2 && steady == 0);  // no change, nothing sent
    std::printf("  text pattern: %u strips of 8 rows made for 40 frames, %u whole textures' worth would be 2560\n",
                c.stats().strips, 40u);
}

// A texture the game rewrites every few frames without saying that it is writing
void testCacheLively()
{
    FakeGpu gpu;
    TextureCache::Config cfg;
    cfg.auditBytes = 0;
    TextureCache c(gpu, cfg);
    Data d = randomImage(GxFormat::I8, 640, 480, 1, GxTlutFormat::IA8, 0, 1);  // a movie plane
    Bound b;
    std::size_t peak = 0;
    for (u32 f = 0; f < 60; f++) {
        c.beginFrame(c.frame() - 1);
        for (u32 i = 0; i < 200; i++) {
            d.texels[(f * 977 + i * 31) % d.texels.size()] ^= 0x11;
        }
        c.noteWrite(d.texels.data(), d.texels.size());
        CHECK(c.bind(d.img, {}, true, b) && showsImage(b.texture, d.img));
        CHECK(b.texture->width == 1024 && b.texture->height == 512 && std::fabs(b.texture->scaleS - 0.625f) < 1e-6f);
        c.commit();
        peak = std::max(peak, gpu.live.size());
    }
    CHECK(peak <= 6);
}

void testCacheRoom()
{
    FakeGpu gpu;
    gpu.limit = 100 * 1024;
    TextureCache::Config cfg;
    cfg.budget = 64 * 1024;
    cfg.auditBytes = 0;
    TextureCache c(gpu, cfg);
    std::vector<Data> many;
    for (u32 i = 0; i < 100; i++) {
        many.push_back(randomImage(GxFormat::RGBA8, 32, 32, 1, GxTlutFormat::IA8, 0, 900 + i));  // 4 KB each
    }
    Random r(1);
    std::vector<std::vector<void*>> frames;
    for (u32 f = 0; f < 200; f++) {
        const u32 now = c.frame() + 1;
        c.beginFrame(now >= 3 ? now - 3 : 0);  // two frames under way
        gpu.inFlight.clear();
        for (u32 k = frames.size() > 2 ? u32(frames.size()) - 2 : 0; k < frames.size(); k++) {
            gpu.inFlight.insert(frames[k].begin(), frames[k].end());
        }
        frames.push_back({});
        for (u32 i = 0; i < 7; i++) {
            const Data& d = many[(f / 3 + r.below(12)) % 100];
            Bound b;
            const bool ok = c.bind(d.img, {}, true, b);
            CHECK(ok && showsImage(b.texture, d.img));
            if (ok) {
                frames.back().push_back(const_cast<void*>(b.texture->texels));
                gpu.inFlight.insert(const_cast<void*>(b.texture->texels));
            }
        }
        c.commit();
        CHECK(c.bytesInUse() == gpu.used && gpu.used <= 100 * 1024);
    }
    CHECK(c.stats().evicted > 0 && c.stats().failed == 0);
    gpu.inFlight.clear();
    c.forgetRange(many[0].texels.data(), 1);
    // Nothing fits at all
    FakeGpu none;
    none.limit = 100;
    TextureCache small(none, cfg);
    Bound b;
    CHECK(!small.bind(many[0].img, {}, true, b) && small.stats().failed == 1);
}

void testCacheCopyAndPack()
{
    FakeGpu gpu;
    TextureCache::Config cfg;
    cfg.auditBytes = 0;
    TextureCache c(gpu, cfg);
    Data shadow = randomImage(GxFormat::I4, 128, 128, 1, GxTlutFormat::IA8, 0, 1);
    GpuTexture target;
    target.width = target.height = 128;
    target.levels = 1;
    Bound b;
    CHECK(c.bind(shadow.img, {}, true, b) && b.texture != &target);
    c.setCopy(shadow.texels.data(), shadow.texels.size(), 128, 128, &target);
    CHECK(c.bind(shadow.img, {}, true, b) && b.texture == &target);
    c.noteWrite(shadow.texels.data(), shadow.texels.size());  // flushed, not written: the capture's end does this
    CHECK(c.bind(shadow.img, {}, true, b) && b.texture == &target);
    shadow.texels = randomBytes(shadow.texels.size(), 77);  // now a file lands there
    shadow.img.data = shadow.texels.data();
    c.setCopy(shadow.texels.data(), shadow.texels.size(), 128, 128, &target);
    std::fill(shadow.texels.begin(), shadow.texels.end(), 0x3C);
    c.noteWrite(shadow.texels.data(), shadow.texels.size());
    CHECK(c.bind(shadow.img, {}, true, b) && b.texture != &target && showsImage(b.texture, shadow.img));

    // From the pack when it has it, made and reported when not
    const Data d = fromPicture(ground(64, 64, 5), GxFormat::CMPR);
    const Data other = fromPicture(ground(64, 64, 6), GxFormat::CMPR);
    std::vector<PackItem> items(1);
    items[0].key = makeKey(d.img, {});
    convertBest(d.img, {}, {}, items[0].texture);
    Memory m;
    m.bytes = buildPack(items, 0);
    PackReader r;
    CHECK(r.open(m, 0, u32(m.bytes.size())) == PackReader::State::Open);
    c.setPack(&r);
    static u32 missed;
    missed = 0;
    c.setMissCallback([](void*, const GxImage&, const GxSampler&) { missed++; }, nullptr);
    CHECK(c.bind(d.img, {}, true, b) && c.stats().fromPack == 1 && missed == 0);
    CHECK(std::memcmp(b.texture->texels, items[0].texture.data.data(), b.texture->bytes) == 0);
    CHECK(c.bind(other.img, {}, true, b) && c.stats().fromPack == 1 && missed == 1);
}

// Random use against a plain model: whatever the game does, a draw shows the image as it is at that moment
void testCacheRandom()
{
    for (u32 round = 0; round < 6; round++) {
        FakeGpu gpu;
        TextureCache::Config cfg;
        cfg.budget = 200 * 1024;
        cfg.auditBytes = round & 1 ? 8192 : 0;
        cfg.alphaFromRed = round & 2;
        TextureCache c(gpu, cfg);
        Random r(round + 40);
        std::vector<u8> heap = randomBytes(256 * 1024, round);  // images overlap in here, as reused memory does
        const std::vector<u8> tlut = randomBytes(512, 4);
        std::map<const void*, Bitmap> frozen;  // what this and the last frame's draws must keep showing
        std::vector<std::pair<GpuTexture, Bitmap>> drawn[2];
        for (u32 f = 0; f < 150; f++) {
            c.beginFrame(c.frame() - 1);
            drawn[f & 1].clear();
            for (u32 op = 0; op < 12; op++) {
                if (r.below(3) == 0) {
                    const u32 at = r.below(u32(heap.size()) - 600), n = 1 + r.below(600);
                    for (u32 i = 0; i < n; i++) {
                        heap[at + i] = u8(r.next());
                    }
                    c.noteWrite(heap.data() + at, n);
                }
                if (r.below(40) == 0) {
                    c.forgetRange(heap.data() + r.below(200000), 5000);
                }
                static const GxFormat fs[] = {GxFormat::I4, GxFormat::I8, GxFormat::IA4, GxFormat::IA8, GxFormat::RGB565, GxFormat::RGBA8, GxFormat::C8};
                GxImage img;
                img.format = fs[r.below(7)];
                img.width = u16(8u << r.below(4));
                img.height = u16(r.below(4) ? 8u << r.below(4) : 1 + r.below(60));
                img.data = heap.data() + 1024 * r.below(24) * 8;
                img.bytes = std::size_t(heap.data() + heap.size() - img.data);
                img.tlut = tlut.data();
                img.tlutEntries = 256;
                img.tlutFormat = GxTlutFormat::RGB565;
                Bound b;
                CHECK(c.bind(img, {}, true, b));
                CHECK(b.texture && showsImage(b.texture, img));
                if (b.texture) {
                    drawn[f & 1].push_back({*b.texture, shown(b.texture)});
                }
            }
            c.commit();
            for (const auto& list : drawn) {
                for (const auto& d : list) {
                    CHECK(compareBitmaps(d.second, shown(&d.first), true).exact);
                }
            }
        }
    }
}

// ---- what gets chosen ----

void testChoice()
{
    const struct {
        const char* name;
        Bitmap b;
        GxFormat f;
        u32 most;  // bits a texel the choice may cost
    } cases[] = {
        {"ground CMPR", ground(64, 64, 1), GxFormat::CMPR, 4},  {"text I4", text(64, 64, 1), GxFormat::I4, 4},
        {"glow IA8", glow(64, 64), GxFormat::IA8, 16},          {"icon RGB5A3", icon(64, 64), GxFormat::RGB5A3, 32},
        {"leaves CMPR", leaves(64, 64, 1), GxFormat::CMPR, 16}, {"metal I8", metal(64, 64, 1), GxFormat::I8, 8},
    };
    for (const auto& c : cases) {
        const Data d = fromPicture(c.b, c.f);
        for (u32 red = 0; red < 2; red++) {
            Policy p;
            p.alphaFromRed = red;
            p.effort = EtcEffort::Normal;
            PicaTexture t;
            ConvertReport rep;
            CHECK(convertBest(d.img, {}, p, t, &rep) == DecodeResult::Ok);
            CHECK(rep.error.exact || (rep.error.psnr >= p.minPsnr && rep.error.maxAlpha <= p.maxAlphaError && rep.error.worstBlockRmse <= p.maxBlockRmse));
            CHECK(!red || picaBits(t.format) <= c.most);
            // The report is about the bytes that come out
            Bitmap want, got;
            gxDecode(d.img, 0, want);
            picaDecodeLevel(t.data.data(), t.format, 64, 64, t.alphaFrom, got);
            CHECK(std::fabs(compareBitmaps(want, got, true).psnr - rep.error.psnr) < 1e-9);
        }
    }
    // Without a use for the alpha, it costs nothing
    const Data d = fromPicture(leaves(64, 64, 1), GxFormat::RGBA8);
    Policy p;
    p.alphaUsed = false;
    p.effort = EtcEffort::Normal;
    PicaTexture t;
    CHECK(convertBest(d.img, {}, p, t) == DecodeResult::Ok && t.format != PicaFormat::ETC1A4 && picaBits(t.format) <= 16);
}

int dump(const std::string& dir)
{
    u32 n = 0;
    std::FILE* list = std::fopen((dir + "/list.txt").c_str(), "w");
    if (!list) {
        return 1;
    }
    const auto save = [&](const char* kind, const void* p, std::size_t bytes) {
        std::FILE* f = std::fopen((dir + "/" + std::to_string(n) + "." + kind).c_str(), "wb");
        if (bytes) {
            std::fwrite(p, 1, bytes, f);
        }
        std::fclose(f);
    };
    for (const GxFormat f : kAll) {
        for (const GxTlutFormat tf : kTluts) {
            if (!gxIsPaletted(f) && tf != GxTlutFormat::IA8) {
                continue;
            }
            for (const u32 w : {8u, 32u, 42u, 100u}) {
                const u32 h = w == 42 ? 84 : w == 100 ? 33 : w * 2;
                Data d = randomImage(f, w, h, 1, tf, f == GxFormat::C14X2 ? 1024 : gxPaletteLimit(f), 70 + n);
                for (std::size_t i = 0; f == GxFormat::RGB5A3 && w == 32 && i < d.texels.size(); i += 2) {
                    d.texels[i] |= 0x80;  // opaque only: RGBA5551
                }
                Bitmap b;
                gxDecode(d.img, 0, b);
                Policy p;
                p.alphaFromRed = n & 1;
                p.effort = EtcEffort::Fast;
                p.alphaUsed = f != GxFormat::CMPR || w != 32;  // plain ETC1
                PicaTexture t;
                convertDirect(d.img, {}, p, t);
                Bitmap back;
                picaDecodeLevel(t.data.data(), t.format, t.width, t.height, t.alphaFrom, back);
                save("gx", d.texels.data(), d.texels.size());
                save("tlut", d.tlut.data(), d.tlut.size());
                save("rgba", b.px.data(), b.px.size() * 4);
                save("pica", t.data.data(), t.data.size());
                save("back", back.px.data(), back.px.size() * 4);
                std::fprintf(list, "%u %u %u %u %u %u %u %u %u\n", n, u32(f), u32(tf), w, h, u32(t.format), t.width, t.height, u32(t.alphaFrom));
                n++;
            }
        }
    }
    std::fclose(list);
    std::printf("%u cases\n", n);
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && std::string(argv[1]) == "--dump") {
        return dump(argv[2]);
    }
    const bool part = argc == 4 && std::string(argv[1]) == "--part";
    const u32 first = part ? u32(std::atoi(argv[2])) : 0, every = part ? u32(std::max(1, std::atoi(argv[3]))) : 1;
    const struct {
        const char* name;
        void (*fn)();
    } tests[] = {
        {"GX sizes and levels", testGxSizes},
        {"GX formats by hand", testGxByHand},
        {"PICA layout by hand", testPicaByHand},
        {"ETC1", testEtc1},
        {"little stack", testStack},
        {"quick conversion, every format and size", testDirect},
        {"RGB5A3 choice", testRgb5a3Choice},
        {"channel order", testOrder},
        {"wrap modes and odd sizes", testWraps},
        {"mipmaps and samplers", testMips},
        {"bad input", testBadInput},
        {"hash", testHash},
        {"pack file", testPack},
        {"cache: basics", testCacheBasics},
        {"cache: unannounced write", testCacheMissedWrite},
        {"cache: text writer", testCacheWriting},
        {"cache: movie plane", testCacheLively},
        {"cache: little memory", testCacheRoom},
        {"cache: copies and pack", testCacheCopyAndPack},
        {"cache: random use", testCacheRandom},
        {"format choice", testChoice},
    };
    for (u32 i = first; i < sizeof tests / sizeof tests[0]; i += every) {
        const auto& t = tests[i];
        const u32 failed = g_failed, checks = g_checks;
        t.fn();
        std::printf("%s %s (%u checks)\n", g_failed == failed ? "ok    " : "FAILED", t.name, g_checks - checks);
    }
    std::printf("%u checks, %u failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
