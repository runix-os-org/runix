/* arkanoid — Арканоид в окне RuniDesk.
   Ракетка внизу отбивает мяч, мяч разбивает кирпичи.
   Стрелки влево/вправо (или A/D) — ракетка, пробел — запустить мяч.
   3 жизни; разбил все кирпичи — следующий уровень. Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define W 304
#define H 116                   /* поле; ниже — строка подсказки */
#define BW 28                   /* кирпич */
#define BH 8
#define COLS 10
#define ROWS 5
#define PW 40                   /* ракетка */

static int bricks[ROWS][COLS];
static int px, bx, by, vx, vy, stuck, lives, score, level, left_n, over, won;
static int moving;              /* куда едет ракетка: -1, 0, 1 (сколько тиков ещё) */
static int move_t;

static const int row_color[ROWS] = { 12, 14, 10, 11, 13 };

static void new_level(void)
{
    left_n = 0;
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            int hard = level >= 2 && r == 0;            /* со 2-го уровня верхний ряд — в 2 удара */
            int gap = level >= 3 && (r + c) % 5 == 0;   /* с 3-го — дырки */
            bricks[r][c] = gap ? 0 : hard ? 2 : 1;
            if (bricks[r][c]) left_n++;
        }
    stuck = 1;
}

static void reset(void)
{
    lives = 3; score = 0; level = 1; over = 0; won = 0;
    px = W / 2 - PW / 2;
    new_level();
}

static void draw(void)
{
    fill_rect(0, 0, W, H, 0);
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            if (bricks[r][c]) {
                int x = 2 + c * (BW + 2), y = 14 + r * (BH + 2);
                fill_rect(x, y, BW, BH, bricks[r][c] == 2 ? 7 : row_color[r]);
                fill_rect(x, y + BH - 1, BW, 1, 8);     /* тень снизу */
            }
    fill_rect(px, H - 6, PW, 4, 15);
    fill_rect(px + 2, H - 6, PW - 4, 1, 11);
    fill_rect(bx - 2, by - 2, 4, 4, 14);
    char s[48];
    int n = 0;
    const char *t = "Score ";
    while (*t) s[n++] = *t++;
    int v = score, d[8], k = 0;
    do { d[k++] = v % 10; v /= 10; } while (v);
    while (k) s[n++] = '0' + d[--k];
    t = "  Lives ";
    while (*t) s[n++] = *t++;
    s[n++] = '0' + lives;
    t = "  Level ";
    while (*t) s[n++] = *t++;
    s[n++] = '0' + level % 10;
    s[n] = 0;
    draw_text(2, 2, s, 15);
    fill_rect(0, H, W, 12, 8);
    draw_text(4, H + 2, over ? (won ? "YOU WON! Space: again" : "GAME OVER. Space: again") :
                       stuck ? "Space: launch the ball" : "Left/Right or A/D", 15);
    draw_text(W - 48, H + 2, "Q:quit", 7);
}

static void launch(void)
{
    stuck = 0;
    vx = rnd(2) ? 2 : -2;
    vy = -3 - (level > 2 ? 1 : 0);
}

static void step(void)
{
    if (moving) {                                       /* ракетка */
        px += moving * 6;
        if (--move_t == 0) moving = 0;
        if (px < 0) px = 0;
        if (px > W - PW) px = W - PW;
    }
    if (stuck) { bx = px + PW / 2; by = H - 9; return; }
    bx += vx; by += vy;
    if (bx < 2) { bx = 2; vx = -vx; note(400, 8); }
    if (bx > W - 3) { bx = W - 3; vx = -vx; note(400, 8); }
    if (by < 12) { by = 12; vy = -vy; note(400, 8); }
    if (vy > 0 && by >= H - 8 && by <= H - 4 && bx >= px - 2 && bx <= px + PW + 2) {   /* ракетка */
        int hit = (bx - px) - PW / 2;                   /* где ударил: край — круче */
        vx = hit / 4;
        if (vx == 0) vx = rnd(2) ? 1 : -1;
        if (vx > 4) vx = 4;
        if (vx < -4) vx = -4;
        vy = -vy;
        by = H - 9;
        note(700, 12);
    }
    if (by > H) {                                       /* упустил */
        lives--;
        note(150, 300);
        if (lives == 0) { over = 1; return; }
        stuck = 1;
        return;
    }
    int c = (bx - 2) / (BW + 2), r = (by - 14) / (BH + 2);    /* кирпич под мячом */
    if (by >= 14 && r >= 0 && r < ROWS && c >= 0 && c < COLS && bricks[r][c]) {
        bricks[r][c]--;
        if (!bricks[r][c]) { left_n--; score += 10 * (ROWS - r); }
        vy = -vy;
        note(900 + r * 100, 15);
        if (left_n == 0) {
            level++;
            if (level > 5) { over = 1; won = 1; return; }
            play("T200 L16 C E G >C");
            new_level();
        }
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Arkanoid needs a window: Runix > Games, or in Terminal: win arkanoid\n"); return 1; }
    rnd_seed = ticks();
    reset();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == KEY_LEFT || k == 'a' || k == 'A') { moving = -1; move_t = 4; }
            if (k == KEY_RIGHT || k == 'd' || k == 'D') { moving = 1; move_t = 4; }
            if (k == ' ') { if (over) reset(); else if (stuck) launch(); }
        }
        int mx, my;
        if (mouse_click(&mx, &my) == 1 && !over) { if (stuck) launch(); }
        if (!over) step();
        draw();
        sleep_ms(20);
    }
}
