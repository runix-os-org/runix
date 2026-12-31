/* ============================================================
   box.c — «коробка» (4.6): разбор чужих файлов вне ядра.

   Картинки, письма, MP3 и FLAC приходят из интернета, и их
   разборщики — самое опасное место: одна ошибка в них отдала бы
   вредному файлу всё ядро. Поэтому они (box/main.c, image.c, webp.c,
   svg.c, mp3.c, flac.c, mime.c, crl.c) собраны отдельным куском и
   работают в кольце 3 со своими таблицами страниц:
     код коробки       — только чтение;
     12..28 МБ         — рабочая память (картинка, звук, текст письма);
     входной файл      — только чтение;
     всё остальное     — страницы ядра, коробке их не видно.
   Файлов, сети и системных вызовов у неё нет: int 0x80 из коробки
   попадает не в prog.c, а сюда (box_trap). Ошибка процессора или
   зависание — коробку останавливаем, файл считается испорченным.
   Перед каждым файлом переменные коробки — с нуля.
   То, что она вернула (размеры, строки, длины), здесь проверяется.
   (4.7) PDF, распаковка архивов, MP4 — там же. Отделений три, у каждого
   своя память и свои таблицы страниц, работать могут одновременно:
     0 — файлы: каждый раз с нуля;   1 — видео H.264;   2 — звук AAC.
   У 1 и 2 состояние живёт от открытия ролика до следующего; память их —
   в свободном куске 108.4..109 МБ, но видна она там же, где у нулевого.
   ============================================================ */
#include "runix.h"
#include "box/box.h"
#include "h264.h"
#include "aac.h"
#if defined(__x86_64__) || defined(__i386__)

#define RGB_MEM ((u8 *)0xC00000)
extern u8 box_blob_end[];
int  enter_user(u32 entry, u32 stack, u32 *save);
int  enter_user64(u32 entry, u32 stack, u32 *save);
void leave_user(int code, u32 saved);

typedef unsigned long pte;
#ifdef __x86_64__
extern unsigned long pdpt[], pd0[];
#define SH 21
#define NE 512
#define NDIR 3                                  /* каталог 2 МБ, PDPT, PML4 */
#else
#define SH 22
#define NE 1024
#define NDIR 1
#endif
#define BIGP (1u << SH)
#define NTAB0 5                                 /* мелких таблиц: код, края входа и выхода */
#define NTAB 8
static pte pg0[NTAB0 + NDIR][NE] __attribute__((aligned(4096)));
#define SLOT_MEM 0x6C68000u                     /* отделения 1 и 2: по 256 КБ + таблицы; за кадром большого экрана (HUGE_BACK), перед превью YouTube (tube.c) */
#define SLOT_SZ  (BOX_END - BOX_MEM + (NTAB + NDIR) * 4096u)
_Static_assert(SLOT_MEM + 2 * SLOT_SZ <= 0x6D00000, "box: отделения не влезают");

#define BOX_DEAD (-1000000)                     /* box_go: коробку остановили */
static struct slot {
    int task;                                   /* 0 — свободно; номер задачи | 0x1000 — занято, ещё не внутри, | 0x2000 — внутри */
    struct boxq *q;                             /* его память — глазами ядра */
    pte (*pg)[NE];                              /* каталог(и), потом мелкие таблицы */
    int ntab, maxtab;
    u32 esp, until, seen;
    int (*frame)(const u8 *, int, int, int);
    void (*pct)(int);
    int (*read)(u32, void *, int);
    char err[64];
} SL[3];
#define bdir S->pg[0]

static pte *small_tab(struct slot *S, u32 k)    /* большую страницу (или таблицу ядра) — в свою мелкую */
{
    for (int i = 0; i < S->ntab; i++) if ((u32)(bdir[k] & 0xFFFFF000u) == (u32)(unsigned long)S->pg[NDIR + i]) return S->pg[NDIR + i];
    if (S->ntab >= S->maxtab || !(bdir[k] & 1)) return 0;
    pte *t = S->pg[NDIR + S->ntab++];
    if (bdir[k] & 0x80) for (u32 i = 0; i < NE; i++) t[i] = ((pte)k << SH | i << 12) | (bdir[k] & ~(pte)0xFFFFFFFFul) | (bdir[k] & 0x1B);
    else memcpy(t, (void *)(unsigned long)(u32)(bdir[k] & 0xFFFFF000u), 4096);
    bdir[k] = (pte)t | 7;
    return t;
}
static int map(struct slot *S, u32 a, u32 len, int write)   /* показать коробке [a, a+len) */
{
    u32 end = a + len;
    if (!a || !len) return 1;
    if (end < a || end > 0x40000000u) return 0;
    for (u32 p = a & ~4095u; p < end; ) {
        u32 k = p >> SH;
        if (S == SL && p >= 0xC00000 && p < BOX_END) { p = (k + 1) << SH; continue; }   /* рабочая память — уже видна */
        if (!(p & (BIGP - 1)) && end - p >= BIGP && (bdir[k] & 0x80)) { bdir[k] |= write ? 6 : 4; if (!write) bdir[k] &= ~2ul; p += BIGP; continue; }
        pte *t = small_tab(S, k);
        if (!t) return 0;
        pte *e = &t[p >> 12 & (NE - 1)];
        *e |= write ? 6 : 4; if (!write) *e &= ~2ul;
        p += 4096;
    }
    return 1;
}
u32 box_runs, box_stops;                        /* для окна «Права» */

static int size_ok(int w, int h) { return w > 0 && h > 0 && w <= 4096 && h <= 4096 && (u32)w * h <= 2560 * 1024; }

/* Прерывание, пришедшее из кольца 3 (зовёт isr_handler). 1 — оно из коробки, и мы разобрались сами */
static int trap(struct regs *r)
{
    struct slot *S = SL;
    int me = task_current() | 0x2000;
    while (S < SL + 3 && S->task != me) S++;
    if (S == SL + 3) return 0;
    if (r->int_no == 0x80) {
        u32 f[2];
        fpu_kernel(f);
        int op = r->eax, a = r->ebx, b = r->ecx, c = r->edx, ret = 0;
        if (op == BEV_DONE) leave_user(1, S->esp);
        irq_on();
        S->seen = timer_ticks();                  /* жива — время считаем заново (но не больше общего срока) */
        if (op == BEV_FRAME && S->frame && size_ok(a, b)) ret = S->frame(RGB_MEM, a, b, c);
        else if (op == BEV_PCT && S->pct) S->pct(a < 0 ? 0 : a > 100 ? 100 : a);
        else if (op == BEV_READ && S->read && c > 0 && c <= 0x100000 && (u32)b >= 0xC00000 && (u32)b < BOX_END && (u32)c <= BOX_END - (u32)b) ret = S->read((u32)a, (void *)(unsigned long)(u32)b, c);
        irq_off();
        fpu_user(f);
        r->eax = ret;
        return 1;
    }
    if (r->int_no < 32 && r->int_no != 2) { u32 f[2]; fpu_kernel(f); leave_user(-1, S->esp); }
    if (r->int_no == 32 && ((int)(timer_ticks() - S->until) > 0 || timer_ticks() - S->seen > 60 * TIMER_HZ)) r->eip = 0;   /* слишком долго: следующая команда — ошибка */
    return 0;
}

void box_gone(int task) { for (int i = 0; i < 3; i++) if (SL[i].task && (SL[i].task & 0xFFF) == task) SL[i].task = 0; }   /* задачу убили посреди разбора */

static struct slot *box_begin(int n, int wipe)  /* занять отделение n; wipe — забыть всё прежнее */
{
    struct slot *S = &SL[n];
    if (n && 1024 + BOOT_MEM_KB < 128 * 1024 - 1024) return 0;   /* отделения 1 и 2 — только там, где есть эта память */
    for (;;) {
        irq_off();
        if (!S->task) { S->task = task_current() | 0x1000; irq_on(); break; }
        if ((S->task & 0xFFF) == task_current()) { irq_on(); return 0; }
        irq_on();
        sleep_ms(n ? 1 : 5);
    }
    if (!S->q) {
        u32 m = n ? SLOT_MEM + (n - 1) * SLOT_SZ : BOX_MEM;
        S->q = (struct boxq *)(unsigned long)m;
        S->pg = n ? (pte (*)[NE])(unsigned long)(m + BOX_END - BOX_MEM) : pg0;
        S->maxtab = n ? NTAB : NTAB0;
    }
    memset(S->q, 0, wipe ? BOX_END - BOX_MEM : sizeof(struct boxq));
    S->frame = 0; S->pct = 0; S->read = 0; S->err[0] = 0;
    return S;
}

static int box_go(struct slot *S, int op, const void *in, u32 n, void *out, u32 max, int secs)
{
    struct boxq *q = S->q;
    q->op = op; q->in = (u32)(unsigned long)in; q->n = n; q->out = (u32)(unsigned long)out; q->max = max;
    S->ntab = 0;
#ifdef __x86_64__
    pte *b3 = S->pg[1], *b4 = S->pg[2];
    memcpy(b4, (void *)(unsigned long)paging_kernel_dir(), 4096); memcpy(b3, pdpt, 4096); memcpy(bdir, pd0, 4096);
    b4[0] = (pte)b3 | 7; b3[0] = (pte)bdir | 7;
    u32 dir = (u32)(unsigned long)b4;
#else
    memcpy(bdir, (void *)paging_kernel_dir(), 4096);
    u32 dir = (u32)bdir;
#endif
    int ok = 1;
    if (S == SL) for (u32 k = 0xC00000 >> SH; k < BOX_END >> SH; k++) bdir[k] |= 4;
    else {                                      /* своя память — на том же месте, где у нулевого отделения */
        pte *t = small_tab(S, BOX_MEM >> SH);
        if (!t) ok = 0;
        else for (u32 p = 0; p < BOX_END - BOX_MEM; p += 4096) {
            pte *e = &t[(BOX_MEM + p) >> 12 & (NE - 1)];
            *e = (*e & ~(pte)0xFFFFFFFFul) | ((u32)(unsigned long)q + p) | 7;
        }
    }
    ok = ok && map(S, BOX_CODE, (u32)(unsigned long)box_blob_end - BOX_CODE, 0) && (in == BOX_IN || map(S, q->in, n, 0)) && map(S, q->out, max, 1) && map(S, q->mem2, q->mem2n, 1);
    if (!ok) { ksprintf(S->err, "not enough memory"); return -1; }
    int t = task_current();
    u32 esp0 = task_get_esp0(), cr3 = task_get_cr3();
    S->seen = timer_ticks(); S->until = timer_ticks() + secs * TIMER_HZ;
    box_trap = trap; box_on = 1;
    task_set_cr3(dir);
    S->task = t | 0x2000;
#ifdef __x86_64__
    int code = enter_user64(BOX_CODE, BOX_END - 24, &S->esp);
#else
    int code = enter_user(BOX_CODE, BOX_END - 20, &S->esp);
#endif
    S->task = t | 0x1000;
    if (esp0) task_set_esp0(esp0);
    task_set_cr3(cr3);
    if (S == SL) box_runs++;
    if (code != 1) {
        box_stops++;
        ksprintf(S->err, "the file is broken or harmful: stopped");
        if (op != BOX_TEST) klog("box: a broken or harmful file stopped its parser; the kernel is fine");
        return BOX_DEAD;
    }
    memcpy(S->err, q->err, 63); S->err[63] = 0;
    for (char *s = S->err; *s; s++) if ((u8)*s < 32 || (u8)*s > 126) *s = '?';
    return q->ok;
}
static void box_end(struct slot *S) { S->task = 0; }

static const char *keep_err(struct slot *S) { static char e[64]; memcpy(e, S->err, 64); return e[0] ? e : "broken file"; }

int image_decode(const u8 *data, int len, u8 **rgb, int *w, int *h, const char **err)
{
    *rgb = RGB_MEM; *err = "busy";
    struct slot *S;
    if (len <= 0 || !(S = box_begin(0, 1))) return 0;
    int ok = box_go(S, BOX_IMAGE, data, len, 0, 0, 60) > 0;
    int bw = S->q->w, bh = S->q->h;
    if (ok && !size_ok(bw, bh)) ok = 0;
    *w = ok ? bw : 0; *h = ok ? bh : 0;
    *err = keep_err(S);
    box_end(S);
    return ok;
}

int image_gif_frames(const u8 *data, int len, int (*cb)(const u8 *rgb, int w, int h, int delay), const char **err)
{
    *err = "busy";
    struct slot *S;
    if (len <= 0 || !(S = box_begin(0, 1))) return 0;
    S->frame = cb;
    int k = box_go(S, BOX_GIF, data, len, 0, 0, 120);
    *err = keep_err(S);
    box_end(S);
    return k < 0 ? 0 : k;
}

int mp3_to_pcm8(const u8 *in, int n, u8 *out, int max, int *rate, void (*progress)(int pct))
{
    struct slot *S;
    if (n <= 0 || !(S = box_begin(0, 1))) return 0;
    S->pct = progress;
    S->q->arg = progress != 0;
    int got = box_go(S, BOX_MP3, in, n, out, max, 900), r = S->q->pcm.rate;
    box_end(S);
    if (got < 0 || got > max || r < 4000 || r > 48000) got = 0;
    if (got) *rate = r;
    return got;
}

int flac_to_pcm(int (*rd)(u32 off, void *buf, int n), u32 size, u8 *out, u32 max, struct pcm_info *pi, void (*progress)(int pct), const char **err)
{
    *err = "busy";
    struct slot *S;
    if (!size || !(S = box_begin(0, 1))) return 0;
    S->pct = progress; S->read = rd;
    int got = box_go(S, BOX_FLAC, 0, size, out, max, 1800);
    struct pcm_info p = S->q->pcm;
    *err = keep_err(S);
    box_end(S);
    if (got <= 0 || (u32)got > max || p.rate < 4000 || p.rate > 48000 || (p.chans != 1 && p.chans != 2) || (p.bits != 8 && p.bits != 16)) return 0;
    *pi = p;
    return got;
}

static void clean(char *s, int max)             /* строка из коробки: конец на месте, без служебных знаков */
{
    s[max - 1] = 0;
    for (; *s; s++) if ((u8)*s < 32 || *s == 127) *s = ' ';
}
int mime_parse(char *raw, int n, char *out, int max, struct mime_res *r)   /* raw и out — внутри 12..28 МБ */
{
    memset(r, 0, sizeof(*r));
    struct slot *S;
    if (n <= 0 || !(S = box_begin(0, 1))) return 0;
    int ok = box_go(S, BOX_MIME, raw, n, out, max, 60) > 0;
    if (ok) memcpy(r, &S->q->mime, sizeof(*r));
    box_end(S);
    clean(r->from, sizeof(r->from)); clean(r->to, sizeof(r->to)); clean(r->subject, sizeof(r->subject)); clean(r->date, sizeof(r->date));
    if (r->text_len < 0 || r->text_len > max) r->text_len = 0;
    if (r->natt < 0 || r->natt > MIME_ATT) r->natt = 0;
    for (int i = 0; i < r->natt; i++) {
        clean(r->att[i].name, sizeof(r->att[i].name));
        if (r->att[i].off > (u32)n || r->att[i].len > (u32)n - r->att[i].off) r->att[i].len = 0;
    }
    return ok;
}

int crl_parse(const char *js, int n, u8 *out, int max, u32 *last)
{
    struct slot *S;
    if (n <= 0 || !(S = box_begin(0, 1))) return 0;
    int k = box_go(S, BOX_CRL, js, n, out, max, 30);
    *last = S->q->last;
    box_end(S);
    return k < 0 || k > max ? 0 : k;
}

int box_selftest(int *all)                      /* шесть попыток навредить: сколько остановлено */
{
    int good = 0;
    *all = 6;
    for (int k = 0; k < 6; k++) {
        struct slot *S = box_begin(0, 1);
        if (!S) return 0;
        S->q->arg = k;
        box_go(S, BOX_TEST, 0, 0, 0, 0, 1);
        if (S->err[0] == 't') good++;          /* "the file is ... stopped" */
        box_end(S);
    }
    box_stops -= good; box_runs -= 6;
    return good;
}

int pdf_text(const u8 *in, int n, char *out, int max, int *parts, const char **err)
{
    struct slot *S;
    *err = "busy";
    if (n <= 0 || !(S = box_begin(0, 1))) return 0;
    int got = box_go(S, BOX_PDF, in, n, out, max, 60);
    *parts = S->q->w;
    *err = keep_err(S);
    box_end(S);
    return got < 0 || got > max ? 0 : got;
}
int box_inflate(const u8 *in, int n, u8 *out, int max)
{
    struct slot *S;
    if (n <= 0 || max <= 0 || !(S = box_begin(0, 1))) return -1;
    int got = box_go(S, BOX_INFLATE, in, n, out, max, 120);
    box_end(S);
    return got < 0 || got > max ? -1 : got;
}

/* ---------- (4.7) MP4: таблицам из коробки верим только после проверки ---------- */
static int inside(u32 p, u32 n, u32 a, u32 size) { return p >= a && n <= size && p - a <= size - n; }
static void track_check(struct mp4_track *T, u32 mem, u32 size)
{
    if (T->kind != 'v' && T->kind != 'a') T->kind = 0;
    if (T->cfg_len < 0 || T->cfg_len > (int)sizeof(T->cfg)) T->cfg_len = 0;
    if (T->nal_len < 1 || T->nal_len > 4) T->nal_len = 4;
    T->codec[4] = 0; T->dts = 0; T->cts = 0;
    if (T->n < 0 || T->n > 0x1000000 || T->cap < 0 || T->cap > T->n) T->n = T->cap = 0;
    u32 n = T->n, o = (u32)(unsigned long)T->off, s = (u32)(unsigned long)T->size, k = (u32)(unsigned long)T->key;
    if (!T->kind || !n || ((o | s) & 3) || !inside(o, n * 4, mem, size) || !inside(s, n * 4, mem, size) || !inside(k, n, mem, size)) { T->n = T->cap = 0; T->off = T->size = 0; T->key = 0; }
    else { T->off = (unsigned *)(unsigned long)o; T->size = (unsigned *)(unsigned long)s; T->key = (u8 *)(unsigned long)k; }
}
static int movie(int what, struct mp4 *m, const u8 *buf, u32 len, void *mem, u32 size, int a, int b)
{
    struct slot *S = box_begin(0, 1);
    static char e[64];
    if (!S) { m->err = "busy"; return -1; }
    struct boxq *q = S->q;
    q->arg = what; q->w = a; q->h = b; q->last = (u32)a;
    q->mem2 = (u32)(unsigned long)mem; q->mem2n = size;
    if (what != M_PARSE) memcpy(&q->mp4, m, sizeof(*m));
    q->mp4.err = 0;
    int r = box_go(S, BOX_MP4, buf, len, 0, 0, 60);
    if (r >= -10 && what != M_MOOF) {
        memcpy(m, &q->mp4, sizeof(*m));
        track_check(&m->v, (u32)(unsigned long)mem, size); track_check(&m->a, (u32)(unsigned long)mem, size);
        m->mem = mem; m->memsize = size;
    } else if (r >= -10) for (int k = 0; k < 2; k++) {   /* moof меняет только сами таблицы и два числа */
        struct mp4_track *T = k ? &m->a : &m->v, *N = k ? &q->mp4.a : &q->mp4.v;
        T->frag_dur = N->frag_dur;
        T->frag_first = N->frag_first < (u32)T->cap ? N->frag_first : (u32)T->cap;
    } else if (what == M_PARSE) memset(m, 0, sizeof(*m));
    m->err = 0;
    if (r < 0) { ksprintf(e, "%s", S->err[0] ? S->err : "broken file"); m->err = e; }
    box_end(S);
    return r < 0 ? -1 : r;
}
int mp4_parse(struct mp4 *m, const u8 *buf, u32 len, void *mem, u32 size) { return movie(M_PARSE, m, buf, len, mem, size, 0, 0); }
int mp4_frag_tables(struct mp4 *m, int vcap, int acap, void *mem, u32 size) { return movie(M_FRAG, m, 0, 0, mem, size, vcap, acap); }
int mp4_parse_moof(struct mp4 *m, const u8 *moof, u32 len, u32 at) { return movie(M_MOOF, m, moof, len, m->mem, m->memsize, (int)at, 0); }
int mp4_find_moov(const u8 *buf, u32 len, u32 *off, u32 *size)
{
    struct slot *S = box_begin(0, 1);
    if (!S) return 0;
    S->q->arg = M_FIND;
    int r = box_go(S, BOX_MP4, buf, len, 0, 0, 30);
    if (r >= -10) { *off = (u32)S->q->w; *size = (u32)S->q->h; } else { *off = len; *size = 0; }
    box_end(S);
    return r == 1;
}

/* ---------- (4.7) H.264: сам декодер — в отделении 1, здесь — посредник с теми же функциями ---------- */
static struct {
    u32 mem, n, mem2, n2, done;
    int live, more, w, h, st, cx, cy, pw, ph, oom;
    char err[64];
    struct h264_frame fr[8];
} V;
static int vgo(int what, const u8 *in, int n)
{
    struct slot *S;
    if ((!V.live && what != V_OPEN) || !(S = box_begin(1, what == V_OPEN))) { if (what == V_OPEN) V.oom = 1; return -1; }
    struct boxq *q = S->q;
    q->arg = what; q->done = V.done; q->mem2 = V.mem2; q->mem2n = V.n2;
    V.done = 0;
    if (n > 0 && n <= 4096) { memcpy((u8 *)q + (BOX_IN - (u8 *)BQ), in, n); in = BOX_IN; }   /* мелкое (SPS, PPS лежат среди переменных ядра) — копией */
    int r = box_go(S, BOX_H264, in, n, (void *)(unsigned long)V.mem, V.n, 20);
    memcpy(V.err, S->err, 64);
    V.live = r >= -10;
    int w = q->vid.w, h = q->vid.h, st = q->vid.st, cx = q->vid.cx, cy = q->vid.cy, i = q->vid.idx;
    if (!V.live || w <= 0 || h <= 0 || cx < 0 || cy < 0 || w > 1920 || h > 1088 || cx > 1920 || cy > 1088 || st < cx + w || st > 2048) w = h = st = cx = cy = 0;
    V.w = w; V.h = h; V.st = st; V.cx = cx; V.cy = cy;
    V.pw = V.live ? q->vid.pw : 0; V.ph = V.live ? q->vid.ph : 0; V.oom = V.live && q->vid.oom;
    if (V.pw < 0 || V.ph < 0 || V.pw > 4096 || V.ph > 4096) V.pw = V.ph = 0;
    if (what == V_OUT) {
        u32 p[3] = { q->vid.y, q->vid.u, q->vid.v };
        r = -1;
        if (V.live && i >= 0 && i < 8) {
            u32 ny = (u32)st * (cy + h), nc = (u32)(st >> 1) * ((cy + h + 1) >> 1);
            r = i;
            for (int k = 0; k < 3; k++) if (!w || (!inside(p[k], k ? nc : ny, V.mem, V.n) && !inside(p[k], k ? nc : ny, V.mem2, V.n2))) r = -1;
            if (r < 0) V.done |= 1u << i;       /* такой кадр не берём */
            else { V.fr[i].y = (hu8 *)(unsigned long)p[0]; V.fr[i].u = (hu8 *)(unsigned long)p[1]; V.fr[i].v = (hu8 *)(unsigned long)p[2]; V.fr[i].used = 1; }
        }
        V.more = r >= 0;
    } else V.more = V.live;
    box_end(S);
    return r;
}
struct h264 *h264_open(void *mem, int size)
{
    memset(&V, 0, sizeof(V));
    V.mem = (u32)(unsigned long)mem; V.n = size;
    vgo(V_OPEN, 0, 0);
    return (struct h264 *)mem;                  /* только метка: внутрь ядро не смотрит */
}
void h264_add_mem(struct h264 *d, void *mem, int size) { (void)d; V.mem2 = (u32)(unsigned long)mem; V.n2 = size; vgo(V_MEM, 0, 0); }
int  h264_nal(struct h264 *d, const hu8 *nal, int len) { (void)d; return len < 1 ? 0 : vgo(V_NAL, nal, len) < 0 ? -1 : 0; }
void h264_flush(struct h264 *d) { (void)d; vgo(V_FLUSH, 0, 0); }
struct h264_frame *h264_out(struct h264 *d)
{
    (void)d;
    if (!V.live || !V.more) return 0;           /* с прошлого "кадров нет" ничего не менялось */
    int i = vgo(V_OUT, 0, 0);
    return i < 0 ? 0 : &V.fr[i];
}
void h264_done(struct h264 *d, struct h264_frame *f) { (void)d; f->used = 0; V.done |= 1u << (f - V.fr); }
void h264_size(struct h264 *d, int *w, int *h, int *st, int *cx, int *cy) { (void)d; *w = V.w; *h = V.h; *st = V.st; *cx = V.cx; *cy = V.cy; }
const char *h264_error(struct h264 *d) { (void)d; return V.err; }
int h264_oom(struct h264 *d) { (void)d; return V.oom; }
int h264_peek_size(struct h264 *d, int *w, int *h) { (void)d; if (!V.pw) return 0; *w = V.pw; *h = V.ph; return 1; }

/* ---------- (4.7) AAC: отделение 2 ---------- */
static struct aac *aac_of;                      /* чьё там состояние */
static int sgo(struct aac *a, int what, const u8 *in, int n, short *out)
{
    static char e[64];
    struct slot *S;
    if (n <= 0) return -1;
    if (!(S = box_begin(2, !what))) { a->err = "AAC needs 128 MB of memory"; return -1; }
    struct boxq *q = S->q;
    q->arg = what;
    if (n <= 4096) { memcpy((u8 *)q + (BOX_IN - (u8 *)BQ), in, n); in = BOX_IN; }
    int r = box_go(S, BOX_AAC, in, n, 0, 0, 10);
    if (r < 0) { memcpy(e, S->err, 64); a->err = e; }
    if (r == BOX_DEAD) aac_of = 0;
    if (!what) { a->rate = q->pcm.rate; a->chans = q->pcm.chans; if (a->rate < 7000 || a->rate > 96000) r = -1; }
    else if (r > 0) { if (r > 1024) r = 1024; memcpy(out, (u8 *)q + ((u8 *)BOX_PCM - (u8 *)BQ), r * 4); }
    box_end(S);
    return r;
}
int aac_init(struct aac *a, const u8 *cfg, int len)
{
    u8 c[64];
    if (len > 64) len = 64;
    if (len < 0) len = 0;
    memcpy(c, cfg, len);
    memset(a, 0, sizeof(*a));
    memcpy(a->cfg, c, len); a->cfg_len = len;
    aac_of = a;
    if (sgo(a, 0, a->cfg, len, 0) != 0) return -1;
    a->ok = 1;
    return 0;
}
int aac_decode(struct aac *a, const u8 *frame, int len, short *out)
{
    if (!a->ok) return -1;
    if (aac_of != a) {                          /* отделением пользовался другой звук или его остановили: начать заново */
        aac_of = a;
        if (sgo(a, 0, a->cfg, a->cfg_len, 0) != 0) return -1;
    }
    return sgo(a, 1, frame, len, out);
}
#else
int box_inflate(const u8 *in, int n, u8 *out, int max) { return inflate(in, n, out, max); }
u32 box_runs, box_stops;
void box_gone(int task) { (void)task; }
int box_selftest(int *all) { *all = 0; return 0; }   /* на ARM программы пока без кольца 3: разборщики — в ядре */
#endif
