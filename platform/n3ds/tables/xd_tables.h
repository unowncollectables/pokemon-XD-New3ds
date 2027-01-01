/* The game's data tables, which come from modules on the player's disc.
 *
 * A module is loaded and its addresses are filled in by os/os_rel.c. After
 * that every number in it is still in the console's byte order. The game's
 * portable code wants its 60-odd tables in the machine's own order and leaves
 * everything else to its big-endian helpers. These two calls, both made by
 * os_rel.c, turn exactly those tables round, where they lie. */
#ifndef XD_TABLES_H
#define XD_TABLES_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif

/* The module's start code stores `value` into a variable of the main program.
 * `address` is the variable's place on the console, only for messages. */
void xd_tables_store(u32 module, u32 address, void* variable, u32 value);
/* The same for the address of a function in the module. */
void xd_tables_store_code(u32 module, u32 address, void* variable);

/* The module at `file` is linked and has made all its stores. Tables that
 * those stores named are converted, or the program stops and says why. */
void xd_tables_linked(u8* file, u8* bss);

#ifdef __cplusplus
}
#endif
#endif
