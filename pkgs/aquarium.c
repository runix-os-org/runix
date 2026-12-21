/* ruinst: 1.0 | Aquarium: fish swim on the screen, any key - quit */
/* aquarium — рыбки плавают в аквариуме. Любая клавиша — выход. */
#include "../prog/app.h"

#define W 78
#define H 20
static char scr[H][W + 1];

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    int fx[6], fy[6], dir[6];
    for (int i = 0; i < 6; i++) { fx[i] = rnd(W - 6); fy[i] = 1 + rnd(H - 4); dir[i] = rnd(2) ? 1 : -1; }
    int bx[4], by[4];
    for (int i = 0; i < 4; i++) { bx[i] = rnd(W); by[i] = rnd(H); }
    for (int t = 0; !key_ready(); t++) {
        for (int y = 0; y < H; y++) { for (int x = 0; x < W; x++) scr[y][x] = ' '; scr[y][W] = 0; }
        for (int x = 0; x < W; x++) scr[H - 1][x] = (x * 7 + 3) % 11 == 0 ? 'Y' : '_';   /* дно и водоросли */
        for (int i = 0; i < 4; i++) {                   /* пузырьки поднимаются */
            if (--by[i] < 0) { by[i] = H - 2; bx[i] = rnd(W); }
            scr[by[i]][bx[i]] = 'o';
        }
        for (int i = 0; i < 6; i++) {
            if (t % (1 + i % 3) == 0) fx[i] += dir[i];
            if (fx[i] < 0 || fx[i] > W - 6) { dir[i] = -dir[i]; fx[i] += 2 * dir[i]; }
            const char *f = dir[i] > 0 ? "><(((o>" : "<o)))><";
            for (int k = 0; k < 7 && fx[i] + k < W; k++) scr[fy[i]][fx[i] + k] = f[k];
        }
        clear();
        color(11);
        for (int y = 0; y < H - 1; y++) { puts(scr[y]); putc('\n'); }
        color(10); puts(scr[H - 1]); putc('\n');
        color(8); puts("Any key - quit");
        color(7);
        sleep_ms(150);
    }
    getkey();
    clear();
    return 0;
}
