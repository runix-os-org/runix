/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* mines — Сапёр в окне RuniDesk.
   Поле 16 x 8, в нём 20 мин. Открой все клетки без мин!
   Число в клетке — сколько мин вокруг неё (из 8 соседей).
   Мышь: левая кнопка — открыть, правая — флажок.
   Клавиши: стрелки — выбрать клетку, пробел — открыть,
   F — флажок, N — новая игра, Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define CW 16
#define CH 8
#define MINES 20
#define CELL 15
#define OX 2
#define OY 4

static char mine[CH][CW], open_[CH][CW], flag[CH][CW];
static int cx, cy, state, opened, flags, first, start_tick, end_tick;   /* state: 0 игра, 1 победа, 2 взрыв */

static const int num_color[9] = { 0, 9, 2, 12, 1, 4, 3, 0, 8 };

static int count(int x, int y)
{
    int n = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int a = x + dx, b = y + dy;
            if (a >= 0 && b >= 0 && a < CW && b < CH && mine[b][a]) n++;
        }
    return n;
}

static void new_game(void)
{
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) mine[y][x] = open_[y][x] = flag[y][x] = 0;
    state = opened = flags = 0;
    first = 1;
    cx = CW / 2; cy = CH / 2;
}

/* Мины раскладываем после первого щелчка — первая клетка всегда безопасна */
static void place(int sx, int sy)
{
    rnd_seed = ticks();
    for (int n = 0; n < MINES; ) {
        int x = rnd(CW), y = rnd(CH);
        if (mine[y][x] || (x >= sx - 1 && x <= sx + 1 && y >= sy - 1 && y <= sy + 1)) continue;
        mine[y][x] = 1;
        n++;
    }
    start_tick = ticks();
}

/* Открыть клетку; пустые (0) открывают соседей сами */
static void reveal(int x, int y)
{
    if (x < 0 || y < 0 || x >= CW || y >= CH || open_[y][x] || flag[y][x]) return;
    open_[y][x] = 1;
    opened++;
    if (mine[y][x]) { state = 2; end_tick = ticks(); beep(150, 300); return; }
    if (count(x, y) == 0)
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) reveal(x + dx, y + dy);
}

static void dig(int x, int y)
{
    if (state || flag[y][x]) return;
    if (first) { place(x, y); first = 0; }
    reveal(x, y);
    if (!state && opened == CW * CH - MINES) {
        state = 1; end_tick = ticks();
        beep(660, 100); beep(880, 100); beep(1320, 200);
        int sec = (end_tick - start_tick) / 100;
        hiscore_add("/var/mines.hi", sec < 999 ? 999 - sec : 0);    /* рекорд: чем быстрее, тем больше очков */
    } else if (!state) beep(900, 8);
}

static void toggle_flag(int x, int y)
{
    if (state || open_[y][x]) return;
    flag[y][x] = !flag[y][x];
    flags += flag[y][x] ? 1 : -1;
    beep(500, 15);
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 7);
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            int px = OX + x * CELL, py = OY + y * CELL;
            if (!open_[y][x]) {
                fill_rect(px, py, CELL - 1, CELL - 1, 8);           /* закрытая: "выпуклая" */
                fill_rect(px + 1, py + 1, CELL - 3, CELL - 3, 7);
                if (state == 2 && mine[y][x] && !flag[y][x]) fill_rect(px + 4, py + 4, 6, 6, 0);
                if (flag[y][x]) {
                    fill_rect(px + 5, py + 3, 1, 9, 0);
                    fill_rect(px + 6, py + 3, 5, 4, (state == 2 && !mine[y][x]) ? 14 : 12);
                }
            } else {
                fill_rect(px, py, CELL - 1, CELL - 1, mine[y][x] ? 12 : 15);
                if (mine[y][x]) { fill_rect(px + 4, py + 4, 6, 6, 0); pixel(px + 5, py + 5, 15); }
                else {
                    int n = count(x, y);
                    if (n) { char s[2] = { '0' + n, 0 }; draw_text(px + 4, py + 3, s, num_color[n]); }
                }
            }
            if (x == cx && y == cy && !state) {                      /* рамка выбранной клетки */
                fill_rect(px, py, CELL - 1, 1, 1); fill_rect(px, py + CELL - 2, CELL - 1, 1, 1);
                fill_rect(px, py, 1, CELL - 1, 1); fill_rect(px + CELL - 2, py, 1, CELL - 1, 1);
            }
        }
    /* панель справа */
    int rx = OX + CW * CELL + 4;
    char s[12];
    draw_text(rx, 6, "MINES", 0);
    int left = MINES - flags;
    s[0] = left < 0 ? '-' : ' '; if (left < 0) left = -left;
    s[1] = '0' + left / 10; s[2] = '0' + left % 10; s[3] = 0;
    draw_text(rx + 8, 18, s, 4);
    draw_text(rx, 34, "TIME", 0);
    int t = first ? 0 : ((state ? end_tick : ticks()) - start_tick) / 100;
    if (t > 999) t = 999;
    s[0] = '0' + t / 100; s[1] = '0' + t / 10 % 10; s[2] = '0' + t % 10; s[3] = 0;
    draw_text(rx + 8, 46, s, 1);
    fill_rect(rx, 64, 52, 13, 1);
    draw_text(rx + 10, 67, "New", 15);
    if (state == 1) { draw_text(rx, 86, "YOU", 2); draw_text(rx, 96, "WIN!", 2); }
    if (state == 2) { draw_text(rx, 86, "BOOM!", 12); }
    draw_text(rx, 112, "F flag", 8);
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) {
        puts("Mines needs a window: in RuniDesk click the Mines icon,\nor type in Terminal:  win mines\n");
        return 1;
    }
    new_game();
    int last_sec = -1;
    draw();
    for (;;) {
        int changed = 0, mx, my, b;
        while ((b = mouse_click(&mx, &my))) {
            int x = (mx - OX) / CELL, y = (my - OY) / CELL;
            int rx = OX + CW * CELL + 4;
            if (mx >= rx && mx < rx + 52 && my >= 64 && my < 77) new_game();
            else if (mx >= OX && my >= OY && x < CW && y < CH) {
                cx = x; cy = y;
                if (b == 2) toggle_flag(x, y); else dig(x, y);
            }
            changed = 1;
        }
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == KEY_LEFT && cx > 0) cx--;
            if (k == KEY_RIGHT && cx < CW - 1) cx++;
            if (k == KEY_UP && cy > 0) cy--;
            if (k == KEY_DOWN && cy < CH - 1) cy++;
            if (k == ' ' || k == '\n') dig(cx, cy);
            if (k == 'f' || k == 'F') toggle_flag(cx, cy);
            if (k == 'n' || k == 'N') new_game();
            changed = 1;
        }
        int sec = ticks() / 100;
        if (sec != last_sec && !first && !state) { last_sec = sec; changed = 1; }
        if (changed) draw();
        sleep_ms(30);
    }
}
