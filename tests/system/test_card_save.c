/* XD's own file through the CARD calls the game uses: the game sees the port's
 * byte order, the card in the SD card's file holds the console's. Runs with the
 * system layer's tests, see docs/saves.md. */
#include "../../platform/n3ds/card/card_fs.h"
#include "../../platform/n3ds/card/xd_save.h"
#include "../saves/make_save.h"
#include "fake_disc.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/card.h>
#include <dolphin/os.h>

#define CARD_FILE "save/MemoryCardA.USA.raw"
static ATTRIBUTE_ALIGN(32) u8 W[CARD_WORKAREA_SIZE], D[SLOT], E[SLOT], F[XD_SAVE_FILE], G[XD_SAVE_FILE];
static CARDFileInfo I;

static s32 wait(s32 r) {
    if (r < 0) return r;
    while ((r = CARDGetResultCode(0)) == CARD_RESULT_BUSY) OSYieldThread();
    return r;
}
static void begin(void) {
    start_system(DISC_FOLDER);
    CARDInit();
    EQ(wait(CARDMountAsync(0, W, 0, 0)), 0);
    EQ(wait(CARDCheckAsync(0, 0)), 0);
}
/* The file as another machine finds it on the card. */
static void on_card(const u8* card, u8* to) {
    static u8 sys[XD_CARD_SYSTEM * XD_CARD_BLOCK];
    memcpy(sys, card, sizeof sys);
    xd_card_fs fs = {sys, 256, -1, -1};
    int dirty;
    if (xd_card_verify(&fs, 16)) EQ(xd_card_check(&fs, 16, &dirty), 0);
    for (s32 i = 0; i < CARD_MAX_FILE; i++) {
        xd_card_entry e;
        if (!xd_card_used(&fs, i)) continue;
        xd_card_get(&fs, i, &e);
        if (strcmp(e.name, "PokemonXD")) continue;
        u16 b = e.first;
        for (u32 k = 0; k < e.length; k++, b = xd_card_next(&fs, b)) memcpy(to + k * XD_CARD_BLOCK, card + b * XD_CARD_BLOCK, XD_CARD_BLOCK);
        return;
    }
    CHECK(!"the file is on the card");
}
static u8* image(void) { return vh_get(CARD_FILE, 0); }

/* What the game does the first time: make the file, its pictures, two empty slots. */
static void make_file(void) {
    static ATTRIBUTE_ALIGN(32) u8 b[0x6000];
    EQ(CARDOpen(0, "PokemonXD", &I), CARD_RESULT_NOFILE);
    EQ(wait(CARDCreateAsync(0, "PokemonXD", XD_SAVE_FILE, &I, 0)), 0);
    make_head(b, LITTLE);
    EQ(wait(CARDWriteAsync(&I, b, 0x6000, 0, 0)), 0);
    memset(b, 0, sizeof b), b[0] = b[1] = b[2] = 1;
    EQ(wait(CARDWriteAsync(&I, b, 0x2000, (s32)XD_SAVE_SLOT_AT(0), 0)), 0);
    EQ(wait(CARDWriteAsync(&I, b, 0x2000, (s32)XD_SAVE_SLOT_AT(1), 0)), 0);
}

static void saves_and_loads(void) {
    begin();
    make_file();
    for (u32 n = 1; n <= 4; n++) {
        s32 at = (s32)XD_SAVE_SLOT_AT(n & 1);
        make_slot(D, LITTLE, n, n & 1);
        if (n < 4) EQ(wait(CARDWriteAsync(&I, D, SLOT, at, 0)), 0);
        else {
            EQ(wait(CARDWriteAsync(&I, D, 0x26000, at, 0)), 0);
            EQ(wait(CARDWriteAsync(&I, D + 0x26000, 0x2000, at + 0x26000, 0)), 0);
        }
        on_card(image(), F);
        EQ(xd_save_open(F + at, E), BIG);
        slow_scramble(F + at + 8, BIG, 0);
        EQ(r32(F + at + 4, BIG), n);
        EQ(wait(CARDReadAsync(&I, E, 0x200, at, 0)), 0);
        CHECK(!memcmp(D, E, 0x200));
        EQ(wait(CARDReadAsync(&I, E, SLOT, at, 0)), 0);
        CHECK(!memcmp(D, E, SLOT));
    }
    EQ(CARDUnmount(0), 0);
}

static void put_console_save(u8* slot) {
    /* The other machine writes into the file where it lies: right after the system blocks. */
    memcpy(image() + XD_CARD_SYSTEM * XD_CARD_BLOCK + XD_SAVE_SLOT_AT(0), slot, SLOT);
}
static void from_a_gamecube(void) {
    begin();
    make_file();
    make_slot(F, BIG, 30, 1);
    put_console_save(F);
    EQ(wait(CARDReadAsync(&I, D, SLOT, (s32)XD_SAVE_SLOT_AT(0), 0)), 0);
    EQ(xd_save_open(D, E), LITTLE);
    /* saved again without a change: the very same bytes are on the card */
    EQ(wait(CARDWriteAsync(&I, D, SLOT, (s32)XD_SAVE_SLOT_AT(0), 0)), 0);
    on_card(image(), G);
    CHECK(!memcmp(G + XD_SAVE_SLOT_AT(0), F, SLOT));
}
static void cannot_convert_stops(void) {
    begin();
    make_file();
    make_open_slot(F, BIG, 30, 1);
    F[where[XD_SAVE_ROOM]] = 0, slow_close(F, BIG);
    put_console_save(F);
    expect_stop("nothing was changed");
    vh_fail_writes = 1000; /* any write from here on is an error */
    wait(CARDReadAsync(&I, D, 0x200, (s32)XD_SAVE_SLOT_AT(0), 0));
}
static void spoiled_in_memory_stops(void) {
    begin();
    make_file();
    make_slot(D, LITTLE, 3, 1), D[0x5000] ^= 1;
    expect_stop("cannot be stored for a GameCube");
    wait(CARDWriteAsync(&I, D, SLOT, (s32)XD_SAVE_SLOT_AT(0), 0));
}

/* The power goes at every point of a save: the older one is always whole. */
static void save_cut_off(void) {
    begin();
    make_file();
    make_slot(D, LITTLE, 5, 1);
    EQ(wait(CARDWriteAsync(&I, D, SLOT, (s32)XD_SAVE_SLOT_AT(1), 0)), 0);
    make_slot(D, LITTLE, 4, 0);
    EQ(wait(CARDWriteAsync(&I, D, SLOT, (s32)XD_SAVE_SLOT_AT(0), 0)), 0);
    static u8* img;
    u32 size;
    u8* live = vh_get(CARD_FILE, &size);
    img = t_alloc(size, 8, 0);
    memcpy(img, live, size);
    make_slot(D, LITTLE, 6, 1);
    vh_op_count = 0, vh_record = 1;
    EQ(wait(CARDWriteAsync(&I, D, SLOT, (s32)XD_SAVE_SLOT_AT(0), 0)), 0);
    vh_record = 0;
    int cuts = 0;
    for (int i = 0; i < vh_op_count; i++) {
        const vh_op* op = &vh_ops[i];
        if (!op->data) continue;
        for (u32 at = 0; at < op->size; at += 0x1000, cuts++) {
            on_card(img, F);
            EQ(xd_save_open(F + XD_SAVE_SLOT_AT(1), E), BIG);
            EQ(r32(F + XD_SAVE_SLOT_AT(1) + 4, BIG), 5);
            /* 40 pieces of the slot, then the card's directory with the new date */
            if (cuts) EQ(xd_save_open(F + XD_SAVE_SLOT_AT(0), E), cuts < 40 ? -1 : BIG);
            memcpy(img + op->offset + at, op->data + at, 0x1000);
        }
    }
    EQ(cuts, 42);
    on_card(img, F);
    EQ(xd_save_open(F + XD_SAVE_SLOT_AT(0), E), BIG);
}

const Test t_card_save[] = {{"save_saves_and_loads", saves_and_loads}, {"save_from_a_gamecube", from_a_gamecube},
                            {"save_cannot_convert_stops", cannot_convert_stops},
                            {"save_spoiled_in_memory_stops", spoiled_in_memory_stops}, {"save_cut_off", save_cut_off},
                            TEST_LIST_END};
