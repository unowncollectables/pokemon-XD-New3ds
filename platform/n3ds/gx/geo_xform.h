// GameCube transform state, as numbers for the 3DS: projection, viewport,
// scissor, depth range, culling and texture coordinate generation.
//
// Conventions that this file ties together:
//  * GX clip space: x and y in -w..w with y up, z in -w (near) .. 0 (far).
//    The PICA200 clips z to the same range, so z passes unchanged.
//  * The 3DS top screen is 400x240 on paper but is a 240x400 image in memory,
//    turned a quarter: image x = 240 - screen y, image y = 400 - screen x.
//  * GX's front faces run clockwise on the screen.
#pragma once
#include <cstdint>

#include "depth_map.h"
#include "geo_mesh.h"
#include "geo_state.h"

namespace xdgeo {

enum class Fit : uint8_t {
  Pillarbox,  // the whole 4:3 picture, 320x240 in the middle
  Stretch,    // the picture pulled to the full 400x240
};

// Where the game's drawing area (EFB pixels) lands on what we draw into.
struct ScreenTarget {
  int width = 400, height = 240;   // as looked at, before any turning
  bool turned = true;              // the image in memory is the screen turned a quarter
  float srcX = 0, srcY = 0, srcW = 640, srcH = 480;
  float dstX = 40, dstY = 0, dstW = 320, dstH = 240;

  static ScreenTarget topScreen(float efbW, float efbH, Fit fit);
  // A texture the game copies out of the EFB: drawn upright, `w` x `h` pixels of
  // the EFB from (x, y), on an image of texW x texH.
  static ScreenTarget texture(float x, float y, float w, float h, int texW, int texH);
};

struct IntRect { int x = 0, y = 0, w = 0, h = 0; bool empty() const { return w <= 0 || h <= 0; } };

// Clip-space x and y to image pixels. GX viewports have fractions and may hang
// over the edge; the PICA200's have whole pixels. So the hardware viewport is
// the whole-pixel rectangle around the visible part and the rest is folded into
// the matrix: image clip x = m[0] . (x, y, w), image clip y = m[1] . (x, y, w).
struct ScreenMap {
  bool visible = false;
  IntRect viewport;        // in image pixels, y counted from the bottom row
  float m[2][3] = {};
  float pxPerEfbX = 1, pxPerEfbY = 1;  // target pixels per EFB pixel, screen axes
};

enum class Cull : uint8_t { None = 0, FrontCcw = 1, BackCcw = 2, All = 3 };  // first three as the PICA200 numbers them

void projectionMatrix(const XfState& xf, float out[4][4]);
ScreenMap screenMap(const XfState& xf, const BpState& bp, const ScreenTarget& t);
// Scissor in image pixels, cut to the target. Empty means nothing is drawn.
IntRect scissorRect(const BpState& bp, const ScreenTarget& t);
// Both machines judge the winding on the finished screen, and the way there never
// mirrors the picture (a turn is not a mirror), so the state alone decides.
Cull cullMode(const BpState& bp);

// The scissor as the game set it, in EFB pixels; x1 and y1 are one past the end.
struct EfbRect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
EfbRect efbScissor(const BpState& bp);

// Picks each draw's place in the depth buffer (depth_map.h has the rule) and
// remembers what has been drawn there since it was last cleared.
class DepthScene {
 public:
  // `viewZ(lo, hi)` is asked for the draw's lowest and highest view-space z, only
  // when it matters. Sets `mixed` when the order against depths already in the
  // buffer may differ from the GameCube's.
  template <class F>
  xdgx::DepthMap pick(const GpuState& st, F&& viewZ, bool& mixed) {
    float lo = 0, hi = 0;
    if (wantsViewZ(st)) viewZ(lo, hi);
    return choose(st, lo, hi, mixed);
  }
  // An EFB copy was asked for. Copies that also clear everything drawn so far start a new scene.
  void copied(const BpState& bp);
  // The depth buffer was cleared some other way, or another one is drawn into.
  void forget() { *this = DepthScene(); }

 private:
  bool wantsViewZ(const GpuState& st) const;
  xdgx::DepthMap choose(const GpuState& st, float lo, float hi, bool& mixed);
  bool perspective_ = false, flat_ = false;  // what has written depth so far
  float p4_ = 0, p5_ = 0;                    // the last perspective that did
  EfbRect drawn_;
};

// The transform unit in software. Used for coordinates the shader can't make,
// for lines and points, and as the yardstick of the tests.
struct TexGenInfo {
  enum Kind : uint8_t { Regular, Emboss, Color0, Color1 } kind = Regular;
  enum Src : uint8_t { Geom, Normal, Tex, Other } src = Tex;
  uint8_t texSrc = 0;     // for Tex
  bool stq = false;       // third row used
  bool fullInput = false; // input is (a, b, c, 1), else (a, b, 1, 1)
  bool post = false, normalize = false;
  uint8_t postRow = 0;
  uint8_t embossSrc = 0, embossLight = 0;
  static TexGenInfo from(const XfState& xf, int coord);
};
void eyePosition(const XfState& xf, uint32_t row, const float p[3], float out[3]);
// s, t, q before the division by q. `texRow` is the matrix row for this vertex.
// Emboss gives its source coordinate; colour kinds use v.clr unlit.
void texCoord(const XfState& xf, const TexGenInfo& g, uint32_t texRow, const CpuVertex& v, float out[3]);

}  // namespace xdgeo
