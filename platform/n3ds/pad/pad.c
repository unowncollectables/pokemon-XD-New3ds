/* The controller calls. One controller, in port 1.
 *
 * XD reads the pad in a sampling callback and counts rumble time in callbacks.
 * It asks for a sample every 11 ms, which on an NTSC console means two per
 * field, so that is the rate here: one at each refresh, one half a field on.
 *
 * The game looks at the newest sample once in every picture. On the 3DS a picture
 * can take longer, and samples are only taken where the game lets go of the
 * processor, so a press is kept until the game has looked at it once. */
#include "../os/xd_internal.h"
#include "pad_core.h"
#include "xd_pad.h"
#include <dolphin/pad.h>
#include <dolphin/si.h>
#include <xd_compat.h>

#define HALF_FIELD ((int64_t)XD_TICKS_PER_SEC * 1001 / 120000)

static PADSamplingCallback s_callback;
static int64_t s_second = INT64_MAX; /* time of the sample between refreshes */
static int s_per_field = 1;
static xd_pad_map s_map;
static int s_ready;
static u16 s_down, s_unseen; /* held at the last sample; pressed since the game last looked */

BOOL PADInit(void) {
    if (!s_ready) s_map = xd_pad_default_map;
    s_ready = 1;
    s_down = s_unseen = 0;
    return TRUE;
}

void xd_pad_seen(void) { s_unseen = 0; }

/* A line in the log for each press and release. */
static void say_changes(const PADStatus* now) {
    static const struct { u16 bit; const char* name; } names[] = {
        {PAD_BUTTON_A, "A"}, {PAD_BUTTON_B, "B"}, {PAD_BUTTON_X, "X"}, {PAD_BUTTON_Y, "Y"}, {PAD_BUTTON_START, "START"},
        {PAD_TRIGGER_Z, "SELECT"}, {PAD_TRIGGER_L, "L"}, {PAD_TRIGGER_R, "R"}, {PAD_BUTTON_UP, "up"},
        {PAD_BUTTON_DOWN, "down"}, {PAD_BUTTON_LEFT, "left"}, {PAD_BUTTON_RIGHT, "right"}};
    static int tilted;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if ((now->button ^ s_down) & names[i].bit) xd_note("button", "%s %s", names[i].name, now->button & names[i].bit ? "is pressed" : "is let go");
    if (tilted != (now->stickX || now->stickY)) {
        tilted = !tilted;
        xd_note("button", tilted ? "the circle pad is moved" : "the circle pad is let go");
    }
}

u32 PADRead(PADStatus* status) {
    xd_buttons in;
    xd_host_buttons(&in);
    if (!s_ready) xd_fatal("PADRead before PADInit");
    xd_presses_add(&in);
    xd_pad_convert(&s_map, &in, &status[0]);
    say_changes(&status[0]);
    s_unseen |= status[0].button & ~s_down;
    s_down = status[0].button;
    status[0].button |= s_unseen;
    for (int i = 1; i < 4; i++) {
        status[i] = (PADStatus){0};
        status[i].err = PAD_ERR_NO_CONTROLLER;
    }
    return 0; /* ports with a rumble motor: the 3DS has none */
}

/* The system calibrates the circle pad; there is no origin to take again. */
BOOL PADReset(u32 mask) { return (void)mask, TRUE; }
BOOL PADRecalibrate(u32 mask) { return (void)mask, TRUE; }
void PADSetAnalogMode(u32 mode) { (void)mode; }
void PADControlAllMotors(const u32* commandArray) { (void)commandArray; }

PADSamplingCallback PADSetSamplingCallback(PADSamplingCallback callback) {
    BOOL level = OSDisableInterrupts();
    PADSamplingCallback old = s_callback;
    s_callback = callback;
    OSRestoreInterrupts(level);
    return old;
}

/* The console takes 0 to 11 ms; XD only ever asks for 11. */
void SISetSamplingRate(u32 msec) {
    if (msec < 9 || msec > 11) xd_fatal("SISetSamplingRate(%u): only XD's own 11 ms is written", msec);
    s_per_field = 2;
}

void xd_pad_retrace(int64_t now) {
    if (!s_callback) return;
    s_callback();
    if (s_per_field == 2) s_second = now + HALF_FIELD;
}

int64_t xd_pad_due(void) { return s_second; }
void xd_pad_run(int64_t now) {
    (void)now;
    s_second = INT64_MAX;
    if (s_callback) s_callback();
}

u32 SIProbe(s32 chan) { return chan == 0 ? SI_GC_CONTROLLER : SI_ERROR_NO_RESPONSE; }
