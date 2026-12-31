// Force-included ahead of the game's C files so they build with a host compiler.
#ifndef XDPORT_CENSUS_PRELUDE_H
#define XDPORT_CENSUS_PRELUDE_H
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
double __frsqrte(double);
float __frsqrtes(float);
double __fabs(double);
float __fabsf(float);
double __fnabs(double);
double __fsel(double, double, double);
int __cntlzw(unsigned);
#endif
