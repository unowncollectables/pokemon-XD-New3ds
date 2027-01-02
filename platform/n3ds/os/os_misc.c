/* Text output, stopping, console settings, reset. */
#include "../pad/xd_pad.h"
#include "xd_internal.h"
#include <stdio.h>
#include <string.h>

/* The game's own view of its scripts: how many run, where each is. */
__attribute__((weak)) u32 tigaDebugState(char* out, u32 size);

void xd_fatal(const char* fmt, ...) {
    char text[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    xd_progress_line("stop", text);
    static int again;
    if (!again++ && tigaDebugState) {
        char where[300];
        tigaDebugState(where, sizeof where);
        xd_progress_line("stop", where);
    }
    xd_host_fatal(text);
}

void OSVReport(const char* msg, va_list list) {
    char text[512];
    vsnprintf(text, sizeof text, msg, list);
    xd_host_log(text);
}

void OSReport(const char* msg, ...) {
    va_list args;
    va_start(args, msg);
    OSVReport(msg, args);
    va_end(args);
}

/* Weak: the game brings its own, which prints the same and halts. */
__attribute__((weak)) void OSPanic(const char* file, int line, const char* msg, ...) {
    char text[384];
    va_list args;
    va_start(args, msg);
    vsnprintf(text, sizeof text, msg, args);
    va_end(args);
    xd_fatal("%s\nin %s line %d", text, file, line);
}

/* Kept and given back, never called: a crash on the 3DS goes to the system's
 * own exception screen, not to the game's register dump. */
static OSErrorHandler s_errors[17];
OSErrorHandler OSSetErrorHandler(OSError error, OSErrorHandler handler) {
    if (error >= 17) return NULL;
    OSErrorHandler old = s_errors[error];
    s_errors[error] = handler;
    return old;
}

/* Which float exceptions the game would like unmasked. The game's halt code
 * writes it; the ARM11's VFP runs with all of them masked, as retail XD does. */
s32 __OSFpscrEnableBits = 0;

/* ---- console settings --------------------------------------------------- */

/* The GameCube keeps these in battery-backed memory shared by all games. Here
 * they are the port's own small file next to the memory card. */
typedef struct Settings {
    char magic[4];
    u8 sound; /* 1 = stereo */
    u8 progressive;
    u8 zero[10];
} Settings;
static Settings s_settings = {{'X', 'D', 'S', '1'}, 1, 0, {0}};
static char s_settings_path[256];

void xd_settings_init(const char* save_dir) {
    int n = snprintf(s_settings_path, sizeof s_settings_path, "%s/console.bin", save_dir);
    if (n < 0 || n >= (int)sizeof s_settings_path) xd_fatal("The save folder's name is too long");
    xd_file* f = xd_host_open(s_settings_path, 0, 0);
    if (!f) return; /* first start */
    Settings in;
    if (xd_host_read(f, 0, &in, sizeof in) == (int32_t)sizeof in && !memcmp(in.magic, s_settings.magic, 4))
        s_settings = in;
    else
        xd_host_log("console.bin is damaged; using stereo sound\n");
    xd_host_close(f);
}

static void save_settings(void) {
    xd_file* f = xd_host_open(s_settings_path, 1, 1);
    if (!f || xd_host_write(f, 0, &s_settings, sizeof s_settings) != (int32_t)sizeof s_settings || xd_host_flush(f))
        xd_host_log("console.bin could not be saved\n");
    if (f) xd_host_close(f);
}

u32 OSGetSoundMode(void) { return s_settings.sound; }
void OSSetSoundMode(u32 mode) {
    if (s_settings.sound == (mode & 1)) return;
    s_settings.sound = mode & 1;
    save_settings();
}
u32 OSGetProgressiveMode(void) { return s_settings.progressive; }
void OSSetProgressiveMode(u32 on) {
    if (s_settings.progressive == (on & 1)) return;
    s_settings.progressive = on & 1;
    save_settings();
}

/* ---- reset -------------------------------------------------------------- */

/* The 3DS has no reset button. The game's own button combination still works;
 * it goes through OSResetSystem. */
BOOL OSGetResetButtonState(void) { return FALSE; }

/* A restart leaves its code for the next start; the top bit says the console
 * was reset rather than switched on. XD skips its boot questions then. */
u32 OSGetResetCode(void) { return xd_host_reset_code(); }

void OSResetSystem(int reset, u32 resetCode, BOOL forceMenu) {
    (void)reset;
    if (forceMenu) xd_host_exit(0, 0); /* back to the console menu */
    xd_host_exit(1, 0x80000000u | resetCode);
}

s32 DBIsDebuggerPresent(void) { return 0; }

/* ---- notes the decomp's portable code makes ----------------------------- */

/* The game passes both its size for a structure on this machine and the
 * GameCube's. We want this machine's. */
u32 gc_size_note(u32 here, u32 gamecube) {
    (void)gamecube;
    return here;
}
void gc_pconly_note(void) {}

/* ---- start --------------------------------------------------------------- */

void xd_system_init(const xd_config* config) {
    xd_sched_init();
    xd_time_init();
    xd_mem_init(config->arena_bytes);
    xd_settings_init(config->save_dir);
    xd_disc_init(config->game_dir, config->game_image);
    memcpy(xd_gc_ptr(0x80000000u), xd_disc_id(), 32);
    xd_dol_init();
    xd_card_init(config->save_dir);
    if (config->presses) xd_presses_read(config->presses);
}
