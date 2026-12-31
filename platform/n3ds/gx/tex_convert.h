// GameCube texture + sampler to PICA200 texture + sampler.
//
// Two ways in:
//   convertDirect  no search, no error measurement: re-tiles, and expands palettes and CMPR. For textures met while the
//                  game runs. The format follows from the source format alone (and, for RGB5A3, a scan of its texels).
//   convertBest    decodes, tries every PICA format the policy allows, measures the error against the decoded texels
//                  and takes the smallest that is good enough. For the offline tool.
#pragma once

#include "tex_gx_decode.h"
#include "tex_pica.h"
#include "tex_types.h"

namespace xd::tex {

struct Policy {
    enum class Goal : u8 {
        Exact,     // no difference from what the GameCube's texture unit returns
        Balanced,  // the smallest within minPsnr / maxBlockRmse / maxAlphaError
    };
    Goal goal = Goal::Balanced;

    // The combiner code takes alpha from red where a texture asks for it (AlphaFrom::Red). Off: I4 needs LA4, I8 LA8.
    bool alphaFromRed = false;
    // False when the material is known never to read this texture's alpha.
    bool alphaUsed = true;

    bool etc1 = true;        // ETC1 and ETC1A4 allowed
    bool plainEtc1 = true;   // off: ETC1A4 for opaque textures too, at twice the size (see docs/texture-path.md)
    EtcEffort effort = EtcEffort::Best;
    bool skipTransparent = false;  // colors under alpha 0 do not count; only safe if the draw blends by this alpha

    double minPsnr = 34.0;       // dB over R, G, B
    double maxBlockRmse = 20.0;  // the worst 4x4 block, in 0..255 steps
    u32 maxAlphaError = 9;       // in 0..255 steps; A3 to A4 needs 8

    u16 maxDim = kPicaMaxDim;  // larger ones lose their top level, or are halved
    bool buildMips = false;    // make a chain for a texture that has none
};

// What one axis needs to reach a power of two from 8 to 1024 while the GX wrap mode still gives the same texels.
enum class AxisFit : u8 {
    Same,
    Pad,         // clamp: the last texel repeated to the end
    Tile,        // repeat, side below 8: whole copies
    MirrorTile,  // mirror, side below 8: copies turned over in turn, then plain repeat
    Resample,    // repeat or mirror of a side that is no power of two: stretched, so approximate
};
struct AxisPlan {
    AxisFit fit = AxisFit::Same;
    u16 size = 8;
    PicaWrap wrap = PicaWrap::ClampEdge;
    float scale = 1.0f;
};
AxisPlan planAxis(u32 dim, GxWrap wrap);

struct ErrorStats {
    double psnr = 99.0;         // R, G, B
    double worstBlockRmse = 0;  // R, G, B
    u32 maxAlpha = 0;
    bool exact = true;          // all four channels
};
// Both the same size. alphaUsed false leaves alpha out.
ErrorStats compareBitmaps(const Bitmap& want, const Bitmap& got, bool alphaUsed);

struct ConvertReport {
    ErrorStats error;            // over all levels kept, against the decoded texels after fitting to size
    std::size_t gxBytes = 0;     // image and palette
    std::size_t picaBytes = 0;
    u32 badPaletteIndices = 0;
    u8 levelsDropped = 0;        // GX levels below 8 texels a side, which the PICA cannot hold
    bool approximateSize = false;  // Resample, or halved for maxDim
};

// Whether everything the image claims to have can be read. Every function here checks this first.
DecodeResult checkImage(const GxImage& img);

DecodeResult convertBest(const GxImage& img, const GxSampler& s, const Policy& p, PicaTexture& out,
                         ConvertReport* report = nullptr);

// ---- the quick way ----

struct DirectPlan {
    PicaFormat format = PicaFormat::RGBA8;
    AlphaFrom alphaFrom = AlphaFrom::Texture;
    AxisPlan s, t;
    u8 levels = 1;
    bool stripwise = false;     // sides kept or padded: rows of 8 texels can be made anew one by one
    std::vector<u16> palette;   // texel values in `format`, for the paletted formats
};
// Chooses format and size. contentFree: the choice must not depend on the texels (they may still change after it).
DecodeResult planDirect(const GxImage& img, const GxSampler& s, const Policy& p, bool contentFree, DirectPlan& plan);
std::size_t directBytes(const DirectPlan& plan);
// Everything: directBytes() at out.
DecodeResult runDirect(const GxImage& img, const DirectPlan& plan, EtcEffort effort, u8* out);
// Level 0 of a stripwise plan in strips of 8 texel rows, counted from the top of the picture: how many there are, the
// GX bytes strip k is made from (and only from), and the making of strips [from, to). The last one also fills the
// padding below it.
u32 gxStrips(const GxImage& img);
void gxStripRange(const GxImage& img, u32 strip, std::size_t& offset, std::size_t& bytes);
void runDirectStrips(const GxImage& img, const DirectPlan& plan, EtcEffort effort, u32 from, u32 to, u8* out);

DecodeResult convertDirect(const GxImage& img, const GxSampler& s, const Policy& p, PicaTexture& out);

PicaSampler convertSampler(const GxSampler& s, const AxisPlan& planS, const AxisPlan& planT, u32 picaLevels,
                           u32 topLevelsDropped = 0);

}  // namespace xd::tex
