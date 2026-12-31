/*
 * The GameCube's THP movies: a header, then one block a frame with a picture and, if the
 * movie has sound, one sound block for each language track.
 *
 * A picture is a baseline JPEG with a colour sample for every 2 by 2 pixels, whose
 * compressed part is not escaped: a byte 0xFF there is just a byte. A sound block is
 * DSP-ADPCM with its own coefficients.
 *
 * Nothing here trusts the file. Every read is checked against the size the caller gives,
 * every write against the size of the movie, and a file that breaks a rule gives an error.
 */
#ifndef XD_THP_H
#define XD_THP_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum {
    XD_THP_OK = 0,
    XD_THP_SHORT,       /* the data ends too early */
    XD_THP_SYNTAX,      /* not a THP or JPEG structure */
    XD_THP_UNSUPPORTED, /* a kind of JPEG that THP movies do not use */
    XD_THP_SIZE,        /* sizes that do not fit the movie's header */
    XD_THP_TABLE,       /* a decoding table that is missing or impossible */
    XD_THP_CODE,        /* compressed data with a code no table has */
    XD_THP_SOUND,       /* an impossible sound block */
    XD_THP_VERSION,     /* a THP, but not version 1.1, the only one XD plays */
    XD_THP_ERRORS
};
const char *xd_thp_error_text(int error);

/* ---- the file ---- */

/* The first 0x60 bytes of a version 1.1 file, numbers in the machine's own order. The game
 * keeps the same layout at the front of its movie player. */
typedef struct {
    char     magic[4];              /* "THP" and a zero */
    uint32_t version;               /* 0x11000 */
    uint32_t frame_bytes;           /* room for the largest frame block */
    uint32_t sound_samples;         /* most samples in one sound block */
    float    rate;                  /* frames a second */
    uint32_t frames;
    uint32_t first_bytes;           /* size of the first frame block */
    uint32_t data_bytes;            /* all frame blocks together */
    uint32_t parts_at, offsets_at, data_at, last_at; /* places in the file; offsets_at may be 0 */
    uint32_t parts;                 /* parts in every frame */
    uint8_t  part[16];              /* 0 = picture, 1 = sound */
    uint32_t width, height, field;  /* field: 0 = whole pictures, 1 or 2 = one TV field first */
    uint32_t channels, frequency, samples, tracks;
} XdThpHeader;
enum { XD_THP_HEADER_BYTES = 0x60, XD_THP_VERSION_11 = 0x11000, XD_THP_MAX_WIDTH = 672, XD_THP_MAX_HEIGHT = 576 };

int xd_thp_header_read(XdThpHeader *h, const uint8_t *file, size_t size);
/* Everything the game sizes its buffers and loops by. *why says what is wrong with it. */
int xd_thp_header_check(const XdThpHeader *h, const char **why);
int xd_thp_has_sound(const XdThpHeader *h);

typedef struct {
    uint32_t       next_bytes;      /* size of the frame block after this one */
    const uint8_t *picture;
    uint32_t       picture_bytes;
    const uint8_t *sound;           /* track 0; the others follow, sound_bytes apart */
    uint32_t       sound_bytes;     /* 0 without sound */
} XdThpFrame;
/* h must have passed the check. last: no frame follows, so the size of the next is ignored. */
int xd_thp_frame_read(const XdThpHeader *h, const uint8_t *block, size_t size, int last, XdThpFrame *out);

/* ---- pictures ---- */

typedef enum {
    XD_THP_LINES, /* rows of width bytes, what the 3DS's colour converter reads */
    XD_THP_TILES  /* the GameCube's I8 texture layout: tiles of 8 by 4, which its GPU read */
} XdThpLayout;

enum { XD_THP_LOOK_BITS = 9 };
typedef struct {
    uint32_t look[1 << XD_THP_LOOK_BITS]; /* see xd_thp_picture.c */
    uint64_t top[17];                     /* where the codes of each length end, left-aligned in 32 bits */
    int32_t  base[17];                    /* symbol number minus code, for each length */
    uint8_t  symbol[256];
    int      valid;
} XdThpCodes;

/* A picture takes the last MCU's worth of bytes from a padded copy, so that the inner loop
 * needs no checks. No MCU can use more than this. */
enum { XD_THP_MCU_BYTES = 1600 };

typedef struct {
    XdThpCodes codes[2][2];         /* [0 = DC, 1 = AC][table] */
    uint16_t   quant[4][64];        /* in file order */
    uint8_t    quant_valid;
    uint8_t    tail[2 * XD_THP_MCU_BYTES + 8];
    int        nearest;             /* 0: round down like the console. 1: to nearest, like PC decoders */
    int        loose_end;           /* after a picture: it was not followed by an end mark. The
                                     * console never looks, so this is no error, only a hint
                                     * that the data may be damaged. */
} XdThpDecoder;

void xd_thp_decoder_init(XdThpDecoder *d);
/* Decodes one picture of width by height pixels, both multiples of 16. plane[0] gets width *
 * height bytes, plane[1] and plane[2] a quarter of that. After an error the planes may hold
 * part of a picture. */
int xd_thp_picture(XdThpDecoder *d, const uint8_t *data, size_t size, unsigned width, unsigned height,
                   uint8_t *const plane[3], XdThpLayout layout);

/* ---- sound ---- */

/* Decodes one sound block to pairs of samples in the machine's own byte order: the second
 * channel, then the first, which is the order the game's player takes them apart in. Mono is
 * written to both. out needs room for room pairs. *samples gets the number written. */
int xd_thp_sound(int16_t *out, uint32_t room, const uint8_t *data, size_t size, uint32_t *samples);

#ifdef __cplusplus
}
#endif
#endif
