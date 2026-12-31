/* The Game Boy Advance link. A 3DS has no such port, so every call answers what
 * a GameCube answers when no cable is plugged in, and the game shows its own
 * "not connected" messages. Trading over a link is not emulated. */
#include <dolphin/gba.h>

void GBAInit(void) {}
s32 GBAGetStatus(s32 c, u8* status) { return (void)c, (void)status, GBA_NOT_READY; }
s32 GBAReset(s32 c, u8* status) { return (void)c, (void)status, GBA_NOT_READY; }
s32 GBARead(s32 c, u8* dst, u8* status) { return (void)c, (void)dst, (void)status, GBA_NOT_READY; }
s32 GBAWrite(s32 c, u8* src, u8* status) { return (void)c, (void)src, (void)status, GBA_NOT_READY; }
/* Refused at once: the callback is not called for a request that never starts. */
s32 GBAGetStatusAsync(s32 c, u8* s, GBACallback cb) { return (void)c, (void)s, (void)cb, GBA_NOT_READY; }
s32 GBAResetAsync(s32 c, u8* s, GBACallback cb) { return (void)c, (void)s, (void)cb, GBA_NOT_READY; }
s32 GBAReadAsync(s32 c, u8* d, u8* s, GBACallback cb) { return (void)c, (void)d, (void)s, (void)cb, GBA_NOT_READY; }
s32 GBAWriteAsync(s32 c, u8* d, u8* s, GBACallback cb) { return (void)c, (void)d, (void)s, (void)cb, GBA_NOT_READY; }
