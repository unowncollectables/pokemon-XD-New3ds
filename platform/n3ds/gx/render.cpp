#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <xd_host.h>
#include <xd_system.h>

using namespace xdgeo;
using namespace xdgx;
using namespace xd::tex;

namespace xdr {

namespace {

// Time spent here is not the game's; see xd_time_in.
struct Timed {
  int was;
  explicit Timed(int part) : was(xd_time_in(part)) {}
  ~Timed() { xd_time_in(was); }
};

uint32_t bits(uint32_t v, int at, int n) { return v >> at & ((1u << n) - 1); }

// Pictures handed to the chip, and those it has finished. The second is counted by
// the thread that takes the chip's messages.
uint32_t s_sent;
volatile uint32_t s_done;

void pictureDone(void*) {
  __atomic_add_fetch(&s_done, 1, __ATOMIC_RELEASE);
  xd_gp_drawn();
}

// Texture registers of map 0-3 and 4-7.
uint32_t textureRegister(const BpState& bp, int first, int map) { return bp.reg[first + (map & 3) + (map > 3 ? 0x20 : 0)]; }

// Whether the pass looks at this texture's alpha at all.
bool readsAlpha(const MatPass& p, int unit) {
  const uint8_t src = uint8_t(PS_TEX0 + unit);
  for (int i = 0; i < p.num_stages; i++) for (int k = 0; k < 3; k++) {
    const PicaStage& s = p.stage[i];
    if (s.src_a[k] == src && (s.op_a[k] & ~1) == PA_A) return true;
    if (s.src_rgb[k] == src && (s.op_rgb[k] & ~1) == PO_A) return true;
  }
  return false;
}

// Grey textures can be kept without an alpha of their own (tex_types.h, AlphaFrom).
void takeRedForAlpha(MatPass& p, const bool unit[kTexUnits]) {
  for (int i = 0; i < p.num_stages; i++) for (int k = 0; k < 3; k++) {
    PicaStage& s = p.stage[i];
    for (int u = 0; u < kTexUnits; u++) {
      if (!unit[u]) continue;
      if (s.src_a[k] == PS_TEX0 + u && (s.op_a[k] & ~1) == PA_A) s.op_a[k] = uint8_t(PA_R | (s.op_a[k] & 1));
      if (s.src_rgb[k] == PS_TEX0 + u && (s.op_rgb[k] & ~1) == PO_A) s.op_rgb[k] = uint8_t(PO_R | (s.op_rgb[k] & 1));
    }
  }
}

// For draws whose colour is not looked at, and for colours that are finished.
MatLightUniforms passOn() {
  MatLightUniforms u;
  memset(&u, 0, sizeof u);
  for (int k = 0; k < 4; k++) u.acc0[k] = 1;
  for (int k = 0; k < 3; k++) u.m0[k] = 1;
  u.mat_vertex = true;
  u.selp[0] = 1;
  u.selq[3] = 1;
  return u;
}

bool sameFog(const GxFog& a, const GxFog& b) { return a.type == b.type && a.start == b.start && a.end == b.end; }
bool sameMap(const DepthMap& a, const DepthMap& b) {
  return a.p4 == b.p4 && a.p5 == b.p5 && a.ortho == b.ortho && a.wBuffer == b.wBuffer && a.scale == b.scale && a.offset == b.offset && a.distance == b.distance;
}

// What the texture formats of the copy unit come to in the game's memory.
GxFormat formatOfCopy(uint8_t f) {
  switch (f) {
    case 0: return GxFormat::I4;
    case 2: return GxFormat::IA4;
    case 3: case 11: case 12: return GxFormat::IA8;
    case 4: return GxFormat::RGB565;
    case 5: return GxFormat::RGB5A3;
    case 6: return GxFormat::RGBA8;
    default: return GxFormat::I8;
  }
}

}  // namespace

Renderer::Renderer() : front(*this), screen(gpu), palettes_(0x80000) {}
Renderer::~Renderer() { if (textures) exit(); }

bool Renderer::init(const void* shader, uint32_t bytes, const RenderConfig& config) {
  config_ = config;
  if (!gpu.init(shader, bytes)) return false;
  lightAt_ = mat_c3d_light_locs(gpu.vertexShader());
  const int* at = &lightAt_.acc0;
  for (size_t i = 0; i < sizeof lightAt_ / sizeof(int); i++) if (at[i] < 0) return false;  // geo.v.pica without its light
  void* probe = linearMemAlign(0x80, 0x80);
  setMemoryBase(uintptr_t(probe));
  linearFree(probe);
  if (!screen.init(config.fit)) return false;
  config_.textures.alphaFromRed = true;  // looked after in draw()
  screen.onDrop = [this](const void* key) { textures->setCopy(key, 0, 0, 0, nullptr); };
  textures = std::make_unique<TextureCache>(memory_, config_.textures);
  front.batches.config.target = screen.target();
  // When the chip has to start before the frame is complete, the textures it needs have to be there.
  gpu.commands.aroundWait = [this](bool before) {
    if (before) { textures->commit(); waitedFrom_ = xd_time_in(XD_TIME_CHIP); }
    else xd_time_in(waitedFrom_);
  };
  s_sent = 0;
  s_done = 0;
  gspSetEventCallback(GSPGPU_EVENT_PPF, pictureDone, nullptr, false);
  return true;
}

void Renderer::exit() {
  if (open_) { C3D_FrameEnd(GX_CMDLIST_FLUSH); open_ = false; }
  C3D_FrameBegin(0);  // waits for the chip
  C3D_FrameEnd(GX_CMDLIST_FLUSH);
  gspSetEventCallback(GSPGPU_EVENT_PPF, nullptr, nullptr, false);
  front.dropCache();
  textures.reset();
  screen.exit();
  gpu.exit();
}

void Renderer::memoryChanged(const void* p, size_t n) {
  if (!textures) return;
  front.memoryChanged(p, n);
  textures->noteWrite(p, n);
}

void Renderer::forgetState() {
  for (int u = 0; u < kTexUnits; u++) texSet_[u] = false;
  left_ = kTexUnits;
  lightSet_ = false;
}

// ---- Frames ---------------------------------------------------------------------

void Renderer::openFrame(bool newPicture) {
  if (open_) return;
  if (newPicture && config_.betweenFrames) config_.betweenFrames();
  {
    Timed t(XD_TIME_CHIP);
    C3D_FrameBegin(0);  // the chip is done with the last frame from here on
  }
  frame_++;
  gpu.beginFrame();
  textures->beginFrame(textures->frame());
  screen.beginFrame(frame_);
  forgetState();
  kept_.clear();
  open_ = true;
  stats.frames++;
}

// What a player would miss, or see differently, goes into the log: now and then, and only when
// there was more of it.
void Renderer::report() {
  static Stats last;
  static int64_t next;
  const int64_t now = xd_host_ticks();
  if (now < next) return;
  next = now + 5 * int64_t(XD_TICKS_PER_SEC);
  const uint32_t lost = stats.noPlan + stats.noState + stats.noTexture + stats.noMemory;
  const uint32_t other = stats.warpFlat + stats.depthTexture + stats.copyRepeat;
  if (lost != last.noPlan + last.noState + last.noTexture + last.noMemory) {
    char text[200];
    snprintf(text, sizeof text, "left out since the start: %u draws of %u (material %u, blending %u, texture %u, memory %u)",
             unsigned(lost), unsigned(stats.draws + stats.noPlan + stats.noState), unsigned(stats.noPlan), unsigned(stats.noState), unsigned(stats.noTexture),
             unsigned(stats.noMemory));
    xd_progress_line("picture", text);
  }
  if (other != last.warpFlat + last.depthTexture + last.copyRepeat) {
    char text[160];
    snprintf(text, sizeof text, "drawn differently since the start: %u (bent by a texture %u, depth in a texture %u, repeated copy %u)", unsigned(other),
             unsigned(stats.warpFlat), unsigned(stats.depthTexture), unsigned(stats.copyRepeat));
    xd_progress_line("picture", text);
  }
  last = stats;
}

void Renderer::submit(const CopyOrder* picture) {
  {
    Timed t(XD_TIME_TEXTURES);
    textures->commit();
  }
  const bool sent = picture && screen.sendPicture(textureAddress(picture->address));
  if (picture && !sent) stats.noMemory++;
  if (sent) s_sent++;
  screen.tellFrame();
  gpu.commands.count();
  C3D_FrameEnd(GX_CMDLIST_FLUSH);  // everything else that the chip reads has been flushed where it was made
  open_ = false;
  front.endFrame();
  if (!picture) return;
  xd_progress_picture(stats.models - models_);
  models_ = stats.models;
  report();
}

void Renderer::play(const uint8_t* commands, uint32_t bytes) {
  Timed t(XD_TIME_DRAWING);
  front.reader.feed(commands, bytes);
  // The next piece may come after the game has changed what these draws use.
  front.flush();
}

bool Renderer::busy() { return s_sent != __atomic_load_n(&s_done, __ATOMIC_ACQUIRE); }
bool Renderer::drawing() { return busy(); }

void Renderer::abort() { front.reader.drop(); }

void Renderer::keepForFrame(const void* texels) { kept_[texels] = frame_; }

void Renderer::waitFor(const void* texels) {
  if (!kept_.count(texels)) return;
  if (open_) {
    // The draw has been written down, but the chip has not started. Let it do what
    // there is so far and go on in a new frame: what it draws into stays as it is.
    front.flush();
    submit(nullptr);
    openFrame(false);
    return;
  }
  Timed t(XD_TIME_CHIP);
  while (drawing()) xd_host_wait(xd_host_ticks() + XD_TICKS_PER_SEC / 1000);
  kept_.clear();
}

// ---- The stream's other commands ----------------------------------------------------

void Renderer::copy() {
  openFrame(true);
  const CopyOrder o(front.state.bp);
  if (o.toScreen) {
    submit(&o);
    if (o.clear) screen.clearNext(o);
    return;
  }
  const uint8_t* key = textureAddress(o.address);
  const int w = o.textureWidth(), h = o.textureHeight();
  const GpuTexture* t = screen.copyTexture(o, key);
  textures->setCopy(key, gxLevelBytes(formatOfCopy(o.format), uint32_t(w), uint32_t(h)), uint32_t(w), uint32_t(h), t);
  if (o.clear) screen.clear(o);
  forgetState();
}

void Renderer::loadPalette(const GpuState& st) {
  const uint32_t to = st.bp.reg[0x65];
  const uint32_t at = bits(to, 0, 10) << 9, size = bits(to, 10, 11) << 5;
  if (at + size > palettes_.size() || !size) return;
  memcpy(palettes_.data() + at, textureAddress(st.bp.reg[0x64]), size);
  paletteEntries_[at >> 9] = size / 2;
}

void Renderer::onBp(uint8_t reg, uint32_t v) {
  switch (reg) {
    case 0x45: if (v & 2) xd_gp_finish(); return;
    case 0x47: xd_gp_token(uint16_t(v), true); return;
    case 0x48: xd_gp_token(uint16_t(v), false); return;
    case kBpCopy: copy(); return;
    case 0x65: loadPalette(front.state); return;
    default: regs_.write(uint32_t(reg) << 24 | v);
  }
}

void Renderer::onXf(uint16_t addr, int words) {
  const int end = int(addr) + words;
  if ((addr < kXfLightMem + 0x80 && end > kXfLightMem) || (addr < kXfRegBase + kXfDualTex && end > kXfRegBase + kXfNumChans)) lightingStale_ = true;
}

void Renderer::onPort(uint8_t kind, const uint32_t v[3]) {
  if (kind != XD_PORT_MOVIE || !movie) return;
  openFrame(true);
  screen.leaveUnits(1, false);
  const void* texels = movie(v[0]);
  if (texels) keepForFrame(texels);
  forgetState();
}

// ---- Materials --------------------------------------------------------------------------

size_t Renderer::RecipeHash::operator()(const RecipeKey& k) const { return size_t(hashBytes(&k, sizeof k)); }

// The maps whose coordinate has to be divided for each pixel. Only one unit of the
// 3DS can do that, and the planner has to know before it hands out the units.
uint8_t Renderer::projectiveMaps(const GpuState& st, const Mesh& m, const SubMesh& s) const {
  uint8_t coords = 0;
  const int n = int(st.xf.reg[kXfNumTexGens] & 15);
  for (int c = 0; c < n && c < kMaxTexGens; c++) {
    const TexGenInfo g = TexGenInfo::from(st.xf, c);
    if (g.kind != TexGenInfo::Regular || g.src == TexGenInfo::Other) continue;
    const uint32_t own = m.texIdxMask >> c & 1 ? s.texRow[c][0] : kDefaultRow;
    const uint32_t row = own == kDefaultRow ? st.xf.texRow(c) : own;
    float q[4] = {0, 0, 0, 1};
    if (g.stq) memcpy(q, st.xf.pos[(row + 2) & 63], 16);
    const int free = g.src == TexGenInfo::Tex || !g.fullInput ? 2 : 3;  // inputs that differ between vertices
    bool varies = false;
    if (g.post) {
      const float* p = st.xf.post[(g.postRow + 2u) & 63];
      const float* f[2] = {st.xf.pos[row & 63], st.xf.pos[(row + 1) & 63]};
      if (g.normalize) varies = p[0] != 0 || p[1] != 0 || p[2] != 0;
      else for (int k = 0; k < free; k++) varies = varies || p[0] * f[0][k] + p[1] * f[1][k] + p[2] * q[k] != 0;
    } else {
      for (int k = 0; k < free; k++) varies = varies || q[k] != 0;
    }
    if (varies) coords |= uint8_t(1 << c);
  }
  if (!coords) return 0;
  uint8_t maps = 0;
  const int stages = int(bits(st.bp.reg[kBpGenMode], 10, 4)) + 1;
  for (int i = 0; i < stages; i++) {
    const uint32_t order = st.bp.reg[0x28 + i / 2] >> (i & 1 ? 12 : 0);
    if (bits(order, 6, 1) && coords >> bits(order, 3, 3) & 1) maps |= uint8_t(1 << bits(order, 0, 3));
  }
  return maps;
}

const Renderer::Recipe& Renderer::recipe(const GpuState& st) {
  if (lightingStale_) {
    mat_lighting_from_xf(&st.xf.light[0], &st.xf.reg[kXfAmb0], &lighting_);
    light_hints_.spec_is_scalar = (st.xf.reg[kXfNumChans] & 3) > 1 && mat_spec_tint(lighting_, light_hints_.spec_tint);
    if (!light_hints_.spec_is_scalar) for (float& f : light_hints_.spec_tint) f = 1;
    lightingStale_ = false;
  }
  RecipeKey key;
  memset(static_cast<void*>(&key), 0, sizeof key);
  regs_.tev(&key.gx);
  mat_canonicalize(&key.gx);
  key.px = regs_.pixel();
  key.hints.projective_maps = projective_;
  key.hints.spec_is_scalar = light_hints_.spec_is_scalar;
  for (int k = 0; k < 3; k++) key.hints.spec_tint[k] = light_hints_.spec_tint[k];
  key.hints.blends = key.px.blend_type != GBT_NONE && !(key.px.blend_type == GBT_BLEND && key.px.src == GBF_ONE && key.px.dst == GBF_ZERO);
  key.hints.alpha_unused = mat_alpha_unused(key.px);
  const auto it = recipes_.find(key);
  if (it != recipes_.end()) return *it->second;
  if (recipes_.size() >= 2048) recipes_.clear();
  auto made = std::make_unique<Recipe>();
  made->planned = config_.plan(key.gx, key.hints, &made->plan);
  if (made->planned) made->listed = mat_state_plan(key.px, made->plan, &made->list);
  stats.plans++;
  return *recipes_.emplace(key, std::move(made)).first->second;
}

// ---- Textures ------------------------------------------------------------------------------

bool Renderer::texture(const GpuState& st, const MatTexBind& t, bool alphaRead, int unit, UnitBinding& u) {
  const uint32_t mode0 = textureRegister(st.bp, 0x80, t.map), mode1 = textureRegister(st.bp, 0x84, t.map);
  const uint32_t image0 = textureRegister(st.bp, 0x88, t.map), image3 = textureRegister(st.bp, 0x94, t.map), tlut = textureRegister(st.bp, 0x98, t.map);
  GxImage img;
  GxSampler s;
  const uint32_t format = bits(image0, 20, 4);
  if (!gxFormatValid(format) || !(image3 & 0xFFFFFF)) return false;
  img.data = textureAddress(image3);
  img.width = uint16_t(bits(image0, 0, 10) + 1);
  img.height = uint16_t(bits(image0, 10, 10) + 1);
  img.format = GxFormat(format);
  static const GxFilter kMin[8] = {GxFilter::Near, GxFilter::NearMipNear, GxFilter::NearMipLin, GxFilter::Near,
                                   GxFilter::Linear, GxFilter::LinMipNear, GxFilter::LinMipLin, GxFilter::Linear};
  s.wrapS = GxWrap(bits(mode0, 0, 2) % 3);
  s.wrapT = GxWrap(bits(mode0, 2, 2) % 3);
  s.magLinear = bits(mode0, 4, 1);
  s.minFilter = kMin[bits(mode0, 5, 3)];
  s.lodBias = float(int8_t(bits(mode0, 9, 8))) / 32;
  s.minLod = float(bits(mode1, 0, 8)) / 16;
  s.maxLod = float(bits(mode1, 8, 8)) / 16;
  img.levels = uint8_t(gxLevelsFor(img.width, img.height, bits(mode0, 5, 2) != 0, s.maxLod));
  img.bytes = gxChainBytes(img.format, img.width, img.height, img.levels);
  img.order = gxOrder(t.swz[0], t.swz[1], t.swz[2], t.swz[3]);
  if (gxIsPaletted(img.format)) {
    const uint32_t at = bits(tlut, 0, 10);
    img.tlut = palettes_.data() + (at << 9);
    const uint32_t room = uint32_t(palettes_.size() - (at << 9)) / 2, loaded = paletteEntries_[at] ? paletteEntries_[at] : gxPaletteLimit(img.format);
    img.tlutEntries = std::min({gxPaletteLimit(img.format), loaded, room});
    img.tlutFormat = GxTlutFormat(bits(tlut, 10, 2) % 3);
  }
  Bound bound;
  {
    Timed time(XD_TIME_TEXTURES);
    if (!textures->bind(img, s, alphaRead, bound)) return false;
  }
  const GpuTexture* g = bound.texture;
  if (screen.useCopy(g)) {
    if (img.order != kPlainOrder) {
      g = screen.reordered(g, img.order);
      if (!g) return false;
      forgetState();
    }
    const bool padded = g->scaleS != 1 || g->scaleT != 1;
    if (padded && (s.wrapS != GxWrap::Clamp || s.wrapT != GxWrap::Clamp)) stats.copyRepeat++;
  }
  alphaIsRed_[unit] = g->alphaFrom == AlphaFrom::Red;
  u.coord = int8_t(t.coord);
  u.sScale = g->scaleS;
  u.tScale = g->scaleT;
  C3D_Tex c;
  toC3DTex(*g, bound.sampler, c);
  if (!texSet_[unit] || memcmp(&c, &tex_[unit], sizeof c)) {
    tex_[unit] = c;
    texSet_[unit] = false;  // to be bound by draw(), which knows the kind of coordinate
  }
  return true;
}

// ---- Light and fog --------------------------------------------------------------------------

void Renderer::setLight(const MatLightUniforms& u) {
  if (lightSet_ && memcmp(&u, &lastLight_, sizeof u) == 0) return;
  mat_c3d_lighting(lightAt_, u);
  memcpy(static_cast<void*>(&lastLight_), &u, sizeof u);
  lightSet_ = true;
}

// True: the colours were worked out here and are in colors_.
bool Renderer::light(const GpuState& st, const DrawBatch& b, const MatPass& p) {
  if (!p.uses_primary) { setLight(passOn()); return false; }
  GxLighting flat;
  const GxLighting* l = &lighting_;
  if (b.clipSpace) {
    // Lines and points come as finished rectangles, without a place in the room.
    flat = lighting_;
    for (int i = 0; i < 2; i++) flat.color[i].lit = flat.alpha[i].lit = false;
    l = &flat;
  }
  MatLightUniforms u;
  if (mat_light_pack(*l, p.vtx, light_hints_.spec_tint, &u, nullptr)) { setLight(u); return false; }
  stats.lightByProcessor++;
  colors_.resize(size_t(b.sub.vertexCount) * 4);
  CpuVertex v;
  for (uint32_t i = 0; i < b.sub.vertexCount; i++) {
    readVertex(*b.mesh, b.sub, i, v);
    float eye[3] = {}, n[3] = {};
    if (!b.clipSpace) {
      const uint8_t own = b.sub.posRow[v.slot];
      const uint32_t row = own == kDefaultRow ? st.xf.posRow() : own;
      eyePosition(st.xf, row, v.pos, eye);
      for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) n[k] += st.xf.nrm[(row + uint32_t(k)) & 31][j] * v.nrm[j];
      const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (len > 0) for (float& f : n) f /= len;
    }
    uint8_t lit[2][4];
    mat_light_eval(*l, eye, n, v.clr, lit);
    mat_vertex_color(p.vtx, lit, light_hints_.spec_tint, &colors_[size_t(i) * 4]);
  }
  setLight(passOn());
  return true;
}

void Renderer::setFog(const GpuState& st, const DrawBatch& b, uint8_t kind) {
  const GxFog f = regs_.fog(st.xf.regF(kXfProjection + 4), st.xf.regF(kXfProjection + 5));
  if ((f.type & 7) == GF_NONE) { mat_c3d_fog(nullptr, f, kind); return; }
  FogTable* t = &fog_[0];
  fogTime_++;
  for (FogTable& e : fog_) {
    if (e.used && sameFog(e.fog, f) && sameMap(e.map, b.depth)) { t = &e; break; }
    if (e.used < t->used) t = &e;
  }
  if (!t->used || !sameFog(t->fog, f) || !sameMap(t->map, b.depth)) {
    mat_c3d_fog_table(&t->lut, f, b.depth);
    t->fog = f;
    t->map = b.depth;
  }
  t->used = fogTime_;
  mat_c3d_fog(&t->lut, f, kind);
}

// ---- Drawing ---------------------------------------------------------------------------------

void Renderer::beginRun(const GpuState& st, const Mesh& m, const SubMesh& s) {
  openFrame(true);  // open already, unless a finished picture came before in the same piece
  step_ = 0;
  skip_ = true;
  now_ = nullptr;
  projective_ = projectiveMaps(st, m, s);
  const Recipe& r = recipe(st);
  if (!r.planned) { stats.noPlan++; stats.planFail[r.plan.fail & 7]++; return; }
  if (!r.listed) {
    if (r.list.fail != MSX_NOTHING_DRAWN) { stats.noState++; stats.stateFail[r.list.fail & 7]++; }
    return;
  }
  if (regs_.indirect_stages()) {
    // Coordinates bent by another texture: the 3DS can't, so they stay straight.
    GxIndirect w;
    uint8_t map, coord;
    for (int i = 0; i <= int(bits(st.bp.reg[kBpGenMode], 10, 4)); i++) if (regs_.warp(i, &w, &map, &coord)) { stats.warpFlat++; break; }
  }
  if (bits(st.bp.reg[0xF5], 2, 2)) stats.depthTexture++;
  now_ = &r;
  skip_ = false;
  stats.draws++;
  stats.planFlags |= r.plan.flags;
  stats.stateFlags |= r.list.flags;
  for (int i = 0; i < r.list.num; i++) if (r.list.draw[i].px.stencil != MST_OFF) {
    mark_ = screen.freshMark();
    if (mark_ == 1) forgetState();  // it may have had to start over, with a draw of its own
    break;
  }
}

void Renderer::bindUnits(const GpuState& st, UnitBinding units[kTexUnits]) {
  for (bool& red : alphaIsRed_) red = false;
  if (skip_) return;
  const MatDraw& d = now_->list.draw[step_];
  if (d.pass == MAT_PASS_COMPOSITE) return;
  const MatPass& p = now_->plan.pass[d.pass];
  for (int u = 0; u < p.num_tex; u++) {
    if (texture(st, p.tex[u], readsAlpha(p, u), u, units[u])) continue;
    stats.noTexture++;
    skip_ = true;
    return;
  }
}

// Coordinates that read the second target at the very pixel that is drawn.
void Renderer::placeOnScreen(const DrawBatch& b) {
  placed_ = b;
  for (TexUnit& t : placed_.tex) t = TexUnit();
  TexUnit& t = placed_.tex[0];
  t.mode = TexUnit::Cpu;
  t.projective = true;
  t.row[0][0] = t.row[1][1] = t.row[2][2] = 1;
  t.row[2][3] = 0;
  std::vector<float>& out = placed_.cpuTex[0];
  out.resize(size_t(b.sub.vertexCount) * 3);
  CpuVertex v;
  for (uint32_t i = 0; i < b.sub.vertexCount; i++) {
    float c[4];
    if (b.clipSpace) {
      memcpy(c, b.mesh->verts.data() + (size_t(b.sub.firstVertex) + i) * b.mesh->stride + b.mesh->pos.offset, 16);
    } else {
      readVertex(*b.mesh, b.sub, i, v);
      float eye[4] = {0, 0, 0, 1};
      for (int r = 0; r < 3; r++) { const float* m = b.pos[v.slot][r]; eye[r] = m[0] * v.pos[0] + m[1] * v.pos[1] + m[2] * v.pos[2] + m[3]; }
      for (int r = 0; r < 4; r++) { c[r] = 0; for (int k = 0; k < 4; k++) c[r] += b.proj[r][k] * eye[k]; }
    }
    float* o = &out[size_t(i) * 3];
    o[0] = (float(b.viewport.x) * c[3] + (c[0] + c[3]) * float(b.viewport.w) * 0.5f) / float(Screen::kWidth);
    o[1] = (float(b.viewport.y) * c[3] + (c[1] + c[3]) * float(b.viewport.h) * 0.5f) / float(Screen::kHeight);
    o[2] = c[3];
  }
}

bool Renderer::draw(const GpuState& st, const DrawBatch& given, int) {
  if (skip_) return false;
  const MatDraw& d = now_->list.draw[step_];
  const bool composite = d.pass == MAT_PASS_COMPOSITE;
  const DrawBatch* b = &given;
  stats.batchNotes |= given.notes;
  if (!step_ && !given.clipSpace && !given.depth.ortho) stats.models++;

  if (!skip_) {
    if (d.offscreen && !onSecond_) { screen.drawOnSecond(); onSecond_ = true; }
    if (!d.offscreen && onSecond_) { screen.drawOnMain(); onSecond_ = false; }
    bool own = false;
    int units = 0;
    if (composite) {
      placeOnScreen(given);
      b = &placed_;
      tex_[0] = screen.second();
      tex_[0].param = GPU_TEXTURE_WRAP_S(GPU_CLAMP_TO_EDGE) | GPU_TEXTURE_WRAP_T(GPU_CLAMP_TO_EDGE);
      texSet_[0] = false;
      units = 1;
      setLight(passOn());
      MatPass none = {};
      mat_c3d_draw_state(none, d.px, mark_);
      mat_c3d_composite_stages();
      setFog(st, given, FOG_NORMAL);
    } else {
      const MatPass& p = now_->plan.pass[d.pass];
      units = p.num_tex;
      own = light(st, given, p);
      // A coordinate made from the lit colour: the shader's colour is already what the
      // material needs, which can be something else, so the processor makes these.
      for (int u = 0; u < units; u++) {
        if (given.tex[u].mode != TexUnit::Color) continue;
        if (b == &given) { placed_ = given; b = &placed_; }
        std::vector<float>& out = placed_.cpuTex[u];
        out.resize(size_t(given.sub.vertexCount) * 3);
        CpuVertex v;
        for (uint32_t i = 0; i < given.sub.vertexCount; i++) {
          readVertex(*given.mesh, given.sub, i, v);
          float eye[3], n[3] = {};
          const uint8_t at = given.sub.posRow[v.slot];
          const uint32_t row = at == kDefaultRow ? st.xf.posRow() : at;
          eyePosition(st.xf, row, v.pos, eye);
          for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) n[k] += st.xf.nrm[(row + uint32_t(k)) & 31][j] * v.nrm[j];
          const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
          if (len > 0) for (float& f : n) f /= len;
          uint8_t lit[2][4];
          mat_light_eval(lighting_, eye, n, v.clr, lit);
          out[size_t(i) * 3] = float(lit[0][0]) / 255;
          out[size_t(i) * 3 + 1] = float(lit[0][1]) / 255;
          out[size_t(i) * 3 + 2] = 1;
        }
        placed_.tex[u].mode = TexUnit::Cpu;
      }
      // On the second target the color is still being put together; the fog comes
      // when it is finished, and then a multiplying pass is exact in fog as well.
      if (d.offscreen) mat_c3d_fog(nullptr, GxFog{}, FOG_NORMAL);
      else setFog(st, given, p.fog);
      if (alphaIsRed_[0] || alphaIsRed_[1] || alphaIsRed_[2]) {
        MatPass q = p;
        takeRedForAlpha(q, alphaIsRed_);
        mat_c3d_draw_state(q, d.px, mark_);
      } else {
        mat_c3d_draw_state(p, d.px, mark_);
      }
    }
    const bool video = units && Screen::inVideoMemory(tex_[0].data);
    if (left_ != units || leftVideo_ != video) {
      screen.leaveUnits(units, video);
      for (int u = units; u < kTexUnits; u++) texSet_[u] = false;
      left_ = units;
      leftVideo_ = video;
    }
    for (int u = 0; u < units; u++) {
      const bool divide = u == 0 && GeoCitro3d::wantsProjection(*b);
      const uint32_t kind = GPU_TEXTURE_MODE(divide ? GPU_TEX_PROJECTION : GPU_TEX_2D);
      if (texSet_[u] && (tex_[u].param & GPU_TEXTURE_MODE(7)) == kind) continue;
      tex_[u].param = (tex_[u].param & ~GPU_TEXTURE_MODE(7)) | kind;
      C3D_TexBind(u, &tex_[u]);
      texSet_[u] = !divide && !composite;
    }
    if (gpu.draw(*b, own ? colors_.data() : nullptr)) stats.passes++;
    else stats.noMemory++;
  }
  if (!skip_ && ++step_ < now_->list.num) return true;
  if (onSecond_) { screen.drawOnMain(); onSecond_ = false; }
  return false;
}

}  // namespace xdr
