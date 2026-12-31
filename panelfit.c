/* ============================================================
   panelfit.c — (4.7) экран ноутбука точка в точку.

   BIOS многих ноутбуков с Intel GM965/GM45 (например, Acer Aspire
   5315) не знает в VESA родной размер широкого экрана 1280x800:
   даёт 1024x768, а видеокарта растягивает картинку на всю панель —
   круги становятся овалами. Панель при этом уже работает на своём
   размере (HTOTAL/VTOTAL), растягивает "подгонщик" (PFIT).
   Здесь: выключить панель и канал, подгонщик — выкл., размер
   картинки и шаг строки — родные, включить обратно.
   Порядок — как в драйвере i915 из Linux.
   ============================================================ */
#include "runix.h"

#define LVDS_    0x61180
#define PFIT_CTL 0x61230                        /* бит 31 — растягивать */
#define P(o, b)  ((o) + ((b) ? 0x1000 : 0))
#define SRC(b)   P(0x6001C, b)                  /* размер картинки */
#define CONF(b)  P(0x70008, b)                  /* канал: бит 31 вкл., 30 — работает */
#define PL(o, n) P(0x70180 + (o), n)            /* плоскость: 0 упр., 4 смещение, 8 шаг строки, 0x1C начало */

static volatile u32 *io;
static int pipe_, plane, bw, bh, nw, nh, state;  /* state: 0 не смотрели, 1 можно, -1 нельзя */
static u32 old_pfit, old_src, old_stride;
static int native_on;

#ifdef PANEL_TEST                               /* проверка в QEMU: регистры — просто память, размер меняет видеокарта Bochs */
#define fake ((u32 *)0x1E000000)                /* свободная память машины с 512 МБ */
static void test_mode(int w, int h) { outw(0x1CE, 4); outw(0x1CF, 0); outw(0x1CE, 1); outw(0x1CF, w); outw(0x1CE, 2); outw(0x1CF, h); outw(0x1CE, 3); outw(0x1CF, 32); outw(0x1CE, 4); outw(0x1CF, 0x41); }
#endif

static u32 stolen_mb(void)                      /* память, отданная BIOS видеокарте (GGC) */
{
    static const u8 mb[8] = { 0, 1, 4, 8, 16, 32, 48, 64 };
    u32 f = pci_read(0, 0x50) >> 20 & 15;
    return f < 8 ? mb[f] : 64;
}

static void look(void)
{
    if (state) return;
    state = -1;
    if (!vga_vesa) return;
#ifdef PANEL_TEST
    io = fake; fake[LVDS_ / 4] = 0xC0000000u; fake[P(0x60000, 1) / 4] = 1279; fake[P(0x6000C, 1) / 4] = 799; fake[PFIT_CTL / 4] = 0xA0000000u;
    fake[SRC(1) / 4] = (u32)(vga_vesa_w() - 1) << 16 | (vga_vesa_h() - 1); fake[PL(0, 0) / 4] = 0xD9000000u; fake[PL(8, 0) / 4] = vga_vesa_w() * 4; fake[CONF(1) / 4] = 0xC0000000u;
    u32 mb = 8;
#else
    u32 id = pci_read(2, 0);
    if (!gma_present() || (id != 0x2A028086u && id != 0x2A128086u && id != 0x2A428086u)) return;   /* GM965, GME965, GM45 */
    io = (volatile u32 *)(unsigned long)(pci_read(2, 0x10) & ~0xFu);      /* страницы уже открыл gma.c */
    u32 mb = stolen_mb();
#endif
    if (!(io[LVDS_ / 4] >> 31)) return;                                   /* экран не на LVDS */
    pipe_ = io[LVDS_ / 4] >> 30 & 1;
    plane = (io[PL(0, 0) / 4] >> 31) && (int)(io[PL(0, 0) / 4] >> 24 & 3) == pipe_ ? 0 : 1;
    u32 c = io[PL(0, plane) / 4];
    bw = vga_vesa_w(); bh = vga_vesa_h();
    nw = (io[P(0x60000, pipe_) / 4] & 0xFFF) + 1;
    nh = (io[P(0x6000C, pipe_) / 4] & 0xFFF) + 1;
    old_pfit = io[PFIT_CTL / 4]; old_src = io[SRC(pipe_) / 4]; old_stride = io[PL(8, plane) / 4];
    if (!(c >> 31) || (c >> 24 & 3) != (u32)pipe_ || (c & 0x400)) return;                 /* плоскость наша, без "плиток" */
    if (old_src != ((u32)(bw - 1) << 16 | (bh - 1)) || old_stride != (u32)bw * 4) return;    /* всё так, как мы думаем */
    if (!(old_pfit >> 31) || (nw == bw && nh == bh)) return;                                 /* не растянуто */
    if (nw < bw || nh < bh || nw > 1920 || nh > 1200 || (nw & 15)) return;
    if (1 + BOOT_MEM_KB / 1024 < 127) return;                                                /* буферы больших экранов — в 104..112 МБ */
    u32 at = (io[PL(0x1C, plane) / 4] & ~0xFFFu) + io[PL(4, plane) / 4];
    if (at + (u32)nw * nh * 4 > (mb ? mb - 1 : 0) << 20) return;                             /* поместится (последний МБ — таблица видеокарты) */
    state = 1;
}

static void apply(int native)
{
    int w = native ? nw : bw, h = native ? nh : bh, both = gma_vga_on();
    if (both) gma_display(0);                                   /* монитор VGA показывает ту же картинку — включим потом заново */
    gma_panel(0);
    io[PL(0, plane) / 4] &= ~0x80000000u;
    io[PL(0x1C, plane) / 4] = io[PL(0x1C, plane) / 4];          /* запись начала — плоскость выключится */
    sleep_ms(40);
    io[CONF(pipe_) / 4] &= ~0x80000000u;
#ifndef PANEL_TEST
    for (int i = 0; i < 20 && (io[CONF(pipe_) / 4] >> 30 & 1); i++) sleep_ms(10);
#endif
    io[PFIT_CTL / 4] = native ? 0 : old_pfit;
    io[SRC(pipe_) / 4] = (u32)(w - 1) << 16 | (h - 1);
    io[PL(8, plane) / 4] = (u32)w * 4;
    io[CONF(pipe_) / 4] |= 0x80000000u;
    sleep_ms(40);
#ifdef PANEL_TEST
    test_mode(w, h);
#endif
    native_on = native;
    vga_vesa_size(w, h);                                        /* ядру: теперь экран такой (и чёрный) */
    io[PL(0, plane) / 4] |= 0x80000000u;
    io[PL(0x1C, plane) / 4] = io[PL(0x1C, plane) / 4];
    gma_panel(1);
    if (both) gma_display(1);
}

/* Видеокарта взяла новый размер? Канал работает, растягивание выключено, питание панели есть */
static int good(void)
{
#ifndef PANEL_TEST
    for (int i = 0; i < 100; i++) {
        if ((io[CONF(pipe_) / 4] >> 30) == 3 && (io[0x61200 / 4] >> 31)) break;      /* 0x61200 — питание панели */
        sleep_ms(10);
    }
    if ((io[CONF(pipe_) / 4] >> 30) != 3 || !(io[0x61200 / 4] >> 31)) return 0;
#endif
    return !(io[PFIT_CTL / 4] >> 31) && io[SRC(pipe_) / 4] == ((u32)(nw - 1) << 16 | (nh - 1)) && (io[PL(0, plane) / 4] >> 31);
}

static void change(int native)                                  /* на столе: переключить, спросить, не ответили — вернуть */
{
    int res = fs_setting_get(SET_RES);
    apply(native);
    desk_set_res(res);
    if (native) {
        desk_ask_until = timer_ticks() + 15 * TIMER_HZ;
        int ok = desk_ask("Screen size", "Does it look good? No answer: back in 15 s", "Yes", "No", 1);
        desk_ask_until = 0;
        if (!ok) { apply(0); desk_set_res(res); native = 0; }
    }
    fs_setting_set(SET_NATIVE, native ? 1 : 2);
}

/* op: 0 — можно? 1 — при загрузке: измерить экран и подогнать картинку (кроме случая, когда в Настройках выбрали растянутую);
   2 — кнопка в Настройках */
int panel_fit(int op)
{
    look();
    if (state != 1) return 0;
    if (op == 1 && fs_setting_get(SET_NATIVE) != 2 && !native_on) {
        int w = bw, h = bh;
        apply(1);
        char l[80];
        if (good()) ksprintf(l, "Screen: the panel is %dx%d, the picture was %dx%d - fitted", nw, nh, w, h);
        else { apply(0); ksprintf(l, "Screen: %dx%d did not work, back to %dx%d", nw, nh, w, h); }
        klog(l);
    }
    if (op == 2) change(!native_on);
    return 1;
}
