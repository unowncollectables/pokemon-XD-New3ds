/* xd_movie_y2r.c against a stand-in for the 3DS's colour converter, compared with the
 * processor's version of the same sums. */
#include "fake_y2r.h"
#include "xd_movie_screen.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) ((c) ? (void)0 : (printf("FAILED line %d: %s\n", __LINE__, #c), exit(1)))

static uint8_t y[640 * 480], u[320 * 240], v[320 * 240];
static uint32_t rnd = 3;

static int compare(unsigned w, unsigned h) /* the largest difference from the processor's picture */
{
    int most = 0;
    for (size_t i = 0; i < w * h; i++) y[i] = (uint8_t)((rnd = rnd * 1664525u + 1013904223u) >> 24);
    for (size_t i = 0; i < w * h / 4; i++) u[i] = (uint8_t)((rnd = rnd * 1664525u + 1013904223u) >> 24), v[i] = (uint8_t)(rnd >> 16);
    XdMovieJob put = {.y = y, .u = u, .v = v};
    CHECK(xd_movie_screen_reserve(y, w, h, &put) == 0);
    xd_movie_screen_fill(&put);
    xd_movie_screen_done(y);
    const XdMovieTexture *t = xd_movie_screen_get(y);
    CHECK(t && t->width == w && t->height == h);
    const size_t bytes = (size_t)t->tex_width * t->tex_height * 3;
    uint8_t *want = calloc(1, bytes);
    CHECK(want != NULL);
    const XdMovieJob j = {y, u, v, w, h, want, t->tex_width};
    xd_movie_convert(&j);
    for (size_t i = 0; i < bytes; i++) if (abs(want[i] - t->texels[i]) > most) most = abs(want[i] - t->texels[i]);
    free(want);
    return most;
}

int main(void)
{
    fake_y2r.missing = 1;
    CHECK(xd_movie_use_y2r() != 0 && compare(64, 48) == 0); /* the processor goes on doing it */
    fake_y2r.missing = 0, fake_y2r.no_event = 1;
    CHECK(xd_movie_use_y2r() != 0 && compare(64, 48) == 0 && fake_y2r.conversions == 0);
    fake_y2r.no_event = 0;
    CHECK(xd_movie_use_y2r() == 0);
    static const unsigned size[][2] = {{640, 480}, {640, 448}, {512, 448}, {608, 320}, {160, 112}, {16, 16}};
    for (unsigned i = 0; i < 6; i++) {
        fake_y2r.waits = (int)i;
        /* the console rounds a product before it doubles it and the converter does not */
        CHECK(compare(size[i][0], size[i][1]) <= 2);
        CHECK(fake_y2r.conversions == (int)i + 1);
    }
    CHECK(fake_y2r.waited == 15 && xd_movie_converter_failures() == 0);
    fake_y2r.refuse = 1;
    CHECK(compare(160, 112) == 0 && xd_movie_converter_failures() == 1);
    fake_y2r.refuse = 0, fake_y2r.never = 1;
    CHECK(compare(160, 112) == 0 && xd_movie_converter_failures() == 2);
    fake_y2r.never = 0, fake_y2r.waits = 0;
    CHECK(compare(160, 112) <= 2 && xd_movie_converter_failures() == 2);
    xd_movie_screen_clear();
    puts("the colour converter's part: passed");
    return 0;
}
