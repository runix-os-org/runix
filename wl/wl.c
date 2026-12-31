/* ============================================================
   wl.c — (4.7) Wi-Fi Broadcom BCM4311 ... BCM4360 (MacBook 2008-2015
   и многие ноутбуки) через закрытый драйвер самой Broadcom ("wl").

   Описания этих чипов нет, поэтому и в Linux они работают так: главная
   часть — готовый файл Broadcom (lib/wlc_hybrid.o_shipped), вокруг неё —
   открытая прослойка, которая даёт ей память, таймеры, регистры и пакеты.
   Здесь — прослойка для Runix. Самого файла Broadcom в Runix нет: его
   скачивает с сайта Broadcom хозяин компьютера, прочитав лицензию
   ("wifi driver"). Файл мы не меняем и не разбираем: проверяем SHA-256,
   распаковываем, подставляем адреса функций (как любой загрузчик) и
   вызываем так же, как это делает прослойка для Linux.

   Как себя вести с закрытой частью — по wl_linux.c и linux_osl.c:
   Copyright (C) 2015, Broadcom Corporation. All Rights Reserved.
   Permission to use, copy, modify, and/or distribute this software for any
   purpose with or without fee is hereby granted, provided that the above
   copyright notice and this permission notice appear in all copies.
   THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
   WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
   MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
   SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
   WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
   OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
   CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
   ============================================================ */
#include "os.h"
#include "../bwfm/bwfmreg.h"
#define DRVN "wl"
#define FM_WL
#include "../bwfm/fullmac.inc"

/* ---------- место: с WL_BASE (runix.h) ----------
   сначала распакованный архив (в нём на месте и остаётся закрытая часть), за ним — память для неё */
#define ARC      WL_BASE
#define ARC_MAX  0x800000
#define HEAP     (WL_BASE + ARC_MAX)
#define HEAP_END (WL_BASE + WL_MAX)

static u32 pa;                                      /* где карта на шине PCI */
static u16 dev_id;
static int up, stage;                               /* stage: 0 ничего, 1 файл загружен, 2 карта включена */
static void die(const char *s) { if (!dead) ath_dbg("wl: %s", s); dead = 1; }

/* ---------- память: куски размеров 64, 96, 128, 192, 256 ... ---------- */
struct blk { u32 magic; u16 cls, pad; struct blk *next; };           /* 16 байт перед каждым куском */
#define USED 0x57A11u
#define FREE 0xF4EEu
static struct blk *fl[48];
static unsigned long heap_at;
static u32 heap_used, heap_n, heap_fail;
static u32 cls_size(int c) { u32 s = 64u << (c >> 1); return c & 1 ? s + s / 2 : s; }
static void *mget(u32 n)
{
    int c = 0;
    while (c < 46 && cls_size(c) < n) c++;
    struct blk *b = fl[c];
    if (b) { if (b->magic != FREE) { die("its memory is damaged"); return 0; } fl[c] = b->next; }
    else {
        u32 sz = cls_size(c) + 16;
        if (c == 46 || heap_at + sz > HEAP_END) { heap_fail++; return 0; }
        b = (struct blk *)heap_at; heap_at += sz;
    }
    b->magic = USED; b->cls = c; heap_used += cls_size(c); heap_n++;
    return b + 1;
}
static void mput(void *p)
{
    if (!p) return;
    struct blk *b = (struct blk *)p - 1;
    if ((unsigned long)b < HEAP || (unsigned long)b >= heap_at || b->magic != USED) { die("it freed something wrong"); return; }
    b->magic = FREE; heap_used -= cls_size(b->cls); heap_n--;
    b->next = fl[b->cls]; fl[b->cls] = b;
}

/* ---------- пакеты: закрытая часть видит их только через эти функции ---------- */
struct pk { struct pk *next, *link; u8 *data, *head, *end; u32 len, prio; int tx; int *refs; unsigned long tag[6]; };
struct osl { u8 pkttag, mmbus; void (*tx_fn)(void *, void *, u32); void *tx_ctx; void *unused[3]; };   /* начало — как osl_pubinfo_t */
static struct osl osh;
static int npk, tx_busy;
static struct pk *pk_new(u32 len, u32 room)
{
    struct pk *p = mget(sizeof(*p));
    int *b = p ? mget(16 + 64 + room + len + 64) : 0;
    if (!b) { mput(p); return 0; }
    memset(p, 0, sizeof(*p));
    *b = 1; p->refs = b;
    p->head = (u8 *)(((unsigned long)b + 16 + 63) & ~63UL); p->data = p->head + room; p->len = len; p->end = p->data + ((len + 63) & ~63u);
    npk++;
    return p;
}
static void pk_free(struct pk *p)
{
    if (p->tx) tx_busy--;
    if (!--*p->refs) mput(p->refs);
    mput(p); npk--;
}
static void *osl_pktget(void *o, u32 len) { return pk_new(len, 64); }
static void osl_pktfree(void *o, struct pk *p, u8 send)
{
    if (send && osh.tx_fn) osh.tx_fn(osh.tx_ctx, p, 0);
    while (p) { struct pk *n = p->next; p->next = 0; pk_free(p); p = n; }
}
static void *osl_pktdup(void *o, struct pk *p)
{
    struct pk *q = mget(sizeof(*q));
    if (!q) return 0;
    *q = *p; q->next = q->link = 0; q->tx = 0; memset(q->tag, 0, sizeof(q->tag)); ++*q->refs; npk++;
    return q;
}
static u8 *osl_pktdata(void *o, struct pk *p) { return p->data; }
static u32 osl_pktlen(void *o, struct pk *p) { return p->len; }
static u32 osl_pktheadroom(void *o, struct pk *p) { return p->data - p->head; }
static u32 osl_pkttailroom(void *o, struct pk *p) { return p->end - (p->data + p->len); }
static void *osl_pktnext(void *o, struct pk *p) { return p->next; }
static void osl_pktsetnext(struct pk *p, struct pk *x) { p->next = x; }
static void osl_pktsetlen(void *o, struct pk *p, u32 n) { if (n > (u32)(p->end - p->data)) { die("a packet is longer than its buffer"); return; } p->len = n; }
static u8 *osl_pktpush(void *o, struct pk *p, int n) { if (n > p->data - p->head) { die("no room before a packet"); return p->data; } p->data -= n; p->len += n; return p->data; }
static u8 *osl_pktpull(void *o, struct pk *p, int n) { if ((u32)n > p->len) return 0; p->data += n; p->len -= n; return p->data; }
static void *osl_pkttag(struct pk *p) { return p->tag; }
static void *osl_pktlink(struct pk *p) { return p->link; }
static void osl_pktsetlink(struct pk *p, struct pk *x) { p->link = x; }
static u32 osl_pktprio(struct pk *p) { return p->prio; }
static void osl_pktsetprio(struct pk *p, u32 x) { p->prio = x; }
static u8 osl_pktshared(struct pk *p) { return *p->refs > 1; }
static u32 osl_pktalloced(void *o) { return npk; }

/* ---------- память для неё и для карты ---------- */
static void *osl_malloc(void *o, u32 n) { return mget(n ? n : 1); }
static void osl_mfree(void *o, void *p, u32 n) { mput(p); }
static u32 osl_malloced(void *o) { return heap_used; }
/* память, видная карте: адрес кратен размеру (степени двойки), как в Linux; назад такая не нужна */
static void *osl_dma_alloc(void *o, u32 n, u16 bits, u32 *got, unsigned long *phys)
{
    u32 a = 4096;
    if (bits > 12) n += 1u << bits;
    while (a < n) a <<= 1;
    unsigned long at = (heap_at + 16 + a - 1) & ~(unsigned long)(a - 1);
    u32 k = (n + 4095) & ~4095u;
    if (n > 0x400000 || at + k > HEAP_END) { heap_fail++; return 0; }
    heap_at = at + k;
    memset((void *)at, 0, k);
    *got = n; *phys = at;
    return (void *)at;
}
static void osl_dma_free(void *o, void *va, u32 n, unsigned long phys) { }
static u32 osl_dma_map(void *o, void *va, u32 n, int dir, void *p, void *seg) { mb(); return (u32)(unsigned long)va; }
static void osl_dma_unmap(void *o, u32 phys, u32 n, int dir) { mb(); }

/* ---------- регистры и время ---------- */
static u8 osl_readb(volatile u8 *r) { return IO_R(r, u8); }
static u16 osl_readw(volatile u16 *r) { return IO_R(r, u16); }
static u32 osl_readl(volatile u32 *r) { return IO_R(r, u32); }
static void osl_writeb(u8 v, volatile u8 *r) { IO_W(r, u8, v); }
static void osl_writew(u16 v, volatile u16 *r) { IO_W(r, u16, v); }
static void osl_writel(u32 v, volatile u32 *r) { IO_W(r, u32, v); }
static u32 osl_pci_read_config(void *o, u32 r, u32 n)
{
    u32 v = 0xFFFFFFFF;
    for (int i = 0; r < 256 && i < 10 && v == 0xFFFFFFFF; i++) v = cfg_rd(pa, r & ~3u);
    return v;
}
static void osl_pci_write_config(void *o, u32 r, u32 n, u32 v)
{
    if (r >= 256) return;
    if ((r & ~3u) == 4) v |= 0x400;                 /* прерываний от карты не просим: спрашиваем её сами */
    for (int i = 0; i < 10; i++) { cfg_wr(pa, r & ~3u, v); if (r != 0x80 || cfg_rd(pa, 0x80) == v) break; }
}
static u32 osl_pci_bus(void *o) { return pa >> 16 & 0xFF; }
static u32 osl_pci_slot(void *o) { return pa >> 11 & 31; }
static void osl_pcmcia_attr(void *o, u32 at, void *b, int n) { }
static void *osl_reg_map(u32 a, u32 n) { return a && n ? MAPREG(a, n) : 0; }
static void osl_reg_unmap(void *a) { }
static void osl_delay(u32 us) { while (us) { u32 d = us > 1000 ? 1000 : us; US(d); us -= d; } }
static u32 osl_sysuptime(void) { return NOW(); }
static void *osl_same(void *p) { return p; }
static void *os_open(char *name) { return 0; }
static int os_block(char *b, int n, void *f) { return 0; }
static void os_close(void *f) { }

/* ---------- строки ---------- */
static void *osl_memset(void *d, int c, size_t n) { return memset(d, c, n); }
static void *osl_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
static void *osl_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
static int osl_memcmp(const void *a, const void *b, size_t n) { const u8 *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }
static int osl_strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
static int osl_strncmp(const char *a, const char *b, u32 n) { for (; n && *a && *a == *b; n--) a++, b++; return n ? (u8)*a - (u8)*b : 0; }
static int osl_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static char *osl_strcpy(char *d, const char *s) { char *o = d; while ((*d++ = *s++)) { } return o; }
static char *osl_strncpy(char *d, const char *s, u32 n) { u32 i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
static char *osl_strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
static char *osl_strrchr(const char *s, int c) { char *r = 0; for (;; s++) { if (*s == (char)c) r = (char *)s; if (!*s) return r; } }
/* печать в строку — как в C: названия настроек карты закрытая часть собирает ею */
int wl_vfmt(char *o, size_t max, const char *f, va_list ap)
{
    size_t n = 0;
#define PUT(c) do { char ch_ = (c); if (n + 1 < max) o[n] = ch_; n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        int left = 0, plus = 0, sp = 0, alt = 0, zero = 0, w = 0, pr = -1, lg = 0, neg = 0, base = 10, k = 0, up_ = 0;
        char t[70]; const char *s = t, *pre = ""; unsigned long v = 0;
        for (f++; ; f++) { if (*f == '-') left = 1; else if (*f == '+') plus = 1; else if (*f == ' ') sp = 1; else if (*f == '#') alt = 1; else if (*f == '0') zero = 1; else break; }
        if (*f == '*') { w = __builtin_va_arg(ap, int); if (w < 0) left = 1, w = -w; f++; } else while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        if (*f == '.') { pr = 0; f++; if (*f == '*') { pr = __builtin_va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') pr = pr * 10 + *f++ - '0'; }
        for (; ; f++) { if (*f == 'l' || *f == 'z' || *f == 'j' || *f == 't') lg = 1; else if (*f == 'h') lg--; else break; }
        switch (*f) {
        case 0: f--; continue;
        case '%': PUT('%'); continue;
        case 'c': t[0] = (char)__builtin_va_arg(ap, int); k = 1; pr = -1; zero = 0; goto out;
        case 's': s = __builtin_va_arg(ap, const char *); if (!s) s = "(null)"; while ((pr < 0 || k < pr) && s[k]) k++; zero = 0; pr = -1; goto out;
        case 'd': case 'i': { long x = lg > 0 ? __builtin_va_arg(ap, long) : __builtin_va_arg(ap, int); if (lg == -1) x = (short)x; if (lg < -1) x = (signed char)x; neg = x < 0; v = neg ? 0UL - (unsigned long)x : (unsigned long)x; pre = neg ? "-" : plus ? "+" : sp ? " " : ""; break; }
        case 'p': lg = 1; alt = 1; base = 16; v = (unsigned long)__builtin_va_arg(ap, void *); break;
        case 'X': up_ = 1; /* fallthrough */
        case 'x': base = 16; goto un;
        case 'o': base = 8; goto un;
        case 'u': un: v = lg > 0 ? __builtin_va_arg(ap, unsigned long) : __builtin_va_arg(ap, unsigned); if (lg == -1) v = (u16)v; if (lg < -1) v = (u8)v; break;
        default: PUT('%'); PUT(*f); continue;
        }
        if (alt && base == 16 && v) pre = up_ ? "0X" : "0x";
        if (alt && base == 8 && v) pre = "0";
        { char *e = t + sizeof(t); if (pr >= 0) zero = 0; while (v || (!k && pr)) { *--e = (up_ ? "0123456789ABCDEF" : "0123456789abcdef")[v % base]; v /= base; k++; } s = e; }
    out:;
        int pl = osl_strlen(pre), z = pr > k ? pr - k : 0, pad = w - k - pl - z;
        if (zero && !left && pad > 0) z += pad, pad = 0;
        if (!left) for (; pad > 0; pad--) PUT(' ');
        while (*pre) PUT(*pre++);
        for (; z > 0; z--) PUT('0');
        for (int i = 0; i < k; i++) PUT(s[i]);
        for (; pad > 0; pad--) PUT(' ');
    }
    if (max) o[n < max ? n : max - 1] = 0;
#undef PUT
    return (int)n;
}
static int osl_vsnprintf(char *o, size_t n, const char *f, va_list ap) { return wl_vfmt(o, n, f, ap); }
int wl_snprintf(char *o, size_t n, const char *f, ...) { va_list a; __builtin_va_start(a, f); int r = wl_vfmt(o, n, f, a); __builtin_va_end(a); return r; }
static int osl_sprintf(char *o, const char *f, ...) { va_list a; __builtin_va_start(a, f); int r = wl_vfmt(o, 0x7FFFFFFF, f, a); __builtin_va_end(a); return r; }
static int osl_printf(const char *f, ...)           /* в журнал драйвера: "wifi debug" покажет */
{
    static char ln[120]; static int at; char b[256];
    va_list a; __builtin_va_start(a, f); int r = wl_vfmt(b, sizeof(b), f, a); __builtin_va_end(a);
    for (char *p = b; *p; p++) { if (*p != '\n' && at < (int)sizeof(ln) - 1) ln[at++] = *p; if (*p == '\n' || at == sizeof(ln) - 1) { ln[at] = 0; if (at) ath_dbg("%s", ln); at = 0; } }
    return r;
}

/* ---------- входы закрытой части ---------- */
struct wlif_;                                       /* struct wlc_if: внутрь не смотрим */
static struct {
    void *(*attach)(void *, u16, u16, u32, u8, void *, void *, u32, void *, u32 *);
    int (*up)(void *); u32 (*down)(void *); int (*set)(void *, int, int); int (*iov_setint)(void *, const char *, int);
    u8 (*chipmatch)(u16, u16); void (*init)(void *); void (*reset)(void *); void (*on)(void *); u32 (*off)(void *); void (*restore)(void *, u32); u8 (*upd)(void *);
    u8 (*isr)(void *, u8 *); u8 (*dpc)(void *, u8, void *); u8 (*send)(void *, void *, struct wlif_ *); int (*ioctl)(void *, int, void *, int, struct wlif_ *); struct wlif_ *(*ifn)(void *, u32);
} W;
static const struct { const char *name; void **to; } want_[] = {
    { "wlc_attach", (void **)&W.attach }, { "wlc_up", (void **)&W.up }, { "wlc_down", (void **)&W.down }, { "wlc_set", (void **)&W.set }, { "wlc_iovar_setint", (void **)&W.iov_setint },
    { "wlc_chipmatch", (void **)&W.chipmatch }, { "wlc_init", (void **)&W.init }, { "wlc_reset", (void **)&W.reset }, { "wlc_intrson", (void **)&W.on }, { "wlc_intrsoff", (void **)&W.off },
    { "wlc_intrsrestore", (void **)&W.restore }, { "wlc_intrsupd", (void **)&W.upd }, { "wlc_isr", (void **)&W.isr }, { "wlc_dpc", (void **)&W.dpc }, { "wlc_sendpkt", (void **)&W.send },
    { "wlc_ioctl", (void **)&W.ioctl }, { "wlc_wlcif_get_by_index", (void **)&W.ifn },
};
#define N_WANT ((int)(sizeof(want_) / sizeof(want_[0])))
static void *wlc; static struct wlif_ *wlcif;
static int resched, tx_stop, scan_end;
static u8 *bar1; static u32 bar1_n;

/* ---------- таймеры: срок смотрим при каждом опросе карты ---------- */
struct tim { struct tim *next; void (*fn)(void *); void *arg; u32 ms, at; u8 set, per; };
static struct tim *tims;
static struct tim *wl_init_timer(void *w, void (*fn)(void *), void *arg, const char *name)
{
    struct tim *t = mget(sizeof(*t));
    if (!t) return 0;
    memset(t, 0, sizeof(*t)); t->fn = fn; t->arg = arg; t->next = tims; tims = t;
    return t;
}
static void wl_add_timer(void *w, struct tim *t, u32 ms, int per) { t->ms = ms; t->per = per != 0; if (t->set) return; t->set = 1; t->at = NOW() + ms; }
static u8 wl_del_timer(void *w, struct tim *t) { t->set = 0; return 1; }
static void wl_free_timer(void *w, struct tim *t) { for (struct tim **p = &tims; *p; p = &(*p)->next) if (*p == t) { *p = t->next; mput(t); return; } }
static void timers(void)
{
    for (int k = 0; k < 40; k++) {                  /* функция таймера может менять список — каждый раз ищем с начала, самый просроченный */
        struct tim *b = 0; u32 now = NOW();
        for (struct tim *t = tims; t; t = t->next) if (t->set && (int)(now - t->at) >= 0 && (!b || (int)(b->at - t->at) > 0)) b = t;
        if (!b) return;
        if (b->per) b->at = now + (b->ms ? b->ms : 1); else b->set = 0;
        b->fn(b->arg);
    }
}

/* ---------- что она зовёт сама (wl_export.h) ---------- */
static u32 wl_intrsoff(void *w) { return W.off(wlc); }
static void wl_intrson(void *w) { W.on(wlc); }
static void wl_intrsrestore(void *w, u32 m) { W.restore(wlc, m); }
static u32 wl_reset(void *w) { u32 m = W.off(wlc); W.reset(wlc); W.restore(wlc, m); resched = 0; return 0; }
static void wl_init(void *w) { wl_reset(w); W.init(wlc); }
static int wl_up(void *w) { if (up) return 0; int e = W.up(wlc); if (!e) up = 1; tx_stop = 0; return e; }
static void wl_down(void *w) { up = 0; W.down(wlc); }
static void wl_txflowcontrol(void *w, void *i, u8 stop, int prio) { tx_stop = stop; }
static u8 wl_dma_ok(void *w, u32 bits) { return 1; }
static void wl_event(void *w, char *name, const u8 *e)              /* wlc_event_t: 48 байт wl_event_msg_t, адрес, wlc_if, данные */
{
    const u8 *d; u16 fl; memcpy(&fl, e + 2, 2); memcpy(&d, e + 64, 8);
    u32 type = get32(e + 4);
    if (type == 26) scan_end = 1;                   /* поиск закончен: список заберёт poll — отсюда команды давать нельзя */
    else ev_do(type, get32(e + 8), fl, d, get32(e + 20));
}
static void wl_event_sync(void *w, char *name, void *e) { }
static void wl_sendup(void *w, void *i, struct pk *p, int n) { frame_in(p->data, p->len); osl_pktfree(0, p, 0); }
static char *wl_ifname(void *w, void *i) { return "wl0"; }
static void wl_dump_ver(void *w, void *b) { }
static void wl_monitor(void *w, void *st, void *p) { }
static void wl_set_monitor(void *w, int v) { }
static int wl_pcie_rc(void *w, u32 op, int p) { return 0; }
static u32 wl_pcie_bar1(void *w, u8 **a) { *a = bar1; return bar1_n; }

static u32 g_assert_type;
#define F(n) { #n, (void *)n }
static const struct { const char *name; void *at; } give[] = {
    { "g_assert_type", &g_assert_type }, { "osl_cached", (void *)osl_same }, { "osl_uncached", (void *)osl_same }, { "osl_dma_alloc_consistent", (void *)osl_dma_alloc }, { "osl_dma_free_consistent", (void *)osl_dma_free },
    { "osl_os_open_image", (void *)os_open }, { "osl_os_get_image_block", (void *)os_block }, { "osl_os_close_image", (void *)os_close }, { "osl_pcmcia_read_attr", (void *)osl_pcmcia_attr }, { "osl_pcmcia_write_attr", (void *)osl_pcmcia_attr },
    { "osl_snprintf", (void *)wl_snprintf }, { "wl_alloc_dma_resources", (void *)wl_dma_ok }, { "wl_osl_pcie_rc", (void *)wl_pcie_rc },
    F(osl_delay), F(osl_dma_map), F(osl_dma_unmap), F(osl_malloc), F(osl_malloced), F(osl_mfree), F(osl_memcmp), F(osl_memcpy), F(osl_memmove), F(osl_memset),
    F(osl_pci_bus), F(osl_pci_slot), F(osl_pci_read_config), F(osl_pci_write_config), F(osl_pktalloced), F(osl_pktdata), F(osl_pktdup), F(osl_pktfree), F(osl_pktget), F(osl_pktheadroom), F(osl_pktlen), F(osl_pktlink), F(osl_pktnext),
    F(osl_pktprio), F(osl_pktpull), F(osl_pktpush), F(osl_pktsetlen), F(osl_pktsetlink), F(osl_pktsetnext), F(osl_pktsetprio), F(osl_pktshared), F(osl_pkttag), F(osl_pkttailroom),
    F(osl_printf), F(osl_sprintf), F(osl_vsnprintf), F(osl_readb), F(osl_readw), F(osl_readl), F(osl_writeb), F(osl_writew), F(osl_writel), F(osl_reg_map), F(osl_reg_unmap),
    F(osl_strchr), F(osl_strcmp), F(osl_strcpy), F(osl_strlen), F(osl_strncmp), F(osl_strncpy), F(osl_strrchr), F(osl_sysuptime),
    F(wl_add_timer), F(wl_del_timer), F(wl_free_timer), F(wl_init_timer), F(wl_down), F(wl_up), F(wl_init), F(wl_reset), F(wl_dump_ver), F(wl_event), F(wl_event_sync), F(wl_ifname),
    F(wl_intrsoff), F(wl_intrson), F(wl_intrsrestore), F(wl_monitor), F(wl_set_monitor), F(wl_pcie_bar1), F(wl_sendup), F(wl_txflowcontrol),
#ifdef WL_SIM
#include "simgive.inc"
#endif
};
#define N_GIVE ((int)(sizeof(give) / sizeof(give[0])))

/* ---------- загрузка файла Broadcom: tar.gz -> .o -> адреса функций ---------- */
struct eh { u8 id[16]; u16 type, mach; u32 ver; u64 entry, ph, sh; u32 fl; u16 ehs, phs, phn, shs, shn, shstr; };
struct sh { u32 name, type; u64 fl, addr, off, size; u32 link, info; u64 al, es; };
struct sym { u32 name; u8 info, other; u16 sec; u64 val, size; };
struct rel { u64 off; u32 type, sym; s64 add; };
#define BAD(s) do { ath_dbg("wl: %s", s); return 0; } while (0)
static int link_blob(u8 *o, u32 len)
{
    struct eh *h = (struct eh *)o; u64 adr[32]; int st = -1;
    if (len < sizeof(*h) || memcmp(o, "\177ELF\2\1", 6) || h->type != 1 || h->mach != 62 || h->shs != sizeof(struct sh) || h->shn > 32 || h->sh > len || h->shn * sizeof(struct sh) > len - h->sh) BAD("this is not the driver file");
    struct sh *S = (struct sh *)(o + h->sh);
    for (int i = 0; i < h->shn; i++) {
        adr[i] = 0;
        if (S[i].type != 8 && (S[i].off > len || S[i].size > len - S[i].off)) BAD("the driver file is cut off");
        if (S[i].type == 2) st = i;
        if (!(S[i].fl & 2)) continue;
        if (S[i].type == 8) { void *p = S[i].size < 0x100000 ? mget(S[i].size + 64) : 0; if (!p) BAD("not enough memory"); memset(p, 0, S[i].size + 64); adr[i] = ((unsigned long)p + 63) & ~63UL; }
        else adr[i] = (unsigned long)(o + S[i].off);
        if (S[i].al > 64 || (S[i].al && adr[i] % S[i].al)) BAD("the driver file has strange sections");
        if (S[i].fl & 4 && (adr[i] < ARC || adr[i] + S[i].size > ARC + 0x200000)) BAD("the driver code is not where it should be");
    }
    if (st < 0 || S[st].link >= h->shn) BAD("the driver file has no names");
    struct sym *Y = (struct sym *)(o + S[st].off); u32 ny = S[st].size / sizeof(struct sym), nl = S[S[st].link].size; const char *nm = (const char *)(o + S[S[st].link].off);
    if (!nl || nm[nl - 1]) BAD("the driver file is damaged");
    int have = 0, miss = 0;
    for (u32 i = 1; i < ny; i++) {
        if (Y[i].name >= nl) BAD("the driver file is damaged");
        const char *s = nm + Y[i].name;
        if (!Y[i].sec) {
            int k = 0; while (k < N_GIVE && osl_strcmp(give[k].name, s)) k++;
            if (k == N_GIVE) { ath_dbg("wl: unknown function %s", s); miss++; } else Y[i].val = (unsigned long)give[k].at;
        } else if (Y[i].sec < h->shn) {
            Y[i].val += adr[Y[i].sec];
            if (Y[i].info >> 4) for (int k = 0; k < N_WANT; k++) if (!osl_strcmp(want_[k].name, s)) { *want_[k].to = (void *)(unsigned long)Y[i].val; have++; }
        } else if (Y[i].sec != 0xFFF1) BAD("the driver file has strange names");
    }
    if (miss || have != N_WANT) BAD("another version of the driver");
    for (int i = 0; i < h->shn; i++) {
        if (S[i].type != 4) continue;
        int t = S[i].info;
        if (t >= h->shn) BAD("the driver file is damaged");
        if (!adr[t]) continue;
        struct rel *r = (struct rel *)(o + S[i].off);
        for (u32 n = S[i].size / sizeof(*r); n--; r++) {
            u32 sz = r->type == 1 ? 8 : 4;
            if (r->sym >= ny || r->off + sz > S[t].size) BAD("the driver file is damaged");
            u8 *p = (u8 *)adr[t] + r->off; s64 v = Y[r->sym].val + r->add;
            if (r->type == 1) { memcpy(p, &v, 8); continue; }
            if (r->type == 2 || r->type == 4) v -= (s64)(unsigned long)p;
            else if (r->type != 11 && r->type != 10) BAD("the driver file has strange links");
            if (r->type == 10 ? (u64)v >> 32 != 0 : v != (s32)v) BAD("the driver does not fit in memory here");
            s32 x = (s32)v; memcpy(p, &x, 4);
        }
    }
    return 1;
}
/* SHA-256: своя, модуль видит только функции ядра (общая — в ext.bin) */
static const u32 shk[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};
static u32 ror(u32 x, int n) { return x >> n | x << (32 - n); }
static void sha_block(u32 *h, const u8 *p)
{
    u32 w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, 32);
    for (int i = 0; i < 64; i++) {
        u32 a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + shk[i] + w[i];
        u32 b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        for (int k = 7; k; k--) v[k] = v[k - 1];
        v[4] += a; v[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}
static void sha_of(const u8 *p, u32 n, u8 *out)
{
    u32 h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 }, i = 0; u8 t[128]; u64 bits = (u64)n * 8;
    for (; i + 64 <= n; i += 64) sha_block(h, p + i);
    u32 r = n - i, m = r < 56 ? 64 : 128;
    memset(t, 0, 128); memcpy(t, p + i, r); t[r] = 0x80;
    for (int k = 0; k < 8; k++) t[m - 1 - k] = (u8)(bits >> (8 * k));
    sha_block(h, t); if (m == 128) sha_block(h, t + 64);
    for (int k = 0; k < 32; k++) out[k] = (u8)(h[k / 4] >> (24 - 8 * (k & 3)));
}
static const u8 want_sha[32] = { 0x5f,0x79,0x77,0x4d,0x5b,0xee,0xc8,0xf7,0x63,0x6b,0x59,0xc0,0xfb,0x07,0xa0,0x31,0x08,0xee,0xf1,0xe3,0xfd,0x32,0x45,0x63,0x8b,0x20,0x85,0x8c,0x71,0x41,0x44,0xbe };
u32 wl_code_end;
/* архив лежит по адресу gz. sha 0 — не сверять (только проверка на Mac) */
static const u8 *in_blob, *in_lic; static u32 blob_n, lic_n;
const char *wl_license(u32 *n) { *n = lic_n; return (const char *)in_lic; }
int wl_unpack(const u8 *gz, u32 n, int sha)
{
    in_blob = in_lic = 0; blob_n = lic_n = 0;
    u8 h[32], *t = (u8 *)ARC; u32 at = 10;
    heap_at = HEAP;                                 /* до распаковки: архив пока лежит в конце этой же памяти */
    if (sha) { sha_of(gz, n, h); if (osl_memcmp(h, want_sha, 32)) BAD("the file from Broadcom is damaged or is another version"); }
    if (n < 100 || gz[0] != 0x1F || gz[1] != 0x8B || gz[2] != 8) BAD("this is not a tar.gz file");
    if (gz[3] & 4) at += 2 + (gz[10] | gz[11] << 8);
    for (int b = 8; b <= 16; b <<= 1) if (gz[3] & b) { while (at < n && gz[at]) at++; at++; }
    if (gz[3] & 2) at += 2;
    if (at + 8 >= n) BAD("the file from Broadcom is cut off");
    int len = inflate(gz + at, n - at - 8, t, ARC_MAX);
    if (len < 1024 || (u32)len != get32(gz + n - 4)) BAD("the file from Broadcom can not be unpacked");
    for (u32 p = 0; p + 512 <= (u32)len && t[p]; ) {
        u32 sz = 0; for (int i = 124; i < 136 && t[p + i] >= '0' && t[p + i] <= '7'; i++) sz = sz * 8 + t[p + i] - '0';
        if (sz > (u32)len - p - 512) break;
        if (!osl_strncmp((char *)t + p, "lib/wlc_hybrid.o_shipped", 100)) {
            in_blob = t + p + 512; blob_n = sz;
        } else if (!osl_strncmp((char *)t + p, "lib/LICENSE.txt", 100)) { in_lic = t + p + 512; lic_n = sz; }
        p += 512 + ((sz + 511) & ~511u);
    }
    if (!in_blob) BAD("there is no driver in the file");
    return 1;
}
int wl_link(void)
{
    if (stage) return 1;
    if (!in_blob) return 0;
    memset(fl, 0, sizeof(fl)); heap_used = heap_n = heap_fail = 0; npk = tx_busy = 0; tims = 0;
    const u8 *b = in_blob; in_blob = 0;             /* связать можно один раз: файл правится на месте */
    if (!link_blob((u8 *)b, blob_n)) return 0;
    EXEC(ARC, 0x200000);                            /* код — в первых 2 МБ; остальному исполняться не разрешаем */
    stage = 1;
    return 1;
}
int wl_load(const u8 *gz, u32 n, int sha) { return wl_unpack(gz, n, sha) && wl_link(); }
int wl_supports(int dev) { return stage && W.chipmatch(0x14E4, dev); }

/* ---------- в закрытой части — кто-то один, и на большом стеке ---------- */
static volatile int lock;
static int enter(int wait) { for (int i = 0; __sync_lock_test_and_set(&lock, 1); i++) { if (i >= wait) return 0; MS(2); } return 1; }
static void leave(void) { __sync_lock_release(&lock); }
enum { D_ATTACH, D_POLL, D_CMD, D_SEND, D_DOWN };
static void scan_list(void)
{
    u32 max = 0x10000; u8 *b = mget(max);
    scan_end = 0; scanning = 0;
    if (!b) return;
    memset(b, 0, max); memcpy(b, &max, 4);
    int e = W.ioctl(wlc, 51, b, max, wlcif);        /* сколько места, версия, сколько сетей, сами сети */
    u32 at = 12, k = get32(b + 8);
    if (e) ath_dbg("wl: no list of networks (%d)", e);
    else for (; k && at + sizeof(struct bwfm_bss_info) <= max; k--) {
        u32 l = get32(b + at + 4);
        if (l < sizeof(struct bwfm_bss_info) || l > max - at) break;
        one_bss(b + at, l); at += l;
    }
    mput(b);
}
static int deep_wl(int op, int n, char *buf)
{
    op &= 0xFF;
    if (op == D_POLL) {
        static u32 seen;
        if (NOW() - seen > 1000) { seen = NOW(); if (cfg_rd(pa, 0) == 0xFFFFFFFF) { die("the card is gone"); link_down(); return 0; } }
        for (int i = 0; i < 8 && up; i++) {
            u8 want = 0;
            if (!resched) { W.isr(wlc, &want); if (!want) break; } else W.upd(wlc);
            u32 done[4] = { 0 };
            resched = W.dpc(wlc, 1, done);
            if (up && !resched) W.on(wlc);
        }
        timers();
        if (scan_end) scan_list();
        return 1;
    }
    if (op == D_CMD) return n == BWFM_C_UP ? wl_up(0) : W.ioctl(wlc, n, *(void **)buf, *(int *)(buf + 8), wlcif);
    if (op == D_SEND) return W.send(wlc, buf, wlcif);
    if (op == D_DOWN) { wl_down(0); return 1; }
    if (op == D_ATTACH) {
        u32 err = 0; void **a = (void **)buf;
        osh.pkttag = 1; osh.mmbus = 1;
        wlc = W.attach(&osh, 0x14E4, dev_id, 0, 0, &osh, a[0], 1, &osh, &err);          /* 1 — шина PCI */
        if (!wlc) { ath_dbg("wl: the driver from Broadcom refused this card (%d)", err); return 0; }
        if (!(wlcif = W.ifn(wlc, 0))) return 0;
        W.iov_setint(wlc, "scan_passive_time", 170); W.iov_setint(wlc, "qtxpower", 23 * 4); W.iov_setint(wlc, "vlan_mode", 0); W.set(wlc, BWFM_C_SET_INFRA, 1);
        return 1;
    }
    return 0;
}

/* ---------- нижняя половина для fullmac.inc ---------- */
static void poll(void)
{
    if (dead || stage != 2 || !enter(0)) return;
    DEEPLY(deep_wl, D_POLL, 0, 0);
    leave();
}
static int dcmd(int c, void *buf, int n, int back)
{
    struct { void *p; int n; } a = { buf, n };
    if (dead || !enter(1000)) return 0;
    cmd_err = DEEPLY(deep_wl, D_CMD, c, (char *)&a);
    leave();
    return cmd_err == 0;
}
static int scan_go(void)
{
    u8 any[36]; memset(any, 0, sizeof(any));        /* имя сети пустое — любые */
    c_int(BWFM_C_SET_PASSIVE_SCAN, 0);
    return dcmd(50, any, sizeof(any), 0);
}
static int eth_out(const u8 *da, const u8 *d, int n)
{
    for (int i = 0; (tx_stop || tx_busy >= 200) && !dead; i++) { if (i > 50) { n_drop++; return 0; } poll(); US(1000); }
    if (dead || !enter(500)) { n_drop++; return 0; }
    struct pk *p = pk_new(12 + n, 256);
    if (p) { memcpy(p->data, da, 6); memcpy(p->data + 6, R->mac, 6); memcpy(p->data + 12, d, n); p->tx = 1; tx_busy++; DEEPLY(deep_wl, D_SEND, 0, (char *)p); } else n_drop++;
    leave();
    return p != 0;
}
static void net_closed(void) { }
static void tx_wait(void) { for (int i = 0; i < 200 && tx_busy && !dead; i++) { poll(); US(1000); } for (int i = 0; i < 10; i++) { poll(); US(1000); } }
/* в рукопожатии надо повторить ровно те сведения о защите, что ушли роутеру при вступлении; их сочиняет закрытая часть — спросим */
static u8 my_rsn[64];
static void joined(void)
{
    static u8 b[600]; u32 n;
    R->rsn = 0; hush = 1;
    if (var_get("assoc_info", b, 12) && (n = get32(b)) > 4 && n < 516) {
        n -= 4; if (get32(b + 8) & 1) n = n > 6 ? n - 6 : 0;         /* переход с другого роутера той же сети: там ещё его адрес */
        if (var_get("assoc_req_ies", b, 512)) for (u32 i = 0; i + 2 <= n && i + 2 + b[i + 1] <= n; i += 2 + b[i + 1])
            if (b[i] == 48 && b[i + 1] >= 20 && b[i + 1] + 2u <= sizeof(my_rsn)) { memcpy(my_rsn, b + i, b[i + 1] + 2); R->rsn = my_rsn; break; }
    }
    hush = 0;
}

/* ---------- вход ---------- */
int wl_start(u32 where, u16 dev, void *regs, u8 *b1, u32 b1n, struct wradio *r, char *name)
{
    pa = where; dev_id = dev; R = r; bar1 = b1; bar1_n = b1n;
    if (stage == 2) {                               /* включить заново */
        if (enter(1000)) { DEEPLY(deep_wl, D_DOWN, 0, 0); leave(); }
        link = joining = scanning = scan_end = 0; q_w = q_r = 0;
        if (dead) return 0;
        return setup();
    }
    if (stage != 1) return 0;
    if (!W.chipmatch(0x14E4, dev)) { ath_dbg("wl: the driver from Broadcom does not know this card"); return 0; }
    if (!(qm = mget(Q_N * Q_SZ))) return 0;
    dead = up = link = joining = scanning = resched = scan_end = 0; q_w = q_r = 0;
    void *a[1] = { regs };
    if (!DEEPLY(deep_wl, D_ATTACH, 0, (char *)a)) { stage = 3; return 0; }              /* 3 — второй раз не пробуем: память уже потрачена */
    stage = 2;
    if (!setup()) return 0;
    r->tx = tx; r->rx = rx; r->channel = channel; r->key = key;
    ksprintf(name, "Broadcom %04x (wl)", dev);
    return 1;
}
int wl_stage(void) { return stage; }
int wl_state(u32 *o) { o[0] = n_rx + n_ev; o[1] = n_bad; o[2] = n_drop; o[3] = n_tx; return stage == 2 && !dead; }
void wl_info(void) { kprintf("  link %d, frames in %d, out %d (%d waiting), events %d, dropped %d, memory %d KB in %d pieces, refused %d%s\n", link, n_rx, n_tx, tx_busy, n_ev, n_drop, heap_used >> 10, heap_n, heap_fail, dead ? " - stopped" : ""); }
