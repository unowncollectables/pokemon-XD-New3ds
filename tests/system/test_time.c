/* Clock, calendar, alarms, screen refresh, controller sampling. */
#include "../../platform/n3ds/os/xd_internal.h"
#include "../../platform/n3ds/pad/pad_core.h"
#include "fake_disc.h"
#include "host_virtual.h"
#include "test.h"
#include <dolphin/pad.h>
#include <dolphin/si.h>
#include <dolphin/vi.h>
#include <string.h>

#define SEC ((OSTime)XD_TICKS_PER_SEC)

static void is_date(OSTime t, int y, int mo, int d, int h, int mi, int s, int wday, int yday) {
    OSCalendarTime c;
    OSTicksToCalendarTime(t, &c);
    EQ(c.year, y), EQ(c.mon, mo - 1), EQ(c.mday, d), EQ(c.hour, h), EQ(c.min, mi), EQ(c.sec, s);
    EQ(c.wday, wday), EQ(c.yday, yday);
    EQ(OSCalendarTimeToTicks(&c), t);
}
static void calendar(void) {
    is_date(0, 2000, 1, 1, 0, 0, 0, 6, 0);
    is_date(59 * 86400 * SEC, 2000, 2, 29, 0, 0, 0, 2, 59);
    is_date(366 * 86400 * SEC, 2001, 1, 1, 0, 0, 0, 1, 0);
    is_date((9862 * 86400ll + 7 * 3600 + 21 * 60 + 5) * SEC, 2027, 1, 1, 7, 21, 5, 5, 0);
    is_date(-SEC, 1999, 12, 31, 23, 59, 59, 5, 364);
    /* every day of four centuries, against a plain day counter */
    static const int len[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int y = 1900, m = 0, d = 1, w = 1, yd = 0;
    for (int day = -36524; day < 109574; day++) {
        OSCalendarTime c;
        OSTicksToCalendarTime(day * 86400ll * SEC, &c);
        if (c.year != y || c.mon != m || c.mday != d || c.wday != w || c.yday != yd) EQ(day, 0);
        if (OSCalendarTimeToTicks(&c) != day * 86400ll * SEC) EQ(day, 1);
        int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
        w = (w + 1) % 7, yd++;
        if (++d > len[m] + (m == 1 && leap)) {
            d = 1;
            if (++m == 12) m = 0, y++, yd = 0;
        }
    }
    OSCalendarTime c;
    OSTicksToCalendarTime(SEC / 4 + 41, &c); /* 41 ticks are just over 1 us */
    EQ(c.msec, 250), EQ(c.usec, 1);
}

static void scale(void) {
    EQ(xd_scale(268111856, 40500000, 268111856), 40500000);
    /* ten years of the 3DS's tick counter: no overflow, exact to one tick */
    EQ(xd_scale(268111856ull * 315360000ull, 40500000, 268111856), 40500000ll * 315360000ll);
    EQ(xd_scale(268111855, 40500000, 268111856), 40499999);
}

static int s_fired[4];
static OSTime s_when[4];
static void ring(OSAlarm* a, OSContext* c) {
    (void)c;
    CHECK(xd_in_irq());
    s_when[a->tag] = xd_host_ticks();
    s_fired[a->tag]++;
}
static void alarms(void) {
    xd_sched_init(), xd_time_init();
    OSAlarm a[3];
    for (int i = 0; i < 3; i++) OSCreateAlarm(&a[i]), a[i].tag = (u32)i;
    OSTime t0 = xd_host_ticks();
    OSSetAlarm(&a[0], 30000, ring);
    OSSetAlarm(&a[1], 10000, ring);
    OSSetPeriodicAlarm(&a[2], OSGetTime() + 5000, 5000, ring);
    int l = OSDisableInterrupts();
    vh_advance(12000);
    EQ(s_fired[1], 0); /* interrupts are off */
    OSRestoreInterrupts(l);
    EQ(s_fired[1], 1), EQ(s_fired[0], 0), EQ(s_fired[2], 1); /* one tick missed, dropped */
    while (xd_host_ticks() < t0 + 52000) OSGetTime();
    EQ(s_fired[0], 1), EQ(s_fired[1], 1);
    CHECK(s_fired[2] >= 8 && s_fired[2] <= 10);
    CHECK(s_when[0] - t0 >= 30000 && s_when[0] - t0 < 30400);
    OSCancelAlarm(&a[2]);
    int n = s_fired[2];
    vh_advance(100000);
    OSGetTime();
    EQ(s_fired[2], n);
}

static u32 s_pre[8];
static int s_pre_n, s_post_n, s_present_n, s_black_n, s_last_black;
static void* s_fb;
static void pre(u32 n) { s_pre[s_pre_n++ & 7] = n; }
static void post(u32 n) { (void)n, s_post_n++; }
static void present(void* fb) { s_fb = fb, s_present_n++; }
static void black(int b) { s_black_n++, s_last_black = b; }
static void retraces(void) {
    xd_sched_init(), xd_time_init();
    xd_video_present = present, xd_video_black = black;
    VIInit();
    VISetPreRetraceCallback(pre);
    CHECK(VISetPostRetraceCallback(post) == 0);
    int fb[2];
    VISetNextFrameBuffer(&fb[0]);
    VISetBlack(FALSE);
    VIWaitForRetrace();
    EQ(s_present_n, 0); /* not flushed yet */
    VIFlush();
    EQ(s_present_n, 0);
    VIWaitForRetrace();
    EQ(s_present_n, 1), CHECK(s_fb == &fb[0]), EQ(s_black_n, 1), EQ(s_last_black, 0);
    CHECK(VIGetCurrentFrameBuffer() == &fb[0]);
    u32 c = VIGetRetraceCount();
    OSTime t = xd_host_ticks();
    for (int i = 0; i < 60; i++) VIWaitForRetrace();
    EQ(VIGetRetraceCount() - c, 60);
    t = xd_host_ticks() - t;
    CHECK(t > 59 * FIELD_TICKS && t < 61 * FIELD_TICKS);
    /* The game was busy for four refreshes: all four are counted, in order. */
    s_pre_n = 0;
    vh_advance(4 * FIELD_TICKS);
    c = VIGetRetraceCount();
    EQ(s_pre_n, 4);
    EQ(s_pre[3], c), EQ(s_pre[0], c - 3);
}

static int s_samples;
static OSTime s_sample_at[200];
static void sample(void) { if (s_samples < 200) s_sample_at[s_samples++] = xd_host_ticks(); }
static void pad_twice_per_field(void) {
    xd_sched_init(), xd_time_init();
    VIInit();
    PADInit();
    SISetSamplingRate(11);
    PADSetSamplingCallback(sample);
    VIWaitForRetrace();
    s_samples = 0;
    for (int i = 0; i < 30; i++) VIWaitForRetrace();
    CHECK(s_samples >= 59 && s_samples <= 61);
    for (int i = 1; i < s_samples; i++) {
        OSTime gap = s_sample_at[i] - s_sample_at[i - 1];
        CHECK(gap > FIELD_TICKS * 4 / 10 && gap < FIELD_TICKS * 6 / 10);
    }
}

static void pad_values(void) {
    PADStatus p[4];
    PADInit();
    vh_buttons = (xd_buttons){XD_KEY_A | XD_KEY_START | XD_KEY_ZL, 0, 156, -156, 0};
    EQ(PADRead(p), 0);
    EQ(p[0].button, PAD_BUTTON_A | PAD_BUTTON_START | PAD_TRIGGER_L);
    EQ(p[0].triggerLeft, 255), EQ(p[0].triggerRight, 0);
    EQ(p[0].stickX, 0), EQ(p[0].stickY, 88), EQ(p[0].substickX, -76), EQ(p[0].substickY, 0);
    EQ(p[0].err, PAD_ERR_NONE);
    for (int i = 1; i < 4; i++) EQ(p[i].err, PAD_ERR_NO_CONTROLLER);
    /* every button, alone and with nothing else set */
    static const u16 want[14] = {PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y, PAD_BUTTON_START,
                                 PAD_TRIGGER_Z, PAD_TRIGGER_L, PAD_TRIGGER_R, PAD_TRIGGER_L, PAD_TRIGGER_R,
                                 PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT};
    for (int i = 0; i < 14; i++) {
        vh_buttons = (xd_buttons){1u << i, 0, 0, 0, 0};
        PADRead(p);
        EQ(p[0].button, want[i]);
    }
    /* sticks: centre is quiet, tilt grows steadily, direction stays, range holds */
    for (int x = -160; x <= 160; x += 5) {
        int last = -1;
        for (int k = 0; k <= 10; k++) {
            vh_buttons = (xd_buttons){0, (int16_t)(x * k / 10), (int16_t)(96 * k / 10), 0, 0};
            PADRead(p);
            int len = p[0].stickX * p[0].stickX + p[0].stickY * p[0].stickY;
            CHECK(len <= 88 * 88);
            CHECK(len >= last - 200); /* rounding of single steps */
            last = len;
            CHECK(p[0].stickX * x >= 0 && p[0].stickY >= 0);
        }
    }
    u8 v;
    u16 b = 0;
    xd_pad_trigger(169, 170, PAD_TRIGGER_R, &v, &b);
    EQ(v, 169), EQ(b, 0); /* a half-pressed trigger: value, no click */
    xd_pad_trigger(170, 170, PAD_TRIGGER_R, &v, &b);
    EQ(b, PAD_TRIGGER_R);
    EQ(SIProbe(0), SI_GC_CONTROLLER);
}

/* The console's rounding: always down, and exact where a tick count is. */
static void unit_macros(void) {
    EQ(OSMicrosecondsToTicks(1u), 40), EQ(OSMicrosecondsToTicks(2u), 81), EQ(OSMicrosecondsToTicks(16667ll), 675013);
    EQ(OSTicksToMicroseconds(40u), 0), EQ(OSTicksToMicroseconds(41u), 1), EQ(OSTicksToMicroseconds(675675ll), 16683);
    EQ(OSMillisecondsToTicks(7u), 283500), EQ(OSTicksToMilliseconds(283499u), 6), EQ(OSTicksToMilliseconds(283500u), 7);
    EQ(OSSecondsToTicks(3ll), 121500000), EQ(OSTicksToSeconds(121499999u), 2);
}
int stricmp(const char* a, const char* b);
static void names_without_case(void) {
    EQ(stricmp("GSfsys.TOC", "gsFSYS.toc"), 0), EQ(stricmp("", ""), 0);
    CHECK(stricmp("a", "B") < 0), CHECK(stricmp("b", "A") > 0), CHECK(stricmp("ab", "A") > 0), CHECK(stricmp("", "z") < 0);
    CHECK(stricmp("[", "{") != 0), CHECK(stricmp("@", "`") != 0), CHECK(stricmp("\xC4", "\xE4") < 0);
}

/* The look at an address before the game jumps to it */
void* xd_callback(void* function, const char* what);
static void callback_good(void) {
    for (int i = 0; i < 3; i++) CHECK(xd_callback((void*)(uintptr_t)unit_macros, "test") == (void*)(uintptr_t)unit_macros);
}
static void callback_overwritten_stops(void) {
    expect_stop("The game's test is not a function: its address is FFFFFFFF");
    xd_callback((void*)(uintptr_t)0xFFFFFFFFu, "test");
}
static void callback_unset_stops(void) {
    expect_stop("The game's test is not a function: its address is 00000000");
    xd_callback(NULL, "test");
}
static void callback_data_stops(void) {
    static int data;
    expect_stop("The game's test is not a function");
    xd_callback(&data, "test");
}

const Test t_time[] = {{"callback_good", callback_good}, {"callback_overwritten_stops", callback_overwritten_stops},
                       {"callback_unset_stops", callback_unset_stops}, {"callback_data_stops", callback_data_stops},
                       {"time_unit_macros", unit_macros}, {"names_without_case", names_without_case},
                       {"calendar", calendar}, {"tick_conversion", scale}, {"alarms", alarms}, {"retraces", retraces},
                       {"pad_sampled_twice_per_field", pad_twice_per_field}, {"pad_values", pad_values}, TEST_LIST_END};
