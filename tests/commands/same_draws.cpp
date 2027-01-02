// The commands that our draws come to. A few thousand made-up draws, in which each setting
// changes now and then, go through the program's own code into citro3d:
//
//  - with everything sent for each draw, and with only what has changed (c3d_sent.h),
//  - in one list, in small ones, and with no memory for a second one (cmd_room.h).
//
// With the real library (library.cpp) the finished lists are read as the chip reads them, and
// each draw has to find the same registers every time. The largest draw has to fit the room
// that is kept for one. The words of each draw go into a file, so that run_commands.py can hold
// the tests' stand-in for citro3d against the library.
#include "same_draws.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "c3d_sent.h"
#include "geo_citro3d.h"
#include "mat_citro3d.h"

using namespace xdgeo;
using namespace xdgx;

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { if (failures++ < 25) { std::printf("  FAIL %d %s: ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

struct Random {
  uint32_t s;
  uint32_t operator()(uint32_t n) { s = s * 1664525 + 1013904223; return (s >> 8) % n; }
  float number() { return float(int((*this)(2001)) - 1000) / 64; }
};

// Everything that a draw can set, and how often it does.
struct Scene {
  Random r;
  Mesh kept[6], loose;
  DrawBatch b;
  MatPass pass = {};
  PicaPixelState px = {};
  MatLightUniforms light = {};
  C3D_FogLut fogs[3];
  GxFog fog = {};
  C3D_Tex tex[4] = {}, bound[3];
  C3D_Tex screens[2] = {};
  C3D_FrameBuf target[2] = {};
  void* depth;
  std::vector<float> colors;
  int fogNow = 0;

  static void make(Mesh& m, Random& r, int n, bool normals, bool color, int coords) {
    m.clear();
    m.serial++;
    uint8_t at = 0;
    const auto stream = [&](Stream& s, PicaNum k, uint8_t comps, uint8_t size) { s = {true, k, comps, at, 1.0f}; at = uint8_t(at + size); };
    stream(m.pos, PicaNum::F32, 3, 12);
    if (normals) stream(m.nrm, PicaNum::S8, 3, 4);
    if (color) stream(m.clr[0], PicaNum::U8, 4, 4);
    for (int i = 0; i < coords; i++) stream(m.tex[i], PicaNum::S16, 2, 4);
    if (r(2)) stream(m.slot, PicaNum::U8, 1, 4);
    m.stride = at;
    m.verts.resize(size_t(n) * at);
    for (auto& v : m.verts) v = uint8_t(r(256));
    for (int i = 0; i < n / 3 * 3; i++) m.indices.push_back(uint16_t(r(uint32_t(n))));
  }

  explicit Scene(uint32_t seed) : r{seed} {
    for (int i = 0; i < 6; i++) { make(kept[i], r, 30 + 9 * i, i & 1, i & 2, i % 4); kept[i].kept = true; }
    for (auto& f : fogs) for (u32& v : f.data) v = r(1u << 24);
    for (auto& t : tex) { C3D_TexInit(&t, 8, 8, GPU_RGBA8); t.param = GPU_TEXTURE_MODE(GPU_TEX_2D); memset(t.data, int(1 + (&t - tex)), 256); }
    for (int i = 0; i < 2; i++) C3D_TexInitVRAM(&screens[i], 64, 64, GPU_RGBA8);
    depth = vramAlloc(64 * 64 * 4);
    for (int i = 0; i < 2; i++) { C3D_FrameBufTex(&target[i], &screens[i], GPU_TEXFACE_2D, 0); C3D_FrameBufDepth(&target[i], depth, GPU_RB_DEPTH24_STENCIL8); }
    for (auto& s : pass.stage) s.src_rgb[0] = s.src_a[0] = PS_PRIMARY;
    for (auto& p : b.pos) for (auto& row : p) for (float& f : row) f = r.number();
    for (auto& p : b.nrm) for (auto& row : p) for (float& f : row) f = r.number();
    for (auto& row : b.proj) for (float& f : row) f = r.number();
    b.viewport = b.scissor = {0, 0, 64, 64};
  }
  void give(GeoCitro3d& gpu) {
    for (auto& m : kept) gpu.release(m);
    for (auto& t : tex) C3D_TexDelete(&t);
    for (auto& t : screens) C3D_TexDelete(&t);
    vramFree(depth);
  }

  bool often() { return r(3) == 0; }
  void change(bool all) {
    const auto now = [&] { return often() || all; };
    if (now()) {
      b.mesh = r(4) ? &kept[r(6)] : &loose;
      if (b.mesh == &loose) make(loose, r, 3 + int(r(60)), r(2), r(2), int(r(4)));
      const uint32_t n = uint32_t(b.mesh->verts.size() / b.mesh->stride);
      b.sub.vertexCount = n;
      b.sub.indexCount = uint32_t(b.mesh->indices.size());
      b.clipSpace = false;
    }
    if (now()) { b.slots = uint8_t(all ? 10 : 1 + r(10)); for (int i = 0; i < b.slots; i++) b.pos[i][r(3)][r(4)] = r.number(); }
    if (now()) { b.normals = NormalSource(all ? 2 : r(3)); b.nrm[r(b.slots)][r(3)][r(3)] = r.number(); }
    if (now() && often()) b.proj[r(4)][r(4)] = r.number();
    if (now()) b.cull = Cull(r(3));
    if (now()) b.scissor = {int(r(20)), int(r(20)), int(1 + r(40)), int(1 + r(40))};
    if (now()) b.depth.offset = -float(r(4)) / 4;
    for (int u = 0; u < kTexUnits; u++) if (now()) {
      TexUnit& t = b.tex[u];
      t.mode = TexUnit::Mode(r(6));
      t.meshTex = uint8_t(r(3));
      t.row[r(u ? 2 : 3)][r(4)] = r.number();
    }
    for (int u = 0; u < kTexUnits; u++) if (b.tex[u].mode == TexUnit::Cpu) b.cpuTex[u].assign(b.sub.vertexCount * 3, r.number());
    if (now()) { pass.num_stages = uint8_t(1 + r(6)); pass.stage[r(6)].konst[r(4)] = uint8_t(r(256)); pass.buf_init[r(4)] = uint8_t(r(8)); pass.buf_update_a = uint8_t(r(16)); }
    if (now()) { px.depth_test = r(2); px.depth_func = PT_LEQUAL; px.alpha_test = r(2); px.alpha_ref = uint8_t(r(4)); px.write_mask = 15; px.stencil = uint8_t(r(3)); px.logic = !r(5); }
    if (now()) {
      light.num_dir = uint8_t(all ? 4 : r(3)); light.num_spec = uint8_t(r(2));
      light.acc0[r(3)] = r.number(); light.light[r(8)][r(4)] = r.number(); light.mat_vertex = r(2);
    }
    if (now()) { fogNow = int(r(3)); fog.type = uint8_t(all || r(3) ? GF_LINEAR : GF_NONE); fog.color[0] = uint8_t(r(4) * 60); }
    colors.clear();
    if (!r(6)) colors.assign(size_t(b.sub.vertexCount) * 4, 0.5f);
    for (int u = 0; u < 3; u++) if (now() || !bound[u].data) { bound[u] = tex[r(4)]; bound[u].border = r(3); C3D_TexBind(u, &bound[u]); }
    if (!r(12) || all) C3D_SetFrameBuf(&target[r(2)]);
  }
  void draw(GeoCitro3d& gpu, const MatLightLocs& at, uint8_t ref) {
    mat_c3d_draw_state(pass, px, ref);
    mat_c3d_fog(&fogs[fogNow], fog, FOG_NORMAL);
    mat_c3d_lighting(at, light);
    CHECK(gpu.draw(b, colors.empty() ? nullptr : colors.data()), "there is memory for it");
  }
};

struct Run {
  std::vector<uint32_t> words;
  std::vector<uint64_t> states;
  uint32_t lists, waits, largest, frameWords;
};
constexpr int kFrames = 4, kDraws = 900;

static Run run(size_t first, uint32_t piece, bool always, bool noMemory) {
  Run o = {};
  CHECK(C3D_Init(first), "the library starts");
  sent::always = always;
  GeoCitro3d gpu;
  uint32_t none = 0;
  CHECK(gpu.init(&none, 4), "the shader has its uniforms");
  gpu.commands.pieceWords = piece;
  const MatLightLocs at = mat_c3d_light_locs(gpu.vertexShader());
  {
    Scene s(5);
    std::vector<void*> taken;
    for (int f = 0; f < kFrames; f++) {
      C3D_FrameBegin(0);
      gpu.beginFrame();
      if (noMemory && f == 2) {  // from here on there is no more than what is there
        gpu.commands.exit();
        for (size_t n = 1 << 20; n >= 64; n /= 2) while (void* p = linearAlloc(n)) taken.push_back(p);
      }
      for (int i = 0; i < kDraws; i++) {
        const uint32_t before = gpu.commands.words(), lists = gpu.commands.lists(), waits = gpu.commands.most.waits;
        s.change(!i);
        s.draw(gpu, at, uint8_t(1 + i % 200));
        const uint32_t n = gpu.commands.words() - before;
        o.words.push_back(n);
        if (gpu.commands.lists() == lists && gpu.commands.most.waits == waits) o.largest = std::max(o.largest, n);
      }
      gpu.commands.count();
      C3D_FrameEnd(GX_CMDLIST_FLUSH);
    }
    C3D_FrameBegin(0);
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    for (void* p : taken) linearFree(p);
    s.give(gpu);
  }
  o.states = takeDraws();
  o.lists = gpu.commands.most.lists, o.waits = gpu.commands.most.waits, o.frameWords = gpu.commands.most.words;
  gpu.exit();
  C3D_Fini();
  libraryOver();
  return o;
}

static uint32_t worst() {
  C3D_Init(1 << 20);
  sent::always = true;
  GeoCitro3d gpu;
  uint32_t none = 0, most = 0;
  gpu.init(&none, 4);
  const MatLightLocs at = mat_c3d_light_locs(gpu.vertexShader());
  {
    Scene s(11);
    for (int f = 0; f < 200; f++) {
      if (!returnFromHome()) break;
      C3D_FrameBegin(0);
      gpu.beginFrame();
      s.change(true);
      s.draw(gpu, at, 1);
      most = std::max(most, gpu.commands.words());
      C3D_FrameEnd(GX_CMDLIST_FLUSH);
    }
    C3D_FrameBegin(0);
    C3D_FrameEnd(GX_CMDLIST_FLUSH);
    s.give(gpu);
  }
  gpu.exit();
  C3D_Fini();
  libraryOver();
  takeDraws();
  return most;
}

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  prepare(argv[1]);
  const Run all = run(16 << 20, 0x10000, true, false);
  const struct { const char* how; size_t first; uint32_t piece; bool noMemory; } ways[] = {
      {"only what changed", 16 << 20, 0x10000, false}, {"as the program has it", 0x80000, 0x10000, false},
      {"small pieces", 0x10000, 0x1000, false}, {"no memory for a second piece", 0x10000, 0x4000, true}};
  std::printf("%-30s %4.0f words a draw, %5.0f KB a frame\n", "everything for each draw", double(all.frameWords) / kDraws, all.frameWords / 256.0);
  Run changed;
  for (const auto& w : ways) {
    const Run o = run(w.first, w.piece, false, w.noMemory);
    std::printf("%-30s %4.0f words a draw, %5.0f KB a frame in %u lists, waited %u times\n", w.how, double(o.frameWords) / kDraws, o.frameWords / 256.0, o.lists, o.waits);
    CHECK(o.states.size() == all.states.size(), "%s: %zu draws reach the chip, and %zu with everything sent", w.how, o.states.size(), all.states.size());
    long other = 0, where = -1;
    for (size_t i = 0; i < o.states.size() && i < all.states.size(); i++) if (o.states[i] != all.states[i] && !other++) where = long(i);
    CHECK(!other, "%s: %ld draws of %zu find other registers, the first is %ld", w.how, other, all.states.size(), where);
    CHECK(o.largest < CommandRoom::kDraw, "the largest draw has %u words", o.largest);
    CHECK(!w.noMemory || o.waits > 1, "it had to wait");
    if (&w == ways) changed = o;
  }
  const uint32_t most = worst();
  if (most) {
    std::printf("the largest draw there can be: %u words; %u are kept free\n", most, CommandRoom::kDraw);
    CHECK(most <= CommandRoom::kDraw, "room for it");
    CHECK(all.states.size() == size_t(kFrames) * kDraws, "%zu draws", all.states.size());
  }
  if (FILE* f = std::fopen(argv[2], "w")) {
    for (const Run* o : {&all, static_cast<const Run*>(&changed)}) for (uint32_t n : o->words) std::fprintf(f, "%u\n", n);
    std::fclose(f);
  }
  std::printf("%d checks, %d failed\n", checks, failures);
  return failures != 0;
}
