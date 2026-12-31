/* Linking a made-up module: header, two data sections, bss, a _prolog that
 * stores a table's address and a count into main-program variables. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "test.h"
#include <string.h>

enum { TEXT = 1, DATA = 2, RO = 3, BSS = 4 };
static u8* R;
static u32 s_rel_at;
static u32 s_table_var, s_count_var;
#define VAR_TABLE 0x80005010u
#define VAR_COUNT 0x8000D014u /* its low half counts as negative in an instruction */

static void* resolve(u32 a, int is_store) {
    if (a == VAR_TABLE) return CHECK(is_store), &s_table_var;
    if (a == VAR_COUNT) return CHECK(is_store), &s_count_var;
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
    expect_stop("not a plain store");
    for (u32 a = 0x400; a < s_rel_at; a += 8)
        if (xd_be32(R + a + 4) == FAKE_DATA + 0x20) R[a + 2] = 201;
    xd_put32(R + 0x204, 0x48000001); /* bl */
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

const Test t_rel[] = {{"module_links", links}, {"module_unmapped_variable_stops", unmapped_stops},
                      {"module_odd_prolog_stops", odd_prolog_stops},
                      {"module_prolog_with_a_frame", prolog_with_a_frame},
                      {"module_prolog_unknown_value_stops", prolog_unknown_value_stops},
                      {"module_prolog_without_end_stops", prolog_without_end_stops}, {"module_damaged_stops", damaged_stops}, TEST_LIST_END};
