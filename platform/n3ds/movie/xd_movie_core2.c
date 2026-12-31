/* The movie's thread on the New 3DS's extra core, which the sound mixer and the disc reader
 * use as well. They get the core first: they have little to do, and it cannot wait.
 *
 * Checked against libctru's headers; never run on a 3DS. */
#include "xd_movie.h"

#include <3ds.h>

enum { CORE = 2, STACK = 16 * 1024, PRIORITY = 0x3A };

static LightEvent s_go, s_done;
static void (*s_run)(void);

static void thread(void *unused)
{
    (void)unused;
    for (;;) { /* it lives as long as the program */
        LightEvent_Wait(&s_go);
        s_run();
        LightEvent_Signal(&s_done);
    }
}

static void start(void (*run)(void))
{
    s_run = run;
    LightEvent_Signal(&s_go);
}
static void wait(void) { LightEvent_Wait(&s_done); }

int xd_movie_use_core2(void)
{
    static const XdMovieWorker worker = {start, wait};
    static int made;
    if (!made) {
        LightEvent_Init(&s_go, RESET_ONESHOT);
        LightEvent_Init(&s_done, RESET_ONESHOT);
        if (!threadCreate(thread, NULL, STACK, PRIORITY, CORE, true)) return 1;
        made = 1;
    }
    xd_movie_set_worker(&worker);
    return 0;
}
