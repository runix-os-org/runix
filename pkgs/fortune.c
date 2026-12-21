/* ruinst: 1.2 | Prints a random wise saying about computers */
/* fortune — случайное изречение (все написаны для Runix). */
#include "../prog/app.h"

static const char *sayings[] = {
    "A kernel is just a program that never gets to say goodbye.",
    "Every big program was once a small program that worked.",
    "If the computer is slow, it is thinking. If it is fast, it is guessing.",
    "Read the error message. It is trying to help you.",
    "The best way to understand an interrupt is to be one.",
    "Save often. The power button does not ask questions.",
    "There are only two hard things: naming files and finding them later.",
    "Bugs hide where you are sure there are none.",
    "A floppy disk holds 1.44 MB and a lot of patience.",
    "First make it work. Then make it pretty. Then make it fast.",
};

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks() * 7 + time_hms();
    color(11);
    puts(sayings[rnd(sizeof(sayings) / sizeof(sayings[0]))]);
    puts("\n");
    color(7);
    return 0;
}
