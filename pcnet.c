/* ============================================================
   pcnet.c — драйвер сетевой карты AMD PCnet (её эмулирует
   VirtualBox: Am79C970A / Am79C973, код PCI 1022:2000).

   Как карта передаёт пакеты: она сама читает и пишет память
   ("bus mastering"). Мы готовим два "кольца дескрипторов" —
   списки по 16 байт: где лежит буфер, его размер и бит OWN
   ("чей сейчас буфер": 1 — карты, 0 — наш).
     Приём:   все буферы отдаём карте (OWN=1). Пришёл пакет —
              карта кладёт его в буфер и ставит OWN=0. Мы читаем
              и снова отдаём буфер карте.
     Отправка: кладём пакет в буфер, ставим OWN=1 — карта
              отправляет и сбрасывает OWN.

   Регистры карты: RAP (номер регистра) по смещению 0x14,
   RDP (значение регистра CSR) — 0x10, BDP (регистр BCR) — 0x1C.
   Прерывания не включаем — новые пакеты проверяем сами (опрос).
   ============================================================ */
#include "runix.h"

#define RX_COUNT 32             /* 32 = 2^5 буферов на приём (быстрые сайты шлют много) */
#define RX_LOG2  5
#define TX_COUNT 8
#define BUF_SIZE 1544

struct desc { u32 addr, flags, misc, user; };

static u16 io;
static u8  mac[6];
static struct { struct desc rx_ring[RX_COUNT], tx_ring[TX_COUNT]; u8 rx_buf[RX_COUNT][BUF_SIZE], tx_buf[TX_COUNT][BUF_SIZE]; } M __attribute__((aligned(16)));   /* (4.7) одним куском — для virtio.c */
#define rx_ring M.rx_ring
#define tx_ring M.tx_ring
#define rx_buf M.rx_buf
#define tx_buf M.tx_buf
void *pcnet_mem(int *n) { *n = sizeof(M); return &M; }
static int rx_next, tx_next;

/* "Блок инициализации" — карта читает его один раз при старте */
static struct {
    u16 mode;
    u8  rlen, tlen;             /* log2 числа буферов, в старших 4 битах */
    u8  mac[6];
    u16 reserved;
    u8  filter[8];              /* какие групповые адреса принимать */
    u32 rx_addr, tx_addr;
} __attribute__((packed, aligned(4))) init_block;

static void csr_write(int n, u32 v) { outl(io + 0x14, n); outl(io + 0x10, v); }
static u32  csr_read(int n)         { outl(io + 0x14, n); return inl(io + 0x10); }
static void bcr_write(int n, u32 v) { outl(io + 0x14, n); outl(io + 0x1C, v); }

/* Размер буфера в дескрипторе: "минус размер", 12 бит, старшие 4 — единицы */
static u32 bcnt(int size) { return 0xF000 | ((u32)(-size) & 0x0FFF); }

int pcnet_init(void)
{
    int dev = pci_find(0x1022, 0x2000);
    if (dev < 0) return 0;
    u32 cmd = pci_read(dev, 0x04);
    pci_write(dev, 0x04, cmd | 0x05);       /* включить порты и bus mastering */
    io = pci_read(dev, 0x10) & ~3u;         /* BAR0: с какого порта регистры */

    inl(io + 0x18);                         /* сброс (32-битный) */
    inw(io + 0x14);                         /* сброс (16-битный) */
    sleep_ms(10);
    outl(io + 0x10, 0);                     /* перейти в 32-битный режим доступа */
    bcr_write(20, 2);                       /* SWSTYLE 2: 32-битные дескрипторы */

    for (int i = 0; i < 6; i++) mac[i] = inb(io + i); /* свой адрес — из ПЗУ карты */

    for (int i = 0; i < RX_COUNT; i++) {    /* приёмные буферы — карте */
        rx_ring[i].addr = (u32)rx_buf[i];
        rx_ring[i].flags = 0x80000000u | bcnt(BUF_SIZE);
        rx_ring[i].misc = 0;
    }
    for (int i = 0; i < TX_COUNT; i++) {    /* буферы отправки — пока наши */
        tx_ring[i].addr = (u32)tx_buf[i];
        tx_ring[i].flags = 0;
    }
    memset(&init_block, 0, sizeof(init_block));
    init_block.rlen = RX_LOG2 << 4;
    init_block.tlen = 3 << 4;
    memcpy(init_block.mac, mac, 6);
    memset(init_block.filter, 0xFF, 8);                 /* (4.3) групповые адреса — все (mDNS) */
    init_block.rx_addr = (u32)rx_ring;
    init_block.tx_addr = (u32)tx_ring;

    u32 ib = (u32)&init_block;
    csr_write(1, ib & 0xFFFF);              /* адрес блока инициализации */
    csr_write(2, ib >> 16);
    csr_write(4, csr_read(4) | 0x0800);     /* сама дополнять короткие пакеты */
    csr_write(0, 0x0001);                   /* INIT */
    for (int i = 0; i < 1000 && !(csr_read(0) & 0x0100); i++) sleep_ms(1); /* IDON */
    if (!(csr_read(0) & 0x0100)) return 0;
    csr_write(0, 0x0002 | 0x0100);          /* START, и сбросить флаг IDON */
    return 1;
}

void pcnet_mac(u8 *out) { memcpy(out, mac, 6); }

int pcnet_send(const void *frame, int len)
{
    struct desc *d = &tx_ring[tx_next];
    for (int i = 0; i < 100 && (d->flags & 0x80000000u); i++) sleep_ms(1);
    if (d->flags & 0x80000000u) return 0;   /* карта ещё занята этим буфером */
    if (len > BUF_SIZE) len = BUF_SIZE;
    memcpy(tx_buf[tx_next], frame, len);
    d->misc = 0;
    /* OWN (карте) + STP и ENP (пакет целиком в одном буфере) */
    d->flags = 0x80000000u | 0x03000000u | bcnt(len);
    csr_write(0, 0x0008);                   /* TDMD: "отправь сейчас" */
    tx_next = (tx_next + 1) % TX_COUNT;
    return 1;
}

/* Забрать пришедший кадр. Возвращает длину (0 — ничего нет) */
int pcnet_receive(void *frame, int max)
{
    struct desc *d = &rx_ring[rx_next];
    if (d->flags & 0x80000000u) return 0;   /* буфер ещё у карты — пусто */
    int len = 0;
    if (!(d->flags & 0x40000000u)) {        /* без ошибки */
        len = (d->misc & 0x0FFF) - 4;       /* минус 4 байта контрольной суммы */
        if (len > max) len = max;
        if (len > 0) memcpy(frame, rx_buf[rx_next], len);
    }
    d->misc = 0;
    d->flags = 0x80000000u | bcnt(BUF_SIZE);/* буфер — снова карте */
    rx_next = (rx_next + 1) % RX_COUNT;
    return len > 0 ? len : -1;
}
