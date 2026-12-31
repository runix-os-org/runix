/* ============================================================
   shell.c — консоль (командная строка) ядра Runix на C.

   Читаем строку с клавиатуры (с правкой и историей команд:
   стрелки вверх/вниз), делим на команду и аргумент и ищем
   команду в таблице commands[].

   Чтобы добавить команду: напиши функцию void cmd_xxx(char *arg)
   и добавь строку в таблицу commands[] внизу.
   ============================================================ */
#include "runix.h"

#define LINE_MAX 250                 /* длинные команды: адреса видео, ссылки */
#define HISTORY  8

static char history[HISTORY][LINE_MAX + 1];
static int  history_count;
static u8   text_color = LIGHTGRAY;

/* ------------------------------------------------------------
   Чтение строки: буквы, Backspace, Enter,
   стрелки вверх/вниз — предыдущие команды
   ------------------------------------------------------------ */
static void erase_line(int len)
{
    while (len--) { putch('\b'); putch(' '); putch('\b'); }
}

static void read_line(char *line)
{
    int len = 0, hist = history_count;
    line[0] = 0;
    for (;;) {
        int k = getkey();
        if (k == '\n') {
            putch('\n');
            line[len] = 0;
            return;
        }
        if (k == 26 && desk_undo_ready) {   /* Ctrl+Z: назад в RuniDesk */
            desk_undo_ready = 0;
            desk_start_terminal = 1;
            memcpy(line, "desk", 5);
            putch('\n');
            return;
        }
        if (k == 22) {                      /* Ctrl+V: вставить из буфера обмена (первую строку) */
            const char *c = clip_text(0);
            for (; *c && *c != '\n' && len < LINE_MAX; c++)
                if (*c >= ' ' && *c < 127) { line[len++] = *c; line[len] = 0; putch(*c); }
            continue;
        }
        if (k == 3 && len) { clip_set(line, len); continue; }   /* Ctrl+C: набранное — в буфер */
        if (k == '\b') {
            if (len > 0) { len--; puts("\b \b"); }
        } else if (k == KEY_UP || k == KEY_DOWN) {
            int h = hist + (k == KEY_UP ? -1 : 1);
            if (h < 0 || h > history_count) continue;
            hist = h;
            erase_line(len);
            if (h == history_count) line[0] = 0;
            else memcpy(line, history[h % HISTORY], LINE_MAX + 1);
            len = strlen(line);
            puts(line);
        } else if (((k >= ' ' && k < 127) || letter_key(k)) && len < LINE_MAX) {
            line[len++] = (char)k;
            line[len] = 0;
            putch((char)k);
        }
    }
}

/* Простое чтение строки для программ (игры, пароли):
   до max букв; secret = 1 — показывать звёздочки */
/* secret: 0 — видно, 1 — звёздочки, 2 — звёздочки и цветной уровень надёжности (новый пароль) */
void shell_read_line(char *line, int max, int secret)
{
    if (prog_task_bg() && !(term_task() && prog_owner(task_current()) == term_task())) { line[0] = 0; return; }   /* (4.3) служба (ssh, веб-консоль): клавиатура консоли — не её */
    int len = 0, shown = 0;
    for (;;) {
        int k = getkey();
        if (k == '\n') break;
        int ch = 0;
        if (k == '\b') { if (len > 0) ch = -1; }
        else if (((k >= ' ' && k < 127) || letter_key(k)) && len < max) ch = 1;
        if (!ch) continue;
        for (; shown > 0; shown--) puts("\b \b");          /* стереть прошлую надпись уровня */
        if (ch < 0) { len--; puts("\b \b"); }
        else { line[len++] = (char)k; putch(secret ? '*' : (char)k); }
        if (secret == 2 && len) {
            line[len] = 0;
            static const char *nm[3] = { "weak", "medium", "strong" };
            static const u8 col[3] = { LIGHTRED, YELLOW, LIGHTGREEN };
            int s = pw_strength(line);
            char t[48];
            ksprintf(t, "  [%s]", Tt(nm[s]));
            set_color(col[s], BLACK);
            puts(t);
            shell_set_color(0);
            shown = 0;
            for (const char *q = t; *q; q++) if (((unsigned char)*q & 0xC0) != 0x80) shown++;   /* буквы, не байты */
        }
    }
    for (; shown > 0; shown--) puts("\b \b");
    line[len] = 0;
    putch('\n');
}

/* Цвет текста консоли (0 — обычный, выбранный командой color) */
void shell_set_color(u8 c) { set_color(c ? c : text_color, BLACK); }

static void remember(const char *line)
{
    if (!line[0]) return;
    memcpy(history[history_count % HISTORY], line, LINE_MAX + 1);
    history_count++;
}

/* ------------------------------------------------------------
   Команды
   ------------------------------------------------------------ */
static void cmd_help(char *arg);
void cmd_vmm(char *a);           /* vmmdev.c */
void cmd_hda(char *a);           /* hda.c */
void cmd_livesave(char *a);      /* cdrom.c */
void cmd_youtube(char *a);       /* wifi.c */
/* fbcon — консоль в кадровом буфере (проверка шага к UEFI): fbcon / fbcon off */
static void cmd_fbcon(char *a)
{
    if (putch_hook) { kprintf("fbcon works in the full-screen console (cnsl).\n"); return; }
    if (!strcmp(a, "off")) { vga_text(); fbcon_set(0, 0, 0); kprintf("Text mode (VGA).\n"); return; }
    fbcon_snapshot();
    vga_graphics(0);
    u32 *lfb = vga_lfb();
    if (!lfb) { vga_text(); kprintf("No linear framebuffer here.\n"); return; }
    fbcon_set(lfb, vga_cur_w(), vga_cur_h());
    kprintf("This console is drawn into the framebuffer (like on UEFI). fbcon off - back.\n");
}

static void cmd_about(char *arg)
{
    (void)arg;
    kprintf("Runix %s \"%s\" (%s) - kernel written in C.\n", T(RUNIX_VERSION), T(RUNIX_ELEMENT), RUNIX_BITS);
#ifdef DISTRO
    kprintf("Based on Runix " RUNIX_BASE ". Source code: github.com/runix-os-org/runix\n");
#else
    kprintf("%s\n", T("Each version is named after a chemical element: 4.6 = element 46, Palladium (Pd)."));
#endif
    kprintf("Released " RUNIX_DATE ". Author: " RUNIX_AUTHOR ".\n");
    kprintf("Own drivers for the screen, disks, network, sound,\n");
    kprintf("keyboard, timer and clock. No BIOS after boot.\n");
}

static void cmd_clear(char *arg) { (void)arg; screen_clear(); }

/* Вопрос "Вы уверены?": y — да, всё остальное — нет */
int shell_confirm(const char *question)
{
    set_color(YELLOW, BLACK);
    kprintf("%s Are you sure? (y/n) ", question);
    set_color(LIGHTGRAY, BLACK);
    for (;;) {
        int k = getkey();
        if (k == 'y' || k == 'Y') { kprintf("yes\n"); return 1; }
        if (k == 'n' || k == 'N' || k == KEY_ESC || k == '\n') { kprintf("no\n"); return 0; }
    }
}

static void cmd_echo(char *arg) { kprintf("%s\n", arg); }

static void cmd_color(char *arg)
{
    int ok, c = atoi(arg, &ok);
    if (!ok || c < 1 || c > 15) {
        kprintf("Usage: color N, where N is one of: ");
        for (int i = 1; i <= 15; i++) {
            set_color(i, BLACK);
            kprintf("%d ", i);
        }
        set_color(text_color, BLACK);
        putch('\n');
        return;
    }
    text_color = c;
    fs_setting_set(SET_COLOR, c);   /* запоминаем на диске */
    set_color(text_color, BLACK);
    kprintf("New text color.\n");
}

/* date — одной строкой, как в Unix (для скриптов: echo $(date)) */
static void cmd_date(char *arg)
{
    (void)arg;
    struct datetime t;
    rtc_read(&t);
    static const char *wd[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *mn[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int y = t.year, m = t.month;                       /* день недели (Сакамото) */
    static const int k[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    int w = (y + y / 4 - y / 100 + y / 400 + k[t.month - 1] + t.day) % 7;
    kprintf("%s %d %s %d %02d:%02d:%02d\n", wd[w], t.day, mn[(t.month + 11) % 12], t.year, t.hour, t.min, t.sec);
}
static void cmd_time(char *arg)
{
    (void)arg;
    struct datetime t;
    rtc_read(&t);
    kprintf("Time: %02d:%02d:%02d   Date: %02d.%02d.%d\n",
            t.hour, t.min, t.sec, t.day, t.month, t.year);
}

static void cmd_uptime(char *arg)
{
    (void)arg;
    u32 s = timer_ticks() / TIMER_HZ;
    kprintf("Uptime: %u h %u min %u s\n", s / 3600, s / 60 % 60, s % 60);
}

extern char __kernel_end[], __image_end[], __bss_start[]; /* метки из link.ld */

static void cmd_mem(char *arg)
{
    (void)arg;
    u32 kb = BOOT_MEM_KB;
    u32 end = (u32)__kernel_end;
    kprintf("Memory: %u MB", mem_total_mb());
    if (mem_total_mb() >= 10240) kprintf(" (%u GB)", (mem_total_mb() + 512) / 1024);
    kprintf(himem_total_mb ? ", of it %u MB above 4 GB\n" : "\n", himem_total_mb);
    (void)kb;
    kprintf("Kernel code and data: 0x10000 - 0x%x (%u bytes)\n", (u32)__image_end, (u32)__image_end - 0x10000);
    kprintf("Kernel variables:     0x%x - 0x%x\n", (u32)__bss_start, end);
    kprintf("Kernel stack: below 0x3FF000. Programs: 0x400000 - 0x800000\n");
}

/* Показать, сколько прерываний пришло от устройств */
static void cmd_ints(char *arg)
{
    (void)arg;
    kprintf("Interrupts since start:\n");
    kprintf("  IRQ 0 timer:    %u  (100 per second)\n", irq_count[0]);
    kprintf("  IRQ 1 keyboard: %u  (press and release = 2)\n", irq_count[1]);
    kprintf("Type ints again and see the numbers grow.\n");
}

static void cmd_calc(char *arg)
{
    char out[40];
    const char *err;
    if (!arg[0]) { kprintf("Usage: calc 2+3*(4-1)   calc sqrt(2)*pi   calc sin(30)\n"); return; }
    if (calc_eval(arg, out, &err)) {
        set_color(LIGHTGREEN, BLACK);
        kprintf("= %s\n", out);
    } else {
        set_color(LIGHTRED, BLACK);
        kprintf("Error: %s.\n", err);
    }
    set_color(text_color, BLACK);
}

/* Специально сделать ошибку, чтобы увидеть, как ядро
   ловит исключения процессора */
static void cmd_reboot(char *arg)
{
    if (strcmp(arg, "menu") == 0) {             /* reboot menu — с меню: безопасный режим, восстановление */
        kprintf("Rebooting into the start menu...\n");
        reboot_menu_keep();
    }
    kprintf("Rebooting...\n");
    lx_quit_wait();
    reboot();
}

static void cmd_shutdown(char *arg)
{
    (void)arg;
    kprintf("Shutting down...\n");
    lx_quit_wait();
    shutdown();
    sleep_ms(500);
    set_color(LIGHTRED, BLACK);
    kprintf("This computer can not be switched off by Runix.\n");
    set_color(text_color, BLACK);
}

/* ------------------------------------------------------------
   Файлы (fs.c)
   ------------------------------------------------------------ */
static char *file_buf = (char *)BIG(3);

int shell_status;                       /* 0 — команда прошла, 1 — была ошибка ($? в скриптах) */
static void error(const char *msg)
{
    shell_status = 1;
    set_color(LIGHTRED, BLACK);
    kprintf("%s\n", msg);
    set_color(text_color, BLACK);
}

/* Ошибка файловой системы: "что делали: почему" */
static void fs_fail(const char *what)
{
    shell_status = 1;
    set_color(LIGHTRED, BLACK);
    kprintf("%s: %s.\n", what, fs_error());
    set_color(text_color, BLACK);
}

static int need_disk(void)
{
    if (!fs_ready()) { error("Disk is not available."); return 0; }
    return 1;
}

static void cmd_ls(char *arg)
{
    static struct fs_item items[256];
    if (!need_disk()) return;
    int n = fs_list(arg[0] ? arg : ".", items, 256);
    if (n < 0) { fs_fail("ls"); return; }
    for (int i = 0; i < n; i++) {           /* сначала папки, потом файлы */
        if (!items[i].is_dir) continue;
        set_color(LIGHTBLUE, BLACK);
        kprintf("  %s/", items[i].name);
        if (users_count() > 1) {
            for (int k = strlen(items[i].name); k < 23; k++) putch(' ');
            set_color(DARKGRAY, BLACK);
            kprintf("              %s", user_name_of(items[i].owner & 0xFF));
        }
        kprintf("\n");
    }
    set_color(text_color, BLACK);
    for (int i = 0; i < n; i++) {
        if (items[i].is_dir) continue;
        kprintf("  %s", items[i].name);
        for (int k = strlen(items[i].name); k < 24; k++) putch(' ');
        kprintf("%6u bytes", items[i].size);
        if (users_count() > 1) kprintf("  %s", user_name_of(items[i].owner & 0xFF));
        if (items[i].owner & FS_WEB_BIT) { set_color(YELLOW, BLACK); kprintf("  (!) %s", T("from an http site")); set_color(text_color, BLACK); }   /* (4.3) морской ёж */
        kprintf("\n");
    }
    if (!n) kprintf("  (empty folder)\n");
}

/* clean: стереть имя пользователя и пароль (как будто Runix только что поставили) */
static void cmd_clean(char *arg)
{
    (void)arg;
    if (!need_disk()) return;
    if (!user_is_admin()) { error("Only the administrator can do this."); return; }
    kprintf("clean erases the user name and the password.\n"
            "Your files stay. Next time Runix will not ask for a login.\n");
    if (!shell_confirm("Erase the name and the password?")) { kprintf("Cancelled. Nothing was changed.\n"); return; }
    u8 *set = fs_setting_ptr(0);
    memset(set + SET_USER, 0, 16);
    set[SET_PASS_SET] = 0;
    set[SET_PASS_HASH] = set[SET_PASS_HASH + 1] = 0;
    fs_settings_save();
    users_refresh();
    shell_set_color(LIGHTGREEN);
    kprintf("Done: the name and the password are erased.\n");
    shell_set_color(0);
}

static void cmd_notify(char *arg)
{
    if (!arg[0]) { kprintf("Usage: notify TEXT   (the pop-up appears on RuniDesk; try it in the desktop Terminal)\n"); return; }
    if (!vga_is_graphics()) { kprintf("The pop-up works only on RuniDesk.\n"); return; }
    notify(arg);
}

static void cmd_cd(char *arg)
{
    if (!need_disk()) return;
    if (!fs_chdir(arg[0] ? arg : "/")) fs_fail("cd");
}

static void cmd_pwd(char *arg) { (void)arg; kprintf("%s\n", fs_cwd()); }

static void cmd_mkdir(char *arg)
{
    if (!need_disk()) return;
    if (!arg[0]) { kprintf("Usage: mkdir NAME\n"); return; }
    if (!fs_mkdir(arg)) fs_fail("mkdir");
}

static void cmd_cat(char *arg)
{
    if (!need_disk()) return;
    if (!arg[0]) { error("Please give a file name, for example: cat readme.txt"); return; }
    int n = fs_read_file(arg, file_buf, FILE_MAX);
    if (n < 0) { fs_fail("cat"); return; }
    /* Файл из другой системы (Mac, Windows, интернет) — русские буквы в UTF-8:
       по 2 байта (D0/D1 + ещё один). Если весь файл такой — переводим в наши коды */
    int utf8 = 0, bad = 0;
    for (int k = 0; k < n; k++) {
        u8 c = file_buf[k];
        if (c < 0x80) continue;
        if ((c == 0xD0 || c == 0xD1) && k + 1 < n && ((u8)file_buf[k + 1] & 0xC0) == 0x80) { utf8 = 1; k++; }
        else if (c >= 0xC2 && c <= 0xF4) { k++; while (k + 1 < n && ((u8)file_buf[k + 1] & 0xC0) == 0x80) k++; }   /* другие знаки UTF-8 */
        else bad = 1;
    }
    for (int k = 0; k < n; k++) {
        u8 c = file_buf[k];
        if (utf8 && !bad && c >= 0x80) {
            if ((c == 0xD0 || c == 0xD1) && k + 1 < n) { putch((char)cyr_from_utf8(c, (u8)file_buf[k + 1])); k++; continue; }
            while (k + 1 < n && ((u8)file_buf[k + 1] & 0xC0) == 0x80) k++;          /* остальное UTF-8 — знаком вопроса */
            putch('?');
            continue;
        }
        putch(file_buf[k]);
    }
    if (n > 0 && file_buf[n - 1] != '\n') putch('\n');
}

static void cmd_edit(char *arg)
{
    if (!need_disk()) return;
    if (!arg[0]) { error("Please give a file name, for example: edit notes.txt"); return; }
    u32 size;
    if (fs_stat(arg, &size) == 2) { error("This is a folder."); return; }
    int g = vga_is_graphics();      /* из окна Terminal: на время — текст */
    if (g) desk_leave_graphics();
    edit_file(arg);
    if (g) desk_return_graphics();
}

static void cmd_rm(char *arg)
{
    if (!need_disk()) return;
    if (!arg[0]) { kprintf("Usage: rm NAME (to the trash)   rm -f NAME (delete forever)\n"); return; }
    if (arg[0] == '-' && arg[1] == 'f' && arg[2] == ' ') {      /* мимо корзины */
        arg += 3;
        while (*arg == ' ') arg++;
        if (!admin_confirm(arg)) return;
        if (fs_remove(arg)) kprintf("Deleted %s forever.\n", arg);
        else fs_fail("rm");
        return;
    }
    if (!admin_confirm(arg)) return;
    int r = trash_put(arg);
    if (r == 1) kprintf("Moved %s to the trash. (trash - see it, trash restore - bring back)\n", arg);
    else if (r == 2) kprintf("Deleted %s forever.\n", arg);
    else fs_fail("rm");
}

static void cmd_mv(char *arg)
{
    char *to = arg;                 /* "mv old new": делим на два имени */
    while (*to && *to != ' ') to++;
    if (*to) *to++ = 0;
    while (*to == ' ') to++;
    if (!arg[0] || !to[0]) { kprintf("Usage: mv OLD NEW   or   mv FILE FOLDER\n"); return; }
    if (!need_disk()) return;
    if (!admin_confirm(arg) || !admin_confirm(to)) return;
    if (!fs_rename(arg, to)) fs_fail("mv");
}

static void cmd_df(char *arg)
{
    (void)arg;
    if (!need_disk()) return;
    u32 total = fs_total_bytes() / 1024, freek = fs_free_bytes() / 1024;
    kprintf("RunixFS3 on the %s: %u KB, used %u KB, free %u KB (%u%% used).\n",
            fs_on_hard_disk() ? "hard disk" : "floppy", total, total - freek, freek,
            (total - freek) * 100 / total);
    kprintf("Names up to 47 letters. The editor opens files up to %d KB; programs can write bigger ones.\n", FILE_MAX / 1024);
}

static void cmd_desk(char *arg)
{
    (void)arg;
    if (vcs_mode()) { kprintf("Runix VCS is a console system: no desktop. Menu: vcs\n"); return; }
    if (server_mode() && strcmp(arg, "force")) { kprintf("Runix Server has no desktop (it saves memory). Status: server   (desk force - open it anyway)\n"); return; }
    desk_run();
}
static void cmd_vcs(char *arg) { (void)arg; vcs_menu(); }

/* Полноэкранная программа: из окна Terminal — на время текст */
static void full_screen(void (*game)(void))
{
    int g = vga_is_graphics();
    if (g) desk_leave_graphics();
    game();
    if (g) {
        kprintf("Press any key to return to RuniDesk...");
        getkey();
        screen_clear();
        desk_return_graphics();
    }
}
static void cmd_snake(char *a)  { (void)a; full_screen(game_snake); }
static void cmd_web(char *a)    { web_set_url(a); full_screen(web_browser); }
static void cmd_blocks(char *a) { (void)a; full_screen(game_blocks); }
static void cmd_paddle(char *a) { (void)a; full_screen(game_paddle); }
static void cmd_xo(char *a)     { (void)a; full_screen(game_xo); }
static void cmd_piano(char *a)  { (void)a; full_screen(game_piano); }
static void cmd_guess(char *a)  { (void)a; game_guess(); }

static void cmd_beep(char *a)  { (void)a; sound_note(880, 220); }
static void cmd_music(char *a)
{
    (void)a;
    kprintf("Ode to Joy (L. van Beethoven). Press any key to stop.\n");
    sound_music();
}
static void cmd_sound(char *arg)
{
    if (strcmp(arg, "on") == 0) fs_setting_set(SET_SOUND_OFF, 0);
    else if (strcmp(arg, "off") == 0) fs_setting_set(SET_SOUND_OFF, 1);
    else kprintf("Usage: sound on | sound off\n");
    kprintf("Sound is %s (%s).\n", fs_setting_get(SET_SOUND_OFF) ? "off" : "on",
            sound_card() ? "Sound Blaster 16" : "PC speaker");
}

/* Календарь текущего месяца */
static void cmd_cal(char *arg)
{
    (void)arg;
    static const char *months[12] = { "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December" };
    static const int mdays[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    static const int t[12] = { 0,3,2,5,0,3,5,1,4,6,2,4 };
    struct datetime now;
    rtc_read(&now);
    int y = now.year, m = now.month;
    int days = mdays[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
    int yy = m < 3 ? y - 1 : y;
    int col = ((yy + yy / 4 - yy / 100 + yy / 400 + t[m - 1] + 1) % 7 + 6) % 7; /* 0 = Пн */
    shell_set_color(YELLOW);
    kprintf("     %s %d\n", months[m - 1], y);
    shell_set_color(0);
    kprintf("Mo Tu We Th Fr Sa Su\n");
    for (int i = 0; i < col; i++) kprintf("   ");
    for (int d = 1; d <= days; d++) {
        if (d == now.day) set_color(BLACK, LIGHTGRAY);
        else shell_set_color(col >= 5 ? LIGHTRED : 0);
        kprintf("%2d", d);
        shell_set_color(0);
        kprintf(" ");
        if (++col == 7) { col = 0; kprintf("\n"); }
    }
    if (col) kprintf("\n");
}

static void cmd_cnsl(char *arg)
{
    (void)arg;
    if (vga_is_graphics()) { kprintf("Going to the console...\n"); desk_exit(); }
    else kprintf("You are already in the console. Type desk for RuniDesk.\n");
}

/* ------------------------------------------------------------
   Сеть
   ------------------------------------------------------------ */
static void cmd_net(char *arg)
{
    (void)arg;
    if (!net_up()) {
        kprintf("Starting the network (DHCP)...\n");
        if (!net_init()) { if (bcm_diag[0]) kprintf("%s\n", bcm_diag); lan_info(); error("No network: no card or no DHCP answer."); return; }
    }
    u8 mac[6]; u32 ip, gw, mask, dns;
    char a[16], b[16], c[16], d[16];
    net_info(mac, &ip, &gw, &mask, &dns);
    ip_to_str(ip, a); ip_to_str(mask, b); ip_to_str(gw, c); ip_to_str(dns, d);
    kprintf("Card:    %s, MAC %02x:%02x:%02x:%02x:%02x:%02x\n", net_card_name(),
            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    kprintf("Address: %s  mask %s\n", a, b);
    kprintf("Gateway: %s  DNS %s\n", c, d);
    lan_info();
    if (bcm_diag[0]) { char t[200]; bcm_stats(t, sizeof(t)); kprintf("%s\n", t); }
}

static void cmd_ping(char *arg)
{
    if (!arg[0]) { kprintf("Usage: ping 10.0.2.2  or  ping example.com\n"); return; }
    if (!net_up() && !net_init()) { error("No network."); return; }
    u32 ip = str_to_ip(arg);
    if (!ip) {                          /* это имя — спрашиваем DNS */
        ip = dns_lookup(arg);
        if (!ip) { error("Can not find this name (DNS)."); return; }
    }
    char s[16];
    ip_to_str(ip, s);
    kprintf("PING %s (%s)\n", arg, s);
    int got = 0;
    for (int i = 1; i <= 4; i++) {
        int ms = net_ping(ip, i);
        if (ms >= 0) { kprintf("Reply from %s: seq=%d time=%d ms\n", s, i, ms); got++; }
        else kprintf("Request timed out (seq=%d).\n", i);
        if (key_ready() && getkey() == KEY_ESC) break;
        sleep_ms(500);
    }
    kprintf("%d of 4 replies received.\n", got);
}

/* ------------------------------------------------------------
   Задачи (многозадачность)
   ------------------------------------------------------------ */
static void cmd_ps(char *arg) { (void)arg; task_list(); }

static void cmd_kill(char *arg)
{
    int ok, id = atoi(arg, &ok);
    if (!ok) { kprintf("Usage: kill ID   (see ps)\n"); return; }
    if (task_kill(id)) kprintf("Task %d stopped.\n", id);
    else error("No such task (task 0 is the kernel itself).");
}

static void cmd_bg(char *arg)
{
    int id = -1;
    if (strcmp(arg, "clock") == 0) id = task_start_clock();
    else if (strcmp(arg, "music") == 0) id = task_start_music();
    else if (strcmp(arg, "counter") == 0) id = task_start_counter();
    else { kprintf("Usage: bg clock | bg music | bg counter\n"); return; }
    if (id < 0) error("Too many tasks.");
    else kprintf("Started task %d in the background. Type ps to see it.\n", id);
}

static void cmd_count(char *arg)
{
    (void)arg;
    kprintf("The counter task counted to %u.\n", task_counter());
}

/* ------------------------------------------------------------
   Программы с диска
   ------------------------------------------------------------ */
/* Программе нужно окно? (метка RUNIX_WINDOW_APP из prog/app.h внутри файла) */
/* где программа: /bin, потом /data/bin, /usb/bin, /mac/bin (большие программы из Store не влезают на дискету);
   полный путь (/mac/doom) — как есть. 1 — нашли (путь в path) */
/* (4.6) Chrome и Brave: ставит ruinst install chrome (ext2/chrome.c) — на раздел Data или на флешку */
static int browser_at(const char *name, char *out)
{
#ifdef __x86_64__
    static const char *const at[] = { "/data", "/usb" };
    char p[48]; u32 z;
    for (int i = 0; i < 2; i++) { ksprintf(p, "%s/%s/%s", at[i], name, name); if (fs_stat(p, &z) == 1 && z > 100000000) { if (out) memcpy(out, p, strlen(p) + 1); return 1; } }
#else
    (void)name; (void)out;
#endif
    return 0;
}
int chrome_path(char *out) { return browser_at("chrome", out); }
int brave_path(char *out) { return browser_at("brave", out); }
int browser_path(char *out) { return (!parental_blocked("chrome") && chrome_path(out)) || (!parental_blocked("brave") && brave_path(out)); }
int chrome_fit(void)                            /* 64 бита и достаточно памяти (её измеряем при включении) */
{
#ifdef __x86_64__
    return (1024 + BOOT_MEM_KB) / 1024 >= CHROME_MB && !retro_mode() && !kids_mode();
#else
    return 0;
#endif
}
int find_program(const char *name, char *path)
{
    u32 size;
    if (!strcmp(name, "chrome") && chrome_path(path)) return 1;
    if (!strcmp(name, "brave") && brave_path(path)) return 1;
    if (name[0] == '/') { ksprintf(path, "%s", name); return fs_stat(path, &size) == 1; }
    static const char *dirs[] = { "/bin", "/data/bin", "/usb/bin", "/mac/bin", 0 };
    for (int i = 0; dirs[i]; i++) {
        ksprintf(path, "%s/%s", dirs[i], name); if (fs_stat(path, &size) == 1) return 1;
        ksprintf(path, "%s/%s.rux", dirs[i], name); if (fs_stat(path, &size) == 1) return 1;   /* (4.5) chess -> chess.rux */
    }
    ksprintf(path, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", name);    /* игра.rux в текущей папке */
    { int l = strlen(name); if (l > 4 && (!strcmp(name + l - 4, ".rux") || exe_name(name)) && fs_stat(path, &size) == 1) return 1; }
    ksprintf(path, "/bin/%s", name);
    return 0;
}

static int needs_window(const char *path)
{
    char *b = (char *)(BIG(13) + 0x10000);          /* (3.3) 40 КБ черновика — в большой памяти */
    enum { BSZ = 40000 };
    static const char tag[] = "@@RUNIX-WINDOW-APP@@";
    u32 size = 0;
    char rp[FS_PATH_MAX + 4];
    path = rux_path(path, rp);
    if (rux_head(path, (u8 *)b)) return b[6] & 1;   /* (4.5) .rux: "нужно окно" записано в заголовке */
    fs_stat(path, &size);
    for (u32 off = 0; off < size && off < 0x800000; off += BSZ - 32) {   /* кусками (большие программы — сотни КБ) */
        int n = fs_read_at(path, off, b, BSZ);
        if (n <= 0) break;
        for (int i = 0; i + (int)sizeof(tag) - 1 <= n; i++)
            if (b[i] == '@' && !memcmp(b + i, tag, sizeof(tag) - 1)) return 1;
    }
    return 0;
}

static void run_program(const char *path, const char *args)
{
    if (!rux_warn(path)) { kprintf("Not started.\n"); return; }   /* (4.5) неизвестный автор — человек отказался */
    if (putch_hook && needs_window(path)) {          /* Terminal на рабочем столе + графическая игра — сразу в окне */
        int r = pwin_start(path, args);
        if (r == -7) kprintf("Not started.\n");
        else if (r == -6) error("Too many program windows.");
        else if (r == -4) error("No free memory for one more program.");
        else if (r < 0) error("Too many tasks.");
        else kprintf("Opened in a window.\n");
        return;
    }
    int code = prog_run(path, args);
    screen_ansi_done();                                /* экранная программа (kilo) — убрать её картинку */
    if (code == -2) error("Program not found.");
    else if (code == -3) error("This file is not a Runix program.");
    else if (code == -4) error("No free memory for one more program (see ps, kill).");
    else if (code == -5) kprintf("^C - stopped.\n");
    else if (code > 0 && !prog_in_spawn()) kprintf("(program finished with code %d)\n", code);
    shell_status = code == -2 ? 127 : code == -5 ? 130 : code < 0 ? 126 : code;   /* $? и system() */
    shell_set_color(0);
}

/* open ФАЙЛ — открыть в своей программе (как двойной щелчок в Files) */
/* video ФАЙЛ / video АДРЕС — открыть ролик MP4 в окне "Видео" (адрес — по сети, кусками) */
static void cmd_video(char *arg)
{
    if (!putch_hook) { error("video works in RuniDesk (Terminal window)."); return; }
    while (*arg == ' ') arg++;
    if (!arg[0]) { kprintf("Usage: video FILE.mp4   or   video https://.../film.mp4\n"); return; }
    if (!memcmp(arg, "http://", 7) || !memcmp(arg, "https://", 8)) { video_open_url(arg); return; }
    char path[FS_PATH_MAX];
    if (arg[0] == '/') ksprintf(path, "%s", arg);
    else ksprintf(path, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", arg);
    video_open(path);
}
static void cmd_vedit(char *arg)                     /* (4.1) Видеоредактор */
{
    if (!putch_hook) { error("vedit works in RuniDesk (Terminal window)."); return; }
    while (*arg == ' ') arg++;
    char path[FS_PATH_MAX];
    if (!arg[0]) { desk_open(APP_VEDIT); return; }
    if (arg[0] == '/') ksprintf(path, "%s", arg);
    else ksprintf(path, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", arg);
    vedit_open(path);
}
static void cmd_open(char *arg)
{
    if (!strcmp(arg, "runi") || !strcmp(arg, "Runi")) { runi_open(); return; }   /* (3.3) чат с Руни */
    if (!putch_hook) { error("open works in RuniDesk (Terminal window)."); return; }
    if (!arg[0]) { kprintf("Usage: open FILE   (opens it like a double click in Files)\n       open https://...  (the browser)   open youtube\n"); return; }
    if (!memcmp(arg, "http://", 7) || !memcmp(arg, "https://", 8)) {          /* (4.1) адрес — в окно браузера */
        char u[300]; ksprintf(u, "!%.290s", arg); web_set_url(u); desk_open(APP_BROWSER); return;
    }
    if (!strcmp(arg, "peertube") || !strcmp(arg, "youtube")) { desk_open(APP_TUBE); return; }
    char path[FS_PATH_MAX], dir[FS_PATH_MAX];
    if (arg[0] == '/') ksprintf(path, "%s", arg);
    else ksprintf(path, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", arg);
    u32 sz;
    if (fs_stat(path, &sz) != 1) { error("File not found."); return; }
    const char *b = path;
    for (const char *p = path; *p; p++) if (*p == '/') b = p + 1;
    int dl = b - path - 1;
    if (dl <= 0) ksprintf(dir, "/"); else { memcpy(dir, path, dl); dir[dl] = 0; }
    files_open_path(dir, b);
}

/* cpu2 ПРОГРАММА [АРГУМЕНТЫ] — на втором процессоре
   cpu2 ПРОГРАММА &   — там же, в фоне;  cpu2 win ПРОГРАММА — в окне */
extern int prog_cpu2, prog_cpu2_next;
static void cmd_win(char *arg);
static void cmd_cpu2(char *arg)
{
    if (!memcmp(arg, "win ", 4)) {                  /* в окне RuniDesk */
        smp_init();
        prog_cpu2_next = 1;
        cmd_win(arg + 4);
        prog_cpu2_next = 0;
        return;
    }
    char *args = arg;
    while (*args && *args != ' ') args++;
    if (*args) *args++ = 0;
    if (!arg[0]) { kprintf("Usage: cpu2 NAME [ARGS]   cpu2 NAME &   cpu2 win NAME\n(runs a program from /bin on the second processor; up to 4 at once)\n"); return; }
    smp_init();
    if (cpu_count() < 2) kprintf("Only one processor - running as usual.\n");
    char path[FS_PATH_MAX];
    ksprintf(path, "/bin/%s", arg);
    prog_cpu2 = 1;
    run_program(path, args);
    prog_cpu2 = 0;
}

/* win ПРОГРАММА [АРГУМЕНТЫ] — в отдельном окне RuniDesk */
static void cmd_win(char *arg)
{
    if (!putch_hook) { error("win works in RuniDesk: open Terminal there and type win NAME."); return; }
    char *args = arg;
    while (*args && *args != ' ') args++;
    if (*args) *args++ = 0;
    if (!arg[0]) { kprintf("Usage: win NAME [ARGS]  (a program from /bin)\n"); return; }
    char path[FS_PATH_MAX];
    u32 size;
    (void)size;
    if (!find_program(arg, path)) { error("Program not found."); return; }
    int r = pwin_start(path, args);
    if (r == -7) kprintf("Not started.\n");
    else if (r == -6) error("Too many program windows (3 max).");
    else if (r == -4) error("No free memory for one more program.");
    else if (r < 0) error("Too many tasks.");
}

static void cmd_run(char *arg)
{
    if (!arg[0]) { kprintf("Usage: run PATH [ARGS], or just type a program name from /bin\n"); return; }
    char *args = arg;
    while (*args && *args != ' ') args++;
    if (*args) *args++ = 0;
    run_program(arg, args);
}

struct command {
    const char *name;
    void (*func)(char *arg);
    const char *help;
};

static void cmd_translate(char *arg)                /* (4.1) переводчик (модуль ext2, словарь /sys/dict.rxz) */
{
    static char b[2400];
    if (!arg || !arg[0]) { kprintf("%s\n", Tt("Usage: translate TEXT  (Russian -> English or English -> Russian)")); return; }
    ksprintf(b, "%s", arg);
    int r = x2(88, sizeof b, b, 0);
    if (r < 0) return;
    if (!r) { kprintf("%s\n", Tt("No dictionary. Install it: Store -> Dictionary (dict), or the command: ruinst install dict")); return; }
    kprintf("%s\n", b);
}
static const struct command commands[] = {
    { "help",     cmd_help,     "this list" },
    { "vcs",      cmd_vcs,      "Runix VCS: the joystick menu (Atari VCS)" },
    { "runi",     cmd_runi,     "Runi, the assistant: runi open paint | runi (chat)" },
    { "translate", cmd_translate, "Russian <-> English without internet: translate привет мир" },
    { "about",    cmd_about,    "about this kernel" },
    { "vmm",      cmd_vmm,      "VirtualBox: what screen size the window wants" },
    { "hda",      cmd_hda,      "Intel HD Audio sound card: test" },
    { "livesave", cmd_livesave, "Runix on a flash drive: save changes to it now" },
    { "fbcon",    cmd_fbcon,    "console in the framebuffer (a step to UEFI): fbcon | fbcon off" },
    { "radio",    cmd_radio,    "internet radio: radio | radio 1 | radio stop" },
    { "youtube",  cmd_youtube,  "open YouTube on the Mac: youtube WORDS | youtube LINK" },
    { "clear",    cmd_clear,    "clear the screen" },
    { "backup",   cmd_backup,   "save all files and settings to /backups" },
    { "restore",  cmd_restore,  "get files back from a backup: restore NAME" },
    { "read",     cmd_read,     "read a big text in the Reader window (search: Ctrl+F)" },
    { "res",      cmd_res,      "desktop screen size: res auto | res 1280x720" },
    { "pdf",      cmd_pdf,      "the text of a PDF file: pdf FILE.pdf" },
    { "update",   cmd_update,   "update Runix: update | update check | update back" },
    { "wav",      cmd_wav,      "play a WAV sound file: wav FILE.wav" },
    { "voice",    cmd_voice,    "voice commands: voice learn, then voice (or F6 on the desktop)" },
    { "log",      cmd_log,      "system log: log | log save | log clear" },
    { "usbdisk",  cmd_usbdisk,  "USB flash drive: usbdisk | ls DIR | get FILE | put FILE" },
    { "lsusb",    cmd_lsusb,    "USB controllers and devices (OHCI)" },
    { "smp",      cmd_smp,      "processors: smp | smp test (speed test)" },
    { "open",     cmd_open,     "open a file in its program: open picture.png" },
    { "vedit",    cmd_vedit,    "video editor: cut, join, titles, effects: vedit film.mp4" },
    { "video",    cmd_video,    "play an MP4 video: video film.mp4 or video https://.../film.mp4" },
    { "battery",  cmd_battery,  "battery charge (in VirtualBox: the battery of your Mac)" },
    { "acpi",     cmd_acpi,     "ACPI: battery, EC; acpi call \\_SB.BAT0._BST - run a method" },
    { "swap",     cmd_swap,     "swap partition: programs moved to disk when memory is full" },
    { "cpu2",     cmd_cpu2,     "run a program on the second processor: cpu2 primes" },
    { "logo",     cmd_logo,     "Runix logo and system info" },
    { "lang",     cmd_lang,     "desktop language: lang ru|uk|de|fr|es|en" },
    { "notify",   cmd_notify,   "show a pop-up on the desktop: notify TEXT" },
    { "clean",    cmd_clean,    "erase the user name and password (asks first)" },
    { "echo",     cmd_echo,     "print text" },
    { "sh",       cmd_sh,       "run a script: sh FILE (variables, if, while, for)" },
    { "color",    cmd_color,    "text color (1..15)" },
    { "time",     cmd_time,     "time and date" },
    { "date",     cmd_date,     "date and time in one line (for scripts)" },
    { "uptime",   cmd_uptime,   "how long Runix is running" },
    { "mem",      cmd_mem,      "memory size" },
    { "homelock", cmd_homelock, "encrypt your home folder with your password: homelock on | off" },
    { "set",      cmd_set,      "set graphics to proc | videocard: who draws the screen (asks the password)" },
    { "volume",   cmd_volume,   "sound volume: volume 0..100 | up | down | mute (laptop keys Vol+/Vol-/Mute work too)" },
    { "touchpad", cmd_touchpad, "laptop touchpad: touchpad on (edge scrolling, tap to click) | off" },
    { "hwtest",   cmd_hwtest,   "laptop test: Fn keys, lid, charger, touchpad, sound -> files on the flash drive" },
    { "hwinfo",   cmd_hwinfo,   "hardware report: what Runix has drivers for (hwinfo save)" },
    { "ints",     cmd_ints,     "count interrupts" },
    { "calc",     cmd_calc,     "calculator: calc 2+3*4" },
    { "ls",       cmd_ls,       "list files and folders" },
    { "cd",       cmd_cd,       "go to a folder: cd docs, cd .., cd /" },
    { "pwd",      cmd_pwd,      "show the current folder" },
    { "mkdir",    cmd_mkdir,    "create a folder" },
    { "cat",      cmd_cat,      "show a file: cat NAME" },
    { "edit",     cmd_edit,     "edit (or create) a file: edit NAME" },
    { "rm",       cmd_rm,       "delete (to the trash); rm -f - forever" },
    { "trash",    cmd_trash,    "the trash: trash | trash restore NAME | trash empty" },
    { "cp",       cmd_cp,       "copy a file: cp FROM TO" },
    { "mv",       cmd_mv,       "rename or move: mv OLD NEW" },
    { "pack",     cmd_pack,     "make an archive: pack NAME.pak FILES..." },
    { "unpack",   cmd_unpack,   "extract an archive: unpack NAME.pak" },
    { "zip",      cmd_zip,      "make a .zip archive: zip NAME.zip FILES_OR_FOLDERS..." },
    { "unzip",    cmd_unzip,    "extract a .zip archive: unzip NAME.zip [FOLDER], unzip -l NAME.zip" },
    { "copy",     cmd_copy,     "to the clipboard: copy TEXT, or ls | copy" },
    { "paste",    cmd_paste,    "print the clipboard (also Ctrl+V)" },
    { "df",       cmd_df,       "disk usage" },
    { "desk",     cmd_desk,     "RuniDesk, the graphical desktop" },
    { "cal",      cmd_cal,      "calendar of this month" },
    { "beep",     cmd_beep,     "make a sound" },
    { "music",    cmd_music,    "play a melody (any key stops)" },
    { "sound",    cmd_sound,    "sound on | sound off" },
    { "guess",    cmd_guess,    "game: guess the number" },
    { "snake",    cmd_snake,    "game: snake" },
    { "blocks",   cmd_blocks,   "game: falling blocks" },
    { "paddle",   cmd_paddle,   "game: paddle and ball" },
    { "xo",       cmd_xo,       "game: noughts and crosses" },
    { "piano",    cmd_piano,    "play the piano" },
    { "passwd",   cmd_passwd,   "change the password" },
    { "passwd2",  cmd_passwd2,  "second password (optional): add, change or remove it" },
    { "parent",   cmd_parent,   "parental control: parent kid time 60 | hours 8-21 | block doom" },
    { "install",  cmd_install,  "install Runix (from a flash drive or CD)" },
    { "win",      cmd_win,      "in RuniDesk: run a program in its own window" },
    { "run",      cmd_run,      "run a program: run /bin/hello" },
    { "ruinst",   cmd_ruinst,   "package manager: ruinst update|install NAME" },
    { "whoami",   cmd_whoami,   "who am I" },
    { "users",    cmd_users,    "list users" },
    { "useradd",  cmd_useradd,  "add a user: useradd NAME (administrator)" },
    { "print",    cmd_print,    "print on a network printer: print setup ADDRESS | print FILE | print pdf FILE OUT.pdf" },
    { "selftest", cmd_selftest, "check the hardware: selftest | selftest save (report to the flash drive)" },
    { "wpatest",  cmd_wpatest,  "check Wi-Fi WPA2 security (examples from the standard)" },
    { "git",      cmd_git,      "get a repository: git clone https://github.com/NAME/REPO | git pull" },
    { "powerbutton", cmd_powerbutton, "what the power button does: powerbutton sleep | powerbutton off" },
    { "sleep",    power_sleep_cmd, "sleep: screen off until a key, the mouse or the power button" },
    { "brightness", cmd_brightness, "screen brightness: brightness 20..100" },
    { "display",  cmd_display,  "second monitor (VGA, HDMI): display both | monitor | laptop" },
    { "gma",      cmd_gma,      "Intel graphics (GMA, HD, UHD, Iris): info" },
    { "guest",    cmd_guest,    "guest login without a password: guest on / guest off" },
    { "userdel",  cmd_userdel,  "remove a user: userdel NAME" },
    { "su",       cmd_su,       "work as another user: su NAME" },
    { "chown",    cmd_chown,    "give a file to a user: chown NAME PATH" },
    { "chmod",    cmd_chmod,    "who may read/write: chmod 750 PATH" },
    { "chgrp",    cmd_chgrp,    "group of a folder: chgrp GROUP PATH" },
    { "groupadd", cmd_groupadd, "new group: groupadd NAME" },
    { "groupdel", cmd_groupdel, "remove a group" },
    { "usermod",  cmd_usermod,  "usermod -aG GROUP USER" },
    { "gpasswd",  cmd_gpasswd,  "gpasswd -a|-d USER GROUP" },
    { "groups",   cmd_groups,   "groups of a user" },
    { "id",       cmd_id,       "user and groups" },
    { "sudo",     cmd_sudo,     "run as administrator (sudo group)" },
    { "ipconf",   cmd_ipconf,   "network address: static or DHCP" },
    { "ping6",    cmd_ping6,    "ping over IPv6" },
    { "proxy",    cmd_proxy,    "reverse proxy: proxy add NAME PORT" },
    { "timedatectl", cmd_timedatectl, "time, zone, NTP sync" },
    { "raid",     cmd_raid,     "RAID-1 mirror of two disks: raid | raid on | raid check | raid off" },
    { "https",    cmd_https,    "HTTPS certificate: https | https use KEY CRT | https self" },
    { "totp",     cmd_totp,     "codes from the phone (Google Authenticator): totp on|off" },
    { "logout",   cmd_logout,   "log out and log in as someone else" },
    { "ps",       cmd_ps,       "list running tasks" },
    { "bg",       cmd_bg,       "background task: bg clock|music|counter" },
    { "kill",     cmd_kill,     "stop a task: kill ID" },
    { "firewall", cmd_firewall, "who may connect to which port: firewall allow 8100 192.168.1.0/24" },
    { "count",    cmd_count,    "show what the counter task counted" },
    { "net",      cmd_net,      "network address (DHCP)" },
    { "bt",       bt_cmd,       "Bluetooth: bt scan, bt pair N - gamepads, keyboards, mice" },
    { "wifi",     cmd_wifi,     "Wi-Fi: wifi scan, wifi connect NAME PASSWORD, wifi off (wifi sim - test)" },
    { "sysmon",   cmd_sysmon,   "system monitor: CPU, memory, storage" },
    { "memtest",  cmd_memtest,  "test the memory" },
    { "fsck",     cmd_fsck,     "check the file system: fsck | fsck repair" },
    { "diskinfo", cmd_diskinfo, "disks and partitions" },
    { "clock",    cmd_clock,    "date and time; clock sync - exact time from the internet" },
    { "alarm",    cmd_alarm,    "alarm clock: alarm 7:30 | alarm off | alarm stop" },
    { "lock",     cmd_lock,     "lock the screen (asks your password)" },
    { "saver",    cmd_saver,    "screen saver now: saver, saver matrix, saver saturn" },
    { "tlscheck", cmd_tlscheck, "HTTPS certificate check: tlscheck on | off" },
    { "httpd",    cmd_httpd,    "web server: httpd start | httpd stop" },
    { "server",   cmd_server,   "Runix Server: status, services, backups, store mirror (server help)" },
    { "get",      cmd_get,      "download a file: get ADDRESS [FILE]" },
    { "web",      cmd_web,      "text web browser: web example.com" },
    { "ping",     cmd_ping,     "ping a computer: ping example.com" },
    { "temp",     cmd_temp,     "processor temperature: temp | temp watch" },
    { "fan",      cmd_fan,      "who controls the fan: fan | fan bios | fan acpi" },
    { "runidesk", cmd_desk,     "the same as desk" },
    { "cnsl",     cmd_cnsl,     "from RuniDesk Terminal to the console" },
    { "reboot",   cmd_reboot,   "restart" },
    { "shutdown", cmd_shutdown, "switch off" },
    { 0, 0, 0 }
};

static void cmd_help(char *arg)
{
    (void)arg;
    kprintf("%s\n", Tt("Commands (arrows up/down - previous commands):"));
    int page = vga_is_graphics() ? 13 : 22;     /* окно Terminal ниже экрана */
    for (int i = 0; commands[i].name; i++) {
        if (i && i % page == 0 && !putch_capture) {  /* страница кончилась — ждём (в канале не ждём) */
            set_color(DARKGRAY, BLACK);
            kprintf("%s", Tt("-- more (any key) --"));
            getkey();
            kprintf("\r                    \r");
        }
        set_color(YELLOW, BLACK);
        kprintf("  %s", commands[i].name);
        set_color(text_color, BLACK);
        for (int n = strlen(commands[i].name); n < 10; n++) putch(' ');
        kprintf("- %s\n", Tt(commands[i].help));
    }
}

/* ------------------------------------------------------------
   Главный цикл консоли
   ------------------------------------------------------------ */
int shell_autodesk;                         /* kernel.c: сразу открыть рабочий стол */
const char *shell_cmd_at(int i)                     /* (4.1) Руни: имена команд — подсказать при опечатке */
{
    return i >= 0 && i < (int)(sizeof(commands) / sizeof(commands[0])) ? commands[i].name : 0;
}
void shell_run(void)
{
    char line[LINE_MAX + 1];
    u8 saved = fs_setting_get(SET_COLOR);      /* цвет из настроек */
    if (saved >= 1 && saved <= 15) text_color = saved;
    {                                           /* ~/autorun.sh — скрипт при входе; вывод — в /tmp/autorun.log */
        const char *u = user_name();
        char p[64]; u32 sz;
        if (u[0]) ksprintf(p, "/home/%s/autorun.sh", u); else ksprintf(p, "/autorun.sh");
        if (fs_ready() && fs_stat(p, &sz) == 1) {
            static char out[4096];
            char cmd[80];
            ksprintf(cmd, "sh %s", p);
            int n = shell_capture(cmd, out, sizeof(out) - 1);
            fs_write_file("/tmp/autorun.log", out, n);
        }
    }
    {                                           /* (с 3.1) флешка "Runix Test": проверить сама и записать отчёт */
        u32 sz;
        if (fs_ready() && fs_stat("/selftest.on", &sz) == 1) {
            shell_autodesk = 0;
            set_color(YELLOW, BLACK);
            kprintf("Runix Test: checking this computer...\n\n");
            cmd_selftest("save");
            set_color(YELLOW, BLACK);
            kprintf("\nThe report is on the flash drive (selftest.txt). Type desk for the desktop.\n");
            shell_set_color(0);
        }
    }
    bt_boot();                                          /* (3.3) Bluetooth: сопряжённые джойстики и клавиатуры подключатся сами */
    if (vcs_mode()) { shell_autodesk = 0; vcs_menu(); }   /* (3.3) флешка Runix VCS: сразу меню для джойстика */
    if (server_mode()) { shell_autodesk = 0; server_boot(); }   /* (3.5) Runix Server: службы, без рабочего стола */
    if (shell_autodesk) {
        int setup = shell_autodesk == 2;
        shell_autodesk = 0;
        if (setup) { char a[] = "first"; cmd_install(a); }   /* (4.7) первый запуск с флешки или CD: установка, потом стол */
        desk_run();
    }
    for (;;) {
        const char *user = user_name();
        if (fs_ready() && user[0]) {            /* "имя@runix:/папка> " */
            set_color(LIGHTGREEN, BLACK);
            kprintf("%s@", user);
        }
        if (safe_mode) { set_color(LIGHTRED, BLACK); puts("[safe] "); }
        set_color(YELLOW, BLACK);
        puts(DISTRO_HOST);
        if (fs_ready()) { set_color(LIGHTBLUE, BLACK); kprintf(":%s", fs_cwd()); }
        set_color(YELLOW, BLACK);
        puts("> ");
        set_color(text_color, BLACK);
        read_line(line);
        remember(line);
        shell_exec(line);
    }
}

/* ------------------------------------------------------------
   Каналы:  cat readme.txt | grep folder | wc
   Команды выполняются по очереди слева направо. Всё, что
   печатает одна, собирается в буфер (а не на экран), и этот
   буфер — вход ("stdin") для следующей: программа читает его
   системным вызовом read_stdin.
   Запись в файл:  ls > list.txt  (>> — дописать в конец)
   ------------------------------------------------------------ */
static char *pipe_bufs[2] = { (char *)BIG(4), (char *)BIG(5) };
static char *cap_buf;
static int cap_len, cap_max = FILE_MAX;
static const char *in_buf;
static int in_len, in_pos, in_active;

static void capture_char(char c) { if (cap_len < cap_max) cap_buf[cap_len++] = c; }

int shell_stdin_read(char *buf, int max)
{
    if (!in_active) return -1;
    int n = in_len - in_pos;
    if (n > max) n = max;
    memcpy(buf, in_buf + in_pos, n);
    in_pos += n;
    return n;
}

static void exec_one(char *line);

static char *trim(char *s)
{
    while (*s == ' ') s++;
    int l = strlen(s);
    while (l && s[l - 1] == ' ') s[--l] = 0;
    return s;
}

/* Вывод команды — в строку (для $(команда) в скриптах) */
static char *sc_out; static int sc_len, sc_max;
static void sc_char(char c) { if (sc_len < sc_max) sc_out[sc_len++] = c; }
int shell_capture(char *cmd, char *out, int max)
{
    void (*old)(char) = putch_capture;              /* $(...) бывает вложенным: всё старое — сохранить */
    int old_task = capture_task;
    char *o_out = sc_out; int o_len = sc_len, o_max = sc_max;
    sc_out = out; sc_len = 0; sc_max = max;
    capture_task = task_current();
    putch_capture = sc_char;
    shell_exec(cmd);                                /* (через скрипты: функции, ;, if) */
    int n = sc_len;
    out[n] = 0;
    putch_capture = old; capture_task = old_task;
    sc_out = o_out; sc_len = o_len; sc_max = o_max;
    return n;
}

/* Выполнить одну строку. Ей пользуется и окно Terminal (term.c).
   Переменные, ;, if/while/for — через скрипты (script.c) */
void shell_exec(char *line)
{
    if (script_wants(line)) { script_line(line); return; }
    shell_exec_raw(line);
}
static void unmark(char *s) { for (; *s; s++) if (*s == 1) *s = '|'; else if (*s == 2) *s = '>'; else if (*s == 4) *s = '&'; else if (*s == 6) *s = '<'; }
void shell_exec_raw(char *line)
{
    void (*outer)(char) = putch_capture;            /* уже собираем вывод (для $(...))? */
    int outer_task = capture_task;
    /* (4.3) вложенный > (программа, чей вывод уже идёт в файл, сама зовёт "cmd > файл"):
       внутренним буферам — свободное место после уже собранного, а собранное потом не трогаем */
    char *outer_buf = cap_buf; int outer_len = cap_len, outer_max = cap_max;
    char *pipe_buf[2] = { pipe_bufs[0], pipe_bufs[1] };
    int lim = FILE_MAX;
    if (outer == capture_char && outer_buf) {
        lim = (outer_max - outer_len) / 2;
        pipe_buf[0] = outer_buf + outer_len; pipe_buf[1] = pipe_buf[0] + lim;
    }
    char *stages[8];
    int n = 0;
    stages[n++] = line;
    for (char *p = line; *p; p++)
        if (*p == '|' && n < 8) { *p = 0; stages[n++] = p + 1; }

    /* > файл — в последней команде */
    char *out_file = 0;
    int append = 0;
    for (char *p = stages[n - 1]; *p; p++)
        if (*p == '>') {
            *p = 0;
            if (p[1] == '>') { append = 1; p++; }
            out_file = trim(p + 1);
            break;
        }
    char *in_file = 0;                              /* prog < файл — вход из файла */
    for (char *p = stages[0]; *p; p++)
        if (*p == '<') { *p = 0; in_file = trim(p + 1); break; }
    for (int i = 0; i < n; i++) unmark(stages[i]);
    if (out_file) unmark(out_file);
    if (in_file) unmark(in_file);
    if (n == 1 && !out_file && !in_file) { exec_one(line); return; }
    int in_first = -1;
    if (in_file) {
        if (!in_file[0]) { error("From which file? Example: wc < notes.txt"); return; }
        in_first = fs_read_file(in_file, pipe_buf[1], lim);
        if (in_first < 0) { fs_fail(in_file); return; }
    }
    for (int i = 0; i < n; i++)
        if (!trim(stages[i])[0]) { error("Empty command in the pipe."); return; }
    if (out_file && !out_file[0]) { error("Where to write? Example: ls > list.txt"); return; }

    int cur = 0;
    for (int i = 0; i < n; i++) {
        int last = i == n - 1;
        if (i > 0) { in_buf = pipe_buf[cur ^ 1]; in_active = 1; in_pos = 0; }
        else if (in_first >= 0) { in_buf = pipe_buf[1]; in_len = in_first; in_active = 1; in_pos = 0; }
        if (!last || out_file) {                    /* печать — в буфер */
            cap_buf = pipe_buf[cur];
            cap_len = 0; cap_max = lim;
            capture_task = task_current();
            putch_capture = capture_char;
        }
        else if (outer) { putch_capture = outer; capture_task = outer_task; }
        exec_one(trim(stages[i]));
        putch_capture = outer;
        capture_task = outer_task;
        in_active = 0;
        if (!last) { in_len = cap_len; cur ^= 1; }
    }
    if (out_file) {
        char *data = pipe_buf[cur];
        int len = cap_len;
        if (append) {                               /* >> — старое + новое */
            static char *old = (char *)BIG(6);
            int ol = fs_read_file(out_file, old, FILE_MAX);
            if (ol > 0) {
                if (ol + len > FILE_MAX) len = FILE_MAX - ol;
                memmove(old + ol, data, len);
                data = old; len += ol;
            }
        }
        if (!fs_write_file(out_file, data, len)) fs_fail(out_file);
    }
    cap_buf = outer_buf; cap_len = outer_len; cap_max = outer_max;
}

static void exec_one(char *line)
{
    /* "rain &" — запустить в фоне и сразу вернуться к консоли */
    int background = 0;
    {
        int l = strlen(line);
        while (l && line[l - 1] == ' ') line[--l] = 0;
        if (l && line[l - 1] == '&') {
            background = 1;
            line[--l] = 0;
            while (l && line[l - 1] == ' ') line[--l] = 0;
        }
    }
    {
        /* делим на команду и аргумент: "echo hi" -> "echo", "hi" */
        char *arg = line;
        while (*arg && *arg != ' ') arg++;
        if (*arg) *arg++ = 0;
        while (*arg == ' ') arg++;
        for (char *p = line; *p; p++) if (*p == 5) *p = ' ';   /* пробелы из кавычек скрипта */
#ifdef __x86_64__
        {   /* программе Linux нужны слова как были в кавычках: копия с метками (BIG(13)+0x18000, linux.c) */
            char *q = (char *)BIG(13) + 0x18000;
            int k = strlen(arg); if (k > 255) k = 255;
            memcpy(q, arg, k); q[k] = 0;
        }
#endif
        for (char *p = arg; *p; p++) if (*p == 5) *p = ' ';
        if (!line[0]) return;
        if (background && !strcmp(line, "cpu2")) {      /* cpu2 ПРОГРАММА & — на втором процессоре, в фоне */
            char *a2 = arg;
            while (*a2 && *a2 != ' ') a2++;
            if (*a2) *a2++ = 0;
            char path[FS_PATH_MAX];
            ksprintf(path, "/bin/%s", arg);
            smp_init();
            prog_cpu2_next = 1;
            int id = prog_start(path, a2, -1);
            prog_cpu2_next = 0;
            if (id >= 0) kprintf("[%d] %s runs on the second processor in the background. ps - list, kill %d - stop.\n", id, arg, id);
            else error(id == -2 ? "Program not found." : "Can not start it (see ps, kill).");
            return;
        }

        if (parental_tick()) { parental_time_up(); cmd_logout(""); return; }   /* (3.3) родители: время вышло */
        {
            char a1[48]; int k = 0;
            while (arg[k] && arg[k] != ' ' && k < 47) { a1[k] = arg[k]; k++; } a1[k] = 0;
            int launcher = !strcmp(line, "win") || !strcmp(line, "run") || !strcmp(line, "cpu2") || !strcmp(line, "open");
            if (parental_blocked(line) || (launcher && a1[0] && parental_blocked(a1))) {
                error(Tt("Your parents have blocked this program."));
                return;
            }
        }
        int found = 0;
        for (int i = 0; commands[i].name && !background; i++) {
            if (strcmp(line, commands[i].name) == 0) {
                commands[i].func(arg);
                found = 1;
                break;
            }
        }
        if (!found) {                       /* может, это программа из /bin? */
            char path[FS_PATH_MAX];
            if (strlen(line) < 60 && fs_ready() && find_program(line, path)) {
                if (!background) run_program(path, arg);
                else {
                    int id = prog_start(path, arg, -1);
                    if (id >= 0) kprintf("[%d] %s runs in the background. ps - list, kill %d - stop.\n", id, line, id);
                    else if (id == -4) error("No free memory for one more program (see ps, kill).");
                    else error("Too many tasks.");
                }
            }
            else if (background) error("Only programs from /bin can run in the background (with &).");
            else if (strlen(line) > 3 && !strcmp(line + strlen(line) - 3, ".sh") && fs_ready()) {   /* hello.sh — скрипт */
                u32 sz;
                if (fs_stat(line, &sz) == 1) script_run_file(line, arg);
                else { shell_status = 127; kprintf("%s\n", Tt("Unknown command. Type help.")); }
            }
            else {
                char whole[200];                    /* "открой пейнт" — это к Руни */
                ksprintf(whole, "%s%s%s", line, arg[0] ? " " : "", arg);
                if (strlen(whole) < 190 && runi_try(whole)) return;
                shell_status = 127; kprintf("%s\n", Tt("Unknown command. Type help."));
            }
        }
    }
}

/* Долгая ли строка: программа из /bin (не игра для окна) или скрипт.
   Такие Terminal выполняет в своей задаче — рабочий стол не ждёт. */
int shell_is_long(const char *line)
{
    while (*line == ' ') line++;
    if (!*line) return 0;
    char w[64]; int n = 0;
    while (line[n] && line[n] != ' ' && n < 63) { w[n] = line[n]; n++; }
    w[n] = 0;
    int l = strlen(line);
    while (l && line[l - 1] == ' ') l--;
    if (l && line[l - 1] == '&') return 0;              /* фон — как раньше */
    if (!strcmp(w, "sh") || (n > 3 && !strcmp(w + n - 3, ".sh"))) return 1;
    if (script_wants(line)) return 1;
    if (!strcmp(line, "ruinst install chrome") || !strcmp(line, "ruinst remove chrome") || !strcmp(line, "ruinst install brave") || !strcmp(line, "ruinst remove brave")) return 1;   /* (4.6) несколько минут */
    if (!strcmp(w, "hwtest")) return 1;                  /* (4.4) долгая (минута с лишним) — в своей задаче, стол не замирает */
    for (int i = 0; commands[i].name; i++) if (!strcmp(w, commands[i].name)) return 0;   /* встроенная команда */
    char path[FS_PATH_MAX];
    if (fs_ready() && find_program(w, path) && !needs_window(path)) return 1;
    return 0;
}

