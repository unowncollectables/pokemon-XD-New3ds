#include "made_files.h"

#include <cstring>

namespace made {

void set(Bytes& b, size_t at, uint32_t v, int bytes) { while (bytes--) b[at++] = uint8_t(v >> (8 * bytes)); }
void add(Bytes& b, uint32_t v, int bytes) { b.resize(b.size() + size_t(bytes)), set(b, b.size() - size_t(bytes), v, bytes); }
void fill(Bytes& b, size_t step) { b.resize((b.size() + step - 1) / step * step); }
uint32_t real(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }

// ---- Scripts

enum Op { PUSH = 2, POP = 6, RETURN = 8, CALL = 9, GO = 12 };

void Script::function(const char* name) { functions_.push_back({unsigned(code_.size() / 4), name}); }
void Script::call(int type, int method, std::vector<Value> values) {
  for (size_t i = values.size(); i--;) add(code_, uint32_t(PUSH << 24 | values[i].type << 16)), add(code_, values[i].bits);
  add(code_, uint32_t(CALL << 24 | type << 16 | method));
  add(code_, uint32_t(POP << 24 | uint32_t(values.size()) << 16));
}
void Script::again_and_again(int type, int method) {
  const unsigned here = unsigned(code_.size() / 4);
  call(type, method, {whole(0)});
  call(0, 0x12, {whole(1)});
  add(code_, GO << 24 | here);
}
void Script::end() { add(code_, RETURN << 24); }

Bytes Script::file() const {
  Bytes out;
  const auto chunk = [&out](const char* tag, uint32_t count, const Bytes& data) {
    out.insert(out.end(), tag, tag + 4);
    Bytes padded = data;
    fill(padded, 16);
    add(out, uint32_t(0x20 + padded.size())), add(out, 0), add(out, 0);
    add(out, count), add(out, 0), add(out, 0), add(out, 0);
    out.insert(out.end(), padded.begin(), padded.end());
  };
  out.insert(out.end(), {'T', 'C', 'O', 'D'});
  add(out, 0), add(out, 0), add(out, 0);
  chunk("HEAD", uint32_t(code_.size() / 4), Bytes(16));
  chunk("CODE", uint32_t(code_.size() / 4), code_);
  chunk("GVAR", 1, Bytes(8));
  chunk("STRG", 1, Bytes(1));
  chunk("VECT", 1, Bytes(12));
  Bytes list, names;
  for (auto& f : functions_) {
    add(list, f.first), add(list, uint32_t(0x20 + functions_.size() * 8 + names.size()));
    names.insert(names.end(), f.second.begin(), f.second.end()), names.push_back(0);
  }
  list.insert(list.end(), names.begin(), names.end());
  chunk("FTBL", uint32_t(functions_.size()), list);
  set(out, 4, uint32_t(out.size()));
  return out;
}

// ---- Scenes

namespace {
struct Archive {
  Bytes data;
  std::vector<uint32_t> links;
  uint32_t room(size_t bytes, size_t align = 4) {
    fill(data, align);
    const size_t at = data.size();
    data.resize(at + bytes);
    return uint32_t(at);
  }
  void link(uint32_t at, uint32_t to) { set(data, at, to), links.push_back(at); }
  void reals(uint32_t at, std::vector<float> v) { for (float f : v) set(data, at, real(f)), at += 4; }
  Bytes file(uint32_t scene) {
    fill(data, 32);
    Bytes out(0x20);
    out.insert(out.end(), data.begin(), data.end());
    for (uint32_t l : links) add(out, l);
    add(out, scene), add(out, 0);
    static const char name[] = "scene_data";
    out.insert(out.end(), name, name + sizeof name);
    set(out, 0, uint32_t(out.size())), set(out, 4, uint32_t(data.size())), set(out, 8, uint32_t(links.size())), set(out, 12, 1);
    return out;
  }
};
}  // namespace

Bytes scene(const Scene& s) {
  Archive a;
  const uint32_t top = a.room(0x10);

  // The box: 8 corners with a color each, its 6 sides in one display list.
  const uint32_t corners = a.room(8 * 12, 32), colors = a.room(8 * 4, 32), list = a.room(0x40, 32);
  for (uint32_t i = 0; i < 8; i++) {
    a.reals(corners + 12 * i, {i & 1 ? s.size[0] : -s.size[0], i & 2 ? s.size[1] : 0, i & 4 ? s.size[2] : -s.size[2]});
    set(a.data, colors + 4 * i, i & 2 ? s.high : s.low);
  }
  static const uint8_t sides[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 4, 6, 2}, {1, 3, 7, 5}, {2, 6, 7, 3}, {0, 1, 5, 4}};
  uint32_t at = list;
  a.data[at++] = 0x80;  // four-cornered, in the first vertex format
  set(a.data, at, 24, 2), at += 2;
  for (auto& side : sides) for (int k = 0; k < 4; k++) {
    const uint8_t i = side[s.floor ? k : 3 - k];
    a.data[at++] = i, a.data[at++] = i;
  }
  const uint32_t what = a.room(3 * 0x18);
  const auto array = [&](uint32_t to, uint32_t attribute, uint32_t count, uint32_t type, uint32_t stride, uint32_t from) {
    set(a.data, to, attribute), set(a.data, to + 4, 2), set(a.data, to + 8, count), set(a.data, to + 12, type);  // 2: by a number of 8 bits
    set(a.data, to + 0x12, stride, 2);
    a.link(to + 0x14, from);
  };
  array(what, 9, 1, 4, 12, corners), array(what + 0x18, 11, 1, 5, 4, colors);
  set(a.data, what + 0x30, 0xFF);

  const uint32_t material = a.room(0x14), look = a.room(0x18), polygons = a.room(0x18), part = a.room(0x10);
  set(a.data, material, 0xFFFFFFFF), set(a.data, material + 4, 0xFFFFFFFF), set(a.data, material + 8, 0xFFFFFFFF);
  a.reals(material + 12, {1, 1});
  set(a.data, look + 4, 2);  // the corners' colors, as they are
  a.link(look + 12, material);
  a.link(polygons + 8, what);
  set(a.data, polygons + 12, 0x8000, 2), set(a.data, polygons + 14, 2, 2);  // the back is not drawn; 64 bytes of list
  a.link(polygons + 16, list);
  a.link(part + 8, look), a.link(part + 12, polygons);

  uint32_t before = 0;
  uint32_t first = 0;
  for (int i = 0; i < s.joints; i++) {
    const uint32_t joint = a.room(0x40);
    set(a.data, joint + 4, 0x10000000u | (i ? 0 : 0x40000));  // OPA below, OPA here
    if (i) a.link(before + 8, joint); else first = joint, a.link(joint + 0x10, part);
    a.reals(joint + 0x20, {1, 1, 1});
    if (!i) a.reals(joint + 0x2C, {s.at[0], s.at[1], s.at[2]});
    before = joint;
  }
  const uint32_t set_ = a.room(0x10), models = a.room(8);
  a.link(set_, first), a.link(models, set_), a.link(top, models);

  if (s.camera) {
    const uint32_t eye = a.room(0x14), to = a.room(0x14), camera = a.room(0x38), holder = a.room(8);
    a.reals(eye + 4, {s.eye[0], s.eye[1], s.eye[2]}), a.reals(to + 4, {s.look[0], s.look[1], s.look[2]});
    set(a.data, camera + 6, 1, 2);  // in perspective
    set(a.data, camera + 10, 640, 2), set(a.data, camera + 14, 480, 2), set(a.data, camera + 18, 640, 2), set(a.data, camera + 22, 480, 2);
    a.link(camera + 0x18, eye), a.link(camera + 0x1C, to);
    a.reals(camera + 0x28, {1, 5000, 45, 1.18f});
    a.link(holder, camera), a.link(top + 4, holder);
  }
  return a.file(top);
}

// ---- Letters and messages

Bytes fonts(unsigned width, unsigned height, unsigned codes) {
  Bytes out;
  for (unsigned id = 0; id < 4; id++) {
    const size_t start = out.size();
    add(out, id, 2), add(out, width, 1), add(out, height, 1), add(out, 0);
    add(out, codes, 2), add(out, 0, 2), add(out, 16 + 8 * codes), add(out, 0), add(out, 0);
    for (unsigned i = 0; i < codes; i++) add(out, 0x21 + i, 2), add(out, width, 1), add(out, height, 1), add(out, 0);
    for (unsigned y = 0; y < height; y++) for (unsigned x = 0; x < (width + 1) / 2; x++) out.push_back(y % 4 ? 0xF8 : 0xFF);
    fill(out, 4);
    if (id < 3) set(out, start + 4, uint32_t(out.size() - start));
  }
  return out;
}

Bytes texts(unsigned count, const std::string& all, const std::vector<std::pair<unsigned, std::string>>& others) {
  Bytes out;
  add(out, 0, 2), add(out, 0, 2), add(out, count, 2), add(out, 'U', 1), add(out, 'S', 1), add(out, 0), add(out, 0);
  const auto text = [&out](const std::string& s) {
    const uint32_t at = uint32_t(out.size());
    for (char c : s) add(out, uint8_t(c), 2);
    add(out, 0, 2);
    return at;
  };
  const size_t rows = out.size();
  out.resize(rows + 8 * count);
  const uint32_t same = text(all);
  for (unsigned i = 0; i < count; i++) set(out, rows + 8 * i, i + 1), set(out, rows + 8 * i + 4, same);
  for (auto& o : others) { const uint32_t at = text(o.second); set(out, rows + 8 * (o.first - 1) + 4, at); }
  return out;
}

}  // namespace made
