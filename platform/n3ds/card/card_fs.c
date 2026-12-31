#include "card_fs.h"
#include "../os/xd_internal.h"
#include <string.h>

/* Block map: checksum, inverse, counter, free count, last block given out, then
 * one entry per block from 5 up. The entry's index is the block number. */
enum { MAP_SUM = 0, MAP_INV = 2, MAP_COUNT = 4, MAP_FREE = 6, MAP_LAST = 8 };
/* Directory: 127 slots of 64 bytes, and in the place of a 128th: */
enum { DIR_COUNT = 0x1FFA, DIR_SUM = 0x1FFC, DIR_INV = 0x1FFE };
enum { ID_SIZE = 0x22, ID_ENCODING = 0x24, ID_SUM = 0x1FC, ID_INV = 0x1FE };

static u8* dir_copy(const xd_card_fs* fs, int i) { return fs->sys + (1 + i) * XD_CARD_BLOCK; }
static u8* map_copy(const xd_card_fs* fs, int i) { return fs->sys + (3 + i) * XD_CARD_BLOCK; }

static void sums(const u8* p, u32 bytes, u16* sum, u16* inv) {
    u32 a = 0, b = 0;
    for (u32 i = 0; i < bytes; i += 2) a += xd_be16(p + i), b += (u16)~xd_be16(p + i);
    *sum = (u16)a == 0xFFFF ? 0 : (u16)a;
    *inv = (u16)b == 0xFFFF ? 0 : (u16)b;
}

static int sums_match(const u8* p, u32 bytes, const u8* stored) {
    u16 a, b;
    sums(p, bytes, &a, &b);
    return xd_be16(stored) == a && xd_be16(stored + 2) == b;
}

static void seal(const u8* p, u32 bytes, u8* stored) {
    u16 a, b;
    sums(p, bytes, &a, &b);
    xd_put16(stored, a);
    xd_put16(stored + 2, b);
}

static void seal_dir_copy(u8* d) { seal(d, DIR_SUM, d + DIR_SUM); }
static void seal_map_copy(u8* m) { seal(m + MAP_COUNT, XD_CARD_BLOCK - 4, m + MAP_SUM); }

static u64 stir(u64 v) { return (u64)((s64)(v * 1103515245u + 12345) >> 16); }

void xd_card_format(xd_card_fs* fs, u16 megabits, u64 time, const u8 flash[12], u16 encoding) {
    u8* id = fs->sys;
    fs->blocks = (u32)megabits * 0x20000u / XD_CARD_BLOCK;
    memset(id, 0xFF, XD_CARD_BLOCK);
    /* The first 12 bytes are the flash number stirred with the format time by
     * the console's old random generator, so that they can be checked against
     * the card later. */
    u64 rand = time;
    for (int i = 0; i < 12; i++) {
        rand = stir(rand);
        id[i] = (u8)(flash[i] + rand);
        rand = stir(rand) & 0x7FFF;
    }
    xd_put32(id + 0x0C, (u32)(time >> 32));
    xd_put32(id + 0x10, (u32)time);
    xd_put32(id + 0x14, 0); /* clock correction */
    xd_put32(id + 0x18, 0); /* console language: English */
    xd_put32(id + 0x1C, 0); /* no component cable */
    xd_put16(id + 0x20, 0);
    xd_put16(id + ID_SIZE, megabits);
    xd_put16(id + ID_ENCODING, encoding);
    seal(id, ID_SUM, id + ID_SUM);
    for (int i = 0; i < 2; i++) {
        u8* d = dir_copy(fs, i);
        memset(d, 0xFF, XD_CARD_BLOCK);
        xd_put16(d + DIR_COUNT, (u16)i);
        seal_dir_copy(d);
        u8* m = map_copy(fs, i);
        memset(m, 0, XD_CARD_BLOCK);
        xd_put16(m + MAP_COUNT, (u16)i);
        xd_put16(m + MAP_FREE, (u16)(fs->blocks - XD_CARD_SYSTEM));
        xd_put16(m + MAP_LAST, XD_CARD_SYSTEM - 1);
        seal_map_copy(m);
    }
    fs->dir = fs->map = -1;
}

u64 xd_card_serial(const xd_card_fs* fs) {
    u64 v = 0;
    for (int i = 0; i < 32; i += 8) v ^= (u64)xd_be32(fs->sys + i) << 32 | xd_be32(fs->sys + i + 4);
    return v;
}

int xd_card_id_ok(const xd_card_fs* fs, u16 megabits) {
    const u8* id = fs->sys;
    return sums_match(id, ID_SUM, id + ID_SUM) && xd_be16(id + 0x20) == 0 && xd_be16(id + ID_SIZE) == megabits;
}

static u32 count_free(const xd_card_fs* fs, const u8* m) {
    u32 n = 0;
    for (u32 b = XD_CARD_SYSTEM; b < fs->blocks; b++) n += xd_be16(m + b * 2) == 0;
    return n;
}

static int dir_ok(const xd_card_fs* fs, int i) { return sums_match(dir_copy(fs, i), DIR_SUM, dir_copy(fs, i) + DIR_SUM); }
static int map_ok(const xd_card_fs* fs, int i) {
    const u8* m = map_copy(fs, i);
    return sums_match(m + MAP_COUNT, XD_CARD_BLOCK - 4, m) && count_free(fs, m) == xd_be16(m + MAP_FREE);
}

/* Both good: bring the older one up to date and use it, so that the next write
 * lands there. One good: *bad says which one to rebuild. */
static int pick(u8* a, u8* b, int ok_a, int ok_b, u32 counter, int* bad) {
    *bad = -1;
    if (ok_a && ok_b) {
        int older = (s16)(xd_be16(a + counter) - xd_be16(b + counter)) < 0 ? 0 : 1;
        if (older == 0) memcpy(a, b, XD_CARD_BLOCK); else memcpy(b, a, XD_CARD_BLOCK);
        return older;
    }
    if (ok_a) *bad = 1;
    else if (ok_b) *bad = 0;
    return -1;
}

s32 xd_card_verify(xd_card_fs* fs, u16 megabits) {
    int bad;
    if (!xd_card_id_ok(fs, megabits)) {
        fs->dir = fs->map = -1;
        return CARD_RESULT_BROKEN;
    }
    if (xd_be16(fs->sys + ID_ENCODING) != 0) return CARD_RESULT_ENCODING; /* a Japanese card */
    fs->dir = pick(dir_copy(fs, 0), dir_copy(fs, 1), dir_ok(fs, 0), dir_ok(fs, 1), DIR_COUNT, &bad);
    fs->map = pick(map_copy(fs, 0), map_copy(fs, 1), map_ok(fs, 0), map_ok(fs, 1), MAP_COUNT, &bad);
    return fs->dir >= 0 && fs->map >= 0 ? CARD_RESULT_READY : CARD_RESULT_BROKEN;
}

static int block_valid(const xd_card_fs* fs, u32 b) { return b >= XD_CARD_SYSTEM && b < fs->blocks; }

s32 xd_card_check(xd_card_fs* fs, u16 megabits, int* dirty) {
    *dirty = 0;
    if (!xd_card_id_ok(fs, megabits)) return CARD_RESULT_BROKEN;
    if (xd_be16(fs->sys + ID_ENCODING) != 0) return CARD_RESULT_ENCODING;
    if (fs->dir < 0) {
        int bad;
        fs->dir = pick(dir_copy(fs, 0), dir_copy(fs, 1), dir_ok(fs, 0), dir_ok(fs, 1), DIR_COUNT, &bad);
        if (fs->dir < 0) {
            if (bad < 0) return CARD_RESULT_BROKEN;
            memcpy(dir_copy(fs, bad), dir_copy(fs, bad ^ 1), XD_CARD_BLOCK);
            fs->dir = bad;
            *dirty |= 1;
        }
    }
    if (fs->map < 0) {
        int bad;
        fs->map = pick(map_copy(fs, 0), map_copy(fs, 1), map_ok(fs, 0), map_ok(fs, 1), MAP_COUNT, &bad);
        if (fs->map < 0) {
            /* The console gives up when both kinds are damaged. */
            if (bad < 0 || (*dirty & 1)) return CARD_RESULT_BROKEN;
            memcpy(map_copy(fs, bad), map_copy(fs, bad ^ 1), XD_CARD_BLOCK);
            fs->map = bad;
            *dirty |= 2;
        }
    }
    /* Every file's chain must have its stated length and share no block. */
    u8 seen[0x1000 / 8] = {0};
    u8* m = map_copy(fs, fs->map);
    for (s32 f = 0; f < CARD_MAX_FILE; f++) {
        if (!xd_card_used(fs, f)) continue;
        xd_card_entry e;
        xd_card_get(fs, f, &e);
        u32 b = e.first, n = 0;
        for (; b != XD_CARD_NONE && n < e.length; n++) {
            if (!block_valid(fs, b) || (seen[b / 8] >> (b % 8) & 1)) return CARD_RESULT_BROKEN;
            seen[b / 8] |= (u8)(1 << (b % 8));
            b = xd_be16(m + b * 2);
        }
        if (n != e.length || b != XD_CARD_NONE) return CARD_RESULT_BROKEN;
    }
    /* Blocks that no file owns are what an interrupted create or delete leaves. */
    for (u32 b = XD_CARD_SYSTEM; b < fs->blocks; b++)
        if (!(seen[b / 8] >> (b % 8) & 1) && xd_be16(m + b * 2) != 0) xd_put16(m + b * 2, 0), *dirty |= 2;
    u32 avail = count_free(fs, m);
    if (avail != xd_be16(m + MAP_FREE)) xd_put16(m + MAP_FREE, (u16)avail), *dirty |= 2;
    return CARD_RESULT_READY;
}

/* ---- directory ------------------------------------------------------------- */

static u8* slot(const xd_card_fs* fs, s32 file) { return dir_copy(fs, fs->dir) + file * 64; }

int xd_card_used(const xd_card_fs* fs, s32 file) { return slot(fs, file)[0] != 0xFF; }

void xd_card_get(const xd_card_fs* fs, s32 file, xd_card_entry* e) {
    const u8* p = slot(fs, file);
    memcpy(e->game, p, 4);
    memcpy(e->company, p + 4, 2);
    e->banner = p[7];
    memcpy(e->name, p + 8, 32);
    e->time = xd_be32(p + 0x28);
    e->icon_addr = xd_be32(p + 0x2C);
    e->icon_format = xd_be16(p + 0x30);
    e->icon_speed = xd_be16(p + 0x32);
    e->permission = p[0x34];
    e->copies = p[0x35];
    e->first = xd_be16(p + 0x36);
    e->length = xd_be16(p + 0x38);
    e->comment = xd_be32(p + 0x3C);
}

void xd_card_put(xd_card_fs* fs, s32 file, const xd_card_entry* e) {
    u8* p = slot(fs, file);
    memcpy(p, e->game, 4);
    memcpy(p + 4, e->company, 2);
    p[6] = 0xFF;
    p[7] = e->banner;
    memcpy(p + 8, e->name, 32);
    xd_put32(p + 0x28, e->time);
    xd_put32(p + 0x2C, e->icon_addr);
    xd_put16(p + 0x30, e->icon_format);
    xd_put16(p + 0x32, e->icon_speed);
    p[0x34] = e->permission;
    p[0x35] = e->copies;
    xd_put16(p + 0x36, e->first);
    xd_put16(p + 0x38, e->length);
    xd_put16(p + 0x3A, 0xFFFF);
    xd_put32(p + 0x3C, e->comment);
}

void xd_card_clear(xd_card_fs* fs, s32 file) { memset(slot(fs, file), 0xFF, 64); }

u32 xd_card_seal_dir(xd_card_fs* fs) {
    u8* d = dir_copy(fs, fs->dir);
    xd_put16(d + DIR_COUNT, (u16)(xd_be16(d + DIR_COUNT) + 1));
    seal_dir_copy(d);
    return 1u + (u32)fs->dir;
}
void xd_card_dir_done(xd_card_fs* fs) {
    memcpy(dir_copy(fs, fs->dir ^ 1), dir_copy(fs, fs->dir), XD_CARD_BLOCK);
    fs->dir ^= 1;
}

/* ---- block map --------------------------------------------------------------- */

u16 xd_card_next(const xd_card_fs* fs, u16 block) {
    return block_valid(fs, block) ? xd_be16(map_copy(fs, fs->map) + block * 2) : (u16)XD_CARD_NONE;
}

u32 xd_card_free_blocks(const xd_card_fs* fs) { return xd_be16(map_copy(fs, fs->map) + MAP_FREE); }

u16 xd_card_alloc(xd_card_fs* fs, u32 count) {
    u8* m = map_copy(fs, fs->map);
    if (count == 0 || xd_card_free_blocks(fs) < count) return XD_CARD_NONE;
    u32 b = xd_be16(m + MAP_LAST), left = count, prev = 0;
    u16 first = XD_CARD_NONE;
    /* From the block after the last one given out, once around the card. */
    for (u32 tries = 0; left && tries < fs->blocks; tries++) {
        if (!block_valid(fs, ++b)) b = XD_CARD_SYSTEM;
        if (xd_be16(m + b * 2) != 0) continue;
        if (prev) xd_put16(m + prev * 2, (u16)b); else first = (u16)b;
        xd_put16(m + b * 2, XD_CARD_NONE);
        prev = b;
        left--;
    }
    if (left) return XD_CARD_NONE; /* the free count was wrong; caller reports BROKEN */
    xd_put16(m + MAP_LAST, (u16)b);
    xd_put16(m + MAP_FREE, (u16)(xd_card_free_blocks(fs) - count));
    return first;
}

s32 xd_card_release(xd_card_fs* fs, u16 first) {
    u8* m = map_copy(fs, fs->map);
    u32 n = 0;
    for (u32 b = first; b != XD_CARD_NONE;) {
        if (!block_valid(fs, b) || n >= fs->blocks) return CARD_RESULT_BROKEN;
        u32 next = xd_be16(m + b * 2);
        xd_put16(m + b * 2, 0);
        b = next;
        n++;
    }
    xd_put16(m + MAP_FREE, (u16)(xd_card_free_blocks(fs) + n));
    return CARD_RESULT_READY;
}

u32 xd_card_seal_map(xd_card_fs* fs) {
    u8* m = map_copy(fs, fs->map);
    xd_put16(m + MAP_COUNT, (u16)(xd_be16(m + MAP_COUNT) + 1));
    seal_map_copy(m);
    return 3u + (u32)fs->map;
}
void xd_card_map_done(xd_card_fs* fs) {
    memcpy(map_copy(fs, fs->map ^ 1), map_copy(fs, fs->map), XD_CARD_BLOCK);
    fs->map ^= 1;
}
