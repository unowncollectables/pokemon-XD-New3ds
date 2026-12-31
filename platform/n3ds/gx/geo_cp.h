// Reads the GameCube command stream and keeps the register state.
//
// XD does not only call the GX library: its GSgfx layer writes command
// processor, transform unit and pixel registers into the write-gather pipe
// itself, and so do its menus, effects and particles. So the stream is the one
// place where everything the game draws passes, and this reader is the front
// door of the 3DS renderer. Library calls reach it as the bytes they write.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "geo_state.h"
#include "geo_vertex.h"
#include "xd_pipe.h"

namespace xdgeo {

struct RawDraw {
  uint8_t prim = 0;   // Prim
  uint8_t vat = 0;
  uint16_t count = 0;
  const uint8_t* verts = nullptr;
  uint16_t vertSize = 0;
};

// What the reader hands on. Register writes arrive after the state has changed.
class CommandSink {
 public:
  virtual ~CommandSink() = default;
  virtual void onDraw(const RawDraw&) = 0;
  // A display list is about to be read. Return true to skip its contents (the
  // sink has already dealt with them).
  virtual bool onListBegin(const uint8_t*, uint32_t) { return false; }
  virtual void onListEnd() {}
  virtual void onBeforeStateChange() {}   // CP, XF or pixel state is about to change
  virtual void onBp(uint8_t /*reg*/, uint32_t /*value24*/) {}
  virtual void onXf(uint16_t /*addr*/, int /*words*/) {}
  virtual void onInvalidateVtx() {}
  // The port's own command (xd_pipe.h), except for arrays, which are dealt with here.
  virtual void onPort(uint8_t /*kind*/, const uint32_t /*values*/[3]) {}
};

class CommandReader {
 public:
  // Turns an address from the stream into a pointer. The game masks array
  // bases with 0x3FFFFFFF; user-mode pointers on the 3DS are below that, so on
  // the console the default (address = pointer) should do. Unmeasured.
  using Resolve = const uint8_t* (*)(void* user, uint32_t addr);

  CommandReader(GpuState& state, CommandSink& sink) : st_(state), sink_(sink) {}
  void setResolver(Resolve fn, void* user) { resolve_ = fn; resolveUser_ = user; }

  // Commands may be cut anywhere; the tail waits for the next call.
  void feed(const uint8_t* data, size_t size);
  void callList(const uint8_t* list, uint32_t size);
  // For arrays whose pointer does not fit the stream (tests on a PC) or whose
  // numbers are in host order (GSGFX_VF_SET_ARRAY_NATIVE in the decomp).
  void setArray(int slot, const void* data, uint8_t stride, bool native);

  bool idle() const { return pending_.empty(); }
  // The rest of a command that was cut will not come.
  void drop() { pending_.clear(); }

  struct Errors {
    uint32_t badOpcode = 0;       // unknown command: the rest of that buffer was dropped
    uint32_t cutList = 0;         // a display list ended inside a command
    uint32_t nestedList = 0;      // a list called from a list (the hardware can't)
    uint32_t badXfAddress = 0;
    uint8_t lastBadOpcode = 0;
  } errors;

 private:
  size_t parse(const uint8_t* p, size_t n, bool inList);
  void writeCp(uint8_t reg, uint32_t v);
  void writeXf(uint16_t addr, const uint8_t* data, int words, bool native);
  void writeBp(uint32_t v);
  uint16_t vertSize(int vat);

  GpuState& st_;
  CommandSink& sink_;
  Resolve resolve_ = nullptr;
  void* resolveUser_ = nullptr;
  std::vector<uint8_t> pending_;
  uint16_t sizeCache_[8] = {};
  uint8_t sizeValid_ = 0;
  bool inList_ = false;
};

// Stand-in for the write-gather pipe at 0xCC008000. Assigning to a member
// appends the value to the stream in big-endian order, as the console does:
//   xdgeo::WritePipe GXWGFifo;   GXWGFifo.u8 = 0x98;
class WritePipe {
 public:
  explicit WritePipe(CommandReader* r = nullptr) : u8(this), u16(this), u32(this), s8(this), s16(this), s32(this), f32(this), reader_(r) {}
  WritePipe(const WritePipe&) = delete;
  WritePipe& operator=(const WritePipe&) = delete;
  void attach(CommandReader* r) { flush(); reader_ = r; }
  void flush() { if (n_ && reader_) reader_->feed(buf_, n_); n_ = 0; }

  // While a list is being recorded the bytes go there instead.
  void beginList(void* list, uint32_t size) { flush(); list_ = static_cast<uint8_t*>(list); listSize_ = size; listPos_ = 0; listOverflow_ = false; }
  uint32_t endList() {  // size padded to 32 with NOPs, or 0 when it did not fit
    while (listPos_ & 31 && listPos_ < listSize_) list_[listPos_++] = 0;
    const uint32_t r = listOverflow_ ? 0 : listPos_;
    list_ = nullptr;
    return r;
  }

  template <int Bytes, class T> class Port {
   public:
    explicit Port(WritePipe* p) : p_(p) {}
    void operator=(T v) {
      if constexpr (Bytes == 1) p_->put1(uint8_t(v));
      else if constexpr (Bytes == 2) p_->put2(uint16_t(v));
      else { uint32_t w; std::memcpy(&w, &v, 4); p_->put4(w); }
    }
   private:
    WritePipe* p_;
  };
  Port<1, uint8_t> u8;
  Port<2, uint16_t> u16;
  Port<4, uint32_t> u32;
  Port<1, int8_t> s8;
  Port<2, int16_t> s16;
  Port<4, int32_t> s32;
  Port<4, float> f32;

 private:
  uint8_t* room(uint32_t n) {
    if (list_) {
      if (listPos_ + n > listSize_) { listOverflow_ = true; return spill_; }
      uint8_t* p = list_ + listPos_;
      listPos_ += n;
      return p;
    }
    if (n_ + n > sizeof(buf_)) flush();
    uint8_t* p = buf_ + n_;
    n_ += n;
    return p;
  }
  void put1(uint8_t v) { *room(1) = v; }
  void put2(uint16_t v) { uint8_t* p = room(2); p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); }
  void put4(uint32_t v) { uint8_t* p = room(4); p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }

  CommandReader* reader_;
  uint32_t n_ = 0;
  uint8_t buf_[4096];
  uint8_t spill_[4];
  uint8_t* list_ = nullptr;
  uint32_t listSize_ = 0, listPos_ = 0;
  bool listOverflow_ = false;
};

}  // namespace xdgeo
