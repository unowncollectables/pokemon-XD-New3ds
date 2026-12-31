// The per-pixel state behind a draw: blending, alpha test, depth, write masks.
//
// Input is what the game sets on the GameCube's pixel engine, output is what to
// set on the PICA200 for each pass of a material plan.
#pragma once
#include "mat_plan.h"

namespace xdgx {

// GameCube numbers, as they stand in the game's data.
enum GxCompare : uint8_t { GC_NEVER, GC_LESS, GC_EQUAL, GC_LEQUAL, GC_GREATER, GC_NEQUAL, GC_GEQUAL, GC_ALWAYS };
enum GxAlphaOp : uint8_t { GAO_AND, GAO_OR, GAO_XOR, GAO_XNOR };
enum GxBlendType : uint8_t { GBT_NONE, GBT_BLEND, GBT_LOGIC, GBT_SUBTRACT };
// Factor 2 and 3 mean "the other side's colour": destination colour in the
// source slot, source colour in the destination slot.
enum GxBlendFactor : uint8_t { GBF_ZERO, GBF_ONE, GBF_OTHER_COLOR, GBF_INV_OTHER_COLOR, GBF_SRC_ALPHA, GBF_INV_SRC_ALPHA, GBF_DST_ALPHA, GBF_INV_DST_ALPHA };

struct GxPixelState {
  uint8_t blend_type, src, dst, logic_op;
  bool color_update, alpha_update;
  bool dst_alpha_on; uint8_t dst_alpha;   // write this alpha instead of the pixel's
  bool z_test, z_write; uint8_t z_func;
  bool z_before_tex;                      // depth is tested and written before the alpha test
  uint8_t ac0, ref0, ac_op, ac1, ref1;
  bool target_has_alpha;                  // the game's battle and field target has none
};

// The game's 12-byte per-material description of the above ("PE desc").
struct GxPeDesc { uint8_t flags, ref0, ref1, dst_alpha, type, src, dst, logic_op, z_comp, ac0, ac_op, ac1; };
GxPixelState mat_state_from_pedesc(const GxPeDesc& d, bool target_has_alpha);
// What the game uses for a material without one, from its render mode flags.
GxPixelState mat_state_default(uint32_t rendermode, bool target_has_alpha);

struct PicaPixelState {
  bool logic;                             // logic op instead of blending: never both on the PICA
  uint8_t logic_op;
  uint8_t eq, src_rgb, dst_rgb, src_a, dst_a;   // PicaBlendEq / PicaBlend
  bool alpha_test; uint8_t alpha_func, alpha_ref;
  bool depth_test, depth_write; uint8_t depth_func;  // PicaTest; near is 0, see depth_map.h
  uint8_t write_mask;                     // 1 r, 2 g, 4 b, 8 a
  uint8_t stencil;                        // MatStencil
};
// Keeps later passes on the first one's pixels where depth can't do it alone. The
// caller picks a reference number that this frame has not used on the target.
enum MatStencil : uint8_t { MST_OFF, MST_WRITE_REF, MST_EQUAL_REF };

enum MatStateFlag : uint32_t {
  MSF_SPLIT_ALPHA = 1,       // the alpha test needed two draws, each with half of the values
  MSF_DEPTH_AFTER_TEST = 2,  // GX would write depth for pixels its alpha test drops; here they write none
  MSF_LATER_PASS_LOOSE = 4,  // no depth written: where the mesh covers itself, later passes hit both layers
  MSF_OFFSCREEN = 8,         // some draws go to a second colour target (same depth buffer), then a composite
};
enum MatStateFail : uint8_t { MSX_NONE, MSX_ALPHA_TEST, MSX_LOGIC_PASSES, MSX_DST_ALPHA, MSX_NOTHING_DRAWN };

// Pass number of the composite: the same mesh once more, one stage that shows
// the second target through screen-position texture coordinates.
enum { MAT_PASS_COMPOSITE = 0xFE };
struct MatDraw { uint8_t pass; bool offscreen; PicaPixelState px; };
struct MatDrawList {
  MatDraw draw[MAT_MAX_PASSES * 2 + 2];
  uint8_t num;
  uint32_t flags;
  MatStateFail fail;
};

// The draws for one material, in order. False (with `fail`) when there is no
// exact way; MSX_NOTHING_DRAWN when the state can't put anything on screen.
bool mat_state_plan(const GxPixelState& gx, const MatPlan& plan, MatDrawList* out);

// For MatHints::alpha_unused.
bool mat_alpha_unused(const GxPixelState& gx);

// Two GX alpha compares as one or two PICA tests that never pass the same value.
// Returns how many (0: nothing passes), or -1 when two are not enough.
struct PicaAlphaTest { uint8_t func, ref; };
int mat_alpha_tests(const GxPixelState& gx, PicaAlphaTest out[2]);

}  // namespace xdgx
