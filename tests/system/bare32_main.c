/* Entry and helpers for the 32-bit tests that run code of the game's own. The test
 * lists itself in t_bare. */
#include "test.h"
#include <stdio.h>
#include <string.h>

int t_checks;
static const char* s_expect;
extern const Test t_bare[];
long sys3(long n, long a, long b, long c);
void bare_exit(int code) __attribute__((noreturn));
void* bare_map(size_t size);

void t_print(const char* text) { sys3(4, 1, (long)text, (long)strlen(text)); }
void t_stop(const char* text, int code) {
    t_print(text), t_print("\n");
    bare_exit(code);
}
void* t_alloc(size_t size, size_t align, int low) {
    (void)low, (void)align;
    return bare_map(size + 1);
}
void t_free(void* p, int low) { (void)p, (void)low; }
void t_failed(const char* file, int line, const char* what, long long a, long long b) {
    char text[400];
    snprintf(text, sizeof text, "FAILED %s:%d: %s (%lld, %lld)", file, line, what, a, b);
    t_stop(text, 1);
}
void expect_stop(const char* part) { s_expect = part; }
void t_fatal(const char* text) {
    if (s_expect && strstr(text, s_expect)) t_stop("ok (stopped as expected)", 0);
    t_print("STOPPED: ");
    t_stop(text, 1);
}
void t_exit_call(int restart, uint32_t code) { (void)restart, (void)code; t_stop("FAILED: left", 1); }
__attribute__((used)) void t_not_ours(const char* name);
void t_not_ours(const char* name) {
    char text[200];
    name = ((const char**)&name)[0];
    snprintf(text, sizeof text, "%s belongs to another part", name);
    t_fatal(text);
}

int main(int argc, char** argv) {
    extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
    for (const Test* t = t_bare; t->name; t++) {
        if (argc < 2) t_print(t->name), t_print("\n");
        else if (!strcmp(argv[1], t->name)) {
            for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) (*f)();
            t->run();
            char text[60];
            if (s_expect) t_stop("FAILED: it should have stopped", 1);
            snprintf(text, sizeof text, "ok %d checks", t_checks);
            t_stop(text, 0);
        }
    }
    if (argc < 2) return 0;
    t_stop("no such test", 2);
}
