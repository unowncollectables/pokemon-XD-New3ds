// The game's own main, from its first line on: its heaps, every part it sets up in its own
// order, its jobs and its picture loop, on the system layer, the sound layer and the
// simulated 3DS. The disc is a made-up one, so the test goes as far as the game can without
// its data. The log of the run says which steps it took; this side checks that they all
// came, in their order, and that pictures followed.
#include <unistd.h>
#include <xd_system.h>

#include <cstring>
#include <string>

#include "../scenes.h"
#include "fake_disc.h"
#include "gfx_start.h"
#include "host_virtual.h"
#include "xd_out.h"
#include "xd_sound.h"

using namespace scenes;

static std::string record;
static void finished();
static void leave(int code) {
  std::fflush(stdout);
  _exit(code);  // the simulated 3DS may still be drawing
}

extern "C" {
void xd_dol_allow_any(void);
void xd_game_main(int argc, char** argv);

// Memory lies where a 3DS has it: ordinary memory below 0x10000000, which a texture's
// address needs, and all of it below 0x80000000, by which the game tells its own addresses
// from the GameCube's.
void* t_alloc(size_t size, size_t align, int low) {
  static uintptr_t next[2] = {0x0C000000, 0x34000000};
  if (align < 4096) align = 4096;
  const uintptr_t at = (next[low] + align - 1) & ~uintptr_t(align - 1);
  size = (size + 4095) & ~size_t(4095);
  void* p = mmap(reinterpret_cast<void*>(at), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (p != reinterpret_cast<void*>(at)) { std::printf("no memory at %lx\n", static_cast<unsigned long>(at)); leave(2); }
  next[low] = at + size + 4096;  // and a page without memory behind each
  return p;
}
void t_free(void* p, int) { mprotect(p, 1, PROT_NONE); }
// The next package would hold the game's tables, which are not on this disc.
static const char END[] = "common.fsys is not there";
void t_print(const char* s) {
  record += s;
  if (std::getenv("XD_LOG")) { std::printf("%s", s); std::fflush(stdout); }
  if (std::strstr(s, END)) finished();
}
void t_stop(const char* s, int) { std::printf("%s\nstopped: %s\n", record.c_str(), s); leave(1); }
void t_fatal(const char* s) { t_stop(s, 1); }
void t_exit_call(int, uint32_t) { t_stop("the game left", 1); }
void t_not_ours(const char* name) { t_stop(name, 1); }
int t_checks;
void t_failed(const char*, int, const char* what, long long, long long) { t_stop(what, 1); }

// The sound output: takes its blocks as time goes by, and nobody hears them.
static void (*sound_ticks)(void);
const XdChip* xd_out_chip(void) { return nullptr; }
int xd_out_start(void (*want)(void)) { sound_ticks = want; return 0; }
void xd_out_stop(void) { sound_ticks = nullptr; }
void xd_out_lock(void) {}
void xd_out_unlock(void) {}

static int waits;
static void look_at_warning();
void __real_xd_host_wait(int64_t until);
void __wrap_xd_host_wait(int64_t until) {
  if (!chip::idle()) chip::finish();
  const int64_t now = xd_host_ticks() / (XD_TICKS_PER_SEC / 10);  // tenths of a second
  vh_buttons.held = now > 62 && now % 10 < 3 ? XD_KEY_A : 0;  // the player, from the 7th second on
  chip::blind = now > 0 && (now < 56 || now > 60);
  if (now == 60) look_at_warning();
  if (++waits > 60000) t_stop("the game doesn't get on", 1);
  __real_xd_host_wait(until);
}
}

static std::vector<char> shader(4);
XdGraphicsHost xd_graphics_host() { return {shader.data(), 4, nullptr}; }

// ---- What stands in the disc's main program, where the game's list says each thing is.

struct Symbol { const char* name; unsigned address, size; };
extern "C" const Symbol xd_dol_symbols[];
extern "C" const unsigned xd_dol_symbol_count;

static uint8_t* data_called(const char* name, unsigned* size) {
  for (unsigned i = 0; i < xd_dol_symbol_count; i++)
    if (!std::strcmp(xd_dol_symbols[i].name, name)) { *size = xd_dol_symbols[i].size; return static_cast<uint8_t*>(xd_gc_ptr(xd_dol_symbols[i].address)); }
  t_stop("the list lacks a name", 1);
  return nullptr;
}
static void big(uint8_t* p, unsigned v, int bytes) { while (bytes--) *p++ = uint8_t(v >> (8 * bytes)); }

// A texture file of the game: 128 bytes about it, then the picture. CMPR, so 4 bits for a
// pixel; every block of 4 by 4 has one color here.
static void texture(const char* name, unsigned w, unsigned h, uint16_t upper, uint16_t lower) {
  unsigned size;
  uint8_t* p = data_called(name, &size);
  if (size != 0x80 + w * h / 2) t_stop("a texture of another size was expected", 1);
  std::memset(p, 0, size);
  big(p, w, 2), big(p + 2, h, 2), p[4] = 4, p[5] = 1;
  big(p + 8, 0xB0, 4);           // the format
  big(p + 0x28, 0x80, 4);        // where the picture is
  big(p + 0x4C, w * h / 2, 4);
  for (unsigned at = 0; at < w * h / 2; at += 8) big(p + 0x80 + at, at < w * h / 4 ? upper : lower, 2);
}

// ---- The disc: the game's index, and the package of files it reads for its first menu.

using Bytes = std::vector<uint8_t>;
static void add(Bytes& b, unsigned v, int bytes = 4) { b.resize(b.size() + size_t(bytes)), big(&b[b.size() - size_t(bytes)], v, bytes); }
static void fill(Bytes& b, size_t step) { b.resize((b.size() + step - 1) / step * step); }

enum { FIRST = 13, COMMON = 10, PLAIN = 0x7100, PACKED = 0x7200, LONG = 150000 };
static uint8_t content(unsigned id, unsigned i) { return uint8_t(id == PLAIN ? i * 7 + (i >> 8) : (i / 24) * 5 + i % 3); }

// The game's packing: flags for eight pieces at a time, a byte as it is or 3 to 18 bytes
// from the last 4096, whose numbering begins at 0xFEE.
static Bytes packed(const Bytes& in) {
  Bytes out = {'L', 'Z', 'S', 'S'};
  add(out, unsigned(in.size())), add(out, 0), add(out, 0);
  size_t flags = 0;
  int piece = 8;
  for (size_t at = 0; at < in.size();) {
    if (piece == 8) flags = out.size(), out.push_back(0), piece = 0;
    size_t best = 0, from = 0;
    for (size_t back = 1; back <= 200 && back <= at; back++) {
      size_t n = 0;
      while (n < 18 && at + n < in.size() && in[at + n] == in[at - back + n]) n++;
      if (n > best) best = n, from = at - back;
    }
    if (best >= 3) {
      const unsigned place = unsigned(from + 0xFEE) & 0xFFF;
      out.push_back(uint8_t(place)), out.push_back(uint8_t((place >> 4 & 0xF0) | (best - 3)));
      at += best;
    } else {
      out[flags] = uint8_t(out[flags] | 1 << piece), out.push_back(in[at++]);
    }
    piece++;
  }
  big(&out[8], unsigned(out.size()), 4);
  return out;
}

static Bytes package() {
  Bytes data[2], file(0x140);
  for (unsigned i = 0; i < LONG; i++) data[0].push_back(content(PLAIN, i)), data[1].push_back(content(PACKED, i));
  data[1] = packed(data[1]);
  std::memcpy(file.data(), "FSYS", 4);
  big(&file[0x0C], 2, 4), big(&file[0x1C], 0x140, 4), big(&file[0x40], 0x50, 4);  // two files; bytes of this head; the list
  for (unsigned i = 0; i < 2; i++) {
    const unsigned at = 0x60 + 0x70 * i;
    big(&file[0x50 + 4 * i], at, 4);
    big(&file[at], i ? PACKED : PLAIN, 4), big(&file[at + 4], unsigned(file.size()), 4), big(&file[at + 8], LONG, 4);
    big(&file[at + 0x0C], i ? 0x80000000u : 0, 4), big(&file[at + 0x14], unsigned(data[i].size()), 4);
    file.insert(file.end(), data[i].begin(), data[i].end());
    fill(file, 32);
  }
  return file;
}

static void disc() {
  fake_disc(DISC_FOLDER);  // the game's code, and a main program without anything in it
  Bytes index(0x20), names;
  std::memcpy(index.data(), "FSYSTOC", 7);
  big(&index[8], 2, 4), big(&index[0x10], 0x20, 4);
  const struct { unsigned id; const char* name; } groups[] = {{COMMON, "common"}, {FIRST, "first"}};
  for (auto& g : groups) {
    add(index, g.id), add(index, unsigned(0x40 + names.size())), add(index, 0), add(index, 0);
    names.insert(names.end(), g.name, g.name + std::strlen(g.name) + 1);
  }
  index.insert(index.end(), names.begin(), names.end());

  const struct { const char* name; Bytes data; } files[] = {{"gsfsys.toc", index}, {"first.fsys", package()}};
  Bytes tree, text = {0};
  add(tree, 0x01000000), add(tree, 0), add(tree, 3);
  for (auto& f : files) {
    add(tree, unsigned(text.size())), add(tree, 0x10000), add(tree, unsigned(f.data.size()));
    text.insert(text.end(), f.name, f.name + std::strlen(f.name) + 1);
    vh_put((std::string("game/files/") + f.name).c_str(), f.data.data(), uint32_t(f.data.size()));
  }
  tree.insert(tree.end(), text.begin(), text.end());
  vh_put("game/sys/fst.bin", tree.data(), uint32_t(tree.size()));
}

// ---- What has to come of it.

// The game's first screen waits for a button: the larger picture in the corner of its 640 by
// 480, and over it the smaller one, which comes and goes.
static bool looked;
static void look_at_warning() {
  if (looked) return;
  looked = true;
  std::vector<painter::Rgba> want(320 * 240, {0, 0, 0, 255});
  std::vector<bool> blinks(want.size());
  for (int y = 0; y < 224; y++) for (int x = 0; x < 304; x++) {
    const size_t at = size_t(y * 320 + x);
    want[at] = y < 112 ? painter::Rgba{255, 0, 0, 255} : painter::Rgba{0, 255, 0, 255};
    blinks[at] = y >= 179 && y < 204;
  }
  const Difference d = compare(chip::screen(), want, blinks, 10, "start");
  CHECK(!d.far, "%ld pixels of the first screen are off, the worst by %d", d.far, d.worst);
}

extern "C" void* GSresGetResource(unsigned group, unsigned id);
static void finished() {
  // The steps are in the game's order, and the log has each.
  size_t at = 0;
  for (const char* step : {"pokecoloInitRomVersion", "GSmemInitSysdolAllocator", "GSgfxInit", "the first picture is shown", "ARInit",
                           "pokecoloMain", "GSthreadInit", "GStextureInit", "GSmodelInit", "GSpartInit", "GSmaterialInit", "GScameraInit",
                           "GSlightInit", "shapeInit", "GSparticleInit", "GSinputInit", "GSresInit", "GSfloorInit", "GScolsys2Init",
                           "GSmsgFontOpen", "GSmsgOpen", "GSlensFlareInit", "GSmovieInit", "menuInit", "GSgappCreate", "fadeInit",
                           "GSfilterInitialise", "GSeffectInitSystem", "deckInit", "GSthreadCreate", "menuNintendo", "menuNintendoWarning",
                           "gsfsys.toc", "GSfsysReadWait", "first.fsys", "menuOpen"}) {
    const size_t next = record.find(std::string(" s, ") + step + "\n", at);
    CHECK(next != std::string::npos, "%s is missing, or came too early", step);
    if (next != std::string::npos) at = next;
  }
  for (unsigned id : {unsigned(PLAIN), unsigned(PACKED)}) {
    const uint8_t* p = static_cast<const uint8_t*>(GSresGetResource(FIRST, id));
    CHECK(p, "file %x is in memory", id);
    long wrong = 0;
    for (unsigned i = 0; p && i < LONG; i++) wrong += p[i] != content(id, i);
    CHECK(!wrong, "file %x: %ld wrong bytes", id, wrong);
  }
  CHECK(looked, "the first screen was there to look at");
  CHECK(chip::count.presents > 300, "%ld pictures", chip::count.presents);
  std::printf("%ld pictures\n", chip::count.presents);
  if (failures) std::printf("%s", record.c_str());
  leave(result());
}

int main(int argc, char** argv) {
  if (argc < 2 || !sim::loadShader(argv[1])) return 2;
  testName = "start";
  console();
  disc();
  xd_dol_allow_any();
  xd_config config = {};
  config.game_dir = "game";
  config.save_dir = "save";
  xd_system_init(&config);
  texture("tex_warning", 608, 448, 0xF800, 0x07E0);
  texture("tex_warning_pstar", 608, 48, 0x001F, 0x001F);
  static char name[] = "xd";
  static char* args[] = {name, nullptr};
  xd_game_main(1, args);
  return 1;
}
