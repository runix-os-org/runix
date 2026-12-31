#include_next <locale.h>
#ifndef RX_LOCALE_H
#define RX_LOCALE_H
#define LC_MESSAGES 6
#define LC_COLLATE_MASK 2
#define LC_CTYPE_MASK 4
#define LC_MONETARY_MASK 8
#define LC_NUMERIC_MASK 16
#define LC_TIME_MASK 32
#define LC_MESSAGES_MASK 64
#define LC_ALL_MASK 126
typedef struct rx_locale *locale_t;
#define LC_GLOBAL_LOCALE ((locale_t)-1)
locale_t newlocale(int mask, const char *name, locale_t base);
locale_t uselocale(locale_t l);
void freelocale(locale_t l);
#endif
