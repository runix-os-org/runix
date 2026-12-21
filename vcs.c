/* vcs.c — Runix VCS: консольная система для приставки Atari VCS (с 3.3).

   Atari VCS (2021) внутри — обычный компьютер (AMD Ryzen, UEFI) и
   умеет грузиться с флешки. Флешка Runix VCS (./make_usb.sh vcs) —
   это 64-битный Runix без рабочего стола: сразу это меню на весь экран.
   Управление — джойстиком (pad.c делает из него стрелки, Enter, Esc)
   или клавиатурой:
       вверх / вниз — выбрать, кнопка (Enter) — запустить, B (Esc) — назад.
   Отметка системы — файл /vcs.on.                                       */
#include "runix.h"

int server_mode(void)                                  /* (3.5) Runix Server: отметка /server.on (server.c) */
{
    u32 sz;
    return fs_ready() && fs_stat("/server.on", &sz) == 1;
}

int kids_mode(void)  { u32 sz; return fs_ready() && fs_stat("/kids.on", &sz) == 1; }    /* (3.6) */
int retro_mode(void) { u32 sz; return fs_ready() && fs_stat("/retro.on", &sz) == 1; }   /* (3.6) */

int vcs_mode(void)
{
    u32 sz;
    return fs_ready() && fs_stat("/vcs.on", &sz) == 1;
}

static int ru;
#define S(r, e) (ru ? (r) : (e))
#define BG 0x10                 /* синий фон */

/* строка UTF-8 в клетки экрана (русские буквы — коды Runix, cyr.c) */
static int text_at(int x, int y, const char *utf8, u8 attr)
{
    char b[200];
    utf8_to_codes(utf8, b, sizeof b);
    int n = 0;
    for (const char *p = b; *p && x + n < 80; p++, n++) screen_put(x + n, y, *p, attr);
    return n;
}

static int text_len(const char *utf8)
{
    char b[200];
    utf8_to_codes(utf8, b, sizeof b);
    return strlen(b);
}

static void center(int y, const char *utf8, u8 attr) { text_at((80 - text_len(utf8)) / 2, y, utf8, attr); }

/* большие буквы 5x5 из клеток: R U N I X V C S */
static const char *big[] = {
    "RRRR  U   U N   N IIIII X   X     V   V  CCCC  SSSS",
    "R   R U   U NN  N   I    X X      V   V C     S    ",
    "RRRR  U   U N N N   I     X       V   V C      SSS ",
    "R  R  U   U N  NN   I    X X       V V  C         S",
    "R   R  UUU  N   N IIIII X   X       V    CCCC SSSS ",
};

static void backdrop(const char *title)
{
    for (int y = 0; y < 25; y++) for (int x = 0; x < 80; x++) screen_put(x, y, ' ', BG | 0x0F);
    for (int r = 0; r < 5; r++) {                       /* RUNIX — белым, VCS — жёлтым */
        int len = strlen(big[r]), x0 = (80 - len) / 2;
        for (int i = 0; i < len; i++)
            if (big[r][i] != ' ') screen_put(x0 + i, 1 + r, (char)0xDB, BG | (i < 30 ? 0x0F : 0x0E));
    }
    center(7, title, BG | 0x0B);
    for (int x = 2; x < 78; x++) { screen_put(x, 8, '=', BG | 0x09); screen_put(x, 22, '=', BG | 0x09);   /* (0xC4 у Runix — русская буква) */ }
    center(23, S("Джойстик: вверх/вниз - выбор   кнопка (A) - запуск   B - назад",
                 "Joystick: up/down - choose   button (A) - start   B - back"), BG | 0x07);
    char v[40];
    ksprintf(v, "Runix VCS %s", RUNIX_VERSION);
    text_at(2, 24, v, BG | 0x08);
    struct datetime t;
    rtc_read(&t);
    char c[16];
    ksprintf(c, "%02d:%02d", t.hour, t.min);
    text_at(73, 24, c, BG | 0x0E);
    screen_cursor(80, 25);                              /* курсор — за край */
}

/* меню: пункты (UTF-8); выбранный — номер, Esc — -1 */
static int menu(const char *title, const char **items, int n, int sel)
{
    for (;;) {
        backdrop(title);
        int w = 0;
        for (int i = 0; i < n; i++) if (text_len(items[i]) > w) w = text_len(items[i]);
        int x = (80 - w - 6) / 2, y0 = 10 + (12 - n) / 2;
        for (int i = 0; i < n; i++) {
            u8 a = i == sel ? 0xE0 : BG | 0x0F;         /* выбранный — чёрным по жёлтому */
            for (int k = 0; k < w + 6; k++) screen_put(x + k, y0 + i, ' ', a);
            if (i == sel) { screen_put(x + 1, y0 + i, (char)0x10, a); screen_put(x + w + 4, y0 + i, (char)0x11, a); }
            text_at(x + 3, y0 + i, items[i], a);
        }
        int k = getkey();
        if (k == KEY_UP) sel = (sel + n - 1) % n;
        else if (k == KEY_DOWN || k == '\t') sel = (sel + 1) % n;
        else if (k == '\n' || k == '\r' || k == ' ') { sound_fx(1000, 20); return sel; }
        else if (k == KEY_ESC || k == '\b') return -1;
    }
}

int vcs_choose(const char *title, const char **items, int n, int sel) { ru = lang_is_ru(); return menu(title, items, n, sel); }

/* выполнить команду на чёрном экране; потом — "нажмите кнопку" */
static void run(const char *cmd, int wait)
{
    char b[48];
    memcpy(b, cmd, strlen(cmd) + 1);
    set_color(LIGHTGRAY, BLACK);
    if (wait != 2) { screen_clear(); shell_exec(b); }  /* 2 - только подождать кнопку */
    if (wait) {
        set_color(YELLOW, BLACK);
        char m[80];
        utf8_to_codes(S("\nНажмите кнопку, чтобы вернуться в меню...", "\nPress a button to return to the menu..."), m, sizeof m);
        kprintf("%s", m);
        getkey();
    }
}

static int sure(const char *q)
{
    const char *yn[2] = { S("Нет", "No"), S("Да", "Yes") };
    return menu(q, yn, 2, 0) == 1;
}

/* (3.3) Магазин игр: игры из Магазина Runix, в которые можно играть джойстиком */
static const struct { const char *name, *ru, *en; } shop[] = {
    { "duo",      "Игры на двоих: гонки, танки, мотоциклы",  "Games for two: racing, tanks, light cycles" },
    { "chip8",    "Chip-8: приставка 70-х и 3 игры",         "Chip-8: a 1970s console and 3 games" },
    { "maze",     "Лабиринт",                                "Maze" },
    { "puzzle15", "Пятнашки",                                "Fifteen puzzle" },
    { "memory",   "Найди пары (память)",                     "Memory: find the pairs" },
    { "life",     "Игра \"Жизнь\"",                          "Game of Life" },
    { "aquarium", "Аквариум",                                "Aquarium" },
    { "rain",     "Дождь из букв",                           "Rain of letters" },
};
#define NSHOP (int)(sizeof shop / sizeof shop[0])
static int installed(const char *name) { char p[FS_PATH_MAX]; return fs_ready() && find_program(name, p); }   /* /bin, /mac/bin, /usb/bin... */
static int list_fresh;                                  /* список Магазина уже обновляли в этот раз */
static void get_game(const char *name)
{
    char c[48];
    set_color(LIGHTGRAY, BLACK);
    screen_clear();
    char m[80];
    utf8_to_codes(S("Скачиваю из Магазина Runix...\n", "Downloading from the Runix Store...\n"), m, sizeof m);
    kprintf("%s", m);
    if (!list_fresh) { memcpy(c, "ruinst update", 14); shell_exec(c); list_fresh = 1; }   /* свежий список: новые игры */
    ksprintf(c, "ruinst install %s", name);
    shell_exec(c);
}
static void game_shop(void)
{
    static int sel;
    static char lines[NSHOP + 1][96];
    for (;;) {
        const char *it[NSHOP + 1];
        for (int i = 0; i < NSHOP; i++) {
            ksprintf(lines[i], "%s  %s", installed(shop[i].name) ? S("[есть]   ", "[got]") : S("[скачать]", "[get]"), S(shop[i].ru, shop[i].en));
            it[i] = lines[i];
        }
        it[NSHOP] = S("Назад", "Back");
        int k = menu(S("Магазин игр (бесплатно)", "Game store (free)"), it, NSHOP + 1, sel);
        if (k < 0 || k == NSHOP) return;
        sel = k;
        char c[48];
        if (!installed(shop[k].name)) {
            get_game(shop[k].name);
            if (!installed(shop[k].name)) { run("", 2); continue; }      /* не вышло — сообщение уже на экране */
            sound_fx(1200, 60);
        }
        ksprintf(c, "%s", shop[k].name);
        run(c, 0);
    }
}

static void games(void)
{
    static int sel;
    for (;;) {
        const char *it[] = { S("Магазин игр: скачать новые", "Game store: get new games"), S("Игры на двоих", "Games for two"), S("Chip-8", "Chip-8"),
                             S("Змейка", "Snake"), S("Блоки", "Blocks"), S("Ракетка и мяч", "Paddle"), S("Крестики-нолики", "Noughts and crosses"),
                             S("Пианино", "Piano"), S("Угадай число (клавиатура)", "Guess the number (keyboard)"), S("Назад", "Back") };
        static const char *cmd[] = { 0, "duo", "chip8", "snake", "blocks", "paddle", "xo", "piano", "guess" };
        int k = menu(S("Игры", "Games"), it, 10, sel);
        if (k < 0 || k == 9) return;
        sel = k;
        if (k == 0) { game_shop(); continue; }
        if ((k == 1 || k == 2) && !installed(cmd[k])) {           /* ещё не скачана — через магазин */
            const char *yn[2] = { S("Нет", "No"), S("Да, скачать (бесплатно)", "Yes, download (free)") };
            if (menu(S("Эта игра ещё не скачана. Скачать из Магазина?", "This game is not downloaded yet. Get it from the Store?"), yn, 2, 1) != 1) continue;
            get_game(cmd[k]);
            if (!installed(cmd[k])) { run("", 2); continue; }
        }
        run(cmd[k], k == 8);
    }
}

/* (3.5) Предупреждение при включении: образ Runix VCS не проверен на настоящей приставке.
   Знак ⚠ — нарисован треугольником (такого значка в шрифте консоли нет). Ждём кнопку или 20 с */
static void vcs_warning(void)
{
    ru = lang_is_ru();
    backdrop(S("ВНИМАНИЕ", "WARNING"));
    static const char *tri[] = { "    /\\    ", "   /  \\   ", "  /  !  \\  ", " /   !   \\ ", "/________\\" };
    for (int r = 0; r < 5; r++) text_at(8, 10 + r, tri[r], BG | 0x0E);
    const u8 w = BG | 0x0F, y = BG | 0x0E;
    text_at(22, 10, S("Runix VCS - новый образ, он ПОЛНОСТЬЮ НЕ ПРОВЕРЕН", "Runix VCS is a new image and is COMPLETELY UNTESTED"), y);
    text_at(22, 11, S("на настоящей приставке Atari VCS.", "on a real Atari VCS console."), w);
    text_at(22, 13, S("В системе могут быть серьёзные ошибки и недостатки:", "The system may have serious bugs and shortcomings:"), w);
    text_at(22, 14, S("что-то может не работать, зависнуть или потерять файлы.", "things may not work, may freeze or lose files."), w);
    text_at(22, 16, S("Не храните на этой флешке важное.", "Do not keep anything important on this drive."), w);
    text_at(22, 18, S("Кнопка (A) или Enter - дальше", "Button (A) or Enter - continue"), BG | 0x0B);
    while (key_ready()) getkey();
    u32 end = timer_ticks() + 20 * TIMER_HZ;
    while (timer_ticks() < end && !key_ready()) sleep_ms(50);
    if (key_ready()) getkey();
}

void vcs_menu(void)
{
    static int sel, warned;
    if (!warned) { warned = 1; vcs_warning(); }
    for (;;) {
        ru = lang_is_ru();
        const char *it[] = { S("Игры", "Games"), S("Руни - помощник (клавиатура)", "Runi - assistant (keyboard)"), S("Музыка", "Music"),
                             S("Часы и дата", "Clock and date"), S("Bluetooth: джойстики, клавиатуры", "Bluetooth: gamepads, keyboards"),
                             S("Об этой приставке", "About this console"), S("Терминал", "Terminal"),
                             S("Перезагрузить", "Restart"), S("Выключить", "Switch off") };
        int k = menu(S("Консольная система для Atari VCS", "Console system for Atari VCS"), it, 9, sel);
        if (k < 0) continue;
        sel = k;
        switch (k) {
        case 0: games(); break;
        case 1: run("runi", 0); break;
        case 2: run("music", 0); break;
        case 3: run("time", 1); break;
        case 4: run("bt vcs", 1); break;
        case 5: {                                       /* о системе и память - на одном экране */
            char m[8] = "mem";
            run("about", 0);
            shell_exec(m);
            run("", 2);
            break;
        }
        case 6: {
            set_color(LIGHTGRAY, BLACK);
            screen_clear();
            char m[120];
            utf8_to_codes(S("Терминал Runix. Назад в меню - команда vcs\n", "Runix terminal. Back to the menu: vcs\n"), m, sizeof m);
            set_color(YELLOW, BLACK);
            kprintf("%s", m);
            set_color(LIGHTGRAY, BLACK);
            return;
        }
        case 7: if (sure(S("Перезагрузить приставку?", "Restart the console?"))) run("reboot", 0); break;
        case 8: if (sure(S("Выключить приставку?", "Switch off the console?"))) run("shutdown", 1); break;
        }
    }
}
