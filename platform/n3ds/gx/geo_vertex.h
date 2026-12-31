// How one vertex lies in the command stream, and how to read it.
#pragma once
#include <cstdint>

#include "geo_state.h"
#include "xd_bytes.h"

namespace xdgeo {

struct AttrFormat {
  Fetch fetch = Fetch::None;
  Num num = Num::F32;
  Clr clr = Clr::RGBA8;
  uint8_t comps = 0;       // numbers per element that we use
  uint8_t frac = 0;        // fixed-point bits (0 for floats)
  uint8_t offset = 0;      // of this attribute inside the vertex
  bool present() const { return fetch != Fetch::None; }
};

struct VertexFormat {
  bool hasPosMtxIdx = false;
  uint8_t texMtxIdxMask = 0;       // bit n: the vertex names its own matrix for coordinate n
  uint8_t texMtxIdxOffset[8] = {};
  AttrFormat pos, nrm, clr[2], tex[8];
  bool nrmIsNbt = false;           // the element holds normal, binormal and tangent; we use the normal
  uint16_t size = 0;               // bytes per vertex in the stream

  static VertexFormat from(const CpState& cp, int vat);
};

// Scale that turns the stored number into its value.
float fixedScale(Num n, uint8_t frac);
int numBytes(Num n);
int clrBytes(Clr c);

// Finds an attribute's element: inside the vertex, or in the array it indexes.
// `native` comes back true when the element's numbers are in host order.
// Returns null when an indexed attribute has no array behind it.
const uint8_t* locate(const AttrFormat& f, const uint8_t* vertex, const ArrayRef& array, bool& native, uint32_t* index = nullptr);

// Reads up to 3 numbers as floats, fixed point applied. Missing ones are 0.
void readNumbers(const AttrFormat& f, const uint8_t* elem, bool native, float out[3]);
// Reads a colour as r, g, b, a bytes.
void readColor(Clr c, const uint8_t* elem, bool native, uint8_t out[4]);

using xd::be16;
using xd::be32;
inline uint16_t rd16(const uint8_t* p, bool native) { if (!native) return be16(p); uint16_t v; std::memcpy(&v, p, 2); return v; }
inline uint32_t rd32(const uint8_t* p, bool native) { if (!native) return be32(p); uint32_t v; std::memcpy(&v, p, 4); return v; }

}  // namespace xdgeo
