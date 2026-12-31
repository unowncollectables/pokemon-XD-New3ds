/* The controller calls. One controller, in port 1.
 *
 * XD reads the pad in a sampling callback and counts rumble time in callbacks.
 * It asks for a sample every 11 ms, which on an NTSC console means two per
 * field, so that is the rate here: one at each refresh, one half a field on. */
#include "../os/xd_internal.h"
#include "pad_core.h"
#include <dolphin/pad.h>
#include <dolphin/si.h>

#define HALF_FIELD ((int64_t)XD_TICKS_PER_SEC * 1001 / 120000)

static PADSamplingCallback s_callback;
static int64_t s_second = INT64_MAX; /* time of the sample between refreshes */
static int s_per_field = 1;
static xd_pad_map s_map;
static int s_ready;

BOOL PADInit(void) {
    if (!s_ready) s_map = xd_pad_default_map;
    s_ready = 1;
    return TRUE;
}

u32 PADRead(PADStatus* status) {
    xd_buttons in;
    xd_host_buttons(&in);
    if (!s_ready) xd_fatal("PADRead before PADInit");
    xd_pad_convert(&s_map, &in, &status[0]);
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
