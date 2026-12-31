// GameCube lighting channels: the exact result in software, and the same thing
// packed for the lighting block of the vertex shader (mat_light.pica).
#pragma once
#include <stdint.h>

#include "mat_plan.h"

namespace xdgx {

struct GxLight {
  float color[4];                // 0..1
  float cosatt[3], distatt[3];   // angle and distance polynomials
  float pos[3];                  // view space; "infinite" lights sit a million units out
  float dir[3];                  // spot axis, or the half vector of a specular light
};
enum GxDiffuse : uint8_t { GD_NONE, GD_SIGNED, GD_CLAMP };
enum GxAttn : uint8_t { GA_SPEC, GA_SPOT, GA_NONE };
struct GxChanCtrl {
  bool lit, mat_vertex, amb_vertex;
  uint8_t lights;                // bit n: light n
  uint8_t diffuse, attn;
};
// The four channel controls and registers. Index 0 and 1 are the two colour channels.
struct GxLighting {
  GxLight light[8];
  GxChanCtrl color[2], alpha[2];
  float amb[2][4], mat[2][4];
};

// From the transform unit's memory: 8 lights of 16 words, and registers 0x100A..0x1011
// (ambient 0-1, material 0-1, colour control 0-1, alpha control 0-1).
void mat_lighting_from_xf(const uint32_t light_mem[128], const uint32_t reg[8], GxLighting* out);

// One vertex, as the GameCube works it out, rounding included. `normal` is unit
// length. Vertex colours are 0..255.
void mat_light_eval(const GxLighting& l, const float pos[3], const float normal[3], const uint8_t vtx[2][4], uint8_t out[2][4]);
// The colour a plan's pass wants per vertex, from the two lit channels. This is
// the way for anything the shader block below can't take.
void mat_vertex_color(const MatVertex& v, const uint8_t chan[2][4], const float spec_tint[3], float out[4]);

// Uniforms for mat_light.pica.
enum { MAT_LIGHT_VECS = 15 };
struct MatLightUniforms {
  float acc0[4];                 // ambient, or 1 for an unlit channel
  float mat0[4];                 // colour material (vertex colour instead if mat_vertex)
  float base[4], m0[4], m1[4];
  float selp[4], selq[4];        // alpha = (selp . s)(selq . s), s = (vertex a, lit a, both multiplied, 1)
  float light[MAT_LIGHT_VECS][4];
  uint8_t num_dir, num_spec, num_full;   // light entries of 2, 3 and 4 vectors, in this order
  bool mat_vertex, alpha_is_spec;
};
enum MatLightFail : uint8_t {
  LF_NONE,
  LF_TOO_MANY,       // more lights than fit
  LF_KIND,           // a light function the block does not do
  LF_SECOND_CHANNEL, // channel 1 is not the usual specular sum
  LF_SWIZZLE         // the material reads the channels in another order
};
// False: use mat_light_eval on the CPU for this draw.
bool mat_light_pack(const GxLighting& l, const MatVertex& v, const float spec_tint[3], MatLightUniforms* out, MatLightFail* why);

// True when every specular light has the same colour up to brightness: then
// MatHints::spec_is_scalar holds and `tint` is that colour (largest part 1).
bool mat_spec_tint(const GxLighting& l, float tint[3]);

// ---- Specular through the PICA's fragment lighting (MatHints::spec_from_fragment_light)
//
// The GameCube's specular light has one half vector for the whole object, which
// is what the PICA computes when it is given a directional light and a constant
// view vector (0, 0, 1). The curve x^2 / (k0 + k2 x^2) goes into its N.H table.
struct MatFragSpec {
  uint8_t num;                   // lights
  float dir[8][3];               // towards the light
  float color[8][3];
  float k0, k2;                  // one curve for all: false below if the lights differ
};
bool mat_frag_spec(const GxLighting& l, MatFragSpec* out);
// 256 entries over 0..1, for a table whose input is made positive first: twice as
// fine as the signed kind. Bits 0-11 value, bits 12-23 step to the next one. Turn
// on the PICA's highlight clamp: it is the GameCube's "only if N.L >= 0".
void mat_frag_spec_table(float k0, float k2, uint32_t out[256]);
float mat_frag_spec_lookup(const uint32_t table[256], float nh);

}  // namespace xdgx
