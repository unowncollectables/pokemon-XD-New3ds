// Random calls into the game's own graphics library; mat_regs must read the
// register writes back as what was asked for.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mat_regs.h"
using namespace xdgx;

extern "C" {
void regs_start(void); void regs_flush(void);
typedef unsigned u32; typedef int s32;
struct Col { uint8_t r, g, b, a; };
struct Col10 { int16_t r, g, b, a; };
void GXSetTevColorIn(s32, s32, s32, s32, s32); void GXSetTevAlphaIn(s32, s32, s32, s32, s32);
void GXSetTevColorOp(s32, s32, s32, s32, uint8_t, s32); void GXSetTevAlphaOp(s32, s32, s32, s32, uint8_t, s32);
void GXSetTevColorS10(s32, Col10); void GXSetTevKColor(s32, Col); void GXSetTevKColorSel(s32, s32); void GXSetTevKAlphaSel(s32, s32);
void GXSetTevSwapMode(s32, s32, s32); void GXSetTevSwapModeTable(s32, s32, s32, s32, s32); void GXSetTevOrder(s32, s32, s32, s32); void GXSetNumTevStages(uint8_t);
void GXSetAlphaCompare(s32, uint8_t, s32, s32, uint8_t);
void GXSetFog(s32, float, float, float, float, Col); void GXSetBlendMode(s32, s32, s32, s32); void GXSetColorUpdate(uint8_t); void GXSetAlphaUpdate(uint8_t);
void GXSetZMode(uint8_t, s32, uint8_t); void GXSetZCompLoc(uint8_t); void GXSetPixelFmt(s32, s32); void GXSetDstAlpha(uint8_t, uint8_t);
void GXSetIndTexMtx(s32, const float[2][3], int8_t); void GXSetIndTexOrder(s32, s32, s32); void GXSetNumIndStages(uint8_t); void GXSetTevDirect(s32); void GXSetTevIndWarp(s32, s32, uint8_t, uint8_t, s32);
}
static MatRegs regs; static bool bp = false; static long words = 0;
extern "C" void regs_put_u8(unsigned v) { bp = v == 0x61; }
extern "C" void regs_put_u16(unsigned) {}
extern "C" void regs_put_u32(unsigned v) { if (bp) { regs.write(v); words++; } }
extern "C" void regs_put_f32(float) {}

static uint32_t seed = 99;
static int rnd(int n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return int(seed % uint32_t(n)); }
static float frnd(float a, float b) { return a + (b - a) * float(rnd(1 << 20)) / float(1 << 20); }
static int bad = 0; static long checks = 0;
#define CHECK(x) do { checks++; if (!(x) && bad++ < 15) printf("FAIL line %d: %s (round %d)\n", __LINE__, #x, round); } while (0)
// The library reads colours as one big-endian word.
static Col be(Col c) { return {c.a, c.b, c.g, c.r}; }
static Col10 be(Col10 c) { return {c.g, c.r, c.a, c.b}; }

int main() {
  regs_start();
  for (int round = 0; round < 20000; round++) {
    MatGxState want; memset(&want, 0, sizeof want);
    want.num_stages = uint8_t(1 + rnd(16));
    GXSetNumTevStages(want.num_stages);
    for (int i = 0; i < want.num_stages; i++) {
      MatGxStage& s = want.stage[i];
      const bool tex = rnd(4); const int ch = rnd(3);
      s.map = tex ? uint8_t(rnd(8)) : 0xFF; s.coord = tex ? uint8_t(rnd(8)) : 0xFF; s.chan = ch == 2 ? 0xFF : uint8_t(4 + ch);
      GXSetTevOrder(i, tex ? s.coord : 0xFF, tex ? s.map : 0xFF, s.chan);
      for (int h = 0; h < 2; h++) {
        MatGxHalf& x = h ? s.a : s.c;
        const int op = rnd(10); x.op = uint8_t(op < 2 ? op : 6 + op);
        x.bias = op < 2 ? uint8_t(rnd(3)) : 0; x.scale = op < 2 ? uint8_t(rnd(4)) : 0; x.clamp = uint8_t(rnd(2)); x.out = uint8_t(rnd(4));
        for (auto& v : x.in) v = uint8_t(rnd(h ? 8 : 16));
        (h ? GXSetTevAlphaOp : GXSetTevColorOp)(i, x.op, x.bias, x.scale, x.clamp, x.out);
        (h ? GXSetTevAlphaIn : GXSetTevColorIn)(i, x.in[0], x.in[1], x.in[2], x.in[3]);
      }
      s.ras_swap = uint8_t(rnd(4)); s.tex_swap = uint8_t(rnd(4)); GXSetTevSwapMode(i, s.ras_swap, s.tex_swap);
      s.kcsel = uint8_t(rnd(32)); s.kasel = uint8_t(rnd(32)); GXSetTevKColorSel(i, s.kcsel); GXSetTevKAlphaSel(i, s.kasel);
    }
    for (int t = 0; t < 4; t++) {
      for (auto& v : want.swap[t]) v = uint8_t(rnd(4));
      GXSetTevSwapModeTable(t, want.swap[t][0], want.swap[t][1], want.swap[t][2], want.swap[t][3]);
      for (int k = 0; k < 4; k++) { want.kcolor[t][k] = uint8_t(rnd(256)); want.reg[t][k] = int16_t(rnd(2048) - 1024); }
      // Same register numbers for both, in either order.
      const Col k = be(Col{want.kcolor[t][0], want.kcolor[t][1], want.kcolor[t][2], want.kcolor[t][3]});
      const Col10 c = be(Col10{want.reg[t][0], want.reg[t][1], want.reg[t][2], want.reg[t][3]});
      const bool first = rnd(2);
      if (first) GXSetTevKColor(t, k);
      GXSetTevColorS10(t, c);
      if (!first) GXSetTevKColor(t, k);
    }
    // Pixel side.
    const int type = rnd(4), src = rnd(8), dst = rnd(8), op = rnd(16), zf = rnd(8), ac0 = rnd(8), ac1 = rnd(8), aop = rnd(4), r0 = rnd(256), r1 = rnd(256), da = rnd(256);
    const bool cu = rnd(2), au = rnd(2), zt = rnd(2), zw = rnd(2), before = rnd(2), alpha = rnd(2), dao = rnd(2);
    GXSetBlendMode(type, src, dst, op); GXSetColorUpdate(cu); GXSetAlphaUpdate(au); GXSetZMode(zt, zf, zw); GXSetZCompLoc(before); GXSetPixelFmt(alpha, 0); GXSetDstAlpha(dao, uint8_t(da)); GXSetAlphaCompare(ac0, uint8_t(r0), aop, ac1, uint8_t(r1));
    // Warps: one like the screen effect, one like the model effect.
    const int ws = rnd(want.num_stages); const bool model = rnd(2); const float amount = frnd(0.01f, 1);
    const GxIndirect w = model ? mat_warp_model(1 / amount, rnd(2) ? 1 : -1, rnd(3) - 1) : mat_warp_screen(amount);
    const int mtx = 1 + rnd(3), ist = rnd(4), imap = rnd(8), icoord = rnd(8);
    for (int i = 0; i < 16; i++) GXSetTevDirect(i);
    GXSetNumIndStages(uint8_t(ist + 1)); GXSetIndTexOrder(ist, icoord, imap); GXSetIndTexMtx(mtx, w.m, w.scale_exp); GXSetTevIndWarp(ws, ist, model, 0, mtx);
    // Fog behind a perspective or orthographic projection.
    const bool ortho = rnd(2); const float nz = frnd(0.1f, 20), fz = nz + frnd(100, 5000), st = frnd(0, fz / 2), en = st + frnd(fz / 20, fz);   // the registers hold 11 bits, so a very short ramp far out is coarse on the console too
    const int kinds[5] = {2, 4, 5, 6, 7}; const int kind = kinds[rnd(5)] | (ortho ? 8 : 0);
    const Col fc = {uint8_t(rnd(256)), uint8_t(rnd(256)), uint8_t(rnd(256)), 0};
    GXSetFog(kind, st, en, nz, fz, be(fc));
    regs_flush();

    MatGxState got; regs.tev(&got);
    CHECK(got.num_stages == want.num_stages);
    CHECK(!memcmp(got.stage, want.stage, sizeof got.stage));
    CHECK(!memcmp(got.swap, want.swap, sizeof got.swap)); CHECK(!memcmp(got.kcolor, want.kcolor, sizeof got.kcolor)); CHECK(!memcmp(got.reg, want.reg, sizeof got.reg));
    const GxPixelState p = regs.pixel();
    CHECK(p.blend_type == type && (type != 1 || (p.src == src && p.dst == dst)) && (type != 2 || p.logic_op == op));
    CHECK(p.color_update == cu && p.alpha_update == au && p.z_test == zt && p.z_write == zw && p.z_func == zf && p.z_before_tex == before && p.target_has_alpha == alpha);
    CHECK(p.dst_alpha_on == dao && p.dst_alpha == da && p.ac0 == ac0 && p.ac1 == ac1 && p.ac_op == aop && p.ref0 == r0 && p.ref1 == r1);
    GxIndirect i; uint8_t m, c;
    CHECK(regs.warp(ws, &i, &m, &c)); CHECK(m == imap && c == icoord && regs.indirect_stages() == ist + 1);
    if (want.num_stages > 1) CHECK(!regs.warp((ws + 1) % want.num_stages, &i, &m, &c));
    regs.warp(ws, &i, &m, &c);
    for (int n = 0; n < 4; n++) {
      const uint8_t stu[3] = {uint8_t(rnd(256)), uint8_t(rnd(256)), uint8_t(rnd(256))}; float a[2], b[2];
      mat_warp_offset(w, stu, a); mat_warp_offset(i, stu, b);
      CHECK(fabsf(a[0] - b[0]) < 0.5f && fabsf(a[1] - b[1]) < 0.5f);
    }
    const float p4 = ortho ? -1 / (fz - nz) : -nz / (fz - nz), p5 = ortho ? -fz / (fz - nz) : -fz * nz / (fz - nz);
    const GxFog f = regs.fog(p4, p5), asked = {uint8_t(kind), st, en, {fc.r, fc.g, fc.b, 0}};
    CHECK(f.type == kind && f.color[0] == fc.r && f.color[1] == fc.g && f.color[2] == fc.b);
    float off = 0; for (int n = 0; n <= 20; n++) { const float d = nz + (fz - nz) * float(n) / 20; off = fmaxf(off, fabsf(mat_fog_amount(f, d) - mat_fog_amount(asked, d))); }
    CHECK(off < 0.02f);
  }
  if (bad) { printf("%d of %ld checks FAILED\n", bad, checks); return 1; }
  printf("%ld register writes from the game's own library read back; all %ld checks passed\n", words, checks);
  return 0;
}
