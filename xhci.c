/* ============================================================
   xhci.c — USB 3.0 (контроллер xHCI), в модуле /sys/ext.bin.

   В xHCI всё устроено "кольцами" (ring) из записей TRB по 16 байт:
     кольцо команд     — мы просим контроллер: дай номер устройству,
                         настрой его точки...;
     кольцо событий    — контроллер отвечает: готово, вот результат;
     кольцо передач    — у каждой точки устройства своё: что читать
                         или писать.
   Чтобы контроллер заметил новую запись, звоним в "дверной звонок"
   (doorbell). У каждого устройства — "контекст" в памяти: его
   скорость, порт, точки, где их кольца.
   Здесь: флешка (Bulk-Only + SCSI, как в usb.c) и клавиатура / мышь /
   планшет (их отчёты отдаём usb.c — usb_hid_input).
   ============================================================ */
#include "runix.h"

struct trb { volatile u32 p0, p1, status, ctrl; };

#define RING 64
struct ring { struct trb t[RING] __attribute__((aligned(64))); int idx, cycle; };

static struct ring cmd_ring;
static struct trb ev_ring[RING] __attribute__((aligned(64)));
static struct { u32 base_lo, base_hi, size, rsv; } erst __attribute__((aligned(64)));
static u32 dcbaa[64] __attribute__((aligned(64)));
static u8 scratch_arr[256] __attribute__((aligned(64)));
/* (3.3) большие куски — в свободной большой памяти BIG(8), а не в переменных модуля (там тесно).
   Не BIG(12): там файл Просмотра картинок (viewer.c) — он затёр бы страницы контроллера */
/* (4.4) и не всегда BIG(8): там буквы страниц браузера — на длинной странице они затирали кольца (usb_mem, ehci.c) */
static u8 *xmem;
#define scratch_pages ((u8 (*)[4096])xmem)                     /* страницы по 4 КБ */
static int ev_idx, ev_cycle;
static u32 cap, op, rt, db;
static int maxslots, maxports, csz, ready;
static char info[160];

static u32 r32(u32 a) { return *(volatile u32 *)a; }
static void w32(u32 a, u32 v) { *(volatile u32 *)a = v; }
static void wait_ms(int ms) { u32 t = timer_ticks() + (ms + 9) / 10 + 1; while (timer_ticks() < t) __asm__ volatile("hlt"); }

/* ---------- кольца ---------- */
static void ring_init(struct ring *r)
{
    memset(r, 0, sizeof(*r));
    r->cycle = 1;
    struct trb *l = &r->t[RING - 1];                    /* последняя запись — "ссылка" на начало */
    l->p0 = (u32)&r->t[0]; l->p1 = 0;
    l->ctrl = (6u << 10) | 2;                           /* LINK, переключить cycle */
}

static struct trb *ring_put(struct ring *r, u32 p0, u32 p1, u32 status, u32 ctrl)
{
    struct trb *t = &r->t[r->idx];
    t->p0 = p0; t->p1 = p1; t->status = status;
    t->ctrl = (ctrl & ~1u) | (u32)r->cycle;
    if (++r->idx == RING - 1) {                         /* дошли до ссылки — отдать её контроллеру */
        struct trb *l = &r->t[RING - 1];
        l->ctrl = (l->ctrl & ~1u) | (u32)r->cycle;
        r->idx = 0;
        r->cycle ^= 1;
    }
    return t;
}

/* ---------- события ----------
   Результаты передач кладём в таблицу по (устройство, точка):
   так и ожидающий, и опрос по таймеру видят свои события. */
struct done { volatile int ready, code, residue; volatile u32 slot_id; };
static struct done cmd_done;
static struct done xfer_done[16][32];

static void (*hid_cb)(int slot, int dci, int len);

static void process_events(void)
{
    for (;;) {
        struct trb *e = &ev_ring[ev_idx];
        if ((int)(e->ctrl & 1) != ev_cycle) break;
        int type = (e->ctrl >> 10) & 63, code = e->status >> 24;
        if (type == 33) { cmd_done.code = code; cmd_done.slot_id = e->ctrl >> 24; cmd_done.ready = 1; }
        if (type == 32) {
            int slot = e->ctrl >> 24, dci = (e->ctrl >> 16) & 31;
            if (slot < 16) {
                struct done *d = &xfer_done[slot][dci];
                d->code = code; d->residue = e->status & 0xFFFFFF; d->ready = 1;
                if (hid_cb) hid_cb(slot, dci, d->residue);
            }
        }
        if (++ev_idx == RING) { ev_idx = 0; ev_cycle ^= 1; }
        u32 erdp = (u32)&ev_ring[ev_idx];
        w32(rt + 0x20 + 0x18, erdp | 8); w32(rt + 0x20 + 0x1C, 0);
    }
}

static int wait_done(volatile struct done *d, int ms)
{
    u32 until = timer_ticks() + (ms + 9) / 10 + 1;
    while (!d->ready && timer_ticks() < until) {
        unsigned long fl;
        __asm__ volatile("pushf; pop %0; cli" : "=r"(fl));
        process_events();
        if (fl & 0x200) __asm__ volatile("sti");
        __asm__ volatile("pause");
    }
    return d->ready ? d->code : -1;
}

static int command(u32 p0, u32 p1, u32 status, u32 ctrl)
{
    cmd_done.ready = 0;
    ring_put(&cmd_ring, p0, p1, status, ctrl);
    w32(db, 0);                                         /* звонок контроллеру */
    return wait_done(&cmd_done, 1000);
}

/* ---------- устройства ---------- */
struct xdev {
    int slot, port, speed, mps0, addr_ok;
    u8 in_ctx[33 * 64] __attribute__((aligned(64)));
    u8 out_ctx[32 * 64] __attribute__((aligned(64)));
    struct ring ep0;
    struct ring bin_r, bout_r, int_r;
    int bin, bout, intin, bin_mps, bout_mps, int_mps;
};
#define devs ((struct xdev *)(xmem + (usb_low ? 0x8000 : 0x80000)))             /* 4 устройства, ~34 КБ */
_Static_assert(0x8000 + 4 * sizeof(struct xdev) <= BIG_SIZE, "xhci: не влезает в BIG(8)");
static int ndevs;

static u32 *ictx(struct xdev *d, int i) { return (u32 *)(d->in_ctx + i * csz); }   /* 0 — управление, 1 — устройство, 2.. — точки */

static int dbg_code;                                    /* код последней передачи (для lsusb, если устройство не завелось) */
static int ctrl_xfer(struct xdev *d, u8 rt8, u8 req, u16 val, u16 idx, int len, void *buf)
{
    static u8 data[512] __attribute__((aligned(64)));
    u32 s0 = rt8 | req << 8 | (u32)val << 16, s1 = idx | (u32)len << 16;
    int in = (rt8 & 0x80) != 0;
    if (!in && len && buf) memcpy(data, buf, len);
    xfer_done[d->slot][1].ready = 0;
    ring_put(&d->ep0, s0, s1, 8, (2u << 10) | (1u << 6) | (len ? (in ? 3u : 2u) << 16 : 0));   /* SETUP */
    if (len) ring_put(&d->ep0, (u32)data, 0, len, (3u << 10) | (in ? 1u << 16 : 0));          /* DATA */
    ring_put(&d->ep0, 0, 0, 0, (4u << 10) | (1u << 5) | (len && in ? 0 : 1u << 16));          /* STATUS */
    w32(db + d->slot * 4, 1);
    int c = wait_done(&xfer_done[d->slot][1], 1000);
    dbg_code = c;
    if (c != 1 && c != 13) return -1;
    int got = len;
    if (len && in && buf) memcpy(buf, data, len);
    return got;
}

static int address_device(struct xdev *d)
{
    memset(d->in_ctx, 0, sizeof(d->in_ctx));
    memset(d->out_ctx, 0, sizeof(d->out_ctx));
    ring_init(&d->ep0);
    ictx(d, 0)[1] = 3;                                  /* добавить: устройство и точку 0 */
    u32 *sl = ictx(d, 1);
    sl[0] = ((u32)d->speed << 20) | (1u << 27);
    sl[1] = (u32)d->port << 16;
    u32 *e0 = ictx(d, 2);
    e0[1] = (3u << 1) | (4u << 3) | ((u32)d->mps0 << 16);     /* CErr 3, тип: control, размер пакета */
    e0[2] = (u32)&d->ep0.t[0] | 1; e0[3] = 0;
    e0[4] = 8;
    dcbaa[d->slot * 2] = (u32)d->out_ctx; dcbaa[d->slot * 2 + 1] = 0;
    return command((u32)d->in_ctx, 0, 0, (11u << 10) | ((u32)d->slot << 24)) == 1;
}

/* Настроить точки (bulk / interrupt) */
static int configure(struct xdev *d)
{
    memset(d->in_ctx, 0, sizeof(d->in_ctx));
    u32 add = 1;
    int maxdci = 1;
    u32 *sl = ictx(d, 1);
    memcpy(sl, d->out_ctx, csz);                        /* устройство — как сейчас */
    struct { int ep, in, type, mps; struct ring *r; } eps[3] = {
        { d->bout, 0, 2, d->bout_mps, &d->bout_r }, { d->bin, 1, 6, d->bin_mps, &d->bin_r }, { d->intin, 1, 7, d->int_mps, &d->int_r } };
    for (int k = 0; k < 3; k++) {
        if (!eps[k].ep) continue;
        int dci = eps[k].ep * 2 + eps[k].in;
        if (dci > maxdci) maxdci = dci;
        add |= 1u << dci;
        ring_init(eps[k].r);
        u32 *e = ictx(d, dci + 1);
        e[0] = eps[k].type == 7 ? (3u << 16) : 0;       /* interrupt: опрос каждые 2^3 * 125 мкс */
        e[1] = (3u << 1) | ((u32)eps[k].type << 3) | ((u32)eps[k].mps << 16);
        e[2] = (u32)&eps[k].r->t[0] | 1; e[3] = 0;
        e[4] = eps[k].type == 7 ? (8u | (u32)eps[k].mps << 16) : 512;   /* interrupt: и сколько байт за период */
    }
    ictx(d, 0)[1] = add;
    sl[0] = (sl[0] & 0x07FFFFFF) | ((u32)maxdci << 27);
    return command((u32)d->in_ctx, 0, 0, (12u << 10) | ((u32)d->slot << 24)) == 1;
}

/* ---------- флешка ---------- */
static struct xdev *disk;
static u32 blocks, tag;
static u8 bbuf[16384] __attribute__((aligned(4096)));

static int bulk(int in, void *buf, int len)
{
    struct xdev *d = disk;
    int dci = in ? d->bin * 2 + 1 : d->bout * 2;
    if (!in && len) memcpy(bbuf, buf, len);
    xfer_done[d->slot][dci].ready = 0;
    ring_put(in ? &d->bin_r : &d->bout_r, (u32)bbuf, 0, len, (1u << 10) | (1u << 5) | (1u << 2));   /* NORMAL, IOC, ISP */
    w32(db + d->slot * 4, dci);
    int c = wait_done(&xfer_done[d->slot][dci], 3000);
    if (c != 1 && c != 13) return -1;
    int got = len - xfer_done[d->slot][dci].residue;
    if (in && got > 0) memcpy(buf, bbuf, got);
    return got;
}

static int scsi(const u8 *cb, int cblen, u8 *data, int len, int in)
{
    u8 cbw[31], csw[13];
    memset(cbw, 0, 31);
    u32 sig = 0x43425355, t = ++tag;
    memcpy(cbw, &sig, 4); memcpy(cbw + 4, &t, 4); memcpy(cbw + 8, &len, 4);
    cbw[12] = in ? 0x80 : 0; cbw[14] = cblen;
    memcpy(cbw + 15, cb, cblen);
    if (bulk(0, cbw, 31) != 31) return -1;
    for (int done = 0; done < len; ) {
        int part = len - done > 16384 ? 16384 : len - done;
        int n = bulk(in, data + done, part);
        if (n <= 0) break;
        done += n;
        if (n < part) break;
    }
    if (bulk(1, csw, 13) != 13) return -1;
    u32 s2;
    memcpy(&s2, csw, 4);
    return s2 == 0x53425355 ? csw[12] : -1;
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

/* ---------- клавиатура и мышь ---------- */
struct xhid { struct xdev *d; int kind; u8 buf[16] __attribute__((aligned(64))); };
static struct xhid hids[4];
static int nhids;

static void hid_arm(struct xhid *h)
{
    ring_put(&h->d->int_r, (u32)h->buf, 0, h->d->int_mps > 16 ? 16 : h->d->int_mps, (1u << 10) | (1u << 5) | (1u << 2));
    w32(db + h->d->slot * 4, h->d->intin * 2 + 1);
}

static int bt_event(int slot, int dci, int residue);
static void hid_event(int slot, int dci, int residue)
{
    if (bt_event(slot, dci, residue)) return;
    for (int i = 0; i < nhids; i++) {
        struct xhid *h = &hids[i];
        if (h->d->slot != slot || dci != h->d->intin * 2 + 1) continue;
        int n = (h->d->int_mps > 16 ? 16 : h->d->int_mps) - residue;
        usb_hid_input(h->kind, h->buf, n);
        hid_arm(h);
    }
}

/* ---------- Bluetooth-адаптер (класс E0): трубы для bt.c ----------
   Всё без ожидания: положили запись в кольцо, позвонили — и дальше.
   Приём: точка событий (interrupt) и данные (bulk IN) — кусками по размеру пакета. */
static struct xdev *btd;
#define bt_evb  ((u8 *)(BT_MEM + 0x4000))              /* буферы для контроллера — в большой памяти (модулю тесно) */
#define bt_aclb ((u8 *)(BT_MEM + 0x4200))
#define bt_cmdb ((u8 (*)[264])(BT_MEM + 0x4400))         /* 8 x 264 */
#define bt_outb ((u8 (*)[704])(BT_MEM + 0x5000))         /* 8 x 704, до BT_MEM + 0x6600 */
static int bt_ci, bt_oi;

static unsigned long bt_cli(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static void bt_sti(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }

static void bt_arm(int acl)
{
    struct xdev *d = btd;
    if (acl) { ring_put(&d->bin_r, (u32)bt_aclb, 0, d->bin_mps, (1u << 10) | (1u << 5) | (1u << 2)); w32(db + d->slot * 4, d->bin * 2 + 1); }
    else { ring_put(&d->int_r, (u32)bt_evb, 0, d->int_mps, (1u << 10) | (1u << 5) | (1u << 2)); w32(db + d->slot * 4, d->intin * 2 + 1); }
}

void xhci_bt_send_cmd(const u8 *p, int n)              /* команда HCI: управляющая передача класса */
{
    if (!btd || n > 260) return;
    unsigned long f = bt_cli();
    u8 *b = bt_cmdb[bt_ci++ & 7];
    memcpy(b, p, n);
    struct xdev *d = btd;
    ring_put(&d->ep0, 0x20 | 0u << 8, (u32)n << 16, 8, (2u << 10) | (1u << 6) | (2u << 16));   /* SETUP: класс, к устройству, данные OUT */
    ring_put(&d->ep0, (u32)b, 0, n, 3u << 10);                                                  /* DATA OUT */
    ring_put(&d->ep0, 0, 0, 0, (4u << 10) | (1u << 16));                                        /* STATUS IN (без IOC: ответ — событием HCI) */
    w32(db + d->slot * 4, 1);
    bt_sti(f);
}

void xhci_bt_send_acl(const u8 *p, int n)              /* данные ACL: bulk OUT */
{
    if (!btd || n > 700) return;
    unsigned long f = bt_cli();
    u8 *b = bt_outb[bt_oi++ & 7];
    memcpy(b, p, n);
    ring_put(&btd->bout_r, (u32)b, 0, n, (1u << 10));
    w32(db + btd->slot * 4, btd->bout * 2);
    bt_sti(f);
}

void xhci_bt_poll(void) { unsigned long f = bt_cli(); process_events(); bt_sti(f); }

static int bt_event(int slot, int dci, int residue)    /* 1 — это было для Bluetooth */
{
    if (!btd || slot != btd->slot) return 0;
    if (dci == btd->intin * 2 + 1) { int n = btd->int_mps - residue; if (n > 0) bt_usb_rx(0, bt_evb, n); bt_arm(0); return 1; }
    if (dci == btd->bin * 2 + 1) { int n = btd->bin_mps - residue; if (n > 0) bt_usb_rx(1, bt_aclb, n); bt_arm(1); return 1; }
    return 1;
}

static void xhci_poll(void)                             /* по таймеру: события от клавиатуры и мыши */
{
    process_events();
    usb_hid_tick();                                     /* (4.4) автоповтор клавиш */
    pad_tick();                                         /* джойстик: повтор, пока держат ручку */
}

/* ---------- порт: устройство, описание, настройка ---------- */
static int dbg_stage, was_running;   /* dbg_stage — на каком шаге устройство не завелось (для lsusb); was_running — контроллером пользовался UEFI */
static void port_device(int p, u32 sc)
{
    dbg_stage = 1;
    if (ndevs == 4) return;
    struct xdev *d = &devs[ndevs];
    memset(d, 0, sizeof(*d));
    d->port = p + 1;
    d->speed = (sc >> 10) & 15;                         /* 1 full, 2 low, 3 high, 4 super */
    d->mps0 = d->speed == 4 ? 512 : d->speed == 3 ? 64 : d->speed == 2 ? 8 : 64;
    dbg_stage = 2;
    if (command(0, 0, 0, 9u << 10) != 1) return;        /* Enable Slot: дай номер */
    d->slot = cmd_done.slot_id;
    dbg_stage = 3;
    if (d->slot <= 0 || d->slot >= 16) return;
    dbg_stage = 4;
    if (!address_device(d)) return;
    dbg_stage = 5;
    static u8 dd[256];
    if (ctrl_xfer(d, 0x80, 6, 0x0100, 0, 8, dd) < 8) return;    /* сначала 8 байт: узнать размер пакета точки 0 */
    if (dd[7] && dd[7] != d->mps0 && d->speed != 4) {           /* другой — сказать контроллеру (Evaluate Context) */
        d->mps0 = dd[7];
        memset(d->in_ctx, 0, sizeof(d->in_ctx));
        ictx(d, 0)[1] = 2;
        u32 *e0 = ictx(d, 2);
        memcpy(e0, d->out_ctx + csz, csz);
        e0[1] = (e0[1] & 0xFFFF) | ((u32)d->mps0 << 16);
        command((u32)d->in_ctx, 0, 0, (13u << 10) | ((u32)d->slot << 24));
    }
    if (ctrl_xfer(d, 0x80, 6, 0x0100, 0, 18, dd) < 18) return;
    u16 vid = dd[8] | dd[9] << 8, pid = dd[10] | dd[11] << 8;
    int dd_class = dd[4];                               /* класс всего устройства (Bluetooth: E0) */
    int n = ctrl_xfer(d, 0x80, 6, 0x0200, 0, 9, dd);
    if (n < 9) return;
    int tl = dd[2] | dd[3] << 8;
    if (tl > 255) tl = 255;
    if (ctrl_xfer(d, 0x80, 6, 0x0200, 0, tl, dd) < tl) return;
    int cfg = dd[5], cls = 0, sub = 0, proto = 0, iface = 0, gi = 0, rdlen = 0;
    for (int q = 0; q + 2 <= tl && dd[q]; q += dd[q]) {
        if (dd[q + 1] == 4 && !gi) { iface = dd[q + 2]; cls = dd[q + 5]; sub = dd[q + 6]; proto = dd[q + 7]; gi = 1; }
        if (dd[q + 1] == 0x21 && gi == 1 && dd[q] >= 9) rdlen = dd[q + 7] | dd[q + 8] << 8;   /* HID: длина описания отчёта */
        if (dd[q + 1] == 5) {
            int ep = dd[q + 2] & 15, in = dd[q + 2] & 0x80, type = dd[q + 3] & 3, mps = dd[q + 4] | dd[q + 5] << 8;
            if (type == 2 && in) { d->bin = ep; d->bin_mps = mps; }
            if (type == 2 && !in) { d->bout = ep; d->bout_mps = mps; }
            if (type == 3 && in && !d->intin) { d->intin = ep; d->int_mps = mps; }
        }
    }
    static const char *sp[5] = { "?", "full-speed", "low-speed", "high-speed", "SuperSpeed (USB 3)" };
    char l[80];
    ksprintf(l, "port %d: %s, ID %04x:%04x, class %d", d->port, sp[d->speed <= 4 ? d->speed : 0], vid, pid, cls);
    klog(l);
    if ((int)(strlen(info) + strlen(l)) + 4 < (int)sizeof(info)) { if (info[0]) ksprintf(info + strlen(info), "; "); ksprintf(info + strlen(info), "%s", l); }
    ndevs++;
    if (cls == 8 && proto == 0x50 && d->bin && d->bout && !disk) {          /* флешка */
        d->intin = 0;
        if (!configure(d)) return;
        ctrl_xfer(d, 0x00, 9, cfg, 0, 0, 0);
        disk = d;
        u8 cb[10], c8[8];
        for (int i = 0; i < 10; i++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; wait_ms(50); }
        memset(cb, 0, 10); cb[0] = 0x25;
        if (scsi(cb, 10, c8, 8, 1) != 0 || ((u32)c8[4] << 24 | c8[5] << 16 | c8[6] << 8 | c8[7]) != 512) { disk = 0; return; }
        blocks = ((u32)c8[0] << 24 | c8[1] << 16 | c8[2] << 8 | c8[3]) + 1;
        return;
    }
    if (cls == 0xFF && sub == 0x5D && proto == 1 && d->intin && nhids < 4) {   /* (3.3) геймпад XInput (как у Xbox 360) */
        d->bin = d->bout = 0;
        if (!configure(d)) return;
        ctrl_xfer(d, 0x00, 9, cfg, 0, 0, 0);
        struct xhid *h = &hids[nhids++];
        h->d = d; h->kind = 5 + 2 * pad_slot(d->slot);
        hid_arm(h);
        klog("USB: gamepad (XInput)");
        return;
    }
    if (((cls == 0xE0 && sub == 1 && proto == 1) || dd_class == 0xE0) && d->intin && d->bin && d->bout && !btd) {   /* (3.3) Bluetooth */
        if (d->int_mps > 512) d->int_mps = 512;
        if (d->bin_mps > 512) d->bin_mps = 512;
        if (!configure(d)) return;
        ctrl_xfer(d, 0x00, 9, cfg, 0, 0, 0);
        btd = d;
        bt_arm(0); bt_arm(1);
        bt_usb_attach(vid, pid);
        return;
    }
    if (cls == 3 && d->intin && nhids < 4) {                                /* клавиатура / мышь / планшет / джойстик */
        int kind = (vid == 0x80EE && pid == 0x0021) ? 3 : proto == 1 ? 1 : proto == 2 ? 2 : 0;
        if (!kind && rdlen > 0) {                                           /* (3.3) может, джойстик? спросить описание отчёта */
            static u8 rd[512];
            int n = ctrl_xfer(d, 0x81, 6, 0x2200, iface, rdlen < 512 ? rdlen : 512, rd);
            if (n > 0 && pad_parse(rd, n)) { kind = 4 + 2 * pad_commit(d->slot); klog(kind == 4 ? "USB: joystick / gamepad (HID)" : "USB: second joystick / gamepad (HID)"); }
        }
        if (!kind) return;
        d->bin = d->bout = 0;
        if (!configure(d)) return;
        ctrl_xfer(d, 0x00, 9, cfg, 0, 0, 0);
        if (kind != 3) ctrl_xfer(d, 0x21, 0x0B, 0, iface, 0, 0);          /* SET_PROTOCOL: boot */
        ctrl_xfer(d, 0x21, 0x0A, 0, iface, 0, 0);                          /* SET_IDLE */
        struct xhid *h = &hids[nhids++];
        h->d = d; h->kind = kind;
        hid_arm(h);
    }
}

int xhci_init(void)
{
    u32 dev = ready ? 0 : pci_class_at(0x0C0330, 0);
    if (!dev) return 0;
    ready = 1;
    pci_cfg_w(dev, 4, pci_cfg_r(dev, 4) | 0x6);
    cap = pci_cfg_r(dev, 0x10) & ~0xFu;
    if ((pci_cfg_r(dev, 0x10) & 6) == 4 && pci_cfg_r(dev, 0x14)) { klog("xHCI: registers above 4 GB, not supported"); return 0; }
    xmem = usb_mem();
    memset(xmem, 0, usb_low ? 0x11000 : 0x90000);
    paging_map_4mb(cap & 0xFFC00000u);
    if (((cap + 0x10000) & 0xFFC00000u) != (cap & 0xFFC00000u)) paging_map_4mb((cap + 0x10000) & 0xFFC00000u);
    op = cap + (r32(cap) & 0xFF);
    u32 hcs1 = r32(cap + 4), hcs2 = r32(cap + 8), hcc1 = r32(cap + 0x10);
    maxslots = hcs1 & 0xFF; maxports = hcs1 >> 24;
    csz = (hcc1 & 4) ? 64 : 32;
    db = cap + (r32(cap + 0x14) & ~3u);
    rt = cap + (r32(cap + 0x18) & ~0x1Fu);
    for (u32 x = (hcc1 >> 16) * 4; x; ) {               /* забрать у BIOS */
        u32 v = r32(cap + x);
        if ((v & 0xFF) == 1) {
            w32(cap + x, v | (1u << 24));
            for (int i = 0; i < 100 && (r32(cap + x) & (1u << 16)); i++) wait_ms(10);
        }
        u32 next = (v >> 8) & 0xFF;
        x = next ? x + next * 4 : 0;
    }
    was_running = r32(op) & 1;                      /* работал до нас — значит, им пользовался UEFI */
    w32(op, r32(op) & ~1u);                             /* стоп */
    for (int i = 0; i < 100 && !(r32(op + 4) & 1); i++) wait_ms(1);
    /* сброс (HCRST): после BIOS не делаем (VirtualBox 6.1 на нём падал, а контроллер и так чистый),
       но после UEFI (3.3) — нужен: там остались его слоты и кольца, и наши устройства не видны */
    if (was_running) {
        w32(op, r32(op) | 2);
        for (int i = 0; i < 1000 && (r32(op) & 2); i++) wait_ms(1);
        klog("xHCI: reset after UEFI");
    }
    for (int i = 0; i < 1000 && (r32(op + 4) & (1u << 11)); i++) wait_ms(1);   /* ждём "контроллер готов" */
    if (maxslots > 15) maxslots = 15;
    w32(op + 0x38, maxslots);
    memset(dcbaa, 0, sizeof(dcbaa));
    int nsp = ((hcs2 >> 27) & 31) | (((hcs2 >> 21) & 31) << 5);   /* рабочие страницы для контроллера */
    if (nsp > (usb_low ? 8 : 127)) { ksprintf(info, "xHCI wants %d scratchpad pages", nsp); return 0; }
    if (nsp) {                                          /* (4.4) настоящим контроллерам Intel нужно 16–33 страницы (было 8) */
        u32 *arr = usb_low ? (u32 *)scratch_arr : (u32 *)scratch_pages[127];
        for (int i = 0; i < nsp; i++) { arr[i * 2] = (u32)scratch_pages[i]; arr[i * 2 + 1] = 0; }
        dcbaa[0] = (u32)arr;
    }
    w32(op + 0x30, (u32)dcbaa); w32(op + 0x34, 0);
    ring_init(&cmd_ring);
    w32(op + 0x18, (u32)&cmd_ring.t[0] | 1); w32(op + 0x1C, 0);
    memset(ev_ring, 0, sizeof(ev_ring));
    ev_idx = 0; ev_cycle = 1;
    erst.base_lo = (u32)ev_ring; erst.base_hi = 0; erst.size = RING; erst.rsv = 0;
    w32(rt + 0x20 + 0x08, 1);                           /* одна часть кольца событий */
    w32(rt + 0x20 + 0x18, (u32)ev_ring); w32(rt + 0x20 + 0x1C, 0);
    w32(rt + 0x20 + 0x10, (u32)&erst); w32(rt + 0x20 + 0x14, 0);
    w32(op, 1);                                         /* работать (без прерываний: опрашиваем сами) */
    wait_ms(50);
    for (int p = 0; p < maxports && p < 32; p++) {
        u32 a = op + 0x400 + p * 0x10, sc = r32(a);
        if (!(sc & (1u << 9))) { w32(a, (sc & 0x0E00C3E0) | (1u << 9)); wait_ms(20); sc = r32(a); }   /* питание */
        if (!(sc & 1)) continue;
        if (!(sc & 2) || ((sc >> 10) & 15) != 4) {      /* USB 2: сброс порта всегда (после UEFI порт уже "включён" — но устройство настроено под него); USB 3 включается сам */
            w32(a, (sc & 0x0E00C3E0) | (1u << 4));
            for (int i = 0; i < 100 && !(r32(a) & (1u << 21)); i++) wait_ms(2);
            wait_ms(10);
            sc = r32(a);
            w32(a, (sc & 0x0E00C3E0) | (sc & 0x00FE0000));  /* сбросить флажки "изменилось" */
            sc = r32(a);
            if (!(sc & 2)) continue;
        }
        int before = ndevs;
        port_device(p, sc);
        if (ndevs == before) {                          /* не получилось — записать, где (для lsusb и log) */
            char l[60];
            ksprintf(l, "xHCI: port %d (sc %08x) failed at step %d", p + 1, sc, dbg_stage);
            klog(l);
            if ((int)strlen(info) + 50 < (int)sizeof(info)) ksprintf(info + strlen(info), "%sport %d: failed (step %d, code %d)", info[0] ? "; " : "", p + 1, dbg_stage, dbg_code);
        }
    }
    if (nhids || btd) { hid_cb = hid_event; timer_hook2 = xhci_poll; }
    if (!info[0]) ksprintf(info, "%d ports, no devices", maxports);
    return 1;
}
int xhci_hid_count(void) { return nhids; }
