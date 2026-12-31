#pragma once
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
typedef __WINT_TYPE__ wint_t;
#include <bits/types/mbstate_t.h>
#ifndef WEOF
#define WEOF ((wint_t)-1)
#endif
size_t wcslen(const wchar_t *s);
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n); wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n); int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n);
size_t mbrtowc(wchar_t *w, const char *s, size_t n, mbstate_t *m); size_t wcrtomb(char *s, wchar_t w, mbstate_t *m);
size_t mbrlen(const char *s, size_t n, mbstate_t *m); int mbsinit(const mbstate_t *m);
size_t mbsrtowcs(wchar_t *d, const char **s, size_t n, mbstate_t *m); size_t wcsrtombs(char *d, const wchar_t **s, size_t n, mbstate_t *m);
size_t mbsnrtowcs(wchar_t *d, const char **s, size_t k, size_t n, mbstate_t *m); size_t wcsnrtombs(char *d, const wchar_t **s, size_t k, size_t n, mbstate_t *m);
wint_t btowc(int c); int wctob(wint_t c);
