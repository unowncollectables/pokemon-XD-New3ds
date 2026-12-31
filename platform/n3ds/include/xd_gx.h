/* Force-include in every file of the game, after xd_compat.h: how its drawing
 * code reaches the port.
 *
 * The game's files need the declarations of the console's graphics library
 * (dolphin/gx). Those are not ours; XD_GX_HEADERS names a folder with them. The
 * functions themselves come from the player's own checkout (tools/fix_gx.py) and,
 * where they would talk to the chip, from gx/gx_fifo.cpp. */
#ifndef XD_GX_H
#define XD_GX_H
#include <dolphin/gx/GXVert.h>
#include "../gx/xd_pipe.h"
#undef GXWGFifo

#ifdef __cplusplus
/* `GXWGFifo.u8 = x` puts a value into the pipe. Only the game's C++ files write that way. */
struct XdPipePort {
    struct Put8 { void operator=(unsigned char v) const { xd_put8(v); } } u8;
    struct Put16 { void operator=(unsigned short v) const { xd_put16(v); } } u16;
    struct Put32 { void operator=(unsigned int v) const { xd_put32(v); } } u32;
    struct PutS8 { void operator=(signed char v) const { xd_put8((unsigned char)v); } } s8;
    struct PutS16 { void operator=(short v) const { xd_put16((unsigned short)v); } } s16;
    struct PutS32 { void operator=(int v) const { xd_put32((unsigned int)v); } } s32;
    struct PutF { void operator=(float v) const { xd_putf(v); } } f32;
    constexpr XdPipePort() : u8{}, u16{}, u32{}, s8{}, s16{}, s32{}, f32{} {}
};
static constexpr XdPipePort GXWGFifo;
extern "C" {
#endif
/* Where the pipe stands in its ring; bit 26: it has started over since the ring was set. */
unsigned int PortGX_ReadCPUFifoWriteReg(void);
/* The library's array call has three arguments, that of some headers five. The game uses three. */
void xd_gx_set_array(int attr, const void* data, unsigned char stride) __asm__("GXSetArray");
/* Not in every set of headers. */
void GXSaveGPFifo(void* fifo);
void* GXSetBreakPtCallback(void (*callback)(void));
#ifdef __cplusplus
}
#endif
/* A header read after this one may still declare the longer one. */
#define XD_GX_PICK(a1, a2, a3, a4, a5, name, ...) name
#define XD_GX_LONGER(attr, data, size, stride, native) xd_gx_not_used(attr, data, size, stride, native)
#define GXSetArray(...) XD_GX_PICK(__VA_ARGS__, XD_GX_LONGER, XD_GX_LONGER, xd_gx_set_array, 0, 0)(__VA_ARGS__)
#endif
