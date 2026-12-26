/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* tanks — "Танки": вид сверху. Защищай свой штаб (башню внизу) от
   вражеских танков. Кирпичные стены пуля разбивает, сталь — нет,
   через воду не проехать, в кустах танк не видно.
   Враги: серые (обычные), голубые (быстрые), красные (броня — 3 попадания).
   Уничтожил красного — враги замирают на 5 секунд.
   Стрелки (WASD) — ехать, пробел — стрелять, P — пауза, Q — выход.
   Карта — клетки 4x4 точки (76 x 28): так стену можно пробить кусочком.
   Уровни строятся сами из номера уровня (одинаково каждый раз). Рекорды — /var/tanks.hi */
#include "app.h"
RUNIX_WINDOW_APP;

#define W 304
#define H 112                                /* поле; ниже — строка счёта */
#define CW 76
#define CH 28
#define MAXT 6                               /* 0 — игрок, 1..5 — враги */
#define HELD_S 0x1F

enum { EMPTY, BRICK, STEEL, WATER, BUSH };
static unsigned char map[CH][CW];
static int level, lives, score, over, paused, left_to_spawn, spawn_t, freeze_t, hq_dead, done_t, frame;
static int hqx = 148, hqy = 104;
static int tap_dir, tap_t;                   /* стрелку нажали и отпустили (без удержания) */             /* штаб 8x8 */

struct tank { int on, x, y, dir, kind, hp, cool, shield, turn_t, bx, by, bdir, bon; };
static struct tank t[MAXT];
static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };   /* вверх, вправо, вниз, влево */

static int num(char *s, int n, int v) { int d[10], k = 0; do { d[k++] = v % 10; v /= 10; } while (v); while (k) s[n++] = '0' + d[--k]; return n; }
static int add(char *s, int n, const char *x) { while (*x) s[n++] = *x++; return n; }

/* ---------- уровень: блоки 8x8, зеркально слева и справа ---------- */
static unsigned lseed;
static int lr(int n) { lseed = lseed * 1103515245 + 12345; return (lseed >> 16) % n; }
static void block(int bx, int by, int what)  /* блок 2x2 клетки */
{
    for (int y = by * 2; y < by * 2 + 2; y++)
        for (int x = bx * 2; x < bx * 2 + 2; x++)
            if (x >= 0 && x < CW && y >= 0 && y < CH) map[y][x] = what;
}
static void make_level(int n)
{
    for (int y = 0; y < CH; y++) for (int x = 0; x < CW; x++) map[y][x] = EMPTY;
    lseed = 7919u * (n + 1);
    int walls = 18 + n * 5, steel = 2 + n, water = n ? 2 + n : 0, bush = 4 + n;
    for (int i = 0; i < walls; i++) {        /* стены: отрезки кирпича */
        int bx = lr(19), by = 2 + lr(10), len = 1 + lr(4), vert = lr(2);
        for (int k = 0; k < len; k++) { block(bx + (vert ? 0 : k), by + (vert ? k : 0), BRICK); block(37 - bx - (vert ? 0 : k), by + (vert ? k : 0), BRICK); }
    }
    for (int i = 0; i < steel; i++) { int bx = lr(19), by = 3 + lr(8); block(bx, by, STEEL); block(37 - bx, by, STEEL); }
    for (int i = 0; i < water; i++) { int bx = 2 + lr(15), by = 4 + lr(6); block(bx, by, WATER); block(bx + 1, by, WATER); block(37 - bx, by, WATER); block(36 - bx, by, WATER); }
    for (int i = 0; i < bush; i++) { int bx = lr(19), by = 2 + lr(10); block(bx, by, BUSH); block(bx, by + 1, BUSH); block(37 - bx, by, BUSH); block(37 - bx, by + 1, BUSH); }
    for (int y = 0; y < 4; y++) for (int x = 0; x < CW; x++) map[y][x] = EMPTY;            /* верх — место врагов */
    for (int y = 22; y < CH; y++) for (int x = 24; x < 52; x++) map[y][x] = EMPTY;         /* низ — игрок и штаб */
    for (int y = 24; y < CH; y++) for (int x = 35; x < 41; x++) map[y][x] = BRICK;        /* стенка вокруг штаба */
    for (int y = 26; y < CH; y++) for (int x = 37; x < 39; x++) map[y][x] = EMPTY;
}

/* ---------- столкновения ---------- */
static int cell_block(int x, int y) { if (x < 0 || y < 0 || x >= CW || y >= CH) return 1; int c = map[y][x]; return c == BRICK || c == STEEL || c == WATER; }
static int overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) { return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah; }
static int free_at(int i, int x, int y)
{
    if (x < 0 || y < 0 || x + 8 > W || y + 8 > H) return 0;
    for (int cy = y / 4; cy <= (y + 7) / 4; cy++) for (int cx = x / 4; cx <= (x + 7) / 4; cx++) if (cell_block(cx, cy)) return 0;
    if (!hq_dead && overlap(x, y, 8, 8, hqx, hqy, 8, 8)) return 0;
    for (int k = 0; k < MAXT; k++) if (k != i && t[k].on && overlap(x, y, 8, 8, t[k].x, t[k].y, 8, 8)) return 0;
    return 1;
}

static void put_player(void)
{
    struct tank *p = &t[0];
    p->on = 1; p->x = 116; p->y = 104; p->dir = 0; p->kind = 0; p->hp = 1; p->cool = 0; p->shield = 100; p->bon = 0;
}
static void start_level(int n)
{
    level = n;
    make_level(n);
    for (int i = 0; i < MAXT; i++) t[i].on = t[i].bon = 0;
    put_player();
    left_to_spawn = 10 + n * 4; spawn_t = 20; freeze_t = 0; hq_dead = 0; done_t = 0;
}
static void reset(void) { lives = 3; score = 0; over = 0; paused = 0; start_level(0); }

static void spawn(void)
{
    static const int sx[3] = { 0, 148, 296 };
    int k = 1;
    while (k < MAXT && t[k].on) k++;
    if (k >= MAXT) return;
    int busy = 0;
    for (int tries = 0; tries < 3; tries++) {
        int x = sx[(frame / 7 + tries) % 3];
        if (!free_at(k, x, 0)) { busy++; continue; }
        struct tank *e = &t[k];
        int r = rnd(10);
        e->kind = level >= 1 && r < 3 ? 2 : level >= 2 && r < 5 ? 3 : r < 6 ? 1 : 2;   /* 1 обычный, 2 быстрый, 3 броня */
        if (level == 0 && e->kind == 3) e->kind = 1;
        e->on = 1; e->x = x; e->y = 0; e->dir = 2; e->hp = e->kind == 3 ? 3 : 1; e->cool = 30; e->shield = 0; e->turn_t = 20 + rnd(40); e->bon = 0;
        left_to_spawn--;
        return;
    }
    (void)busy;
}

static void fire(struct tank *k)
{
    if (k->bon || k->cool) return;
    k->bon = 1; k->bdir = k->dir;
    k->bx = k->x + 3 + DX[k->dir] * 4; k->by = k->y + 3 + DY[k->dir] * 4;
    k->cool = k == &t[0] ? 8 : 25;
    if (k == &t[0]) note(220, 20);
}

static void move(int i, int dir)
{
    struct tank *k = &t[i];
    if (k->dir != dir) {                     /* поворот: подровнять к сетке 4 точки — легче проезжать в проходы */
        if ((k->dir & 1) != (dir & 1)) { if (dir & 1) k->y = (k->y + 2) / 4 * 4; else k->x = (k->x + 2) / 4 * 4; }
        k->dir = dir;
    }
    int nx = k->x + DX[dir], ny = k->y + DY[dir];
    if (free_at(i, nx, ny)) { k->x = nx; k->y = ny; }
}

static void boom(int x, int y) { (void)x; (void)y; note(90, 40); }

static void hit_tank(int i, int from_player)
{
    struct tank *k = &t[i];
    if (k->shield) return;
    if (--k->hp > 0) { note(600, 20); return; }
    k->on = 0;
    boom(k->x, k->y);
    if (i == 0) {
        if (--lives <= 0) { over = 1; hiscore_add("/var/tanks.hi", score); play("T160 L8 O3 E D C"); }
        else put_player();
    } else if (from_player) {
        score += k->kind == 3 ? 300 : k->kind == 2 ? 200 : 100;
        if (k->kind == 3) { freeze_t = 160; play("T240 L16 O5 C G"); }
    }
}

static void bullets(void)
{
    for (int i = 0; i < MAXT; i++) {
        struct tank *k = &t[i];
        if (!k->bon) continue;
        for (int s = 0; s < 3 && k->bon; s++) {
            k->bx += DX[k->bdir]; k->by += DY[k->bdir];
            int x = k->bx, y = k->by;
            if (x < 0 || y < 0 || x + 2 > W || y + 2 > H) { k->bon = 0; break; }
            /* стена: передний край пули, по ширине захватываем клетки x-1..x+2 — дыра 8 точек, как танк */
            int hitw = 0;
            int fx = k->bdir == 3 ? x : x + 1, fy = k->bdir == 0 ? y : y + 1;
            int c0, c1, r0, r1;
            if (k->bdir & 1) { c0 = c1 = fx / 4; r0 = (y - 1) / 4; r1 = (y + 2) / 4; }
            else { r0 = r1 = fy / 4; c0 = (x - 1) / 4; c1 = (x + 2) / 4; }
            for (int py = r0; py <= r1; py++)
                for (int px = c0; px <= c1; px++) {
                    if (px < 0 || py < 0 || px >= CW || py >= CH) continue;
                    if (map[py][px] == BRICK) { map[py][px] = EMPTY; hitw = 1; }
                    else if (map[py][px] == STEEL) hitw = 1;
                }
            if (hitw) { k->bon = 0; if (i == 0) note(140, 15); break; }
            if (!hq_dead && overlap(x, y, 2, 2, hqx, hqy, 8, 8)) { k->bon = 0; hq_dead = 1; over = 1; hiscore_add("/var/tanks.hi", score); play("T120 L4 O2 C <G <C"); break; }
            for (int j = 0; j < MAXT; j++) {
                if (j == i || !t[j].on) continue;
                if ((i == 0) == (j == 0)) {      /* свои своих не бьют, но пули сталкиваются */
                    if (t[j].bon && overlap(x, y, 2, 2, t[j].bx, t[j].by, 2, 2)) { t[j].bon = 0; k->bon = 0; }
                    continue;
                }
                if (overlap(x, y, 2, 2, t[j].x, t[j].y, 8, 8)) { k->bon = 0; hit_tank(j, i == 0); break; }
                if (t[j].bon && overlap(x, y, 2, 2, t[j].bx - 1, t[j].by - 1, 4, 4)) { t[j].bon = 0; k->bon = 0; break; }
            }
        }
    }
}

static void enemies(void)
{
    for (int i = 1; i < MAXT; i++) {
        struct tank *e = &t[i];
        if (!e->on) continue;
        if (e->cool) e->cool--;
        if (freeze_t) continue;
        int steps = e->kind == 2 ? 2 : (frame & 1);   /* быстрый — 2 точки за ход, остальные — 1 через ход */
        for (int s = 0; s < steps; s++) {
            int ox = e->x, oy = e->y;
            move(i, e->dir);
            if ((e->x == ox && e->y == oy) || --e->turn_t <= 0) {   /* упёрся или пора — новое направление */
                int r = rnd(8), d;
                if (r < 3) d = 2;                                   /* чаще — вниз, к штабу */
                else if (r < 5) d = t[0].on ? (t[0].x > e->x ? 1 : 3) : (hqx > e->x ? 1 : 3);   /* к игроку или штабу */
                else d = rnd(4);
                if (e->x == ox && e->y == oy && rnd(3) == 0) fire(e);   /* упёрся в стену — пробить */
                e->dir = d; e->turn_t = 20 + rnd(60);
            }
        }
        int ax = t[0].on && (t[0].x / 8 == e->x / 8 || t[0].y / 8 == e->y / 8);   /* игрок на одной линии — стрелять чаще */
        if (rnd(ax ? 12 : 40) == 0) fire(e);
    }
}

static void step(void)
{
    frame++;
    struct tank *p = &t[0];
    if (p->cool) p->cool--;
    if (p->shield) p->shield--;
    if (freeze_t) freeze_t--;
    bullets();
    enemies();
    if (left_to_spawn > 0 && --spawn_t <= 0) { spawn(); spawn_t = 70 - level * 8; }
    int alive = 0;
    for (int i = 1; i < MAXT; i++) alive += t[i].on;
    if (!left_to_spawn && !alive && !over) {   /* всех победил — следующий уровень */
        if (!done_t) { done_t = 60; score += 1000; play("T180 L8 O4 C E G >C"); }
        else if (--done_t == 0) start_level(level + 1);
    }
}

/* ---------- рисование ---------- */
static void draw_tank(struct tank *k, int col, int dark)
{
    int x = k->x, y = k->y;
    if (k->shield && (frame / 2) & 1) { fill_rect(x - 1, y - 1, 10, 10, 15); }
    if (k->dir & 1) { fill_rect(x, y, 8, 2, dark); fill_rect(x, y + 6, 8, 2, dark); fill_rect(x, y + 2, 8, 4, col); }   /* гусеницы вдоль движения */
    else { fill_rect(x, y, 2, 8, dark); fill_rect(x + 6, y, 2, 8, dark); fill_rect(x + 2, y, 4, 8, col); }
    if (((k->x + k->y) / 2) & 1) {           /* звенья гусениц "бегут" */
        if (k->dir & 1) { fill_rect(x + 2, y, 1, 2, 0); fill_rect(x + 5, y + 6, 1, 2, 0); }
        else { fill_rect(x, y + 2, 2, 1, 0); fill_rect(x + 6, y + 5, 2, 1, 0); }
    }
    fill_rect(x + 2, y + 2, 4, 4, dark);     /* башня */
    fill_rect(x + 3, y + 3, 2, 2, col);
    if (k->dir == 0) fill_rect(x + 3, y - 1, 2, 4, dark);   /* пушка */
    if (k->dir == 2) fill_rect(x + 3, y + 5, 2, 4, dark);
    if (k->dir == 1) fill_rect(x + 5, y + 3, 4, 2, dark);
    if (k->dir == 3) fill_rect(x - 1, y + 3, 4, 2, dark);
}

static void draw(void)
{
    fill_rect(0, 0, W, H, rgb(40, 50, 35));
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            int c = map[y][x], px = x * 4, py = y * 4;
            if (c == BRICK) {
                fill_rect(px, py, 4, 4, rgb(190, 80, 40));
                fill_rect(px, py + ((x + y) & 1 ? 1 : 3), 4, 1, rgb(110, 50, 30));   /* швы кладки */
            } else if (c == STEEL) {
                fill_rect(px, py, 4, 4, grey(16)); fill_rect(px, py, 3, 1, grey(22)); fill_rect(px, py, 1, 3, grey(22));
            } else if (c == WATER) {
                fill_rect(px, py, 4, 4, rgb(30, 80, 200));
                if (((x + y + frame / 8) & 3) == 0) fill_rect(px + 1, py + 1, 2, 1, rgb(120, 170, 255));
            }
        }
    /* штаб: башня с флагом */
    if (!hq_dead) {
        fill_rect(hqx + 1, hqy + 3, 6, 5, grey(12)); fill_rect(hqx + 1, hqy + 2, 1, 1, grey(12)); fill_rect(hqx + 3, hqy + 2, 2, 1, grey(12)); fill_rect(hqx + 6, hqy + 2, 1, 1, grey(12));
        fill_rect(hqx + 3, hqy + 5, 2, 3, 0);
        fill_rect(hqx + 4, hqy - 2, 1, 4, 15); fill_rect(hqx + 5, hqy - 2, 3, 2, rgb(60, 200, 80));
    } else { fill_rect(hqx, hqy + 4, 8, 4, grey(6)); fill_rect(hqx + 2, hqy + 3, 3, 1, grey(8)); }
    for (int i = 0; i < MAXT; i++) {
        struct tank *k = &t[i];
        if (!k->on) continue;
        if (i == 0) draw_tank(k, rgb(230, 200, 40), rgb(130, 110, 20));
        else if (k->kind == 2) draw_tank(k, rgb(80, 200, 220), rgb(30, 100, 120));
        else if (k->kind == 3) draw_tank(k, k->hp == 3 ? rgb(230, 60, 50) : k->hp == 2 ? rgb(230, 130, 60) : rgb(230, 200, 120), rgb(120, 30, 20));
        else draw_tank(k, grey(17), grey(8));
    }
    for (int i = 0; i < MAXT; i++) if (t[i].bon) fill_rect(t[i].bx, t[i].by, 2, 2, i ? rgb(255, 120, 80) : 15);
    for (int y = 0; y < CH; y++)               /* кусты — поверх танков */
        for (int x = 0; x < CW; x++)
            if (map[y][x] == BUSH) { fill_rect(x * 4, y * 4, 4, 4, rgb(40, 140, 50)); fill_rect(x * 4 + ((x + y) & 1) * 2, y * 4 + 1, 2, 2, rgb(90, 200, 80)); }
    /* строка внизу */
    fill_rect(0, H, W, 16, grey(4));
    char s[80];
    int m = 0;
    m = add(s, m, "Score "); m = num(s, m, score);
    m = add(s, m, "  Lives "); m = num(s, m, lives);
    m = add(s, m, "  Level "); m = num(s, m, level + 1);
    m = add(s, m, "  Foes "); { int alive = 0; for (int i = 1; i < MAXT; i++) alive += t[i].on; m = num(s, m, left_to_spawn + alive); }
    s[m] = 0;
    draw_text(4, H + 4, s, 15);
    if (freeze_t) draw_text(W / 2 - 28, 40, "FREEZE!", 11);
    if (done_t) draw_text(W / 2 - 44, 40, "LEVEL DONE!", 14);
    if (paused) draw_text(W / 2 - 24, 50, "PAUSE", 14);
    if (frame < 60 && !over) draw_text(W / 2 - 92, 50, "Arrows move, Space fire", 15);
    if (over) {
        fill_rect(W / 2 - 70, 14, 140, 82, rgb(0, 0, 60));
        draw_text(W / 2 - 64, 18, hq_dead ? "HEADQUARTERS LOST!" : "GAME OVER", 12);
        hiscore_draw("/var/tanks.hi", W / 2 - 60, 30, 0);
        draw_text(W / 2 - 64, 86, "Space: play again", 15);
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("tanks works in a RuniDesk window: win tanks\n"); return 0; }
    rnd_seed = ticks();
    reset();
    for (;;) {
        int fire_now = 0;
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) { music_stop(); return 0; }
            if (over) { if (k == ' ') reset(); continue; }
            if (k == 'p' || k == 'P') paused = !paused;
            if (k == ' ') fire_now = 1;
            int d = k == KEY_UP || k == 'w' || k == 'W' ? 0 : k == KEY_RIGHT || k == 'd' || k == 'D' ? 1 : k == KEY_DOWN || k == 's' || k == 'S' ? 2 : k == KEY_LEFT || k == 'a' || k == 'A' ? 3 : -1;
            if (d >= 0) { tap_dir = d; tap_t = 8; }      /* короткое нажатие — проехать немного */
        }
        if (!over && !paused) {
            struct tank *p = &t[0];
            if (p->on) {
                int u = key_held(HELD_UP) || key_held(HELD_W), d = key_held(HELD_DOWN) || key_held(HELD_S);
                int l = key_held(HELD_LEFT) || key_held(HELD_A), r = key_held(HELD_RIGHT) || key_held(HELD_D);
                int dir = u ? 0 : d ? 2 : l ? 3 : r ? 1 : -1;
                if (dir < 0 && tap_t) dir = tap_dir;
                if (tap_t) tap_t--;
                if (dir >= 0) move(0, dir);
                if (fire_now || key_held(HELD_SPACE)) fire(p);
            }
            step();
        }
        draw();
        sleep_ms(30);
    }
}
