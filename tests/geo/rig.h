// Shared by the test programs: check counting, and the whole path from command
// bytes to the simulated GPU.
#pragma once
#include <cstdio>
#include <cstdlib>

#include "geo_citro3d.h"
#include "geo_frontend.h"
#include "gx_ref.h"
#include "pica_sim.h"

using namespace xdgeo;
using ref::Bytes;
using ref::Rng;

static int failures = 0, checks = 0;
static const char* testName = "";
#define CHECK(c, ...) do { checks++; if (!(c)) { if (failures++ < 25) { std::printf("  FAIL %s:%d %s: ", testName, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

// Draws straight into the simulated GPU, with units bound as the test says.
struct Gpu final : BatchConsumer {
  GeoCitro3d c3d;
  UnitBinding bind[kTexUnits];
  int passes = 1;
  std::vector<uint32_t> notes;
  std::vector<DrawBatch> seen;
  bool keep = false;
  uint32_t failed = 0;
  void bindUnits(const GpuState&, UnitBinding u[kTexUnits]) override { for (int i = 0; i < kTexUnits; i++) u[i] = bind[i]; }
  bool draw(const GpuState&, const DrawBatch& b, int pass) override {
    notes.push_back(b.notes);
    if (keep) seen.push_back(b);
    if (!c3d.draw(b)) failed++;
    return pass + 1 < passes;
  }
  void releaseMesh(const Mesh& m) override { c3d.release(m); }
};

struct Rig {
  Gpu gpu;
  GeometryFrontEnd front;
  explicit Rig(int slots = kMaxSlots) : front(gpu, slots) {
    uint32_t dummy = 0;
    if (!gpu.c3d.init(&dummy, 4)) { std::printf("shader setup failed\n"); std::exit(1); }
  }
  ~Rig() { front.dropCache(); gpu.c3d.exit(); }
  void feed(const Bytes& b) { front.reader.feed(b.b.data(), b.b.size()); }
};

// Image pixel of the simulated GPU, turned back to screen pixels and then to EFB pixels.
static void toEfb(const sim::Draw& d, const sim::Out& o, const ScreenTarget& t, double out[3]) {
  const double w = o.pos[3];
  const double ix = d.vx + (o.pos[0] / w + 1) * d.vw / 2.0, iy = d.vy + (o.pos[1] / w + 1) * d.vh / 2.0;
  const double sx = t.turned ? t.width - iy : ix, sy = t.turned ? t.height - ix : t.height - iy;
  out[0] = (sx - t.dstX) * t.srcW / t.dstW + t.srcX;
  out[1] = (sy - t.dstY) * t.srcH / t.dstH + t.srcY;
  out[2] = 1.0 - (d.depthScale * (o.pos[2] / w) + d.depthOffset);  // reversed depth
}

// Whether triangle `t` of a draw survives the culling the draw asks for.
[[maybe_unused]] static bool survives(const sim::Draw& d, size_t t, double* areaOut = nullptr) {
  double p[3][2];
  for (size_t k = 0; k < 3; k++) { const float* o = d.v[t * 3 + k].pos; p[k][0] = o[0] / o[3] * d.vw; p[k][1] = o[1] / o[3] * d.vh; }
  const double area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
  if (areaOut) *areaOut = area;
  return d.cull == GPU_CULL_NONE || (d.cull == GPU_CULL_FRONT_CCW) != (area > 0);
}
