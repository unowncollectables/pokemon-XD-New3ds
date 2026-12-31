#include "xd_wave.h"

void xd_piece_begin(XdPieceIter *it, const XdWave *w, uint32_t max_samples)
{
    it->w = w;
    it->pos = w->start;
    it->max_samples = max_samples < 14 ? 14 : max_samples / 14 * 14;
    it->need_state = 1;
    it->looped_back = 0;
    it->done = 0;
}

int xd_piece_next(XdPieceIter *it, XdPiece *p)
{
    const XdWave *w = it->w;
    const uint32_t end = w->loop_length ? w->loop_start + w->loop_length : w->length;
    const uint8_t *frame;
    uint32_t in, left;

    if (it->done) return 0;
    if (it->pos >= end) {
        if (!w->loop_length) { it->done = 1; return 0; }
        it->pos = w->loop_start;
        it->looped_back = 1;
        it->need_state = !w->ring;
    }
    frame = w->data + it->pos / 14 * 8;
    in = it->pos % 14;
    left = end - it->pos;
    p->first = it->pos;
    p->ps = frame[0];
    p->set_state = it->need_state;
    p->state = it->looped_back ? w->loop_state : w->start_state;
    it->need_state = 0;
    if (in) {
        /* the middle of a frame: hand out the rest of it as a frame of its own */
        p->data = p->tail;
        p->samples = xd_adpcm_tail_frame(p->tail, frame, in);
    } else {
        p->data = frame;
        p->samples = it->max_samples;
    }
    if (p->samples > left) p->samples = left;
    it->pos += p->samples;
    return 1;
}
