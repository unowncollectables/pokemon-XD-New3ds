// Draws the made-up room of scene_parts.h on the 3DS, or in an emulator, through the whole
// renderer, and checks the pixels of every picture against a software GameCube's.
// Uses nothing from the game. on_pc.cpp runs it on a PC.
//
// Top screen: the room. Bottom screen, and an emulator's log: how far each picture is off,
// 0 to 255, how long the processor took for it, then PASS or FAIL. The log also has a line
// before each job for the graphics chip, with the addresses as the chip gets them, and for a
// picture that is off a map of where, and the worst pixel.
//
// Azahar's software renderer doesn't smooth textures. The first picture finds that out, and
// then the others are judged against pictures without smoothing as well.
//
// It has the renderer and the shader in it, but not the game's own picture loop with its
// interrupts, which needs the game's disc.
#include <xd_host.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "render.h"
#ifdef XD_ON_PC
#include "on_pc.h"
#else
#include "graphics_shbin.h"
#endif
#include "../scene_parts.h"

// What the command player and the system layer do for the renderer in the game.
void xd_gp_token(uint16_t, bool) {}
void xd_gp_finish() {}
void xd_gp_drawn() {}
extern "C" int64_t xd_host_ticks(void) { return int64_t(osGetTime()) * (XD_TICKS_PER_SEC / 1000); }
extern "C" int xd_time_in(int) { return 0; }
extern "C" void xd_progress_line(const char*, const char*) {}
extern "C" void xd_progress_picture(unsigned) {}
extern "C" void xd_host_wait(int64_t) { gspWaitForVBlank(); }

namespace {

constexpr int PICTURES = 12;
constexpr int CLOSE = 10;  // of 255: as the test on the PC has it
constexpr int ACROSS = 10, DOWN = 6;  // fields of the map, 32 by 40 pixels each

void log(const char* text) { svcOutputDebugString(text, s32(strlen(text))); }
void say(const char* text) {
  printf("%s\n", text);
  log(text);
}

int s_badAddresses;
// Before each job for the chip. An address of 0 is one that the chip can't reach.
void job(const char* what, const void* from, const void* to, int w, int h) {
  char line[120];
  const u32 a = osConvertVirtToPhys(from), b = osConvertVirtToPhys(to);
  snprintf(line, sizeof line, "  %s: %08lX to %08lX, %d by %d%s", what, (unsigned long)a, (unsigned long)b, w, h, a && b ? "" : " NO ADDRESS");
  log(line);
  s_badAddresses += !a || !b;
}

struct Apart {
  double mean = 0;
  int worst = 0, off = 0, x = 0, y = 0;
  painter::Rgba want = {0, 0, 0, 255}, got = {0, 0, 0, 255};  // at the worst pixel
  int field[DOWN][ACROSS] = {};
  bool bad() const { return mean >= 1.5 || off >= 768; }
};
// The picture as it lies in memory: 400 columns of 240 pixels from the bottom up, blue first.
void compare(const u8* shown, const painter::Painter& p, Apart& a) {
  for (int y = 0; y < 240; y++)
    for (int x = 0; x < 400; x++) {
      const u8* g = shown + ((x * 240) + 239 - y) * 3;
      painter::Rgba w = {0, 0, 0, 255};  // black on both sides
      if (x >= 40 && x < 360) {
        const size_t i = size_t(y * 320 + x - 40);
        if (p.unsure[i]) continue;
        w = p.color[i];
      }
      const int e = std::max({std::abs(g[2] - w.r), std::abs(g[1] - w.g), std::abs(g[0] - w.b)});
      a.mean += e;
      if (e > a.worst) { a.worst = e; a.x = x; a.y = y; a.want = w; a.got = {g[2], g[1], g[0], 255}; }
      a.off += e > CLOSE;
      a.field[y / 40][x / 40] += e > CLOSE;
    }
  a.mean /= 240 * 400;
}

__attribute__((noinline)) void judge(const char* name, const Apart& a, unsigned ms) {
  char line[120];
  snprintf(line, sizeof line, "%s: mean %.2f worst %d off %d, %u ms%s", name, a.mean, a.worst, a.off, ms, a.bad() ? " FAIL" : "");
  say(line);
  if (!a.bad()) return;
  snprintf(line, sizeof line, "  worst at %d,%d: %d %d %d instead of %d %d %d", a.x, a.y, a.got.r, a.got.g, a.got.b, a.want.r, a.want.g, a.want.b);
  log(line);
  log("  pixels off in each 40 by 40, top left first:");
  for (auto& row : a.field) {
    int n = 0;
    for (int v : row) n += snprintf(line + n, sizeof line - size_t(n), " %4d", v);
    log(line);
  }
}

// Plays what the painter has written, waits for the picture and returns its pixels, or null.
const u8* show(xdr::Renderer& renderer, painter::Painter& p, const uint8_t* sky, const uint8_t* television, unsigned& ms) {
  p.copy({0, 0, 640, 480, false, true, 0, true, television, {sky[0], sky[1], sky[2], sky[3]}});
  const uint64_t from = osGetTime();
  renderer.play(p.out.b.data(), uint32_t(p.out.b.size()));
  ms = unsigned(osGetTime() - from);
  p.out = painter::Bytes();
  while (renderer.drawing()) gspWaitForVBlank();
  log("  drawn");
  renderer.screen.show(television);
  const u8* shown = renderer.screen.pixels(television);
  if (shown) GSPGPU_InvalidateDataCache(shown, 240 * 400 * 3);
  else say("  no picture was kept FAIL");
  return shown;
}

// One large texture of few pixels, smoothed. Sets painter::smoothing by what comes out.
__attribute__((noinline)) bool first(xdr::Renderer& renderer, scenes::Room& room, const uint8_t* television) {
  log("first picture");
  const auto paint = [&] {
    painter::Look k;
    k.px.z_test = k.px.z_write = false;
    k.stages("000t/000t0");
    k.map[0] = &room.skin;
    room.p.flat();
    room.p.place(320, 240, -50);
    room.p.draw(painter::quad(640, 480, 0.5), k);
  };
  // copy() clears the painter's picture, so each of the two is compared as soon as it is there.
  paint();
  auto with = std::make_unique<Apart>(), without = std::make_unique<Apart>();
  const auto smooth = room.p.color;
  unsigned ms;
  const u8* shown = show(renderer, room.p, room.sky, television, ms);
  if (!shown) return false;
  room.p.color = smooth;
  compare(shown, room.p, *with);
  painter::smoothing = false;
  paint();
  room.p.out = painter::Bytes();
  compare(shown, room.p, *without);
  painter::smoothing = with->mean <= without->mean;
  for (auto& c : room.p.color) c = {room.sky[0], room.sky[1], room.sky[2], room.sky[3]};
  judge("first", painter::smoothing ? *with : *without, ms);
  if (!painter::smoothing) say("Textures aren't smoothed here (Azahar's\nsoftware renderer), nor in what is wanted");
  return !(painter::smoothing ? *with : *without).bad();
}

__attribute__((noinline)) bool picture(xdr::Renderer& renderer, scenes::Room& room, const uint8_t* television, int f) {
  char name[16];
  snprintf(name, sizeof name, "%2d", f);
  log(name);
  room.frame(f);
  auto wanted = std::make_unique<painter::Painter>();
  wanted->color = room.p.color;
  wanted->unsure = room.p.unsure;
  unsigned ms;
  const u8* shown = show(renderer, room.p, room.sky, television, ms);
  if (!shown) return false;
  auto a = std::make_unique<Apart>();
  compare(shown, *wanted, *a);
  judge(name, *a, ms);
  return !a->bad();
}

// The number of pictures that failed. Every one is judged, whatever became of those before.
__attribute__((noinline)) int pictures(xdr::Renderer& renderer) {
  renderer.screen.black(false);
  auto room = std::make_unique<scenes::Room>();
  room->written = [&](const void* p, size_t n) { renderer.memoryChanged(p, n); };
  uint8_t* television[2] = {scenes::gameMemory(std::vector<uint8_t>(64)), scenes::gameMemory(std::vector<uint8_t>(64))};
  say("Room, seen through the renderer");
  int failed = !first(renderer, *room, television[1]);
  for (int f = 0; f < PICTURES && aptMainLoop(); f++) failed += !picture(renderer, *room, television[f & 1], f);
  const auto& n = renderer.stats;
  char line[120];
  if (n.noPlan || n.noState || n.noTexture || n.noMemory) {
    failed++;
    snprintf(line, sizeof line, "left out: plan %u state %u texture %u memory %u", unsigned(n.noPlan), unsigned(n.noState), unsigned(n.noTexture), unsigned(n.noMemory));
    say(line);
  }
  if (s_badAddresses) {
    failed++;
    snprintf(line, sizeof line, "%d jobs with an address of 0", s_badAddresses);
    say(line);
  }
  snprintf(line, sizeof line, "GRAPHICS TEST %s: %d failed", failed ? "FAIL" : "PASS", failed);
  say(line);
  printf("START leaves.\n");
  while (aptMainLoop()) {
    hidScanInput();
    if (hidKeysDown() & KEY_START) break;
    gspWaitForVBlank();
  }
  for (uint8_t* p : television) linearFree(p);
  return failed;
}

}  // namespace

// Without this it would get 32 KB, which is enough (on_pc.cpp runs it on that) but not by much.
extern "C" { u32 __stacksize__ = 0x10000; }

int main() {
  gfxInitDefault();
  consoleInit(GFX_BOTTOM, nullptr);
  C3D_Init(0x80000);
  static xdr::Renderer renderer;
  renderer.screen.tell = job;
  const bool ready = renderer.init(graphics_shbin, uint32_t(graphics_shbin_size), xdr::RenderConfig());
  if (!ready) say("GRAPHICS TEST INVALID: could not be set up");
  const int failed = ready ? pictures(renderer) : 1;
  renderer.exit();
  C3D_Fini();
  gfxExit();
  return failed;
}
