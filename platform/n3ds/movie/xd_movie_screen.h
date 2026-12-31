/*
 * From a decoded movie frame to the screen.
 *
 * The game draws a movie with three brightness textures and four TEV stages that work the
 * colours out. On a 3DS that would mean converting three textures by processor every frame,
 * and sums that leave the 0..1 range its stages keep to. So the port does the colours once,
 * right after decoding, with the 3DS's own YUV converter (Y2R), which writes a texture. What
 * is left for the graphics part is one plain textured rectangle: xd_movie_quad below.
 */
#ifndef XD_MOVIE_SCREEN_H
#define XD_MOVIE_SCREEN_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* A finished picture: an RGB8 texture in the PICA's layout, 8 by 8 tiles in Z order. The top
 * row of the picture is first in memory, which the PICA calls t = 1. So the picture spans
 *     s from 0 to width / tex_width,   t from 1 (top) to 1 - height / tex_height (bottom).
 * tex_width and tex_height are powers of two. What lies outside the picture is black. */
typedef struct XdMovieTexture {
    const uint8_t *texels;
    unsigned tex_width, tex_height;
    unsigned width, height;
} XdMovieTexture;

/* The drawing, set before the first movie; xd_movie_gpu.cpp has ours. It is called on the game's thread,
 * in the middle of the game's drawing for the current layer, and has to
 *   - finish the GX draws given before it, then draw this rectangle: opaque, no depth test and
 *     no depth or alpha write, not culled, the texture's colour unchanged, filtered smoothly;
 *   - place it at x, y, w, h in the game's frame buffer pixels (640 by 480, y down) through
 *     the same mapping to the 3DS's screen or target as every other draw;
 *   - bind the texture afresh: it lies in linear memory, outside the texture cache, and the
 *     same address holds other pictures later;
 *   - set all of its own state again before the next GX draw.
 * Ours leaves a note in the game's drawing commands and does it when that is played.
 * The game sends its own "drawn up to here" mark after it and does not reuse the picture until
 * that mark comes back. */
extern void (*xd_movie_quad)(const XdMovieTexture *picture, int x, int y, int w, int h);

/* The picture that the 3DS's chip draws from may still be needed when the game is done with
 * it: the game's mark comes back when its commands have been read. Set by the graphics part,
 * called on the game's thread before texels are written to again or given back; returns when
 * no draw needs them any more. */
extern void (*xd_movie_wait)(const uint8_t *texels);

/* ---- the colours ---- */

typedef struct {
    const uint8_t *y, *u, *v;       /* rows without gaps */
    unsigned width, height;         /* multiples of 16 */
    uint8_t *texels;
    unsigned tex_width;
} XdMovieJob;

typedef struct {
    void *(*alloc)(size_t bytes);   /* memory the GPU can read, at least 128 byte aligned */
    void  (*release)(void *p);
    int   (*convert)(const XdMovieJob *job); /* returns when it is done; nonzero if it failed */
    void  (*wrote)(const void *texels, size_t bytes); /* the processor wrote to a texture */
} XdMovieConverter;

/* The processor's way: the same sums as the GameCube's four stages, bit for bit. */
extern const XdMovieConverter xd_movie_by_cpu;
void xd_movie_convert(const XdMovieJob *job);
/* The 3DS's hardware way. Returns nonzero, and changes nothing, if the converter is not there. */
int xd_movie_use_y2r(void);
void xd_movie_set_converter(const XdMovieConverter *c); /* kept, not copied. Not during a movie. */
/* How often the hardware failed and the processor had to do it. */
unsigned xd_movie_converter_failures(void);

/* ---- the finished pictures, used by the movie part itself ---- */

/* The game tells its pictures apart by the address of their brightness plane, so that is the
 * key here too. All of these are for the game's thread, but for _fill. */

/* Make room for the next picture under this key. Fills in the job's size and texture. Returns
 * nonzero if there is no memory. */
int xd_movie_screen_reserve(const uint8_t *key, unsigned width, unsigned height, XdMovieJob *job);
/* Do the colours of a reserved picture, on any thread. */
void xd_movie_screen_fill(const XdMovieJob *job);
/* It is finished, and may be drawn from now on. */
void xd_movie_screen_done(const uint8_t *key);
/* The finished picture under this key, or NULL. */
const XdMovieTexture *xd_movie_screen_get(const uint8_t *key);
void xd_movie_screen_clear(void);

#ifdef __cplusplus
}
#endif
#endif
