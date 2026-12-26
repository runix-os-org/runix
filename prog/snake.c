/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* snake — Змейка в окне RuniDesk.
   Стрелки — поворот. Ешь еду — растёшь и ускоряешься.
   Пробел — новая игра после проигрыша, Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define GW 38
#define GH 14
#define CELL 8
#define MAXLEN (GW * GH)

static int sx[MAXLEN], sy[MAXLEN], len, dx, dy, fx, fy, score, best, dead, place;

static void food(void)
{
    for (;;) {
        fx = rnd(GW); fy = rnd(GH);
        int on = 0;
        for (int i = 0; i < len; i++) if (sx[i] == fx && sy[i] == fy) on = 1;
        if (!on) return;
    }
}

static void new_game(void)
{
    len = 4; dx = 1; dy = 0; score = 0; dead = 0;
    for (int i = 0; i < len; i++) { sx[i] = 10 - i; sy[i] = GH / 2; }
    food();
}

static void num(int v, char *s)
{
    char t[8]; int k = 0, n = 0;
    do { t[k++] = '0' + v % 10; v /= 10; } while (v);
    while (k) s[n++] = t[--k];
    s[n] = 0;
}

static void draw(void)
{
    fill_rect(0, 0, 304, GH * CELL, 0);
    fill_rect(fx * CELL + 1, fy * CELL + 1, CELL - 2, CELL - 2, 12);            /* еда */
    for (int i = len - 1; i >= 0; i--)
        fill_rect(sx[i] * CELL, sy[i] * CELL, CELL - 1, CELL - 1, i == 0 ? 14 : (i % 2 ? 10 : 2));
    fill_rect(0, GH * CELL, 304, 16, 8);
    char s[40] = "Score ", t[8];
    num(score, t);
    int n = 6; for (char *q = t; *q; q++) s[n++] = *q;
    s[n++] = ' '; s[n++] = ' '; s[n++] = 'B'; s[n++] = 'e'; s[n++] = 's'; s[n++] = 't'; s[n++] = ' ';
    num(best, t);
    for (char *q = t; *q; q++) s[n++] = *q;
    s[n] = 0;
    draw_text(4, GH * CELL + 4, s, 15);
    draw_text(170, GH * CELL + 4, dead ? "Space: again" : "Arrows  Q:quit", dead ? 14 : 7);
    if (dead) {
        draw_text(110, 20, "GAME OVER", 12);
        if (place) draw_text(106, 30, "NEW RECORD!", 10);
        hiscore_draw("/var/snake.hi", 100, 44, place);
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("This snake lives in a window: in RuniDesk open Runix > Games,\nor type in Terminal:  win snake\n(the console game is the command: snake)\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    for (;;) {
        int ndx = dx, ndy = dy;
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == ' ' && dead) new_game();
            if (k == KEY_LEFT && dx == 0) { ndx = -1; ndy = 0; }
            if (k == KEY_RIGHT && dx == 0) { ndx = 1; ndy = 0; }
            if (k == KEY_UP && dy == 0) { ndx = 0; ndy = -1; }
            if (k == KEY_DOWN && dy == 0) { ndx = 0; ndy = 1; }
        }
        if (!dead) {
            dx = ndx; dy = ndy;
            int hx = sx[0] + dx, hy = sy[0] + dy;
            if (hx < 0 || hy < 0 || hx >= GW || hy >= GH) dead = 1;
            for (int i = 0; i < len - 1; i++) if (sx[i] == hx && sy[i] == hy) dead = 1;
            if (dead) { play("T200 L8 O3 G E C"); if (score > best) best = score; place = hiscore_add("/var/snake.hi", score); }
            else {
                int grow = hx == fx && hy == fy;
                if (grow && len < MAXLEN) len++;
                for (int i = len - 1; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
                sx[0] = hx; sy[0] = hy;
                if (grow) { score += 10; note(880, 40); note(1320, 60); food(); }
            }
        }
        draw();
        int delay = 140 - score / 2;
        sleep_ms(delay < 60 ? 60 : delay);
    }
}
