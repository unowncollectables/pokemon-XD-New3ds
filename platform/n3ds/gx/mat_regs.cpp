#include "mat_regs.h"

#include <math.h>
#include <string.h>

namespace xdgx {
namespace {

uint32_t field(uint32_t w, int at, int bits) { return w >> at & ((1u << bits) - 1); }
int16_t s11(uint32_t v) { return int16_t((v & 0x7FF) << 5) >> 5; }
// 11 mantissa bits, 8 exponent bits, sign: a float with the low mantissa cut off.
float cut_float(uint32_t w) {
  const uint32_t b = field(w, 0, 11) << 12 | field(w, 11, 8) << 23 | field(w, 19, 1) << 31;
  float f;
  memcpy(&f, &b, 4);
  return f;
}

void half(uint32_t w, bool color, MatGxHalf* h) {
  const uint32_t bias = field(w, 16, 2), shift = field(w, 20, 2);
  if (bias == 3) {                   // a comparison: its kind sits where the scale was
    h->op = uint8_t(8 + shift * 2 + field(w, 18, 1));
    h->bias = h->scale = 0;
  } else {
    h->op = uint8_t(field(w, 18, 1));
    h->bias = uint8_t(bias);
    h->scale = uint8_t(shift);
  }
  h->clamp = uint8_t(field(w, 19, 1));
  h->out = uint8_t(field(w, 22, 2));
  for (int i = 0; i < 4; i++) h->in[i] = uint8_t(color ? field(w, 12 - 4 * i, 4) : field(w, 13 - 3 * i, 3));
}

}  // namespace

MatRegs::MatRegs() : mask_(0xFFFFFF), dirty_(0xFF) {
  memset(reg_, 0, sizeof reg_);
  memset(konst_, 0, sizeof konst_);
  // Swap tables as the graphics library leaves them: all four in plain order.
  for (int t = 0; t < 4; t++) { reg_[0xF6 + 2 * t] = 0 | 1 << 2; reg_[0xF7 + 2 * t] = 2 | 3 << 2; }
}

void MatRegs::write(uint32_t word) {
  const uint32_t r = word >> 24, v = word & 0xFFFFFF;
  if (r == 0xFE) { mask_ = v; return; }
  uint32_t* to = &reg_[r];
  if (r >= 0xE0 && r <= 0xE7 && (v & 0x800000)) to = &konst_[r - 0xE0];
  const uint32_t now = (*to & ~mask_) | (v & mask_);
  mask_ = 0xFFFFFF;
  if (now == *to) return;
  *to = now;
  if (r == 0x00) dirty_ |= D_TEV | D_WARP;
  else if (r <= 0x27 && r >= 0x06 && (r < 0x20 || r >= 0x25)) dirty_ |= D_WARP;
  else if ((r >= 0x28 && r <= 0x2F) || (r >= 0xC0 && r <= 0xE7) || (r >= 0xF6 && r <= 0xFD)) dirty_ |= D_TEV;
  else if ((r >= 0x40 && r <= 0x43) || r == 0xF3) dirty_ |= D_PIXEL;
  else if (r >= 0xE8 && r <= 0xF2) dirty_ |= D_FOG;
}

void MatRegs::tev(MatGxState* o) const {
  memset(o, 0, sizeof *o);
  o->num_stages = uint8_t(field(reg_[0x00], 10, 4) + 1);
  for (int i = 0; i < o->num_stages; i++) {
    MatGxStage& s = o->stage[i];
    const uint32_t order = reg_[0x28 + i / 2] >> (i & 1 ? 12 : 0), sel = reg_[0xF6 + i / 2] >> (i & 1 ? 10 : 0), a = reg_[0xC1 + 2 * i];
    const bool tex = field(order, 6, 1);
    s.map = tex ? uint8_t(field(order, 0, 3)) : 0xFF;
    s.coord = tex ? uint8_t(field(order, 3, 3)) : 0xFF;
    const uint32_t ch = field(order, 7, 3);
    s.chan = ch == 0 ? uint8_t(MGX_CHAN_COLOR0A0) : ch == 1 ? uint8_t(MGX_CHAN_COLOR1A1) : uint8_t(MGX_CHAN_NONE);
    s.kcsel = uint8_t(field(sel, 4, 5));
    s.kasel = uint8_t(field(sel, 9, 5));
    s.ras_swap = uint8_t(field(a, 0, 2));
    s.tex_swap = uint8_t(field(a, 2, 2));
    half(reg_[0xC0 + 2 * i], true, &s.c);
    half(a, false, &s.a);
  }
  for (int t = 0; t < 4; t++) for (int k = 0; k < 4; k++) o->swap[t][k] = uint8_t(field(reg_[0xF6 + 2 * t + k / 2], k & 1 ? 2 : 0, 2));
  for (int t = 0; t < 4; t++) {
    const uint32_t ra = reg_[0xE0 + 2 * t], bg = reg_[0xE1 + 2 * t], kra = konst_[2 * t], kbg = konst_[2 * t + 1];
    o->reg[t][0] = s11(ra); o->reg[t][1] = s11(bg >> 12); o->reg[t][2] = s11(bg); o->reg[t][3] = s11(ra >> 12);
    o->kcolor[t][0] = uint8_t(kra); o->kcolor[t][1] = uint8_t(kbg >> 12); o->kcolor[t][2] = uint8_t(kbg); o->kcolor[t][3] = uint8_t(kra >> 12);
  }
}

bool MatRegs::warp(int stage, GxIndirect* o, uint8_t* map, uint8_t* coord) const {
  memset(o, 0, sizeof *o);
  if (indirect_stages() == 0) return false;
  const uint32_t c = reg_[0x10 + stage];
  const uint32_t ind = field(c, 0, 2), format = field(c, 2, 2), bias = field(c, 4, 3), mtx = field(c, 9, 4);
  // Matrix 1-3, 8-bit values, no wrap, not added to the stage before.
  if (mtx < 1 || mtx > 3 || format != 0 || field(c, 13, 3) || field(c, 16, 3) || field(c, 20, 1)) return false;
  int exp = 0;
  for (int k = 0; k < 3; k++) {
    const uint32_t w = reg_[0x06 + 3 * (mtx - 1) + uint32_t(k)];
    o->m[0][k] = float(s11(w)) / 1024;
    o->m[1][k] = float(s11(w >> 11)) / 1024;
    exp |= int(field(w, 22, 2)) << (2 * k);
    o->bias[k] = bias >> k & 1;
  }
  o->scale_exp = int8_t(exp - 17);
  *map = uint8_t(field(reg_[0x27], int(ind) * 6, 3));
  *coord = uint8_t(field(reg_[0x27], int(ind) * 6 + 3, 3));
  return true;
}

GxPixelState MatRegs::pixel() const {
  GxPixelState s;
  memset(&s, 0, sizeof s);
  const uint32_t z = reg_[0x40], b = reg_[0x41], d = reg_[0x42], ctl = reg_[0x43], a = reg_[0xF3];
  s.z_test = z & 1; s.z_func = uint8_t(field(z, 1, 3)); s.z_write = field(z, 4, 1);
  // The chip looks at subtract and blend first, then at the logic op.
  s.blend_type = field(b, 11, 1) ? GBT_SUBTRACT : field(b, 0, 1) ? GBT_BLEND : field(b, 1, 1) ? GBT_LOGIC : GBT_NONE;
  s.color_update = field(b, 3, 1); s.alpha_update = field(b, 4, 1);
  s.dst = uint8_t(field(b, 5, 3)); s.src = uint8_t(field(b, 8, 3)); s.logic_op = uint8_t(field(b, 12, 4));
  s.dst_alpha = uint8_t(d); s.dst_alpha_on = field(d, 8, 1);
  s.target_has_alpha = field(ctl, 0, 3) == 1;       // RGBA6 is the only colour format with alpha
  s.z_before_tex = field(ctl, 6, 1);
  s.ref0 = uint8_t(a); s.ref1 = uint8_t(a >> 8); s.ac0 = uint8_t(field(a, 16, 3)); s.ac1 = uint8_t(field(a, 19, 3)); s.ac_op = uint8_t(field(a, 22, 2));
  return s;
}

GxFog MatRegs::fog(float p4, float p5) const {
  GxFog f;
  memset(&f, 0, sizeof f);
  const uint32_t w = reg_[0xF1], c = reg_[0xF2];
  f.color[0] = uint8_t(c >> 16); f.color[1] = uint8_t(c >> 8); f.color[2] = uint8_t(c);
  const uint32_t kind = field(w, 21, 3);
  const bool ortho = field(w, 20, 1);
  if (kind == GF_NONE) return f;
  const float k = cut_float(w);
  if (ortho) {
    // a = (far - near) / (end - start), c = (start - near) / (end - start)
    const float a = cut_float(reg_[0xEE]);
    if (a == 0 || p4 == 0) return f;
    const float depth = -1 / p4, near = (p5 + 1) / p4;
    f.start = k * depth / a + near; f.end = f.start + depth / a;
  } else {
    // a = far near / ((far - near)(end - start)), c = start / (end - start)
    const float a = ldexpf(cut_float(reg_[0xEE]), int(field(reg_[0xF0], 0, 5)));
    if (a == 0) return f;
    const float length = fabsf(p5) / a;
    f.start = k * length; f.end = f.start + length;
  }
  f.type = uint8_t(kind | (ortho ? GF_ORTHO : 0));
  return f;
}

}  // namespace xdgx
