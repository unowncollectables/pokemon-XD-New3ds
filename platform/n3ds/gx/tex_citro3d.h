// The thin 3DS end of the texture path: linear memory for the cache, and C3D_Tex objects from what it returns.
// Everything else in the texture path is free of 3DS headers.
//
// STATUS: only type-checked on a PC against libctru's and citro3d's headers. Not yet built with devkitARM, not yet run.
#pragma once

#include "tex_cache.h"

#include <citro3d.h>

namespace xd::tex {

class LinearTextureMemory final : public GpuMemory {
public:
    void* allocate(std::size_t bytes) override;
    void release(void* p) override;
    void written(void* p, std::size_t bytes) override;
};

// Fills `out` so that C3D_TexBind(unit, &out) draws with it. No memory changes hands: never C3D_TexDelete() it, and
// keep it as long as the command list that uses it (C3D_TexBind keeps the pointer until the draw is written).
void toC3DTex(const GpuTexture& t, const PicaSampler& s, C3D_Tex& out);

// Combiner operands for a texture with AlphaFrom::Red: where a stage wants this texture's alpha, it must take red.
GPU_TEVOP_A alphaOperand(AlphaFrom from, GPU_TEVOP_A wanted);
GPU_TEVOP_RGB colorOperand(AlphaFrom from, GPU_TEVOP_RGB wanted);

}  // namespace xd::tex
