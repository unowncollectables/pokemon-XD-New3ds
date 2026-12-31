#include "geo_batch.h"

#include <cmath>
#include <cstring>

namespace xdgeo {

bool lightingOn(const XfState& xf) {
  const uint32_t n = xf.reg[kXfNumChans] & 3;
  for (uint32_t c = 0; c < n && c < 2; c++) {
    if ((xf.reg[kXfColorCtrl0 + c] | xf.reg[kXfAlphaCtrl0 + c]) >> 1 & 1) return true;
  }
  return false;
}

namespace {

uint32_t resolveRow(uint8_t row, uint32_t dflt) { return row == kDefaultRow ? dflt : row; }

// Whether 3x3 matrix b is a positive multiple of a (they then turn a direction
// into the same unit vector).
bool sameDirection(const float a[3][3], const float b[3][3]) {
  float aa = 0, ab = 0, bb = 0;
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { aa += a[i][j] * a[i][j]; ab += a[i][j] * b[i][j]; bb += b[i][j] * b[i][j]; }
  if (!(aa > 0) || !(bb > 0) || !(ab > 0)) return false;
  const float k = ab / aa, tol = 1e-4f * std::sqrt(bb / 3.0f);
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) if (std::fabs(b[i][j] - k * a[i][j]) > tol) return false;
  return true;
}

void mul44(const float a[4][4], const float b[4][4], float o[4][4]) {
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
    float s = 0;
    for (int k = 0; k < 4; k++) s += a[r][k] * b[k][c];
    o[r][c] = s;
  }
}

void screenMatrix(const ScreenMap& m, float s[4][4]) {
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) s[r][c] = r == c ? 1.0f : 0.0f;
  for (int r = 0; r < 2; r++) { s[r][0] = m.m[r][0]; s[r][1] = m.m[r][1]; s[r][2] = 0; s[r][3] = m.m[r][2]; }
}

// Applies the texture side's scale and offset to finished s, t, q rows.
void bindRows(TexUnit& t, const UnitBinding& u) {
  for (int k = 0; k < 4; k++) {
    t.row[0][k] = t.row[0][k] * u.sScale + t.row[2][k] * u.sOff;
    t.row[1][k] = t.row[1][k] * u.tScale + t.row[2][k] * u.tOff;
  }
}

// If q is the same for every vertex, divides it out. Returns true when q still varies.
bool settleQ(TexUnit& t) {
  float* q = t.row[2];
  if (q[0] != 0 || q[1] != 0 || q[2] != 0) return true;
  if (std::fabs(q[3]) > 1e-20f && q[3] != 1.0f) {
    const float k = 1.0f / q[3];
    for (int r = 0; r < 2; r++) for (int c = 0; c < 4; c++) t.row[r][c] *= k;
  }
  q[3] = 1.0f;
  return false;
}

// Lowest and highest view-space z of a draw.
void viewRange(const GpuState& st, const Mesh& m, const SubMesh& s, float& lo, float& hi) {
  CpuVertex v;
  for (uint32_t i = 0; i < s.vertexCount; i++) {
    readVertex(m, s, i, v);
    float eye[3];
    eyePosition(st.xf, resolveRow(s.posRow[v.slot], st.xf.posRow()), v.pos, eye);
    if (i == 0) lo = hi = eye[2];
    lo = std::fmin(lo, eye[2]);
    hi = std::fmax(hi, eye[2]);
  }
}

}  // namespace

bool BatchBuilder::screen(const GpuState& st) {
  map_ = screenMap(st.xf, st.bp, config.target);
  if (!map_.visible) return false;
  b_.viewport = map_.viewport;
  b_.scissor = scissorRect(st.bp, config.target);
  if (b_.scissor.empty()) return false;
  float p[4][4], s[4][4];
  projectionMatrix(st.xf, p);
  screenMatrix(map_, s);
  mul44(s, p, b_.proj);
  return true;
}

const DrawBatch* BatchBuilder::build(const GpuState& st, const Mesh& mesh, const SubMesh& sub, const UnitBinding units[kTexUnits]) {
  b_.notes = 0;
  b_.normals = NormalSource::None;
  for (int i = 0; i < kTexUnits; i++) { b_.tex[i] = TexUnit(); b_.cpuTex[i].clear(); }
  if (!mesh.pos.on || !sub.indexCount) return nullptr;
  if (!screen(st)) return nullptr;
  bool mixed = false;
  b_.depth = depth.pick(st, [&](float& lo, float& hi) { viewRange(st, mesh, sub, lo, hi); }, mixed);
  if (mixed) b_.notes |= kNoteDepthMixed;
  if (mesh.missingArray) b_.notes |= kNoteMissingArray;
  b_.lit = lightingOn(st.xf);
  if (sub.topo == Topology::Triangles) {
    b_.cull = cullMode(st.bp);
    if (b_.cull == Cull::All) return nullptr;
    triangles(st, mesh, sub, units);
    return &b_;
  }
  b_.cull = Cull::None;  // GX culls triangles and quads only
  return expand(st, mesh, sub, units) ? &b_ : nullptr;
}

void BatchBuilder::triangles(const GpuState& st, const Mesh& m, const SubMesh& s, const UnitBinding* u) {
  b_.mesh = &m;
  b_.sub = s;
  b_.clipSpace = false;
  b_.posScale = m.pos.scale;
  b_.slots = s.slots;
  const uint32_t dfltRow = st.xf.posRow();
  for (int i = 0; i < s.slots; i++) {
    const uint32_t row = resolveRow(s.posRow[i], dfltRow);
    for (int r = 0; r < 3; r++) std::memcpy(b_.pos[i][r], st.xf.pos[(row + uint32_t(r)) & 63], 16);
  }

  nrmFixed_ = false;
  if (b_.lit && !m.nrm.on) b_.notes |= kNoteNoNormal;
  if (b_.lit && m.nrm.on) {
    bool fromPos = true;
    for (int i = 0; i < s.slots; i++) {
      const uint32_t row = resolveRow(s.posRow[i], dfltRow);
      for (int r = 0; r < 3; r++) std::memcpy(b_.nrm[i][r], st.xf.nrm[(row + uint32_t(r)) & 31], 12);
      float p3[3][3];
      for (int r = 0; r < 3; r++) std::memcpy(p3[r], b_.pos[i][r], 12);
      fromPos = fromPos && sameDirection(p3, b_.nrm[i]);
    }
    b_.normals = fromPos ? NormalSource::FromPosition : NormalSource::Palette;
    nrmFixed_ = true;
  }
  for (int i = 0; i < kTexUnits; i++) texUnit(st, m, s, i, u[i]);
}

void BatchBuilder::texUnit(const GpuState& st, const Mesh& m, const SubMesh& s, int unit, const UnitBinding& u) {
  const int numGens = int(st.xf.reg[kXfNumTexGens] & 15);
  if (u.coord < 0 || u.coord >= numGens || u.coord >= kMaxTexGens) return;
  int coord = u.coord;
  TexUnit& t = b_.tex[unit];
  TexGenInfo g = TexGenInfo::from(st.xf, coord);

  if (g.kind == TexGenInfo::Emboss) {
    b_.notes |= kNoteEmboss;
    coord = g.embossSrc;
    g = TexGenInfo::from(st.xf, coord);
    if (g.kind == TexGenInfo::Emboss) return;
  }
  if (g.kind != TexGenInfo::Regular) {
    if (g.kind == TexGenInfo::Color1) { b_.notes |= kNoteColor1; return; }
    t.mode = TexUnit::Color;
    t.row[0][0] = 1;
    t.row[1][1] = 1;
    bindRows(t, u);
    return;
  }
  if (g.src == TexGenInfo::Other) { b_.notes |= kNoteBinormalSource; return; }
  const bool haveSrc = g.src == TexGenInfo::Geom || (g.src == TexGenInfo::Normal ? m.nrm.on : m.tex[g.texSrc].on);
  if (!haveSrc) b_.notes |= kNoteNoTexSource;

  // One first-stage matrix for all vertices?
  const bool own = m.texIdxMask >> coord & 1;
  uint32_t row = own ? s.texRow[coord][0] : st.xf.texRow(coord);
  bool oneRow = true;
  if (own) for (int i = 1; i < s.slots; i++) oneRow = oneRow && s.texRow[coord][i] == row;

  auto postRow = [&](int i) { return st.xf.post[(g.postRow + uint32_t(i)) & 63]; };

  if (oneRow && !(g.post && g.normalize) && g.src != TexGenInfo::Normal) {
    // Both stages are linear: multiply them into one matrix.
    float first[4][4] = {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 0, 1}};
    for (int r = 0; r < (g.stq ? 3 : 2); r++) std::memcpy(first[r], st.xf.pos[(row + uint32_t(r)) & 63], 16);
    for (int i = 0; i < 3; i++) for (int c = 0; c < 4; c++) {
      if (!g.post) { t.row[i][c] = first[i][c]; continue; }
      const float* p = postRow(i);
      t.row[i][c] = p[0] * first[0][c] + p[1] * first[1][c] + p[2] * first[2][c] + p[3] * first[3][c];
    }
    if (g.src == TexGenInfo::Tex || !g.fullInput) {
      for (auto& r : t.row) { r[3] += r[2]; r[2] = 0; }  // the third input is 1
    }
    if (g.src == TexGenInfo::Tex) {
      t.mode = TexUnit::Vertex;
      t.meshTex = g.texSrc;
      if (haveSrc) for (auto& r : t.row) { r[0] *= m.tex[g.texSrc].scale; r[1] *= m.tex[g.texSrc].scale; }
      else for (auto& r : t.row) r[0] = r[1] = 0;
    } else {
      t.mode = TexUnit::ModelPos;
    }
    if (settleQ(t)) {
      if (unit != 0) {
        b_.notes |= kNoteVertexDivide;
        cpuUnit(st, m, s, unit, u, g, coord);
        return;
      }
      t.projective = true;
    }
    bindRows(t, u);
    return;
  }

  // Reflection-style coordinates: the normal through a matrix, made unit length,
  // then a second matrix. The shader has that unit normal if the matrices agree.
  if (g.src == TexGenInfo::Normal && haveSrc && g.post && g.normalize && g.stq && g.fullInput) {
    bool ok = true;
    float want[kMaxSlots][3][3];
    for (int i = 0; i < s.slots && ok; i++) {
      const uint32_t r0 = own ? s.texRow[coord][i] : row;
      for (int r = 0; r < 3; r++) {
        const float* f = st.xf.pos[(r0 + uint32_t(r)) & 63];
        ok = ok && f[3] == 0.0f;
        std::memcpy(want[i][r], f, 12);
      }
      float p3[3][3];
      if (b_.normals == NormalSource::FromPosition) for (int r = 0; r < 3; r++) std::memcpy(p3[r], b_.pos[i][r], 12);
      else std::memcpy(p3, b_.nrm[i], sizeof p3);
      if (nrmFixed_) ok = ok && sameDirection(p3, want[i]);
    }
    if (ok) {
      if (!nrmFixed_) {
        bool fromPos = true;
        for (int i = 0; i < s.slots && fromPos; i++) {
          float p3[3][3];
          for (int r = 0; r < 3; r++) std::memcpy(p3[r], b_.pos[i][r], 12);
          fromPos = sameDirection(p3, want[i]);
        }
        std::memcpy(b_.nrm, want, sizeof(want[0]) * s.slots);
        b_.normals = fromPos ? NormalSource::FromPosition : NormalSource::Palette;
        nrmFixed_ = true;
      }
      t.mode = TexUnit::EyeNormal;
      for (int i = 0; i < 3; i++) std::memcpy(t.row[i], postRow(i), 16);
      if (settleQ(t)) {
        if (unit != 0) {
          b_.notes |= kNoteVertexDivide;
          cpuUnit(st, m, s, unit, u, g, coord);
          return;
        }
        t.projective = true;
      }
      bindRows(t, u);
      return;
    }
  }
  cpuUnit(st, m, s, unit, u, g, coord);
}

void BatchBuilder::cpuUnit(const GpuState& st, const Mesh& m, const SubMesh& s, int unit, const UnitBinding& u, const TexGenInfo& g, int coord) {
  TexUnit& t = b_.tex[unit];
  t = TexUnit();
  t.mode = TexUnit::Cpu;
  std::vector<float>& out = b_.cpuTex[unit];
  out.resize(size_t(s.vertexCount) * 3);
  bool varies = false;
  CpuVertex v;
  for (uint32_t i = 0; i < s.vertexCount; i++) {
    readVertex(m, s, i, v);
    float c[3];
    texCoord(st.xf, g, resolveRow(s.texRow[coord][v.slot], st.xf.texRow(coord)), v, c);
    if (c[2] != 1.0f) {
      if (unit == 0) varies = true;
      else {
        b_.notes |= kNoteVertexDivide;
        const float q = std::fabs(c[2]) > 1e-20f ? 1.0f / c[2] : 1.0f;
        c[0] *= q; c[1] *= q; c[2] = 1.0f;
      }
    }
    std::memcpy(&out[size_t(i) * 3], c, 12);
  }
  t.projective = varies;
  t.row[0][0] = 1; t.row[1][1] = 1;
  t.row[2][2] = varies ? 1.0f : 0.0f; t.row[2][3] = varies ? 0.0f : 1.0f;
  bindRows(t, u);
}

// Lines and points: the PICA200 has neither, so each becomes a quad in clip
// space. Widths are in sixths of an EFB pixel.
bool BatchBuilder::expand(const GpuState& st, const Mesh& m, const SubMesh& s, const UnitBinding* u) {
  const XfState& xf = st.xf;
  Mesh& e = expanded_;
  e.clear();
  e.serial++;
  e.pos = {true, PicaNum::F32, 4, 0, 1.0f};
  e.clr[0] = {m.clr[0].on, PicaNum::U8, 4, 16, 1.0f / 255.0f};
  e.stride = 20;
  if (b_.lit) b_.notes |= kNoteLitExpanded;

  const bool line = s.topo == Topology::Lines;
  const uint32_t lp = st.bp.reg[kBpLinePoint];
  const float size = float(line ? lp & 0xFF : lp >> 8 & 0xFF) / 6.0f;
  const uint32_t offCode = line ? lp >> 16 & 7 : lp >> 19 & 7;
  static const float kOffset[8] = {0, 1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 2, 1, 1, 1};

  // Half the thickness across x and y, in ndc units of the GX viewport.
  float halfPx[2] = {size * 0.5f, size * 0.5f};
  const float per[2] = {map_.pxPerEfbX, map_.pxPerEfbY};
  for (int a = 0; a < 2; a++) {
    const float least = 0.5f * config.minLinePixels / per[a];
    if (halfPx[a] < least) { halfPx[a] = least; b_.notes |= kNoteWidened; }
  }
  const float vw = std::fabs(xf.regF(kXfViewport)), vh = std::fabs(xf.regF(kXfViewport + 1));
  const float hx = halfPx[0] / vw, hy = halfPx[1] / vh;

  float proj[4][4], scr[4][4];
  projectionMatrix(xf, proj);
  screenMatrix(map_, scr);

  // Coordinates per unit.
  TexGenInfo gen[kTexUnits];
  int coord[kTexUnits];
  bool offs[kTexUnits] = {};
  for (int k = 0; k < kTexUnits; k++) {
    coord[k] = -1;
    if (u[k].coord < 0 || u[k].coord >= int(xf.reg[kXfNumTexGens] & 15) || u[k].coord >= kMaxTexGens) continue;
    coord[k] = u[k].coord;
    gen[k] = TexGenInfo::from(xf, coord[k]);
    if (gen[k].kind == TexGenInfo::Emboss) b_.notes |= kNoteEmboss;
    if (gen[k].kind == TexGenInfo::Color1) b_.notes |= kNoteColor1;
    if (gen[k].src == TexGenInfo::Other && gen[k].kind == TexGenInfo::Regular) { b_.notes |= kNoteBinormalSource; coord[k] = -1; continue; }
    offs[k] = st.bp.reg[kBpCoordSize0 + 2 * coord[k]] >> (line ? 18 : 19) & 1;
    b_.cpuTex[k].reserve(size_t(s.indexCount) * 6);
  }

  struct End { float clip[4]; uint8_t clr[4]; float tex[kTexUnits][3]; };
  auto load = [&](uint16_t i, End& o) {
    CpuVertex v;
    readVertex(m, s, i, v);
    float eye[4];
    eyePosition(xf, resolveRow(s.posRow[v.slot], xf.posRow()), v.pos, eye);
    eye[3] = 1;
    for (int r = 0; r < 4; r++) o.clip[r] = proj[r][0] * eye[0] + proj[r][1] * eye[1] + proj[r][2] * eye[2] + proj[r][3] * eye[3];
    std::memcpy(o.clr, v.clr[0], 4);
    for (int k = 0; k < kTexUnits; k++) {
      if (coord[k] < 0) continue;
      texCoord(xf, gen[k], resolveRow(s.texRow[coord[k]][v.slot], xf.texRow(coord[k])), v, o.tex[k]);
    }
  };
  auto corner = [&](const End& p, float dx, float dy, float ds, float dt) {
    const float w = p.clip[3];
    const float c[4] = {p.clip[0] + dx * w, p.clip[1] + dy * w, p.clip[2], w};
    float o[4];
    for (int r = 0; r < 4; r++) o[r] = scr[r][0] * c[0] + scr[r][1] * c[1] + scr[r][2] * c[2] + scr[r][3] * c[3];
    const size_t at = e.verts.size();
    e.verts.resize(at + 20);
    std::memcpy(&e.verts[at], o, 16);
    std::memcpy(&e.verts[at + 16], p.clr, 4);
    for (int k = 0; k < kTexUnits; k++) {
      if (coord[k] < 0) continue;
      const float q = p.tex[k][2];
      const float add = offs[k] ? kOffset[offCode] * q : 0.0f;
      b_.cpuTex[k].insert(b_.cpuTex[k].end(), {p.tex[k][0] + ds * add, p.tex[k][1] + dt * add, q});
    }
  };
  auto quad = [&]() {
    const uint32_t n = uint32_t(e.verts.size() / 20);
    if (n > 65532) return false;
    const uint16_t i = uint16_t(n - 4);
    e.indices.insert(e.indices.end(), {i, uint16_t(i + 1), uint16_t(i + 2), i, uint16_t(i + 2), uint16_t(i + 3)});
    return true;
  };

  const uint16_t* idx = m.indices.data() + s.firstIndex;
  for (uint32_t i = 0; i < s.indexCount; i += line ? 2 : 1) {
    End a, b;
    load(idx[i], a);
    if (!line) {
      if (a.clip[3] <= 0 || a.clip[2] < -a.clip[3]) continue;  // behind the near plane
      corner(a, -hx, hy, 0, 0);
      corner(a, hx, hy, 1, 0);
      corner(a, hx, -hy, 1, 1);
      corner(a, -hx, -hy, 0, 1);
      if (!quad()) break;
      continue;
    }
    load(idx[i + 1], b);
    // Cut at the near plane (z + w >= 0) before anything is divided by w.
    const float da = a.clip[2] + a.clip[3], db = b.clip[2] + b.clip[3];
    if (da <= 0 && db <= 0) continue;
    if (da < 0 || db < 0) {
      End& bad = da < 0 ? a : b;
      const End& good = da < 0 ? b : a;
      const float dg = da < 0 ? db : da, dbad = da < 0 ? da : db;
      const float f = dg / (dg - dbad);
      for (int r = 0; r < 4; r++) bad.clip[r] = good.clip[r] + (bad.clip[r] - good.clip[r]) * f;
      for (int r = 0; r < 4; r++) bad.clr[r] = uint8_t(float(good.clr[r]) + (float(bad.clr[r]) - float(good.clr[r])) * f + 0.5f);
      for (int k = 0; k < kTexUnits; k++) if (coord[k] >= 0) for (int r = 0; r < 3; r++) bad.tex[k][r] = good.tex[k][r] + (bad.tex[k][r] - good.tex[k][r]) * f;
    }
    if (a.clip[3] <= 0 || b.clip[3] <= 0) continue;
    // A steep line is widened sideways, a flat one up and down.
    const float dx = std::fabs(b.clip[0] / b.clip[3] - a.clip[0] / a.clip[3]) * vw;
    const float dy = std::fabs(b.clip[1] / b.clip[3] - a.clip[1] / a.clip[3]) * vh;
    const float ox = dy > dx ? hx : 0, oy = dy > dx ? 0 : hy;
    corner(a, -ox, oy, 0, 0);
    corner(a, ox, -oy, 1, 0);
    corner(b, ox, -oy, 1, 0);
    corner(b, -ox, oy, 0, 0);
    if (!quad()) break;
  }
  if (e.indices.empty()) return false;

  b_.mesh = &e;
  b_.sub = SubMesh();
  b_.sub.vertexCount = uint32_t(e.verts.size() / 20);
  b_.sub.indexCount = uint32_t(e.indices.size());
  b_.sub.slots = 0;
  b_.slots = 0;
  b_.clipSpace = true;
  b_.posScale = 1;
  b_.lit = false;
  for (int k = 0; k < kTexUnits; k++) {
    if (coord[k] < 0) continue;
    TexUnit& t = b_.tex[k];
    t.mode = TexUnit::Cpu;
    bool varies = false;
    std::vector<float>& c = b_.cpuTex[k];
    for (size_t i = 2; i < c.size(); i += 3) varies = varies || c[i] != 1.0f;
    if (varies && k != 0) {
      b_.notes |= kNoteVertexDivide;
      for (size_t i = 0; i < c.size(); i += 3) { const float q = std::fabs(c[i + 2]) > 1e-20f ? 1.0f / c[i + 2] : 1.0f; c[i] *= q; c[i + 1] *= q; c[i + 2] = 1; }
      varies = false;
    }
    t.projective = varies;
    t.row[0][0] = 1; t.row[1][1] = 1;
    t.row[2][2] = varies ? 1.0f : 0.0f; t.row[2][3] = varies ? 0.0f : 1.0f;
    bindRows(t, u[k]);
  }
  return true;
}

}  // namespace xdgeo
