/* What log.txt says about how far the game got, and a check before it calls a
 * function whose address it keeps in a table.
 *
 * tools/fix_startup.py puts the calls into a copy of the game's files. */
#include "../pad/xd_pad.h"
#include "xd_internal.h"
#include <stdio.h>
#include <string.h>
#include <xd_compat.h>

#define FILE_LINES 400 /* the log is for finding out how a start went, not for a whole game */
#define NOTE_LINES 400 /* of one kind */
#define TIME_LINES 120
#define TIME_STEP 10 /* seconds */

static void line(const char* kind, const char* text, const char* more) {
    u32 ms = (u32)(xd_host_ticks() / (XD_TICKS_PER_SEC / 1000));
    OSReport("%s: %u.%03u s, %s%s\n", kind, ms / 1000, ms % 1000, text, more);
}

void xd_stage(const char* name) { line("start", name, ""); }
void xd_progress_line(const char* kind, const char* text) { line(kind, text, ""); }

/* ---- what the game does ---- */

static struct { const char* kind; int lines; char last[48]; } kinds[20];

static void note(const char* kind, const char* text) {
    xd_presses_line(kind, text);
    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) {
        if (!kinds[i].kind) kinds[i].kind = kind;
        if (strcmp(kinds[i].kind, kind)) continue;
        if (kinds[i].lines > NOTE_LINES || !strncmp(kinds[i].last, text, sizeof kinds[i].last - 1)) return;
        strncpy(kinds[i].last, text, sizeof kinds[i].last - 1);
        line(kind, kinds[i].lines++ < NOTE_LINES ? text : "no more lines of this kind", "");
        return;
    }
}

void xd_note(const char* kind, const char* format, ...) {
    char text[96];
    va_list values;
    va_start(values, format);
    vsnprintf(text, sizeof text, format, values);
    va_end(values);
    note(kind, text);
}

/* The makers' own log. The finished game throws these lines away, so nobody noticed that some
 * ask for values the call doesn't give. A text is only taken where one can be read. */
void xd_game_says(const char* format, va_list values) {
    char text[160];
    size_t n = 0;
    for (const char* f = format; *f && n < sizeof text - 1; f++) {
        if (*f == '\n' || *f == '\r') continue;
        if (*f != '%') { text[n++] = *f; continue; }
        char one[8] = "%";
        size_t k = 1;
        while (f[1] && strchr("-+ #0123456789.lh", f[1]) && k < 5) one[k++] = *++f;
        if (!*++f) break;
        one[k] = *f;
        size_t room = sizeof text - n;
        int put = 0;
        if (strchr("diuxXc", *f)) {
            put = snprintf(text + n, room, one, va_arg(values, int));
        } else if (strchr("feg", *f)) {
            put = snprintf(text + n, room, one, va_arg(values, double));
        } else if (*f == 's') {
            const char* from = va_arg(values, const char*);
            size_t most = xd_host_readable(from, 64), length = 0;
            while (length < most && from[length]) length++;
            put = snprintf(text + n, room, "%.*s", (int)length, length ? from : "");
        } else {
            text[n++] = *f;
        }
        if (put > 0) n += (size_t)put < room ? (size_t)put : room - 1;
    }
    text[n] = 0;
    if (n) note("game", text);
}

static u32 s_room, s_room_new;
static int s_walks;
void xd_room(unsigned id, int kind, unsigned package) {
    static const char* const sorts[] = {"", "a place to walk in", "a battle", "", "", "a menu", "a menu"};
    if (package) {
        /* what was said in the last room is worth saying again in this one */
        for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) kinds[i].last[0] = 0;
        xd_note("room", "%u (%X), %s, package %u", id, id, kind > 0 && kind < 7 ? sorts[kind] : "", package);
        s_room = id;
        s_walks = 0;
    } else {
        xd_note("room", "%u (%X) is ready", id, id);
        s_room_new = 1;
    }
}

/* Called all the time while the player can walk. A line when that begins, and one for every 20
 * or so of the way; a person in the game is about 15 high. */
void xd_hero(float x, float z) {
    static float from_x, from_z;
    if (s_walks) {
        const float dx = x - from_x, dz = z - from_z;
        if (dx * dx + dz * dz < 400) return;
    }
    xd_note("hero", s_walks ? "has come to %d, %d" : "can walk, and stands at %d, %d", (int)x, (int)z);
    s_walks = 1, from_x = x, from_z = z;
}

void xd_progress_picture(unsigned models) {
    if (!s_room_new || !models) return;
    s_room_new = 0;
    xd_note("room", "%u (%X), first picture with models in it: %u batches of triangles", (unsigned)s_room, (unsigned)s_room, models);
}

void xd_progress_file(const char* path, int found) {
    static char last[48]; /* the game asks for a missing file again and again */
    static int lines;
    if (!strncmp(last, path, sizeof last - 1)) return;
    strncpy(last, path, sizeof last - 1);
    if (lines++ < FILE_LINES) line("disc", path, found ? "" : " is not there");
}

/* ---- where the time goes ---- */

static int64_t s_spent[XD_TIME_PARTS], s_part_from;
static int s_part;
int xd_time_in(int part) {
    const int64_t now = xd_host_ticks();
    const int before = s_part;
    s_spent[before] += now - s_part_from;
    s_part_from = now, s_part = part;
    return before;
}

__attribute__((weak)) unsigned xd_sound_time(void);
static void speed(u32 pictures) {
    static u32 last;
    const u32 n = pictures - last;
    char text[320];
    size_t at = 0;
    last = pictures;
    xd_time_in(s_part); /* up to now */
    if (n) {
        static const char* const names[] = {"game", "drawing", "textures", "movie", "waiting for the graphics chip", "free"};
        u32 each[XD_TIME_PARTS], all = 0; /* hundredths of a millisecond a picture */
        for (int i = 0; i < XD_TIME_PARTS; i++) all += each[i] = (u32)(s_spent[i] / n / (XD_TICKS_PER_SEC / 100000));
        at = (size_t)snprintf(text, sizeof text, "%u.%02u ms a picture:", all / 100, all % 100);
        for (int i = 0; i < XD_TIME_PARTS; i++)
            at += (size_t)snprintf(text + at, sizeof text - at, "%s %s %u.%02u", i ? "," : "", names[i], each[i] / 100, each[i] % 100);
        if (xd_sound_time) {
            const u32 sound = xd_sound_time() / n;
            at += (size_t)snprintf(text + at, sizeof text - at, "; sound, beside it, %u.%02u", sound / 100, sound % 100);
        }
        if (xd_chip_asked) {
            xd_chip_work w;
            xd_chip_asked(&w);
            at += (size_t)snprintf(text + at, sizeof text - at, "; %u draws a picture, at most %u KB of commands in %u lists", w.draws / n, w.kilobytes, w.lists);
            if (w.waits) snprintf(text + at, sizeof text - at, ", %u waits within a picture", w.waits);
        }
        line("speed", text, "");
    }
    memset(s_spent, 0, sizeof s_spent);
}

void xd_progress_refresh(int picture) {
    static u32 refreshes, pictures, times;
    refreshes++;
    if (picture && pictures++ == 0) line("start", "the first picture is shown", "");
    if (times >= TIME_LINES || xd_host_ticks() < (int64_t)(times + 1) * TIME_STEP * XD_TICKS_PER_SEC) return;
    times = (u32)(xd_host_ticks() / ((int64_t)TIME_STEP * XD_TICKS_PER_SEC));
    OSReport("time: %u s, %u refreshes, %u pictures\n", times * TIME_STEP, refreshes, pictures);
    speed(pictures);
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
