/* ruinst: 1.0 | Roll dice: dice 3 rolls three dice */
/* dice — бросить кубики: dice (один) или dice 4 (до шести). */
#include "../prog/app.h"

/* точки кубика в сетке 3x3 для значений 1..6 */
static const char *faces[7] = { "", "    o    ", "o       o", "o   o   o",
                                "o o   o o", "o o o o o", "o oo oo o" };

int main(const char *args)
{
    int n = to_int(args, 0);
    if (n < 1) n = 1;
    if (n > 6) n = 6;
    rnd_seed = ticks() * 31 + time_hms();
    int v[6], sum = 0;
    for (int i = 0; i < n; i++) { v[i] = 1 + rnd(6); sum += v[i]; }
    color(15);
    for (int row = 0; row < 5; row++) {                 /* рисуем кубики рядом */
        for (int i = 0; i < n; i++) {
            if (row == 0 || row == 4) puts(row == 0 ? " ------- " : " ------- ");
            else {
                putc('|');
                for (int c = 0; c < 3; c++) { putc(' '); putc(faces[v[i]][(row - 1) * 3 + c]); }
                puts(" |");
            }
            putc(' ');
        }
        putc('\n');
    }
    color(11);
    puts("Total: "); print_num(sum); puts("\n");
    color(7);
    beep(300 + sum * 40, 80);
    return 0;
}
