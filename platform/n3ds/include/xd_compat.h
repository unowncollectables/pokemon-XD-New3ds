/* Force-include after xd_ptr32.h in every game file: what the game's own
 * compiler had built in. */
#ifndef XD_COMPAT_H
#define XD_COMPAT_H
#include <alloca.h>
/* The game marks a few plain declarations `asm`. Its real assembly functions
 * are all in branches this build does not take. The C library's headers must
 * come first; they use __asm__. */
#define asm
#define __alloca alloca
typedef unsigned int uint;
/* For values that can stand at any address; see tools/fix_unaligned.py. */
typedef unsigned short xd_u16_any __attribute__((aligned(1), may_alias));
typedef unsigned int xd_u32_any __attribute__((aligned(1), may_alias));
#ifdef __cplusplus
extern "C" {
#endif
int __cntlzw(unsigned int x);  /* leading zero bits, 32 for 0 */
double __fabs(double x);
double __frsqrte(double x);    /* from the exact-math part, not here */
int stricmp(const char* a, const char* b);
/* Put into the game's files by tools/fix_startup.py; they are in os/xd_progress.c. */
void xd_stage(const char* name);                      /* a line in the log */
void* xd_callback(void* function, const char* what);  /* gives it back, or stops with a message */
#define XD_CALLBACK(function, what) ((__typeof__(function))xd_callback((void*)(function), what))
#ifdef __cplusplus
}
#endif
#endif
