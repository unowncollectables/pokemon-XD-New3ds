/* Video timing. The picture itself belongs to the graphics part. */
#ifndef XD_DOLPHIN_VI_H
#define XD_DOLPHIN_VI_H
#include <dolphin/types.h>
/* Game files count on this header to bring the picture formats along. */
#if __has_include(<dolphin/gx/GXStruct.h>)
#include <dolphin/gx/GXStruct.h>
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define VI_NTSC 0
#define VI_FIELD_ABOVE 1
#define VI_FIELD_BELOW 0
struct _GXRenderModeObj;
typedef void (*VIRetraceCallback)(u32 retraceCount);
void VIInit(void);
void VIConfigure(const struct _GXRenderModeObj* rm);
void VIFlush(void);
void VIWaitForRetrace(void);
void VISetNextFrameBuffer(void* fb);
void* VIGetNextFrameBuffer(void);
void* VIGetCurrentFrameBuffer(void);
void VISetBlack(BOOL black);
u32 VIGetRetraceCount(void);
u32 VIGetNextField(void);
u32 VIGetTvFormat(void);
u32 VIGetDTVStatus(void);
VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback callback);
VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback callback);
#ifdef __cplusplus
}
#endif
#endif
