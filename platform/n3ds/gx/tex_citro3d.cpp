#include "tex_citro3d.h"

namespace xd::tex {

static_assert(int(PicaFormat::RGBA8) == GPU_RGBA8 && int(PicaFormat::RGB8) == GPU_RGB8 &&
              int(PicaFormat::RGBA5551) == GPU_RGBA5551 && int(PicaFormat::RGB565) == GPU_RGB565 &&
              int(PicaFormat::RGBA4) == GPU_RGBA4 && int(PicaFormat::LA8) == GPU_LA8 &&
              int(PicaFormat::HILO8) == GPU_HILO8 && int(PicaFormat::L8) == GPU_L8 && int(PicaFormat::A8) == GPU_A8 &&
              int(PicaFormat::LA4) == GPU_LA4 && int(PicaFormat::L4) == GPU_L4 && int(PicaFormat::A4) == GPU_A4 &&
              int(PicaFormat::ETC1) == GPU_ETC1 && int(PicaFormat::ETC1A4) == GPU_ETC1A4);
static_assert(int(PicaWrap::ClampEdge) == GPU_CLAMP_TO_EDGE && int(PicaWrap::ClampBorder) == GPU_CLAMP_TO_BORDER &&
              int(PicaWrap::Repeat) == GPU_REPEAT && int(PicaWrap::Mirror) == GPU_MIRRORED_REPEAT);

void* LinearTextureMemory::allocate(std::size_t bytes)
{
    return linearMemAlign(bytes, 0x80);
}

void LinearTextureMemory::release(void* p)
{
    linearFree(p);
}

void LinearTextureMemory::written(void* p, std::size_t bytes)
{
    GSPGPU_FlushDataCache(p, u32(bytes));
}

void toC3DTex(const GpuTexture& t, const PicaSampler& s, C3D_Tex& out)
{
    out = C3D_Tex{};
    out.data = const_cast<void*>(t.texels);
    out.fmt = GPU_TEXCOLOR(t.format);
    out.size = picaLevelBytes(t.format, t.width, t.height);  // of level 0
    out.width = t.width;
    out.height = t.height;
    out.param = GPU_TEXTURE_MODE(GPU_TEX_2D) | (t.format == PicaFormat::ETC1 ? GPU_TEXTURE_ETC1_PARAM : 0) |
                GPU_TEXTURE_MAG_FILTER(s.magLinear ? GPU_LINEAR : GPU_NEAREST) |
                GPU_TEXTURE_MIN_FILTER(s.minLinear ? GPU_LINEAR : GPU_NEAREST) |
                GPU_TEXTURE_MIP_FILTER(s.mipLinear ? GPU_LINEAR : GPU_NEAREST) |
                GPU_TEXTURE_WRAP_S(GPU_TEXTURE_WRAP_PARAM(s.wrapS)) | GPU_TEXTURE_WRAP_T(GPU_TEXTURE_WRAP_PARAM(s.wrapT));
    out.lodBias = u16(int(s.lodBias * 256.0f) & 0x1FFF);  // signed, 4.8
    out.maxLevel = s.maxLevel;
    out.minLevel = s.minLevel;
}

GPU_TEVOP_A alphaOperand(AlphaFrom from, GPU_TEVOP_A wanted)
{
    if (from == AlphaFrom::Red) {
        wanted = wanted == GPU_TEVOP_A_SRC_ALPHA             ? GPU_TEVOP_A_SRC_R
                 : wanted == GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA ? GPU_TEVOP_A_ONE_MINUS_SRC_R
                                                             : wanted;
    }
    return wanted;
}

GPU_TEVOP_RGB colorOperand(AlphaFrom from, GPU_TEVOP_RGB wanted)
{
    if (from == AlphaFrom::Red) {
        wanted = wanted == GPU_TEVOP_RGB_SRC_ALPHA             ? GPU_TEVOP_RGB_SRC_R
                 : wanted == GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA ? GPU_TEVOP_RGB_ONE_MINUS_SRC_R
                                                               : wanted;
    }
    return wanted;
}

}  // namespace xd::tex
