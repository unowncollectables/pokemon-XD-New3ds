#include "tex_gx_decode.h"

namespace xd::tex {

namespace {

inline u16 be16(const u8* p)
{
    return u16(p[0] << 8 | p[1]);
}
inline u8 up3(u32 v)
{
    return u8(v << 5 | v << 2 | v >> 1);
}
inline u8 up4(u32 v)
{
    return u8(v << 4 | v);
}
inline u8 up5(u32 v)
{
    return u8(v << 3 | v >> 2);
}
inline u8 up6(u32 v)
{
    return u8(v << 2 | v >> 4);
}
inline Rgba grey(u8 i, u8 a)
{
    return {i, i, i, a};
}

}  // namespace

const char* decodeResultName(DecodeResult r)
{
    switch (r) {
    case DecodeResult::Ok: return "ok";
    case DecodeResult::BadSize: return "size not 1..1024";
    case DecodeResult::BadFormat: return "unknown format";
    case DecodeResult::ShortData: return "image data too short";
    case DecodeResult::NoPalette: return "palette missing";
    }
    return "?";
}

Rgba gxTexel16(GxTlutFormat f, u16 v)
{
    switch (f) {
    case GxTlutFormat::IA8: return grey(u8(v), u8(v >> 8));
    case GxTlutFormat::RGB565: return {up5(v >> 11), up6(v >> 5 & 63), up5(v & 31), 255};
    case GxTlutFormat::RGB5A3: break;
    }
    if (v & 0x8000) {
        return {up5(v >> 10 & 31), up5(v >> 5 & 31), up5(v & 31), 255};
    }
    return {up4(v >> 8 & 15), up4(v >> 4 & 15), up4(v & 15), up3(v >> 12 & 7)};
}

void gxCmprBlock(const u8* src, Rgba out[16])
{
    const u16 c0 = be16(src), c1 = be16(src + 2);
    Rgba pal[4];
    pal[0] = gxTexel16(GxTlutFormat::RGB565, c0);
    pal[1] = gxTexel16(GxTlutFormat::RGB565, c1);
    // The GameCube blends 5:3 and 3:5 where S3TC on a PC blends 2:1 and 1:2.
    const auto mix = [](u8 a, u8 b) { return u8((a * 5 + b * 3) >> 3); };
    const auto half = [](u8 a, u8 b) { return u8((a + b) >> 1); };
    if (c0 > c1) {
        pal[2] = {mix(pal[0].r, pal[1].r), mix(pal[0].g, pal[1].g), mix(pal[0].b, pal[1].b), 255};
        pal[3] = {mix(pal[1].r, pal[0].r), mix(pal[1].g, pal[0].g), mix(pal[1].b, pal[0].b), 255};
    } else {
        pal[2] = {half(pal[0].r, pal[1].r), half(pal[0].g, pal[1].g), half(pal[0].b, pal[1].b), 255};
        pal[3] = pal[2];  // the transparent entry keeps the midpoint's color
        pal[3].a = 0;
    }
    for (u32 y = 0; y < 4; y++) {
        for (u32 x = 0; x < 4; x++) {
            out[y * 4 + x] = pal[src[4 + y] >> (6 - 2 * x) & 3];
        }
    }
}

DecodeResult gxDecode(const GxImage& img, u32 level, Bitmap& out, u32* badIndices)
{
    if (!img.width || !img.height || img.width > 1024 || img.height > 1024 || level >= img.levels) {
        return DecodeResult::BadSize;
    }
    if (!gxFormatValid(u32(img.format))) {
        return DecodeResult::BadFormat;
    }
    if (!img.data || gxChainBytes(img.format, img.width, img.height, level + 1) > img.bytes) {
        return DecodeResult::ShortData;
    }
    if (gxIsPaletted(img.format) && (!img.tlut || !img.tlutEntries)) {
        return DecodeResult::NoPalette;
    }

    const u8* src = img.data + gxChainBytes(img.format, img.width, img.height, level);
    const u32 w = gxLevelDim(img.width, level), h = gxLevelDim(img.height, level);
    const GxBlock blk = gxBlock(img.format);
    out.w = w;
    out.h = h;
    out.px.resize(std::size_t(w) * h);
    u32 bad = 0;
    const auto lookup = [&](u32 i) -> Rgba {
        if (i >= img.tlutEntries) {
            bad++;
            return {0, 0, 0, 0};
        }
        return gxTexel16(img.tlutFormat, be16(img.tlut + i * 2));
    };

    for (u32 by = 0; by < h; by += blk.h) {
        for (u32 bx = 0; bx < w; bx += blk.w, src += blk.bytes) {
            Rgba cmpr[4][16];
            if (img.format == GxFormat::CMPR) {
                for (u32 s = 0; s < 4; s++) {
                    gxCmprBlock(src + s * 8, cmpr[s]);
                }
            }
            for (u32 y = 0; y < blk.h && by + y < h; y++) {
                for (u32 x = 0; x < blk.w && bx + x < w; x++) {
                    const u32 i = y * blk.w + x;
                    Rgba c{};
                    switch (img.format) {
                    case GxFormat::I4: {
                        const u8 v = up4(src[i >> 1] >> (i & 1 ? 0 : 4) & 15);
                        c = grey(v, v);
                        break;
                    }
                    case GxFormat::I8: c = grey(src[i], src[i]); break;
                    case GxFormat::IA4: c = grey(up4(src[i] & 15), up4(src[i] >> 4)); break;
                    case GxFormat::IA8: c = gxTexel16(GxTlutFormat::IA8, be16(src + i * 2)); break;
                    case GxFormat::RGB565: c = gxTexel16(GxTlutFormat::RGB565, be16(src + i * 2)); break;
                    case GxFormat::RGB5A3: c = gxTexel16(GxTlutFormat::RGB5A3, be16(src + i * 2)); break;
                    case GxFormat::RGBA8:  // 16 AR pairs, then 16 GB pairs
                        c = {src[i * 2 + 1], src[32 + i * 2], src[33 + i * 2], src[i * 2]};
                        break;
                    case GxFormat::C4: c = lookup(src[i >> 1] >> (i & 1 ? 0 : 4) & 15); break;
                    case GxFormat::C8: c = lookup(src[i]); break;
                    case GxFormat::C14X2: c = lookup(be16(src + i * 2) & 0x3FFF); break;
                    case GxFormat::CMPR: c = cmpr[(y >> 2) * 2 + (x >> 2)][(y & 3) * 4 + (x & 3)]; break;
                    }
                    out.at(bx + x, by + y) = img.order == kPlainOrder ? c : reorder(c, img.order);
                }
            }
        }
    }
    if (badIndices) {
        *badIndices += bad;
    }
    return DecodeResult::Ok;
}

}  // namespace xd::tex
