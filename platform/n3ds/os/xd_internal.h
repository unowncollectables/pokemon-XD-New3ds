/* Shared inside the system layer only. */
#ifndef XD_INTERNAL_H
#define XD_INTERNAL_H
#include <dolphin/os.h>
#include <xd_host.h>
#include <xd_system.h>
#include "../compat/xd_bytes.h"
#ifdef __cplusplus
extern "C" {
#endif

/* xd_ctx.S: put the callee-saved registers on the stack, store the stack
 * pointer in *save, take `load` as the new one, restore from it. */
void xd_ctx_swap(void** save, void* load);
/* Lay out a new stack so that the first swap to it calls entry(). */
void* xd_ctx_make(void* stack, size_t size, void (*entry)(void));
/* Run work on the stack that ends at top, and come back. */
void xd_ctx_call(void* top, void (*work)(void));

/* A stack with a guard pattern at its low end. */
void* xd_stack_new(size_t size);
void xd_stack_free(void* stack);
void xd_stack_check(const void* stack, const char* what);

void xd_sched_init(void);
void xd_mem_init(uint32_t arena_bytes);
void xd_time_init(void);
void xd_settings_init(const char* save_dir);
void xd_card_init(const char* save_dir);
void xd_disc_init(const char* dir, const char* image);
void xd_dol_init(void);

/* Kernel threads other than the game's must not enter the scheduler. */
void xd_sleep_until_event(void);

/* Work that is due at a time rather than posted. Each returns the next time it
 * wants to run, or INT64_MAX. */
int64_t xd_alarm_due(void);
void xd_alarm_run(int64_t now);
/* Handle one screen refresh if one is waiting; 0 when there was none. */
int xd_vi_run(void);
/* The controller samples that go with a refresh and halfway to the next. */
void xd_pad_retrace(int64_t now);
int64_t xd_pad_due(void);
void xd_pad_run(int64_t now);

/* Lines in the log, with the time: anything, a file the game asked for, and every refresh of the screen. */
void xd_progress_line(const char* kind, const char* text);
void xd_progress_file(const char* path, int found);
void xd_progress_refresh(int picture); /* nonzero: with a new picture of the game */

/* Entries in the file table of the player's disc. */
s32 xd_disc_find(const char* path);
int xd_disc_entry(s32 entry, u32* start, u32* length); /* 0 when it is not a file */
/* Storage thread. Fills what lies past the end of the file with zeros. */
int xd_disc_read(s32 entry, u32 offset, void* dst, u32 size);
/* sys/ files: 0 = main.dol */
int32_t xd_disc_read_dol(u32 offset, void* dst, u32 size);
const u8* xd_disc_id(void); /* 32 bytes */

/* Generated table: names in main.dol the game asks for. */
typedef struct xd_dol_symbol {
    const char* name;
    u32 address;
    u32 size;
} xd_dol_symbol;
extern const xd_dol_symbol xd_dol_symbols[];
extern const u32 xd_dol_symbol_count;
/* Generated too: what the scripts and modules may point at, by address. */
typedef struct xd_dol_entry {
    u32 address;
    u32 size; /* 0 for a function */
    void* ours;
} xd_dol_entry;
extern const xd_dol_entry xd_dol_map[];
extern const u32 xd_dol_map_count;
void* xd_dol_map_find(u32 gc_address);
void* xd_main_program(u32 gc_address, int is_store);
void xd_dol_allow_any(void);
void xd_sha1(const u8* data, u32 size, u8 out[20]);

#ifdef __cplusplus
}
#endif
#endif
