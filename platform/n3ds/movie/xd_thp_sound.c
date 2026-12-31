/* The sound block of a THP frame, big-endian: where the second channel starts (0 for mono),
 * the number of samples, 8 coefficient pairs for each channel, and each channel's two samples
 * from before the block. Then the ADPCM frames, first channel first. */
#include "xd_thp.h"

#include "xd_adpcm.h"
#include "xd_bytes.h"

enum { HEAD = 80, COEFS_AT = 8, PAST_AT = 72 };

static void channel(int16_t *out, const uint8_t *head, unsigned which, const uint8_t *data, uint32_t n)
{
    int16_t piece[16 * XD_ADPCM_FRAME_SAMPLES];
    const uint32_t most = sizeof piece / sizeof piece[0];
    XdAdpcmCoefs coefs;
    XdAdpcmState past;
    uint32_t done, i;
    for (i = 0; i < 16; i++) coefs.c[i / 2][i % 2] = (int16_t)xd_be16(head + COEFS_AT + 32 * which + 2 * i);
    past.h1 = (int16_t)xd_be16(head + PAST_AT + 4 * which);
    past.h2 = (int16_t)xd_be16(head + PAST_AT + 4 * which + 2);
    for (done = 0; done < n; done += most) {
        const uint32_t take = n - done < most ? n - done : most;
        xd_adpcm_decode(piece, data, done, take, &coefs, &past);
        for (i = 0; i < take; i++) out[2 * (done + i)] = piece[i];
    }
}

int xd_thp_sound(int16_t *out, uint32_t room, const uint8_t *data, size_t size, uint32_t *samples)
{
    uint32_t second, n, bytes, i;
    *samples = 0;
    if (size < HEAD) return XD_THP_SHORT;
    second = xd_be32(data);
    n = xd_be32(data + 4);
    /* A block without samples would leave the game's player waiting for ever. */
    if (n == 0 || n > room) return XD_THP_SOUND;
    /* the last frame may stop after the byte that holds the last sample */
    bytes = xd_adpcm_sample_to_nibble(n - 1) / 2 + 1;
    size -= HEAD;
    if (bytes > size) return XD_THP_SHORT;
    if (second && (second < bytes || second > size - bytes)) return XD_THP_SOUND;
    channel(out + 1, data, 0, data + HEAD, n);
    if (second) channel(out, data, 1, data + HEAD + second, n);
    else for (i = 0; i < n; i++) out[2 * i] = out[2 * i + 1];
    *samples = n;
    return XD_THP_OK;
}
