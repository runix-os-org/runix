/* ruinst: 1.0 | Roman numbers: roman 2026 -> MMXXVI, roman XIV -> 14 */
/* roman — римские числа в обе стороны. */
#include "../prog/app.h"

static const int val[13] = { 1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1 };
static const char *sym[13] = { "M", "CM", "D", "CD", "C", "XC", "L", "XL", "X", "IX", "V", "IV", "I" };

static int letter(char c)
{
    switch (c >= 'a' ? c - 32 : c) {
    case 'I': return 1; case 'V': return 5; case 'X': return 10; case 'L': return 50;
    case 'C': return 100; case 'D': return 500; case 'M': return 1000;
    }
    return 0;
}

static void one(const char *s)
{
    while (*s == ' ') s++;
    color(10);
    if (*s >= '0' && *s <= '9') {
        int v = to_int(s, 0);
        if (v < 1 || v > 3999) { color(12); puts("From 1 to 3999, please.\n"); color(7); return; }
        print_num(v); puts(" = ");
        for (int i = 0; i < 13; i++) while (v >= val[i]) { puts(sym[i]); v -= val[i]; }
        puts("\n");
    } else {
        int sum = 0;
        const char *p = s;
        for (; letter(*p); p++) { int a = letter(*p), b = letter(p[1]); sum += a < b ? -a : a; }
        if (!sum) { color(12); puts("Type a number (2026) or a Roman number (MMXXVI).\n"); color(7); return; }
        for (const char *q = s; q < p; q++) putc(*q >= 'a' ? *q - 32 : *q);
        puts(" = "); print_num(sum); puts("\n");
    }
    color(7);
}

int main(const char *args)
{
    if (args && args[0]) { one(args); return 0; }
    puts("Roman numbers. Type 2026 or MMXXVI. Empty line - quit.\n");
    for (;;) {
        char line[24];
        puts("> ");
        read_line(line, sizeof(line));
        if (!line[0]) return 0;
        one(line);
    }
}
