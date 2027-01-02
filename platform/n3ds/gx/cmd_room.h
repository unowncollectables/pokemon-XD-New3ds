// Room for the chip's commands.
//
// citro3d writes all commands of a frame into one piece of memory, and libctru stops the program
// when that is full. C3D_GetCmdBufUsage doesn't warn of it: it tells how full the piece was when
// it was last cut (C3D_FrameSplit), not how full it is. So this looks at libctru's own place in
// the piece before every draw. If the next draw might not fit, the commands so far are put into
// the chip's queue, and the writing goes on in another piece. The chip keeps all its registers
// from one list to the next, so nothing has to be set again, and the draws stay in their order.
//
// The pieces come from linear memory when they are first needed, and stay for the next frames.
// All of them are free again once a frame begins, as C3D_FrameBegin waits for the chip. If there
// is no memory for another one, or too many in the queue, the chip does what there is, and the
// writing goes on from the start once it has finished.
#pragma once
#include <3ds.h>
#include <citro3d.h>

#include <functional>
#include <vector>

namespace xdgeo {

class CommandRoom {
 public:
  // The most words that one draw takes, with everything citro3d knows sent anew, and then the end
  // of a list. tests/commands measures 1474 for the draw with the real library, with a shader as
  // long as there can be.
  static constexpr u32 kDraw = 1600, kEnd = 16;
  // citro3d has 32 places in the chip's queue. A picture's way to the screen takes 3 of them.
  static constexpr u32 kLists = 24;

  // Right after C3D_FrameBegin, and right before every draw.
  void begin();
  void forDraw() { if (gpuCmdBufSize - gpuCmdBufOffset < kDraw + kEnd) next(); }
  // Has the chip do everything so far and waits for it, within a frame. Memory that only this
  // frame's draws were still using is free afterwards.
  void finishSoFar();
  void exit();

  // Called with true before finishSoFar() lets the chip start, and with false when it is done.
  std::function<void(bool)> aroundWait;
  u32 pieceWords = 0x10000;  // of each further piece

  // Words written in this frame so far, and the lists they are in.
  u32 words() const { return before_ + u32(gpuCmdBuf - start_) + gpuCmdBufOffset; }
  u32 lists() const { return lists_; }
  // Since the program started, or since someone set them to 0.
  struct { u32 words, lists, waits; } most = {0, 0, 0};
  void count();  // at the end of a frame

 private:
  void next();
  std::vector<u32*> pieces_;
  u32* start_ = nullptr;
  u32 before_ = 0, lists_ = 0, used_ = 0;
};

}  // namespace xdgeo
