// Runs the 3DS program in main.cpp on a PC: the few 3DS calls it makes are played
// here, and each draw goes through our model of the PICA's color stages. So this
// checks the program and not the 3DS. With a word as argument it spoils one draw
// in a hundred, and the program has to notice.
#include "mock_state.h"
#include "../mat_sim.h"
#include <string>
#include <vector>

// ---- what main.cpp needs beyond tests/mock3ds
enum { GFX_LEFT, KEY_START = 8, C3D_FRAME_SYNCDRAW = 1, C3D_CLEAR_ALL = 3, C3D_DEFAULT_CMDBUF_SIZE = 0x40000 };
struct C3D_RenderTarget { struct { void* colorBuf; } frameBuf; };
struct C3D_Mtx { float left, right, bottom, top; };

static const uint8_t setups_v_shbin[4] = {};
static const size_t setups_v_shbin_size = 4;
static std::vector<u32> s_screen(240 * 400);
static C3D_RenderTarget s_target = {{s_screen.data()}};
static C3D_Mtx s_view;
static C3D_AttrInfo s_attributes;
static C3D_BufInfo s_buffers;
static std::string s_log;
static int s_frames, s_draws;
static bool s_spoil;

static void gfxInitDefault() {}
static void gfxExit() {}
static void consoleInit(int, void*) {}
static void hidScanInput() {}
static u32 hidKeysDown() { return s_frames >= 70 ? u32(KEY_START) : 0; }
static bool aptMainLoop() { return true; }
static void gspWaitForVBlank() {}
static void svcOutputDebugString(const char* t, s32 n) { s_log.append(t, size_t(n)); s_log += '\n'; }
static void GSPGPU_InvalidateDataCache(void*, u32) {}
int GSPGPU_FlushDataCache(const void*, u32) { return 0; }
static bool R_SUCCEEDED(int r) { return r >= 0; }
static std::vector<std::vector<uint64_t>> s_memory;   // freed when the program is over
void* linearAlloc(size_t n) { s_memory.emplace_back(n / 8 + 1); return s_memory.back().data(); }

bool C3D_Init(size_t) { return true; }
void C3D_Fini() {}
static C3D_RenderTarget* C3D_RenderTargetCreate(int, int, int, int) { return &s_target; }
static void C3D_RenderTargetSetOutput(C3D_RenderTarget*, int, int, u32) {}
static void C3D_RenderTargetClear(C3D_RenderTarget*, int, u32 color, u32) { for (u32& p : s_screen) p = color; }
bool C3D_FrameBegin(u8) { return true; }
static void C3D_FrameDrawOn(C3D_RenderTarget*) {}
void C3D_FrameEnd(u8) { s_frames++; }
void C3D_SyncDisplayTransfer(u32* from, u32, u32* to, u32, u32) { memcpy(to, from, 240 * 400 * 4); }
static void Mtx_OrthoTilt(C3D_Mtx* m, float l, float r, float b, float t, float, float, bool) { *m = {l, r, b, t}; }
static void C3D_FVUnifMtx4x4(GPU_SHADER_TYPE, int, const C3D_Mtx* m) { s_view = *m; }
bool C3D_TexInit(C3D_Tex* t, u16 w, u16 h, GPU_TEXCOLOR) { t->data = linearAlloc(size_t(w) * h * 4); return true; }
static void C3D_TexFlush(C3D_Tex*) {}
DVLB_s* DVLB_ParseFile(u32*, u32) { static DVLE_s part; static DVLB_s all = {&part}; return &all; }
int shaderProgramInit(shaderProgram_s*) { return 0; }
int shaderProgramSetVsh(shaderProgram_s*, DVLE_s*) { return 0; }
s8 shaderInstanceGetUniformLocation(shaderInstance_s*, const char*) { return 0; }
void C3D_BoolUnifSet(GPU_SHADER_TYPE, int, bool) {}
void C3D_BindProgram(shaderProgram_s*) {}
void C3D_CullFace(GPU_CULLMODE) {}
C3D_AttrInfo* C3D_GetAttrInfo() { return &s_attributes; }
C3D_BufInfo* C3D_GetBufInfo() { return &s_buffers; }
void AttrInfo_Init(C3D_AttrInfo* a) { a->count = 0; }
int AttrInfo_AddLoader(C3D_AttrInfo* a, int reg, GPU_FORMATS f, int n) { a->a[a->count] = {reg, false, f, n}; return a->count++; }
void BufInfo_Init(C3D_BufInfo* b) { b->count = 0; }
int BufInfo_Add(C3D_BufInfo* b, const void* p, ptrdiff_t stride, int n, u64 order) { b->b[b->count] = {static_cast<const u8*>(p), int(stride), n, order}; return b->count++; }

// Pairs of triangles that make upright rectangles of one color: all the program draws.
static void C3D_DrawArrays(GPU_Primitive_t, int first, int count) {
  xdgx::MatPass pass = {};
  pass.num_stages = 6;
  for (int i = 0; i < 6; i++) {
    const C3D_TexEnv& e = mock.env[i];
    xdgx::PicaStage& s = pass.stage[i];
    for (int k = 0; k < 3; k++) {
      s.src_rgb[k] = u8(e.src[0][k]); s.src_a[k] = u8(e.src[1][k]);
      s.op_rgb[k] = u8(e.op[0][k]); s.op_a[k] = u8(e.op[1][k]);
    }
    s.func_rgb = u8(e.func[0]); s.func_a = u8(e.func[1]);
    s.scale_rgb = u8(e.scale[0]); s.scale_a = u8(e.scale[1]);
    for (int k = 0; k < 4; k++) s.konst[k] = u8(e.color >> 8 * k);
  }
  for (int k = 0; k < 4; k++) pass.buf_init[k] = u8(mock.buf_color >> 8 * k);
  pass.buf_update_rgb = u8(mock.buf_update[0]); pass.buf_update_a = u8(mock.buf_update[1]);
  pass.vtx.m0[0] = pass.vtx.m0[1] = pass.vtx.m0[2] = 1;
  pass.vtx.swz0[1] = 1; pass.vtx.swz0[2] = 2;
  pass.vtx.p1 = pass.vtx.q0 = 1; pass.vtx.a0_src = 3;
  pass.num_tex = 3;
  matsim::Inputs in = {};
  for (int u = 0; u < 3; u++) {
    pass.tex[u].map = u8(u);
    for (int k = 0; k < 4; k++) {
      pass.tex[u].swz[k] = u8(k);
      if (mock.tex[u]) in.tex[u][k] = u8(static_cast<u32*>(mock.tex[u]->data)[27] >> (24 - 8 * k));
    }
  }
  const auto& b = s_buffers.b[0];
  const auto corner = [&](int n) { return reinterpret_cast<const float*>(b.data + b.stride * n); };
  s_draws += count == 6;                                 // one tile, so not the plain ones
  for (int n = first; n < first + count; n += 6) {
    const float *p = corner(n), *q = corner(n + 2);      // opposite corners
    for (int k = 0; k < 4; k++) in.chan[0][k] = matsim::q8(p[3 + k]);
    u8 c[4];
    matsim::pica_eval(pass, in, c);
    if (s_spoil && count == 6 && s_draws % 100 == 0) c[1] ^= 0x40;
    for (int x = int(p[0]); x < int(q[0]); x++)
      for (int y = int(q[1]); y < int(p[1]); y++)        // the screen lies on its side, bottom first
        s_screen[size_t(x * 240 + y)] = u32(c[0]) << 24 | u32(c[1]) << 16 | u32(c[2]) << 8 | c[3];
  }
}

#define XD_ON_PC
#define main program
#include "main.cpp"
#undef main
#include "../../small_stack.h"

int main(int argc, char**) {
  s_spoil = argc > 1;
  const small_stack::Use use = small_stack::run(small_stack::PROGRAM, [] { program(); });
  std::printf("%zu of %zu bytes of stack used\n", use.used, use.size);
  const bool pass = s_log.find("COLOR TEST PASS: 0 of 26 failed") != std::string::npos;
  const bool fail = s_log.find("COLOR TEST FAIL") != std::string::npos;
  const bool told = s_log.find(": drew ") != std::string::npos && s_log.find("  stage 0: rgb ") != std::string::npos;
  if (std::getenv("XD_LOG")) std::printf("%s", s_log.c_str());
  return s_spoil ? !fail || !told : !pass || told;
}
