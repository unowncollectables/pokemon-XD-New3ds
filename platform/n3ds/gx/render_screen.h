// What the game draws into, and what becomes of it: the 3DS's stand-in for the
// GameCube's frame buffer (EFB), the copies the game makes of it into textures,
// and the finished pictures that the screen shows.
//
// The frame buffer is a texture in video memory, turned a quarter as the 3DS's
// screen wants it, with the picture 320 by 240 pixels large (half of the
// GameCube's in each direction). So a copy of it is one rectangle drawn with that
// texture into another one: turned back, cut out, and with its channels picked the
// way the GameCube's copy unit does. No part of it waits for the chip.
#pragma once
#include <functional>
#include <memory>
#include <vector>

#include "geo_citro3d.h"
#include "mat_citro3d.h"
#include "tex_cache.h"

namespace xdr {

// A copy as the registers describe it.
struct CopyOrder {
  explicit CopyOrder(const xdgeo::BpState& bp);
  uint32_t address;            // the register's number; see textureAddress()
  int x, y, w, h;              // from the frame buffer, in the game's pixels
  bool toScreen;               // to the television's memory, not into a texture
  bool clear;                  // and clear what was copied
  bool half;                   // the texture is half as large
  uint8_t format;              // 0-15, of the copy unit's own list
  bool grey;                   // brightness made from the colours
  bool depth;                  // the depths, not the colours
  bool hasAlpha;               // the frame buffer keeps alpha
  bool clearColor, clearAlpha, clearDepth;
  uint8_t color[4];
  float z;
  // The size and bytes of the texture that the game believes it gets.
  int textureWidth() const { return half ? (w + 1) / 2 : w; }
  int textureHeight() const { return half ? (h + 1) / 2 : h; }
};

class Screen {
 public:
  static constexpr int kWidth = 256, kHeight = 512;   // of the texture; 240 by 400 of it are used
  static constexpr int kShownWidth = 240, kShownHeight = 400;

  explicit Screen(xdgeo::GeoCitro3d& gpu) : gpu_(gpu) {}
  bool init(xdgeo::Fit fit);
  void exit();

  // The mapping for the geometry part.
  const xdgeo::ScreenTarget& target() const { return target_; }

  void beginFrame(uint32_t frame);
  void drawOnMain();
  static bool inVideoMemory(const void* p) { const u32 a = osConvertVirtToPhys(p); return a >= 0x18000000u && a < 0x18600000u; }
  // Gives the texture units from `first` on something harmless. `video`: the textures in use are in video memory.
  void leaveUnits(int first, bool video);
  // It shares the depths, and holds what the last one to use it has left: the first
  // pass there covers all that is looked at later.
  void drawOnSecond();
  C3D_Tex& second() { return second_; }
  // A stencil number this frame has not used yet.
  uint8_t freshMark();

  // Fills a texture for this copy, or returns null: `why` counts the reasons.
  const xd::tex::GpuTexture* copyTexture(const CopyOrder& o, const void* key);
  // The same with its channels in another order (tex_types.h, gxOrder).
  const xd::tex::GpuTexture* reordered(const xd::tex::GpuTexture* copy, uint8_t order);
  // Whether it is one of these; if so it is needed for this frame.
  bool useCopy(const xd::tex::GpuTexture* t);
  // Told when a copy had to go for lack of video memory.
  std::function<void(const void* key)> onDrop;
  void clear(const CopyOrder& o);

  // Sends the picture off to the one kept under this key. The last thing in a frame.
  bool sendPicture(const void* key);
  // What the last sendPicture left to do once the next frame has begun.
  void clearNext(const CopyOrder& o) { next_ = std::make_unique<CopyOrder>(o); }
  void show(const void* key);
  void black(bool on);
  void showAgain() { present(); }
  // Its pixels, for a test: 400 columns of 240, 3 bytes each. Null if there is no such picture.
  const u8* pixels(const void* key) const {
    for (const Picture& p : pictures_) if (p.key == key) return p.pixels;
    return nullptr;
  }

  // For a test program's log: told of each job before the chip gets it, with its addresses.
  std::function<void(const char* what, const void* from, const void* to, int w, int h)> tell;
  void tellFrame() const { if (tell) tell("frame, color and depth", main_.data, depth_, kWidth, kHeight); }

  struct Stats {
    uint32_t copies = 0, copiesRefused = 0, copiesDropped = 0, reorders = 0, pictures = 0;
    uint32_t videoMemoryFull = 0;
  } stats;

 private:
  struct Corner { float x, y, z, w, s, t; };
  struct Copy {
    const void* key;
    int w, h;                    // the game's
    int fromW, fromH;            // and of the part it was taken from
    C3D_Tex tex;
    C3D_FrameBuf buffer;
    xd::tex::GpuTexture gpu;
    uint32_t lastFrame;
    uint8_t order;               // kPlainOrder: the copy itself
    const xd::tex::GpuTexture* of;  // for one in another order: the copy it was made from
    uint32_t made;
  };
  struct Picture { const void* key; u8* pixels; };

  Copy* room(const void* key, int w, int h, int fromW, int fromH, uint8_t order, const xd::tex::GpuTexture* of);
  void drop(size_t i);
  bool dropOldest();
  // One rectangle, corners in clip space, drawn into `on` pixels of the current buffer.
  void rectangle(const Corner* c, int columns, int rows, const xdgeo::IntRect& on, const xdgeo::IntRect& part, float depth);
  void plain(const xdgeo::IntRect& part, const uint8_t color[4], uint8_t mask, bool depth, float z, bool mark);
  void present();
  void bindPicture(const C3D_Tex& from, bool smooth);

  xdgeo::GeoCitro3d& gpu_;
  xdgeo::ScreenTarget target_;
  C3D_Tex main_ = {}, second_ = {};
  void* depth_ = nullptr;
  C3D_FrameBuf mainBuffer_ = {}, secondBuffer_ = {};
  C3D_Tex bound_ = {};
  C3D_Tex spare_[2] = {};        // see leaveUnits; in linear and in video memory
  std::vector<std::unique_ptr<Copy>> copies_;
  std::vector<C3D_Tex> dead_;    // replaced within a frame; freed once that is over
  std::vector<Picture> pictures_;
  u8* blackPixels_ = nullptr;
  std::unique_ptr<CopyOrder> next_;
  uint32_t frame_ = 0, made_ = 0;
  uint8_t mark_ = 0;
  bool fresh_ = true;            // nothing has ever been cleared
  bool black_ = true;
  const void* shown_ = nullptr;
  int swap_ = 0;
  xdgeo::Mesh mesh_;
  xdgeo::DrawBatch batch_;
};

// The registers have room for 24 bits of an address in steps of 32 bytes. The 3DS
// has the memory its graphics chip can read at 0x14000000 or, for most programs, at
// 0x30000000, where one bit more is needed. Nothing the game owns lies at
// 0x10000000, so that bit can be put back.
void setMemoryBase(uintptr_t somethingInLinearMemory);
const uint8_t* textureAddress(uint32_t registerValue);

}  // namespace xdr
