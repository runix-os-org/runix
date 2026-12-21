/* ruinst: 1.0 | A big clock in the middle of the screen */
/* bigclock — большие цифры из блоков 3x5. Любая клавиша — выход. */
#include "../prog/app.h"

/* цифры 0..9 и двоеточие: 5 строк по 3 точки (бит = блок) */
static const unsigned char font[11][5] = {
    {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
    {7,4,7,1,7},{7,4,7,5,7},{7,1,1,1,1},{7,5,7,5,7},{7,5,7,1,7},{0,2,0,2,0}
};

static void big(int x, int ch)
{
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < 3; c++) {
            int on = font[ch][r] & (4 >> c);
            for (int k = 0; k < 2; k++)                 /* каждая точка — 2x2 символа */
                for (int j = 0; j < 2; j++)
                    put_at(x + c * 2 + j, 7 + r * 2 + k, on ? (char)219 : ' ', 11);
        }
}

int main(const char *args)
{
    (void)args;
    clear();
    while (!key_ready()) {
        int t = time_hms();
        int d[8] = { t / 100000, t / 10000 % 10, 10, t / 1000 % 10, t / 100 % 10, 10, t / 10 % 10, t % 10 };
        for (int i = 0; i < 8; i++) big(10 + i * 8, d[i]);
        const char *m = "press any key";
        for (int i = 0; m[i]; i++) put_at(33 + i, 20, m[i], 8);
        sleep_ms(200);
    }
    getkey();
    clear();
    return 0;
}
