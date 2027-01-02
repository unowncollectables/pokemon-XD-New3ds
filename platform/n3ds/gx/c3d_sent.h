// Only what has changed goes to the chip.
//
// citro3d writes a group of registers into the command list whenever one of its setters was
// called since the last draw, whether the value is another one or not. The chip keeps its
// registers from draw to draw, so a value it already has is not worth a command. In the made-up
// draws of tests/commands that is 184 words a draw in place of 499.
//
// Everything that the draws set goes through here. Whoever calls one of citro3d's setters by
// hand for something kept here calls forget() afterwards.
#pragma once
#include <3ds.h>
#include <citro3d.h>

#include <string.h>

namespace xdgx::sent {

extern bool always;    // for a test: nothing is left out
extern u32 knownSince; // what was sent before the last forget() doesn't count

// The next of everything is sent, whatever it is.
inline void forget() { knownSince++; }

// The last value of one group of registers.
template <class T> class Last {
 public:
  // Whether `now` has to be sent; it counts as sent from here on.
  bool changed(const T& now) {
    if (!always && since_ == knownSince && !memcmp(&value_, &now, sizeof now)) return false;
    memcpy(static_cast<void*>(&value_), &now, sizeof now);
    since_ = knownSince;
    return true;
  }

 private:
  T value_;
  u32 since_ = 0;
};

// Uniforms of the vertex shader.
void vec(int loc, float x, float y, float z, float w);
inline void vec(int loc, const float v[4]) { vec(loc, v[0], v[1], v[2], v[3]); }
void integers(int loc, int x, int y, int z, int w);
void boolean(int loc, bool v);

}  // namespace xdgx::sent
