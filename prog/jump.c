/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* jump — "Прыгун": платформер в окне RuniDesk.
   Беги вправо до флага, собирай монетки, прыгай через ямы и шипы.
   На врага можно прыгнуть сверху — он исчезнет; сбоку — минус жизнь.
   Блок "?" — ударь его головой снизу, выпадет монетка.
   Влево/вправо (A/D) — бег, пробел или вверх (W) — прыжок. Q — выход.
   Уровень — строки символов: # земля, B кирпич, ? блок с монеткой,
   o монетка, ^ шипы, E враг, F флаг. Рекорды — /var/jump.hi.
   Физика — целые числа в 1/16 точки: скорость, гравитация, прыжок. */
#include "app.h"
RUNIX_WINDOW_APP;

#define W 304
#define H 116
#define T 8                                   /* клетка 8x8 */
#define ROWS 14
#define FIX 16
#define MAXE 12

static const char *levels[3][ROWS] = {
  { "                                                                                                                        ",
    "                                                                                                                        ",
    "                                                                                                                        ",
    "                     ooo                                                    ooo                                         ",
    "                                    ?B?B                                                                         F      ",
    "                    BBBBB                          ooo                     BBBBB                                 F      ",
    "         ?                                        BBBBB          ?                     ooo                       F      ",
    "                              o o                                                     BBBB             oo        F      ",
    "                                                                                                      BBBB       F      ",
    "     o                 E         E        o            E                E        E                ^^             F      ",
    "########################  ##########################  #####################################  ###########################",
    "########################  ##########################  #####################################  ###########################",
    "########################  ##########################  #####################################  ###########################",
    "########################  ##########################  #####################################  ###########################" },
  { "                                                                                                                        ",
    "                                                                                                                        ",
    "                                          ooo                                   ooo                                     ",
    "                                         BBBBB                   ?             BBBBB                                    ",
    "                    ?B?                                                                                          F      ",
    "              oo                 BBB             oo        BBBBBBBB       oo                ooo                  F      ",
    "             BBBB          oo                   BBBB                     BBBB              BBBBB                 F      ",
    "                          BBBB                                                                         ^         F      ",
    "        ##                                ##                     ##                 ##            #####         F      ",
    "       ###      E     E           E      ###    ^^^       E     ###   E     E      ###  ^^   E    #####   E     F      ",
    "############  ######################  ##########################################  ##############################  #####",
    "############  ######################  ##########################################  ##############################  #####",
    "############  ######################  ##########################################  ##############################  #####",
    "############  ######################  ##########################################  ##############################  #####" },
  { "                                                                                                                        ",
    "                                                                    ooooo                                               ",
    "                                ooo                                BBBBBBB                                              ",
    "                               BBBBB              ?B?B?                                    oooo                         ",
    "                   oo                                                  ^^                 BBBBBB                F       ",
    "                  BBBB                    BB                 BBB                                                F       ",
    "           ?                     BB              BB                        oo        BB              oo         F       ",
    "                          BB                                              BBBB                       BBBB        F       ",
    "                    ^^                                ^^^                                    ^^                 F       ",
    "      E      E          E    E      E        E    E           E    E      E      E    E         E      E        F       ",
    "################  ####  #########  #######  ##############  ######  ###########  ######  ###########  ####################",
    "################  ####  #########  #######  ##############  ######  ###########  ######  ###########  ####################",
    "################  ####  #########  #######  ##############  ######  ###########  ######  ###########  ####################",
    "################  ####  #########  #######  ##############  ######  ###########  ######  ###########  ####################" },
};

static char map[ROWS][128];
static int cols, level, lives, score, coins, over, won, cam;
static int px, py, vx, vy, onground, face, run_t, hurt_t, dead_t, win_t;
static int ex[MAXE], ey[MAXE], edir[MAXE], ealive[MAXE], ne;
static int pop_x, pop_y, pop_t;               /* монетка выскочила из блока */
static int jump_buf, ground_t, jump_hold, tap_t;    /* прыжок: нажал чуть раньше земли / чуть позже края — всё равно прыгнет */

static int solid(char c) { return c == '#' || c == 'B' || c == '?' || c == 'b'; }
static char at(int cx, int cy) { if (cy < 0) return ' '; if (cy >= ROWS || cx < 0 || cx >= cols) return cy >= ROWS ? ' ' : '#'; return map[cy][cx]; }

static void load(int n)
{
    ne = 0; cols = 0;
    for (int r = 0; r < ROWS; r++) {
        const char *s = levels[n][r];
        int c = 0;
        for (; s[c] && c < 127; c++) {
            char ch = s[c];
            if (ch == 'E' && ne < MAXE) { ex[ne] = c * T * FIX; ey[ne] = r * T * FIX; edir[ne] = -1; ealive[ne] = 1; ne++; ch = ' '; }
            map[r][c] = ch;
        }
        map[r][c] = 0;
        if (c > cols) cols = c;
    }
    px = 2 * T * FIX; py = 6 * T * FIX; vx = vy = 0; cam = 0; face = 1;
    hurt_t = dead_t = win_t = 0;
}

static void reset(void) { level = 0; lives = 3; score = 0; coins = 0; over = 0; won = 0; load(0); }

static int num(char *s, int n, int v) { int d[10], k = 0; do { d[k++] = v % 10; v /= 10; } while (v); while (k) s[n++] = '0' + d[--k]; return n; }
static int add(char *s, int n, const char *t) { while (*t) s[n++] = *t++; return n; }

/* прямоугольник героя (в точках) упирается в стену? */
static int hits(int x, int y, int w, int h)
{
    for (int cy = y / T; cy <= (y + h - 1) / T; cy++)
        for (int cx = x / T; cx <= (x + w - 1) / T; cx++) if (solid(at(cx, cy))) return 1;
    return 0;
}

static void lose_life(void)
{
    if (dead_t) return;
    dead_t = 40; vy = -50; play("T200 L16 O3 E D C <B <A");
}

static void step(void)
{
    if (dead_t) {                                     /* падает с экрана — потом заново (или конец) */
        vy += 4; py += vy;
        if (--dead_t == 0) {
            if (--lives <= 0) { over = 1; hiscore_add("/var/jump.hi", score); }
            else load(level);
        }
        return;
    }
    if (win_t) {                                      /* дошёл до флага */
        if (--win_t == 0) {
            if (level == 2) { won = 1; over = 1; hiscore_add("/var/jump.hi", score); }
            else load(++level);
        }
        return;
    }
    if (ground_t) ground_t--;
    if (jump_buf) {                                   /* прыжок без задержки: нажал — прыгнул */
        if (onground || ground_t) { vy = -58; onground = 0; ground_t = 0; jump_buf = 0; note(700, 30); }
        else jump_buf--;
    }
    if (!jump_hold && vy < -30) vy = -30;             /* отпустил рано — прыжок ниже */
    if (run_t) { vx += face * 6; if (vx > 28) vx = 28; if (vx < -28) vx = -28; run_t--; }
    else { if (vx > 0) vx -= vx > 4 ? 4 : vx; if (vx < 0) vx += -vx > 4 ? 4 : -vx; }
    vy += 3; if (vy > 70) vy = 70;                    /* гравитация */
    /* по горизонтали */
    int nx = px + vx, X = nx / FIX, Y = py / FIX;
    if (!hits(X, Y + 1, 7, 11)) px = nx; else vx = 0;
    if (px < 0) px = 0;
    /* по вертикали */
    int ny = py + vy;
    X = px / FIX; Y = ny / FIX;
    onground = 0;
    if (hits(X, Y + 1, 7, 11)) {
        if (vy > 0) { onground = 1; ground_t = 5; py = (((Y + 12) / T) * T - 12) * FIX; }
        else {                                        /* ударился головой: блок "?" даёт монетку */
            int cy = (Y + 1) / T;
            for (int cx = X / T; cx <= (X + 6) / T; cx++)
                if (at(cx, cy) == '?') { map[cy][cx] = 'b'; coins++; score += 50; pop_x = cx * T; pop_y = cy * T - 8; pop_t = 10; note(1300, 40); }
            py = ((cy + 1) * T - 1) * FIX;
        }
        vy = 0;
    } else py = ny;
    X = px / FIX; Y = py / FIX;
    if (Y > ROWS * T) { lose_life(); return; }        /* упал в яму */
    for (int cy = (Y + 1) / T; cy <= (Y + 11) / T; cy++)       /* монетки, шипы, флаг */
        for (int cx = X / T; cx <= (X + 6) / T; cx++) {
            char c = at(cx, cy);
            if (c == 'o') { map[cy][cx] = ' '; coins++; score += 10; note(1500, 25); if (coins % 50 == 0) { lives++; play("T240 L16 O5 C E G"); } }
            if (c == '^') { lose_life(); return; }
            if (c == 'F' && !win_t) { win_t = 40; score += 500; play("T180 L8 O4 C E G >C"); }
        }
    for (int i = 0; i < ne; i++) {                    /* враги ходят туда-сюда */
        if (!ealive[i]) continue;
        int nex = ex[i] + edir[i] * 8, eX = nex / FIX, eY = ey[i] / FIX;
        if (hits(eX, eY, 8, 8) || !hits(eX + (edir[i] > 0 ? 7 : 0), eY + 8, 1, 1)) edir[i] = -edir[i];   /* стена или край — обратно */
        else ex[i] = nex;
        int dx = ex[i] / FIX - X, dy = ey[i] / FIX - Y;
        if (dx > -8 && dx < 7 && dy > -11 && dy < 8) {
            if (vy > 0 && dy > 4) { ealive[i] = 0; vy = -40; score += 100; note(300, 60); }   /* прыгнул сверху */
            else lose_life();
        }
    }
    int want = X - W / 3;                             /* камера едет за героем */
    if (want < 0) want = 0;
    if (want > cols * T - W) want = cols * T - W;
    cam = want;
    if (pop_t) pop_t--;
}

static void draw(void)
{
    for (int y = 0; y < H; y += 4) fill_rect(0, y, W, 4, rgb(90 + y / 2, 160 + y / 3, 255));   /* небо */
    for (int i = 0; i < 6; i++) {                     /* облака (медленнее земли — "глубина") */
        int x = ((i * 97 - cam / 3) % 400 + 400) % 400 - 50, y = 8 + (i * 13) % 30;
        fill_rect(x, y + 3, 30, 6, 15); fill_rect(x + 6, y, 16, 4, 15);
    }
    for (int cy = 0; cy < ROWS; cy++)
        for (int cx = cam / T; cx <= (cam + W) / T && cx < cols; cx++) {
            char c = map[cy][cx];
            int x = cx * T - cam, y = cy * T;
            if (c == '#') {
                int top = cy == 0 || map[cy - 1][cx] != '#';
                fill_rect(x, y, T, T, rgb(150, 90, 40));
                if (top) { fill_rect(x, y, T, 3, rgb(60, 190, 70)); fill_rect(x, y + 3, T, 1, rgb(40, 140, 50)); }
                else if ((cx + cy) % 3 == 0) fill_rect(x + 2, y + 3, 2, 2, rgb(120, 70, 30));
            } else if (c == 'B') {
                fill_rect(x, y, T, T, rgb(200, 90, 50));
                fill_rect(x, y + 3, T, 1, rgb(120, 50, 30)); fill_rect(x + 3, y, 1, 3, rgb(120, 50, 30)); fill_rect(x + 6, y + 4, 1, 4, rgb(120, 50, 30));
            } else if (c == '?' || c == 'b') {
                fill_rect(x, y, T, T, c == '?' ? rgb(250, 190, 40) : rgb(150, 120, 80));
                fill_rect(x, y, T, 1, rgb(255, 230, 120));
                if (c == '?') draw_text(x, y, "?", rgb(150, 80, 20));
            } else if (c == 'o') {
                fill_rect(x + 2, y + 1, 4, 6, rgb(255, 210, 40)); fill_rect(x + 3, y + 2, 1, 4, rgb(255, 250, 180));
            } else if (c == '^') {
                for (int k = 0; k < 4; k++) fill_rect(x + k, y + 8 - k * 2, T - k * 2, 2, grey(14 + k * 2));
            } else if (c == 'F') {
                fill_rect(x + 3, y, 1, T, grey(18));
                if (cy > 0 && map[cy - 1][cx] != 'F') fill_rect(x + 4, y, 6, 4, rgb(240, 40, 40));
            }
        }
    if (pop_t) { fill_rect(pop_x - cam + 2, pop_y - (10 - pop_t), 4, 6, rgb(255, 210, 40)); }
    for (int i = 0; i < ne; i++) {                    /* враги: грибочки с глазами */
        if (!ealive[i]) continue;
        int x = ex[i] / FIX - cam, y = ey[i] / FIX;
        fill_rect(x, y + 1, 8, 4, rgb(150, 60, 160)); fill_rect(x + 1, y, 6, 1, rgb(150, 60, 160));
        fill_rect(x + 1, y + 5, 6, 3, rgb(240, 210, 170));
        fill_rect(x + 2, y + 2, 1, 2, 15); fill_rect(x + 5, y + 2, 1, 2, 15);
        if ((run_t + i + ex[i] / FIX / 4) & 1) fill_rect(x, y + 7, 3, 1, 0); else fill_rect(x + 5, y + 7, 3, 1, 0);
    }
    if (!over) {                                      /* герой */
        int x = px / FIX - cam, y = py / FIX + 1;
        int blink = hurt_t && (hurt_t / 3) % 2;
        if (!blink) {
            fill_rect(x + 1, y, 6, 3, rgb(230, 40, 40));             /* кепка */
            fill_rect(face > 0 ? x + 5 : x - 1, y + 2, 3, 1, rgb(230, 40, 40));
            fill_rect(x + 1, y + 3, 6, 3, rgb(250, 200, 160));       /* лицо */
            fill_rect(face > 0 ? x + 5 : x + 2, y + 4, 1, 1, 0);
            fill_rect(x + 1, y + 6, 6, 4, rgb(40, 90, 230));         /* комбинезон */
            int leg = onground && (vx > 4 || vx < -4) ? ((px / FIX / 3) & 1) : 0;
            fill_rect(x + 1 + leg, y + 10, 2, 2, rgb(110, 60, 20)); fill_rect(x + 5 - leg, y + 10, 2, 2, rgb(110, 60, 20));
        }
    }
    char s[64];
    int m = 0;
    m = add(s, m, "Score "); m = num(s, m, score);
    m = add(s, m, "  Coins "); m = num(s, m, coins);
    m = add(s, m, "  Lives "); m = num(s, m, lives);
    m = add(s, m, "  Level "); m = num(s, m, level + 1);
    s[m] = 0;
    draw_text(2, 1, s, 15);
    fill_rect(0, H, W, 12, grey(5));
    draw_text(4, H + 2, over ? (won ? "YOU WON! Space: again" : "GAME OVER. Space: again") : "Arrows run, Space jump", 15);
    draw_text(W - 48, H + 2, "Q:quit", 7);
    if (win_t) draw_text(W / 2 - 40, 40, level == 2 ? "THE END!" : "LEVEL DONE!", 14);
    if (over) { fill_rect(W / 2 - 66, 26, 132, 62, rgb(0, 0, 60)); hiscore_draw("/var/jump.hi", W / 2 - 60, 30, 0); }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("jump works in a RuniDesk window: win jump\n"); return 0; }
    rnd_seed = ticks();
    reset();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) { music_stop(); return 0; }
            if (over) { if (k == ' ') reset(); continue; }
            if (k == KEY_LEFT || k == 'a' || k == 'A') { face = -1; run_t = 5; }
            if (k == KEY_RIGHT || k == 'd' || k == 'D') { face = 1; run_t = 5; }
            if ((k == ' ' || k == KEY_UP || k == 'w' || k == 'W') && !dead_t) { jump_buf = 6; tap_t = 8; }
        }
        /* Клавиши, которые держат прямо сейчас: бег не ждёт автоповтора клавиатуры,
           а прыжок работает и когда другая клавиша (стрелка) зажата */
        int l = key_held(HELD_LEFT) || key_held(HELD_A), r = key_held(HELD_RIGHT) || key_held(HELD_D);
        int j = key_held(HELD_SPACE) || key_held(HELD_UP) || key_held(HELD_W);
        static int j_was;
        if (!over && !dead_t) {
            if (l && !r) { face = -1; if (run_t < 2) run_t = 2; }
            if (r && !l) { face = 1; if (run_t < 2) run_t = 2; }
            if (j && !j_was) jump_buf = 6;
        }
        j_was = j;
        if (tap_t) tap_t--;
        jump_hold = j || tap_t;                        /* держит прыжок — летит выше */
        if (!over) step();
        draw();
        sleep_ms(30);
    }
}
