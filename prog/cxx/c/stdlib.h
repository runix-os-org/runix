#include_next <stdlib.h>
#ifndef RX_STDLIB_H
#define RX_STDLIB_H
#include <alloca.h>
typedef struct { long long quot, rem; } lldiv_t;
lldiv_t lldiv(long long a, long long b);
void *aligned_alloc(size_t al, size_t n);
int posix_memalign(void **p, size_t al, size_t n);
int at_quick_exit(void (*f)(void));
void quick_exit(int code) __attribute__((noreturn));
int mblen(const char *s, size_t n);
int mbtowc(wchar_t *w, const char *s, size_t n);
int wctomb(char *s, wchar_t w);
size_t mbstowcs(wchar_t *d, const char *s, size_t n);
size_t wcstombs(char *d, const wchar_t *s, size_t n);
#endif
