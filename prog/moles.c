/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* moles — "Кроты": игра мышью в окне RuniDesk.
   Кроты выглядывают из норок — успейте щёлкнуть по кроту!
   30 секунд. Попал — +10, промах — -2. Пробел — заново, Q — выход.
   Без мыши: клавиши 1..9 — норки (как на цифровой клавиатуре). */
#include "app.h"
RUNIX_WINDOW_APP;

#define HOLES 9
static int up[HOLES], up_until[HOLES];
static int score, hits, misses, start, over, place;

static int hole_x(int i) { return 30 + (i % 3) * 80; }
static int hole_y(int i) { return 18 + (i / 3) * 34; }

static void num(int v, char *s)
{
    char t[8]; int k = 0, n = 0;
    if (v < 0) { s[n++] = '-'; v = -v; }
    do { t[k++] = '0' + v % 10; v /= 10; } while (v);
    while (k) s[n++] = t[--k];
    s[n] = 0;
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 2);                          /* трава */
    for (int i = 0; i < HOLES; i++) {
        int x = hole_x(i), y = hole_y(i);
        fill_rect(x, y + 14, 44, 10, 0);                   /* норка */
        if (up[i]) {
            fill_rect(x + 10, y, 24, 18, 6);               /* крот */
            fill_rect(x + 14, y + 4, 4, 4, 15); fill_rect(x + 26, y + 4, 4, 4, 15);
            pixel(x + 15, y + 5, 0); pixel(x + 27, y + 5, 0);
            fill_rect(x + 19, y + 10, 6, 4, 12);           /* нос */
        }
    }
    int left = over ? 0 : 30 - (ticks() - start) / 100;
    char s[48], t[12];
    int n = 0;
    const char *a = "Score ";
    while (*a) s[n++] = *a++;
    num(score, t); for (char *q = t; *q; q++) s[n++] = *q;
    a = "   Time ";
    while (*a) s[n++] = *a++;
    num(left, t); for (char *q = t; *q; q++) s[n++] = *q;
    s[n] = 0;
    fill_rect(0, 118, 304, 10, 0);
    draw_text(4, 119, s, 15);
    draw_text(200, 119, over ? "Space: again" : "Click moles!", over ? 14 : 7);
    if (over) {
        fill_rect(70, 6, 164, 100, 1);
        draw_text(110, 10, "TIME IS UP", 14);
        if (place) draw_text(106, 22, "NEW RECORD!", 10);
        hiscore_draw("/var/moles.hi", 90, 36, place);
    }
}

static void new_game(void)
{
    for (int i = 0; i < HOLES; i++) up[i] = 0;
    score = hits = misses = over = place = 0;
    start = ticks();
}

static void whack(int i)
{
    if (over) return;
    if (i >= 0 && up[i]) { up[i] = 0; score += 10; hits++; note(1200, 30); note(1600, 40); }
    else { score -= 2; misses++; note(150, 40); }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Moles live in a window: in RuniDesk open Runix > Games > Moles,\nor type in Terminal:  win moles\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == ' ' && over) new_game();
            if (k >= '1' && k <= '9') { static const int pad[9] = { 6, 7, 8, 3, 4, 5, 0, 1, 2 }; whack(pad[k - '1']); }
        }
        int mx, my, b = mouse_click(&mx, &my);
        if (b == 1) {
            int hit = -1;
            for (int i = 0; i < HOLES; i++)
                if (mx >= hole_x(i) && mx < hole_x(i) + 44 && my >= hole_y(i) && my < hole_y(i) + 24) hit = i;
            whack(hit);
        }
        int now = ticks();
        if (!over) {
            for (int i = 0; i < HOLES; i++) if (up[i] && now > up_until[i]) up[i] = 0;
            int speed = 2 + (now - start) / 1000;          /* к концу — чаще */
            if (rnd(12) < speed) {
                int i = rnd(HOLES);
                if (!up[i]) { up[i] = 1; up_until[i] = now + 70 + rnd(60) - (now - start) / 100; }
            }
            if (now - start >= 3000) { over = 1; place = hiscore_add("/var/moles.hi", score > 0 ? score : 0); play("T180 L8 O4 C E G O5 C"); }
        }
        draw();
        sleep_ms(50);
    }
}
