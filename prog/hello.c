/* hello — первая программа для Runix: спрашивает имя и здоровается.
   Она работает в кольце 3 и всё делает через системные вызовы. */
#include "app.h"

int main(void)
{
    char name[32];
    color(10);
    puts("Hello! I am a program loaded from /bin/hello.\n");
    color(7);
    puts("I run in ring 3 and ask the kernel for everything.\n");
    puts("What is your name? ");
    read_line(name, sizeof(name));
    color(14);
    puts("Nice to meet you, ");
    puts(name[0] ? name : "stranger");
    puts("!\n");
    color(7);
    int t = time_hms();
    puts("The time is ");
    print_num(t / 10000); putc(':');
    if (t / 100 % 100 < 10) putc('0');
    print_num(t / 100 % 100);
    puts(".\n");
    beep(660, 120);
    return 0;
}
