/* The game's table variables, for the tests that run without the game, and a
 * made-up place for each in the main program. */
#include "variables.h"
#include "../../platform/n3ds/os/xd_internal.h"

#define TABLE(name, size, row) void* name; u32* name##_number;
#define SINGLE(name, size, row) void* name;
#define NO_READER(name) void* name; u32* name##_number;
#include "../../platform/n3ds/tables/xd_table_list.h"
#undef TABLE
#undef SINGLE
#undef NO_READER
u8 relglobal_unk270[0x1BFC];
u32 unknown_variable, relglobal_unk48[2], relglobal_unk1E74;
void *debugMenuDataGetPtr, *debugMenuDataGetNum;

const TestTable test_tables[] = {
#define TABLE(name, size, row) {#name, &name, &name##_number, row, size},
#define SINGLE(name, size, row) {#name, &name, 0, row, size},
#define NO_READER(name) {#name, &name, &name##_number, "", 0},
#include "../../platform/n3ds/tables/xd_table_list.h"
    {0, 0, 0, 0, 0}};

enum { BASE = 0x80005800 };
u32 rows_address(int t) { return BASE + (u32)t * 8; }
u32 number_address(int t) { return BASE + (u32)t * 8 + 4; }
void* find_variable(u32 a, int is_store) {
    (void)is_store;
    if (a >= ROOM_LISTS && a < ROOM_LISTS + 0x1BFC) return relglobal_unk270 + (a - ROOM_LISTS);
    if (a == UNKNOWN) return &unknown_variable;
    if (a == NOT_READ || a == NOT_READ + 4) return &relglobal_unk48[(a - NOT_READ) / 4];
    if (a == DEBUG_MENU) return &debugMenuDataGetPtr;
    u32 i = (a - BASE) / 8;
    if (a < BASE || i >= sizeof test_tables / sizeof test_tables[0] - 1) return 0;
    return a & 4 ? (void*)test_tables[i].number : (void*)test_tables[i].rows;
}
int table_named(const char* name) {
    for (int i = 0;; i++) {
        const char *a = test_tables[i].name, *b = name;
        while (*a && *a == *b) a++, b++;
        if (*a == *b) return i;
    }
}
