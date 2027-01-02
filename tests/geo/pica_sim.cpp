#include "pica_sim.h"

#include "command_list.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <utility>

namespace sim {
std::vector<Draw> draws;
bool roundTo24 = false;
int instructions = 0, maxExecuted = 0;
long linearBytes = 0;
std::vector<std::string> problems;
void problem(const std::string& s) { for (auto& p : problems) if (p == s) return; problems.push_back(s); }

namespace {

long linearLimit = std::numeric_limits<long>::max();
const float kNan = std::numeric_limits<float>::quiet_NaN();


// 1 sign, 7 exponent, 16 mantissa bits.
float f24(float v) {
  if (!roundTo24 || v == 0 || std::isnan(v) || std::isinf(v)) return v;
  int e;
  const float m = std::frexp(v, &e);
  if (e < -62) return 0;
  return std::ldexp(std::round(m * 131072.0f) / 131072.0f, e);
}

enum Kind { kIn, kTemp, kUnif, kOut };
struct Src { Kind kind; int index; int rel; int swz[4]; bool neg; };  // rel: 1 a0.x, 2 aL
struct Dst { Kind kind; int index; bool mask[4]; bool a0; };
struct Ins { std::string op; Dst d; Src s[3]; int n = 0; int boolReg = 0, loopReg = 0; int jumpElse = 0, jumpEnd = 0; int line = 0; };

std::vector<Ins> code;
std::map<std::string, std::pair<int, int>> fvecs;   // name -> first, size
std::map<std::string, int> bools, aliases, ints;
std::map<std::string, std::pair<int, std::string>> outs;  // name -> slot, semantic
// What a draw takes from the registers. The chip gets a copy with each draw.
struct State {
  float unif[96][4];
  bool boolUnif[16];
  int loop[4][3];                  // times less one, first, step
  float fixedAttr[12][4];
  C3D_AttrInfo attr;
  C3D_BufInfo buf;
  Draw rest;
};
State now_;    // being set
const State* st = &now_;  // of the draw that runs
DVLE_s dvle;
DVLB_s dvlb{&dvle};
shaderInstance_s inst;

int comp(char c) { return c == 'x' || c == 'r' ? 0 : c == 'y' || c == 'g' ? 1 : c == 'z' || c == 'b' ? 2 : c == 'w' || c == 'a' ? 3 : -1; }

std::string strip(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

bool regName(const std::string& n, Kind& k, int& i) {
  auto al = aliases.find(n);
  if (al != aliases.end()) { k = kIn; i = al->second; return true; }
  auto o = outs.find(n);
  if (o != outs.end()) { k = kOut; i = o->second.first; return true; }
  if (n.size() > 1 && (n[0] == 'r' || n[0] == 'v') && isdigit(n[1])) {
    k = n[0] == 'r' ? kTemp : kIn;
    i = atoi(n.c_str() + 1);
    if (i > 15) problem("register out of range: " + n);
    return true;
  }
  return false;
}

bool parseSrc(std::string t, Src& s, int line) {
  s.rel = 0;
  s.neg = t[0] == '-';
  if (s.neg) t = t.substr(1);
  std::string sw;
  const size_t close = t.find(']');
  const size_t dot = t.find('.', close == std::string::npos ? 0 : close);
  if (dot != std::string::npos) { sw = t.substr(dot + 1); t = t.substr(0, dot); }
  for (int i = 0; i < 4; i++) s.swz[i] = sw.empty() ? i : comp(sw[std::min(size_t(i), sw.size() - 1)]);
  int off = 0;
  const size_t br = t.find('[');
  if (br != std::string::npos) {
    std::string in = t.substr(br + 1, t.size() - br - 2);
    t = t.substr(0, br);
    if (in.rfind("a0.x", 0) == 0) { s.rel = 1; in = in.size() > 4 ? in.substr(5) : "0"; }
    else if (in.rfind("aL", 0) == 0) { s.rel = 2; in = in.size() > 2 ? in.substr(3) : "0"; }
    off = atoi(in.c_str());
  }
  auto f = fvecs.find(t);
  if (f != fvecs.end()) {
    s.kind = kUnif;
    s.index = f->second.first + off;
    if (off >= f->second.second) problem("uniform index past its array, line " + std::to_string(line));
    return true;
  }
  if (!regName(t, s.kind, s.index)) return false;
  if (s.kind == kOut) problem("output read, line " + std::to_string(line));
  return true;
}

// The hardware reads at most one uniform per instruction, in fixed places.
void checkOperands(const Ins& i) {
  const std::string at = ", line " + std::to_string(i.line);
  int uniforms = 0;
  for (int k = 0; k < i.n; k++) uniforms += i.s[k].kind == kUnif;
  if (uniforms > 1) problem("two uniforms in one instruction" + at);
  if (i.op == "mad") { if (i.s[0].kind == kUnif) problem("mad can't take a uniform first" + at); }
  else if (i.n == 2 && i.s[1].kind == kUnif) problem("uniform as second operand" + at);
  if (i.d.a0 && i.op != "mova") problem("a0 written by something else than mova" + at);
}

struct Regs { float in[16][4], tmp[16][4], out[7][4]; int a0, aL, left; int n; };

void fetch(const Src& s, const Regs& r, float o[4]) {
  const float* p;
  int i = s.index + (s.rel == 1 ? r.a0 : s.rel == 2 ? r.aL : 0);
  switch (s.kind) {
    case kIn: p = r.in[i]; break;
    case kTemp: p = r.tmp[i]; break;
    default:
      if (i < 0 || i > 95) { problem("uniform address out of range"); i = 0; }
      p = st->unif[i];
  }
  for (int k = 0; k < 4; k++) o[k] = s.neg ? -p[s.swz[k]] : p[s.swz[k]];
}

void run(Regs& r) {
  for (size_t pc = 0; pc < code.size();) {
    const Ins& i = code[pc];
    r.n++;
    if (i.op == "ifu") { pc = st->boolUnif[i.boolReg] ? pc + 1 : size_t(i.jumpElse); continue; }
    if (i.op == "else") { r.n--; pc = size_t(i.jumpEnd); continue; }
    if (i.op == "for") { r.left = st->loop[i.loopReg][0]; r.aL = st->loop[i.loopReg][1]; pc++; continue; }
    if (i.op == "endfor") {
      r.n--;
      if (r.left-- > 0) { r.aL += st->loop[i.loopReg][2]; pc = size_t(i.jumpElse); } else pc++;
      continue;
    }
    if (i.op == "end") return;
    float a[3][4] = {};
    for (int k = 0; k < i.n; k++) fetch(i.s[k], r, a[k]);
    float v[4];
    if (i.op == "mov") for (int k = 0; k < 4; k++) v[k] = a[0][k];
    else if (i.op == "mova") { r.a0 = int(a[0][0]); pc++; continue; }
    else if (i.op == "mul") for (int k = 0; k < 4; k++) v[k] = f24(a[0][k] * a[1][k]);
    else if (i.op == "add") for (int k = 0; k < 4; k++) v[k] = f24(a[0][k] + a[1][k]);
    else if (i.op == "max") for (int k = 0; k < 4; k++) v[k] = a[0][k] > a[1][k] ? a[0][k] : a[1][k];
    else if (i.op == "min") for (int k = 0; k < 4; k++) v[k] = a[0][k] < a[1][k] ? a[0][k] : a[1][k];
    else if (i.op == "slt") for (int k = 0; k < 4; k++) v[k] = a[0][k] < a[1][k];
    else if (i.op == "mad") for (int k = 0; k < 4; k++) v[k] = f24(f24(a[0][k] * a[1][k]) + a[2][k]);
    else if (i.op == "dp3" || i.op == "dp4") {
      float s = 0;
      for (int k = 0; k < (i.op == "dp3" ? 3 : 4); k++) s = f24(s + f24(a[0][k] * a[1][k]));
      v[0] = v[1] = v[2] = v[3] = s;
    } else if (i.op == "rsq") v[0] = v[1] = v[2] = v[3] = f24(1.0f / std::sqrt(a[0][0]));
    else if (i.op == "rcp") v[0] = v[1] = v[2] = v[3] = f24(1.0f / a[0][0]);
    else { problem("unknown instruction " + i.op); return; }
    float* d = i.d.kind == kOut ? r.out[i.d.index] : r.tmp[i.d.index];
    for (int k = 0; k < 4; k++) if (i.d.mask[k]) d[k] = v[k];
    pc++;
  }
}

int fmtBytes(GPU_FORMATS f) { return f == GPU_FLOAT ? 4 : f == GPU_SHORT ? 2 : 1; }

void loadVertex(uint32_t index, Regs& r) {
  for (auto& reg : r.in) for (float& c : reg) c = kNan;
  for (int i = 0; i < st->attr.count; i++) if (st->attr.a[i].fixed) for (int k = 0; k < 4; k++) r.in[st->attr.a[i].reg][k] = f24(st->fixedAttr[i][k]);
  for (int b = 0; b < st->buf.count; b++) {
    const u8* at = st->buf.b[b].data + size_t(index) * st->buf.b[b].stride;
    size_t whole = 0;
    for (int c = 0; c < st->buf.b[b].attribs; c++) {
      const int id = int(st->buf.b[b].perm >> (4 * c) & 15), size = id < st->attr.count ? fmtBytes(st->attr.a[id].fmt) : 1;
      whole = ((whole + size_t(size) - 1) & ~size_t(size - 1)) + size_t(size) * size_t(id < st->attr.count ? st->attr.a[id].comps : 0);
    }
    const u8* p = static_cast<const u8*>(asSeenByChip(at, whole));
    if (!p) return;
    size_t off = 0;
    for (int c = 0; c < st->buf.b[b].attribs; c++) {
      const int id = int(st->buf.b[b].perm >> (4 * c) & 15);
      if (id >= st->attr.count || st->attr.a[id].fixed) { problem("buffer names an attribute without a loader"); continue; }
      const int size = fmtBytes(st->attr.a[id].fmt);
      off = (off + size - 1) & ~size_t(size - 1);
      if ((reinterpret_cast<uintptr_t>(at) + off) % size) problem("unaligned attribute");
      float* o = r.in[st->attr.a[id].reg];
      const float dflt[4] = {0, 0, 0, 1};
      for (int k = 0; k < 4; k++) {
        if (k >= st->attr.a[id].comps) { o[k] = dflt[k]; continue; }
        const u8* e = p + off + k * size;
        switch (st->attr.a[id].fmt) {
          case GPU_BYTE: o[k] = float(int8_t(*e)); break;
          case GPU_UNSIGNED_BYTE: o[k] = float(*e); break;
          case GPU_SHORT: { int16_t v; memcpy(&v, e, 2); o[k] = v; break; }
          case GPU_FLOAT: { float v; memcpy(&v, e, 4); o[k] = f24(v); break; }
        }
      }
      off += size_t(size) * st->attr.a[id].comps;
    }
  }
}

}  // namespace

void resetLinearLimit(long l) { linearLimit = l < 0 ? std::numeric_limits<long>::max() : l; }

double storedDepth(const Draw& d, double zOverW, double w) {
  const double v = zOverW * double(d.depthScale) + double(d.depthOffset);
  return d.wBuffer ? v * w : v;
}

bool loadShader(const char* path) {
  std::ifstream f(path);
  if (!f) return false;
  code.clear(); fvecs.clear(); bools.clear(); aliases.clear(); outs.clear(); ints.clear();
  int nextF = 0, nextB = 0, nextI = 0, line = 0;
  std::vector<int> open;
  std::string l;
  bool inProc = false;
  while (std::getline(f, l)) {
    line++;
    l = strip(l.substr(0, l.find(';')));
    if (l.empty()) continue;
    std::istringstream ss(l);
    std::string w;
    ss >> w;
    if (w == ".fvec" || w == ".bool" || w == ".ivec") {  // one name or several
     std::string names;
     std::getline(ss, names);
     std::istringstream list(names);
     for (std::string n; std::getline(list, n, ',');) {
      n = strip(n);
      if (w == ".bool") {
        bools[n] = nextB++;
        if (nextB > 15) problem("more than 15 bool uniforms; the assembler keeps the last");
        continue;
      }
      if (w == ".ivec") {
        ints[n] = nextI++;
        if (nextI > 4) problem("more than 4 integer uniforms");
        continue;
      }
      int size = 1;
      const size_t br = n.find('[');
      if (br != std::string::npos) { size = atoi(n.c_str() + br + 1); n = n.substr(0, br); }
      fvecs[n] = {nextF, size};
      nextF += size;
      if (nextF > 96) problem("more than 96 float uniforms");
     }
    } else if (w == ".out") {
      std::string n, sem; ss >> n >> sem;
      const int slot = int(outs.size());
      outs[n] = {slot, sem};
      if (outs.size() > 7) problem("more than 7 outputs");
    } else if (w == ".alias") {
      std::string n, v; ss >> n >> v;
      aliases[n] = atoi(v.c_str() + 1);
    } else if (w == ".proc") inProc = true;
    else if (w == ".else") {
      Ins i; i.op = "else"; i.line = line;
      if (open.empty()) { problem("else without if"); return false; }
      code[size_t(open.back())].jumpElse = int(code.size()) + 1;
      open.back() = -int(code.size()) - 1;  // remember the else to patch
      code.push_back(i);
    } else if (w == ".end") {
      if (open.empty()) { inProc = false; continue; }
      const int o = open.back();
      open.pop_back();
      if (o >= 0 && code[size_t(o)].op == "for") {
        Ins e; e.op = "endfor"; e.line = line; e.loopReg = code[size_t(o)].loopReg; e.jumpElse = o + 1;
        code.push_back(e);
        continue;
      }
      if (o < 0) code[size_t(-o - 1)].jumpEnd = int(code.size()); else code[size_t(o)].jumpElse = int(code.size());
    } else if (inProc) {
      Ins i; i.op = w; i.line = line;
      if (w == "end") { code.push_back(i); continue; }
      std::string rest; std::getline(ss, rest);
      std::vector<std::string> args;
      std::istringstream as(rest);
      for (std::string a; std::getline(as, a, ',');) args.push_back(strip(a));
      if (w == "ifu") {
        auto b = bools.find(args[0]);
        if (b == bools.end()) { problem("unknown bool " + args[0]); return false; }
        i.boolReg = b->second;
        open.push_back(int(code.size()));
        if (open.size() > 8) problem("ifs nested deeper than 8");
        code.push_back(i);
        continue;
      }
      if (w == "for") {
        auto n = ints.find(args[0]);
        if (n == ints.end()) { problem("unknown integer " + args[0]); return false; }
        i.loopReg = n->second;
        for (int o : open) if (o >= 0 && code[size_t(o)].op == "for") problem("loop in a loop");
        open.push_back(int(code.size()));
        code.push_back(i);
        continue;
      }
      std::string d = args[0], mask;
      const size_t dot = d.find('.');
      if (dot != std::string::npos) { mask = d.substr(dot + 1); d = d.substr(0, dot); }
      for (int k = 0; k < 4; k++) i.d.mask[k] = mask.empty();
      for (char c : mask) i.d.mask[comp(c)] = true;
      i.d.a0 = d == "a0";
      if (!i.d.a0) {
        if (!regName(d, i.d.kind, i.d.index)) { problem("unknown destination " + d); return false; }
        if (i.d.kind == kIn) problem("input written, line " + std::to_string(line));
        if (i.d.kind == kOut && !mask.empty()) problem("output written in part, line " + std::to_string(line));
      }
      i.n = int(args.size()) - 1;
      for (int k = 0; k < i.n; k++) if (!parseSrc(args[size_t(k) + 1], i.s[k], line)) { problem("unknown operand " + args[size_t(k) + 1]); return false; }
      checkOperands(i);
      code.push_back(i);
    } else { problem("unknown line: " + l); return false; }
  }
  instructions = 0;
  for (auto& i : code) instructions += i.op != "else" && i.op != "endfor";
  if (instructions > 512) problem("more than 512 instructions");
  return true;
}

}  // namespace sim

using namespace sim;

DVLB_s* DVLB_ParseFile(u32*, u32) { return &dvlb; }
void DVLB_Free(DVLB_s*) {}
int shaderProgramInit(shaderProgram_s* p) { p->vertexShader = &inst; return 0; }
int shaderProgramFree(shaderProgram_s*) { return 0; }
int shaderProgramSetVsh(shaderProgram_s*, DVLE_s*) { return 0; }
s8 shaderInstanceGetUniformLocation(shaderInstance_s*, const char* n) {
  auto f = fvecs.find(n);
  if (f != fvecs.end()) return s8(f->second.first);
  auto i = ints.find(n);
  if (i != ints.end()) return s8(0x60 + i->second);  // as libctru numbers the registers
  auto b = bools.find(n);
  return b == bools.end() ? s8(-1) : s8(0x68 + b->second);
}

// ---- Memory the chip can read ----

namespace {
struct Block { size_t bytes; std::vector<u8> seen; };  // `seen`: what the chip finds there
std::map<uintptr_t, Block> blocks;
uintptr_t heapAt;
size_t heapBytes;
bool strict;

std::map<uintptr_t, Block>::iterator blockOf(const void* p) {
  const uintptr_t a = reinterpret_cast<uintptr_t>(p);
  auto it = blocks.upper_bound(a);
  if (it == blocks.begin()) return blocks.end();
  --it;
  return a < it->first + it->second.bytes ? it : blocks.end();
}

// The first gap that is large enough, in the memory the test has set aside.
void* place(size_t n, size_t align) {
  uintptr_t at = (heapAt + align - 1) & ~(align - 1);
  for (auto& b : blocks) {
    if (at + n <= b.first) break;
    at = (b.first + b.second.bytes + align - 1) & ~(align - 1);
  }
  return at + n <= heapAt + heapBytes ? reinterpret_cast<void*>(at) : nullptr;
}
}  // namespace

void sim::useHeap(void* at, size_t bytes) {
  heapAt = reinterpret_cast<uintptr_t>(at);
  heapBytes = bytes;
  strict = true;
}
const void* sim::asSeenByChip(const void* p, size_t n) {
  if (!strict) return p;
  auto it = blockOf(p);
  if (it == blocks.end()) { problem("the chip reads memory that is not there for it"); return nullptr; }
  const size_t off = size_t(reinterpret_cast<uintptr_t>(p) - it->first);
  if (off + n > it->second.bytes) { problem("the chip reads past the end of a piece of memory"); return nullptr; }
  return it->second.seen.data() + off;
}
u8* sim::writtenByChip(void* p, size_t n) { return const_cast<u8*>(static_cast<const u8*>(asSeenByChip(p, n))); }
void sim::flushAll() { for (auto& b : blocks) memcpy(b.second.seen.data(), reinterpret_cast<void*>(b.first), b.second.bytes); }

void* linearAlloc(size_t n) { return linearMemAlign(n, 16); }
void* linearMemAlign(size_t n, size_t align) {
  if (linearBytes + long(n) > linearLimit) return nullptr;
  const size_t room = (n + align - 1) & ~(align - 1);
  void* p = heapBytes ? place(room, align) : aligned_alloc(align, room);
  if (!p) return nullptr;
  memset(p, 0xCD, room);
  Block& b = blocks[reinterpret_cast<uintptr_t>(p)];
  b.bytes = n;
  if (strict) b.seen.assign(n, 0xA5);
  linearBytes += long(n);
  return p;
}
void linearFree(void* p) {
  auto it = blocks.find(reinterpret_cast<uintptr_t>(p));
  if (it == blocks.end()) { problem("linearFree of something else"); return; }
  linearBytes -= long(it->second.bytes);
  blocks.erase(it);
  if (!heapBytes) free(p);
}
int GSPGPU_FlushDataCache(const void* p, u32 n) {
  if (!strict) return 0;
  auto it = blockOf(p);
  const size_t off = it == blocks.end() ? 0 : size_t(reinterpret_cast<uintptr_t>(p) - it->first);
  if (it == blocks.end() || off + n > it->second.bytes) { problem("a flush of other memory"); return -1; }
  memcpy(it->second.seen.data() + off, p, n);
  return 0;
}

// ---- Registers ----

C3D_AttrInfo* C3D_GetAttrInfo() { touch(kAttributes); return &now_.attr; }
C3D_BufInfo* C3D_GetBufInfo() { touch(kBuffers); return &now_.buf; }
void C3D_SetAttrInfo(C3D_AttrInfo* a) { *C3D_GetAttrInfo() = *a; }
void C3D_SetBufInfo(C3D_BufInfo* b) { *C3D_GetBufInfo() = *b; }
// Member by member: the program compares the whole of it, and as in the library no byte of it is left to chance.
static void attribute(C3D_AttrInfo* a, int reg, bool fixed, GPU_FORMATS f, int comps) {
  auto& n = a->a[a->count];
  n.reg = reg; n.fixed = fixed; n.fmt = f; n.comps = comps;
}
void AttrInfo_Init(C3D_AttrInfo* a) { memset(static_cast<void*>(a), 0, sizeof *a); }
int AttrInfo_AddLoader(C3D_AttrInfo* a, int reg, GPU_FORMATS f, int comps) {
  if (a->count >= 12) { problem("more than 12 attributes"); return -1; }
  attribute(a, reg, false, f, comps);
  return a->count++;
}
int AttrInfo_AddFixed(C3D_AttrInfo* a, int reg) {
  if (a->count >= 12) { problem("more than 12 attributes"); return -1; }
  attribute(a, reg, true, GPU_FLOAT, 4);
  return a->count++;
}
void C3D_FixedAttribSet(int id, float x, float y, float z, float w) { touchFixed(id); float* f = now_.fixedAttr[id]; f[0] = x; f[1] = y; f[2] = z; f[3] = w; }
void BufInfo_Init(C3D_BufInfo* b) { b->count = 0; }
int BufInfo_Add(C3D_BufInfo* b, const void* d, ptrdiff_t stride, int attribs, u64 perm) {
  if (b->count >= 12) { problem("more than 12 buffers"); return -1; }
  if (stride > 255) problem("stride over 255");
  if (blockOf(d) == blocks.end()) problem("vertex data outside linear memory");
  b->b[b->count] = {static_cast<const u8*>(d), int(stride), attribs, perm};
  return b->count++;
}
namespace { C3D_FVec written[96]; }
C3D_FVec* C3D_FVUnifWritePtr(GPU_SHADER_TYPE, int loc, int n) {
  if (loc < 0 || loc + n > 96) { problem("uniform write out of range"); loc = 0; }
  touchVec(loc, n);
  return written + loc;
}
void C3D_FVUnifSet(GPU_SHADER_TYPE t, int loc, float x, float y, float z, float w) {
  C3D_FVec* v = C3D_FVUnifWritePtr(t, loc, 1);
  v->x = x; v->y = y; v->z = z; v->w = w;
}
void C3D_IVUnifSet(GPU_SHADER_TYPE, int loc, int x, int y, int z, int) { sim::setLoop(loc, x, y, z); }
void sim::setLoop(int loc, int times, int first, int step) {
  if (loc < 0x60 || loc > 0x63) { problem("integer uniform out of range"); return; }
  touchInteger(loc - 0x60);
  int* l = now_.loop[loc - 0x60];
  l[0] = times; l[1] = first; l[2] = step;
}
void C3D_BoolUnifSet(GPU_SHADER_TYPE, int loc, bool v) {
  if (loc < 0x68 || loc > 0x77) { problem("bool uniform out of range"); return; }
  touch(kSwitches);
  now_.boolUnif[loc - 0x68] = v;
}
void C3D_BindProgram(shaderProgram_s*) {
  static bool one;
  if (!one) touch(kProgram | kAttributes);
  one = true;
  touch(kSwitches);
}
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h) {
  touch(kViewport | kScissor);
  Draw& d = now_.rest;
  d.vx = int(x); d.vy = int(y); d.vw = int(w); d.vh = int(h);
  d.scissorOn = false;
}
void C3D_SetScissor(GPU_SCISSORMODE m, u32 l, u32 t, u32 r, u32 b) {
  touch(kScissor);
  Draw& d = now_.rest;
  d.scissorOn = m == GPU_SCISSOR_NORMAL;
  d.sx0 = int(l); d.sy0 = int(t); d.sx1 = int(r); d.sy1 = int(b);
}
void C3D_CullFace(GPU_CULLMODE c) { touch(kEffect); now_.rest.cull = c; }
void C3D_DepthMap(bool z, float s, float o) { touch(kEffect); now_.rest.wBuffer = !z; now_.rest.depthScale = f24(s); now_.rest.depthOffset = f24(o); }

namespace {
// Runs the shader on the vertices of one draw.
Draw run(const State& state, int count, const void* indices) {
  st = &state;
  Draw d = state.rest;
  const u16* idx = static_cast<const u16*>(asSeenByChip(indices, size_t(count) * 2));
  std::map<u16, Out> done;
  for (int i = 0; idx && i < count; i++) {
    auto it = done.find(idx[i]);
    if (it == done.end()) {
      Regs r;
      for (auto& t : r.tmp) for (float& c : t) c = kNan;
      for (auto& t : r.out) for (float& c : t) c = kNan;
      r.a0 = r.aL = r.left = 0; r.n = 0;
      loadVertex(idx[i], r);
      run(r);
      if (r.n > maxExecuted) maxExecuted = r.n;
      Out o;
      auto get = [&](const char* sem, float* dst) { for (auto& k : outs) if (k.second.second == sem) memcpy(dst, r.out[k.second.first], 16); };
      get("position", o.pos); get("color", o.clr); get("texcoord0", o.tc0); get("texcoord0w", o.tc0w); get("texcoord1", o.tc1); get("texcoord2", o.tc2);
      it = done.emplace(idx[i], o).first;
    }
    d.idx.push_back(idx[i]);
    d.v.push_back(it->second);
  }
  st = &now_;
  return d;
}
}  // namespace

std::function<void(std::function<Draw()>)> sim::later;

void C3D_DrawElements(GPU_Primitive_t, int count, int type, const void* indices) {
  if (type != C3D_UNSIGNED_SHORT) problem("index type");
  listDraw();
  for (int i = 0; i < 96; i++) { const C3D_FVec& u = written[i]; float* f = now_.unif[i]; f[0] = f24(u.x); f[1] = f24(u.y); f[2] = f24(u.z); f[3] = f24(u.w); }
  if (!sim::later) { draws.push_back(run(now_, count, indices)); return; }
  auto taken = std::make_shared<State>(now_);
  sim::later([taken, count, indices] { return run(*taken, count, indices); });
}
