// Runs drawing code from the Pokemon XD decompilation, compiled from a checkout
// kept outside this folder, through the renderer's geometry half. Shapes,
// skeletons and vertices are made up here; nothing comes from the game's disc.
//
// What the game's code decides (register values, matrices per bone slot, vertex
// layouts, winding of its solids) is its own; what must come out on screen is
// worked out here from the made-up input.
#include <sys/mman.h>

#include <map>
#include <string>

#include "../rig.h"
#include "game_api.h"

// ---- the pipe

static WritePipe* pipeTo = nullptr;
static uint8_t* listAt = nullptr;
extern "C" void xdPut(int size, const void* v) {
  uint32_t w = 0;
  std::memcpy(&w, v, size_t(size));
  if (size == 1) pipeTo->u8 = uint8_t(w);
  else if (size == 2) pipeTo->u16 = uint16_t(w);
  else if (size == 4) pipeTo->u32 = w;
  else { std::printf("pipe store of %d bytes\n", size); std::exit(1); }
}
extern "C" void xdListBegin(void* list, unsigned size) { listAt = static_cast<uint8_t*>(list); pipeTo->beginList(list, size); }
extern "C" unsigned xdListEnd(void) { return pipeTo->endList(); }

// The stream carries 32-bit addresses that the game masks to 30 bits, so the
// data has to live low in memory, as it will on the 3DS.
static uint8_t* low = nullptr;
static size_t lowUsed = 0;
static const size_t kLow = 32u << 20;
static uint8_t* lowAlloc(size_t n) {
  lowUsed = (lowUsed + 31) & ~size_t(31);
  if (lowUsed + n > kLow) { std::printf("test memory used up\n"); std::exit(1); }
  uint8_t* p = low + lowUsed;
  lowUsed += n;
  return p;
}
static const uint8_t* lowCopy(const std::vector<uint8_t>& b) { uint8_t* p = lowAlloc(b.size() + 1); std::memcpy(p, b.data(), b.size()); return p; }

// ---- GSgfx, the game's own graphics layer

extern "C" {
alignas(16) static unsigned char gsgfxRoom[65536];
void* gsgfxState = gsgfxRoom;            // the layer's shadow of the hardware registers
void GSgfx_GCFirstInit(void);
void GSgfx_GCInitState(void);
void GSgfx_GCReset(void);
void GSgfx_GCWriteVtxDesc(void* list);
void GSgfx_GCWriteVtxAttrFmt(unsigned fmt, void* list);
void GSgfx_GCWriteTexCoordGen(unsigned coord, int func, int src, unsigned row, unsigned char normalize, unsigned post);
void GSgfx_GCWriteArray(int attr, unsigned base, unsigned char stride);
void GSgfx_GCFlushState(void);
void* GSgfxVFGetPredef(int id);
void* GSgfxVFBuildTemp(int posCnt, int posType, unsigned char hasNormal, int normalType, unsigned char numColors, int colorFmt, unsigned char numTex, int texCnt, int texType);
void GSgfxDLBegin(void* dl, void* vf, unsigned short surfaces, unsigned short verts);
void GSgfxDLPrimitiveType(unsigned value);
void GSgfxDLBeginSurface(unsigned short count);
void GSgfxDLEnd(void);
void GXCallDisplayList(const void* list, unsigned size);
void GSgfxVideoGetEFBSize(unsigned short* w, unsigned short* h) { *w = 640; *h = 480; }
void* GSmemAllocAlign(unsigned size, unsigned) { return lowAlloc(size); }
}

struct Game {
  Rig rig;
  WritePipe pipe;
  Game() : pipe(&rig.front.reader) { pipeTo = &pipe; }
  ~Game() { pipe.flush(); pipeTo = nullptr; }
  void run() { pipe.flush(); rig.front.flush(); }
  void fresh() { sim::draws.clear(); rig.gpu.notes.clear(); rig.gpu.c3d.beginFrame(); }
};

using M34 = std::array<std::array<double, 4>, 3>;
static M34 mul(const M34& a, const M34& b) {
  M34 o{};
  for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) o[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0);
  return o;
}
static M34 inverse(const M34& m) {
  double a[3][3], it[3][3];
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) a[i][j] = m[i][j];
  ref::invTranspose(a, it);
  M34 o{};
  for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) o[i][j] = it[j][i]; o[i][3] = -(it[0][i] * m[0][3] + it[1][i] * m[1][3] + it[2][i] * m[2][3]); }
  return o;
}
static M34 pose(Rng& r, double shift, double lo = 0.8, double hi = 1.25) {
  double q[3][3];
  ref::rotation(r, q);
  M34 o{};
  double s[3] = {r.f(lo, hi), r.f(lo, hi), r.f(lo, hi)};
  for (int i = 0; i < 3; i++) { for (int j = 0; j < 3; j++) o[i][j] = q[i][j] * s[j]; o[i][3] = r.f(-shift, shift); }
  return o;
}
static void toFloat(const M34& m, float o[3][4]) { for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) o[i][j] = float(m[i][j]); }
static void toDouble(const float m[3][4], M34& o) { for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) o[i][j] = m[i][j]; }
static void apply(const M34& m, const double* v, double* o) { for (int i = 0; i < 3; i++) o[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2] + m[i][3]; }

static const double kFar = 200, kNear = 1;
static void perspective(float p[4][4]) {
  std::memset(p, 0, 64);
  p[0][0] = 1.6f; p[1][1] = 2.1f;
  p[2][2] = float(-kNear / (kFar - kNear)); p[2][3] = float(-kFar * kNear / (kFar - kNear));
  p[3][2] = -1;
}
static ref::Xform screenOnly() {
  ref::Xform x;
  float p[4][4];
  perspective(p);
  x.p[0] = p[0][0]; x.p[2] = p[1][1]; x.p[4] = p[2][2]; x.p[5] = p[2][3];
  return x;
}

struct Seen { long verts = 0, tris = 0; double px = 0, tex = 0, clr = 0; };

// ---- 1. the SDK's solids: a closed skin whose outside faces out

static void testSolids(Seen& w) {
  testName = "solids";
  static const char* const names[8] = {"sphere", "sphere1", "cylinder", "torus", "cube", "octahedron", "icosahedron", "dodecahedron"};
  Rng r(11);
  for (int flushPrims = 0; flushPrims < 8; flushPrims += 4) for (int which = 0; which < 8; which++) for (int mode = 0; mode < 3; mode++) {
    Game g;
    gsSetup(flushPrims);
    // A straight-on camera, so that a place can be read back from the picture.
    float p[4][4] = {{0.25f, 0, 0, 0}, {0, 0.3f, 0, 0}, {0, 0, -1 / 9.0f, -10 / 9.0f}, {0, 0, 0, 1}};
    gsProjection(p, 1);
    gsViewport(0, 0, 640, 480);
    gsScissor(0, 0, 640, 480);
    gsCull(mode == 0 ? 0 : mode == 1 ? 2 : 1);  // GX_CULL_NONE, GX_CULL_BACK, GX_CULL_FRONT
    M34 view = pose(r, 0.3, 1, 1);
    view[2][3] = -5;
    float vf[3][4];
    toFloat(view, vf);
    gsPosMtx(vf, 0);
    toDouble(vf, view);
    const M34 back = inverse(view);
    g.run();
    g.fresh();
    gsDrawSolid(which);
    g.run();
    std::map<std::array<int, 6>, int> edges;
    long tris = 0, shown = 0;
    for (auto& d : sim::draws) for (size_t t = 0; t * 3 < d.idx.size(); t++) {
      double q[3][3], mid[3] = {};
      for (size_t k = 0; k < 3; k++) {
        double s[3], e[3];
        toEfb(d, d.v[t * 3 + k], g.rig.front.batches.config.target, s);
        e[0] = (s[0] / 320 - 1) / p[0][0];
        e[1] = (1 - s[1] / 240) / p[1][1];
        e[2] = (s[2] - 1 - p[2][3]) / p[2][2];
        apply(back, e, q[k]);
        for (int i = 0; i < 3; i++) mid[i] += q[k][i] / 3;
        const double R = std::sqrt(q[k][0] * q[k][0] + q[k][1] * q[k][1] + q[k][2] * q[k][2]), xy = std::hypot(q[k][0], q[k][1]);
        double off = 0;
        switch (which) {
          case 2: off = std::max(std::fabs(std::fabs(q[k][2]) - 1), std::min(std::fabs(xy - 1), xy)); break;   // rims and cap centres
          case 3: off = std::fabs(std::hypot(xy - 0.7, q[k][2]) - 0.3); break;
          case 4: off = std::fabs(R - 1); break;
          case 7: off = std::fabs(R - std::sqrt(0.75)); break;   // corners at +-0.5
          default: off = std::fabs(R - 1);
        }
        CHECK(off < 1e-4, "%s: vertex off the surface by %g (%g %g %g)", names[which], off, q[k][0], q[k][1], q[k][2]);
        w.verts++;
      }
      for (int k = 0; k < 3; k++) {
        std::array<int, 6> e, back2;
        for (int i = 0; i < 3; i++) { e[size_t(i)] = back2[size_t(i) + 3] = int(std::lround(q[k][i] * 2000 + 0.3137)); e[size_t(i) + 3] = back2[size_t(i)] = int(std::lround(q[(k + 1) % 3][i] * 2000 + 0.3137)); }
        edges[e]++;
        edges[back2]--;
      }
      // Outward direction: from the middle, or from the ring's core for the torus.
      double n[3], u[3], v[3];
      for (int i = 0; i < 3; i++) { u[i] = q[1][i] - q[0][i]; v[i] = q[2][i] - q[0][i]; }
      for (int i = 0; i < 3; i++) n[i] = u[(i + 1) % 3] * v[(i + 2) % 3] - u[(i + 2) % 3] * v[(i + 1) % 3];
      double out[3] = {mid[0], mid[1], mid[2]};
      if (which == 3) { const double l = std::hypot(mid[0], mid[1]); out[0] -= 0.7 * mid[0] / l; out[1] -= 0.7 * mid[1] / l; }
      if (n[0] * out[0] + n[1] * out[1] + n[2] * out[2] < 0) for (double& x : n) x = -x;
      const double facing = view[2][0] * n[0] + view[2][1] * n[1] + view[2][2] * n[2];   // towards the camera when positive
      const double size = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      const bool alive = survives(d, t);
      if (size < 1e-5) continue;   // the sphere's strips end in slivers at the poles
      if (facing > 1e-3 * size) CHECK(alive == (mode != 2), "%s mode %d: a side towards the camera, shown %d", names[which], mode, alive);
      if (facing < -1e-3 * size) CHECK(alive == (mode != 1), "%s mode %d: a side facing away, shown %d", names[which], mode, alive);
      tris++;
      shown += alive;
    }
    int open = 0;
    for (auto& e : edges) open += e.second != 0;
    CHECK(tris > 0 && open == 0, "%s: %ld triangles, %d edges without a partner", names[which], tris, open);
    CHECK(mode == 0 ? shown == tris : shown > 0 && shown < tris, "%s mode %d: %ld of %ld shown", names[which], mode, shown, tris);
    CHECK(g.rig.front.reader.errors.badOpcode == 0 && g.rig.front.reader.errors.badXfAddress == 0 && g.rig.front.reader.idle(), "%s: stream", names[which]);
    w.tris += tris;
  }
}

// ---- 2. HSD models through HSD_PObjDisp()

struct Skin {
  std::vector<GsAttr> attrs;
  ref::Format f;    // made-up arrays: 0 position, 1 normal, 2 colour, 4 texture
};

static std::vector<uint8_t> modelList(Rng& r, const ref::Format& f, const std::vector<GsAttr>& attrs, const std::vector<int>& rows, int points, int normals,
                                      std::vector<std::array<int, 5>>& used, std::vector<std::array<int, 3>>& tris) {
  // used: per vertex the matrix slot and the element numbers of position, normal, colour, texture.
  Bytes b;
  const int prims = 1 + int(r.u(5));
  static const int kinds[4] = {0x80, 0x90, 0x98, 0xA0};
  for (int p = 0; p < prims; p++) {
    const int kind = kinds[r.u(4)], n = 3 + int(r.u(20)), first = int(used.size());
    b.u8(uint32_t(kind)); b.u16(uint32_t(n));
    for (int i = 0; i < n; i++) {
      std::array<int, 5> v = {int(r.u(uint32_t(rows.size()))), int(r.u(uint32_t(points))), int(r.u(uint32_t(normals))),
                              f.fetchClr[0] ? int(r.u(uint32_t(f.value[2].size()))) : 0, f.fetchTex[0] ? int(r.u(uint32_t(f.value[4].size()))) : 0};
      for (const GsAttr& a : attrs) {
        int e = -1;
        switch (a.attr) {
          case 0: b.u8(uint32_t(rows[size_t(v[0])])); break;
          case 1: b.u8(uint32_t(30 + rows[size_t(v[0])])); break;
          case 9: e = v[1]; break;
          case 10: e = v[2]; break;
          case 11: e = v[3]; break;
          case 13: e = v[4]; break;
        }
        if (e >= 0) { if (a.fetch == 3) b.u16(uint32_t(e)); else b.u8(uint32_t(e)); }
      }
      used.push_back(v);
    }
    for (auto& t : ref::primitives(kind, n)) {
      const auto &x = used[size_t(first + t[0])], &y = used[size_t(first + t[1])], &z = used[size_t(first + t[2])];
      if (x == y || y == z || x == z) continue;
      tris.push_back({first + t[0], first + t[1], first + t[2]});
    }
  }
  while (b.b.size() & 31) b.u8(0);
  return b.b;
}

static void testModels(int kind, const char* name, int rounds, uint32_t seed, Seen& w) {
  testName = name;
  Rng r(seed);
  Game g;
  gsSetup(0);
  float proj[4][4];
  perspective(proj);
  gsProjection(proj, 0);
  gsViewport(0, 0, 640, 480);
  gsScissor(0, 0, 640, 480);
  const float one[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
  gsTexMtx(one, 60, 0);
  gsTexMtx(one, 125, 0);
  const ref::Xform scr = screenOnly();
  const bool shape = kind == GS_SHAPE_BLEND || kind == GS_SHAPE_ADD;
  for (int round = 0; round < rounds; round++) {
    lowUsed = 0;
    ref::Format f;
    f.fetchPos = 2 + int(r.u(2)); f.posCnt = 1; f.posType = 3 + int(r.u(2)); f.posFrac = f.posType == 3 ? 12 + int(r.u(3)) : 0;
    f.fetchNrm = 2 + int(r.u(2)); f.nrmType = shape ? 4 : r.chance(0.5) ? 3 : r.chance(0.5) ? 1 : 4;
    if (r.chance(0.5)) f.fetchClr[0] = 2 + int(r.u(2));
    f.clrType[0] = r.chance(0.5) ? 5 : 3;
    if (r.chance(0.8)) f.fetchTex[0] = 2 + int(r.u(2));
    f.texType[0] = 2 + int(r.u(3)); f.texFrac[0] = f.texType[0] == 4 ? 0 : 8 + int(r.u(6));
    f.fillArrays(r);
    if (f.posType == 4) {   // keep loose numbers in a model's range
      for (size_t i = 0; i < f.value[0].size(); i++) for (int k = 0; k < 3; k++) {
        const float v = float(f.value[0][i][size_t(k)] / 12);
        f.value[0][i][size_t(k)] = v;
        uint32_t u; std::memcpy(&u, &v, 4);
        for (int b = 0; b < 4; b++) f.array[0][i * size_t(f.stride[0]) + size_t(k * 4 + b)] = uint8_t(u >> (24 - 8 * b));
      }
    }
    const uint8_t* arr[12] = {};
    for (int a = 0; a < 12; a++) if (!f.array[a].empty()) arr[a] = lowCopy(f.array[a]);

    GsModel m;
    std::memset(&m, 0, sizeof m);
    m.kind = kind;
    m.lit = r.chance(0.5);
    const bool reflect = r.chance(0.6);
    m.reflective = reflect;
    m.cullBack = r.chance(0.5);
    m.rootSkeleton = r.chance(0.3);

    // Skeleton.
    const M34 view = [&] { M34 v = pose(r, 2, 1, 1); v[2][3] = -40; return v; }();
    toFloat(view, m.view);
    m.joints = 24;
    std::vector<M34> J(24), E(24);
    for (int i = 0; i < 24; i++) { toFloat(pose(r, 4), m.joint[i]); toFloat(pose(r, 2), m.bind[i]); toDouble(m.joint[i], J[size_t(i)]); toDouble(m.bind[i], E[size_t(i)]); }
    M34 V;
    toDouble(m.view, V);
    std::vector<int> rows = {0};
    std::vector<M34> model = {mul(V, J[0])};
    if (kind == GS_SHARED) { rows = {0, 3}; model.push_back(mul(V, J[1])); }
    if (kind == GS_ENVELOPE) {
      rows.clear(); model.clear();
      m.slots = 1 + int(r.u(10));
      for (int s = 0; s < m.slots; s++) {
        rows.push_back(s * 3);
        const int n = m.slotLen[s] = 1 + int(r.u(4));
        double left = 1;
        M34 sum{};
        for (int k = 0; k < n; k++) {
          const int j = m.slotJoint[s][k] = 1 + int(r.u(23));
          const float wgt = m.slotWeight[s][k] = n == 1 ? 1.0f : k == n - 1 ? float(left) : float(left * r.f(0.1, 0.8));
          left -= wgt;
          const M34 je = mul(J[size_t(j)], E[size_t(j)]);
          for (int a = 0; a < 3; a++) for (int b = 0; b < 4; b++) sum[size_t(a)][size_t(b)] += wgt * je[size_t(a)][size_t(b)];
        }
        // One bone alone on the root skeleton is drawn with the bone's matrix as it stands.
        if (m.rootSkeleton && n == 1) sum = J[size_t(m.slotJoint[s][0])];
        if (!m.rootSkeleton) sum = mul(sum, inverse(E[0]));
        model.push_back(mul(V, sum));
      }
    }

    // The vertex description, as a model file would carry it.
    std::vector<GsAttr> attrs;
    if (rows.size() > 1 || kind == GS_ENVELOPE) { attrs.push_back({0, 1, 0, 0, 0, 0, nullptr}); if (reflect) attrs.push_back({1, 1, 0, 0, 0, 0, nullptr}); }
    attrs.push_back({9, f.fetchPos, 1, f.posType, f.posFrac, f.stride[0], arr[0]});
    attrs.push_back({10, f.fetchNrm, 0, f.nrmType, f.nrmType == 3 ? 14 : f.nrmType == 1 ? 6 : 0, f.stride[1], arr[1]});
    if (f.fetchClr[0]) attrs.push_back({11, f.fetchClr[0], 1, f.clrType[0], 0, f.stride[2], arr[2]});
    if (f.fetchTex[0]) attrs.push_back({13, f.fetchTex[0], 1, f.texType[0], f.texFrac[0], f.stride[4], arr[4]});
    std::vector<GsAttr> file = attrs;
    file.push_back({0xFF, 0, 0, 0, 0, 0, nullptr});
    m.attrs = file.data();

    int points = int(f.value[0].size()), normals = int(f.value[1].size());
    std::vector<std::array<double, 3>> P(static_cast<size_t>(points)), N(static_cast<size_t>(normals));
    for (size_t i = 0; i < P.size(); i++) for (size_t k = 0; k < 3; k++) P[i][k] = f.value[0][i][k];
    for (size_t i = 0; i < N.size(); i++) for (size_t k = 0; k < 3; k++) N[i][k] = f.value[1][i][k];
    GsAttr sp, sn;
    if (shape) {
      points = 1 + int(r.u(60)); normals = 1 + int(r.u(60));
      m.shapes = 2 + int(r.u(5));
      m.shapePoints = points; m.shapeNormals = normals;
      sp = {9, f.fetchPos, 1, f.posType, f.posFrac, f.stride[0], arr[0]};
      sn = {10, f.fetchNrm, 0, f.nrmType, 0, f.stride[1], arr[1]};
      m.shapePos = &sp; m.shapeNrm = &sn;
      std::vector<std::vector<int>> pi(size_t(m.shapes)), ni(size_t(m.shapes));
      auto indices = [&](std::vector<int>& to, int n, int fetch, size_t of) {
        Bytes b;
        for (int i = 0; i < n; i++) { to.push_back(int(r.u(uint32_t(of)))); if (fetch == 3) b.u16(uint32_t(to.back())); else b.u8(uint32_t(to.back())); }
        return lowCopy(b.b);
      };
      for (int s = 0; s < m.shapes; s++) {
        m.shapePosIdx[s] = indices(pi[size_t(s)], points, f.fetchPos, P.size());
        m.shapeNrmIdx[s] = indices(ni[size_t(s)], normals, f.fetchNrm, N.size());
      }
      auto blend = [&](const std::vector<std::array<double, 3>>& src, const std::vector<std::vector<int>>& idx, int n) {
        std::vector<std::array<double, 3>> o(static_cast<size_t>(n));
        for (size_t i = 0; i < o.size(); i++) for (size_t k = 0; k < 3; k++) {
          if (kind == GS_SHAPE_BLEND) {
            const int a = int(m.shapeBlend[0]), b = std::min(a + 1, m.shapes - 1);
            const double t = m.shapeBlend[0] - float(a), x = src[size_t(idx[size_t(a)][i])][k], y = src[size_t(idx[size_t(b)][i])][k];
            o[i][k] = x + (y - x) * t;
          } else {
            o[i][k] = src[size_t(idx[0][i])][k];
            for (int s = 1; s < m.shapes; s++) o[i][k] += src[size_t(idx[size_t(s)][i])][k] * m.shapeBlend[s - 1];
          }
        }
        return o;
      };
      if (kind == GS_SHAPE_BLEND) m.shapeBlend[0] = float(r.f(0, m.shapes - 1));
      else for (int s = 0; s < m.shapes; s++) m.shapeBlend[s] = float(r.f(0, 0.6));
      auto p2 = blend(P, pi, points), n2 = blend(N, ni, normals);
      P = p2; N = n2;
    }

    std::vector<std::array<int, 5>> used;
    std::vector<std::array<int, 3>> tris;
    const std::vector<uint8_t> list = modelList(r, f, attrs, rows, points, normals, used, tris);
    m.list = lowCopy(list);
    m.listBlocks = int(list.size() / 32);

    // Coordinate 0 as tobj.cpp sets it for reflections, coordinate 1 for a plain texture.
    float post[2][3][4];
    M34 postD[2];
    for (int k = 0; k < 2; k++) {
      M34 t{};
      for (int c = 0; c < 4; c++) { t[0][size_t(c)] = r.f(-1, 1); t[1][size_t(c)] = r.f(-1, 1); }
      t[2][3] = 1;
      toFloat(t, post[k]);
      toDouble(post[k], postD[k]);
      gsTexMtx(post[k], 64 + 3 * k, 0);
    }
    gsTexGen(0, 0, 1, 30, 1, 64, 2);        // MTX3x4 of the normal through TEXMTX0
    gsTexGen(1, 1, 4, 60, 0, 67, 2);        // MTX2x4 of TEX0, identity
    g.rig.gpu.bind[0] = UnitBinding(); g.rig.gpu.bind[1] = UnitBinding();
    g.rig.gpu.bind[0].coord = reflect ? 0 : -1;
    g.rig.gpu.bind[1].coord = f.fetchTex[0] ? 1 : -1;
    g.run();
    g.rig.front.dropCache();   // the made-up data reuses its addresses

    for (int again = 0; again < 2; again++) {    // the second time from the kept mesh
      g.fresh();
      gsDrawModel(&m);
      g.run();
      size_t got = 0;
      for (auto& d : sim::draws) got += d.idx.size();
      CHECK(got == tris.size() * 3, "round %d: %zu indices, wanted %zu", round, got, tris.size() * 3);
      if (got != tris.size() * 3) break;
      size_t at = 0;
      for (auto& d : sim::draws) {
        CHECK(d.cull == (m.cullBack ? GPU_CULL_FRONT_CCW : GPU_CULL_NONE), "round %d: cull %d", round, int(d.cull));
        for (size_t i = 0; i < d.idx.size(); i++, at++) {
          const auto& u = used[size_t(tris[at / 3][at % 3])];
          const M34& M = model[size_t(u[0])];
          double e[3], c[4], s[3], o[3];
          apply(M, P[size_t(u[1])].data(), e);
          scr.clip(e, c);
          scr.screen(c, s);
          toEfb(d, d.v[i], g.rig.front.batches.config.target, o);
          w.verts++;
          if (c[3] > 0.5) {
            const double off = std::max(std::fabs(o[0] - s[0]), std::fabs(o[1] - s[1]));
            const double lim = 0.02 * std::max(1.0, std::max(std::fabs(s[0]), std::fabs(s[1])) / 640);
            w.px = std::max(w.px, off / (lim / 0.02));
            CHECK(off < lim, "round %d slot %d: off by %g px at %g %g", round, u[0], off, s[0], s[1]);
          }
          for (size_t q = 0; q < 4; q++) {
            const double want = f.fetchClr[0] ? f.value[2][size_t(u[3])][q] / 255 : 1, err = std::fabs(d.v[i].clr[q] - want);
            w.clr = std::max(w.clr, err);
            CHECK(err < 1e-4, "round %d: colour", round);
          }
          auto coord = [&](const double* t, const M34& p, const float* got2, double q, const char* what) {
            double x[3];
            apply(p, t, x);
            const double err = std::max(std::fabs(got2[0] / q - x[0]), std::fabs(got2[1] / q - x[1])) / (1 + std::fabs(x[0]) + std::fabs(x[1]));
            w.tex = std::max(w.tex, err);
            CHECK(err < 2e-4, "round %d: %s %g %g, wanted %g %g", round, what, got2[0] / q, got2[1] / q, x[0], x[1]);
          };
          if (reflect) {
            double a[3][3], it[3][3], n[3], l = 0;
            for (size_t y = 0; y < 3; y++) for (size_t z = 0; z < 3; z++) a[y][z] = M[y][z];
            ref::invTranspose(a, it);
            for (int y = 0; y < 3; y++) { n[y] = 0; for (int z = 0; z < 3; z++) n[y] += it[y][z] * N[size_t(u[2])][size_t(z)]; l += n[y] * n[y]; }
            l = std::sqrt(l);
            if (l > 1e-3) { for (double& y : n) y /= l; coord(n, postD[0], d.v[i].tc0, d.v[i].tc0w[0], "reflection"); }
          }
          if (f.fetchTex[0]) {
            const double t[3] = {f.value[4][size_t(u[4])][0], f.value[4][size_t(u[4])][1], 1};
            coord(t, postD[1], d.v[i].tc1, 1, "texture");
          }
        }
        w.tris += long(d.idx.size() / 3);
      }
    }
  }
  const auto& e = g.rig.front.reader.errors;
  CHECK(e.badOpcode == 0 && e.cutList == 0 && e.nestedList == 0 && e.badXfAddress == 0, "stream errors %u %u %u %u", e.badOpcode, e.cutList, e.nestedList, e.badXfAddress);
  CHECK(g.rig.gpu.failed == 0, "failed draws");
  if (!shape) CHECK(g.rig.front.stats.listHits >= uint32_t(rounds), "meshes kept: %u", g.rig.front.stats.listHits);
}

// ---- 3. GSgfx: its nine fixed vertex formats, and those it builds for menus and particles

struct VfAttr { int type, cnt, comp; unsigned char frac, pad[3]; };
struct VfComp { int type, fetch; };
struct Vf { unsigned short flags; unsigned char colours, textures; int index; VfAttr attr[27]; VfComp comp[27]; };

static void testGsgfx(Seen& w) {
  testName = "GSgfx";
  Rng r(5);
  Game g;
  lowUsed = 0;
  gsSetup(0);
  GSgfx_GCFirstInit();
  GSgfx_GCInitState();
  GSgfx_GCReset();
  g.run();
  const auto& err = g.rig.front.reader.errors;
  CHECK(err.badOpcode == 0 && err.badXfAddress == 0 && g.rig.front.reader.idle(), "start-up stream: opcode 0x%02X", err.lastBadOpcode);
  float proj[4][4];
  perspective(proj);
  gsProjection(proj, 0);
  const float one[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
  gsTexMtx(one, 60, 0);
  gsTexMtx(one, 125, 0);
  // The register state the game's reset leaves should already fill the picture.
  const ScreenMap sm = screenMap(g.rig.front.state.xf, g.rig.front.state.bp, g.rig.front.batches.config.target);
  CHECK(sm.visible && sm.viewport.w == 240 && sm.viewport.h == 320, "viewport after the game's reset: %d x %d", sm.viewport.w, sm.viewport.h);
  const ref::Xform scr = screenOnly();
  static const int prims[7] = {0x80, 0x90, 0x98, 0xA0, 0xA8, 0xB0, 0xB8};
  for (int round = 0; round < 900; round++) {
    if (round % 100 == 0) { g.rig.front.dropCache(); lowUsed = 0; }
    Vf* vf;
    if (round % 3 == 0) vf = static_cast<Vf*>(GSgfxVFGetPredef(round / 3 % 9));
    else vf = static_cast<Vf*>(GSgfxVFBuildTemp(int(r.u(2)), r.chance(0.5) ? 3 : 4, 0, 0, (unsigned char)r.u(3), 5, (unsigned char)r.u(5), 1, r.chance(0.5) ? 4 : r.chance(0.5) ? 3 : 0));
    CHECK(vf != nullptr, "format");
    GSgfx_GCWriteVtxDesc(vf->comp);
    GSgfx_GCWriteVtxAttrFmt(unsigned(vf->index), vf->attr);
    const int nTex = vf->textures;
    for (unsigned i = 0; i < 4; i++) GSgfx_GCWriteTexCoordGen(i, 1, int(4 + i), 60, 0, 125);
    GSgfx_GCFlushState();
    M34 view = pose(r, 1, 0.9, 1.1);
    view[2][3] = -30;
    float vm[3][4];
    toFloat(view, vm);
    toDouble(vm, view);
    gsPosMtx(vm, 0);   // the layer sets matrix 9 in its own shadow; a reset leaves 0
    gsCull(0);
    g.run();
    // The number of coordinates in use is the material side's to set; here straight in the register.
    { Bytes b; b.xfu(0x103F, uint32_t(nTex)); g.rig.feed(b); }
    const int first = nTex > 3 ? int(r.u(2)) : 0;
    for (int u = 0; u < kTexUnits; u++) { g.rig.gpu.bind[u] = UnitBinding(); if (u + first < nTex) g.rig.gpu.bind[u].coord = int8_t(u + first); }

    const int prim = prims[r.u(7)];
    const int n = prim == 0x80 ? 4 * (1 + int(r.u(5))) : 3 + int(r.u(15));
    struct V { double p[3], clr[4], t[4][2]; };
    std::vector<V> vs(static_cast<size_t>(n));
    Bytes body;
    for (V& v : vs) {
      v = V();
      for (double& c : v.clr) c = 1;
      for (int a = 0; vf->comp[a].type != 0xFF; a++) {
        const VfAttr& at = vf->attr[a];
        CHECK(at.type == vf->comp[a].type && vf->comp[a].fetch == 1, "entry %d", a);
        if (at.type == 11 || at.type == 12) {
          for (int k = 0; k < 4; k++) { const uint32_t c = r.u(256); body.u8(c); if (at.type == 11) v.clr[k] = c / 255.0; }
          continue;
        }
        double* to = at.type == 9 ? v.p : v.t[at.type - 13];
        const int comps = at.type == 9 ? 2 + at.cnt : 1 + at.cnt;
        for (int k = 0; k < comps; k++) {
          if (at.comp == 4) { const float x = float(r.f(-8, 8)); body.f32(x); to[k] = x; }
          else if (at.comp == 3) { const int x = int(r.u(17)) - 8; body.u16(uint32_t(x) & 0xFFFF); to[k] = x; }
          else { const uint32_t x = r.u(256); body.u8(x); to[k] = x; }
        }
      }
    }
    auto put = [&] { for (uint8_t b : body.b) g.pipe.u8 = b; };
    struct { unsigned short flags, stride; unsigned char* data; unsigned size; void* vf; } dl = {};
    const bool record = r.chance(0.5);
    g.fresh();
    if (record) {
      GSgfxDLBegin(&dl, vf, 1, (unsigned short)n);
      CHECK(dl.stride == body.b.size() / size_t(n), "the game counts %u bytes a vertex, the test wrote %zu", dl.stride, body.b.size() / size_t(n));
      GSgfxDLPrimitiveType(unsigned(prim));
      GSgfxDLBeginSurface((unsigned short)n);
      put();
      GSgfxDLEnd();
      CHECK(dl.size >= body.b.size() + 3 && dl.size % 32 == 0, "list of %u bytes", dl.size);
      GXCallDisplayList(dl.data, dl.size);
    } else {
      g.pipe.u8 = uint8_t(prim | vf->index);
      g.pipe.u16 = uint16_t(n);
      put();
    }
    g.run();
    const auto want = ref::primitives(prim, n);
    size_t got = 0;
    for (auto& d : sim::draws) got += d.idx.size();
    const bool solid = prim < 0xA8;
    // Lines and points become two triangles each; their corners are checked by geo_test.
    const size_t expect = want.size() * (solid ? 3 : 6);
    CHECK(got == expect, "round %d prim 0x%02X: %zu indices, wanted %zu", round, prim, got, expect);
    if (got != expect || !solid) { w.tris += long(got / 3); continue; }
    size_t at = 0;
    for (auto& d : sim::draws) for (size_t i = 0; i < d.idx.size(); i++, at++) {
      const V& v = vs[size_t(want[at / 3][at % 3])];
      double e[3], c[4], s[3], o[3];
      apply(view, v.p, e);
      scr.clip(e, c);
      scr.screen(c, s);
      toEfb(d, d.v[i], g.rig.front.batches.config.target, o);
      const double off = std::max(std::fabs(o[0] - s[0]), std::fabs(o[1] - s[1]));
      w.px = std::max(w.px, off);
      CHECK(off < 0.02, "round %d: off by %g px at %g %g", round, off, s[0], s[1]);
      for (int q = 0; q < 4; q++) { const double x = std::fabs(d.v[i].clr[q] - v.clr[q]); w.clr = std::max(w.clr, x); CHECK(x < 1e-4, "round %d: colour", round); }
      for (int u = 0; u < kTexUnits; u++) if (u + first < nTex) {
        const float* t = u == 0 ? d.v[i].tc0 : u == 1 ? d.v[i].tc1 : d.v[i].tc2;
        const double* x = v.t[u + first];
        const double q = std::max(std::fabs(t[0] - x[0]), std::fabs(t[1] - x[1])) / (1 + std::fabs(x[0]) + std::fabs(x[1]));
        w.tex = std::max(w.tex, q);
        CHECK(q < 2e-4, "round %d unit %d: %g %g, wanted %g %g", round, u, t[0], t[1], x[0], x[1]);
      }
      w.verts++;
    }
    w.tris += long(got / 3);
  }
  CHECK(err.badOpcode == 0 && err.cutList == 0 && err.nestedList == 0 && err.badXfAddress == 0 && g.rig.front.reader.idle(), "stream errors");
  CHECK(g.rig.gpu.failed == 0, "failed draws");
}

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);   // a stop inside the game code must not swallow its message
  const std::string shader = argc > 1 ? argv[1] : "../../../platform/n3ds/gx/geo.v.pica";
  if (!sim::loadShader(shader.c_str())) { std::printf("can't read %s\n", shader.c_str()); return 1; }
  low = static_cast<uint8_t*>(mmap(reinterpret_cast<void*>(0x10000000), kLow, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0));
  if (low == MAP_FAILED) { std::printf("no memory at 0x10000000 on this machine\n"); return 1; }
  auto show = [](const char* n, const Seen& w) { std::printf("%-44s %7ld vertices %7ld triangles  worst: %.5f px, texture %.2g, colour %.2g\n", n, w.verts, w.tris, w.px, w.tex, w.clr); };
  Seen a, b, c, d, e, f, h;
  testSolids(a); show("SDK solids (GXDraw.c)", a);
  testModels(GS_RIGID, "rigid models", 200, 21, b); show("rigid models (pobj.cpp)", b);
  testModels(GS_SHARED, "two-bone models", 200, 22, c); show("models shared by two bones", c);
  testModels(GS_ENVELOPE, "skinned models", 400, 23, d); show("skinned models, 1 to 10 matrices", d);
  testModels(GS_SHAPE_BLEND, "blended shapes", 150, 24, e); show("shape animation, one blend", e);
  testModels(GS_SHAPE_ADD, "added shapes", 150, 25, f); show("shape animation, added shapes", f);
  testGsgfx(h); show("GSgfx formats and lists (vf, dl, gamecube)", h);
  for (auto& p : sim::problems) { std::printf("  hardware rule broken: %s\n", p.c_str()); failures++; }
  if (sim::linearBytes != 0) { std::printf("  linear memory leaked: %ld bytes\n", sim::linearBytes); failures++; }
  std::printf("%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
