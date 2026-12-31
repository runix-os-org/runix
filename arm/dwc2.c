/* ============================================================
   arm/dwc2.c — USB на Raspberry Pi 3 и Zero 2: контроллер DWC2.

   Встаёт на место ehci.c (те же функции), поэтому общий код ядра
   не меняется. Умеет: хабы (у Pi 3B все гнёзда — за хабом),
   клавиатуру, мышь, флешку. Опрашивает устройства своя задача "usb".
   Медленные устройства (клавиатуры, мыши) за быстрым хабом слушаем
   "раздельными" передачами (split): начало, потом — ответ.
   ============================================================ */
#include "runix.h"

static unsigned long B;
#define REG(o) (*(volatile u32 *)(B + (o)))
#define GAHBCFG 0x08
#define GUSBCFG 0x0C
#define GRSTCTL 0x10
#define GRXFSIZ 0x24
#define GNPTXFSIZ 0x28
#define HPTXFSIZ 0x100
#define HCFG  0x400
#define HFNUM 0x408
#define HPRT  0x440
#define CH(r) (0x500 + (r))
#define HCCHAR 0x00
#define HCSPLT 0x04
#define HCINT  0x08
#define HCINTMSK 0x0C
#define HCTSIZ 0x10
#define HCDMA  0x14
#define I_DONE 1u
#define I_HALT 2u
#define I_STALL 8u
#define I_NAK 16u
#define I_ACK 32u
#define I_NYET 64u
#define I_ERR (4u | 128u | 256u | 1024u)

#define T_CTRL 0
#define T_BULK 2
#define T_INTR 3
struct udev { int addr, speed, mps, hub, hport; };             /* speed: 0 быстрый, 1 полный, 2 медленный; hub/hport — быстрый хаб над ним */
struct hidp { struct udev d; int kind, ep, mps, pid, iface, bad, ctl; u32 next; int every; };
static struct hidp hids[8];
static int nhid, next_addr = 1, ndev, busy_lock;
static char info[160] = "";
static u8 dma[4096 + 64] __attribute__((aligned(64)));
static u8 data[512] __attribute__((aligned(64)));
static int disk_ok; static u32 blocks, tag; static struct udev dsk; static int d_in, d_out, d_in_mps, d_out_mps, d_in_pid, d_out_pid;

static void us(int n) { for (int i = 0; i < n; i++) inb(0x80); }
static void lock(void)
{
    for (;;) { unsigned long f = arm_irq_save(); int got = !busy_lock; if (got) busy_lock = 1; if (f) irq_on(); if (got) return; sleep_ms(10); }
}
static void unlock(void) { busy_lock = 0; }

/* Одна попытка на канале 0: вернёт HCINT (0 — время вышло) */
static u32 go(const struct udev *d, int ep, int in, int type, int pid, int len, int pkts, u32 split)
{
    REG(CH(HCINTMSK)) = 0;
    REG(CH(HCINT)) = 0xFFFFFFFF;
    REG(CH(HCSPLT)) = split;
    REG(CH(HCTSIZ)) = (u32)len | (u32)pkts << 19 | (u32)pid << 29;
    REG(CH(HCDMA)) = (u32)(unsigned long)dma | arm_bus;
    arm_barrier();
    u32 c = (u32)d->mps & 0x7FF;
    if (type != T_CTRL) c = (type == T_BULK ? (in ? d_in_mps : d_out_mps) : d->mps) & 0x7FF;
    c |= (u32)ep << 11 | (in ? 1u << 15 : 0) | (d->speed == 2 ? 1u << 17 : 0) | (u32)type << 18 | 1u << 20 | (u32)d->addr << 22;
    if (!(REG(HFNUM) & 1)) c |= 1u << 29;                      /* нечётный кадр следующим */
    REG(CH(HCCHAR)) = c | 1u << 31;
    u32 v = 0;
    int lim = type == T_INTR ? 4000 : 500000;
    for (int i = 0; i < lim; i++) { v = REG(CH(HCINT)); if (v & I_HALT) return v; us(1); }
    REG(CH(HCCHAR)) = REG(CH(HCCHAR)) | 1u << 30 | 1u << 31;    /* остановить канал */
    for (int i = 0; i < 2000 && !(REG(CH(HCINT)) & I_HALT); i++) us(1);
    return 0;
}
/* Передача. Сколько байт; -1 ошибка, -2 STALL, -3 "данных нет" (только T_INTR) */
static int xfer(const struct udev *d, int ep, int in, int type, int *pid, void *buf, int len, int mps)
{
    int done = 0, errs = 0, naks = 0;
    int split = d->speed && d->hub;
    u32 sp = split ? 1u << 31 | 3u << 14 | (u32)d->hub << 7 | (u32)d->hport : 0;
    do {
        int n = len - done, pk;
        if (split) { if (n > mps) n = mps; pk = 1; }
        else { if (n > 4096) n = 4096; pk = n ? (n + mps - 1) / mps : 1; }
        int ask = in && !split ? pk * mps : n;                 /* приём — целыми пакетами */
        if (ask > 4096) ask = n;
        if (!in && n) memcpy(dma, (u8 *)buf + done, n);
        arm_dma_clean(dma, sizeof(dma));
        u32 v;
        if (split && type == T_INTR) { for (int i = 0; i < 2000 && (REG(HFNUM) & 7) != 7; i++) us(1); }   /* начало — в нулевом микрокадре */
        v = go(d, ep, in, type, *pid, ask, pk, sp);
        if (split && (v & I_ACK) && !(v & (I_ERR | I_STALL | I_NAK))) {       /* хаб принял — спрашиваем ответ */
            int u0 = REG(HFNUM) & 0x3FFF;
            for (int i = 0; i < 2000 && (((REG(HFNUM) & 0x3FFF) - u0) & 0x3FFF) < 2; i++) us(1);
            for (int k = 0; k < (type == T_INTR ? 4 : 200); k++) { v = go(d, ep, in, type, *pid, ask, pk, sp | 1u << 16); if (!(v & I_NYET) || (v & I_DONE)) break; }
            if (type == T_INTR && (v & I_NYET) && !(v & I_DONE)) return -3;
        }
        if (v & I_STALL) return -2;
        if (!(v & I_DONE)) {
            if (v & I_NAK) { if (type == T_INTR) return -3; if (++naks > 3000) return -1; us(100); continue; }
            if (++errs > 3) return -1;
            us(500);
            continue;
        }
        errs = 0;
        u32 ts = REG(CH(HCTSIZ));
        int left = ts & 0x7FFFF, got = in ? ask - left : n;
        if (split) *pid = *pid == 3 || *pid == 0 ? 2 : 0;      /* DATA0 <-> DATA1 */
        else *pid = ts >> 29 & 3;
        if (in && got > 0) { if (got > n) got = n; arm_dma_inval(dma, got); memcpy((u8 *)buf + done, dma, got); }
        done += got;
        if (in && got < n) break;
    } while (done < len);
    return done;
}
static int control(const struct udev *d, u8 rt, u8 req, u16 val, u16 idx, int len, void *buf)
{
    u8 s[8] = { rt, req, val, val >> 8, idx, idx >> 8, len, len >> 8 };
    int in = rt & 0x80, pid = 3, r;
    if (xfer(d, 0, 0, T_CTRL, &pid, s, 8, d->mps) != 8) return -1;
    pid = 2;
    r = len ? xfer(d, 0, in != 0, T_CTRL, &pid, buf, len, d->mps) : 0;
    if (r < 0) return r;
    pid = 2;
    int z = xfer(d, 0, len && in ? 0 : 1, T_CTRL, &pid, s, 0, d->mps);
    return z < 0 ? z : r;
}

/* ---------- флешка: команда — данные — ответ ---------- */
static int scsi(const u8 *cb, int cblen, u8 *buf, int len, int in)
{
    u8 w[31]; memset(w, 0, 31);
    w[0] = 'U'; w[1] = 'S'; w[2] = 'B'; w[3] = 'C'; tag++; memcpy(w + 4, &tag, 4); memcpy(w + 8, &len, 4);
    w[12] = in ? 0x80 : 0; w[14] = cblen; memcpy(w + 15, cb, cblen);
    if (xfer(&dsk, d_out, 0, T_BULK, &d_out_pid, w, 31, d_out_mps) != 31) return -1;
    if (len) {
        int r = in ? xfer(&dsk, d_in, 1, T_BULK, &d_in_pid, buf, len, d_in_mps) : xfer(&dsk, d_out, 0, T_BULK, &d_out_pid, buf, len, d_out_mps);
        if (r == -2) { control(&dsk, 2, 1, 0, in ? d_in | 0x80 : d_out, 0, 0); if (in) d_in_pid = 0; else d_out_pid = 0; }
        else if (r < 0) return -1;
    }
    u8 st[13];
    int r = xfer(&dsk, d_in, 1, T_BULK, &d_in_pid, st, 13, d_in_mps);
    if (r == -2) { control(&dsk, 2, 1, 0, d_in | 0x80, 0, 0); d_in_pid = 0; r = xfer(&dsk, d_in, 1, T_BULK, &d_in_pid, st, 13, d_in_mps); }
    return r == 13 && !memcmp(st, "USBS", 4) ? st[12] : -1;
}
static int disk_rw(u32 lba, int count, void *buf, int write)
{
    u8 *p = buf;
    int ok = 1;
    lock();
    while (count > 0 && ok) {
        int n = count > 64 ? 64 : count;
        u8 cb[10] = { write ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, n >> 8, n, 0 };
        if (scsi(cb, 10, p, n * 512, !write) != 0 && scsi(cb, 10, p, n * 512, !write) != 0) ok = 0;
        lba += n; count -= n; p += n * 512;
    }
    unlock();
    return ok;
}
int ehci_disk_present(void) { return disk_ok; }
u32 ehci_disk_sectors(void) { return blocks; }
int ehci_disk_read(u32 lba, int count, void *buf) { return disk_ok && disk_rw(lba, count, buf, 0); }
int ehci_disk_write(u32 lba, int count, const void *buf) { return disk_ok && disk_rw(lba, count, (void *)buf, 1); }
const char *ehci_info(void) { return info; }

/* ---------- знакомство с устройством ---------- */
static void enumerate(int speed, int hub, int hport, int depth);
static void add_info(const char *s) { int l = strlen(info), n = strlen(s); if (l + n + 3 < (int)sizeof(info)) { if (l) { memcpy(info + l, ", ", 2); l += 2; } memcpy(info + l, s, n + 1); } }
static void hub_setup(struct udev *d, int depth)
{
    u8 h[16];
    if (control(d, 0xA0, 6, 0x2900, 0, 8, h) < 7) return;
    int ports = h[2];
    for (int p = 1; p <= ports; p++) control(d, 0x23, 3, 8, p, 0, 0);          /* питание портов */
    sleep_ms(h[5] * 2 + 100);
    for (int p = 1; p <= ports; p++) {
        u8 st[4];
        if (control(d, 0xA3, 0, 0, p, 4, st) < 4 || !(st[0] & 1)) continue;
        control(d, 0x23, 3, 4, p, 0, 0);                                     /* сброс порта */
        int ok = 0;
        for (int i = 0; i < 50 && !ok; i++) { sleep_ms(10); if (control(d, 0xA3, 0, 0, p, 4, st) == 4 && (st[2] & 0x10)) ok = 1; }
        if (!ok || !(st[0] & 2)) continue;
        control(d, 0x23, 1, 20, p, 0, 0);
        sleep_ms(20);
        int sp = st[1] & 2 ? 2 : st[1] & 4 ? 0 : 1;
        enumerate(sp, d->speed == 0 ? d->addr : d->hub, d->speed == 0 ? p : d->hport, depth + 1);
    }
}
static void enumerate(int speed, int hub, int hport, int depth)
{
    if (next_addr > 100 || depth > 5) return;
    struct udev d = { 0, speed, speed == 0 ? 64 : 8, hub, hport };
    if (control(&d, 0x80, 6, 0x0100, 0, 8, data) < 8) { klog("USB: a device does not answer"); return; }
    int mps0 = data[7] ? data[7] : 8, addr = next_addr++;
    if (control(&d, 0, 5, addr, 0, 0, 0) < 0) return;
    sleep_ms(10);
    d.addr = addr; d.mps = mps0;
    if (control(&d, 0x80, 6, 0x0100, 0, 18, data) < 18) return;
    int vid = data[8] | data[9] << 8, pid = data[10] | data[11] << 8, cls = data[4];
    { char l[90]; ksprintf(l, "USB: device %04x:%04x class %d, %s speed, address %d", vid, pid, cls, speed == 0 ? "high" : speed == 1 ? "full" : "low", addr); klog(l); }
    ndev++;
    int n = control(&d, 0x80, 6, 0x0200, 0, 9, data);
    if (n < 9) return;
    int tl = data[2] | data[3] << 8; if (tl > (int)sizeof(data)) tl = sizeof(data);
    n = control(&d, 0x80, 6, 0x0200, 0, tl, data);
    if (n < 9 || control(&d, 0, 9, data[5], 0, 0, 0) < 0) return;
    if (cls == 9) { add_info("hub"); hub_setup(&d, depth); return; }
    int ic = 0, sub = 0, proto = 0, iface = 0, in = 0, out = 0, im = 0, om = 0;
    static u8 cf[512]; memcpy(cf, data, n);
    for (int p = 0; p + 2 <= n && cf[p]; p += cf[p]) {
        if (cf[p + 1] == 4) { iface = cf[p + 2]; ic = cf[p + 5]; sub = cf[p + 6]; proto = cf[p + 7]; in = out = 0; }
        if (cf[p + 1] != 5 || p + 7 > n) continue;
        int ep = cf[p + 2], ty = cf[p + 3] & 3, m = (cf[p + 4] | cf[p + 5] << 8) & 0x7FF;
        int tablet = (vid == 0x0627 && pid == 0x0001 && proto == 0);          /* планшет QEMU */
        if (ic == 3 && ty == 3 && (ep & 0x80) && !in && nhid < 8 && (proto == 1 || proto == 2 || tablet)) {
            in = ep;
            if (!tablet) control(&d, 0x21, 0x0B, 0, iface, 0, 0);              /* простой протокол (boot) */
            control(&d, 0x21, 0x0A, 0, iface, 0, 0);
            struct hidp *h = &hids[nhid++];
            memset(h, 0, sizeof(*h));
            h->d = d; h->kind = tablet ? 3 : proto; h->ep = ep & 15; h->mps = m; h->iface = iface;
            h->every = 1;
            add_info(proto == 1 ? "keyboard" : "mouse");
        }
        if (ic == 8 && proto == 0x50 && ty == 2 && !disk_ok) {
            if (ep & 0x80) { in = ep & 15; im = m; } else { out = ep & 15; om = m; }
            if (in && out) {
                dsk = d; d_in = in; d_out = out; d_in_mps = im; d_out_mps = om; d_in_pid = d_out_pid = 0;
                u8 cb[10], r[36];
                for (int k = 0; k < 10; k++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; memset(cb, 0, 10); cb[0] = 3; cb[4] = 18; scsi(cb, 6, r, 18, 1); sleep_ms(100); }
                memset(cb, 0, 10); cb[0] = 0x25;
                if (scsi(cb, 10, r, 8, 1) == 0 && r[6] == 2 && !r[7]) { blocks = ((u32)r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3]) + 1; disk_ok = 1; char l[40]; ksprintf(l, "flash drive %u MB", blocks / 2048); add_info(l); }
            }
        }
    }
    (void)sub;
}

void usb_poll(void);                                           /* usb.c: автоповтор клавиши */
static void usb_task(void)
{
    static u8 r[64] __attribute__((aligned(64)));
    for (;;) {
        for (int i = 0; i < nhid; i++) {
            struct hidp *h = &hids[i];
            struct udev d = h->d;
            int want = h->mps > 64 ? 64 : h->mps, n;
            lock();
            if (h->ctl) n = control(&d, 0xA1, 1, 0x0100, h->iface, 8, r);     /* запасной путь: спросить отчёт напрямую */
            else { d.mps = h->mps; n = xfer(&d, h->ep, 1, T_INTR, &h->pid, r, want, h->mps); }
            unlock();
            if (n > 0) { h->bad = 0; unsigned long f = arm_irq_save(); usb_hid_input(h->kind, r, n); if (f) irq_on(); }
            else if (n == -2) { lock(); control(&h->d, 2, 1, 0, h->ep | 0x80, 0, 0); unlock(); h->pid = 0; }
            else if (n == -1 && ++h->bad > 20 && h->kind == 1 && !h->ctl) { h->ctl = 1; klog("USB: keyboard - switched to direct reports"); }
        }
        { unsigned long f = arm_irq_save(); usb_poll(); if (f) irq_on(); }
        sleep_ms(10);
    }
}

int ehci_init(void)
{
    if (arm_board > 3) return 0;                              /* у Pi 4 и 5 другой контроллер (xHCI) */
    u32 v[2] = { 3, 3 };
    int arm_prop(u32 tag, u32 *v, int in, int total);
    arm_prop(0x28001, v, 2, 2);                                /* прошивка: включить питание USB */
    B = arm_periph + 0x980000;
    if ((REG(0x40) & 0xFFFF0000u) != 0x4F540000u) { klog("USB: no DWC2 controller"); return 0; }
    REG(GAHBCFG) = 0;
    for (int i = 0; i < 10000 && !(REG(GRSTCTL) & 1u << 31); i++) us(1);
    REG(GRSTCTL) = 1;
    for (int i = 0; i < 100000 && (REG(GRSTCTL) & 1); i++) us(1);
    sleep_ms(100);
    REG(GUSBCFG) = (REG(GUSBCFG) & ~(1u << 30 | 1u << 4 | 1u << 3)) | 1u << 29 | 1u << 3;   /* хост, UTMI+, 8 бит */
    REG(GUSBCFG) &= ~(1u << 4 | 1u << 3 | 1u << 17 | 1u << 19);
    sleep_ms(50);
    REG(0xE00) = 0;
    REG(HCFG) = REG(HCFG) & ~7u;
    REG(GRXFSIZ) = 1024; REG(GNPTXFSIZ) = 1024u << 16 | 1024; REG(HPTXFSIZ) = 1024u << 16 | 2048;
    REG(GRSTCTL) = 0x10 << 6 | 1 << 5; for (int i = 0; i < 10000 && (REG(GRSTCTL) & 1 << 5); i++) us(1);
    REG(GRSTCTL) = 1 << 4; for (int i = 0; i < 10000 && (REG(GRSTCTL) & 1 << 4); i++) us(1);
    REG(GAHBCFG) = 1u << 5 | 1u << 4;                          /* сам ходит в память (DMA), ждать записи */
#define PW (~(1u << 1 | 1u << 2 | 1u << 3 | 1u << 5))          /* эти биты порта сбрасываются записью 1 */
    REG(HPRT) = (REG(HPRT) & PW) | 1u << 12;                   /* питание порта */
    int on = 0;
    for (int i = 0; i < 50 && !on; i++) { sleep_ms(10); on = REG(HPRT) & 1; }
    if (!on) { memcpy(info, "DWC2, nothing plugged in", 25); return 1; }
    sleep_ms(100);
    REG(HPRT) = (REG(HPRT) & PW) | 1u << 8; sleep_ms(60);
    REG(HPRT) = REG(HPRT) & PW & ~(1u << 8); sleep_ms(30);
    memcpy(info, "DWC2", 5);
    enumerate(REG(HPRT) >> 17 & 3, 0, 0, 0);
    { char l[200]; ksprintf(l, "USB: %s", info); klog(l); }
    if (nhid) { arm_usb_hid = 1; task_create("usb", usb_task); }
    return 1;
}

/* ---------- шины PCI у Raspberry Pi здесь нет: сетевая карта ПК (rtl.c) просто не найдётся ---------- */
u32  pci_cfg_r(u32 pa, int r)        { (void)pa; (void)r; return 0xFFFFFFFFu; }
void pci_cfg_w(u32 pa, int r, u32 v) { (void)pa; (void)r; (void)v; }
u32  pci_class_at(u32 cls, int n)    { (void)cls; (void)n; return 0; }

int usb_low = 0;                        /* память USB своя (см. выше): буквы страниц браузера не трогаем */
u8 *usb_mem(void) { return 0; }         /* (4.7) память камеры и сети по USB: на Raspberry их пока нет */
void ehci_rescan(void) { }
