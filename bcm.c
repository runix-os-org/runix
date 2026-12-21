/* ============================================================
   bcm.c — проводная карта Broadcom NetLink BCM5906 / BCM5906M
   (14E4:1712, 14E4:1713), 10/100 Мбит. Стоит во многих ноутбуках
   2007–2009 годов (Acer Aspire 5315 и др.).

   Карта из семейства Tigon3 (tg3). Порядок настройки взят из
   драйверов tg3 в iPXE и Linux (GPL), сокращён до одного чипа 5906.
   Как и e1000.c — без прерываний, опросом:
     - кольцо "отдал карте" (std): адреса пустых буферов;
     - кольцо "вернула карта" (return): пришедшие пакеты;
     - кольцо отправки: 512 записей, буферов 8;
     - "блок состояния" — карта сама пишет в нашу память,
       сколько приняла и сколько отправила.
   Регистры — в памяти (BAR0). "Почтовые ящики" у 5906 — тоже
   в памяти, по адресу 0x5600 + номер ящика.
   Если что-то не так, bcm_diag объясняет (команда net).
   ============================================================ */
#include "runix.h"

#define RX_N 16                     /* буферов приёма */
#define TX_N 8                      /* буферов отправки */
#define RING 512                    /* у 5906 кольца всегда по 512 */
#define BUFSZ 1536

struct bd  { u32 hi, lo, len_flags, vlan; };                          /* отправка */
struct rbd { u32 hi, lo, idx_len, type_flags, csum, err_vlan, r1, opaque; };   /* приём */

/* (4.4) кольца и буферы — в KBUF (52 МБ, runix.h): переменным ядра тесно. 0x250000..0x264000 */
#define BM (KBUF + 0x250000)
#define std   ((struct rbd *)(BM))                 /* 16 КБ */
#define rret  ((struct rbd *)(BM + 0x4000))        /* 16 КБ */
#define txr   ((struct bd *)(BM + 0x8000))         /* 8 КБ */
#define stblk ((volatile u32 *)(BM + 0xA000))      /* блок состояния (0x50 байт) */
#define rxbuf ((u8 (*)[BUFSZ])(BM + 0xB000))       /* 16 x 1536 */
#define txbuf ((u8 (*)[BUFSZ])(BM + 0x11000))      /* 8 x 1536, до 0x264000 */
static volatile u32 *reg;
static int pbus, pdev, pcie, link, speed100, full;
static u32 misc_ctrl, grc_mode, mac_mode, rx_ptr, rx_prod, tx_prod;
static u8 mac[6];
static u32 nrx, ntx, nerr;
char bcm_diag[128];                 /* для команды net: что с картой */

static void ud(int n) { for (int i = 0; i < n; i++) inb(0x80); }   /* ~1 мкс */
static u32 cfgr(int r) { outl(0xCF8, 0x80000000u | pbus << 16 | pdev << 11 | (r & 0xFC)); return inl(0xCFC); }
static void cfgw(int r, u32 v) { outl(0xCF8, 0x80000000u | pbus << 16 | pdev << 11 | (r & 0xFC)); outl(0xCFC, v); }
static u32 rd(u32 r) { return reg[r / 4]; }
static void wr(u32 r, u32 v) { reg[r / 4] = v; }
static void wrf(u32 r, u32 v, int us) { reg[r / 4] = v; (void)reg[r / 4]; if (us) ud(us); }
static void mbox(u32 r, u32 v) { reg[(0x5600 + r) / 4] = v; }       /* у 5906 ящики — в памяти */
/* память самой карты (SRAM) — через окно в настройках PCI */
static void memw(u32 off, u32 v) { if (off >= 0x300 && off < 0x4000) return; cfgw(0x7C, off); cfgw(0x84, v); cfgw(0x7C, 0); }
static u32 memr(u32 off) { cfgw(0x7C, off); u32 v = cfgr(0x84); cfgw(0x7C, 0); return v; }

/* PHY (кусок, который говорит с кабелем) — через MI */
static int phyr(int r, u32 *v)
{
    wrf(0x44C, 1u << 21 | (u32)r << 16 | 0x08000000 | 0x20000000, 0);
    for (int i = 0; i < 5000; i++) {
        ud(10);
        u32 f = rd(0x44C);
        if (!(f & 0x20000000)) { ud(5); *v = rd(0x44C) & 0xFFFF; return 0; }
    }
    *v = 0; return -1;
}
static void phyw(int r, u32 v)
{
    wrf(0x44C, 1u << 21 | (u32)r << 16 | (v & 0xFFFF) | 0x04000000 | 0x20000000, 0);
    for (int i = 0; i < 5000; i++) { ud(10); if (!(rd(0x44C) & 0x20000000)) { ud(5); return; } }
}

static int find_cap(int id)
{
    if (!(cfgr(4) >> 16 & 0x10)) return 0;
    int p = cfgr(0x34) & 0xFC;
    for (int n = 0; p && n < 48; n++) {
        u32 v = cfgr(p);
        if ((v & 0xFF) == (u32)id) return p;
        p = (v >> 8) & 0xFC;
    }
    return 0;
}

static void phy_reset(void)
{
    wrf(0x6804, rd(0x6804) & ~0x00200000u, 40);       /* GRC_MISC_CFG: снять EPHY_IDDQ (PHY включён) */
    u32 v;
    phyr(1, &v); phyr(1, &v);
    phyw(0, 0x8000);                                  /* BMCR: сброс */
    for (int i = 0; i < 5000; i++) { ud(10); if (!phyr(0, &v) && !(v & 0x8000)) break; }
    phyw(0x17, 0x12);                                 /* FET_PTEST: напряжение выхода (так у 5906) */
    if (!phyr(0x1F, &v)) {                            /* auto-MDIX: любой кабель (прямой и кросс) */
        phyw(0x1F, v | 0x80);
        u32 m;
        if (!phyr(0x10, &m)) phyw(0x10, m | 0x4000);
        phyw(0x1F, v);
    }
}

/* есть ли связь по кабелю; если появилась — подстроить MAC под скорость */
static void link_check(void)
{
    u32 bmsr = 0, aux = 0;
    phyr(1, &bmsr); phyr(1, &bmsr);
    int up = (bmsr & 4) != 0;
    if (up == link) return;
    link = up;
    if (up) {
        for (int i = 0; i < 200; i++) { if (!phyr(0x19, &aux) && aux) break; ud(10); }
        speed100 = (aux & 8) != 0; full = (aux & 1) != 0;
    }
    mac_mode = (mac_mode & ~0x0Eu) | 0x04;            /* порт MII (10/100) */
    if (up && !full) mac_mode |= 0x02;                /* полудуплекс */
    wrf(0x400, mac_mode, 40);
    klog(up ? (speed100 ? (full ? "bcm: cable link 100 Mbit full" : "bcm: cable link 100 Mbit half")
                        : (full ? "bcm: cable link 10 Mbit full" : "bcm: cable link 10 Mbit half"))
            : "bcm: cable link lost");
}

static int chip_reset(void)
{
    u32 cmd = cfgr(4), clat = cfgr(0x0C);
    memw(0xB50, 0x4B657654);                          /* "драйвер сбрасывает карту" для её прошивки */
    for (int i = 0; i < 32; i++) stblk[i] = 0;
    u32 val = 1;                                      /* CORECLK_RESET */
    if (pcie) {
        if (rd(0x7E2C) == 0x60) wr(0x7E2C, 0x20);     /* PCIe 1.0a */
        wr(0x6804, 1u << 29); val |= 1u << 29;
    }
    wr(0x5100, rd(0x5100) | 0x08000000);              /* VCPU_STATUS: DRV_RESET */
    wr(0x6890, rd(0x6890) & ~0x00400000u);            /* VCPU: не держать остановленным */
    val |= 0x04000000;                                /* KEEP_GPHY_POWER */
    wr(0x6804, val);
    ud(120); (void)cfgr(4); ud(120);
    if (pcie) {
        u32 dc = cfgr(pcie + 8);
        dc &= ~(0x0010u | 0x0800u | 0x00E0u);          /* без relaxed / no snoop, пакет 128 байт */
        cfgw(pcie + 8, (dc & 0xFFFF) | 0x000F0000);    /* + сбросить ошибки (DEVSTA) */
    }
    cfgw(0x68, misc_ctrl);
    cfgw(0x70, 0x60);
    cfgw(4, cmd);
    cfgw(0x0C, (cfgr(0x0C) & ~0xFFFFu) | (clat & 0xFFFF));
    wr(0x4000, 2);                                    /* MEMARB: вкл */
    wr(0x6800, grc_mode);
    wrf(0x400, 0, 40);
    int i;
    for (i = 0; i < 200; i++) { if (rd(0x5100) & 0x04000000) break; ud(100); }   /* прошивка готова */
    if (pcie) wr(0x7C00, rd(0x7C00) | 1u << 25);
    return i < 200;
}

static void say(const char *s) { ksprintf(bcm_diag, "Broadcom BCM5906: %s", s); klog(bcm_diag); }

int bcm_init(void)
{
    static const u16 ids[] = { 0x1712, 0x1713, 0 };
    int found = 0;
    for (int b = 0; b < 16 && !found; b++)
        for (int d = 0; d < 32 && !found; d++) {
            pbus = b; pdev = d;
            u32 id = cfgr(0);
            if ((id & 0xFFFF) != 0x14E4) continue;
            for (int k = 0; ids[k]; k++) if ((id >> 16) == ids[k]) found = 1;
        }
    if (!found) return 0;
    if (1024 + BOOT_MEM_KB < (KBUF + KBUF_SIZE) / 1024) { say("needs 64 MB of memory"); return 0; }
    cfgw(4, cfgr(4) | 6);                             /* память + bus master */
    u32 bar = cfgr(0x10);
    if ((bar & 6) == 4 && cfgr(0x14)) { say("registers above 4 GB, not supported"); return 0; }
    u32 base = bar & ~0xFu;
    if (!base) { say("no register address (BAR0)"); return 0; }
    paging_map_4mb_nc(base);
    paging_map_4mb_nc(base + 0x400000);
    reg = (volatile u32 *)(unsigned long)base;

    /* регистры: порядок слов, доступ, прерывания — выкл */
    u32 m = cfgr(0x68);
    misc_ctrl = 0x02 | 0x08 | 0x80 | 0x10 | (m & 0xFFFF0000u);
    u32 rev = m >> 16;
    if ((rev >> 12) != 0x0C) { ksprintf(bcm_diag, "Broadcom: chip %04x is not 5906, no driver yet", rev); klog(bcm_diag); return 0; }
    misc_ctrl |= 0x200;                               /* TAGGED_STATUS */
    cfgw(0x68, misc_ctrl);
    pcie = find_cap(0x10);
    int pm = find_cap(0x01);
    if (pm) cfgw(pm + 4, (cfgr(pm + 4) & ~3u) | 0x8000);   /* питание D0 */
    u32 gpio = 0x800 | 0x1000 | 0x2000 | 0x4000 | 0x8000 | 0x10000;
    u32 lcl = 0x08 | 0x01000000;                      /* INT_ON_ATTN, AUTO_SEEPROM */
    wrf(0x6808, lcl | (rd(0x6808) & gpio), 100);
    grc_mode = 0x20 | 0x10 | 0x04;                    /* обмен байт/слов для данных */
    wr(0x6800, (rd(0x6800) & 0x10000) | grc_mode);
    /* часы (5705+): оставить только нужное */
    u32 cc = rd(0x74), cc2 = cc & (0x00200000 | 0x00400000 | 0x1F);
    if (cc & 0x00100000) wrf(0x74, cc2 | 0x00100000, 40);
    wrf(0x74, cc2, 40);
    wr(0x7C, 0);

    /* MAC: из "почтового ящика" прошивки, иначе из регистров */
    u32 hi = memr(0xC14), lo;
    if ((hi >> 16) == 0x484B) lo = memr(0xC18);
    else { hi = rd(0x410); lo = rd(0x414); }
    mac[0] = hi >> 8; mac[1] = hi; mac[2] = lo >> 24; mac[3] = lo >> 16; mac[4] = lo >> 8; mac[5] = lo;

    u32 dma = 7u << 28 | 6u << 24 | (pcie ? 0x00180000 : 0x003F000F);

    /* ---- сброс и настройка (tg3_reset_hw) ---- */
    wr(0x454, 0x000C0000);                            /* MI_MODE */
    phy_reset();
    if (!chip_reset()) { say("chip did not start after reset (firmware)"); return 0; }
    wrf(0x74, cc2, 0);
    /* кольца */
    memset(std, 0, RING * sizeof(struct rbd)); memset(rret, 0, RING * sizeof(struct rbd)); memset(txr, 0, RING * sizeof(struct bd));
    for (int i = 0; i < RING; i++) {
        std[i].lo = (u32)(unsigned long)rxbuf[i % RX_N];
        std[i].idx_len = BUFSZ;
        std[i].type_flags = 4;                        /* END */
        std[i].opaque = 0x10000 | i;
    }
    wr(0x6C, dma);                                    /* DMA_RW_CTRL */
    grc_mode |= 0x20000 | 0x800000 | 0x100000;        /* HOST_SENDBDS, без псевдо-сумм */
    wr(0x6800, grc_mode | 0x04000000 | 0x10000);
    wr(0x6804, (rd(0x6804) & ~0xFFu) | 65 << 1);      /* делитель таймера */
    wr(0x4410, 0); wr(0x4414, 4); wr(0x4418, 0x10);   /* буферы карты (5906) */
    wr(0x4434, 5); wr(0x4438, 10);
    wr(0x4400, 2 | 4);
    int i;
    for (i = 0; i < 2000; i++) { if (rd(0x4400) & 2) break; ud(10); }
    if (i >= 2000) { say("buffer manager did not start"); return 0; }
    if (rev == 0xC001) wr(0xC20, (rd(0xC20) & ~3u) | 2);   /* 5906 A1 */
    wr(0x2C18, RX_N / 8);                             /* RCVBDI_STD_THRESH */
    wr(0x2450, 0); wr(0x2454, (u32)(unsigned long)std);
    wr(0x245C, 0x6000);
    wr(0x2458, RING << 16);
    mbox(0x26C, 0); mbox(0x274, 0);
    /* rings_reset */
    mbox(0x204, 1);                                   /* прерывания — выкл */
    mbox(0x304, 0); mbox(0x284, 0);
    wr(0x3C38, 0); wr(0x3C3C, (u32)(unsigned long)stblk);
    memw(0x100, 0); memw(0x104, (u32)(unsigned long)txr); memw(0x108, RING << 16);
    memw(0x200, 0); memw(0x204, (u32)(unsigned long)rret); memw(0x208, RING << 16);
    rx_ptr = 0; tx_prod = 0;
    /* наш MAC */
    u32 ah = mac[0] << 8 | mac[1], al = (u32)mac[2] << 24 | mac[3] << 16 | mac[4] << 8 | mac[5];
    for (int k = 0; k < 4; k++) { wr(0x410 + k * 8, ah); wr(0x414 + k * 8, al); }
    wr(0x438, (mac[0] + mac[1] + mac[2] + mac[3] + mac[4] + mac[5]) & 0x3FF);
    wr(0x43C, 1522);
    wr(0x464, 2 << 12 | 6 << 8 | 32);
    wr(0x500, 8); wr(0x2010, 0x181);
    u32 rdmac = 2 | 0x3FC | (pcie ? 0x30000 : 0);
    wr(0x2018, rd(0x2018) & ~0x40000u);
    wr(0x2014, 1); wr(0xC0C, 0xFFFFFF); wr(0xC08, 3);
    wr(0x3C00, 0);
    for (i = 0; i < 2000; i++) { if (!(rd(0x3C00) & 2)) break; ud(10); }
    wr(0x3C08, 0); wr(0x3C0C, 0x96); wr(0x3C10, 1); wr(0x3C14, 5); wr(0x3C20, 1); wr(0x3C24, 0);
    wr(0x3C00, 2 | 0x100 | 0x200 | 0x400);            /* HOSTCC: вкл, 32 байта, CLRTICK */
    wr(0x3000, 6); wr(0x2000, 2);
    mac_mode = 0x4000 | 0x800 | 0x200000 | 0x400000 | 0x800000 | 0x04;
    wrf(0x400, mac_mode | 0x1000 | 0x8000, 40);
    wrf(0x6808, lcl | (rd(0x6808) & gpio), 100);
    wrf(0x4C00, 2 | 0x3FC, 40);                       /* WDMAC */
    wrf(0x4800, rdmac, 40);                           /* RDMAC */
    wr(0x2800, 6); wr(0x1000, 2); wr(0x1C00, 6); wr(0x2C00, 6);
    wr(0x2400, 2 | 0x10); wr(0x0C00, 2); wr(0x1800, 6); wr(0x1400, 6);
    wrf(0x45C, 2 | 0x100, 100);                       /* TX: вкл (+ MBUF_LOCKUP_FIX) */
    wrf(0x468, 2, 10);                                /* RX: вкл */
    wr(0x450, 1);                                     /* MI_STAT: следить за связью */
    wr(0x504, 2);
    /* PHY: автосогласование 10/100 */
    wr(0x408, 0);
    wrf(0x404, 0x10 | 0x08 | 0x400000 | 0x1000, 40);
    u32 v; phyr(0x1A, &v); phyr(0x1A, &v);
    phyw(4, 0x01E1);                                  /* умеем 10/100, полу и полный дуплекс */
    phyw(0, 0x1200);                                  /* включить и перезапустить автосогласование */
    wrf(0x408, 0x1000, 40);
    for (int k = 0; k < 4; k++) wr(0x470 + k * 4, 0xFFFFFFFF);   /* все групповые адреса (mDNS) */
    wrf(0x468, 2 | 0x400, 10);
    wr(0x480, 0xC2000000 & 0x7FFFFFFF); wr(0x484, 0xFFFFFFFF & 0x7FFFFFFF);
    wr(0x488, 0x86000004 & 0x7FFFFFFF); wr(0x48C, 0xFFFFFFFF & 0x7FFFFFFF);
    for (int k = 4; k < 8; k++) { wr(0x480 + k * 8, 0); wr(0x484 + k * 8, 0); }
    /* отдать карте буферы приёма */
    rx_prod = RX_N;
    mbox(0x26C, rx_prod);
    /* подождать связь по кабелю (до 4 с) */
    link = -1;
    for (int t = 0; t < 80; t++) { link_check(); if (link == 1) break; sleep_ms(50); }
    if (link != 1) link_check();
    ksprintf(bcm_diag, "Broadcom BCM5906 rev %04x, MAC %02x:%02x:%02x:%02x:%02x:%02x, %s",
             rev, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
             link == 1 ? (speed100 ? "cable 100 Mbit" : "cable 10 Mbit") : "NO CABLE LINK");
    klog(bcm_diag);
    return 1;
}

void bcm_mac(u8 *m) { memcpy(m, mac, 6); }

void bcm_stats(char *s, int n)
{
    ksprintf_n(s, n, "%s; packets in %u, out %u, errors %u", bcm_diag, nrx, ntx, nerr);
}

int bcm_send(const void *frame, int len)
{
    if (len > BUFSZ) len = BUFSZ;
    /* свободно ли место: карта отправила то, что было TX_N пакетов назад */
    for (int t = 0; t < 200; t++) {
        u32 cons = stblk[4] >> 16;                    /* tx_consumer */
        if (((tx_prod - cons) & (RING - 1)) < TX_N) break;
        if (t == 199) { nerr++; return 0; }
        sleep_ms(1);
    }
    u8 *b = txbuf[tx_prod % TX_N];
    memcpy(b, frame, len);
    if (len < 60) { memset(b + len, 0, 60 - len); len = 60; }
    struct bd *d = &txr[tx_prod];
    d->hi = 0; d->lo = (u32)(unsigned long)b;
    d->len_flags = (u32)len << 16 | 4;                /* END */
    d->vlan = 0;
    tx_prod = (tx_prod + 1) & (RING - 1);
    __asm__ volatile("" ::: "memory");
    mbox(0x304, tx_prod);
    ntx++;
    return 1;
}

int bcm_receive(void *frame, int max)
{
    if (stblk[0] & 2) { stblk[0] &= ~2u; link_check(); }   /* связь изменилась */
    else if (link != 1) { static int k; if (++k >= 2000) { k = 0; link_check(); } }
    u32 hw = stblk[4] & 0xFFFF;                       /* rx_producer */
    if (hw == rx_ptr) return 0;
    struct rbd *d = &rret[rx_ptr];
    int idx = d->opaque & 0xFFFF;
    int len = (d->idx_len & 0xFFFF) - 4;              /* без CRC */
    if ((d->err_vlan & 0xFFFF0000u) && d->err_vlan != 0x00100000) { nerr++; len = -1; }
    else { if (len > max) len = max; if (len > 0) memcpy(frame, rxbuf[idx % RX_N], len); nrx++; }
    rx_ptr = (rx_ptr + 1) & (RING - 1);
    mbox(0x284, rx_ptr);
    rx_prod = (rx_prod + 1) & (RING - 1);             /* этот буфер — снова карте */
    mbox(0x26C, rx_prod);
    return len > 0 ? len : -1;
}
