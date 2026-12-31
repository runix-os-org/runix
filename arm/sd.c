/* ============================================================
   arm/sd.c — SD-карта Raspberry Pi. Встаёт на место ata.c: для
   ядра это просто "жёсткий диск" (те же функции ata_...).

   Карта размечена так: раздел 1 — FAT32 с прошивкой и ядром,
   разделы Runix: вид 7D — 32 бита, 7F — 64; файлы сохраняются здесь.
   Контроллер: Pi 3 — EMMC (Arasan), Pi 4 — EMMC2, Pi 5 — SDIO1;
   регистры у всех по стандарту SDHCI, обращаться к ним можно
   только по 4 байта. Чтение CMD17, запись CMD24, опросом.
   ============================================================ */
#include "runix.h"
#ifdef __aarch64__
#define RUNIX_PART 0x7F
#else
#define RUNIX_PART 0x7D                      /* раздел для старых Pi: там 32-битные программы */
#endif

int arm_prop(u32 tag, u32 *v, int in, int total);
static unsigned long B;
static int state, sdhc, slow = 1;            /* state: 0 не искали, 1 работает, -1 нет карты */
static u32 sectors, base_hz, rca, errors;
#define REG(o) (*(volatile u32 *)(B + (o)))
static void us(int n) { for (int i = 0; i < n; i++) inb(0x80); }
static void w(int o, u32 v) { REG(o) = v; arm_barrier(); if (slow) us(6); }   /* Pi 3: между записями — 2 такта карты */

static int set_clock(u32 hz)
{
    for (int i = 0; i < 100000 && (REG(0x24) & 3); i++) us(1);
    u32 c = REG(0x2C) & ~(0xFFE0u | 4);
    w(0x2C, c); us(10);
    u32 n = (base_hz / hz + 1) / 2;                            /* часы = база / (2 * n) */
    while (n && base_hz / (2 * n) > hz) n++;
    if (n > 1023) n = 1023;
    c = (c & 0xFFF0001Fu) | (n & 0xFF) << 8 | (n >> 8 & 3) << 6 | 14u << 16 | 1;
    w(0x2C, c);
    for (int i = 0; i < 20000; i++) { if (REG(0x2C) & 2) { w(0x2C, REG(0x2C) | 4); us(1000); slow = hz < 1000000; return 1; } us(1); }
    return 0;
}
#define R0  0u
#define R1  (2u << 16 | 3u << 19)
#define R1B (3u << 16 | 3u << 19)
#define R2  (1u << 16 | 1u << 19)
#define R3  (2u << 16)
#define RD  (1u << 21 | 1u << 4)
#define WR  (1u << 21)
static int cmd(int idx, u32 arg, u32 fl)
{
    for (int i = 0; i < 1000000 && (REG(0x24) & (fl & (1u << 21) || (fl & R1B) == R1B ? 3 : 1)); i++) us(1);
    w(0x30, 0xFFFFFFFF);
    w(0x08, arg);
    w(0x0C, (u32)idx << 24 | fl);
    for (int i = 0; i < 300000; i++) {
        u32 st = REG(0x30);
        if (st & 0xFFFF8000u) {                                /* ошибка: сбросить линии */
            w(0x30, 0xFFFFFFFF); w(0x2C, REG(0x2C) | 3u << 25);
            for (int k = 0; k < 10000 && (REG(0x2C) & 3u << 25); k++) us(1);
            return 0;
        }
        if (st & 1) { w(0x30, 1); return 1; }
        us(1);
    }
    return 0;
}
static int data_io(u32 *p, int words, int write)
{
    u32 want = write ? 0x10 : 0x20, st = 0;
    for (int i = 0; i < 1000000 && !((st = REG(0x30)) & (want | 0xFFFF8000u)); i++) us(1);
    if (!(st & want)) return 0;
    w(0x30, want);
    for (int k = 0; k < words; k++) { if (write) REG(0x20) = p[k]; else p[k] = REG(0x20); }
    arm_barrier();
    for (int i = 0; i < 1000000 && !((st = REG(0x30)) & (2 | 0xFFFF8000u)); i++) us(1);
    w(0x30, 0xFFFFFFFF);
    return (st & 2) && !(st & 0xFFFF8000u);
}
static int card_init(int clk)
{
    u32 v[2] = { clk, 0 };
    base_hz = arm_prop(0x30002, v, 1, 2) ? v[1] : 0;
    if (base_hz < 1000000) base_hz = (REG(0x40) >> 8 & 0xFF) * 1000000;
    if (base_hz < 1000000) base_hz = 100000000;
    slow = 1;
    w(0x28, 0); w(0x2C, REG(0x2C) | 1u << 24);                  /* полный сброс */
    for (int i = 0; i < 100000 && (REG(0x2C) & 1u << 24); i++) us(1);
    if (REG(0x2C) & 1u << 24) return 0;
    w(0x28, 0xE00); w(0x28, 0xF00); us(3000);                   /* питание 3.3 В */
    w(0x34, 0xFFFFFFFF); w(0x38, 0);
    if (!set_clock(400000)) return 0;
    us(1000);
    cmd(0, 0, R0); us(2000);
    int v2 = cmd(8, 0x1AA, R1) && (REG(0x10) & 0xFFF) == 0x1AA;
    u32 ocr = 0;
    for (int t = 0; t < 500 && !(ocr >> 31); t++) {
        if (!cmd(55, 0, R1) || !cmd(41, v2 ? 0x40FF8000 : 0x00FF8000, R3)) return 0;
        ocr = REG(0x10);
        if (!(ocr >> 31)) us(2000);
    }
    if (!(ocr >> 31)) return 0;
    sdhc = ocr >> 30 & 1;
    if (!cmd(2, 0, R2) || !cmd(3, 0, R1)) return 0;
    rca = REG(0x10) & 0xFFFF0000u;
    if (!cmd(9, rca, R2)) return 0;                             /* CSD: размер карты */
    { u32 r0 = REG(0x10), r1 = REG(0x14), r2 = REG(0x18), r3 = REG(0x1C);        /* в регистрах сдвинут на 8 бит */
      if ((r3 >> 22 & 3) == 1) sectors = ((r1 >> 8 & 0x3FFFFF) + 1) * 1024;
      else { u32 c = (r2 & 3) << 10 | r1 >> 22, m = r1 >> 7 & 7, bl = r2 >> 8 & 15; sectors = (c + 1) << (m + 2) << (bl - 9); }
      (void)r0; }
    if (!cmd(7, rca, R1B)) return 0;
    if (!sdhc && !cmd(16, 512, R1)) return 0;
    if (cmd(55, rca, R1) && cmd(6, 2, R1)) w(0x28, REG(0x28) | 2);   /* 4 провода данных */
    return set_clock(25000000);
}
static int one(u32 lba, void *buf, int write)
{
    static u32 b[128];
    if (write) memcpy(b, buf, 512);
    for (int t = 0; t < 3; t++) {
        w(0x04, 1u << 16 | 512);
        if (cmd(write ? 24 : 17, sdhc ? lba : lba * 512, R1 | (write ? WR : RD)) && data_io(b, 128, write)) { if (!write) memcpy(buf, b, 512); return 1; }
        errors++;
        w(0x2C, REG(0x2C) | 3u << 25);
        for (int k = 0; k < 10000 && (REG(0x2C) & 3u << 25); k++) us(1);
    }
    return 0;
}
static void pins(int alt)                                      /* Pi 3: карту — от SDHOST к EMMC (ножки 48..53) */
{
    volatile u32 *g = (volatile u32 *)(arm_periph + 0x200000);
    u32 a = g[4], b = g[5];
    a = (a & ~(077u << 24)) | (u32)(alt | alt << 3) << 24;      /* 48, 49 */
    b = (b & ~07777u) | (u32)(alt | alt << 3 | alt << 6 | alt << 9);   /* 50..53 */
    g[4] = a; g[5] = b;
    g[0x94 / 4] = 2; us(200); g[0x9C / 4] = 0x3Eu << 16; us(200); g[0x94 / 4] = 0; g[0x9C / 4] = 0;   /* подтяжка вверх 49..53 */
}
int ata_init(void)
{
    if (state) return state > 0;
    state = -1;
    if (arm_board <= 3) { pins(7); B = arm_periph + 0x300000; if (card_init(1)) state = 1; else pins(4); }
    else if (arm_board == 4) {
        B = arm_periph + 0x340000; if (card_init(12)) state = 1;
        else { B = arm_periph + 0x300000; if (card_init(1)) state = 1; }      /* (эмулятор) */
    } else {
        volatile u32 *cfg = (volatile u32 *)0x1000FFF400UL;
        cfg[0] = (cfg[0] & ~(1u << 30)) | 1u << 31;              /* "карта вставлена" */
        B = 0x1000FFF000UL; if (card_init(12)) state = 1;
    }
    return state > 0;
}
int ata_is_ahci(void) { return 0; }
const char *disk_kind(void) { return "SD card"; }
u32 ata_sectors(void) { return state > 0 ? sectors : 0; }
int ata_read(u32 lba, void *buf)
{
    if (state <= 0) return 0;
    unsigned long f = arm_irq_save(); int ok = one(lba, buf, 0); if (f) irq_on();
    return ok;
}
int ata_read_n(u32 lba, u8 *b, int n) { for (int i = 0; i < n; i++) if (!ata_read(lba + i, b + i * 512)) return 0; return 1; }   /* (4.7) */
int ata_write(u32 lba, const void *buf)
{
    if (state <= 0) return 0;
    unsigned long f = arm_irq_save(); int ok = one(lba, (void *)buf, 1); if (f) irq_on();
    return ok;
}
int ata_write_fast(u32 lba, const void *buf) { return ata_write(lba, buf); }
int ata_write_n(u32 lba, const u8 *b, int n, int flush) { for (int i = 0; i < n; i++) if (!(flush && i == n - 1 ? ata_write : ata_write_fast)(lba + i, b + i * 512)) return 0; return 1; }   /* (4.7) */
int disk_smart(u8 *out) { (void)out; return 0; }                /* у SD-карт SMART нет */
void raid_boot(void) { }
void raid_cmd(char *arg) { (void)arg; }
void ide_dma_init(void) { }
u8 *disk_buf;                                    /* для ahci.c: на ARM не нужен */
void cmd_raid(char *arg) { (void)arg; kprintf("No second disk on a Raspberry Pi.\n"); }

/* Есть ли на карте раздел Runix: тогда работаем с него, иначе система — в памяти */
int arm_sd_runix(void)
{
    static u8 m[512], b[512];
    if (!ata_init()) { klog("SD card: no answer - files stay in memory"); return 0; }
    { char l[60]; ksprintf(l, "SD card: %u MB", sectors / 2048); klog(l); }
    if (!ata_read(0, m) || m[510] != 0x55 || m[511] != 0xAA) return 0;
    for (int i = 0; i < 4; i++) {
        const u8 *p = m + 446 + i * 16;
        u32 st; memcpy(&st, p + 8, 4);
        if (p[4] == RUNIX_PART && st > 1 && ata_read(st + 8 + 100, b) && !memcmp(b, "RUNIXFS1", 8)) return 1;
    }
    klog("SD card: no Runix partition - files stay in memory");
    return 0;
}
