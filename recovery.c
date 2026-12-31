/* ============================================================
   recovery.c — меню после аварийной перезагрузки.

   Как Runix узнаёт об аварии: при запуске он ставит в секторе
   настроек отметку "работаю", а при правильном выключении
   (reboot, shutdown) — снимает её. Если при запуске отметка уже
   стоит, значит, в прошлый раз систему не выключили как надо:
   пропало питание, нажали Reset или ядро "упало".

   Тогда показываем меню:
     Normal mode   обычный запуск
     Safe mode     безопасный режим: без сети, звуковой карты и
                   фоновых задач, экран — простой 320x200.
                   Если что-то из этого ломает систему, так
                   можно загрузиться и починить.
     Recovery      восстановление: проверить и починить диск,
                   сбросить настройки, проверить память.
   ============================================================ */
#include "runix.h"

int safe_mode;

static void put(int x, int y, const char *s, u8 a) { for (; *s && x < 80; s++) screen_put(x++, y, *s, a); }

static void fill(u8 a)
{
    for (int y = 0; y < 25; y++) for (int x = 0; x < 80; x++) screen_put(x, y, ' ', a);
}

/* Сбросить настройки вида (имя пользователя и пароль остаются) */
static void reset_settings(void)
{
    u8 *s = fs_setting_ptr(0);
    for (int i = SET_COLOR; i <= SET_ALARM_M; i++) s[i] = 0;
    s[SET_COLOR] = LIGHTGRAY;
    fs_settings_save();
}

static void wait_key(void)
{
    set_color(YELLOW, BLACK);
    kprintf("\nPress any key to go back to the recovery menu.");
    set_color(LIGHTGRAY, BLACK);
    getkey();
}

/* Меню восстановления. Ответ: 0 — запускаться обычно, 1 — в безопасном режиме */
static int recovery_menu(void)
{
    for (;;) {
        const u8 bg = WHITE | (BLUE << 4), hi = YELLOW | (BLUE << 4);
        screen_cursor_visible(0);
        fill(bg);
        put(2, 1, "RUNIX RECOVERY", hi);
        put(2, 3, "Choose what to do (press a number):", bg);
        put(4, 5,  "1  Check and repair the file system", bg);
        put(4, 6,  "2  Test the memory", bg);
        put(4, 7,  "3  Reset settings (theme, wallpaper, screen saver, alarm...)", bg);
        put(4, 8,  "   Your user name, password and files are NOT touched.", LIGHTGRAY | (BLUE << 4));
        put(4, 10, "4  Start Runix in safe mode", bg);
        put(4, 11, "5  Start Runix normally", bg);
        put(4, 12, "6  Reboot", bg);
        put(4, 14, "7  Restore files and settings from the newest backup", bg);
        put(4, 15, "   (made with the backup command or Settings > System > Backup now)", LIGHTGRAY | (BLUE << 4));
        put(4, 17, "8  Go back to the previous version of Runix (after an update)", bg);
        put(2, 23, "Tip: press F8 while Runix starts to open this menu at any time.", LIGHTGRAY | (BLUE << 4));
        int k = getkey();
        screen_cursor_visible(1);
        if (k >= '1' && k <= '3') {
            set_color(LIGHTGRAY, BLACK);
            screen_clear();
            if (k == '1') { char a[] = "repair"; cmd_fsck(a); }
            if (k == '2') { char a[] = ""; cmd_memtest(a); }
            if (k == '3') {
                reset_settings();
                set_color(LIGHTGREEN, BLACK);
                kprintf("Settings are back to defaults.\n");
            }
            wait_key();
        }
        if (k == '4') return 1;
        if (k == '5') return 0;
        if (k == '6') reboot_menu_keep();
        if (k == '8') { kbd_op(KBD_UPD, 3, 0); put(4, 18, "   There is no previous version on this disk.", YELLOW | (BLUE << 4)); sleep_ms(2000); }   /* (4.7) получилось — уже перезагрузились */
        if (k == '7') {                                  /* последняя резервная копия */
            set_color(LIGHTGRAY, BLACK);
            screen_clear();
            static struct fs_item it[32];
            int n = fs_list("/backups", it, 32), best = -1;
            for (int i = 0; i < n; i++)                  /* имена ГГГГ-ММ-ДД_ЧЧММ.pak: самое "большое" — новее */
                if (!it[i].is_dir && (best < 0 || strcmp(it[i].name, it[best].name) > 0)) best = i;
            if (best < 0) kprintf("There are no backups yet (folder /backups is empty).\n");
            else { char a[40]; ksprintf(a, "%s", it[best].name); cmd_restore(a); }
            wait_key();
        }
    }
}

/* Меню после аварии. Ответ: 0 — обычный режим, 1 — безопасный */
int boot_menu(int asked)
{
    static const char *names[3] = { "  Normal mode  ", "  Safe mode    ", "  Recovery     " };
    static const char *hints[3] = {
        "start as usual",
        "no network, no sound card, simple 320x200 screen",
        "repair the disk, test memory, restore a backup" };
    const u8 bg = WHITE | (RED << 4), dim = LIGHTGRAY | (RED << 4);
    int sel = 0, counting = 1;
    u32 end = timer_ticks() + (server_mode() ? 5 : 20) * TIMER_HZ;   /* (3.5) сервер: людей рядом нет — поднять быстрее */
    while (key_ready()) getkey();
    screen_cursor_visible(0);
    fill(bg);
    if (asked) {
        put(4, 2, "Runix start menu (F8)", YELLOW | (RED << 4));
        put(4, 4, "How do you want to start?", bg);
    } else {
        put(4, 2, "Runix was not shut down correctly", YELLOW | (RED << 4));
        put(4, 4, "Last time the power was cut, Reset was pressed, or the system crashed.", bg);
        put(4, 5, "Your files are probably fine. How do you want to start?", bg);
    }
    put(4, 16, "Up / Down - choose,  Enter - start", dim);
    for (;;) {
        for (int i = 0; i < 3; i++) {
            put(8, 8 + i * 2, names[i], i == sel ? (BLACK | (LIGHTGRAY << 4)) : (WHITE | (BLUE << 4)));
            put(26, 8 + i * 2, hints[i], i == sel ? bg : dim);
        }
        char line[80];                              /* (3.3) было 60 — строка длиннее, ломала стек */
        if (counting) ksprintf(line, "Normal mode starts by itself in %2u s (any key stops the timer)", (end - timer_ticks()) / TIMER_HZ);
        else ksprintf(line, "                                                              ");
        put(4, 18, line, dim);
        if (!key_ready()) {
            if (counting && timer_ticks() >= end) { sel = 0; break; }
            sleep_ms(100);
            continue;
        }
        int k = getkey();
        counting = 0;
        if (k == KEY_UP) sel = (sel + 2) % 3;
        if (k == KEY_DOWN) sel = (sel + 1) % 3;
        if (k == '\n') break;
    }
    int safe = sel == 1;
    if (sel == 2) safe = recovery_menu();
    screen_cursor_visible(1);
    set_color(LIGHTGRAY, BLACK);
    screen_clear();
    return safe;
}

/* (4.5) ядро на диске не совпало с подписью автора (kguard.c): вместо обычного запуска — этот экран.
   1 — в безопасном режиме */
int kguard_menu(void)
{
    static const char *names[3] = { "  Normal mode        ", "  Restore the kernel ", "  Recovery           " };
    static const char *hints[3] = { "start as usual (not safe)", "put back the spare copy and restart", "repair the disk, restore a backup" };
    const u8 bg = WHITE | (RED << 4), dim = LIGHTGRAY | (RED << 4);
    int sel = 1;                                    /* сразу выбрано "восстановить": Enter не глядя не запустит испорченное ядро */
    for (;;) {
        while (key_ready()) getkey();
        screen_cursor_visible(0);
        fill(bg);
        put(4, 2, "Warning: your kernel may be corrupted or replaced!", YELLOW | (RED << 4));
        put(4, 4, "The kernel on the disk does not match the signature of the Runix author.", bg);
        put(4, 5, "A disk error, a virus or another system could have changed it.", bg);
        put(4, 16, "Up / Down - choose,  Enter - OK", dim);
        int k;
        do {
            for (int i = 0; i < 3; i++) {
                put(8, 8 + i * 2, names[i], i == sel ? (BLACK | (LIGHTGRAY << 4)) : (WHITE | (BLUE << 4)));
                put(31, 8 + i * 2, hints[i], i == sel ? bg : dim);
            }
            k = getkey();
            if (k == KEY_UP) sel = (sel + 2) % 3;
            if (k == KEY_DOWN) sel = (sel + 1) % 3;
        } while (k != '\n');
        if (sel == 1) {
            put(4, 18, "Restoring the kernel...", YELLOW | (RED << 4));
            if (kbd_op(KBD_KRESTORE, 0, 0)) { put(4, 19, "Done. Restarting...", bg); sleep_ms(2000); reboot(); }
            put(4, 19, "There is no good spare copy. Start from a Runix USB stick and", bg);
            put(4, 20, "type update, or install Runix again. Press a key.", bg);
            getkey();
            continue;
        }
        if (sel == 0) {
            put(4, 18, "Are you sure? A changed kernel can be dangerous.", YELLOW | (RED << 4));
            put(4, 19, "Y - start anyway, any other key - back", bg);
            k = getkey();
            if (k != 'y' && k != 'Y') continue;
            klog("kernel: started with a changed kernel (the user chose so)");
        }
        int safe = sel == 2 ? recovery_menu() : 0;
        screen_cursor_visible(1);
        set_color(LIGHTGRAY, BLACK);
        screen_clear();
        return safe;
    }
}
