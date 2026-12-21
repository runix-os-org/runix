/* ruinst: 1.0 | Typing trainer: type the sentence, see your speed and mistakes */
/* typing — тренажёр печати: скорость (знаков в минуту) и ошибки. */
#include "../prog/app.h"

static const char *texts[] = {
    "the quick brown fox jumps over the lazy dog",
    "a kernel talks to the hardware so programs do not have to",
    "practice every day and your fingers will remember the keys",
    "small steps every day make a big journey",
};

int main(const char *args)
{
    (void)args;
    rnd_seed = ticks();
    const char *t = texts[rnd(4)];
    int n = str_len(t), pos = 0, errors = 0, start = 0;
    clear();
    text_at(2, 1, "TYPING TRAINER - type the text below (Esc - quit)", 14);
    text_at(2, 4, t, 8);
    while (pos < n) {
        put_at(2 + pos, 5, '^', 14);
        int k = getkey();
        if (k == 27) { clear(); return 0; }
        if (!start) start = ticks();                    /* время — с первой клавиши */
        if (k == t[pos]) {
            put_at(2 + pos, 4, t[pos], 10);
            put_at(2 + pos, 5, ' ', 7);
            pos++;
        } else { errors++; put_at(2 + pos, 4, t[pos] == ' ' ? '_' : t[pos], 0x4F); beep(200, 40); }
    }
    int cs = ticks() - start;                           /* сотые доли секунды */
    if (cs < 1) cs = 1;
    clear();
    color(11);
    puts("Done! Speed: "); print_num(n * 6000 / cs); puts(" characters per minute.\n");
    puts("Mistakes: "); print_num(errors); puts("\n");
    color(7);
    return 0;
}
