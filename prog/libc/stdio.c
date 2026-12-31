/* rlibc: stdio — файлы (FILE), printf и scanf */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

struct _FILE { int fd, eof, err, ungot, wr; char *wbuf; int wn; char *rbuf; int rpos, rlen; };   /* rbuf — чтение кусками по 4 КБ (с 2.8) */
static FILE fstd[3] = { { 0, 0, 0, -1, 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, -1, 1, 0, 0, 0, 0, 0 }, { 2, 0, 0, -1, 1, 0, 0, 0, 0, 0 } };
#define RBUF 4096
static int refill(FILE *f)
{
    if (!f->rbuf) { f->rbuf = malloc(RBUF); if (!f->rbuf) return -1; }
    int r = read(f->fd, f->rbuf, RBUF);
    if (r <= 0) { if (r < 0) f->err = 1; else f->eof = 1; f->rpos = f->rlen = 0; return -1; }
    f->rpos = 0; f->rlen = r;
    return r;
}
FILE *stdin = &fstd[0], *stdout = &fstd[1], *stderr = &fstd[2];
static char outbuf[512];
static int outn;

void stdio_init(void) { }
static void out_flush(void) { if (outn) { write(1, outbuf, outn); outn = 0; } }

FILE *fopen(const char *path, const char *mode)
{
    int fl = O_RDONLY;
    if (mode[0] == 'w') fl = O_WRONLY | O_CREAT | O_TRUNC;
    else if (mode[0] == 'a') fl = O_WRONLY | O_APPEND;
    else if (strchr(mode, '+')) fl = O_RDONLY;
    int fd = open(path, fl);
    if (fd < 0) return 0;
    FILE *f = calloc(1, sizeof(FILE));
    if (!f) { close(fd); return 0; }
    f->fd = fd; f->ungot = -1; f->wr = mode[0] != 'r';
    return f;
}
FILE *fdopen(int fd, const char *mode)
{
    if (fd < 0) return 0;
    FILE *f = calloc(1, sizeof(FILE));
    if (!f) return 0;
    f->fd = fd; f->ungot = -1; f->wr = mode[0] != 'r';
    return f;
}
FILE *freopen(const char *path, const char *mode, FILE *f) { if (f && f->fd > 2) fclose(f); return fopen(path, mode); }
int fclose(FILE *f)
{
    if (!f) return EOF;
    if (f->fd <= 2) { fflush(f); return 0; }
    int r = close(f->fd);
    free(f->rbuf);
    free(f);
    return r ? EOF : 0;
}
int fflush(FILE *f) { if (!f || f == stdout || f == stderr) out_flush(); return 0; }
size_t fread(void *p, size_t sz, size_t n, FILE *f)
{
    size_t want = sz * n, got = 0;
    if (!want) return 0;
    char *d = p;
    if (f->ungot >= 0) { *d++ = f->ungot; f->ungot = -1; got = 1; }
    if (f == stdin) {
        while (got < want) { int c = fgetc(f); if (c == EOF) break; ((char *)p)[got++] = c; }
        return got / sz;
    }
    if (f->rpos < f->rlen) {                          /* сначала — что уже в буфере */
        int k = f->rlen - f->rpos; if ((size_t)k > want - got) k = want - got;
        memcpy((char *)p + got, f->rbuf + f->rpos, k); f->rpos += k; got += k;
    }
    while (got < want) {
        if (want - got < RBUF && !f->wr) {            /* мелкое — через буфер */
            if (refill(f) < 0) break;
            int k = f->rlen; if ((size_t)k > want - got) k = want - got;
            memcpy((char *)p + got, f->rbuf, k); f->rpos = k; got += k;
            continue;
        }
        int r = read(f->fd, (char *)p + got, want - got);
        if (r <= 0) { if (r < 0) f->err = 1; else f->eof = 1; break; }
        got += r;
    }
    return got / sz;
}
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f)
{
    size_t t = sz * n;
    if (f == stdout || f == stderr) {
        const char *s = p;
        static int col;                                     /* табуляция — пробелами до следующего столбца, кратного 8 */
        for (size_t i = 0; i < t; i++) {
            if (s[i] == '\t') { do { outbuf[outn++] = ' '; col++; if (outn == sizeof(outbuf)) out_flush(); } while (col % 8); continue; }
            outbuf[outn++] = s[i];
            col = s[i] == '\n' || s[i] == '\r' ? 0 : col + 1;
            if (s[i] == '\n' || outn == sizeof(outbuf)) out_flush();
        }
        if (f == stderr) out_flush();
        return n;
    }
    int r = write(f->fd, p, t);
    if (r < 0) { f->err = 1; return 0; }
    return sz ? r / sz : 0;
}
int fseek(FILE *f, long off, int whence)
{
    if (whence == SEEK_CUR) off -= (f->rlen - f->rpos) + (f->ungot >= 0);   /* буфер вперёд прочитан */
    f->ungot = -1; f->eof = 0; f->rpos = f->rlen = 0;
    return lseek(f->fd, off, whence) < 0 ? -1 : 0;
}
long ftell(FILE *f) { return lseek(f->fd, 0, SEEK_CUR) - (f->rlen - f->rpos) - (f->ungot >= 0); }
void rewind(FILE *f) { fseek(f, 0, SEEK_SET); f->err = 0; }
int fgetpos(FILE *f, fpos_t *p) { *p = ftell(f); return 0; }
int fsetpos(FILE *f, const fpos_t *p) { return fseek(f, *p, SEEK_SET); }
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->err; }
void clearerr(FILE *f) { f->eof = f->err = 0; }
int fileno(FILE *f) { return f->fd; }
int setvbuf(FILE *f, char *b, int m, size_t s) { (void)f; (void)b; (void)m; (void)s; return 0; }
void setbuf(FILE *f, char *b) { (void)f; (void)b; }
FILE *tmpfile(void) { return 0; }
char *tmpnam(char *s) { static char b[L_tmpnam] = "/tmp.tmp"; if (s) { strcpy(s, b); return s; } return b; }

/* клавиатура: строка с эхом, Backspace — стереть */
static char line[256];
static int lpos, llen;
static int piped = -1;                                 /* -1 — ещё не знаем; 1 — вход из канала или файла (prog < file) */
int rx_stdin(char *b, int n);
static int stdin_getc(void)
{
    if (lpos >= llen && piped) {
        int r = rx_stdin(line, sizeof(line));          /* -1 — канала нет: клавиатура */
        if (r >= 0) { piped = 1; if (r == 0) return EOF; llen = r; lpos = 0; return (unsigned char)line[lpos++]; }
        piped = 0;
    }
    if (lpos >= llen) {
        out_flush();
        llen = lpos = 0;
        for (;;) {
            int c = read(0, 0, 0);
            if (c == '\r') c = '\n';
            if (c == '\b' || c == 127) { if (llen) { llen--; write(1, "\b \b", 3); } continue; }
            if (c == 4 && !llen) return EOF;                  /* Ctrl+D — конец ввода */
            if ((c < 32 && c != '\n') || c > 255) continue;
            if (llen < 254) { line[llen++] = c; char ch = c; write(1, &ch, 1); }
            if (c == '\n') break;
        }
    }
    return (unsigned char)line[lpos++];
}
int fgetc(FILE *f)
{
    if (f->ungot >= 0) { int c = f->ungot; f->ungot = -1; return c; }
    if (f == stdin) return stdin_getc();
    if (f->rpos < f->rlen) return (unsigned char)f->rbuf[f->rpos++];
    if (f->wr) { unsigned char c; int r = read(f->fd, &c, 1); if (r <= 0) { if (r < 0) f->err = 1; else f->eof = 1; return EOF; } return c; }
    if (refill(f) < 0) return EOF;
    return (unsigned char)f->rbuf[f->rpos++];
}
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }
int ungetc(int c, FILE *f) { if (c == EOF) return EOF; f->ungot = c; f->eof = 0; return c; }
char *fgets(char *s, int n, FILE *f)
{
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(f);
        if (c == EOF) break;
        s[i++] = c;
        if (c == '\n') break;
    }
    if (!i) return 0;
    s[i] = 0;
    return s;
}
int fputc(int c, FILE *f) { unsigned char ch = c; return fwrite(&ch, 1, 1, f) == 1 ? c : EOF; }
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }
int fputs(const char *s, FILE *f) { size_t l = strlen(s); return fwrite(s, 1, l, f) == l ? 0 : EOF; }
int puts(const char *s) { fputs(s, stdout); return putchar('\n'); }
void perror(const char *s) { if (s && *s) fprintf(stderr, "%s: ", s); fprintf(stderr, "%s\n", strerror(errno)); }

/* ---------- printf ---------- */
#ifdef RX_EXE
int rx_wide;                                               /* wprintf: %s — широкая строка */
int rx_w2u(const unsigned short *w, int n, char *o);       /* UTF-16 -> UTF-8 (win.c) */
#endif
struct sink { char *p; size_t n, len; FILE *f; };
static void emit(struct sink *k, char c)
{
    if (k->f) { fputc(c, k->f); k->len++; return; }
    if (k->len + 1 < k->n) k->p[k->len] = c;
    k->len++;
}
static void emit_str(struct sink *k, const char *s, int len, int width, int left, char pad)
{
    int fill = width > len ? width - len : 0;
    if (!left) while (fill--) emit(k, pad);
    for (int i = 0; i < len; i++) emit(k, s[i]);
    if (left) while (fill-- > 0) emit(k, ' ');
}
static int fmt_double(char *b, double v, int prec, char conv, int alt)
{
    int n = 0;
    if (v != v) return sprintf(b, "nan");
    if (v < 0) { b[n++] = '-'; v = -v; }
    if (v > 1e300) { strcpy(b + n, "inf"); return n + 3; }
    if (prec < 0) prec = 6;
    int ex = 0;
    if (conv == 'g' || conv == 'G') {
        if (prec == 0) prec = 1;
        double t = v; int e = 0;
        if (t != 0) { while (t >= 10) { t /= 10; e++; } while (t < 1) { t *= 10; e--; } }
        if (e < -4 || e >= prec) { conv = conv == 'g' ? 'e' : 'E'; prec--; }
        else { conv = 'f'; prec = prec - 1 - e; }
        alt = alt ? 1 : 2;                                  /* 2: убрать хвостовые нули */
    }
    if (conv == 'e' || conv == 'E') {
        if (v != 0) { while (v >= 10) { v /= 10; ex++; } while (v < 1) { v *= 10; ex--; } }
    }
    double r = 0.5; for (int i = 0; i < prec; i++) r /= 10;
    v += r;
    if ((conv == 'e' || conv == 'E') && v >= 10) { v /= 10; ex++; }
    unsigned long long ip = (unsigned long long)v;
    double fp = v - (double)ip;
    char tmp[32]; int t = 0;
    do { tmp[t++] = '0' + ip % 10; ip /= 10; } while (ip);
    while (t) b[n++] = tmp[--t];
    if (prec > 0 || alt == 1) {
        b[n++] = '.';
        for (int i = 0; i < prec; i++) { fp *= 10; int d = (int)fp; b[n++] = '0' + d; fp -= d; }
    }
    if (alt == 2 && strchr(b, '.')) { while (b[n - 1] == '0') n--; if (b[n - 1] == '.') n--; }
    if (conv == 'e' || conv == 'E') n += sprintf(b + n, "%c%c%02d", conv, ex < 0 ? '-' : '+', ex < 0 ? -ex : ex);
    b[n] = 0;
    return n;
}
static int vformat(struct sink *k, const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        if (*fmt != '%') { emit(k, *fmt); continue; }
        fmt++;
        int left = 0, plus = 0, space = 0, alt = 0, width = 0, prec = -1, lng = 0;
#ifdef RX_EXE
        int hh = 0;
#endif
        char pad = ' ';
        int ldbl = 0;                                      /* (4.7) %Lf — long double (C++) */
        for (;; fmt++) {
            if (*fmt == '-') left = 1; else if (*fmt == '+') plus = 1; else if (*fmt == ' ') space = 1;
            else if (*fmt == '#') alt = 1; else if (*fmt == '0') pad = '0'; else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } fmt++; }
        else while (isdigit((unsigned char)*fmt)) width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') { fmt++; prec = 0; if (*fmt == '*') { prec = va_arg(ap, int); fmt++; } else while (isdigit((unsigned char)*fmt)) prec = prec * 10 + (*fmt++ - '0'); }
        for (;; fmt++) {
#ifdef RX_EXE                                               /* (4.6) printf как у Windows: %I64d, %ls, %S */
            if (*fmt == 'I') { if (fmt[1] == '6' && fmt[2] == '4') { lng = 2; fmt += 2; } else if (fmt[1] == '3' && fmt[2] == '2') fmt += 2; continue; }
            if (*fmt == 'h') { hh = 1; continue; }
            if (*fmt == 'w') { lng = 1; continue; }
#endif
            if (*fmt == 'l') lng++; else if (*fmt == 'h') ; else if (*fmt == 'z' || *fmt == 't' || *fmt == 'j') lng = *fmt == 'j' ? 2 : lng; else if (*fmt == 'L') { lng = 2; ldbl = 1; } else break;
        }
        if (left) pad = ' ';
        if (prec > 200) prec = 200;                         /* (4.6) "%.900f" переполнял buf */
        char buf[400]; int n = 0;
        switch (*fmt) {
        case 'd': case 'i': {
            long long v = lng >= 2 ? va_arg(ap, long long) : lng ? va_arg(ap, long) : va_arg(ap, int);
            unsigned long long u = v < 0 ? -(unsigned long long)v : (unsigned long long)v;
            char t[208]; int m = 0;
            do { t[m++] = '0' + u % 10; u /= 10; } while (u);
            while (m < prec) t[m++] = '0';
            if (v < 0) buf[n++] = '-'; else if (plus) buf[n++] = '+'; else if (space) buf[n++] = ' ';
            if (pad == '0' && n && width) { emit(k, buf[0]); n = 0; width--; }
            while (m) buf[n++] = t[--m];
            emit_str(k, buf, n, width, left, prec >= 0 ? ' ' : pad);
            break; }
        case 'u': case 'x': case 'X': case 'o': case 'p': {
            unsigned long long u;
            int base = *fmt == 'o' ? 8 : *fmt == 'u' ? 10 : 16;
            if (*fmt == 'p') { u = (unsigned)va_arg(ap, void *); buf[n++] = '0'; buf[n++] = 'x'; }
            else u = lng >= 2 ? va_arg(ap, unsigned long long) : lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            if (alt && *fmt == 'x' && u) { buf[n++] = '0'; buf[n++] = 'x'; }
            char t[208]; int m = 0;
            const char *dg = *fmt == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            do { t[m++] = dg[u % base]; u /= base; } while (u);
            while (m < prec) t[m++] = '0';
            while (m) buf[n++] = t[--m];
            emit_str(k, buf, n, width, left, prec >= 0 ? ' ' : pad);
            break; }
#ifdef RX_EXE
        case 'C': case 'S': case 'c': case 's': {
            int big = *fmt == 'C' || *fmt == 'S', wide = hh ? 0 : lng ? 1 : big ? !rx_wide : rx_wide;
            unsigned short one[2] = { 0, 0 };
            const void *p;
            if (*fmt == 'c' || *fmt == 'C') { one[0] = (unsigned short)va_arg(ap, int); if (!wide) one[0] &= 0xFF; p = one; if (prec < 1) prec = 1; }
            else p = va_arg(ap, const void *);
            if (!p) { p = "(null)"; wide = 0; }
            if (wide) {
                const unsigned short *w = p; int l = 0;
                while ((prec < 0 || l < prec) && w[l]) l++;
                char *u = malloc(l * 3 + 1);
                if (!u) break;
                int b = rx_w2u(w, l, u);
                emit_str(k, u, b, width, left, ' ');
                free(u);
            } else emit_str(k, p, p == (void *)one ? 1 : prec >= 0 ? (int)strnlen(p, prec) : (int)strlen(p), width, left, ' ');
            break; }
#else
        case 'c': buf[0] = (char)va_arg(ap, int); emit_str(k, buf, 1, width, left, ' '); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int l = prec >= 0 ? (int)strnlen(s, prec) : (int)strlen(s);
            emit_str(k, s, l, width, left, ' ');
            break; }
#endif
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            double v = ldbl ? (double)va_arg(ap, long double) : va_arg(ap, double);
            int m = 0;
            if (plus && v >= 0) buf[m++] = '+'; else if (space && v >= 0) buf[m++] = ' ';
            m += fmt_double(buf + m, v, prec, *fmt == 'F' ? 'f' : *fmt, alt);
            emit_str(k, buf, m, width, left, pad);
            break; }
        case 'n': *va_arg(ap, int *) = k->len; break;
        case '%': emit(k, '%'); break;
        default: emit(k, '%'); emit(k, *fmt); if (!*fmt) return k->len; break;
        }
    }
    return k->len;
}
int vsnprintf(char *s, size_t n, const char *fmt, va_list ap)
{
    struct sink k = { s, n, 0, 0 };
    vformat(&k, fmt, ap);
    if (n) s[k.len < n ? k.len : n - 1] = 0;
    return k.len;
}
int vsprintf(char *s, const char *fmt, va_list ap) { return vsnprintf(s, 1 << 30, fmt, ap); }
int vfprintf(FILE *f, const char *fmt, va_list ap) { struct sink k = { 0, 0, 0, f }; return vformat(&k, fmt, ap); }
int vprintf(const char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }
int snprintf(char *s, size_t n, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsnprintf(s, n, fmt, ap); va_end(ap); return r; }
int sprintf(char *s, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsprintf(s, fmt, ap); va_end(ap); return r; }
int fprintf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(f, fmt, ap); va_end(ap); return r; }
int printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(stdout, fmt, ap); va_end(ap); return r; }

/* ---------- scanf (основное: %d %i %u %x %o %s %c %f %[...] %n) ---------- */
int vsscanf(const char *s, const char *fmt, va_list ap)
{
    int got = 0;
    const char *start = s;
    for (; *fmt; fmt++) {
        if (isspace((unsigned char)*fmt)) { while (isspace((unsigned char)*s)) s++; continue; }
        if (*fmt != '%') { if (*s != *fmt) return got; s++; continue; }
        fmt++;
        int skip = 0, width = 0, lng = 0;
        if (*fmt == '*') { skip = 1; fmt++; }
        while (isdigit((unsigned char)*fmt)) width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'L') { if (*fmt != 'h') lng++; fmt++; }
        if (*fmt == '%') { if (*s != '%') return got; s++; continue; }
        if (*fmt == 'n') { if (!skip) *va_arg(ap, int *) = s - start; continue; }
        if (*fmt != 'c' && *fmt != '[') while (isspace((unsigned char)*s)) s++;
        if (!*s) return got ? got : EOF;
        char *e;
        switch (*fmt) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
            int base = *fmt == 'd' || *fmt == 'u' ? 10 : *fmt == 'i' ? 0 : *fmt == 'o' ? 8 : 16;
            long long v = strtoll(s, &e, base);
            if (e == s) return got;
            s = e;
            if (!skip) { if (lng >= 2) *va_arg(ap, long long *) = v; else if (lng) *va_arg(ap, long *) = v; else *va_arg(ap, int *) = v; got++; }
            break; }
        case 'f': case 'e': case 'g': case 'E': case 'G': {
            double v = strtod(s, &e);
            if (e == s) return got;
            s = e;
            if (!skip) { if (lng) *va_arg(ap, double *) = v; else *va_arg(ap, float *) = v; got++; }
            break; }
        case 's': {
            char *d = skip ? 0 : va_arg(ap, char *);
            int n = 0;
            while (*s && !isspace((unsigned char)*s) && (!width || n < width)) { if (d) d[n] = *s; n++; s++; }
            if (d) { d[n] = 0; got++; }
            break; }
        case 'c': {
            char *d = skip ? 0 : va_arg(ap, char *);
            int n = width ? width : 1;
            for (int i = 0; i < n && *s; i++, s++) if (d) d[i] = *s;
            if (d) got++;
            break; }
        case '[': {
            fmt++;
            int neg = *fmt == '^';
            if (neg) fmt++;
            const char *set = fmt;
            while (*fmt && (*fmt != ']' || fmt == set)) fmt++;
            int setlen = fmt - set;
            char *d = skip ? 0 : va_arg(ap, char *);
            int n = 0;
            while (*s && (!width || n < width)) {
                int in = memchr(set, *s, setlen) != 0;
                if (in == neg) break;
                if (d) d[n] = *s;
                n++; s++;
            }
            if (!n) return got;
            if (d) { d[n] = 0; got++; }
            break; }
        default: return got;
        }
    }
    return got;
}
int sscanf(const char *s, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsscanf(s, fmt, ap); va_end(ap); return r; }
int fscanf(FILE *f, const char *fmt, ...)
{
    char b[512];
    if (!fgets(b, sizeof(b), f)) return EOF;
    va_list ap; va_start(ap, fmt); int r = vsscanf(b, fmt, ap); va_end(ap); return r;
}
int scanf(const char *fmt, ...)
{
    char b[256];
    if (!fgets(b, sizeof(b), stdin)) return EOF;
    va_list ap; va_start(ap, fmt); int r = vsscanf(b, fmt, ap); va_end(ap); return r;
}

/* getline/getdelim (POSIX, с 2.8): строка целиком, буфер растёт сам */
ssize_t getdelim(char **lp, size_t *n, int delim, FILE *f)
{
    if (!lp || !n) return -1;
    if (!*lp || !*n) { *n = 128; *lp = malloc(*n); if (!*lp) return -1; }
    size_t k = 0;
    for (;;) {
        int c = fgetc(f);
        if (c == EOF) { if (!k) return -1; break; }
        if (k + 2 > *n) { size_t nn = *n * 2; char *p = realloc(*lp, nn); if (!p) return -1; *lp = p; *n = nn; }
        (*lp)[k++] = (char)c;
        if (c == delim) break;
    }
    (*lp)[k] = 0;
    return (ssize_t)k;
}
ssize_t getline(char **lp, size_t *n, FILE *f) { return getdelim(lp, n, '\n', f); }
