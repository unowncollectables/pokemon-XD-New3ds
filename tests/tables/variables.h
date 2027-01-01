#ifndef VARIABLES_H
#define VARIABLES_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct TestTable {
    const char* name;
    void** rows;
    u32** number;
    const char* row;
    u32 size;
} TestTable;
extern const TestTable test_tables[];
extern u8 relglobal_unk270[0x1BFC];
#define ROOM_LISTS 0x80007000u
#define UNKNOWN 0x80006FF0u
#define NOT_READ 0x80006FE0u
#define DEBUG_MENU 0x80006FD0u
extern void* debugMenuDataGetPtr;
u32 rows_address(int table), number_address(int table);
void* find_variable(u32 address, int is_store);
int table_named(const char* name);
#ifdef __cplusplus
}
#endif
#endif
