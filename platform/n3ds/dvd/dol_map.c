/* Original address -> ours, from the list tools/gen_dol_map.py makes. */
#include "../os/xd_internal.h"

#pragma weak xd_dol_map
#pragma weak xd_dol_map_count

/* Also finds an address inside a variable, like the third entry of an array. */
void* xd_dol_map_find(u32 a) {
    if (!&xd_dol_map_count) return NULL;
    u32 lo = 0, hi = xd_dol_map_count; /* the last entry that starts at or before a */
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (xd_dol_map[mid].address <= a) lo = mid + 1; else hi = mid;
    }
    if (lo == 0) return NULL;
    const xd_dol_entry* e = &xd_dol_map[lo - 1];
    u32 in = a - e->address;
    return in == 0 || in < e->size ? (u8*)e->ours + in : NULL;
}
