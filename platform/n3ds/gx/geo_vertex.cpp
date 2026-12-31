#include "geo_vertex.h"

namespace xdgeo {

int numBytes(Num n) {
  switch (n) {
    case Num::U8: case Num::S8: return 1;
    case Num::U16: case Num::S16: return 2;
    default: return 4;
  }
}

int clrBytes(Clr c) {
  switch (c) {
    case Clr::RGB565: case Clr::RGBA4: return 2;
    case Clr::RGB8: case Clr::RGBA6: return 3;
    default: return 4;
  }
}

float fixedScale(Num n, uint8_t frac) { return n == Num::F32 ? 1.0f : 1.0f / float(uint32_t(1) << frac); }

namespace {

Num numOf(uint32_t v) { return Num(v > 4 ? 4 : v); }  // 5..7 are not defined; the game never sets them

int directSize(const AttrFormat& f, bool isColor, int elemComps) {
  return isColor ? clrBytes(f.clr) : numBytes(f.num) * elemComps;
}

void place(VertexFormat& v, AttrFormat& f, bool isColor, int elemComps, int indexCount = 1) {
  f.offset = uint8_t(v.size);
  switch (f.fetch) {
    case Fetch::None: return;
    case Fetch::Direct: v.size = uint16_t(v.size + directSize(f, isColor, elemComps)); return;
    case Fetch::Index8: v.size = uint16_t(v.size + indexCount); return;
    case Fetch::Index16: v.size = uint16_t(v.size + 2 * indexCount); return;
  }
}

}  // namespace

VertexFormat VertexFormat::from(const CpState& cp, int vat) {
  VertexFormat v;
  const uint32_t lo = cp.vcdLo, hi = cp.vcdHi;
  const uint32_t a = cp.vatA[vat], b = cp.vatB[vat], c = cp.vatC[vat];

  if (lo & 1) { v.hasPosMtxIdx = true; v.size = 1; }
  for (int i = 0; i < 8; i++) {
    if (lo >> (1 + i) & 1) {
      v.texMtxIdxMask |= uint8_t(1 << i);
      v.texMtxIdxOffset[i] = uint8_t(v.size++);
    }
  }

  // 8-bit coordinates use their fixed-point bits only with this bit set. The
  // SDK and the game's own register writer always set it.
  const bool frac8 = a >> 30 & 1;
  auto frac = [&](Num n, uint32_t bits) -> uint8_t {
    if (n == Num::F32) return 0;
    if ((n == Num::U8 || n == Num::S8) && !frac8) return 0;
    return uint8_t(bits & 31);
  };

  v.pos.fetch = Fetch(lo >> 9 & 3);
  v.pos.num = numOf(a >> 1 & 7);
  v.pos.comps = (a & 1) ? 3 : 2;
  v.pos.frac = frac(v.pos.num, a >> 4);
  place(v, v.pos, false, v.pos.comps);

  // Normals have a fixed number of fraction bits per type.
  v.nrm.fetch = Fetch(lo >> 11 & 3);
  v.nrm.num = numOf(a >> 10 & 7);
  v.nrm.comps = 3;
  switch (v.nrm.num) {
    case Num::U8: v.nrm.frac = 7; break;
    case Num::S8: v.nrm.frac = 6; break;
    case Num::U16: v.nrm.frac = 15; break;
    case Num::S16: v.nrm.frac = 14; break;
    case Num::F32: v.nrm.frac = 0; break;
  }
  v.nrmIsNbt = a >> 9 & 1;
  const bool threeIndices = v.nrmIsNbt && (a >> 31 & 1);
  place(v, v.nrm, false, v.nrmIsNbt ? 9 : 3, threeIndices ? 3 : 1);

  const uint32_t clrBits[2] = {a >> 13, a >> 17};
  for (int i = 0; i < 2; i++) {
    AttrFormat& f = v.clr[i];
    f.fetch = Fetch(lo >> (13 + 2 * i) & 3);
    const uint32_t t = clrBits[i] >> 1 & 7;
    f.clr = Clr(t > 5 ? 5 : t);
    f.comps = 4;
    place(v, f, true, 0);
  }

  struct TexBits { uint32_t cnt, fmt, frac; };
  const TexBits tb[8] = {
      {a >> 21 & 1, a >> 22 & 7, a >> 25}, {b & 1, b >> 1 & 7, b >> 4},
      {b >> 9 & 1, b >> 10 & 7, b >> 13},  {b >> 18 & 1, b >> 19 & 7, b >> 22},
      {b >> 27 & 1, b >> 28 & 7, c},       {c >> 5 & 1, c >> 6 & 7, c >> 9},
      {c >> 14 & 1, c >> 15 & 7, c >> 18}, {c >> 23 & 1, c >> 24 & 7, c >> 27}};
  for (int i = 0; i < 8; i++) {
    AttrFormat& f = v.tex[i];
    f.fetch = Fetch(hi >> (2 * i) & 3);
    f.num = numOf(tb[i].fmt);
    f.comps = tb[i].cnt ? 2 : 1;
    f.frac = frac(f.num, tb[i].frac);
    place(v, f, false, f.comps);
  }
  return v;
}

const uint8_t* locate(const AttrFormat& f, const uint8_t* vertex, const ArrayRef& array, bool& native, uint32_t* index) {
  const uint8_t* p = vertex + f.offset;
  native = false;  // the stream itself is always big-endian
  if (f.fetch == Fetch::Direct) return p;
  const uint32_t i = f.fetch == Fetch::Index8 ? p[0] : be16(p);
  if (index) *index = i;
  if (!array.data) return nullptr;
  native = array.native;
  return array.data + size_t(i) * array.stride;
}

void readNumbers(const AttrFormat& f, const uint8_t* e, bool native, float out[3]) {
  out[0] = out[1] = out[2] = 0.0f;
  const float s = fixedScale(f.num, f.frac);
  for (int i = 0; i < f.comps; i++) {
    switch (f.num) {
      case Num::U8: out[i] = float(e[i]) * s; break;
      case Num::S8: out[i] = float(int8_t(e[i])) * s; break;
      case Num::U16: out[i] = float(rd16(e + 2 * i, native)) * s; break;
      case Num::S16: out[i] = float(int16_t(rd16(e + 2 * i, native))) * s; break;
      case Num::F32: { const uint32_t v = rd32(e + 4 * i, native); std::memcpy(&out[i], &v, 4); break; }
    }
  }
}

void readColor(Clr c, const uint8_t* e, bool native, uint8_t o[4]) {
  auto x4 = [](uint32_t v) { return uint8_t(v * 17); };
  auto x5 = [](uint32_t v) { return uint8_t(v << 3 | v >> 2); };
  auto x6 = [](uint32_t v) { return uint8_t(v << 2 | v >> 4); };
  switch (c) {
    case Clr::RGB565: {
      const uint32_t v = rd16(e, native);
      o[0] = x5(v >> 11); o[1] = x6(v >> 5 & 63); o[2] = x5(v & 31); o[3] = 255;
      return;
    }
    case Clr::RGBA4: {
      const uint32_t v = rd16(e, native);
      o[0] = x4(v >> 12); o[1] = x4(v >> 8 & 15); o[2] = x4(v >> 4 & 15); o[3] = x4(v & 15);
      return;
    }
    case Clr::RGBA6: {
      const uint32_t v = uint32_t(e[0]) << 16 | uint32_t(e[1]) << 8 | e[2];
      o[0] = x6(v >> 18); o[1] = x6(v >> 12 & 63); o[2] = x6(v >> 6 & 63); o[3] = x6(v & 63);
      return;
    }
    // The 8-bit formats are read as bytes in r, g, b, a order whatever the array says:
    // the game fills its own colour arrays byte by byte (GSColor), not as 32-bit words.
    case Clr::RGB8: case Clr::RGBX8: o[0] = e[0]; o[1] = e[1]; o[2] = e[2]; o[3] = 255; return;
    case Clr::RGBA8: o[0] = e[0]; o[1] = e[1]; o[2] = e[2]; o[3] = e[3]; return;
  }
}

}  // namespace xdgeo
