// See xd_movie_gpu.h. One rectangle in the game's 640 by 480 pixels. It goes through
// the same screen mapping as the game's own draws, so it lands where they do, in the
// top screen's turned picture or in a texture.
//
// The game sets no viewport, scissor or matrix for a movie that this could read:
// its set-up call is empty here (xd_movie_draw.c), and the original one asks for
// the whole frame. So the whole frame is what it gets.
#include "xd_movie_gpu.h"

#include <string.h>

#include "mat_citro3d.h"
#include "tex_citro3d.h"
#include "xd_pipe.h"

using namespace xdgeo;

namespace {

constexpr float kFrameW = 640, kFrameH = 480;

GeometryFrontEnd* s_front;
GeoCitro3d* s_gpu;
C3D_Tex s_tex;  // citro3d keeps a pointer to the one that was bound last

void setF(uint32_t& reg, float v) { memcpy(&reg, &v, 4); }

// The registers as the game's own 2D layers have them: pixels from the top left,
// the whole frame visible, nothing culled.
GpuState frameState() {
  GpuState st;
  uint32_t* p = &st.xf.reg[kXfProjection];
  setF(p[0], 2 / kFrameW); setF(p[1], -1);
  setF(p[2], -2 / kFrameH); setF(p[3], 1);
  setF(p[4], 0); setF(p[5], -0.5f);  // every depth in the middle; it is neither tested nor kept
  p[6] = 1;
  uint32_t* v = &st.xf.reg[kXfViewport];
  setF(v[0], kFrameW / 2); setF(v[1], -kFrameH / 2); setF(v[2], 16777215.0f);
  setF(v[3], kScreenBias + kFrameW / 2); setF(v[4], kScreenBias + kFrameH / 2); setF(v[5], 16777215.0f);
  const uint32_t bias = uint32_t(kScreenBias);
  st.bp.reg[kBpScissorTL] = bias << 12 | bias;
  st.bp.reg[kBpScissorBR] = (bias + uint32_t(kFrameW) - 1) << 12 | (bias + uint32_t(kFrameH) - 1);
  for (int i = 0; i < 3; i++) st.xf.pos[i][i] = 1;
  return st;
}

// The picture fills its texture only in part, and beyond it lies black. The GameCube
// stopped at the last pixel; a filter that reached for the next one would darken
// the right and bottom edges of an enlarged picture. So the last half pixel is a strip of
// its own, which stays on that pixel's middle: three columns and three rows of corners.
void rectangle(const XdMovieTexture& t, int x, int y, int w, int h, Mesh& m) {
  struct Corner { float x, y, s, t; } c[9];
  const float iw = float(t.width) - 0.5f, ih = float(t.height) - 0.5f;
  const float px[3] = {float(x), float(x) + float(w) * iw / float(t.width), float(x) + float(w)}, ps[3] = {0, iw, iw};
  const float py[3] = {float(y), float(y) + float(h) * ih / float(t.height), float(y) + float(h)}, pt[3] = {0, ih, ih};
  // The top row is first in memory, which the PICA200 counts as t = 1.
  for (int i = 0; i < 9; i++) c[i] = {px[i % 3], py[i / 3], ps[i % 3] / float(t.tex_width), 1 - pt[i / 3] / float(t.tex_height)};
  m.clear();
  m.stride = sizeof(Corner);
  m.pos = {true, PicaNum::F32, 2, 0, 1.0f};
  m.tex[0] = {true, PicaNum::F32, 2, 8, 1.0f};
  m.verts.resize(sizeof c);
  memcpy(m.verts.data(), c, sizeof c);
  for (uint16_t q : {0, 1, 3, 4}) for (int k : {0, 1, 3, 3, 1, 4}) m.indices.push_back(uint16_t(q + k));
  SubMesh s;
  s.vertexCount = 9;
  s.indexCount = uint32_t(m.indices.size());
  s.slots = 1;
  m.subs.push_back(s);
}

// Opaque, the texture's own colour, and only the colour: no test of any kind, no fog.
void pixelState() {
  xdgx::MatPass pass = {};
  pass.num_stages = 1;
  pass.stage[0].src_rgb[0] = pass.stage[0].src_a[0] = xdgx::PS_TEX0;
  xdgx::PicaPixelState px = {};
  px.eq = xdgx::PE_ADD;
  px.src_rgb = px.src_a = xdgx::PB_ONE;
  px.dst_rgb = px.dst_a = xdgx::PB_ZERO;
  px.alpha_func = px.depth_func = xdgx::PT_ALWAYS;
  px.write_mask = 7;
  px.stencil = xdgx::MST_OFF;
  xdgx::mat_c3d_draw_state(pass, px, 0);
  xdgx::mat_c3d_fog(nullptr, xdgx::GxFog{}, xdgx::FOG_NORMAL);
}

// Rectangles whose turn hasn't come yet. The game has 4 movies at most and gives
// each a new picture only when the mark behind the last one has come back.
struct Waiting { XdMovieTexture t; int x, y, w, h; uint32_t number; };
constexpr uint32_t kNotes = 64;
Waiting s_note[kNotes];
uint32_t s_notes, s_lost;

// The game records its drawing layer by layer and has it played later, so this
// only leaves a note in the stream, in the right place among the game's draws.
void quad(const XdMovieTexture* t, int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  const uint32_t number = s_notes++;
  s_note[number % kNotes] = {*t, x, y, w, h, number};
  xd_put_port(XD_PORT_MOVIE, number, 0, 0);
}

void draw(const XdMovieTexture* t, int x, int y, int w, int h) {
  // A builder of its own: the game's one remembers what lies in the depth buffer.
  static BatchBuilder builder;
  static const GpuState state = frameState();
  static Mesh mesh;
  builder.config.target = s_front->batches.config.target;
  builder.depth.forget();
  rectangle(*t, x, y, w, h, mesh);
  const UnitBinding none[kTexUnits];
  const DrawBatch* made = builder.build(state, mesh, mesh.subs[0], none);
  if (!made) return;  // the target shows none of the frame
  static DrawBatch b;
  b = *made;
  b.tex[0].mode = TexUnit::Vertex;  // the corners carry finished coordinates
  b.tex[0].row[0][0] = b.tex[0].row[1][1] = 1;

  // Bound anew for each picture. citro3d empties the GPU's texture cache whenever a
  // texture is bound, so an older picture at this address can't show through.
  xd::tex::GpuTexture g;
  g.format = xd::tex::PicaFormat::RGB8;
  g.width = uint16_t(t->tex_width);
  g.height = uint16_t(t->tex_height);
  g.texels = t->texels;
  xd::tex::toC3DTex(g, xd::tex::PicaSampler(), s_tex);
  C3D_TexBind(0, &s_tex);
  pixelState();
  s_gpu->draw(b);
}

}  // namespace

void xd_movie_use_gpu(GeometryFrontEnd& front, GeoCitro3d& gpu) {
  s_front = &front;
  s_gpu = &gpu;
  xd_movie_quad = quad;
}

const void* xd_movie_play(uint32_t number) {
  if (!s_front) return nullptr;
  const Waiting& n = s_note[number % kNotes];
  if (n.number != number) { s_lost++; return nullptr; }
  draw(&n.t, n.x, n.y, n.w, n.h);
  return n.t.texels;
}

uint32_t xd_movie_lost() { return s_lost; }

void xd_movie_stop_gpu() {
  xd_movie_quad = nullptr;
  s_front = nullptr;
  s_gpu = nullptr;
}
