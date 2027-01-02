#include "chip.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <utility>

#include <citro3d.h>

#include "command_list.h"
#include "tex_pica.h"

using sim::problem;

namespace chip {

bool filters = true;
size_t videoMemoryInUse = 0;
Count count;
bool blind;
std::function<void(const sim::Draw&)> onDraw;

namespace {

// ---- Video memory ----

std::vector<u8> vram;
std::map<size_t, size_t> pieces;  // start, size

bool inVram(const void* p) { return !vram.empty() && p >= vram.data() && p < vram.data() + vram.size(); }

const u8* memoryAt(const void* p, size_t n) {
  if (!inVram(p)) return static_cast<const u8*>(sim::asSeenByChip(p, n));
  const size_t at = size_t(static_cast<const u8*>(p) - vram.data());
  auto it = pieces.upper_bound(at);
  if (it == pieces.begin() || (--it, at + n > it->first + it->second)) { problem("the chip uses video memory that was given back"); return nullptr; }
  return static_cast<const u8*>(p);
}

// ---- Registers of the pixel side ----

struct Stage { u32 src[2][3], op[2][3], func[2], scale[2], color; };
struct Pixels {
  Stage env[6];
  u32 bufferUpdate[2], bufferColor;
  bool logic; u32 logicOp;
  u32 equation[2], factor[4];
  bool alphaTest; u32 alphaFunc; int alphaRef;
  bool depthTest; u32 depthFunc, mask;
  bool stencil; u32 stencilFunc; int stencilRef, stencilIn, stencilWrite; u32 stencilOp[3];
  u32 fogMode, fogColor;
  C3D_FogLut fog;
  C3D_Tex tex[3];
  bool texOn[3];
  C3D_FrameBuf target;
};
Pixels regs;
C3D_TexEnv envs[6];
C3D_Tex* boundTex[3];
bool texDirty[3];
C3D_FogLut* boundFog;
bool fogDirty;

// ---- What has been handed over ----

std::vector<std::function<void()>> recording, waiting;
bool inFrame, on;
struct Callback { ThreadFunc fn = nullptr; void* data = nullptr; bool once = false; } callbacks[8];
struct { const u8* pixels = nullptr; u32 stride = 0; } shownNow;

void event(int id) {
  Callback c = callbacks[id];
  if (c.once) callbacks[id] = {};
  if (c.fn) c.fn(c.data);
}

// ---- Textures ----

unsigned inTile(unsigned x, unsigned y) {
  unsigned z = 0;
  for (unsigned i = 0; i < 3; i++) z |= (x >> i & 1) << (2 * i) | (y >> i & 1) << (2 * i + 1);
  return z;
}

struct Decoded { std::vector<xd::tex::Bitmap> level; };
struct TexKey {
  const void* data; u32 fmt, w, h, levels;
  bool operator<(const TexKey& o) const { return std::tie(data, fmt, w, h, levels) < std::tie(o.data, o.fmt, o.w, o.h, o.levels); }
};
std::map<TexKey, std::unique_ptr<Decoded>> decoded;

const Decoded* decode(const C3D_Tex& t) {
  const TexKey k = {t.data, t.fmt, t.width, t.height, t.maxLevel};
  auto it = decoded.find(k);
  if (it != decoded.end()) return it->second.get();
  const auto pow2 = [](int n) { return n >= 8 && n <= 1024 && !(n & (n - 1)); };
  if (!pow2(t.width) || !pow2(t.height)) { problem("a texture's size"); return nullptr; }
  if (reinterpret_cast<uintptr_t>(t.data) & 127) problem("a texture's address");
  const auto f = xd::tex::PicaFormat(t.fmt);
  if ((t.fmt == GPU_ETC1 || t.fmt == GPU_ETC1A4) && (t.fmt == GPU_ETC1) != bool(t.param & GPU_TEXTURE_ETC1_PARAM)) problem("ETC1 and its flag");
  const size_t bytes = xd::tex::picaChainBytes(f, t.width, t.height, t.maxLevel + 1u);
  const u8* p = memoryAt(t.data, bytes);
  if (!p) return nullptr;
  auto d = std::make_unique<Decoded>();
  for (u32 l = 0; l <= t.maxLevel; l++) {
    d->level.emplace_back();
    xd::tex::picaDecodeLevel(p, f, u32(t.width) >> l, u32(t.height) >> l, xd::tex::AlphaFrom::Texture, d->level.back());
    p += xd::tex::picaLevelBytes(f, u32(t.width) >> l, u32(t.height) >> l);
  }
  return (decoded[k] = std::move(d)).get();
}

int wrap(int i, int n, u32 mode, bool& border) {
  switch (mode) {
    case GPU_CLAMP_TO_EDGE: return std::clamp(i, 0, n - 1);
    case GPU_CLAMP_TO_BORDER: if (i < 0 || i >= n) border = true; return std::clamp(i, 0, n - 1);
    case GPU_REPEAT: return i & (n - 1);
    default: { const int m = i & (2 * n - 1); return m < n ? m : 2 * n - 1 - m; }
  }
}

void sampleLevel(const C3D_Tex& t, const xd::tex::Bitmap& b, double s, double v, bool smooth, double out[4]) {
  const u32 ws = t.param >> 12 & 3, wt = t.param >> 8 & 3;
  const auto at = [&](int x, int y, double c[4]) {
    bool border = false;
    x = wrap(x, int(b.w), ws, border);
    y = wrap(y, int(b.h), wt, border);
    if (border) { for (int k = 0; k < 4; k++) c[k] = t.border >> (8 * k) & 255; return; }
    const xd::tex::Rgba p = b.at(u32(x), u32(y));
    c[0] = p.r; c[1] = p.g; c[2] = p.b; c[3] = p.a;
  };
  s = std::clamp(s, -4096.0, 4096.0); v = std::clamp(v, -4096.0, 4096.0);
  if (!smooth || !filters) { at(int(std::floor(s * b.w)), int(std::floor(v * b.h)), out); return; }
  const double x = s * b.w - 0.5, y = v * b.h - 0.5;
  const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
  for (int k = 0; k < 4; k++) out[k] = 0;
  for (int q = 0; q < 4; q++) {
    double c[4];
    at(x0 + (q & 1), y0 + (q >> 1), c);
    const double w = (q & 1 ? x - x0 : 1 - (x - x0)) * (q >> 1 ? y - y0 : 1 - (y - y0));
    for (int k = 0; k < 4; k++) out[k] += w * c[k];
  }
}

void sample(const C3D_Tex& t, const Decoded& d, double s, double v, double lod, u8 out[4]) {
  lod += double(int(t.lodBias << 19) >> 19) / 256;
  const double l = std::clamp(lod, double(t.minLevel), double(t.maxLevel));
  double c[4], c2[4];
  if (l <= 0) sampleLevel(t, d.level[0], s, v, t.param >> (lod > 0 ? 2 : 1) & 1, c);
  else if (!(t.param >> 24 & 1)) sampleLevel(t, d.level[size_t(l + 0.5)], s, v, t.param >> 2 & 1, c);
  else {
    const size_t a = size_t(l), b = std::min(a + 1, size_t(t.maxLevel));
    sampleLevel(t, d.level[a], s, v, t.param >> 2 & 1, c);
    sampleLevel(t, d.level[b], s, v, t.param >> 2 & 1, c2);
    for (int k = 0; k < 4; k++) c[k] += (c2[k] - c[k]) * (l - double(a));
  }
  for (int k = 0; k < 4; k++) out[k] = u8(std::clamp(std::lround(c[k]), 0l, 255l));
}

// ---- Colour stages ----

int combine(u32 f, int a, int b, int c) {
  const auto cut = [](int v) { return std::clamp(v, 0, 255); };
  switch (f) {
    case 0: return a;
    case 1: return a * b / 255;
    case 2: return cut(a + b);
    case 3: return cut(a + b - 128);
    case 4: return (a * c + b * (255 - c)) / 255;
    case 5: return cut(a - b);
    case 8: return cut(a * b / 255 + c);
    case 9: return cut(a + b) * c / 255;
  }
  problem("a combiner function that isn't simulated");
  return 0;
}
int arguments(u32 f) { return f == 0 ? 1 : f == 4 || f >= 8 ? 3 : 2; }

void stages(const Pixels& p, const u8 primary[4], const u8 tex[3][4], u8 out[4]) {
  // The buffer's start colour can be read from the second stage on.
  u8 previous[4] = {0, 0, 0, 0}, buffer[4] = {0, 0, 0, 0}, next[4];
  for (int k = 0; k < 4; k++) next[k] = u8(p.bufferColor >> 8 * k);
  for (int i = 0; i < 6; i++) {
    const Stage& e = p.env[i];
    u8 constant[4];
    for (int k = 0; k < 4; k++) constant[k] = u8(e.color >> 8 * k);
    const auto source = [&](u32 s) -> const u8* {
      switch (s) {
        case 0: return primary;
        case 3: case 4: case 5: if (!p.texOn[s - 3]) problem("a stage reads a unit without a texture"); return tex[s - 3];
        case 13: if (!i) problem("the first stage reads the buffer, which isn't filled yet"); return buffer;
        case 14: return constant;
        case 15: if (!i) problem("the first stage reads the one before it"); return previous;
      }
      problem("a colour source that isn't simulated");
      return primary;
    };
    int r[4];
    for (int k = 0; k < 3; k++) {
      int v[3] = {};
      for (int j = 0; j < arguments(e.func[0]); j++) {
        const u8* c = source(e.src[0][j]);
        const u32 op = e.op[0][j];
        v[j] = op < 2 ? c[k] : op < 4 ? c[3] : (op & ~1u) == 4 ? c[0] : (op & ~1u) == 8 ? c[1] : c[2];
        if (op & 1) v[j] = 255 - v[j];
      }
      r[k] = combine(e.func[0], v[0], v[1], v[2]);
    }
    int v[3] = {};
    for (int j = 0; j < arguments(e.func[1]); j++) {
      const u8* c = source(e.src[1][j]);
      const u32 op = e.op[1][j];
      static const int from[4] = {3, 0, 1, 2};
      v[j] = c[from[op >> 1 & 3]];
      if (op & 1) v[j] = 255 - v[j];
    }
    r[3] = combine(e.func[1], v[0], v[1], v[2]);
    memcpy(buffer, next, 4);
    for (int k = 0; k < 4; k++) previous[k] = u8(std::clamp(r[k] << e.scale[k == 3], 0, 255));
    if (i < 4 && (p.bufferUpdate[0] >> i & 1)) memcpy(next, previous, 3);
    if (i < 4 && (p.bufferUpdate[1] >> i & 1)) next[3] = previous[3];
  }
  memcpy(out, previous, 4);
}

// ---- A fragment ----

bool passes(u32 f, long a, long b) {
  switch (f) {
    case 0: return false; case 1: return true; case 2: return a == b; case 3: return a != b;
    case 4: return a < b; case 5: return a <= b; case 6: return a > b; default: return a >= b;
  }
}

struct Target { u8 *color, *depth; int w, h; };

void fragment(const Pixels& p, const Target& t, int x, int y, double depth, u8 c[4]) {
  depth = std::clamp(depth, 0.0, 1.0);
  if (p.fogMode == GPU_FOG) {
    const double at = std::min(depth * 128, 127.9999);
    const u32 e = p.fog.data[size_t(at)];
    const double share = std::clamp((double(e >> 13 & 0x7FF) + double(int(e << 19) >> 19) * (at - std::floor(at))) / 2047, 0.0, 1.0);
    for (int k = 0; k < 3; k++) c[k] = u8(std::lround(c[k] * share + double(p.fogColor >> 8 * k & 255) * (1 - share)));
  }
  if (p.alphaTest && !passes(p.alphaFunc, c[3], p.alphaRef)) return;
  const size_t at = (size_t((t.h - 1 - y) / 8) * size_t(t.w / 8) + size_t(x / 8)) * 64 + inTile(unsigned(x) & 7, unsigned(t.h - 1 - y) & 7);
  u32 ds = 0;
  if (t.depth) memcpy(&ds, t.depth + at * 4, 4);
  const u32 z = u32(std::lround(depth * 16777215.0));
  const auto stencil = [&](u32 op) {
    const u32 old = ds >> 24, want = op == 1 ? 0u : op == 2 ? u32(p.stencilRef) : old;
    if (op > 2) problem("a stencil step that isn't simulated");
    ds = (ds & 0xFFFFFF) | ((old & ~u32(p.stencilWrite)) | (want & u32(p.stencilWrite))) << 24;
    if (t.depth) memcpy(t.depth + at * 4, &ds, 4);
  };
  if (p.stencil && !t.depth) problem("a stencil test without a stencil");
  if (p.stencil && !passes(p.stencilFunc, p.stencilRef & p.stencilIn, long(ds >> 24) & p.stencilIn)) { stencil(p.stencilOp[0]); return; }
  if (p.depthTest && !t.depth) problem("a depth test without depths");
  if (p.depthTest && !passes(p.depthFunc, z, ds & 0xFFFFFF)) { if (p.stencil) stencil(p.stencilOp[1]); return; }
  if (p.stencil) stencil(p.stencilOp[2]);
  if (p.depthTest && (p.mask & 0x10) && t.depth) {
    ds = (ds & 0xFF000000) | z;
    memcpy(t.depth + at * 4, &ds, 4);
  }
  u8* m = t.color + at * 4;  // alpha first in memory, red last
  const u8 d[4] = {m[3], m[2], m[1], m[0]};
  u8 o[4];
  if (p.logic) {
    for (int k = 0; k < 4; k++) {
      const u8 s = c[k], q = d[k];
      switch (p.logicOp) {
        case 0: o[k] = 0; break; case 1: o[k] = s & q; break; case 2: o[k] = s & ~q; break; case 3: o[k] = s; break;
        case 4: o[k] = 255; break; case 5: o[k] = ~s; break; case 6: o[k] = q; break; case 7: o[k] = ~q; break;
        case 8: o[k] = ~(s & q); break; case 9: o[k] = s | q; break; case 10: o[k] = ~(s | q); break; case 11: o[k] = s ^ q; break;
        case 12: o[k] = ~(s ^ q); break; case 13: o[k] = ~s & q; break; case 14: o[k] = s | ~q; break; default: o[k] = ~s | q; break;
      }
    }
  } else {
    for (int k = 0; k < 4; k++) {
      const auto factor = [&](u32 f) -> int {
        switch (f) {
          case 0: return 0; case 1: return 255; case 2: return c[k]; case 3: return 255 - c[k]; case 4: return d[k]; case 5: return 255 - d[k];
          case 6: return c[3]; case 7: return 255 - c[3]; case 8: return d[3]; case 9: return 255 - d[3];
        }
        problem("a blend factor that isn't simulated");
        return 0;
      };
      const int s = c[k] * factor(p.factor[k < 3 ? 0 : 2]), q = d[k] * factor(p.factor[k < 3 ? 1 : 3]);
      const u32 e = p.equation[k == 3];
      if (e > 2) problem("a blend equation that isn't simulated");
      o[k] = u8(std::clamp(((e == 0 ? s + q : e == 1 ? s - q : q - s) + 127) / 255, 0, 255));
    }
  }
  for (int k = 0; k < 4; k++) if (p.mask >> k & 1) m[3 - k] = o[k];
  count.pixels++;
}

// ---- Triangles ----

struct Corner { double pos[4]; double v[14]; };  // colour 4, unit 0 s t w, unit 1 s t, unit 2 s t

Corner between(const Corner& a, const Corner& b, double t) {
  Corner o;
  for (int i = 0; i < 4; i++) o.pos[i] = a.pos[i] + (b.pos[i] - a.pos[i]) * t;
  for (int i = 0; i < 14; i++) o.v[i] = a.v[i] + (b.v[i] - a.v[i]) * t;
  return o;
}

void triangle(const Pixels& p, const sim::Draw& d, const Target& t, const Decoded* const tex[3], const Corner& a, const Corner& b, const Corner& c) {
  const Corner* k[3] = {&a, &b, &c};
  double x[3], y[3], iw[3], zw[3];
  for (int i = 0; i < 3; i++) {
    iw[i] = 1 / k[i]->pos[3];
    x[i] = d.vx + (k[i]->pos[0] * iw[i] + 1) * d.vw / 2;
    y[i] = d.vy + (k[i]->pos[1] * iw[i] + 1) * d.vh / 2;
    zw[i] = k[i]->pos[2] * iw[i];
  }
  const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
  if (area == 0 || std::isnan(area)) return;
  if (d.cull != GPU_CULL_NONE && (d.cull == GPU_CULL_FRONT_CCW) == (area > 0)) return;
  const int limit[4] = {std::max({0, d.vx, d.scissorOn ? d.sx0 : 0}), std::max({0, d.vy, d.scissorOn ? d.sy0 : 0}),
                        std::min({t.w, d.vx + d.vw, d.scissorOn ? d.sx1 : t.w}), std::min({t.h, d.vy + d.vh, d.scissorOn ? d.sy1 : t.h})};
  const double low = -1e9, high = 1e9;
  const int x0 = std::max(limit[0], int(std::floor(std::clamp(std::min({x[0], x[1], x[2]}), low, high)))), x1 = std::min(limit[2], int(std::ceil(std::clamp(std::max({x[0], x[1], x[2]}), low, high))) + 1);
  const int y0 = std::max(limit[1], int(std::floor(std::clamp(std::min({y[0], y[1], y[2]}), low, high)))), y1 = std::min(limit[3], int(std::ceil(std::clamp(std::max({y[0], y[1], y[2]}), low, high))) + 1);
  // Shares of the corners at a point. An edge that two triangles have in common gives
  // the same number for both, and a point right on it belongs to one of them.
  const auto edge = [&](int i, int j, double px, double py) {
    const bool turn = x[i] > x[j] || (x[i] == x[j] && y[i] > y[j]);
    if (turn) std::swap(i, j);
    const double e = (x[j] - x[i]) * (py - y[i]) - (y[j] - y[i]) * (px - x[i]);
    return turn ? -e : e;
  };
  const auto owns = [&](int i, int j) { return y[i] != y[j] ? (y[j] > y[i]) == (area > 0) : (x[j] < x[i]) == (area > 0); };
  const auto values = [&](double px, double py, double o[14], double* depth, double* w) {
    double s[3], one = 0, z = 0;
    for (int i = 0; i < 3; i++) s[i] = edge((i + 1) % 3, (i + 2) % 3, px, py) / area;
    for (int i = 0; i < 3; i++) { one += s[i] * iw[i]; z += s[i] * zw[i]; }
    *w = 1 / one;
    if (depth) *depth = sim::storedDepth(d, z, *w);
    for (int n = 0; n < 14; n++) { o[n] = 0; for (int i = 0; i < 3; i++) o[n] += s[i] * iw[i] * k[i]->v[n]; o[n] *= *w; }
  };
  static const int first[3] = {4, 7, 9};
  const auto place = [&](const double o[14], int u, double st[2]) {
    const double q = u == 0 && (p.tex[0].param >> 28 & 7) == GPU_TEX_PROJECTION ? o[6] : 1;
    st[0] = o[first[u]] / q;
    st[1] = o[first[u] + 1] / q;
  };
  for (int py = y0; py < y1; py++) for (int px = x0; px < x1; px++) {
    bool in = true;
    for (int i = 0; i < 3 && in; i++) {
      const int m = (i + 1) % 3, n = (i + 2) % 3;
      const double e = edge(m, n, px + 0.5, py + 0.5);
      in = e == 0 ? owns(m, n) : (e > 0) == (area > 0);
    }
    if (!in) continue;
    double o[14], ox[14], oy[14], depth, w;
    values(px + 0.5, py + 0.5, o, &depth, &w);
    u8 primary[4], colors[3][4] = {}, out[4];
    for (int n = 0; n < 4; n++) primary[n] = u8(std::lround(std::clamp(std::isnan(o[n]) ? 1.0 : o[n], 0.0, 1.0) * 255));
    bool any = false;
    for (int u = 0; u < 3; u++) {
      if (!tex[u]) continue;
      double st[2], lod = 0;
      place(o, u, st);
      if (std::isnan(st[0]) || std::isnan(st[1])) { colors[u][0] = 255; colors[u][2] = 255; colors[u][3] = 255; continue; }
      if (p.tex[u].maxLevel || (p.tex[u].param >> 1 & 3) == 1 || (p.tex[u].param >> 1 & 3) == 2) {
        double wx, sx[2], sy[2];
        if (!any) { values(px + 1.5, py + 0.5, ox, nullptr, &wx); values(px + 0.5, py + 1.5, oy, nullptr, &wx); any = true; }
        place(ox, u, sx);
        place(oy, u, sy);
        const double tw = p.tex[u].width, th = p.tex[u].height;
        const double l = std::max(std::hypot((sx[0] - st[0]) * tw, (sx[1] - st[1]) * th), std::hypot((sy[0] - st[0]) * tw, (sy[1] - st[1]) * th));
        lod = l > 0 ? std::log2(l) : -16;
      }
      sample(p.tex[u], *tex[u], st[0], st[1], lod, colors[u]);
    }
    stages(p, primary, colors, out);
    fragment(p, t, px, py, depth, out);
  }
}

// What is left of a triangle in front of the camera and between near and far.
void clipped(const Pixels& p, const sim::Draw& d, const Target& t, const Decoded* const tex[3], const Corner* c) {
  std::vector<Corner> poly(c, c + 3);
  for (int plane = 0; plane < 3 && poly.size() > 2; plane++) {
    const auto inside = [&](const Corner& k) { return plane == 0 ? k.pos[3] - 1e-6 : plane == 1 ? -k.pos[2] : k.pos[2] + k.pos[3]; };
    std::vector<Corner> out;
    for (size_t i = 0; i < poly.size(); i++) {
      const Corner &a = poly[i], &b = poly[(i + 1) % poly.size()];
      const double da = inside(a), db = inside(b);
      if (da >= 0) out.push_back(a);
      if ((da >= 0) != (db >= 0)) out.push_back(between(a, b, da / (da - db)));
    }
    poly = std::move(out);
  }
  for (size_t i = 1; i + 1 < poly.size(); i++) triangle(p, d, t, tex, poly[0], poly[i], poly[i + 1]);
}

bool sameMemory(const void* a, size_t n, const void* b, size_t m) {
  const u8 *p = static_cast<const u8*>(a), *q = static_cast<const u8*>(b);
  return p < q + m && q < p + n;
}

void drawNow(const Pixels& p, const sim::Draw& d) {
  static const void* last = nullptr;
  if (last != p.target.colorBuf) { decoded.clear(); last = p.target.colorBuf; }
  if (onDraw) onDraw(d);
  // The chip gets the address of a depth buffer with every target, used or not, and an
  // emulator looks for the memory behind it. So there has to be one; the mask says whether it is used.
  if (!p.target.depthBuf) problem("a target without depth memory: the chip gets address 0");
  else if (!inVram(p.target.depthBuf)) problem("depth memory that isn't video memory");
  Target t = {static_cast<u8*>(p.target.colorBuf), p.target.depthMask ? static_cast<u8*>(p.target.depthBuf) : nullptr, p.target.width, p.target.height};
  const size_t bytes = size_t(t.w) * size_t(t.h) * 4;
  {
    const int x0 = std::max(d.vx, d.scissorOn ? d.sx0 : d.vx), x1 = std::min(d.vx + d.vw, d.scissorOn ? d.sx1 : d.vx + d.vw);
    const int y0 = std::max(d.vy, d.scissorOn ? d.sy0 : d.vy), y1 = std::min(d.vy + d.vh, d.scissorOn ? d.sy1 : d.vy + d.vh);
    if (x0 < x1 && y0 < y1 && (x0 < 0 || y0 < 0 || x1 > t.w || y1 > t.h)) problem("drawing may leave the target");  // the chip doesn't stop there
  }
  if (!t.color || !inVram(t.color) || !memoryAt(t.color, bytes)) { problem("drawing without a target"); return; }
  if (t.depth && !memoryAt(t.depth, bytes)) return;
  if (p.target.colorFmt != GPU_RB_RGBA8 || (t.depth && p.target.depthFmt != GPU_RB_DEPTH24_STENCIL8)) { problem("a target format that isn't simulated"); return; }
  bool used[3] = {};
  for (const Stage& e : p.env) for (int h = 0; h < 2; h++) for (int j = 0; j < arguments(e.func[h]); j++) if (e.src[h][j] >= 3 && e.src[h][j] <= 5) used[e.src[h][j] - 3] = true;
  const Decoded* tex[3] = {};
  // A unit that is on fetches its texture even if no stage reads it. Azahar's software renderer
  // (2127.1.1) stops when one pixel takes textures from video memory and from linear memory.
  bool from[2] = {};
  for (int u = 0; u < 3; u++) if (p.texOn[u] && memoryAt(p.tex[u].data, p.tex[u].size)) from[inVram(p.tex[u].data)] = true;
  count.mixed += from[0] && from[1];
  for (int u = 0; u < 3; u++) {
    if (!used[u] || !p.texOn[u]) continue;
    if (sameMemory(p.tex[u].data, p.tex[u].size, t.color, bytes)) problem("a texture is read while it is drawn into");
    tex[u] = decode(p.tex[u]);
  }
  for (size_t i = 0; i + 2 < d.v.size(); i += 3) {
    Corner c[3];
    for (size_t k = 0; k < 3; k++) {
      const sim::Out& o = d.v[i + k];
      for (int n = 0; n < 4; n++) { c[k].pos[n] = o.pos[n]; c[k].v[n] = o.clr[n]; }
      c[k].v[4] = o.tc0[0]; c[k].v[5] = o.tc0[1]; c[k].v[6] = o.tc0w[0];
      c[k].v[7] = o.tc1[0]; c[k].v[8] = o.tc1[1];
      c[k].v[9] = o.tc2[0]; c[k].v[10] = o.tc2[1];
      c[k].v[11] = c[k].v[12] = c[k].v[13] = 0;
    }
    clipped(p, d, t, tex, c);
  }
  count.draws++;
}

// Registers as they stand, for one draw. citro3d reads a texture, the fog table and the
// stages when they were touched, at the next draw.
void take() {
  for (int i = 0; i < 6; i++) memcpy(static_cast<void*>(&regs.env[i]), &envs[i], sizeof(Stage));
  for (int u = 0; u < 3; u++) {
    regs.texOn[u] = boundTex[u];
    if (boundTex[u] && texDirty[u]) regs.tex[u] = *boundTex[u];
    texDirty[u] = false;
  }
  if (fogDirty && boundFog) regs.fog = *boundFog;
  fogDirty = false;
}

void transfer(const u8* in, u32 inDim, u8* out, u32 outDim, u32 flags) {
  const int iw = int(inDim & 0xFFFF), ih = int(inDim >> 16), ow = int(outDim & 0xFFFF), oh = int(outDim >> 16);
  if ((flags >> 8 & 7) != 0 || (flags >> 12 & 7) != 1 || (flags & 3) || ih < oh || iw < ow) { problem("a transfer that isn't simulated"); return; }
  if (iw != ow && !(flags & 4)) problem("a transfer into narrower rows without the flag for it");
  if ((iw | ow) & 15) problem("a transfer's width");
  const u8* from = memoryAt(in, size_t(iw) * size_t(oh) * 4);
  u8* to = sim::writtenByChip(out, size_t(ow) * size_t(oh) * 3);
  if (!from || !to) return;
  for (int y = 0; y < oh; y++) for (int x = 0; x < ow; x++) {
    const u8* p = from + ((size_t(y / 8) * size_t(iw / 8) + size_t(x / 8)) * 64 + inTile(unsigned(x) & 7, unsigned(y) & 7)) * 4;
    memcpy(to + (size_t(y) * size_t(ow) + size_t(x)) * 3, p + 1, 3);
  }
  count.transfers++;
}

}  // namespace

void power(size_t videoMemory) {
  vram.assign(videoMemory + 256, 0x5A);
  pieces.clear();
  videoMemoryInUse = 0;
  regs = Pixels();
  for (auto& e : envs) C3D_TexEnvInit(&e);
  for (int u = 0; u < 3; u++) { boundTex[u] = nullptr; texDirty[u] = false; }
  boundFog = nullptr;
  fogDirty = false;
  recording.clear();
  waiting.clear();
  decoded.clear();
  for (Callback& c : callbacks) c = {};
  shownNow = {};
  inFrame = on = false;
  count = Count();
  sim::listPower();
  sim::later = [](std::function<sim::Draw()> run) {
    if (!inFrame) { problem("a draw outside a frame"); return; }
    take();
    auto p = std::make_shared<Pixels>(regs);
    recording.push_back([p, run] { if (blind) count.draws++; else drawNow(*p, run()); });
  };
}

void finish() {
  while (!waiting.empty()) {
    auto now = std::move(waiting);
    waiting.clear();
    decoded.clear();
    for (auto& f : now) f();
  }
}
bool idle() { return waiting.empty(); }

Shown screen() {
  Shown s;
  if (!shownNow.pixels) return s;
  const u8* p = static_cast<const u8*>(sim::asSeenByChip(shownNow.pixels, 240 * 400 * 3));
  if (!p) return s;
  s.set = true;
  s.px.resize(400 * 240);
  for (int y = 0; y < 240; y++) for (int x = 0; x < 400; x++) {
    const u8* q = p + size_t(x) * shownNow.stride + size_t(239 - y) * 3;
    s.px[size_t(y * 400 + x)] = {q[2], q[1], q[0], 255};
  }
  return s;
}

std::vector<Pixel> texture(const C3D_Tex& t) {
  decoded.clear();
  const Decoded* d = decode(t);
  std::vector<Pixel> o;
  if (d) for (const auto& c : d->level[0].px) o.push_back({c.r, c.g, c.b, c.a});
  return o;
}

}  // namespace chip

using namespace chip;

// ---- Memory ----

void* vramAlloc(size_t n) {
  n = (n + 127) & ~size_t(127);
  const size_t skew = (128 - (reinterpret_cast<uintptr_t>(vram.data()) & 127)) & 127;
  size_t at = skew;
  for (auto& p : pieces) {
    if (at + n <= p.first) break;
    at = p.first + p.second;
  }
  if (at + n > vram.size() - 128) return nullptr;
  pieces[at] = n;
  videoMemoryInUse += n;
  return vram.data() + at;
}
u32 osConvertVirtToPhys(const void* p) {
  if (inVram(p)) return 0x18000000u + u32(static_cast<const u8*>(p) - vram.data());
  const uintptr_t a = reinterpret_cast<uintptr_t>(p);
  return a >= 0x30000000u && a < 0x40000000u ? u32(a - 0x10000000u) : 0;  // ordinary memory has none
}
void vramFree(void* p) {
  auto it = pieces.find(size_t(static_cast<u8*>(p) - vram.data()));
  if (it == pieces.end()) { problem("vramFree of something else"); return; }
  videoMemoryInUse -= it->second;
  memset(vram.data() + it->first, 0x5A, it->second);
  pieces.erase(it);
}
static bool newTexture(C3D_Tex* t, u16 w, u16 h, GPU_TEXCOLOR f, bool video) {
  *t = {};
  t->size = xd::tex::picaLevelBytes(xd::tex::PicaFormat(f), w, h);
  t->data = video ? vramAlloc(t->size) : linearMemAlign(t->size, 0x80);
  if (!t->data) return false;
  t->fmt = f;
  t->width = w;
  t->height = h;
  return true;
}
bool C3D_TexInit(C3D_Tex* t, u16 w, u16 h, GPU_TEXCOLOR f) { return newTexture(t, w, h, f, false); }
bool C3D_TexInitVRAM(C3D_Tex* t, u16 w, u16 h, GPU_TEXCOLOR f) { return newTexture(t, w, h, f, true); }
void C3D_TexDelete(C3D_Tex* t) {
  if (inFrame && !recording.empty()) {}  // the program's own business: the chip notices if it still needs it
  if (inVram(t->data)) vramFree(t->data); else linearFree(t->data);
}
u32 C3D_CalcDepthBufSize(u32 w, u32 h, GPU_DEPTHBUF f) { return w * h * (f == GPU_RB_DEPTH16 ? 2 : f == GPU_RB_DEPTH24 ? 3 : 4); }

// ---- Targets and frames ----

void C3D_FrameBufTex(C3D_FrameBuf* fb, C3D_Tex* t, GPU_TEXFACE, int) {
  fb->colorBuf = t->data;
  fb->width = t->width;
  fb->height = t->height;
  fb->colorFmt = GPU_COLORBUF(t->fmt);
  fb->colorMask = 15;
}
void C3D_FrameBufDepth(C3D_FrameBuf* fb, void* d, GPU_DEPTHBUF f) { fb->depthBuf = d; fb->depthFmt = f; fb->depthMask = f == GPU_RB_DEPTH24_STENCIL8 ? 3 : 2; }
void C3D_SetFrameBuf(C3D_FrameBuf* fb) { regs.target = *fb; sim::touch(sim::kTarget); }

// The memory for commands, and the 32 places in the queue: what is over stops the program.
static std::vector<u32> commands;
static int queued;
static void queue() { if (++queued > 32) problem("the chip's queue is full: libctru stops the program here"); }

bool C3D_Init(size_t bytes) { on = bytes >= 0x10000; commands.assign(bytes / 4, 0); sim::listPower(); return on; }
void C3D_Fini() { finish(); on = false; }
bool C3D_FrameBegin(u8) {
  if (!on) problem("a frame before C3D_Init");
  if (inFrame) { problem("a frame in a frame"); return false; }
  finish();
  inFrame = true;
  queued = 0;
  GPUCMD_SetBuffer(commands.data(), u32(commands.size()), 0);
  return true;
}
void C3D_FrameSplit(u8) {
  bool drawn;
  if (!inFrame || !sim::listCut(&drawn)) return;
  count.splits++;
  queue();
}
void C3D_FrameEnd(u8 flags) {
  if (!inFrame) { problem("the end of no frame"); return; }
  C3D_FrameSplit(flags);
  GPUCMD_SetBuffer(nullptr, 0, 0);
  if (!(flags & GX_CMDLIST_FLUSH)) sim::flushAll();
  inFrame = false;
  for (auto& f : recording) waiting.push_back(std::move(f));
  recording.clear();
  count.frames++;
}
void C3D_SyncDisplayTransfer(u32* in, u32 id, u32* out, u32 od, u32 flags) {
  if (!inFrame) problem("a transfer outside a frame");
  C3D_FrameSplit(0);
  queue();
  recording.push_back([=] { transfer(reinterpret_cast<const u8*>(in), id, reinterpret_cast<u8*>(out), od, flags); event(GSPGPU_EVENT_PPF); });
}
void gspSetEventCallback(GSPGPU_Event id, ThreadFunc cb, void* data, bool once) { callbacks[id] = {cb, data, once}; }
int gspPresentBuffer(unsigned screenId, unsigned, const void* a, const void* b, u32 stride, u32 mode) {
  if (screenId != GFX_TOP || a != b || (mode & 7) != GSP_BGR8_OES || !(mode & 0x40)) problem("a picture for the screen in a way that isn't simulated");
  if (inVram(a) || !memoryAt(a, size_t(stride) * 400)) problem("a picture for the screen from memory that isn't there for it");
  shownNow.pixels = static_cast<const u8*>(a);
  shownNow.stride = stride;
  count.presents++;
  return 1;
}

// ---- Pixel registers ----

C3D_TexEnv* C3D_GetTexEnv(int i) { sim::touch(u32(sim::kStages) << i); return &envs[i]; }
void C3D_TexEnvInit(C3D_TexEnv* e) {
  *e = {};
  for (auto& s : e->src) for (u32& v : s) v = 15;
  e->color = 0xFFFFFFFF;
}
namespace { template <class F> void both(C3D_TexEnvMode m, F f) { if (m & C3D_RGB) f(0); if (m & C3D_Alpha) f(1); } }
void C3D_TexEnvSrc(C3D_TexEnv* e, C3D_TexEnvMode m, GPU_TEVSRC a, GPU_TEVSRC b, GPU_TEVSRC c) { both(m, [&](int h) { e->src[h][0] = a; e->src[h][1] = b; e->src[h][2] = c; }); }
void C3D_TexEnvOpRgb(C3D_TexEnv* e, GPU_TEVOP_RGB a, GPU_TEVOP_RGB b, GPU_TEVOP_RGB c) { e->op[0][0] = a; e->op[0][1] = b; e->op[0][2] = c; }
void C3D_TexEnvOpAlpha(C3D_TexEnv* e, GPU_TEVOP_A a, GPU_TEVOP_A b, GPU_TEVOP_A c) { e->op[1][0] = a; e->op[1][1] = b; e->op[1][2] = c; }
void C3D_TexEnvFunc(C3D_TexEnv* e, C3D_TexEnvMode m, GPU_COMBINEFUNC f) { both(m, [&](int h) { e->func[h] = f; }); }
void C3D_TexEnvScale(C3D_TexEnv* e, C3D_TexEnvMode m, GPU_TEVSCALE s) { both(m, [&](int h) { e->scale[h] = s; }); }
void C3D_TexEnvColor(C3D_TexEnv* e, u32 c) { e->color = c; }
void C3D_TexEnvBufUpdate(C3D_TexEnvMode m, int mask) { both(m, [&](int h) { regs.bufferUpdate[h] = u32(mask); }); sim::touch(sim::kStageBuffer); }
void C3D_TexEnvBufColor(u32 c) { regs.bufferColor = c; sim::touch(sim::kStageBuffer); }
void C3D_ColorLogicOp(GPU_LOGICOP o) { regs.logic = true; regs.logicOp = o; sim::touch(sim::kEffect); }
void C3D_AlphaBlend(GPU_BLENDEQUATION c, GPU_BLENDEQUATION a, GPU_BLENDFACTOR sc, GPU_BLENDFACTOR dc, GPU_BLENDFACTOR sa, GPU_BLENDFACTOR da) {
  sim::touch(sim::kEffect);
  regs.logic = false;
  regs.equation[0] = c; regs.equation[1] = a;
  regs.factor[0] = sc; regs.factor[1] = dc; regs.factor[2] = sa; regs.factor[3] = da;
}
void C3D_AlphaTest(bool e, GPU_TESTFUNC f, int r) { regs.alphaTest = e; regs.alphaFunc = f; regs.alphaRef = r; sim::touch(sim::kEffect); }
void C3D_DepthTest(bool e, GPU_TESTFUNC f, GPU_WRITEMASK m) { regs.depthTest = e; regs.depthFunc = f; regs.mask = m; sim::touch(sim::kEffect); }
void C3D_StencilTest(bool e, GPU_TESTFUNC f, int r, int in, int out) { regs.stencil = e; regs.stencilFunc = f; regs.stencilRef = r; regs.stencilIn = in; regs.stencilWrite = out; sim::touch(sim::kEffect); }
void C3D_StencilOp(GPU_STENCILOP a, GPU_STENCILOP b, GPU_STENCILOP c) { regs.stencilOp[0] = a; regs.stencilOp[1] = b; regs.stencilOp[2] = c; sim::touch(sim::kEffect); }
void C3D_FogGasMode(GPU_FOGMODE m, GPU_GASMODE, bool) { regs.fogMode = m; sim::listFog(m == GPU_FOG); }
void C3D_FogColor(u32 c) { regs.fogColor = c; sim::touch(sim::kStageBuffer); }
void C3D_FogLutBind(C3D_FogLut* l) { boundFog = l; fogDirty = true; sim::touch(sim::kFogTable); }
void C3D_TexBind(int u, C3D_Tex* t) {
  // citro3d looks into it for the units that have only one kind of texture.
  if (u && !t) { problem("no texture for unit 1 or 2: citro3d stops at that"); return; }
  if (u && (t->param >> 28 & 7) != GPU_TEX_2D) return;
  boundTex[u] = t;
  texDirty[u] = true;
  sim::listTexture(u, t);
}
