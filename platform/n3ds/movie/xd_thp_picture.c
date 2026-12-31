/*
 * Decodes one picture. Written for the ARM11, whose fastest multiply takes two pairs of
 * 16-bit numbers at once (SMLAD), in plain C that gives the same bits on a PC.
 *
 * Coefficients are kept by column, and inside a column in the order 0 4 2 6 1 3 5 7. That
 * puts next to each other the pairs that the transform multiplies together:
 *     (0,4) and (2,6) for its even half, (1,3) and (5,7) for its odd half.
 */
#include "xd_thp.h"

#include "xd_bytes.h"

#include <string.h>

#if defined(__ARM_FEATURE_SIMD32) && defined(__ARM_FEATURE_SAT)
#include <arm_acle.h>
#define pair_sum(a, b) __smuad((a), (b))                       /* a0 b0 + a1 b1 */
#define pair_sum_more(a, b, c) __smlad((a), (b), (c))          /* the same + c */
#define pair_difference(a, b) __smusd((a), (b))                /* a0 b0 - a1 b1 */
#define to_s16(v) __ssat((v), 16)
#define to_u8(v) __usat((v), 8)
#else
static inline int32_t low(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v & 0xFFFF); }
static inline int32_t high(int32_t v) { return (int16_t)(uint16_t)((uint32_t)v >> 16); }
static inline int32_t pair_sum(int32_t a, int32_t b) { return low(a) * low(b) + high(a) * high(b); }
static inline int32_t pair_sum_more(int32_t a, int32_t b, int32_t c) { return pair_sum(a, b) + c; }
static inline int32_t pair_difference(int32_t a, int32_t b) { return low(a) * low(b) - high(a) * high(b); }
static inline int32_t to_s16(int32_t v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }
static inline uint32_t to_u8(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v; }
#endif

/* ---- the transform ---- */

/* 2^14 / 2 * cos(k * pi / 16), and K0 = 2^14 / sqrt(8) */
enum { K0 = 5793, K1 = 8035, K2 = 7568, K3 = 6811, K5 = 4551, K6 = 3135, K7 = 1598 };
#define PAIR(first, second) ((int32_t)((uint32_t)(first) & 0xFFFF) | (int32_t)((uint32_t)(second) << 16))

typedef struct { int32_t e[4], o[4]; } Halves; /* output k is e + o, output 7 - k is e - o */

static inline int32_t pair_at(const int16_t *p)
{
    int32_t v;
    memcpy(&v, p, 4); /* little-endian on both machines: the first number is the low half */
    return v;
}

/* Eight numbers in at most 16 bits each: no sum here can pass 2^31. bias is added to all. */
static inline void transform(Halves *h, const int16_t *x, int32_t bias, int only_first_half)
{
    const int32_t x13 = pair_at(x + 4);
    int32_t a, b, c, d;
    if (only_first_half) { /* 4 to 7 are zero */
        a = b = x[0] * K0 + bias;
        c = x[2] * K2;
        d = x[2] * K6;
        h->o[0] = pair_sum(x13, PAIR(K1, K3));
        h->o[1] = pair_sum(x13, PAIR(K3, -K7));
        h->o[2] = pair_sum(x13, PAIR(K5, -K1));
        h->o[3] = pair_sum(x13, PAIR(K7, -K5));
    } else {
        const int32_t x04 = pair_at(x), x26 = pair_at(x + 2), x57 = pair_at(x + 6);
        a = pair_sum_more(x04, PAIR(K0, K0), bias);
        b = pair_difference(x04, PAIR(K0, K0)) + bias;
        c = pair_sum(x26, PAIR(K2, K6));
        d = pair_difference(x26, PAIR(K6, K2));
        h->o[0] = pair_sum_more(x57, PAIR(K5, K7), pair_sum(x13, PAIR(K1, K3)));
        h->o[1] = pair_sum_more(x57, PAIR(-K1, -K5), pair_sum(x13, PAIR(K3, -K7)));
        h->o[2] = pair_sum_more(x57, PAIR(K7, K3), pair_sum(x13, PAIR(K5, -K1)));
        h->o[3] = pair_sum_more(x57, PAIR(K3, -K1), pair_sum(x13, PAIR(K7, -K5)));
    }
    h->e[0] = a + c;
    h->e[3] = a - c;
    h->e[1] = b + d;
    h->e[2] = b - d;
}

/* Where each frequency lies inside a group of eight. */
static const uint8_t slot[8] = {0, 4, 2, 5, 1, 6, 3, 7};

typedef struct {
    int16_t  c[64];   /* [column][slot] */
    uint32_t columns; /* bit u: column u holds something */
    int      last;    /* place in file order of the last coefficient that is not zero */
} Block;

/* Where a block's 8 rows go: rows 0-3 from upper, rows 4-7 from lower, step apart. */
typedef struct { uint8_t *upper, *lower; size_t step; } Place;

static inline void put4(uint8_t *to, uint32_t v) { memcpy(to, &v, 4); }

static void put_flat(const Place *at, uint32_t level)
{
    const uint32_t four = level * 0x01010101u;
    unsigned y;
    for (y = 0; y < 4; y++) {
        uint8_t *u = at->upper + y * at->step, *l = at->lower + y * at->step;
        put4(u, four), put4(u + 4, four);
        put4(l, four), put4(l + 4, four);
    }
}

/* half: 0 to round down, 4 of 8 to round to nearest */
static void put_block(const Block *b, const Place *at, int half)
{
    enum { KEEP = 5, FIRST = 14 - KEEP, SECOND = 14 + KEEP }; /* fraction bits between the passes */
    int16_t mid[8][8]; /* [row][slot] */
    Halves h;
    unsigned u, k, y;
    /* In file order the first 10 coefficients all lie in the first 4 rows and columns. */
    const int few = b->last < 10;
    const int narrow = few || !(b->columns >> 4);

    if (b->last == 0) {
        put_flat(at, to_u8((b->c[0] + 1024 + half) >> 3));
        return;
    }
    for (u = 0; u < (narrow ? 4u : 8u); u++) {
        const int16_t *x = b->c + 8 * u;
        int16_t *to = &mid[0][slot[u]];
        if (!(b->columns >> u & 1)) {
            for (k = 0; k < 8; k++) to[8 * k] = 0;
            continue;
        }
        transform(&h, x, 1 << (FIRST - 1), few);
        for (k = 0; k < 4; k++) {
            to[8 * k] = (int16_t)to_s16((h.e[k] + h.o[k]) >> FIRST);
            to[8 * (7 - k)] = (int16_t)to_s16((h.e[k] - h.o[k]) >> FIRST);
        }
    }
    for (y = 0; y < 8; y++) {
        uint8_t *to = y < 4 ? at->upper + y * at->step : at->lower + (y - 4) * at->step;
        transform(&h, mid[y], (128 << SECOND) + (half << (SECOND - 3)), narrow);
        put4(to, to_u8((h.e[0] + h.o[0]) >> SECOND) | to_u8((h.e[1] + h.o[1]) >> SECOND) << 8 |
                 to_u8((h.e[2] + h.o[2]) >> SECOND) << 16 | to_u8((h.e[3] + h.o[3]) >> SECOND) << 24);
        put4(to + 4, to_u8((h.e[3] - h.o[3]) >> SECOND) | to_u8((h.e[2] - h.o[2]) >> SECOND) << 8 |
                     to_u8((h.e[1] - h.o[1]) >> SECOND) << 16 | to_u8((h.e[0] - h.o[0]) >> SECOND) << 24);
    }
}

/* ---- codes ---- */

/* An entry of look[] answers for the next 9 bits:
 *   bits 0-4   how many bits it uses up: the code, and the number after it if WHOLE
 *   bit  7     WHOLE: the number after the code is in here too
 *   bits 8-15  the symbol; if WHOLE, only how many zeros come first
 *   bits 16-31 the number, if WHOLE
 * An entry of 0 means a code longer than 9 bits, or none. */
enum { WHOLE = 0x80 };

/* The number that n bits stand for: the smaller half of the codes are the negative ones. */
static inline int32_t number(uint32_t bits, unsigned n)
{
    return (int32_t)bits - (bits >> (n - 1) ? 0 : (int32_t)((1u << n) - 1));
}

static int make_codes(XdThpCodes *t, const uint8_t *count, const uint8_t *symbols, unsigned total, int is_ac)
{
    uint32_t code = 0; /* the next code, left-aligned in 16 bits */
    unsigned length, n = 0, i;
    memset(t, 0, sizeof *t);
    memcpy(t->symbol, symbols, total);
    for (length = 1; length <= 16; length++) {
        const uint32_t each = 1u << (16 - length);
        t->base[length] = (int32_t)n - (int32_t)(code >> (16 - length));
        for (i = 0; i < count[length - 1]; i++, n++, code += each) {
            const unsigned symbol = symbols[n], extra = symbol & 15;
            uint32_t at, end;
            if (code + each > 0x10000) return XD_THP_TABLE; /* more codes than there can be */
            if (!is_ac && symbol > 15) return XD_THP_TABLE;
            if (length > XD_THP_LOOK_BITS) continue;
            at = code >> (16 - XD_THP_LOOK_BITS);
            end = (code + each) >> (16 - XD_THP_LOOK_BITS);
            for (; at < end; at++) {
                uint32_t entry = length | symbol << 8;
                const unsigned left = XD_THP_LOOK_BITS - length;
                if (is_ac && extra && extra <= left) {
                    const uint32_t bits = at >> (left - extra) & ((1u << extra) - 1);
                    entry = (length + extra) | WHOLE | (symbol >> 4) << 8 | (uint32_t)number(bits, extra) << 16;
                }
                t->look[at] = entry;
            }
        }
        t->top[length] = (uint64_t)code << 16;
    }
    t->valid = 1;
    return XD_THP_OK;
}

typedef struct {
    const uint8_t *data;
    uint32_t       at;  /* in bits */
} Bits;

/* The next 32 bits, of which the first 25 are always real. */
static inline uint32_t peek(const Bits *b)
{
    const uint8_t *p = b->data + (b->at >> 3);
    uint32_t v;
#if defined(__GNUC__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    memcpy(&v, p, 4);
    v = __builtin_bswap32(v);
#else
    v = xd_be32(p);
#endif
    return v << (b->at & 7);
}

/* The slow way, for codes of more than 9 bits. Returns the symbol, or -1. */
static int long_code(const XdThpCodes *t, uint32_t next, unsigned *length)
{
    unsigned n;
    for (n = XD_THP_LOOK_BITS + 1; n <= 16; n++)
        if (next < t->top[n]) {
            const int32_t i = (int32_t)(next >> (32 - n)) + t->base[n];
            *length = n;
            return i >= 0 && i < 256 ? t->symbol[i] : -1;
        }
    return -1;
}

static inline int32_t scaled(int32_t v, uint32_t q) { return to_s16(v * (int32_t)q); }

/* column * 8 + slot for each place in file order, made once by xd_thp_decoder_init */
static uint8_t place[64];

static int read_block(Block *b, Bits *bits, const XdThpCodes *dc, const XdThpCodes *ac, const uint16_t *quant,
                      int16_t *past)
{
    Bits in = *bits;
    uint32_t next = peek(&in), entry = dc->look[next >> (32 - XD_THP_LOOK_BITS)];
    unsigned length = entry & 31, k;
    int symbol = (int)(entry >> 8 & 0xFF);

    memset(b->c, 0, sizeof b->c);
    b->columns = 1;
    b->last = 0;
    if (!entry && (symbol = long_code(dc, next, &length)) < 0) return XD_THP_CODE;
    in.at += length;
    if (symbol) {
        /* The console keeps this sum in 16 bits, so it wraps there too. */
        *past = (int16_t)(uint16_t)((uint32_t)*past + (uint32_t)number(peek(&in) >> (32 - symbol), (unsigned)symbol));
        in.at += (unsigned)symbol;
    }
    b->c[0] = (int16_t)scaled(*past, quant[0]);

    for (k = 1; k < 64; k++) {
        int32_t v;
        unsigned to;
        next = peek(&in);
        entry = ac->look[next >> (32 - XD_THP_LOOK_BITS)];
        if (entry & WHOLE) {
            in.at += entry & 31;
            k += entry >> 8 & 0xFF;
            v = (int32_t)entry >> 16;
        } else {
            unsigned size;
            length = entry & 31;
            symbol = (int)(entry >> 8 & 0xFF);
            if (!entry && (symbol = long_code(ac, next, &length)) < 0) return XD_THP_CODE;
            in.at += length;
            size = (unsigned)symbol & 15;
            if (!size) {
                if (symbol != 0xF0) break; /* nothing but zeros from here */
                k += 15;
                continue;
            }
            k += (unsigned)symbol >> 4;
            v = number(peek(&in) >> (32 - size), size);
            in.at += size;
        }
        if (k > 63) return XD_THP_CODE;
        to = place[k];
        b->c[to] = (int16_t)scaled(v, quant[k]);
        b->columns |= 1u << (to >> 3);
        b->last = (int)k;
    }
    if (k > 64) return XD_THP_CODE; /* a run of zeros past the end */
    *bits = in;
    return XD_THP_OK;
}

/* ---- the picture's own header ---- */

typedef struct {
    int      found;               /* the size was given */
    uint8_t  quant[3], dc[3], ac[3];
    unsigned interval, scan_at;
} Head;

static int read_quant(XdThpDecoder *d, const uint8_t *p, size_t n)
{
    for (; n; p += 65, n -= 65) {
        unsigned i;
        if (n < 65) return XD_THP_SHORT;
        if (p[0] > 3) return XD_THP_UNSUPPORTED; /* 16-bit tables, or a table JPEG does not have */
        for (i = 0; i < 64; i++) d->quant[p[0]][i] = p[1 + i];
        d->quant_valid |= (uint8_t)(1u << p[0]);
    }
    return XD_THP_OK;
}

static int read_codes(XdThpDecoder *d, const uint8_t *p, size_t n)
{
    while (n) {
        unsigned total = 0, i;
        int error;
        if (n < 17) return XD_THP_SHORT;
        if (p[0] & 0xEE) return XD_THP_UNSUPPORTED; /* baseline has tables 0 and 1 of each kind */
        for (i = 0; i < 16; i++) total += p[1 + i];
        if (total > 256) return XD_THP_TABLE;
        if (n < 17 + total) return XD_THP_SHORT;
        error = make_codes(&d->codes[p[0] >> 4][p[0] & 1], p + 1, p + 17, total, p[0] >> 4);
        if (error) return error;
        p += 17 + total;
        n -= 17 + total;
    }
    return XD_THP_OK;
}

static int read_head(XdThpDecoder *d, const uint8_t *data, size_t size, unsigned width, unsigned height, Head *head)
{
    size_t at = 0;
    unsigned i;
    memset(head, 0, sizeof *head);
    for (;;) {
        const uint8_t *p;
        size_t n;
        unsigned mark;
        int error = XD_THP_OK;
        if (at >= size) return XD_THP_SHORT;
        if (data[at] != 0xFF) return XD_THP_SYNTAX;
        while (at < size && data[at] == 0xFF) at++;
        if (at >= size) return XD_THP_SHORT;
        mark = data[at++];
        if (mark == 0xD8) continue;             /* start of image, the one mark without a length */
        if (size - at < 2) return XD_THP_SHORT;
        n = xd_be16(data + at);
        if (n < 2) return XD_THP_SYNTAX;
        if (n > size - at) return XD_THP_SHORT;
        p = data + at + 2;
        at += n;
        n -= 2;
        switch (mark) {
        case 0xDB: error = read_quant(d, p, n); break;
        case 0xC4: error = read_codes(d, p, n); break;
        case 0xDD:
            if (n < 2) return XD_THP_SHORT;
            head->interval = xd_be16(p);
            break;
        case 0xC0:
            if (n < 15) return XD_THP_SHORT;
            if (p[0] != 8 || p[5] != 3) return XD_THP_UNSUPPORTED;
            if (xd_be16(p + 1) != height || xd_be16(p + 3) != width) return XD_THP_SIZE;
            for (i = 0; i < 3; i++) {
                if (p[7 + 3 * i] != (i ? 0x11 : 0x22) || p[8 + 3 * i] > 3) return XD_THP_UNSUPPORTED;
                head->quant[i] = p[8 + 3 * i];
            }
            head->found = 1;
            break;
        case 0xDA:
            if (!head->found) return XD_THP_SYNTAX;
            if (n < 10) return XD_THP_SHORT;
            if (p[0] != 3) return XD_THP_UNSUPPORTED;
            for (i = 0; i < 3; i++) {
                const unsigned dc = p[2 + 2 * i] >> 4, ac = p[2 + 2 * i] & 15;
                if (dc > 1 || ac > 1 || !d->codes[0][dc].valid || !d->codes[1][ac].valid) return XD_THP_TABLE;
                if (!(d->quant_valid >> head->quant[i] & 1)) return XD_THP_TABLE;
                head->dc[i] = (uint8_t)dc;
                head->ac[i] = (uint8_t)ac;
            }
            head->scan_at = (unsigned)at;
            return XD_THP_OK;
        default:
            if (mark != 0xFE && (mark & 0xF0) != 0xE0) return XD_THP_UNSUPPORTED;
            /* a comment, or something for another program */
        }
        if (error) return error;
    }
}

/* ---- all of it ---- */

void xd_thp_decoder_init(XdThpDecoder *d)
{
    /* JPEG's file order walks the diagonals of the block, turning round at each edge. */
    int u = 0, v = 0, k;
    for (k = 0; k < 64; k++) {
        place[k] = (uint8_t)(8 * u + slot[v]);
        if ((u + v) & 1) {
            if (v == 7) u++;
            else if (u == 0) v++;
            else u--, v++;
        } else {
            if (u == 7) v++;
            else if (v == 0) u++;
            else u++, v--;
        }
    }
    memset(d, 0, sizeof *d);
}

int xd_thp_picture(XdThpDecoder *d, const uint8_t *data, size_t size, unsigned width, unsigned height,
                   uint8_t *const plane[3], XdThpLayout layout)
{
    /* the parts of an MCU: four blocks of brightness, then the two colours */
    static const uint8_t part_of[6] = {0, 0, 0, 0, 1, 2};
    const unsigned across = width / 16, down = height / 16;
    const size_t unit = layout == XD_THP_TILES ? 32 : 8; /* from one block to the next in a row */
    int16_t past[3] = {0, 0, 0};
    Block block;
    Bits bits;
    Head head;
    uint32_t end; /* in bits */
    unsigned mx, my, i, left;
    int in_tail = 0, error;

    if (!width || !height || width % 16 || height % 16 || width > 1024 || height > 1024) return XD_THP_SIZE;
    if (size > 1u << 28) return XD_THP_SIZE; /* so that counting in bits stays inside 32 */
    /* Every picture brings all of its tables; one that does not is damaged. */
    memset(d->codes, 0, sizeof d->codes);
    d->quant_valid = 0;
    d->loose_end = 0;
    error = read_head(d, data, size, width, height, &head);
    if (error) return error;
    bits.data = data + head.scan_at;
    bits.at = 0;
    end = (uint32_t)(size - head.scan_at) * 8;
    left = head.interval;

    for (my = 0; my < down; my++)
        for (mx = 0; mx < across; mx++) {
            if (!in_tail && end - bits.at < 8 * XD_THP_MCU_BYTES) {
                const uint32_t skip = bits.at >> 3, rest = (end >> 3) - skip;
                memset(d->tail, 0, sizeof d->tail);
                memcpy(d->tail, bits.data + skip, rest);
                bits.data = d->tail;
                bits.at &= 7;
                end = rest * 8;
                in_tail = 1;
            }
            for (i = 0; i < 6; i++) {
                const unsigned c = part_of[i];
                const size_t stride = c ? width / 2 : width;
                const size_t bx = c ? mx : 2 * mx + (i & 1), by = c ? my : 2 * my + (i >> 1);
                Place at;
                at.upper = plane[c] + 8 * by * stride + bx * unit;
                at.lower = at.upper + 4 * stride;
                at.step = layout == XD_THP_TILES ? 8 : stride;
                error = read_block(&block, &bits, &d->codes[0][head.dc[c]], &d->codes[1][head.ac[c]],
                                   d->quant[head.quant[c]], &past[c]);
                if (error) return error;
                put_block(&block, &at, d->nearest ? 4 : 0);
            }
            if (bits.at > end) return XD_THP_SHORT;
            if (head.interval && --left == 0) {
                /* THP keeps the pauses of a JPEG with restart marks but not the marks. */
                bits.at = (bits.at + 7) & ~7u;
                past[0] = past[1] = past[2] = 0;
                left = head.interval;
            }
        }
    {
        const uint32_t at = (bits.at + 7) >> 3;
        d->loose_end = !(at + 2 <= end >> 3 && bits.data[at] == 0xFF && bits.data[at + 1] == 0xD9);
    }
    return XD_THP_OK;
}
