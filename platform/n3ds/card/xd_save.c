/* See xd_save.h and docs/saves.md. */
#include "xd_save.h"
#include "xd_save_map.h"
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

enum {
    BODY_AT = 8,            /* what comes before is not scrambled */
    BODY = 0x27FD0,         /* scrambled bytes; 0x28 random ones follow */
    SECTIONS_AT = 0xA0,     /* in the body */
    SUMMED = 0x4FFA,        /* 16-bit numbers under one sum */
    ROOM_SIZE = 0xC800,
};

static u32 get(const u8* p, int n, int order) {
    u32 v = 0;
    for (int i = 0; i < n; i++) v = v << 8 | p[order == XD_CONSOLE_ORDER ? i : n - 1 - i];
    return v;
}
static void put(u8* p, int n, int order, u32 v) {
    for (int i = 0; i < n; i++, v >>= 8) p[order == XD_CONSOLE_ORDER ? n - 1 - i : i] = (u8)v;
}
static u32 get16(const u8* p, int order) {
    return order == XD_CONSOLE_ORDER ? (u32)(p[0] << 8 | p[1]) : (u32)(p[1] << 8 | p[0]);
}
static void put16(u8* p, int order, u32 v) {
    p[order == XD_CONSOLE_ORDER] = (u8)v, p[order != XD_CONSOLE_ORDER] = (u8)(v >> 8);
}

/* ---- scrambling and sums ---------------------------------------------------------- */

/* The key is four 16-bit numbers. After each use, 67, 41, 23 and 19 are added,
 * then the numbers are taken apart into 4 x 4 hex digits and rows and columns
 * change places. */
static u64 next_key(u64 k) {
    const u64 each = 0x7FFF7FFF7FFF7FFFull, add = 67ull | 41ull << 16 | 23ull << 32 | 19ull << 48;
    k = ((k & each) + add) ^ (k & ~each); /* four sums, no carry between them */
    u64 t = (k ^ k >> 12) & 0x0000F0F00000F0F0ull;
    k ^= t ^ t << 12;
    t = (k ^ k >> 24) & 0x00000000FF00FF00ull;
    return k ^ t ^ t << 24;
}

/* sign +1 scrambles, -1 opens. The first four numbers are the key itself. */
static void scramble(u8* body, u32 bytes, int order, int sign) {
    u64 key = 0;
    for (int i = 0; i < 4; i++) key |= (u64)get16(body + 2 * i, order) << (16 * i);
    for (u32 at = 8; at < bytes; at += 8) {
        for (int i = 0; i < 4; i++) {
            u32 k = (u32)(key >> (16 * i)) & 0xFFFF, v = get16(body + at + 2 * i, order);
            put16(body + at + 2 * i, order, sign > 0 ? v + k : v - k);
        }
        key = next_key(key);
    }
}

/* The four sums stand last to first at 0x08, each low half first, and count as
 * zero in the first sum. */
static u8* sum_place(u8* body, int i) { return body + 0x14 - 4 * i; }
static u32 stored_sum(const u8* body, int i, int order) {
    const u8* p = body + 0x14 - 4 * i;
    return get16(p, order) | get16(p + 2, order) << 16;
}
static u32 real_sum(const u8* body, int i, int order) {
    u32 sum = 0;
    for (u32 k = i * SUMMED; k < (i + 1u) * SUMMED; k++)
        if (k < 4 || k >= 12) sum += get16(body + 2 * k, order);
    return sum;
}
static int sums_right(const u8* body, int order) {
    for (int i = 0; i < 4; i++)
        if (stored_sum(body, i, order) != real_sum(body, i, order)) return 0;
    return 1;
}
static void set_sums(u8* body, int order) {
    for (int i = 0; i < 4; i++) {
        u32 s = real_sum(body, i, order);
        put16(sum_place(body, i), order, s & 0xFFFF);
        put16(sum_place(body, i) + 2, order, s >> 16);
    }
}

int xd_save_open(const u8* slot, u8* plain) {
    for (int order = XD_CONSOLE_ORDER; order >= XD_PORT_ORDER; order--) {
        memcpy(plain, slot, XD_SAVE_SLOT);
        scramble(plain + BODY_AT, BODY, order, -1);
        if (sums_right(plain + BODY_AT, order)) return order;
    }
    return -1;
}

void xd_save_close(u8* plain, xd_order order) {
    set_sums(plain + BODY_AT, order);
    scramble(plain + BODY_AT, BODY, order, +1);
}

/* ---- the room the player saved in ---------------------------------------------------- */

#define REFUSE(...) return snprintf(why, XD_WHY, __VA_ARGS__), 0
enum { XD_WHY = sizeof((xd_save_note*)0)->text };

/* "ANSW" and sizes, the script's state, then "FLOR" with one piece for each part
 * of the game that has something to keep. The script's state, the people and
 * the field camera go through the game's own byte streams, which always write
 * the high byte first. That leaves the headers and the collision switches. */
static int swap_room(u8* p, int from, char* why) {
    u32 used = get(p + 4, 4, from);
    if (!used) return 1; /* no room saved */
    u32 script = get(p + 8, 4, from), rest = get(p + 12, 4, from);
    if (memcmp(p, "ANSW", 4) || used > ROOM_SIZE || script > used || rest > used || 0x20 + script + rest != used ||
        rest < 8)
        REFUSE("The saved room has an unknown start or sizes that do not add up.");
    u8 *at = p + 0x20 + script, *end = p + used;
    if (get(at, 4, from) != 0x464C4F52 /* FLOR */ || get(at + 4, 4, from) != rest)
        REFUSE("The saved room's list of parts does not start where it should.");
    xd_save_swap_numbers(at, 2, 4);
    for (at += 8; at < end;) {
        u32 left = (u32)(end - at);
        if (left < 8) REFUSE("The saved room ends in the middle of a part.");
        u32 id = get(at, 4, from), size = get(at + 4, 4, from);
        u8* data = at + 8;
        if (size < 8 || size > left || size % 4) REFUSE("Part %u of the saved room has the size %u.", (unsigned)id, (unsigned)size);
        switch (id) {
        case 0x13: /* people */
            if (size < 12 || data[0] != 0x01 || data[1] != 0x03 || data[2] != 4)
                REFUSE("The people in the saved room are in an unknown format.");
            break;
        case 0x14: /* collision */
            if (size != 8 + 0x84 || get(data, 2, from) != 0xAA55)
                REFUSE("The collision data of the saved room is in an unknown format.");
            xd_save_swap_numbers(data, 0x42, 2);
            break;
        case 0x15: /* field camera */
            if (size != 8 + 52 || data[0] != 0x03 || data[1] != 0xC7 || data[2] != 0)
                REFUSE("The camera of the saved room is in an unknown format.");
            break;
        default: REFUSE("The saved room has a part number %u, which is not known.", (unsigned)id);
        }
        xd_save_swap_numbers(at, 2, 4);
        at += size;
    }
    xd_save_swap_numbers(p + 4, 5, 4);  /* sizes, a zero, the largest size so far */
    xd_save_swap_numbers(p + 0x18, 1, 2); /* and the room it was in */
    return 1;
}

/* ---- the sections --------------------------------------------------------------------- */

static u32 low_first(const u8* p, int order) { return get16(p, order) | get16(p + 2, order) << 16; }

static int check_layout(const u8* body, int order, char* why) {
    static const struct { u8 at; u16 size; } flag_sets[] = {{0x78, 0x20}, {0x7A, 0x80}, {0x7C, 0x600}, {0x7E, 8}, {0x82, 8}};
    u32 all = 0, taken = 0;
    for (int i = 0; i < XD_SAVE_SECTIONS; i++) {
        const xd_save_section* s = &xd_save_sections[i];
        u32 size = get16(body + s->size_at, order), at = low_first(body + s->offset_at, order);
        if (s->size_at == 0x1C) size |= get16(body + 0x80, order) << 16; /* only the PC's size has a high half */
        if (size != s->size)
            REFUSE("Its %s section has 0x%X bytes, not 0x%X. It may be from another version of the game.", s->name, (unsigned)size,
                   (unsigned)s->size);
        /* The sections stand side by side in any order, so each must start at 0
         * or where another one ends. All different and in range is then enough. */
        int starts_well = at == 0;
        for (int k = 0; k < XD_SAVE_SECTIONS && !starts_well; k++)
            starts_well = k != i && low_first(body + xd_save_sections[k].offset_at, order) + xd_save_sections[k].room == at;
        for (int k = 0; k < i; k++)
            if (low_first(body + xd_save_sections[k].offset_at, order) == at) starts_well = 0;
        if (!starts_well || at > BODY || at + s->room > BODY - SECTIONS_AT || (i == 0) != (at == 0))
            REFUSE("Its %s section is not where a section can be.", s->name);
        if (at + s->room > all) all = at + s->room;
        taken += s->room;
    }
    if (all != taken) REFUSE("Its sections do not fit together.");
    for (u32 i = 0; i < sizeof flag_sets / sizeof flag_sets[0]; i++)
        if (get16(body + flag_sets[i].at, order) != flag_sets[i].size)
            REFUSE("Its story flags are divided in an unknown way.");
    return 1;
}

static int convert_body(u8* body, int from, xd_save_note* note) {
    if (!check_layout(body, from, note->text)) return 0;
    for (int i = 0; i < XD_SAVE_SECTIONS; i++) {
        const xd_save_section* s = &xd_save_sections[i];
        u8* data = body + SECTIONS_AT + low_first(body + s->offset_at, from);
        if (s->part) note->unknown += xd_save_swap(s->part, data);
        else if (i == XD_SAVE_ROOM && !swap_room(data, from, note->text)) return 0;
    }
    xd_save_swap_numbers(body, SECTIONS_AT / 2, 2);
    return 1;
}

/* ---- a slot ---------------------------------------------------------------------------- */

/* The game must be able to tell which save this was and that it is broken. */
static void convert_damaged(const u8* in, u8* out, int from, int to) {
    u8* body = out + BODY_AT;
    memcpy(out, in, XD_SAVE_SLOT);
    if (from != to) {
        scramble(body, BODY, from, -1);
        xd_save_swap_numbers(out + 4, 1, 4);
        xd_save_swap_numbers(body, SECTIONS_AT / 2, 2);
        xd_save_swap(xd_save_sections[0].part, body + SECTIONS_AT);
        /* With one chance in a very large number the sums are right now. */
        if (sums_right(body, to)) body[0x9E] ^= 1;
        scramble(body, BODY, to, +1);
    }
}

xd_save_result xd_save_slot(const u8* in, u8* out, xd_order to, xd_save_note* note) {
    memset(note, 0, sizeof *note);
    note->from = -1;
    u32 big = get(in + 4, 4, XD_CONSOLE_ORDER), little = get(in + 4, 4, XD_PORT_ORDER);
    if (in[0] != 1 || in[1] != 1 || in[2] != 1) {
        memcpy(out, in, XD_SAVE_SLOT);
        snprintf(note->text, XD_WHY, "It does not start like an XD save.");
        return note->result = XD_SAVE_DAMAGED;
    }
    if (!big) {
        memcpy(out, in, XD_SAVE_SLOT);
        return note->result = XD_SAVE_EMPTY;
    }
    note->from = xd_save_open(in, out);
    if (note->from < 0) {
        /* A real counter is small, so the order that gives the smaller one is right. */
        note->count = big < little ? big : little;
        convert_damaged(in, out, big < little ? XD_CONSOLE_ORDER : XD_PORT_ORDER, to);
        snprintf(note->text, XD_WHY, "Its sums are wrong: it was damaged or cut off.");
        return note->result = XD_SAVE_DAMAGED;
    }
    note->count = note->from == XD_CONSOLE_ORDER ? big : little;

    /* The game has a fifth check: the first eight bytes, added up. */
    u32 sum = 0;
    for (int i = 0; i < 8; i++) sum += in[i];
    int good = check_layout(out + BODY_AT, note->from, note->text);
    if (good && get(out + BODY_AT + SECTIONS_AT + 0x38, 4, note->from) != sum) {
        note->unknown = 0;
        convert_damaged(in, out, note->from, to);
        snprintf(note->text, XD_WHY, "The sum over its first eight bytes is wrong.");
        return note->result = XD_SAVE_DAMAGED;
    }
    if (good) good = convert_body(out + BODY_AT, note->from, note);
    if (!good || note->from == (int)to) memcpy(out, in, XD_SAVE_SLOT);
    if (good && note->unknown)
        snprintf(note->text, XD_WHY, "%u bytes that the game's code never uses are not zero; they were kept as they are.",
                 (unsigned)note->unknown);
    if (note->from == (int)to) return note->result = XD_SAVE_COPIED; /* fine, even if it could not be converted */
    if (!good) return note->result = XD_SAVE_REFUSED;
    xd_save_swap_numbers(out + 4, 1, 4);
    xd_save_close(out, to);
    return note->result = XD_SAVE_CONVERTED;
}

/* ---- the rest of the file ---------------------------------------------------------------- */

int xd_save_icon(u8* file, xd_order to) {
    enum { SUM_AT = XD_SAVE_ICON - 4 };
    u32 sum[2] = {0, 0};
    for (u32 i = 0; i < SUM_AT; i += 4)
        for (int o = 0; o < 2; o++) sum[o] += get(file + i, 4, o);
    for (int o = 0; o < 2; o++)
        if (get(file + SUM_AT, 4, o) == sum[o]) return put(file + SUM_AT, 4, to, sum[to]), 1;
    return 0;
}

int xd_save_file(const u8* in, u8* out, xd_order to, xd_save_note notes[2]) {
    int good = 0, refused = 0;
    memcpy(out, in, XD_SAVE_SLOT_AT(0));
    xd_save_icon(out, to);
    for (int i = 0; i < 2; i++) {
        xd_save_result r = xd_save_slot(in + XD_SAVE_SLOT_AT(i), out + XD_SAVE_SLOT_AT(i), to, &notes[i]);
        good += r == XD_SAVE_CONVERTED || r == XD_SAVE_COPIED;
        refused += r == XD_SAVE_REFUSED;
    }
    return good && !refused;
}
