/* What log.txt says about how far the game got, and a check before it calls a
 * function whose address it keeps in a table.
 *
 * tools/fix_startup.py puts the calls into a copy of the game's files. */
#include "xd_internal.h"
#include <string.h>
#include <xd_compat.h>

#define FILE_LINES 400 /* the log is for finding out how a start went, not for a whole game */
#define TIME_LINES 60
#define TIME_STEP 10 /* seconds */

static void line(const char* kind, const char* text, const char* more) {
    u32 ms = (u32)(xd_host_ticks() / (XD_TICKS_PER_SEC / 1000));
    OSReport("%s: %u.%03u s, %s%s\n", kind, ms / 1000, ms % 1000, text, more);
}

void xd_stage(const char* name) { line("start", name, ""); }
void xd_progress_line(const char* kind, const char* text) { line(kind, text, ""); }

void xd_progress_file(const char* path, int found) {
    static char last[48]; /* the game asks for a missing file again and again */
    static int lines;
    if (!strncmp(last, path, sizeof last - 1)) return;
    strncpy(last, path, sizeof last - 1);
    if (lines++ < FILE_LINES) line("disc", path, found ? "" : " is not there");
}

void xd_progress_refresh(int picture) {
    static u32 refreshes, pictures, times;
    refreshes++;
    if (picture && pictures++ == 0) line("start", "the first picture is shown", "");
    if (times >= TIME_LINES || xd_host_ticks() < (int64_t)(times + 1) * TIME_STEP * XD_TICKS_PER_SEC) return;
    times = (u32)(xd_host_ticks() / ((int64_t)TIME_STEP * XD_TICKS_PER_SEC));
    OSReport("time: %u s, %u refreshes, %u pictures\n", times * TIME_STEP, refreshes, pictures);
}

/* Asking the system costs some time, so the addresses found good are kept. */
void* xd_callback(void* function, const char* what) {
    static void* good[64];
    static int can_tell; /* 1: yes, 2: no */
    if (!can_tell) {
        can_tell = xd_host_is_code((const void*)(uintptr_t)xd_stage) ? 1 : 2;
        if (can_tell == 2) OSReport("start: the system doesn't say what is a function, so that isn't checked\n");
    }
    u32 at = ((u32)(uintptr_t)function >> 2) & 63;
    if (function && good[at] == function) return function;
    if (!function || (can_tell == 1 && !xd_host_is_code(function)))
        xd_fatal("The game's %s is not a function: its address is %08X. Something has overwritten it, or it was never set",
                 what, (unsigned)(uintptr_t)function);
    return good[at] = function;
}
