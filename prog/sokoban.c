/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* sokoban — Сокобан: кладовщик толкает ящики на отмеченные места.
   Ящик можно только толкать (не тянуть), и только по одному.
   Стрелки — ходить, U — отменить ход, R — начать уровень заново,
   N / P — следующий / предыдущий уровень, Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define MW 24
#define MH 9
#define T 12                    /* клетка, точек */

/* # стена, . место, $ ящик, * ящик на месте, @ кладовщик, + кладовщик на месте */
static const char *levels[][MH] = {
    { "  ####",
      "###  ####",
      "#     $ #",
      "# #  #$ #",
      "# . .#@ #",
      "#########", 0, 0, 0 },
    { "#######",
      "#.    #",
      "#.$ $ #",
      "#  @  #",
      "# $   #",
      "#.    #",
      "#######", 0, 0 },
    { "########",
      "#      #",
      "# .**$@#",
      "#      #",
      "#####  #",
      "    ####", 0, 0, 0 },
    { "########",
      "#      #",
      "# $  $ #",
      "#. ## .#",
      "#. ## .#",
      "# $  $ #",
      "#   @  #",
      "########", 0 },
    { "  #####",
      "###   #",
      "#.@$  #",
      "### $.#",
      "#.##$ #",
      "# # . ##",
      "#$ *$$.#",
      "#   .  #",
      "########" },
};
#define NLEVELS (int)(sizeof(levels) / sizeof(levels[0]))

static char map[MH][MW];        /* ' ' пол, '#', '.' — неподвижное */
static char box[MH][MW];        /* 1 — ящик */
static int px, py, level, moves, solved;
static char undo_box[MH][MW];
static int undo_px, undo_py, can_undo;

static void load(int n)
{
    level = n;
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++) { map[y][x] = ' '; box[y][x] = 0; }
    for (int y = 0; y < MH && levels[n][y]; y++)
        for (int x = 0; levels[n][y][x] && x < MW; x++) {
            char c = levels[n][y][x];
            map[y][x] = (c == '#') ? '#' : (c == '.' || c == '*' || c == '+') ? '.' : ' ';
            if (c == '$' || c == '*') box[y][x] = 1;
            if (c == '@' || c == '+') { px = x; py = y; }
        }
    moves = 0; solved = 0; can_undo = 0;
}

static int done(void)
{
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++) if (map[y][x] == '.' && !box[y][x]) return 0;
    return 1;
}

static void num(char *s, int *n, int v)
{
    int d[8], k = 0;
    do { d[k++] = v % 10; v /= 10; } while (v);
    while (k) s[(*n)++] = '0' + d[--k];
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 0);
    int w = 0, h = 0;
    for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) if (map[y][x] == '#') { if (x + 1 > w) w = x + 1; if (y + 1 > h) h = y + 1; }
    int ox = (304 - w * T) / 2, oy = 2 + (108 - h * T) / 2;
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++) {
            int sx = ox + x * T, sy = oy + y * T;
            if (map[y][x] == '#') { fill_rect(sx, sy, T, T, 6); fill_rect(sx, sy, T, 1, 14); fill_rect(sx, sy + T / 2, T, 1, 8); }
            else if (map[y][x] == '.') fill_rect(sx + 4, sy + 4, 4, 4, 12);
            if (box[y][x]) {
                int on = map[y][x] == '.';
                fill_rect(sx + 1, sy + 1, T - 2, T - 2, on ? 10 : 14);
                fill_rect(sx + 3, sy + 3, T - 6, T - 6, on ? 2 : 6);
            }
            if (x == px && y == py) {                       /* человечек */
                fill_rect(sx + 4, sy + 1, 4, 4, 15);
                fill_rect(sx + 3, sy + 5, 6, 4, 9);
                fill_rect(sx + 3, sy + 9, 2, 2, 1); fill_rect(sx + 7, sy + 9, 2, 2, 1);
            }
        }
    char s[60];
    int n = 0;
    const char *t = "Level ";
    while (*t) s[n++] = *t++;
    num(s, &n, level + 1);
    s[n++] = '/'; num(s, &n, NLEVELS);
    t = "  Moves ";
    while (*t) s[n++] = *t++;
    num(s, &n, moves);
    s[n] = 0;
    fill_rect(0, 116, 304, 12, 8);
    draw_text(4, 118, solved ? "Solved! N - next level" : s, solved ? 10 : 15);
    draw_text(160, 118, "U:undo R:restart Q:quit", 7);
}

static void move(int dx, int dy)
{
    if (solved) return;
    int nx = px + dx, ny = py + dy;
    if (nx < 0 || ny < 0 || nx >= MW || ny >= MH || map[ny][nx] == '#') return;
    if (box[ny][nx]) {                                      /* толкаем ящик */
        int bx = nx + dx, by = ny + dy;
        if (bx < 0 || by < 0 || bx >= MW || by >= MH || map[by][bx] == '#' || box[by][bx]) { note(150, 30); return; }
        for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) undo_box[y][x] = box[y][x];
        undo_px = px; undo_py = py; can_undo = 1;
        box[ny][nx] = 0; box[by][bx] = 1;
        note(map[by][bx] == '.' ? 880 : 330, 20);
    } else {
        for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) undo_box[y][x] = box[y][x];
        undo_px = px; undo_py = py; can_undo = 1;
    }
    px = nx; py = ny;
    moves++;
    if (done()) { solved = 1; play("T180 L8 C E G >C4"); }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Sokoban needs a window: Runix > Games, or in Terminal: win sokoban\n"); return 1; }
    int saved = 0;
    char lv[4];
    if (read_file("/var/sokoban.txt", lv, 3) > 0 && lv[0] >= '1' && lv[0] <= '9') saved = lv[0] - '1';
    load(saved < NLEVELS ? saved : 0);
    draw();
    for (;;) {
        int k = getkey();
        if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
        if (k == KEY_LEFT) move(-1, 0);
        if (k == KEY_RIGHT) move(1, 0);
        if (k == KEY_UP) move(0, -1);
        if (k == KEY_DOWN) move(0, 1);
        if ((k == 'u' || k == 'U') && can_undo && !solved) {
            for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) box[y][x] = undo_box[y][x];
            px = undo_px; py = undo_py; moves++; can_undo = 0;
        }
        if (k == 'r' || k == 'R') load(level);
        if ((k == 'n' || k == 'N') && level + 1 < NLEVELS) {
            load(level + 1);
            lv[0] = '1' + level; write_file("/var/sokoban.txt", lv, 1);   /* запомнить уровень */
        }
        if ((k == 'p' || k == 'P') && level > 0) load(level - 1);
        draw();
    }
}
