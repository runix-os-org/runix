#include_next <inttypes.h>
#ifndef RX_INTTYPES_H
#define RX_INTTYPES_H
#ifndef PRIxPTR
#define PRIxPTR "lx"
#define PRIuPTR "lu"
#define PRIdPTR "ld"
#endif
#define PRId8 "d"
#define PRId16 "d"
#define PRIu8 "u"
#define PRIu16 "u"
#define PRIX64 "llX"
typedef struct { intmax_t quot, rem; } imaxdiv_t;
intmax_t imaxabs(intmax_t x); imaxdiv_t imaxdiv(intmax_t a, intmax_t b);
intmax_t strtoimax(const char *s, char **e, int b); uintmax_t strtoumax(const char *s, char **e, int b);
#endif
