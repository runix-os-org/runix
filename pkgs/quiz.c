/* ruinst: 1.0 | Mental math quiz: 10 questions, how fast can you answer? */
/* quiz — 10 примеров на сложение, вычитание и умножение. */
#include "../prog/app.h"

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    int right = 0, start = ticks();
    color(14); puts("Math quiz: 10 questions. Type the answer and press Enter.\n"); color(7);
    for (int q = 1; q <= 10; q++) {
        int a = 2 + rnd(20), b = 2 + rnd(20), op = rnd(3), ans;
        char sign = op == 0 ? '+' : op == 1 ? '-' : '*';
        if (op == 1 && b > a) { int t = a; a = b; b = t; }
        if (op == 2) { a = 2 + rnd(9); b = 2 + rnd(9); }
        ans = op == 0 ? a + b : op == 1 ? a - b : a * b;
        print_num(q); puts(") "); print_num(a); putc(' '); putc(sign); putc(' '); print_num(b); puts(" = ");
        char line[12];
        read_line(line, sizeof(line));
        if (to_int(line, 0) == ans && line[0]) { color(10); puts("   right!\n"); right++; beep(880, 50); }
        else { color(12); puts("   no, it is "); print_num(ans); puts("\n"); beep(200, 100); }
        color(7);
    }
    int sec = (ticks() - start) / 100;
    color(11);
    puts("\nResult: "); print_num(right); puts(" of 10 in "); print_num(sec); puts(" seconds. ");
    puts(right == 10 ? "Perfect!\n" : right >= 7 ? "Well done!\n" : "Keep practising!\n");
    color(7);
    return 0;
}
