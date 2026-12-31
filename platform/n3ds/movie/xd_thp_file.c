#include "xd_thp.h"

#include "xd_bytes.h"

#include <string.h>

_Static_assert(sizeof(XdThpHeader) == XD_THP_HEADER_BYTES, "the header has no gaps");

const char *xd_thp_error_text(int error)
{
    static const char *const text[XD_THP_ERRORS] = {
        "no error", "the data ends too early", "not a THP structure", "a kind of picture THP movies do not use",
        "sizes that do not fit the movie", "a bad or missing decoding table", "a code that no table has",
        "a bad sound block", "not THP version 1.1",
    };
    return error >= 0 && error < XD_THP_ERRORS ? text[error] : "unknown error";
}

int xd_thp_header_read(XdThpHeader *h, const uint8_t *file, size_t size)
{
    uint32_t word[XD_THP_HEADER_BYTES / 4];
    unsigned i;
    memset(h, 0, sizeof *h);
    if (size < XD_THP_HEADER_BYTES) return XD_THP_SHORT;
    for (i = 0; i < XD_THP_HEADER_BYTES / 4; i++) word[i] = xd_be32(file + 4 * i);
    memcpy(h, word, sizeof word);
    memcpy(h->magic, file, sizeof h->magic);
    memcpy(h->part, file + offsetof(XdThpHeader, part), sizeof h->part);
    if (memcmp(h->magic, "THP", 4) != 0) return XD_THP_SYNTAX;
    return h->version == XD_THP_VERSION_11 ? XD_THP_OK : XD_THP_VERSION;
}

int xd_thp_has_sound(const XdThpHeader *h) { return h->parts == 2; }

int xd_thp_header_check(const XdThpHeader *h, const char **why)
{
    const char *none;
    if (!why) why = &none;
#define NEED(condition, error, text) if (!(condition)) return *why = (text), (error)
    NEED(memcmp(h->magic, "THP", 4) == 0, XD_THP_SYNTAX, "it is not a THP file");
    NEED(h->version == XD_THP_VERSION_11, XD_THP_VERSION, "it is not THP version 1.1");
    /* THP has two kinds of part, and the game takes the picture first and the sound second. */
    NEED(h->parts == 1 || h->parts == 2, XD_THP_SYNTAX, "its frames have an impossible number of parts");
    NEED(h->part[0] == 0 && (h->parts == 1 || h->part[1] == 1), XD_THP_SYNTAX, "its frames have unknown parts");
    NEED(h->width && h->width % 16 == 0 && h->width <= XD_THP_MAX_WIDTH, XD_THP_SIZE, "its width is impossible");
    NEED(h->height && h->height % 16 == 0 && h->height <= XD_THP_MAX_HEIGHT, XD_THP_SIZE, "its height is impossible");
    NEED(h->rate >= 1.0f && h->rate <= 120.0f, XD_THP_SIZE, "its frame rate is impossible");
    NEED(h->frames && h->frames < 1u << 24, XD_THP_SIZE, "its number of frames is impossible");
    NEED(h->frame_bytes >= 16 && h->frame_bytes <= 4u << 20, XD_THP_SIZE, "its largest frame has an impossible size");
    NEED(h->first_bytes >= 16 && h->first_bytes <= h->frame_bytes, XD_THP_SIZE, "its first frame has an impossible size");
    NEED(h->data_bytes >= h->first_bytes && h->data_bytes < 1u << 31, XD_THP_SIZE, "its data has an impossible size");
    if (h->parts == 2) {
        NEED(h->channels == 1 || h->channels == 2, XD_THP_SOUND, "its sound has an impossible number of channels");
        NEED(h->frequency >= 4000 && h->frequency <= 48000, XD_THP_SOUND, "its sound frequency is impossible");
        NEED(h->sound_samples && h->sound_samples <= 48000, XD_THP_SOUND, "its sound blocks have an impossible size");
        /* The game picks a track with an 8-bit number. */
        NEED(h->tracks && h->tracks <= 255, XD_THP_SOUND, "its number of sound tracks is impossible");
    }
#undef NEED
    *why = "nothing";
    return XD_THP_OK;
}

int xd_thp_frame_read(const XdThpHeader *h, const uint8_t *block, size_t size, int last, XdThpFrame *out)
{
    const uint32_t head = 8 + 4 * h->parts;
    memset(out, 0, sizeof *out);
    if (size < head) return XD_THP_SHORT;
    size -= head;
    out->next_bytes = xd_be32(block);
    out->picture = block + head;
    out->picture_bytes = xd_be32(block + 8);
    if (out->picture_bytes > size) return XD_THP_SIZE;
    if (h->parts == 2) {
        out->sound = out->picture + out->picture_bytes;
        out->sound_bytes = xd_be32(block + 12);
        if (out->sound_bytes > (size - out->picture_bytes) / h->tracks) return XD_THP_SIZE;
    }
    if (!last && (out->next_bytes < 16 || out->next_bytes > h->frame_bytes)) return XD_THP_SIZE;
    return XD_THP_OK;
}
