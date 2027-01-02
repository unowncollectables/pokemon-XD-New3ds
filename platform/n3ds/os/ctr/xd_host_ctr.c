/* xd_host.h on the 3DS, with libctru.
 *
 * It runs in the emulator Azahar, as far as the game gets there; never on a console.
 *
 * Kernel threads besides the game's:
 *   refresh  counts screen refreshes; above the game's priority, core 0
 *   storage  SD card reads and writes; core 2 of the New 3DS, else core 0 */
#include "xd_ctr.h"
#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xd_host.h>
#include <xd_system.h>

#define FIELD_TICKS_ARM11 (SYSCLOCK_ARM11 / 59.8261) /* one refresh */
#define EPOCH_2000_MS 3155673600000ull /* osGetTime counts from 1900 */

static u64 s_tick0;
static s64 s_date0;
static LightLock s_list_lock, s_job_lock, s_log_lock;
static LightEvent s_wake, s_job_event;
static u32 s_vblanks;
static xd_job *s_jobs, *s_jobs_end;
static Handle s_log;
static u64 s_log_at;
static FS_Archive s_sd;
static char s_folder[128];
static u32 s_reset_code;

/* ---- time ---------------------------------------------------------------- */

int64_t xd_host_ticks(void) { return xd_scale(svcGetSystemTick() - s_tick0, XD_TICKS_PER_SEC, SYSCLOCK_ARM11); }
int64_t xd_host_start_date(void) { return s_date0; }
uint32_t xd_host_vblanks(void) { return __atomic_load_n(&s_vblanks, __ATOMIC_ACQUIRE); }

/* ---- presses between two looks ----
 * The system writes the buttons into a ring of 8 places about 250 times a second. The game's
 * thread comes by less often, so every refresh gathers what was pressed in between. */
static u32 s_pressed;
static void gather_presses(void) {
    static u32 last = 8;
    const u32 newest = hidSharedMem[4];
    if (newest > 7) return;
    u32 keys = 0;
    for (u32 i = last > 7 ? newest : (last + 1) & 7; last != newest; i = (i + 1) & 7) {
        keys |= hidSharedMem[10 + 4 * i];
        if (i == newest) break;
    }
    last = newest;
    if (keys) __atomic_fetch_or(&s_pressed, keys, __ATOMIC_RELAXED);
}

static void refresh_thread(void* arg) {
    (void)arg;
    u64 last = svcGetSystemTick();
    for (;;) {
        /* Waiting on the event leaves the event's callback to citro3d. */
        gspWaitForEvent(GSPGPU_EVENT_VBlank0, true);
        u64 now = svcGetSystemTick();
        /* The events stop in sleep mode and while the program is in the
         * background. Time spent there is not made up for; a refresh missed
         * because this thread was late is. */
        u32 n = (u32)((double)(now - last) / FIELD_TICKS_ARM11 + 0.5);
        last = now;
        __atomic_add_fetch(&s_vblanks, n >= 1 && n <= 4 ? n : 1, __ATOMIC_RELEASE);
        gather_presses();
        xd_irq_flag = 1;
        xd_host_wake();
    }
}

void xd_host_wait(int64_t until) {
    if (xd_irq_flag) return;
    if (until == INT64_MAX) {
        LightEvent_Wait(&s_wake);
        return;
    }
    int64_t left = until - xd_host_ticks();
    if (left > 0) LightEvent_WaitTimeout(&s_wake, left * 2000 / 81); /* ticks to ns */
}
void xd_host_wake(void) { LightEvent_Signal(&s_wake); }
void xd_host_lock(void) { LightLock_Lock(&s_list_lock); }
void xd_host_unlock(void) { LightLock_Unlock(&s_list_lock); }

/* ---- storage thread --------------------------------------------------------- */

static void storage_thread(void* arg) {
    (void)arg;
    for (;;) {
        LightEvent_Wait(&s_job_event);
        for (;;) {
            LightLock_Lock(&s_job_lock);
            xd_job* job = s_jobs;
            if (job && !(s_jobs = job->next)) s_jobs_end = NULL;
            LightLock_Unlock(&s_job_lock);
            if (!job) break;
            job->run(job);
        }
    }
}

void xd_host_submit(xd_job* job) {
    job->next = NULL;
    LightLock_Lock(&s_job_lock);
    if (s_jobs_end) s_jobs_end->next = job; else s_jobs = job;
    s_jobs_end = job;
    LightLock_Unlock(&s_job_lock);
    LightEvent_Signal(&s_job_event);
}

/* ---- memory --------------------------------------------------------------------- */

void* xd_host_alloc(size_t size, size_t align, int kind) {
    void* p = kind == XD_MEM_LINEAR ? linearMemAlign(size, align) : memalign(align < 8 ? 8 : align, size);
    if (p) memset(p, 0, size);
    return p;
}
void xd_host_free(void* p, int kind) {
    if (kind == XD_MEM_LINEAR) linearFree(p); else free(p);
}

/* ---- files, through the file system service: absolute offsets, no buffering ----- */

struct xd_file {
    Handle handle;
};

/* "sdmc:/a/b" and "/a/b" both mean the SD card. */
static FS_Path sd_path(const char* path) {
    if (!strncmp(path, "sdmc:", 5)) path += 5;
    return fsMakePath(PATH_ASCII, path);
}

static void make_folders(const char* path) {
    char part[256];
    const char* from = sd_path(path).data;
    for (size_t i = 0; from[i] && i < sizeof part - 1; i++) {
        if (from[i] == '/' && i) {
            part[i] = 0;
            FSUSER_CreateDirectory(s_sd, fsMakePath(PATH_ASCII, part), 0); /* fails if it is there */
        }
        part[i] = from[i];
    }
}

static Handle open_handle(const char* path, u32 flags) {
    Handle h = 0;
    return R_SUCCEEDED(FSUSER_OpenFile(&h, s_sd, sd_path(path), flags, 0)) ? h : 0;
}

xd_file* xd_host_open(const char* path, int write, int create) {
    if (create) {
        make_folders(path);
        FSUSER_DeleteFile(s_sd, sd_path(path)); /* fails if there is none */
    }
    Handle h = open_handle(path, FS_OPEN_READ | (write ? FS_OPEN_WRITE : 0) | (create ? FS_OPEN_CREATE : 0));
    if (!h) return NULL;
    xd_file* f = malloc(sizeof *f);
    if (f) f->handle = h; else FSFILE_Close(h);
    return f;
}
void xd_host_close(xd_file* f) {
    FSFILE_Close(f->handle);
    free(f);
}
int64_t xd_host_size(xd_file* f) {
    u64 size;
    return R_SUCCEEDED(FSFILE_GetSize(f->handle, &size)) ? (int64_t)size : -1;
}
int32_t xd_host_read(xd_file* f, int64_t offset, void* dst, uint32_t size) {
    u32 got = 0;
    return R_SUCCEEDED(FSFILE_Read(f->handle, &got, (u64)offset, dst, size)) ? (int32_t)got : -1;
}
int32_t xd_host_write(xd_file* f, int64_t offset, const void* src, uint32_t size) {
    u32 put = 0;
    return R_SUCCEEDED(FSFILE_Write(f->handle, &put, (u64)offset, src, size, 0)) ? (int32_t)put : -1;
}
int xd_host_flush(xd_file* f) { return R_SUCCEEDED(FSFILE_Flush(f->handle)) ? 0 : -1; }

/* ---- buttons ----------------------------------------------------------------------- */

void xd_host_buttons(xd_buttons* out) {
    static const u32 k[14] = {KEY_A, KEY_B, KEY_X, KEY_Y, KEY_START, KEY_SELECT, KEY_L, KEY_R,
                              KEY_ZL, KEY_ZR, KEY_DUP, KEY_DDOWN, KEY_DLEFT, KEY_DRIGHT};
    circlePosition left, c;
    hidScanInput();
    u32 held = hidKeysHeld() | __atomic_exchange_n(&s_pressed, 0, __ATOMIC_RELAXED);
    hidCircleRead(&left);
    hidCstickRead(&c); /* zeros on an old 3DS */
    out->held = 0;
    for (int i = 0; i < 14; i++)
        if (held & k[i]) out->held |= 1u << i;
    out->lx = left.dx, out->ly = left.dy;
    out->cx = c.dx, out->cy = c.dy;
}

/* ---- log, stopping, leaving ----------------------------------------------------------- */

static void folder_path(char* out, const char* name) {
    strcpy(out, s_folder);
    strcat(out, name);
}

int xd_host_is_code(const void* p) {
    MemInfo memory;
    PageInfo page;
    return R_SUCCEEDED(svcQueryMemory(&memory, &page, (u32)p)) && (memory.perm & MEMPERM_EXECUTE);
}

size_t xd_host_readable(const void* p, size_t most) {
    MemInfo memory;
    PageInfo page;
    if (R_FAILED(svcQueryMemory(&memory, &page, (u32)p)) || !(memory.perm & MEMPERM_READ)) return 0;
    size_t left = memory.base_addr + memory.size - (u32)p;
    return left < most ? left : most;
}

void xd_host_log(const char* text) {
    u32 n = strlen(text), put;
    svcOutputDebugString(text, n);
    if (!s_log) return;
    LightLock_Lock(&s_log_lock);
    if (R_SUCCEEDED(FSFILE_Write(s_log, &put, s_log_at, text, n, 0))) s_log_at += put;
    LightLock_Unlock(&s_log_lock);
}

static u32 s_main_thread;
static u32 thread_id(void) {
    u32 id = 0;
    svcGetThreadId(&id, CUR_THREAD_HANDLE);
    return id;
}

void xd_host_fatal(const char* text) {
    if (s_log) FSFILE_Flush(s_log);
    /* On the lower screen, and not in the system's own message window: Azahar closes
     * that one unseen, so the program would seem to have crashed. Another thread than
     * the main one can't wait for a button; the log has its text and it breaks off. */
    if (thread_id() == s_main_thread) {
        static PrintConsole lower; /* this may be running on a small stack */
        consoleInit(GFX_BOTTOM, &lower);
        consoleSetWindow(&lower, 1, 1, 38, 28);
        printf("Pokemon XD had to stop.\n\n%s\n\nThe same is in log.txt on the SD card.\n\nSTART leaves.\n", text);
        while (aptMainLoop()) {
            gspWaitForVBlank();
            hidScanInput();
            if (hidKeysDown() & KEY_START) break;
        }
        exit(1);
    }
    svcBreak(USERBREAK_PANIC);
    for (;;) svcSleepThread(1000000000);
}

void xd_host_exit(int restart, uint32_t code) {
    if (restart) {
        char path[160];
        folder_path(path, "/reset.bin");
        xd_file* f = xd_host_open(path, 1, 1);
        if (f) xd_host_write(f, 0, &code, 4), xd_host_flush(f), xd_host_close(f);
        aptSetChainloaderToSelf();
    }
    if (s_log) FSFILE_Close(s_log);
    exit(0);
}
uint32_t xd_host_reset_code(void) { return s_reset_code; }

bool xd_ctr_app_poll(void) { return aptMainLoop(); }

/* ---- start ------------------------------------------------------------------------------- */

void xd_ctr_start(const char* folder) {
    s_tick0 = svcGetSystemTick();
    s_date0 = (s64)(osGetTime() - EPOCH_2000_MS) * (XD_TICKS_PER_SEC / 1000);
    s_main_thread = thread_id();
    LightLock_Init(&s_list_lock), LightLock_Init(&s_job_lock), LightLock_Init(&s_log_lock);
    LightEvent_Init(&s_wake, RESET_ONESHOT), LightEvent_Init(&s_job_event, RESET_ONESHOT);
    strncpy(s_folder, folder, sizeof s_folder - 1);
    osSetSpeedupEnable(true);
    if (R_FAILED(FSUSER_OpenArchive(&s_sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) svcBreak(USERBREAK_PANIC);

    char path[160];
    folder_path(path, "/log.txt");
    xd_file* f = xd_host_open(path, 1, 1);
    if (f) s_log = f->handle; /* stays open */
    folder_path(path, "/reset.bin");
    if ((f = xd_host_open(path, 0, 0))) {
        if (xd_host_read(f, 0, &s_reset_code, 4) != 4) s_reset_code = 0;
        xd_host_close(f);
        FSUSER_DeleteFile(s_sd, sd_path(path)); /* good for one start */
    }

    s32 mine = 0x30;
    svcGetThreadPriority(&mine, CUR_THREAD_HANDLE);
    if (!threadCreate(refresh_thread, NULL, 0x1000, mine - 2, 0, true)) xd_fatal("The refresh thread did not start");
    /* On core 0 it must be above the game, or a busy game would starve it. */
    if (!threadCreate(storage_thread, NULL, 0x4000, mine - 1, 2, true) &&
        !threadCreate(storage_thread, NULL, 0x4000, mine - 1, 0, true))
        xd_fatal("The storage thread did not start");
}
