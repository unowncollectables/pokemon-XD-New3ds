/* Serial ports: what is plugged in, and how often the pad is sampled. */
#ifndef XD_DOLPHIN_SI_H
#define XD_DOLPHIN_SI_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SI_ERROR_NO_RESPONSE 0x0008u
#define SI_GC_CONTROLLER 0x09000000u
u32 SIProbe(s32 chan);
void SISetSamplingRate(u32 msec);
#ifdef __cplusplus
}
#endif
#endif
