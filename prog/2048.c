/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* 2048 в окне RuniDesk.
   Стрелки (или WASD) сдвигают все плитки. Две одинаковые
   плитки при столкновении складываются: 2+2=4, 4+4=8...
   Собери плитку 2048! N — новая игра, Q — выход.
   Лучший счёт хранится в файле /var/2048.best */
#include "app.h"
RUNIX_WINDOW_APP;

static int b[4][4], score, best, over, won, keep_going;

static int tile_color(int v)
{
    switch (v) {
    case 2: return 15;   case 4: return 7;    case 8: return 14;  case 16: return 6;
    case 32: return 12;  case 64: return 4;   case 128: return 11; case 256: return 3;
    case 512: return 10; case 1024: return 2; case 2048: return 13;
    }
    return 5;
}

static void add_tile(void)
{
    int free_[16], n = 0;
    for (int i = 0; i < 16; i++) if (!b[i / 4][i % 4]) free_[n++] = i;
    if (!n) return;
    int k = free_[rnd(n)];
    b[k / 4][k % 4] = rnd(10) ? 2 : 4;
}

static void load_best(void)
{
    char s[12];
    int n = read_file("/var/2048.best", s, 11);
    best = 0;
    for (int i = 0; i < n && s[i] >= '0' && s[i] <= '9'; i++) best = best * 10 + s[i] - '0';
}

static void save_best(void)
{
    char s[12]; int n = 0, v = best;
    char t[12]; int k = 0;
    do { t[k++] = '0' + v % 10; v /= 10; } while (v);
    while (k) s[n++] = t[--k];
    write_file("/var/2048.best", s, n);
}

static void new_game(void)
{
    for (int i = 0; i < 16; i++) b[i / 4][i % 4] = 0;
    score = over = won = keep_going = 0;
    add_tile(); add_tile();
}

/* Сдвиг одной линии из 4 клеток "к началу". 1 — что-то сдвинулось */
static int slide(int *c[4])
{
    int v[4], n = 0, moved = 0;
    for (int i = 0; i < 4; i++) if (*c[i]) v[n++] = *c[i];
    int out[4] = { 0, 0, 0, 0 }, m = 0;
    for (int i = 0; i < n; i++) {
        if (i + 1 < n && v[i] == v[i + 1]) {         /* одинаковые — сложить */
            out[m++] = v[i] * 2;
            score += v[i] * 2;
            if (v[i] * 2 == 2048) won = 1;
            i++;
        } else out[m++] = v[i];
    }
    for (int i = 0; i < 4; i++) { if (*c[i] != out[i]) moved = 1; *c[i] = out[i]; }
    return moved;
}

static int move(int dir)            /* 0 влево, 1 вправо, 2 вверх, 3 вниз */
{
    int moved = 0;
    for (int l = 0; l < 4; l++) {
        int *c[4];
        for (int i = 0; i < 4; i++) {
            int j = (dir == 1 || dir == 3) ? 3 - i : i;
            c[i] = dir < 2 ? &b[l][j] : &b[j][l];
        }
        moved |= slide(c);
    }
    return moved;
}

static int can_move(void)
{
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            if (!b[y][x]) return 1;
            if (x < 3 && b[y][x] == b[y][x + 1]) return 1;
            if (y < 3 && b[y][x] == b[y + 1][x]) return 1;
        }
    return 0;
}

static void num_text(int v, char *s)
{
    char t[12]; int k = 0, n = 0;
    do { t[k++] = '0' + v % 10; v /= 10; } while (v);
    while (k) s[n++] = t[--k];
    s[n] = 0;
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 8);
    fill_rect(4, 2, 124, 124, 0);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            int px = 6 + x * 30, py = 4 + y * 30, v = b[y][x];
            fill_rect(px, py, 28, 28, v ? tile_color(v) : 8);
            if (v) {
                char s[8];
                num_text(v, s);
                int l = str_len(s);
                int fg = (v == 2 || v == 4 || v == 8 || v == 2048) ? 0 : 15;
                draw_text(px + 14 - l * 4, py + 10, s, fg);
            }
        }
    char s[16];
    draw_text(140, 6, "2048", 14);
    draw_text(140, 22, "SCORE", 7); num_text(score, s); draw_text(190, 22, s, 15);
    draw_text(140, 34, "BEST", 7);  num_text(best, s);  draw_text(190, 34, s, 15);
    draw_text(140, 56, "Arrows: move", 7);
    draw_text(140, 66, "N: new game", 7);
    draw_text(140, 76, "Q: quit", 7);
    if (won && !keep_going) { draw_text(140, 96, "2048! YOU WIN!", 10); draw_text(140, 106, "Any arrow: go on", 2); }
    else if (over) { draw_text(140, 96, "GAME OVER", 12); draw_text(140, 106, "N - try again", 4); }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) {
        puts("2048 needs a window: in RuniDesk click the 2048 icon,\nor type in Terminal:  win 2048\n");
        return 1;
    }
    rnd_seed = ticks();
    load_best();
    new_game();
    draw();
    for (;;) {
        int k = getkey(), dir = -1;
        if (k == 'q' || k == 'Q' || k == KEY_ESC) break;
        if (k == 'n' || k == 'N') { new_game(); draw(); continue; }
        if (k == KEY_LEFT || k == 'a') dir = 0;
        if (k == KEY_RIGHT || k == 'd') dir = 1;
        if (k == KEY_UP || k == 'w') dir = 2;
        if (k == KEY_DOWN || k == 's') dir = 3;
        if (dir < 0 || over) continue;
        if (won) keep_going = 1;
        if (move(dir)) {
            add_tile();
            beep(700, 10);
            if (score > best) { best = score; save_best(); }
            if (!can_move()) { over = 1; beep(200, 300); }
        }
        draw();
    }
    return 0;
}
