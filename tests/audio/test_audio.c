/* Tests for the sound code. All sound is made here. */
#include <stdio.h>
#include <time.h>
#include "adpcm_encode.h"
#include "xd_music.h"
#include "xd_voice.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { if (fails++ < 25) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)
static uint32_t rs = 2463534242u;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

/* The format's definition, one sample at a time in 64 bits, used as the reference. */
static void ref_decode(int16_t *out, const uint8_t *d, uint32_t first, uint32_t n, const XdAdpcmCoefs *c, XdAdpcmState *st)
{
    uint32_t s;
    for (s = first; s < first + n; s++) {
        const uint8_t *f = d + (s / 14) * 8; int i = (int)(s % 14), q = i % 2 ? f[1 + i / 2] % 16 : f[1 + i / 2] / 16; int64_t v;
        if (q >= 8) q -= 16;
        v = (int64_t)q * ((int64_t)2048 << (f[0] % 16)) + 1024 + (int64_t)c->c[f[0] / 16 % 8][0] * st->h1 + (int64_t)c->c[f[0] / 16 % 8][1] * st->h2;
        v = v >= 0 ? v / 2048 : -((-v + 2047) / 2048);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        st->h2 = st->h1; st->h1 = (int16_t)v; *out++ = (int16_t)v;
    }
}

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void put16(uint8_t *p, int v) { p[0] = (uint8_t)((unsigned)v >> 8); p[1] = (uint8_t)v; }
static void put_channel(uint8_t *p, const XdAdpcmCoefs *c, uint8_t ps, uint8_t lps, XdAdpcmState l)
{
    int i; for (i = 0; i < 8; i++) { put16(p + 4 * i, c->c[i][0]); put16(p + 4 * i + 2, c->c[i][1]); }
    put16(p + 0x20, 0); put16(p + 0x22, ps); put16(p + 0x24, 0); put16(p + 0x26, 0); put16(p + 0x28, lps); put16(p + 0x2A, l.h1); put16(p + 0x2C, l.h2);
}

/* ---- 1 decoder ---- */
static void test_decoder(void)
{
    long samples = 0; int r;
    for (r = 0; r < 60000; r++) {
        uint8_t d[8 * 12]; XdAdpcmCoefs c; XdAdpcmState a, b; int16_t x[168], y[168]; uint32_t i, first = rnd() % 168, n = 1 + rnd() % (168 - first), done = 0;
        for (i = 0; i < sizeof d; i++) d[i] = (uint8_t)rnd();
        for (i = 0; i < 8; i++) { int lim = r % 3 == 0 ? 65536 : 8192; c.c[i][0] = (int16_t)((int)(rnd() % (unsigned)lim) - lim / 2); c.c[i][1] = (int16_t)((int)(rnd() % (unsigned)lim) - lim / 2); }
        a.h1 = (int16_t)rnd(); a.h2 = (int16_t)rnd(); b = a;
        ref_decode(x, d, first, n, &c, &a);
        while (done < n) { uint32_t k = 1 + rnd() % (n - done); xd_adpcm_decode(y + done, d, first + done, k, &c, &b); done += k; }
        CHECK(!memcmp(x, y, 2 * n) && a.h1 == b.h1 && a.h2 == b.h2, "decode run %d", r);
        samples += n;
    }
    { uint32_t s; for (s = 0; s < 100000; s++) CHECK(xd_adpcm_nibble_to_sample(xd_adpcm_sample_to_nibble(s)) == s, "address %u", s); }
    printf("1  decoder: %ld samples of random frames in random pieces, all equal to the reference\n", samples);
}

/* ---- 2 encode, header, file for an outside decoder ---- */
static int16_t *make_tone(uint32_t n, double f1, double f2, double rate, double amp)
{ int16_t *x = malloc(2 * n + 2); uint32_t i; for (i = 0; i < n; i++) x[i] = (int16_t)lrint(amp * (0.6 * sin(2 * M_PI * f1 * i / rate) + 0.4 * sin(2 * M_PI * f2 * i / rate))); return x; }

static void test_tone(const char *dir)
{
    const uint32_t n = 32000 * 2; int16_t *x = make_tone(n, 440, 1234.5, 32000, 20000), *y = malloc(2 * n); uint8_t *d = calloc(1, 0x60 + xd_adpcm_bytes(n)), *b = d + 0x60;
    XdAdpcmCoefs c; XdAdpcmState st = { 0, 0 }; double e = 0, s = 0; uint32_t i; XdAdpcmInfo info; char path[512]; FILE *f;
    enc_adpcm(x, n, b, &c);
    xd_adpcm_decode(y, b, 0, n, &c, &st);
    for (i = 0; i < n; i++) { e += pow((double)x[i] - y[i], 2); s += pow(x[i], 2); }
    printf("2  tone through the test encoder and the decoder: %.1f dB above the error\n", 10 * log10(s / e));
    CHECK(10 * log10(s / e) > 40, "tone is too noisy");
    put32(d, n); put32(d + 4, xd_adpcm_sample_to_nibble(n - 1) + 1); put32(d + 8, 32000); put16(d + 12, 1); put32(d + 16, xd_adpcm_sample_to_nibble(5000)); put32(d + 20, xd_adpcm_sample_to_nibble(59999)); put32(d + 24, 2);
    { XdAdpcmState l = { 7, -9 }; put_channel(d + 0x1C, &c, b[0], b[5000 / 14 * 8], l); }
    CHECK(xd_adpcm_parse_dsp(d, 0x60, &info) == 0 && info.samples == n && info.rate == 32000 && info.loop_start == 5000 && info.loop_end == 60000
          && !memcmp(&info.ch[0].coefs, &c, sizeof c) && info.ch[0].loop.h1 == 7 && info.ch[0].loop.h2 == -9, "header");
    CHECK(xd_adpcm_parse_dsp(d, 0x5F, &info) == -1, "short header"); put16(d + 14, 2); CHECK(xd_adpcm_parse_dsp(d, 0x60, &info) == -2, "format"); put16(d + 14, 0);
    put32(d + 4, 100); CHECK(xd_adpcm_parse_dsp(d, 0x60, &info) == -4, "length"); put32(d + 4, xd_adpcm_sample_to_nibble(n - 1) + 1);
    if (dir) { snprintf(path, sizeof path, "%s/tone.dsp", dir); if ((f = fopen(path, "wb"))) { fwrite(d, 1, 0x60 + xd_adpcm_bytes(n), f); fclose(f); }
               snprintf(path, sizeof path, "%s/tone.s16", dir); if ((f = fopen(path, "wb"))) { fwrite(y, 2, n, f); fclose(f); } }
    free(x); free(y); free(d);
}

/* ---- 3 pieces for a chip that only starts at frame fronts ---- */
static void ref_wave(const XdWave *w, int16_t *out, uint32_t n)
{ XdAdpcmState st = w->start_state; uint32_t p = w->start, end = w->loop_length ? w->loop_start + w->loop_length : w->length;
  while (n--) { if (p >= end) { p = w->loop_start; if (!w->ring) st = w->loop_state; } ref_decode(out++, w->data, p++, 1, w->coefs, &st); } }

static void test_pieces(void)
{
    int r; long total = 0, mid = 0;
    for (r = 0; r < 20000; r++) {
        uint8_t d[8 * 40]; XdAdpcmCoefs c; XdWave w; XdPieceIter it; XdPiece p; int16_t want[2000], got[2000]; uint32_t n = 0, i; XdAdpcmState st = { 0, 0 };
        for (i = 0; i < sizeof d; i++) d[i] = (uint8_t)rnd();
        for (i = 0; i < 8; i++) { c.c[i][0] = (int16_t)((int)(rnd() % 8192) - 4096); c.c[i][1] = (int16_t)((int)(rnd() % 4096) - 2048); }
        memset(&w, 0, sizeof w); w.data = d; w.coefs = &c; w.length = 560; w.start = rnd() % 200; w.start_state.h1 = (int16_t)rnd(); w.start_state.h2 = (int16_t)rnd();
        w.loop_start = rnd() % 400; w.loop_length = 1 + rnd() % (560 - w.loop_start); w.loop_state.h1 = (int16_t)rnd(); w.loop_state.h2 = (int16_t)rnd(); w.ring = r % 4 == 0;
        if (w.ring && w.loop_start % 14) w.loop_start = w.loop_start / 14 * 14;
        if (w.loop_start + w.loop_length <= w.start) w.start = 0;
        ref_wave(&w, want, 2000);
        xd_piece_begin(&it, &w, 14 * (1 + rnd() % 20));
        while (n < 2000) { int16_t t[600];
            CHECK(xd_piece_next(&it, &p), "loop ended"); if (p.set_state) st = p.state; CHECK((p.data - d) % 8 == 0 || p.data == p.tail, "not a frame front"); CHECK(p.ps == p.data[0], "ps");
            if (p.data == p.tail) mid++;
            ref_decode(t, p.data, 0, p.samples, &c, &st); for (i = 0; i < p.samples && n < 2000; i++) got[n++] = t[i]; }
        CHECK(!memcmp(want, got, sizeof want), "pieces, run %d (loop at %u)", r, w.loop_start); total += n;
    }
    printf("3  loop points anywhere, from frame fronts only: %ld samples over 20000 loops equal, %ld rebuilt frames used\n", total, mid);
}

/* ---- 4 streamed music ---- */
typedef struct { const uint8_t *file; uint32_t size; struct { void *dst; uint32_t off, len, ticket; int at; } q[16]; int n; } Disk;
static int now_ms;
static uint32_t lag;
static void disk_read(void *u, void *dst, uint32_t off, uint32_t size, uint32_t ticket)
{ Disk *d = u; CHECK(d->n < 16, "too many reads"); d->q[d->n].dst = dst; d->q[d->n].off = off; d->q[d->n].len = size; d->q[d->n].ticket = ticket; d->q[d->n].at = now_ms + (int)(lag ? rnd() % lag : 0); d->n++; }
typedef struct { XdPiece p[2]; uint8_t tail[2][8]; int slot, ch; } Queued;
typedef struct { Queued q[32]; int head, count; uint32_t at; XdAdpcmState st[2]; const XdAdpcmInfo *info; } FakeChip;
static void chip_queue(void *u, const XdPiece *p, int ch, int slot)
{ FakeChip *f = u; Queued *q = &f->q[(f->head + f->count++) % 32]; CHECK(f->count <= 32, "queue"); memcpy(q->p, p, sizeof(XdPiece) * (size_t)ch); q->slot = slot; q->ch = ch; }
/* plays n samples, returns how many it had to leave silent */
static uint32_t chip_play(FakeChip *f, XdMusic *m, int16_t *out[2], uint32_t n)
{ uint32_t done = 0; while (done < n && f->count) { Queued *q = &f->q[f->head]; uint32_t k = q->p[0].samples - f->at, c; if (k > n - done) k = n - done;
    for (c = 0; c < (uint32_t)q->ch; c++) { if (f->at == 0 && q->p[c].set_state) f->st[c] = q->p[c].state; ref_decode(out[c] + done, q->p[c].data, f->at, k, &f->info->ch[c].coefs, &f->st[c]); }
    f->at += k; done += k; if (f->at == q->p[0].samples) { f->at = 0; f->head = (f->head + 1) % 32; f->count--; xd_music_piece_done(m, q->slot); } } return n - done; }

static void test_music(int game_layout)
{
    const uint32_t n = game_layout ? 0xE000 * 3 : 100000; uint32_t i, c, chs = game_layout ? 2 : 1, il = game_layout ? 0x8000 : 0, hdr = 0xC0, slot = 0x2000 / 8 * 14;
    uint32_t ls = game_layout ? 14 * 1500 : 14 * 700 + 5, le = game_layout ? n : 90001, play = le + 3 * (le - ls) + 777, k; int l;
    uint32_t bytes = xd_adpcm_bytes(n); uint8_t *enc[2], *file = calloc(1, hdr + 2 * bytes + 64); XdAdpcmInfo info; memset(&info, 0, sizeof info);
    for (c = 0; c < chs; c++) { XdAdpcmCoefs co; XdAdpcmState st = { 0, 0 }; int16_t *x = make_tone(n, c ? 330 : 440, c ? 990 : 777, 32000, 15000), *y = malloc(2 * n); enc[c] = malloc(bytes); enc_adpcm(x, n, enc[c], &co);
        xd_adpcm_decode(y, enc[c], 0, ls, &co, &st); put_channel(file + (game_layout ? 0x40 + 0x40 * c : 0x1C), &co, enc[c][0], enc[c][ls / 14 * 8], st);
        for (i = 0; i < bytes; i++) file[hdr + (il ? i / il * il * 2 + c * il + i % il : i)] = enc[c][i];
        free(x); free(y); }
    if (game_layout) { put32(file + 8, 32000); put32(file + 0x1C, 1); put32(file + 0x20, xd_adpcm_sample_to_nibble(ls)); put32(file + 0x24, xd_adpcm_sample_to_nibble(le - 1)); put32(file + 0x28, n / 14 * 16); CHECK(xd_adpcm_parse_game_stream(file, hdr, &info) == 0, "game header"); }
    else { put32(file, n); put32(file + 4, xd_adpcm_sample_to_nibble(n - 1) + 1); put32(file + 8, 32000); put16(file + 12, 1); put32(file + 16, xd_adpcm_sample_to_nibble(ls)); put32(file + 20, xd_adpcm_sample_to_nibble(le - 1)); CHECK(xd_adpcm_parse_dsp(file, hdr, &info) == 0, "dsp header"); }
    CHECK(info.loop_start == ls && info.loop_end == le, "loop %u %u, want %u %u", info.loop_start, info.loop_end, ls, le);
    for (l = 0; l < 4; l++) { /* disc delays: none, up to 100, 400 and 5000 ms */
        static const uint32_t lags[4] = { 0, 100, 400, 5000 }; Disk disk = { file, hdr + 2 * bytes, { { 0, 0, 0, 0, 0 } }, 0 }; XdMusic m; FakeChip chip; XdMusicOut out = { &chip, chip_queue };
        uint8_t *mem = malloc(XD_MUSIC_SLOTS * chs * xd_music_slot_bytes(slot)); int16_t *got[2], *want[2]; uint32_t silent = 0, at = 0; int began = 0;
        lag = lags[l]; now_ms = 0; memset(&chip, 0, sizeof chip); chip.info = &info;
        CHECK(xd_music_open(&m, &info, hdr, slot, mem, disk_read, &disk) == 0, "open");
        for (c = 0; c < 2; c++) { got[c] = calloc(2, play + 200); want[c] = malloc(2 * (play + 200)); }
        while (at < play && now_ms < 200000) { int16_t *o[2];
            for (i = 0; i < (uint32_t)disk.n;) if (disk.q[i].at <= now_ms) { CHECK(disk.q[i].off + disk.q[i].len <= disk.size + 64, "read past the end"); memcpy(disk.q[i].dst, file + disk.q[i].off, disk.q[i].len); k = disk.q[i].ticket; disk.q[i] = disk.q[--disk.n]; xd_music_read_done(&m, k, 1); } else i++;
            xd_music_update(&m, &out); if (chip.count) began = 1; o[0] = got[0] + at; o[1] = got[1] + at;
            if (began) { uint32_t want_n = play - at < 160 ? play - at : 160, s = chip_play(&chip, &m, o, want_n); silent += s; at += want_n - s; } now_ms += 5; }
        for (c = 0; c < chs; c++) { XdWave w; memset(&w, 0, sizeof w); w.data = enc[c]; w.coefs = &info.ch[c].coefs; w.length = n; w.loop_start = ls; w.loop_length = le - ls; w.loop_state = info.ch[c].loop; ref_wave(&w, want[c], play); CHECK(!memcmp(want[c], got[c], 2 * play), "music channel %u, delay %u", c, lag); }
        printf("4  %s music, 3 loops, reads up to %4u ms late: %u samples a channel equal, gaps %u samples\n", game_layout ? "stereo, 0x8000 blocks," : "mono .dsp, odd loop, ", lag, play, silent);
        CHECK(lag > 400 || silent == 0, "ran dry"); free(mem); for (c = 0; c < 2; c++) { free(got[c]); free(want[c]); } }
    { /* a failed read stops the track instead of playing rubbish */
        Disk disk = { file, 0, { { 0, 0, 0, 0, 0 } }, 0 }; XdMusic m; FakeChip chip; XdMusicOut out = { &chip, chip_queue }; uint8_t *mem = malloc(XD_MUSIC_SLOTS * chs * xd_music_slot_bytes(slot)); lag = 0; memset(&chip, 0, sizeof chip);
        xd_music_open(&m, &info, hdr, slot, mem, disk_read, &disk); xd_music_update(&m, &out); for (i = 0; i < (uint32_t)disk.n; i++) xd_music_read_done(&m, disk.q[i].ticket, 0); xd_music_update(&m, &out); CHECK(xd_music_finished(&m) && chip.count == 0, "failed read"); free(mem); }
    for (c = 0; c < chs; c++) free(enc[c]);
    free(file);
}

/* ---- 5 mixer ---- */
static void flat(XdVoiceTick *t, uint32_t pitch, uint16_t l, uint16_t r)
{ int i; memset(t, 0, sizeof *t); for (i = 0; i < XD_SUBS; i++) { t->pitch[i] = pitch; t->env[i] = 0x7FFF; } t->vol[XD_BUS_L] = l; t->vol[XD_BUS_R] = r; t->subs = XD_SUBS; }
/* error of x against the best-fitting sine of frequency f, in dB below it, and its amplitude */
static double fit(const int16_t *x, int stride, uint32_t n, double f, double rate, double *amp)
{ double a = 0, b = 0, e = 0, s = 0; uint32_t i; for (i = 0; i < n; i++) { double w = 2 * M_PI * f * i / rate; a += x[i * (uint32_t)stride] * cos(w); b += x[i * (uint32_t)stride] * sin(w); } a *= 2.0 / n; b *= 2.0 / n;
  for (i = 0; i < n; i++) { double w = 2 * M_PI * f * i / rate, v = a * cos(w) + b * sin(w); e += pow(x[i * (uint32_t)stride] - v, 2); s += v * v; } *amp = sqrt(a * a + b * b); return 10 * log10(s / e); }

static void test_mixer(const char *dir)
{
    enum { TICKS = 200 }; static XdMixer m; static int16_t out[2 * 160 * TICKS]; int i, k; XdVoiceTick t; double amp;
    /* one tone at three pitches */
    static const double ratio[3] = { 1.0, 0.7371, 1.62 }; const uint32_t n = 32000; int16_t *x = malloc(2 * n); uint8_t *be = malloc(2 * n), *ad = malloc(xd_adpcm_bytes(n)); XdAdpcmCoefs co; XdWave w;
    for (i = 0; i < (int)n; i++) { x[i] = (int16_t)lrint(16000 * sin(2 * M_PI * 1000 * i / 32000.0)); put16(be + 2 * i, x[i]); }
    enc_adpcm(x, n, ad, &co);
    for (k = 0; k < 6; k++) { uint32_t p = (uint32_t)lrint(ratio[k % 3] * 65536); double db;
        xdv_init(&m, NULL); memset(&w, 0, sizeof w); w.format = k < 3 ? XD_FMT_PCM16BE : XD_FMT_ADPCM; w.data = k < 3 ? be : ad; w.coefs = &co; w.length = n; w.loop_length = n; CHECK(xdv_start(&m, 3, &w, 0) == 0, "start");
        if (k >= 3) { XdAdpcmState st = { 0, 0 }; int16_t *y = malloc(2 * n); xd_adpcm_decode(y, ad, 0, n, &co, &st); free(y); w.loop_state = st; }
        flat(&t, p, 0x7FFF, 0x3FFF); for (i = 0; i < TICKS; i++) { xdv_begin(&m); CHECK(xdv_voice(&m, 3, &t), "stopped"); xdv_end(&m, out + 320 * i); xdv_next(&m); }
        db = fit(out + 2 * 1600, 2, 16000, 1000.0 * p / 65536, 32000, &amp);
        printf("5  1 kHz %s at pitch %.4f: level %.1f of 16000, everything else %.1f dB down\n", k < 3 ? "PCM  " : "ADPCM", ratio[k % 3], amp, db); CHECK(fabs(amp - 16000) < 160 && db > 45, "tone"); 
        fit(out + 2 * 1600 + 1, 2, 16000, 1000.0 * p / 65536, 32000, &amp); CHECK(fabs(amp - 8000) < 80, "right level %f", amp); }
    /* a one-shot ends when its data does, and at the right time */
    xdv_init(&m, NULL); w.format = XD_FMT_PCM16BE; w.data = be; w.loop_length = 0; w.length = 1000; xdv_start(&m, 0, &w, 0); flat(&t, 0x10000, 0x7FFF, 0x7FFF); for (i = 0; i < 20; i++) { int on; xdv_begin(&m); on = xdv_voice(&m, 0, &t); xdv_end(&m, out); xdv_next(&m); if (!on) break; } CHECK(i == 6, "one-shot ended in tick %d", i); CHECK(!xdv_active(&m, 0), "still on");
    /* volume moves in a line: no step between samples bigger than the ramp allows */
    { uint8_t dc[400]; int worst = 0; for (i = 0; i < 200; i++) put16(dc + 2 * i, 16384); xdv_init(&m, NULL); memset(&w, 0, sizeof w); w.format = XD_FMT_PCM16BE; w.data = dc; w.length = w.loop_length = 200; xdv_start(&m, 0, &w, 0);
      for (i = 0; i < 8; i++) { flat(&t, 0x10000, i % 2 ? 0 : 0x7FFF, 0x7FFF); if (i == 5) t.env_step[2] = -100; if (i == 5) { t.env[3] = t.env[4] = 0x7FFF - 3200; } if (i > 5) { int q; for (q = 0; q < 5; q++) t.env[q] = 0x7FFF - 3200; } xdv_begin(&m); xdv_voice(&m, 0, &t); xdv_end(&m, out + 320 * i); xdv_next(&m); }
      for (i = 1; i < 160 * 8; i++) { int d = abs(out[2 * i] - out[2 * i - 2]); if (i > 3 && d > worst) worst = d; } CHECK(worst <= 16384 / 160 + 55, "volume step %d", worst); CHECK(abs(out[2 * 155] - 16384) < 8, "level %d", out[2 * 155]);
      CHECK(abs(out[2 * 1270 + 1] - (int)(16384.0 * (0x7FFF - 3200) / 32768)) < 8, "envelope level %d", out[2 * 1270 + 1]); printf("5  full-scale volume change over one tick: biggest step between samples %d (a straight line is 102)\n", worst); }
    /* sends come back two ticks later, once, at their level */
    { uint8_t dc[4]; int first = -1; put16(dc, 8000); put16(dc + 2, 8000); xdv_init(&m, NULL); xdv_enable_aux(&m, 0, 1); memset(&w, 0, sizeof w); w.format = XD_FMT_PCM16BE; w.data = dc; w.length = w.loop_length = 2; xdv_start(&m, 0, &w, 0);
      for (i = 0; i < 6; i++) { int32_t *a; int q; flat(&t, 0x10000, 0, 0); t.vol[XD_AUXA_L] = 0x7FFF; xdv_begin(&m); xdv_voice(&m, 0, &t); xdv_end(&m, out + 320 * i); a = xdv_aux(&m, 0); for (q = 0; q < 480; q++) a[q] /= 2; xdv_next(&m); }
      for (i = 0; i < 160 * 6; i++) if (first < 0 && out[2 * i]) first = i;
      CHECK(first >= 320 && first <= 323 && abs(out[2 * 700] - 4000) < 4, "send heard at %d, level %d", first, out[2 * 700]); printf("5  effect send, halved by the test's effect: back after %d samples (two ticks) at level %d of 4000\n", first, out[2 * 700]); }
    /* time difference between the ears */
    { uint8_t im[2000] = { 0 }; int l = -1, r = -1; put16(im + 200, 20000); xdv_init(&m, NULL); memset(&w, 0, sizeof w); w.format = XD_FMT_PCM16BE; w.data = im; w.length = 1000; xdv_start(&m, 0, &w, 0); xdv_set_delay(&m, 0, 1, 3, 29); flat(&t, 0x10000, 0x7FFF, 0x7FFF);
      for (i = 0; i < 3; i++) { xdv_begin(&m); xdv_voice(&m, 0, &t); xdv_end(&m, out + 320 * i); xdv_next(&m); } for (i = 0; i < 480; i++) { if (out[2 * i] > 10000) l = i; if (out[2 * i + 1] > 10000) r = i; } CHECK(r - l == 26, "ear delay %d", r - l); }
    /* a voice cut off at full level fades instead of clicking */
    { uint8_t dc[4]; int worst = 0;
      put16(dc, 12000); put16(dc + 2, 12000);
      xdv_init(&m, NULL); memset(&w, 0, sizeof w);
      w.format = XD_FMT_PCM16BE; w.data = dc; w.length = w.loop_length = 2;
      xdv_start(&m, 0, &w, 0);
      flat(&t, 0x10000, 0x7FFF, 0x4000);
      for (i = 0; i < 20; i++) { xdv_begin(&m); if (i < 4) xdv_voice(&m, 0, &t); else xdv_stop(&m, 0); xdv_end(&m, out + 320 * i); xdv_next(&m); }
      for (i = 161; i < 160 * 20; i++) { const int d = abs(out[2 * i] - out[2 * i - 2]); if (d > worst) worst = d; }
      CHECK(worst <= 21 && out[2 * 3199] == 0 && out[2 * 3199 + 1] == 0, "cut voice: step %d, ends at %d", worst, out[2 * 3199]);
      printf("5  voice cut at level 12000: biggest step after it %d, silent at the end\n", worst); }
    /* the low-pass filter: a constant passes, 8 kHz does not */
    { uint8_t s8[16]; double low, hi = 0;
      xdv_init(&m, NULL); memset(&w, 0, sizeof w);
      for (i = 0; i < 8; i++) put16(s8 + 2 * i, (int16_t)(4000 + (i % 4 == 1 ? 8000 : i % 4 == 3 ? -8000 : 0)));
      w.format = XD_FMT_PCM16BE; w.data = s8; w.length = w.loop_length = 8;
      xdv_start(&m, 0, &w, 0);
      flat(&t, 0x10000, 0x7FFF, 0x7FFF);
      t.lp_on = 1; t.lp_a = 0x1000; t.lp_b = 0x7000;
      for (i = 0; i < 4; i++) { xdv_begin(&m); xdv_voice(&m, 0, &t); xdv_end(&m, out + 320 * i); xdv_next(&m); }
      for (low = 0, i = 480; i < 640; i++) { low += out[2 * i] / 160.0; hi += pow(out[2 * i] - 3994, 2) / 80; }
      hi = sqrt(hi);
      /* |H| at a quarter of the rate is a / sqrt(1 + b^2) = 0.0941 */
      CHECK(fabs(low - 4000) < 12 && fabs(hi - 753) < 20, "filter: constant %.0f, 8 kHz %.0f", low, hi);
      printf("5  low-pass filter: a constant 4000 comes out as %.0f, 8000 at 8 kHz as %.0f (753 by the formula)\n", low, hi); }
    /* bad waves are refused and counted */
    memset(&w, 0, sizeof w); CHECK(xdv_start(&m, 0, &w, 0) == -1 && m.stats.refused == 1, "refuse");
    /* 64 at once, random everything, against going out of range, then the cost on this machine */
    { static XdVoiceTick vt[64]; clock_t c0; long ticks = 0; xdv_init(&m, NULL); xdv_enable_aux(&m, 0, 1);
      for (k = 0; k < 64; k++) { memset(&w, 0, sizeof w); w.format = XD_FMT_ADPCM; w.data = ad; w.coefs = &co; w.length = n; w.start = rnd() % 20000; w.loop_start = rnd() % 25000; w.loop_length = 1 + rnd() % 5000; if (w.loop_start + w.loop_length <= w.start) w.start = 0; xdv_start(&m, k, &w, 0); flat(&vt[k], 20000 + rnd() % 100000, 0x7FFF, 0x7FFF); vt[k].vol[XD_AUXA_L] = vt[k].vol[XD_AUXA_R] = 0x2000; }
      c0 = clock(); while (clock() - c0 < CLOCKS_PER_SEC) { xdv_begin(&m); for (k = 0; k < 64; k++) { int q; for (q = 0; q < 5; q++) { vt[k].env[q] = (uint16_t)(0x4000 + (ticks * 37 + q * 100) % 0x3000); vt[k].env_step[q] = 3; } xdv_voice(&m, k, &vt[k]); } xdv_end(&m, out); xdv_next(&m); ticks++; }
      printf("5  64 looping ADPCM voices with a stereo send: %.1f us a 5 ms tick on this PC; loud mix hit the limit %u times without wrapping\n", 1e6 * ((double)(clock() - c0) / CLOCKS_PER_SEC) / (double)ticks, m.stats.clipped); CHECK(m.stats.peak_mixed == 64, "peak"); }
    free(x); free(be); free(ad); (void)dir;
}

int main(int argc, char **argv)
{
    test_decoder(); test_tone(argc > 1 ? argv[1] : NULL); test_pieces(); test_music(0); test_music(1); test_mixer(NULL);
    puts(fails ? "FAIL" : "PASS"); return fails != 0;
}
