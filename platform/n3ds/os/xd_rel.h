/* Between os_rel.c, which links a module, and os_prolog.c, which carries out
 * its start code. */
#ifndef XD_REL_H
#define XD_REL_H
#include "xd_internal.h"
#include "xd_module.h"

typedef struct Module {
    u8* file;
    u8* bss;
    u32 id, sections;
    u32 prolog_section, prolog;
} Module;

/* Section i sits at the made-up address OWN + i * 16 MB. The console has
 * nothing there: its memory ends at 0x81800000. */
#define XD_REL_OWN 0x90000000u
#define XD_REL_ROOM 0x01000000u
#define XD_REL_SECTIONS 64u

/* What linking put into an instruction. */
enum { LINKED_NOT, LINKED_OWN, LINKED_MAIN, LINKED_OUT /* in a way os_rel.c has no answer for; that matters only when it is reached */ };

/* The entry of the module's link lists that touches these bytes of a section, or NULL. */
const u8* xd_rel_entry(const Module* m, u32 sec, u32 offset, u32 size, u32* module);
/* Steps through _prolog. `text` is its linked section, and `linked` holds one of
 * the values above for each instruction. */
void xd_rel_run_prolog(const Module* m, const u8* text, u32 size, const u8* linked);
#endif
