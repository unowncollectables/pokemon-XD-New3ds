// The game's own main, from its first line on: its heaps, every part it sets up in its own
// order, its jobs and its picture loop, on the system layer, the sound layer and the
// simulated 3DS. The disc is a made-up one, with a made-up module for the game's tables,
// so the test goes as far as the makers' movie. The log of the run says which steps it took;
// this side checks that they all came, in their order, and that pictures followed.
#include <unistd.h>
#include <xd_system.h>

#include <cstring>
#include <map>
#include <string>

#include "../scenes.h"
#include "fake_disc.h"
#include "gfx_start.h"
#include "host_virtual.h"
#include "module_maker.h"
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
// The makers' movie is the first thing that is not on this disc.
static const char END[] = "movie.fsys is not there";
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
static void look_at_logo();
void __real_xd_host_wait(int64_t until);
void __wrap_xd_host_wait(int64_t until) {
  if (!chip::idle()) chip::finish();
  const int64_t now = xd_host_ticks() / (XD_TICKS_PER_SEC / 10);  // tenths of a second
  vh_buttons.held = now > 62 && now % 10 < 3 ? XD_KEY_A : 0;  // the player, from the 7th second on
  chip::blind = now > 0 && (now < 56 || now > 60) && now != 78;
  if (now == 60) look_at_warning();
  if (now == 78) look_at_logo();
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

using Bytes = std::vector<uint8_t>;
// A texture file of the game: 128 bytes about it, then the picture. CMPR, so 4 bits for a
// pixel; every block of 4 by 4 has one color here.
static Bytes texture(unsigned w, unsigned h, uint16_t upper, uint16_t lower) {
  Bytes file(0x80 + w * h / 2);
  uint8_t* p = file.data();
  big(p, w, 2), big(p + 2, h, 2), p[4] = 4, p[5] = 1;
  big(p + 8, 0xB0, 4);           // the format
  big(p + 0x28, 0x80, 4);        // where the picture is
  big(p + 0x4C, w * h / 2, 4);
  for (unsigned at = 0; at < w * h / 2; at += 8) big(p + 0x80 + at, at < w * h / 4 ? upper : lower, 2);
  return file;
}
static void main_texture(const char* name, const Bytes& file) {
  unsigned size;
  uint8_t* p = data_called(name, &size);
  if (size != file.size()) t_stop("a texture of another size was expected", 1);
  std::memcpy(p, file.data(), size);
}

// ---- The disc: the game's index, and the package of files it reads for its first menu.

static void add(Bytes& b, unsigned v, int bytes = 4) { b.resize(b.size() + size_t(bytes)), big(&b[b.size() - size_t(bytes)], v, bytes); }
static void fill(Bytes& b, size_t step) { b.resize((b.size() + step - 1) / step * step); }

enum { FIRST = 13, COMMON = 10, ROOM = 20, MUSIC = 0x99, MOVIE = 2009, PLAIN = 0x7100, PACKED = 0x7200, LONG = 150000 };
enum { LOGO = 0x06521200, STICK = 0x0AB21200, SHADOW = 0x1F3A1200, MODULE = 0x00581C00, DECK = 0x00013400 };
static uint8_t content(unsigned id, unsigned i) { return uint8_t(id == PLAIN ? i * 7 + (i >> 8) : (i / 24) * 5 + i % 3); }

static Bytes long_file(unsigned id) {
  Bytes data;
  for (unsigned i = 0; i < LONG; i++) data.push_back(content(id, i));
  return data;
}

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

enum Kind { NO_KIND = 0, TEXTURE = 9, LINKED = 14, TEAMS = 26 };
struct File { unsigned id; Kind kind; Bytes data; bool pack; };
static Bytes package(const std::vector<File>& files) {
  const unsigned n = unsigned(files.size());
  const unsigned heads = 0x50 + (4 * n + 15) / 16 * 16;
  Bytes file((heads + 0x70 * n + 31) / 32 * 32);
  std::memcpy(file.data(), "FSYS", 4);
  big(&file[0x0C], n, 4), big(&file[0x1C], unsigned(file.size()), 4), big(&file[0x40], 0x50, 4);  // files; bytes of this head; the list
  for (unsigned i = 0; i < n; i++) {
    const unsigned at = heads + 0x70 * i;
    const Bytes data = files[i].pack ? packed(files[i].data) : files[i].data;
    big(&file[0x50 + 4 * i], at, 4);
    big(&file[at], files[i].id, 4), big(&file[at + 4], unsigned(file.size()), 4), big(&file[at + 8], unsigned(files[i].data.size()), 4);
    big(&file[at + 0x0C], files[i].pack ? 0x80000000u : 0, 4), big(&file[at + 0x14], unsigned(data.size()), 4), big(&file[at + 0x20], files[i].kind, 4);
    file.insert(file.end(), data.begin(), data.end());
    fill(file, 32);
  }
  return file;
}

// ---- The module with the game's tables.

extern "C" {
#define TABLE(name, size, row) extern void* name; extern unsigned* name##_number;
#define SINGLE(name, size, row) extern void* name;
#define NO_READER(name)
#include "../../../platform/n3ds/tables/xd_table_list.h"
#undef TABLE
#undef SINGLE
struct Place { unsigned address, size; void* ours; };
extern const Place xd_dol_map[];
extern const unsigned xd_dol_map_count;
void menuTpcInit(void);
void menuTpcMain(void);
void menuTpcExit(void);
extern unsigned relglobal_unk48[2], relglobal_unk1E74;
extern void *debugMenuDataGetPtr, *debugMenuDataGetNum;
}

static unsigned console_address(const void* ours) {
  for (unsigned i = 0; i < xd_dol_map_count; i++)
    if (xd_dol_map[i].ours == ours) return xd_dol_map[i].address;
  t_stop("the address list lacks a name", 1);
  return 0;
}

// Every table is there. Most have one row of zeros.
static Bytes module() {
  mod_begin(88);
  struct Table { const char* name; void** rows; unsigned** number; unsigned size; };
  static const Table tables[] = {
#define TABLE(name, size, row) {#name, &name, &name##_number, size},
#define SINGLE(name, size, row) {#name, &name, nullptr, size},
#include "../../../platform/n3ds/tables/xd_table_list.h"
#undef TABLE
#undef SINGLE
#undef NO_READER
  };
  std::map<std::string, unsigned> rows_at, number_at;
  for (const Table& t : tables) {
    const std::string name = t.name;
    const unsigned rows = name == "table_res" ? 3 : name == "floordata" ? 2 : name == "flag_data" ? 3 : name == "flag_level" ? 4 : 1;
    mod_store(console_address(t.rows), rows_at[name] = mod_room(rows * t.size, 4));
    if (!t.number) continue;
    mod_store(console_address(t.number), number_at[name] = mod_room(4, 4));
    big(mod_at(number_at[name]), rows, 4);
  }
  for (const char* list : {"esabapokemondata_E1", "esabapokemondata_E2", "esabapokemondata_E3", "esabapokemondata_EX"}) {
    const unsigned top = rows_at[std::string(list) + "_top"];
    mod_link(top, number_at[list]), mod_link(top + 4, rows_at[list]);
  }
  // Variables that nothing reads, and the functions of the developers' debug menu.
  mod_store(console_address(relglobal_unk48), 0), mod_store(console_address(relglobal_unk48) + 4, 0), mod_store(console_address(&relglobal_unk1E74), 0);
  mod_store_code(console_address(&debugMenuDataGetPtr)), mod_store_code(console_address(&debugMenuDataGetNum));
  // The font and the texts for the game's messages, and the script all rooms share: empty ones.
  for (unsigned i = 0; i < 3; i++) mod_link(rows_at["table_res"] + 4 * i, mod_room(0x100, 32));
  // The room the game goes to first. It shows what the makers' logo needs.
  const unsigned room = rows_at["floordata"];
  mod_at(room)[1] = 5;  // its kind: a menu
  big(mod_at(room + 2), 0x399, 2);
  for (unsigned i = 0; i < 5; i++) big(mod_at(room + 0x2C + 4 * i), ROOM, 4);  // one package for all languages
  const void* const functions[] = {reinterpret_cast<void*>(menuTpcInit), reinterpret_cast<void*>(menuTpcMain), reinterpret_cast<void*>(menuTpcExit)};
  for (unsigned i = 0; i < 3; i++) mod_link_main(room + 0x1C + 4 * i, console_address(functions[i]));
  const uint8_t* file = mod_finish(nullptr, nullptr);
  return Bytes(file, file + mod_file_size());
}

// The 128 Shadow Pokemon, each with a made-up number of points.
static Bytes deck() {
  Bytes file;
  const unsigned rows = 128, size = 24;
  for (const char* name : {"DECK", "DDPK"}) {
    file.insert(file.end(), name, name + 4);
    add(file, name[1] == 'E' ? 0x20 + rows * size : 0x10 + rows * size), add(file, name[1] == 'E' ? 1 : rows), add(file, 0);
  }
  file.resize(file.size() + rows * size);
  for (unsigned i = 0; i < rows; i++) big(&file[0x20 + i * size + 8], 1000 + i, 2);
  return file;
}

static void disc() {
  fake_disc(DISC_FOLDER);  // the game's code, and a main program without anything in it
  Bytes index(0x20), names;
  std::memcpy(index.data(), "FSYSTOC", 7);
  const struct { unsigned id; const char* name; } groups[] = {{COMMON, "common"}, {FIRST, "first"}, {ROOM, "room"}, {MUSIC, "music"}, {MOVIE, "movie"}};
  big(&index[8], 5, 4), big(&index[0x10], 0x20, 4);
  for (auto& g : groups) {
    add(index, g.id), add(index, unsigned(0x70 + names.size())), add(index, 0), add(index, 0);
    names.insert(names.end(), g.name, g.name + std::strlen(g.name) + 1);
  }
  index.insert(index.end(), names.begin(), names.end());

  const struct { const char* name; Bytes data; } files[] = {
      {"gsfsys.toc", index},
      {"first.fsys", package({{PLAIN, NO_KIND, long_file(PLAIN), false}, {PACKED, NO_KIND, long_file(PACKED), true}, {LOGO, TEXTURE, texture(640, 480, 0xFFE0, 0x07FF), true}})},
      {"room.fsys", package({{PLAIN + 1, NO_KIND, Bytes(64), false}})},
      {"music.fsys", package({{PLAIN + 2, NO_KIND, Bytes(64), false}})},
      {"common.fsys", package({{MODULE, LINKED, module(), true}, {DECK, TEAMS, deck(), false}, {STICK, TEXTURE, texture(64, 64, 0xFFFF, 0), false}, {SHADOW, TEXTURE, texture(64, 64, 0xFFFF, 0), false}})}};
  Bytes tree, text = {0};
  add(tree, 0x01000000), add(tree, 0), add(tree, 6);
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

// The console maker's logo comes up while the package with the tables is read, and fades out
// again once the game's sound part has been set up.
static bool saw_logo;
static void look_at_logo() {
  if (saw_logo) return;
  const auto px = chip::screen().px;
  const auto &top = px[60 * 400 + 200], &bottom = px[180 * 400 + 200];
  if (top.g < 100) return;  // the red picture of the first screen may still stand
  saw_logo = true;
  CHECK(top.r > 100 && top.b < 10, "the upper half of the logo is yellow: %d %d %d", top.r, top.g, top.b);
  CHECK(bottom.r < 10 && bottom.g > 100 && bottom.b > 100, "the lower half of the logo is blue: %d %d %d", bottom.r, bottom.g, bottom.b);
}

extern "C" void* GSresGetResource(unsigned group, unsigned id);
extern "C" void* floorDataBiosGetPtr(unsigned id);
extern "C" unsigned floorDataBiosGetFloorID(void* floor);
static void finished() {
  // The steps are in the game's order, and the log has each.
  size_t at = 0;
  for (const char* step : {"pokecoloInitRomVersion", "GSmemInitSysdolAllocator", "GSgfxInit", "the first picture is shown", "ARInit",
                           "pokecoloMain", "GSthreadInit", "GStextureInit", "GSmodelInit", "GSpartInit", "GSmaterialInit", "GScameraInit",
                           "GSlightInit", "shapeInit", "GSparticleInit", "GSinputInit", "GSresInit", "GSfloorInit", "GScolsys2Init",
                           "GSmsgFontOpen", "GSmsgOpen", "GSlensFlareInit", "GSmovieInit", "menuInit", "GSgappCreate", "fadeInit",
                           "GSfilterInitialise", "GSeffectInitSystem", "deckInit", "GSthreadCreate", "menuNintendo", "menuNintendoWarning",
                           "gsfsys.toc", "GSfsysReadWait", "first.fsys", "menuOpen", "common.fsys",
                           "88: 69 tables with 77 rows are ready", "floorLayerConfigLoad", "GSmsgFontOpen", "floorMappingCommonScript",
                           "savedataCreate", "fightInit", "GSflagInit", "cameraInit", "lightInit", "heroMoveAllInit", "peopleInit",
                           "memcardInitialize", "floorInit", "_setSystemVars", "room.fsys", "music.fsys"}) {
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
  CHECK(saw_logo, "the logo was there to look at");
  // The tables were turned round: the game finds the room by its number.
  CHECK(floorDataBiosGetFloorID(floorDataBiosGetPtr(0x399)) == 0x399 && !floorDataBiosGetPtr(0x398), "the room is known by its number");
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
  main_texture("tex_warning", texture(608, 448, 0xF800, 0x07E0));
  main_texture("tex_warning_pstar", texture(608, 48, 0x001F, 0x001F));
  static char name[] = "xd";
  static char* args[] = {name, nullptr};
  xd_game_main(1, args);
  return 1;
}
