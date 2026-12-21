/* ruinst: 1.0 | Unit converter: km/miles, C/F, kg/pounds, cm/inches */
/* convert — перевести единицы: convert 10 km, convert 36.6 c, или без слов — меню. */
#include "../prog/app.h"

/* числа с одной цифрой после точки — храним "в десятых" */
static int read10(const char **p)
{
    int neg = 0, v = 0, f = 0;
    while (**p == ' ') (*p)++;
    if (**p == '-') { neg = 1; (*p)++; }
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    if (**p == '.' || **p == ',') { (*p)++; if (**p >= '0' && **p <= '9') f = *(*p)++ - '0'; while (**p >= '0' && **p <= '9') (*p)++; }
    v = v * 10 + f;
    return neg ? -v : v;
}

static void put10(int v)
{
    if (v < 0) { putc('-'); v = -v; }
    print_num(v / 10); putc('.'); putc('0' + v % 10);
}

static int lower_eq(const char *a, const char *b)
{
    while (*a && *b) { char c = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a; if (c != *b) return 0; a++; b++; }
    return !*b && (*a == 0 || *a == ' ' || *a == '\n');
}

static void conv(const char *s)
{
    int v = read10(&s);
    while (*s == ' ') s++;
    color(10);
    if (lower_eq(s, "km"))      { put10(v); puts(" km = "); put10(v * 1000 / 1609); puts(" miles\n"); }
    else if (lower_eq(s, "mi") || lower_eq(s, "miles")) { put10(v); puts(" miles = "); put10(v * 1609 / 1000); puts(" km\n"); }
    else if (lower_eq(s, "c"))  { put10(v); puts(" C = "); put10(v * 9 / 5 + 320); puts(" F\n"); }
    else if (lower_eq(s, "f"))  { put10(v); puts(" F = "); put10((v - 320) * 5 / 9); puts(" C\n"); }
    else if (lower_eq(s, "kg")) { put10(v); puts(" kg = "); put10(v * 2205 / 1000); puts(" pounds\n"); }
    else if (lower_eq(s, "lb") || lower_eq(s, "pounds")) { put10(v); puts(" pounds = "); put10(v * 1000 / 2205); puts(" kg\n"); }
    else if (lower_eq(s, "cm")) { put10(v); puts(" cm = "); put10(v * 100 / 254); puts(" inches\n"); }
    else if (lower_eq(s, "in") || lower_eq(s, "inches")) { put10(v); puts(" inches = "); put10(v * 254 / 100); puts(" cm\n"); }
    else { color(12); puts("Units: km mi c f kg lb cm in   (example: 10 km)\n"); }
    color(7);
}

int main(const char *args)
{
    if (args && args[0]) { conv(args); return 0; }
    color(14); puts("Unit converter. Type a number and units, e.g. 10 km, 36.6 c, 70 kg\n");
    puts("Units: km mi c f kg lb cm in. Empty line - quit.\n"); color(7);
    for (;;) {
        char line[40];
        puts("> ");
        read_line(line, sizeof(line));
        if (!line[0]) return 0;
        conv(line);
    }
}
