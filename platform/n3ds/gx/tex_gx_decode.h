// GameCube texture formats to plain RGBA. Reads big-endian data byte by byte, so it does not care about the host's
// byte order or about alignment.
#pragma once

#include "tex_types.h"

namespace xd::tex {

enum class DecodeResult : u8 { Ok, BadSize, BadFormat, ShortData, NoPalette };
const char* decodeResultName(DecodeResult r);

// One palette entry, or one RGB565 / RGB5A3 / IA8 texel.
Rgba gxTexel16(GxTlutFormat f, u16 v);

// One 8-byte CMPR sub-block as 16 texels, row by row.
void gxCmprBlock(const u8* src, Rgba out[16]);

// Level `level` of `img`, its channels in img.order. A palette index beyond tlutEntries decodes to transparent black and is counted in
// *badIndices: on the console it reads whatever the palette memory last held.
DecodeResult gxDecode(const GxImage& img, u32 level, Bitmap& out, u32* badIndices = nullptr);

}  // namespace xd::tex
