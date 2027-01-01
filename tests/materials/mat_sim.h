// Two small integer models used only by the tests: what a GameCube TEV would
// output for a state, and what a PICA200 would output for a plan. Written from
// the public descriptions of both chips; neither has been compared with real
// hardware.
#pragma once
#include "mat_plan.h"
#include <math.h>
#include <string.h>

namespace matsim {
using namespace xdgx;

struct Inputs {
  uint8_t tex[8][4];      // sampled texel per GX texture map
  uint8_t chan[2][4];     // lit channel 0 and 1
  uint8_t spec_s;         // scalar behind channel 1 when spec_is_scalar
};

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---------------------------------------------------------------- GX TEV
inline int gx_combine(const MatGxHalf& h, int a, int b, int c, int d) {
  a &= 255; b &= 255; c &= 255;
  int cc = c + (c >> 7);
  int l = a * (256 - cc) + b * cc;
  int bias = h.bias == MGX_BIAS_ADDHALF ? 128 : h.bias == MGX_BIAS_SUBHALF ? -128 : 0;
  int up = h.scale == MGX_SCALE_2 ? 1 : h.scale == MGX_SCALE_4 ? 2 : 0;
  l = l * (1 << up) + (h.scale == MGX_SCALE_HALF ? 0 : h.op == MGX_OP_SUB ? 127 : 128);
  l >>= 8;
  int v = ((d + bias) * (1 << up)) + (h.op == MGX_OP_SUB ? -l : l);
  if (h.scale == MGX_SCALE_HALF) v >>= 1;
  return h.clamp ? clampi(v, 0, 255) : clampi(v, -1024, 1023);
}
inline void gx_eval(const MatGxState& s, const Inputs& in, uint8_t out[4]) {
  int reg[4][4];
  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) reg[i][j] = s.reg[i][j];
  for (int n = 0; n < s.num_stages; n++) {
    const MatGxStage& g = s.stage[n];
    int t[4] = {0, 0, 0, 0}, r[4] = {0, 0, 0, 0};
    if (g.map < 8) for (int i = 0; i < 4; i++) t[i] = in.tex[g.map][s.swap[g.tex_swap & 3][i]];
    int ch = g.chan == MGX_CHAN_COLOR0A0 ? 0 : g.chan == MGX_CHAN_COLOR1A1 ? 1 : -1;
    if (ch >= 0) for (int i = 0; i < 4; i++) r[i] = in.chan[ch][s.swap[g.ras_swap & 3][i]];
    auto eighth = [](int k) { return k == 0 ? 255 : (8 - k) * 32 - (0); };
    auto konst = [&](int sel, int comp) -> int {
      if (sel < 8) return eighth(sel);
      if (sel < 0x10) return s.kcolor[sel & 3][comp];
      return s.kcolor[sel & 3][(sel - 0x10) >> 2 & 3];
    };
    int nc[3], na;
    for (int i = 0; i < 3; i++) {
      auto arg = [&](int a) -> int {
        if (a <= MGX_CC_A2) return reg[a >> 1][a & 1 ? 3 : i];
        switch (a) {
          case MGX_CC_TEXC: return t[i];
          case MGX_CC_TEXA: return t[3];
          case MGX_CC_RASC: return r[i];
          case MGX_CC_RASA: return r[3];
          case MGX_CC_ONE: return 255;
          case MGX_CC_HALF: return 128;
          case MGX_CC_KONST: return konst(g.kcsel, i);
          default: return 0;
        }
      };
      nc[i] = gx_combine(g.c, arg(g.c.in[0]), arg(g.c.in[1]), arg(g.c.in[2]), arg(g.c.in[3]));
    }
    auto aarg = [&](int a) -> int {
      if (a <= MGX_CA_A2) return reg[a][3];
      switch (a) {
        case MGX_CA_TEXA: return t[3];
        case MGX_CA_RASA: return r[3];
        case MGX_CA_KONST: return konst(g.kasel, 3);
        default: return 0;
      }
    };
    na = gx_combine(g.a, aarg(g.a.in[0]), aarg(g.a.in[1]), aarg(g.a.in[2]), aarg(g.a.in[3]));
    for (int i = 0; i < 3; i++) reg[g.c.out & 3][i] = nc[i];
    reg[g.a.out & 3][3] = na;
  }
  for (int i = 0; i < 4; i++) out[i] = uint8_t(reg[0][i] & 255);
}

// ------------------------------------------------------------- PICA200 TEV
inline int pica_func(uint8_t f, int a, int b, int c) {
  switch (f) {
    case PF_REPLACE: return a;
    case PF_MODULATE: return a * b / 255;
    case PF_ADD: return clampi(a + b, 0, 255);
    case PF_ADD_SIGNED: return clampi(a + b - 128, 0, 255);
    case PF_INTERPOLATE: return (a * c + b * (255 - c)) / 255;
    case PF_SUBTRACT: return clampi(a - b, 0, 255);
    case PF_MULTIPLY_ADD: return clampi((a * b + 255 * c) / 255, 0, 255);
    case PF_ADD_MULTIPLY: return clampi(a + b, 0, 255) * c / 255;
    default: return 0;
  }
}
inline uint8_t q8(float v) { return uint8_t(lroundf((v < 0 ? 0 : v > 1 ? 1 : v) * 255)); }

inline void vertex_eval(const MatVertex& v, const Inputs& in, uint8_t out[4]) {
  for (int i = 0; i < 3; i++) out[i] = q8(v.base[i] + v.m0[i] * in.chan[0][v.swz0[i]] / 255.f + v.m1[i] * in.chan[1][v.swz1[i]] / 255.f);
  out[3] = v.alpha_is_spec ? in.spec_s : q8((v.p0 + v.p1 * in.chan[0][v.a0_src] / 255.f) * (v.q0 + v.q1 * in.chan[1][v.a1_src] / 255.f));
}

inline void pica_eval(const MatPass& p, const Inputs& in, uint8_t out[4]) {
  uint8_t prim[4], src[16][4];
  memset(src, 0, sizeof src);
  vertex_eval(p.vtx, in, prim);
  memcpy(src[PS_PRIMARY], prim, 4);
  if (p.uses_frag_spec) for (int i = 0; i < 3; i++) src[PS_FRAG_SECONDARY][i] = q8(in.chan[1][i] / 255.f * p.frag_spec_scale[i]);
  for (int u = 0; u < p.num_tex; u++) for (int i = 0; i < 4; i++) src[PS_TEX0 + u][i] = in.tex[p.tex[u].map][p.tex[u].swz[i]];
  // The buffer's start colour reaches the stages from the second one on. The first
  // finds 0 there in Azahar; what a console gives it is not known.
  uint8_t buf[4] = {0, 0, 0, 0}, next[4], prev[4] = {0, 0, 0, 0};
  memcpy(next, p.buf_init, 4);
  for (int n = 0; n < p.num_stages; n++) {
    const PicaStage& s = p.stage[n];
    memcpy(src[PS_BUFFER], buf, 4); memcpy(src[PS_CONSTANT], s.konst, 4); memcpy(src[PS_PREVIOUS], prev, 4);
    uint8_t res[4];
    for (int i = 0; i < 3; i++) {
      int v[3];
      for (int j = 0; j < 3; j++) {
        const uint8_t* t = src[s.src_rgb[j]];
        int op = s.op_rgb[j] & ~1;
        v[j] = op == PO_RGB ? t[i] : op == PO_A ? t[3] : op == PO_R ? t[0] : op == PO_G ? t[1] : t[2];
        if (s.op_rgb[j] & 1) v[j] = 255 - v[j];
      }
      res[i] = uint8_t(clampi(pica_func(s.func_rgb, v[0], v[1], v[2]) << s.scale_rgb, 0, 255));
    }
    int v[3];
    for (int j = 0; j < 3; j++) {
      const uint8_t* t = src[s.src_a[j]];
      int op = s.op_a[j] & ~1;
      v[j] = op == PA_A ? t[3] : op == PA_R ? t[0] : op == PA_G ? t[1] : t[2];
      if (s.op_a[j] & 1) v[j] = 255 - v[j];
    }
    res[3] = uint8_t(clampi(pica_func(s.func_a, v[0], v[1], v[2]) << s.scale_a, 0, 255));
    memcpy(prev, res, 4);
    memcpy(buf, next, 4);                  // the buffer lags one stage behind
    if (n < 4 && (p.buf_update_rgb >> n & 1)) memcpy(next, res, 3);  // the last two can't keep anything
    if (n < 4 && (p.buf_update_a >> n & 1)) next[3] = res[3];
  }
  memcpy(out, prev, 4);
}

// Draws the whole plan over `dst`. `alpha` gets the first pass's alpha, the one
// the alpha test and the material's own blend use.
inline void plan_eval(const MatPlan& p, const Inputs& in, bool src_alpha_blend, uint8_t dst[3], uint8_t* alpha) {
  int d[3] = {dst[0], dst[1], dst[2]};
  bool blend = src_alpha_blend && !(p.flags & MF_OFFSCREEN);
  uint8_t bg[3] = {dst[0], dst[1], dst[2]};
  for (int n = 0; n < p.num_passes; n++) {
    uint8_t c[4];
    pica_eval(p.pass[n], in, c);
    int sf = p.pass[n].src_rgb, df = p.pass[n].dst_rgb;
    if (n == 0) { *alpha = c[3]; if (blend) { sf = PB_SRC_ALPHA; df = PB_INV_SRC_ALPHA; } }
    if (sf == MAT_BLEND_SRC_OF_MATERIAL) sf = PB_SRC_ALPHA;
    for (int i = 0; i < 3; i++) {
      auto fac = [&](int f) { return f == PB_ZERO ? 0 : f == PB_ONE ? 255 : f == PB_SRC_COLOR ? c[i] : f == PB_INV_SRC_COLOR ? 255 - c[i] : f == PB_DST_COLOR ? d[i] : f == PB_INV_DST_COLOR ? 255 - d[i] : f == PB_SRC_ALPHA ? c[3] : 255 - c[3]; };
      int s = c[i] * fac(sf), t = d[i] * fac(df);
      d[i] = clampi(((p.pass[n].eq == PE_REV_SUBTRACT ? t - s : s + t) + 127) / 255, 0, 255);
    }
  }
  if (src_alpha_blend && !blend) for (int i = 0; i < 3; i++) d[i] = (d[i] * *alpha + bg[i] * (255 - *alpha) + 127) / 255;
  for (int i = 0; i < 3; i++) dst[i] = uint8_t(d[i]);
}
}  // namespace matsim
