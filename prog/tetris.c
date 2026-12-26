/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* tetris — Тетрис в окне RuniDesk.
   Стрелки влево/вправо — двигать, вверх — повернуть, вниз — ускорить,
   пробел — сбросить фигуру, P — пауза, N — заново, Q — выход.
   Заполнил линию — она исчезает. Чем больше линий, тем быстрее. */
#include "app.h"
RUNIX_WINDOW_APP;

#define W 10
#define H 20
#define C 6                              /* размер клетки в точках */
#define OX 6
#define OY 4

static const unsigned short shapes[7][4] = {   /* 4 поворота, 16 бит = сетка 4x4 */
    { 0x0F00, 0x2222, 0x00F0, 0x4444 }, { 0x4E00, 0x4640, 0x0E40, 0x4C40 },
    { 0x4460, 0x0E80, 0xC440, 0x2E00 }, { 0x44C0, 0x8E00, 0x6440, 0x0E20 },
    { 0xCC00, 0xCC00, 0xCC00, 0xCC00 }, { 0x6C00, 0x4620, 0x06C0, 0x8C40 },
    { 0xC600, 0x2640, 0x0C60, 0x4C80 } };
static const int colors[7] = { 11, 13, 6, 9, 14, 10, 12 };

static unsigned char board[H][W];
static int px, py, rot, cur, nxt, score, lines, level, over, paused;
static int recorded, place;              /* результат уже в таблице рекордов; какое место */

static int fits(int x, int y, int r, int s)
{
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            if (shapes[s][r] & (0x8000 >> (j * 4 + i))) {
                int bx = x + i, by = y + j;
                if (bx < 0 || bx >= W || by >= H) return 0;
                if (by >= 0 && board[by][bx]) return 0;
            }
    return 1;
}

static void spawn(void)
{
    cur = nxt; nxt = rnd(7);
    px = 3; py = -1; rot = 0;
    if (!fits(px, py, rot, cur)) over = 1;
}

static void new_game(void)
{
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) board[y][x] = 0;
    score = lines = level = over = paused = 0;
    recorded = place = 0;
    nxt = rnd(7);
    spawn();
}

static void lock_piece(void)
{
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            if ((shapes[cur][rot] & (0x8000 >> (j * 4 + i))) && py + j >= 0) board[py + j][px + i] = cur + 1;
    int cleared = 0;
    for (int y = H - 1; y >= 0; y--) {
        int full = 1;
        for (int x = 0; x < W; x++) if (!board[y][x]) full = 0;
        if (!full) continue;
        for (int k = y; k > 0; k--) for (int x = 0; x < W; x++) board[k][x] = board[k - 1][x];
        for (int x = 0; x < W; x++) board[0][x] = 0;
        cleared++; y++;                                  /* проверить эту же строку снова */
    }
    if (cleared) {
        static const int pts[5] = { 0, 40, 100, 300, 1200 };
        score += pts[cleared] * (level + 1);
        lines += cleared;
        level = lines / 10;
        play("T240 L16 O5 C E G");
    } else note(300, 20);
    spawn();
}

static void cell(int x, int y, int c)
{
    fill_rect(OX + x * C, OY + y * C, C - 1, C - 1, c);
}

static void num(int x, int y, int v, int col)
{
    char s[8]; int n = 0, t[8], k = 0;
    do { t[k++] = v % 10; v /= 10; } while (v);
    while (k) s[n++] = '0' + t[--k];
    s[n] = 0;
    draw_text(x, y, s, col);
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 0);
    fill_rect(OX - 2, OY - 2, W * C + 3, H * C + 3, 8);
    fill_rect(OX - 1, OY - 1, W * C + 1, H * C + 1, 0);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (board[y][x]) cell(x, y, colors[board[y][x] - 1]);
    if (!over)
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++)
            if ((shapes[cur][rot] & (0x8000 >> (j * 4 + i))) && py + j >= 0) cell(px + i, py + j, colors[cur]);
    draw_text(90, 6, "TETRIS", 14);
    draw_text(90, 24, "Score", 7); num(90, 34, score, 15);
    draw_text(90, 48, "Lines", 7); num(90, 58, lines, 15);
    draw_text(90, 72, "Level", 7); num(90, 82, level, 15);
    draw_text(160, 24, "Next", 7);
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++)
        if (shapes[nxt][0] & (0x8000 >> (j * 4 + i))) fill_rect(160 + i * 6, 36 + j * 6, 5, 5, colors[nxt]);
    draw_text(160, 72, "Arrows", 8); draw_text(160, 82, "Space:drop", 8);
    draw_text(160, 92, "P:pause N:new", 8);
    if (paused) draw_text(100, 60, "PAUSE", 14);
    if (over) {
        if (!recorded) { recorded = 1; place = hiscore_add("/var/tetris.hi", score); }   /* рекорд — в файл */
        draw_text(92, 100, "GAME OVER", 12); draw_text(92, 110, "N: again", 7);
        fill_rect(156, 20, 148, 66, 0);
        hiscore_draw("/var/tetris.hi", 160, 22, place);
        if (place) draw_text(160, 76, "NEW RECORD!", 10);
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Tetris needs a window: Runix > Games, or in Terminal: win tetris\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    unsigned last = ticks();
    draw();
    for (;;) {
        int changed = 0;
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'n' || k == 'N') new_game();
            if (k == 'p' || k == 'P') paused = !paused;
            if (!over && !paused) {
                if (k == KEY_LEFT && fits(px - 1, py, rot, cur)) px--;
                if (k == KEY_RIGHT && fits(px + 1, py, rot, cur)) px++;
                if (k == KEY_UP && fits(px, py, (rot + 1) % 4, cur)) rot = (rot + 1) % 4;
                if (k == KEY_DOWN && fits(px, py + 1, rot, cur)) { py++; score++; }
                if (k == ' ') { while (fits(px, py + 1, rot, cur)) { py++; score += 2; } lock_piece(); }
            }
            changed = 1;
        }
        int delay = 70 - level * 6;
        if (delay < 8) delay = 8;
        if (!over && !paused && (int)(ticks() - last) >= delay) {
            last = ticks();
            if (fits(px, py + 1, rot, cur)) py++; else lock_piece();
            changed = 1;
        }
        if (changed) draw();
        sleep_ms(20);
    }
}
