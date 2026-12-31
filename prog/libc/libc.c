/* ============================================================
   rlibc — маленькая библиотека C для программ Runix, перенесённых
   с Unix (Doom, Lua и других). Всё поверх системных вызовов Runix:
   файлы — open/read/write/lseek/close (26..30), время — 35,
   кадр в окно — 36 (prog.c). Память (malloc) — от конца программы
   до верха её памяти (системный вызов 37), минус стек.
   ============================================================ */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <sys/statvfs.h>
#include <signal.h>
#include <locale.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <runix.h>

int errno;

static inline int sys(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
enum { S_EXIT = 1, S_PUTC, S_PUTS, S_GETKEY, S_KEY_READY, S_SLEEP, S_TICKS, S_TIME = 14,
       S_GFX_SIZE = 17, S_NOTE = 21, S_KEY_HELD = 25,
       S_OPEN = 26, S_CLOSE, S_READ, S_WRITE, S_LSEEK, S_STAT, S_UNLINK, S_MKDIR, S_RENAME, S_MS, S_FB, S_MEMTOP, S_LISTDIR };

/* ---------- особое Runix ---------- */
int rx_fb(const void *pix, int w, int h, const unsigned char *pal) { return sys(S_FB, (int)pix, w | (h << 16), (int)pal); }
int rx_key_held(int sc) { return sys(S_KEY_HELD, sc, 0, 0); }
int rx_getkey_nowait(void) { return sys(S_KEY_READY, 0, 0, 0) ? sys(S_GETKEY, 0, 0, 0) : -1; }
unsigned rx_ms(void) { return (unsigned)sys(S_MS, 0, 0, 0); }
void rx_sleep(int ms) { sys(S_SLEEP, ms, 0, 0); }
int rx_in_window(void) { return sys(S_GFX_SIZE, 0, 0, 0) != 0; }
int rx_note(int f, int ms) { return sys(S_NOTE, f, ms, 0); }
int rx_pcm(const short *lr, int frames) { return sys(39, (int)lr, frames, 0); }
/* (4.3) для программ с окном-кадром (редакторы): мышь там, где она сейчас, и щелчки; язык; "собери и запусти" */
int rx_mouse_at(int *x, int *y)                 /* кнопки (1 левая, 2 правая) | 8 — над окном; -1 — окно не сверху */
{
    unsigned m = sys(18, 1, 0, 0);
    if (!(m & 0x80000000u)) return -1;
    *x = m & 0xFFF; *y = (m >> 12) & 0xFFF;
    return ((m >> 24) & 7) | ((m >> 27) & 1) << 3;
}
int rx_click(int *x, int *y)                    /* 0 — не было, 1 — левой, 2 — правой */
{
    unsigned m = sys(18, 0, 0, 0);
    if (!(m & 0x80000000u)) return 0;
    *x = m & 0xFFFF; *y = (m >> 16) & 0x3FFF;
    return (m & 0x40000000u) ? 2 : 1;
}
int rx_lang_ru(void) { return sys(46, 0, 0, 0) == 1; }
void rx_user(char *buf16) { buf16[0] = 0; sys(23, (int)buf16, 0, 0); }
int rx_charmap(int code) { return sys(47, code, 0, 0); }          /* наш код буквы (128..255) -> Юникод; 0x80000000|cp -> наш код */
int rx_desk(int op, const char *s) { return sys(51, op, (int)s, 0); }
int rx_chain(const char *run, const char *back) { return sys(49, (int)run, (int)back, 0); }
int rx_rec(short *lr, int max) { return sys(50, (int)lr, max, 0); }   /* (4.4) микрофон; lr = 0 — стоп */
int rx_mouse(int *dx, int *dy)
{
    unsigned m = sys(40, 0, 0, 0);
    if (!(m & 0x80000000u)) { *dx = *dy = 0; return -1; }
    int x = m & 0xFFF, y = (m >> 12) & 0xFFF;
    *dx = x & 0x800 ? x - 4096 : x; *dy = y & 0x800 ? y - 4096 : y;
    return (m >> 24) & 7;
}

/* ---------- unistd ---------- */
int open(const char *path, int flags, ...)
{
    int m = (flags & O_APPEND) ? 2 : (flags & 3) ? 1 : 0;
    int fd = sys(S_OPEN, (int)path, m, 0);
    if (fd < 0) errno = ENOENT;
    return fd;
}
int rx_is_pipe(int fd); int rx_pipe_read(int fd, void *b, int n); int rx_pipe_write(int fd, const void *b, int n); int rx_pipe_close(int fd); int __rx_dup2(int a, int b);
int rx_is_socket(int fd); int rx_socket_read(int fd, void *b, int n); int rx_socket_write(int fd, const void *b, int n); int rx_socket_close(int fd);
/* Клавиатура как терминал (с 2.8): read(0, буфер, n) кладёт байты и возвращает их число.
   Стрелки и т.п. — кодами ESC [ A ..., Enter — \r в сыром режиме. В сыром режиме
   с VMIN = 0 ждём не дольше VTIME десятых секунды (0 — пусто). */
static int raw_mode, raw_vmin = 1, raw_vtime;
static char kq[8]; static int kqn;
static void key_to_seq(int c)
{
    static const char *seq[] = { "\x1b[A", "\x1b[B", "\x1b[D", "\x1b[C", "\x1b[H", "\x1b[F", "\x1b[3~", "\x1b[5~", "\x1b[6~" };
    if (c >= 0x80 && c <= 0x88) { const char *q = seq[c - 0x80]; while (*q && kqn < 8) kq[kqn++] = *q++; return; }
    if (c == '\n' && raw_mode) c = '\r';
    if (c == '\b' && raw_mode) c = 127;
    kq[kqn++] = (char)c;
}
static int read_keys(char *b, size_t n)
{
    if (!kqn) {
        if (raw_mode && raw_vmin == 0) {
            unsigned start = (unsigned)sys(S_MS, 0, 0, 0);
            while (!sys(S_KEY_READY, 0, 0, 0)) {
                if ((unsigned)sys(S_MS, 0, 0, 0) - start >= (unsigned)raw_vtime * 100) return 0;
                sys(S_SLEEP, 10, 0, 0);
            }
        }
        key_to_seq(sys(S_READ, 0, 0, 0));
    }
    size_t k = 0;
    while (k < n && kqn) { b[k++] = kq[0]; memmove(kq, kq + 1, --kqn); }
    return k;
}
int tcgetattr(int fd, struct termios *t) { (void)fd; memset(t, 0, sizeof(*t)); t->c_lflag = raw_mode ? 0 : (ECHO | ICANON); t->c_cc[VMIN] = raw_vmin; t->c_cc[VTIME] = raw_vtime; return 0; }
int tcsetattr(int fd, int act, const struct termios *t) { (void)fd; (void)act; raw_mode = !(t->c_lflag & ICANON); raw_vmin = t->c_cc[VMIN]; raw_vtime = t->c_cc[VTIME]; return 0; }
void cfmakeraw(struct termios *t) { t->c_lflag &= ~(ECHO | ICANON | ISIG | IEXTEN); t->c_cc[VMIN] = 1; t->c_cc[VTIME] = 0; }
int ioctl(int fd, unsigned long req, ...)
{
    (void)fd;
    if (req == TIOCGWINSZ) {
        va_list ap; va_start(ap, req); struct winsize *w = va_arg(ap, struct winsize *); va_end(ap);
        unsigned s = (unsigned)sys(44, 0, 0, 0);
        w->ws_col = s & 0xFFFF; w->ws_row = s >> 16; w->ws_xpixel = w->ws_ypixel = 0;
        return 0;
    }
    errno = EINVAL; return -1;
}
int read(int fd, void *buf, size_t n)
{
    if (fd >= 300 && rx_is_pipe(fd)) return rx_pipe_read(fd, buf, n);
    if (fd >= 100 && rx_is_socket(fd)) return rx_socket_read(fd, buf, n);
    if (fd == 0 && buf && n) { int r = rx_stdin(buf, n); if (r >= 0) return r; return read_keys(buf, n); }   /* канал/файл, иначе клавиатура */
    return sys(S_READ, fd, (int)buf, n);
}
int rx_stdin(char *b, int n) { return sys(20, (int)b, n, 0); }          /* вход из канала | или файла <; -1 — нет */
int write(int fd, const void *buf, size_t n) { if (fd >= 300 && rx_is_pipe(fd)) return rx_pipe_write(fd, buf, n); if (fd >= 100 && rx_is_socket(fd)) return rx_socket_write(fd, buf, n); return sys(S_WRITE, fd, (int)buf, n); }
int close(int fd) { if (fd >= 300 && rx_is_pipe(fd)) return rx_pipe_close(fd); if (fd >= 100 && rx_is_socket(fd)) return rx_socket_close(fd); return sys(S_CLOSE, fd, 0, 0); }
int statvfs(const char *p, struct statvfs *s) { (void)p; memset(s, 0, sizeof(*s)); s->f_bsize = s->f_frsize = 512; s->f_blocks = 65536; s->f_bfree = s->f_bavail = 32768; s->f_namemax = 47; return 0; }
int rx_key_ready(void) { return sys(S_KEY_READY, 0, 0, 0); }
int nanosleep(const struct timespec *r, struct timespec *rem) { sys(S_SLEEP, (int)(r->tv_sec * 1000 + r->tv_nsec / 1000000), 0, 0); if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; } return 0; }
off_t lseek(int fd, off_t off, int whence) { return sys(S_LSEEK, fd, off, whence); }
int unlink(const char *p) { return sys(S_UNLINK, (int)p, 0, 0); }
int rmdir(const char *p) { return sys(S_UNLINK, (int)p, 0, 0); }
int remove(const char *p) { return unlink(p); }
int rename(const char *a, const char *b) { return sys(S_RENAME, (int)a, (int)b, 0); }
int access(const char *p, int m) { (void)m; unsigned sz; return sys(S_STAT, (int)p, (int)&sz, 0) ? 0 : -1; }
unsigned sleep(unsigned s) { sys(S_SLEEP, s * 1000, 0, 0); return 0; }
int usleep(unsigned us) { sys(S_SLEEP, (us + 999) / 1000, 0, 0); return 0; }
char *getcwd(char *b, size_t n) { if (b && n > 1) { b[0] = '/'; b[1] = 0; } return b; }
int isatty(int fd) { return fd < 3; }
int stat(const char *p, struct stat *st)
{
    unsigned sz = 0;
    int t = sys(S_STAT, (int)p, (int)&sz, 0);
    if (!t) { errno = ENOENT; return -1; }
    if (st) { memset(st, 0, sizeof(*st)); st->st_size = sz; st->st_mode = t == 2 ? S_IFDIR | 0755 : S_IFREG | 0644; }
    return 0;
}
int fstat(int fd, struct stat *st)
{
    long cur = lseek(fd, 0, SEEK_CUR), end = lseek(fd, 0, SEEK_END);
    lseek(fd, cur, SEEK_SET);
    if (st) { memset(st, 0, sizeof(*st)); st->st_size = end; st->st_mode = S_IFREG | 0644; }
    return end < 0 ? -1 : 0;
}
int mkdir(const char *p, ...) { return sys(S_MKDIR, (int)p, 0, 0); }

/* ---------- память: первое подходящее место, соседние свободные — склеиваются ---------- */
extern char _end[];                                         /* конец программы (progb.ld) */
struct blk { size_t size; struct blk *next; int free; int pad; } __attribute__((aligned(16)));     /* (4.7) кратно 16 и в 64 битах: SSE и исключения C++ ждут этого от malloc */
static struct blk *heap;
static char *heap_end;
static void heap_init(void)
{
#ifdef RX_EXE                                               /* (4.6) загрузчик .exe: куча — между программой и загрузчиком */
    extern char *rx_heap_lo, *rx_heap_hi;
    heap = (struct blk *)rx_heap_lo;
    heap->size = rx_heap_hi - rx_heap_lo - sizeof(struct blk);
    heap->next = 0; heap->free = 1;
    heap_end = rx_heap_hi;
    return;
#endif
    char *b = (char *)(((unsigned)_end + 15) & ~15u);
    char *top = (char *)sys(S_MEMTOP, 0, 0, 0) - 512 * 1024;   /* 512 КБ — стеку и аргументам */
    heap = (struct blk *)b;
    heap->size = top - b - sizeof(struct blk);
    heap->next = 0; heap->free = 1;
    heap_end = top;
    unsigned hs = (unsigned)sys(S_MEMTOP, 1, 0, 0), he = (unsigned)sys(S_MEMTOP, 2, 0, 0);   /* (с 3.1) память выше 4 ГБ */
    if (hs && he > hs + 4096) {
        struct blk *h = (struct blk *)(unsigned long)hs;
        h->size = he - hs - sizeof(struct blk);
        h->next = 0; h->free = 1;
        heap->next = h;                                     /* второй кусок — после первого */
    }
}
static int adjacent(struct blk *a, struct blk *b) { return (char *)(a + 1) + a->size == (char *)b; }   /* лежат вплотную? */
static void split(struct blk *b, size_t n)                 /* лишнее после n байт — отдельным свободным блоком */
{
    if (b->size >= n + sizeof(struct blk) + 32) {
        struct blk *r = (struct blk *)((char *)(b + 1) + n);
        r->size = b->size - n - sizeof(struct blk);
        r->next = b->next; r->free = 1;
        b->next = r; b->size = n;
    }
}
static void *malloc_nl(size_t n)
{
    if (!heap) heap_init();
    if (n > 0x7FFFFFF0u) { errno = ENOMEM; return 0; }     /* (4.6) malloc(-1) округлялся до 0 */
    n = (n + 15) & ~15u;
    for (struct blk *b = heap; b; b = b->next) {
        if (!b->free || b->size < n) continue;
        split(b, n);
        b->free = 0;
        return b + 1;
    }
    errno = ENOMEM;
    return 0;
}
static void free_nl(void *p)
{
    if (!p) return;
    struct blk *b = (struct blk *)p - 1;
    b->free = 1;
    for (struct blk *c = heap; c; c = c->next)                  /* склеить соседей */
        while (c->free && c->next && c->next->free && adjacent(c, c->next)) { c->size += sizeof(struct blk) + c->next->size; c->next = c->next->next; }
}
static void *realloc_nl(void *p, size_t n)
{
    if (!p) return malloc_nl(n);
    if (!n) { free_nl(p); return 0; }
    struct blk *b = (struct blk *)p - 1;
    if (b->size >= n) return p;
    if (b->next && b->next->free && adjacent(b, b->next) && b->size + sizeof(struct blk) + b->next->size >= n) {   /* растём на месте */
        b->size += sizeof(struct blk) + b->next->size;
        b->next = b->next->next;
        split(b, (n + 15) & ~15u);                          /* остальное — снова свободно (иначе блок съест всю память) */
        return p;
    }
    void *q = malloc_nl(n);
    if (q) { memcpy(q, p, b->size); free_nl(p); }
    return q;
}
/* под замком: потоки (thread.c) */
void rx_heap_lock(void); void rx_heap_unlock(void);
void *malloc(size_t n) { rx_heap_lock(); void *p = malloc_nl(n); rx_heap_unlock(); return p; }
void free(void *p) { rx_heap_lock(); free_nl(p); rx_heap_unlock(); }
void *realloc(void *p, size_t n) { rx_heap_lock(); void *q = realloc_nl(p, n); rx_heap_unlock(); return q; }
void *calloc(size_t n, size_t sz) { if (sz && n > (size_t)-1 / sz) return 0; size_t t = n * sz; void *p = malloc(t); if (p) memset(p, 0, t); return p; }

/* ---------- строки ---------- */
void *memcpy(void *d, const void *s, size_t n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n)
{
    char *a = d; const char *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void *memset(void *d, int c, size_t n) { unsigned char *a = d; while (n--) *a++ = c; return d; }
int memcmp(const void *x, const void *y, size_t n) { const unsigned char *a = x, *b = y; for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
void *memchr(const void *s, int c, size_t n) { const unsigned char *p = s; for (; n; n--, p++) if (*p == (unsigned char)c) return (void *)p; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
size_t strnlen(const char *s, size_t m) { size_t n = 0; while (n < m && s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strncat(char *d, const char *s, size_t n) { char *e = d + strlen(d); while (n-- && *s) *e++ = *s++; *e = 0; return d; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) return 0; } return 0; }
int strcoll(const char *a, const char *b) { return strcmp(a, b); }
size_t strxfrm(char *d, const char *s, size_t n) { size_t l = strlen(s); if (n) strncpy(d, s, n); return l; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
char *strrchr(const char *s, int c) { const char *r = 0; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
char *strstr(const char *h, const char *n) { size_t l = strlen(n); if (!l) return (char *)h; for (; *h; h++) if (!strncmp(h, n, l)) return (char *)h; return 0; }
size_t strspn(const char *s, const char *a) { size_t n = 0; while (s[n] && strchr(a, s[n])) n++; return n; }
size_t strcspn(const char *s, const char *r) { size_t n = 0; while (s[n] && !strchr(r, s[n])) n++; return n; }
char *strpbrk(const char *s, const char *a) { for (; *s; s++) if (strchr(a, *s)) return (char *)s; return 0; }
char *strtok(char *s, const char *d)
{
    static char *last;
    if (!s) s = last;
    if (!s) return 0;
    s += strspn(s, d);
    if (!*s) { last = 0; return 0; }
    char *e = s + strcspn(s, d);
    if (*e) { *e = 0; last = e + 1; } else last = 0;
    return s;
}
char *strdup(const char *s) { size_t l = strlen(s) + 1; char *p = malloc(l); if (p) memcpy(p, s, l); return p; }
char *strndup(const char *s, size_t n) { size_t l = strnlen(s, n); char *p = malloc(l + 1); if (p) { memcpy(p, s, l); p[l] = 0; } return p; }
char *strerror(int e) { return e == ENOENT ? "No such file" : e == ENOMEM ? "Out of memory" : e == EACCES ? "Permission denied" : "Error"; }
int strcasecmp(const char *a, const char *b) { while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++; return tolower((unsigned char)*a) - tolower((unsigned char)*b); }
int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) { int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b); if (x != y) return x - y; if (!x) return 0; }
    return 0;
}

/* ---------- ctype ---------- */
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int isprint(int c) { return c >= 32 && c < 127; }
int isgraph(int c) { return c > 32 && c < 127; }
int ispunct(int c) { return isgraph(c) && !isalnum(c); }
int iscntrl(int c) { return (c >= 0 && c < 32) || c == 127; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int toupper(int c) { return islower(c) ? c - 32 : c; }
int tolower(int c) { return isupper(c) ? c + 32 : c; }

/* ---------- stdlib ---------- */
static void (*at_exit[16])(void);
static int n_atexit;
int atexit(void (*f)(void)) { if (n_atexit >= 16) return -1; at_exit[n_atexit++] = f; return 0; }
extern int __rx_child_exit(int code);         /* proc.c: "дочерняя" после fork() — вернуться к родителю */
void _Exit(int code) { __rx_child_exit(code); sys(S_EXIT, code, 0, 0); for (;;) ; }
void _exit(int code) { _Exit(code); }
void exit(int code)
{
    __rx_child_exit(code);
    while (n_atexit) at_exit[--n_atexit]();
    fflush(stdout);
    _Exit(code);
}
void abort(void) { fputs("abort\n", stderr); _Exit(134); }
void __assert_fail(const char *e, const char *f, int l) { fprintf(stderr, "Assertion failed: %s (%s:%d)\n", e, f, l); abort(); }
int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }
div_t div(int a, int b) { div_t r = { a / b, a % b }; return r; }
ldiv_t ldiv(long a, long b) { ldiv_t r = { a / b, a % b }; return r; }
static unsigned long long rnd = 1;
int rand(void) { rnd = rnd * 6364136223846793005ULL + 1; return (int)(rnd >> 33); }
void srand(unsigned s) { rnd = s; }
char *getenv(const char *n) { (void)n; return 0; }
unsigned long long strtoull(const char *s, char **end, int base)
{
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    if (*p == '+') p++;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { p += 2; base = 16; }
    else if (base == 0 && p[0] == '0') base = 8;
    else if (base == 0) base = 10;
    unsigned long long v = 0;
    const char *start = p;
    for (;; p++) {
        int d = isdigit((unsigned char)*p) ? *p - '0' : isalpha((unsigned char)*p) ? tolower((unsigned char)*p) - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char *)(p == start ? s : p);
    return v;
}
long long strtoll(const char *s, char **end, int base)
{
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    int neg = *p == '-';
    if (neg) p++;
    char *e;
    unsigned long long v = strtoull(p, &e, base);
    if (end) *end = e == p ? (char *)s : e;
    return neg ? -(long long)v : (long long)v;
}
long strtol(const char *s, char **e, int b) { return (long)strtoll(s, e, b); }
unsigned long strtoul(const char *s, char **e, int b) { return (unsigned long)strtoull(s, e, b); }
int atoi(const char *s) { return (int)strtol(s, 0, 10); }
long atol(const char *s) { return strtol(s, 0, 10); }
long long atoll(const char *s) { return strtoll(s, 0, 10); }
double strtod(const char *s, char **end)
{
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    int neg = 0;
    if (*p == '-' || *p == '+') neg = *p++ == '-';
    if (!strncasecmp(p, "inf", 3)) { if (end) *end = (char *)p + 3; return neg ? -__builtin_inf() : __builtin_inf(); }
    if (!strncasecmp(p, "nan", 3)) { if (end) *end = (char *)p + 3; return __builtin_nan(""); }
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { char *e; double v = (double)strtoull(p, &e, 16); if (end) *end = e; return neg ? -v : v; }
    double v = 0, f = 0.1;
    const char *st = p;
    while (isdigit((unsigned char)*p)) v = v * 10 + (*p++ - '0');
    if (*p == '.') { p++; while (isdigit((unsigned char)*p)) { v += (*p++ - '0') * f; f /= 10; } }
    if (p == st || (p == st + 1 && *st == '.')) { if (end) *end = (char *)s; return 0; }
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        int en = 0, ex = 0;
        if (*q == '-' || *q == '+') en = *q++ == '-';
        if (isdigit((unsigned char)*q)) {
            while (isdigit((unsigned char)*q)) ex = ex * 10 + (*q++ - '0');
            double m = 1; while (ex--) m *= 10;
            v = en ? v / m : v * m;
            p = q;
        }
    }
    if (end) *end = (char *)p;
    return neg ? -v : v;
}
float strtof(const char *s, char **e) { return (float)strtod(s, e); }
long double strtold(const char *s, char **e) { return strtod(s, e); }
double atof(const char *s) { return strtod(s, 0); }
static void swapb(char *a, char *b, size_t n) { while (n--) { char t = *a; *a++ = *b; *b++ = t; } }
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    char *b = base;                                         /* быстрая сортировка, мелкие куски — вставками */
    while (n > 8) {
        size_t m = n / 2;
        swapb(b, b + m * sz, sz);
        size_t i = 1, j = n - 1;
        for (;;) {
            while (i <= j && cmp(b + i * sz, b) < 0) i++;
            while (j >= i && cmp(b + j * sz, b) > 0) j--;
            if (i >= j) break;
            swapb(b + i * sz, b + j * sz, sz); i++; j--;
        }
        swapb(b, b + j * sz, sz);
        if (j < n - j - 1) { qsort(b, j, sz, cmp); b += (j + 1) * sz; n -= j + 1; }
        else { qsort(b + (j + 1) * sz, n - j - 1, sz, cmp); n = j; }
    }
    for (size_t i = 1; i < n; i++)
        for (size_t k = i; k > 0 && cmp(b + (k - 1) * sz, b + k * sz) > 0; k--) swapb(b + (k - 1) * sz, b + k * sz, sz);
}
void *bsearch(const void *key, const void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        int c = cmp(key, (const char *)base + m * sz);
        if (!c) return (char *)base + m * sz;
        if (c < 0) hi = m; else lo = m + 1;
    }
    return 0;
}

/* ---------- время ---------- */
time_t time(time_t *t)
{
    time_t v = (time_t)(unsigned)sys(43, 0, 0, 0);     /* дата и время по часам компьютера (с 2.8) */
    if (t) *t = v;
    return v;
}
clock_t clock(void) { return rx_ms(); }
int gettimeofday(struct timeval *tv, void *tz) { (void)tz; unsigned ms = rx_ms(); tv->tv_sec = time(0); tv->tv_usec = (ms % 1000) * 1000; return 0; }
static struct tm tmv;
struct tm *gmtime(const time_t *t)
{
    long s = *t, days = s / 86400, rem = s % 86400;
    tmv.tm_hour = rem / 3600; tmv.tm_min = rem / 60 % 60; tmv.tm_sec = rem % 60;
    tmv.tm_wday = (days + 4) % 7;
    int y = 1970;
    for (;;) { int yd = (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 366 : 365; if (days < yd) break; days -= yd; y++; }
    tmv.tm_year = y - 1900; tmv.tm_yday = days;
    static const int md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int m = 0;
    for (; m < 12; m++) { int d = md[m] + (m == 1 && (y % 4 == 0 && (y % 100 || y % 400 == 0))); if (days < d) break; days -= d; }
    tmv.tm_mon = m; tmv.tm_mday = days + 1; tmv.tm_isdst = 0;
    return &tmv;
}
struct tm *localtime(const time_t *t) { return gmtime(t); }
time_t mktime(struct tm *tm)                              /* (4.7) по году, месяцу и числу, как в стандарте; лишнее переносится */
{
    long long y = tm->tm_year + 1900 + (tm->tm_mon >= 0 ? tm->tm_mon / 12 : -((11 - tm->tm_mon) / 12)); int m = (tm->tm_mon % 12 + 12) % 12 + 1;
    if (m <= 2) y--;
    long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + tm->tm_mday - 1;
    time_t t = (time_t)((era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468) * 86400 + tm->tm_hour * 3600ll + tm->tm_min * 60ll + tm->tm_sec);
    if (t >= 0) *tm = *gmtime(&t);
    return t;
}
double difftime(time_t a, time_t b) { return (double)(a - b); }
size_t strftime(char *s, size_t n, const char *f, const struct tm *t)      /* (4.7) настоящий формат; раньше всегда был один и тот же */
{
    static const char *const D[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const M[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    size_t k = 0; int h = t->tm_hour % 12 ? t->tm_hour % 12 : 12, wd = (unsigned)t->tm_wday % 7, mo = (unsigned)t->tm_mon % 12;
    for (; *f; f++) {
        char b[48]; b[0] = *f; b[1] = 0;
        if (*f == '%' && f[1]) {
            f++; if ((*f == 'E' || *f == 'O') && f[1]) f++;
            switch (*f) {
            case 'Y': snprintf(b, 48, "%d", t->tm_year + 1900); break;
            case 'C': snprintf(b, 48, "%02d", (t->tm_year + 1900) / 100); break;
            case 'y': snprintf(b, 48, "%02d", t->tm_year % 100); break;
            case 'm': snprintf(b, 48, "%02d", t->tm_mon + 1); break;
            case 'd': snprintf(b, 48, "%02d", t->tm_mday); break;
            case 'e': snprintf(b, 48, "%2d", t->tm_mday); break;
            case 'H': snprintf(b, 48, "%02d", t->tm_hour); break;
            case 'I': snprintf(b, 48, "%02d", h); break;
            case 'M': snprintf(b, 48, "%02d", t->tm_min); break;
            case 'S': snprintf(b, 48, "%02d", t->tm_sec); break;
            case 'j': snprintf(b, 48, "%03d", t->tm_yday + 1); break;
            case 'w': snprintf(b, 48, "%d", wd); break;
            case 'u': snprintf(b, 48, "%d", wd ? wd : 7); break;
            case 'p': strcpy(b, t->tm_hour < 12 ? "AM" : "PM"); break;
            case 'a': snprintf(b, 48, "%.3s", D[wd]); break;
            case 'A': strcpy(b, D[wd]); break;
            case 'b': case 'h': snprintf(b, 48, "%.3s", M[mo]); break;
            case 'B': strcpy(b, M[mo]); break;
            case 'F': snprintf(b, 48, "%d-%02d-%02d", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday); break;
            case 'D': case 'x': snprintf(b, 48, "%02d/%02d/%02d", t->tm_mon + 1, t->tm_mday, t->tm_year % 100); break;
            case 'R': snprintf(b, 48, "%02d:%02d", t->tm_hour, t->tm_min); break;
            case 'T': case 'X': snprintf(b, 48, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec); break;
            case 'r': snprintf(b, 48, "%02d:%02d:%02d %s", h, t->tm_min, t->tm_sec, t->tm_hour < 12 ? "AM" : "PM"); break;
            case 'c': snprintf(b, 48, "%.3s %.3s %2d %02d:%02d:%02d %d", D[wd], M[mo], t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec, t->tm_year + 1900); break;
            case 's': { struct tm q = *t; snprintf(b, 48, "%lld", (long long)mktime(&q)); break; }
            case 'z': strcpy(b, "+0000"); break;
            case 'Z': strcpy(b, "UTC"); break;
            case 'n': strcpy(b, "\n"); break;
            case 't': strcpy(b, "\t"); break;
            case '%': strcpy(b, "%"); break;
            default: snprintf(b, 48, "%%%c", *f);
            }
        }
        size_t l = strlen(b); if (k + l >= n) return 0;
        memcpy(s + k, b, l); k += l;
    }
    if (n) s[k] = 0;
    return k;
}
char *asctime(const struct tm *tm) { static char b[32]; strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", tm); strcat(b, "\n"); return b; }
char *ctime(const time_t *t) { return asctime(localtime(t)); }

/* ---------- прочее ---------- */
sighandler_t signal(int s, sighandler_t h) { (void)s; (void)h; return SIG_DFL; }
int raise(int s) { if (s == SIGABRT) abort(); return 0; }
static struct lconv lc = { ".", "", "", "", "", "", "", "", "", "", 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127 };
char *setlocale(int c, const char *l) { (void)c; (void)l; return "C"; }
struct lconv *localeconv(void) { return &lc; }

/* папки: имена от ядра (через \n, у папок "/" в конце) */
struct _DIR { char *buf, *p; struct dirent d; };
DIR *opendir(const char *path)
{
    DIR *d = calloc(1, sizeof(DIR));
    if (!d) return 0;
    d->buf = malloc(8192);
    int n = d->buf ? sys(S_LISTDIR, (int)path, (int)d->buf, 8191) : -1;
    if (n < 0) { free(d->buf); free(d); errno = ENOENT; return 0; }
    d->buf[n] = 0; d->p = d->buf;
    return d;
}
struct dirent *readdir(DIR *d)
{
    if (!*d->p) return 0;
    char *e = strchr(d->p, '\n');
    int l = e ? e - d->p : (int)strlen(d->p);
    int dir = l && d->p[l - 1] == '/';
    int k = dir ? l - 1 : l;
    if (k > 63) k = 63;
    memcpy(d->d.d_name, d->p, k); d->d.d_name[k] = 0;
    d->d.d_type = dir ? 4 : 8;
    d->p += l + (e ? 1 : 0);
    return &d->d;
}
int closedir(DIR *d) { free(d->buf); free(d); return 0; }
void rewinddir(DIR *d) { d->p = d->buf; }   /* (4.3) */

/* ---------- запуск: строка аргументов -> argc, argv; потом main ---------- */
extern int main(int argc, char **argv);
void stdio_init(void);
void __libc_start(const char *args)
{
    static char line[256];
    static char *argv[32];
    int argc = 0;
    argv[argc++] = "prog";
    strncpy(line, args, 255);
    char *p = line;
    while (*p && argc < 31) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '"') { p++; argv[argc++] = p; while (*p && *p != '"') p++; }
        else { argv[argc++] = p; while (*p && *p != ' ') p++; }
        if (*p) *p++ = 0;
    }
    argv[argc] = 0;
    stdio_init();
    exit(main(argc, argv));
}

/* libgen: последняя часть пути */
char *basename(char *p) { if (!p || !*p) return "."; char *s = strrchr(p, '/'); return s && s[1] ? s + 1 : p; }
char *dirname(char *p) { char *s = p ? strrchr(p, '/') : 0; if (!s) return "."; if (s == p) return "/"; *s = 0; return p; }

/* пользователи и процессы — у программы Runix один "пользователь" */
#include <pwd.h>
static struct passwd pw = { "user", "/", "", 0, 0 };
struct passwd *getpwuid(uid_t u) { (void)u; return &pw; }
struct passwd *getpwnam(const char *n) { (void)n; return &pw; }
uid_t getuid(void) { return 0; }
uid_t geteuid(void) { return 0; }
pid_t getpid(void) { return 1; }
int fsync(int fd) { (void)fd; return 0; }
int ftruncate(int fd, off_t l) { (void)fd; (void)l; return 0; }
int chdir(const char *p) { (void)p; return 0; }
int dup(int fd) { return fd; }
int dup2(int a, int b) { return __rx_dup2(a, b); }       /* (с 3.1) канал на stdin/stdout дочерней после fork */
int chmod(const char *p, mode_t m) { (void)p; (void)m; return 0; }
#include <sys/resource.h>
#include <utime.h>
int getrusage(int who, struct rusage *r) { (void)who; unsigned ms = rx_ms(); memset(r, 0, sizeof(*r)); r->ru_utime.tv_sec = ms / 1000; r->ru_utime.tv_usec = ms % 1000 * 1000; return 0; }
int utime(const char *p, const struct utimbuf *t) { (void)p; (void)t; return 0; }
int lstat(const char *p, struct stat *st) { return stat(p, st); }
int readlink(const char *p, char *b, size_t n) { (void)p; (void)b; (void)n; errno = EINVAL; return -1; }
int symlink(const char *a, const char *b) { (void)a; (void)b; return -1; }
int utimes(const char *p, const struct timeval t[2]) { (void)p; (void)t; return 0; }
