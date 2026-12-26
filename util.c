/* ============================================================
   util.c — утилиты (как "Дисковая утилита"):
     memtest       проверка оперативной памяти
     fsck [repair] проверка файловой системы (и починка)
     diskinfo      диски и таблица разделов
   И окно Utilities в RuniDesk с теми же кнопками.
   ============================================================ */
#include "runix.h"

/* ------------------------------------------------------------
   Проверка памяти: пишем в свободную память узоры и читаем
   обратно. Если прочитали не то, что записали, — память
   неисправна. Узоры: 0101..., 1010..., и "адрес как число"
   (ловит ячейки, которые откликаются на чужой адрес).
   Проверяем всё выше 8 МБ (ниже — ядро и программы), кроме
   30..44 МБ — там буферы экрана и фоновые программы.
   ------------------------------------------------------------ */
int memtest(void (*progress)(int percent), u32 *tested_kb, u32 *bad_addr)
{
    u32 start = 0x800000, end = (1024 + BOOT_MEM_KB) * 1024;
    if (end > 1024u * 1024 * 1024) end = 1024u * 1024 * 1024;   /* столько размечено страницами */
    if (himem_ok() && end > HIMEM_BASE) end = HIMEM_BASE;     /* выше 64 МБ — браузер, его не трогаем */
    if (end <= start) { *tested_kb = 0; return 1; }
    static const u32 patterns[2] = { 0x55555555, 0xAAAAAAAA };
    u32 total = end - start, step = total / 20;
    for (int pass = 0; pass < 3; pass++) {
        for (u32 a = start; a < end; a += 4) {
            if (a >= EXT_BASE || (a >= BIG_BASE && a < BIG_END + CAGE_MEM)) continue;
            u32 v = pass < 2 ? patterns[pass] : a;
            *(volatile u32 *)a = v;
        }
        for (u32 a = start; a < end; a += 4) {
            if (a >= EXT_BASE || (a >= BIG_BASE && a < BIG_END + CAGE_MEM)) continue;
            u32 v = pass < 2 ? patterns[pass] : a;
            if (*(volatile u32 *)a != v) { *bad_addr = a; *tested_kb = total / 1024; return 0; }
            if (progress && (a - start) % step == 0) progress((pass * 100 + (a - start) * 100 / total) / 3);
        }
    }
    *tested_kb = (total - (end > EXT_BASE ? end - EXT_BASE : 0) - (BIG_END + CAGE_MEM - BIG_BASE)) / 1024;   /* выше 29 МБ: модуль, экран, программы */
    return 1;
}

static void print_progress(int p) { kprintf("\r  testing... %d%%  ", p); }

void cmd_memtest(char *arg)
{
    (void)arg;
    u32 kb, bad = 0;
    kprintf("Memory test: writing patterns into free memory (above 8 MB).\n");
    int ok = memtest(print_progress, &kb, &bad);
    kprintf("\r                      \r");
    if (ok) { shell_set_color(LIGHTGREEN); kprintf("Memory OK: %u MB tested, no errors.\n", kb / 1024); }
    else { shell_set_color(LIGHTRED); kprintf("Memory ERROR at address %08x!\n", bad); }
    shell_set_color(0);
}

void cmd_fsck(char *arg)
{
    struct fs_check r;
    int repair = strcmp(arg, "repair") == 0;
    kprintf("Checking RunixFS2%s...\n", repair ? " and repairing" : "");
    if (!fs_check(repair, &r)) { shell_set_color(LIGHTRED); kprintf("Check failed: %s.\n", fs_error()); shell_set_color(0); return; }
    kprintf("  %d folders, %d files, %d clusters in use\n", r.dirs, r.files, r.used);
    kprintf("  journal: %s\n", fs_journal_on() ? "on (changes survive a power cut)" : "off (only on a hard disk)");
    if (r.lost) kprintf("  %d lost clusters (marked used, but no file owns them)%s\n",
                        r.lost, repair ? " - freed" : "");
    if (r.broken) kprintf("  %d broken file chains\n", r.broken);
    shell_set_color(r.lost || r.broken ? YELLOW : LIGHTGREEN);
    if (!r.lost && !r.broken) kprintf("The file system is healthy.\n");
    else if (!repair) kprintf("Problems found. To fix lost clusters: fsck repair\n");
    else kprintf("Repaired.\n");
    shell_set_color(0);
}

void cmd_diskinfo(char *arg)
{
    (void)arg;
    kprintf("Boot disk:  %s\n", fs_on_hard_disk() ? "hard disk (ATA)" : "floppy 1.44 MB");
    if (!ata_init()) { kprintf("Hard disk:  not found\n"); return; }
    kprintf("Hard disk:  %u MB (%u sectors)\n", ata_sectors() / 2048, ata_sectors());
    static u8 mbr[512];
    if (!ata_read(0, mbr)) { kprintf("  can not read the first sector\n"); return; }
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) { kprintf("  not partitioned (empty disk)\n"); return; }
    kprintf("Partition table (MBR):\n");
    for (int i = 0; i < 4; i++) {
        u8 *p = mbr + 446 + i * 16;
        u32 start, size;
        memcpy(&start, p + 8, 4);
        memcpy(&size, p + 12, 4);
        if (!p[4]) continue;
        kprintf("  #%d  type %02x%s  sectors %u..%u  (%u KB)%s\n", i + 1, p[4],
                p[4] == 0x7F ? " (Runix)" : "", start, start + size - 1, size / 2,
                p[0] == 0x80 ? "  active" : "");
    }
}

/* ------------------------------------------------------------
   Окно Utilities: кнопки и журнал результатов
   ------------------------------------------------------------ */
#define LOG_LINES 7
static char log[LOG_LINES][34];
static int log_n;

static void log_add(const char *s)
{
    if (log_n == LOG_LINES) { memmove(log[0], log[1], sizeof(log) - sizeof(log[0])); log_n--; }
    int l = strlen(s);
    if (l > 33) l = 33;
    memcpy(log[log_n], s, l);
    log[log_n][l] = 0;
    log_n++;
}

static const char *buttons[4] = { "Disk", "Check", "Repair", "Memory" };

void util_draw(int x, int y, int w, int h)
{
    (void)w; (void)h;
    for (int i = 0; i < 4; i++) {
        gfx_rect(x + 6 + i * 70, y + 4, 64, 14, i == 2 ? RED : BLUE);
        gfx_text(x + 6 + i * 70 + (64 - gfx_tw(buttons[i])) / 2, y + 7, buttons[i], WHITE);
    }
    gfx_rect(x + 6, y + 24, 274, LOG_LINES * 10 + 6, BLACK);
    for (int i = 0; i < log_n; i++) gfx_text(x + 10, y + 28 + i * 10, log[i], LIGHTGREEN);
    if (!log_n) gfx_text(x + 10, y + 28, "Choose a check above.", DARKGRAY);
}

static void mem_progress(int p) { (void)p; }

void util_click(int x, int y)
{
    if (y < 4 || y >= 18) return;
    int b = (x - 6) / 70;
    if (b < 0 || b > 3 || (x - 6) % 70 >= 64) return;
    char l[48];
    if (b == 0) {
        ksprintf(l, "Boot: %s", fs_on_hard_disk() ? "hard disk" : "floppy");
        log_add(l);
        if (ata_init()) { ksprintf(l, "Hard disk: %u MB", ata_sectors() / 2048); log_add(l); }
        else log_add("Hard disk: not found");
        ksprintf(l, "RunixFS2: %u KB free", fs_free_bytes() / 1024);
        log_add(l);
    } else if (b == 1 || b == 2) {
        struct fs_check r;
        if (!fs_check(b == 2, &r)) { log_add("Check failed"); }
        else {
            ksprintf(l, "%d folders, %d files", r.dirs, r.files);
            log_add(l);
            if (r.lost || r.broken) {
                ksprintf(l, "Lost: %d  broken: %d%s", r.lost, r.broken, b == 2 ? " (fixed)" : "");
                log_add(l);
            } else log_add("File system is healthy.");
        }
    } else {
        u32 kb, bad;
        log_add("Testing memory...");
        desk_redraw();
        desk_flush();                   /* показать надпись до долгого теста */
        if (memtest(mem_progress, &kb, &bad)) { ksprintf(l, "Memory OK: %u MB tested", kb / 1024); log_add(l); }
        else { ksprintf(l, "Memory ERROR at %08x", bad); log_add(l); }
    }
    sound_fx(880, 40);
    desk_redraw();
}
