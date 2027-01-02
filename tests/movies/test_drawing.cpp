// A movie's picture all the way to the screen: our own film through the decoder,
// the call of the game's movie player that draws, the port's geometry, material and
// texture code, and from there into a simulated 3DS. What that would show, pixel by pixel,
// is held against the film's own pictures, placed by plain arithmetic.
//
// The pixel side of the simulated 3DS is written here: which pixels a triangle
// covers, and how the texture is filtered. It is our reading of the chip, not the chip.
#include <algorithm>
#include <memory>

#include "make_movie.h"
#include "c3d_sent.h"
#include "mat_citro3d.h"
#include "mock_state.h"
#include "rig.h"
#include "xd_movie.h"
#include "xd_movie_gpu.h"
#include "xd_thp.h"

extern "C" {
int THPInit(void);
void THPGXSetRenderLayer(void* layer);
void THPGXYuv2RgbSetup(void);
void THPGXRestore(void);
short THPGXYuv2RgbDraw(unsigned char* y, unsigned char* u, unsigned char* v, short left, short top, short width, short height, short draw_width, short draw_height);
void OSReport(const char* text, ...) { std::printf("  report: %s\n", text); }
extern "C" int xd_time_in(int) { return 0; }
void xd_fatal(const char* text, ...) { std::printf("  stopped: %s\n", text); std::exit(1); }
}
// The commands the game writes, until they are played.
static uint8_t written[0x10000];
extern "C" {
XdPipe xd_pipe = {written, written + sizeof written};
void xd_pipe_turn(const uint8_t*, unsigned) { std::printf("  stopped: more commands than the test has room for\n"); std::exit(1); }
void xd_pipe_sync(void) {}
}
// The game's drawing layer, of which the movie part only asks a mark: a command as well.
struct GSgfxLayer { unsigned short tokenMark(); };
static size_t drawnAtMark;
unsigned short GSgfxLayer::tokenMark() { xd_put8(0x61); xd_put32(0x4700004Du); return 77; }

struct Rgb { double c[3]; };
struct Image {
  int w = 0, h = 0;
  std::vector<Rgb> px;
  std::vector<uint8_t> hit;
  Image(int w_, int h_) : w(w_), h(h_), px(size_t(w_ * h_)), hit(size_t(w_ * h_)) {}
};

// ---- the 3DS's pixel side ----

static const uint8_t* texel(const C3D_Tex& t, int x, int row) {
  unsigned z = 0;
  for (unsigned i = 0; i < 3; i++) z |= (unsigned(x) >> i & 1) << (2 * i) | (unsigned(row) >> i & 1) << (2 * i + 1);
  return static_cast<const uint8_t*>(t.data) + (size_t(row / 8) * (t.width / 8) + size_t(x / 8)) * 64 * 3 + z * 3;
}
static Rgb sample(const C3D_Tex& t, double s, double tt) {
  const double x = s * t.width - 0.5, y = (1 - tt) * t.height - 0.5;  // t runs up from the last row in memory
  const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
  const double fx = x - x0, fy = y - y0;
  Rgb o{};
  for (int k = 0; k < 4; k++) {
    const int cx = std::clamp(x0 + (k & 1), 0, t.width - 1), cy = std::clamp(y0 + (k >> 1), 0, t.height - 1);
    const double part = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy);
    const uint8_t* p = texel(t, cx, cy);
    for (int c = 0; c < 3; c++) o.c[c] += part * p[2 - c];  // blue first in memory
  }
  return o;
}

// Everything the drawing asked of the pixel side, looked at before it is painted.
static void checkState() {
  const C3D_TexEnv& e = mock.env[0];
  CHECK(e.src[0][0] == 3 && e.src[1][0] == 3 && e.op[0][0] == 0 && e.op[1][0] == 0 && e.func[0] == 0 && e.func[1] == 0 && e.scale[0] == 0, "stage 0 shows the texture unchanged");
  for (int i = 1; i < 6; i++) CHECK(mock.env[i].src[0][0] == 15 && mock.env[i].src[1][0] == 15 && mock.env[i].func[0] == 0 && mock.env[i].func[1] == 0, "stage %d hands on", i);
  CHECK(!mock.logic && mock.eq[0] == 0 && mock.factor[0] == 1 && mock.factor[1] == 0, "opaque");
  CHECK(!mock.atest && !mock.ztest && !mock.stencil && mock.mask == 7 && mock.fog_mode == GPU_NO_FOG, "no test, no fog, only colour written");
  const C3D_Tex& t = *mock.tex[0];
  CHECK(t.fmt == GPU_RGB8 && t.maxLevel == 0 && t.lodBias == 0, "an RGB8 texture of one level");
  CHECK((t.param & (GPU_TEXTURE_MAG_FILTER(1) | GPU_TEXTURE_MIN_FILTER(1))) == (GPU_TEXTURE_MAG_FILTER(1) | GPU_TEXTURE_MIN_FILTER(1)), "smooth");
  CHECK((t.param >> 28) == 0 && (t.param >> 8 & 3) == GPU_CLAMP_TO_EDGE && (t.param >> 12 & 3) == GPU_CLAMP_TO_EDGE, "a flat texture that ends at its edge");
}

static void paint(const sim::Draw& d, const C3D_Tex& t, Image& im) {
  CHECK(d.scissorOn && d.cull == GPU_CULL_NONE, "scissor on, nothing culled");
  for (size_t k = 0; k + 2 < d.v.size(); k += 3) {
    double p[3][2];
    for (size_t i = 0; i < 3; i++) {
      const sim::Out& o = d.v[k + i];
      CHECK(o.pos[3] == 1 && o.pos[2] <= 0 && o.pos[2] >= -1, "inside the depth range");
      p[i][0] = d.vx + (double(o.pos[0]) + 1) * d.vw / 2;
      p[i][1] = d.vy + (double(o.pos[1]) + 1) * d.vh / 2;
    }
    const double area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    if (area == 0) continue;
    const auto span = [&](int a, int from, int size, int s0, int s1, int limit, int& lo, int& hi) {
      lo = std::max({0, from, s0, int(std::floor(std::min({p[0][a], p[1][a], p[2][a]})))});
      hi = std::min({limit, from + size, s1, int(std::ceil(std::max({p[0][a], p[1][a], p[2][a]}))) + 1});
    };
    int x0, x1, y0, y1;
    span(0, d.vx, d.vw, d.sx0, d.sx1, im.w, x0, x1);
    span(1, d.vy, d.vh, d.sy0, d.sy1, im.h, y0, y1);
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
      const double cx = x + 0.5, cy = y + 0.5;
      double b[3];
      for (int i = 0; i < 3; i++) {
        const double *q = p[(i + 1) % 3], *r = p[(i + 2) % 3];
        b[i] = ((r[0] - q[0]) * (cy - q[1]) - (r[1] - q[1]) * (cx - q[0])) / area;
      }
      if (std::min({b[0], b[1], b[2]}) < -1e-7) continue;
      double s = 0, tt = 0;
      for (size_t i = 0; i < 3; i++) { s += b[i] * double(d.v[k + i].tc0[0]); tt += b[i] * double(d.v[k + i].tc0[1]); }
      im.px[size_t(y * im.w + x)] = sample(t, s, tt);
      im.hit[size_t(y * im.w + x)] = 1;
    }
  }
}

// ---- what it should look like ----

struct Film {
  MovieBytes file{};
  XdThpHeader h{};
  std::vector<std::vector<Rgb>> picture;  // top row first, from the film's planes by the textbook's colours
  std::vector<const uint8_t*> block;
  std::vector<uint32_t> size;
};
static std::unique_ptr<Film> makeFilm(int w, int h, int frames) {
  auto f = std::make_unique<Film>();
  MovieOptions o{};
  o.width = w; o.height = h; o.frames = frames; o.rate = 30;
  o.picture.step = 4;
  make_movie(&f->file, &o, nullptr);
  CHECK(xd_thp_header_read(&f->h, f->file.p, f->file.n) == 0, "film header");
  const uint8_t* p = f->file.p + f->h.data_at;
  uint32_t size = f->h.first_bytes;
  static XdThpDecoder d;
  xd_thp_decoder_init(&d);
  std::vector<uint8_t> pl(size_t(w * h) * 3 / 2);
  uint8_t* const plane[3] = {pl.data(), pl.data() + w * h, pl.data() + w * h * 5 / 4};
  for (int n = 0; n < frames; n++) {
    XdThpFrame x;
    CHECK(xd_thp_frame_read(&f->h, p, size, n + 1 == frames, &x) == 0 && xd_thp_picture(&d, x.picture, x.picture_bytes, unsigned(w), unsigned(h), plane, XD_THP_LINES) == 0, "film frame %d", n);
    std::vector<Rgb> px(size_t(w * h));
    for (int y = 0; y < h; y++) for (int c = 0; c < w; c++) {
      const double l = plane[0][y * w + c], u = plane[1][y / 2 * (w / 2) + c / 2] - 128.0, v = plane[2][y / 2 * (w / 2) + c / 2] - 128.0;
      px[size_t(y * w + c)] = {{std::clamp(l + 1.402 * v, 0.0, 255.0), std::clamp(l - 0.344136 * u - 0.714136 * v, 0.0, 255.0), std::clamp(l + 1.772 * u, 0.0, 255.0)}};
    }
    f->picture.push_back(std::move(px));
    f->block.push_back(p);
    f->size.push_back(size);
    p += size;
    size = x.next_bytes;
  }
  return f;
}
// The picture at a place between its pixels; past its edge the last pixel goes on.
static Rgb filmAt(const Film& f, int n, double u, double v) {
  const int w = int(f.h.width), h = int(f.h.height);
  const double x = std::clamp(u * w - 0.5, 0.0, w - 1.0), y = std::clamp(v * h - 0.5, 0.0, h - 1.0);
  const int x0 = std::min(int(x), w - 2), y0 = std::min(int(y), h - 2);
  Rgb o{};
  for (int k = 0; k < 4; k++) {
    const double part = (k & 1 ? x - x0 : x0 + 1 - x) * (k >> 1 ? y - y0 : y0 + 1 - y);
    const Rgb& p = f.picture[size_t(n)][size_t((y0 + (k >> 1)) * w + x0 + (k & 1))];
    for (int c = 0; c < 3; c++) o.c[c] += part * p.c[c];
  }
  return o;
}

struct Where { int x, y, w, h; };
static long compared;
static double worst;

static void compare(const Film& f, int n, const Where& at, const ScreenTarget& t, const Image& im, double limit) {
  for (int sy = 0; sy < t.height; sy++) for (int sx = 0; sx < t.width; sx++) {
    // Memory holds the top screen turned a quarter; rows count from the bottom.
    const int ix = t.turned ? t.height - 1 - sy : sx, iy = t.turned ? t.width - 1 - sx : t.height - 1 - sy;
    const size_t i = size_t(iy * im.w + ix);
    const double ex = (sx + 0.5 - double(t.dstX)) * double(t.srcW) / double(t.dstW) + double(t.srcX), ey = (sy + 0.5 - double(t.dstY)) * double(t.srcH) / double(t.dstH) + double(t.srcY);
    const double u = (ex - at.x) / at.w, v = (ey - at.y) / at.h;
    const bool framed = ex > double(t.srcX) && ex < double(t.srcX + t.srcW) && ey > double(t.srcY) && ey < double(t.srcY + t.srcH) && ex > 0 && ex < 640 && ey > 0 && ey < 480;
    const double edge = std::min({std::fabs(u) * at.w, std::fabs(1 - u) * at.w, std::fabs(v) * at.h, std::fabs(1 - v) * at.h});
    if (edge < 0.02) continue;  // a pixel whose middle lies on the edge may go either way
    const bool inside = framed && u > 0 && u < 1 && v > 0 && v < 1;
    CHECK(bool(im.hit[i]) == inside, "pixel %d,%d %s", sx, sy, inside ? "left out" : "painted outside the rectangle");
    if (!inside || !im.hit[i]) continue;
    const Rgb want = filmAt(f, n, u, v);
    double e = 0;
    for (int c = 0; c < 3; c++) e = std::max(e, std::fabs(want.c[c] - im.px[i].c[c]));
    worst = std::max(worst, e);
    compared++;
    CHECK(e <= limit, "pixel %d,%d is %.0f %.0f %.0f, the film has %.0f %.0f %.0f", sx, sy, im.px[i].c[0], im.px[i].c[1], im.px[i].c[2], want.c[0], want.c[1], want.c[2]);
  }
}

// ---- the game's side ----

struct World final : BatchConsumer {
  GeoCitro3d c3d;
  std::vector<DrawBatch> seen;
  void bindUnits(const GpuState&, UnitBinding[kTexUnits]) override {}
  bool draw(const GpuState&, const DrawBatch& b, int) override {
    C3D_DepthTest(true, GPU_LEQUAL, GPU_WRITEMASK(0x1F));
    xdgx::sent::forget();
    c3d.draw(b);
    seen.push_back(b);
    return false;
  }
  void onPort(uint8_t kind, const uint32_t v[3]) override {
    CHECK(kind == XD_PORT_MOVIE, "a movie's note");
    if (xd_movie_play(v[0])) played++;
  }
  void onBp(uint8_t reg, uint32_t v) override { if (reg == 0x47 && v == 77) drawnAtMark = sim::draws.size(); }
  int played = 0;
};
struct Game {
  World w;
  GeometryFrontEnd front{w};
  explicit Game() {
    uint32_t dummy = 0;
    if (!w.c3d.init(&dummy, 4)) { std::printf("shader setup failed\n"); std::exit(1); }
    xd_movie_use_gpu(front, w.c3d);
  }
  // What the game has written so far comes to its turn.
  void play() {
    front.reader.feed(written, size_t(xd_pipe.at - written));
    xd_pipe.at = written;
  }
  ~Game() { xd_movie_stop_gpu(); front.dropCache(); w.c3d.exit(); }
  // A triangle of a scene seen in perspective, as the game writes it.
  void triangle(float distance) {
    ref::Bytes s;
    ref::Format f;
    f.fetchClr[0] = 1;
    f.registers(s);
    ref::Xform x;
    for (int k = 0; k < 10; k++) for (int i = 0; i < 3; i++) x.pos[k * 3 + i][i] = 1;
    x.numGens = 0;
    x.p[0] = 1.5; x.p[2] = 2; x.p[4] = -1 / 999.0; x.p[5] = -1000 / 999.0;
    x.registers(s);
    s.bp(0x20, 342u << 12 | 342u); s.bp(0x21, (342u + 639) << 12 | (342u + 479)); s.bp(0x59, 171u << 10 | 171u); s.bp(0x00, 0);
    s.bp(0x40, 1u | 3u << 1 | 1u << 4);
    s.u8(0x90); s.u16(3);
    for (int i = 0; i < 3; i++) { s.f32(float(i)); s.f32(float(i & 1)); s.f32(-distance); s.u32(0xFFFFFFFF); }
    for (uint8_t b : s.b) xd_put8(b);
  }
};

static uint8_t planes[3][3];  // the game's three sets; only their addresses count
static void decode(const Film& f, int n, uint8_t* key) {
  XdThpFrame x;
  CHECK(xd_thp_frame_read(&f.h, f.block[size_t(n)], f.size[size_t(n)], n + 1 == int(f.h.frames), &x) == 0 &&
        xd_movie_picture(&f.h, x.picture, x.picture_bytes, key, key + 1, key + 2) == 0, "picture %d", n);
}
static void show(const Film& f, uint8_t* key, const Where& at) {
  static int layer;
  THPGXSetRenderLayer(&layer);
  THPGXYuv2RgbSetup();
  CHECK(THPGXYuv2RgbDraw(key, key + 1, key + 2, short(at.x), short(at.y), short(f.h.width), short(f.h.height), short(at.w), short(at.h)) == 77, "the game gets its mark");
  THPGXRestore();
}

int main(int argc, char** argv) {
  if (argc < 2 || !sim::loadShader(argv[1])) { std::printf("usage: test_drawing geo.v.pica\n"); return 2; }
  const std::unique_ptr<Film> films[3] = {makeFilm(160, 112, 4), makeFilm(640, 480, 2), makeFilm(48, 32, 3)};
  THPInit();
  const ScreenTarget top = ScreenTarget::topScreen(640, 480, Fit::Pillarbox), wide = ScreenTarget::topScreen(640, 480, Fit::Stretch);
  for (int rounded = 0; rounded < 2; rounded++) {
    sim::roundTo24 = rounded;
    const double limit = rounded ? 6 : 3;  // of 255; the port's own colours lie within 2.6 of the textbook's
    Game g;
    Rng r{uint32_t(3 + rounded)};
    const struct { const char* name; int film; Where at; ScreenTarget t; } cases[] = {
        {"full screen", 1, {0, 0, 640, 480}, top},
        {"full screen, stretched to 400", 1, {0, 0, 640, 480}, wide},
        {"small film in the middle", 0, {240, 184, 160, 112}, top},
        {"small film, enlarged", 0, {0, 0, 640, 480}, top},
        {"tiny film, enlarged", 2, {31, 57, 577, 391}, wide},
        {"hanging over two edges", 0, {-70, -33, 320, 224}, top},
        {"hanging over the others", 0, {400, 300, 320, 224}, wide},
        {"into a texture, as rooms do", 0, {0, 0, 160, 112}, ScreenTarget::texture(0, 0, 160, 112, 160, 112)},
        {"into a part of a texture, enlarged", 2, {10, 20, 100, 90}, ScreenTarget::texture(0, 0, 128, 128, 256, 256)},
    };
    auto one = [&](const char* name, const Film& f, int n, uint8_t* key, const Where& at, const ScreenTarget& t) {
      testName = name;
      g.front.batches.config.target = t;
      decode(f, n, key);
      sim::draws.clear();
      const int binds = mock.binds;
      show(f, key, at);
      CHECK(sim::draws.empty(), "nothing is drawn when the game records it");
      g.play();
      CHECK(sim::draws.size() == 1 && mock.binds == binds + 1, "one draw, its texture bound for it");
      if (sim::draws.empty()) return;
      checkState();
      Image im(t.turned ? t.height : t.width, t.turned ? t.width : t.height);
      paint(sim::draws[0], *mock.tex[0], im);
      compare(f, n, at, t, im, limit);
    };
    xd_movie_header_ok(&films[0]->h);
    for (const auto& c : cases) {
      const Film& f = *films[c.film];
      for (int n = 0; n < int(f.h.frames); n++) one(c.name, f, n, planes[n % 3], c.at, c.t);
    }
    for (int i = 0; i < 40; i++) {
      const int k = r.chance(0.5) ? 0 : 2;
      const Where at{int(r.u(700)) - 200, int(r.u(500)) - 150, 1 + int(r.u(700)), 1 + int(r.u(500))};
      if (at.x + at.w <= 0 || at.y + at.h <= 0) continue;
      one("anywhere", *films[k], int(r.u(films[k]->h.frames)), planes[i % 3], at, i & 1 ? top : wide);
    }

    // Between the game's own draws: after what was written before it, and without a
    // trace in what comes after.
    testName = "among the game's draws";
    g.front.batches.config.target = top;
    const auto scene = [&](bool movie) {
      g.w.seen.clear();
      sim::draws.clear();
      g.triangle(50);
      if (movie) show(*films[0], planes[0], {240, 184, 160, 112});
      g.triangle(400);
      g.play();
      g.front.flush();
      return g.w.seen;
    };
    decode(*films[0], 1, planes[0]);
    const auto alone = scene(false), with = scene(true);
    CHECK(sim::draws.size() == 3 && sim::draws[0].v.size() == 3 && sim::draws[1].v.size() == 24 && sim::draws[2].v.size() == 3 && drawnAtMark == 2, "in order, and the mark after the picture");
    CHECK(mock.ztest && mock.mask == 0x1F, "the game's next draw has its own state");
    CHECK(alone.size() == 2 && with.size() == 2, "both of the game's draws");
    for (size_t i = 0; i < alone.size() && i < with.size(); i++) {
      const DrawBatch &a = alone[i], &b = with[i];
      CHECK(!std::memcmp(a.proj, b.proj, sizeof a.proj) && !std::memcmp(a.pos[0], b.pos[0], sizeof a.pos[0]) && a.depth.scale == b.depth.scale &&
            a.depth.offset == b.depth.offset && a.depth.wBuffer == b.depth.wBuffer && a.notes == b.notes, "draw %zu is what it is without the movie", i);
    }

    // A note that is older than the 64 the port keeps can't be drawn any more; it is counted, not guessed.
    testName = "too many at once";
    {
      Game late;
      sim::draws.clear();
      const uint32_t lost = xd_movie_lost();
      for (int i = 0; i < 70; i++) show(*films[0], planes[0], {i, 0, 160, 112});
      late.play();
      CHECK(late.w.played == 64 && xd_movie_lost() - lost == 6, "%d drawn, %u lost", late.w.played, xd_movie_lost() - lost);
    }

    // Without memory for its corners the picture is left out and counted.
    testName = "no memory";
    {
      Game poor;
      sim::draws.clear();
      sim::resetLinearLimit(sim::linearBytes);
      show(*films[0], planes[0], {0, 0, 640, 480});
      poor.play();
      sim::resetLinearLimit(-1);
      CHECK(sim::draws.empty() && poor.w.c3d.failedDraws == 1, "left out and counted");
    }
    xd_movie_screen_clear();
  }
  xd_movie_set_worker(nullptr);
  CHECK(sim::linearBytes == 0, "%ld bytes of the GPU's memory were not given back", sim::linearBytes);
  CHECK(compared > 1000000, "enough was compared");
  for (auto& p : sim::problems) { std::printf("  hardware rule broken: %s\n", p.c_str()); failures++; }
  for (auto& f : films) bytes_free(&f->file);
  std::printf("%ld pixels compared with the film, at most %.1f of 255 apart; %d checks, %d failed\n", compared, worst, checks, failures);
  return failures ? 1 : 0;
}
