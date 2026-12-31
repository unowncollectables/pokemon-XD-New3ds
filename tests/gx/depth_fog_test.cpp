// Depth and fog together: the geometry and the materials part draw into one
// simulated 3DS, and the result is held against the GameCube's own sums.
//
// The commands go in as the game would write them. Geometry picks the depth map
// and sets it; materials read the fog and depth registers from the same stream,
// and build the fog table from the map that geometry picked. Then random points
// of the drawn triangles are followed through both machines:
//   * fog: the table read at the depth the PICA200 stores there, against the
//     GameCube's formula at the depth its rasteriser gives;
//   * order: the compare function that materials set, on the two stored depths,
//     against the game's compare function on the two GameCube depths.
#include <algorithm>
#include <array>

#include "mat_citro3d.h"
#include "mat_regs.h"
#include "mock_state.h"
#include "rig.h"

using namespace xdgx;

// The GameCube's side, in whole 24-bit depths as the chip has them.
struct GxFogRegs { double a; uint32_t bMag, bShift; double c; uint32_t type; bool ortho; };

static int gxDepth24(double gx) { return int(std::min(16777215.0, std::max(0.0, gx * 16777215.0))); }

static double gxFog(const GxFogRegs& f, int z) {
  const double eye = f.ortho ? f.a * z / 16777216.0 : f.a * 16777216.0 / (double(f.bMag) - double(z >> f.bShift));
  const double x = std::min(1.0, std::max(0.0, eye - f.c));
  switch (f.type) {
    case 4: return 1 - std::exp2(-8 * x);
    case 5: return 1 - std::exp2(-8 * x * x);
    case 6: return std::exp2(-8 * (1 - x));
    case 7: return std::exp2(-8 * (1 - x) * (1 - x));
    default: return x;
  }
}

// The registers keep a number with 11 bits after the point.
static double cut(double v, uint32_t* bits) {
  const float f = float(v);
  uint32_t u;
  std::memcpy(&u, &f, 4);
  u &= 0xFFFFF000u;
  *bits = u >> 12;
  float back;
  std::memcpy(&back, &u, 4);
  return back;
}

// Fog between two distances for a camera from `n` to `f`, as register writes.
static GxFogRegs setFog(Bytes& s, uint32_t type, bool ortho, double start, double end, double n, double f) {
  GxFogRegs r{};
  r.type = type;
  r.ortho = ortho;
  uint32_t a, c;
  if (ortho) {
    r.a = cut((f - n) / (end - start), &a);
    r.c = cut((start - n) / (end - start), &c);
  } else {
    // distance = f n / ((f - n) (B - depth)) with B = f / (f - n); B is kept as a whole number and a shift.
    double b = f / (f - n);
    while (b >= 1) { b /= 2; r.bShift++; }
    r.bMag = uint32_t(b * 16777216.0 + 0.5);
    r.a = cut(f * n / (f - n) / (end - start) / double(1u << r.bShift), &a);
    r.c = cut(start / (end - start), &c);
  }
  s.bp(0xEE, a);
  s.bp(0xEF, r.bMag);
  s.bp(0xF0, r.bShift);
  s.bp(0xF1, c | uint32_t(ortho) << 20 | type << 21);
  s.bp(0xF2, 0x102030);
  return r;
}

// GameCube and PICA200 number the compare functions differently.
static bool gxPass(uint32_t f, int now, int old) { const int s = now < old ? 1 : now == old ? 2 : 4; return f & uint32_t(s); }
static bool picaPass(uint32_t f, double now, double old) {
  switch (f) {
    case GPU_NEVER: return false;
    case GPU_EQUAL: return now == old;
    case GPU_NOTEQUAL: return now != old;
    case GPU_LESS: return now < old;
    case GPU_LEQUAL: return now <= old;
    case GPU_GREATER: return now > old;
    case GPU_GEQUAL: return now >= old;
    default: return true;
  }
}

// One finished draw with all that is needed to follow a point through both machines.
struct Layer {
  sim::Draw d;
  ref::Xform x;
  std::vector<std::array<double, 3>> pos;  // as given to the GameCube, in drawing order
  GxFogRegs fog;
  uint32_t gxFunc = 0, picaFunc = 0;
  C3D_FogLut table;
  uint32_t notes = 0;
};

struct World final : BatchConsumer {
  GeoCitro3d c3d;
  MatRegs regs;
  std::vector<Layer> layers;
  void bindUnits(const GpuState&, UnitBinding[kTexUnits]) override {}
  void onBp(uint8_t reg, uint32_t v) override { regs.write(uint32_t(reg) << 24 | v); }
  bool draw(const GpuState& st, const DrawBatch& b, int) override {
    // The same stream told both halves about depth.
    MatPlan plan;
    std::memset(&plan, 0, sizeof plan);
    plan.num_passes = 1;
    plan.pass[0].num_stages = 1;
    MatDrawList list;
    CHECK(mat_state_plan(regs.pixel(), plan, &list) && list.num == 1, "pixel state");
    mat_c3d_draw_state(plan.pass[0], list.draw[0].px, 0);
    Layer l;
    const GxFog fog = regs.fog(b.depth.p4, b.depth.p5);
    mat_c3d_fog_table(&l.table, fog, b.depth);
    mat_c3d_fog(&l.table, fog, FOG_NORMAL);
    CHECK(mock.ztest == bool(st.bp.reg[0x40] & 1) && mock.fog_mode == GPU_FOG && mock.fog_color == 0x302010, "depth test, fog on, fog colour");
    const size_t before = sim::draws.size();
    CHECK(c3d.draw(b) && sim::draws.size() == before + 1, "drawn");
    l.d = sim::draws.back();
    l.picaFunc = mock.zfunc;
    l.gxFunc = st.bp.reg[0x40] >> 1 & 7;
    l.notes = b.notes;
    layers.push_back(std::move(l));
    return false;
  }
};

struct Point { double gx, stored; const Layer* l; };

// A random point of a random triangle, by the screen, on both machines.
static Point follow(const Layer& l, Rng& r) {
  const size_t t = r.u(uint32_t(l.d.idx.size() / 3)) * 3;
  double b[3] = {r.f(0, 1), r.f(0, 1), 0};
  if (b[0] + b[1] > 1) { b[0] = 1 - b[0]; b[1] = 1 - b[1]; }
  b[2] = 1 - b[0] - b[1];
  double zw = 0, invW = 0, gx = 0;
  for (size_t k = 0; k < 3; k++) {
    const sim::Out& o = l.d.v[t + k];
    zw += b[k] * o.pos[2] / o.pos[3];
    invW += b[k] / o.pos[3];
    double e[3], c[4], s[3];
    l.x.eye(l.x.posRow, l.pos[t + k].data(), e);
    l.x.clip(e, c);
    l.x.screen(c, s);
    gx += b[k] * s[2];
  }
  return {gx, sim::storedDepth(l.d, zw, 1 / invW), &l};
}

struct Scene {
  World w;
  GeometryFrontEnd front{w};
  ref::Format f;
  Rng r;
  explicit Scene(uint32_t seed) : r(seed) {
    f.fetchClr[0] = 1;
    uint32_t dummy = 0;
    if (!w.c3d.init(&dummy, 4)) { std::printf("shader setup failed\n"); std::exit(1); }
  }
  ~Scene() { front.dropCache(); w.c3d.exit(); }
  void feed(const Bytes& b) { front.reader.feed(b.b.data(), b.b.size()); }
  void clear() { Bytes s; s.bp(0x40, 0x17); s.bp(0x49, 0); s.bp(0x4A, 639u | 527u << 10); s.bp(0x52, 1u << 11); feed(s); w.layers.clear(); }

  // Triangles given by distance ahead; `flat` puts all corners at the first one's.
  const Layer& draw(const ref::Xform& x, const GxFogRegs& fog, const Bytes& fogBytes, uint32_t func, bool write, double lo, double hi, bool flat, int tris = 3) {
    Bytes s;
    f.registers(s);
    x.registers(s);
    s.bp(0x20, 342u << 12 | 342u); s.bp(0x21, (342u + 639) << 12 | (342u + 479)); s.bp(0x59, 171u << 10 | 171u); s.bp(0x00, 0);
    s.bp(0x40, 1u | func << 1 | uint32_t(write) << 4);
    s.bp(0x41, 0x18); s.bp(0xF3, 7u << 16 | 7u << 19);
    s.b.insert(s.b.end(), fogBytes.b.begin(), fogBytes.b.end());
    std::vector<std::array<double, 3>> pos;
    s.u8(0x90); s.u16(uint32_t(tris * 3));
    double d = 0;
    for (int i = 0; i < tris * 3; i++) {
      if (!flat || i == 0) d = lo * std::pow(hi / lo, r.f(0, 1));  // as many near ones as far ones
      const double spread = x.ortho ? 300 : d * 0.4;
      std::array<float, 3> p = {float(r.f(-spread, spread)), float(r.f(-spread, spread)), float(-d)};
      for (float v : p) s.f32(v);
      s.u32(0xFFFFFFFF);
      pos.push_back({p[0], p[1], p[2]});
    }
    const size_t n = w.layers.size();
    feed(s);
    front.flush();
    CHECK(w.layers.size() == n + 1 && w.layers.back().d.idx.size() == pos.size(), "one draw of %zu corners", pos.size());
    Layer& l = w.layers.back();
    l.x = x; l.fog = fog; l.pos = pos;
    return l;
  }
};

static ref::Xform eyeSpace() {
  ref::Xform x;
  for (int s = 0; s < 10; s++) for (int i = 0; i < 3; i++) x.pos[s * 3 + i][i] = 1;
  x.numGens = 0;
  return x;
}
static ref::Xform lens(double n, double f) {
  ref::Xform x = eyeSpace();
  x.p[0] = 1.5; x.p[2] = 2; x.p[4] = -n / (f - n); x.p[5] = -f * n / (f - n);
  return x;
}
static ref::Xform sheet(double f) {  // the game's 2D layers: 640 x 480, depth from 0 to f
  ref::Xform x = eyeSpace();
  x.ortho = true;
  x.p[0] = 1.0 / 320; x.p[2] = 1.0 / 240; x.p[4] = -1 / f; x.p[5] = -1;
  return x;
}

struct Tally { double worst = 0, sum = 0; long n = 0, compared = 0; };

static void checkFog(const Layer& l, Rng& r, Tally& t, double limit, const char* what) {
  for (int k = 0; k < 60; k++) {
    const Point p = follow(l, r);
    if (p.gx < 0 || p.gx > 1) continue;  // cut off by the near or far plane
    // Far away, one step of the GameCube's own depth is many units long and its fog
    // moves in jumps. Anything within three such steps is as right as it is.
    const int z = gxDepth24(p.gx);
    const double want = gxFog(l.fog, z), lo = gxFog(l.fog, z - 3), hi = gxFog(l.fog, z + 3), got = 1 - mat_fog_lookup(l.table.data, float(p.stored));
    const double e = std::max({lo - got, got - hi, 0.0}) * 255;
    t.worst = std::max(t.worst, e); t.sum += e; t.n++;
    CHECK(e <= limit, "%s: fog %.1f, the GameCube has %.1f of 255 (type %u)", what, got * 255, want * 255, l.fog.type);
  }
}
// `now` is drawn over `old`. Points closer together than either machine can tell apart are left out.
static void checkOrder(const Layer& now, const Layer& old, Rng& r, Tally& t, const char* what) {
  for (int k = 0; k < 60; k++) {
    const Point a = follow(now, r), b = follow(old, r);
    if (a.gx < 0 || a.gx > 1 || b.gx < 0 || b.gx > 1) continue;
    const int za = gxDepth24(a.gx), zb = gxDepth24(b.gx);
    if (std::abs(za - zb) < 8 || std::fabs(a.stored - b.stored) < 3e-5 * std::max(a.stored, b.stored)) continue;
    t.compared++;
    CHECK(gxPass(now.gxFunc, za, zb) == picaPass(now.picaFunc, a.stored, b.stored), "%s: function %u, depths %d over %d stored as %.7g over %.7g", what, now.gxFunc, za, zb, a.stored, b.stored);
  }
}

int main(int argc, char** argv) {
  if (argc < 2 || !sim::loadShader(argv[1])) { std::printf("usage: depth_fog_test geo.v.pica\n"); return 2; }
  const struct { double n, f; } cams[] = {{1, 1000}, {1, 30000}, {10, 5000}, {0.1, 20000}};
  static const uint32_t types[] = {2, 4, 5, 6, 7};
  Tally fog, order, sprites, spriteFog, sheets;
  for (int rounded = 0; rounded < 2; rounded++) {
    sim::roundTo24 = rounded;
    Scene s(uint32_t(5 + rounded));
    for (int round = 0; round < 800; round++) {
      Rng& r = s.r;
      s.clear();
      const auto cam = cams[r.u(4)];
      const ref::Xform eye = lens(cam.n, cam.f);
      Bytes fb;
      const double start = cam.f * r.f(0, 0.4), end = start + cam.f * r.f(0.2, 0.6);
      const GxFogRegs fr = setFog(fb, types[r.u(5)], false, start, end, cam.n, cam.f);

      // Two things in the scene, the second with a random compare function.
      testName = "scene";
      s.draw(eye, fr, fb, 3, true, cam.n * 1.01, cam.f * 0.99, false);
      s.draw(eye, fr, fb, 1 + r.u(6), true, cam.n * 1.01, cam.f * 0.99, false);
      const Layer &first = s.w.layers[0], &second = s.w.layers[1];
      CHECK(!((first.notes | second.notes) & kNoteDepthMixed), "one projection, nothing to warn of");
      checkFog(first, r, fog, 16, "scene");
      checkFog(second, r, fog, 16, "scene");
      checkOrder(second, first, r, order, "scene");
      for (int k = 0; k < 20; k++) {  // the cleared buffer holds 1
        const Point p = follow(first, r);
        if (p.gx < 0.999999) CHECK(picaPass(first.picaFunc, p.stored, 1.0), "%.9g against the cleared buffer", p.stored);
      }

      // A sprite set into that scene by its GameCube depth, then a sloped sheet.
      testName = "sprite over the scene";
      const double depth = 30000;
      const ref::Xform flat = sheet(depth);
      Bytes sb;
      const double s0 = depth * r.f(0, 0.4);
      const GxFogRegs sr = setFog(sb, types[r.u(5)], true, s0, s0 + depth * r.f(0.2, 0.6), 0, depth);
      const double g = eye.gxDepth(cam.n * 1.01 * std::pow(cam.f / cam.n * 0.95, r.f(0, 1)));
      s.draw(flat, sr, sb, 1 + r.u(6), false, g * depth, g * depth, true);
      CHECK(!(s.w.layers[2].notes & kNoteDepthMixed), "a flat sprite is exact");
      checkOrder(s.w.layers[2], s.w.layers[0], r, sprites, "sprite over the scene");
      checkFog(s.w.layers[2], r, spriteFog, 2, "sprite");
      s.draw(flat, sr, sb, 3, false, depth * 0.2, depth * 0.9, false);
      CHECK(s.w.layers[3].notes & kNoteDepthMixed, "a sloped sheet over the scene is reported");
      {
        // Its nearest and farthest corners still lie where the GameCube would put them in the scene.
        const Layer& l = s.w.layers[3];
        size_t lo = 0, hi = 0;
        for (size_t k = 1; k < l.pos.size(); k++) { if (l.pos[k][2] > l.pos[lo][2]) lo = k; if (l.pos[k][2] < l.pos[hi][2]) hi = k; }
        for (size_t k : {lo, hi}) {
          const double gx = -l.pos[k][2] / depth, want = eye.p[4] / (gx - 1 + eye.p[4]);
          const sim::Out& o = l.d.v[k];
          CHECK(std::fabs(sim::storedDepth(l.d, o.pos[2] / o.pos[3], o.pos[3]) - want) < 2e-4, "end of a sloped sheet at GameCube depth %g", gx);
        }
      }

      // With the buffer to itself a 2D layer keeps its own depth, sloped or not.
      testName = "2D layer after a clear";
      s.clear();
      s.draw(flat, sr, sb, 3, true, depth * 0.05, depth * 0.95, false);
      s.draw(flat, sr, sb, 1 + r.u(6), true, depth * 0.05, depth * 0.95, false);
      CHECK(!((s.w.layers[0].notes | s.w.layers[1].notes) & kNoteDepthMixed), "nothing to warn of");
      checkFog(s.w.layers[0], r, sheets, 16, "2D layer");
      for (int k = 0; k < 60; k++) {
        const Point a = follow(s.w.layers[1], r), b = follow(s.w.layers[0], r);
        if (std::abs(gxDepth24(a.gx) - gxDepth24(b.gx)) < 512) continue;
        sheets.compared++;
        CHECK(gxPass(s.w.layers[1].gxFunc, gxDepth24(a.gx), gxDepth24(b.gx)) == picaPass(s.w.layers[1].picaFunc, a.stored, b.stored), "order in a 2D layer");
      }
      // A camera drawn over that layer without a clear can't be put right; it must say so.
      testName = "scene over a 2D layer";
      s.draw(eye, fr, fb, 3, true, cam.n * 1.01, cam.f * 0.99, false);
      CHECK(s.w.layers[2].notes & kNoteDepthMixed, "reported");
      testName = "partial clear";
      Bytes part;
      part.bp(0x49, 0); part.bp(0x4A, 255u | 255u << 10); part.bp(0x52, 1u << 11);
      s.feed(part);
      s.draw(lens(cam.n * 2, cam.f), fr, fb, 3, true, cam.n * 2.02, cam.f * 0.99, false);
      CHECK(s.w.layers[3].notes & kNoteDepthMixed, "clearing a corner leaves the old depths");
    }
  }
  for (auto& p : sim::problems) { std::printf("  hardware rule broken: %s\n", p.c_str()); failures++; }
  auto line = [](const char* n, const Tally& t) { std::printf("%-26s fog at %ld points, off by %.2f of 255 on average, %.1f at worst; %ld depth tests agree\n", n, t.n, t.n ? t.sum / double(t.n) : 0.0, t.worst, t.compared); };
  line("scene", fog);
  order.worst = 0;
  line("scene, drawn twice", order);
  line("flat sprite over a scene", sprites);
  line("flat sprite, own fog", spriteFog);
  line("2D layer by itself", sheets);
  CHECK(fog.n > 100000 && order.compared > 50000 && sprites.compared > 50000, "enough was compared");
  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
