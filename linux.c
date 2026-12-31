/* ============================================================
   linux.c — (4.5) программы Linux в Runix 64.

   Программа Linux — файл ELF (начинается с 0x7F 'E' 'L' 'F'),
   собранная одним файлом (static), для x86_64. Таких много:
   консольные утилиты, игры в консоли, языки программирования.

   Как это работает (похоже на WSL1 у Windows):
     1. linux_load раскладывает куски программы по адресам 4..8 МБ
        (там у Runix память программы: обычная static-программа
        Linux и начинается с 0x400000) и собирает стек так, как его
        ждёт Linux: argc, argv, переменные окружения, auxv.
     2. Программа просит ядро командой syscall. В Runix она
        выключена — процессор даёт ошибку "неизвестная команда",
        prog.c ловит её и зовёт linux_sys: номер просьбы в RAX,
        параметры в RDI, RSI, RDX, R10, R8, R9 — как в Linux.
     3. linux_sys переводит просьбу на язык Runix: файлы — fs_*,
        экран — putch, клавиатура — getkey, время — часы Runix.
        Ответ — в RAX (ошибка — минус номер ошибки, как в Linux).

   Чего нет: программ с библиотеками (dynamic), потоков, fork и
   exec, сигналов, сети. Памяти — 4 МБ, как у программ Runix.
   ============================================================ */
#include "runix.h"

#ifdef __x86_64__

#define LX_LO    0x400000UL                     /* память программы (prog.c: PROG_BASE..PROG_TOP) */
#define LX_HI    0x800000UL
#define LX_STK   0x7C0000UL                     /* выше — стек (256 КБ) */
#define LX_SCR   ((u8 *)(BIG(13) + 0x10000))    /* черновик (как needs_window в shell.c) */

/* номера ошибок Linux */
enum { ENOENT = 2, EIO = 5, EBADF = 9, ENOMEM = 12, EACCES = 13, EFAULT = 14, EEXIST = 17, ENOTDIR = 20, EISDIR = 21,
       EINVAL = 22, EMFILE = 24, ENOTTY = 25, ENOSYS = 38 };

struct lxf { u8 used, kind, wr; char path[FS_PATH_MAX]; u32 pos, size; };   /* kind: 1 файл, 2 папка, 3 экран/клавиатура */
struct lxs {                                    /* состояние программы — в её же памяти, у верхнего края (модулю 64 бит тесно;
                                                   и у каждой программы Linux своё) */
    unsigned long brk_lo, brk_cur, mtop;
    int line_n, line_at;
    char line[512];                             /* строка с клавиатуры: остаток для следующего read */
    struct lxf fd[16];
};
/* (4.5) эта память — программы: она может записать сюда что угодно. Поэтому ничему отсюда не верим:
   путь файла копируем и проверяем заново при каждом чтении и записи (path_of), числа — перед каждым использованием */
#define LXS ((struct lxs *)0x7FD000UL)
static int told;                                /* (4.5) клетка: уже сказали, что не пускает */
#define fd      LXS->fd
#define brk_lo  LXS->brk_lo
#define brk_cur LXS->brk_cur
#define mtop    LXS->mtop
#define line    LXS->line
#define line_n  LXS->line_n
#define line_at LXS->line_at

static int ok(unsigned long p, unsigned long n) { return p >= LX_LO && p + n <= LX_HI && p + n >= p; }
static int okn(unsigned long p, unsigned long cnt, unsigned long one) { return cnt <= (LX_HI - LX_LO) / one && ok(p, cnt * one); }   /* (4.5) cnt штук по one байт: умножение не переполнится */
static int okstr(unsigned long p) { if (!ok(p, 1)) return 0; for (; p < LX_HI; p++) if (!*(char *)p) return 1; return 0; }

/* ---------- загрузка ---------- */
struct ehdr { u8 id[16]; u16 type, mach; u32 ver; unsigned long entry, phoff, shoff; u32 flags; u16 ehsize, phentsize, phnum, shentsize, shnum, shstrndx; };
struct phdr { u32 type, flags; unsigned long off, vaddr, paddr, filesz, memsz, align; };

static unsigned long put_str(unsigned long *sp, const char *s)   /* строку — на стек, вниз */
{
    int n = strlen(s) + 1;
    *sp -= n;
    memcpy((void *)*sp, s, n);
    return *sp;
}

long linux_load(const char *path, const char *args)
{
    struct ehdr h;
    struct phdr *ph = (struct phdr *)LX_SCR;
    if (fs_read_at(path, 0, &h, sizeof(h)) != (int)sizeof(h) || h.id[4] != 2 || h.mach != 62) {
        kprintf("This Linux program is not for 64-bit x86 (x86_64).\n"); return -1;
    }
    if (h.phnum > 16 || h.phentsize != sizeof(struct phdr) || h.phoff > 0x7FFFFFFF || fs_read_at(path, h.phoff, ph, h.phnum * sizeof(struct phdr)) != (int)(h.phnum * sizeof(struct phdr))) return -1;
    unsigned long base = h.type == 3 ? LX_LO : 0, lo = ~0UL, hi = 0, phdr_at = 0;   /* 3 — static-pie: кладём с 4 МБ */
    for (int i = 0; i < h.phnum; i++) {
        if (ph[i].type == 3) return -2;             /* (4.6) с библиотеками — ext2/lxbig.c */
        if (ph[i].type != 1) continue;
        if (ph[i].vaddr > LX_HI || ph[i].memsz > LX_HI - LX_LO || ph[i].filesz > ph[i].memsz || ph[i].off > 0x7FFFFFFF) { kprintf("This Linux program is damaged or too big.\n"); return -1; }   /* (4.5) иначе сумма "переворачивается" и файл ложится поверх ядра */
        unsigned long a = base + ph[i].vaddr;
        if (a < lo) lo = a;
        if (a + ph[i].memsz > hi) hi = a + ph[i].memsz;
        if (h.phoff >= ph[i].off && h.phoff < ph[i].off + ph[i].filesz) phdr_at = a + h.phoff - ph[i].off;
    }
    if (h.type == 3 && hi > lo) {                    /* (4.7) всем, кому можно, — ext2/lxbig.c: там программа может запускать другие; здесь — если памяти мало или слой занят */
        u32 z; if (hi > LX_STK - 0x10000 || (!lx_big && !prog_big_busy() && !web_mem_lent_get() && BOOT_MEM_KB >= 500 * 1024 && fs_stat("/sys/ext2.bin", &z) == 1)) return -2;
    }
    if (lo < LX_LO || hi > LX_STK - 0x10000 || lo >= hi) { kprintf("This Linux program needs more memory than Runix gives a program (4 MB).\n"); return -1; }
    for (int i = 0; i < h.phnum; i++) {
        if (ph[i].type != 1 || !ph[i].filesz) continue;
        if (fs_read_at(path, ph[i].off, (void *)(base + ph[i].vaddr), ph[i].filesz) != (int)ph[i].filesz) { kprintf("Can not read the program.\n"); return -1; }
    }
    brk_lo = brk_cur = (hi + 4095) & ~4095UL;
    mtop = LX_STK - 0x1000;
    memset(fd, 0, sizeof(fd));
    for (int i = 0; i < 3; i++) { fd[i].used = 1; fd[i].kind = 3; }
    line_n = line_at = 0;
    lx_fs[task_current()] = 0;

    /* стек: строки наверху, ниже — auxv, envp, argv, argc */
    unsigned long sp = 0x7FD000UL - 0x100, av[24], ev[6];
    int ac = 0;
    const char *nm = path;
    for (const char *p = path; *p; p++) if (*p == '/') nm = p + 1;
    av[ac++] = put_str(&sp, nm);
    char *a2 = (char *)LX_SCR + 4096;
    int l = strlen(args); if (l > 255) l = 255;
    memcpy(a2, args, l); a2[l] = 0;
    {   /* консоль сняла кавычки и оставила копию, где пробелы из кавычек помечены 5: берём её, если это та же строка */
        const char *q = (const char *)BIG(13) + 0x18000;
        int same = (int)strlen(q) == l;
        for (int i = 0; same && i < l; i++) if ((q[i] == 5 ? ' ' : q[i]) != a2[i]) same = 0;
        if (same) memcpy(a2, q, l);
    }
    for (char *p = a2; *p && ac < 22; ) {            /* аргументы: через пробел, в кавычках — целиком */
        while (*p == ' ') p++;
        if (!*p) break;
        char *s = p;
        if (*p == '"' || *p == '\'') { char q = *p; s = ++p; while (*p && *p != q) p++; }   /* "так" и 'так' — одним словом */
        else while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
        for (char *t = s; *t; t++) if (*t == 5) *t = ' ';
        av[ac++] = put_str(&sp, s);
    }
    if (base + h.entry < LX_LO || base + h.entry >= LX_HI) return -1;
    char home[FS_PATH_MAX + 40];
    ksprintf(home, "HOME=/home/%s", user_name()[0] ? user_name() : "admin");
    if (CAGE[task_current()].on) { memcpy(home, "HOME=", 5); cage_dir(task_current(), home + 5); }   /* (4.5) в клетке дом — своя папка */
    told = 0;
    int ec = 0;
    ev[ec++] = put_str(&sp, "PATH=/bin:/data/bin:/usb/bin");
    ev[ec++] = put_str(&sp, home);
    ev[ec++] = put_str(&sp, "TERM=linux");
    ev[ec++] = put_str(&sp, "LANG=C.UTF-8");
    sp -= 16; random_bytes((u8 *)sp, 16);
    unsigned long rnd = sp;
    sp &= ~15UL;
    unsigned long aux[] = { 3, phdr_at, 4, 56, 5, h.phnum, 6, 4096, 7, 0, 8, 0, 9, base + h.entry, 11, 0, 12, 0, 13, 0, 14, 0,
                            17, 100, 23, 0, 25, rnd, 0, 0 };
    int words = 1 + ac + 1 + ec + 1 + (int)(sizeof(aux) / 8);
    sp -= words * 8;
    sp &= ~15UL;                                    /* на входе RSP делится на 16 */
    unsigned long *w = (unsigned long *)sp;
    *w++ = ac;
    for (int i = 0; i < ac; i++) *w++ = av[i];
    *w++ = 0;
    for (int i = 0; i < ec; i++) *w++ = ev[i];
    *w++ = 0;
    memcpy(w, aux, sizeof(aux));
    lx_stack = (u32)sp;
    return (long)(base + h.entry);
}

/* ---------- экран и клавиатура ---------- */
static void out(const char *s, long n)              /* UTF-8 программы -> буквы Runix */
{
    for (long i = 0; i < n; ) {
        unsigned c = (u8)s[i];
        if (c < 128) { putch((char)c); i++; continue; }
        int k = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;   /* одна буква UTF-8 (не дальше конца) */
        if (i + k > n) k = n - i;
        unsigned cp = k == 2 ? (c & 0x1F) << 6 | (s[i + 1] & 0x3F) : k == 3 ? (c & 0x0F) << 12 | (s[i + 1] & 0x3F) << 6 | (s[i + 2] & 0x3F) : '?';
        putch((char)cp_to_code(cp));
        i += k;
    }
}

static long kbd_read(char *b, long n)
{
    int ln = line_n, la = line_at;                 /* (4.5) считаем у себя */
    if (ln < 0 || ln > (int)sizeof(line) || la < 0 || la > ln) ln = la = 0;   /* (4.5) */
    int r = shell_stdin_read(b, n);                 /* вход из канала (команда | программа) */
    if (r >= 0) return r;
    if (la >= ln) {                        /* новая строка: Enter — готово, Backspace, Ctrl+D — конец, Ctrl+C — стоп */
        ln = la = 0;
        for (;;) {
            int k = getkey();
            if (k == 3) { putch('\n'); prog_leave(-5); }
            if (k == 4) { if (!ln) { line_n = line_at = 0; return 0; } break; }
            if (k == '\n' || k == '\r') { putch('\n'); line[ln++] = '\n'; break; }
            if (k == 8) {
                if (ln) { while (ln > 1 && (line[ln - 1] & 0xC0) == 0x80) ln--; ln--; putch(8); putch(' '); putch(8); }
                continue;
            }
            if (k < 32 || ln > (int)sizeof(line) - 6) continue;
            unsigned cp = k < 128 ? (unsigned)k : (unsigned)code_to_cp(k);
            if (k >= 128 && !letter_key(k)) continue;
            putch((char)k);
            if (cp < 0x80) line[ln++] = cp;
            else if (cp < 0x800) { line[ln++] = 0xC0 | cp >> 6; line[ln++] = 0x80 | (cp & 63); }
            else { line[ln++] = 0xE0 | cp >> 12; line[ln++] = 0x80 | (cp >> 6 & 63); line[ln++] = 0x80 | (cp & 63); }
        }
    }
    long m = ln - la;
    if (m > n) m = n;
    memcpy(b, line + la, m);
    line_n = ln; line_at = la + m;
    return m;
}

/* ---------- файлы ---------- */
static u32 ino(const char *p) { u32 h = 2166136261u; while (*p) h = (h ^ (u8)*p++) * 16777619u; return h | 1; }

static long do_stat(const char *path, int kind, u32 size, unsigned long buf)
{
    if (!ok(buf, 144)) return -EFAULT;
    memset((void *)buf, 0, 144);
    unsigned long *s = (unsigned long *)buf;
    s[1] = ino(path);
    s[2] = 1;
    ((u32 *)buf)[6] = kind == 2 ? 040755 : kind == 3 ? 020620 : 0100755;
    s[6] = size;
    s[7] = 4096;
    s[8] = (size + 511) / 512;
    s[9] = s[11] = s[13] = clock_utc_now();
    return 0;
}

static long jail(const char *p, int w)              /* 0 — можно; -EACCES — клетка не пускает (p — полный путь, наша копия) */
{
    int t = task_current();
    if (cage_ok(t, p, w) && !sys_path_protected(p, w)) return 0;
    if (!told) { told = 1; kprintf("\nRunix: %s is in the cage - it may not touch %s\n", CAGE[t].name, p); }
    return -EACCES;
}
/* (4.5) путь от программы -> полный путь в памяти ядра (o — FS_PATH_MAX) и пускает ли клетка */
static long lxpath(unsigned long p, char *o, int w)
{
    if (!okstr(p)) return -EFAULT;
    if (strlen((const char *)p) >= FS_PATH_MAX || !fs_abs((const char *)p, o)) return -36;   /* ENAMETOOLONG */
    return jail(o, w);
}
static long path_of(struct lxf *f, char *o, int w)  /* то же для открытого файла: запись о нём программа могла подправить */
{
    char t[FS_PATH_MAX];
    memcpy(t, f->path, FS_PATH_MAX); t[FS_PATH_MAX - 1] = 0;
    if (t[0] != '/' || !fs_abs(t, o)) return -EBADF;
    return jail(o, w);
}

static long path_stat(unsigned long p, unsigned long buf)
{
    char q[FS_PATH_MAX];
    { long j = lxpath(p, q, 0); if (j) return j; }
    u32 size = 0;
    int k = fs_stat(q, &size);
    if (k != 1 && k != 2) return -ENOENT;
    return do_stat(q, k, size, buf);
}

static long do_open(unsigned long p, long fl)
{
    char path[FS_PATH_MAX];
    { long j = lxpath(p, path, (fl & 3) != 0 || (fl & 0x40)); if (j) return j; }
    int i = 3;
    while (i < 16 && fd[i].used) i++;
    if (i == 16) return -EMFILE;
    u32 size = 0;
    int k = fs_stat(path, &size), wr = (fl & 3) != 0;
    if (k == 2) { if (wr) return -EISDIR; }
    else if (fl & 0x10000) return k == 1 ? -ENOTDIR : -ENOENT;         /* O_DIRECTORY */
    else if (k == 1 && (fl & 0xC0) == 0xC0) return -EEXIST;           /* O_CREAT | O_EXCL */
    else if (k != 1 || (wr && (fl & 0x200))) {                         /* нет файла или O_TRUNC */
        if (k != 1 && !(fl & 0x40)) return -ENOENT;
        if (!fs_write_file(path, "", 0)) return -EIO;
        size = 0;
    }
    struct lxf *f = &fd[i];
    f->used = 1; f->kind = k == 2 ? 2 : 1; f->wr = wr;
    memcpy(f->path, path, strlen(path) + 1);
    f->size = size;
    f->pos = (fl & 0x400) ? size : 0;              /* O_APPEND */
    return i;
}

static struct lxf *F(long n) { if (n < 0 || n >= 16 || !fd[n].used) return 0; fd[n].path[FS_PATH_MAX - 1] = 0; return &fd[n]; }

static long do_read(long n, unsigned long b, long len, long at)
{
    struct lxf *f = F(n);
    if (!f) return -EBADF;
    if (len < 0 || !ok(b, len)) return -EFAULT;
    if (f->kind == 3) return kbd_read((char *)b, len);
    if (f->kind == 2) return -EISDIR;
    char q[FS_PATH_MAX];
    { long j = path_of(f, q, 0); if (j) return j; }
    if (at > 0xFFFFFFFFL) return 0;
    u32 pos = at >= 0 ? (u32)at : f->pos;
    int r = pos >= f->size ? 0 : fs_read_at(q, pos, (void *)b, len);
    if (r < 0) return -EIO;
    if (at < 0) f->pos += r;
    return r;
}

static long do_write(long n, unsigned long b, long len)
{
    struct lxf *f = F(n);
    if (!f) return -EBADF;
    if (len < 0 || !ok(b, len)) return -EFAULT;
    if (f->kind == 3) { out((const char *)b, len); return len; }
    if (f->kind != 1 || !f->wr) return -EBADF;
    if (f->pos != f->size) return -EIO;           /* пишем только подряд, в конец (так пишет почти всё) */
    char q[FS_PATH_MAX];
    { long j = path_of(f, q, 1); if (j) return j; }
    if (len && !fs_append(q, (const void *)b, len, 0)) return -EIO;
    f->pos += len; f->size += len;
    return len;
}

static long getdents(long n, unsigned long b, long len)
{
    struct lxf *f = F(n);
    if (!f) return -EBADF;
    if (f->kind != 2) return -ENOTDIR;
    if (len < 0 || !ok(b, len)) return -EFAULT;
    char q[FS_PATH_MAX];
    { long j = path_of(f, q, 0); if (j) return j; }
    struct fs_item *it = (struct fs_item *)LX_SCR;
    int cnt = fs_list(q, it, 600);
    if (cnt < 0) return -EIO;
    long used = 0;
    u32 at = f->pos;                                /* (4.5) свой счётчик: f — в памяти программы, буфер ответа b может лечь прямо на него */
    for (; at < (u32)cnt + 2; at++) {
        const char *nm = at == 0 ? "." : at == 1 ? ".." : it[at - 2].name;
        int dir = at < 2 || it[at - 2].is_dir;
        int rl = (19 + strlen(nm) + 1 + 7) & ~7;
        if (used + rl > len) break;
        u8 *d = (u8 *)(b + used);
        memset(d, 0, rl);
        *(unsigned long *)d = ino(nm);
        *(unsigned long *)(d + 8) = at + 1;
        *(u16 *)(d + 16) = rl;
        d[18] = dir ? 4 : 8;
        memcpy(d + 19, nm, strlen(nm));
        used += rl;
    }
    f->pos = at;
    if (!used && at < (u32)cnt + 2) return -EINVAL;
    return used;
}

/* ---------- просьбы программы ---------- */
static unsigned long now_ns_div(int ns)            /* часы от включения: секунды или наносекунды */
{
    u32 t = timer_ticks();
    return ns ? (t % TIMER_HZ) * (1000000000 / TIMER_HZ) : t / TIMER_HZ;
}

static long sys(long nr, unsigned long a, unsigned long b, unsigned long c, unsigned long d, unsigned long e, unsigned long g)
{
    switch (nr) {
    case 0:  return do_read(a, b, c, -1);
    case 17: return do_read(a, b, c, d);                                    /* pread64 */
    case 1:  return do_write(a, b, c);
    case 19: case 20: {                                                     /* readv, writev */
        if (!okn(b, c, 16)) return -EFAULT;
        long sum = 0;
        for (unsigned long i = 0; i < c; i++) {
            unsigned long *v = (unsigned long *)(b + i * 16);
            if (!v[1]) continue;
            long r = nr == 20 ? do_write(a, v[0], v[1]) : do_read(a, v[0], v[1], -1);
            if (r < 0) return sum ? sum : r;
            sum += r;
            if (nr == 19 && (unsigned long)r < v[1]) break;
        }
        return sum; }
    case 2:   return do_open(a, b);
    case 257: return (int)a == -100 || (okstr(b) && *(char *)b == '/') ? do_open(b, c) : -EINVAL;   /* openat: от текущей папки */
    case 3:  { struct lxf *f = F(a); if (!f) return -EBADF; if (a > 2) f->used = 0; return 0; }
    case 4: case 6: return path_stat(a, b);                                 /* stat, lstat */
    case 5: { struct lxf *f = F(a); if (!f) return -EBADF; char q[FS_PATH_MAX]; memcpy(q, f->path, FS_PATH_MAX); q[FS_PATH_MAX - 1] = 0; return do_stat(q, f->kind, f->size, b); }
    case 262:                                                               /* newfstatat */
        if ((d & 0x1000) && okstr(b) && !*(char *)b) return sys(5, a, c, 0, 0, 0, 0);
        return path_stat(b, c);
    case 8: { struct lxf *f = F(a); if (!f) return -EBADF; if (f->kind == 3) return -29;   /* lseek; ESPIPE */
        long p = c == 0 ? (long)b : c == 1 ? (long)f->pos + (long)b : c == 2 ? (long)f->size + (long)b : -1;
        if (p < 0 || p > 0xFFFFFFFFL) return -EINVAL;
        f->pos = p; return p; }
    case 9: {                                                               /* mmap */
        unsigned long len = (b + 4095) & ~4095UL, at, top = mtop, cur = brk_cur;
        if (!b || b > LX_HI - LX_LO) return -ENOMEM;                          /* (4.5) */
        if (top > LX_STK || top < LX_LO || cur > top || cur < LX_LO) return -ENOMEM;   /* свои числа программа испортила */
        if ((d & 0x10) && ok(a, len)) at = a;                               /* MAP_FIXED */
        else { if (len > top - cur) return -ENOMEM; at = top - len; mtop = at; }
        memset((void *)at, 0, len);
        struct lxf *f = (d & 0x20) ? 0 : F(e);                              /* не MAP_ANONYMOUS — из файла (с места g) */
        if (f && f->kind == 1 && g < f->size) {
            char q[FS_PATH_MAX];
            u32 fsz = f->size;
            if (!path_of(f, q, 0) && g < fsz) fs_read_at(q, g, (void *)at, fsz - g < b ? fsz - g : b);
        }
        return at; }
    case 11: if (a == mtop && b <= LX_STK - 0x1000 - a && a < LX_STK) mtop = a + ((b + 4095) & ~4095UL); return 0;        /* munmap: последний кусок — вернуть */
    case 25: return -ENOMEM;                                                /* mremap: пусть копирует сама */
    case 10: case 28: return 0;                                             /* mprotect, madvise */
    case 12:                                                                /* brk */
        { unsigned long lo = brk_lo, cur = brk_cur, top = mtop;               /* (4.5) копии и проверка: memset не выйдет из памяти программы */
        if (a >= lo && a < top && a >= LX_LO && a <= LX_STK) { if (a > cur && cur >= LX_LO) memset((void *)cur, 0, a - cur); brk_cur = a; }
        return brk_cur; }
    case 60: case 231: prog_leave(a & 255); return 0;                       /* exit, exit_group */
    case 158:                                                               /* arch_prctl: TLS */
        if (a == 0x1002) { if (b >= 0x800000000000UL) return -1;           /* (4.5) неправильный адрес — wrmsr дал бы ошибку в самом ядре */
            lx_fs[task_current()] = b; __asm__ volatile("wrmsr" : : "c"(0xC0000100u), "a"((u32)b), "d"((u32)(b >> 32))); return 0; }
        if (a == 0x1003 && ok(b, 8)) { *(unsigned long *)b = lx_fs[task_current()]; return 0; }
        return -EINVAL;
    case 218: case 39: case 186: return task_current() + 100;               /* set_tid_address, getpid, gettid */
    case 110: return 1;                                                     /* getppid */
    case 102: case 104: case 107: case 108: return 0;                       /* uid, gid */
    case 273: case 13: case 14: case 131: case 24: case 74: case 75: return 0;   /* сигналы, sched_yield, fsync */
    case 63: {                                                              /* uname */
        if (!ok(a, 390)) return -EFAULT;
        static const char *v[6] = { "Runix", "runix", RUNIX_VERSION, "Runix " RUNIX_VERSION, "x86_64", "" };
        memset((void *)a, 0, 390);
        for (int i = 0; i < 6; i++) memcpy((char *)a + i * 65, v[i], strlen(v[i]));
        return 0; }
    case 16:                                                                /* ioctl: только экран */
        if (!F(a) || F(a)->kind != 3) return -ENOTTY;
        if (b == 0x5401 && ok(c, 60)) { memset((void *)c, 0, 60); return 0; }   /* TCGETS */
        if (b == 0x5413 && ok(c, 8)) {                                       /* TIOCGWINSZ */
            u32 ts = putch_hook ? (u32)term_size() : (79u | 25u << 16);
            u16 *w = (u16 *)c; w[0] = ts >> 16; w[1] = (ts & 0xFFFF) + 1; w[2] = w[3] = 0; return 0; }
        return b == 0x5402 || b == 0x5403 || b == 0x5404 ? 0 : -ENOTTY;
    case 228: case 96: case 201: {                                          /* clock_gettime, gettimeofday, time */
        unsigned long s = nr == 228 && a ? now_ns_div(0) : clock_utc_now(), ns = now_ns_div(1);
        if (nr == 201) { if (a && ok(a, 8)) *(unsigned long *)a = s; return s; }
        unsigned long t = nr == 228 ? b : a;
        if (!ok(t, 16)) return -EFAULT;
        ((unsigned long *)t)[0] = s;
        ((unsigned long *)t)[1] = nr == 228 ? ns : ns / 1000;
        return 0; }
    case 35: case 230: {                                                    /* nanosleep, clock_nanosleep */
        unsigned long t = nr == 35 ? a : c;
        if (!ok(t, 16)) return -EFAULT;
        unsigned long *ts = (unsigned long *)t;
        if (ts[1] >= 1000000000UL) return -EINVAL;
        sleep_ms(ts[0] > 4000000 ? 4000000000u : ts[0] * 1000 + ts[1] / 1000000);
        return 0; }
    case 318: if (b > 65536) b = 65536; if (!ok(a, b)) return -EFAULT; random_bytes((u8 *)a, b); return b;   /* getrandom */
    case 79: { const char *w = fs_cwd(); unsigned long l = strlen(w) + 1;   /* getcwd */
        if (!ok(a, b)) return -EFAULT; if (l > b) return -34;
        memcpy((void *)a, w, l); return l; }
    case 80:                                                                /* chdir */
    case 83: case 258:                                                      /* mkdir, mkdirat */
    case 87: case 84: case 263:                                             /* unlink, rmdir, unlinkat */
    case 21: case 269: case 439: {                                          /* access */
        char q[FS_PATH_MAX];
        u32 z;
        long j = lxpath(nr == 258 || nr == 263 || nr == 269 || nr == 439 ? b : a, q, !(nr == 80 || nr == 21 || nr == 269 || nr == 439));
        if (j) return j;
        if (nr == 80) return fs_chdir(q) ? 0 : -ENOENT;
        if (nr == 83 || nr == 258) return fs_mkdir(q) ? 0 : -EEXIST;
        if (nr == 87 || nr == 84 || nr == 263) return fs_remove(q) ? 0 : -ENOENT;
        return fs_stat(q, &z) > 0 ? 0 : -ENOENT; }
    case 82: case 264: case 316: {                                          /* rename, renameat */
        char q1[FS_PATH_MAX], q2[FS_PATH_MAX];
        long j = lxpath(nr == 82 ? a : b, q1, 1);
        if (!j) j = lxpath(nr == 82 ? b : d, q2, 1);
        if (j) return j;
        return fs_rename(q1, q2) ? 0 : -ENOENT; }
    case 89: case 267: return -EINVAL;                                      /* readlink: ссылок нет */
    case 72: {                                                              /* fcntl */
        struct lxf *f = F(a);
        if (!f) return -EBADF;
        if (b == 0 || b == 1030) {                                          /* F_DUPFD, F_DUPFD_CLOEXEC: копия с номером >= c */
            long to = c;
            if (to < 0) return -EINVAL;                                     /* (4.5) */
            while (to < 16 && fd[to].used) to++;
            if (to >= 16) return -EMFILE;
            fd[to] = *f;
            return to;
        }
        if (b == 3) return f->kind == 3 ? 2 : f->wr ? 1 : 0;                /* F_GETFL */
        return 0; }
    case 32: case 33: case 292: {                                           /* dup, dup2, dup3 */
        struct lxf *f = F(a);
        if (!f) return -EBADF;
        long to = nr == 32 ? 3 : (long)b;
        if (nr == 32) { while (to < 16 && fd[to].used) to++; }
        if (to < 0 || to >= 16) return -EMFILE;
        fd[to] = *f;
        return to; }
    case 7: case 271: {                                                     /* poll, ppoll: всё готово */
        if (!okn(a, b, 8)) return -EFAULT;
        for (unsigned long i = 0; i < b; i++) { short *p = (short *)(a + i * 8 + 4); p[1] = p[0] & 5; }
        return b; }
    case 97: case 302: {                                                    /* getrlimit, prlimit64 */
        unsigned long r = nr == 97 ? b : d;
        if (r && ok(r, 16)) { ((unsigned long *)r)[0] = ((unsigned long *)r)[1] = 256 * 1024; }
        return 0; }
    case 95: return 022;                                                    /* umask */
    case 217: return getdents(a, b, c);                                     /* getdents64 */
    }
    static long told = -1;
    if (nr != told) { char m[48]; ksprintf(m, "linux: unknown syscall %d", (int)nr); klog(m); told = nr; }
    return -ENOSYS;
}

void linux_sys(struct regs *r)
{
    r->eax = sys(r->eax, r->edi, r->esi, r->edx, r->r10, r->r8, r->r9);
}

#else
long linux_load(const char *path, const char *args) { (void)path; (void)args; return -1; }
void linux_sys(struct regs *r) { (void)r; }
#endif
