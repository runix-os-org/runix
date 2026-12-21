/* maze — Лабиринт в окне RuniDesk. Дойди из левого верхнего угла (зелёный)
   до правого нижнего (красный). Стрелки — идти, N — новый лабиринт, Q — выход.
   Лабиринт строится "обходом в глубину": идём в случайную сторону,
   пока есть куда, потом возвращаемся и пробуем другие дороги. */
#include "app.h"
RUNIX_WINDOW_APP;

#define CW 22
#define CH 9
#define S 13                                 /* клетка = 13 точек */

static unsigned char wall[CH][CW];           /* биты: 1 вверх, 2 вправо, 4 вниз, 8 влево — стены */
static unsigned char seen[CH][CW];
static int px, py, steps, won, t0;

static void carve(int x, int y)
{
    static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
    seen[y][x] = 1;
    int order[4] = { 0, 1, 2, 3 };
    for (int i = 3; i > 0; i--) { int j = rnd(i + 1), t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int k = 0; k < 4; k++) {
        int d = order[k], nx = x + dx[d], ny = y + dy[d];
        if (nx < 0 || ny < 0 || nx >= CW || ny >= CH || seen[ny][nx]) continue;
        wall[y][x] &= ~(1 << d);                 /* убрать стену между клетками */
        wall[ny][nx] &= ~(1 << ((d + 2) % 4));
        carve(nx, ny);
    }
}

static void new_maze(void)
{
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) { wall[y][x] = 15; seen[y][x] = 0; }
    carve(0, 0);
    px = py = steps = won = 0;
    t0 = ticks();
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 15);
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            int X = 2 + x * S, Y = 2 + y * S;
            if (wall[y][x] & 1) fill_rect(X, Y, S + 1, 1, 0);
            if (wall[y][x] & 2) fill_rect(X + S, Y, 1, S + 1, 0);
            if (wall[y][x] & 4) fill_rect(X, Y + S, S + 1, 1, 0);
            if (wall[y][x] & 8) fill_rect(X, Y, 1, S + 1, 0);
        }
    fill_rect(2 + 3, 2 + 3, S - 5, S - 5, 10);
    fill_rect(2 + (CW - 1) * S + 3, 2 + (CH - 1) * S + 3, S - 5, S - 5, 12);
    fill_rect(2 + px * S + 4, 2 + py * S + 4, S - 7, S - 7, 1);
    char s[24] = "Steps ";
    int v = steps, n = 6, t[6], k = 0;
    do { t[k++] = v % 10; v /= 10; } while (v);
    while (k) s[n++] = '0' + t[--k];
    s[n] = 0;
    draw_text(4, 120, won ? "You made it! N: new" : s, won ? 2 : 0);
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Maze needs a window: Runix > Games, or in Terminal: win maze\n"); return 1; }
    rnd_seed = ticks();
    new_maze();
    draw();
    for (;;) {
        int k = getkey(), d = -1;
        if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
        if (k == 'n' || k == 'N') { new_maze(); draw(); continue; }
        if (k == KEY_UP) d = 0;
        if (k == KEY_RIGHT) d = 1;
        if (k == KEY_DOWN) d = 2;
        if (k == KEY_LEFT) d = 3;
        if (d < 0 || won || (wall[py][px] & (1 << d))) { if (d >= 0) note(150, 20); continue; }
        static const int dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
        px += dx[d]; py += dy[d]; steps++;
        note(500, 8);
        if (px == CW - 1 && py == CH - 1) { won = 1; play("T200 L16 O5 C E G > C"); }
        draw();
    }
}
