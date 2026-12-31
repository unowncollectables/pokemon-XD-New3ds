/* Lists every place where the game read or wrote at an address that is not a
 * multiple of the value's size. The compiler calls these after each check
 * (-fsanitize=alignment); nothing is stopped or changed. */
#include "../test.h"
#include <stdio.h>
#include <stdint.h>
typedef struct Place { const char* file; unsigned line, column; } Place;
typedef struct TypeName { unsigned short kind, info; char name[1]; } TypeName;
typedef struct Mismatch { Place at; const TypeName* type; unsigned char log_align, kind; } Mismatch;
void __ubsan_handle_type_mismatch_v1(Mismatch* d, uintptr_t address);
void __ubsan_handle_type_mismatch_v1(Mismatch* d, uintptr_t address) {
    if (d->at.column == ~0u) return; /* each place once */
    char text[300];
    snprintf(text, sizeof text, "unaligned: %s:%u %s at ...%X, wants %u\n", d->at.file, d->at.line, d->type->name, (unsigned)(address & 15), 1u << d->log_align);
    t_print(text);
    d->at.column = ~0u;
}
