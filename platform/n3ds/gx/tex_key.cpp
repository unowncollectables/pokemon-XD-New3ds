#include "tex_key.h"

#include <cstring>

namespace xd::tex {

namespace {

inline u32 turn(u32 v, u32 n)
{
    return v << n | v >> (32 - n);
}
inline u32 word(const u8* p)
{
    u32 v;
    std::memcpy(&v, p, 4);  // both targets are little-endian
    return v;
}
inline u32 finish(u32 h)
{
    h ^= h >> 15;
    h *= 0x84947551u;
    h ^= h >> 12;
    h *= 0xFB852019u;
    h ^= h >> 15;
    return h;
}
// Odd multipliers, so that every step can be undone and no input word is lost
const u32 kMul[4] = {0x5FF2A373u, 0x5B5E1BD7u, 0xEC38E6DDu, 0xF4310303u};

}  // namespace

u64 hashBytes(const void* data, std::size_t bytes, u32 seed)
{
    const u8* p = static_cast<const u8*>(data);
    u32 h[4] = {seed ^ 0xFE23CB35u, seed ^ 0x45ED1FE2u, seed ^ 0xFBDF4E9Fu, seed ^ 0x5EEB9B74u};
    std::size_t n = bytes;
    for (; n >= 16; n -= 16, p += 16) {
        for (u32 i = 0; i < 4; i++) {
            h[i] = turn((h[i] ^ word(p + i * 4)) * kMul[i], 13) + kMul[i];
        }
    }
    u8 tail[16] = {};
    std::memcpy(tail, p, n);
    for (u32 i = 0; i < 4; i++) {
        h[i] = turn((h[i] ^ word(tail + i * 4)) * kMul[i], 13) + kMul[i];
    }
    const u32 len = u32(bytes);
    const u32 a = finish(h[0] + turn(h[1], 7) * 5 + turn(h[2], 12) * 9 + turn(h[3], 18) * 17 + len);
    const u32 b = finish((h[1] ^ turn(h[0], 21)) + (h[3] ^ turn(h[2], 9)) * 0xC78958FBu + ~len);
    return u64(finish(a + b * 0xE2A9286Du)) << 32 | finish(b ^ turn(a, 16));
}

bool operator<(const TextureKey& a, const TextureKey& b)
{
    const auto shape = [](const TextureKey& k) {
        return u64(k.width) << 48 | u64(k.height) << 32 | u64(k.format) << 24 | u64(k.order) << 16 |
               u64(k.levels) << 8 | k.fit;
    };
    return a.image != b.image ? a.image < b.image : a.tlut != b.tlut ? a.tlut < b.tlut : shape(a) < shape(b);
}

u64 hashTlut(const GxImage& img)
{
    if (!gxIsPaletted(img.format) || !img.tlut) {
        return 0;
    }
    const u32 most = gxPaletteLimit(img.format), n = img.tlutEntries < most ? img.tlutEntries : most;
    return hashBytes(img.tlut, std::size_t(n) * 2, u32(img.tlutFormat) + 1);
}

TextureKey makeKey(const GxImage& img, const GxSampler& s)
{
    TextureKey k;
    k.image = hashBytes(img.data, gxChainBytes(img.format, img.width, img.height, img.levels));
    k.tlut = hashTlut(img);
    k.width = img.width;
    k.height = img.height;
    k.format = u8(u32(img.format) | (gxIsPaletted(img.format) ? u32(img.tlutFormat) << 4 : 0));
    k.order = img.order;
    k.levels = img.levels;
    k.fit = u8(u32(planAxis(img.width, s.wrapS).fit) << 4 | u32(planAxis(img.height, s.wrapT).fit));
    return k;
}

}  // namespace xd::tex
