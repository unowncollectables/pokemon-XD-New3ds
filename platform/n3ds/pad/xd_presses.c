/* Presses from a file, for a test run with nobody at the buttons.
 *
 * Only when presses.txt lies in the port's folder; without it nothing here does anything.
 * The buttons go in where the real ones come from, and the real ones work beside them. What
 * the file can say is in docs/presses.md. */
#include "xd_pad.h"
#include "../os/xd_internal.h"
#include <stdio.h>
#include <string.h>

#define STEPS 64
#define TEXT 56
#define LINES 32 /* of the log, that a step can still ask for */
#define FILE_MOST 4096
#define TENTH (XD_TICKS_PER_SEC / 10)
#define GAP (3 * TENTH / 2)    /* nothing is held this long after a press */
#define TAP (3 * TENTH / 2)    /* how long "tap" holds, */
#define TAPS_APART (6 * TENTH) /* and from one to the next */
#define QUIET (TAPS_APART - TAP) /* a tap only starts when the game has done nothing new this long */
#define PATIENCE 180           /* seconds, if the file says nothing else */

enum { WAIT, PAUSE, HOLD, TAPPING };
typedef struct Step {
    int kind;
    xd_buttons buttons;
    int64_t time; /* how long, or how long at most */
    char line[TEXT];
    char said[TEXT]; /* the step as the file has it */
} Step;
static Step s_step[STEPS];
static int s_steps, s_at, s_begun;
static int64_t s_patience;
static int64_t s_since, s_tap;

/* ---- the log's lines ---- */

static char s_lines[LINES][TEXT];
static int64_t s_news;         /* when something happened that a press could hit by mistake */
static unsigned s_line, s_from; /* how many there were; the first a step may look at */

void xd_presses_line(const char* kind, const char* text) {
    char now[TEXT];
    if (!s_steps || !strcmp(kind, "button")) return;
    if (strcmp(kind, "game") && strcmp(kind, "script")) s_news = xd_host_ticks();
    snprintf(now, sizeof now, "%s %s", kind, text);
    if (s_line && !strcmp(s_lines[(s_line - 1) % LINES], now)) return;
    strcpy(s_lines[s_line++ % LINES], now);
}

static int came(const char* line) {
    if (s_line - s_from > LINES) s_from = s_line - LINES;
    for (; s_from != s_line; s_from++)
        if (strstr(s_lines[s_from % LINES], line)) return s_from++, 1;
    return 0;
}

/* ---- the file ---- */

static const struct { const char* name; uint32_t key; int16_t lx, ly; } s_names[] = {
    {"A", XD_KEY_A, 0, 0}, {"B", XD_KEY_B, 0, 0}, {"X", XD_KEY_X, 0, 0}, {"Y", XD_KEY_Y, 0, 0},
    {"Start", XD_KEY_START, 0, 0}, {"Select", XD_KEY_SELECT, 0, 0}, {"L", XD_KEY_L, 0, 0}, {"R", XD_KEY_R, 0, 0},
    {"ZL", XD_KEY_ZL, 0, 0}, {"ZR", XD_KEY_ZR, 0, 0}, {"Up", XD_KEY_UP, 0, 0}, {"Down", XD_KEY_DOWN, 0, 0},
    {"Left", XD_KEY_LEFT, 0, 0}, {"Right", XD_KEY_RIGHT, 0, 0},
    {"Pad-Up", 0, 0, 150}, {"Pad-Down", 0, 0, -150}, {"Pad-Left", 0, -150, 0}, {"Pad-Right", 0, 150, 0}};

/* "A" or "B+Pad-Up"; zero if one of them is unknown. */
static int buttons(const char* from, xd_buttons* out) {
    memset(out, 0, sizeof *out);
    for (;;) {
        size_t n = strcspn(from, "+"), i = 0;
        while (i < sizeof s_names / sizeof *s_names && (strlen(s_names[i].name) != n || strncmp(s_names[i].name, from, n))) i++;
        if (i == sizeof s_names / sizeof *s_names) return 0;
        out->held |= s_names[i].key;
        out->lx = (int16_t)(out->lx + s_names[i].lx), out->ly = (int16_t)(out->ly + s_names[i].ly);
        if (!from[n]) return 1;
        from += n + 1;
    }
}

/* "2" or "0.25" as time; -1 if it is something else. */
static int64_t seconds(const char* s) {
    int64_t whole = 0, part = 0, unit = 1;
    if (*s < '0' || *s > '9') return -1;
    for (; *s >= '0' && *s <= '9'; s++) whole = whole * 10 + (*s - '0');
    if (*s == '.')
        for (s++; *s >= '0' && *s <= '9' && unit < 1000; s++) part = part * 10 + (*s - '0'), unit *= 10;
    return *s || whole > 3600 ? -1 : whole * XD_TICKS_PER_SEC + part * XD_TICKS_PER_SEC / unit;
}

static char* word(char** s) {
    char* w = *s;
    *s += strcspn(w, " ");
    if (**s) *(*s)++ = 0;
    while (**s == ' ') (*s)++;
    return w;
}

/* One line of the file. What is wrong with it, or NULL. */
static const char* read_step(char* line) {
    Step* p = &s_step[s_steps];
    while (*line == ' ' || *line == '\t') line++;
    line[strcspn(line, "#\r\t")] = 0;
    for (size_t n = strlen(line); n && line[n - 1] == ' '; n--) line[n - 1] = 0;
    if (!*line) return NULL;
    if (s_steps == STEPS) return "too many lines";
    memset(p, 0, sizeof *p);
    snprintf(p->said, TEXT, "%s", line);
    const char* what = word(&line);
    p->time = s_patience;
    if (!strcmp(what, "patience")) {
        if ((s_patience = seconds(word(&line))) < 0 || *line) return "patience needs a number of seconds";
        return NULL;
    } else if (!strcmp(what, "pause")) {
        p->kind = PAUSE;
        if ((p->time = seconds(word(&line))) < 0) return "pause needs a number of seconds";
    } else if (!strcmp(what, "hold")) {
        p->kind = HOLD;
        if (!buttons(word(&line), &p->buttons)) return "an unknown button";
        if ((p->time = seconds(word(&line))) < 0) return "hold needs a button and a number of seconds";
    } else if (!strcmp(what, "wait") || !strcmp(what, "tap")) {
        p->kind = WAIT;
        if (*what == 't') {
            p->kind = TAPPING;
            if (!buttons(word(&line), &p->buttons)) return "an unknown button";
            if (strcmp(word(&line), "until")) return "tap needs a button, until, and a line of the log";
        }
        if (!*line || strlen(line) >= TEXT) return "no line of the log to wait for, or one that is too long";
        strcpy(p->line, line), *line = 0;
    } else {
        return "an unknown word";
    }
    if (*line) return "more words than belong there";
    s_steps++;
    return NULL;
}

void xd_presses_read(const char* path) {
    static char text[FILE_MOST + 1];
    char say[160];
    s_steps = s_at = s_begun = 0, s_line = s_from = 0, s_news = 0, s_tap = -TAPS_APART, s_patience = (int64_t)PATIENCE * XD_TICKS_PER_SEC;
    xd_file* f = xd_host_open(path, 0, 0);
    if (!f) return;
    int32_t n = xd_host_read(f, 0, text, sizeof text);
    xd_host_close(f);
    if (n < 0 || n > FILE_MOST) xd_fatal("%s can't be read, or is longer than %d bytes", path, FILE_MOST);
    text[n] = 0;
    int number = 1;
    for (char* line = text; line; number++) {
        char* next = strchr(line, '\n');
        if (next) *next++ = 0;
        const char* wrong = read_step(line);
        if (wrong) xd_fatal("%s, line %d: %s", path, number, wrong);
        line = next;
    }
    snprintf(say, sizeof say, "%s is there: its %d steps press buttons by themselves", path, s_steps);
    xd_progress_line("presses", say);
}

/* ---- running it ---- */

static void next_step(int64_t now) { s_at++, s_begun = 0, s_since = now; }

void xd_presses_add(xd_buttons* in) {
    const int64_t now = xd_host_ticks();
    /* A step that takes no time gives way to the next at once. */
    while (s_at < s_steps) {
        const Step* p = &s_step[s_at];
        int64_t held = now - s_since;
        if (!s_begun) {
            s_begun = 1, s_since = now, held = 0;
            s_tap = now - TAPS_APART;
            xd_progress_line("presses", p->said);
        }
        if (p->kind == WAIT || p->kind == TAPPING) {
            if (came(p->line)) { next_step(now); continue; }
            if (held >= p->time) {
                xd_progress_line("presses", "that didn't come; no more presses");
                s_at = s_steps;
                return;
            }
            if (p->kind == WAIT) return;
            if (now - s_tap >= TAPS_APART && now - s_news >= QUIET) s_tap = now;
            if (now - s_tap >= TAP) return;
        } else {
            if (held >= p->time + (p->kind == HOLD ? GAP : 0)) {
                next_step(now);
                if (s_at == s_steps) xd_progress_line("presses", "all done");
                continue;
            }
            if (p->kind == PAUSE || held >= p->time) return;
        }
        in->held |= p->buttons.held;
        if (p->buttons.lx || p->buttons.ly) in->lx = p->buttons.lx, in->ly = p->buttons.ly;
        return;
    }
}
