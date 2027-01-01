/* Linking a made-up module: header, two data sections, bss, a _prolog that
 * stores a table's address and a count into main-program variables. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "prolog_cases.h"
#include "test.h"
#include <string.h>

enum { TEXT = 1, DATA = 2, RO = 3, BSS = 4 };
static u8* R;
static u32 s_rel_at;
static u32 s_table_var, s_count_var, s_out[8];
#define VAR_TABLE 0x80005010u
#define VAR_COUNT 0x8000D014u /* its low half counts as negative in an instruction */
#define VAR_OUT 0x80006000u

static void* resolve(u32 a, int is_store) {
    if (a == VAR_TABLE) return CHECK(is_store), &s_table_var;
    if (a == VAR_COUNT) return CHECK(is_store), &s_count_var;
    if (a >= VAR_OUT && a < VAR_OUT + sizeof s_out) return &s_out[(a - VAR_OUT) / 4];
    return NULL;
}
static void reloc(u32 step, u32 type, u32 sec, u32 addend) {
    u8* r = R + s_rel_at;
    xd_put16(r, (u16)step);
    r[2] = (u8)type, r[3] = (u8)sec;
    xd_put32(r + 4, addend);
    s_rel_at += 8;
}
static void sect(int i, u32 off, u32 size) {
    xd_put32(R + 0x4C + i * 8, off);
    xd_put32(R + 0x50 + i * 8, size);
}

static void build(void) {
    R = xd_host_alloc(0x1000, 32, XD_MEM_LINEAR);
    xd_put32(R, 88);
    xd_put32(R + 0x0C, 5), xd_put32(R + 0x10, 0x4C);
    xd_put32(R + 0x1C, 2), xd_put32(R + 0x20, 0x40);
    xd_put32(R + 0x28, 0x100), xd_put32(R + 0x2C, 16);
    R[0x30] = TEXT, R[0x33] = BSS;
    xd_put32(R + 0x34, 4); /* _prolog starts 4 bytes in */
    sect(TEXT, 0x200 | 1, 0x40), sect(DATA, 0x300, 0x40), sect(RO, 0x380, 0x20), sect(BSS, 0, 0x40);
    static const u32 code[] = {0,
        0x3C600000,  /* lis r3, table@ha   */
        0x38000007,  /* li r0, 7           */
        0x38630000,  /* addi r3, r3, table@l */
        0x3C800000,  /* lis r4, var@ha     */
        0x90640000,  /* stw r3, var@l(r4)  */
        0x3CA00000,  /* lis r5, count@ha   */
        0x90050000,  /* stw r0, count@l(r5) */
        0x4E800020}; /* blr */
    for (int i = 0; i < 9; i++) xd_put32(R + 0x200 + i * 4, code[i]);
    /* import list 0: this module, 1: main program */
    s_rel_at = 0x400;
    xd_put32(R + 0x100, 88), xd_put32(R + 0x104, s_rel_at);
    reloc(0, 202, DATA, 0);
    reloc(4, 1, RO, 0x10);      /* DATA+4 -> RO+0x10 */
    reloc(8, 1, BSS, 8);        /* DATA+C -> BSS+8 */
    reloc(0, 202, TEXT, 0);
    reloc(6, 6, DATA, 0);       /* lis: high half */
    reloc(8, 4, DATA, 0);       /* addi: low half */
    reloc(0, 203, 0, 0);
    xd_put32(R + 0x108, 0), xd_put32(R + 0x10C, s_rel_at);
    reloc(0, 202, DATA, 0);
    reloc(0x10, 1, 0, FAKE_DATA + 0x20); /* DATA+10 -> main.dol data */
    reloc(0, 202, TEXT, 0);
    reloc(0x12, 6, 0, VAR_TABLE), reloc(4, 4, 0, VAR_TABLE);
    reloc(4, 6, 0, VAR_COUNT), reloc(4, 4, 0, VAR_COUNT);
    reloc(0, 203, 0, 0);
}

/* Put other code in place of the usual _prolog. */
static void prolog(const u32* words, int n) {
    for (u32 a = 0x400; a < s_rel_at; a += 8)
        if (R[a + 2] == 4 || R[a + 2] == 6 || xd_be32(R + a + 4) == FAKE_DATA + 0x20) R[a + 2] = 201;
    sect(TEXT, 0x200 | 1, 4 + 4 * (u32)n);
    for (int i = 0; i < n; i++) xd_put32(R + 0x204 + i * 4, words[i]);
}
#define PROLOG(...) do { static const u32 w_[] = {__VA_ARGS__}; prolog(w_, sizeof w_ / 4); } while (0)

static void links(void) {
    start_system(DISC_FOLDER);
    build();
    u8* bss = xd_host_alloc(0x40, 32, XD_MEM_LINEAR);
    memset(bss, 0x55, 0x40);
    xd_rel_set_resolver(resolve);
#if UINTPTR_MAX > 0xFFFFFFFFu
    /* The window is above 4 GB on a 64-bit PC; leave that one pointer out. */
    for (u32 a = 0x400; a < s_rel_at; a += 8)
        if (xd_be32(R + a + 4) == FAKE_DATA + 0x20) R[a + 2] = 201;
#endif
    CHECK(OSLinkFixed(R, bss));
    EQ(xd_be32(R + 0x304), (uintptr_t)(R + 0x390));
    EQ(xd_be32(R + 0x30C), (uintptr_t)(bss + 8));
#if UINTPTR_MAX == 0xFFFFFFFFu
    EQ(*(u8*)(uintptr_t)xd_be32(R + 0x310), 0x20);
#endif
    EQ(bss[0], 0), EQ(bss[0x3F], 0);
    EQ(s_table_var, (uintptr_t)(R + 0x300)); /* native byte order: it is our variable */
    EQ(s_count_var, 7);
    CHECK(OSUnlink(R));
}

static void unmapped_stops(void) {
    start_system(DISC_FOLDER);
    build();
    expect_stop("80005010, which is not mapped yet");
    for (u32 a = 0x400; a < s_rel_at; a += 8)
        if (xd_be32(R + a + 4) == FAKE_DATA + 0x20) R[a + 2] = 201;
    OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR));
}
static void odd_prolog_stops(void) {
    start_system(DISC_FOLDER);
    build();
    expect_stop("calls 00001234 of module 0 at 0004");
    for (u32 a = 0x400; a < s_rel_at; a += 8)
        if (xd_be32(R + a + 4) == FAKE_DATA + 0x20) R[a + 2] = 201;
    xd_put32(R + 0x204, 0x48000001); /* bl, to a function of the main program */
    for (u32 a = 0x400; a < s_rel_at; a += 8)
        if (R[a + 2] == 6 && R[a + 3] == DATA) R[a + 2] = 201;
        else if (xd_be32(R + a + 4) == VAR_TABLE && R[a + 2] == 6) xd_put16(R + a, 4), R[a + 2] = 10, xd_put32(R + a + 4, 0x1234);
    OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR));
}
static void damaged_stops(void) {
    start_system(DISC_FOLDER);
    build();
    expect_stop("relocation outside its sections");
    xd_put16(R + 0x408, 0x4000);
    OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR));
}

/* A function with a stack frame, a number made in two halves, a value kept on
 * the stack while its register is used for something else. */
static void prolog_with_a_frame(void) {
    start_system(DISC_FOLDER);
    build();
    PROLOG(0x9421FFF0,  /* stwu r1, -16(r1) */
           0x7C0802A6,  /* mflr r0 */
           0x90010014,  /* stw r0, 20(r1) */
           0x3C608001,  /* lis r3, 0x8001 */
           0x3863D014,  /* addi r3, r3, -0x2FEC */
           0x3C801234,  /* lis r4, 0x1234 */
           0x60849678,  /* ori r4, r4, 0x9678 */
           0x90810008,  /* stw r4, 8(r1) */
           0x3880FFFF,  /* li r4, -1 */
           0x80A10008,  /* lwz r5, 8(r1) */
           0x90A30000,  /* stw r5, 0(r3) */
           0x80010014,  /* lwz r0, 20(r1) */
           0x7C0803A6,  /* mtlr r0 */
           0x38210010,  /* addi r1, r1, 16 */
           0x4E800020); /* blr */
    xd_rel_set_resolver(resolve);
    CHECK(OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR)));
    EQ(s_count_var, 0x12349678), EQ(s_table_var, 0);
}
static void prolog_unknown_value_stops(void) {
    start_system(DISC_FOLDER);
    build();
    PROLOG(0x3C608001, 0x90E3D014, 0x4E800020); /* stores r7, which nothing has set */
    xd_rel_set_resolver(resolve);
    expect_stop("could not be worked out");
    OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR));
}
static void prolog_without_end_stops(void) {
    start_system(DISC_FOLDER);
    build();
    PROLOG(0x3C608001, 0x3C608001);
    expect_stop("runs off its section");
    OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR));
}


/* What a compiler makes of a _prolog when it was not told to optimise: a frame
 * that r31 points at, and a way out through r11. XD's modules begin like this. */
static void import_lists(u32 own, u32 main) {
    xd_put32(R + 0x2C, 32);
    xd_put32(R + 0x110, 88), xd_put32(R + 0x114, own);
    xd_put32(R + 0x118, 0), xd_put32(R + 0x11C, main);
}
static void prolog_not_optimised(void) {
    start_system(DISC_FOLDER);
    build();
    PROLOG(0x9421FFE0,  /* 04 stwu r1, -32(r1) */
           0x93E1001C,  /* 08 stw r31, 28(r1) */
           0x7C3F0B78,  /* 0C mr r31, r1 */
           0x3D200000,  /* 10 lis r9, var@ha */
           0x3D400000,  /* 14 lis r10, table@ha */
           0x394A0000,  /* 18 addi r10, r10, table@l */
           0x91490000,  /* 1C stw r10, var@l(r9) */
           0x3D200000,  /* 20 lis r9, count@ha */
           0x3D400000,  /* 24 lis r10, number@ha */
           0x394A0000,  /* 28 addi r10, r10, number@l */
           0x91490000,  /* 2C stw r10, count@l(r9) */
           0x60000000,  /* 30 nop */
           0x397F0020,  /* 34 addi r11, r31, 32 */
           0x83EBFFFC,  /* 38 lwz r31, -4(r11) */
           0x7D615B78,  /* 3C mr r1, r11 */
           0x4E800020); /* 40 blr */
    u32 own = s_rel_at;
    reloc(0, 202, TEXT, 0);
    reloc(0x16, 6, DATA, 0x20), reloc(4, 4, DATA, 0x20);
    reloc(0x0C, 6, BSS, 0x30), reloc(4, 4, BSS, 0x30);
    reloc(0, 203, 0, 0);
    u32 main = s_rel_at;
    reloc(0, 202, TEXT, 0);
    reloc(0x12, 6, 0, VAR_TABLE), reloc(0x0C, 4, 0, VAR_TABLE);
    reloc(4, 6, 0, VAR_COUNT), reloc(0x0C, 4, 0, VAR_COUNT);
    reloc(0, 203, 0, 0);
    import_lists(own, main);
    xd_rel_set_resolver(resolve);
    u8* bss = xd_host_alloc(0x40, 32, XD_MEM_LINEAR);
    CHECK(OSLinkFixed(R, bss));
    EQ(s_table_var, (uintptr_t)(R + 0x320)), EQ(s_count_var, (uintptr_t)(bss + 0x30));
}

/* Each piece has to leave what a PowerPC leaves. */
static void prolog_like_a_powerpc(void) {
    start_system(DISC_FOLDER);
    xd_rel_set_resolver(resolve);
    u8* bss = xd_host_alloc(0x40, 32, XD_MEM_LINEAR);
    build();
    for (u32 p = 0; p < sizeof k_pieces / sizeof k_pieces[0]; p++)
        for (int s = 0; s < SETS; s++) {
            u32 w[60], n = 0;
            w[n++] = 0x7C0802A6, w[n++] = 0x90010004; /* mflr r0; stw r0, 4(r1) */
            w[n++] = 0x3D000000 | START_CR >> 16, w[n++] = 0x61080000 | (START_CR & 0xFFFF); /* lis, ori r8 */
            w[n++] = 0x7D0FF120;                                /* mtcrf 0xFF, r8 */
            w[n++] = 0x39000000 | k_sets[s].carry, w[n++] = 0x3108FFFF; /* li r8, carry; addic r8, r8, -1 */
            for (u32 r = 3; r < 6; r++) {
                u32 v = r == 3 ? k_sets[s].r3 : r == 4 ? k_sets[s].r4 : k_sets[s].r5;
                w[n++] = 0x3C000000 | r << 21 | v >> 16, w[n++] = 0x60000000 | r << 21 | r << 16 | (v & 0xFFFF);
            }
            for (u32 k = 0; k < k_pieces[p].count; k++) w[n++] = k_pieces[p].words[k];
            w[n++] = 0x38C00000, w[n++] = 0x7CC60194, w[n++] = 0x7CE00026; /* li r6, 0; addze r6, r6; mfcr r7 */
            w[n++] = 0x3D008000;                                /* lis r8, 0x8000 */
            for (u32 r = 3; r < 8; r++) w[n++] = 0x90080000 | r << 21 | (0x6000 + (r - 3) * 4);
            w[n++] = 0x80010004, w[n++] = 0x7C0803A6, w[n++] = 0x4E800020; /* lwz r0, 4(r1); mtlr r0; blr */
            prolog(w, (int)n);
            CHECK(OSLinkFixed(R, bss));
            for (u32 k = 0; k < 5; k++)
                if (s_out[k] != k_pieces[p].out[s][k]) t_failed(k_pieces[p].text, (int)(s * 10 + (int)k), "a piece differs", s_out[k], k_pieces[p].out[s][k]);
            t_checks += 5;
        }
}

/* The module's own data: an address in it is one again when it is read, and a
 * call to a function of the module comes back. */
static void prolog_reads_its_data(void) {
    start_system(DISC_FOLDER);
    build();
    PROLOG(0x7C0802A6,  /* 04 mflr r0 */
           0x3D200000,  /* 08 lis r9, data@ha */
           0x39290000,  /* 0C addi r9, r9, data@l */
           0x48000001,  /* 10 bl, linked below */
           0x3D008000,  /* 14 lis r8, 0x8000 */
           0x90686000,  /* 18 stw r3, 0x6000(r8) */
           0x90886004,  /* 1C stw r4, 0x6004(r8) */
           0x7C0803A6,  /* 20 mtlr r0 */
           0x4E800020,  /* 24 blr */
           0x80690004,  /* 28 lwz r3, 4(r9): an address */
           0x2C030000,  /* 2C cmpwi r3, 0 */
           0x4D820020,  /* 30 beqlr */
           0x38630002,  /* 34 addi r3, r3, 2 */
           0x80890020,  /* 38 lwz r4, 0x20(r9) */
           0x90890028,  /* 3C stw r4, 0x28(r9) */
           0x4E800020); /* 40 blr */
    u32 own = s_rel_at;
    reloc(0, 202, TEXT, 0);
    reloc(0x0A, 6, DATA, 0), reloc(4, 4, DATA, 0), reloc(2, 10, TEXT, 0x28);
    reloc(0, 203, 0, 0);
    u32 none = s_rel_at;
    reloc(0, 203, 0, 0);
    import_lists(own, none);
    xd_put32(R + 0x320, 0x01020304);
    xd_rel_set_resolver(resolve);
    CHECK(OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR)));
    EQ(s_out[0], (uintptr_t)(R + 0x392)), EQ(s_out[1], 0x01020304);
    EQ(xd_be32(R + 0x328), 0x01020304);
}

/* One run has to name everything the function can reach: two instructions of
 * the kind for fractions, and not the one behind the end. */
static void prolog_lists_all_stops(void) {
    start_system(DISC_FOLDER);
    build();
    PROLOG(0x2C030000,  /* cmpwi r3, 0 */
           0xEC21102A,  /* fadds f1, f1, f2 */
           0x41820008,  /* beq +8 */
           0x60000000,  /* nop */
           0xC0230000,  /* lfs f1, 0(r3) */
           0x4E800020,  /* blr */
           0xEC21102A); /* not reached */
    expect_stop("instruction EC21102A at 0008, which is not handled\n(the first of 2 problems");
    OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR));
}
#define STOPS(fn, message, ...) \
    static void fn##_stops(void) { \
        start_system(DISC_FOLDER); \
        build(); \
        PROLOG(__VA_ARGS__); \
        xd_rel_set_resolver(resolve); \
        expect_stop(message); \
        OSLinkFixed(R, xd_host_alloc(0x40, 32, XD_MEM_LINEAR)); \
    }
/* lis r8, 0x8000; lwz r3, 0x6000(r8); cmpwi r3, 0; beq: what our variable holds is not the console's value */
STOPS(prolog_asks_main_program, "decides by something that can't be worked out (41820008 at 0010)", 0x3D008000, 0x80686000, 0x2C030000, 0x41820008, 0x4E800020, 0x4E800020)
STOPS(prolog_without_a_way_out, "does not come to an end", 0x48000000)
STOPS(prolog_stores_a_half, "stores less than four bytes in the main program (B0686000", 0x3D008000, 0x38600001, 0xB0686000, 0x4E800020)
STOPS(prolog_jumps_out, "jumps out of its section", 0x3D008000, 0x7D0803A6, 0x4E800020)
STOPS(prolog_wrong_store, "stores to a place that can't be worked out", 0x38600001, 0x907F0000, 0x4E800020)
/* Two variables that are not mapped: both are named. */
STOPS(prolog_two_unmapped, "main program address 80007000, which is not mapped yet (at 000C)\n(the first of 2 problems",
      0x3D008000, 0x38600001, 0x90687000, 0x90687004, 0x4E800020)

#define S(fn) {"module_" #fn "_stops", fn##_stops}
const Test t_rel[] = {{"module_links", links}, {"module_unmapped_variable_stops", unmapped_stops},
                      {"module_odd_prolog_stops", odd_prolog_stops},
                      {"module_prolog_with_a_frame", prolog_with_a_frame},
                      {"module_prolog_not_optimised", prolog_not_optimised},
                      {"module_prolog_like_a_powerpc", prolog_like_a_powerpc},
                      {"module_prolog_reads_its_data", prolog_reads_its_data},
                      S(prolog_unknown_value), S(prolog_without_end), S(prolog_lists_all), S(prolog_asks_main_program),
                      S(prolog_without_a_way_out), S(prolog_stores_a_half), S(prolog_jumps_out), S(prolog_wrong_store),
                      S(prolog_two_unmapped), {"module_damaged_stops", damaged_stops}, TEST_LIST_END};
