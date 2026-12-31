#include "xd_sound.h"

#include <string.h>

static XdSoundTick s_tick[XD_TICKS_AHEAD];
static uint32_t s_written, s_read; /* counters, one owner each */
static XdMixer s_mixer;
static XdAdpcmCoefs s_coefs[XD_VOICES]; /* belong to the mixer while a voice plays */
static XdEffect s_effect;
static void *s_user;
static unsigned s_effects_on;
static uint32_t s_starved;
static uint32_t s_cancel[XD_VOICES]; /* ticks before this number leave the voice out */

#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

void xd_sound_init(const XdChip *chip, XdEffect effect, void *user)
{
    xdv_init(&s_mixer, chip);
    s_effect = effect;
    s_user = user;
    s_effects_on = 0;
    s_starved = 0;
    memset(s_cancel, 0, sizeof s_cancel);
    STORE(s_written, 0);
    STORE(s_read, 0);
}

unsigned xd_sound_waiting(void) { return LOAD(s_written) - LOAD(s_read); }

XdSoundTick *xd_sound_begin(void)
{
    XdSoundTick *t;
    if (s_written - LOAD(s_read) >= XD_TICKS_AHEAD) return NULL;
    t = &s_tick[s_written % XD_TICKS_AHEAD];
    t->ops = 0;
    return t;
}

XdSoundOp *xd_sound_op(XdSoundTick *t, int voice)
{
    XdSoundOp *o = &t->op[t->ops++];
    memset(o, 0, sizeof *o);
    o->voice = (uint8_t)voice;
    return o;
}

void xd_sound_commit(void) { STORE(s_written, s_written + 1); }
void xd_sound_cancel(int voice) { STORE(s_cancel[voice], s_written); }
void xd_sound_effects(unsigned on) { STORE(s_effects_on, on); }

int xd_sound_mix(int16_t *out)
{
    const XdSoundTick *t;
    const unsigned on = LOAD(s_effects_on);
    int i, a;
    if (LOAD(s_written) == s_read) {
        memset(out, 0, XD_TICK_SAMPLES * 2 * sizeof *out);
        s_starved++;
        return 0;
    }
    t = &s_tick[s_read % XD_TICKS_AHEAD];
    xdv_begin(&s_mixer);
    for (a = 0; a < 2; a++) xdv_enable_aux(&s_mixer, a, on >> a & 1);
    for (i = 0; i < t->ops; i++) {
        const XdSoundOp *o = &t->op[i];
        if ((int32_t)(LOAD(s_cancel[o->voice]) - s_read) > 0) {
            xdv_stop(&s_mixer, o->voice);
            continue;
        }
        if (o->start) {
            XdWave w = o->w;
            xdv_stop(&s_mixer, o->voice); /* before its coefficients are replaced */
            s_coefs[o->voice] = o->coefs;
            w.coefs = &s_coefs[o->voice];
            xdv_start(&s_mixer, o->voice, &w, o->want_chip);
        }
        if (o->play) {
            xdv_set_delay(&s_mixer, o->voice, o->delay_on, o->delay_l, o->delay_r);
            xdv_voice(&s_mixer, o->voice, &o->t);
        }
        if (o->stop) xdv_stop(&s_mixer, o->voice);
    }
    xdv_end(&s_mixer, out);
    for (a = 0; a < 2; a++)
        if (on >> a & 1 && s_effect) {
            int32_t *b = xdv_aux(&s_mixer, a);
            s_effect(s_user, a, b, b + XD_TICK_SAMPLES, b + 2 * XD_TICK_SAMPLES);
        }
    xdv_next(&s_mixer);
    STORE(s_read, s_read + 1);
    return 1;
}

void xd_sound_stats(XdSoundStats *s)
{
    s->mixed = LOAD(s_read);
    s->starved = s_starved;
    s->voice = s_mixer.stats;
}
