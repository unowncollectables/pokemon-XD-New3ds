// The way of a picture through the whole program: a small made-up game records its
// layers into rings of commands, has them played one after the other from the
// interrupts of the graphics chip, copies the result for the television, and shows
// it at a refresh. Under it run the port's own start of the graphics, its command
// player, the system layer on a made-up machine, and the simulated 3DS.
#include <xd_host.h>
#include <xd_system.h>

#include <string>

#include "gfx_start.h"
#include "scenes.h"
#include "xd_movie_gpu.h"

using namespace scenes;
using namespace painter;
using xd::tex::GxFormat;
namespace gen = xd::tex::gen;

// ---- The console's calls, as the game's code declares them.
extern "C" {
void GXInitFifoBase(void*, void*, unsigned);
void GXInitFifoPtrs(void*, void*, void*);
void GXSetCPUFifo(void*);
void GXSetGPFifo(void*);
void GXSaveCPUFifo(void*);
void GXGetFifoPtrs(void*, void**, void**);
void GXEnableBreakPt(void*);
void GXDisableBreakPt(void);
void* GXSetBreakPtCallback(void (*)(void));
void* GXSetDrawSyncCallback(void (*)(unsigned short));
void* GXSetDrawDoneCallback(void (*)(void));
void GXGetGPStatus(uint8_t*, uint8_t*, uint8_t*, uint8_t*, uint8_t*);
unsigned short GXReadDrawSync(void);
void GXSetDrawDone(void);
void GXWaitDrawDone(void);
void __GXPEInit(void);
void __GXFifoInit(void);
void __GXAbort(void);
void __GXCleanGPFifo(void);
void DCFlushRange(void*, unsigned);
int OSDisableInterrupts(void);
int OSRestoreInterrupts(int);
void VIInit(void);
void VISetNextFrameBuffer(void*);
void VISetBlack(int);
void VIFlush(void);
void VIWaitForRetrace(void);
void* VISetPreRetraceCallback(void (*)(unsigned));
void start_system(int kind);
// What the library's own file does.
void GXFlush(void) {
  for (int i = 0; i < 8; i++) xd_put32(0);
  xd_pipe_sync();
}
// The system layer's needs from other parts.
void xd_tables_store(unsigned, unsigned, void*, unsigned) {}
void xd_tables_store_code(unsigned, unsigned, void*) {}
void xd_tables_linked(uint8_t*, uint8_t*) {}
void* t_alloc(size_t size, size_t align, int low) {
  static uintptr_t next = 0x20000000;
  void* p = nullptr;
  if (low) {  // where a 3DS program has such memory, or near it
    size = (size + 4095) & ~size_t(4095);
    p = mmap(reinterpret_cast<void*>(next), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != reinterpret_cast<void*>(next)) std::exit(2);
    next += size;
    return p;
  }
  if (posix_memalign(&p, align < 16 ? 16 : align, size ? size : 1)) std::exit(2);
  return memset(p, 0, size);
}
void t_free(void* p, int low) { if (!low) free(p); }
void t_print(const char* s) { std::printf("%s", s); }
void t_stop(const char* s, int) { std::printf("stopped: %s\n", s); std::exit(1); }
void t_fatal(const char* s) { t_stop(s, 1); }
void t_exit_call(int, uint32_t) { std::exit(1); }
int t_checks;
void t_failed(const char* file, int line, const char* what, long long, long long) { std::printf("%s:%d: %s\n", file, line, what); std::exit(1); }
unsigned short layerMark(void*) __asm__("_ZN10GSgfxLayer9tokenMarkEv");
unsigned short layerMark(void*) { return 0; }

// The chip works while the game waits: it is done with a picture after a few waits.
static int slow = 3, waited;
void __real_xd_host_wait(int64_t until);
void __wrap_xd_host_wait(int64_t until) {
  if (!chip::idle() && ++waited >= slow) { waited = 0; chip::finish(); }
  __real_xd_host_wait(until);
}
}

static std::vector<char> shader = std::vector<char>(4);
static int polls;
XdGraphicsHost xd_graphics_host() { return {shader.data(), 4, [] { polls++; }}; }

// ---- The made-up game.

struct Ring { alignas(8) uint8_t object[128]; uint8_t* memory; unsigned size; void *from, *to; };
static Ring first, layers[2], last[2];
static uint8_t* tv[2];
static std::vector<std::string> told;
static std::vector<unsigned short> marks;
static int block, blocks, ready, finishedCalls;
static Ring* order[3];
static int tvNow;

static void makeRing(Ring& r, unsigned size) {
  r.size = size;
  r.memory = static_cast<uint8_t*>(linearMemAlign(size, 32));
  GXInitFifoBase(r.object, r.memory, size);
}
static void send(const Bytes& b) { for (uint8_t v : b.b) xd_put8(v); }

static void playNext() {
  Ring* r = order[block];
  GXInitFifoPtrs(r->object, r->from, r->to);
  GXEnableBreakPt(r->to);
  GXSetGPFifo(r->object);
}
static void onBreak() {
  CHECK(xd_in_irq(), "the break point comes as an interrupt");
  told.push_back("break " + std::to_string(block));
  GXDisableBreakPt();
  if (++block < blocks) { playNext(); return; }
  CHECK(chip::idle(), "the picture is only ready when the chip has finished it");
  ready = 1;
}
static void onMark(unsigned short v) { marks.push_back(v); told.push_back("mark " + std::to_string(v)); }
static void onDone() { finishedCalls++; }
static void beforeRefresh(unsigned) {
  if (!ready) return;
  ready = 0;
  VISetNextFrameBuffer(tv[tvNow]);
  VISetBlack(0);
  VIFlush();
}

static void record(Ring& r, const Bytes& commands, unsigned short mark) {
  GXSetCPUFifo(r.object);
  void* read;
  GXGetFifoPtrs(r.object, &read, &r.from);
  send(commands);
  Bytes m;
  m.bp(0x47, mark);
  send(m);
  GXFlush();
  GXSaveCPUFifo(r.object);
  GXGetFifoPtrs(r.object, &read, &r.to);
  GXSetCPUFifo(first.object);
}

static void waitFor(const char* what, const std::function<bool()>& done) {
  int n = 0;
  while (!done() && n++ < 100) VIWaitForRetrace();
  CHECK(done(), "%s", what);
}

int main(int argc, char** argv) {
  testName = "frames";
  if (argc < 2 || !sim::loadShader(argv[1])) { std::printf("usage: test_frames graphics.v.pica\n"); return 2; }
  console();
  start_system(1);
  VIInit();
  VISetPreRetraceCallback(beforeRefresh);
  makeRing(first, 0x10000);
  __GXPEInit();
  __GXFifoInit();
  GXSetCPUFifo(first.object);
  GXSetGPFifo(first.object);
  GXSetBreakPtCallback(onBreak);
  GXSetDrawSyncCallback(onMark);
  GXSetDrawDoneCallback(onDone);
  for (Ring& r : layers) makeRing(r, 0x9000);
  for (Ring& r : last) makeRing(r, 0x1000);
  for (auto& p : tv) p = gameMemory(std::vector<uint8_t>(64));
  xdr::Renderer& r = *xd_graphics();
  CHECK(!chip::screen().px.empty() && !chip::screen().px[0].r, "black at the start");

  // One ring for both sides: what is written is drawn at the next flush. The game
  // sets its library up this way and waits for the end.
  {
    Bytes b;
    b.bp(0x48, 7);
    send(b);
    GXSetDrawDone();
    GXWaitDrawDone();
    CHECK(GXReadDrawSync() == 7 && finishedCalls == 1, "mark and end");
    // More than the ring holds, so that both sides go round it.
    Bytes fill;
    for (int i = 0; i < 3000; i++) fill.bp(0x48, uint32_t(100 + i % 50));
    for (int k = 0; k < 10; k++) send(fill);
    b.b.clear();
    b.bp(0x48, 9);
    send(b);
    GXFlush();
    CHECK(GXReadDrawSync() == 9, "round the ring, mark %d", GXReadDrawSync());
  }

  Texture skin = makeTexture(gen::skin(64, 64, 5), GxFormat::RGBA8), text = makeTexture(gen::text(64, 32, 9), GxFormat::I4, 0);
  const uint8_t clear[4] = {30, 60, 90, 255};
  std::vector<uint8_t*> film;
  for (int i = 0; i < 2; i++) film.push_back(static_cast<uint8_t*>(linearMemAlign(64 * 64 * 3, 0x80)));
  Painter p;
  double worst = 0;
  int longest = 0;
  for (int f = 0; f < 14; f++) {
    // The room.
    p.perspective(0.9, 4.0 / 3, 0.5, 50);
    Look body;
    body.stages("0tr0/000r0");
    body.map[0] = &skin;
    body.cull = 1;
    p.place(-1.2 + 0.2 * f, 0.2, -6, f * 0.4);
    Shape sphere = ball(1, 9, 5);
    p.draw(sphere, body);
    record(layers[0], p.out, uint16_t(1000 + f));
    longest = std::max(longest, int(p.out.b.size()));
    p.out = Bytes();
    // A movie's picture, one color each time, whose texture is used again two pictures on.
    uint8_t* texels = film[size_t(f & 1)];
    xd_movie_wait(texels);
    const uint8_t blue = uint8_t(40 + 15 * f), green = 200, tint = uint8_t(250 - 15 * f);
    for (int i = 0; i < 64 * 64; i++) { texels[i * 3] = blue; texels[i * 3 + 1] = green; texels[i * 3 + 2] = tint; }
    GSPGPU_FlushDataCache(texels, 64 * 64 * 3);
    GXSetCPUFifo(layers[1].object);
    void* ignored;
    GXGetFifoPtrs(layers[1].object, &ignored, &layers[1].from);
    const XdMovieTexture t = {texels, 64, 64, 64, 64};
    xd_movie_quad(&t, 400, 40, 200, 160);
    GXSaveCPUFifo(layers[1].object);
    for (int y = 20; y < 100; y++) for (int x = 200; x < 300; x++) p.color[size_t(y * kW + x)] = {tint, green, blue, 255};
    // The menu.
    p.flat();
    Look label;
    label.stages("k00z/0tk00");
    for (int i = 0; i < 4; i++) label.tev.stage[0].c.in[i] = i == 3 ? MGX_CC_KONST : MGX_CC_ZERO;
    const uint8_t ink[4] = {250, 240, 90, 230};
    memcpy(label.tev.kcolor[0], ink, 4);
    label.map[0] = &text;
    label.px.z_test = label.px.z_write = false;
    label.px.blend_type = xdgx::GBT_BLEND;
    label.px.src = xdgx::GBF_SRC_ALPHA; label.px.dst = xdgx::GBF_INV_SRC_ALPHA;
    p.place(480, 102, -50);
    p.draw(quad(200, 100), label);
    void* from = layers[1].from;
    record(layers[1], p.out, uint16_t(2000 + f));
    layers[1].from = from;
    p.out = Bytes();
    const std::vector<Rgba> want = p.color;
    const std::vector<bool> unsure = p.unsure;
    // The end: into the television's memory.
    tvNow = f & 1;
    p.copy({0, 0, 640, 480, false, true, 0, true, tv[tvNow], {clear[0], clear[1], clear[2], clear[3]}});
    record(last[f & 1], p.out, uint16_t(3000 + f));
    p.out = Bytes();

    CHECK(xd_graphics()->stats.frames == uint32_t(f), "nothing is drawn before the game hands it over");
    order[0] = &layers[0]; order[1] = &layers[1]; order[2] = &last[f & 1];
    block = 0; blocks = 3;
    told.clear();
    slow = f % 5;
    const long before = chip::count.presents;
    { const int was = OSDisableInterrupts(); playNext(); OSRestoreInterrupts(was); }
    // As soon as the marks are back, the game writes over what it drew from.
    waitFor("the marks", [frame = f] { return GXReadDrawSync() == 3000 + frame; });
    uint8_t* skinBytes = const_cast<uint8_t*>(skin.at);
    std::vector<uint8_t> keep(skinBytes, skinBytes + 64 * 64 * 4);
    memset(skinBytes, 0xEE, keep.size());
    DCFlushRange(skinBytes, unsigned(keep.size()));
    waitFor("the picture is shown", [&] { return chip::count.presents != before; });
    memcpy(skinBytes, keep.data(), keep.size());
    DCFlushRange(skinBytes, unsigned(keep.size()));
    const std::vector<std::string> expected = {"mark " + std::to_string(1000 + f), "break 0", "mark " + std::to_string(2000 + f), "break 1", "mark " + std::to_string(3000 + f), "break 2"};
    CHECK(told == expected, "marks and break points in their order");
    char name[32];
    std::snprintf(name, sizeof name, "frames-%d", f);
    const Difference d = compare(chip::screen(), want, unsure, 10, name);
    if (f) { CHECK(d.far < 20 && d.mean < 1, "picture %d: %ld pixels off, mean %.2f", f, d.far, d.mean); worst = std::max(worst, d.mean); }
  }
  CHECK(longest * 14 > 3 * int(layers[0].size), "the rings went round");
  CHECK(polls >= 14 && xd_movie_lost() == 0, "looked after the system %d times", polls);

  // The game gives a picture up in the middle, as it does when it resets.
  p.out.bp(0x48, 4000);
  record(layers[0], p.out, 4001);
  p.out = Bytes();
  marks.clear();
  {
    const int was = OSDisableInterrupts();
    block = 0; blocks = 1;
    playNext();
    __GXAbort();
    __GXCleanGPFifo();
    OSRestoreInterrupts(was);
  }
  VIWaitForRetrace();
  VIWaitForRetrace();
  CHECK(marks.empty(), "nothing of it is played");
  uint8_t s[5];
  GXGetGPStatus(s, s + 1, s + 2, s + 3, s + 4);
  CHECK(s[2] && s[3], "and the chip rests");
  VISetBlack(1);
  VIFlush();
  VIWaitForRetrace();
  VIWaitForRetrace();
  CHECK(!chip::screen().px[120 * 400 + 200].g, "the game blanks the screen");

  std::printf("14 pictures, on average at most %.2f of 255 off; %u draws, %ld frames of the chip\n", worst, r.stats.draws, chip::count.frames);
  xd_graphics_stop();
  CHECK(chip::videoMemoryInUse == 0, "video memory is given back");
  for (uint8_t* q : film) linearFree(q);
  for (const uint8_t* q : {skin.at, text.at}) linearFree(const_cast<uint8_t*>(q));
  for (uint8_t* q : {first.memory, layers[0].memory, layers[1].memory, last[0].memory, last[1].memory, tv[0], tv[1]}) linearFree(q);
  CHECK(sim::linearBytes == 0, "%ld bytes were not given back", sim::linearBytes);
  return result();
}
