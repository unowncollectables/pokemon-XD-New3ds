/* What the layer takes from the port's other parts. */
#include <xd_system.h>
void* GXSetDrawSyncCallback(void* callback);
void* GXSetDrawSyncCallback(void* callback) { (void)callback; xd_fatal("GXSetDrawSyncCallback is the graphics part's"); }
