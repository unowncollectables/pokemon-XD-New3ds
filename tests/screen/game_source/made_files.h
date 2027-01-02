// Files as the game reads them from its disc, made here: a script, and a scene with a model, a
// camera and a light. Everything in them is made up; numbers are in the console's byte order.
#ifndef MADE_FILES_H
#define MADE_FILES_H
#include <cstdint>
#include <string>
#include <vector>

namespace made {

using Bytes = std::vector<uint8_t>;
void add(Bytes& b, uint32_t v, int bytes = 4);
void set(Bytes& b, size_t at, uint32_t v, int bytes = 4);
void fill(Bytes& b, size_t step);
uint32_t real(float f);

// A script of the game's own script machine. Functions are numbered in the order they are
// begun; the game finds some by number and some by name.
class Script {
 public:
  void function(const char* name);
  // Calls a method of one of the game's script classes; the first value is the object itself.
  struct Value { int type; uint32_t bits; };
  static Value whole(int v) { return {1, uint32_t(v)}; }
  static Value number(float v) { return {2, real(v)}; }
  void call(int type, int method, std::vector<Value> values = {});
  void again_and_again(int type, int method);  // for ever, a picture at a time
  void end();
  Bytes file() const;

 private:
  Bytes code_;
  std::vector<std::pair<unsigned, std::string>> functions_;
};

// An archive with "scene_data": one model of `joints` joints, the first of them at `at` and
// with a box of this size, colored by its corners' height.
struct Scene {
  int joints = 1;
  float at[3] = {0, 0, 0}, size[3] = {1, 1, 1};
  uint32_t low = 0x000000FF, high = 0xFFFFFFFF;  // RGBA
  bool floor = false;                            // the sides are seen from the inside
  bool camera = false;
  float eye[3] = {0, 50, 150}, look[3] = {0, 0, 0};
};
Bytes scene(const Scene& s);

// Letters for the game's messages: `codes` blocks of this size, for 0x21 and up, for each of
// the fonts 0 to 3.
Bytes fonts(unsigned width, unsigned height, unsigned codes);
// Messages 1 to `count`, all with the same text, but for the ones named here.
Bytes texts(unsigned count, const std::string& all, const std::vector<std::pair<unsigned, std::string>>& others);

}  // namespace made
#endif
