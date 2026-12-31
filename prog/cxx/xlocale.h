/* функции "с локалью" для libc++: локаль в Runix одна */
#ifndef RX_XLOCALE_H
#define RX_XLOCALE_H
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <locale.h>
extern "C" {
size_t mbrtowc(wchar_t *w, const char *s, size_t n, mbstate_t *m); size_t wcrtomb(char *s, wchar_t w, mbstate_t *m); size_t mbrlen(const char *s, size_t n, mbstate_t *m);
size_t mbsrtowcs(wchar_t *d, const char **s, size_t n, mbstate_t *m); size_t mbsnrtowcs(wchar_t *d, const char **s, size_t k, size_t n, mbstate_t *m); size_t wcsnrtombs(char *d, const wchar_t **s, size_t k, size_t n, mbstate_t *m);
int btowc(int c); int wctob(int c);
#define RX_L1(f) static inline int f##_l(int c, locale_t) { return f(c); }
RX_L1(isalnum) RX_L1(isalpha) RX_L1(isblank) RX_L1(iscntrl) RX_L1(isdigit) RX_L1(isgraph) RX_L1(islower) RX_L1(isprint) RX_L1(ispunct) RX_L1(isspace) RX_L1(isupper) RX_L1(isxdigit) RX_L1(toupper) RX_L1(tolower)
static inline long long strtoll_l(const char *s, char **e, int b, locale_t) { return strtoll(s, e, b); }
static inline unsigned long long strtoull_l(const char *s, char **e, int b, locale_t) { return strtoull(s, e, b); }
static inline float strtof_l(const char *s, char **e, locale_t) { return strtof(s, e); }
static inline double strtod_l(const char *s, char **e, locale_t) { return strtod(s, e); }
static inline long double strtold_l(const char *s, char **e, locale_t) { return strtold(s, e); }
static inline int strcoll_l(const char *a, const char *b, locale_t) { return strcoll(a, b); }
static inline size_t strxfrm_l(char *d, const char *s, size_t n, locale_t) { return strxfrm(d, s, n); }
static inline size_t strftime_l(char *s, size_t n, const char *f, const struct tm *t, locale_t) { return strftime(s, n, f, t); }
}
#endif
