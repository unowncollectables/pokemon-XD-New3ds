/* What the layer takes from the port's other parts. */
#include <xd_system.h>
void* GXSetDrawSyncCallback(void* callback);
void* GXSetDrawSyncCallback(void* callback) { (void)callback; xd_fatal("GXSetDrawSyncCallback is the graphics part's"); }

/* tables/xd_tables.c needs the game's variables. Here a store is just a store,
 * and no module has tables. */
#include "../../platform/n3ds/tables/xd_tables.h"
void xd_tables_store(u32 module, u32 address, void* variable, u32 value) {
    (void)module, (void)address;
    *(u32*)variable = value;
}
void xd_tables_store_code(u32 module, u32 address, void* variable) {
    (void)variable;
    xd_fatal("Module %u: %08X gets the address of code", module, address);
}
void xd_tables_linked(u8* file, u8* bss) { (void)file, (void)bss; }
