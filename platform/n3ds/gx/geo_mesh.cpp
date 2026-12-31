#include "geo_mesh.h"

#include <algorithm>

namespace xdgeo {

namespace {

int picaBytes(PicaNum n) { return n == PicaNum::F32 ? 4 : n == PicaNum::S16 ? 2 : 1; }

PicaNum picaFor(Num n) {
  switch (n) {
    case Num::U8: return PicaNum::U8;
    case Num::S8: return PicaNum::S8;
    case Num::S16: return PicaNum::S16;
    default: return PicaNum::F32;  // f32, and u16 which the PICA200 lacks
  }
}

uint32_t hashBytes(const uint8_t* p, uint32_t n) {
  uint32_t h = 0x9E3779B9u ^ n;
  while (n >= 4) {
    uint32_t w;
    std::memcpy(&w, p, 4);
    h = (h ^ w) * 0x85EBCA6Bu;
    h ^= h >> 15;
    p += 4;
    n -= 4;
  }
  while (n--) h = (h ^ *p++) * 0x01000193u;
  h ^= h >> 13;
  h *= 0xC2B2AE35u;
  return h ^ h >> 16;
}

// Copies the numbers of one element, swapped to host order, padded with zeros.
void putNumbers(const AttrFormat& f, const uint8_t* e, bool native, const Stream& s, uint8_t* out) {
  out += s.offset;
  if (!e) { std::memset(out, 0, size_t(s.comps) * picaBytes(s.num)); return; }
  for (int i = 0; i < s.comps; i++) {
    const bool have = i < f.comps;
    switch (s.num) {
      case PicaNum::S8: case PicaNum::U8: out[i] = have ? e[i] : 0; break;
      case PicaNum::S16: { const uint16_t v = have ? rd16(e + 2 * i, native) : 0; std::memcpy(out + 2 * i, &v, 2); break; }
      case PicaNum::F32: {
        uint32_t v = 0;
        if (have && f.num == Num::F32) v = rd32(e + 4 * i, native);
        else if (have) { const float x = float(rd16(e + 2 * i, native)); std::memcpy(&v, &x, 4); }
        std::memcpy(out + 4 * i, &v, 4);
        break;
      }
    }
  }
}

float readPica(PicaNum n, const uint8_t* p, int i) {
  switch (n) {
    case PicaNum::S8: return float(int8_t(p[i]));
    case PicaNum::U8: return float(p[i]);
    case PicaNum::S16: { int16_t v; std::memcpy(&v, p + 2 * i, 2); return float(v); }
    default: { float v; std::memcpy(&v, p + 4 * i, 4); return v; }
  }
}

void readStream(const Stream& s, const uint8_t* vtx, int n, float* out) {
  for (int i = 0; i < n; i++) out[i] = s.on && i < s.comps ? readPica(s.num, vtx + s.offset, i) * s.scale : 0.0f;
}

}  // namespace

void Mesh::clear() {
  void* const keepGpu = gpu;
  const uint32_t keepSerial = serial;
  std::vector<uint8_t> v; std::vector<uint16_t> i; std::vector<SubMesh> s;
  v.swap(verts); i.swap(indices); s.swap(subs);
  *this = Mesh();
  v.clear(); i.clear(); s.clear();
  verts.swap(v); indices.swap(i); subs.swap(s);
  gpu = keepGpu;
  serial = keepSerial;
}

void readVertex(const Mesh& m, const SubMesh& s, uint32_t i, CpuVertex& o) {
  const uint8_t* p = m.verts.data() + size_t(s.firstVertex + i) * m.stride;
  readStream(m.pos, p, 3, o.pos);
  readStream(m.nrm, p, 3, o.nrm);
  for (int t = 0; t < 8; t++) readStream(m.tex[t], p, 2, o.tex[t]);
  for (int c = 0; c < 2; c++) for (int k = 0; k < 4; k++) o.clr[c][k] = m.clr[c].on ? p[m.clr[c].offset + k] : 255;
  o.slot = m.slot.on ? uint8_t(p[m.slot.offset] / 3) : 0;
}

void MeshBuilder::begin(const CpState& cp, int vat, Mesh& out) {
  cp_ = &cp;
  vat_ = vat;
  mesh_ = &out;
  fmt_ = VertexFormat::from(cp, vat);
  out.clear();
  out.serial++;
  open_ = false;
  for (int i = 0; i < kArraySlots; i++) { minIdx_[i] = ~0u; maxIdx_[i] = 0; ranges_[i] = {}; }

  auto numbers = [](Stream& s, const AttrFormat& f, int comps) {
    if (!f.present()) return;
    s.on = true;
    s.num = picaFor(f.num);
    s.comps = uint8_t(comps);
    s.scale = fixedScale(f.num, f.frac);
  };
  numbers(out.pos, fmt_.pos, 3);
  numbers(out.nrm, fmt_.nrm, 3);
  for (int i = 0; i < 8; i++) numbers(out.tex[i], fmt_.tex[i], 2);
  for (int i = 0; i < 2; i++) if (fmt_.clr[i].present()) out.clr[i] = {true, PicaNum::U8, 4, 0, 1.0f / 255.0f};
  if (fmt_.hasPosMtxIdx || fmt_.texMtxIdxMask) out.slot = {true, PicaNum::U8, 1, 0, 1.0f};
  out.texIdxMask = fmt_.texMtxIdxMask;

  // Widest numbers first, so every attribute falls on its natural alignment.
  int at = 0, widest = 1;
  Stream* all[] = {&out.pos, &out.nrm, &out.tex[0], &out.tex[1], &out.tex[2], &out.tex[3], &out.tex[4],
                   &out.tex[5], &out.tex[6], &out.tex[7], &out.clr[0], &out.clr[1], &out.slot};
  for (int size = 4; size; size >>= 1) {
    for (Stream* s : all) {
      if (!s->on || picaBytes(s->num) != size) continue;
      if (size > widest) widest = size;
      s->offset = uint8_t(at);
      at += size * s->comps;
    }
  }
  out.stride = uint8_t((at + widest - 1) & ~(widest - 1));
}

MeshBuilder::SlotKey MeshBuilder::slotKey(const uint8_t* raw) const {
  SlotKey k;
  k.pos = fmt_.hasPosMtxIdx ? uint8_t(raw[0] & 0x3F) : kDefaultRow;
  for (int i = 0; i < 8; i++) k.tex[i] = fmt_.texMtxIdxMask >> i & 1 ? uint8_t(raw[fmt_.texMtxIdxOffset[i]] & 0x3F) : kDefaultRow;
  return k;
}

int MeshBuilder::findSlot(const uint8_t* raw) const {
  const SlotKey k = slotKey(raw);
  for (int s = 0; s < cur_.slots; s++) {
    if (cur_.posRow[s] != k.pos) continue;
    bool same = true;
    for (int i = 0; i < 8 && same; i++) same = cur_.texRow[i][s] == k.tex[i];
    if (same) return s;
  }
  return -1;
}

int MeshBuilder::slotFor(const uint8_t* raw) {
  int s = findSlot(raw);
  if (s >= 0) return s;
  const SlotKey k = slotKey(raw);
  s = cur_.slots++;
  cur_.posRow[s] = k.pos;
  for (int i = 0; i < 8; i++) cur_.texRow[i][s] = k.tex[i];
  return s;
}

// Whether a primitive's vertices can join the current run.
bool MeshBuilder::fits(const uint8_t* const* v, int n) const {
  if (cur_.vertexCount + uint32_t(n) > 65535) return false;
  if (!mesh_->slot.on) return true;
  int fresh = 0;
  const uint8_t* seen[4];
  for (int i = 0; i < n; i++) {
    if (findSlot(v[i]) >= 0) continue;
    const SlotKey k = slotKey(v[i]);
    bool dup = false;
    for (int j = 0; j < fresh && !dup; j++) { const SlotKey q = slotKey(seen[j]); dup = std::memcmp(&k, &q, sizeof k) == 0; }
    if (!dup) seen[fresh++] = v[i];
  }
  return cur_.slots + fresh <= maxSlots_;
}

void MeshBuilder::newSub(Topology t) {
  closeSub();
  cur_ = SubMesh();
  cur_.topo = t;
  cur_.firstVertex = uint32_t(mesh_->verts.size() / (mesh_->stride ? mesh_->stride : 1));
  cur_.firstIndex = uint32_t(mesh_->indices.size());
  if (!mesh_->slot.on) {
    cur_.slots = 1;
    cur_.posRow[0] = kDefaultRow;
    for (auto& r : cur_.texRow) r[0] = kDefaultRow;
  }
  raw_.clear();
  if (table_.empty()) table_.assign(256, 0);
  else std::fill(table_.begin(), table_.end(), 0u);
  tableMask_ = uint32_t(table_.size()) - 1;
  open_ = true;
}

void MeshBuilder::closeSub() {
  if (!open_) return;
  open_ = false;
  cur_.indexCount = uint32_t(mesh_->indices.size()) - cur_.firstIndex;
  if (cur_.indexCount) mesh_->subs.push_back(cur_);
}

void MeshBuilder::growTable() {
  table_.assign(table_.size() * 2, 0);
  tableMask_ = uint32_t(table_.size()) - 1;
  for (uint32_t i = 0; i < cur_.vertexCount; i++) {
    uint32_t h = hashBytes(raw_.data() + size_t(i) * fmt_.size, fmt_.size) & tableMask_;
    while (table_[h]) h = (h + 1) & tableMask_;
    table_[h] = i + 1;
  }
}

uint16_t MeshBuilder::vertex(const uint8_t* raw) {
  if (cur_.vertexCount * 2 >= table_.size()) growTable();
  uint32_t h = hashBytes(raw, fmt_.size) & tableMask_;
  while (table_[h]) {
    const uint32_t i = table_[h] - 1;
    if (std::memcmp(raw_.data() + size_t(i) * fmt_.size, raw, fmt_.size) == 0) return uint16_t(i);
    h = (h + 1) & tableMask_;
  }
  const uint32_t i = cur_.vertexCount++;
  table_[h] = i + 1;
  raw_.insert(raw_.end(), raw, raw + fmt_.size);
  encode(raw, mesh_->slot.on ? uint8_t(slotFor(raw)) : 0);
  return uint16_t(i);
}

void MeshBuilder::encode(const uint8_t* raw, uint8_t slot) {
  Mesh& m = *mesh_;
  const size_t at = m.verts.size();
  m.verts.resize(at + m.stride);
  uint8_t* out = m.verts.data() + at;
  auto fetch = [&](const AttrFormat& f, int arr, bool& native) {
    uint32_t idx = ~0u;
    const uint8_t* e = locate(f, raw, cp_->arrays[arr], native, &idx);
    if (!e) m.missingArray = true;
    else if (idx != ~0u) {
      if (idx < minIdx_[arr]) minIdx_[arr] = idx;
      if (idx > maxIdx_[arr]) maxIdx_[arr] = idx;
    }
    return e;
  };
  bool native;
  if (m.pos.on) { const uint8_t* e = fetch(fmt_.pos, kArrPos, native); putNumbers(fmt_.pos, e, native, m.pos, out); }
  if (m.nrm.on) { const uint8_t* e = fetch(fmt_.nrm, kArrNrm, native); putNumbers(fmt_.nrm, e, native, m.nrm, out); }
  for (int i = 0; i < 2; i++) {
    if (!m.clr[i].on) continue;
    const uint8_t* e = fetch(fmt_.clr[i], kArrClr0 + i, native);
    if (e) readColor(fmt_.clr[i].clr, e, native, out + m.clr[i].offset);
    else std::memset(out + m.clr[i].offset, 0, 4);
  }
  for (int i = 0; i < 8; i++) {
    if (!m.tex[i].on) continue;
    const uint8_t* e = fetch(fmt_.tex[i], kArrTex0 + i, native);
    putNumbers(fmt_.tex[i], e, native, m.tex[i], out);
  }
  if (m.slot.on) out[m.slot.offset] = uint8_t(slot * 3);
}

void MeshBuilder::prim(const uint8_t* const* v, int n) {
  if (!fits(v, n)) newSub(cur_.topo);
  uint16_t i[3];
  for (int k = 0; k < n; k++) i[k] = vertex(v[k]);
  // Strips hold triangles without area to jump between parts.
  if (n == 3 && (i[0] == i[1] || i[1] == i[2] || i[0] == i[2])) return;
  mesh_->indices.insert(mesh_->indices.end(), i, i + n);
}

void MeshBuilder::add(const RawDraw& d) {
  const Topology t = d.prim == kPoints ? Topology::Points : d.prim == kLines || d.prim == kLineStrip ? Topology::Lines : Topology::Triangles;
  if (!open_ || cur_.topo != t) newSub(t);
  const uint8_t* const base = d.verts;
  const uint32_t sz = d.vertSize, n = d.count;
  auto at = [&](uint32_t i) { return base + size_t(i) * sz; };
  auto tri = [&](uint32_t a, uint32_t b, uint32_t c) { const uint8_t* v[3] = {at(a), at(b), at(c)}; prim(v, 3); };
  switch (d.prim) {
    case kQuads:
      for (uint32_t i = 0; i + 3 < n; i += 4) { tri(i, i + 1, i + 2); tri(i, i + 2, i + 3); }
      if (n & 3) mesh_->droppedPrims++;
      break;
    case kTriangles:
      for (uint32_t i = 0; i + 2 < n; i += 3) tri(i, i + 1, i + 2);
      if (n % 3) mesh_->droppedPrims++;
      break;
    case kTriStrip:
      for (uint32_t i = 0; i + 2 < n; i++) { if (i & 1) tri(i + 1, i, i + 2); else tri(i, i + 1, i + 2); }
      break;
    case kTriFan:
      for (uint32_t i = 1; i + 1 < n; i++) tri(0, i, i + 1);
      break;
    case kLines:
      for (uint32_t i = 0; i + 1 < n; i += 2) { const uint8_t* v[2] = {at(i), at(i + 1)}; prim(v, 2); }
      if (n & 1) mesh_->droppedPrims++;
      break;
    case kLineStrip:
      for (uint32_t i = 0; i + 1 < n; i++) { const uint8_t* v[2] = {at(i), at(i + 1)}; prim(v, 2); }
      break;
    case kPoints:
      for (uint32_t i = 0; i < n; i++) { const uint8_t* v[1] = {at(i)}; prim(v, 1); }
      break;
    default: mesh_->droppedPrims++;
  }
}

void MeshBuilder::finish() {
  if (!mesh_) return;
  closeSub();
  auto span = [&](const AttrFormat& f, int arr, int bytes) {
    if (f.fetch < Fetch::Index8 || minIdx_[arr] == ~0u) return;
    const ArrayRef& a = cp_->arrays[arr];
    ranges_[arr] = {a.data + size_t(minIdx_[arr]) * a.stride, a.data + size_t(maxIdx_[arr]) * a.stride + bytes};
  };
  span(fmt_.pos, kArrPos, numBytes(fmt_.pos.num) * fmt_.pos.comps);
  span(fmt_.nrm, kArrNrm, numBytes(fmt_.nrm.num) * (fmt_.nrmIsNbt ? 9 : 3));
  for (int i = 0; i < 2; i++) span(fmt_.clr[i], kArrClr0 + i, clrBytes(fmt_.clr[i].clr));
  for (int i = 0; i < 8; i++) span(fmt_.tex[i], kArrTex0 + i, numBytes(fmt_.tex[i].num) * fmt_.tex[i].comps);
  mesh_ = nullptr;
}

}  // namespace xdgeo
