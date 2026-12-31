/*
 * The queue between the game's sound library and the mixer.
 *
 * The library decides what every voice does, 200 times a second, on the game's thread. The
 * mixing is done on another core. So each 5 ms step is written down here as a small list and
 * the mixer plays the lists in order. The game's thread can then be away for as long as there
 * are lists waiting (XD_TICKS_AHEAD * 5 ms) without a gap in the sound.
 *
 * One thread writes ticks, one thread mixes. No locks: each side owns one counter.
 */
#ifndef XD_SOUND_H
#define XD_SOUND_H
#include "xd_voice.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Ticks that may wait. More rides out longer frames, and adds 5 ms of delay each. */
#ifndef XD_TICKS_AHEAD
#define XD_TICKS_AHEAD 8
#endif

/* What one voice does in a tick. */
typedef struct {
    uint8_t      voice;
    uint8_t      start;      /* begin w; replaces what the voice played */
    uint8_t      play;       /* t is valid */
    uint8_t      stop;       /* end the voice after this tick (or at once when play is 0) */
    uint8_t      want_chip;
    uint8_t      delay_on, delay_l, delay_r;
    XdWave       w;          /* w.coefs is ignored, the values below are used */
    XdAdpcmCoefs coefs;
    XdVoiceTick  t;
} XdSoundOp;

typedef struct {
    int       ops;
    XdSoundOp op[2 * XD_VOICES]; /* a voice can stop and start in the same tick */
} XdSoundTick;

/* Called while mixing for each send bus that is on: 160 values left, right, surround. */
typedef void (*XdEffect)(void *user, int bus, int32_t *left, int32_t *right, int32_t *surround);

typedef struct {
    uint32_t mixed;     /* ticks played */
    uint32_t starved;   /* output blocks that found no tick waiting and were silent */
    XdVoiceStats voice;
} XdSoundStats;

/* Call before either thread uses the rest. chip and effect may be NULL. */
void xd_sound_init(const XdChip *chip, XdEffect effect, void *user);

/* Writer. begin gives an empty tick, or NULL when the queue is full. */
XdSoundTick *xd_sound_begin(void);
XdSoundOp   *xd_sound_op(XdSoundTick *t, int voice); /* a cleared entry */
void         xd_sound_commit(void);
unsigned     xd_sound_waiting(void);
/* Silences a voice in the ticks already waiting, for when the memory it plays from is about
 * to be used for something else. What is written afterwards is not touched. */
void         xd_sound_cancel(int voice);
/* Either thread: turn a send bus's effect on or off (bit 0 = A, bit 1 = B). */
void         xd_sound_effects(unsigned on);

/* Mixer. Writes 160 stereo samples. Returns 0 (and silence) when no tick was waiting. */
int  xd_sound_mix(int16_t *out);
void xd_sound_stats(XdSoundStats *s);

#ifdef __cplusplus
}
#endif
#endif
