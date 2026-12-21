/* stars — звёзды летят навстречу, пока не нажмёшь клавишу.
   Рисует через системный вызов put_at (сама в видеопамять
   программа писать не может — это память ядра). */
#include "app.h"

#define N 60
static int x[N], y[N], z[N];

int main(void)
{
    rnd_seed = ticks();
    clear();
    for (int i = 0; i < N; i++) { x[i] = rnd(160) - 80; y[i] = rnd(50) - 25; z[i] = 1 + rnd(32); }
    while (!key_ready()) {
        for (int i = 0; i < N; i++) {
            int sx = 40 + x[i] * 8 / z[i], sy = 12 + y[i] * 4 / z[i];
            if (sx >= 0 && sx < 80 && sy >= 0 && sy < 25) put_at(sx, sy, ' ', 7);  /* стереть */
            if (--z[i] < 1) { x[i] = rnd(160) - 80; y[i] = rnd(50) - 25; z[i] = 32; }
            sx = 40 + x[i] * 8 / z[i]; sy = 12 + y[i] * 4 / z[i];
            if (sx >= 0 && sx < 80 && sy >= 0 && sy < 25)
                put_at(sx, sy, z[i] < 8 ? '*' : z[i] < 20 ? '+' : '.', z[i] < 8 ? 15 : z[i] < 20 ? 11 : 8);
        }
        put_at(30, 24, ' ', 7);
        const char *msg = "STARS - press any key";
        for (int i = 0; msg[i]; i++) put_at(29 + i, 0, msg[i], 14);
        sleep_ms(40);
    }
    getkey();
    clear();
    return 0;
}
