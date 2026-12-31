// Test pictures and GX data, all computed here: nothing comes from a game.
#pragma once

#include "tex_gx_decode.h"

#include <string>

namespace xd::tex::gen {

struct Random {
    u32 state;
    explicit Random(u32 seed) : state(seed * 568310739u | 1) {}
    u32 next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    u32 below(u32 n) { return u32((u64(next()) * n) >> 32); }
};

std::vector<u8> randomBytes(std::size_t n, u32 seed);

// The kinds of picture a game like this uses
Bitmap ground(u32 w, u32 h, u32 seed);   // noise in several sizes, earth colors
Bitmap sky(u32 w, u32 h);                // slow gradient
Bitmap skin(u32 w, u32 h, u32 seed);     // flat color areas with soft shading and drawn lines
Bitmap eye(u32 w, u32 h);                // hard edges between saturated colors
Bitmap leaves(u32 w, u32 h, u32 seed);   // cut-out alpha
Bitmap icon(u32 w, u32 h);               // interface: outline, saturated fill, soft alpha rim
Bitmap glow(u32 w, u32 h);               // white, soft round alpha
Bitmap text(u32 w, u32 h, u32 seed);     // grey strokes with 16 levels, alpha the same
Bitmap metal(u32 w, u32 h, u32 seed);    // opaque greys

// GX data for level 0 (or any single level) of a picture. Paletted formats need gxPalettize.
std::vector<u8> gxEncode(const Bitmap& b, GxFormat f);
struct Palettized {
    std::vector<u8> texels, tlut;
    u32 entries;
};
Palettized gxPalettize(const Bitmap& b, GxFormat f, GxTlutFormat tlutFormat);
Bitmap shrink(const Bitmap& b);  // the next level
std::vector<u8> gxEncodeChain(const Bitmap& b, GxFormat f, u32 levels);

}  // namespace xd::tex::gen
