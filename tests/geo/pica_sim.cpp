#include "pica_sim.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>

namespace sim {
std::vector<Draw> draws;
bool roundTo24 = false;
int instructions = 0, maxExecuted = 0;
long linearBytes = 0;
std::vector<std::string> problems;

namespace {

long linearLimit = std::numeric_limits<long>::max();
const float kNan = std::numeric_limits<float>::quiet_NaN();

void problem(const std::string& s) { for (auto& p : problems) if (p == s) return; problems.push_back(s); }

// 1 sign, 7 exponent, 16 mantissa bits.
float f24(float v) {
  if (!roundTo24 || v == 0 || std::isnan(v) || std::isinf(v)) return v;
  int e;
  const float m = std::frexp(v, &e);
  if (e < -62) return 0;
  return std::ldexp(std::round(m * 131072.0f) / 131072.0f, e);
}

enum Kind { kIn, kTemp, kUnif, kOut };
struct Src { Kind kind; int index; bool rel; int swz[4]; bool neg; };
struct Dst { Kind kind; int index; bool mask[4]; bool a0; };
struct Ins { std::string op; Dst d; Src s[3]; int n = 0; int boolReg = 0; int jumpElse = 0, jumpEnd = 0; int line = 0; };

std::vector<Ins> code;
std::map<std::string, std::pair<int, int>> fvecs;   // name -> first, size
std::map<std::string, int> bools, aliases;
std::map<std::string, std::pair<int, std::string>> outs;  // name -> slot, semantic
float unif[96][4];
bool boolUnif[16];
float fixedAttr[12][4];
C3D_AttrInfo attr;
C3D_BufInfo buf;
Draw pendingState;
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
  s.rel = false;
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
    if (in.rfind("a0.x", 0) == 0) { s.rel = true; in = in.size() > 4 ? in.substr(5) : "0"; }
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

struct Regs { float in[16][4], tmp[16][4], out[7][4]; int a0; int n; };

void fetch(const Src& s, const Regs& r, float o[4]) {
  const float* p;
  int i = s.index + (s.rel ? r.a0 : 0);
  switch (s.kind) {
    case kIn: p = r.in[i]; break;
    case kTemp: p = r.tmp[i]; break;
    default:
      if (i < 0 || i > 95) { problem("uniform address out of range"); i = 0; }
      p = unif[i];
  }
  for (int k = 0; k < 4; k++) o[k] = s.neg ? -p[s.swz[k]] : p[s.swz[k]];
}

void run(Regs& r) {
  for (size_t pc = 0; pc < code.size();) {
    const Ins& i = code[pc];
    r.n++;
    if (i.op == "ifu") { pc = boolUnif[i.boolReg] ? pc + 1 : size_t(i.jumpElse); continue; }
    if (i.op == "else") { r.n--; pc = size_t(i.jumpEnd); continue; }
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
  for (int i = 0; i < attr.count; i++) if (attr.a[i].fixed) for (int k = 0; k < 4; k++) r.in[attr.a[i].reg][k] = f24(fixedAttr[i][k]);
  for (int b = 0; b < buf.count; b++) {
    const u8* p = buf.b[b].data + size_t(index) * buf.b[b].stride;
    size_t off = 0;
    for (int c = 0; c < buf.b[b].attribs; c++) {
      const int id = int(buf.b[b].perm >> (4 * c) & 15);
      if (id >= attr.count || attr.a[id].fixed) { problem("buffer names an attribute without a loader"); continue; }
      const int size = fmtBytes(attr.a[id].fmt);
      off = (off + size - 1) & ~size_t(size - 1);
      if ((reinterpret_cast<uintptr_t>(p) + off) % size) problem("unaligned attribute");
      float* o = r.in[attr.a[id].reg];
      const float dflt[4] = {0, 0, 0, 1};
      for (int k = 0; k < 4; k++) {
        if (k >= attr.a[id].comps) { o[k] = dflt[k]; continue; }
        const u8* e = p + off + k * size;
        switch (attr.a[id].fmt) {
          case GPU_BYTE: o[k] = float(int8_t(*e)); break;
          case GPU_UNSIGNED_BYTE: o[k] = float(*e); break;
          case GPU_SHORT: { int16_t v; memcpy(&v, e, 2); o[k] = v; break; }
          case GPU_FLOAT: { float v; memcpy(&v, e, 4); o[k] = f24(v); break; }
        }
      }
      off += size_t(size) * attr.a[id].comps;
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
  code.clear(); fvecs.clear(); bools.clear(); aliases.clear(); outs.clear();
  int nextF = 0, nextB = 0, line = 0;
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
    if (w == ".fvec") {
      std::string n; ss >> n;
      int size = 1;
      const size_t br = n.find('[');
      if (br != std::string::npos) { size = atoi(n.c_str() + br + 1); n = n.substr(0, br); }
      fvecs[n] = {nextF, size};
      nextF += size;
      if (nextF > 96) problem("more than 96 float uniforms");
    } else if (w == ".bool") {
      std::string n; ss >> n;
      bools[n] = nextB++;
      if (nextB > 16) problem("more than 16 bool uniforms");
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
  for (auto& i : code) instructions += i.op != "else";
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
  auto b = bools.find(n);
  return b == bools.end() ? s8(-1) : s8(b->second);
}

namespace { std::map<void*, size_t> blocks; }
void* linearAlloc(size_t n) { return linearMemAlign(n, 16); }
void* linearMemAlign(size_t n, size_t align) {
  if (linearBytes + long(n) > linearLimit) return nullptr;
  const size_t room = (n + align - 1) & ~(align - 1);
  void* p = aligned_alloc(align, room);
  memset(p, 0xCD, room);
  blocks[p] = n;
  linearBytes += long(n);
  return p;
}
void linearFree(void* p) {
  auto it = blocks.find(p);
  if (it == blocks.end()) { problem("linearFree of something else"); return; }
  linearBytes -= long(it->second);
  blocks.erase(it);
  free(p);
}
int GSPGPU_FlushDataCache(const void*, u32) { return 0; }

C3D_AttrInfo* C3D_GetAttrInfo() { return &attr; }
C3D_BufInfo* C3D_GetBufInfo() { return &buf; }
void AttrInfo_Init(C3D_AttrInfo* a) { a->count = 0; }
int AttrInfo_AddLoader(C3D_AttrInfo* a, int reg, GPU_FORMATS f, int comps) {
  if (a->count >= 12) { problem("more than 12 attributes"); return -1; }
  a->a[a->count] = {reg, false, f, comps};
  return a->count++;
}
int AttrInfo_AddFixed(C3D_AttrInfo* a, int reg) {
  if (a->count >= 12) { problem("more than 12 attributes"); return -1; }
  a->a[a->count] = {reg, true, GPU_FLOAT, 4};
  return a->count++;
}
void C3D_FixedAttribSet(int id, float x, float y, float z, float w) { float* f = fixedAttr[id]; f[0] = x; f[1] = y; f[2] = z; f[3] = w; }
void BufInfo_Init(C3D_BufInfo* b) { b->count = 0; }
int BufInfo_Add(C3D_BufInfo* b, const void* d, ptrdiff_t stride, int attribs, u64 perm) {
  if (b->count >= 12) { problem("more than 12 buffers"); return -1; }
  if (stride > 255) problem("stride over 255");
  bool linear = false;
  auto it = blocks.upper_bound(const_cast<void*>(d));
  if (it != blocks.begin()) { --it; linear = static_cast<const u8*>(d) < static_cast<u8*>(it->first) + it->second; }
  if (!linear) problem("vertex data outside linear memory");
  b->b[b->count] = {static_cast<const u8*>(d), int(stride), attribs, perm};
  return b->count++;
}
namespace { C3D_FVec written[96]; }
C3D_FVec* C3D_FVUnifWritePtr(GPU_SHADER_TYPE, int loc, int n) {
  if (loc < 0 || loc + n > 96) problem("uniform write out of range");
  return written + loc;
}
void C3D_BoolUnifSet(GPU_SHADER_TYPE, int loc, bool v) { boolUnif[loc] = v; }
void C3D_BindProgram(shaderProgram_s*) {}
void C3D_SetViewport(u32 x, u32 y, u32 w, u32 h) {
  pendingState.vx = int(x); pendingState.vy = int(y); pendingState.vw = int(w); pendingState.vh = int(h);
  pendingState.scissorOn = false;
}
void C3D_SetScissor(GPU_SCISSORMODE m, u32 l, u32 t, u32 r, u32 b) {
  pendingState.scissorOn = m == GPU_SCISSOR_NORMAL;
  pendingState.sx0 = int(l); pendingState.sy0 = int(t); pendingState.sx1 = int(r); pendingState.sy1 = int(b);
}
void C3D_CullFace(GPU_CULLMODE c) { pendingState.cull = c; }
void C3D_DepthMap(bool z, float s, float o) { pendingState.wBuffer = !z; pendingState.depthScale = f24(s); pendingState.depthOffset = f24(o); }

void C3D_DrawElements(GPU_Primitive_t, int count, int type, const void* indices) {
  if (type != C3D_UNSIGNED_SHORT) problem("index type");
  for (int i = 0; i < 96; i++) { const C3D_FVec& u = written[i]; unif[i][0] = f24(u.x); unif[i][1] = f24(u.y); unif[i][2] = f24(u.z); unif[i][3] = f24(u.w); }
  Draw d = pendingState;
  const u16* idx = static_cast<const u16*>(indices);
  std::map<u16, Out> done;
  for (int i = 0; i < count; i++) {
    auto it = done.find(idx[i]);
    if (it == done.end()) {
      Regs r;
      for (auto& t : r.tmp) for (float& c : t) c = kNan;
      for (auto& t : r.out) for (float& c : t) c = kNan;
      r.a0 = 0; r.n = 0;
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
  draws.push_back(std::move(d));
}
