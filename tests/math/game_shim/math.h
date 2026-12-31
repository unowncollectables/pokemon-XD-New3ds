/* Plain math declarations so that a few game sources build on a PC for a comparison. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
double sin(double);double cos(double);double tan(double);double asin(double);double acos(double);double atan(double);double atan2(double,double);
double sqrt(double);double fabs(double);double floor(double);double ceil(double);double fmod(double,double);double pow(double,double);double exp(double);double log(double);double modf(double,double*);double ldexp(double,int);double frexp(double,int*);
float sinf(float);float cosf(float);float tanf(float);float asinf(float);float acosf(float);float atanf(float);float sqrtf(float);float fabsf(float);float floorf(float);float ceilf(float);float fmodf(float,float);float powf(float,float);
int __fpclassifyf(float);int __fpclassifyd(double);
#ifdef __cplusplus
}
#endif
#define NAN __builtin_nanf("")
#define INFINITY __builtin_inff()
#define M_PI 3.14159265358979323846
#define isnan(x) __builtin_isnan(x)
#define FP_NAN 1
#define FP_INFINITE 2
#define FP_ZERO 3
#define FP_NORMAL 4
#define FP_SUBNORMAL 5
#define fpclassify(x) (sizeof(x)==4?__fpclassifyf((float)(x)):__fpclassifyd((double)(x)))
