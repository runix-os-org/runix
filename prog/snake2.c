/* snake2 — Змейка на двоих в окне RuniDesk.
   Зелёная — стрелки, синяя — W A S D. Кто врежется (в стену,
   в себя или в другую змейку) — проиграл раунд. До 5 побед.
   Пробел — следующий раунд, Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define GW 38
#define GH 14
#define CELL 8
#define MAXLEN 200

struct snake { int x[MAXLEN], y[MAXLEN], len, dx, dy, ndx, ndy, dead, wins; };
static struct snake s[2];
static int fx, fy, over, round_over;

static int on_snake(int x, int y, int skip_head_of)
{
    for (int k = 0; k < 2; k++)
        for (int i = (k == skip_head_of ? 1 : 0); i < s[k].len; i++)
            if (s[k].x[i] == x && s[k].y[i] == y) return 1;
    return 0;
}

static void food(void)
{
    do { fx = rnd(GW); fy = rnd(GH); } while (on_snake(fx, fy, -1));
}

static void new_round(void)
{
    for (int k = 0; k < 2; k++) {
        s[k].len = 4; s[k].dead = 0;
        s[k].dx = s[k].ndx = k ? -1 : 1; s[k].dy = s[k].ndy = 0;
        for (int i = 0; i < 4; i++) { s[k].x[i] = k ? GW - 6 + i : 5 - i; s[k].y[i] = k ? GH - 4 : 3; }
    }
    round_over = 0;
    food();
}

static void steer(struct snake *p, int dx, int dy)
{
    if (dx && p->dx == 0) { p->ndx = dx; p->ndy = 0; }
    if (dy && p->dy == 0) { p->ndx = 0; p->ndy = dy; }
}

static void put_num(char *t, int *n, int v) { if (v >= 10) t[(*n)++] = '0' + v / 10; t[(*n)++] = '0' + v % 10; }

static void draw(void)
{
    fill_rect(0, 0, 304, GH * CELL, 0);
    fill_rect(fx * CELL + 1, fy * CELL + 1, CELL - 2, CELL - 2, 12);
    for (int k = 0; k < 2; k++)
        for (int i = s[k].len - 1; i >= 0; i--)
            fill_rect(s[k].x[i] * CELL, s[k].y[i] * CELL, CELL - 1, CELL - 1,
                      i == 0 ? 14 : k == 0 ? (i % 2 ? 10 : 2) : (i % 2 ? 9 : 1));
    fill_rect(0, GH * CELL, 304, 16, 8);
    char t[40]; int n = 0;
    const char *a = "Green ";
    while (*a) t[n++] = *a++;
    put_num(t, &n, s[0].wins);
    t[n++] = ':';
    put_num(t, &n, s[1].wins);
    a = " Blue";
    while (*a) t[n++] = *a++;
    t[n] = 0;
    draw_text(4, GH * CELL + 4, t, 15);
    draw_text(150, GH * CELL + 4, round_over ? "Space: next round" : "Arrows / WASD  Q", round_over ? 14 : 7);
    if (round_over) {
        const char *m = s[0].dead && s[1].dead ? "BOTH CRASHED!" : s[0].dead ? "BLUE WINS THE ROUND" : "GREEN WINS THE ROUND";
        if (over) m = s[0].wins > s[1].wins ? "GREEN WINS THE GAME!" : "BLUE WINS THE GAME!";
        draw_text(152 - str_len(m) * 4, 44, m, over ? 10 : 14);
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Snake for two lives in a window: in RuniDesk open Runix > Games > Snake 2,\nor type in Terminal:  win snake2\n"); return 1; }
    rnd_seed = ticks();
    new_round();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == ' ' && round_over) {
                if (over) { s[0].wins = s[1].wins = 0; over = 0; }
                new_round();
            }
            if (k == KEY_LEFT) steer(&s[0], -1, 0);
            if (k == KEY_RIGHT) steer(&s[0], 1, 0);
            if (k == KEY_UP) steer(&s[0], 0, -1);
            if (k == KEY_DOWN) steer(&s[0], 0, 1);
            if (k == 'a' || k == 'A') steer(&s[1], -1, 0);
            if (k == 'd' || k == 'D') steer(&s[1], 1, 0);
            if (k == 'w' || k == 'W') steer(&s[1], 0, -1);
            if (k == 's' || k == 'S') steer(&s[1], 0, 1);
        }
        if (!round_over) {
            int hx[2], hy[2];
            for (int k = 0; k < 2; k++) {
                struct snake *p = &s[k];
                p->dx = p->ndx; p->dy = p->ndy;
                hx[k] = p->x[0] + p->dx; hy[k] = p->y[0] + p->dy;
                if (hx[k] < 0 || hy[k] < 0 || hx[k] >= GW || hy[k] >= GH || on_snake(hx[k], hy[k], -1)) p->dead = 1;
            }
            if (hx[0] == hx[1] && hy[0] == hy[1]) s[0].dead = s[1].dead = 1;   /* лоб в лоб */
            if (s[0].dead || s[1].dead) {
                round_over = 1;
                if (!s[0].dead) s[0].wins++;
                if (!s[1].dead) s[1].wins++;
                if (s[0].wins >= 5 || s[1].wins >= 5) over = 1;
                play("T200 L8 O3 G E C");
            } else
                for (int k = 0; k < 2; k++) {
                    struct snake *p = &s[k];
                    int grow = hx[k] == fx && hy[k] == fy;
                    if (grow && p->len < MAXLEN) p->len++;
                    for (int i = p->len - 1; i > 0; i--) { p->x[i] = p->x[i - 1]; p->y[i] = p->y[i - 1]; }
                    p->x[0] = hx[k]; p->y[0] = hy[k];
                    if (grow) { note(k ? 660 : 880, 40); food(); }
                }
        }
        draw();
        sleep_ms(120);
    }
}
