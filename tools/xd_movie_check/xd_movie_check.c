/* Reads the movies in the player's own files and says whether our decoder can play them.
 *
 *   xd_movie_check FILE...      .thp files, or .fsys archives with movies in them
 *
 * Every frame is decoded, with every language's sound. The files are only read, and nothing
 * is written but the report. Exit status: 0 if all is well, 1 if anything was refused. */
#include "xd_bytes.h"
#include "xd_thp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { FILE *f; uint64_t size; } File;

static int get(const File *f, uint64_t at, void *to, size_t n)
{
    return at <= f->size && n <= f->size - at && fseek(f->f, (long)at, SEEK_SET) == 0 && fread(to, 1, n, f->f) == n;
}

/* header and data: where the movie's first 0x60 bytes and its frames are. */
static int movie(const File *f, uint64_t header, uint64_t data, const char *what)
{
    uint8_t head[XD_THP_HEADER_BYTES], *block = NULL, *plane[3] = {0};
    int16_t *sound = NULL;
    XdThpHeader h;
    const char *why;
    static XdThpDecoder d;
    int bad = 1, e = 0;

    printf("%s: ", what);
    if (!get(f, header, head, sizeof head)) return puts("the file ends inside its header"), 1;
    if ((e = xd_thp_header_read(&h, head, sizeof head)) != 0) return printf("refused, %s\n", xd_thp_error_text(e)), 1;
    if (xd_thp_header_check(&h, &why)) return printf("refused, %s\n", why), 1;
    printf("%u by %u, %.3f frames a second, %u frames, %.1f seconds\n", h.width, h.height, h.rate, h.frames, h.frames / h.rate);
    if (xd_thp_has_sound(&h)) printf("  sound: %u channel(s), %u Hz, %u track(s)\n", h.channels, h.frequency, h.tracks);
    else puts("  no sound");

    block = malloc(h.frame_bytes);
    sound = malloc((size_t)(h.sound_samples + 1) * 4);
    for (int i = 0; i < 3; i++) plane[i] = malloc((size_t)h.width * h.height);
    if (!block || !sound || !plane[0] || !plane[1] || !plane[2]) return puts("  no memory"), exit(2), 1;

    xd_thp_decoder_init(&d);
    uint32_t n, size = h.first_bytes, largest = 0, loose = 0;
    uint64_t at = data, pictures = 0;
    for (n = 0; n < h.frames; n++) {
        XdThpFrame x;
        if (size > h.frame_bytes || !get(f, at, block, size)) { printf("  frame %u: reaches past the file or the header's limit\n", n); break; }
        if ((e = xd_thp_frame_read(&h, block, size, n + 1 == h.frames, &x)) != 0) { printf("  frame %u: %s\n", n, xd_thp_error_text(e)); break; }
        if ((e = xd_thp_picture(&d, x.picture, x.picture_bytes, h.width, h.height, plane, XD_THP_LINES)) != 0) { printf("  frame %u, picture: %s\n", n, xd_thp_error_text(e)); break; }
        loose += d.loose_end != 0;
        pictures += x.picture_bytes;
        if (x.picture_bytes > largest) largest = x.picture_bytes;
        for (uint32_t t = 0; x.sound_bytes && t < h.tracks; t++) {
            uint32_t samples;
            if ((e = xd_thp_sound(sound, h.sound_samples, x.sound + (size_t)t * x.sound_bytes, x.sound_bytes, &samples)) != 0) break;
        }
        if (e) { printf("  frame %u, sound: %s\n", n, xd_thp_error_text(e)); break; }
        at += size;
        size = x.next_bytes;
    }
    if (n) printf("  pictures: %.1f KB on average, %.1f KB at most, %.2f Mbit a second\n", (double)pictures / n / 1024, largest / 1024.0, (double)pictures * 8 / n * h.rate / 1e6);
    if (loose) printf("  %u pictures have no end mark where one belongs\n", loose);
    if (n == h.frames) bad = 0, printf("  all %u frames decode\n", n);
    else printf("  NOT PLAYABLE past frame %u\n", n);
    free(block), free(sound);
    for (int i = 0; i < 3; i++) free(plane[i]);
    return bad;
}

/* In an archive a movie is two entries: kind 22 is its header and kind 23 its frames. The game
 * takes the one of each that an archive has. Should there be more, they are taken in order. */
static int archive(const File *f, const char *name)
{
    enum { ENTRY = 0x24, MOST = 0x10000 };
    uint8_t top[0x44], e[ENTRY], word[4];
    int bad = 0;
    if (!get(f, 0, top, sizeof top)) return printf("%s: too short for an archive\n", name), 1;
    const uint32_t count = xd_be32(top + 0x0C), table = xd_be32(top + 0x40);
    if (count > MOST) return printf("%s: says it has %u entries\n", name, count), 1;
    uint32_t *part[2] = {calloc(count + 1, 4), calloc(count + 1, 4)};
    uint32_t have[2] = {0};
    if (!part[0] || !part[1]) exit(2);
    for (uint32_t i = 0; i < count; i++) {
        if (!get(f, (uint64_t)table + 4u * i, word, 4) || !get(f, xd_be32(word), e, sizeof e)) { bad = 1, printf("%s: entry %u is outside the file\n", name, i); break; }
        const uint32_t kind = xd_be32(e + 0x20);
        if (kind != 22 && kind != 23) continue;
        part[kind - 22][have[kind - 22]++] = xd_be32(e + 4);
    }
    for (uint32_t i = 0; i < have[0]; i++) {
        char what[300];
        snprintf(what, sizeof what, have[0] > 1 ? "%s, movie %u" : "%s", name, i + 1);
        if (i >= have[1]) bad = 1, printf("%s: a movie's header without frames\n", what);
        else bad |= movie(f, part[0][i], part[1][i], what);
    }
    if (!have[0] && !bad) printf("%s: no movies in this archive\n", name);
    free(part[0]), free(part[1]);
    return bad;
}

int main(int argc, char **argv)
{
    int bad = 0;
    if (argc < 2) return fprintf(stderr, "usage: xd_movie_check FILE...\n"), 2;
    for (int i = 1; i < argc; i++) {
        File f = {fopen(argv[i], "rb"), 0};
        uint8_t head[XD_THP_HEADER_BYTES];
        long end = -1;
        if (f.f && fseek(f.f, 0, SEEK_END) == 0) end = ftell(f.f);
        if (end < 0) { perror(argv[i]), bad = 1; continue; }
        f.size = (uint64_t)end;
        if (!get(&f, 0, head, sizeof head)) printf("%s: too short\n", argv[i]), bad = 1;
        else if (memcmp(head, "FSYS", 4) == 0) bad |= archive(&f, argv[i]);
        else bad |= movie(&f, 0, xd_be32(head + 0x28), argv[i]);
        fclose(f.f);
    }
    return bad;
}
