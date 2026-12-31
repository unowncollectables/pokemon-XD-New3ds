#include "xd_voice.h"

#include <string.h>

/* ---- filter --------------------------------------------------------------------------- */

/* Four-point cubic (Catmull-Rom) in 128 steps, scaled by 2^14. The console's chip uses a
 * table from its own ROM. This is not that table, so the top of the spectrum differs a
 * little. Each row adds up to exactly 2^14, so a constant stays constant. */
static void make_fir(int16_t fir[128][4])
{
    int i;
    for (i = 0; i < 128; i++) {
        const float t = (float)i / 128.0f, t2 = t * t, t3 = t2 * t;
        const float c[4] = { 0.5f * (-t3 + 2 * t2 - t), 0.5f * (3 * t3 - 5 * t2 + 2),
                             0.5f * (-3 * t3 + 4 * t2 + t), 0.5f * (t3 - t2) };
        int k, sum = 0;
        for (k = 0; k < 4; k++) {
            const float s = c[k] * 16384.0f;
            fir[i][k] = (int16_t)(s < 0 ? s - 0.5f : s + 0.5f);
            sum += fir[i][k];
        }
        fir[i][t < 0.5f ? 1 : 2] = (int16_t)(fir[i][t < 0.5f ? 1 : 2] + 16384 - sum);
    }
}

void xdv_init(XdMixer *m, const XdChip *chip)
{
    memset(m, 0, sizeof *m);
    make_fir(m->fir);
    if (chip) { m->chip = *chip; m->has_chip = 1; }
}

/* ---- starting and stopping -------------------------------------------------------------- */

static uint32_t wave_end(const XdWave *w) { return w->loop_length ? w->loop_start + w->loop_length : w->length; }

int xdv_start(XdMixer *m, int voice, const XdWave *w, int want_chip)
{
    XdVoice *v = &m->v[voice];
    xdv_stop(m, voice);
    if (!w->data || wave_end(w) <= w->start || (w->format == XD_FMT_ADPCM && !w->coefs)) {
        m->stats.refused++;
        return -1;
    }
    memset(v, 0, sizeof *v);
    v->wave = *w;
    v->pos = w->start;
    v->st = w->start_state;
    v->fresh = 1;
    v->on = 1;
    if (want_chip && m->has_chip && w->format == XD_FMT_ADPCM) {
        int c;
        for (c = 0; c < XD_CHIP_CHANNELS; c++)
            if (!(m->chip_used & (1u << c))) {
                m->chip_used |= 1u << c;
                v->on_chip = 1;
                v->channel = c;
                break;
            }
    }
    return 0;
}

void xdv_stop(XdMixer *m, int voice)
{
    XdVoice *v = &m->v[voice];
    if (v->on && v->on_chip) {
        if (!v->fresh) m->chip.stop(m->chip.user, v->channel);
        m->chip_used &= ~(1u << v->channel);
    } else if (v->on && !v->fresh) {
        int b;
        for (b = 0; b < XD_BUSES; b++) {
            int32_t p = m->pop[b] + ((v->last[b % 3 == 1] * v->vol[b]) >> 7);
            if (p > 0x3FFFFFFF) p = 0x3FFFFFFF;
            if (p < -0x3FFFFFFF) p = -0x3FFFFFFF;
            m->pop[b] = p;
        }
    }
    v->on = 0;
}

int xdv_active(const XdMixer *m, int voice) { return m->v[voice].on; }

uint32_t xdv_position(const XdMixer *m, int voice)
{
    const XdVoice *v = &m->v[voice];
    if (!v->on) return 0;
    if (v->on_chip) return v->fresh ? v->wave.start : m->chip.position(m->chip.user, v->channel);
    return v->pos;
}

void xdv_set_delay(XdMixer *m, int voice, int on, unsigned left, unsigned right)
{
    XdVoice *v = &m->v[voice];
    if (left > 32) left = 32;
    if (right > 32) right = 32;
    v->delay_to[0] = (uint8_t)left;
    v->delay_to[1] = (uint8_t)right;
    if (!v->delay_on || v->fresh) { v->delay[0] = (uint8_t)left; v->delay[1] = (uint8_t)right; }
    v->delay_on = on;
}

/* ---- input ------------------------------------------------------------------------------ */

/* Decodes the next n input samples, going round the loop as often as needed. After the end
 * of a wave without a loop it gives silence and counts it in v->tail. */
static void fetch(XdVoice *v, int16_t *out, uint32_t n)
{
    const XdWave *w = &v->wave;
    const uint32_t end = wave_end(w);
    while (n) {
        uint32_t take, i;
        if (v->pos >= end) {
            if (!w->loop_length) {
                memset(out, 0, n * sizeof *out);
                v->tail += (int)n;
                return;
            }
            v->pos = w->loop_start;
            if (!w->ring) v->st = w->loop_state;
        }
        take = end - v->pos;
        if (take > n) take = n;
        switch (w->format) {
        case XD_FMT_ADPCM:
            xd_adpcm_decode(out, w->data, v->pos, take, w->coefs, &v->st);
            break;
        case XD_FMT_PCM16BE:
            for (i = 0; i < take; i++) {
                const uint8_t *p = w->data + 2 * (v->pos + i);
                out[i] = (int16_t)(p[0] << 8 | p[1]);
            }
            break;
        default:
            for (i = 0; i < take; i++) out[i] = (int16_t)(w->data[v->pos + i] << 8);
            break;
        }
        out += take;
        v->pos += take;
        n -= take;
    }
}

enum { MAX_STEP = 8 }; /* input samples per output sample; the library's own limit is under 4 */

/* 32 output samples from the input at the given step. */
static void resample(XdMixer *m, XdVoice *v, int16_t *out, uint32_t step)
{
    int16_t in[4 + XD_SUB_SAMPLES * MAX_STEP + 1];
    uint32_t need, f = v->frac, i;
    if (step > (uint32_t)MAX_STEP << 16) step = (uint32_t)MAX_STEP << 16;
    need = (f + step * XD_SUB_SAMPLES) >> 16;
    memcpy(in, v->hist, sizeof v->hist);
    fetch(v, in + 4, need);
    if (step == 0x10000 && f == 0) {
        /* same rate: the sample itself, with the filter's delay kept */
        for (i = 0; i < XD_SUB_SAMPLES; i++) out[i] = in[i + 1];
    } else {
        const int16_t *p = in;
        for (i = 0; i < XD_SUB_SAMPLES; i++) {
            const int16_t *c = m->fir[(f & 0xFFFF) >> 9];
            const int32_t s = (p[0] * c[0] + p[1] * c[1] + p[2] * c[2] + p[3] * c[3] + 0x2000) >> 14;
            out[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
            f += step;
            p = in + (f >> 16);
        }
        f &= 0xFFFF;
    }
    v->frac = (v->frac + step * XD_SUB_SAMPLES) & 0xFFFF;
    memcpy(v->hist, in + need, sizeof v->hist);
}

/* ---- mixing ------------------------------------------------------------------------------ */

void xdv_begin(XdMixer *m)
{
    int a;
    memset(m->bus, 0, sizeof m->bus);
    for (a = 0; a < 2; a++) memset(m->aux[a][m->aux_frame], 0, sizeof m->aux[a][0]);
    m->stats.mixed = m->stats.on_chip = 0;
}

/* Adds 160 samples to a bus while the volume moves in a straight line to its target. */
static void add_bus(int32_t *bus, const int16_t *s, uint16_t *vol, uint16_t to)
{
    const int32_t from = *vol;
    int32_t g = from << 16, i;
    const int32_t dg = (((int32_t)to - from) * 65536) / XD_TICK_SAMPLES;
    *vol = to;
    if (from == 0 && to == 0) return;
    if (dg == 0) {
        for (i = 0; i < XD_TICK_SAMPLES; i++) bus[i] += (s[i] * from) >> 7;
        return;
    }
    for (i = 0; i < XD_TICK_SAMPLES; i++) {
        bus[i] += (s[i] * (g >> 16)) >> 7;
        g += dg;
    }
}

/* Runs a tick's samples through the voice's delay line. */
static void delayed(XdVoice *v, const int16_t *s, int16_t *l, int16_t *r)
{
    int i, e;
    for (i = 0; i < XD_TICK_SAMPLES; i++) {
        if ((i & 3) == 0) /* how fast the console moves it is not known; this is 8 samples a ms */
            for (e = 0; e < 2; e++) {
                if (v->delay[e] < v->delay_to[e]) v->delay[e]++;
                else if (v->delay[e] > v->delay_to[e]) v->delay[e]--;
            }
        v->delay_buf[v->delay_pos & 63] = s[i];
        l[i] = v->delay_buf[(v->delay_pos - v->delay[0]) & 63];
        r[i] = v->delay_buf[(v->delay_pos - v->delay[1]) & 63];
        v->delay_pos++;
    }
}

static int32_t *bus_of(XdMixer *m, int b)
{
    return b < 3 ? m->bus[b] : m->aux[(b - 3) / 3][m->aux_frame][b % 3];
}

/* Fades out what cut-off voices left on the buses. */
static void fade_pops(XdMixer *m)
{
    enum { STEP = 20 << 8 };
    int b, i;
    for (b = 0; b < XD_BUSES; b++) {
        int32_t p = m->pop[b], *bus = bus_of(m, b);
        for (i = 0; p && i < XD_TICK_SAMPLES; i++) {
            bus[i] += p;
            p = p > STEP ? p - STEP : p < -STEP ? p + STEP : 0;
        }
        m->pop[b] = p;
    }
}

static int chip_voice(XdMixer *m, XdVoice *v, const XdVoiceTick *t)
{
    /* The chip takes one value a tick: the middle part's. */
    const int mid = t->subs > 2 ? 2 : 0;
    const float env = (float)t->env[mid] / 32767.0f;
    m->stats.on_chip++;
    m->chip.set(m->chip.user, v->channel, (float)t->pitch[mid] * (32000.0f / 65536.0f),
                env * (float)t->vol[XD_BUS_L] / 32767.0f, env * (float)t->vol[XD_BUS_R] / 32767.0f);
    if (v->fresh) {
        m->chip.start(m->chip.user, v->channel, &v->wave);
        v->fresh = 0;
        return 1;
    }
    return m->chip.playing(m->chip.user, v->channel);
}

int xdv_voice(XdMixer *m, int voice, const XdVoiceTick *t)
{
    XdVoice *v = &m->v[voice];
    int16_t s[XD_TICK_SAMPLES], l[XD_TICK_SAMPLES], r[XD_TICK_SAMPLES];
    const int16_t *sl = s, *sr = s;
    int sub, i, b, alive;

    if (!v->on) return 0;
    if (v->on_chip) {
        alive = chip_voice(m, v, t);
        if (!alive || t->subs < XD_SUBS) { xdv_stop(m, voice); return 0; }
        return 1;
    }
    m->stats.mixed++;
    if (m->stats.mixed > m->stats.peak_mixed) m->stats.peak_mixed = m->stats.mixed;
    if (v->fresh) { /* a new voice starts at its volume, it does not fade in */
        memcpy(v->vol, t->vol, sizeof v->vol);
        v->fresh = 0;
    }
    for (sub = 0; sub < XD_SUBS; sub++) {
        int16_t *o = s + sub * XD_SUB_SAMPLES;
        int32_t e;
        if (sub < t->first_sub || sub >= t->subs) { memset(o, 0, XD_SUB_SAMPLES * sizeof *o); continue; }
        resample(m, v, o, t->pitch[sub]);
        if (t->lp_on)
            for (i = 0; i < XD_SUB_SAMPLES; i++) o[i] = v->lp = (int16_t)((o[i] * t->lp_a + v->lp * t->lp_b) >> 15);
        e = t->env[sub];
        if (e == 0x7FFF && t->env_step[sub] == 0) continue;
        for (i = 0; i < XD_SUB_SAMPLES; i++) {
            o[i] = (int16_t)((o[i] * e) >> 15);
            e += t->env_step[sub];
            if (e < 0) e = 0;
            if (e > 0x7FFF) e = 0x7FFF;
        }
    }
    if (!t->lp_on) v->lp = 0;
    if (v->delay_on) { delayed(v, s, l, r); sl = l; sr = r; }
    for (b = 0; b < XD_BUSES; b++) add_bus(bus_of(m, b), b % 3 == 1 ? sr : sl, &v->vol[b], t->vol[b]);
    v->last[0] = sl[XD_TICK_SAMPLES - 1];
    v->last[1] = sr[XD_TICK_SAMPLES - 1];
    alive = t->subs == XD_SUBS && v->tail < 4; /* four samples to empty the filter */
    if (!alive) v->on = 0;
    return alive;
}

void xdv_end(XdMixer *m, int16_t *out)
{
    const unsigned back = (m->aux_frame + 1) % XD_AUX_FRAMES;
    int i, a, b;
    fade_pops(m);
    for (a = 0; a < 2; a++)
        if (m->aux_on[a])
            for (b = 0; b < 3; b++) {
                const int32_t *x = m->aux[a][back][b];
                for (i = 0; i < XD_TICK_SAMPLES; i++) m->bus[b][i] += x[i];
            }
    for (i = 0; i < XD_TICK_SAMPLES; i++) {
        /* surround goes to both sides, opposite ways round, as matrix surround wants it */
        int32_t l = (m->bus[0][i] + m->bus[2][i]) >> 8, r = (m->bus[1][i] - m->bus[2][i]) >> 8;
        if (l > 32767) { l = 32767; m->stats.clipped++; }
        if (l < -32768) { l = -32768; m->stats.clipped++; }
        if (r > 32767) { r = 32767; m->stats.clipped++; }
        if (r < -32768) { r = -32768; m->stats.clipped++; }
        out[2 * i] = (int16_t)l;
        out[2 * i + 1] = (int16_t)r;
    }
    m->stats.ticks++;
}

/* The buffer filled a tick ago. It is played back at the next tick, so a send is heard two
 * ticks after it was made. */
int32_t *xdv_aux(XdMixer *m, int which)
{
    return &m->aux[which][(m->aux_frame + 2) % XD_AUX_FRAMES][0][0];
}
void xdv_enable_aux(XdMixer *m, int which, int on) { m->aux_on[which] = on; }
void xdv_next(XdMixer *m) { m->aux_frame = (m->aux_frame + 1) % XD_AUX_FRAMES; }
