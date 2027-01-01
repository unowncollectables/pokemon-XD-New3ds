// Textures and shapes in the game's formats, and the made-up room that the picture test on a
// PC and the test program for the 3DS both draw. Nothing in it is from the game.
#pragma once
#include <functional>

#include "gx_painter.h"

namespace scenes {

inline uint8_t* gameMemory(const std::vector<uint8_t>& from) {
  uint8_t* p = static_cast<uint8_t*>(linearMemAlign((from.size() + 31) & ~size_t(31), 32));
  memcpy(p, from.data(), from.size());
  return p;
}

inline void see(painter::Texture& t) {
  xd::tex::GxImage i;
  i.data = t.at;
  i.width = uint16_t(t.w);
  i.height = uint16_t(t.h);
  i.format = t.format;
  i.bytes = xd::tex::gxLevelBytes(t.format, uint32_t(t.w), uint32_t(t.h));
  i.tlut = t.tlut;
  i.tlutEntries = t.entries;
  i.tlutFormat = t.tlutFormat;
  xd::tex::gxDecode(i, 0, t.seen);
}
__attribute__((noinline)) inline painter::Texture makeTexture(const xd::tex::Bitmap& b, xd::tex::GxFormat f, int wrap = 1) {
  painter::Texture t;
  t.w = int(b.w);
  t.h = int(b.h);
  t.format = f;
  t.wrapS = t.wrapT = wrap;
  if (xd::tex::gxIsPaletted(f)) {
    const auto p = xd::tex::gen::gxPalettize(b, f, xd::tex::GxTlutFormat::RGB5A3);
    t.at = gameMemory(p.texels);
    t.tlut = gameMemory(p.tlut);
    t.entries = p.entries;
  } else {
    t.at = gameMemory(xd::tex::gen::gxEncode(b, f));
  }
  see(t);
  return t;
}
inline void sendAsList(painter::Shape& s) {
  painter::Bytes arrays, list;
  painter::Painter::makeList(s, arrays, list);
  s.list = list.b;
  s.listAt = gameMemory(list.b);
  s.arraysAt = gameMemory(arrays.b);
}

inline void lamp(xdgx::GxLighting& l) {
  using namespace xdgx;
  for (int i = 0; i < 4; i++) { l.amb[0][i] = 0.2f; l.mat[0][i] = 1; l.mat[1][i] = 1; }
  l.amb[0][3] = 1;
  l.color[0] = {true, true, false, 1, GD_CLAMP, GA_NONE};
  l.color[1] = {true, false, false, 2, GD_NONE, GA_SPEC};
  GxLight& a = l.light[0];
  const float c[4] = {0.8f, 0.7f, 0.6f, 1};
  memcpy(a.color, c, 16);
  a.pos[0] = 400000; a.pos[1] = 700000; a.pos[2] = 600000;
  a.cosatt[0] = a.distatt[0] = 1;
  GxLight& b = l.light[1];
  for (float& v : b.color) v = 0.6f;
  const float d = std::sqrt(0.4f * 0.4f + 0.7f * 0.7f + 0.6f * 0.6f);
  b.pos[0] = 0.4f / d * 1e6f; b.pos[1] = 0.7f / d * 1e6f; b.pos[2] = 0.6f / d * 1e6f;
  float h[3] = {0.4f / d, 0.7f / d, 0.6f / d + 1};
  const float hl = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
  for (int i = 0; i < 3; i++) b.dir[i] = h[i] / hl;
  b.cosatt[2] = 1; b.distatt[0] = 6; b.distatt[2] = -5;
}

// Things that move, a texture that is written to, a picture of the room inside the room,
// and a flat layer over it all.
struct Room {
  using GxFormat = xd::tex::GxFormat;
  using Look = painter::Look;
  painter::Painter p;
  painter::Texture floor = makeTexture(xd::tex::gen::ground(64, 64, 3), GxFormat::RGB565), skin = makeTexture(xd::tex::gen::skin(32, 32, 5), GxFormat::RGBA8),
          fence = makeTexture(xd::tex::gen::leaves(64, 64, 7), GxFormat::RGB5A3), icon = makeTexture(xd::tex::gen::icon(32, 32), GxFormat::C8, 0),
          text = makeTexture(xd::tex::gen::text(64, 32, 9), GxFormat::I4, 0), glow = makeTexture(xd::tex::gen::glow(32, 32), GxFormat::IA8, 0), mirror;
  uint8_t* captured = gameMemory(std::vector<uint8_t>(128 * 96 * 2));
  painter::Shape big = painter::quad(60, 60, 12), wall = painter::quad(3, 2.4), pane = painter::quad(2.4, 2), sphere = painter::ball(1, 24, 14);
  uint8_t sky[4] = {40, 60, 110, 255};
  std::function<void(const void*, size_t)> written;  // told when the scene writes to the game's memory

  Room() { sendAsList(sphere); sendAsList(big); }
  Room(const Room&) = delete;
  Room& operator=(const Room&) = delete;
  ~Room() {
    linearFree(captured);
    for (painter::Shape* q : {&sphere, &big}) { linearFree(const_cast<uint8_t*>(q->listAt)); linearFree(const_cast<uint8_t*>(q->arraysAt)); }
    for (painter::Texture* q : {&floor, &skin, &fence, &icon, &text, &glow}) { linearFree(const_cast<uint8_t*>(q->at)); if (q->tlut) linearFree(const_cast<uint8_t*>(q->tlut)); }
  }

  // Leaves the commands in p.out and the GameCube's picture in p.color. In pieces, each with its
  // Look gone before the next: they are large for a 3DS's stack.
  void frame(int f) {
    if (f == 3) write();
    // The room once small, kept as a texture, and cleared away again.
    p.view.vw = 256; p.view.vh = 192;
    solids(f);
    p.copy({0, 0, 256, 192, true, true, 4, false, captured, {sky[0], sky[1], sky[2], sky[3]}}, &mirror);
    p.view.vw = 640; p.view.vh = 480;
    solids(f);
    hedge(f);
    screen();
    shine();
    p.flat();  // as menus are drawn
    label();
    badge(f);
  }

 private:
#define PIECE __attribute__((noinline)) void
  // The game writes another line of text over the old one.
  PIECE write() {
    const auto again = xd::tex::gen::gxEncode(xd::tex::gen::text(64, 32, 31), GxFormat::I4);
    memcpy(const_cast<uint8_t*>(text.at), again.data(), again.size());
    see(text);
    written(text.at, again.size());
  }
  PIECE solids(int f) {
    p.perspective(0.9, 4.0 / 3, 0.5, 80);
    ground();
    body(f * 0.35);
  }
  PIECE ground() {
    Look k;
    k.stages("0tr0/000r0");
    k.map[0] = &floor;
    k.fog = {xdgx::GF_LINEAR, 6, 34, {40, 60, 110, 0}};
    p.place(0, -1.6, -20, 0, -M_PI / 2);
    p.draw(big, k);
  }
  PIECE body(double t) {
    Look k;
    k.channels = 2;
    lamp(k.light);
    k.stages("0tr0/000r0 r00p/000ps");
    k.map[0] = &skin;
    k.cull = 1;
    p.place(std::sin(t) * 1.6, 0.2, -6 + std::cos(t), t);
    p.draw(sphere, k);
  }
  PIECE hedge(int f) {
    Look k;
    k.stages("0tr0/0tr00");
    k.map[0] = &fence;
    k.px.ac0 = xdgx::GC_GREATER; k.px.ref0 = 127; k.px.ac_op = xdgx::GAO_AND;
    p.place(-2.2, -0.6, -5 + 0.3 * f, 0.5);
    p.draw(wall, k);
  }
  PIECE screen() {
    Look k;
    k.stages("0tk0/000k0");
    k.map[0] = &mirror;
    const uint8_t dim[4] = {220, 255, 230, 255};
    memcpy(k.tev.kcolor[0], dim, 4);
    p.place(1.9, 0.5, -5.2, -0.4);
    p.draw(pane, k);
  }
  PIECE shine() {
    Look k;
    k.stages("0tr0/0tr00");
    k.map[0] = &glow;
    k.px.blend_type = xdgx::GBT_BLEND;
    k.px.src = xdgx::GBF_SRC_ALPHA; k.px.dst = xdgx::GBF_ONE;
    k.px.z_write = false;
    p.place(-0.6, 0.9, -4.5);
    p.draw(pane, k);
  }
  static void over(Look& k) {
    k.px.z_test = k.px.z_write = false;
    k.px.blend_type = xdgx::GBT_BLEND;
    k.px.src = xdgx::GBF_SRC_ALPHA; k.px.dst = xdgx::GBF_INV_SRC_ALPHA;
  }
  PIECE label() {
    Look k;
    over(k);
    k.stages("k00z/0tk00");
    for (int i = 0; i < 4; i++) k.tev.stage[0].c.in[i] = i == 3 ? MGX_CC_KONST : MGX_CC_ZERO;
    const uint8_t ink[4] = {250, 240, 90, 230};
    memcpy(k.tev.kcolor[0], ink, 4);
    k.map[0] = &text;
    p.place(150, 60, -50);
    p.draw(painter::quad(256, 128), k);
  }
  PIECE badge(int f) {
    Look k;
    over(k);
    k.stages("000t/000t0");
    k.map[0] = &icon;
    p.place(560 - 20 * f, 420, -50);
    p.draw(painter::quad(96, 96), k);
  }
#undef PIECE
};

}  // namespace scenes
