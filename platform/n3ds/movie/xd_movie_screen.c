#include "xd_movie_screen.h"

#include <stdlib.h>
#include <string.h>

void (*xd_movie_quad)(const XdMovieTexture *, int, int, int, int);
void (*xd_movie_wait)(const uint8_t *);

/* ---- the colours, by processor ---- */

/* The game's stages, worked out from the constants it sets in THPDraw.cpp:
 *   R = Y + 2 (V * 180/256 - 90)
 *   B = Y + 2 (U * 227/256 - 114), the product rounded before it is doubled
 *   G = Y + 135 - U * 88/256 - V * 183/256, each product rounded
 * The GPU makes n + n / 128 of a constant n, so 179, 226, 88 and 182 become the numbers here. */
static struct { int16_t r[256], b[256], gu[256], gv[256]; int made; } s_sums;

static void make_sums(void)
{
    int i;
    for (i = 0; i < 256; i++) {
        s_sums.r[i] = (int16_t)(((i * 360 + 128) >> 8) - 180);
        s_sums.b[i] = (int16_t)(2 * (((i * 227 + 128) >> 8) - 114));
        s_sums.gu[i] = (int16_t)(135 - ((i * 88 + 127) >> 8));
        s_sums.gv[i] = (int16_t)-((i * 183 + 127) >> 8);
    }
    s_sums.made = 1;
}

static uint8_t clamped(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }

void xd_movie_convert(const XdMovieJob *j)
{
    unsigned x, y, i;
    if (!s_sums.made) make_sums();
    for (y = 0; y < j->height; y += 8) {
        uint8_t *to = j->texels + (size_t)y * j->tex_width * 3;
        for (x = 0; x < j->width; x += 8)
            for (i = 0; i < 64; i++, to += 3) {
                /* Z order: the bits of i belong to x and y in turn */
                const unsigned px = x + ((i & 1) | (i >> 1 & 2) | (i >> 2 & 4));
                const unsigned py = y + ((i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4));
                const int l = j->y[py * j->width + px];
                const size_t c = (size_t)(py / 2) * (j->width / 2) + px / 2;
                const unsigned u = j->u[c], v = j->v[c];
                to[0] = clamped(l + s_sums.b[u]); /* the PICA keeps blue first */
                to[1] = clamped(l + s_sums.gu[u] + s_sums.gv[v]);
                to[2] = clamped(l + s_sums.r[v]);
            }
    }
}

static int cpu_convert(const XdMovieJob *j) { return xd_movie_convert(j), 0; }
static void cpu_wrote(const void *p, size_t n) { (void)p, (void)n; }
static void *cpu_alloc(size_t n) { return aligned_alloc(128, (n + 127) & ~(size_t)127); }
const XdMovieConverter xd_movie_by_cpu = {cpu_alloc, free, cpu_convert, cpu_wrote};

/* ---- the pictures ---- */

/* One texture for each brightness plane in use. The game runs at most 4 movies with 3 sets of
 * planes each, and never decodes into a set that is still being drawn, so a texture is as
 * safe from being overwritten too early as the planes themselves. */
enum { SLOTS = 4 * 3 };
typedef struct {
    const uint8_t *key; /* the brightness plane, NULL = free */
    XdMovieTexture t;
    uint8_t *texels;
    size_t   bytes;
    unsigned used;
    int      ready;
} Slot;

static const XdMovieConverter *s_by = &xd_movie_by_cpu;
static Slot s_slot[SLOTS];
static unsigned s_time, s_failures;

unsigned xd_movie_converter_failures(void) { return s_failures; }

void xd_movie_screen_fill(const XdMovieJob *j)
{
    if (s_by->convert(j) == 0) return;
    s_failures++;
    xd_movie_convert(j);
    s_by->wrote(j->texels, (size_t)j->tex_width * j->height * 3);
}

static void not_needed(const Slot *s)
{
    if (s->texels && xd_movie_wait) xd_movie_wait(s->texels);
}

void xd_movie_screen_clear(void)
{
    unsigned i;
    for (i = 0; i < SLOTS; i++) if (s_slot[i].texels) not_needed(&s_slot[i]), s_by->release(s_slot[i].texels);
    memset(s_slot, 0, sizeof s_slot);
}

void xd_movie_set_converter(const XdMovieConverter *c)
{
    xd_movie_screen_clear(); /* its memory came from the old one */
    s_by = c;
}

static unsigned power_of_two(unsigned n)
{
    unsigned p = 8;
    while (p < n) p *= 2;
    return p;
}

static Slot *find(const uint8_t *key)
{
    unsigned i;
    for (i = 0; i < SLOTS; i++) if (s_slot[i].key == key) return &s_slot[i];
    return NULL;
}

int xd_movie_screen_reserve(const uint8_t *key, unsigned width, unsigned height, XdMovieJob *job)
{
    const unsigned tw = power_of_two(width), th = power_of_two(height);
    const size_t bytes = (size_t)tw * th * 3;
    Slot *s = find(key);
    unsigned i;
    if (!s) s = find(NULL);
    if (!s) /* the one drawn longest ago is left over from a movie that has ended */
        for (s = s_slot, i = 1; i < SLOTS; i++) if (s_time - s_slot[i].used > s_time - s->used) s = &s_slot[i];
    not_needed(s);
    if (s->bytes != bytes) {
        if (s->texels) s_by->release(s->texels);
        memset(s, 0, sizeof *s);
        s->texels = s_by->alloc(bytes);
        if (!s->texels) return 1;
        s->bytes = bytes;
    }
    if (s->t.width != width || s->t.height != height) { /* make the border black */
        memset(s->texels, 0, bytes);
        s_by->wrote(s->texels, bytes);
        s->t = (XdMovieTexture){s->texels, tw, th, width, height};
    }
    s->key = key;
    s->used = ++s_time;
    s->ready = 0;
    job->width = width;
    job->height = height;
    job->texels = s->texels;
    job->tex_width = tw;
    return 0;
}

void xd_movie_screen_done(const uint8_t *key)
{
    Slot *s = find(key);
    if (s) s->ready = 1;
}

const XdMovieTexture *xd_movie_screen_get(const uint8_t *key)
{
    Slot *s = key ? find(key) : NULL;
    if (!s || !s->ready) return NULL;
    s->used = ++s_time;
    return &s->t;
}
