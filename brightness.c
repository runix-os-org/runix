/* ============================================================
   brightness.c — яркость экрана (с 3.0).

   На ноутбуке с графикой Intel (PCI 0:02) — настоящая подсветка:
   регистр BLC_PWM_PCH_CTL2 (0xC8254): верхние 16 бит — максимум,
   нижние — сколько из него светить. Иначе (VirtualBox, другие
   видеокарты) — экран темнее программно (палитра, gfx.c).
     brightness        показать
     brightness 60     60%   (20..100)
   Сохраняется в настройках (SET_BRIGHT).
   ============================================================ */
#include "runix.h"

static volatile u32 *intel_reg(void)
{
    u32 id = pci_read(2, 0), cls = pci_read(2, 8);
    if ((id & 0xFFFF) != 0x8086 || (cls >> 24) != 0x03) return 0;
    if (gma_intel_old(id >> 16)) return 0;          /* (4.1) старые Intel GMA: регистра 0xC8254 у них нет (gma.c) */
    u32 lo = pci_read(2, 0x10), hi = (lo & 6) == 4 ? pci_read(2, 0x14) : 0;
    if (hi || !(lo & ~0xFu)) return 0;              /* регистры выше 4 ГБ — не достать */
    paging_map_4mb_nc((lo & ~0xFu) + 0xC8254);
    volatile u32 *r = (volatile u32 *)(unsigned long)((lo & ~0xFu) + 0xC8254);
    u32 v = *r;
    if ((v >> 16) == 0 || v == 0xFFFFFFFFu) return 0;
    return r;
}
int brightness_hw(void) { return gma_backlight_ok() || intel_reg() != 0; }

void brightness_set(int pct)
{
    if (pct < 20) pct = 20;
    if (pct > 100) pct = 100;
    volatile u32 *r = gma_backlight_ok() ? 0 : intel_reg();
    if (gma_backlight_set(pct)) gfx_set_brightness(100);   /* (4.1) GMA 950 / X3100 / 4500MHD */
    else if (r) { u32 max = *r >> 16; *r = max << 16 | (max * pct / 100); gfx_set_brightness(100); }
    else gfx_set_brightness(pct);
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
    kprintf("Brightness: %d%% (%s)\n", brightness_get(), brightness_hw() ? "laptop backlight, Intel graphics" : "software: the picture is made darker");
}
