/* RUNIX-RIGHTS: files   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* music — музыкальный плеер и редактор нот (в окне RuniDesk).

   Мелодия — это текст из букв-нот, как в команде PLAY у BASIC:
     C D E F G A B — ноты, R — пауза, # — диез
     цифра после ноты — длительность (1 целая, 2, 4, 8, 16), точка — в полтора раза дольше
     O4 — октава, > и < — выше и ниже, L8 — длительность по умолчанию, T120 — темп
   Файлы .mus лежат в /docs/music; двойной щелчок в Files открывает их здесь.

   Клавиши: буквы и цифры — дописать (нота сразу звучит),
   Backspace — стереть, Enter — играть / стоп, Ctrl+S — сохранить,
   Ctrl+N — очистить, Esc — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

#define MAX 900
static char tune[MAX + 1];
static int len;
static char file[80] = "song.mus";
static const char *msg = "Type notes: C D E F G A B";

static void load(void)
{
    int n = read_file(file, tune, MAX);
    if (n < 0) { n = 0; msg = "New melody"; } else msg = "Loaded";
    len = 0;
    for (int i = 0; i < n; i++) if (tune[i] >= ' ' && tune[i] < 127) tune[len++] = tune[i];
    tune[len] = 0;
}

/* "Пианино-ролл": каждая нота — полоска, выше нота — выше полоска */
static void roll(void)
{
    static const int semitone[7] = { 9, 11, 0, 2, 4, 5, 7 };
    int octave = 4, deflen = 4, x = 4;
    fill_rect(2, 62, 300, 52, 0);
    for (const char *s = tune; *s && x < 298; ) {
        int c = *s++;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == '>') { if (octave < 7) octave++; continue; }
        if (c == '<') { if (octave > 1) octave--; continue; }
        if (c == 'O' || c == 'L' || c == 'T') {
            int v = 0;
            while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0';
            if (c == 'O' && v >= 1 && v <= 7) octave = v;
            if (c == 'L' && v >= 1 && v <= 32) deflen = v;
            continue;
        }
        if ((c < 'A' || c > 'G') && c != 'R') continue;
        int n = c == 'R' ? -1 : semitone[c - 'A'];
        if (*s == '#' || *s == '+') { n++; s++; }
        int l = 0;
        while (*s >= '0' && *s <= '9') l = l * 10 + *s++ - '0';
        if (l < 1 || l > 32) l = deflen;
        int w = 32 / l;
        if (*s == '.') { w = w * 3 / 2; s++; }
        if (w < 2) w = 2;
        if (n >= 0) {
            int pitch = (octave - 2) * 12 + n;              /* 0..60 */
            int y = 110 - pitch * 46 / 60;
            if (y < 63) y = 63;
            fill_rect(x, y, w - 1, 3, 9 + n % 6);
        }
        x += w;
    }
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 7);
    fill_rect(0, 0, 304, 11, 1);
    draw_text(4, 2, "Music:", 14);
    draw_text(56, 2, file, 15);
    fill_rect(2, 14, 300, 46, 15);                           /* текст мелодии: 4 строки по 37 букв */
    int start = len > 37 * 4 - 1 ? len - (37 * 4 - 1) : 0;
    for (int i = start; i < len; i++) {
        char s[2] = { tune[i], 0 };
        int k = i - start;
        draw_text(4 + (k % 37) * 8, 16 + (k / 37) * 11, s, tune[i] >= 'A' && tune[i] <= 'G' ? 1 : 8);
    }
    int k = len - start;
    fill_rect(4 + (k % 37) * 8, 16 + (k / 37) * 11, 2, 8, 12);  /* курсор */
    roll();
    draw_text(2, 118, music_busy() ? "Enter:STOP" : "Enter:play", music_busy() ? 12 : 2);
    draw_text(90, 118, "^S save", 1);
    draw_text(156, 118, msg, 8);
}

int main(const char *args)
{
    while (*args == ' ') args++;
    if (*args) { int n = 0; while (args[n] && args[n] != ' ' && n < 78) { file[n] = args[n]; n++; } file[n] = 0; }
    if (!in_window()) {                         /* в консоли — просто сыграть файл */
        load();
        if (!len) { puts("music: no melody in "); puts(file); puts("\nUsage: music FILE.mus   (examples: /docs/music)\n"); return 1; }
        puts("Playing "); puts(file); puts(" ... any key stops\n");
        play(tune);
        while (music_busy() && !key_ready()) sleep_ms(50);
        music_stop();
        return 0;
    }
    load();
    int was_busy = 0;
    draw();
    for (;;) {
        int changed = 0;
        while (key_ready()) {
            int k = getkey();
            changed = 1;
            if (k == KEY_ESC) { music_stop(); return 0; }
            if (k == '\n') { if (music_busy()) music_stop(); else { play(tune); msg = "Playing..."; } }
            else if (k == 19) msg = write_file(file, tune, len) ? "Saved" : "Can't save";
            else if (k == 14) { len = 0; tune[0] = 0; msg = "Cleared"; }
            else if (k == '\b') { if (len) tune[--len] = 0; }
            else if (k >= ' ' && k < 127 && len < MAX) {
                if (k >= 'a' && k <= 'z') k -= 32;
                tune[len++] = k; tune[len] = 0;
                if (k >= 'A' && k <= 'G') {                 /* сразу услышать ноту */
                    char one[4] = { 'L', '8', (char)k, 0 };
                    music_stop();
                    play(one);
                }
            }
        }
        int busy = music_busy() > 0;
        if (busy != was_busy) { was_busy = busy; changed = 1; if (!busy) msg = "Ready"; }
        if (changed) draw();
        sleep_ms(40);
    }
}
