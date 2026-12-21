/* ruinst: 1.0 | Password generator: passgen 12 makes strong passwords */
/* passgen — придумать надёжные пароли: passgen (12 букв) или passgen 20. */
#include "../prog/app.h"

int main(const char *args)
{
    int n = to_int(args, 0);
    if (n < 6) n = 12;
    if (n > 40) n = 40;
    rnd_seed = ticks() * 2654435761u + time_hms();
    static const char set[] = "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789!@#$%&*?";
    color(14); puts("Five new passwords (letters, digits, signs):\n"); color(10);
    for (int k = 0; k < 5; k++) {
        puts("  ");
        for (int i = 0; i < n; i++) { rnd_seed ^= ticks(); putc(set[rnd(sizeof(set) - 1)]); }
        putc('\n');
    }
    color(7);
    puts("Tip: a long password is better than a complicated short one.\n");
    return 0;
}
