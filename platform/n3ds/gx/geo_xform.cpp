#include "geo_xform.h"

#include <cmath>

namespace xdgeo {

ScreenTarget ScreenTarget::topScreen(float efbW, float efbH, Fit fit) {
  ScreenTarget t;
  t.srcW = efbW;
  t.srcH = efbH;
  if (fit == Fit::Stretch) { t.dstX = 0; t.dstW = 400; }
  return t;
}

ScreenTarget ScreenTarget::texture(float x, float y, float w, float h, int texW, int texH) {
  ScreenTarget t;
  t.width = texW; t.height = texH; t.turned = false;
  t.srcX = x; t.srcY = y; t.srcW = w; t.srcH = h;
  t.dstX = 0; t.dstY = 0; t.dstW = float(texW); t.dstH = float(texH);
  return t;
}

void projectionMatrix(const XfState& xf, float m[4][4]) {
  float p[6];
  for (int i = 0; i < 6; i++) p[i] = xf.regF(kXfProjection + i);
  const bool ortho = xf.reg[kXfProjection + 6] & 1;
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m[r][c] = 0.0f;
  const int c = ortho ? 3 : 2;  // the second number sits in the w or the z column
  m[0][0] = p[0]; m[0][c] = p[1];
  m[1][1] = p[2]; m[1][c] = p[3];
  m[2][2] = p[4]; m[2][3] = p[5];
  if (ortho) m[3][3] = 1.0f; else m[3][2] = -1.0f;
}

namespace {

// Raster coordinates carry a bias; the scissor offset register takes it off.
void rasterOffset(const BpState& bp, float& x, float& y) {
  const uint32_t v = bp.reg[kBpScissorOffset];
  x = float((v & 0x3FF) * 2);
  y = float((v >> 10 & 0x3FF) * 2);
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

}  // namespace

ScreenMap screenMap(const XfState& xf, const BpState& bp, const ScreenTarget& t) {
  ScreenMap r;
  const float hw = xf.regF(kXfViewport), hh = xf.regF(kXfViewport + 1);  // half width, minus half height
  float ox, oy;
  rasterOffset(bp, ox, oy);
  const float cx = xf.regF(kXfViewport + 3) - ox, cy = xf.regF(kXfViewport + 4) - oy;
  if (hw == 0.0f || hh == 0.0f || t.srcW <= 0 || t.srcH <= 0) return r;
  const float kx = t.dstW / t.srcW, ky = t.dstH / t.srcH;
  r.pxPerEfbX = kx;
  r.pxPerEfbY = ky;

  // Screen pixel = centre + half * ndc, x from ndc x and y (down) from ndc y.
  const float sx0 = t.dstX + (cx - t.srcX) * kx, sxh = hw * kx;
  const float sy0 = t.dstY + (cy - t.srcY) * ky, syh = hh * ky;
  // Image pixel along both axes: i = c + h * ndc(axis). Image rows count from the bottom.
  float ic[2], ih[2];
  int axis[2], limit[2];
  if (t.turned) {
    ic[0] = float(t.height) - sy0; ih[0] = -syh; axis[0] = 1; limit[0] = t.height;
    ic[1] = float(t.width) - sx0;  ih[1] = -sxh; axis[1] = 0; limit[1] = t.width;
  } else {
    ic[0] = sx0;                   ih[0] = sxh;  axis[0] = 0; limit[0] = t.width;
    ic[1] = float(t.height) - sy0; ih[1] = -syh; axis[1] = 1; limit[1] = t.height;
  }
  int lo[2], hi[2];
  for (int a = 0; a < 2; a++) {
    const float h = std::fabs(ih[a]);
    // A hair of slack keeps 239.99999 and 240.00001 from adding a row.
    lo[a] = clampi(int(std::floor(ic[a] - h + 0.001f)), 0, limit[a]);
    hi[a] = clampi(int(std::ceil(ic[a] + h - 0.001f)), 0, limit[a]);
    if (hi[a] <= lo[a]) return r;
    const float vc = 0.5f * float(lo[a] + hi[a]), vh = 0.5f * float(hi[a] - lo[a]);
    r.m[a][axis[a]] = ih[a] / vh;
    r.m[a][2] = (ic[a] - vc) / vh;
  }
  r.viewport = {lo[0], lo[1], hi[0] - lo[0], hi[1] - lo[1]};
  r.visible = true;
  return r;
}

EfbRect efbScissor(const BpState& bp) {
  float ox, oy;
  rasterOffset(bp, ox, oy);
  const uint32_t tl = bp.reg[kBpScissorTL], br = bp.reg[kBpScissorBR];
  return {float(tl >> 12 & 0x7FF) - ox, float(tl & 0x7FF) - oy, float(br >> 12 & 0x7FF) + 1 - ox, float(br & 0x7FF) + 1 - oy};
}

IntRect scissorRect(const BpState& bp, const ScreenTarget& t) {
  const EfbRect e = efbScissor(bp);
  const float kx = t.dstW / t.srcW, ky = t.dstH / t.srcH;
  auto px = [&](float x) { return int(std::floor(t.dstX + (x - t.srcX) * kx + 0.5f)); };
  auto py = [&](float y) { return int(std::floor(t.dstY + (y - t.srcY) * ky + 0.5f)); };
  // The picture never leaves its frame, whatever the game's scissor says.
  const int fx0 = clampi(int(std::floor(t.dstX + 0.5f)), 0, t.width), fx1 = clampi(int(std::floor(t.dstX + t.dstW + 0.5f)), 0, t.width);
  const int fy0 = clampi(int(std::floor(t.dstY + 0.5f)), 0, t.height), fy1 = clampi(int(std::floor(t.dstY + t.dstH + 0.5f)), 0, t.height);
  const int sx0 = clampi(px(e.x0), fx0, fx1), sx1 = clampi(px(e.x1), fx0, fx1);
  const int sy0 = clampi(py(e.y0), fy0, fy1), sy1 = clampi(py(e.y1), fy0, fy1);
  if (sx1 <= sx0 || sy1 <= sy0) return {};
  if (t.turned) return {t.height - sy1, t.width - sx1, sy1 - sy0, sx1 - sx0};
  return {sx0, t.height - sy1, sx1 - sx0, sy1 - sy0};
}

Cull cullMode(const BpState& bp) {
  // Register value: 1 drops back faces, 2 front faces, 3 both. Back faces are
  // the counter-clockwise ones, which the PICA200 calls "front, ccw".
  const uint32_t c = bp.reg[kBpGenMode] >> 14 & 3;
  static const Cull kMap[4] = {Cull::None, Cull::FrontCcw, Cull::BackCcw, Cull::All};
  return kMap[c];
}

namespace {
bool orthographic(const XfState& xf) { return xf.reg[kXfProjection + 6] & 1; }
bool depthOn(const BpState& bp) { return bp.reg[kBpZMode] & 1; }                                       // off also means not written
bool depthWritten(const BpState& bp) { return (bp.reg[kBpZMode] & 0x11) == 0x11; }
bool depthCompared(const BpState& bp) { return depthOn(bp) && (bp.reg[kBpZMode] >> 1 & 7) != 7; }      // 7: always passes
bool close(float a, float b) { return std::fabs(a - b) <= 1e-5f * std::fabs(a); }
}  // namespace

bool DepthScene::wantsViewZ(const GpuState& st) const {
  return perspective_ && orthographic(st.xf) && (depthWritten(st.bp) || depthCompared(st.bp));
}

xdgx::DepthMap DepthScene::choose(const GpuState& st, float lo, float hi, bool& mixed) {
  constexpr float kFull = 1.0f / 16777216.0f;
  const float range = st.xf.regF(kXfViewport + 2) * kFull, farZ = st.xf.regF(kXfViewport + 5) * kFull;
  const float p4 = st.xf.regF(kXfProjection + 4), p5 = st.xf.regF(kXfProjection + 5);
  const bool ortho = orthographic(st.xf), compared = depthCompared(st.bp), written = depthWritten(st.bp);
  xdgx::DepthMap m;
  if (wantsViewZ(st)) {
    m = xdgx::depthMapOver(p4_, p5_, p4, p5, range, farZ, lo, hi);
    mixed = m.scale != 0;
  } else {
    m = xdgx::depthMap(p4, p5, ortho, range, farZ);
    if (m.wBuffer) mixed = compared && (flat_ || m.scale != 0 || (perspective_ && !(close(p4, p4_) && close(p5, p5_))));
  }
  if (!written) return m;
  const EfbRect r = efbScissor(st.bp);
  if (!perspective_ && !flat_) drawn_ = r;
  drawn_ = {std::fmin(drawn_.x0, r.x0), std::fmin(drawn_.y0, r.y0), std::fmax(drawn_.x1, r.x1), std::fmax(drawn_.y1, r.y1)};
  if (m.wBuffer) { perspective_ = true; p4_ = p4; p5_ = p5; }
  else if (!perspective_) flat_ = true;
  return m;
}

void DepthScene::copied(const BpState& bp) {
  if (!(bp.reg[kBpCopy] >> 11 & 1) || !(bp.reg[kBpZMode] >> 4 & 1)) return;  // no clear, or not of depth
  const uint32_t at = bp.reg[kBpCopySource], size = bp.reg[kBpCopySize];
  const float x = float(at & 0x3FF), y = float(at >> 10 & 0x3FF);
  const float x1 = x + float(size & 0x3FF) + 1, y1 = y + float(size >> 10 & 0x3FF) + 1;
  // The scissor may hang over the EFB's edge; nothing is drawn out there.
  if (x <= std::fmax(drawn_.x0, 0.0f) && y <= std::fmax(drawn_.y0, 0.0f) && x1 >= std::fmin(drawn_.x1, 640.0f) && y1 >= std::fmin(drawn_.y1, 528.0f)) forget();
}

TexGenInfo TexGenInfo::from(const XfState& xf, int coord) {
  TexGenInfo g;
  const uint32_t v = xf.reg[kXfTexGen0 + coord], p = xf.reg[kXfPostTex0 + coord];
  g.stq = v >> 1 & 1;
  g.fullInput = v >> 2 & 1;
  g.kind = Kind(v >> 4 & 3);
  const uint32_t s = v >> 7 & 31;
  if (s == 0) g.src = Geom;
  else if (s == 1) g.src = Normal;
  else if (s >= 5 && s <= 12) { g.src = Tex; g.texSrc = uint8_t(s - 5); }
  else g.src = Other;
  g.embossSrc = v >> 12 & 7;
  g.embossLight = v >> 15 & 7;
  g.post = xf.reg[kXfDualTex] & 1;
  g.postRow = p & 0x3F;
  g.normalize = p >> 8 & 1;
  return g;
}

void eyePosition(const XfState& xf, uint32_t row, const float p[3], float out[3]) {
  for (int i = 0; i < 3; i++) {
    const float* m = xf.pos[(row + uint32_t(i)) & 63];
    out[i] = m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3];
  }
}

void texCoord(const XfState& xf, const TexGenInfo& g, uint32_t texRow, const CpuVertex& v, float out[3]) {
  if (g.kind == TexGenInfo::Color0 || g.kind == TexGenInfo::Color1) {
    const uint8_t* c = v.clr[g.kind == TexGenInfo::Color1];
    out[0] = c[0] / 255.0f; out[1] = c[1] / 255.0f; out[2] = 1.0f;
    return;
  }
  if (g.kind == TexGenInfo::Emboss) {
    // The light-dependent shift is left out; callers say so in their notes.
    TexGenInfo s = TexGenInfo::from(xf, g.embossSrc);
    if (s.kind == TexGenInfo::Emboss) { out[0] = out[1] = 0; out[2] = 1; return; }
    texCoord(xf, s, xf.texRow(g.embossSrc), v, out);
    return;
  }
  float in[4] = {0, 0, 1, 1};
  if (g.src == TexGenInfo::Geom || g.src == TexGenInfo::Normal) {
    const float* s = g.src == TexGenInfo::Geom ? v.pos : v.nrm;
    in[0] = s[0]; in[1] = s[1]; in[2] = g.fullInput ? s[2] : 1.0f;
  } else if (g.src == TexGenInfo::Tex) {
    in[0] = v.tex[g.texSrc][0]; in[1] = v.tex[g.texSrc][1];
  }
  float r[4] = {0, 0, 1, 1};
  for (int i = 0; i < (g.stq ? 3 : 2); i++) {
    const float* m = xf.pos[(texRow + uint32_t(i)) & 63];
    r[i] = m[0] * in[0] + m[1] * in[1] + m[2] * in[2] + m[3] * in[3];
  }
  if (g.post) {
    if (g.normalize) {
      const float l = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
      if (l > 0) for (int i = 0; i < 3; i++) r[i] /= l;
    }
    for (int i = 0; i < 3; i++) {
      const float* m = xf.post[(g.postRow + uint32_t(i)) & 63];
      out[i] = m[0] * r[0] + m[1] * r[1] + m[2] * r[2] + m[3];
    }
  } else {
    for (int i = 0; i < 3; i++) out[i] = r[i];
  }
}

}  // namespace xdgeo
