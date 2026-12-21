/* ============================================================
   uhci.c — USB 1.1 на компьютерах с Intel (контроллер UHCI),
   в модуле /sys/ext.bin. (с 4.4)

   На платах Intel и VIA до 2010 года медленные устройства (мышь,
   клавиатура) обслуживает не OHCI, а UHCI. Таких контроллеров
   обычно 3–6 штук, по два порта у каждого.

   Устройство UHCI (регистры — порты ввода-вывода):
     "список кадров" — 1024 адреса; контроллер каждую миллисекунду
     берёт следующий и выполняет то, что там лежит:
       QH — голова очереди;
       TD — задание: SETUP / IN / OUT, не больше одного пакета.
   Выполнив задание, контроллер снимает бит "активно" и пишет,
   сколько байт прошло. Мы смотрим на это 100 раз в секунду.

   Мышь и клавиатура: TD "IN" висит в списке всегда; нет новостей —
   устройство отвечает NAK, и контроллер спросит снова.
   Флешка: команды SCSI, как в ehci.c (1 МБ/с — быстрее USB 1.1 не умеет).
   ============================================================ */
#include "runix.h"

struct utd { volatile u32 link, ctl, token, buf; u32 pad[4]; } __attribute__((aligned(16)));
struct uqh { volatile u32 head, elem; u32 pad[2]; } __attribute__((aligned(16)));

#define NTD   80                                     /* управление: до 16; флешка: три ряда по 21 (по очереди: QEMU помнит адреса заданий) */
#define UH_MAX 3                                     /* контроллеров с устройствами */
struct uhc {
    u32 frames[1024];                                /* выровнен на 4 КБ */
    struct uqh qint[4], qctl, qblk, qbin;                  /* как в Linux: у каждой точки своя очередь */
    struct utd td[NTD];
    u8 setup[16], data[4096];
    u8 pad[4096 - (7 * 16 + NTD * 32 + 16) % 4096];
};
static u8 *umem;
#define UM ((struct uhc *)umem)                      /* за xhci.c: 3 x 12 КБ (usb_mem, ehci.c) */
_Static_assert(sizeof(struct uhc) == 12288, "uhci: размер");
_Static_assert(0x14000 + UH_MAX * sizeof(struct uhc) <= 0x20000, "uhci: не влезает за xhci");

struct uhid { struct utd td; u8 buf[16]; struct uhc *h; int kind, mps, tog; };
static struct uhid hids[4];
static int nhc, nhids, next_addr = 1;

static struct uhc *H; static u16 io;                 /* с каким контроллером сейчас работаем */
static int dk_addr, dk_in, dk_out, dk_imps, dk_omps, dk_ti, dk_to, dk_ok;
static struct uhc *dk_h; static u16 dk_io;
static u32 dk_blocks, dk_tag;

static void wait_ms(int ms) { u32 t = timer_ticks() + (ms + 9) / 10 + 1; while (timer_ticks() < t) __asm__ volatile("hlt"); }

#define ACTIVE (1u << 23)
static void put_td(struct utd *t, struct utd *next, int pid, int addr, int ep, int tog, int low, const void *buf, int len)
{
    t->link = next ? (u32)(unsigned long)next | 4 : 1;             /* 4 — "сначала вглубь": весь список за один кадр */
    t->ctl = ACTIVE | 3u << 27 | (low ? 1u << 26 : 0) | (pid == 0x69 ? 1u << 29 : 0);   /* 3 попытки; короткий пакет — стоп */
    t->token = (u32)pid | addr << 8 | ep << 15 | (u32)tog << 19 | (u32)((len - 1) & 0x7FF) << 21;
    t->buf = (u32)(unsigned long)buf;
}
static int td_len(struct utd *t) { return ((t->ctl & 0x7FF) + 1) & 0x7FF; }

/* выполнить H->td[0..n-1]: 1 — хорошо, 0 — короткий ответ (тоже хорошо), -1 — ошибка; *done — сколько заданий прошло */
static int run_q(struct uqh *q, struct utd *T, int n, int *done, int ms)
{
    q->elem = (u32)(unsigned long)T;
    u32 until = timer_ticks() + ms / 10 + 2;
    int i = 0, r = -1;
    for (;;) {
        while (i < n && !(T[i].ctl & ACTIVE)) {
            if (T[i].ctl & 0x7E0000) goto out;                 /* ошибка: STALL, нет ответа... */
            u32 want = ((T[i].token >> 21) + 1) & 0x7FF;
            i++;
            if ((u32)td_len(&T[i - 1]) < want && (T[i - 1].token & 0xFF) == 0x69) { r = 0; goto out; }
        }
        if (i == n) { r = 1; break; }
        if ((int)(timer_ticks() - until) > 0) break;
        __asm__ volatile("pause");
    }
out:
    q->elem = 1;
    if (r != 1) wait_ms(2);                                        /* контроллер мог ещё держать задание */
    if (done) *done = i;
    return r;
}

static int run(int n, int *done, int ms) { return run_q(&H->qctl, H->td, n, done, ms); }

static int control(int addr, int low, int mps, u8 rt, u8 rq, u16 val, u16 idx, int len, void *out)
{
    u8 *s = H->setup;
    s[0] = rt; s[1] = rq; s[2] = val; s[3] = val >> 8; s[4] = idx; s[5] = idx >> 8; s[6] = len; s[7] = len >> 8;
    if (mps < 8) mps = 8;
    int n = 0, tog = 1;
    put_td(&H->td[n], &H->td[n + 1], 0x2D, addr, 0, 0, low, s, 8); n++;
    for (int o = 0; o < len; o += mps, tog ^= 1) {
        put_td(&H->td[n], &H->td[n + 1], 0x69, addr, 0, tog, low, H->data + o, len - o < mps ? len - o : mps); n++;
    }
    int nd = n;
    put_td(&H->td[n], 0, len ? 0xE1 : 0x69, addr, 0, 1, low, 0, 0); n++;
    int dn, r = run(n, &dn, 1000), got = 0;
    if (r < 0) return -1;
    for (int i = 1; i < nd && i < dn; i++) got += td_len(&H->td[i]);
    if (r == 0) {                                                  /* ответ короче — подтверждение отдельно */
        put_td(&H->td[0], 0, 0xE1, addr, 0, 1, low, 0, 0);
        if (run(1, 0, 500) < 0) return -1;
    }
    if (out && got) memcpy(out, H->data, got);
    return got;
}

/* ---------- флешка ---------- */
static int bulk(int in, u8 *buf, int len)                          /* до 4 КБ */
{
    H = dk_h; io = dk_io;
    static int flip;
    flip = (flip + 1) % 3;
    struct utd *T = H->td + 16 + flip * 21;
    int mps = in ? dk_imps : dk_omps, *tog = in ? &dk_ti : &dk_to, n = 0, dn;
    if (!in) memcpy(H->data, buf, len);
    for (int o = 0; o < len && n < 20; o += mps, n++) {
        put_td(&T[n], &T[n + 1], in ? 0x69 : 0xE1, dk_addr, in ? dk_in : dk_out, *tog ^ (n & 1), 0, H->data + o, len - o < mps ? len - o : mps);
    }
    T[n - 1].link = 1;
    int r = run_q(in ? &H->qbin : &H->qblk, T, n, &dn, 5000), got = 0;
    if (r < 0) {
        { char l[80]; ksprintf(l, "uhci bulk %s len %d: td %d/%d ctl %08x tok %08x", in ? "in" : "out", len, dn, n, T[dn < n ? dn : n - 1].ctl, T[dn < n ? dn : n - 1].token); klog(l); }
        control(dk_addr, 0, 64, 0x02, 1, 0, in ? dk_in | 0x80 : dk_out, 0, 0);   /* CLEAR_FEATURE(HALT) */
        *tog = 0;
        return -1;
    }
    for (int i = 0; i < dn; i++) got += td_len(&T[i]);
    *tog ^= dn & 1;
    if (in) memcpy(buf, H->data, got);
    return got;
}
static int scsi(const u8 *cb, int cblen, u8 *d, int len, int in)
{
    u8 cbw[31], csw[13];
    memset(cbw, 0, 31);
    u32 sig = 0x43425355, t = ++dk_tag, s2;
    memcpy(cbw, &sig, 4); memcpy(cbw + 4, &t, 4); memcpy(cbw + 8, &len, 4);
    cbw[12] = in ? 0x80 : 0; cbw[14] = cblen;
    memcpy(cbw + 15, cb, cblen);
    if (bulk(0, cbw, 31) != 31) return -1;
    for (int o = 0; o < len; ) {
        int part = len - o > 1280 ? 1280 : len - o, n = bulk(in, d + o, part);
        if (n <= 0) break;
        o += n;
        if (n < part) break;
    }
    if (bulk(1, csw, 13) != 13 && bulk(1, csw, 13) != 13) return -1;
    memcpy(&s2, csw, 4);
    return s2 == 0x53425355 ? csw[12] : -1;
}
int uhci_disk_rw(u32 lba, int count, void *buf, int write)
{
    u8 *p = buf;
    if (!dk_ok) return 0;
    while (count > 0) {
        int n = count > 32 ? 32 : count;
        u8 cb[10] = { write ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, n >> 8, n, 0 };
        if (scsi(cb, 10, p, n * 512, !write) != 0 && scsi(cb, 10, p, n * 512, !write) != 0) return 0;
        lba += n; count -= n; p += n * 512;
    }
    return 1;
}
u32 uhci_disk_sectors(void) { return dk_ok ? dk_blocks : 0; }

/* ---------- мышь, клавиатура, планшет ---------- */
static void hid_arm(struct uhid *u, int addr, int ep, int low)
{
    put_td(&u->td, 0, 0x69, addr, ep, u->tog, low, u->buf, u->mps);
    u->td.ctl &= ~(3u << 27 | 1u << 29);                           /* ждать без счёта попыток */
}
static void uhci_poll(void)                                        /* 100 раз в секунду, из прерывания таймера */
{
    for (int i = 0; i < nhids; i++) {
        struct uhid *u = &hids[i];
        u32 c = u->td.ctl, t = u->td.token;
        if (c & ACTIVE) continue;
        if (!(c & 0x7E0000)) {
            int n = td_len(&u->td);
            if (n > 0) { usb_hid_input(u->kind, u->buf, n); u->tog ^= 1; }
        } else if (c & 1u << 22) { if (u->mps) u->mps = 0; continue; }   /* STALL: устройство отказалось */
        if (!u->mps) continue;
        hid_arm(u, t >> 8 & 127, t >> 15 & 15, c >> 26 & 1);
        u->h->qint[i].elem = (u32)(unsigned long)&u->td;
    }
    usb_hid_tick();
}

static void port_device(int port, int low);
/* разветвитель (хаб): подать питание, сбросить порты по одному и настроить, что там */
static void hub(int a, int low, int mps)
{
    static int depth;
    u8 b[16];
    if (depth >= 3 || control(a, low, mps, 0xA0, 6, 0x2900, 0, 9, b) < 7) return;
    int n = b[2] > 8 ? 8 : b[2], pw = b[5] * 2 + 100;
    depth++;
    for (int p = 1; p <= n; p++) control(a, low, mps, 0x23, 3, 8, p, 0, 0);                /* питание */
    wait_ms(pw);
    for (int p = 1; p <= n; p++) {
        if (control(a, low, mps, 0xA3, 0, 0, p, 4, b) < 4 || !(b[0] & 1)) continue;
        control(a, low, mps, 0x23, 3, 4, p, 0, 0);                                         /* сброс порта */
        for (int i = 0; i < 20; i++) { wait_ms(10); if (control(a, low, mps, 0xA3, 0, 0, p, 4, b) == 4 && (b[2] & 16)) break; }
        control(a, low, mps, 0x23, 1, 20, p, 0, 0); control(a, low, mps, 0x23, 1, 16, p, 0, 0);
        wait_ms(20);
        if (b[0] & 2) port_device(p - 1, b[1] >> 1 & 1);
    }
    depth--;
}
static void port_device(int port, int low)
{
    static u8 d[256];
    if (control(0, low, 8, 0x80, 6, 0x0100, 0, 8, d) < 8 && control(0, low, 8, 0x80, 6, 0x0100, 0, 8, d) < 8) return;
    int mps0 = d[7] ? d[7] : 8, a = next_addr;
    if (control(0, low, mps0, 0x00, 5, a, 0, 0, 0) < 0) return;
    next_addr++;
    wait_ms(5);
    if (control(a, low, mps0, 0x80, 6, 0x0100, 0, 18, d) < 18) return;
    u16 vid = d[8] | d[9] << 8, pid = d[10] | d[11] << 8;
    int n = control(a, low, mps0, 0x80, 6, 0x0200, 0, 255, d), cfg = n > 5 ? d[5] : 1;
    int cls = 0, proto = 0, iface = 0, kind = 0, ep = 0, em = 8, bi = 0, bo = 0, bim = 64, bom = 64;
    for (int p = 0, cur = 0; n > 9 && p + 2 <= n && d[p]; p += d[p]) {
        if (d[p + 1] == 4) {                                       /* интерфейс: берём первый полезный */
            cur = 0;
            if (kind || (bi && bo)) continue;
            int k = d[p + 5] == 3 ? d[p + 7] == 1 ? 1 : d[p + 7] == 2 ? 2 : (vid == 0x80EE && pid == 0x0021) || vid == 0x0627 ? 3 : 0 : 0;   /* 3 — планшет VirtualBox и QEMU */
            if (!cls || k) { cls = d[p + 5]; proto = d[p + 7]; }
            if (k || d[p + 5] == 8) { kind = k; iface = d[p + 2]; cur = 1; }
        }
        if (d[p + 1] == 5 && cur) {
            int in = d[p + 2] & 0x80, ty = d[p + 3] & 3, m = d[p + 4] | d[p + 5] << 8;
            if (ty == 3 && in && !ep) { ep = d[p + 2] & 15; em = m; }
            if (ty == 2 && in) { bi = d[p + 2] & 15; bim = m; }
            if (ty == 2 && !in) { bo = d[p + 2] & 15; bom = m; }
        }
    }
    char l[100];
    ksprintf(l, "USB 1.1 (UHCI %d): port %d: %s-speed, ID %04x:%04x, class %d%s", nhc, port + 1, low ? "low" : "full", vid, pid, cls,
             kind == 1 ? ", keyboard" : kind ? ", mouse" : cls == 8 ? ", flash drive" : cls == 9 ? ", hub" : "");
    klog(l);
    usb_note(l);
    if (cls == 9) {
        control(a, low, mps0, 0x00, 9, cfg, 0, 0, 0);
        hub(a, low, mps0);
    } else if (kind && ep && nhids < 4) {
        control(a, low, mps0, 0x00, 9, cfg, 0, 0, 0);              /* SET_CONFIGURATION */
        if (kind != 3) control(a, low, mps0, 0x21, 0x0B, 0, iface, 0, 0);   /* SET_PROTOCOL: boot */
        control(a, low, mps0, 0x21, 0x0A, 0, iface, 0, 0);         /* SET_IDLE */
        struct uhid *u = &hids[nhids];
        u->h = H; u->kind = kind; u->mps = em > 16 ? 16 : em; u->tog = 0;
        hid_arm(u, a, ep, low);
        H->qint[nhids].elem = (u32)(unsigned long)&u->td;
        nhids++;
        usb_hid_found(kind);
    } else if (cls == 8 && proto == 0x50 && bi && bo && !dk_ok) {
        control(a, low, mps0, 0x00, 9, cfg, 0, 0, 0);
        dk_h = H; dk_io = io; dk_addr = a; dk_in = bi; dk_out = bo; dk_ti = dk_to = 0;
        dk_imps = bim > 64 || bim < 8 ? 64 : bim; dk_omps = bom > 64 || bom < 8 ? 64 : bom;
        u8 cb[10], c8[8];
        for (int i = 0; i < 10; i++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; wait_ms(50); }
        memset(cb, 0, 10); cb[0] = 0x25;
        if (scsi(cb, 10, c8, 8, 1) != 0 || ((u32)c8[4] << 24 | c8[5] << 16 | c8[6] << 8 | c8[7]) != 512) return;
        dk_blocks = ((u32)c8[0] << 24 | c8[1] << 16 | c8[2] << 8 | c8[3]) + 1;
        dk_ok = 1;
    }
}

/* Все контроллеры UHCI (после EHCI: он уже отдал медленные порты) */
void uhci_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    u32 pa;
    for (int k = 0; nhc < UH_MAX && (pa = pci_class_at(0x0C0300, k)) != 0; k++) {
        pci_cfg_w(pa, 4, pci_cfg_r(pa, 4) | 5);                    /* порты + bus master */
        io = pci_cfg_r(pa, 0x20) & 0xFFE0;
        if (!io) continue;
        int any = 0;
        for (int p = 0; p < 2; p++) if (inw(io + 0x10 + p * 2) & 1) any = 1;
        if (!any) continue;                                        /* пусто — не трогаем */
        pci_cfg_w(pa, 0xC0, 0x8F00);                               /* забрать у BIOS (он подделывал PS/2) */
        outw(io + 4, 0);
        outw(io, 4); wait_ms(50); outw(io, 0); wait_ms(10);        /* общий сброс шины */
        outw(io, 2);                                               /* сброс контроллера */
        for (int i = 0; i < 20 && (inw(io) & 2); i++) wait_ms(1);
        if (!umem) { umem = usb_mem(); umem += usb_low ? 0x14000 : 0x90000; }
        H = &UM[nhc];
        memset(H, 0, sizeof(*H));
        for (int i = 0; i < 4; i++) { H->qint[i].head = (u32)(unsigned long)(i < 3 ? &H->qint[i + 1] : &H->qctl) | 2; H->qint[i].elem = 1; }
        H->qctl.head = (u32)(unsigned long)&H->qblk | 2; H->qctl.elem = 1; H->qblk.head = (u32)(unsigned long)&H->qbin | 2; H->qblk.elem = 1; H->qbin.head = 1; H->qbin.elem = 1;
        for (int i = 0; i < 1024; i++) H->frames[i] = (u32)(unsigned long)(i % 8 ? &H->qctl : &H->qint[0]) | 2;   /* мышь и клавиатура — раз в 8 мс */
        outl(io + 8, (u32)(unsigned long)H->frames);
        outw(io + 6, 0);
        outb(io + 0x0C, 0x40);
        outw(io + 2, 0x3F);
        outw(io, 0xC1);                                            /* работать; пакеты до 64 байт */
        nhc++;
        for (int p = 0; p < 2; p++) {
            u16 pr = io + 0x10 + p * 2;
            if (!(inw(pr) & 1)) continue;
            wait_ms(100);
            outw(pr, 0x200); wait_ms(50); outw(pr, 0);             /* сброс порта */
            for (int i = 0; i < 10; i++) {
                wait_ms(10);
                u16 s = inw(pr);
                if (!(s & 1)) break;
                if (s & 0x0A) { outw(pr, s & 0x1F5 ? (s & 4) | 0x0A : 0x0A); continue; }   /* снять флажки "изменилось" */
                if (s & 4) break;
                outw(pr, 4);                                       /* включить */
            }
            u16 s = inw(pr);
            if ((s & 5) == 5) port_device(p, s >> 8 & 1);
        }
        outl(io + 8, (u32)(unsigned long)H->frames);
    }
    if (nhids) { if (!timer_hook2) timer_hook2 = uhci_poll; else timer_hook = uhci_poll; }   /* (второе место — если есть и xHCI) */
}
