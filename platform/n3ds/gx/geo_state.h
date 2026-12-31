// The register state behind a draw, as the command stream has left it.
#pragma once
#include <cstdint>
#include <cstring>

#include "geo_hw.h"

namespace xdgeo {

struct ArrayRef {
  const uint8_t* data = nullptr;  // where the elements are, once known
  uint8_t stride = 0;
  bool native = false;            // elements hold host-order numbers (the game's own code wrote them)
};

struct CpState {
  uint32_t vcdLo = 0, vcdHi = 0;
  uint32_t vatA[8] = {}, vatB[8] = {}, vatC[8] = {};
  ArrayRef arrays[kArraySlots];
};

struct XfState {
  float pos[64][4] = {};
  float nrm[32][3] = {};
  float post[64][4] = {};
  uint32_t light[0x80] = {};
  uint32_t reg[kXfRegCount] = {};

  float regF(uint32_t r) const { float f; std::memcpy(&f, &reg[r], 4); return f; }

  // Matrix rows named by the default index registers.
  uint32_t posRow() const { return reg[kXfMatIdxA] & 0x3F; }
  uint32_t texRow(int coord) const {
    return coord < 4 ? (reg[kXfMatIdxA] >> (6 + 6 * coord)) & 0x3F : (reg[kXfMatIdxB] >> (6 * (coord - 4))) & 0x3F;
  }
};

struct BpState {
  uint32_t reg[256] = {};  // 24-bit values, write mask already applied
};

struct GpuState {
  CpState cp;
  XfState xf;
  BpState bp;
  GpuState() {
    // GXInit leaves the second texture matrix stage on and nothing in the game
    // turns it off, so a stream recorded after GXInit reads right as well.
    xf.reg[kXfDualTex] = 1;
    bp.reg[kBpScissorOffset] = (171u << 10) | 171u;
  }
};

}  // namespace xdgeo
