/* ============================================================
   arm/xhci.c — USB на Raspberry Pi 4 и 5. На месте xhci.c (те же функции).

   Pi 4: чип VL805 на шине PCIe, все обычные гнёзда — за его хабом.
   Pi 5: чип RP1 (тоже PCIe), в нём два контроллера xHCI (DWC3).
   Поэтому, в отличие от драйвера для ПК: хабы, два контроллера сразу
   и вся общая с контроллером память — без кэша (на Pi устройства кэш
   процессора не видят): 2 МБ по адресу NC_MEM.
   Порядок запуска PCIe — как в Linux (pcie-brcmstb.c).
   XHCI_TEST — сборка для ПК: проверить драйвер и хабы в QEMU.
   ============================================================ */
#include "runix.h"

#define NC_MEM 0x8C00000                                 /* 140 МБ: сразу за модулем ext */
#define VA_PCI 0x80000000u                               /* сюда hal.c отображает окно PCIe */
#define RING 64
struct trb { volatile u32 p0, p1, status, ctrl; };
struct ring { struct trb t[RING] __attribute__((aligned(1024))); int idx, cycle; };
struct done { volatile int ready, code, residue; volatile u32 slot_id; };
struct xdev;
struct ctl {                                             /* один контроллер */
    struct ring cmd;
    struct trb ev[RING] __attribute__((aligned(1024)));
    u32 dcbaa[64] __attribute__((aligned(256))), scratch[64] __attribute__((aligned(256)));
    u32 erst[4] __attribute__((aligned(64)));
    u8 pages[32][4096] __attribute__((aligned(4096)));
    struct done cmd_done, xd[32][32];
    u32 cap, op, rt, db;
    int ev_idx, ev_cycle, csz, ports;
};
#define MAXEP 4
struct xep { int dci, type, mps, ival, iface, kind; struct ring r; u8 buf[64] __attribute__((aligned(64))); };
struct xdev {
    struct ctl *c; struct xdev *up;
    int slot, rport, speed, mps0, depth, hport, tt_slot, tt_port, hub_ports, nep, kbd_seen;
    u32 route;
    u8 in_ctx[33 * 64] __attribute__((aligned(4096)));
    u8 out_ctx[32 * 64] __attribute__((aligned(4096)));
    struct ring ep0;
    struct xep ep[MAXEP];
};
#define MAXDEV 14
struct nc { struct ctl c[2]; struct xdev d[MAXDEV]; u8 data[512] __attribute__((aligned(64))), bbuf[16384] __attribute__((aligned(4096))); };
#define NC ((struct nc *)NC_MEM)
_Static_assert(sizeof(struct nc) <= 0x200000, "xhci: память без кэша — 2 МБ");
static int nctl, ndevs, nhids, started;
static u32 dma_hi;                                       /* старшие 32 бита адреса памяти, как её видит устройство */
static char info[200];

static u32 r32(u32 a) { return *(volatile u32 *)(unsigned long)a; }
static void w32(u32 a, u32 v) { __asm__ volatile("" ::: "memory"); arm_wmb(); *(volatile u32 *)(unsigned long)a = v; }
static void wait_ms(int ms) { u32 t = timer_ticks() + (ms + 9) / 10 + 1; while (timer_ticks() < t) sleep_ms(10); }
static void add_info(const char *s) { int l = strlen(info), n = strlen(s); if (l + n + 3 < (int)sizeof(info)) { if (l) { memcpy(info + l, ", ", 2); l += 2; } memcpy(info + l, s, n + 1); } }

static void ring_init(struct ring *r)
{
    memset(r, 0, sizeof(*r));
    r->cycle = 1;
    struct trb *l = &r->t[RING - 1];
    l->p0 = (u32)(unsigned long)&r->t[0]; l->p1 = dma_hi; l->ctrl = 6u << 10 | 2;
}
static void ring_put(struct ring *r, u32 p0, u32 p1, u32 status, u32 ctrl)
{
    struct trb *t = &r->t[r->idx];
    t->p0 = p0; t->p1 = p1; t->status = status;
    arm_wmb();
    t->ctrl = (ctrl & ~1u) | (u32)r->cycle;
    if (++r->idx == RING - 1) {
        struct trb *l = &r->t[RING - 1];
        arm_wmb();
        l->ctrl = (l->ctrl & ~1u) | (u32)r->cycle;
        r->idx = 0; r->cycle ^= 1;
    }
}
static void ring_buf(struct ring *r, const void *p, u32 len, u32 ctrl) { ring_put(r, (u32)(unsigned long)p, dma_hi, len, ctrl); }

static void hid_event(struct ctl *c, int slot, int dci, int code, int residue);
static void process_events(struct ctl *c)
{
    for (;;) {
        struct trb *e = &c->ev[c->ev_idx];
        u32 ctrl = e->ctrl;
        if ((int)(ctrl & 1) != c->ev_cycle) break;
        arm_wmb();
        int type = ctrl >> 10 & 63, code = e->status >> 24;
        if (type == 33) { c->cmd_done.code = code; c->cmd_done.slot_id = ctrl >> 24; c->cmd_done.ready = 1; }
        if (type == 32) {
            int slot = ctrl >> 24, dci = ctrl >> 16 & 31;
            if (slot < 32) {
                struct done *d = &c->xd[slot][dci];
                d->code = code; d->residue = e->status & 0xFFFFFF; d->ready = 1;
                hid_event(c, slot, dci, code, d->residue);
            }
        }
        if (++c->ev_idx == RING) { c->ev_idx = 0; c->ev_cycle ^= 1; }
        w32(c->rt + 0x38, (u32)(unsigned long)&c->ev[c->ev_idx] | 8); w32(c->rt + 0x3C, dma_hi);
    }
}
static int wait_done(struct ctl *c, struct done *d, int ms)
{
    u32 until = timer_ticks() + (ms + 9) / 10 + 1;
    while (!d->ready && timer_ticks() < until) {
        unsigned long f = arm_irq_save(); process_events(c); if (f) irq_on();
        arm_relax();
    }
    return d->ready ? d->code : -1;
}
static int command(struct ctl *c, const void *p, u32 ctrl)
{
    c->cmd_done.ready = 0;
    ring_put(&c->cmd, (u32)(unsigned long)p, p ? dma_hi : 0, 0, ctrl);
    w32(c->db, 0);
    return wait_done(c, &c->cmd_done, 1000);
}
/* Точка остановилась (STALL или сбой): сбросить её и начать кольцо заново */
static void recover(struct xdev *d, int dci, struct ring *r)
{
    command(d->c, 0, 14u << 10 | (u32)dci << 16 | (u32)d->slot << 24);
    ring_init(r);
    d->c->cmd_done.ready = 0;
    ring_put(&d->c->cmd, (u32)(unsigned long)&r->t[0] | 1, dma_hi, 0, 16u << 10 | (u32)dci << 16 | (u32)d->slot << 24);
    w32(d->c->db, 0);
    wait_done(d->c, &d->c->cmd_done, 1000);
}
static int control(struct xdev *d, u8 rt8, u8 req, u16 val, u16 idx, int len, void *buf)
{
    u8 *data = NC->data;
    int in = rt8 & 0x80;
    struct done *w = &d->c->xd[d->slot][1];
    if (!in && len) memcpy(data, buf, len);
    w->ready = 0;
    ring_put(&d->ep0, rt8 | req << 8 | (u32)val << 16, idx | (u32)len << 16, 8, 2u << 10 | 1u << 6 | (len ? (in ? 3u : 2u) << 16 : 0));
    if (len) ring_buf(&d->ep0, data, len, 3u << 10 | (in ? 1u << 16 : 0));
    ring_put(&d->ep0, 0, 0, 0, 4u << 10 | 1u << 5 | (len && in ? 0 : 1u << 16));
    w32(d->c->db + d->slot * 4, 1);
    int c = wait_done(d->c, w, 1000);
    if (c != 1 && c != 13) { recover(d, 1, &d->ep0); return -1; }
    if (len && in) memcpy(buf, data, len);
    return len;
}
static u32 *ictx(struct xdev *d, int i) { return (u32 *)(d->in_ctx + i * d->c->csz); }
static void slot_ctx(struct xdev *d, u32 *s, int last)
{
    s[0] = d->route | (u32)d->speed << 20 | (d->hub_ports ? 1u << 26 : 0) | (u32)last << 27;
    s[1] = (u32)d->rport << 16 | (u32)d->hub_ports << 24;
    s[2] = d->tt_slot | (u32)d->tt_port << 8;
}
static int address_device(struct xdev *d)
{
    memset(d->in_ctx, 0, sizeof(d->in_ctx)); memset(d->out_ctx, 0, sizeof(d->out_ctx));
    ring_init(&d->ep0);
    ictx(d, 0)[1] = 3;
    slot_ctx(d, ictx(d, 1), 1);
    u32 *e = ictx(d, 2);
    e[1] = 3u << 1 | 4u << 3 | (u32)d->mps0 << 16;
    e[2] = (u32)(unsigned long)&d->ep0.t[0] | 1; e[3] = dma_hi; e[4] = 8;
    d->c->dcbaa[d->slot * 2] = (u32)(unsigned long)d->out_ctx; d->c->dcbaa[d->slot * 2 + 1] = dma_hi;
    return command(d->c, d->in_ctx, 11u << 10 | (u32)d->slot << 24) == 1;
}
static int configure(struct xdev *d)                     /* точки устройства; у хаба — только "я хаб" */
{
    memset(d->in_ctx, 0, sizeof(d->in_ctx));
    u32 add = 1; int last = 1;
    for (int i = 0; i < d->nep; i++) {
        struct xep *p = &d->ep[i];
        if (p->dci > last) last = p->dci;
        add |= 1u << p->dci;
        ring_init(&p->r);
        u32 *e = ictx(d, p->dci + 1);
        e[0] = (u32)p->ival << 16;
        e[1] = 3u << 1 | (u32)p->type << 3 | (u32)p->mps << 16;
        e[2] = (u32)(unsigned long)&p->r.t[0] | 1; e[3] = dma_hi;
        e[4] = p->type == 7 ? (u32)p->mps | (u32)p->mps << 16 : 1024;
    }
    ictx(d, 0)[1] = add;
    slot_ctx(d, ictx(d, 1), last);
    return command(d->c, d->in_ctx, 12u << 10 | (u32)d->slot << 24) == 1;
}

/* ---------- флешка ---------- */
static struct xdev *disk; static struct xep *d_in, *d_out;
static u32 blocks, tag;
static int bulk(int in, void *buf, int len)
{
    struct xep *p = in ? d_in : d_out;
    struct done *w = &disk->c->xd[disk->slot][p->dci];
    if (!in && len) memcpy(NC->bbuf, buf, len);
    w->ready = 0;
    ring_buf(&p->r, NC->bbuf, len, 1u << 10 | 1u << 5 | 1u << 2);
    w32(disk->c->db + disk->slot * 4, p->dci);
    int c = wait_done(disk->c, w, 5000);
    if (c != 1 && c != 13) { recover(disk, p->dci, &p->r); control(disk, 2, 1, 0, (p->dci >> 1) | (in ? 0x80 : 0), 0, 0); return -1; }
    int got = len - w->residue;
    if (in && got > 0) memcpy(buf, NC->bbuf, got);
    return got;
}
static int scsi(const u8 *cb, int cblen, u8 *data, int len, int in)
{
    u8 w[31], s[13];
    memset(w, 0, 31); memcpy(w, "USBC", 4); tag++; memcpy(w + 4, &tag, 4); memcpy(w + 8, &len, 4);
    w[12] = in ? 0x80 : 0; w[14] = cblen; memcpy(w + 15, cb, cblen);
    if (bulk(0, w, 31) != 31) return -1;
    for (int done = 0; done < len; ) {
        int part = len - done > 16384 ? 16384 : len - done, n = bulk(in, data + done, part);
        if (n <= 0) break;
        done += n;
        if (n < part) break;
    }
    if (bulk(1, s, 13) != 13 && bulk(1, s, 13) != 13) return -1;
    return memcmp(s, "USBS", 4) ? -1 : s[12];
}
static int disk_rw(u32 lba, int count, void *buf, int write)
{
    u8 *p = buf;
    while (count > 0) {
        int n = count > 32 ? 32 : count;
        u8 cb[10] = { write ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, n >> 8, n, 0 };
        if (scsi(cb, 10, p, n * 512, !write) != 0 && scsi(cb, 10, p, n * 512, !write) != 0) return 0;
        lba += n; count -= n; p += n * 512;
    }
    return 1;
}
int xhci_disk_present(void) { return disk != 0; }
u32 xhci_disk_sectors(void) { return blocks; }
int xhci_disk_read(u32 lba, int count, void *buf) { return disk && disk_rw(lba, count, buf, 0); }
int xhci_disk_write(u32 lba, int count, const void *buf) { return disk && disk_rw(lba, count, (void *)buf, 1); }
const char *xhci_info(void) { return info; }
int xhci_hid_count(void) { return nhids; }
void xhci_bt_send_cmd(const u8 *p, int n) { (void)p; (void)n; }          /* Bluetooth-адаптеры на Pi пока не умеем */
void xhci_bt_send_acl(const u8 *p, int n) { (void)p; (void)n; }
void xhci_bt_poll(void) { }

/* ---------- клавиатура и мышь ---------- */
static void hid_arm(struct xdev *d, struct xep *p)
{
    ring_buf(&p->r, p->buf, p->mps > 64 ? 64 : p->mps, 1u << 10 | 1u << 5 | 1u << 2);
    w32(d->c->db + d->slot * 4, p->dci);
}
static void hid_event(struct ctl *c, int slot, int dci, int code, int residue)
{
    for (int i = 0; i < ndevs; i++) {
        struct xdev *d = &NC->d[i];
        if (d->c != c || d->slot != slot) continue;
        for (int k = 0; k < d->nep; k++) {
            struct xep *p = &d->ep[k];
            if (p->dci != dci || !p->kind) continue;
            if (code != 1 && code != 13) return;           /* вынули или сбой — больше не слушаем */
            u8 b[64]; int n = (p->mps > 64 ? 64 : p->mps) - residue;
            if (n > 0) { memcpy(b, p->buf, n); usb_hid_input(p->kind, b, n); }
            hid_arm(d, p);
        }
    }
}
static void xhci_poll(void) { for (int i = 0; i < nctl; i++) process_events(&NC->c[i]); }

/* ---------- знакомство с устройством ---------- */
static void enumerate(struct ctl *c, int rport, struct xdev *up, int hport, int speed);
static void hub_setup(struct xdev *d)
{
    u8 h[16], st[4];
    if (control(d, 0xA0, 6, 0x2900, 0, 8, h) < 0) return;
    d->hub_ports = h[2] > 15 ? 15 : h[2];
    if (!configure(d)) { klog("USB: hub - the controller refused it"); return; }
    for (int p = 1; p <= d->hub_ports; p++) control(d, 0x23, 3, 8, p, 0, 0);       /* питание портов */
    wait_ms(h[5] * 2 + 150);
    for (int p = 1; p <= d->hub_ports; p++) {
        if (control(d, 0xA3, 0, 0, p, 4, st) < 0 || !(st[0] & 1)) continue;
        control(d, 0x23, 3, 4, p, 0, 0);                                          /* сброс порта */
        int ok = 0;
        for (int i = 0; i < 50 && !ok; i++) { wait_ms(10); if (control(d, 0xA3, 0, 0, p, 4, st) > 0 && (st[2] & 0x10)) ok = 1; }
        if (!ok || !(st[0] & 2)) continue;
        control(d, 0x23, 1, 20, p, 0, 0);
        control(d, 0x23, 1, 16, p, 0, 0);
        wait_ms(20);
        enumerate(d->c, d->rport, d, p, st[1] & 2 ? 2 : st[1] & 4 ? 3 : 1);
    }
}
static int log2i(u32 v) { int n = 0; while (v >>= 1) n++; return n; }
static void enumerate(struct ctl *c, int rport, struct xdev *up, int hport, int speed)
{
    static u8 cf[512];
    u8 dd[18]; char l[110];
    if (ndevs == MAXDEV || (up && up->depth >= 4)) return;
    struct xdev *d = &NC->d[ndevs];
    memset(d, 0, sizeof(*d));
    d->c = c; d->up = up; d->rport = rport; d->speed = speed; d->hport = hport;
    d->mps0 = speed >= 4 ? 512 : speed == 3 ? 64 : 8;
    if (up) {
        d->depth = up->depth + 1;
        d->route = up->route | (u32)hport << (4 * up->depth);
        if (speed < 3) { if (up->speed == 3) { d->tt_slot = up->slot; d->tt_port = hport; } else { d->tt_slot = up->tt_slot; d->tt_port = up->tt_port; } }
    }
    if (command(c, 0, 9u << 10) != 1) { klog("xHCI: no slot for a device"); return; }
    d->slot = c->cmd_done.slot_id;
    if (d->slot <= 0 || d->slot >= 32) return;
    if (!address_device(d)) { klog("xHCI: a device does not take an address"); return; }
    wait_ms(10);
    if (control(d, 0x80, 6, 0x0100, 0, 8, dd) < 0) { klog("xHCI: a device does not answer"); return; }
    if (speed < 3 && dd[7] && dd[7] != d->mps0) {          /* другой размер пакета точки 0 (Evaluate Context) */
        d->mps0 = dd[7];
        memset(d->in_ctx, 0, sizeof(d->in_ctx));
        ictx(d, 0)[1] = 2;
        u32 *e = ictx(d, 2);
        e[1] = 3u << 1 | 4u << 3 | (u32)d->mps0 << 16;
        e[2] = (u32)(unsigned long)&d->ep0.t[d->ep0.idx] | d->ep0.cycle; e[3] = dma_hi; e[4] = 8;
        command(c, d->in_ctx, 13u << 10 | (u32)d->slot << 24);
    }
    if (control(d, 0x80, 6, 0x0100, 0, 18, dd) < 0) return;
    int vid = dd[8] | dd[9] << 8, pid = dd[10] | dd[11] << 8, cls = dd[4];
    if (control(d, 0x80, 6, 0x0200, 0, 9, cf) < 0) return;
    int tl = cf[2] | cf[3] << 8; if (tl > (int)sizeof(cf)) tl = sizeof(cf);
    if (control(d, 0x80, 6, 0x0200, 0, tl, cf) < 0) return;
    ksprintf(l, "USB: device %04x:%04x class %d, %s speed, slot %d", vid, pid, cls, speed >= 4 ? "super" : speed == 3 ? "high" : speed == 2 ? "low" : "full", d->slot); klog(l);
    ndevs++;
    int cfg = cf[5];
    if (control(d, 0, 9, cfg, 0, 0, 0) < 0) return;
    if (cls == 9) { if (speed < 4) { add_info("hub"); hub_setup(d); } return; }
    int ic = 0, proto = 0, iface = 0, taken = 0, din = -1, dout = -1;
    for (int q = 0; q + 2 <= tl && cf[q]; q += cf[q]) {
        if (cf[q + 1] == 4) { iface = cf[q + 2]; ic = cf[q + 5]; proto = cf[q + 7]; taken = 0; }
        if (cf[q + 1] != 5 || q + 7 > tl || d->nep == MAXEP) continue;
        int a = cf[q + 2], ty = cf[q + 3] & 3, m = (cf[q + 4] | cf[q + 5] << 8) & 0x7FF, iv = cf[q + 6] ? cf[q + 6] : 1;
        int tablet = vid == 0x0627 && pid == 1 && proto == 0;                     /* планшет QEMU */
        struct xep *p = &d->ep[d->nep];
        p->dci = (a & 15) * 2 + (a >> 7); p->mps = m; p->iface = iface;
        if (ic == 3 && ty == 3 && (a & 0x80) && !taken && (proto == 1 || proto == 2 || tablet)) {
            p->type = 7; p->kind = tablet ? 3 : proto;
            p->ival = speed >= 3 ? (iv > 16 ? 15 : iv - 1) : log2i(iv * 8);
            d->nep++; taken = 1;
        } else if (ic == 8 && proto == 0x50 && ty == 2 && !disk) { p->type = a & 0x80 ? 6 : 2; if (a & 0x80) din = d->nep; else dout = d->nep; d->nep++; }
    }
    if (!d->nep || !configure(d)) return;
    for (int k = 0; k < d->nep; k++) {
        struct xep *p = &d->ep[k];
        if (!p->kind) continue;
        if (p->kind != 3) control(d, 0x21, 0x0B, 0, p->iface, 0, 0);               /* простой протокол (boot) */
        control(d, 0x21, 0x0A, 0, p->iface, 0, 0);
        nhids++; hid_arm(d, p);
        add_info(p->kind == 1 ? "keyboard" : "mouse");
    }
    if (din >= 0 && dout >= 0) {
        disk = d; d_in = &d->ep[din]; d_out = &d->ep[dout];
        u8 cb[10], r[18];
        for (int i = 0; i < 12; i++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; cb[0] = 3; cb[4] = 18; scsi(cb, 6, r, 18, 1); wait_ms(100); }
        memset(cb, 0, 10); cb[0] = 0x25;
        if (scsi(cb, 10, r, 8, 1) != 0 || r[6] != 2 || r[7]) { disk = 0; return; }
        blocks = ((u32)r[0] << 24 | r[1] << 16 | r[2] << 8 | r[3]) + 1;
        ksprintf(l, "flash drive %u MB", blocks / 2048); add_info(l);
    }
}

/* ---------- запуск контроллера ---------- */
static int ctl_start(u32 cap)
{
    struct ctl *c = &NC->c[nctl];
    c->cap = cap;
    u32 v0 = r32(cap);
    if (v0 == 0xFFFFFFFFu || !(v0 & 0xFF) || (v0 >> 16) < 0x90) { klog("xHCI: no controller answers"); return 0; }
    c->op = cap + (v0 & 0xFF);
    u32 h1 = r32(cap + 4), h2 = r32(cap + 8), hc = r32(cap + 0x10);
    int slots = h1 & 0xFF; c->ports = h1 >> 24; c->csz = hc & 4 ? 64 : 32;
    c->db = cap + (r32(cap + 0x14) & ~3u); c->rt = cap + (r32(cap + 0x18) & ~0x1Fu);
    w32(c->op, r32(c->op) & ~1u);
    for (int i = 0; i < 100 && !(r32(c->op + 4) & 1); i++) wait_ms(1);
    w32(c->op, 2);
    for (int i = 0; i < 100 && ((r32(c->op) & 2) || (r32(c->op + 4) & 1u << 11)); i++) wait_ms(10);
    if (r32(c->op) & 2) { klog("xHCI: reset does not finish"); return 0; }
    if (slots > 31) slots = 31;
    w32(c->op + 0x38, slots);
    int nsp = (h2 >> 27 & 31) | (h2 >> 21 & 31) << 5;
    if (nsp > 32) { klog("xHCI: wants too many scratch pages"); return 0; }
    for (int i = 0; i < nsp; i++) { c->scratch[i * 2] = (u32)(unsigned long)c->pages[i]; c->scratch[i * 2 + 1] = dma_hi; }
    if (nsp) { c->dcbaa[0] = (u32)(unsigned long)c->scratch; c->dcbaa[1] = dma_hi; }
    w32(c->op + 0x30, (u32)(unsigned long)c->dcbaa); w32(c->op + 0x34, dma_hi);
    ring_init(&c->cmd);
    w32(c->op + 0x18, (u32)(unsigned long)&c->cmd.t[0] | 1); w32(c->op + 0x1C, dma_hi);
    c->ev_cycle = 1;
    c->erst[0] = (u32)(unsigned long)c->ev; c->erst[1] = dma_hi; c->erst[2] = RING;
    w32(c->rt + 0x28, 1);
    w32(c->rt + 0x38, (u32)(unsigned long)c->ev); w32(c->rt + 0x3C, dma_hi);
    w32(c->rt + 0x30, (u32)(unsigned long)c->erst); w32(c->rt + 0x34, dma_hi);
    w32(c->op, 1);
    nctl++;
    for (int p = 0; p < c->ports; p++) { u32 a = c->op + 0x400 + p * 0x10, sc = r32(a); if (!(sc & 1u << 9)) w32(a, (sc & 0x0E00C3E0) | 1u << 9); }
    wait_ms(200);
    for (int p = 0; p < c->ports; p++) {
        u32 a = c->op + 0x400 + p * 0x10, sc = r32(a);
        if (!(sc & 1)) continue;
        if ((sc >> 10 & 15) < 4 || !(sc & 2)) {
            w32(a, (sc & 0x0E00C3E0) | 1u << 4);
            for (int i = 0; i < 50 && !(r32(a) & 1u << 21); i++) wait_ms(10);
            wait_ms(20);
            sc = r32(a); w32(a, (sc & 0x0E00C3E0) | (sc & 0x00FE0000));
            sc = r32(a);
            if (!(sc & 2)) continue;
        }
        enumerate(c, p + 1, 0, 0, sc >> 10 & 15);
    }
    return 1;
}

#ifndef XHCI_TEST
int arm_prop(u32 tag, u32 *v, int in, int total);
#define P(o) (*(volatile u32 *)(0xFD500000UL + (o)))
static void bits(u32 o, u32 clr, u32 set) { P(o) = (P(o) & ~clr) | set; arm_wmb(); }
static int pcie4_start(void)                              /* Pi 4: оживить шину PCIe и чип VL805 */
{
    bits(0x9210, 0, 3); wait_ms(1);                      /* мост и устройство — в сброс */
    bits(0x9210, 2, 0);
    bits(0x4204, 0x08000000, 0); wait_ms(1);
    bits(0x4008, 0x300000, 0x3000);
    P(0x4034) = 17; P(0x4038) = 0;                        /* устройство видит память с адреса 0 (4 ГБ) */
    bits(0x40B4, 0, 1);
    bits(0x4008, 0xF8000000, 17u << 27);
    bits(0x402C, 0x1F, 0); bits(0x403C, 0x1F, 0);
    bits(0x9210, 1, 0);
    wait_ms(120);
    for (int i = 0; i < 20 && (P(0x4068) & 0x30) != 0x30; i++) wait_ms(10);
    if ((P(0x4068) & 0xB0) != 0xB0) { klog("PCIe: no link"); return 0; }
    P(0x400C) = 0xF8000000; P(0x4010) = 0;                /* окно: адреса 0x6_0000_0000 -> шина 0xF800_0000, 64 МБ */
    bits(0x4070, 0xFFF0FFF0, 0x03F00000); bits(0x4080, 0xFF, 6); bits(0x4084, 0xFF, 6);
    bits(0x43C, 0xFFFFFF, 0x060400); bits(0x188, 0xC, 0);
    P(0x18) = 0x00010100; P(0x20) = 0xFBF0F800; bits(4, 0, 0x146);
    arm_wmb();
#define E(o) P(0x8000 + (o))
    P(0x9000) = 1u << 20; arm_wmb();                      /* дальше — настройки устройства на шине 1 */
    u32 id = E(0);
    { char l[60]; ksprintf(l, "PCIe: device %04x:%04x", id & 0xFFFF, id >> 16); klog(l); }
    if ((id & 0xFFFF) == 0xFFFF || !id) return 0;
    for (int k = 0; k < 2; k++) {
        E(0x10) = 0xF8000004; E(0x14) = 0; E(4) = (E(4) & 0xFFFF) | 0x146; arm_wmb();
        if (!k) { u32 v[1] = { 1u << 20 }; if (E(0x50) == 0) { arm_prop(0x30058, v, 1, 1); wait_ms(50); } }   /* прошивка Pi загрузит программу USB-чипа */
    }
    dma_hi = 0;
    return 1;
}
static int rp1_start(void)                                /* Pi 5: шину уже запустила прошивка (pciex4_reset=0) */
{
    volatile u32 *st = (volatile u32 *)(0x1000120000UL + 0x4068);
    if ((*st & 0x30) != 0x30) { klog("RP1: PCIe has no link (config.txt: pciex4_reset=0)"); return 0; }
    u32 id = r32(VA_PCI);
    { char l[60]; ksprintf(l, "RP1: chip id %08x", id); klog(l); }
    if (id == 0xFFFFFFFFu || !id) return 0;
    for (int g = 8; g < 10; g++) {                        /* ножки RP1 42, 43 — питание гнёзд USB (vbus1) */
        u32 pad = VA_PCI + 0xF8004 + g * 4, ct = VA_PCI + 0xD8000 + g * 8 + 4;
        w32(pad, (r32(pad) & ~0x80u) | 0x40);
        w32(ct, (r32(ct) & ~0x1Fu) | 2);
    }
    wait_ms(100);
    for (u32 b = VA_PCI + 0x200000; b <= VA_PCI + 0x300000; b += 0x100000) {   /* DWC3: режим "хост" */
        u32 gctl = b + 0xC110, p2 = b + 0xC200, p3 = b + 0xC2C0;
        w32(gctl, r32(gctl) | 1u << 11);
        w32(p3, r32(p3) | 1u << 31); w32(p2, r32(p2) | 1u << 31);
        wait_ms(100);
        w32(p3, r32(p3) & ~(1u << 31 | 1u << 17)); w32(p2, r32(p2) & ~(1u << 31 | 1u << 6));
        wait_ms(100);
        w32(gctl, (r32(gctl) & ~(1u << 11 | 3u << 12)) | 1u << 12);
        w32(b + 0xC11C, r32(b + 0xC11C) | 7u << 15);
    }
    dma_hi = 0x10;                                        /* память Pi на шине — с 0x10_0000_0000 */
    return 1;
}
#endif
int xhci_init(void)
{
    if (started) return 0;
#ifdef XHCI_TEST
    int dev;
    for (dev = 0; dev < 32; dev++) if ((pci_read(dev, 0) & 0xFFFF) != 0xFFFF && pci_read(dev, 8) >> 8 == 0x0C0330) break;
    if (dev == 32) return 0;
    started = 1;
    memset(NC, 0, sizeof(struct nc));
    pci_write(dev, 4, pci_read(dev, 4) | 6);
    u32 b = pci_read(dev, 0x10) & ~0xFu;
    paging_map_4mb(b & 0xFFC00000u);
    ctl_start(b);
#else
    if (arm_board < 4 || arm_board > 5) return 0;
    started = 1;
    if (arm_board == 4 && !arm_pi4_real()) return 0;       /* эмулятор: PCIe там нет */
    arm_map_nc(NC_MEM);
    memset(NC, 0, sizeof(struct nc));
    if (arm_board == 4) { if (pcie4_start()) ctl_start(VA_PCI); }
    else if (rp1_start()) { ctl_start(VA_PCI + 0x200000); ctl_start(VA_PCI + 0x300000); }
#endif
    if (!nctl) return 0;
    if (nhids) timer_hook2 = xhci_poll;
    if (!info[0]) add_info("no devices");
    { char l[220]; ksprintf(l, "USB: xHCI x%d: %s", nctl, info); klog(l); }
    return 1;
}
void xhci_rescan(void) { }                               /* (4.7) устройства на ходу — пока только на ПК */
