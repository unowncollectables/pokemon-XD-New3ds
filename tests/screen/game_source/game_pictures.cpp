// The game's own drawing code on the whole graphics part: its layers record commands
// through its graphics library, its picture loop plays them from break point to break
// point, and the simulated 3DS shows the result. This side works out from the scene's
// numbers alone what each picture has to be.
#include <xd_system.h>

#include <cmath>
#include <functional>
#include <string>

#include "../scenes.h"
#include "fake_disc.h"
#include "game_scene.h"
#include "gfx_start.h"

using namespace scenes;
using painter::Rgba;

extern "C" {
void VIWaitForRetrace(void);
void xd_dol_allow_any(void);
void OSReport(const char*, ...);

// Memory for the game, where a 3DS program has it or near it.
void* t_alloc(size_t size, size_t align, int low) {
  static uintptr_t next = 0x34000000;
  void* p = nullptr;
  if (low) {
    size = (size + 4095) & ~size_t(4095);
    p = mmap(reinterpret_cast<void*>(next), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != reinterpret_cast<void*>(next)) std::exit(2);
    next += size;
    return p;
  }
  if (posix_memalign(&p, align < 16 ? 16 : align, size ? size : 1)) std::exit(2);
  return memset(p, 0, size);
}
void t_free(void* p, int low) { if (!low) free(p); }
void t_print(const char* s) { if (std::getenv("XD_LOG")) std::printf("%s", s); }
void t_stop(const char* s, int) { std::printf("stopped: %s\n", s); std::exit(1); }
void t_fatal(const char* s) { t_stop(s, 1); }
void t_exit_call(int, uint32_t) { std::exit(1); }
void t_not_ours(const char* name) { std::printf("the game called %s, which this test hasn't\n", name); std::exit(1); }
int t_checks;
void t_failed(const char* file, int line, const char* what, long long, long long) { std::printf("%s:%d: %s\n", file, line, what); std::exit(1); }

static int slow = 3, waited;
void __real_xd_host_wait(int64_t until);
void __wrap_xd_host_wait(int64_t until) {
  if (!chip::idle() && ++waited >= slow) { waited = 0; chip::finish(); }
  __real_xd_host_wait(until);
}
}

static std::vector<char> shader(4);
XdGraphicsHost xd_graphics_host() { return {shader.data(), 4, nullptr}; }

// ---- What the picture has to be, 320 by 240.

struct Canvas {
  std::vector<Rgba> px, copy;
  std::vector<double> depth;
  std::vector<bool> unsure;
};
static std::vector<std::function<void(Canvas&)>> steps[2];
static Rgba background = {0, 0, 0, 255};

static uint8_t mix(double v) { return uint8_t(std::lround(std::max(0.0, std::min(255.0, v)))); }

void want_rect(int pass, float x, float y, float w, float h, const unsigned char color[4], int blend) {
  const Rgba c = {color[0], color[1], color[2], color[3]};
  steps[pass].push_back([=](Canvas& v) {
    for (int py = int(y / 2); py < (y + h) / 2; py++)
      for (int px = int(x / 2); px < (x + w) / 2; px++) {
        Rgba& d = v.px[size_t(py * 320 + px)];
        const double a = c.a / 255.0;
        if (blend == 0) d = c;
        else if (blend == 1) d = {mix(d.r + (c.r - d.r) * a), mix(d.g + (c.g - d.g) * a), mix(d.b + (c.b - d.b) * a), 255};
        else d = {mix(d.r + c.r), mix(d.g + c.g), mix(d.b + c.b), 255};
      }
  });
}

unsigned test_texel(int x, int y) {
  const bool light = (x / 16 + y / 8) & 1;
  return light ? 0xF0E0B0FFu : (unsigned(40 + x * 2) << 24 | unsigned(30 + y * 4) << 16 | 0x80FF);
}

void want_picture(int pass, float x, float y, float w, float h, int screen) {
  steps[pass].push_back([=](Canvas& v) {
    const int tw = screen ? 320 : 64, th = screen ? 240 : 32;
    auto at = [&](int i, int k) {
      i = std::max(0, std::min(tw - 1, i));
      k = std::max(0, std::min(th - 1, k));
      if (screen) return v.copy[size_t(k * 320 + i)];
      const unsigned t = test_texel(i, k);
      return Rgba{uint8_t(t >> 24), uint8_t(t >> 16), uint8_t(t >> 8), 255};
    };
    for (int py = int(y / 2); py < (y + h) / 2; py++)
      for (int px = int(x / 2); px < (x + w) / 2; px++) {
        const double s = (px * 2 + 1 - x) / w * tw - 0.5, t = (py * 2 + 1 - y) / h * th - 0.5;
        const int i = int(std::floor(s)), k = int(std::floor(t));
        const Rgba a = at(i, k), b = at(i + 1, k), c = at(i, k + 1), d = at(i + 1, k + 1);
        const double fs = s - i, ft = t - k;
        auto two = [&](uint8_t p, uint8_t q, uint8_t r, uint8_t u) { return mix((p * (1 - fs) + q * fs) * (1 - ft) + (r * (1 - fs) + u * fs) * ft); };
        const size_t n = size_t(py * 320 + px);
        v.px[n] = {two(a.r, b.r, c.r, d.r), two(a.g, b.g, c.g, d.g), two(a.b, b.b, c.b, d.b), 255};
        // Where neighbours are far apart, how the edge falls depends on halves of a texel:
        // the copy has 320 columns here and 640 on the console.
        auto apart = [&](const Rgba& p) { return std::abs(p.r - a.r) + std::abs(p.g - a.g) + std::abs(p.b - a.b) > 40; };
        v.unsure[n] = screen && (apart(b) || apart(c) || apart(d));
      }
  });
}

void want_quad(int pass, const Quad3* quad, const unsigned char color[4], float scaleX, float scaleY) {
  const Quad3 q = *quad;
  const Rgba c = {color[0], color[1], color[2], 255};
  steps[pass].push_back([=](Canvas& v) {
    const float *a = q.along, *b = q.down, *o = q.corner;
    const double n[3] = {double(a[1]) * b[2] - double(a[2]) * b[1], double(a[2]) * b[0] - double(a[0]) * b[2], double(a[0]) * b[1] - double(a[1]) * b[0]};
    for (int py = 0; py < 240; py++) for (int px = 0; px < 320; px++) {
      // Along the line of sight through the pixel's middle, and close round it.
      int inside = 0;
      double far = 0;
      for (int k = 0; k < 5; k++) {
        const double ox = k == 1 ? -.6 : k == 2 ? .6 : 0, oy = k == 3 ? -.6 : k == 4 ? .6 : 0;
        const double d[3] = {(px + .5 + ox - 160) / 160 / scaleX, (120 - (py + .5 + oy)) / 120 / scaleY, -1};
        const double down = n[0] * d[0] + n[1] * d[1] + n[2] * d[2];
        if (std::fabs(down) < 1e-9) continue;
        const double t = (n[0] * o[0] + n[1] * o[1] + n[2] * o[2]) / down;
        const double e[3] = {t * d[0] - o[0], t * d[1] - o[1], t * d[2] - o[2]};
        const double s = (e[0] * a[0] + e[1] * a[1] + e[2] * a[2]) / 4, r = (e[0] * b[0] + e[1] * b[1] + e[2] * b[2]) / 4;
        const bool in = t > 0 && s >= 0 && s <= 1 && r >= 0 && r <= 1;
        if (k == 0) far = in ? t : 0;
        inside += in;
      }
      const size_t i = size_t(py * 320 + px);
      if (inside && inside < 5) v.unsure[i] = true;
      if (far <= 0 || far > v.depth[i]) continue;
      v.depth[i] = far;
      v.px[i] = c;
    }
  });
}

void want_copy(int pass) { steps[pass].push_back([](Canvas& v) { v.copy = v.px; }); }

int main(int argc, char** argv) {
  testName = "game";
  if (argc < 2 || !sim::loadShader(argv[1])) { std::printf("usage: game_pictures graphics.v.pica\n"); return 2; }
  console();
  fake_disc(DISC_FOLDER);
  xd_dol_allow_any();
  xd_config c = {};
  c.game_dir = "game";
  c.save_dir = "save";
  c.arena_bytes = 0x1000000;
  xd_system_init(&c);
  scene_start();
  double worst = 0;
  long most = 0;
  unsigned short before = 0;
  for (int f = 0; f < 10; f++) {
    slow = f % 4 + 1;
    scene_frame(f);
    Canvas v;
    v.px.assign(320 * 240, background);
    v.unsure.assign(v.px.size(), false);
    v.depth.assign(v.px.size(), 1e9);
    for (auto& pass : steps) { for (auto& step : pass) step(v); pass.clear(); }
    background = {20, uint8_t(40 + 10 * f), 70, 255};
    const unsigned short mark = scene_mark();
    CHECK(mark != before, "every picture has its own mark");
    before = mark;
    const long shown = chip::count.presents;
    int n = 0;
    while ((!scene_mark_passed(mark) || chip::count.presents == shown) && n++ < 200) VIWaitForRetrace();
    CHECK(scene_mark_passed(mark), "the game sees its mark");
    CHECK(chip::count.presents != shown, "and the picture is shown");
    VIWaitForRetrace();
    VIWaitForRetrace();
    const Difference d = compare(chip::screen(), v.px, v.unsure, 10, ("game-" + std::to_string(f)).c_str());
    // The game leaves out a setting that it thinks the console has. In the very first picture that is
    // wrong for the first list played, since the setting was recorded in the second: its stream
    // for the first list has no projection, so on a console those shapes would be missing too.
    if (f) CHECK(d.far < 40 && d.mean < 1, "picture %d: %ld pixels off, mean %.2f", f, d.far, d.mean);
    if (!f) continue;
    worst = std::max(worst, d.mean);
    most = std::max(most, d.far);
  }
  // As fast as it can: the game waits by itself for the picture before.
  const uint32_t from = xd_graphics()->stats.frames;
  for (int f = 0; f < 20; f++) { scene_frame(f); steps[0].clear(); steps[1].clear(); }
  for (int i = 0; i < 20; i++) VIWaitForRetrace();
  CHECK(xd_graphics()->stats.frames - from == 20, "20 more pictures, not %u", xd_graphics()->stats.frames - from);
  std::printf("30 pictures; of the 9 compared, at most %ld of 76800 pixels off and on average %.2f of 255\n", most, worst);
  uint32_t size;
  const uint32_t used = xd_irq_stack_used(&size);
  std::printf("%u of %u bytes of the interrupts' stack used\n", used, size);
  CHECK(used < size / 2, "%u bytes of the interrupts' stack used", used);
  xd_graphics_stop();
  CHECK(chip::videoMemoryInUse == 0, "video memory is given back");
  return result();
}
