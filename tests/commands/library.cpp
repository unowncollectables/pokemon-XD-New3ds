// The rest of a 3DS for citro3d and libctru's own command writing, which are compiled from the
// user's copies of their source: memory, the queue, and a reader of finished command lists.
//
// Lists are read when the program waits for the chip, as late as they can be. So memory that is
// used again too early shows. What the chip does with its registers is not simulated here; the
// reader only keeps them, as the public descriptions of the PICA200 have them.
#include <3ds.h>
#include <citro3d.h>
#include <sys/mman.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "same_draws.h"
// The library's own, from beside its source
extern "C" {
#include "internal.h"
}

namespace {

[[noreturn]] void stop(const char* why) { std::printf("stopped: %s\n", why); std::exit(1); }

// ---- Memory, at the addresses of a 3DS

constexpr uintptr_t kLinear = 0x30000000, kVideo = 0x1F000000;
struct Memory {
  uintptr_t from; size_t size;
  std::map<uintptr_t, size_t> pieces;
  void* take(size_t n, size_t align) {
    n = (n + 15) & ~size_t(15);
    uintptr_t at = from;
    for (auto& p : pieces) {
      if (at + n <= p.first) break;
      at = (p.first + p.second + align - 1) & ~(align - 1);
    }
    if (at + n > from + size) return nullptr;
    pieces[at] = n;
    return reinterpret_cast<void*>(at);
  }
  void give(void* p) { if (!pieces.erase(reinterpret_cast<uintptr_t>(p))) stop("memory given back that was not taken"); }
} linear = {kLinear, 48u << 20, {}}, video = {kVideo, 6u << 20, {}};

const u8* atPhysical(u32 a) {
  if (a >= 0x18000000u && a < 0x18600000u) return reinterpret_cast<const u8*>(uintptr_t(a - 0x18000000u + kVideo));
  return reinterpret_cast<const u8*>(uintptr_t(a + 0x10000000u));
}

// ---- The chip's registers

u32 reg[0x300], fog[128], vec[96][4], fixed[12][3], code[4096], codeAt, fogAt, vecAt, vecWord, fixedAt, fixedWord;
bool vec32;
std::vector<uint64_t> states;

uint64_t hash(uint64_t h, const void* p, size_t n) {
  for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const u8*>(p)[i]) * 0x100000001B3ull;
  return h;
}

// What only starts something, or is a door to memory of the chip that is kept apart, or an address.
bool door(u32 r) {
  return r == 0x085 || r == 0x095 || r == 0x09D || r == 0x010 || r == 0x063 || r == 0x110 || r == 0x111 || r == 0x227 || r == 0x22E || r == 0x22F || (r >= 0x231 && r <= 0x235) || r == 0x245 ||
         r == 0x25F || r == 0x0E6 || (r >= 0x0E8 && r <= 0x0EF) || (r >= 0x203 && r < 0x227 && (r - 0x203) % 3 == 0) || (r >= 0x2C0 && r <= 0x2DF) || (r >= 0x290 && r < 0x2B0);
}

void drawn() {
  uint64_t h = 0xCBF29CE484222325ull;
  for (u32 r = 0; r < 0x300; r++) if (!door(r)) { const u32 v = r == 0x080 ? reg[r] & ~0x10000u : reg[r]; h = hash(h, &v, 4); }
  h = hash(h, fog, sizeof fog);
  h = hash(h, vec, sizeof vec);
  h = hash(h, fixed, sizeof fixed);
  h = hash(h, code, sizeof code);
  // The vertices that it names, in place of their addresses
  const u32 base = reg[0x200] << 3, n = reg[0x228];
  const u16* index = reinterpret_cast<const u16*>(atPhysical(base + (reg[0x227] & 0x0FFFFFFF)));
  h = hash(h, index, n * 2);
  for (int b = 0; b < 12; b++) {
    const u32 stride = reg[0x205 + 3 * b] >> 16 & 0xFF, count = reg[0x205 + 3 * b] >> 28;
    u32 bytes = 0;
    for (u32 c = 0; c < count; c++) {
      const u32 id = (c < 8 ? reg[0x204 + 3 * b] >> 4 * c : reg[0x205 + 3 * b] >> 4 * (c - 8)) & 15;
      const u32 format = (id < 8 ? reg[0x201] >> 4 * id : reg[0x202] >> 4 * (id - 8)) & 15;
      static const u32 size[4] = {1, 1, 2, 4};
      bytes += size[format & 3] * ((format >> 2) + 1);
    }
    for (u32 i = 0; count && i < n; i++) h = hash(h, atPhysical(base + reg[0x203 + 3 * b] + index[i] * stride), bytes);
  }
  for (u32 unit : {0x085, 0x095, 0x09D}) if (reg[unit]) h = hash(h, atPhysical(reg[unit] << 3), 256);  // and its textures
  // XD_DRAW=n prints what the n-th draw of each run finds, to see what differs.
  static const char* const wanted = std::getenv("XD_DRAW");
  if (wanted && states.size() == size_t(std::atoi(wanted))) {
    std::printf("draw %s\n", wanted);
    for (u32 r = 0; r < 0x300; r++) if (!door(r) && reg[r]) std::printf("register %03X %08X\n", r, reg[r]);
    for (int v = 0; v < 96; v++) std::printf("vector %d %08X %08X %08X %08X\n", v, vec[v][0], vec[v][1], vec[v][2], vec[v][3]);
    for (int v = 0; v < 12; v++) std::printf("fixed %d %08X %08X %08X\n", v, fixed[v][0], fixed[v][1], fixed[v][2]);
    std::printf("fog %llx\n", static_cast<unsigned long long>(hash(1, fog, sizeof fog)));
    std::printf("indices %llx\n", static_cast<unsigned long long>(hash(1, index, n * 2)));
  }
  states.push_back(h);
}

void write(u32 r, u32 v, u32 mask) {
  if (r >= 0x300) stop("a command for a register that isn't there");
  u32 bits = 0;
  for (int i = 0; i < 4; i++) if (mask >> i & 1) bits |= 0xFFu << 8 * i;
  reg[r] = (reg[r] & ~bits) | (v & bits);
  if (r == 0x0E6) fogAt = v & 127;
  else if (r >= 0x0E8 && r <= 0x0EF) fog[fogAt++ & 127] = v;
  else if (r == 0x2C0) { vecAt = v & 0xFF; vec32 = v >> 31; vecWord = 0; }
  else if (r >= 0x2C1 && r <= 0x2C8) {
    if (!vec32) stop("a vector of 24-bit numbers: this shader has none");
    if (vecAt >= 96) stop("a vector that isn't there");
    vec[vecAt][vecWord++] = v;
    if (vecWord == 4) { vecWord = 0; vecAt++; }
  } else if (r == 0x232) { fixedAt = v; fixedWord = 0; }
  else if (r >= 0x233 && r <= 0x235) { if (fixedAt >= 12) stop("an attribute that isn't there"); fixed[fixedAt][fixedWord++ % 3] = v; }
  else if (r == 0x2CB) codeAt = v;
  else if (r >= 0x2CC && r <= 0x2D3) code[codeAt++ & 4095] = v;
  else if (r == 0x22F) drawn();
}

void read(const u32* p, u32 words) {
  for (u32 at = 0; at + 1 < words;) {
    const u32 first = p[at], head = p[at + 1], more = head >> 20 & 0xFF, mask = head >> 16 & 15;
    u32 r = head & 0xFFFF;
    write(r, first, mask);
    for (u32 i = 0; i < more; i++) write(head >> 31 ? ++r : r, p[at + 2 + i], mask);
    at += 2 + more + (more & 1);
  }
}

// ---- The queue

struct Entry { const u32* list; u32 words; };
std::vector<Entry> queue;
bool running;
void work() {
  if (!running) return;
  for (const Entry& e : queue) read(e.list, e.words);
  queue.clear();
}
aptHookCookie* homeHook;

// ---- The shader's names, from its text

std::vector<DVLE_uniformEntry_s> uniforms;
std::string names;
DVLE_s part;
DVLB_s whole;
u32 program[512], descriptions[128];

}  // namespace

void prepare(const char* shader) {
  for (const Memory* m : {&linear, &video})
    if (mmap(reinterpret_cast<void*>(m->from), m->size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != reinterpret_cast<void*>(m->from)) stop("no memory at a 3DS's addresses");
  std::ifstream f(shader);
  if (!f) stop("no shader");
  u32 nextVec = 0x10, nextInteger = 0x70, nextSwitch = 0x78;
  for (std::string line; std::getline(f, line);) {
    std::istringstream words(line.substr(0, line.find(';')));
    std::string kind, rest;
    words >> kind;
    u32* next = kind == ".fvec" ? &nextVec : kind == ".ivec" ? &nextInteger : kind == ".bool" ? &nextSwitch : nullptr;
    if (!next) continue;
    std::getline(words, rest);
    std::istringstream list(rest);
    for (std::string n; std::getline(list, n, ',');) {
      n.erase(0, n.find_first_not_of(" \t"));
      n.erase(n.find_last_not_of(" \t\r") + 1);
      const size_t open = n.find('[');
      const u32 size = open == std::string::npos ? 1 : u32(std::atoi(n.c_str() + open + 1));
      uniforms.push_back({u32(names.size()), u16(*next), u16(*next + size - 1)});
      names += n.substr(0, open) + '\0';
      *next += size;
    }
  }
  // As long as a program can be, for the largest draw.
  for (u32& w : program) w = 0x12345678;
  part.type = VERTEX_SHDR;
  part.dvlp = &whole.DVLP;
  part.uniformTableSize = u32(uniforms.size());
  part.uniformTableData = uniforms.data();
  part.symbolTableData = names.data();
  part.outmapData[0] = 1;
  whole.numDVLE = 1;
  whole.DVLP = {512, program, 128, descriptions};
  whole.DVLE = &part;
}
std::vector<uint64_t> takeDraws() { running = true; work(); return std::move(states); }
void libraryOver() {
  memset(C3Di_GetContext(), 0, sizeof(C3D_Context));
  for (u32* m : {reg, fog, vec[0], fixed[0], code}) memset(m, 0, m == reg ? sizeof reg : m == fog ? sizeof fog : m == vec[0] ? sizeof vec : m == fixed[0] ? sizeof fixed : sizeof code);
}
bool returnFromHome() {
  if (!homeHook) stop("the library has no hook for the HOME menu");
  homeHook->callback(APTHOOK_ONSUSPEND, homeHook->param);
  homeHook->callback(APTHOOK_ONRESTORE, homeHook->param);
  return true;
}

extern "C" {
u32 __ctru_linear_heap = kLinear, __ctru_linear_heap_size = 48u << 20;

DVLB_s* DVLB_ParseFile(u32*, u32) { return &whole; }
void DVLB_Free(DVLB_s*) {}
s8 DVLE_GetUniformRegister(DVLE_s* d, const char* name) {
  for (u32 i = 0; i < d->uniformTableSize; i++) if (!strcmp(d->symbolTableData + d->uniformTableData[i].symbolOffset, name)) return s8(d->uniformTableData[i].startReg - 0x10);
  return -1;
}

void svcBreak(UserBreakType) { stop("the library stopped the program (svcBreak)"); }
u64 svcGetSystemTick(void) { return 0; }
void* linearAlloc(size_t n) { return linear.take(n, 0x80); }
void* linearMemAlign(size_t n, size_t align) { return linear.take(n, align < 0x80 ? 0x80 : align); }
void linearFree(void* p) { memset(p, 0xEE, linear.pieces[reinterpret_cast<uintptr_t>(p)]); linear.give(p); }
void* vramAlloc(size_t n) { return video.take(n, 0x80); }
void* vramAllocAt(size_t n, vramAllocPos) { return video.take(n, 0x80); }
void vramFree(void* p) { video.give(p); }
u32 osConvertVirtToPhys(const void* p) {
  const uintptr_t a = reinterpret_cast<uintptr_t>(p);
  return a >= kLinear && a < kLinear + (48u << 20) ? u32(a - 0x10000000u) : a >= kVideo && a < kVideo + (6u << 20) ? u32(a - kVideo + 0x18000000u) : 0;
}
Result GSPGPU_FlushDataCache(const void*, u32) { return 0; }
void gspSetEventCallback(GSPGPU_Event, ThreadFunc, void*, bool) {}
GSPGPU_Event gspWaitForAnyEvent(void) { return GSPGPU_EVENT_VBlank0; }
void gspWaitForEvent(GSPGPU_Event, bool) {}
u8* gfxGetFramebuffer(gfxScreen_t, gfx3dSide_t, u16*, u16*) { stop("a picture for the screen"); }
void gfxScreenSwapBuffers(gfxScreen_t, bool) {}
double osTickCounterRead(const TickCounter*) { return 0; }
void aptHook(aptHookCookie* c, aptHookFn f, void* p) { c->callback = f; c->param = p; homeHook = c; }
void aptUnhook(aptHookCookie*) { homeHook = nullptr; }

void GX_BindQueue(gxCmdQueue_s*) {}
Result GX_ProcessCommandList(u32* list, u32 bytes, u8 flags) {
  if (!(flags & GX_CMDLIST_FLUSH)) stop("a list that the chip may not find in memory");
  if ((reinterpret_cast<uintptr_t>(list) | bytes) & 15) stop("a list that doesn't begin or end at 16 bytes");
  if (!osConvertVirtToPhys(list)) stop("a list outside the chip's memory");
  if (queue.size() == 32) stop("the queue is full");
  queue.push_back({list, bytes / 4});
  return 0;
}
Result GX_DisplayTransfer(u32*, u32, u32*, u32, u32) { return 0; }
Result GX_TextureCopy(u32*, u32, u32*, u32, u32, u32) { return 0; }
Result GX_MemoryFill(u32*, u32, u32*, u16, u32*, u32, u32*, u16) { return 0; }
void gxCmdQueueClear(gxCmdQueue_s*) { if (!queue.empty()) stop("the queue is emptied while the chip is at it"); }
void gxCmdQueueRun(gxCmdQueue_s*) { running = true; }
void gxCmdQueueStop(gxCmdQueue_s*) { running = false; }
bool gxCmdQueueWait(gxCmdQueue_s*, s64) { work(); return true; }
}
