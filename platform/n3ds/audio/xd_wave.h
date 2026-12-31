/*
 * One sound in memory, and how to feed it to a player that only takes buffers starting at
 * the front of a frame (the 3DS sound chip's wave buffers).
 */
#ifndef XD_WAVE_H
#define XD_WAVE_H
#include "xd_adpcm.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { XD_FMT_ADPCM, XD_FMT_PCM16BE, XD_FMT_PCM8 } XdFormat;

typedef struct {
    uint8_t        format;     /* XdFormat. Not the enum: its size depends on the compiler's flags,
                                * and the sound library's side is built with others */
    const uint8_t *data;
    uint32_t       start;       /* first sample to play */
    uint32_t       length;      /* samples to play up to when not looped */
    uint32_t       loop_start;
    uint32_t       loop_length; /* 0 = not looped */
    /* Set for a ring that something else keeps refilling: at the wrap the decoder carries on
     * from its own last outputs instead of going back to loop_state. */
    int            ring;
    const XdAdpcmCoefs *coefs;  /* ADPCM only, must stay valid while the sound plays */
    XdAdpcmState   start_state, loop_state;
} XdWave;

/* A piece for the player's queue. */
typedef struct {
    const uint8_t *data;        /* front of a frame */
    uint32_t       samples;
    uint32_t       first;       /* sample index in the wave of the piece's first sample */
    int            set_state;   /* 0: carry on from the piece before */
    uint8_t        ps;          /* header byte of the first frame */
    XdAdpcmState   state;
    uint8_t        tail[8];     /* storage for a rebuilt frame, data points here when used */
} XdPiece;

typedef struct {
    const XdWave *w;
    uint32_t      pos;
    uint32_t      max_samples;  /* longest piece to hand out */
    int           need_state;
    int           looped_back;
    int           done;
} XdPieceIter;

/* ADPCM waves only. max_samples is rounded down to whole frames, at least one. */
void xd_piece_begin(XdPieceIter *it, const XdWave *w, uint32_t max_samples);
/* Fills *p (which must not move while it is queued, because of tail). Returns 0 at the end
 * of a wave that does not loop. */
int xd_piece_next(XdPieceIter *it, XdPiece *p);

#ifdef __cplusplus
}
#endif
#endif
