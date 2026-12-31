// PICA200 texture-environment state, one struct per draw pass.
//
// Enum values are the hardware register encodings, so mat_pica_pack() is a
// plain bit layout and needs no 3DS headers.
#pragma once
#include <stdint.h>

namespace xdgx {

enum PicaSrc : uint8_t {
  PS_PRIMARY = 0, PS_FRAG_PRIMARY = 1, PS_FRAG_SECONDARY = 2,
  PS_TEX0 = 3, PS_TEX1 = 4, PS_TEX2 = 5, PS_TEX3 = 6,
  PS_BUFFER = 0xD, PS_CONSTANT = 0xE, PS_PREVIOUS = 0xF
};
// Colour operand. Bit 0 = one minus.
enum PicaOpRgb : uint8_t { PO_RGB = 0, PO_A = 2, PO_R = 4, PO_G = 8, PO_B = 0xC };
// Alpha operand. Bit 0 = one minus.
enum PicaOpA : uint8_t { PA_A = 0, PA_R = 2, PA_G = 4, PA_B = 6 };
enum PicaFunc : uint8_t {
  PF_REPLACE, PF_MODULATE, PF_ADD, PF_ADD_SIGNED, PF_INTERPOLATE, PF_SUBTRACT,
  PF_DOT3_RGB, PF_DOT3_RGBA, PF_MULTIPLY_ADD, PF_ADD_MULTIPLY
};
enum PicaBlendEq : uint8_t { PE_ADD, PE_SUBTRACT, PE_REV_SUBTRACT, PE_MIN, PE_MAX };
enum PicaBlend : uint8_t {
  PB_ZERO, PB_ONE, PB_SRC_COLOR, PB_INV_SRC_COLOR, PB_DST_COLOR, PB_INV_DST_COLOR,
  PB_SRC_ALPHA, PB_INV_SRC_ALPHA, PB_DST_ALPHA, PB_INV_DST_ALPHA,
  PB_CONST_COLOR, PB_INV_CONST_COLOR, PB_CONST_ALPHA, PB_INV_CONST_ALPHA,
  PB_SRC_ALPHA_SATURATE
};
enum PicaTest : uint8_t { PT_NEVER, PT_ALWAYS, PT_EQUAL, PT_NOTEQUAL, PT_LESS, PT_LEQUAL, PT_GREATER, PT_GEQUAL };

struct PicaStage {
  uint8_t src_rgb[3], op_rgb[3], func_rgb, scale_rgb;
  uint8_t src_a[3], op_a[3], func_a, scale_a;
  uint8_t konst[4];               // rgba
};

enum { PICA_STAGES = 6, PICA_TEX_UNITS = 3 };

// The five register words of one stage: source, operand, combiner, colour, scale.
inline void mat_pica_pack(const PicaStage& s, uint32_t w[5]) {
  w[0] = s.src_rgb[0] | s.src_rgb[1] << 4 | s.src_rgb[2] << 8 |
         s.src_a[0] << 16 | s.src_a[1] << 20 | s.src_a[2] << 24;
  w[1] = s.op_rgb[0] | s.op_rgb[1] << 4 | s.op_rgb[2] << 8 |
         s.op_a[0] << 12 | s.op_a[1] << 16 | s.op_a[2] << 20;
  w[2] = s.func_rgb | s.func_a << 16;
  w[3] = s.konst[0] | s.konst[1] << 8 | s.konst[2] << 16 | uint32_t(s.konst[3]) << 24;
  w[4] = s.scale_rgb | s.scale_a << 16;
}

}  // namespace xdgx
