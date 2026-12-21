/* ============================================================
   games.c — игры (те же, что в Runix v0.8, только на C):
     guess   угадай число         snake   змейка
     blocks  падающие фигуры      paddle  ракетки и мяч
     xo      крестики-нолики      piano   пианино

   Игры рисуют прямо в текстовый экран 80x25 (screen_put),
   время отсчитывают по таймеру (100 тиков в секунду).
   ============================================================ */
#include "runix.h"

/* ---------------- общие помощники ---------------- */
static u32 seed;
static int rnd(int n)                   /* случайное 0..n-1 */
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 16) % n;
}

static void text(int x, int y, const char *s, u8 attr)
{
    for (; *s && x < 80; s++, x++) screen_put(x, y, *s, attr);
}

static void fill(u8 attr)
{
    for (int y = 0; y < 25; y++)
        for (int x = 0; x < 80; x++) screen_put(x, y, ' ', attr);
}

static void start(void)
{
    seed = timer_ticks();
    screen_cursor_visible(0);
    fill(LIGHTGRAY);
    while (key_ready()) getkey();       /* старые нажатия не нужны */
}

static void finish(void)
{
    screen_clear();
    screen_cursor_visible(1);
}

/* "GAME OVER": подождать секунду (чтобы случайное нажатие
   не закрыло экран) и ждать любую клавишу */
static void end_screen(const char *msg)
{
    text(40 - strlen(msg) / 2, 11, msg, WHITE | (RED << 4));
    text(32, 13, "Press any key...", LIGHTGRAY);
    sleep_ms(1000);
    while (key_ready()) getkey();
    getkey();
}

#define WALL_CH   ((char)0xB1)
#define WALL_ATTR CYAN

/* ============================================================
   guess — угадай число (обычная строчная программа)
   ============================================================ */
void game_guess(void)
{
    seed = timer_ticks();
    int secret = rnd(100) + 1, tries = 0;
    char line[16];
    shell_set_color(LIGHTGREEN);
    kprintf("I picked a number from 1 to 100. Can you guess it? (q - give up)\n");
    for (;;) {
        shell_set_color(YELLOW);
        kprintf("Your guess: ");
        shell_set_color(0);
        shell_read_line(line, 10, 0);
        if (strcmp(line, "q") == 0) { kprintf("My number was %d.\n", secret); return; }
        int ok, n = atoi(line, &ok);
        if (!ok) { kprintf("Please type a number (or q).\n"); continue; }
        tries++;
        if (n < secret) kprintf("My number is BIGGER.\n");
        else if (n > secret) kprintf("My number is SMALLER.\n");
        else break;
    }
    shell_set_color(LIGHTGREEN);
    kprintf("Correct! You guessed it in %d tries.\n", tries);
    shell_set_color(0);
    sfx_win();
}

/* ============================================================
   snake — змейка
   ============================================================ */
#define SNAKE_MAX 400
void game_snake(void)
{
    static u8 sx[SNAKE_MAX], sy[SNAKE_MAX];
    int len = 3, dx = 1, dy = 0, ndx = 1, ndy = 0, score = 0;
    start();
    for (int x = 0; x < 80; x++) { screen_put(x, 1, WALL_CH, WALL_ATTR); screen_put(x, 24, WALL_CH, WALL_ATTR); }
    for (int y = 2; y < 24; y++) { screen_put(0, y, WALL_CH, WALL_ATTR); screen_put(79, y, WALL_CH, WALL_ATTR); }
    for (int i = 0; i < len; i++) { sx[i] = 40 - i; sy[i] = 12; }
    static u8 field[25][80];            /* что в клетке: 0 пусто, 1 стена/змея, 2 еда */
    memset(field, 0, sizeof(field));
    for (int x = 0; x < 80; x++) field[1][x] = field[24][x] = 1;
    for (int y = 0; y < 25; y++) field[y][0] = field[y][79] = 1;
    for (int i = 0; i < len; i++) field[sy[i]][sx[i]] = 1;

    int fx, fy;
#define NEW_FOOD() do { do { fx = 1 + rnd(78); fy = 2 + rnd(22); } while (field[fy][fx]); \
                        field[fy][fx] = 2; screen_put(fx, fy, '*', LIGHTRED); } while (0)
    NEW_FOOD();
    u32 next = timer_ticks();
    for (;;) {
        char info[80];                          /* (3.4) было 60 — строка длиннее */
        ksprintf(info, "SNAKE   Score: %d     Arrows/WASD - move, Esc - quit   ", score);
        text(0, 0, info, YELLOW);
        while (key_ready()) {
            int k = getkey();
            if (k == KEY_ESC) goto quit;
            int kx = 0, ky = 0;
            if (k == KEY_UP || k == 'w') ky = -1;
            if (k == KEY_DOWN || k == 's') ky = 1;
            if (k == KEY_LEFT || k == 'a') kx = -1;
            if (k == KEY_RIGHT || k == 'd') kx = 1;
            if ((kx || ky) && !(kx == -dx && ky == -dy)) { ndx = kx; ndy = ky; } /* назад нельзя */
        }
        if (timer_ticks() < next) { halt(); continue; }
        next = timer_ticks() + 11;      /* шаг — каждые 0.11 секунды */
        dx = ndx; dy = ndy;
        int hx = sx[0] + dx, hy = sy[0] + dy;
        int grow = 0;
        if (field[hy][hx] == 1) break;  /* стена или сама змея */
        if (field[hy][hx] == 2) { grow = 1; score++; sound_fx(880, 60); }
        if (!grow || len == SNAKE_MAX) {/* хвост уходит */
            field[sy[len - 1]][sx[len - 1]] = 0;
            screen_put(sx[len - 1], sy[len - 1], ' ', LIGHTGRAY);
        } else len++;
        for (int i = len - 1; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
        screen_put(sx[1], sy[1], 'o', LIGHTGREEN);
        sx[0] = hx; sy[0] = hy;
        field[hy][hx] = 1;
        screen_put(hx, hy, 0x02, YELLOW);
        if (grow) NEW_FOOD();
    }
    sfx_lose();
    end_screen(" GAME OVER ");
quit:
    finish();
    kprintf("Snake: your score is %d\n", score);
}

/* ============================================================
   blocks — падающие фигуры. Поле 10x20, клетка — 2 символа.
   Фигура в повороте — число 16 бит: сетка 4x4,
   бит (y*4 + x) = 1, если клетка (x, y) занята.
   ============================================================ */
static const u16 shapes[7][4] = {
    {0x00F0, 0x4444, 0x0F00, 0x2222}, {0x0066, 0x0066, 0x0066, 0x0066},
    {0x0072, 0x0262, 0x0270, 0x0232}, {0x0036, 0x0462, 0x0360, 0x0231},
    {0x0063, 0x0264, 0x0630, 0x0132}, {0x0071, 0x0226, 0x0470, 0x0322},
    {0x0074, 0x0622, 0x0170, 0x0223}
};
static const u8 shape_color[7] = { LIGHTRED, LIGHTBLUE, LIGHTGREEN, PINK, LIGHTCYAN, YELLOW, WHITE };
static u8 board[20][10];

static int fits(int t, int r, int px, int py)
{
    for (int b = 0; b < 16; b++) {
        if (!(shapes[t][r] & (1 << b))) continue;
        int x = px + b % 4, y = py + b / 4;
        if (x < 0 || x >= 10 || y >= 20) return 0;
        if (y >= 0 && board[y][x]) return 0;
    }
    return 1;
}

static void cell(int x, int y, u8 color)        /* клетка поля на экране */
{
    if (color) { screen_put(30 + x * 2, 2 + y, (char)0xDB, color); screen_put(31 + x * 2, 2 + y, (char)0xDD, color); }
    else { screen_put(30 + x * 2, 2 + y, ' ', DARKGRAY); screen_put(31 + x * 2, 2 + y, (char)0xFA, DARKGRAY); }
}

void game_blocks(void)
{
    start();
    memset(board, 0, sizeof(board));
    for (int y = 2; y < 22; y++) {
        screen_put(28, y, WALL_CH, WALL_ATTR); screen_put(29, y, WALL_CH, WALL_ATTR);
        screen_put(50, y, WALL_CH, WALL_ATTR); screen_put(51, y, WALL_CH, WALL_ATTR);
    }
    for (int x = 28; x < 52; x++) screen_put(x, 22, WALL_CH, WALL_ATTR);
    text(56, 2, "B L O C K S", YELLOW);
    text(56, 8, "Next:", LIGHTGRAY);
    text(56, 16, "Left/Right - move", LIGHTGRAY);
    text(56, 17, "Up         - rotate", LIGHTGRAY);
    text(56, 18, "Down       - faster", LIGHTGRAY);
    text(56, 19, "Space      - drop", LIGHTGRAY);
    text(56, 20, "Esc        - quit", LIGHTGRAY);

    int score = 0, lines = 0, next = rnd(7);
    int t = 0, r = 0, px = 3, py = 0, over = 0;
#define SPAWN() do { t = next; next = rnd(7); r = 0; px = 3; py = 0; \
                     if (!fits(t, r, px, py)) over = 1; } while (0)
    SPAWN();
    u32 fall_at = timer_ticks();
    while (!over) {
        /* рисуем поле, фигуру и панель */
        for (int y = 0; y < 20; y++)
            for (int x = 0; x < 10; x++) cell(x, y, board[y][x]);
        for (int b = 0; b < 16; b++)
            if ((shapes[t][r] & (1 << b)) && py + b / 4 >= 0) cell(px + b % 4, py + b / 4, shape_color[t]);
        for (int b = 0; b < 16; b++) {
            u8 c = (shapes[next][0] & (1 << b)) ? shape_color[next] : 0;
            screen_put(56 + b % 4 * 2, 10 + b / 4, c ? (char)0xDB : ' ', c);
            screen_put(57 + b % 4 * 2, 10 + b / 4, c ? (char)0xDD : ' ', c);
        }
        char info[30];
        ksprintf(info, "Score: %d  ", score); text(56, 4, info, LIGHTGRAY);
        ksprintf(info, "Lines: %d  ", lines); text(56, 5, info, LIGHTGRAY);

        int drop = 0;
        while (!key_ready() && timer_ticks() < fall_at) halt();
        if (key_ready()) {
            int k = getkey();
            if (k == KEY_ESC) goto quit;
            if (k == KEY_LEFT && fits(t, r, px - 1, py)) px--;
            if (k == KEY_RIGHT && fits(t, r, px + 1, py)) px++;
            if (k == KEY_UP) {          /* поворот (если мешает — чуть сдвинуть) */
                int nr = (r + 1) % 4;
                if (fits(t, nr, px, py)) r = nr;
                else if (fits(t, nr, px - 1, py)) { r = nr; px--; }
                else if (fits(t, nr, px + 1, py)) { r = nr; px++; }
            }
            if (k == KEY_DOWN) drop = 1;
            if (k == ' ') { while (fits(t, r, px, py + 1)) py++; drop = 1; }
            if (!drop) continue;
        }
        fall_at = timer_ticks() + (lines / 10 >= 7 ? 10 : 50 - lines / 10 * 6);
        if (fits(t, r, px, py + 1)) { py++; continue; }
        /* фигура легла: в поле её */
        for (int b = 0; b < 16; b++)
            if (shapes[t][r] & (1 << b)) {
                if (py + b / 4 < 0) over = 1;
                else board[py + b / 4][px + b % 4] = shape_color[t];
            }
        /* убрать полные ряды */
        int cleared = 0;
        for (int y = 19; y >= 0; y--) {
            int full = 1;
            for (int x = 0; x < 10; x++) if (!board[y][x]) full = 0;
            if (!full) continue;
            memmove(board[1], board[0], y * 10);
            memset(board[0], 0, 10);
            cleared++;
            y++;                        /* этот ряд проверяем снова */
        }
        if (cleared) { lines += cleared; score += 10 * cleared * cleared; sound_fx(784, 160); }
        if (!over) SPAWN();
    }
    sfx_lose();
    end_screen(" GAME OVER ");
quit:
    finish();
    kprintf("Blocks: score %d, lines %d\n", score, lines);
}

/* ============================================================
   paddle — ракетки и мяч, до 5 очков
   ============================================================ */
static void paddle_draw(int x, int top, u8 color)
{
    for (int y = 2; y <= 23; y++)
        screen_put(x, y, (y >= top && y < top + 4) ? (char)0xDB : ' ', color);
}

void game_paddle(void)
{
    start();
    for (int x = 0; x < 80; x++) { screen_put(x, 1, WALL_CH, WALL_ATTR); screen_put(x, 24, WALL_CH, WALL_ATTR); }
    int me = 10, cpu = 10, you = 0, comp = 0;
    int bx = 40, by = 12, dx = 1, dy = 1, tick = 0;
    u32 next = timer_ticks();
    for (;;) {
        char info[90];                          /* (3.4) было 70 */
        ksprintf(info, "PADDLE   You: %d   Computer: %d     W/S or arrows - move, Esc - quit", you, comp);
        text(0, 0, info, YELLOW);
        while (key_ready()) {
            int k = getkey();
            if (k == KEY_ESC) goto quit;
            if ((k == KEY_UP || k == 'w') && me > 2) me -= 2;
            if ((k == KEY_DOWN || k == 's') && me < 20) me += 2;
            if (me < 2) me = 2;
            if (me > 20) me = 20;
        }
        paddle_draw(2, me, LIGHTGREEN);
        paddle_draw(77, cpu, LIGHTRED);
        if (timer_ticks() < next) { halt(); continue; }
        next = timer_ticks() + 5;
        /* компьютер: медленнее мяча, следит только на своей половине */
        if (++tick % 2 && dx > 0 && bx >= 40) {
            if (by - 1 < cpu && cpu > 2) cpu--;
            else if (by - 1 > cpu && cpu < 20) cpu++;
        }
        screen_put(bx, by, bx == 39 ? (char)0xB3 : ' ', DARKGRAY);
        int nx = bx + dx, ny = by + dy;
        if (ny < 2 || ny > 23) { dy = -dy; ny = by + dy; }
        int top = nx == 2 ? me : nx == 77 ? cpu : -100;
        if (ny >= top && ny < top + 4) {        /* попал в ракетку */
            dx = -dx;
            if (ny == top) dy = -1;
            if (ny == top + 3) dy = 1;
            sound_fx(440, 50);
            nx = bx + dx; ny = by + dy;
            if (ny < 2 || ny > 23) { dy = -dy; ny = by + dy; }
        }
        if (nx <= 0 || nx >= 79) {              /* гол */
            if (nx <= 0) comp++; else you++;
            sound_fx(196, 200);
            if (you == 5 || comp == 5) break;
            sleep_ms(800);
            nx = 40; ny = 5 + rnd(15);
            dx = rnd(2) ? 1 : -1; dy = rnd(2) ? 1 : -1;
        }
        bx = nx; by = ny;
        screen_put(bx, by, (char)0xFE, WHITE);
    }
    if (you == 5) { sfx_win(); end_screen(" YOU WIN! "); }
    else { sfx_lose(); end_screen(" COMPUTER WINS "); }
quit:
    finish();
    kprintf("Paddle: You %d - Computer %d\n", you, comp);
}

/* ============================================================
   xo — крестики-нолики. Компьютер: выиграть, помешать,
   центр, случайная клетка.
   ============================================================ */
static char xo[9];
static const u8 lines3[8][3] = {
    {0,1,2},{3,4,5},{6,7,8},{0,3,6},{1,4,7},{2,5,8},{0,4,8},{2,4,6}
};

static char xo_winner(void)
{
    for (int i = 0; i < 8; i++) {
        char c = xo[lines3[i][0]];
        if (c && c == xo[lines3[i][1]] && c == xo[lines3[i][2]]) return c;
    }
    return 0;
}

/* Клетка, где у mark две в линии и третья пустая; -1 — нет */
static int xo_find(char mark)
{
    for (int i = 0; i < 8; i++) {
        int mine = 0, empty = -1;
        for (int k = 0; k < 3; k++) {
            int c = lines3[i][k];
            if (xo[c] == mark) mine++;
            else if (!xo[c]) empty = c;
        }
        if (mine == 2 && empty >= 0) return empty;
    }
    return -1;
}

static void xo_draw(int wins, int losses, int draws, const char *status)
{
    for (int i = 0; i < 9; i++) {
        int x = 36 + i % 3 * 4, y = 8 + i / 3 * 2;
        if (xo[i] == 'X') screen_put(x, y, 'X', LIGHTGREEN);
        else if (xo[i] == 'O') screen_put(x, y, 'O', LIGHTRED);
        else screen_put(x, y, '1' + i, DARKGRAY);
    }
    text(20, 15, "                                        ", LIGHTGRAY);
    text(28, 15, status, YELLOW);
    char score[40];
    ksprintf(score, "You %d - Computer %d - Draws %d", wins, losses, draws);
    text(28, 19, score, LIGHTGRAY);
}

void game_xo(void)
{
    int wins = 0, losses = 0, draws = 0;
    for (;;) {
        start();
        memset(xo, 0, sizeof(xo));
        text(38, 2, "X  O", YELLOW);
        text(22, 4, "You are X. Press 1-9 to make a move. Esc - quit", LIGHTGRAY);
        for (int r = 0; r < 5; r++)
            text(35, 8 + r, r % 2 ? "---+---+---" : "   |   |   ", DARKGRAY);
        const char *result = 0;
        for (int moves = 0; !result; ) {
            xo_draw(wins, losses, draws, "Your move.");
            int k = getkey();
            if (k == KEY_ESC) goto quit;
            if (k < '1' || k > '9' || xo[k - '1']) { sound_fx(150, 80); continue; }
            xo[k - '1'] = 'X';
            sound_fx(660, 50);
            if (xo_winner() == 'X') { result = "You win!"; wins++; break; }
            if (++moves == 9) { result = "Draw."; draws++; break; }
            xo_draw(wins, losses, draws, "Computer is thinking...");
            sleep_ms(400);
            int c = xo_find('O');           /* 1) выиграть */
            if (c < 0) c = xo_find('X');    /* 2) помешать */
            if (c < 0 && !xo[4]) c = 4;     /* 3) центр */
            while (c < 0 || xo[c]) c = rnd(9); /* 4) случайная */
            xo[c] = 'O';
            sound_fx(440, 50);
            if (xo_winner() == 'O') { result = "Computer wins."; losses++; break; }
            if (++moves == 9) { result = "Draw."; draws++; break; }
        }
        xo_draw(wins, losses, draws, result);
        if (result[0] == 'Y') sfx_win();
        if (result[0] == 'C') sfx_lose();
        text(28, 17, "Play again? (Y/N)", LIGHTGRAY);
        int k;
        do k = getkey(); while (k != 'y' && k != 'Y' && k != 'n' && k != 'N' && k != KEY_ESC);
        if (k != 'y' && k != 'Y') break;
    }
quit:
    finish();
    kprintf("XO: You %d - Computer %d - Draws %d\n", wins, losses, draws);
}

/* ============================================================
   piano — клавиши A..K и W E T Y U играют ноты
   ============================================================ */
static const struct { char key; u16 freq; u8 pos; } piano_keys[13] = {
    {'a',262,0}, {'w',277,0x80}, {'s',294,1}, {'e',311,0x81}, {'d',330,2},
    {'f',349,3}, {'t',370,0x83}, {'g',392,4}, {'y',415,0x84}, {'h',440,5},
    {'u',466,0x85}, {'j',494,6}, {'k',523,7}
};

static void piano_draw(int pressed)
{
    for (int pass = 0; pass < 2; pass++)            /* сначала белые, потом чёрные */
        for (int i = 0; i < 13; i++) {
            int black = piano_keys[i].pos & 0x80;
            if (black != (pass ? 0x80 : 0)) continue;
            int p = piano_keys[i].pos & 0x7F;
            int x0 = black ? 16 + p * 6 + 4 : 16 + p * 6, w = black ? 3 : 5, h = black ? 6 : 10;
            u8 bg = i == pressed ? GREEN : black ? BLACK : LIGHTGRAY;
            u8 attr = (bg << 4) | (black || i == pressed ? WHITE : BLACK);
            for (int y = 7; y < 7 + h; y++)
                for (int x = x0; x < x0 + w; x++) screen_put(x, y, ' ', attr);
            screen_put(x0 + w / 2, 6 + h, piano_keys[i].key - 32, attr);
        }
}

void game_piano(void)
{
    start();
    fill(WHITE | (BLUE << 4));
    text(35, 2, "P I A N O", YELLOW | (BLUE << 4));
    text(12, 4, "Play with keys A S D F G H J K and W E T Y U. Esc - exit", WHITE | (BLUE << 4));
    if (fs_setting_get(SET_SOUND_OFF)) text(12, 21, "Sound is off in the settings.", LIGHTRED | (BLUE << 4));
    piano_draw(-1);
    for (;;) {
        int k = getkey();
        if (k == KEY_ESC) break;
        if (k >= 'A' && k <= 'Z') k += 32;
        for (int i = 0; i < 13; i++)
            if (piano_keys[i].key == k) {
                piano_draw(i);
                sound_note(piano_keys[i].freq, 160);
                piano_draw(-1);
            }
    }
    finish();
}
