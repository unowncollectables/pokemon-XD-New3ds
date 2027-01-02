/* A stand-in for the few libctru calls xd_out_ndsp.c makes, so that it can run on a PC. Ours:
 * the names and meanings are libctru's, nothing in it is. See fake_ndsp.c for what it does. */
#ifndef FAKE_3DS_H
#define FAKE_3DS_H
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef s32 Result;
#define R_FAILED(r) ((r) < 0)
/* a code is made of a level (27 up), a summary (21 up), a module (10 up) and a description */
#define R_SUMMARY(r) (((r) >> 21) & 0x3F)
#define R_MODULE(r) (((r) >> 10) & 0xFF)
enum { RS_NOTFOUND = 4, RM_DSP = 41 };
#define U64_MAX UINT64_MAX
#define SYSCLOCK_ARM11 268111856.0
#define NDSP_SAMPLE_RATE (SYSCLOCK_ARM11 / 2 / 4096)

typedef struct { u16 index; s16 history0, history1; } ndspAdpcmData;
enum { NDSP_WBUF_FREE, NDSP_WBUF_QUEUED, NDSP_WBUF_PLAYING, NDSP_WBUF_DONE };
typedef struct ndspWaveBuf {
    const void *data_vaddr; u32 nsamples; ndspAdpcmData *adpcm_data;
    u32 offset; bool looping; u8 status; u16 sequence_id; struct ndspWaveBuf *next;
} ndspWaveBuf;
enum { NDSP_FORMAT_MONO_PCM16 = 5, NDSP_FORMAT_STEREO_PCM16 = 6, NDSP_FORMAT_ADPCM = 9 };
typedef enum { NDSP_INTERP_POLYPHASE, NDSP_INTERP_LINEAR, NDSP_INTERP_NONE } ndspInterpType;
typedef enum { NDSP_OUTPUT_MONO, NDSP_OUTPUT_STEREO } ndspOutputMode;
Result ndspInit(void); void ndspExit(void);
void ndspSetCallback(void (*f)(void *), void *user);
void ndspSetOutputMode(ndspOutputMode m);
void ndspChnReset(int c); void ndspChnSetFormat(int c, u16 f); void ndspChnSetInterp(int c, ndspInterpType t);
void ndspChnSetRate(int c, float r); float ndspChnGetRate(int c);
void ndspChnSetMix(int c, float m[12]); void ndspChnGetMix(int c, float m[12]);
void ndspChnSetAdpcmCoefs(int c, u16 k[16]);
u32 ndspChnGetSamplePos(int c);
void ndspChnWaveBufClear(int c); void ndspChnWaveBufAdd(int c, ndspWaveBuf *b);
Result DSP_FlushDataCache(const void *p, u32 n);
void *linearAlloc(size_t n); void linearFree(void *p);
u64 svcGetSystemTick(void);
void svcSleepThread(s64 ns);

typedef struct { int on; } LightEvent;
enum { RESET_ONESHOT };
void LightEvent_Init(LightEvent *e, int kind); void LightEvent_Signal(LightEvent *e); void LightEvent_Wait(LightEvent *e);
typedef struct { pthread_mutex_t m; } RecursiveLock;
void RecursiveLock_Init(RecursiveLock *l); void RecursiveLock_Lock(RecursiveLock *l); void RecursiveLock_Unlock(RecursiveLock *l);
typedef struct FakeThread *Thread;
Thread threadCreate(void (*f)(void *), void *a, size_t stack, int prio, int core, bool detached);
Result threadJoin(Thread t, u64 timeout); void threadFree(Thread t);

/* for the test */
typedef struct { s16 *pcm; u32 n, cap, first_frame; int started; float mix[12]; } FakeTape; /* what a channel has played, stereo or mono, before resampling */
extern FakeTape fake_tape[24];
extern int fake_refuse_core;     /* threadCreate fails for this core; -1: for all */
extern Result fake_init;         /* what ndspInit says */
extern int fake_dead;            /* the chip gives no frames */
extern int fake_memory;          /* how many more times linearAlloc works, below 0 always */
extern int fake_open;            /* ndspInit less ndspExit */
extern u32 fake_dry;             /* times a playing channel ran out */
void fake_frame(void);           /* one frame of the chip, 160 of its own samples */
#endif
