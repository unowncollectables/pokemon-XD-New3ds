/* Parts of the console's library that are not written yet. Each stops the game
 * with its name when it is reached; none pretends to work.
 *
 * Movies: the picture decoder (THP is a kind of JPEG per frame) and its sound.
 * XD calls THPInit when the first movie starts. */
#include "../os/xd_internal.h"

int THPInit(void);
int THPInit(void) { XD_MISSING("movies"); }
s32 THPVideoDecode(void* file, void* y, void* u, void* v, void* work);
s32 THPVideoDecode(void* file, void* y, void* u, void* v, void* work) {
    (void)file, (void)y, (void)u, (void)v, (void)work;
    XD_MISSING("movies");
}

/* The developers' performance bar. The game sets it up at every start and draws
 * it only in a debug mode, so the set-up is accepted and the rest stops. */
void PERFInit(u32 a, u32 b, u32 c, void* d, void* e, void* f);
void PERFInit(u32 a, u32 b, u32 c, void* d, void* e, void* f) { (void)a, (void)b, (void)c, (void)d, (void)e, (void)f; }
void PERFSetDrawBWBarKey(u32 on);
void PERFSetDrawBWBarKey(u32 on) { (void)on; }

#define BAR(name, args) void name args; void name args { XD_MISSING("the developers' performance bar"); }
BAR(PERFStartFrame, (void))
BAR(PERFEndFrame, (void))
BAR(PERFStopAutoSampling, (void))
BAR(PERFPreDraw, (void))
BAR(PERFPostDraw, (void))
BAR(PERFDumpScreen, (void))
void PERFStartAutoSampling(f32 interval);
void PERFStartAutoSampling(f32 interval) { (void)interval; XD_MISSING("the developers' performance bar"); }
/* XD registers its own frame tokens through this one at every start; the bar
 * only listens in between. Without a bar they go straight to the graphics. */
void (*GXSetDrawSyncCallback(void (*cb)(u16)))(u16);
void PERFSetDrawSyncCallback(void (*cb)(u16));
void PERFSetDrawSyncCallback(void (*cb)(u16)) { GXSetDrawSyncCallback(cb); }
