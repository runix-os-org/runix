/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* invaders — "Космические захватчики" в окне RuniDesk (цветная графика и звук).
   Внизу — твой корабль, сверху — ряды пришельцев. Они идут вбок и
   спускаются всё ниже; ты стреляешь вверх, они — вниз.
   Стрелки влево/вправо (или A/D) — двигаться, пробел — выстрел.
   Укрытия ломаются от выстрелов. 3 жизни; убил всех — следующая волна
   (быстрее). Q — выход. Рекорды — в /var/invaders.hi. */
#include "app.h"
RUNIX_WINDOW_APP;

#define W 304
#define H 116                       /* поле; ниже — строка подсказки */
#define COLS 9
#define ROWS 4
#define AW 14                       /* пришелец */
#define AH 8
#define SHOTS 4

static int alien[ROWS][COLS], ax, ay, adir, left_n, astep_t, anim;
static int px, lives, score, wave, over, moving, move_t;
static int sx, sy, shot;            /* наш выстрел */
static int bx[SHOTS], by[SHOTS];    /* их выстрелы (by < 0 — нет) */
static int boom_x, boom_y, boom_t;
static unsigned char shield[3][6][16];   /* три укрытия 16x6 */
static int stars[24][2];

static int row_col(int r) { static const int c[ROWS][3] = { { 255, 80, 200 }, { 255, 170, 40 }, { 80, 230, 120 }, { 80, 200, 255 } }; return rgb(c[r][0], c[r][1], c[r][2]); }

static void new_wave(void)
{
    left_n = 0;
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) { alien[r][c] = 1; left_n++; }
    ax = 10; ay = 14 + (wave > 4 ? 16 : wave * 4); adir = 1; astep_t = 0;
    for (int i = 0; i < SHOTS; i++) by[i] = -1;
    shot = 0;
}

static void reset(void)
{
    lives = 3; score = 0; wave = 0; over = 0;
    px = W / 2 - 8;
    for (int k = 0; k < 3; k++) for (int y = 0; y < 6; y++) for (int x = 0; x < 16; x++)
        shield[k][y][x] = !(y >= 4 && x >= 5 && x < 11) && !(y == 0 && (x < 2 || x > 13));
    for (int i = 0; i < 24; i++) { stars[i][0] = rnd(W); stars[i][1] = 10 + rnd(H - 30); }
    new_wave();
}

static int num(char *s, int n, int v)
{
    int d[8], k = 0;
    do { d[k++] = v % 10; v /= 10; } while (v);
    while (k) s[n++] = '0' + d[--k];
    return n;
}

static void draw_alien(int x, int y, int r, int frame)
{
    int c = row_col(r);
    fill_rect(x + 3, y, AW - 6, 2, c);              /* голова */
    fill_rect(x + 1, y + 2, AW - 2, 3, c);          /* тело */
    fill_rect(x + 4, y + 2, 2, 2, 0);               /* глаза */
    fill_rect(x + AW - 6, y + 2, 2, 2, 0);
    if (frame) { fill_rect(x, y + 5, 2, 3, c); fill_rect(x + AW - 2, y + 5, 2, 3, c); }   /* ноги — машут */
    else { fill_rect(x + 3, y + 5, 2, 3, c); fill_rect(x + AW - 5, y + 5, 2, 3, c); }
}

static void draw(void)
{
    for (int y = 0; y < H; y += 4) fill_rect(0, y, W, 4, rgb(0, y * 40 / H, 40 + y * 100 / H));   /* небо: переход */
    for (int i = 0; i < 24; i++) pixel(stars[i][0], stars[i][1], (i + anim) % 5 ? grey(14 + i % 8) : 15);
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            if (alien[r][c]) draw_alien(ax + c * (AW + 6), ay + r * (AH + 5), r, anim & 1);
    for (int k = 0; k < 3; k++)                     /* укрытия */
        for (int y = 0; y < 6; y++)
            for (int x = 0; x < 16; x++)
                if (shield[k][y][x]) fill_rect(40 + k * 96 + x * 2, H - 26 + y * 2, 2, 2, rgb(60, 200 - y * 10, 60));
    if (boom_t > 0) {                               /* взрыв */
        int c = boom_t > 3 ? rgb(255, 255, 120) : rgb(255, 120, 0);
        fill_rect(boom_x - boom_t, boom_y - 1, boom_t * 2, 2, c);
        fill_rect(boom_x - 1, boom_y - boom_t, 2, boom_t * 2, c);
    }
    if (!over) {                                    /* корабль */
        fill_rect(px, H - 7, 16, 4, rgb(120, 200, 255));
        fill_rect(px + 6, H - 10, 4, 3, rgb(200, 240, 255));
        fill_rect(px + 2, H - 4, 12, 1, rgb(40, 100, 200));
    }
    if (shot) fill_rect(sx, sy, 1, 5, 15);
    for (int i = 0; i < SHOTS; i++) if (by[i] >= 0) fill_rect(bx[i], by[i], 2, 4, rgb(255, 60, 60));
    char s[48];
    int n = 0;
    for (const char *t = "Score "; *t; t++) s[n++] = *t;
    n = num(s, n, score);
    for (const char *t = "  Lives "; *t; t++) s[n++] = *t;
    s[n++] = '0' + lives;
    for (const char *t = "  Wave "; *t; t++) s[n++] = *t;
    n = num(s, n, wave + 1);
    s[n] = 0;
    draw_text(2, 1, s, 15);
    fill_rect(0, H, W, 12, grey(5));
    draw_text(4, H + 2, over ? "GAME OVER. Space: again" : "Left/Right, Space: fire", 15);
    draw_text(W - 48, H + 2, "Q:quit", 7);
    if (over) hiscore_draw("/var/invaders.hi", W / 2 - 60, 30, 0);
}

static int shield_hit(int x, int y)                 /* выстрел попал в укрытие? (и выбил кусочек) */
{
    for (int k = 0; k < 3; k++) {
        int lx = (x - 40 - k * 96) / 2, ly = (y - (H - 26)) / 2;
        if (x < 40 + k * 96 || lx < 0 || lx >= 16 || ly < 0 || ly >= 6) continue;
        if (shield[k][ly][lx]) { shield[k][ly][lx] = 0; if (lx + 1 < 16) shield[k][ly][lx + 1] = 0; return 1; }
    }
    return 0;
}

static void step(void)
{
    if (moving) {
        px += moving * 5;
        if (--move_t == 0) moving = 0;
        if (px < 0) px = 0;
        if (px > W - 16) px = W - 16;
    }
    if (boom_t > 0) boom_t--;
    if (shot) {                                     /* наш выстрел */
        sy -= 6;
        if (sy < 10) shot = 0;
        else if (shield_hit(sx, sy)) shot = 0;
        else {
            int c = (sx - ax) / (AW + 6), r = (sy - ay) / (AH + 5);
            if (sx >= ax && sy >= ay && c < COLS && r < ROWS && alien[r][c] && (sx - ax) % (AW + 6) < AW && (sy - ay) % (AH + 5) < AH) {
                alien[r][c] = 0; left_n--; shot = 0;
                score += 10 * (ROWS - r) + wave * 5;
                boom_x = sx; boom_y = sy; boom_t = 6;
                note(200 + r * 80, 30);
                if (!left_n) { wave++; play("T220 L16 C E G >C"); new_wave(); return; }
            }
        }
    }
    int speed = 18 - left_n / 3 - wave * 2;          /* меньше пришельцев — быстрее идут */
    if (speed < 2) speed = 2;
    if (++astep_t >= speed) {
        astep_t = 0; anim++;
        int minc = COLS, maxc = -1, maxr = -1;
        for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) if (alien[r][c]) { if (c < minc) minc = c; if (c > maxc) maxc = c; if (r > maxr) maxr = r; }
        int nx = ax + adir * 4;
        if (nx + minc * (AW + 6) < 2 || nx + maxc * (AW + 6) + AW > W - 2) { adir = -adir; ay += 5; }
        else ax = nx;
        note(anim & 1 ? 90 : 70, 20);
        if (ay + maxr * (AH + 5) + AH >= H - 12) { over = 1; note(100, 400); hiscore_add("/var/invaders.hi", score); return; }   /* дошли до земли */
    }
    if (rnd(100) < 3 + wave) {                      /* их выстрел: из случайного столбца, снизу */
        int c = rnd(COLS);
        for (int r = ROWS - 1; r >= 0; r--)
            if (alien[r][c]) {
                for (int i = 0; i < SHOTS; i++) if (by[i] < 0) { bx[i] = ax + c * (AW + 6) + AW / 2; by[i] = ay + r * (AH + 5) + AH; break; }
                break;
            }
    }
    for (int i = 0; i < SHOTS; i++) {
        if (by[i] < 0) continue;
        by[i] += 3;
        if (by[i] > H) { by[i] = -1; continue; }
        if (shield_hit(bx[i], by[i])) { by[i] = -1; continue; }
        if (by[i] >= H - 10 && bx[i] >= px && bx[i] < px + 16) {   /* попали в нас */
            by[i] = -1;
            boom_x = px + 8; boom_y = H - 6; boom_t = 8;
            lives--;
            play("T120 L8 O3 C <G <C");
            if (lives <= 0) { over = 1; hiscore_add("/var/invaders.hi", score); }
        }
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("invaders works in a RuniDesk window: win invaders\n"); return 0; }
    reset();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) { music_stop(); return 0; }
            if (over) { if (k == ' ') reset(); continue; }
            if (k == KEY_LEFT || k == 'a' || k == 'A') { moving = -1; move_t = 3; }
            if (k == KEY_RIGHT || k == 'd' || k == 'D') { moving = 1; move_t = 3; }
            if (k == ' ' && !shot) { shot = 1; sx = px + 8; sy = H - 12; note(1200, 10); }
        }
        if (!over) step();
        draw();
        sleep_ms(30);
    }
}
