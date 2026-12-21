/* ruinst: 1.0 | Draws a new random maze every time: walk it with the arrows */
/* maze — случайный лабиринт ("поиск в глубину": идём в случайную
   непосещённую сторону, ломая стену; тупик — возвращаемся назад).
   Пройди его стрелками от зелёного старта до красного выхода. */
#include "../prog/app.h"

#define CW 39               /* клеток по ширине: экран 79 колонок */
#define CH 11               /* по высоте: 23 строки */
static char wall[CH * 2 + 1][CW * 2 + 1];
static int stack_x[CW * CH], stack_y[CW * CH];

static void carve(void)
{
    for (int y = 0; y <= CH * 2; y++)
        for (int x = 0; x <= CW * 2; x++) wall[y][x] = 1;
    static char seen[CH][CW];
    int sp = 0;
    stack_x[0] = 0; stack_y[0] = 0; seen[0][0] = 1; wall[1][1] = 0;
    while (sp >= 0) {
        int cx = stack_x[sp], cy = stack_y[sp];
        int dirs[4], nd = 0;
        static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if (nx >= 0 && ny >= 0 && nx < CW && ny < CH && !seen[ny][nx]) dirs[nd++] = d;
        }
        if (!nd) { sp--; continue; }                    /* тупик — назад */
        int d = dirs[rnd(nd)];
        int nx = cx + dx[d], ny = cy + dy[d];
        wall[cy * 2 + 1 + dy[d]][cx * 2 + 1 + dx[d]] = 0;  /* ломаем стену */
        wall[ny * 2 + 1][nx * 2 + 1] = 0;
        seen[ny][nx] = 1;
        sp++; stack_x[sp] = nx; stack_y[sp] = ny;
    }
}

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    carve();
    clear();
    for (int y = 0; y <= CH * 2; y++)
        for (int x = 0; x <= CW * 2; x++)
            put_at(x, y + 1, wall[y][x] ? (char)219 : ' ', 3);
    int px = 1, py = 1, ex = CW * 2 - 1, ey = CH * 2 - 1, steps = 0;
    put_at(ex, ey + 1, 'X', 0x4F);
    text_at(0, 0, "MAZE - arrows to walk, Esc - quit", 14);
    while (!(px == ex && py == ey)) {
        put_at(px, py + 1, 2, 10);                      /* рожица */
        int k = getkey(), nx = px, ny = py;
        if (k == 27) { clear(); return 0; }
        if (k == 0x80) ny--;
        if (k == 0x81) ny++;
        if (k == 0x82) nx--;
        if (k == 0x83) nx++;
        if (!wall[ny][nx]) { put_at(px, py + 1, '.', 8); px = nx; py = ny; steps++; }
    }
    clear();
    color(10); puts("You found the exit in "); print_num(steps); puts(" steps!\n"); color(7);
    beep(880, 300);
    return 0;
}
