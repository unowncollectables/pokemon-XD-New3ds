/* Stand-in declarations for console compiler intrinsics, for tests/math/compare_with_game.sh only. */
typedef unsigned int uint;
#define __alloca __builtin_alloca
#ifdef __cplusplus
extern "C" {
#endif
double __frsqrte(double x); float __frsqrtes(float x);
double __fabs(double x); float __fabsf(float x); double __fnabs(double x);
double __fsel(double,double,double); int __cntlzw(unsigned int);
#ifdef __cplusplus
}
#endif
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C"
#endif
void* malloc(size_t);
#ifdef __cplusplus
extern "C" {
#endif
void free(void*); void qsort(void*,size_t,size_t,int(*)(const void*,const void*));
#ifdef __cplusplus
}
#endif
