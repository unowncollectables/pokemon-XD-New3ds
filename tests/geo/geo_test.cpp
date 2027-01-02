// Tests of the geometry half: made-up GameCube draws go in as command bytes and
// come out of a simulated PICA200; every vertex is compared with what the
// GameCube would have put on the screen. No game data, no 3DS needed.
#include <algorithm>
#include <string>

#include "rig.h"

struct Worst { double px = 0, z = 0, tex = 0, clr = 0; long verts = 0; };

static double posBound(const ref::Format& f) {
  static const double top[4] = {255, 128, 65535, 32768};
  return f.posType == 4 ? 50 : std::ldexp(top[f.posType], -f.posFrac);
}

static ref::Xform randomXform(Rng& r, const ref::Format& f) {
  ref::Xform x;
  const double R = 20, bound = posBound(f);
  auto modelview = [&](int row, bool even) {
    double m[3][3];
    ref::rotation(r, m);
    const double k = R / bound;
    double s[3] = {k * r.f(0.5, 1), 0, 0};
    s[1] = even ? s[0] : k * r.f(0.5, 1);
    s[2] = even ? s[0] : k * r.f(0.5, 1);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) x.pos[row + i][j] = m[i][j] * s[j];
    x.pos[row][3] = r.f(-15, 15);
    x.pos[row + 1][3] = r.f(-15, 15);
    x.pos[row + 2][3] = r.f(-120, -60);
    double it[3][3], a[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) a[i][j] = x.pos[row + i][j];
    ref::invTranspose(a, it);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) x.nrm[row + i][j] = it[i][j];
  };
  for (int s = 0; s < 10; s++) modelview(s * 3, r.chance(0.5));
  // Texture matrices in rows 30..59, identity in 60, as GX has it.
  for (int row = 30; row < 60; row++) for (int c = 0; c < 4; c++) x.pos[row][c] = r.f(-1, 1);
  for (int i = 0; i < 3; i++) for (int c = 0; c < 4; c++) x.pos[60 + i][c] = i == c;
  for (int row = 0; row < 60; row++) for (int c = 0; c < 4; c++) x.post[row][c] = r.f(-1, 1);
  for (int k = 0; k < 20; k++) { for (int c = 0; c < 4; c++) x.post[k * 3 + 2][c] = 0; x.post[k * 3 + 2][3] = r.chance(0.7) ? 1 : 2; }
  for (int i = 0; i < 3; i++) for (int c = 0; c < 4; c++) x.post[61 + i][c] = i == c;
  x.posRow = int(r.u(10)) * 3;
  x.numGens = int(r.u(5));
  for (int i = 0; i < 8; i++) {
    auto& g = x.gen[i];
    x.texRow[i] = r.chance(0.5) ? 60 : 30 + int(r.u(10)) * 3;
    const int kind = int(r.u(10));
    if (kind < 6) { int t = int(r.u(8)); for (int k = 0; k < 8 && !f.fetchTex[t]; k++) t = (t + 1) % 8; g.src = 5 + t; g.stq = r.chance(0.2); }
    else if (kind < 8) { g.src = 0; g.abc = true; g.stq = r.chance(0.5); }
    else if (f.fetchNrm) { g.src = 1; g.abc = true; g.stq = true; g.norm = r.chance(0.7); }
    else { g.src = 0; g.abc = true; }
    g.post = r.chance(0.5) ? 61 : int(r.u(20)) * 3;
  }
  x.ortho = r.chance(0.25);
  const double n = 1, fa = r.f(300, 3000);
  if (x.ortho) {
    const double h = r.f(40, 80), w = h * r.f(1, 1.5);
    x.p[0] = 1 / w; x.p[1] = r.f(-0.2, 0.2); x.p[2] = 1 / h; x.p[3] = r.f(-0.2, 0.2);
    x.p[4] = -1 / (fa - n); x.p[5] = -fa / (fa - n);
  } else {
    const double c = 1 / std::tan(r.f(0.3, 0.7));
    x.p[0] = c / r.f(1, 1.6); x.p[1] = r.chance(0.3) ? r.f(-0.2, 0.2) : 0; x.p[2] = c; x.p[3] = r.chance(0.3) ? r.f(-0.2, 0.2) : 0;
    x.p[4] = -n / (fa - n); x.p[5] = -fa * n / (fa - n);
  }
  if (r.chance(0.4)) { x.vx = r.f(-100, 400); x.vy = r.f(-100, 300); x.vw = r.f(20, 640); x.vh = r.f(20, 480); }
  if (r.chance(0.2)) { x.zn = r.f(0, 0.4); x.zf = r.f(0.6, 1); }
  return x;
}

static void fullScissor(Bytes& s) { s.bp(0x20, 342u << 12 | 342u); s.bp(0x21, (342u + 639) << 12 | (342u + 479)); s.bp(0x59, 171u << 10 | 171u); s.bp(0x00, 0); }

// Random draws against the reference. `slots` cuts meshes to fewer matrices.
static Worst fuzz(uint32_t seed, int rounds, int slots, bool strict) {
  Rng r(seed);
  Rig rig(slots);
  Worst w;
  rig.front.verifyCache = true;
  for (int round = 0; round < rounds; round++) {
    const ref::Format f = ref::randomFormat(r);
    const ref::Xform x = randomXform(r, f);
    rig.front.batches.config.target = ScreenTarget::topScreen(640, 480, r.chance(0.5) ? Fit::Pillarbox : Fit::Stretch);
    if (r.chance(0.2)) rig.front.batches.config.target = ScreenTarget::texture(0, 0, 640, 480, 256, 128);
    const ScreenTarget t = rig.front.batches.config.target;

    std::vector<int> posRows, texRows;
    const int palette = 1 + int(r.u(10));
    for (int i = 0; i < palette; i++) posRows.push_back(int(r.u(10)) * 3);
    texRows.push_back(30 + int(r.u(10)) * 3);
    if (r.chance(0.5)) texRows.push_back(60);

    // A list of primitives of one kind family.
    Bytes list;
    std::vector<ref::Vertex> all;
    std::vector<std::array<int, 3>> want;
    const int prims = 1 + int(r.u(4));
    static const int kinds[4] = {0x80, 0x90, 0x98, 0xA0};
    for (int p = 0; p < prims; p++) {
      const int kind = kinds[r.u(4)];
      const int n = int(r.u(24));
      const int first = int(all.size());
      list.u8(uint32_t(kind | f.vat));
      list.u16(uint32_t(n));
      for (int i = 0; i < n; i++) {
        // Repeat earlier vertices often, as real strips do.
        ref::Vertex v = !all.empty() && r.chance(0.4) ? all[r.u(uint32_t(all.size()))] : f.vertex(r, posRows, texRows);
        list.b.insert(list.b.end(), v.raw.begin(), v.raw.end());
        all.push_back(v);
      }
      for (auto& tri : ref::primitives(kind, n)) {
        const auto &a = all[size_t(first + tri[0])].raw, &b = all[size_t(first + tri[1])].raw, &c = all[size_t(first + tri[2])].raw;
        if (a == b || b == c || a == c) continue;
        want.push_back({first + tri[0], first + tri[1], first + tri[2]});
      }
    }

    Bytes head;
    f.registers(head);
    x.registers(head);
    fullScissor(head);
    // Hand it over in random pieces.
    for (size_t at = 0; at < head.b.size();) { const size_t n = std::min<size_t>(head.b.size() - at, 1 + r.u(300)); rig.front.reader.feed(&head.b[at], n); at += n; }
    for (int a = 0; a < 12; a++) if (!f.array[a].empty()) rig.front.reader.setArray(a, f.array[a].data(), uint8_t(f.stride[a]), f.native[a]);

    for (int u = 0; u < kTexUnits; u++) {
      rig.gpu.bind[u] = UnitBinding();
      rig.gpu.bind[u].coord = r.chance(0.85) ? int8_t(r.u(5)) : int8_t(-1);
      if (r.chance(0.5)) { rig.gpu.bind[u].sScale = 0.625f; rig.gpu.bind[u].tScale = -0.75f; rig.gpu.bind[u].tOff = 1.0f; rig.gpu.bind[u].sOff = 0.125f; }
    }

    const bool asList = r.chance(0.5);
    while (list.b.size() & 31) list.u8(0);
    for (int repeat = 0; repeat < (asList ? 2 : 1); repeat++) {
      sim::draws.clear();
      rig.gpu.c3d.beginFrame();
      if (asList) rig.front.reader.callList(list.b.data(), uint32_t(list.b.size()));
      else for (size_t at = 0; at < list.b.size();) { const size_t n = std::min<size_t>(list.b.size() - at, 1 + r.u(200)); rig.front.reader.feed(&list.b[at], n); at += n; }
      rig.front.endFrame();
      CHECK(rig.front.reader.idle(), "round %d: bytes left over", round);

      // The visible part decides whether anything is drawn at all.
      const double sx0 = x.vx / 640 * t.dstW + t.dstX, sx1 = (x.vx + x.vw) / 640 * t.dstW + t.dstX;
      const double sy0 = x.vy / 480 * t.dstH + t.dstY, sy1 = (x.vy + x.vh) / 480 * t.dstH + t.dstY;
      const bool visible = sx1 > 0.01 && sx0 < t.width - 0.01 && sy1 > 0.01 && sy0 < t.height - 0.01;
      size_t got = 0;
      for (auto& d : sim::draws) got += d.idx.size();
      if (!visible) { CHECK(got == 0, "round %d: drew outside the image", round); continue; }
      CHECK(got == want.size() * 3, "round %d: %zu indices, wanted %zu", round, got, want.size() * 3);
      if (got != want.size() * 3) continue;

      size_t k = 0;
      for (auto& d : sim::draws) for (size_t i = 0; i < d.idx.size(); i++, k++) {
        const ref::Vertex& v = all[size_t(want[k / 3][k % 3])];
        const sim::Out& o = d.v[i];
        w.verts++;
        double e[3], c[4], s[3], g[3];
        x.eye(f.posIdx ? v.posRow : x.posRow, v.pos, e);
        x.clip(e, c);
        x.screen(c, s);
        toEfb(d, o, t, g);
        // Judge positions in target pixels, and only where they are near the picture.
        const double ex = std::fabs(g[0] - s[0]) * t.dstW / t.srcW, ey = std::fabs(g[1] - s[1]) * t.dstH / t.srcH;
        const double lim = strict ? 0.02 : 0.25;
        if (std::fabs(s[0]) < 2000 && std::fabs(s[1]) < 2000) { w.px = std::max(w.px, std::max(ex, ey)); CHECK(ex < lim && ey < lim, "round %d vertex %zu: off by %g, %g px", round, k, ex, ey); }
        const double wantZ = x.ortho ? s[2] : x.linear(c[3]);
        w.z = std::max(w.z, std::fabs(g[2] - wantZ));
        CHECK(std::fabs(g[2] - wantZ) < (strict ? 1e-5 : 2e-4), "round %d: depth %g wanted %g", round, g[2], wantZ);
        for (int q = 0; q < 4; q++) {
          const double cw = f.fetchClr[0] ? v.clr[0][q] / 255.0 : 1.0;
          w.clr = std::max(w.clr, std::fabs(o.clr[q] - cw));
          CHECK(std::fabs(o.clr[q] - cw) < 1e-4, "round %d: colour %g wanted %g", round, o.clr[q], cw);
        }
        for (int u = 0; u < kTexUnits; u++) {
          const UnitBinding& b = rig.gpu.bind[u];
          if (b.coord < 0 || b.coord >= x.numGens) continue;
          const auto& gen = x.gen[b.coord];
          if (gen.src >= 5 && !f.fetchTex[gen.src - 5]) continue;
          double tc[3];
          x.tex(b.coord, v, f.texIdxMask >> b.coord & 1, tc);
          if (std::fabs(tc[2]) < 0.05) continue;  // the division blows up any error
          const double ws = tc[0] / tc[2] * b.sScale + b.sOff, wt = tc[1] / tc[2] * b.tScale + b.tOff;
          const float* p = u == 0 ? o.tc0 : u == 1 ? o.tc1 : o.tc2;
          const double q = u == 0 ? o.tc0w[0] : 1.0;
          const double scale = 1 + std::fabs(ws) + std::fabs(wt);
          const double err = std::max(std::fabs(p[0] / q - ws), std::fabs(p[1] / q - wt)) / scale;
          w.tex = std::max(w.tex, err);
          CHECK(err < (strict ? 2e-4 : 2e-3), "round %d unit %d: got %g %g wanted %g %g (src %d norm %d)", round, u, p[0] / q, p[1] / q, ws, wt, gen.src, gen.norm);
        }
      }
    }
    rig.front.memoryChanged(list.b.data(), list.b.size());
    for (int a = 0; a < 12; a++) if (!f.array[a].empty()) rig.front.memoryChanged(f.array[a].data(), f.array[a].size());
  }
  CHECK(rig.front.stats.staleHits == 0, "%u stale", rig.front.stats.staleHits);
  CHECK(rig.front.reader.errors.badOpcode == 0 && rig.front.reader.errors.cutList == 0 && rig.front.reader.errors.badXfAddress == 0, "stream errors");
  CHECK(rig.gpu.failed == 0, "failed draws");
  return w;
}

// A plain camera: identity model, looking down -z, 640x480.
static ref::Xform camera(double z = -10) {
  ref::Xform x;
  for (int s = 0; s < 10; s++) for (int i = 0; i < 3; i++) { x.pos[s * 3 + i][i] = 1; x.nrm[s * 3 + i][i] = 1; }
  for (int s = 0; s < 10; s++) x.pos[s * 3 + 2][3] = z;
  for (int i = 0; i < 3; i++) { x.pos[60 + i][i] = 1; x.post[61 + i][i] = 1; }
  for (int& t : x.texRow) t = 60;
  x.p[0] = 1.5; x.p[2] = 2; x.p[4] = -1.0 / 99; x.p[5] = -100.0 / 99;
  return x;
}
static ref::Format plain() { ref::Format f; f.fetchClr[0] = 1; return f; }

static void begin(Rig& rig, const ref::Format& f, const ref::Xform& x) {
  Bytes s;
  f.registers(s);
  x.registers(s);
  fullScissor(s);
  rig.feed(s);
}
static void vtx(Bytes& s, float x, float y, float z, uint32_t rgba = 0xFFFFFFFF) { s.f32(x); s.f32(y); s.f32(z); s.u32(rgba); }

static void testScreen() {
  testName = "screen";
  GpuState st;
  Bytes s;
  struct Null final : CommandSink { void onDraw(const RawDraw&) override {} } sink;
  CommandReader rd(st, sink);
  ref::Xform x = camera();
  x.registers(s);
  fullScissor(s);
  rd.feed(s.b.data(), s.b.size());
  ScreenTarget t = ScreenTarget::topScreen(640, 480, Fit::Pillarbox);
  ScreenMap m = screenMap(st.xf, st.bp, t);
  CHECK(m.visible, "full view");
  CHECK(m.viewport.x == 0 && m.viewport.w == 240 && m.viewport.y == 40 && m.viewport.h == 320, "viewport %d %d %d %d", m.viewport.x, m.viewport.y, m.viewport.w, m.viewport.h);
  // Screen up is image +x, screen right is image -y.
  CHECK(std::fabs(m.m[0][1] - 1) < 1e-6 && std::fabs(m.m[1][0] + 1) < 1e-6 && std::fabs(m.m[0][2]) < 1e-6 && std::fabs(m.m[1][2]) < 1e-6, "turn");
  IntRect sc = scissorRect(st.bp, t);
  CHECK(sc.x == 0 && sc.y == 40 && sc.w == 240 && sc.h == 320, "scissor %d %d %d %d", sc.x, sc.y, sc.w, sc.h);
  // Upper left 100x60 EFB pixels: 50x30 screen pixels at (40,0).
  Bytes c;
  c.bp(0x20, 342u << 12 | 342u);
  c.bp(0x21, (342u + 99) << 12 | (342u + 59));
  rd.feed(c.b.data(), c.b.size());
  sc = scissorRect(st.bp, t);
  CHECK(sc.x == 210 && sc.w == 30 && sc.y == 310 && sc.h == 50, "corner scissor %d %d %d %d", sc.x, sc.y, sc.w, sc.h);
  DepthScene scene;
  bool mixed = false;
  const xdgx::DepthMap d = scene.pick(st, [](float&, float&) {}, mixed);
  CHECK(d.wBuffer && d.scale == 0 && std::fabs(d.offset - 0.01f) < 1e-7 && !mixed, "depth is distance over far, got %g %g", d.scale, d.offset);
}

// A closed box seen from outside: with back faces dropped exactly the sides that
// face the camera may remain, whichever way the target is turned.
static void testCulling() {
  testName = "culling";
  for (int turned = 0; turned < 2; turned++) for (int mirror = 0; mirror < 2; mirror++) for (int mode = 0; mode < 4; mode++) {
    Rig rig;
    if (!turned) rig.front.batches.config.target = ScreenTarget::texture(0, 0, 640, 480, 256, 256);
    ref::Xform x = camera(-6);
    if (mirror) { x.vy = 480; x.vh = -480; }
    ref::Format f = plain();
    begin(rig, f, x);
    Bytes s;
    s.bp(0x00, uint32_t(mode) << 14);  // register value: 1 back, 2 front, 3 all
    // Each side's corners run clockwise seen from outside, GX's front.
    static const int side[6][4][3] = {
        {{-1, 1, 1}, {1, 1, 1}, {1, -1, 1}, {-1, -1, 1}}, {{1, 1, -1}, {-1, 1, -1}, {-1, -1, -1}, {1, -1, -1}},
        {{1, 1, 1}, {1, 1, -1}, {1, -1, -1}, {1, -1, 1}}, {{-1, 1, -1}, {-1, 1, 1}, {-1, -1, 1}, {-1, -1, -1}},
        {{-1, 1, -1}, {1, 1, -1}, {1, 1, 1}, {-1, 1, 1}}, {{-1, -1, 1}, {1, -1, 1}, {1, -1, -1}, {-1, -1, -1}}};
    s.u8(0x80); s.u16(24);
    for (auto& q : side) for (auto& p : q) vtx(s, float(p[0]), float(p[1]), float(p[2]));
    sim::draws.clear();
    rig.feed(s);
    rig.front.flush();
    if (mode == 3) { CHECK(sim::draws.empty(), "both culled"); continue; }
    CHECK(sim::draws.size() == 1, "one draw");
    if (sim::draws.size() != 1) continue;
    const sim::Draw& d = sim::draws[0];
    int shown[6] = {};
    for (size_t t = 0; t * 3 < d.idx.size(); t++) shown[t / 2] += survives(d, t);
    // Centred camera: only the near side (z = +1) faces it; the flanks are edge-on inside
    // the perspective and face away. A mirrored viewport turns every winding round on both machines.
    const bool wantNear = mode == 0 || (mode == 1) != bool(mirror), wantRest = mode == 0 || (mode == 1) == bool(mirror);
    CHECK((shown[0] == 2) == wantNear, "turned %d mirror %d mode %d: near side shown %d", turned, mirror, mode, shown[0]);
    for (int k = 1; k < 6; k++) CHECK((shown[k] == 2) == wantRest, "turned %d mirror %d mode %d: side %d shown %d", turned, mirror, mode, k, shown[k]);
  }
}

static void testLinesAndPoints() {
  testName = "lines and points";
  Rig rig;
  rig.front.batches.config.minLinePixels = 0;
  ref::Xform x = camera();
  x.ortho = true;
  x.p[0] = 1.0 / 320; x.p[1] = 0; x.p[2] = 1.0 / 240; x.p[3] = 0; x.p[4] = -1.0 / 99; x.p[5] = -1.0 / 99;  // one unit is one EFB pixel, centre at 0
  x.numGens = 1;
  x.gen[0].src = 5;
  ref::Format f = plain();
  f.fetchTex[0] = 1;
  begin(rig, f, x);
  rig.gpu.bind[0].coord = 0;
  const ScreenTarget t = rig.front.batches.config.target;
  auto box = [&](double b[4]) {
    b[0] = b[1] = 1e9; b[2] = b[3] = -1e9;
    for (auto& d : sim::draws) for (auto& o : d.v) { double e[3]; toEfb(d, o, t, e); b[0] = std::min(b[0], e[0]); b[1] = std::min(b[1], e[1]); b[2] = std::max(b[2], e[0]); b[3] = std::max(b[3], e[1]); }
  };
  double b[4];
  {  // 24 sixths = 4 pixels thick, flat line: thick in y only, texture across it
    Bytes s;
    s.bp(0x22, 24u | 36u << 8 | 5u << 16 | 5u << 19);
    s.bp(0x30, 1u << 18 | 1u << 19);
    s.u8(0xA8); s.u16(2);
    vtx(s, -100, 10, 0); s.f32(0); s.f32(0.25f);
    vtx(s, 50, 10, 0); s.f32(0); s.f32(0.75f);
    sim::draws.clear();
    rig.feed(s);
    rig.front.flush();
    box(b);
    CHECK(std::fabs(b[0] - 220) < 0.01 && std::fabs(b[2] - 370) < 0.01 && std::fabs(b[1] - 228) < 0.01 && std::fabs(b[3] - 232) < 0.01, "flat line %g %g %g %g", b[0], b[1], b[2], b[3]);
    CHECK(sim::draws.size() == 1 && sim::draws[0].idx.size() == 6 && sim::draws[0].cull == GPU_CULL_NONE, "one quad, never culled");
    float lo = 9, hi = -9;
    for (auto& d : sim::draws) for (auto& o : d.v) { lo = std::min(lo, o.tc0[0]); hi = std::max(hi, o.tc0[0]); }
    CHECK(lo == 0 && hi == 1, "line texture offset %g..%g", lo, hi);
  }
  {  // steep line: thick in x only
    Bytes s;
    s.u8(0xB0); s.u16(3);
    vtx(s, 0, -100, 0); s.f32(0); s.f32(0);
    vtx(s, 20, 0, 0); s.f32(0); s.f32(0);
    vtx(s, 0, 100, 0); s.f32(0); s.f32(0);
    sim::draws.clear();
    rig.feed(s);
    rig.front.flush();
    box(b);
    CHECK(std::fabs(b[0] - 318) < 0.01 && std::fabs(b[2] - 342) < 0.01 && std::fabs(b[1] - 140) < 0.01 && std::fabs(b[3] - 340) < 0.01, "steep strip %g %g %g %g", b[0], b[1], b[2], b[3]);
    CHECK(sim::draws.size() == 1 && sim::draws[0].idx.size() == 12, "two segments");
  }
  {  // point of 36 sixths: a 6-pixel square, texture 0..1 from its upper left corner
    Bytes s;
    s.u8(0xB8); s.u16(1);
    vtx(s, 10, 20, 0, 0x102030FF); s.f32(0); s.f32(0);
    sim::draws.clear();
    rig.feed(s);
    rig.front.flush();
    box(b);
    CHECK(std::fabs(b[0] - 327) < 0.01 && std::fabs(b[2] - 333) < 0.01 && std::fabs(b[1] - 217) < 0.01 && std::fabs(b[3] - 223) < 0.01, "point %g %g %g %g", b[0], b[1], b[2], b[3]);
    for (auto& d : sim::draws) for (auto& o : d.v) {
      double e[3];
      toEfb(d, o, t, e);
      CHECK(std::fabs(o.tc0[0] - (e[0] - 327) / 6) < 0.01 && std::fabs(o.tc0[1] - (e[1] - 217) / 6) < 0.01, "point texture %g %g at %g %g", o.tc0[0], o.tc0[1], e[0], e[1]);
      CHECK(std::fabs(o.clr[0] * 255 - 0x10) < 0.01 && std::fabs(o.clr[2] * 255 - 0x30) < 0.01, "point colour");
    }
  }
  {  // least width: one target pixel is two EFB pixels here
    rig.front.batches.config.minLinePixels = 1;
    rig.gpu.notes.clear();
    Bytes s;
    s.bp(0x22, 6u);
    s.u8(0xA8); s.u16(2);
    vtx(s, -100, 0, 0); s.f32(0); s.f32(0);
    vtx(s, 100, 0, 0); s.f32(0); s.f32(0);
    sim::draws.clear();
    rig.feed(s);
    rig.front.flush();
    box(b);
    CHECK(std::fabs(b[3] - b[1] - 2) < 0.01, "widened to %g", b[3] - b[1]);
    CHECK(!rig.gpu.notes.empty() && rig.gpu.notes.back() & kNoteWidened, "and noted");
  }
  {  // a line through the camera is cut at the near plane instead of flipping over
    ref::Xform c = camera(0);
    begin(rig, f, c);
    Bytes s;
    s.u8(0xA8); s.u16(2);
    vtx(s, 0, -1, -10); s.f32(0); s.f32(0);
    vtx(s, 0, -1, 10); s.f32(0); s.f32(0);
    sim::draws.clear();
    rig.feed(s);
    rig.front.flush();
    CHECK(sim::draws.size() == 1, "drawn");
    for (auto& d : sim::draws) for (auto& o : d.v) CHECK(o.pos[3] > 0.99f && o.pos[2] >= -o.pos[3] - 1e-4f, "w %g z %g", o.pos[3], o.pos[2]);
  }
}

// What the game's model code sets up for a skinned, lit, shiny part: ten
// matrices, normals loaded as inverse transposes, a reflection coordinate from
// the normal through texture matrices that hold the same numbers.
static void testSkinned() {
  testName = "skinned";
  Rng r(77);
  for (int variant = 0; variant < 4; variant++) {
    const bool lit = variant & 1, uneven = variant & 2;
    Rig rig;
    rig.gpu.keep = true;
    ref::Format f;
    f.posIdx = true;
    f.texIdxMask = 2;  // coordinate 1 follows the bones
    f.posType = 3; f.posFrac = 8; f.fetchPos = 3;
    f.fetchNrm = 2; f.nrmType = 1;
    f.fetchTex[0] = 3; f.texType[0] = 3; f.texFrac[0] = 12;
    f.fillArrays(r);
    ref::Xform x = camera();
    for (int s = 0; s < 10; s++) {
      double m[3][3], a[3][3], it[3][3];
      ref::rotation(r, m);
      const double k[3] = {r.f(0.02, 0.04), uneven ? r.f(0.02, 0.04) : 0, uneven ? r.f(0.02, 0.04) : 0};
      for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) a[i][j] = m[i][j] * (uneven ? k[j] : k[0]);
      ref::invTranspose(a, it);
      for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { x.pos[s * 3 + i][j] = a[i][j]; x.nrm[s * 3 + i][j] = lit ? it[i][j] : 9; x.pos[30 + s * 3 + i][j] = it[i][j]; x.pos[30 + s * 3 + i][3] = 0; }
      x.pos[s * 3 + 2][3] = -20;
    }
    x.pos[60][0] = x.pos[61][1] = x.pos[62][2] = 1;
    x.numGens = 2;
    x.gen[0].src = 5;
    x.gen[1] = {0, true, 1, true, 0, true};
    // Reflection map lookup: half the normal plus a half, y turned over.
    x.post[0][0] = 0.5; x.post[0][3] = 0.5; x.post[1][1] = -0.5; x.post[1][3] = 0.5; x.post[2][3] = 1;
    begin(rig, f, x);
    Bytes c;
    c.xfu(0x1009, 1);
    c.xfu(0x100E, lit ? 2 : 0);
    rig.feed(c);
    for (int a = 0; a < 12; a++) if (!f.array[a].empty()) rig.front.reader.setArray(a, f.array[a].data(), uint8_t(f.stride[a]), false);
    rig.gpu.bind[0].coord = 0;
    rig.gpu.bind[1].coord = 1;
    Bytes list;
    std::vector<ref::Vertex> all;
    list.u8(0x90); list.u16(300);
    for (int i = 0; i < 300; i++) {
      ref::Vertex v = f.vertex(r, {0, 3, 6, 9, 12, 15, 18, 21, 24, 27}, {0});
      v.texRow[1] = 30 + v.posRow;
      v.raw[1] = uint8_t(v.texRow[1]);
      list.b.insert(list.b.end(), v.raw.begin(), v.raw.end());
      all.push_back(v);
    }
    while (list.b.size() & 31) list.u8(0);
    sim::draws.clear();
    rig.front.reader.callList(list.b.data(), uint32_t(list.b.size()));
    CHECK(rig.gpu.seen.size() == 1, "one batch for ten bones, got %zu", rig.gpu.seen.size());
    const DrawBatch& b = rig.gpu.seen[0];
    CHECK(b.notes == 0, "notes %x", b.notes);
    CHECK(b.slots == 10, "slots %d", b.slots);
    CHECK(b.tex[1].mode == TexUnit::EyeNormal, "reflection in the shader, mode %d", b.tex[1].mode);
    CHECK(b.normals == (uneven ? NormalSource::Palette : NormalSource::FromPosition), "normal source %d", int(b.normals));
    CHECK(b.lit == lit, "lit");
    double worst = 0;
    size_t k = 0;
    for (auto& d : sim::draws) for (auto& o : d.v) {
      double tc[3];
      x.tex(1, all[k++], true, tc);
      worst = std::max(worst, std::max(std::fabs(o.tc1[0] - tc[0]), std::fabs(o.tc1[1] - tc[1])));
    }
    CHECK(k == 300 && worst < 1e-4, "reflection error %g", worst);
  }
}

static void testCache() {
  testName = "cache";
  Rig rig;
  ref::Xform x = camera();
  ref::Format f;
  f.fetchPos = 3; f.posType = 4;
  begin(rig, f, x);
  std::vector<uint8_t> verts;
  Bytes v;
  for (int i = 0; i < 6; i++) { v.f32(float(i % 3)); v.f32(float(i / 3)); v.f32(0); }
  rig.front.reader.setArray(0, v.b.data(), 12, false);
  Bytes l;
  l.u8(0x90); l.u16(6);
  for (int i = 0; i < 6; i++) l.u16(uint32_t(i));
  while (l.b.size() & 31) l.u8(0);
  auto call = [&]() { sim::draws.clear(); rig.front.reader.callList(l.b.data(), uint32_t(l.b.size())); rig.front.endFrame(); rig.gpu.c3d.beginFrame(); return sim::draws.empty() ? 0.0f : sim::draws[0].v[0].pos[1]; };
  auto& st = rig.front.stats;
  const float a = call();
  call();
  CHECK(st.listHits == 1 && st.listMisses == 1, "hits %u misses %u", st.listHits, st.listMisses);
  // New matrix, same list: still a hit, new place.
  x.pos[0][3] = 1;
  Bytes m;
  x.registers(m);
  rig.feed(m);
  CHECK(call() != a && st.listHits == 2, "moved with its matrix");
  // The game rewrites the array and tells the caches.
  float nx = -3; uint32_t bits; std::memcpy(&bits, &nx, 4);
  const float before = call();
  for (int i = 0; i < 4; i++) v.b[size_t(i)] = uint8_t(bits >> (24 - 8 * i));
  CHECK(call() == before, "unreported change goes unseen, as on the GameCube");
  rig.front.memoryChanged(v.b.data(), 4);
  CHECK(call() != before, "reported change is seen");
  // verifyCache catches the unreported kind.
  rig.front.verifyCache = true;
  call();
  v.b[0] ^= 0x80;
  call();
  CHECK(st.staleHits == 1, "stale %u", st.staleHits);
  rig.front.verifyCache = false;
  // Data that changes every frame is no longer kept.
  for (int i = 0; i < 6; i++) { rig.front.memoryChanged(v.b.data(), 12); call(); }
  const uint32_t misses = st.listMisses;
  call(); call();
  CHECK(st.listMisses == misses + 2, "restless list is read each time");
  for (int i = 0; i < 40; i++) rig.front.endFrame();
  call(); call();
  CHECK(st.listMisses == misses + 3, "and kept again once it calms down: %u", st.listMisses - misses);
  // A list that sets state can't be kept but is drawn right.
  Bytes s;
  s.b = l.b;
  Bytes tail;
  tail.bp(0x22, 6);
  tail.u8(0x90); tail.u16(3);
  for (int i = 0; i < 3; i++) tail.u16(uint32_t(i));
  s.b.insert(s.b.end(), tail.b.begin(), tail.b.end());
  while (s.b.size() & 31) s.u8(0);
  sim::draws.clear();
  rig.front.reader.callList(s.b.data(), uint32_t(s.b.size()));
  rig.front.flush();
  size_t n = 0;
  for (auto& d : sim::draws) n += d.idx.size();
  CHECK(n == 9 && st.listImpure == 1, "mixed list: %zu indices, impure %u", n, st.listImpure);
  // No more memory: what the chip is done with is enough for this one.
  rig.front.dropCache();
  sim::resetLinearLimit(sim::linearBytes);
  sim::draws.clear();
  rig.front.reader.callList(l.b.data(), uint32_t(l.b.size()));
  CHECK(sim::draws.size() == 1 && rig.gpu.c3d.failedDraws == 0 && rig.gpu.c3d.commands.most.waits == 1, "memory that was free once the chip had finished");
  // None at all: refused and counted, not half drawn.
  rig.front.dropCache();
  sim::resetLinearLimit(0);
  sim::draws.clear();
  rig.front.reader.callList(l.b.data(), uint32_t(l.b.size()));
  CHECK(sim::draws.empty() && rig.gpu.c3d.failedDraws == 1, "no memory");
  sim::resetLinearLimit(-1);
}

static void testStream() {
  testName = "stream";
  struct Log final : CommandSink {
    std::vector<uint32_t> bp; int draws = 0; int count = 0;
    void onDraw(const RawDraw& d) override { draws++; count += d.count; }
    void onBp(uint8_t r, uint32_t v) override { bp.push_back(uint32_t(r) << 24 | v); }
  } log;
  GpuState st;
  CommandReader rd(st, log);
  WritePipe pipe(&rd);
  // The pipe stores big-endian, like the console.
  pipe.u8 = 0x61; pipe.u32 = 0x40123456;
  pipe.u8 = 0xFE - 0xFE + 0x61; pipe.u32 = 0xFE0000FF;  // the next write changes the low byte only
  pipe.u8 = 0x61; pipe.u32 = 0x40FFFFAA;
  pipe.u8 = 0x61; pipe.u32 = 0x40000001;                // and the one after that everything again
  pipe.flush();
  CHECK(log.bp.size() == 3 && log.bp[1] == 0x401234AA && log.bp[2] == 0x40000001, "write mask");
  pipe.u8 = 0x10; pipe.u16 = 0; pipe.u16 = 0x1018; pipe.u32 = 0x3C6;
  pipe.f32 = 0.0f;  // four NOPs
  pipe.flush();
  CHECK(st.xf.posRow() == 6 && st.xf.texRow(0) == 15, "matrix index");
  // Indexed matrix load from array 12.
  float mats[2][12];
  for (int i = 0; i < 24; i++) mats[i / 12][i % 12] = float(i);
  rd.setArray(12, mats, 48, true);
  pipe.u8 = 0x20; pipe.u32 = 1u << 16 | 11u << 12 | 24u;
  pipe.flush();
  CHECK(st.xf.pos[6][0] == 12 && st.xf.pos[8][3] == 23, "indexed load %g %g", st.xf.pos[6][0], st.xf.pos[8][3]);
  // Recording a list pads it and leaves the live stream alone.
  uint8_t list[96];
  st.cp.vcdLo = 0;
  pipe.u8 = 0x08; pipe.u8 = 0x50; pipe.u32 = 1u << 9;
  pipe.u8 = 0x08; pipe.u8 = 0x70; pipe.u32 = 0;  // position: two u8
  pipe.beginList(list, sizeof list);
  pipe.u8 = 0x80; pipe.u16 = 4;
  for (int i = 0; i < 8; i++) pipe.u8 = uint8_t(i);
  const uint32_t n = pipe.endList();
  CHECK(n == 32 && log.draws == 0, "list of %u bytes", n);
  rd.callList(list, n);
  CHECK(log.draws == 1 && log.count == 4, "list drawn");
  pipe.beginList(list, 8);
  for (int i = 0; i < 9; i++) pipe.u8 = 0;
  CHECK(pipe.endList() == 0, "overflow reported");
  // Rubbish is refused, not guessed at.
  const uint8_t bad[3] = {0x77, 1, 2};
  rd.feed(bad, 3);
  CHECK(rd.errors.badOpcode == 1 && rd.errors.lastBadOpcode == 0x77 && rd.idle(), "bad opcode");
  uint8_t cut[32] = {0x80, 0, 200};
  rd.callList(cut, 32);
  CHECK(rd.errors.cutList == 1, "cut list");
}

// More than three coordinates: the consumer asks for a second pass and binds the rest.
static void testPasses() {
  testName = "passes";
  struct Two final : BatchConsumer {
    GeoCitro3d c3d;
    int pass = 0;
    void bindUnits(const GpuState&, UnitBinding u[kTexUnits]) override { for (int i = 0; i < 2; i++) u[i].coord = int8_t(pass * 2 + i); }
    bool draw(const GpuState&, const DrawBatch& b, int p) override { c3d.draw(b); pass = p == 0 ? 1 : 0; return p == 0; }
  } two;
  uint32_t dummy = 0;
  two.c3d.init(&dummy, 4);
  GeometryFrontEnd fe(two);
  ref::Format f = plain();
  for (int i = 0; i < 4; i++) f.fetchTex[i] = 1;
  ref::Xform x = camera();
  x.numGens = 4;
  for (int i = 0; i < 4; i++) x.gen[i].src = 5 + i;
  Bytes s;
  f.registers(s);
  x.registers(s);
  fullScissor(s);
  s.u8(0x90); s.u16(3);
  for (int i = 0; i < 3; i++) { vtx(s, float(i), float(i * i), 0); for (int t = 0; t < 4; t++) { s.f32(float(t + 1)); s.f32(float(i)); } }
  sim::draws.clear();
  fe.reader.feed(s.b.data(), s.b.size());
  fe.flush();
  CHECK(sim::draws.size() == 2, "two passes, got %zu", sim::draws.size());
  if (sim::draws.size() == 2) {
    CHECK(sim::draws[0].v[0].tc0[0] == 1 && sim::draws[0].v[0].tc1[0] == 2 && sim::draws[1].v[0].tc0[0] == 3 && sim::draws[1].v[0].tc1[0] == 4, "all four coordinates");
    CHECK(std::memcmp(sim::draws[0].v[1].pos, sim::draws[1].v[1].pos, 16) == 0, "same place");
  }
  two.c3d.exit();
}

// Shutting the renderer down and starting it again must not free anything twice.
static void testRestart() {
  testName = "restart";
  Rig rig;
  ref::Format f = plain();
  uint32_t dummy = 0;
  for (int run = 0; run < 3; run++) {
    begin(rig, f, camera());
    Bytes list;
    list.u8(0x90); list.u16(3);
    vtx(list, 0, 0, 0); vtx(list, 1, 0, 0); vtx(list, 0, 1, 0);
    while (list.b.size() & 31) list.u8(0);
    sim::draws.clear();
    rig.front.reader.callList(list.b.data(), uint32_t(list.b.size()));
    rig.front.flush();
    CHECK(sim::draws.size() == 1, "drawn after start %d", run);
    rig.front.dropCache();
    rig.gpu.c3d.exit();
    CHECK(sim::linearBytes == 0, "%ld bytes left", sim::linearBytes);
    CHECK(rig.gpu.c3d.init(&dummy, 4), "started again");
  }
}

int main(int argc, char** argv) {
  const std::string shader = argc > 1 ? argv[1] : "../../platform/n3ds/gx/geo.v.pica";
  if (!sim::loadShader(shader.c_str())) { std::printf("can't read %s\n", shader.c_str()); for (auto& p : sim::problems) std::printf("  %s\n", p.c_str()); return 1; }

  testScreen();
  testStream();
  testCulling();
  testLinesAndPoints();
  testSkinned();
  testCache();
  testPasses();
  testRestart();
  const int quick = checks;

  auto show = [](const char* n, const Worst& w) { std::printf("%-34s %8ld vertices  worst: %.5f px, depth %.2g, texture %.2g, colour %.2g\n", n, w.verts, w.px, w.z, w.tex, w.clr); };
  testName = "fuzz, exact numbers";
  show(testName, fuzz(1, 3000, kMaxSlots, true));
  testName = "fuzz, four matrices at most";
  show(testName, fuzz(2, 1500, 4, true));
  sim::roundTo24 = true;
  testName = "fuzz, 24-bit numbers";
  show(testName, fuzz(3, 3000, kMaxSlots, false));
  sim::roundTo24 = false;

  std::printf("shader: %d instructions, at most %d run per vertex\n", sim::instructions, sim::maxExecuted);
  for (auto& p : sim::problems) { std::printf("  hardware rule broken: %s\n", p.c_str()); failures++; }
  if (sim::linearBytes != 0) { std::printf("  linear memory leaked: %ld bytes\n", sim::linearBytes); failures++; }
  std::printf("%d checks (%d outside the fuzz tests), %d failed\n", checks, quick, failures);
  return failures ? 1 : 0;
}
