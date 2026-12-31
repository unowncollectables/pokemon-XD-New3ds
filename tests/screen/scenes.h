// Shared by the picture tests on a PC: memory laid out as the program has it on the 3DS,
// and the comparison of the simulated screen with a picture.
#pragma once
#include <sys/mman.h>

#include <cstdio>
#include <cstdlib>

#include "chip.h"
#include "scene_parts.h"

namespace scenes {

static int failures = 0, checks = 0;
static const char* testName = "";
#define CHECK(c, ...) do { scenes::checks++; if (!(c)) { if (scenes::failures++ < 25) { std::printf("  FAIL %s:%d %s: ", scenes::testName, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

// Most programs have their graphics memory at this address on the 3DS. Texture
// registers have too few bits for it, which the port has to make up for.
constexpr uintptr_t kHeap = 0x30000000;
constexpr size_t kHeapBytes = 64u << 20;

inline void console() {
  void* p = mmap(reinterpret_cast<void*>(kHeap), kHeapBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (p != reinterpret_cast<void*>(kHeap)) { std::printf("no memory at %zx\n", size_t(kHeap)); std::exit(1); }
  sim::useHeap(p, kHeapBytes);
  chip::power();
}

// ---- Pictures as files, to look at when something fails: XD_PICTURES names a folder.
inline void savePicture(const char* name, int w, int h, const std::vector<painter::Rgba>& px) {
  const char* dir = std::getenv("XD_PICTURES");
  if (!dir) return;
  if (FILE* f = std::fopen((std::string(dir) + "/" + name + ".ppm").c_str(), "wb")) {
    std::fprintf(f, "P6 %d %d 255\n", w, h);
    for (auto& p : px) { const uint8_t b[3] = {p.r, p.g, p.b}; std::fwrite(b, 1, 3, f); }
    std::fclose(f);
  }
}

struct Difference { double mean = 0; int worst = 0; long far = 0, compared = 0; std::vector<int> apart; };
// The top screen against a finished picture, which stands in its middle.
inline Difference compare(const chip::Shown& s, const std::vector<painter::Rgba>& want, const std::vector<bool>& unsure, int close, const char* name) {
  Difference d;
  CHECK(s.set, "something is on the screen");
  if (!s.set) return d;
  std::vector<painter::Rgba> got, shades;
  for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) {
    const chip::Pixel p = s.px[size_t(y * 400 + x)];
    if (x < 40 || x >= 360) { CHECK(!p.r && !p.g && !p.b, "black beside the picture at %d,%d", x, y); continue; }
    const painter::Rgba w = want[size_t(y * 320 + x - 40)];
    const int e = unsure[size_t(y * 320 + x - 40)] ? 0 : std::max({std::abs(p.r - w.r), std::abs(p.g - w.g), std::abs(p.b - w.b)});
    d.mean += e;
    d.worst = std::max(d.worst, e);
    d.far += e > close;
    d.apart.push_back(e);
    d.compared++;
    got.push_back({p.r, p.g, p.b, 255});
    const uint8_t m = uint8_t(std::min(255, e * 8));
    shades.push_back({m, m, m, 255});
  }
  d.mean /= double(d.compared);
  savePicture((std::string(name) + "-3ds").c_str(), 320, 240, got);
  savePicture((std::string(name) + "-gamecube").c_str(), 320, 240, want);
  savePicture((std::string(name) + "-apart").c_str(), 320, 240, shades);
  return d;
}

inline int result() {
  for (auto& p : sim::problems) { std::printf("  hardware rule broken: %s\n", p.c_str()); failures++; }
  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}

}  // namespace scenes
