#include "xd_music.h"

#include <string.h>

/* File offset of a channel's byte in an optionally interleaved file. */
static uint32_t file_offset(const XdMusic *m, int ch, uint32_t byte)
{
    const uint32_t il = m->info.interleave;
    if (m->info.channels == 1 || il == 0)
        return m->data_offset + (m->info.channels == 1 ? byte : byte + (uint32_t)ch * xd_adpcm_bytes(m->info.samples));
    return m->data_offset + byte / il * il * 2 + (uint32_t)ch * il + byte % il;
}

static uint32_t play_end(const XdMusic *m) { return m->info.looped ? m->info.loop_end : m->info.samples; }

int xd_music_open(XdMusic *m, const XdAdpcmInfo *info, uint32_t data_offset, uint32_t slot_samples,
                  uint8_t *mem, XdReadFn read, void *user)
{
    uint32_t bytes = xd_adpcm_bytes(slot_samples);
    int i, c;
    if (slot_samples < 14 || slot_samples % 14 || info->channels < 1 || info->channels > 2) return -1;
    if (info->interleave && (info->interleave % 8 || info->interleave % bytes)) return -1;
    memset(m, 0, sizeof *m);
    m->info = *info;
    m->read = read;
    m->user = user;
    m->data_offset = data_offset;
    m->slot_samples = slot_samples;
    for (i = 0; i < XD_MUSIC_SLOTS; i++)
        for (c = 0; c < info->channels; c++)
            m->slot[i].mem[c] = mem + (uint32_t)(i * info->channels + c) * bytes;
    return 0;
}

static void start_read(XdMusic *m)
{
    const unsigned n = m->fill;
    XdMusicSlot *s = &m->slot[n];
    const uint32_t end = play_end(m);
    uint32_t frame, stop, bytes;
    int c;

    if (m->next >= end) {
        if (!m->info.looped) return;
        m->next = m->info.loop_start;
        m->back = 1;
        m->loops++;
    }
    /* Slots end on multiples of slot_samples, so one never straddles an interleave block. */
    frame = m->next / 14 * 14;
    stop = (m->next / m->slot_samples + 1) * m->slot_samples;
    if (stop > end) stop = end;
    bytes = xd_adpcm_bytes(stop - frame);
    s->first = m->next;
    s->samples = stop - m->next;
    s->after_loop = m->back;
    s->state = XD_SLOT_READING;
    s->reads_left = m->info.channels;
    m->back = 0;
    m->next = stop;
    m->fill = (n + 1) % XD_MUSIC_SLOTS;
    for (c = 0; c < m->info.channels; c++)
        m->read(m->user, s->mem[c], file_offset(m, c, frame / 14 * 8), bytes, n);
}

void xd_music_read_done(XdMusic *m, uint32_t ticket, int ok)
{
    XdMusicSlot *s = &m->slot[ticket % XD_MUSIC_SLOTS];
    int c;
    if (!ok) m->failed = 1;
    if (--s->reads_left > 0) return;
    for (c = 0; c < m->info.channels && c < 2; c++) { /* never more; said for the compiler */
        const unsigned in = s->first % 14;
        s->ps[c] = s->mem[c][0];
        s->tail_samples = 0;
        if (in) {
            s->tail_samples = xd_adpcm_tail_frame(s->tail[c], s->mem[c], in);
            if (s->tail_samples > s->samples) s->tail_samples = s->samples;
        }
    }
    s->state = XD_SLOT_READY;
}

static void queue_slot(XdMusic *m, const XdMusicOut *out, unsigned n)
{
    XdMusicSlot *s = &m->slot[n];
    XdPiece p[2];
    int part, c, set = !m->started || s->after_loop;

    s->state = XD_SLOT_QUEUED;
    s->pieces = 0;
    for (part = 0; part < 2; part++) {
        const uint32_t count = part == 0 ? s->tail_samples : s->samples - s->tail_samples;
        if (count == 0) continue;
        memset(p, 0, sizeof p);
        for (c = 0; c < m->info.channels; c++) {
            const XdAdpcmChannel *ch = &m->info.ch[c];
            const uint8_t *body = s->mem[c] + (s->tail_samples ? 8 : 0);
            p[c].data = part == 0 ? s->tail[c] : body;
            p[c].samples = count;
            p[c].first = s->first + (part == 0 ? 0 : s->tail_samples);
            p[c].set_state = set;
            p[c].ps = p[c].data[0];
            p[c].state = s->after_loop ? ch->loop : ch->start;
        }
        set = 0;
        s->pieces++;
        out->queue(out->user, p, m->info.channels, (int)n);
    }
    m->started = 1;
}

void xd_music_piece_done(XdMusic *m, int slot)
{
    XdMusicSlot *s = &m->slot[slot];
    if (--s->pieces == 0) s->state = XD_SLOT_FREE;
}

void xd_music_update(XdMusic *m, const XdMusicOut *out)
{
    if (m->failed) return; /* what is queued still plays out */
    while (m->slot[m->fill].state == XD_SLOT_FREE && (m->info.looped || m->next < play_end(m))) {
        const unsigned before = m->fill;
        start_read(m);
        if (m->fill == before || m->failed) break;
    }
    /* Do not start until every slot that will be read first is in, so that the first refill
     * has the longest possible time to arrive. */
    if (!m->started) {
        int i;
        for (i = 0; i < XD_MUSIC_SLOTS; i++) if (m->slot[i].state == XD_SLOT_READING) return;
    }
    while (m->slot[m->play].state == XD_SLOT_READY) {
        queue_slot(m, out, m->play);
        m->play = (m->play + 1) % XD_MUSIC_SLOTS;
    }
}

int xd_music_finished(const XdMusic *m)
{
    int i;
    for (i = 0; i < XD_MUSIC_SLOTS; i++)
        if (m->slot[i].state == XD_SLOT_QUEUED || (m->slot[i].state != XD_SLOT_FREE && !m->failed)) return 0;
    return m->failed || (!m->info.looped && m->next >= m->info.samples);
}
