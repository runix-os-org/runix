#include_next <math.h>
#ifndef RX_MATH_H
#define RX_MATH_H
typedef float float_t;
typedef double double_t;
#define HUGE_VALF __builtin_huge_valf()
#define HUGE_VALL __builtin_huge_vall()
#define FP_ILOGB0 (-2147483647 - 1)
#define FP_ILOGBNAN 2147483647
#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling 0
#define M_E 2.71828182845904523536
#define M_LN2 0.693147180559945309417
#define M_LN10 2.30258509299404568402
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.785398163397448309616
#define M_SQRT2 1.41421356237309504880
float acosf(float x);
long double acosl(long double x);
float asinf(float x);
long double asinl(long double x);
float atanf(float x);
long double atanl(long double x);
long double ceill(long double x);
long double cosl(long double x);
float coshf(float x);
long double coshl(long double x);
long double expl(long double x);
long double fabsl(long double x);
long double floorl(long double x);
long double logl(long double x);
float log10f(float x);
long double log10l(long double x);
long double sinl(long double x);
float sinhf(float x);
long double sinhl(long double x);
long double sqrtl(long double x);
float tanf(float x);
long double tanl(long double x);
float tanhf(float x);
long double tanhl(long double x);
double acosh(double x);
float acoshf(float x);
long double acoshl(long double x);
double asinh(double x);
float asinhf(float x);
long double asinhl(long double x);
double atanh(double x);
float atanhf(float x);
long double atanhl(long double x);
double cbrt(double x);
float cbrtf(float x);
long double cbrtl(long double x);
double erf(double x);
float erff(float x);
long double erfl(long double x);
double erfc(double x);
float erfcf(float x);
long double erfcl(long double x);
double exp2(double x);
float exp2f(float x);
long double exp2l(long double x);
double expm1(double x);
float expm1f(float x);
long double expm1l(long double x);
double lgamma(double x);
float lgammaf(float x);
long double lgammal(long double x);
double log1p(double x);
float log1pf(float x);
long double log1pl(long double x);
float log2f(float x);
long double log2l(long double x);
double logb(double x);
float logbf(float x);
long double logbl(long double x);
float nearbyintf(float x);
long double nearbyintl(long double x);
float rintf(float x);
long double rintl(long double x);
float roundf(float x);
long double roundl(long double x);
double tgamma(double x);
float tgammaf(float x);
long double tgammal(long double x);
float truncf(float x);
long double truncl(long double x);
float atan2f(float x, float y);
long double atan2l(long double x, long double y);
float fmodf(float x, float y);
long double fmodl(long double x, long double y);
long double powl(long double x, long double y);
float copysignf(float x, float y);
long double copysignl(long double x, long double y);
double fdim(double x, double y);
float fdimf(float x, float y);
long double fdiml(long double x, long double y);
double fmax(double x, double y);
float fmaxf(float x, float y);
long double fmaxl(long double x, long double y);
double fmin(double x, double y);
float fminf(float x, float y);
long double fminl(long double x, long double y);
double hypot(double x, double y);
float hypotf(float x, float y);
long double hypotl(long double x, long double y);
double nextafter(double x, double y);
float nextafterf(float x, float y);
long double nextafterl(long double x, long double y);
double remainder(double x, double y);
float remainderf(float x, float y);
long double remainderl(long double x, long double y);
long lrintf(float x);
long lrintl(long double x);
long long llrint(double x);
long long llrintf(float x);
long long llrintl(long double x);
long lround(double x);
long lroundf(float x);
long lroundl(long double x);
long long llround(double x);
long long llroundf(float x);
long long llroundl(long double x);
int ilogb(double x);
int ilogbf(float x);
int ilogbl(long double x);
double scalbn(double x, int e);
double scalbln(double x, long e);
double remquo(double x, double y, int *q);
double fma(double x, double y, double z);
double nexttoward(double x, long double y);
float ldexpf(float x, int e);
float scalbnf(float x, int e);
float scalblnf(float x, long e);
float frexpf(float x, int *e);
float remquof(float x, float y, int *q);
float fmaf(float x, float y, float z);
float nanf(const char *s);
float nexttowardf(float x, long double y);
float modff(float x, float *i);
long double ldexpl(long double x, int e);
long double scalbnl(long double x, int e);
long double scalblnl(long double x, long e);
long double frexpl(long double x, int *e);
long double remquol(long double x, long double y, int *q);
long double fmal(long double x, long double y, long double z);
long double nanl(const char *s);
long double nexttowardl(long double x, long double y);
long double modfl(long double x, long double *i);
#endif
