/* Carries out the start code of a module, _prolog, one PowerPC instruction at
 * a time. On the console it stores the addresses of the module's tables in
 * variables of the main program; here it has to leave the same addresses in
 * ours, so the made-up addresses it was linked with are turned into real ones
 * when they are stored.
 *
 * It knows the processor's whole-number instructions: what a compiler can make
 * of such a function, whether it was told to optimise or not. Its stack is a
 * small one of its own. It may read and write the module's data and call other
 * functions in the same section. Each value is carried with what is known of
 * it: nothing, a plain number, or an address. Where a result would depend on
 * something this file can't know, it counts as unknown, and the game stops if
 * that is ever stored, compared or jumped to. Nothing is skipped or guessed.
 *
 * When an instruction can't be carried out, log.txt gets all of those that the
 * function can reach, not just the first. */
#include "xd_rel.h"
#include "../tables/xd_tables.h"
#include <string.h>

enum { UNKNOWN, NUMBER, OWN /* address in the module */, MAIN /* in the main program */ };
typedef struct Word { u32 bits; u32 is; } Word;

#define STACK 2048u
#define STACK_TOP 0xE0000000u /* made up as well */
#define CALLER 0xF0000000u    /* where _prolog returns to */
#define MOST_STEPS 1000000u

typedef struct Cpu {
    const Module* m;
    const u8 *text, *linked;
    u32 size, pc;
    Word r[32], lr, ctr;
    u32 cr, cr_known;    /* condition bits; bit 0 is the highest, as IBM counts */
    u32 ca, ca_known;    /* the carry */
    u8 stack[STACK], stack_is[STACK];
} Cpu;

/* ---- Which instruction is it ---------------------------------------------- */

enum Op {
    NOT_KNOWN, ADDI, ADDIS, ADDIC, ADDIC_, SUBFIC, MULLI, ORI, ORIS, XORI, XORIS, ANDI_, ANDIS_, CMPI, CMPLI,
    RLWIMI, RLWINM, RLWNM, B, BC, BCLR, BCCTR, LOAD, STORE, LMW, STMW, LOADX, STOREX,
    ADD, ADDC, ADDE, ADDZE, ADDME, SUBF, SUBFC, SUBFE, SUBFZE, SUBFME, NEG, MULLW, MULHW, MULHWU, DIVW, DIVWU,
    AND, ANDC, OR, ORC, NOR, NAND, XOR, EQV, SLW, SRW, SRAW, SRAWI, CNTLZW, EXTSB, EXTSH, CMP, CMPL,
    MFLR, MTLR, MFCTR, MTCTR, MFCR, MTCRF, MCRF, CR_LOGIC, NO_EFFECT
};

#define D(number, op) {0xFC000000u, (u32)(number) << 26, op}
#define X(number, op) {0xFC0007FEu, 31u << 26 | (number) << 1, op}
#define XL(number, op) {0xFC0007FEu, 19u << 26 | (number) << 1, op}
static const struct { u32 mask, value; u8 op; } k_ops[] = {
    D(7, MULLI), D(8, SUBFIC), D(10, CMPLI), D(11, CMPI), D(12, ADDIC), D(13, ADDIC_), D(14, ADDI), D(15, ADDIS),
    D(16, BC), D(18, B), D(20, RLWIMI), D(21, RLWINM), D(23, RLWNM), D(24, ORI), D(25, ORIS), D(26, XORI), D(27, XORIS),
    D(28, ANDI_), D(29, ANDIS_), D(46, LMW), D(47, STMW),
    /* lwz lwzu lbz lbzu, stw stwu stb stbu, lhz lhzu lha lhau, sth sthu */
    {0xF0000000u, 32u << 26, LOAD}, {0xF0000000u, 36u << 26, STORE}, {0xF0000000u, 40u << 26, LOAD}, {0xF8000000u, 44u << 26, STORE},
    XL(0, MCRF), XL(16, BCLR), XL(528, BCCTR), XL(150, NO_EFFECT), XL(33, CR_LOGIC), XL(129, CR_LOGIC), XL(193, CR_LOGIC),
    XL(225, CR_LOGIC), XL(257, CR_LOGIC), XL(289, CR_LOGIC), XL(417, CR_LOGIC), XL(449, CR_LOGIC),
    X(0, CMP), X(32, CMPL), X(266, ADD), X(10, ADDC), X(138, ADDE), X(202, ADDZE), X(234, ADDME), X(40, SUBF), X(8, SUBFC),
    X(136, SUBFE), X(200, SUBFZE), X(232, SUBFME), X(104, NEG), X(235, MULLW), X(75, MULHW), X(11, MULHWU), X(491, DIVW),
    X(459, DIVWU), X(28, AND), X(60, ANDC), X(444, OR), X(412, ORC), X(124, NOR), X(476, NAND), X(316, XOR), X(284, EQV),
    X(24, SLW), X(536, SRW), X(792, SRAW), X(824, SRAWI), X(26, CNTLZW), X(954, EXTSB), X(922, EXTSH), X(19, MFCR), X(144, MTCRF),
    X(23, LOADX), X(55, LOADX), X(87, LOADX), X(119, LOADX), X(279, LOADX), X(311, LOADX), X(343, LOADX), X(375, LOADX),
    X(151, STOREX), X(183, STOREX), X(215, STOREX), X(247, STOREX), X(407, STOREX), X(439, STOREX),
    {0xFC1FFFFFu, 0x7C0802A6u, MFLR}, {0xFC1FFFFFu, 0x7C0803A6u, MTLR}, {0xFC1FFFFFu, 0x7C0902A6u, MFCTR}, {0xFC1FFFFFu, 0x7C0903A6u, MTCTR},
    /* sync, eieio, and hints about the cache */
    X(598, NO_EFFECT), X(854, NO_EFFECT), X(54, NO_EFFECT), X(86, NO_EFFECT), X(246, NO_EFFECT), X(278, NO_EFFECT), X(982, NO_EFFECT),
};
static enum Op op_of(u32 i) {
    for (u32 k = 0; k < sizeof k_ops / sizeof k_ops[0]; k++)
        if ((i & k_ops[k].mask) == k_ops[k].value) return (enum Op)k_ops[k].op;
    return NOT_KNOWN;
}

/* ---- Saying what can't be done ---------------------------------------------- */

static u32 signed16(u32 i) { return (u32)(s32)(s16)(u16)i; }
static u32 far_way(u32 i) { return ((i & 0x03FFFFFCu) ^ 0x02000000u) - 0x02000000u; }

static int is_branch(enum Op op) { return op == B || op == BC; }

/* Follows every way through the function, and names each instruction on it
 * that this file has no answer for. Returns how many. */
static u32 list_all(const Cpu* c) {
    u32 words = c->size / 4, id = c->m->id, found = 0;
    u8* state = xd_host_alloc(words + 1, 4, XD_MEM_NORMAL); /* 1: to look at, 2: done */
    if (!state) return 0;
    state[c->m->prolog / 4] = 1;
    for (int again = 1; again;) {
        again = 0;
        for (u32 w = 0; w < words; w++) {
            if (state[w] != 1) continue;
            state[w] = 2;
            u32 i = xd_be32(c->text + w * 4), next = w + 1;
            enum Op op = op_of(i);
            if (is_branch(op)) {
                u32 to = w + (op == B ? far_way(i) : signed16(i & 0xFFFC)) / 4;
                to &= 0x3FFFFFFFu;
                if (c->linked[w] != LINKED_OUT && to < words && !state[to]) state[to] = 1, again = 1;
                if (op == B && !(i & 1)) next = words;
            } else if ((op == BCLR || op == BCCTR) && !(i & 1) && (i >> 21 & 0x14) == 0x14) {
                next = words; /* always leaves */
            }
            if (next < words && !state[next]) state[next] = 1, again = 1;
        }
    }
    for (u32 w = 0; w < words; w++) {
        u32 module = 0;
        if (!state[w]) continue;
        u32 i = xd_be32(c->text + w * 4);
        if (op_of(i) == NOT_KNOWN) {
            found++;
            xd_module_problem("Module %u: _prolog has the instruction %08X at %04X, which is not handled", id, i, w * 4);
        } else if (c->linked[w] == LINKED_OUT) {
            const u8* r = xd_rel_entry(c->m, c->m->prolog_section, w * 4, 4, &module);
            found++;
            xd_module_problem(is_branch(op_of(i)) ? "Module %u: _prolog calls %08X of module %u at %04X, which is not handled"
                                                  : "Module %u: _prolog needs %08X of module %u at %04X in a way that is not handled",
                              id, r ? xd_be32(r + 4) : 0, module, w * 4);
        }
    }
    xd_host_free(state, XD_MEM_NORMAL);
    return found;
}

static void __attribute__((noreturn)) stop(const Cpu* c, const char* why) {
    /* When the stop has another cause, it comes first. */
    int known = op_of(xd_be32(c->text + c->pc)) != NOT_KNOWN && c->linked[c->pc / 4] != LINKED_OUT;
    if (known) xd_module_problem("Module %u: _prolog %s (%08X at %04X)", c->m->id, why, xd_be32(c->text + c->pc), c->pc);
    list_all(c);
    xd_module_check();
    xd_fatal("Module %u: _prolog %s", c->m->id, why);
}

/* ---- Values ------------------------------------------------------------------ */

static const Word k_unknown = {0, UNKNOWN};
static Word number(u32 v) { return (Word){v, NUMBER}; }
static int numbers(Word a, Word b) { return a.is == NUMBER && b.is == NUMBER; }
static u32 room_of(Word a) { return (a.bits - XD_REL_OWN) / XD_REL_ROOM; }
static int same_place(Word a, Word b) { return a.is == b.is && (a.is == MAIN || (a.is == OWN && room_of(a) == room_of(b))); }

/* An address and a number make an address. */
static Word sum(Word a, Word b) {
    if (a.is == NUMBER && b.is != UNKNOWN) return (Word){a.bits + b.bits, b.is};
    if (b.is == NUMBER && a.is != UNKNOWN) return (Word){a.bits + b.bits, a.is};
    return k_unknown;
}
static Word minus(Word a, Word b) {
    if (b.is == NUMBER && a.is != UNKNOWN) return (Word){a.bits - b.bits, a.is};
    if (same_place(a, b)) return number(a.bits - b.bits);
    return k_unknown;
}
static Word with_carry(Cpu* c, Word a, Word b, u32 in, u32 in_known) {
    c->ca = 0, c->ca_known = 0;
    if (!numbers(a, b) || !in_known) return k_unknown;
    u64 all = (u64)a.bits + b.bits + in;
    c->ca = (u32)(all >> 32), c->ca_known = 1;
    return number((u32)all);
}
static Word inverse(Word a) { return a.is == NUMBER ? number(~a.bits) : k_unknown; }

static void set_cr(Cpu* c, u32 field, u32 bits, u32 known) {
    u32 shift = 28 - field * 4;
    c->cr = (c->cr & ~(15u << shift)) | bits << shift;
    c->cr_known = (c->cr_known & ~(15u << shift)) | known << shift;
}
/* Less, greater, equal. The fourth bit is the overflow flag, which nothing here sets. */
static void compare(Cpu* c, u32 field, Word a, Word b, int is_signed) {
    u32 x = a.bits, y = b.bits;
    int null = (b.is == NUMBER && y == 0 && a.is != UNKNOWN) || (a.is == NUMBER && x == 0 && b.is != UNKNOWN);
    if (!numbers(a, b) && !same_place(a, b) && !null) {
        /* Addresses in different places are different; which is higher can't be told. */
        int differ = (a.is == OWN || a.is == MAIN) && (b.is == OWN || b.is == MAIN);
        set_cr(c, field, 0, differ ? 2 : 0);
        return;
    }
    if (is_signed) x ^= 0x80000000u, y ^= 0x80000000u;
    set_cr(c, field, x < y ? 8 : x > y ? 4 : 2, 15);
}
static u32 cr_bit(Cpu* c, u32 bit) {
    if (!(c->cr_known >> (31 - bit) & 1)) stop(c, "decides by something that can't be worked out");
    return c->cr >> (31 - bit) & 1;
}

/* ---- Memory -------------------------------------------------------------------- */

/* Where the bytes of a stack address are; NULL when it is none. */
static u32 stack_at(Word at, u32 size) {
    u32 in = at.bits - (STACK_TOP - STACK);
    return at.is == NUMBER && in < STACK && in + size <= STACK ? in : STACK;
}
static u8* own_at(Cpu* c, Word at, u32 size, u32* offset) {
    u32 i = room_of(at), all;
    int code;
    *offset = at.bits % XD_REL_ROOM;
    u8* p = i < c->m->sections ? xd_module_section(c->m->file, c->m->bss, i, &all, &code) : NULL;
    if (!p || code || *offset + size > all) stop(c, "uses a place outside the module's data");
    return p + *offset;
}

static Word load(Cpu* c, Word at, u32 size) {
    u32 in = stack_at(at, size), offset, module, v = 0;
    if (in < STACK) {
        u32 is = c->stack_is[in];
        for (u32 k = 0; k < size; k++) {
            v = v << 8 | c->stack[in + k];
            if (c->stack_is[in + k] != is) is = UNKNOWN;
        }
        if (is != NUMBER && (size != 4 || in % 4)) is = UNKNOWN; /* part of an address */
        return is ? (Word){v, is} : k_unknown;
    }
    /* Variables of the main program hold addresses of ours, so what they hold
     * is not taken for the console's value. */
    if (at.is != OWN) return k_unknown;
    const u8* p = own_at(c, at, size, &offset);
    const u8* r = xd_rel_entry(c->m, room_of(at), offset, size, &module);
    if (r) {
        u32 unused;
        if (size != 4 || offset % 4 || xd_rel_entry(c->m, room_of(at), offset, 1, &unused) != r) return k_unknown;
        if (module == 0) return (Word){xd_be32(r + 4), MAIN};
        return module == c->m->id ? (Word){XD_REL_OWN + r[3] * XD_REL_ROOM + xd_be32(r + 4), OWN} : k_unknown;
    }
    while (size--) v = v << 8 | *p++;
    return number(v);
}

static int is_code(const Cpu* c, Word v) {
    u32 i = room_of(v), size;
    int code = 0;
    if (v.is != OWN || i >= c->m->sections) return 0;
    return xd_module_section(c->m->file, c->m->bss, i, &size, &code) && code;
}

static u32 real_address(Cpu* c, Word v) {
    void* p;
    u32 size;
    int code;
    if (v.is == NUMBER) return v.bits;
    if (v.is == OWN) {
        u32 i = room_of(v);
        u8* s = i < c->m->sections ? xd_module_section(c->m->file, c->m->bss, i, &size, &code) : NULL;
        if (!s) stop(c, "made an address outside the module");
        p = s + v.bits % XD_REL_ROOM;
    } else if (!(p = xd_main_program(v.bits, 0))) {
        xd_module_problem("Module %u: _prolog stores the main program address %08X, which is not mapped yet (at %04X)", c->m->id, v.bits, c->pc);
        return 0;
    }
    if ((uintptr_t)p > 0xFFFFFFFFu) xd_fatal("A pointer does not fit the module's 32-bit slot");
    return (u32)(uintptr_t)p;
}

static void store(Cpu* c, Word at, Word v, u32 size) {
    u32 in = stack_at(at, size), offset, module;
    if (in < STACK) {
        for (u32 k = 0; k < size; k++) {
            c->stack[in + k] = (u8)(v.bits >> (size - 1 - k) * 8);
            c->stack_is[in + k] = (u8)(v.is == NUMBER || (size == 4 && in % 4 == 0) ? v.is : UNKNOWN);
        }
        return;
    }
    if (at.is == UNKNOWN) stop(c, "stores to a place that can't be worked out");
    if (v.is == UNKNOWN) stop(c, "stores a value that could not be worked out");
    if (at.is == OWN) {
        u8* p = own_at(c, at, size, &offset);
        if (v.is != NUMBER || xd_rel_entry(c->m, room_of(at), offset, size, &module)) stop(c, "changes an address in the module's data");
        while (size--) *p++ = (u8)(v.bits >> size * 8);
        return;
    }
    if (size != 4) stop(c, "stores less than four bytes in the main program");
    u32* ours = xd_main_program(at.bits, 1);
    if (ours && is_code(c, v)) xd_tables_store_code(c->m->id, at.bits, ours);
    else if (ours) xd_tables_store(c->m->id, at.bits, ours, real_address(c, v));
    else xd_module_problem("Module %u: _prolog stores to main program address %08X, which is not mapped yet (at %04X)", c->m->id, at.bits, c->pc);
}

/* ---- One instruction -------------------------------------------------------------- */

static u32 rotated(u32 v, u32 by) { return by & 31 ? v << (by & 31) | v >> (32 - (by & 31)) : v; }
static u32 mask_of(u32 i) { /* bits MB to ME, which may go round the end */
    u32 from = 0xFFFFFFFFu >> (i >> 6 & 31), to = 0xFFFFFFFFu << (31 - (i >> 1 & 31));
    return (i >> 6 & 31) <= (i >> 1 & 31) ? from & to : from | to;
}
static u32 leading_zeros(u32 v) { return v ? (u32)__builtin_clz(v) : 32; }

/* A branch's condition; counts CTR down when it asks for that. */
static int taken(Cpu* c, u32 i) {
    u32 how = i >> 21 & 31;
    int go = 1;
    if (!(how & 4)) {
        if (c->ctr.is != NUMBER) stop(c, "counts with something that can't be worked out");
        go = (--c->ctr.bits == 0) == (how >> 1 & 1);
    }
    if (!(how & 16)) go &= cr_bit(c, i >> 16 & 31) == (how >> 3 & 1);
    return go;
}
/* Goes where a register says. Returns 0 at the end of _prolog. */
static int go_to(Cpu* c, Word to) {
    if (to.is == NUMBER && to.bits == CALLER) return 0;
    if (to.is != OWN || room_of(to) != c->m->prolog_section || to.bits % XD_REL_ROOM >= c->size) stop(c, "jumps out of its section");
    c->pc = to.bits % XD_REL_ROOM & ~3u;
    return 1;
}

static u32 size_of_access(u32 i, int indexed) {
    u32 kind = indexed ? (i >> 1 & 0x3FF) >> 5 : (i >> 26) - 32; /* the two lists run alike */
    return kind < 8 ? (kind & 2 ? 1 : 4) : 2;
}

/* Carries one out and moves on. Returns 0 at the end of _prolog. */
static int step(Cpu* c) {
    u32 i = xd_be32(c->text + c->pc), d = i >> 21 & 31, a = i >> 16 & 31, b = i >> 11 & 31, linked = c->linked[c->pc / 4];
    enum Op op = op_of(i);
    Word *r = c->r, rs = r[d], ra = r[a], rb = r[b], zero = number(0), ra0 = a ? ra : zero, out = k_unknown;
    Word near_by = number(signed16(i)), high = number(i << 16);
    u32 here = c->pc, low = i & 0xFFFF;
    Word *into = &r[d], after = {XD_REL_OWN + c->m->prolog_section * XD_REL_ROOM + here + 4, OWN};
    int record = i & 1, wide;

    /* Linking put half an address of ours into the instruction. */
    if (linked == LINKED_OUT) stop(c, "needs another module");
    if (linked == LINKED_OWN || linked == LINKED_MAIN) near_by.is = high.is = linked == LINKED_OWN ? OWN : MAIN;

    switch (op) {
    case NOT_KNOWN: stop(c, "has an instruction that is not handled");
    case NO_EFFECT: c->pc += 4; return 1;

    case ADDI: case LOAD: case STORE: case LMW: case STMW: {
        /* The low half joins the high half that `lis` left in the base. */
        Word at = near_by.is == NUMBER || ra0.is == UNKNOWN ? sum(ra0, near_by) : (Word){ra0.bits + near_by.bits, near_by.is};
        if (op == ADDI) { out = at, record = 0; break; }
        if (op == LMW || op == STMW) {
            for (u32 n = d; n < 32; n++) {
                Word place = {at.bits + (n - d) * 4, at.is};
                if (op == LMW) r[n] = load(c, place, 4);
                else store(c, place, r[n], 4);
            }
            c->pc += 4;
            return 1;
        }
        u32 size = size_of_access(i, 0);
        if (op == STORE) store(c, at, rs, size);
        else {
            out = load(c, at, size);
            if (i >> 27 == 21 && out.is == NUMBER) out.bits = signed16(out.bits); /* lha */
            r[d] = out;
        }
        if (i >> 26 & 1) r[a] = at; /* ...u */
        c->pc += 4;
        return 1;
    }
    case LOADX: case STOREX: {
        Word at = sum(ra0, rb);
        u32 size = size_of_access(i, 1), what = i >> 1 & 0x3FF;
        if (op == STOREX) store(c, at, rs, size);
        else {
            out = load(c, at, size);
            if ((what & ~32u) == 343 && out.is == NUMBER) out.bits = signed16(out.bits);
            r[d] = out;
        }
        if (what & 32) r[a] = at;
        c->pc += 4;
        return 1;
    }
    case ADDIS: out = ra0.is == UNKNOWN ? k_unknown : high.is == NUMBER ? sum(ra0, high) : (Word){ra0.bits + high.bits, high.is}; record = 0; break;
    case ADDIC: case ADDIC_: out = with_carry(c, ra, near_by, 0, 1); record = op == ADDIC_; break;
    case SUBFIC: out = with_carry(c, inverse(ra), near_by, 1, 1); record = 0; break;
    case MULLI: if (numbers(ra, near_by)) out = number(ra.bits * near_by.bits); record = 0; break;

    /* From here the result goes to A, and S is the first operand. */
    case ORI:
        into = &r[a], record = 0;
        if (linked == LINKED_OWN || linked == LINKED_MAIN) out = (Word){rs.bits | low, rs.is == UNKNOWN ? UNKNOWN : near_by.is};
        else if (!low || rs.is == NUMBER) out = (Word){rs.bits | low, rs.is};
        break;
    case ORIS: into = &r[a], record = 0; if (rs.is == NUMBER) out = number(rs.bits | low << 16); break;
    case XORI: into = &r[a], record = 0; if (rs.is == NUMBER) out = number(rs.bits ^ low); break;
    case XORIS: into = &r[a], record = 0; if (rs.is == NUMBER) out = number(rs.bits ^ low << 16); break;
    case ANDI_: into = &r[a], record = 1; if (rs.is == NUMBER) out = number(rs.bits & low); break;
    case ANDIS_: into = &r[a], record = 1; if (rs.is == NUMBER) out = number(rs.bits & low << 16); break;
    case RLWINM: into = &r[a]; if (rs.is == NUMBER) out = number(rotated(rs.bits, b) & mask_of(i)); break;
    case RLWNM: into = &r[a]; if (numbers(rs, rb)) out = number(rotated(rs.bits, rb.bits) & mask_of(i)); break;
    case RLWIMI: into = &r[a]; if (numbers(rs, ra)) out = number((rotated(rs.bits, b) & mask_of(i)) | (ra.bits & ~mask_of(i))); break;
    case OR: /* of a register with itself it is a copy, whatever is in it */
        into = &r[a];
        if (d == b) out = rs;
        else if (numbers(rs, rb)) out = number(rs.bits | rb.bits);
        else if (rs.is == NUMBER && !rs.bits) out = rb;
        else if (rb.is == NUMBER && !rb.bits) out = rs;
        break;
    case AND: into = &r[a]; if (d == b) out = rs; else if (numbers(rs, rb)) out = number(rs.bits & rb.bits); break;
    case ANDC: into = &r[a]; if (numbers(rs, rb)) out = number(rs.bits & ~rb.bits); break;
    case ORC: into = &r[a]; if (numbers(rs, rb)) out = number(rs.bits | ~rb.bits); break;
    case NOR: into = &r[a]; if (numbers(rs, rb)) out = number(~(rs.bits | rb.bits)); break;
    case NAND: into = &r[a]; if (numbers(rs, rb)) out = number(~(rs.bits & rb.bits)); break;
    case XOR: into = &r[a]; if (d == b) out = zero; else if (numbers(rs, rb)) out = number(rs.bits ^ rb.bits); break;
    case EQV: into = &r[a]; if (numbers(rs, rb)) out = number(~(rs.bits ^ rb.bits)); break;
    case SLW: into = &r[a]; if (numbers(rs, rb)) out = number(rb.bits & 32 ? 0 : rs.bits << (rb.bits & 31)); break;
    case SRW: into = &r[a]; if (numbers(rs, rb)) out = number(rb.bits & 32 ? 0 : rs.bits >> (rb.bits & 31)); break;
    case SRAW: case SRAWI: {
        Word by = op == SRAWI ? number(b) : rb;
        into = &r[a], c->ca_known = 0;
        if (!numbers(rs, by)) break;
        u32 n = by.bits & 63, sign = (s32)rs.bits < 0 ? 0xFFFFFFFFu : 0;
        out = number(n > 31 ? sign : n ? rs.bits >> n | sign << (32 - n) : rs.bits);
        c->ca_known = 1, c->ca = sign && (n > 31 ? rs.bits : rs.bits & ~(0xFFFFFFFFu << n)) != 0;
        break;
    }
    case CNTLZW: into = &r[a]; if (rs.is == NUMBER) out = number(leading_zeros(rs.bits)); break;
    case EXTSB: into = &r[a]; if (rs.is == NUMBER) out = number((u32)(s32)(s8)rs.bits); break;
    case EXTSH: into = &r[a]; if (rs.is == NUMBER) out = number(signed16(rs.bits)); break;

    case ADD: out = sum(ra, rb); break;
    case ADDC: out = with_carry(c, ra, rb, 0, 1); break;
    case ADDE: out = with_carry(c, ra, rb, c->ca, c->ca_known); break;
    case ADDZE: out = with_carry(c, ra, zero, c->ca, c->ca_known); break;
    case ADDME: out = with_carry(c, ra, number(~0u), c->ca, c->ca_known); break;
    case SUBF: out = minus(rb, ra); break; /* B - A */
    case SUBFC: out = with_carry(c, inverse(ra), rb, 1, 1); break;
    case SUBFE: /* of a register with itself: only the carry counts */
        if (a == b && ra.is != UNKNOWN) ra = rb = zero;
        out = with_carry(c, inverse(ra), rb, c->ca, c->ca_known);
        break;
    case SUBFZE: out = with_carry(c, inverse(ra), zero, c->ca, c->ca_known); break;
    case SUBFME: out = with_carry(c, inverse(ra), number(~0u), c->ca, c->ca_known); break;
    case NEG: if (ra.is == NUMBER) out = number(0u - ra.bits); break;
    case MULLW: if (numbers(ra, rb)) out = number(ra.bits * rb.bits); break;
    case MULHW: if (numbers(ra, rb)) out = number((u32)((u64)((s64)(s32)ra.bits * (s32)rb.bits) >> 32)); break;
    case MULHWU: if (numbers(ra, rb)) out = number((u32)((u64)ra.bits * rb.bits >> 32)); break;
    case DIVW: /* the processor leaves these two cases open */
        if (numbers(ra, rb) && rb.bits && !(ra.bits == 0x80000000u && rb.bits == ~0u)) out = number((u32)((s32)ra.bits / (s32)rb.bits));
        break;
    case DIVWU: if (numbers(ra, rb) && rb.bits) out = number(ra.bits / rb.bits); break;

    case CMPI: compare(c, d >> 2, ra, number(signed16(i)), 1); c->pc += 4; return 1;
    case CMPLI: compare(c, d >> 2, ra, number(low), 0); c->pc += 4; return 1;
    case CMP: case CMPL: compare(c, d >> 2, ra, rb, op == CMP); c->pc += 4; return 1;
    case MFCR: out = c->cr_known == ~0u ? number(c->cr) : k_unknown; record = 0; break;
    case MTCRF:
        for (u32 f = 0; f < 8; f++)
            if (i >> (19 - f) & 1) set_cr(c, f, rs.bits >> (28 - f * 4) & 15, rs.is == NUMBER ? 15 : 0);
        c->pc += 4;
        return 1;
    case MCRF: {
        u32 from = 28 - (a >> 2) * 4;
        set_cr(c, d >> 2, c->cr >> from & 15, c->cr_known >> from & 15);
        c->pc += 4;
        return 1;
    }
    case CR_LOGIC: {
        /* The number of the instruction holds its truth table. */
        u32 pair, v, known = 1, same = a == b, table = i >> 6 & 15, bit = 1u << (31 - d);
        if (same && (table == 6 || table == 9 || table == 4 || table == 13)) v = table & 1; /* set or clear, whatever was there */
        else {
            known = c->cr_known >> (31 - a) & c->cr_known >> (31 - b) & 1;
            pair = (c->cr >> (31 - a) & 1) * 2 + (c->cr >> (31 - b) & 1);
            v = table >> pair & 1;
        }
        c->cr = known && v ? c->cr | bit : c->cr & ~bit;
        c->cr_known = known ? c->cr_known | bit : c->cr_known & ~bit;
        c->pc += 4;
        return 1;
    }
    case MFLR: out = c->lr, record = 0; break;
    case MFCTR: out = c->ctr, record = 0; break;
    case MTLR: c->lr = rs; c->pc += 4; return 1;
    case MTCTR: c->ctr = rs; c->pc += 4; return 1;

    case B: case BC: {
        if (i & 2) stop(c, "jumps to a fixed address");
        wide = op == B || taken(c, i);
        if (i & 1) c->lr = after;
        c->pc += wide ? (op == B ? far_way(i) : signed16(i & 0xFFFC)) : 4;
        return 1;
    }
    case BCLR: case BCCTR: {
        Word to = op == BCLR ? c->lr : c->ctr;
        wide = taken(c, i);
        if (i & 1) c->lr = after;
        if (wide) return go_to(c, to);
        c->pc += 4;
        return 1;
    }
    }
    *into = out;
    if (record) compare(c, 0, out, zero, 1);
    c->pc += 4;
    return 1;
}

void xd_rel_run_prolog(const Module* m, const u8* text, u32 size, const u8* linked) {
    Cpu* c = xd_host_alloc(sizeof *c, 8, XD_MEM_NORMAL); /* the thread's own stack is small */
    if (!c) xd_fatal("Out of memory while linking module %u", m->id);
    c->m = m, c->text = text, c->linked = linked, c->size = size, c->pc = m->prolog;
    c->r[1] = number(STACK_TOP - 32);
    c->lr = number(CALLER);
    for (u32 steps = 0;; steps++) {
        if (c->pc >= size || c->pc % 4) xd_fatal("Module %u: _prolog runs off its section", m->id);
        if (steps == MOST_STEPS) stop(c, "does not come to an end");
        if (!step(c)) break;
    }
    xd_host_free(c, XD_MEM_NORMAL);
}
