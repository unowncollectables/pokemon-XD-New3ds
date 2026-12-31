/*
 * What the sound layer needs from the machine: a thread that keeps playing mixed blocks.
 * xd_out_ndsp.c does it on the 3DS, tests/audio/fake3ds stands in for the chip on a PC.
 */
#ifndef XD_OUT_H
#define XD_OUT_H
#include "xd_voice.h"
#ifdef __cplusplus
extern "C" {
#endif

/* The chip's own voices, for xd_sound_init. NULL if this output has none. */
const XdChip *xd_out_chip(void);

/* Starts playing xd_sound_mix. want_ticks is called from the sound thread each time the queue
 * has room again. Returns 0, or -1 when the sound chip cannot be opened. */
int  xd_out_start(void (*want_ticks)(void));
void xd_out_stop(void);

/* Guards what the effects read, so the game cannot change a reverb while it is running.
 * May be taken again by the thread that has it. */
void xd_out_lock(void);
void xd_out_unlock(void);

#ifdef __cplusplus
}
#endif
#endif
