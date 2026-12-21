/* ruinst: 1.0 | Guess the hidden word letter by letter before the man is drawn */
/* hangman — угадай слово по буквам. 7 ошибок — проигрыш. */
#include "../prog/app.h"

static const char *words[] = {
    "kernel", "floppy", "keyboard", "monitor", "program", "memory", "network",
    "printer", "window", "folder", "pixel", "packet", "button", "planet", "rocket"
};

static const char *pictures[8] = {
    "", " O", " O\n |", " O\n/|", " O\n/|\\", " O\n/|\\\n/", " O\n/|\\\n/ \\", " X\n/|\\\n/ \\"
};

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    const char *w = words[rnd(sizeof(words) / sizeof(words[0]))];
    int n = str_len(w), misses = 0;
    char open[16] = {0}, tried[27] = {0};
    for (;;) {
        clear();
        color(14); puts("H A N G M A N\n\n"); color(12);
        puts(pictures[misses]); puts("\n\n"); color(15);
        int left = 0;
        for (int i = 0; i < n; i++) {
            putc(open[i] ? w[i] : '_'); putc(' ');
            if (!open[i]) left++;
        }
        color(7); puts("\n\nTried: "); puts(tried); puts("\n");
        if (!left) { color(10); puts("You win!\n"); color(7); beep(880, 200); return 0; }
        if (misses == 7) { color(12); puts("You lost. The word was: "); puts(w); puts("\n"); color(7); return 0; }
        puts("Your letter (Esc - quit): ");
        int k = getkey();
        if (k == 27) { puts("\n"); return 0; }
        if (k >= 'A' && k <= 'Z') k += 32;
        if (k < 'a' || k > 'z') continue;
        int seen = 0;
        for (int i = 0; tried[i]; i++) if (tried[i] == k) seen = 1;
        if (seen) continue;
        tried[str_len(tried)] = k;
        int hit = 0;
        for (int i = 0; i < n; i++) if (w[i] == k) { open[i] = 1; hit = 1; }
        if (hit) beep(660, 60); else { misses++; beep(200, 120); }
    }
}
