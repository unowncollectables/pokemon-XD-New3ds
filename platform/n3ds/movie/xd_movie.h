/* What the game's movie player calls. tools/fix_movies.py puts these calls into a builder's
 * local copy of GSmovie.cpp and movieStream.cpp, because the original calls do not say how
 * large anything is, and then a damaged movie could write past the game's buffers.
 *
 * player is the game's player, which begins with the movie's header. Plain int and unsigned,
 * because on devkitARM the game's u32 is not uint32_t.
 *
 * Nonzero errors are the XD_THP_ ones. The game ends the movie on any of them. */
#ifndef XD_MOVIE_H
#define XD_MOVIE_H
#ifdef __cplusplus
extern "C" {
#endif

/* The header has just been read: may the game set its buffers up by it? */
int xd_movie_header_ok(const void *player);
/* A frame block is complete. last: it is the final one of a movie that does not repeat. */
int xd_movie_frame_ok(const void *player, const unsigned char *block, unsigned size, int last);
/* Decode a picture and get it ready for the screen. y, u and v are the game's three planes.
 * With a second thread at work this returns at once: the planes only give the picture its name,
 * and damage is reported by the call for the movie's next picture. A movie's first and
 * last pictures are always finished here. */
int xd_movie_picture(const void *player, const unsigned char *data, unsigned size,
                     unsigned char *y, unsigned char *u, unsigned char *v);
/* Decode one track's sound block. Returns the number of sample pairs. With *error set they are
 * silence, so that the game has something to hold until it has ended the movie. */
unsigned xd_movie_sound(const void *player, short *out, const unsigned char *data, unsigned size, int *error);

/* ---- a second core ---- */

/* start runs run() on another thread; wait returns when it has ended. One at a time. */
typedef struct {
    void (*start)(void (*run)(void));
    void (*wait)(void);
} XdMovieWorker;
/* NULL, as at the start: everything on the game's thread. Not during a movie. */
void xd_movie_set_worker(const XdMovieWorker *w);
/* A thread on the New 3DS's extra core. Returns nonzero, and changes nothing, without one. */
int xd_movie_use_core2(void);

/* The picture under this brightness plane, waited for if need be; NULL if it was damaged. */
struct XdMovieTexture;
const struct XdMovieTexture *xd_movie_finished(const unsigned char *y);

/* For a report: pictures decoded, how many of them had no end mark where one belongs, and how
 * often damage was found (in frames, pictures or sound). */
void xd_movie_counts(unsigned *pictures, unsigned *loose_ends, unsigned *damaged);

#ifdef __cplusplus
}
#endif
#endif
