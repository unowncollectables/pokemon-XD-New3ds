// Draws the made-up room of scene_parts.h on the 3DS, or in an emulator, through the whole
// renderer, and checks the pixels of every picture against a software GameCube's.
// Uses nothing from the game. NOT RUN YET on a 3DS or in an emulator; on_pc.cpp runs it on a PC.
//
// Top screen: the room. Bottom screen, and an emulator's log: how far each picture is off,
// 0 to 255, how long the processor took for it, then PASS or FAIL.
//
// It has the renderer and the shader in it, but not the game's own picture loop with its
// interrupts, which needs the game's disc.
#include <xd_host.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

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
extern "C" void xd_host_wait(int64_t) { gspWaitForVBlank(); }

namespace {

constexpr int PICTURES = 12;
constexpr int CLOSE = 10;  // of 255: as the test on the PC has it

void say(const char* text) {
  printf("%s\n", text);
  svcOutputDebugString(text, s32(strlen(text)));
}

struct Apart { double mean; int worst, off; };
// The picture as it lies in memory: 400 columns of 240 pixels from the bottom up, blue first.
Apart compare(const u8* shown, const std::vector<painter::Rgba>& want, const std::vector<bool>& unsure) {
  Apart a = {};
  for (int y = 0; y < 240; y++)
    for (int x = 0; x < 400; x++) {
      const u8* g = shown + ((x * 240) + 239 - y) * 3;
      painter::Rgba w = {0, 0, 0, 255};  // black on both sides
      if (x >= 40 && x < 360) {
        const size_t i = size_t(y * 320 + x - 40);
        if (unsure[i]) continue;
        w = want[i];
      }
      const int e = std::max({std::abs(g[2] - w.r), std::abs(g[1] - w.g), std::abs(g[0] - w.b)});
      a.mean += e;
      a.worst = std::max(a.worst, e);
      a.off += e > CLOSE;
    }
  a.mean /= 240 * 400;
  return a;
}

}  // namespace

// Without this it would get 32 KB, which is enough (on_pc.cpp runs it on that) but not by much.
extern "C" { u32 __stacksize__ = 0x10000; }

int main() {
  gfxInitDefault();
  consoleInit(GFX_BOTTOM, nullptr);
  C3D_Init(0x80000);
  static xdr::Renderer renderer;
  char line[96];
  const bool ready = renderer.init(graphics_shbin, uint32_t(graphics_shbin_size), xdr::RenderConfig());
  if (!ready) say("GRAPHICS TEST INVALID: could not be set up");
  int failed = 0;
  if (ready) {
    renderer.screen.black(false);
    scenes::Room room;
    room.written = [](const void* p, size_t n) { renderer.memoryChanged(p, n); };
    uint8_t* television[2] = {scenes::gameMemory(std::vector<uint8_t>(64)), scenes::gameMemory(std::vector<uint8_t>(64))};
    say("Room, seen through the renderer");
    for (int f = 0; f < PICTURES && aptMainLoop(); f++) {
      room.frame(f);
      const std::vector<painter::Rgba> want = room.p.color;
      const std::vector<bool> unsure = room.p.unsure;
      const uint8_t* s = room.sky;
      room.p.copy({0, 0, 640, 480, false, true, 0, true, television[f & 1], {s[0], s[1], s[2], s[3]}});
      const uint64_t from = osGetTime();
      renderer.play(room.p.out.b.data(), uint32_t(room.p.out.b.size()));
      const unsigned ms = unsigned(osGetTime() - from);
      room.p.out = painter::Bytes();
      while (renderer.drawing()) gspWaitForVBlank();
      renderer.screen.show(television[f & 1]);
      const u8* shown = renderer.screen.pixels(television[f & 1]);
      GSPGPU_InvalidateDataCache(shown, 240 * 400 * 3);
      const Apart a = compare(shown, want, unsure);
      const bool bad = a.mean >= 1.5 || a.off >= 768;
      failed += bad;
      snprintf(line, sizeof line, "%2d: mean %.2f worst %d off %d, %u ms%s", f, a.mean, a.worst, a.off, ms, bad ? " FAIL" : "");
      say(line);
    }
    const auto& n = renderer.stats;
    if (n.noPlan || n.noState || n.noTexture || n.noMemory || n.listFull) {
      failed++;
      snprintf(line, sizeof line, "left out: plan %u state %u texture %u memory %u list %u", unsigned(n.noPlan), unsigned(n.noState), unsigned(n.noTexture), unsigned(n.noMemory), unsigned(n.listFull));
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
  }
  renderer.exit();
  C3D_Fini();
  gfxExit();
  return failed || !ready;
}
