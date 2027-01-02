#include "mat_citro3d.h"

#include "c3d_sent.h"

namespace xdgx {
namespace {

void set(C3D_TexEnv* e, const PicaStage& s) {
  C3D_TexEnvInit(e);
  C3D_TexEnvSrc(e, C3D_RGB, GPU_TEVSRC(s.src_rgb[0]), GPU_TEVSRC(s.src_rgb[1]), GPU_TEVSRC(s.src_rgb[2]));
  C3D_TexEnvSrc(e, C3D_Alpha, GPU_TEVSRC(s.src_a[0]), GPU_TEVSRC(s.src_a[1]), GPU_TEVSRC(s.src_a[2]));
  C3D_TexEnvOpRgb(e, GPU_TEVOP_RGB(s.op_rgb[0]), GPU_TEVOP_RGB(s.op_rgb[1]), GPU_TEVOP_RGB(s.op_rgb[2]));
  C3D_TexEnvOpAlpha(e, GPU_TEVOP_A(s.op_a[0]), GPU_TEVOP_A(s.op_a[1]), GPU_TEVOP_A(s.op_a[2]));
  C3D_TexEnvFunc(e, C3D_RGB, GPU_COMBINEFUNC(s.func_rgb));
  C3D_TexEnvFunc(e, C3D_Alpha, GPU_COMBINEFUNC(s.func_a));
  C3D_TexEnvScale(e, C3D_RGB, GPU_TEVSCALE(s.scale_rgb));
  C3D_TexEnvScale(e, C3D_Alpha, GPU_TEVSCALE(s.scale_a));
  C3D_TexEnvColor(e, s.konst[0] | uint32_t(s.konst[1]) << 8 | uint32_t(s.konst[2]) << 16 | uint32_t(s.konst[3]) << 24);
}

struct Kept { uint32_t init; uint8_t rgb, a, unused[2]; };
struct Pixel { PicaPixelState px; uint8_t ref; };
struct FogMode { uint32_t on, color; };
sent::Last<C3D_TexEnv> s_stage[PICA_STAGES];
sent::Last<Kept> s_kept;
sent::Last<Pixel> s_pixel;
sent::Last<FogMode> s_fog;
sent::Last<C3D_FogLut> s_table;

// Stage i, or one that passes on what it gets.
void stage(int i, const PicaStage* s) {
  C3D_TexEnv e;
  memset(static_cast<void*>(&e), 0, sizeof e);
  if (s) set(&e, *s); else C3D_TexEnvInit(&e);
  if (s_stage[i].changed(e)) *C3D_GetTexEnv(i) = e;
}

}  // namespace

void mat_c3d_draw_state(const MatPass& p, const PicaPixelState& px, uint8_t ref) {
  for (int i = 0; i < PICA_STAGES; i++) stage(i, i < p.num_stages ? &p.stage[i] : nullptr);
  const Kept kept = {p.buf_init[0] | uint32_t(p.buf_init[1]) << 8 | uint32_t(p.buf_init[2]) << 16 | uint32_t(p.buf_init[3]) << 24, p.buf_update_rgb, p.buf_update_a, {}};
  if (s_kept.changed(kept)) {
    C3D_TexEnvBufUpdate(C3D_RGB, kept.rgb);
    C3D_TexEnvBufUpdate(C3D_Alpha, kept.a);
    C3D_TexEnvBufColor(kept.init);
  }

  Pixel now;
  memset(static_cast<void*>(&now), 0, sizeof now);
  now.px = px;
  now.ref = px.stencil == MST_OFF ? uint8_t(0) : ref;
  if (!s_pixel.changed(now)) return;
  if (px.logic) C3D_ColorLogicOp(GPU_LOGICOP(px.logic_op));
  else C3D_AlphaBlend(GPU_BLENDEQUATION(px.eq), GPU_BLENDEQUATION(px.eq), GPU_BLENDFACTOR(px.src_rgb), GPU_BLENDFACTOR(px.dst_rgb), GPU_BLENDFACTOR(px.src_a), GPU_BLENDFACTOR(px.dst_a));
  C3D_AlphaTest(px.alpha_test, GPU_TESTFUNC(px.alpha_func), px.alpha_ref);
  // The PICA, like GX, writes no depth while the test is off.
  C3D_DepthTest(px.depth_test, GPU_TESTFUNC(px.depth_func), GPU_WRITEMASK(px.write_mask | (px.depth_write ? int(GPU_WRITE_DEPTH) : 0)));
  if (px.stencil == MST_OFF) {
    C3D_StencilTest(false, GPU_ALWAYS, 0, 0xFF, 0);
  } else {
    C3D_StencilTest(true, px.stencil == MST_EQUAL_REF ? GPU_EQUAL : GPU_ALWAYS, ref, 0xFF, 0xFF);
    C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, px.stencil == MST_WRITE_REF ? GPU_STENCIL_REPLACE : GPU_STENCIL_KEEP);
  }
}

void mat_c3d_composite_stages() {
  PicaStage s = {};
  s.src_rgb[0] = s.src_a[0] = PS_TEX0;
  for (int i = 0; i < PICA_STAGES; i++) stage(i, i ? nullptr : &s);
}

void mat_c3d_fog_table(C3D_FogLut* lut, const GxFog& f, const DepthMap& m) { mat_fog_table(f, m, lut->data); }

void mat_c3d_fog(C3D_FogLut* lut, const GxFog& f, uint8_t pass_fog) {
  const bool on = (f.type & 7) != GF_NONE;
  const FogMode mode = {on, on ? mat_fog_color(f, pass_fog) : 0};
  if (s_fog.changed(mode)) {
    C3D_FogGasMode(on ? GPU_FOG : GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    if (on) C3D_FogColor(mode.color);
  }
  if (on && s_table.changed(*lut)) C3D_FogLutBind(lut);  // 130 words
}


MatLightLocs mat_c3d_light_locs(shaderInstance_s* v) {
  const auto at = [v](const char* n) { return int(shaderInstanceGetUniformLocation(v, n)); };
  return {at("lacc0"), at("lmat0"), at("lbase"), at("lm0"), at("lm1"), at("lselp"), at("lselq"), at("lt"),
          {at("ldirs"), at("lspecs"), at("lfulls")}, {at("lhasdir"), at("lhasspec"), at("lhasfull")}, at("lmatvtx"), at("lspeca")};
}

void mat_c3d_lighting(const MatLightLocs& at, const MatLightUniforms& u) {
  using sent::vec;
  vec(at.acc0, u.acc0); vec(at.mat0, u.mat0); vec(at.base, u.base); vec(at.m0, u.m0); vec(at.m1, u.m1);
  vec(at.selp, u.selp); vec(at.selq, u.selq);
  const int count[3] = {u.num_dir, u.num_spec, u.num_full}, size[3] = {2, 3, 4};
  int used = 0;
  for (int k = 0; k < 3; k++) {
    sent::boolean(at.has[k], count[k] > 0);
    if (count[k]) sent::integers(at.loops[k], count[k] - 1, used, size[k], 0);
    used += count[k] * size[k];
  }
  for (int i = 0; i < used; i++) vec(at.light + i, u.light[i]);
  sent::boolean(at.matvtx, u.mat_vertex);
  sent::boolean(at.speca, u.alpha_is_spec);
}

}  // namespace xdgx
