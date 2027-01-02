#include "geo_citro3d.h"

#include "c3d_sent.h"

#include <string.h>

namespace xdgeo {

namespace {
constexpr u32 kChunk = 512 * 1024;

// Input registers of geo.v.pica.
enum { kRegSlot, kRegPos, kRegNrm, kRegClr, kRegClr1, kRegTex0 };  // kRegTex0 + unit

using xdgx::sent::Last;
struct Four { float v[4]; };
struct Area { IntRect viewport, scissor; };
struct Depth { float scale, offset; bool wBuffer; };
Last<C3D_AttrInfo> s_attributes;
Last<C3D_BufInfo> s_buffers;
Last<Four> s_fixed[12];
Last<Area> s_area;
Last<Cull> s_cull;
Last<Depth> s_depth;

GPU_FORMATS format(PicaNum n) {
  switch (n) {
    case PicaNum::S8: return GPU_BYTE;
    case PicaNum::U8: return GPU_UNSIGNED_BYTE;
    case PicaNum::S16: return GPU_SHORT;
    default: return GPU_FLOAT;
  }
}
u32 streamBytes(const Stream& s) { return u32(s.comps) * (s.num == PicaNum::F32 ? 4 : s.num == PicaNum::S16 ? 2 : 1); }
}  // namespace

bool GeoCitro3d::init(const void* shbin, u32 size) {
  dvlb_ = DVLB_ParseFile((u32*)shbin, size);
  if (!dvlb_) return false;
  shaderProgramInit(&program_);
  if (shaderProgramSetVsh(&program_, &dvlb_->DVLE[0]) != 0) return false;
  auto loc = [&](const char* n) { return int(shaderInstanceGetUniformLocation(program_.vertexShader, n)); };
  uPos_ = loc("posm"); uNrm_ = loc("nrmm"); uProj_ = loc("proj"); uTex_ = loc("texm");
  uMisc_ = loc("misc"); uMul_ = loc("clrmul"); uAdd_ = loc("clradd");
  bClipped_ = loc("clipped"); bNormal_ = loc("normal"); bPal_ = loc("nrmpal");
  static const char* const names[kTexUnits][2] = {{"u0pos", "u0nrm"}, {"u1pos", "u1nrm"}, {"u2pos", "u2nrm"}};
  bool ok = uPos_ >= 0 && uNrm_ >= 0 && uProj_ >= 0 && uTex_ >= 0 && uMisc_ >= 0 && uMul_ >= 0 && uAdd_ >= 0 &&
            bClipped_ >= 0 && bNormal_ >= 0 && bPal_ >= 0;
  for (int u = 0; u < kTexUnits; u++) for (int k = 0; k < 2; k++) { bUnit_[u][k] = loc(names[u][k]); ok = ok && bUnit_[u][k] >= 0; }
  if (!ok) return false;
  C3D_BindProgram(&program_);  // the only one there is, so once is enough
  xdgx::sent::forget();
  const float mul[4] = {1 / 255.0f, 1 / 255.0f, 1 / 255.0f, 1 / 255.0f}, add[4] = {0, 0, 0, 0};
  setColor(mul, add);
  return true;
}

void GeoCitro3d::exit() {
  commands.exit();
  for (int g = 0; g < 2; g++) {
    for (Chunk& c : chunks_[g]) linearFree(c.mem);
    for (u8* p : dead_[g]) linearFree(p);
    chunks_[g].clear();
    dead_[g].clear();
  }
  if (dvlb_) { shaderProgramFree(&program_); DVLB_Free(dvlb_); dvlb_ = nullptr; }
}

void GeoCitro3d::beginFrame() {
  commands.begin();
  xdgx::sent::forget();
  gen_ ^= 1;
  for (Chunk& c : chunks_[gen_]) c.used = 0;
  for (u8* p : dead_[gen_]) linearFree(p);
  dead_[gen_].clear();
}

// The chip has done everything that was written down.
void GeoCitro3d::allFree() {
  commands.finishSoFar();
  for (int g = 0; g < 2; g++) {
    for (Chunk& c : chunks_[g]) c.used = 0;
    for (u8* p : dead_[g]) linearFree(p);
    dead_[g].clear();
  }
  // Nothing of the last frame is in use either, so this one can have its memory as well.
  std::vector<Chunk>& here = chunks_[gen_], & there = chunks_[gen_ ^ 1];
  here.insert(here.end(), there.begin(), there.end());
  there.clear();
}

// Everything one-off that a draw needs is asked for at once, as a second request may take the first one's place.
u8* GeoCitro3d::scratch(u32 bytes) {
  u8* p = piece(bytes);
  if (p) return p;
  allFree();
  return piece(bytes);
}

u8* GeoCitro3d::piece(u32 bytes) {
  for (Chunk& c : chunks_[gen_]) {
    if (c.size - c.used >= bytes) { u8* p = c.mem + c.used; c.used += bytes; return p; }
  }
  Chunk c;
  c.size = bytes > kChunk ? bytes : kChunk;
  c.mem = (u8*)linearAlloc(c.size);
  if (!c.mem) return nullptr;
  c.used = bytes;
  chunks_[gen_].push_back(c);
  return c.mem;
}

const GeoCitro3d::GpuMesh* GeoCitro3d::upload(const Mesh& m) {
  GpuMesh* g = static_cast<GpuMesh*>(m.gpu);
  if (g && g->serial == m.serial) return g;
  if (g) release(m);
  const u32 vb = (u32(m.verts.size()) + 3) & ~3u, bytes = vb + u32(m.indices.size()) * 2;
  u8* mem = (u8*)linearAlloc(bytes);
  if (!mem) { allFree(); mem = (u8*)linearAlloc(bytes); }
  if (!mem) return nullptr;
  memcpy(mem, m.verts.data(), m.verts.size());
  memcpy(mem + vb, m.indices.data(), m.indices.size() * 2);
  GSPGPU_FlushDataCache(mem, bytes);
  g = new GpuMesh{mem, bytes, vb, m.serial};
  m.gpu = g;
  linearInMeshes += bytes;
  return g;
}

void GeoCitro3d::release(const Mesh& m) {
  GpuMesh* g = static_cast<GpuMesh*>(m.gpu);
  if (!g) return;
  dead_[gen_].push_back(g->mem);
  linearInMeshes -= g->bytes;
  delete g;
  m.gpu = nullptr;
}

void GeoCitro3d::setColor(const float mul[4], const float add[4]) {
  xdgx::sent::vec(uMul_, mul);
  xdgx::sent::vec(uAdd_, add);
}

// `base` is the first vertex of the run, `cpu` its generated coordinates.
void GeoCitro3d::setAttributes(const DrawBatch& b, const u8* base, float* const cpu[kTexUnits], const float* colors) {
  const Mesh& m = *b.mesh;
  C3D_AttrInfo attributes = {}, *ai = &attributes;
  C3D_BufInfo buffers = {}, *bi = &buffers;
  AttrInfo_Init(ai);
  BufInfo_Init(bi);

  // Streams of the interleaved vertex, in memory order, so that neighbours can share a fetch.
  struct Used { const Stream* s; int attr; };
  Used used[9];
  int n = 0;
  auto stream = [&](int reg, const Stream& s, bool want, float fx, float fy, float fz, float fw) {
    if (want && s.on) {
      const int id = AttrInfo_AddLoader(ai, reg, format(s.num), s.comps);
      int at = n++;
      while (at > 0 && used[at - 1].s->offset > s.offset) { used[at] = used[at - 1]; at--; }
      used[at] = {&s, id};
    } else {
      const int id = AttrInfo_AddFixed(ai, reg);
      const Four f = {{fx, fy, fz, fw}};
      if (s_fixed[id].changed(f)) C3D_FixedAttribSet(id, fx, fy, fz, fw);
    }
  };
  int extra[kTexUnits];
  stream(kRegPos, m.pos, true, 0, 0, 0, 1);
  const int own = colors ? AttrInfo_AddLoader(ai, kRegClr, GPU_FLOAT, 4) : -1;
  if (!colors) stream(kRegClr, m.clr[0], true, 255, 255, 255, 255);
  stream(kRegSlot, m.slot, true, 0, 0, 0, 1);
  for (int u = 0; u < kTexUnits; u++) {
    extra[u] = -1;
    if (cpu[u]) extra[u] = AttrInfo_AddLoader(ai, kRegTex0 + u, GPU_FLOAT, 3);
    else stream(kRegTex0 + u, m.tex[b.tex[u].meshTex], b.tex[u].mode == TexUnit::Vertex, 0, 0, 0, 1);
  }
  stream(kRegNrm, m.nrm, b.normals != NormalSource::None, 0, 0, 1, 1);
  stream(kRegClr1, m.clr[1], true, 0, 0, 0, 0);

  for (int i = 0; i < n;) {
    u64 perm = used[i].attr;
    int count = 1;
    while (i + count < n && used[i + count].s->offset == used[i + count - 1].s->offset + streamBytes(*used[i + count - 1].s)) {
      perm |= u64(used[i + count].attr) << (4 * count);
      count++;
    }
    BufInfo_Add(bi, base + used[i].s->offset, m.stride, count, perm);
    i += count;
  }
  for (int u = 0; u < kTexUnits; u++) if (extra[u] >= 0) BufInfo_Add(bi, cpu[u], 12, 1, u64(extra[u]));
  if (own >= 0) BufInfo_Add(bi, colors, 16, 1, u64(own));
  if (s_attributes.changed(attributes)) C3D_SetAttrInfo(ai);
  if (s_buffers.changed(buffers)) C3D_SetBufInfo(bi);
}

void GeoCitro3d::setUniforms(const DrawBatch& b) {
  using xdgx::sent::boolean;
  using xdgx::sent::vec;
  vec(uMisc_, b.posScale, 1.0f, 0.0f, 1e-12f);
  boolean(bClipped_, b.clipSpace);
  boolean(bNormal_, b.normals != NormalSource::None);
  boolean(bPal_, b.normals == NormalSource::Palette);
  if (!b.clipSpace) {
    for (int i = 0; i < b.slots; i++) for (int r = 0; r < 3; r++) vec(uPos_ + i * 3 + r, b.pos[i][r]);
    if (b.normals == NormalSource::Palette)
      for (int i = 0; i < b.slots; i++) for (int r = 0; r < 3; r++) vec(uNrm_ + i * 3 + r, b.nrm[i][r][0], b.nrm[i][r][1], b.nrm[i][r][2], 0);
    for (int r = 0; r < 4; r++) vec(uProj_ + r, b.proj[r]);
  }
  for (int u = 0; u < kTexUnits; u++) {
    const TexUnit::Mode m = b.tex[u].mode;
    for (int r = 0; r < (u ? 2 : 3); r++) vec(uTex_ + (u ? 1 + 2 * u : 0) + r, b.tex[u].row[r]);
    boolean(bUnit_[u][0], m == TexUnit::ModelPos || m == TexUnit::Color);
    boolean(bUnit_[u][1], m == TexUnit::EyeNormal || m == TexUnit::Color);
  }
}

bool GeoCitro3d::draw(const DrawBatch& b, const float* colors) {
  const Mesh& m = *b.mesh;
  const u8* base;
  const u16* indices;
  float* cpu[kTexUnits] = {};
  const GpuMesh* g = nullptr;
  if (m.kept) {
    g = upload(m);
    if (!g) { failedDraws++; return false; }
  }
  const auto whole = [](u32 n) { return (n + 15) & ~15u; };
  const u32 vb = m.kept ? 0 : b.sub.vertexCount * m.stride, ib = m.kept ? 0 : b.sub.indexCount * 2;
  u32 need = whole(vb) + whole(ib);
  for (int u = 0; u < kTexUnits; u++) if (b.tex[u].mode == TexUnit::Cpu) need += whole(u32(b.cpuTex[u].size()) * 4);
  if (colors) need += b.sub.vertexCount * 16;
  u8* at = need ? scratch(need) : nullptr;
  if (need && !at) { failedDraws++; return false; }
  const auto take = [&](const void* from, u32 n) {
    u8* p = at;
    at += whole(n);
    if (from) memcpy(p, from, n);
    return p;
  };
  const u8* const first = at;
  if (m.kept) {
    base = g->mem + size_t(b.sub.firstVertex) * m.stride;
    indices = (const u16*)(g->mem + g->indexAt) + b.sub.firstIndex;
  } else {
    // One-off data: copy only this run.
    base = take(m.verts.data() + size_t(b.sub.firstVertex) * m.stride, vb);
    indices = (const u16*)take(m.indices.data() + b.sub.firstIndex, ib);
  }
  for (int u = 0; u < kTexUnits; u++)
    if (b.tex[u].mode == TexUnit::Cpu) cpu[u] = (float*)take(b.cpuTex[u].data(), u32(b.cpuTex[u].size()) * 4);
  float* own = nullptr;
  if (colors) {
    // The shader takes a vertex's colour as 0..255.
    const u32 n = b.sub.vertexCount * 4;
    own = (float*)take(nullptr, n * 4);
    for (u32 i = 0; i < n; i++) own[i] = colors[i] * 255.0f;
  }
  if (need) GSPGPU_FlushDataCache(first, need);

  setAttributes(b, base, cpu, own);
  setUniforms(b);
  // Setting the viewport switches citro3d's scissor off, so the two go together.
  Area area;
  memset(static_cast<void*>(&area), 0, sizeof area);
  area.viewport = b.viewport;
  area.scissor = b.scissor;
  if (s_area.changed(area)) {
    C3D_SetViewport(b.viewport.x, b.viewport.y, b.viewport.w, b.viewport.h);
    C3D_SetScissor(GPU_SCISSOR_NORMAL, b.scissor.x, b.scissor.y, b.scissor.x + b.scissor.w, b.scissor.y + b.scissor.h);
  }
  if (s_cull.changed(b.cull)) C3D_CullFace(b.cull == Cull::FrontCcw ? GPU_CULL_FRONT_CCW : b.cull == Cull::BackCcw ? GPU_CULL_BACK_CCW : GPU_CULL_NONE);
  Depth depth;
  memset(static_cast<void*>(&depth), 0, sizeof depth);
  depth.scale = b.depth.scale, depth.offset = b.depth.offset, depth.wBuffer = b.depth.wBuffer;
  if (s_depth.changed(depth)) C3D_DepthMap(!depth.wBuffer, depth.scale, depth.offset);
  commands.forDraw();
  C3D_DrawElements(GPU_TRIANGLES, int(b.sub.indexCount), C3D_UNSIGNED_SHORT, indices);
  return true;
}

}  // namespace xdgeo
