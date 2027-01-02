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
#include "made_files.h"
#include "made_group.h"
#include "make_movie.h"
#include "module_maker.h"
#include "xd_movie_screen.h"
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
void t_print(const char* s) {
  record += s;
  if (std::getenv("XD_LOG")) { std::printf("%s", s); std::fflush(stdout); }
}
void t_stop(const char* s, int) { std::printf("%s\nstopped: %s\n", record.c_str(), s); leave(1); }
void t_fatal(const char* s) { t_stop(s, 1); }
void t_exit_call(int, uint32_t) { t_stop("the game left", 1); }
void t_not_ours(const char* name) { t_stop(name, 1); }
#ifdef __i386__
// Ubuntu's 32-bit mathematics library for programs like this one leaves out the name, not the function.
double __ieee754_fmod(double, double);
double fmod(double a, double b) { return __ieee754_fmod(a, b); }
#endif
int t_checks;
void t_failed(const char*, int, const char* what, long long, long long) { t_stop(what, 1); }

// The sound output: takes a block every 5 ms, and nobody hears it.
static void (*sound_ticks)(void);
const XdChip* xd_out_chip(void) { return nullptr; }
XdOutStart xd_out_start(void (*want)(void)) { sound_ticks = want; return XD_OUT_OK; }
unsigned xd_out_result(void) { return 0; }
void xd_out_stop(void) { sound_ticks = nullptr; }
void xd_out_lock(void) {}
void xd_out_unlock(void) {}

static void play_blocks() {
  static int64_t played;
  const int64_t due = xd_host_ticks() / (XD_TICKS_PER_SEC / 200);
  if (!sound_ticks) { played = due; return; }
  for (; played < due; played++) {
    static int16_t block[2 * XD_TICK_SAMPLES];
    xd_sound_mix(block);
    sound_ticks();
  }
}

static int waits;
static void player();
static void follow();
static void slow_down();
static void look_at_warning();
static void look_at_logo();
static bool saw_logo, in_room;
void __real_xd_host_wait(int64_t until);
void __wrap_xd_host_wait(int64_t until) {
  if (!chip::idle()) chip::finish();
  const int64_t now = xd_host_ticks() / (XD_TICKS_PER_SEC / 10);  // tenths of a second
  slow_down();
  player();
  follow();
  // With a folder for pictures (see scenes.h), one is kept every second from the 7th on.
  static const bool keep = std::getenv("XD_PICTURES");
  static int64_t kept = 60;
  if (keep && now % 10 == 2 && now > kept) {
    kept = now;
    char name[32];
    std::snprintf(name, sizeof name, "%03d", int(now / 10));
    std::vector<painter::Rgba> px;
    for (auto& p : chip::screen().px) px.push_back({p.r, p.g, p.b, 255});
    savePicture(name, 400, 240, px);
  }
  static int64_t logo_from;
  if (!logo_from && record.find(" s, common.fsys") != std::string::npos) logo_from = now;
  const bool logo = logo_from && now < logo_from + 10;
  chip::blind = now > 0 && (now < 41 || now > 45) && !(logo && !saw_logo) && !in_room && !(keep && now > 60 && now % 10 < 3);
  if (now == 45) look_at_warning();
  if (logo) look_at_logo();
  play_blocks();
  if (++waits > 200000) t_stop("the game doesn't get on", 1);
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

using made::Bytes;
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

using made::add;
using made::fill;

enum { FIRST = 13, COMMON = 10, EMPTY = 20, TITLE = 21, HOME = 22, MUSIC = 0x99, PEOPLE = 0x9A, FIELD = 11, NAMES = 23, MOVIE = 2009, MOVIE2 = 2010, MOVIE3 = 2012, CHOICES = 0xA8C, PLAIN = 0x7100, PACKED = 0x7200, BYTES = 150000 };
enum { LOGO = 0x06521200, STICK = 0x0AB21200, SHADOW = 0x1F3A1200, MODULE = 0x00581C00, DECK = 0x00013400, POOL = 0x00011600, PROJECT = 0x00021600, DIRECTORY = 0x00031600 };
static uint8_t content(unsigned id, unsigned i) { return uint8_t(id == PLAIN ? i * 7 + (i >> 8) : (i / 24) * 5 + i % 3); }

static Bytes long_file(unsigned id) {
  Bytes data;
  for (unsigned i = 0; i < BYTES; i++) data.push_back(content(id, i));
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

enum Kind { FLASH = 24, NO_KIND = 0, MAP = 1, MODEL = 2, SCRIPT = 7, MOVIE_HEAD = 22, MOVIE_FRAMES = 23, TEXTURE = 9, LINKED = 14, SOUNDS = 11, TEAMS = 26 };
struct File { unsigned id; Kind kind; Bytes data; bool pack; };
static Bytes package(const std::vector<File>& files) {
  const unsigned n = unsigned(files.size());
  const unsigned heads = 0x50 + (4 * n + 15) / 16 * 16;
  const unsigned name = heads + 0x70 * n;
  Bytes file((name + 5 + 31) / 32 * 32);
  std::memcpy(&file[name], "made", 5);
  std::memcpy(file.data(), "FSYS", 4);
  big(&file[0x0C], n, 4), big(&file[0x1C], unsigned(file.size()), 4), big(&file[0x40], 0x50, 4);  // files; bytes of this head; the list
  for (unsigned i = 0; i < n; i++) {
    const unsigned at = heads + 0x70 * i;
    const Bytes data = files[i].pack ? packed(files[i].data) : files[i].data;
    big(&file[0x50 + 4 * i], at, 4);
    big(&file[at], files[i].id, 4), big(&file[at + 4], unsigned(file.size()), 4), big(&file[at + 8], unsigned(files[i].data.size()), 4);
    big(&file[at + 0x0C], files[i].pack ? 0x80000000u : 0, 4), big(&file[at + 0x14], unsigned(data.size()), 4), big(&file[at + 0x1C], name, 4), big(&file[at + 0x20], files[i].kind, 4);
    file.insert(file.end(), data.begin(), data.end());
    fill(file, 32);
  }
  return file;
}

// ---- Scripts.

enum { FLOOR = 0x26, MENU = 0x28, FADE = 0x29, HERO = 0x2B };  // classes of the script machine

// Functions that every room can use. The game asks for 8 and 9 itself: fade in, fade out.
static Bytes common_script() {
  made::Script s;
  for (int i = 0; i < 26; i++) {
    s.function("common");
    if (i == 8 || i == 9) s.call(FADE, 0x10, {s.whole(0), s.whole(i == 8 ? 2 : 3), s.number(0.25f)}), s.call(FADE, 0x11, {s.whole(0), s.whole(1)});
    s.end();
  }
  return s.file();
}
// A menu's room does nothing but open its menu.
static Bytes menu_script(int type, int method) {
  made::Script s;
  s.function("preprocess"), s.end();
  s.function("hero_main"), s.call(type, method, {s.whole(0)}), s.end();
  s.function("postprocess"), s.end();
  return s.file();
}
static Bytes room_script() {
  made::Script s;
  s.function("preprocess"), s.end();
  s.function("hero_main"), s.again_and_again(HERO, 0x11);  // walk about
  s.function("postprocess"), s.end();
  return s.file();
}

// ---- The people.

static const struct { unsigned row, model; } PEOPLE_ROWS[] = {{2, 0x16C90400}, {45, 0x195B0400}, {90, 0x19540400}, {3, 0x16C70400}};
static Bytes person() {
  made::Scene s;
  s.joints = 40;
  s.size[0] = 4, s.size[1] = 16, s.size[2] = 2;
  s.low = 0xFF0000FF, s.high = 0xFFFF00FF;
  return made::scene(s);
}
static Bytes home() {
  made::Scene s;
  s.size[0] = s.size[2] = 100, s.size[1] = 60;
  s.low = 0x0000FFFF, s.high = 0x00FF00FF;
  s.floor = s.camera = true;
  return made::scene(s);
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
void menuGeniusInit(void);
void menuAutoDemoInit(void);
void menuAutoDemoMain(void);
void menuAutoDemoExit(void);
void menuGeniusMain(void);
void menuGeniusExit(void);
void menuTitleInit(void);
void menuTitleMain(void);
void menuTitleExit(void);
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
    const unsigned rows = name == "table_res" ? 3 : name == "floordata" ? 7 : name == "peopleInfoData" ? 91 : name == "flag_data" ? 3 : name == "flag_level" ? 4 : name == "snd_wave_data" ? 64 : 1;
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
  // The banks of sounds, all the same one: where their tables are, and the
  // name of the file with the samples.
  const unsigned file_name = mod_room(16, 4);
  std::memcpy(mod_at(file_name), "made.samp", 10);
  for (unsigned bank = 1; bank < 64; bank++) {
    const unsigned row = rows_at["snd_wave_data"] + 0x18 * bank;
    big(mod_at(row + 2), GROUP, 2);
    big(mod_at(row + 4), COMMON, 4), big(mod_at(row + 8), POOL, 4), big(mod_at(row + 12), PROJECT, 4), big(mod_at(row + 16), DIRECTORY, 4);
    mod_link(row + 20, file_name);
  }
  // The letters and the texts for the game's messages, and the script all rooms share.
  const std::string letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?-.,ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
  const Bytes shared[] = {made::fonts(10, 14, 0x60),
                          made::texts(0x6000, "made", {{0x3B1D, letters}, {0x3B1E, letters}, {0x3B20, "ONE"}, {0x3B21, "TWO"}, {0x3B22, "THREE"}}), common_script()};
  for (unsigned i = 0; i < 3; i++) {
    const unsigned place = mod_room(unsigned(shared[i].size()), 32);
    std::memcpy(mod_at(place), shared[i].data(), shared[i].size());
    mod_link(rows_at["table_res"] + 4 * i, place);
  }
  // The rooms on the way. The menus bring their own functions; the others have a script.
  const struct { unsigned id, kind, package; const void* functions[3]; } rooms[] = {
#define F(a, b, c) {reinterpret_cast<void*>(a), reinterpret_cast<void*>(b), reinterpret_cast<void*>(c)}
      {0x399, 5, EMPTY, F(menuTpcInit, menuTpcMain, menuTpcExit)},
      {0x39A, 5, EMPTY, F(menuGeniusInit, menuGeniusMain, menuGeniusExit)},
      {0x39C, 5, EMPTY, F(menuAutoDemoInit, menuAutoDemoMain, menuAutoDemoExit)},
      {0x384, 5, TITLE, F(menuTitleInit, menuTitleMain, menuTitleExit)},
      {0x390, 5, NAMES, {}},
      {0xB6, 1, HOME, {}},
#undef F
  };
  for (unsigned i = 0; i < sizeof rooms / sizeof *rooms; i++) {
    const unsigned room = rows_at["floordata"] + 0x40 * (i + 1);  // the first row is for no room at all
    mod_at(room)[1] = uint8_t(rooms[i].kind);
    big(mod_at(room + 2), rooms[i].id, 2);
    for (unsigned k = 0; k < 5; k++) big(mod_at(room + 0x2C + 4 * k), rooms[i].package, 4);  // one package for all languages
    for (unsigned k = 0; k < 3; k++) if (rooms[i].functions[k]) mod_link_main(room + 0x1C + 4 * k, console_address(rooms[i].functions[k]));
  }
  // Who can walk about, and with which model. The game asks for these by their place in the list.
  for (auto& who : PEOPLE_ROWS) {
    const unsigned row = rows_at["peopleInfoData"] + 0x34 * who.row;
    big(mod_at(row + 4), who.model, 4);
    for (unsigned k = 0; k < 2; k++) big(mod_at(row + 8 + 4 * k), made::real(4), 4);  // the length of a step
    big(mod_at(row + 16), made::real(3), 4);
  }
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

static Bytes table(const uint8_t* p) { return Bytes(p, p + TABLE_SIZE); }

static Bytes nothing() { return package({{PLAIN + 1, NO_KIND, Bytes(64), false}}); }
// A short film, in the two pieces the game keeps one in.
static Bytes film(int frames) {
  MovieOptions o = {};
  o.width = 320, o.height = 240, o.frames = frames, o.rate = 29.97f, o.picture.step = 12;
  MovieBytes thp = {};
  make_movie(&thp, &o, nullptr);
  const Bytes file = package({{0x07010000, MOVIE_HEAD, Bytes(thp.p, thp.p + 0x60), false}, {0x07020000, MOVIE_FRAMES, Bytes(thp.p + 0x60, thp.p + thp.n), false}});
  bytes_free(&thp);
  return file;
}

// An animation without any picture in it: only the names of its frames, which the title waits for.
static Bytes title_frames() {
  Bytes file(0x30);
  const struct { int frame; const char* name; } names[] = {{0, "start"}, {30, "end"}, {40, "window"}, {41, "back"}, {45, "menu_play"}, {50, "menu_end"}, {52, "back_play"}, {58, "back_end"}};
  const int frames = 60;
  big(&file[6], frames, 2), big(&file[0x18], 1, 2), big(&file[0x1A], 1, 2);
  for (int f = 0; f < frames; f++) {
    for (auto& n : names) if (n.frame == f) {
      add(file, 43), add(file, 16), add(file, 4);  // the name is behind its own place
      const size_t at = file.size();
      file.resize(at + 12);
      std::memcpy(&file[at], n.name, std::strlen(n.name));
    }
    add(file, 1), add(file, 4), add(file, unsigned(f));
  }
  add(file, 0), add(file, 0);
  return file;
}

static void disc() {
  make_group();
  fake_disc(DISC_FOLDER);  // the game's code, and a main program without anything in it
  Bytes index(0x20), names;
  std::memcpy(index.data(), "FSYSTOC", 7);
  const struct { unsigned id; const char* name; } groups[] = {{COMMON, "common"}, {FIELD, "field"}, {FIRST, "first"}, {EMPTY, "empty"}, {TITLE, "title"}, {HOME, "home"}, {NAMES, "names"},
                                                              {MUSIC, "music"}, {PEOPLE, "people"}, {MOVIE, "movie"}, {MOVIE2, "movie2"}, {MOVIE3, "movie3"}, {CHOICES, "choices"}};
  const unsigned group_count = sizeof groups / sizeof *groups;
  big(&index[8], group_count, 4), big(&index[0x10], 0x20, 4);
  for (auto& g : groups) {
    add(index, g.id), add(index, unsigned(0x20 + 16 * group_count + names.size())), add(index, 0), add(index, 0);
    names.insert(names.end(), g.name, g.name + std::strlen(g.name) + 1);
  }
  index.insert(index.end(), names.begin(), names.end());

  const struct { const char* name; Bytes data; } files[] = {
      {"gsfsys.toc", index},
      {"first.fsys", package({{PLAIN, NO_KIND, long_file(PLAIN), false}, {PACKED, NO_KIND, long_file(PACKED), true}, {LOGO, TEXTURE, texture(640, 480, 0xFFE0, 0x07FF), true}})},
      {"made.samp", Bytes(made_samples, made_samples + SAMPLES_SIZE)},
      {"empty.fsys", nothing()},
      {"field.fsys", nothing()},
      {"choices.fsys", nothing()},
      {"title.fsys", package({{0x22140400, MAP, home(), false}, {0x1FE03000, FLASH, title_frames(), false}, {0x00030E00, SCRIPT, menu_script(FLOOR, 0x25), false}})},
      {"names.fsys", package({{0x00040E00, SCRIPT, menu_script(MENU, 0x25), false}})},
      {"home.fsys", package({{0x00050400, MAP, home(), false}, {0x00050E00, SCRIPT, room_script(), false}})},
      {"people.fsys", package({{0x16C90400, MODEL, person(), false}, {0x16C70400, MODEL, person(), false}, {0x195B0400, MODEL, person(), false}, {0x19540400, MODEL, person(), false}})},
      {"movie.fsys", film(12)},
      {"movie2.fsys", film(12)},
      {"movie3.fsys", film(180)},
      {"music.fsys", nothing()},
      {"common.fsys", package({{MODULE, LINKED, module(), true}, {DECK, TEAMS, deck(), false}, {POOL, SOUNDS, table(made_pool), false},
                                {PROJECT, SOUNDS, table(made_project), false}, {DIRECTORY, SOUNDS, table(made_sdir), false}, {STICK, TEXTURE, texture(64, 64, 0xFFFF, 0), false}, {SHADOW, TEXTURE, texture(64, 64, 0xFFFF, 0), false}})}};
  Bytes tree, text = {0};
  add(tree, 0x01000000), add(tree, 0), add(tree, unsigned(1 + sizeof files / sizeof *files));
  for (auto& f : files) {
    add(tree, unsigned(text.size())), add(tree, 0x10000), add(tree, unsigned(f.data.size()));
    text.insert(text.end(), f.name, f.name + std::strlen(f.name) + 1);
    vh_put((std::string("game/files/") + f.name).c_str(), f.data.data(), uint32_t(f.data.size()));
  }
  tree.insert(tree.end(), text.begin(), text.end());
  vh_put("game/sys/fst.bin", tree.data(), uint32_t(tree.size()));
}

// ---- The player.

// Most runs take the presses from the file that a test on the emulator takes too. With a press
// time the player is this one: once at the first screen, once in the film that the title shows when
// nobody presses anything for a minute, and once at the title behind it, no longer than that.
// A real 3DS gathers presses 250 times a second, so one that is over between two looks counts.
static const char END_OF_FILM[] = " s, a button ends it";
static int slow, press_ms;  // both in ms: what every picture takes longer; the press
static void player() {
  static int64_t last;
  const int64_t now = xd_host_ticks(), ms = XD_TICKS_PER_SEC / 1000;
  const auto pressed = [&](const char* what, int key, const char* behind = "") {
    const size_t from_there = record.find(behind), at = from_there == std::string::npos ? from_there : record.find(what, from_there);
    if (at == std::string::npos) return 0;
    const int64_t from = (std::atoll(record.c_str() + record.find(' ', record.rfind('\n', at))) + 4) * XD_TICKS_PER_SEC;
    return from < now && from + press_ms * ms > last ? key : 0;
  };
  if (press_ms) vh_buttons.held = pressed(" s, 112 opens", XD_KEY_A) | pressed(" s, 2012", XD_KEY_A) | pressed(" s, is ready", XD_KEY_START, END_OF_FILM);
  last = now;
}

// The hero's place when he can walk, and at the end.
extern "C" void heroMoveGetHeroPos(float pos[3]);
static float first[3], end[3];
static bool saw_room;
static void look_at_room();
static void follow() {
  static bool walks;
  static int64_t since;
  if (walks && !since) since = xd_host_ticks();
  in_room = since && !saw_room && xd_host_ticks() > since + XD_TICKS_PER_SEC;
  if (in_room) look_at_room();
  if (!walks && record.find(" s, can walk") != std::string::npos) walks = true, heroMoveGetHeroPos(first);
  if (record.find("\npresses: ") != std::string::npos && record.find(" s, all done") != std::string::npos) heroMoveGetHeroPos(end), finished();
  if (press_ms && record.find(" s, takes the button") != std::string::npos) finished();
}

// ---- What has to come of it.

// The game's first screen waits for a button: the larger picture in the corner of its 640 by
// 480, and over it the smaller one, which comes and goes.
static bool looked;
// Each picture takes the game so much longer.
static void slow_down() {
  static long seen;
  if (seen != chip::count.presents) seen = chip::count.presents, vh_advance(int64_t(slow) * (XD_TICKS_PER_SEC / 1000));
}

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
static void look_at_logo() {
  if (saw_logo) return;
  const auto px = chip::screen().px;
  const auto &top = px[60 * 400 + 200], &bottom = px[180 * 400 + 200];
  if (top.g < 100) return;  // the red picture of the first screen may still stand
  saw_logo = true;
  CHECK(top.r > 100 && top.b < 10, "the upper half of the logo is yellow: %d %d %d", top.r, top.g, top.b);
  CHECK(bottom.r < 10 && bottom.g > 100 && bottom.b > 100, "the lower half of the logo is blue: %d %d %d", bottom.r, bottom.g, bottom.b);
}

// A second after he can walk he still stands: in the middle, yellow on top and red below, on
// the blue ground before a wall that gets green towards its top.
static void look_at_room() {
  const auto px = chip::screen().px;
  const auto at = [&](int x, int y) { return px[size_t(y * 400 + x)]; };
  static const int64_t began = xd_host_ticks();  // until the first picture that isn't left out is there
  if (at(200, 200).g > 30 && xd_host_ticks() < began + XD_TICKS_PER_SEC / 2) return;
  saw_room = true;
  long hero = 0, yellow_above = 0;
  for (int y = 90; y < 150; y++) for (int x = 180; x < 220; x++) {
    const auto p = at(x, y);
    if (p.r < 150 || p.b > 60) continue;
    hero++, yellow_above += p.g > 128 && y < 120;
  }
  CHECK(hero > 300 && yellow_above > 50, "the hero stands in the middle of the room: %ld pixels, %ld of them yellow", hero, yellow_above);
  CHECK(at(200, 200).b > 200 && at(200, 200).g < 30, "he stands on the blue ground: %d %d %d", at(200, 200).r, at(200, 200).g, at(200, 200).b);
  CHECK(at(200, 36).g > 150 && at(200, 36).r < 30, "behind him is the wall: %d %d %d", at(200, 36).r, at(200, 36).g, at(200, 36).b);
}

extern "C" void* GSresGetResource(unsigned group, unsigned id);
extern "C" void* floorDataBiosGetPtr(unsigned id);
extern "C" unsigned floorDataBiosGetFloorID(void* floor);
static void finished() {
  if (press_ms) {
    const size_t at = record.find(" s, takes the button"), film = record.find(END_OF_FILM), begun = record.find(" s, 112 gives 0");
    const auto seconds = [&](size_t there) { return std::atof(record.c_str() + record.find(' ', record.rfind('\n', there))); };
    CHECK(at != std::string::npos && film < at && begun < film && seconds(begun) < 10 && seconds(film) < seconds(record.find(" s, 2012")) + 5, "the first screen, the film and the title each took their one press of %d ms", press_ms);
    std::printf("%d ms more a picture, presses of %d ms: %ld pictures\n", slow, press_ms, chip::count.presents);
    if (failures) std::printf("%s", record.c_str());
    leave(result());
  }
  // The steps are in the game's order, and the log has each.
  size_t at = 0;
  for (const char* step : {"pokecoloInitRomVersion", "GSmemInitSysdolAllocator", "GSgfxInit", "the first picture is shown", "ARInit",
                           "pokecoloMain", "GSthreadInit", "GStextureInit", "GSmodelInit", "GSpartInit", "GSmaterialInit", "GScameraInit",
                           "GSlightInit", "shapeInit", "GSparticleInit", "GSinputInit", "GSresInit", "GSfloorInit", "GScolsys2Init",
                           "GSmsgFontOpen", "GSmsgOpen", "GSlensFlareInit", "GSmovieInit", "menuInit", "GSgappCreate", "fadeInit",
                           "GSfilterInitialise", "GSeffectInitSystem", "deckInit", "GSthreadCreate", "menuNintendo", "menuNintendoWarning",
                           "gsfsys.toc", "GSfsysReadWait", "first.fsys", "menuOpen", "common.fsys",
                                                      "88: 69 tables with 235 rows are ready", "the chip runs and the mixer has its thread", "made.samp", "floorLayerConfigLoad", "GSmsgFontOpen", "floorMappingCommonScript",
                           "savedataCreate", "fightInit", "GSflagInit", "cameraInit", "lightInit", "heroMoveAllInit", "peopleInit",
                           "memcardInitialize", "floorInit", "_setSystemVars", "empty.fsys", "music.fsys"}) {
    const size_t next = record.find(std::string(" s, ") + step + "\n", at);
    CHECK(next != std::string::npos, "%s is missing, or came too early", step);
    if (next != std::string::npos) at = next;
  }
  for (unsigned id : {unsigned(PLAIN), unsigned(PACKED)}) {
    const uint8_t* p = static_cast<const uint8_t*>(GSresGetResource(FIRST, id));
    CHECK(p, "file %x is in memory", id);
    long wrong = 0;
    for (unsigned i = 0; p && i < BYTES; i++) wrong += p[i] != content(id, i);
    CHECK(!wrong, "file %x: %ld wrong bytes", id, wrong);
  }
  CHECK(looked, "the first screen was there to look at");
  CHECK(saw_logo, "the logo was there to look at");
  CHECK(saw_room, "the room was there to look at");
  // The way there and about: each line is behind the one before.
  at = 0;
  for (const char* step : {"room: 921 (399), a menu", "movie: 2009", "room: 922 (39A), a menu", "movie: 2010", "room: 900 (384) is ready", "title: is ready",
                           "title: takes the button", "menu: 35 answers yes", "menu: 116 opens", "menu: 116 gives 0", "text: 42D9", "menu: 35 answers yes",
                           "room: 912 (390) is ready", "menu: 65 gives 1", "menu: 35 answers yes", "room: 182 (B6), a place to walk in", "room: 182 (B6) is ready",
                           "room: 182 (B6), first picture with models in it", "hero: can walk", "hero: has come to 0, -", "hero: has come to -"}) {
    const std::string kind(step, std::strchr(step, ':') + 2), rest(std::strchr(step, ':') + 2);
    size_t next = at;  // "kind: " and, behind the time, the rest
    for (;;) {
      next = record.find(rest, next + 1);
      if (next == std::string::npos) break;
      const size_t line = record.rfind('\n', next) + 1;
      if (!record.compare(line, kind.size(), kind)) break;
    }
    CHECK(next != std::string::npos, "%s is missing, or came too early", step);
    if (next != std::string::npos) at = next;
  }
  CHECK(std::hypot(end[0] - first[0], end[2] - first[2]) < 5, "four ways of a second each bring him back: %.1f, %.1f", end[0], end[2]);
  const uint8_t* banks = static_cast<const uint8_t*>(snd_wave_data);
  CHECK(banks[0x18 + 1] == 1 && banks[3 * 0x18 + 1] == 1 && banks[1] == 0, "both banks of sounds were loaded: %d %d", banks[0x18 + 1], banks[3 * 0x18 + 1]);
  CHECK(memmem(xd_aram(), XD_ARAM_SIZE, made_samples, xd_adpcm_bytes(SHORT)), "its samples are in the sound memory");
  // The tables were turned round: the game finds the room by its number.
  CHECK(floorDataBiosGetFloorID(floorDataBiosGetPtr(0x399)) == 0x399 && !floorDataBiosGetPtr(0x398), "the room is known by its number");
  CHECK(chip::count.presents > 300, "%ld pictures", chip::count.presents);
  std::printf("%ld pictures\n", chip::count.presents);
  std::printf("the hero: %.2f %.2f %.2f, %.2f %.2f %.2f\n", first[0], first[1], first[2], end[0], end[1], end[2]);
  if (failures) std::printf("%s", record.c_str());
  leave(result());
}

int main(int argc, char** argv) {
  if (argc < 2 || !sim::loadShader(argv[1])) return 2;
  testName = "start";
  console();
  slow = argc > 3 ? std::atoi(argv[3]) : 0, press_ms = argc > 4 ? std::atoi(argv[4]) : 0;
  if (!press_ms) {
    FILE* f = argc > 2 ? std::fopen(argv[2], "rb") : nullptr;
    if (!f) return 2;
    static char text[8192];
    vh_put("presses.txt", text, uint32_t(std::fread(text, 1, sizeof text, f)));
    std::fclose(f);
  }
  disc();
  xd_dol_allow_any();
  // The movies' pictures go where the 3DS's converter puts them, so the simulated chip can say
  // whether each is still there when it is read.
  static const XdMovieConverter in_linear_memory = {[](size_t n) { return linearMemAlign(n, 128); }, linearFree, xd_movie_by_cpu.convert,
                                                    [](const void* p, size_t n) { GSPGPU_FlushDataCache(p, u32(n)); }};
  xd_movie_set_converter(&in_linear_memory);
  xd_config config = {};
  config.game_dir = "game";
  config.save_dir = "save", config.presses = "presses.txt";
  xd_system_init(&config);
  main_texture("tex_warning", texture(608, 448, 0xF800, 0x07E0));
  main_texture("tex_warning_pstar", texture(608, 48, 0x001F, 0x001F));
  main_texture("uv_cmn_win_00", texture(136, 24, 0x7BEF, 0xFFFF));  // the frame of every window
  main_texture("uv_cmn_csr_00", texture(128, 88, 0xFFE0, 0xFFE0));
  main_texture("uv_common_icon_00", texture(40, 16, 0xF81F, 0xF81F));
  static char name[] = "xd";
  static char* args[] = {name, nullptr};
  xd_game_main(1, args);
  return 1;
}
