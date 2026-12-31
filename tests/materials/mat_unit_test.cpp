// Host test for mat_plan: random TEV states of the kind any GX program could
// issue, drawn through both models and compared. Needs no game source.
#include "mat_sim.h"
#include "../small_stack.h"
#include <stdio.h>
#include <stdlib.h>
#include <initializer_list>
using namespace matsim;

static uint32_t rng = 1;
static int rnd(int n) { rng = rng * 1664525u + 1013904223u; return int((rng >> 8) % uint32_t(n)); }

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static MatGxState blank() { MatGxState s; memset(&s, 0, sizeof s); for (auto& t : s.swap) for (int i = 0; i < 4; i++) t[i] = uint8_t(i); return s; }
static MatGxStage stage() { MatGxStage s; memset(&s, 0, sizeof s); s.map = s.coord = s.chan = 0xFF; for (int i = 0; i < 4; i++) { s.c.in[i] = MGX_CC_ZERO; s.a.in[i] = MGX_CA_ZERO; } s.c.clamp = s.a.clamp = 1; return s; }

static void dump(const MatGxState& s, const MatPlan& p) {
  for (int i = 0; i < s.num_stages; i++) { const MatGxStage& g = s.stage[i];
    printf("   gx%d map %d chan %d k %02x/%02x  c: op%d bias%d scale%d clamp%d out%d (%d %d %d %d)  a: op%d bias%d scale%d clamp%d out%d (%d %d %d %d)\n", i, g.map, g.chan, g.kcsel, g.kasel, g.c.op, g.c.bias, g.c.scale, g.c.clamp, g.c.out, g.c.in[0], g.c.in[1], g.c.in[2], g.c.in[3], g.a.op, g.a.bias, g.a.scale, g.a.clamp, g.a.out, g.a.in[0], g.a.in[1], g.a.in[2], g.a.in[3]); }
  for (int n = 0; n < p.num_passes; n++) { const MatPass& q = p.pass[n];
    printf("   pass%d tex %d blend %d/%d eq%d upd %x/%x init %d %d %d %d vtx %.2f %.2f %.2f / %.2f %.2f %.2f a (%.2f %.2f)(%.2f %.2f)\n", n, q.num_tex, q.src_rgb, q.dst_rgb, q.eq, q.buf_update_rgb, q.buf_update_a, q.buf_init[0], q.buf_init[1], q.buf_init[2], q.buf_init[3], q.vtx.base[0], q.vtx.m0[0], q.vtx.m1[0], q.vtx.base[1], q.vtx.m0[1], q.vtx.m1[1], q.vtx.p0, q.vtx.p1, q.vtx.q0, q.vtx.q1);
    for (int i = 0; i < q.num_stages; i++) { const PicaStage& g = q.stage[i];
      printf("     s%d rgb f%d x%d (%x.%x %x.%x %x.%x)  a f%d x%d (%x.%x %x.%x %x.%x) k %d %d %d %d\n", i, g.func_rgb, 1 << g.scale_rgb, g.src_rgb[0], g.op_rgb[0], g.src_rgb[1], g.op_rgb[1], g.src_rgb[2], g.op_rgb[2], g.func_a, 1 << g.scale_a, g.src_a[0], g.op_a[0], g.src_a[1], g.op_a[1], g.src_a[2], g.op_a[2], g.konst[0], g.konst[1], g.konst[2], g.konst[3]); } }
}

static int worst(const MatGxState& g, const MatHints& h, const MatPlan& p, int samples) {
  int w = 0;
  for (int k = 0; k < samples; k++) {
    Inputs in;
    for (auto& t : in.tex) for (auto& v : t) v = uint8_t(rnd(4) ? rnd(256) : rnd(2) * 255);
    for (auto& t : in.chan) for (auto& v : t) v = uint8_t(rnd(4) ? rnd(256) : rnd(2) * 255);
    in.spec_s = uint8_t(rnd(256));
    if (h.spec_is_scalar) for (int i = 0; i < 3; i++) in.chan[1][i] = q8(h.spec_tint[i] * in.spec_s / 255.f);
    uint8_t want[4], got[3] = {uint8_t(rnd(256)), uint8_t(rnd(256)), uint8_t(rnd(256))}, bg[3], a;
    memcpy(bg, got, 3);
    gx_eval(g, in, want);
    plan_eval(p, in, h.blends, got, &a);
    if (h.blends) for (int i = 0; i < 3; i++) want[i] = uint8_t((want[i] * want[3] + bg[i] * (255 - want[3]) + 127) / 255);
    for (int i = 0; i < 3; i++) w = abs(want[i] - got[i]) > w ? abs(want[i] - got[i]) : w;
    w = abs(want[3] - a) > w ? abs(want[3] - a) : w;
  }
  return w;
}

// The longest and most tangled materials there can be, planned on the stack that a
// draw may still have left. Half have a chain in which every stage builds on the
// one before, which makes the deepest formulas.
static void small_stacks() {
  size_t most = 0, size = 0;
  int planned = 0, passes = 0;
  const int N = 4000;
  for (int t = 0; t < N; t++) {
    MatGxState s = blank(); s.num_stages = uint8_t(t % 4 ? 16 : 6 + rnd(10));
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { s.kcolor[i][j] = uint8_t(rnd(256)); s.reg[i][j] = int16_t(rnd(256)); }
    for (int n = 0; n < s.num_stages; n++) {
      MatGxStage& g = s.stage[n]; g = stage();
      g.map = g.coord = uint8_t(rnd(t % 3 ? 2 : 8)); g.chan = uint8_t(rnd(3) ? 4 : 5);
      g.kcsel = uint8_t(0x0C + rnd(20)); g.kasel = uint8_t(0x10 + rnd(16));
      for (int j = 0; j < 4; j++) { g.c.in[j] = uint8_t(rnd(16)); g.a.in[j] = uint8_t(rnd(8)); }
      if (t % 2) { g.c.in[rnd(4)] = MGX_CC_CPREV; g.a.in[rnd(4)] = MGX_CA_APREV; }
      for (MatGxHalf* h : {&g.c, &g.a}) { h->op = uint8_t(rnd(2)); h->scale = uint8_t(rnd(4)); h->bias = uint8_t(rnd(3)); h->clamp = uint8_t(rnd(4) != 0); }
    }
    MatHints h; h.blends = !rnd(3); h.spec_is_scalar = !rnd(3); h.spec_from_fragment_light = !rnd(3);
    MatPlan p;
    bool ok = false;
    const small_stack::Use use = small_stack::run(20 * 1024, [&] { ok = mat_plan(s, h, &p); });
    if (use.used > most) most = use.used;
    size = use.size;
    planned += ok;
    if (ok && p.num_passes > passes) passes = p.num_passes;
    CHECK(ok || p.fail != FAIL_NONE);
    CHECK(p.fail != FAIL_INTERNAL);
  }
  printf("%d long materials, %d planned, at most %d passes: at most %zu of %zu bytes of stack\n", N, planned, passes, most, size);
}

int main() {
  small_stacks();
  rng = 1;
  // ---- hand-made cases with a known answer
  { // lit texture: tex * (K * chan0) is one stage, K folded into the vertex colour
    MatGxState s = blank(); s.num_stages = 2; s.reg[1][0] = 200; s.reg[1][1] = 150; s.reg[1][2] = 100;
    s.stage[0] = stage(); s.stage[0].map = s.stage[0].coord = 0; s.stage[0].c.in[1] = MGX_CC_C0; s.stage[0].c.in[2] = MGX_CC_TEXC; s.stage[0].a.in[3] = MGX_CA_TEXA;
    s.stage[1] = stage(); s.stage[1].chan = MGX_CHAN_COLOR0A0; s.stage[1].c.in[1] = MGX_CC_CPREV; s.stage[1].c.in[2] = MGX_CC_RASC; s.stage[1].a.in[3] = MGX_CA_APREV;
    MatPlan p; CHECK(mat_plan(s, MatHints(), &p)); CHECK(p.num_passes == 1 && p.pass[0].num_stages == 1); CHECK(worst(s, MatHints(), p, 5000) <= 2);
    uint32_t w[5]; mat_pica_pack(p.pass[0].stage[0], w);
    CHECK((w[2] & 0xF) == PF_MODULATE);
  }
  { // second colour channel with its own texture: too much for one vertex colour
    MatGxState s = blank(); s.num_stages = 3; s.reg[1][0] = 90; s.reg[1][1] = 80; s.reg[1][2] = 70;
    s.stage[0] = stage(); s.stage[0].map = s.stage[0].coord = 0; s.stage[0].chan = MGX_CHAN_COLOR0A0; s.stage[0].c.in[1] = MGX_CC_TEXC; s.stage[0].c.in[2] = MGX_CC_RASC; s.stage[0].a.in[3] = MGX_CA_TEXA;
    s.stage[1] = stage(); s.stage[1].chan = MGX_CHAN_COLOR1A1; s.stage[1].c.in[1] = MGX_CC_C0; s.stage[1].c.in[2] = MGX_CC_RASC; s.stage[1].c.in[3] = MGX_CC_CPREV; s.stage[1].a.in[3] = MGX_CA_APREV;
    s.num_stages = 2;
    MatHints h; MatPlan p;
    CHECK(mat_plan(s, h, &p)); CHECK(p.num_passes == 2 && p.pass[1].dst_rgb == PB_ONE && p.pass[1].fog == FOG_BLACK); CHECK(worst(s, h, p, 5000) <= 3);
    h.blends = true; CHECK(mat_plan(s, h, &p)); CHECK(p.num_passes == 2 && !(p.flags & MF_OFFSCREEN) && (p.flags & MF_LATE_CLAMP));
    h.blends = false; h.spec_is_scalar = true; h.spec_tint[1] = 0.8f; h.spec_tint[2] = 0.5f;
    CHECK(mat_plan(s, h, &p)); CHECK(p.num_passes == 1 && p.pass[0].vtx.alpha_is_spec); CHECK(worst(s, h, p, 5000) <= 4);
    h.spec_is_scalar = false; h.spec_from_fragment_light = true;
    CHECK(mat_plan(s, h, &p)); CHECK(p.num_passes == 1 && p.pass[0].uses_frag_spec); CHECK(worst(s, h, p, 5000) <= 3);
  }
  { // emboss bump pair
    MatGxState s = blank(); s.num_stages = 3;
    s.stage[0] = stage(); s.stage[0].map = s.stage[0].coord = 0; s.stage[0].c.in[3] = MGX_CC_TEXC;
    s.stage[1] = stage(); s.stage[1].map = 1; s.stage[1].coord = 1; s.stage[1].chan = MGX_CHAN_COLOR0A0; s.stage[1].c.in[1] = MGX_CC_TEXC; s.stage[1].c.in[2] = MGX_CC_RASC; s.stage[1].c.in[3] = MGX_CC_CPREV; s.stage[1].c.clamp = 0;
    s.stage[2] = s.stage[1]; s.stage[2].coord = 2; s.stage[2].c.op = MGX_OP_SUB; s.stage[2].c.clamp = 1;
    MatPlan p; CHECK(mat_plan(s, MatHints(), &p)); CHECK(p.num_passes == 1); CHECK(!(p.flags & MF_EARLY_CLAMP));
    CHECK(p.pass[0].num_tex == 3);
  }
  // ---- random states
  static const char* why[] = {"none", "comparison", "stages", "textures", "vertex colours", "internal"};
  int refused[6] = {0}, planned = 0, clean = 0, over = 0, wclean = 0, npass[8] = {0};
  long hist[6] = {0};
  const int N = 60000;
  for (int t = 0; t < N; t++) {
    MatGxState s = blank(); s.num_stages = uint8_t(1 + rnd(5));
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { s.kcolor[i][j] = uint8_t(rnd(256)); s.reg[i][j] = int16_t(rnd(256)); }
    if (!rnd(4)) { s.swap[0][0] = 2; s.swap[0][2] = 0; }
    for (int n = 0; n < s.num_stages; n++) {
      MatGxStage& g = s.stage[n]; g = stage();
      g.map = g.coord = uint8_t(rnd(3)); g.chan = uint8_t(rnd(3) ? 4 : 5);
      g.kcsel = uint8_t(0x0C + rnd(20)); g.kasel = uint8_t(0x10 + rnd(16));
      static const uint8_t cc[] = {0, 0, 0, 2, 4, 8, 8, 9, 10, 10, 12, 14, 15, 15, 15}, ca[] = {0, 0, 0, 1, 2, 4, 5, 6, 7, 7, 7};
      for (int j = 0; j < 4; j++) { g.c.in[j] = cc[rnd(sizeof cc)]; g.a.in[j] = ca[rnd(sizeof ca)]; }
      for (MatGxHalf* h : {&g.c, &g.a}) { h->op = uint8_t(rnd(4) == 0); h->scale = uint8_t(rnd(3) ? 0 : rnd(4)); h->bias = uint8_t(rnd(4) ? 0 : rnd(3)); if (n + 1 < s.num_stages && !rnd(6)) h->out = 1; }
    }
    MatHints h; h.blends = !rnd(3);
    MatPlan p;
    if (!mat_plan(s, h, &p)) { refused[p.fail]++; continue; }
    planned++; npass[p.num_passes]++;
    MatGxState canon = s; mat_canonicalize(&canon);
    uint32_t at = rng;
    int w = worst(s, h, p, 60);
    rng = at;
    CHECK(worst(canon, h, p, 60) == w);   // leaving out unread constants must not matter
    // A x2 or x4 stage also multiplies the rounding of what feeds it.
    int gc = 1, ga = 1;
    for (int n = 0; n < s.num_stages; n++) { if (s.stage[n].c.scale < 3) gc <<= s.stage[n].c.scale; if (s.stage[n].a.scale < 3) ga <<= s.stage[n].a.scale; }
    int allowed = 12 + 4 * (gc > ga ? gc : ga);
    if (p.flags & (MF_EARLY_CLAMP | MF_LATE_CLAMP)) { over++; continue; }
    clean++;
    hist[w <= 1 ? 0 : w <= 2 ? 1 : w <= 4 ? 2 : w <= 8 ? 3 : w <= 16 ? 4 : 5]++;
    if (w > wclean) { wclean = w; }
    if (w > allowed) { fails++; static int shown = 0; if (shown++ < 3) { printf("  big error %d: %d stages, %d passes, flags %x\n", w, s.num_stages, p.num_passes, p.flags); if (s.num_stages <= 5) dump(canon, p); } }
  }
  printf("random states: %d planned of %d", planned, N);
  for (int i = 1; i < 6; i++) printf(", %d refused for %s", refused[i], why[i]);
  printf("\npasses: "); for (int i = 1; i < 7; i++) printf("%d:%d ", i, npass[i]);
  printf("\n%d without a clamp flag; worst channel error per state: <=1:%ld <=2:%ld <=4:%ld <=8:%ld <=16:%ld more:%ld, max %d of 255; %d flagged early or late clamp\n", clean, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], wclean, over);
  printf(fails ? "%d checks failed\n" : "all checks passed\n", fails);
  return fails != 0;
}
