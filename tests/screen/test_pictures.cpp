// From the game's drawing commands to the picture on the screen: made-up scenes go
// through the whole renderer into the simulated 3DS, over several frames, and what
// its screen shows is held against a software GameCube's picture of the same scene.
#include "render.h"
#include "scenes.h"
#include "xd_setups.h"

using namespace scenes;
using namespace painter;
using xd::tex::GxFormat;
namespace gen = xd::tex::gen;

// What gx_fifo.cpp and the system layer do for the renderer in the program.
static std::vector<uint16_t> marks;
static int finishes, drawn;
static int64_t ticks;
void xd_gp_token(uint16_t v, bool) { marks.push_back(v); }
void xd_gp_finish() { finishes++; }
void xd_gp_drawn() { drawn++; }
extern "C" int64_t xd_host_ticks(void) { return ticks; }
extern "C" int xd_time_in(int part) { static int now; const int was = now; now = part; return was; }
extern "C" void xd_progress_line(const char*, const char*) {}
extern "C" void xd_progress_picture(unsigned) {}
extern "C" void xd_host_wait(int64_t until) { ticks = until; chip::finish(); }

static std::vector<char> shader = std::vector<char>(4);
static int polls;

struct Console {
  std::unique_ptr<xdr::Renderer> r = std::make_unique<xdr::Renderer>();
  uint8_t* picture[2];
  explicit Console(size_t commandBytes = 0x80000) {
    C3D_Init(commandBytes);
    xdr::RenderConfig c;
    c.betweenFrames = [] { polls++; };
    if (!r->init(shader.data(), 4, c)) { std::printf("the renderer did not start\n"); std::exit(1); }
    r->screen.black(false);
    for (auto& p : picture) p = gameMemory(std::vector<uint8_t>(64));
  }
  ~Console() { r->exit(); C3D_Fini(); for (auto& p : picture) linearFree(p); }
};

// Ends the picture as the game does, plays it, and shows it once it is finished.
static Difference show(Console& c, Painter& p, int n, int close, const char* name, const uint8_t clear[4]) {
  const std::vector<Rgba> want = p.color;
  const std::vector<bool> unsure = p.unsure;
  Painter::Copy k = {0, 0, 640, 480, false, true, 0, true, c.picture[n & 1], {clear[0], clear[1], clear[2], clear[3]}};
  p.copy(k);
  p.out.bp(0x48, 0x1234);
  // In two pieces, as the end of a layer or of a ring falls anywhere.
  const size_t cut = p.out.b.size() / 3;
  c.r->play(p.out.b.data(), uint32_t(cut));
  c.r->play(p.out.b.data() + cut, uint32_t(p.out.b.size() - cut));
  CHECK(marks.size() == 1 && marks[0] == 0x1234, "the mark at the end was read");
  marks.clear();
  CHECK(c.r->drawing(), "the chip is still at it");
  chip::finish();
  CHECK(!c.r->drawing(), "and now it is done");
  c.r->screen.show(c.picture[n & 1]);
  p.out = Bytes();
  return compare(chip::screen(), want, unsure, close, name);
}

static void report(const char* what, const Difference& d) {
  std::printf("%-28s mean %.2f, worst %3d of 255, %ld of %ld pixels off\n", what, d.mean, d.worst, d.far, d.compared);
}

static void printStats(const xdr::Renderer& r) {
  const auto& s = r.stats;
  std::printf("  %u draws in %u passes, %u plans; left out: plan %u, state %u, texture %u, memory %u; light by processor %u, notes %x\n", s.draws, s.passes, s.plans,
              s.noPlan, s.noState, s.noTexture, s.noMemory, s.lightByProcessor, s.batchNotes);
}

// The room of scene_parts.h, over several frames.
static void room() {
  testName = "room";
  Console c;
  Room s;
  s.written = [&](const void* q, size_t n) { c.r->memoryChanged(q, n); };
  double worst = 0;
  for (int f = 0; f < 6; f++) {
    s.frame(f);
    char name[32];
    std::snprintf(name, sizeof name, "room-%d", f);
    const Difference d = show(c, s.p, f, 10, name, s.sky);
    report(name, d);
    worst = std::max(worst, double(d.far) / double(d.compared));
    if (f) CHECK(d.mean < 1.5 && double(d.far) < 0.01 * double(d.compared), "frame %d is like the GameCube's", f);
  }
  printStats(*c.r);
  const auto& n = c.r->stats;
  CHECK(!n.noPlan && !n.noState && !n.noTexture && !n.noMemory, "nothing was left out");
  CHECK(c.r->front.stats.listHits > 0 && c.r->screen.stats.copies == 6, "lists are kept, and each frame had its copy");
  CHECK(!chip::count.mixed, "no draw takes textures from both kinds of memory (see chip.h)");
  CHECK(polls >= 6, "the program looked after its system once a picture");
}

// Forty materials at a time, each on a quad of its own over a colored ground: the
// game's fixed color set-ups, and made-up ones with up to four textures, which take
// the 3DS several passes. With blending, alpha tests, fog and light among them.
static void materials(int seed) {
  testName = "materials";
  Console c;
  Painter p;
  ref::Rng r(uint32_t(seed) * 977 + 5);
  std::vector<Texture> tex;
  tex.push_back(makeTexture(gen::skin(32, 32, 5), GxFormat::RGBA8));
  tex.push_back(makeTexture(gen::ground(64, 32, 3), GxFormat::RGB565));
  tex.push_back(makeTexture(gen::metal(32, 32, 4), GxFormat::I8));
  tex.push_back(makeTexture(gen::leaves(32, 32, 7), GxFormat::RGB5A3));
  tex.push_back(makeTexture(gen::glow(16, 16), GxFormat::IA8, 2));
  tex.push_back(makeTexture(gen::icon(32, 32), GxFormat::C8, 2));
  int fixed = 0;
  const setups::Setup* all = setups::all(&fixed);
  uint8_t ground[4][4];
  Shape back = quad(640, 480, 3);
  static const uint8_t clear[4] = {0, 0, 0, 255};
  int seen = 0, exact = 0, inexact = 0;
  for (int f = 0; f < 3; f++) {
    p.flat();
    Look plain;
    plain.stages("000r/000r");
    plain.px.z_test = plain.px.z_write = false;
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) back.corners[size_t(i)].clr[k] = ground[i][k] = uint8_t(k == 3 ? 255 : 40 + r.u(150));
    p.place(320, 240, -50);
    p.tag = -1;
    p.draw(back, plain);
    std::string words[40];
    bool loose[40] = {};
    for (int cell = 0; cell < 40; cell++) {
      Look k;
      const bool preset = cell < fixed;
      if (preset) {
        k.tev = setups::make(all[cell]);
        words[cell] = all[cell].name;
      } else {
        static const char* const first[] = {"0tr0/0tr00", "000t/000r0", "rtT0/000r0", "0tr0/000r0"};
        static const char* const next[] = {" 0tp0/000p", " t00p/000p", " ptT0/000p", " 0tp0/0tp0", " r00p/000ps", " 0tp0/000p+", " pt00/000p", " 0ktp/000p"};
        std::string t = first[r.u(4)];
        const int n = 1 + int(r.u(4));
        for (int i = 1; i <= n; i++) {
          std::string e = next[r.u(8)];
          if (e.find('s') == std::string::npos && e.find('t') != std::string::npos) e.insert(10, 1, char('0' + std::min(i, 3))), e.insert(11, i & 1 ? "'1" : "'0");
          t += e;
        }
        k.stages(t.c_str());
        words[cell] = t;
      }
      int maps = 0;
      for (int i = 0; i < k.tev.num_stages; i++) if (k.tev.stage[i].map != 0xFF) maps |= 1 << k.tev.stage[i].map;
      for (int m = 0; m < 4; m++) if (maps >> m & 1) k.map[m] = &tex[r.u(uint32_t(tex.size()))];
      for (auto& q : k.tev.reg) for (auto& v : q) v = int16_t(r.u(256));
      for (auto& q : k.tev.kcolor) for (auto& v : q) v = uint8_t(r.u(256));
      k.channels = 2;
      lamp(k.light);
      if (r.chance(0.5)) k.light.color[0] = {false, true, false, 0, xdgx::GD_NONE, xdgx::GA_NONE};
      k.px.z_test = k.px.z_write = r.chance(0.5);
      const uint32_t mix = r.u(6);
      if (mix < 3) {
        k.px.blend_type = xdgx::GBT_BLEND;
        k.px.src = xdgx::GBF_SRC_ALPHA;
        k.px.dst = mix == 1 ? xdgx::GBF_ONE : xdgx::GBF_INV_SRC_ALPHA;
      }
      if (r.chance(0.3)) { k.px.ac0 = xdgx::GC_GREATER; k.px.ref0 = uint8_t(r.u(200)); k.px.ac_op = xdgx::GAO_AND; }
      const uint8_t clr[4] = {uint8_t(r.u(256)), uint8_t(r.u(256)), uint8_t(r.u(256)), uint8_t(r.u(256))};
      Shape q = quad(0.7, 0.7, 2, clr);
      for (int i = 0; i < 3; i++) q.corners[1].clr[i] = uint8_t(255 - clr[i]);
      p.perspective(0.9, 4.0 / 3, 0.5, 50);
      if (r.chance(0.3)) k.fog = {xdgx::GF_EXP2, 4, 12, {uint8_t(r.u(256)), uint8_t(r.u(256)), uint8_t(r.u(256)), 0}};
      p.place((cell % 8 - 3.5) * 1.05, (2 - cell / 8) * 1.05, -6 - 0.2 * (cell % 3), 0.3, 0.1);
      if (preset && all[cell].two_heights) {
        // The same bumps twice, a little apart: what this set-up is made for.
        k.map[0] = k.map[1] = &tex[2];
        for (Corner& v : q.corners) for (int i = 0; i < 2; i++) v.tex[1][i] = v.tex[0][i] + 0.02;
      }
      p.tag = cell;
      p.draw(q, k);
      seen++;
      xdgx::MatHints hints;
      hints.spec_is_scalar = true;
      hints.blends = mix < 3;
      hints.alpha_unused = xdgx::mat_alpha_unused(k.px);
      xdgx::MatPlan plan;
      xdgx::mat_plan(k.tev, hints, &plan);
      // Where the planner itself says that a material can't come out exactly.
      // In fog a sum of several passes can pass white too.
      loose[cell] = (plan.flags & xdgx::MF_LATE_CLAMP) || (plan.num_passes > 1 && k.fog.type && !(plan.flags & xdgx::MF_OFFSCREEN));
      char more[160];
      std::snprintf(more, sizeof more, " | %d passes, flags %x | blend %d%d%d z %d alpha>%d fog %d", plan.num_passes, plan.flags, k.px.blend_type, k.px.src, k.px.dst, k.px.z_test, k.px.ac0 == xdgx::GC_ALWAYS ? -1 : k.px.ref0, k.fog.type);
      words[cell] += more;
      for (int m = 0; m < 4; m++) if (k.map[m]) words[cell] += std::string(" ") + xd::tex::gxFormatName(k.map[m]->format);
    }
    char name[40];
    std::snprintf(name, sizeof name, "materials-%d-%d", seed, f);
    const std::vector<int> owner = p.owner;
    const Difference d = show(c, p, f, 16, name, clear);
    report(name, d);
    for (int cell = 0; cell < 40; cell++) {
      long n = 0, off = 0;
      for (size_t i = 0; i < owner.size(); i++) if (owner[i] == cell) { n++; off += d.apart[i] > 16; }
      if (loose[cell]) { inexact += off > 0; continue; }
      exact++;
      CHECK(off * 100 <= n, "cell %d: %ld of %ld off: %s", cell, off, n, words[cell].c_str());
    }
    CHECK(d.mean < 2, "materials like the GameCube's");
  }
  printStats(*c.r);
  const auto& s = c.r->stats;
  CHECK(!s.noTexture && !s.noMemory, "nothing was left out for lack of something");
  std::printf("  %d materials: %d right, %d visibly off where the plan says so; plan flags %x, state flags %x\n", seen, exact, inexact, s.planFlags, s.stateFlags);
  CHECK(inexact < 12, "few that can't be right");
  for (int i = 0; i < 8; i++) if (s.planFail[i] || s.stateFail[i]) std::printf("  reason %d: no plan %u, no state %u\n", i, s.planFail[i], s.stateFail[i]);
  for (Texture& q : tex) { linearFree(const_cast<uint8_t*>(q.at)); if (q.tlut) linearFree(const_cast<uint8_t*>(q.tlut)); }
}

// What the game does with copies of the screen, light that the shader can't work
// out, a texture thrown like a shadow, parts of the screen, and other ways to mix.
static void special() {
  testName = "special";
  Console c;
  Painter p;
  Texture skin = makeTexture(gen::skin(32, 32, 5), GxFormat::RGBA8), glow = makeTexture(gen::glow(64, 64), GxFormat::IA8, 0), ground = makeTexture(gen::ground(64, 64, 3), GxFormat::RGB565);
  Texture grey, red, whole, memory = makeTexture(gen::eye(32, 32), GxFormat::RGB565);
  uint8_t* at[3];
  for (auto& a : at) a = gameMemory(std::vector<uint8_t>(320 * 240 * 4, 0x11));
  const uint8_t clear[4] = {90, 90, 90, 255};
  Shape sphere = ball(1, 20, 12), floor = quad(16, 16, 4);
  for (int f = 0; f < 5; f++) {
    p.perspective(0.9, 4.0 / 3, 0.5, 50);
    // A lamp and a spot with every kind of falling off; too many lights for the shader.
    Look body;
    body.channels = 2;
    lamp(body.light);
    body.light.color[0].lights = f & 1 ? 0xFD : 0x05;
    body.light.color[0].attn = xdgx::GA_SPOT;
    for (int i = 2; i < 8; i++) {
      xdgx::GxLight& l = body.light.light[i];
      for (int k = 0; k < 4; k++) l.color[k] = k == i % 3 ? 0.7f : 0.1f;
      l.pos[0] = float(i - 4); l.pos[1] = 2; l.pos[2] = -3;
      l.dir[1] = -0.8f; l.dir[2] = -0.6f;
      l.cosatt[1] = 1; l.distatt[0] = 1; l.distatt[1] = 0.1f; l.distatt[2] = 0.02f;
    }
    body.stages("0tr0/000r0 r00p/000ps");
    body.map[0] = &skin;
    body.cull = 1;
    p.place(-1.5, 0.3, -6, f * 0.4);
    p.draw(sphere, body);
    // The floor, with a round picture thrown onto it from above and its own texture.
    Look lit;
    lit.stages("0tr0/000r0 0Tp0/000p1");
    lit.map[0] = &ground;
    lit.map[1] = &glow;
    p.place(0, -1.4, -8, 0, -M_PI / 2);
    const auto gen1 = p.view.gen[1];
    p.view.gen[1].src = 0; p.view.gen[1].stq = p.view.gen[1].abc = true;
    p.view.texRow[1] = 30;
    // Across the floor, with a divisor that changes along it.
    const double m[3][4] = {{0.2, 0.04, 0, 0.7 + 0.1 * f}, {0, 0.24, 0, 0.2}, {0, 0.08, 0, 1.2}};
    memcpy(p.view.pos[30], m, sizeof m);
    p.draw(floor, lit);
    p.view.gen[1] = gen1;
    p.view.texRow[1] = 60;
    // Copies: of the whole picture, of a part as brightness, of a part as color, and
    // from f = 2 on the last one with its colors asked for in another order.
    p.copy({0, 0, 640, 480, true, false, 4, false, at[0], {0, 0, 0, 255}}, &whole);
    p.copy({160, 128, 128, 128, false, false, 1, false, at[1], {0, 0, 0, 255}}, &grey);
    p.copy({192, 160, 160, 96, false, true, 6, false, at[2], {200, 40, 10, 255}}, &red);
    p.flat();
    Look flat;
    flat.px.z_test = flat.px.z_write = false;
    Look a = flat;
    a.stages("000t/000t0");
    a.map[0] = &whole;
    p.place(520, 101, -50);
    p.draw(quad(200, 150), a);
    Look b = flat;
    b.stages("0tr0/000r0");
    b.map[0] = &grey;
    p.place(80, 80, -50);
    p.draw(quad(128, 128, 1), b);
    Look d = flat;
    d.stages(f < 2 ? "000t/000t0" : "000t/000t0A");
    if (f >= 2) for (int i = 0; i < 4; i++) d.tev.swap[1][i] = uint8_t(f == 4 ? 0 : (i + 1) % 3);
    if (f >= 2) d.tev.swap[1][3] = 3;
    d.map[0] = &red;
    p.place(500, 300, -50);
    p.draw(quad(160, 96), d);
    // A window: a scissor would do, but the game sets a small view.
    p.view.vx = 24; p.view.vy = 300; p.view.vw = 200; p.view.vh = 150;
    p.draw(quad(640, 480, 5), a);
    p.view.vx = p.view.vy = 0; p.view.vw = 640; p.view.vh = 480;
    // Taking away, and multiplying what is there.
    Look e = flat;
    e.stages("0tr0/000r0");
    e.map[0] = &skin;
    e.px.blend_type = f & 1 ? xdgx::GBT_SUBTRACT : xdgx::GBT_BLEND;
    e.px.src = xdgx::GBF_OTHER_COLOR; e.px.dst = xdgx::GBF_ZERO;
    p.place(330, 400, -50);
    p.draw(quad(120, 120, 2), e);
    // The memory of the first copy now gets a picture from the disc.
    if (f == 3) {
      const size_t n = 32 * 32 * 2;
      std::vector<uint8_t> commands;
      commands.swap(p.out.b);
      c.r->play(commands.data(), uint32_t(commands.size()));
      memcpy(at[0], memory.at, n);
      c.r->memoryChanged(at[0], n);
      Texture now = memory;
      now.at = at[0];
      Look g = flat;
      g.stages("000t/000t0");
      g.map[0] = &now;
      p.place(330, 60, -50);
      p.draw(quad(64, 64), g);
    }
    char name[32];
    std::snprintf(name, sizeof name, "special-%d", f);
    const Difference x = show(c, p, f, 14, name, clear);
    report(name, x);
    if (f) CHECK(x.mean < 1.5 && double(x.far) < 0.004 * double(x.compared), "frame %d is like the GameCube's", f);
  }
  printStats(*c.r);
  const auto& s = c.r->stats;
  CHECK(!s.noPlan && !s.noState && !s.noTexture && !s.noMemory, "nothing was left out");
  CHECK(s.lightByProcessor > 0, "the processor did some of the light");
  CHECK(c.r->screen.stats.copies == 15 && c.r->screen.stats.reorders >= 2 && !c.r->screen.stats.copiesRefused, "copies, %u in another order", c.r->screen.stats.reorders);
  for (auto& a : at) linearFree(a);
  for (Texture* q : {&skin, &glow, &ground, &memory}) linearFree(const_cast<uint8_t*>(q->at));
}

// More draws than the memory for the chip's commands holds, as in the game's opening. The same
// picture comes out whether its commands are in one list or in many, and whether the chip gets
// them at the end or, for lack of memory, has to do a part first.
static chip::Shown crowd(const char* how, size_t first, uint32_t pieceWords, bool noMemory) {
  Texture skin = makeTexture(gen::skin(64, 64, 5), GxFormat::RGBA8), leaves = makeTexture(gen::leaves(32, 32, 7), GxFormat::RGB5A3);
  static const uint8_t clear[4] = {10, 90, 30, 255};
  Console c(first);
  c.r->gpu.commands.pieceWords = pieceWords;
  Painter p;
  ref::Rng r(7);
  chip::Shown last;
  const int across = 60, down = 45;
  for (int f = 0; f < 3; f++) {
    p.perspective(1.0, 4.0 / 3, 1, 600);
    for (int i = 0; i < across * down; i++) {
      Look k;
      k.stages(i % 3 ? "000t/000t0" : "000r/000r");
      k.map[0] = i % 3 == 1 ? &skin : &leaves;
      if (i % 5 < 3) k.fog = {xdgx::GF_LINEAR, float(20 + 10 * (i % 5)), 500, {uint8_t(i % 7 * 30), 80, 120, 0}};
      if (i % 11 == 0) k.px.blend_type = xdgx::GBT_BLEND, k.px.src = xdgx::GBF_SRC_ALPHA, k.px.dst = xdgx::GBF_ONE;
      Shape s = quad(3.4f, 3.4f, 3);
      for (auto& corner : s.corners) for (int n = 0; n < 4; n++) corner.clr[n] = uint8_t(60 + r.u(190));
      p.place((float(i % across) - 29.5f) * 3, (float(i / across) - 22) * 3, -130 - float(i % 13), float(i * 7 % 90) * 0.01);
      p.draw(s, k);
    }
    const long frames = chip::count.frames;
    if (noMemory && f == 2) c.r->gpu.commands.exit(), sim::resetLinearLimit(sim::linearBytes);
    char name[32];
    std::snprintf(name, sizeof name, "crowd-%d", f);
    const Difference d = show(c, p, f, 14, name, clear);
    sim::resetLinearLimit(-1);
    last = chip::screen();
    const auto& m = c.r->gpu.commands.most;
    std::printf("  %-28s %5.0f KB in %u lists, %ld frames, waited %u times; %ld pixels off\n", how, m.words / 256.0, m.lists, chip::count.frames - frames, m.waits, d.far);
    if (f) CHECK(d.mean < 1.5 && double(d.far) < 0.02 * double(d.compared), "%s, frame %d is like the GameCube's, %ld pixels off", how, f, d.far);
  }
  const auto& s = c.r->stats;
  CHECK(!s.noPlan && !s.noState && !s.noTexture && !s.noMemory && s.draws == 3u * across * down, "%s: nothing was left out of %u draws", how, s.draws);
  for (Texture* q : {&skin, &leaves}) linearFree(const_cast<uint8_t*>(q->at));
  return last;
}

static void lists() {
  testName = "lists";
  const chip::Shown one = crowd("one large list", 8 << 20, 0x10000, false);
  const struct { const char* how; size_t first; uint32_t piece; bool noMemory; } ways[] = {
      {"as the program has it", 0x80000, 0x10000, false}, {"small pieces", 0x10000, 0x4000, false},
      {"more pieces than the queue", 0x10000, 0x1000, false}, {"no memory for a second piece", 0x40000, 0x10000, true}};
  for (const auto& w : ways) {
    const chip::Shown other = crowd(w.how, w.first, w.piece, w.noMemory);
    long differ = 0;
    for (size_t i = 0; i < one.px.size() && i < other.px.size(); i++) differ += memcmp(&one.px[i], &other.px[i], 4) != 0;
    CHECK(one.set && other.set && !differ, "%s: %ld pixels differ from those of one list", w.how, differ);
  }
}

// Too little of something: what can't be drawn is left out and counted, nothing
// breaks, and with enough again the picture is right.
static void limits() {
  testName = "limits";
  Texture skin = makeTexture(gen::skin(64, 64, 5), GxFormat::RGBA8);
  const uint8_t clear[4] = {10, 90, 30, 255};
  Look plain;
  plain.stages("000t/000t0");
  plain.map[0] = &skin;
  plain.px.z_test = plain.px.z_write = false;
  std::vector<uint8_t*> places;
  for (int i = 0; i < 12; i++) places.push_back(gameMemory(std::vector<uint8_t>(64)));
  {
    Console c;
    Painter p;
    const auto simple = [&](int f, const char* name) {
      p.flat();
      p.place(320, 240, -50);
      p.draw(quad(400, 300), plain);
      return show(c, p, f, 10, name, clear);
    };
    simple(0, "limits-0");
    CHECK(simple(1, "limits-1").far == 0, "a plain picture");

    // More large copies in one frame than video memory has room for, then the first again.
    std::vector<Texture> shots(places.size());
    p.flat();
    p.place(320, 240, -50);
    p.draw(quad(400, 300), plain);
    for (size_t i = 0; i < places.size(); i++) p.copy({0, 0, 640, 480, true, false, 4, false, places[i], {0, 0, 0, 255}}, &shots[i]);
    Look a = plain;
    a.map[0] = &shots[0];
    p.place(100, 100, -50);
    p.draw(quad(100, 80), a);
    simple(2, "limits-2");
    CHECK(c.r->screen.stats.copiesRefused > 0 && c.r->screen.stats.videoMemoryFull > 0, "copies refused: %u", c.r->screen.stats.copiesRefused);
    // Over several frames the old ones make room.
    const uint32_t before = c.r->screen.stats.copiesRefused;
    for (size_t i = 0; i < places.size(); i++) {
      p.flat();
      p.place(320, 240, -50);
      p.draw(quad(400, 300), plain);
      p.copy({0, 0, 640, 480, true, false, 4, false, places[i], {0, 0, 0, 255}}, &shots[i]);
      a.map[0] = &shots[i];
      p.place(100, 100, -50);
      p.draw(quad(100, 80), a);
      const Difference d = show(c, p, int(i) + 3, 10, "limits-3", clear);
      CHECK(d.far == 0, "copy %zu is seen, %ld pixels off", i, d.far);
    }
    CHECK(c.r->screen.stats.copiesRefused == before && c.r->screen.stats.copiesDropped > 0, "each had its place");

    // No memory for a frame's data.
    sim::resetLinearLimit(sim::linearBytes);
    simple(21, "limits-5");
    sim::resetLinearLimit(-1);
    // A movie's texture is needed by the frame that is open: waiting for it sends what
    // there is, and the picture goes on in a new frame.
    static uint8_t texels[128];
    p.flat();
    p.place(320, 240, -50);
    p.draw(quad(400, 300), plain);
    c.r->play(p.out.b.data(), uint32_t(p.out.b.size()));
    p.out = Bytes();
    c.r->keepForFrame(texels);
    const uint32_t frames = c.r->stats.frames;
    c.r->waitFor(texels + 1);
    CHECK(c.r->stats.frames == frames, "nothing to wait for");
    c.r->waitFor(texels);
    CHECK(c.r->stats.frames == frames + 1 && chip::idle(), "the chip has done it");
    p.place(330, 250, -50);
    p.draw(quad(100, 100), plain);
    const Difference d = show(c, p, 22, 10, "limits-6", clear);
    CHECK(d.far == 0, "a picture in two frames, %ld pixels off", d.far);
    // And by one that is still being drawn.
    p.copy({0, 0, 640, 480, false, true, 0, true, c.picture[1], {0, 0, 0, 255}});
    c.r->play(p.out.b.data(), uint32_t(p.out.b.size()));
    c.r->keepForFrame(texels);
    p.out = Bytes();
    CHECK(c.r->drawing(), "on its way");
    c.r->waitFor(texels);
    CHECK(!c.r->drawing(), "waited for");

    // Broken off in the middle of a command: the next picture starts clean.
    p = Painter();
    p.flat();
    p.place(320, 240, -50);
    p.draw(quad(400, 300), plain);
    c.r->play(p.out.b.data(), uint32_t(p.out.b.size()) - 40);
    p.out = Bytes();
    c.r->abort();
    p.copy({0, 0, 640, 480, false, true, 0, true, c.picture[1], {clear[0], clear[1], clear[2], 255}});
    c.r->play(p.out.b.data(), uint32_t(p.out.b.size()));
    p.out = Bytes();
    CHECK(simple(24, "limits-7").far == 0, "right again");
    // Black, and back.
    c.r->screen.black(true);
    const chip::Shown dark = chip::screen();
    CHECK(dark.set && !dark.px[120 * 400 + 200].r && !dark.px[120 * 400 + 200].g, "black");
    c.r->screen.black(false);
    CHECK(chip::screen().px[120 * 400 + 200].r || chip::screen().px[120 * 400 + 200].g, "and seen again");
  }
  for (uint8_t* q : places) linearFree(q);
  linearFree(const_cast<uint8_t*>(skin.at));
}

int main(int argc, char** argv) {
  if (argc < 3 || !sim::loadShader(argv[1])) { std::printf("usage: test_pictures graphics.v.pica room | materials N | ...\n"); return 2; }
  std::printf("shader: %d instructions\n", sim::instructions);
  console();
  const std::string what = argv[2];
  if (what == "room") room();
  else if (what == "limits") limits();
  else if (what == "lists") lists();
  else if (what == "special") special();
  else if (what == "materials") materials(argc > 3 ? atoi(argv[3]) : 0);
  CHECK(sim::linearBytes == 0, "%ld bytes were not given back", sim::linearBytes);
  CHECK(chip::videoMemoryInUse == 0, "%zu bytes of video memory were not given back", chip::videoMemoryInUse);
  return result();
}
