#include "xd_movie.h"

#include "xd_movie_screen.h"
#include "xd_thp.h"

#include <xd_system.h>

#include <stdlib.h>
#include <string.h>

void OSReport(const char *text, ...);
int THPInit(void);

static XdThpDecoder s_decoder;
static int s_ready;
static unsigned s_pictures, s_loose, s_damaged;

static int failed(const char *what, int error)
{
    if (error) {
        s_damaged++;
        OSReport("movie: bad %s: %s\n", what, xd_thp_error_text(error));
    }
    return error;
}

/* ---- pictures, one at a time ----
 * The game's thread sets everything here up, hands it to the worker, and does not touch it
 * again before the worker's wait has returned. */
static const XdMovieWorker *s_worker;
static struct {
    int            busy;            /* handed out and not collected yet */
    const void    *player;          /* whose picture */
    const uint8_t *key;
    uint8_t       *data;            /* a copy: the game reads the next block into the original */
    size_t         size, room;
    uint8_t       *planes;
    size_t         planes_room;
    XdMovieJob     screen;
    int            error;           /* the result */
} s_job;

/* Damage found in a picture whose call had already returned, for each running movie. */
enum { MOVIES = 4 };
static struct { const void *player; int error; } s_late[MOVIES];
static const void *s_new; /* a movie that has not had a picture yet */
/* The final blocks that have been read. No later call could report damage in their pictures. */
static struct { const uint8_t *from; size_t size; } s_final[MOVIES];

static void decode_job(void)
{
    uint8_t *const plane[3] = {(uint8_t *)s_job.screen.y, (uint8_t *)s_job.screen.u, (uint8_t *)s_job.screen.v};
    s_job.error = xd_thp_picture(&s_decoder, s_job.data, s_job.size, s_job.screen.width, s_job.screen.height, plane, XD_THP_LINES);
    if (!s_job.error) xd_movie_screen_fill(&s_job.screen);
}

static void collect(void)
{
    static unsigned turn;
    unsigned i;
    if (!s_job.busy) return;
    {
        const int was = xd_time_in(XD_TIME_MOVIE);
        s_worker->wait();
        xd_time_in(was);
    }
    s_job.busy = 0;
    if (!failed("picture", s_job.error)) {
        s_pictures++;
        s_loose += (unsigned)s_decoder.loose_end;
        xd_movie_screen_done(s_job.key);
        return;
    }
    for (i = 0; i < MOVIES && s_late[i].player && s_late[i].player != s_job.player; i++) {}
    if (i == MOVIES) i = turn++ % MOVIES; /* all left over from movies that were stopped */
    s_late[i].player = s_job.player;
    s_late[i].error = s_job.error;
}

static int late_error(const void *player) /* and forget it */
{
    unsigned i;
    for (i = 0; i < MOVIES; i++)
        if (s_late[i].player == player) {
            s_late[i].player = NULL;
            return s_late[i].error;
        }
    return 0;
}

static int make_room(uint8_t **p, size_t *room, size_t need)
{
    if (need <= *room) return 1;
    free(*p);
    *room = 0;
    need = (need + 0x3FFF) & ~(size_t)0x3FFF;
    *p = aligned_alloc(32, need);
    if (!*p) return 0;
    *room = need;
    return 1;
}

static void forget_all(void)
{
    collect();
    memset(s_late, 0, sizeof s_late);
    memset(s_final, 0, sizeof s_final);
    s_new = NULL;
    xd_movie_screen_clear();
}

void xd_movie_set_worker(const XdMovieWorker *w)
{
    forget_all();
    s_worker = w;
}

const XdMovieTexture *xd_movie_finished(const unsigned char *y)
{
    if (s_job.busy && s_job.key == y) collect();
    return xd_movie_screen_get(y);
}

/* ---- the game's calls ---- */

/* When a movie starts and no other is running. */
int THPInit(void)
{
    forget_all();
    xd_thp_decoder_init(&s_decoder);
    s_ready = 1;
    return 1;
}

int xd_movie_header_ok(const void *player)
{
    const char *why;
    if (xd_thp_header_check(player, &why) != XD_THP_OK) {
        OSReport("movie: not played, %s\n", why);
        return 0;
    }
    /* The player's memory may have been that of an earlier movie. */
    collect();
    late_error(player);
    s_new = player;
    return 1;
}

int xd_movie_frame_ok(const void *player, const unsigned char *block, unsigned size, int last)
{
    static unsigned turn;
    XdThpFrame frame;
    if (last) {
        turn = (turn + 1) % MOVIES;
        s_final[turn].from = block;
        s_final[turn].size = size;
    }
    return !failed("frame", xd_thp_frame_read(player, block, size, last, &frame));
}

static int is_final(const uint8_t *data) /* and forget it */
{
    unsigned i;
    for (i = 0; i < MOVIES; i++)
        if ((uintptr_t)data - (uintptr_t)s_final[i].from < s_final[i].size) {
            s_final[i].size = 0;
            return 1;
        }
    return 0;
}

int xd_movie_picture(const void *player, const unsigned char *data, unsigned size,
                     unsigned char *y, unsigned char *u, unsigned char *v)
{
    const XdThpHeader *h = player;
    const size_t pixels = (size_t)h->width * h->height;
    const int now = is_final(data) || player == s_new;
    int error;
    if (!s_ready) THPInit();
    (void)u, (void)v; /* the game never looks into its planes, so they stay unused */
    collect();
    error = late_error(player);
    if (error) return error;
    if (!make_room(&s_job.planes, &s_job.planes_room, pixels * 3 / 2) ||
        xd_movie_screen_reserve(y, h->width, h->height, &s_job.screen)) {
        OSReport("movie: no memory for its picture\n");
        return XD_THP_ERRORS;
    }
    s_job.key = y;
    s_job.player = player;
    s_job.size = size;
    s_job.screen.y = s_job.planes;
    s_job.screen.u = s_job.planes + pixels;
    s_job.screen.v = s_job.planes + pixels / 4 * 5;
    if (s_worker && !now && make_room(&s_job.data, &s_job.room, size)) {
        memcpy(s_job.data, data, size);
        s_job.busy = 1;
        s_worker->start(decode_job);
        return XD_THP_OK;
    }
    if (player == s_new) s_new = NULL;
    /* xd_thp_picture only reads through this */
    {
        uint8_t *const copy = s_job.data;
        const int was = xd_time_in(XD_TIME_MOVIE);
        s_job.data = (uint8_t *)(uintptr_t)data;
        decode_job();
        s_job.data = copy;
        xd_time_in(was);
    }
    if (failed("picture", s_job.error)) return s_job.error;
    s_pictures++;
    s_loose += (unsigned)s_decoder.loose_end;
    xd_movie_screen_done(y);
    return XD_THP_OK;
}

unsigned xd_movie_sound(const void *player, short *out, const unsigned char *data, unsigned size, int *error)
{
    const XdThpHeader *h = player;
    uint32_t samples;
    const int was = xd_time_in(XD_TIME_MOVIE);
    *error = failed("sound", xd_thp_sound(out, h->sound_samples, data, size, &samples));
    xd_time_in(was);
    if (!*error) return samples;
    memset(out, 0, (size_t)h->sound_samples * 2 * sizeof *out);
    return h->sound_samples;
}

void xd_movie_counts(unsigned *pictures, unsigned *loose_ends, unsigned *damaged)
{
    collect();
    *pictures = s_pictures;
    *loose_ends = s_loose;
    *damaged = s_damaged;
}
