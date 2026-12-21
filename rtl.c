/* ============================================================
   rtl.c — проводные сетевые карты Realtek, в модуле. (с 4.4)
   Самые частые карты в обычных компьютерах и ноутбуках:
     8139            10/100, старые компьютеры (10EC:8139)
     8169, 8167      гигабитные PCI
     8168, 8111      гигабитные на платах с 2006 года (10EC:8168, 8161)
     8101, 8102      10/100 в ноутбуках (10EC:8136)

   8139 устроена просто: приём — одно кольцо байт, отправка —
   четыре буфера по очереди. У остальных — кольца записей
   (дескрипторов), как у e1000. Всё опросом, без прерываний.
   Порядок настройки — по документации Realtek и драйверам
   r8169 / 8139too из Linux.
   Проверено: 8139 — в QEMU. 8169/8168 — ещё не на чем.
   ============================================================ */
#include "runix.h"

/* память — та же, что у bcm.c (сетевая карта работает одна): KBUF + 0x250000, 80 КБ */
#define RM      (KBUF + 0x250000)
struct rd { volatile u32 cmd, vlan, lo, hi; };
#define NR 16
#define NT 8
#define RB 2048
#define rxd     ((struct rd *)RM)                    /* 256 байт */
#define txd     ((struct rd *)(RM + 0x400))
#define rxb     ((u8 (*)[RB])(RM + 0x1000))          /* 16 x 2 КБ */
#define txb     ((u8 (*)[RB])(RM + 0xA000))          /* 8 x 2 КБ */
#define ring39  ((u8 *)(RM + 0x1000))                /* 8139: 32 КБ + 16 + запас 1,5 КБ */

static u16 io; static volatile u8 *mm;
static int old39, rx_i, tx_i, rx_off, g_new;
static u8 mac[6];
static char name[48] = "Realtek";

static u8  r8(int r)  { return mm ? mm[r] : inb(io + r); }
static u16 r16(int r) { return mm ? *(volatile u16 *)(mm + r) : inw(io + r); }
static u32 r32(int r) { return mm ? *(volatile u32 *)(mm + r) : inl(io + r); }
static void w8(int r, u8 v)   { if (mm) mm[r] = v; else outb(io + r, v); }
static void w16(int r, u16 v) { if (mm) *(volatile u16 *)(mm + r) = v; else outw(io + r, v); }
static void w32(int r, u32 v) { if (mm) *(volatile u32 *)(mm + r) = v; else outl(io + r, v); }

static int reset(void)
{
    w8(0x37, 0x10);
    for (int i = 0; i < 100; i++) { if (!(r8(0x37) & 0x10)) return 1; sleep_ms(1); }
    return 0;
}

static int init39(void)
{
    w8(0x52, 0);                                     /* проснуться */
    if (!reset()) return 0;
    memset(ring39, 0, 32768 + 2048);
    w32(0x30, (u32)(unsigned long)ring39);
    w16(0x3C, 0);                                    /* прерывания — выкл */
    w8(0x37, 0x0C);                                  /* приём и отправка */
    w32(0x44, 2u << 11 | 7u << 13 | 7u << 8 | 0x0E); /* кольцо 32 КБ; свои, групповые и общие пакеты */
    w32(0x40, 3u << 24 | 6u << 8);
    w32(0x08, 0xFFFFFFFF); w32(0x0C, 0xFFFFFFFF);
    w16(0x38, 0xFFF0);                               /* прочитано до 0 (карта прибавляет 16) */
    rx_off = 0;
    return 1;
}

/* PHY (кусок, который говорит с кабелем): у карт до 8168G — через регистр 0x60 */
static void phyw(int r, u16 v)
{
    w32(0x60, 0x80000000u | (u32)r << 16 | v);
    for (int i = 0; i < 20 && (r32(0x60) & 0x80000000u); i++) sleep_ms(1);
}

static int init69(void)
{
    u32 xid = r32(0x40) >> 20 & 0x7CF;               /* какая именно микросхема */
    g_new = xid >= 0x4C0 && xid != 0x7CF;            /* 8168G и новее */
    if (g_new) {                                     /* у новых приём закрыт "воротами", пока не попросишь */
        w32(0xF0, r32(0xF0) & ~(1u << 19));
        w8(0xD3, r8(0xD3) & ~0x80);                  /* не в режиме управления без системы (OOB) */
    }
    w8(0x37, 0);
    if (!reset()) return 0;
    w16(0x3C, 0); w16(0x3E, 0xFFFF);
    if (!g_new) { w8(0x82, 1); phyw(0x1F, 0); phyw(0, 0x1200); }   /* PHY: включить, согласовать скорость */
    memset((void *)RM, 0, 0x800);
    for (int i = 0; i < NR; i++) { rxd[i].lo = (u32)(unsigned long)rxb[i]; rxd[i].cmd = 0x80000000u | (i == NR - 1 ? 0x40000000u : 0) | RB; }
    for (int i = 0; i < NT; i++) { txd[i].lo = (u32)(unsigned long)txb[i]; txd[i].cmd = i == NT - 1 ? 0x40000000u : 0; }
    rx_i = tx_i = 0;
    w8(0x50, 0xC0);                                  /* настройки — открыть */
    w16(0xE0, (r16(0xE0) & 0x2060) | 0x08);          /* PCI: чтение пачками; без проверки сумм и меток VLAN */
    w16(0xDA, RB - 1);                               /* самый длинный пакет */
    w8(0xEC, 0x3F);
    w32(0x20, (u32)(unsigned long)txd); w32(0x24, 0);
    w32(0xE4, (u32)(unsigned long)rxd); w32(0xE8, 0);
    if (xid < 0x300) w8(0x37, 0x0C);                 /* старые 8169: сначала включить, потом настроить */
    w32(0x40, 3u << 24 | 7u << 8 | (xid >= 0x2C0 ? 0x80 : 0));
    w32(0x44, (g_new ? 1u << 15 | 1u << 14 | 1u << 11 : xid >= 0x2C0 ? 1u << 15 | 1u << 14 : 7u << 13) | 7u << 8 | 0x0E);
    w32(0x08, 0xFFFFFFFF); w32(0x0C, 0xFFFFFFFF);
    w16(0x5C, r16(0x5C) & 0xF000);
    w8(0x50, 0);
    w8(0x37, 0x0C);
    return 1;
}

int rtl_init(void)
{
    static int tried;
    if (tried) return 0;
    tried = 1;
    u32 pa; u16 dev = 0;
    for (int k = 0; (pa = pci_class_at(0x020000, k)) != 0; k++) {
        u32 id = pci_cfg_r(pa, 0);
        dev = id >> 16;
        if ((id & 0xFFFF) == 0x10EC && (dev == 0x8139 || dev == 0x8136 || (dev >= 0x8161 && dev <= 0x8169))) break;
    }
    if (!pa || 1024 + BOOT_MEM_KB < (KBUF + KBUF_SIZE) / 1024) return 0;
    pci_cfg_w(pa, 4, pci_cfg_r(pa, 4) | 7);
    for (int c = pci_cfg_r(pa, 0x34) & 0xFC, n = 0; c && n < 16; n++) {       /* питание: D0 */
        u32 v = pci_cfg_r(pa, c);
        if ((v & 0xFF) == 1) { if (pci_cfg_r(pa, c + 4) & 3) { pci_cfg_w(pa, c + 4, pci_cfg_r(pa, c + 4) & ~3u); sleep_ms(20); } break; }
        c = v >> 8 & 0xFC;
    }
    io = 0; mm = 0;
    u32 b0 = pci_cfg_r(pa, 0x10);
    if (b0 & 1) io = b0 & 0xFFFC;                    /* регистры — в портах (есть у всех этих карт) */
    if (!io) { klog("Realtek: no I/O registers"); return 0; }
    for (int i = 0; i < 6; i++) mac[i] = r8(i);
    if (!(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) || (mac[0] & mac[1] & mac[2]) == 0xFF) { klog("Realtek: the card does not answer"); return 0; }
    old39 = dev == 0x8139;
    if (!(old39 ? init39() : init69())) { klog("Realtek: reset failed"); return 0; }
    ksprintf(name, "Realtek %s (%04x)", old39 ? "RTL8139" : dev == 0x8136 ? "RTL810x" : dev == 0x8168 || dev == 0x8161 ? "RTL8168/8111" : "RTL8169", dev);
    int up = 0;
    for (int i = 0; i < 80 && !up; i++) { up = old39 ? !(r8(0x58) & 4) : r8(0x6C) & 2; if (!up) sleep_ms(50); }   /* кабель: до 4 с */
    char l[100];
    ksprintf(l, "%s, chip %03x, MAC %02x:%02x:%02x:%02x:%02x:%02x, %s", name, r32(0x40) >> 20 & 0x7CF, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], up ? "cable OK" : "NO CABLE LINK");
    klog(l);
    return 1;
}
void rtl_mac(u8 *m) { memcpy(m, mac, 6); }
const char *rtl_name(void) { return name; }

int rtl_send(const void *f, int len)
{
    if (len > 1792) len = 1792;
    int i = tx_i;
    if (old39) {
        for (int t = 0; !(r32(0x10 + i * 4) & 0x2000); t++) { if (t == 100) return 0; sleep_ms(1); }   /* OWN: буфер снова наш */
    } else for (int t = 0; txd[i].cmd & 0x80000000u; t++) { if (t == 100) return 0; sleep_ms(1); }
    memcpy(txb[i], f, len);
    if (len < 60) { memset(txb[i] + len, 0, 60 - len); len = 60; }
    __asm__ volatile("" ::: "memory");
    if (old39) {
        w32(0x20 + i * 4, (u32)(unsigned long)txb[i]);
        w32(0x10 + i * 4, (u32)len);
        tx_i = (i + 1) & 3;
    } else {
        txd[i].vlan = 0;
        txd[i].cmd = 0x80000000u | (i == NT - 1 ? 0x40000000u : 0) | 0x30000000u | len;   /* карте; пакет целиком */
        w8(0x38, 0x40);
        tx_i = (i + 1) % NT;
    }
    return 1;
}

int rtl_receive(void *f, int max)
{
    int len;
    if (old39) {
        if (r8(0x37) & 1) return 0;                  /* кольцо пусто */
        u16 st = *(u16 *)(ring39 + rx_off), l = *(u16 *)(ring39 + rx_off + 2);
        if (!(st & 1) || l < 18 || l > 1600) { init39(); return 0; }     /* сбой — начать заново */
        len = l - 4;
        if (len > max) len = max;
        u8 *o = f;                                   /* пакет может перейти через конец кольца */
        for (int i = 0; i < len; i++) o[i] = ring39[(rx_off + 4 + i) & 32767];
        rx_off = ((rx_off + l + 4 + 3) & ~3) & 32767;
        w16(0x38, (u16)(rx_off - 16));
        w16(0x3E, 0x11);
        return len;
    }
    u32 c = rxd[rx_i].cmd;
    if (c & 0x80000000u) return 0;
    len = (int)(c & 0x3FFF) - 4;
    if ((c & 1u << 21) || (c & 0x30000000u) != 0x30000000u || len <= 0) len = 0;          /* ошибка приёма */
    if (len > max) len = max;
    if (len) memcpy(f, rxb[rx_i], len);
    __asm__ volatile("" ::: "memory");
    rxd[rx_i].cmd = 0x80000000u | (rx_i == NR - 1 ? 0x40000000u : 0) | RB;
    rx_i = (rx_i + 1) % NR;
    return len > 0 ? len : -1;
}
