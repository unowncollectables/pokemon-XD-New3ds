/* Runner, and the few services that differ between a normal process and a bare
 * 32-bit one. */
#define _GNU_SOURCE
#include "test.h"
#include <stdio.h>
#include <string.h>

int t_checks;
static const char* s_expect;
static int s_expect_exit, s_exit_restart;
static uint32_t s_exit_code;
static const Test* const k_all[] = {t_sched, t_time, t_gsthread, t_disc, t_rel, t_io, t_card, t_card_save};

#ifdef BARE32
long sys3(long n, long a, long b, long c);
void bare_exit(int code) __attribute__((noreturn));
void* bare_map(size_t size);
void t_print(const char* text) { sys3(4, 1, (long)text, (long)strlen(text)); }
void t_stop(const char* text, int code) {
    t_print(text);
    t_print("\n");
    bare_exit(code);
}
void* t_alloc(size_t size, size_t align, int low) {
    (void)low;
    if (align > 4096) t_stop("alignment", 2);
    return bare_map(size + 1);
}
void t_free(void* p, int low) { (void)p, (void)low; }
#else
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
void t_print(const char* text) { if (write(1, text, strlen(text)) < 0) _exit(3); }
void t_stop(const char* text, int code) {
    t_print(text);
    t_print("\n");
    _exit(code);
}
void* t_alloc(size_t size, size_t align, int low) {
    void* p = NULL;
    if (low) { /* below 4 GB, above 256 MB, as LINEAR memory is on the 3DS */
        static uintptr_t next = 0x20000000;
        size = (size + 4095) & ~(size_t)4095;
        p = mmap((void*)next, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (p != (void*)next) t_stop("no low memory", 2);
        next += size;
        return p;
    }
    if (posix_memalign(&p, align < 16 ? 16 : align, size ? size : 1)) t_stop("no memory", 2);
    return memset(p, 0, size);
}
void t_free(void* p, int low) { if (!low) free(p); }
#endif

void t_failed(const char* file, int line, const char* what, long long a, long long b) {
    char text[400];
    snprintf(text, sizeof text, "FAILED %s:%d: %s (%lld, %lld)", file, line, what, a, b);
    t_stop(text, 1);
}
void expect_stop(const char* part) { s_expect = part; }
void expect_exit(int restart, uint32_t code) { s_expect_exit = 1, s_exit_restart = restart, s_exit_code = code; }
void t_fatal(const char* text) {
    if (s_expect && strstr(text, s_expect)) t_stop("ok (stopped as expected)", 0);
    t_print("STOPPED: ");
    t_stop(text, 1);
}
void t_exit_call(int restart, uint32_t code) {
    if (s_expect_exit && restart == s_exit_restart && code == s_exit_code) t_stop("ok (left as expected)", 0);
    t_stop("FAILED: left the program", 1);
}

int main(int argc, char** argv) {
    for (size_t g = 0; g < sizeof k_all / sizeof k_all[0]; g++)
        for (const Test* t = k_all[g]; t->name; t++) {
            if (argc < 2) {
                t_print(t->name);
                t_print("\n");
            } else if (!strcmp(argv[1], t->name)) {
                char text[60];
                t->run();
                if (s_expect || s_expect_exit) t_stop("FAILED: it should have stopped", 1);
                snprintf(text, sizeof text, "ok %d checks", t_checks);
                t_stop(text, 0);
            }
        }
    if (argc < 2) return 0;
    t_stop("no such test", 2);
}
