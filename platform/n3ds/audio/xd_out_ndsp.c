/*
 * Sound output on the 3DS through libctru's ndsp.
 *
 * NOT YET HEARD ON A CONSOLE OR IN AN EMULATOR. It has been compiled for the ARM11 and run on
 * a PC against a stand-in for ndsp (tests/audio/fake3ds/fake_ndsp.c).
 *
 * Chip channel 0 plays the mixer's stereo output at 32000 Hz from a ring of 5 ms blocks. The
 * chip runs at about 32728 Hz and resamples, so the blocks it finishes are what keeps time:
 * 200 a second, whatever its own frame rate is. Channels 1 to 8 are for voices the chip
 * decodes itself, 9 and 10 for the port's own music player.
 *
 * All mixing is done on one thread of ours. libctru's callback only wakes it and starts
 * channels that have to begin together.
 */
#include "xd_out.h"
#include "xd_out_ndsp.h"
#include "xd_sound.h"

#include <3ds.h>
#include <string.h>

enum {
    BLOCKS = 4,       /* 20 ms. libctru takes at most five buffers a channel at a time */
    MIX = 0, FIRST_VOICE = 1, FIRST_MUSIC = FIRST_VOICE + XD_CHIP_CHANNELS,
    CHANNELS = FIRST_MUSIC + 2,
    BUFS = 4, PIECE = 14 * 256, /* 112 ms at 32 kHz */
    MUSIC_BUFS = 2 * XD_MUSIC_SLOTS,
    STACK = 16 * 1024
};

int xd_out_want_core = 2, xd_out_priority = 0x18;

static ndspWaveBuf s_block[BLOCKS];
static int16_t *s_pcm;
static uint8_t *s_tails;        /* rebuilt frames, where the chip can read them */
static Thread s_thread;
static LightEvent s_wake;
static RecursiveLock s_lock;
static volatile int s_quit;
static void (*s_want)(void);
static int s_core;
static u64 s_time_sum, s_time_worst;
static u32 s_time_since; /* the last xd_sound_time; in ticks of the processor's clock / 64 */
static unsigned s_blocks, s_late;

/* A buffer in a queue, with the decoder state that goes with it. */
typedef struct {
    ndspWaveBuf   buf;
    ndspAdpcmData state;
} Buf;

/* The library takes this lock before xd_out_start has run, while it sets itself up on one
 * thread, so it is made ready at first use. */
static void lock(void)
{
    static int made;
    if (!made) { RecursiveLock_Init(&s_lock); made = 1; }
    RecursiveLock_Lock(&s_lock);
}
static void unlock(void) { RecursiveLock_Unlock(&s_lock); }

/* ---- starting several channels in the same chip frame ----------------------------------- */

/* Written by the mixing thread while s_go is 0, read by the callback while it is 1. */
static struct { int channel; ndspWaveBuf *buf; } s_start[XD_CHIP_CHANNELS * BUFS + 2 * MUSIC_BUFS];
static int s_starts, s_go;

static void start_later(int channel, ndspWaveBuf *b)
{
    s_start[s_starts].channel = channel;
    s_start[s_starts++].buf = b;
}

/* Runs on libctru's thread, right before it sends the channels' new settings to the chip. */
static void frame(void *unused)
{
    (void)unused;
    if (__atomic_load_n(&s_go, __ATOMIC_ACQUIRE)) {
        int i;
        for (i = 0; i < s_starts; i++) ndspChnWaveBufAdd(s_start[i].channel, s_start[i].buf);
        s_starts = 0;
        __atomic_store_n(&s_go, 0, __ATOMIC_RELEASE);
    }
    LightEvent_Signal(&s_wake);
}

/* ---- voices the chip plays -------------------------------------------------------------- */

typedef struct {
    int         on, waiting; /* waiting: its first buffers have not reached the chip */
    XdWave      w;
    XdPieceIter it;
    Buf         b[BUFS];
    uint32_t    first[BUFS];
    int         next;
    int         ended;
} Voice;
static Voice s_voice[XD_CHIP_CHANNELS];

static uint8_t *tail_of(int channel, int buf) { return s_tails + (channel * MUSIC_BUFS + buf) * 32; }

/* Fills in a buffer from a piece. The chip reads memory directly, so anything the processor
 * wrote has to leave its cache first. */
static void prepare(int channel, int n, Buf *b, const XdPiece *p, int rebuilt)
{
    const uint8_t *data = p->data;
    if (rebuilt) {
        memcpy(tail_of(channel, n), p->data, 8);
        data = tail_of(channel, n);
    }
    memset(&b->buf, 0, sizeof b->buf);
    b->buf.data_vaddr = data;
    b->buf.nsamples = p->samples;
    if (p->set_state) {
        b->state.index = p->ps;
        b->state.history0 = p->state.h1;
        b->state.history1 = p->state.h2;
        b->buf.adpcm_data = &b->state;
    }
    DSP_FlushDataCache(data, xd_adpcm_bytes(p->samples));
}

static int next_piece(Voice *v, int c)
{
    XdPiece p;
    if (v->ended) return 0;
    if (!xd_piece_next(&v->it, &p)) { v->ended = 1; return 0; }
    v->first[v->next] = p.first;
    prepare(FIRST_VOICE + c, v->next, &v->b[v->next], &p, p.data == p.tail);
    return 1;
}

static void setup_channel(int channel, u16 format, const XdAdpcmCoefs *coefs)
{
    u16 c[16];
    ndspChnReset(channel);
    ndspChnSetFormat(channel, format);
    ndspChnSetInterp(channel, NDSP_INTERP_POLYPHASE);
    if (coefs) {
        memcpy(c, coefs->c, sizeof c);
        ndspChnSetAdpcmCoefs(channel, c);
    }
}

static void set_volume(int channel, float left, float right)
{
    float mix[12] = { left, right };
    ndspChnSetMix(channel, mix);
}

static void chip_set(void *u, int c, float rate, float left, float right)
{
    (void)u;
    ndspChnSetRate(FIRST_VOICE + c, rate);
    set_volume(FIRST_VOICE + c, left, right);
}

static void chip_start(void *u, int c, const XdWave *w)
{
    Voice *v = &s_voice[c];
    int i;
    float mix[12];
    (void)u;
    /* chip_set came first. A reset would lose what it set, so it is only put back here. */
    const float rate = ndspChnGetRate(FIRST_VOICE + c) * (float)NDSP_SAMPLE_RATE;
    ndspChnGetMix(FIRST_VOICE + c, mix);
    setup_channel(FIRST_VOICE + c, NDSP_FORMAT_ADPCM, w->coefs);
    ndspChnSetRate(FIRST_VOICE + c, rate);
    ndspChnSetMix(FIRST_VOICE + c, mix);
    memset(v, 0, sizeof *v);
    v->on = v->waiting = 1;
    v->w = *w;
    xd_piece_begin(&v->it, &v->w, PIECE);
    for (i = 0; i < BUFS && next_piece(v, c); i++) {
        start_later(FIRST_VOICE + c, &v->b[v->next].buf);
        v->next = (v->next + 1) % BUFS;
    }
}

static void chip_stop(void *u, int c)
{
    int i, n = 0;
    (void)u;
    for (i = 0; i < s_starts; i++) /* it may still be waiting to start */
        if (s_start[i].channel != FIRST_VOICE + c) s_start[n++] = s_start[i];
    s_starts = n;
    ndspChnWaveBufClear(FIRST_VOICE + c);
    s_voice[c].on = 0;
}

static uint32_t chip_position(void *u, int c)
{
    const Voice *v = &s_voice[c];
    int i;
    (void)u;
    for (i = 0; i < BUFS; i++)
        if (v->b[i].buf.status == NDSP_WBUF_PLAYING) return v->first[i] + ndspChnGetSamplePos(FIRST_VOICE + c);
    return v->w.start;
}

static int chip_playing(void *u, int c)
{
    const Voice *v = &s_voice[c];
    int i;
    (void)u;
    if (v->waiting) return 1;
    for (i = 0; i < BUFS; i++)
        if (v->b[i].buf.status == NDSP_WBUF_PLAYING || v->b[i].buf.status == NDSP_WBUF_QUEUED) return 1;
    return 0;
}

static const XdChip s_chip = { NULL, chip_start, chip_stop, chip_set, chip_position, chip_playing };
const XdChip *xd_out_chip(void) { return &s_chip; }

static void refill_voices(void)
{
    int c;
    for (c = 0; c < XD_CHIP_CHANNELS; c++) {
        Voice *v = &s_voice[c];
        if (!v->on) continue;
        if (v->waiting) {
            if (v->b[0].buf.status == NDSP_WBUF_FREE) continue;
            v->waiting = 0;
        }
        while (v->b[v->next].buf.status == NDSP_WBUF_DONE && next_piece(v, c)) {
            ndspChnWaveBufAdd(FIRST_VOICE + c, &v->b[v->next].buf);
            v->next = (v->next + 1) % BUFS;
        }
    }
}

/* ---- the port's own music player -------------------------------------------------------- */

static struct {
    XdMusic *m, *wanted;
    int      changed;
    float    left, right;
    Buf      b[2][MUSIC_BUFS];
    int      slot[MUSIC_BUFS];
    unsigned next, oldest;
} s_music;

static void music_queue(void *u, const XdPiece *p, int channels, int slot)
{
    const unsigned n = s_music.next++ % MUSIC_BUFS;
    int c;
    (void)u;
    s_music.slot[n] = slot;
    for (c = 0; c < channels; c++) {
        /* a rebuilt frame lives in the player's own memory, which the chip cannot see */
        const int rebuilt = p[c].data == s_music.m->slot[slot].tail[c];
        prepare(FIRST_MUSIC + c, (int)n, &s_music.b[c][n], &p[c], rebuilt);
        start_later(FIRST_MUSIC + c, &s_music.b[c][n].buf);
    }
}

/* Takes up what xd_out_music asked for. On the mixing thread, so that no buffer of the old
 * piece is waiting to be started. */
static void change_music(void)
{
    XdMusic *m = s_music.wanted;
    const float left = s_music.left, right = s_music.right;
    int c;
    for (c = 0; c < 2; c++) ndspChnWaveBufClear(FIRST_MUSIC + c);
    memset(&s_music, 0, sizeof s_music);
    s_music.m = m;
    if (!m) return;
    for (c = 0; c < m->info.channels; c++) {
        const int mono = m->info.channels == 1;
        setup_channel(FIRST_MUSIC + c, NDSP_FORMAT_ADPCM, &m->info.ch[c].coefs);
        ndspChnSetRate(FIRST_MUSIC + c, (float)m->info.rate);
        set_volume(FIRST_MUSIC + c, c == 0 || mono ? left : 0, c == 1 || mono ? right : 0);
    }
}

static void update_music(void)
{
    static const XdMusicOut out = { NULL, music_queue };
    XdMusic *m;
    lock();
    if (s_music.changed) change_music();
    m = s_music.m;
    if (m) {
        while (s_music.oldest != s_music.next) {
            const unsigned n = s_music.oldest % MUSIC_BUFS;
            int c, done = 1;
            for (c = 0; c < m->info.channels; c++) done &= s_music.b[c][n].buf.status == NDSP_WBUF_DONE;
            if (!done) break;
            xd_music_piece_done(m, s_music.slot[n]);
            s_music.oldest++;
        }
        xd_music_update(m, &out);
    }
    unlock();
}

/* Returns at once. The old player may still be read from until xd_out_music_busy says no. */
void xd_out_music(XdMusic *m, float left, float right)
{
    lock();
    s_music.wanted = m;
    s_music.left = left;
    s_music.right = right;
    s_music.changed = 1;
    unlock();
}

int xd_out_music_busy(const XdMusic *m)
{
    int busy;
    lock();
    busy = s_music.m == m || (s_music.changed && s_music.wanted == m);
    unlock();
    return busy;
}

void xd_out_music_read_done(uint32_t ticket, int ok)
{
    lock();
    if (s_music.m) xd_music_read_done(s_music.m, ticket, ok);
    unlock();
}

/* ---- the mixing thread ------------------------------------------------------------------ */

static void run(void *unused)
{
    int next = 0;
    (void)unused;
    while (!s_quit) {
        int i, ready = 0;
        LightEvent_Wait(&s_wake);
        /* s_start belongs to the callback until it has used it */
        if (__atomic_load_n(&s_go, __ATOMIC_ACQUIRE)) continue;
        for (i = 0; i < BLOCKS; i++) ready += s_block[i].status == NDSP_WBUF_DONE;
        if (ready == BLOCKS && s_blocks > BLOCKS) s_late++;
        while (s_block[next].status == NDSP_WBUF_DONE || s_block[next].status == NDSP_WBUF_FREE) {
            const u64 t = svcGetSystemTick();
            u64 spent;
            xd_sound_mix(s_pcm + next * XD_TICK_SAMPLES * 2);
            DSP_FlushDataCache(s_block[next].data_vaddr, XD_TICK_SAMPLES * 4);
            ndspChnWaveBufAdd(MIX, &s_block[next]);
            next = (next + 1) % BLOCKS;
            spent = svcGetSystemTick() - t;
            s_time_sum += spent;
            __atomic_fetch_add(&s_time_since, (u32)(spent / 64), __ATOMIC_RELAXED);
            if (spent > s_time_worst) s_time_worst = spent;
            s_blocks++;
        }
        refill_voices();
        update_music();
        if (s_starts) __atomic_store_n(&s_go, 1, __ATOMIC_RELEASE);
        if (xd_sound_waiting() < XD_TICKS_AHEAD) s_want();
    }
}

static unsigned s_result;
unsigned xd_out_result(void) { return s_result; }

static volatile int s_alive;
static void alive(void *unused) { (void)unused; s_alive = 1; }

static XdOutStart give_up(XdOutStart why)
{
    ndspSetCallback(NULL, NULL);
    ndspExit();
    if (s_pcm) linearFree(s_pcm);
    if (s_tails) linearFree(s_tails);
    s_pcm = NULL, s_tails = NULL;
    return why;
}

XdOutStart xd_out_start(void (*want_ticks)(void))
{
    int i;
    const Result r = ndspInit();
    s_result = 0;
    if (R_FAILED(r)) {
        /* libctru has looked for the file on the SD card and for what a launcher may have handed
         * over. It gives this one code when it has neither, or cannot read it. */
        s_result = (unsigned)r;
        return R_MODULE(r) == RM_DSP && R_SUMMARY(r) == RS_NOTFOUND ? XD_OUT_NO_PROGRAM : XD_OUT_REFUSED;
    }
    /* ndspInit also says yes when its own thread could not be made. The chip's frames tell: one
     * comes every 5 ms. */
    s_alive = 0;
    ndspSetCallback(alive, NULL);
    for (i = 0; i < 200 && !s_alive; i++) svcSleepThread(5 * 1000 * 1000LL);
    if (!s_alive) return give_up(XD_OUT_SILENT);
    ndspSetCallback(NULL, NULL);
    s_pcm = linearAlloc(BLOCKS * XD_TICK_SAMPLES * 4);
    s_tails = linearAlloc(CHANNELS * MUSIC_BUFS * 32);
    if (!s_pcm || !s_tails) return give_up(XD_OUT_MEMORY);
    memset(s_pcm, 0, BLOCKS * XD_TICK_SAMPLES * 4);
    memset(s_block, 0, sizeof s_block);
    for (i = 0; i < BLOCKS; i++) {
        s_block[i].data_vaddr = s_pcm + i * XD_TICK_SAMPLES * 2;
        s_block[i].nsamples = XD_TICK_SAMPLES;
    }
    s_want = want_ticks;
    s_quit = 0;
    LightEvent_Init(&s_wake, RESET_ONESHOT);
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    setup_channel(MIX, NDSP_FORMAT_STEREO_PCM16, NULL);
    ndspChnSetRate(MIX, 32000.0f);
    set_volume(MIX, 1.0f, 1.0f);
    s_core = xd_out_want_core;
    s_thread = threadCreate(run, NULL, STACK, xd_out_priority, s_core, false);
    if (!s_thread) {
        s_core = -2; /* the program's default core */
        s_thread = threadCreate(run, NULL, STACK, xd_out_priority, s_core, false);
    }
    if (!s_thread) return give_up(XD_OUT_THREAD);
    ndspSetCallback(frame, NULL);
    return XD_OUT_OK;
}

void xd_out_stop(void)
{
    if (!s_thread) return;
    s_quit = 1;
    LightEvent_Signal(&s_wake);
    threadJoin(s_thread, U64_MAX);
    threadFree(s_thread);
    s_thread = NULL;
    ndspSetCallback(NULL, NULL);
    ndspExit();
    linearFree(s_pcm);
    linearFree(s_tails);
    s_pcm = NULL, s_tails = NULL;
}

void xd_out_lock(void) { lock(); }
void xd_out_unlock(void) { unlock(); }

int xd_out_core(void) { return s_core; }
void xd_out_stats(XdOutStats *s)
{
    const double ms = 1000.0 / (double)SYSCLOCK_ARM11; /* the tick counter runs at the base clock */
    s->blocks = s_blocks;
    s->late = s_late;
    s->worst_ms_x100 = (unsigned)((double)s_time_worst * ms * 100.0);
    s->mean_ms_x100 = s_blocks ? (unsigned)((double)s_time_sum * ms * 100.0 / s_blocks) : 0;
}

unsigned xd_sound_time(void) {
    return (unsigned)((u64)__atomic_exchange_n(&s_time_since, 0, __ATOMIC_RELAXED) * 64 * 100000 / SYSCLOCK_ARM11);
}
