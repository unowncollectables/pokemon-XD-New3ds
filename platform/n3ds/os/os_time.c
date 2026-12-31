/* Clock, calendar, alarms. */
#include "xd_internal.h"

/* Split first: value * to would overflow after minutes of uptime. */
long long xd_scale(unsigned long long value, u32 to, u32 from) {
    return (long long)(value / from * to + value % from * to / from);
}

static OSTime s_date; /* console clock when the program started */

void xd_time_init(void) { s_date = xd_host_start_date(); }

/* Counts from 2000-01-01 like the console's clock, but never jumps when the
 * 3DS clock is changed while the game runs. */
OSTime OSGetTime(void) {
    xd_irq_poll();
    return s_date + xd_host_ticks();
}
OSTick OSGetTick(void) {
    xd_irq_poll();
    return (OSTick)(s_date + xd_host_ticks());
}

/* ---- calendar ---------------------------------------------------------- */

#define DAY_SECONDS 86400

static int leap_days(int year) { return year / 4 - year / 100 + year / 400; } /* up to and including `year` */
static int is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int days_before_year(int y) { return y * 365 + (y > 0 ? leap_days(y - 1) + 1 : 0); }
static const u16 k_month[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};

static int days_before_month(int year, int mon) { return k_month[mon] + (mon > 1 && is_leap(year)); }

void OSTicksToCalendarTime(OSTime ticks, OSCalendarTime* td) {
    s64 secs = ticks / XD_TICKS_PER_SEC, rest = ticks % XD_TICKS_PER_SEC;
    if (rest < 0) rest += XD_TICKS_PER_SEC, secs--;
    s64 us = rest * 2 / 81; /* 40.5 ticks each */
    td->msec = (int)(us / 1000);
    td->usec = (int)(us % 1000);

    s64 days = secs / DAY_SECONDS;
    int sec = (int)(secs % DAY_SECONDS);
    if (sec < 0) sec += DAY_SECONDS, days--;
    td->sec = sec % 60;
    td->min = sec / 60 % 60;
    td->hour = sec / 3600;

    /* Count in years from 0 so that dates before 2000 work too. */
    int d = (int)days + days_before_year(2000);
    td->wday = (d + 6) % 7; /* 2000-01-01 was a Saturday */
    int year = d / 366;
    while (days_before_year(year + 1) <= d) year++;
    td->year = year;
    d -= days_before_year(year);
    td->yday = d;
    int mon = 11;
    while (days_before_month(year, mon) > d) mon--;
    td->mon = mon;
    td->mday = d - days_before_month(year, mon) + 1;
}

OSTime OSCalendarTimeToTicks(OSCalendarTime* td) {
    int mon = td->mon % 12, year = td->year + td->mon / 12;
    if (mon < 0) mon += 12, year--;
    s64 days = (s64)days_before_year(year) - days_before_year(2000) + days_before_month(year, mon) + td->mday - 1;
    s64 secs = days * DAY_SECONDS + (s64)td->hour * 3600 + td->min * 60 + td->sec;
    s64 us = (s64)td->msec * 1000 + td->usec;
    return secs * XD_TICKS_PER_SEC + us * 81 / 2;
}

/* ---- alarms ------------------------------------------------------------ */

static OSAlarm* s_alarms; /* soonest first */

int64_t xd_alarm_due(void) { return s_alarms ? s_alarms->fire - s_date : INT64_MAX; }

static void unlink_alarm(OSAlarm* a) {
    for (OSAlarm** p = &s_alarms; *p; p = &(*p)->next)
        if (*p == a) {
            *p = a->next;
            break;
        }
    a->next = NULL;
    a->armed = 0;
}

static void link_alarm(OSAlarm* a) {
    OSAlarm** p = &s_alarms;
    while (*p && (*p)->fire <= a->fire) p = &(*p)->next;
    a->next = *p;
    *p = a;
    a->armed = 1;
}

void xd_alarm_run(int64_t now) {
    while (s_alarms && s_alarms->fire - s_date <= now) {
        OSAlarm* a = s_alarms;
        OSAlarmHandler handler = a->handler;
        unlink_alarm(a);
        if (a->period > 0) {
            /* The next multiple of the period after now; missed ones are dropped. */
            a->fire = a->start + ((now + s_date - a->start) / a->period + 1) * a->period;
            link_alarm(a);
        }
        if (handler) handler(a, NULL);
    }
}

void OSCreateAlarm(OSAlarm* a) {
    a->handler = NULL;
    a->next = NULL;
    a->tag = 0;
    a->armed = 0;
    a->period = 0;
}

static void arm(OSAlarm* a, OSTime fire, OSTime start, OSTime period, OSAlarmHandler handler) {
    BOOL level = OSDisableInterrupts();
    unlink_alarm(a);
    a->handler = handler;
    a->fire = fire;
    a->start = start;
    a->period = period;
    link_alarm(a);
    OSRestoreInterrupts(level);
}

void OSSetAbsAlarm(OSAlarm* a, OSTime time, OSAlarmHandler handler) { arm(a, time, 0, 0, handler); }
void OSSetAlarm(OSAlarm* a, OSTime tick, OSAlarmHandler handler) {
    arm(a, s_date + xd_host_ticks() + tick, 0, 0, handler);
}
void OSSetPeriodicAlarm(OSAlarm* a, OSTime start, OSTime period, OSAlarmHandler handler) {
    OSTime now = s_date + xd_host_ticks();
    if (period <= 0) xd_fatal("OSSetPeriodicAlarm with a period of zero");
    arm(a, start > now ? start : start + ((now - start) / period + 1) * period, start, period, handler);
}
void OSCancelAlarm(OSAlarm* a) {
    BOOL level = OSDisableInterrupts();
    unlink_alarm(a);
    OSRestoreInterrupts(level);
}
