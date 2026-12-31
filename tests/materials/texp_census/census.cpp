// Runs the game's material compiler over a stated set of material descriptions,
// keeps the distinct TEV states it produces, plans each one for the PICA and
// draws both on random inputs.
//
// usage: census SET [WORKERS] [SAMPLES]      SET = plain, one, two, three, many, custom, runtime
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "drive.h"
#include "mat_sim.h"
using namespace matsim;

// Material description bits (documented in the game's headers; our spelling).
constexpr uint32_t
  RM_CONST = 1, RM_VTX = 2, RM_BOTH = 3, RM_LIT = 4, RM_SPEC = 8, RM_AMAT = 1 << 13, RM_AVTX = 2 << 13, RM_ABOTH = 3 << 13, RM_SHADOW = 1u << 26,
  LM_DIFF = 0x10, LM_SPEC = 0x20, LM_AMB = 0x40, LM_EXT = 0x80, TX_BUMP = 1u << 24;

struct Key {
  MatGxState gx; uint8_t projective; uint8_t pad[3];
  bool operator<(const Key& o) const { return memcmp(this, &o, sizeof *this) < 0; }
};
struct Info { uint64_t count; DriveMat ex; int stages, tex; };
static std::map<Key, Info> found;
static uint64_t mismatches = 0, unplanned = 0;   // over all the plans asked for
static uint64_t runs = 0, asserted = 0, past16 = 0;
static std::map<std::string, uint64_t> why;
static DriveOut dout;
static int sample_count = 1200000;     // materials tried by the sampled sets (CENSUS_COUNT)

static thread_local uint32_t rng = 12345;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng % n; }

static void base(DriveMat& m) {
  memset(&m, 0, sizeof m);
  const uint8_t d[4] = {200, 150, 100, 255}, s[4] = {90, 70, 60, 255}, mod[4] = {120, 135, 110, 240}, ch[4] = {2, 0, 1, 3};
  memcpy(m.diffuse, d, 4); memcpy(m.specular, s, 4); memcpy(m.modulate, mod, 4); memcpy(m.channels, ch, 4);
  m.alpha = 0.8f;
  for (int i = 0; i < 12; i++) m.tex[i].blending = 0.2f + 0.07f * i;
}

static void run(const DriveMat& m) {
  runs++;
  if (!drive_material(&m, &dout)) { asserted++; why[std::string(dout.fail) + " (line " + std::to_string(dout.fail_line) + ")"]++; return; }
  if (dout.stages_raw > MAT_GX_MAX_STAGES) { past16++; return; }
  static Key k; memset(&k, 0, sizeof k);
  k.gx = dout.gx;
  mat_canonicalize(&k.gx);
  for (int i = 0; i < 8; i++) if (dout.tex_kind[i] == 3) k.projective |= uint8_t(1 << i);
  auto it = found.find(k);
  if (it == found.end()) found.emplace(k, Info{1, m, dout.stages_raw, dout.tex_bound});
  else { it->second.count++; if (m.num_tex < it->second.ex.num_tex) it->second.ex = m; }
}

// Alpha handling left at "same as colour" (0) is one of the listed four, and
// diffuse source 0 means 1; both are kept out as duplicates.
static const uint32_t DIFF[3] = {RM_CONST, RM_VTX, RM_BOTH}, ALPHA[3] = {RM_AMAT, RM_AVTX, RM_ABOTH};
static uint32_t mode(int i) { return DIFF[i % 3] | ALPHA[i / 3 % 3] | (i / 9 & 1 ? RM_LIT : 0) | (i / 18 & 1 ? RM_SPEC : 0); }
enum { MODES = 36, TEXKINDS = 7 * 8 * 7 };
// lightmaps {diffuse, specular, ext} non-empty x 8 colour x 7 alpha operators
static uint32_t texkind(int i) {
  uint32_t lm = 1 + i % 7, cm = 1 + i / 7 % 8, am = 1 + i / 56 % 7;
  return (lm & 1 ? LM_DIFF : 0) | (lm & 2 ? LM_SPEC : 0) | (lm & 4 ? LM_EXT : 0) | cm << 16 | am << 20;
}

static void add_env(DriveMat& m, int kind) {          // the game's runtime environment map
  static const uint32_t f[2] = {4u << 16, 3u << 16};
  m.tex[m.num_tex].flags = LM_EXT | 1 | f[kind];
  m.num_tex++;
}

static void enumerate(const std::string& set, int w, int nw) {
  DriveMat m;
  uint64_t at = 0;
  auto mine = [&] { return int(at++ % uint64_t(nw)) == w; };
  if (set == "one") {              // 0 or 1 texture, everything else exhaustive
    for (int md = 0; md < MODES; md++) for (int sh = 0; sh < 3; sh++) for (int ext = 0; ext < 4; ext++) for (int env = 0; env < 3; env++)
      for (int t = -1; t < TEXKINDS; t++) for (int bump = 0; bump < (t < 0 ? 1 : 2); bump++) {
        if (!mine()) continue;
        base(m); m.rendermode = mode(md) | RM_SHADOW; m.num_shadow = sh; m.ext = ext;
        if (t >= 0) { m.num_tex = 1; m.tex[0].flags = texkind(t) | (bump ? TX_BUMP : 0); }
        if (env) add_env(m, env - 1);
        run(m);
      }
  } else if (set == "plain") {     // 0 or 1 texture, nothing the game adds while running
    for (int md = 0; md < MODES; md++) for (int t = -1; t < TEXKINDS; t++) {
      if (!mine()) continue;
      base(m); m.rendermode = mode(md);
      if (t >= 0) { m.num_tex = 1; m.tex[0].flags = texkind(t); }
      run(m);
    }
  } else if (set == "two") {       // 2 textures, exhaustive
    for (int md = 0; md < MODES; md++) for (int a = 0; a < TEXKINDS; a++) for (int b = 0; b < TEXKINDS; b++) {
      if (!mine()) continue;
      base(m); m.rendermode = mode(md); m.num_tex = 2; m.tex[0].flags = texkind(a); m.tex[1].flags = texkind(b);
      run(m);
    }
  } else if (set == "three" || set == "many") {   // sampled
    rng = 777 + uint32_t(w) * 7919;
    const int n = sample_count;
    for (int i = w; i < n; i += nw) {
      base(m); m.rendermode = mode(int(rnd(MODES)));
      m.num_tex = set == "three" ? 3 : 4 + int(rnd(5));
      for (int t = 0; t < m.num_tex; t++) m.tex[t].flags = texkind(int(rnd(TEXKINDS)));
      if (set == "many") for (int t = 0; t < m.num_tex; t++) if (rnd(2)) { uint32_t& f = m.tex[t].flags; f &= ~(uint32_t)0xF0; f |= (uint32_t[]){LM_DIFF, LM_SPEC, LM_EXT}[rnd(3)]; }
      run(m);
    }
  } else if (set == "runtime") {   // 0..2 single-use textures with everything the game adds while running
    static const uint32_t lm[3] = {LM_DIFF, LM_SPEC, LM_EXT};
    for (int md = 0; md < MODES; md++) for (int nt = 0; nt < 3; nt++) for (int ext = 0; ext < 4; ext++) for (int env = 0; env < 3; env++) for (int sh = 0; sh < 3; sh++) {
      int combos = nt == 0 ? 1 : nt == 1 ? 168 : 168 * 168;
      for (int c = 0; c < combos; c++) {
        if (!mine()) continue;
        base(m); m.rendermode = mode(md) | RM_SHADOW; m.num_shadow = sh; m.ext = ext; m.num_tex = nt;
        int x = c;
        for (int t = 0; t < nt; t++, x /= 168) m.tex[t].flags = lm[x % 168 % 3] | (1u + x % 168 / 3 % 8) << 16 | (1u + x % 168 / 24) << 20;
        if (env) add_env(m, env - 1);
        run(m);
      }
    }
  } else if (set == "custom") {    // per-texture custom combiners, sampled
    rng = 999 + uint32_t(w) * 104729;
    for (int i = w; i < sample_count; i += nw) {
      base(m); m.rendermode = mode(int(rnd(MODES)));
      m.num_tex = 1 + int(rnd(2));
      for (int t = 0; t < m.num_tex; t++) {
        DriveTex& x = m.tex[t]; x.flags = texkind(int(rnd(TEXKINDS)));
        if (t && rnd(2)) continue;
        x.has_tev = 1; DriveTev& v = x.tev;
        v.on_color = uint8_t(rnd(4) != 0); v.on_alpha = uint8_t(rnd(2));
        v.cop = uint8_t(rnd(2)); v.aop = uint8_t(rnd(2));
        v.cbias = uint8_t(rnd(2) ? 0 : rnd(3)); v.abias = uint8_t(rnd(2) ? 0 : rnd(3));
        v.cscale = uint8_t(rnd(2) ? 0 : rnd(4)); v.ascale = uint8_t(rnd(2) ? 0 : rnd(4));
        v.cclamp = v.aclamp = 1;
        static const uint8_t cc[14] = {8, 9, 12, 13, 15, 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88}, ca[8] = {4, 7, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45};
        for (int j = 0; j < 4; j++) { v.c[j] = cc[rnd(14)]; v.a[j] = ca[rnd(8)]; }
        for (int j = 0; j < 4; j++) { v.konst[j] = uint8_t(40 + 50 * j + t); v.tev0[j] = uint8_t(30 + 41 * j + t); v.tev1[j] = uint8_t(250 - 37 * j - t); }
      }
      run(m);
    }
  } else { fprintf(stderr, "unknown set\n"); exit(2); }
}

// ---------------------------------------------------------- planning + check

struct Tally {
  uint64_t states = 0, ok = 0, fail[6] = {0}, passes[8] = {0}, stage1[7] = {0}, offscreen = 0, clampflag = 0, hist[6] = {0}, bad = 0, flagprod = 0;
  uint64_t weight = 0, weight1 = 0;
  int worst = 0;
};

static int gain(const MatGxState& s) {
  int gc = 1, ga = 1;
  for (int n = 0; n < s.num_stages; n++) { if (s.stage[n].c.scale < 3) gc <<= s.stage[n].c.scale; if (s.stage[n].a.scale < 3) ga <<= s.stage[n].a.scale; }
  return gc > ga ? gc : ga;
}

// signed_low: only report how much darker the plan is than GX (for sums that
// may legitimately finish brighter).
static int check(const Key& k, const MatHints& h, const MatPlan& p, int samples, bool signed_low = false) {
  int w = 0;
  for (int n = 0; n < samples; n++) {
    Inputs in;
    for (auto& t : in.tex) for (auto& v : t) v = uint8_t(rnd(4) ? rnd(256) : rnd(2) * 255);
    for (auto& t : in.chan) for (auto& v : t) v = uint8_t(rnd(4) ? rnd(256) : rnd(2) * 255);
    in.spec_s = uint8_t(rnd(256));
    if (h.spec_is_scalar) for (int i = 0; i < 3; i++) in.chan[1][i] = q8(h.spec_tint[i] * in.spec_s / 255.f);
    uint8_t want[4], got[3] = {uint8_t(rnd(256)), uint8_t(rnd(256)), uint8_t(rnd(256))}, bg[3], a;
    memcpy(bg, got, 3);
    gx_eval(k.gx, in, want); plan_eval(p, in, h.blends, got, &a);
    if (h.blends) for (int i = 0; i < 3; i++) want[i] = uint8_t((want[i] * want[3] + bg[i] * (255 - want[3]) + 127) / 255);
    for (int i = 0; i < 3; i++) w = std::max(w, signed_low ? want[i] - got[i] : abs(want[i] - got[i]));
    if (!h.alpha_unused) w = std::max(w, abs(want[3] - a));
  }
  return w;
}

static void describe(const DriveMat& m) {
  printf("    e.g. mode %08x, %d shadow, ext %d, textures:", m.rendermode, m.num_shadow, m.ext);
  for (int i = 0; i < m.num_tex; i++) printf(" %08x%s", m.tex[i].flags, m.tex[i].has_tev ? "+custom" : "");
  printf("\n");
}

// How many distinct states are planned and checked; larger sets are thinned out
// evenly and the output says so.
static size_t plan_max = 400000;
static int plan_threads = 4;

struct Slice { Tally t; const Info *failex = nullptr, *longex = nullptr; int longp = 3; std::vector<std::pair<const Info*, int>> bad; };

static void plan_slice(const std::vector<const std::pair<const Key, Info>*>& all, size_t at, MatHints h, int samples, bool lamp, Slice* o) {
  Tally& t = o->t;
  for (size_t n = at; n < all.size(); n += size_t(plan_threads)) {
    const auto& e = *all[n];
    t.states++; t.weight += e.second.count;
    h.projective_maps = lamp ? e.first.projective : 0;
    MatPlan p;
    if (!mat_plan(e.first.gx, h, &p)) { t.fail[p.fail]++; if (!o->failex || e.second.stages < o->failex->stages) o->failex = &e.second; continue; }
    t.ok++; t.passes[p.num_passes]++;
    if (p.num_passes > o->longp || (p.num_passes == o->longp && o->longex && e.second.stages < o->longex->stages)) { o->longp = p.num_passes; o->longex = &e.second; }
    if (p.num_passes == 1) { t.stage1[p.pass[0].num_stages]++; t.weight1 += e.second.count; }
    if (p.flags & MF_OFFSCREEN) t.offscreen++;
    if (p.flags & MF_VERTEX_PRODUCT) t.flagprod++;
    int w = check(e.first, h, p, samples);
    if (p.flags & (MF_EARLY_CLAMP | MF_LATE_CLAMP)) {
      t.clampflag++;
      if (p.flags & MF_EARLY_CLAMP) continue;
      w = check(e.first, h, p, samples, true);           // never darker than GX
      if (w > 12 + 4 * gain(e.first.gx)) { t.bad++; o->bad.push_back({&e.second, w}); }
      continue;
    }
    t.hist[w <= 1 ? 0 : w <= 2 ? 1 : w <= 4 ? 2 : w <= 8 ? 3 : w <= 16 ? 4 : 5]++;
    t.worst = std::max(t.worst, w);
    if (w > 12 + 4 * gain(e.first.gx)) { t.bad++; o->bad.push_back({&e.second, w}); }
  }
}

static void plan_all(const char* name, MatHints h, int samples, bool lamp = false) {
  const size_t step = found.size() <= plan_max ? 1 : (found.size() + plan_max - 1) / plan_max;
  std::vector<const std::pair<const Key, Info>*> all;
  size_t n = 0;
  for (auto& e : found) if (n++ % step == 0) all.push_back(&e);
  std::vector<Slice> part(static_cast<size_t>(plan_threads));
  std::vector<std::thread> run;
  for (size_t i = 0; i < part.size(); i++) run.emplace_back(plan_slice, std::cref(all), i, h, samples, lamp, &part[i]);
  for (auto& r : run) r.join();
  Tally t; const Info *failex = nullptr, *longex = nullptr; int longp = 3, shown = 0;
  for (Slice& s : part) {
    const Tally& u = s.t;
    t.states += u.states; t.ok += u.ok; t.offscreen += u.offscreen; t.clampflag += u.clampflag; t.bad += u.bad; t.flagprod += u.flagprod;
    for (int i = 0; i < 6; i++) { t.fail[i] += u.fail[i]; t.hist[i] += u.hist[i]; }
    for (int i = 0; i < 8; i++) t.passes[i] += u.passes[i];
    for (int i = 0; i < 7; i++) t.stage1[i] += u.stage1[i];
    t.worst = std::max(t.worst, u.worst);
    if (s.failex && (!failex || s.failex->stages < failex->stages)) failex = s.failex;
    if (s.longex && (s.longp > longp || (s.longp == longp && (!longex || s.longex->stages < longex->stages)))) { longp = s.longp; longex = s.longex; }
    for (auto& b : s.bad) if (shown++ < 3) { printf("    MISMATCH %d of 255\n", b.second); describe(b.first->ex); }
  }
  mismatches += t.bad;
  unplanned += t.states - t.ok;
  if (step > 1) printf("  (every %zuth state: %zu of %zu)\n", step, all.size(), found.size());
  static const char* why_s[] = {"", "comparison op", "too many stages", "too many textures", "vertex colours", "internal"};
  printf("  %-34s one pass %llu, two %llu, three %llu, four+ %llu, no plan %llu", name, (unsigned long long)t.passes[1], (unsigned long long)t.passes[2], (unsigned long long)t.passes[3], (unsigned long long)(t.passes[4] + t.passes[5] + t.passes[6]), (unsigned long long)(t.states - t.ok));
  for (int i = 1; i < 6; i++) if (t.fail[i]) printf(" [%s %llu]", why_s[i], (unsigned long long)t.fail[i]);
  printf("\n    one-pass stage counts 1..6:"); for (int i = 1; i <= 6; i++) printf(" %llu", (unsigned long long)t.stage1[i]);
  printf("; offscreen %llu; vertex-product %llu\n    error per state <=1:%llu <=2:%llu <=4:%llu <=8:%llu <=16:%llu more:%llu (worst %d); clamp-flagged %llu; mismatches %llu\n", (unsigned long long)t.offscreen, (unsigned long long)t.flagprod, (unsigned long long)t.hist[0], (unsigned long long)t.hist[1], (unsigned long long)t.hist[2], (unsigned long long)t.hist[3], (unsigned long long)t.hist[4], (unsigned long long)t.hist[5], t.worst, (unsigned long long)t.clampflag, (unsigned long long)t.bad);
  if (longex) { printf("    most passes, %d (%d GX stages):\n", longp, longex->stages); describe(longex->ex); }
  if (failex) { printf("    smallest without a plan (%d GX stages):\n", failex->stages); describe(failex->ex); }
}

int main(int argc, char** argv) {
  std::string set = argc > 1 ? argv[1] : "one";
  int nw = argc > 2 ? atoi(argv[2]) : 4, samples = argc > 3 ? atoi(argv[3]) : 40;
  if (const char* e = getenv("CENSUS_PLAN_MAX")) plan_max = strtoull(e, nullptr, 0);
  if (const char* e = getenv("CENSUS_COUNT")) sample_count = atoi(e);
  plan_threads = nw;
  drive_init();
  // the game code keeps its state in globals, so work is shared between processes
  std::vector<FILE*> rd;
  for (int w = 0; w < nw; w++) {
    int fd[2]; if (pipe(fd)) return 2;
    if (fork() == 0) {
      close(fd[0]);
      drive_init();
      enumerate(set, w, nw);
      FILE* f = fdopen(fd[1], "wb");
      uint64_t head[4] = {runs, asserted, past16, found.size()};
      fwrite(head, sizeof head, 1, f);
      for (auto& e : found) { fwrite(&e.first, sizeof(Key), 1, f); fwrite(&e.second, sizeof(Info), 1, f); }
      uint64_t n = why.size(); fwrite(&n, sizeof n, 1, f);
      for (auto& e : why) { char b[256] = {0}; snprintf(b, sizeof b, "%s", e.first.c_str()); fwrite(b, 256, 1, f); fwrite(&e.second, 8, 1, f); }
      fclose(f); _exit(0);
    }
    close(fd[1]); rd.push_back(fdopen(fd[0], "rb"));
  }
  for (FILE* f : rd) {
    uint64_t head[4]; if (fread(head, sizeof head, 1, f) != 1) { fprintf(stderr, "a worker died\n"); return 2; }
    runs += head[0]; asserted += head[1]; past16 += head[2];
    for (uint64_t i = 0; i < head[3]; i++) {
      static Key k; static Info v;
      if (fread(&k, sizeof k, 1, f) != 1 || fread(&v, sizeof v, 1, f) != 1) return 2;
      auto it = found.find(k); if (it == found.end()) found.emplace(k, v); else { it->second.count += v.count; if (v.ex.num_tex < it->second.ex.num_tex) it->second.ex = v.ex; }
    }
    uint64_t n = 0; if (fread(&n, 8, 1, f) != 1) return 2;
    for (uint64_t i = 0; i < n; i++) { char b[256]; uint64_t c; if (fread(b, 256, 1, f) != 1 || fread(&c, 8, 1, f) != 1) return 2; why[b] += c; }
  }
  while (wait(nullptr) > 0) {}

  printf("== set %s: %llu materials compiled, %llu stopped by the game's own checks, %llu past 16 stages, %zu distinct TEV states\n", set.c_str(), (unsigned long long)runs, (unsigned long long)asserted, (unsigned long long)past16, found.size());
  for (auto& e : why) printf("  game check: %s x%llu\n", e.first.c_str(), (unsigned long long)e.second);
  std::map<int, std::pair<int, uint64_t>> by_tex; std::map<int, uint64_t> by_stage;
  int maxs = 0, two_chan = 0, regs = 0, texmax = 0; const Info* top = nullptr;
  for (auto& e : found) {
    auto& b = by_tex[e.second.tex]; b.first = std::max(b.first, e.second.stages); b.second++;
    by_stage[e.second.stages]++;
    if (e.second.stages > maxs) { maxs = e.second.stages; top = &e.second; }
    texmax = std::max(texmax, e.second.tex);
    bool c0 = false, c1 = false, r = false;
    for (int i = 0; i < e.first.gx.num_stages; i++) { auto& s = e.first.gx.stage[i]; c0 |= s.chan == 4; c1 |= s.chan == 5; r |= s.c.out || s.a.out; }
    two_chan += c0 && c1; regs += r;
  }
  printf("  most GX stages: %d\n", maxs); if (top) describe(top->ex);
  printf("  by textures bound:"); for (auto& e : by_tex) printf(" %d tex: max %d stages, %llu states;", e.first, e.second.first, (unsigned long long)e.second.second);
  printf("\n  states by GX stage count:"); for (auto& e : by_stage) printf(" %d:%llu", e.first, (unsigned long long)e.second);
  printf("\n  states using both colour channels: %d; states writing extra colour registers: %d\n", two_chan, regs);

  MatHints h;
  plan_all("opaque, no lighting hints", h, samples);
  h.alpha_unused = true;
  plan_all("the same, alpha not needed", h, samples);
  h.spec_from_fragment_light = true;
  plan_all("  and fragment-lit specular", h, samples);
  h = MatHints(); h.spec_is_scalar = true; h.spec_tint[0] = 1; h.spec_tint[1] = 0.9f; h.spec_tint[2] = 0.7f;
  plan_all("opaque, one specular light colour", h, samples);
  h = MatHints(); h.spec_from_fragment_light = true;
  plan_all("opaque, fragment-lit specular", h, samples);
  h = MatHints(); h.blends = true;
  plan_all("translucent, no lighting hints", h, samples);
  h = MatHints();
  plan_all("opaque, shadows cast by a lamp", h, samples, true);
  // Larger sets have a few materials without a plan, or that stop the game's own
  // compiler; the plain set has none of either.
  const bool sound = runs && !found.empty() && !mismatches && (set != "plain" || (!asserted && !past16 && !unplanned));
  printf(sound ? "passed\n" : "FAILED: %llu mismatches, %llu without a plan\n", (unsigned long long)mismatches, (unsigned long long)unplanned);
  return sound ? 0 : 1;
}
