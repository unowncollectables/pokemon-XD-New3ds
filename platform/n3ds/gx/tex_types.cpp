#include "tex_types.h"

namespace xd::tex {

bool gxFormatValid(u32 raw)
{
    return raw <= 6 || (raw >= 8 && raw <= 10) || raw == 14;
}

bool gxIsPaletted(GxFormat f)
{
    return f == GxFormat::C4 || f == GxFormat::C8 || f == GxFormat::C14X2;
}

const char* gxFormatName(GxFormat f)
{
    switch (f) {
    case GxFormat::I4: return "I4";
    case GxFormat::I8: return "I8";
    case GxFormat::IA4: return "IA4";
    case GxFormat::IA8: return "IA8";
    case GxFormat::RGB565: return "RGB565";
    case GxFormat::RGB5A3: return "RGB5A3";
    case GxFormat::RGBA8: return "RGBA8";
    case GxFormat::C4: return "C4";
    case GxFormat::C8: return "C8";
    case GxFormat::C14X2: return "C14X2";
    case GxFormat::CMPR: return "CMPR";
    }
    return "?";
}

GxBlock gxBlock(GxFormat f)
{
    switch (f) {
    case GxFormat::I4:
    case GxFormat::C4:
    case GxFormat::CMPR: return {8, 8, 32};
    case GxFormat::I8:
    case GxFormat::IA4:
    case GxFormat::C8: return {8, 4, 32};
    case GxFormat::RGBA8: return {4, 4, 64};
    default: return {4, 4, 32};
    }
}

u32 gxLevelDim(u32 dim, u32 level)
{
    const u32 d = dim >> level;
    return d ? d : 1;
}

std::size_t gxLevelBytes(GxFormat f, u32 w, u32 h)
{
    const GxBlock b = gxBlock(f);
    return std::size_t((w + b.w - 1) / b.w) * ((h + b.h - 1) / b.h) * b.bytes;
}

std::size_t gxChainBytes(GxFormat f, u32 w, u32 h, u32 levels)
{
    std::size_t n = 0;
    for (u32 l = 0; l < levels; l++) {
        n += gxLevelBytes(f, gxLevelDim(w, l), gxLevelDim(h, l));
    }
    return n;
}

u32 gxPaletteLimit(GxFormat f)
{
    switch (f) {
    case GxFormat::C4: return 16;
    case GxFormat::C8: return 256;
    case GxFormat::C14X2: return 16384;
    default: return 0;
    }
}

u32 gxLevelsFor(u32 w, u32 h, bool mipmap, float maxLod)
{
    if (!mipmap || !(maxLod > 0.0f)) {
        return 1;
    }
    u32 full = 1;
    for (u32 d = w > h ? w : h; d > 1; d >>= 1) {
        full++;
    }
    u32 top = maxLod >= 10.0f ? 10 : u32(maxLod);
    if (float(top) < maxLod) {
        top++;  // 2.5 blends levels 2 and 3
    }
    return top + 1 < full ? top + 1 : full;
}

const char* picaFormatName(PicaFormat f)
{
    static const char* const names[kPicaFormats] = {"RGBA8", "RGB8", "RGBA5551", "RGB565", "RGBA4", "LA8", "HILO8",
                                                    "L8",    "A8",   "LA4",      "L4",     "A4",    "ETC1", "ETC1A4"};
    return u32(f) < kPicaFormats ? names[u32(f)] : "?";
}

u32 picaBits(PicaFormat f)
{
    static const u8 bits[kPicaFormats] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8};
    return u32(f) < kPicaFormats ? bits[u32(f)] : 0;
}

u32 picaMaxLevels(u32 w, u32 h)
{
    u32 n = 1;
    for (u32 d = w < h ? w : h; d > kPicaMinDim; d >>= 1) {
        n++;
    }
    return n;
}

std::size_t picaLevelBytes(PicaFormat f, u32 w, u32 h)
{
    return std::size_t(w) * h * picaBits(f) / 8;
}

std::size_t picaChainBytes(PicaFormat f, u32 w, u32 h, u32 levels)
{
    std::size_t n = 0;
    for (u32 l = 0; l < levels; l++) {
        n += picaLevelBytes(f, w >> l, h >> l);
    }
    return n;
}

}  // namespace xd::tex
