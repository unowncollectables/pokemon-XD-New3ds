// Texture vocabulary shared by the decoder, the converter, the cache and the pack tool.
// No 3DS headers here: everything that includes this file builds and runs on a PC.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace xd::tex {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s32 = std::int32_t;

// ---- GameCube side -------------------------------------------------------------------------

// Values are the hardware's (GXTexFmt / GXCITexFmt), so a GXTexObj's field can be cast.
enum class GxFormat : u8 {
    I4 = 0x0,
    I8 = 0x1,
    IA4 = 0x2,
    IA8 = 0x3,
    RGB565 = 0x4,
    RGB5A3 = 0x5,
    RGBA8 = 0x6,
    C4 = 0x8,
    C8 = 0x9,
    C14X2 = 0xA,
    CMPR = 0xE,
};

// GXTlutFmt
enum class GxTlutFormat : u8 { IA8 = 0, RGB565 = 1, RGB5A3 = 2 };

// GXTexWrapMode
enum class GxWrap : u8 { Clamp = 0, Repeat = 1, Mirror = 2 };

// GXTexFilter
enum class GxFilter : u8 { Near = 0, Linear = 1, NearMipNear = 2, LinMipNear = 3, NearMipLin = 4, LinMipLin = 5 };

bool gxFormatValid(u32 raw);
bool gxIsPaletted(GxFormat f);
const char* gxFormatName(GxFormat f);

// Block shape of a format. Every GX format is stored as 32-byte blocks (RGBA8: 64).
struct GxBlock {
    u8 w, h, bytes;
};
GxBlock gxBlock(GxFormat f);

// Size in bytes: gxLevelBytes for a single w x h level, gxChainBytes for a whole mipmap chain of `levels` levels, which
// the texture unit expects without gaps.
std::size_t gxLevelBytes(GxFormat f, u32 w, u32 h);
std::size_t gxChainBytes(GxFormat f, u32 w, u32 h, u32 levels);
u32 gxLevelDim(u32 dim, u32 level);  // max(1, dim >> level)
u32 gxPaletteLimit(GxFormat f);      // 16, 256, 16384; 0 for formats without a palette

// Which decoded channel each output channel reads, 2 bits each (r lowest), as a TEV swap table for a texture asks:
// the PICA's combiners cannot swap channels, so such a texture is converted with them swapped.
constexpr u8 gxOrder(u32 r, u32 g, u32 b, u32 a)
{
    return u8(r | g << 2 | b << 4 | a << 6);
}
constexpr u8 kPlainOrder = gxOrder(0, 1, 2, 3);

struct GxImage {
    const u8* data = nullptr;  // level 0; further levels follow it directly
    std::size_t bytes = 0;     // readable bytes at data; the decoder never reads beyond them
    u16 width = 0, height = 0;
    GxFormat format = GxFormat::I4;
    u8 levels = 1;             // see gxLevelsFor()
    const u8* tlut = nullptr;  // big-endian 16-bit entries
    u32 tlutEntries = 0;
    GxTlutFormat tlutFormat = GxTlutFormat::RGB5A3;
    u8 order = kPlainOrder;
};

struct GxSampler {
    GxWrap wrapS = GxWrap::Clamp, wrapT = GxWrap::Clamp;
    GxFilter minFilter = GxFilter::Linear;
    bool magLinear = true;
    float minLod = 0.0f, maxLod = 0.0f, lodBias = 0.0f;
};

// How many levels a texture object can sample. `mipmap` is GXInitTexObj's flag. A maxLod of 0 with the flag set means
// one level (GSmaterialSetTexture in XD produces exactly that), so the levels behind it are never read.
u32 gxLevelsFor(u32 w, u32 h, bool mipmap, float maxLod);

// ---- PICA200 side --------------------------------------------------------------------------

// Values are the hardware's (GPUREG_TEXUNITn_TYPE).
enum class PicaFormat : u8 {
    RGBA8 = 0x0,
    RGB8 = 0x1,
    RGBA5551 = 0x2,
    RGB565 = 0x3,
    RGBA4 = 0x4,
    LA8 = 0x5,
    HILO8 = 0x6,  // never produced here
    L8 = 0x7,
    A8 = 0x8,
    LA4 = 0x9,
    L4 = 0xA,
    A4 = 0xB,
    ETC1 = 0xC,
    ETC1A4 = 0xD,
};
constexpr u32 kPicaFormats = 14;

const char* picaFormatName(PicaFormat f);
u32 picaBits(PicaFormat f);  // per texel
constexpr u32 kPicaMinDim = 8, kPicaMaxDim = 1024;
u32 picaMaxLevels(u32 w, u32 h);  // levels until the shorter side is 8
std::size_t picaLevelBytes(PicaFormat f, u32 w, u32 h);
std::size_t picaChainBytes(PicaFormat f, u32 w, u32 h, u32 levels);

// Values are the hardware's (wrap fields of GPUREG_TEXUNITn_PARAM).
enum class PicaWrap : u8 { ClampEdge = 0, ClampBorder = 1, Repeat = 2, Mirror = 3 };

// GX returns intensity in alpha as well for I4 and I8; the PICA's L formats return alpha 1.
// FromRed says "the combiner stage must take this texture's alpha from its red channel"
// (operand SRC_R / ONE_MINUS_SRC_R on the alpha side), which makes L4 and L8 exact for I4 and I8.
enum class AlphaFrom : u8 { Texture, Red };

struct PicaSampler {
    PicaWrap wrapS = PicaWrap::ClampEdge, wrapT = PicaWrap::ClampEdge;
    bool magLinear = true, minLinear = true, mipLinear = false;
    u8 minLevel = 0, maxLevel = 0;
    float lodBias = 0.0f;
};

struct PicaTexture {
    PicaFormat format = PicaFormat::RGBA8;
    u16 width = 0, height = 0;  // powers of two, 8..1024
    u8 levels = 0;
    AlphaFrom alphaFrom = AlphaFrom::Texture;
    // GX texture coordinates times these give the PICA's. 1 unless the image was padded or tiled.
    float scaleS = 1.0f, scaleT = 1.0f;
    std::vector<u8> data;  // all levels, level 0 first
};

// Plain 8-bit RGBA, top row first: what every GX format decodes to.
struct Rgba {
    u8 r, g, b, a;
};
inline bool operator==(Rgba x, Rgba y) { return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a; }

inline Rgba reorder(Rgba c, u8 order)
{
    const u8 v[4] = {c.r, c.g, c.b, c.a};
    return {v[order & 3], v[order >> 2 & 3], v[order >> 4 & 3], v[order >> 6]};
}

struct Bitmap {
    u32 w = 0, h = 0;
    std::vector<Rgba> px;
    Rgba& at(u32 x, u32 y) { return px[std::size_t(y) * w + x]; }
    const Rgba& at(u32 x, u32 y) const { return px[std::size_t(y) * w + x]; }
};

}  // namespace xd::tex
