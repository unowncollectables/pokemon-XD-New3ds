/* Program entry on the 3DS. It runs in the emulator Azahar; never on a console.
 *
 * The game's main() is compiled as xd_game_main (-Dmain=xd_game_main for
 * game/main.cpp only). The graphics and sound parts set themselves up when the
 * game calls GXInit and sndInit. Movies need two helpers before the first one,
 * and those start here; their drawing is set up by the graphics part, with
 * xd_movie_use_gpu. */
#include "xd_ctr.h"
#include "../../movie/xd_movie.h"
#include "../../movie/xd_movie_screen.h"
#include <3ds.h>
#include <xd_system.h>

/* The game's main thread runs on this one's stack. */
u32 __stacksize__ = 0x40000;
/* Ordinary memory: 8 MB window, 16 MB sound memory, stacks, tables. The rest
 * goes to LINEAR: the game's 24 MB heap and what the GPU reads. */
u32 __ctru_heap_size = 40 * 1024 * 1024;
u32 __ctru_linear_heap_size = 64 * 1024 * 1024;

void xd_game_main(int argc, char** argv);
void OSReport(const char* msg, ...); /* dolphin/os.h and 3ds.h don't go together */

#define FOLDER "/3ds/pokemon-xd"

/* The game's text and display lists need 2 and 4 byte values at odd addresses.
 * ARM11 can be set up to read those, to stop, or to return turned-round bytes.
 * This finds the last case; if the program stops right here it is the second. */
static void check_odd_addresses(void) {
    static volatile u8 b[8] __attribute__((aligned(4))) = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    u32 word, half;
    __asm__ volatile("ldr %0, [%2, #1]\n ldrh %1, [%2, #1]" : "=&r"(word), "=&r"(half) : "r"(b) : "memory");
    if (word != 0x55443322u || half != 0x3322u) xd_fatal("This console does not read odd addresses as the port needs");
}

int main(void) {
    gfxInitDefault();
    xd_ctr_start(FOLDER);
    bool new3ds = false;
    APT_CheckNew3DS(&new3ds);
    OSReport("start: %s 3DS, %u KB ordinary and %u KB linear memory, %u KB linear free\n", new3ds ? "New" : "old",
             (unsigned)(envGetHeapSize() >> 10), (unsigned)(envGetLinearHeapSize() >> 10), (unsigned)(linearSpaceFree() >> 10));
    if (!new3ds) xd_fatal("This port needs a New 3DS");
    check_odd_addresses();
    xd_config config = {.save_dir = FOLDER "/save", .presses = FOLDER "/presses.txt"};
    /* An extracted disc in .../game, or one image file beside it. */
    static const char* const images[] = {FOLDER "/game.iso", FOLDER "/game.ciso", FOLDER "/game.gcm"};
    FS_Archive sd;
    FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    config.game_dir = FOLDER "/game";
    for (int i = 0; i < 3; i++) {
        Handle h;
        if (R_FAILED(FSUSER_OpenFile(&h, sd, fsMakePath(PATH_ASCII, images[i]), FS_OPEN_READ, 0))) continue;
        FSFILE_Close(h);
        config.game_dir = NULL, config.game_image = images[i];
        break;
    }
    OSReport("start: odd addresses can be read; the disc is looked for in %s\n", config.game_image ? config.game_image : config.game_dir);
    /* Said now, because the game needs it only after its first screen. Some launchers hand the
     * same program over without a file, so only the sound's own start can tell for sure. */
    Handle firmware;
    if (R_SUCCEEDED(FSUSER_OpenFile(&firmware, sd, fsMakePath(PATH_ASCII, "/3ds/dspfirm.cdc"), FS_OPEN_READ, 0))) {
        FSFILE_Close(firmware);
        OSReport("start: the sound chip's program is there, /3ds/dspfirm.cdc\n");
    } else {
        OSReport("start: /3ds/dspfirm.cdc is not there; the sound will need it\n");
    }
    xd_system_init(&config);
    OSReport("start: the system part is ready, now the game's own main\n");
    /* Without one of them a movie still plays right, but slowly. */
    if (xd_movie_use_y2r()) OSReport("movie: no color converter, the processor does the colors\n");
    if (xd_movie_use_core2()) OSReport("movie: no thread on the extra core, the game's own does the pictures\n");
    static char* argv[] = {(char*)"xd", NULL};
    xd_game_main(1, argv);
    return 0;
}
