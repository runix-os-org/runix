/* ============================================================
   e1000.c — сетевая карта Intel PRO/1000 (e1000): 82540EM,
   82543GC, 82545EM, 82574L и родственные. Она по умолчанию
   в QEMU и VMware, есть в VirtualBox ("Intel PRO/1000") и во
   многих настоящих компьютерах.

   Как и у PCnet (pcnet.c), карта сама читает и пишет память:
   два кольца "дескрипторов" по 16 байт — где лежит буфер,
   его длина и бит "готово" (DD). Регистры — в памяти (BAR0).
     Приём:  отдаём карте все буферы (RDT — "до сюда можно");
             пришёл пакет — карта ставит DD; мы забираем и
             снова отдаём буфер, сдвигая RDT.
     Отправка: кладём пакет, двигаем TDT — карта отправит.
   Прерывания выключены: новые пакеты проверяем сами (опрос).
   ============================================================ */
#include "runix.h"

#define RX_N 32
#define TX_N 8
#define BUFSZ 2048

struct rxd { u32 addr_lo, addr_hi; u16 len, csum; u8 status, err; u16 special; } __attribute__((packed));
struct txd { u32 addr_lo, addr_hi; u16 len; u8 cso, cmd, status, css; u16 special; } __attribute__((packed));

static volatile u32 *reg;
static struct { struct rxd rx[RX_N]; struct txd tx[TX_N]; u8 rxbuf[RX_N][BUFSZ], txbuf[TX_N][BUFSZ]; } M __attribute__((aligned(128)));   /* (4.7) одним куском: нет этой карты — память берёт virtio.c */
#define rx M.rx
#define tx M.tx
#define rxbuf M.rxbuf
#define txbuf M.txbuf
void *e1000_mem(int *n) { *n = sizeof(M); return &M; }
static int rx_next, tx_next;
static u8 mac[6];

static u32 rd(int r) { return reg[r / 4]; }
static void wr(int r, u32 v) { reg[r / 4] = v; }
static u32 cfg_read(int bus, int dev, int fn, int r) { outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (r & 0xFC)); return inl(0xCFC); }
static void cfg_write(int bus, int dev, int fn, int r, u32 v) { outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (r & 0xFC)); outl(0xCFC, v); }

static const u16 ids[] = { 0x100E, 0x100F, 0x1004, 0x100C, 0x1011, 0x1026, 0x1076, 0x107C, 0x10D3, 0x10F5, 0x153A, 0x1502, 0 };

static u16 eeprom(int a)
{
    wr(0x14, (u32)a << 8 | 1);                          /* EERD: начать чтение слова a */
    for (int i = 0; i < 100000; i++) { u32 v = rd(0x14); if (v & 0x10) return v >> 16; }
    wr(0x14, (u32)a << 2 | 1);                          /* у 82574 другой формат адреса */
    for (int i = 0; i < 100000; i++) { u32 v = rd(0x14); if (v & 2) return v >> 16; }
    return 0;
}

int e1000_init(void)
{
    u32 base = 0;
    for (int bus = 0; bus < 8 && !base; bus++)
        for (int dev = 0; dev < 32 && !base; dev++) {
            u32 id = cfg_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) != 0x8086) continue;
            for (int k = 0; ids[k]; k++)
                if ((id >> 16) == ids[k]) {
                    cfg_write(bus, dev, 0, 4, cfg_read(bus, dev, 0, 4) | 6);   /* память + bus master */
                    u32 bar = cfg_read(bus, dev, 0, 0x10);
                    if ((bar & 6) == 4 && cfg_read(bus, dev, 0, 0x14)) return 0;   /* выше 4 ГБ — не умеем */
                    base = bar & ~0xFu;
                    break;
                }
        }
    if (!base) return 0;
    paging_map_4mb_nc(base);
    paging_map_4mb_nc(base + 0x400000);                  /* (окно регистров 128 КБ может перейти границу) */
    reg = (volatile u32 *)(unsigned long)base;
    wr(0xD8, 0xFFFFFFFF);                               /* IMC: прерывания — выкл */
    wr(0x0000, rd(0x0000) | (1u << 26));                /* CTRL.RST: сброс */
    for (volatile int i = 0; i < 200000; i++) ;
    sleep_ms(20);
    wr(0xD8, 0xFFFFFFFF);
    wr(0x0000, (rd(0x0000) | (1 << 6) | (1 << 5)) & ~((1u << 3) | (1u << 31) | (1u << 7)));   /* SLU, ASDE; без LRST, PHY_RST, ILOS */
    /* MAC: из RAL/RAH (заполняет сама карта), иначе из EEPROM */
    u32 lo = rd(0x5400), hi = rd(0x5404);
    if (lo == 0 && (hi & 0xFFFF) == 0) {
        u16 w0 = eeprom(0), w1 = eeprom(1), w2 = eeprom(2);
        lo = w0 | (u32)w1 << 16; hi = w2;
        wr(0x5400, lo); wr(0x5404, hi | (1u << 31));
    }
    for (int i = 0; i < 4; i++) mac[i] = lo >> (i * 8);
    mac[4] = hi; mac[5] = hi >> 8;
    for (int i = 0; i < 128; i++) wr(0x5200 + i * 4, 0); /* MTA: таблица групповых адресов — пусто */
    /* приём */
    for (int i = 0; i < RX_N; i++) { memset(&rx[i], 0, sizeof(rx[i])); rx[i].addr_lo = (u32)(unsigned long)rxbuf[i]; }
    wr(0x2800, (u32)(unsigned long)rx); wr(0x2804, 0);
    wr(0x2808, sizeof(rx));
    wr(0x2810, 0); wr(0x2818, RX_N - 1);
    wr(0x0100, (1 << 1) | (1 << 4) | (1 << 15) | (1 << 26));   /* RCTL: EN, (4.3) все групповые (mDNS), широковещательные, без CRC; буфер 2048 */
    /* отправка */
    for (int i = 0; i < TX_N; i++) { memset(&tx[i], 0, sizeof(tx[i])); tx[i].addr_lo = (u32)(unsigned long)txbuf[i]; tx[i].status = 1; }
    wr(0x3800, (u32)(unsigned long)tx); wr(0x3804, 0);
    wr(0x3808, sizeof(tx));
    wr(0x3810, 0); wr(0x3818, 0);
    wr(0x0400, (1 << 1) | (1 << 3) | (0x10 << 4) | (0x40 << 12));   /* TCTL: EN, PSP, CT, COLD */
    wr(0x0410, 0x0060200A);                             /* TIPG */
    rx_next = tx_next = 0;
    return 1;
}
void e1000_mac(u8 *m) { memcpy(m, mac, 6); }
int e1000_send(const void *frame, int len)
{
    struct txd *d = &tx[tx_next];
    for (int i = 0; i < 100 && !(d->status & 1); i++) sleep_ms(1);
    if (!(d->status & 1)) return 0;                     /* карта ещё не отправила прошлый пакет из этого места */
    if (len > BUFSZ) len = BUFSZ;
    memcpy(txbuf[tx_next], frame, len);
    d->len = len; d->cso = 0; d->css = 0; d->special = 0;
    d->status = 0;
    d->cmd = 1 | 2 | 8;                                 /* EOP (конец пакета), IFCS (CRC — карте), RS (отметь DD) */
    tx_next = (tx_next + 1) % TX_N;
    __asm__ volatile("" ::: "memory");
    wr(0x3818, tx_next);                                /* TDT: "до сюда — отправляй" */
    return 1;
}
int e1000_receive(void *frame, int max)
{
    struct rxd *d = &rx[rx_next];
    if (!(d->status & 1)) return 0;                     /* DD нет — пусто */
    int len = d->len;
    if (d->err || !(d->status & 2)) len = -1;           /* ошибка или пакет не целиком */
    else { if (len > max) len = max; memcpy(frame, rxbuf[rx_next], len); }
    d->status = 0;
    wr(0x2818, rx_next);                                /* RDT: этот буфер — снова карте */
    rx_next = (rx_next + 1) % RX_N;
    return len > 0 ? len : -1;
}
