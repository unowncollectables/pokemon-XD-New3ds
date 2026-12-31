// See gx_fifo.h. The functions here stand in for the part of the console's
// graphics library that talks to the chip; the rest of that library only writes
// commands and is used as it is (tools/fix_gx.py).
#include "gx_fifo.h"

#include <dolphin/os.h>
#include <xd_system.h>

namespace {

// How the game sees a ring. Its own code reads and writes these fields, so their
// order and sizes are not ours to choose. The first 128 bytes of it are the game's.
struct Ring {
  uint8_t* base;
  uint8_t* last;  // the last word, not one past it
  u32 size, high, low;
  uint8_t* read;
  uint8_t* write;
  s32 count;
  u8 cpuAttached, gpAttached;
  uint8_t* end() const { return base + size; }
};

XdGpReader* s_reader;

Ring* s_cpu;                // where xd_pipe writes
bool s_wrapped;             // the pipe has started over since that ring was set
Ring* s_gp;                 // what is read
uint8_t *s_read, *s_until;  // the reading position, and the end of what there is to read
uint8_t* s_break;
bool s_breakOn, s_atBreak;
bool s_linked;              // one ring for both: read as soon as it is written
bool s_toPlay;              // a piece has been set and is not read yet
bool s_breakWaits;          // it is read, but the 3DS's chip is still drawing

uint16_t s_token;
bool s_finished, s_finishWaits;
OSThreadQueue s_finishQueue;

typedef void (*Plain)(void);
Plain s_onBreak, s_onFinish;
void (*s_onToken)(u16);

// Marks read outside an interrupt; the game hears of them at its next safe point.
// Like the chip, which knows only the last mark, this may lose the oldest.
constexpr uint32_t kMarks = 64;
uint16_t s_marks[kMarks];
uint32_t s_marksIn, s_marksOut;

void playPiece(xd_irq*);
void tellMarks(xd_irq*);
void tellFinish(xd_irq*);
void tellDrawn(xd_irq*);
xd_irq s_playIrq = {nullptr, playPiece, nullptr, 0};
xd_irq s_markIrq = {nullptr, tellMarks, nullptr, 0};
xd_irq s_finishIrq = {nullptr, tellFinish, nullptr, 0};
xd_irq s_drawnIrq = {nullptr, tellDrawn, nullptr, 0};

struct NoInterrupts {
  BOOL was = OSDisableInterrupts();
  ~NoInterrupts() { OSRestoreInterrupts(was); }
};

s32 distance(const Ring& r) {
  const s32 n = s32(r.write - r.read);
  return n < 0 ? n + s32(r.size) : n;
}

// Reads on up to `to`, round the end of the ring if that lies behind.
void readTo(uint8_t* to) {
  if (!s_reader) xd_fatal("Drawing commands, but no graphics to draw them");
  uint8_t* from = s_read;
  s_read = to;
  if (to < from) {
    if (from != s_gp->end()) s_reader->play(from, uint32_t(s_gp->end() - from));
    from = s_gp->base;
  }
  if (to != from) s_reader->play(from, uint32_t(to - from));
}

void startOver() {
  if (!s_cpu) xd_fatal("Drawing commands before the graphics were started");
  if (s_linked) {
    // Everything up to here is read now, so the writer can't catch up with the reader.
    readTo(s_gp->end());
    s_read = s_gp->base;
  }
  xd_pipe.at = s_cpu->base;
  s_wrapped = true;
}

void reachBreak() {
  s_atBreak = true;
  if (s_onBreak) s_onBreak();
}

void playPiece(xd_irq*) {
  if (!s_toPlay) return;  // taken back in the meantime
  s_toPlay = false;
  readTo(s_breakOn ? s_break : s_until);
  if (!s_breakOn) return;
  if (s_reader->drawing()) s_breakWaits = true;
  else reachBreak();
}

void tellMarks(xd_irq*) {
  while (s_marksOut != s_marksIn) {
    const uint16_t v = s_marks[s_marksOut++ % kMarks];
    if (s_onToken) s_onToken(v);
  }
}

void tellFinish(xd_irq*) {
  s_finished = true;
  if (s_onFinish) s_onFinish();
  OSWakeupThread(&s_finishQueue);
}

void tellDrawn(xd_irq*) {
  if (!s_reader || s_reader->drawing()) return;
  if (s_finishWaits) {
    s_finishWaits = false;
    tellFinish(nullptr);
  }
  if (s_breakWaits) {
    s_breakWaits = false;
    reachBreak();
  }
}

void setPipe(Ring* r) {
  s_cpu = r;
  s_wrapped = false;
  xd_pipe.at = r->write;
  xd_pipe.stop = r->end();
}

void link() {
  const bool now = s_cpu && s_cpu == s_gp;
  if (now && !s_linked) s_read = s_gp->read;
  s_linked = now;
  if (s_gp) s_gp->gpAttached = 1;
}

Ring* ring(void* p) { return static_cast<Ring*>(p); }

}  // namespace

void xd_gp_set_reader(XdGpReader* reader) { s_reader = reader; }

void xd_gp_token(uint16_t value, bool interrupt) {
  s_token = value;
  if (!interrupt) return;
  if (xd_in_irq()) {
    if (s_onToken) s_onToken(value);
    return;
  }
  if (s_marksIn - s_marksOut == kMarks) s_marksOut++;
  s_marks[s_marksIn++ % kMarks] = value;
  xd_irq_post(&s_markIrq);
}

void xd_gp_finish() {
  if (s_reader->drawing()) s_finishWaits = true;
  else xd_irq_post(&s_finishIrq);
}

void xd_gp_drawn() { xd_irq_post(&s_drawnIrq); }

extern "C" {

XdPipe xd_pipe;
u32 xd_gx_registers[0x1400];  // see library/xd_gx_library.h

void xd_pipe_turn(const uint8_t* bytes, unsigned n) {
  while (n--) {
    if (xd_pipe.at == xd_pipe.stop) startOver();
    *xd_pipe.at++ = *bytes++;
  }
}

// After GXFlush, which writes 32 zeros: on the console they push the last full
// line of 32 bytes out, and what is left of them is thrown away later.
void xd_pipe_sync(void) {
  if (!s_cpu) return;
  uint8_t* line = s_cpu->base + (uint32_t(xd_pipe.at - s_cpu->base) & ~31u);
  bool rest = false;
  for (const uint8_t* p = line; p != xd_pipe.at; p++) rest |= *p != 0;
  if (!rest) xd_pipe.at = line;
  while (uint32_t(xd_pipe.at - s_cpu->base) & 31) *xd_pipe.at++ = 0;
  if (s_linked) {
    readTo(xd_pipe.at);
    s_until = s_read;
  }
  if (xd_pipe.at == xd_pipe.stop) startOver();
}

unsigned int PortGX_ReadCPUFifoWriteReg(void) {
  return (unsigned(uintptr_t(xd_pipe.at)) & 0x03FFFFE0u) | unsigned(s_wrapped) << 26;
}

// The numbers in this array were written by the game's code and are in the
// processor's own byte order; the note goes into the ring, to be read in its turn.
void PortGX_SetArrayLE(u32 attr, const void* data, u32, u8 stride, u8 native) {
  if (native) {
    xd_put_port(XD_PORT_ARRAY, (attr - 9) << 8 | stride, u32(uintptr_t(data)), 0);
    return;
  }
  xd_put8(0x08), xd_put8(uint8_t(0xA0 + (attr - 9))), xd_put32(u32(uintptr_t(data)) & 0x3FFFFFFF);
  xd_put8(0x08), xd_put8(uint8_t(0xB0 + (attr - 9))), xd_put32(stride);
}

// ---- Rings ----------------------------------------------------------------

void GXInitFifoLimits(void* fifo, u32 high, u32 low) {
  ring(fifo)->high = high;
  ring(fifo)->low = low;
}
void GXInitFifoPtrs(void* fifo, void* read, void* write) {
  NoInterrupts off;
  Ring& r = *ring(fifo);
  r.read = static_cast<uint8_t*>(read);
  r.write = static_cast<uint8_t*>(write);
  r.count = distance(r);
}
void GXInitFifoBase(void* fifo, void* base, u32 size) {
  Ring& r = *ring(fifo);
  r.base = static_cast<uint8_t*>(base);
  r.last = r.base + size - 4;
  r.size = size;
  GXInitFifoLimits(fifo, size - 0x4000, (size / 2) & ~31u);
  GXInitFifoPtrs(fifo, base, base);
}

void GXSetCPUFifo(void* fifo) {
  NoInterrupts off;
  if (s_linked) readTo(xd_pipe.at);
  setPipe(ring(fifo));
  link();
}

void GXSetGPFifo(void* fifo) {
  NoInterrupts off;
  if (s_linked) readTo(xd_pipe.at);
  s_linked = false;
  s_gp = ring(fifo);
  s_read = s_gp->read;
  s_until = s_gp->write;
  s_atBreak = s_breakWaits = false;
  link();
  s_toPlay = !s_linked && (s_breakOn || s_read != s_until);  // an empty piece reaches its end too
  if (s_toPlay) xd_irq_post(&s_playIrq);
}

void GXEnableBreakPt(void* at) {
  NoInterrupts off;
  s_break = static_cast<uint8_t*>(at);
  s_breakOn = true;
  s_atBreak = false;
}
void GXDisableBreakPt(void) {
  NoInterrupts off;
  s_breakOn = s_atBreak = false;
}

void __GXSaveCPUFifoAux(void* fifo) {
  NoInterrupts off;
  Ring& r = *ring(fifo);
  if (&r != s_cpu) return;
  r.write = xd_pipe.at;
  if (s_linked) r.read = s_read;
  r.count = distance(r);
}
void GXFlush(void);
void GXSaveCPUFifo(void* fifo) {
  GXFlush();
  __GXSaveCPUFifoAux(fifo);
}
void GXSaveGPFifo(void* fifo) {
  NoInterrupts off;
  Ring& r = *ring(fifo);
  if (&r != s_gp) return;
  r.read = s_read;
  if (s_linked) r.write = xd_pipe.at;
  r.count = distance(r);
}
void GXGetFifoPtrs(void* fifo, void** read, void** write) {
  NoInterrupts off;
  Ring& r = *ring(fifo);
  if (&r == s_cpu) r.write = xd_pipe.at;
  if (&r == s_gp) r.read = s_read;
  r.count = distance(r);
  *read = r.read;
  *write = r.write;
}
void* GXGetCPUFifo(void) { return s_cpu; }
void* GXGetGPFifo(void) { return s_gp; }
void* GXGetFifoBase(const void* fifo) { return static_cast<const Ring*>(fifo)->base; }
u32 GXGetFifoSize(const void* fifo) { return static_cast<const Ring*>(fifo)->size; }

void GXGetGPStatus(u8* overHigh, u8* underLow, u8* readIdle, u8* commandIdle, u8* atBreak) {
  xd_irq_poll();
  const s32 left = s_gp ? distance(*s_gp) : 0;
  *overHigh = s_gp && u32(left) > s_gp->high;
  *underLow = s_gp && u32(left) < s_gp->low;
  *readIdle = *commandIdle = !s_toPlay && !s_breakWaits;
  *atBreak = s_atBreak;
}

// ---- Marks and interrupts ---------------------------------------------------

u16 GXReadDrawSync(void) {
  xd_irq_poll();
  return s_token;
}
void* GXSetBreakPtCallback(Plain cb) {
  Plain old = s_onBreak;
  s_onBreak = cb;
  return reinterpret_cast<void*>(old);
}
void* GXSetDrawSyncCallback(void (*cb)(u16)) {
  void (*old)(u16) = s_onToken;
  s_onToken = cb;
  return reinterpret_cast<void*>(old);
}
void* GXSetDrawDoneCallback(Plain cb) {
  Plain old = s_onFinish;
  s_onFinish = cb;
  return reinterpret_cast<void*>(old);
}

void GXSetDrawDone(void) {
  NoInterrupts off;
  s_finished = false;
  xd_put8(0x61);
  xd_put32(0x45000002);
  GXFlush();
}
void GXWaitDrawDone(void) {
  NoInterrupts off;
  while (!s_finished) OSSleepThread(&s_finishQueue);
}
void GXDrawDone(void) {
  GXSetDrawDone();
  GXWaitDrawDone();
}

// ---- What the library's own files ask for -------------------------------------

void GXResetWriteGatherPipe(void) {}  // nothing is held back

// The game gives a picture up. The 3DS's chip can't be stopped in the middle; it
// finishes what it has, and nobody waits for it but the next picture.
void __GXAbort(void) {
  NoInterrupts off;
  s_toPlay = s_breakWaits = s_finishWaits = s_atBreak = false;
  s_marksOut = s_marksIn;
  if (s_reader) s_reader->abort();
}
void __GXCleanGPFifo(void) {
  NoInterrupts off;
  if (!s_gp) return;
  s_until = s_read = s_gp->read = s_gp->write = s_gp->base;
  s_gp->count = 0;
  if (s_linked) setPipe(s_gp);
  s_breakOn = false;
}

void __GXPEInit(void) { OSInitThreadQueue(&s_finishQueue); }
void xd_graphics_start(void);  // gfx_start.cpp, or a test
void __GXFifoInit(void) {
  s_cpu = s_gp = nullptr;
  s_linked = s_breakOn = s_atBreak = s_toPlay = s_breakWaits = s_finishWaits = false;
  s_marksIn = s_marksOut = 0;
  xd_graphics_start();
}

}  // extern "C"
