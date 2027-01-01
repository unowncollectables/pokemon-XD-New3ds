// Made-up scenes for the picture tests, painted twice from one description: as the
// command stream the game's code would send, and by a plain software GameCube that
// says what should come out.
//
// The software side works at the middle of each of the 3DS's pixels, in double
// precision, and shares nothing with the port but the three pieces that other tests
// hold against the game's own code or a second source: the lighting sum
// (mat_light_eval), the fog curve (mat_fog_amount) and the texture decoder.
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#include "gen_images.h"
#include "gx_ref.h"
#include "mat_light.h"
#include "mat_regs.h"
#include "mat_sim.h"
#include "tex_gx_decode.h"

namespace painter {

using ref::Bytes;
using xd::tex::Bitmap;
using xd::tex::GxFormat;
using xd::tex::Rgba;

// Off: every texture unsmoothed, to compare with a 3DS emulator that doesn't smooth them either.
inline bool smoothing = true;

constexpr int kW = 320, kH = 240;  // the picture on the 3DS; each pixel stands for 2 by 2 of the game's

struct Texture {
  const uint8_t* at = nullptr;     // in the game's memory
  int w = 0, h = 0;
  GxFormat format = GxFormat::RGBA8;
  const uint8_t* tlut = nullptr;   // loaded before the draw
  xd::tex::GxTlutFormat tlutFormat = xd::tex::GxTlutFormat::RGB5A3;
  uint32_t entries = 0;
  int wrapS = 0, wrapT = 0;        // clamp, repeat, mirror
  bool smooth = true;
  Bitmap seen;                     // what the texture unit makes of it; for a copy its own size
};

struct Look {
  MatGxState tev;
  xdgx::GxPixelState px;
  xdgx::GxLighting light;
  int channels = 1;
  xdgx::GxFog fog;
  const Texture* map[8] = {};
  int cull = 0;                    // as the register has it: 1 leaves out the backs, 2 the fronts
  Look() {
    memset(static_cast<void*>(&tev), 0, sizeof tev);
    memset(static_cast<void*>(&px), 0, sizeof px);
    memset(static_cast<void*>(&light), 0, sizeof light);
    memset(static_cast<void*>(&fog), 0, sizeof fog);
    for (auto& t : tev.swap) for (int i = 0; i < 4; i++) t[i] = uint8_t(i);
    px.color_update = px.alpha_update = true;
    px.ac0 = px.ac1 = xdgx::GC_ALWAYS;
    px.z_test = px.z_write = true;
    px.z_func = xdgx::GC_LEQUAL;
    for (int i = 0; i < 2; i++) { light.color[i].mat_vertex = light.alpha[i].mat_vertex = true; light.color[i].attn = light.alpha[i].attn = xdgx::GA_NONE; }
  }
  // Stages in the short form of xd_setups.h.
  Look& stages(const char* text);
};

struct Corner { double pos[3], nrm[3]; uint8_t clr[4]; double tex[2][2]; };
struct Shape {
  std::vector<Corner> corners;
  std::vector<uint16_t> triangles;
  bool listed = false;             // sent as a display list with arrays
  std::vector<uint8_t> list;       // both of these in the game's memory if listed
  const uint8_t* listAt = nullptr;
  const uint8_t* arraysAt = nullptr;
};

inline Shape quad(double w, double h, double repeat = 1, const uint8_t* color = nullptr) {
  Shape s;
  static const uint8_t white[4] = {255, 255, 255, 255};
  if (!color) color = white;
  for (int i = 0; i < 4; i++) {
    const double x = i & 1, y = i >> 1;
    Corner c = {{(x - 0.5) * w, (0.5 - y) * h, 0}, {0, 0, 1}, {}, {{x * repeat, y * repeat}, {x, y}}};
    memcpy(c.clr, color, 4);
    s.corners.push_back(c);
  }
  s.triangles = {0, 1, 2, 2, 1, 3};
  return s;
}
// Seen from outside its triangles run clockwise, as the GameCube wants its fronts.
inline Shape ball(double radius, int around, int down) {
  Shape s;
  for (int j = 0; j <= down; j++) for (int i = 0; i <= around; i++) {
    const double u = double(i) / around, v = double(j) / down, a = u * 2 * M_PI, b = v * M_PI;
    const double n[3] = {std::sin(b) * std::sin(a), std::cos(b), std::sin(b) * std::cos(a)};
    s.corners.push_back({{n[0] * radius, n[1] * radius, n[2] * radius}, {n[0], n[1], n[2]}, {uint8_t(150 + 100 * v), uint8_t(255 - 90 * u), 220, 255}, {{u * 4, v * 2}, {u, v}}});
  }
  for (int j = 0; j < down; j++) for (int i = 0; i < around; i++) {
    const uint16_t a = uint16_t(j * (around + 1) + i), b = uint16_t(a + around + 1);
    if (j) for (int k : {int(a), a + 1, int(b)}) s.triangles.push_back(uint16_t(k));
    if (j + 1 < down) for (int k : {a + 1, b + 1, int(b)}) s.triangles.push_back(uint16_t(k));
  }
  return s;
}

inline Look& Look::stages(const char* text) {
  for (const char* p = text; *p;) {
    if (*p == ' ') { p++; continue; }
    MatGxStage& g = tev.stage[tev.num_stages++];
    static const char kC[] = "pPxXyYzZtTrR1hk0", kA[] = "pxyztrk0";
    for (int i = 0; i < 4; i++) { g.c.in[i] = uint8_t(strchr(kC, p[i]) - kC); g.a.in[i] = uint8_t(strchr(kA, p[5 + i]) - kA); }
    g.c.clamp = g.a.clamp = 1;
    g.chan = MGX_CHAN_COLOR0A0;
    g.kcsel = 0x0C; g.kasel = 0x1C;  // constant 0
    p += 9;
    g.map = g.coord = 0xFF;
    for (; *p && *p != ' '; p++) {
      if (*p >= '0' && *p <= '7') { g.map = uint8_t(*p - '0'); g.coord = g.map; }
      else if (*p == '\'') g.coord = uint8_t(p[1] - '0'), p++;    // another coordinate than the map's number
      else if (*p == '-') g.c.op = g.a.op = MGX_OP_SUB;
      else if (*p == '+') g.c.scale = MGX_SCALE_2;
      else if (*p == 's') g.chan = MGX_CHAN_COLOR1A1;
      else if (*p == 'A') g.tex_swap = 1;                         // the second channel order
    }
  }
  return *this;
}

class Painter {
 public:
  Bytes out;                           // the commands so far
  ref::Xform view;                     // what the next draw goes through
  std::vector<Rgba> color = std::vector<Rgba>(size_t(kW * kH), Rgba{0, 0, 0, 0});
  std::vector<double> depth = std::vector<double>(size_t(kW * kH), 1.0);
  std::vector<bool> unsure = std::vector<bool>(size_t(kW * kH));  // may go either way
  int tag = -1;                        // of the draws from here on, kept with each pixel they color
  std::vector<int> owner = std::vector<int>(size_t(kW * kH), -1);

  Painter() {
    view.numGens = 2;
    for (int i = 0; i < 2; i++) { view.gen[i].src = 5 + i; view.gen[i].post = 61; }
    for (int i = 0; i < 3; i++) { view.post[61 + i][i] = 1; view.pos[60 + i][i] = 1; }
    for (int& r : view.texRow) r = 60;
    flat();
  }
  void perspective(double fovY, double aspect, double n, double f) {
    const double c = 1 / std::tan(fovY / 2);
    view.ortho = false;
    view.p[0] = c / aspect; view.p[1] = 0; view.p[2] = c; view.p[3] = 0;
    view.p[4] = -n / (f - n); view.p[5] = -f * n / (f - n);
  }
  // The game's pixels, y down.
  void flat() {
    view.ortho = true;
    view.p[0] = 2 / 640.0; view.p[1] = -1; view.p[2] = -2 / 480.0; view.p[3] = 1;
    view.p[4] = -1 / 100.0; view.p[5] = -1;
    place(0, 0, 0);
  }
  void place(double x, double y, double z, double turnY = 0, double turnX = 0, double scale = 1) {
    const double c = std::cos(turnY), s = std::sin(turnY), d = std::cos(turnX), e = std::sin(turnX);
    const double r[3][3] = {{c, s * e, s * d}, {0, d, -e}, {-s, c * e, c * d}};
    const double at[3] = {x, y, z};
    for (int i = 0; i < 3; i++) {
      for (int k = 0; k < 3; k++) { view.pos[i][k] = r[i][k] * scale; view.nrm[i][k] = r[i][k]; }
      view.pos[i][3] = at[i];
    }
  }

  void draw(const Shape& s, const Look& k) {
    write(s, k);
    paint(s, k);
  }

  void loadPalette(const Texture& t, int slot) {
    out.bp(0x64, uint32_t(uintptr_t(t.tlut)) >> 5);
    out.bp(0x65, uint32_t(512 + slot * 16) | (t.entries + 15) / 16 << 10);
  }

  // GXCopyTex and GXCopyDisp, with the clear that goes with them.
  struct Copy { int x, y, w, h; bool half, clear; int format; bool toScreen; const uint8_t* to; uint8_t color[4]; };
  void copy(const Copy& c, Texture* t = nullptr) {
    out.bp(0x4F, uint32_t(c.color[3]) << 8 | c.color[0]);
    out.bp(0x50, uint32_t(c.color[1]) << 8 | c.color[2]);
    out.bp(0x51, 0xFFFFFF);
    out.bp(0x40, 1 | 3 << 1 | 1 << 4);
    out.bp(0x41, 1 << 3 | 1 << 4);
    out.bp(0x49, uint32_t(c.x) | uint32_t(c.y) << 10);
    out.bp(0x4A, uint32_t(c.w - 1) | uint32_t(c.h - 1) << 10);
    out.bp(0x4B, uint32_t(uintptr_t(c.to)) >> 5);
    out.bp(0x52, uint32_t(c.format & 7) << 4 | uint32_t(c.format >> 3) << 3 | uint32_t(c.half) << 9 | uint32_t(c.clear) << 11 | uint32_t(c.toScreen) << 14 | (c.format <= 3 && !c.toScreen ? 1u << 15 : 0));
    const int x0 = c.x / 2, y0 = c.y / 2, w = c.w / 2, h = c.h / 2;
    if (t) {
      t->at = c.to;
      t->w = c.half ? c.w / 2 : c.w;
      t->h = c.half ? c.h / 2 : c.h;
      t->format = c.format == 4 ? GxFormat::RGB565 : c.format == 6 ? GxFormat::RGBA8 : c.format == 5 ? GxFormat::RGB5A3 : c.format == 0 ? GxFormat::I4 : GxFormat::I8;
      t->seen.w = uint32_t(w); t->seen.h = uint32_t(h);
      t->seen.px.assign(size_t(w * h), Rgba{});
      for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        Rgba p = color[size_t((y0 + y) * kW + x0 + x)];
        if (c.format <= 3) { const uint8_t g = uint8_t(16 + 0.257 * p.r + 0.504 * p.g + 0.098 * p.b + 0.5); p = {g, g, g, g}; }
        else p.a = 255;  // this frame buffer has none
        t->seen.at(uint32_t(x), uint32_t(y)) = p;
      }
    }
    if (c.clear) for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) {
      color[size_t(y * kW + x)] = {c.color[0], c.color[1], c.color[2], c.color[3]};
      depth[size_t(y * kW + x)] = 1;
      if (c.toScreen) unsure[size_t(y * kW + x)] = false;
    }
  }

  // ---- The registers of a look, as the graphics library writes them.
  static void tev(Bytes& s, const MatGxState& g, int maps, int channels, int cull, int coords) {
    (void)maps;
    s.bp(0x00, uint32_t(coords) | uint32_t(channels) << 4 | uint32_t(g.num_stages - 1) << 10 | uint32_t(cull) << 14);
    for (int i = 0; i < g.num_stages; i += 2) {
      uint32_t v = 0;
      for (int k = 0; k < 2; k++) {
        uint32_t o = 7u << 7;
        if (i + k < g.num_stages) {
          const MatGxStage& t = g.stage[i + k];
          o = (t.chan == MGX_CHAN_COLOR0A0 ? 0u : t.chan == MGX_CHAN_COLOR1A1 ? 1u : 7u) << 7;
          if (t.map != 0xFF) o |= t.map | uint32_t(t.coord) << 3 | 1u << 6;
        }
        v |= o << 12 * k;
      }
      s.bp(uint32_t(0x28 + i / 2), v);
    }
    for (int i = 0; i < 8; i++) {
      uint32_t v = uint32_t(g.swap[i / 2][i & 1 ? 2 : 0]) | uint32_t(g.swap[i / 2][i & 1 ? 3 : 1]) << 2;
      for (int k = 0; k < 2; k++) if (2 * i + k < g.num_stages) v |= uint32_t(g.stage[2 * i + k].kcsel) << (4 + 10 * k) | uint32_t(g.stage[2 * i + k].kasel) << (9 + 10 * k);
      s.bp(uint32_t(0xF6 + i), v);
    }
    const auto half = [](const MatGxHalf& h) {
      return h.op >= 8 ? 3u << 16 | uint32_t(h.op & 1) << 18 | uint32_t(h.op - 8) / 2 << 20 | uint32_t(h.clamp) << 19 | uint32_t(h.out) << 22
                       : uint32_t(h.bias) << 16 | uint32_t(h.op) << 18 | uint32_t(h.clamp) << 19 | uint32_t(h.scale) << 20 | uint32_t(h.out) << 22;
    };
    for (int i = 0; i < g.num_stages; i++) {
      const MatGxStage& t = g.stage[i];
      uint32_t c = half(t.c), a = half(t.a) | t.ras_swap | uint32_t(t.tex_swap) << 2;
      for (int k = 0; k < 4; k++) { c |= uint32_t(t.c.in[k]) << (12 - 4 * k); a |= uint32_t(t.a.in[k]) << (13 - 3 * k); }
      s.bp(uint32_t(0xC0 + 2 * i), c);
      s.bp(uint32_t(0xC1 + 2 * i), a);
    }
    for (uint32_t t = 0; t < 4; t++) {
      const auto n = [](int v) { return uint32_t(v) & 0x7FF; };
      s.bp(0xE0 + 2 * t, n(g.reg[t][0]) | n(g.reg[t][3]) << 12);
      s.bp(0xE1 + 2 * t, n(g.reg[t][2]) | n(g.reg[t][1]) << 12);
      s.bp(0xE0 + 2 * t, g.kcolor[t][0] | uint32_t(g.kcolor[t][3]) << 12 | 1u << 23);
      s.bp(0xE1 + 2 * t, g.kcolor[t][2] | uint32_t(g.kcolor[t][1]) << 12 | 1u << 23);
    }
  }
  static void pixel(Bytes& s, const xdgx::GxPixelState& p) {
    s.bp(0x40, uint32_t(p.z_test) | uint32_t(p.z_func) << 1 | uint32_t(p.z_write) << 4);
    s.bp(0x41, uint32_t(p.blend_type == xdgx::GBT_BLEND) | uint32_t(p.blend_type == xdgx::GBT_LOGIC) << 1 | uint32_t(p.color_update) << 3 | uint32_t(p.alpha_update) << 4 |
               uint32_t(p.dst) << 5 | uint32_t(p.src) << 8 | uint32_t(p.blend_type == xdgx::GBT_SUBTRACT) << 11 | uint32_t(p.logic_op) << 12);
    s.bp(0x42, p.dst_alpha | uint32_t(p.dst_alpha_on) << 8);
    s.bp(0x43, uint32_t(p.target_has_alpha) | uint32_t(p.z_before_tex) << 6);
    s.bp(0xF3, p.ref0 | uint32_t(p.ref1) << 8 | uint32_t(p.ac0) << 16 | uint32_t(p.ac1) << 19 | uint32_t(p.ac_op) << 22);
  }
  static void lights(Bytes& s, const xdgx::GxLighting& g, int channels) {
    const auto word = [](const float c[4]) { uint32_t v = 0; for (int i = 0; i < 4; i++) v = v << 8 | uint32_t(std::lround(c[i] * 255)); return v; };
    for (uint32_t i = 0; i < 8; i++) {
      const xdgx::GxLight& l = g.light[i];
      s.xfu(0x603 + 16 * i, word(l.color));
      s.xfv(0x604 + 16 * i, l.cosatt, 3); s.xfv(0x607 + 16 * i, l.distatt, 3);
      s.xfv(0x60A + 16 * i, l.pos, 3); s.xfv(0x60D + 16 * i, l.dir, 3);
    }
    s.xfu(0x1009, uint32_t(channels));
    for (uint32_t i = 0; i < 2; i++) {
      s.xfu(0x100A + i, word(g.amb[i]));
      s.xfu(0x100C + i, word(g.mat[i]));
      for (uint32_t a = 0; a < 2; a++) {
        const xdgx::GxChanCtrl& c = a ? g.alpha[i] : g.color[i];
        s.xfu(0x100E + i + 2 * a, uint32_t(c.mat_vertex) | uint32_t(c.lit) << 1 | uint32_t(c.lights & 15) << 2 | uint32_t(c.amb_vertex) << 6 | uint32_t(c.diffuse) << 7 |
                                  uint32_t(c.attn != xdgx::GA_NONE) << 9 | uint32_t(c.attn == xdgx::GA_SPOT) << 10 | uint32_t(c.lights >> 4) << 11);
      }
    }
  }
  static uint32_t cutFloat(float f) { uint32_t b; memcpy(&b, &f, 4); return (b >> 12 & 0x7FF) | (b >> 23 & 255) << 11 | (b >> 31) << 19; }
  void fog(Bytes& s, const xdgx::GxFog& f) const {
    const uint32_t kind = f.type & 7;
    if (!kind) { s.bp(0xF1, 0); return; }
    const double span = double(f.end) - double(f.start);
    double a = view.ortho ? 1 / -view.p[4] / span : std::fabs(view.p[5]) / span;
    const double near = view.ortho ? (view.p[5] + 1) / view.p[4] : 0;
    uint32_t shift = 0;
    if (!view.ortho) while (a > 1) { a /= 2; shift++; }
    s.bp(0xEE, cutFloat(float(a)));
    s.bp(0xEF, 0x7FFFFF);
    s.bp(0xF0, shift);
    s.bp(0xF1, cutFloat(float((double(f.start) - near) / span)) | uint32_t(view.ortho) << 20 | kind << 21);
    s.bp(0xF2, uint32_t(f.color[0]) << 16 | uint32_t(f.color[1]) << 8 | f.color[2]);
  }
  static void texture(Bytes& s, int map, const Texture& t) {
    const uint32_t m = uint32_t(map & 3) + (map > 3 ? 0x20u : 0u);
    s.bp(0x80 + m, uint32_t(t.wrapS) | uint32_t(t.wrapT) << 2 | uint32_t(t.smooth) << 4 | (t.smooth ? 4u : 0u) << 5);
    s.bp(0x84 + m, 0);
    s.bp(0x88 + m, uint32_t(t.w - 1) | uint32_t(t.h - 1) << 10 | uint32_t(t.format) << 20);
    s.bp(0x94 + m, uint32_t(uintptr_t(t.at)) >> 5);
    if (t.tlut) s.bp(0x98 + m, uint32_t(512 + map * 16) | uint32_t(t.tlutFormat) << 10);
  }

  static void corner(Bytes& s, const Corner& c) {
    for (double v : c.pos) s.f32(float(v));
    for (double v : c.nrm) s.f32(float(v));
    for (uint8_t v : c.clr) s.u8(v);
    for (auto& t : c.tex) for (double v : t) s.f32(float(v));
  }
  static constexpr uint32_t kStride = 44;
  // A display list of a shape and the array it takes its corners from.
  static void makeList(Shape& s, Bytes& arrays, Bytes& list) {
    for (const Corner& c : s.corners) corner(arrays, c);
    list.u8(0x91);  // the second vertex format
    list.u16(uint32_t(s.triangles.size()));
    for (uint16_t i : s.triangles) for (int a = 0; a < 5; a++) list.u16(i);
    while (list.b.size() & 31) list.u8(0);
    s.listed = true;
  }

 private:
  void write(const Shape& s, const Look& k) {
    for (int m = 0; m < 8; m++) if (k.map[m]) { if (k.map[m]->tlut) loadPalette(*k.map[m], m); texture(out, m, *k.map[m]); }
    view.registers(out);
    tev(out, k.tev, 8, k.channels, k.cull, view.numGens);
    pixel(out, k.px);
    lights(out, k.light, k.channels);
    fog(out, k.fog);
    out.bp(0x20, 342u << 12 | 342u); out.bp(0x21, (342u + 639) << 12 | (342u + 479)); out.bp(0x59, 171u << 10 | 171u);
    const uint32_t how = s.listed ? 3 : 1, vat = s.listed ? 1 : 0;
    out.cp(0x50, how << 9 | how << 11 | how << 13);
    out.cp(0x60, how | how << 2);
    out.cp(0x70 + vat, 1 | 4u << 1 | 4u << 10 | 1u << 13 | 5u << 14 | 1u << 21 | 4u << 22 | 1u << 30);
    out.cp(0x80 + vat, 1 | 4u << 1 | 1u << 31);
    out.cp(0x90 + vat, 0);
    if (s.listed) {
      static const uint32_t at[5] = {0, 12, 24, 28, 36}, slot[5] = {0, 1, 2, 4, 5};
      for (int a = 0; a < 5; a++) { out.cp(0xA0 + slot[a], uint32_t(uintptr_t(s.arraysAt)) + at[a]); out.cp(0xB0 + slot[a], kStride); }
      out.u8(0x40); out.u32(uint32_t(uintptr_t(s.listAt))); out.u32(uint32_t(s.list.size()));
      return;
    }
    out.u8(0x90);
    out.u16(uint32_t(s.triangles.size()));
    for (uint16_t i : s.triangles) corner(out, s.corners[i]);
  }

  struct Seen { double clip[4], tex[2][3], chan[2][4]; };
  static Rgba sample(const Texture& t, double s, double v) {
    const auto wrap = [](int i, int n, int mode) {
      if (mode == 0) return std::clamp(i, 0, n - 1);
      if (mode == 1) return ((i % n) + n) % n;
      const int m = ((i % (2 * n)) + 2 * n) % (2 * n);
      return m < n ? m : 2 * n - 1 - m;
    };
    const int w = int(t.seen.w), h = int(t.seen.h);
    const auto at = [&](int x, int y) { return t.seen.at(uint32_t(wrap(x, w, t.wrapS)), uint32_t(wrap(y, h, t.wrapT))); };
    if (!t.smooth || !smoothing) return at(int(std::floor(s * w)), int(std::floor(v * h)));
    const double x = s * w - 0.5, y = v * h - 0.5;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    double o[4] = {};
    for (int q = 0; q < 4; q++) {
      const Rgba p = at(x0 + (q & 1), y0 + (q >> 1));
      const double part = (q & 1 ? x - x0 : 1 - (x - x0)) * (q >> 1 ? y - y0 : 1 - (y - y0));
      o[0] += part * p.r; o[1] += part * p.g; o[2] += part * p.b; o[3] += part * p.a;
    }
    return {uint8_t(std::lround(o[0])), uint8_t(std::lround(o[1])), uint8_t(std::lround(o[2])), uint8_t(std::lround(o[3]))};
  }

  void paint(const Shape& s, const Look& k) {
    std::vector<Seen> v;
    for (const Corner& c : s.corners) {
      Seen o;
      double eye[3], n[3], len = 0;
      view.eye(0, c.pos, eye);
      view.clip(eye, o.clip);
      for (int i = 0; i < 3; i++) { n[i] = view.nrm[i][0] * c.nrm[0] + view.nrm[i][1] * c.nrm[1] + view.nrm[i][2] * c.nrm[2]; len += n[i] * n[i]; }
      const float e[3] = {float(eye[0]), float(eye[1]), float(eye[2])};
      float nn[3];
      for (int i = 0; i < 3; i++) nn[i] = float(n[i] / std::sqrt(len));
      uint8_t vtx[2][4] = {{c.clr[0], c.clr[1], c.clr[2], c.clr[3]}, {}}, lit[2][4];
      xdgx::mat_light_eval(k.light, e, nn, vtx, lit);
      for (int i = 0; i < 2; i++) for (int q = 0; q < 4; q++) o.chan[i][q] = lit[i][q];
      ref::Vertex r;
      for (int i = 0; i < 3; i++) { r.pos[i] = c.pos[i]; r.nrm[i] = c.nrm[i]; }
      for (int i = 0; i < 2; i++) for (int q = 0; q < 2; q++) r.tex[i][q] = c.tex[i][q];
      for (int i = 0; i < 2; i++) view.tex(i, r, false, o.tex[i]);
      v.push_back(o);
    }
    for (size_t t = 0; t + 2 < s.triangles.size(); t += 3) triangle(v[s.triangles[t]], v[s.triangles[t + 1]], v[s.triangles[t + 2]], k);
  }

  // The plane way: the shares of the three corners at a direction of view, from
  // the inverse of their (x, y, w). It needs no clipping at the camera.
  void triangle(const Seen& a, const Seen& b, const Seen& c, const Look& k) {
    const Seen* q[3] = {&a, &b, &c};
    double m[3][3], inv[3][3];
    for (int i = 0; i < 3; i++) { m[0][i] = q[i]->clip[0]; m[1][i] = q[i]->clip[1]; m[2][i] = q[i]->clip[3]; }
    const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (std::fabs(det) < 1e-12) return;
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
      const int i1 = (i + 1) % 3, i2 = (i + 2) % 3, j1 = (j + 1) % 3, j2 = (j + 2) % 3;
      inv[j][i] = (m[i1][j1] * m[i2][j2] - m[i1][j2] * m[i2][j1]) / det;
    }
    // Clockwise on the screen is a front.
    if (k.cull == 1 && det > 0) return;
    if (k.cull == 2 && det < 0) return;
    int x0 = 0, x1 = kW, y0 = 0, y1 = kH;
    if (a.clip[3] > 0 && b.clip[3] > 0 && c.clip[3] > 0) {  // else it may be anywhere
      double lo[2] = {1e9, 1e9}, hi[2] = {-1e9, -1e9};
      for (const Seen* s : q) for (int i = 0; i < 2; i++) { const double v = s->clip[i] / s->clip[3]; lo[i] = std::min(lo[i], v); hi[i] = std::max(hi[i], v); }
      x0 = std::max(0, int(std::clamp((view.vx + view.vw * (lo[0] + 1) / 2) / 2, 0.0, double(kW))) - 1);
      x1 = std::min(kW, int(std::clamp((view.vx + view.vw * (hi[0] + 1) / 2) / 2, 0.0, double(kW))) + 2);
      y0 = std::max(0, int(std::clamp((view.vy + view.vh * (1 - hi[1]) / 2) / 2, 0.0, double(kH))) - 1);
      y1 = std::min(kH, int(std::clamp((view.vy + view.vh * (1 - lo[1]) / 2) / 2, 0.0, double(kH))) + 2);
    }
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
      // Ever so little beside the middle, so that no pixel lies right on an edge.
      const double nx = (2.0 * x + 1.00001 - view.vx) / view.vw * 2 - 1, ny = 1 - (2.0 * y + 1.00002 - view.vy) / view.vh * 2;
      double l[3], sum = 0;
      bool in = std::fabs(nx) <= 1 && std::fabs(ny) <= 1;  // the sides of the view cut everything off
      for (int i = 0; i < 3 && in; i++) { l[i] = inv[i][0] * nx + inv[i][1] * ny + inv[i][2]; in = l[i] > 0; sum += l[i]; }
      if (!in || sum <= 0) continue;
      const double w = 1 / sum;
      double cz = 0;
      for (int i = 0; i < 3; i++) cz += l[i] * q[i]->clip[2];
      if (cz > 0 || cz < -1) continue;
      pixel(x, y, w, view.zf + (view.zf - view.zn) * cz, q, l, k);
    }
  }

  void pixel(int x, int y, double w, double z, const Seen* const q[3], const double l[3], const Look& k) {
    matsim::Inputs in;
    memset(&in, 0, sizeof in);
    const auto at = [&](auto pick) { double v = 0; for (int i = 0; i < 3; i++) v += l[i] * w * pick(*q[i]); return v; };
    for (int c = 0; c < 2; c++) for (int n = 0; n < 4; n++) in.chan[c][n] = uint8_t(std::clamp(std::lround(at([&](const Seen& s) { return s.chan[c][n]; })), 0l, 255l));
    MatGxState g = k.tev;
    // Two stages may read one texture at different places, so each has its own here.
    for (int i = 0; i < g.num_stages; i++) {
      MatGxStage& t = g.stage[i];
      if (t.map == 0xFF) continue;
      const int c = t.coord & 1;
      const double tq = at([&](const Seen& s) { return s.tex[c][2]; });
      const double ts = at([&](const Seen& s) { return s.tex[c][0]; }) / tq, tt = at([&](const Seen& s) { return s.tex[c][1]; }) / tq;
      const Texture& map = *k.map[t.map];
      const Rgba p = sample(map, ts, tt);
      // Without smoothing a place right between two texels may give either.
      const auto between = [](double v) { return std::fabs(v - std::round(v)) < 0.02; };
      if (map.smooth && !smoothing && (between(ts * map.seen.w) || between(tt * map.seen.h))) unsure[size_t(y * kW + x)] = true;
      const uint8_t v[4] = {p.r, p.g, p.b, p.a};
      t.map = uint8_t(i);
      memcpy(in.tex[i], v, 4);
    }
    uint8_t o[4];
    matsim::gx_eval(g, in, o);
    const auto compare = [](int f, double a, double b) { return f == 0 ? false : f == 1 ? a < b : f == 2 ? a == b : f == 3 ? a <= b : f == 4 ? a > b : f == 5 ? a != b : f == 6 ? a >= b : true; };
    // Right at the limit of an alpha test a step of rounding decides, and textures
    // may have been kept with 4 bits of alpha.
    constexpr int kClose = 9;
    if ((k.px.ac0 != 7 && std::abs(o[3] - k.px.ref0) <= kClose) || (k.px.ac1 != 7 && std::abs(o[3] - k.px.ref1) <= kClose)) unsure[size_t(y * kW + x)] = true;
    const bool a0 = compare(k.px.ac0, o[3], k.px.ref0), a1 = compare(k.px.ac1, o[3], k.px.ref1);
    if (!(k.px.ac_op == 0 ? a0 && a1 : k.px.ac_op == 1 ? a0 || a1 : k.px.ac_op == 2 ? a0 != a1 : a0 == a1)) return;
    double& d = depth[size_t(y * kW + x)];
    if (k.px.z_test && !compare(k.px.z_func, z, d)) return;
    if (k.px.z_test && k.px.z_write) d = z;
    if (k.fog.type & 7) {
      const double share = double(xdgx::mat_fog_amount(k.fog, float(view.ortho ? (view.p[5] - (z - 1)) / view.p[4] * -1 : w)));
      for (int i = 0; i < 3; i++) o[i] = uint8_t(std::lround(o[i] + (k.fog.color[i] - o[i]) * share));
    }
    Rgba& t = color[size_t(y * kW + x)];
    const int dst[4] = {t.r, t.g, t.b, 255};
    int r[3];
    for (int i = 0; i < 3; i++) {
      const auto factor = [&](int f, int other) { return f == 0 ? 0 : f == 1 ? 255 : f == 2 ? other : f == 3 ? 255 - other : f == 4 ? int(o[3]) : f == 5 ? 255 - o[3] : f == 6 ? dst[3] : 255 - dst[3]; };
      r[i] = o[i];
      if (k.px.blend_type == xdgx::GBT_BLEND) r[i] = std::min(255, (o[i] * factor(k.px.src, dst[i]) + dst[i] * factor(k.px.dst, o[i]) + 127) / 255);
      else if (k.px.blend_type == xdgx::GBT_SUBTRACT) r[i] = std::max(0, dst[i] - o[i]);
    }
    if (k.px.color_update) t = {uint8_t(r[0]), uint8_t(r[1]), uint8_t(r[2]), t.a}, owner[size_t(y * kW + x)] = tag;
  }
};

}  // namespace painter
