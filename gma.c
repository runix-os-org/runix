/* ============================================================
   gma.c — (4.1) драйвер видеокарт Intel GMA старых ноутбуков
   (2005–2010): GMA 900/950 (915GM, 945GM) и GMA X3100 / 4500MHD
   (GM965, GM45) — например, Acer Aspire 5315.

   Картинку на экран Runix выводит через VESA (stub.asm), а этот
   драйвер умеет то, чего VESA не может:
     - настоящая подсветка экрана ноутбука (регистр BLC_PWM_CTL);
     - выключить панель совсем ("Экран выкл.": питание LVDS);
     - сведения о видеокарте и экране (команда gma);
     - (4.3) внешний монитор VGA: та же картинка на обоих экранах,
       только монитор или только ноутбук (команда display).
   Регистры — по открытой документации Intel (G35/GM45 PRM)
   и драйверу i915 из Linux.
   ============================================================ */
#include "runix.h"

static const struct { u16 dev; u8 gen; const char *name; } ids[] = {
    { 0x2592, 3, "Intel GMA 900 (915GM)" },
    { 0x27A2, 3, "Intel GMA 950 (945GM)" },
    { 0x27AE, 3, "Intel GMA 950 (945GME)" },
    { 0x2A02, 4, "Intel GMA X3100 (GM965)" },
    { 0x2A12, 4, "Intel GMA X3100 (GME965)" },
    { 0x2A42, 4, "Intel GMA 4500MHD (GM45)" },
    { 0, 0, 0 }
};

#define BLC_PWM_CTL2  0x61250   /* (gen4) бит 31 — подсветка вкл., бит 30 — "смешанный" режим */
#define BLC_PWM_CTL   0x61254   /* частота (максимум) и сколько светить */
#define PP_STATUS     0x61200   /* питание панели: бит 31 — включена */
#define PP_CONTROL    0x61204   /* бит 0 — включить панель */
#define LVDS          0x61180   /* выход на экран ноутбука: бит 31 — включён */
#define PIPEB_SRC     0x6101C   /* размер картинки (на панели ноутбука — канал B) */
#define HTOTAL_B      0x61000
#define VTOTAL_B      0x6100C
#define LBPC          0xF4      /* PCI: множитель подсветки ("смешанный" режим) */

static int inited, gen, pdev = -1;
static const char *gname;
static volatile u32 *mmio;

static u32 R(u32 o) { return mmio[o / 4]; }
static void W(u32 o, u32 v) { mmio[o / 4] = v; }

static void gma_init(void)
{
    if (inited) return;
    inited = 1;
    if (fs_setting_get(SET_GFX) == 1) return;      /* (4.1) set graphics to proc: драйвер видеокарты выключен */
    u32 id = pci_read(2, 0);
    if ((id & 0xFFFF) != 0x8086) return;
    for (int i = 0; ids[i].dev; i++)
        if (ids[i].dev == (id >> 16)) { gen = ids[i].gen; gname = ids[i].name; }
    if (!gen) return;
    u32 lo = pci_read(2, 0x10), hi = (lo & 6) == 4 ? pci_read(2, 0x14) : 0;
    if (!hi && !(lo & ~0xFu)) { gen = 0; return; }
    u32 base = hi ? pci_bar_map(0x80000000u | 2 << 11, 0x10) : lo & ~0xFu;      /* (4.7) выше 4 ГБ — через окно */
    if (!base) { gen = 0; return; }
    if (!hi) paging_map_4mb_nc(base);               /* регистры — без кэша */
    if (!hi && ((base + 0x80000 - 1) >> 22) != (base >> 22)) paging_map_4mb_nc(base + 0x80000 - 1);
    pdev = 2;
    mmio = (volatile u32 *)(unsigned long)base;
}

int gma_present(void) { gma_init(); return gen != 0; }
const char *gma_name(int dev_id) { for (int i = 0; ids[i].dev; i++) if (ids[i].dev == dev_id) return ids[i].name; return 0; }

/* Видеокарта Intel старше HD Graphics (у них подсветка не в 0xC8254 — там и регистров нет) */
int gma_intel_old(int dev)
{
    return (dev >= 0x2500 && dev < 0x3000) || (dev & 0xFF00) == 0x3500 || (dev & 0xFF00) == 0x7100 || (dev & 0xFFF0) == 0xA000 || dev == 0x8108;
}

/* ---------- подсветка ---------- */
static u32 bl_max(void)
{
    u32 c = R(BLC_PWM_CTL);
    return gen >= 4 ? c >> 16 : c >> 17;
}
int gma_backlight_ok(void) { return gma_present() && bl_max() > 0 && R(BLC_PWM_CTL) != 0xFFFFFFFFu; }

static void combination_off(void)              /* "смешанный" режим: множитель — на полную, управляем одной частью */
{
    int comb = gen >= 4 ? (R(BLC_PWM_CTL2) >> 30) & 1 : (R(BLC_PWM_CTL) >> 16) & 1;
    if (comb) { u32 v = pci_read(pdev, LBPC & ~3); pci_write(pdev, LBPC & ~3, (v & ~0xFFu) | 0xFF); }
}

int gma_backlight_set(int pct)
{
    if (!gma_backlight_ok()) return 0;
    if (pct < 5) pct = 5;
    if (pct > 100) pct = 100;
    combination_off();
    u32 max = bl_max(), lvl = max * pct / 100, c = R(BLC_PWM_CTL);
    if (lvl < 1) lvl = 1;
    if (gen >= 4) W(BLC_PWM_CTL, (c & ~0xFFFFu) | lvl);
    else          W(BLC_PWM_CTL, (c & ~0xFFFEu) | (lvl << 1));
    return 1;
}
int gma_backlight_get(void)
{
    if (!gma_backlight_ok()) return -1;
    u32 c = R(BLC_PWM_CTL), max = bl_max();
    u32 lvl = gen >= 4 ? (c & 0xFFFF) : (c & 0xFFFE) >> 1;
    return (int)(lvl * 100 / max);
}

/* ---------- питание панели ноутбука ---------- */
int gma_panel(int on)
{
    if (!gma_present() || !(R(LVDS) & 0x80000000u)) return 0;     /* не ноутбук или экран не на LVDS */
    u32 c = R(PP_CONTROL);
    W(PP_CONTROL, on ? (c | 1) : (c & ~1u));
    u32 t0 = timer_ticks();
    while (timer_ticks() - t0 < TIMER_HZ) {                        /* панель включается/гаснет по своим срокам (~0,5 с) */
        int st = (R(PP_STATUS) >> 31) & 1;
        if (st == on) break;
        __asm__ volatile("pause");
    }
    return 1;
}

/* ---------- сведения: команда gma ---------- */
void cmd_gma(char *arg)
{
    if (!gma_present() && kbd_op(KBD_PANEL, IG_INFO, 0)) return;                    /* (4.7) HD Graphics и новее */
    (void)arg;
    if (!gma_present()) {
        u32 id = pci_read(2, 0);
        if ((id & 0xFFFF) == 0x8086) kprintf("Intel graphics %x: not a GMA 900/950/X3100/4500MHD - this driver is for those.\n", id >> 16);
        else kprintf("No Intel GMA graphics (900/950/X3100/4500MHD) here.\n");
        return;
    }
    kprintf("Graphics: %s, generation %d, registers at %x\n", gname, gen, (u32)(unsigned long)mmio);
    u32 src = R(PIPEB_SRC), ht = R(HTOTAL_B), vt = R(VTOTAL_B);
    int lvds = (R(LVDS) >> 31) & 1;
    kprintf("Laptop panel (LVDS): %s", lvds ? "on" : "off / not used");
    if (lvds) kprintf(", %dx%d, picture %dx%d", (ht & 0xFFF) + 1, (vt & 0xFFF) + 1, (src >> 16) + 1, (src & 0xFFFF) + 1);
    kprintf("\nPanel power: %s\n", (R(PP_STATUS) >> 31) ? "on" : "off");
    if (gma_backlight_ok()) kprintf("Backlight: %d%% (hardware, max %u)\n", gma_backlight_get(), bl_max());
    else kprintf("Backlight: not set up by the BIOS - Runix darkens the picture instead\n");
    if (vga_vesa) kprintf("Screen: VESA %dx%d\n", vga_vesa_w(), vga_vesa_h());
}

/* ---------- (4.3) внешний монитор (VGA, разъём на ноутбуке) ----------
   Экран ноутбука (LVDS) работает от своего канала (pipe) — обычно B.
   Монитору даём второй канал с теми же размерами и частотой: он берёт
   картинку из той же памяти, поэтому на обоих экранах одно и то же.
   Делители частоты для монитора — режим DAC (у экрана ноутбука — LVDS). */
#define ADPA        0x61100     /* выход VGA: бит 31 вкл., 30 — канал B */
#define HOTPLUG_EN  0x61110     /* бит 3 — проверить, есть ли монитор */
#define HOTPLUG_ST  0x61114     /* биты 9:8 — монитор (0 — нет) */
#define PIPE(o, b)  ((o) + ((b) ? 0x1000 : 0))
#define DPLL(b)     ((b) ? 0x6018 : 0x6014)
#define FP0(b)      ((b) ? 0x6048 : 0x6040)
#define PCONF(b)    PIPE(0x70008, b)
#define PLANE(o, b) PIPE(0x70180 + (o), b)          /* 0 упр., 4 смещение, 8 шаг строки, 0x1C начало, 0x24 плитки */

int gma_monitor(void)                               /* 1 — монитор вставлен, 0 — нет, -1 — не узнать */
{
    if (!gma_present() || gen < 4) return -1;
    W(HOTPLUG_EN, R(HOTPLUG_EN) | 8);
    u32 t0 = timer_ticks();
    while ((R(HOTPLUG_EN) & 8) && timer_ticks() - t0 < TIMER_HZ) __asm__ volatile("pause");
    int on = (R(HOTPLUG_ST) >> 8 & 3) != 0;
    W(HOTPLUG_ST, 1 << 11);                         /* сбросить отметку */
    return on;
}
static int panel_pipe(void) { return (R(LVDS) >> 30) & 1; }
int gma_vga_on(void) { return gma_present() && (R(LVDS) & 0x80000000u) && (R(ADPA) >> 31); }

static void vga_off(void)
{
    int b = !panel_pipe();
    W(ADPA, (R(ADPA) & ~0x80000000u) | (3 << 10));
    if (R(PLANE(0, b)) >> 31) { W(PLANE(0, b), R(PLANE(0, b)) & ~0x80000000u); W(PLANE(0x1C, b), R(PLANE(0x1C, b))); }
    if (R(PCONF(b)) >> 31) { W(PCONF(b), R(PCONF(b)) & ~0x80000000u); sleep_ms(40); }
    W(DPLL(b), R(DPLL(b)) & ~0x80000000u);
}

static int vga_clone(void)
{
    int a = panel_pipe(), b = !a;
    u32 d = R(DPLL(a)), fp = R(FP0(a));
    int p1 = 1; u32 p = (d >> 16) & 0xFF; if (!p) return 0;
    while (!(p & 1)) { p >>= 1; p1++; }
    int lv = ((d >> 26) & 3) == 2, p2 = lv ? ((d >> 24) & 1 ? 7 : 14) : ((d >> 24) & 1 ? 5 : 10);
    int n = (fp >> 16) & 0x3F, m1 = (fp >> 8) & 0x3F, m2 = fp & 0x3F;
    int dot = 96000 * (5 * (m1 + 2) + (m2 + 2)) / (n + 2) / (p1 * p2);     /* частота точек, кГц */
    /* делители для VGA (DAC): ищем ближайшую частоту, как драйвер i915 */
    int P2 = dot < 200000 ? 10 : 5, best = 1 << 30, bn = 0, bm1 = 0, bm2 = 0, bp1 = 0;
    for (int M1 = 8; M1 <= 18; M1++) for (int M2 = 3; M2 <= 7; M2++) for (int N = 1; N <= 6; N++) for (int P1 = 1; P1 <= 8; P1++) {
        int m = 5 * (M1 + 2) + (M2 + 2); if (m < 70 || m > 120 || M2 >= M1) continue;
        int vco = 96000 * m / (N + 2); if (vco < 1400000 || vco > 2800000) continue;
        int e = vco / (P1 * P2) - dot; if (e < 0) e = -e;
        if (e < best) { best = e; bn = N; bm1 = M1; bm2 = M2; bp1 = P1; }
    }
    if (!bm1 || best > dot / 100) return 0;
    vga_off();
    u32 nfp = (bn << 16) | (bm1 << 8) | bm2;
    W(FP0(b), nfp); W(FP0(b) + 4, nfp);
    u32 nd = 0x80000000u | (1 << 28) | (1 << 26) | (6 << 9) | (P2 == 5 ? 1 << 24 : 0) | ((1u << (bp1 - 1)) << 16);
    for (int i = 0; i < 3; i++) { W(DPLL(b), nd); sleep_ms(1); }
    W(DPLL(b) + 8, 0);                                                          /* DPLL_MD: без умножения */
    for (u32 o = 0; o <= 0x14; o += 4) W(PIPE(0x60000 + o, b), R(PIPE(0x60000 + o, a)));   /* размеры и синхроимпульсы */
    W(PIPE(0x6001C, b), R(PIPE(0x6001C, a)));
    W(PCONF(b), (R(PCONF(a)) & 0x000000E0u) | 0x80000000u);
    int src = (R(PLANE(0, 0)) >> 31) && ((R(PLANE(0, 0)) >> 24 & 3) == (u32)a) ? 0 : 1;   /* какая плоскость рисует экран ноутбука */
    int dst = !src;
    W(PLANE(8, dst), R(PLANE(8, src))); W(PLANE(4, dst), R(PLANE(4, src))); W(PLANE(0x24, dst), R(PLANE(0x24, src)));
    W(PLANE(0, dst), (R(PLANE(0, src)) & ~(3u << 24)) | ((u32)b << 24) | 0x80000000u);
    W(PLANE(0x1C, dst), R(PLANE(0x1C, src)));                                   /* начало — последним: тогда всё вступает в силу */
    u32 lv_pol = R(LVDS);
    W(ADPA, 0x80000000u | ((u32)b << 30) | ((lv_pol >> 20) & 1 ? 0 : 16) | ((lv_pol >> 21) & 1 ? 0 : 8));
    return 1;
}

/* mode: 0 — только ноутбук, 1 — оба (одно и то же), 2 — только монитор */
int gma_display(int mode)
{
    if (!gma_present() || !(R(LVDS) & 0x80000000u)) return 0;
    if (mode == 0) { vga_off(); gma_panel(1); return 1; }
    if (!gma_vga_on() && !vga_clone()) return 0;
    gma_panel(mode == 1);
    return 1;
}
void gma_display_boot(void)                         /* при включении: монитор вставлен — показать и на нём */
{
    int m = fs_setting_get(SET_DISPLAY);
    if (m == 3) return;                              /* «только ноутбук» — как настроил BIOS */
    if (gma_monitor() == 1) gma_display(1);      /* «только монитор» сам не включаем: вдруг монитор не тянет */
}

void cmd_display(char *arg)
{
    if (!gma_present() && kbd_op(KBD_PANEL, IG_DISPLAY, (long)arg)) return;         /* (4.7) HD Graphics и новее */
    if (!gma_present() || !(R(LVDS) & 0x80000000u)) { kprintf("External monitor: only on laptops with Intel GMA 950/X3100/4500MHD (gma).\n"); return; }
    int mon = gma_monitor();
    if (!arg || !*arg) {
        kprintf("VGA monitor: %s. Picture on it: %s. Laptop screen: %s.\n", mon < 0 ? "unknown" : mon ? "plugged in" : "not found",
                gma_vga_on() ? "on" : "off", (R(PP_STATUS) >> 31) ? "on" : "off");
        kprintf("display both | display monitor | display laptop  (same picture; the monitor gets the laptop's size)\n");
        return;
    }
    int m = !strcmp(arg, "laptop") ? 0 : !strcmp(arg, "both") ? 1 : !strcmp(arg, "monitor") ? 2 : -1;
    if (m < 0) { kprintf("display both | monitor | laptop\n"); return; }
    if (m == 2 && mon == 0) { kprintf("No VGA monitor found - the laptop screen stays on.\n"); return; }
    if (!gma_display(m)) { kprintf("Could not switch (unusual screen setup).\n"); return; }
    if (m == 2) {                                    /* монитор не показывает — через 15 с вернуть экран ноутбука */
        kprintf("Press any key if you see this on the monitor (15 s, else back to the laptop screen)...\n");
        u32 t0 = timer_ticks(); int ok = 0;
        while (timer_ticks() - t0 < 15 * TIMER_HZ) { if (key_ready()) { getkey(); ok = 1; break; } sleep_ms(50); }
        if (!ok) { gma_display(1); kprintf("Back to both screens.\n"); m = 1; }
    }
    fs_setting_set(SET_DISPLAY, m == 0 ? 3 : m);
    kprintf("Done.\n");
}
