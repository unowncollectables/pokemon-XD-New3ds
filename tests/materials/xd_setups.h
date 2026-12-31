// The colour set-ups that XD's code spells out itself, as opposed to those it
// builds from model files (texp_census does those). Shared by the PC test and
// the 3DS test. Values are filled in by the tests: nothing here is from a disc.
//
// Read for which inputs each stage takes: particle/psdisptev.cpp (HSD particles),
// dolphin/gx/GXTev.c (presets), GSgfxM/layerFunc.cpp (layers), baselib/tobj.cpp
// (shadow and emboss).
#pragma once
#include "mat_gx.h"
#include <string.h>

namespace setups {

// One letter per input, in the order a, b, c, d of `d + a (1 - c) + b c`.
//   colour: 0 zero, 1 one, p previous, x y z registers 0 1 2, t texture, T its alpha, r lit colour
//   alpha:  the same letters, all meaning the alpha of it (no '1')
inline uint8_t color_in(char k) {
  switch (k) {
    case 'p': return MGX_CC_CPREV;
    case 'x': return MGX_CC_C0;
    case 'y': return MGX_CC_C1;
    case 'z': return MGX_CC_C2;
    case 't': return MGX_CC_TEXC;
    case 'T': return MGX_CC_TEXA;
    case 'r': return MGX_CC_RASC;
    case '1': return MGX_CC_ONE;
    default: return MGX_CC_ZERO;
  }
}
inline uint8_t alpha_in(char k) {
  switch (k) {
    case 'p': return MGX_CA_APREV;
    case 'x': return MGX_CA_A0;
    case 'y': return MGX_CA_A1;
    case 'z': return MGX_CA_A2;
    case 't': return MGX_CA_TEXA;
    case 'r': return MGX_CA_RASA;
    default: return MGX_CA_ZERO;
  }
}

// `text`: a stage is "abcd/abcd", then an optional digit for its texture, '-' to
// subtract and '~' to leave the colour unclamped; stages are parted by spaces.
struct Setup { const char* name; const char* text; bool two_heights; };

inline const Setup* all(int* count) {
  static const Setup k[] = {
    // Particles, by the kind bits that pick the set-up.
    {"ps 80000000", "0zr0/z000 0xp0/0xp0", false},
    {"ps 00000000", "x000/x000", false},
    {"ps 80000480", "yxt0/yxt0 0zp0/0zp0 0rp0/p000", false},
    {"ps 80000400", "0zr0/z000 0tp0/0tp0", false},
    {"ps 00000400", "yxt0/yxt0", false},
    {"ps 00100480", "yxt0/yxt0 p000/0rp0", false},
    {"ps 80100400", "0zr0/0zr0 0tp0/0tp0", false},
    {"ps 80100480", "yxt0/yxt0 0zp0/0zp0 0rp0/0rp0", false},
    {"ps 00100000", "r000/r000", false},
    {"ps 80100000", "0zr0/0zr0 0xp0/0xp0", false},
    // The library's presets, each in the first and the second stage.
    {"modulate", "0tr0/0tr0 0tp0/0tp0 1", false},
    {"decal", "rtT0/000r ptT0/000p 1", false},
    {"blend", "r1t0/0tr0 p1t0/0tp0 1", false},
    {"replace", "000t/000t 000t/000t 1", false},
    {"pass colour", "000r/000r 000p/000p 1", false},
    // Layers: modes 0 to 4 alone, 5 to 7 on top of 0.
    {"layer 0", "0rt0/0rt0", false},
    {"layer 1", "rtT0/000r", false},
    {"layer 2", "r1t0/0rt0", false},
    {"layer 3", "t000/t000", false},
    {"layer 4", "r000/r000", false},
    {"layer 5", "0rt0/0rt0 t00p/t00p 1", false},
    {"layer 6", "0rt0/0rt0 r00p/r00p 1", false},
    {"layer 7", "0rt0/0rt0 0rtp/0rtp 1", false},
    // What the model code adds: a shadow, and emboss (one height added without a
    // clamp, the other taken off).
    {"shadow", "r000/r000 0pt0/000p", false},
    {"emboss clamped", "r000/r000 0trp/000p 0trp/000p 1 -", true},
    {"emboss", "r000/r000 0trp/000p ~ 0trp/000p 1 -", true},
  };
  *count = int(sizeof k / sizeof *k);
  return k;
}

inline MatGxState make(const Setup& u) {
  MatGxState s;
  memset(&s, 0, sizeof s);
  for (auto& table : s.swap) for (int i = 0; i < 4; i++) table[i] = uint8_t(i);
  for (const char* p = u.text; *p;) {
    if (*p == ' ') { p++; continue; }
    if (p[1] && p[1] != ' ') {
      MatGxStage& g = s.stage[s.num_stages++];
      g.map = g.coord = 0;
      g.chan = MGX_CHAN_COLOR0A0;
      g.c.clamp = g.a.clamp = 1;
      for (int i = 0; i < 4; i++) { g.c.in[i] = color_in(p[i]); g.a.in[i] = alpha_in(p[5 + i]); }
      p += 9;
      continue;
    }
    MatGxStage& g = s.stage[s.num_stages - 1];
    if (*p == '-') g.c.op = g.a.op = MGX_OP_SUB;
    else if (*p == '~') g.c.clamp = 0;
    else g.map = g.coord = uint8_t(*p - '0');
    p++;
  }
  return s;
}

}  // namespace setups
