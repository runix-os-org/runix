/* ============================================================
   ata.c — драйвер жёсткого диска ATA (IDE), без BIOS.

   С первым жёстким диском говорим через порты 0x1F0..0x1F7:
     0x1F0  данные (по 2 байта)       0x1F2  сколько секторов
     0x1F3..0x1F5  номер сектора (LBA), по байту
     0x1F6  диск и старшие биты LBA   0x1F7  команда / состояние
   Состояние: бит 7 BSY — "занят", бит 3 DRQ — "данные готовы",
   бит 0 ERR — ошибка.

   Режим "PIO": процессор сам перекладывает 256 слов (512 байт)
   через порт 0x1F0. Медленнее DMA, зато очень просто.
   ============================================================ */
#include "runix.h"

#define ATA_DATA    0x1F0
#define ATA_COUNT   0x1F2
#define ATA_LBA0    0x1F3
#define ATA_LBA1    0x1F4
#define ATA_LBA2    0x1F5
#define ATA_DRIVE   0x1F6
#define ATA_CMD     0x1F7       /* запись — команда, чтение — состояние */
#define ATA_CTRL    0x3F6

static u32 sectors;             /* размер диска */
static int use_ahci;            /* старого IDE нет — диск SATA через AHCI (ahci.c) */
int ata_is_ahci(void) { return use_ahci; }
const char *disk_kind(void) { static const char *const k[4] = { "IDE", "SATA (AHCI)", "NVMe", "VirtIO" }; return k[use_ahci]; }

/* Ждать, пока диск не занят. 0 — ошибка или не дождались */
static int wait_ready(void)
{
    for (int i = 0; i < 1000000; i++) {
        u8 st = inb(ATA_CMD);
        if (st & 0x80) continue;            /* BSY */
        if (st & 0x01) return 0;            /* ERR */
        return 1;
    }
    return 0;
}

static int wait_drq(void)
{
    for (int i = 0; i < 1000000; i++) {
        u8 st = inb(ATA_CMD);
        if (st & 0x01) return 0;
        if (!(st & 0x80) && (st & 0x08)) return 1;
    }
    return 0;
}

/* Есть ли диск? Команда IDENTIFY (0xEC) возвращает 512 байт
   сведений о нём; слова 60-61 — число секторов */
static int ide_init(void);
int ata_init(void)
{
    if (use_ahci) return 1;
    if (ide_init()) return 1;
    if (ahci_init()) { use_ahci = 1; sectors = ahci_sectors(); return 1; }
    if (nvme_init()) { use_ahci = 2; sectors = nvme_sectors(); return 1; }   /* NVMe (M.2) */
    if (vdisk_init()) { use_ahci = 3; sectors = vdisk_sectors(); return 1; }   /* (4.7) VirtIO: облако */
    return 0;
}
static int ide_init(void)
{
    outb(ATA_CTRL, 0x02);                   /* прерывания от диска не нужны */
    outb(ATA_DRIVE, 0xA0);                  /* первый (master) диск */
    outb(ATA_COUNT, 0); outb(ATA_LBA0, 0); outb(ATA_LBA1, 0); outb(ATA_LBA2, 0);
    outb(ATA_CMD, 0xEC);
    if (inb(ATA_CMD) == 0) return 0;        /* 0 — диска нет */
    for (int i = 0; i < 1000000 && (inb(ATA_CMD) & 0x80); i++) ;
    if (inb(ATA_LBA1) || inb(ATA_LBA2)) return 0; /* это не ATA (например, CD) */
    if (!wait_drq()) return 0;
    u16 id[256];
    for (int i = 0; i < 256; i++) id[i] = inw(ATA_DATA);
    sectors = id[60] | ((u32)id[61] << 16);
    return sectors > 0;
}

u32 ata_sectors(void) { return sectors; }

/* (4.3) RAID-1 (зеркало): второй диск на том же шлейфе (slave) — точная копия первого.
   Каждая запись идёт на оба; если первый не прочитал сектор — читаем со второго.
   Только IDE (не AHCI/NVMe). Включает команда raid (raid on копирует весь диск). */
static int drv;                 /* 0 — первый диск (master), 1 — второй (slave) */
int mirror;                     /* 1 — зеркало работает */
u32 m_sectors, m_errors, m_rescued;
static void select(u32 lba)
{
    outb(ATA_DRIVE, (drv ? 0xF0 : 0xE0) | ((lba >> 24) & 0x0F)); /* master/slave + режим LBA */
    outb(ATA_COUNT, 1);
    outb(ATA_LBA0, lba & 0xFF);
    outb(ATA_LBA1, (lba >> 8) & 0xFF);
    outb(ATA_LBA2, (lba >> 16) & 0xFF);
}

/* Сектор читаем/пишем, не прерываясь: иначе другая задача (или
   подкачка) могла бы вклиниться посреди разговора с диском. */
static inline unsigned long irq_save(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static inline void irq_restore(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }

/* (4.5) весь сектор — одной командой процессора (rep insw / outsw): в виртуальной машине в десятки раз быстрее, чем по 2 байта */
static void sec_in(void *p)        { u32 n = 256; __asm__ volatile("rep insw"  : "+D"(p), "+c"(n) : "d"(ATA_DATA) : "memory"); }
static void sec_out(const void *p) { u32 n = 256; __asm__ volatile("rep outsw" : "+S"(p), "+c"(n) : "d"(ATA_DATA) : "memory"); }
/* k секторов (до 8) одной командой; прерывания уже выключены */
static int ide_in(u32 lba, u8 *b, int k)
{
    if (!wait_ready()) return 0;
    select(lba);
    if (k > 1) outb(ATA_COUNT, k);
    outb(ATA_CMD, 0x20);                        /* READ SECTORS */
    for (; k > 0; k--, b += 512) { if (!wait_drq()) return 0; sec_in(b); inb(ATA_CTRL); }
    return 1;
}
int ata_read(u32 lba, void *buf)
{
    if (use_ahci == 3) return vdisk_read(lba, buf);
    if (use_ahci == 2) return nvme_read(lba, buf);
    if (use_ahci) return ahci_read(lba, buf);
    unsigned long f = irq_save();
    int ok = ide_in(lba, buf, 1);
    if (!ok && mirror && !drv && lba < m_sectors) {     /* (4.3) первый диск не смог — со второго */
        drv = 1; ok = ide_in(lba, buf, 1); m_rescued += ok; drv = 0;
    }
    irq_restore(f);
    return ok;
}
/* (4.7) подряд n секторов: по 8–16 одной командой (раньше каждый сектор — своя команда, и большие файлы читались минутами) */
u8 *disk_buf;                                            /* 8 КБ в модуле (idedma.c): сюда кладут данные IDE DMA и SATA */
int (*ide_dma)(u32 lba, u8 *b, int k, int wr);                  /* idedma.c (модуль): диск сам кладёт данные в память */
int ata_read_n(u32 lba, u8 *b, int n)
{
    for (int k; n > 0; lba += k, b += k * 512, n -= k) {
        k = 1;
        if (use_ahci < 3 && n >= 8) {
            unsigned long f = irq_save();
            k = n >= 16 && use_ahci < 2 && disk_buf ? 16 : 8;
            int ok = use_ahci == 2 ? nvme_read_n(lba, b, k) : use_ahci ? ahci_read_n(lba, b, k) : ide_dma && ide_dma(lba, b, k, 0);
            if (!ok && !use_ahci) { k = 8; ok = ide_in(lba, b, 8); }
            irq_restore(f);
            if (ok) continue;
            k = 1;
        }
        if (!ata_read(lba, b)) return 0;                /* по одному: ошибки, зеркало, другие диски */
    }
    return 1;
}

/* (4.7) Сбросить кэш диска на пластины. Сразу после данных диск ещё занят записью (BSY) и команду просто
   не слышит: раньше 0xE7 шла без ожидания и почти всегда пропадала — журнал RunixFS не защищал от обрыва питания.
   Старому диску на сброс нужно много времени — ждём до ~30 с */
static int flush_cache(void)
{
    inb(ATA_CTRL);
    if (!wait_ready()) return 0;
    outb(ATA_CMD, 0xE7);
    inb(ATA_CTRL);
    for (int i = 0; i < 30000000; i++) {
        u8 st = inb(ATA_CMD);
        if (!(st & 0x80)) return !(st & 0x01);
    }
    return 0;
}
static int write_one(u32 lba, const void *buf, int flush)
{
    if (use_ahci == 3) return vdisk_write(lba, buf, flush);
    if (use_ahci == 2) return nvme_write(lba, buf, flush);
    if (use_ahci) return ahci_write(lba, buf, flush);
    unsigned long f = irq_save();
    int ok = wait_ready();
    if (ok) {
        select(lba);
        outb(ATA_CMD, 0x30);                    /* WRITE SECTORS */
        ok = wait_drq();
    }
    if (ok) {
        const u16 *p = buf;
        sec_out(p);
        ok = flush ? flush_cache() : wait_ready();
    }
    if (mirror && !drv && lba < m_sectors) {          /* (4.3) и на второй диск */
        drv = 1;
        int ok2 = wait_ready();
        if (ok2) { select(lba); outb(ATA_CMD, 0x30); ok2 = wait_drq(); }
        if (ok2) { const u16 *p = buf; sec_out(p); ok2 = flush ? flush_cache() : wait_ready(); }
        drv = 0;
        if (!ok2) m_errors++;
        if (!ok && ok2) ok = 1;                         /* первый сломался — данные есть на втором */
        if (!ok) m_errors++;
    }
    irq_restore(f);
    return ok;
}
int ata_write(u32 lba, const void *buf) { return write_one(lba, buf, 1); }
int ata_write_fast(u32 lba, const void *buf) { return write_one(lba, buf, 0); }   /* подкачка: без сброса кэша */
/* (4.7) подряд n секторов: по 8–16 одной командой (раньше по одному: Chrome писался на диск минутами).
   flush — в конце сбросить кэш диска. Не вышло куском — тот же кусок по одному */
static int ide_out(u32 lba, const u8 *b, int k)
{
    if (!wait_ready()) return 0;
    select(lba); outb(ATA_COUNT, k); outb(ATA_CMD, 0x30);
    for (; k > 0; k--, b += 512) { if (!wait_drq()) return 0; sec_out(b); inb(ATA_CTRL); }
    return wait_ready();
}
int ata_write_n(u32 lba, const u8 *b, int n, int flush)
{
    for (int k; n > 0; lba += k, b += k * 512, n -= k) {
        k = 1;
        if (n > 8 && (use_ahci == 1 || (!use_ahci && !mirror))) {      /* последний сектор — всегда отдельно, со сбросом кэша */
            unsigned long f = irq_save();
            k = n > 16 && disk_buf ? 16 : 8;
            int ok = use_ahci ? ahci_write_n(lba, b, k) : ide_dma && ide_dma(lba, (u8 *)b, k, 1);
            if (!ok && !use_ahci) { k = 8; ok = ide_out(lba, b, 8); }
            irq_restore(f);
            if (ok) continue;
            k = 1;
        }
        if (!write_one(lba, b, flush && n == 1)) return 0;
    }
    return 1;
}

/* (4.3) здоровье диска: 1 — SMART ATA (IDE/SATA), 2 — NVMe Health; 512 байт -> out; 0 — нет */
int disk_smart(u8 *out)
{
    if (use_ahci == 3) return 0;
    if (use_ahci == 2) return nvme_health(out) ? 2 : 0;
    if (use_ahci) return ahci_smart(out) ? 1 : 0;
    if (!sectors) return 0;
    unsigned long f = irq_save();
    int ok = wait_ready();
    if (ok) {
        outb(ATA_DRIVE, 0xA0);
        outb(0x1F1, 0xD0); outb(ATA_COUNT, 1); outb(ATA_LBA0, 0); outb(ATA_LBA1, 0x4F); outb(ATA_LBA2, 0xC2);
        outb(ATA_CMD, 0xB0);                    /* SMART READ DATA */
        ok = wait_drq();
    }
    if (ok) { u16 *p = (u16 *)out; sec_in(p); }
    irq_restore(f);
    return ok ? 1 : 0;
}

/* ---------- (4.3) команда raid ---------- */
u32 slave_sectors(void)                       /* есть ли второй диск: его размер в секторах */
{
    if (use_ahci) return 0;
    unsigned long f = irq_save();
    u32 n = 0;
    for (int i = 0; i < 100000 && (inb(ATA_CMD) & 0x80); i++) ;
    outb(ATA_DRIVE, 0xB0);
    for (int i = 0; i < 4; i++) inb(ATA_CTRL);           /* 400 нс */
    outb(ATA_COUNT, 0); outb(ATA_LBA0, 0); outb(ATA_LBA1, 0); outb(ATA_LBA2, 0);
    outb(ATA_CMD, 0xEC);
    u8 st = inb(ATA_CMD);
    if (st && st != 0xFF) {
        for (int i = 0; i < 1000000 && (inb(ATA_CMD) & 0x80); i++) ;
        if (!inb(ATA_LBA1) && !inb(ATA_LBA2) && wait_drq()) {
            u16 id[256];
            for (int i = 0; i < 256; i++) id[i] = inw(ATA_DATA);
            n = id[60] | ((u32)id[61] << 16);
        }
    }
    outb(ATA_DRIVE, 0xE0);
    for (int i = 0; i < 4; i++) inb(ATA_CTRL);
    irq_restore(f);
    return n;
}
int raw_rw(int d, u32 lba, void *buf, int wr)     /* один сектор на диск d */
{
    unsigned long f = irq_save();
    int was = drv, ok;
    drv = d;
    ok = wait_ready();
    if (ok) { select(lba); outb(ATA_CMD, wr ? 0x30 : 0x20); ok = wait_drq(); }
    if (ok) { u16 *p = buf; if (wr) { sec_out(p); ok = flush_cache(); } else sec_in(p); }
    drv = was;
    irq_restore(f);
    return ok;
}
/* при загрузке: если зеркало было включено — включить снова */
void raid_boot(void)
{
    if (use_ahci || fs_setting_get(SET_RAID) != 1) return;
    u32 s2 = slave_sectors();
    if (s2 < sectors) { klog("RAID-1: the second disk is missing or smaller - working on one disk (degraded)"); return; }
    m_sectors = sectors; mirror = 1;
    klog("RAID-1: mirror on (two disks)");
}
void cmd_raid(char *arg) { kbd_op(KBD_RAID, (long)arg, 0); }      /* (4.7) сама команда — в модуле (raid.c): ядру тесно */
