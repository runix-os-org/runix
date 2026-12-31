/* cxxrt.c — чего не хватает библиотеке C++ (libc++ из LLVM) в rlibc: запуск, конструкторы и деструкторы
   глобальных объектов, thread_local, случайные числа, локаль (одна, "C"), математика C99.  (Runix 4.7) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <math.h>
#include <locale.h>
#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <unistd.h>
#include <inttypes.h>
#include <time.h>
#include <runix.h>
#include <langinfo.h>
static inline int sys(int n, int a, int b, int c) { int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }

/* ---------- запуск ---------- */
extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
void __libc_start(const char *args);
__attribute__((weak)) unsigned __rx_stack_size = 0;        /* программе нужен стек больше 512 КБ: определить у себя это число */
static const char *start_args;
static void start2(void) { for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) (*f)(); __libc_start(start_args); }
void __cxx_start(const char *args)
{
    start_args = args;
    char *st = __rx_stack_size ? malloc(__rx_stack_size) : 0;
    if (!st) start2();
    unsigned long top = ((unsigned long)st + __rx_stack_size) & ~63ul;
#ifdef __x86_64__
    __asm__ volatile("mov %0, %%rsp\n xor %%ebp, %%ebp\n call *%1" : : "r"(top), "r"(start2));
#else
    __asm__ volatile("mov %0, %%esp\n xor %%ebp, %%ebp\n call *%1" : : "r"(top), "r"(start2));
#endif
    __builtin_unreachable();
}
void *__dso_handle;
static struct dtor { void (*f)(void *); void *a; struct dtor *next; } *dtors;
static void run_dtors(void) { while (dtors) { struct dtor *d = dtors; dtors = d->next; d->f(d->a); free(d); } }
int __cxa_atexit(void (*f)(void *), void *a, void *dso)
{
    static int on; (void)dso;
    struct dtor *d = malloc(sizeof(*d)); if (!d) return -1;
    if (!on) { on = 1; atexit(run_dtors); }
    d->f = f; d->a = a; d->next = dtors; dtors = d; return 0;
}
static void (*quick[8])(void); static int nquick;
int at_quick_exit(void (*f)(void)) { if (nquick >= 8) return -1; quick[nquick++] = f; return 0; }
void quick_exit(int c) { while (nquick) quick[--nquick](); _Exit(c); }

/* ---------- thread_local (-femulated-tls): своя копия у каждого из 9 потоков ---------- */
struct emu { size_t size, align; union { unsigned long i; void *p; } o; void *init; };
void *__emutls_get_address(struct emu *e)
{
    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    unsigned long me = pthread_self();
    if (!__atomic_load_n(&e->o.p, __ATOMIC_ACQUIRE)) { pthread_mutex_lock(&m); if (!e->o.p) __atomic_store_n(&e->o.p, calloc(9, sizeof(void *)), __ATOMIC_RELEASE); pthread_mutex_unlock(&m); }
    void **t = e->o.p; if (!t) abort();
    if (!t[me]) { size_t al = e->align < 16 ? 16 : e->align; t[me] = aligned_alloc(al, e->size); if (!t[me]) abort(); if (e->init) memcpy(t[me], e->init, e->size); else memset(t[me], 0, e->size); }
    return t[me];
}
int pthread_key_delete(pthread_key_t k) { (void)k; return 0; }

/* ---------- память, время, случайность ---------- */
/* aligned_alloc: выше 16 байт берём с запасом; free() такого блока не трогает память (помнить адрес некому) — для редких случаев */
void *aligned_alloc(size_t al, size_t n) { if (al <= 16) return malloc(n); char *p = malloc(n + al); return p ? (void *)(((unsigned long)p + al - 1) & ~(unsigned long)(al - 1)) : 0; }
int posix_memalign(void **p, size_t al, size_t n) { *p = aligned_alloc(al, n); return *p ? 0 : ENOMEM; }
int getentropy(void *b, size_t n)
{
    unsigned A[10] = { (unsigned)(unsigned long)b, (unsigned)n };
    if (n > 256) { errno = EIO; return -1; }
    sys(48, 0, (int)(unsigned long)A, 0); return 0;         /* SYS_CRYPTO 0: случайные байты ядра */
}
long sysconf(int n) { return n == _SC_NPROCESSORS_ONLN ? 2 : n == _SC_PAGESIZE ? 4096 : -1; }
int clock_gettime(clockid_t c, struct timespec *t) { unsigned ms = rx_ms(); t->tv_sec = c == CLOCK_REALTIME ? time(0) : (time_t)(ms / 1000); t->tv_nsec = (long)(ms % 1000) * 1000000; return 0; }
int timespec_get(struct timespec *t, int b) { clock_gettime(CLOCK_REALTIME, t); return b; }
struct tm *localtime_r(const time_t *t, struct tm *o) { *o = *localtime(t); return o; }
struct tm *gmtime_r(const time_t *t, struct tm *o) { *o = *gmtime(t); return o; }

/* ---------- stdlib, строки ---------- */
int isblank(int c) { return c == ' ' || c == '\t'; }
lldiv_t lldiv(long long a, long long b) { lldiv_t r = { a / b, a % b }; return r; }
intmax_t imaxabs(intmax_t x) { return x < 0 ? -x : x; }
imaxdiv_t imaxdiv(intmax_t a, intmax_t b) { imaxdiv_t r = { a / b, a % b }; return r; }
intmax_t strtoimax(const char *s, char **e, int b) { return strtoll(s, e, b); }
uintmax_t strtoumax(const char *s, char **e, int b) { return strtoull(s, e, b); }
int strerror_r(int e, char *b, size_t n) { if (n) { strncpy(b, strerror(e), n - 1); b[n - 1] = 0; } return 0; }
int vasprintf(char **o, const char *f, va_list ap) { va_list c; va_copy(c, ap); char t[1]; int n = vsnprintf(t, 1, f, c); va_end(c); *o = malloc(n + 1); return *o ? vsnprintf(*o, n + 1, f, ap) : -1; }
int asprintf(char **o, const char *f, ...) { va_list ap; va_start(ap, f); int r = vasprintf(o, f, ap); va_end(ap); return r; }
int vfscanf(FILE *f, const char *fmt, va_list ap) { char l[512]; return fgets(l, sizeof l, f) ? vsscanf(l, fmt, ap) : EOF; }
int vscanf(const char *fmt, va_list ap) { return vfscanf(stdin, fmt, ap); }

/* ---------- локаль одна: "C", буквы UTF-8 ---------- */
struct rx_locale { int x; }; static struct rx_locale c_loc;
locale_t newlocale(int m, const char *n, locale_t b) { (void)m; (void)b; return !n || !*n || !strcmp(n, "C") || !strcmp(n, "POSIX") ? &c_loc : 0; }
locale_t uselocale(locale_t l) { (void)l; return &c_loc; }
void freelocale(locale_t l) { (void)l; }
char *nl_langinfo_l(int i, locale_t l) { (void)l; return i == CODESET ? "UTF-8" : ""; }
size_t mbrtowc(wchar_t *w, const char *s, size_t n, mbstate_t *m)
{
    (void)m; if (!s) return 0; if (!n) return (size_t)-2;
    const unsigned char *u = (const unsigned char *)s; unsigned c = u[0]; int k = c < 0x80 ? 1 : c >= 0xF0 && c < 0xF5 ? 4 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xC2 && c < 0xE0 ? 2 : 0;
    if (!k) { errno = EILSEQ; return (size_t)-1; }
    if (n < (size_t)k) return (size_t)-2;
    if (k > 1) { c &= 0xFF >> (k + 1); for (int i = 1; i < k; i++) { if ((u[i] & 0xC0) != 0x80) { errno = EILSEQ; return (size_t)-1; } c = c << 6 | (u[i] & 0x3F); } }
    if (w) *w = (wchar_t)c;
    return c ? (size_t)k : 0;
}
size_t wcrtomb(char *s, wchar_t w, mbstate_t *m)
{
    (void)m; unsigned c = (unsigned)w; if (!s) return 1;
    if (c < 0x80) { s[0] = c; return 1; }
    if (c < 0x800) { s[0] = 0xC0 | c >> 6; s[1] = 0x80 | (c & 63); return 2; }
    if (c < 0x10000) { s[0] = 0xE0 | c >> 12; s[1] = 0x80 | (c >> 6 & 63); s[2] = 0x80 | (c & 63); return 3; }
    if (c < 0x110000) { s[0] = 0xF0 | c >> 18; s[1] = 0x80 | (c >> 12 & 63); s[2] = 0x80 | (c >> 6 & 63); s[3] = 0x80 | (c & 63); return 4; }
    errno = EILSEQ; return (size_t)-1;
}
size_t mbrlen(const char *s, size_t n, mbstate_t *m) { return mbrtowc(0, s, n, m); }
int mbsinit(const mbstate_t *m) { (void)m; return 1; }
int mbtowc(wchar_t *w, const char *s, size_t n) { size_t r = mbrtowc(w, s, n, 0); return r > 4 ? -1 : (int)r; }
int mblen(const char *s, size_t n) { return mbtowc(0, s, n); }
int wctomb(char *s, wchar_t w) { return s ? (int)wcrtomb(s, w, 0) : 0; }
size_t mbsnrtowcs(wchar_t *d, const char **s, size_t k, size_t n, mbstate_t *m)
{
    size_t o = 0; const char *p = *s, *e = p + k;
    while (!d || o < n) { if (p >= e) break; wchar_t w; size_t r = mbrtowc(&w, p, e - p, m); if (r == (size_t)-1) { if (d) *s = p; return r; } if (r == (size_t)-2) { p = e; break; } if (d) d[o] = w; if (!r) { if (d) *s = 0; return o; } p += r; o++; }
    if (d) *s = p; return o;
}
size_t mbsrtowcs(wchar_t *d, const char **s, size_t n, mbstate_t *m) { return mbsnrtowcs(d, s, strlen(*s) + 1, n, m); }
size_t mbstowcs(wchar_t *d, const char *s, size_t n) { return mbsrtowcs(d, &s, n, 0); }
size_t wcsnrtombs(char *d, const wchar_t **s, size_t k, size_t n, mbstate_t *m)
{
    size_t o = 0; const wchar_t *p = *s;
    for (; k; k--, p++) { char t[4]; size_t r = wcrtomb(t, *p, m); if (r == (size_t)-1) return r; if (d && o + r > n) break; if (d) memcpy(d + o, t, r); if (!*p) { if (d) *s = 0; return o; } o += r; }
    if (d) *s = p; return o;
}
size_t wcsrtombs(char *d, const wchar_t **s, size_t n, mbstate_t *m) { return wcsnrtombs(d, s, (size_t)-1, n, m); }
size_t wcstombs(char *d, const wchar_t *s, size_t n) { return wcsrtombs(d, &s, n, 0); }
wint_t btowc(int c) { return c >= 0 && c < 128 ? (wint_t)c : WEOF; }
int wctob(wint_t c) { return c < 128 ? (int)c : EOF; }
size_t wcslen(const wchar_t *s) { size_t n = 0; while (s[n]) n++; return n; }
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) { return memcpy(d, s, n * sizeof(wchar_t)); }
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) { return memmove(d, s, n * sizeof(wchar_t)); }
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n) { for (size_t i = 0; i < n; i++) d[i] = c; return d; }
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) { for (; n; n--, a++, b++) if (*a != *b) return *a < *b ? -1 : 1; return 0; }
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) { for (; n; n--, s++) if (*s == c) return (wchar_t *)s; return 0; }

/* ---------- математика C99 ---------- */
double logb(double x) { int e; if (x == 0) return -INFINITY; if (isinf(x)) return INFINITY; if (isnan(x)) return x; frexp(x, &e); return e - 1; }
int ilogb(double x) { return x == 0 ? FP_ILOGB0 : isnan(x) || isinf(x) ? FP_ILOGBNAN : (int)logb(x); }
double scalbn(double x, int e) { return ldexp(x, e); }
double scalbln(double x, long e) { return ldexp(x, (int)e); }
double exp2(double x) { return pow(2, x); }
double log1p(double x) { double u = 1 + x; return u == 1 ? x : log(u) * x / (u - 1); }
double expm1(double x) { double u = exp(x); if (u == 1) return x; if (isinf(u)) return u; double y = u - 1; return y == -1 ? -1 : y * x / log(u); }
double cbrt(double x) { if (x == 0 || isinf(x) || isnan(x)) return x; double a = fabs(x), r = exp(log(a) / 3); r -= (r * r * r - a) / (3 * r * r); return x < 0 ? -r : r; }
double hypot(double x, double y) { x = fabs(x); y = fabs(y); if (isinf(x) || isinf(y)) return INFINITY; double m = x > y ? x : y, n = x > y ? y : x; if (m == 0) return 0; n /= m; return m * sqrt(1 + n * n); }
double asinh(double x) { double a = fabs(x), r = log1p(a + a * a / (1 + sqrt(1 + a * a))); return x < 0 ? -r : r; }
double acosh(double x) { return x < 1 ? NAN : log(x + sqrt((x - 1) * (x + 1))); }
double atanh(double x) { return 0.5 * log1p(2 * x / (1 - x)); }
double fdim(double x, double y) { return isnan(x) ? x : isnan(y) ? y : x > y ? x - y : 0; }
double fmax(double x, double y) { return isnan(x) ? y : isnan(y) ? x : x > y ? x : y; }
double fmin(double x, double y) { return isnan(x) ? y : isnan(y) ? x : x < y ? x : y; }
double fma(double x, double y, double z) { return (double)((long double)x * y + z); }
double remquo(double x, double y, int *q) { double n = nearbyint(x / y); *q = (int)fmod(n, 8); return x - n * y; }
double remainder(double x, double y) { int q; return remquo(x, y, &q); }
double nextafter(double x, double y)
{
    union { double d; long long i; } u = { x }; if (isnan(x) || isnan(y)) return NAN; if (x == y) return y;
    if (x == 0) { u.i = 1; return y > 0 ? u.d : -u.d; }
    if ((x < y) == (x > 0)) u.i++; else u.i--; return u.d;
}
double nexttoward(double x, long double y) { return nextafter(x, (double)y); }
long lround(double x) { return (long)round(x); }
long long llround(double x) { return (long long)round(x); }
long long llrint(double x) { return (long long)rint(x); }
static double lg(double x)                                   /* ln Г(x), x > 0 (Ланцош) */
{
    static const double g[9] = { 0.99999999999980993, 676.5203681218851, -1259.1392167224028, 771.32342877765313, -176.61502916214059, 12.507343278686905, -0.13857109526572012, 9.9843695780195716e-6, 1.5056327351493116e-7 };
    x -= 1; double a = g[0], t = x + 7.5; for (int i = 1; i < 9; i++) a += g[i] / (x + i);
    return 0.91893853320467274 + (x + 0.5) * log(t) - t + log(a);
}
double lgamma(double x) { if (x <= 0 && x == floor(x)) return INFINITY; return x < 0.5 ? log(M_PI / fabs(sin(M_PI * x))) - lg(1 - x) : lg(x); }
double tgamma(double x) { if (x == floor(x)) { if (x <= 0) return NAN; if (x < 171) { double r = 1; for (int i = 2; i < (int)x; i++) r *= i; return r; } } return x < 0.5 ? M_PI / (sin(M_PI * x) * tgamma(1 - x)) : exp(lg(x)); }
double erf(double x)
{
    double a = fabs(x), r; if (isnan(x)) return x; if (a > 6) return x < 0 ? -1 : 1;
    if (a < 2.5) { double t = a, s = a; for (int n = 1; n < 80; n++) { t *= -a * a / n; s += t / (2 * n + 1); } r = s * 1.1283791670955126; }
    else { double f = 0; for (int k = 60; k; k--) f = k / 2.0 / (a + f); r = 1 - exp(-a * a) / ((a + f) * 1.7724538509055160); }
    return x < 0 ? -r : r;
}
double erfc(double x) { if (x > 2.5) { double f = 0; for (int k = 60; k; k--) f = k / 2.0 / (x + f); return exp(-x * x) / ((x + f) * 1.7724538509055160); } return 1 - erf(x); }
#include "mathgen.inc"
