/* ruinst: 1.0 | A parrot repeats what you say: parrot hello */
/* parrot — попугай повторяет слова: parrot привет как дела */
#include "../prog/app.h"

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void line(char c, int n) { for (int i = 0; i < n; i++) putc(c); }

int main(const char *args)
{
    const char *words = args[0] ? args : "Type: parrot SOMETHING";
    int n = len(words);
    color(15);
    puts("  "); line('_', n + 2); puts("\n");
    puts(" < "); puts(words); puts(" >\n");
    puts("  "); line('-', n + 2); puts("\n");
    color(10);
    puts("     \\\n");
    puts("      \\   .--.\n");
    puts("         / o  >\n");
    puts("        (  \\_/\n");
    puts("         )  (\n");
    puts("        /    \\\n");
    color(14);
    puts("        ^^  ^^\n");
    color(7);
    beep(1200, 60);
    return 0;
}
