/* ============================================================
   ahci.c — жёсткие диски SATA через контроллер AHCI (почти все
   компьютеры после 2010 года: режим диска "AHCI" в настройках).

   Контроллер — устройство PCI класса 01:06:01. Его регистры —
   в памяти по адресу из BAR5 ("ABAR"). У контроллера до 32 портов,
   к каждому — свой диск. Порт работает так:
     список команд (32 заголовка по 32 байта) -> таблица команды:
     FIS (20 байт: "регистры ATA" — команда, номер сектора...)
     + список кусков памяти (PRDT), куда класть данные.
   Пишем команду, ставим бит в PxCI — контроллер сам (DMA) читает
   или пишет сектор и снимает бит. Ждём, проверяем ошибку.

   Как ata.c: по одному сектору, без прерываний (опросом).
   ============================================================ */
#include "runix.h"

static volatile u32 *abar;                      /* регистры контроллера */
static volatile u32 *port;                      /* регистры нашего порта (abar + 0x100 + n*0x80) */
static u32 sectors;
static int pnum = -1;

/* память для контроллера: должна быть выровнена и не двигаться */
static u8 cl[1024]   __attribute__((aligned(1024)));   /* список команд */
static u8 rfis[256]  __attribute__((aligned(256)));    /* куда контроллер кладёт ответы */
static u8 ctab[256]  __attribute__((aligned(128)));    /* таблица команды: FIS + 1 кусок PRDT */
static u8 bounce[512] __attribute__((aligned(16)));    /* сектор (DMA только в "свою" память) */

/* PCI с функциями (контроллер Intel обычно на 00:1F.2) */
static u32 cfg_read(int bus, int dev, int fn, int reg)
{
    outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC));
    return inl(0xCFC);
}
static void cfg_write(int bus, int dev, int fn, int reg, u32 v)
{
    outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC));
    outl(0xCFC, v);
}

/* порты: регистры по 4 байта */
#define P_CLB   (0x00 / 4)
#define P_CLBU  (0x04 / 4)
#define P_FB    (0x08 / 4)
#define P_FBU   (0x0C / 4)
#define P_IS    (0x10 / 4)
#define P_IE    (0x14 / 4)
#define P_CMD   (0x18 / 4)
#define P_TFD   (0x20 / 4)
#define P_SIG   (0x24 / 4)
#define P_SSTS  (0x28 / 4)
#define P_SERR  (0x30 / 4)
#define P_CI    (0x38 / 4)

static int wait_clear(volatile u32 *r, u32 bits)
{
    for (int i = 0; i < 2000000; i++) if (!(*r & bits)) return 1;
    return 0;
}

/* одна команда ATA (READ/WRITE DMA EXT, IDENTIFY) на один сектор через bounce; (4.7) чтение — и на 16 сразу, через disk_buf */
static int many = 1;
static int command(u8 cmd, u32 lba, int write)
{
    if (!wait_clear(&port[P_TFD], 0x88)) return 0;   /* BSY, DRQ */
    memset(cl, 0, 32);
    u16 flags = 5 | (write ? 0x40 : 0);              /* длина FIS — 5 слов; W — запись */
    cl[0] = flags; cl[1] = flags >> 8;
    cl[2] = cmd == 0xEA ? 0 : 1; cl[3] = 0;          /* один кусок PRDT (у FLUSH данных нет) */
    u32 ct = (u32)ctab;
    memcpy(cl + 8, &ct, 4);
    memset(ctab, 0, sizeof(ctab));
    u8 *f = ctab;
    f[0] = 0x27;                                     /* FIS "регистры: от компьютера к диску" */
    f[1] = 0x80;                                     /* это команда */
    f[2] = cmd;
    f[4] = lba; f[5] = lba >> 8; f[6] = lba >> 16;
    f[7] = 0x40;                                     /* LBA */
    f[8] = lba >> 24; f[9] = 0; f[10] = 0;
    f[12] = many; f[13] = 0;                         /* сколько секторов */
    u32 dba = many > 1 ? (u32)(unsigned long)disk_buf : (u32)bounce, dbc = many * 512 - 1;
    memcpy(ctab + 0x80, &dba, 4);                    /* PRDT[0]: адрес */
    memcpy(ctab + 0x80 + 12, &dbc, 4);               /* сколько байт - 1 */
    port[P_IS] = 0xFFFFFFFF;
    port[P_CI] = 1;
    for (int i = 0; i < 4000000; i++) {
        if (port[P_IS] & (1u << 30)) return 0;       /* ошибка диска (TFES) */
        if (!(port[P_CI] & 1)) return !(port[P_TFD] & 1);
    }
    return 0;
}

static int port_start(void)
{
    port[P_CMD] &= ~0x11u;                           /* стоп: ST и FRE */
    if (!wait_clear(&port[P_CMD], 0xC000)) return 0; /* CR и FR погасли */
    u32 a = (u32)cl, b = (u32)rfis;
    port[P_CLB] = a; port[P_CLBU] = 0;
    port[P_FB] = b; port[P_FBU] = 0;
    port[P_SERR] = 0xFFFFFFFF;
    port[P_IS] = 0xFFFFFFFF;
    port[P_IE] = 0;                                  /* прерывания не нужны: опрос */
    port[P_CMD] |= 0x10;                             /* FRE */
    if (!wait_clear(&port[P_CMD], 0x8000)) return 0;
    port[P_CMD] |= 0x01;                             /* ST */
    return 1;
}

static inline unsigned long irq_save(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static inline void irq_restore(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }

int ahci_init(void)
{
    if (pnum >= 0) return sectors > 0;
    u32 base = 0;
    for (int bus = 0; bus < 8 && !base; bus++)
        for (int dev = 0; dev < 32 && !base; dev++)
            for (int fn = 0; fn < 8 && !base; fn++) {
                u32 id = cfg_read(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) { if (fn == 0) break; continue; }
                u32 cls = cfg_read(bus, dev, fn, 8) >> 8;
                if (cls == 0x010601) {               /* запоминающее, SATA, AHCI */
                    cfg_write(bus, dev, fn, 4, cfg_read(bus, dev, fn, 4) | 6 | 0x400);   /* память + bus master, (4.3) без INTx */
                    base = cfg_read(bus, dev, fn, 0x24) & ~0xFu;
                }
            }
    if (!base) return 0;
    paging_map_4mb_nc(base);
    abar = (volatile u32 *)base;
    abar[1] |= 0x80000000u;                          /* GHC.AE: режим AHCI */
    abar[1] &= ~2u;                                  /* (4.3) GHC.IE = 0: прерываний не нужно (опрос) */
    u32 pi = abar[3];                                /* какие порты есть */
    for (int n = 0; n < 32; n++) {
        if (!(pi & (1u << n))) continue;
        volatile u32 *p = (volatile u32 *)(base + 0x100 + n * 0x80);
        u32 ssts = p[P_SSTS];
        if ((ssts & 0xF) != 3 || ((ssts >> 8) & 0xF) != 1) continue;   /* диск подключён и не спит */
        if (p[P_SIG] != 0x00000101) continue;        /* это диск (не CD) */
        port = p; pnum = n;
        break;
    }
    if (pnum < 0) return 0;
    unsigned long f = irq_save();
    int ok = port_start() && command(0xEC, 0, 0);    /* IDENTIFY */
    irq_restore(f);
    if (!ok) { pnum = -1; return 0; }
    u16 *id = (u16 *)bounce;
    sectors = id[60] | ((u32)id[61] << 16);
    if (id[83] & (1 << 10)) {                        /* LBA48: размер больше — берём младшие 32 бита (до 2 ТБ) */
        u32 s48 = id[100] | ((u32)id[101] << 16);
        if (id[102] || id[103]) s48 = 0xFFFFFFFFu;
        if (s48 > sectors) sectors = s48;
    }
    return sectors > 0;
}

u32 ahci_sectors(void) { return sectors; }

int ahci_read(u32 lba, void *buf)
{
    unsigned long f = irq_save();
    int ok = command(0x25, lba, 0);                  /* READ DMA EXT */
    if (ok) memcpy(buf, bounce, 512);
    irq_restore(f);
    return ok;
}

int ahci_read_n(u32 lba, void *buf, int k)               /* k — до 16; прерывания выключены */
{
    if (!disk_buf) return 0;                         /* модуль ещё не загружен */
    many = k; int ok = command(0x25, lba, 0); many = 1;
    if (ok) memcpy(buf, disk_buf, k * 512);
    return ok;
}

int ahci_write(u32 lba, const void *buf, int flush)
{
    unsigned long f = irq_save();
    memcpy(bounce, buf, 512);
    int ok = command(0x35, lba, 1);                  /* WRITE DMA EXT */
    if (ok && flush) ok = command(0xEA, 0, 0);       /* FLUSH CACHE EXT */
    irq_restore(f);
    return ok;
}

int ahci_write_n(u32 lba, const void *buf, int k)        /* (4.7) k — до 16 одной командой; прерывания выключены */
{
    if (!disk_buf) return 0;
    memcpy(disk_buf, buf, k * 512);
    many = k; int ok = command(0x35, lba, 1); many = 1;
    return ok;
}

/* (4.3) SMART READ DATA (B0h / D0h): 512 байт -> out; 1 — получилось */
int ahci_smart(u8 *out)
{
    if (pnum < 0) return 0;
    unsigned long f = irq_save();
    int ok = 0;
    if (wait_clear(&port[P_TFD], 0x88)) {
        memset(cl, 0, 32);
        cl[0] = 5; cl[2] = 1;
        u32 ct = (u32)ctab; memcpy(cl + 8, &ct, 4);
        memset(ctab, 0, sizeof(ctab));
        u8 *x = ctab;
        x[0] = 0x27; x[1] = 0x80; x[2] = 0xB0; x[3] = 0xD0;   /* SMART, READ DATA */
        x[5] = 0x4F; x[6] = 0xC2; x[12] = 1;
        u32 dba = (u32)bounce, dbc = 511;
        memcpy(ctab + 0x80, &dba, 4); memcpy(ctab + 0x80 + 12, &dbc, 4);
        port[P_IS] = 0xFFFFFFFF; port[P_CI] = 1;
        for (int i = 0; i < 4000000; i++) {
            if (port[P_IS] & (1u << 30)) break;
            if (!(port[P_CI] & 1)) { ok = !(port[P_TFD] & 1); break; }
        }
    }
    if (ok) memcpy(out, bounce, 512);
    irq_restore(f);
    return ok;
}
