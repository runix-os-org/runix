/* ruinst: 1.0 | Big letters: banner HELLO */
/* banner — пишет текст большими буквами (шрифт 5x5, свой).
   Понимает A..Z, 0..9, пробел, ! и ?. */
#include "../prog/app.h"

/* каждая буква — 5 строк по 5 точек (биты 4..0) */
static const unsigned char letters[26][5] = {
    {14,17,31,17,17},{30,17,30,17,30},{15,16,16,16,15},{30,17,17,17,30},{31,16,30,16,31},
    {31,16,30,16,16},{15,16,19,17,15},{17,17,31,17,17},{14,4,4,4,14},{1,1,1,17,14},
    {17,18,28,18,17},{16,16,16,16,31},{17,27,21,17,17},{17,25,21,19,17},{14,17,17,17,14},
    {30,17,30,16,16},{14,17,17,19,15},{30,17,30,18,17},{15,16,14,1,30},{31,4,4,4,4},
    {17,17,17,17,14},{17,17,17,10,4},{17,17,21,27,17},{17,10,4,10,17},{17,10,4,4,4},
    {31,2,4,8,31}
};
static const unsigned char digits[10][5] = {
    {14,19,21,25,14},{4,12,4,4,14},{14,1,14,16,31},{30,1,14,1,30},{18,18,31,2,2},
    {31,16,30,1,30},{14,16,30,17,14},{31,1,2,4,4},{14,17,14,17,14},{14,17,15,1,14}
};

static const unsigned char *glyph(char c)
{
    static const unsigned char blank[5], bang[5] = {4,4,4,0,4}, ask[5] = {14,1,6,0,4};
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == '!') return bang;
    if (c == '?') return ask;
    return blank;
}

int main(const char *args)
{
    const char *t = args[0] ? args : "RUNIX";
    int n = str_len(t);
    if (n > 13) n = 13;                                 /* 6 символов на букву, 80 колонок */
    static const int colors[6] = { 12, 14, 10, 11, 9, 13 };
    for (int row = 0; row < 5; row++) {
        for (int i = 0; i < n; i++) {
            color(colors[i % 6]);
            const unsigned char *g = glyph(t[i]);
            for (int b = 4; b >= 0; b--) putc(g[row] & (1 << b) ? (char)219 : ' ');
            putc(' ');
        }
        putc('\n');
    }
    color(7);
    return 0;
}
