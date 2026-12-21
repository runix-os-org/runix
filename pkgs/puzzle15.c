/* ruinst: 1.0 | Fifteen puzzle: slide the tiles into order with the arrows */
/* puzzle15 — пятнашки. Стрелки двигают плитку в пустое место. */
#include "../prog/app.h"

static int b[16];

static void draw(int moves)
{
    text_at(30, 2, "F I F T E E N", 14);
    for (int i = 0; i < 16; i++) {
        int x = 26 + i % 4 * 7, y = 5 + i / 4 * 3;
        int attr = b[i] ? 0x1F : 0x07;                  /* белым на синем */
        for (int dy = 0; dy < 2; dy++)
            for (int dx = 0; dx < 6; dx++) put_at(x + dx, y + dy, ' ', attr);
        if (b[i]) {
            if (b[i] >= 10) put_at(x + 2, y, '0' + b[i] / 10, attr);
            put_at(x + 3, y, '0' + b[i] % 10, attr);
        }
    }
    char m[30] = "Moves: ";
    int i = 7, v = moves, d = 1;
    while (d * 10 <= v) d *= 10;
    for (; d; d /= 10) m[i++] = '0' + v / d % 10;
    m[i] = 0;
    text_at(26, 18, m, 7);
    text_at(26, 19, "Arrows - move, Esc - quit", 8);
}

static int solved(void)
{
    for (int i = 0; i < 15; i++) if (b[i] != i + 1) return 0;
    return 1;
}

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    for (int i = 0; i < 16; i++) b[i] = (i + 1) % 16;
    int e = 15;
    for (int k = 0; k < 400; k++) {                     /* перемешиваем настоящими ходами — */
        int d = rnd(4), t = -1;                         /* тогда головоломка всегда решаема */
        if (d == 0 && e % 4 > 0) t = e - 1;
        if (d == 1 && e % 4 < 3) t = e + 1;
        if (d == 2 && e > 3) t = e - 4;
        if (d == 3 && e < 12) t = e + 4;
        if (t >= 0) { b[e] = b[t]; b[t] = 0; e = t; }
    }
    int moves = 0;
    clear();
    for (;;) {
        draw(moves);
        if (solved()) { text_at(26, 21, "Solved! Great job!", 10); beep(880, 300); getkey(); break; }
        int k = getkey(), t = -1;
        if (k == 27) break;
        if (k == 0x83 && e % 4 > 0) t = e - 1;          /* вправо: плитка слева едет вправо */
        if (k == 0x82 && e % 4 < 3) t = e + 1;
        if (k == 0x81 && e > 3) t = e - 4;              /* вниз */
        if (k == 0x80 && e < 12) t = e + 4;             /* вверх */
        if (t >= 0) { b[e] = b[t]; b[t] = 0; e = t; moves++; beep(500, 20); }
    }
    clear();
    return 0;
}
