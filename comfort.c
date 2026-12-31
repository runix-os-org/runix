/* ============================================================
   comfort.c — удобства (4.7): тёплый экран вечером, экономный режим,
   здоровье батареи, пипетка для Рисования и окно «Своя тема».
   ============================================================ */
#include "runix.h"

void desk_render(void);
extern u16 ui_acc;                                /* desk.c: цвет заголовков и кнопок; 0 — от темы */
extern int eco_on;                                /* desk.c: 1 — без анимаций и прозрачности */
static void button(int x, int y, int w, int h, const char *s, u8 bg) { gfx_button(x, y, w, h, s, bg); }
static int inside(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }
static void onoff(int x, int y, int on) { gfx_switch(x, y, on); }

/* ---------- тёплый экран: меньше синего ----------
   SET_WARM: 0 — нет, 1 — вечером и ночью (20-7), 2 — всегда */
static void warm_apply(void)
{
    struct datetime t;
    int m = fs_setting_get(SET_WARM);
    rtc_read(&t);
    gfx_set_warm(m == 2 || (m == 1 && (t.hour >= 20 || t.hour < 7)));
}

/* ---------- экономный режим ----------
   Заряд 20% и меньше, зарядки нет: яркость ниже, без анимаций и прозрачности. Включили зарядку — всё как было.
   Прежняя яркость — в SET_ECO_B: переживёт и перезагрузку. SET_ECO: 1 — человек выключил */
static void eco_check(void)
{
    int p = 0, c = 0, bat = battery_read(&p, &c), was = fs_setting_get(SET_ECO_B), want = bat && !c && p <= (was ? 25 : 20) && fs_setting_get(SET_ECO) != 1;
    eco_on = want;
    if (want && !was) {
        int b = brightness_get();
        fs_setting_set(SET_ECO_B, b);
        if (b > 50) brightness_set(50);
        notify("Battery is low: saving power");
    } else if (!want && was) {
        if (brightness_get() == (was > 50 ? 50 : was)) brightness_set(was);   /* человек сам менял яркость — не трогать */
        fs_setting_set(SET_ECO_B, 0);
    }
}

static void bat_info(void)
{
    static char m[100];
    int p, c, i[3] = { 0, 0, 0 };
    if (!battery_read(&p, &c)) { notify("No battery: power from the wall"); return; }
    ksprintf(m, "%s %d%%%s", T("Battery:"), p, c ? T(", charging") : "");
    if (ath_call(6, 0, (char *)i) > 0 && i[0] >= 100 && i[1] > 0) {              /* сколько держит сейчас и сколько держала новой */
        int h = i[1] / (i[0] / 100);
        ksprintf(m + strlen(m), ". %s %d%%", T("Holds of the new one:"), h > 100 ? 100 : h);
    }
    notify(m);
}

/* ---------- пипетка: цвет любой точки экрана ---------- */
int pipette(int *r, int *g, int *b)
{
    int px, py, pb;
    do { mouse_get(&px, &py, &pb); sleep_ms(10); } while (pb & 3);
    while (key_ready()) getkey();
    for (;;) {
        char s[12];
        int sc = gfx_scale(), pw = gfx_phys_w(), ph = gfx_phys_h();
        desk_render();
        mouse_get(&px, &py, &pb);
        int X = px * sc >> 8, Y = py * sc >> 8;
        if (X >= pw) X = pw - 1;
        if (Y >= ph) Y = ph - 1;
        int k = Y * pw + X;
        u32 c = gfx_rgb(screen.p[k] | (screen.e ? (u32)screen.e[k] << 16 : 0));
        *r = c >> 16 & 255; *g = c >> 8 & 255; *b = c & 255;
        ksprintf(s, "#%02X%02X%02X", *r, *g, *b);
        int x = px + 14, y = py + 14;
        if (x + 90 > WORK_W) x = px - 100;
        if (y + 22 > TASKBAR_Y) y = py - 30;
        gfx_round(x, y, 90, 22, 5, DARKGRAY);
        gfx_rect(x + 4, y + 4, 14, 14, gfx_c24(*r, *g, *b)); gfx_frame(x + 3, y + 3, 16, 16, WHITE);
        gfx_text(x + 25, y + 7, s, WHITE);
        gfx_present(px, py);
        for (;;) {
            if (key_ready() && getkey() == KEY_ESC) { desk_redraw(); return 0; }
            int moved = mouse_get(&px, &py, &pb);
            if (pb & 1) {
                do { mouse_get(&px, &py, &pb); sleep_ms(10); } while (pb & 3);
                clip_set(s, 7);
                desk_redraw();
                return 1;
            }
            if (pb & 2) { desk_redraw(); return 0; }
            if (moved) break;
            sleep_ms(10);
        }
    }
}

/* (4.1) своя тема: 4 цвета по R, G, B и тёмная/светлая панель */
static const char *my_rows[4] = { "Title", "Buttons", "Background top", "Background bottom" };
static void mytheme_draw(int x, int ty)
{
    gfx_text(x + 6, ty, T("My theme: click < > to change the colors"), BLACK);
    for (int r = 0; r < 4; r++) {
        int y = ty + 18 + r * 22, o = SET_MYTHEME + r * 3, mul = r < 2 ? 1 : 4;
        gfx_text_fit(x + 6, y + 3, my_rows[r], BLACK, 120, 0);
        gfx_rect(x + 128, y, 24, 14, rgb_color(fs_setting_get(o) * mul, fs_setting_get(o + 1) * mul, fs_setting_get(o + 2) * mul));
        gfx_frame(x + 128, y, 24, 14, BLACK);
        static const char *rgb = "RGB";
        for (int c = 0; c < 3; c++) {
            int bx = x + 162 + c * 80;
            char v[8]; ksprintf(v, "%c %d", rgb[c], fs_setting_get(o + c) * mul);
            button(bx, y, 14, 13, "<", BLUE);
            gfx_text(bx + 17, y + 3, v, c == 0 ? RED : c == 1 ? GREEN : BLUE);
            button(bx + 60, y, 14, 13, ">", BLUE);
        }
    }
    int y = ty + 18 + 4 * 22;
    gfx_text_fit(x + 6, y + 3, "Dark panel", BLACK, 120, 0);
    onoff(x + 128, y, fs_setting_get(SET_MYTHEME + 12) == 1);
    button(x + 6, y + 26, 70, 14, T("Back"), GREEN);
}
static int mytheme_click(int x, int y)
{
    for (int r = 0; r < 4; r++) {
        int ry = 18 + r * 22, o = SET_MYTHEME + r * 3, max = r < 2 ? 255 : 63, step = r < 2 ? 15 : 4;
        for (int c = 0; c < 3; c++) {
            int bx = 162 + c * 80, v = fs_setting_get(o + c);
            if (inside(x, y, bx, ry, 14, 13)) v -= step;
            else if (inside(x, y, bx + 60, ry, 14, 13)) v += step;
            else continue;
            if (v < 0) v = 0;
            if (v > max) v = max;
            fs_setting_set(o + c, v);
            desk_set_look(10, desk_wallpaper());            /* сразу видно: палитра фона, заголовки, кнопки */
            return 0;
        }
    }
    int ry = 18 + 4 * 22;
    if (inside(x, y, 128, ry, 40, 13)) { fs_setting_set(SET_MYTHEME + 12, fs_setting_get(SET_MYTHEME + 12) == 1 ? 0 : 1); desk_set_look(10, desk_wallpaper()); return 0; }
    return inside(x, y, 6, ry + 26, 70, 14);
}

/* ---------- цвет системы от обоев ----------
   Смотрим точки фона через равные промежутки, раскладываем по 12 оттенкам: яркие и сочные весят больше.
   Берём самый заметный оттенок и делаем не слишком светлым — на нём белые буквы */
static int accent(void)
{
    u32 w[12] = { 0 }, s[12][3], best = 0;
    int k = 0, pw = gfx_phys_w(), W = WORK_W * gfx_scale() >> 8, H = TASKBAR_Y * gfx_scale() >> 8;
    u16 was = ui_acc;
    const u16 *p = vga_hires_bg();
    if (fs_setting_get(SET_AUTOCOL) != 1 || !vga_hires()) { ui_acc = 0; return was != 0; }
    memset(s, 0, sizeof(s));
    for (int j = 0; j < 40; j++)
        for (int i = 0; i < 60; i++) {
            u32 c = gfx_rgb(p[(j * H / 40) * pw + i * W / 60]);
            int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, mx = r > g ? r : g, mn = r < g ? r : g;
            if (b > mx) mx = b;
            if (b < mn) mn = b;
            int d = mx - mn;
            if (d < 24) continue;                            /* серое, белое, чёрное */
            int hue = mx == r ? (g - b) * 2 / d : mx == g ? 4 + (b - r) * 2 / d : 8 + (r - g) * 2 / d;
            hue = (hue + 12) % 12;
            w[hue] += d; s[hue][0] += r * d >> 4; s[hue][1] += g * d >> 4; s[hue][2] += b * d >> 4;
        }
    for (int i = 0; i < 12; i++) if (w[i] > best) { best = w[i]; k = i; }
    int r = 90, g = 96, b = 110;                             /* серые обои — серый цвет */
    if (best > 4000) {
        best = (best >> 4) + 1; r = s[k][0] / best; g = s[k][1] / best; b = s[k][2] / best;
        int l = (r * 77 + g * 150 + b * 29) >> 8;
        if (l > 112) { r = r * 112 / l; g = g * 112 / l; b = b * 112 / l; }
    }
    ui_acc = rgb16(r, g, b);
    return ui_acc != was;
}

/* вкладка «Экран»: цвет от обоев и две строки справа внизу */
static void screen_draw(int x, int ty)
{
    static const char *const wm[3] = { "Off", "Evening", "Always" };
    int m = fs_setting_get(SET_WARM) % 3;
    if (accent()) desk_redraw();                             /* обои сменили */
    if (vga_hires()) { gfx_text_fit(x + 280, ty + 26, T("Color from it"), BLACK, 98, 0); onoff(x + 380, ty + 23, fs_setting_get(SET_AUTOCOL) == 1); }
    gfx_text_fit(x + 244, ty + 136, T("Warm screen"), BLACK, 98, 0);
    button(x + 344, ty + 133, 76, 13, T(wm[m]), m ? BLUE : DARKGRAY);
    gfx_text_fit(x + 244, ty + 172, T("Save battery"), BLACK, 98, 0);
    onoff(x + 344, ty + 169, fs_setting_get(SET_ECO) != 1);
}
static int screen_click(int x, int y)
{
    if (inside(x, y, 344, 133, 76, 13)) { fs_setting_set(SET_WARM, (fs_setting_get(SET_WARM) + 1) % 3); warm_apply(); }
    else if (vga_hires() && inside(x, y, 380, 23, 40, 13)) { fs_setting_set(SET_AUTOCOL, fs_setting_get(SET_AUTOCOL) != 1); accent(); }
    else if (inside(x, y, 344, 169, 40, 13)) { fs_setting_set(SET_ECO, fs_setting_get(SET_ECO) != 1); eco_check(); }
    else return 0;
    desk_redraw();
    return 1;
}

long comfort_op(int op, int *a)
{
    switch (op) {
    case 4: { static int warm = -1, first; if (first++) usage_minute(); int w = gfx_warm, c = accent(); warm_apply(); eco_check(); if (c || w != gfx_warm || warm < 0) desk_redraw(); warm = 0; break; }   /* раз в минуту */
    case 5: bat_info(); break;
    case 6: screen_draw(a[0], a[1]); break;
    case 7: return screen_click(a[0], a[1]);
    case 8: mytheme_draw(a[0], a[1]); break;
    case 9: return mytheme_click(a[0], a[1]);
    }
    return 0;
}
