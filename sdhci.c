/* ============================================================
   sdhci.c — (4.3) кард-ридер SD (контроллер SDHCI, PCI 08:05).
   В модуле /sys/ext.bin. Карта памяти — папка /sd (FAT, как /usb).

   Как говорить с картой:
     регистры контроллера в памяти (BAR0): аргумент, команда,
     ответ, "порт данных" (по 4 байта), состояние;
     включение: питание 3.3 В, медленные часы 400 кГц, команды
     CMD0 (сброс), CMD8 (какое напряжение), ACMD41 (ждём готовности;
     узнаём, SDHC ли — у неё номер блока, а не байта), CMD2/CMD3
     (номер карты RCA), CMD7 (выбрать), потом часы быстрее — 25 МГц.
   Чтение — CMD17 (один блок 512 байт), запись — CMD24. Опросом,
   без прерываний и DMA.
   ============================================================ */
#include "runix.h"

static volatile u8 *R;
static int state;                       /* 0 не искали, 1 есть контроллер, 2 карта готова, -1 нет контроллера */
static int sdhc;                        /* 1 — адрес блока, 0 — адрес байта */
static u32 rca, base_mhz;

#define R8(o)  (*(volatile u8 *)(R + (o)))
#define R16(o) (*(volatile u16 *)(R + (o)))
#define R32(o) (*(volatile u32 *)(R + (o)))

static u32 cfg_read(int b, int d, int f, int r) { outl(0xCF8, 0x80000000u | b << 16 | d << 11 | f << 8 | (r & 0xFC)); return inl(0xCFC); }
static void cfg_write(int b, int d, int f, int r, u32 v) { outl(0xCF8, 0x80000000u | b << 16 | d << 11 | f << 8 | (r & 0xFC)); outl(0xCFC, v); }
static void udelay(int n) { for (int i = 0; i < n; i++) inb(0x80); }   /* ~1 мкс */

static int find(void)
{
    for (int b = 0; b < 8; b++)
        for (int d = 0; d < 32; d++)
            for (int f = 0; f < 8; f++) {
                u32 id = cfg_read(b, d, f, 0);
                if ((id & 0xFFFF) == 0xFFFF) { if (f == 0) break; continue; }
                if ((cfg_read(b, d, f, 8) >> 16) != 0x0805) continue;
                u32 bar = cfg_read(b, d, f, 0x10);
                if (bar & 1) continue;
                cfg_write(b, d, f, 4, cfg_read(b, d, f, 4) | 6 | 0x400);      /* память, bus master, без INTx */
                u32 base = (bar & 6) == 4 && cfg_read(b, d, f, 0x14) ? pci_bar_map(0x80000000u | b << 16 | d << 11 | f << 8, 0x10) : bar & ~0xFu;   /* (4.7) выше 4 ГБ — через окно */
                if (!base) continue;
                paging_map_4mb_nc(base);
                R = (volatile u8 *)(unsigned long)base;
                return 1;
            }
    return 0;
}
static int clock(int khz)
{
    R16(0x2C) = 0;
    u32 div = 1;
    if (base_mhz) while (div < 256 && base_mhz * 1000 / (div * 2) > (u32)khz) div *= 2;   /* часы = база / (2*div) */
    else div = 128;
    R16(0x2C) = (u16)((div & 0xFF) << 8 | 1);                    /* внутренние часы */
    for (int i = 0; i < 100000 && !(R16(0x2C) & 2); i++) udelay(1);
    if (!(R16(0x2C) & 2)) return 0;
    R16(0x2C) |= 4;                                              /* часы карте */
    udelay(1000);
    return 1;
}
/* команда: idx, аргумент, вид ответа (0 нет, 1 — 136 бит, 2 — 48, 3 — 48 с ожиданием), флаги (проверки, данные) */
static int cmd(int idx, u32 arg, int resp, int flags, int data)
{
    for (int i = 0; i < 100000 && (R32(0x24) & (data ? 3 : 1)); i++) udelay(1);   /* CMD/DAT заняты */
    R16(0x30) = 0xFFFF; R16(0x32) = 0xFFFF;                     /* сбросить старые флаги */
    R32(0x08) = arg;
    R16(0x0E) = (u16)(idx << 8 | resp | flags | (data ? 0x20 : 0));
    for (int i = 0; i < 200000; i++) {
        u16 st = R16(0x30);
        if (st & 0x8000) { R16(0x32) = 0xFFFF; R8(0x2F) |= 6; for (int k = 0; k < 10000 && (R8(0x2F) & 6); k++) ; return 0; }   /* ошибка: сброс линий */
        if (st & 1) { R16(0x30) = 1; return 1; }
        udelay(1);
    }
    return 0;
}
#define R1 (2 | 0x18)                  /* 48 бит, проверка CRC и номера */
#define R1B (3 | 0x18)
#define R2 (1 | 0x08)
#define R3 2

static int card_init(void)
{
    if (!(R32(0x24) & (1 << 16))) return 0;                     /* карты нет */
    R8(0x2F) = 1;                                                /* полный сброс контроллера */
    for (int i = 0; i < 100000 && (R8(0x2F) & 1); i++) udelay(1);
    u32 caps = R32(0x40);
    base_mhz = (caps >> 8) & 0xFF;
    R8(0x29) = 0x0E;                                             /* 3.3 В */
    R8(0x29) = 0x0F;                                             /* питание */
    udelay(2000);
    R16(0x34) = 0xFFFF; R16(0x36) = 0xFFFF;                     /* видеть все флаги */
    R16(0x38) = 0; R16(0x3A) = 0;                                /* но прерываний не надо */
    R8(0x2E) = 0x0E;                                             /* таймаут данных — побольше */
    if (!clock(400)) return 0;
    cmd(0, 0, 0, 0, 0);
    udelay(2000);
    int v2 = cmd(8, 0x1AA, R1, 0, 0) && (R32(0x10) & 0xFFF) == 0x1AA;
    u32 ocr = 0;
    for (int t = 0; t < 1000; t++) {                             /* до ~1 с: карта "просыпается" */
        if (!cmd(55, 0, R1, 0, 0)) return 0;
        if (!cmd(41, v2 ? 0x40FF8000 : 0x00FF8000, R3, 0, 0)) return 0;
        ocr = R32(0x10);
        if (ocr & 0x80000000u) break;
        udelay(1000);
    }
    if (!(ocr & 0x80000000u)) return 0;
    sdhc = (ocr >> 30) & 1;
    if (!cmd(2, 0, R2, 0, 0)) return 0;
    if (!cmd(3, 0, R1, 0, 0)) return 0;
    rca = R32(0x10) >> 16;
    if (!cmd(7, rca << 16, R1B, 0, 0)) return 0;
    if (!sdhc) cmd(16, 512, R1, 0, 0);
    clock(25000);
    return 1;
}
int sd_present(void)
{
    if (state == 0) state = find() ? 1 : -1;
    if (state < 0) return 0;
    int in = (R32(0x24) >> 16) & 1;
    if (!in) { state = 1; return 0; }                            /* вынули — в следующий раз заново */
    if (state == 1) state = card_init() ? 2 : 1;
    return state == 2;
}
static int xfer(u32 lba, u8 *buf, int write)
{
    R16(0x04) = 512; R16(0x06) = 1;
    R16(0x0C) = write ? 0 : 0x10;                                /* один блок, направление */
    if (!cmd(write ? 24 : 17, sdhc ? lba : lba * 512, R1, 0, 1)) return 0;
    u16 want = write ? 0x10 : 0x20;                              /* буфер готов */
    int i;
    for (i = 0; i < 500000 && !(R16(0x30) & (want | 0x8000)); i++) udelay(1);
    if (!(R16(0x30) & want)) return 0;
    R16(0x30) = want;
    u32 *w = (u32 *)buf;
    for (int k = 0; k < 128; k++) { if (write) R32(0x20) = w[k]; else w[k] = R32(0x20); }
    for (i = 0; i < 500000 && !(R16(0x30) & (2 | 0x8000)); i++) udelay(1);   /* передача кончилась */
    int ok = (R16(0x30) & 2) && !(R16(0x30) & 0x8000);
    R16(0x30) = 0xFFFF; R16(0x32) = 0xFFFF;
    return ok;
}
static inline unsigned long irq_save(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static inline void irq_restore(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }
int sd_read(u32 lba, int n, void *b)
{
    if (state != 2) return 0;
    for (int i = 0; i < n; i++) {
        unsigned long f = irq_save();
        int ok = xfer(lba + i, (u8 *)b + i * 512, 0);
        irq_restore(f);
        if (!ok) return 0;
    }
    return 1;
}
int sd_write(u32 lba, int n, const void *b)
{
    if (state != 2) return 0;
    for (int i = 0; i < n; i++) {
        unsigned long f = irq_save();
        int ok = xfer(lba + i, (u8 *)b + i * 512, 1);
        irq_restore(f);
        if (!ok) return 0;
    }
    return 1;
}
