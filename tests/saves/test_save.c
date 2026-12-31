/* PC tests of the save conversion, with made-up saves. */
#include "make_save.h"
#include "xd_save_card.h"
#include <stdio.h>

static unsigned s_checks, s_failed;
#define SWAP_TO(big) ((big) ? XD_PORT_ORDER : XD_CONSOLE_ORDER) /* the order it is not in */
#define SAME_AS(big) ((big) ? XD_CONSOLE_ORDER : XD_PORT_ORDER)
#define CHECK(x) do { s_checks++; if (!(x)) { if (s_failed++ < 20) printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static uint8_t A[SLOT], B[SLOT], C[SLOT], KEEP[SLOT];
static xd_save_note N;

/* ---- the tables ------------------------------------------------------------------- */

static uint32_t s_sign;
static void walk(const xd_save_part* p, int depth) {
    uint32_t at = 0;
    CHECK(depth < 6 && p->count > 0);
    for (uint32_t i = 0; i < p->count; i++) {
        const xd_save_field* f = &p->fields[i];
        static const uint8_t align[] = {1, 2, 4, 8, 1, 1, 1};
        CHECK(f->at == at); /* no byte left out, none twice */
        CHECK(f->at % align[f->kind] == 0);
        CHECK((f->part != NULL) == (f->kind == XD_PART));
        CHECK(f->count > 0 && f->name[0]);
        at += xd_save_field_size(f);
        s_sign = (s_sign ^ (f->at * 7u + f->count * 131u + f->kind)) * 16777619u;
        if (f->part) walk(f->part, depth + 1);
    }
    CHECK(at == p->size);
}
static void tables(void) {
    uint32_t all = 0;
    for (int i = 0; i < XD_SAVE_SECTIONS; i++) {
        const xd_save_section* s = &xd_save_sections[i];
        if (s->part) {
            CHECK(s->part->size == s->size);
            walk(s->part, 0);
        }
        CHECK(s->room >= s->size && s->room % 16 == 0);
        for (int k = 0; k < i; k++) CHECK(xd_save_sections[k].size_at != s->size_at && xd_save_sections[k].offset_at != s->offset_at);
        all += s->room;
    }
    CHECK(all + 0xA0 <= BODY);
    /* The tables were checked against the game's own code. When this number
     * changes on purpose, run game_source/run.py again and put the new one here. */
    if (s_sign != TABLES) printf("the tables are now 0x%08X\n", (unsigned)s_sign);
    CHECK(s_sign == TABLES);
}

/* ---- conversion there and back --------------------------------------------------------- */

static void round_trips(void) {
    for (int i = 0; i < 120; i++) {
        int big = i & 1, room = i % 3 != 0;
        uint32_t count = i < 4 ? 1u : i < 8 ? 0x00010203u : 1 + rnd() % 5000;
        make_slot(A, big, count, room);
        memcpy(KEEP, A, SLOT);
        CHECK(xd_save_slot(A, B, SWAP_TO(big), &N) == XD_SAVE_CONVERTED);
        CHECK(N.from == big && N.count == count);
        CHECK(!memcmp(A, KEEP, SLOT));
        CHECK(xd_save_slot(B, C, SAME_AS(big), &N) == XD_SAVE_CONVERTED);
        CHECK(N.from == !big && N.count == count);
        CHECK(!memcmp(A, C, SLOT)); /* every byte, also those between the sections */
        CHECK(xd_save_slot(A, C, SAME_AS(big), &N) == XD_SAVE_COPIED);
        CHECK(!memcmp(A, C, SLOT));

        /* Open both with the slow code and compare what is inside. */
        slow_scramble(A + 8, big, 0), slow_scramble(B + 8, !big, 0);
        static const int place[4] = {20, 16, 12, 8};
        for (int k = 0; k < 4; k++) {
            CHECK((r16(B + 8 + place[k], !big) | r16(B + 10 + place[k], !big) << 16) == slow_sum(B + 8, !big, k));
        }
        CHECK(r32(B + 4, !big) == count);
        for (int k = 0; k < 0xA0; k += 2)
            if (k < 8 || k >= 24) CHECK(r16(A + 8 + k, big) == r16(B + 8 + k, !big));
        const uint32_t game = where[0], hero = where[1], pc = where[2], list = where[7], r = where[XD_SAVE_ROOM];
        CHECK(r32(A + game + 0x10, big) == r32(B + game + 0x10, !big));
        /* the play time: a double, so its halves change places too */
        CHECK(r32(A + game + 0x30 + (big ? 0 : 4), big) == r32(B + game + 0x30 + (big ? 4 : 0), !big));
        CHECK(r32(A + hero + 0x8E4, big) == r32(B + hero + 0x8E4, !big));
        CHECK(A[hero + 0x8E0] == B[hero + 0x8E0]);
        for (int m = 0; m < 240; m += 37) {
            uint32_t mon = pc + (uint32_t)(m / 30) * 0x170C + 0x14 + (uint32_t)(m % 30) * 0xC4;
            CHECK(r16(A + mon, big) == r16(B + mon, !big));
            CHECK(r32(A + mon + 0x28, big) == r32(B + mon + 0x28, !big));
            CHECK(A[mon + 0x11] == B[mon + 0x11]);
        }
        CHECK(!memcmp(A + list + 0x48, B + list + 0x48, 8)); /* kept high byte first by the port */
        CHECK(r32(A + list + 0x48 + 0x24, big) == r32(B + list + 0x48 + 0x24, !big));
        CHECK(!memcmp(A + r, room ? "ANSW" : "\0\0\0\0", 4) && !memcmp(A + r, B + r, 4));
        if (room) {
            for (int k = 0; k < 4; k++) CHECK(r32(A + r + room_parts[k], big) == r32(B + r + room_parts[k], !big));
            CHECK(!memcmp(A + r + 0x20, B + r + 0x20, room_parts[0] - 0x20)); /* the script's state */
            CHECK(r16(A + r + room_parts[2] + 8, big) == 0xAA55 && r16(B + r + room_parts[2] + 8, !big) == 0xAA55);
        }
    }
}

/* ---- damage --------------------------------------------------------------------------------- */

static void is_damaged(int big, uint32_t count) {
    static uint8_t other[SLOT];
    memcpy(KEEP, C, SLOT);
    CHECK(xd_save_slot(C, B, SWAP_TO(big), &N) == XD_SAVE_DAMAGED);
    CHECK(!memcmp(C, KEEP, SLOT) && N.text[0]);
    CHECK(xd_save_open(B, other) == -1); /* the game finds it damaged too */
    if (count) CHECK(N.count == count && r32(B + 4, !big) == count);
}
static void damage(void) {
    for (int big = 0; big < 2; big++) {
        make_slot(A, big, 77, 1);
        uint32_t card = where[0] + 8;
        for (int i = 0; i < 300; i++) {
            /* past the first 8 bytes and before the 0x28 random ones at the end */
            uint32_t at = i < 160 ? 16 + (uint32_t)i * 1023 : 8 + rnd() % (BODY - 8);
            memcpy(C, A, SLOT);
            C[at] ^= (uint8_t)(1 << rnd() % 8);
            if (at < 8 + 8) continue; /* the key: everything changes, tested below */
            is_damaged(big, 77);
            /* the number of the card is still readable, for the save that repairs it */
            if (at > 0x200) {
                slow_scramble(B + 8, !big, 0);
                memcpy(C, A, SLOT), slow_scramble(C + 8, big, 0);
                for (int k = 0; k < 8; k++) CHECK(B[card + k] == C[card + 7 - k]);
            }
        }
        for (int at = 8; at < 16; at++) memcpy(C, A, SLOT), C[at] ^= 0x10, is_damaged(big, 77);
        /* cut off after every block of the card, over an older save, erased flash and zeros */
        static uint8_t old[SLOT];
        make_slot(old, big, 75, 1);
        make_slot(A, big, 77, 1);
        for (uint32_t cut = 0x2000; cut < SLOT; cut += 0x2000)
            for (int what = 0; what < 3; what++) {
                memcpy(C, A, cut);
                if (what == 0) memcpy(C + cut, old + cut, SLOT - cut);
                else memset(C + cut, what == 1 ? 0xFF : 0, SLOT - cut);
                is_damaged(big, 77);
            }
        /* the counter and marks in front have a sum of their own */
        memcpy(C, A, SLOT), C[big ? 7 : 4] ^= 4, is_damaged(big, 0);
        memcpy(C, A, SLOT), C[3] = 9, is_damaged(big, 77);
        for (int k = 0; k < 3; k++) {
            memcpy(C, A, SLOT), C[k] = 0;
            CHECK(xd_save_slot(C, B, SWAP_TO(big), &N) == XD_SAVE_DAMAGED && !memcmp(B, C, SLOT));
        }
        /* the last 0x28 bytes mean nothing */
        memcpy(C, A, SLOT), C[SLOT - 1] ^= 1;
        CHECK(xd_save_slot(C, B, SWAP_TO(big), &N) == XD_SAVE_CONVERTED);
    }
    memset(A, 0, SLOT), A[0] = A[1] = A[2] = 1;
    memset(A + 0x2000, 0xFF, SLOT - 0x2000);
    CHECK(xd_save_slot(A, B, XD_CONSOLE_ORDER, &N) == XD_SAVE_EMPTY && !memcmp(A, B, SLOT));
}

/* ---- whole, but not understood ------------------------------------------------------------------ */

static void refused(int big, const char* part_of_reason) {
    slow_close(A, big);
    memcpy(KEEP, A, SLOT);
    xd_save_result r = xd_save_slot(A, B, SWAP_TO(big), &N);
    CHECK(r == XD_SAVE_REFUSED);
    CHECK(strstr(N.text, part_of_reason));
    if (!strstr(N.text, part_of_reason) && s_failed < 20) printf("  got: %s\n", N.text);
    CHECK(!memcmp(A, KEEP, SLOT) && !memcmp(B, KEEP, SLOT));
    CHECK(xd_save_slot(A, B, SAME_AS(big), &N) == XD_SAVE_COPIED); /* no conversion, no problem */
}
static void not_understood(void) {
    for (int big = 0; big < 2; big++) {
        for (int i = 0; i < XD_SAVE_SECTIONS; i++) {
            const xd_save_section* s = &xd_save_sections[i];
            make_open_slot(A, big, 5, 1), w16(A + 8 + s->size_at, big, s->size - 2), refused(big, "bytes, not 0x");
            make_open_slot(A, big, 5, 1), w16(A + 8 + s->offset_at, big, r16(A + 8 + s->offset_at, big) ^ 4);
            refused(big, "section");
            make_open_slot(A, big, 5, 1), w16(A + 8 + s->offset_at + 2, big, 0x7FFF), refused(big, "section");
            if (i) { /* two sections in one place */
                make_open_slot(A, big, 5, 1);
                memcpy(A + 8 + s->offset_at, A + 8 + xd_save_sections[i == 1 ? 2 : 1].offset_at, 4);
                refused(big, "section");
            }
        }
        static const uint8_t flag_sizes[] = {0x78, 0x7A, 0x7C, 0x7E, 0x82};
        for (int i = 0; i < 5; i++) make_open_slot(A, big, 5, 1), w16(A + 8 + flag_sizes[i], big, 4), refused(big, "flags");
        make_open_slot(A, big, 5, 1), w16(A + 8 + 0x80, big, 1), refused(big, "PC section");

#define ROOM (make_open_slot(A, big, 5, 1), A + where[XD_SAVE_ROOM])
#define PIECE(i) (ROOM + room_parts[1 + (i)])
        ROOM[0] = 'X', refused(big, "unknown start");
        w32(ROOM + 4, big, 0xC804), refused(big, "add up");
        w32(ROOM + 8, big, 0xFFFFFFF0), refused(big, "add up");
        w32(ROOM + 12, big, 4), refused(big, "add up");
        uint8_t* p = ROOM;
        w32(p + room_parts[0], big, 0x12345678), refused(big, "list of parts");
        p = ROOM, w32(p + room_parts[0] + 4, big, 8), refused(big, "list of parts");
        p = ROOM, w32(p + room_parts[1], big, 0x16), refused(big, "part number 22");
        p = ROOM, w32(p + room_parts[1] + 4, big, 4), refused(big, "has the size 4");
        p = ROOM, w32(p + room_parts[1] + 4, big, 0xFFFFFFFC), refused(big, "has the size");
        p = ROOM, w32(p + room_parts[3] + 4, big, 56), refused(big, "camera");
        p = ROOM, p[room_parts[3] + 8] = 4, refused(big, "camera");
        p = ROOM, p[room_parts[1] + 10] = 5, refused(big, "people");
        p = ROOM, w16(p + room_parts[2] + 8, big, 0x55AA), refused(big, "collision");
        /* an unswapped one, as a careless converter would leave it */
        p = ROOM, w16(p + room_parts[2] + 8, !big, 0xAA55), refused(big, "collision");
    }
    /* Unknown bytes are kept and counted. */
    for (int i = 0; i < XD_SAVE_SECTIONS; i++) {
        make_open_slot(A, BIG, 5, 0);
        for (int k = 0; k < XD_SAVE_SECTIONS; k++) memset(A + where[k] + (k ? 0 : 0x42), 0, xd_save_sections[k].size - (k ? 0 : 0x42));
        memset(A + where[0], 0, 8);
        uint32_t want = i == 1 ? 2 : 0;
        if (want) A[where[1] + 0x960] = 1, A[where[1] + 0x977] = 2;
        slow_close(A, BIG);
        CHECK(xd_save_slot(A, B, XD_PORT_ORDER, &N) == XD_SAVE_CONVERTED);
        CHECK(N.unknown == want && (N.text[0] != 0) == (want != 0));
        slow_scramble(B + 8, LITTLE, 0);
        if (want) CHECK(B[where[1] + 0x960] == 1 && B[where[1] + 0x977] == 2);
    }
    /* Rooms full of nonsense: no crash, and never a wrong success. */
    for (int i = 0; i < 400; i++) {
        int big = i & 1;
        uint8_t* p = ROOM;
        for (int k = 1 + (int)(rnd() % 4); k; k--) {
            uint32_t at = i % 3 ? room_parts[rnd() % 4] + rnd() % 12 : rnd() % 0x20;
            p[at] = (uint8_t)rnd();
        }
        slow_close(A, big);
        xd_save_result r = xd_save_slot(A, B, SWAP_TO(big), &N);
        CHECK(r == XD_SAVE_REFUSED || r == XD_SAVE_CONVERTED);
        if (r != XD_SAVE_CONVERTED) continue;
        CHECK(xd_save_slot(B, C, SAME_AS(big), &N) == XD_SAVE_CONVERTED && !memcmp(A, C, SLOT));
    }
}

/* ---- the whole file ---------------------------------------------------------------------------------- */

static uint8_t F[XD_SAVE_FILE], G[XD_SAVE_FILE], H[XD_SAVE_FILE], F0[XD_SAVE_FILE];
static void whole_file(void) {
    xd_save_note n[2];
    for (int big = 0; big < 2; big++) {
        make_head(F, big);
        make_slot(F + XD_SAVE_SLOT_AT(0), big, 8, 1), make_slot(F + XD_SAVE_SLOT_AT(1), big, 9, 0);
        memcpy(F0, F, sizeof F);
        CHECK(xd_save_file(F, G, SWAP_TO(big), n) && n[0].count == 8 && n[1].count == 9);
        CHECK(!memcmp(F, F0, sizeof F));
        uint32_t sum = 0;
        for (int i = 0; i < 0x3A40; i += 4) sum += r32(G + i, !big);
        CHECK(r32(G + 0x3A40, !big) == sum);
        CHECK(!memcmp(F, G, 0x3A40) && !memcmp(F + 0x3A44, G + 0x3A44, 0x6000 - 0x3A44)); /* pictures stay */
        CHECK(xd_save_file(G, H, SAME_AS(big), n) && !memcmp(F, H, sizeof F));

        F[XD_SAVE_SLOT_AT(1) + 0x9000] ^= 1; /* the newer one damaged */
        CHECK(xd_save_file(F, G, SWAP_TO(big), n) && n[0].result == XD_SAVE_CONVERTED && n[1].result == XD_SAVE_DAMAGED);
        F[XD_SAVE_SLOT_AT(0) + 0x9000] ^= 1; /* and the other */
        CHECK(!xd_save_file(F, G, SWAP_TO(big), n));
        make_open_slot(F + XD_SAVE_SLOT_AT(0), big, 8, 1);
        F[XD_SAVE_SLOT_AT(0) + where[XD_SAVE_ROOM]] = 0;
        slow_close(F + XD_SAVE_SLOT_AT(0), big);
        memcpy(F + XD_SAVE_SLOT_AT(1), F0 + XD_SAVE_SLOT_AT(1), SLOT);
        CHECK(!xd_save_file(F, G, SWAP_TO(big), n) && n[0].result == XD_SAVE_REFUSED && n[1].result == XD_SAVE_CONVERTED);
        F[0x100] ^= 1; /* a wrong sum over the pictures stays as it is */
        memcpy(G, F, 0x6000);
        CHECK(!xd_save_icon(G, SWAP_TO(big)) && !memcmp(F, G, 0x6000));
    }
}

/* ---- between the game and the card ------------------------------------------------------------------------ */

static uint8_t CARD[XD_SAVE_FILE];
static char WHY[256];
static int card_write(const uint8_t* d, uint32_t len, uint32_t at) {
    xd_save_card_step s;
    if (!xd_save_card_write(d, len, at, &s, WHY)) return 0;
    CHECK(s.length == len && s.offset == at && s.data != NULL);
    memcpy(CARD + s.offset, s.data, s.length);
    return 1;
}
static int card_read(uint8_t* d, uint32_t len, uint32_t at) {
    xd_save_card_step s;
    xd_save_card_read(d, len, at, &s);
    CHECK(s.offset + s.length <= XD_SAVE_FILE);
    memcpy(s.data ? s.data : d, CARD + s.offset, s.length);
    int ok = xd_save_card_read_done(d, len, at, WHY);
    if (ok) CHECK(s.offset <= at && s.offset + s.length >= at + len);
    return ok;
}
static void on_the_card(void) {
    static uint8_t buf[XD_SAVE_SLOT + 0x400];
    CHECK(xd_save_card_is_ours((const uint8_t*)"GXXE", (const uint8_t*)"01", "PokemonXD", XD_SAVE_FILE));
    CHECK(!xd_save_card_is_ours((const uint8_t*)"GXXP", (const uint8_t*)"01", "PokemonXD", XD_SAVE_FILE));
    CHECK(!xd_save_card_is_ours((const uint8_t*)"GXXE", (const uint8_t*)"01", "PokemonXD2", XD_SAVE_FILE));
    memset(CARD, 0xFF, sizeof CARD);
    make_head(buf, LITTLE);
    CHECK(card_write(buf, 0x6000, 0));
    CHECK(card_read(G, 0x4000, 0) && !memcmp(G, buf, 0x4000));
    CHECK(memcmp(CARD, buf, 0x4000));
    CHECK(card_write(buf, 0x4000, 0));
    memset(buf, 0, 0x2000), buf[0] = buf[1] = buf[2] = 1;
    for (uint32_t i = 0; i < 2; i++) {
        CHECK(card_write(buf, 0x2000, XD_SAVE_SLOT_AT(i)));
        CHECK(card_read(G, 0x200, XD_SAVE_SLOT_AT(i)) && !memcmp(G, buf, 0x200));
    }
    for (uint32_t i = 0; i < 6; i++) {
        uint32_t at = XD_SAVE_SLOT_AT(i & 1);
        make_slot(A, LITTLE, 1 + i, i & 1);
        memcpy(buf, A, SLOT);
        if (i < 3) CHECK(card_write(buf, SLOT, at));
        else {
            CHECK(card_write(buf, 0x26000, at));
            xd_save_slot(CARD + at, B, XD_CONSOLE_ORDER, &N);
            CHECK(N.result == XD_SAVE_DAMAGED); /* no use before the second step */
            CHECK(card_write(buf + 0x26000, 0x2000, at + 0x26000));
        }
        CHECK(!memcmp(buf, A, SLOT)); /* the game's own copy stays */
        CHECK(xd_save_open(CARD + at, B) == BIG);
        CHECK(card_read(G, 0x200, at) && !memcmp(G, A, 0x200));
        CHECK(card_read(G, SLOT, at) && !memcmp(G, A, SLOT));
    }
    /* writes the game never makes */
    make_slot(A, LITTLE, 9, 1), memcpy(buf, A, SLOT);
    memcpy(F0, CARD, sizeof CARD);
    CHECK(!card_write(buf + 0x26000, 0x2000, XD_SAVE_SLOT_AT(0) + 0x26000) && WHY[0]);
    CHECK(!card_write(buf, 0x2000, XD_SAVE_SLOT_AT(0)));
    CHECK(!card_write(buf, 0x4000, XD_SAVE_SLOT_AT(0)));
    CHECK(!card_write(buf, SLOT, XD_SAVE_SLOT_AT(0) + 0x2000));
    CHECK(!card_write(buf, 0x2000, 0));
    buf[0x5000] ^= 1;
    CHECK(!card_write(buf, SLOT, XD_SAVE_SLOT_AT(0)));
    CHECK(!memcmp(F0, CARD, sizeof CARD));
    memcpy(buf, A, SLOT);
    CHECK(card_write(buf, 0x26000, XD_SAVE_SLOT_AT(0)));
    buf[0x26010] ^= 1;
    CHECK(!card_write(buf + 0x26000, 0x2000, XD_SAVE_SLOT_AT(0) + 0x26000));

    /* and reads it never makes */
    CHECK(!card_read(G, 0x400, 0x5E00) && !card_read(G, sizeof G, 0));
    CHECK(!card_read(G, 0x400, XD_SAVE_SLOT_AT(1) - 0x200));

    /* a card from before this file existed: still in the port's order */
    make_slot(CARD + XD_SAVE_SLOT_AT(0), LITTLE, 20, 1);
    CHECK(card_read(G, SLOT, XD_SAVE_SLOT_AT(0)) && !memcmp(G, CARD + XD_SAVE_SLOT_AT(0), SLOT));
    /* a damaged one reaches the game with its number, and is damaged there */
    make_slot(CARD + XD_SAVE_SLOT_AT(0), BIG, 21, 1), CARD[XD_SAVE_SLOT_AT(0) + 0x8000] ^= 1;
    CHECK(card_read(G, SLOT, XD_SAVE_SLOT_AT(0)) && r32(G + 4, LITTLE) == 21 && xd_save_open(G, B) == -1);
    /* one that cannot be converted is not handed over at all */
    make_open_slot(CARD + XD_SAVE_SLOT_AT(0), BIG, 22, 1);
    CARD[XD_SAVE_SLOT_AT(0) + where[XD_SAVE_ROOM]] = 0, slow_close(CARD + XD_SAVE_SLOT_AT(0), BIG);
    memset(G, 0xEE, SLOT);
    CHECK(!card_read(G, 0x200, XD_SAVE_SLOT_AT(0)) && G[0] == 0xEE && strstr(WHY, "number 22") && strstr(WHY, "nothing was changed"));
}

int main(void) {
    static const struct { const char* name; void (*run)(void); } tests[] = {
        {"tables", tables}, {"round trips", round_trips}, {"damage", damage}, {"not understood", not_understood},
        {"whole file", whole_file}, {"on the card", on_the_card},
    };
    for (unsigned i = 0; i < sizeof tests / sizeof tests[0]; i++) {
        unsigned c = s_checks, f = s_failed;
        tests[i].run();
        printf("%-16s %7u checks, %u failed\n", tests[i].name, s_checks - c, s_failed - f);
    }
    printf("%u checks, %u failed\n", s_checks, s_failed);
    return s_failed != 0;
}
