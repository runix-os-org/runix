/* ruinst: 1.0 | Game of Life: cells are born and die by simple rules */
/* ============================================================
   life — клеточный автомат "Жизнь" (придумал Джон Конвей).
   Каждая клетка смотрит на 8 соседей:
     живая с 2 или 3 живыми соседями — живёт дальше,
     пустая ровно с 3 живыми соседями — рождается,
     остальные — умирают или остаются пустыми.
   Любая клавиша — выход.
   ============================================================ */
#include "../prog/app.h"

#define W 80
#define H 24
static unsigned char a[H][W], b[H][W];

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) a[y][x] = rnd(4) == 0;
    clear();
    int gen = 0;
    while (!key_ready()) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                put_at(x, y + 1, a[y][x] ? 'O' : ' ', a[y][x] ? 10 : 7);
        const char *t = "GAME OF LIFE - any key to exit   generation ";
        for (int i = 0; t[i]; i++) put_at(i, 0, t[i], 14);
        int g = gen, i = 50;
        do { put_at(i--, 0, '0' + g % 10, 14); g /= 10; } while (g);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                int n = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                        if ((dx || dy) && a[(y + dy + H) % H][(x + dx + W) % W]) n++;
                b[y][x] = a[y][x] ? (n == 2 || n == 3) : (n == 3);
            }
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) a[y][x] = b[y][x];
        gen++;
        sleep_ms(120);
    }
    getkey();
    clear();
    puts("Life ended after "); print_num(gen); puts(" generations.\n");
    return 0;
}
