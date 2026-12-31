// What the game's source needs from a PC to run its drawing code: a place for
// write-gather pipe stores to go, and a few PowerPC operations.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
void xdPut(int size, const void* value);   // one pipe store, in host byte order
extern unsigned int xdPipeWord[2];         // only ever has its address taken

void xdHost_WriteProjPS(const float* m, float* dest);
void xdHost_Copy6Floats(const float* m, float* dest);
void xdHost_WriteMTXPS4x3(const float* m, float* dest);
void xdHost_WriteMTXPS3x3from3x4(const float* m, float* dest);
void xdHost_WriteMTXPS3x3(const float* m, float* dest);
void xdHost_WriteMTXPS4x2(const float* m, float* dest);
#ifdef __cplusplus
}
#endif

// rlwimi: rotate left, then insert the masked bits. PowerPC counts bit 0 at the top.
static inline unsigned xdRlwimi(unsigned a, unsigned s, int sh, int mb, int me) {
  const unsigned r = sh ? (s << sh) | (s >> (32 - sh)) : s;
  const unsigned from = 0xFFFFFFFFu >> mb, to = 0xFFFFFFFFu << (31 - me);
  const unsigned mask = mb <= me ? (from & to) : (from | to);
  return (a & ~mask) | (r & mask);
}
#ifndef __rlwimi
#define __rlwimi(a, s, sh, mb, me) xdRlwimi((a), (s), (sh), (mb), (me))
#endif
#ifndef __cntlzw
#define __cntlzw(v) ((v) ? __builtin_clz(v) : 32)
#endif

#ifdef __cplusplus
extern "C++" {
template <class T> struct XdPort {
  void operator=(T v) const { xdPut(int(sizeof v), &v); }
};
struct GamePipe {
  XdPort<unsigned char> u8;
  XdPort<unsigned short> u16;
  XdPort<unsigned int> u32;
  XdPort<signed char> s8;
  XdPort<short> s16;
  XdPort<int> s32;
  XdPort<float> f32;
};
static const GamePipe xdPipe = {};
}
#define GXWGFifo xdPipe
#else
#define GXWGFifo (*(PPCWGPipe*)xdPipeWord)
#endif
