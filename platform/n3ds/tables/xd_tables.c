/* Turning the disc's data tables into the machine's own byte order, in place.
 *
 * On the 3DS the game's structures have the console's sizes and gaps, so a row
 * stays where it is and only the bytes inside each number change places. That
 * also keeps every pointer from one table into another right.
 *
 * Nothing is guessed. A table is converted only when the module that has just
 * been linked named it, and only if all of this holds; otherwise the program
 * stops, once it has written down every table that something is wrong with:
 *   - its rows lie inside the module and share no byte with another table;
 *   - every address the module's link list puts into the table falls on a field
 *     that holds an address, and every such field that is not empty got one.
 * The second check would show a wrong row description on the first real disc. */
#include "xd_tables.h"
#include "../os/xd_internal.h"
#include "../os/xd_module.h"
#include <stdio.h>
#include <string.h>

#define TABLE(name, size, row) extern void* name; extern u32* name##_number;
#define SINGLE(name, size, row) extern void* name;
#define NO_READER(name) extern void* name; extern u32* name##_number;
#include "xd_table_list.h"
#undef TABLE
#undef SINGLE
#undef NO_READER

/* 0x1BFC bytes of the main program in which each room's module leaves the
 * addresses of its lists. The game reads these in the console's order. */
extern u8 relglobal_unk270[];
enum { ROOM_LISTS_SIZE = 0x1BFC };
/* Variables that modules may fill and no file of the game reads. */
extern u32 relglobal_unk48[2], relglobal_unk1E74;
/* Two functions in a module's own code: the list behind the developers' debug menu. */
extern void *debugMenuDataGetPtr, *debugMenuDataGetNum;

typedef struct Table {
    const char* name;
    void** rows;
    u32** number; /* NULL: a single record */
    const char* row;
    u16 size;     /* 0: nothing reads it */
} Table;
static const Table s_tables[] = {
#define TABLE(name, size, row) {#name, &name, &name##_number, row, size},
#define SINGLE(name, size, row) {#name, &name, NULL, row, size},
#define NO_READER(name) {#name, &name, &name##_number, "", 0},
#include "xd_table_list.h"
};
enum { TABLES = sizeof s_tables / sizeof s_tables[0], ROW_MAX = 0x124 };

/* What the module being linked has stored so far. */
static u8 s_rows_set[TABLES], s_number_set[TABLES];
static u32 s_module, s_any;

static int table_of(const void* variable, int* is_number) {
    for (int i = 0; i < TABLES; i++) {
        *is_number = variable == (const void*)s_tables[i].number;
        if (*is_number || variable == (const void*)s_tables[i].rows) return i;
    }
    return -1;
}

static void forget(void) {
    for (int i = 0; i < TABLES; i++) s_rows_set[i] = s_number_set[i] = 0;
    s_any = 0;
}

static void note(const char* fmt, u32 module, u32 address) {
    char text[96];
    snprintf(text, sizeof text, fmt, module, address);
    xd_progress_line("module", text);
}

/* The game asks whether these two are there before it calls them. They are
 * PowerPC code, which nothing here can run, so they stay empty: the debug menu
 * doesn't open, and the log says so. */
void xd_tables_store_code(u32 module, u32 address, void* variable) {
    if (variable == (void*)&debugMenuDataGetPtr || variable == (void*)&debugMenuDataGetNum)
        note("%u: its debug menu (%08X) is PowerPC code and stays closed", module, address);
    else
        xd_module_problem("Module %u stores the address of PowerPC code at %08X", module, address);
}

void xd_tables_store(u32 module, u32 address, void* variable, u32 value) {
    if (s_any && s_module != module) xd_fatal("Module %u was never finished before module %u", s_module, module);
    s_module = module, s_any = 1;
    u32 in = (u32)((uintptr_t)variable - (uintptr_t)relglobal_unk270);
    if (in < ROOM_LISTS_SIZE) {
        if (in + 4 > ROOM_LISTS_SIZE) {
            xd_module_problem("Module %u stores past the room lists (%08X)", module, address);
            return;
        }
        xd_put32(variable, value);
        return;
    }
    int is_number, i = table_of(variable, &is_number);
    if (variable == (void*)&relglobal_unk48[0] || variable == (void*)&relglobal_unk48[1] || variable == (void*)&relglobal_unk1E74) {
        note("%u: the variable at %08X is one that nothing in the game reads", module, address);
        return;
    }
    if (i < 0) {
        xd_module_problem("Module %u fills the variable at %08X, and no table is known there", module, address);
        return;
    }
    u8* set = is_number ? &s_number_set[i] : &s_rows_set[i];
    if (*set) xd_module_problem("Module %u stores \"%s\" twice", module, s_tables[i].name);
    *set = 1;
    *(void**)variable = (void*)(uintptr_t)value;
}

/* ---- row descriptions -------------------------------------------------------- */

static u32 field_size(char c) { return c == 'b' ? 1 : c == 'h' ? 2 : 4; }

/* Writes one letter at the first byte of each field and 0 at the others. */
static const char* spread(const char* s, char* row, u32* at) {
    while (*s && *s != ')') {
        u32 times = 0;
        for (; *s >= '0' && *s <= '9'; s++) times = times * 10 + (u32)(*s - '0');
        if (*s == ' ') { s++; continue; }
        const char* item = s;
        for (u32 n = times ? times : 1; n; n--) {
            if (*item == '(') {
                s = spread(item + 1, row, at) + 1;
                continue;
            }
            for (u32 k = 0; k < field_size(*item); k++, ++*at)
                if (*at < ROW_MAX) row[*at] = k ? 0 : *item;
            s = item + 1;
        }
    }
    return s;
}

static void describe(const Table* t, char row[ROW_MAX]) {
    u32 at = 0;
    spread(t->row, row, &at);
    if (at != t->size || at > ROW_MAX) xd_fatal("The description of \"%s\" has %u bytes, not %u", t->name, at, t->size);
}

/* ---- the module --------------------------------------------------------------- */

typedef struct Module {
    u8 *file, *bss;
    u32 id;
} Module;

/* A section that can hold tables; code can't. */
static u8* section(const Module* m, u32 i, u32* size) {
    int code;
    u8* p = xd_module_section(m->file, m->bss, i, size, &code);
    return code ? (*size = 0, NULL) : p;
}

/* Bytes from p to the end of the section that holds it, 0 when none does. */
static u32 room_at(const Module* m, const void* p) {
    for (u32 i = 0, n = xd_module_sections(m->file); i < n; i++) {
        u32 size;
        const u8* s = section(m, i, &size);
        if (s && (uintptr_t)p >= (uintptr_t)s && (uintptr_t)p - (uintptr_t)s < size)
            return size - (u32)((uintptr_t)p - (uintptr_t)s);
    }
    return 0;
}

/* A stretch of the module that is converted. */
typedef struct Span {
    u8* start;
    u32 rows;
    const Table* t; /* what each row looks like */
    u32 filled, linked; /* address fields that are not empty; addresses the link list put there */
} Span;
static const Table k_count = {"(a count)", NULL, NULL, "w", 4};
static const Table k_flag_words = {"flag_level's words", NULL, NULL, "w", 4};
static Span s_spans[TABLES * 2 + 8];
static u32 s_span_count;

static u32 span_bytes(const Span* s) { return s->rows * s->t->size; }

static u32 alignment(const Table* t) {
    char row[ROW_MAX];
    u32 most = 1;
    describe(t, row);
    for (u32 i = 0; i < t->size; i++)
        if (row[i] && field_size(row[i]) > most) most = field_size(row[i]);
    return most;
}

/* Returns the stretch, or NULL when it can't be one. Two tables may share a count. */
static Span* add_span(const Module* m, const char* name, void* start, u32 rows, const Table* t) {
    u32 room = room_at(m, start);
    if (!room) {
        xd_module_problem("Module %u: \"%s\" lies outside the module's data", m->id, name);
        return NULL;
    }
    if (rows > room / t->size) {
        xd_module_problem("Module %u: \"%s\" has %u rows of %u bytes, but only %u bytes are there", m->id, name, rows, t->size, room);
        return NULL;
    }
    if ((uintptr_t)start & (alignment(t) - 1)) {
        xd_module_problem("Module %u: \"%s\" starts at an odd address", m->id, name);
        return NULL;
    }
    Span s = {start, rows, t, 0, 0};
    for (u32 i = 0; i < s_span_count; i++) {
        Span* o = &s_spans[i];
        if (o->start == s.start && o->t == t && t == &k_count) return o;
        if (s.start < o->start + span_bytes(o) && o->start < s.start + span_bytes(&s)) {
            xd_module_problem("Module %u: \"%s\" and \"%s\" overlap", m->id, name, o->t->name);
            return NULL;
        }
    }
    if (s_span_count == sizeof s_spans / sizeof s_spans[0]) xd_fatal("Module %u has too many tables", m->id);
    s_spans[s_span_count++] = s;
    return &s_spans[s_span_count - 1];
}

static void collect(const Module* m) {
    s_span_count = 0;
    for (int i = 0; i < TABLES; i++) {
        const Table* t = &s_tables[i];
        if (!s_rows_set[i] && !s_number_set[i]) continue;
        if (t->number && s_rows_set[i] != s_number_set[i]) {
            xd_module_problem(s_rows_set[i] ? "Module %u has \"%s\" but not its count" : "Module %u counts \"%s\" but does not have it", m->id, t->name);
            continue;
        }
        if (!t->size) continue;
        u32 rows = 1;
        if (t->number) {
            if (room_at(m, *t->number) < 4) {
                xd_module_problem("Module %u: the count of \"%s\" lies outside the module's data", m->id, t->name);
                continue;
            }
            rows = xd_be32(*t->number);
            add_span(m, t->name, *t->number, 1, &k_count);
        }
        add_span(m, t->name, *t->rows, rows, t);
    }
    /* Nothing else that has a name may start in the middle of a table. */
    for (int i = 0; i < TABLES; i++) {
        const u8* p = *s_tables[i].rows;
        for (u32 k = 0; s_rows_set[i] && k < s_span_count; k++)
            if (p > s_spans[k].start && p < s_spans[k].start + span_bytes(&s_spans[k]))
                xd_module_problem("Module %u: \"%s\" runs into \"%s\"", m->id, s_spans[k].t->name, s_tables[i].name);
    }
}

/* Put each address in the link list against the field it was written to. */
static void check_addresses(const Module* m) {
    u32 imports = xd_be32(m->file + 0x28), bytes = xd_be32(m->file + 0x2C);
    const Table* known = NULL;
    char row[ROW_MAX];
    for (u32 i = 0; i + 8 <= bytes; i += 8) {
        const u8* r = m->file + xd_be32(m->file + imports + i + 4);
        u8* at = NULL;
        for (; r[2] != 203; r += 8) { /* os_rel.c has walked this list before: it ends */
            u32 size;
            if (r[2] == 202) { at = section(m, r[3], &size); continue; }
            if (!at) continue;
            at += xd_be16(r);
            if (r[2] == 0 || r[2] == 201) continue;
            for (u32 k = 0; k < s_span_count; k++) {
                Span* s = &s_spans[k];
                if (at + 4 <= s->start || at >= s->start + span_bytes(s)) continue;
                if (known != s->t) describe(known = s->t, row);
                u32 in = (u32)(at - s->start), field = in % s->t->size;
                if (at < s->start || (row[field] != 'p' && row[field] != 'a'))
                    xd_module_problem("Module %u: byte %u of \"%s\" got an address, but no address belongs there", m->id, in, s->t->name);
                s->linked++;
            }
        }
    }
}

static void turn(u8* p, u32 size) {
    for (u32 i = 0; i < size / 2; i++) {
        u8 b = p[i];
        p[i] = p[size - 1 - i], p[size - 1 - i] = b;
    }
}

static void convert(const Module* m, Span* s) {
    char row[ROW_MAX];
    describe(s->t, row);
    u8* p = s->start;
    for (u32 r = 0; r < s->rows; r++, p += s->t->size) {
        for (u32 i = 0; i < s->t->size; i++) {
            if (row[i] != 'p' && row[i] != 'a' && row[i] != 'n') continue;
            if (!xd_be32(p + i)) continue;
            if (row[i] == 'n') xd_module_problem("Module %u: row %u of \"%s\" has a pointer that should be empty", m->id, r, s->t->name);
            s->filled++;
        }
    }
    if (s->filled != s->linked)
        xd_module_problem("Module %u: \"%s\" has %u address fields in use, but %u addresses", m->id, s->t->name, s->filled, s->linked);
    if (xd_module_problems()) return; /* the game stops before it reads any of this */
    p = s->start;
    for (u32 r = 0; r < s->rows; r++, p += s->t->size)
        for (u32 i = 0; i < s->t->size; i++)
            if (row[i] && row[i] != 'b') turn(p + i, field_size(row[i]));
}

/* ---- pointers whose far side the game also reads in the machine's order --------- */

static const Span* span_at(const void* p, u32 size) {
    for (u32 i = 0; i < s_span_count; i++)
        if (s_spans[i].start == p && s_spans[i].t->size == size) return &s_spans[i];
    return NULL;
}
static void* pointer(const u8* native) {
    u32 v;
    memcpy(&v, native, 4);
    return (void*)(uintptr_t)v;
}

static void check_far_sides(const Module* m) {
    int unused;
    const char* esaba_row = s_tables[table_of(&esabapokemondata_EX, &unused)].row;
    void** const tops[] = {(void**)&esabapokemondata_E1_top, (void**)&esabapokemondata_E2_top,
                           (void**)&esabapokemondata_E3_top, (void**)&esabapokemondata_EX_top};
    for (u32 i = 0, had = s_span_count; i < had; i++) {
        Span s = s_spans[i];
        for (u32 r = 0; r < s.rows; r++) {
            const u8* p = s.start + r * s.t->size;
            if (s.t->rows == &esabadata) {
                /* The game follows two pointers from here: variable, record. */
                void* to = pointer(p + 0x18);
                int ok = !to;
                for (int k = 0; k < 4; k++) ok |= to == (void*)tops[k];
                if (!ok) xd_module_problem("Module %u: row %u of \"esabadata\" points at no wild Pokemon list", m->id, r);
            } else if (s.t->size == 8 && !s.t->number) {
                /* count, rows */
                const Span* rows = span_at(pointer(p + 4), 0x0C);
                if (!span_at(pointer(p), 4) || !rows || strcmp(rows->t->row, esaba_row))
                    xd_module_problem("Module %u: \"%s\" does not lead to a list and its count", m->id, s.t->name);
            } else if (s.t->rows == &flag_level && pointer(p + 4)) {
                u32 words;
                memcpy(&words, p, 4);
                Span* w = add_span(m, k_flag_words.name, pointer(p + 4), words, &k_flag_words);
                if (!w) continue;
                check_addresses(m);
                convert(m, w);
            }
        }
    }
}

void xd_tables_linked(u8* file, u8* bss) {
    Module m = {file, bss, xd_be32(file)};
    if (s_any && s_module != m.id) xd_fatal("Module %u was never finished before module %u", s_module, m.id);
    collect(&m);
    check_addresses(&m);
    for (u32 i = 0; i < s_span_count; i++) convert(&m, &s_spans[i]);
    xd_module_check(); /* the next step follows addresses, so they have to be right */
    check_far_sides(&m);
    xd_module_check();
    u32 tables = 0, rows = 0;
    for (u32 i = 0; i < s_span_count; i++)
        if (s_spans[i].t != &k_count) tables++, rows += s_spans[i].rows;
    if (tables) {
        char about[80];
        snprintf(about, sizeof about, "%u: %u tables with %u rows are ready", m.id, tables, rows);
        xd_progress_line("module", about);
    }
    /* A table without a description stays out of reach: a reader that turned up
     * after all would stop at address 0 instead of seeing reversed numbers. */
    for (int i = 0; i < TABLES; i++)
        if (s_rows_set[i] && !s_tables[i].size) *s_tables[i].rows = NULL, *s_tables[i].number = NULL;
    forget();
}
