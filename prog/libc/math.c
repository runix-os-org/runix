/* rlibc: математика — на командах сопроцессора x87 */
#include <math.h>
#define X87_1(name, ins) double name(double x) { double r; __asm__(ins : "=t"(r) : "0"(x)); return r; }
X87_1(sqrt, "fsqrt")
X87_1(fabs, "fabs")
X87_1(sin, "fsin")
X87_1(cos, "fcos")
double tan(double x) { double r, one; __asm__("fptan" : "=t"(one), "=u"(r) : "0"(x)); return r; }
double atan2(double y, double x) { double r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
double atan(double x) { return atan2(x, 1.0); }
double asin(double x) { return atan2(x, sqrt(1 - x * x)); }
double acos(double x) { return atan2(sqrt(1 - x * x), x); }
static double roundmode(double x, int mode)                  /* 0 — вниз, 1 — вверх, 2 — к нулю */
{
    unsigned short cw, nw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    nw = (cw & ~0x0C00) | (mode == 0 ? 0x0400 : mode == 1 ? 0x0800 : 0x0C00);
    __asm__ volatile("fldcw %0" : : "m"(nw));
    double r;
    __asm__("frndint" : "=t"(r) : "0"(x));
    __asm__ volatile("fldcw %0" : : "m"(cw));
    return r;
}
double floor(double x) { return roundmode(x, 0); }
double ceil(double x) { return roundmode(x, 1); }
double trunc(double x) { return roundmode(x, 2); }
double round(double x) { return x < 0 ? -floor(-x + 0.5) : floor(x + 0.5); }
double fmod(double a, double b) { double r; __asm__("1: fprem; fnstsw %%ax; sahf; jp 1b" : "=t"(r) : "0"(a), "u"(b) : "ax", "cc"); return r; }
double log2(double x) { double r; __asm__("fld1; fxch; fyl2x" : "=t"(r) : "0"(x)); return r; }
double log(double x) { return log2(x) * 0.6931471805599453; }
double log10(double x) { return log2(x) * 0.30102999566398120; }
double exp2_(double x)
{
    double i = floor(x), f = x - i, r;
    __asm__("f2xm1" : "=t"(r) : "0"(f));
    r += 1.0;
    return ldexp(r, (int)i);
}
double exp(double x) { return exp2_(x * 1.4426950408889634); }
double pow(double a, double b)
{
    if (b == 0) return 1;
    if (a == 0) return 0;
    if (a < 0) {
        double ib = trunc(b);
        if (ib != b) return __builtin_nan("");
        double r = exp2_(b * log2(-a));
        return ((long long)ib & 1) ? -r : r;
    }
    return exp2_(b * log2(a));
}
double ldexp(double x, int e) { double r; double fe = e; __asm__("fscale" : "=t"(r) : "0"(x), "u"(fe)); return r; }
double frexp(double x, int *e)
{
    if (x == 0) { *e = 0; return 0; }
    int k = 0; double a = fabs(x);
    while (a >= 1) { a /= 2; k++; }
    while (a < 0.5) { a *= 2; k--; }
    *e = k;
    return x < 0 ? -a : a;
}
double modf(double x, double *ip) { double t = trunc(x); *ip = t; return x - t; }
double sinh(double x) { double e = exp(x); return (e - 1 / e) / 2; }
double cosh(double x) { double e = exp(x); return (e + 1 / e) / 2; }
double tanh(double x) { double e = exp(2 * x); return (e - 1) / (e + 1); }
float sqrtf(float x) { return sqrt(x); }
float fabsf(float x) { return fabs(x); }
float floorf(float x) { return floor(x); }
float ceilf(float x) { return ceil(x); }
float sinf(float x) { return sin(x); }
float cosf(float x) { return cos(x); }
float powf(float a, float b) { return pow(a, b); }
float expf(float x) { return exp(x); }      /* (4.3) */
float logf(float x) { return log(x); }

/* (с 2.8, для MicroPython) */
double copysign(double x, double y) { return __builtin_copysign(x, y); }
double nan(const char *tag) { (void)tag; return __builtin_nan(""); }
double rint(double x) { double r; __asm__("frndint" : "=t"(r) : "0"(x)); return r; }   /* к ближайшему (чётному) */
double nearbyint(double x) { return rint(x); }
long lrint(double x) { return (long)rint(x); }
