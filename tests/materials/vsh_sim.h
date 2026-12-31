// A small reading of PICA200 vertex shader text for the tests: enough for the
// lighting block and the geometry shader it goes into. It checks the hardware's
// operand rules as we understand them and runs the code on numbers. It is not
// the real assembler and not the real chip.
#pragma once
#include <math.h>
#include <stdlib.h>

#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace vsh {

struct Src { char kind; int index; int rel; int swz[4]; bool neg; };   // kind: v r c; rel: 0 none 1 a0.x 2 aL
struct Ins { std::string op; char dk = 0; int di = 0; bool mask[4] = {}; std::vector<Src> s; int num = 0, a = -1, b = -1, line = 0; };

struct Shader {
  std::vector<Ins> code;
  std::map<std::string, int> f, fsize, i, b, out, alias;
  int nf = 0, ni = 0, nb = 0;
  std::vector<std::string> problems;
  float c[96][4] = {};
  int iv[4][3] = {};              // count - 1, first, step
  bool bv[16] = {};
  float in[16][4] = {}, r[16][4] = {}, o[16][4] = {};
  int executed = 0, instructions = 0;

  void bad(const std::string& s, int line) { problems.push_back(s + ", line " + std::to_string(line)); }
  static std::string trim(const std::string& s) { size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r"); return a == std::string::npos ? "" : s.substr(a, b - a + 1); }
  static int comp(char k) { return k == 'x' ? 0 : k == 'y' ? 1 : k == 'z' ? 2 : 3; }

  bool src(std::string t, Src* s, int line) {
    *s = Src{0, 0, 0, {0, 1, 2, 3}, false};
    if (t[0] == '-') { s->neg = true; t = t.substr(1); }
    size_t close = t.find(']'), dot = t.find('.', close == std::string::npos ? 0 : close);
    if (dot != std::string::npos) {
      std::string w = t.substr(dot + 1); t = t.substr(0, dot);
      for (int k = 0; k < 4; k++) s->swz[k] = comp(w[std::min(size_t(k), w.size() - 1)]);
    }
    int off = 0; size_t br = t.find('[');
    if (br != std::string::npos) {
      std::string n = t.substr(br + 1, t.size() - br - 2); t = t.substr(0, br);
      if (n.rfind("a0.x", 0) == 0) { s->rel = 1; n = n.size() > 4 ? n.substr(5) : "0"; }
      else if (n.rfind("aL", 0) == 0) { s->rel = 2; n = n.size() > 2 ? n.substr(3) : "0"; }
      off = atoi(n.c_str());
    }
    if (alias.count(t)) { s->kind = 'v'; s->index = alias[t]; return true; }
    if (f.count(t)) { s->kind = 'c'; s->index = f[t] + off; return true; }
    if ((t[0] == 'r' || t[0] == 'v') && isdigit(t[1])) { s->kind = t[0]; s->index = atoi(t.c_str() + 1); return true; }
    bad("unknown operand " + t, line);
    return false;
  }

  bool load(std::istream& is, bool in_proc) {
    std::vector<int> open; std::string l; int line = 0;
    while (std::getline(is, l)) {
      line++;
      l = trim(l.substr(0, l.find(';')));
      if (l.empty()) continue;
      std::istringstream ss(l); std::string w, rest; ss >> w; std::getline(ss, rest);
      std::vector<std::string> arg; { std::istringstream as(rest); std::string a; while (std::getline(as, a, ',')) arg.push_back(trim(a)); }
      if (w == ".fvec") { for (auto a : arg) { int n = 1; size_t br = a.find('['); if (br != std::string::npos) { n = atoi(a.c_str() + br + 1); a = a.substr(0, br); } f[a] = nf; fsize[a] = n; nf += n; } if (nf > 96) bad("more than 96 vectors", line); continue; }
      if (w == ".ivec") { for (auto& a : arg) i[a] = ni++; if (ni > 4) bad("more than 4 integers", line); continue; }
      if (w == ".bool") { for (auto& a : arg) b[a] = nb++; if (nb > 15) bad("more than 15 bools (the 16th is reserved)", line); continue; }
      if (w == ".out") { std::istringstream as(rest); std::string n; as >> n; int k = int(out.size()); out[n] = k; continue; }
      if (w == ".alias") { std::istringstream as(rest); std::string n, v; as >> n >> v; alias[n] = atoi(v.c_str() + 1); continue; }
      if (w == ".proc") { in_proc = true; continue; }
      if (!in_proc) { bad("text outside a procedure: " + l, line); return false; }
      Ins x; x.op = w; x.line = line;
      if (w == ".else") { x.op = "else"; if (open.empty() || code[size_t(open.back())].op != "ifu") { bad("else without if", line); return false; } code[size_t(open.back())].a = int(code.size()) + 1; x.num = open.back(); open.back() = int(code.size()); code.push_back(x); continue; }
      if (w == ".end") {
        if (open.empty()) { in_proc = false; continue; }
        Ins& s = code[size_t(open.back())]; const int here = int(code.size());
        if (s.op == "for") { x.op = "endfor"; x.a = open.back(); s.a = here + 1; open.pop_back(); code.push_back(x); continue; }
        if (s.op == "ifu") s.a = here;
        s.b = here; open.pop_back(); continue;
      }
      if (w == "ifu") { if (!b.count(arg[0])) { bad("unknown bool " + arg[0], line); return false; } x.num = b[arg[0]]; open.push_back(int(code.size())); if (open.size() > 8) bad("nested deeper than 8", line); code.push_back(x); continue; }
      if (w == "for") { if (!i.count(arg[0])) { bad("unknown integer " + arg[0], line); return false; } x.num = i[arg[0]]; for (int o2 : open) if (code[size_t(o2)].op == "for") bad("nested loop", line); open.push_back(int(code.size())); code.push_back(x); continue; }
      if (w == "end" || w == "nop") { code.push_back(x); continue; }
      std::string d = arg[0], m; size_t dot = d.find('.'); if (dot != std::string::npos) { m = d.substr(dot + 1); d = d.substr(0, dot); }
      for (int k = 0; k < 4; k++) x.mask[k] = m.empty();
      for (char ch : m) x.mask[comp(ch)] = true;
      if (d == "a0") x.dk = 'a'; else if (out.count(d)) { x.dk = 'o'; x.di = out[d]; } else if (d[0] == 'r' && isdigit(d[1])) { x.dk = 'r'; x.di = atoi(d.c_str() + 1); } else { bad("unknown destination " + d, line); return false; }
      if (x.di > 15) bad("register out of range", line);
      for (size_t k = 1; k < arg.size(); k++) { Src s; if (!src(arg[k], &s, line)) return false; x.s.push_back(s); }
      int uniforms = 0; for (auto& s : x.s) uniforms += s.kind == 'c';
      if (uniforms > 1) bad("two uniforms in one instruction", line);
      if (x.s.size() >= 2 && x.s[1].kind == 'c') bad("uniform as second operand", line);
      code.push_back(x);
    }
    instructions = 0; for (auto& x : code) instructions += x.op != "else" && x.op != "endfor";
    if (instructions > 512) bad("more than 512 instructions", 0);
    return open.empty();
  }

  bool run() {
    int a0 = 0, aL = 0, left = 0; executed = 0;
    for (size_t pc = 0; pc < code.size();) {
      const Ins& x = code[pc];
      if (++executed > 20000) return false;
      if (x.op == "end") return true;
      if (x.op == "ifu") { pc = bv[x.num] ? pc + 1 : size_t(x.a); continue; }
      if (x.op == "else") { pc = size_t(x.b); continue; }
      if (x.op == "for") { left = iv[x.num][0]; aL = iv[x.num][1]; pc++; continue; }
      if (x.op == "endfor") { if (left-- > 0) { aL += iv[code[size_t(x.a)].num][2]; pc = size_t(x.a) + 1; } else pc++; continue; }
      float s[3][4] = {}, v[4];
      for (size_t k = 0; k < x.s.size(); k++) {
        const Src& q = x.s[k]; int n = q.index + (q.rel == 1 ? a0 : q.rel == 2 ? aL : 0);
        if (q.kind == 'c' && (n < 0 || n > 95)) return false;
        const float* p = q.kind == 'c' ? c[n] : q.kind == 'v' ? in[n] : r[n];
        for (int j = 0; j < 4; j++) s[k][j] = q.neg ? -p[q.swz[j]] : p[q.swz[j]];
      }
      const std::string& op = x.op;
      for (int j = 0; j < 4; j++) {
        if (op == "mov") v[j] = s[0][j];
        else if (op == "add") v[j] = s[0][j] + s[1][j];
        else if (op == "mul") v[j] = s[0][j] * s[1][j];
        else if (op == "max") v[j] = s[0][j] > s[1][j] ? s[0][j] : s[1][j];
        else if (op == "min") v[j] = s[0][j] < s[1][j] ? s[0][j] : s[1][j];
        else if (op == "slt") v[j] = s[0][j] < s[1][j];
        else if (op == "dp3") v[j] = s[0][0] * s[1][0] + s[0][1] * s[1][1] + s[0][2] * s[1][2];
        else if (op == "dp4") v[j] = s[0][0] * s[1][0] + s[0][1] * s[1][1] + s[0][2] * s[1][2] + s[0][3] * s[1][3];
        else if (op == "rcp") v[j] = 1 / s[0][0];
        else if (op == "rsq") v[j] = 1 / sqrtf(s[0][0]);
        else if (op == "mova") v[j] = s[0][j];
        else { bad("unknown instruction " + op, x.line); return false; }
      }
      if (x.dk == 'a') a0 = int(v[0]);
      else { float* d = x.dk == 'o' ? o[x.di] : r[x.di]; for (int j = 0; j < 4; j++) if (x.mask[j]) d[j] = v[j]; }
      pc++;
    }
    return true;
  }
};

}  // namespace vsh
