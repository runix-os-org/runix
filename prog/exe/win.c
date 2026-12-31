/* ============================================================
   win.c — запуск простых программ Windows в Runix. (4.6)

   Что умеет: 32-битные консольные .exe (PE32, i386). Разложить файл
   по адресам, подправить адреса (.reloc), подставить функции из
   kernel32, msvcrt, user32 — наши, написанные здесь поверх системных
   вызовов Runix. Имя библиотеки не важно: ищем по имени функции
   (у новых компиляторов printf живёт в api-ms-win-crt-stdio-...).
   Чего не умеет: 64-битные .exe, .NET, окна (user32/gdi32), потоки,
   чужие .dll. Неизвестная функция не мешает запуску: если программа
   её вызовет — напишем имя и выйдем.

   Память: 0x400000..  программа, дальше куча; 0x77F000 — TEB (fs);
   0x780000.. этот загрузчик; стек — до 0x7FFEE0.
   ============================================================ */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <math.h>
#include <setjmp.h>
#include <dirent.h>
#include <sys/stat.h>

typedef unsigned char u8; typedef unsigned short u16; typedef unsigned u32; typedef unsigned long long u64;
#define W __attribute__((stdcall))
#define BASE_LO 0x400000u
#define LIMIT   0x77D000u
#define TEB     0x77F000u
#define PEB     0x77E000u

int k_open(const char *p, int fl, ...); int k_read(int fd, void *b, size_t n); int k_write(int fd, const void *b, size_t n);
int k_close(int fd); long k_lseek(int fd, long o, int w);
int rx_getkey_nowait(void); int rx_key_ready(void); int rx_charmap(int code); int rx_note(int f, int ms); unsigned rx_ms(void); void rx_sleep(int ms); void rx_user(char *b);
extern int exe_call(void *f, int a, int b, int c);
extern int rx_wide;
char *rx_heap_lo, *rx_heap_hi;
/* связи с тем, чего здесь нет: потоки, каналы, сокеты */
int rx_is_pipe(int f) { (void)f; return 0; } int rx_pipe_read(int f, void *b, int n) { (void)f; (void)b; (void)n; return -1; }
int rx_pipe_write(int f, const void *b, int n) { (void)f; (void)b; (void)n; return -1; } int rx_pipe_close(int f) { (void)f; return -1; }
int __rx_dup2(int a, int b) { (void)a; (void)b; return -1; } int __rx_child_exit(int c) { return c; }
int rx_is_socket(int f) { (void)f; return 0; } int rx_socket_read(int f, void *b, int n) { (void)f; (void)b; (void)n; return -1; }
int rx_socket_write(int f, const void *b, int n) { (void)f; (void)b; (void)n; return -1; } int rx_socket_close(int f) { (void)f; return -1; }
void rx_heap_lock(void) { } void rx_heap_unlock(void) { }
int main(void) { return 0; }

static inline int sys(int n, int a, int b, int c) { int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
unsigned __stack_chk_guard = 0x5A00C3E1;
void __stack_chk_fail(void) { static const char m[] = "\nRunix: stack overflow in the .exe - stopped it.\n"; sys(3, (int)m, 0, 0); sys(1, 134, 0, 0); for (;;) ; }

static u32 last_err, img, img_size;
static char exe_path[160], home[160], cmdline[300];
static char *g_argv[34]; static int g_argc;
static char *envp0[] = { "PATH=C:\\", "TEMP=C:\\", "USERPROFILE=C:\\", "OS=Windows_NT", 0 };
static u32 out_cp = 866;

/* ---------- буквы ---------- */
static int cp2u(int c, u32 cp)                              /* байт 128..255 -> Юникод */
{
    if (c < 128) return c;
    if (cp == 866 || cp == 1) {
        if (c < 0xB0) return 0x410 + c - 0x80;
        if (c >= 0xE0 && c < 0xF0) return 0x440 + c - 0xE0;
        if (c == 0xF0) return 0x401; if (c == 0xF1) return 0x451;
        static const u16 box[48] = { 0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255D,0x255C,0x255B,0x2510,
            0x2514,0x2534,0x252C,0x251C,0x2500,0x253C,0x255E,0x255F,0x255A,0x2554,0x2569,0x2566,0x2560,0x2550,0x256C,0x2567,
            0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256B,0x256A,0x2518,0x250C,0x2588,0x2584,0x258C,0x2590,0x2580 };
        return c < 0xE0 ? box[c - 0xB0] : '?';
    }
    if (c >= 0xC0) return 0x410 + c - 0xC0;                /* 1251 */
    if (c == 0xA8) return 0x401; if (c == 0xB8) return 0x451;
    if (c == 0xB9) return 0x2116; if (c == 0xAB || c == 0xBB || c == 0xA0 || c == 0xB0) return c;
    if (c == 0x96) return 0x2013; if (c == 0x97) return 0x2014; if (c == 0x93) return 0x201C; if (c == 0x94) return 0x201D; if (c == 0x85) return 0x2026;
    return '?';
}
static int u2cp(int u, u32 cp) { if (u < 128) return u; for (int c = 128; c < 256; c++) if (cp2u(c, cp) == u) return c; return '?'; }
static int utf8_put(int u, char *o)
{
    if (u < 0x80) { o[0] = u; return 1; }
    if (u < 0x800) { o[0] = 0xC0 | u >> 6; o[1] = 0x80 | (u & 63); return 2; }
    if (u < 0x10000) { o[0] = 0xE0 | u >> 12; o[1] = 0x80 | (u >> 6 & 63); o[2] = 0x80 | (u & 63); return 3; }
    o[0] = 0xF0 | u >> 18; o[1] = 0x80 | (u >> 12 & 63); o[2] = 0x80 | (u >> 6 & 63); o[3] = 0x80 | (u & 63); return 4;
}
static int utf8_get(const u8 *s, int n, int *l)            /* -1 — не UTF-8, -2 — буква ещё не вся */
{
    int c = s[0], k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 && c >= 0xC2 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (!k) return -1;
    int v = k == 1 ? c : c & (0x7F >> k);
    for (int i = 1; i < k; i++) { if (i >= n) return -2; if ((s[i] & 0xC0) != 0x80) return -1; v = v << 6 | (s[i] & 63); }
    *l = k; return v;
}
int rx_w2u(const u16 *w, int n, char *o)                   /* место: 3 байта на букву */
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        int u = w[i];
        if (u >= 0xD800 && u < 0xDC00 && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (w[++i] - 0xDC00); }
        k += utf8_put(u, o + k);
    }
    return k;
}
static int wlen(const u16 *w) { int n = 0; while (w[n]) n++; return n; }
static char *w2a(const u16 *w, char *o, int max)           /* строка -> байты UTF-8, с обрезкой */
{
    int k = 0;
    if (!w) return 0;
    for (; *w && k < max - 4; w++) k += rx_w2u(w, 1, o + k);
    o[k] = 0;
    return o;
}
static int a2w(const char *s, u16 *o, int max)             /* наши строки (UTF-8 или 1251) -> UTF-16; длина */
{
    int k = 0, n = strlen(s);
    for (int i = 0; i < n && k < max - 1; ) { int l = 1, u = utf8_get((const u8 *)s + i, n - i, &l); if (u < 0) { u = cp2u((u8)s[i], 1251); l = 1; } o[k++] = u; i += l; }
    if (max > 0) o[k] = 0;
    return k;
}

/* вывод на экран: UTF-8, 866 или 1251 -> буквы Runix */
static void con_write1(const char *b, int n, u32 cp);
static void con_write(const char *b, int n)                /* по строкам: вся строка годится как UTF-8 — это UTF-8, иначе 866 */
{
    for (int i = 0; i < n; ) {
        int j = i, bad = 0;
        while (j < n && b[j] != '\n') j++;
        if (j < n) j++;
        for (int k = i; k < j && !bad; ) { int l = 1, u = utf8_get((const u8 *)b + k, j - k, &l); if (u == -1 || (u == -2 && (j < n || b[j - 1] == '\n'))) bad = 1; else if (u == -2) break; else k += l; }
        con_write1(b + i, j - i, out_cp == 1251 ? 1251 : bad && out_cp != 65001 ? out_cp : 65001);
        i = j;
    }
}
static void con_write1(const char *b, int n, u32 cp)
{
    static u8 pend[4]; static int np;
    char o[256]; int k = 0;
    for (int i = 0; i < n; i++) {
        u8 c = b[i];
        if (!np && c < 128) { if (c != '\r') o[k++] = c; }
        else {
            pend[np++] = c;
            int l = 1, u = cp != 65001 ? cp2u(pend[0], cp) : utf8_get(pend, np, &l);
            if (u == -2) continue;                         /* ждём остаток буквы */
            if (u == -1) { u = cp2u(pend[0], out_cp == 65001 ? 1251 : out_cp); l = 1; }
            int r = u < 128 ? u : rx_charmap((int)(0x80000000u | (u32)(u & 0xFFFF)));
            o[k++] = r > 0 && r < 256 ? r : '?';
            int rest = np - l; np = 0;
            if (rest > 0) { char t[4]; memcpy(t, pend + l, rest); k_write(1, o, k); k = 0; con_write1(t, rest, cp); }
        }
        if (k > 240) { k_write(1, o, k); k = 0; }
    }
    if (k) k_write(1, o, k);
}

/* ---------- файлы: запись копится в памяти и сохраняется целиком ---------- */
#define NF 20
static struct wf { int used, kfd, wr, rd, app, dirty; char *b; int len, cap, pos; char path[160]; } F[NF];
static const char *fix(const char *p, char *o)             /* "C:\\a\\b" -> "/a/b" */
{
    int k = 0;
    if (p[0] && p[1] == ':') { p += 2; if (*p != '\\' && *p != '/') o[k++] = '/'; }
    for (; *p && k < 158; p++) { char c = *p == '\\' ? '/' : *p; if (c == '/' && k && o[k - 1] == '/') continue; o[k++] = c; }
    while (k > 1 && o[k - 1] == '/') k--;
    if (k > 1 && o[0] == '.' && o[1] == '/') { memmove(o, o + 2, k -= 2); }
    if (!k) o[k++] = '.';
    o[k] = 0;
    return o;
}
static int k_stat(const char *p, unsigned *sz) { *sz = 0; return sys(31, (int)p, (int)sz, 0); }
static char arg_line[300]; static int creating;             /* аргументы команды; файл открывают, чтобы создать */
static const char *where(const char *p, char *o)           /* файл рядом (или назван в команде); нет — в своей папке программы */
{
    unsigned z; char t[160];
    fix(p, t);
    if (!home[0] || strstr(arg_line, p) || strstr(arg_line, t)) { strcpy(o, t); return o; }   /* назван в команде — ровно он */
    { const char *b = strrchr(exe_path, '/'); b = b ? b + 1 : exe_path; if (!creating && t[0] == '/' && !strcmp(t + 1, b)) { strcpy(o, exe_path); return o; } }   /* сама программа: C:\\ИМЯ.exe */
    snprintf(o, 160, "%s/%s", home, t[0] == '/' ? t + 1 : t);
    if (creating || k_stat(o, &z)) return o;               /* новые файлы — сразу в свою папку */
    if (k_stat(t, &z)) strcpy(o, t);
    return o;
}
static struct wf *fget(int fd) { return fd >= 3 && fd < NF + 3 && F[fd - 3].used ? &F[fd - 3] : 0; }
static int save(struct wf *f)
{
    if (!f->wr || !f->dirty) return 0;
    f->dirty = 0;
    if (sys(13, (int)f->path, (int)(f->b ? f->b : ""), f->len)) return 0;
    char t[160]; const char *q = f->path;                  /* рядом писать нельзя (клетка) — в свою папку */
    if (!home[0] || !strncmp(q, home, strlen(home))) return -1;
    const char *s = strrchr(q, '/'); if (s) q = s + 1;
    snprintf(t, sizeof t, "%s/%s", home, q);
    if (!sys(13, (int)t, (int)(f->b ? f->b : ""), f->len)) return -1;
    strcpy(f->path, t);
    return 0;
}
static int f_open(const char *path, int rd, int wr, int trunc, int create, int excl, int app)
{
    int i = 0; while (i < NF && F[i].used) i++;
    if (i == NF) { errno = EMFILE; return -1; }
    struct wf *f = &F[i]; unsigned sz;
    memset(f, 0, sizeof *f);
    f->kfd = -1; f->rd = rd; f->wr = wr; f->app = app;
    creating = create; where(path, f->path); creating = 0;
    int t = k_stat(f->path, &sz);
    if (t == 2) { errno = EACCES; last_err = 5; return -1; }
    if (t && excl) { errno = EEXIST; last_err = 80; return -1; }
    if (!t && !create) { errno = ENOENT; last_err = 2; return -1; }
    if (wr) {
        if (!t) sz = 0;
        if (t && !trunc && sz) {
            f->b = malloc(sz + 1); f->cap = sz + 1;
            if (!f->b || sys(12, (int)f->path, (int)f->b, sz) != (int)sz) { free(f->b); errno = EACCES; last_err = 5; return -1; }
            f->len = sz;
        }
        f->dirty = !t || trunc;
        f->used = 1;
        if (f->dirty && save(f) < 0) { f->used = 0; errno = EACCES; last_err = 5; return -1; }   /* сразу проверить, что сюда можно писать */
    } else { f->kfd = k_open(f->path, O_RDONLY); if (f->kfd < 0) { errno = ENOENT; last_err = 2; return -1; } f->used = 1; }
    if (app) f->pos = f->len;
    return i + 3;
}
int open(const char *p, int fl, ...) { int m = fl & 3; return f_open(p, m != O_WRONLY, m != O_RDONLY, !!(fl & O_TRUNC), !!(fl & O_CREAT), 0, !!(fl & O_APPEND)); }
int read(int fd, void *b, size_t n)
{
    if (fd == 0) {                                         /* клавиша: SYS_GETKEY работает и в своём окне, SYS_READ — нет */
        static int esc;
        int c = sys(4, 0, 0, 0);
        esc = c == 27 || !c ? esc + 1 : 0;
        return esc >= 5 ? 4 : c;                           /* из ssh клавиатуры нет — всегда Esc: это конец ввода */
    }
    struct wf *f = fget(fd);
    if (!f || !f->rd) { errno = EBADF; return -1; }
    if (f->kfd >= 0) return k_read(f->kfd, b, n);
    int l = f->len - f->pos; if (l < 0) l = 0; if ((size_t)l > n) l = n;
    memcpy(b, f->b + f->pos, l); f->pos += l;
    return l;
}
int write(int fd, const void *b, size_t n)
{
    if (fd == 1 || fd == 2) { con_write(b, n); return n; }
    struct wf *f = fget(fd);
    if (!f || !f->wr) { errno = EBADF; return -1; }
    if (f->app) f->pos = f->len;
    if (n > 0x1000000) return -1;
    int need = f->pos + n;
    if (need > f->cap) {
        int c = need + need / 2 + 512;
        char *q = realloc(f->b, c);
        if (!q) { c = need; q = realloc(f->b, c); if (!q) { errno = ENOSPC; last_err = 112; return -1; } }
        memset(q + f->cap, 0, c - f->cap);
        f->b = q; f->cap = c;
    }
    memcpy(f->b + f->pos, b, n); f->pos = need; if (need > f->len) f->len = need;
    f->dirty = 1;
    return n;
}
int close(int fd)
{
    struct wf *f = fget(fd);
    if (!f) return fd >= 0 && fd < 3 ? 0 : -1;
    int r = save(f);
    if (f->kfd >= 0) k_close(f->kfd);
    free(f->b); f->used = 0;
    return r;
}
off_t lseek(int fd, off_t o, int wh)
{
    struct wf *f = fget(fd);
    if (!f) return -1;
    if (f->kfd >= 0) return k_lseek(f->kfd, o, wh);
    long p = wh == 0 ? o : wh == 1 ? f->pos + o : f->len + o;
    if (p < 0 || p > 0x2000000) { errno = EINVAL; return -1; }
    return f->pos = p;
}

/* ---------- выход ---------- */
static void (*onexit_f[32])(void); static int n_onexit;
static FILE *real_of(void *p);
static void w_flushall(void);
static void quit(int code, int run)
{
    static int once;
    if (!once++ && run) while (n_onexit) exe_call(onexit_f[--n_onexit], 0, 0, 0);
    w_flushall();
    for (int i = 0; i < NF; i++) if (F[i].used) close(i + 3);
    sys(1, code, 0, 0);
    for (;;) ;
}
static void die(const char *a, const char *b) { fflush(stdout); printf("\nRunix: %s%s\n", a, b); quit(127, 0); }
static void need(const char *n)                            /* программа вызвала функцию, которой у нас нет */
{
    static const char *const gui[] = { "CreateWindowEx", "RegisterClass", "DialogBox", "CreateDialog", "GetMessage", "GetDC", "InitCommonControls", "ShellExecute", 0 };
    fflush(stdout);
    for (int i = 0; gui[i]; i++) if (!strncmp(n, gui[i], strlen(gui[i]))) die("this program wants to open a window. Runix can run only console .exe programs so far: ", n);
    die("this .exe needs a Windows function that Runix does not have yet: ", n);
}

/* ---------- FILE: у программы Windows это массив _iob по 32 байта ---------- */
#define NIOB 20
static u32 iob[NIOB][8];
static FILE *ireal[NIOB];
static FILE *real_of(void *p)
{
    u32 i = ((u32)p - (u32)iob) / 32;
    if (i >= NIOB) return 0;
    iob[i][1] = 0;                                         /* _cnt: макросы getc/putc старых компиляторов пусть зовут функции */
    return i == 0 ? stdin : i == 1 ? stdout : i == 2 ? stderr : ireal[i];
}
static void *iob_new(FILE *f) { if (!f) return 0; for (int i = 3; i < NIOB; i++) if (!ireal[i]) { ireal[i] = f; iob[i][4] = fileno(f); return iob[i]; } fclose(f); errno = EMFILE; return 0; }
static void w_flushall(void) { fflush(stdout); }
static void *c_fopen(const char *p, const char *m)
{
    int plus = !!strchr(m, '+'), a = m[0] == 'a', w = m[0] == 'w';
    int fd = f_open(p, !w && !a ? 1 : plus, w || a || plus, w, w || a, 0, a);
    if (fd < 0) return 0;
    return iob_new(fdopen(fd, w || a || plus ? "w" : "r"));
}
static int c_fopen_s(void **o, const char *p, const char *m) { *o = c_fopen(p, m); return *o ? 0 : errno; }
static void *c_fdopen(int fd, const char *m) { return fd < 3 && fd >= 0 ? iob[fd] : iob_new(fdopen(fd, m)); }
static void *c_wfopen(const u16 *p, const u16 *m) { char a[200], b[16]; return c_fopen(w2a(p, a, 200), w2a(m, b, 16)); }
static int c_fclose(void *p) { u32 i = ((u32)p - (u32)iob) / 32; FILE *f = real_of(p); if (!f) return -1; if (i < 3) return fflush(f); ireal[i] = 0; return fclose(f); }
static void *c_freopen(const char *p, const char *m, void *f) { c_fclose(f); return c_fopen(p, m); }
#define RF FILE *r = real_of(f); if (!r) return
static size_t c_fread(void *b, size_t s, size_t n, void *f) { RF 0; return s ? fread(b, s, n, r) : 0; }
static size_t c_fwrite(const void *b, size_t s, size_t n, void *f) { RF 0; return s ? fwrite(b, s, n, r) : 0; }
static int c_fseek(void *f, long o, int w) { RF -1; return fseek(r, o, w); }
static int c_fseeki64(void *f, long long o, int w) { RF -1; return fseek(r, (long)o, w); }
static long c_ftell(void *f) { RF -1; return ftell(r); }
static long long c_ftelli64(void *f) { RF -1; return ftell(r); }
static void c_rewind(void *f) { RF; rewind(r); }
static int c_feof(void *f) { RF 1; return feof(r); }
static int c_ferror(void *f) { RF 1; return ferror(r); }
static void c_clearerr(void *f) { RF; clearerr(r); }
static int c_fflush(void *f) { if (!f) { w_flushall(); return 0; } RF -1; struct wf *q = fget(fileno(r)); if (q) return save(q); return fflush(r); }
static int c_fgetc(void *f) { RF -1; if (r == stdin) fflush(stdout); int c = fgetc(r); if (c == '\r' && r != stdin) { int d = fgetc(r); if (d == '\n') return d; if (d >= 0) ungetc(d, r); } return c; }
static int c_getchar(void) { return c_fgetc(iob[0]); }
static int c_ungetc(int c, void *f) { RF -1; return ungetc(c, r); }
static char *c_fgets(char *s, int n, void *f)
{
    int k = 0, c = -1;
    while (k < n - 1 && (c = c_fgetc(f)) >= 0) { s[k++] = c; if (c == '\n') break; }
    if (!k || n < 1) return 0;
    s[k] = 0; return s;
}
static char *c_gets(char *s) { char *r = c_fgets(s, 1024, iob[0]); if (r) { int l = strlen(r); if (l && r[l - 1] == '\n') r[l - 1] = 0; } return r; }
static char *c_gets_s(char *s, u32 n) { char *r = c_fgets(s, n, iob[0]); if (r) { int l = strlen(r); if (l && r[l - 1] == '\n') r[l - 1] = 0; } return r; }
static int c_fputc(int c, void *f) { RF -1; return fputc(c, r) < 0 ? -1 : c & 255; }
static int c_putchar(int c) { return c_fputc(c, iob[1]); }
static int c_fputs(const char *s, void *f) { RF -1; return fputs(s, r); }
static int c_puts(const char *s) { fputs(s ? s : "(null)", stdout); return fputc('\n', stdout); }
static int c_fileno(void *f) { RF -1; return fileno(r); }
static int c_vfprintf(void *f, const char *m, va_list a) { RF -1; return vfprintf(r, m, a); }
static int c_fprintf(void *f, const char *m, ...) { va_list a; va_start(a, m); int r = c_vfprintf(f, m, a); va_end(a); return r; }
static int c_vprintf(const char *m, va_list a) { return vfprintf(stdout, m, a); }
static int c_printf(const char *m, ...) { va_list a; va_start(a, m); int r = vfprintf(stdout, m, a); va_end(a); return r; }
static int c_vfwprintf(void *f, const u16 *m, va_list a)
{
    RF -1; int l = wlen(m); char *u = malloc(l * 3 + 1); if (!u) return -1;
    u[rx_w2u(m, l, u)] = 0; rx_wide = 1; int n = vfprintf(r, u, a); rx_wide = 0; free(u); return n;
}
static int c_wprintf(const u16 *m, ...) { va_list a; va_start(a, m); int r = c_vfwprintf(iob[1], m, a); va_end(a); return r; }
static int c_fwprintf(void *f, const u16 *m, ...) { va_list a; va_start(a, m); int r = c_vfwprintf(f, m, a); va_end(a); return r; }
static int c_vswprintf(u16 *o, u32 n, const u16 *m, va_list a)
{
    int l = wlen(m); char *u = malloc(l * 3 + 1), *t = malloc(4096); int r = -1;
    if (u && t) { u[rx_w2u(m, l, u)] = 0; rx_wide = 1; vsnprintf(t, 4096, u, a); rx_wide = 0; r = a2w(t, o, n > 4096 ? 4096 : (int)n); }
    free(u); free(t); return r;
}
static int c_snwprintf(u16 *o, u32 n, const u16 *m, ...) { va_list a; va_start(a, m); int r = c_vswprintf(o, n, m, a); va_end(a); return r; }
static int c_putws(const u16 *s) { char b[1024]; return c_puts(w2a(s, b, 1024)); }
static int c_fputws(const u16 *s, void *f) { char b[1024]; return c_fputs(w2a(s, b, 1024), f); }
static int c_fputwc(u16 c, void *f) { char b[5]; b[rx_w2u(&c, 1, b)] = 0; return c_fputs(b, f) < 0 ? 0xFFFF : c; }
static int c__snprintf(char *o, u32 n, const char *m, ...) { va_list a; va_start(a, m); int r = vsnprintf(o, n, m, a); va_end(a); return r >= (int)n ? -1 : r; }
static int c_sprintf_s(char *o, u32 n, const char *m, ...) { va_list a; va_start(a, m); int r = vsnprintf(o, n, m, a); va_end(a); return r; }
static int c_vsprintf_s(char *o, u32 n, const char *m, va_list a) { return vsnprintf(o, n, m, a); }
static int c_vsnprintf_s(char *o, u32 n, u32 c, const char *m, va_list a) { return vsnprintf(o, c < n ? c + 1 : n, m, a); }
static int c_scanf(const char *m, ...) { va_list a; va_start(a, m); fflush(stdout); char l[256]; int r = -1; do { if (!c_fgets(l, 256, iob[0])) break; r = vsscanf(l, m, a); } while (r < 1 && l[strspn(l, " \t\n")] == 0); va_end(a); return r; }
static int c_fscanf(void *f, const char *m, ...) { va_list a; va_start(a, m); char l[256]; int r = -1; do { if (!c_fgets(l, 256, f)) break; r = vsscanf(l, m, a); } while (r < 1 && l[strspn(l, " \t\n")] == 0); va_end(a); return r; }
/* новые компиляторы (UCRT): printf внутри программы, наружу — __stdio_common_* */
static int c_common_vfprintf(u64 opt, void *f, const char *m, void *loc, va_list a) { (void)opt; (void)loc; return c_vfprintf(f, m, a); }
static int c_common_vfwprintf(u64 opt, void *f, const u16 *m, void *loc, va_list a) { (void)opt; (void)loc; return c_vfwprintf(f, m, a); }
static int c_common_vsprintf(u64 opt, char *o, u32 n, const char *m, void *loc, va_list a) { (void)loc; if (!o) n = 0; int r = vsnprintf(o, n, m, a); return r >= (int)n && n && !(opt & 2) ? -1 : r; }
static int c_common_vsprintf_s(u64 opt, char *o, u32 n, const char *m, void *loc, va_list a) { (void)opt; (void)loc; return vsnprintf(o, n, m, a); }
static int c_common_vsscanf(u64 opt, const char *s, u32 n, const char *m, void *loc, va_list a) { (void)opt; (void)n; (void)loc; return vsscanf(s, m, a); }
static int c_common_vfscanf(u64 opt, void *f, const char *m, void *loc, va_list a) { (void)opt; (void)loc; fflush(stdout); char l[256]; int r = -1; do { if (!c_fgets(l, 256, f)) break; r = vsscanf(l, m, a); } while (r < 1 && l[strspn(l, " \t\n")] == 0); return r; }
static void *c_acrt_iob(int i) { return i >= 0 && i < NIOB ? iob[i] : 0; }
static void *c_iob_func(void) { return iob; }

/* ---------- запуск программы на C ---------- */
static int commode, fmode, adjust_fdiv, app_type, mb_cur = 1; static u32 osver = 10, winver = 0x0A00, winmajor = 10, winminor;
static char **p_env = envp0; static char *p_acmd = cmdline; static u16 *g_wargv[34]; static u16 wcmd[300]; static u16 *p_wcmd = wcmd;
static char **p_argv = g_argv; static u16 **p_wargv = g_wargv; static u16 *wenv0[2]; static u16 **p_wenv = wenv0;
static int c_getmainargs(int *c, char ***v, char ***e, int glob, void *si) { (void)glob; (void)si; *c = g_argc; *v = g_argv; *e = envp0; return 0; }
static void wargs(void) { if (g_wargv[0]) return; for (int i = 0; i < g_argc; i++) { int l = strlen(g_argv[i]); g_wargv[i] = malloc(l * 2 + 2); if (g_wargv[i]) a2w(g_argv[i], g_wargv[i], l + 1); } }
static int c_wgetmainargs(int *c, u16 ***v, u16 ***e, int glob, void *si) { (void)glob; (void)si; wargs(); *c = g_argc; *v = g_wargv; *e = wenv0; return 0; }
static int c_zero(void) { return 0; }
static int c_one(void) { return 1; }
static void c_initterm(void (**a)(void), void (**b)(void)) { for (; a < b; a++) if (*a) exe_call(*a, 0, 0, 0); }
static int c_initterm_e(void (**a)(void), void (**b)(void)) { for (; a < b; a++) if (*a) { int r = exe_call(*a, 0, 0, 0); if (r) return r; } return 0; }
static void c_exit(int c) { quit(c, 1); }
static void c__exit(int c) { quit(c, 0); }
static void c_cexit(void) { while (n_onexit) exe_call(onexit_f[--n_onexit], 0, 0, 0); w_flushall(); }
static void c_abort(void) { die("the program called abort()", ""); }
static void *c_onexit(void (*f)(void)) { if (n_onexit >= 32) return 0; onexit_f[n_onexit++] = f; return f; }
static int c_atexit(void (*f)(void)) { return c_onexit(f) ? 0 : -1; }
static int c_reg_onexit(void *t, void (*f)(void)) { (void)t; return c_atexit(f); }
static void c_amsg_exit(int n) { char b[16]; sprintf(b, "R60%02d", n); die("the C library of the program stopped it: ", b); }
static int *c_errno(void) { return &errno; }
static int *p_argc(void) { return &g_argc; } static void *p_argvf(void) { return &p_argv; } static void *p_wargvf(void) { wargs(); return &p_wargv; }
static void *p_envf(void) { return &p_env; } static void *p_fmodef(void) { return &fmode; } static void *p_commodef(void) { return &commode; } static void *p_acmdf(void) { return &p_acmd; } static void *p_wcmdf(void) { return &p_wcmd; }
static void *c_narrow_env(void) { return envp0; }
static char *c_getenv(const char *n) { int l = strlen(n); for (int i = 0; envp0[i]; i++) if (!strncasecmp(envp0[i], n, l) && envp0[i][l] == '=') return envp0[i] + l + 1; return 0; }
static int c_system(const char *s)
{
    fflush(stdout);
    if (!s) return 1;
    if (!strcasecmp(s, "cls")) { sys(9, 0, 0, 0); return 0; }
    if (!strncasecmp(s, "pause", 5)) { printf("Press any key to continue . . . "); fflush(stdout); sys(4, 0, 0, 0); printf("\n"); return 0; }
    if (!strncasecmp(s, "color", 5) || !strncasecmp(s, "chcp", 4) || !strncasecmp(s, "title", 5) || !strncasecmp(s, "mode", 4)) { if (!strncasecmp(s, "chcp ", 5)) out_cp = atoi(s + 5); return 0; }
    return 1;
}
static int c_seh(void) { return 1; }
static char *c_setlocale(int c, const char *l) { (void)c; (void)l; return "C"; }
static void *c_localeconv(void) { static u32 l[24]; if (!l[0]) { for (int i = 0; i < 10; i++) l[i] = (u32)""; l[0] = (u32)"."; memset(l + 10, 127, 8); } return l; }

/* ---------- строки и числа, которых нет в rlibc ---------- */
static char *c_strupr(char *s) { for (char *p = s; *p; p++) *p = toupper((u8)*p); return s; }
static char *c_strlwr(char *s) { for (char *p = s; *p; p++) *p = tolower((u8)*p); return s; }
static char *c_strrev(char *s) { int l = strlen(s); for (int i = 0; i < l / 2; i++) { char t = s[i]; s[i] = s[l - 1 - i]; s[l - 1 - i] = t; } return s; }
static char *c_ultoa(u32 v, char *o, int b) { char t[34]; int k = 0, n = 0; if (b < 2 || b > 36) { *o = 0; return o; } do t[k++] = "0123456789abcdefghijklmnopqrstuvwxyz"[v % b]; while (v /= b); while (k) o[n++] = t[--k]; o[n] = 0; return o; }
static char *c_itoa(int v, char *o, int b) { if (v < 0 && b == 10) { *o = '-'; c_ultoa(-(u32)v, o + 1, b); return o; } return c_ultoa(v, o, b); }
static char *c_i64toa(long long v, char *o, int b) { char t[66]; int k = 0, n = 0; u64 u = v < 0 && b == 10 ? -(u64)v : (u64)v; if (b < 2 || b > 36) { *o = 0; return o; } do t[k++] = "0123456789abcdefghijklmnopqrstuvwxyz"[u % b]; while (u /= b); if (v < 0 && b == 10) o[n++] = '-'; while (k) o[n++] = t[--k]; o[n] = 0; return o; }
static int c_strcpy_s(char *d, u32 n, const char *s) { u32 l = strlen(s); if (l >= n) { if (n) *d = 0; return 34; } memcpy(d, s, l + 1); return 0; }
static int c_strcat_s(char *d, u32 n, const char *s) { u32 k = strnlen(d, n); return k >= n ? 22 : c_strcpy_s(d + k, n - k, s); }
static int c_strncpy_s(char *d, u32 n, const char *s, u32 c) { u32 l = strnlen(s, c); if (l >= n) { if (c != 0xFFFFFFFFu) { if (n) *d = 0; return 34; } l = n - 1; } memcpy(d, s, l); d[l] = 0; return 0; }
static int c_memcpy_s(void *d, u32 n, const void *s, u32 c) { if (c > n) return 34; memmove(d, s, c); return 0; }
static int c_rand(void) { return rand() & 0x7FFF; }
static double c_fabs(double x) { return x < 0 ? -x : x; }
static double c_hypot(double a, double b) { return sqrt(a * a + b * b); }
static double c_difftime(long a, long b) { return (double)a - b; }
static u16 *c_wcscpy(u16 *d, const u16 *s) { u16 *r = d; while ((*d++ = *s++)) ; return r; }
static u16 *c_wcscat(u16 *d, const u16 *s) { c_wcscpy(d + wlen(d), s); return d; }
static int c_wcscmp(const u16 *a, const u16 *b) { while (*a && *a == *b) a++, b++; return *a - *b; }
static int c_wcsicmp(const u16 *a, const u16 *b) { while (*a && (*a < 128 ? tolower(*a) : *a) == (*b < 128 ? tolower(*b) : *b)) a++, b++; return *a - *b; }
static int c_wcsncmp(const u16 *a, const u16 *b, u32 n) { for (; n; n--, a++, b++) { if (*a != *b) return *a - *b; if (!*a) break; } return 0; }
static u16 *c_wcsncpy(u16 *d, const u16 *s, u32 n) { u32 i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
static u16 *c_wcschr(const u16 *s, u16 c) { for (;; s++) { if (*s == c) return (u16 *)s; if (!*s) return 0; } }
static u16 *c_wcsrchr(const u16 *s, u16 c) { const u16 *r = 0; for (;; s++) { if (*s == c) r = s; if (!*s) return (u16 *)r; } }
static u16 *c_wcsstr(const u16 *h, const u16 *n) { int l = wlen(n); for (; ; h++) { if (!c_wcsncmp(h, n, l)) return (u16 *)h; if (!*h) return 0; } }
static u16 *c_wcsdup(const u16 *s) { int l = wlen(s) * 2 + 2; u16 *p = malloc(l); if (p) memcpy(p, s, l); return p; }
static int c_wtoi(const u16 *s) { char b[40]; return atoi(w2a(s, b, 40)); }
static u32 c_mbstowcs(u16 *o, const char *s, u32 n) { if (!o) return strlen(s); return a2w(s, o, n); }
static u32 c_wcstombs(char *o, const u16 *s, u32 n) { if (!o) return wlen(s) * 3; w2a(s, o, n); return strlen(o); }
static int c_getch(void) { fflush(stdout); int c = sys(4, 0, 0, 0); static const char ext[] = "HPKMGOSIQ"; static int more; if (more) { c = more; more = 0; return c; } if (c >= 0x80 && c <= 0x88) { more = ext[c - 0x80]; return 0xE0; } return c == '\n' ? '\r' : c; }
static int c_getche(void) { int c = c_getch(); c_putchar(c); fflush(stdout); return c; }
static int c_kbhit(void) { fflush(stdout); return rx_key_ready(); }
static int c_putch(int c) { return c_putchar(c); }
static long long c_time64(long long *t) { long long v = (u32)time(0); if (t) *t = v; return v; }
static long c_time32(long *t) { long v = time(0); if (t) *t = v; return v; }
static struct tm *c_localtime64(const long long *t) { time_t v = (time_t)*t; return localtime(&v); }
static int c_localtime64_s(struct tm *o, const long long *t) { *o = *c_localtime64(t); return 0; }
static long long c_mktime64(struct tm *t) { return mktime(t); }
static u32 c_strftime(char *o, u32 n, const char *f, const struct tm *t)
{
    static const char *const d[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const m[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    u32 k = 0;
    for (; *f; f++) {
        char b[64];
        if (*f != '%') { b[0] = *f; b[1] = 0; }
        else switch (*++f) {
            case 'Y': sprintf(b, "%04d", t->tm_year + 1900); break; case 'y': sprintf(b, "%02d", t->tm_year % 100); break;
            case 'm': sprintf(b, "%02d", t->tm_mon + 1); break; case 'd': sprintf(b, "%02d", t->tm_mday); break;
            case 'H': sprintf(b, "%02d", t->tm_hour); break; case 'I': sprintf(b, "%02d", t->tm_hour % 12 ? t->tm_hour % 12 : 12); break;
            case 'M': sprintf(b, "%02d", t->tm_min); break; case 'S': sprintf(b, "%02d", t->tm_sec); break; case 'p': strcpy(b, t->tm_hour < 12 ? "AM" : "PM"); break;
            case 'A': strcpy(b, d[t->tm_wday % 7]); break; case 'a': sprintf(b, "%.3s", d[t->tm_wday % 7]); break;
            case 'B': strcpy(b, m[t->tm_mon % 12]); break; case 'b': sprintf(b, "%.3s", m[t->tm_mon % 12]); break;
            case 'j': sprintf(b, "%03d", t->tm_yday + 1); break; case 'x': sprintf(b, "%02d/%02d/%02d", t->tm_mon + 1, t->tm_mday, t->tm_year % 100); break;
            case 'X': sprintf(b, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec); break;
            case 'c': sprintf(b, "%.3s %.3s %2d %02d:%02d:%02d %d", d[t->tm_wday % 7], m[t->tm_mon % 12], t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec, t->tm_year + 1900); break;
            case '%': strcpy(b, "%"); break; case 0: f--; b[0] = 0; break; default: b[0] = 0;
        }
        u32 l = strlen(b); if (k + l >= n) return 0; memcpy(o + k, b, l); k += l;
    }
    if (n) o[k] = 0;
    return k;
}
static char *c_asctime(const struct tm *t) { static char b[40]; c_strftime(b, 40, "%a %b %d %H:%M:%S %Y\n", t); return b; }
static char *c_ctime32(const long *t) { time_t v = *t; return c_asctime(localtime(&v)); }
static char *c_ctime64(const long long *t) { time_t v = (time_t)*t; return c_asctime(localtime(&v)); }
static int c_open(const char *p, int fl, ...) { int m = fl & 3; return f_open(p, m != 1, m != 0, !!(fl & 0x200), !!(fl & 0x100), !!(fl & 0x400), !!(fl & 8)); }
static int c_unlink(const char *p) { char t[160]; int r = sys(32, (int)where(p, t), 0, 0); if (r) { errno = ENOENT; last_err = 2; } return r; }
static int c_rename(const char *a, const char *b) { char t[160], q[160]; return sys(34, (int)where(a, t), (int)where(b, q), 0); }
static int c_mkdir(const char *p) { char t[160]; return sys(33, (int)where(p, t), 0, 0); }
static int c_access(const char *p, int m) { (void)m; char t[160]; unsigned z; if (k_stat(where(p, t), &z)) return 0; errno = ENOENT; return -1; }
static char *c_getcwd(char *b, int n) { if (!b) b = malloc(n > 4 ? n : 4); if (b) strcpy(b, "C:\\"); return b; }
/* целые 64 бита, которые компилятор Microsoft зовёт функциями (аргументы снимает сама функция) */
static W long long m_alldiv(long long a, long long b) { return b ? a / b : 0; } static W long long m_allrem(long long a, long long b) { return b ? a % b : 0; }
static W u64 m_aulldiv(u64 a, u64 b) { return b ? a / b : 0; } static W u64 m_aullrem(u64 a, u64 b) { return b ? a % b : 0; } static W long long m_allmul(long long a, long long b) { return a * b; }
__asm__(".text\nm_ftol: sub $8, %esp\n fisttpll (%esp)\n pop %eax\n pop %edx\n ret\n"      /* st0 -> edx:eax */
        "m_chkstk: push %ecx\n lea 8(%esp), %ecx\n sub %eax, %ecx\n mov %esp, %eax\n mov %ecx, %esp\n mov (%eax), %ecx\n mov 4(%eax), %eax\n push %eax\n ret\n"   /* _chkstk/_alloca: esp -= eax */
        "m_CIsqrt: fsqrt\n ret\nm_CIsin: fsin\n ret\nm_CIcos: fcos\n ret\n"
        "m_CIpow: sub $16, %esp\n fstpl 8(%esp)\n fstpl (%esp)\n call pow\n add $16, %esp\n ret\n"
        "m_CIfmod: sub $16, %esp\n fstpl 8(%esp)\n fstpl (%esp)\n call fmod\n add $16, %esp\n ret\n"
        "m_CIlog: sub $8, %esp\n fstpl (%esp)\n call log\n add $8, %esp\n ret\nm_CIlog10: sub $8, %esp\n fstpl (%esp)\n call log10\n add $8, %esp\n ret\n"
        "m_CIexp: sub $8, %esp\n fstpl (%esp)\n call exp\n add $8, %esp\n ret\nm_CIatan: fld1\n fpatan\n ret\n");
extern void m_ftol(void), m_chkstk(void), m_CIsqrt(void), m_CIsin(void), m_CIcos(void), m_CIpow(void), m_CIfmod(void), m_CIlog(void), m_CIlog10(void), m_CIexp(void), m_CIatan(void);

/* ---------- kernel32 ---------- */
#define HFD(h) ((int)(h) / 4 - 1)                          /* ручки: 4, 8, 12 — ввод, вывод, ошибки; дальше — файлы */
#define FDH(f) (((f) + 1) * 4)
#define INVALID (-1)
static W int k_GetStdHandle(int n) { return n == -10 ? 4 : n == -11 ? 8 : n == -12 ? 12 : INVALID; }
static W int k_one1(int a) { (void)a; return 1; } static W int k_one2(int a, int b) { (void)a; (void)b; return 1; }
static W int k_zero0(void) { return 0; } static W int k_zero1(int a) { (void)a; return 0; } static W int k_zero2(int a, int b) { (void)a; (void)b; return 0; } static W int k_zero3(int a, int b, int c) { (void)a; (void)b; (void)c; return 0; }
static W int k_zero4(int a, int b, int c, int d) { (void)a; (void)b; (void)c; (void)d; return 0; } static W int k_one4(int a, int b, int c, int d) { (void)a; (void)b; (void)c; (void)d; return 1; }
static W u32 k_GetLastError(void) { return last_err; } static W void k_SetLastError(u32 e) { last_err = e; }
static W void k_ExitProcess(int c) { quit(c, 0); } static W int k_TerminateProcess(int h, int c) { (void)h; quit(c, 0); return 0; }
static W int k_WriteFile(int h, const void *b, u32 n, u32 *w, void *o) { (void)o; if (w) *w = 0; int fd = HFD(h); if (fd == 1 || fd == 2) fflush(stdout); int r = write(fd, b, n); if (r < 0) { last_err = 6; return 0; } if (w) *w = r; return 1; }
static int line_in(char *b, int n) { char *r = c_fgets(b, n, iob[0]); return r ? (int)strlen(r) : 0; }
static W int k_ReadFile(int h, char *b, u32 n, u32 *w, void *o)
{
    (void)o; int fd = HFD(h), r;
    if (fd == 0) { char l[258]; r = line_in(l, n > 256 ? 257 : (int)n > 2 ? (int)n - 1 : (int)n + 1); if (r && l[r - 1] == '\n' && (u32)r < n) { l[r - 1] = '\r'; l[r++] = '\n'; } memcpy(b, l, r); }
    else r = read(fd, b, n);
    if (r < 0) { last_err = 6; if (w) *w = 0; return 0; }
    if (w) *w = r;
    return 1;
}
static W int k_WriteConsoleA(int h, const char *b, u32 n, u32 *w, void *r) { (void)r; return k_WriteFile(h, b, n, w, 0); }
static W int k_WriteConsoleW(int h, const u16 *b, u32 n, u32 *w, void *r) { (void)h; (void)r; fflush(stdout); char t[260]; for (u32 i = 0; i < n; ) { u32 k = n - i > 80 ? 80 : n - i; con_write(t, rx_w2u(b + i, k, t)); i += k; } if (w) *w = n; return 1; }
static W int k_ReadConsoleA(int h, char *b, u32 n, u32 *w, void *r) { (void)r; return k_ReadFile(h, b, n, w, 0); }
static W int k_ReadConsoleW(int h, u16 *b, u32 n, u32 *w, void *r) { (void)r; char t[258]; u32 g; if (!k_ReadFile(h, t, n > 256 ? 256 : n, &g, 0)) return 0; for (u32 i = 0; i < g; i++) b[i] = cp2u((u8)t[i], 866); if (w) *w = g; return 1; }
static W int k_CloseHandle(int h) { int fd = HFD(h); if (fd >= 3) close(fd); return 1; }
static W int k_CreateFileA(const char *p, u32 acc, u32 sh, void *sa, u32 disp, u32 fl, int t)
{
    (void)sh; (void)sa; (void)fl; (void)t;
    if (!strcasecmp(p, "CONOUT$")) return 8; if (!strcasecmp(p, "CONIN$")) return 4;
    int wr = !!(acc & 0x50000006u), rd = (acc & 0x90000001u) || !wr;
    last_err = 0;
    int fd = f_open(p, rd, wr, disp == 2 || disp == 5, disp == 1 || disp == 2 || disp == 4, disp == 1, 0);
    return fd < 0 ? INVALID : FDH(fd);
}
static W int k_CreateFileW(const u16 *p, u32 a, u32 s, void *sa, u32 d, u32 f, int t) { char b[200]; return k_CreateFileA(w2a(p, b, 200), a, s, sa, d, f, t); }
static W u32 k_SetFilePointer(int h, int lo, int *hi, u32 m) { (void)hi; int r = lseek(HFD(h), lo, m); if (r < 0) last_err = 131; return r; }
static W int k_SetFilePointerEx(int h, long long o, long long *np, u32 m) { int r = lseek(HFD(h), (long)o, m); if (np) *np = r; return r >= 0; }
static W int k_SetEndOfFile(int h) { struct wf *f = fget(HFD(h)); if (!f || !f->wr) return 0; if (f->pos < f->len) f->len = f->pos; f->dirty = 1; return 1; }
static W u32 k_GetFileSize(int h, u32 *hi) { int fd = HFD(h); if (hi) *hi = 0; struct wf *f = fget(fd); if (!f) { last_err = 6; return INVALID; } int c = lseek(fd, 0, 1), e = lseek(fd, 0, 2); lseek(fd, c, 0); return e; }
static W int k_GetFileSizeEx(int h, long long *o) { u32 r = k_GetFileSize(h, 0); *o = r; return r != (u32)INVALID; }
static W int k_FlushFileBuffers(int h) { struct wf *f = fget(HFD(h)); if (f) save(f); return 1; }
static W u32 k_GetFileType(int h) { int fd = HFD(h); return fd >= 0 && fd < 3 ? 2 : fget(fd) ? 1 : 0; }
static W int k_GetConsoleMode(int h, u32 *m) { int fd = HFD(h); if (fd < 0 || fd > 2) { last_err = 6; return 0; } *m = fd ? 3 : 0x1F7; return 1; }
static W u32 k_GetConsoleCP(void) { return out_cp; } static W int k_SetConsoleOutputCP(u32 c) { out_cp = c; return 1; }
static u32 con_attr = 7;
static W int k_SetConsoleTextAttribute(int h, u32 a) { (void)h; fflush(stdout); con_attr = a; static const u8 m[8] = { 0, 1, 2, 3, 4, 5, 6, 7 }; sys(8, m[a & 7] | (a & 8), 0, 0); return 1; }
static W int k_GetConsoleScreenBufferInfo(int h, u16 *o) { (void)h; u32 s = sys(44, 0, 0, 0); o[0] = s & 0xFFFF; o[1] = s >> 16; o[2] = o[3] = 0; o[4] = con_attr; o[5] = o[6] = 0; o[7] = o[0] - 1; o[8] = o[1] - 1; o[9] = o[0]; o[10] = o[1]; return 1; }
static W int k_FillConsole(int h, int c, u32 n, u32 xy, u32 *w) { (void)h; (void)c; if (w) *w = n; if (!xy && n > 1000) { fflush(stdout); sys(9, 0, 0, 0); } return 1; }   /* так чистят экран */
static W int k_GetConsoleCursorInfo(int h, u32 *o) { (void)h; o[0] = 25; o[1] = 1; return 1; }
static W int k_Beep(u32 f, u32 ms) { rx_note(f, ms); rx_sleep(ms); return 1; } static W void k_Sleep(u32 ms) { fflush(stdout); rx_sleep(ms); }
static W u32 k_GetTickCount(void) { return rx_ms(); } static W u64 k_GetTickCount64(void) { return rx_ms(); }
static W int k_QPC(u64 *o) { *o = (u64)rx_ms() * 1000; return 1; } static W int k_QPF(u64 *o) { *o = 1000000; return 1; }
static W void k_FileTime(u64 *o) { *o = ((u64)(u32)time(0) + 11644473600ULL) * 10000000ULL; }
static W void k_GetLocalTime(u16 *o) { time_t v = time(0); struct tm *t = localtime(&v); o[0] = t->tm_year + 1900; o[1] = t->tm_mon + 1; o[2] = t->tm_wday; o[3] = t->tm_mday; o[4] = t->tm_hour; o[5] = t->tm_min; o[6] = t->tm_sec; o[7] = rx_ms() % 1000; }
static W int k_GetTimeZone(void *o) { memset(o, 0, 172); return 0; }
static W int k_GetCurrentProcess(void) { return -1; } static W int k_GetCurrentThread(void) { return -2; } static W u32 k_GetPid(void) { return 100; }
static W char *k_GetCommandLineA(void) { return cmdline; } static W u16 *k_GetCommandLineW(void) { return wcmd; }
static W void k_GetStartupInfo(u32 *o) { memset(o, 0, 68); o[0] = 68; o[14] = 4; o[15] = 8; o[16] = 12; }
static W u32 k_GetModuleHandleA(const char *n) { if (!n) return img; if (strstr(n, ".exe")) return img; return 0x77000000; }
static W u32 k_GetModuleHandleW(const u16 *n) { char b[80]; return n ? k_GetModuleHandleA(w2a(n, b, 80)) : img; }
static W int k_GetModuleHandleExW(u32 f, const u16 *n, u32 *o) { (void)f; (void)n; *o = img; return 1; }
static W u32 k_LoadLibraryA(const char *n) { (void)n; return 0x77000000; } static W u32 k_LoadLibraryExW(const u16 *n, int a, int b) { (void)n; (void)a; (void)b; return 0x77000000; }
static W u32 k_GetModuleFileNameA(int h, char *o, u32 n) { (void)h; strncpy(o, g_argv[0], n); if (n) o[n - 1] = 0; return strlen(o); }
static W u32 k_GetModuleFileNameW(int h, u16 *o, u32 n) { (void)h; return a2w(g_argv[0], o, n); }
static void *find(const char *n);
static W void *k_GetProcAddress(int h, const char *n) { (void)h; void *p = (u32)n > 0xFFFF ? find(n) : 0; if (!p) last_err = 127; return p; }
static W void *k_GetEnvironmentStrings(void) { static char e[64]; char *p = e; for (int i = 0; envp0[i]; i++) { strcpy(p, envp0[i]); p += strlen(p) + 1; } *p = 0; return e; }
static W void *k_GetEnvironmentStringsW(void) { static u16 e[80]; u16 *p = e; for (int i = 0; envp0[i]; i++) p += a2w(envp0[i], p, 40) + 1; *p = 0; return e; }
static W u32 k_GetEnvironmentVariableA(const char *n, char *o, u32 m) { char *v = c_getenv(n); if (!v) { last_err = 203; return 0; } u32 l = strlen(v); if (l >= m) return l + 1; strcpy(o, v); return l; }
static W u32 k_GetEnvironmentVariableW(const u16 *n, u16 *o, u32 m) { char b[80]; char *v = c_getenv(w2a(n, b, 80)); if (!v) { last_err = 203; return 0; } u32 l = strlen(v); if (l >= m) return l + 1; return a2w(v, o, m); }
static W void *k_HeapAlloc(int h, u32 f, u32 n) { (void)h; void *p = malloc(n ? n : 1); if (p && (f & 8)) memset(p, 0, n); if (!p) last_err = 8; return p; }
static W void *k_HeapReAlloc(int h, u32 f, void *p, u32 n) { (void)h; u32 was = p ? ((u32 *)p)[-4] : 0; void *q = realloc(p, n ? n : 1); if (q && (f & 8) && n > was) memset((char *)q + was, 0, n - was); return q; }
static W int k_HeapFree(int h, u32 f, void *p) { (void)h; (void)f; free(p); return 1; }
static W u32 k_HeapSize(int h, u32 f, void *p) { (void)h; (void)f; return p ? ((u32 *)p)[-4] : 0; }                /* struct blk: size — первым, 16 байт до данных */
static u32 c_msize(void *p) { return p ? ((u32 *)p)[-4] : 0; }
static W int k_GetProcessHeap(void) { return 0x1000; } static W int k_HeapCreate(u32 a, u32 b, u32 c) { (void)a; (void)b; (void)c; return 0x2000; }
static W void *k_LocalAlloc(u32 f, u32 n) { return k_HeapAlloc(0, f & 0x40 ? 8 : 0, n); } static W void *k_LocalFree(void *p) { free(p); return 0; } static W void *k_Lock(void *p) { return p; } static W void *k_LocalReAlloc(void *p, u32 n, u32 f) { (void)f; return realloc(p, n); }
static W void *k_VirtualAlloc(void *a, u32 n, u32 t, u32 p) { (void)t; (void)p; if (a) return a; if (n > 0x400000) { last_err = 8; return 0; } char *r = malloc(n + 4096 + 16); if (!r) { last_err = 8; return 0; } char *q = (char *)(((u32)r + 4096 + 15) & ~4095u); ((void **)q)[-1] = r; memset(q, 0, n); return q; }
static W int k_VirtualFree(void *p, u32 n, u32 t) { (void)n; if (p && (t & 0x8000)) free(((void **)p)[-1]); return 1; }
static W int k_VirtualProtect(void *a, u32 n, u32 p, u32 *o) { (void)a; (void)n; (void)p; if (o) *o = 4; return 1; }
static W u32 k_VirtualQuery(u32 a, u32 *o, u32 n) { (void)n; o[0] = a & ~4095u; o[1] = img; o[2] = 4; o[3] = 0x1000; o[4] = 0x1000; o[5] = 4; o[6] = 0x1000000; return 28; }
static u32 tls[64]; static int ntls;
static W u32 k_TlsAlloc(void) { return ntls < 64 ? (u32)ntls++ : 0xFFFFFFFFu; } static W u32 k_FlsAlloc(void *f) { (void)f; return k_TlsAlloc(); }
static W u32 k_TlsGetValue(u32 i) { last_err = 0; return i < 64 ? tls[i] : 0; } static W int k_TlsSetValue(u32 i, u32 v) { if (i >= 64) return 0; tls[i] = v; return 1; }
static W int k_InterlockedIncrement(int *p) { return ++*p; } static W int k_InterlockedDecrement(int *p) { return --*p; } static W int k_InterlockedExchange(int *p, int v) { int o = *p; *p = v; return o; } static W int k_InterlockedExchangeAdd(int *p, int v) { int o = *p; *p += v; return o; }
static W int k_InterlockedCompareExchange(int *p, int v, int c) { int o = *p; if (o == c) *p = v; return o; }
static W int k_InitOnce(u32 *o, void *f, void *p, void **c) { if (!*o) { *o = 2; return exe_call(f, (int)o, (int)p, (int)c); } return 1; }
static W int k_InitCS2(u32 *c, u32 n) { (void)n; memset(c, 0, 24); return 1; } static W void k_CS(void *c) { (void)c; } static W int k_InitCS3(u32 *c, u32 n, u32 f) { (void)n; (void)f; memset(c, 0, 24); return 1; }
static W int k_InitSList(u32 *h) { h[0] = h[1] = 0; return 0; }
static W u32 k_GetVersion(void) { return 0x23F0000A; }
static W int k_GetVersionExA(u32 *o) { o[1] = 10; o[2] = 0; o[3] = 9200; o[4] = 2; return 1; }
static W int k_CpuFeature(u32 f) { return f == 0 || f == 6 || f == 10 || f == 8; }
static W void k_GetSystemInfo(u32 *o) { memset(o, 0, 36); o[1] = 4096; o[2] = 0x10000; o[3] = 0x7FFEFFFF; o[4] = 1; o[5] = 1; o[6] = 586; o[7] = 0x10000; }
static W u32 k_GetACP(void) { return 1251; } static W u32 k_GetOEMCP(void) { return 866; } static W int k_IsValidCP(u32 c) { return c == 1251 || c == 866 || c == 65001 || c == 1252 || c == 437; }
static W int k_GetCPInfo(u32 c, u8 *o) { memset(o, 0, 18); *(u32 *)o = c == 65001 ? 4 : 1; o[4] = '?'; return 1; }
static W int k_MB2WC(u32 cp, u32 f, const char *s, int n, u16 *o, int max)
{
    (void)f; if (n < 0) n = strlen(s) + 1;
    if (cp == 0 || cp == 3) cp = 1251; else if (cp == 1) cp = 866;
    int k = 0;
    for (int i = 0; i < n; ) {
        int l = 1, u = cp == 65001 ? utf8_get((const u8 *)s + i, n - i, &l) : cp2u((u8)s[i], cp);
        if (u < 0) { u = 0xFFFD; l = 1; }
        int c = u > 0xFFFF ? 2 : 1;
        if (max) { if (k + c > max) { last_err = 122; return 0; } if (c == 2) { o[k] = 0xD800 + ((u - 0x10000) >> 10); o[k + 1] = 0xDC00 + ((u - 0x10000) & 1023); } else o[k] = u; }
        k += c; i += l;
    }
    return k;
}
static W int k_WC2MB(u32 cp, u32 f, const u16 *s, int n, char *o, int max, const char *d, int *used)
{
    (void)f; (void)d; if (n < 0) n = wlen(s) + 1; if (used) *used = 0;
    if (cp == 0 || cp == 3) cp = 1251; else if (cp == 1) cp = 866;
    int k = 0;
    for (int i = 0; i < n; i++) {
        char t[4]; int l = 1;
        if (cp == 65001) { int two = s[i] >= 0xD800 && s[i] < 0xDC00 && i + 1 < n; l = rx_w2u(s + i, two ? 2 : 1, t); if (two && l == 4) i++; else if (two) l = utf8_put('?', t); } else t[0] = u2cp(s[i], cp);
        if (max) { if (k + l > max) { last_err = 122; return 0; } memcpy(o + k, t, l); }
        k += l;
    }
    return k;
}
static int wup(int c) { return c < 128 ? toupper(c) : c >= 0x430 && c < 0x450 ? c - 32 : c; } static int wlow(int c) { return c < 128 ? tolower(c) : c >= 0x410 && c < 0x430 ? c + 32 : c; }
static W int k_LCMapStringW(u32 lc, u32 f, const u16 *s, int n, u16 *o, int max) { (void)lc; if (n < 0) n = wlen(s) + 1; if (!max) return n; if (n > max) { last_err = 122; return 0; } for (int i = 0; i < n; i++) o[i] = f & 0x200 ? wup(s[i]) : f & 0x100 ? wlow(s[i]) : s[i]; return n; }
static W int k_LCMapStringEx(const u16 *lc, u32 f, const u16 *s, int n, u16 *o, int max, void *a, void *b, int c) { (void)lc; (void)a; (void)b; (void)c; return k_LCMapStringW(0, f, s, n, o, max); }
static W int k_LCMapStringA(u32 lc, u32 f, const char *s, int n, char *o, int max) { (void)lc; if (n < 0) n = strlen(s) + 1; if (!max) return n; if (n > max) return 0; for (int i = 0; i < n; i++) o[i] = f & 0x200 ? toupper((u8)s[i]) : f & 0x100 ? tolower((u8)s[i]) : s[i]; return n; }
static int ctype1(int c) { int r = 0; if (c >= 'A' && c <= 'Z') r |= 0x101; if (c >= 'a' && c <= 'z') r |= 0x102; if (c >= '0' && c <= '9') r |= 4; if (c < 128 && isspace(c)) r |= 8; if (c < 128 && ispunct(c)) r |= 16; if (c < 32 || c == 127) r |= 32; if (c == ' ' || c == 9) r |= 64; if (c < 128 && isxdigit(c)) r |= 128; if (c >= 0x400 && c < 0x460) r |= 0x100 | (wlow(c) == c ? 2 : 1); return r; }
static W int k_GetStringTypeW(u32 t, const u16 *s, int n, u16 *o) { if (n < 0) n = wlen(s) + 1; for (int i = 0; i < n; i++) o[i] = t == 1 ? ctype1(s[i]) : 0; return 1; }
static W int k_GetStringTypeA(u32 lc, u32 t, const char *s, int n, u16 *o) { (void)lc; if (n < 0) n = strlen(s) + 1; for (int i = 0; i < n; i++) o[i] = t == 1 ? ctype1(cp2u((u8)s[i], 1251)) : 0; return 1; }
static W int k_CompareStringW(u32 lc, u32 f, const u16 *a, int n, const u16 *b, int m) { (void)lc; if (n < 0) n = wlen(a); if (m < 0) m = wlen(b); for (int i = 0; ; i++) { if (i >= n || i >= m) return n == m ? 2 : n < m ? 1 : 3; int x = a[i], y = b[i]; if (f & 1) x = wup(x), y = wup(y); if (x != y) return x < y ? 1 : 3; } }
static W int k_CompareStringA(u32 lc, u32 f, const char *a, int n, const char *b, int m) { (void)lc; if (n < 0) n = strlen(a); if (m < 0) m = strlen(b); for (int i = 0; ; i++) { if (i >= n || i >= m) return n == m ? 2 : n < m ? 1 : 3; int x = cp2u((u8)a[i], 1251), y = cp2u((u8)b[i], 1251); if (f & 1) x = wup(x), y = wup(y); if (x != y) return x < y ? 1 : 3; } }
static W int k_RtlUnwind(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static W void k_RaiseException(u32 code, u32 f, u32 n, void *a) { (void)f; (void)n; (void)a; char b[60]; sprintf(b, "0x%08X%s", code, code == 0xE06D7363 ? " (C++ throw is not supported yet)" : ""); die("the program raised an exception ", b); }
static W int k_FormatMessageA(u32 f, void *s, u32 id, u32 l, char *o, u32 n, void *a) { (void)s; (void)l; (void)a; char b[60]; sprintf(b, id == 2 ? "The system cannot find the file specified.\r\n" : id == 5 ? "Access is denied.\r\n" : "Error %u\r\n", id); char *d = o; if (f & 0x100) { d = malloc(64); if (!d) return 0; *(char **)o = d; } else if (strlen(b) >= n) return 0; strcpy(d, b); return strlen(b); }
static W int k_DeleteFileA(const char *p) { return !c_unlink(p); } static W int k_DeleteFileW(const u16 *p) { char b[200]; return !c_unlink(w2a(p, b, 200)); } static W int k_MoveFileA(const char *a, const char *b) { return !c_rename(a, b); }
static W int k_CreateDirectoryA(const char *p, void *s) { (void)s; return !c_mkdir(p); } static W int k_CreateDirectoryW(const u16 *p, void *s) { (void)s; char b[200]; return !c_mkdir(w2a(p, b, 200)); }
static W u32 k_GetFileAttributesA(const char *p) { char t[160]; unsigned z; int r = k_stat(where(p, t), &z); if (!r) { last_err = 2; return INVALID; } return r == 2 ? 16 : 32; } static W u32 k_GetFileAttributesW(const u16 *p) { char b[200]; return k_GetFileAttributesA(w2a(p, b, 200)); }
static W u32 k_GetCurrentDirectoryA(u32 n, char *o) { if (n < 4) return 4; strcpy(o, "C:\\"); return 3; } static W u32 k_GetCurrentDirectoryW(u32 n, u16 *o) { if (n < 4) return 4; return a2w("C:\\", o, n); }
static W u32 k_GetTempPathA(u32 n, char *o) { return k_GetCurrentDirectoryA(n, o); } static W u32 k_GetFullPathNameA(const char *p, u32 n, char *o, char **e) { u32 l = strlen(p); if (l >= n) return l + 1; strcpy(o, p); if (e) { char *s = strrchr(o, '\\'); *e = s ? s + 1 : o; } return l; }
static struct { DIR *d; char pat[60], dir[160]; } FF[4];
static int wild(const char *p, const char *s) { for (; *p; p++, s++) { if (*p == '*') { while (*p == '*') p++; if (!*p || !strcmp(p, ".*")) return 1; for (; *s; s++) if (wild(p, s)) return 1; return 0; } if (!*s || (*p != '?' && tolower((u8)*p) != tolower((u8)*s))) return 0; } return !*s; }
static W int k_FindNextFileA(int h, u32 *o) { int i = (h - 0x5000) / 4; if (i < 0 || i > 3 || !FF[i].d) return 0; struct dirent *e; while ((e = readdir(FF[i].d))) if (wild(FF[i].pat, e->d_name)) { memset(o, 0, 320); o[0] = e->d_type == 4 ? 16 : 32; char p[230]; unsigned z; snprintf(p, 230, "%s/%s", FF[i].dir, e->d_name); k_stat(p, &z); o[8] = z; strcpy((char *)(o + 11), e->d_name); return 1; } last_err = 18; return 0; }
static W int k_FindClose(int h) { int i = (h - 0x5000) / 4; if (i >= 0 && i < 4 && FF[i].d) { closedir(FF[i].d); FF[i].d = 0; } return 1; }
static W int k_FindFirstFileA(const char *p, u32 *o) { int i = 0; while (i < 4 && FF[i].d) i++; if (i == 4) return INVALID; char t[160]; fix(p, t); char *s = strrchr(t, '/'); snprintf(FF[i].pat, 60, "%s", s ? s + 1 : t); if (s) *s = 0; snprintf(FF[i].dir, 160, "%s", !s ? home[0] ? home : "." : t[0] ? t : "/"); FF[i].d = opendir(FF[i].dir); if (!FF[i].d) { last_err = 3; return INVALID; } if (k_FindNextFileA(0x5000 + i * 4, o)) return 0x5000 + i * 4; k_FindClose(0x5000 + i * 4); last_err = 2; return INVALID; }
static W int k_CreateThread(void *a, u32 st, void *f, int p, u32 fl, u32 *id) { (void)a; (void)st; (void)f; (void)p; (void)fl; (void)id; need("CreateThread"); return 0; }
static W int k_CreateProcess(void *a, void *b, void *c, void *d, int e, u32 f, void *g, void *h, void *i, void *j) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; last_err = 2; return 0; }
static W int k_SearchPathW(void *a, void *b, void *c, u32 n, void *o, void *p) { (void)a; (void)b; (void)c; (void)n; (void)o; (void)p; last_err = 2; return 0; }
static W int k_lstrlenA(const char *s) { return s ? strlen(s) : 0; } static W int k_lstrlenW(const u16 *s) { return s ? wlen(s) : 0; } static W char *k_lstrcpyA(char *d, const char *s) { return strcpy(d, s); } static W char *k_lstrcatA(char *d, const char *s) { return strcat(d, s); } static W int k_lstrcmpA(const char *a, const char *b) { return strcmp(a, b); } static W int k_lstrcmpiA(const char *a, const char *b) { return strcasecmp(a, b); } static W char *k_lstrcpynA(char *d, const char *s, int n) { if (n > 0) { strncpy(d, s, n); d[n - 1] = 0; } return d; }

/* ---------- user32: только сообщения ---------- */
static W int u_MessageBoxA(int h, const char *t, const char *c, u32 f)
{
    (void)h; fflush(stdout);
    printf("\n[ %s ]\n%s\n", c ? c : "Error", t ? t : "");
    int k = f & 15, r = 1;
    if (k == 1 || k == 3 || k == 4) { printf(k == 1 ? "(Enter - OK, Esc - Cancel) " : "(y - Yes, n - No) "); fflush(stdout); for (;;) { int q = sys(4, 0, 0, 0); if (k == 1) { if (q == '\n') { r = 1; break; } if (q == 27) { r = 2; break; } } else { if (q == 'y' || q == 'Y' || q == '\n') { r = 6; break; } if (q == 'n' || q == 'N' || q == 27) { r = 7; break; } } } printf("\n"); }
    else { printf("(press any key) "); fflush(stdout); sys(4, 0, 0, 0); printf("\n"); }
    return r;
}
static W int u_MessageBoxW(int h, const u16 *t, const u16 *c, u32 f) { char a[900], b[200]; return u_MessageBoxA(h, w2a(t, a, 900), w2a(c, b, 200), f); }
static W int u_CharUpperBuffA(char *s, u32 n) { for (u32 i = 0; i < n; i++) s[i] = toupper((u8)s[i]); return n; }

/* ---------- таблица имён ---------- */
#define S(n) { #n, n }
#define C(n) { #n, c_##n }
#define K(n) { #n, k_##n }
static const struct { const char *n; const void *f; } T[] = {
    /* данные */
    { "_iob", iob }, { "_acmdln", &p_acmd }, { "_wcmdln", &p_wcmd }, { "__initenv", &p_env }, { "_environ", &p_env }, { "__argc", &g_argc }, { "__argv", &p_argv }, { "__wargv", &p_wargv }, { "__winitenv", &p_wenv }, { "_wenviron", &p_wenv },
    { "_commode", &commode }, { "_fmode", &fmode }, { "_adjust_fdiv", &adjust_fdiv }, { "__mb_cur_max", &mb_cur }, { "_osver", &osver }, { "_winver", &winver }, { "_winmajor", &winmajor }, { "_winminor", &winminor },
    /* запуск */
    { "__getmainargs", c_getmainargs }, { "__wgetmainargs", c_wgetmainargs }, { "__set_app_type", c_zero }, { "_set_app_type", c_zero }, { "__setusermatherr", c_zero }, { "_controlfp", c_zero }, { "_controlfp_s", c_zero }, { "__controlfp_s", c_zero }, { "_initterm", c_initterm }, { "_initterm_e", c_initterm_e },
    C(exit), { "_exit", c__exit }, { "_Exit", c__exit }, { "_cexit", c_cexit }, { "_c_exit", c_zero }, C(abort), C(atexit), { "_onexit", c_onexit }, { "__dllonexit", c_onexit }, { "_crt_atexit", c_atexit }, { "_register_onexit_function", c_reg_onexit }, { "_initialize_onexit_table", c_zero }, { "_amsg_exit", c_amsg_exit },
    { "_configure_narrow_argv", c_zero }, { "_configure_wide_argv", c_zero }, { "_initialize_narrow_environment", c_zero }, { "_initialize_wide_environment", c_zero }, { "_get_initial_narrow_environment", c_narrow_env }, { "_set_new_mode", c_zero }, { "_configthreadlocale", c_zero }, { "_set_fmode", c_zero }, { "_crt_at_quick_exit", c_zero }, { "_register_thread_local_exe_atexit_callback", c_zero }, { "_set_invalid_parameter_handler", c_zero }, { "_seh_filter_exe", c_one }, { "_XcptFilter", c_one }, { "_except_handler3", c_seh }, { "_except_handler4_common", c_seh }, { "__CxxFrameHandler3", c_seh }, { "__CxxFrameHandler", c_seh }, { "__lconv_init", c_zero }, { "_lock", c_zero }, { "_unlock", c_zero }, { "__p___initenv", p_envf }, { "__p__environ", p_envf }, { "__p___argc", p_argc }, { "__p___argv", p_argvf }, { "__p___wargv", p_wargvf }, { "__p__fmode", p_fmodef }, { "__p__commode", p_commodef }, { "__p__acmdln", p_acmdf }, { "__p__wcmdln", p_wcmdf }, { "__iob_func", c_iob_func }, { "__p__iob", c_iob_func }, { "__acrt_iob_func", c_acrt_iob }, { "_errno", c_errno }, { "__doserrno", c_errno }, C(getenv), C(system), { "signal", c_zero }, { "_fpreset", c_zero }, { "setlocale", c_setlocale }, { "localeconv", c_localeconv }, { "_invalid_parameter_noinfo", c_zero }, { "_setmode", c_zero }, { "_set_error_mode", c_zero }, { "_beginthreadex", 0 },
    { "_ftol", m_ftol }, { "_ftol2", m_ftol }, { "_ftol2_sse", m_ftol }, { "_chkstk", m_chkstk }, { "_alloca_probe", m_chkstk }, { "_alldiv", m_alldiv }, { "_allrem", m_allrem }, { "_aulldiv", m_aulldiv }, { "_aullrem", m_aullrem }, { "_allmul", m_allmul }, { "_CIsqrt", m_CIsqrt }, { "_CIsin", m_CIsin }, { "_CIcos", m_CIcos }, { "_CIpow", m_CIpow }, { "_CIfmod", m_CIfmod }, { "_CIlog", m_CIlog }, { "_CIlog10", m_CIlog10 }, { "_CIexp", m_CIexp }, { "_CIatan", m_CIatan },
    { "__libm_sse2_sqrt_precise", 0 },
    /* файлы и печать */
    C(fopen), C(fopen_s), { "_wfopen", c_wfopen }, { "_fdopen", c_fdopen }, C(fclose), C(freopen), C(fread), C(fwrite), C(fseek), { "_fseeki64", c_fseeki64 }, C(ftell), { "_ftelli64", c_ftelli64 }, C(rewind), C(feof), C(ferror), C(clearerr), C(fflush), { "_flushall", c_zero }, C(fgetc), { "getc", c_fgetc }, { "_filbuf", c_fgetc }, { "_flsbuf", c_fputc }, C(getchar), C(ungetc), C(fgets), C(gets), C(gets_s), C(fputc), { "putc", c_fputc }, C(putchar), C(fputs), C(puts), { "_fileno", c_fileno }, { "fileno", c_fileno }, { "setvbuf", c_zero }, { "setbuf", c_zero }, { "perror", perror }, { "remove", c_unlink }, { "_unlink", c_unlink }, C(rename), { "_mkdir", c_mkdir }, { "_access", c_access }, { "_getcwd", c_getcwd }, { "_open", c_open }, { "_read", read }, { "_write", write }, { "_close", close }, { "_lseek", lseek }, { "_isatty", isatty },
    C(printf), C(fprintf), C(vprintf), C(vfprintf), S(sprintf), S(vsprintf), S(snprintf), S(vsnprintf), { "_snprintf", c__snprintf }, { "_vsnprintf", vsnprintf }, C(sprintf_s), C(vsprintf_s), { "_vsnprintf_s", c_vsnprintf_s }, { "printf_s", c_printf }, { "fprintf_s", c_fprintf }, C(wprintf), C(fwprintf), { "vfwprintf", c_vfwprintf }, { "_vsnwprintf", c_vswprintf }, { "_snwprintf", c_snwprintf }, { "swprintf_s", c_snwprintf }, { "_putws", c_putws }, C(fputws), C(fputwc), { "putwchar", 0 }, C(scanf), { "scanf_s", c_scanf }, C(fscanf), S(sscanf), { "sscanf_s", sscanf }, { "__stdio_common_vfprintf", c_common_vfprintf }, { "__stdio_common_vfwprintf", c_common_vfwprintf }, { "__stdio_common_vsprintf", c_common_vsprintf }, { "__stdio_common_vsprintf_s", c_common_vsprintf_s }, { "__stdio_common_vsscanf", c_common_vsscanf }, { "__stdio_common_vfscanf", c_common_vfscanf },
    { "_getch", c_getch }, { "getch", c_getch }, { "_getche", c_getche }, { "_kbhit", c_kbhit }, { "kbhit", c_kbhit }, { "_putch", c_putch }, { "_cputs", c_puts },
    /* память и строки */
    S(malloc), S(calloc), S(realloc), S(free), { "_msize", c_msize }, { "??2@YAPAXI@Z", malloc }, { "??3@YAXPAX@Z", free }, { "??_U@YAPAXI@Z", malloc }, { "??_V@YAXPAX@Z", free }, S(memcpy), S(memmove), S(memset), S(memcmp), S(memchr), { "memcpy_s", c_memcpy_s }, S(strlen), S(strnlen), S(strcpy), S(strncpy), S(strcat), S(strncat), S(strcmp), S(strncmp), S(strcoll), S(strchr), S(strrchr), S(strstr), S(strspn), S(strcspn), S(strpbrk), S(strtok), { "_strdup", strdup }, { "strdup", strdup }, S(strerror), { "_stricmp", strcasecmp }, { "stricmp", strcasecmp }, { "_strcmpi", strcasecmp }, { "_strnicmp", strncasecmp }, { "strnicmp", strncasecmp }, { "_strupr", c_strupr }, { "strupr", c_strupr }, { "_strlwr", c_strlwr }, { "strlwr", c_strlwr }, { "_strrev", c_strrev }, { "strrev", c_strrev }, { "strcpy_s", c_strcpy_s }, { "strcat_s", c_strcat_s }, { "strncpy_s", c_strncpy_s },
    { "wcslen", wlen }, C(wcscpy), C(wcscat), C(wcscmp), { "_wcsicmp", c_wcsicmp }, C(wcsncmp), C(wcsncpy), C(wcschr), C(wcsrchr), C(wcsstr), { "_wcsdup", c_wcsdup }, { "_wtoi", c_wtoi }, C(mbstowcs), C(wcstombs), { "towupper", wup }, { "towlower", wlow },
    { "_itoa", c_itoa }, { "itoa", c_itoa }, { "_ltoa", c_itoa }, { "_ultoa", c_ultoa }, { "_i64toa", c_i64toa },
    S(isdigit), S(isupper), S(islower), S(isalpha), S(isalnum), S(isspace), S(isprint), S(isgraph), S(ispunct), S(iscntrl), S(isxdigit), S(toupper), S(tolower), { "_toupper", toupper }, { "_tolower", tolower },
    S(abs), S(labs), { "_abs64", llabs }, S(div), S(ldiv), C(rand), S(srand), S(atoi), S(atol), S(atof), { "_atoi64", atoll }, S(strtol), S(strtoul), S(strtod), { "_strtoi64", strtoll }, { "strtoll", strtoll }, { "_strtoui64", strtoull }, { "strtoull", strtoull }, S(qsort), S(bsearch), { "_setjmp", setjmp }, { "setjmp", setjmp }, { "_setjmp3", setjmp }, { "longjmp", longjmp },
    S(sin), S(cos), S(tan), S(asin), S(acos), S(atan), S(atan2), S(sinh), S(cosh), S(tanh), S(sqrt), S(pow), S(exp), S(log), S(log10), S(floor), S(ceil), S(fmod), S(modf), S(ldexp), S(frexp), { "fabs", c_fabs }, { "_hypot", c_hypot }, { "hypot", c_hypot }, S(round), S(trunc), S(sqrtf), S(powf), S(sinf), S(cosf), S(floorf), S(ceilf),
    { "time", c_time32 }, { "_time32", c_time32 }, { "_time64", c_time64 }, { "clock", clock }, { "localtime", localtime }, { "gmtime", gmtime }, { "_localtime32", localtime }, { "_localtime64", c_localtime64 }, { "_localtime64_s", c_localtime64_s }, { "_gmtime64", c_localtime64 }, { "mktime", mktime }, { "_mktime64", c_mktime64 }, { "strftime", c_strftime }, { "asctime", c_asctime }, { "ctime", c_ctime32 }, { "_ctime64", c_ctime64 }, { "difftime", c_difftime }, { "_difftime32", c_difftime }, { "_sleep", rx_sleep },
    /* kernel32 */
    K(GetStdHandle), { "SetStdHandle", k_one2 }, K(GetLastError), K(SetLastError), K(ExitProcess), K(TerminateProcess), K(WriteFile), K(ReadFile), K(WriteConsoleA), K(WriteConsoleW), K(ReadConsoleA), K(ReadConsoleW), K(CloseHandle), K(CreateFileA), K(CreateFileW), K(SetFilePointer), K(SetFilePointerEx), K(SetEndOfFile), K(GetFileSize), K(GetFileSizeEx), K(FlushFileBuffers), K(GetFileType), K(GetConsoleMode), { "SetConsoleMode", k_one2 }, K(GetConsoleCP), { "GetConsoleOutputCP", k_GetConsoleCP }, K(SetConsoleOutputCP), { "SetConsoleCP", k_one1 }, { "SetConsoleTitleA", k_one1 }, { "SetConsoleTitleW", k_one1 }, { "SetConsoleCtrlHandler", k_one2 }, K(SetConsoleTextAttribute), K(GetConsoleScreenBufferInfo), { "FillConsoleOutputCharacterA", k_FillConsole }, { "FillConsoleOutputCharacterW", k_FillConsole }, { "FillConsoleOutputAttribute", k_FillConsole }, K(GetConsoleCursorInfo), { "SetConsoleCursorInfo", k_one2 }, { "SetConsoleCursorPosition", k_one2 }, { "FlushConsoleInputBuffer", k_one1 }, { "GetConsoleWindow", k_zero0 },
    K(Beep), K(Sleep), K(GetTickCount), K(GetTickCount64), { "QueryPerformanceCounter", k_QPC }, { "QueryPerformanceFrequency", k_QPF }, { "GetSystemTimeAsFileTime", k_FileTime }, { "GetSystemTimePreciseAsFileTime", k_FileTime }, K(GetLocalTime), { "GetSystemTime", k_GetLocalTime }, { "GetTimeZoneInformation", k_GetTimeZone },
    K(GetCurrentProcess), K(GetCurrentThread), { "GetCurrentProcessId", k_GetPid }, { "GetCurrentThreadId", k_GetPid }, K(GetCommandLineA), K(GetCommandLineW), { "GetStartupInfoA", k_GetStartupInfo }, { "GetStartupInfoW", k_GetStartupInfo }, K(GetModuleHandleA), K(GetModuleHandleW), K(GetModuleHandleExW), K(LoadLibraryA), { "LoadLibraryW", k_LoadLibraryA }, K(LoadLibraryExW), { "FreeLibrary", k_one1 }, { "DisableThreadLibraryCalls", k_one1 }, K(GetModuleFileNameA), K(GetModuleFileNameW), K(GetProcAddress),
    K(GetEnvironmentStrings), { "GetEnvironmentStringsA", k_GetEnvironmentStrings }, K(GetEnvironmentStringsW), { "FreeEnvironmentStringsA", k_one1 }, { "FreeEnvironmentStringsW", k_one1 }, K(GetEnvironmentVariableA), K(GetEnvironmentVariableW), { "SetEnvironmentVariableA", k_one2 }, { "SetEnvironmentVariableW", k_one2 },
    K(HeapAlloc), K(HeapReAlloc), K(HeapFree), K(HeapSize), K(GetProcessHeap), K(HeapCreate), { "HeapDestroy", k_one1 }, { "HeapSetInformation", k_one4 }, { "HeapValidate", k_zero3 }, K(LocalAlloc), { "GlobalAlloc", k_LocalAlloc }, K(LocalFree), { "GlobalFree", k_LocalFree }, { "GlobalLock", k_Lock }, { "LocalLock", k_Lock }, { "GlobalUnlock", k_one1 }, { "LocalUnlock", k_one1 }, K(LocalReAlloc), { "GlobalReAlloc", k_LocalReAlloc }, K(VirtualAlloc), K(VirtualFree), K(VirtualProtect), K(VirtualQuery),
    K(TlsAlloc), K(FlsAlloc), K(TlsGetValue), { "FlsGetValue", k_TlsGetValue }, K(TlsSetValue), { "FlsSetValue", k_TlsSetValue }, { "TlsFree", k_one1 }, { "FlsFree", k_one1 }, K(InterlockedIncrement), K(InterlockedDecrement), K(InterlockedExchange), K(InterlockedExchangeAdd), K(InterlockedCompareExchange), { "InitOnceExecuteOnce", k_InitOnce },
    { "InitializeCriticalSection", k_CS }, { "InitializeCriticalSectionAndSpinCount", k_InitCS2 }, { "InitializeCriticalSectionEx", k_InitCS3 }, { "EnterCriticalSection", k_CS }, { "LeaveCriticalSection", k_CS }, { "TryEnterCriticalSection", k_one1 }, { "DeleteCriticalSection", k_CS }, { "InitializeSListHead", k_InitSList }, { "InterlockedFlushSList", k_zero1 }, { "AcquireSRWLockExclusive", k_CS }, { "ReleaseSRWLockExclusive", k_CS }, { "InitializeSRWLock", k_CS },
    K(GetVersion), K(GetVersionExA), { "GetVersionExW", k_GetVersionExA }, { "IsProcessorFeaturePresent", k_CpuFeature }, { "IsDebuggerPresent", k_zero0 }, { "OutputDebugStringA", k_CS }, { "OutputDebugStringW", k_CS }, K(GetSystemInfo), { "GetNativeSystemInfo", k_GetSystemInfo }, { "SetUnhandledExceptionFilter", k_zero1 }, { "UnhandledExceptionFilter", k_zero1 }, { "SetErrorMode", k_zero1 }, { "EncodePointer", k_Lock }, { "DecodePointer", k_Lock }, { "SetHandleCount", k_Lock }, K(RtlUnwind), K(RaiseException), { "FormatMessageA", k_FormatMessageA },
    K(GetACP), K(GetOEMCP), { "IsValidCodePage", k_IsValidCP }, K(GetCPInfo), { "MultiByteToWideChar", k_MB2WC }, { "WideCharToMultiByte", k_WC2MB }, K(LCMapStringW), K(LCMapStringEx), K(LCMapStringA), K(GetStringTypeW), K(GetStringTypeA), K(CompareStringW), K(CompareStringA), { "GetUserDefaultLCID", k_GetPid }, { "IsValidLocale", k_one2 }, { "GetLocaleInfoA", k_zero4 }, { "GetLocaleInfoW", k_zero4 },
    K(DeleteFileA), K(DeleteFileW), K(MoveFileA), K(CreateDirectoryA), K(CreateDirectoryW), { "RemoveDirectoryA", k_DeleteFileA }, K(GetFileAttributesA), K(GetFileAttributesW), K(GetCurrentDirectoryA), K(GetCurrentDirectoryW), { "SetCurrentDirectoryA", k_zero1 }, K(GetTempPathA), K(GetFullPathNameA), K(FindFirstFileA), K(FindNextFileA), K(FindClose), K(CreateThread), { "CreateProcessA", k_CreateProcess }, { "CreateProcessW", k_CreateProcess }, K(SearchPathW), { "WaitForSingleObject", k_zero2 }, { "SetEvent", k_one1 }, { "ResetEvent", k_one1 }, { "CreateEventA", k_one4 }, { "CreateEventW", k_one4 }, { "CreateMutexA", k_zero3 }, { "ReleaseMutex", k_one1 },
    K(lstrlenA), K(lstrlenW), K(lstrcpyA), K(lstrcatA), K(lstrcmpA), K(lstrcmpiA), K(lstrcpynA),
    { "MessageBoxA", u_MessageBoxA }, { "MessageBoxW", u_MessageBoxW }, { "wsprintfA", sprintf }, { "CharUpperBuffA", u_CharUpperBuffA }, { "CharToOemA", 0 }, { "MessageBeep", k_one1 },
};
static void *find(const char *n) { for (u32 i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(T[i].n, n)) return (void *)T[i].f; return 0; }

/* ---------- загрузка PE ---------- */
static u8 *H; static u32 Hn;                               /* образ в памяти: все обращения — через in() */
static void *in(u32 rva, u32 n) { if (rva > img_size || n > img_size - rva) die("the .exe file is broken", ""); return (u8 *)img + rva; }
static const char *instr(u32 rva) { const char *s = in(rva, 1); for (u32 i = rva; i < img_size; i++) if (!((char *)img)[i]) return s; die("the .exe file is broken", ""); return 0; }
static void fread_at(int fd, u32 at, void *b, u32 n) { u32 g = 0; k_lseek(fd, at, 0); while (g < n) { int r = k_read(fd, (u8 *)b + g, n - g); if (r <= 0) die("the .exe file is cut off", ""); g += r; } }

static void args(const char *line)                         /* "путь" аргументы -> argv (кавычки, как в Windows) */
{
    static char buf[300];
    char *o = buf; const char *p = line; int first = 1;
    while (*p && g_argc < 32) {
        while (*p == ' ') p++;
        if (!*p) break;
        g_argv[g_argc++] = o;
        int q = 0;
        while (*p && (q || *p != ' ')) { if (*p == '\\' && p[1] == '"') { *o++ = '"'; p += 2; } else if (*p == '"') { q = !q; p++; } else *o++ = *p++; }
        *o++ = 0;
        if (first) { first = 0; strncpy(exe_path, g_argv[0], 159); }
    }
    static char a0[200]; const char *b = strrchr(exe_path, '/');
    snprintf(a0, sizeof a0, "C:\\%s", b ? b + 1 : exe_path); g_argv[0] = a0;
    const char *rest = line; int q = 0; while (*rest && (q || *rest != ' ')) { if (*rest == '"') q = !q; rest++; }
    snprintf(arg_line, sizeof arg_line, "%s", rest);
    snprintf(cmdline, sizeof cmdline, "\"%s\"%s", a0, rest);
    a2w(cmdline, wcmd, 300);
}

void exe_main(const char *line)
{
    __asm__ volatile("rdtsc; and $0xFFFFFF00, %%eax; xor %%eax, __stack_chk_guard" : : : "eax", "edx");
    __asm__ volatile("fninit");
    static struct { char a[300]; } copy;                   /* строка ядра лежит рядом со стеком */
    strncpy(copy.a, line, 299);
    img = BASE_LO; rx_heap_lo = (char *)0x700000; rx_heap_hi = (char *)LIMIT;
    args(copy.a);
    if (!g_argc) die("no program name", "");
    { char u[20], n[164]; rx_user(u); const char *b = strrchr(exe_path, '/'); snprintf(n, 160, "%s", b ? b + 1 : exe_path); int l = strlen(n); if (l > 4 && !strcasecmp(n + l - 4, ".exe")) n[l - 4] = 0; n[28] = 0; if (n[0] == '.') n[0] = '_'; for (char *c = n; *c; c++) if ((u8)*c <= ' ') *c = '_'; snprintf(home, sizeof home, "/home/%s/apps/%s", u, n); unsigned z; if (k_stat(home, &z) != 2) home[0] = 0; }
    int fd = k_open(exe_path, O_RDONLY);
    if (fd < 0) die("can not open ", exe_path);
    static u8 hd[0x1000];
    int fsz = k_lseek(fd, 0, 2);
    fread_at(fd, 0, hd, fsz < 0x1000 ? fsz : 0x1000);
    Hn = fsz < 0x1000 ? fsz : 0x1000; H = hd;
    u32 pe = *(u32 *)(hd + 0x3C);
    if (Hn < 0x100 || hd[0] != 'M' || hd[1] != 'Z') die("this is not a Windows program: ", exe_path);
    if (pe > Hn - 0xF8 || memcmp(hd + pe, "PE\0\0", 4)) die("this is an old DOS or 16-bit program, Runix can not run it", "");
    u16 mach = *(u16 *)(hd + pe + 4), nsec = *(u16 *)(hd + pe + 6), osz = *(u16 *)(hd + pe + 20), chr = *(u16 *)(hd + pe + 22);
    u8 *op = hd + pe + 24;
    if (mach == 0x8664 || *(u16 *)op == 0x20B) die("this is a 64-bit .exe. Runix can run only 32-bit ones so far (build it with -m32)", "");
    if (mach != 0x14C || *(u16 *)op != 0x10B) die("this .exe is for another processor", "");
    if (chr & 0x2000) die("this is a library (.dll), not a program", "");
    u32 entry = *(u32 *)(op + 16), want = *(u32 *)(op + 28), size = *(u32 *)(op + 56), hsz = *(u32 *)(op + 60), ndir = *(u32 *)(op + 92);
    u32 dir[16][2]; memset(dir, 0, sizeof dir);
    if (ndir > 16) ndir = 16;
    if (osz < 96 + ndir * 8 || pe + 24 + osz + nsec * 40u > Hn) die("the .exe file is broken", "");
    memcpy(dir, op + 96, ndir * 8);
    if (dir[14][1]) die("this is a .NET program, Runix can not run it", "");
    size = (size + 4095) & ~4095u;
    if (!size || size > LIMIT - BASE_LO - 0x20000) die("this .exe is too big for a small program (3 MB of memory)", "");
    if (want >= BASE_LO && want < LIMIT - 0x20000 && !(want & 0xFFF) && size <= LIMIT - 0x20000 - want) img = want;
    else if (!dir[5][1]) die("this .exe wants memory that Runix can not give", "");
    img_size = size;
    memset((void *)BASE_LO, 0, LIMIT - BASE_LO);
    if (hsz > Hn) hsz = Hn;
    if (hsz > size) hsz = size;
    memcpy((void *)img, hd, hsz);
    u8 *sec = op + osz;
    for (int i = 0; i < nsec; i++, sec += 40) {
        u32 vs = *(u32 *)(sec + 8), va = *(u32 *)(sec + 12), rs = *(u32 *)(sec + 16), ro = *(u32 *)(sec + 20);
        if (vs && rs > ((vs + 4095) & ~4095u)) rs = (vs + 4095) & ~4095u;
        if (!rs) continue;
        if (ro > (u32)fsz) die("the .exe file is cut off", "");
        if (rs > (u32)fsz - ro) rs = fsz - ro;
        fread_at(fd, ro, in(va, rs), rs);
    }
    k_close(fd);
    rx_heap_lo = (char *)((img + size + 31) & ~15u); if (img != BASE_LO && img - BASE_LO > LIMIT - (img + size)) { rx_heap_lo = (char *)BASE_LO; rx_heap_hi = (char *)img; }
    u32 delta = img - want;
    if (delta && dir[5][1])
        for (u32 at = dir[5][0], end = dir[5][0] + dir[5][1]; at + 8 <= end; ) {
            u32 *b = in(at, 8), page = b[0], bs = b[1];
            if (bs < 8 || bs > end - at) break;
            u16 *e = in(at, bs); e += 4;
            for (u32 i = 0; i < (bs - 8) / 2; i++) { int t = e[i] >> 12; if (t == 3) *(u32 *)in(page + (e[i] & 0xFFF), 4) += delta; else if (t) die("unknown relocation in the .exe", ""); }
            at += bs;
        }
    /* функции Windows */
    if (dir[1][1]) for (u32 at = dir[1][0]; ; at += 20) {
        u32 *d = in(at, 20);
        if (!d[3] && !d[4]) break;
        const char *dll = instr(d[3]);
        for (u32 k = 0; ; k += 4) {
            u32 v = *(u32 *)in((d[0] ? d[0] : d[4]) + k, 4), *slot = in(d[4] + k, 4);
            if (!v) break;
            char nm[80];
            void *f = 0;
            if (v & 0x80000000u) snprintf(nm, sizeof nm, "%s #%u", dll, v & 0xFFFF);
            else { snprintf(nm, sizeof nm, "%s", instr(v + 2)); f = find(nm); }
            if (!f) {                                      /* нет такой: заглушка "напечатать имя и выйти" */
                u8 *c = malloc(12 + strlen(nm) + 1);
                if (!c) die("out of memory", "");
                strcpy((char *)c + 12, nm);
                c[0] = 0x68; *(u32 *)(c + 1) = (u32)c + 12;                    /* push имя */
                c[5] = 0xE8; *(u32 *)(c + 6) = (u32)need - ((u32)c + 10);      /* call need */
                f = c;
            }
            *slot = (u32)f;
        }
    }
    /* TEB и PEB */
    u32 *teb = (u32 *)TEB, *peb = (u32 *)PEB;
    memset(teb, 0, 4096); memset(peb, 0, 4096);
    teb[0] = 0xFFFFFFFF; teb[1] = 0x7FFEE0; teb[2] = 0x7C0000; teb[6] = TEB; teb[8] = 100; teb[9] = 100; teb[12] = PEB;
    peb[2] = img;
    u32 sel; u8 good = 0;                                  /* окно на TEB: 0x53 в Runix 64, 0x3B в 32 (gdt.c) */
    sel = 0x53; __asm__ volatile("verw %w1; setz %0" : "=q"(good) : "r"(sel));
    if (!good) { sel = 0x3B; __asm__ volatile("verw %w1; setz %0" : "=q"(good) : "r"(sel)); }
    if (!good) die("this Runix kernel is too old for .exe", "");
    __asm__ volatile("mov %w0, %%fs" : : "r"(sel));
    if (dir[9][1] >= 24) {                                 /* переменные __thread / __declspec(thread) */
        u32 *t = in(dir[9][0], 24), len = t[1] - t[0];
        static u32 slots[16];
        if (t[1] < t[0] || t[0] < img || len > img_size || t[4] > 0x100000) die("the .exe file is broken", "");
        in(t[0] - img, len);
        u8 *m = calloc(1, len + t[4] + 16);
        if (!m) die("out of memory", "");
        memcpy(m, (void *)t[0], len); slots[0] = (u32)m; teb[11] = (u32)slots;
        if (t[2] >= img) *(u32 *)in(t[2] - img, 4) = 0;
        if (t[3] >= img) for (u32 *c = in(t[3] - img, 4); *c; c++) { exe_call((void *)*c, img, 1, 0); in((u32)(c + 1) - img, 4); }
    }
    in(entry, 1);
    int r = exe_call((void *)(img + entry), PEB, 0, 0);
    quit(r, 1);
}
