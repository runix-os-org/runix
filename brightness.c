/* ============================================================
   brightness.c — яркость экрана (с 3.0).

   На ноутбуке с графикой Intel — настоящая подсветка: старые GMA —
   gma.c, HD Graphics и новее — модуль igpu/ (4.7: у разных поколений
   регистры разные). Иначе (VirtualBox, другие видеокарты) — экран
   темнее программно (палитра, gfx.c).
     brightness        показать
     brightness 60     60%   (20..100)
   Сохраняется в настройках (SET_BRIGHT).
   ============================================================ */
#include "runix.h"

int brightness_hw(void) { return gma_backlight_ok() || kbd_op(KBD_PANEL, IG_LIGHTGET, 0) > 0; }

void brightness_set(int pct)
{
    if (pct < 20) pct = 20;
    if (pct > 100) pct = 100;
    int hw = gma_backlight_set(pct) || kbd_op(KBD_PANEL, IG_LIGHT, pct) > 0;     /* (4.1) GMA 950 / X3100 / 4500MHD; (4.7) HD Graphics и новее — igpu/ */
    gfx_set_brightness(hw ? 100 : pct);
    fs_setting_set(SET_BRIGHT, pct == 100 ? 0 : pct);
}
int brightness_get(void) { int b = fs_setting_get(SET_BRIGHT); return b >= 20 && b <= 100 ? b : 100; }
void brightness_restore(void) { if (brightness_get() != 100) brightness_set(brightness_get()); }

void cmd_brightness(char *arg)
{
    while (*arg == ' ') arg++;
    if (arg[0]) {
        int ok, v = atoi(arg, &ok);
        if (!ok || v < 1 || v > 100) { kprintf("Usage: brightness 20..100\n"); return; }
        brightness_set(v);
    }
    kprintf("Brightness: %d%% (%s)\n", brightness_get(), brightness_hw() ? radeon_card(0) ? "laptop backlight, AMD graphics" : "laptop backlight, Intel graphics" : "software: the picture is made darker");
}
