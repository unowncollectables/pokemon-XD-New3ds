/* OSLinkFixed: relocatable modules.
 *
 * A module is a big-endian GameCube file with PowerPC code. The game's own C++
 * replaces that code, so what is left to do is what linking does to the data:
 * fill in the addresses inside it. Addresses are written big-endian, because
 * the game reads every pointer in a module through its big-endian helpers.
 *
 * XD's modules do one more thing. Their _prolog, a few instructions long, stores
 * the addresses of the module's tables in variables of the main program, and the
 * game's portable branch does not call it. So this file does: it links the
 * _prolog as a console would, against made-up addresses for the module's own
 * sections, and steps through it. Stores to the stack stay in here; stores to
 * the main program go to our variable of the same name, with a made-up address
 * turned into the real one. Any instruction beyond the few such code needs
 * stops the game. */
#include "xd_internal.h"
#include <string.h>

enum { /* relocation types: PowerPC's, then Nintendo's */
    ADDR32 = 1, ADDR16_LO = 4, ADDR16_HI = 5, ADDR16_HA = 6,
    SKIP = 201, GO_TO_SECTION = 202, LAST = 203
};

typedef struct Module {
    u8* file;
    u8* bss;
    u32 id, sections, table;
    u32 prolog_section, prolog;
} Module;

/* A section's bytes, or NULL for an empty one. *code: holds instructions. */
static u8* section(const Module* m, u32 i, u32* size, int* code) {
    if (i >= m->sections) xd_fatal("Module %u names section %u of %u", m->id, i, m->sections);
    const u8* e = m->file + m->table + i * 8;
    u32 off = xd_be32(e);
    *size = xd_be32(e + 4);
    *code = off & 1;
    off &= ~3u;
    if (*size == 0) return NULL;
    return off ? m->file + off : m->bss;
}

static u8* data_section(const Module* m, u32 i) {
    u32 size;
    int code;
    u8* p = section(m, i, &size, &code);
    if (!p) xd_fatal("Module %u points into its empty section %u", m->id, i);
    if (code) xd_fatal("Module %u takes the address of its own PowerPC code", m->id);
    return p;
}

static void* main_program(const Module* m, u32 address, int is_store) {
    void* p = xd_main_program(address, is_store);
    if (!p) xd_fatal("Module %u uses main program address %08X, which is not mapped yet", m->id, address);
    return p;
}

static u32 native32(const void* p) {
    uintptr_t v = (uintptr_t)p;
    if (v > 0xFFFFFFFFu) xd_fatal("A pointer does not fit the module's 32-bit slot");
    return (u32)v;
}

/* ---- Made-up addresses --------------------------------------------------- */

/* Section i sits at OWN + i * 16 MB. The console has nothing there: its memory
 * ends at 0x81800000. */
#define OWN 0x90000000u
#define ROOM 0x01000000u
#define MAX_SECTIONS 64u

static u32 made_up(u32 sec, u32 offset) { return OWN + sec * ROOM + offset; }
static u8* real(const Module* m, u32 address) {
    u32 i = (address - OWN) / ROOM;
    if (address < OWN || i >= m->sections) xd_fatal("Module %u: _prolog made the address %08X", m->id, address);
    return data_section(m, i) + address % ROOM;
}

/* ---- Relocations --------------------------------------------------------- */

static void link_data(const Module* m, u8* at, u32 type, u32 module, u32 sec, u32 addend) {
    if (type != ADDR32) xd_fatal("Module %u: relocation type %u in data is not handled", m->id, type);
    if (module == 0) xd_put32(at, native32(main_program(m, addend, 0)));
    else if (module == m->id) xd_put32(at, native32(data_section(m, sec) + addend));
    else xd_fatal("Module %u needs module %u, and links between modules are not handled", m->id, module);
}

/* Half an address in an instruction. from_here marks each one that got half of
 * an address of the module itself. */
static void link_code(const Module* m, u8* text, u32 offset, u8* from_here, u32 type, u32 module, u32 sec, u32 addend) {
    if (type != ADDR16_LO && type != ADDR16_HI && type != ADDR16_HA) return; /* a call: it stops when reached */
    u32 address = module == m->id ? made_up(sec, addend) : addend;
    if (type == ADDR16_HA) address += 0x8000; /* the low half will be added as a signed number */
    xd_put16(text + (offset | 2), (u16)(type == ADDR16_LO ? address : address >> 16));
    from_here[offset / 4] = module == m->id;
}

static void apply_relocations(const Module* m, u8* from_here) {
    const u8* lists = m->file + xd_be32(m->file + 0x28);
    for (u32 left = xd_be32(m->file + 0x2C) / 8; left--; lists += 8) {
        u32 module = xd_be32(lists), sec = 0, size = 0, at = 0;
        u8* base = NULL;
        int code = 0;
        for (const u8* r = m->file + xd_be32(lists + 4); r[2] != LAST; r += 8) {
            u32 type = r[2];
            if (type == GO_TO_SECTION) {
                sec = r[3], at = 0;
                base = section(m, sec, &size, &code);
                continue;
            }
            at += xd_be16(r);
            if (type == SKIP || type == 0) continue;
            if (!base || at >= size) xd_fatal("Module %u has a relocation outside its sections", m->id);
            if (!code) link_data(m, base + at, type, module, r[3], xd_be32(r + 4));
            else if (sec == m->prolog_section) link_code(m, base, at, from_here, type, module, r[3], xd_be32(r + 4));
        }
    }
}

/* ---- Stepping through _prolog -------------------------------------------- */

#define STACK_TOP 0xE0000000u /* made up as well */
#define STACK_WORDS 64u

typedef struct Word {
    u32 bits;
    enum { UNSET, NUMBER, OWN_ADDRESS } is;
} Word;

typedef struct Cpu {
    const Module* m;
    Word r[32];
    Word stack[STACK_WORDS];
} Cpu;

static Word* stack_word(Cpu* c, u32 address) {
    u32 i = (STACK_TOP - address) / 4;
    return address % 4 == 0 && i < STACK_WORDS ? &c->stack[i] : NULL;
}

/* What a register gives as a base; r0 there means the number 0. */
static Word base_of(const Cpu* c, u32 a) { return a ? c->r[a] : (Word){0, NUMBER}; }

static void store(Cpu* c, Word to, Word value, u32 instruction) {
    Word* s = stack_word(c, to.bits);
    if (s) {
        *s = value;
        return;
    }
    if (to.is != NUMBER)
        xd_fatal("Module %u: _prolog has an instruction (%08X) that is not a plain store", c->m->id, instruction);
    if (value.is == UNSET) xd_fatal("Module %u: _prolog stores a value that could not be worked out", c->m->id);
    u32* ours = main_program(c->m, to.bits, 1);
    *ours = value.is == OWN_ADDRESS ? native32(real(c->m, value.bits)) : value.bits;
}

static void run_prolog(const Module* m, const u8* text, u32 size, const u8* from_here) {
    Cpu c = {.m = m, .r[1] = {STACK_TOP - 32, NUMBER}};
    for (u32 pc = m->prolog;; pc += 4) {
        if (pc >= size) xd_fatal("Module %u: _prolog runs off its section", m->id);
        u32 i = xd_be32(text + pc), low = i & 0xFFFF;
        u32 s = i >> 21 & 31, a = i >> 16 & 31;
        Word at = base_of(&c, a);
        at.bits += (u32)(s32)(s16)low;
        switch (i >> 26) {
        case 14: /* addi */
            c.r[s] = at;
            if (from_here[pc / 4]) c.r[s].is = OWN_ADDRESS;
            continue;
        case 15: /* addis */
            c.r[s] = base_of(&c, a);
            c.r[s].bits += low << 16;
            if (from_here[pc / 4]) c.r[s].is = OWN_ADDRESS;
            continue;
        case 24: /* ori */
            c.r[a] = (Word){c.r[s].bits | low, c.r[s].is};
            continue;
        case 32: { /* lwz */
            const Word* w = stack_word(&c, at.bits);
            c.r[s] = w ? *w : (Word){0, UNSET};
            continue;
        }
        case 36: /* stw */
            store(&c, at, c.r[s], i);
            continue;
        case 37: /* stwu */
            store(&c, at, c.r[s], i);
            c.r[a] = at;
            continue;
        }
        if (i == 0x4E800020) return; /* blr */
        if ((i & 0xFC1FFFFF) == 0x7C0802A6) c.r[s] = (Word){0, UNSET}; /* mflr */
        else if ((i & 0xFC1FFFFF) == 0x7C0803A6) {} /* mtlr: we return to nobody */
        else xd_fatal("Module %u: _prolog has an instruction (%08X) that is not a plain store", m->id, i);
    }
}

BOOL OSLinkFixed(void* module, void* bss) {
    u8* f = module;
    Module m = {f, bss, xd_be32(f), xd_be32(f + 0x0C), xd_be32(f + 0x10), f[0x30], xd_be32(f + 0x34)};
    u32 version = xd_be32(f + 0x1C);
    if (version < 1 || version > 3 || m.sections == 0 || m.sections > MAX_SECTIONS)
        xd_fatal("A game module has a damaged header");
    memset(bss, 0, xd_be32(f + 0x20));

    u32 size = 0;
    int code = 0;
    u8* text = m.prolog_section ? section(&m, m.prolog_section, &size, &code) : NULL;
    u8* from_here = text ? xd_host_alloc(size / 4 + 1, 4, XD_MEM_NORMAL) : NULL;
    if (text && !from_here) xd_fatal("Out of memory while linking module %u", m.id);
    apply_relocations(&m, from_here);
    if (text) {
        run_prolog(&m, text, size & ~3u, from_here);
        xd_host_free(from_here, XD_MEM_NORMAL);
    }
    return TRUE;
}

/* The game frees the module's memory next. Its variables keep the old
 * addresses, as on the GameCube, where nothing clears them either. */
BOOL OSUnlink(void* module) {
    (void)module;
    return TRUE;
}
