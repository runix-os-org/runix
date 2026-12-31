#include_next <stdio.h>
#ifndef RX_STDIO_H
#define RX_STDIO_H
int vfscanf(FILE *f, const char *fmt, va_list ap);
static inline int fseeko(FILE *f, long o, int w) { return fseek(f, o, w); }
static inline long ftello(FILE *f) { return ftell(f); }
int vscanf(const char *fmt, va_list ap);
int vasprintf(char **o, const char *fmt, va_list ap);
int asprintf(char **o, const char *fmt, ...);
#endif
