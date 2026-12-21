/* ============================================================
   monitor.c — монитор системы: память, процессор, хранилище,
   задачи, сеть. Команда sysmon и окно Monitor в RuniDesk.

   Нагрузка процессора: за последнюю секунду смотрим, сколько
   тиков таймера досталось задаче idle ("нечего делать") —
   это свободное время, остальное — занято.
   ============================================================ */
#include "runix.h"

extern char __image_end[], __bss_start[], __kernel_end[];

struct sysinfo {
    u32 ram_kb, bios_kb, code_kb, data_kb, prog_kb, free_kb;
    u32 disk_kb, disk_free_kb;
    int cpu;                        /* занятость, % */
    int tasks;
    u32 uptime;
};

static u32 last_ticks, last_idle;
static int cpu_busy;

/* Замер нагрузки (вызывать примерно раз в секунду) */
static void sample_cpu(void)
{
    u32 now = timer_ticks(), idle = task_idle_ticks();
    if (last_ticks && now > last_ticks) {
        u32 dt = now - last_ticks, di = idle - last_idle;
        cpu_busy = di >= dt ? 0 : 100 - di * 100 / dt;
    }
    last_ticks = now;
    last_idle = idle;
}

static void collect(struct sysinfo *s)
{
    s->ram_kb = 1024 + BOOT_MEM_KB;
    s->bios_kb = 1024 - ((u32)__image_end - 0x10000 + 1023) / 1024;  /* BIOS, видео, буферы */
    s->code_kb = ((u32)__image_end - 0x10000 + 1023) / 1024;
    s->data_kb = ((u32)__kernel_end - (u32)__bss_start + 1023) / 1024 + 3 * 1024; /* + стек и запас до 4 МБ */
    s->prog_kb = 4096;                                              /* место для программ */
    u32 used = 1024 + s->data_kb + s->prog_kb;
    s->free_kb = s->ram_kb > used ? s->ram_kb - used : 0;
    s->disk_kb = fs_ready() ? fs_total_bytes() / 1024 : 1;
    s->disk_free_kb = fs_ready() ? fs_free_bytes() / 1024 : 0;
    s->cpu = cpu_busy;
    s->tasks = task_count();
    s->uptime = timer_ticks() / TIMER_HZ;
}

/* ------------------------------------------------------------
   sysmon — живая сводка в консоли (Esc — выход)
   ------------------------------------------------------------ */
static void text(int x, int y, const char *s, u8 a) { for (; *s; s++) screen_put(x++, y, *s, a); }

static void bar(int x, int y, int w, int percent, u8 color)
{
    int full = percent * w / 100;
    for (int i = 0; i < w; i++) screen_put(x + i, y, i < full ? (char)219 : (char)176, i < full ? color : DARKGRAY);
}

void cmd_sysmon(char *arg)
{
    (void)arg;
    screen_cursor_visible(0);
    for (int y = 0; y < 25; y++) for (int x = 0; x < 80; x++) screen_put(x, y, ' ', LIGHTGRAY);
    sample_cpu();
    while (!key_ready()) {
        sleep_ms(1000);
        sample_cpu();
        struct sysinfo s;
        collect(&s);
        char l[80];
        text(2, 1, "RUNIX SYSTEM MONITOR                         Esc - exit", YELLOW);
        ksprintf(l, "Running on %s", machine_name());
        text(2, 2, "                                                        ", 0);
        text(2, 2, l, DARKGRAY);

        ksprintf(l, "CPU      %3d%% busy   (%d tasks)       ", s.cpu, s.tasks);
        text(2, 4, l, WHITE);
        bar(2, 5, 60, s.cpu, s.cpu > 80 ? LIGHTRED : LIGHTGREEN);

        int ram_used = (s.ram_kb - s.free_kb) * 100 / s.ram_kb;
        ksprintf(l, "Memory   %u MB total, %u MB free           ", s.ram_kb / 1024, s.free_kb / 1024);
        text(2, 7, l, WHITE);
        bar(2, 8, 60, ram_used, LIGHTCYAN);
        ksprintf(l, "  BIOS + video:   %4u KB   kernel code:      %4u KB", s.bios_kb, s.code_kb);
        text(2, 9, l, LIGHTGRAY);
        ksprintf(l, "  kernel data:    %4u KB   programs (4..8 MB): %u KB", s.data_kb, s.prog_kb);
        text(2, 10, l, LIGHTGRAY);

        int disk_used = (s.disk_kb - s.disk_free_kb) * 100 / s.disk_kb;
        ksprintf(l, "Storage  RunixFS3 on the %s: %u KB free of %u KB   ",
                 fs_on_hard_disk() ? "hard disk" : "floppy", s.disk_free_kb, s.disk_kb);
        text(2, 12, l, WHITE);
        bar(2, 13, 60, disk_used, YELLOW);

        char ip[16] = "-";
        if (net_up()) { u8 mac[6]; u32 a, g, m, d; net_info(mac, &a, &g, &m, &d); ip_to_str(a, ip); }
        ksprintf(l, "Network  %s   address %s                ", net_up() ? "up" : "down", ip);
        text(2, 15, l, WHITE);
        if (wifi_connected) {
            ksprintf(l, "Wi-Fi    via the host: %s, %d dBm           ", wifi_current.ssid, wifi_current.rssi);
            text(2, 16, l, WHITE);
        }
        ksprintf(l, "Uptime   %u h %u min %u s     ", s.uptime / 3600, s.uptime / 60 % 60, s.uptime % 60);
        text(2, 18, l, WHITE);
    }
    getkey();
    screen_cursor_visible(1);
    screen_clear();
}

/* ------------------------------------------------------------
   Окно Monitor в RuniDesk (перерисовывается раз в секунду)
   ------------------------------------------------------------ */
static void gbar(int x, int y, int w, int percent, u8 color)
{
    gfx_rect(x, y, w, 7, DARKGRAY);
    gfx_rect(x, y, w * percent / 100, 7, color);
}

void mon_draw(int x, int y, int w, int h)
{
    (void)h;
    static u32 last;
    if (timer_ticks() - last >= TIMER_HZ) { sample_cpu(); last = timer_ticks(); }
    struct sysinfo s;
    collect(&s);
    char l[48];
    ksprintf(l, "CPU: %d%% busy, %d tasks", s.cpu, s.tasks);
    gfx_text(x + 6, y + 4, l, BLACK);
    gbar(x + 6, y + 14, w - 12, s.cpu, s.cpu > 80 ? RED : GREEN);
    ksprintf(l, "Memory: %u of %u MB free", s.free_kb / 1024, s.ram_kb / 1024);
    gfx_text(x + 6, y + 28, l, BLACK);
    gbar(x + 6, y + 38, w - 12, (s.ram_kb - s.free_kb) * 100 / s.ram_kb, CYAN);
    ksprintf(l, "Disk: %u of %u KB free", s.disk_free_kb, s.disk_kb);
    gfx_text(x + 6, y + 52, l, BLACK);
    gbar(x + 6, y + 62, w - 12, (s.disk_kb - s.disk_free_kb) * 100 / s.disk_kb, BROWN);
    char ip[16] = "off";
    if (net_up()) { u8 mac[6]; u32 a, g, m, d; net_info(mac, &a, &g, &m, &d); ip_to_str(a, ip); }
    ksprintf(l, "Network: %s", ip);
    gfx_text(x + 6, y + 76, l, BLACK);
    ksprintf(l, "Up: %u h %u min %u s", s.uptime / 3600, s.uptime / 60 % 60, s.uptime % 60);
    gfx_text(x + 6, y + 88, l, DARKGRAY);
    gfx_text(x + 6, y + 100, machine_is_virtual() ? "In a sandbox (virtual)" : "On a real computer", DARKGRAY);
}
