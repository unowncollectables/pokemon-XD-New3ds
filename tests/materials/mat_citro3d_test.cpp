// Checks that mat_citro3d.cpp passes a plan on without losing or mixing up a
// field, against the stand-ins in tests/mock3ds and mock_state.cpp. Not a test of citro3d or of a 3DS.
#include <stdio.h>
#include <stdlib.h>

#include "mat_citro3d.h"
#include "mock_state.h"
using namespace xdgx;

static bool switches[16];
void C3D_BoolUnifSet(GPU_SHADER_TYPE, int l, bool v) { switches[l - 0x68] = v; }
s8 shaderInstanceGetUniformLocation(shaderInstance_s*, const char* n) {
  static const struct { const char* n; int at; } t[] = {{"lacc0", 74}, {"lmat0", 75}, {"lbase", 76}, {"lm0", 77}, {"lm1", 78}, {"lselp", 79}, {"lselq", 80}, {"lt", 81}, {"ldirs", 0x60}, {"lspecs", 0x61}, {"lfulls", 0x62}, {"lhasdir", 0x72}, {"lhasspec", 0x73}, {"lhasfull", 0x74}, {"lmatvtx", 0x75}, {"lspeca", 0x76}};
  for (auto& e : t) if (!strcmp(e.n, n)) return s8(e.at);
  return -1;
}

static int bad = 0, checks = 0;
#define EQ(a, b) do { checks++; if (!((a) == (b)) && bad++ < 10) printf("FAIL line %d: %s\n", __LINE__, #a); } while (0)
static uint8_t r8(int n) { return uint8_t(rand() % n); }

int main() {
  for (int n = 0; n < 5000; n++) {
    MatPass p; memset(&p, 0, sizeof p); p.num_stages = uint8_t(1 + rand() % 6);
    for (int i = 0; i < p.num_stages; i++) { PicaStage& s = p.stage[i]; for (int k = 0; k < 3; k++) { s.src_rgb[k] = r8(16); s.op_rgb[k] = r8(14); s.src_a[k] = r8(16); s.op_a[k] = r8(8); } s.func_rgb = r8(10); s.func_a = r8(10); s.scale_rgb = r8(3); s.scale_a = r8(3); for (auto& k : s.konst) k = r8(256); }
    p.buf_update_rgb = r8(16); p.buf_update_a = r8(16); for (auto& b : p.buf_init) b = r8(256);
    PicaPixelState x = {}; x.logic = rand() & 1; x.logic_op = r8(16); x.eq = r8(5); x.src_rgb = r8(15); x.dst_rgb = r8(15); x.src_a = r8(15); x.dst_a = r8(15);
    x.alpha_test = rand() & 1; x.alpha_func = r8(8); x.alpha_ref = r8(256); x.depth_test = rand() & 1; x.depth_write = rand() & 1; x.depth_func = r8(8); x.write_mask = r8(16); x.stencil = r8(3);
    mat_c3d_draw_state(p, x, 77);
    for (int i = 0; i < 6; i++) {
      const C3D_TexEnv& e = mock.env[i];
      if (i >= p.num_stages) { EQ(e.src[0][0], 15u); EQ(e.func[0], 0u); continue; }
      const PicaStage& s = p.stage[i]; uint32_t w[5]; mat_pica_pack(s, w);
      EQ(w[0], e.src[0][0] | e.src[0][1] << 4 | e.src[0][2] << 8 | e.src[1][0] << 16 | e.src[1][1] << 20 | e.src[1][2] << 24);
      EQ(w[1], e.op[0][0] | e.op[0][1] << 4 | e.op[0][2] << 8 | e.op[1][0] << 12 | e.op[1][1] << 16 | e.op[1][2] << 20);
      EQ(w[2], e.func[0] | e.func[1] << 16); EQ(w[3], e.color); EQ(w[4], e.scale[0] | e.scale[1] << 16);
    }
    EQ(mock.buf_update[0], p.buf_update_rgb); EQ(mock.buf_update[1], p.buf_update_a); EQ(mock.buf_color >> 24, p.buf_init[3]); EQ(mock.buf_color & 255, p.buf_init[0]);
    EQ(mock.logic, x.logic); if (!x.logic) { EQ(mock.eq[0], x.eq); EQ(mock.factor[0], x.src_rgb); EQ(mock.factor[1], x.dst_rgb); EQ(mock.factor[2], x.src_a); EQ(mock.factor[3], x.dst_a); }
    EQ(mock.atest, x.alpha_test); EQ(mock.aref, x.alpha_ref); EQ(mock.ztest, x.depth_test); EQ(mock.zfunc, x.depth_func); EQ(mock.mask, uint32_t(x.write_mask | (x.depth_write ? 16 : 0)));
    EQ(mock.stencil, x.stencil != 0); if (x.stencil) { EQ(mock.sref, 77); EQ(mock.sfunc, x.stencil == MST_WRITE_REF ? 1u : 2u); EQ(mock.sop[2], x.stencil == MST_WRITE_REF ? 2u : 0u); }
  }
  shaderInstance_s v; const MatLightLocs at = mat_c3d_light_locs(&v);
  MatLightUniforms u; memset(&u, 0, sizeof u); u.num_dir = 2; u.num_full = 1; u.light[4][3] = 9; u.mat_vertex = true;
  mat_c3d_lighting(at, u);
  EQ(mock.i[0][0], 1); EQ(mock.i[0][1], 0); EQ(mock.i[0][2], 2); EQ(mock.i[2][0], 0); EQ(mock.i[2][1], 4); EQ(mock.i[2][2], 4); EQ(switches[11], false); EQ(switches[12], true); EQ(switches[13], true); EQ(mock.f[85][3], 9.0f);
  C3D_FogLut lut; const GxFog f = {GF_LINEAR, 10, 100, {1, 2, 3, 0}}; const DepthMap m = depthMap(-1.f / 99, -100.f / 99, false);
  mat_c3d_fog_table(&lut, f, m); mat_c3d_fog(&lut, f, FOG_NORMAL);
  EQ(mock.fog, &lut); EQ(mock.fog_mode, 5u); EQ(mock.fog_color, 0x030201u);
  if (bad) printf("%d of %d checks FAILED\n", bad, checks);
  else printf("all %d checks passed\n", checks);
  return bad != 0;
}
