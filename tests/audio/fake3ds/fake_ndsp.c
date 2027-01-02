#define _GNU_SOURCE
/*
 * Plays the part of the 3DS sound chip and of libctru's thread, one frame at a time:
 *
 *   1. what the chip finished in the last frame is marked done,
 *   2. the callback runs,
 *   3. up to five buffers a channel are taken over, and the chip plays 160 samples.
 *
 * The thread under test wakes in step 2 and runs beside step 3, as it would on another core.
 *
 * It decodes with code of its own and writes down each channel's samples as they were in the
 * buffers. It stops the test when a buffer is somewhere the real chip could not read, was not
 * flushed from the cache, or starts in the middle of a frame.
 */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct Chan {
    ndspWaveBuf *head;
    int format, on;
    double rate, frac;
    u32 pos;
    float mix[12];
    s16 k[16], h1, h2;
} ch[24];
FakeTape fake_tape[24];
int fake_refuse_core = -100;
u32 fake_dry;
static void (*callback)(void *);
static void *callback_user;
static u32 frames;

static void die(const char *why) { printf("FAIL the chip was given %s\n", why); exit(1); }

/* ---- memory the chip can read, and which of it has left the cache ---- */
static u8 linear[32 << 20] __attribute__((aligned(128)));
static u8 clean[(32 << 20) / 8];
static size_t used;
int fake_memory = -1;
void *linearAlloc(size_t n) { if (fake_memory == 0) return NULL; if (fake_memory > 0) fake_memory--; void *p = linear + used; used += (n + 127) & ~(size_t)127; if (used > sizeof linear) die("too much memory"); return p; }
void linearFree(void *p) { (void)p; }
Result DSP_FlushDataCache(const void *p, u32 n)
{
    size_t a = (size_t)((const u8 *)p - linear);
    if (a >= sizeof linear) die("memory outside the linear heap to flush");
    memset(clean + a / 8, 1, (n + 7) / 8);
    return 0;
}
static void check(const ndspWaveBuf *b, u32 bytes)
{
    size_t a = (size_t)((const u8 *)b->data_vaddr - linear), i;
    if (a + bytes > sizeof linear) die("memory it cannot read");
    for (i = 0; i < (bytes + 7) / 8; i++) if (!clean[a / 8 + i]) die("data still in the cache");
}

/* ---- channels ---- */
static pthread_mutex_t chip = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
#define LOCKED(...) do { pthread_mutex_lock(&chip); __VA_ARGS__; pthread_mutex_unlock(&chip); } while (0)
Result fake_init;
int fake_open, fake_dead;
Result ndspInit(void) { if (!R_FAILED(fake_init)) fake_open++; return fake_init; }
void ndspExit(void) { fake_open--; memset(ch, 0, sizeof ch); }
void ndspSetCallback(void (*f)(void *), void *u) { callback = f; callback_user = u; }
void ndspSetOutputMode(ndspOutputMode m) { (void)m; }
void ndspChnWaveBufClear(int c) { LOCKED(for (; ch[c].head; ch[c].head = ch[c].head->next) ch[c].head->status = NDSP_WBUF_DONE; ch[c].on = 0; ch[c].pos = 0); }
void ndspChnReset(int c) { LOCKED(ndspChnWaveBufClear(c); memset(&ch[c], 0, sizeof ch[c]); ch[c].rate = 1; ch[c].format = NDSP_FORMAT_MONO_PCM16; ch[c].mix[0] = ch[c].mix[1] = 1); }
void ndspChnSetFormat(int c, u16 f) { ch[c].format = f; }
void ndspChnSetInterp(int c, ndspInterpType t) { (void)c, (void)t; }
void ndspChnSetRate(int c, float r) { ch[c].rate = r / NDSP_SAMPLE_RATE; }
float ndspChnGetRate(int c) { return (float)ch[c].rate; }
void ndspChnSetMix(int c, float m[12]) { LOCKED(memcpy(ch[c].mix, m, sizeof ch[c].mix)); }
void ndspChnGetMix(int c, float m[12]) { memcpy(m, ch[c].mix, sizeof ch[c].mix); }
void ndspChnSetAdpcmCoefs(int c, u16 k[16]) { memcpy(ch[c].k, k, 32); }
u32 ndspChnGetSamplePos(int c) { return ch[c].pos; }
void ndspChnWaveBufAdd(int c, ndspWaveBuf *b)
{
    ndspWaveBuf **p = &ch[c].head;
    if (!b->nsamples || b->status == NDSP_WBUF_QUEUED || b->status == NDSP_WBUF_PLAYING) return;
    check(b, ch[c].format == NDSP_FORMAT_ADPCM ? (b->nsamples + 13) / 14 * 8 : b->nsamples * 4);
    LOCKED(while (*p) p = &(*p)->next; *p = b; b->next = NULL; b->status = NDSP_WBUF_QUEUED);
}

static void record(FakeTape *t, int v)
{
    if (t->n == t->cap) { t->cap = t->cap ? t->cap * 2 : 1 << 16; t->pcm = realloc(t->pcm, t->cap * 2); }
    t->pcm[t->n++] = (s16)v;
}

static void one_sample(int c)
{
    struct Chan *h = &ch[c];
    FakeTape *t = &fake_tape[c];
    ndspWaveBuf *b = h->head;
    if (h->pos == 0 && b->adpcm_data) { h->h1 = b->adpcm_data->history0; h->h2 = b->adpcm_data->history1; }
    if (h->format == NDSP_FORMAT_ADPCM) {
        const u8 *f = (const u8 *)b->data_vaddr + h->pos / 14 * 8;
        const u32 in = h->pos % 14;
        int n = in % 2 ? f[1 + in / 2] & 15 : f[1 + in / 2] >> 4, k = f[0] >> 4 & 7, v;
        if (n > 7) n -= 16;
        v = (n * (1 << (f[0] & 15)) * 2048 + 1024 + h->k[2 * k] * h->h1 + h->k[2 * k + 1] * h->h2) >> 11;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        h->h2 = h->h1; h->h1 = (s16)v;
        record(t, v);
    } else {
        const s16 *p = b->data_vaddr;
        record(t, p[2 * h->pos]);
        record(t, p[2 * h->pos + 1]);
    }
    if (++h->pos == b->nsamples) {
        h->pos = 0;
        h->head = b->next;
        b->status = NDSP_WBUF_DONE;
    }
}

static void wait_for_threads(void);
void fake_frame(void)
{
    int c;
    if (callback) callback(callback_user);
    for (c = 0; c < 24; c++) {
        struct Chan *h = &ch[c];
        pthread_mutex_lock(&chip);
        if (!h->head) { if (h->on) { fake_dry++; h->on = 0; } pthread_mutex_unlock(&chip); continue; }
        if (!h->on) { h->on = 1; h->frac = 0; if (!fake_tape[c].started) { fake_tape[c].started = 1; fake_tape[c].first_frame = frames; } }
        h->head->status = NDSP_WBUF_PLAYING;
        memcpy(fake_tape[c].mix, h->mix, sizeof h->mix);
        for (h->frac += h->rate * 160; h->frac >= 1 && h->head; h->frac -= 1) one_sample(c);
        if (h->head) h->head->status = NDSP_WBUF_PLAYING;
        pthread_mutex_unlock(&chip);
    }
    frames++;
    wait_for_threads();
}

/* ---- the one thread, kept in step with the chip ---- */
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
struct FakeThread { pthread_t t; void (*f)(void *); void *a; };
static int waiting, alive;
void LightEvent_Init(LightEvent *e, int kind) { (void)kind; e->on = 0; }
void LightEvent_Signal(LightEvent *e) { pthread_mutex_lock(&m); e->on = 1; waiting = 0; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&m); }
void LightEvent_Wait(LightEvent *e)
{
    pthread_mutex_lock(&m);
    while (!e->on) { waiting = 1; pthread_cond_broadcast(&cv); pthread_cond_wait(&cv, &m); }
    e->on = 0; waiting = 0;
    pthread_mutex_unlock(&m);
}
static void wait_for_threads(void) { pthread_mutex_lock(&m); while (alive && !waiting) pthread_cond_wait(&cv, &m); pthread_mutex_unlock(&m); }
static void *enter(void *p) { struct FakeThread *t = p; t->f(t->a); pthread_mutex_lock(&m); alive = 0; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&m); return NULL; }
Thread threadCreate(void (*f)(void *), void *a, size_t stack, int prio, int core, bool detached)
{
    Thread t;
    (void)stack, (void)prio, (void)detached;
    if (core == fake_refuse_core || fake_refuse_core == -1) return NULL;
    t = malloc(sizeof *t);
    t->f = f; t->a = a; alive = 1;
    pthread_create(&t->t, NULL, enter, t);
    return t;
}
Result threadJoin(Thread t, u64 timeout) { (void)timeout; pthread_join(t->t, NULL); return 0; }
void threadFree(Thread t) { free(t); }
void RecursiveLock_Init(RecursiveLock *l) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&l->m, &a); }
void RecursiveLock_Lock(RecursiveLock *l) { pthread_mutex_lock(&l->m); }
void RecursiveLock_Unlock(RecursiveLock *l) { pthread_mutex_unlock(&l->m); }
void svcSleepThread(s64 ns) { (void)ns; if (!fake_dead) fake_frame(); }
u64 svcGetSystemTick(void) { static u64 t; return t += 1000; }
