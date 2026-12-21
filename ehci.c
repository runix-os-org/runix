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

struct qtd { volatile u32 next, alt, token, buf[5]; } __attribute__((aligned(32)));
struct qh  { volatile u32 link, ep1, ep2, cur; volatile u32 next, alt, token, buf[5]; u32 pad[4]; } __attribute__((aligned(32)));

static struct qh qh0;
static struct qtd td[8];
static u8 setup_pkt[8] __attribute__((aligned(32)));
static u8 dbuf[16384] __attribute__((aligned(4096)));    /* 4 страницы: одно задание — до 16 КБ */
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
u32  pci_cfg_r(u32 pa, int r)        { outl(0xCF8, pa | (r & 0xFC)); return inl(0xCFC); }
void pci_cfg_w(u32 pa, int r, u32 v) { outl(0xCF8, pa | (r & 0xFC)); outl(0xCFC, v); }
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

/* Выполнить цепочку заданий td[0..n-1] для устройства addr, точки ep */
static int run(int addr, int ep, int mps, int n)
{
    wr(USBCMD, rd(USBCMD) & ~0x20u);                     /* выключить асинхронный список */
    for (int i = 0; i < 1000 && (rd(USBSTS) & 0x8000); i++) __asm__ volatile("pause");
    memset((void *)&qh0, 0, sizeof(qh0));
    qh0.link = (u32)&qh0 | 2;                            /* по кругу: сам на себя (тип — QH) */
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
    wr(USBCMD, rd(USBCMD) & ~0x20u);
    for (int i = 0; i < n; i++) if (td[i].token & 0x7C) return -1;     /* ошибка, "стоп", потеря */
    if (last->token & 0x80) return -1;                   /* не дождались */
    return 1;
}

/* control-передача (данные IN или без данных) */
static int control(int addr, int mps, u8 rt, u8 req, u16 val, u16 idx, int len, void *out)
{
    setup_pkt[0] = rt; setup_pkt[1] = req; setup_pkt[2] = val; setup_pkt[3] = val >> 8;
    setup_pkt[4] = idx; setup_pkt[5] = idx >> 8; setup_pkt[6] = len; setup_pkt[7] = len >> 8;
    int n = 0;
    make_td(&td[n], &td[n + 1], 2, 0, (u32)setup_pkt, 8, 0); n++;
    if (len) { make_td(&td[n], &td[n + 1], 1, 1, (u32)dbuf, len, 0); n++; }
    make_td(&td[n], 0, len ? 0 : 1, 1, 0, 0, 1); n++;    /* подтверждение — в обратную сторону */
    if (run(addr, 0, mps, n) < 0) return -1;
    int got = len ? len - (int)((td[1].token >> 16) & 0x7FFF) : 0;
    if (len && out) memcpy(out, dbuf, got);
    return got;
}

/* ---------- флешка (Bulk-Only + SCSI), как в usb.c ---------- */
static int dev_addr, bin, bout, bin_mps, bout_mps, tog_in, tog_out, disk_ok;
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
        int n = count > 32 ? 32 : count;                /* по 16 КБ за команду */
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

/* Устройство на порту (уже сброшенное, быстрое): адрес, описание, флешка? */
static void probe(int port)
{
    static u8 d[256];
    if (control(0, 64, 0x80, 6, 0x0100, 0, 8, d) < 8) return;
    int mps = d[7] ? d[7] : 64;
    if (control(0, mps, 0x00, 5, 1, 0, 0, 0) < 0) return;            /* SET_ADDRESS 1 */
    wait_ms(5);
    if (control(1, mps, 0x80, 6, 0x0100, 0, 18, d) < 18) return;
    u16 vid = d[8] | d[9] << 8, pid = d[10] | d[11] << 8;
    int n = control(1, mps, 0x80, 6, 0x0200, 0, 255, d);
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
    control(1, mps, 0x00, 9, cfg, 0, 0, 0);                         /* SET_CONFIGURATION */
    dev_addr = 1; tog_in = tog_out = 0;
    u8 cb[10], cap8[8];
    for (int i = 0; i < 10; i++) { memset(cb, 0, 10); if (scsi(cb, 6, 0, 0, 0) == 0) break; wait_ms(50); }
    memset(cb, 0, 10); cb[0] = 0x25;
    if (scsi(cb, 10, cap8, 8, 1) != 0) return;
    if (((u32)cap8[4] << 24 | cap8[5] << 16 | cap8[6] << 8 | cap8[7]) != 512) return;
    blocks = ((u32)cap8[0] << 24 | cap8[1] << 16 | cap8[2] << 8 | cap8[3]) + 1;
    disk_ok = 1;
    ksprintf(info + strlen(info), ", flash drive %u MB", blocks / 2048);
}

/* При загрузке (до OHCI): забрать у BIOS, сбросить, найти быстрые
   устройства; медленные отдать компаньону (OHCI) */
static void one_ehci(u32 dev);
int ehci_init(void)
{
    if (ready) return 0;
    ready = 1;
    u32 dev;
    for (int k = 0; k < 4 && (dev = pci_class_at(0x0C0320, k)) != 0 && !disk_ok; k++) one_ehci(dev);   /* (4.4) их бывает два */
    wait_ms(100);                                        /* отданные порты: дать устройствам проснуться */
    uhci_init();                                         /* медленные устройства на платах Intel и VIA */
    if (!disk_ok && uhci_disk_sectors()) { blocks = uhci_disk_sectors(); disk_ok = 2; }
    return 1;
}
static void one_ehci(u32 dev)
{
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
    for (int p = 0; p < ports; p++) {
        u32 s = rd(PORTSC + p * 4);
        if (hcs & 0x10) { wr(PORTSC + p * 4, s | (1u << 12)); wait_ms(20); s = rd(PORTSC + p * 4); }   /* питание */
        if (!(s & 1)) continue;
        if (((s >> 10) & 3) == 1) { wr(PORTSC + p * 4, s | (1u << 13)); continue; }   /* медленное — компаньону */
        wr(PORTSC + p * 4, (s | (1u << 8)) & ~4u);       /* сброс порта */
        wait_ms(50);
        wr(PORTSC + p * 4, rd(PORTSC + p * 4) & ~(1u << 8));
        for (int i = 0; i < 50 && (rd(PORTSC + p * 4) & (1u << 8)); i++) wait_ms(1);
        wait_ms(10);
        s = rd(PORTSC + p * 4);
        if (!(s & 4)) { wr(PORTSC + p * 4, s | (1u << 13)); continue; }   /* не включился — это USB 1.1: компаньону */
        int had = disk_ok;
        if (!disk_ok) probe(p);
        if (!had && disk_ok) continue;                   /* (4.4) флешка — наша; всё остальное (мышь, клавиатура) — компаньону */
        wr(PORTSC + p * 4, rd(PORTSC + p * 4) | (1u << 13));
    }
}
