#include "mock_state.h"

MockState mock;
C3D_TexEnv* C3D_GetTexEnv(int i) { return &mock.env[i]; }
// A fresh stage hands on what the stage before gave: source PREVIOUS, function replace.
void C3D_TexEnvInit(C3D_TexEnv* e) { memset(e, 0, sizeof *e); for (auto& s : e->src) for (auto& v : s) v = 15; }
static void three(uint32_t* o, uint32_t a, uint32_t b, uint32_t c) { o[0] = a; o[1] = b; o[2] = c; }
void C3D_TexEnvSrc(C3D_TexEnv* e, C3D_TexEnvMode m, GPU_TEVSRC a, GPU_TEVSRC b, GPU_TEVSRC c) { three(e->src[m - 1], a, b, c); }
void C3D_TexEnvOpRgb(C3D_TexEnv* e, GPU_TEVOP_RGB a, GPU_TEVOP_RGB b, GPU_TEVOP_RGB c) { three(e->op[0], a, b, c); }
void C3D_TexEnvOpAlpha(C3D_TexEnv* e, GPU_TEVOP_A a, GPU_TEVOP_A b, GPU_TEVOP_A c) { three(e->op[1], a, b, c); }
void C3D_TexEnvFunc(C3D_TexEnv* e, C3D_TexEnvMode m, GPU_COMBINEFUNC f) { e->func[m - 1] = f; }
void C3D_TexEnvScale(C3D_TexEnv* e, C3D_TexEnvMode m, GPU_TEVSCALE f) { e->scale[m - 1] = f; }
void C3D_TexEnvColor(C3D_TexEnv* e, u32 c) { e->color = c; }
void C3D_TexEnvBufUpdate(C3D_TexEnvMode m, int v) { mock.buf_update[m - 1] = uint32_t(v); }
void C3D_TexEnvBufColor(u32 c) { mock.buf_color = c; }
void C3D_ColorLogicOp(GPU_LOGICOP o) { mock.logic = true; mock.logic_op = o; }
void C3D_AlphaBlend(GPU_BLENDEQUATION a, GPU_BLENDEQUATION b, GPU_BLENDFACTOR c, GPU_BLENDFACTOR d, GPU_BLENDFACTOR e, GPU_BLENDFACTOR f) { mock.logic = false; mock.eq[0] = a; mock.eq[1] = b; mock.factor[0] = c; mock.factor[1] = d; mock.factor[2] = e; mock.factor[3] = f; }
void C3D_AlphaTest(bool on, GPU_TESTFUNC f, int r) { mock.atest = on; mock.afunc = f; mock.aref = r; }
void C3D_DepthTest(bool on, GPU_TESTFUNC f, GPU_WRITEMASK m) { mock.ztest = on; mock.zfunc = f; mock.mask = m; }
void C3D_StencilTest(bool on, GPU_TESTFUNC f, int r, int, int) { mock.stencil = on; mock.sfunc = f; mock.sref = r; }
void C3D_StencilOp(GPU_STENCILOP a, GPU_STENCILOP b, GPU_STENCILOP c) { three(mock.sop, a, b, c); }
void C3D_FogGasMode(GPU_FOGMODE m, GPU_GASMODE, bool) { mock.fog_mode = m; }
void C3D_FogColor(u32 c) { mock.fog_color = c; }
void C3D_FogLutBind(C3D_FogLut* l) { mock.fog = l; }
void C3D_TexBind(int u, C3D_Tex* t) { mock.tex[u] = t; mock.binds++; }
// With the simulated chip in the program these two are its business.
__attribute__((weak)) void C3D_FVUnifSet(GPU_SHADER_TYPE, int l, float a, float b, float c, float d) { float* v = mock.f[l]; v[0] = a; v[1] = b; v[2] = c; v[3] = d; }
__attribute__((weak)) void C3D_IVUnifSet(GPU_SHADER_TYPE, int l, int a, int b, int c, int d) { int* v = mock.i[l - 0x60]; v[0] = a; v[1] = b; v[2] = c; v[3] = d; }
