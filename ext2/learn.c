/* ============================================================
   learn.c — (3.6) окно "Учёба" (для Runix Kids, но есть у всех):
     "Счёт"     — примеры на сложение и вычитание;
     "Сколько?" — посчитать яблоки на картинке.
   Ответ — цифрами с клавиатуры или кнопками на экране, Enter / OK.
   За верный ответ — звезда; после 5 звёзд числа становятся больше.
   Руни читает задание вслух (голос — x2.c).
   ============================================================ */
#include "js.h"
int x2_say(const char *t);

static int mode, a, b, minus, stars, level = 10, fb, fb_good;
static char ans[4];
static u32 fb_until;

static int ru(void) { return fs_setting_get(SET_LANG) == 1; }
static int rnd(int n) { return (int)(js_random() % (u32)n); }

static void new_question(const char *before)       /* before — что сказать перед заданием ("Молодец!") */
{
    ans[0] = 0;
    char t[120];
    ksprintf(t, "%s", before);
    int l = strlen(t);
    if (mode == 0) {
        minus = rnd(3) == 0;
        a = 1 + rnd(level); b = 1 + rnd(level);
        if (minus && b > a) { int q = a; a = b; b = q; }
        if (ru()) ksprintf(t + l, " Сколько будет %d %s %d?", a, minus ? "минус" : "плюс", b);
        else ksprintf(t + l, " What is %d %s %d?", a, minus ? "minus" : "plus", b);
    } else {
        a = 1 + rnd(level > 10 ? 15 : 9);
        ksprintf(t + l, ru() ? " Сколько яблок?" : " How many apples?");
    }
    x2_say(t);
}
static int right_answer(void) { return mode == 0 ? (minus ? a - b : a + b) : a; }

static void check(void)
{
    if (!ans[0]) return;
    int v = 0;
    for (char *p = ans; *p; p++) v = v * 10 + *p - '0';
    fb = 1; fb_until = timer_ticks() + 2 * TIMER_HZ;
    if (v == right_answer()) {
        fb_good = 1; stars++;
        if (stars % 5 == 0 && level < 50) level += 10;
        new_question(ru() ? "Молодец!" : "Well done!");
    } else {
        fb_good = 0;
        x2_say(ru() ? "Попробуй ещё раз" : "Try again");
        ans[0] = 0;
    }
    desk_redraw();
}

/* большая цифра/знак: буква 8x16, увеличенная в z раз */
static void big(int x, int y, const char *s, int z, u16 c)
{
    for (; *s; s++, x += 8 * z) {
        const u8 *g = vga_font16((u8)*s);
        for (int j = 0; j < 16; j++)
            for (int i = 0; i < 8; i++)
                if (g[j] & (0x80 >> i)) gfx_rect(x + i * z, y + j * z, z, z, c);
    }
}
static void apple(int x, int y)
{
    gfx_disc(x + 10, y + 12, 9, RED);
    gfx_disc(x + 7, y + 9, 3, LIGHTRED);
    gfx_rect(x + 10, y, 2, 4, BROWN);
    gfx_disc(x + 15, y + 2, 3, GREEN);
}

static const char *const keys = "1234567890<";
static void draw(int x, int y, int w, int h)
{
    gfx_vgrad(x, y, w, h, rgb_color(255, 250, 220), rgb_color(220, 240, 255));
    const char *tabs[2] = { "Count", "How many?" };
    for (int i = 0; i < 2; i++) {
        gfx_rrect(x + 8 + i * 110, y + 6, 104, 18, 4, i == mode ? rgb_color(255, 140, 60) : rgb_color(180, 190, 210));
        gfx_text_fit(x + 8 + i * 110, y + 11, tabs[i], WHITE, 104, 1);
    }
    for (int i = 0; i < stars && i < 15; i++) {             /* звёзды */
        int sx = x + w - 16 - i * 14, sy = y + 15;
        gfx_disc(sx, sy, 6, rgb_color(255, 200, 0));
        gfx_disc(sx, sy, 3, rgb_color(255, 240, 120));
    }
    if (stars > 15) { char s[8]; ksprintf(s, "%d", stars); gfx_text(x + w - 240, y + 11, s, BROWN); }
    char s[24];
    if (mode == 0) {
        ksprintf(s, "%d%c%d=%s", a, minus ? '-' : '+', b, ans[0] ? ans : "?");
        big(x + (w - (int)strlen(s) * 32) / 2, y + 40, s, 4, BLUE);
    } else {
        for (int i = 0; i < a; i++) apple(x + 20 + (i % 8) * 28, y + 34 + (i / 8) * 26);
        ksprintf(s, "%s", ans[0] ? ans : "?");
        big(x + w - 100, y + 40, s, 4, BLUE);
    }
    if (fb && timer_ticks() < fb_until)
        gfx_text_fit(x, y + 112, fb_good ? "Well done!" : "Try again", fb_good ? GREEN : RED, w, 1);
    for (int i = 0; i < 12; i++) {                          /* кнопки: цифры, стереть, OK */
        int bx = x + 8 + i * ((w - 16) / 12), bw = (w - 16) / 12 - 4;
        gfx_rrect(bx, y + h - 34, bw, 26, 4, i == 11 ? GREEN : i == 10 ? rgb_color(200, 120, 120) : rgb_color(90, 140, 230));
        char k[3] = { i < 11 ? keys[i] : 'O', i == 11 ? 'K' : 0, 0 };
        gfx_text_fit(bx, y + h - 25, k, WHITE, bw, 1);
    }
}

static int win_w, win_h;
static void type(int c)
{
    int n = strlen(ans);
    if (c >= '0' && c <= '9' && n < 3) { ans[n] = c; ans[n + 1] = 0; }
    else if ((c == '<' || c == '\b') && n) ans[n - 1] = 0;
    else if (c == '\n') check();
    desk_redraw();
}
static void click(int x, int y)
{
    for (int i = 0; i < 2; i++) if (x >= 8 + i * 110 && x < 112 + i * 110 && y >= 6 && y < 24) { mode = i; stars = 0; level = 10; new_question(""); desk_redraw(); return; }
    if (y >= win_h - 34 && y < win_h - 8) {
        int i = (x - 8) / ((win_w - 16) / 12);
        if (i >= 0 && i < 11) type(keys[i]);
        if (i == 11) type('\n');
    }
}

int learn_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 48: mode = 0; stars = 0; level = 10; new_question(""); return 1;
    case 49: win_w = p[2]; win_h = p[3]; draw(p[0], p[1], p[2], p[3]); return 1;
    case 50: click(p[0], p[1]); return 1;
    case 51: if (n == '\t') { click(8 + (!mode) * 110, 10); return 1; }   /* Tab — другая вкладка */
             if ((n >= '0' && n <= '9') || n == '\b' || n == '\n') { type(n); return 1; } return 0;
    }
    return -1;
}
