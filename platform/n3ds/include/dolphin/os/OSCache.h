/* Cache and locked-cache calls. See os/xd_mem.c for what they do here. */
#ifndef XD_OSCACHE_H
#define XD_OSCACHE_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
void DCInvalidateRange(void* addr, u32 nBytes);
void DCFlushRange(void* addr, u32 nBytes);
void DCStoreRange(void* addr, u32 nBytes);
void DCFlushRangeNoSync(void* addr, u32 nBytes);
void DCStoreRangeNoSync(void* addr, u32 nBytes);
void DCZeroRange(void* addr, u32 nBytes);
void DCTouchRange(void* addr, u32 nBytes);
void ICInvalidateRange(void* addr, u32 nBytes);

void LCEnable(void);
void LCDisable(void);
u32 LCStoreData(void* destAddr, void* srcAddr, u32 nBytes);
u32 LCLoadData(void* destAddr, void* srcAddr, u32 nBytes);
u32 LCQueueLength(void);
void LCQueueWait(u32 len);

void PPCSync(void);
#ifdef __cplusplus
}
#endif
#endif
