#include "make_movie.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- bytes ---- */
void bytes_put(MovieBytes *b, const void *p, size_t n)
{
    if (b->n + n > b->room) {
        b->room = (b->n + n) * 2 + 64;
        b->p = realloc(b->p, b->room);
        if (!b->p) abort();
    }
    if (n) memcpy(b->p + b->n, p, n);
    b->n += n;
}
void bytes_u8(MovieBytes *b, unsigned v) { uint8_t c = (uint8_t)v; bytes_put(b, &c, 1); }
void bytes_u16(MovieBytes *b, unsigned v) { bytes_u8(b, v >> 8), bytes_u8(b, v & 255); }
void bytes_u32(MovieBytes *b, uint32_t v) { bytes_u16(b, v >> 16), bytes_u16(b, v & 0xFFFF); }
void bytes_free(MovieBytes *b) { free(b->p); memset(b, 0, sizeof *b); }
static void set_u32(MovieBytes *b, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b->p[at + (size_t)i] = (uint8_t)(v >> (24 - 8 * i)); }

/* ---- codes, made to measure ---- */
typedef struct {
    long    seen[256];
    uint8_t count[17], order[256];
    int     total;
    uint16_t code[256];
    uint8_t  length[256];
} Table;

/* Huffman's method, then lengths over 16 are cut and paid for with the shortest that can be
 * made longer. One place more than needed is counted, so that no code is all ones. */
static void make_table(Table *t, int deep)
{
    int parent[513], depth[513], alive[257], n = 0, nodes, i, l;
    double weight[513];
    memset(t->count, 0, sizeof t->count);
    for (i = 0; i < 256; i++) if (t->seen[i]) weight[n] = deep ? pow((double)t->seen[i], 3) : (double)t->seen[i], n++;
    weight[n++] = 0;
    for (i = 0; i < n; i++) alive[i] = i;
    nodes = n;
    for (int left = n; left > 1; left--) {
        int a = 0, b;
        for (i = 1; i < left; i++) if (weight[alive[i]] < weight[alive[a]]) a = i;
        const int na = alive[a];
        alive[a] = alive[left - 1];
        for (b = 0, i = 1; i < left - 1; i++) if (weight[alive[i]] < weight[alive[b]]) b = i;
        weight[nodes] = weight[na] + weight[alive[b]];
        parent[na] = parent[alive[b]] = nodes;
        alive[b] = nodes++;
    }
    depth[nodes - 1] = 0;
    for (i = nodes - 2; i >= 0; i--) depth[i] = depth[parent[i]] + 1;
    int bits[600] = {0};
    for (i = 0; i < n; i++) bits[depth[i] ? depth[i] : 1]++;
    /* Kraft's sum in units of 2^-16 */
    long room = 0;
    for (l = 17; l < 600; l++) bits[16] += bits[l], bits[l] = 0;
    for (l = 1; l <= 16; l++) room += (long)bits[l] << (16 - l);
    while (room > 65536) {
        for (l = 15; !bits[l]; l--) {}
        bits[l]--, bits[l + 1]++;
        room -= 1L << (15 - l);
    }
    for (l = 16; !bits[l]; l--) {}
    bits[l]--; /* the spare place */
    for (l = 1; l <= 16; l++) t->count[l] = (uint8_t)bits[l];
    /* the most common symbols get the shortest codes */
    t->total = 0;
    for (i = 0; i < 256; i++) if (t->seen[i]) t->order[t->total++] = (uint8_t)i;
    for (i = 1; i < t->total; i++) {
        const uint8_t s = t->order[i];
        int j = i;
        for (; j && t->seen[t->order[j - 1]] < t->seen[s]; j--) t->order[j] = t->order[j - 1];
        t->order[j] = s;
    }
    unsigned code = 0;
    for (l = 1, i = 0; l <= 16; l++, code <<= 1)
        for (int k = 0; k < t->count[l]; k++, i++) t->code[t->order[i]] = (uint16_t)code++, t->length[t->order[i]] = (uint8_t)l;
}

/* ---- pictures ---- */
static int zigzag(int k) /* row * 8 + column */
{
    int d, i = 0;
    for (d = 0; d < 15; d++)
        for (int a = 0; a <= d; a++) {
            const int r = d & 1 ? a : d - a, c = d - r;
            if (r > 7 || c > 7) continue;
            if (i++ == k) return r * 8 + c;
        }
    return -1;
}
static double cosine[8][8];
static int file_order[64];
static void prepare(void)
{
    if (cosine[0][0] != 0) return;
    for (int k = 0; k < 64; k++) file_order[k] = zigzag(k);
    for (int x = 0; x < 8; x++)
        for (int u = 0; u < 8; u++) cosine[x][u] = (u ? 0.5 : sqrt(0.125)) * cos((2 * x + 1) * u * M_PI / 16);
}

typedef struct { MovieBytes *out; uint32_t hold; int n, escape; } Bits;
static void bits_put(Bits *b, unsigned v, int n)
{
    while (n--) {
        b->hold = b->hold << 1 | (v >> n & 1);
        if (++b->n == 8) {
            bytes_u8(b->out, b->hold & 255);
            if (b->escape && (b->hold & 255) == 255) bytes_u8(b->out, 0);
            b->n = 0;
        }
    }
}
static void bits_fill(Bits *b) { while (b->n) bits_put(b, 1, 1); }
static int size_of(int v) { int n = 0; for (v = abs(v); v; v >>= 1) n++; return n; }

/* One block's symbols, counted (b is NULL) or written. */
static void code_block(const int *q, int diff, Table *dc, Table *ac, Bits *b)
{
    int n = size_of(diff), run = 0, last = 63;
    if (b) bits_put(b, dc->code[n], dc->length[n]), bits_put(b, (unsigned)(diff < 0 ? diff + (1 << n) - 1 : diff), n);
    else dc->seen[n]++;
    while (last && !q[last]) last--;
    for (int k = 1; k <= last; k++) {
        if (!q[k]) { run++; continue; }
        for (; run > 15; run -= 16) { if (b) bits_put(b, ac->code[0xF0], ac->length[0xF0]); else ac->seen[0xF0]++; }
        n = size_of(q[k]);
        const int s = run << 4 | n;
        if (b) bits_put(b, ac->code[s], ac->length[s]), bits_put(b, (unsigned)(q[k] < 0 ? q[k] + (1 << n) - 1 : q[k]), n);
        else ac->seen[s]++;
        run = 0;
    }
    if (last < 63) { if (b) bits_put(b, ac->code[0], ac->length[0]); else ac->seen[0]++; }
}

void make_picture(MovieBytes *out, const uint8_t *const plane[3], int w, int h, const PictureOptions *o, Coefficients *kept)
{
    prepare();
    const int mcus = (w / 16) * (h / 16), blocks = mcus * 6;
    int (*q)[64] = malloc((size_t)blocks * sizeof *q), table[2][64];
    double (*c)[64] = malloc((size_t)blocks * sizeof *c);
    if (!q || !c) abort();
    for (int k = 0; k < 64; k++) {
        const int at = file_order[k], f = at / 8 + at % 8;
        for (int t = 0; t < 2; t++) {
            int s = o->step <= 1 ? 1 : (o->step * (8 + (3 + t) * f) + 8) / 16;
            table[t][k] = s < 1 ? 1 : s > 255 ? 255 : s;
        }
    }
    for (int b = 0; b < blocks; b++) {
        const int m = b / 6, i = b % 6, p = i < 4 ? 0 : i - 3, mx = m % (w / 16), my = m / (w / 16);
        const int stride = p ? w / 2 : w, bx = p ? mx * 8 : mx * 16 + (i & 1) * 8, by = p ? my * 8 : my * 16 + (i >> 1) * 8;
        double half[8][8], f[64];
        for (int y = 0; y < 8; y++)
            for (int u = 0; u < 8; u++) {
                half[y][u] = 0;
                for (int x = 0; x < 8; x++) half[y][u] += cosine[x][u] * (plane[p][(by + y) * stride + bx + x] - 128.0);
            }
        for (int v = 0; v < 8; v++)
            for (int u = 0; u < 8; u++) {
                f[v * 8 + u] = 0;
                for (int y = 0; y < 8; y++) f[v * 8 + u] += cosine[y][v] * half[y][u];
            }
        for (int k = 0; k < 64; k++) {
            const int s = table[p && !o->one_table][k];
            q[b][k] = (int)lrint(f[file_order[k]] / s);
            if (k && q[b][k] > 1023) q[b][k] = 1023;
            if (k && q[b][k] < -1023) q[b][k] = -1023;
            c[b][file_order[k]] = (double)q[b][k] * s;
        }
    }
    static Table dc[2], ac[2];
    memset(dc, 0, sizeof dc), memset(ac, 0, sizeof ac);
    Bits bits = {out, 0, 0, o->as_jpeg};
    for (int pass = 0; pass < 2; pass++) {
        int past[3] = {0, 0, 0};
        if (pass) {
            for (int t = 0; t < 2; t++) {
                if (o->one_table && t) break;
                make_table(&dc[t], o->deep_codes), make_table(&ac[t], o->deep_codes);
            }
            bytes_u16(out, 0xFFD8);
            if (o->extra_marks) {
                bytes_u16(out, 0xFFE0), bytes_u16(out, 7), bytes_put(out, "test", 5);
                bytes_u16(out, 0xFFFE), bytes_u16(out, 5), bytes_put(out, "\xFF\xDA!", 3);
            }
            for (int t = 0; t < (o->one_table ? 1 : 2); t++) {
                bytes_u16(out, 0xFFDB), bytes_u16(out, 67), bytes_u8(out, (unsigned)t);
                for (int k = 0; k < 64; k++) bytes_u8(out, (unsigned)table[t][k]);
            }
            bytes_u16(out, 0xFFC0), bytes_u16(out, 17), bytes_u8(out, 8), bytes_u16(out, (unsigned)h), bytes_u16(out, (unsigned)w), bytes_u8(out, 3);
            for (unsigned p = 0; p < 3; p++) bytes_u8(out, p + 1), bytes_u8(out, p ? 0x11 : 0x22), bytes_u8(out, p && !o->one_table);
            for (int t = 0; t < (o->one_table ? 1 : 2); t++)
                for (int k = 0; k < 2; k++) {
                    const Table *x = k ? &ac[t] : &dc[t];
                    bytes_u16(out, 0xFFC4), bytes_u16(out, 19 + (unsigned)x->total), bytes_u8(out, (unsigned)(k << 4 | t));
                    bytes_put(out, x->count + 1, 16), bytes_put(out, x->order, (size_t)x->total);
                }
            if (o->restart) bytes_u16(out, 0xFFDD), bytes_u16(out, 4), bytes_u16(out, (unsigned)o->restart);
            bytes_u16(out, 0xFFDA), bytes_u16(out, 12), bytes_u8(out, 3);
            for (unsigned p = 0; p < 3; p++) bytes_u8(out, p + 1), bytes_u8(out, p && !o->one_table ? 0x11 : 0);
            bytes_u8(out, 0), bytes_u8(out, 63), bytes_u8(out, 0);
        }
        for (int m = 0; m < mcus; m++) {
            if (o->restart && m && m % o->restart == 0) {
                past[0] = past[1] = past[2] = 0;
                if (pass) {
                    bits_fill(&bits);
                    if (o->as_jpeg) bytes_u16(out, 0xFFD0 + (unsigned)((m / o->restart - 1) & 7));
                }
            }
            for (int i = 0; i < 6; i++) {
                const int p = i < 4 ? 0 : i - 3, t = p && !o->one_table, *x = q[m * 6 + i];
                code_block(x, x[0] - past[p], &dc[t], &ac[t], pass ? &bits : NULL);
                past[p] = x[0];
            }
        }
    }
    bits_fill(&bits);
    if (!o->no_end) bytes_u16(out, 0xFFD9);
    if (kept) kept->c = c, kept->n = blocks;
    else free(c);
    free(q);
}

/* ---- sound ---- */
static const int16_t predictor[8][2] = {{0, 0}, {2048, 0}, {3500, -1500}, {3900, -1950}, {3000, -1000}, {4000, -2040}, {1024, 512}, {-1500, 300}};

static long expand(int nibble, int scale, const int16_t *c, int h1, int h2)
{
    long v = ((long)nibble * (1L << scale) * 2048 + 1024 + (long)c[0] * h1 + (long)c[1] * h2) >> 11;
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

void make_sound(MovieBytes *out, const int16_t *in, int n, int channels, int16_t past[2][2])
{
    const size_t start = out->n;
    const int bytes = (n + 13) / 14 * 8;
    bytes_u32(out, channels == 2 ? (uint32_t)bytes : 0), bytes_u32(out, (uint32_t)n);
    for (int ch = 0; ch < 2; ch++) for (int i = 0; i < 16; i++) bytes_u16(out, (uint16_t)predictor[i / 2][i & 1]);
    for (int ch = 0; ch < 2; ch++) for (int i = 0; i < 2; i++) bytes_u16(out, (uint16_t)past[ch][i]);
    for (int ch = 0; ch < channels; ch++)
        for (int f = 0; f < n; f += 14) {
            uint8_t best[8] = {0};
            double least = -1;
            int16_t after[2] = {0, 0};
            for (int p = 0; p < 8; p++)
                for (int s = 0; s < 12; s++) {
                    int h1 = past[ch][0], h2 = past[ch][1];
                    uint8_t t[8] = {(uint8_t)(p << 4 | s)};
                    double wrong = 0;
                    for (int i = 0; i < 14; i++) {
                        const long want = f + i < n ? in[(f + i) * channels + ch] : 0;
                        const double exact = ((double)want * 2048 - (double)predictor[p][0] * h1 - (double)predictor[p][1] * h2) / 2048 / (1 << s);
                        int nib = exact > 7 ? 7 : exact < -8 ? -8 : (int)lrint(exact);
                        const long got = expand(nib, s, predictor[p], h1, h2);
                        if (f + i < n) wrong += (double)(got - want) * (double)(got - want);
                        h2 = h1, h1 = (int)got;
                        t[1 + i / 2] |= (uint8_t)((nib & 15) << (i & 1 ? 0 : 4));
                    }
                    if (least < 0 || wrong < least) least = wrong, memcpy(best, t, 8), after[0] = (int16_t)h1, after[1] = (int16_t)h2;
                }
            bytes_put(out, best, 8);
            past[ch][0] = after[0], past[ch][1] = after[1];
        }
    while ((out->n - start) % 32) bytes_u8(out, 0);
}

/* ---- the film ---- */
static uint8_t clip(double v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)lrint(v); }

void draw_frame(uint8_t *y, uint8_t *u, uint8_t *v, int w, int h, int f)
{
    uint32_t rnd = 12345u + (uint32_t)f;
    const double cx = w * (0.5 + 0.3 * sin(f * 0.2)), cy = h * (0.5 + 0.3 * cos(f * 0.13)), r = h * 0.2;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            double l = 40 + 150.0 * i / w + 20 * sin((i + 3 * f) * 0.05) * cos(j * 0.07);
            if ((i - cx) * (i - cx) + (j - cy) * (j - cy) < r * r) l = 230;             /* a ball */
            if (j > h * 3 / 4 && ((i / 3 + j / 5 + f) & 1)) l = 16;                        /* fine lines */
            if (i < w / 8 && j < h / 4) { rnd = rnd * 1103515245u + 12345u; l = rnd >> 24; } /* snow */
            y[j * w + i] = clip(l);
        }
    for (int j = 0; j < h / 2; j++)
        for (int i = 0; i < w / 2; i++) {
            const int ball = (2 * i - cx) * (2 * i - cx) + (2 * j - cy) * (2 * j - cy) < r * r;
            u[j * (w / 2) + i] = clip(ball ? 60 : 128 + 90 * sin(i * 0.03 + f * 0.1));
            v[j * (w / 2) + i] = clip(ball ? 220 : 128 + 90 * cos(j * 0.04 - f * 0.07));
        }
}

int16_t sound_at(int track, int channel, long i, int frequency)
{
    const double t = (double)i / frequency, hz = 220.0 * (1 + track) * (channel ? 1.5 : 1.0);
    return (int16_t)lrint(9000 * sin(2 * M_PI * hz * t) + 3000 * sin(2 * M_PI * hz * 5.01 * t));
}

void make_movie(MovieBytes *out, const MovieOptions *o, uint32_t *frame_at)
{
    const int parts = o->channels ? 2 : 1, w = o->width, h = o->height, n = o->frames;
    uint8_t *y = malloc((size_t)(w * h)), *u = malloc((size_t)(w * h / 4)), *v = malloc((size_t)(w * h / 4));
    size_t *at = malloc(((size_t)n + 1) * sizeof *at);
    int16_t (*past)[2][2] = calloc((size_t)(o->tracks ? o->tracks : 1), sizeof *past);
    if (!y || !u || !v || !at || !past) abort();
    const uint8_t *const plane[3] = {y, u, v};
    const size_t file = out->n;
    uint32_t most_bytes = 0, most_samples = 0;
    float rate = o->rate;
    uint32_t rate_bits;
    memcpy(&rate_bits, &rate, 4);

    bytes_put(out, "THP", 4), bytes_u32(out, 0x11000);
    bytes_u32(out, 0), bytes_u32(out, 0), bytes_u32(out, rate_bits), bytes_u32(out, (uint32_t)n);
    bytes_u32(out, 0), bytes_u32(out, 0), bytes_u32(out, 0x30), bytes_u32(out, 0), bytes_u32(out, 0x60), bytes_u32(out, 0);
    bytes_u32(out, (uint32_t)parts), bytes_u8(out, 0), bytes_u8(out, parts == 2 ? 1 : 0xFF);
    for (int i = 2; i < 16; i++) bytes_u8(out, 0xFF);
    bytes_u32(out, (uint32_t)w), bytes_u32(out, (uint32_t)h), bytes_u32(out, 0);
    bytes_u32(out, (uint32_t)o->channels), bytes_u32(out, (uint32_t)o->frequency), bytes_u32(out, 0), bytes_u32(out, (uint32_t)o->tracks);

    long sample = 0;
    for (int f = 0; f < n; f++) {
        at[f] = out->n;
        if (frame_at) frame_at[f] = (uint32_t)(out->n - file);
        for (int i = 0; i < 2 + parts; i++) bytes_u32(out, 0);
        draw_frame(y, u, v, w, h, f);
        const size_t pic = out->n;
        make_picture(out, plane, w, h, &o->picture, NULL);
        while (out->n % 4) bytes_u8(out, 0);
        set_u32(out, at[f] + 8, (uint32_t)(out->n - pic));
        if (parts == 2) {
            /* whole ADPCM frames, which is also all that ffmpeg takes */
            const long until = (long)((double)(f + 1) * o->frequency / o->rate) / 14 * 14;
            const int take = (int)(until - sample);
            int16_t *s = malloc((size_t)(take * o->channels) * sizeof *s);
            if (!s) abort();
            const size_t snd = out->n;
            for (int t = 0; t < o->tracks; t++) {
                for (int i = 0; i < take; i++) for (int c = 0; c < o->channels; c++) s[i * o->channels + c] = sound_at(t, c, sample + i, o->frequency);
                make_sound(out, s, take, o->channels, past[t]);
                if (!t) set_u32(out, at[f] + 12, (uint32_t)(out->n - snd));
            }
            free(s);
            sample = until;
            if ((uint32_t)take > most_samples) most_samples = (uint32_t)take;
        }
        while ((out->n - file) % 32) bytes_u8(out, 0);
        if (out->n - at[f] > most_bytes) most_bytes = (uint32_t)(out->n - at[f]);
    }
    at[n] = out->n;
    /* the size of the next block, round to the first again, and of the one before */
    for (int f = 0; f < n; f++) {
        const int next = (f + 1) % n, prev = (f + n - 1) % n;
        set_u32(out, at[f], (uint32_t)(at[next + 1] - at[next]));
        set_u32(out, at[f] + 4, (uint32_t)(at[prev + 1] - at[prev]));
    }
    set_u32(out, file + 0x08, most_bytes);
    set_u32(out, file + 0x0C, most_samples);
    set_u32(out, file + 0x18, (uint32_t)(at[1] - at[0]));
    set_u32(out, file + 0x1C, (uint32_t)(out->n - at[0]));
    set_u32(out, file + 0x2C, (uint32_t)(at[n - 1] - file));
    set_u32(out, file + 0x58, (uint32_t)sample);
    free(y), free(u), free(v), free(at), free(past);
}
