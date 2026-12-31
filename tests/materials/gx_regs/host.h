// What the game's graphics library needs from the console, for a PC build.
#pragma once
static inline unsigned regs_rotate_insert(unsigned a, unsigned s, int sh, int mb, int me) {
  const unsigned r = sh ? s << sh | s >> (32 - sh) : s;
  const unsigned m = (0xFFFFFFFFu >> mb) & (0xFFFFFFFFu << (31 - me));
  return (r & m) | (a & ~m);
}
#define __rlwimi regs_rotate_insert
#define __cntlzw(x) ((x) ? __builtin_clz(x) : 32)
void regs_put_u8(unsigned v);
void regs_put_u16(unsigned v);
void regs_put_u32(unsigned v);
void regs_put_f32(float v);
