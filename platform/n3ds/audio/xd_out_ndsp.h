/* Settings and extras of the 3DS output. */
#ifndef XD_OUT_NDSP_H
#define XD_OUT_NDSP_H
#include "xd_music.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Core and priority of the mixing thread, set before xd_out_start. Core 2 exists on the New
 * 3DS only and needs its flag in the program's header; if the thread cannot be made there it
 * is made on the default core, and xd_out_core says where it went. */
extern int xd_out_want_core, xd_out_priority;
int xd_out_core(void);

typedef struct {
    unsigned blocks;       /* mixed blocks handed over */
    unsigned late;         /* times every block had run out before the next was ready */
    unsigned worst_ms_x100, mean_ms_x100; /* time to mix one 5 ms block */
} XdOutStats;
void xd_out_stats(XdOutStats *s);

/* Plays a streamed file (xd_music.h) on two chip channels of its own. The memory given to
 * xd_music_open must come from linearAlloc. NULL stops it. Volumes 0..1. */
void xd_out_music(XdMusic *m, float left, float right);
/* 1 while m may still be used by the sound thread. Free its memory only after that. */
int xd_out_music_busy(const XdMusic *m);
/* Tells the player that a read ended. Any thread. */
void xd_out_music_read_done(uint32_t ticket, int ok);

#ifdef __cplusplus
}
#endif
#endif
