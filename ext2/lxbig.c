/* ============================================================
   lxbig.c — (4.6) большие программы Linux: с библиотеками (dynamic),
   потоками и сотнями мегабайт кода. Только Runix 64.

   linux.c даёт программе 4 МБ и одним файлом. Здесь — как в Linux:
     - своё адресное пространство (с 1 ТБ до 128 ТБ), ядро остаётся
       в первых 4 ГБ и программе не видно;
     - mmap только записывает "здесь будет память"; настоящая страница
       появляется при первом обращении (ошибка страницы -> lx_fault);
       страницы файлов читаются с диска кусками и общие для всех;
     - программу собирает её же ld-linux-x86-64.so.2; библиотеки лежат
       рядом с программой в папке lib;
     - потоки (clone) — задачи Runix с общей памятью, futex — ожидание.
   Физическая память — та, что у JavaScript браузера (выше 164 МБ):
   пока такая программа работает, скрипты в браузере выключены.
   Всё состояние (файлы, карта памяти) — в памяти ядра, программе не видно.
   ============================================================ */
#include "js.h"
#ifdef __x86_64__
typedef unsigned long u64_;
#define U64 unsigned long
#define ULO 0x10000000000UL
#define UHI 0x7FFFFFFFF000UL
#define PG 4096UL
#define NX (1UL << 63)
#define OWN 0x200UL                              /* бит таблицы: страница только наша (её можно вернуть) */
#define AMASK 0x000FFFFFFFFFF000UL
enum { ENOENT = 2, EIO = 5, EBADF = 9, EAGAIN = 11, ENOMEM = 12, EACCES = 13, EFAULT = 14, EEXIST = 17, ENOTDIR = 20, EISDIR = 21, EINVAL = 22, EMFILE = 24, ENOTTY = 25, ESPIPE = 29, ENOSYS = 38, ETIMEDOUT = 110 };

extern u8 lx_on[]; extern U64 lx_fs[];
int lx_thread_enter(u32 tramp, u32 sp);           /* prog.c */
void lx_thread_ready(int on);
extern int lx_big;

/* ---------- (4.7) несколько программ сразу ----------
   Программа Linux может запускать другие (fork + exec): у каждой своя память (mm), открытые файлы, папка и номер.
   Номер 0 — та, что запустил человек; она уходит — уходят все. Ниже V, nv, P4, fds, exe... — всегда "у той, чья задача сейчас" */
struct vma { U64 s, e, off; u32 fid; u8 prot, shared; };
struct lfd { u8 kind; u8 wr, cx; u32 fid, fl; U64 pos; int obj; };   /* cx — закрыть при exec */
struct mm { U64 *m_p4; struct vma *m_v; int m_nv, refs, own; U64 m_b0, m_b1; };
struct proc { volatile u8 st, vf; u8 sig; int p_main, pid, ppid, p_dcode; volatile int p_dying; volatile u32 p_dt; struct mm *mm; struct lfd *p_fds; char p_exe[FS_PATH_MAX], cwd[FS_PATH_MAX]; };   /* st: 0 свободно, 1 работает, 2 закончилась, ждёт wait; vf — родитель ждёт её exec */
#define NPROC 32
static struct proc PR0[1], *PR = PR0;                /* таблица — в памяти программы; когда никто не работает — одна пустая ячейка */
static struct mm MMS[NPROC];
static u8 pof[TASK_ALL];                          /* чья задача */
static volatile u8 in_sys[TASK_ALL];              /* задача сейчас в ядре: убивать нельзя */
static int next_pid;
static struct proc *cp(void) { return &PR[pof[task_current()]]; }
#define V (cp()->mm->m_v)
#define nv (cp()->mm->m_nv)
#define P4 (cp()->mm->m_p4)
#define brk0 (cp()->mm->m_b0)
#define brk1 (cp()->mm->m_b1)
#define fds (cp()->p_fds)
#define exe (cp()->p_exe)
#define main_t (cp()->p_main)
#define dying (cp()->p_dying)
#define dcode (cp()->p_dcode)
#define root_t (PR[0].p_main)

/* ---------- физические страницы ---------- */
static u8 *frc;                                   /* сколько ЕЩЁ программ держат эту страницу (после fork) */
static u32 pool_lo, pool_hi, pool_at, pool_free, pool_nfree;
static u8 *stage;                                 /* 256 КБ подряд: сюда читает диск */
static int gc_files(void); static u8 *gc_used;
/* (4.7) память контроллеров USB, камеры и фоновых программ (988..1024 МБ) — посреди нашей, если памяти больше 1 ГБ: перешагнуть */
#define HOLE_LO (988u << 20)
#define HOLE_HI (1024u << 20)
static u32 frame(void)                            /* страница (не обнулённая) или 0. Прерывания выключены */
{
    if (pool_at >= HOLE_LO && pool_at < HOLE_HI) pool_at = HOLE_HI;
    if (!pool_free && pool_at + PG > pool_hi) gc_files();
    if (pool_free) { u32 f = pool_free; pool_free = *(u32 *)(U64)f; pool_nfree--; return f; }
    if (pool_at + PG > pool_hi) return 0;
    u32 f = pool_at; pool_at += PG; return f;
}
static void frame_put(u32 f) { if (frc[f >> 12]) { frc[f >> 12]--; return; } *(u32 *)(U64)f = pool_free; pool_free = f; pool_nfree++; }
static void *pool_big(u32 n) { n = (n + 4095) & ~4095u; if (pool_at < HOLE_HI && pool_at + n > HOLE_LO) pool_at = HOLE_HI; if (pool_at + n > pool_hi) return 0; void *p = (void *)(U64)pool_at; pool_at += n; memset(p, 0, n); return p; }
static inline U64 irq_save(void) { U64 f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) : : "memory"); return f; }
static inline void irq_restore(U64 f) { if (f & 0x200) __asm__ volatile("sti" : : : "memory"); }

/* ---------- файлы ---------- */
#define NFILE 3000
struct lf { u8 kind; u8 dirty; u8 seal; u32 born; char path[FS_PATH_MAX]; U64 size; int refs; };   /* kind: 1 диск, 2 в памяти, 3 папка в памяти */
static struct lf *files;
struct ce { u32 fid, pg, fr, next; };
static struct ce *ces; static u32 nce, maxce, *heads;
#define HASHN 65536
static u32 hs(u32 fid, u32 pg) { return (pg * 2654435761u ^ fid * 40503u) >> 16; }
static u32 cache_get(u32 fid, u32 pg) { for (u32 i = heads[hs(fid, pg)]; i; i = ces[i].next) if (ces[i].fid == fid && ces[i].pg == pg) return ces[i].fr; return 0; }
static int cache_put(u32 fid, u32 pg, u32 fr) { if (nce + 1 >= maxce) return 0; u32 i = ++nce, h = hs(fid, pg); ces[i] = (struct ce){ fid, pg, fr, heads[h] }; heads[h] = i; return 1; }
static volatile int io_busy; static u32 io_kb;
static void yield(void) { __asm__ volatile("int $0x81"); }
/* страница файла в памяти; читаем сразу 128 КБ вокруг. Зовут с включёнными прерываниями */
static u32 cache_fill(u32 fid, u32 pg)
{
    struct lf *f = &files[fid];
    for (;;) { U64 fl = irq_save(); if (!io_busy) { io_busy = 1; irq_restore(fl); break; } irq_restore(fl); yield(); }
    u32 r = cache_get(fid, pg);
    if (!r && f->kind == 2) { U64 fl = irq_save(); r = frame(); if (r) { memset((void *)(U64)r, 0, PG); if (!cache_put(fid, pg, r)) r = 0; } irq_restore(fl); }
    else if (!r) {
        u32 a = pg & ~31u, n = 32, got = 0;
        if ((U64)a * PG < f->size) {
            U64 left = f->size - (U64)a * PG;
            int len = left > n * PG ? (int)(n * PG) : (int)left;
            int k = fs_read_at(f->path, a * PG, stage, len);
            if (k != len) { klog("linux: can not read a file of the program"); io_busy = 0; return 0; }
            got = len; io_kb += len / 1024;
        }
        memset(stage + got, 0, n * PG - got);
        for (u32 i = 0; i < n; i++) {
            if (i && (U64)(a + i) * PG >= f->size && a + i != pg) continue;
            if (cache_get(fid, a + i)) continue;
            U64 fl = irq_save(); u32 fr = frame(); irq_restore(fl);
            if (!fr) break;
            memcpy((void *)(U64)fr, stage + i * PG, PG);
            fl = irq_save(); if (!cache_put(fid, a + i, fr)) frame_put(fr); irq_restore(fl);
        }
        r = cache_get(fid, pg);
    }
    io_busy = 0;
    return r;
}
static void full(int k, const char *what) { static u8 told; char m[90]; if (told & 1 << k) return; told |= 1 << k; ksprintf(m, "linux: no more room: %s", what); klog(m); }
static int file_new_(int kind, const char *path, U64 size, int again)
{
    if (kind == 1) for (int i = 1; i < NFILE; i++) if (files[i].kind == 1 && !strcmp(files[i].path, path)) { files[i].size = size; files[i].born = timer_ticks(); return i; }
    for (int i = 1; i < NFILE; i++) if (!files[i].kind) { files[i].kind = kind; files[i].seal = files[i].dirty = 0; files[i].size = size; files[i].refs = 0; files[i].born = timer_ticks(); ksprintf_n(files[i].path, FS_PATH_MAX, "%s", path); return i; }
    if (again) { gc_files(); return file_new_(kind, path, size, 0); }
    full(0, "files in memory"); return 0;
}
static int file_new(int kind, const char *path, U64 size) { U64 fl = irq_save(); int i = file_new_(kind, path, size, 1); irq_restore(fl); return i; }
/* читать/писать содержимое файла через те же страницы (b — память ядра или проверенная память программы) */
static long file_io(u32 fid, U64 at, u8 *b, U64 n, int write)
{
    struct lf *f = &files[fid];
    if (!write) { if (at >= f->size) return 0; if (n > f->size - at) n = f->size - at; }
    for (U64 d = 0; d < n; ) {
        u32 pg = (at + d) / PG, o = (at + d) % PG, k = PG - o;
        if (k > n - d) k = n - d;
        u32 fr = cache_get(fid, pg);
        if (!fr) fr = cache_fill(fid, pg);
        if (!fr) return d ? (long)d : -EIO;
        if (write) memcpy((u8 *)(U64)fr + o, b + d, k); else memcpy(b + d, (u8 *)(U64)fr + o, k);
        d += k;
    }
    if (write && at + n > f->size) f->size = at + n;
    return n;
}

/* ---------- карта памяти программы ---------- */
#define NVMA 16000
/* P4 — таблица верхнего уровня: у каждой задачи своя копия, записи 2..255 у потоков одной программы одинаковы */
static int vfind(U64 a)                           /* первая область с концом > a */
{
    int l = 0, h = nv; struct vma *v = V;
    while (l < h) { int m = (l + h) / 2; if (v[m].e > a) h = m; else l = m + 1; }
    return l;
}
static U64 *pte(U64 a, int make)
{
    U64 *t = P4;
    for (int s = 39; s > 12; s -= 9) {
        U64 *e = &t[(a >> s) & 511];
        if (!(*e & 1)) {
            if (!make) return 0;
            u32 f = frame(); if (!f) return 0;
            memset((void *)(U64)f, 0, PG); *e = f | 7;
            if (s == 39) for (int i = 0; i < TASK_ALL; i++) if (lx_on[i] == 2 && PR[pof[i]].mm == cp()->mm) ((U64 *)(U64)paging_slot_dir_of(i))[(a >> 39) & 511] = f | 7;
        }
        t = (U64 *)(*e & AMASK);
    }
    return &t[(a >> 12) & 511];
}
static inline void inv(U64 a) { __asm__ volatile("invlpg (%0)" : : "r"(a) : "memory"); }
/* по всем страницам [s,e): пропуская пустые места целиком. op: 0 — убрать, 1 — права prot */
static void walk(U64 s, U64 e, int op, int prot)
{
    for (U64 a = s; a < e; ) {
        U64 *t = P4; int sh = 39, skip = 0;
        for (; sh > 12; sh -= 9) { U64 x = t[(a >> sh) & 511]; if (!(x & 1)) { skip = 1; break; } t = (U64 *)(x & AMASK); }
        if (skip) { a = ((a >> sh) + 1) << sh; continue; }
        U64 *p = &t[(a >> 12) & 511];
        if (*p) {
            if (op == 0) { if (*p & OWN) frame_put((u32)(*p & AMASK)); *p = 0; }
            else {
                U64 x = *p & (AMASK | OWN);
                if (x & OWN) *p = prot ? x | 5 | (frc[(x & AMASK) >> 12] ? 0 : prot & 2) | (prot & 4 ? 0 : NX) : x;      /* prot: 1 r, 2 w, 4 x */
                else *p = 0;                                                             /* общая страница файла — придёт заново с новыми правами */
            }
            inv(a);
        }
        a += PG;
    }
}
static int vins(int i, struct vma x) { if (nv >= NVMA) return 0; memmove(V + i + 1, V + i, (nv - i) * sizeof(*V)); V[i] = x; nv++; return 1; }
static int vcut(U64 a)                            /* граница областей в точке a */
{
    int i = vfind(a);
    if (i >= nv || V[i].s >= a) return 1;
    struct vma x = V[i];
    if (nv >= NVMA) return 0;
    V[i].e = a; if (x.fid) x.off += a - x.s; x.s = a;
    return vins(i + 1, x);
}
static int unmap(U64 s, U64 e)
{
    if (!vcut(s) || !vcut(e)) return 0;
    int i = vfind(s), j = i;
    while (j < nv && V[j].e <= e) j++;
    if (j > i) { memmove(V + i, V + j, (nv - j) * sizeof(*V)); nv -= j - i; }
    walk(s, e, 0, 0);
    return 1;
}
static U64 vgap(U64 len, U64 al)                  /* свободное место, сверху вниз */
{
    U64 top = 0x7FFFF0000000UL;
    for (int i = nv - 1; i >= -1; i--) {
        U64 lo = i >= 0 ? V[i].e : ULO;
        if (top > lo && top - lo >= len) { U64 a = (top - len) & ~(al - 1); if (a >= lo) return a; }
        if (i >= 0 && V[i].s < top) top = V[i].s;
    }
    return 0;
}
static long vmap(U64 hint, U64 len, int prot, int shared, u32 fid, U64 off, int fixed)
{
    len = (len + PG - 1) & ~(PG - 1);
    if (!len || len > UHI - ULO) return -ENOMEM;
    U64 a = hint & ~(PG - 1);
    if (fixed) { if (hint & (PG - 1)) return -EINVAL; if (a < ULO || a > UHI - len) return -ENOMEM; }
    U64 fl = irq_save(); long r = -ENOMEM;
    if (fixed == 1) { if (!unmap(a, a + len)) goto out; }
    else {
        int i = a >= ULO && a <= UHI - len ? vfind(a) : -1;
        if (i < 0 || (i < nv && V[i].s < a + len)) { if (fixed) { r = -EEXIST; goto out; } a = vgap(len, len >= 0x200000 ? 0x200000 : PG); }
        if (!a) goto out;
    }
    int i = vfind(a);
    if (i && !fid && V[i - 1].e == a && !V[i - 1].fid && V[i - 1].prot == prot && V[i - 1].shared == shared) { V[i - 1].e = a + len; r = a; goto out; }   /* продолжить соседнюю */
    if (vins(i, (struct vma){ a, a + len, off, fid, (u8)prot, (u8)shared })) r = a;
out:
    irq_restore(fl);
    return r;
}
static long vprot(U64 s, U64 len, int prot)
{
    U64 e = s + ((len + PG - 1) & ~(PG - 1));
    if ((s & (PG - 1)) || s < ULO || e > UHI || e < s) return -EINVAL;
    if (e == s) return 0;
    U64 fl = irq_save(); long r = -ENOMEM;
    if (vcut(s) && vcut(e)) {
        U64 at = s; r = 0;
        for (int i = vfind(s); i < nv && V[i].s < e; i++) { if (V[i].s != at) r = -ENOMEM; at = V[i].e; V[i].prot = prot; walk(V[i].s, V[i].e, 1, prot); }
        if (at != e) r = -ENOMEM;
        for (int i = vfind(s ? s - 1 : 0); i + 1 < nv && V[i].s <= e; ) {        /* склеить одинаковые соседние */
            struct vma *x = &V[i], *y = &V[i + 1];
            if (x->e == y->s && x->prot == y->prot && x->shared == y->shared && x->fid == y->fid && (!x->fid || x->off + (x->e - x->s) == y->off)) { x->e = y->e; memmove(y, y + 1, (nv - i - 2) * sizeof(*V)); nv--; }
            else i++;
        }
    }
    irq_restore(fl);
    return r;
}
/* память программы [p, p+n) размечена и туда можно (w — писать) */
static int uok(U64 p, U64 n, int w)
{
    if (p < ULO || p >= UHI || n > UHI - p) return 0;
    U64 e = p + n, fl = irq_save(); int r = 1;
    for (int i = vfind(p); p < e; i++) { if (i >= nv || V[i].s > p || !(V[i].prot & (w ? 2 : 1))) { r = 0; break; } p = V[i].e; }
    irq_restore(fl);
    return r;
}
static long ustr(U64 p, char *o, int max)          /* строка программы -> ядро; длина или ошибка */
{
    for (int i = 0; i < max; i++) { if ((!i || !((p + i) & (PG - 1))) && !uok(p + i, 1, 0)) return -EFAULT; if (!(o[i] = *(volatile char *)(p + i))) return i; }
    return -36;
}

static int badmem;
/* обращение к странице, которой ещё нет. 1 — сделали, 0 — нельзя */
static int fault_in(U64 a, int write, int exec)
{
    for (int tries = 0; tries < 8; tries++) {
        U64 fl = irq_save();
        int i = vfind(a);
        if (i >= nv || V[i].s > a || !(V[i].prot & (exec ? 4 : write ? 2 : 7))) { irq_restore(fl); return 0; }
        struct vma v = V[i];
        U64 *p = pte(a, 1), bits = 5 | (v.prot & 4 ? 0 : NX);
        if (!p) { badmem = 1; irq_restore(fl); return 0; }
        if (*p & OWN) {
            u32 o = (u32)(*p & AMASK);
            if (frc[o >> 12]) {                      /* общая после fork: пишем — берём себе копию */
                if (!write) { *p = o | OWN | bits; inv(a); irq_restore(fl); return 1; }
                u32 f = frame(); if (!f) { badmem = 1; irq_restore(fl); return 0; }
                memcpy((void *)(U64)f, (void *)(U64)o, PG); frame_put(o); *p = f;
            }
            *p = (*p & AMASK) | OWN | bits | (v.prot & 2); inv(a); irq_restore(fl); return 1; }
        if (!v.fid) {
            u32 f = frame();
            if (!f) { badmem = 1; irq_restore(fl); return 0; }
            memset((void *)(U64)f, 0, PG);
            *p = f | OWN | bits | (v.prot & 2); inv(a); irq_restore(fl); return 1;
        }
        u32 pg = (v.off + (a & ~(PG - 1)) - v.s) / PG, c = cache_get(v.fid, pg);
        if (c) {
            if (v.shared) *p = c | bits | (v.prot & 2);
            else if (write) {
                u32 f = frame();
                if (!f) { badmem = 1; irq_restore(fl); return 0; }
                memcpy((void *)(U64)f, (void *)(U64)c, PG);
                *p = f | OWN | bits | 2;
            } else *p = c | bits;
            inv(a); irq_restore(fl); return 1;
        }
        irq_restore(fl | 0x200);                   /* диск — долгий: пусть идут прерывания */
        if (!cache_fill(v.fid, pg)) { if (pool_at + PG > pool_hi && !pool_free) badmem = 1; return 0; }
    }
    return 0;
}

/* ---------- программа ---------- */
#define NFD 1024                                 /* как в Linux; было 256 — большим сайтам в Chrome мало */
enum { F_FILE = 1, F_DIR, F_TTY, F_EVENT, F_EPOLL, F_PIPE, F_NULL, F_SOCK, F_TIMER, F_INET, F_CDP, F_SND };
/* место в открытом файле — общее у всех копий номера (dup, fork): "{ a; b; } > файл" пишет подряд */
#define NPOS 2048
static struct { U64 at; int n; } *POS;
static int pos_new(void) { U64 fl = irq_save(); for (int i = 1; i < NPOS; i++) if (!POS[i].n) { POS[i].n = 1; POS[i].at = 0; irq_restore(fl); return i; } irq_restore(fl); return 0; }
#define FP(f) (POS[(f)->obj].at)
/* то, на чём потоки ждут друг друга: счётчик (eventfd), таймер, труба, пара сокетов (у каждого конца свой ob), epoll */
#define NOB 512
#define NEP 512                                  /* за сколькими файлами следит один epoll */
#define RING 65536u
struct epe { int fd; u32 ev; U64 data; u32 seen; u8 on; };
struct ob { u8 kind, own; short r, w, peer; U64 ev, at, every; u8 *buf; u32 rd, wr, gen; struct epe *ep; u8 udp, bound, netseen, shut; int x; u32 ip, xg; u16 port, lport; int err; };   /* x — номер соединения в tcp.c (-1 нет) */
static struct ob *O;
static volatile u8 WT[TASK_ALL];
static char exedir[FS_PATH_MAX], root_exe[FS_PATH_MAX], ldname[FS_PATH_MAX], argbuf[1408];   /* exedir — папка главной программы: там lib и root для всех */
static U64 clear_tid[TASK_ALL]; static u8 is_thr[TASK_ALL];
static struct lc { int t; u32 nr, a, b, c; int v; } *last_c; static u32 last_n;   /* последние вызовы: что делал поток перед остановкой */
static u32 ncall[512]; static int trace; static u32 cnt_sys; static u8 told_nr[64];
static struct fw { U64 a; struct mm *m; int t; u32 bits; volatile u8 on; } FW[TASK_ALL];   /* кто ждёт на futex */

static int under(const char *p, const char *d) { int n = strlen(d); return n && !strncmp(p, d, n) && (p[n] == '/' || !p[n]); }
static int has(const char *s, const char *w) { int l = strlen(w); for (; *s; s++) if (!strncmp(s, w, l)) return 1; return 0; }
static const char *base_of(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }
static int has_root; static int in_root(const char *t, char *o);
/* файлы, которые человек сам выбрал для отправки на сайт (lxwin.inc): их программе читать можно. l — путь в UTF-8, r — наш */
static struct { char l[256], r[FS_PATH_MAX]; } given[4]; static int ngiven;
/* путь программы -> путь Runix. Библиотеки система Linux держит в /lib, /usr/lib...; у нас они в папке lib рядом с программой */
static int pabs(const char *t, char *o)            /* относительный путь — от папки этой программы */
{
    char b[FS_PATH_MAX * 2];
    if (t[0] == '/') return fs_abs(t, o);
    if (strlen(t) + strlen(cp()->cwd) + 2 > FS_PATH_MAX) return 0;
    ksprintf(b, "%s/%s", cp()->cwd, t); return fs_abs(b, o);
}
static long lpaths(const char *t, char *o, int w);
static long lpath(U64 p, char *o, int w) { char t[512]; long n = ustr(p, t, sizeof(t)); return n < 0 ? n : lpaths(t, o, w); }
static long lpaths(const char *t, char *o, int w)
{
    int n = strlen(t);
    if (!n) return -ENOENT;
    if (!strcmp(t, "/proc/self/exe")) { ksprintf(o, "%s", exe); return w ? -EACCES : 0; }
    for (int i = 0; i < 4 && !w; i++) if (given[i].l[0] && !strcmp(t, given[i].l)) { ksprintf(o, "%s", given[i].r); return 0; }
    if (!w && in_root(t, o)) return 0;
    if (!w && (under(t, "/lib") || under(t, "/lib64") || under(t, "/usr/lib") || under(t, "/usr/lib64"))) {
        if (has(t, ".so")) { ksprintf_n(o, FS_PATH_MAX, "%s/lib/%s", exedir, base_of(t)); return 0; }
        return -ENOENT;
    }
    if (under(t, "/tmp") || under(t, "/dev/shm")) {        /* временное — в памяти: исчезнет вместе с программой */
        if (n >= FS_PATH_MAX - 8 || has(t, "..")) return -36;
        ksprintf_n(o, FS_PATH_MAX, "/tmp%s", t + (t[1] == 't' ? 4 : 8));
        for (int i = strlen(o); i > 4 && o[i - 1] == '/'; ) o[--i] = 0;
        return 0;
    }
    if (n >= FS_PATH_MAX || !pabs(t, o)) return -36;
    if (under(o, "/tmp")) return 0;
    if (!w && under(o, exedir) && strlen(exedir) > 5) return 0;   /* свою папку читать можно (писать — нет) */
    if (under(o, "/proc") || under(o, "/sys") || under(o, "/dev") || under(o, "/etc") || under(o, "/run") || under(o, "/var")) return -ENOENT;
    if (!w && !strcmp(o, root_exe)) return 0;       /* сама себя программа запускать может: этот файл человек и открыл */
    return cage_ok(root_t, o, w) && !sys_path_protected(o, w) ? 0 : -EACCES;
}
static int mfind(const char *p) { for (int i = 1; i < NFILE; i++) if (files[i].kind >= 2 && !strcmp(files[i].path, p)) return i; return 0; }
/* что это за путь: 0 нет, 1 файл, 2 папка */
static int pstat(const char *p, u32 *sz)
{
    if (!under(p, "/tmp")) return fs_stat(p, sz);
    if (!p[4]) return 2;
    int i = mfind(p); if (!i) return 0;
    *sz = files[i].size; return files[i].kind == 3 ? 2 : 1;
}
/* номер сразу занят (F_NULL): другой поток его уже не получит. Не пригодился — fds[i].kind = 0 */
static int newfd_from(int i) { U64 fl = irq_save(); for (; i < NFD; i++) if (!fds[i].kind) { memset(&fds[i], 0, sizeof(fds[i])); fds[i].kind = F_NULL; irq_restore(fl); return i; } irq_restore(fl); full(1, "open files of one program"); return -EMFILE; }
static int newfd(void) { return newfd_from(0); }
static struct lfd *G(U64 n_) { u32 n = (u32)n_;   /* номер — int: верхняя половина регистра бывает мусором */ return n < NFD && fds[n].kind ? &fds[n] : 0; }

static long wstat(U64 buf, int kind, U64 size, u32 ino)
{
    if (!uok(buf, 144, 1)) return -EFAULT;
    U64 s[18]; memset(s, 0, sizeof(s));
    s[0] = 1; s[1] = ino + 100; s[2] = 1;
    ((u32 *)s)[7] = ((u32 *)s)[8] = 1000;
    ((u32 *)s)[6] = kind == 4 ? 040700 : kind == 2 ? 040755 : kind == 3 ? 020620 : 0100755;
    s[6] = size; s[7] = 4096; s[8] = (size + 511) / 512;
    s[9] = s[11] = s[13] = clock_utc_now();
    memcpy((void *)buf, s, 144);
    return 0;
}
static u32 inum(const char *p) { u32 h = 2166136261u; while (*p) h = (h ^ (u8)*p++) * 16777619u; return h >> 1; }

/* папка root рядом с программой — её "корень Linux": /etc/fonts/fonts.conf берётся из root/etc/fonts/fonts.conf (только чтение) */
static int in_root(const char *t, char *o)
{
    u32 z;
    if (t[0] != '/' || under(t, "/tmp") || under(t, "/proc") || strlen(exedir) + strlen(t) + 6 > FS_PATH_MAX || has(t, "..")) return 0;
    if (!under(t, "/etc") && !under(t, "/usr") && !under(t, "/bin") && !under(t, "/sbin") && !under(t, "/lib") && !under(t, "/lib64") && !under(t, "/var") && !under(t, "/run")) return 0;
    ksprintf(o, "%s/root%s", exedir, t);
    return has_root && fs_stat(o, &z) > 0;
}
/* то, что в Linux читают из /proc и /sys */
static int synth(const char *t)
{
    static const char cpu[] = "processor\t: 0\nvendor_id\t: GenuineIntel\nmodel name\t: Runix CPU\nflags\t\t: fpu tsc msr cx8 cmov mmx fxsr sse sse2 pni ssse3 sse4_1 sse4_2 popcnt\n\n";
    char b[256]; const char *s = b;
    if (!strcmp(t, "/proc/cpuinfo")) s = cpu;
    else if (!strcmp(t, "/proc/meminfo")) ksprintf(b, "MemTotal: %u kB\nMemFree: %u kB\nMemAvailable: %u kB\n", (pool_hi - pool_lo) / 1024, (pool_hi - pool_at) / 1024 + pool_nfree * 4, (pool_hi - pool_at) / 1024 + pool_nfree * 4);
    else if (!strcmp(t, "/sys/devices/system/cpu/online") || !strcmp(t, "/sys/devices/system/cpu/possible") || !strcmp(t, "/sys/devices/system/cpu/present")) s = "0\n";
    else if (!strcmp(t, "/proc/self/stat")) ksprintf(b, "100 (%s) R 1 100 100 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 0 0 0\n", base_of(exe));
    else if (!strcmp(t, "/proc/self/status")) s = "Name:\tprogram\nState:\tR\nThreads:\t1\n";
    else if (!strcmp(t, "/proc/self/cmdline")) s = exe;
    else if (!strcmp(t, "/proc/sys/vm/overcommit_memory")) s = "1\n";
    else if (!strcmp(t, "/proc/sys/kernel/osrelease")) s = "6.1.0\n";
    else if (!strcmp(t, "/etc/os-release")) s = "NAME=Runix\nID=runix\n";
    else if (!strcmp(t, "/etc/passwd")) s = "admin:x:0:0:admin:/:/bin/sh\n";
    else if (!strcmp(t, "/etc/resolv.conf")) { u8 mc[6]; u32 i4, gw, mk, dn; net_info(mc, &i4, &gw, &mk, &dn); if (!dn) return 0; u8 *q = (u8 *)&dn; ksprintf(b, "nameserver %u.%u.%u.%u\n", q[0], q[1], q[2], q[3]); }
    else if (!strcmp(t, "/etc/hosts")) s = "127.0.0.1 localhost\n";
    else if (!strcmp(t, "/etc/nsswitch.conf")) s = "passwd: files\nhosts: files dns\n";
    else return 0;
    int f = file_new(2, t, 0);
    if (!f) return 0;
    file_io(f, 0, (u8 *)s, strlen(s), 1);
    return f;
}
static int maps_file(void);
static long lopen_to(U64 p, U64 fl, struct lfd *f)
{
    char o[FS_PATH_MAX], t[512]; int w = (fl & 3) != 0 || (fl & 0x40);
    long r = ustr(p, t, sizeof(t)); if (r < 0) return r;
    f->fl = fl; f->wr = (fl & 3) != 0;
    if (!strcmp(t, "/dev/null")) { f->kind = F_NULL; return 0; }
    if (!strcmp(t, "/dev/urandom") || !strcmp(t, "/dev/random")) { f->kind = F_NULL; f->obj = 1; return 0; }
    if (!strncmp(t, "/proc/self/fd/", 14)) {          /* то же открытое, но со своим местом и правами */
        int n = 0; for (char *p_ = t + 14; *p_ >= '0' && *p_ <= '9' && n < NFD; p_++) n = n * 10 + *p_ - '0';
        struct lfd *x = G(n); if (!x || x->kind != F_FILE || (w && !x->wr)) return x ? -EACCES : -ENOENT;
        f->kind = F_FILE; f->fid = x->fid; return 0;
    }
    if (!strcmp(t, "/dev/runix-snd")) { f->kind = F_SND; f->wr = 1; return 0; }
    if (!strcmp(t, "/dev/tty")) { f->kind = F_TTY; return 0; }
    if (!w && t[0] == '/' && (f->fid = !strcmp(t, "/proc/self/maps") ? maps_file() : synth(t))) { f->kind = F_FILE; return 0; }
    r = lpath(p, o, w); if (r) return r;
    u32 sz = 0; int k = pstat(o, &sz);
    if (under(o, "/tmp") && k != 2) {
        if ((fl & 0x10000) || (!k && !(fl & 0x40))) return k ? -ENOTDIR : -ENOENT;
        if (k && (fl & 0xC0) == 0xC0) return -EEXIST;
        f->fid = k ? mfind(o) : file_new(2, o, 0); if (!f->fid) return -EMFILE;
        if ((fl & 0x200) && f->wr) files[f->fid].size = 0;
        f->kind = F_FILE; return 0;
    }
    if (k == 2) { if (w) return -EISDIR; f->fid = file_new(1, o, 0); f->kind = F_DIR; return 0; }
    if (fl & 0x10000) return k == 1 ? -ENOTDIR : -ENOENT;
    if (k == 1 && (fl & 0xC0) == 0xC0) return -EEXIST;
    if (!w) { if (k != 1) return -ENOENT; f->fid = file_new(1, o, sz); if (!f->fid) return -EMFILE; f->kind = F_FILE; return 0; }
    if (k != 1 && !(fl & 0x40)) return -ENOENT;
    f->fid = file_new(2, o, 0); if (!f->fid) return -EMFILE;           /* пишем в память, на диск — при закрытии (до 256 КБ) */
    if (k == 1 && !(fl & 0x200) && sz) { int d = file_new(1, o, sz); u8 *b = stage; for (U64 at = 0; d && at < sz; ) { u8 q[512]; long n = file_io(d, at, q, 512, 0); if (n <= 0) break; file_io(f->fid, at, q, n, 1); at += n; } (void)b; }
    files[f->fid].dirty = 1; f->kind = F_FILE;
    return 0;
}
static long lopen(U64 p, U64 fl)
{
    struct lfd x; memset(&x, 0, sizeof(x));
    long e = lopen_to(p, fl, &x); if (e < 0) return e;
    int i = newfd(); if (i < 0) return i;
    if (x.kind == F_FILE || x.kind == F_DIR) { x.obj = pos_new(); if (!x.obj) { fds[i].kind = 0; return -EMFILE; } if ((fl & 0x400) && x.kind == F_FILE) FP(&x) = files[x.fid].size; }
    fds[i] = x;
    return i;
}
static int save1(struct lf *f, u32 fid)
{
    int first = 1; u8 *b = (u8 *)(BIG(13) + 0x10000);
    for (U64 at = 0; at < f->size || first; first = 0) {
        long n = file_io(fid, at, b, 32768, 0); if (n < 0) return 0;
        if (first ? !fs_write_file(f->path, b, n) : !fs_append(f->path, b, n, 0)) return 0;
        at += n; if (!n) break;
    }
    return 1;
}
static void lockf(volatile int *l) { for (;;) { U64 fl = irq_save(); if (!*l) { *l = 1; irq_restore(fl); return; } irq_restore(fl); yield(); } }
static volatile int big_busy;                      /* BIG(13): одна программа за раз */
/* файл на диске стал другим: прочитанные страницы больше не годятся (кто открыл раньше — дочитает старое) */
static void forget_path(const char *p) { U64 fl = irq_save(); for (int i = 1; i < NFILE; i++) if (files[i].kind == 1 && !strcmp(files[i].path, p)) files[i].path[0] = 0; irq_restore(fl); }
static void save(u32 fid)
{
    struct lf *f = &files[fid];
    if (f->kind != 2 || f->dirty != 1 || f->path[0] != '/' || under(f->path, "/tmp")) return;
    f->dirty = 0;
    lockf(&big_busy); int ok_ = f->size <= FILE_MAX && save1(f, fid); big_busy = 0; forget_path(f->path);
    if (ok_) return;
    char m[200]; ksprintf_n(m, sizeof(m), "%s is not saved: %s", f->path, f->size > FILE_MAX ? "the file is too big" : "no room on the disk"); klog(m); kprintf("\nRunix: %s\n", m);
}
/* ---------- ожидание ---------- */
static U64 mono_ns(void);
static void ring_put(struct ob *o, const void *p, u32 n); static void ring_get(struct ob *o, void *p, u32 n);
static void poke(void) { for (int i = 0; i < TASK_ALL; i++) if (WT[i]) task_wake(i); }
static volatile int cw_on;                       /* есть окно на столе (lxwin.inc) */
static volatile u32 cw_due; static void cw_later(void);   /* когда закрывать браузер после того, как закрыли окно */
static int cw_die;                               /* задачу просили убить: закончить всё и уйти */
static void cw_feed(const u8 *b, U64 n);
static int net_ok; static u16 rnd16(void) { u16 v; random_bytes((u8 *)&v, 2); return v; }
static int inet_n;                                /* программа открывала сеть: ждём — заодно разбираем пакеты */
static void tty_pump(void); static void reap(void);
static int nap(U64 end)                           /* до события или времени end (0 — без срока); 0 — время вышло */
{
    if (dying) return 0;
    tty_pump(); reap();
    U64 n = mono_ns(); if (end && n >= end) return 0;
    U64 ms = end ? (end - n) / 1000000 + 1 : 20; if (ms > 20) ms = 20; if (inet_n && ms > 10) ms = 10;
    if (inet_n) net_poll();
    int t = task_current(); U64 fl = irq_save(); WT[t] = 1; task_nap(timer_ticks() + (u32)ms * TIMER_HZ / 1000 + 1); WT[t] = 0; irq_restore(fl);
    return 1;
}
static int ob_new_(int kind);
static int ob_new(int kind) { U64 fl = irq_save(); int i = ob_new_(kind); irq_restore(fl); return i; }
static int ob_new_(int kind)
{
    for (int i = 1; i < NOB; i++) if (!O[i].kind) {
        u8 *b = O[i].buf; struct epe *e = O[i].ep; memset(&O[i], 0, sizeof(O[i])); O[i].buf = b; O[i].ep = e;
        U64 fl = irq_save();
        if ((kind == F_PIPE || kind == F_SOCK || kind == F_INET) && !b) O[i].buf = pool_big(RING);
        if (kind == F_EPOLL) { if (!e) O[i].ep = pool_big(NEP * sizeof(struct epe)); else memset(e, 0, NEP * sizeof(struct epe)); }
        irq_restore(fl);
        if ((kind == F_PIPE || kind == F_SOCK || kind == F_INET) && !O[i].buf) return 0;
        if (kind == F_EPOLL && !O[i].ep) return 0;
        O[i].kind = kind; O[i].own = pof[task_current()]; return i;
    }
    full(2, "pipes and sockets"); return 0;
}
static void ob_ref(struct lfd *f, int d)
{
    if (f->kind == F_FILE || f->kind == F_DIR) { U64 fl = irq_save(); if (f->obj) POS[f->obj].n += d; irq_restore(fl); return; }
    if (f->kind != F_EVENT && f->kind != F_EPOLL && f->kind != F_PIPE && f->kind != F_SOCK && f->kind != F_TIMER && f->kind != F_INET) return;
    struct ob *o = &O[f->obj];
    if (f->kind == F_PIPE && f->wr) o->w += d; else o->r += d;
    if (o->r + o->w <= 0) { if (f->kind == F_SOCK && o->peer) { O[o->peer].peer = 0; O[o->peer].gen++; } if (f->kind == F_INET && !o->udp && o->x >= 0) tcp_x_close(o->x); o->kind = 0; }
    if (d < 0) { o->gen++; poke(); }
}
static void ring_put(struct ob *o, const void *p, u32 n) { const u8 *b = p; for (u32 d = 0; d < n; ) { u32 a = o->wr % RING, k = RING - a; if (k > n - d) k = n - d; memcpy(o->buf + a, b + d, k); d += k; o->wr += k; } }
static void ring_get(struct ob *o, void *p, u32 n) { u8 *b = p; for (u32 d = 0; d < n; ) { u32 a = o->rd % RING, k = RING - a; if (k > n - d) k = n - d; if (b) memcpy(b + d, o->buf + a, k); d += k; o->rd += k; } }
static void timer_tick(struct ob *o) { U64 n = mono_ns(); while (o->at && n >= o->at) { o->ev++; o->gen++; if (o->every) { U64 k = (n - o->at) / o->every; o->ev += k; o->at += (k + 1) * o->every; } else o->at = 0; } }
static int tty_ready(void);
static int ready(struct lfd *f)                   /* 1 можно читать, 4 писать, 16 другой конец закрыт */
{
    struct ob *o = &O[f->obj];
    switch (f->kind) {
    case F_EVENT: return (o->ev ? 1 : 0) | 4;
    case F_TIMER: timer_tick(o); return o->ev ? 1 : 0;
    case F_PIPE: return f->wr ? (RING - (o->wr - o->rd) >= 4096 ? 4 : 0) | (o->r > 0 ? 0 : 8) : (o->wr != o->rd ? 1 : 0) | (o->w > 0 ? 0 : 16);
    case F_SOCK: if (o->ev) return 0;            /* слушает: гостей не будет */
        return (o->wr != o->rd ? 1 : 0) | (o->peer ? (RING - (O[o->peer].wr - O[o->peer].rd) > 8192 ? 4 : 0) : 0x2011);
    case F_INET:
        if (o->udp) return (o->wr != o->rd ? 1 : 0) | 4;
        if (o->x < 0) return o->err ? 0x201D : 0x2010;       /* ещё не соединяли */
        { int st = tcp_x_state(o->x); u32 g = tcp_x_gen(o->x); if (g != o->xg) { o->xg = g; o->gen++; }
          if (!st) return 0;
          if (st < 0) return 0x201D;
          return (tcp_x_avail(o->x) > 0 ? 1 : 0) | (tcp_x_eof(o->x) ? 0x2001 : 0) | (tcp_x_room(o->x) >= 2048 ? 4 : 0); }
    case F_EPOLL: for (int i = 0; i < NEP; i++) if (o->ep[i].on && fds[o->ep[i].fd].kind && fds[o->ep[i].fd].kind != F_EPOLL && (ready(&fds[o->ep[i].fd]) & (o->ep[i].ev | 24))) return 1; return 0;
    case F_TTY: return 4 | tty_ready();
    }
    return 5;
}
/* ---------- интернет ---------- */
struct ud { u32 len, ip; u16 port, z; };
static u16 be16(u16 v) { return (u16)(v >> 8 | v << 8); }
static int udp_in(u32 src, u16 sport, u16 dport, const u8 *d, int len)   /* зовёт net.c: пакет на порт программы */
{
    for (int i = 1; O && i < NOB; i++) {
        struct ob *o = &O[i];
        if (o->kind != F_INET || !o->udp || o->lport != dport || !dport) continue;
        if (o->port && (o->port != sport || o->ip != src)) continue;
        struct ud h = { (u32)len, src, sport, 0 };
        U64 fl = irq_save();
        if (RING - (o->wr - o->rd) >= sizeof(h) + len) { ring_put(o, &h, sizeof(h)); ring_put(o, d, len); o->gen++; }
        irq_restore(fl); poke();
        return 1;
    }
    return 0;
}
static int net_go(void)                          /* сеть есть и клетка пускает */
{
    static u8 told; struct cage *c = &CAGE[root_t];
    if (c->on && c->net != 1) { if (told != 1 || !inet_n) { told = 1; inet_n = 1; klog("linux: no internet for this program (not allowed)"); } return -EACCES; }
    if (!inet_n) { inet_n = 1; u8 *m = pool_big(48 * 65536); if (!m) return -ENOMEM; tcp_x_mem(m); net_udp_more = udp_in; net_ok = 1; }
    if (!net_ok) return -EACCES;
    return net_up() || net_init() ? 0 : -101;
}
static long inet_connect(struct lfd *f, U64 a, U64 len)
{
    struct ob *o = &O[f->obj]; u8 sa[16];
    if (len < 8 || !uok(a, len < 16 ? len : 16, 0)) return -EFAULT;
    memcpy(sa, (void *)a, len < 16 ? len : 16);
    if (*(u16 *)sa == 0 && o->udp) { o->port = 0; o->ip = 0; return 0; }
    if (*(u16 *)sa != 2) return -97;
    long e = net_go(); if (e) return e;
    u32 ip = *(u32 *)(sa + 4); u16 port = be16(*(u16 *)(sa + 2));
    if (o->udp) { o->ip = ip; o->port = port; if (!o->lport) o->lport = (u16)(41000 + rnd16() % 20000); return 0; }
    if (o->x >= 0) { int st = tcp_x_state(o->x); return !st ? -114 : st > 0 ? -106 : -111; }
    o->ip = ip; o->port = port;
    int x = tcp_x_open(ip, port); if (x < 0) return -EAGAIN;
    o->x = x; o->xg = tcp_x_gen(x);
    if (f->fl & 0x800) return -115;
    int st; while (!(st = tcp_x_state(x))) if (!nap(0)) return -4;
    return st > 0 ? 0 : st == -2 ? -ETIMEDOUT : -111;
}
static long inet_recv(struct lfd *f, u8 *b, U64 n, int nowait, int peek, u32 *ip, u16 *port, int *full)
{
    struct ob *o = &O[f->obj];
    if (n > 1 << 20) n = 1 << 20;
    if (o->udp) {
        U64 z;
        for (;;) { z = irq_save(); if (o->wr != o->rd) break; irq_restore(z); if (nowait) return -EAGAIN; if (!nap(0)) return -4; }
        struct ud h; u8 q[1500]; u32 back = o->rd; ring_get(o, &h, sizeof(h)); u32 k = h.len < sizeof(q) ? h.len : sizeof(q); ring_get(o, q, k); if (h.len > k) ring_get(o, 0, h.len - k); if (peek) o->rd = back;
        irq_restore(z);
        if (n > k) n = k;
        memcpy(b, q, n); if (ip) { *ip = h.ip; *port = h.port; } if (full) *full = h.len;
        return n;
    }
    if (o->x < 0) return -107;
    for (;;) {
        net_poll();
        int k = tcp_x_read(o->x, b, (int)n, peek); if (k > 0) { if (ip) { *ip = o->ip; *port = o->port; } if (full) *full = k; return k; }
        int st = tcp_x_state(o->x);
        if (st < 0) return st == -3 ? -104 : -111;
        if (st && tcp_x_eof(o->x)) return tcp_x_avail(o->x) > 0 ? tcp_x_read(o->x, b, (int)n, peek) : 0;
        if (nowait || !n) return n ? -EAGAIN : 0;
        if (!nap(0)) return -4;
    }
}
static long inet_send(struct lfd *f, const u8 *b, U64 n, int nowait, u32 ip, u16 port)
{
    struct ob *o = &O[f->obj];
    if (o->udp) {
        if (!port) { ip = o->ip; port = o->port; } if (!port) return -89;
        long e = net_go(); if (e) return e;
        if (n > 1400) return -90;
        if (!o->lport) o->lport = (u16)(41000 + rnd16() % 20000);
        u8 q[1400]; memcpy(q, b, n);
        return net_udp_to(ip, o->lport, port, q, (int)n) ? (long)n : -101;
    }
    if (o->x < 0) return -32;
    for (U64 d = 0;;) {
        int st = tcp_x_state(o->x); if (st < 0 || o->shut) return -32;
        while (d < n) { u8 q[1400]; u32 k = n - d > 1400 ? 1400 : (u32)(n - d); memcpy(q, b + d, k); int w = st ? tcp_x_write(o->x, q, k) : 0; d += w; if (w < (int)k) break; }
        if (d == n) return d;
        if (nowait) return d ? (long)d : -EAGAIN;
        if (!nap(0)) return -4;
    }
}
/* список кусков: UDP — один пакет; TCP — подряд. b — память ядра с копией списка */
static long inet_iov(struct lfd *f, U64 iov, int cnt, int wr, int nowait, int peek, u32 *ip, u16 *port, int *full)
{
    U64 v[64][2], tot = 0; long sum = 0;
    if (cnt < 0 || cnt > 64 || !uok(iov, cnt * 16, 0)) return -EFAULT;
    memcpy(v, (void *)iov, cnt * 16);
    for (int i = 0; i < cnt; i++) { if (v[i][1] > 1 << 30 || (v[i][1] && !uok(v[i][0], v[i][1], !wr))) return -EFAULT; tot += v[i][1]; }
    if (O[f->obj].udp) {
        u8 q[1500]; U64 d = 0;
        if (wr) { if (tot > 1400) return -90; for (int i = 0; i < cnt; i++) { memcpy(q + d, (void *)v[i][0], v[i][1]); d += v[i][1]; } return inet_send(f, q, d, nowait, ip ? *ip : 0, port ? *port : 0); }
        long k = inet_recv(f, q, sizeof(q), nowait, peek, ip, port, full); if (k < 0) return k;
        for (int i = 0; i < cnt && d < (U64)k; i++) { U64 m = (U64)k - d < v[i][1] ? (U64)k - d : v[i][1]; memcpy((void *)v[i][0], q + d, m); d += m; }
        return d;
    }
    for (int i = 0; i < cnt; i++) {
        if (!v[i][1]) continue;
        long k = wr ? inet_send(f, (u8 *)v[i][0], v[i][1], nowait, 0, 0) : inet_recv(f, (u8 *)v[i][0], v[i][1], nowait || sum, peek, ip, port, full);
        if (k < 0) return sum ? sum : k;
        sum += k; if ((U64)k < v[i][1]) break;
    }
    return sum;
}
static int sa_put(U64 a, U64 lp, u32 ip, u16 port)   /* адрес — программе */
{
    if (!a) return 0;
    if (!uok(lp, 4, 1)) return -EFAULT;
    u32 l = *(u32 *)lp; u8 sa[16]; memset(sa, 0, 16); *(u16 *)sa = 2; *(u16 *)(sa + 2) = be16(port); *(u32 *)(sa + 4) = ip;
    if (l > 16) l = 16; if (l && !uok(a, l, 1)) return -EFAULT;
    memcpy((void *)a, sa, l); *(u32 *)lp = 16; return 0;
}
static int sa_get(U64 a, U64 l, u32 *ip, u16 *port) { u8 sa[8]; *ip = 0; *port = 0; if (!a || !l) return 0; if (l < 8 || !uok(a, 8, 0)) return -EFAULT; memcpy(sa, (void *)a, 8); if (*(u16 *)sa != 2) return -97; *ip = *(u32 *)(sa + 4); *port = be16(*(u16 *)(sa + 2)); return 0; }
static long inet_msg(struct lfd *f, U64 mp, int wr, int nw, int fl)   /* sendmsg / recvmsg */
{
    U64 m[7]; if (!uok(mp, 56, 1)) return -EFAULT; memcpy(m, (void *)mp, 56);
    u32 ip = 0; u16 port = 0; int full = 0; long k;
    if (wr) { k = sa_get(m[0], (u32)m[1], &ip, &port); if (k) return k; return inet_iov(f, m[2], (int)m[3], 1, nw, 0, &ip, &port, 0); }
    k = inet_iov(f, m[2], (int)m[3], 0, nw, fl & 2, &ip, &port, &full); if (k < 0) return k;
    if (m[0]) { long e = sa_put(m[0], mp + 8, ip, port); if (e) return e; }
    ((U64 *)mp)[5] = 0; ((u32 *)mp)[12] = O[f->obj].udp && full > k ? 0x20 : 0;
    return k;
}
/* пара сокетов: сообщения [длина, тип 0 поток / 1 пакет, число файлов][файлы][данные] */
struct mh { u32 len, pkt, nf; };
static U64 iov1[TASK_ALL][2];
static int is_web(const char *p) { p = base_of(p); return !strcmp(p, "chrome") || !strcmp(p, "brave"); }   /* браузеры, которым даём окно */
static u32 sock_avail(struct ob *o)               /* FIONREAD: сколько байт ждёт (Chrome спрашивает это перед каждой порцией звука) */
{
    U64 q = irq_save(); u32 back = o->rd, n = 0; struct mh h;
    while (o->rd != o->wr) { ring_get(o, &h, sizeof(h)); n += h.len; if (h.pkt) break; ring_get(o, 0, h.nf * sizeof(struct lfd) + h.len); }
    o->rd = back; irq_restore(q); return n;
}
static long sock_send(struct lfd *f, U64 iov, int cnt, const struct lfd *pass, int np, int nowait)
{
    U64 tot = 0; U64 v[2];
    if (cnt == -1) cnt = 1; else if (cnt < 0 || cnt > 64 || !uok(iov, cnt * 16, 0)) return -EFAULT;   /* -1: список один, в ядре (sock_1) */
    for (int i = 0; i < cnt; i++) { memcpy(v, (void *)(iov + i * 16), 16); if (v[1] && !uok(v[0], v[1], 0)) return -EFAULT; tot += v[1]; if (tot > 1 << 30) return -EINVAL; }
    if (tot > RING - 8192) { if (f->pos) return -90; tot = RING - 8192; }
    for (;;) {
        struct ob *o = &O[f->obj]; if (!o->peer) return -32;
        struct ob *p = &O[o->peer]; U64 need = sizeof(struct mh) + np * sizeof(*pass) + tot;
        if (RING - (p->wr - p->rd) >= need) {
            for (int i = 0; i < cnt; i++) { memcpy(v, (void *)(iov + i * 16), 16); for (U64 q = 0; q < v[1] && q < tot; q += PG) (void)*(volatile u8 *)(v[0] + q); }   /* страницы — заранее */
            U64 q_ = irq_save(); if (RING - (p->wr - p->rd) < need || !o->peer) { irq_restore(q_); continue; }
            struct mh h = { (u32)tot, (u32)f->pos, (u32)np }; U64 left = tot;
            ring_put(p, &h, sizeof(h)); for (int i = 0; i < np; i++) { struct lfd x = pass[i]; ob_ref(&x, 1); ring_put(p, &x, sizeof(x)); }
            for (int i = 0; i < cnt && left; i++) { memcpy(v, (void *)(iov + i * 16), 16); U64 k = v[1] < left ? v[1] : left; ring_put(p, (void *)v[0], (u32)k); left -= k; }
            p->gen++; poke(); irq_restore(q_); return tot;
        }
        if (nowait) return -EAGAIN;
        if (!nap(0)) return -4;
    }
}
static long sock_recv(struct lfd *f, U64 iov, int cnt, struct lfd *got, int *ng, int maxg, int nowait, int peek)
{
    U64 v[2]; long sum = 0;
    if (cnt == -1) cnt = 1; else if (cnt < 0 || cnt > 64 || !uok(iov, cnt * 16, 0)) return -EFAULT;   /* -1: список один, в ядре (sock_1) */
    for (int i = 0; i < cnt; i++) { memcpy(v, (void *)(iov + i * 16), 16); if (v[1] && !uok(v[0], v[1], 1)) return -EFAULT; }
    struct ob *o = &O[f->obj];
    for (int i = 0; i < cnt; i++) { memcpy(v, (void *)(iov + i * 16), 16); for (U64 q = 0; q < v[1] && q < RING; q += PG) { volatile u8 *z = (u8 *)(v[0] + q); *z = *z; } }   /* страницы — заранее */
    U64 q_;
    for (;;) { q_ = irq_save(); if (o->rd != o->wr) break; irq_restore(q_); if (!o->peer) return 0; if (nowait) return -EAGAIN; if (!nap(0)) return -4; }
    u32 back = o->rd; struct mh h; ring_get(o, &h, sizeof(h));
    for (u32 i = 0; i < h.nf; i++) { struct lfd x; ring_get(o, &x, sizeof(x)); if (peek) continue; if (got && *ng < maxg) got[(*ng)++] = x; else ob_ref(&x, -1); }
    u32 left = h.len;
    for (int i = 0; i < cnt && left; i++) { memcpy(v, (void *)(iov + i * 16), 16); u32 k = v[1] < left ? (u32)v[1] : left; ring_get(o, (void *)v[0], k); left -= k; sum += k; }
    if (peek) o->rd = back;
    else if (left) { if (h.pkt) ring_get(o, 0, left); else { h.len = left; h.nf = 0; o->rd -= sizeof(h); U64 at = o->rd, w = o->wr; o->wr = (u32)at; ring_put(o, &h, sizeof(h)); o->wr = (u32)w; } }   /* поток: остаток — снова сообщение */
    if (!peek) { o->gen++; poke(); }
    irq_restore(q_);
    return sum;
}
static void fd_close(int i)
{
    struct lfd *f = &fds[i]; u32 fid = f->fid;
    if (f->kind == F_FILE && files[fid].kind == 2) save(fid);
    ob_ref(f, -1);
    f->kind = 0;
    for (int k = 0; O && k < NOB; k++) if (O[k].kind == F_EPOLL && O[k].own == pof[task_current()]) for (int j = 0; j < NEP; j++) if (O[k].ep[j].on && O[k].ep[j].fd == i) O[k].ep[j].on = 0;
}
static volatile int out_busy;
static void out1(const char *s, U64 n);
static void out(const char *s, U64 n)                /* потоки печатают по очереди */
{
    for (;;) { U64 fl = irq_save(); if (!out_busy || !task_alive(out_busy - 1)) { out_busy = task_current() + 1; irq_restore(fl); break; } irq_restore(fl); yield(); }
    out1(s, n); out_busy = 0;
}
static void out1(const char *s, U64 n)
{
    for (U64 i = 0; i < n; ) {
        unsigned c = (u8)s[i];
        if (c < 128) { putch((char)c); i++; continue; }
        U64 k = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1; if (i + k > n) k = n - i;
        unsigned cp = k == 2 ? (c & 0x1F) << 6 | (s[i + 1] & 0x3F) : k == 3 ? (c & 0x0F) << 12 | (s[i + 1] & 0x3F) << 6 | (s[i + 2] & 0x3F) : '?';
        putch((char)cp_to_code(cp)); i += k;
    }
}
static u32 snd_queued(void);
static long tty_read(u8 *b, U64 len, int nowait);
static long lread(U64 n, U64 b, U64 len, long at)
{
    struct lfd *f = G(n); if (!f) return -EBADF;
    if (len > 0x7FFFF000) len = 0x7FFFF000;
    if (!uok(b, len, 1)) return -EFAULT;
    if (f->kind == F_FILE) { long r = file_io(f->fid, at >= 0 ? (U64)at : FP(f), (u8 *)b, len, 0); if (at < 0 && r > 0) FP(f) += r; return r; }
    if (f->kind == F_INET) return inet_recv(f, (u8 *)b, len, f->fl & 0x800, 0, 0, 0, 0);
    if (f->kind == F_NULL) { if (!f->obj) return 0; for (U64 i = 0; i < len; i += 256) { u8 q[256]; random_bytes(q, 256); memcpy((u8 *)b + i, q, len - i < 256 ? len - i : 256); } return len; }
    if (f->kind == F_TTY) return tty_read((u8 *)b, len, f->fl & 0x800);
    if (f->kind == F_SND) { if (len < 4) return -EINVAL; *(u32 *)b = snd_queued(); return 4; }
    if (f->kind == F_DIR) return -EISDIR;
    if (f->kind == F_EVENT || f->kind == F_TIMER) {
        struct ob *o = &O[f->obj]; if (len < 8) return -EINVAL;
        while (!(ready(f) & 1)) { if (f->fl & 0x800) return -EAGAIN; if (!nap(o->at)) { if (dying) return -4; } }
        U64 x = o->ev; if (f->pos) { x = 1; o->ev--; } else o->ev = 0;       /* pos = 1 — EFD_SEMAPHORE */
        *(U64 *)b = x; o->gen++; poke(); return 8;
    }
    if (f->kind == F_PIPE) {
        struct ob *o = &O[f->obj]; if (f->wr) return -EBADF;
        while (o->rd == o->wr) { if (o->w <= 0 || !len) return 0; if (f->fl & 0x800) return -EAGAIN; if (!nap(0)) return -4; }
        u32 k = o->wr - o->rd; if (k > len) k = (u32)len; { u8 q[512]; U64 d = 0; while (d < k) { u32 m = k - d > 512 ? 512 : (u32)(k - d); U64 z = irq_save(); if (o->wr - o->rd < m) m = o->wr - o->rd; ring_get(o, q, m); irq_restore(z); if (!m) break; memcpy((u8 *)b + d, q, m); d += m; } k = (u32)d; } o->gen++; poke(); return k;
    }
    return f->fl & 0x800 ? -EAGAIN : 0;
}
static long snd_write(const u8 *b, U64 len);
static long lwrite(U64 n, U64 b, U64 len, long at)
{
    struct lfd *f = G(n); if (!f) return -EBADF;
    if (len > 0x7FFFF000) len = 0x7FFFF000;
    if (!uok(b, len, 0)) return -EFAULT;
    if (f->kind == F_TTY) {
        if (!cw_on && !cw_die) out((const char *)b, len);
        if ((u32)n == 2 && len > 3) { char m[156]; const char *q = (const char *)b; int k = 7; memcpy(m, "linux> ", 7); for (U64 i = 0; i < len; i++) { if (q[i] != '\n' && k < 150) m[k++] = q[i]; if (q[i] == '\n' || i + 1 == len || k == 150) { m[k] = 0; if (k > 7) klog(m); k = 7; } } }   /* ошибки — и в журнал */
        return len;
    }
    if (f->kind == F_INET) return inet_send(f, (const u8 *)b, len, f->fl & 0x800, 0, 0);
    if (f->kind == F_NULL) return len;
    if (f->kind == F_SND) return snd_write((const u8 *)b, len);
    if (f->kind == F_CDP) { for (U64 d = 0; d < len && cw_on; ) { u8 q[2048]; u32 k = len - d > sizeof(q) ? sizeof(q) : (u32)(len - d); memcpy(q, (void *)(b + d), k); cw_feed(q, k); d += k; } return len; }
    if (f->kind == F_PIPE) {
        struct ob *o = &O[f->obj]; if (!f->wr) return -EBADF;
        for (U64 d = 0; d < len; ) {
            if (o->r <= 0) return -32;
            u32 k = RING - (o->wr - o->rd); if (k > len - d) k = (u32)(len - d);
            if (!k) { if (f->fl & 0x800) return d ? (long)d : -EAGAIN; if (!nap(0)) return -4; continue; }
            { u8 q[512]; if (k > 512) k = 512; memcpy(q, (void *)(b + d), k); U64 z = irq_save(); if (RING - (o->wr - o->rd) < k) { irq_restore(z); continue; } ring_put(o, q, k); irq_restore(z); } d += k; o->gen++; poke();
        }
        return len;
    }
    if (f->kind == F_EVENT) { if (len < 8) return -EINVAL; O[f->obj].ev += *(U64 *)b; O[f->obj].gen++; poke(); return 8; }
    if (f->kind != F_FILE || !f->wr) return -EBADF;
    if (len > 0x4000000) return -28;
    if (files[f->fid].seal & 24) return -1;                 /* запечатано от записи */
    if (at < 0 && (f->fl & 0x400)) FP(f) = files[f->fid].size;
    long r = file_io(f->fid, at >= 0 ? (U64)at : FP(f), (u8 *)b, len, 1);
    if (r > 0) files[f->fid].dirty = 1;
    if (at < 0 && r > 0) FP(f) += r;
    return r;
}

/* ---------- время ---------- */
static U64 tsc0, tsc_khz; static u32 tick0;
static U64 rdtsc(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return (U64)d << 32 | a; }
static U64 mono_ns(void) { U64 d = rdtsc() - tsc0; return (U64)tick0 * 10000000UL + d / tsc_khz * 1000000UL + d % tsc_khz * 1000000UL / tsc_khz; }

/* ---------- потоки ---------- */
struct start { U64 regs[15]; U64 rsp, rip; };
static struct start thr0; static volatile int thr_go; static U64 thr_fs, thr_ctid; static int thr_proc, thr_set;
static u32 tramp_put(int t, const struct start *s)  /* код в памяти 4 МБ программы: поставить все регистры и прыгнуть */
{
    u8 *c = (u8 *)(0x400000UL + (U64)t * 4096), *d = c + 256; int k = 0;
    memcpy(d, s, sizeof(*s));
    c[k++] = 0x48; c[k++] = 0xBC; *(U64 *)(c + k) = (U64)d; k += 8;                    /* mov rsp, d */
    static const u8 pops[] = { 0x41,0x5F,0x41,0x5E,0x41,0x5D,0x41,0x5C,0x41,0x5B,0x41,0x5A,0x41,0x59,0x41,0x58,0x5F,0x5E,0x5D,0x5B,0x5A,0x59,0x58 };
    memcpy(c + k, pops, sizeof(pops)); k += sizeof(pops);                             /* pop r15 ... pop rax — порядок struct regs */
    c[k] = 0x48; c[k + 1] = 0x8B; c[k + 2] = 0x25; *(int *)(c + k + 3) = (int)((d + 120) - (c + k + 7)); k += 7;   /* mov rsp, [..] */
    c[k] = 0xFF; c[k + 1] = 0x25; *(int *)(c + k + 2) = (int)((d + 128) - (c + k + 6));                             /* jmp [..] */
    return (u32)(U64)c;
}
static int futex_wake(U64 a, int n, u32 bits) { int k = 0; U64 fl = irq_save(); for (int i = 0; i < TASK_ALL && k < n; i++) if (FW[i].on && FW[i].a == a && FW[i].m == cp()->mm && (FW[i].bits & bits)) { FW[i].on = 0; k++; task_wake(i); } irq_restore(fl); return k; }
static void set_fs(U64 b) { int t = task_current(); lx_fs[t] = b; __asm__ volatile("wrmsr" : : "c"(0xC0000100u), "a"((u32)b), "d"((u32)(b >> 32))); }
static void p4_load(int t)                         /* каталог задачи: низ — ядро и 4 МБ слота, дальше — память её программы */
{
    U64 *d = (U64 *)(U64)paging_slot_dir_of(t), *z = (U64 *)(U64)paging_slot_dir_of(root_t), *m = P4;
    if (d != z) { d[0] = z[0]; d[1] = z[1]; for (int i = 256; i < 512; i++) d[i] = z[i]; }
    if (d != m) for (int i = 2; i < 256; i++) d[i] = m[i];
}
static void tlb(void) { U64 c; __asm__ volatile("mov %%cr3, %0; mov %0, %%cr3" : "=r"(c) : : "memory"); }
static void thread_main(void)
{
    int t = task_current();
    struct start s = thr0; U64 fs = thr_fs;
    clear_tid[t] = thr_ctid; is_thr[t] = 1; FW[t].on = 0;
    U64 *p4 = (U64 *)(U64)paging_slot_dir_of(t);
    U64 fl = irq_save(); pof[t] = thr_proc; p4_load(t); lx_on[t] = 2; irq_restore(fl);
    lx_thread_ready(1);
    task_set_cr3((u32)(U64)p4);
    u32 c = tramp_put(t, &s);
    set_fs(fs);
    thr_go = 0;
    lx_thread_enter(c, c + 1024);
    in_sys[t] = 1;
    /* поток закончился */
    U64 ct = clear_tid[t]; clear_tid[t] = 0;
    if (ct && !dying && uok(ct, 4, 1)) { *(volatile u32 *)ct = 0; futex_wake(ct, 1000, ~0u); }
    is_thr[t] = 0; lx_on[t] = 0; lx_fs[t] = 0;
    lx_thread_ready(0);
    task_set_cr3(0);
    in_sys[t] = 0; pof[t] = 0;                     /* последним: главный поток ждёт этого */
}
#include "lxproc.inc"
static long do_clone(struct regs *r, U64 fl, U64 sp, U64 ptid, U64 ctid, U64 tls)
{
    if (!(fl & 0x100)) {                              /* новый процесс (fork) — ещё нет */
        /* ЗАГЛУШКА только для Chrome: помощник отчётов о сбоях (crashpad) будто бы запустился и сразу закончился (wait4 ниже) */
        if (is_web(exe)) { klog("linux: chrome wants a new process - pretended, not started"); return 99; }
        return do_fork(r, fl, sp, ptid, ctid, tls);
    }
    if (!(fl & 0x10000) && !is_web(exe)) return do_fork(r, fl, sp, ptid, ctid, tls);   /* vfork, posix_spawn: память общая до exec */
    lockf(&thr_go); thr_proc = pof[task_current()];
    memcpy(thr0.regs, r, 15 * 8); thr0.regs[14] = 0;      /* RAX = 0 — "я поток" */
    thr0.rsp = sp; thr0.rip = r->eip + 2;
    thr_fs = fl & 0x80000 ? tls : lx_fs[task_current()];
    thr_ctid = fl & 0x200000 ? ctid : 0;
    int id = task_create_more("linux thread", thread_main);
    if (id < 0) { thr_go = 0; klog("linux: too many threads"); return -EAGAIN; }
    if ((fl & 0x100000) && uok(ptid, 4, 1)) *(u32 *)ptid = id + 100;
    if ((fl & 0x1000000) && uok(ctid, 4, 1)) *(u32 *)ctid = id + 100;
    while (thr_go) yield();
    return id + 100;
}
static void leave(int code)                         /* этот поток (или вся программа, если он главный) */
{
    prog_leave(code);
}
static void die_all(int code)
{
    if (!dying) { dying = 1; dcode = code; }
    int t = task_current();
    if (t != main_t) { for (int i = 0; i < TASK_ALL; i++) if (FW[i].on && pof[i] == pof[t]) { FW[i].on = 0; task_wake(i); } lx_stop(main_t); }
    leave(code);
}
static long futex(U64 a, int op, u32 val, U64 to, U64 a2, u32 v3)
{
    int c = op & 0x7F, t = task_current();
    if ((a & 3) || !uok(a, 4, 0)) return -EFAULT;
    if (c == 1 || c == 10) return futex_wake(a, val, c == 10 ? v3 : ~0u);
    if (c == 3 || c == 4) {                          /* requeue: будим сколько просят, остальных пересаживаем */
        if (c == 4 && *(volatile u32 *)a != v3) return -EAGAIN;
        int k = futex_wake(a, val, ~0u); U64 fl = irq_save(); for (int i = 0, m = (int)to; i < TASK_ALL && m > 0; i++) if (FW[i].on && FW[i].a == a && FW[i].m == cp()->mm) { FW[i].a = a2; m--; k++; } irq_restore(fl); return k;
    }
    if (c == 5) { u32 o = v3, cmp = o >> 24 & 15; int arg = (int)(o << 8) >> 20, ca = (int)(o << 20) >> 20; if (!uok(a2, 4, 1)) return -EFAULT; (void)*(volatile u32 *)a2;
        U64 fl = irq_save(); int old = *(volatile int *)a2; int nw = (o >> 28 & 7) == 0 ? arg : (o >> 28 & 7) == 1 ? old + arg : (o >> 28 & 7) == 2 ? old | arg : (o >> 28 & 7) == 3 ? old & ~arg : old ^ arg; *(volatile int *)a2 = nw; irq_restore(fl);
        int k = futex_wake(a, val, ~0u), y = cmp == 0 ? old == ca : cmp == 1 ? old != ca : cmp == 2 ? old < ca : cmp == 3 ? old <= ca : cmp == 4 ? old > ca : old >= ca; return y ? k + futex_wake(a2, (int)to, ~0u) : k; }
    if (c != 0 && c != 9) return -ENOSYS;
    U64 end = 0;
    if (to) { if (!uok(to, 16, 0)) return -EFAULT; U64 *ts = (U64 *)to; if (ts[1] >= 1000000000UL || ts[0] > 4000000000UL) return -EINVAL; end = ts[0] * 1000000000UL + ts[1]; if (c == 0) end += mono_ns(); else if (op & 256) { U64 u = (U64)clock_utc_now() * 1000000000UL; end = end > u ? end - u + mono_ns() : 1; } }
    (void)*(volatile u32 *)a;                       /* страница точно здесь */
    U64 fl = irq_save();
    if (*(volatile u32 *)a != val) { irq_restore(fl); return -EAGAIN; }
    FW[t].a = a; FW[t].m = cp()->mm; FW[t].t = t; FW[t].bits = c == 9 ? v3 : ~0u; FW[t].on = 1;
    irq_restore(fl);
    while (FW[t].on) {
        if (dying) { FW[t].on = 0; return -4; }
        U64 n = mono_ns();
        if (end && n >= end) { fl = irq_save(); int w = FW[t].on; FW[t].on = 0; irq_restore(fl); return w ? -ETIMEDOUT : 0; }
        U64 ms = end ? (end - n) / 1000000 + 1 : 100; if (ms > 100) ms = 100;
        fl = irq_save(); if (FW[t].on) task_nap(timer_ticks() + (u32)ms * TIMER_HZ / 1000 + 1); irq_restore(fl);
    }
    return 0;
}

static long lstat_path(U64 p, U64 buf)
{
    char q[FS_PATH_MAX], t[512]; long j = ustr(p, t, sizeof(t)); if (j < 0) return j;
    if ((!strncmp(t, "/proc/", 6) || !strncmp(t, "/sys/", 5) || !strncmp(t, "/etc/", 5)) && !in_root(t, q)) { int f = synth(t); return f ? wstat(buf, 1, files[f].size, f) : -ENOENT; }
    if (!strncmp(t, "/dev/", 5)) return !strcmp(t, "/dev/null") || !strcmp(t, "/dev/urandom") ? wstat(buf, 3, 0, 5) : !strcmp(t, "/dev/shm") ? wstat(buf, 2, 0, 6) : -ENOENT;
    j = lpath(p, q, 0); if (j) return j;
    u32 sz = 0; int k = pstat(q, &sz), m = under(q, "/tmp") ? mfind(q) : 0;
    return k == 1 || k == 2 ? wstat(buf, m && k == 2 ? 4 : k, sz, m && k == 1 ? (u32)m : inum(q)) : -ENOENT;
}
/* /proc/self/maps: карта памяти программы */
static int maps_file(void)
{
    int f = file_new(2, "maps", 0); U64 at = 0; char b[FS_PATH_MAX + 90]; if (!f) return 0; files[f].path[0] = 0;
    for (int i = 0; i < nv; i++) {
        struct vma v = V[i];
        ksprintf(b, "%x%08x-%x%08x %c%c%c%c %08x 00:01 %u %s\n", (u32)(v.s >> 32), (u32)v.s, (u32)(v.e >> 32), (u32)v.e, v.prot & 1 ? 'r' : '-', v.prot & 2 ? 'w' : '-', v.prot & 4 ? 'x' : '-', v.shared ? 's' : 'p', (u32)v.off, v.fid, v.fid ? files[v.fid].path : v.e == 0x7FFFFFFDE000UL ? "[stack]" : "");
        long n = file_io(f, at, (u8 *)b, strlen(b), 1); if (n > 0) at += n;
    }
    return f;
}
static long sock_1(int wr, U64 fd, U64 b, U64 len, U64 fl)     /* одно место вместо списка */
{
    struct lfd *f = G(fd); int z = 0, nw = (f->fl & 0x800) || (fl & 0x40);
    if (len && !uok(b, len, !wr)) return -EFAULT;
    iov1[task_current()][0] = b; iov1[task_current()][1] = len;
    return wr ? sock_send(f, (U64)iov1[task_current()], -1, 0, 0, nw) : sock_recv(f, (U64)iov1[task_current()], -1, 0, &z, 0, nw, fl & 2);
}
static void last_calls(void);
static long sysc(struct regs *r, U64 nr, U64 a, U64 b, U64 c, U64 d, U64 e, U64 g)
{
    switch (nr) {
    case 0: case 1: if (G(a) && G(a)->kind == F_SOCK) return sock_1(nr, a, b, c, 0); return nr ? lwrite(a, b, c, -1) : lread(a, b, c, -1);
    case 17: return (long)d < 0 ? -EINVAL : lread(a, b, c, d);
    case 18: return (long)d < 0 ? -EINVAL : lwrite(a, b, c, d);
    case 19: case 20: {
        if (G(a) && G(a)->kind == F_INET) return inet_iov(G(a), b, (int)c, nr == 20, G(a)->fl & 0x800, 0, 0, 0, 0);
        if (G(a) && G(a)->kind == F_SOCK) { int z = 0; return nr == 20 ? sock_send(G(a), b, (int)c, 0, 0, G(a)->fl & 0x800) : sock_recv(G(a), b, (int)c, 0, &z, 0, G(a)->fl & 0x800, 0); }
        if (c > 1024 || !uok(b, c * 16, 0)) return -EFAULT;
        long sum = 0;
        for (U64 i = 0; i < c; i++) { U64 *v = (U64 *)(b + i * 16); if (!v[1]) continue; long k = nr == 20 ? lwrite(a, v[0], v[1], -1) : lread(a, v[0], v[1], -1); if (k < 0) return sum ? sum : k; sum += k; if ((U64)k < v[1]) break; }
        return sum; }
    case 2: return lopen(a, b);
    case 257: { char t[2]; if ((int)a != -100 && ustr(b, t, 2) != -36) return -EINVAL; return lopen(b, c); }
    case 3: if (!G(a)) return -EBADF; fd_close(a); return 0;
    case 436: if (c & 4) { for (U64 i = (u32)a; i < NFD && i <= (u32)b; i++) fds[i].cx = 1; return 0; } for (U64 i = (u32)a; i < NFD && i <= (u32)b; i++) if (fds[i].kind) fd_close(i); return 0;
    case 4: case 6: return lstat_path(a, b);
    case 262: if ((d & 0x1000) && uok(b, 1, 0) && !*(char *)b) return sysc(r, 5, a, c, 0, 0, 0, 0); return lstat_path(b, c);
    case 5: { struct lfd *f = G(a); if (!f) return -EBADF; return wstat(b, f->kind == F_DIR ? 2 : f->kind == F_FILE ? 1 : 3, f->kind == F_FILE ? files[f->fid].size : 0, f->fid ? files[f->fid].kind == 2 ? f->fid : inum(files[f->fid].path) : 7); }
    case 21: case 269: case 439: { char q[FS_PATH_MAX], t[512]; U64 p = nr == 21 ? a : b; u32 z; long j = ustr(p, t, sizeof(t)); if (j < 0) return j; if (synth(t)) return 0; j = lpath(p, q, (nr == 21 ? b : c) & 2); return j ? j : pstat(q, &z) > 0 ? 0 : -ENOENT; }
    case 8: { struct lfd *f = G(a); if (!f) return -EBADF; if (f->kind != F_FILE && f->kind != F_DIR) return -ESPIPE; long p = c == 0 ? (long)b : c == 1 ? (long)(FP(f) + b) : c == 2 ? (long)(files[f->fid].size + b) : -1; if (p < 0) return -EINVAL; FP(f) = p; return p; }
    case 9: {
        struct lfd *f = 0;
        if (!(d & 0x20)) { f = G(e); if (!f) return -EBADF; if (f->kind != F_FILE) return -19; if (g & (PG - 1)) return -EINVAL; if ((d & 15) == 1 && (c & 2) && !f->wr) return -EACCES; if ((d & 15) != 2 && (c & 2) && files[f->fid].seal & 24) return -1; }
        if ((d & 0x20) && (d & 15) != 2) {           /* общая с потомками память: страницы держит безымянный файл */
            int q = file_new(2, "", (b + PG - 1) & ~(PG - 1)); if (!q) return -ENOMEM;
            return vmap(a, b, c & 7, 1, q, 0, d & 0x100000 ? 2 : d & 0x10 ? 1 : 0); }
        return vmap(a, b, c & 7, (d & 15) != 2 && f && files[f->fid].kind == 2, f ? f->fid : 0, f ? g : 0, d & 0x100000 ? 2 : d & 0x10 ? 1 : 0); }
    case 10: return vprot(a, b, c & 7);
    case 11: { U64 n = (b + PG - 1) & ~(PG - 1); if ((a & (PG - 1)) || a < ULO || !n || n > UHI - a) return -EINVAL; U64 fl = irq_save(); int k = unmap(a, a + n); irq_restore(fl); return k ? 0 : -ENOMEM; }
    case 12: if (a >= brk0 && a < brk0 + 0x100000000UL) {
            U64 o = (brk1 + PG - 1) & ~(PG - 1), n = (a + PG - 1) & ~(PG - 1);
            if (n > o) { if (vmap(o, n - o, 3, 0, 0, 0, 2) < 0) return brk1; } else if (n < o) { U64 fl = irq_save(); unmap(n, o); irq_restore(fl); }
            brk1 = a; } return brk1;
    case 25: {                                                              /* mremap */
        U64 o = (b + PG - 1) & ~(PG - 1), n = (c + PG - 1) & ~(PG - 1);
        if ((a & (PG - 1)) || !o || !n || !uok(a, o, 0)) return -EFAULT;
        if (n <= o) { if (n < o) { U64 fl = irq_save(); unmap(a + n, a + o); irq_restore(fl); } return a; }
        U64 fl = irq_save(); int i = vfind(a); struct vma v = V[i]; int free_ = i + 1 >= nv || V[i + 1].s >= a + n;
        if (V[i].e == a + o && free_ && !v.fid) { V[i].e = a + n; irq_restore(fl); return a; }
        irq_restore(fl);
        if (!(d & 1) || v.e < a + o || v.fid) return -ENOMEM;
        long q = vmap(0, n, v.prot, v.shared, 0, 0, 0); if (q < 0) return q;
        fl = irq_save();
        for (U64 k = 0; k < o; k += PG) { U64 *x = pte(a + k, 0); if (x && *x) { U64 *y = pte(q + k, 1); if (y) { *y = *x; *x = 0; inv(a + k); } } }
        unmap(a, a + o); irq_restore(fl); return q; }
    case 28: if (c == 4 && !(a & (PG - 1)) && a >= ULO && b <= UHI - a) { U64 fl = irq_save(); for (U64 x = a, z = a + ((b + PG - 1) & ~(PG - 1)); x < z; ) { int i = vfind(x); if (i >= nv || V[i].s >= z) break; U64 s = V[i].s > x ? V[i].s : x, q = V[i].e < z ? V[i].e : z; if (!V[i].shared) walk(s, q, 0, 0); x = q; } irq_restore(fl); } return 0;
    case 27: return -ENOMEM;
    case 24: yield(); return 0;
    case 56: return do_clone(r, a, b, c, d, e);
    case 435: { if (b < 64 || !uok(a, b, 0)) return -EFAULT; U64 q[8]; memcpy(q, (void *)a, 64); return do_clone(r, q[0], q[5] + q[6], q[3], q[2], q[7]); }
    case 60: if (is_thr[task_current()]) leave(a & 255); die_all(a & 255); return 0;
    case 231: die_all(a & 255); return 0;
    case 202: return futex(a, (int)b, (u32)c, d, e, (u32)g);
    case 158: if (a == 0x1002) { if (b >= 0x800000000000UL) return -1; set_fs(b); return 0; } if (a == 0x1003 && uok(b, 8, 1)) { *(U64 *)b = lx_fs[task_current()]; return 0; } return -EINVAL;
    case 218: clear_tid[task_current()] = a; return tid_of(task_current());
    case 34: while (nap(0)) ; return -4;            /* pause: до сигнала */
    case 57: return do_clone(r, 17, 0, 0, 0, 0);
    case 58: return do_clone(r, 0x4111, 0, 0, 0, 0);
    case 59: return do_exec(r, a, b, c);
    case 247: return do_wait(a == 1 ? (int)b : -1, 0, c, d);
    case 109: case 112: return 0; case 111: case 121: case 124: return PR[0].pid;
    case 130: nap(mono_ns() + 50000000UL); return -4;
    case 39: return cp()->pid; case 186: return tid_of(task_current()); case 110: return cp()->ppid ? cp()->ppid : 1;
    case 102: case 104: case 107: case 108: return 1000;
    case 118: case 120: for (int i = 0; i < 3; i++) { U64 p = i == 0 ? a : i == 1 ? b : c; if (!uok(p, 4, 1)) return -EFAULT; *(u32 *)p = 1000; } return 0;
    case 13: if (c && uok(c, 32, 1)) memset((void *)c, 0, 32); return 0;    /* сигналов ещё нет: принимаем и забываем */
    case 14: if (c && uok(c, 8, 1)) *(U64 *)c = 0; return 0;
    case 131: if (b && uok(b, 24, 1)) { ((U64 *)b)[0] = 0; ((U64 *)b)[1] = 2; ((U64 *)b)[2] = 0; } return 0;
    case 273: case 157: case 95: case 74: case 75: case 141: case 144: case 203: case 251: case 324: case 325: return 0;
    case 145: return 0; case 140: return 20; case 252: return 0;
    case 143: if (uok(b, 4, 1)) *(u32 *)b = 0; return 0;
    case 146: case 147: return 0;
    case 204: if (b < 8 || !uok(c, 8, 1)) return -EINVAL; *(U64 *)c = 1; return 8;
    case 63: { if (!uok(a, 390, 1)) return -EFAULT; static const char *const v[6] = { "Linux", "runix", "6.1.0", "Runix " RUNIX_VERSION, "x86_64", "" }; memset((void *)a, 0, 390); for (int i = 0; i < 6; i++) memcpy((char *)a + i * 65, v[i], strlen(v[i])); return 0; }
    case 97: case 302: { U64 p = nr == 97 ? b : d; int w = nr == 97 ? (int)a : (int)b; if (!p) return 0; if (!uok(p, 16, 1)) return -EFAULT; U64 q = w == 3 ? 8UL << 20 : w == 7 ? NFD : ~0UL; ((U64 *)p)[0] = ((U64 *)p)[1] = q; return 0; }
    case 98: if (uok(b, 144, 1)) memset((void *)b, 0, 144); return 0;
    case 99: { if (!uok(a, 112, 1)) return -EFAULT; U64 *s = (U64 *)a; memset(s, 0, 112); s[0] = timer_ticks() / TIMER_HZ; s[4] = pool_hi - pool_lo; s[5] = pool_hi - pool_at + (U64)pool_nfree * PG; *(u16 *)(a + 80) = 1; *(u32 *)(a + 104) = 1; return 0; }
    case 89: case 267: { U64 p = nr == 89 ? a : b, o = nr == 89 ? b : c, m = nr == 89 ? c : d; char t[512]; long j = ustr(p, t, sizeof(t)); if (j < 0) return j; { char z[FS_PATH_MAX]; int i; if (under(t, "/tmp") && !lpath(p, z, 0) && (i = mfind(z)) && files[i].dirty == 2) { U64 l = files[i].size; if (l > m) l = m; if (!uok(o, l, 1)) return -EFAULT; return file_io(i, 0, (u8 *)o, l, 0); } u32 y; if (t[0] == '/' && strncmp(t, "/proc", 5) && !lpath(p, z, 0) && !pstat(z, &y)) return -ENOENT; }
        if (strcmp(t, "/proc/self/exe")) return !strncmp(t, "/proc", 5) ? -ENOENT : -EINVAL; U64 l = strlen(exe); if (l > m) l = m; if (!uok(o, l, 1)) return -EFAULT; memcpy((void *)o, exe, l); return l; }
    case 79: { const char *w = cp()->cwd; U64 l = strlen(w) + 1; if (l > b) return -34; if (!uok(a, l, 1)) return -EFAULT; memcpy((void *)a, w, l); return l; }
    case 16: { struct lfd *f = G(a); if (!f) return -EBADF; if (b == 0x5421 && uok(c, 4, 0)) { f->fl = *(u32 *)c ? f->fl | 0x800 : f->fl & ~0x800u; return 0; } if (b == 0x541B && f->kind == F_INET && uok(c, 4, 1)) { struct ob *o = &O[f->obj]; *(u32 *)c = o->udp ? o->wr - o->rd : o->x >= 0 ? tcp_x_avail(o->x) : 0; return 0; } if (b == 0x541B && f->kind == F_SOCK && uok(c, 4, 1)) { *(volatile u32 *)c = 0; *(u32 *)c = sock_avail(&O[f->obj]); return 0; } if (f->kind != F_TTY) return -ENOTTY; { long k = tty_ioctl((u32)b, c); if (k != -ENOSYS) return k; } if (b == 0x5413 && uok(c, 8, 1)) { u16 *w = (u16 *)c; w[0] = 25; w[1] = 80; w[2] = w[3] = 0; return 0; } return -ENOTTY; }
    case 72: { struct lfd *f = G(a); if (!f) return -EBADF; if (b == 0 || b == 1030) { int i = (int)(c = (u32)c); i = c >= NFD ? -EMFILE : newfd_from(i); if (i < 0) return i; fds[i] = *f; fds[i].cx = b == 1030; ob_ref(f, 1); return i; } if (b == 1) return f->cx; if (b == 2) { f->cx = c & 1; return 0; } if (b == 3) return f->fl & ~0x80000u; if (b == 4) { f->fl = (f->fl & 3) | (c & ~3UL); return 0; } if (b == 1033 || b == 1034) { if (f->kind != F_FILE || files[f->fid].kind != 2) return -EINVAL; if (b == 1034) return files[f->fid].seal; if (files[f->fid].seal & 1) return -1; files[f->fid].seal |= c & 31; return 0; } return b == 6 || b == 7 ? 0 : -EINVAL; }
    case 32: { struct lfd *f = G(a); int i = newfd(); if (!f) return -EBADF; if (i >= 0) { fds[i] = *f; fds[i].cx = 0; ob_ref(f, 1); } return i; }
    case 33: case 292: { struct lfd *f = G(a); a = (u32)a; b = (u32)b; if (!f || b >= NFD) return -EBADF; if (a != b) { if (fds[b].kind) fd_close(b); struct lfd x = *f; x.cx = nr == 292 && (c & 0x80000); fds[b] = x; ob_ref(&x, 1); } return b; }
    case 77: { struct lfd *f = G(a); if (!f || f->kind != F_FILE || !f->wr) return -EINVAL; if ((b < files[f->fid].size && files[f->fid].seal & 2) || (b > files[f->fid].size && files[f->fid].seal & 4)) return -1; files[f->fid].size = b; files[f->fid].dirty = 1; return 0; }
    case 285: { struct lfd *f = G(a); if (!f || f->kind != F_FILE || !f->wr) return -EINVAL; if (c + d > files[f->fid].size) files[f->fid].size = c + d; return 0; }
    case 319: { if ((u32)b & ~0x1Fu) return -EINVAL;            /* неизвестные флаги — отказ: программы так проверяют, что умеет ядро */
        int i = newfd(); if (i < 0) return i; int f = file_new(2, "memfd", 0); if (!f) { fds[i].kind = 0; return -EMFILE; } fds[i].obj = pos_new(); fds[i].kind = F_FILE; fds[i].fid = f; fds[i].wr = 1; fds[i].fl = 2; return i; }
    case 290: case 284: case 283: case 291: case 213: {
        if ((nr == 290 && (u32)b & ~0x80801u) || (nr == 283 && (u32)b & ~0x80800u) || (nr == 291 && (u32)a & ~0x80000u)) return -EINVAL;
        int k = nr == 283 ? F_TIMER : nr == 291 || nr == 213 ? F_EPOLL : F_EVENT, i = newfd(); if (i < 0) return i;
        int o = ob_new(k); if (!o) { fds[i].kind = 0; return -EMFILE; }
        U64 q = nr == 290 || nr == 283 ? b : 0;
        fds[i].kind = k; fds[i].obj = o; fds[i].fl = (q & 0x800) | 2; O[o].r = 1;
        if (k == F_EVENT) { O[o].ev = (u32)a; fds[i].pos = q & 1; }
        if (k == F_TIMER) fds[i].pos = 0, fds[i].wr = a == 0;                 /* CLOCK_REALTIME */
        return i; }
    case 286: { struct lfd *f = G(a); if (!f || f->kind != F_TIMER) return -EINVAL; if (!uok(c, 32, 0)) return -EFAULT; U64 q[4]; memcpy(q, (void *)c, 32); struct ob *o = &O[f->obj];
        if (q[1] >= 1000000000UL || q[3] >= 1000000000UL || q[0] > 4000000000UL || q[2] > 4000000000UL) return -EINVAL;
        U64 at = q[2] * 1000000000UL + q[3], n = mono_ns(); o->ev = 0; o->every = q[0] * 1000000000UL + q[1];
        if (at && !(b & 1)) at += n; else if (at && f->wr) { U64 u = (U64)clock_utc_now() * 1000000000UL; at = at > u ? at - u + n : n; }
        o->at = at; o->gen++; poke(); return 0; }
    case 287: { struct lfd *f = G(a); if (!f || f->kind != F_TIMER) return -EINVAL; if (!uok(b, 32, 1)) return -EFAULT; U64 q[4] = { O[f->obj].every / 1000000000UL, O[f->obj].every % 1000000000UL, 0, 0 }, n = mono_ns(); if (O[f->obj].at > n) { q[2] = (O[f->obj].at - n) / 1000000000UL; q[3] = (O[f->obj].at - n) % 1000000000UL; } memcpy((void *)b, q, 32); return 0; }
    case 22: case 293: case 53: {
        if ((nr == 293 && (u32)b & ~0x84880u) || (nr == 53 && (u32)b & ~0x8080Fu)) return -EINVAL;
        U64 out_ = nr == 53 ? d : a, q = nr == 53 ? b : nr == 293 ? b : 0; if (!uok(out_, 8, 1)) return -EFAULT;
        if (nr == 53 && a != 1) return -97;
        int x = newfd(); if (x < 0) return x; fds[x].kind = F_NULL; int y = newfd(); if (y < 0) { fds[x].kind = 0; return y; }
        int o = ob_new(nr == 53 ? F_SOCK : F_PIPE), o2 = o; if (o && nr == 53) { o2 = ob_new(F_SOCK); if (!o2) O[o].kind = 0; }
        if (!o || !o2) { fds[x].kind = fds[y].kind = 0; return -EMFILE; }
        fds[x].kind = fds[y].kind = nr == 53 ? F_SOCK : F_PIPE; fds[x].obj = o; fds[y].obj = o2; fds[x].fl = q & 0x800; fds[y].fl = (q & 0x800) | 1; fds[y].wr = 1;
        if (nr == 53) { O[o].peer = o2; O[o2].peer = o; O[o].r = O[o2].r = 1; fds[x].pos = fds[y].pos = (q & 15) != 1; fds[x].fl |= 2; fds[y].fl = fds[x].fl; fds[x].wr = 1; } else O[o].r = O[o].w = 1;
        ((int *)out_)[0] = x; ((int *)out_)[1] = y; return 0; }
    case 44: case 45: if (G(a) && G(a)->kind == F_INET) {
            u32 ip = 0; u16 port = 0; int nw = (G(a)->fl & 0x800) || (d & 0x40); if (c && !uok(b, c, nr == 45)) return -EFAULT;
            if (nr == 44) { long j = sa_get(e, (u32)g, &ip, &port); return j ? j : inet_send(G(a), (u8 *)b, c, nw, ip, port); }
            long k = inet_recv(G(a), (u8 *)b, c, nw, d & 2, &ip, &port, 0); if (k >= 0 && e) { long j = sa_put(e, g, ip, port); if (j) return j; } return k; }
        if (!G(a) || G(a)->kind != F_SOCK) return -88; return sock_1(nr == 44, a, b, c, d);
    case 46: case 47: {
        struct lfd *f = G(a), ps[16]; int np = 0; if (f && f->kind == F_INET) return inet_msg(f, b, nr == 46, (f->fl & 0x800) || (c & 0x40), (int)c); if (!f || f->kind != F_SOCK) return -88; if (!uok(b, 56, 1)) return -EFAULT;
        U64 m[7]; memcpy(m, (void *)b, 56); int nw = (f->fl & 0x800) || (c & 0x40);
        if (nr == 46) {
            if (m[4] && m[5] >= 16) { if (!uok(m[4], m[5], 0)) return -EFAULT; U64 cl = *(U64 *)m[4]; if (cl >= 16 && cl <= m[5] && *(U64 *)(m[4] + 8) == 0x100000001UL) for (U64 i = 0; i < (cl - 16) / 4 && np < 16; i++) { struct lfd *x = G(((u32 *)(m[4] + 16))[i]); if (!x) return -EBADF; ps[np++] = *x; } }
            return sock_send(f, m[2], (int)m[3], ps, np, nw);
        }
        int mx = m[4] && m[5] >= 20 ? (int)((m[5] - 16) / 4) : 0; if (mx > 16) mx = 16; if (mx && !uok(m[4], 16 + mx * 4, 1)) return -EFAULT;
        long k = sock_recv(f, m[2], (int)m[3], ps, &np, mx, nw, c & 2); if (k < 0) return k;
        ((U64 *)b)[5] = 0; ((u32 *)b)[12] = 0; ((u32 *)b)[2] = 0;
        if (np) { for (int i = 0; i < np; i++) { int n = newfd(); if (n >= 0) fds[n] = ps[i]; else ob_ref(&ps[i], -1); ((int *)(m[4] + 16))[i] = n; } ((U64 *)m[4])[0] = 16 + np * 4; ((U64 *)m[4])[1] = 0x100000001UL; ((U64 *)b)[5] = (16 + np * 4 + 7) & ~7; }
        return k; }
    case 49: case 51: case 52: if (G(a) && G(a)->kind == F_INET) {
            struct ob *o = &O[G(a)->obj]; u32 ip; u16 port;
            if (nr == 49) { long e = sa_get(b, (u32)c, &ip, &port); if (e) return e; if (!port) port = (u16)(41000 + rnd16() % 20000); if (o->udp) for (int i = 1; i < NOB; i++) if (O[i].kind == F_INET && O[i].udp && &O[i] != o && O[i].lport == port) return -98; o->lport = port; return 0; }
            if (nr == 52) return o->port ? sa_put(b, c, o->ip, o->port) : -107;
            return sa_put(b, c, net_my_ip(), !o->udp && o->x >= 0 ? tcp_x_port(o->x) : o->lport);
        }
        if (nr == 52) return -107;
        if (nr == 51) { if (!G(a) || G(a)->kind != F_SOCK) return -88; if (!uok(c, 4, 1) || !uok(b, 2, 1)) return -EFAULT; *(u16 *)b = 1; *(u32 *)c = 2; return 0; }
        return G(a) && G(a)->kind == F_SOCK ? 0 : -88;
    case 50: if (G(a) && G(a)->kind == F_INET) return -95;                  /* принимать гостей — ещё нет */
        return G(a) && G(a)->kind == F_SOCK ? 0 : -88;
    case 42: if (G(a) && G(a)->kind == F_INET) return inet_connect(G(a), b, (u32)c);
        return G(a) ? -111 : -EBADF;
    case 43: case 288: return G(a) && G(a)->kind == F_SOCK ? -EAGAIN : -88;
    case 48: { struct lfd *f = G(a); if (f && f->kind == F_INET) { O[f->obj].shut = b != 0; return O[f->obj].x < 0 ? -107 : 0; } if (!f || f->kind != F_SOCK) return -88; int p = O[f->obj].peer; if (p) { O[p].peer = 0; O[p].gen++; O[f->obj].peer = 0; poke(); } return 0; }
    case 307: case 299: { struct lfd *f = G(a); if (!f || f->kind != F_INET) return -88; if (c > 64) c = 64; if (!uok(b, c * 64, 1)) return -EFAULT;
        U64 k = 0; for (; k < c; k++) { long j = inet_msg(f, b + k * 64, nr == 307, (f->fl & 0x800) || (d & 0x40) || (nr == 299 && k), (int)d); if (j < 0) return k ? (long)k : j; *(u32 *)(b + k * 64 + 56) = (u32)j; } return k; }
    case 54: return G(a) ? 0 : -EBADF;
    case 55: if (!G(a)) return -EBADF; if (!uok(e, 4, 1) || !uok(d, 4, 1)) return -EFAULT; if (b == 1 && c == 17) { if (*(u32 *)e < 12 || !uok(d, 12, 1)) return -EINVAL; ((u32 *)d)[0] = cp()->pid; ((u32 *)d)[1] = ((u32 *)d)[2] = 1000; return 0; } if (G(a)->kind == F_INET && b == 1 && (c == 3 || c == 4)) { struct ob *o = &O[G(a)->obj]; int v = c == 3 ? (o->udp ? 2 : 1) : 0; if (c == 4 && !o->udp && o->x >= 0) { int st = tcp_x_state(o->x); v = st == -1 ? 111 : st == -2 ? 110 : st == -3 ? 104 : 0; } *(u32 *)d = v; *(u32 *)e = 4; return 0; } *(u32 *)d = c == 3 ? 1 : c == 7 || c == 8 ? RING : 0; *(u32 *)e = 4; return 0;
    case 86: case 265: return -1;
    case 61: if ((int)a == 99 && is_web(exe)) { if (b) { if (!uok(b, 4, 1)) return -EFAULT; *(u32 *)b = 0; } return 99; }   /* заглушка из do_clone */
        return do_wait((int)a, b, 0, c | 4);
    case 41: if (a == 1) { int i = newfd(); if (i < 0) return i; int o = ob_new(F_SOCK); if (!o) { fds[i].kind = 0; return -EMFILE; } O[o].r = 1; O[o].ev = 1; fds[i].kind = F_SOCK; fds[i].obj = o; fds[i].fl = (b & 0x800) | 2; fds[i].wr = 1; fds[i].pos = (b & 15) != 1; return i; }   /* местный сокет: слушать можно, соединяться не с кем */
        if (a == 2 && ((b & 15) == 1 || (b & 15) == 2)) { int i = newfd(); if (i < 0) return i; int o = ob_new(F_INET); if (!o) { fds[i].kind = 0; return -EMFILE; } O[o].r = 1; O[o].x = -1; O[o].udp = (b & 15) == 2; fds[i].kind = F_INET; fds[i].obj = o; fds[i].fl = (b & 0x800) | 2; return i; }
        return -97;                                                     /* IPv6, netlink — нет */
    case 233: {
        struct lfd *f = G(a), *x = G(c); if (!f || f->kind != F_EPOLL || !x) return -EBADF; struct epe *p = O[f->obj].ep; int k = -1, fr = -1;
        for (int i = 0; i < NEP; i++) { if (p[i].on && p[i].fd == (int)c) k = i; if (!p[i].on && fr < 0) fr = i; }
        if (b == 2) { if (k < 0) return -ENOENT; p[k].on = 0; return 0; }
        if (!uok(d, 12, 0)) return -EFAULT; if (x->kind == F_FILE || x->kind == F_DIR) return -1;
        if (b == 1) { if (k >= 0) return -EEXIST; k = fr; if (k < 0) return -28; } else if (k < 0) return -ENOENT;
        p[k].fd = (int)c; p[k].ev = *(u32 *)d; memcpy(&p[k].data, (void *)(d + 4), 8); p[k].seen = O[x->obj].gen - 1; p[k].on = 1; poke(); return 0; }
    case 232: case 281: case 441: {
        struct lfd *f = G(a); if (!f || f->kind != F_EPOLL) return -EBADF; if (c > 128) c = 128; if (!c || !uok(b, c * 12, 1)) return -EFAULT;
        struct epe *p = O[f->obj].ep; U64 end = 0; int now = 0;
        if (nr == 441) { if (d) { if (!uok(d, 16, 0)) return -EFAULT; U64 q = ((U64 *)d)[0] * 1000000000UL + ((U64 *)d)[1]; if (!q) now = 1; end = mono_ns() + q; } } else if ((int)d == 0) now = 1; else if ((int)d > 0) end = mono_ns() + (U64)(u32)d * 1000000UL;
        for (;;) {
            U64 n = 0;
            for (int i = 0; i < NEP && n < c; i++) if (p[i].on) {
                struct lfd *x = &fds[p[i].fd]; if (!x->kind) { p[i].on = 0; continue; }
                u32 m = ready(x) & (p[i].ev | 24); if (!m) continue;
                if (p[i].ev & 0x80000000u) { u32 g_ = O[x->obj].gen; if (g_ == p[i].seen) continue; p[i].seen = g_; }
                *(u32 *)(b + n * 12) = m; memcpy((void *)(b + n * 12 + 4), &p[i].data, 8); n++;
                if (p[i].ev & 0x40000000u) p[i].ev = 0;
            }
            if (n || now) return n;
            U64 w = end; for (int i = 0; i < NEP; i++) if (p[i].on && fds[p[i].fd].kind == F_TIMER) { U64 at = O[fds[p[i].fd].obj].at; if (at && (!w || at < w)) w = at; }
            nap(w); if (dying) return -4; if (end && mono_ns() >= end) now = 1;
        } }
    case 7: case 271: {
        if (b > NFD || (b && !uok(a, b * 8, 1))) return -EFAULT; U64 end = 0; int now = 0;
        if (nr == 271) { if (c) { if (!uok(c, 16, 0)) return -EFAULT; U64 q = ((U64 *)c)[0] * 1000000000UL + ((U64 *)c)[1]; if (!q) now = 1; end = mono_ns() + q; } } else if ((int)c == 0) now = 1; else if ((int)c > 0) end = mono_ns() + (U64)(u32)c * 1000000UL;
        for (;;) {
            int n = 0;
            for (U64 i = 0; i < b; i++) { int fd = *(int *)(a + i * 8); u16 ev = *(u16 *)(a + i * 8 + 4), m = 0; if (fd >= 0) { struct lfd *x = G(fd); m = x ? ready(x) & (ev | 24) : 32; } *(u16 *)(a + i * 8 + 6) = m; if (m) n++; }
            if (n || now) return n;
            nap(end); if (dying) return -4; if (end && mono_ns() >= end) now = 1;
        } }
    case 217: {
        struct lfd *f = G(a); if (!f) return -EBADF; if (f->kind != F_DIR) return -ENOTDIR; if (!uok(b, c, 1)) return -EFAULT;
        lockf(&big_busy); struct fs_item *it = (struct fs_item *)(BIG(13) + 0x10000); int cnt = 0; const char *dp = files[f->fid].path;
        if (under(dp, "/tmp")) { for (int i = 1; i < NFILE && cnt < 600; i++) if (files[i].kind >= 2 && under(files[i].path, dp)) { const char *x = files[i].path + strlen(dp); if (*x != '/' || base_of(x) != x + 1 || !x[1]) continue; ksprintf_n(it[cnt].name, 48, "%s", x + 1); it[cnt++].is_dir = files[i].kind == 3; } }
        else cnt = fs_list(dp, it, 600); if (cnt < 0) { big_busy = 0; return -EIO; }
        U64 used = 0;
        for (; FP(f) < (U64)cnt + 2; FP(f)++) {
            const char *nm = FP(f) == 0 ? "." : FP(f) == 1 ? ".." : it[FP(f) - 2].name; int dir = FP(f) < 2 || it[FP(f) - 2].is_dir, rl = (19 + strlen(nm) + 8) & ~7;
            if (used + rl > c) break;
            u8 q[160]; memset(q, 0, sizeof(q)); *(U64 *)q = inum(nm); *(U64 *)(q + 8) = FP(f) + 1; *(u16 *)(q + 16) = rl; q[18] = dir ? 4 : 8; memcpy(q + 19, nm, strlen(nm)); memcpy((void *)(b + used), q, rl); used += rl;
        }
        big_busy = 0; return used || FP(f) >= (U64)cnt + 2 ? (long)used : -EINVAL; }
    case 228: case 96: case 201: case 229: {
        U64 ns = mono_ns(); int real = nr != 228 || a == 0 || a == 5;
        if (nr == 229) { if (b && uok(b, 16, 1)) { ((U64 *)b)[0] = 0; ((U64 *)b)[1] = 1; } return 0; }
        U64 s = real ? clock_utc_now() : ns / 1000000000UL, f = ns % 1000000000UL;
        if (nr == 201) { if (a && uok(a, 8, 1)) *(U64 *)a = s; return s; }
        U64 t = nr == 228 ? b : a; if (!uok(t, 16, 1)) return -EFAULT;
        ((U64 *)t)[0] = s; ((U64 *)t)[1] = nr == 228 ? f : f / 1000; return 0; }
    case 35: case 230: { U64 t = nr == 35 ? a : c; if (!uok(t, 16, 0)) return -EFAULT; U64 s = ((U64 *)t)[0], n = ((U64 *)t)[1]; if (n >= 1000000000UL) return -EINVAL; U64 end = s * 1000000000UL + n, now = mono_ns(); if (nr == 35 || !(b & 1)) end += now; while (now < end && !dying) { U64 ms = (end - now) / 1000000 + 1; sleep_ms(ms > 100 ? 100 : ms); now = mono_ns(); } return 0; }
    case 318: { if (b > 65536) b = 65536; if (!uok(a, b, 1)) return -EFAULT; for (U64 i = 0; i < b; i += 256) { u8 q[256]; random_bytes(q, 256); memcpy((u8 *)a + i, q, b - i < 256 ? b - i : 256); } return b; }
    case 83: case 258: { char q[FS_PATH_MAX]; u32 z; long j = lpath(nr == 83 ? a : b, q, 1); if (j) return j; if (pstat(q, &z)) return -EEXIST; if (under(q, "/tmp")) return file_new(3, q, 0) ? 0 : -28; return fs_mkdir(q) ? 0 : -ENOENT; }
    case 87: case 84: case 263: { char q[FS_PATH_MAX]; long j = lpath(nr == 263 ? b : a, q, 1); if (j) return j; if (under(q, "/tmp")) { int i = mfind(q); if (!i) return -ENOENT; files[i].path[0] = 0; if (files[i].kind == 3) files[i].kind = 0; return 0; } if (!fs_remove(q)) return -ENOENT; forget_path(q); return 0; }
    case 90: case 91: case 268: case 92: case 93: case 260: return 0;       /* права и владелец: папки программы и так только её */
    case 85: return lopen(a, 0x241);
    case 88: case 266: { char q[FS_PATH_MAX], t[256]; long j = ustr(a, t, sizeof(t)); if (j < 0) return j; j = lpath(nr == 88 ? b : c, q, 1); if (j) return j; if (!under(q, "/tmp")) return -1; if (mfind(q)) return -EEXIST; int i = file_new(2, q, 0); if (!i) return -28; file_io(i, 0, (u8 *)t, strlen(t), 1); files[i].dirty = 2; return 0; }
    case 82: case 264: case 316: { char q[FS_PATH_MAX], w[FS_PATH_MAX]; long j = lpath(nr == 82 ? a : b, q, 1); if (j) return j; j = lpath(nr == 82 ? b : d, w, 1); if (j) return j; if (!under(q, "/tmp") || !under(w, "/tmp")) return -18; int i = mfind(q), o = mfind(w); if (!i) return -ENOENT; if (o && o != i) files[o].path[0] = 0; ksprintf(files[i].path, "%s", w); return 0; }
    case 80: { char q[FS_PATH_MAX]; long j = lpath(a, q, 0); u32 z; if (j) return j; if (pstat(q, &z) != 2) return -ENOENT; ksprintf(cp()->cwd, "%s", q); return 0; }
    case 81: { struct lfd *f = G(a); if (!f || f->kind != F_DIR) return -ENOTDIR; ksprintf(cp()->cwd, "%s", files[f->fid].path); return 0; }
    case 137: case 138: if (!uok(b, 120, 1)) return -EFAULT; memset((void *)b, 0, 120); ((U64 *)b)[0] = 0x4d44; ((U64 *)b)[1] = 4096; ((U64 *)b)[2] = 262144; ((U64 *)b)[3] = ((U64 *)b)[4] = 131072; ((U64 *)b)[8] = 120; return 0;
    case 62: { long k = do_kill((int)a, (int)b); if (k <= 0) return k; } /* себе — ниже */ __attribute__((fallthrough));
    case 200: case 234: if ((nr == 234 ? c : b) == 0) return 0; if (pof[task_current()]) { cp()->sig = (u8)(nr == 234 ? c : b); die_all(128 + cp()->sig); } last_calls(); kprintf("\nThe Linux program stopped itself (signal %d).\n", (int)(nr == 234 ? c : b)); die_all(128 + (int)(nr == 234 ? c : b)); return 0;
    case 188: case 189: case 190: case 191: case 192: case 193: case 194: case 195: case 196: return -95;   /* xattr: у файлов Runix их нет */
    case 332: case 334: return -ENOSYS;                                      /* statx, rseq: библиотека C обойдётся */
    }
    return -ENOSYS;
}

static void last_calls(void)
{
    int t = task_current(); char m[100];
    for (u32 i = 16384, k = 0; i && k < 26; i--) { struct lc *l = &last_c[(last_n + i - 1) % 16384]; if (l->t != t) continue; ksprintf(m, "linux:   before: call %u (%x, %x, %x) = %d", l->nr, l->a, l->b, l->c, l->v); klog(m); k++; }
}
/* где это: имя файла и место в нём */
static void where(U64 a, char *o)
{
    int i = vfind(a);
    if (a < ULO || i >= nv || V[i].s > a) { ksprintf(o, "%x%08x", (u32)(a >> 32), (u32)a); return; }
    if (V[i].fid) ksprintf(o, "%s+0x%x", base_of(files[V[i].fid].path), (u32)(V[i].off + a - V[i].s)); else ksprintf(o, "memory %x%08x", (u32)(a >> 32), (u32)a);
}
static u32 last_nr[TASK_ALL];

static int elf_map(const char *path, U64 at, U64 *entry, U64 *phdr, int *phn, U64 *end, U64 *bias, char *interp)
{
    u32 sz; if (pstat(path, &sz) != 1) return 0;
    int f = under(path, "/tmp") ? mfind(path) : file_new(1, path, sz); if (!f) return 0;
    u8 h[64]; if (file_io(f, 0, h, 64, 0) != 64 || memcmp(h, "\x7f" "ELF\x02", 5) || *(u16 *)(h + 18) != 62 || *(u16 *)(h + 16) != 3) return 0;
    U64 po = *(U64 *)(h + 32); int n = *(u16 *)(h + 56); u8 ph[56 * 20];
    if (n > 20 || *(u16 *)(h + 54) != 56 || po > sz || file_io(f, po, ph, n * 56, 0) != n * 56) return 0;
    U64 hi = 0;
    for (int i = 0; i < n; i++) { U64 *q = (U64 *)(ph + i * 56); if (*(u32 *)q == 1) { if (q[2] > 1UL << 40 || q[5] > 1UL << 40 || q[1] > sz || q[4] > sz - q[1] || q[4] > q[5] || ((q[1] ^ q[2]) & (PG - 1))) return 0; if (q[2] + q[5] > hi) hi = q[2] + q[5]; } }
    if (!hi) return 0;
    if (!at) { long q = vmap(0, hi, 0, 0, 0, 0, 0); if (q < 0) return 0; at = q; }
    *phdr = 0;
    for (int i = 0; i < n; i++) {
        U64 *q = (U64 *)(ph + i * 56); u32 ty = *(u32 *)q, fl = ((u32 *)q)[1];
        if (ty == 3 && interp) { if (q[4] >= FS_PATH_MAX || q[1] > sz) return 0; if (file_io(f, q[1], (u8 *)interp, q[4], 0) != (long)q[4]) return 0; interp[q[4]] = 0; }
        if (ty != 1) continue;
        int pr = (fl & 4 ? 1 : 0) | (fl & 2) | (fl & 1 ? 4 : 0);
        U64 s = (at + q[2]) & ~(PG - 1), fe = at + q[2] + q[4], me = at + q[2] + q[5], fz = (fe + PG - 1) & ~(PG - 1);
        if (q[4] && vmap(s, fz - s, pr, 0, f, q[1] & ~(PG - 1), 1) < 0) return 0;
        if (me > fz && vmap(q[4] ? fz : s, ((me + PG - 1) & ~(PG - 1)) - (q[4] ? fz : s), pr, 0, 0, 0, 1) < 0) return 0;
        if (fz > fe && q[4] && (pr & 2)) memset((void *)fe, 0, fz - fe);       /* до конца страницы: ld.so берёт этот хвост себе и ждёт там нули */
        if (po >= q[1] && po < q[1] + q[4]) *phdr = at + q[2] + po - q[1];
    }
    *entry = at + *(U64 *)(h + 24); *phn = n; *end = at + hi; *bias = at;
    return 1;
}
static U64 push_s(U64 *sp, const char *s) { int n = strlen(s) + 1; *sp -= n; memcpy((void *)*sp, s, n); return *sp; }
/* запуск. Память 4..8 МБ задачи уже включена (prog.c). Код выхода */
#include "lxwin.inc"

/* (4.6) фоновые службы браузера, которые в Runix не нужны: статистика, отчёты, синхронизация, опыты Google
   и «компоненты» — их Chrome качал заново при каждом запуске (больше 20 МБ).
   Brave «компоненты» нужны: через них приходят списки блокировки рекламы.
   Список опасных сайтов (Safe Browsing) остаётся: --disable-background-networking выключил бы и его */
#define LX_QUIET " --disable-sync --disable-breakpad --disable-domain-reliability --disable-default-apps --no-default-browser-check --no-pings --metrics-recording-only --disable-field-trial-config --disable-component-extensions-with-background-pages --disable-search-engine-choice-screen --variations-server-url=http://127.0.0.1:9/ --gcm-checkin-url=http://127.0.0.1:9/ --gcm-registration-url=http://127.0.0.1:9/"
static int lx_run(const char *path, const char *args)
{
    static char wargs[1400]; int want_win = 0;
    if ((has(args, "http://") || has(args, "https://") || has(args, "--net")) && !is_web(path) && cage_net_ask(task_current()) && !net_up()) net_init();   /* в команде назван сайт — спросить про интернет до запуска */
    int t = task_current(), code = 1, mb = (1024 + BOOT_MEM_KB) / 1024;
    if (mb < 480) { kprintf("This Linux program is big: it needs a computer with 512 MB of memory or more.\n"); return 1; }
    if (lx_busy() && cw_on && is_web(path)) { char u[300]; ksprintf_n(u, sizeof(u), "%s", args[0] ? args : "https://www.google.com/"); if (cw_op(7, (int *)u)) return 0; }   /* уже открыт — новая вкладка */
    if (is_web(path)) for (int i = 0; i < 500 && lx_busy() && cw_on; i++) sleep_ms(100);     /* прошлый браузер вот-вот выйдет */
    if (lx_busy()) { kprintf("Another big Linux program is running.\n"); return 1; }
    if (prog_big_busy() || web_mem_lent_get()) { kprintf("Memory is busy (big program or 720p video).\n"); return 1; }
    if (is_web(path) && !has(args, "--headless") && !has(args, "--version")) {   /* Chrome без --headless — в окне */
        if (!vga_is_graphics()) { kprintf("This browser needs the desktop: type  desk  and start it there.\n"); return 1; }
        char cp[FS_PATH_MAX], me[FS_PATH_MAX];
        if ((fs_setting_get(SET_CHROME) & 2) && fs_abs(path, me) && ((chrome_path(cp) && !strcmp(cp, me)) || (brave_path(cp) && !strcmp(cp, me)))) CAGE[t].net = 1;   /* поставлен через ruinst: интернет человек уже разрешил */
        if (cage_net_ask(t) && !net_up()) net_init();
        ksprintf_n(wargs, sizeof(wargs), "--headless --no-sandbox --single-process --no-zygote --disable-gpu --disable-quic --no-first-run --password-store=basic --autoplay-policy=no-user-gesture-required --disable-features=AudioServiceOutOfProcess,AudioServiceSandbox,Translate,OptimizationHints,OptimizationGuideModelDownloading,MediaRouter,DialMediaRouteProvider,InterestFeedContentSuggestions,PushMessaging,BackgroundFetch,LensOverlay,Glic" LX_QUIET "%s --remote-debugging-pipe --window-size=900,560 --user-data-dir=/tmp/c %s", strcmp(base_of(path), "brave") ? " --disable-component-update" : "", args[0] ? args : "https://www.google.com/");
        cw_app = cw_app_of(args); args = wargs; want_win = 1;
    }
    cw_on = 0; cw_die = 0; prof_ok = 0; memset(given, 0, sizeof(given));
    lx_big = 1; web_mem_lend(1); js2_live = 0;
    pool_lo = pool_at = 0xA400000 + (DEEP_OK ? (DEEP_MB + wifi_mb()) << 20 : 0); pool_hi = (u32)(mb > 3000 ? 3000 : mb & ~3) * 1048576u - 36 * 1048576u; pool_free = pool_nfree = 0;
    stage = pool_big(0x20000); frc = pool_big(pool_hi >> 12); files = pool_big(NFILE * sizeof(*files)); PR = pool_big(NPROC * sizeof(*PR)); gc_used = pool_big(NFILE); memset(MMS, 0, sizeof(MMS)); memset(pof, 0, sizeof(pof)); memset((void *)in_sys, 0, sizeof(in_sys)); PR[0].mm = &MMS[0]; MMS[0].refs = 1; PR[0].st = 1; next_pid = 1000; xb = 0; xb_busy = big_busy = 0; POS = pool_big(NPOS * sizeof(*POS)); tty_start(); fds = pool_big(NFD * sizeof(*fds)); O = pool_big(NOB * sizeof(*O)); last_c = pool_big(16384 * sizeof(*last_c)); last_n = 0; V = pool_big(NVMA * sizeof(*V)); heads = pool_big(HASHN * 4);
    maxce = (pool_hi - pool_lo) / 4096; ces = pool_big(maxce * sizeof(*ces)); nce = 0; nv = 0; io_busy = 0; out_busy = 0; io_kb = 0;
    memset(FW, 0, sizeof(FW)); memset(is_thr, 0, sizeof(is_thr)); memset(clear_tid, 0, sizeof(clear_tid)); memset(told_nr, 0, sizeof(told_nr)); memset(ncall, 0, sizeof(ncall));
    { u32 z; trace = fs_stat("/linux.trace", &z) == 1; }     /* есть такой файл — все вызовы в журнал */
    { u8 *q_ = pool_big(task_more_size(TASK_ALL - 32)); if (!q_) goto out_; task_more(q_, TASK_ALL - 32); }
    dying = 0; badmem = 0; inet_n = 0; net_ok = 0; main_t = t; PR[0].pid = t + 100; ksprintf(PR[0].cwd, "%s", fs_cwd()); thr_go = 0; cnt_sys = 0;
    { U64 fl = irq_save(); u32 f = frame(); irq_restore(fl); if (!f) goto out_; memset((void *)(U64)f, 0, PG); P4 = (U64 *)(U64)f; MMS[0].own = 1; }
    tick0 = timer_ticks(); while (timer_ticks() == tick0) ; tick0 = timer_ticks(); U64 t0 = rdtsc(); while (timer_ticks() - tick0 < 5) ; tsc_khz = (rdtsc() - t0) / 50; tsc0 = t0; if (!tsc_khz) tsc_khz = 1;
    fs_abs(path, exe); ksprintf(root_exe, "%s", exe); ksprintf(exedir, "%s", exe); *(char *)(base_of(exedir) > exedir ? base_of(exedir) - 1 : exedir) = 0;
    { u32 z; char q_[FS_PATH_MAX + 8]; ksprintf(q_, "%s/root", exedir); has_root = fs_stat(q_, &z) == 2; }
    lx_on[t] = 2;                                   /* с этого места ошибки страниц — наши */
    U64 entry, phdr, end, bias, ie, ip, iend, ibias; int phn, ipn; ldname[0] = 0;
    u32 rn; random_bytes((u8 *)&rn, 4);
    if (!elf_map(exe, 0x555500000000UL + ((U64)(rn & 0xFFFFF) << 12), &entry, &phdr, &phn, &end, &bias, ldname)) { kprintf("Can not load this Linux program.\n"); goto done; }
    brk0 = brk1 = (end + 0x1000000 + PG - 1) & ~(PG - 1);
    ibias = 0; ie = entry;
    if (ldname[0]) {
        char l[FS_PATH_MAX]; ksprintf_n(l, FS_PATH_MAX, "%s/lib/%s", exedir, base_of(ldname));
        if (!elf_map(l, 0, &ie, &ip, &ipn, &iend, &ibias, 0)) { kprintf("This Linux program needs libraries. Put them into the folder \"lib\" next to it.\nNot found: %s\n", l); goto done; }
    }
    U64 top = 0x7FFFFFFDE000UL, sp = top - 64, av[56], ev[12];
    if (want_win) prof_load();
    if (vmap(top - 0x800000, 0x800000, 3, 0, 0, 0, 1) < 0) goto done;
    int ac = 0, ec = 0, l = strlen(args); char q[FS_PATH_MAX + 24];
    av[ac++] = push_s(&sp, exe); U64 execfn = av[0];
    if (l > 1400) l = 1400; memcpy(argbuf, args, l); argbuf[l] = 0;
    for (char *p = argbuf; *p && ac < 54; ) { while (*p == ' ') p++; if (!*p) break; char *s = p; if (*p == '"' || *p == '\'') { char k = *p; s = ++p; while (*p && *p != k) p++; } else while (*p && *p != ' ') p++; if (*p) *p++ = 0; av[ac++] = push_s(&sp, s); }
    char hd[FS_PATH_MAX]; cage_dir(t, hd); if (want_win) ksprintf(hd, "/tmp"); /* мелочи Chrome — в памяти */ ksprintf(q, "HOME=%s", hd); ev[ec++] = push_s(&sp, q);
    if (!want_win) { ksprintf(q, "%s/tmp", hd); fs_mkdir(q); }
    ksprintf(q, "LD_LIBRARY_PATH=%s/lib", exedir); ev[ec++] = push_s(&sp, q);
    ev[ec++] = push_s(&sp, "PATH=/bin"); ev[ec++] = push_s(&sp, "TERM=linux"); ev[ec++] = push_s(&sp, has_root ? "LC_CTYPE=C.UTF-8" : "LANG=C.UTF-8"); ev[ec++] = push_s(&sp, "USER=admin");
    sp -= 16; { u8 rb[16]; random_bytes(rb, 16); memcpy((void *)sp, rb, 16); } U64 rnd = sp, plat = push_s(&sp, "x86_64");
    U64 aux[] = { 3, phdr, 4, 56, 5, phn, 6, 4096, 7, ibias, 8, 0, 9, entry, 11, 1000, 12, 1000, 13, 1000, 14, 1000, 15, plat, 17, 100, 23, 0, 25, rnd, 31, execfn, 0, 0 };
    sp &= ~15UL; sp -= (1 + ac + 1 + ec + 1 + sizeof(aux) / 8) * 8; sp &= ~15UL;
    U64 *w = (U64 *)sp; *w++ = ac; for (int i = 0; i < ac; i++) *w++ = av[i]; *w++ = 0; for (int i = 0; i < ec; i++) *w++ = ev[i]; *w++ = 0; memcpy(w, aux, sizeof(aux));
    for (int i = 0; i < 3; i++) { fds[i].kind = F_TTY; fds[i].wr = 1; fds[i].fl = 2; }
    if (want_win && !cw_start()) { kprintf("Can not open the window of the browser.\n"); goto done; }
    struct start s; memset(&s, 0, sizeof(s)); s.rsp = sp; s.rip = ie;
    lx_fs[t] = 0;
    u32 tr = tramp_put(t, &s);
    code = lx_thread_enter(tr, tr + 1024);
    if (dying) code = dcode;
done:
    dying = 1; cw_stop(code);
    for (int i = 32; i < TASK_ALL; i++) { if (task_alive(i)) task_kill(i); is_thr[i] = 0; lx_on[i] = 0; lx_fs[i] = 0; WT[i] = 0; pof[i] = 0; }
    thr_go = io_busy = out_busy = big_busy = 0;   /* все до одного: их стеки — в памяти, которую сейчас отдадим */
    for (int i = 1; i < NOB; i++) if (O[i].kind == F_INET && O[i].x >= 0 && !O[i].udp) tcp_x_close(O[i].x);
    if (net_ok) { sleep_ms(50); net_poll(); net_udp_more = 0; tcp_x_mem(0); }
    snd_idle(1);
    if (want_win && !badmem && code != 139 && cw && cw->frames) prof_save();   /* упал, не показав ни одной страницы, — прежний профиль не трогать */
    for (int i = 0; i < NFILE; i++) if (files[i].kind == 2) save(i);
    if (badmem && !cw_die) kprintf("Not enough memory for this Linux program.\n");
    { char m[160]; ksprintf(m, "linux: %s finished, code %d; %u system calls, read %u KB, memory %u KB", base_of(exe), code, cnt_sys, io_kb, (pool_at - pool_lo) / 1024 - pool_nfree * 4); klog(m); if (want_win && cw) { u32 s = (timer_ticks() - cw->t0) / TIMER_HZ; ksprintf(m, "linux: %d pictures shown in %u s", cw->frames, s); klog(m); }
      int k; ksprintf(m, "linux: most used calls:"); for (int j = 0; j < 6; j++) { int b = 0; for (int i = 1; i < 512; i++) if (ncall[i] > ncall[b]) b = i; if (!ncall[b]) break; k = strlen(m); ksprintf(m + k, " %d x%u", b, ncall[b]); ncall[b] = 0; } klog(m); }
    lx_on[t] = 0; lx_fs[t] = 0;
    { U64 fl = irq_save(); U64 *z = (U64 *)(U64)paging_slot_dir_of(t); for (int i = 2; i < 256; i++) z[i] = 0; tlb(); irq_restore(fl); }
out_:
    { U64 fl = irq_save(); for (int i = 0; i < TASK_ALL; i++) pof[i] = 0; PR0[0] = PR[0]; PR = PR0; irq_restore(fl); }
    task_more(0, 0);
    js2_live = 0; web_mem_lend(0); lx_big = 0;
    if (cw_die) prog_die();                         /* задачу убили: памяти программы уже нет — уходим и мы */
    return code;
}
int lxbig_op(int op, int n, char *buf, const char *s)
{
    struct regs *r = (struct regs *)buf; int t = task_current();
    if (op == 120) return lx_run(s, buf);
    if (op == 126) return cw_op(n, (int *)buf);
    if (op == 121) {                                /* команда syscall */
        if (cw_due && (int)(timer_ticks() - cw_due) >= 0) cw_later();
        in_sys[t] = 1; cnt_sys++; last_nr[t] = r->eax; if (r->eax < 512) ncall[r->eax]++;
        if (dying) leave(dcode);
        U64 nr = r->eax; U64 a_[4] = { r->edi, r->esi, r->edx, r->r10 }; long v = sysc(r, nr, r->edi, r->esi, r->edx, r->r10, r->r8, r->r9);
        if (trace || (v == -ENOSYS && nr < 512 && !(told_nr[nr / 8] & 1 << nr % 8))) { char m[150]; if (nr < 512) told_nr[nr / 8] |= 1 << nr % 8; ksprintf(m, "linux: call %u (%x%08x, %x, %x, %x) = %d", (u32)nr, (u32)(r->edi >> 32), (u32)r->edi, (u32)r->esi, (u32)r->edx, (u32)r->r10, (int)v);
            U64 p = nr == 2 || nr == 4 || nr == 6 || nr == 21 || nr == 83 || nr == 87 || nr == 89 ? r->edi : nr == 257 || nr == 262 || nr == 263 || nr == 258 ? r->esi : 0; char q[60];
            if (trace && p && (ustr(p, q, 59), q[59] = 0, 1)) { int k = strlen(m); m[k++] = ' '; ksprintf(m + k, "%s", q); }
            klog(m); }
        last_c[last_n++ % 16384] = (struct lc){ t, (u32)nr, (u32)r->edi, (u32)r->esi, (u32)r->edx, (int)v };
        if (v >= 0) fd_flags(nr, a_[0], a_[1], a_[2], a_[3], v);
        r->eax = v; in_sys[t] = 0;
        return 1;
    }
    if (op == 122) {                                /* нет страницы */
        U64 a; __asm__ volatile("mov %%cr2, %0" : "=r"(a));
        if (a < ULO || a >= UHI) return 0;
        int err = (int)r->err_code;
        int us = (r->cs & 3) == 3; if (us) in_sys[t] = 1;
        int k = fault_in(a, err & 2, err & 16); if (us) in_sys[t] = 0;
        if (k) return 1;
        if (us) return 0;
        /* само ядро наткнулось (другой поток успел убрать память): подложить пустую страницу, программу закончить */
        U64 fl = irq_save(); U64 *p = pte(a, 1); u32 f = p ? frame() : 0; if (f) { memset((void *)(U64)f, 0, PG); *p = f | OWN | 7 | NX; inv(a); } irq_restore(fl);
        if (!dying) { cp()->sig = 11; dcode = 139; dying = 1; }
        return f != 0;
    }
    if (op == 123) {                                /* программа упала: где */
        in_sys[t] = 1;
        U64 a; __asm__ volatile("mov %%cr2, %0" : "=r"(a)); char m[200], w[150];
        where(r->eip, w);
        kprintf("\nThe Linux program crashed: exception %d at %s", (int)r->int_no, w);
        if (r->int_no == 14) kprintf(", address %x%08x", (u32)(a >> 32), (u32)a);
        kprintf(". Last call %u.\nRunix stopped it; the kernel is fine.\n", last_nr[t]);
        ksprintf(m, "linux: crash %d at %s, last call %u", (int)r->int_no, w, last_nr[t]); klog(m);
        last_calls(); cp()->sig = 11; dcode = 139; dying = 1;
        if (t != main_t) lx_stop(main_t);
        return 1;
    }
    (void)n;
    return -1;
}
#else
int lxbig_op(int op, int n, char *buf, const char *s) { (void)op; (void)n; (void)buf; (void)s; return -1; }
#endif
