#include "mat_state.h"

#include <string.h>

namespace xdgx {
namespace {

const uint8_t kFunc[8] = {PT_NEVER, PT_LESS, PT_EQUAL, PT_LEQUAL, PT_GREATER, PT_NOTEQUAL, PT_GEQUAL, PT_ALWAYS};
// PICA logic op numbers in GX order: clear, s&d, s&~d, s, ~s&d, d, xor, or, nor, equiv, ~d, s|~d, ~s, ~s|d, nand, set.
const uint8_t kLogic[16] = {0, 1, 2, 3, 13, 6, 11, 9, 10, 12, 7, 14, 5, 15, 8, 4};

// A set of alpha values that a compare lets through.
struct Set {
  uint64_t w[4];
  bool operator==(const Set& o) const { return !memcmp(w, o.w, sizeof w); }
  bool empty() const { return !(w[0] | w[1] | w[2] | w[3]); }
  bool full() const { return (w[0] & w[1] & w[2] & w[3]) == ~0ull; }
  bool has(int v) const { return w[v >> 6] >> (v & 63) & 1; }
};
// Values lo..hi; empty when lo > hi.
Set range(int lo, int hi) {
  Set s;
  for (int i = 0; i < 4; i++) {
    const int a = lo - i * 64, b = hi - i * 64;
    uint64_t m = 0;
    if (lo <= hi && b >= 0 && a <= 63) {
      m = a <= 0 ? ~0ull : ~0ull << a;
      if (b < 63) m &= (1ull << (b + 1)) - 1;
    }
    s.w[i] = m;
  }
  return s;
}
Set gx_set(uint8_t f, int ref) {
  switch (f) {
    case GC_LESS: return range(0, ref - 1);
    case GC_EQUAL: return range(ref, ref);
    case GC_LEQUAL: return range(0, ref);
    case GC_GREATER: return range(ref + 1, 255);
    case GC_GEQUAL: return range(ref, 255);
    case GC_ALWAYS: return range(0, 255);
    case GC_NEQUAL: { Set s = range(ref, ref); for (auto& w : s.w) w = ~w; return s; }
    default: return range(1, 0);
  }
}

uint8_t factor(uint8_t f, bool source, bool has_alpha) {
  switch (f) {
    case GBF_ZERO: return PB_ZERO;
    case GBF_ONE: return PB_ONE;
    case GBF_OTHER_COLOR: return source ? PB_DST_COLOR : PB_SRC_COLOR;
    case GBF_INV_OTHER_COLOR: return source ? PB_INV_DST_COLOR : PB_INV_SRC_COLOR;
    case GBF_SRC_ALPHA: return PB_SRC_ALPHA;
    case GBF_INV_SRC_ALPHA: return PB_INV_SRC_ALPHA;
    // A target without alpha reads as opaque.
    case GBF_DST_ALPHA: return has_alpha ? PB_DST_ALPHA : PB_ONE;
    default: return has_alpha ? PB_INV_DST_ALPHA : PB_ZERO;
  }
}

}  // namespace

int mat_alpha_tests(const GxPixelState& gx, PicaAlphaTest out[2]) {
  const Set a = gx_set(gx.ac0, gx.ref0), b = gx_set(gx.ac1, gx.ref1);
  Set s;
  for (int i = 0; i < 4; i++) {
    const uint64_t x = a.w[i], y = b.w[i];
    s.w[i] = gx.ac_op == GAO_AND ? x & y : gx.ac_op == GAO_OR ? x | y : gx.ac_op == GAO_XOR ? x ^ y : ~(x ^ y);
  }
  if (s.empty()) return 0;
  if (s.full()) { out[0] = {PT_ALWAYS, 0}; return 1; }
  // Split into runs of passing values.
  int lo[4], hi[4], n = 0;
  for (int v = 0; v < 256; v++) {
    if (!s.has(v)) continue;
    if (n == 4) return -1;
    lo[n] = v;
    while (v < 255 && s.has(v + 1)) v++;
    hi[n++] = v;
  }
  if (n == 2 && lo[0] == 0 && hi[1] == 255 && lo[1] == hi[0] + 2) { out[0] = {PT_NOTEQUAL, uint8_t(hi[0] + 1)}; return 1; }
  if (n > 2) return -1;
  for (int i = 0; i < n; i++) {
    if (lo[i] == 0) out[i] = {PT_LEQUAL, uint8_t(hi[i])};
    else if (hi[i] == 255) out[i] = {PT_GEQUAL, uint8_t(lo[i])};
    else if (lo[i] == hi[i]) out[i] = {PT_EQUAL, uint8_t(lo[i])};
    else if (n == 1 && hi[i] == lo[i] + 1) { out[0] = {PT_EQUAL, uint8_t(lo[i])}; out[1] = {PT_EQUAL, uint8_t(hi[i])}; return 2; }
    else return -1;
  }
  return n;
}

GxPixelState mat_state_from_pedesc(const GxPeDesc& d, bool has_alpha) {
  GxPixelState s = {};
  s.blend_type = d.type; s.src = d.src; s.dst = d.dst; s.logic_op = d.logic_op;
  s.color_update = d.flags & 1; s.alpha_update = d.flags & 2;
  s.dst_alpha_on = d.flags & 4; s.dst_alpha = d.dst_alpha;
  s.z_before_tex = d.flags & 8; s.z_test = d.flags & 0x10; s.z_write = d.flags & 0x20; s.z_func = d.z_comp;
  s.ac0 = d.ac0; s.ref0 = d.ref0; s.ac_op = d.ac_op; s.ac1 = d.ac1; s.ref1 = d.ref1;
  s.target_has_alpha = has_alpha;
  return s;
}

GxPixelState mat_state_default(uint32_t mode, bool has_alpha) {
  const bool xlu = mode & 0x40000000, z_always = mode & 0x08000000, no_zwrite = mode & 0x20000000;
  GxPixelState s = {};
  s.blend_type = xlu ? GBT_BLEND : GBT_NONE;
  s.src = GBF_SRC_ALPHA; s.dst = GBF_INV_SRC_ALPHA; s.logic_op = 15;
  s.color_update = true;
  s.z_test = true; s.z_write = !no_zwrite; s.z_func = z_always ? GC_ALWAYS : GC_LEQUAL;
  // See-through things that do write depth drop their fully clear pixels.
  const bool drop = xlu && !no_zwrite;
  s.z_before_tex = !drop;
  s.ac0 = s.ac1 = drop ? GC_GREATER : GC_ALWAYS;
  s.ac_op = GAO_AND;
  s.target_has_alpha = has_alpha;
  return s;
}

bool mat_alpha_unused(const GxPixelState& gx) {
  if (gx.alpha_update && gx.target_has_alpha) return false;
  if (gx.blend_type == GBT_BLEND && (gx.src == GBF_SRC_ALPHA || gx.src == GBF_INV_SRC_ALPHA || gx.dst == GBF_SRC_ALPHA || gx.dst == GBF_INV_SRC_ALPHA)) return false;
  PicaAlphaTest t[2];
  const int n = mat_alpha_tests(gx, t);
  return n == 0 || (n == 1 && t[0].func == PT_ALWAYS);
}

bool mat_state_plan(const GxPixelState& gx, const MatPlan& plan, MatDrawList* out) {
  memset(out, 0, sizeof *out);
  const auto fail = [&](MatStateFail f) { out->num = 0; out->fail = f; return false; };

  const uint8_t mask = (gx.color_update ? 7 : 0) | (gx.alpha_update && gx.target_has_alpha ? 8 : 0);
  // On GX, depth is only written while the depth test is on.
  const bool depth_write = gx.z_test && gx.z_write;
  if (!mask && !depth_write) return fail(MSX_NOTHING_DRAWN);
  if (gx.z_test && gx.z_func == GC_NEVER) return fail(MSX_NOTHING_DRAWN);
  PicaAlphaTest at[2];
  const int tests = mat_alpha_tests(gx, at);
  if (tests < 0) return fail(MSX_ALPHA_TEST);
  if (tests == 0 && !(gx.z_before_tex && depth_write)) return fail(MSX_NOTHING_DRAWN);
  if (tests == 0) return fail(MSX_ALPHA_TEST);     // depth only, from pixels that all fail: not seen in the game's code
  if (gx.dst_alpha_on && (mask & 8)) return fail(MSX_DST_ALPHA);
  if (gx.z_before_tex && depth_write && !(tests == 1 && at[0].func == PT_ALWAYS)) out->flags |= MSF_DEPTH_AFTER_TEST;
  if (tests == 2) out->flags |= MSF_SPLIT_ALPHA;

  PicaPixelState first = {};
  first.eq = PE_ADD; first.src_rgb = first.src_a = PB_ONE; first.dst_rgb = first.dst_a = PB_ZERO;
  switch (gx.blend_type) {
    case GBT_BLEND:
      first.src_rgb = first.src_a = factor(gx.src, true, gx.target_has_alpha);
      first.dst_rgb = first.dst_a = factor(gx.dst, false, gx.target_has_alpha);
      break;
    case GBT_SUBTRACT:                     // what is there minus the pixel; factors are ignored
      first.eq = PE_REV_SUBTRACT; first.dst_rgb = first.dst_a = PB_ONE;
      break;
    case GBT_LOGIC:
      first.logic = (gx.logic_op & 15) != 3;   // 3 is a plain copy
      first.logic_op = kLogic[gx.logic_op & 15];
      if (first.logic && plan.num_passes > 1) return fail(MSX_LOGIC_PASSES);
      break;
    default: break;
  }
  first.write_mask = mask;
  first.depth_test = gx.z_test;
  first.depth_write = depth_write;
  first.depth_func = kFunc[gx.z_func & 7];
  const auto put = [&](int pass, bool offscreen, const PicaPixelState& px) { MatDraw& d = out->draw[out->num++]; d.pass = uint8_t(pass); d.offscreen = offscreen; d.px = px; };
  const auto tested = [&](PicaPixelState s, int t) {
    s.alpha_test = at[t].func != PT_ALWAYS;
    s.alpha_func = at[t].func;
    s.alpha_ref = s.alpha_test ? at[t].ref : 0;
    return s;
  };
  const auto later = [&](int p) {
    const MatPass& m = plan.pass[p];
    PicaPixelState s = first;
    s.logic = false;
    s.eq = m.eq;
    s.src_rgb = m.src_rgb == MAT_BLEND_SRC_OF_MATERIAL ? first.src_rgb : m.src_rgb;
    s.dst_rgb = m.dst_rgb;
    s.src_a = PB_ZERO; s.dst_a = PB_ONE;   // the first pass has already put the alpha there
    s.write_mask = 7;
    s.alpha_test = false; s.alpha_func = PT_ALWAYS;
    s.depth_write = false;
    return s;
  };

  if (plan.flags & MF_OFFSCREEN) {
    out->flags |= MSF_OFFSCREEN | MSF_LATER_PASS_LOOSE;
    PicaPixelState s = first;
    s.logic = false;
    s.eq = PE_ADD; s.src_rgb = s.src_a = PB_ONE; s.dst_rgb = s.dst_a = PB_ZERO;
    s.write_mask = 15;                     // the composite needs the alpha
    s.alpha_func = PT_ALWAYS; s.depth_write = false;
    put(0, true, s);
    for (int p = 1; p < plan.num_passes; p++) put(p, true, later(p));
    for (int t = 0; t < tests; t++) put(MAT_PASS_COMPOSITE, false, tested(first, t));
    return true;
  }

  const bool many = plan.num_passes > 1;
  // Later passes find the first one's pixels by equal depth. That alone would also
  // hit a surface lying in the same plane where the first pass drew nothing.
  const bool first_draws_on_equal = gx.z_func == GC_LEQUAL || gx.z_func == GC_GEQUAL || gx.z_func == GC_EQUAL || gx.z_func == GC_ALWAYS;
  const bool stencil = many && (at[0].func != PT_ALWAYS || (depth_write && !first_draws_on_equal));
  if (many && !depth_write) out->flags |= MSF_LATER_PASS_LOOSE;
  if (stencil) first.stencil = MST_WRITE_REF;
  for (int t = 0; t < tests; t++) put(0, false, tested(first, t));
  for (int p = 1; p < plan.num_passes; p++) {
    PicaPixelState s = later(p);
    s.write_mask = mask & 7;
    if (depth_write) s.depth_func = PT_EQUAL;
    s.stencil = stencil ? MST_EQUAL_REF : MST_OFF;
    put(p, false, s);
  }
  return true;
}

}  // namespace xdgx
