/* A stand-in for the few libctru calls xd_movie_y2r.c makes, so that it can run on a PC. Ours:
 * the names and meanings are libctru's, nothing in it is. See fake_y2r.c for what it does. */
#ifndef FAKE_3DS_H
#define FAKE_3DS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef uintptr_t u32; /* addresses pass through it, and here they have 64 bits */
typedef s32 Result;
typedef unsigned Handle;
#define R_FAILED(r) ((r) < 0)
#define CUR_PROCESS_HANDLE 0xFFFF8001u

typedef enum { INPUT_YUV420_INDIV_8 = 1 } Y2RU_InputFormat;
typedef enum { OUTPUT_RGB_24 = 1 } Y2RU_OutputFormat;
typedef enum { ROTATION_NONE } Y2RU_Rotation;
typedef enum { BLOCK_LINE, BLOCK_8_BY_8 } Y2RU_BlockAlignment;
typedef enum { COEFFICIENT_ITU_R_BT_601 } Y2RU_StandardCoefficient;
typedef struct { u16 rgb_Y, r_V, g_V, g_U, b_U, r_offset, g_offset, b_offset; } Y2RU_ColorCoefficients;
typedef struct {
    Y2RU_InputFormat input_format; Y2RU_OutputFormat output_format; Y2RU_Rotation rotation;
    Y2RU_BlockAlignment block_alignment; s16 input_line_width, input_lines;
    Y2RU_StandardCoefficient standard_coefficient; u16 alpha;
} Y2RU_ConversionParams;
Result y2rInit(void); void y2rExit(void);
Result Y2RU_SetConversionParams(const Y2RU_ConversionParams *p);
Result Y2RU_SetCoefficients(const Y2RU_ColorCoefficients *c);
Result Y2RU_SetTransferEndInterrupt(bool on);
Result Y2RU_GetTransferEndEvent(Handle *h);
Result Y2RU_SetSendingY(const void *p, u32 size, s16 unit, s16 gap);
Result Y2RU_SetSendingU(const void *p, u32 size, s16 unit, s16 gap);
Result Y2RU_SetSendingV(const void *p, u32 size, s16 unit, s16 gap);
Result Y2RU_SetReceiving(void *p, u32 size, s16 unit, s16 gap);
Result Y2RU_StartConversion(void);
Result Y2RU_StopConversion(void);
Result Y2RU_IsDoneReceiving(bool *done);
Result svcFlushProcessDataCache(Handle process, u32 address, u32 size);
Result svcWaitSynchronization(Handle h, s64 nanoseconds);
Result svcClearEvent(Handle h);
void *linearMemAlign(size_t size, size_t alignment);
void linearFree(void *p);
#endif
