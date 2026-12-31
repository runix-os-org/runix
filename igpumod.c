/* ============================================================
   igpumod.c — (4.7) видеокарты Intel HD Graphics, UHD, Iris и AMD Radeon:
   яркость, размер картинки и второй монитор HDMI/DVI.
   Драйвер — отдельный модуль /sys/igpu.bin (папка igpu/), грузится
   только когда такая карта есть (wifi.c igpu_card). Нет модуля или
   мало памяти — всё работает, как раньше: экран от BIOS или UEFI.
   Зовут отсюда и из ядра: kbd_op(KBD_PANEL, IG_..., ...).
   ============================================================ */
#include "runix.h"
static int (*iapi)(int, int, char *);
static int base_w, base_h;

#if defined IGPU_TEST || defined RADEON_TEST    /* проверка в QEMU: регистры Kaby Lake — просто память, размер меняет видеокарта Bochs */
#define fake ((u32 *)0x1E000000)
static void test_mode(int w, int h) { outw(0x1CE, 4); outw(0x1CF, 0); outw(0x1CE, 1); outw(0x1CF, w); outw(0x1CE, 2); outw(0x1CF, h); outw(0x1CE, 3); outw(0x1CF, 32); outw(0x1CE, 4); outw(0x1CF, 0x41); }
#endif

static int start(void)
{
    static int tried;
    if (iapi) return 1;
    u32 pa = IGPU_PA; int amd = !igpu_card() && radeon_card(&pa);
    const char *file = amd ? "radeon.bin" : "igpu.bin";
    if ((!amd && !igpu_card()) || !vga_vesa || tried >= 2) return 0;
    tried++;
    if (!wifi_mb()) { klog("igpu: needs 512 MB of memory"); return 0; }
    u8 *t = (u8 *)(IGPU_BASE + 0xC0000);         /* сюда сжатый файл: сам модуль маленький */
    int (*f)(int, int, char *) = 0;
    for (int k = 0; k < 3 && !f; k++) {
        int n = wfw_read(file, t, 0x30000, k);
        if (n) f = (int (*)(int, int, char *))mod_load(file, IGPU_BASE, 0xC0000, n, t);
    }
    if (!f) { klog("graphics: no driver file /sys/igpu.bin or radeon.bin: start from the Runix flash drive once"); return 0; }
    int a[4] = { pci_cfg_r(pa, 0) >> 16, (int)pa, base_w = vga_vesa_w(), base_h = vga_vesa_h() };
#ifdef IGPU_TEST
    u32 r = 0x1E000000; int w = a[2], h = a[3];
    memset(fake, 0, 0x100000);
    a[0] = 0x5916; a[1] = 0x9D58;
    fake[0x6F000 / 4] = 1919; fake[0x6F00C / 4] = 1199; fake[0x7F008 / 4] = 0xC0000000u; fake[0x6F400 / 4] = 0x82000000u;
    fake[0x6001C / 4] = (u32)(w - 1) << 16 | (h - 1); fake[0x70188 / 4] = w * 4 / 64; fake[0x70190 / 4] = (u32)(h - 1) << 16 | (w - 1); fake[0x70180 / 4] = 0x84000000u;
    fake[0xC8250 / 4] = 0x80000000u; fake[0xC8254 / 4] = 0x03E803E8; fake[0xC7204 / 4] = 7;
#else
    int d = a[0], cik = amd && (d >> 8 == 0x13 || (d >= 0x6640 && d < 0x6660) || (d >= 0x67A0 && d < 0x67C0) || (d >= 0x9830 && d < 0x9860));
    if (!amd) a[1] = pci_cfg_r(0x80000000u | 31 << 11, 0) >> 16;         /* мост 00:1f.0: какой набор микросхем */
#ifdef RADEON_TEST
    u32 r = 0x1E000000;
#else
    u32 r = pci_bar_map(pa, amd ? (cik ? 0x24 : 0x18) : 0x10);           /* у Radeon регистры в BAR 2, с R7 — в BAR 5 */
#endif
#endif
    if (!r || f(0, (int)r, (char *)a) != 1) { klog("igpu: unknown graphics, left alone"); return 0; }
    iapi = f;
    return 1;
}

static const u16 size[][2] = { { 1920, 1200 }, { 1920, 1080 }, { 1680, 1050 }, { 1600, 900 }, { 1440, 900 }, { 1280, 1024 }, { 1280, 800 }, { 1280, 720 }, { 1024, 768 }, { 800, 600 } };
#define SIZES ((int)(sizeof(size) / sizeof(size[0])))
static int now;                                  /* 0 — как включил компьютер, иначе номер в size + 1 */
static int can(int i) { return !i || (iapi(5, size[i - 1][0] << 16 | size[i - 1][1], 0) == 1 && !(size[i - 1][0] == base_w && size[i - 1][1] == base_h)); }
static int apply(int i)
{
    int w = i ? size[i - 1][0] : base_w, h = i ? size[i - 1][1] : base_h;
    if (iapi(6, w << 16 | h, 0) != 1) return 0;
#if defined IGPU_TEST || defined RADEON_TEST
    test_mode(w, h);
#endif
    vga_vesa_size(w, h);
    now = i;
    return 1;
}
static void change(int d)                        /* Настройки: следующий размер, спросить, не ответили — вернуть */
{
    int res = fs_setting_get(SET_RES), was = now, i = now;
    do i = (i + (d < 0 ? SIZES : 1)) % (SIZES + 1); while (i != now && !can(i));
    if (i == now) { notify("Only this screen size works here"); return; }
    if (!apply(i)) return;
    desk_set_res(res);
    if (i) {
        desk_ask_until = timer_ticks() + 15 * TIMER_HZ;
        int ok = desk_ask("Screen size", "Does it look good? No answer: back in 15 s", "Yes", "No", 1);
        desk_ask_until = 0;
        if (!ok) { apply(was); desk_set_res(res); }
    }
    fs_setting_set(SET_NATIVE, now ? 10 + now : 1);
}

static void display(const char *arg)             /* команда display */
{
    int m = iapi(8, 0, 0);
    if (m < 0) { kprintf("Second monitor: this driver can not do it on this graphics yet.\n"); return; }
    if (!arg || !*arg) { kprintf("HDMI or DVI monitor: %s. Picture on it: %s.\ndisplay both | display laptop\n", m ? "plugged in" : "not found", iapi(10, 0, 0) ? "on" : "off"); return; }
    int on = !strcmp(arg, "both") ? 1 : !strcmp(arg, "laptop") ? 0 : -1;
    if (on < 0) { kprintf("display both | display laptop\n"); return; }
    if (on && !m) { kprintf("No HDMI or DVI monitor found.\n"); return; }
    if (iapi(9, on, 0) != 1) { kprintf("Could not switch the monitor on. More: gma\n"); return; }
    fs_setting_set(SET_DISPLAY, on ? 1 : 3);
    kprintf("Done.\n");
}

/* op 1 — при загрузке, 2 — кнопка в Настройках (b: -1 назад, 1 вперёд), дальше — IG_... из ядра. 0 — карта не наша */
long igpu_do(int op, long b)
{
    static int boot;
    if (op == 1) boot = 1;                       /* раньше флешка и диск ещё не готовы */
    if (!boot || !start()) return op == IG_LIGHTGET ? -1 : 0;
    switch (op) {
    case 1: {
        int i = fs_setting_get(SET_NATIVE) - 10;
        if (i > 0 && i <= SIZES && can(i)) apply(i);
        if (fs_setting_get(SET_DISPLAY) == 1) iapi(9, 1, 0);             /* сам не включаем: только если выбрали раньше */
        brightness_restore();
        return 1; }
    case 2: change((int)b); return 1;
    case IG_LIGHT: return iapi(2, (int)b, 0);
    case IG_LIGHTGET: return iapi(3, 0, 0);
    case IG_PANEL: return iapi(4, (int)b, 0);
    case IG_INFO: iapi(1, 0, 0); return 1;
    case IG_DISPLAY: display((const char *)b); return 1;
    }
    return 0;
}
