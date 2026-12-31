/* Force-include for the copies that tools/fix_gx.py makes: what the console's
 * compiler had built in, and what was taken out of those files. */
#ifndef XD_GX_LIBRARY_H
#define XD_GX_LIBRARY_H
#include <dolphin/types.h>
#include <dolphin/os.h>
#include "../xd_pipe.h"

/* Its checks on arguments are for a debug build, with variables of their own. */
#undef ASSERTLINE
#undef ASSERTMSGLINE
#undef ASSERTMSGLINEV
#define ASSERTLINE(...) ((void)0)
#define ASSERTMSGLINE(...) ((void)0)
#define ASSERTMSG1LINE(...) ((void)0)
#define ASSERTMSG2LINE(...) ((void)0)
#define ASSERTMSGLINEV(...) ((void)0)
#define index xd_index /* these two are functions of the C library elsewhere */
#define time xd_gx_time

/* What it needs of the console's system that the rest of the port does not. */
#define __OSBusClock 162000000u
#define __MEMRegs ((volatile u16*)xd_gx_registers + 0x2000)
typedef struct OSResetFunctionInfo OSResetFunctionInfo;
struct OSResetFunctionInfo { BOOL (*func)(BOOL); u32 priority; OSResetFunctionInfo *next, *prev; };
/* The chip needs no care before the program ends: libctru stops it. */
#define OSRegisterResetFunction(info) ((void)(info))
#define OSRegisterVersion(text) ((void)(text))

int __cntlzw(unsigned int x);
/* Puts the bits first..last (counted from the top) of v, turned left by n, into into. */
static inline u32 xd_bits_in(u32 into, u32 v, unsigned n, unsigned first, unsigned last) {
    u32 turned = n ? v << n | v >> (32 - n) : v;
    u32 mask = (0xFFFFFFFFu >> first) & (0xFFFFFFFFu << (31 - last));
    return (into & ~mask) | (turned & mask);
}
#define __rlwimi(into, v, n, first, last) xd_bits_in((u32)(into), (u32)(v), n, first, last)

/* The chip's registers: the pipe and the marks don't use them, and what the
 * library still writes there (the processor's own way into the frame buffer,
 * performance counters) has nothing to act on. */
extern u32 xd_gx_registers[0x1400];
#undef OSPhysicalToUncached
#define OSPhysicalToUncached(address) ((void*)((u8*)xd_gx_registers + ((address) & 0x4FFF)))
/* Its list recorder looks for the writing position at its place among them. */
unsigned int PortGX_ReadCPUFifoWriteReg(void);
static inline void xd_gx_flushed(void) {
    xd_pipe_sync();
    xd_gx_registers[0x3014 / 4] = PortGX_ReadCPUFifoWriteReg();
}
#define PPCSync xd_gx_flushed
static inline void EnableWriteGatherPipe(void) {}

typedef struct { u8 r, g, b, a; } XdColorBytes;
#define xd_color32(c) ((u32)(c)->r << 24 | (u32)(c)->g << 16 | (u32)(c)->b << 8 | (c)->a)
#define xd_color_from32(c, v) ((c)->r = (u8)((v) >> 24), (c)->g = (u8)((v) >> 16), (c)->b = (u8)((v) >> 8), (c)->a = (u8)(v))
#define xd_pair32(p) ((u32)(u16)(p)[0] << 16 | (u16)(p)[1])

/* Matrices and lights go in as they lie in memory. The last argument was the pipe's address. */
static inline void xd_put_floats(const f32* f, int n) { while (n--) xd_putf(*f++); }
#define WriteProjPS(m, pipe) xd_put_floats(m, 6)
#define WriteMTXPS4x3(m, pipe) xd_put_floats((const f32*)(m), 12)
#define WriteMTXPS4x2(m, pipe) xd_put_floats((const f32*)(m), 8)
#define WriteMTXPS3x3(m, pipe) xd_put_floats((const f32*)(m), 9)
#define WriteMTXPS3x3from3x4(m, pipe) \
    do { const f32* xd_m = (const f32*)(m); xd_put_floats(xd_m, 3); xd_put_floats(xd_m + 4, 3); xd_put_floats(xd_m + 8, 3); } while (0)
#define Copy6Floats(from, to) memcpy((void*)(to), (from), 24)
/* From 24 bits of a register back to the address, as gx/render_screen.h does it. The
 * rings lie in the same memory as the textures. */
static inline void* xd_texture_address(int v) {
    u32 a = (u32)v << 5;
    return (void*)(a >= 0x10000000u ? a | ((u32)xd_pipe.at & 0x20000000u) : a);
}
/* Three words that are always 0, the colour, and twelve numbers. */
#define PushLight(light, pipe) \
    do { const u32* xd_l = (const u32*)(light); xd_put32(0); xd_put32(0); xd_put32(0); xd_put32(xd_l[3]); \
         xd_put_floats((const f32*)xd_l + 4, 12); } while (0)
#endif
