/* Builds a made-up module like those on the disc: a header, code that stores
 * addresses into the main program, one data section, one zeroed section, and
 * the lists of addresses to fill in. No byte of it comes from a game. */
#ifndef MODULE_MAKER_H
#define MODULE_MAKER_H
#include <dolphin/types.h>
#ifdef __cplusplus
extern "C" {
#endif
void mod_begin(u32 id);
/* Room in the data section, zeroed; returns its offset. */
u32 mod_room(u32 size, u32 align);
u8* mod_at(u32 offset);
/* The four bytes at `offset` get the address of other data, of the zeroed
 * section, or of a place in the main program. */
void mod_link(u32 offset, u32 to);
void mod_link_bss(u32 offset, u32 to);
void mod_link_main(u32 offset, u32 console_address);
int mod_has_link(u32 offset);
void mod_unlink(u32 offset); /* takes the last one for this place back */
/* The start code stores the address of `offset` at console_address. */
void mod_store(u32 console_address, u32 offset);
/* The same with the address of the start code itself. */
void mod_store_code(u32 console_address);
/* Lays the file out in fresh memory (or in `reuse`) and returns it. Without
 * `bss` it has no zeroed section, like the modules on the disc. */
u8* mod_finish(u8* reuse, u8** bss);
u8* mod_data(u8* file); /* where offset 0 of the data went */
u32 mod_file_size(void);
#ifdef __cplusplus
}
#endif
#endif
