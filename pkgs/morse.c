/* ruinst: 1.0 | Plays text in Morse code with sound: morse SOS */
/* morse — азбука Морзе: точка — короткий звук, тире — длинный. */
#include "../prog/app.h"

static const char *code[36] = {
    ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..",
    "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-",
    "-.--", "--..", "-----", ".----", "..---", "...--", "....-", ".....", "-....",
    "--...", "---..", "----."
};

int main(const char *args)
{
    const char *t = args[0] ? args : "SOS";
    for (; *t; t++) {
        char c = *t;
        if (c >= 'a' && c <= 'z') c -= 32;
        const char *m = 0;
        if (c >= 'A' && c <= 'Z') m = code[c - 'A'];
        if (c >= '0' && c <= '9') m = code[26 + c - '0'];
        if (c == ' ') { puts("   "); sleep_ms(420); continue; }
        if (!m) continue;
        color(14); putc(c); color(7); puts(" ");
        for (; *m; m++) {
            color(11); putc(*m);
            beep(700, *m == '.' ? 80 : 240);
            sleep_ms(*m == '.' ? 160 : 320);
        }
        puts("  ");
        sleep_ms(240);
    }
    color(7);
    putc('\n');
    return 0;
}
