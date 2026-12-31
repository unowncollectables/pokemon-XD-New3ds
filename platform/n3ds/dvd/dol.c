/* main.dol from the player's disc.
 *
 * The program in it never runs. The decomp's portable code reads two kinds of
 * data out of it: battle scripts and tables, by GameCube address, and a few
 * pictures, fonts and texts, by name. The sections are copied to the places in
 * the low-memory window that stand for their addresses. */
#include "../os/xd_internal.h"
#include <string.h>

/* SHA-1 of the USA main.dol. Every address below only means something in it. */
static const u8 k_usa[20] = {0xff, 0x9e, 0x75, 0x2e, 0xad, 0x99, 0x14, 0xaf, 0x0b, 0x36,
                             0x3a, 0xe6, 0xc8, 0x31, 0xa3, 0x4c, 0xcc, 0xe1, 0x89, 0xd2};

typedef struct Range {
    u32 start, end;
} Range;
static Range s_text[7], s_bss;
static int s_loaded;

/* ---- SHA-1 ---------------------------------------------------------------- */

/* From the description in FIPS 180-4. The state is one row of 85 words: each
 * round adds a word at the end, and the five newest are the working values, so
 * nothing is shifted along. */
static u32 turn_left(u32 v, int bits) { return v << bits | v >> (32 - bits); }

static void sha_round_block(u32 state[5], const u8* block) {
    static const u32 add[4] = {0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6};
    u32 row[85], message[16];
    for (int i = 0; i < 5; i++) row[4 - i] = state[i];
    for (int i = 0; i < 80; i++) {
        u32* m = &message[i & 15]; /* the last 16 message words, in a ring */
        if (i < 16)
            *m = xd_be32(block + 4 * i);
        else
            *m = turn_left(*m ^ message[(i + 2) & 15] ^ message[(i + 8) & 15] ^ message[(i + 13) & 15], 1);
        u32 newest = row[i + 4], x = row[i + 3], y = row[i + 2], z = row[i + 1], mix;
        switch (i / 20) {
        case 0: mix = z ^ (x & (y ^ z)); break;
        case 2: mix = (x & y) + (z & (x ^ y)); break;
        default: mix = x ^ y ^ z; break;
        }
        row[i + 3] = turn_left(x, 30);
        row[i + 5] = row[i] + mix + *m + add[i / 20] + turn_left(newest, 5);
    }
    for (int i = 0; i < 5; i++) state[i] += row[84 - i];
}

void xd_sha1(const u8* data, u32 size, u8 out[20]) {
    u32 state[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    u8 last[128] = {0}; /* what is left over, the end mark and the length in bits */
    u32 whole = size & ~63u, rest = size - whole, padded = rest + 9 > 64 ? 128 : 64;
    memcpy(last, data + whole, rest);
    last[rest] = 0x80;
    xd_put32(last + padded - 8, size >> 29);
    xd_put32(last + padded - 4, size << 3);
    for (u32 at = 0; at < whole; at += 64) sha_round_block(state, data + at);
    for (u32 at = 0; at < padded; at += 64) sha_round_block(state, last + at);
    for (int i = 0; i < 5; i++) xd_put32(out + 4 * i, state[i]);
}

/* ---- loading --------------------------------------------------------------- */

static int s_check_hash = 1;
/* For tests with a made-up program file. */
void xd_dol_allow_any(void) { s_check_hash = 0; }

void xd_dol_init(void) {
    u8 head[0x100];
    if (xd_disc_read_dol(0, head, sizeof head) != (int32_t)sizeof head) xd_fatal("main.dol could not be read");
    u32 size = sizeof head;
    for (int i = 0; i < 18; i++) {
        u32 end = xd_be32(head + i * 4) + xd_be32(head + 0x90 + i * 4);
        if (xd_be32(head + 0x90 + i * 4) && end > size) size = end;
    }
    if (size > XD_WINDOW_SIZE) xd_fatal("main.dol is damaged");
    u8* file = xd_host_alloc(size, 32, XD_MEM_NORMAL);
    if (!file) xd_fatal("Not enough memory to load main.dol");
    if (xd_disc_read_dol(0, file, size) != (int32_t)size) xd_fatal("main.dol could not be read to its end");
    if (s_check_hash) {
        u8 sum[20];
        xd_sha1(file, size, sum);
        if (memcmp(sum, k_usa, 20) != 0)
            xd_fatal("main.dol is not the original USA one. The port reads tables from fixed places in it");
    }
    for (int i = 0; i < 18; i++) {
        u32 off = xd_be32(head + i * 4), addr = xd_be32(head + 0x48 + i * 4), n = xd_be32(head + 0x90 + i * 4);
        if (!n) continue;
        if (addr < 0x80003100u || addr + n > 0x80000000u + XD_WINDOW_SIZE || addr + n < addr)
            xd_fatal("main.dol section %d lies outside the window (%08X)", i, addr);
        memcpy(xd_gc_ptr(addr), file + off, n);
        if (i < 7) s_text[i] = (Range){addr, addr + n};
    }
    s_bss = (Range){xd_be32(head + 0xD8), xd_be32(head + 0xD8) + xd_be32(head + 0xDC)};
    xd_host_free(file, XD_MEM_NORMAL);
    s_loaded = 1;
}

/* ---- by address ------------------------------------------------------------ */

static void* (*s_resolve)(u32 gc_address, int is_store);
void xd_rel_set_resolver(void* (*resolve)(u32 gc_address, int is_store)) { s_resolve = resolve; }

static int inside(const Range* r, u32 a) { return a >= r->start && a < r->end; }

/* Code and zero-initialised variables exist twice: dead in the window, live in
 * our build. Handing out the dead one would fail quietly. */
static const char* dead_copy(u32 a) {
    for (int i = 0; i < 7; i++)
        if (inside(&s_text[i], a)) return "function";
    return inside(&s_bss, a) ? "variable" : NULL;
}

/* Our counterpart of a main-program address, or NULL when there is none. */
void* xd_main_program(u32 a, int is_store) {
    void* p = s_resolve ? s_resolve(a, is_store) : NULL;
    if (!p) p = xd_dol_map_find(a);
    if (p || is_store || !s_loaded || dead_copy(a)) return p;
    return xd_gc_ptr(a);
}

/* A number the game keeps in place of a pointer: either an address in the
 * original program, or a pointer of ours that PortXD_GameAddressOf stored. */
void* PortXD_GameAddress(u32 a) {
    if ((s32)a >= 0) return (void*)(uintptr_t)a;
    void* p = xd_main_program(a, 0);
    if (!p) {
        const char* what = s_loaded ? dead_copy(a) : "data";
        xd_fatal("The game wants the %s at %08X, which is %s", what ? what : "data", a,
                 s_loaded ? "not mapped yet" : "not loaded yet");
    }
    return p;
}

u32 PortXD_GameAddressOf(const void* p) {
    u32 a = xd_gc_address(p);
    if (a) return a;
    if ((uintptr_t)p > 0x7FFFFFFFu) xd_fatal("Pointer %p cannot be stored in a script", p);
    return (u32)(uintptr_t)p;
}

/* ---- by name ---------------------------------------------------------------- */

/* Filled in by the build from the decomp's symbol list on the builder's own
 * machine (tools/gen_dol_map.py), so no such list is part of this code. */
#pragma weak xd_dol_symbols
#pragma weak xd_dol_symbol_count

void* PortXD_GetDolTable(const char* name) {
    if (!&xd_dol_symbol_count)
        xd_fatal("\"%s\" is needed from main.dol, but the build was made without tools/gen_dol_map.py", name);
    for (u32 i = 0; i < xd_dol_symbol_count; i++)
        if (!strcmp(xd_dol_symbols[i].name, name)) return xd_gc_ptr(xd_dol_symbols[i].address);
    xd_fatal("\"%s\" is not in the build's list of main.dol names", name);
}
