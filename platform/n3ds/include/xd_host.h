/* What the portable system layer needs from the machine it runs on.
 *
 * os/ctr/ implements this with libctru. tests/ has two others, for a 64-bit PC
 * with pthreads and for a bare 32-bit process. Only plain C types here, so the
 * libctru side can include it next to <3ds.h>. */
#ifndef XD_HOST_H
#define XD_HOST_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* GameCube time base: 40.5 MHz. */
#define XD_TICKS_PER_SEC 40500000

/* Ticks since the program started. Must not go backwards. */
int64_t xd_host_ticks(void);
/* The local date and time at program start, in ticks since 2000-01-01 00:00. */
int64_t xd_host_start_date(void);

/* How many screen refreshes have passed since the start. */
uint32_t xd_host_vblanks(void);

/* Set while something may be waiting for xd_irq_poll. Read on every poll, so it
 * is a plain flag. The host sets it at each refresh, xd_irq_post sets it too. */
extern volatile uint32_t xd_irq_flag;

/* Block the calling kernel thread until xd_host_wake is called, a refresh
 * happens, or the time `until` is reached (INT64_MAX: no limit). May return
 * early. Must return at once if xd_irq_flag is already set. */
void xd_host_wait(int64_t until);
/* Callable from any kernel thread. */
void xd_host_wake(void);

/* One short lock shared by all users, for list handling only. */
void xd_host_lock(void);
void xd_host_unlock(void);

/* A background kernel thread for slow storage work. Jobs run one after another
 * in the order given. */
typedef struct xd_job {
    struct xd_job* next;
    void (*run)(struct xd_job* job);
    void* user;
} xd_job;
void xd_host_submit(xd_job* job);

/* Memory. LINEAR is memory the GPU can read; its top address nibble is never 0. */
enum { XD_MEM_NORMAL, XD_MEM_LINEAR };
void* xd_host_alloc(size_t size, size_t align, int kind); /* zeroed; NULL when full */
void xd_host_free(void* p, int kind);

/* Files. Offsets are absolute. Reads and writes return the bytes moved or -1. */
typedef struct xd_file xd_file;
xd_file* xd_host_open(const char* path, int write, int create);
void xd_host_close(xd_file* f);
int64_t xd_host_size(xd_file* f);
int32_t xd_host_read(xd_file* f, int64_t offset, void* dst, uint32_t size);
int32_t xd_host_write(xd_file* f, int64_t offset, const void* src, uint32_t size);
int xd_host_flush(xd_file* f); /* 0 when the data is on the card */

/* Buttons and sticks as the machine reports them; see pad/pad.c. */
typedef struct xd_buttons {
    uint32_t held; /* XD_KEY_* */
    int16_t lx, ly; /* circle pad, up and right positive */
    int16_t cx, cy; /* C stick */
} xd_buttons;
enum {
    XD_KEY_A = 1 << 0, XD_KEY_B = 1 << 1, XD_KEY_X = 1 << 2, XD_KEY_Y = 1 << 3,
    XD_KEY_START = 1 << 4, XD_KEY_SELECT = 1 << 5, XD_KEY_L = 1 << 6, XD_KEY_R = 1 << 7,
    XD_KEY_ZL = 1 << 8, XD_KEY_ZR = 1 << 9, XD_KEY_UP = 1 << 10, XD_KEY_DOWN = 1 << 11,
    XD_KEY_LEFT = 1 << 12, XD_KEY_RIGHT = 1 << 13
};
void xd_host_buttons(xd_buttons* out);

/* Nonzero when the processor may run what is at this address. */
int xd_host_is_code(const void* p);
/* How many bytes from this address on can be read: 0, or up to most. */
size_t xd_host_readable(const void* p, size_t most);

/* Text for the log. */
void xd_host_log(const char* text);
/* Show the message where the player can read it, then stop. Never returns. */
void xd_host_fatal(const char* text) __attribute__((noreturn));
/* Leave the program. restart != 0: start it again and hand `code` to it. */
void xd_host_exit(int restart, uint32_t code) __attribute__((noreturn));
/* The code the previous run left with xd_host_exit(1, code), else 0. */
uint32_t xd_host_reset_code(void);

#ifdef __cplusplus
}
#endif
#endif
