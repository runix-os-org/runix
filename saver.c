/* ============================================================
   saver.c — заставка (screen saver) для RuniDesk.

   Если мышь и клавиатуру не трогали несколько минут, стол
   показывает живую картинку. Любая клавиша или движение мыши —
   и заставка уходит. Заставки:
     Matrix  — падающие зелёные буквы (по умолчанию)
     Saturn  — Сатурн с кольцами и спутниками
   Выбрать — в окне Saver на столе или командой saver.

   А ещё через 15 минут (меняется в Settings) экран совсем
   выключается — как у настоящих компьютеров: видеокарта
   перестаёт выводить картинку (vga_display).
   ============================================================ */
#include "runix.h"

#define W SCREEN_W
#define H SCREEN_H
#define GREEN_RAMP 128          /* цвета 128..143: от тёмно- до ярко-зелёного */

static u32 seed = 1;
static int rnd(int n) { seed = seed * 1103515245 + 12345; return (seed >> 16) % n; }

/* Свои цвета для заставки (после неё стол вернёт свою палитру) */
static void set_ramp(void)
{
    for (int i = 0; i < 16; i++) gfx_set_color(GREEN_RAMP + i, i / 3, 8 + i * 55 / 15, i / 3);
}

static void present(void) { gfx_show(); }

/* Звёзды: одни и те же места, но мигают */
#define STARS 70
static short star_x[STARS], star_y[STARS];
static void stars_init(void) { for (int i = 0; i < STARS; i++) { star_x[i] = rnd(W); star_y[i] = rnd(H); } }
static void stars_draw(int t)
{
    for (int i = 0; i < STARS; i++) {
        int b = (i * 7 + t / 3) % 23;
        gfx_pixel(star_x[i], star_y[i], b < 3 ? WHITE : b < 12 ? LIGHTGRAY : DARKGRAY);
    }
}

/* ------------------------------------------------------------
   Матрица: 40 столбцов букв по 8 точек, у каждого — своя
   "капля" (яркая голова и гаснущий хвост) и своя скорость
   ------------------------------------------------------------ */
#define MCOLS (W / 8 > 80 ? 80 : W / 8) /* 40 или 80 столбцов (4.3: экран больше — не больше 80, иначе вылезали за массивы) */
#define MROWS (H / 8 > 60 ? 60 : H / 8) /* 25 или 60 строк */
#define MDX (W / MCOLS)                 /* шаг столбцов: 8, на большом экране — шире */
#define MDY (H / MROWS)
static char grid[60][80];
static int head[80], speed[80], tail[80];

static void matrix_init(void)
{
    for (int y = 0; y < MROWS; y++) for (int x = 0; x < MCOLS; x++) grid[y][x] = 33 + rnd(94);
    for (int x = 0; x < MCOLS; x++) { head[x] = -rnd(40); speed[x] = 1 + rnd(3); tail[x] = 6 + rnd(14); }
}

static void matrix_frame(int t)
{
    gfx_rect(0, 0, W, H, BLACK);
    for (int k = 0; k < 6; k++) grid[rnd(MROWS)][rnd(MCOLS)] = 33 + rnd(94);   /* буквы меняются */
    for (int x = 0; x < MCOLS; x++) {
        if (t % speed[x] == 0 && ++head[x] - tail[x] > MROWS) { head[x] = -rnd(20); speed[x] = 1 + rnd(3); tail[x] = 6 + rnd(14); }
        for (int k = 0; k <= tail[x]; k++) {
            int y = head[x] - k;
            if (y < 0 || y >= MROWS) continue;
            u8 c = k == 0 ? WHITE : GREEN_RAMP + 15 - k * 15 / (tail[x] + 1);
            gfx_char(x * MDX, y * MDY, grid[y][x], c);
        }
    }
}

/* ------------------------------------------------------------
   Сатурн: кольца (дальняя половина — за планетой, ближняя —
   перед ней) и спутники на наклонных орбитах. Спутник на
   дальней стороне орбиты прячется за планету.
   ------------------------------------------------------------ */
#define SC (W / 320)                    /* на большом экране всё вдвое крупнее */

static void ring_half(int cx, int cy, int front)
{
    int s = SC;
    for (int dy = front ? 0 : -15 * s; dy <= (front ? 15 * s : -1); dy++) {
        int outer = isqrt(70 * 70 * (225 * s * s - dy * dy) / 225);
        int inner = dy * dy <= 81 * s * s ? isqrt(44 * 44 * (81 * s * s - dy * dy) / 81) : -1;
        u8 c = (dy / s + 15) % 5 == 0 ? DARKGRAY : ((dy / s) & 1 ? LIGHTGRAY : BROWN);
        if (inner < 0) gfx_rect(cx - outer, cy + dy, 2 * outer + 1, 1, c);
        else {
            gfx_rect(cx - outer, cy + dy, outer - inner, 1, c);
            gfx_rect(cx + inner + 1, cy + dy, outer - inner, 1, c);
        }
    }
}

static const struct { const char *name; int a, speed, r; u8 c; } moons[] = {
    { "Mimas",     80, 26, 1, LIGHTGRAY }, { "Enceladus", 92, 20, 1, WHITE },
    { "Tethys",   105, 15, 2, LIGHTGRAY }, { "Dione",    118, 11, 2, LIGHTGRAY },
    { "Rhea",     132,  8, 2, WHITE },     { "Titan",    150,  4, 3, COLOR_ORANGE },
};
#define MOONS (int)(sizeof(moons) / sizeof(moons[0]))

static void moon_draw(int i, int t, int cx, int cy, int back)
{
    int a = t * moons[i].speed / 4 + i * 60;
    int behind = isin(a) < 0;                         /* верх орбиты — дальняя сторона */
    if (behind != back) return;
    int ma = moons[i].a * SC;
    int x = cx + ma * icos(a) / 256, y = cy + ma * 30 / 100 * isin(a) / 256;
    if (behind && (x - cx) * (x - cx) + (y - cy) * (y - cy) < 30 * SC * 30 * SC) return;   /* за планетой */
    gfx_disc(x, y, moons[i].r * SC, moons[i].c);
    if (moons[i].r >= 2) gfx_text(x + 4 + 2 * SC, y - 3, moons[i].name, DARKGRAY);
}

static void saturn_frame(int t)
{
    int cx = W / 2, cy = H / 2, R = 30 * SC;
    gfx_rect(0, 0, W, H, BLACK);
    stars_draw(t);
    for (int i = 0; i < MOONS; i++) moon_draw(i, t, cx, cy, 1);
    ring_half(cx, cy, 0);
    gfx_disc(cx, cy, R, COLOR_ORANGE);
    static const int bands[] = { -20, -19, -9, -8, 3, 4, 14, 15, 23 };
    for (int i = 0; i < 9; i++)
        for (int k = 0; k < SC; k++) {
            int by = bands[i] * SC + k, dx = isqrt(R * R - by * by);
            gfx_rect(cx - dx, cy + by, 2 * dx + 1, 1, BROWN);
        }
    for (int j = -R; j <= R; j++) {                   /* тень справа */
        int dx = isqrt(R * R - j * j);
        gfx_rect(cx + dx * 2 / 3, cy + j, dx - dx * 2 / 3 + 1, 1, BROWN);
    }
    ring_half(cx, cy, 1);
    for (int i = 0; i < MOONS; i++) moon_draw(i, t, cx, cy, 0);
    gfx_text(8, 8, "SATURN", YELLOW);
    gfx_text(8, 18, "and its moons", DARKGRAY);
}

/* ------------------------------------------------------------
   Настройки (сектор 100)
   ------------------------------------------------------------ */
int saver_kind(void)    { int k = fs_setting_get(SET_SAVER); return k <= SAVER_OFF ? k : SAVER_MATRIX; }
int saver_minutes(void) { int m = fs_setting_get(SET_SAVER_MIN); return m ? m : 2; }

/* Выключение экрана: 0 в настройках — 15 минут (по умолчанию), 255 — никогда */
int display_off_minutes(void)
{
    int m = fs_setting_get(SET_DISPLAY_OFF);
    return m == 255 ? 0 : m ? m : 15;
}

/* ------------------------------------------------------------
   Запуск: рисуем кадры, пока не нажмут клавишу или не двинут
   мышь (клавишу, которой "разбудили", съедаем). Когда наступит
   off_at (номер тика; 0 — никогда), экран выключается совсем,
   а включается от той же клавиши или мыши.
   kind = SAVER_OFF — заставки нет, только выключить экран.
   Ответ: 1 — экран выключался (тогда стол спросит пароль).
   ------------------------------------------------------------ */
int saver_run(int kind, u32 off_at)
{
    seed = timer_ticks() | 1;
    set_ramp();
    stars_init();
    matrix_init();
    int mx, my, mb, dark = 0;
    mouse_get(&mx, &my, &mb);
    for (int t = 0; ; t++) {
        if (!dark && (kind == SAVER_OFF || (off_at && timer_ticks() >= off_at))) {
            vga_display(0);                         /* экран — выключить */
            dark = 1;
        }
        if (!dark) {
            if (kind == SAVER_SATURN) saturn_frame(t);
            else matrix_frame(t);
            present();
        }
        sleep_ms(dark ? 100 : kind == SAVER_MATRIX ? 50 : 40);
        if (key_ready()) { getkey(); break; }
        int b;
        if (mouse_get(&mx, &my, &b) || b) break;
    }
    if (dark) vga_display(1);                       /* включить обратно */
    return dark;
}

/* ------------------------------------------------------------
   Команда saver: показать заставку прямо сейчас
   ------------------------------------------------------------ */
void cmd_saver(char *arg)
{
    int kind = saver_kind();
    if (kind == SAVER_OFF) kind = SAVER_MATRIX;
    if (strcmp(arg, "matrix") == 0) kind = SAVER_MATRIX;
    else if (strcmp(arg, "saturn") == 0) kind = SAVER_SATURN;
    else if (arg[0]) { kprintf("Usage: saver [matrix | saturn]\n"); return; }
    int text = !vga_is_graphics();
    if (text) vga_graphics(desk_theme());
    saver_run(kind, 0);
    if (text) vga_text();
    else { vga_palette(desk_theme()); desk_redraw(); }
}

/* ------------------------------------------------------------
   Окно Saver в RuniDesk: Matrix | Saturn | Off и время
   ------------------------------------------------------------ */
static const char *kinds[3] = { "Matrix", "Saturn", "Off" };
static const int minutes[5] = { 1, 2, 5, 10, 30 };

static void wbutton(int x, int y, int w, const char *s, u8 bg)
{
    gfx_button(x, y, w, 13, s, bg);
}

static int in(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }

void saver_draw(int x, int y, int w, int h)
{
    (void)w; (void)h;
    int k = saver_kind();
    for (int i = 0; i < 3; i++) wbutton(x + 4 + i * 76, y + 3, 72, kinds[i], i == k ? GREEN : BLUE);
    char s[40];
    gfx_text(x + 6, y + 24, "Start after", BLACK);
    wbutton(x + 104, y + 21, 14, "<", BLUE);
    ksprintf(s, "%d min", saver_minutes());
    gfx_text(x + 124, y + 24, s, BLUE);
    wbutton(x + 184, y + 21, 14, ">", BLUE);
    int d = display_off_minutes();
    if (!fs_setting_get(SET_DISPLAY_OFF)) ksprintf(s, "Display off: auto (15 min on battery)");
    else if (d) ksprintf(s, "Display off: after %d min", d);
    else ksprintf(s, "Display off: never");
    gfx_text(x + 6, y + 42, s, DARKGRAY);
    gfx_text(x + 6, y + 52, "(change it in Settings)", DARKGRAY);
    wbutton(x + 4, y + 68, 70, "Preview", RED);
    gfx_text(x + 82, y + 71, "any key stops", DARKGRAY);
}

void saver_click(int x, int y)
{
    for (int i = 0; i < 3; i++)
        if (in(x, y, 4 + i * 76, 3, 72, 13)) { fs_setting_set(SET_SAVER, i); }
    int m = 1;                                       /* где сейчас в списке минут */
    for (int i = 0; i < 5; i++) if (minutes[i] == saver_minutes()) m = i;
    if (in(x, y, 104, 21, 14, 13) && m > 0) fs_setting_set(SET_SAVER_MIN, minutes[m - 1]);
    if (in(x, y, 184, 21, 14, 13) && m < 4) fs_setting_set(SET_SAVER_MIN, minutes[m + 1]);
    if (in(x, y, 4, 68, 70, 13)) {                   /* показать прямо сейчас */
        int k = saver_kind();
        saver_run(k == SAVER_OFF ? SAVER_MATRIX : k, 0);
        vga_palette(desk_theme());
    }
    desk_redraw();
}

/* ------------------------------------------------------------
   Блокировка: после того как экран выключался, Runix спрашивает
   пароль (если он у пользователя есть). Пока пароль не введён,
   рабочий стол не виден. Команда lock блокирует сразу.
   ------------------------------------------------------------ */
void lock_screen(void)
{
    char pass[32];
    int n = 0, wrong = 0, stage2 = 0;
    while (key_ready()) getkey();
    for (;;) {
        desk_lock_background();                        /* фон — как выбрано в Settings > Display */
        gfx_offset((W - 320) / 2, (H - 200) / 2);      /* окно — посередине любого экрана */
        gfx_rect(60, 50, 200, 96, BLACK);
        gfx_rect(62, 52, 196, 92, LIGHTGRAY);
        gfx_rect(62, 52, 196, 12, RED);
        gfx_text(68, 54, T("Runix is locked"), WHITE);
        logo_draw(220, 68, 32);
        char s[48];
        ksprintf(s, "User: %s", user_name()[0] ? user_name() : "administrator");
        gfx_text(72, 74, s, BLACK);
        gfx_text(72, 90, stage2 ? T("Second password:") : T("Password:"), BLACK);
        gfx_rect(72, 102, 176, 13, WHITE);
        gfx_frame(72, 102, 176, 13, BLACK);
        for (int i = 0; i < n && i < 20; i++) gfx_char(76 + i * 8, 105, '*', BLACK);
        gfx_rect(76 + (n < 20 ? n : 20) * 8, 105, 2, 8, BLUE);
        int wait = login_wait();                        /* (4.5) 5 ошибок подряд — подождать */
        if (wait) { char w[80]; gfx_rect(64, 121, 192, 20, RED); gfx_text_fit(66, 122, T("Too many mistakes. Wait"), WHITE, 188, 1); ksprintf(w, "%d:%02d", wait / 60, wait % 60); gfx_text(66, 132, w, WHITE); }
        else if (wrong) { gfx_rect(70, 121, 180, 14, RED); gfx_text(74, 124, T("Wrong password. Try again."), WHITE); }   /* заметно */
        else gfx_text(72, 124, "Type it, press Enter.", DARKGRAY);
        struct datetime t;
        rtc_read(&t);
        ksprintf(s, "%02d:%02d", t.hour, t.min);
        gfx_offset(0, 0);
        gfx_text(W - 48, 6, s, WHITE);
        present();
        for (int i = 0; i < 50 && !key_ready(); i++) sleep_ms(20);      /* раз в секунду — часы и отсчёт */
        if (!key_ready()) continue;
        int k = getkey();
        if (login_wait()) { n = 0; continue; }
        if (k == '\n') {
            pass[n] = 0;
            if (stage2 ? user_check_second(pass) : user_check_password(pass)) {
                if (stage2 || !user_has_second()) break;
                stage2 = 1; n = 0; wrong = 0;           /* (3.3) теперь второй пароль */
                continue;
            }
            wrong = 1; n = 0; stage2 = 0;
        }
        else if (k == '\b') { if (n) n--; }
        else if (k >= ' ' && k < 127 && n < 30) { pass[n++] = k; wrong = 0; }
    }
    sound_fx(880, 60);
}

void cmd_lock(char *arg)
{
    (void)arg;
    if (!user_has_password()) { kprintf("You have no password. Set one first: passwd\n"); return; }
    int text = !vga_is_graphics();
    if (text) vga_graphics(desk_theme());
    lock_screen();
    if (text) vga_text();
    else desk_redraw();
}
