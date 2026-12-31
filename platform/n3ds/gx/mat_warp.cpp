#include "mat_warp.h"

#include <math.h>
#include <string.h>

namespace xdgx {

void mat_warp_offset(const GxIndirect& w, const uint8_t stu[3], float out[2]) {
  const float gain = ldexpf(1, w.scale_exp);
  for (int r = 0; r < 2; r++) {
    float v = 0;
    for (int k = 0; k < 3; k++) {
      // The matrix has 10 fraction bits; more is cut off towards zero.
      const float m = truncf(w.m[r][k] * 1024) / 1024;
      v += m * (float(stu[k]) - (w.bias[k] ? 128 : 0));
    }
    out[r] = v * gain;
  }
}

GxIndirect mat_warp_model(float dist, int horizontal, int vertical) {
  GxIndirect w;
  memset(&w, 0, sizeof w);
  if (dist < 1) dist = 1;
  w.m[0][1] = 0.5f / dist * float(horizontal);
  w.m[1][2] = 0.5f / dist * float(vertical);
  w.scale_exp = 1;
  w.bias[0] = w.bias[1] = w.bias[2] = true;       // this one bends both ways, 128 is rest
  return w;
}

GxIndirect mat_warp_screen(float strength) {
  GxIndirect w;
  memset(&w, 0, sizeof w);
  w.m[0][1] = w.m[1][1] = 0.5f * strength;
  return w;
}

void mat_warp_grid(const GxIndirect& w, const uint8_t* map, int cols, int rows, MatWarpVertex* out) {
  for (int y = 0; y < rows; y++) for (int x = 0; x < cols; x++) {
    const uint8_t v = map[y * cols + x], stu[3] = {v, v, v};
    float o[2];
    mat_warp_offset(w, stu, o);
    const float px = x == 0 ? 0 : x == cols - 1 ? 640 : (float(x) + 0.5f) * 640 / float(cols);
    const float py = y == 0 ? 0 : y == rows - 1 ? 480 : (float(y) + 0.5f) * 480 / float(rows);
    MatWarpVertex& t = out[y * cols + x];
    t.x = int16_t(px + 0.5f); t.y = int16_t(py + 0.5f);
    t.u = (float(t.x) + o[0]) / 640; t.v = (float(t.y) + o[1]) / 480;
  }
}

namespace {
template <class F> int indices(int cols, int rows, uint16_t* out, F at) {
  int n = 0;
  for (int y = 0; y + 1 < rows; y++) for (int x = 0; x + 1 < cols; x++) {
    const uint16_t a = at(x, y), b = at(x + 1, y), c = at(x, y + 1), d = at(x + 1, y + 1);
    const uint16_t t[6] = {a, b, c, b, d, c};
    memcpy(out + n, t, sizeof t);
    n += 6;
  }
  return n;
}
int pow2(int v) { int p = 8; while (p < v) p <<= 1; return p; }
}  // namespace

int mat_warp_grid_indices(int cols, int rows, uint16_t* out) {
  return indices(cols, rows, out, [=](int x, int y) { return uint16_t(y * cols + x); });
}
int mat_warp_tiled_indices(int cols, int rows, int width, uint16_t* out) {
  return indices(cols, rows, out, [=](int x, int y) { return mat_warp_tiled_element(x, y, width); });
}

void mat_warp_model_shift(const GxIndirect& w, const uint8_t stu[3], int cw, int ch, float uv[2]) {
  mat_warp_offset(w, stu, uv);
  uv[0] /= float(cw); uv[1] /= float(ch);
}

bool mat_copy_plan(uint8_t f, int w, int h, float scale, MatCopyPlan* o) {
  memset(o, 0, sizeof *o);
  const int uw = int(ceilf(float(w) * scale)), uh = int(ceilf(float(h) * scale));
  if (uw < 1 || uh < 1 || uw > 1024 || uh > 1024) return false;
  o->used_w = uint16_t(uw); o->used_h = uint16_t(uh);
  o->tex_w = uint16_t(pow2(uw)); o->tex_h = uint16_t(pow2(uh));
  o->u_scale = float(w) * scale / float(o->tex_w); o->v_scale = float(h) * scale / float(o->tex_h);
  o->bytes_per_pixel = 2;                      // 565 is the smallest the PICA can draw to
  const auto read = [&](int r, int g, int b, int a) { o->read[0] = uint8_t(r); o->read[1] = uint8_t(g); o->read[2] = uint8_t(b); o->read[3] = uint8_t(a); };
  read(0, 1, 2, 4);
  switch (f) {
    case GCF_RGB565: break;
    case GCF_RGB5A3: case GCF_RGBA8: o->bytes_per_pixel = 4; read(0, 1, 2, 3); break;
    // Grey textures repeat their one value in all four channels when read.
    case GCF_I4: case GCF_I8: o->flags = MC_LUMA; read(0, 0, 0, 0); break;
    case GCF_IA4: case GCF_IA8: o->flags = MC_LUMA; o->bytes_per_pixel = 4; read(0, 0, 0, 3); break;
    case GCF_R8: o->flags = MC_NEEDS_STAGE; read(0, 0, 0, 0); break;
    case GCF_G8: o->flags = MC_NEEDS_STAGE; read(1, 1, 1, 1); break;
    case GCF_B8: o->flags = MC_NEEDS_STAGE; read(2, 2, 2, 2); break;
    case GCF_A8: o->flags = MC_NEEDS_STAGE; o->bytes_per_pixel = 4; read(3, 3, 3, 3); break;
    default: return false;
  }
  return true;
}

void mat_shadow_texmtx(const float in[3][4], const MatCopyPlan& c, bool flip, float out[3][4]) {
  float t[3][4];
  for (int k = 0; k < 4; k++) {
    t[0][k] = in[0][k] * c.u_scale;
    // Row 0 at the other end: t becomes q - t, over the used part of the texture.
    t[1][k] = flip ? in[2][k] - in[1][k] * c.v_scale : in[1][k] * c.v_scale;
    t[2][k] = in[2][k];
  }
  memcpy(out, t, sizeof t);
}

}  // namespace xdgx
