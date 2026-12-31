/* Does what libctru's header says the converter does: reads three planes in units with gaps,
 * applies the formula with its factors and offsets, and writes 8 by 8 blocks in Z order in
 * units with gaps. It is strict about what the header asks for, and only sees memory that was
 * flushed. It can be told to be missing, to refuse, to be slow, and never to finish. */
#include "fake_y2r.h"

#include "3ds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FakeY2r fake_y2r;

#define NEED(c) ((c) ? (void)0 : (printf("FAILED fake converter, line %d: %s\n", __LINE__, #c), exit(1)))
typedef struct { const uint8_t *p; size_t size; int unit, gap; } Dma;
static struct {
    Y2RU_ConversionParams p; Y2RU_ColorCoefficients c; Dma in[3];
    uint8_t *out; size_t out_size; int out_unit, out_gap, on, left, open;
    struct { uintptr_t at; size_t n; uint32_t sum; } flushed[64];
    unsigned flushes;
} s;

static uint32_t sum(uintptr_t at, size_t n)
{
    uint32_t v = 2166136261u;
    for (size_t i = 0; i < n; i++) v = (v ^ ((const uint8_t *)at)[i]) * 16777619u;
    return v;
}
static int in_memory(const Dma *d) /* flushed since it was last written? */
{
    for (unsigned i = 0; i < 64; i++)
        if (s.flushed[i].at == (uintptr_t)d->p && s.flushed[i].n >= d->size && s.flushed[i].sum == sum(s.flushed[i].at, s.flushed[i].n)) return 1;
    return 0;
}
Result svcFlushProcessDataCache(Handle h, u32 at, u32 n)
{
    NEED(h == CUR_PROCESS_HANDLE);
    const unsigned i = s.flushes++ % 64;
    s.flushed[i].at = at, s.flushed[i].n = n, s.flushed[i].sum = sum(at, n);
    return 0;
}

Result y2rInit(void) { return fake_y2r.missing ? -1 : (s.open++, 0); }
void y2rExit(void) { s.open--; }
Result Y2RU_SetTransferEndInterrupt(bool on) { NEED(s.open && on); return 0; }
Result Y2RU_GetTransferEndEvent(Handle *h) { *h = 42; return fake_y2r.no_event ? -1 : 0; }
Result Y2RU_SetConversionParams(const Y2RU_ConversionParams *p)
{
    NEED(!s.on && p->input_format == INPUT_YUV420_INDIV_8 && p->output_format == OUTPUT_RGB_24 && p->block_alignment == BLOCK_8_BY_8);
    NEED(p->input_line_width % 8 == 0 && p->input_line_width <= 1024 && p->input_lines % 8 == 0 && p->input_lines <= 1024);
    s.p = *p;
    s.c = (Y2RU_ColorCoefficients){0}; /* the standard set replaces what was there */
    return 0;
}
Result Y2RU_SetCoefficients(const Y2RU_ColorCoefficients *c)
{
    NEED(c->rgb_Y < 1024 && c->r_V < 1024 && c->g_V < 1024 && c->g_U < 1024 && c->b_U < 1024);
    s.c = *c;
    return 0;
}
static Result send(int i, const void *p, u32 size, s16 unit, s16 gap)
{
    NEED(unit > 0 && size % (u32)unit == 0 && unit + gap < 0x8000);
    s.in[i] = (Dma){p, size, unit, gap};
    return 0;
}
Result Y2RU_SetSendingY(const void *p, u32 n, s16 unit, s16 gap) { return send(0, p, n, unit, gap); }
Result Y2RU_SetSendingU(const void *p, u32 n, s16 unit, s16 gap) { return send(1, p, n, unit, gap); }
Result Y2RU_SetSendingV(const void *p, u32 n, s16 unit, s16 gap) { return send(2, p, n, unit, gap); }
Result Y2RU_SetReceiving(void *p, u32 n, s16 unit, s16 gap)
{
    NEED(unit > 0 && gap >= 0 && n % (u32)unit == 0 && unit + gap < 0x8000);
    s.out = p, s.out_size = n, s.out_unit = unit, s.out_gap = gap;
    return 0;
}
static int byte_at(const Dma *d, size_t i)
{
    NEED(i < d->size);
    return d->p[i / (size_t)d->unit * (size_t)(d->unit + d->gap) + i % (size_t)d->unit];
}
static uint8_t cut(int v256, u16 offset) /* the header's formula: + 0.75 + offset, then the fraction goes */
{
    const int v = (v256 * 8 + 1536 + (s16)offset * 64) >> 11;
    return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v;
}
Result Y2RU_StartConversion(void)
{
    NEED(!s.on);
    if (fake_y2r.refuse) return -1;
    fake_y2r.conversions++;
    s.on = 1, s.left = fake_y2r.waits;
    return 0;
}
static void convert(void)
{
    const size_t w = (size_t)s.p.input_line_width, h = (size_t)s.p.input_lines;
    NEED(s.in[0].size == w * h && s.in[1].size == w * h / 4 && s.in[2].size == w * h / 4 && s.out_size == w * h * 3);
    for (int i = 0; i < 3; i++) NEED(in_memory(&s.in[i]));
    for (size_t i = 0; i < w * h; i++) {
        size_t z = i % 64, x = i / 64 % (w / 8) * 8, y = i / 64 / (w / 8) * 8;
        for (int b = 0; b < 3; b++) x += (z >> (2 * b) & 1) << b, y += (z >> (2 * b + 1) & 1) << b;
        const int l = byte_at(&s.in[0], y * w + x) * s.c.rgb_Y, u = byte_at(&s.in[1], y / 2 * (w / 2) + x / 2), v = byte_at(&s.in[2], y / 2 * (w / 2) + x / 2);
        const uint8_t rgb[3] = {cut(l + u * s.c.b_U, s.c.b_offset), cut(l - u * s.c.g_U - v * s.c.g_V, s.c.g_offset), cut(l + v * s.c.r_V, s.c.r_offset)};
        for (size_t c = 0; c < 3; c++) {
            const size_t n = i * 3 + c;
            s.out[n / (size_t)s.out_unit * (size_t)(s.out_unit + s.out_gap) + n % (size_t)s.out_unit] = rgb[c];
        }
    }
}
Result Y2RU_StopConversion(void) { s.on = 0; return 0; }
Result Y2RU_IsDoneReceiving(bool *done)
{
    *done = false;
    if (s.on && !fake_y2r.never && s.left <= 0) convert(), s.on = 0, *done = true;
    return 0;
}
Result svcWaitSynchronization(Handle h, s64 ns) { NEED(h == 42 && ns > 0); fake_y2r.waited++; s.left--; return 0; }
Result svcClearEvent(Handle h) { NEED(h == 42); return 0; }
void *linearMemAlign(size_t n, size_t a) { return aligned_alloc(a, (n + a - 1) / a * a); }
void linearFree(void *p) { free(p); }
