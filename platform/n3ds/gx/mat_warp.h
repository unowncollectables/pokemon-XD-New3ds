// Stand-ins for the GameCube's indirect textures, which the PICA200 lacks.
//
// XD's own code uses them in two places, both to bend a copy of the screen:
//  * a model whose surface shifts what is behind it (per-model distortion);
//  * a whole-screen pass that shifts the picture by a map drawn from particles.
// A texture coordinate can't depend on a texture on the PICA, so the shift is
// worked out at the corners of a grid (or of the model's triangles) and is
// linear in between. That is an approximation; docs give its measured error.
#pragma once
#include <stdint.h>

namespace xdgx {

// One indirect stage: offset (texels) = matrix * (s, t, u) * 2^scale_exp.
struct GxIndirect {
  float m[2][3];       // the hardware keeps 10 fraction bits, -1 .. 1
  int8_t scale_exp;
  bool bias[3];        // subtract 128 from s, t, u first
};
// The offset the hardware adds, from the 8-bit values of the indirect texture:
// s = alpha, t = blue, u = green of what it samples.
void mat_warp_offset(const GxIndirect& w, const uint8_t stu[3], float out[2]);

// The first effect. `dist` is the part's distance from the camera. `horizontal`
// and `vertical` pick which axes bend, and which way.
GxIndirect mat_warp_model(float dist, int horizontal, int vertical);
// The second. `strength` comes from the running move (1 outside of moves).
GxIndirect mat_warp_screen(float strength);

// ---- Whole-screen warp
//
// The game draws its particles into the black screen, copies the blue channel
// out as the map, and redraws the saved picture shifted by it. Here the
// particles go into a small map target of (cols x rows) pixels, and each pixel
// of that target is one corner of the grid the picture is redrawn with.

struct MatWarpVertex { int16_t x, y; float u, v; };   // game screen pixels 0..640 x 0..480; u, v in 0..1 of the used picture

// Largest grid this makes; 16-bit indices allow far more.
enum { MAT_WARP_MAX_COLS = 64, MAT_WARP_MAX_ROWS = 64 };

// CPU way: read the map back (`map` is one byte per pixel, rows from the top,
// taken at pixel centres) and fill cols * rows corners. The outer corners are
// pulled to the edge of the screen.
void mat_warp_grid(const GxIndirect& w, const uint8_t* map, int cols, int rows, MatWarpVertex* out);
// Triangle list over the grid; returns the count: (cols-1)*(rows-1)*6.
int mat_warp_grid_indices(int cols, int rows, uint16_t* out);

// GPU-only way: the PICA stores render targets in 8x8 blocks, Z-order inside a
// block. Read as a vertex attribute, element n is the pixel at that place, so
// the map target itself can feed the vertex shader (4 unsigned bytes per vertex,
// a b g r) and the CPU never waits for it. This gives the element of pixel
// (x, y); `width` must be a multiple of 8. y counts from the target's first row
// in memory. Whether the GPU sees fresh data without extra cache work is
// untested.
inline uint16_t mat_warp_tiled_element(int x, int y, int width) {
  int m = 0;
  for (int b = 0; b < 3; b++) m |= (x >> b & 1) << (2 * b) | (y >> b & 1) << (2 * b + 1);
  return uint16_t(((y >> 3) * (width >> 3) + (x >> 3)) * 64 + m);
}
int mat_warp_tiled_indices(int cols, int rows, int width, uint16_t* out);

// ---- Model warp
//
// Per vertex: the shift for a model vertex, as an addition to its projected
// screen coordinate. `stu` is the model's own warp texture sampled at the
// vertex, which can be done once when the model is loaded.
void mat_warp_model_shift(const GxIndirect& w, const uint8_t stu[3], int copy_w, int copy_h, float out_uv[2]);

// ---- Screen copies

enum GxCopyFormat : uint8_t { GCF_I4 = 0, GCF_IA4 = 2, GCF_I8 = 1, GCF_IA8 = 3, GCF_RGB565 = 4, GCF_RGB5A3 = 5, GCF_RGBA8 = 6, GCF_A8 = 0x27, GCF_R8 = 0x28, GCF_G8 = 0x29, GCF_B8 = 0x2A };
enum MatCopyFlag : uint8_t {
  MC_NEEDS_STAGE = 1,   // the copy keeps one channel: read it through the swizzle in `read`
  MC_LUMA = 2,          // the copy is grey made from colour: one drawing pass is needed to make it
};
struct MatCopyPlan {
  uint16_t tex_w, tex_h;    // power-of-two 3DS texture
  uint16_t used_w, used_h;  // part of it that holds the picture
  float u_scale, v_scale;   // 0..1 of the game's texture to 0..1 of ours
  uint8_t read[4];          // which stored channel each of r, g, b, a reads (4 = always one)
  uint8_t bytes_per_pixel;
  uint8_t flags;
};
// `w` x `h` are the game's pixels; `scale` is ours per theirs (1/2 for the usual
// 320x240 picture). False if the size does not fit the PICA's 1024 limit.
bool mat_copy_plan(uint8_t gx_format, int w, int h, float scale, MatCopyPlan* out);

// ---- Projected shadow
//
// The game builds the light's view and the receiver's texture matrix itself; a
// 3DS target differs only in size and in which end row 0 is. Rewrites the first
// two rows of the texture matrix (s, t rows over q) for that.
void mat_shadow_texmtx(const float in[3][4], const MatCopyPlan& c, bool flip_t, float out[3][4]);

}  // namespace xdgx
