// Draws XD's fixed colour set-ups on the 3DS, or in an emulator, and checks the
// pixels. Uses random colours and nothing from the game.
//
// Top screen: one block per set-up, two rows of tiles. The upper row goes through
// mat_plan and mat_citro3d; the lower one is the colour a GameCube would give, by
// our model of it. The rows should look the same. Bottom screen, and an emulator's
// log: the largest difference of each set-up, 0 to 255, then PASS or FAIL. For a set-up
// that is off the log also has the worst tile: its colours and the stages that drew it.
#include "../mat_sim.h"
#include "../xd_setups.h"
#include "mat_citro3d.h"
#ifndef XD_ON_PC   // on_pc.cpp has its own
#include "setups_v_shbin.h"
#endif

#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace matsim;

namespace {

constexpr int MOST = 28;          // 7 x 4 blocks
constexpr int SAMPLES = 4;        // tiles in a row, each with colours of its own
constexpr int TEXTURES = 2;       // as many as any set-up reads
constexpr int FRAMES = 60;        // each with new colours
constexpr int ALLOWED = 6;        // rounding, over up to three stages
constexpr int TILE_W = 12, TILE_H = 22;
constexpr int TILES = MOST * SAMPLES;
constexpr int PIXELS = 240 * 400;

struct Vertex { float pos[3], color[4]; };
struct Entry { const char* name; bool two_heights; MatGxState gx; int worst; };
struct Worst { u32 want, got; Inputs in; MatPass pass; };  // the tile with the largest difference

Entry s_entry[MOST];
Worst s_worst[MOST];
int s_count, s_refused;
Inputs s_in[SAMPLES];
MatPlan s_plan[MOST][SAMPLES];
uint8_t s_want[MOST][SAMPLES][4];
C3D_Tex s_tex[SAMPLES][TEXTURES];

uint32_t s_rng = 1;
uint8_t any() { s_rng = s_rng * 1664525u + 1013904223u; return uint8_t(s_rng >> 16); }

// As the PICA keeps RGBA8: red in the highest byte.
u32 pack(const uint8_t c[4]) { return u32(c[0]) << 24 | u32(c[1]) << 16 | u32(c[2]) << 8 | c[3]; }

void place(int entry, int sample, bool wanted, int* x, int* y) {
  *x = entry % 7 * 56 + 8 + sample * TILE_W;
  *y = entry / 7 * 60 + 8 + (wanted ? TILE_H : 0);
}

void tile(Vertex* v, int x, int y, const uint8_t color[4]) {
  static const uint8_t right[6] = {0, 0, 1, 0, 1, 1}, down[6] = {0, 1, 1, 0, 1, 0};
  for (int i = 0; i < 6; i++) {
    v[i].pos[0] = float(x + (right[i] ? TILE_W : 0));
    v[i].pos[1] = float(240 - y - (down[i] ? TILE_H : 0));
    v[i].pos[2] = 0.5f;
    for (int k = 0; k < 4; k++) v[i].color[k] = float(color[k]) / 255.0f;
  }
}

// New colours for everything, and with them new plans: a plan holds the constants.
void next_colors(Vertex* vertices) {
  for (int s = 0; s < SAMPLES; s++) {
    Inputs& in = s_in[s];
    for (auto& t : in.tex) for (auto& v : t) v = any();
    // Emboss reads two heights and is only exact while they are at most half apart.
    for (int i = 0; i < 3; i++) in.tex[1][i] = uint8_t(clampi(in.tex[0][i] + any() % 255 - 127, 0, 255));
    for (auto& c : in.chan) for (auto& v : c) v = any();
    for (int t = 0; t < TEXTURES; t++) {
      u32* texel = static_cast<u32*>(s_tex[s][t].data);
      for (int i = 0; i < 64; i++) texel[i] = pack(in.tex[t]);
      C3D_TexFlush(&s_tex[s][t]);
    }
  }
  for (int e = 0; e < s_count; e++)
    for (int s = 0; s < SAMPLES; s++) {
      MatGxState gx = s_entry[e].gx;
      for (auto& r : gx.reg) for (auto& v : r) v = any();
      if (!mat_plan(gx, MatHints(), &s_plan[e][s]) || s_plan[e][s].num_passes != 1) s_entry[e].worst = 255;
      gx_eval(gx, s_in[s], s_want[e][s]);
      uint8_t lit[4];
      vertex_eval(s_plan[e][s].pass[0].vtx, s_in[s], lit);
      int x, y;
      place(e, s, false, &x, &y);
      tile(vertices + (e * SAMPLES + s) * 6, x, y, lit);
      place(e, s, true, &x, &y);
      tile(vertices + (TILES + e * SAMPLES + s) * 6, x, y, s_want[e][s]);
    }
  GSPGPU_FlushDataCache(vertices, sizeof(Vertex) * TILES * 2 * 6);
}

void draw() {
  PicaPixelState px = {};         // the target takes the colour and the alpha as they come
  px.eq = PE_ADD;
  px.src_rgb = px.src_a = PB_ONE;
  px.write_mask = 15;
  px.depth_func = PT_ALWAYS;
  for (int e = 0; e < s_count; e++)
    for (int s = 0; s < SAMPLES; s++) {
      const MatPass& pass = s_plan[e][s].pass[0];
      for (int u = 0; u < pass.num_tex; u++) C3D_TexBind(u, &s_tex[s][pass.tex[u].map]);
      mat_c3d_draw_state(pass, px, 0);
      C3D_DrawArrays(GPU_TRIANGLES, (e * SAMPLES + s) * 6, 6);
    }
  MatPass plain = {};
  plain.num_stages = 1;           // all zero is: the vertex colour as it is
  mat_c3d_draw_state(plain, px, 0);
  C3D_DrawArrays(GPU_TRIANGLES, TILES * 6, s_count * SAMPLES * 6);
}

int apart(u32 a, u32 b) {
  int most = 0;
  for (int k = 0; k < 32; k += 8) { const int d = abs(int(a >> k & 255) - int(b >> k & 255)); if (d > most) most = d; }
  return most;
}

// False when even the plain tiles came back wrong: then the reading is at fault
// and the other numbers say nothing.
bool compare(const u32* pixels) {
  bool plain_ok = true;
  for (int e = 0; e < s_count; e++)
    for (int s = 0; s < SAMPLES; s++) {
      int x, y;
      const auto middle = [&] { return pixels[(x + TILE_W / 2) * 240 + 239 - y - TILE_H / 2]; };
      const u32 want = pack(s_want[e][s]);
      place(e, s, true, &x, &y);
      plain_ok = apart(middle(), want) <= 1 && plain_ok;
      place(e, s, false, &x, &y);
      const int d = apart(middle(), want);
      if (d > s_entry[e].worst) { s_entry[e].worst = d; s_worst[e] = Worst{want, middle(), s_in[s], s_plan[e][s].pass[0]}; }
    }
  return plain_ok;
}

void say(const char* text, const char* end) {
  printf("%s%s", text, end);
  svcOutputDebugString(text, s32(strlen(text)));
}

// What a set-up that is off did, so that it can be worked out without another run.
void explain(const Entry& e, const Worst& w) {
  char t[160];
  const auto log = [&] { svcOutputDebugString(t, s32(strlen(t))); };
  const auto word = [](const uint8_t c[4]) { return (unsigned long)pack(c); };
  snprintf(t, sizeof t, "%s: drew %08lx instead of %08lx (red first, alpha last)", e.name, (unsigned long)w.got, (unsigned long)w.want);
  log();
  const MatPass& p = w.pass;
  uint8_t lit[4];
  vertex_eval(p.vtx, w.in, lit);
  snprintf(t, sizeof t, "  vertex %08lx, %d textures: %08lx %08lx, buffer %08lx kept after stages %x %x", word(lit), p.num_tex,
           word(w.in.tex[p.tex[0].map & 7]), word(w.in.tex[p.tex[1].map & 7]), word(p.buf_init), p.buf_update_rgb, p.buf_update_a);
  log();
  for (int i = 0; i < p.num_stages; i++) {
    const PicaStage& s = p.stage[i];
    snprintf(t, sizeof t, "  stage %d: rgb %d x%d of %d.%d %d.%d %d.%d, alpha %d x%d of %d.%d %d.%d %d.%d, constant %08lx", i,
             s.func_rgb, 1 << s.scale_rgb, s.src_rgb[0], s.op_rgb[0], s.src_rgb[1], s.op_rgb[1], s.src_rgb[2], s.op_rgb[2],
             s.func_a, 1 << s.scale_a, s.src_a[0], s.op_a[0], s.src_a[1], s.op_a[1], s.src_a[2], s.op_a[2], word(s.konst));
    log();
  }
}

void results(bool plain_ok) {
  char text[64];
  int failed = s_refused;
  for (int e = 0; e < s_count; e++) {
    const bool ok = s_entry[e].worst <= ALLOWED;
    failed += !ok;
    snprintf(text, sizeof text, "%-13.13s%3d %s", s_entry[e].name, s_entry[e].worst, ok ? "ok" : "NO");
    say(text, e % 2 ? "\n" : "  ");
  }
  snprintf(text, sizeof text, "COLOR TEST %s: %d of %d failed", !plain_ok ? "INVALID" : failed ? "FAIL" : "PASS", failed, s_count + s_refused);
  printf("\n");
  say(text, "\nSTART leaves.\n");
  for (int e = 0; e < s_count; e++) if (s_entry[e].worst > ALLOWED) explain(s_entry[e], s_worst[e]);
}

}  // namespace

// Without this it would get 32 KB, which is enough (on_pc.cpp runs it on that) but not by much.
extern "C" { u32 __stacksize__ = 0x10000; }

int main() {
  gfxInitDefault();
  consoleInit(GFX_BOTTOM, nullptr);
  C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);

  int all = 0;
  const setups::Setup* setup = setups::all(&all);
  for (int i = 0; i < all; i++) {
    if (s_count == MOST) { s_refused++; continue; }
    s_entry[s_count++] = Entry{setup[i].name, setup[i].two_heights, setups::make(setup[i]), 0};
  }

  C3D_RenderTarget* target = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
  DVLB_s* code = DVLB_ParseFile(reinterpret_cast<u32*>(const_cast<uint8_t*>(setups_v_shbin)), setups_v_shbin_size);
  shaderProgram_s program;
  shaderProgramInit(&program);
  Vertex* vertices = static_cast<Vertex*>(linearAlloc(sizeof(Vertex) * TILES * 2 * 6));
  u32* pixels = static_cast<u32*>(linearAlloc(PIXELS * sizeof(u32)));
  bool ready = target && code && vertices && pixels && R_SUCCEEDED(shaderProgramSetVsh(&program, &code->DVLE[0]));
  for (auto& s : s_tex) for (C3D_Tex& t : s) ready = C3D_TexInit(&t, 8, 8, GPU_RGBA8) && ready;

  if (!ready) {
    say("COLOR TEST INVALID: could not be set up", "\n");
  } else {
    C3D_RenderTargetSetOutput(target, GFX_TOP, GFX_LEFT, GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8));
    C3D_BindProgram(&program);
    C3D_Mtx projection;
    Mtx_OrthoTilt(&projection, 0.0f, 400.0f, 0.0f, 240.0f, 0.0f, 1.0f, true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, shaderInstanceGetUniformLocation(program.vertexShader, "projection"), &projection);
    C3D_AttrInfo* attributes = C3D_GetAttrInfo();
    AttrInfo_Init(attributes);
    AttrInfo_AddLoader(attributes, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attributes, 1, GPU_FLOAT, 4);
    C3D_BufInfo* buffers = C3D_GetBufInfo();
    BufInfo_Init(buffers);
    BufInfo_Add(buffers, vertices, sizeof(Vertex), 2, 0x10);
    C3D_CullFace(GPU_CULL_NONE);
  }

  bool plain_ok = true;
  for (int frame = 0; aptMainLoop();) {
    hidScanInput();
    if (hidKeysDown() & KEY_START) break;
    if (!ready) { gspWaitForVBlank(); continue; }

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);   // the last frame and its copy into `pixels` are done after this
    if (frame > 0 && frame <= FRAMES) {
      GSPGPU_InvalidateDataCache(pixels, PIXELS * sizeof(u32));
      plain_ok = compare(pixels) && plain_ok;
      if (frame == FRAMES) results(plain_ok);
    }
    if (frame < FRAMES) next_colors(vertices);
    C3D_RenderTargetClear(target, C3D_CLEAR_ALL, 0x202020FF, 0);
    C3D_FrameDrawOn(target);
    draw();
    if (frame < FRAMES)
      C3D_SyncDisplayTransfer(static_cast<u32*>(target->frameBuf.colorBuf), GX_BUFFER_DIM(240, 400), pixels, GX_BUFFER_DIM(240, 400),
                              GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8));
    C3D_FrameEnd(0);
    if (frame <= FRAMES) frame++;
  }

  C3D_Fini();
  gfxExit();
  return 0;
}
