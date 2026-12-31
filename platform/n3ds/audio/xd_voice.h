/*
 * The voice layer that stands where the GameCube's sound chip program stood.
 *
 * The game's sound library asks for up to 64 voices, 200 times a second, 160 output samples
 * at 32 kHz each time, and may change a voice's pitch and envelope every 32 samples inside
 * that. This keeps those numbers. Two kinds of voice:
 *
 *   mixed    decoded, resampled and mixed here into stereo, with a send bus the game's own
 *            reverb runs on. Everything with an effect send has to be mixed here, because
 *            the 3DS library does not hand the chip's effect buses to a program.
 *   chip     played by the 3DS sound chip on a channel of its own, for long dry sounds: the
 *            game's music streams. Costs the CPU next to nothing.
 *
 * Plain C, no 3DS calls: the chip is behind XdChip, so all of this runs in the PC tests.
 */
#ifndef XD_VOICE_H
#define XD_VOICE_H
#include "xd_wave.h"
#ifdef __cplusplus
extern "C" {
#endif

enum {
    XD_VOICES = 64,
    XD_TICK_SAMPLES = 160, /* 5 ms at 32 kHz */
    XD_SUBS = 5,           /* parts of a tick with their own pitch and envelope */
    XD_SUB_SAMPLES = 32,
    XD_CHIP_CHANNELS = 8,
    XD_AUX_FRAMES = 3      /* a send is heard two ticks later, as on the console */
};

typedef enum { XD_BUS_L, XD_BUS_R, XD_BUS_S, XD_AUXA_L, XD_AUXA_R, XD_AUXA_S,
               XD_AUXB_L, XD_AUXB_R, XD_AUXB_S, XD_BUSES } XdBus;

/* What a voice does during one tick. */
typedef struct {
    uint32_t pitch[XD_SUBS];     /* input samples per output sample, 16.16 */
    uint16_t env[XD_SUBS];       /* envelope at the start of each part, 0..0x7FFF */
    int16_t  env_step[XD_SUBS];  /* added every sample */
    uint16_t vol[XD_BUSES];      /* target at the end of the tick, 0..0x7FFF; it is ramped to */
    int      lp_on;              /* low-pass filter: out = (a * in + b * last out) / 32768 */
    uint16_t lp_a, lp_b;
    int      first_sub;          /* silent before this part (a voice started inside the tick) */
    int      subs;               /* parts to play counted from 0, less than XD_SUBS if it stops early */
} XdVoiceTick;

/* The sound chip, as far as the voice layer needs it. */
typedef struct {
    void *user;
    void (*start)(void *user, int channel, const XdWave *w);
    void (*stop)(void *user, int channel);
    /* rate in samples a second, volumes 0..1 */
    void (*set)(void *user, int channel, float rate, float left, float right);
    uint32_t (*position)(void *user, int channel); /* sample index in the wave now playing */
    int  (*playing)(void *user, int channel);
} XdChip;

typedef struct {
    int      on, on_chip, channel, fresh;
    XdWave   wave;
    uint32_t pos;                /* next input sample to decode */
    uint32_t frac;
    int16_t  hist[4];            /* last four input samples, oldest first */
    XdAdpcmState st;
    uint16_t vol[XD_BUSES];
    int      tail;               /* samples of silence fed since the end of the data */
    int      delay_on;
    uint8_t  delay[2], delay_to[2];
    int16_t  delay_buf[64];
    unsigned delay_pos;
    int16_t  lp;                 /* last output of the low-pass filter */
    int16_t  last[2];            /* last left and right sample before the volumes */
} XdVoice;

typedef struct {
    uint32_t ticks;
    uint32_t mixed, on_chip;     /* voices in the last tick */
    uint32_t peak_mixed;
    uint32_t clipped;            /* output samples that hit the limit, ever */
    uint32_t refused;            /* waves with something unplayable in them, ever */
} XdVoiceStats;

typedef struct {
    XdVoice  v[XD_VOICES];
    XdChip   chip;
    int      has_chip;
    unsigned chip_used;          /* bit a channel */
    int32_t  bus[3][XD_TICK_SAMPLES];                         /* L, R, S */
    int32_t  aux[2][XD_AUX_FRAMES][3][XD_TICK_SAMPLES];       /* A and B sends: L, R, S */
    int      aux_on[2];
    unsigned aux_frame;
    int32_t  pop[XD_BUSES];      /* what cut-off voices left behind, fading to nothing */
    int16_t  fir[128][4];
    XdVoiceStats stats;
} XdMixer;

/* chip may be NULL: then every voice is mixed. */
void xdv_init(XdMixer *m, const XdChip *chip);

/* Starts a wave on a voice, replacing what it played. want_chip asks for a chip channel;
 * it is given when one is free and the wave is ADPCM. Returns 0, or -1 (and counts it in
 * stats.refused) when the wave cannot be played: no data, no coefficients or empty. */
int  xdv_start(XdMixer *m, int voice, const XdWave *w, int want_chip);
/* Cuts a voice. The jump that would click is kept as an offset on each bus and faded out by
 * 20 steps a sample, the rate the library itself uses. */
void xdv_stop(XdMixer *m, int voice);
int  xdv_active(const XdMixer *m, int voice);
/* Sample index being played, for refilling rings. */
uint32_t xdv_position(const XdMixer *m, int voice);
/* Left and right delay in samples, 0..32 each: the library's trick for placing a sound by
 * the time between the ears. The change is made one sample at a time. */
void xdv_set_delay(XdMixer *m, int voice, int on, unsigned left, unsigned right);

/* One tick: begin, then voice for each active voice, then end. */
void xdv_begin(XdMixer *m);
/* Returns 1 while the voice goes on, 0 when its data ran out (the voice is then off). */
int  xdv_voice(XdMixer *m, int voice, const XdVoiceTick *t);
/* Writes 160 stereo samples. */
void xdv_end(XdMixer *m, int16_t *out);

/* The send bus an effect should work on now, 160 values each for left, right and surround,
 * laid out one after another. Values are samples times 256. Call it after xdv_end. */
int32_t *xdv_aux(XdMixer *m, int which);
void xdv_enable_aux(XdMixer *m, int which, int on);
/* Moves on to the next tick's buffers. Call it last. */
void xdv_next(XdMixer *m);

#ifdef __cplusplus
}
#endif
#endif
