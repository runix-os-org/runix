/* ============================================================
   kernel.c — сердце Runix: функция kmain().

   Сюда прыгает entry.asm. Процессор уже в 32-битном
   защищённом режиме, BIOS недоступен. kmain по очереди
   запускает драйверы, включает прерывания и отдаёт
   управление консоли.
   ============================================================ */
#include "runix.h"
int kernel_check;                       /* (4.5) kguard.c: подпись ядра на диске (runix.h) */

extern char __kernel_end[], __image_end[], __bss_start[], __text_start[];

static void ok(const char *what)
{
    if (splash_active()) { splash_step(what); klog(what); return; }   /* экран загрузки: только полоса растёт */
    set_color(LIGHTGREEN, BLACK);
    puts("  [ OK ] ");
    set_color(LIGHTGRAY, BLACK);
    kprintf("%s\n", what);
    klog(what);
}

static void fail(const char *what)
{
    if (splash_active()) { char l0[100]; splash_step(what); ksprintf(l0, "FAIL: %s", what); klog(l0); return; }
    set_color(LIGHTRED, BLACK);
    puts("  [FAIL] ");
    set_color(LIGHTGRAY, BLACK);
    kprintf("%s\n", what);
    char l[100];
    ksprintf(l, "FAIL: %s", what);
    klog(l);
}

u32 boot_mem_saved;
u32 boot_rsdp_saved;
u32 himem_start_mb, himem_mb, himem_total_mb;
u32 mem_total_mb(void) { return 1 + BOOT_MEM_KB / 1024 + himem_total_mb; }   /* (4.3) вся память, МБ */          /* (с 3.1) самый большой кусок памяти выше 4 ГБ (от UEFI) */
u8  boot_drive_saved;
u32 boot_live_saved;                        /* 'USBL' — загрузчик уже скопировал систему с флешки в память */

u32 boot_ebda_saved;
void kmain(void)
{
    security_init();                    /* (3.3) случайная метка-"канарейка" против переполнения стека */
    boot_mem_saved = boot_mem_kb();     /* пока страница 0 ещё есть */
    boot_drive_saved = boot_drive();
    { u32 r; __asm__ volatile("movl 0x50C, %0" : "=r"(r)); boot_rsdp_saved = r; }   /* (с 3.1) UEFI: адрес таблиц ACPI */
    if (boot_rsdp_saved && !memcmp((const void *)(unsigned long)boot_rsdp_saved, "RSD PTR ", 8)) {   /* только загрузчик UEFI кладёт и это */
        u32 a, b; __asm__ volatile("movl 0x510, %0" : "=r"(a)); __asm__ volatile("movl 0x514, %0" : "=r"(b));
        if (a >= 4096 && b < 0x1000000) { himem_start_mb = a; himem_mb = b; }     /* (с 3.1) память выше 4 ГБ, в МБ */
        { u32 t; __asm__ volatile("movl 0x518, %0" : "=r"(t)); himem_total_mb = t >= himem_mb && t < 0x10000000 ? t : himem_mb; }   /* (4.3) вся выше 4 ГБ */
    }
    boot_live_saved = *(volatile u32 *)0x508;
    boot_ebda_saved = (u32)*(volatile u16 *)0x40E << 4;   /* (4.1) где область EBDA (там бывает "RSD PTR ") — пока есть страница 0 */
    vga_vesa_boot();                    /* (4.1) экран VESA (настоящий компьютер), пока есть страница 0 */
    vga_vesa_start();
    screen_init();
    cyr_init();                         /* строчные русские буквы — из заглавных и латиницы */
    vga_font_cyrillic();                /* русские буквы в текстовом шрифте */
    set_color(LIGHTGREEN, BLACK);
    kprintf("Runix %s - kernel in C, %s (" RUNIX_DATE ", by " RUNIX_AUTHOR ")\n\n", RUNIX_VERSION, RUNIX_BITS);
    set_color(LIGHTGRAY, BLACK);

    if (vga_vesa) { char sc[96]; ksprintf(sc, "Screen: %dx%d framebuffer, VESA or UEFI (text drawn by Runix)", vga_vesa_w(), vga_vesa_h()); ok(sc); }
    else ok("Screen: VGA text 80x25 (memory 0xB8000)");

    gdt_init();
    ok("Segments: kernel ring 0, programs ring 3, TSS");

    idt_init();
    ok("Interrupts: IDT with 48 entries, PIC remapped to 32..47");

    paging_init();
    vga_vesa_map();                     /* (4.1) видеопамять VESA — видна и со страницами */
    if (1024 + BOOT_MEM_KB >= (KBUF + KBUF_SIZE) / 1024) memset((void *)KBUF, 0, KBUF_SIZE);   /* большие буферы (52..56 МБ) — с нуля, как переменные */
    else fail("Memory: less than 56 MB - Viewer, Paint, program windows and the player need more");
    char pg[110];                               /* (3.4) было 70 — с NX строка длиннее */
    ksprintf(pg, "Paging: page 0 unmapped, kernel code read-only (%u KB)%s", paging_readonly_kb(), paging_nx() ? ", data not executable (NX)" : "");
    ok(pg);

    timer_init();
    ok("Timer: PIT, 100 ticks per second (IRQ 0)");

    keyboard_init();
    ok("Keyboard: PS/2, US layout (IRQ 1)");

    task_init();
    irq_on();               /* с этого момента прерывания работают */
    ok("Interrupts enabled");
    ok("Multitasking: task switch on every timer tick (10 ms)");
    smp_init();                                 /* другие процессоры: разбудить и посчитать */
    {
        char cl[64];
        ksprintf(cl, "Processors: %d%s", cpu_count(), cpu_count() > 1 ? " (SMP: the others start with INIT + SIPI)" : "");
        ok(cl);
    }

    if (BOOT_DRIVE & 0x80) {                /* загрузились с жёсткого диска */
        if (ata_init()) { char dl[40]; ksprintf(dl, "Hard disk: %s", disk_kind()); ok(dl); }
        else fail("Hard disk: no answer");
    } else if (boot_live_saved != 0x564C4443u) {   /* (4.3) 'CDLV' — CD уже в памяти, дискету не ищем */
        if (floppy_init()) ok("Floppy: FDC + DMA channel 2 (IRQ 6)");
        else fail("Floppy: no answer from the controller");
    }

    int live = usb_live_init();
    if (live == 1) ok("USB flash drive: the system is copied into memory (Live USB)");
    else if (live == 2) ok("CD: the system is copied into memory by the BIOS (Live CD)");
    int fs_ok = fs_init();
    int cd = (!fs_ok && !(BOOT_DRIVE & 0x80)) ? cd_boot_init() : 0;   /* дискеты нет — может, мы с CD? */
    if (cd > 0) {
        ok("CD-ROM: ATAPI, the system is copied into memory (Live CD)");
        fs_ok = fs_init();
    } else if (cd < 0) fail("Live CD needs 64 MB of memory: on less, boot from a floppy or a hard disk");   /* (3.6) */
    if (fs_ok && fs_on_hard_disk()) {           /* размеченный диск: подкачка и Data */
        char pl[70];
        u32 ds;
        if (swap_partition_mb()) { ksprintf(pl, "Swap partition: %u MB", swap_partition_mb()); ok(pl); }
        if (data_partition(0, &ds)) { ksprintf(pl, "Data partition (FAT16): %u MB - folder /data", ds / 2048); ok(pl); }
        raid_boot();                            /* (4.3) зеркало на второй диск */
    }
    if (fs_ok && fs_setting_get(SET_WELCOME_OFF) == 1 && !fs_setting_get(SET_BOOT_CONSOLE) && fs_setting_get(SET_DIRTY) != 1)
        splash_start();                     /* дальше будет рабочий стол: красивый экран загрузки */
    if (fs_ok) {
        char line[60];
        ksprintf(line, "Files: RunixFS2 (folders), %u KB free", fs_free_bytes() / 1024);
        ok(line);
        panic_saved_check();                /* (4.4) прошлый раз была паника — отчёт в /var/panic.txt */
    } else fail("Files: can not read RunixFS");
    if (fs_ready()) {                       /* модуль: браузер, HTTPS, картинки, игры, установщик */
        int n = ext_load();
        char line[70];
        if (n) { ksprintf(line, "Module /sys/ext.bin loaded (%d KB)", n / 1024); ok(line); }
        else fail("Module /sys/ext.bin: not loaded (browser, HTTPS, games are off)");
        ksprintf(line, "Kernel lock: read-only code%s%s%s%s, %s", paging_nx() ? ", NX" : "", paging_smep() & 1 ? ", SMEP" : "",
                 paging_smep() & 2 ? ", SMAP" : "", paging_smep() & 4 ? ", UMIP" : "",
                 kernel_check == 1 ? "signature OK" : kernel_check == 2 ? "CHANGED!" : "not signed");
        if (kernel_check == 2) fail(line); else ok(line);
    }

    /* Прошлый раз выключили неправильно? Спросить, как запускаться */
    if (fs_ready()) {
        int f8 = 0;                         /* F8, нажатая во время загрузки, — меню восстановления */
        set_color(DARKGRAY, BLACK);
        if (!splash_active()) kprintf("  (F8 - start menu: safe mode, recovery, restore a backup)");
        for (int i = 0; i < 100 && !f8; i++) {          /* секунду ждём F8 */
            while (key_ready()) if (getkey() == KEY_F8) f8 = 1;
            if (!f8) sleep_ms(10);
        }
        if (f8) splash_stop();              /* меню запуска — в тексте */
        if (!splash_active()) kprintf("\r                                                            \r");
        set_color(LIGHTGRAY, BLACK);
        if (kernel_check == 2) { splash_stop(); safe_mode = kguard_menu(); }   /* (4.5) ядро на диске изменено */
        else if (fs_setting_get(SET_DIRTY) == 1 || f8) safe_mode = boot_menu(f8 && fs_setting_get(SET_DIRTY) != 1);
        fs_setting_set(SET_DIRTY, 1);       /* "работаю"; reboot и shutdown снимут отметку */
    }
    if (safe_mode) {
        vga_safe = 1;
        set_color(YELLOW, BLACK);
        kprintf("  SAFE MODE: no network, no sound card, no background tasks, screen 320x200\n");
        set_color(LIGHTGRAY, BLACK);
    } else {
        usb_init();                             /* USB: клавиатура и мышь */
        if (usb_mouse_present() || usb_keyboard_present()) {
            char ul[64];
            ksprintf(ul, "USB:%s%s%s", xhci_info()[0] ? " xHCI (USB 3.0)," : "", usb_keyboard_present() ? " keyboard" : "", usb_mouse_present() ? " mouse" : "");
            ok(ul);
        }
        mouse_boot();                           /* мышь или тачпад: проверить сейчас, а не когда откроется стол */
        {
            char ml[64];
            ksprintf(ml, "Mouse: %s", mouse_name());
            if (mouse_present() || usb_mouse_present()) ok(ml); else fail(ml);
        }
        acpi_init();                            /* кнопка питания */
        usb_rescan();                           /* (4.7) тачпад I2C: его адрес — в таблицах ACPI */
        kbd_op(KBD_PANEL, 1, 0);                /* (4.7) экран ноутбука: измерить и подогнать картинку точка в точку */
        if (gma_present()) gma_display_boot();  /* (4.3) монитор VGA вставлен — картинка и на нём */
        if (sound_init()) ok(sound_hda() ? "Sound: Intel HD Audio (16 bit stereo, 48 kHz)" : "Sound: Sound Blaster 16 (DMA channel 1, IRQ 5)");
        else ok("Sound: PC speaker");

        if (net_init()) {
            u8 mac[6]; u32 ip, gw, mask, dns;
            char ipstr[16], line[70];
            net_info(mac, &ip, &gw, &mask, &dns);
            ip_to_str(ip, ipstr);
            ksprintf(line, "Network: %s, address %s (DHCP)", net_card_name(), ipstr);
            ok(line);
        } else fail("Network: no card or no answer from DHCP");
    }

    int splashed = splash_active();
    if (splashed) { splash_step("Ready"); sleep_ms(300); splash_done(); }
    else {
    kprintf("  Machine: %s\n", machine_name());
    kprintf("  Memory: %u MB, kernel: %u KB code and data + %u KB variables\n\n",
            1 + BOOT_MEM_KB / 1024, ((u32)__image_end - (u32)__text_start) / 1024,
            ((u32)__kernel_end - (u32)__bss_start) / 1024);
    sleep_ms(600);                          /* дать прочитать [ OK ] (секунду уже ждали F8) */
    }
    /* со второго включения — сразу рабочий стол (если в Settings не выбрана консоль) */
    int srv = !safe_mode && server_mode();   /* (3.5) Runix Server: людей рядом нет — без приветствия и стола, */
    if (srv) fs_setting_set(SET_WELCOME_OFF, 1);   /* службы — сразу, ещё до входа по паролю */
    if (fs_setting_get(SET_WELCOME_OFF) == 1 && !safe_mode && fs_ready() && !fs_setting_get(SET_BOOT_CONSOLE) && !srv)
        shell_autodesk = 1;
    int setup = 0;
    if (fs_setting_get(SET_WELCOME_OFF) != 1 && !safe_mode) {
        welcome_window();
        if (!ramdisk_active() && fs_ready() && !fs_setting_get(SET_BOOT_CONSOLE) && !srv) shell_autodesk = 1;   /* (4.7) только что установили — тоже сразу стол */
        setup = ramdisk_active();               /* (4.7) флешка или CD: после приветствия сразу установка (в ней есть и "попробовать") */
        fs_setting_set(SET_WELCOME_OFF, 1);     /* окно приветствия — только при первом запуске */
    }
    if (srv) { serial_start(); server_boot(); }
    if (shell_autodesk) login_graphics();   /* дальше — рабочий стол: и вход в графике */
    else login();
    if (setup) shell_autodesk = 2;
    if (!safe_mode) clock_start();      /* будильник — фоновая задача */
    if (!safe_mode) vbclip_start();     /* общий буфер обмена с Mac (VirtualBox) */

    set_color(LIGHTGREEN, BLACK);
    kprintf("Hello! This is Runix %s (C kernel).\n", RUNIX_VERSION);
    set_color(YELLOW, BLACK);
    if (srv) kprintf("Hint: type help to see all commands, server help for the server.\n");
    else kprintf("Hint: type help to see all commands, desk for the desktop.\n");
    if (safe_mode) kprintf("You are in SAFE MODE. To leave it: reboot\n");
    set_color(LIGHTGRAY, BLACK);

    shell_run();            /* обратно не возвращается */
}
