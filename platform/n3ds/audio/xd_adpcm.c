#include "xd_adpcm.h"
#include "xd_bytes.h"

#include <string.h>

void xd_adpcm_decode(int16_t *out, const uint8_t *data, uint32_t first, uint32_t n,
                     const XdAdpcmCoefs *coefs, XdAdpcmState *st)
{
    const uint8_t *frame = data + first / 14 * 8;
    unsigned in = first % 14;
    int h1 = st->h1, h2 = st->h2;

    while (n) {
        const unsigned ps = frame[0];
        const int c1 = coefs->c[(ps >> 4) & 7][0], c2 = coefs->c[(ps >> 4) & 7][1];
        const unsigned up = (ps & 15) + 11; /* scale and the 11 fraction bits together */
        /* The chip adds in 40 bits. With |c1| + |c2| below 1.5 * 32768 the sum fits 32, which
         * is true of any sensible file; anything else takes the wide path. */
        const int narrow = (c1 < 0 ? -c1 : c1) + (c2 < 0 ? -c2 : c2) < 49000;
        unsigned take = 14 - in, i;
        if (take > n) take = n;
        if (narrow) {
            /* The path every sound takes, so it is kept to one plain loop. */
            const uint8_t *p = frame + 1 + (in >> 1);
            int shift = in & 1 ? 28 : 24;
            for (i = take; i; i--) {
                /* the nibble moved to the top of a word, then back down with its sign */
                const int32_t nib = (int32_t)((uint32_t)*p << shift) >> 28;
                int32_t v = (int32_t)(nib * (1 << up) + 1024 + c1 * h1 + c2 * h2) >> 11;
                p += shift >> 2 & 1;
                shift ^= 4;
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                h2 = h1;
                h1 = v;
                *out++ = (int16_t)v;
            }
        } else {
            for (i = in; i < in + take; i++) {
                const uint32_t byte = frame[1 + (i >> 1)];
                const int32_t nib = (int32_t)((i & 1) ? byte << 28 : (byte & 0xF0u) << 24) >> 28;
                const int64_t w = ((int64_t)nib * (1 << up) + 1024 + (int64_t)c1 * h1 + (int64_t)c2 * h2) >> 11;
                const int32_t v = w > 32767 ? 32767 : w < -32768 ? -32768 : (int32_t)w;
                h2 = h1;
                h1 = v;
                *out++ = (int16_t)v;
            }
        }
        n -= take;
        in = 0;
        frame += 8;
    }
    st->h1 = (int16_t)h1;
    st->h2 = (int16_t)h2;
}

unsigned xd_adpcm_tail_frame(uint8_t dst[8], const uint8_t src[8], unsigned skip)
{
    unsigned i;
    uint8_t t[8];
    memset(t, 0, sizeof t);
    t[0] = src[0];
    skip %= 14;
    for (i = skip; i < 14; i++) {
        unsigned nib = (i & 1) ? src[1 + i / 2] & 15u : src[1 + i / 2] >> 4;
        unsigned j = i - skip;
        t[1 + j / 2] |= (uint8_t)((j & 1) ? nib : nib << 4);
    }
    memcpy(dst, t, 8);
    return 14 - skip;
}


/* 46 bytes: 16 coefficients, gain, then header byte and two past outputs for the start and
 * again for the loop point. */
static void parse_channel(const uint8_t *p, XdAdpcmChannel *c)
{
    int i;
    for (i = 0; i < 8; i++) {
        c->coefs.c[i][0] = (int16_t)xd_be16(p + 4 * i);
        c->coefs.c[i][1] = (int16_t)xd_be16(p + 4 * i + 2);
    }
    c->start_ps = (uint8_t)xd_be16(p + 0x22);
    c->start.h1 = (int16_t)xd_be16(p + 0x24);
    c->start.h2 = (int16_t)xd_be16(p + 0x26);
    c->loop_ps = (uint8_t)xd_be16(p + 0x28);
    c->loop.h1 = (int16_t)xd_be16(p + 0x2A);
    c->loop.h2 = (int16_t)xd_be16(p + 0x2C);
}

int xd_adpcm_parse_dsp(const uint8_t *h, size_t size, XdAdpcmInfo *out)
{
    uint32_t nibbles;
    if (size < 0x60) return -1;                      /* too short to be a header */
    memset(out, 0, sizeof *out);
    out->samples = xd_be32(h + 0x00);
    nibbles = xd_be32(h + 0x04);
    out->rate = xd_be32(h + 0x08);
    out->looped = xd_be16(h + 0x0C) != 0;
    if (xd_be16(h + 0x0E) != 0) return -2;              /* not ADPCM */
    if (out->samples == 0 || out->rate == 0 || out->rate > 192000) return -3;
    if (nibbles < xd_adpcm_sample_to_nibble(out->samples - 1)) return -4; /* data shorter than the length says */
    out->channels = 1;
    parse_channel(h + 0x1C, &out->ch[0]);
    if (out->looped) {
        out->loop_start = xd_adpcm_nibble_to_sample(xd_be32(h + 0x10));
        out->loop_end = xd_adpcm_nibble_to_sample(xd_be32(h + 0x14)) + 1; /* stored end is the last one played */
        if (out->loop_end > out->samples) out->loop_end = out->samples;
        if (out->loop_start >= out->loop_end) return -5;
    }
    return 0;
}

int xd_adpcm_parse_game_stream(const uint8_t *h, size_t size, XdAdpcmInfo *out)
{
    uint32_t ls, le;
    if (size < 0xAE) return -1;
    memset(out, 0, sizeof *out);
    out->rate = xd_be32(h + 0x08);
    out->looped = xd_be32(h + 0x1C) == 1;
    ls = xd_be32(h + 0x20);                             /* nibble addresses */
    le = xd_be32(h + 0x24);
    out->samples = xd_be32(h + 0x28) / 8 * 7;           /* the game takes 7/8 of the nibble count */
    out->channels = 2;
    out->interleave = 0x8000;
    if (out->rate == 0 || out->rate > 192000 || out->samples == 0) return -3;
    parse_channel(h + 0x40, &out->ch[0]);
    parse_channel(h + 0x80, &out->ch[1]);
    if (out->looped) {
        /* The game plays on to the end of the 0x8000-byte block that holds the loop end, and
         * comes back to the front of the frame that holds the loop start. */
        if (ls < 2) return -5;
        out->loop_start = (ls - 2) / 16 * 14;
        out->loop_end = (le + 0xFFFF) / 0x10000 * 0xE000;
        if (out->loop_start >= out->loop_end) return -5;
        if (out->samples < out->loop_end) out->samples = out->loop_end;
    }
    return 0;
}
