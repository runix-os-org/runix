/* pong — Понг в окне RuniDesk: ты слева, компьютер справа.
   Стрелки вверх/вниз (или W/S) двигают ракетку. До 7 очков.
   Пробел — подача и новая игра, Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define W 304
#define H 118
#define PH 24

static int py, cy, bx, by, vx, vy, sc, ss, serving, over, up, down;

static void serve(int dir)
{
    bx = W / 2; by = H / 2; vx = dir * 3; vy = rnd(5) - 2; if (!vy) vy = 1;
    serving = 0;
}

static void draw(void)
{
    fill_rect(0, 0, W, 128, 0);
    for (int y = 0; y < H; y += 8) fill_rect(W / 2 - 1, y, 2, 4, 8);
    fill_rect(6, py, 5, PH, 15);
    fill_rect(W - 11, cy, 5, PH, 12);
    fill_rect(bx - 2, by - 2, 5, 5, 14);
    char s[4] = { '0' + sc, 0, 0, 0 };
    draw_text(W / 2 - 40, 4, s, 15);
    s[0] = '0' + ss; draw_text(W / 2 + 32, 4, s, 12);
    fill_rect(0, H, W, 10, 8);
    draw_text(4, H + 1, over ? (sc > ss ? "YOU WIN! Space: again" : "PC WINS. Space: again") : serving ? "Space: serve" : "Up/Down or W/S", 15);
    draw_text(W - 40, H + 1, "Q:quit", 7);
}

static void reset(void) { sc = ss = over = 0; py = cy = H / 2 - PH / 2; serving = 1; bx = W / 2; by = H / 2; vx = vy = 0; }

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Pong needs a window: Runix > Games, or in Terminal: win pong\n"); return 1; }
    rnd_seed = ticks();
    reset();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == KEY_UP || k == 'w') { up = 6; down = 0; }
            if (k == KEY_DOWN || k == 's') { down = 6; up = 0; }
            if (k == ' ') { if (over) reset(); else if (serving) serve(1); }
        }
        if (up > 0) { py -= 5; up--; }
        if (down > 0) { py += 5; down--; }
        if (py < 0) py = 0;
        if (py > H - PH) py = H - PH;
        if (!serving && !over) {
            bx += vx; by += vy;
            if (by < 3 || by > H - 3) { vy = -vy; by += vy; note(500, 10); }
            if (vx < 0 && bx < 12 && bx > 4 && by > py - 3 && by < py + PH + 3) {      /* ракетка игрока */
                vx = -vx + 1; if (vx > 7) vx = 7;
                vy = (by - (py + PH / 2)) / 4; note(700, 15);
            }
            if (vx > 0 && bx > W - 12 && bx < W - 4 && by > cy - 3 && by < cy + PH + 3) {   /* ракетка компьютера */
                vx = -vx - 1; vy = (by - (cy + PH / 2)) / 4; note(600, 15);
            }
            int target = by - PH / 2;                           /* компьютер следит за мячом, но с ленцой */
            if (vx > 0 || bx > W / 2) { if (cy < target - 2) cy += 3; else if (cy > target + 2) cy -= 3; }
            if (cy < 0) cy = 0;
            if (cy > H - PH) cy = H - PH;
            if (bx < 0) { ss++; serving = 1; note(200, 120); if (ss >= 7) over = 1; }
            if (bx > W) { sc++; serving = 1; play("T240 L16 O5 C G"); if (sc >= 7) over = 1; }
        }
        draw();
        sleep_ms(25);
    }
}
