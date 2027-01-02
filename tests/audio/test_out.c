/* Runs the 3DS output (xd_out_ndsp.c) against the stand-in chip in fake3ds/. */
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adpcm_encode.h"
#include "xd_out.h"
#include "xd_out_ndsp.h"
#include "xd_sound.h"

static int bad;
#define CHECK(ok, ...) do { const int good = (ok) != 0; printf("%s  ", good ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!good) bad = 1; } while (0)

enum { LEN = 60000, LOOP = 1003, SONG = 100003, SONG_LOOP = 20005 };
static XdAdpcmCoefs coefs[2];
static uint8_t *wave[2];      /* two looped sounds the chip plays */
static int16_t *want_pcm[2];
static unsigned made;         /* ticks written */
static int chip_on, wanted;
static uint8_t ramp_pcm[2][320 * 100]; /* 16-bit big-endian counting tones for the mixed channel */

/* the game's side: a mixed counting signal on voice 0, and voices 1 and 2 on the chip */
static void write_ticks(void)
{
    XdSoundTick *t;
    while ((t = xd_sound_begin())) {
        XdSoundOp *o = xd_sound_op(t, 0);
        int i, k;
        if (made == 0) {
            o->start = 1;
            o->w.format = XD_FMT_PCM16BE;
            o->w.data = ramp_pcm[0];
            o->w.length = o->w.loop_length = 16000;
        }
        o->play = 1;
        o->t.subs = XD_SUBS;
        o->t.vol[XD_BUS_L] = o->t.vol[XD_BUS_R] = 0x7FFF;
        for (i = 0; i < XD_SUBS; i++) { o->t.pitch[i] = 0x10000; o->t.env[i] = 0x7FFF; }
        for (k = 1; k <= 2 && made >= 40; k++) {
            if (made > 1500) { if (made == 1501) xd_sound_op(t, k)->stop = 1; continue; }
            o = xd_sound_op(t, k);
            if (made == 40) {
                o->start = o->want_chip = 1;
                o->w.data = wave[k - 1];
                o->w.loop_start = LOOP;
                o->w.loop_length = LEN - LOOP;
                o->coefs = coefs[k - 1];
                xd_adpcm_decode(malloc(LOOP * 2), wave[k - 1], 0, LOOP, &coefs[k - 1], &o->w.loop_state);
            }
            o->play = 1;
            o->t.subs = XD_SUBS;
            o->t.vol[k == 1 ? XD_BUS_L : XD_BUS_R] = 0x4000;
            for (i = 0; i < XD_SUBS; i++) { o->t.pitch[i] = 0x10000; o->t.env[i] = 0x7FFF; }
        }
        xd_sound_commit();
        made++;
    }
}
static void want(void) { wanted = 1; }

/* reads that arrive some frames later */
static struct { void *dst; uint32_t off, size, ticket; int due; } late[32];
static int lates;
static uint8_t *file;
static void read_later(void *u, void *dst, uint32_t off, uint32_t size, uint32_t ticket)
{
    (void)u;
    late[lates].dst = dst; late[lates].off = off; late[lates].size = size; late[lates].ticket = ticket; late[lates++].due = 3 + rand() % 40;
}

static void run(int frames)
{
    while (frames--) {
        int i;
        fake_frame();
        if (wanted) { wanted = 0; write_ticks(); }
        for (i = 0; i < lates; i++)
            if (--late[i].due == 0) {
                memcpy(late[i].dst, file + late[i].off, late[i].size);
                xd_out_music_read_done(late[i].ticket, 1);
                late[i--] = late[--lates];
            }
    }
}

static uint32_t differ_looped(const FakeTape *t, const int16_t *pcm, uint32_t start, uint32_t end)
{
    uint32_t i, at = 0, n = 0;
    for (i = 0; i < t->n; i++) { n += t->pcm[i] != pcm[at]; if (++at == end) at = start; }
    return n;
}

int main(void)
{
    static int16_t x[SONG];
    int16_t *song[2];
    XdMusic m;
    XdAdpcmInfo info;
    XdOutStats os;
    XdSoundStats ss;
    int c;
    uint32_t i, wrong;

    for (i = 0; i < 16000; i++) { const int v = (int)(i * 2) - 16000; ramp_pcm[0][2 * i] = (uint8_t)(v >> 8); ramp_pcm[0][2 * i + 1] = (uint8_t)v; }
    for (c = 0; c < 2; c++) {
        XdAdpcmState s = { 0, 0 };
        for (i = 0; i < LEN; i++) x[i] = (int16_t)(9000 * sin(i * (c ? 0.07 : 0.05)));
        wave[c] = linearAlloc(xd_adpcm_bytes(LEN));
        want_pcm[c] = malloc(LEN * 2);
        enc_adpcm(x, LEN, wave[c], &coefs[c]);
        xd_adpcm_decode(want_pcm[c], wave[c], 0, LEN, &coefs[c], &s);
        DSP_FlushDataCache(wave[c], xd_adpcm_bytes(LEN));
    }
    (void)chip_on;

    /* the port's own player: a stereo song in 0x8000 blocks, loop points inside frames */
    memset(&info, 0, sizeof info);
    info.rate = 32000; info.samples = SONG; info.looped = 1; info.loop_start = SONG_LOOP; info.loop_end = SONG; info.channels = 2; info.interleave = 0x2000;
    file = calloc(1, 0x40000);
    for (c = 0; c < 2; c++) {
        uint8_t *e = malloc(xd_adpcm_bytes(SONG));
        XdAdpcmState s = { 0, 0 };
        for (i = 0; i < SONG; i++) x[i] = (int16_t)(7000 * sin(i * (c ? 0.031 : 0.043)));
        enc_adpcm(x, SONG, e, &info.ch[c].coefs);
        song[c] = malloc(SONG * 2);
        xd_adpcm_decode(song[c], e, 0, SONG_LOOP, &info.ch[c].coefs, &s);
        info.ch[c].loop = s;
        xd_adpcm_decode(song[c] + SONG_LOOP, e, SONG_LOOP, SONG - SONG_LOOP, &info.ch[c].coefs, &s);
        for (i = 0; i < xd_adpcm_bytes(SONG); i++) file[i / 0x2000 * 0x4000 + (uint32_t)c * 0x2000 + i % 0x2000] = e[i];
    }
    {
        const uint32_t slot = 0x1000 / 8 * 14;
        CHECK(xd_music_open(&m, &info, 0, slot, linearAlloc(XD_MUSIC_SLOTS * 2 * xd_music_slot_bytes(slot)), read_later, NULL) == 0, "song opened");
    }

    /* What can go wrong, each with its own answer and nothing left open. */
    {
        const Result not_found = (Result)(27u << 27 | 4u << 21 | 41u << 10 | 1018u), other = (Result)(27u << 27 | 7u << 21 | 41u << 10 | 1u),
                     elsewhere = (Result)(27u << 27 | 4u << 21 | 6u << 10 | 1018u);
        fake_init = not_found;
        CHECK(xd_out_start(want) == XD_OUT_NO_PROGRAM && xd_out_result() == (unsigned)not_found, "no dspfirm.cdc: result %08X", xd_out_result());
        fake_init = other;
        CHECK(xd_out_start(want) == XD_OUT_REFUSED && xd_out_result() == (unsigned)other, "refused for another reason: result %08X", xd_out_result());
        fake_init = elsewhere;
        CHECK(xd_out_start(want) == XD_OUT_REFUSED, "something else not found is not taken for dspfirm.cdc");
        fake_init = 0;
        fake_dead = 1;
        CHECK(xd_out_start(want) == XD_OUT_SILENT && !xd_out_result(), "the chip gives no frames");
        fake_dead = 0;
        for (i = 0; i < 2; i++) {
            fake_memory = (int)i;
            CHECK(xd_out_start(want) == XD_OUT_MEMORY, "no memory for buffer %u", i + 1);
        }
        fake_memory = -1;
        fake_refuse_core = -1;
        CHECK(xd_out_start(want) == XD_OUT_THREAD, "no thread");
        CHECK(fake_open == 0, "every one of them closed the chip again");
    }

    fake_refuse_core = 2;
    xd_sound_init(xd_out_chip(), NULL, NULL);
    CHECK(xd_out_start(want) == 0 && xd_out_core() == -2, "output started, on the default core when the wanted one is refused");
    write_ticks();
    run(200);
    xd_out_music(&m, 0.5f, 0.5f);
    run(4000);
    xd_out_stats(&os);
    xd_sound_stats(&ss);

    { const FakeTape *t = &fake_tape[0]; uint32_t skip = 0;
      while (skip < t->n && !t->pcm[skip]) skip += 2;
      for (wrong = 0, i = skip + 2; i + 1 < t->n; i += 2) {
          const int d = t->pcm[i] - t->pcm[i - 2];
          wrong += t->pcm[i] != t->pcm[i + 1] || (d != 2 && d != 1 && d != 3 && d > -31990);
      }
      CHECK(wrong == 0, "mixed channel: %u samples in order, %u wrong", (t->n - skip) / 2, wrong);
      CHECK(fabs(ss.mixed / (4200 * 160 / NDSP_SAMPLE_RATE) - 200) < 1, "%.1f ticks a second", ss.mixed / (4200 * 160 / NDSP_SAMPLE_RATE)); }
    CHECK(ss.starved == 0 && os.late == 0, "never without a tick or a block (%u, %u)", ss.starved, os.late);
    for (c = 0; c < 2; c++) {
        const FakeTape *t = &fake_tape[1 + c];
        wrong = differ_looped(t, want_pcm[c], LOOP, LEN);
        CHECK(wrong == 0 && t->n > 3 * LEN, "chip voice %d: %u samples over its loop, %u wrong", c, t->n, wrong);
        CHECK(fabs(t->mix[c] - 0.5) < 0.001 && t->mix[1 - c] == 0, "  at half volume on its own side");
    }
    CHECK(fake_tape[1].first_frame == fake_tape[2].first_frame, "both began in the same frame of the chip");
    CHECK(fake_tape[1].n == fake_tape[2].n && abs((int)fake_tape[1].n - 1461 * 160) < 2000, "both stopped together, %u samples for 1461 ticks", fake_tape[1].n);
    for (c = 0; c < 2; c++) {
        const FakeTape *t = &fake_tape[9 + c];
        wrong = differ_looped(t, song[c], SONG_LOOP, SONG);
        CHECK(wrong == 0 && t->n > 5 * SONG, "song side %d: %u samples with late reads, %u wrong", c, t->n, wrong);
    }
    CHECK(fake_tape[9].first_frame == fake_tape[10].first_frame && m.loops > 4, "both sides began together, went round %u times", m.loops);
    CHECK(fake_dry == 0, "no channel ran dry");
    xd_out_music(NULL, 0, 0);
    run(3);
    CHECK(!xd_out_music_busy(&m), "song stopped");
    xd_out_stop();
    CHECK(1, "output stopped");
    printf(bad ? "FAIL\n" : "PASS\n");
    return bad;
}
