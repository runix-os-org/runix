/* ============================================================
   raid.c — команда raid: зеркало двух дисков IDE (RAID-1).
   Само зеркало (каждая запись — на оба диска) — в ata.c.
   (4.7) вынесено из ядра в модуль: там тесно.
   ============================================================ */
#include "runix.h"
extern int mirror; extern u32 m_sectors, m_errors, m_rescued;
u32 slave_sectors(void); int raw_rw(int d, u32 lba, void *buf, int wr);
#define SECT ata_sectors()
static inline unsigned long irq_save(void) { unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f)); return f; }
static inline void irq_restore(unsigned long f) { if (f & 0x200) __asm__ volatile("sti"); }

static void bar(u32 i, u32 n) { static int last = -1; int p = (int)(i / (n / 100 + 1)); if (i && p / 10 == last / 10 && i < n) return; last = p; kprintf(prog_task_bg() ? "  %d%%\n" : "\r  %d%% (%u of %u MB)  ", p, i / 2048, n / 2048); }
static int raid_copy(void)                            /* весь первый диск -> второй */
{
    static u8 b[512 * 8];
    u32 n = SECT;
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
void raid_cmd(char *arg)
{
    while (*arg == ' ') arg++;
    u32 s2 = slave_sectors();
    if (!strcmp(arg, "on") || !strcmp(arg, "sync")) {
        if (!user_is_admin()) { kprintf("Only the administrator.\n"); return; }
        if (ata_is_ahci()) { kprintf("RAID-1 works with IDE disks only (this computer has SATA AHCI/NVMe).\n"); return; }
        if (!fs_on_hard_disk()) { kprintf("Runix is not installed on the hard disk (install).\n"); return; }
        if (!s2) { kprintf("No second disk: connect it as IDE primary slave (in VirtualBox: IDE port 0, device 1).\n"); return; }
        if (s2 < SECT) { kprintf("The second disk is smaller (%u MB) than the first (%u MB).\n", s2 / 2048, SECT / 2048); return; }
        if (!strcmp(arg, "on")) {
            kprintf("EVERYTHING on the second disk (%u MB) will be replaced by a copy of the first. Continue? (y/n) ", s2 / 2048);
            int k = getkey(); kprintf("%c\n", k);
            if (k != 'y' && k != 'Y') { kprintf("Cancelled.\n"); return; }
        }
        m_errors = 0;
        if (!raid_copy()) return;
        m_sectors = SECT; mirror = 1;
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
    kprintf("  first disk:  %u MB%s\n", SECT / 2048, ata_is_ahci() ? " (SATA/NVMe: RAID-1 needs IDE)" : "");
    if (s2) kprintf("  second disk: %u MB (IDE primary slave)\n", s2 / 2048); else kprintf("  second disk: not found\n");
    if (mirror) kprintf("  write errors: %u, sectors read from the second disk: %u\n", m_errors, m_rescued);
    kprintf("  raid on - make the mirror, raid check - compare and fix, raid off\n");
}
