// See mat_plan.h. Four steps:
//   1. decode   GX stages -> a formula graph (nodes), folding as it is built
//   2. fit      one formula -> PICA instructions -> a schedule on six stages
//   3. split    formulas that do not fit -> several passes that blend
//   4. emit     schedule -> register-level pass description
#include "mat_plan.h"

#include <math.h>
#include <string.h>

#include <memory>
#include <new>

namespace xdgx {
namespace {

// ------------------------------------------------------------------ graph

struct Ref {
  int16_t n = -1;
  bool inv = false;               // read as 1 - x
  bool operator==(const Ref& o) const { return n == o.n && inv == o.inv; }
};
inline Ref operator~(Ref r) { r.inv = !r.inv; return r; }

enum Kind : uint8_t {
  N_CONST, N_TEX, N_VTX, N_SPEC_SCALAR, N_FRAG_SPEC,   // leaves
  N_MUL,    // product of 1..6
  N_ADD,    // a + b
  N_SUB,    // a - b
  N_ADDS,   // a + b - 1/2
  N_LERP,   // a*(1-c) + b*c
  N_CMP     // GX comparison: the PICA has no equivalent
};
enum Comp : uint8_t { C_RGB, C_A, C_R, C_G, C_B };

enum { MAX_IN = 8, MAX_NODES = 320 };
// How deep a formula may nest. Functions here call themselves along it, so this
// bounds the stack they take; 16 GX stages stay below it.
enum { MAX_HEIGHT = 80 };

struct Node {
  Kind k = N_CONST;
  bool scalar = false;            // one number instead of rgb
  bool closed = false;            // N_VTX: its clamp can act, so no more folding into it
  uint8_t scale = 0;              // result times 1 << scale, then clamped
  uint8_t nin = 0;
  uint8_t height = 0;             // of the formula below it; add_node sets it
  uint8_t tex = 0, comp = 0;      // N_TEX: binding index and component
  Ref in[MAX_IN];
  float c[3] = {0, 0, 0};         // N_CONST; N_FRAG_SPEC: scale
  // N_VTX rgb:    base + m0*chan0 + m1*chan1
  // N_VTX scalar: (c[0] + m0[0]*a0) * (c[1] + m1[0]*a1)
  float m0[3] = {0, 0, 0}, m1[3] = {0, 0, 0};
  uint8_t s0[3] = {0, 1, 2}, s1[3] = {0, 1, 2};
};

inline bool nearf(float a, float b) { return fabsf(a - b) < 1e-5f; }
inline bool near3(const float* a, const float* b) { return nearf(a[0], b[0]) && nearf(a[1], b[1]) && nearf(a[2], b[2]); }
inline float sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

struct Graph {
  Node node[MAX_NODES];
  int count = 0;
  bool overflow = false;
  bool fold_const_into_vertex = true;
  uint32_t flags = 0;
  MatTexBind bind[16];
  int num_bind = 0;

  const Node& at(Ref r) const { return node[r.n]; }

  Ref add_node(const Node& n) {
    for (int i = 0; i < count; i++) if (same(node[i], n)) return Ref{int16_t(i), false};
    int height = 0;
    for (int i = 0; i < n.nin; i++) if (node[n.in[i].n].height >= height) height = node[n.in[i].n].height + 1;
    if (count == MAX_NODES || height > MAX_HEIGHT) { overflow = true; return Ref{0, false}; }
    node[count] = n;
    node[count].height = uint8_t(height);
    return Ref{int16_t(count++), false};
  }
  static bool same(const Node& a, const Node& b) {
    if (a.k != b.k || a.scalar != b.scalar || a.scale != b.scale || a.nin != b.nin || a.tex != b.tex || a.comp != b.comp || a.closed != b.closed) return false;
    for (int i = 0; i < a.nin; i++) if (!(a.in[i] == b.in[i])) return false;
    return near3(a.c, b.c) && near3(a.m0, b.m0) && near3(a.m1, b.m1) && !memcmp(a.s0, b.s0, 3) && !memcmp(a.s1, b.s1, 3);
  }

  // ---- leaves
  Ref konst(float r, float g, float b) { Node n; n.c[0] = sat(r); n.c[1] = sat(g); n.c[2] = sat(b); return add_node(n); }
  Ref konst1(float v) { Node n; n.scalar = true; n.c[0] = n.c[1] = n.c[2] = sat(v); return add_node(n); }
  bool is_const(Ref r) const { return at(r).k == N_CONST; }
  bool is_vtx(Ref r) const { return at(r).k == N_VTX && !r.inv; }
  void cval(Ref r, float out[3]) const { for (int i = 0; i < 3; i++) out[i] = r.inv ? 1 - at(r).c[i] : at(r).c[i]; }
  bool is_all(Ref r, float v) const { if (!is_const(r)) return false; float c[3]; cval(r, c); return nearf(c[0], v) && nearf(c[1], v) && nearf(c[2], v); }
  bool is_gray(Ref r) const { if (!is_const(r)) return false; float c[3]; cval(r, c); return nearf(c[0], c[1]) && nearf(c[1], c[2]); }

  // Push a pending "1 - x" into leaves that can hold it.
  Ref norm(Ref r) {
    if (!r.inv) return r;
    const Node& s = at(r);
    if (s.k == N_CONST) { Node n = s; for (float& v : n.c) v = 1 - v; return add_node(n); }
    if (s.k == N_VTX && !s.scalar) {
      Node n = s;
      for (int i = 0; i < 3; i++) { n.c[i] = 1 - s.c[i]; n.m0[i] = -s.m0[i]; n.m1[i] = -s.m1[i]; }
      return add_node(n);
    }
    if (s.k == N_VTX && nearf(s.m1[0], 0)) {
      Node n = s; n.c[0] = 1 - s.c[0] * s.c[1]; n.m0[0] = -s.m0[0] * s.c[1]; n.c[1] = 1;
      return add_node(n);
    }
    if (s.k == N_VTX && nearf(s.m0[0], 0)) {
      Node n = s; n.c[1] = 1 - s.c[0] * s.c[1]; n.m1[0] = -s.m1[0] * s.c[0]; n.c[0] = 1;
      return add_node(n);
    }
    return r;
  }

  Ref texture(uint8_t map, uint8_t coord, const uint8_t swz_in[4], bool alpha) {
    uint8_t swz[4] = {swz_in[0], swz_in[1], swz_in[2], swz_in[3]};
    Node n; n.k = N_TEX;
    static const uint8_t comp_of[4] = {C_R, C_G, C_B, C_A};
    if (alpha) {                              // one channel: any plain binding can deliver it
      n.scalar = true; n.comp = comp_of[swz[3]];
      n.tex = binding(map, coord, plain);
    } else if (swz[0] == swz[1] && swz[1] == swz[2]) {
      n.scalar = true; n.comp = comp_of[swz[0]];
      n.tex = binding(map, coord, plain);
    } else {
      n.comp = C_RGB;
      swz[3] = 3;                             // alpha always goes through its own reads
      n.tex = binding(map, coord, swz);
    }
    return add_node(n);
  }
  static constexpr uint8_t plain[4] = {0, 1, 2, 3};
  uint8_t binding(uint8_t map, uint8_t coord, const uint8_t swz[4]) {
    for (int i = 0; i < num_bind; i++)
      if (bind[i].map == map && bind[i].coord == coord && !memcmp(bind[i].swz, swz, 4)) return uint8_t(i);
    if (num_bind == 16) { overflow = true; return 0; }
    bind[num_bind].map = map; bind[num_bind].coord = coord; memcpy(bind[num_bind].swz, swz, 4);
    return uint8_t(num_bind++);
  }
  Ref raster(int chan, const uint8_t swz[4], bool alpha) {
    if (chan < 0) return alpha ? konst1(0) : konst(0, 0, 0);
    Node n; n.k = N_VTX;
    if (alpha) {                              // swz[3] is 3 unless a swap table moves it
      n.scalar = true; n.c[0] = n.c[1] = 1; n.s0[0] = n.s1[0] = 3;
      if (chan == 0) { n.c[0] = 0; n.m0[0] = 1; n.s0[0] = swz[3]; } else { n.c[1] = 0; n.m1[0] = 1; n.s1[0] = swz[3]; }
    } else {
      for (int i = 0; i < 3; i++) {
        (chan == 0 ? n.m0 : n.m1)[i] = 1;
        (chan == 0 ? n.s0 : n.s1)[i] = swz[i];
      }
    }
    return add_node(n);
  }

  // ---- vertex colour algebra
  static bool uses0(const Node& n) { return n.m0[0] != 0 || n.m0[1] != 0 || n.m0[2] != 0; }
  static bool uses1(const Node& n) { return n.m1[0] != 0 || n.m1[1] != 0 || n.m1[2] != 0; }
  // out = ka*a + kb*b + k0 for rgb operands that are constants or vertex values
  bool vtx_linear(Ref a, const float ka[3], Ref b, const float kb[3], const float k0[3], int scale, Ref* out) {
    Node n; n.k = N_VTX;
    bool have0 = false, have1 = false, any = false;
    for (int i = 0; i < 3; i++) n.c[i] = k0[i];
    const Ref rs[2] = {a, b};
    const float* ks[2] = {ka, kb};
    for (int j = 0; j < 2; j++) {
      if (rs[j].n < 0) continue;
      Ref r = norm(rs[j]);
      const Node s = at(r);
      if (r.inv || (s.k != N_CONST && s.k != N_VTX)) return false;
      if (s.k == N_VTX && (s.scalar || s.closed)) return false;
      if (s.k == N_VTX) any = true;
      for (int i = 0; i < 3; i++) n.c[i] += ks[j][i] * s.c[i];
      if (s.k != N_VTX) continue;
      if (uses0(s)) { if (have0 && memcmp(n.s0, s.s0, 3)) return false; memcpy(n.s0, s.s0, 3); have0 = true; for (int i = 0; i < 3; i++) n.m0[i] += ks[j][i] * s.m0[i]; }
      if (uses1(s)) { if (have1 && memcmp(n.s1, s.s1, 3)) return false; memcpy(n.s1, s.s1, 3); have1 = true; for (int i = 0; i < 3; i++) n.m1[i] += ks[j][i] * s.m1[i]; }
    }
    if (!any) return false;
    float g = float(1 << scale);
    bool may_clamp = false;
    for (int i = 0; i < 3; i++) {
      n.c[i] *= g; n.m0[i] *= g; n.m1[i] *= g;
      float hi = n.c[i], lo = n.c[i];
      (n.m0[i] > 0 ? hi : lo) += n.m0[i];
      (n.m1[i] > 0 ? hi : lo) += n.m1[i];
      if (hi > 1.0001f || lo < -0.0001f) may_clamp = true;
    }
    if (may_clamp) { flags |= MF_VERTEX_CLAMP; n.closed = true; }
    *out = add_node(n);
    return true;
  }

  // ---- operators (each folds what it can)
  Ref mul(const Ref* r, int nr, int scale) {
    Ref f[2 * MAX_IN]; int n = 0;
    for (int i = 0; i < nr; i++) {
      Ref x = norm(r[i]);
      const Node& s = at(x);
      if (s.k == N_MUL && !x.inv && s.scale == 0) {
        for (int j = 0; j < s.nin; j++) if (n < 2 * MAX_IN) f[n++] = s.in[j]; else overflow = true;
      } else if (n < 2 * MAX_IN) f[n++] = x; else overflow = true;
    }
    // constants together; vertex values together where the vertex shader can hold the product
    bool scalar = true;
    for (int i = 0; i < n; i++) scalar &= at(f[i]).scalar;
    float k[3] = {1, 1, 1}, ks = 1; bool have_k = false, have_ks = false;
    int m = 0, vrgb = -1, vsca = -1;
    for (int i = 0; i < n; i++) {
      const Node s = at(f[i]);
      if (s.k == N_CONST) {
        float c[3]; cval(f[i], c);
        if (s.scalar) { ks *= c[0]; have_ks = true; } else { for (int j = 0; j < 3; j++) k[j] *= c[j]; have_k = true; }
        continue;
      }
      if (s.k == N_VTX && s.scalar && !s.closed && !f[i].inv) {
        if (vsca >= 0) {
          Node o = at(f[vsca]);
          bool o0 = o.m0[0] != 0, o1 = o.m1[0] != 0, s0 = s.m0[0] != 0, s1 = s.m1[0] != 0;
          if (!(o0 && s0) && !(o1 && s1)) {
            Node p = o;
            float a0, am, b0, bm;
            if (s0) { a0 = s.c[0] * o.c[0]; am = s.m0[0] * o.c[0]; p.s0[0] = s.s0[0]; } else { a0 = o.c[0] * s.c[0]; am = o.m0[0] * s.c[0]; }
            if (s1) { b0 = s.c[1] * o.c[1]; bm = s.m1[0] * o.c[1]; p.s1[0] = s.s1[0]; } else { b0 = o.c[1] * s.c[1]; bm = o.m1[0] * s.c[1]; }
            p.c[0] = a0; p.m0[0] = am; p.c[1] = b0; p.m1[0] = bm;
            if (am != 0 && bm != 0) flags |= MF_VERTEX_PRODUCT;
            f[vsca] = add_node(p);
            continue;
          }
        } else vsca = m;
      }
      if (s.k == N_VTX && !s.scalar && !f[i].inv && vrgb < 0) vrgb = m;
      f[m++] = f[i];
    }
    n = m;
    if (!have_k && have_ks) for (int j = 0; j < 3; j++) k[j] = ks;
    else if (have_k && have_ks) for (int j = 0; j < 3; j++) k[j] *= ks;
    if (have_k || have_ks) {
      if (nearf(k[0], 0) && nearf(k[1], 0) && nearf(k[2], 0)) return scalar ? konst1(0) : konst(0, 0, 0);
      bool gray = nearf(k[0], k[1]) && nearf(k[1], k[2]);
      if (n == 0) { float g = float(1 << scale); return scalar ? konst1(k[0] * g) : konst(k[0] * g, k[1] * g, k[2] * g); }
      if (!(gray && nearf(k[0], 1))) {
        if (fold_const_into_vertex && vrgb >= 0) {
          const float zero[3] = {0, 0, 0}; Ref v;
          if (vtx_linear(f[vrgb], k, Ref{}, zero, zero, 0, &v)) { f[vrgb] = v; goto folded; }
        }
        if (fold_const_into_vertex && gray && vsca >= 0) {
          Node p = at(f[vsca]);
          p.c[0] *= k[0]; p.m0[0] *= k[0];
          f[vsca] = add_node(p);
          goto folded;
        }
        // a grey factor stays a single number, so it can sit in the alpha slot
        f[n++] = gray && !have_k ? konst1(k[0]) : konst(k[0], k[1], k[2]);
      }
    }
  folded:
    if (n == 1 && scale == 0) return f[0];
    if (n == 1 && at(f[0]).k == N_VTX && !at(f[0]).closed && !f[0].inv) {
      const Node s = at(f[0]);
      if (!s.scalar) {
        const float one[3] = {1, 1, 1}, zero[3] = {0, 0, 0}; Ref v;
        if (vtx_linear(f[0], one, Ref{}, zero, zero, scale, &v)) return v;
      } else {
        Node p = s; float g = float(1 << scale);
        p.c[0] *= g; p.m0[0] *= g; p.closed = true; flags |= MF_VERTEX_CLAMP;
        return add_node(p);
      }
    }
    if (n > MAX_IN) { overflow = true; n = MAX_IN; }
    // canonical order, so equal products are recognised
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && key(f[j]) < key(f[j - 1]); j--) { Ref t = f[j]; f[j] = f[j - 1]; f[j - 1] = t; }
    Node o; o.k = N_MUL; o.scalar = scalar; o.scale = uint8_t(scale); o.nin = uint8_t(n);
    for (int i = 0; i < n; i++) o.in[i] = f[i];
    return add_node(o);
  }
  static int key(Ref r) { return r.n * 2 + r.inv; }
  Ref mul2(Ref a, Ref b, int scale = 0) { Ref r[2] = {a, b}; return mul(r, 2, scale); }
  Ref scaled(Ref a, int scale) { return scale ? mul(&a, 1, scale) : a; }

  Ref bin(Kind k, Ref a, Ref b, int scale) {
    a = norm(a); b = norm(b);
    bool scalar = at(a).scalar && at(b).scalar;
    float ka[3] = {1, 1, 1}, kb[3], k0[3];
    for (int i = 0; i < 3; i++) { kb[i] = k == N_SUB ? -1.f : 1.f; k0[i] = k == N_ADDS ? -0.5f : 0.f; }
    if (is_const(a) && is_const(b)) {
      float x[3], y[3]; cval(a, x); cval(b, y);
      float g = float(1 << scale);
      for (int i = 0; i < 3; i++) x[i] = (x[i] + kb[i] * y[i] + k0[i]) * g;
      return scalar ? konst1(x[0]) : konst(x[0], x[1], x[2]);
    }
    if (k != N_ADDS && is_all(b, 0)) return scaled(a, scale);
    if (k == N_ADD && is_all(a, 0)) return scaled(b, scale);
    if (k == N_ADDS && is_all(b, 0.5f)) return scaled(a, scale);
    if (k == N_ADDS && is_all(a, 0.5f)) return scaled(b, scale);
    Ref v;
    if (!scalar && vtx_linear(a, ka, b, kb, k0, scale, &v)) return v;
    Node o; o.k = k; o.scalar = scalar; o.scale = uint8_t(scale); o.nin = 2; o.in[0] = a; o.in[1] = b;
    if (k != N_SUB && key(b) < key(a)) { o.in[0] = b; o.in[1] = a; }
    return add_node(o);
  }

  Ref lerp(Ref a, Ref b, Ref c, int scale) {
    a = norm(a); b = norm(b); c = norm(c);
    if (is_all(c, 0) || a == b) return scaled(a, scale);
    if (is_all(c, 1)) return scaled(b, scale);
    if (is_all(a, 0)) return mul2(b, c, scale);
    if (is_all(b, 0)) return mul2(a, ~c, scale);
    if (scale == 0 && is_all(a, 1)) return norm(~mul2(c, ~b));
    if (scale == 0 && is_all(b, 1)) return norm(~mul2(~a, ~c));
    if (is_const(c)) {
      float k[3], ka[3]; cval(c, k);
      for (int i = 0; i < 3; i++) ka[i] = 1 - k[i];
      if (is_const(a) && is_const(b)) {
        float x[3], y[3]; cval(a, x); cval(b, y); float g = float(1 << scale);
        for (int i = 0; i < 3; i++) x[i] = (x[i] * ka[i] + y[i] * k[i]) * g;
        return at(a).scalar && at(b).scalar && at(c).scalar ? konst1(x[0]) : konst(x[0], x[1], x[2]);
      }
      const float zero[3] = {0, 0, 0}; Ref v;
      if (vtx_linear(a, ka, b, k, zero, scale, &v)) return v;
    } else if (is_const(a) && is_const(b)) {
      float x[3], y[3], d[3]; cval(a, x); cval(b, y);
      for (int i = 0; i < 3; i++) d[i] = y[i] - x[i];
      const float zero[3] = {0, 0, 0}; Ref v;
      if (vtx_linear(c, d, Ref{}, zero, x, scale, &v)) return v;
    }
    Node o; o.k = N_LERP; o.scalar = at(a).scalar && at(b).scalar && at(c).scalar;
    o.scale = uint8_t(scale); o.nin = 3; o.in[0] = a; o.in[1] = b; o.in[2] = c;
    return add_node(o);
  }

  // Substitutes one node everywhere. Without noinline a compiler lays several levels into one another.
  __attribute__((noinline)) Ref rebuild(Ref r, int from, Ref to) {
    if (r.n == from) return r.inv ? ~to : to;
    const int nin = at(r).nin;
    if (!nin) return r;
    Ref in[MAX_IN]; bool changed = false;
    for (int i = 0; i < nin; i++) { const Ref was = at(r).in[i]; in[i] = rebuild(was, from, to); changed |= !(in[i] == was); }
    return changed ? remade(r, in) : r;
  }
  // The same node over other ones. Apart from rebuild, whose stack counts for every level.
  __attribute__((noinline)) Ref remade(Ref r, const Ref* in) {
    const Node s = at(r);
    Ref o;
    switch (s.k) {
      case N_MUL: o = mul(in, s.nin, s.scale); break;
      case N_LERP: o = lerp(in[0], in[1], in[2], s.scale); break;
      default: o = bin(s.k, in[0], in[1], s.scale); break;
    }
    if (r.inv) o = ~o;
    return norm(o);
  }
};
constexpr uint8_t Graph::plain[4];

// ----------------------------------------------------------------- decode

struct Decoder {
  Graph& g;
  const MatGxState& gx;
  struct Val {
    Ref r;
    bool over = false;            // GX left it unclamped and it can leave 0..1
    Ref d, l;                     // the sum it came from: r = d + l
  };
  Val col[4], alp[4];

  Decoder(Graph& gr, const MatGxState& s) : g(gr), gx(s) {
    for (int i = 0; i < 4; i++) {
      const int16_t* v = gx.reg[i];
      col[i].r = g.konst(v[0] / 255.f, v[1] / 255.f, v[2] / 255.f);
      alp[i].r = g.konst1(v[3] / 255.f);
    }
  }

  static float eighth(int sel) { return (8 - sel) / 8.f; }
  Ref konst_c(int sel) {
    if (sel < 8) return g.konst1(eighth(sel));
    if (sel < 0x10) { const uint8_t* k = gx.kcolor[sel & 3]; return g.konst(k[0] / 255.f, k[1] / 255.f, k[2] / 255.f); }
    return g.konst1(gx.kcolor[sel & 3][(sel - 0x10) >> 2] / 255.f);
  }
  Ref konst_a(int sel) {
    if (sel < 8) return g.konst1(eighth(sel));
    return g.konst1(gx.kcolor[sel & 3][(sel - 0x10) >> 2 & 3] / 255.f);
  }
  static int chan_of(uint8_t c) { return c == MGX_CHAN_COLOR0A0 || c == 0 || c == 2 ? 0 : c == MGX_CHAN_COLOR1A1 || c == 1 || c == 3 ? 1 : -1; }

  Val plain_val(Ref r) { Val v; v.r = r; return v; }
  Val arg_c(const MatGxStage& s, int in) {
    switch (in) {
      case MGX_CC_CPREV: return col[0];
      case MGX_CC_APREV: return alp[0];
      case MGX_CC_C0: return col[1];
      case MGX_CC_A0: return alp[1];
      case MGX_CC_C1: return col[2];
      case MGX_CC_A1: return alp[2];
      case MGX_CC_C2: return col[3];
      case MGX_CC_A2: return alp[3];
      case MGX_CC_TEXC: return plain_val(g.texture(s.map, s.coord, gx.swap[s.tex_swap & 3], false));
      case MGX_CC_TEXA: return plain_val(g.texture(s.map, s.coord, gx.swap[s.tex_swap & 3], true));
      case MGX_CC_RASC: return plain_val(g.raster(chan_of(s.chan), gx.swap[s.ras_swap & 3], false));
      case MGX_CC_RASA: return plain_val(g.raster(chan_of(s.chan), gx.swap[s.ras_swap & 3], true));
      case MGX_CC_ONE: return plain_val(g.konst1(1));
      case MGX_CC_HALF: return plain_val(g.konst1(0.5f));
      case MGX_CC_KONST: return plain_val(konst_c(s.kcsel));
      default: return plain_val(g.konst1(0));
    }
  }
  Val arg_a(const MatGxStage& s, int in) {
    switch (in) {
      case MGX_CA_APREV: return alp[0];
      case MGX_CA_A0: return alp[1];
      case MGX_CA_A1: return alp[2];
      case MGX_CA_A2: return alp[3];
      case MGX_CA_TEXA: return plain_val(g.texture(s.map, s.coord, gx.swap[s.tex_swap & 3], true));
      case MGX_CA_RASA: return plain_val(g.raster(chan_of(s.chan), gx.swap[s.ras_swap & 3], true));
      case MGX_CA_KONST: return plain_val(konst_a(s.kasel));
      default: return plain_val(g.konst1(0));
    }
  }

  // prev + a*x - b*x with the sum left unclamped in between: the emboss bump
  // pair. Rewritten so that every step stays inside 0..1:
  //   prev + ((1/2)(1-x) + (a - b + 1/2) x) - 1/2
  bool emboss(const Val& d, Ref l2, Ref* out) {
    if (d.l.n < 0) return false;
    Ref f1[MAX_IN], f2[MAX_IN], both[MAX_IN]; int n1 = 0, n2 = 0, nb = 0;
    auto factors = [&](Ref r, Ref* f, int& n) {
      const Node& s = g.at(r);
      if (s.k == N_MUL && !r.inv && s.scale == 0) for (int i = 0; i < s.nin; i++) f[n++] = s.in[i];
      else f[n++] = r;
    };
    factors(d.l, f1, n1); factors(l2, f2, n2);
    for (int i = 0; i < n1; i++)
      for (int j = 0; j < n2; j++)
        if (f1[i] == f2[j]) { both[nb++] = f1[i]; f1[i] = f1[--n1]; f2[j] = f2[--n2]; i--; break; }
    if (!nb) return false;
    Ref a = n1 ? g.mul(f1, n1, 0) : g.konst1(1), b = n2 ? g.mul(f2, n2, 0) : g.konst1(1);
    Ref s = g.bin(N_ADDS, a, ~b, 0);
    Ref m = g.lerp(g.konst1(0.5f), s, g.mul(both, nb, 0), 0);
    *out = g.bin(N_ADDS, d.d, m, 0);
    return true;
  }

  Val half(const MatGxHalf& h, const Val& a, const Val& b, const Val& c, const Val& d, bool scalar) {
    Val out;
    if (h.op >= 8) { Node n; n.k = N_CMP; n.scalar = scalar; out.r = g.add_node(n); return out; }
    if (a.over || b.over || c.over) g.flags |= MF_EARLY_CLAMP;
    Ref l = g.lerp(a.r, b.r, c.r, 0);
    bool sub = h.op == MGX_OP_SUB;
    if (d.over && sub && h.bias == MGX_BIAS_0 && h.scale == MGX_SCALE_1 && h.clamp && emboss(d, l, &out.r)) return out;
    if (d.over) g.flags |= MF_EARLY_CLAMP;
    const Ref half1 = g.konst1(0.5f), quarter = g.konst1(0.25f);
    if (h.scale == MGX_SCALE_HALF) {
      Ref m = g.lerp(d.r, sub ? ~l : l, half1, 0);           // (d + l)/2, or (d - l)/2 + 1/2
      if (!sub) out.r = h.bias == MGX_BIAS_0 ? m : g.bin(h.bias == MGX_BIAS_ADDHALF ? N_ADD : N_SUB, m, quarter, 0);
      else if (h.bias == MGX_BIAS_ADDHALF) out.r = g.bin(N_SUB, m, quarter, 0);
      else out.r = g.bin(N_SUB, m, h.bias == MGX_BIAS_0 ? half1 : g.konst1(0.75f), 0);
    } else {
      int sc = h.scale;
      if (!sub) {
        if (h.bias == MGX_BIAS_0) out.r = g.bin(N_ADD, d.r, l, sc);
        else if (h.bias == MGX_BIAS_SUBHALF) out.r = g.bin(N_ADDS, d.r, l, sc);
        else out.r = g.bin(N_ADD, g.bin(N_ADD, d.r, l, 0), half1, sc);
      } else {
        if (h.bias == MGX_BIAS_0) out.r = g.bin(N_SUB, d.r, l, sc);
        else if (h.bias == MGX_BIAS_ADDHALF) out.r = g.bin(N_ADDS, d.r, ~l, sc);
        else out.r = g.bin(N_SUB, g.bin(N_SUB, d.r, l, 0), half1, sc);
      }
    }
    if (!h.clamp) {
      bool plain_copy = !sub && h.bias == MGX_BIAS_0 && h.scale == MGX_SCALE_1 && (g.is_all(l, 0) || g.is_all(d.r, 0));
      if (!plain_copy) out.over = true;
      else if (g.is_all(l, 0)) out.over = d.over;
      if (out.over && !sub && h.bias == MGX_BIAS_0 && h.scale == MGX_SCALE_1) { out.d = d.r; out.l = l; }
    }
    return out;
  }

  void run(Ref* rc, Ref* ra) {
    for (int i = 0; i < gx.num_stages; i++) {
      const MatGxStage& s = gx.stage[i];
      Val c[4], a[4];
      for (int j = 0; j < 4; j++) { c[j] = arg_c(s, s.c.in[j]); a[j] = arg_a(s, s.a.in[j]); }
      Val vc = half(s.c, c[0], c[1], c[2], c[3], false);
      Val va = half(s.a, a[0], a[1], a[2], a[3], true);
      col[s.c.out & 3] = vc;
      alp[s.a.out & 3] = va;
    }
    if (col[0].over || alp[0].over) g.flags |= MF_EARLY_CLAMP;
    *rc = g.norm(col[0].r);
    *ra = g.norm(alp[0].r);
  }
};

// ----------------------------------------------- instructions and schedule

enum OpdKind : uint8_t { O_CONST, O_TEX, O_PRIM, O_FRAG_SPEC, O_REF };
struct Opd { OpdKind k = O_CONST; bool inv = false, scalar = false; int16_t id = 0; uint8_t comp = 0; };
struct Instr { PicaFunc f; uint8_t n, scale; Opd s[3]; };

enum { MAX_INSTR = 14 };
struct Program {
  Instr rgb[MAX_INSTR], alpha[MAX_INSTR];
  int nrgb = 0, nalpha = 0;
  int root_rgb = -1, root_alpha = -1;
  MatFail fail = FAIL_NONE;
};

struct Selector {
  Graph& g;
  Program& p;
  struct Memo { int16_t id = -1; bool inv = false; };
  struct Tables { int16_t uses[MAX_NODES]; Memo memo[MAX_NODES]; };
  int16_t* uses;
  Memo* memo;

  Selector(Graph& gr, Program& pr, Tables& t) : g(gr), p(pr), uses(t.uses), memo(t.memo) {
    memset(t.uses, 0, sizeof t.uses);
    for (Memo& m : t.memo) m = Memo();
  }
  void count(Ref r) { if (uses[r.n]++) return; for (int i = 0; i < g.at(r).nin; i++) count(g.at(r).in[i]); }

  Opd leaf(Ref r) {
    const Node& s = g.at(r);
    Opd o; o.inv = r.inv; o.scalar = s.scalar;
    switch (s.k) {
      case N_CONST: { Ref c = g.norm(r); o.k = O_CONST; o.inv = false; o.id = c.n; o.scalar = g.at(c).scalar; break; }
      case N_TEX: o.k = O_TEX; o.id = s.tex; o.comp = s.comp; break;
      case N_VTX: case N_SPEC_SCALAR: o.k = O_PRIM; break;
      case N_FRAG_SPEC: o.k = O_FRAG_SPEC; break;
      default: break;
    }
    return o;
  }
  int put(bool scalar, PicaFunc f, int scale, int n, Opd a, Opd b = Opd(), Opd c = Opd()) {
    int& cnt = scalar ? p.nalpha : p.nrgb;
    if (cnt == MAX_INSTR) { p.fail = FAIL_STAGES; return 0; }
    Instr& i = (scalar ? p.alpha : p.rgb)[cnt];
    i.f = f; i.n = uint8_t(n); i.scale = uint8_t(scale); i.s[0] = a; i.s[1] = b; i.s[2] = c;
    return cnt++;
  }
  static Opd ref_to(int id, bool scalar, bool inv) { Opd o; o.k = O_REF; o.id = int16_t(id); o.scalar = scalar; o.inv = inv; return o; }

  // product of factors [0..n-1] as one operand
  Opd product(const Ref* f, int n, bool scalar) {
    Opd acc = value(f[0]);
    for (int i = 1; i < n; i++) acc = ref_to(put(scalar, PF_MODULATE, 0, 2, acc, value(f[i])), scalar, false);
    return acc;
  }
  bool inline_mul(Ref r) { const Node& s = g.at(r); return s.k == N_MUL && !r.inv && s.scale == 0 && s.nin >= 2 && uses[r.n] == 1; }
  bool inline_add(Ref r) { const Node& s = g.at(r); return s.k == N_ADD && !r.inv && s.scale == 0 && uses[r.n] == 1; }
  int cost(Ref r) { const Node& s = g.at(r); if (!s.nin || memo[r.n].id >= 0) return 0; int c = 1; for (int i = 0; i < s.nin; i++) c += cost(s.in[i]); return c; }

  __attribute__((noinline)) Opd value(Ref r) {
    const Node s = g.at(r);
    if (!s.nin && s.k != N_CMP) return leaf(r);
    if (s.k == N_CMP) { p.fail = FAIL_COMPARE; return leaf(r); }
    Memo& m = memo[r.n];
    if (m.id < 0) {
      bool sc = s.scalar;
      switch (s.k) {
        case N_MUL: {
          Ref f[MAX_IN]; for (int i = 0; i < s.nin; i++) f[i] = s.in[i];
          for (int i = 1; i < s.nin; i++) for (int j = i; j > 0 && cost(f[j]) > cost(f[j - 1]); j--) { Ref t = f[j]; f[j] = f[j - 1]; f[j - 1] = t; }
          if (s.nin == 1) { m.id = int16_t(put(sc, PF_REPLACE, s.scale, 1, value(f[0]))); break; }
          int add = -1;
          for (int i = 0; i < s.nin; i++) if (inline_add(f[i])) { add = i; break; }
          if (add >= 0) {
            const Node a = g.at(f[add]);
            Ref rest[MAX_IN]; int nr = 0;
            for (int i = 0; i < s.nin; i++) if (i != add) rest[nr++] = f[i];
            bool rs = true; for (int i = 0; i < nr; i++) rs &= g.at(rest[i]).scalar;
            Opd q = product(rest, nr, rs);
            Opd x = value(a.in[0]), y = value(a.in[1]);
            m.id = int16_t(put(sc, PF_ADD_MULTIPLY, s.scale, 3, x, y, q));
          } else {
            bool rs = true; for (int i = 0; i + 1 < s.nin; i++) rs &= g.at(f[i]).scalar;
            Opd q = product(f, s.nin - 1, rs);
            m.id = int16_t(put(sc, PF_MODULATE, s.scale, 2, q, value(f[s.nin - 1])));
          }
          break;
        }
        case N_ADD: {
          Ref a = s.in[0], b = s.in[1];
          if (inline_mul(b) && (!inline_mul(a) || g.at(b).nin <= g.at(a).nin)) { Ref t = a; a = b; b = t; }
          if (inline_mul(a)) { m.id = int16_t(madd(a, b, s.scale, sc)); break; }
          Opd x = value(a), y = value(b);
          m.id = int16_t(put(sc, PF_ADD, s.scale, 2, x, y));
          break;
        }
        case N_SUB:
          if (s.scale == 0 && inline_mul(s.in[1])) { m.id = int16_t(madd(s.in[1], ~s.in[0], 0, sc)); m.inv = true; break; }
          { Opd x = value(s.in[0]), y = value(s.in[1]); m.id = int16_t(put(sc, PF_SUBTRACT, s.scale, 2, x, y)); }
          break;
        case N_ADDS: { Opd x = value(s.in[0]), y = value(s.in[1]); m.id = int16_t(put(sc, PF_ADD_SIGNED, s.scale, 2, x, y)); break; }
        case N_LERP: { Opd a = value(s.in[0]), b = value(s.in[1]), c = value(s.in[2]); m.id = int16_t(put(sc, PF_INTERPOLATE, s.scale, 3, b, a, c)); break; }
        default: p.fail = FAIL_INTERNAL; break;
      }
    }
    return ref_to(memo[r.n].id, s.scalar, r.inv != memo[r.n].inv);
  }
  int madd(Ref mulref, Ref other, int scale, bool scalar) {     // x*y + other
    const Node s = g.at(mulref);
    Ref f[MAX_IN]; for (int i = 0; i < s.nin; i++) f[i] = s.in[i];
    for (int i = 1; i < s.nin; i++) for (int j = i; j > 0 && cost(f[j]) > cost(f[j - 1]); j--) { Ref t = f[j]; f[j] = f[j - 1]; f[j - 1] = t; }
    Opd d = value(other);
    bool rs = true; for (int i = 0; i + 1 < s.nin; i++) rs &= g.at(f[i]).scalar;
    Opd q = product(f, s.nin - 1, rs);
    return put(scalar, PF_MULTIPLY_ADD, scale, 3, q, value(f[s.nin - 1]), d);
  }

  void run(Ref c, Ref a) {
    count(c); count(a);
    Opd oc = value(c), oa = value(a);
    // the pass output is what the last stage writes, so a bare or inverted value
    // needs a stage of its own
    p.root_rgb = oc.k == O_REF && !oc.inv && !oc.scalar ? oc.id : put(false, PF_REPLACE, 0, 1, oc);
    p.root_alpha = oa.k == O_REF && !oa.inv ? oa.id : put(true, PF_REPLACE, 0, 1, oa);
  }
};

// Give every constant past the first in an instruction a stage of its own.
void split_constants(const Graph& g, Program& p) {
  for (int which = 0; which < 2; which++) {
    Instr* v = which ? p.alpha : p.rgb;
    int& n = which ? p.nalpha : p.nrgb;
    for (int i = 0; i < n; i++) {
      int first = -1;
      for (int j = 0; j < v[i].n; j++) {
        Opd& o = v[i].s[j];
        if (o.k != O_CONST) continue;
        if (first < 0 || first == o.id) { first = o.id; continue; }
        if (n == MAX_INSTR) { p.fail = FAIL_STAGES; return; }
        for (int k = n; k > i; k--) v[k] = v[k - 1];
        n++;
        auto shift = [&](Instr* w, int m, bool scalar) {
          for (int k = 0; k < m; k++) for (int q = 0; q < w[k].n; q++)
            if (w[k].s[q].k == O_REF && w[k].s[q].scalar == scalar && w[k].s[q].id >= i) w[k].s[q].id++;
        };
        shift(p.rgb, p.nrgb, which); shift(p.alpha, p.nalpha, which);
        int& root = which ? p.root_alpha : p.root_rgb;
        if (root >= i) root++;
        Opd src = v[i + 1].s[j];
        v[i].f = PF_REPLACE; v[i].n = 1; v[i].scale = 0; v[i].s[0] = src;
        v[i + 1].s[j] = Selector::ref_to(i, which, false);
        i++;
      }
    }
  }
  (void)g;
}

struct Sched {
  const Graph& g;
  const Program& p;
  int limit = 0;
  struct Step { int8_t rgb, alpha; bool upd_rgb, upd_alpha; };
  Step step[PICA_STAGES];
  PicaStage out[PICA_STAGES];
  uint8_t unit_of[16];
  enum { NONE = -1, INIT = -2 };
  struct State {
    // What a stage writes, or the start colour, can be read from the buffer one stage later.
    int8_t prev[2] = {NONE, NONE}, buf[2] = {NONE, NONE}, next[2] = {INIT, INIT};
    uint16_t done[2] = {0, 0};
    int16_t init_rgb = -1, init_a = -1;       // constant bound to the buffer's start value
  };
  int16_t final_init_rgb = -1, final_init_a = -1;
  int budget = 0;

  Sched(const Graph& gr, const Program& pr) : g(gr), p(pr) {}

  int where(const State& s, const Opd& o) const {              // PREVIOUS, BUFFER or not reachable
    int w = o.scalar;
    if (s.prev[w] == o.id) return PS_PREVIOUS;
    if (s.buf[w] == o.id) return PS_BUFFER;
    return -1;
  }
  bool ready(const State& s, const Instr& i) const {
    for (int j = 0; j < i.n; j++) if (i.s[j].k == O_REF && where(s, i.s[j]) < 0) return false;
    return true;
  }
  static uint8_t q8(float v) { return uint8_t(lroundf(v * 255)); }

  // Fill one stage from an instruction pair; false if the constants do not fit.
  bool encode(State& s, const Instr* c, const Instr* a, PicaStage& o) const {
    memset(&o, 0, sizeof o);
    int crgb = -1, ca = -1;                                    // constants placed so far
    uint8_t passthru[2] = {uint8_t(s.prev[0] == NONE ? PS_PRIMARY : PS_PREVIOUS), uint8_t(s.prev[1] == NONE ? PS_PRIMARY : PS_PREVIOUS)};
    for (int j = 0; j < 3; j++) { o.src_rgb[j] = passthru[0]; o.src_a[j] = passthru[1]; }
    // alpha constants first: they have fewer places to go
    if (a) for (int j = 0; j < a->n; j++) if (a->s[j].k == O_CONST) { if (ca < 0) ca = a->s[j].id; }
    if (c) {
      o.func_rgb = c->f; o.scale_rgb = c->scale;
      for (int pass = 0; pass < 2; pass++)
        for (int j = 0; j < c->n; j++) {
          const Opd& q = c->s[j];
          uint8_t inv = q.inv;
          if (q.k == O_CONST) {
            const Node& k = g.node[q.id];
            bool gray = nearf(k.c[0], k.c[1]) && nearf(k.c[1], k.c[2]);
            if (pass == 0 && gray && c->n > 1) continue;       // greys last, they can use the alpha slot
            if (pass == 1 && !(gray && c->n > 1)) continue;
            if (gray && ca >= 0 && nearf(g.node[ca].c[0], k.c[0])) { o.src_rgb[j] = PS_CONSTANT; o.op_rgb[j] = PO_A; }
            else if (crgb < 0 || crgb == q.id) { crgb = q.id; o.src_rgb[j] = PS_CONSTANT; o.op_rgb[j] = PO_RGB; }
            else if (gray && ca < 0) { ca = q.id; o.src_rgb[j] = PS_CONSTANT; o.op_rgb[j] = PO_A; }
            else if (s.buf[0] == INIT && (s.init_rgb < 0 || s.init_rgb == q.id)) { s.init_rgb = q.id; o.src_rgb[j] = PS_BUFFER; o.op_rgb[j] = PO_RGB; }
            else return false;
            continue;
          }
          if (pass) continue;
          static const uint8_t comp[5] = {PO_RGB, PO_A, PO_R, PO_G, PO_B};
          if (q.k == O_TEX) { o.src_rgb[j] = uint8_t(PS_TEX0 + unit_of[q.id]); o.op_rgb[j] = comp[q.comp] | inv; }
          else if (q.k == O_PRIM) { o.src_rgb[j] = PS_PRIMARY; o.op_rgb[j] = (q.scalar ? PO_A : PO_RGB) | inv; }
          else if (q.k == O_FRAG_SPEC) { o.src_rgb[j] = PS_FRAG_SECONDARY; o.op_rgb[j] = PO_RGB | inv; }
          else { o.src_rgb[j] = uint8_t(where(s, q)); o.op_rgb[j] = (q.scalar ? PO_A : PO_RGB) | inv; }
        }
    }
    if (a) {
      o.func_a = a->f; o.scale_a = a->scale;
      for (int j = 0; j < a->n; j++) {
        const Opd& q = a->s[j];
        uint8_t inv = q.inv;
        if (q.k == O_CONST) {
          float v = g.node[q.id].c[0];
          if (nearf(g.node[ca].c[0], v)) { o.src_a[j] = PS_CONSTANT; o.op_a[j] = PA_A; }
          else if (crgb < 0) { crgb = q.id; o.src_a[j] = PS_CONSTANT; o.op_a[j] = PA_R; }
          else if (nearf(g.node[crgb].c[0], v)) { o.src_a[j] = PS_CONSTANT; o.op_a[j] = PA_R; }
          else if (nearf(g.node[crgb].c[1], v)) { o.src_a[j] = PS_CONSTANT; o.op_a[j] = PA_G; }
          else if (nearf(g.node[crgb].c[2], v)) { o.src_a[j] = PS_CONSTANT; o.op_a[j] = PA_B; }
          else if (s.buf[1] == INIT && (s.init_a < 0 || s.init_a == q.id)) { s.init_a = q.id; o.src_a[j] = PS_BUFFER; o.op_a[j] = PA_A; }
          else return false;
          continue;
        }
        static const uint8_t comp[5] = {PA_A, PA_A, PA_R, PA_G, PA_B};
        if (q.k == O_TEX) { o.src_a[j] = uint8_t(PS_TEX0 + unit_of[q.id]); o.op_a[j] = comp[q.comp] | inv; }
        else if (q.k == O_PRIM) { o.src_a[j] = PS_PRIMARY; o.op_a[j] = PA_A | inv; }
        else { o.src_a[j] = uint8_t(where(s, q)); o.op_a[j] = PA_A | inv; }
      }
    }
    if (crgb >= 0) for (int i = 0; i < 3; i++) o.konst[i] = q8(g.node[crgb].c[i]);
    if (ca >= 0) o.konst[3] = q8(g.node[ca].c[0]);
    return true;
  }

  bool still_read(const State& s, bool scalar, int id) const {
    for (int w = 0; w < 2; w++) {
      const Instr* v = w ? p.alpha : p.rgb; int n = w ? p.nalpha : p.nrgb;
      for (int i = 0; i < n; i++) if (!(s.done[w] >> i & 1))
        for (int j = 0; j < v[i].n; j++) if (v[i].s[j].k == O_REF && v[i].s[j].scalar == scalar && v[i].s[j].id == id) return true;
    }
    return false;
  }

  bool go(int at, const State& s) {
    if (--budget < 0) return false;
    const uint16_t all[2] = {uint16_t((1 << p.nrgb) - 1), uint16_t((1 << p.nalpha) - 1)};
    if (at == limit) {
      if (s.done[0] != all[0] || s.done[1] != all[1] || s.prev[0] != p.root_rgb || s.prev[1] != p.root_alpha) return false;
      final_init_rgb = s.init_rgb; final_init_a = s.init_a;
      return true;
    }
    int left[2] = {p.nrgb - __builtin_popcount(s.done[0]), p.nalpha - __builtin_popcount(s.done[1])};
    if (left[0] > limit - at || left[1] > limit - at) return false;
    for (int c = p.nrgb - 1; c >= -1; c--) {
      if (c >= 0 && ((s.done[0] >> c & 1) || !ready(s, p.rgb[c]))) continue;
      if (c < 0 && left[0] > limit - at - 1) continue;
      for (int a = p.nalpha - 1; a >= -1; a--) {
        if (a >= 0 && ((s.done[1] >> a & 1) || !ready(s, p.alpha[a]))) continue;
        if (a < 0 && left[1] > limit - at - 1) continue;
        State t = s;
        if (!encode(t, c >= 0 ? &p.rgb[c] : nullptr, a >= 0 ? &p.alpha[a] : nullptr, out[at])) continue;
        if (c >= 0) { t.done[0] |= 1 << c; t.prev[0] = int8_t(c); }
        if (a >= 0) { t.done[1] |= 1 << a; t.prev[1] = int8_t(a); }
        bool keep_c = at < 4 && t.prev[0] >= 0 && still_read(t, false, t.prev[0]);
        bool keep_a = at < 4 && t.prev[1] >= 0 && still_read(t, true, t.prev[1]);
        for (int uc = keep_c; uc >= 0; uc--) for (int ua = keep_a; ua >= 0; ua--) {
          State n = t;
          n.buf[0] = s.next[0]; n.buf[1] = s.next[1];
          n.next[0] = uc ? n.prev[0] : s.next[0];
          n.next[1] = ua ? n.prev[1] : s.next[1];
          step[at] = {int8_t(c), int8_t(a), bool(uc), bool(ua)};
          if (go(at + 1, n)) return true;
        }
      }
    }
    return false;
  }
  bool run() {
    int lo = p.nrgb > p.nalpha ? p.nrgb : p.nalpha;
    if (lo < 1) lo = 1;
    for (limit = lo; limit <= PICA_STAGES; limit++) { budget = 20000; if (go(0, State())) return true; }
    return false;
  }
};

// -------------------------------------------------------------------- fit

// Everything big that planning needs. A plan takes one from the heap for as long
// as it is made: the stacks it can run on are small, and more than one thread may plan.
struct Work {
  Graph g;
  Program p;
  Selector::Tables tables;
  // One for each number of passes that split() may still use; it goes down with every level.
  struct Level { MatPass best[MAT_MAX_PASSES], tmp[MAT_MAX_PASSES], last; } level[MAT_MAX_PASSES + 1];
  MatPass alt[MAT_MAX_PASSES], last;
};

struct Planner {
  Work& w;
  Graph& g;
  const MatHints& hints;
  MatFail why = FAIL_NONE;

  void collect(Ref r, bool* seen) const { if (seen[r.n]) return; seen[r.n] = true; for (int i = 0; i < g.at(r).nin; i++) collect(g.at(r).in[i], seen); }

  void fill_vertex(MatVertex& v, int rgb, int alpha, bool spec) const {
    memset(&v, 0, sizeof v);
    for (int i = 0; i < 3; i++) { v.base[i] = 1; v.swz0[i] = v.swz1[i] = uint8_t(i); }
    v.p0 = v.q0 = 1; v.a0_src = v.a1_src = 3;
    if (rgb >= 0) { const Node& n = g.node[rgb]; for (int i = 0; i < 3; i++) { v.base[i] = n.c[i]; v.m0[i] = n.m0[i]; v.m1[i] = n.m1[i]; v.swz0[i] = n.s0[i]; v.swz1[i] = n.s1[i]; } }
    if (alpha >= 0) { const Node& n = g.node[alpha]; v.p0 = n.c[0]; v.p1 = n.m0[0]; v.q0 = n.c[1]; v.q1 = n.m1[0]; v.a0_src = n.s0[0]; v.a1_src = n.s1[0]; }
    v.alpha_is_spec = spec;
  }

  bool fit(Ref c, Ref a, MatPass* out) {
    bool seen[MAX_NODES] = {};
    collect(c, seen); collect(a, seen);
    int vrgb[4], nv = 0, vsca = -1; bool scal2 = false;
    for (int i = 0; i < g.count; i++) if (seen[i] && g.node[i].k == N_VTX) {
      if (g.node[i].scalar) { if (vsca >= 0) scal2 = true; vsca = i; }
      else if (nv < 4) vrgb[nv++] = i;
    }
    if (scal2 || nv > 2) { why = FAIL_VERTEX_COLORS; return false; }
    if (nv == 2) {
      // Two vertex colours. The one that is purely channel 1 can travel another way.
      int s = !Graph::uses0(g.node[vrgb[1]]) ? vrgb[1] : !Graph::uses0(g.node[vrgb[0]]) ? vrgb[0] : -1;
      const float zero[3] = {0, 0, 0};
      if (s >= 0 && !near3(g.node[s].c, zero)) s = -1;
      if (s >= 0 && hints.spec_from_fragment_light) {
        Node n; n.k = N_FRAG_SPEC; memcpy(n.c, g.node[s].m1, sizeof n.c); memcpy(n.s1, g.node[s].s1, 3);
        bool straight = n.s1[0] == 0 && n.s1[1] == 1 && n.s1[2] == 2;
        if (straight) { Ref to = g.add_node(n); return fit(g.rebuild(c, s, to), a, out); }
      }
      if (s >= 0 && hints.spec_is_scalar && vsca < 0) {
        Node n; n.k = N_SPEC_SCALAR; n.scalar = true;
        const Node& v = g.node[s];
        float k[3]; for (int i = 0; i < 3; i++) k[i] = v.m1[i] * hints.spec_tint[v.s1[i]];
        bool keep = g.fold_const_into_vertex;
        Ref to = g.mul2(g.konst(k[0], k[1], k[2]), g.add_node(n));
        bool ok = fit(g.rebuild(c, s, to), a, out);
        g.fold_const_into_vertex = keep;
        return ok;
      }
      why = FAIL_VERTEX_COLORS; return false;
    }
    bool spec_scalar = false, frag = false; float frag_scale[3] = {0, 0, 0};
    uint8_t unit_of[16]; bool used[16] = {};
    for (int i = 0; i < g.count; i++) if (seen[i]) {
      if (g.node[i].k == N_TEX) used[g.node[i].tex] = true;
      if (g.node[i].k == N_SPEC_SCALAR) spec_scalar = true;
      if (g.node[i].k == N_FRAG_SPEC) { frag = true; memcpy(frag_scale, g.node[i].c, sizeof frag_scale); }
    }
    if (spec_scalar && vsca >= 0) { why = FAIL_VERTEX_COLORS; return false; }
    // An alpha read of a texture that is also read with its channels reordered can
    // use the same binding: reordering never touches alpha.
    int alias[16];
    for (int i = 0; i < g.num_bind; i++) {
      alias[i] = i;
      if (!used[i] || memcmp(g.bind[i].swz, Graph::plain, 4)) continue;
      bool only_alpha = true;
      for (int k = 0; k < g.count; k++) if (seen[k] && g.node[k].k == N_TEX && g.node[k].tex == i && g.node[k].comp != C_A) only_alpha = false;
      if (only_alpha) for (int j = 0; j < g.num_bind; j++) if (j != i && used[j] && g.bind[j].map == g.bind[i].map && g.bind[j].coord == g.bind[i].coord) { alias[i] = j; break; }
    }
    int nt = 0, order[16]; bool projected = false;
    for (int i = 0; i < g.num_bind; i++) if (used[i] && alias[i] == i) {
      if (hints.projective_maps >> (g.bind[i].map & 7) & 1) {
        if (projected) { why = FAIL_TEXTURES; return false; }
        projected = true;
        for (int k = nt; k > 0; k--) order[k] = order[k - 1];
        order[0] = i;
      } else order[nt] = i;
      nt++;
    }
    if (nt > PICA_TEX_UNITS) { why = FAIL_TEXTURES; return false; }
    for (int k = 0; k < nt; k++) unit_of[order[k]] = uint8_t(k);
    for (int i = 0; i < g.num_bind; i++) if (used[i] && alias[i] != i) unit_of[i] = unit_of[alias[i]];

    // A formula this deep has more instructions than there is room for: at least one for every two levels.
    if (g.at(c).height > 2 * MAX_INSTR || g.at(a).height > 2 * MAX_INSTR) { why = FAIL_STAGES; return false; }
    bool placed = false;
    for (int variant = 0; variant < 2 && !placed; variant++) {
      Program& p = w.p;
      p = Program();
      Selector(g, p, w.tables).run(c, a);
      if (variant && p.fail == FAIL_NONE) split_constants(g, p);
      if (p.fail != FAIL_NONE) { why = p.fail; return false; }
      Sched sc(g, p);
      memcpy(sc.unit_of, unit_of, sizeof unit_of);
      if (!sc.run()) continue;
      placed = true;
      memset(out, 0, sizeof *out);
      out->num_stages = uint8_t(sc.limit);
      for (int i = 0; i < sc.limit; i++) {
        out->stage[i] = sc.out[i];
        if (sc.step[i].upd_rgb) out->buf_update_rgb |= 1 << i;
        if (sc.step[i].upd_alpha) out->buf_update_a |= 1 << i;
      }
      if (sc.final_init_rgb >= 0) for (int i = 0; i < 3; i++) out->buf_init[i] = Sched::q8(g.node[sc.final_init_rgb].c[i]);
      if (sc.final_init_a >= 0) out->buf_init[3] = Sched::q8(g.node[sc.final_init_a].c[0]);
    }
    if (!placed) { why = FAIL_STAGES; return false; }
    out->num_tex = uint8_t(nt);
    for (int k = 0; k < nt; k++) out->tex[k] = g.bind[order[k]];
    fill_vertex(out->vtx, nv ? vrgb[0] : -1, vsca, spec_scalar);
    out->uses_primary = nv || vsca >= 0 || spec_scalar;
    out->uses_frag_spec = frag;
    memcpy(out->frag_spec_scale, frag_scale, sizeof frag_scale);
    out->eq = PE_ADD; out->src_rgb = PB_ONE; out->dst_rgb = PB_ZERO; out->fog = FOG_NORMAL;
    return true;
  }

  // ---------------------------------------------------------------- split

  // Passes for `c` drawn into a target the planner owns (nothing behind shows).
  int split(Ref c, Ref a, MatPass* out, int room, uint32_t* flags) {
    if (room < 1) return 0;
    if (fit(c, a, out)) return 1;
    if (room < 2 || c.inv) return 0;
    const Node s = g.at(c);
    Work::Level& mine = w.level[room];
    MatPass* const best = mine.best;
    int nbest = 0; uint32_t fbest = 0;
    auto consider = [&](Ref spine, Ref side, Ref side_alpha, uint8_t eq, uint8_t src, uint8_t dst, MatFog fog, uint32_t f) {
      int cap = nbest ? nbest - 1 : room;
      if (cap < 2) return;
      MatPass &last = mine.last, *const tmp = mine.tmp;
      if (!fit(side, side_alpha, &last)) return;
      uint32_t ff = f;
      int n = split(spine, a, tmp, cap - 1, &ff);
      if (!n) return;
      last.eq = eq; last.src_rgb = src; last.dst_rgb = dst; last.fog = fog;
      tmp[n] = last;
      nbest = n + 1; fbest = ff;
      memcpy(best, tmp, sizeof(MatPass) * size_t(nbest));
    };
    const Ref one = g.konst1(1);
    switch (s.k) {
      case N_MUL:
        if (s.scale <= 1 && s.nin >= 2)
          for (int mask = 1; mask < (1 << s.nin) - 1; mask++) {
            Ref x[MAX_IN], y[MAX_IN]; int nx = 0, ny = 0;
            for (int i = 0; i < s.nin; i++) (mask >> i & 1 ? y[ny++] : x[nx++]) = s.in[i];
            Ref spine = g.mul(x, nx, 0), side = g.mul(y, ny, 0);
            consider(spine, side, one, PE_ADD, PB_DST_COLOR, s.scale ? PB_SRC_COLOR : PB_ZERO, FOG_WHITE, MF_FOG_MUL);
          }
        break;
      case N_ADD:
        for (int i = 0; i < 2; i++) consider(g.scaled(s.in[i], s.scale), g.scaled(s.in[1 - i], s.scale), one, PE_ADD, PB_ONE, PB_ONE, FOG_BLACK, 0);
        break;
      case N_SUB:
        if (s.scale == 0) consider(s.in[0], s.in[1], one, PE_REV_SUBTRACT, PB_ONE, PB_ONE, FOG_BLACK, 0);
        break;
      case N_ADDS:
        if (s.scale == 0) for (int i = 0; i < 2; i++) {
          Ref h = g.konst1(0.5f), x = s.in[i], m = s.in[1 - i];
          Ref up = g.bin(N_ADD, x, g.bin(N_SUB, m, h, 0), 0);
          consider(up, g.bin(N_SUB, h, m, 0), one, PE_REV_SUBTRACT, PB_ONE, PB_ONE, FOG_BLACK, 0);
        }
        break;
      case N_LERP: {
        if (s.scale) break;
        Ref x = s.in[0], y = s.in[1], k = s.in[2];
        if (g.at(k).scalar || g.is_gray(k)) {
          Ref ks = k;
          if (!g.at(k).scalar) { float v[3]; g.cval(k, v); ks = g.konst1(v[0]); }
          consider(x, y, ks, PE_ADD, PB_SRC_ALPHA, PB_INV_SRC_ALPHA, FOG_NORMAL, 0);
          consider(y, x, g.norm(~ks), PE_ADD, PB_SRC_ALPHA, PB_INV_SRC_ALPHA, FOG_NORMAL, 0);
        }
        consider(g.mul2(x, ~k), g.mul2(y, k), one, PE_ADD, PB_ONE, PB_ONE, FOG_BLACK, 0);
        consider(g.mul2(y, k), g.mul2(x, ~k), one, PE_ADD, PB_ONE, PB_ONE, FOG_BLACK, 0);
        break;
      }
      default: break;
    }
    if (!nbest) return 0;
    memcpy(out, best, sizeof(MatPass) * size_t(nbest));
    *flags |= fbest;
    return nbest;
  }

  bool contains(Ref r, int n) const { if (r.n == n) return true; for (int i = 0; i < g.at(r).nin; i++) if (contains(g.at(r).in[i], n)) return true; return false; }

  // Writes `r` as rest + part, where part holds everything that comes from the
  // vertex value `t`, by pushing later factors through the sums. Equal to `r`
  // unless a sum on the way passes white (or a difference black).
  bool separate(Ref r, int t, Ref* rest, Ref* part) {
    if (!contains(r, t)) { *rest = r; part->n = -1; return true; }
    if (r.inv) return false;
    const Node s = g.at(r);
    if (r.n == t) { *rest = g.konst1(0); *part = r; return true; }
    Ref a[3], b[3];
    switch (s.k) {
      case N_MUL: {
        int at = -1;
        for (int i = 0; i < s.nin; i++) if (contains(s.in[i], t)) { if (at >= 0) return false; at = i; }
        if (!separate(s.in[at], t, &a[0], &b[0])) return false;
        Ref f[MAX_IN];
        for (int i = 0; i < s.nin; i++) f[i] = i == at ? a[0] : s.in[i];
        *rest = g.mul(f, s.nin, s.scale);
        f[at] = b[0];
        *part = g.mul(f, s.nin, s.scale);
        return true;
      }
      case N_ADD: case N_ADDS: case N_SUB:
        if (s.k == N_SUB && contains(s.in[1], t)) return false;
        for (int i = 0; i < 2; i++) if (!separate(s.in[i], t, &a[i], &b[i])) return false;
        *rest = g.bin(s.k, a[0], a[1], s.scale);
        *part = b[0].n < 0 ? b[1] : b[1].n < 0 ? b[0] : g.bin(N_ADD, b[0], b[1], 0);
        *part = g.scaled(*part, s.scale);
        return true;
      case N_LERP:
        if (contains(s.in[2], t)) return false;
        for (int i = 0; i < 2; i++) if (!separate(s.in[i], t, &a[i], &b[i])) return false;
        *rest = g.lerp(a[0], a[1], s.in[2], s.scale);
        if (b[0].n >= 0) b[0] = g.mul2(b[0], ~s.in[2]);
        if (b[1].n >= 0) b[1] = g.mul2(b[1], s.in[2]);
        *part = b[0].n < 0 ? b[1] : b[1].n < 0 ? b[0] : g.bin(N_ADD, b[0], b[1], 0);
        *part = g.scaled(*part, s.scale);
        return true;
      default: return false;
    }
  }

  // Specular (channel 1) as a pass of its own, added on top.
  int split_specular(Ref c, Ref a, MatPass* out, bool blended, uint32_t* flags) {
    bool seen[MAX_NODES] = {};
    collect(c, seen);
    const int n = g.count;
    for (int i = 0; i < n; i++) {
      const Node v = g.node[i];
      const float zero[3] = {0, 0, 0};
      if (!seen[i] || v.k != N_VTX || v.scalar || Graph::uses0(v) || !Graph::uses1(v) || !near3(v.c, zero)) continue;
      Ref rest, part;
      if (!separate(c, i, &rest, &part) || part.n < 0) continue;
      MatPass& last = w.last;
      if (!fit(part, blended ? a : g.konst1(1), &last)) continue;
      uint32_t f = 0;
      int k = blended ? fit(rest, a, out) : split(rest, a, out, MAT_MAX_PASSES - 1, &f);
      if (!k) continue;
      last.eq = PE_ADD; last.src_rgb = blended ? uint8_t(MAT_BLEND_SRC_OF_MATERIAL) : uint8_t(PB_ONE); last.dst_rgb = PB_ONE; last.fog = FOG_BLACK;
      out[k] = last;
      *flags |= f | MF_LATE_CLAMP;
      return k + 1;
    }
    return 0;
  }

  // The same for a draw that blends with the background: only a sum can be split
  // in place, and each part is weighted by the material's own source factor.
  int split_blended(Ref c, Ref a, MatPass* out, uint32_t* flags) {
    if (fit(c, a, out)) return 1;
    const Node s = g.at(c);
    if (!c.inv && s.k == N_ADD)
      for (int i = 0; i < 2; i++) {
        Ref x = g.scaled(s.in[i], s.scale), y = g.scaled(s.in[1 - i], s.scale);
        if (fit(x, a, &out[0]) && fit(y, a, &out[1])) {
          out[1].eq = PE_ADD; out[1].src_rgb = MAT_BLEND_SRC_OF_MATERIAL; out[1].dst_rgb = PB_ONE; out[1].fog = FOG_BLACK;
          *flags |= MF_LATE_CLAMP;
          return 2;
        }
      }
    return split_specular(c, a, out, true, flags);
  }
};

bool attempt(const MatGxState& gx, const MatHints& hints, bool fold, MatPlan* out) {
  const std::unique_ptr<Work> work(new (std::nothrow) Work);
  if (!work) { out->fail = FAIL_INTERNAL; return false; }
  Graph& g = work->g;
  g.fold_const_into_vertex = fold;
  Ref c, a;
  Decoder(g, gx).run(&c, &a);
  if (hints.alpha_unused) a = g.konst1(1);
  uint32_t base = g.flags, extra = 0;
  Planner p{*work, g, hints};
  int n = 0;
  if (hints.blends) n = p.split_blended(c, a, out->pass, &extra);
  MatFail first = p.why;
  if (!n) {
    n = p.split(c, a, out->pass, MAT_MAX_PASSES, &extra);
    if (first == FAIL_NONE) first = p.why;
    if (n == 0 || n > 2) {
      MatPass* const alt = work->alt; uint32_t f = 0;
      int m = p.split_specular(c, a, alt, false, &f);
      if (m && (!n || m < n)) { n = m; extra = f; memcpy(out->pass, alt, sizeof work->alt); }
    }
    if (n > 1 && hints.blends) extra |= MF_OFFSCREEN;
  }
  if (g.overflow) { out->fail = FAIL_INTERNAL; return false; }
  out->num_passes = uint8_t(n);
  out->flags = base | extra;
  for (int i = 0; i < n; i++) for (int t = 0; t < out->pass[i].num_tex; t++)
    if (memcmp(out->pass[i].tex[t].swz, Graph::plain, 4)) out->flags |= MF_TEX_SWIZZLE;
  out->fail = n ? FAIL_NONE : first == FAIL_NONE ? FAIL_STAGES : first;
  return n > 0;
}

}  // namespace

bool mat_plan(const MatGxState& gx, const MatHints& hints, MatPlan* out) {
  memset(out, 0, sizeof *out);
  bool ok = attempt(gx, hints, true, out);
  if (ok && out->num_passes == 1) return true;
  // Folding constants into the vertex colour can cost a second vertex colour.
  const std::unique_ptr<MatPlan> other(new (std::nothrow) MatPlan());
  if (other && attempt(gx, hints, false, other.get()) && (!ok || other->num_passes < out->num_passes)) { *out = *other; return true; }
  return ok;
}

void mat_canonicalize(MatGxState* gx) {
  uint8_t k[4] = {0, 0, 0, 0}, r[4] = {0, 0, 0, 0}, table = 1;   // component masks
  auto konst = [&](int sel) {
    if (sel >= 0x0C && sel < 0x10) k[sel & 3] |= 7;
    else if (sel >= 0x10) k[sel & 3] |= uint8_t(1 << ((sel - 0x10) >> 2 & 3));
  };
  for (int i = 0; i < gx->num_stages; i++) {
    MatGxStage& s = gx->stage[i];
    bool kc = false, ka = false, tex = false, ras = false;
    for (int j = 0; j < 4; j++) {
      int c = s.c.in[j], a = s.a.in[j];
      if (c <= MGX_CC_A2) r[c >> 1] |= c & 1 ? 8 : 7;
      if (a <= MGX_CA_A2) r[a] |= 8;
      kc |= c == MGX_CC_KONST; ka |= a == MGX_CA_KONST;
      tex |= c == MGX_CC_TEXC || c == MGX_CC_TEXA || a == MGX_CA_TEXA;
      ras |= c == MGX_CC_RASC || c == MGX_CC_RASA || a == MGX_CA_RASA;
    }
    if (kc) konst(s.kcsel); else s.kcsel = 0;
    if (ka) konst(s.kasel); else s.kasel = 0;
    if (tex) table |= uint8_t(1 << (s.tex_swap & 3)); else { s.map = s.coord = 0xFF; s.tex_swap = 0; }
    if (ras) table |= uint8_t(1 << (s.ras_swap & 3)); else { s.chan = MGX_CHAN_NONE; s.ras_swap = 0; }
  }
  for (int i = gx->num_stages; i < MAT_GX_MAX_STAGES; i++) memset(&gx->stage[i], 0, sizeof gx->stage[i]);
  for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
    if (!(k[i] >> j & 1)) gx->kcolor[i][j] = 0;
    if (!(r[i] >> j & 1)) gx->reg[i][j] = 0;
    if (!(table >> i & 1)) gx->swap[i][j] = uint8_t(j);
  }
}

}  // namespace xdgx
