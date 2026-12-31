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
static struct trb ev_small[RING] __attribute__((aligned(64)));
static struct trb *ev_ring; static int evn;                /* (4.7) от 320 МБ памяти — 1024 события: камера шлёт 80 за тик */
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

static u32 r32(u32 a) { u32 v; __asm__ volatile("movl %1, %0" : "=r"(v) : "m"(*(volatile u32 *)a)); return v; }   /* именно mov: на bt по регистру падает QEMU на Mac */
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
#define xfer_done ((struct done (*)[32])(xmem + (usb_low ? 0x1D000 : 0x9E000)))      /* 8 КБ, за uhci.c: переменным модуля тесно */

static void (*hid_cb)(int slot, int dci, int len);
static volatile int cam_on; static int cam_slot, cam_dci;
static void cam_event(u32 at, int code, int residue);

static void process_events(void)
{
    int any = 0;
    for (;;) {
        struct trb *e = &ev_ring[ev_idx];
        if ((int)(e->ctrl & 1) != ev_cycle) break;
        any = 1;
        int type = (e->ctrl >> 10) & 63, code = e->status >> 24;
        if (type == 33) { cmd_done.code = code; cmd_done.slot_id = e->ctrl >> 24; cmd_done.ready = 1; }
        if (type == 32) {
            int slot = e->ctrl >> 24, dci = (e->ctrl >> 16) & 31;
            if (cam_on && slot == cam_slot && dci == cam_dci) cam_event(e->p0, code, e->status & 0xFFFFFF);
            else if (slot < 16) {
                struct done *d = &xfer_done[slot][dci];
                d->code = code; d->residue = e->status & 0xFFFFFF; d->ready = 1;
                if (hid_cb) hid_cb(slot, dci, d->residue);
            }
        }
        if (++ev_idx == evn) { ev_idx = 0; ev_cycle ^= 1; }
    }
    if (any) { w32(rt + 0x20 + 0x18, (u32)&ev_ring[ev_idx] | 8); w32(rt + 0x20 + 0x1C, 0); }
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
    int bin, bout, intin, bin_mps, bout_mps, int_mps, gone;      /* gone — выдернули, место свободно (4.7) */
};
#define devs ((struct xdev *)(xmem + (usb_low ? 0x8000 : 0x80000)))             /* 4 устройства, ~34 КБ; (4.7) в своей памяти — 7 */
#define MAXD (usb_low ? 4 : 7)
_Static_assert(7 * sizeof(struct xdev) <= 0x10000, "xhci: 7 устройств не влезают");
_Static_assert(0x8000 + 4 * sizeof(struct xdev) <= BIG_SIZE, "xhci: не влезает в BIG(8)");
static int ndevs;

static u32 *ictx(struct xdev *d, int i) { return (u32 *)(d->in_ctx + i * csz); }   /* 0 — управление, 1 — устройство, 2.. — точки */

static int dbg_code;                                    /* код последней передачи (для lsusb, если устройство не завелось) */
static int ctrl_xfer(struct xdev *d, u8 rt8, u8 req, u16 val, u16 idx, int len, void *buf)
{
    static u8 small[512] __attribute__((aligned(64)));
    u8 *data = len > 512 ? CAM_MEM + 0x6000 : small;    /* (4.7) описание камеры — до 4 КБ */
    if (len > 512 && (usb_low || len > 4096)) return -1;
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
static int working;                                      /* (4.7) запуск закончен, можно искать новые устройства */
static struct xdev *disk, *dnow;                     /* dnow — с кем говорит scsi(): новую флешку остальным показываем, когда она готова */
static volatile int rw_busy;                        /* кто-то сейчас читает или пишет флешку */
static u32 blocks, tag;
#define bbuf ((u8 *)(BIG(5) + 0x40000))              /* (4.6) 16 КБ в хвосте буфера каналов, как dbuf в ehci.c */

static int bulk(int in, void *buf, int len)
{
    struct xdev *d = dnow;
    if (!d || d->gone) return -1;                      /* выдернули */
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

static int disk_rw1(u32 lba, int count, void *buf, int write)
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
static int disk_rw(u32 lba, int count, void *buf, int write)
{
    __sync_fetch_and_add(&rw_busy, 1);
    int r = 0;
    if (disk) { dnow = disk; r = disk_rw1(lba, count, buf, write); }
    __sync_fetch_and_sub(&rw_busy, 1);
    return r;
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
static int un_event(int slot, int dci, int residue);
static void hook(void);
static void hid_event(int slot, int dci, int residue)
{
    if (un_event(slot, dci, residue) || bt_event(slot, dci, residue)) return;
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

/* ---------- (4.7) адаптер USB — Ethernet: трубы для usbnet.c ----------
   Приём: все буферы сразу стоят в кольце, готовые — по порядку. */
static struct xdev *und, *und_try;
static int un_n, un_sz, un_tx, un_ti;                    /* буферов приёма, размер; отправок в пути, следующий буфер */
static u32 un_h, un_t;                                   /* принято контроллером, прочитано нами */
static int un_len[32];
static volatile int un_err;
#define un_buf(i) (UNET_MEM + (u32)(i) * un_sz)
#define un_out(i) (UNET_MEM + UNET_RX + (u32)(i) * 2048)
#define TD (1u << 10 | 1u << 5 | 1u << 2)                /* NORMAL, сообщить, и о короткой тоже */
static int dev_ctrl(struct xdev *d, u8 rt8, u8 req, u32 val, u32 idx, int len, void *b)
{
    int r = ctrl_xfer(d, rt8, req, val, idx, len, b);
    if (dbg_code == 6 || dbg_code == 4) {                /* «не умею» (STALL) остановило точку 0 — запустить снова */
        command(0, 0, 0, 14u << 10 | 1u << 16 | (u32)d->slot << 24);
        ring_init(&d->ep0);
        command((u32)&d->ep0.t[0] | 1, 0, 0, 16u << 10 | 1u << 16 | (u32)d->slot << 24);
    }
    return r;
}
static int un_ctrl(u8 rt8, u8 req, u32 val, u32 idx, int len, void *b) { return dev_ctrl(und_try, rt8, req, val, idx, len, b); }
static int un_open(int bin, int bin_mps, int bout, int bout_mps, int cfg)
{
    struct xdev *d = und_try;
    d->bin = bin; d->bin_mps = bin_mps; d->bout = bout; d->bout_mps = bout_mps; d->intin = 0;
    return configure(d) && ctrl_xfer(d, 0x00, 9, cfg, 0, 0, 0) >= 0;
}
static void un_arm(int i) { ring_put(&und->bin_r, (u32)un_buf(i), 0, un_sz, TD); }
static void un_close(void) { und = 0; }
static void un_run(void);
static u8 *un_txbuf(void) { process_events(); return und && un_tx < UNET_NTX - 2 ? un_out(un_ti) : 0; }
static int un_send(int len)
{
    struct xdev *d = und;
    ring_put(&d->bout_r, (u32)un_out(un_ti), 0, len, TD);
    if (len % d->bout_mps == 0) ring_put(&d->bout_r, (u32)un_out(un_ti), 0, 0, 1u << 10);   /* ровно по пакетам — пустой в конец */
    un_ti = (un_ti + 1) % UNET_NTX; un_tx++;
    w32(db + d->slot * 4, d->bout * 2);
    return 1;
}
static int un_rx(u8 **p)
{
    if (und && un_h == un_t) process_events();
    if (!und || un_h == un_t) return 0;
    int i = un_t % un_n;
    *p = un_buf(i);
    return un_len[i];
}
static void un_done(void)
{
    if (!und) return;
    un_arm(un_t++ % un_n);
    w32(db + und->slot * 4, und->bin * 2 + 1);
}
static struct unet_hw un_hw = { un_ctrl, un_open, un_run, un_close, un_rx, un_done, un_txbuf, un_send, 0 };
static void un_run(void)
{
    unsigned long f = bt_cli();
    und = und_try;
    un_sz = un_hw.rxsz; un_n = UNET_RX / un_sz; if (un_n > 32) un_n = 32;
    un_h = un_t = 0; un_tx = un_ti = 0; un_err = 0;
    for (int i = 0; i < un_n; i++) un_arm(i);
    w32(db + und->slot * 4, und->bin * 2 + 1);
    hook();
    bt_sti(f);
}
static int un_event(int slot, int dci, int residue)
{
    if (!und || slot != und->slot) return 0;
    int code = xfer_done[slot][dci].code, ok = code == 1 || code == 13;
    if (!ok && dci > 1) un_err = 1;                      /* точка остановилась: починит xhci_rescan или устройство выдернули */
    else if (dci == und->bin * 2 + 1) { un_len[un_h % un_n] = un_sz - residue; un_h++; }
    else if (dci == und->bout * 2 && un_tx) un_tx--;
    return 1;
}
static void un_fix(void)                                 /* после ошибки: сбросить обе точки и начать приём заново */
{
    struct xdev *d = und;
    int dci[2] = { d->bin * 2 + 1, d->bout * 2 };
    und = 0;                                             /* приём и отправка пока закрыты */
    for (int k = 0; k < 2; k++) {
        u32 at = (u32)dci[k] << 16 | (u32)d->slot << 24;
        struct ring *r = k ? &d->bout_r : &d->bin_r;
        if (command(0, 0, 0, 14u << 10 | at) != 1) command(0, 0, 0, 15u << 10 | at);     /* Reset Endpoint; не стоит — Stop */
        ring_init(r);
        command((u32)&r->t[0] | 1, 0, 0, 16u << 10 | at);                                  /* Set TR Dequeue */
        ctrl_xfer(d, 0x02, 1, 0, k ? d->bout : d->bin | 0x80, 0, 0);                       /* CLEAR_FEATURE(HALT) */
    }
    und_try = d;
    un_run();
}

/* ---------- (4.7) веб-камера: трубы для uvc.c ----------
   Своё кольцо на 378 пакетов (47 мс); номер записи = номер буфера.
   Буфер не должен пересекать границу 64 КБ, поэтому по 21 на кусок. */
#define CR ((struct trb *)CAM_MEM)
static struct xdev *cam, *cam_try;
static int cam_iso, cam_n, cam_sz, cam_w, cam_h, cam_cyc;
static u32 cam_ctl;
static u8 *cam_buf(int i) { return cam_iso ? CAM_PKT + (i / 21) * 65536 + (i % 21) * 3072 : CAM_PKT + i * 16384; }
static void cam_put(void)                               /* отдать контроллеру следующий буфер */
{
    struct trb *t = &CR[cam_w];
    t->p0 = (u32)cam_buf(cam_w); t->p1 = 0; t->status = cam_sz;
    __asm__ volatile("" : : : "memory");
    t->ctrl = cam_ctl | cam_cyc;
    if (++cam_w == cam_n) { t++; t->ctrl = 6u << 10 | 2 | cam_cyc; cam_w = 0; cam_cyc ^= 1; }
}
static void cam_bell(void) { w32(db + cam_slot * 4, cam_dci); }
static void cam_event(u32 at, int code, int residue)
{
    u32 i = (at - (u32)CR) / 16;
    if (code == 14 || code == 15 || at < (u32)CR || i >= (u32)cam_n) { cam_bell(); return; }   /* кольцо опустело — продолжить */
    for (int k = 0; k < cam_n; k++) {                   /* пропущенные контроллером записи — просто вернуть в кольцо */
        int me = cam_h == (int)i, n = me && (code == 1 || code == 13) ? cam_sz - residue : -1;     /* -1 — пакет потерян */
        if (cam_iso) uvc_packet(cam_buf(cam_h), n); else if (me) uvc_bulk(cam_buf(cam_h), n, n < cam_sz);
        cam_h = (cam_h + 1) % cam_n;
        cam_put();
        if (me) break;
    }
    if (!cam_iso) cam_bell();
}
static int cam_ctrl(u8 rt8, u8 req, u32 val, u32 idx, int len, void *b) { return cam_try ? dev_ctrl(cam_try, rt8, req, val, idx, len, b) : -1; }
static int cam_conf(int on)                             /* добавить точку или убрать */
{
    struct xdev *d = cam;
    memset(d->in_ctx, 0, sizeof(d->in_ctx));
    u32 *sl = ictx(d, 1);
    memcpy(sl, d->out_ctx, csz);
    ictx(d, 0)[on ? 1 : 0] |= 1u << cam_dci; ictx(d, 0)[1] |= 1;
    sl[0] = (sl[0] & 0x07FFFFFF) | (u32)(on ? cam_dci : 1) << 27;
    return 1;
}
static int cam_open(int ep, int iso, int mps, int burst, int mult, int iv, int size)
{
    struct xdev *d = cam;
    if (!d) return 0;
    cam_iso = iso; cam_slot = d->slot; cam_dci = ep * 2 + 1; cam_n = iso ? 378 : 64; cam_sz = iso ? size : 16384;
    cam_ctl = iso ? 1u << 31 | (u32)mult << 7 | (u32)burst << 16 | 5u << 10 | 1u << 5 | 1u << 2 : TD;   /* изохронная: когда сможешь (SIA) */
    memset(CR, 0, (cam_n + 1) * 16);
    CR[cam_n].p0 = (u32)CR;
    cam_conf(1);
    u32 *e = ictx(d, cam_dci + 1);
    int k = d->speed >= 3 ? iv - 1 : iv + 2;            /* опрос каждые 2^k * 125 мкс */
    if (k < 0) k = 0;
    if (k > 15) k = 15;
    e[0] = iso ? (u32)k << 16 | (d->speed >= 4 ? (u32)mult << 8 : 0) : 0;
    e[1] = (iso ? 5u << 3 : 3u << 1 | 6u << 3) | (u32)burst << 8 | (u32)mps << 16;
    e[2] = (u32)CR | 1;
    e[4] = iso ? (u32)size | (u32)size << 16 : 3072;
    return command((u32)d->in_ctx, 0, 0, 12u << 10 | (u32)d->slot << 24) == 1;
}
static void cam_run(void)
{
    unsigned long f = bt_cli();
    cam_w = cam_h = 0; cam_cyc = 1;
    for (int i = 0; i < cam_n - 1; i++) cam_put();      /* одна запись всегда свободна: иначе ссылка в конце изменится раньше, чем контроллер её прочтёт */
    cam_on = 1;
    cam_bell();
    hook();
    bt_sti(f);
}
static void cam_close(void)
{
    cam_on = 0;
    if (!cam) return;
    command(0, 0, 0, 15u << 10 | (u32)cam_dci << 16 | (u32)cam_slot << 24);          /* Stop Endpoint */
    cam_conf(0);
    command((u32)cam->in_ctx, 0, 0, 12u << 10 | (u32)cam_slot << 24);
}
static struct uvc_hw cam_hw = { cam_ctrl, cam_open, cam_run, cam_close };

static void xhci_poll(void)                             /* по таймеру: события от клавиатуры и мыши */
{
    process_events();
    usb_hid_tick();                                     /* (4.4) автоповтор клавиш */
    pad_tick();                                         /* джойстик: повтор, пока держат ручку */
}

static void hook(void)                                  /* опрос по таймеру */
{
    hid_cb = hid_event;
    if (!timer_hook2 || timer_hook2 == xhci_poll) timer_hook2 = xhci_poll;
    else if (!timer_hook) timer_hook = xhci_poll;
}

/* ---------- порт: устройство, описание, настройка ---------- */
static void port_note(struct xdev *d, u16 vid, u16 pid, int cls)
{
    static const char *sp[5] = { "?", "full-speed", "low-speed", "high-speed", "SuperSpeed (USB 3)" };
    char l[80];
    ksprintf(l, "port %d: %s, ID %04x:%04x, class %d", d->port, sp[d->speed <= 4 ? d->speed : 0], vid, pid, cls);
    klog(l);
    if ((int)(strlen(info) + strlen(l)) + 4 < (int)sizeof(info)) { if (info[0]) ksprintf(info + strlen(info), "; "); ksprintf(info + strlen(info), "%s", l); }
}
static int dev_ok;                                       /* устройство на порту завелось */
static int dbg_stage, was_running;   /* dbg_stage — на каком шаге устройство не завелось (для lsusb); was_running — контроллером пользовался UEFI */
static void port_device(int p, u32 sc)
{
    dbg_stage = 1;
    int di = 0;
    while (di < ndevs && !devs[di].gone) di++;          /* (4.7) место выдернутого — снова в дело */
    if (di >= MAXD) return;
    struct xdev *d = &devs[di];
    memset(d, 0, sizeof(*d));
    d->gone = 1;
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
    if (!und) { und_try = d; if (unet_probe(&un_hw, dd)) { d->gone = 0; dev_ok = 1; if (di == ndevs) ndevs++; port_note(d, vid, pid, 2); return; } }   /* (4.7) сеть по USB */
    if (!cam) { cam_try = d; if (uvc_probe(&cam_hw, dd)) { cam = d; d->gone = 0; dev_ok = 1; if (di == ndevs) ndevs++; port_note(d, vid, pid, 14); return; } cam_try = 0; }   /* (4.7) веб-камера */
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
    port_note(d, vid, pid, cls);
    d->gone = 0; dev_ok = 1;
    if (di == ndevs) ndevs++;
    if (cls == 8 && proto == 0x50 && d->bin && d->bout && !disk) {          /* флешка */
        d->intin = 0;
        if (!configure(d)) return;
        ctrl_xfer(d, 0x00, 9, cfg, 0, 0, 0);
        dnow = d;
        u8 cb[10], c8[8];
        for (int i = 0; i < 10; i++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; wait_ms(50); }
        memset(cb, 0, 10); cb[0] = 0x25;
        if (scsi(cb, 10, c8, 8, 1) != 0 || ((u32)c8[4] << 24 | c8[5] << 16 | c8[6] << 8 | c8[7]) != 512) return;
        blocks = ((u32)c8[0] << 24 | c8[1] << 16 | c8[2] << 8 | c8[3]) + 1;
        usb_disk_gen++; disk = d;
        if (working) klog("USB: flash drive connected");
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

static void one_port(int p)
{
    u32 a = op + 0x400 + p * 0x10, sc = r32(a);
    if (!(sc & (1u << 9))) { w32(a, (sc & 0x0E00C3E0) | (1u << 9)); wait_ms(20); sc = r32(a); }   /* питание */
    if (!(sc & 1)) return;
    if (!(sc & 2) || ((sc >> 10) & 15) != 4) {      /* USB 2: сброс порта всегда (после UEFI порт уже "включён" — но устройство настроено под него); USB 3 включается сам */
        w32(a, (sc & 0x0E00C3E0) | (1u << 4));
        for (int i = 0; i < 100 && !(r32(a) & (1u << 21)); i++) wait_ms(2);
        wait_ms(10);
        sc = r32(a);
        w32(a, (sc & 0x0E00C3E0) | (sc & 0x00FE0000));  /* сбросить флажки "изменилось" */
        sc = r32(a);
        if (!(sc & 2)) return;
    }
    dev_ok = 0;
    port_device(p, sc);
    for (int i = 0; dev_ok && i < ndevs; i++) {         /* (4.7) устройство не для нас — освободить его место */
        struct xdev *d = &devs[i];
        int used = d->gone || d == disk || d == btd || d == und || d == cam;
        for (int k = 0; k < nhids; k++) if (hids[k].d == d) used = 1;
        if (used || !d->slot) continue;
        command(0, 0, 0, 10u << 10 | (u32)d->slot << 24);
        dcbaa[d->slot * 2] = 0; d->slot = 0; d->gone = 1;
    }
    if (!dev_ok) {                                  /* не получилось — записать, где (для lsusb и log) */
        char l[60];
        ksprintf(l, "xHCI: port %d (sc %08x) failed at step %d", p + 1, sc, dbg_stage);
        klog(l);
        if ((int)strlen(info) + 50 < (int)sizeof(info)) ksprintf(info + strlen(info), "%sport %d: failed (step %d, code %d)", info[0] ? "; " : "", p + 1, dbg_stage, dbg_code);
    }
}
/* (4.7) Раз в секунду из задачи рабочего стола: что подключили и что выдернули.
   Флешку тоже можно менять на ходу: старую забываем, и только когда её никто не читает, берём новую */
static void dev_gone(struct xdev *d)
{
    if (d == disk) {
        disk = 0; d->gone = 1; usb_disk_gen++;
        for (int i = 0; rw_busy && i < 1000; i++) sleep_ms(10);
    }
    unsigned long f = bt_cli();
    int was = d == und, wasc = d == cam;
    if (was) und = 0;
    if (wasc) { cam = cam_try = 0; cam_on = 0; }
    for (int i = 0; i < nhids; i++) if (hids[i].d == d) { for (int k = i; k + 1 < nhids; k++) hids[k] = hids[k + 1]; nhids--; i--; }
    bt_sti(f);
    if (was) unet_gone();
    if (wasc) uvc_gone();
    command(0, 0, 0, 10u << 10 | (u32)d->slot << 24);   /* Disable Slot */
    dcbaa[d->slot * 2] = 0;
    if (d != disk && d != btd) d->gone = 1;             /* их место не трогаем: ими ещё могут пользоваться */
    klog("USB: a device was unplugged");
}
void xhci_rescan(void)
{
    static volatile int busy;
    static int fixes;
    if (!working || busy) return;
    busy = 1;
    for (int p = 0; p < maxports && p < 32; p++) {
        u32 a = op + 0x400 + p * 0x10, sc = r32(a);
        if (!(sc & 1u << 17)) continue;                 /* CSC: ничего не менялось */
        w32(a, (sc & 0x0E00C3E0) | 1u << 17);
        for (int i = 0; i < ndevs; i++) if (devs[i].port == p + 1 && !devs[i].gone && devs[i].slot) { dev_gone(&devs[i]); devs[i].slot = 0; }
        if (!(sc & 1)) continue;
        wait_ms(100);                                   /* контакты дребезжат */
        if (strlen(info) > 90) info[0] = 0;             /* в списке lsusb — последние */
        int had = nhids;
        one_port(p);
        if (nhids || btd) hook();
        for (; had < nhids; had++) usb_hid_found(hids[had].kind);
        fixes = 0;
    }
    if (und && un_err && fixes < 20) { fixes++; un_fix(); klog("USB network: restarted after an error"); }
    busy = 0;
}
int xhci_init(void)
{
    u32 dev = ready ? 0 : pci_class_at(0x0C0330, 0);
    if (!dev) return 0;
    ready = 1;
    pci_cfg_w(dev, 4, pci_cfg_r(dev, 4) | 0x6);
    cap = pci_cfg_r(dev, 0x10) & ~0xFu;
    if ((pci_cfg_r(dev, 0x10) & 6) == 4 && pci_cfg_r(dev, 0x14)) {      /* (4.7) выше 4 ГБ (новые ноутбуки) — через окно */
        cap = pci_bar_map(dev, 0x10);
        klog(cap ? "xHCI: registers above 4 GB, mapped" : "xHCI: registers above 4 GB, no window for them");
        if (!cap) return 0;
    }
    xmem = usb_mem();
    memset(xmem, 0, usb_low ? 0x11000 : 0x90000);
    memset((void *)xfer_done, 0, 16 * 32 * sizeof(struct done));
    if (cap < 0xFF000000u) paging_map_4mb(cap & 0xFFC00000u);
    if (cap < 0xFF000000u && ((cap + 0x10000) & 0xFFC00000u) != (cap & 0xFFC00000u)) paging_map_4mb((cap + 0x10000) & 0xFFC00000u);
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
    evn = usb_low ? RING : 1024;                        /* 16 КБ за памятью uhci.c (0x90000..0x99000) */
    ev_ring = usb_low ? ev_small : (struct trb *)(xmem + 0x9A000);
    memset(ev_ring, 0, evn * 16);
    ev_idx = 0; ev_cycle = 1;
    erst.base_lo = (u32)ev_ring; erst.base_hi = 0; erst.size = evn; erst.rsv = 0;
    w32(rt + 0x20 + 0x08, 1);                           /* одна часть кольца событий */
    w32(rt + 0x20 + 0x18, (u32)ev_ring); w32(rt + 0x20 + 0x1C, 0);
    w32(rt + 0x20 + 0x10, (u32)&erst); w32(rt + 0x20 + 0x14, 0);
    w32(op, 1);                                         /* работать (без прерываний: опрашиваем сами) */
    wait_ms(50);
    for (int p = 0; p < maxports && p < 32; p++) one_port(p);
    if (nhids || btd) hook();
    for (int p = 0; p < maxports && p < 32; p++) { u32 a = op + 0x400 + p * 0x10; w32(a, (r32(a) & 0x0E00C3E0) | 1u << 17); }   /* дальше «подключили» — только новое */
    working = 1;
    if (!info[0]) ksprintf(info, "%d ports, no devices", maxports);
    return 1;
}
int xhci_hid_count(void) { return nhids; }
