/* The conversion by itself, on made-up modules. What the game's own code makes
 * of a converted module is tested in game_readers.cpp. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "fake_disc.h"
#include "fill.h"
#include "module_maker.h"
#include "test.h"
#include "variables.h"
#include <string.h>

enum { ID = 88 };
static u8 s_before[0x200000];
static u8 *s_file, *s_bss;

static void start(void) {
    start_system(DISC_FOLDER);
    xd_rel_set_resolver(find_variable);
    mod_begin(ID);
}
static void finish(u8* reuse) {
    s_file = mod_finish(reuse, &s_bss);
    memcpy(s_before, s_file, mod_file_size());
    CHECK(OSLinkFixed(s_file, s_bss));
}
static u32 before(u32 at, u32 size) {
    const u8* p = s_before + (mod_data(s_file) - s_file) + at;
    return size == 1 ? *p : size == 2 ? xd_be16(p) : xd_be32(p);
}
static u32 now(u32 at, u32 size) {
    const u8* p = mod_data(s_file) + at;
    u32 v = 0;
    memcpy(&v, p, size);
    return v;
}

/* Every field of a table: numbers as they were, addresses filled in. */
static void same_values(int t) {
    const TestTable* d = &test_tables[t];
    CHECK(*d->rows == mod_data(s_file) + rows_at[t]);
    if (d->number) EQ(**d->number, rows_in[t]);
    for (u32 i = 0; i < rows_in[t] * d->size; i++) {
        char c = letter(d->row, i % d->size);
        if (!c) continue;
        u32 v = now(rows_at[t] + i, width(c));
        if (c == 'p' || c == 'a') {
            CHECK(v == 0 || (v >= 0x10000 && (v & 3) == 0)); /* an address of ours, not a turned one */
        } else {
            EQ(v, before(rows_at[t] + i, width(c)));
        }
    }
}

static void check_all(void) {
    for (int t = 0; test_tables[t].name; t++)
        if (test_tables[t].size) same_values(t);
}

static void every_table(void) {
#if UINTPTR_MAX > 0xFFFFFFFFu
    /* The window lies above 4 GB on a 64-bit PC, so main.dol addresses cannot
     * be stored there. The 32-bit run has them. */
    return;
#endif
    start(), fill();
    finish(NULL);
    check_all();
    /* What lies between the tables is as it was. */
    for (int t = 0; test_tables[t].name; t++)
        if (test_tables[t].size && !special(t)) EQ(now(rows_at[t] + rows_in[t] * test_tables[t].size, 4), 0xA5A5A5A5);
    /* A second module with the same tables, as when a menu's module comes back. */
    CHECK(OSUnlink(s_file));
    mod_begin(ID + 1), fill();
    finish(NULL);
    check_all();
}

static int one_table(const char* name, u32 rows) {
    int t = table_named(name);
    start();
    add_table(t, rows);
    return t;
}

static void moves_only(void) {
    int t = one_table("waza_data", 30);
    finish(NULL);
    same_values(t);
    CHECK(!*test_tables[table_named("item_data_prime")].rows);
}

/* Memory of a module that is gone is used again. The old table variable still
 * points there and must not have the new module's bytes turned. */
static void memory_used_again(void) {
    one_table("shopGoods", 5000);
    finish(NULL);
    u8* old = s_file;
    CHECK(OSUnlink(old));
    mod_begin(300);
    u32 list = mod_room(8, 4), count = mod_room(4, 4), more = mod_room(4000, 4);
    mod_link(list, count), mod_link(list + 4, more);
    for (u32 i = 0; i < 4000; i++) *mod_at(more + i) = (u8)dice();
    xd_put32(mod_at(count), 111);
    mod_store(ROOM_LISTS + 0x40, list);
    finish(old);
    for (u32 i = 0; i < 4000; i++) EQ(now(more + i, 1), before(more + i, 1));
    EQ(xd_be32(mod_data(s_file) + count), 111);
    /* The list's own address is kept in the console's order, everywhere. */
    EQ(xd_be32(relglobal_unk270 + 0x40), (uintptr_t)(mod_data(s_file) + list));
    EQ(xd_be32(mod_data(s_file) + list + 4), (uintptr_t)(mod_data(s_file) + more));
}

static void unread_tables(void) {
    int t = table_named("fight_orre_data");
    start();
    rows_at[t] = mod_room(64, 4);
    mod_store(rows_address(t), rows_at[t]);
    add_count(t, 3);
    memset(mod_at(rows_at[t]), 0x5A, 64);
    finish(NULL);
    CHECK(!*test_tables[t].rows && !*test_tables[t].number);
    EQ(now(rows_at[t], 4), 0x5A5A5A5A);
}

/* A pair of variables that nothing reads, and the debug menu's code: the rest still loads. */
static void left_alone(void) {
    int t = one_table("menu_se", 2);
    mod_store(NOT_READ, rows_at[t]), mod_store(NOT_READ + 4, number_at[t]), mod_store_code(DEBUG_MENU);
    finish(NULL);
    same_values(t);
    CHECK(!debugMenuDataGetPtr);
}

static void shared_count(void) {
    int a = one_table("snd_test_se", 9), b = table_named("snd_test_env");
    rows_at[b] = mod_room(18, 4);
    mod_store(rows_address(b), rows_at[b]), mod_store(number_address(b), number_at[a]);
    finish(NULL);
    EQ(**test_tables[a].number, 9), EQ(**test_tables[b].number, 9);
}

static void flag_words(void) {
    start(), add_flag_levels();
    int t = table_named("flag_level");
    u32 words = mod_room(12, 4);
    xd_put32(mod_at(words + 4), 0x01020304);
    xd_put32(mod_at(rows_at[t]), 3), mod_link(rows_at[t] + 4, words);
    xd_put32(mod_at(rows_at[t] + 8), 2), mod_link_bss(rows_at[t] + 12, 0x10);
    finish(NULL);
    EQ(now(rows_at[t], 4), 3), EQ(now(words + 4, 4), 0x01020304);
}

/* ---- each of these must stop --------------------------------------------------- */
#define STOPS(fn, message, ...) static void fn##_stops(void) { expect_stop(message); __VA_ARGS__; finish(NULL); }

STOPS(too_many_rows, "\"waza_data\" has 100000 rows of 56 bytes, but only",
      int t = one_table("waza_data", 3); xd_put32(mod_at(number_at[t]), 100000))
STOPS(negative_rows, "rows of 292 bytes, but only",
      int t = one_table("pokemon_data", 3); xd_put32(mod_at(number_at[t]), 0xFFFFFFFF))
STOPS(overlap, "\"shopData\" and \"mball_data\" overlap",
      int t = one_table("shopData", 8); int b = table_named("mball_data");
      mod_store(rows_address(b), rows_at[t] + 4); add_count(b, 2))
STOPS(runs_into_unread, "\"shopData\" runs into \"kinomiData\"",
      int t = one_table("shopData", 8); int b = table_named("kinomiData");
      mod_store(rows_address(b), rows_at[t] + 4); add_count(b, 2))
STOPS(no_count, "has \"mailData\" but not its count",
      start(); mod_store(rows_address(table_named("mailData")), mod_room(0x14, 4)))
STOPS(only_count, "counts \"mailData\" but does not have it", start(); add_count(table_named("mailData"), 2))
STOPS(count_elsewhere, "the count of \"mailData\" lies outside", start(); int t = table_named("mailData");
      mod_store(rows_address(t), mod_room(0x14, 4)); mod_store(number_address(t), 0x10000))
STOPS(address_on_number, "byte 24 of \"zokusei_data\" got an address",
      int t = one_table("zokusei_data", 3); mod_link_bss(rows_at[t] + 24, 0))
STOPS(address_half_in, "got an address, but no address belongs there",
      start(); int t = table_named("table_res"); rows_at[t] = mod_room(8, 4);
      mod_store(rows_address(t), rows_at[t]); add_count(t, 2); mod_link_bss(rows_at[t] + 2, 0))
STOPS(plain_number_as_address, "address fields in use",
      int t = one_table("mball_data", 3); (void)t; int w = table_named("snd_wave_data");
      rows_at[w] = mod_room(0x18, 4); xd_put32(mod_at(rows_at[w] + 0x14), 7);
      mod_store(rows_address(w), rows_at[w]); add_count(w, 1))
STOPS(sound_in_use, "row 1 of \"snd_data\" has a pointer that should be empty",
      int t = one_table("snd_data", 3); xd_put32(mod_at(rows_at[t] + 0x14), 7))
STOPS(sound_pointer_linked, "got an address, but no address belongs there",
      int t = one_table("snd_data", 3); mod_link_bss(rows_at[t] + 0x14, 7))
STOPS(odd_place, "\"mailData\" starts at an odd address", start(); int t = table_named("mailData");
      mod_store(rows_address(t), mod_room(0x40, 4) + 2); add_count(t, 1))
STOPS(unknown_variable, "fills the variable at 80006FF0, and no table is known there",
      start(); mod_store(UNKNOWN, mod_room(4, 4)))
STOPS(stored_twice, "stores \"menu_se\" twice",
      int t = one_table("menu_se", 2); mod_store(rows_address(t), rows_at[t]))
STOPS(wild_places, "row 4 of \"esabadata\" points at no wild Pokemon list",
      start(); add_wild(); mod_link_main(rows_at[table_named("esabadata")] + 4 * 0x1C + 0x18, rows_address(0)))
STOPS(wild_list, "\"esabapokemondata_E2_top\" does not lead to a list and its count",
      start(); add_wild(); u32 at = rows_at[table_named("esabapokemondata_E2_top")] + 4;
      mod_unlink(at); mod_link(at, rows_at[table_named("esabadata")]))
STOPS(code_as_table, "stores the address of PowerPC code at 8000", start(); mod_store_code(rows_address(table_named("menu_se"))))
/* One stop names how many things are wrong, and the log has each. */
STOPS(two_problems, "fills the variable at 80006FF0, and no table is known there\n(the first of 3 problems",
      int t = one_table("waza_data", 3); xd_put32(mod_at(number_at[t]), 100000); mod_store(UNKNOWN, 0);
      mod_store(rows_address(table_named("mailData")), 0))
STOPS(flag_words_too_long, "\"flag_level's words\" has 999 rows",
      start(); add_flag_levels(); u32 at = rows_at[table_named("flag_level")];
      xd_put32(mod_at(at), 999); mod_link_bss(at + 4, 0))

const Test t_rel[] = {
    {"every_table", every_table}, {"moves_only", moves_only}, {"memory_used_again", memory_used_again},
    {"unread_tables", unread_tables}, {"shared_count", shared_count}, {"left_alone", left_alone}, {"flag_words", flag_words},
#define S(fn) {#fn "_stops", fn##_stops}
    S(too_many_rows), S(negative_rows), S(overlap), S(runs_into_unread), S(no_count), S(only_count), S(count_elsewhere),
    S(address_on_number), S(address_half_in), S(plain_number_as_address), S(sound_in_use), S(sound_pointer_linked),
    S(odd_place), S(unknown_variable), S(stored_twice), S(wild_places), S(wild_list), S(flag_words_too_long), S(two_problems), S(code_as_table), TEST_LIST_END};
/* The system layer's runner has a slot for each of its own groups. */
const Test t_sched[] = {TEST_LIST_END}, t_time[] = {TEST_LIST_END}, t_gsthread[] = {TEST_LIST_END},
           t_disc[] = {TEST_LIST_END}, t_io[] = {TEST_LIST_END}, t_card[] = {TEST_LIST_END}, t_card_save[] = {TEST_LIST_END};
void* GXSetDrawSyncCallback(void* callback);
void* GXSetDrawSyncCallback(void* callback) { return callback; }
