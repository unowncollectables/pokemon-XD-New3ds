/* Makes the group that made_group.h describes. Everything is in the console's byte order. */
#include "made_group.h"
#include "adpcm_encode.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; return p + 2; }
static uint8_t *w32(uint8_t *p, unsigned v) { return w16(w16(p, v >> 16), v); }

uint8_t *made_project, *made_pool, *made_sdir, *made_samples;

static uint8_t *step(uint8_t *p, unsigned a, unsigned b) { return w32(w32(p, a), b); }

void make_group(void)
{
    uint8_t *p, *q, *x;
    static int16_t a[SHORT], b[LONG];
    XdAdpcmCoefs ca, cb;
    XdAdpcmState st = { 0, 0 };
    int i;
    for (i = 0; i < SHORT; i++) a[i] = (int16_t)(12000 * sin(2 * M_PI * HZ_SHORT * i / 32000.0) * (i < SHORT - 800 ? 1 : (SHORT - i) / 800.0));
    for (i = 0; i < LONG; i++) b[i] = (int16_t)(8000 * sin(2 * M_PI * HZ_LONG * i / 16000.0));
    made_samples = malloc(SAMPLES_SIZE + 31);
    made_samples += -(uintptr_t)made_samples & 31;
    enc_adpcm(a, SHORT, made_samples, &ca);
    enc_adpcm(b, LONG, made_samples + 0x1000, &cb);
    { int16_t t[LONG]; xd_adpcm_decode(t, made_samples + 0x1000, 0, LONG_LOOP, &cb, &st); }

    /* directory: two samples, an end mark, then what the decoder needs */
    p = made_sdir = malloc(TABLE_SIZE);
    memset(p, 0, TABLE_SIZE);
#define ENTRY(id, off, rate, len, loop, looplen, extra) \
    p = w32(w32(w32(w32(w32(w32(w32(w16(w16(p, id), 0), off), 0), 60u << 24 | (rate)), len), loop), looplen), extra)
    ENTRY(1, 0, 32000, SHORT, 0, 0, 0x80);
    ENTRY(2, 0x1000, 16000, LONG, LONG_LOOP, LONG - LONG_LOOP, 0xC0);
    w16(p, 0xFFFF);
    for (q = made_sdir + 0x80, i = 0; i < 2; i++, q = made_sdir + 0xC0) {
        const XdAdpcmCoefs *c = i ? &cb : &ca;
        const uint8_t *d = made_samples + (i ? 0x1000 : 0);
        int k;
        x = w16(q, 8);
        *x++ = d[0];
        *x++ = i ? d[LONG_LOOP / 14 * 8] : d[0];
        x = w16(x, i ? (uint16_t)st.h2 : 0);
        x = w16(x, i ? (uint16_t)st.h1 : 0);
        for (k = 0; k < 8; k++) x = w16(w16(x, (uint16_t)c->c[k][0]), (uint16_t)c->c[k][1]);
    }

    /* two programs: play a sample and wait for its end; play one and wait for the key to go up */
    p = made_pool = malloc(TABLE_SIZE);
    memset(p, 0, TABLE_SIZE);
    w32(w32(w32(w32(p, 0x10), 0x100), 0x100), 0x100);
    w32(made_pool + 0x100, 0xFFFFFFFF);
    p = made_pool + 0x10;
    for (i = 0; i < 2; i++) {
        w16(w16(w32(p, 0x40), (unsigned)(i + 1)), 0);
        q = step(p + 8, 0x10 | (unsigned)(i + 1) << 8, 0);
        q = step(q, 4 | (i ? 0x01u << 8 : 0x01u << 24), 0xFFFF0100);
        if (i) q = step(q, 0x12, 0); /* let the sound go too, or the loop plays on for ever */
        step(q, 0, 0);
        p += 0x40;
    }
    w32(p, 0xFFFFFFFF);

    /* project: one group of effects */
    p = made_project = malloc(TABLE_SIZE);
    memset(p, 0, TABLE_SIZE);
    w32(w32(w32(w32(w32(w32(w16(w16(w32(p, 0x80), 7), 1), 0x40), 0x50), 0x60), 0x60), 0x60), 0x64);
    w16(w16(w16(p + 0x40, 1), 2), 0xFFFF);
    w16(w16(w16(p + 0x50, 1), 2), 0xFFFF);
    w16(p + 0x60, 0xFFFF);
    q = w16(w16(p + 0x64, 2), 0);
    for (i = 0; i < 2; i++) {
        q = w16(w16(q, (unsigned)(100 + i)), (unsigned)(i + 1));
        *q++ = 64; *q++ = 100; *q++ = 127; *q++ = 64; *q++ = 60; *q++ = 31;
    }
    w32(p + 0x80, 0xFFFFFFFF);
}
