#include "mat_fog.h"

#include <math.h>

#include "mat_plan.h"

namespace xdgx {

float mat_fog_amount(const GxFog& f, float d) {
  const int kind = f.type & 7;
  if (kind == GF_NONE || f.end == f.start) return 0;
  float x = (d - f.start) / (f.end - f.start);
  x = x < 0 ? 0 : x > 1 ? 1 : x;
  switch (kind) {
    case GF_EXP: return 1 - exp2f(-8 * x);
    case GF_EXP2: return 1 - exp2f(-8 * x * x);
    case GF_REV_EXP: return exp2f(-8 * (1 - x));
    case GF_REV_EXP2: return exp2f(-8 * (1 - x) * (1 - x));
    default: return x;
  }
}

void mat_fog_table(const GxFog& f, const DepthMap& m, uint32_t out[128]) {
  int v[129];
  for (int i = 0; i <= 128; i++) {
    const float d = distanceAt(m, float(i) / 128);
    const float keep = 1 - (isinf(d) ? mat_fog_amount(f, 3e38f) : mat_fog_amount(f, d));
    v[i] = int(keep * 2047 + 0.5f);
  }
  for (int i = 0; i < 128; i++) out[i] = uint32_t(v[i]) << 13 | (uint32_t(v[i + 1] - v[i]) & 0x1FFF);
}

float mat_fog_lookup(const uint32_t t[128], float depth) {
  float x = (depth < 0 ? 0 : depth > 1 ? 1 : depth) * 128;
  int i = int(x);
  if (i > 127) i = 127;
  int step = int(t[i] & 0x1FFF);
  if (step & 0x1000) step -= 0x2000;
  const float v = (float(t[i] >> 13) + float(step) * (x - float(i))) / 2047;
  return v < 0 ? 0 : v > 1 ? 1 : v;
}

uint32_t mat_fog_color(const GxFog& f, uint8_t pass_fog) {
  if (pass_fog == FOG_BLACK) return 0;
  if (pass_fog == FOG_WHITE) return 0xFFFFFF;
  return f.color[0] | uint32_t(f.color[1]) << 8 | uint32_t(f.color[2]) << 16;
}

}  // namespace xdgx
