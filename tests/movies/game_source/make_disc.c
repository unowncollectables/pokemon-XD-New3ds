/* Writes the files of a made-up disc that holds one of our own movies in the archive format
 * the game reads: OUT/boot.bin, fst.bin, main.dol, gsfsys.toc, movie.fsys, and movie.thp. */
#include "../make_movie.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void save(const char *folder, const char *name, const MovieBytes *b)
{
    char path[400];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(b->p, 1, b->n, f) != b->n || fclose(f)) perror(path), exit(1);
}
static void zeros(MovieBytes *b, size_t until) { while (b->n < until) bytes_u8(b, 0); }
static void put32(MovieBytes *b, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b->p[at + (size_t)i] = (uint8_t)(v >> (24 - 8 * i)); }

int main(int argc, char **argv)
{
    if (argc != 9) return fprintf(stderr, "usage: make_disc OUT WIDTH HEIGHT FRAMES RATE CHANNELS FREQUENCY TRACKS\n"), 2;
    MovieOptions o = {.width = atoi(argv[2]), .height = atoi(argv[3]), .frames = atoi(argv[4]), .rate = (float)atof(argv[5]),
                      .channels = atoi(argv[6]), .frequency = atoi(argv[7]), .tracks = atoi(argv[8]), .picture = {.step = 12}};
    MovieBytes thp = {0}, fsys = {0}, toc = {0}, fst = {0}, boot = {0}, dol = {0};
    make_movie(&thp, &o, NULL);
    save(argv[1], "movie.thp", &thp);

    /* the archive: entry 0 is the movie's header, entry 1 its frames */
    enum { TABLE = 0x50, ENTRY0 = 0x60, ENTRY1 = 0xD0, NAME = 0x140, DATA0 = 0x160, DATA1 = 0x1C0 };
    const uint32_t frames = (uint32_t)thp.n - 0x60;
    zeros(&fsys, DATA0);
    memcpy(fsys.p, "FSYS", 4), put32(&fsys, 0x0C, 2), put32(&fsys, 0x1C, DATA0);
    put32(&fsys, 0x40, TABLE), put32(&fsys, TABLE, ENTRY0), put32(&fsys, TABLE + 4, ENTRY1);
    put32(&fsys, ENTRY0, 0x07010000), put32(&fsys, ENTRY0 + 4, DATA0), put32(&fsys, ENTRY0 + 8, 0x60);
    put32(&fsys, ENTRY0 + 0x14, 0x60), put32(&fsys, ENTRY0 + 0x1C, NAME), put32(&fsys, ENTRY0 + 0x20, 22);
    put32(&fsys, ENTRY1, 0x07020000), put32(&fsys, ENTRY1 + 4, DATA1), put32(&fsys, ENTRY1 + 8, frames);
    put32(&fsys, ENTRY1 + 0x14, frames), put32(&fsys, ENTRY1 + 0x1C, NAME), put32(&fsys, ENTRY1 + 0x20, 23);
    memcpy(fsys.p + NAME, "test", 5);
    bytes_put(&fsys, thp.p, thp.n);
    save(argv[1], "movie.fsys", &fsys);

    zeros(&toc, 0x50);
    put32(&toc, 8, 1), put32(&toc, 0x10, 0x20);
    put32(&toc, 0x20, 2009), put32(&toc, 0x24, 0x40), put32(&toc, 0x28, DATA0);
    memcpy(toc.p + 0x40, "movie", 6);
    save(argv[1], "gsfsys.toc", &toc);

    zeros(&fst, 3 * 12);
    put32(&fst, 0, 0x01000000), put32(&fst, 8, 3);
    put32(&fst, 12, 1), put32(&fst, 16, 0x20000), put32(&fst, 20, (uint32_t)toc.n);
    put32(&fst, 24, 12), put32(&fst, 28, 0x20800), put32(&fst, 32, (uint32_t)fsys.n);
    bytes_u8(&fst, 0), bytes_put(&fst, "gsfsys.toc", 11), bytes_put(&fst, "movie.fsys", 11);
    save(argv[1], "fst.bin", &fst);

    zeros(&boot, 0x440);
    memcpy(boot.p, "GXXE01", 6), put32(&boot, 0x1C, 0xC2339F3D), put32(&boot, 0x420, 0x2000);
    put32(&boot, 0x424, 0x4000), put32(&boot, 0x428, (uint32_t)fst.n);
    save(argv[1], "boot.bin", &boot);

    zeros(&dol, 0x240);
    put32(&dol, 0, 0x100), put32(&dol, 0x48, 0x80003100), put32(&dol, 0x90, 0x40);
    put32(&dol, 0x1C, 0x140), put32(&dol, 0x48 + 0x1C, 0x80004000), put32(&dol, 0x90 + 0x1C, 0x100);
    put32(&dol, 0xD8, 0x80005000), put32(&dol, 0xDC, 0x200);
    save(argv[1], "main.dol", &dol);
    return 0;
}
