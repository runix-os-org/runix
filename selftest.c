/* ============================================================
   selftest.c — проверка железа (с 3.1): "Runix Test".

     selftest        проверить и показать
     selftest save   и записать отчёт selftest.txt (на флешку, если
                     она есть, иначе в /) — вместе с hwinfo

   Флешка "Runix Test" (make_usb.sh test) запускает это сама при
   загрузке: вставили, включили, подождали — отчёт уже на флешке.
   ============================================================ */
#include "runix.h"

int acpi_s5_found(void);
static int ok_n, fail_n;
static void line(int st, const char *what, const char *info)       /* st: 1 OK, 0 FAIL, -1 нет такого */
{
    set_color(st == 1 ? LIGHTGREEN : st == 0 ? LIGHTRED : DARKGRAY, BLACK);
    kprintf("[%s] ", st == 1 ? " OK " : st == 0 ? "FAIL" : " -- ");
    set_color(LIGHTGRAY, BLACK);
    char w[16]; int l = strlen(what); if (l > 11) l = 11;
    memcpy(w, what, l); while (l < 11) w[l++] = ' '; w[l] = 0;   /* столбик шириной 11 */
    kprintf("%s%s\n", w, info);
    if (st == 1) ok_n++; else if (st == 0) fail_n++;
}

static void run_checks(void)
{
    char s[120];
    ok_n = fail_n = 0;
    kprintf("Runix %s (%s) self-test\n\n", RUNIX_VERSION, RUNIX_BITS);
    /* процессор */
    u32 a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001));
    ksprintf(s, "%d processor(s) work, 64-bit: %s", cpu_count(), (d >> 29) & 1 ? "yes" : "no");
    line(1, "CPU", s);
    /* память: 1 МБ узором туда-обратно (свободная область загрузок) */
    volatile u32 *m = (volatile u32 *)0x1600000;
    int bad = 0;
    for (int i = 0; i < 0x40000; i++) m[i] = 0xA5A50000u ^ i;
    for (int i = 0; i < 0x40000; i++) if (m[i] != (0xA5A50000u ^ (u32)i)) bad++;
    ksprintf(s, "%u MB%s, 1 MB written and read back%s", mem_total_mb(), himem_total_mb ? " (incl. above 4 GB)" : "", bad ? " - ERRORS" : "");
    line(!bad, "Memory", s);
    /* таймер против часов */
    struct datetime t0, t1;
    rtc_read(&t0);
    do rtc_read(&t1); while (t1.sec == t0.sec);           /* начало секунды */
    u32 k0 = timer_ticks();
    do rtc_read(&t0); while (t0.sec == t1.sec);
    u32 k1 = timer_ticks() - k0;
    ksprintf(s, "%u ticks in 1 s of the clock (need %d)", k1, TIMER_HZ);
    line(k1 >= TIMER_HZ * 9 / 10 && k1 <= TIMER_HZ * 11 / 10, "Timer", s);
    /* диски */
    static u8 sec[512];
    if (ata_init()) {
        int r = ata_read(0, sec);
        ksprintf(s, "%s, sector 0 %s", ata_is_ahci() == 2 ? "NVMe" : ata_is_ahci() ? "SATA (AHCI)" : "IDE", r ? "read" : "NOT read");
        line(r, "Disk", s);
    } else line(-1, "Disk", "no hard disk found");
    /* USB */
    static char cap[2048];
    int n = shell_capture("lsusb", cap, sizeof(cap) - 1);
    cap[n > 0 ? n : 0] = 0;
    int ctrl = 0, dev = 0;
    for (char *p = cap; *p; p++) { if (!memcmp(p, "USB controller", 14)) ctrl++; if (!memcmp(p, "port ", 5)) dev++; }
    ksprintf(s, "%d controller(s), %d device(s)", ctrl, dev);
    line(ctrl ? 1 : -1, "USB", s);
    /* звук */
    if (hda_present()) {
        n = shell_capture("hda", cap, sizeof(cap) - 1);
        cap[n > 0 ? n : 0] = 0;
        int moving = 0;
        for (char *p = cap; *p; p++) if (!memcmp(p, "moving - OK", 11)) { moving = 1; break; }
        line(moving, "Sound", moving ? "Intel HD Audio, the card plays" : "Intel HD Audio found, but it does not play");
    } else line(-1, "Sound", "no HD Audio card");
    /* сеть */
    if (net_up() || net_init()) {
        ksprintf(s, "%s, address from DHCP", net_card_name());
        line(1, "Network", s);
        u32 ip = dns_lookup("example.com");
        line(ip != 0, "Internet", ip ? "DNS works (example.com found)" : "DNS: no answer");
        if (ip && tcp_trylock()) {
            int c2 = tcp_connect(ip, 80);
            if (c2) tcp_close();
            tcp_unlock();
            line(c2, "Web", c2 ? "connected to a web server" : "can not connect to a web server");
        }
    } else line(0, "Network", "no wired network (Wi-Fi needs a driver)");
    /* экран, мышь, питание */
    if (vga_is_graphics()) { ksprintf(s, "%d x %d graphics", gfx_phys_w(), gfx_phys_h()); line(1, "Screen", s); }
    else line(1, "Screen", "text mode works (try: desk)");
    line(mouse_present() ? 1 : -1, "Mouse", mouse_present() ? "found" : "no PS/2 mouse (USB mouse: try it on the desktop)");
    line(acpi_s5_found() ? 1 : 0, "Power off", acpi_s5_found() ? "ACPI: Runix can switch the computer off" : "ACPI tables not understood: power off may not work");
    int pct, chg;
    if (battery_read(&pct, &chg)) { ksprintf(s, "%d%%%s", pct, chg ? ", charging" : ""); line(1, "Battery", s); }
    else line(-1, "Battery", "none (desktop computer?)");
    kprintf("\n%d OK, %d FAIL.%s\n", ok_n, fail_n, fail_n ? " Send this report to the author: selftest save" : " Everything that Runix checks works.");
}

void cmd_selftest(char *arg)
{
    while (*arg == ' ') arg++;
    if (strcmp(arg, "save")) { run_checks(); return; }
    char *buf = (char *)0x1500000;                  /* рабочая память (не в переменных ядра), 12 КБ */
    int n = shell_capture("selftest", buf, 6000);
    buf[n] = '\n';
    n += 1 + shell_capture("hwinfo", buf + n + 1, 12288 - n - 2);
    u32 sz;
    const char *path = fs_stat("/usb", &sz) == 2 ? "/usb/selftest.txt" : "/selftest.txt";
    run_checks();
    if (fs_write_file(path, buf, n)) {
        if (live_usb_active()) {                    /* Runix с флешки — сразу на неё */
            if (live_save() >= 0) kprintf("Report saved on the flash drive: %s\n", path);
            else kprintf("Report is in memory (%s), but the flash drive was not found to write it.\n", path);
        }
        else kprintf("Report saved: %s\n", path);
    }
    else kprintf("Could not save %s: %s\n", path, fs_error());
}
