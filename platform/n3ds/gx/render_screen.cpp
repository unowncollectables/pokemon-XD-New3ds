#include "render_screen.h"

#include <cmath>

using namespace xdgeo;
using xd::tex::GpuTexture;
using xd::tex::PicaFormat;

namespace xdr {

namespace {
uint32_t s_topBit;

uint32_t bits(uint32_t v, int at, int n) { return v >> at & ((1u << n) - 1); }
int powerOfTwo(int n) { int p = 8; while (p < n) p *= 2; return p; }
bool same(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// The first bytes a picture on the way to the screen starts at: rows are kept from
// the top one down, and the top one of what is used is row 400 of 512.
constexpr u32 kFirstRow = u32(Screen::kHeight - Screen::kShownHeight) * Screen::kWidth * 4;
constexpr u32 kPictureBytes = u32(Screen::kShownWidth) * Screen::kShownHeight * 3;
constexpr u32 kCropLines = 1u << 2;  // display transfer: the output's rows are shorter than the input's

enum Pick : uint8_t { kRed, kGreen, kBlue, kAlpha, kColor, kGrey, kOne };
}  // namespace

void setMemoryBase(uintptr_t p) { s_topBit = uint32_t(p) & 0x20000000u; }

const uint8_t* textureAddress(uint32_t v) {
  uint32_t a = (v & 0xFFFFFF) << 5;
  if (a >= 0x10000000u) a |= s_topBit;
  return reinterpret_cast<const uint8_t*>(uintptr_t(a));
}

CopyOrder::CopyOrder(const BpState& bp) {
  const uint32_t* r = bp.reg;
  const uint32_t from = r[0x49], size = r[0x4A], ar = r[0x4F], gb = r[0x50], cmd = r[0x52];
  address = r[0x4B] & 0xFFFFFF;
  x = int(bits(from, 0, 10)); y = int(bits(from, 10, 10));
  w = int(bits(size, 0, 10)) + 1; h = int(bits(size, 10, 10)) + 1;
  format = uint8_t(bits(cmd, 4, 3) | bits(cmd, 3, 1) << 3);
  half = bits(cmd, 9, 1);
  clear = bits(cmd, 11, 1);
  toScreen = bits(cmd, 14, 1);
  grey = bits(cmd, 15, 1);
  depth = bits(r[0x43], 0, 3) == 3;
  hasAlpha = bits(r[0x43], 0, 3) == 1;
  clearColor = bits(r[0x41], 3, 1);
  clearAlpha = bits(r[0x41], 4, 1);
  clearDepth = bits(r[0x40], 4, 1);
  color[0] = uint8_t(ar); color[3] = uint8_t(ar >> 8); color[1] = uint8_t(gb >> 8); color[2] = uint8_t(gb);
  z = float(r[0x51] & 0xFFFFFF) / 16777215.0f;
}

// ---- Set-up -----------------------------------------------------------------

bool Screen::init(Fit fit) {
  target_ = ScreenTarget::topScreen(640, 480, fit);
  if (!C3D_TexInitVRAM(&main_, kWidth, kHeight, GPU_RGBA8)) return false;
  if (!C3D_TexInitVRAM(&second_, kWidth, kHeight, GPU_RGBA8)) return false;
  depth_ = vramAlloc(C3D_CalcDepthBufSize(kWidth, kHeight, GPU_RB_DEPTH24_STENCIL8));
  if (!depth_) return false;
  C3D_FrameBufTex(&mainBuffer_, &main_, GPU_TEXFACE_2D, 0);
  C3D_FrameBufDepth(&mainBuffer_, depth_, GPU_RB_DEPTH24_STENCIL8);
  C3D_FrameBufTex(&secondBuffer_, &second_, GPU_TEXFACE_2D, 0);
  C3D_FrameBufDepth(&secondBuffer_, depth_, GPU_RB_DEPTH24_STENCIL8);
  if (!C3D_TexInit(&spare_[0], 8, 8, GPU_L4) || !C3D_TexInitVRAM(&spare_[1], 8, 8, GPU_L4)) return false;
  blackPixels_ = static_cast<u8*>(linearMemAlign(kPictureBytes, 0x80));
  if (!blackPixels_) return false;
  memset(blackPixels_, 0, kPictureBytes);
  GSPGPU_FlushDataCache(blackPixels_, kPictureBytes);
  present();
  return true;
}

void Screen::exit() {
  frame_++;
  while (!copies_.empty()) drop(copies_.size() - 1);
  for (C3D_Tex& t : dead_) C3D_TexDelete(&t);
  dead_.clear();
  for (Picture& p : pictures_) linearFree(p.pixels);
  pictures_.clear();
  if (blackPixels_) linearFree(blackPixels_);
  if (depth_) vramFree(depth_);
  for (C3D_Tex* t : {&main_, &second_, &spare_[0], &spare_[1]}) if (t->data) C3D_TexDelete(t);
  blackPixels_ = nullptr;
  depth_ = nullptr;
}

// A unit that is on fetches its texture for every pixel, whether a stage reads it or not,
// and citro3d can only switch off unit 0. So the others get a small texture, in the same
// kind of memory as the one that is used: Azahar's software renderer (up to 2127.1.1)
// crashes when several of its threads look up both kinds at once.
void Screen::leaveUnits(int first, bool video) {
  for (int u = first; u < kTexUnits; u++) C3D_TexBind(u, u ? &spare_[video] : nullptr);
}

// ---- Rectangles ---------------------------------------------------------------

void Screen::rectangle(const Corner* c, int columns, int rows, const IntRect& on, const IntRect& part, float depth) {
  Mesh& m = mesh_;
  m.clear();
  m.serial++;
  m.stride = sizeof(Corner);
  m.pos = {true, PicaNum::F32, 4, 0, 1.0f};
  m.tex[0] = {true, PicaNum::F32, 2, 16, 1.0f};
  const int n = columns * rows;
  m.verts.resize(size_t(n) * sizeof(Corner));
  memcpy(m.verts.data(), c, m.verts.size());
  for (int r = 0; r + 1 < rows; r++) for (int k = 0; k + 1 < columns; k++) {
    const int q = r * columns + k;
    for (int i : {0, 1, columns, columns, 1, columns + 1}) m.indices.push_back(uint16_t(q + i));
  }
  DrawBatch& b = batch_;
  b.mesh = &m;
  b.sub = SubMesh();
  b.sub.vertexCount = uint32_t(n);
  b.sub.indexCount = uint32_t(m.indices.size());
  b.clipSpace = true;
  b.viewport = on;
  b.scissor = part;
  b.cull = Cull::None;
  b.depth = xdgx::DepthMap();
  b.depth.scale = 0;
  b.depth.offset = depth;
  b.tex[0] = TexUnit();
  b.tex[0].mode = TexUnit::Vertex;
  b.tex[0].row[0][0] = b.tex[0].row[1][1] = 1;
  gpu_.draw(b);
}

// One colour, one depth and the stencil back to 0, over a part of the current buffer.
void Screen::plain(const IntRect& part, const uint8_t color[4], uint8_t mask, bool depth, float z, bool mark) {
  if (part.empty() || (!mask && !depth && !mark)) return;
  xdgx::MatPass pass = {};
  pass.num_stages = 1;
  pass.stage[0].src_rgb[0] = pass.stage[0].src_a[0] = xdgx::PS_CONSTANT;
  memcpy(pass.stage[0].konst, color, 4);
  xdgx::PicaPixelState px = {};
  px.src_rgb = px.src_a = xdgx::PB_ONE;
  px.alpha_func = px.depth_func = xdgx::PT_ALWAYS;
  px.depth_test = px.depth_write = depth;
  px.write_mask = mask;
  px.stencil = mark ? xdgx::MST_WRITE_REF : xdgx::MST_OFF;
  xdgx::mat_c3d_draw_state(pass, px, 0);
  xdgx::mat_c3d_fog(nullptr, xdgx::GxFog{}, xdgx::FOG_NORMAL);
  leaveUnits(0, false);
  const Corner c[4] = {{-1, -1, -0.5f, 1, 0, 0}, {1, -1, -0.5f, 1, 0, 0}, {-1, 1, -0.5f, 1, 0, 0}, {1, 1, -0.5f, 1, 0, 0}};
  rectangle(c, 2, 2, {0, 0, kWidth, kHeight}, part, z);
}

// ---- A frame ------------------------------------------------------------------

void Screen::beginFrame(uint32_t frame) {
  frame_ = frame;
  mark_ = 0;
  for (C3D_Tex& t : dead_) C3D_TexDelete(&t);
  dead_.clear();
  drawOnMain();
  static const uint8_t none[4] = {0, 0, 0, 0};
  if (fresh_) plain({0, 0, kWidth, kHeight}, none, 15, true, 1.0f, true);
  else plain({0, 0, kShownWidth, kShownHeight}, none, 0, false, 1.0f, true);
  fresh_ = false;
  if (next_) clear(*next_);
  next_.reset();
}

void Screen::drawOnMain() { C3D_SetFrameBuf(&mainBuffer_); }

void Screen::drawOnSecond() { C3D_SetFrameBuf(&secondBuffer_); }

uint8_t Screen::freshMark() {
  if (mark_ == 255) {
    static const uint8_t none[4] = {0, 0, 0, 0};
    plain({0, 0, kShownWidth, kShownHeight}, none, 0, false, 1.0f, true);
    mark_ = 0;
  }
  return ++mark_;
}

void Screen::clear(const CopyOrder& o) {
  // The part that was copied, as a scissor on the turned picture.
  BpState bp;
  bp.reg[kBpScissorOffset] = 0;
  bp.reg[kBpScissorTL] = uint32_t(o.x) << 12 | uint32_t(o.y);
  bp.reg[kBpScissorBR] = uint32_t(o.x + o.w - 1) << 12 | uint32_t(o.y + o.h - 1);
  const uint8_t mask = uint8_t((o.clearColor ? 7 : 0) | (o.clearAlpha && o.hasAlpha ? 8 : 0));
  plain(scissorRect(bp, target_), o.color, mask, o.clearDepth, o.z, false);
}

// ---- Copies into textures -------------------------------------------------------

void Screen::drop(size_t i) {
  Copy& c = *copies_[i];
  if (c.lastFrame == frame_) dead_.push_back(c.tex);
  else C3D_TexDelete(&c.tex);
  copies_.erase(copies_.begin() + long(i));
}

// Frees the copy that was used longest ago, with those made from it. What this
// frame has used stays: its commands name the memory.
bool Screen::dropOldest() {
  size_t best = copies_.size();
  for (size_t i = 0; i < copies_.size(); i++)
    if (copies_[i]->lastFrame != frame_ && (best == copies_.size() || copies_[i]->lastFrame < copies_[best]->lastFrame)) best = i;
  if (best == copies_.size()) return false;
  const GpuTexture* gone = &copies_[best]->gpu;
  if (copies_[best]->of) { drop(best); return true; }
  for (size_t i = copies_.size(); i-- > 0;) if (copies_[i]->of == gone) { drop(i); if (i < best) best--; }
  if (onDrop) onDrop(copies_[best]->key);
  drop(best);
  stats.copiesDropped++;
  return true;
}

Screen::Copy* Screen::room(const void* key, int w, int h, int fromW, int fromH, uint8_t order, const GpuTexture* of) {
  for (size_t i = 0; i < copies_.size(); i++) {
    Copy& c = *copies_[i];
    if (c.key != key || c.order != order || c.of != of) continue;
    if (c.w == w && c.h == h && c.fromW == fromW && c.fromH == fromH) { c.lastFrame = frame_; return &c; }
    if (!of) for (size_t k = copies_.size(); k-- > 0;) if (copies_[k]->of == &c.gpu) { drop(k); if (k < i) i--; }
    drop(i);
    break;
  }
  const float kx = target_.dstW / target_.srcW, ky = target_.dstH / target_.srcH;
  const float sw = float(fromW) * kx, sh = float(fromH) * ky;
  const int uw = int(std::ceil(sw - 1e-3f)), uh = int(std::ceil(sh - 1e-3f));
  if (uw < 1 || uh < 1 || uw > 1024 || uh > 1024) return nullptr;
  auto c = std::make_unique<Copy>();
  const int tw = powerOfTwo(uw), th = powerOfTwo(uh);
  while (!C3D_TexInitVRAM(&c->tex, u16(tw), u16(th), GPU_RGBA8))
    if (!dropOldest()) { stats.videoMemoryFull++; return nullptr; }
  c->key = key;
  c->w = w; c->h = h; c->fromW = fromW; c->fromH = fromH;
  c->order = order;
  c->of = of;
  c->lastFrame = frame_;
  c->made = 0;
  c->buffer = {};
  C3D_FrameBufTex(&c->buffer, &c->tex, GPU_TEXFACE_2D, 0);
  // No depths are read or written here, but the chip is given an address all the same, and
  // 0 is none. citro3d sends one only if there is a buffer, so there is one, left alone by the mask.
  C3D_FrameBufDepth(&c->buffer, depth_, GPU_RB_DEPTH24_STENCIL8);
  c->buffer.depthMask = 0;
  c->gpu.format = PicaFormat::RGBA8;
  c->gpu.width = uint16_t(tw); c->gpu.height = uint16_t(th);
  c->gpu.scaleS = sw / float(tw); c->gpu.scaleT = sh / float(th);
  c->gpu.texels = c->tex.data;
  c->gpu.bytes = c->tex.size;
  copies_.push_back(std::move(c));
  return copies_.back().get();
}

namespace {

// The combiner stages that pick `rgb` and `alpha` out of texture 0.
void pickStages(uint8_t rgb, uint8_t alpha, xdgx::MatPass& p) {
  using namespace xdgx;
  static const uint8_t kRgb[5] = {PO_R, PO_G, PO_B, PO_A, PO_RGB}, kAlpha4[4] = {PA_R, PA_G, PA_B, PA_A};
  const bool greyRgb = rgb == kGrey, greyA = alpha == kGrey;
  p.num_stages = greyRgb || greyA ? 4 : 1;
  // Brightness as the copy unit makes it: 0.257 R + 0.504 G + 0.098 B + 16.
  static const uint8_t kShare[4] = {66, 128, 25, 16}, kFrom[3] = {PO_R, PO_G, PO_B}, kFromA[3] = {PA_R, PA_G, PA_B};
  for (int i = 0; i < p.num_stages; i++) {
    PicaStage& s = p.stage[i];
    memset(s.konst, kShare[i], 3);
    if (greyRgb) {
      if (i < 3) {
        s.src_rgb[0] = PS_TEX0; s.op_rgb[0] = kFrom[i];
        s.src_rgb[1] = PS_CONSTANT; s.src_rgb[2] = PS_PREVIOUS;
        s.func_rgb = i ? PF_MULTIPLY_ADD : PF_MODULATE;
      } else {
        s.src_rgb[0] = PS_PREVIOUS; s.src_rgb[1] = PS_CONSTANT; s.func_rgb = PF_ADD;
      }
    } else if (i == 0) {
      s.src_rgb[0] = rgb == kOne ? PS_CONSTANT : PS_TEX0;
      s.op_rgb[0] = rgb == kOne ? uint8_t(PO_RGB) : kRgb[rgb];
      if (rgb == kOne) memset(s.konst, 255, 3);
    } else {
      s.src_rgb[0] = PS_PREVIOUS;
    }
    s.konst[3] = kShare[i];
    if (greyA) {
      if (i < 3) {
        s.src_a[0] = PS_TEX0; s.op_a[0] = kFromA[i];
        s.src_a[1] = PS_CONSTANT; s.src_a[2] = PS_PREVIOUS;
        s.func_a = i ? PF_MULTIPLY_ADD : PF_MODULATE;
      } else {
        s.src_a[0] = PS_PREVIOUS; s.src_a[1] = PS_CONSTANT; s.func_a = PF_ADD;
      }
    } else if (i == 0) {
      s.src_a[0] = alpha == kOne ? PS_CONSTANT : PS_TEX0;
      s.op_a[0] = alpha == kOne ? uint8_t(PA_A) : kAlpha4[alpha];
      if (alpha == kOne) s.konst[3] = 255;
    } else {
      s.src_a[0] = PS_PREVIOUS;
    }
  }
}

void pixelState(const xdgx::MatPass& p, uint8_t mask) {
  xdgx::PicaPixelState px = {};
  px.src_rgb = px.src_a = xdgx::PB_ONE;
  px.alpha_func = px.depth_func = xdgx::PT_ALWAYS;
  px.write_mask = mask;
  px.stencil = xdgx::MST_OFF;
  xdgx::mat_c3d_draw_state(p, px, 0);
  xdgx::mat_c3d_fog(nullptr, xdgx::GxFog{}, xdgx::FOG_NORMAL);
}

}  // namespace

void Screen::bindPicture(const C3D_Tex& from, bool smooth) {
  C3D_Tex& keep = bound_;  // citro3d keeps a pointer to what was bound last
  keep = from;
  keep.param = GPU_TEXTURE_MODE(GPU_TEX_2D) | GPU_TEXTURE_WRAP_S(GPU_CLAMP_TO_EDGE) | GPU_TEXTURE_WRAP_T(GPU_CLAMP_TO_EDGE) |
               GPU_TEXTURE_MAG_FILTER(smooth ? GPU_LINEAR : GPU_NEAREST) | GPU_TEXTURE_MIN_FILTER(smooth ? GPU_LINEAR : GPU_NEAREST);
  C3D_TexBind(0, &keep);
  leaveUnits(1, true);
}

const GpuTexture* Screen::copyTexture(const CopyOrder& o, const void* key) {
  uint8_t rgb = kColor, alpha = kAlpha;
  bool known = !o.depth;
  switch (o.format) {
    case 0: case 1: rgb = alpha = o.grey ? kGrey : kRed; break;
    case 2: case 3: rgb = o.grey ? kGrey : kRed; break;
    case 4: alpha = kOne; break;
    case 5: case 6: break;
    case 7: rgb = kAlpha; break;
    case 8: rgb = alpha = kRed; break;
    case 9: rgb = alpha = kGreen; break;
    case 10: rgb = alpha = kBlue; break;
    default: known = false;
  }
  if (!o.hasAlpha && rgb == kAlpha) rgb = kOne;
  if (!o.hasAlpha && alpha == kAlpha) alpha = kOne;  // a frame buffer without alpha reads as opaque
  const int w = o.textureWidth(), h = o.textureHeight();
  Copy* c = known ? room(key, w, h, o.w, o.h, xd::tex::kPlainOrder, nullptr) : nullptr;
  if (!c) { stats.copiesRefused++; return nullptr; }

  const float kx = target_.dstW / target_.srcW, ky = target_.dstH / target_.srcH;
  // A copy at half the size has as many pixels here as there are in the picture, so
  // it takes them one by one, where the GameCube put four together.
  const float usedW = float(o.w) * kx, usedH = float(o.h) * ky;
  const float x0 = float(o.x) * kx, y0 = float(o.y) * ky;
  // Pixel for pixel where that is what it comes to; between pixels, smoothly.
  const bool exact = same(usedW, std::round(usedW)) && same(usedH, std::round(usedH)) && same(x0, std::round(x0)) && same(y0, std::round(y0));

  // Beyond the last pixel its colour goes on to the end of the texture, so that a
  // coordinate outside finds what the GameCube's texture unit finds there.
  const auto ends = [](float used, int whole, float at[3], float from[3]) {
    at[0] = from[0] = 0;
    if (used >= float(whole) - 1e-3f) { at[1] = from[1] = used; return 2; }
    at[1] = from[1] = used - 0.5f;
    at[2] = float(whole); from[2] = from[1];
    return 3;
  };
  float ax[3], fx[3], ay[3], fy[3];
  const int columns = ends(usedW, c->gpu.width, ax, fx), rows = ends(usedH, c->gpu.height, ay, fy);
  Corner k[9];
  for (int r = 0; r < rows; r++) for (int i = 0; i < columns; i++) {
    // Rows count from the picture's top here and in the copy; the screen lies turned.
    const float ex = float(o.x) + fx[i] / usedW * float(o.w), ey = float(o.y) + fy[r] / usedH * float(o.h);
    const float sx = target_.dstX + (ex - target_.srcX) * kx, sy = target_.dstY + (ey - target_.srcY) * ky;
    k[r * columns + i] = {2 * ax[i] / float(c->gpu.width) - 1, 2 * ay[r] / float(c->gpu.height) - 1, -0.5f, 1,
                          (float(target_.height) - sy) / float(kWidth), (float(target_.width) - sx) / float(kHeight)};
  }
  const IntRect all = {0, 0, c->gpu.width, c->gpu.height};
  if (tell) tell("copy", main_.data, c->tex.data, c->gpu.width, c->gpu.height);
  C3D_SetFrameBuf(&c->buffer);
  bindPicture(main_, !exact);
  xdgx::MatPass pass = {};
  pickStages(rgb, alpha, pass);
  pixelState(pass, 15);
  rectangle(k, columns, rows, all, all, 1.0f);
  drawOnMain();
  c->made = ++made_;
  stats.copies++;
  return &c->gpu;
}

const GpuTexture* Screen::reordered(const GpuTexture* copy, uint8_t order) {
  Copy* from = nullptr;
  for (auto& c : copies_) if (&c->gpu == copy) from = c.get();
  if (!from) return copy;
  Copy* c = room(from->key, from->w, from->h, from->fromW, from->fromH, order, copy);
  if (!c) return nullptr;
  from->lastFrame = frame_;
  if (c->made > from->made) return &c->gpu;
  static const Corner k[4] = {{-1, -1, -0.5f, 1, 0, 0}, {1, -1, -0.5f, 1, 1, 0}, {-1, 1, -0.5f, 1, 0, 1}, {1, 1, -0.5f, 1, 1, 1}};
  const IntRect all = {0, 0, c->gpu.width, c->gpu.height};
  if (tell) tell("copy in another order", from->tex.data, c->tex.data, c->gpu.width, c->gpu.height);
  C3D_SetFrameBuf(&c->buffer);
  bindPicture(from->tex, false);
  // A combiner stage hands one channel to all three colours, so each takes a draw of its own.
  const uint8_t ch[4] = {uint8_t(order & 3), uint8_t(order >> 2 & 3), uint8_t(order >> 4 & 3), uint8_t(order >> 6)};
  const bool one = ch[0] == ch[1] && ch[1] == ch[2];
  for (int i = 0; i < (one ? 1 : 3); i++) {
    xdgx::MatPass pass = {};
    pickStages(ch[i], ch[3], pass);
    pixelState(pass, one ? 15 : uint8_t(1 << i | (i == 0 ? 8 : 0)));
    rectangle(k, 2, 2, all, all, 1.0f);
  }
  drawOnMain();
  c->made = ++made_;
  stats.reorders++;
  return &c->gpu;
}

bool Screen::useCopy(const GpuTexture* t) {
  for (auto& c : copies_) if (&c->gpu == t) { c->lastFrame = frame_; return true; }
  return false;
}

// ---- Pictures for the screen --------------------------------------------------------

bool Screen::sendPicture(const void* key) {
  Picture* p = nullptr;
  for (Picture& q : pictures_) if (q.key == key) p = &q;
  if (!p) {
    u8* mem = static_cast<u8*>(linearMemAlign(kPictureBytes, 0x80));
    if (!mem) return false;
    memset(mem, 0, kPictureBytes);
    GSPGPU_FlushDataCache(mem, kPictureBytes);
    pictures_.push_back({key, mem});
    p = &pictures_.back();
  }
  // First the drawing, then the way out of video memory: 240 of the 256 pixels of
  // each row, into rows without gaps.
  const u8* from = static_cast<const u8*>(main_.data) + kFirstRow;
  if (tell) tell("transfer", from, p->pixels, kShownWidth, kShownHeight);
  C3D_FrameSplit(GX_CMDLIST_FLUSH);
  C3D_SyncDisplayTransfer(reinterpret_cast<u32*>(const_cast<u8*>(from)), GX_BUFFER_DIM(kWidth, kShownHeight),
                          reinterpret_cast<u32*>(p->pixels), GX_BUFFER_DIM(kShownWidth, kShownHeight),
                          GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | kCropLines);
  stats.pictures++;
  return true;
}

void Screen::show(const void* key) {
  shown_ = key;
  present();
}

void Screen::black(bool on) {
  black_ = on;
  present();
}

void Screen::present() {
  const u8* pixels = blackPixels_;
  if (!black_) for (const Picture& p : pictures_) if (p.key == shown_) pixels = p.pixels;
  if (!pixels) return;
  if (tell) tell("show", pixels, pixels, kShownWidth, kShownHeight);
  swap_ ^= 1;
  // One picture for both eyes, from ordinary memory (bit 8), as libctru's gfx part sends them (bit 6).
  gspPresentBuffer(GFX_TOP, unsigned(swap_), pixels, pixels, u32(kShownWidth) * 3, u32(GSP_BGR8_OES) | 1u << 6 | 1u << 8);
}

}  // namespace xdr
