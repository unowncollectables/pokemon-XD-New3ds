/* OSLinkFixed: relocatable modules.
 *
 * A module is a big-endian GameCube file with PowerPC code. The game's own C++
 * replaces that code, so what is left to do is what linking does to the data:
 * fill in the addresses inside it. Addresses are written big-endian, because
 * the game reads the pointers in a module through its big-endian helpers. Its
 * data tables are the exception; tables/xd_tables.c turns them round at the end.
 *
 * XD's modules do one more thing. Their _prolog stores the addresses of the
 * module's tables in variables of the main program, and the game's portable
 * branch does not call it. So this file links it as a console would, against
 * made-up addresses for the module's own sections, and os_prolog.c steps
 * through it. */
#include "xd_rel.h"
#include "../tables/xd_tables.h"
#include <stdio.h>
#include <string.h>

enum { /* relocation types: PowerPC's, then Nintendo's */
    ADDR32 = 1, ADDR16_LO = 4, ADDR16_HI = 5, ADDR16_HA = 6, CALL = 10 /* 24 bits */, BRANCH = 11 /* 14 bits; 12 and 13 too */,
    SKIP = 201, GO_TO_SECTION = 202, LAST = 203
};

/* ---- What is wrong with a module ------------------------------------------ */

static u32 s_problems;
static char s_first_problem[256];

void xd_module_problem(const char* fmt, ...) {
    char text[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    if (s_problems++ == 0) memcpy(s_first_problem, text, sizeof text);
    if (s_problems <= 300) OSReport("problem: %s\n", text);
}
u32 xd_module_problems(void) { return s_problems; }

void xd_module_check(void) {
    u32 more = s_problems - 1;
    if (!s_problems) return;
    s_problems = 0;
    if (!more) xd_fatal("%s", s_first_problem);
    xd_fatal("%s\n(the first of %u problems; log.txt lists them)", s_first_problem, more + 1);
}

/* ---- Addresses ------------------------------------------------------------ */

static u32 native32(const void* p) {
    uintptr_t v = (uintptr_t)p;
    if (v > 0xFFFFFFFFu) xd_fatal("A pointer does not fit the module's 32-bit slot");
    return (u32)v;
}

/* Our address for a place in the module; 0 when there is none. */
static u32 own_address(const Module* m, u32 i, u32 offset) {
    u32 size;
    int code;
    u8* p = xd_module_section(m->file, m->bss, i, &size, &code);
    if (p && !code) return native32(p + offset);
    xd_module_problem(p ? "Module %u takes the address of its own PowerPC code (section %u, %04X)"
                        : "Module %u points into its empty section %u (%04X)", m->id, i, offset);
    return 0;
}

static u32 main_address(const Module* m, u32 address) {
    void* p = xd_main_program(address, 0);
    if (p) return native32(p);
    xd_module_problem("Module %u uses main program address %08X, which is not mapped yet", m->id, address);
    return 0;
}

/* ---- Relocations --------------------------------------------------------- */

static void link_data(const Module* m, u8* at, u32 type, u32 module, u32 sec, u32 addend) {
    if (type != ADDR32) xd_module_problem("Module %u: relocation type %u in data is not handled", m->id, type);
    else if (module == 0) xd_put32(at, main_address(m, addend));
    else if (module == m->id) xd_put32(at, own_address(m, sec, addend));
    else xd_module_problem("Module %u needs module %u, and links between modules are not handled", m->id, module);
}

/* Half an address in an instruction, or the way to go for a branch. */
static void link_code(const Module* m, u8* text, u32 offset, u8* linked, u32 type, u32 module, u32 sec, u32 addend) {
    u8* mark = &linked[offset / 4];
    int own = module == m->id;
    if (type == CALL || (type >= BRANCH && type < BRANCH + 3)) {
        u32 bits = type == CALL ? 0x03FFFFFCu : 0xFFFCu, way = addend - (offset & ~3u);
        *mark = LINKED_OUT;
        if (!own || sec != m->prolog_section) return;
        *mark = LINKED_NOT;
        xd_put32(text + (offset & ~3u), (xd_be32(text + (offset & ~3u)) & ~bits & ~2u) | (way & bits));
        return;
    }
    if (type != ADDR16_LO && type != ADDR16_HI && type != ADDR16_HA) {
        *mark = LINKED_OUT;
        return;
    }
    u32 address = own ? XD_REL_OWN + sec * XD_REL_ROOM + addend : addend;
    if (type == ADDR16_HA) address += 0x8000; /* the low half will be added as a signed number */
    xd_put16(text + (offset | 2), (u16)(type == ADDR16_LO ? address : address >> 16));
    *mark = own ? LINKED_OWN : LINKED_MAIN;
}

/* Calls see() for each entry of the lists until it returns nonzero. */
typedef struct Entry {
    const u8* r;
    u32 module, sec, at; /* where it goes */
} Entry;
static int each_entry(const Module* m, int (*see)(const Module* m, const Entry* e, void* with), void* with) {
    const u8* lists = m->file + xd_be32(m->file + 0x28);
    for (u32 left = xd_be32(m->file + 0x2C) / 8; left--; lists += 8) {
        Entry e = {m->file + xd_be32(lists + 4), xd_be32(lists), 0, 0};
        for (; e.r[2] != LAST; e.r += 8) {
            if (e.r[2] == GO_TO_SECTION) { e.sec = e.r[3], e.at = 0; continue; }
            e.at += xd_be16(e.r);
            if (e.r[2] != SKIP && e.r[2] != 0 && see(m, &e, with)) return 1;
        }
    }
    return 0;
}

static int apply(const Module* m, const Entry* e, void* linked) {
    u32 size, to = xd_be32(e->r + 4);
    int code;
    u8* base = e->sec ? xd_module_section(m->file, m->bss, e->sec, &size, &code) : NULL;
    if (!base || e->at >= size) xd_fatal("Module %u has a relocation outside its sections", m->id);
    if (!code) link_data(m, base + e->at, e->r[2], e->module, e->r[3], to);
    else if (e->sec == m->prolog_section) link_code(m, base, e->at, linked, e->r[2], e->module, e->r[3], to);
    return 0;
}

typedef struct Wanted { Entry found; u32 sec, offset, size; } Wanted;
static int touches(const Module* m, const Entry* e, void* with) {
    (void)m;
    Wanted* w = with;
    u32 wide = e->r[2] == ADDR32 ? 4 : 1;
    if (e->sec != w->sec || e->at + wide <= w->offset || e->at >= w->offset + w->size) return 0;
    w->found = *e;
    return 1;
}
const u8* xd_rel_entry(const Module* m, u32 sec, u32 offset, u32 size, u32* module) {
    Wanted w = {{NULL, 0, 0, 0}, sec, offset, size};
    if (!each_entry(m, touches, &w)) return NULL;
    *module = w.found.module;
    return w.found.r;
}

/* ---- The system's calls ---------------------------------------------------- */

BOOL OSLinkFixed(void* module, void* bss) {
    u8* f = module;
    Module m = {f, bss, xd_be32(f), xd_module_sections(f), f[0x30], xd_be32(f + 0x34)};
    u32 version = xd_be32(f + 0x1C);
    if (version < 1 || version > 3 || m.sections == 0 || m.sections > XD_REL_SECTIONS)
        xd_fatal("A game module has a damaged header");
    memset(bss, 0, xd_be32(f + 0x20));

    u32 size = 0;
    int code = 0;
    u8* text = m.prolog_section ? xd_module_section(f, bss, m.prolog_section, &size, &code) : NULL;
    u8* linked = text ? xd_host_alloc(size / 4 + 1, 4, XD_MEM_NORMAL) : NULL;
    if (text && !linked) xd_fatal("Out of memory while linking module %u", m.id);
    char about[96];
    snprintf(about, sizeof about, "%u, %u sections, start code at %04X of %04X, %u zeroed bytes", m.id, m.sections, m.prolog, size, xd_be32(f + 0x20));
    xd_progress_line("module", about);
    each_entry(&m, apply, linked);
    if (text) {
        xd_rel_run_prolog(&m, text, size & ~3u, linked);
        xd_host_free(linked, XD_MEM_NORMAL);
    }
    xd_tables_linked(f, bss);
    xd_module_check();
    return TRUE;
}

/* The game frees the module's memory next. Its variables keep the old
 * addresses, as on the GameCube, where nothing clears them either. */
BOOL OSUnlink(void* module) {
    (void)module;
    return TRUE;
}
