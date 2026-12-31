// Turns a whole GameCube material (all its TEV stages at once) into one or more
// PICA200 passes.
//
// The stage-by-stage lowering keeps every GX stage and so needs a second vertex
// colour, extra colour registers and more texture units than the PICA has. This
// one reads the stages as a formula, moves everything that only depends on
// constants and lit vertex colours into the vertex colour, and schedules what is
// left on six stages. What still does not fit is split into extra blend passes.
#pragma once
#include "mat_gx.h"
#include "mat_pica.h"

namespace xdgx {

// What the caller knows about the draw that the TEV state does not say.
struct MatHints {
  // Texture maps (by GX map number) whose coordinates need a per-pixel divide.
  // Only PICA texture unit 0 can do that.
  uint8_t projective_maps = 0;
  // Channel 1 (specular) is `spec_tint * s` with one number s per vertex: true
  // when a single specular light, or several of the same colour, are on.
  bool spec_is_scalar = false;
  float spec_tint[3] = {1, 1, 1};
  // Channel 1 is computed by the PICA's own fragment lighting instead.
  bool spec_from_fragment_light = false;
  // The draw blends with what is behind it, so passes that rescale the
  // framebuffer cannot be used on it directly.
  bool blends = false;
  // Nobody reads the alpha this draw produces: no blending with it, no alpha
  // test, and a target without alpha. Then the plan does not work it out, which
  // saves stages and textures. mat_alpha_unused() in mat_state.h tells.
  bool alpha_unused = false;
};

// The vertex shader works these out from the two lit GX channels:
//   rgb   = clamp(base + m0 * chan0.rgb[swz0] + m1 * chan1.rgb[swz1])
//   alpha = clamp((p0 + p1 * chan0.a) * (q0 + q1 * chan1.a))
// If alpha_is_spec: alpha = s, the single specular number described above.
struct MatVertex {
  float base[3], m0[3], m1[3];
  uint8_t swz0[3], swz1[3];
  float p0, p1, q0, q1;
  uint8_t a0_src, a1_src;         // which component feeds chan0.a / chan1.a
  bool alpha_is_spec;
};

struct MatTexBind {
  uint8_t map, coord;             // GX texture map and coordinate
  uint8_t swz[4];                 // channels to read: {0,1,2,3} is a plain texture
};

enum MatFog : uint8_t { FOG_NORMAL, FOG_BLACK, FOG_WHITE };

struct MatPass {
  PicaStage stage[PICA_STAGES];
  uint8_t num_stages;
  uint8_t buf_update_rgb, buf_update_a;   // bit n: stage n updates the buffer (0..3)
  uint8_t buf_init[4];
  MatTexBind tex[PICA_TEX_UNITS];
  uint8_t num_tex;
  MatVertex vtx;
  bool uses_primary;
  bool uses_frag_spec;            // needs fragment lighting's secondary colour
  float frag_spec_scale[3];       // multiply the light's specular colour by this
  // Framebuffer combine for passes after the first. Pass 0 uses the material's own.
  uint8_t eq, src_rgb, dst_rgb;
  MatFog fog;
};

enum MatFlag : uint32_t {
  MF_VERTEX_PRODUCT = 1,   // two varying vertex values multiplied per vertex, not per pixel
  MF_VERTEX_CLAMP = 2,     // a sum that may saturate is clamped per vertex, not per pixel
  MF_EARLY_CLAMP = 4,      // an unclamped GX intermediate is clamped here
  MF_FOG_MUL = 8,          // a multiply pass: exact only without fog
  MF_OFFSCREEN = 16,       // passes must be drawn into an empty target, then composited
  MF_LATE_CLAMP = 64,      // a sum is finished by blending: where it passes white it can come out brighter
  MF_TEX_SWIZZLE = 32,     // some texture has to be bound with its channels reordered
};
enum MatFail : uint8_t {
  FAIL_NONE, FAIL_COMPARE, FAIL_STAGES, FAIL_TEXTURES, FAIL_VERTEX_COLORS, FAIL_INTERNAL
};

// src_rgb of a later pass on a blending draw: reuse the material's own source factor.
enum { MAT_BLEND_SRC_OF_MATERIAL = 0xFF };
enum { MAT_MAX_PASSES = 6 };
struct MatPlan {
  MatPass pass[MAT_MAX_PASSES];
  uint8_t num_passes;
  MatFail fail;
  uint32_t flags;
};

// Returns true and fills `out` when the material can be drawn. On false,
// out->fail says why; nothing is silently dropped.
bool mat_plan(const MatGxState& gx, const MatHints& hints, MatPlan* out);

// Zeroes every constant no stage reads, so two states that draw the same compare
// equal byte for byte. Use the result as the key of a plan cache.
void mat_canonicalize(MatGxState* gx);

}  // namespace xdgx
