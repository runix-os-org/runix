/* ============================================================
   usb.c — USB: контроллер OHCI (USB 1.1) и список устройств.

   Контроллер сам гоняет данные по шине; мы только кладём в
   память "задания": ED (куда: адрес устройства, точка) и цепочку
   TD (что: SETUP-пакет, приём данных, подтверждение). Контроллер
   выполняет их и пишет в TD код результата.

   При запуске lsusb:
     1. найти контроллер на шине PCI, забрать у BIOS, сбросить;
     2. подать питание на порты, сбросить порт с устройством;
     3. спросить у устройства (адрес 0) "кто ты" (дескриптор),
        дать ему свой адрес 1, 2, ... и спросить подробнее:
        производитель, название, класс (клавиатура, мышь, флешка).
   Другие контроллеры (UHCI, EHCI, xHCI) только показываем.
   В VirtualBox: Settings > USB > USB 1.1 (OHCI).

   Клавиатура и мышь (HID): при загрузке (usb_init) даём устройству
   конфигурацию, ставим "простой" протокол (boot) и кладём в
   "периодический" список контроллера задание: каждые 10 мс читать
   у устройства отчёт (какие клавиши нажаты, куда сдвинулась мышь).
   Опрашиваем это задание по таймеру (usb_poll). Клавиши переводим
   в коды обычной клавиатуры — и раскладка, Shift, Ctrl работают
   как с обычной. Планшет VirtualBox даёт точные координаты.
   ============================================================ */
#include "runix.h"

/* регистры OHCI */
#define HC_CONTROL    0x04
#define HC_CMDSTATUS  0x08
#define HC_INTSTATUS  0x0C
#define HC_INTDISABLE 0x14
#define HC_HCCA       0x18
#define HC_CTRL_HEAD  0x20
#define HC_CTRL_CUR   0x24
#define HC_BULK_HEAD  0x28
#define HC_BULK_CUR   0x2C
#define HC_FMINTERVAL 0x34
#define HC_PERIODSTART 0x40
#define HC_RHDESCA    0x48
#define HC_RHSTATUS   0x50
#define HC_RHPORT     0x54

struct ed { volatile u32 ctl, tail, head, next; } __attribute__((aligned(16)));
struct td { volatile u32 ctl, cbp, next, be; } __attribute__((aligned(16)));

static u8  hcca[256] __attribute__((aligned(256)));
static struct ed ed0;
static struct td tds[4];
static u8  setup_pkt[8] __attribute__((aligned(16)));
static u8  data[256] __attribute__((aligned(16)));
static u32 base;

static u32 rd(int r) { return *(volatile u32 *)(base + r); }
static void wr(int r, u32 v) { *(volatile u32 *)(base + r) = v; }

static void wait_ms(int ms) { u32 t = timer_ticks() + (ms + 9) / 10 + 1; while (timer_ticks() < t) __asm__ volatile("hlt"); }

static int usb_ok;
static char usb_err[60];

/* Найти контроллер: класс 0x0C (последовательные шины), подкласс 0x03 (USB) */
static int find_usb(int progif, int from)
{
    for (int dev = from; dev < 32; dev++) {
        u32 id = pci_read(dev, 0);
        if ((id & 0xFFFF) == 0xFFFF) continue;
        u32 cls = pci_read(dev, 8);
        if ((cls >> 16) == 0x0C03 && ((cls >> 8) & 0xFF) == (u32)progif) return dev;
    }
    return -1;
}

static int ohci_init(int dev)
{
    pci_write(dev, 4, pci_read(dev, 4) | 0x6);           /* память + управление шиной (DMA) */
    base = pci_read(dev, 0x10) & ~0xFu;
    paging_map_4mb(base & 0xFFC00000u);
    if ((rd(0) & 0xFF) != 0x10) { ksprintf(usb_err, "unknown OHCI version %x", rd(0) & 0xFF); return 0; }
    if (rd(HC_CONTROL) & 0x100) {                        /* контроллером пользуется BIOS — просим отдать */
        wr(HC_CMDSTATUS, 1 << 3);
        for (int i = 0; i < 100 && (rd(HC_CONTROL) & 0x100); i++) wait_ms(10);
    }
    u32 fmi = rd(HC_FMINTERVAL);
    wr(HC_CMDSTATUS, 1);                                 /* сброс контроллера */
    for (int i = 0; i < 100 && (rd(HC_CMDSTATUS) & 1); i++) wait_ms(1);
    if (!(fmi & 0x3FFF)) fmi = 0x2EDF;
    wr(HC_FMINTERVAL, ((fmi & 0x3FFF) | (((6 * ((fmi & 0x3FFF) - 210)) / 7) << 16)) ^ 0x80000000u);
    wr(HC_PERIODSTART, (fmi & 0x3FFF) * 9 / 10);
    memset(hcca, 0, sizeof(hcca));
    wr(HC_HCCA, (u32)hcca);
    wr(HC_INTDISABLE, 0xC000007Fu);                      /* без прерываний: будем ждать сами */
    wr(HC_CTRL_HEAD, 0);
    wr(HC_BULK_HEAD, 0);
    wr(HC_CONTROL, 0x80 | 0x10);                         /* "работать" + список control */
    wr(HC_RHSTATUS, 1 << 16);                            /* питание на все порты */
    wait_ms(((rd(HC_RHDESCA) >> 24) & 0xFF) * 2 + 20);
    return 1;
}

/* Одна control-передача: SETUP, данные (IN), подтверждение. Сколько байт пришло или -1 */
static int control_in(int addr, int low, int mps, u8 rt, u8 req, u16 val, u16 idx, int len)
{
    setup_pkt[0] = rt; setup_pkt[1] = req;
    setup_pkt[2] = val & 0xFF; setup_pkt[3] = val >> 8;
    setup_pkt[4] = idx & 0xFF; setup_pkt[5] = idx >> 8;
    setup_pkt[6] = len & 0xFF; setup_pkt[7] = len >> 8;
    memset(data, 0, sizeof(data));
    int in = (rt & 0x80) != 0;
    /* TD: CC=0xF ("не трогали"), DI=7 (без прерывания), T — какой пакет: DATA0/DATA1 */
    tds[0].ctl = 0xF0000000u | (2u << 24) | (7u << 21) | (0u << 19);         /* SETUP, DATA0 */
    tds[0].cbp = (u32)setup_pkt; tds[0].be = (u32)setup_pkt + 7; tds[0].next = (u32)&tds[1];
    struct td *st = &tds[2];
    if (len) {
        tds[1].ctl = 0xF0000000u | (3u << 24) | (7u << 21) | (2u << 19) | (1u << 18);   /* IN, DATA1, короче — можно */
        tds[1].cbp = (u32)data; tds[1].be = (u32)data + len - 1; tds[1].next = (u32)&tds[2];
    } else { st = &tds[1]; tds[0].next = (u32)&tds[1]; }
    st->ctl = 0xF0000000u | (3u << 24) | (7u << 21) | ((in ? 1u : 2u) << 19);   /* подтверждение: в обратную сторону */
    st->cbp = 0; st->be = 0; st->next = (u32)&tds[3];
    tds[3].ctl = 0; tds[3].cbp = 0; tds[3].be = 0; tds[3].next = 0;   /* пустой "хвост" */
    ed0.ctl = (u32)addr | (low ? 1u << 13 : 0) | ((u32)mps << 16);
    ed0.tail = (u32)&tds[3];
    ed0.head = (u32)&tds[0];
    ed0.next = 0;
    wr(HC_CTRL_HEAD, (u32)&ed0);
    wr(HC_CTRL_CUR, 0);
    wr(HC_CMDSTATUS, 1 << 1);                            /* "в списке control есть работа" */
    for (int i = 0; i < 100; i++) {
        if ((ed0.head & ~0xFu) == (u32)&tds[3]) break;   /* всё выполнено */
        if (ed0.head & 1) break;                         /* ошибка: точка "остановлена" */
        wait_ms(2);
    }
    wr(HC_CTRL_HEAD, 0);
    int ok = (ed0.head & ~0xFu) == (u32)&tds[3] && !(ed0.head & 1);
    if (!ok) return -1;
    if (!len) return 0;
    int cc = tds[1].ctl >> 28;
    if (cc != 0 && cc != 9) return -1;                   /* 9 — пришло меньше, чем просили: это нормально */
    return tds[1].cbp ? (int)(tds[1].cbp - (u32)data) : len;
}

static int set_address(int low, int mps, int addr)
{
    return control_in(0, low, mps, 0x00, 5, addr, 0, 0);
}

/* Строка-дескриптор (UTF-16) -> обычные буквы */
static void get_string(int addr, int low, int mps, int index, char *out, int max)
{
    out[0] = 0;
    if (!index) return;
    int n = control_in(addr, low, mps, 0x80, 6, 0x0300 | index, 0x0409, 255);
    if (n < 2) return;
    int len = data[0] < n ? data[0] : n, k = 0;
    for (int i = 2; i + 1 < len && k < max - 1; i += 2) out[k++] = data[i] >= 32 && data[i] < 127 && !data[i + 1] ? data[i] : '?';
    out[k] = 0;
}

static const char *class_name(int cls, int sub, int proto)
{
    if (cls == 3) return proto == 1 ? "keyboard (HID)" : proto == 2 ? "mouse (HID)" : sub == 0 && proto == 0 ? "HID device (tablet?)" : "HID device";
    if (cls == 8) return "storage (flash drive)";
    if (cls == 9) return "hub";
    if (cls == 7) return "printer";
    if (cls == 1) return "audio";
    if (cls == 0xE0) return "wireless (Bluetooth?)";
    if (cls == 2 || cls == 0x0A) return "modem / network";
    if (cls == 0x0E) return "camera";
    return "device";
}

static int next_addr = 1;

/* ---------- найденные устройства (для lsusb) ---------- */
#define MAX_DEV 8
struct udev {
    int port, low, addr, mps, cls, sub, proto;
    u16 vid, pid, ver;
    char man[32], prod[32];
};
static struct udev devs[MAX_DEV];
static int ndevs, usb_ready;

/* ---------- HID: клавиатура, мышь, планшет ---------- */
#define HID_KBD 1
#define HID_MOUSE 2
#define HID_TABLET 3
struct hid {
    int kind, addr, ep, low, mps;
    struct ed ed;
    struct td td[2];
    u8 buf[16] __attribute__((aligned(16)));
    u8 last[8];
};
static struct hid hids[4] __attribute__((aligned(16)));
static int nhids, has_mouse, has_kbd;

void usb_hid_found(int kind) { if (kind == HID_KBD) has_kbd = 1; else has_mouse = 1; }   /* uhci.c */
int usb_mouse_present(void) { return has_mouse; }
int usb_keyboard_present(void) { return has_kbd; }

/* поставить чтение отчёта (TD) заново */
static void hid_arm(struct hid *h)
{
    h->ed.ctl |= 1u << 14;                              /* "пропусти" — пока меняем */
    struct td *t = &h->td[0], *dummy = &h->td[1];
    t->ctl = 0xF0000000u | (7u << 21) | (2u << 19) | (1u << 18);   /* IN, короче — можно, без прерывания */
    t->cbp = (u32)h->buf; t->be = (u32)h->buf + h->mps - 1; t->next = (u32)dummy;
    dummy->ctl = 0; dummy->cbp = 0; dummy->be = 0; dummy->next = 0;
    h->ed.tail = (u32)dummy;
    h->ed.head = (u32)t | (h->ed.head & 2);             /* бит 1 — какой пакет следующий (DATA0/1): сохраняем */
    h->ed.ctl &= ~(1u << 14);
}

/* HID-код клавиши -> скан-код PS/2 (0x100 — "серая" клавиша, с E0) */
static const u16 hid2sc[0x66] = {
    [4] = 0x1E, [5] = 0x30, [6] = 0x2E, [7] = 0x20, [8] = 0x12, [9] = 0x21, [10] = 0x22, [11] = 0x23, [12] = 0x17,
    [13] = 0x24, [14] = 0x25, [15] = 0x26, [16] = 0x32, [17] = 0x31, [18] = 0x18, [19] = 0x19, [20] = 0x10,
    [21] = 0x13, [22] = 0x1F, [23] = 0x14, [24] = 0x16, [25] = 0x2F, [26] = 0x11, [27] = 0x2D, [28] = 0x15, [29] = 0x2C,
    [30] = 0x02, [31] = 0x03, [32] = 0x04, [33] = 0x05, [34] = 0x06, [35] = 0x07, [36] = 0x08, [37] = 0x09, [38] = 0x0A, [39] = 0x0B,
    [40] = 0x1C, [41] = 0x01, [42] = 0x0E, [43] = 0x0F, [44] = 0x39, [45] = 0x0C, [46] = 0x0D, [47] = 0x1A, [48] = 0x1B,
    [49] = 0x2B, [51] = 0x27, [52] = 0x28, [53] = 0x29, [54] = 0x33, [55] = 0x34, [56] = 0x35, [57] = 0x3A,
    [58] = 0x3B, [59] = 0x3C, [60] = 0x3D, [61] = 0x3E, [62] = 0x3F, [63] = 0x40, [64] = 0x41, [65] = 0x42, [66] = 0x43, [67] = 0x44,
    [68] = 0x57, [69] = 0x58, [70] = 0x137, [73] = 0x152, [74] = 0x147, [75] = 0x149, [76] = 0x153, [77] = 0x14F, [78] = 0x151,
    [79] = 0x14D, [80] = 0x14B, [81] = 0x150, [82] = 0x148, [101] = 0x15D,
    [84] = 0x135, [85] = 0x37, [86] = 0x4A, [87] = 0x4E, [88] = 0x11C,                       /* (4.4) цифровой блок */
    [89] = 0x4F, [90] = 0x50, [91] = 0x51, [92] = 0x4B, [93] = 0x4C, [94] = 0x4D, [95] = 0x47, [96] = 0x48, [97] = 0x49, [98] = 0x52, [99] = 0x53,
};
static const u16 mod_sc[8] = { 0x1D, 0x2A, 0x38, 0, 0x11D, 0x36, 0x138, 0 };   /* Ctrl, Shift, Alt слева и справа */

static void send_sc(u16 sc, int up)
{
    if (sc & 0x100) kbd_scancode(0xE0);
    kbd_scancode((sc & 0x7F) | (up ? 0x80 : 0));
}

static int rep_key, rep_next;                           /* автоповтор: какая клавиша и когда снова */

static void kbd_report(struct hid *h, const u8 *r)
{
    u8 mods = r[0], old = h->last[0];
    for (int b = 0; b < 8; b++)                         /* Shift, Ctrl, Alt */
        if (mod_sc[b] && ((mods ^ old) & (1 << b))) send_sc(mod_sc[b], !(mods & (1 << b)));
    for (int i = 2; i < 8; i++) {                       /* отпустили */
        int k = h->last[i];
        if (k < 4 || k >= 0x66) continue;
        int still = 0;
        for (int j = 2; j < 8; j++) if (r[j] == k) still = 1;
        if (!still) { if (hid2sc[k]) send_sc(hid2sc[k], 1); if (rep_key == k) rep_key = 0; }
    }
    for (int i = 2; i < 8; i++) {                       /* нажали */
        int k = r[i];
        if (k < 4 || k >= 0x66) continue;
        int was = 0;
        for (int j = 2; j < 8; j++) if (h->last[j] == k) was = 1;
        if (!was && hid2sc[k]) { send_sc(hid2sc[k], 0); rep_key = k; rep_next = timer_ticks() + 50; }
    }
    memcpy(h->last, r, 8);
}

static void hid_report(struct hid *h, int n)
{
    const u8 *r = h->buf;
    if (h->kind == HID_KBD && n >= 8) kbd_report(h, r);
    else if (h->kind == HID_MOUSE && n >= 3) mouse_usb((signed char)r[1], (signed char)r[2], r[0], n >= 4 ? -(signed char)r[3] : 0, 0, 0, 0);
    else if (h->kind == HID_TABLET && n >= 8)           /* кнопки, колесо, -, -, X (2 байта), Y (2 байта) */
        mouse_usb(0, 0, r[0], -(signed char)r[1], 1, r[4] | r[5] << 8, r[6] | r[7] << 8);
}

/* Отчёт клавиатуры / мыши / планшета от xHCI (USB 3.0): kind 1, 2, 3 */
void usb_hid_input(int kind, const u8 *report, int n)
{
    static struct hid xh[4];
    if (kind >= 4 && kind <= 7 && n > 0) { pad_report(kind >= 6, kind & 1, report, n); return; }   /* (3.3) джойстики: 4/5 первый, 6/7 второй (pad.c) */
    if (kind < 1 || kind > 3 || n <= 0) return;
    struct hid *h = &xh[kind];
    h->kind = kind;
    memcpy(h->buf, report, n > 16 ? 16 : n);
    hid_report(h, n);
}

void usb_hid_tick(void)                                 /* держат клавишу — повторяем (и для uhci.c, xhci.c) */
{
    if (rep_key && (int)(timer_ticks() - rep_next) >= 0) {
        send_sc(hid2sc[rep_key], 0);
        rep_next = timer_ticks() + 4;
    }
}
/* Каждый тик таймера: что пришло от клавиатуры и мыши */
static void usb_poll(void)
{
    for (int i = 0; i < nhids; i++) {
        struct hid *h = &hids[i];
        if (h->ed.head & 1) { h->ed.head &= ~1u; hid_arm(h); continue; }   /* ошибка — точку "остановили": снова */
        if ((h->ed.head & ~0xFu) != (u32)&h->td[1]) continue;              /* ещё ждём */
        int cc = h->td[0].ctl >> 28;
        int n = h->td[0].cbp ? (int)(h->td[0].cbp - (u32)h->buf) : h->mps;
        if (cc == 0 || cc == 9) hid_report(h, n);
        hid_arm(h);
    }
    usb_hid_tick();
}

/* Настроить HID-устройство: конфигурация, протокол, точка "прерываний" */
static void hid_setup(struct udev *d, int cfg_value, int iface, int ep, int ep_mps)
{
    if (nhids == 4 || !ep) return;
    int kind = (d->vid == 0x80EE && d->pid == 0x0021) ? HID_TABLET :
               d->proto == 1 ? HID_KBD : d->proto == 2 ? HID_MOUSE : 0;
    if (!kind) return;
    control_in(d->addr, d->low, d->mps, 0x00, 9, cfg_value, 0, 0);              /* SET_CONFIGURATION */
    if (kind != HID_TABLET) control_in(d->addr, d->low, d->mps, 0x21, 0x0B, 0, iface, 0);   /* SET_PROTOCOL: boot */
    control_in(d->addr, d->low, d->mps, 0x21, 0x0A, 0, iface, 0);              /* SET_IDLE: только при изменениях */
    struct hid *h = &hids[nhids];
    memset(h, 0, sizeof(*h));
    h->kind = kind; h->addr = d->addr; h->ep = ep & 15; h->low = d->low;
    h->mps = ep_mps > 16 ? 16 : ep_mps;
    h->ed.ctl = (u32)d->addr | ((u32)h->ep << 7) | (d->low ? 1u << 13 : 0) | ((u32)h->mps << 16) | (1u << 14);
    h->ed.head = 0; h->ed.next = 0;
    hid_arm(h);
    if (nhids) hids[nhids - 1].ed.next = (u32)&h->ed;     /* цепочка заданий */
    nhids++;
    if (kind == HID_KBD) has_kbd = 1; else has_mouse = 1;
}

/* ---------- флешка: Bulk-Only + команды SCSI ----------
   Команда (CBW, 31 байт) -> данные (секторы) -> ответ (CSW, 13 байт).
   Передачи "bulk" — по своему списку контроллера. */
static struct ed ed_bin, ed_bout;
static struct td btd[2];
static u8 bbuf[4096] __attribute__((aligned(4096)));
static int msd_addr, msd_mps, msd_in, msd_out, msd_in_mps, msd_out_mps, msd_ok;
static u32 msd_blocks, msd_tag;

static void ep_reset(struct ed *e, int ep, int mps)
{
    memset((void *)e, 0, sizeof(*e));
    e->ctl = (u32)msd_addr | ((u32)ep << 7) | ((u32)mps << 16);
}

/* Одна bulk-передача (до 4096 байт). Сколько байт или -1 */
static int bulk(int in, void *buf, int len)
{
    struct ed *e = in ? &ed_bin : &ed_bout;
    if (!in && len) memcpy(bbuf, buf, len);
    btd[0].ctl = 0xF0000000u | (7u << 21) | ((in ? 2u : 1u) << 19) | (1u << 18);
    btd[0].cbp = len ? (u32)bbuf : 0; btd[0].be = len ? (u32)bbuf + len - 1 : 0; btd[0].next = (u32)&btd[1];
    btd[1].ctl = 0; btd[1].cbp = 0; btd[1].be = 0; btd[1].next = 0;
    e->tail = (u32)&btd[1];
    e->head = (u32)&btd[0] | (e->head & 2);
    e->next = 0;
    wr(HC_BULK_HEAD, (u32)e);
    wr(HC_BULK_CUR, 0);
    wr(HC_CONTROL, rd(HC_CONTROL) | 0x20);              /* список bulk — включён */
    wr(HC_CMDSTATUS, 1 << 2);                           /* "в списке bulk есть работа" */
    u32 until = timer_ticks() + 3 * TIMER_HZ;
    while ((e->head & ~0xFu) != (u32)&btd[1] && !(e->head & 1) && timer_ticks() < until) __asm__ volatile("pause");
    if ((e->head & ~0xFu) != (u32)&btd[1] || (e->head & 1)) {   /* ошибка или "стоп" от устройства */
        int ep = in ? msd_in : msd_out;
        control_in(msd_addr, 0, msd_mps, 0x02, 1, 0, ep | (in ? 0x80 : 0), 0);   /* CLEAR_FEATURE(ENDPOINT_HALT) */
        e->head = 0;                                    /* и счётчик DATA0/DATA1 — сначала */
        return -1;
    }
    int cc = btd[0].ctl >> 28;
    if (cc != 0 && cc != 9) return -1;
    int n = btd[0].cbp ? (int)(btd[0].cbp - (u32)bbuf) : len;
    if (in && n > 0) memcpy(buf, bbuf, n);
    return n;
}

/* SCSI-команда cb: данные len байт (in — от флешки). 0 — получилось */
static int scsi(const u8 *cb, int cblen, u8 *dbuf, int len, int in)
{
    u8 cbw[31], csw[13];
    memset(cbw, 0, sizeof(cbw));
    u32 sig = 0x43425355, tag = ++msd_tag;              /* "USBC" */
    memcpy(cbw, &sig, 4); memcpy(cbw + 4, &tag, 4); memcpy(cbw + 8, &len, 4);
    cbw[12] = in ? 0x80 : 0; cbw[14] = cblen;
    memcpy(cbw + 15, cb, cblen);
    if (bulk(0, cbw, 31) != 31) return -1;
    for (int done = 0; done < len; ) {
        int part = len - done > 4096 ? 4096 : len - done;
        int n = bulk(in, dbuf + done, part);
        if (n <= 0) break;
        done += n;
        if (n < part) break;
    }
    if (bulk(1, csw, 13) != 13) return -1;
    u32 s2;
    memcpy(&s2, csw, 4);
    if (s2 != 0x53425355) return -1;                    /* "USBS" */
    return csw[12];                                     /* 0 — хорошо */
}

static int msd_setup(void)
{
    ep_reset(&ed_bin, msd_in, msd_in_mps);
    ep_reset(&ed_bout, msd_out, msd_out_mps);
    u8 cb[10], d[36];
    for (int i = 0; i < 10; i++) {                      /* TEST UNIT READY: готова? */
        memset(cb, 0, 10);
        if (scsi(cb, 6, 0, 0, 0) == 0) break;
        wait_ms(50);
    }
    memset(cb, 0, 10); cb[0] = 0x25;                    /* READ CAPACITY (10) */
    if (scsi(cb, 10, d, 8, 1) != 0) return 0;
    u32 last = (u32)d[0] << 24 | d[1] << 16 | d[2] << 8 | d[3], bs = (u32)d[4] << 24 | d[5] << 16 | d[6] << 8 | d[7];
    if (bs != 512) return 0;                            /* сектор не 512 байт — не умеем */
    msd_blocks = last + 1;
    return 1;
}

int usb_disk_gen;                                   /* (4.7) растёт, когда флешку вынули или вставили: файловая система осматривает её заново */
int usb_disk_present(void) { return msd_ok || ehci_disk_present() || xhci_disk_present(); }
u32 usb_disk_sectors(void) { return xhci_disk_present() ? xhci_disk_sectors() : ehci_disk_present() ? ehci_disk_sectors() : msd_ok ? msd_blocks : 0; }

/* Прочитать / записать count секторов с lba. 1 — получилось */
static int msd_rw(u32 lba, int count, void *buf, int write)
{
    if (!msd_ok) return 0;
    u8 *p = buf;
    while (count > 0) {
        int n = count > 8 ? 8 : count;                  /* по 4 КБ за команду */
        u8 cb[10] = { write ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, n >> 8, n, 0 };
        int r = scsi(cb, 10, p, n * 512, !write);
        if (r != 0) { r = scsi(cb, 10, p, n * 512, !write); if (r != 0) return 0; }   /* ещё раз */
        lba += n; count -= n; p += n * 512;
    }
    return 1;
}
int usb_disk_read(u32 lba, int count, void *buf)        { return xhci_disk_present() ? xhci_disk_read(lba, count, buf) : ehci_disk_present() ? ehci_disk_read(lba, count, buf) : msd_rw(lba, count, buf, 0); }
int usb_disk_write(u32 lba, int count, const void *buf) { return xhci_disk_present() ? xhci_disk_write(lba, count, buf) : ehci_disk_present() ? ehci_disk_write(lba, count, buf) : msd_rw(lba, count, (void *)buf, 1); }

static void probe_port(int port)
{
    u32 st = rd(HC_RHPORT + port * 4);
    if (!(st & 1) || ndevs == MAX_DEV) return;          /* ничего не вставлено */
    wr(HC_RHPORT + port * 4, 1 << 4);                    /* сброс порта */
    for (int i = 0; i < 50 && !(rd(HC_RHPORT + port * 4) & (1 << 20)); i++) wait_ms(2);
    wr(HC_RHPORT + port * 4, 1 << 20);
    wait_ms(20);
    st = rd(HC_RHPORT + port * 4);
    struct udev *d = &devs[ndevs];
    memset(d, 0, sizeof(*d));
    d->port = port + 1;
    d->low = (st >> 9) & 1;
    if (control_in(0, d->low, 8, 0x80, 6, 0x0100, 0, 8) < 8) return;
    d->mps = data[7] ? data[7] : 8;
    d->addr = next_addr++;
    if (set_address(d->low, d->mps, d->addr) < 0) return;
    wait_ms(5);
    if (control_in(d->addr, d->low, d->mps, 0x80, 6, 0x0100, 0, 18) < 18) return;
    d->vid = data[8] | data[9] << 8; d->pid = data[10] | data[11] << 8;
    d->cls = data[4]; d->sub = data[5]; d->proto = data[6];
    d->ver = data[2] | data[3] << 8;
    int iman = data[14], iprod = data[15];
    /* конфигурация: интерфейс (класс) и его точка "прерываний" (IN) */
    int cfg_value = 1, iface = 0, ep = 0, ep_mps = 8, bin = 0, bout = 0, bin_mps = 64, bout_mps = 64;
    int n = control_in(d->addr, d->low, d->mps, 0x80, 6, 0x0200, 0, 255);
    if (n > 9) {
        int tl = data[2] | data[3] << 8, got_if = 0;
        cfg_value = data[5];
        for (int p = 0; p + 2 <= tl && p < n && data[p]; p += data[p]) {
            if (data[p + 1] == 4 && !got_if) {
                iface = data[p + 2];
                if (d->cls == 0) { d->cls = data[p + 5]; d->sub = data[p + 6]; d->proto = data[p + 7]; }
                got_if = 1;
            }
            if (data[p + 1] == 5 && got_if && !ep && (data[p + 2] & 0x80) && (data[p + 3] & 3) == 3) {
                ep = data[p + 2]; ep_mps = data[p + 4] | data[p + 5] << 8;
            }
            if (data[p + 1] == 5 && got_if && (data[p + 3] & 3) == 2) {      /* bulk — для флешки */
                if (data[p + 2] & 0x80) { if (!bin) { bin = data[p + 2] & 15; bin_mps = data[p + 4] | data[p + 5] << 8; } }
                else if (!bout) { bout = data[p + 2] & 15; bout_mps = data[p + 4] | data[p + 5] << 8; }
            }
        }
    }
    get_string(d->addr, d->low, d->mps, iman, d->man, sizeof(d->man));
    get_string(d->addr, d->low, d->mps, iprod, d->prod, sizeof(d->prod));
    ndevs++;
    { char l[100]; ksprintf(l, "USB: port %d: %s %s (%04x:%04x)", d->port, d->man, d->prod, d->vid, d->pid); klog(l); }
    if (d->cls == 3) hid_setup(d, cfg_value, iface, ep, ep_mps);
    if (d->cls == 8 && d->proto == 0x50 && bin && bout && !msd_addr) {     /* флешка (Bulk-Only) */
        control_in(d->addr, d->low, d->mps, 0x00, 9, cfg_value, 0, 0);     /* SET_CONFIGURATION */
        msd_addr = d->addr; msd_mps = d->mps;
        msd_in = bin; msd_out = bout;
        msd_in_mps = bin_mps > 64 ? 64 : bin_mps; msd_out_mps = bout_mps > 64 ? 64 : bout_mps;
        msd_ok = msd_setup();
    }
}

/* При загрузке: контроллер, устройства, HID — в периодический список */
void usb_init(void)
{
    static int ehci_done;
    if (!ehci_done) {
        ehci_done = 1;
        if (xhci_init() && xhci_hid_count()) { has_kbd = has_mouse = 1; }   /* USB 3.0: через него — все устройства */
        ehci_init();                                 /* USB 2.0: он отдаст медленные устройства OHCI; (4.4) и UHCI (uhci.c) */
    }
    int dev = find_usb(0x10, 0);
    if (dev < 0 || usb_ready) return;
    if (!ohci_init(dev)) return;
    usb_ok = 1;
    int ports = rd(HC_RHDESCA) & 0xFF;
    for (int p = 0; p < ports && p < 15; p++) probe_port(p);
    if (nhids) {
        for (int i = 0; i < 32; i++) ((u32 *)hcca)[i] = (u32)&hids[0].ed;   /* каждый кадр (1 мс) — наши задания */
        wr(HC_CONTROL, rd(HC_CONTROL) | 0x04);         /* включить периодический список */
        timer_hook = usb_poll;
    }
    usb_ready = 1;
}

void cmd_lsusb(char *arg)
{
    (void)arg;
    static const char *names[4] = { "UHCI (USB 1.1)", "OHCI (USB 1.1)", "EHCI (USB 2.0)", "xHCI (USB 3)" };
    int any = 0;
    for (int t = 0; t < 4; t++)
        for (int dv = find_usb(t * 0x10, 0); dv >= 0; dv = find_usb(t * 0x10, dv + 1)) {
            u32 id = pci_read(dv, 0);
            kprintf("USB controller %s, PCI %04x:%04x%s\n", names[t], id & 0xFFFF, id >> 16, "");
            any = 1;
        }
    if (!any) { kprintf("No USB controllers. VirtualBox: Settings > USB > enable USB 1.1 (OHCI).\n"); return; }
    if (!usb_ready) usb_init();
    usb_rescan();
    if (xhci_info()[0]) { kprintf("xHCI (USB 3.0): %s\n", xhci_info()); }
    if (ehci_info()[0]) { kprintf("EHCI (USB 2.0): %s\n", ehci_info()); }
    if (!usb_ok) { if (usb_err[0]) kprintf("OHCI: %s\n", usb_err); return; }
    kprintf("OHCI: %d ports, %d devices\n", rd(HC_RHDESCA) & 0xFF, ndevs);
    for (int i = 0; i < ndevs; i++) {
        struct udev *d = &devs[i];
        kprintf("  Port %d: %s-speed, ID %04x:%04x, USB %x.%02x, address %d\n", d->port, d->low ? "low" : "full",
                d->vid, d->pid, d->ver >> 8, d->ver & 0xFF, d->addr);
        kprintf("    %s%s%s\n", d->man, d->man[0] ? " " : "", d->prod[0] ? d->prod : "(no name)");
        shell_set_color(LIGHTGREEN);
        kprintf("    type: %s", class_name(d->cls, d->sub, d->proto));
        shell_set_color(0);
        int working = 0;
        for (int k = 0; k < nhids; k++) if (hids[k].addr == d->addr) working = 1;
        if (d->cls == 8 && d->addr == msd_addr && msd_ok) kprintf(" - %u MB, see: usbdisk\n", msd_blocks / 2048);
        else kprintf("%s\n", working ? " - working in Runix" : d->cls == 8 ? " - not ready" : "");
    }
    if (!ndevs) kprintf("  No devices plugged in.\n");
}

/* Есть ли USB-адаптер Bluetooth (класс 0xE0, подкласс 1, протокол 1) */
int usb_bluetooth(void)
{
    for (int i = 0; i < ndevs; i++) if (devs[i].cls == 0xE0) return 1;
    return 0;
}
