/* What the other parts of the port may use from the system layer.
 *
 * Plain `unsigned` rather than uint32_t: on devkitARM uint32_t is `unsigned
 * long`, which would clash with the game's u32. */
#ifndef XD_SYSTEM_H
#define XD_SYSTEM_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* ---- start-up --------------------------------------------------------- */
typedef struct xd_config {
    const char* game_dir;  /* folder with the player's extracted disc (sys/ and files/), or NULL */
    const char* game_image; /* or one .iso, .gcm or .ciso file */
    const char* save_dir;  /* folder for the memory card and settings */
    unsigned arena_bytes;  /* heap handed to the game, 0 = default (24 MB) */
} xd_config;
/* Call once, before anything from the game runs. Stops with a message the
 * player can read when the game files are missing or not the USA version. */
void xd_system_init(const xd_config* config);

/* ---- failing ---------------------------------------------------------- */
/* Stop and say why. Every missing or impossible case ends here. */
void xd_fatal(const char* fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
/* For a function that is not written yet. */
#define XD_MISSING(what) xd_fatal("%s is not written yet (%s)", __func__, what)

/* ---- interrupts ------------------------------------------------------- */
/* The game runs on one kernel thread. "Interrupts" are functions run on that
 * thread at safe points: when the game enables interrupts, waits, yields, or
 * asks for the state of something. Another kernel thread (sound, storage) that
 * wants to call into the game posts one of these. */
typedef struct xd_irq {
    struct xd_irq* next;
    void (*run)(struct xd_irq* irq);
    void* user;
    unsigned queued;
} xd_irq;
/* Any kernel thread. Posting one that is already waiting does nothing. */
void xd_irq_post(xd_irq* irq);
/* Game thread only. Run what is waiting. Call it from anything the game may
 * poll in a loop (the graphics part: draw sync, draw done, FIFO status). */
void xd_irq_poll(void);
/* Nonzero while an interrupt function is running. */
int xd_in_irq(void);
/* How much of the interrupts' own stack was ever in use, and how much there is. */
uint32_t xd_irq_stack_used(uint32_t* size);

/* ---- memory ----------------------------------------------------------- */
#define XD_WINDOW_SIZE 0x00800000u /* GameCube 0x80000000 to 0x80800000 */
#define XD_LC_SIZE 0x4000u         /* locked cache, 0xE0000000 */
/* GameCube address to the byte that stands for it. Stops on an address outside
 * the window. Used for low memory and for data loaded from main.dol. */
void* xd_gc_ptr(unsigned gc_address);
/* The reverse, or 0 if the pointer is not inside the window. */
unsigned xd_gc_address(const void* p);

/* Modules (REL files) and the battle scripts inside main.dol refer to variables
 * and functions of the original main program by address. The list made by
 * tools/gen_dol_map.py says where those live now. This adds a function that is
 * asked first, for what the list cannot name; is_store is nonzero when a pointer
 * variable is about to be filled in. Return NULL for an unknown address: linking
 * then stops with the address in the message. */
void xd_rel_set_resolver(void* (*resolve)(unsigned gc_address, int is_store));

/* The graphics part sets this, to notice when something it has converted has been
 * replaced. Called on the game's thread when the game pushes a range out of its
 * cache, which it does before the graphics chip may see it, and when a disc read
 * or a copy from sound memory is complete. */
extern void (*xd_memory_written)(const void* p, size_t bytes);

/* ---- sound memory ----------------------------------------------------- */
#define XD_ARAM_SIZE 0x01000000u
/* The 16 MB block standing in for auxiliary RAM. Offset 0 = ARAM address 0. */
uint8_t* xd_aram(void);

/* ---- video ------------------------------------------------------------ */
/* The graphics part sets this. Called at the refresh where the game's new
 * picture should appear; fb is the pointer the game gave VISetNextFrameBuffer. */
extern void (*xd_video_present)(void* fb);
/* And this one when the game blanks or unblanks the screen. */
extern void (*xd_video_black)(int black);

/* ---- time ------------------------------------------------------------- */
/* value * to / from without losing precision or overflowing. */
long long xd_scale(unsigned long long value, unsigned to, unsigned from);

#ifdef __cplusplus
}
#endif
#endif
