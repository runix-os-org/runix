/* rlibc — маленькая библиотека C для программ Runix, перенесённых с Unix */
#ifndef _STDIO_H
#define _STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct _FILE FILE;
typedef long fpos_t;
extern FILE *stdin, *stdout, *stderr;
#define EOF (-1)
#define BUFSIZ 1024
#define FILENAME_MAX 128
#define FOPEN_MAX 8
#define L_tmpnam 32
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#include <sys/types.h>
#ifndef RX_NO_GETLINE                 /* (у gnuchess своя переменная getline) */
ssize_t getline(char **lineptr, size_t *n, FILE *f);
#endif
ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *f);
#endif
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
FILE *fopen(const char *path, const char *mode);
FILE *freopen(const char *path, const char *mode, FILE *f);
int fclose(FILE *f);
size_t fread(void *p, size_t sz, size_t n, FILE *f);
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f);
int fseek(FILE *f, long off, int whence);
long ftell(FILE *f);
void rewind(FILE *f);
int fgetpos(FILE *f, fpos_t *p);
int fsetpos(FILE *f, const fpos_t *p);
int feof(FILE *f);
int ferror(FILE *f);
void clearerr(FILE *f);
int fflush(FILE *f);
int fgetc(FILE *f);
int getc(FILE *f);
int getchar(void);
int ungetc(int c, FILE *f);
char *fgets(char *s, int n, FILE *f);
int fputc(int c, FILE *f);
int putc(int c, FILE *f);
int putchar(int c);
int fputs(const char *s, FILE *f);
int puts(const char *s);
int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *s, const char *fmt, ...);
int snprintf(char *s, size_t n, const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);
int vfprintf(FILE *f, const char *fmt, va_list ap);
int vsprintf(char *s, const char *fmt, va_list ap);
int vsnprintf(char *s, size_t n, const char *fmt, va_list ap);
int sscanf(const char *s, const char *fmt, ...);
int vsscanf(const char *s, const char *fmt, va_list ap);
int fscanf(FILE *f, const char *fmt, ...);
int scanf(const char *fmt, ...);
int remove(const char *path);
int rename(const char *a, const char *b);
void perror(const char *s);
int setvbuf(FILE *f, char *buf, int mode, size_t size);
void setbuf(FILE *f, char *buf);
FILE *tmpfile(void);
FILE *popen(const char *cmd, const char *mode);   /* (с 3.0) только "r" */
int pclose(FILE *f);
char *tmpnam(char *s);
int fileno(FILE *f);
FILE *fdopen(int fd, const char *mode);
#include <sys/types.h>
#ifndef RX_NO_GETLINE                 /* (у gnuchess своя переменная getline) */
ssize_t getline(char **lineptr, size_t *n, FILE *f);
#endif
ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *f);
#endif
