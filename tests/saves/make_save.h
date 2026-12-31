/* Made-up saves for the tests: random numbers in XD's layout, no game data.
 * The scrambling here is written out digit by digit and shares nothing with
 * xd_save.c. */
#ifndef MAKE_SAVE_H
#define MAKE_SAVE_H
#include "../../platform/n3ds/card/xd_save.h"
#include "../../platform/n3ds/card/xd_save_map.h"
#include <stdlib.h>
#include <string.h>

enum { SLOT = XD_SAVE_SLOT, BODY = 0x27FD0, BIG = XD_CONSOLE_ORDER, LITTLE = XD_PORT_ORDER };

static uint32_t rnd_state = 1;
static uint32_t rnd(void) {
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return rnd_state >> 16 ^ rnd_state << 11;
}
static void w16(uint8_t* p, int big, uint32_t v) { p[big ? 0 : 1] = (uint8_t)(v >> 8), p[big ? 1 : 0] = (uint8_t)v; }
static uint32_t r16(const uint8_t* p, int big) { return (uint32_t)p[big ? 0 : 1] << 8 | p[big ? 1 : 0]; }
static void w32(uint8_t* p, int big, uint32_t v) { w16(p + (big ? 0 : 2), big, v >> 16), w16(p + (big ? 2 : 0), big, v & 0xFFFF); }
static uint32_t r32(const uint8_t* p, int big) { return r16(p + (big ? 0 : 2), big) << 16 | r16(p + (big ? 2 : 0), big); }

static void slow_scramble(uint8_t* body, int big, int close) {
    static const int step[4] = {67, 41, 23, 19};
    uint32_t key[4];
    for (int i = 0; i < 4; i++) key[i] = r16(body + 2 * i, big);
    for (uint32_t at = 8; at < BODY; at += 8) {
        uint32_t digit[4][4];
        for (int i = 0; i < 4; i++) {
            uint32_t v = r16(body + at + 2 * i, big);
            w16(body + at + 2 * i, big, close ? v + key[i] : v - key[i]);
            uint32_t sum = (key[i] + step[i]) % 65536;
            for (int d = 0; d < 4; d++) digit[i][d] = sum % 16, sum /= 16;
        }
        for (int i = 0; i < 4; i++) key[i] = digit[0][i] + 16 * digit[1][i] + 256 * digit[2][i] + 4096 * digit[3][i];
    }
}
/* Sum i of the four, over a quarter of the body each. */
static inline uint32_t slow_sum(const uint8_t* body, int big, int i) {
    uint32_t sum = 0;
    for (int k = 0; k < 20474; k++) {
        int at = 2 * (20474 * i + k);
        if (at < 8 || at >= 24) sum += r16(body + at, big);
    }
    return sum;
}
static void slow_close(uint8_t* slot, int big) {
    static const int place[4] = {20, 16, 12, 8};
    uint8_t* body = slot + 8;
    for (int i = 0; i < 4; i++) {
        uint32_t s = slow_sum(body, big, i);
        w16(body + place[i], big, s % 65536), w16(body + place[i] + 2, big, s / 65536);
    }
    slow_scramble(body, big, 1);
}

/* The places of the sections in a made slot, from the start of the slot. */
static uint32_t where[XD_SAVE_SECTIONS];
static uint32_t room_parts[4]; /* where the made room's list and its pieces are, from the start of the room */

static void make_room(uint8_t* p, int big) {
    uint32_t script = 300 + rnd() % 3000, people = 4 + 4 * (rnd() % 700);
    uint8_t* at = p + 0x20 + script;
    memcpy(p, "ANSW", 4);
    room_parts[0] = (uint32_t)(at - p);
    w32(at, big, 0x464C4F52), at += 8;
    for (int i = 0; i < 3; i++) { /* pieces 0x13 to 0x15 */
        uint32_t id = (uint32_t)(0x13 + i), size = i == 0 ? people : i == 1 ? 0x84 : 52;
        room_parts[1 + i] = (uint32_t)(at - p);
        w32(at, big, id), w32(at + 4, big, size + 8), at += 8;
        if (i == 0) memcpy(at, "\x01\x03\x04", 3);
        if (i == 1) {
            w16(at, big, 0xAA55), w16(at + 2, big, 0);
            for (int k = 0; k < 64; k++) w16(at + 4 + 2 * k, big, rnd() & 0xFFFF);
        }
        if (i == 2) memcpy(at, "\x03\xC7\x00", 3);
        at += size;
    }
    uint32_t used = (uint32_t)(at - p), rest = used - 0x20 - script;
    w32(p + room_parts[0] + 4, big, rest);
    w32(p + 4, big, used), w32(p + 8, big, script), w32(p + 12, big, rest), w32(p + 16, big, 0);
    w32(p + 20, big, used + 100), w16(p + 24, big, 0x123), memset(p + 26, 0, 6);
}

/* Not closed yet, so that a test can change it. */
static void make_open_slot(uint8_t* slot, int big, uint32_t count, int with_room) {
    for (int i = 0; i < SLOT; i++) slot[i] = (uint8_t)rnd();
    uint8_t* body = slot + 8;
    slot[0] = slot[1] = slot[2] = 1, slot[3] = 0;
    w32(slot + 4, big, count);
    int order[XD_SAVE_SECTIONS];
    for (int i = 0; i < XD_SAVE_SECTIONS; i++) order[i] = i;
    for (int i = XD_SAVE_SECTIONS - 1; i > 1; i--) {
        int k = 1 + (int)(rnd() % (unsigned)i), t = order[i];
        order[i] = order[k], order[k] = t;
    }
    uint32_t at = 0;
    for (int i = 0; i < XD_SAVE_SECTIONS; i++) {
        const xd_save_section* s = &xd_save_sections[order[i]];
        w16(body + s->size_at, big, s->size);
        w16(body + s->offset_at, big, at & 0xFFFF), w16(body + s->offset_at + 2, big, at >> 16);
        where[order[i]] = 8 + 0xA0 + at;
        at += s->room;
    }
    w16(body + 0x80, big, 0);
    w16(body + 0x78, big, 0x20), w16(body + 0x7A, big, 0x80), w16(body + 0x7C, big, 0x600);
    w16(body + 0x7E, big, 8), w16(body + 0x82, big, 8);
    uint8_t* room = slot + where[XD_SAVE_ROOM];
    if (with_room) make_room(room, big);
    else memset(room, 0, 0xC800);
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) sum += slot[i];
    w32(slot + where[0] + 0x38, big, sum);
}
static inline void make_slot(uint8_t* slot, int big, uint32_t count, int with_room) {
    make_open_slot(slot, big, count, with_room);
    slow_close(slot, big);
}
static void make_head(uint8_t* head, int big) {
    for (int i = 0; i < 0x6000; i++) head[i] = (uint8_t)rnd();
    uint32_t sum = 0;
    for (int i = 0; i < 0x3A40; i += 4) sum += r32(head + i, big);
    w32(head + 0x3A40, big, sum);
}
#endif
