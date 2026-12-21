/* ruinst: 1.0 | Green rain of letters and digits falling down the screen */
/* rain — сверху падают "капли" из символов. Любая клавиша — выход. */
#include "../prog/app.h"

static int drop[80], speed[80];

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    clear();
    for (int x = 0; x < 80; x++) { drop[x] = -rnd(25); speed[x] = 1 + rnd(2); }
    int t = 0;
    while (!key_ready()) {
        for (int x = 0; x < 80; x++) {
            if (t % speed[x]) continue;
            int y = drop[x];
            char c = rnd(2) ? '0' + rnd(10) : 'A' + rnd(26);
            if (y >= 0 && y < 25) put_at(x, y, c, 15);                 /* голова — белая */
            if (y - 1 >= 0 && y - 1 < 25) put_at(x, y - 1, c, 10);     /* хвост — зелёный */
            if (y - 6 >= 0 && y - 6 < 25) put_at(x, y - 6, ' ', 2);    /* конец хвоста */
            if (++drop[x] > 31) { drop[x] = -rnd(10); speed[x] = 1 + rnd(2); }
        }
        t++;
        sleep_ms(50);
    }
    getkey();
    clear();
    return 0;
}
