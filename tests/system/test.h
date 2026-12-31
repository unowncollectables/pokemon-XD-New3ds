/* The smallest test frame that also runs without a C library.
 *
 * Every test is a process of its own (the layer keeps its state in statics):
 *   tests            list the names
 *   tests NAME       run one; exit code 0 = passed
 * A test whose name ends in "_stops" must end in xd_fatal with the message it
 * announced through expect_stop(). */
#ifndef TEST_H
#define TEST_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void t_print(const char* text);
void t_stop(const char* text, int code) __attribute__((noreturn));
void* t_alloc(size_t size, size_t align, int low); /* zeroed */
void t_free(void* p, int low);
void t_fatal(const char* text) __attribute__((noreturn));
void t_exit_call(int restart, uint32_t code) __attribute__((noreturn));
void t_failed(const char* file, int line, const char* what, long long a, long long b) __attribute__((noreturn));
void expect_stop(const char* part_of_message);
void expect_exit(int restart, uint32_t code);
extern int t_checks;

#define CHECK(c) ((void)(t_checks++, (c) ? 0 : (t_failed(__FILE__, __LINE__, #c, 0, 0), 0)))
#define EQ(a, b) t_same(__FILE__, __LINE__, #a " == " #b, (long long)(a), (long long)(b))
static inline void t_same(const char* file, int line, const char* what, long long a, long long b) {
    t_checks++;
    if (a != b) t_failed(file, line, what, a, b);
}

typedef struct Test { const char* name; void (*run)(void); } Test;
#define TEST_LIST_END {0, 0}
extern const Test t_sched[], t_time[], t_gsthread[], t_disc[], t_rel[], t_io[], t_card[], t_card_save[];
#ifdef __cplusplus
}
#endif
#endif
