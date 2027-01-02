#include "host_virtual.h"
#include "test.h"
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int64_t vh_job_ticks = 40000; /* about 1 ms */
int vh_fail_reads, vh_fail_writes, vh_quiet, vh_waits, vh_record, vh_op_count;
xd_buttons vh_buttons;
int64_t vh_start_date = 852076800ll * XD_TICKS_PER_SEC; /* 2027-01-01 */
uint32_t vh_reset;
vh_op vh_ops[4096];

static int64_t s_now;
static uint32_t s_fields;
static xd_job* s_jobs;
static int64_t s_job_done;
static int s_in_job;

static void settle(void) {
    while (s_jobs && s_job_done <= s_now && !s_in_job) {
        xd_job* j = s_jobs;
        s_in_job = 1;
        j->run(j);
        s_in_job = 0;
        s_jobs = j->next;
        s_job_done += vh_job_ticks;
    }
    uint32_t f = (uint32_t)(s_now / FIELD_TICKS);
    if (f != s_fields) s_fields = f, xd_irq_flag = 1;
}

void vh_advance(int64_t t) {
    s_now += t;
    settle();
}
int64_t xd_host_ticks(void) {
    if (!s_in_job) vh_advance(20);
    return s_now;
}
int64_t xd_host_start_date(void) { return vh_start_date; }
uint32_t xd_host_vblanks(void) { return s_fields; }

void xd_host_wait(int64_t until) {
    vh_waits++;
    if (xd_irq_flag) return;
    int64_t t = (int64_t)(s_fields + 1) * FIELD_TICKS;
    if (until < t) t = until;
    if (s_jobs && s_job_done < t) t = s_job_done;
    if (t > s_now) s_now = t;
    settle();
}
void xd_host_wake(void) {}
void xd_host_lock(void) {}
void xd_host_unlock(void) {}

void xd_host_submit(xd_job* job) {
    xd_job** p = &s_jobs;
    if (!s_jobs) s_job_done = s_now + vh_job_ticks;
    while (*p) p = &(*p)->next;
    job->next = NULL;
    *p = job;
}

/* ---- memory: LINEAR below 4 GB with a nonzero top nibble, also on 64-bit ----- */
void* xd_host_alloc(size_t size, size_t align, int kind) { return t_alloc(size, align, kind == XD_MEM_LINEAR); }
void xd_host_free(void* p, int kind) { t_free(p, kind == XD_MEM_LINEAR); }

/* ---- disk --------------------------------------------------------------------- */
struct xd_file {
    char path[128];
    uint8_t* data;
    uint32_t size, room;
};
static xd_file s_files[64];

static xd_file* lookup(const char* path) {
    for (int i = 0; i < 64; i++)
        if (s_files[i].path[0] && !strcmp(s_files[i].path, path)) return &s_files[i];
    return NULL;
}
static xd_file* make(const char* path) {
    for (int i = 0; i < 64; i++)
        if (!s_files[i].path[0]) {
            strncpy(s_files[i].path, path, 127);
            return &s_files[i];
        }
    t_stop("the test disk is full", 2);
}
static void grow(xd_file* f, uint32_t size) {
    if (size <= f->room) return;
    uint32_t room = size < 0x200000 ? 0x200000 : size;
    uint8_t* d = t_alloc(room, 8, 0);
    if (f->data) memcpy(d, f->data, f->size), t_free(f->data, 0);
    f->data = d, f->room = room;
}
void vh_put(const char* path, const void* data, uint32_t size) {
    xd_file* f = lookup(path);
    if (!f) f = make(path);
    if (size > f->room) {
        f->data = t_alloc(size + 1, 8, 0);
        f->room = size;
    }
    if (size) memcpy(f->data, data, size);
    f->size = size;
}
uint8_t* vh_get(const char* path, uint32_t* size) {
    xd_file* f = lookup(path);
    if (f && size) *size = f->size;
    return f ? f->data : NULL;
}
xd_file* xd_host_open(const char* path, int write, int create) {
    (void)write;
    xd_file* f = lookup(path);
    if (create) {
        if (!f) f = make(path);
        f->size = 0;
    }
    return f;
}
void xd_host_close(xd_file* f) { (void)f; }
int64_t xd_host_size(xd_file* f) { return f->size; }
int32_t xd_host_read(xd_file* f, int64_t offset, void* dst, uint32_t size) {
    if (vh_fail_reads > 0) return vh_fail_reads--, -1;
    if (offset >= f->size) return 0;
    if (size > f->size - offset) size = (uint32_t)(f->size - offset);
    memcpy(dst, f->data + offset, size);
    return (int32_t)size;
}
int32_t xd_host_write(xd_file* f, int64_t offset, const void* src, uint32_t size) {
    if (vh_fail_writes > 0) return vh_fail_writes--, -1;
    if (vh_record) {
        if (vh_op_count == 4096) t_stop("too many recorded writes", 2);
        vh_op* op = &vh_ops[vh_op_count++];
        op->offset = offset, op->size = size, op->data = t_alloc(size, 8, 0);
        memcpy(op->data, src, size);
    }
    grow(f, (uint32_t)offset + size);
    memcpy(f->data + offset, src, size);
    if (offset + size > f->size) f->size = (uint32_t)offset + size;
    return (int32_t)size;
}
int xd_host_flush(xd_file* f) {
    (void)f;
    if (vh_record) vh_ops[vh_op_count++] = (vh_op){0, NULL, 0};
    return 0;
}

void xd_host_buttons(xd_buttons* out) { *out = vh_buttons; }
/* From the linker: the first byte of the program, and the first behind its functions. */
extern const char __executable_start[], etext[];
size_t xd_host_readable(const void* p, size_t most) {
#ifdef BARE32
    return (uintptr_t)p > 0xFFFF ? most : 0; /* the small C library of the tests for other processors has no way to ask */
#else
    /* The system looks at the address before it takes the byte. */
    size_t n = 0;
    int way[2];
    char byte;
    if (pipe(way)) return 0;
    while (n < most && syscall(SYS_write, way[1], (const char*)p + n, 1) == 1 && read(way[0], &byte, 1) == 1) n++;
    close(way[0]), close(way[1]);
    return n;
#endif
}
int xd_host_is_code(const void* p) { return (const char*)p >= __executable_start && (const char*)p < etext; }
char vh_log[512];
void xd_host_log(const char* text) {
    size_t n = strlen(text);
    memcpy(vh_log, text, n < sizeof vh_log ? n + 1 : sizeof vh_log), vh_log[sizeof vh_log - 1] = 0;
    if (!vh_quiet) t_print(text);
}
void xd_host_fatal(const char* text) { t_fatal(text); }
void xd_host_exit(int restart, uint32_t code) { t_exit_call(restart, code); }
uint32_t xd_host_reset_code(void) { return vh_reset; }
