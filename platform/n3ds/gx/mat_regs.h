// Collects the GameCube's pixel-side register writes and hands them on as the
// plain states the other mat_ files take.
//
// The game's layer code writes these registers straight into its command
// buffers, so catching GX function calls alone would miss them. Feed every
// 0x61 command's 32-bit word to write(), then ask before a draw.
#pragma once
#include "mat_fog.h"
#include "mat_state.h"
#include "mat_warp.h"

namespace xdgx {

class MatRegs {
 public:
  MatRegs();
  // Top byte: register number, low 24 bits: value. Register 0xFE masks the next write.
  void write(uint32_t word);

  // True when TEV, fog, blend, depth or warp registers changed since the last clear().
  enum Dirty : uint8_t { D_TEV = 1, D_PIXEL = 2, D_FOG = 4, D_WARP = 8 };
  uint8_t dirty() const { return dirty_; }
  void clear() { dirty_ = 0; }

  void tev(MatGxState* out) const;
  // `num_ind` stages are warps: a stage with one must not go through mat_plan as it is.
  int indirect_stages() const { return int(reg_[0x00] >> 16 & 7); }
  // The warp of one TEV stage: false if it has none, or one of a kind XD's own code does not use.
  bool warp(int stage, GxIndirect* out, uint8_t* map, uint8_t* coord) const;
  GxPixelState pixel() const;
  // Start and end come back as distances with the help of the projection (p4, p5
  // as in DepthMap); the registers alone only hold them mixed with near and far. The projection has to
  // be of the kind the fog was set for, perspective or orthographic.
  GxFog fog(float p4, float p5) const;
  bool fog_range_adjust() const { return reg_[0xE8] >> 10 & 1; }

 private:
  uint32_t reg_[256];
  uint32_t konst_[8];      // the constants share register numbers with the TEV registers
  uint32_t mask_;
  uint8_t dirty_;
};

}  // namespace xdgx
