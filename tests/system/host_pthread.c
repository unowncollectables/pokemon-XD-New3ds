/* The host interface on a normal PC, shaped like the 3DS one: a refresh
 * thread, a storage thread, a real clock, real files. */
#define _GNU_SOURCE
#include "test.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <xd_host.h>
#ifndef MAP_32BIT /* only where addresses can be longer */
#define MAP_32BIT 0
#endif

static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static struct timespec s_t0;
static pthread_mutex_t s_list = PTHREAD_MUTEX_INITIALIZER, s_mu = PTHREAD_MUTEX_INITIALIZER,
                       s_jmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cv, s_jcv = PTHREAD_COND_INITIALIZER;
static int s_woken;
static uint32_t s_vblanks;
static xd_job *s_jobs, **s_jobs_end = &s_jobs;

static int64_t ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - s_t0.tv_sec) * 1000000000ll + t.tv_nsec - s_t0.tv_nsec;
}
static struct timespec at_ns(int64_t n) {
    n += s_t0.tv_nsec;
    return (struct timespec){s_t0.tv_sec + n / 1000000000, n % 1000000000};
}
static void* refresh(void* p) {
    (void)p;
    for (int64_t i = 1;; i++) {
        struct timespec t = at_ns(i * 16715000); /* 59.83 Hz */
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
        __atomic_add_fetch(&s_vblanks, 1, __ATOMIC_RELEASE);
        xd_irq_flag = 1;
        xd_host_wake();
    }
    return NULL;
}
static void* storage(void* p) {
    (void)p;
    for (;;) {
        pthread_mutex_lock(&s_jmu);
        while (!s_jobs) pthread_cond_wait(&s_jcv, &s_jmu);
        xd_job* j = s_jobs;
        s_jobs = j->next;
        if (!s_jobs) s_jobs_end = &s_jobs;
        pthread_mutex_unlock(&s_jmu);
        j->run(j);
    }
    return NULL;
}
static void begin(void) {
    clock_gettime(CLOCK_MONOTONIC, &s_t0);
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&s_cv, &a);
    pthread_t t;
    if (pthread_create(&t, NULL, refresh, NULL) || pthread_create(&t, NULL, storage, NULL)) abort();
}
static void init(void) { pthread_once(&s_once, begin); }

int64_t xd_host_ticks(void) { init(); return ns() * 81 / 2000; }
int64_t xd_host_start_date(void) { init(); return (int64_t)(time(NULL) - 946684800) * XD_TICKS_PER_SEC; }
uint32_t xd_host_vblanks(void) { init(); return __atomic_load_n(&s_vblanks, __ATOMIC_ACQUIRE); }
void xd_host_wait(int64_t until) {
    init();
    pthread_mutex_lock(&s_mu);
    while (!s_woken && !xd_irq_flag) {
        if (until == INT64_MAX) pthread_cond_wait(&s_cv, &s_mu);
        else {
            struct timespec t = at_ns(until * 2000 / 81);
            if (pthread_cond_timedwait(&s_cv, &s_mu, &t) == ETIMEDOUT) break;
        }
    }
    s_woken = 0;
    pthread_mutex_unlock(&s_mu);
}
void xd_host_wake(void) {
    init();
    pthread_mutex_lock(&s_mu);
    s_woken = 1;
    pthread_cond_signal(&s_cv);
    pthread_mutex_unlock(&s_mu);
}
void xd_host_lock(void) { pthread_mutex_lock(&s_list); }
void xd_host_unlock(void) { pthread_mutex_unlock(&s_list); }
void xd_host_submit(xd_job* job) {
    init();
    pthread_mutex_lock(&s_jmu);
    job->next = NULL;
    *s_jobs_end = job;
    s_jobs_end = &job->next;
    pthread_cond_signal(&s_jcv);
    pthread_mutex_unlock(&s_jmu);
}

void* xd_host_alloc(size_t size, size_t align, int kind) {
    void* p;
    if (kind == XD_MEM_LINEAR) {
        p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
        return p == MAP_FAILED ? NULL : p;
    }
    if (posix_memalign(&p, align < 16 ? 16 : align, size)) return NULL;
    return memset(p, 0, size);
}
void xd_host_free(void* p, int kind) { if (kind == XD_MEM_NORMAL) free(p); }

struct xd_file { int fd; };
xd_file* xd_host_open(const char* path, int write, int create) {
    int fd = open(path, (write ? O_RDWR : O_RDONLY) | (create ? O_CREAT | O_TRUNC : 0), 0600);
    if (fd < 0) return NULL;
    xd_file* f = malloc(sizeof *f);
    f->fd = fd;
    return f;
}
void xd_host_close(xd_file* f) { close(f->fd); free(f); }
int64_t xd_host_size(xd_file* f) { return lseek(f->fd, 0, SEEK_END); }
int32_t xd_host_read(xd_file* f, int64_t o, void* d, uint32_t n) { return (int32_t)pread(f->fd, d, n, o); }
int32_t xd_host_write(xd_file* f, int64_t o, const void* s, uint32_t n) { return (int32_t)pwrite(f->fd, s, n, o); }
int xd_host_flush(xd_file* f) { return fdatasync(f->fd); }
void xd_host_buttons(xd_buttons* b) { *b = (xd_buttons){0}; }
extern const char __executable_start[], etext[];
size_t xd_host_readable(const void* p, size_t most) {
    /* The system looks at the address before it takes the byte. */
    size_t n = 0;
    int way[2];
    char byte;
    if (pipe(way)) return 0;
    while (n < most && write(way[1], (const char*)p + n, 1) == 1 && read(way[0], &byte, 1) == 1) n++;
    close(way[0]), close(way[1]);
    return n;
}
int xd_host_is_code(const void* p) { return (const char*)p >= __executable_start && (const char*)p < etext; }
void xd_host_log(const char* t) { fputs(t, stdout); }
void xd_host_fatal(const char* t) { t_print("STOPPED: "); t_stop(t, 1); }
void xd_host_exit(int restart, uint32_t code) { (void)restart, (void)code; t_stop("left", 1); }
uint32_t xd_host_reset_code(void) { return 0; }
