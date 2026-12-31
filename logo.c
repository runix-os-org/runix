/* ============================================================
   logo.c — логотип Runix: синий шар, белая буква R и жёлтое
   кольцо-орбита вокруг. Рисунок 16x16 клеток; его можно
   нарисовать любого размера (на столе, в "О системе",
   на экране блокировки) и буквами в текстовом режиме.
   ============================================================ */
#include "runix.h"

#ifdef DISTRO_LOGO
/* своя система: рисунок 32x32, 16 цветов (own_px, own_pal — tools/distro.py из LOGO или из первой буквы имени) */
#include "ownlogo.inc"
static int own_at(int x, int y) { int b = own_px[y * 16 + x / 2]; return x & 1 ? b & 15 : b >> 4; }
static int own_col(int i) { return i ? rgb_color(own_pal[i][0], own_pal[i][1], own_pal[i][2]) : -1; }
static int logo_px(int X, int Y, void *ctx)
{
    int size = *(int *)ctx, u = X / 8 / size, v = Y / 8 / size;    /* X, Y — в 1/256 точки */
    return u < 0 || v < 0 || u > 31 || v > 31 ? -1 : own_col(own_at(u, v));
}
#define LOGO_AT(r, i) own_at((i) * 2, (r) * 2)
#define gcolor(c) own_col(c)
#else
#define LOGO_AT(r, i) logo[r][i]
static const char logo[16][17] = {
    "                ",
    "     DDDDDD     ",
    "   DDLLLLLLDD   ",
    "  DDLWWWWWWLDD  ",
    "  DLLWWLLLWWLDYY",
    " DBBBWWBBBWWBBDY",
    " DBBBWWBBBWWBBYY",
    " DBBBWWWWWWBBYY ",
    " DBBBWWWWBBBBYD ",
    "YDBBBWWBWWBBBBD ",
    "YDBBBWWBBWWBBBD ",
    "YYYYDWWDDDWWDD  ",
    "  DDDWWDDDWWDD  ",
    "   DDDDDDDDDD   ",
    "     DDDDDD     ",
    "                ",
};

#define CUBE(r, g, b) (COLOR_EXTRA + (r) * 25 + (g) * 5 + (b))

static int gcolor(char c)
{
    if (vga_safe)                       /* 256 цветов: только основные */
        switch (c) { case 'D': return BLUE; case 'B': return BLUE; case 'L': return LIGHTBLUE;
                     case 'W': return WHITE; case 'Y': return YELLOW; }
    switch (c) {
    case 'D': return CUBE(0, 0, 2);
    case 'B': return CUBE(0, 1, 4);
    case 'L': return CUBE(1, 3, 4);
    case 'W': return WHITE;
    case 'Y': return CUBE(4, 3, 0);
    }
    return -1;
}


/* ---------- (3.1) гладкий логотип: те же фигуры, что favicon.svg на сайте ----------
   Рисунок 64x64; здесь всё в 1/16 его клетки (0..1024). */
static const short r_out[] = { 384,288, 560,288, 593,292, 624,305, 651,325, 671,352, 684,383, 688,416, 684,449, 671,480, 651,507, 624,527, 593,540, 560,544, 528,544, 672,736, 560,736, 432,560, 432,736, 352,736 };
static const short r_hole[] = { 480,368, 480,480, 560,480, 581,476, 600,464, 612,445, 616,424, 612,403, 600,384, 581,372, 560,368 };
static int in_poly(const short *p, int n, int X, int Y)        /* чётно-нечётно: сколько раз луч вправо пересёк край */
{
    int in = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        int xi = p[i * 2], yi = p[i * 2 + 1], xj = p[j * 2], yj = p[j * 2 + 1];
        if ((yi > Y) != (yj > Y) && (X - xi) * (yj - yi) < (xj - xi) * (Y - yi) == (yj - yi) > 0) in = !in;
    }
    return in;
}
static int in_ell(int x, int y, int rx, int ry) { return (long long)x * x * ry * ry + (long long)y * y * rx * rx <= (long long)rx * rx * ry * ry; }
static int logo_px(int X, int Y, void *ctx)
{
    int size = *(int *)ctx;
    int U = X * 4 / size, V = Y * 4 / size;                 /* 1/256 точки -> 1/16 клетки рисунка */
    int dx = U - 512, dy = V - 512;
    int lx = (dx * 232 - dy * 108) / 256, ly = (dx * 108 + dy * 232) / 256;   /* кольцо наклонено на 25 градусов */
    int ring = in_ell(lx, ly, 512, 208) && !in_ell(lx, ly, 448, 144);
    u16 yel = rgb_color(245, 197, 24);
    if (ring && ly > 0) return yel;                         /* передняя половина кольца — поверх шара */
    if (dx * dx + dy * dy <= 352 * 352) {
        if (in_poly(r_out, sizeof(r_out) / 4, U, V) && !in_poly(r_hole, sizeof(r_hole) / 4, U, V)) return WHITE;
        int hx = U - 416, hy = V - 384;
        if (hx * hx + hy * hy <= 128 * 128) return rgb_color(72, 118, 244);   /* блик */
        return rgb_color(43, 92, 230);
    }
    return ring ? yel : -1;
}

#endif
/* Логотип размером size x size точек */
void logo_draw(int x, int y, int size)
{
    if (!vga_safe) { gfx_aa_fill(x, y, size, size, logo_px, &size); return; }
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++) {
            int c = gcolor(LOGO_AT(j * 16 / size, i * 16 / size));
            if (c >= 0) gfx_pixel(x + i, y + j, c);
        }
}

static u8 tcolor(char c, u8 bg)
{
#ifdef DISTRO_LOGO
    return c ? own_vga[(int)c] : bg;
#endif
    switch (c) {
    case 'D': return BLUE; case 'B': return LIGHTBLUE; case 'L': return LIGHTCYAN;
    case 'W': return WHITE; case 'Y': return YELLOW;
    }
    return bg;
}

/* В текстовом режиме: 16 столбцов x 8 строк, символ 0xDC
   (нижняя половинка клетки) — каждая клетка = 2 точки логотипа */
void logo_text(int col, int row, u8 bg)
{
    for (int r = 0; r < 8; r++)
        for (int i = 0; i < 16; i++) {
            u8 top = tcolor(LOGO_AT(r * 2, i), bg), bot = tcolor(LOGO_AT(r * 2 + 1, i), bg);
            screen_put(col + i, row + r, (char)0xDC, bot | (top << 4));
        }
}

/* Команда logo: логотип и сведения о системе (как neofetch) */
void cmd_logo(char *arg)
{
    (void)arg;
    char info[8][48];
    u32 s = timer_ticks() / TIMER_HZ;
    ksprintf(info[0], "Runix %s", T(RUNIX_VERSION));
    ksprintf(info[1], "-----------");
    ksprintf(info[2], "Kernel: own, C, %s", RUNIX_BITS);
    ksprintf(info[3], "Memory: %u MB", 1 + BOOT_MEM_KB / 1024);
    ksprintf(info[4], "Disk:   %u KB free", fs_free_bytes() / 1024);
    ksprintf(info[5], "Screen: text 80x25, desk %dx%d", vga_safe ? 320 : vga_cur_w(), vga_safe ? 200 : vga_cur_h());
    ksprintf(info[6], "Uptime: %u h %u min", s / 3600, s / 60 % 60);
    ksprintf(info[7], "User:   %s", user_name()[0] ? user_name() : "administrator");
    u8 old = get_color();
    for (int r = 0; r < 8; r++) {
        for (int i = 0; i < 16; i++) {
            u8 top = tcolor(LOGO_AT(r * 2, i), BLACK), bot = tcolor(LOGO_AT(r * 2 + 1, i), BLACK);
            set_color(bot, top);
            putch((char)0xDC);
        }
        set_color(r == 0 ? YELLOW : LIGHTCYAN, BLACK);
        puts("   ");
        puts(info[r]);
        set_color(old & 15, old >> 4);
        putch('\n');
    }
}
