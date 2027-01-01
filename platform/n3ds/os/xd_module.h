/* What os_rel.c, os_prolog.c and tables/xd_tables.c share about relocatable modules. */
#ifndef XD_MODULE_H
#define XD_MODULE_H
#include "xd_internal.h"

/* Something in the module that the port can't deal with. It goes into log.txt and the work
 * goes on, so that one run shows everything that is wrong with a module; then
 * xd_module_check() stops the game if there was anything. */
void xd_module_problem(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void xd_module_check(void);
u32 xd_module_problems(void);

static inline u32 xd_module_sections(const u8* file) { return xd_be32(file + 0x0C); }

/* A section's bytes, or NULL for an empty one; one that the file holds no bytes
 * for is the module's zeroed memory. *code: holds instructions. */
static inline u8* xd_module_section(u8* file, u8* bss, u32 i, u32* size, int* code) {
    if (i >= xd_module_sections(file))
        xd_fatal("Module %u names section %u of %u", (unsigned)xd_be32(file), (unsigned)i, (unsigned)xd_module_sections(file));
    const u8* e = file + xd_be32(file + 0x10) + i * 8;
    u32 off = xd_be32(e);
    *size = xd_be32(e + 4);
    *code = off & 1;
    off &= ~3u;
    if (*size == 0) return NULL;
    return off ? file + off : bss;
}
#endif
