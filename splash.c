/* ============================================================
   splash.c — экран загрузки: логотип Runix, номер версии и
   полоса, которая растёт по мере того, как ядро включает части
   системы (файлы, модуль, звук, сеть...).
   Показывается, только когда дальше будет рабочий стол; при
   F8 и после аварии — обычный текстовый список [ OK ].
   ============================================================ */
#include "runix.h"

#define SPLASH_STEPS 7
static int on, step;

int splash_active(void) { return on; }

static void draw(const char *what)
{
    int W = SCREEN_W, H = SCREEN_H;
    for (int y = 0; y < H; y++) {                       /* фон: тёмно-синий переход сверху вниз */
        int r = 8 + y * 10 / H, g = 14 + y * 30 / H, b = 40 + y * 70 / H;
        for (int x = 0; x < W; x++) gfx_pixel(x, y, rgb_dither(r, g, b, x, y));
    }
    int s = H >= 600 ? 128 : 96;
    logo_draw((W - s) / 2, H / 2 - s - 30, s);
    char t[32];
    ksprintf(t, "Runix %s", T(RUNIX_VERSION));
    gfx_text16((W - gfx_tw(t)) / 2, H / 2 - 18, t, WHITE);
    int bw = 240, bx = (W - bw) / 2, by = H / 2 + 14;  /* полоса загрузки */
    gfx_rect(bx - 2, by - 2, bw + 4, 12, rgb_color(40, 60, 110));
    int fill = bw * (step > SPLASH_STEPS ? SPLASH_STEPS : step) / SPLASH_STEPS;
    for (int i = 0; i < fill; i++) {
        int r = 60 + i * 120 / bw, g = 160 + i * 60 / bw, b = 255;
        for (int j = 0; j < 8; j++) gfx_pixel(bx + i, by + j, rgb_dither(r, g, b, i, j));
    }
    if (what && what[0]) {
        char w[60];
        int n = 0;
        while (what[n] && what[n] != ':' && n < 50) { w[n] = what[n]; n++; }   /* "Network: AMD..." -> "Network" */
        w[n] = 0;
        const char *tw = T(w);
        gfx_text((W - gfx_tw(tw)) / 2, by + 18, tw, rgb_color(170, 190, 230));
    }
    const char *h = T("F8 - start menu");
    gfx_text((W - gfx_tw(h)) / 2, H - 20, h, rgb_color(90, 110, 160));
    gfx_show();
}

void splash_start(void)
{
    vga_graphics(fs_setting_get(SET_THEME) % THEMES);
    sysfont_load();                                     /* надписи — сглаженным шрифтом Runix */
    on = 1;
    step = 0;
    draw("");
}

void splash_step(const char *what)
{
    if (!on) return;
    step++;
    draw(what);
}

void splash_stop(void)                                   /* назад в текст (F8: меню запуска) */
{
    if (!on) return;
    on = 0;
    vga_text();
}

void splash_done(void) { on = 0; }                      /* дальше рисует экран входа — графика остаётся */
