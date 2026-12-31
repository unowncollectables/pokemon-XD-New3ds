// The PICA200's texture layout: 8x8 tiles in rows, texels inside a tile in Z order, and t = 0 at the LAST row in memory.
// The writer therefore stores a picture bottom row first, and GX texture coordinates (t = 0 at the top) work unchanged,
// repeats and mirrors included.
#pragma once

#include "tex_etc1.h"
#include "tex_types.h"

namespace xd::tex {

// Z order position (0..63) of texel (x, y) in a tile
u32 picaTilePos(u32 x, u32 y);

// The nearest texel value in a non-ETC format, as the bits stored
u32 picaTexel(PicaFormat f, Rgba c);
// The nearest value a non-ETC format can hold, as it reads back from the texture unit (alphaFrom not applied)
Rgba picaQuantize(PicaFormat f, Rgba c);

// One level. `img` has the level's exact size, both sides multiples of 8. Writes picaLevelBytes().
void picaEncodeLevel(const Bitmap& img, PicaFormat f, EtcEffort effort, bool skipTransparent, u8* out);
// Back to RGBA the way the texture unit reads it, for tests and the tool's preview; alphaFrom applied.
void picaDecodeLevel(const u8* data, PicaFormat f, u32 w, u32 h, AlphaFrom alphaFrom, Bitmap& out);

}  // namespace xd::tex
