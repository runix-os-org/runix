/* ============================================================
   ehci.c — USB 2.0 (контроллер EHCI), в модуле /sys/ext.bin.

   Быстрые (480 Мбит/с) устройства — флешки — работают через EHCI.
   Медленные (клавиатура, мышь) EHCI отдаёт "компаньону" — OHCI,
   с ним работает usb.c.

   Устройство EHCI:
     QH  ("голова очереди") — куда: адрес устройства, точка, размер пакета;
     qTD ("задание") — что: SETUP / IN / OUT, сколько байт, где буфер.
   Контроллер ходит по кругу "асинхронного списка" из QH и
   выполняет их задания. Мы на каждую передачу ставим в список
   один QH с цепочкой qTD, включаем список и ждём, пока задания
   перестанут быть "активными".
   ============================================================ */
#include "runix.h"

/* hi — старшие половины адресов: контроллер с 64-битными адресами читает их, даже если они нам не нужны (4.7) */
struct qtd { volatile u32 next, alt, token, buf[5], hi[5], pad[3]; } __attribute__((aligned(32)));
struct qh  { volatile u32 link, ep1, ep2, cur; volatile u32 next, alt, token, buf[5], hi[5], pad[7]; } __attribute__((aligned(32)));

static struct qh qhs[4];                                 /* голова списка у каждого контроллера своя (4.7) */
static int cur;                                          /* с каким контроллером работаем (op) */
#define qh0 qhs[cur]
static struct qtd td[8];
static u8 setup_pkt[8] __attribute__((aligned(32)));
#define dbuf ((u8 *)(BIG(4) + 0x40000))              /* (4.6) 16 КБ в хвосте буфера каналов (файл там — до 256 КБ): модулю тесно */
       /* 4 страницы: одно задание — до 16 КБ */
static u32 cap, op;                                      /* регистры */
static int ports, ready;
static char info[300];

#define USBCMD   0x00
#define USBSTS   0x04
#define USBINTR  0x08
#define CTRLSEG  0x10
#define ASYNC    0x18
#define CONFIG   0x40
#define PORTSC   0x44

static u32 rd(int r) { return *(volatile u32 *)(op + r); }
static void wr(int r, u32 v) { *(volatile u32 *)(op + r) = v; }
static void wait_ms(int ms) { u32 t = timer_ticks() + (ms + 9) / 10 + 1; while (timer_ticks() < t) __asm__ volatile("hlt"); }

/* ---------- (4.4) поиск по всей шине PCI: у Intel контроллеры USB — это "функции" 1..7 одного
   устройства (1D.7, 1A.7), у AMD — за мостами. pci_class_at: n-е устройство класса cls или 0 ---------- */
u32 pci_class_at(u32 cls, int n)
{
    for (int bus = 0; bus < 32; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 pa = 0x80000000u | bus << 16 | dev << 11;
            if ((pci_cfg_r(pa, 0) & 0xFFFF) == 0xFFFF) continue;
            int nf = pci_cfg_r(pa, 0x0C) & 0x800000 ? 8 : 1;
            for (int fn = 0; fn < nf; fn++) {
                u32 q = pa | fn << 8;
                if ((pci_cfg_r(q, 0) & 0xFFFF) != 0xFFFF && (pci_cfg_r(q, 8) >> 8) == cls && n-- == 0) return q;
            }
        }
    return 0;
}
/* (4.4) память контроллеров USB (1 МБ). От 320 МБ — своя, сразу под запасными слотами программ (prog.c);
   иначе — в BIG(8), и тогда буквам страниц браузера (weblay.inc) остаётся место после неё. */
int usb_low;
u8 *usb_mem(void)
{
    u32 mb = 1 + BOOT_MEM_KB / 1024;
    if (mb > 1024) mb = 1024;
    if (mb >= 320) return (u8 *)(unsigned long)((((mb - 32) & ~3u) - 1) << 20);
    usb_low = 0x20000;
    return (u8 *)BIG(8);
}

/* qTD: pid 0 OUT, 1 IN, 2 SETUP; toggle; буфер (в пределах dbuf / setup_pkt) */
static void make_td(struct qtd *t, struct qtd *next, int pid, int toggle, u32 buf, int len, int ioc)
{
    t->next = next ? (u32)next : 1;
    t->alt = 1;
    t->token = ((u32)toggle << 31) | ((u32)len << 16) | (ioc ? 1u << 15 : 0) | (3u << 10) | ((u32)pid << 8) | 0x80;
    for (int i = 0; i < 5; i++) t->buf[i] = 0;
    if (len) {
        t->buf[0] = buf;
        for (int i = 1; i < 5; i++) t->buf[i] = (buf & ~0xFFFu) + i * 4096;
    }
}

static struct qh *net_first;                             /* (4.7) очереди адаптера USB — Ethernet (ниже) */
static u32 net_op;
/* (4.7) контроллером и dbuf за раз пользуется одна задача: диск или поиск новых устройств (может входить повторно) */
static volatile int lk_n, lk_who;
static void lock(void)
{
    int me = task_current();
    for (;;) { irq_off(); if (!lk_n || lk_who == me) break; irq_on(); sleep_ms(1); }
    lk_n++; lk_who = me; irq_on();
}
static void unlock(void) { lk_n--; }
/* Выполнить цепочку заданий td[0..n-1] для устройства addr, точки ep */
static int run(int addr, int ep, int mps, int n)
{
    wr(USBCMD, rd(USBCMD) & ~0x20u);                     /* выключить асинхронный список */
    for (int i = 0; i < 1000 && (rd(USBSTS) & 0x8000); i++) __asm__ volatile("pause");
    memset((void *)&qh0, 0, sizeof(qh0));
    int net = net_first && net_op == op;                 /* с адаптером список не выключаем: приём идёт всё время */
    qh0.link = (net ? (u32)net_first : (u32)&qh0) | 2;   /* по кругу: сам на себя (тип — QH) или через его очереди */
    qh0.ep1 = (u32)addr | ((u32)ep << 8) | (2u << 12) | (1u << 14) | (1u << 15) | ((u32)mps << 16);
    qh0.ep2 = 1u << 30;
    qh0.next = (u32)&td[0];
    qh0.alt = 1;
    wr(ASYNC, (u32)&qh0);
    wr(USBCMD, rd(USBCMD) | 0x20 | 1);                   /* включить список и контроллер */
    u32 until = timer_ticks() + 3 * TIMER_HZ;
    struct qtd *last = &td[n - 1];
    while (timer_ticks() < until) {
        if (!(last->token & 0x80)) break;                /* последнее задание выполнено */
        int halted = 0;
        for (int i = 0; i < n; i++) if (td[i].token & 0x40) halted = 1;
        if (halted) break;
        __asm__ volatile("pause");
    }
    if (!net) wr(USBCMD, rd(USBCMD) & ~0x20u);
    if (net && (last->token & 0x80)) {                   /* не дождались, а список остаётся включённым — вынуть задание */
        wr(USBCMD, rd(USBCMD) & ~0x20u);
        for (int i = 0; i < 100000 && (rd(USBSTS) & 0x8000); i++) __asm__ volatile("pause");
        qh0.next = 1; qh0.token = 0x40;
        wr(USBCMD, rd(USBCMD) | 0x20);
    }
    for (int i = 0; i < n; i++) if (td[i].token & 0x7C) return -1;     /* ошибка, "стоп", потеря */
    if (last->token & 0x80) return -1;                   /* не дождались */
    return 1;
}

/* control-передача (данные IN или без данных) */
static int control1(int addr, int mps, u8 rt, u8 req, u16 val, u16 idx, int len, void *out);
static int control(int addr, int mps, u8 rt, u8 req, u16 val, u16 idx, int len, void *out)
{
    lock();
    int r = control1(addr, mps, rt, req, val, idx, len, out);
    unlock();
    return r;
}
static int control1(int addr, int mps, u8 rt, u8 req, u16 val, u16 idx, int len, void *out)
{
    setup_pkt[0] = rt; setup_pkt[1] = req; setup_pkt[2] = val; setup_pkt[3] = val >> 8;
    setup_pkt[4] = idx; setup_pkt[5] = idx >> 8; setup_pkt[6] = len; setup_pkt[7] = len >> 8;
    int n = 0;
    int in = rt >> 7;                                    /* (4.7) умеет и данные туда */
    if (len && !in) memcpy(dbuf, out, len);
    make_td(&td[n], &td[n + 1], 2, 0, (u32)setup_pkt, 8, 0); n++;
    if (len) { make_td(&td[n], &td[n + 1], in, 1, (u32)dbuf, len, 0); n++; }
    make_td(&td[n], 0, len && in ? 0 : 1, 1, 0, 0, 1); n++;    /* подтверждение — в обратную сторону */
    if (run(addr, 0, mps, n) < 0) return -1;
    int got = len ? len - (int)((td[1].token >> 16) & 0x7FFF) : 0;
    if (len && in && out) memcpy(out, dbuf, got);
    return got;
}

/* ---------- флешка (Bulk-Only + SCSI), как в usb.c ---------- */
static int dev_addr, bin, bout, bin_mps, bout_mps, tog_in, tog_out, disk_ok;
static int dport, dcur, hot;                        /* где флешка: порт и контроллер; hot — ищем устройства уже после запуска */
static u32 blocks, tag;

static int bulk(int in, void *buf, int len)            /* до 16 КБ */
{
    if (!in && len) memcpy(dbuf, buf, len);
    int *tog = in ? &tog_in : &tog_out;
    make_td(&td[0], 0, in ? 1 : 0, *tog, (u32)dbuf, len, 1);
    if (run(dev_addr, in ? bin : bout, in ? bin_mps : bout_mps, 1) < 0) {
        control(dev_addr, 64, 0x02, 1, 0, (in ? bin | 0x80 : bout), 0, 0);   /* CLEAR_FEATURE(HALT) */
        *tog = 0;
        return -1;
    }
    *tog = td[0].token >> 31;                           /* контроллер сам переключал DATA0/DATA1 */
    int got = len - (int)((td[0].token >> 16) & 0x7FFF);
    if (in && got > 0) memcpy(buf, dbuf, got);
    return got;
}

/* (4.6) много данных сразу в память страницами (без dbuf): до 7 заданий по 16 КБ одной цепочкой */
static int direct(const void *p, int len) { return len > 16384 && !((unsigned long)p & 4095) && (unsigned long)p >= 0x100000; }
static int bulk_in_direct(u8 *p, int len)
{
    int n = 0, got = 0;
    for (int d = 0; d < len && n < 7; n++, d += 16384) make_td(&td[n], &td[n + 1], 1, tog_in, (u32)(unsigned long)p + d, len - d > 16384 ? 16384 : len - d, 0);
    td[n - 1].next = 1; td[n - 1].token |= 1u << 15;
    if (run(dev_addr, bin, bin_mps, n) < 0) { control(dev_addr, 64, 0x02, 1, 0, bin | 0x80, 0, 0); tog_in = 0; return -1; }
    tog_in = td[n - 1].token >> 31;
    for (int i = 0; i < n; i++) got += (len - i * 16384 > 16384 ? 16384 : len - i * 16384) - (int)((td[i].token >> 16) & 0x7FFF);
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
        if (in && direct(data + done, len - done)) part = len - done > 7 * 16384 ? 7 * 16384 : len - done;
        int n = part > 16384 ? bulk_in_direct(data + done, part) : bulk(in, data + done, part);
        if (n <= 0) break;
        done += n;
        if (n < part) break;
    }
    if (bulk(1, csw, 13) != 13) return -1;
    u32 s2;
    memcpy(&s2, csw, 4);
    return s2 == 0x53425355 ? csw[12] : -1;
}

static int disk_rw1(u32 lba, int count, void *buf, int write);
static int disk_rw(u32 lba, int count, void *buf, int write)
{
    lock();
    int r = disk_rw1(lba, count, buf, write);
    unlock();
    return r;
}
static int disk_rw1(u32 lba, int count, void *buf, int write)
{
    u8 *p = buf;
    while (count > 0) {
        int n = count > 32 ? 32 : count;                /* по 16 КБ за команду */
        if (!write && direct(p, count * 512)) n = count > 128 ? 128 : count;   /* (4.6) чтение страницами — по 64 КБ */
        u8 cb[10] = { write ? 0x2A : 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, n >> 8, n, 0 };
        if (scsi(cb, 10, p, n * 512, !write) != 0 && scsi(cb, 10, p, n * 512, !write) != 0) return 0;
        lba += n; count -= n; p += n * 512;
    }
    return 1;
}
int ehci_disk_present(void) { return disk_ok; }
u32 ehci_disk_sectors(void) { return blocks; }
int ehci_disk_read(u32 lba, int count, void *buf) { return disk_ok == 2 ? uhci_disk_rw(lba, count, buf, 0) : disk_ok && disk_rw(lba, count, buf, 0); }
int ehci_disk_write(u32 lba, int count, const void *buf) { return disk_ok == 2 ? uhci_disk_rw(lba, count, (void *)buf, 1) : disk_ok && disk_rw(lba, count, (void *)buf, 1); }
const char *ehci_info(void) { return info; }
void usb_note(const char *l) { if (strlen(info) + strlen(l) + 3 < sizeof(info)) ksprintf(info + strlen(info), "%s%s", info[0] ? "; " : "", l); }   /* для lsusb */

/* ---------- (4.7) адаптер USB — Ethernet: трубы для usbnet.c ----------
   Две постоянные очереди (приём и отправка) стоят в асинхронном списке
   за qh0. Задания — по кругу: контроллер доходит до неактивного и ждёт,
   пока мы его включим. */
#define NRX 32
struct enet { struct qh in, out; struct qtd rx[NRX] __attribute__((aligned(64))), tx[UNET_NTX]; };
#define N ((struct enet *)(UNET_MEM + UNET_RX + UNET_NTX * 2048))
_Static_assert(UNET_RX + UNET_NTX * 2048 + sizeof(struct enet) <= 0x60000, "ehci: сеть не влезает");
static int net_cur, only_net, na, nmps, nport, nin, nout, nin_mps, nout_mps, nsz, nn, nr, nt;
static int en_ctrl(u8 rt, u8 req, u32 val, u32 idx, int len, void *b)
{
    static u8 none[512];
    lock();
    u32 keep = op; int kc = cur;
    op = net_op; cur = net_cur;
    int r = control(na, nmps, rt, req, val, idx, len, b ? b : none);
    op = keep; cur = kc;
    unlock();
    return r;
}
static int en_open(int bin_, int inm, int bout_, int outm, int cfg)
{
    nin = bin_; nin_mps = inm; nout = bout_; nout_mps = outm;
    return en_ctrl(0x00, 9, cfg, 0, 0, 0) >= 0;
}
static u32 nrd(int r) { return *(volatile u32 *)(net_op + r); }
static void nwr(int r, u32 v) { *(volatile u32 *)(net_op + r) = v; }
static void nqh(struct qh *q, int ep, int mps, struct qtd *t)
{
    q->ep1 = (u32)na | (u32)ep << 8 | 2u << 12 | (u32)mps << 16;        /* DATA0/DATA1 контроллер ведёт сам */
    q->ep2 = 1u << 30;
    q->next = (u32)t; q->alt = 1;
}
static void td_go(struct qtd *t, int pid, u32 buf, int len)           /* включить задание; следующее уже записано в next */
{
    t->buf[0] = buf;
    for (int i = 1; i < 5; i++) t->buf[i] = (buf & ~0xFFFu) + i * 4096;
    __asm__ volatile("" : : : "memory");
    t->token = (u32)len << 16 | 1u << 15 | 3u << 10 | (u32)pid << 8 | 0x80;
}
static u8 *nbuf(int i) { return UNET_MEM + (u32)i * nsz; }
static void en_stop(void)                                                /* убрать наши очереди из списка */
{
    if (!net_first) return;
    lock();
    nwr(USBCMD, nrd(USBCMD) & ~0x20u);
    for (int i = 0; i < 100000 && (nrd(USBSTS) & 0x8000); i++) __asm__ volatile("pause");
    net_first = 0;
    unlock();
}
static struct unet_hw en_hw;
static void en_run(void)
{
    nsz = en_hw.rxsz; nn = UNET_RX / nsz; if (nn > NRX) nn = NRX;
    memset(N, 0, sizeof(*N));
    nr = nt = 0;
    for (int i = 0; i < nn; i++) { N->rx[i].next = (u32)&N->rx[(i + 1) % nn]; N->rx[i].alt = 1; td_go(&N->rx[i], 1, (u32)nbuf(i), nsz); }
    for (int i = 0; i < UNET_NTX; i++) { N->tx[i].next = (u32)&N->tx[(i + 1) % (UNET_NTX)]; N->tx[i].alt = 1; }
    nqh(&N->in, nin, nin_mps, &N->rx[0]);
    nqh(&N->out, nout, nout_mps, &N->tx[0]);
    N->in.link = (u32)&N->out | 2; N->out.link = (u32)&qhs[net_cur] | 2;
    net_first = &N->in;
    /* запустить список: пустая передача GET_STATUS поставит qh0 первым и больше его не выключит */
    u8 st[2];
    en_ctrl(0x80, 0, 0, 0, 2, st);
}
static u8 *en_txbuf(void) { return net_first && !(N->tx[nt].token & 0x80) && !(N->tx[(nt + 1) % (UNET_NTX)].token & 0x80) ? UNET_MEM + UNET_RX + (u32)nt * 2048 : 0; }
static int en_tx(int len)
{
    u32 b = (u32)(UNET_MEM + UNET_RX + (u32)nt * 2048);
    int one = nt;
    nt = (nt + 1) % (UNET_NTX);
    if (len % nout_mps == 0) { td_go(&N->tx[nt], 0, b, 0); nt = (nt + 1) % (UNET_NTX); }     /* ровно по пакетам — пустой в конец */
    td_go(&N->tx[one], 0, b, len);
    return 1;
}
static int en_rx(u8 **p)
{
    if (!net_first || (N->rx[nr].token & 0xC0)) return 0;               /* ещё идёт; 0x40 — остановилась: починит ehci_rescan */
    *p = nbuf(nr);
    return nsz - (int)(N->rx[nr].token >> 16 & 0x7FFF);
}
static void en_done(void) { if (net_first) { td_go(&N->rx[nr], 1, (u32)nbuf(nr), nsz); nr = (nr + 1) % nn; } }
static struct unet_hw en_hw = { en_ctrl, en_open, en_run, en_stop, en_rx, en_done, en_txbuf, en_tx, 0 };
static int net_probe(int addr, int mps, int port, const u8 *dd)
{
    na = addr; nmps = mps; nport = port; net_op = op; net_cur = cur;
    if (!unet_probe(&en_hw, dd)) { if (!net_first) net_op = 0; return 0; }
    char l[80];
    ksprintf(l, "port %d: high-speed (480 Mbit/s), ID %04x:%04x, network", port + 1, dd[8] | dd[9] << 8, dd[10] | dd[11] << 8);
    klog(l); usb_note(l);
    return 1;
}

/* ---------- (4.7) веб-камера: трубы для uvc.c ----------
   Изохронные передачи идут не по кругу QH, а по расписанию: таблица на
   1024 кадра (мс), в каждой клетке — запись iTD: 8 микрокадров по 125 мкс.
   Записей 32, клетки указывают на них по кругу. */
#define NIT 32
struct itd { volatile u32 next, tr[8], buf[7], hi[7], pad[9]; };
#define FL  ((volatile u32 *)CAM_MEM)
#define IT  ((struct itd *)(CAM_MEM + 0x1000))
_Static_assert(sizeof(struct itd) == 128, "ehci: itd");
static u32 cop; static int ccur, ca, cmps, cport, csize, cstep, ch, chooked; static volatile int crun;
static void (*cold)(void);
static int ec_ctrl(u8 rt, u8 req, u32 val, u32 idx, int len, void *b)
{
    static u8 none[8];
    if (!cop || len > 4096) return -1;
    lock();
    u32 keep = op; int kc = cur;
    op = cop; cur = ccur;
    int r = control(ca, cmps, rt, req, val, idx, len, b ? b : none);
    op = keep; cur = kc;
    unlock();
    return r;
}
static void it_go(int i)
{
    struct itd *t = &IT[i];
    for (int j = 0; j < 8; j += cstep) { u32 at = j * csize; t->tr[j] = 1u << 31 | (u32)csize << 16 | (at >> 12) << 12 | (at & 4095); }
}
static int ec_open(int ep, int iso, int mps, int burst, int mult, int iv, int size)
{
    (void)mult;
    if (!iso || !cop) return 0;                          /* камеры с обычной точкой — только через xHCI */
    csize = size; cstep = iv >= 4 ? 8 : iv < 1 ? 1 : 1 << (iv - 1);
    memset(IT, 0, NIT * sizeof(struct itd));
    for (int i = 0; i < NIT; i++) {
        u32 b = (u32)CAM_PKT + i * 24576;
        IT[i].next = 1;
        for (int k = 0; k < 7; k++) IT[i].buf[k] = b + k * 4096;
        IT[i].buf[0] |= (u32)ep << 8 | (u32)ca; IT[i].buf[1] |= 1u << 11 | (u32)mps; IT[i].buf[2] |= burst + 1;
    }
    for (int i = 0; i < 1024; i++) FL[i] = (u32)&IT[i % NIT];
    return 1;
}
static void ec_poll(void)
{
    if (cold) cold();
    for (int k = 0; crun && k < NIT; k++) {
        struct itd *t = &IT[ch];
        for (int j = 0; j < 8; j += cstep) if (t->tr[j] >> 31) return;                    /* ещё не дошло */
        for (int j = 0; j < 8; j += cstep) { u32 v = t->tr[j]; int n = v >> 28 & 7 ? -1 : (int)(v >> 16 & 0xFFF); if (n <= csize) uvc_packet(CAM_PKT + ch * 24576 + j * csize, n); }
        it_go(ch);
        ch = (ch + 1) % NIT;
    }
}
static void ec_sched(int on)                             /* включить или выключить расписание */
{
    volatile u32 *cmd = (volatile u32 *)(cop + USBCMD), *sts = (volatile u32 *)(cop + USBSTS);
    lock();
    if (on) { *(volatile u32 *)(cop + 0x14) = (u32)FL; *cmd = (*cmd & ~0xCu) | 0x10; }
    else *cmd &= ~0x10u;
    for (int i = 0; i < 100000 && !(*sts & 0x4000) == on; i++) __asm__ volatile("pause");
    unlock();
}
static void ec_run(void)
{
    ch = 0;
    u32 fr = *(volatile u32 *)(cop + 0x0C) >> 3;
    ch = (fr + 2) % NIT;
    for (int i = 0; i < NIT; i++) it_go(i);
    crun = 1;
    irq_off();
    if (!chooked) { cold = timer_hook2; timer_hook2 = ec_poll; chooked = 1; }
    irq_on();
    ec_sched(1);
}
static void ec_close(void)
{
    crun = 0;
    ec_sched(0);
    irq_off();
    if (chooked && timer_hook2 == ec_poll) { timer_hook2 = cold; chooked = 0; }
    irq_on();
}
static struct uvc_hw ec_hw = { ec_ctrl, ec_open, ec_run, ec_close };
static int cam_probe(int addr, int mps, int port, const u8 *dd)
{
    ca = addr; cmps = mps; cport = port; cop = op; ccur = cur;
    if (!uvc_probe(&ec_hw, dd)) { cop = 0; return 0; }
    char l[80];
    ksprintf(l, "port %d: high-speed (480 Mbit/s), ID %04x:%04x, camera", port + 1, dd[8] | dd[9] << 8, dd[10] | dd[11] << 8);
    klog(l); usb_note(l);
    return 1;
}

/* Устройство на порту (уже сброшенное, быстрое): адрес, описание, флешка? */
static void probe(int port)
{
    static u8 d[256];
    if (control(0, 64, 0x80, 6, 0x0100, 0, 8, d) < 8) return;
    int mps = d[7] ? d[7] : 64;
    int me = disk_ok || net_first || cop ? 2 + port : 1;                    /* (4.7) устройств может быть два */
    if (control(0, mps, 0x00, 5, me, 0, 0, 0) < 0) return;           /* SET_ADDRESS */
    wait_ms(5);
    if (control(me, mps, 0x80, 6, 0x0100, 0, 18, d) < 18) return;
    if (!net_first && net_probe(me, mps, port, d)) return;
    if (!cop && cam_probe(me, mps, port, d)) return;
    if (disk_ok || net_first || only_net) return;                                /* второй флешкой не занимаемся; а с адаптером её ищет запуск */
    u16 vid = d[8] | d[9] << 8, pid = d[10] | d[11] << 8;
    int n = control(me, mps, 0x80, 6, 0x0200, 0, 255, d);
    int cfg = n > 5 ? d[5] : 1, cls = 0, proto = 0, gi = 0;
    bin = bout = 0;
    for (int p = 0; n > 9 && p + 2 <= n && d[p]; p += d[p]) {
        if (d[p + 1] == 4 && !gi) { cls = d[p + 5]; proto = d[p + 7]; gi = 1; }
        if (d[p + 1] == 5 && (d[p + 3] & 3) == 2) {
            if (d[p + 2] & 0x80) { bin = d[p + 2] & 15; bin_mps = d[p + 4] | d[p + 5] << 8; }
            else { bout = d[p + 2] & 15; bout_mps = d[p + 4] | d[p + 5] << 8; }
        }
    }
    ksprintf(info, "port %d: high-speed (480 Mbit/s), ID %04x:%04x, class %d", port + 1, vid, pid, cls);
    klog(info);
    if (cls != 8 || proto != 0x50 || !bin || !bout) return;
    control(me, mps, 0x00, 9, cfg, 0, 0, 0);                        /* SET_CONFIGURATION */
    dev_addr = me; tog_in = tog_out = 0;
    u8 cb[10], cap8[8];
    for (int i = 0; i < 10; i++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; wait_ms(50); }
    memset(cb, 0, 10); cb[0] = 0x25;
    if (scsi(cb, 10, cap8, 8, 1) != 0) return;
    if (((u32)cap8[4] << 24 | cap8[5] << 16 | cap8[6] << 8 | cap8[7]) != 512) return;
    blocks = ((u32)cap8[0] << 24 | cap8[1] << 16 | cap8[2] << 8 | cap8[3]) + 1;
    dport = port; dcur = cur; disk_ok = 1; usb_disk_gen++;
    if (hot) klog("USB: flash drive connected");
    ksprintf(info + strlen(info), ", flash drive %u MB", blocks / 2048);
}

/* При загрузке (до OHCI): забрать у BIOS, сбросить, найти быстрые
   устройства; медленные отдать компаньону (OHCI) */
static void one_ehci(u32 dev);
static u32 ops[4]; static int opn[4], nops;             /* (4.7) регистры и порты каждого контроллера: искать новые устройства */
int ehci_init(void)
{
    if (ready) return 0;
    ready = 1;
    u32 dev;
    for (int k = 0; k < 4 && (dev = pci_class_at(0x0C0320, k)) != 0; k++) {   /* (4.4) их бывает два; (4.7) смотрим все: камера может быть на другом */
        u32 keep = op; int kc = cur, had = disk_ok;
        one_ehci(dev);
        if (had) { op = keep; cur = kc; }                /* флешка осталась на прежнем */
    }
    wait_ms(100);                                        /* отданные порты: дать устройствам проснуться */
    uhci_init();                                         /* медленные устройства на платах Intel и VIA */
    if (!disk_ok && uhci_disk_sectors()) { blocks = uhci_disk_sectors(); disk_ok = 2; }
    return 1;
}
static void one_port(int p, int power)
{
    u32 s = rd(PORTSC + p * 4) & ~0x2Au;             /* 0x2A — флажки «изменилось»: единица их сбрасывает */
    if (power) { wr(PORTSC + p * 4, s | (1u << 12)); wait_ms(20); s = rd(PORTSC + p * 4); }   /* питание */
    if (!(s & 1)) return;
    if (((s >> 10) & 3) == 1) { wr(PORTSC + p * 4, s | (1u << 13)); return; }   /* медленное — компаньону */
    wr(PORTSC + p * 4, (s | (1u << 8)) & ~4u);       /* сброс порта */
    wait_ms(50);
    wr(PORTSC + p * 4, rd(PORTSC + p * 4) & ~(1u << 8));
    for (int i = 0; i < 50 && (rd(PORTSC + p * 4) & (1u << 8)); i++) wait_ms(1);
    wait_ms(10);
    s = rd(PORTSC + p * 4);
    if (!(s & 4)) { wr(PORTSC + p * 4, s | (1u << 13)); return; }   /* не включился — это USB 1.1: компаньону */
    int had = disk_ok, hadn = net_first != 0, hadc = cop != 0;
    if (!disk_ok || !net_first || !cop) probe(p);
    if ((!had && disk_ok) || (!hadn && net_first) || (!hadc && cop)) return;                   /* (4.4) флешка — наша; всё остальное (мышь, клавиатура) — компаньону */
    wr(PORTSC + p * 4, rd(PORTSC + p * 4) | (1u << 13));
}
/* (4.7) Раз в секунду: на свободный порт воткнули быстрое устройство — вдруг это сеть */
void ehci_rescan(void)
{
    static volatile int busy;
    static int fixes;
    if (!nops || busy) return;
    busy = 1;
    if (net_first) {
        if (!(nrd(PORTSC + nport * 4) & 1) || (nrd(PORTSC + nport * 4) & 2)) { nwr(PORTSC + nport * 4, (nrd(PORTSC + nport * 4) & ~0x2Au) | 2); en_stop(); unet_gone(); }
        else if (((N->in.token | N->out.token) & 0x40) && fixes < 20) {             /* точка остановилась: сбросить и начать заново */
            fixes++;
            en_stop();
            en_ctrl(0x02, 1, 0, nin | 0x80, 0, 0); en_ctrl(0x02, 1, 0, nout, 0, 0);
            en_run();
            klog("USB network: restarted after an error");
        }
    }
    if (disk_ok == 1) {                              /* флешку вынули: забыть её; вставят другую — возьмём ниже */
        u32 s = *(volatile u32 *)(ops[dcur] + PORTSC + dport * 4);
        if (!(s & 1) || (s & 2)) { lock(); disk_ok = 0; usb_disk_gen++; unlock(); klog("USB: a flash drive was unplugged"); }
    }
    if (cop) {
        volatile u32 *r = (volatile u32 *)(cop + PORTSC + cport * 4);
        if (!(*r & 1) || (*r & 2)) { *r = (*r & ~0x2Au) | 2; if (crun) ec_close(); cop = 0; uvc_gone(); }
    }
    for (int c = 0; c < nops && (!net_first || !cop || !disk_ok); c++) {
        for (int p = 0; p < opn[c] && (!net_first || !cop || !disk_ok); p++) {
            volatile u32 *r = (volatile u32 *)(ops[c] + PORTSC + p * 4);
            u32 s = *r;
            if (!(s & 2)) continue;                     /* CSC: ничего не менялось */
            *r = (s & ~0x2Au) | 2;
            if (!(s & 1) || (s & 0x2000)) continue;
            wait_ms(100);
            lock();
            { u32 keep = op; int kc = cur; op = ops[c]; cur = c; int had = disk_ok; only_net = had; hot = 1; one_port(p, 0); only_net = 0; if (had || !disk_ok) { op = keep; cur = kc; } }
            unlock();
            fixes = 0;
        }
    }
    busy = 0;
}
static void one_ehci(u32 dev)
{
    cur = nops;
    pci_cfg_w(dev, 4, pci_cfg_r(dev, 4) | 0x6);
    cap = pci_cfg_r(dev, 0x10) & ~0xFFu;
    paging_map_4mb(cap & 0xFFC00000u);
    op = cap + (*(volatile u8 *)cap);
    u32 hcs = *(volatile u32 *)(cap + 4), hcc = *(volatile u32 *)(cap + 8);
    ports = hcs & 15;
    int eecp = (hcc >> 8) & 0xFF;                        /* у BIOS — забрать */
    if (eecp >= 0x40) {
        pci_cfg_w(dev, eecp, pci_cfg_r(dev, eecp) | (1u << 24));
        for (int i = 0; i < 100 && (pci_cfg_r(dev, eecp) & (1u << 16)); i++) wait_ms(10);
    }
    wr(USBCMD, rd(USBCMD) & ~1u);
    for (int i = 0; i < 100 && !(rd(USBSTS) & 0x1000); i++) wait_ms(1);
    wr(USBCMD, 2);                                       /* сброс */
    for (int i = 0; i < 100 && (rd(USBCMD) & 2); i++) wait_ms(1);
    wr(CTRLSEG, 0);
    wr(USBINTR, 0);
    wr(USBCMD, 1 | (8u << 16));                          /* работать */
    wr(CONFIG, 1);                                       /* все порты — к EHCI */
    wait_ms(20);
    opn[nops] = ports; ops[nops++] = op;                /* cur — наш номер, не больше четырёх (ehci_init) */
    for (int p = 0; p < ports; p++) one_port(p, hcs & 0x10);
}
