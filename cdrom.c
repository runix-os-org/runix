/* ============================================================
   cdrom.c — загрузка с CD (Live CD) и RAM-диск.

   Загрузочный CD Runix (runix.iso) — это наша дискета внутри
   ISO-образа: BIOS при старте показывает её как дискету (El
   Torito, "эмуляция дискеты"), и загрузчик читает ядро как обычно.
   А дальше дискеты нет: тогда ядро ищет CD-привод (ATAPI, порты
   0x170 / 0x1F0), находит на диске образ дискеты (по "каталогу
   загрузки") и копирует его целиком в память — RAM-диск на 56 МБ.
   Файлы работают как с дискеты, но изменения живут до выключения.
   ============================================================ */
#include "runix.h"

#define RAMDISK ((u8 *)0x3800000)       /* 56..60 МБ: последний слот программ */
#define RD_SECTORS 2880

static int cd_base, cd_slave, ram_active;
static u8 cdbuf[2048];

static int st_wait(int base, int need_drq)
{
    for (int i = 0; i < 2000000; i++) {
        u8 st = inb(base + 7);
        if (st & 0x80) continue;                        /* занят */
        if (st & 0x01) return 0;                        /* ошибка */
        if (!need_drq || (st & 0x08)) return 1;
    }
    return 0;
}

/* Найти привод: после команды IDENTIFY он "отказывается" и
   оставляет подпись 0x14, 0xEB — так узнаём CD (ATAPI) */
static int find_cd(void)
{
    static const int bases[2] = { 0x170, 0x1F0 };
    for (int b = 0; b < 2; b++)
        for (int sl = 0; sl < 2; sl++) {
            int base = bases[b];
            if (inb(base + 7) == 0xFF) continue;            /* нет такого канала */
            outb(base + 0x206, 0x02);                       /* без прерываний */
            outb(base + 6, 0xA0 | (sl << 4));
            for (int i = 0; i < 4; i++) inb(base + 7);
            outb(base + 7, 0xEC);
            for (int i = 0; i < 100000 && (inb(base + 7) & 0x80); i++) ;
            if (inb(base + 4) == 0x14 && inb(base + 5) == 0xEB) { cd_base = base; cd_slave = sl; return 1; }
        }
    return 0;
}

/* Один сектор CD (2048 байт), одна попытка */
static int cd_read1(u32 lba, u8 *buf)
{
    int b = cd_base;
    outb(b + 6, 0xA0 | (cd_slave << 4));
    for (int i = 0; i < 4; i++) inb(b + 7);
    for (int i = 0; i < 2000000 && (inb(b + 7) & 0x80); i++) ;   /* не занят (флаг ошибки от прошлой команды — не важен) */
    outb(b + 1, 0);                                     /* PIO, без DMA */
    outb(b + 4, 2048 & 0xFF); outb(b + 5, 2048 >> 8);
    outb(b + 7, 0xA0);                                  /* PACKET */
    if (!st_wait(b, 1)) return 0;
    u8 pkt[12] = { 0x28, 0, lba >> 24, lba >> 16, lba >> 8, lba, 0, 0, 1, 0, 0, 0 };   /* READ(10), 1 сектор */
    for (int i = 0; i < 6; i++) outw(b, pkt[i * 2] | pkt[i * 2 + 1] << 8);
    if (!st_wait(b, 1)) return 0;
    int n = inb(b + 4) | inb(b + 5) << 8;
    if (n != 2048) return 0;
    for (int i = 0; i < 1024; i++) { u16 w = inw(b); buf[i * 2] = w; buf[i * 2 + 1] = w >> 8; }
    st_wait(b, 0);
    return 1;
}

/* Найти на CD образ дискеты и скопировать в память. 1 — получилось */
/* С повторами: первая команда после включения (или смены диска)
   получает от привода "внимание, диск сменился" — это нормально */
static int cd_read(u32 lba, u8 *buf)
{
    for (int t = 0; t < 6; t++) {
        if (cd_read1(lba, buf)) return 1;
        if (cd_base) inb(cd_base + 1);                  /* прочитать ошибку — она сбрасывается */
        sleep_ms(50);
    }
    return 0;
}

int cd_boot_init(void)
{
    if (!find_cd()) { klog("CD: no ATAPI drive found"); return 0; }
    { char l[60]; ksprintf(l, "CD: ATAPI drive at %x, %s", cd_base, cd_slave ? "slave" : "master"); klog(l); }
    if (!cd_read(17, cdbuf)) { klog("CD: can not read sector 17"); return 0; }
    if (cdbuf[0] != 0 || memcmp(cdbuf + 1, "CD001", 5) || memcmp(cdbuf + 7, "EL TORITO", 9)) { klog("CD: not a Runix boot CD"); return 0; }
    u32 cat = cdbuf[0x47] | cdbuf[0x48] << 8 | cdbuf[0x49] << 16 | (u32)cdbuf[0x4A] << 24;   /* где каталог загрузки */
    if (!cd_read(cat, cdbuf)) return 0;
    const u8 *e = cdbuf + 32;                           /* первая (главная) запись */
    if (e[0] != 0x88) return 0;
    u32 img = e[8] | e[9] << 8 | e[10] << 16 | (u32)e[11] << 24;
    if (1024 + BOOT_MEM_KB < 61 * 1024) { klog("CD: less than 61 MB of memory - no room for the RAM disk"); return -1; }   /* (3.6) RAM-диск — на 56..60 МБ */
    for (u32 i = 0; i < RD_SECTORS / 4; i++) {          /* 720 секторов CD = 1.44 МБ */
        if (!cd_read(img + i, RAMDISK + i * 2048)) return 0;
    }
    ram_active = 1;
    return 1;
}

int ramdisk_active(void) { return ram_active; }
static int live_usb;                                    /* RAM-диск — с флешки (можно записать обратно) */
static u8 dirty[RD_SECTORS / 8];                        /* какие секторы изменились с загрузки (или с сохранения) */
/* Runix на флешке: загрузчик (entry.asm, usb_live) уже скопировал систему в память */
int usb_live_init(void)
{
    extern u32 boot_live_saved;                                /* kernel.c: прочитано, пока страница 0 ещё была */
    if (boot_live_saved == 0x564C4443u) { ram_active = 1; return 2; }   /* (4.3) 'CDLV': CD, скопирован через BIOS (SATA-привод тоже) */
    if (boot_live_saved != 0x4C425355u) return 0;              /* 'USBL' */
    ram_active = 1;
    live_usb = 1;
    return 1;
}
int ramdisk_read(u32 lba, void *buf)  { if (lba >= RD_SECTORS) return 0; memcpy(buf, RAMDISK + lba * 512, 512); return 1; }
int ramdisk_write(u32 lba, const void *buf)
{
    if (lba >= RD_SECTORS) return 0;
    if (memcmp(RAMDISK + lba * 512, buf, 512)) dirty[lba / 8] |= 1 << (lba % 8);
    memcpy(RAMDISK + lba * 512, buf, 512);
    return 1;
}

/* Runix на флешке: изменённые секторы — обратно на флешку (выключение,
   перезагрузка, команда livesave). Сначала проверяем, что флешка — наша:
   первый раздел типа 0x7E. Возвращает число записанных секторов или -1. */
int live_save(void)
{
    if (!live_usb) return 0;
    int n = 0;
    for (int i = 0; i < RD_SECTORS / 8; i++) if (dirty[i]) n++;
    if (!n) return 0;
    if (!usb_disk_present()) return -1;
    static u8 mbr[512];
    if (!usb_disk_read(0, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xAA || mbr[446 + 4] != 0x7E) return -1;   /* не та флешка */
    int done = 0;
    for (u32 s = 1; s < RD_SECTORS; s++) {
        if (!(dirty[s / 8] & (1 << (s % 8)))) continue;
        u8 *p = RAMDISK + s * 512;
        static u8 sec[512];
        memcpy(sec, p, 512);
        if (s == 100) sec[SET_DIRTY] = 0;               /* "работаю" на флешку не пишем */
        if (!usb_disk_write(s, 1, sec)) return -1;
        dirty[s / 8] &= ~(1 << (s % 8));
        done++;
    }
    return done;
}
int live_usb_active(void) { return live_usb; }

void cmd_livesave(char *a)
{
    (void)a;
    if (!live_usb) { kprintf("livesave: Runix is not running from a USB flash drive.\n"); return; }
    kprintf("Saving changes to the flash drive...\n");
    int n = live_save();
    if (n < 0) kprintf("livesave: can not write (is the Runix flash drive plugged in?)\n");
    else kprintf("Saved: %d sectors.\n", n);
}
