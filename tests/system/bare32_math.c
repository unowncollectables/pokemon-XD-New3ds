/* More of a C library for the 32-bit tests that need it: memory from a fixed
 * block and the x87's own math. Only for tests, and only as good as they need. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"

/* Never takes memory back. */
void* malloc(size_t size) {
    static uint8_t block[48 << 20] __attribute__((aligned(64)));
    static size_t used;
    void* p = block + used;
    if (size > sizeof block - used) t_stop("FAILED: out of memory", 3);
    used += (size + 63) & ~(size_t)63;
    return p;
}
void free(void* p) { (void)p; }
int abs(int v) { return v < 0 ? -v : v; }

double sqrt(double x) { __asm__("fsqrt" : "+t"(x)); return x; }
double sin(double x) { __asm__("fsin" : "+t"(x)); return x; }
double cos(double x) { __asm__("fcos" : "+t"(x)); return x; }
double fabs(double x) { __asm__("fabs" : "+t"(x)); return x; }
long lrint(double x) {
    int r;
    __asm__("fistpl %0" : "=m"(r) : "t"(x) : "st");
    return r;
}
double floor(double x) {
    double r = x;
    __asm__("frndint" : "+t"(r));
    return r > x ? r - 1 : r;
}
double fmod(double x, double y) {
    unsigned short state;
    do __asm__("fprem; fnstsw %1" : "+t"(x), "=a"(state) : "u"(y)); while (state & 0x400);
    return x;
}
/* 2^(y log2 x), the power split in a whole part and a rest. x is not negative. */
double pow(double x, double y) {
    if (x == 0) return y == 0;
    long double power, whole, rest;
    __asm__("fyl2x" : "=t"(power) : "0"((long double)x), "u"((long double)y) : "st(1)");
    __asm__("frndint" : "=t"(whole) : "0"(power));
    __asm__("f2xm1" : "=t"(rest) : "0"(power - whole));
    __asm__("fscale" : "=t"(rest) : "0"(rest + 1), "u"(whole));
    return (double)rest;
}
float sqrtf(float x) { return (float)sqrt(x); }
float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }
float fabsf(float x) { return (float)fabs(x); }
float floorf(float x) { return (float)floor(x); }
float fmodf(float x, float y) { return (float)fmod(x, y); }
float powf(float x, float y) { return (float)pow(x, y); }
