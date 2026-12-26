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
static int mirror;              /* 1 — зеркало работает */
static u32 m_sectors, m_errors, m_rescued;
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
int ata_read(u32 lba, void *buf)
{
    if (use_ahci == 2) return nvme_read(lba, buf);
    if (use_ahci) return ahci_read(lba, buf);
    unsigned long f = irq_save();
    int ok = wait_ready();
    if (ok) {
        select(lba);
        outb(ATA_CMD, 0x20);                    /* READ SECTORS */
        ok = wait_drq();
    }
    if (ok) { u16 *p = buf; sec_in(p); }
    if (!ok && mirror && !drv && lba < m_sectors) {     /* (4.3) первый диск не смог — со второго */
        drv = 1; ok = wait_ready();
        if (ok) { select(lba); outb(ATA_CMD, 0x20); ok = wait_drq(); }
        if (ok) { u16 *p = buf; sec_in(p); m_rescued++; }
        drv = 0;
    }
    irq_restore(f);
    return ok;
}

static int write_one(u32 lba, const void *buf, int flush)
{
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
        if (flush) outb(ATA_CMD, 0xE7);         /* сбросить кэш диска на пластины */
        ok = wait_ready();
    }
    if (mirror && !drv && lba < m_sectors) {          /* (4.3) и на второй диск */
        drv = 1;
        int ok2 = wait_ready();
        if (ok2) { select(lba); outb(ATA_CMD, 0x30); ok2 = wait_drq(); }
        if (ok2) { const u16 *p = buf; sec_out(p); if (flush) outb(ATA_CMD, 0xE7); ok2 = wait_ready(); }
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

/* (4.3) здоровье диска: 1 — SMART ATA (IDE/SATA), 2 — NVMe Health; 512 байт -> out; 0 — нет */
int disk_smart(u8 *out)
{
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
static u32 slave_sectors(void)                       /* есть ли второй диск: его размер в секторах */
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
static int raw_rw(int d, u32 lba, void *buf, int wr)     /* один сектор на диск d */
{
    unsigned long f = irq_save();
    int was = drv, ok;
    drv = d;
    ok = wait_ready();
    if (ok) { select(lba); outb(ATA_CMD, wr ? 0x30 : 0x20); ok = wait_drq(); }
    if (ok) { u16 *p = buf; if (wr) { sec_out(p); outb(ATA_CMD, 0xE7); ok = wait_ready(); } else sec_in(p); }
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
static void bar(u32 i, u32 n) { static int last = -1; int p = (int)(i / (n / 100 + 1)); if (i && p / 10 == last / 10 && i < n) return; last = p; kprintf(prog_task_bg() ? "  %d%%\n" : "\r  %d%% (%u of %u MB)  ", p, i / 2048, n / 2048); }
static int raid_copy(void)                            /* весь первый диск -> второй */
{
    static u8 b[512 * 8];
    u32 n = sectors;
    kprintf("Copying the whole disk (%u MB) to the second one. Esc - stop.\n", n / 2048);
    m_sectors = 0; mirror = 1;                        /* уже скопированное — сразу зеркалится (система пишет и во время копии) */
    for (u32 i = 0; i < n; i++) {
        u8 *p = b + (i % 8) * 512;
        unsigned long f = irq_save();                   /* прочитать и записать сектор — без вклиниваний */
        if (!raw_rw(0, i, p, 0)) { memset(p, 0, 512); m_errors++; }
        int w = raw_rw(1, i, p, 1);
        if (w) m_sectors = i + 1;
        irq_restore(f);
        if (!w) { mirror = 0; kprintf("\nWrite error on the second disk at sector %u.\n", i); return 0; }
        if (i % 4096 == 0) { bar(i, n); if (key_ready() && getkey() == KEY_ESC) { mirror = 0; kprintf("\nStopped: the mirror is NOT on.\n"); return 0; } }
    }
    bar(n, n); kprintf("\n");
    return 1;
}
void cmd_raid(char *arg)
{
    while (*arg == ' ') arg++;
    u32 s2 = slave_sectors();
    if (!strcmp(arg, "on") || !strcmp(arg, "sync")) {
        if (!user_is_admin()) { kprintf("Only the administrator.\n"); return; }
        if (use_ahci) { kprintf("RAID-1 works with IDE disks only (this computer has SATA AHCI/NVMe).\n"); return; }
        if (!fs_on_hard_disk()) { kprintf("Runix is not installed on the hard disk (install).\n"); return; }
        if (!s2) { kprintf("No second disk: connect it as IDE primary slave (in VirtualBox: IDE port 0, device 1).\n"); return; }
        if (s2 < sectors) { kprintf("The second disk is smaller (%u MB) than the first (%u MB).\n", s2 / 2048, sectors / 2048); return; }
        if (!strcmp(arg, "on")) {
            kprintf("EVERYTHING on the second disk (%u MB) will be replaced by a copy of the first. Continue? (y/n) ", s2 / 2048);
            int k = getkey(); kprintf("%c\n", k);
            if (k != 'y' && k != 'Y') { kprintf("Cancelled.\n"); return; }
        }
        m_errors = 0;
        if (!raid_copy()) return;
        m_sectors = sectors; mirror = 1;
        fs_setting_set(SET_RAID, 1);
        klog("RAID-1: mirror on");
        kprintf("RAID-1 is on: every write goes to both disks. If one dies, the data is on the other.\n");
        return;
    }
    if (!strcmp(arg, "off")) {
        if (!user_is_admin()) { kprintf("Only the administrator.\n"); return; }
        mirror = 0; fs_setting_set(SET_RAID, 0); klog("RAID-1: mirror off");
        kprintf("RAID-1 is off. The second disk keeps its copy (old from now on).\n");
        return;
    }
    if (!strcmp(arg, "check")) {                       /* сравнить оба диска */
        if (!mirror) { kprintf("The mirror is off.\n"); return; }
        static u8 a[512], b2[512];
        u32 diff = 0, bad = 0, n = m_sectors;
        kprintf("Comparing the disks (%u MB). Esc - stop.\n", n / 2048);
        for (u32 i = 0; i < n; i++) {
            unsigned long f = irq_save();               /* сравнить и поправить — без вклиниваний */
            int r1 = raw_rw(0, i, a, 0), r2 = raw_rw(1, i, b2, 0);
            if (!r1 || !r2) bad++;
            else if (memcmp(a, b2, 512)) { diff++; raw_rw(1, i, a, 1); }   /* второй — по первому */
            irq_restore(f);
            if (i % 4096 == 0) { bar(i, n); if (key_ready() && getkey() == KEY_ESC) break; }
        }
        kprintf("\nDifferent sectors: %u (fixed from the first disk), unreadable: %u.\n", diff, bad);
        return;
    }
    kprintf("RAID-1 (mirror of two disks): %s\n", mirror ? "ON" : fs_setting_get(SET_RAID) == 1 ? "DEGRADED - the second disk is missing" : "off");
    kprintf("  first disk:  %u MB%s\n", sectors / 2048, use_ahci ? " (SATA/NVMe: RAID-1 needs IDE)" : "");
    if (s2) kprintf("  second disk: %u MB (IDE primary slave)\n", s2 / 2048); else kprintf("  second disk: not found\n");
    if (mirror) kprintf("  write errors: %u, sectors read from the second disk: %u\n", m_errors, m_rescued);
    kprintf("  raid on - make the mirror, raid check - compare and fix, raid off\n");
}
