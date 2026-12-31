/* Makes THP movies for the tests: our own pictures and sound, through our own small encoder.
 * It shares nothing with the decoder but the format's constants, and works in floating point
 * by the textbook formulas, so that the two can check each other. */
#ifndef MAKE_MOVIE_H
#define MAKE_MOVIE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint8_t *p; size_t n, room; } MovieBytes;
void bytes_put(MovieBytes *b, const void *p, size_t n);
void bytes_u8(MovieBytes *b, unsigned v);
void bytes_u16(MovieBytes *b, unsigned v);
void bytes_u32(MovieBytes *b, uint32_t v);
void bytes_free(MovieBytes *b);

typedef struct {
    int step;          /* how coarse: 1 is nearly lossless, 100 is blocks */
    int restart;       /* MCUs between pauses, 0 = none */
    int as_jpeg;       /* an ordinary JPEG file: 0xFF bytes escaped, restart marks written */
    int one_table;     /* all three planes use table 0 */
    int extra_marks;   /* add a comment and an application block */
    int no_end;        /* leave out the end mark */
    int deep_codes;    /* spread the codes out so that many are longer than 9 bits */
} PictureOptions;

/* The coefficients the last picture was written with, before quantizing back:
 * [block][row * 8 + column], already multiplied by the table. Blocks in file order. */
typedef struct { double (*c)[64]; int n; } Coefficients;

void make_picture(MovieBytes *out, const uint8_t *const plane[3], int w, int h, const PictureOptions *o, Coefficients *kept);

/* A sound block: n pairs (first channel first), or n single samples when channels is 1. past
 * holds each channel's last two decoded samples and is moved on; pass zeros at the start. */
void make_sound(MovieBytes *out, const int16_t *in, int n, int channels, int16_t past[2][2]);

typedef struct {
    int width, height, frames;
    float rate;
    int channels, frequency, tracks; /* channels 0 = no sound */
    PictureOptions picture;
} MovieOptions;
/* Frame f of the test film, as full-range Y, U, V planes of w * h, a quarter, a quarter. */
void draw_frame(uint8_t *y, uint8_t *u, uint8_t *v, int w, int h, int f);
/* Sample i of a track's channel. */
int16_t sound_at(int track, int channel, long i, int frequency);
/* A whole .thp file. frame_at, if given, gets the place of each frame block. */
void make_movie(MovieBytes *out, const MovieOptions *o, uint32_t *frame_at);

#ifdef __cplusplus
}
#endif
#endif
