#include "c3d_sent.h"

namespace xdgx::sent {

bool always;
u32 knownSince = 1;

namespace {
struct Vec { float x, y, z, w; };
struct Integers { int x, y, z, w; };
Last<Vec> s_vec[96];
Last<Integers> s_integers[4];
Last<bool> s_bool[16];
}  // namespace

// The numbers that libctru gives the registers: integers from 0x60, switches from 0x68.
void vec(int loc, float x, float y, float z, float w) {
  const Vec v = {x, y, z, w};
  if (s_vec[loc].changed(v)) C3D_FVUnifSet(GPU_VERTEX_SHADER, loc, x, y, z, w);
}
void integers(int loc, int x, int y, int z, int w) {
  const Integers v = {x, y, z, w};
  if (s_integers[loc - 0x60].changed(v)) C3D_IVUnifSet(GPU_VERTEX_SHADER, loc, x, y, z, w);
}
void boolean(int loc, bool v) {
  if (s_bool[loc - 0x68].changed(v)) C3D_BoolUnifSet(GPU_VERTEX_SHADER, loc, v);
}

}  // namespace xdgx::sent
