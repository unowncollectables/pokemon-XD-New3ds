/*
 * Streamed DSP-ADPCM music from a file: a few slots of memory a channel, refilled as the
 * chip plays them, with sample-exact looping.
 *
 * This is the port's own player, for menus, tests and anything that wants a track without
 * the game's sound library. The game's own music goes through its stream code and arrives
 * at xd_voice.h as ring voices.
 *
 * Nothing here blocks or allocates. The caller supplies the memory and a read function.
 */
#ifndef XD_MUSIC_H
#define XD_MUSIC_H
#include "xd_wave.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { XD_MUSIC_SLOTS = 4 };

/* Starts reading size bytes at offset into dst. When the data is there, or the read failed,
 * call xd_music_read_done(m, ticket, ok) from any one thread at a time that also excludes
 * xd_music_update. It may be called before this function returns. */
typedef void (*XdReadFn)(void *user, void *dst, uint32_t offset, uint32_t size, uint32_t ticket);

typedef struct {
    uint8_t  *mem[2];          /* slot memory a channel, handed to the chip as is */
    uint32_t  first, samples;  /* what the slot covers */
    uint32_t  tail_samples;    /* of those, played from the rebuilt frame */
    int       after_loop;      /* first slot after jumping back */
    uint8_t   tail[2][8];
    uint8_t   ps[2];
    int       state;           /* XD_SLOT_* */
    int       reads_left;
    int       pieces;          /* pieces given to the player and not finished */
} XdMusicSlot;
enum { XD_SLOT_FREE, XD_SLOT_READING, XD_SLOT_READY, XD_SLOT_QUEUED };

typedef struct {
    XdAdpcmInfo info;
    XdReadFn    read;
    void       *user;
    uint32_t    data_offset;   /* where sample data starts in the file */
    uint32_t    slot_samples;  /* a multiple of 14 */
    XdMusicSlot slot[XD_MUSIC_SLOTS];
    unsigned    fill, play;    /* next slot to read into, next one to queue */
    uint32_t    next;          /* next sample to read */
    int         back;          /* the next slot starts at the loop point */
    int         started, ended, failed;
    uint32_t    loops;         /* times the reader has jumped back */
} XdMusic;

/* The part of the player that knows the chip. Pieces of all channels of one call must
 * start together. */
typedef struct {
    void *user;
    /* queue pieces[c] on music channel c; done is reported with xd_music_piece_done(slot) */
    void (*queue)(void *user, const XdPiece *pieces, int channels, int slot);
} XdMusicOut;

/* Bytes needed for slot memory: slots * channels * this. */
static inline uint32_t xd_music_slot_bytes(uint32_t slot_samples) { return xd_adpcm_bytes(slot_samples); }

/* mem: XD_MUSIC_SLOTS * channels * slot bytes. slot_samples must be a multiple of 14 and at
 * least 14. For interleaved files it must also divide a block evenly. Returns 0, or -1 for
 * arguments that cannot work. */
int xd_music_open(XdMusic *m, const XdAdpcmInfo *info, uint32_t data_offset, uint32_t slot_samples,
                  uint8_t *mem, XdReadFn read, void *user);
/* Starts reads for free slots and queues ready ones. Call it once a sound frame. */
void xd_music_update(XdMusic *m, const XdMusicOut *out);
void xd_music_read_done(XdMusic *m, uint32_t ticket, int ok);
void xd_music_piece_done(XdMusic *m, int slot);
/* 1 once everything has been played, or after a read failed. */
int xd_music_finished(const XdMusic *m);

#ifdef __cplusplus
}
#endif
#endif
