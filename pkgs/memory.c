/* ruinst: 1.0 | Memory: open cards two at a time and find all the pairs */
/* memory — "найди пару": 16 карточек, 8 пар букв. Вводите номера двух карточек. */
#include "../prog/app.h"

static char card[16];
static int open_[16];

static void draw(int a, int b, int tries)
{
    clear();
    color(14); puts("M E M O R Y   tries: "); print_num(tries); puts("\n\n");
    for (int r = 0; r < 4; r++) {
        puts("  ");
        for (int c = 0; c < 4; c++) {
            int i = r * 4 + c;
            if (open_[i] || i == a || i == b) { color(i == a || i == b ? 14 : 10); putc('['); putc(card[i]); putc(']'); }
            else { color(8); putc('['); putc("abcdefghijklmnop"[i]); putc(']'); }
            puts("  ");
        }
        puts("\n\n");
    }
    color(7);
}

static int ask(int a, int tries)
{
    for (;;) {
        draw(a, -1, tries);
        puts(a < 0 ? "First card (a-p, Esc - quit): " : "Second card: ");
        int k = getkey();
        if (k == 27) return -2;
        if (k >= 'A' && k <= 'P') k += 32;
        k -= 'a';
        if (k >= 0 && k < 16 && !open_[k] && k != a) return k;
    }
}

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks() + time_hms();
    for (int i = 0; i < 16; i++) card[i] = 'A' + i / 2;
    for (int i = 15; i > 0; i--) { int j = rnd(i + 1); char t = card[i]; card[i] = card[j]; card[j] = t; }
    int found = 0, tries = 0;
    while (found < 8) {
        int a = ask(-1, tries); if (a == -2) return 0;
        int b = ask(a, tries);  if (b == -2) return 0;
        tries++;
        draw(a, b, tries);
        if (card[a] == card[b]) { open_[a] = open_[b] = 1; found++; color(10); puts("A pair!\n"); beep(880, 120); }
        else { color(12); puts("Not a pair.\n"); beep(220, 120); }
        color(7);
        sleep_ms(1200);
    }
    draw(-1, -1, tries);
    color(10); puts("All pairs found in "); print_num(tries); puts(" tries!\n"); color(7);
    return 0;
}
