/* Force-include in every file of the game, after xd_compat.h: how its drawing
 * code reaches the port.
 *
 * The declarations of the console's graphics library come from the player's own
 * checkout, like its functions (tools/fix_gx.py). What would talk to the chip
 * is in gx/gx_fifo.cpp. */
#ifndef XD_GX_H
#define XD_GX_H
#include <dolphin/gx/GXVert.h>

/* The game's C++ files name these structures by the type's name, which works
 * only where the structure's own name is the same. */
#define _GXColor GXColor
#define _GXFogAdjTable GXFogAdjTable
#define _GXVtxDescList GXVtxDescList
#define _GXTexMtxType GXTexMtxType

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
#ifdef __cplusplus
}
#endif
#endif
