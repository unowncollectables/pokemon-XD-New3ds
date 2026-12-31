// Tests for the state around the TEV: alpha test, blending, depth, lighting,
// fog, warps and copies. Needs no game source and no 3DS tools.
//
// usage: mat_state_test path/to/mat_light.pica [path/to/geo.v.pica]
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <random>
#include <sstream>
#include <vector>

#include "mat_fog.h"
#include "mat_light.h"
#include "mat_regs.h"
#include "mat_state.h"
#include "mat_warp.h"
#include "vsh_sim.h"
using namespace xdgx;

static int failed = 0, checks = 0;
#define CHECK(x, ...) do { checks++; if (!(x)) { if (failed++ < 20) { printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)
static std::mt19937 gen(7);
static int rnd(int n) { return int(gen() % uint32_t(n)); }
static double frnd(double a, double b) { return a + (b - a) * (gen() / 4294967295.0); }

// ------------------------------------------------------------ reference rules

static bool gx_cmp(int f, int a, int b) { switch (f) { case 0: return false; case 1: return a < b; case 2: return a == b; case 3: return a <= b; case 4: return a > b; case 5: return a != b; case 6: return a >= b; default: return true; } }
static bool gx_alpha(const GxPixelState& s, int a) {
  const bool x = gx_cmp(s.ac0, a, s.ref0), y = gx_cmp(s.ac1, a, s.ref1);
  return s.ac_op == 0 ? x && y : s.ac_op == 1 ? x || y : s.ac_op == 2 ? x != y : x == y;
}
static bool pica_cmp(int f, int a, int b) { switch (f) { case 0: return false; case 1: return true; case 2: return a == b; case 3: return a != b; case 4: return a < b; case 5: return a <= b; case 6: return a > b; default: return a >= b; } }

struct Px { double c[4]; double z; int st; };
static double gx_factor(int f, bool src, const double* s, const double* d, int k, bool has_alpha) {
  const double da = has_alpha ? d[3] : 1;
  switch (f) { case 0: return 0; case 1: return 1; case 2: return src ? d[k] : s[k]; case 3: return 1 - (src ? d[k] : s[k]); case 4: return s[3]; case 5: return 1 - s[3]; case 6: return da; default: return 1 - da; }
}
static int gx_logic(int op, int s, int d) {
  int v = 0;
  switch (op) { case 0: v = 0; break; case 1: v = s & d; break; case 2: v = s & ~d; break; case 3: v = s; break; case 4: v = ~s & d; break; case 5: v = d; break; case 6: v = s ^ d; break; case 7: v = s | d; break;
    case 8: v = ~(s | d); break; case 9: v = ~(s ^ d); break; case 10: v = ~d; break; case 11: v = s | ~d; break; case 12: v = ~s; break; case 13: v = ~s | d; break; case 14: v = ~(s & d); break; default: v = 255; }
  return v & 255;
}
static int pica_logic(int op, int s, int d) {   // libctru's numbering
  int v = 0;
  switch (op) { case 0: v = 0; break; case 1: v = s & d; break; case 2: v = s & ~d; break; case 3: v = s; break; case 4: v = 255; break; case 5: v = ~s; break; case 6: v = d; break; case 7: v = ~d; break;
    case 8: v = ~(s & d); break; case 9: v = s | d; break; case 10: v = ~(s | d); break; case 11: v = s ^ d; break; case 12: v = ~(s ^ d); break; case 13: v = ~s & d; break; case 14: v = s | ~d; break; default: v = ~s | d; }
  return v & 255;
}
static double sat(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void gx_pixel(const GxPixelState& g, const double* s, double z, Px* p) {
  const bool a = gx_alpha(g, int(s[3] * 255 + 0.5));
  const bool zp = !g.z_test || (g.z_func == 0 ? false : g.z_func == 7 ? true : g.z_func == 1 ? z < p->z : g.z_func == 2 ? z == p->z : g.z_func == 3 ? z <= p->z : g.z_func == 4 ? z > p->z : g.z_func == 5 ? z != p->z : z >= p->z);
  if (zp && g.z_test && g.z_write && (g.z_before_tex || a)) p->z = z;
  if (!zp || !a) return;
  double o[4];
  for (int k = 0; k < 4; k++) {
    if (g.blend_type == 1) o[k] = sat(s[k] * gx_factor(g.src, true, s, p->c, k, g.target_has_alpha) + p->c[k] * gx_factor(g.dst, false, s, p->c, k, g.target_has_alpha));
    else if (g.blend_type == 2) o[k] = gx_logic(g.logic_op, int(s[k] * 255 + 0.5), int(p->c[k] * 255 + 0.5)) / 255.0;
    else if (g.blend_type == 3) o[k] = sat(p->c[k] - s[k]);
    else o[k] = s[k];
  }
  for (int k = 0; k < 3; k++) if (g.color_update) p->c[k] = o[k];
  if (g.alpha_update && g.target_has_alpha) p->c[3] = o[3];
}
static double pf(int f, const double* s, const double* d, int k) {
  switch (f) { case PB_ZERO: return 0; case PB_ONE: return 1; case PB_SRC_COLOR: return s[k]; case PB_INV_SRC_COLOR: return 1 - s[k]; case PB_DST_COLOR: return d[k]; case PB_INV_DST_COLOR: return 1 - d[k];
    case PB_SRC_ALPHA: return s[3]; case PB_INV_SRC_ALPHA: return 1 - s[3]; case PB_DST_ALPHA: return d[3]; case PB_INV_DST_ALPHA: return 1 - d[3]; default: return NAN; }
}
static void pica_pixel(const PicaPixelState& g, const double* s, double z, int ref, Px* p) {
  if (g.alpha_test && !pica_cmp(g.alpha_func, int(s[3] * 255 + 0.5), g.alpha_ref)) return;
  if (g.stencil == MST_EQUAL_REF && p->st != ref) return;
  if (g.depth_test) {
    const bool ok = g.depth_func == PT_NEVER ? false : g.depth_func == PT_ALWAYS ? true : g.depth_func == PT_EQUAL ? z == p->z : g.depth_func == PT_NOTEQUAL ? z != p->z : g.depth_func == PT_LESS ? z < p->z : g.depth_func == PT_LEQUAL ? z <= p->z : g.depth_func == PT_GREATER ? z > p->z : z >= p->z;
    if (!ok) return;
    if (g.depth_write) p->z = z;
  }
  if (g.stencil == MST_WRITE_REF) p->st = ref;
  double o[4];
  for (int k = 0; k < 4; k++) {
    if (g.logic) { o[k] = pica_logic(g.logic_op, int(s[k] * 255 + 0.5), int(p->c[k] * 255 + 0.5)) / 255.0; continue; }
    const double a = s[k] * pf(k < 3 ? g.src_rgb : g.src_a, s, p->c, k), b = p->c[k] * pf(k < 3 ? g.dst_rgb : g.dst_a, s, p->c, k);
    o[k] = sat(g.eq == PE_ADD ? a + b : g.eq == PE_SUBTRACT ? a - b : b - a);
  }
  for (int k = 0; k < 4; k++) if (g.write_mask >> k & 1) p->c[k] = o[k];
}

static void alpha_tests() {
  long one = 0, two = 0, none = 0, no = 0, total = 0;
  long pair_ok = 0, pairs = 0;
  for (int f0 = 0; f0 < 8; f0++) for (int f1 = 0; f1 < 8; f1++) for (int op = 0; op < 4; op++) {
    bool all = true;
    for (int r0 = 0; r0 < 256; r0++) for (int r1 = 0; r1 < 256; r1++) {
      GxPixelState s = {}; s.ac0 = uint8_t(f0); s.ac1 = uint8_t(f1); s.ac_op = uint8_t(op); s.ref0 = uint8_t(r0); s.ref1 = uint8_t(r1);
      PicaAlphaTest t[2]; const int n = mat_alpha_tests(s, t);
      total++;
      if (n < 0) { no++; all = false; continue; }
      (n == 0 ? none : n == 1 ? one : two)++;
      bool ok = true;
      // Both sides only change next to a reference value, so these stand for all 256.
      const int probe[10] = {0, 1, 254, 255, r0 - 1, r0, r0 + 1, r1 - 1, r1, r1 + 1};
      for (int q = 0; q < 10 && ok; q++) {
        const int a = probe[q];
        if (a < 0 || a > 255) continue;
        int hits = 0; for (int i = 0; i < n; i++) hits += pica_cmp(t[i].func, a, t[i].ref);
        ok = hits == int(gx_alpha(s, a));                  // never passed twice either
      }
      if (!ok) CHECK(false, "alpha %d %d / %d / %d %d", f0, r0, op, f1, r1);
    }
    pairs++; pair_ok += all;
  }
  checks++;
  printf("alpha test: %ld settings tried: one PICA test %ld, two draws %ld, nothing passes %ld, no exact way %ld\n", total, one, two, none, no);
  printf("            %ld of %ld function pairs work for every reference value\n", pair_ok, pairs);
}

static MatPlan plan_of(int passes) { MatPlan p; memset(&p, 0, sizeof p); p.num_passes = uint8_t(passes); return p; }

static void pixels() {
  long tried = 0, refused = 0, split = 0, stencil = 0;
  for (int n = 0; n < 400000; n++) {
    GxPixelState g = {};
    g.blend_type = uint8_t(rnd(4)); g.src = uint8_t(rnd(8)); g.dst = uint8_t(rnd(8)); g.logic_op = uint8_t(rnd(16));
    g.color_update = rnd(8); g.alpha_update = rnd(2); g.target_has_alpha = rnd(2);
    g.z_test = rnd(4); g.z_write = rnd(2); g.z_func = uint8_t(rnd(8)); g.z_before_tex = rnd(2);
    g.ac0 = uint8_t(rnd(8)); g.ac1 = uint8_t(rnd(8)); g.ac_op = uint8_t(rnd(4)); g.ref0 = uint8_t(rnd(256)); g.ref1 = uint8_t(rnd(3) ? g.ref0 : rnd(256));
    // Two passes whose sum or product is the material, one opaque layer.
    const bool two = g.blend_type == 0 && rnd(2);
    MatPlan p = plan_of(two ? 2 : 1);
    const bool mul = rnd(2);
    if (two) { p.pass[1].eq = PE_ADD; p.pass[1].src_rgb = mul ? PB_DST_COLOR : PB_ONE; p.pass[1].dst_rgb = mul ? PB_ZERO : PB_ONE; }
    MatDrawList l;
    tried++;
    if (!mat_state_plan(g, p, &l)) { refused++; continue; }
    split += (l.flags & MSF_SPLIT_ALPHA) != 0;
    const int layers = l.flags & MSF_LATER_PASS_LOOSE ? 1 : 3;
    Px a, b;
    for (int k = 0; k < 3; k++) a.c[k] = rnd(256) / 255.0;
    a.c[3] = g.target_has_alpha ? rnd(256) / 255.0 : 1; a.z = rnd(9) / 8.0; a.st = 0; b = a;
    double x[3][4], y[3][4], z[3]; double sum[3][4];
    for (int i = 0; i < layers; i++) {
      z[i] = rnd(9) / 8.0;
      for (int j = 0; j < i; j++) if (z[i] == z[j]) z[i] += 1 / 64.0;   // distinct depths inside one mesh
      for (int k = 0; k < 4; k++) { x[i][k] = rnd(256) / 255.0; y[i][k] = k == 3 ? 1 : rnd(256) / 255.0; sum[i][k] = k == 3 ? x[i][3] : !two ? x[i][k] : mul ? x[i][k] * y[i][k] : sat(x[i][k] + y[i][k]); }
      if (rnd(2)) x[i][3] = sum[i][3] = std::min(255, std::max(0, g.ref0 + rnd(3) - 1)) / 255.0;
    }
    // Equal depths between passes of different layers would need luck on real numbers; give every layer its own.
    for (int i = 0; i < layers; i++) gx_pixel(g, sum[i], z[i], &a);
    for (int d = 0; d < l.num; d++) {
      stencil += l.draw[d].px.stencil == MST_WRITE_REF;
      for (int i = 0; i < layers; i++) pica_pixel(l.draw[d].px, l.draw[d].pass ? y[i] : x[i], z[i], 5, &b);
    }
    if (l.flags & MSF_DEPTH_AFTER_TEST) continue;          // known to differ, flagged
    if (l.flags & MSF_SPLIT_ALPHA && layers > 1) continue; // order of overlapping layers may change
    double e = 0; for (int k = 0; k < 3 + g.target_has_alpha; k++) e = std::max(e, fabs(a.c[k] - b.c[k]));
    CHECK(e < 2.1 / 255 && a.z == b.z, "pixel state: off by %.1f of 255, z %g %g, blend %d %d %d alpha %d %d %d z %d %d %d two %d", e * 255, a.z, b.z, g.blend_type, g.src, g.dst, g.ac0, g.ac_op, g.ac1, g.z_test, g.z_write, g.z_func, two);
  }
  printf("pixel state: %ld random states, %ld refused with a reason, %ld with a split alpha test, %ld using the stencil\n", tried, refused, split, stencil);
  // What the game sets on its own must all work, each with one draw per pass.
  CHECK(mat_alpha_unused(mat_state_default(0, false)) && !mat_alpha_unused(mat_state_default(0x40000000, false)), "alpha_unused");
  const uint32_t modes[] = {0, 0x40000000, 0x60000000, 0x20000000, 0x08000000, 0x48000000, 0x68000000, 0x28000000};
  for (uint32_t m : modes) { MatDrawList l; const GxPixelState g = mat_state_default(m, false); CHECK(mat_state_plan(g, plan_of(1), &l) && l.num == 1 && l.flags == 0, "default state %08x", m); }
  const GxPeDesc own[] = {{0x13, 0, 0, 0xFF, 1, 4, 5, 0xF, 1, 7, 0, 7}, {0x33, 0, 0, 0xFF, 1, 4, 5, 0xF, 1, 4, 1, 0}, {9, 0, 0, 0, 0, 4, 5, 15, 7, 7, 0, 7}};
  for (auto& d : own) { MatDrawList l; const bool ok = mat_state_plan(mat_state_from_pedesc(d, false), plan_of(1), &l); CHECK(ok && l.num == 1, "game's own state, fail %d", l.fail); }
  // Offscreen plans: opaque passes into the second target, then the material's own blend.
  MatPlan off = plan_of(3); off.flags = MF_OFFSCREEN; MatDrawList l;
  CHECK(mat_state_plan(mat_state_default(0x40000000, false), off, &l) && l.num == 4 && l.draw[3].pass == MAT_PASS_COMPOSITE && !l.draw[3].offscreen && l.draw[3].px.src_rgb == PB_SRC_ALPHA && l.draw[0].px.src_rgb == PB_ONE && !l.draw[2].px.depth_write && l.draw[3].px.depth_write, "offscreen list");
}

// ------------------------------------------------------------------ lighting

static uint32_t bits(float f) { uint32_t w; memcpy(&w, &f, 4); return w; }
static void unit3(double* v) { double l = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); for (int i = 0; i < 3; i++) v[i] /= l; }

struct Scene { GxLighting g; uint32_t mem[128], reg[8]; int kind[8]; };
// Lights the way the game sets them up.
static Scene scene(int lights) {
  Scene s; memset(&s, 0, sizeof s);
  int dm = 0, sm = 0;
  const float shin = float(frnd(1, 100));
  for (int i = 0; i < lights; i++) {
    double d[3] = {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)}; unit3(d);
    uint32_t* w = s.mem + 16 * i;
    w[3] = uint32_t(rnd(256)) << 24 | uint32_t(rnd(256)) << 16 | uint32_t(rnd(256)) << 8 | uint32_t(rnd(256));
    const int k = s.kind[i] = rnd(3);
    if (k == 0) { w[4] = w[7] = bits(1); for (int j = 0; j < 3; j++) w[10 + j] = bits(float(d[j] * 1048576)); dm |= 1 << i; }
    if (k == 1) {
      double h[3] = {d[0], d[1], d[2] + 1}; unit3(h);
      w[6] = bits(1); w[7] = bits(shin / 2); w[9] = bits(1 - shin / 2);
      for (int j = 0; j < 3; j++) { w[10 + j] = bits(float(d[j] * 1048576)); w[13 + j] = bits(float(h[j])); }
      sm |= 1 << i;
    }
    if (k == 2) {
      const float a[3] = {rnd(2) ? 1.f : float(frnd(-4, 0)), float(frnd(0, 3)), float(frnd(0, 2))}, q[3] = {1, float(frnd(0, 0.1)), float(frnd(0, 0.01))};
      for (int j = 0; j < 3; j++) { w[4 + j] = bits(a[j]); w[7 + j] = bits(q[j]); w[10 + j] = bits(float(frnd(-30, 30))); w[13 + j] = bits(float(-d[j])); }
      dm |= 1 << i;
    }
  }
  auto lm = [](int m) { return uint32_t((m & 15) << 2 | (m >> 4) << 11); };
  s.reg[0] = gen(); s.reg[1] = gen() & 0xFF; s.reg[2] = rnd(2) ? 0xFFFFFFFF : gen(); s.reg[3] = 0xFFFFFF00 | uint32_t(rnd(256));
  const uint32_t lit = 2 | 2u << 7 | 3u << 9, spec = 2 | 1u << 9;
  s.reg[4] = lit | lm(dm) | uint32_t(rnd(2));
  s.reg[5] = spec | lm(sm);
  const bool vtx_alpha = rnd(2);
  s.reg[6] = vtx_alpha ? 1 : lit | lm(dm) | uint32_t(rnd(2));
  s.reg[7] = vtx_alpha ? lit | lm(rnd(2) ? dm : dm & rnd(256)) : 0;
  if (!rnd(6)) s.reg[4] = uint32_t(rnd(2));                // unlit
  mat_lighting_from_xf(s.mem, s.reg, &s.g);
  return s;
}

// The rules once more, in double precision and without the rounding steps.
static void gx_light(const Scene& s, const double* p, const double* n, const uint8_t* vtx, double out[2][4]) {
  for (int i = 0; i < 2; i++) for (int k = 0; k < 4; k++) {
    const uint32_t c = s.reg[4 + (k == 3 ? 2 : 0) + i];
    auto ch = [k](uint32_t w) { return double(w >> (24 - 8 * k) & 255) / 255; };
    const double mat = c & 1 ? vtx[k] / 255.0 : ch(s.reg[2 + i]);
    if (!(c & 2)) { out[i][k] = mat; continue; }
    double sum = c & 0x40 ? vtx[k] / 255.0 : ch(s.reg[i]);
    const int mask = int((c >> 2 & 15) | (c >> 11 & 15) << 4), diff = c >> 7 & 3;
    for (int j = 0; j < 8; j++) if (mask >> j & 1) {
      const uint32_t* w = s.mem + 16 * j; float q[13]; memcpy(q + 1, w + 4, 48);
      const float *a = q + 1, *kk = q + 4, *pos = q + 7, *dir = q + 10;
      double L[3] = {pos[0] - p[0], pos[1] - p[1], pos[2] - p[2]}; const double d = sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
      for (double& v : L) v /= d;
      const double nl = L[0] * n[0] + L[1] * n[1] + L[2] * n[2];
      double at = 1;
      if (c & 0x200) {
        if (c & 0x400) { const double x = std::max(0.0, L[0] * dir[0] + L[1] * dir[1] + L[2] * dir[2]); at = std::max(0.0, a[0] + a[1] * x + a[2] * x * x) / (kk[0] + kk[1] * d + kk[2] * d * d); }
        else { const double x = nl >= 0 ? std::max(0.0, n[0] * dir[0] + n[1] * dir[1] + n[2] * dir[2]) : 0; at = std::max(0.0, a[0] + a[1] * x + a[2] * x * x) / (kk[0] + kk[1] * x + kk[2] * x * x); }
      }
      sum += at * (diff == 0 ? 1 : diff == 1 ? nl : std::max(0.0, nl)) * ch(w[3]);
    }
    out[i][k] = mat * sat(sum);
  }
}

static void lighting(const char* block, const char* geo) {
  // The block alone, with the few declarations it leans on, at the numbers the geometry shader gives them.
  std::ifstream bf(block); std::stringstream bs; bs << bf.rdbuf();
  CHECK(!bs.str().empty(), "can't read %s", block);
  const char* decl = ".fvec lacc0, lmat0, lbase, lm0, lm1, lselp, lselq, lt[15]\n.ivec ldirs, lspecs, lfulls\n.bool lhasdir, lhasspec, lhasfull, lmatvtx, lspeca\n";
  vsh::Shader sh;
  std::istringstream text(".fvec pad[71], misc, pad2, pad3\n.bool g0, g1, g2, g3, g4, g5, g6, g7, g8, g9\n" + std::string(decl) + ".proc main\n" + bs.str() + "\nend\n.end\n");
  CHECK(sh.load(text, false), "block doesn't parse");
  for (auto& p : sh.problems) CHECK(false, "%s", p.c_str());
  CHECK(sh.f["misc"] == 71 && sh.f["lacc0"] == 74 && sh.f["lt"] == 81 && sh.nf == 96 && sh.b["lhasdir"] == 10, "uniform places");
  printf("lighting block: %d instructions\n", sh.instructions);

  long packed = 0, cpu = 0; int reasons[5] = {}; double worst_sw = 0, worst_sh = 0; int most = 0; long over = 0, samples = 0;
  for (int n = 0; n < 60000; n++) {
    const Scene s = scene(rnd(9));
    MatVertex v; memset(&v, 0, sizeof v);
    for (int k = 0; k < 3; k++) { v.swz0[k] = v.swz1[k] = uint8_t(k); }
    v.a0_src = v.a1_src = 3; v.q0 = 1;
    float tint[3]; const bool scalar = mat_spec_tint(s.g, tint);
    const int mode = rnd(3);
    for (int k = 0; k < 3; k++) { v.base[k] = mode == 1 ? float(frnd(0, 0.5)) : 0; v.m0[k] = float(frnd(0, 1)); v.m1[k] = mode == 2 ? float(frnd(0, 1)) : 0; }
    if (mode == 0 && scalar) v.alpha_is_spec = true;
    else { v.p0 = float(frnd(0, 1)); v.p1 = 1 - v.p0; v.q0 = 1; v.q1 = rnd(2) ? -1.f : 0; }
    MatLightUniforms u; MatLightFail why;
    const bool ok = mat_light_pack(s.g, v, tint, &u, &why);
    if (ok) {
      packed++;
      memcpy(sh.c[74], u.acc0, 16); memcpy(sh.c[75], u.mat0, 16); memcpy(sh.c[76], u.base, 16); memcpy(sh.c[77], u.m0, 16); memcpy(sh.c[78], u.m1, 16); memcpy(sh.c[79], u.selp, 16); memcpy(sh.c[80], u.selq, 16); memcpy(sh.c[81], u.light, sizeof u.light);
      const float misc[4] = {1, 1, 0, 1e-20f}; memcpy(sh.c[71], misc, 16);
      const int cnt[3] = {u.num_dir, u.num_spec, u.num_full}, step[3] = {2, 3, 4}; int at = 0;
      for (int k = 0; k < 3; k++) { sh.bv[10 + k] = cnt[k]; sh.iv[k][0] = cnt[k] - 1; sh.iv[k][1] = at; sh.iv[k][2] = step[k]; at += cnt[k] * step[k]; }
      sh.bv[13] = u.mat_vertex; sh.bv[14] = u.alpha_is_spec;
    } else { cpu++; reasons[why]++; }
    for (int t = 0; t < 3; t++) {
      double p[3] = {frnd(-20, 20), frnd(-20, 20), frnd(-40, -1)}, nn[3] = {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)}; unit3(nn);
      uint8_t vtx[2][4]; for (auto& a : vtx) for (auto& b : a) b = uint8_t(rnd(256));
      double ch[2][4]; gx_light(s, p, nn, vtx[0], ch);
      const float pf3[3] = {float(p[0]), float(p[1]), float(p[2])}, nf[3] = {float(nn[0]), float(nn[1]), float(nn[2])};
      uint8_t sw[2][4]; mat_light_eval(s.g, pf3, nf, vtx, sw);
      for (int i = 0; i < 2; i++) for (int k = 0; k < 4; k++) if (!(i == 1 && (s.reg[k == 3 ? 7 : 5] & 1))) worst_sw = std::max(worst_sw, fabs(sw[i][k] - ch[i][k] * 255));
      if (!ok) continue;
      double want[4];
      for (int k = 0; k < 3; k++) want[k] = sat(v.base[k] + v.m0[k] * ch[0][k] + v.m1[k] * ch[1][k]);
      const int top = tint[0] >= tint[1] && tint[0] >= tint[2] ? 0 : tint[1] >= tint[2] ? 1 : 2;
      want[3] = v.alpha_is_spec ? ch[1][top] / tint[top] : sat((v.p0 + v.p1 * ch[0][3]) * (v.q0 + v.q1 * ch[1][3]));
      for (int k = 0; k < 3; k++) { sh.r[0][k] = pf3[k]; sh.r[3][k] = nf[k]; }
      sh.r[0][3] = sh.r[3][3] = 1;
      for (int k = 0; k < 4; k++) sh.r[9][k] = vtx[0][k] / 255.f;
      for (int k = 10; k < 16; k++) for (float& f : sh.r[k]) f = NAN;   // nothing may lean on old values
      CHECK(sh.run(), "shader stopped");
      most = std::max(most, sh.executed);
      double e = 0; for (int k = 0; k < 4; k++) e = isnan(sh.r[9][k]) ? 1 : std::max(e, fabs(sh.r[9][k] - want[k]));
      samples++; over += e * 255 > 0.6;
      worst_sh = std::max(worst_sh, e);
      float cv[4]; mat_vertex_color(v, sw, tint, cv);
      for (int k = 0; k < 3; k++) CHECK(fabs(cv[k] - want[k]) * 255 < 5, "software vertex colour off by %.2f", fabs(cv[k] - want[k]) * 255);
    }
  }
  CHECK(worst_sw < 6.0, "software lighting off by %.2f", worst_sw);
  CHECK(worst_sh * 255 < 1.5, "shader lighting off by %.2f of 255", worst_sh * 255);
  printf("lighting: 60000 random set-ups (0-8 lights): %ld fit the shader, %ld go to the CPU (too many lights %d, light kind %d, second channel %d)\n", packed, cpu, reasons[LF_TOO_MANY], reasons[LF_KIND], reasons[LF_SECOND_CHANNEL]);
  printf("          worst error of 255: software with GX's rounding %.2f, shader %.3f (%ld of %ld samples over 0.6); longest run %d instructions\n", worst_sw, worst_sh * 255, over, samples, most);

  // In place inside the geometry shader, when that file is at hand.
  if (geo) {
    std::ifstream gf(geo); std::stringstream gs; gs << gf.rdbuf();
    std::string g = gs.str(); const size_t mark = g.find("; ---- LIGHTING ----"), first = g.find(".bool clipped"), out = g.find(".out ");
    if (mark == std::string::npos || first == std::string::npos) printf("geometry shader: no lighting mark found, not tried\n");
    else {
      std::string d(decl), fv = d.substr(0, d.find('\n') + 1), rest = d.substr(fv.size());
      g.insert(mark, bs.str() + "\n"); g.insert(out, ".bool unused9\n" + rest); g.insert(first, fv);
      vsh::Shader all; std::istringstream is(g);
      CHECK(all.load(is, false), "combined shader doesn't parse");
      for (auto& p : all.problems) CHECK(false, "combined: %s", p.c_str());
      CHECK(all.f["lacc0"] == 74 && all.b["lhasdir"] == 10, "combined: places %d %d", all.f["lacc0"], all.b["lhasdir"]);
      printf("geometry shader with the block in place: %d of 512 instructions, %d of 96 vectors\n", all.instructions, all.nf);
    }
  }
  // Highlight curve through the hardware table.
  for (float sh2 : {1.f, 10.f, 50.f, 100.f}) {
    uint32_t t[256]; mat_frag_spec_table(sh2 / 2, 1 - sh2 / 2, t); double w = 0;
    for (int i = 0; i <= 5000; i++) { const double x = i / 5000.0, y = x * x / (sh2 / 2 + (1 - sh2 / 2) * x * x); w = std::max(w, fabs(mat_frag_spec_lookup(t, float(x)) - y)); }
    printf("highlight table, shininess %3.0f: worst error %.2f of 255\n", sh2, w * 255);
    CHECK(w * 255 < 5, "highlight table");
  }
  int same = 0, fits = 0;
  for (int n = 0; n < 2000; n++) { Scene s = scene(4); MatFragSpec f; if (mat_frag_spec(s.g, &f)) { fits++; int c = 0; for (int i = 0; i < 4; i++) c += s.kind[i] == 1; same += c == f.num; } }
  CHECK(fits == 2000 && same == fits, "fragment light set-up %d %d", fits, same);
}

// ----------------------------------------------------------------------- fog

// What citro3d would do by default (near 1, far 0), to show why the port does not use it.
static DepthMap ordinary(float p4, float p5) { DepthMap m; m.p4 = p4; m.p5 = p5; m.scale = -1; m.offset = 0; return m; }

static void fog() {
  struct Cam { float n, f; } cams[] = {{1, 1000}, {1, 30000}, {10, 5000}, {0.1f, 20000}};
  const int types[] = {GF_LINEAR, GF_EXP, GF_EXP2, GF_REV_EXP, GF_REV_EXP2};
  for (int linear = 0; linear < 2; linear++) for (auto& c : cams) {
    const float p4 = -c.n / (c.f - c.n), p5 = -c.f * c.n / (c.f - c.n);
    double worst = 0, sum = 0; long cnt = 0, bad = 0;
    for (int t : types) for (int range = 0; range < 4; range++) {
      GxFog g = {uint8_t(t), 0, 0, {10, 20, 30, 0}};
      const float a[4] = {0.05f, 0.2f, 0, 0.3f}, b[4] = {0.5f, 0.6f, 1, 1};
      g.start = c.f * a[range]; g.end = c.f * b[range];
      // The game's matrices have p4 = -n/(f-n), p5 = -fn/(f-n): clip z = -w at the near plane, 0 at the far.
      const DepthMap m = linear ? depthMap(p4, p5, false) : ordinary(p4, p5);
      uint32_t tab[128]; mat_fog_table(g, m, tab);
      for (int i = 0; i <= 2000; i++) {
        const float d = c.n + (c.f - c.n) * float(i) / 2000, z = depthAt(m, d);
        CHECK(z > -1e-3 && z < 1.001, "depth %g out of range at %g", z, d);
        const double e = fabs((1 - mat_fog_lookup(tab, z)) - mat_fog_amount(g, d));
        worst = std::max(worst, e); sum += e; cnt++; bad += e > 4.0 / 255;
      }
    }
    printf("fog, near %g far %g, %s: worst %.0f of 255, average %.2f, over 4 in %.1f%% of the distance\n", c.n, c.f, linear ? "w-buffer (even steps)" : "z-buffer (citro3d's default)", worst * 255, sum / cnt * 255, 100.0 * bad / cnt);
    if (linear) CHECK(worst * 255 < 16, "fog w-buffer worst %.1f", worst * 255);
  }
  // Orthographic, and distances back from depths.
  const DepthMap o = depthMap(-1.f / 99, -100.f / 99, true), r = ordinary(-1.f / 99, -100.f / 99), p = depthMap(-1.f / 99, -100.f / 99, false, 0.5f, 0.9f);
  for (int i = 1; i <= 100; i++) for (const DepthMap& m : {o, r, p}) CHECK(fabs(distanceAt(m, depthAt(m, float(i))) - i) < 0.05, "distance %d comes back as %g", i, distanceAt(m, depthAt(m, float(i))));
  CHECK(mat_fog_color({2, 0, 1, {1, 2, 3, 4}}, FOG_NORMAL) == 0x030201 && mat_fog_color({2, 0, 1, {1, 2, 3, 4}}, FOG_WHITE) == 0xFFFFFF, "fog colours");
}

// ---------------------------------------------------------------------- warp

static void warp() {
  const uint8_t v[3] = {255, 255, 255}, rest[3] = {128, 128, 128}; float o[2];
  mat_warp_offset(mat_warp_screen(1), v, o);
  CHECK(fabs(o[0] - 127.5) < 1e-3 && fabs(o[1] - 127.5) < 1e-3, "screen warp %g %g", o[0], o[1]);
  mat_warp_offset(mat_warp_model(4, 1, -1), rest, o); CHECK(o[0] == 0 && o[1] == 0, "model warp at rest");
  mat_warp_offset(mat_warp_model(4, 1, -1), v, o); CHECK(fabs(o[0] - 127 / 4.0) < 0.2 && fabs(o[1] + 127 / 4.0) < 0.2, "model warp %g %g", o[0], o[1]);
  mat_warp_offset(mat_warp_model(0.01f, 1, 0), v, o); CHECK(fabs(o[0] - 127) < 0.2 && o[1] == 0, "model warp close up");

  // Made-up maps: soft puffs like particles give, then a hard-edged one as the bad case.
  for (int hard = 0; hard < 2; hard++) for (int size = 0; size < 3; size++) {
    const int cols = size == 0 ? 40 : size == 1 ? 64 : 64, rows = size == 0 ? 30 : size == 1 ? 32 : 48;
    double worst = 0, sum = 0; long n = 0;
    for (int trial = 0; trial < 20; trial++) {
      struct Puff { double x, y, r, s; } p[8];
      for (auto& q : p) q = {frnd(0, 640), frnd(0, 480), frnd(40, 160), frnd(20, 90)};
      auto f = [&](double x, double y) { double a = 0; for (auto& q : p) { const double d = hypot(x - q.x, y - q.y) / q.r; a += hard ? (d < 1 ? q.s : 0) : q.s * exp(-4 * d * d); } return std::min(255.0, a); };
      std::vector<uint8_t> map(size_t(cols * rows));
      for (int y = 0; y < rows; y++) for (int x = 0; x < cols; x++) map[size_t(y * cols + x)] = uint8_t(f((x + 0.5) * 640 / cols, (y + 0.5) * 480 / rows) + 0.5);
      std::vector<MatWarpVertex> g(size_t(cols * rows)); const GxIndirect w = mat_warp_screen(1);
      mat_warp_grid(w, map.data(), cols, rows, g.data());
      std::vector<uint16_t> ix(size_t((cols - 1) * (rows - 1) * 6)); CHECK(mat_warp_grid_indices(cols, rows, ix.data()) == int(ix.size()), "grid size");
      double area = 0;
      for (size_t t = 0; t < ix.size(); t += 3) {
        const MatWarpVertex &a = g[ix[t]], &b = g[ix[t + 1]], &c = g[ix[t + 2]];
        area += fabs((b.x - a.x) * double(c.y - a.y) - (c.x - a.x) * double(b.y - a.y)) / 2;
        for (int k = 0; k < 2; k++) {
          double q = frnd(0, 1), r = frnd(0, 1); if (q + r > 1) { q = 1 - q; r = 1 - r; }
          const double x = a.x + q * (b.x - a.x) + r * (c.x - a.x), y = a.y + q * (b.y - a.y) + r * (c.y - a.y);
          const double du = (a.u + q * (b.u - a.u) + r * (c.u - a.u)) * 640 - x, want = 0.5 * f(x, y);
          const double e = fabs(du - want); worst = std::max(worst, e); sum += e; n++;
        }
      }
      CHECK(fabs(area - 640 * 480) < 1, "grid covers %.0f pixels", area);
    }
    printf("screen warp on a %dx%d grid, %s map: shift off by %.2f game pixels on average, %.1f at worst (shifts reach 127)\n", cols, rows, hard ? "hard-edged" : "soft", sum / n, worst);
    if (!hard) CHECK(sum / n < 1, "grid too coarse");
  }
  // Tiled order: lay an image out as the PICA stores it and fetch through the index.
  const int W = 64, H = 32; std::vector<int> mem(size_t(W * H), -1);
  int at = 0;
  for (int ty = 0; ty < H; ty += 8) for (int tx = 0; tx < W; tx += 8) for (int z = 0; z < 64; z++) {
    int x = 0, y = 0; for (int b = 0; b < 3; b++) { x |= (z >> 2 * b & 1) << b; y |= (z >> (2 * b + 1) & 1) << b; }
    mem[size_t(at++)] = (ty + y) * W + tx + x;
  }
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) CHECK(mem[mat_warp_tiled_element(x, y, W)] == y * W + x, "tile order at %d %d", x, y);

  MatCopyPlan c;
  CHECK(mat_copy_plan(GCF_B8, 640, 480, 0.5f, &c) && c.tex_w == 512 && c.tex_h == 256 && c.used_w == 320 && c.used_h == 240 && c.read[0] == 2 && c.read[3] == 2, "map copy");
  CHECK(mat_copy_plan(GCF_I4, 384, 384, 2 / 3.f, &c) && c.tex_w == 256 && c.used_w == 256 && c.flags == MC_LUMA, "shadow copy %d %d", c.tex_w, c.used_w);
  CHECK(!mat_copy_plan(GCF_RGBA8, 4000, 10, 1, &c) && !mat_copy_plan(99, 64, 64, 1, &c), "copies that can't be");
  // Shadow: the same point of the picture must come out, wherever row 0 is.
  for (int n = 0; n < 2000; n++) {
    float m[3][4], t[3][4]; for (auto& r : m) for (float& f : r) f = float(frnd(-2, 2));
    const bool flip = rnd(2); mat_copy_plan(GCF_I4, 640, 480, 0.5f, &c); mat_shadow_texmtx(m, c, flip, t);
    const double p[4] = {frnd(-5, 5), frnd(-5, 5), frnd(-5, 5), 1}; double a[3] = {}, b[3] = {};
    for (int r = 0; r < 3; r++) for (int k = 0; k < 4; k++) { a[r] += m[r][k] * p[k]; b[r] += t[r][k] * p[k]; }
    if (fabs(a[2]) < 0.05) continue;
    const double u = a[0] / a[2] * 320, v2 = a[1] / a[2] * 240, u2 = b[0] / b[2] * 512, w2 = b[1] / b[2] * 256;
    CHECK(fabs(u - u2) < 0.01 * (1 + fabs(u)) && fabs((flip ? 256 - w2 : w2) - v2) < 0.01 * (1 + fabs(v2)), "shadow matrix %g %g / %g %g", u, v2, u2, w2);
  }
}

// A few register words written out by hand. gx_regs/ checks the reader at length
// against the game's own library, but needs its source.
static void registers() {
  MatRegs r; r.clear();
  r.write(0x40000017); r.write(0x41000000 | 1 | 1 << 3 | 5 << 5 | 4 << 8); r.write(0xF3000000 | 4 << 16 | 4 << 19 | 10);
  CHECK(r.dirty() == MatRegs::D_PIXEL, "dirty %d", r.dirty());
  GxPixelState p = r.pixel();
  CHECK(p.z_test && p.z_write && p.z_func == GC_LEQUAL && p.blend_type == GBT_BLEND && p.src == GBF_SRC_ALPHA && p.dst == GBF_INV_SRC_ALPHA && p.color_update && !p.alpha_update && p.ac0 == GC_GREATER && p.ref0 == 10 && !p.target_has_alpha, "pixel registers");
  r.write(0xFE000010); r.write(0x40000000);                     // only the write bit
  p = r.pixel(); CHECK(!p.z_write && p.z_test && p.z_func == GC_LEQUAL, "masked write");
  r.write(0x40000000); CHECK(!r.pixel().z_test, "the mask holds for one write");
  // The same number twice: a colour register, then a constant.
  r.write(0xE2000000 | 0x7FF | 100 << 12); r.write(0xE2800000 | 200 | 50 << 12);
  r.write(0x00000000 | 1 << 10); r.write(0x28000000 | 1 << 6 | 2 | 1 << 3 | 7 << 7 | 1 << 19);
  MatGxState t; r.tev(&t);
  CHECK(t.num_stages == 2 && t.reg[1][0] == -1 && t.reg[1][3] == 100 && t.kcolor[1][0] == 200 && t.kcolor[1][3] == 50, "colour registers");
  CHECK(t.stage[0].map == 2 && t.stage[0].coord == 1 && t.stage[0].chan == MGX_CHAN_NONE && t.stage[1].map == 0xFF && t.stage[1].chan == MGX_CHAN_COLOR1A1 && t.swap[2][3] == 3, "stage order");
}

int main(int argc, char** argv) {
  if (argc < 2) { printf("usage: mat_state_test mat_light.pica [geo.v.pica]\n"); return 2; }
  alpha_tests(); pixels(); lighting(argv[1], argc > 2 ? argv[2] : nullptr); fog(); warp(); registers();
  if (failed) { printf("%d of %d checks FAILED\n", failed, checks); return 1; }
  printf("all %d checks passed\n", checks);
  return 0;
}
