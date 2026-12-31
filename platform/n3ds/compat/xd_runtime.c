/* Small things the console's compiler and C library had and newlib has not. */
#include <dolphin/types.h>

int __cntlzw(u32 x) { return x ? __builtin_clz(x) : 32; }
double __fabs(double x) { return __builtin_fabs(x); }

/* Compares names without regard to case. Only A to Z count as capitals, whatever
 * the language of the system. */
static int small_letter(char c) { return (u8)(c - 'A') < 26 ? c + ('a' - 'A') : (u8)c; }

int stricmp(const char* a, const char* b);
int stricmp(const char* a, const char* b) {
    int difference = 0;
    for (u32 i = 0; (difference = small_letter(a[i]) - small_letter(b[i])) == 0 && a[i]; i++) {}
    return difference;
}

/* The numbers behind the console's NAN, FLT_MIN and FLT_EPSILON, as bits. */
u32 __float_nan[1] = {0x7FFFFFFF};
u32 __float_min[1] = {0x00800000};
u32 __float_epsilon[1] = {0x34000000};
