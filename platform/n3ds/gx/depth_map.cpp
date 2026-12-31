#include "depth_map.h"

#include <cmath>

namespace xdgx {

namespace {
// The viewport registers hold 16777215 for "1", not 16777216.
float snap(float v) { return std::fabs(v - 1) < 1e-6f ? 1.0f : v; }
}  // namespace

bool depthIsPerspective(float p4, float p5) { return p4 < 0 && p5 < 0 && std::isfinite(p4) && std::isfinite(p5); }

float depthInScene(float p4, float p5, float gx) {
  // GX depth of the distance d is 1 - p4 + p5 / d, and far is p5 / p4. Solved for d / far.
  if (!depthIsPerspective(p4, p5)) return gx;
  const float below = gx - 1 + p4;
  return below < 0 ? std::fmin(p4 / below, 1.0f) : 1.0f;
}

DepthMap depthMap(float p4, float p5, bool ortho, float vpRange, float vpFar) {
  vpRange = snap(vpRange);
  vpFar = snap(vpFar);
  DepthMap m;
  m.p4 = p4; m.p5 = p5; m.ortho = ortho;
  if (ortho || !depthIsPerspective(p4, p5)) { m.scale = vpRange; m.offset = vpFar; return m; }
  m.wBuffer = true;
  m.scale = 0;
  m.offset = p4 / p5;
  if (vpRange == 1 && vpFar == 1) return m;
  // Clip z is -w at the near plane and 0 at the far one: two points, two unknowns.
  const float nearD = p5 / (p4 - 1), farD = p5 / p4;
  m.offset = depthInScene(p4, p5, vpFar) / farD;
  m.scale = m.offset - depthInScene(p4, p5, vpFar - vpRange) / nearD;
  return m;
}

DepthMap depthMapOver(float sp4, float sp5, float p4, float p5, float vpRange, float vpFar, float lo, float hi) {
  DepthMap m = depthMap(p4, p5, true, vpRange, vpFar);
  if (!depthIsPerspective(sp4, sp5)) return m;
  // What lies outside the near and far planes is cut away, so it doesn't count.
  auto clip = [&](float z) { return std::fmax(-1.0f, std::fmin(0.0f, p4 * z + p5)); };
  const float a = clip(lo), b = clip(hi);
  const float da = depthInScene(sp4, sp5, m.scale * a + m.offset), db = depthInScene(sp4, sp5, m.scale * b + m.offset);
  if (std::fabs(b - a) < 1e-6f || da == db) {
    m.scale = 0;
    m.offset = da;
    m.distance = -0.5f * (lo + hi);
    return m;
  }
  m.scale = (db - da) / (b - a);
  m.offset = da - m.scale * a;
  return m;
}

float depthAt(const DepthMap& m, float d) {
  const float z = m.p5 - m.p4 * d, w = m.ortho ? 1 : d;
  return m.wBuffer ? m.scale * z + m.offset * w : m.scale * (z / w) + m.offset;
}

float distanceAt(const DepthMap& m, float depth) {
  // The lines above, solved for d.
  if (m.wBuffer) {
    const float k = m.offset - m.scale * m.p4;
    return k != 0 ? (depth - m.scale * m.p5) / k : 0;
  }
  if (m.scale == 0) return m.distance;
  const float zw = (depth - m.offset) / m.scale;
  if (m.ortho) return m.p4 != 0 ? (m.p5 - zw) / m.p4 : 0;
  const float q = zw + m.p4;
  return q * m.p5 > 0 ? m.p5 / q : INFINITY;
}

}  // namespace xdgx
