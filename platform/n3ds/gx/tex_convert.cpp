#include "tex_convert.h"

#include "xd_bytes.h"

#include <cmath>
#include <memory>
#include <utility>

namespace xd::tex {

namespace {

inline bool isPow2(u32 v)
{
    return v && !(v & (v - 1));
}

u32 fittingSize(u32 dim)
{
    u32 s = kPicaMinDim;
    while (s < dim && s < kPicaMaxDim) {
        s <<= 1;
    }
    return s;
}

PicaWrap mapWrap(GxWrap w)
{
    return w == GxWrap::Clamp ? PicaWrap::ClampEdge : w == GxWrap::Repeat ? PicaWrap::Repeat : PicaWrap::Mirror;
}

// Source texel for texel i of the fitted axis (not for Resample)
inline u32 sourceIndex(const AxisPlan& a, u32 dim, u32 i)
{
    switch (a.fit) {
    case AxisFit::Pad: return i < dim ? i : dim - 1;
    case AxisFit::Tile: return i % dim;
    case AxisFit::MirrorTile: return (i / dim) & 1 ? dim - 1 - i % dim : i % dim;
    default: return i;
    }
}

struct Lerp {
    u32 a, b;
    float t;
};
Lerp lerpAt(const AxisPlan& p, GxWrap wrap, u32 dim, u32 i)
{
    if (p.fit != AxisFit::Resample) {
        const u32 s = sourceIndex(p, dim, i);
        return {s, s, 0.0f};
    }
    const float c = (float(i) + 0.5f) * float(dim) / float(p.size) - 0.5f;
    const float f = std::floor(c);
    const s32 lo = s32(f), hi = lo + 1, n = s32(dim);
    const bool mirror = wrap == GxWrap::Mirror;
    const auto fold = [&](s32 v) { return u32(v < 0 ? (mirror ? 0 : n - 1) : v >= n ? (mirror ? n - 1 : 0) : v); };
    return {fold(lo), fold(hi), c - f};
}

Bitmap fitBitmap(const Bitmap& in, const AxisPlan& ps, const AxisPlan& pt, const GxSampler& s)
{
    if (ps.fit == AxisFit::Same && pt.fit == AxisFit::Same) {
        return in;
    }
    Bitmap out;
    out.w = ps.size;
    out.h = pt.size;
    out.px.resize(std::size_t(out.w) * out.h);
    for (u32 y = 0; y < out.h; y++) {
        const Lerp v = lerpAt(pt, s.wrapT, in.h, y);
        for (u32 x = 0; x < out.w; x++) {
            const Lerp u = lerpAt(ps, s.wrapS, in.w, x);
            const Rgba &a = in.at(u.a, v.a), &b = in.at(u.b, v.a), &c = in.at(u.a, v.b), &d = in.at(u.b, v.b);
            const auto mix = [&](u8 p, u8 q, u8 r, u8 t) {
                const float top = p + (q - p) * u.t, low = r + (t - r) * u.t;
                return u8(top + (low - top) * v.t + 0.5f);
            };
            out.at(x, y) = {mix(a.r, b.r, c.r, d.r), mix(a.g, b.g, c.g, d.g), mix(a.b, b.b, c.b, d.b),
                            mix(a.a, b.a, c.a, d.a)};
        }
    }
    return out;
}

// Half the size on the axes asked for, each texel the average of those it covers
Bitmap halve(const Bitmap& in, bool halfW, bool halfH)
{
    Bitmap out;
    const u32 sx = halfW ? 2 : 1, sy = halfH ? 2 : 1, n = sx * sy;
    out.w = in.w / sx;
    out.h = in.h / sy;
    out.px.resize(std::size_t(out.w) * out.h);
    for (u32 y = 0; y < out.h; y++) {
        for (u32 x = 0; x < out.w; x++) {
            u32 r = n / 2, g = n / 2, b = n / 2, a = n / 2;
            for (u32 j = 0; j < sy; j++) {
                for (u32 i = 0; i < sx; i++) {
                    const Rgba& c = in.at(x * sx + i, y * sy + j);
                    r += c.r;
                    g += c.g;
                    b += c.b;
                    a += c.a;
                }
            }
            out.at(x, y) = {u8(r / n), u8(g / n), u8(b / n), u8(a / n)};
        }
    }
    return out;
}

struct Accumulator {
    u64 sum = 0, texels = 0;
    u32 worstBlock = 0, maxAlpha = 0;
    bool exact = true;

    void add(const Bitmap& want, const Bitmap& got, bool alphaUsed)
    {
        for (u32 by = 0; by < want.h; by += 4) {
            for (u32 bx = 0; bx < want.w; bx += 4) {
                u32 block = 0, n = 0;
                for (u32 y = by; y < by + 4 && y < want.h; y++) {
                    for (u32 x = bx; x < bx + 4 && x < want.w; x++, n++) {
                        const Rgba &p = want.at(x, y), &q = got.at(x, y);
                        const s32 dr = p.r - q.r, dg = p.g - q.g, db = p.b - q.b;
                        block += u32(dr * dr + dg * dg + db * db);
                        if (alphaUsed) {
                            const u32 da = u32(p.a > q.a ? p.a - q.a : q.a - p.a);
                            maxAlpha = da > maxAlpha ? da : maxAlpha;
                        }
                    }
                }
                sum += block;
                texels += n;
                const u32 perFull = block * 16 / n;
                worstBlock = perFull > worstBlock ? perFull : worstBlock;
            }
        }
        exact = sum == 0 && maxAlpha == 0;
    }
    ErrorStats result() const
    {
        ErrorStats e;
        e.exact = exact;
        e.maxAlpha = maxAlpha;
        e.worstBlockRmse = std::sqrt(worstBlock / 48.0);
        e.psnr = sum ? 10.0 * std::log10(255.0 * 255.0 * 3.0 * double(texels) / double(sum)) : 99.0;
        return e;
    }
};

struct Trial {
    PicaFormat format;
    AlphaFrom alphaFrom;
    ErrorStats error;
};

Trial tryFormat(const std::vector<Bitmap>& levels, PicaFormat f, AlphaFrom from, const Policy& p, std::vector<u8>& data)
{
    Accumulator acc;
    data.resize(picaChainBytes(f, levels[0].w, levels[0].h, u32(levels.size())));
    std::size_t at = 0;
    Bitmap back;
    for (const Bitmap& l : levels) {
        picaEncodeLevel(l, f, p.effort, p.skipTransparent, data.data() + at);
        picaDecodeLevel(data.data() + at, f, l.w, l.h, from, back);
        if (p.skipTransparent) {
            for (std::size_t i = 0; i < l.px.size(); i++) {
                if (l.px[i].a == 0 && back.px[i].a == 0) {
                    back.px[i] = l.px[i];
                }
            }
        }
        acc.add(l, back, p.alphaUsed);
        at += picaLevelBytes(f, l.w, l.h);
    }
    return {f, from, acc.result()};
}

bool goodEnough(const ErrorStats& e, const Policy& p)
{
    if (p.goal == Policy::Goal::Exact) {
        return e.exact;
    }
    return e.exact ||
           (e.psnr >= p.minPsnr && e.worstBlockRmse <= p.maxBlockRmse && (!p.alphaUsed || e.maxAlpha <= p.maxAlphaError));
}

// PICA texel values of the 16-bit GX texels / palette entries
inline u16 texel16(PicaFormat f, GxTlutFormat from, u16 v)
{
    if (from == GxTlutFormat::RGB565 && f == PicaFormat::RGB565) {
        return v;
    }
    if (from == GxTlutFormat::IA8 && f == PicaFormat::LA8) {
        return u16(v << 8 | v >> 8);  // GX: alpha high, intensity low
    }
    if (from == GxTlutFormat::RGB5A3) {
        const bool opaque = v & 0x8000;
        const u32 a3 = v >> 12 & 7, r4 = v >> 8 & 15, g4 = v >> 4 & 15, b4 = v & 15;
        if (f == PicaFormat::RGBA5551) {
            if (opaque) {
                return u16(v << 1 | 1);
            }
            const auto c = [](u32 x) { return (x * 17 * 31 + 127) / 255; };
            return u16(c(r4) << 11 | c(g4) << 6 | c(b4) << 1 | (a3 >= 4));
        }
        if (f == PicaFormat::RGBA4) {
            static const u8 a4[8] = {0, 2, 4, 6, 9, 11, 13, 15};  // nearest to the 3-bit value's 0..255
            const auto c = [](u32 x) { return ((x << 3 | x >> 2) * 15 + 127) / 255; };
            return opaque ? u16(c(v >> 10 & 31) << 12 | c(v >> 5 & 31) << 8 | c(v & 31) << 4 | 15)
                          : u16(r4 << 12 | g4 << 8 | b4 << 4 | a4[a3]);
        }
    }
    return 0;
}

struct Rgb5a3Use {
    bool opaque = false, soft = false, clear = false;  // 5-bit texels, alpha 1..6, alpha 0
    void see(u16 v)
    {
        if (v & 0x8000) {
            opaque = true;
        } else {
            const u32 a = v >> 12 & 7;
            soft |= a != 0 && a != 7;
            clear |= a == 0;
        }
    }
};
// Only 5-bit texels, or those with alpha on or off: RGBA5551. Any soft alpha: RGBA4.
PicaFormat formatFor(const Rgb5a3Use& u)
{
    return u.soft || !u.opaque ? PicaFormat::RGBA4 : PicaFormat::RGBA5551;
}

bool cmprHasClear(const u8* p, std::size_t bytes)
{
    for (std::size_t i = 0; i + 8 <= bytes; i += 8) {
        if (be16(p + i) <= be16(p + i + 2)) {
            for (u32 k = 4; k < 8; k++) {
                const u8 b = p[i + k];
                if (b & b >> 1 & 0x55) {
                    return true;
                }
            }
        }
    }
    return false;
}

// Texel values in the PICA format of one GX block, row by row. Not for CMPR to ETC1.
void readBlock(const GxImage& img, const DirectPlan& plan, const u8* p, u32* v)
{
    const PicaFormat f = plan.format;
    switch (img.format) {
    case GxFormat::I4:
        for (u32 i = 0; i < 64; i += 2, p++) {
            const u32 a = *p >> 4, b = *p & 15;
            v[i] = f == PicaFormat::LA4 ? a * 17 : a;
            v[i + 1] = f == PicaFormat::LA4 ? b * 17 : b;
        }
        break;
    case GxFormat::C4:
        for (u32 i = 0; i < 64; i += 2, p++) {
            v[i] = plan.palette[*p >> 4];
            v[i + 1] = plan.palette[*p & 15];
        }
        break;
    case GxFormat::I8:
        for (u32 i = 0; i < 32; i++) {
            v[i] = f == PicaFormat::LA8 ? p[i] * 257u : p[i];
        }
        break;
    case GxFormat::IA4:
        for (u32 i = 0; i < 32; i++) {
            v[i] = u32(p[i] & 15) << 4 | p[i] >> 4;
        }
        break;
    case GxFormat::C8:
        for (u32 i = 0; i < 32; i++) {
            v[i] = plan.palette[p[i]];
        }
        break;
    case GxFormat::C14X2:
        for (u32 i = 0; i < 16; i++) {
            const u32 k = be16(p + i * 2) & 0x3FFF;
            v[i] = k < plan.palette.size() ? plan.palette[k] : 0;
        }
        break;
    case GxFormat::RGB565:
        for (u32 i = 0; i < 16; i++) {
            v[i] = be16(p + i * 2);
        }
        break;
    case GxFormat::IA8:
    case GxFormat::RGB5A3: {
        const GxTlutFormat from = img.format == GxFormat::IA8 ? GxTlutFormat::IA8 : GxTlutFormat::RGB5A3;
        for (u32 i = 0; i < 16; i++) {
            v[i] = texel16(f, from, be16(p + i * 2));
        }
        break;
    }
    case GxFormat::RGBA8:
        for (u32 i = 0; i < 16; i++) {
            v[i] = u32(p[i * 2 + 1]) << 24 | u32(p[32 + i * 2]) << 16 | u32(p[33 + i * 2]) << 8 | p[i * 2];
        }
        break;
    case GxFormat::CMPR:
        for (u32 sub = 0; sub < 4; sub++) {
            Rgba c[16];
            gxCmprBlock(p + sub * 8, c);
            for (u32 i = 0; i < 16; i++) {
                v[((sub >> 1) * 4 + (i >> 2)) * 8 + (sub & 1) * 4 + (i & 3)] = picaTexel(f, c[i]);
            }
        }
        break;
    }
}

// The 8x8 texels at tile (tx, ty) of a level of w x h texels. Beyond the picture, its last column and row repeat.
void readTile(const GxImage& img, const DirectPlan& plan, const u8* src, u32 w, u32 h, u32 tx, u32 ty, u32 v[64])
{
    const GxBlock blk = gxBlock(img.format);
    const u32 across = (w + blk.w - 1) / blk.w, high = (h + blk.h - 1) / blk.h;
    const u32 lastX = (w - 1) >> 3, lastY = (h - 1) >> 3;
    const u32 sx = tx < lastX ? tx : lastX, sy = ty < lastY ? ty : lastY;
    u32 b[64];
    for (u32 y = 0; y < 8; y += blk.h) {
        for (u32 x = 0; x < 8; x += blk.w) {
            const u32 bx = (sx * 8 + x) / blk.w, by = (sy * 8 + y) / blk.h;
            if (bx >= across || by >= high) {
                continue;  // beyond the data; overwritten below
            }
            readBlock(img, plan, src + (std::size_t(by) * across + bx) * blk.bytes, b);
            for (u32 j = 0; j < blk.h; j++) {
                for (u32 i = 0; i < blk.w; i++) {
                    v[(y + j) * 8 + x + i] = b[j * blk.w + i];
                }
            }
        }
    }
    if (tx * 8 + 8 > w) {
        const u32 last = (w - 1) & 7;
        const u32 from = tx > lastX ? 0 : last + 1;
        for (u32 y = 0; y < 8; y++) {
            const u32 edge = v[y * 8 + last];
            for (u32 x = from; x < 8; x++) {
                v[y * 8 + x] = edge;
            }
        }
    }
    if (ty * 8 + 8 > h) {
        const u32 last = (h - 1) & 7;
        const u32 from = ty > lastY ? 0 : last + 1;
        u32 row[8];
        for (u32 x = 0; x < 8; x++) {
            row[x] = v[last * 8 + x];
        }
        for (u32 y = from; y < 8; y++) {
            for (u32 x = 0; x < 8; x++) {
                v[y * 8 + x] = row[x];
            }
        }
    }
}

void writeTile(const u32 v[64], u32 bits, u8* out)
{
    for (u32 y = 0; y < 8; y++) {
        for (u32 x = 0; x < 8; x++) {
            const u32 t = v[(7 - y) * 8 + x], i = picaTilePos(x, y);
            switch (bits) {
            case 4: out[i >> 1] = i & 1 ? u8((out[i >> 1] & 0x0F) | t << 4) : u8((out[i >> 1] & 0xF0) | t); break;
            case 8: out[i] = u8(t); break;
            case 16:
                out[i * 2] = u8(t);
                out[i * 2 + 1] = u8(t >> 8);
                break;
            default:
                out[i * 4] = u8(t);
                out[i * 4 + 1] = u8(t >> 8);
                out[i * 4 + 2] = u8(t >> 16);
                out[i * 4 + 3] = u8(t >> 24);
                break;
            }
        }
    }
}

// A CMPR tile as four ETC1 / ETC1A4 blocks
void cmprTileToEtc(Etc1Encoder& etc, const u8* src, bool alpha, EtcEffort effort, u8* out)
{
    for (u32 sub = 0; sub < 4; sub++) {
        Rgba c[16], px[16];
        gxCmprBlock(src + (sub ^ 2) * 8, c);  // memory runs from the bottom up
        for (u32 i = 0; i < 16; i++) {
            px[i] = c[(3 - (i >> 2)) * 4 + (i & 3)];
        }
        if (alpha) {
            for (u32 i = 0; i < 16; i += 2) {
                *out++ = u8((px[(i & 3) * 4 + (i >> 2)].a ? 0x0F : 0) | (px[((i + 1) & 3) * 4 + (i >> 2)].a ? 0xF0 : 0));
            }
        }
        const u64 v = etc.encode(px, effort);
        for (u32 i = 0; i < 8; i++) {
            *out++ = u8(v >> (8 * i));
        }
    }
}

// Tile rows [from, to) of a level: w x h texels of GX data into a PICA level of outW x outH
void levelStrips(const GxImage& img, const DirectPlan& plan, EtcEffort effort, const u8* src, u32 w, u32 h, u32 outW,
                 u32 outH, u32 from, u32 to, u8* out)
{
    const u32 across = outW >> 3, high = outH >> 3, bits = picaBits(plan.format);
    const std::size_t tileBytes = bits * 8;
    std::unique_ptr<Etc1Encoder> etc;
    if (plan.format == PicaFormat::ETC1 || plan.format == PicaFormat::ETC1A4) {
        etc = std::make_unique<Etc1Encoder>();
    }
    for (u32 ty = from; ty < to && ty < high; ty++) {
        u8* o = out + std::size_t(high - 1 - ty) * across * tileBytes;
        for (u32 tx = 0; tx < across; tx++, o += tileBytes) {
            if (etc) {
                cmprTileToEtc(*etc, src + (std::size_t(ty) * across + tx) * 32, plan.format == PicaFormat::ETC1A4, effort, o);
            } else {
                u32 v[64];
                readTile(img, plan, src, w, h, tx, ty, v);
                writeTile(v, bits, o);
            }
        }
    }
}

u32 keptLevels(const GxImage& img, const AxisPlan& s, const AxisPlan& t)
{
    if (s.fit != AxisFit::Same || t.fit != AxisFit::Same) {
        return 1;  // GX has mipmaps for powers of two only; below 8 texels the PICA has none
    }
    const u32 most = picaMaxLevels(s.size, t.size);
    return img.levels < most ? img.levels : most;
}

}  // namespace

DecodeResult checkImage(const GxImage& img)
{
    if (!img.width || !img.height || img.width > 1024 || img.height > 1024 || !img.levels) {
        return DecodeResult::BadSize;
    }
    if (!gxFormatValid(u32(img.format))) {
        return DecodeResult::BadFormat;
    }
    if (!img.data || gxChainBytes(img.format, img.width, img.height, img.levels) > img.bytes) {
        return DecodeResult::ShortData;
    }
    if (gxIsPaletted(img.format) && (!img.tlut || !img.tlutEntries)) {
        return DecodeResult::NoPalette;
    }
    return DecodeResult::Ok;
}

AxisPlan planAxis(u32 dim, GxWrap wrap)
{
    AxisPlan a;
    const u32 size = fittingSize(dim);
    a.size = u16(size);
    a.wrap = mapWrap(wrap);
    if (size == dim) {
        return a;
    }
    a.scale = float(dim) / float(size);
    if (wrap == GxWrap::Clamp) {
        a.fit = AxisFit::Pad;
    } else if (!isPow2(dim)) {
        a.fit = AxisFit::Resample;
        a.scale = 1.0f;
    } else {
        a.fit = wrap == GxWrap::Repeat ? AxisFit::Tile : AxisFit::MirrorTile;
        a.wrap = PicaWrap::Repeat;
    }
    return a;
}

ErrorStats compareBitmaps(const Bitmap& want, const Bitmap& got, bool alphaUsed)
{
    Accumulator a;
    a.add(want, got, alphaUsed);
    return a.result();
}

DecodeResult convertBest(const GxImage& img, const GxSampler& s, const Policy& p, PicaTexture& out,
                         ConvertReport* report)
{
    if (const DecodeResult r = checkImage(img); r != DecodeResult::Ok) {
        return r;
    }
    const AxisPlan ps = planAxis(img.width, s.wrapS), pt = planAxis(img.height, s.wrapT);
    ConvertReport rep;
    rep.gxBytes = gxChainBytes(img.format, img.width, img.height, img.levels) + img.tlutEntries * 2;
    rep.approximateSize = ps.fit == AxisFit::Resample || pt.fit == AxisFit::Resample;

    const u32 levels = keptLevels(img, ps, pt);
    rep.levelsDropped = u8(img.levels - levels);
    std::vector<Bitmap> chain;
    for (u32 l = 0; l < levels; l++) {
        Bitmap b;
        if (const DecodeResult r = gxDecode(img, l, b, &rep.badPaletteIndices); r != DecodeResult::Ok) {
            return r;
        }
        chain.push_back(fitBitmap(b, ps, pt, s));
    }
    while (chain[0].w > p.maxDim || chain[0].h > p.maxDim) {
        if (chain.size() > 1) {
            chain.erase(chain.begin());
        } else {
            const bool halfW = chain[0].w > p.maxDim, halfH = chain[0].h > p.maxDim;
            if ((halfW && chain[0].w == kPicaMinDim) || (halfH && chain[0].h == kPicaMinDim)) {
                break;
            }
            chain[0] = halve(chain[0], halfW, halfH);
        }
        rep.approximateSize = true;
    }
    if (p.buildMips && chain.size() == 1) {
        for (u32 n = picaMaxLevels(chain[0].w, chain[0].h); n > 1; n--) {
            chain.push_back(halve(chain.back(), true, true));
        }
    }

    // Is there alpha to keep, and is it just the intensity again?
    bool opaque = true, sameAsRed = true;
    for (const Bitmap& b : chain) {
        for (const Rgba& c : b.px) {
            opaque &= c.a == 255;
            sameAsRed &= c.a == c.r;
        }
    }
    Policy use = p;
    use.alphaUsed = p.alphaUsed && !opaque;
    const bool fromRed = use.alphaUsed && p.alphaFromRed && sameAsRed;
    const bool noAlpha = !use.alphaUsed || fromRed;

    // Smallest first; of one size, what is exact or closest
    static const PicaFormat four[] = {PicaFormat::L4, PicaFormat::ETC1};
    static const PicaFormat eight[] = {PicaFormat::L8, PicaFormat::LA4, PicaFormat::ETC1A4};
    static const PicaFormat sixteen[] = {PicaFormat::LA8, PicaFormat::RGB565, PicaFormat::RGBA5551, PicaFormat::RGBA4};
    static const PicaFormat rest[] = {PicaFormat::RGB8};
    static const PicaFormat last[] = {PicaFormat::RGBA8};
    static const struct {
        const PicaFormat* f;
        u32 n;
    } groups[] = {{four, 2}, {eight, 3}, {sixteen, 4}, {rest, 1}, {last, 1}};

    Trial best{};
    std::vector<u8> data, bestData;
    bool found = false;
    for (const auto& g : groups) {
        for (u32 i = 0; i < g.n; i++) {
            const PicaFormat f = g.f[i];
            const bool etc = f == PicaFormat::ETC1 || f == PicaFormat::ETC1A4;
            const bool holdsAlpha = f == PicaFormat::LA4 || f == PicaFormat::LA8 || f == PicaFormat::ETC1A4 ||
                                    f == PicaFormat::RGBA5551 || f == PicaFormat::RGBA4 || f == PicaFormat::RGBA8;
            if ((!holdsAlpha && !noAlpha) || (etc && (!p.etc1 || p.goal == Policy::Goal::Exact)) ||
                (f == PicaFormat::ETC1 && !p.plainEtc1)) {
                continue;
            }
            const Trial t = tryFormat(chain, f, !holdsAlpha && fromRed ? AlphaFrom::Red : AlphaFrom::Texture, use, data);
            const bool better = !found || (t.error.exact && !best.error.exact) ||
                                (t.error.exact == best.error.exact && t.error.psnr > best.error.psnr + 0.001);
            if (goodEnough(t.error, use) && better) {
                found = true;
                best = t;
                std::swap(data, bestData);
            }
        }
        if (found) {
            break;
        }
    }

    out.format = best.format;
    out.alphaFrom = best.alphaFrom;
    out.width = u16(chain[0].w);
    out.height = u16(chain[0].h);
    out.levels = u8(chain.size());
    out.scaleS = ps.scale;
    out.scaleT = pt.scale;
    out.data = std::move(bestData);
    rep.error = best.error;
    rep.picaBytes = out.data.size();
    if (report) {
        *report = rep;
    }
    return DecodeResult::Ok;
}

DecodeResult planDirect(const GxImage& img, const GxSampler& s, const Policy& p, bool contentFree, DirectPlan& plan)
{
    if (const DecodeResult r = checkImage(img); r != DecodeResult::Ok) {
        return r;
    }
    plan = DirectPlan{};
    plan.s = planAxis(img.width, s.wrapS);
    plan.t = planAxis(img.height, s.wrapT);
    plan.levels = u8(keptLevels(img, plan.s, plan.t));
    const bool red = p.alphaFromRed && p.alphaUsed, plainL = red || !p.alphaUsed;
    const std::size_t bytes = gxChainBytes(img.format, img.width, img.height, plan.levels);

    switch (img.format) {
    case GxFormat::I4:
        plan.format = plainL ? PicaFormat::L4 : PicaFormat::LA4;
        plan.alphaFrom = red ? AlphaFrom::Red : AlphaFrom::Texture;
        break;
    case GxFormat::I8:
        plan.format = plainL ? PicaFormat::L8 : PicaFormat::LA8;
        plan.alphaFrom = red ? AlphaFrom::Red : AlphaFrom::Texture;
        break;
    case GxFormat::IA4: plan.format = PicaFormat::LA4; break;
    case GxFormat::IA8: plan.format = PicaFormat::LA8; break;
    case GxFormat::RGB565: plan.format = PicaFormat::RGB565; break;
    case GxFormat::RGBA8: plan.format = PicaFormat::RGBA8; break;
    case GxFormat::RGB5A3: {
        Rgb5a3Use use;
        if (contentFree) {
            use.soft = true;  // what holds any texel, if coarsely
        } else {
            for (std::size_t i = 0; i < bytes && !use.soft; i += 2) {
                use.see(be16(img.data + i));
            }
        }
        plan.format = formatFor(use);
        break;
    }
    case GxFormat::CMPR: {
        const bool clear = p.alphaUsed && (contentFree || cmprHasClear(img.data, bytes));
        if (p.etc1) {
            plan.format = clear || !p.plainEtc1 ? PicaFormat::ETC1A4 : PicaFormat::ETC1;
        } else {
            plan.format = clear ? PicaFormat::RGBA5551 : PicaFormat::RGB565;
        }
        break;
    }
    case GxFormat::C4:
    case GxFormat::C8:
    case GxFormat::C14X2: {
        u32 n = gxPaletteLimit(img.format);
        const u32 have = img.tlutEntries < n ? img.tlutEntries : n;
        n = img.format == GxFormat::C14X2 ? have : n;
        if (img.tlutFormat == GxTlutFormat::RGB5A3) {
            // Every entry counts, used by a texel or not: cheap, and the choice stays put when the texels change
            Rgb5a3Use use;
            for (u32 i = 0; i < have; i++) {
                use.see(be16(img.tlut + i * 2));
            }
            plan.format = formatFor(use);
        } else {
            plan.format = img.tlutFormat == GxTlutFormat::IA8 ? PicaFormat::LA8 : PicaFormat::RGB565;
        }
        plan.palette.assign(n, 0);  // entries the palette lacks: transparent black, or black in RGB565
        for (u32 i = 0; i < have; i++) {
            const u16 v = be16(img.tlut + i * 2);
            plan.palette[i] = img.order == kPlainOrder
                                  ? texel16(plan.format, img.tlutFormat, v)
                                  : u16(picaTexel(plan.format, reorder(gxTexel16(img.tlutFormat, v), img.order)));
        }
        break;
    }
    }
    bool swapped = img.order != kPlainOrder && img.format != GxFormat::I4 && img.format != GxFormat::I8;
    if (swapped) {
        // The format chosen still fits if alpha stays alpha, and greys if one channel feeds all three colors
        const u32 r = img.order & 3, g = img.order >> 2 & 3, b = img.order >> 4 & 3;
        const bool grey = plan.format == PicaFormat::LA4 || plan.format == PicaFormat::LA8;
        const bool one = r == g && g == b, fits = grey ? one || (r != 3 && g != 3 && b != 3) : img.order >> 6 == 3;
        if (!fits) {
            plan.format = PicaFormat::RGBA8;
            plan.palette.clear();
        }
        swapped = !fits || !gxIsPaletted(img.format);  // a swapped palette goes the quick way
    }
    const bool etc = plan.format == PicaFormat::ETC1 || plan.format == PicaFormat::ETC1A4;
    const auto rows = [etc](const AxisPlan& a) { return a.fit == AxisFit::Same || (a.fit == AxisFit::Pad && !etc); };
    plan.stripwise = rows(plan.s) && rows(plan.t) && !swapped;
    return DecodeResult::Ok;
}

std::size_t directBytes(const DirectPlan& plan)
{
    return picaChainBytes(plan.format, plan.s.size, plan.t.size, plan.levels);
}

u32 gxStrips(const GxImage& img)
{
    return (img.height + 7u) >> 3;
}

void gxStripRange(const GxImage& img, u32 strip, std::size_t& offset, std::size_t& bytes)
{
    const std::size_t all = gxLevelBytes(img.format, img.width, img.height);
    const std::size_t each = gxLevelBytes(img.format, img.width, 8);
    offset = strip * each;
    bytes = offset >= all ? 0 : all - offset < each ? all - offset : each;
}

void runDirectStrips(const GxImage& img, const DirectPlan& plan, EtcEffort effort, u32 from, u32 to, u8* out)
{
    levelStrips(img, plan, effort, img.data, img.width, img.height, plan.s.size, plan.t.size, from,
                to >= gxStrips(img) ? plan.t.size >> 3 : to, out);
}

DecodeResult runDirect(const GxImage& img, const DirectPlan& plan, EtcEffort effort, u8* out)
{
    if (plan.stripwise) {
        runDirectStrips(img, plan, effort, 0, gxStrips(img), out);
        const u8* src = img.data;
        for (u32 l = 1; l < plan.levels; l++) {  // only where both sides are kept
            src += gxLevelBytes(img.format, gxLevelDim(img.width, l - 1), gxLevelDim(img.height, l - 1));
            out += picaLevelBytes(plan.format, u32(plan.s.size) >> (l - 1), u32(plan.t.size) >> (l - 1));
            const u32 w = u32(plan.s.size) >> l, h = u32(plan.t.size) >> l;
            levelStrips(img, plan, effort, src, w, h, w, h, 0, h >> 3, out);
        }
        return DecodeResult::Ok;
    }
    // Sides below 8 that repeat, stretched ones, padded ETC1 and swapped channels: the long way round, in the format
    // already chosen
    GxSampler s;  // only for Resample's edges
    s.wrapS = plan.s.wrap == PicaWrap::Mirror ? GxWrap::Mirror : GxWrap::Repeat;
    s.wrapT = plan.t.wrap == PicaWrap::Mirror ? GxWrap::Mirror : GxWrap::Repeat;
    for (u32 l = 0; l < plan.levels; l++) {
        Bitmap b;
        if (const DecodeResult r = gxDecode(img, l, b); r != DecodeResult::Ok) {
            return r;
        }
        const Bitmap fitted = l ? std::move(b) : fitBitmap(b, plan.s, plan.t, s);
        picaEncodeLevel(fitted, plan.format, effort, false, out);
        out += picaLevelBytes(plan.format, fitted.w, fitted.h);
    }
    return DecodeResult::Ok;
}

DecodeResult convertDirect(const GxImage& img, const GxSampler& s, const Policy& p, PicaTexture& out)
{
    DirectPlan plan;
    if (const DecodeResult r = planDirect(img, s, p, false, plan); r != DecodeResult::Ok) {
        return r;
    }
    out.format = plan.format;
    out.alphaFrom = plan.alphaFrom;
    out.width = plan.s.size;
    out.height = plan.t.size;
    out.levels = plan.levels;
    out.scaleS = plan.s.scale;
    out.scaleT = plan.t.scale;
    out.data.assign(directBytes(plan), 0);
    return runDirect(img, plan, p.effort, out.data.data());
}

PicaSampler convertSampler(const GxSampler& s, const AxisPlan& planS, const AxisPlan& planT, u32 picaLevels,
                           u32 topLevelsDropped)
{
    PicaSampler o;
    o.wrapS = planS.wrap;
    o.wrapT = planT.wrap;
    o.magLinear = s.magLinear;
    o.minLinear = s.minFilter == GxFilter::Linear || s.minFilter == GxFilter::LinMipNear || s.minFilter == GxFilter::LinMipLin;
    o.mipLinear = s.minFilter == GxFilter::NearMipLin || s.minFilter == GxFilter::LinMipLin;
    const bool mips = s.minFilter >= GxFilter::NearMipNear;
    const s32 top = s32(picaLevels) - 1;
    const auto level = [&](float lod) {
        const s32 l = s32(lod + 0.5f) - s32(topLevelsDropped);
        return u8(l < 0 ? 0 : l > top ? top : l);
    };
    o.maxLevel = mips ? level(s.maxLod) : 0;
    o.minLevel = mips ? level(s.minLod) : 0;
    o.lodBias = s.lodBias < -4.0f ? -4.0f : s.lodBias > 3.99f ? 3.99f : s.lodBias;
    return o;
}

}  // namespace xd::tex
