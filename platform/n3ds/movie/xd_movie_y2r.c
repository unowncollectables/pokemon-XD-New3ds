/*
 * The 3DS's YUV converter, which every model has. It reads the three planes by DMA, does the
 * sums, puts the result in the GPU's 8 by 8 tiles and writes it by DMA. The thread that asks
 * for it sleeps meanwhile.
 *
 * Checked against libctru's headers and run against a stand-in; never run on a 3DS.
 */
#include "xd_movie_screen.h"

#include <3ds.h>

/* The game's sums (see xd_movie_screen.c) in the converter's own terms: factors of 1/256, and
 * offsets of 1/32. It adds 3/4 before it cuts the fraction off, so a quarter less than each
 * offset gives rounding to nearest. */
#define OFFSET(v) ((u16)(s16)((v) * 32 - 8))
static const Y2RU_ColorCoefficients s_sums = {
    .rgb_Y = 256, .r_V = 360, .g_V = 183, .g_U = 88, .b_U = 454,
    .r_offset = OFFSET(-180), .g_offset = OFFSET(135), .b_offset = OFFSET(-228),
};

static Handle s_done;

static void *y2r_alloc(size_t n) { return linearMemAlign(n, 128); }
static void y2r_release(void *p) { linearFree(p); }

static int start(const XdMovieJob *j)
{
    const u32 pixels = j->width * j->height;
    const s16 w = (s16)j->width, half = (s16)(j->width / 2);
    /* one row of tiles at a time, then on to the next row of the texture */
    const s16 row = (s16)(j->width * 8 * 3), gap = (s16)((j->tex_width - j->width) * 8 * 3);
    const Y2RU_ConversionParams p = {
        .input_format = INPUT_YUV420_INDIV_8, .output_format = OUTPUT_RGB_24, .rotation = ROTATION_NONE,
        .block_alignment = BLOCK_8_BY_8, .input_line_width = w, .input_lines = (s16)j->height,
        .standard_coefficient = COEFFICIENT_ITU_R_BT_601, .alpha = 0xFF,
    };
    /* The processor has just written the planes, and the converter reads memory, not caches. */
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)j->y, pixels);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)j->u, pixels / 4);
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)j->v, pixels / 4);
    if (R_FAILED(Y2RU_StopConversion()) || R_FAILED(Y2RU_SetConversionParams(&p)) ||
        R_FAILED(Y2RU_SetCoefficients(&s_sums)) || R_FAILED(svcClearEvent(s_done)) ||
        R_FAILED(Y2RU_SetSendingY(j->y, pixels, w, 0)) ||
        R_FAILED(Y2RU_SetSendingU(j->u, pixels / 4, half, 0)) ||
        R_FAILED(Y2RU_SetSendingV(j->v, pixels / 4, half, 0)) ||
        R_FAILED(Y2RU_SetReceiving(j->texels, pixels * 3, row, gap)) || R_FAILED(Y2RU_StartConversion()))
        return 1;
    return 0;
}

static int finish(void)
{
    /* The event is known to come too early or, rarely, not at all. So it only ends the wait;
     * whether the last byte has arrived is asked for. Half a second is far more than any
     * picture takes. */
    int tries;
    for (tries = 0; tries < 50; tries++) {
        bool arrived = false;
        if (R_FAILED(Y2RU_IsDoneReceiving(&arrived))) break;
        if (arrived) return 0;
        svcWaitSynchronization(s_done, 10 * 1000 * 1000LL);
        svcClearEvent(s_done);
    }
    Y2RU_StopConversion();
    return 1;
}

static int y2r_convert(const XdMovieJob *j) { return start(j) || finish(); }

/* The processor has written to a texture, and the GPU reads memory, not caches. */
static void y2r_wrote(const void *texels, size_t bytes)
{
    svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)texels, bytes);
}

int xd_movie_use_y2r(void)
{
    static const XdMovieConverter by_y2r = {y2r_alloc, y2r_release, y2r_convert, y2r_wrote};
    if (R_FAILED(y2rInit())) return 1;
    if (R_FAILED(Y2RU_SetTransferEndInterrupt(true)) || R_FAILED(Y2RU_GetTransferEndEvent(&s_done))) {
        y2rExit();
        return 1;
    }
    xd_movie_set_converter(&by_y2r);
    return 0;
}
