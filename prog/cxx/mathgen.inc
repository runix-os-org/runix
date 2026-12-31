/* float и long double через double */
float acosf(float x) { return (float)acos(x); }
long double acosl(long double x) { return (long double)acos(x); }
float asinf(float x) { return (float)asin(x); }
long double asinl(long double x) { return (long double)asin(x); }
float atanf(float x) { return (float)atan(x); }
long double atanl(long double x) { return (long double)atan(x); }
long double ceill(long double x) { return (long double)ceil(x); }
long double cosl(long double x) { return (long double)cos(x); }
float coshf(float x) { return (float)cosh(x); }
long double coshl(long double x) { return (long double)cosh(x); }
long double expl(long double x) { return (long double)exp(x); }
long double fabsl(long double x) { return (long double)fabs(x); }
long double floorl(long double x) { return (long double)floor(x); }
long double logl(long double x) { return (long double)log(x); }
float log10f(float x) { return (float)log10(x); }
long double log10l(long double x) { return (long double)log10(x); }
long double sinl(long double x) { return (long double)sin(x); }
float sinhf(float x) { return (float)sinh(x); }
long double sinhl(long double x) { return (long double)sinh(x); }
long double sqrtl(long double x) { return (long double)sqrt(x); }
float tanf(float x) { return (float)tan(x); }
long double tanl(long double x) { return (long double)tan(x); }
float tanhf(float x) { return (float)tanh(x); }
long double tanhl(long double x) { return (long double)tanh(x); }
float acoshf(float x) { return (float)acosh(x); }
long double acoshl(long double x) { return (long double)acosh(x); }
float asinhf(float x) { return (float)asinh(x); }
long double asinhl(long double x) { return (long double)asinh(x); }
float atanhf(float x) { return (float)atanh(x); }
long double atanhl(long double x) { return (long double)atanh(x); }
float cbrtf(float x) { return (float)cbrt(x); }
long double cbrtl(long double x) { return (long double)cbrt(x); }
float erff(float x) { return (float)erf(x); }
long double erfl(long double x) { return (long double)erf(x); }
float erfcf(float x) { return (float)erfc(x); }
long double erfcl(long double x) { return (long double)erfc(x); }
float exp2f(float x) { return (float)exp2(x); }
long double exp2l(long double x) { return (long double)exp2(x); }
float expm1f(float x) { return (float)expm1(x); }
long double expm1l(long double x) { return (long double)expm1(x); }
float lgammaf(float x) { return (float)lgamma(x); }
long double lgammal(long double x) { return (long double)lgamma(x); }
float log1pf(float x) { return (float)log1p(x); }
long double log1pl(long double x) { return (long double)log1p(x); }
float log2f(float x) { return (float)log2(x); }
long double log2l(long double x) { return (long double)log2(x); }
float logbf(float x) { return (float)logb(x); }
long double logbl(long double x) { return (long double)logb(x); }
float nearbyintf(float x) { return (float)nearbyint(x); }
long double nearbyintl(long double x) { return (long double)nearbyint(x); }
float rintf(float x) { return (float)rint(x); }
long double rintl(long double x) { return (long double)rint(x); }
float roundf(float x) { return (float)round(x); }
long double roundl(long double x) { return (long double)round(x); }
float tgammaf(float x) { return (float)tgamma(x); }
long double tgammal(long double x) { return (long double)tgamma(x); }
float truncf(float x) { return (float)trunc(x); }
long double truncl(long double x) { return (long double)trunc(x); }
float atan2f(float x, float y) { return (float)atan2(x, y); }
long double atan2l(long double x, long double y) { return (long double)atan2(x, y); }
float fmodf(float x, float y) { return (float)fmod(x, y); }
long double fmodl(long double x, long double y) { return (long double)fmod(x, y); }
long double powl(long double x, long double y) { return (long double)pow(x, y); }
float copysignf(float x, float y) { return (float)copysign(x, y); }
long double copysignl(long double x, long double y) { return (long double)copysign(x, y); }
float fdimf(float x, float y) { return (float)fdim(x, y); }
long double fdiml(long double x, long double y) { return (long double)fdim(x, y); }
float fmaxf(float x, float y) { return (float)fmax(x, y); }
long double fmaxl(long double x, long double y) { return (long double)fmax(x, y); }
float fminf(float x, float y) { return (float)fmin(x, y); }
long double fminl(long double x, long double y) { return (long double)fmin(x, y); }
float hypotf(float x, float y) { return (float)hypot(x, y); }
long double hypotl(long double x, long double y) { return (long double)hypot(x, y); }
float nextafterf(float x, float y) { return (float)nextafter(x, y); }
long double nextafterl(long double x, long double y) { return (long double)nextafter(x, y); }
float remainderf(float x, float y) { return (float)remainder(x, y); }
long double remainderl(long double x, long double y) { return (long double)remainder(x, y); }
long lrintf(float x) { return lrint(x); }
long lrintl(long double x) { return lrint(x); }
long long llrintf(float x) { return llrint(x); }
long long llrintl(long double x) { return llrint(x); }
long lroundf(float x) { return lround(x); }
long lroundl(long double x) { return lround(x); }
long long llroundf(float x) { return llround(x); }
long long llroundl(long double x) { return llround(x); }
int ilogbf(float x) { return ilogb(x); }
int ilogbl(long double x) { return ilogb(x); }
float ldexpf(float x, int e) { return (float)ldexp(x, e); }
float scalbnf(float x, int e) { return (float)scalbn(x, e); }
float scalblnf(float x, long e) { return (float)scalbln(x, e); }
float frexpf(float x, int *e) { return (float)frexp(x, e); }
float remquof(float x, float y, int *q) { return (float)remquo(x, y, q); }
float fmaf(float x, float y, float z) { return (float)fma(x, y, z); }
float nanf(const char *s) { return (float)nan(s); }
float nexttowardf(float x, long double y) { return (float)nexttoward(x, y); }
float modff(float x, float *i) { double d; float r = (float)modf(x, &d); *i = (float)d; return r; }
long double ldexpl(long double x, int e) { return (long double)ldexp(x, e); }
long double scalbnl(long double x, int e) { return (long double)scalbn(x, e); }
long double scalblnl(long double x, long e) { return (long double)scalbln(x, e); }
long double frexpl(long double x, int *e) { return (long double)frexp(x, e); }
long double remquol(long double x, long double y, int *q) { return (long double)remquo(x, y, q); }
long double fmal(long double x, long double y, long double z) { return (long double)fma(x, y, z); }
long double nanl(const char *s) { return (long double)nan(s); }
long double nexttowardl(long double x, long double y) { return (long double)nexttoward(x, y); }
long double modfl(long double x, long double *i) { double d; long double r = (long double)modf(x, &d); *i = (long double)d; return r; }
