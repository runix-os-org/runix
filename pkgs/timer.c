/* ruinst: 1.0 | Countdown timer with a bell: timer 60 */
/* timer — обратный отсчёт: timer 30 (секунд), Esc — отмена. */
#include "../prog/app.h"

int main(const char *args)
{
    int left = to_int(args, 0);
    if (left <= 0) { puts("Usage: timer SECONDS   (for example: timer 30)\n"); return 1; }
    int end = ticks() + left * 100;
    puts("Esc - cancel\n");
    for (;;) {
        int sec = (end - ticks() + 99) / 100;
        if (sec < 0) sec = 0;
        puts("\r  ");
        color(14);
        print_num(sec / 60); putc(':'); if (sec % 60 < 10) putc('0'); print_num(sec % 60);
        color(7);
        puts("   ");
        if (sec == 0) break;
        if (key_ready() && getkey() == 27) { puts("\nCancelled.\n"); return 0; }
        sleep_ms(200);
    }
    color(10); puts("\nTime is up!\n"); color(7);
    for (int i = 0; i < 3; i++) { beep(1000, 150); sleep_ms(250); }
    return 0;
}
