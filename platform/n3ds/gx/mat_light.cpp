#include "mat_light.h"

#include <math.h>
#include <string.h>

namespace xdgx {
namespace {

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float f32(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }
void rgba(uint32_t w, float* o) { for (int i = 0; i < 4; i++) o[i] = float(w >> (24 - 8 * i) & 255) / 255; }
int byte(float v) { v = v * 255 + 0.5f; return v < 0 ? 0 : v > 255 ? 255 : int(v); }
float pos0(float v) { return v > 0 ? v : 0; }
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// Attenuation times diffuse for one light.
float factor(const GxLight& l, const GxChanCtrl& c, const float* p, const float* n) {
  float d[3] = {l.pos[0] - p[0], l.pos[1] - p[1], l.pos[2] - p[2]};
  const float d2 = dot(d, d), len = sqrtf(d2);
  if (len > 0) for (float& x : d) x /= len;
  const float nl = dot(d, n);
  float at = 1;
  if (c.attn == GA_SPOT) {
    const float x = pos0(dot(d, l.dir));
    at = pos0(l.cosatt[0] + x * (l.cosatt[1] + x * l.cosatt[2])) / (l.distatt[0] + len * l.distatt[1] + d2 * l.distatt[2]);
  } else if (c.attn == GA_SPEC) {
    const float x = nl >= 0 ? pos0(dot(n, l.dir)) : 0;
    const float* k = l.distatt;
    float kn[3] = {k[0], k[1], k[2]};
    if (c.diffuse != GD_NONE) { const float s = sqrtf(dot(k, k)); if (s > 0) for (float& v : kn) v /= s; }
    const float dist = kn[0] + x * (kn[1] + x * kn[2]);
    at = dist != 0 ? pos0(l.cosatt[0] + x * (l.cosatt[1] + x * l.cosatt[2])) / dist : 0;
  }
  return at * (c.diffuse == GD_NONE ? 1 : c.diffuse == GD_SIGNED ? nl : pos0(nl));
}

int channel(const GxLighting& g, const GxChanCtrl& c, int i, int k, const float* p, const float* n, const uint8_t vtx[2][4]) {
  const int mat = c.mat_vertex ? vtx[i][k] : byte(g.mat[i][k]);
  if (!c.lit) return mat;
  float sum = c.amb_vertex ? float(vtx[i][k]) : float(byte(g.amb[i][k]));
  for (int j = 0; j < 8; j++) if (c.lights >> j & 1) sum += roundf(factor(g.light[j], c, p, n) * float(byte(g.light[j].color[k])));
  const int acc = sum < 0 ? 0 : sum > 255 ? 255 : int(sum);
  return mat * (acc + (acc >> 7)) >> 8;
}

enum Shape { S_DIR, S_SPEC, S_FULL, S_BAD };
bool same(const float* a, float x, float y, float z) { return a[0] == x && a[1] == y && a[2] == z; }
bool far_away(const GxLight& l) { return dot(l.pos, l.pos) > 65536.0f * 65536.0f; }
Shape shape(const GxLight& l, const GxChanCtrl& c) {
  if (c.attn == GA_SPEC) return c.diffuse == GD_NONE && far_away(l) && same(l.cosatt, 0, 0, 1) && l.distatt[1] == 0 ? S_SPEC : S_BAD;
  if (c.diffuse != GD_CLAMP) return S_BAD;
  const bool flat = c.attn == GA_NONE || (same(l.cosatt, 1, 0, 0) && same(l.distatt, 1, 0, 0));
  return flat && far_away(l) ? S_DIR : S_FULL;
}
void unit(const float* v, float* o) { const float s = sqrtf(dot(v, v)); for (int i = 0; i < 3; i++) o[i] = s > 0 ? v[i] / s : 0; }
bool lit_by(const GxChanCtrl& c, int i) { return c.lit && c.lights >> i & 1; }

}  // namespace

void mat_lighting_from_xf(const uint32_t m[128], const uint32_t r[8], GxLighting* o) {
  for (int i = 0; i < 8; i++) {
    const uint32_t* w = m + i * 16;
    GxLight& l = o->light[i];
    rgba(w[3], l.color);
    for (int k = 0; k < 3; k++) { l.cosatt[k] = f32(w[4 + k]); l.distatt[k] = f32(w[7 + k]); l.pos[k] = f32(w[10 + k]); l.dir[k] = f32(w[13 + k]); }
  }
  for (int i = 0; i < 2; i++) {
    rgba(r[i], o->amb[i]);
    rgba(r[2 + i], o->mat[i]);
    for (int a = 0; a < 2; a++) {
      const uint32_t c = r[4 + 2 * a + i];
      GxChanCtrl& t = a ? o->alpha[i] : o->color[i];
      t.mat_vertex = c & 1; t.lit = c & 2; t.amb_vertex = c & 0x40;
      t.lights = uint8_t((c >> 2 & 15) | (c >> 11 & 15) << 4);
      t.diffuse = uint8_t(c >> 7 & 3);
      t.attn = !(c & 0x200) ? GA_NONE : c & 0x400 ? GA_SPOT : GA_SPEC;
    }
  }
}

void mat_light_eval(const GxLighting& g, const float p[3], const float n[3], const uint8_t vtx[2][4], uint8_t out[2][4]) {
  for (int i = 0; i < 2; i++) for (int k = 0; k < 4; k++)
    out[i][k] = uint8_t(channel(g, k < 3 ? g.color[i] : g.alpha[i], i, k, p, n, vtx));
}

void mat_vertex_color(const MatVertex& v, const uint8_t ch[2][4], const float tint[3], float out[4]) {
  for (int k = 0; k < 3; k++)
    out[k] = clamp01(v.base[k] + v.m0[k] * float(ch[0][v.swz0[k]]) / 255 + v.m1[k] * float(ch[1][v.swz1[k]]) / 255);
  if (v.alpha_is_spec) {
    const int k = tint[0] >= tint[1] && tint[0] >= tint[2] ? 0 : tint[1] >= tint[2] ? 1 : 2;
    out[3] = clamp01(tint[k] > 0 ? float(ch[1][k]) / 255 / tint[k] : 0);
  } else {
    out[3] = clamp01((v.p0 + v.p1 * float(ch[0][v.a0_src]) / 255) * (v.q0 + v.q1 * float(ch[1][v.a1_src]) / 255));
  }
}

bool mat_light_pack(const GxLighting& g, const MatVertex& v, const float tint[3], MatLightUniforms* o, MatLightFail* why) {
  memset(o, 0, sizeof *o);
  const auto fail = [&](MatLightFail f) { if (why) *why = f; return false; };
  if (why) *why = LF_NONE;
  bool rgb0 = false, rgb1 = v.alpha_is_spec;
  for (int k = 0; k < 3; k++) {
    if (v.m0[k] != 0) { rgb0 = true; if (v.swz0[k] != k) return fail(LF_SWIZZLE); }
    if (v.m1[k] != 0) { rgb1 = true; if (v.swz1[k] != k) return fail(LF_SWIZZLE); }
  }
  const bool a0 = !v.alpha_is_spec && v.p1 != 0, a1 = !v.alpha_is_spec && v.q1 != 0;
  if ((a0 && v.a0_src != 3) || (a1 && v.a1_src != 3)) return fail(LF_SWIZZLE);

  const GxChanCtrl& c0 = g.color[0];
  const GxChanCtrl& c1 = g.color[1];
  for (int k = 0; k < 3; k++) {
    if (rgb0 && c0.lit && c0.amb_vertex) return fail(LF_KIND);
    o->acc0[k] = rgb0 && c0.lit ? g.amb[0][k] : 1;
    o->mat0[k] = g.mat[0][k];
    o->base[k] = v.base[k];
    o->m0[k] = v.m0[k];
    o->m1[k] = v.m1[k] * g.mat[1][k];
    if (rgb1 && (!c1.lit || c1.mat_vertex || c1.amb_vertex || g.amb[1][k] != 0)) return fail(LF_SECOND_CHANNEL);
  }
  o->mat_vertex = rgb0 && c0.mat_vertex;
  o->alpha_is_spec = v.alpha_is_spec;

  // Alpha. At most one of the two channels can be lit.
  o->selp[3] = v.p0; o->selq[3] = v.q0;
  const GxChanCtrl* lit_alpha = nullptr;
  o->acc0[3] = 1;
  for (int i = 0; i < 2; i++) {
    if (!(i ? a1 : a0)) continue;
    const GxChanCtrl& c = g.alpha[i];
    float* sel = i ? o->selq : o->selp;
    const float gain = i ? v.q1 : v.p1;
    if (c.mat_vertex && i) return fail(LF_KIND);     // the second vertex colour is not in the shader
    if (c.lit) {
      if (lit_alpha || c.amb_vertex) return fail(LF_KIND);
      lit_alpha = &c;
      o->acc0[3] = g.amb[i][3];
    }
    sel[c.mat_vertex ? (c.lit ? 2 : 0) : (c.lit ? 1 : 3)] += c.mat_vertex ? gain : gain * g.mat[i][3];
  }

  // Light entries, grouped by how much they need.
  int at = 0;
  for (int pass = S_DIR; pass <= S_FULL; pass++)
    for (int i = 0; i < 8; i++) {
      const GxLight& l = g.light[i];
      const bool rgb = rgb0 && lit_by(c0, i), alpha = lit_alpha && lit_by(*lit_alpha, i);
      // The same light in colour and alpha is one entry if both treat it alike.
      const GxChanCtrl* use[2] = {rgb ? &c0 : nullptr, alpha ? lit_alpha : nullptr};
      const bool merged = rgb && alpha && shape(l, c0) == shape(l, *lit_alpha);
      for (int e = 0; e < 2; e++) {
        if (!use[e] || (merged && e)) continue;
        const Shape s = shape(l, *use[e]);
        if (s == S_BAD || s == S_SPEC) return fail(LF_KIND);
        if (s != pass) continue;
        const int need = s == S_DIR ? 2 : 4;
        if (at + need > MAT_LIGHT_VECS) return fail(LF_TOO_MANY);
        float (*w)[4] = o->light + at;
        at += need;
        const int color_at = s == S_DIR ? 1 : 2;
        for (int k = 0; k < 4; k++) w[color_at][k] = (k < 3 ? e == 0 : e == 1 || merged) ? l.color[k] : 0;
        if (s == S_DIR) { unit(l.pos, w[0]); o->num_dir++; continue; }
        const bool flat = use[e]->attn == GA_NONE;
        for (int k = 0; k < 3; k++) { w[0][k] = l.pos[k]; w[1][k] = l.dir[k]; }
        w[0][3] = flat ? 1 : l.cosatt[0]; w[1][3] = flat ? 0 : l.cosatt[1]; w[3][0] = flat ? 0 : l.cosatt[2];
        for (int k = 0; k < 3; k++) w[3][1 + k] = flat ? k == 0 : l.distatt[k];
        o->num_full++;
      }
      if (pass == S_SPEC && rgb1 && lit_by(c1, i)) {
        if (shape(l, c1) != S_SPEC) return fail(LF_SECOND_CHANNEL);
        if (at + 3 > MAT_LIGHT_VECS) return fail(LF_TOO_MANY);
        float (*w)[4] = o->light + at;
        at += 3;
        unit(l.pos, w[0]);
        // Never 0/0 in the shader, also for a shininess of nothing.
        w[0][3] = l.distatt[0] > 1e-6f ? l.distatt[0] : 1e-6f;
        for (int k = 0; k < 3; k++) {
          w[1][k] = l.dir[k];
          w[2][k] = l.color[k];
        }
        if (v.alpha_is_spec) {                       // r carries the one number
          const int k = tint[0] >= tint[1] && tint[0] >= tint[2] ? 0 : tint[1] >= tint[2] ? 1 : 2;
          w[2][0] = tint[k] > 0 ? l.color[k] * g.mat[1][k] / tint[k] : 0;
        }
        w[1][3] = l.distatt[2];
        o->num_spec++;
      }
    }
  // Rows m1 and alpha_is_spec share the specular sum; a plan never needs both.
  if (v.alpha_is_spec && (v.m1[0] != 0 || v.m1[1] != 0 || v.m1[2] != 0)) return fail(LF_SECOND_CHANNEL);
  return true;
}

bool mat_spec_tint(const GxLighting& g, float tint[3]) {
  tint[0] = tint[1] = tint[2] = 1;
  const GxChanCtrl& c = g.color[1];
  if (!c.lit) return false;
  bool first = true;
  for (int i = 0; i < 8; i++) if (lit_by(c, i)) {
    float k[3], top = 0;
    for (int j = 0; j < 3; j++) { k[j] = g.light[i].color[j] * g.mat[1][j]; if (k[j] > top) top = k[j]; }
    if (top <= 0) continue;
    for (int j = 0; j < 3; j++) {
      if (first) tint[j] = k[j] / top;
      else if (fabsf(tint[j] - k[j] / top) > 1.5f / 255) return false;
    }
    first = false;
  }
  return true;
}

bool mat_frag_spec(const GxLighting& g, MatFragSpec* o) {
  memset(o, 0, sizeof *o);
  const GxChanCtrl& c = g.color[1];
  if (!c.lit || c.mat_vertex || c.amb_vertex || g.amb[1][0] != 0 || g.amb[1][1] != 0 || g.amb[1][2] != 0) return false;
  for (int i = 0; i < 8; i++) if (lit_by(c, i)) {
    const GxLight& l = g.light[i];
    if (shape(l, c) != S_SPEC) return false;
    if (o->num == 0) { o->k0 = l.distatt[0]; o->k2 = l.distatt[2]; }
    else if (o->k0 != l.distatt[0] || o->k2 != l.distatt[2]) return false;
    // The PICA makes the half vector itself, from the direction and (0, 0, 1).
    float d[3], h[3];
    unit(l.pos, d);
    const float s[3] = {d[0], d[1], d[2] + 1};
    unit(s, h);
    if (fabsf(h[0] - l.dir[0]) + fabsf(h[1] - l.dir[1]) + fabsf(h[2] - l.dir[2]) > 0.01f) return false;
    memcpy(o->dir[o->num], d, sizeof d);
    for (int k = 0; k < 3; k++) o->color[o->num][k] = l.color[k] * g.mat[1][k];
    o->num++;
  }
  return true;
}

void mat_frag_spec_table(float k0, float k2, uint32_t out[256]) {
  const auto curve = [=](float x) { const float d = k0 + k2 * x * x; return d > 0 ? x * x / d : x > 0 ? 1.0f : 0.0f; };
  int v[257];
  for (int i = 0; i <= 256; i++) {
    // Straight steps cut the corner of a bent curve. Moving each point by half of
    // that leaves the same error on both sides instead of twice as much on one.
    const float x = float(i) / 256, h = 0.5f / 256, a = i ? x - h : x, b = i < 256 ? x + h : x;
    const float sag = (curve(a) - 2 * curve(x) + curve(b)) * (i && i < 256 ? 0.5f : 0);
    const float edge = i == 256 ? (curve(1 - 4 * h) - 2 * curve(1 - 2 * h) + curve(1)) / 16 : 0;
    v[i] = int(clamp01(curve(x) - (i == 256 ? edge : sag)) * 4095 + 0.5f);
  }
  for (int i = 0; i < 256; i++) out[i] = uint32_t(v[i]) | (uint32_t((v[i + 1] - v[i]) >> 1) & 0xFFF) << 12;
}

float mat_frag_spec_lookup(const uint32_t t[256], float nh) {
  const float x = fabsf(nh) * 256;
  int i = int(x);
  if (i > 255) i = 255;
  int step = int(t[i] >> 12 & 0xFFF);
  if (step & 0x800) step -= 0x1000;
  return clamp01((float(t[i] & 0xFFF) + 2 * float(step) * (x - float(i))) / 4095);
}

}  // namespace xdgx
