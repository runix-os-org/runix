#ifndef _MATH_H
#define _MATH_H
#define HUGE_VAL __builtin_huge_val()
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define M_PI 3.14159265358979323846
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#define isnormal(x) __builtin_isnormal(x)
#define fpclassify(x) __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, x)
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
double copysign(double x, double y);
double nan(const char *tag);
double nearbyint(double x);
double rint(double x);
long lrint(double x);
double sqrt(double x); double fabs(double x); double floor(double x); double ceil(double x);
double fmod(double a, double b); double sin(double x); double cos(double x); double tan(double x);
double asin(double x); double acos(double x); double atan(double x); double atan2(double y, double x);
double exp(double x); double log(double x); double log10(double x); double log2(double x); double pow(double a, double b);
double frexp(double x, int *e); double ldexp(double x, int e); double modf(double x, double *ip);
double sinh(double x); double cosh(double x); double tanh(double x);
double round(double x); double trunc(double x);
float sqrtf(float x); float fabsf(float x); float floorf(float x); float ceilf(float x);
float sinf(float x); float cosf(float x); float powf(float a, float b); float expf(float x); float logf(float x);
#endif
