/* For the compile check only: names that belong to the graphics part. */
#ifndef XD_GX_STANDIN_H
#define XD_GX_STANDIN_H
#include <dolphin/gx/GXVert.h>
#undef GXWGFifo
typedef union XdCheckPipe {
    unsigned char u8;
    unsigned short u16;
    unsigned int u32;
    unsigned long long u64;
    signed char s8;
    short s16;
    int s32;
    float f32;
} XdCheckPipe;
#ifdef __cplusplus
extern "C" {
#endif
extern volatile XdCheckPipe GXWGFifo;
unsigned int PortGX_ReadCPUFifoWriteReg(void);
void GXSaveGPFifo(void* fifo);
void* GXSetBreakPtCallback(void (*callback)(void));
#ifdef __cplusplus
}
#endif
/* The console's GXSetArray has three arguments, Aurora's five. */
#define XD_PICK_5(a1, a2, a3, a4, a5, name, ...) name
#define XD_ARRAY_5(attr, base, size, stride, le) GXSetArray(attr, base, size, stride, le)
#define XD_ARRAY_3(attr, base, stride) GXSetArray(attr, base, 0, stride, 0)
#define GXSetArray(...) XD_PICK_5(__VA_ARGS__, XD_ARRAY_5, XD_ARRAY_4, XD_ARRAY_3)(__VA_ARGS__)
#endif
