/* Screen refresh timing.
 *
 * One refresh of the 3DS screen counts as one GameCube field. The 3DS runs at
 * 59.83 Hz, the console at 59.94: the game's frame counter is 0.2% slow, while
 * OSGetTime stays exact.
 *
 * XD paces itself on this counter: its retrace callback shows a new picture
 * every refresh, or every second one, depending on GSgfxVideoSetLockFrameRate.
 * So refreshes that went by while the game was busy are all delivered, one
 * after the other, and none is skipped. */
#include "../os/xd_internal.h"
#include <dolphin/vi.h>

void (*xd_video_present)(void* fb);
void (*xd_video_black)(int black);

static OSThreadQueue s_waiting;
static VIRetraceCallback s_pre, s_post;
static u32 s_count;
static u32 s_seen;
static int s_started;
static void *s_next_fb, *s_flushed_fb, *s_current_fb;
static int s_flush, s_new_fb;
static BOOL s_black = TRUE, s_shown_black = -1;

void VIInit(void) {
    if (s_started) return;
    s_started = 1;
    s_seen = xd_host_vblanks();
    OSInitThreadQueue(&s_waiting);
}

int xd_vi_run(void) {
    if (!s_started || s_seen == xd_host_vblanks()) return 0;
    int picture = 0;
    s_seen++;
    s_count++;
    if (s_pre) s_pre(s_count);
    if (s_flush) {
        s_flush = 0;
        if (s_shown_black != s_black) {
            s_shown_black = s_black;
            if (xd_video_black) xd_video_black(s_black);
        }
        if (s_new_fb) {
            s_new_fb = 0;
            picture = 1;
            s_current_fb = s_flushed_fb;
            if (xd_video_present) xd_video_present(s_current_fb);
        }
    }
    xd_progress_refresh(picture);
    if (s_post) s_post(s_count);
    xd_pad_retrace(xd_host_ticks());
    OSWakeupThread(&s_waiting);
    return 1;
}

/* Changes wait for VIFlush, and then for the next refresh. */
void VISetNextFrameBuffer(void* fb) { s_next_fb = fb; }
void VISetBlack(BOOL black) { s_black = black != 0; }
void VIFlush(void) {
    BOOL level = OSDisableInterrupts();
    s_flush = 1;
    if (s_next_fb) {
        s_flushed_fb = s_next_fb;
        s_new_fb = 1;
        s_next_fb = NULL;
    }
    OSRestoreInterrupts(level);
}
/* The picture format is fixed by the 3DS screen; the graphics part reads the
 * mode from the game's own video state. */
void VIConfigure(const struct _GXRenderModeObj* rm) { (void)rm; }

void VIWaitForRetrace(void) {
    if (!s_started) xd_fatal("VIWaitForRetrace before VIInit");
    BOOL level = OSDisableInterrupts();
    u32 start = s_count;
    do OSSleepThread(&s_waiting);
    while (start == s_count);
    OSRestoreInterrupts(level);
}

u32 VIGetRetraceCount(void) {
    xd_irq_poll();
    return s_count;
}
void* VIGetCurrentFrameBuffer(void) { return s_current_fb; }
void* VIGetNextFrameBuffer(void) { return s_next_fb ? s_next_fb : s_flushed_fb; }

/* Fields alternate; XD uses this only when it renders half-height pictures. */
u32 VIGetNextField(void) { return (s_count & 1) ? VI_FIELD_ABOVE : VI_FIELD_BELOW; }
u32 VIGetTvFormat(void) { return VI_NTSC; }
/* No component cable: XD then skips its progressive-scan question. */
u32 VIGetDTVStatus(void) { return 0; }

VIRetraceCallback VISetPreRetraceCallback(VIRetraceCallback cb) {
    BOOL level = OSDisableInterrupts();
    VIRetraceCallback old = s_pre;
    s_pre = cb;
    OSRestoreInterrupts(level);
    return old;
}
VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback cb) {
    BOOL level = OSDisableInterrupts();
    VIRetraceCallback old = s_post;
    s_post = cb;
    OSRestoreInterrupts(level);
    return old;
}
