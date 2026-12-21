/* ruinst: 1.0 | Games for two: racing (split screen), tanks, light cycles. Two gamepads or one keyboard */
/* duo — игры на двоих (Runix 3.3).
   Игрок 1: стрелки + Enter (или первый джойстик).
   Игрок 2: W A S D + пробел (или второй джойстик — Runix сам даёт ему эти клавиши).
   Esc — выход в меню.
     1. Гонки — экран разделён: сверху игрок 1, снизу игрок 2. Трасса у
        обоих одинаковая. Объезжай машины; 3 жизни; кто продержится дольше.
     2. Танки — одна арена: стреляй во второго, прячься за стенами. 3 попадания.
     3. Мотоциклы — за каждым остаётся след. Кто врежется — проиграл раунд.  */
#include "../prog/app.h"

#define SW 80
#define SH 25
static unsigned short scr[SH][SW], shown[SH][SW];       /* символ | цвет << 8 */

static void cell(int x, int y, int ch, int a) { if (x >= 0 && y >= 0 && x < SW && y < SH) scr[y][x] = (unsigned char)ch | a << 8; }
static void str(int x, int y, const char *s, int a) { while (*s) cell(x++, y, *s++, a); }
static void fill(int a) { for (int y = 0; y < SH; y++) for (int x = 0; x < SW; x++) scr[y][x] = ' ' | a << 8; }
static void flush(void)                                 /* рисуем только то, что изменилось */
{
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++)
            if (scr[y][x] != shown[y][x]) { shown[y][x] = scr[y][x]; put_at(x, y, (char)(scr[y][x] & 0xFF), scr[y][x] >> 8); }
}
static void forget(void) { for (int y = 0; y < SH; y++) for (int x = 0; x < SW; x++) shown[y][x] = 0xFFFF; }
static int num(char *s, int v) { char d[10]; int k = 0, n = 0; do { d[k++] = '0' + v % 10; v /= 10; } while (v); while (k) s[n++] = d[--k]; s[n] = 0; return n; }

/* клавиша -> игрок (1/2) и что: 0-3 направление (вверх, вниз, влево, вправо), 4 огонь, 5 выход */
static int decode(int k, int *who)
{
    *who = 1;
    if (k == KEY_UP) return 0;
    if (k == KEY_DOWN) return 1;
    if (k == KEY_LEFT) return 2;
    if (k == KEY_RIGHT) return 3;
    if (k == '\n' || k == '\r') return 4;
    if (k == KEY_ESC || k == 'q' || k == 'Q') return 5;
    *who = 2;
    if (k == 'w' || k == 'W') return 0;
    if (k == 's' || k == 'S') return 1;
    if (k == 'a' || k == 'A') return 2;
    if (k == 'd' || k == 'D') return 3;
    if (k == ' ' || k == 'f' || k == 'F') return 4;
    return -1;
}
static const int DX[4] = { 0, 0, -1, 1 }, DY[4] = { -1, 1, 0, 0 };

/* итог раунда: кто выиграл (0 — ничья), ждём Enter/пробел, Esc — выход */
static int result(const char *game, int winner, int s1, int s2)
{
    char b[60], n[12];
    for (int y = 9; y < 15; y++) for (int x = 20; x < 60; x++) cell(x, y, ' ', 0x1F);
    str(22, 10, game, 0x1E);
    str(22, 11, winner == 1 ? "Player 1 (yellow) wins!" : winner == 2 ? "Player 2 (cyan) wins!" : "Draw!", 0x1F);
    int m = 0;
    const char *t = "Score  ";
    while (*t) b[m++] = *t++;
    num(n, s1); for (char *p = n; *p; ) b[m++] = *p++;
    b[m++] = ' '; b[m++] = ':'; b[m++] = ' ';
    num(n, s2); for (char *p = n; *p; ) b[m++] = *p++;
    b[m] = 0;
    str(22, 12, b, 0x1F);
    str(22, 13, "Enter/Space - again, Esc - menu", 0x17);
    flush();
    if (winner) play(winner == 1 ? "T180 L8 O4 C E G O5 C" : "T180 L8 O4 E G B O5 E");
    while (key_ready()) getkey();
    sleep_ms(400);
    while (key_ready()) getkey();
    for (;;) {
        int k = getkey();
        if (k == '\n' || k == '\r' || k == ' ') return 1;
        if (k == KEY_ESC || k == 'q' || k == 'Q' || k == '\t') return 0;
    }
}

/* ---------------- 1. Гонки: экран пополам ---------------- */
#define LANES 3
#define RL 22                                   /* дорога: длина видимой части обрезается шириной экрана */
static unsigned char track[512];                /* машина на полосе: бит полосы, 0 — пусто */
static void race_half(int top, int lane, int pos, int lives, int crash, int dist, int col, const char *name)
{
    int y0 = top;                               /* строки y0..y0+10: обочина, 3 полосы по 3 строки, обочина */
    for (int x = 0; x < SW; x++) {
        cell(x, y0, (x + pos) % 4 < 2 ? CH_UPPER : ' ', 0x2A);         /* трава с полосками — видно скорость */
        cell(x, y0 + 10, (x + pos) % 4 < 2 ? CH_LOWER : ' ', 0x2A);
        for (int r = 1; r < 10; r++) cell(x, y0 + r, ' ', 0x08);
        if ((x + pos) % 8 < 4) { cell(x, y0 + 3, '-', 0x0F); cell(x, y0 + 6, '-', 0x0F); }   /* разметка */
    }
    for (int x = 0; x < SW; x++) {              /* встречные машины */
        int t = track[(pos + x) & 511];
        for (int l = 0; l < LANES; l++)
            if (t & 1 << l) { cell(x, y0 + 1 + l * 3 + 1, CH_BLOCK, 0x0C); cell(x + 1, y0 + 1 + l * 3 + 1, CH_BLOCK, 0x0C); cell(x, y0 + 1 + l * 3, CH_LOWER, 0x0C); cell(x, y0 + 1 + l * 3 + 2, CH_UPPER, 0x0C); }
    }
    if (lives > 0 && (!crash || crash % 4 < 2)) {
        int cy = y0 + 1 + lane * 3;
        str(4, cy, "\x1C\x1C\x1C\x1C", col); str(4, cy + 1, "\xDB\xDB\xDB\xDB\xDB\x10", col); str(4, cy + 2, "\x1D\x1D\x1D\x1D", col);
    }
    char b[60], n[12];
    int m = 0;
    for (const char *t = name; *t; ) b[m++] = *t++;
    for (const char *t = "  lives "; *t; ) b[m++] = *t++;
    b[m++] = '0' + (lives > 0 ? lives : 0);
    for (const char *t = "  distance "; *t; ) b[m++] = *t++;
    num(n, dist); for (char *p = n; *p; ) b[m++] = *p++;
    b[m] = 0;
    str(1, y0 + 11, b, col & 0x0F);
}
static int race(int *s1, int *s2)
{
    for (int i = 0; i < 512; i++) track[i] = 0;
    for (int i = 60; i < 512; i += 6 + rnd(6)) { track[i] = 1 << rnd(3); if (rnd(4) == 0) track[i] |= 1 << rnd(3); if (track[i] == 7) track[i] = 5; }
    int lane[3] = { 0, 1, 1 }, lives[3] = { 0, 3, 3 }, crash[3] = { 0, 0, 0 }, dist[3] = { 0, 0, 0 };
    int pos[3] = { 0, 0, 0 }, delay = 70, t = 0;
    fill(0x07);
    forget();
    for (;;) {
        while (key_ready()) {
            int who, a = decode(getkey(), &who);
            if (a == 5) return 0;
            if (a == 0 && lane[who] > 0) lane[who]--;
            if (a == 1 && lane[who] < 2) lane[who]++;
        }
        for (int p = 1; p <= 2; p++) {
            if (lives[p] <= 0) continue;
            if (crash[p]) { crash[p]--; continue; }
            pos[p]++; dist[p]++;
            int t2 = track[(pos[p] + 5) & 511];                    /* машина у нашего бампера */
            if (t2 & 1 << lane[p]) { lives[p]--; crash[p] = 20; track[(pos[p] + 5) & 511] &= ~(1 << lane[p]); note(p == 1 ? 110 : 90, 120); }
        }
        if (++t % 120 == 0 && delay > 30) delay -= 5;            /* быстрее и быстрее */
        fill(0x07);
        race_half(0, lane[1], pos[1], lives[1], crash[1], dist[1], 0x0E, "PLAYER 1 (arrows)");
        race_half(13, lane[2], pos[2], lives[2], crash[2], dist[2], 0x0B, "PLAYER 2 (W/S)");
        str(60, 24, "Esc - menu", 0x08);
        flush();
        if (lives[1] <= 0 || lives[2] <= 0) {
            sleep_ms(500);
            int w = lives[1] > 0 ? 1 : lives[2] > 0 ? 2 : (dist[1] > dist[2] ? 1 : dist[2] > dist[1] ? 2 : 0);
            if (w == 1) (*s1)++; else if (w == 2) (*s2)++;
            return result("RACING", w, *s1, *s2);
        }
        sleep_ms(delay);
    }
}

/* ---------------- 2. Танки ---------------- */
#define AW 78
#define AH 21
static unsigned char arena[AH][AW];             /* 1 — кирпич, 2 — сталь */
struct tank { int x, y, dir, hp, bx, by, bdir, bon, cool; };
static void tanks_map(void)
{
    for (int y = 0; y < AH; y++) for (int x = 0; x < AW; x++) arena[y][x] = (x == 0 || y == 0 || x == AW - 1 || y == AH - 1) ? 2 : 0;
    for (int i = 0; i < 14; i++) {                              /* стены — зеркально, чтобы было честно */
        int x = 6 + rnd(AW / 2 - 10), y = 2 + rnd(AH - 6), len = 2 + rnd(6), vert = rnd(2), m = rnd(4) == 0 ? 2 : 1;
        for (int k = 0; k < len; k++) {
            int xx = x + (vert ? 0 : k), yy = y + (vert ? k : 0);
            if (yy > 0 && yy < AH - 1 && xx > 0 && xx < AW / 2) { arena[yy][xx] = m; arena[AH - 1 - yy][AW - 1 - xx] = m; }
        }
    }
    for (int y = 8; y < 13; y++) for (int x = 1; x < 6; x++) { arena[y][x] = 0; arena[y][AW - 1 - x] = 0; }   /* место старта */
}
static int tanks(int *s1, int *s2)
{
    static const char look[4] = { 0x1E, 0x1F, 0x11, 0x10 };
    struct tank T[3] = { { 0 }, { 3, AH / 2, 3, 3, 0, 0, 0, 0, 0 }, { AW - 4, AH / 2, 2, 3, 0, 0, 0, 0, 0 } };
    tanks_map();
    fill(0x07);
    forget();
    for (int f = 0;; f++) {
        while (key_ready()) {
            int who, a = decode(getkey(), &who);
            if (a == 5) return 0;
            struct tank *t = &T[who], *o = &T[3 - who];
            if (a >= 0 && a < 4) {
                t->dir = a;
                int nx = t->x + DX[a], ny = t->y + DY[a];
                if (!arena[ny][nx] && !(nx == o->x && ny == o->y)) { t->x = nx; t->y = ny; }
            }
            if (a == 4 && !t->bon && !t->cool) { t->bon = 1; t->bx = t->x; t->by = t->y; t->bdir = t->dir; t->cool = 6; note(who == 1 ? 700 : 600, 25); }
        }
        for (int p = 1; p <= 2; p++) {                          /* снаряды: 2 клетки за шаг */
            struct tank *t = &T[p], *o = &T[3 - p];
            if (t->cool) t->cool--;
            for (int s = 0; s < 2 && t->bon; s++) {
                t->bx += DX[t->bdir]; t->by += DY[t->bdir];
                unsigned char *c = &arena[t->by][t->bx];
                if (*c) { if (*c == 1) { *c = 0; note(150, 20); } t->bon = 0; }
                else if (t->bx == o->x && t->by == o->y) { o->hp--; t->bon = 0; note(80, 150); }
            }
        }
        fill(0x07);
        for (int y = 0; y < AH; y++)
            for (int x = 0; x < AW; x++)
                if (arena[y][x]) cell(x + 1, y + 2, arena[y][x] == 1 ? '#' : CH_BLOCK, arena[y][x] == 1 ? 0x6C : 0x07);
        for (int p = 1; p <= 2; p++) {
            struct tank *t = &T[p];
            int col = p == 1 ? 0x0E : 0x0B;
            if (t->hp > 0 || f % 4 < 2) cell(t->x + 1, t->y + 2, look[t->dir], col);
            if (t->bon) cell(t->bx + 1, t->by + 2, 0x07, col);
        }
        char b[40];
        str(1, 0, "TANKS  P1 (arrows, Enter):", 0x0E);
        for (int i = 0; i < 3; i++) cell(28 + i, 0, i < T[1].hp ? 3 : '.', 0x0C);
        str(40, 0, "P2 (WASD, Space):", 0x0B);
        for (int i = 0; i < 3; i++) cell(58 + i, 0, i < T[2].hp ? 3 : '.', 0x0C);
        num(b, *s1); str(66, 0, b, 0x0E); str(68, 0, ":", 0x07); num(b, *s2); str(70, 0, b, 0x0B);
        str(1, 24, "Esc - menu. Bricks break, steel does not.", 0x08);
        flush();
        if (T[1].hp <= 0 || T[2].hp <= 0) {
            sleep_ms(600);
            int w = T[1].hp > 0 ? 1 : T[2].hp > 0 ? 2 : 0;
            if (w == 1) (*s1)++; else if (w == 2) (*s2)++;
            return result("TANKS", w, *s1, *s2);
        }
        sleep_ms(50);
    }
}

/* ---------------- 3. Мотоциклы ---------------- */
static unsigned char trail[SH][SW];
static int cycles(int *s1, int *s2)
{
    for (int y = 0; y < SH; y++) for (int x = 0; x < SW; x++) trail[y][x] = (x == 0 || x == SW - 1 || y == 1 || y == SH - 1) ? 9 : 0;
    int x[3] = { 0, 10, SW - 11 }, y[3] = { 0, 12, 12 }, d[3] = { 0, 3, 2 }, nd[3] = { 0, 3, 2 }, dead[3] = { 0, 0, 0 };
    fill(0x07);
    forget();
    for (int yy = 1; yy < SH; yy++) for (int xx = 0; xx < SW; xx++) if (trail[yy][xx]) cell(xx, yy, CH_BLOCK, 0x08);
    str(1, 0, "LIGHT CYCLES  P1: arrows   P2: W A S D   Do not hit any trail!", 0x0F);
    flush();
    sleep_ms(800);
    for (;;) {
        while (key_ready()) {
            int who, a = decode(getkey(), &who);
            if (a == 5) return 0;
            if (a >= 0 && a < 4 && (DX[a] != -DX[d[who]] || DY[a] != -DY[d[who]])) nd[who] = a;   /* разворот назад нельзя */
        }
        for (int p = 1; p <= 2; p++) {
            d[p] = nd[p];
            trail[y[p]][x[p]] = p;
            x[p] += DX[d[p]]; y[p] += DY[d[p]];
        }
        for (int p = 1; p <= 2; p++) if (trail[y[p]][x[p]] || (x[1] == x[2] && y[1] == y[2])) dead[p] = 1;
        for (int p = 1; p <= 2; p++) {
            cell(x[p], y[p], dead[p] ? '*' : CH_BLOCK, p == 1 ? 0x0E : 0x0B);
            int px = x[p] - DX[d[p]], py = y[p] - DY[d[p]];
            cell(px, py, CH_BLOCK, p == 1 ? 0x06 : 0x03);
        }
        flush();
        if (dead[1] || dead[2]) {
            note(70, 300);
            sleep_ms(700);
            int w = dead[1] && dead[2] ? 0 : dead[1] ? 2 : 1;
            if (w == 1) (*s1)++; else if (w == 2) (*s2)++;
            return result("LIGHT CYCLES", w, *s1, *s2);
        }
        sleep_ms(d[1] < 2 || d[2] < 2 ? 70 : 45);               /* по вертикали клетки выше — медленнее, на глаз ровно */
    }
}

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    int sel = 0;
    int score[3][2] = { { 0 } };
    for (;;) {
        static const char *items[4] = { "1. Racing (split screen)", "2. Tanks", "3. Light cycles", "Quit" };
        fill(0x17);
        str(30, 3, "D U O  -  games for two", 0x1E);
        str(12, 6, "Player 1: arrows + Enter     (or the first gamepad)", 0x1E);
        str(12, 7, "Player 2: W A S D + Space    (or the second gamepad)", 0x1B);
        for (int i = 0; i < 4; i++) {
            int a = i == sel ? 0x70 : 0x1F;
            for (int k = 0; k < 30; k++) cell(25 + k, 11 + i * 2, ' ', a);
            str(27, 11 + i * 2, items[i], a);
        }
        str(14, 21, "Up/Down (or W/S) - choose, Enter/Space - start, Esc - quit", 0x17);
        forget();
        flush();
        int k = getkey(), who, a = decode(k, &who);
        if (a == 0) sel = (sel + 3) % 4;
        else if (a == 1) sel = (sel + 1) % 4;
        else if (a == 5 || (a == 4 && sel == 3)) { clear(); return 0; }
        else if (a == 4) {
            int *s = score[sel];
            while (sel == 0 ? race(&s[0], &s[1]) : sel == 1 ? tanks(&s[0], &s[1]) : cycles(&s[0], &s[1])) ;
            while (key_ready()) getkey();
        }
    }
}
