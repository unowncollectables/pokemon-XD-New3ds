// What identifies a texture's content, the same on the 3DS and in the offline tool.
#pragma once

#include "tex_convert.h"

namespace xd::tex {

// 64 bits over any bytes, made of 32-bit steps for the ARM11. Not for anything that must resist an attacker.
u64 hashBytes(const void* data, std::size_t bytes, u32 seed = 0);

struct TextureKey {
    u64 image = 0;  // every level that can be sampled
    u64 tlut = 0;   // the entries the format can reach; 0 without a palette
    u16 width = 0, height = 0;
    u8 format = 0;  // GxFormat, and GxTlutFormat << 4
    u8 order = kPlainOrder;
    u8 levels = 0;
    u8 fit = 0;  // AxisFit of s and t (4 bits each): one image may need two shapes under two wrap modes
};
inline bool operator==(const TextureKey& a, const TextureKey& b)
{
    return a.image == b.image && a.tlut == b.tlut && a.width == b.width && a.height == b.height &&
           a.format == b.format && a.order == b.order && a.levels == b.levels && a.fit == b.fit;
}
bool operator<(const TextureKey& a, const TextureKey& b);  // the pack's order

TextureKey makeKey(const GxImage& img, const GxSampler& s);
u64 hashTlut(const GxImage& img);  // what makeKey puts into tlut

}  // namespace xd::tex
