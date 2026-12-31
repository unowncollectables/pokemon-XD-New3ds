/* The way the game's drawing commands go in.
 *
 * On the GameCube every store to 0xCC008000 goes through the write-gather pipe
 * into a ring of memory, the FIFO, that the graphics chip reads. The game makes
 * such a ring for each of its layers. Here the bytes go straight into the same
 * rings, in the console's byte order, and gx_fifo.cpp plays them.
 *
 * It includes next to nothing, because the game declares things like memcpy itself.
 * Plain C, so that the game's files, the graphics library's and ours can all use it. */
#ifndef XD_PIPE_H
#define XD_PIPE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct XdPipe {
    uint8_t* at;   /* the next byte goes here */
    uint8_t* stop; /* the end of the ring; the next one starts over */
} XdPipe;
extern XdPipe xd_pipe;

/* For values that would pass the ring's end. */
void xd_pipe_turn(const uint8_t* bytes, unsigned n);
/* What has been written so far may be read by the graphics chip's side now. */
void xd_pipe_sync(void);

static inline void xd_put8(uint8_t v) {
    if (__builtin_expect(xd_pipe.at != xd_pipe.stop, 1)) *xd_pipe.at++ = v;
    else xd_pipe_turn(&v, 1);
}
static inline void xd_put16(uint16_t v) {
    v = __builtin_bswap16(v);
    if (__builtin_expect(xd_pipe.stop - xd_pipe.at >= 2, 1)) {
        __builtin_memcpy(xd_pipe.at, &v, 2);
        xd_pipe.at += 2;
    } else xd_pipe_turn((const uint8_t*)&v, 2);
}
static inline void xd_put32(uint32_t v) {
    v = __builtin_bswap32(v);
    if (__builtin_expect(xd_pipe.stop - xd_pipe.at >= 4, 1)) {
        __builtin_memcpy(xd_pipe.at, &v, 4);
        xd_pipe.at += 4;
    } else xd_pipe_turn((const uint8_t*)&v, 4);
}
static inline void xd_putf(float f) {
    uint32_t v;
    __builtin_memcpy(&v, &f, 4);
    xd_put32(v);
}

/* The port's own command, for what the GameCube's commands have no words for.
 * The number is one that the console's chip does not know. 14 bytes in all. */
#define XD_PORT_COMMAND 0xF1
enum {
    XD_PORT_ARRAY = 0, /* an array whose numbers the game's code wrote: slot << 8 | stride, address */
    XD_PORT_MOVIE = 1  /* a movie's picture: number of the note that xd_movie_gpu.cpp keeps */
};
static inline void xd_put_port(uint8_t kind, uint32_t a, uint32_t b, uint32_t c) {
    xd_put8(XD_PORT_COMMAND);
    xd_put8(kind);
    xd_put32(a);
    xd_put32(b);
    xd_put32(c);
}
#ifdef __cplusplus
}
#endif
#endif
