/* A small DSP-ADPCM encoder so that the tests can make their own sound. Not a good encoder:
 * it derives a few predictor pairs from the signal and tries every header for each frame. */
#ifndef ADPCM_ENCODE_H
#define ADPCM_ENCODE_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "xd_adpcm.h"

/* Best c1, c2 (least squares) for one stretch of signal, in 1/2048ths. */
static void enc_pair(const int16_t *x, uint32_t n, int16_t *c1, int16_t *c2)
{
    double r00 = 1, r01 = 0, r11 = 1, p0 = 0, p1 = 0, d; uint32_t i;
    for (i = 2; i < n; i++) {
        double a = x[i - 1], b = x[i - 2], y = x[i];
        r00 += a * a; r01 += a * b; r11 += b * b; p0 += a * y; p1 += b * y;
    }
    d = r00 * r11 - r01 * r01;
    if (d < 1e-6 * r00 * r11 + 1) { *c1 = (int16_t)lrint(2048 * p0 / r00); *c2 = 0; return; }
    { double a = (p0 * r11 - p1 * r01) / d, b = (p1 * r00 - p0 * r01) / d;
      if (a > 3.9) a = 3.9;
      if (a < -3.9) a = -3.9;
      if (b > 1.9) b = 1.9;
      if (b < -1.9) b = -1.9;
      *c1 = (int16_t)lrint(a * 2048); *c2 = (int16_t)lrint(b * 2048); }
}

/* out: xd_adpcm_bytes(n) bytes. */
static void enc_adpcm(const int16_t *x, uint32_t n, uint8_t *out, XdAdpcmCoefs *co)
{
    uint32_t f, frames = (n + 13) / 14; int k, h1 = 0, h2 = 0;
    memset(co, 0, sizeof *co);
    for (k = 1; k < 8; k++) { uint32_t len = n / 7; if (len < 32) len = n; enc_pair(x + (len == n ? 0 : (uint32_t)(k - 1) * len), len, &co->c[k][0], &co->c[k][1]); }
    for (f = 0; f < frames; f++) {
        double best = 1e300; int bh1 = 0, bh2 = 0; uint8_t bf[8] = { 0 };
        int sc;
        for (k = 0; k < 8; k++) for (sc = 0; sc <= 12; sc++) {
            int a = h1, b = h2, i; double err = 0; uint8_t fr[8] = { 0 };
            fr[0] = (uint8_t)(k << 4 | sc);
            for (i = 0; i < 14 && err < best; i++) {
                uint32_t at = f * 14 + (uint32_t)i; int want = at < n ? x[at] : 0, pred = co->c[k][0] * a + co->c[k][1] * b, q, v;
                q = (int)lrint((want * 2048.0 - pred - 1024 + 1024) / (double)(2048 << sc));
                if (q > 7) q = 7;
                if (q < -8) q = -8;
                v = (int)(((int64_t)q * (2048 << sc) + 1024 + pred) >> 11);
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                fr[1 + i / 2] |= (uint8_t)((i & 1) ? (q & 15) : (q & 15) << 4);
                err += (double)(v - want) * (v - want); b = a; a = v;
            }
            if (i == 14 && err < best) { best = err; bh1 = a; bh2 = b; memcpy(bf, fr, 8); }
        }
        memcpy(out + 8 * f, bf, 8); h1 = bh1; h2 = bh2;
    }
}
#endif
