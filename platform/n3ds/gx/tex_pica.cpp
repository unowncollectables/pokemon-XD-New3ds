#include "tex_pica.h"

namespace xd::tex {

namespace {

inline u32 down(u32 v, u32 top)  // 8 bits to 0..top, nearest
{
    return (v * top + 127) / 255;
}
inline u8 up(u32 v, u32 bits)
{
    switch (bits) {
    case 1: return v ? 255 : 0;
    case 4: return u8(v * 17);
    case 5: return u8(v << 3 | v >> 2);
    case 6: return u8(v << 2 | v >> 4);
    default: return u8(v);
    }
}
// What an L format stores for a color: exact for greys, the usual weights otherwise
inline u32 luma(Rgba c)
{
    return c.r == c.g && c.g == c.b ? c.r : (c.r * 77u + c.g * 150u + c.b * 29u + 128) >> 8;
}

inline u32 pack(PicaFormat f, Rgba c)
{
    switch (f) {
    case PicaFormat::RGBA8: return u32(c.r) << 24 | u32(c.g) << 16 | u32(c.b) << 8 | c.a;
    case PicaFormat::RGB8: return u32(c.r) << 16 | u32(c.g) << 8 | c.b;
    case PicaFormat::RGBA5551: return down(c.r, 31) << 11 | down(c.g, 31) << 6 | down(c.b, 31) << 1 | (c.a >= 128);
    case PicaFormat::RGB565: return down(c.r, 31) << 11 | down(c.g, 63) << 5 | down(c.b, 31);
    case PicaFormat::RGBA4: return down(c.r, 15) << 12 | down(c.g, 15) << 8 | down(c.b, 15) << 4 | down(c.a, 15);
    case PicaFormat::LA8: return luma(c) << 8 | c.a;
    case PicaFormat::L8: return luma(c);
    case PicaFormat::A8: return c.a;
    case PicaFormat::LA4: return down(luma(c), 15) << 4 | down(c.a, 15);
    case PicaFormat::L4: return down(luma(c), 15);
    case PicaFormat::A4: return down(c.a, 15);
    default: return 0;
    }
}

inline Rgba unpack(PicaFormat f, u32 v)
{
    const auto grey = [](u8 l, u8 a) -> Rgba { return {l, l, l, a}; };
    switch (f) {
    case PicaFormat::RGBA8: return {u8(v >> 24), u8(v >> 16), u8(v >> 8), u8(v)};
    case PicaFormat::RGB8: return {u8(v >> 16), u8(v >> 8), u8(v), 255};
    case PicaFormat::RGBA5551: return {up(v >> 11 & 31, 5), up(v >> 6 & 31, 5), up(v >> 1 & 31, 5), up(v & 1, 1)};
    case PicaFormat::RGB565: return {up(v >> 11 & 31, 5), up(v >> 5 & 63, 6), up(v & 31, 5), 255};
    case PicaFormat::RGBA4: return {up(v >> 12 & 15, 4), up(v >> 8 & 15, 4), up(v >> 4 & 15, 4), up(v & 15, 4)};
    case PicaFormat::LA8: return grey(u8(v >> 8), u8(v));
    case PicaFormat::L8: return grey(u8(v), 255);
    case PicaFormat::A8: return grey(0, u8(v));
    case PicaFormat::LA4: return grey(up(v >> 4 & 15, 4), up(v & 15, 4));
    case PicaFormat::L4: return grey(up(v & 15, 4), 255);
    case PicaFormat::A4: return grey(0, up(v & 15, 4));
    default: return {0, 0, 0, 0};
    }
}

}  // namespace

u32 picaTilePos(u32 x, u32 y)
{
    return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
}

u32 picaTexel(PicaFormat f, Rgba c)
{
    return pack(f, c);
}

Rgba picaQuantize(PicaFormat f, Rgba c)
{
    return unpack(f, pack(f, c));
}

void picaEncodeLevel(const Bitmap& img, PicaFormat f, EtcEffort effort, bool skipTransparent, u8* out)
{
    const u32 w = img.w, h = img.h;
    if (f == PicaFormat::ETC1 || f == PicaFormat::ETC1A4) {
        const bool alpha = f == PicaFormat::ETC1A4;
        Etc1Encoder etc;
        for (u32 ty = 0; ty < h; ty += 4) {
            for (u32 tx = 0; tx < w; tx += 4) {
                Rgba px[16];
                for (u32 y = 0; y < 4; y++) {
                    for (u32 x = 0; x < 4; x++) {
                        px[y * 4 + x] = img.at(tx + x, h - 1 - (ty + y));
                    }
                }
                // four blocks a tile: left, right, then the next row of blocks
                const u32 tile = (ty >> 3) * (w >> 3) + (tx >> 3), sub = (ty >> 2 & 1) * 2 + (tx >> 2 & 1);
                u8* o = out + std::size_t(tile * 4 + sub) * (alpha ? 16 : 8);
                if (alpha) {
                    for (u32 i = 0; i < 16; i += 2) {  // column by column, low nibble first
                        const u32 a = down(px[(i & 3) * 4 + (i >> 2)].a, 15);
                        const u32 b = down(px[((i + 1) & 3) * 4 + (i >> 2)].a, 15);
                        *o++ = u8(a | b << 4);
                    }
                }
                const u64 v = etc.encode(px, effort, skipTransparent);
                for (u32 i = 0; i < 8; i++) {
                    *o++ = u8(v >> (8 * i));
                }
            }
        }
        return;
    }
    const u32 bits = picaBits(f), bytes = bits / 8;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            const u32 v = pack(f, img.at(x, h - 1 - y));
            const std::size_t i = std::size_t((y >> 3) * (w >> 3) + (x >> 3)) * 64 + picaTilePos(x & 7, y & 7);
            if (bits == 4) {
                u8& o = out[i >> 1];
                o = i & 1 ? u8((o & 0x0F) | v << 4) : u8((o & 0xF0) | v);
            } else {
                for (u32 b = 0; b < bytes; b++) {
                    out[i * bytes + b] = u8(v >> (8 * b));
                }
            }
        }
    }
}

void picaDecodeLevel(const u8* data, PicaFormat f, u32 w, u32 h, AlphaFrom alphaFrom, Bitmap& out)
{
    out.w = w;
    out.h = h;
    out.px.resize(std::size_t(w) * h);
    if (f == PicaFormat::ETC1 || f == PicaFormat::ETC1A4) {
        const bool alpha = f == PicaFormat::ETC1A4;
        const u8* p = data;
        for (u32 ty = 0; ty < h; ty += 8) {
            for (u32 tx = 0; tx < w; tx += 8) {
                for (u32 sub = 0; sub < 4; sub++) {
                    const u8* a = p;
                    p += alpha ? 8 : 0;
                    u64 v = 0;
                    for (u32 i = 0; i < 8; i++) {
                        v |= u64(*p++) << (8 * i);
                    }
                    Rgba px[16];
                    etc1Decode(v, px);
                    for (u32 x = 0; x < 4; x++) {
                        for (u32 y = 0; y < 4; y++) {
                            Rgba c = px[y * 4 + x];
                            const u32 i = x * 4 + y;
                            c.a = alpha ? up(a[i >> 1] >> (i & 1 ? 4 : 0) & 15, 4) : 255;
                            c.a = alphaFrom == AlphaFrom::Red ? c.r : c.a;
                            out.at(tx + (sub & 1) * 4 + x, h - 1 - (ty + (sub >> 1) * 4 + y)) = c;
                        }
                    }
                }
            }
        }
        return;
    }
    const u32 bits = picaBits(f), bytes = bits / 8;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            const std::size_t i = std::size_t((y >> 3) * (w >> 3) + (x >> 3)) * 64 + picaTilePos(x & 7, y & 7);
            u32 v = 0;
            if (bits == 4) {
                v = data[i >> 1] >> (i & 1 ? 4 : 0) & 15;
            } else {
                for (u32 b = 0; b < bytes; b++) {
                    v |= u32(data[i * bytes + b]) << (8 * b);
                }
            }
            Rgba c = unpack(f, v);
            c.a = alphaFrom == AlphaFrom::Red ? c.r : c.a;
            out.at(x, h - 1 - y) = c;
        }
    }
}

}  // namespace xd::tex
