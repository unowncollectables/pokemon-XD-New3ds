/* Stands in for the game's THPDraw.cpp: the same four functions, but the picture is already a
 * texture with finished colours, so drawing it takes one rectangle. */
#include "xd_movie.h"
#include "xd_movie_screen.h"

#include <xd_system.h>

/* A member function of the game's drawing layer: puts a mark into the GPU's work and returns
 * its number. The game waits for it before it uses the planes again. */
unsigned short layer_mark(void *layer) __asm__("_ZN10GSgfxLayer9tokenMarkEv");

void THPGXSetRenderLayer(void *layer);
void THPGXYuv2RgbSetup(void);
short THPGXYuv2RgbDraw(unsigned char *y, unsigned char *u, unsigned char *v, short left, short top,
                       short width, short height, short draw_width, short draw_height);
void THPGXRestore(void);

static void *s_layer;

void THPGXSetRenderLayer(void *layer) { s_layer = layer; }

/* The game sets projection, TEV and blending here. xd_movie_quad brings its own. */
void THPGXYuv2RgbSetup(void) {}
void THPGXRestore(void) {}

short THPGXYuv2RgbDraw(unsigned char *y, unsigned char *u, unsigned char *v, short left, short top,
                       short width, short height, short draw_width, short draw_height)
{
    const XdMovieTexture *t = xd_movie_finished(y);
    (void)u, (void)v, (void)width, (void)height;
    if (!xd_movie_quad) XD_MISSING("drawing a movie's picture, xd_movie_quad");
    /* None if it turned out to be damaged: the screen stays black and the game ends the movie. */
    if (t) xd_movie_quad(t, left, top, draw_width, draw_height);
    return (short)layer_mark(s_layer);
}
