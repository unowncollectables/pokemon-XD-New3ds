// Puts a material plan on the PICA200 through citro3d.
#pragma once
#include <citro3d.h>

#include "mat_fog.h"
#include "mat_light.h"
#include "mat_state.h"

namespace xdgx {

// Colour stages, blending, tests and masks for one draw of a MatDrawList.
// Binding textures (MatPass::tex: map, coordinate and channel order, unit by
// unit) is left to the caller. `stencil_ref` must be new for each draw list that
// uses MST_WRITE_REF; 0 is what the stencil is cleared to.
void mat_c3d_draw_state(const MatPass& pass, const PicaPixelState& px, uint8_t stencil_ref);
// The one-stage pass that shows the second colour target; bound to unit 0.
void mat_c3d_composite_stages();

// Fog for one pass. `lut` must stay alive while it is bound; build it once per
// fog setting and DepthMap (DrawBatch::depth), not per draw. The depth map itself
// is set by GeoCitro3d::draw.
void mat_c3d_fog_table(C3D_FogLut* lut, const GxFog& fog, const DepthMap& map);
void mat_c3d_fog(C3D_FogLut* lut, const GxFog& fog, uint8_t pass_fog);

// Uniform places of the lighting block, looked up once after loading the shader.
struct MatLightLocs { int acc0, mat0, base, m0, m1, selp, selq, light, loops[3], has[3], matvtx, speca; };
MatLightLocs mat_c3d_light_locs(shaderInstance_s* vsh);
void mat_c3d_lighting(const MatLightLocs& at, const MatLightUniforms& u);

}  // namespace xdgx
