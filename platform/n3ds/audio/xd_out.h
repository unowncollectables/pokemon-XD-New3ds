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

/* What came of starting. */
typedef enum {
    XD_OUT_OK,
    XD_OUT_NO_PROGRAM, /* the chip's own program, dspfirm.cdc, was not found or cannot be read */
    XD_OUT_REFUSED,    /* the system said no for another reason */
    XD_OUT_MEMORY,     /* no memory for the buffers */
    XD_OUT_THREAD,     /* no thread to mix on */
    XD_OUT_SILENT      /* everything said yes, but the chip does not run */
} XdOutStart;

/* Starts playing xd_sound_mix. want_ticks is called from the sound thread each time the queue
 * has room again. When it fails, everything is given back. */
XdOutStart xd_out_start(void (*want_ticks)(void));
/* The system's own code for the last failure, 0 where it gave none. */
unsigned xd_out_result(void);
void xd_out_stop(void);

/* Guards what the effects read, so the game cannot change a reverb while it is running.
 * May be taken again by the thread that has it. */
void xd_out_lock(void);
void xd_out_unlock(void);

#ifdef __cplusplus
}
#endif
#endif
