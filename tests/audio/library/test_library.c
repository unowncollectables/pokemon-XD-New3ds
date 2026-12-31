/*
 * Runs the game's real sound library, from your own checkout of the decomp, on top of
 * xd_musyx.c and the port's system layer, and listens to what comes out. All sound is made
 * here. A 32-bit program, because the library keeps addresses in 32-bit numbers, as it will on
 * the 3DS.
 */
#include <dolphin/ar.h>
#include <dolphin/os.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adpcm_encode.h"
#include "fake_disc.h"
#include "test.h"
#include "xd_musyx.h"
#include "xd_out.h"
#include "xd_sound.h"
#include "xd_system.h"
#include "musyx/musyx.h"
#include "musyx/hardware.h"
#include "musyx/dspvoice.h"

/* The names the game calls, which take the lock (see xd_musyx_types.h). */
#undef sndAuxCallbackPrepareReverbHI
#undef sndAuxCallbackUpdateSettingsReverbHI
#undef sndAuxCallbackShutdownReverbHI
bool sndAuxCallbackPrepareReverbHI(SND_AUX_REVERBHI *rev);
bool sndAuxCallbackUpdateSettingsReverbHI(SND_AUX_REVERBHI *rev);
bool sndAuxCallbackShutdownReverbHI(SND_AUX_REVERBHI *rev);

/* Says what was found, then stops if it is wrong. */
#define SHOW(ok, ...) do { char text_[300]; const int ok_ = (ok) != 0; snprintf(text_, sizeof text_, __VA_ARGS__); t_print("  "); t_print(text_); t_print("\n"); CHECK(ok_); } while (0)

/* ---- in place of the sound chip's output -------------------------------------------------- */

static void (*want)(void);
static int locks;
const XdChip *xd_out_chip(void) { return NULL; }
int xd_out_start(void (*w)(void)) { want = w; return 0; }
void xd_out_stop(void) { want = NULL; }
void xd_out_lock(void) { locks++; }
void xd_out_unlock(void) { if (--locks < 0) t_stop("FAILED: lock given back twice", 1); }
static int interrupts_on(void) { const BOOL was = OSDisableInterrupts(); OSRestoreInterrupts(was); return was; }

/* ---- running ------------------------------------------------------------------------------ */

enum { KEEP = 32000 * 40 };
static int16_t *heard; /* everything played since the last rewind, stereo */
static uint32_t heard_n;
static unsigned wobble = 1;

/* Plays n ticks. The game's thread gets a turn after an uneven number of them, up to what the
 * queue is meant to cover. */
static void play(int n)
{
    while (n > 0) {
        int k = 1 + (int)((wobble = wobble * 1103515245u + 12345u) >> 16) % (XD_TICKS_AHEAD - 1);
        if (k > n) k = n;
        xd_irq_poll();
        n -= k;
        while (k--) {
            if (heard_n + XD_TICK_SAMPLES > KEEP) heard_n = 0;
            xd_sound_mix(heard + 2 * heard_n);
            heard_n += XD_TICK_SAMPLES;
            want();
        }
    }
}
static uint32_t gaps(void) { XdSoundStats s; xd_sound_stats(&s); return s.starved; }
static void rewind_tape(void) { heard_n = 0; }

static double level(uint32_t from, uint32_t to, int side)
{
    double e = 0;
    uint32_t i;
    for (i = from; i < to; i++) e += (double)heard[2 * i + side] * heard[2 * i + side];
    return sqrt(e / (to - from));
}

/* ---- made-up data, in the console's byte order --------------------------------------------- */

static uint8_t *w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; return p + 2; }
static uint8_t *w32(uint8_t *p, unsigned v) { return w16(w16(p, v >> 16), v); }

/* ---- 1: a stereo music stream, fed the way the game feeds it --------------------------------- */

enum { RING = 0x8000 / 8 * 14, SONG = RING * 6 };
static int16_t *song[2], *song_ref[2];
static uint8_t *song_data[2], *ring[2];
static XdAdpcmCoefs song_coefs[2];
static uint32_t fed[2];
static int refills;

static u32 feed(void *a, u32 na, void *b, u32 nb, u32 side)
{
    const uint32_t n = (na + nb) / 14 * 14;
    void *to[2] = { a, b };
    u32 len[2] = { na, nb };
    int i;
    if (!a) return 0;
    for (i = 0; i < 2; i++) {
        const uint32_t part = i == 0 ? (na < n ? na : n) : n - (na < n ? na : n);
        (void)len;
        if (!part) continue;
        if (fed[side] + part > SONG) return 0;
        memcpy(to[i], song_data[side] + fed[side] / 14 * 8, xd_adpcm_bytes(part));
        fed[side] += part;
    }
    refills++;
    return n;
}

static void make_song(void)
{
    int c;
    uint32_t i;
    for (c = 0; c < 2; c++) {
        XdAdpcmState st = { 0, 0 };
        song[c] = malloc(SONG * 2);
        song_ref[c] = malloc(SONG * 2);
        song_data[c] = malloc(xd_adpcm_bytes(SONG));
        for (i = 0; i < SONG; i++) {
            const double t = i / 32000.0;
            song[c][i] = (int16_t)(9000 * sin(2 * M_PI * (c ? 330 : 220) * t) * (0.6 + 0.4 * sin(2 * M_PI * 0.7 * t + c)));
        }
        enc_adpcm(song[c], SONG, song_data[c], &song_coefs[c]);
        xd_adpcm_decode(song_ref[c], song_data[c], 0, SONG, &song_coefs[c], &st);
    }
}

static void test_stream(void)
{
    SND_ADPCMSTREAM_INFO info[2];
    u32 id;
    int c, k;
    uint32_t i, first = 0, wrong = 0, n;
    int va = -1, vb = -1;
    const uint32_t g = gaps();
    for (c = 0; c < 2; c++) {
        for (k = 0; k < 8; k++) {
            info[c].coefTab[k][0] = song_coefs[c].c[k][0]; /* a stream's owner gives plain numbers */
            info[c].coefTab[k][1] = song_coefs[c].c[k][1];
        }
        if (!ring[c]) ring[c] = malloc(0x8000);
        memcpy(ring[c], song_data[c], 0x8000);
        fed[c] = RING;
    }
    refills = 0;
    rewind_tape();
    id = sndStreamAllocStereo(255, ring[0], ring[1], RING, 32000, 127, 64, 0, 0, 0, 0,
                              SND_STREAM_ADPCM | SND_STREAM_INACTIVE, feed, 0, 1, &info[0], &info[1]);
    SHOW(id != 0xFFFFFFFF, "stereo stream made");
    SHOW(sndStreamActivate(id), "and started");
    play(1700); /* 8.5 seconds, more than four times round the ring */
    for (k = 0; k < XD_VOICES; k++)
        if (dspVoice[k].state == 2 && dspVoice[k].smp_info.compType == 4) { if (va < 0) va = k; else vb = k; }
    SHOW(va >= 0 && vb >= 0, "two voices play it");
    if (dspVoice[va].volL < dspVoice[va].volR) { k = va; va = vb; vb = k; }
    while (first < heard_n && !heard[2 * first] && !heard[2 * first + 1]) first++;
    n = heard_n - first;
    if (n > SONG) n = SONG;
    /* find the exact shift within a tick or so, then every sample has to agree */
    {
        int shift, best = 0;
        uint32_t best_wrong = ~0u;
        for (shift = -8; shift <= 8; shift++) {
            wrong = 0;
            for (i = 16; i < n - 16; i++) {
                const int a = song_ref[0][(int)i + shift], b = song_ref[1][(int)i + shift];
                const int l = (((a * dspVoice[va].volL) >> 7) + ((b * dspVoice[vb].volL) >> 7)) >> 8;
                const int r = (((a * dspVoice[va].volR) >> 7) + ((b * dspVoice[vb].volR) >> 7)) >> 8;
                wrong += heard[2 * (first + i)] != l || heard[2 * (first + i) + 1] != r;
                if (wrong > 1000 && best_wrong != ~0u) break;
            }
            if (wrong < best_wrong) { best_wrong = wrong; best = shift; }
        }
        SHOW(best_wrong == 0 && n > 4 * RING, "%u stereo samples, %u times round the ring, %u wrong (volume %u, shift %d)",
              n, n / RING, best_wrong, dspVoice[va].volL, best);
    }
    SHOW(refills > 8 && gaps() == g, "%d refills, no gaps", refills);
    /* stop, and at once put other data where it was playing from, as a new song would */
    {
        const uint32_t at = heard_n;
        uint32_t loud = 0;
        sndStreamFree(id);
        play(60);
        for (i = at; i < heard_n; i++) if ((uint32_t)abs(heard[2 * i]) > loud) loud = (uint32_t)abs(heard[2 * i]);
        SHOW(loud < 9500 && level(heard_n - 3200, heard_n, 0) == 0, "stopped, loudest sample after it %u", loud);
    }
}

/* ---- 2: sound effects through the whole library ------------------------------------------------ */

enum { SHORT = 5000, LONG = 6997, LONG_LOOP = 1997, HZ_SHORT = 500, HZ_LONG = 400 };

static uint8_t *project, *pool, *sdir, *samples;

static uint8_t *step(uint8_t *p, unsigned a, unsigned b) { return w32(w32(p, a), b); }

static void make_group(void)
{
    uint8_t *p, *q, *x;
    static int16_t a[SHORT], b[LONG];
    XdAdpcmCoefs ca, cb;
    XdAdpcmState st = { 0, 0 };
    int i;
    for (i = 0; i < SHORT; i++) a[i] = (int16_t)(12000 * sin(2 * M_PI * HZ_SHORT * i / 32000.0) * (i < SHORT - 800 ? 1 : (SHORT - i) / 800.0));
    for (i = 0; i < LONG; i++) b[i] = (int16_t)(8000 * sin(2 * M_PI * HZ_LONG * i / 16000.0));
    samples = malloc(0x4000);
    samples += -(uintptr_t)samples & 31;
    enc_adpcm(a, SHORT, samples, &ca);
    enc_adpcm(b, LONG, samples + 0x1000, &cb);
    { int16_t t[LONG]; xd_adpcm_decode(t, samples + 0x1000, 0, LONG_LOOP, &cb, &st); }

    /* directory: two samples, an end mark, then what the decoder needs */
    p = sdir = malloc(0x200);
    memset(p, 0, 0x200);
#define ENTRY(id, off, rate, len, loop, looplen, extra) \
    p = w32(w32(w32(w32(w32(w32(w32(w16(w16(p, id), 0), off), 0), 60u << 24 | (rate)), len), loop), looplen), extra)
    ENTRY(1, 0, 32000, SHORT, 0, 0, 0x80);
    ENTRY(2, 0x1000, 16000, LONG, LONG_LOOP, LONG - LONG_LOOP, 0xC0);
    w16(p, 0xFFFF);
    for (q = sdir + 0x80, i = 0; i < 2; i++, q = sdir + 0xC0) {
        const XdAdpcmCoefs *c = i ? &cb : &ca;
        const uint8_t *d = samples + (i ? 0x1000 : 0);
        int k;
        x = w16(q, 8);
        *x++ = d[0];
        *x++ = i ? d[LONG_LOOP / 14 * 8] : d[0];
        x = w16(x, i ? (uint16_t)st.h2 : 0);
        x = w16(x, i ? (uint16_t)st.h1 : 0);
        for (k = 0; k < 8; k++) x = w16(w16(x, (uint16_t)c->c[k][0]), (uint16_t)c->c[k][1]);
    }

    /* two programs: play a sample and wait for its end; play one and wait for the key to go up */
    p = pool = malloc(0x200);
    memset(p, 0, 0x200);
    w32(w32(w32(w32(p, 0x10), 0x100), 0x100), 0x100);
    w32(pool + 0x100, 0xFFFFFFFF);
    p = pool + 0x10;
    for (i = 0; i < 2; i++) {
        w16(w16(w32(p, 0x40), (unsigned)(i + 1)), 0);
        q = step(p + 8, 0x10 | (unsigned)(i + 1) << 8, 0);
        q = step(q, 4 | (i ? 0x01u << 8 : 0x01u << 24), 0xFFFF0100);
        if (i) q = step(q, 0x12, 0); /* let the sound go too, or the loop plays on for ever */
        step(q, 0, 0);
        p += 0x40;
    }
    w32(p, 0xFFFFFFFF);

    /* project: one group of effects */
    p = project = malloc(0x100);
    memset(p, 0, 0x100);
    w32(w32(w32(w32(w32(w32(w16(w16(w32(p, 0x80), 7), 1), 0x40), 0x50), 0x60), 0x60), 0x60), 0x64);
    w16(w16(w16(p + 0x40, 1), 2), 0xFFFF);
    w16(w16(w16(p + 0x50, 1), 2), 0xFFFF);
    w16(p + 0x60, 0xFFFF);
    q = w16(w16(p + 0x64, 2), 0);
    for (i = 0; i < 2; i++) {
        q = w16(w16(q, (unsigned)(100 + i)), (unsigned)(i + 1));
        *q++ = 64; *q++ = 100; *q++ = 127; *q++ = 64; *q++ = 60; *q++ = 31;
    }
    w32(p + 0x80, 0xFFFFFFFF);
}

static double pitch_of(uint32_t from, uint32_t to)
{
    uint32_t i, n = 0, a = 0, b = 0;
    for (i = from + 1; i < to; i++)
        if (heard[2 * i - 2] < 0 && heard[2 * i] >= 0) { if (!n) a = i; b = i; n++; }
    return n > 1 ? (n - 1) * 32000.0 / (b - a) : 0;
}

static void test_effects(void)
{
    const uint32_t g = gaps();
    u32 id;
    uint32_t i, first, last, up;
    SHOW(sndPushGroup(project, 7, samples, sdir, pool), "made-up group loaded");
    play(20);
    rewind_tape();
    id = sndFXStartEx(100, 127, 64, 0);
    SHOW(id != 0xFFFFFFFF && sndFXCheck(id) != 0xFFFFFFFF, "effect started");
    play(60);
    for (first = 0; first < heard_n && !heard[2 * first]; first++) {}
    for (last = heard_n; last > first && abs(heard[2 * last - 2]) < 2; last--) {}
    SHOW(abs((int)(last - first) - SHORT) < 40, "it lasted %u samples of %d", last - first, SHORT);
    SHOW(fabs(pitch_of(first, first + 3200) - HZ_SHORT) < 1, "pitch %.1f Hz of %d", pitch_of(first, first + 3200), HZ_SHORT);
    SHOW(sndFXCheck(id) == 0xFFFFFFFF, "the library saw it end");

    rewind_tape();
    id = sndFXStartEx(101, 127, 0, 0);
    play(400);
    SHOW(sndFXCheck(id) != 0xFFFFFFFF, "looped effect still on after two seconds");
    SHOW(fabs(pitch_of(6400, heard_n - 400) - HZ_LONG) < 2, "a 16 kHz sample at %.1f Hz of %d", pitch_of(6400, heard_n - 400), HZ_LONG);
    SHOW(level(6400, heard_n, 0) > 5 * level(6400, heard_n, 1) + 100, "panned left: %.0f and %.0f", level(6400, heard_n, 0), level(6400, heard_n, 1));
    up = heard_n;
    sndFXKeyOff(id);
    play(60);
    for (i = heard_n; i > up && !heard[2 * i - 2]; i--) {}
    SHOW(i - up < 32 * 60 && sndFXCheck(id) == 0xFFFFFFFF, "key up, silent after %u ms (what was already queued plays out)", (i - up) / 32);
    SHOW(gaps() == g, "no gaps");
}

/* ---- 3: many at once, and the limit -------------------------------------------------------------- */

static int on_now(void)
{
    int i, n = 0;
    for (i = 0; i < XD_VOICES; i++) n += dspVoice[i].state != 0;
    return n;
}

static void test_many(void)
{
    XdSoundStats s;
    int i, most = 0, before;
    for (i = 0; i < 80; i++) { sndFXStartEx(101, 20, (u8)(i * 3 % 128), 0); play(1); if (on_now() > most) most = on_now(); }
    xd_sound_stats(&s);
    SHOW(most == 16 && s.voice.refused == 0, "80 effects asked for, %d at once, the limit the library was given, none refused by the mixer", most);
    before = on_now();
    xd_musyx_set_voice_limit(10);
    play(20);
    SHOW(on_now() == 10 && xd_musyx_dropped() == (uint32_t)before - 10, "with a limit of 10 there are %d, %u dropped", on_now(), xd_musyx_dropped());
    xd_musyx_set_voice_limit(64);
    sndSilence();
    play(40);
    SHOW(on_now() == 0, "all silenced");
}

/* ---- 4: the library's own reverb -------------------------------------------------------------------- */

static SND_AUX_REVERBHI reverb;
static int reverb_runs;
static void counted_reverb(u8 reason, SND_AUX_INFO *info, void *user)
{
    if (reason == SND_AUX_REASON_BUFFERUPDATE) reverb_runs++;
    if (locks <= 0) t_stop("FAILED: the reverb ran without the lock", 1);
    sndAuxCallbackReverbHI(reason, info, user);
}

/* The library's memory. While the reverb is being changed, only with the lock held. */
static int changing, touched;
static void look(void) { if (changing) touched++; if (changing && locks <= 0) t_stop("FAILED: the reverb's memory changed without the lock", 1); }
static void *library_malloc(size_t n) { look(); return malloc(n); }
static void library_free(void *p) { look(); free(p); }

static void test_reverb(void)
{
    u32 id;
    uint32_t end;
    double dry, wet, later;
    memset(&reverb, 0, sizeof reverb);
    reverb.time = 1.5f; reverb.mix = 0.8f; reverb.damping = 0.5f; reverb.coloration = 0.6f; reverb.preDelay = 0.01f; reverb.crosstalk = 0.2f;
    reverb.damping = 7; /* out of range: nothing is made, so nothing may run */
    SHOW(!sndAuxCallbackPrepareReverbHI(&reverb) && reverb.tempDisableFX, "impossible settings leave it off");
    reverb.damping = 0.5f;
    changing = 1;
    SHOW(sndAuxCallbackPrepareReverbHI(&reverb) && !reverb.tempDisableFX, "the library's reverb is set up");
    sndSetAuxProcessingCallbacks(0, counted_reverb, &reverb, 0xFF, 0, 0, 0, 0xFF, 0);
    play(20);
    rewind_tape();
    reverb_runs = 0;
    id = sndFXStartEx(100, 127, 64, 0);
    sndFXCtrl(id, SND_MIDICTRL_REVERB, 127);
    play(400);
    end = SHORT + 2000;
    dry = level(1000, 4000, 0);
    wet = level(end, end + 3200, 0);
    later = level(heard_n - 3200, heard_n, 0);
    SHOW(reverb_runs == 400, "it ran once a tick (%d of 400)", reverb_runs);
    SHOW(wet > 10 && later < wet / 2 && dry > wet, "sound %.0f, tail after it %.0f, two seconds on %.0f", dry, wet, later);
    reverb.time = 0.5f;
    touched = 0;
    SHOW(sndAuxCallbackUpdateSettingsReverbHI(&reverb) && touched > 20, "changed while it was running, %d blocks of memory", touched);
    play(10);
    sndSetAuxProcessingCallbacks(0, NULL, NULL, 0xFF, 0, NULL, NULL, 0xFF, 0);
    play(20);
    sndAuxCallbackShutdownReverbHI(&reverb);
    changing = 0;
    SHOW(locks == 0 && reverb.tempDisableFX, "taken down, no lock left behind");
}

/* ---- 5: sample memory ---------------------------------------------------------------------------- */

static void test_memory(void)
{
    u8 id[8];
    size_t len;
    int i, j, clash = 0;
    const u32 before = dataARAMDefaultGetInfo()->aramWrite;
    for (i = 0; i < 6; i++) id[i] = aramAllocateStreamBuffer(0x8000 + (u32)i * 0x1000);
    aramFreeStreamBuffer(id[2]);
    aramFreeStreamBuffer(id[4]);
    id[2] = aramAllocateStreamBuffer(0xB000); /* fits only below, or in the larger hole */
    id[4] = aramAllocateStreamBuffer(0x8000);
    for (i = 0; i < 6; i++)
        for (j = 0; j < i; j++) {
            size_t la, lb;
            const u32 a = aramGetStreamBufferAddress(id[i], &la), b = aramGetStreamBufferAddress(id[j], &lb);
            clash += a < b + lb && b < a + la;
        }
    SHOW(!clash && aramGetStreamBufferAddress(id[0], &len) + len == 0x4000 + 0x5FC000, "stream buffers never overlap, first one ends at the top");
    SHOW(aramAllocateStreamBuffer(0x5F0000) == 0xFF, "too much is refused");
    for (i = 0; i < 6; i++) aramFreeStreamBuffer(id[i]);
    SHOW(sndPopGroup(), "group removed");
    SHOW(dataARAMDefaultGetInfo()->aramWrite < before, "its samples too");
    SHOW(sndPushGroup(project, 7, samples, sdir, pool) && dataARAMDefaultGetInfo()->aramWrite == before, "and loaded again at the same place");
}

static void sound_library(void)
{
    SND_HOOKS hooks = { library_malloc, library_free };
    int i;
    start_system(DISC_FOLDER);
    ARInit(NULL, 0);
    ARQInit();
    heard = malloc(KEEP * 4);
    make_song();
    make_group();
    sndSetHooks(&hooks);
    SHOW(sndInit(64, 48, 16, 1, 2, 0x5FC000) == 0, "library started with the game's own settings");
    SHOW(locks == 0 && interrupts_on(), "and left no lock behind");
    sndVolume(127, 0, SND_ALL_VOLGROUPS); /* they start at nothing */
    want();
    play(50);
    for (i = 0; i < (int)heard_n * 2 && !heard[i]; i++) {}
    SHOW(i == (int)heard_n * 2, "silence to begin with");
    test_stream();
    test_stream();
    test_effects();
    test_many();
    test_reverb();
    test_memory();
    test_stream();
    sndQuit();
    SHOW(locks == 0 && interrupts_on() && !want, "shut down");
}

const Test t_bare[] = {{"sound_library", sound_library}, TEST_LIST_END};
