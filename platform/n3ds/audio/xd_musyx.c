/*
 * Takes the place of the four files at the bottom of the game's sound library that talk to
 * GameCube hardware: hw_dolphin.c (audio output and interrupts), hw_dspctrl.c (orders for the
 * sound chip), dsp_import.c (the chip's program) and hw_aramdma.c (sample memory). Do not
 * build those four. Everything above them is used as it is.
 *
 * The library's own logic runs as an interrupt on the game's thread (xd_system.h). Each run
 * writes 5 ms ticks into xd_sound.h's queue until it is full, and the sound thread mixes them.
 * So the library never waits for the mixer and the mixer never looks at the library's data,
 * except for the effect callback, which xd_out_lock guards.
 *
 * The console told the library where each voice was by reading it back from the chip. Here
 * the position is worked out from the pitch, which gives the same number, and is reported
 * REPORT_LATE ticks late: a stream's owner overwrites what it believes has been heard, and
 * the mixer may still be that far behind.
 *
 * Build it, and the rest of the library, with -include xd_musyx_types.h.
 *
 * Not supported, and stopped with a message if the game ever asks: more than one studio,
 * studio inputs, Dolby Pro Logic II, headphone (HRTF) mode, the compressor and virtual samples.
 * See docs/audio.md for what the game asks for.
 */
/* Ours first: one of the library's headers changes how later structures are packed. */
#include "xd_musyx.h"
#include "xd_out.h"
#include "xd_sound.h"
#include "xd_system.h"
#include <dolphin/ar.h>
#include <dolphin/os.h>
#include <string.h>

#include "musyx/platform.h"
#include "musyx/adsr.h"
#include "musyx/hardware.h"
#include "musyx/sal.h"
#include "musyx/stream.h"
#include "musyx/synth.h"

#if MUSY_VERSION != MUSY_VERSION_CHECK(2, 0, 3)
#error "Written for version 2.0.3 of the library, the one in Pokemon XD (USA)"
#endif

enum {
    REPORT_LATE = XD_TICKS_AHEAD + 8, /* the queue, plus what an output keeps in its buffers */
    /* bits of DSPvoice.changed */
    CH_PITCH = 0x08, CH_ADSR = 0x10, CH_BREAK = 0x20, CH_KEYOFF = 0x40,
    /* messages to the library */
    MSG_ENDED = 0, MSG_DROPPED = 1, MSG_VSAMPLE_START = 2, MSG_VSAMPLE_STOP = 3,
    ST_OFF = 0, ST_START = 1, ST_ON = 2,
    ITD_ON = (int)0x80000000
};

/* Globals the library's other files expect these files to define. */
DSPstudioinfo dspStudio[SAL_MAX_STUDIONUM];
DSPvoice *dspVoice;
SND_MESSAGE_CALLBACK salMessageCallback;
u32 dspHRTFOn;
u32 dspCompressorOn;

typedef struct {
    uint32_t pos, frac;           /* next input sample, and 1/65536ths of one */
    uint32_t pitch;               /* in force now */
    uint32_t past[REPORT_LATE];   /* pos at the start of the last ticks */
    u32      from;                /* where in sample memory it plays */
    int      ticks;               /* since the start, up to REPORT_LATE */
} Track;

static Track s_track[XD_VOICES];
static uint8_t s_cut[XD_VOICES];  /* stopped outside a tick: tell the mixer at the next one */
static SND_SOME_CALLBACK s_logic;
static xd_irq s_irq;
static int s_running;
static unsigned s_limit = XD_VOICES;
static uint32_t s_dropped;
static uint32_t s_made;           /* ticks written */
int xd_musyx_streams_on_chip;

void xd_musyx_set_voice_limit(unsigned n) { s_limit = n < 1 ? 1 : n > XD_VOICES ? XD_VOICES : n; }
uint32_t xd_musyx_dropped(void) { return s_dropped; }

/* ---- interrupts ------------------------------------------------------------------------- */

/* The library calls these in pairs from the game's thread, and may nest them. */
static unsigned s_irq_depth;
static BOOL s_irq_level;

void hwDisableIrq(void)
{
    if (s_irq_depth++ == 0) {
        s_irq_level = OSDisableInterrupts();
        xd_out_lock();
    }
}

void hwEnableIrq(void)
{
    if (s_irq_depth == 0) xd_fatal("The sound library let go of a lock it did not have");
    if (--s_irq_depth == 0) {
        xd_out_unlock();
        OSRestoreInterrupts(s_irq_level);
    }
}

/* The library starts with interrupts off and turns them on when its set-up is done. */
void hwInitIrq(void) { hwDisableIrq(); }
void hwExitIrq(void) {}

/* Only used around the parts of one logic run, which is already an interrupt here. Only the
 * sound thread has to be kept out. */
void hwIRQEnterCritical(void) { xd_out_lock(); }
void hwIRQLeaveCritical(void) { xd_out_unlock(); }

/* ---- output ----------------------------------------------------------------------------- */

static void effect(void *user, int bus, int32_t *l, int32_t *r, int32_t *s)
{
    DSPstudioinfo *st = &dspStudio[0];
    SND_AUX_CALLBACK f;
    (void)user;
    xd_out_lock();
    f = bus ? st->auxBHandler : st->auxAHandler;
    if (f) {
        SND_AUX_INFO info;
        info.data.bufferUpdate.left = (s32 *)l;
        info.data.bufferUpdate.right = (s32 *)r;
        info.data.bufferUpdate.surround = (s32 *)s;
        f(SND_AUX_REASON_BUFFERUPDATE, &info, bus ? st->auxBUser : st->auxAUser);
    }
    xd_out_unlock();
}

/* Runs on the game's thread. One call of s_logic makes one tick, or none while the library
 * is not ready yet. */
static void fill_queue(xd_irq *irq)
{
    (void)irq;
    while (s_running && xd_sound_waiting() < XD_TICKS_AHEAD) {
        const uint32_t made = s_made;
        s_logic();
        if (s_made == made) return;
    }
}

static void want_ticks(void) { xd_irq_post(&s_irq); }

bool salInitAi(SND_SOME_CALLBACK logic, u32 flags, u32 *rate)
{
    (void)flags;
    s_logic = logic;
    s_irq.run = fill_queue;
    synthInfo.numSamples = XD_SUB_SAMPLES;
    *rate = 32000;
    xd_sound_init(xd_out_chip(), effect, NULL);
    return TRUE;
}

bool salInitDsp(u32 flags)
{
    (void)flags;
    s_running = 1;
    /* The library would leave the game with half a sound system, so a failure is said here. */
    switch (xd_out_start(want_ticks)) {
    case XD_OUT_OK:
        xd_progress_line("sound", "the chip runs and the mixer has its thread");
        return TRUE;
    case XD_OUT_NO_PROGRAM:
        xd_fatal("The 3DS sound chip needs its own program, and sdmc:/3ds/dspfirm.cdc is missing or can't be read. "
                 "A DSP dumping tool makes it from your own console. (Result %08X)", xd_out_result());
    case XD_OUT_REFUSED:
        xd_fatal("The 3DS sound chip did not start. (Result %08X)", xd_out_result());
    case XD_OUT_MEMORY:
        xd_fatal("There is no memory left for the sound's buffers");
    case XD_OUT_THREAD:
        xd_fatal("The thread that mixes the sound could not be started");
    case XD_OUT_SILENT:
        xd_fatal("The 3DS sound chip was started, but it does not run");
    }
    return FALSE;
}

bool salStartAi(void) { want_ticks(); return TRUE; }
bool salExitDsp(void)
{
    s_running = 0;
    xd_out_unlock(); /* held by hwExit, and the sound thread may be waiting for it */
    xd_out_stop();
    xd_out_lock();
    return TRUE;
}
bool salExitAi(void) { return TRUE; }
void *salAiGetDest(void) { return NULL; } /* the mixer has its own buffers */

/* main() opens the audio output before the library starts. xd_out_start does it here. */
void AIInit(u8 *stack) { (void)stack; }

/* ---- the reverb ------------------------------------------------------------------------- */

/* The library's own, compiled from the player's checkout like the rest. effect() runs it on the
 * sound thread with the lock held, while the game sets it up, changes it (which frees its memory
 * and makes it again) and takes it down. The library has no lock there, because on the console
 * all of it ran on one processor. So xd_musyx_types.h renames those three, and the game gets
 * these. */
#undef sndAuxCallbackPrepareReverbHI
#undef sndAuxCallbackUpdateSettingsReverbHI
#undef sndAuxCallbackShutdownReverbHI
typedef bool (*ReverbStep)(SND_AUX_REVERBHI *rev);

static bool alone_with_reverb(ReverbStep step, SND_AUX_REVERBHI *rev, int off_after)
{
    bool ok;
    xd_out_lock();
    ok = step(rev);
    /* With settings out of range the library makes no buffers, and would run on none. */
    if (off_after || !ok) rev->tempDisableFX = TRUE;
    xd_out_unlock();
    return ok;
}

bool sndAuxCallbackPrepareReverbHI(SND_AUX_REVERBHI *rev) { return alone_with_reverb(xd_library_reverb_prepare, rev, 0); }
bool sndAuxCallbackUpdateSettingsReverbHI(SND_AUX_REVERBHI *rev) { return alone_with_reverb(xd_library_reverb_update, rev, 0); }
bool sndAuxCallbackShutdownReverbHI(SND_AUX_REVERBHI *rev) { return alone_with_reverb(xd_library_reverb_shutdown, rev, 1); }

/* ---- studios ---------------------------------------------------------------------------- */

void salActivateStudio(u8 studio, u32 is_master, SND_STUDIO_TYPE type)
{
    DSPstudioinfo *st = &dspStudio[studio];
    if (studio != 0) xd_fatal("Sound studio %d was asked for, only one is supported", studio);
    if (type != SND_STUDIO_TYPE_STD) xd_fatal("Pro Logic II sound is not supported");
    memset(st, 0, sizeof *st);
    st->state = 1;
    st->isMaster = (u8)is_master;
    st->type = type;
}
void salDeactivateStudio(u8 studio) { dspStudio[studio].state = 0; }

bool salAddStudioInput(DSPstudioinfo *st, SND_STUDIO_INPUT *in)
{
    (void)st, (void)in;
    XD_MISSING("connecting one sound studio to another");
}
bool salRemoveStudioInput(DSPstudioinfo *st, SND_STUDIO_INPUT *in) { (void)st, (void)in; return FALSE; }

void salInitHRTFBuffer(void)
{
    if (dspHRTFOn) XD_MISSING("headphone surround");
}

bool salInitDspCtrl(u8 voices, u8 studios, u32 dpl2)
{
    int i;
    if (voices > XD_VOICES) return FALSE;
    salNumVoices = voices;
    salMaxStudioNum = studios;
    dspVoice = salMalloc(voices * sizeof *dspVoice);
    if (!dspVoice) return FALSE;
    memset(dspVoice, 0, voices * sizeof *dspVoice);
    memset(dspStudio, 0, sizeof dspStudio);
    memset(s_track, 0, sizeof s_track);
    memset(s_cut, 0, sizeof s_cut);
    for (i = 0; i < voices; i++) {
        DSPvoice *v = &dspVoice[i];
        v->lastUpdate.pitch = v->lastUpdate.vol = v->lastUpdate.volA = v->lastUpdate.volB = 0xFF;
        v->virtualSampleID = 0xFFFFFFFF;
    }
    salActivateStudio(0, TRUE, dpl2 ? SND_STUDIO_TYPE_DPL2 : SND_STUDIO_TYPE_STD);
    return TRUE;
}

bool salExitDspCtrl(void)
{
    salFree(dspVoice);
    dspVoice = NULL;
    return TRUE;
}

/* ---- voices ----------------------------------------------------------------------------- */

u32 salSynthSendMessage(DSPvoice *v, u32 message)
{
    return salMessageCallback ? salMessageCallback(message, v->mesgCallBackUserValue) : 0;
}

void salActivateVoice(DSPvoice *v, u8 studio)
{
    if (studio != 0) xd_fatal("A sound was started on studio %d, only one is supported", studio);
    if (v->state != ST_OFF) {
        salDeactivateVoice(v);
        v->changed[0] |= CH_BREAK; /* the library looks at this to tell a virtual sample's owner */
    }
    v->postBreak = v->startupBreak = 0;
    v->studio = studio;
    v->state = ST_START;
}

void salDeactivateVoice(DSPvoice *v)
{
    if (v->state == ST_ON) {
        s_cut[v - dspVoice] = 1;
        /* A stream's buffer may be refilled for the next piece of music at once. */
        if (v->smp_info.compType == 4) xd_sound_cancel((int)(v - dspVoice));
    }
    v->state = ST_OFF;
}

void salReconnectVoice(DSPvoice *v, u8 studio)
{
    if (studio != 0) xd_fatal("A sound was moved to studio %d, only one is supported", studio);
    v->studio = studio;
}

static int is_adpcm(const DSPvoice *v)
{
    return v->smp_info.compType == 0 || v->smp_info.compType == 1 || v->smp_info.compType == 4 ||
           v->smp_info.compType == 5;
}

/* The chip's address of a sample: it counts in nibbles for ADPCM, in words for 16-bit. */
static u32 address_of(const DSPvoice *v, uint32_t sample)
{
    const u32 a = (u32)v->smp_info.addr;
    if (is_adpcm(v)) return a * 2 + xd_adpcm_sample_to_nibble(sample);
    return v->smp_info.compType == 3 ? a + sample : a / 2 + sample;
}

static void copy_coefs(XdAdpcmCoefs *out, const s16 in[8][2])
{
    int i;
    for (i = 0; i < 8; i++) {
        out->c[i][0] = MD16S(in[i][0]);
        out->c[i][1] = MD16S(in[i][1]);
    }
}

/* Describes the voice's sample for the mixer. Returns the first sample to play. */
static uint32_t describe(const DSPvoice *v, XdSoundOp *o)
{
    const SAMPLE_INFO *i = &v->smp_info;
    XdWave *w = &o->w;
    const u32 a = (u32)i->addr;
    uint32_t start = 0;
    uint32_t bytes;

    w->length = i->length;
    w->loop_start = i->loop;
    w->loop_length = i->loopLength;
    switch (i->compType) {
    case 0: {
        const SNDADPCMinfo *d = i->extraData;
        copy_coefs(&o->coefs, d->coefTab);
        /* The library's Y0 is the older of the two and Y1 the newer. */
        w->loop_state.h2 = MD16S(d->loopY0);
        w->loop_state.h1 = MD16S(d->loopY1);
        break;
    }
    case 4: /* a stream's ring: the decoder carries on across the wrap */
        copy_coefs(&o->coefs, ((const SNDADPCMinfo *)i->extraData)->coefTab);
        w->ring = 1;
        break;
    case 1: { /* has the decoder's state for every frame, so it can start inside */
        const DSPADPCMplusInfo *d = i->extraData;
        const uint32_t frame = (i->offset + 13) / 14;
        copy_coefs(&o->coefs, d->coefTab);
        w->loop_state.h2 = MD16S(d->loopY0);
        w->loop_state.h1 = MD16S(d->loopY1);
        w->start_state.h2 = MD16S(d->blk[frame].Y0);
        w->start_state.h1 = MD16S(d->blk[frame].Y1);
        start = frame * 14;
        break;
    }
    case 2:
        w->format = XD_FMT_PCM16BE;
        start = i->offset;
        break;
    case 3:
        w->format = XD_FMT_PCM8;
        start = i->offset;
        break;
    default:
        xd_fatal("Sound sample of unknown kind %d", i->compType);
    }
    w->start = start;
    bytes = w->loop_length ? w->loop_start + w->loop_length : w->length;
    bytes = is_adpcm(v) ? xd_adpcm_bytes(bytes) : i->compType == 2 ? bytes * 2 : bytes;
    if (a > XD_ARAM_SIZE || bytes > XD_ARAM_SIZE - a)
        xd_fatal("Sound sample outside sample memory: %08X + %X", (unsigned)a, (unsigned)bytes);
    w->data = xd_aram() + a;
    return start;
}

/* Moves the library's idea of the position on by one fifth of a tick. */
static void advance(const DSPvoice *v, Track *k)
{
    const uint64_t to = ((uint64_t)k->pos << 16 | k->frac) + (uint64_t)k->pitch * XD_SUB_SAMPLES;
    k->pos = (uint32_t)(to >> 16);
    k->frac = (uint32_t)to & 0xFFFF;
    if (v->smp_info.loopLength) {
        const uint32_t end = v->smp_info.loop + v->smp_info.loopLength;
        if (k->pos >= end) k->pos = v->smp_info.loop + (k->pos - end) % v->smp_info.loopLength;
    }
}

static void end_voice(DSPvoice *v, u32 message)
{
    salSynthSendMessage(v, message);
    salDeactivateVoice(v);
}

/* A voice that is about to be heard for the first time. Returns 0 if it never will be. */
static int first_tick(DSPvoice *v, Track *k, XdSoundOp *o)
{
    v->virtualSampleID = 0xFFFFFFFF;
    if (adsrSetup(&v->adsr)) {
        end_voice(v, MSG_ENDED);
        return 0;
    }
    if (v->smp_info.compType == 5 || v->smp_info.compType == 6) {
        /* What the library does when nobody supplies the sample: give the voice up. */
        v->vSampleInfo.loopBufferLength = 0;
        v->virtualSampleID = salSynthSendMessage(v, MSG_VSAMPLE_START);
        if (v->vSampleInfo.loopBufferLength) XD_MISSING("virtual samples");
        end_voice(v, MSG_DROPPED);
        return 0;
    }
    k->pos = describe(v, o);
    k->from = (u32)v->smp_info.addr;
    k->frac = 0;
    k->ticks = 0;
    k->past[0] = k->pos;
    o->start = 1;
    o->want_chip = 0; /* see xd_musyx.h */
    if (v->smp_info.compType == 4 && xd_musyx_streams_on_chip) o->want_chip = 1;
    return 1;
}

static void voice_tick(XdSoundTick *tick, DSPvoice *v)
{
    const int n = (int)(v - dspVoice);
    Track *k = &s_track[n];
    XdSoundOp *o;
    int s, first = 0, done, i;

    if (v->postBreak || (v->changed[0] & CH_BREAK)) {
        if (v->virtualSampleID != 0xFFFFFFFF) salSynthSendMessage(v, MSG_VSAMPLE_STOP);
        if (v->state != ST_START || v->startupBreak) {
            salDeactivateVoice(v);
            v->startupBreak = 0;
        }
    }
    if (s_cut[n]) {
        s_cut[n] = 0;
        xd_sound_op(tick, n)->stop = 1;
    }
    if (v->state == ST_OFF) return;

    o = xd_sound_op(tick, n);
    if (v->state == ST_START) {
        if (!first_tick(v, k, o)) { tick->ops--; return; }
        first = v->singleOffset;
        v->state = ST_ON;
    } else {
        if ((!v->smp_info.loopLength && k->pos >= v->smp_info.length) ||
            ((v->changed[0] & CH_ADSR) && adsrSetup(&v->adsr))) {
            end_voice(v, MSG_ENDED);
            s_cut[n] = 0;
            o->stop = 1;
            return;
        }
        if (k->ticks < REPORT_LATE) k->ticks++;
    }
    /* past[] is a ring that starts at the voice's first tick */
    for (i = REPORT_LATE - 1; i > 0; i--) k->past[i] = k->past[i - 1];
    k->past[0] = k->pos;
    v->currentAddr = address_of(v, k->past[k->ticks < REPORT_LATE ? k->ticks : REPORT_LATE - 1]);

    o->play = 1;
    o->delay_on = (v->flags & (u32)ITD_ON) != 0;
    o->delay_l = (uint8_t)v->itdShiftL;
    o->delay_r = (uint8_t)v->itdShiftR;
    o->t.vol[XD_BUS_L] = v->volL;
    o->t.vol[XD_BUS_R] = v->volR;
    o->t.vol[XD_BUS_S] = v->volS;
    o->t.vol[XD_AUXA_L] = v->volLa;
    o->t.vol[XD_AUXA_R] = v->volRa;
    o->t.vol[XD_AUXA_S] = v->volSa;
    o->t.vol[XD_AUXB_L] = v->volLb;
    o->t.vol[XD_AUXB_R] = v->volRb;
    o->t.vol[XD_AUXB_S] = v->volSb;
    o->t.lp_on = v->filter.on != 0;
    o->t.lp_a = v->filter.coefA;
    o->t.lp_b = v->filter.coefB;
    o->t.first_sub = first;
    o->t.subs = XD_SUBS;

    done = 0;
    for (s = first; s < XD_SUBS; s++) {
        u16 level, step;
        if (done) { o->t.subs = s; break; }
        if (s > first && (v->changed[s] & CH_BREAK)) {
            adsrStartRelease(&v->adsr, 10); /* a quick fade, then off at the next tick */
            v->postBreak = 1;
        } else if (!v->postBreak) {
            if (v->changed[s] & CH_KEYOFF) adsrRelease(&v->adsr);
            if (v->changed[s] & CH_PITCH) k->pitch = v->pitch[s];
        }
        done = adsrHandle(&v->adsr, &level, &step);
        o->t.env[s] = level;
        o->t.env_step[s] = (int16_t)step;
        /* rate type 2 plays the sample as it is */
        o->t.pitch[s] = v->srcTypeSelect == 2 ? 0x10000 : k->pitch;
        {
            const uint32_t keep = k->pitch;
            k->pitch = o->t.pitch[s];
            advance(v, k);
            k->pitch = keep;
        }
    }
    if (done) {
        end_voice(v, MSG_ENDED);
        s_cut[n] = 0;
        o->stop = 1;
    }
}

/* The library would run out of chip time and drop the least important voices. The same is
 * done here for a set number of voices, so a slow scene loses its quietest claims first. */
static void drop_least_important(void)
{
    for (;;) {
        int i, on = 0, worst = -1;
        for (i = 0; i < salNumVoices; i++)
            if (dspVoice[i].state != ST_OFF) {
                on++;
                if (worst < 0 || dspVoice[i].prio < dspVoice[worst].prio) worst = i;
            }
        if (on <= (int)s_limit) return;
        s_dropped++;
        salDeactivateVoice(&dspVoice[worst]);
        salSynthSendMessage(&dspVoice[worst], MSG_DROPPED);
    }
}

void salCtrlDsp(s16 *dest)
{
    XdSoundTick *t = xd_sound_begin();
    int i;
    (void)dest;
    if (!t) xd_fatal("The sound library ran with no room for its output");
    if (dspCompressorOn) XD_MISSING("the sound compressor");
    if (s_limit < XD_VOICES) drop_least_important();
    for (i = 0; i < salNumVoices; i++) voice_tick(t, &dspVoice[i]);
    xd_sound_effects((dspStudio[0].auxAHandler ? 1u : 0u) | (dspStudio[0].auxBHandler ? 2u : 0u));
    xd_sound_commit();
    s_made++;
}

/* The effects run in the mixer, on the sends they belong to: see effect(). */
void salHandleAuxProcessing(void) {}

/* ---- sample memory ---------------------------------------------------------------------- */

/* Sample memory is ordinary memory here (xd_aram), so a transfer is a copy. Samples are
 * stacked from the bottom, stream buffers taken from the top. */
enum { STREAMS = 64, ALIGN = 32, RESERVED = 0x500 /* the console kept silence here */ };

static u32 s_top;
static struct { u32 at, size; } s_stream[STREAMS]; /* size 0 = free */
static ARAMUploadCallback s_supply;
static u32 s_supply_size;

static u32 round_up(u32 n) { return (n + ALIGN - 1) & ~(u32)(ALIGN - 1); }

static u32 lowest_stream(void)
{
    u32 low = s_top;
    int i;
    for (i = 0; i < STREAMS; i++)
        if (s_stream[i].size && s_stream[i].at < low) low = s_stream[i].at;
    return low;
}

void aramInit(u32 length)
{
    const u32 base = ARGetBaseAddress();
    s_top = base + length;
    if (s_top > ARGetSize()) s_top = ARGetSize();
    if (s_top <= base + RESERVED) xd_fatal("The game gave its sound library too little memory (%u bytes)", (unsigned)length);
    memset(xd_aram() + base, 0, RESERVED);
    memset(s_stream, 0, sizeof s_stream);
    s_supply = NULL;
}
void aramExit(void) {}
unsigned long aramGetZeroBuffer(void) { return ARGetBaseAddress(); }
unsigned long aramGetFirstUserAddress(void) { return ARGetBaseAddress() + RESERVED; }
unsigned long aramGetUserBytes(unsigned long all) { return all - RESERVED; }
void aramSyncTransferQueue(void) {} /* nothing is ever left waiting */

void aramUploadData(void *mram, u32 aram, u32 len, u32 urgent, void (*done)(size_t), u32 user)
{
    (void)urgent;
    if (aram > XD_ARAM_SIZE || len > XD_ARAM_SIZE - aram)
        xd_fatal("Sound data sent outside sample memory: %08X + %X", (unsigned)aram, (unsigned)len);
    memcpy(xd_aram() + aram, mram, len);
    /* The console called back later, from an interrupt. Only virtual samples ask for it. */
    if (done) XD_MISSING("a call when a sound transfer ends");
    (void)user;
}

void aramSetUploadCallback(ARAMUploadCallback supply, u32 size)
{
    s_supply = supply;
    s_supply_size = round_up(size);
    if (supply && s_supply_size < ARQGetChunkSize()) s_supply_size = ARQGetChunkSize();
}

/* Samples live in areas, each filled from its bottom. The first area shares its top with the
 * stream buffers. */
u32 aramGetAvailableBytes(ARAMInfo *area)
{
    const u32 top = area->aramBase == aramGetFirstUserAddress() ? lowest_stream() : area->aramTop;
    return top - area->aramWrite;
}

void *aramStoreData(void *src, u32 len, ARAMInfo *area)
{
    const u32 at = area->aramWrite;
    u32 done = 0;
    len = round_up(len);
    if (len > aramGetAvailableBytes(area)) xd_fatal("Sound samples do not fit: %u bytes more", (unsigned)len);
    area->aramWrite += len;
    if (!s_supply) {
        aramUploadData(src, at, len, 0, NULL, 0);
        return (void *)at;
    }
    /* The owner hands the data over a piece at a time. */
    while (done < len) {
        const u32 n = len - done < s_supply_size ? len - done : s_supply_size;
        aramUploadData(s_supply((u32)src + done, n), at + done, n, 0, NULL, 0);
        done += n;
    }
    return (void *)at;
}

void aramRemoveData(void *aram, u32 len, ARAMInfo *area)
{
    int i;
    area->aramWrite -= round_up(len);
    for (i = 0; i < salNumVoices; i++)
        if (s_track[i].from >= (u32)aram && s_track[i].from < (u32)aram + len) xd_sound_cancel(i);
    if (area->aramWrite != (u32)aram) xd_fatal("Sound samples were removed in the wrong order");
}

u8 aramAllocateStreamBuffer(u32 len)
{
    const u32 used = dataARAMDefaultGetInfo()->aramWrite;
    int i, free_slot = -1;
    u32 at = s_top;
    len = round_up(len);
    if (!len) return 0xFF;
    for (i = 0; i < STREAMS; i++)
        if (!s_stream[i].size && free_slot < 0) free_slot = i;
    if (free_slot < 0) return 0xFF;
    /* Slide down past every buffer in the way. Each pass passes at least one. */
    for (i = 0; i < STREAMS; i++)
        if (s_stream[i].size && at < s_stream[i].at + s_stream[i].size + len &&
            s_stream[i].at < at) {
            at = s_stream[i].at;
            i = -1;
        }
    if (at < used || at - used < len) return 0xFF;
    s_stream[free_slot].at = at - len;
    s_stream[free_slot].size = len;
    return (u8)free_slot;
}

size_t aramGetStreamBufferAddress(u8 id, size_t *len)
{
    if (id >= STREAMS || !s_stream[id].size) xd_fatal("A sound stream used a buffer it does not have (%d)", id);
    if (len) *len = s_stream[id].size;
    return s_stream[id].at;
}

void aramFreeStreamBuffer(u8 id)
{
    if (id >= STREAMS) xd_fatal("A sound stream gave back a buffer it does not have (%d)", id);
    s_stream[id].size = 0;
}
