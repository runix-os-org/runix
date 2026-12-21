/* ruinst: 1.0 | Tic-tac-toe against the computer: keys 1-9 */
/* tictac — крестики-нолики. Вы — X, компьютер — O. Клетки — цифры 1..9. */
#include "../prog/app.h"

static char b[9];
static const int lines3[8][3] = { {0,1,2},{3,4,5},{6,7,8},{0,3,6},{1,4,7},{2,5,8},{0,4,8},{2,4,6} };

static char winner(void)
{
    for (int i = 0; i < 8; i++) {
        char c = b[lines3[i][0]];
        if (c != ' ' && c == b[lines3[i][1]] && c == b[lines3[i][2]]) return c;
    }
    for (int i = 0; i < 9; i++) if (b[i] == ' ') return 0;
    return '=';                                     /* ничья */
}

static void draw(void)
{
    clear();
    color(14); puts("T I C - T A C - T O E\n\n");
    for (int r = 0; r < 3; r++) {
        puts("   ");
        for (int c = 0; c < 3; c++) {
            int i = r * 3 + c;
            if (b[i] == 'X') color(12); else if (b[i] == 'O') color(11); else color(8);
            putc(' '); putc(b[i] == ' ' ? '1' + i : b[i]); putc(' ');
            color(7);
            if (c < 2) putc('|');
        }
        puts(r < 2 ? "\n  -----------\n" : "\n\n");
    }
}

/* ход компьютера: выиграть, помешать, центр, угол, любая */
static int best(void)
{
    for (int pass = 0; pass < 2; pass++) {
        char me = pass ? 'X' : 'O';
        for (int i = 0; i < 8; i++) {
            int n = 0, empty = -1;
            for (int k = 0; k < 3; k++) { char c = b[lines3[i][k]]; if (c == me) n++; else if (c == ' ') empty = lines3[i][k]; }
            if (n == 2 && empty >= 0) return empty;
        }
    }
    if (b[4] == ' ') return 4;
    static const int corners[4] = { 0, 2, 6, 8 };
    for (int t = 0; t < 4; t++) { int c = corners[rnd(4)]; if (b[c] == ' ') return c; }
    for (int i = 0; i < 9; i++) if (b[i] == ' ') return i;
    return -1;
}

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    for (;;) {
        for (int i = 0; i < 9; i++) b[i] = ' ';
        char w = 0;
        while (!w) {
            draw();
            puts("Your move (1-9, Esc - quit): ");
            int k = getkey();
            if (k == 27) { puts("\n"); return 0; }
            if (k < '1' || k > '9' || b[k - '1'] != ' ') continue;
            b[k - '1'] = 'X'; beep(660, 40);
            if ((w = winner())) break;
            b[best()] = 'O'; beep(440, 40);
            w = winner();
        }
        draw();
        if (w == 'X') { color(10); puts("You win!\n"); beep(880, 200); }
        else if (w == 'O') { color(12); puts("The computer wins.\n"); beep(200, 200); }
        else { color(14); puts("A draw.\n"); }
        color(7);
        puts("Again? (y/n) ");
        int k = getkey();
        puts("\n");
        if (k != 'y' && k != 'Y') return 0;
    }
}
