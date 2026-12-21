/* bounce — мячики прыгают в окне RuniDesk.
   Щелчок мышью — новый мячик там, где щёлкнули. Пробел — тоже.
   Q — выход. Показывает графику в окне: pixel, fill_rect, draw_text. */
#include "app.h"
RUNIX_WINDOW_APP;

#define MAX 12
static int bx[MAX], by[MAX], dx[MAX], dy[MAX], col[MAX], n;

static void add(int x, int y)
{
    if (n == MAX) return;
    bx[n] = x; by[n] = y;
    dx[n] = rnd(2) ? 2 : -2; dy[n] = rnd(2) ? 1 : -1;
    if (rnd(2)) dx[n] = dx[n] / 2 * 3;
    col[n] = 9 + rnd(6);
    n++;
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) {
        puts("bounce draws pictures, so it needs a window.\n");
        puts("In RuniDesk: open Terminal and type  win bounce\n");
        puts("or open Files > bin > bounce.\n");
        return 1;
    }
    int W = win_width(), H = win_height();
    rnd_seed = ticks();
    add(40, 40); add(150, 70); add(250, 30);
    int frames = 0;
    for (;;) {
        fill_rect(0, 0, W, H, 1);                       /* синий фон */
        fill_rect(0, H - 10, W, 10, 2);                 /* зелёная "трава" */
        for (int i = 0; i < n; i++) {
            bx[i] += dx[i]; by[i] += dy[i];
            if (bx[i] < 4 || bx[i] > W - 5) { dx[i] = -dx[i]; beep(300 + i * 60, 10); }
            if (by[i] < 4 || by[i] > H - 15) { dy[i] = -dy[i]; }
            for (int y = -3; y <= 3; y++)               /* круглый мячик */
                for (int x = -3; x <= 3; x++)
                    if (x * x + y * y <= 10) pixel(bx[i] + x, by[i] + y, col[i]);
        }
        char s[32] = "balls: ";
        s[7] = '0' + n / 10; s[8] = '0' + n % 10; s[9] = 0;
        draw_text(4, 4, s, 15);
        draw_text(4, H - 9, "click: new ball   Q: quit", 14);
        int mx, my;
        if (mouse_click(&mx, &my)) add(mx, my);
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == 27) return 0;
            if (k == ' ') add(20 + rnd(W - 40), 20 + rnd(H - 40));
        }
        frames++;
        sleep_ms(30);
    }
}
