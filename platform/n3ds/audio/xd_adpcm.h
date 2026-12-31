/*
 * DSP-ADPCM: the GameCube's 4-bit sound format, which the 3DS's sound chip also plays.
 *
 * A frame is 8 bytes: one header byte (high nibble: coefficient pair 0..7, low nibble:
 * scale as a power of two) and 14 signed 4-bit samples, high nibble first. Each output is
 *     clamp16((nibble * 2^scale * 2048 + 1024 + c1 * previous + c2 * one_before) >> 11)
 *
 * Positions come in two kinds. A sample index counts 14 a frame. A nibble address counts
 * 16 a frame because it includes the header, so sample s is nibble s / 14 * 16 + s % 14 + 2.
 * Sound files store nibble addresses.
 */
#ifndef XD_ADPCM_H
#define XD_ADPCM_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { XD_ADPCM_FRAME_BYTES = 8, XD_ADPCM_FRAME_SAMPLES = 14 };

typedef struct {
    int16_t c[8][2];
} XdAdpcmCoefs;

typedef struct {
    int16_t h1, h2; /* the last output sample and the one before it */
} XdAdpcmState;

static inline uint32_t xd_adpcm_sample_to_nibble(uint32_t s) { return s / 14 * 16 + s % 14 + 2; }
/* A nibble address inside a header byte (n % 16 < 2) counts as the frame's first sample. */
static inline uint32_t xd_adpcm_nibble_to_sample(uint32_t n)
{
    uint32_t in = n % 16;
    return n / 16 * 14 + (in < 2 ? 0 : in - 2);
}
/* Bytes that hold samples [0, n), whole frames. */
static inline uint32_t xd_adpcm_bytes(uint32_t n) { return (n + 13) / 14 * 8; }

/* Decodes n samples starting at sample index first of data. st must hold the two outputs
 * before first and is moved forward. */
void xd_adpcm_decode(int16_t *out, const uint8_t *data, uint32_t first, uint32_t n,
                     const XdAdpcmCoefs *coefs, XdAdpcmState *st);

/* A chip that can only start at the front of a frame cannot jump to a loop point in the
 * middle of one. This builds a frame whose first samples are samples skip..13 of src, under
 * the same header. Decoded from the state at that point it gives the same output bit for
 * bit, because a sample depends only on the header, its nibble and the two before it.
 * Returns the number of samples in it that count: 14 - skip. The rest are zero nibbles. */
unsigned xd_adpcm_tail_frame(uint8_t dst[8], const uint8_t src[8], unsigned skip);

/* ---- headers ---- */

typedef struct {
    XdAdpcmCoefs coefs;
    uint8_t      start_ps, loop_ps;  /* frame header bytes in force at the start and the loop point */
    XdAdpcmState start, loop;        /* decoder state at the same two places */
} XdAdpcmChannel;

typedef struct {
    uint32_t rate;                   /* samples a second */
    uint32_t samples;                /* playable length */
    int      looped;
    uint32_t loop_start, loop_end;   /* sample indexes, loop_end is the first one not played */
    int      channels;
    uint32_t interleave;             /* bytes of one channel before the other's turn, 0 = none */
    XdAdpcmChannel ch[2];
} XdAdpcmInfo;

/* The 96-byte header of a mono ".dsp" file, big-endian. Returns 0, or a negative number
 * when the header cannot be right (see xd_adpcm.c). */
int xd_adpcm_parse_dsp(const uint8_t *h, size_t size, XdAdpcmInfo *out);

/* The header the game reads in front of its own stereo music streams, big-endian: at least
 * 0xAE bytes. Offsets were worked out from how the game's stream code uses them and have
 * not been checked against a real file. */
int xd_adpcm_parse_game_stream(const uint8_t *h, size_t size, XdAdpcmInfo *out);

#ifdef __cplusplus
}
#endif
#endif
