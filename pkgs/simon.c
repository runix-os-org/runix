/* ruinst: 1.0 | Simon: repeat the growing melody of colours (keys 1-4) */
/* simon — "повтори": компьютер играет цвета со звуком, вы повторяете. */
#include "../prog/app.h"

static const int freq[4] = { 392, 523, 659, 784 };
static const int col[4] = { 10, 12, 14, 9 };
static const char *name[4] = { "1 GREEN", "2 RED", "3 YELLOW", "4 BLUE" };

static void show(int k)
{
    color(col[k]); puts("  "); puts(name[k]); puts("\n"); color(7);
    note(freq[k], 350); sleep_ms(450);
}

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks() * 7 + time_hms();
    int seq[64], n = 0;
    clear();
    color(14); puts("S I M O N\n"); color(7);
    puts("Listen and watch, then repeat with keys 1 2 3 4. Esc - quit.\n\n");
    sleep_ms(1500);
    for (;;) {
        seq[n++] = rnd(4);
        clear();
        color(14); puts("S I M O N   level "); print_num(n); puts("\n\n"); color(7);
        for (int i = 0; i < n; i++) show(seq[i]);
        puts("\nYour turn!\n");
        for (int i = 0; i < n; i++) {
            int k = getkey();
            if (k == 27) return 0;
            k -= '1';
            if (k < 0 || k > 3) { i--; continue; }
            note(freq[k], 200);
            if (k != seq[i]) {
                color(12); puts("\nWrong! You reached level "); print_num(n); puts(".\n"); color(7);
                note(150, 500);
                hiscore_add("/var/simon.hi", n - 1);
                return 0;
            }
        }
        color(10); puts("Right!\n"); color(7);
        sleep_ms(700);
        if (n == 64) { puts("You are a champion!\n"); return 0; }
    }
}
