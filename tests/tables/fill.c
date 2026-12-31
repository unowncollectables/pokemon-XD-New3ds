/* Fills made-up modules with tables of random numbers. */
#include "fill.h"
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "module_maker.h"
#include "test.h"
#include "variables.h"
#include <string.h>

u32 rows_at[COUNT], number_at[COUNT], rows_in[COUNT];

u32 dice(void) {
    static u32 v = 0x12345;
    return v = v * 1103515245 + 12345, v >> 8 & 0xFFFF;
}

/* The letter that byte `at` of a row starts with, found by counting from the
 * front each time; 0 inside a field. Kept apart from the converter's own way. */
char letter(const char* row, u32 at) {
    char flat[0x130 * 2];
    u32 n = 0, open = 0, repeat = 0, times = 0;
    for (const char* s = row; *s; s++) {
        if (*s >= '0' && *s <= '9') { times = times * 10 + (u32)(*s - '0'); continue; }
        if (*s == ' ') continue;
        if (*s == '(') { open = n, repeat = times ? times : 1, times = 0; continue; }
        if (*s == ')') {
            u32 one = n - open;
            for (u32 k = 1; k < repeat; k++) memcpy(flat + n, flat + open, one), n += one;
            continue;
        }
        for (u32 k = times ? times : 1; k; k--) {
            flat[n++] = *s;
            if (*s == 'h') flat[n++] = 0;
            if (strchr("wpan", *s)) flat[n++] = 0, flat[n++] = 0, flat[n++] = 0;
        }
        times = 0;
    }
    CHECK(at < n);
    return flat[at];
}
u32 width(char c) { return c == 'b' ? 1 : c == 'h' ? 2 : 4; }

void add_count(int t, u32 rows) {
    number_at[t] = mod_room(4, 4), rows_in[t] = rows;
    xd_put32(mod_at(number_at[t]), rows);
    mod_store(number_address(t), number_at[t]);
}
void add_table(int t, u32 rows) {
    const TestTable* d = &test_tables[t];
    rows_at[t] = mod_room(rows * d->size, 4);
    for (u32 i = 0; i < rows * d->size; i++) {
        char c = letter(d->row, i % d->size);
        u8* p = mod_at(rows_at[t] + i);
        if (c == 'b') *p = (u8)dice();
        if (c == 'h') xd_put16(p, (u16)dice());
        if (c == 'w') xd_put32(p, dice() << 16 | dice());
        /* A third of the addresses stay empty. */
        if ((c == 'p' || c == 'a') && dice() % 3) mod_link_main(rows_at[t] + i, FAKE_DATA + (dice() & 0xFC));
    }
    mod_store(rows_address(t), rows_at[t]);
    mod_room(dice() % 3 * 4 + 4, 4); /* something else in between */
    memset(mod_at(rows_at[t] + rows * d->size), 0xA5, 4);
    if (d->number) add_count(t, rows);
}

/* The wild Pokemon tables lean on each other. */
void add_wild(void) {
    static const char* const lists[] = {"esabapokemondata_E1", "esabapokemondata_E2", "esabapokemondata_E3", "esabapokemondata_EX"};
    static const char* const tops[] = {"esabapokemondata_E1_top", "esabapokemondata_E2_top", "esabapokemondata_E3_top", "esabapokemondata_EX_top"};
    int esaba = table_named("esabadata");
    for (int i = 0; i < 4; i++) {
        int list = table_named(lists[i]), top = table_named(tops[i]);
        add_table(list, 2 + dice() % 4);
        rows_at[top] = mod_room(8, 4), rows_in[top] = 1;
        mod_link(rows_at[top], number_at[list]), mod_link(rows_at[top] + 4, rows_at[list]);
        mod_store(rows_address(top), rows_at[top]);
    }
    add_count(esaba, 5);
    rows_at[esaba] = mod_room(5 * 0x1C, 4);
    for (u32 r = 0; r < 5; r++) {
        for (u32 i = 0; i < 6; i++) xd_put32(mod_at(rows_at[esaba] + r * 0x1C + i * 4), dice() << 9);
        if (r < 4) mod_link_main(rows_at[esaba] + r * 0x1C + 0x18, rows_address(table_named(tops[r])));
    }
    mod_store(rows_address(esaba), rows_at[esaba]);
}
void add_flag_levels(void) {
    int t = table_named("flag_level");
    add_count(t, 4);
    rows_at[t] = mod_room(32, 4);
    mod_store(rows_address(t), rows_at[t]);
}

/* Tables that are not just random. */
int special(int t) {
    const char* n = test_tables[t].name;
    return !strncmp(n, "esaba", 5) ? strcmp(n, "esabaappdata") : !strcmp(n, "flag_level");
}
void fill(void) {
    for (int t = 0; test_tables[t].name; t++)
        if (test_tables[t].size && !special(t)) add_table(t, 1 + dice() % 40);
    add_wild(), add_flag_levels();
}
