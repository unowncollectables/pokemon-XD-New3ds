/* Fills made-up modules with tables of random numbers. */
#ifndef FILL_H
#define FILL_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { COUNT = 0x100 };
/* For each table: where its rows and its count are in the data, how many rows. */
extern u32 rows_at[COUNT], number_at[COUNT], rows_in[COUNT];
u32 dice(void); /* 0 to 0xFFFF, the same row of numbers in every run */
char letter(const char* row, u32 at);
u32 width(char letter);
void add_count(int table, u32 rows);
void add_table(int table, u32 rows);
void add_wild(void);
void add_flag_levels(void);
int special(int table);
void fill(void); /* all of them */
#ifdef __cplusplus
}
#endif
#endif
