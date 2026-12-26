/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* kolobok — Колобок: собери в лесу все крошки и не попадись зверям.
   Стрелки — куда повернуть (можно нажать заранее), P — пауза, Q — выход.
   Большая крошка — звери на время пугаются, и ловить их можно самому:
   200, 400, 800, 1600 очков. Ягоды под берлогой — ещё очки.
   10000 очков — дополнительная жизнь.

   Меню: сложность (лёгкая, обычная, трудная — у каждой свои рекорды:
   /var/kolobok-easy.hi, kolobok.hi, kolobok-hard.hi) и число игроков.
   Вдвоём: первый — Колобок (стрелки), второй — Лиса (WASD).
   Колобку надо пройти 2 уровня, Лисе — поймать его 3 раза.

   Звери думают по-разному:
     Лиса    — гонится прямо за тобой;
     Волк    — целится на 4 клетки вперёд тебя (заходит спереди);
     Медведь — берёт в клещи вместе с Лисой;
     Заяц    — вдалеке гонится, а вблизи трусит и уходит в свой угол.
   После первых пяти уровней — сценки из сказки.

   Поле — 29 x 15 клеток по 8 точек. Кадр рисуется в своём буфере cur,
   а в окно уходят только изменившиеся полоски: не мигает и быстро. */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")   /* на дискете тесно: покороче */
#include "app.h"
RUNIX_WINDOW_APP;

#define CW 29
#define CH 15
#define W  (CW * 8)                          /* 232 x 120 — лабиринт; справа — счёт */
#define H  (CH * 8)
#define TILE 128                             /* клетка в шагах: точка экрана = 16 шагов */
#define LOOP (CW * TILE)                     /* туннель: ширина поля по кругу */
static int hard = 1, two;                    /* сложность 0..2; играют вдвоём */
static const char *hi_file(void) { return hard == 1 ? "/var/kolobok.hi" : hard ? "/var/kolobok-hard.hi" : "/var/kolobok-easy.hi"; }

/* Надпись на языке Runix: русские буквы (UTF-8) переводим в коды его шрифта */
static int ru;
static const char *L(const char *en, const char *rus)
{
    static char ring[4][48];
    static int k;
    if (!ru) return en;
    char *o = ring[k = (k + 1) & 3];
    int n = 0;
    while (*rus && n < 47) {
        int c = (unsigned char)*rus++;
        if (c >= 0xC0) c = sys(47, (int)(0x80000000u | (c & 0x1F) << 6 | (*rus++ & 0x3F)), 0, 0);
        o[n++] = c;
    }
    o[n] = 0;
    return o;
}

/* левая половина и середина лабиринта, правая — зеркально:
   # стена, . точка, o большая точка, пробел — путь без точки, H домик, = его дверь */
static const char half[CH][16] = {
    "###############",
    "#o........#....",
    "#.##.####.#.###",
    "#.#............",
    "#.#.#.###.#####",
    "#...#..........",
    "###.###.#.####=",
    "   .....#.#HHHH",
    "###.###.#.#####",
    "#...#..........",
    "#.#.#.###.###.#",
    "#.#............",
    "#.##.#.##.####.",
    "#o...#.........",
    "###############",
};
static char map[CH][CW];
static unsigned char wall[H][W], cur[H][W], old[H][W];   /* фон, кадр, что уже в окне */

enum { UP, LEFT, DOWN, RIGHT, NONE };
static const int DX[5] = { 0, -1, 0, 1, 0 }, DY[5] = { -1, 0, 1, 0, 0 };
enum { HOME, LEAVE, WALK, EYES, ENTER };

struct ghost { int x, y, dir, st, wait, blue, rev; };
static struct ghost g[4];
static int px, py, dir, want, want2 = NONE, mouth, score, best, lives, level, dots, eaten, chain, gave_life;
static int blue_t, wave, wave_t, frame, freeze, pop_x, pop_y, pop_n, pop_t, fruit_t;
static int msg_on, panel_old = -1, lives_old, level_old;

enum { READY, PLAY, DYING, CLEAR, OVER, PAUSE, SCENE, MENU };
static int state, st_t;

static int C_WALL, C_FILL, C_DOT, C_BLUE, C_G[4], C_B[4];

/* ---------- рисование в буфер ---------- */
static void dot(int x, int y, int c) { if (x >= 0 && y >= 0 && x < W && y < H) cur[y][x] = c; }

/* Герои — картинки 11 x 11. У зверей: a шерсть, b второй цвет, p розовый, w белый, k чёрный */
static const char BALL[] =
    "...ooooo..." "..oyyyyyo.." ".oyyyyyyyo." "oyykyyykyyo" "oyykyyykyyo" "oyyyyyyyyyo"
    "opyyyyyyypo" "oyykyyykyyo" ".oyykkkyyo." "..oyyyyyo.." "...ooooo...";
static const char *const BEAST[4] = {
    "a.........a" "aa.......aa" "aba.....aba" "aaaaaaaaaaa" "aaaaaaaaaaa" "aakaaaaakaa"     /* Лиса */
    "waaaaaaaaaw" "wwwaaaaawww" ".wwwaaawww." "..wwwkwww.." "....www....",
    ".a.......a." ".aa.....aa." ".aba...aba." ".aaaaaaaaa." "aaaaaaaaaaa" "aawkaaakwaa"     /* Волк */
    "aaaaaaaaaaa" ".aaabbbaaa." "..abbkbba.." "...bwbwb..." "....bbb....",
    ".aa.....aa." "abba...abba" "abaaaaaaaba" ".aaaaaaaaa." "aaaaaaaaaaa" "aaakaaakaaa"     /* Медведь */
    "aaaaabaaaaa" "aaabbkbbaaa" "aaabbbbbaaa" ".aaabbbaaa." "..aaaaaaa..",
    "..aa...aa.." "..ap...pa.." "..ap...pa.." "..ap...pa.." "..aaaaaaa.." ".aaaaaaaaa."     /* Заяц */
    ".aakaaakaa." ".aaaaaaaaa." ".paaakaaap." "..aaawaaa.." "...aaaaa...",
};
/* картинка с серединой cx, cy: радиус r (5 — как есть), повёрнута на rot четвертей;
   how: 0 обычная, 1 испуганная, 2 испуганная мигает, 3 убегает домой (прозрачная) */
static void picture(const char *art, int who, int cx, int cy, int r, int rot, int how)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            int sx = r ? x * 5 / r : 0, sy = r ? y * 5 / r : 0;
            for (int k = rot & 3; k; k--) { int t = sx; sx = sy; sy = -t; }
            int c = art[(sy + 5) * 11 + sx + 5];
            if (c == '.' || (how == 3 && (x + y) & 1)) continue;
            if (how == 1 || how == 2) c = c == 'k' ? (how == 1 ? 15 : 12) : c == 'a' ? (how == 1 ? C_BLUE : 15) : c == 'p' ? C_BLUE : rgb(153, 204, 255);
            else c = c == 'k' ? 0 : c == 'w' ? 15 : c == 'p' ? rgb(255, 153, 153) : c == 'y' ? rgb(255, 204, 51) : c == 'o' ? rgb(204, 102, 0) : c == 'a' ? C_G[who] : C_B[who];
            dot(cx + x, cy + y, c);
        }
}

static const unsigned short DIG[10] = { 0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF };   /* цифры 3 x 5 */

static void small_num(int cx, int cy, int v, int c)
{
    int d[6], n = 0;
    do { d[n++] = v % 10; v /= 10; } while (v);
    int x = cx - n * 2;
    while (n--) {
        for (int i = 0; i < 15; i++) if (DIG[d[n]] >> (14 - i) & 1) dot(x + i % 3, cy - 2 + i / 3, c);
        x += 4;
    }
}

static void draw_ghost_at(int cx, int cy, const struct ghost *q, int k)
{
    int how = q->st == EYES || q->st == ENTER ? 3 : !q->blue ? 0 : blue_t < 100 && (blue_t / 12 & 1) ? 2 : 1;   /* скоро кончится — мигает */
    picture(BEAST[k], k, cx, cy - (q->st != HOME && frame / 8 & 1), 5, 0, how);
}

/* Колобок катится: поворот — по пройденному пути */
static void draw_ball(int cx, int cy, int r, int turn) { picture(BALL, 0, cx, cy, r, dir == LEFT || dir == UP ? -turn : turn, 0); }

static int level_fruit(void) { return level > 8 ? 7 : level - 1; }
static const int FRUIT_PTS[8] = { 100, 300, 500, 700, 1000, 2000, 3000, 5000 };
static void draw_fruit(int cx, int cy)                      /* вишня, клубника, апельсин, яблоко, дыня... */
{
    static const unsigned char col[8] = { 196, 197, 214, 160, 112, 201, 226, 51 };
    int k = level_fruit();
    if (k == 0) {                                           /* вишенки — две */
        for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++)
            if (x * x + y * y <= 5) { dot(cx - 3 + x, cy + 2 + y, col[0]); dot(cx + 3 + x, cy + 3 + y, col[0]); }
        for (int i = 0; i < 4; i++) { dot(cx - 2 + i, cy - 1 - i, 130); dot(cx + 3 - i / 3, cy - i, 130); }
        return;
    }
    for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {
        int in = k == 1 ? (x < 0 ? -x : x) * 2 + y <= 6 && y >= -3 : x * x + y * y <= 17;
        if (in) dot(cx + x, cy + y, k == 1 && (x + y * 3) % 4 == 0 ? 226 : col[k]);
    }
    dot(cx, cy - 5, 34); dot(cx + 1, cy - 5, 34); dot(cx, cy - 4, 34); dot(cx + 2, cy - 6, 34);
}

static int off;                              /* сдвиг поля вправо (в меню — посередине окна) */
static void show(void)                                      /* в окно — только то, что изменилось */
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; ) {
            if (cur[y][x] == old[y][x]) { x++; continue; }
            int c = cur[y][x], n = x;
            while (n < W && cur[y][n] == c && old[y][n] != c) old[y][n++] = c;
            fill_rect(off + x, y, n - x, 1, c);
            x = n;
        }
}
static void forget(int x, int y, int w, int h)              /* тут рисовали буквами: перерисовать */
{
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) old[j][i] = 255;
}

static void num_text(int x, int y, int v, int c)
{
    char s[12]; int d[10], k = 0, n = 0;
    do { d[k++] = v % 10; v /= 10; } while (v);
    while (k) s[n++] = '0' + d[--k];
    s[n] = 0;
    draw_text(x, y, s, c);
}

static const char *mode_name(void) { return hard == 1 ? L("normal", "обычная") : hard ? L("hard", "трудная") : L("easy", "лёгкая"); }
static void panel(void)
{
    if (score > best && !two) best = score;
    int top = panel_old < 0 || lives != lives_old || level != level_old;
    if (score == panel_old && !top) return;
    if (top) {
        fill_rect(W, 0, 304 - W, 128, 0);
        fill_rect(0, H, W, 8, 0);
        draw_text(W + 8, 4, L("SCORE", "СЧЁТ"), 7);
        draw_text(W + 8, 30, L("BEST", "РЕКОРД"), 7);
        draw_text(W + 8, 56, L("LEVEL", "УРОВЕНЬ"), 7);
        num_text(W + 8, 66, level, 15);
        fill_rect(W, 80, 72, 14, 0);
        for (int i = 0; i < lives && i < 6; i++)            /* жизни — маленькие колобки */
            for (int y = -3; y <= 3; y++) for (int x = -3; x <= 3; x++)
                if (x * x + y * y <= 11) pixel(W + 12 + i * 10 + x, 86 + y, (y == -1 && (x == 1 || x == -1)) || (y == 1 && x > -2 && x < 2) ? 0 : rgb(255, 204, 51));
        draw_text(W + 8, 104, mode_name(), 3);
        draw_text(4, H, two ? L("Fox: WASD  P:pause  Q:menu", "Лиса: WASD  P-пауза  Q-меню") : L("Arrows  P:pause  Q:menu", "Стрелки  P-пауза  Q-меню"), 8);
    }
    fill_rect(W + 8, 14, 64, 8, 0); num_text(W + 8, 14, score, 15);
    fill_rect(W + 8, 40, 64, 8, 0); num_text(W + 8, 40, best, 14);
    panel_old = score; lives_old = lives; level_old = level;
}

/* надпись под домиком */
static void message(const char *s, int c)
{
    if (!s) { if (msg_on) forget(80, 72, 72, 8); msg_on = 0; return; }
    fill_rect(80, 72, 72, 8, 0);
    draw_text(116 - str_len(s) * 4, 72, s, c);
    for (int j = 72; j < 80; j++) for (int i = 80; i < 152; i++) old[j][i] = cur[j][i];   /* show() сюда не рисует */
    msg_on = 1;
}

/* ---------- лабиринт ---------- */
static int is_wall(int x, int y) { return x < 0 || y < 0 || x >= W || y >= H || map[y / 8][x / 8] == '#'; }
static int solid(int x, int y)                              /* стена тоньше клетки на 2 точки, углы круглые */
{
    for (int j = -2; j <= 2; j++) for (int i = -2; i <= 2; i++)
        if (i * i + j * j < 7 && !is_wall(x + i, y + j)) return 0;
    return 1;
}
static void build_walls(int line)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int c = 0;
            if (solid(x, y)) c = solid(x - 1, y) && solid(x + 1, y) && solid(x, y - 1) && solid(x, y + 1) ? C_FILL : line;
            if (map[y / 8][x / 8] == '=' && (y & 7) > 2 && (y & 7) < 5) c = rgb(204, 153, 51);
            wall[y][x] = c;
        }
}
static void recolor(int from, int to) { for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (wall[y][x] == from) wall[y][x] = to; }

/* Карта шагов: сколько клеток идти до (tx, ty) — волной от цели. По ней не заблудишься в петле */
static short home_map[CH][CW], fox_map[CH][CW];
static void steps_to(short m[CH][CW], int tx, int ty)
{
    static short q[CH * CW];
    int h = 0, t = 0;
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) m[y][x] = 9999;
    m[ty][tx] = 0; q[t++] = ty * CW + tx;
    while (h < t) {
        int x = q[h] % CW, y = q[h] / CW; h++;
        for (int d = 0; d < 4; d++) {
            int nx = (x + DX[d] + CW) % CW, ny = y + DY[d];
            if (ny < 0 || ny >= CH || m[ny][nx] < 9999) continue;
            char c = map[ny][nx];
            if (c == '#' || c == 'H' || c == '=') continue;
            m[ny][nx] = m[y][x] + 1; q[t++] = ny * CW + nx;
        }
    }
}

static void new_maze(void)
{
    dots = eaten = 0;
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) {
        char c = half[y][x < 15 ? x : 28 - x];
        if (c == '.' || c == 'o') dots++;
        map[y][x] = c;
    }
    build_walls(C_WALL);
    steps_to(home_map, 14, 5);
}

static void put_all(void)                                   /* все по местам: начало уровня или жизни */
{
    px = 14 * TILE; py = 11 * TILE; dir = LEFT; want = LEFT; mouth = 0;
    for (int i = 0; i < 4; i++) {
        g[i].x = (i == 2 ? 12 : i == 3 ? 16 : 14) * TILE;
        g[i].y = (i ? 7 : 5) * TILE;
        g[i].dir = i ? UP : LEFT;
        g[i].st = i ? HOME : WALK;
        g[i].wait = i * 150 - 100;                          /* выходят по одному: через 1, 4 и 7 секунд */
        g[i].blue = g[i].rev = 0;
    }
    blue_t = wave = wave_t = freeze = pop_t = fruit_t = 0;
    want2 = NONE;
    state = READY; st_t = 0;
}

static void new_game(void)
{
    struct hiscore t[5];
    best = !two && hiscore_load(hi_file(), t) > 0 ? t[0].score : 0;
    score = 0; lives = hard || two ? 3 : 5; level = 1; gave_life = 0; panel_old = -1;
    new_maze(); put_all();
}

/* ---------- ход игры ---------- */
static void add_score(int n)
{
    score += n;
    if (!gave_life && score >= 10000) { gave_life = 1; lives++; play("T240 L16 O5 C E G >C"); }
}
static int wrap(int c) { return (c + CW) % CW; }
static char at(int cx, int cy) { return cy < 0 || cy >= CH ? '#' : map[cy][wrap(cx)]; }
static int open_to(int cx, int cy, int d) { char c = at(cx + DX[d], cy + DY[d]); return d != NONE && c != '#' && c != '=' && c != 'H'; }
static void go(int *x, int *y, int d) { *x = (*x + DX[d] + LOOP) % LOOP; *y += DY[d]; }
static int centered(int x, int y) { return x % TILE == 0 && y % TILE == 0; }
static int iabs(int v) { return v < 0 ? -v : v; }

static void eat(int cx, int cy)
{
    char *c = &map[cy][cx];
    if (*c != '.' && *c != 'o') return;
    if (*c == 'o') {
        add_score(50);
        chain = 0;
        blue_t = level > 12 ? 50 : 350 - level * 25;        /* 6,5 секунды, дальше всё меньше */
        blue_t = blue_t * (5 - hard) / 4;                   /* легко — дольше, трудно — меньше */
        for (int i = 0; i < 4; i++) if (g[i].st < EYES) { g[i].blue = 1; g[i].rev = 1; }
        note(300, 40); note(500, 40);
    } else {
        add_score(10);
        if (music_busy() < 2) note(eaten & 1 ? 420 : 560, 30);
    }
    *c = ' ';
    eaten++;
    if (eaten == dots / 3 || eaten == dots * 2 / 3) fruit_t = 450;
    if (eaten == dots) { state = CLEAR; st_t = 0; music_stop(); }
}

static void move_pac(void)
{
    if (want != NONE && dir != NONE && want == (dir ^ 2)) dir = want;      /* назад — сразу */
    if (centered(px, py)) {
        int cx = px / TILE, cy = py / TILE;
        eat(cx, cy);
        if (want != dir && open_to(cx, cy, want)) dir = want;
        if (!open_to(cx, cy, dir)) return;                  /* упёрся */
    }
    go(&px, &py, dir);
}

static void ghost_turn(int i)                               /* зверь в центре клетки: куда дальше */
{
    static const int corner[4][2] = { { 27, 0 }, { 1, 0 }, { 27, 14 }, { 1, 14 } };
    struct ghost *q = &g[i];
    int cx = q->x / TILE, cy = q->y / TILE, pcx = wrap((px + TILE / 2) / TILE), pcy = (py + TILE / 2) / TILE;
    if (q->st == EYES && cx == 14 && cy == 5) { q->st = ENTER; q->dir = DOWN; return; }
    if (q->rev) { q->rev = 0; if (open_to(cx, cy, q->dir ^ 2)) { q->dir ^= 2; return; } }
    int tx = pcx, ty = pcy;
    int exact = q->st == EYES;
    if (exact) ;
    else if (!(wave & 1) && !(i == 0 && dots - eaten < 25)) { tx = corner[i][0]; ty = corner[i][1]; }   /* по углам */
    else if (i == 0 && hard) { exact = 1; steps_to(fox_map, pcx, pcy); }     /* Лиса хитрая: знает дорогу */
    else if (i == 1) { tx += 4 * DX[dir]; ty += 4 * DY[dir]; }
    else if (i == 2) { tx = 2 * (tx + 2 * DX[dir]) - g[0].x / TILE; ty = 2 * (ty + 2 * DY[dir]) - g[0].y / TILE; }
    else if (i == 3 && (cx - tx) * (cx - tx) + (cy - ty) * (cy - ty) < 50) { tx = corner[3][0]; ty = corner[3][1]; }
    int bd = -1, bl = 1 << 30;
    for (int d = 0; d < 4; d++) {
        if ((d == (q->dir ^ 2) && q->st != EYES) || !open_to(cx, cy, d)) continue;
        int dx = cx + DX[d] - tx, dy = cy + DY[d] - ty, l = q->blue ? rnd(1000) : exact ? (q->st == EYES ? home_map : fox_map)[cy + DY[d]][wrap(cx + DX[d])] : dx * dx + dy * dy;
        if (l < bl) { bl = l; bd = d; }
    }
    q->dir = bd >= 0 ? bd : q->dir ^ 2;
}

static void move_ghost(int i)
{
    struct ghost *q = &g[i];
    if (q->st == HOME) return;
    if (q->st == LEAVE) {                                   /* к середине домика и наверх, в дверь */
        if (q->x != 14 * TILE) q->dir = q->x < 14 * TILE ? RIGHT : LEFT;
        else if (q->y != 5 * TILE) q->dir = UP;
        else { q->st = WALK; q->dir = rnd(2) ? LEFT : RIGHT; q->rev = 0; }
    } else if (q->st == ENTER) {
        if (q->y == 7 * TILE) { q->st = LEAVE; return; }
    } else if (two && !i && q->st == WALK) {                /* Лиса второго игрока */
        if (want2 == (q->dir ^ 2)) q->dir = want2;
        if (centered(q->x, q->y)) {
            int cx = q->x / TILE, cy = q->y / TILE;
            if (open_to(cx, cy, want2)) q->dir = want2;
            if (!open_to(cx, cy, q->dir)) return;           /* упёрлась */
        }
    } else if (centered(q->x, q->y)) ghost_turn(i);
    go(&q->x, &q->y, q->dir);
}

static int ghost_speed(int i)
{
    struct ghost *q = &g[i];
    int s = (level < 8 ? 15 + level * 3 / 4 : 21) + (hard - 1) * 2;
    if (q->st == EYES || q->st == ENTER) return 40;
    if (q->st == LEAVE) return 10;
    if (q->y == 7 * TILE && (q->x < 3 * TILE || q->x > 25 * TILE)) return 9;    /* в туннеле — медленно */
    if (q->blue) return 10;
    return i == 0 && dots - eaten < 20 ? s + 1 : s;
}

static void lose(void)
{
    state = DYING; st_t = 0; music_stop();
    for (int f = 900; f > 150; f -= 60) note(f, 45);
}

static void touch(void)
{
    for (int i = 0; i < 4; i++) {
        struct ghost *q = &g[i];
        int dx = iabs(q->x - px);
        if (q->st > WALK || (dx > LOOP / 2 ? LOOP - dx : dx) + iabs(q->y - py) > 80) continue;
        if (!q->blue) { lose(); return; }
        pop_n = 200 << chain; if (chain < 3) chain++;
        add_score(pop_n);
        pop_x = q->x / 16 + 4; pop_y = q->y / 16 + 4; pop_t = freeze = 25;
        q->blue = q->rev = 0; q->st = EYES;
        music_stop(); for (int f = 300; f < 1300; f += 200) note(f, 25);
        return;
    }
}

static void play_step(void)
{
    static const int len[7] = { 250, 1000, 250, 1000, 200, 1000, 150 };   /* углы, погоня, углы... потом всегда погоня */
    if (freeze) { freeze--; return; }
    if (blue_t) { if (--blue_t == 0) for (int i = 0; i < 4; i++) g[i].blue = 0; }
    else if (wave < 7 && ++wave_t > len[wave]) { wave++; wave_t = 0; for (int i = 0; i < 4; i++) g[i].rev = 1; }
    if (fruit_t) fruit_t--;
    int ox = px, oy = py, sp = level < 5 ? 18 : 20;
    for (int n = 0; n < sp && state == PLAY; n++) move_pac();
    if (px != ox || py != oy) mouth++;
    if (state != PLAY) return;
    touch();
    for (int i = 0; i < 4 && state == PLAY && !freeze; i++) {
        if (g[i].st == HOME && --g[i].wait <= 0) g[i].st = LEAVE;
        for (int n = ghost_speed(i); n > 0; n--) move_ghost(i);
    }
    if (state == PLAY && !freeze) touch();
    if (fruit_t && iabs(px - 14 * TILE) + iabs(py - 9 * TILE) < 80) {
        fruit_t = 0; pop_n = FRUIT_PTS[level_fruit()]; add_score(pop_n);
        pop_x = 116; pop_y = 76; pop_t = 60;
        note(800, 40); note(1000, 40); note(1300, 60);
    }
}

static void scene_frame(void);
static void draw(void)
{
    if (state == SCENE) { scene_frame(); return; }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) cur[y][x] = wall[y][x];
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) {
        int cx = x * 8 + 4, cy = y * 8 + 4;
        if (map[y][x] == '.') { dot(cx, cy, C_DOT); dot(cx - 1, cy, C_DOT); dot(cx, cy - 1, C_DOT); dot(cx - 1, cy - 1, C_DOT); }
        if (map[y][x] == 'o' && (frame / 12 & 1 || state != PLAY))
            for (int j = -3; j < 3; j++) for (int i = -3; i < 3; i++)
                if ((i == -3 || i == 2) + (j == -3 || j == 2) < 2) dot(cx + i, cy + j, C_DOT);
    }
    if (fruit_t && state == PLAY) draw_fruit(116, 76);
    int hide = state == CLEAR && st_t > 50;
    if (!(freeze && pop_t) && state != OVER)
        for (int k = 0; k <= 1; k++) {                      /* в туннеле видно с обеих сторон */
            int r = state == DYING && st_t > 25 ? 5 - (st_t - 25) / 8 : 5;                      /* поймали — съели */
            if (r > 0) draw_ball(px / 16 + 4 - k * W, py / 16 + 4, r, state == READY || state == CLEAR ? 0 : mouth / 4);
        }
    if (!hide && state != OVER && !(state == DYING && st_t >= 25))
        for (int i = 3; i >= 0; i--) {
            if (freeze && pop_t && g[i].st == EYES && pop_x == g[i].x / 16 + 4 && pop_y == g[i].y / 16 + 4) continue;
            int bob = g[i].st == HOME && state == PLAY ? (frame / 10 & 1) : 0;
            for (int k = 0; k <= 1; k++) draw_ghost_at(g[i].x / 16 + 4 - k * W, g[i].y / 16 + 4 + bob, &g[i], i);
        }
    if (pop_t) small_num(pop_x, pop_y, pop_n, 11);
    if (msg_on) for (int j = 72; j < 80; j++) for (int i = 80; i < 152; i++) cur[j][i] = old[j][i];
    show();
    panel();
}

static void table(void)                                     /* конец игры: таблица рекордов или кто победил */
{
    message(0, 0);
    fill_rect(0, 0, W, 128, 0);
    if (two) {
        const char *s = lives > 0 ? L("KOLOBOK WINS!", "ПОБЕДИЛ КОЛОБОК!") : L("THE FOX WINS!", "ПОБЕДИЛА ЛИСА!");
        draw_text(116 - str_len(s) * 4, 24, s, 14);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) cur[y][x] = old[y][x] = 0;
        picture(lives > 0 ? BALL : BEAST[0], 0, 116, 66, 20, 0, 0);
        show();
    } else {
        int place = hiscore_add(hi_file(), score);
        draw_text(80, 8, L("GAME OVER", "КОНЕЦ ИГРЫ"), 12);
        hiscore_draw(hi_file(), 60, 28, place);
        if (ru) { fill_rect(60, 28, 96, 8, 0); draw_text(60, 28, L("", "РЕКОРДЫ"), 14); }
    }
    draw_text(28, 104, L("SPACE: again  Q: menu", "ПРОБЕЛ - ещё раз  Q - меню"), 11);
    forget(0, 0, W, H);
}

/* ---------- сценки после уровней: сказка про Колобка ---------- */
static void ground(void)                                    /* ночной лес: трава и ёлки */
{
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) cur[y][x] = y < 98 ? 0 : y == 98 ? rgb(51, 204, 51) : rgb(0, 102, 0);
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 30; j++) for (int x = -(j % 10 + j / 4) / 2; x <= (j % 10 + j / 4) / 2; x++) dot(14 + i * 41 + x, 68 + j, rgb(0, 51 + (i & 1) * 51, 0));
}
static void scene_frame(void)
{
    int n = level - 1, t = st_t;                            /* уровень уже пройден: сценка номер level - 1 */
    ground();
    int bx = t * 5 / 4 - 10;                                /* Колобок катится слева направо */
    dir = RIGHT;
    if (n == 0) {                                           /* избушка: от бабушки */
        for (int y = 0; y < 30; y++) for (int x = 0; x < 34; x++) dot(8 + x, 69 + y, y % 6 == 5 ? rgb(102, 51, 0) : rgb(153, 102, 51));
        for (int y = 0; y < 16; y++) for (int x = -y - 4; x <= y + 4; x++) dot(25 + x, 53 + y, rgb(153, 51, 0));
        for (int y = 0; y < 10; y++) for (int x = 0; x < 10; x++) dot(20 + x, 76 + y, x == 5 || y == 4 ? rgb(102, 51, 0) : 14);
        int hop = t < 60 ? t * (60 - t) / 45 : 0;           /* выпрыгнул из окошка */
        bx += 25;
        draw_ball(bx, 93 - (t < 60 ? 12 - t / 5 : 0) - hop, 5, t / 8);
    } else if (n < 4) {                                     /* Заяц, Волк, Медведь: гнался и отстал */
        static const signed char who[4] = { 0, 3, 1, 2 };
        int k = who[n], zx = t < 130 ? t * 5 / 4 - 40 : 122;
        draw_ball(bx, 93, 5, t / 8);
        picture(BEAST[k], k, zx, 93 - (t < 130 && t / 6 & 1 ? 3 : 0), 5, 0, 0);
        if (t > 130) for (int i = 0; i < 3; i++) dot(zx - 4 + i * 4, 84 - (t / 8 + i) % 3, 15);      /* устал */
    } else {                                                /* Лиса гналась — а Колобок съел большую крошку */
        if (t < 170) { draw_ball(bx + 10, 93, 5, t / 8); picture(BEAST[0], 0, bx - 26, 93 - (t / 6 & 1) * 2, 5, 0, 0); }
        else {
            int x = W + 10 - (t - 170) * 3 / 2;
            picture(BEAST[0], 0, x, 93 - (t / 4 & 1) * 3, 5, 0, 1);
            dir = LEFT;
            draw_ball(x + 44, 82, 16, t / 10);
        }
    }
    show();
    if (t == 2) {
        static const char *const en[5] = { "I rolled away from Grandma!", "...and away from the Hare!", "...and away from the Wolf!", "...and away from the Bear!", "The Fox? Now I chase HER!" };
        static const char *const rs[5] = { "Я от бабушки ушёл!", "Я от зайца ушёл!", "Я от волка ушёл!", "Я от медведя ушёл!", "А теперь я за Лисой!" };
        const char *s = L(en[n], rs[n]);
        draw_text(116 - str_len(s) * 4, 20, s, 14);
        play(n == 4 ? "T200 L16 O5 C C G G A A G8 F F E E D D C8" : "T180 L16 O4 G E G E F D F D E C E G >C8");
    }
}
static void scene_end(void) { fill_rect(0, 0, W, H, 0); forget(0, 0, W, H); new_maze(); put_all(); }

/* ---------- меню ---------- */
static int item = 2;
static void menu(int redraw)
{
    if (redraw) {
        static const int dy[3] = { 22, 34, 48 };
        char b[48];
        fill_rect(0, 0, 304, 128, 0);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) cur[y][x] = old[y][x] = 0;
        draw_text(152 - (ru ? 28 : 28), 6, L("KOLOBOK", "КОЛОБОК"), 14);
        for (int i = 0; i < 3; i++) {
            const char *a = i == 0 ? L("Difficulty: ", "Сложность: ") : i == 1 ? L("Players: ", "Игроков: ") : L("PLAY", "ИГРАТЬ"), *v = i == 0 ? mode_name() : i == 1 ? (two ? "2" : "1") : "";
            int n = 0;
            while (*a) b[n++] = *a++;
            if (i < 2) { b[n++] = '<'; b[n++] = ' '; }
            while (*v) b[n++] = *v++;
            if (i < 2) { b[n++] = ' '; b[n++] = '>'; }
            b[n] = 0;
            if (i == item) fill_rect(48, dy[i] - 2, 208, 12, rgb(0, 102, 51));
            draw_text(152 - n * 4, dy[i], b, i == item ? 15 : 7);
        }
        const char *h = two ? L("Player 1: Kolobok, arrows", "Игрок 1 - Колобок, стрелки") : L("Collect all the crumbs!", "Собери все крошки!");
        draw_text(152 - str_len(h) * 4, 64, h, 11);
        if (two) { h = L("Player 2: the Fox, W A S D", "Игрок 2 - Лиса, W A S D"); draw_text(152 - str_len(h) * 4, 74, h, rgb(255, 153, 51)); }
        h = L("Arrows, Enter: start, Q: quit", "Стрелки, Enter - начать, Q - выход");
        draw_text(152 - str_len(h) * 4, 119, h, 8);
    }
    for (int y = 86; y < 116; y++) for (int x = 0; x < W; x++) cur[y][x] = y == 108 ? rgb(0, 153, 51) : 0;
    int x = frame % 400 - 20;                               /* внизу катится Колобок, за ним — все четверо */
    dir = RIGHT;
    draw_ball(x, 102, 5, frame / 10);
    for (int i = 0; i < 4; i++) picture(BEAST[i], i, x - 30 - i * 16, 102 - ((frame / 6 + i) & 1) * 2, 5, 0, 0);
    off = 36; show(); off = 0;
}
static void to_menu(void) { state = MENU; music_stop(); menu(1); }
static void start_game(void)
{
    message(0, 0);
    fill_rect(0, 0, 304, 128, 0);
    forget(0, 0, W, H);
    new_game();
    play("T200 L16 O4 E G E G A G8 R E G E G D8 C8");
}

/* один шаг — 1/50 секунды */
static int step(void)                                       /* 1 — показали таблицу */
{
    frame++; st_t++;
    if (pop_t && state == PLAY) pop_t--;
    switch (state) {
    case READY:
        if (st_t == 2) message(L("READY!", "ГОТОВ?"), 14);
        if (st_t > 90) { message(0, 0); state = PLAY; }
        break;
    case PLAY: play_step(); break;
    case DYING:
        if (st_t < 90) break;
        if (--lives > 0) put_all();
        else { state = OVER; st_t = 0; }
        break;
    case CLEAR:
        if (st_t == 1) play("T220 L16 O5 C E G >C <G >C");
        if (st_t > 50 && st_t % 15 == 6) { int w = st_t / 15 & 1; recolor(w ? C_WALL : 15, w ? 15 : C_WALL); }   /* стены мигают */
        if (st_t <= 130) break;
        if (two && level == 2) { table(); return 1; }       /* вдвоём: два уровня — и Колобок победил */
        if (!two && level <= 5) { state = SCENE; st_t = 0; }
        level++;
        if (state != SCENE) { new_maze(); put_all(); }
        else { level--; message(0, 0); }
        break;
    case SCENE:
        if (st_t > (level == 5 ? 400 : 220)) { level++; scene_end(); }
        break;
    case OVER:
        if (st_t == 1) { play("T140 L8 O3 G E C"); message(L("GAME OVER", "КОНЕЦ"), 12); }
        if (st_t == 90) { table(); return 1; }
        break;
    }
    return 0;
}

int main(const char *args)
{
    (void)args;
    ru = sys(46, 0, 0, 0) == 1;
    if (!in_window()) { puts(L("Kolobok needs a window: Runix > Games, or in Terminal: win kolobok\n", "Колобку нужно окно: Runix > Игры")); return 1; }
    big_window();
    clear();
    C_WALL = rgb(51, 153, 51); C_FILL = rgb(0, 51, 0); C_DOT = rgb(255, 204, 153); C_BLUE = rgb(0, 102, 255);
    C_G[0] = rgb(255, 102, 0); C_G[1] = rgb(153, 153, 153); C_G[2] = rgb(153, 102, 51); C_G[3] = rgb(255, 255, 255);
    C_B[0] = rgb(102, 51, 0); C_B[1] = rgb(204, 204, 204); C_B[2] = rgb(204, 153, 102); C_B[3] = rgb(204, 204, 204);
    rnd_seed = ticks();
    to_menu();
    int shown = 0, last = ticks();
    for (;;) {
        /* WASD и стрелки — по тому, что держат: два игрока не мешают друг другу, и раскладка не важна */
        static const unsigned char sc[8] = { HELD_W, HELD_A, 0x1F, HELD_D, HELD_UP, HELD_LEFT, HELD_DOWN, HELD_RIGHT };
        static unsigned char was[8];
        for (int i = 0; i < 8; i++) {
            int h = key_held(sc[i]) > 0;
            if (h && !was[i]) { if (two && i < 4) want2 = i; else want = i & 3; }
            was[i] = h;
        }
        while (key_ready()) {
            int k = getkey();
            if (k >= 'A' && k <= 'Z') k += 32;
            if (ru && k > 0x80) { const char *a = L("", "йЙзЗ"); if (k == (unsigned char)a[0] || k == (unsigned char)a[1]) k = 'q'; else if (k == (unsigned char)a[2] || k == (unsigned char)a[3]) k = 'p'; }
            int d = k == KEY_UP ? UP : k == KEY_LEFT ? LEFT : k == KEY_DOWN ? DOWN : k == KEY_RIGHT ? RIGHT : NONE;
            if (state == MENU) {
                if (k == 'q' || k == KEY_ESC) return 0;
                if (d == UP) item = (item + 2) % 3;
                if (d == DOWN) item = (item + 1) % 3;
                if (item == 0 && (d == LEFT || d == RIGHT)) hard = (hard + (d == RIGHT ? 1 : 2)) % 3;
                if (item == 1 && (d == LEFT || d == RIGHT)) two ^= 1;
                if (k == '\n' || k == ' ') { shown = 0; start_game(); last = ticks(); break; }
                menu(1);
                continue;
            }
            if (k == 'q' || k == KEY_ESC) { shown = 0; to_menu(); break; }
            if (state == SCENE && st_t > 10) { level++; scene_end(); music_stop(); break; }   /* любая клавиша — дальше */
            if (d != NONE) want = d;
            if (k == 'p' && state == PLAY) { state = PAUSE; draw(); message(L("PAUSE", "ПАУЗА"), 14); }
            else if (state == PAUSE) { state = PLAY; message(0, 0); }
            if (shown && (k == ' ' || k == '\n')) { shown = 0; start_game(); last = ticks(); }
        }
        int now = ticks(), n = (now - last) / 2;            /* ход часов, а не кадров: на медленном компьютере скорость та же */
        last += n * 2;
        if (n > 5) n = 5;
        if (state == MENU) { frame += n; if (n) menu(0); }
        else if (!shown && state != PAUSE && n) {
            while (n-- && !shown) shown = step();
            if (!shown) draw();
        }
        sleep_ms(10);
    }
}
