/* primes — считает простые числа (долгая работа для процессора).
   primes 10000000 — до десяти миллионов (дольше).
   Попробуйте:  primes      — на первом процессоре (вместе с ядром)
                cpu2 primes — на втором: рабочий стол не тормозит */
#include "app.h"

int main(const char *args)
{
    int n = to_int(args, 0), c = 0;
    if (n < 1000) n = 3000000;
    puts("Counting prime numbers below "); print_num(n); puts("...\n");
    int t0 = ticks();
    for (int k = 2; k < n; k++) {
        int p = 1;
        for (int d = 2; d * d <= k; d++) if (k % d == 0) { p = 0; break; }
        c += p;
        if (k % 1000000 == 0) { putc('.'); }
    }
    int ms = (ticks() - t0) * 10;
    puts("\nFound "); print_num(c); puts(" primes in "); print_num(ms); puts(" ms.\n");
    return 0;
}
