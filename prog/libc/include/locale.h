#ifndef _LOCALE_H
#define _LOCALE_H
struct lconv { char *decimal_point; };
#define LC_ALL 0
#define LC_COLLATE 1
#define LC_CTYPE 2
#define LC_MONETARY 3
#define LC_NUMERIC 4
#define LC_TIME 5
char *setlocale(int cat, const char *loc);
struct lconv *localeconv(void);
#endif
