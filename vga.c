/* ============================================================
   vga.c — переключение видеокарты между текстом и графикой
   без BIOS.

   Видеокартой VGA управляют регистры в пяти группах:
     Misc (0x3C2)                — общая настройка и частоты;
     Sequencer (0x3C4/0x3C5)     — как память делится на "слои";
     CRTC (0x3D4/0x3D5)          — развёртка: сколько строк, точек...;
     Graphics Controller (0x3CE) — как процессор видит видеопамять;
     Attribute Controller (0x3C0)— цвета.
   Режим экрана — это просто набор значений для всех регистров.
   Ниже две таблицы: текст 80x25 (режим 3) и графика 320x200x256
   (режим 13h). Это стандартные значения из документации VGA.

   Сложность: в графике картинка затирает память, где лежит
   шрифт букв текстового режима ("слой 2"). Поэтому перед
   переходом в графику мы сохраняем шрифт, палитру и текст
   экрана, а при возврате — кладём всё обратно.
   ============================================================ */
#include "runix.h"

static const u8 mode_text[] = {
    0x67,                                           /* Misc */
    0x03, 0x00, 0x03, 0x00, 0x02,                   /* Sequencer */
    0x5F, 0x4F, 0x50, 0x82, 0x55, 0x81, 0xBF, 0x1F, /* CRTC */
    0x00, 0x4F, 0x0D, 0x0E, 0x00, 0x00, 0x00, 0x50,
    0x9C, 0x0E, 0x8F, 0x28, 0x1F, 0x96, 0xB9, 0xA3, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x0E, 0x00, 0xFF, /* Graphics */
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07, /* Attribute */
    0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
    0x04, 0x00, 0x0F, 0x08, 0x00   /* 0x04: без мигания — 16 цветов фона */
};

static const u8 mode_13h[] = {
    0x63,
    0x03, 0x01, 0x0F, 0x00, 0x0E,
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F,
    0x00, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x9C, 0x0E, 0x8F, 0x28, 0x40, 0x96, 0xB9, 0xA3, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x0F, 0xFF,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
    0x41, 0x00, 0x0F, 0x00, 0x00
};

static int graphics, hires;
/* (4.1) экран VESA: включил загрузчик (stub.asm, BIOS) на настоящем компьютере; размер не меняется */
int vga_vesa;
static u32 vesa_fb; static int vesa_w, vesa_h;
static u32 vram_size;                       /* (ниже — подробнее) */
int vga_safe;                   /* безопасный режим: не включать 640x480 */
static u8  font_save[8192];     /* 256 букв по 32 байта */
static u8  dac_save[768];       /* палитра: 256 цветов по R, G, B */
static u16 text_save[80 * 25];

static void write_regs(const u8 *r)
{
    outb(0x3C2, *r++);
    for (int i = 0; i < 5; i++) { outb(0x3C4, i); outb(0x3C5, *r++); }
    /* регистры CRTC 0..7 защищены от записи — снимаем защиту */
    outb(0x3D4, 0x11); outb(0x3D5, inb(0x3D5) & 0x7F);
    for (int i = 0; i < 25; i++) {
        u8 v = *r++;
        if (i == 0x11) v &= 0x7F;           /* и не включаем её обратно */
        outb(0x3D4, i); outb(0x3D5, v);
    }
    for (int i = 0; i < 9; i++) { outb(0x3CE, i); outb(0x3CF, *r++); }
    for (int i = 0; i < 21; i++) {
        inb(0x3DA);                         /* сброс "переключателя" порта 0x3C0 */
        outb(0x3C0, i); outb(0x3C0, *r++);
    }
    inb(0x3DA);
    outb(0x3C0, 0x20);                      /* снова показать картинку */
}

/* Открыть доступ к "слою 2" видеопамяти (там шрифт) по адресу 0xA0000 */
static void plane2_access(void)
{
    outb(0x3C4, 2); outb(0x3C5, 0x04);      /* писать только в слой 2 */
    outb(0x3C4, 4); outb(0x3C5, 0x06);      /* память "подряд", без чередования */
    outb(0x3CE, 4); outb(0x3CF, 0x02);      /* читать из слоя 2 */
    outb(0x3CE, 5); outb(0x3CF, 0x00);
    outb(0x3CE, 6); outb(0x3CF, 0x04);      /* окно 0xA0000, 64 КБ */
}

/* Палитра графического режима */
static const u8 ega16[16][3] = {
    {0,0,0}, {0,0,42}, {0,42,0}, {0,42,42}, {42,0,0}, {42,0,42}, {42,21,0}, {42,42,42},
    {21,21,21}, {21,21,63}, {21,63,21}, {21,63,63}, {63,21,21}, {63,21,63}, {63,63,21}, {63,63,63}
};
/* (4.4) новая палитра: те же 16 цветов, но мягче и светлее. Прежняя — в темах Windows 95 и «Классика» */
static const u8 soft16[16][3] = {
    {0,0,0}, {10,24,62}, {8,38,20}, {0,36,42}, {52,13,16}, {38,15,48}, {40,25,10}, {56,57,60},
    {18,20,26}, {28,41,63}, {20,55,29}, {24,57,62}, {62,25,27}, {62,33,55}, {63,54,16}, {63,63,63}
};
static const u8 themes[16][6] = {      /* начало и конец фона R,G,B (10 — своя, её здесь нет) */
    { 5,  6, 24,  30, 16, 50 },       /* Runix 3.0: тёмно-синий -> фиолетовый (с 3.0) */
    { 2, 18,  8,  18, 50, 24 },       /* зелёная */
    {18,  4, 30,  48, 24, 58 },       /* фиолетовая */
    {40,  8, 20,  63, 46, 10 },       /* закат */
    { 0, 32, 32,   0, 32, 32 },       /* Windows 95: бирюзовая, ровная */
    { 0, 10, 28,   8, 46, 56 },       /* океан */
    {44, 16, 36,  63, 44, 54 },       /* конфета */
    { 6,  6,  8,  28, 28, 32 },       /* графит */
    { 4,  8, 30,   4, 39, 61 },       /* классика (синяя, как до 3.0) */
    {30, 42, 58,  52, 57, 63 },       /* (3.6) светлая: голубое небо */
    {22, 30, 24,  44, 50, 42 },       /* (4.4) шалфей: серо-зелёная */
    {44, 36, 26,  60, 54, 44 },       /* (4.4) песок */
    {14, 18, 24,  34, 40, 48 },       /* (4.4) сланец: серо-синяя */
    { 6, 30, 58,  36, 58, 46 },       /* (4.7) Frutiger Aero: небо -> трава */
    {16,  4, 18,  52, 20, 12 },       /* (4.7) Gnome: баклажан -> оранжевый */
    {16,  4, 18,  52, 20, 12 },       /* (4.7) Gnome с панелью Runix */
};

/* Палитра: 512 цветов.
     0..15    16 основных (как в текстовом режиме)
     16..31   оттенки серого
     42       оранжевый
     64..95   фон стола, 32 оттенка (для режима 320x200)
     96..127  радуга для Paint
     128..143 зелёные для заставки (saver.c)
     256..383 фон стола, 128 оттенков — плавный переход
     384..508 куб 5x5x5: все сочетания пяти уровней красного,
              зелёного и синего (ещё 125 цветов для Paint) */
void vga_palette(int theme)
{
    u8 my[6];
    int tn = theme % THEMES;
    const u8 *th = themes[tn > 10 ? tn - 1 : tn % 10];
    if (tn == 10) { for (int k = 0; k < 6; k++) my[k] = fs_setting_get(SET_MYTHEME + 6 + k) & 63; th = my; }   /* (4.1) своя тема */
    for (int i = 0; i < 2048; i++) {
        int r = 0, g = 0, b = 0;
        if (i < 16) { const u8 *e = tn == 4 || tn == 8 ? ega16[i] : soft16[i]; r = e[0]; g = e[1]; b = e[2]; if (tn == 4 && (i == 7 || i == 8)) r = g = b = i == 7 ? 48 : 32; }   /* серые — как в Windows 95 */
        else if (i < 32) { r = g = b = (i - 16) * 4; }      /* оттенки серого */
        else if (i == COLOR_ORANGE) { r = 63; g = 38; b = 8; }
        else if (i >= 96 && i < 128) {                      /* 32 цвета для Paint: радуга */
            int k = i - 96, hue = (k % 16) * 6 * 64 / 16;   /* 0..383: шесть отрезков по 64 */
            int seg = hue / 64, f = hue % 64, bright = k < 16 ? 63 : 30;
            int up = f * bright / 63, down = bright - up;
            r = seg == 0 || seg == 5 ? bright : seg == 1 ? down : seg == 4 ? up : 0;
            g = seg == 1 || seg == 2 ? bright : seg == 0 ? up : seg == 3 ? down : 0;
            b = seg == 3 || seg == 4 ? bright : seg == 2 ? up : seg == 5 ? down : 0;
            if (k < 16 && k % 2) { r = (r + 63) / 2; g = (g + 63) / 2; b = (b + 63) / 2; }  /* через один — светлее */
        }
        else if (i >= 64 && i < 96) {                       /* фон стола (32 оттенка) */
            int k = i - 64;
            r = th[0] + (th[3] - th[0]) * k / 31;
            g = th[1] + (th[4] - th[1]) * k / 31;
            b = th[2] + (th[5] - th[2]) * k / 31;
        }
        else if (i >= 256 && i < 384) {                     /* фон стола (128 оттенков) */
            int k = i - 256;
            r = th[0] + (th[3] - th[0]) * k / 127;
            g = th[1] + (th[4] - th[1]) * k / 127;
            b = th[2] + (th[5] - th[2]) * k / 127;
        }
        else if (i >= COLOR_EXTRA && i < COLOR_EXTRA + 125) {
            static const u8 level[5] = { 0, 16, 32, 47, 63 };
            int k = i - COLOR_EXTRA;
            r = level[k / 25]; g = level[k / 5 % 5]; b = level[k % 5];
        }
        else if (i >= COLOR_CUBE && i < COLOR_CUBE + 1331) {   /* куб 11x11x11 */
            int k = i - COLOR_CUBE;
            r = (k / 121) * 63 / 10; g = (k / 11 % 11) * 63 / 10; b = (k % 11) * 63 / 10;
        }
        else if (i >= COLOR_GREY && i < COLOR_GREY + 64) r = g = b = i - COLOR_GREY;   /* 64 серых */
        gfx_set_color(i, r, g, b);
    }
    { static int b_init; if (!b_init && fs_ready()) { b_init = 1; brightness_restore(); } }   /* яркость из настроек */
}

int vga_is_graphics(void) { return graphics; }

/* Буква шрифта 8x16 (из текстового режима; сохранён при входе в графику) */
const u8 *vga_font16(int ch) { return font_save + (ch & 255) * 32; }

/* Буквы кириллицы — в шрифт текстового режима (слой 2 видеопамяти:
   32 байта на символ, у нас 16 строк: каждую строку 8x8 берём дважды) */
void vga_font_cyrillic(void)
{
    if (graphics) return;
    volatile u8 *f = (volatile u8 *)0xA0000;
    if (vga_vesa) f = font_save;                        /* (4.1) VESA: шрифт — только наш (для fbcon) */
    else plane2_access();
    for (int i = 0; i < 66; i++) {                  /* 33 заглавные и 33 строчные */
        const u8 *g = cyr_glyph(i);
        volatile u8 *d = f + cyr_code(i) * 32;
        for (int r = 0; r < 8; r++) { d[r * 2] = g[r]; d[r * 2 + 1] = g[r]; }
        for (int r = 16; r < 32; r++) d[r] = 0;
    }
    volatile u8 *h = f + MAP_HALF * 32;                /* нижняя половина клетки (карта мира в установщике) */
    for (int r = 0; r < 32; r++) h[r] = r >= 8 && r < 16 ? 0xFF : 0;
    volatile u8 *uh = f + MAP_UHALF * 32;              /* (3.3) верхняя половина */
    for (int r = 0; r < 32; r++) uh[r] = r < 8 ? 0xFF : 0;
    if (!vga_vesa) write_regs(mode_text);   /* вернуть обычный доступ к памяти */
}

/* (4.5) прочитать или заменить буквы шрифта текстового режима (kbdlay.c): n букв по 32 байта */
void vga_font_io(const u8 *codes, int n, u8 *buf, int write)
{
    if (graphics || vga_vesa) return;
    plane2_access();
    for (int i = 0; i < n * 32; i++) {
        volatile u8 *p = (volatile u8 *)0xA0000 + codes[i / 32] * 32 + i % 32;
        if (write) *p = buf[i]; else buf[i] = *p;
    }
    write_regs(mode_text);
}

/* (4.1) Сведения загрузчика об экране VESA (адрес 0x520; зовётся, пока есть страница 0) */
void vga_vesa_boot(void)
{
    volatile u32 *b = (volatile u32 *)0x520;
    if (b[0] != 0x21454256) return;                     /* 'VBE!' */
    u32 fb = b[1]; int w = ((volatile u16 *)b)[4], h = ((volatile u16 *)b)[5], pitch = ((volatile u16 *)b)[6];
    if (!fb || w < 640 || h < 480 || w > 1920 || h > 1200 || pitch != w * 4) return;
    vesa_fb = fb; vesa_w = w; vesa_h = h; vga_vesa = 1;
    vram_size = b[4];
    const volatile u8 *src = (const volatile u8 *)0x3000;   /* шрифт 8x16 из BIOS */
    for (int c = 0; c < 256; c++) for (int r = 0; r < 32; r++) font_save[c * 32 + r] = r < 16 ? src[c * 16 + r] : 0;
}
int vga_vesa_w(void) { return vesa_w; }
int vga_vesa_h(void) { return vesa_h; }
/* видеопамять — видна (после paging_init), консоль — в неё */
void vga_vesa_map(void)
{
    if (vga_vesa) for (u32 a = vesa_fb & ~0x3FFFFFu; a < vesa_fb + (u32)vesa_w * vesa_h * 4; a += 0x400000) paging_map_wc(a);
}
void vga_vesa_start(void)                               /* до paging_init: память ещё "как есть" */
{
    if (!vga_vesa) return;
    fbcon_snapshot();
    fbcon_set((u32 *)(unsigned long)vesa_fb, vesa_w, vesa_h);
}
int vga_hires(void) { return hires; }
void vga_vesa_size(int w, int h)                        /* (4.7) экран ноутбука стал другим */
{
    if (!graphics) fbcon_hold();
    vesa_w = w; vesa_h = h;
    vga_vesa_map();
    if (graphics) vga_set_res(0); else fbcon_set((u32 *)(unsigned long)vesa_fb, w, h);
}

/* Размеры большого экрана (номер — в настройке SET_RES; RES_AUTO — "Авто": как окно VirtualBox) */
static const u16 res_w[RES_N] = { 640, 800, 1024, 1280, 1280, 1280, 1366, 1440, 1600, 1680, 1920, 1920 };
static const u16 res_h[RES_N] = { 480, 600, 768, 720, 800, 1024, 768, 900, 900, 1050, 1080, 1200 };
static int cur_w = 640, cur_h = 480, cur_big;
static u32 cur_fb;

static u16 bga_read(u16 reg);
static void bga_write(u16 reg, u16 v);
static u32 vram_size;                       /* сколько видеопамяти (по размеру окна PCI видеокарты) */
static int vram_bytes(void) { return vram_size ? (int)vram_size : 0x800000; }
static int mem_mb(void) { return (1024 + BOOT_MEM_KB) / 1024; }

/* такой размер можно? (память Runix и видеопамять) */
int vga_size_ok(int w, int h)
{
    if (vga_vesa) return w == vesa_w && h == vesa_h;         /* (4.1) VESA: размер один — тот, что выбрал загрузчик */
    if (w == 640 && h == 480) return 1;
    if (w < 640 || h < 480 || w > 1920 || h > 1200) return 0;
    if (w * h * 4 > vram_bytes()) return 0;
    if (w * h <= 1024 * 768) return mem_mb() >= 64;
    return mem_mb() >= 128;                                  /* большие буферы — в 104..112 МБ */
}
int vga_res_ok(int r) { return r == RES_AUTO || vga_vesa || (r >= 0 && r < RES_N && vga_size_ok(res_w[r], res_h[r])); }
int vga_res_w(int r) { return r >= 0 && r < RES_N ? res_w[r] : 0; }
int vga_res_h(int r) { return r >= 0 && r < RES_N ? res_h[r] : 0; }
u16 *vga_hires_bg(void) { return cur_big == 2 ? HUGE_BG : cur_big ? BIGRES_BG : HIRES_BG; }

/* масштаб: Авто — чтобы экран был как ~512 строк (4.4: крупнее; 1280x800 -> 150%, 1920x1080 -> 200%), шагом 12.5%; иначе из настройки */
static int pick_scale(int w, int h)
{
    static const int fixed[6] = { 0, 256, 320, 384, 448, 512 };
    int set = fs_setting_get(SET_SCALE), s;
    if (set > 0 && set < 6) s = fixed[set];
    else { s = h * 256 / 512 / 32 * 32; if (s > 512) s = 512; }
    if (s < 256) s = 256;
    while (s > 256 && (w * 256 / s < 640 || h * 256 / s < 480)) s -= 64;     /* меньше 640x480 — нельзя */
    while ((w * 256 / s) * (h * 256 / s) > 1700000) s += 64;                 /* фону стола — до 3.4 МБ */
    return s;
}

/* ---------- видеокарта VMware SVGA II (VMware, а также VMSVGA в VirtualBox и -vga vmware в QEMU) ----------
   Порты: индекс (база+0) и значение (база+1), 32 бита. Номер регистра -> значение.
   Картинку карта сама не перерисовывает: в "очередь команд" (FIFO, своя память карты)
   пишем UPDATE x y w h — раз в 3 тика таймера, весь экран (что бы ни рисовали). */
extern void (*timer_hook4)(void);
static u16 svga_io;
static volatile u32 *svga_fifo;
static int vid_svga;                                         /* 1 — работаем через VMware SVGA */
static void svga_out(u32 r, u32 v) { outl(svga_io, r); outl(svga_io + 1, v); }
static u32  svga_in(u32 r) { outl(svga_io, r); return inl(svga_io + 1); }
static void svga_tick(void)
{
    static int n;
    if (!vid_svga || !svga_fifo || ++n < 3) return;
    n = 0;
    volatile u32 *f = svga_fifo;
    u32 min = f[0], max = f[1], next = f[2], stop = f[3];
    u32 room = next >= stop ? (max - next) + (stop - min) : stop - next;
    if (room <= 5 * 4 + 4) return;                           /* очередь полна — в другой раз */
    u32 cmd[5] = { 1, 0, 0, (u32)cur_w, (u32)cur_h };        /* SVGA_CMD_UPDATE: весь экран */
    for (int i = 0; i < 5; i++) {
        f[next / 4] = cmd[i];
        next += 4;
        if (next >= max) next = min;
    }
    f[2] = next;
}
static u32 svga_find(void)
{
    int dev = pci_find(0x15AD, 0x0405);
    if (dev < 0) return 0;
    pci_write(dev, 0x04, pci_read(dev, 0x04) | 7);           /* порты, память, bus master */
    svga_io = pci_read(dev, 0x10) & ~3u;
    svga_out(0, 0x90000002);                                 /* SVGA_REG_ID: "говорю на версии 2" */
    if (svga_in(0) != 0x90000002) return 0;
    vram_size = svga_in(15);
    u32 fifo = pci_read(dev, 0x18) & ~0xFu, fsize = svga_in(19);
    if (fifo && fsize >= 4096) {
        for (u32 a = fifo & ~0x3FFFFFu; a < fifo + fsize; a += 0x400000) paging_map_4mb(a);
        svga_fifo = (volatile u32 *)fifo;
        u32 min = 293 * 4;
        for (u32 i = 0; i < min / 4; i++) svga_fifo[i] = 0;
        svga_fifo[0] = min; svga_fifo[1] = fsize; svga_fifo[2] = min; svga_fifo[3] = min;
        svga_out(20, 1);                                     /* CONFIG_DONE: очередь готова */
    }
    timer_hook4 = svga_tick;
    return svga_in(13);                                      /* FB_START */
}

static void bga_size(int w, int h)
{
    if (vga_vesa) { w = vesa_w; h = vesa_h; cur_fb = vesa_fb; }
    else if (vid_svga) {
        svga_out(2, w); svga_out(3, h); svga_out(7, 32);     /* ширина, высота, 32 бита */
        svga_out(1, 1);                                      /* включить */
        cur_fb = svga_in(13) + svga_in(14);                  /* начало картинки */
    } else {
    bga_write(4, 0);
    bga_write(1, w); bga_write(2, h); bga_write(3, 32);
    bga_write(4, 0x41);                     /* включить + линейный буфер */
    }
    for (u32 a = cur_fb & ~0x3FFFFFu; a < cur_fb + (u32)w * h * 4; a += 0x400000) paging_map_wc(a);   /* видеопамять — видна */
    cur_w = w; cur_h = h;
    int s = (w == 640 && h == 480) ? 256 : pick_scale(w, h);
    cur_big = (w == 640 && h == 480) ? 0 : (w * h <= 1024 * 768 && (w * 256 / s) * (h * 256 / s) <= 1024 * 768) ? 1 : 2;
    gfx_set_mode_scaled(w, h, s, cur_big == 2 ? HUGE_BACK : cur_big ? BIGRES_BACK : HIRES_BACK, (u32 *)cur_fb);
}

/* "Авто": размер окна VirtualBox (подогнанный под то, что можно) */
int vga_auto_size(int *w, int *h)
{
    int aw, ah;
    if (!vmm_display_size(&aw, &ah)) return 0;
    aw &= ~7;
    if (aw > 1920) aw = 1920;
    if (ah > 1200) ah = 1200;
    while (aw * ah * 4 > vram_bytes() && aw > 640) { aw = (aw * 7 / 8) & ~7; ah = ah * 7 / 8; }   /* видеопамяти мало — меньше */
    if (aw < 640 || ah < 480) { aw = 640; ah = 480; }
    if (!vga_size_ok(aw, ah)) { if (vga_size_ok(1024, 768)) { aw = 1024; ah = 768; } else { aw = 640; ah = 480; } }
    *w = aw; *h = ah;
    return 1;
}

static void bga_res(int r)
{
    int w = 640, h = 480;
    if (vga_vesa) { bga_size(vesa_w, vesa_h); return; }
    if (r == RES_AUTO) { if (!vga_auto_size(&w, &h) && vga_size_ok(1024, 768)) { w = 1024; h = 768; } }
    else if (vga_res_ok(r)) { w = res_w[r]; h = res_h[r]; }
    bga_size(w, h);
}

/* Сменить размер (стол потом перерисует всё сам) */
int vga_set_res(int r)
{
    if (!vga_res_ok(r)) return 0;
    if (!hires) return 1;
    bga_res(r);
    vga_palette(desk_theme());
    gfx_blank();
    return 1;
}
/* Сменить на точный размер (Авто: окно VirtualBox стало другим) */
int vga_set_size(int w, int h)
{
    if (!hires || !vga_size_ok(w, h)) return 0;
    bga_size(w, h);
    vga_palette(desk_theme());
    gfx_blank();
    return 1;
}
int vga_cur_w(void) { return cur_w; }
u32 *vga_lfb(void) { return hires ? (u32 *)cur_fb : 0; }   /* видеопамять большого экрана (fbcon) */
int vga_cur_h(void) { return cur_h; }

/* Выключить / включить экран.
   В режиме 320x200: бит 5 регистра 1 "секвенсора" (порт 0x3C4) —
   "экран выключен"; картинка в видеопамяти остаётся.
   В режиме 640x480 такого бита нет — закрашиваем экран чёрным
   (стол потом сам всё нарисует заново). */
static void panel(int on) { gma_panel(on); kbd_op(KBD_PANEL, IG_PANEL, on); }
void vga_display(int on)
{
    if (hires) { if (!on) gfx_blank(); panel(on); return; }   /* (4.1) ноутбук с Intel GMA: панель — совсем выкл. */
    if (vga_vesa) { panel(on); return; }
    outb(0x3C4, 1);
    u8 v = inb(0x3C5);
    outb(0x3C5, on ? (v & ~0x20) : (v | 0x20));
}

/* ------------------------------------------------------------
   Режим 640x480. У видеокарты VirtualBox (и Bochs, QEMU) есть
   простой способ включить большой экран без BIOS — два порта:
   0x1CE (номер регистра) и 0x1CF (значение). Задаём ширину,
   высоту, 32 бита на точку и включаем. Видеопамять тогда —
   обычный массив точек ("линейный буфер кадра"); где он в
   памяти, написано в настройках PCI-устройства (BAR0).
   ------------------------------------------------------------ */
static void bga_write(u16 reg, u16 v) { outw(0x1CE, reg); outw(0x1CF, v); }
static u16  bga_read(u16 reg) { outw(0x1CE, reg); return inw(0x1CF); }

static u32 bga_find(void)
{
    if ((bga_read(0) & 0xFFF0) != 0xB0C0) return 0;         /* "я карта Bochs" */
    int dev = pci_find(0x80EE, 0xBEEF);                     /* VirtualBox */
    if (dev < 0) dev = pci_find(0x1234, 0x1111);            /* Bochs, QEMU */
    if (dev < 0) return 0;
    u32 bar = pci_read(dev, 0x10);
    pci_write(dev, 0x10, 0xFFFFFFFF);                       /* размер окна: записать все единицы и прочесть */
    u32 m = pci_read(dev, 0x10) & ~0xFu;
    pci_write(dev, 0x10, bar);
    vram_size = m ? ~m + 1 : 0;
    if (vram_size > 0x10000000) vram_size = 0x10000000;
    return bar & ~0xFu;
}

void vga_graphics(int theme)
{
    if (graphics) return;
    if (vga_vesa) {                                  /* (4.1) VESA: режим уже включён; консоль ждёт в своей копии */
        fbcon_hold();
        hires = 1;
        bga_size(vesa_w, vesa_h);
        gfx_blank();
        vga_palette(theme);
        graphics = 1;
        return;
    }
    memcpy(text_save, (void *)0xB8000, sizeof(text_save));
    plane2_access();
    memcpy(font_save, (void *)0xA0000, sizeof(font_save));
    outb(0x3C7, 0);                         /* читать палитру с цвета 0 */
    for (int i = 0; i < 768; i++) dac_save[i] = inb(0x3C9);
    int cpu = fs_setting_get(SET_GFX) == 1;                 /* (4.1) set graphics to proc: без драйвера видеокарты */
    u32 fb = (!vga_safe && !cpu && 1024 + BOOT_MEM_KB >= 32768) ? bga_find() : 0;
    if (!fb && !vga_safe && !cpu && 1024 + BOOT_MEM_KB >= 32768) { fb = svga_find(); vid_svga = fb != 0; }   /* VMware */
    if (fb) {
        write_regs(mode_text);              /* вернуть обычный доступ к памяти после чтения шрифта */
        cur_fb = fb;
        int r = fs_setting_get(SET_RES);
        bga_res(vga_res_ok(r) ? r : 0);
        hires = 1;
        gfx_blank();
    } else {
        write_regs(mode_13h);
        memset((void *)0xA0000, 0, 64000);
        gfx_set_mode(320, 200, 0, 0);
        hires = 0;
    }
    vga_palette(theme);
    graphics = 1;
}

void vga_text(void)
{
    if (!graphics) return;
    if (vga_vesa) {
        hires = 0;
        gfx_set_mode(320, 200, 0, 0);
        graphics = 0;
        fbcon_set((u32 *)(unsigned long)vesa_fb, vesa_w, vesa_h);   /* снова консоль (всё — из её копии) */
        return;
    }
    if (hires) { if (vid_svga) svga_out(1, 0); else bga_write(4, 0); hires = 0; }      /* выключить 640x480 — снова обычный VGA */
    gfx_set_mode(320, 200, 0, 0);
    write_regs(mode_text);
    plane2_access();
    memcpy((void *)0xA0000, font_save, sizeof(font_save));
    write_regs(mode_text);                  /* обычный текстовый доступ */
    outb(0x3C8, 0);
    for (int i = 0; i < 768; i++) outb(0x3C9, dac_save[i]);
    memcpy((void *)0xB8000, text_save, sizeof(text_save));
    graphics = 0;
}

/* Команда res: размер экрана рабочего стола.
   res — показать; res auto — как окно VirtualBox; res 1280x720 или res 1280 — такой размер */
void cmd_res(char *arg)
{
    while (*arg == ' ') arg++;
    int r = -1;
    if (!strcmp(arg, "auto")) r = RES_AUTO;
    else if (*arg) {
        int w = 0, h = 0;
        const char *p = arg;
        while (*p >= '0' && *p <= '9') w = w * 10 + *p++ - '0';
        if (*p == 'x' || *p == 'X') { p++; while (*p >= '0' && *p <= '9') h = h * 10 + *p++ - '0'; }
        for (int i = 0; i < RES_N && r < 0; i++)
            if (res_w[i] == w && (!h || res_h[i] == h)) r = i;
    }
    if (r < 0) {
        int c = fs_setting_get(SET_RES);
        kprintf("Desktop screen: %s%dx%d, scale %d%%\n", c == RES_AUTO ? "Auto " : "", cur_w, cur_h, gfx_scale() * 100 / 256);
        kprintf("Change: res auto | res WIDTHxHEIGHT. Sizes:\n");
        for (int i = 0, k = 0; i < RES_N; i++) if (vga_res_ok(i)) kprintf("  %dx%d%s", res_w[i], res_h[i], ++k % 4 ? "" : "\n");
        kprintf("\n");
        return;
    }
    if (!vga_res_ok(r)) { kprintf("res: %dx%d needs more memory (64 MB up to 1024x768, 128 MB for bigger)\n", res_w[r], res_h[r]); return; }
    if (vga_is_graphics()) desk_set_res(r);       /* из окна Terminal — сразу */
    else fs_setting_set(SET_RES, r);
    if (r == RES_AUTO) kprintf("Desktop screen: Auto (like the VirtualBox window)\n");
    else kprintf("Desktop screen: %dx%d\n", res_w[r], res_h[r]);
}

/* ------------------------------------------------------------
   (4.1) set graphics to proc | videocard — кто рисует экран:
     proc      — только процессор: простой экран (VESA/UEFI или VGA),
                 драйверы видеокарт (BGA, VMware SVGA, Intel GMA) выключены;
     videocard — как обычно, через драйвер видеокарты.
   Спрашивает пароль, потом "Ты уверен?". Работает после перезагрузки.
   ------------------------------------------------------------ */
static int word_is(const char *w, const char *const *list)
{
    char u[48];
    runix_to_utf8(w, u, sizeof u);
    for (char *p = u; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
    for (int i = 0; list[i]; i++) if (!strcmp(u, list[i])) return 1;
    return 0;
}
void cmd_set(char *arg)
{
    static const char *const w_proc[] = { "proc", "cpu", "processor", 0 };
    static const char *const w_card[] = { "videocard", "video", "gpu", "card", 0 };
    while (*arg == ' ') arg++;
    if (memcmp(arg, "graphics", 8)) { kprintf("%s\n", Tt("Usage: set graphics to proc | set graphics to videocard")); return; }
    arg += 8; while (*arg == ' ') arg++;
    if (!memcmp(arg, "to ", 3)) { arg += 3; while (*arg == ' ') arg++; }
    char w[40]; int n = 0;
    while (arg[n] && arg[n] != ' ' && n < 39) { w[n] = arg[n]; n++; }
    w[n] = 0;
    int cur = fs_setting_get(SET_GFX) == 1, want;
    if (!w[0]) {
        kprintf("%s %s\n", Tt("Graphics now:"), cur ? Tt("processor only (no video card driver)") : Tt("video card driver"));
        kprintf("%s\n", Tt("Usage: set graphics to proc | set graphics to videocard"));
        return;
    }
    if (word_is(w, w_proc)) want = 1;
    else if (word_is(w, w_card)) want = 0;
    else { kprintf("%s\n", Tt("Usage: set graphics to proc | set graphics to videocard")); return; }
    if (!user_is_admin()) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Only the administrator can change this.")); shell_set_color(0); return; }
    char b[32];
    if (user_has_password()) {
        kprintf("%s", Tt("Password: "));
        shell_read_line(b, 30, 1);
        if (!user_check_password(b)) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt("Wrong password.")); shell_set_color(0); sfx_lose(); return; }
    }
    shell_set_color(YELLOW);
    kprintf("%s\n", want ? Tt("Graphics: only the processor will draw the screen (simple mode, no video card driver).")
                         : Tt("Graphics: the video card driver will draw the screen."));
    shell_set_color(0);
    kprintf("%s", Tt("Are you sure? (Y/N) "));
    shell_read_line(b, 8, 0);
    if (!(b[0] == 'y' || b[0] == 'Y')) { kprintf("%s\n", Tt("Cancelled.")); return; }
    fs_setting_set(SET_GFX, want);
    kprintf("%s\n", cur == want ? Tt("It is already so.") : Tt("Done. Reboot Runix (reboot) to switch."));
}
