#include "cmd_room.h"

#include <algorithm>

namespace xdgeo {

void CommandRoom::begin() {
  start_ = gpuCmdBuf;
  before_ = used_ = 0;
  lists_ = 1;
}

void CommandRoom::next() {
  if (lists_ < kLists && used_ == pieces_.size()) {
    u32* more = static_cast<u32*>(linearAlloc(pieceWords * 4));
    if (more) pieces_.push_back(more);
  }
  if (lists_ >= kLists || used_ == pieces_.size()) { finishSoFar(); return; }
  before_ = words();
  C3D_FrameSplit(GX_CMDLIST_FLUSH);
  start_ = pieces_[used_++];
  GPUCMD_SetBuffer(start_, pieceWords, 0);
  lists_++;
}

void CommandRoom::finishSoFar() {
  if (aroundWait) aroundWait(true);
  count();
  const u32 written = words();
  C3D_FrameEnd(GX_CMDLIST_FLUSH);
  C3D_FrameBegin(0);
  begin();
  before_ = written;
  most.waits++;
  if (aroundWait) aroundWait(false);
}

void CommandRoom::count() {
  most.words = std::max(most.words, words());
  most.lists = std::max(most.lists, lists_);
}

void CommandRoom::exit() {
  for (u32* p : pieces_) linearFree(p);
  pieces_.clear();
}

}  // namespace xdgeo
