/* ============================================================
   idedma.c — чтение и запись диска IDE через DMA (4.7).

   Раньше (ata.c, режим PIO) процессор сам перекладывал каждые 2 байта.
   Здесь диск кладёт данные в память сам: контроллеру IDE дают таблицу
   "куда и сколько" (PRD), и он работает без процессора.

   Осторожность важнее скорости: включаемся, только если диск уже
   настроен на DMA (это делает BIOS) и пробное чтение совпало с обычным.
   Первая запись тоже проверяется: кусок читаем обратно и сравниваем.
   Любая ошибка — выключаемся, дальше работает ata.c по-старому.
   ============================================================ */
#include "runix.h"
extern u8 *disk_buf;
extern int (*ide_dma)(u32 lba, u8 *b, int k, int wr);       /* ata.c: k секторов (до 16); прерывания выключены; 0 — не вышло */
int raw_rw(int d, u32 lba, void *buf, int wr);
#define ST 0x1F7
static u8 dbuf[8192] __attribute__((aligned(8192)));
static u32 prd[2] __attribute__((aligned(8)));
static u16 bm;                                      /* порты Bus Master первого канала */

static u32 cfg(u32 bdf, int reg) { outl(0xCF8, 0x80000000u | bdf << 8 | reg); return inl(0xCFC); }
static int idle(void) { for (int i = 0; i < 1000000; i++) { u8 s = inb(ST); if (!(s & 0x88)) return !(s & 1); } return 0; }
static int wr_ok;                                   /* запись проверена */
static int dma_in(u32 lba, u8 *b, int k, int wr)
{
    if (!idle()) goto bad;
    if (wr) memcpy(dbuf, b, k * 512);
    prd[0] = (u32)(unsigned long)dbuf; prd[1] = 0x80000000u | (u32)k * 512;
    outb(bm, 0); outl(bm + 4, (u32)(unsigned long)prd);
    outb(bm + 2, inb(bm + 2) | 6);                  /* сбросить старые отметки */
    outb(bm, wr ? 0 : 8);                           /* направление: 8 — с диска в память */
    outb(0x1F6, 0xE0 | (lba >> 24 & 15)); outb(0x1F2, k); outb(0x1F3, lba); outb(0x1F4, lba >> 8); outb(0x1F5, lba >> 16);
    outb(ST, wr ? 0xCA : 0xC8);                     /* WRITE DMA, READ DMA */
    outb(bm, wr ? 1 : 9);
    int i = 0, s = 1;
    for (; i < 2000000; i++) { s = inb(bm + 2); if ((s & 2) || !(s & 1)) break; }
    outb(bm, 0);
    if (i == 2000000 || (s & 2) || !idle()) goto bad;
    if (!wr) { memcpy(b, dbuf, k * 512); return 1; }
    if (wr_ok) return 1;
    memset(dbuf, 0x5A, k * 512);                    /* первая запись: прочитать обратно (dma_in портит только dbuf) и сравнить */
    wr_ok = 1;
    { static u8 c[8192]; if (!dma_in(lba, c, k, 0)) return 0; if (memcmp(c, b, k * 512)) goto bad; }
    return 1;
bad:
    ide_dma = 0;
    outb(bm, 0); outb(0x3F6, 6); for (i = 0; i < 100; i++) inb(0x3F6);   /* диск — заново */
    outb(0x3F6, 2); for (i = 0; i < 1000000 && (inb(ST) & 0x80); i++) ;
    klog("IDE: DMA failed - working without it");
    return 0;
}
void ide_dma_init(void)
{
    u8 *a = (u8 *)0xC00000, *c = a + 8192; u16 id[256];       /* 12 МБ: при загрузке свободно (как в ext.c) */ u32 bdf, v = 0;
    disk_buf = dbuf;                                /* и драйверу SATA (ahci.c) */
    if (ide_dma || ata_is_ahci() || !ata_sectors()) return;
    irq_off();
    for (bdf = 0; bdf < 256; bdf++) {               /* контроллер IDE: класс 01.01, умеет Bus Master, первый канал — на старых портах */
        v = cfg(bdf, 8);
        if (v >> 16 == 0x0101 && (v & 0x8000) && !(v & 0x100) && (cfg(bdf, 0x20) & 1)) break;
    }
    if (bdf < 256) {
        bm = cfg(bdf, 0x20) & 0xFFF0;
        v = cfg(bdf, 4); outl(0xCFC, (v & 0xFFFF) | 4);
    }
    int ok = bdf < 256 && bm && idle();
    if (ok) {                                       /* какой режим выбрал BIOS: слова 63 и 88 */
        outb(0x1F6, 0xE0); outb(ST, 0xEC); ok = 0;
        for (int i = 0; i < 1000000 && !ok; i++) { u8 s = inb(ST); if (s & 1) break; ok = !(s & 0x80) && (s & 8); }
        if (ok) { for (int i = 0; i < 256; i++) id[i] = inw(0x1F0); ok = (id[49] & 0x100) && ((id[63] & 0x700) || ((id[53] & 4) && (id[88] & 0x7F00))); }
    }
    irq_on();
    if (!ok) { klog("IDE: no DMA on this computer"); return; }
    for (int i = 0; i < 16; i++) if (!raw_rw(0, i, a + i * 512, 0)) return;
    memset(c, 0x5A, 8192);
    irq_off(); ide_dma = dma_in; ok = dma_in(0, c, 16, 0); irq_on();
    if (!ok) return;
    if (memcmp(a, c, 8192)) { ide_dma = 0; klog("IDE: DMA gave wrong data - not used"); return; }
    klog("IDE: DMA is on");
}
