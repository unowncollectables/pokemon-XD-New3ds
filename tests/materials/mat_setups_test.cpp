// The colour set-ups XD's own code spells out (xd_setups.h), planned by mat_plan
// and drawn through both models. Says how many stages each one takes.
#include "mat_sim.h"
#include "xd_setups.h"
#include <chrono>
#include <stdio.h>
#include <stdlib.h>
using namespace matsim;

static uint32_t rng = 7;
static int rnd(int n) { rng = rng * 1664525u + 1013904223u; return int((rng >> 8) % uint32_t(n)); }
static uint8_t any() { return uint8_t(rnd(4) ? rnd(256) : rnd(2) * 255); }   // the ends come often

int main() {
  int count = 0, fails = 0;
  const setups::Setup* all = setups::all(&count);
  double slowest = 0;
  printf("%-16s %3s %5s %7s %8s %6s\n", "set-up", "GX", "3DS", "blends", "apart", "worst");
  for (int n = 0; n < count; n++) {
    int stages[2] = {0, 0}, passes = 0, worst = 0, far_apart = 0;
    MatGxState s = setups::make(all[n]);
    for (int round = 0; round < 400; round++) {
      for (auto& r : s.reg) for (auto& v : r) v = any();
      MatHints h;
      h.blends = round & 1;
      MatPlan p;
      const auto t0 = std::chrono::steady_clock::now();
      const bool ok = mat_plan(s, h, &p);
      const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
      if (round > 8 && us > slowest) slowest = us;
      if (!ok || (p.flags & MF_OFFSCREEN)) { printf("FAIL %s: no plan in place\n", all[n].name); fails++; break; }
      if (p.num_passes > passes) passes = p.num_passes;
      if (p.pass[0].num_stages > stages[h.blends]) stages[h.blends] = p.pass[0].num_stages;
      for (int k = 0; k < 60; k++) {
        Inputs in;
        for (auto& t : in.tex) for (auto& v : t) v = any();
        for (auto& c : in.chan) for (auto& v : c) v = any();
        in.spec_s = 0;
        bool apart = false;                 // emboss is only exact while the heights are near each other
        if (all[n].two_heights) for (int i = 0; i < 3; i++) apart |= abs(in.tex[0][i] - in.tex[1][i]) > 127;
        uint8_t want[4], got[3], bg[3], alpha;
        for (int i = 0; i < 3; i++) got[i] = bg[i] = any();
        gx_eval(s, in, want);
        plan_eval(p, in, h.blends, got, &alpha);
        if (h.blends) for (int i = 0; i < 3; i++) want[i] = uint8_t((want[i] * want[3] + bg[i] * (255 - want[3]) + 127) / 255);
        int w = abs(want[3] - alpha);
        for (int i = 0; i < 3; i++) if (abs(want[i] - got[i]) > w) w = abs(want[i] - got[i]);
        int& at = apart ? far_apart : worst;
        if (w > at) at = w;
      }
    }
    printf("%-16s %3d %5d %7d %8d %6d\n", all[n].name, s.num_stages, stages[0], stages[1], far_apart, worst);
    if (worst > 4 || passes != 1) { printf("FAIL %s: %d passes, worst %d of 255\n", all[n].name, passes, worst); fails++; }
  }
  printf("slowest plan here: %.0f microseconds\n%s\n", slowest, fails ? "FAILED" : "all good");
  return fails != 0;
}
