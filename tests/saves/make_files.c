/* Writes made-up save files and memory cards for the test of tools/xd_saveconv.c.
 *     make_files DIR */
#include "card_fs.h"
#include "make_save.h"
#include <stdio.h>

static uint8_t gci[64 + XD_SAVE_FILE];
static uint8_t card[0x200000];
static const char* s_dir;

static void put(const char* name, const void* data, size_t size) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", s_dir, name);
    FILE* f = fopen(path, "wb");
    if (!f || fwrite(data, 1, size, f) != size || fclose(f)) exit(1);
}
static void make_gci(int big, const char* game) {
    memset(gci, 0, 64);
    memcpy(gci, game, 4), memcpy(gci + 4, "01", 2);
    gci[6] = 0xFF, gci[7] = 2;
    strcpy((char*)gci + 8, "PokemonXD");
    w32(gci + 0x28, 1, 0x12345678), w32(gci + 0x2C, 1, 0x40);
    w16(gci + 0x30, 1, 5), w16(gci + 0x32, 1, 15);
    gci[0x34] = 0x1C, w16(gci + 0x36, 1, 99), w16(gci + 0x38, 1, 43), w16(gci + 0x3A, 1, 0xFFFF);
    rnd_state = 5;
    make_head(gci + 64, big);
    for (uint32_t i = 0; i < 2; i++) {
        uint8_t* slot = gci + 64 + XD_SAVE_SLOT_AT(i);
        make_open_slot(slot, big, 40 + i, 1);
        uint8_t *hero = slot + where[1], *game_data = slot + where[0];
        static const char* names[] = {"OLDER", "NEWER"};
        for (int k = 0; k < 6; k++) w16(hero + 2 * k, big, (uint8_t)names[i][k > 4 ? 5 : k]);
        w32(hero + 0x8E4, big, 1000 + i);
        w32(game_data + 0x10, big, 40 + i);
        slow_close(slot, big);
    }
}
static void add(xd_card_fs* fs, const char* game, const char* name, const uint8_t* data, u32 blocks) {
    xd_card_entry e;
    memset(&e, 0, sizeof e);
    memcpy(e.game, game, 4), memcpy(e.company, "01", 2), strcpy(e.name, name);
    e.permission = 4, e.length = (u16)blocks, e.comment = 0xFFFFFFFF;
    e.first = xd_card_alloc(fs, blocks);
    s32 at = 0;
    while (xd_card_used(fs, at)) at++;
    xd_card_put(fs, at, &e);
    u16 b = e.first;
    for (u32 i = 0; i < blocks; i++, b = xd_card_next(fs, b)) {
        if (data) memcpy(card + b * XD_CARD_BLOCK, data + i * XD_CARD_BLOCK, XD_CARD_BLOCK);
        else memset(card + b * XD_CARD_BLOCK, 0xA0 + at, XD_CARD_BLOCK);
    }
}
static xd_card_fs fresh(void) {
    memset(card, 0xFF, sizeof card);
    xd_card_fs fs = {card, 256, -1, -1};
    xd_card_format(&fs, 16, 1234567, (const u8*)"made-up card", 0);
    if (xd_card_verify(&fs, 16)) exit(2);
    return fs;
}
static void finish(xd_card_fs* fs, const char* name) {
    for (int i = 0; i < 2; i++) xd_card_seal_dir(fs), xd_card_dir_done(fs), xd_card_seal_map(fs), xd_card_map_done(fs);
    put(name, card, sizeof card);
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    s_dir = argv[1];
    static uint8_t port[sizeof gci];
    make_gci(LITTLE, "GXXE"), put("port.gci", gci, sizeof gci), memcpy(port, gci, sizeof gci);
    make_gci(BIG, "GXXP"), put("europe.gci", gci, sizeof gci);
    make_gci(BIG, "GXXJ"), put("japan.gci", gci, sizeof gci);
    make_gci(BIG, "GC6E"), put("other.gci", gci, sizeof gci);
    make_gci(BIG, "GXXE"), put("console.gci", gci, sizeof gci), put("short.gci", gci, sizeof gci - 5000);
    put("nothing.gci", gci, 0), put("start.gci", gci, 30);

    xd_card_fs fs = fresh();
    finish(&fs, "empty.raw");
    /* Files around it and a hole in front, so that the save lies in pieces. */
    add(&fs, "GAAE", "first", 0, 7), add(&fs, "GBBE", "second", 0, 20), add(&fs, "GCCE", "third", 0, 9), add(&fs, "GDDE", "fourth", 0, 190);
    xd_card_entry e;
    xd_card_get(&fs, 1, &e), xd_card_release(&fs, e.first), xd_card_clear(&fs, 1);
    finish(&fs, "used.raw");
    add(&fs, "GXXE", "PokemonXD", gci + 64, 43), finish(&fs, "console.raw");
    card[2 * XD_CARD_BLOCK + 70] ^= 1;
    put("one_bad_copy.raw", card, sizeof card);
    card[1 * XD_CARD_BLOCK + 70] ^= 1;
    put("bad.raw", card, sizeof card);
    fs = fresh(), add(&fs, "GXXE", "PokemonXD", port + 64, 43), finish(&fs, "port.raw");
    fs = fresh(), add(&fs, "GXXP", "PokemonXD", gci + 64, 43), finish(&fs, "europe.raw");
    fs = fresh(), add(&fs, "GAAE", "big", 0, 209), finish(&fs, "full.raw");
    fs = fresh();
    for (int i = 0; i < 127; i++) { char n[16]; snprintf(n, sizeof n, "f%d", i), add(&fs, "GAAE", n, 0, 1); }
    finish(&fs, "many.raw");

    uint8_t* newer = gci + 64 + XD_SAVE_SLOT_AT(1);
    newer[0x9000] ^= 1, put("one_damaged.gci", gci, sizeof gci);
    gci[64 + XD_SAVE_SLOT_AT(0) + 0x9000] ^= 1, put("both_damaged.gci", gci, sizeof gci);
    make_gci(BIG, "GXXE");
    make_open_slot(newer, BIG, 41, 1), memcpy(newer + where[XD_SAVE_ROOM], "WHAT", 4), slow_close(newer, BIG);
    put("strange.gci", gci, sizeof gci);
    return 0;
}
