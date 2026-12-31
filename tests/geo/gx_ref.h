// The yardstick: random GameCube draws whose exact values are known because the
// test makes them up, and a plain double-precision version of the transform
// unit. Shares no code with platform/n3ds/gx except the name of the pipe class
// that carries bytes; register layouts are written out again here on purpose.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

namespace ref {

using V4 = std::array<double, 4>;

struct Rng {
  std::mt19937 g;
  explicit Rng(uint32_t s) : g(s) {}
  uint32_t u(uint32_t n) { return std::uniform_int_distribution<uint32_t>(0, n - 1)(g); }
  double f(double a, double b) { return std::uniform_real_distribution<double>(a, b)(g); }
  bool chance(double p) { return f(0, 1) < p; }
};

struct Bytes {
  std::vector<uint8_t> b;
  void u8(uint32_t v) { b.push_back(uint8_t(v)); }
  void u16(uint32_t v) { u8(v >> 8); u8(v); }
  void u32(uint32_t v) { u16(v >> 16); u16(v & 0xFFFF); }
  void f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); u32(v); }
  void cp(uint32_t reg, uint32_t v) { u8(0x08); u8(reg); u32(v); }
  void xf(uint32_t addr, std::initializer_list<float> v) { u8(0x10); u16(uint32_t(v.size()) - 1); u16(addr); for (float f : v) f32(f); }
  void xfv(uint32_t addr, const float* v, uint32_t n) { u8(0x10); u16(n - 1); u16(addr); for (uint32_t i = 0; i < n; i++) f32(v[i]); }
  void xfu(uint32_t addr, uint32_t v) { u8(0x10); u16(0); u16(addr); u32(v); }
  void bp(uint32_t reg, uint32_t v) { u8(0x61); u32(reg << 24 | (v & 0xFFFFFF)); }
};

struct Vertex {
  int posRow = 0;
  int texRow[8] = {};
  double pos[3] = {}, nrm[3] = {}, tex[8][2] = {};
  int clr[2][4] = {};
  std::vector<uint8_t> raw;
};

// A vertex format with its arrays filled with known values.
struct Format {
  int vat = 0;
  bool posIdx = false;
  int texIdxMask = 0;
  int fetchPos = 1, fetchNrm = 0, fetchClr[2] = {}, fetchTex[8] = {};
  int posCnt = 1, posType = 4, posFrac = 0;
  int nrmType = 4;
  bool nbt = false, nbtIdx3 = false;
  int clrType[2] = {5, 5};
  int texCnt[8] = {1, 1, 1, 1, 1, 1, 1, 1}, texType[8] = {4, 4, 4, 4, 4, 4, 4, 4}, texFrac[8] = {};
  bool native[12] = {};
  std::vector<uint8_t> array[12];
  int stride[12] = {};
  std::vector<std::vector<double>> value[12];  // per element

  static int size(int type) { return type < 2 ? 1 : type < 4 ? 2 : 4; }
  static int clrSize(int t) { return t == 0 || t == 3 ? 2 : t == 1 || t == 4 ? 3 : 4; }

  static double number(Rng& r, int type, int frac, double range, std::vector<uint8_t>& out, bool le) {
    double v = 0;
    uint32_t bits = 0;
    const double s = std::ldexp(1.0, -frac);
    switch (type) {
      case 0: bits = r.u(256); v = bits * s; break;
      case 1: { int x = int(r.u(256)) - 128; bits = uint32_t(x); v = x * s; break; }
      case 2: bits = r.u(65536); v = bits * s; break;
      case 3: { int x = int(r.u(65536)) - 32768; bits = uint32_t(x); v = x * s; break; }
      case 4: { float f = float(r.f(-range, range)); std::memcpy(&bits, &f, 4); v = f; break; }
    }
    const int n = size(type);
    for (int i = 0; i < n; i++) out.push_back(uint8_t(bits >> 8 * (le ? i : n - 1 - i)));
    return v;
  }

  // Appends one element of attribute `a` (0 pos, 1 nrm, 2-3 clr, 4-11 tex).
  std::vector<double> element(Rng& r, int a, std::vector<uint8_t>& out, bool le) const {
    std::vector<double> v;
    if (a == 0) { for (int i = 0; i < 2 + posCnt; i++) v.push_back(number(r, posType, posFrac, 50, out, le)); return v; }
    if (a == 1) {
      static const int fr[5] = {7, 6, 15, 14, 0};
      for (int i = 0; i < (nbt ? 9 : 3); i++) v.push_back(number(r, nrmType, fr[nrmType], 1, out, le));
      return v;
    }
    if (a >= 4) { for (int i = 0; i < 1 + texCnt[a - 4]; i++) v.push_back(number(r, texType[a - 4], texFrac[a - 4], 4, out, le)); return v; }
    const int t = clrType[a - 2];
    auto two = [&](uint32_t w) { out.push_back(uint8_t(le ? w : w >> 8)); out.push_back(uint8_t(le ? w >> 8 : w)); };
    auto widen = [](uint32_t x, int bits) { return double(bits == 4 ? x * 17 : bits == 5 ? (x << 3 | x >> 2) : (x << 2 | x >> 4)); };
    if (t == 0) { uint32_t w = r.u(65536); two(w); return {widen(w >> 11, 5), widen(w >> 5 & 63, 6), widen(w & 31, 5), 255}; }
    if (t == 3) { uint32_t w = r.u(65536); two(w); return {widen(w >> 12, 4), widen(w >> 8 & 15, 4), widen(w >> 4 & 15, 4), widen(w & 15, 4)}; }
    if (t == 4) {
      uint32_t w = r.u(1 << 24);
      out.push_back(uint8_t(w >> 16)); out.push_back(uint8_t(w >> 8)); out.push_back(uint8_t(w));
      return {widen(w >> 18, 6), widen(w >> 12 & 63, 6), widen(w >> 6 & 63, 6), widen(w & 63, 6)};
    }
    for (int i = 0; i < clrSize(t); i++) { const uint32_t x = r.u(256); out.push_back(uint8_t(x)); if (i < 3 || t == 5) v.push_back(x); }
    if (t != 5) v.push_back(255);
    return v;
  }

  int fetch(int a) const { return a == 0 ? fetchPos : a == 1 ? fetchNrm : a < 4 ? fetchClr[a - 2] : fetchTex[a - 4]; }

  void fillArrays(Rng& r) {
    for (int a = 0; a < 12; a++) {
      array[a].clear(); value[a].clear();
      if (fetch(a) < 2) continue;
      const int n = fetch(a) == 2 ? 40 : 300;
      std::vector<uint8_t> probe;
      Rng dummy(1);
      element(dummy, a, probe, false);
      stride[a] = int(probe.size()) + int(r.u(4));
      for (int i = 0; i < n; i++) {
        const size_t at = array[a].size();
        value[a].push_back(element(r, a, array[a], native[a]));
        array[a].resize(at + size_t(stride[a]), 0xEE);
      }
    }
  }

  void registers(Bytes& s) const {
    s.cp(0x50, uint32_t(posIdx) | uint32_t(texIdxMask) << 1 | uint32_t(fetchPos) << 9 | uint32_t(fetchNrm) << 11 | uint32_t(fetchClr[0]) << 13 | uint32_t(fetchClr[1]) << 15);
    uint32_t hi = 0;
    for (int i = 0; i < 8; i++) hi |= uint32_t(fetchTex[i]) << 2 * i;
    s.cp(0x60, hi);
    auto T = [&](int i) { return uint32_t(texCnt[i]) | uint32_t(texType[i]) << 1 | uint32_t(texFrac[i]) << 4; };
    s.cp(uint32_t(0x70 + vat), uint32_t(posCnt) | uint32_t(posType) << 1 | uint32_t(posFrac) << 4 | uint32_t(nbt) << 9 | uint32_t(nrmType) << 10 |
         1u << 13 | uint32_t(clrType[0]) << 14 | 1u << 17 | uint32_t(clrType[1]) << 18 | T(0) << 21 | 1u << 30 | uint32_t(nbtIdx3) << 31);
    s.cp(uint32_t(0x80 + vat), T(1) | T(2) << 9 | T(3) << 18 | (T(4) & 15) << 27 | 1u << 31);
    s.cp(uint32_t(0x90 + vat), uint32_t(texFrac[4]) | T(5) << 5 | T(6) << 14 | T(7) << 23);
  }

  // A new random vertex, appended to nothing: the caller keeps `raw`.
  Vertex vertex(Rng& r, const std::vector<int>& posRows, const std::vector<int>& texRows) const {
    Vertex v;
    if (posIdx) { v.posRow = posRows[r.u(uint32_t(posRows.size()))]; v.raw.push_back(uint8_t(v.posRow)); }
    for (int i = 0; i < 8; i++) if (texIdxMask >> i & 1) { v.texRow[i] = texRows[r.u(uint32_t(texRows.size()))]; v.raw.push_back(uint8_t(v.texRow[i])); }
    for (int a = 0; a < 12; a++) {
      const int f = fetch(a);
      if (!f) continue;
      std::vector<double> e;
      if (f == 1) e = element(r, a, v.raw, false);
      else {
        const int reps = a == 1 && nbt && nbtIdx3 ? 3 : 1;
        for (int k = 0; k < reps; k++) {
          const uint32_t i = r.u(uint32_t(value[a].size()));
          if (f == 3) v.raw.push_back(uint8_t(i >> 8));
          v.raw.push_back(uint8_t(i));
          if (k == 0) e = value[a][i];
        }
      }
      if (a == 0) for (size_t i = 0; i < e.size(); i++) v.pos[i] = e[i];
      else if (a == 1) for (int i = 0; i < 3; i++) v.nrm[i] = e[size_t(i)];
      else if (a < 4) for (int i = 0; i < 4; i++) v.clr[a - 2][i] = int(e[size_t(i)]);
      else for (size_t i = 0; i < e.size(); i++) v.tex[a - 4][i] = e[i];
    }
    return v;
  }
};

inline Format randomFormat(Rng& r, bool texIdx = true) {
  Format f;
  f.vat = int(r.u(8));
  f.posIdx = r.chance(0.5);
  f.posCnt = int(r.u(2)); f.posType = int(r.u(5)); f.posFrac = f.posType == 4 ? 0 : int(r.u(f.posType < 2 ? 7 : 12));
  f.fetchPos = 1 + int(r.u(3));
  if (r.chance(0.6)) { f.fetchNrm = 1 + int(r.u(3)); f.nrmType = int(r.u(5)); f.nbt = r.chance(0.2); f.nbtIdx3 = f.nbt && f.fetchNrm > 1 && r.chance(0.5); }
  for (int i = 0; i < 2; i++) if (r.chance(i ? 0.2 : 0.6)) { f.fetchClr[i] = 1 + int(r.u(3)); f.clrType[i] = int(r.u(6)); }
  const int n = int(r.u(5));
  for (int i = 0; i < 8; i++) {
    if (i >= n && !r.chance(0.05)) continue;
    f.fetchTex[i] = 1 + int(r.u(3));
    f.texCnt[i] = r.chance(0.9);
    f.texType[i] = int(r.u(5));
    f.texFrac[i] = f.texType[i] == 4 ? 0 : int(r.u(f.texType[i] < 2 ? 8 : 16));
    if (texIdx && f.posIdx && r.chance(0.2)) f.texIdxMask |= 1 << i;
  }
  for (bool& b : f.native) b = r.chance(0.3);
  f.fillArrays(r);
  return f;
}

// The primitive rules, as lists of vertex numbers.
inline std::vector<std::vector<int>> primitives(int prim, int n) {
  std::vector<std::vector<int>> o;
  switch (prim) {
    case 0x80: for (int i = 0; i + 4 <= n; i += 4) { o.push_back({i, i + 1, i + 2}); o.push_back({i, i + 2, i + 3}); } break;
    case 0x90: for (int i = 0; i + 3 <= n; i += 3) o.push_back({i, i + 1, i + 2}); break;
    case 0x98: for (int i = 0; i + 3 <= n; i++) o.push_back(i % 2 ? std::vector<int>{i + 1, i, i + 2} : std::vector<int>{i, i + 1, i + 2}); break;
    case 0xA0: for (int i = 1; i + 2 <= n; i++) o.push_back({0, i, i + 1}); break;
    case 0xA8: for (int i = 0; i + 2 <= n; i += 2) o.push_back({i, i + 1}); break;
    case 0xB0: for (int i = 0; i + 2 <= n; i++) o.push_back({i, i + 1}); break;
    case 0xB8: for (int i = 0; i < n; i++) o.push_back({i}); break;
  }
  return o;
}

// Transform state as the test set it, in double precision.
struct Xform {
  double pos[64][4] = {}, post[64][4] = {}, nrm[32][3] = {};
  int posRow = 0, texRow[8] = {};
  bool ortho = false;
  double p[6] = {};
  double vx = 0, vy = 0, vw = 640, vh = 480, zn = 0, zf = 1;
  struct Gen { int type = 0; bool stq = false; int src = 5; bool abc = false; int post = 61; bool norm = false; } gen[8];
  int numGens = 0;

  void eye(int row, const double* v, double* o) const {
    for (int i = 0; i < 3; i++) o[i] = pos[row + i][0] * v[0] + pos[row + i][1] * v[1] + pos[row + i][2] * v[2] + pos[row + i][3];
  }
  void clip(const double* e, double* c) const {
    if (ortho) { c[0] = p[0] * e[0] + p[1]; c[1] = p[2] * e[1] + p[3]; c[3] = 1; }
    else { c[0] = p[0] * e[0] + p[1] * e[2]; c[1] = p[2] * e[1] + p[3] * e[2]; c[3] = -e[2]; }
    c[2] = p[4] * e[2] + p[5];
  }
  // GX depth of a distance ahead in perspective, 0 near .. 1 far, and the port's
  // stored depth for it: a share of the far distance, straight between the ends
  // when the viewport asks for less than the full range.
  double gxDepth(double d) const { return zf + (zf - zn) * (-p[4] + p[5] / d); }
  double linear(double d) const {
    const double nearD = p[5] / (p[4] - 1), farD = p[5] / p[4];
    auto share = [&](double g) { return p[4] / (g - 1 + p[4]); };
    const double a = share(zn), b = share(zf);
    return a + (b - a) * (d - nearD) / (farD - nearD);
  }
  // EFB pixel and depth (0 near .. 1 far).
  void screen(const double* c, double* s) const {
    s[0] = vx + vw / 2 + vw / 2 * c[0] / c[3];
    s[1] = vy + vh / 2 - vh / 2 * c[1] / c[3];
    s[2] = zf + (zf - zn) * c[2] / c[3];
  }
  void tex(int g, const Vertex& v, bool own, double* o) const {
    const Gen& k = gen[g];
    double in[3] = {0, 0, 1};
    if (k.src == 0) { in[0] = v.pos[0]; in[1] = v.pos[1]; in[2] = k.abc ? v.pos[2] : 1; }
    else if (k.src == 1) { in[0] = v.nrm[0]; in[1] = v.nrm[1]; in[2] = k.abc ? v.nrm[2] : 1; }
    else { in[0] = v.tex[k.src - 5][0]; in[1] = v.tex[k.src - 5][1]; }
    double t[3] = {0, 0, 1};
    const int row = own ? v.texRow[g] : texRow[g];
    for (int i = 0; i < (k.stq ? 3 : 2); i++) t[i] = pos[row + i][0] * in[0] + pos[row + i][1] * in[1] + pos[row + i][2] * in[2] + pos[row + i][3];
    if (k.norm) { const double l = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]); if (l > 0) for (double& x : t) x /= l; }
    for (int i = 0; i < 3; i++) o[i] = post[k.post + i][0] * t[0] + post[k.post + i][1] * t[1] + post[k.post + i][2] * t[2] + post[k.post + i][3];
  }

  void registers(Bytes& s) const {
    for (int r = 0; r < 64; r++) { float f[4]; for (int c = 0; c < 4; c++) f[c] = float(pos[r][c]); s.xfv(uint32_t(r * 4), f, 4); }
    for (int r = 0; r < 64; r++) { float f[4]; for (int c = 0; c < 4; c++) f[c] = float(post[r][c]); s.xfv(uint32_t(0x500 + r * 4), f, 4); }
    for (int r = 0; r < 32; r++) { float f[3]; for (int c = 0; c < 3; c++) f[c] = float(nrm[r][c]); s.xfv(uint32_t(0x400 + r * 3), f, 3); }
    s.xfu(0x1018, uint32_t(posRow | texRow[0] << 6 | texRow[1] << 12 | texRow[2] << 18 | texRow[3] << 24));
    s.xfu(0x1019, uint32_t(texRow[4] | texRow[5] << 6 | texRow[6] << 12 | texRow[7] << 18));
    s.xf(0x1020, {float(p[0]), float(p[1]), float(p[2]), float(p[3]), float(p[4]), float(p[5])});
    s.xfu(0x1026, ortho);
    const double full = 16777216.0;
    s.xf(0x101A, {float(vw / 2), float(-vh / 2), float((zf - zn) * full), float(342 + vx + vw / 2), float(342 + vy + vh / 2), float(zf * full)});
    s.xfu(0x103F, uint32_t(numGens));
    for (int i = 0; i < 8; i++) {
      s.xfu(uint32_t(0x1040 + i), uint32_t(gen[i].stq) << 1 | uint32_t(gen[i].abc) << 2 | uint32_t(gen[i].type) << 4 | uint32_t(gen[i].src) << 7);
      s.xfu(uint32_t(0x1050 + i), uint32_t(gen[i].post) | uint32_t(gen[i].norm) << 8);
    }
  }
};

inline void rotation(Rng& r, double m[3][3]) {
  double q[4], l = 0;
  for (double& x : q) { x = r.f(-1, 1); l += x * x; }
  l = std::sqrt(l);
  for (double& x : q) x /= l;
  const double w = q[0], x = q[1], y = q[2], z = q[3];
  const double t[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)}, {2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)}, {2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)}};
  std::memcpy(m, t, sizeof t);
}

// Inverse transpose of a 3x3.
inline void invTranspose(const double a[3][3], double o[3][3]) {
  const double d = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
    const int i1 = (i + 1) % 3, i2 = (i + 2) % 3, j1 = (j + 1) % 3, j2 = (j + 2) % 3;
    o[i][j] = (a[i1][j1] * a[i2][j2] - a[i1][j2] * a[i2][j1]) / d;
  }
}

}  // namespace ref
