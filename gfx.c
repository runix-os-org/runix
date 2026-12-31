/* ============================================================
   gfx.c — рисование в графическом режиме (640x480 или 320x200).

   Рисуем не прямо на экран, а в "задний буфер" (back) — массив
   в обычной памяти, по номеру цвета на точку. Когда кадр готов,
   gfx_present() переносит его на экран одним махом — так
   картинка не мерцает.

   Рисовать можно и в другие "поверхности" (struct surface),
   например в маленькую картинку иконки, — gfx_target() выбирает,
   куда рисуют все функции.

   Буквы — из шрифта 8x8, который загрузчик скопировал у BIOS
   по адресу 0x2000 (8 байт на букву, бит 1 = точка).
   ============================================================ */
#include "runix.h"

#define VGA_MEM ((u8 *)0xA0000)
#define FONT    ((const u8 *)0x2000)

/* Размер экрана: 320x200 (старый режим VGA) или 640x480
   (видеокарта VirtualBox/Bochs, vga.c). Точка в буфере — номер
   цвета 0..511 (2 байта), а сам цвет — в таблице palette. */
int gfx_w = 320, gfx_h = 200;
static u16 small_back[320 * 200];
static u16 *back = small_back;
struct surface screen = { small_back, 320, 200 };
static struct surface *t = &screen;
static u32 palette[2048];                /* 0x00RRGGBB — так на экране (с учётом яркости) */
static u32 pal_true[2048];               /* (с 3.0) настоящие цвета — для смешивания */
static int bright_pct = 100;
int rgb16_on = 1;                        /* (4.0) картинки и видео — прямыми цветами (0 — как до 4.0, узором из палитры) */             /* программная яркость (brightness.c) */
int gfx_warm;                            /* (4.7) тёплый экран: меньше синего и чуть меньше зелёного */
static u32 dk[3] = { 256, 256, 256 };    /* во сколько раз (x256) темнее красный, зелёный, синий */
static u32 dim(u32 c) { return (c >> 16 & 255) * dk[0] >> 8 << 16 | (c >> 8 & 255) * dk[1] >> 8 << 8 | (c & 255) * dk[2] >> 8; }
static u8  low_map[2048];                /* какой из 256 цветов взять в режиме 320x200 */
static u32 *lfb;                        /* видеопамять режима 640x480 (0 — режим 320x200) */
static int off_x, off_y;

/* Масштаб (большие экраны): задний буфер — настоящего размера pw x ph, а все
   программы рисуют в "логических" точках gfx_w x gfx_h = pw x ph / (sc / 256).
   Прямоугольники растягиваются, а буквы системного шрифта и шрифтов сайтов
   рисуются сразу в настоящем размере — чёткие, а не просто увеличенные. */
static int pw = 320, ph = 200, sc = 256;
int gfx_phys_w(void) { return pw; }
int gfx_phys_h(void) { return ph; }
int gfx_scale(void) { return sc; }
int gfx_scaled(void) { return sc != 256 && t == &screen; }
#define PX(v) ((v) * sc >> 8)                /* логическая координата -> настоящая */

/* закрасить настоящие точки [x0,x1) x [y0,y1) */
static u32 bg24(int y);
static inline u32 get(const u16 *p) { return *p | (t->e ? (u32)t->e[p - t->p] << 16 : 0); }
static inline void put(u16 *p, u32 c) { *p = c; if (t->e) t->e[p - t->p] = c >> 16; }
void gfx_put(u16 *p, u32 c) { put(p, c); }
static void row_fill(u16 *p, int n, u32 c) { if (t->e) memset(t->e + (p - t->p), c >> 16, n); while (n-- > 0) *p++ = c; }
static void prect(int x0, int y0, int x1, int y1, u32 c)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= PX(gfx_w) || x1 > pw) x1 = pw;   /* (4.4) до самого края: при дробном масштабе оставались 1-2 полоски */
    if (y1 >= PX(gfx_h) || y1 > ph) y1 = ph;
    for (int j = y0; j < y1; j++) {
        if (x1 > x0) row_fill(back + j * pw + x0, x1 - x0, c == COLOR_BG ? bg24(j * 256 / sc) : c);
    }
}

/* точка в настоящих координатах с прозрачностью (буквы на большом экране) */
static void blend_at(u16 *p, u32 c, int a);
void gfx_blend_phys(int x, int y, u32 c, int a)
{
    x += PX(off_x); y += PX(off_y);
    if (x < 0 || y < 0 || x >= pw || y >= ph || a <= 0) return;
    blend_at(&back[y * pw + x], c, a);
}

void gfx_target(struct surface *s) { t = s ? s : &screen; }
struct surface *gfx_current(void) { return t; }
/* (4.0) 65 тысяч цветов: номер 0..2047 — цвет палитры (как раньше), а 2048..65535 —
   "прямой" цвет RGB565 (5 бит красного, 6 зелёного, 5 синего). У прямых красный
   не бывает 0 (иначе это номер палитры): такие цвета берут красный 1 из 31 — на глаз
   то же. Чистый белый — номер палитры WHITE (0xFFFF занят: "нет цвета"). */
static inline u32 c565(u16 c)
{
    u32 r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}
static u32 c_deep(u32 c)                            /* (4.7) RGB565 + слой e */
{
    u32 b = c565(c), e = c >> 16;
    if (!e) return b;
    b ^= (e >> 3 & 3) << 8 | (e & 7);
    return (c >> 11 & 31) == 1 ? (b & 0xFFFF) | ((e >> 5 ^ 4) << 17) : b ^ (e >> 5) << 16;   /* красный 0..15: у него код 1, а в слое — половина */
}
static inline u32 c_true(u32 c) { return (u16)c < 2048 ? pal_true[(u16)c] : c_deep(c); }
static inline u32 c_scr(u32 c) { return (u16)c < 2048 ? palette[(u16)c] : dim(c_deep(c)); }
u32 gfx_c24(int r, int g, int b)                    /* r, g, b — 0..255 */
{
    if (!screen.e) return rgb16_on ? rgb16(r, g, b) : rgb_color(r, g, b);
    u32 v = (r < 16 ? 1 : r >> 3) << 11 | (g >> 2) << 5 | b >> 3, k = c565(v);
    return v | (r < 16 ? r >> 1 ^ 4 : (r ^ k >> 16) & 7) << 21 | ((g ^ k >> 8) & 3) << 19 | ((b ^ k) & 7) << 16;
}
static u32 mix(u32 a, u32 b, int k)                 /* k: 0 — a, 256 — b */
{
    int n = 256 - k;
    return gfx_c24(((a >> 16 & 255) * n + (b >> 16 & 255) * k) >> 8, ((a >> 8 & 255) * n + (b >> 8 & 255) * k) >> 8, ((a & 255) * n + (b & 255) * k) >> 8);
}
static u32 bg24(int y)                              /* фон стола: между оттенками палитры — свои */
{
    int k = gfx_bg_color(y) - 256, f = y * 128 * 32 / TASKBAR_Y & 255;
    if (!t->e) return 256 + k;
    k &= ~7;
    return mix(pal_true[256 + k], pal_true[k < 120 ? 264 + k : 383], f);
}
u16 rgb16(int r, int g, int b)
{
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx - mn < 8) return rgb_color(r, g, b);       /* серые — из палитры: 64 ровных оттенка (у RGB565 серый отдаёт зеленью) */
    u16 v = (u16)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
    if (v < 2048) v |= 1 << 11;
    if (v == 0xFFFF) return WHITE;
    return v;
}
u16 gfx_pal_of(u16 c) { if (c < 2048) return c; u32 v = c565(c); return rgb_color(v >> 16 & 255, v >> 8 & 255, v & 255); }   /* ближайший из палитры */
static u8 low_of(u16 c) { return low_map[gfx_pal_of(c)]; }
u32  gfx_rgb(u32 c) { return c_true(c); }             /* настоящий цвет 0x00RRGGBB */

/* Цвет r, g, b (0..255) -> номер в палитре из 2048 цветов: серые — из 64 оттенков,
   остальные — из куба 11x11x11 (по 11 уровней красного, зелёного и синего) */
u16 rgb_color(int r, int g, int b)
{
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    if (!r && !g && !b) return BLACK;
    if (r == 255 && g == 255 && b == 255) return WHITE;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx - mn < 10) return COLOR_GREY + ((r + g + b) * 63 + 382) / 765;
    return COLOR_CUBE + ((r * 10 + 127) / 255) * 121 + ((g * 10 + 127) / 255) * 11 + (b * 10 + 127) / 255;
}

/* То же, но с "подмешиванием" (узор 4x4): соседние точки берут соседние цвета куба,
   и глаз видит промежуточный оттенок — плавные переходы без полос */
u16 rgb_dither(int r, int g, int b, int x, int y)
{
    if (rgb16_on) return rgb16(r, g, b);                /* (4.0) 65 тысяч цветов: узор не нужен */
    static const signed char bayer[4][4] = { {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5} };
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int d = bayer[y & 3][x & 3] * 2 - 15;                  /* -15..15 */
    if (mx - mn < 10) d = d * 4 / 25;                       /* серые: шаг 4 */
    else d = d * 25 / 30;                                   /* куб: шаг 25 */
    return rgb_color(r + d, g + d, b + d);
}

/* Тёмные окна: пока включено, светлые подложки (gfx_rect) становятся
   тёмно-серыми, а тёмные буквы (gfx_char) — светлыми.
   Серые 16..31 палитры: уровень (i - 16) * 4 из 63. */
static int dark;
void gfx_dark(int on) { dark = on; }
int  gfx_dark_get(void) { return dark; }
static u32 dark_bg(u32 c)
{
    if (!dark) return c;
    if (c == LIGHTGRAY) return 19;              /* #303030 — окно */
    if (c == WHITE) return 18;                  /* #202020 — поля, страница */
    return c;
}
static u16 dark_fg(u16 c)
{
    if (!dark) return c;
    switch (c) {
    case BLACK: return 29;                      /* #d2d2d2 */
    case DARKGRAY: return 26;                   /* #a2a2a2 */
    case BLUE: return LIGHTBLUE;
    case GREEN: return LIGHTGREEN;
    case RED: return LIGHTRED;
    case MAGENTA: return PINK;
    }
    return c;
}

/* Сдвиг всех рисунков (обои рассчитаны на 320x200 — сдвигаем их на место) */
void gfx_offset(int dx, int dy) { off_x = dx; off_y = dy; }

/* Выбрать режим: размер, задний буфер и видеопамять (fb = 0 — режим 320x200) */
void gfx_set_mode(int w, int h, u16 *buffer, u32 *fb) { gfx_set_mode_scaled(w, h, 256, buffer, fb); }

/* настоящий размер w x h, масштаб s (256 — 100%, 384 — 150%, 512 — 200%) */
void gfx_set_mode_scaled(int w, int h, int s, u16 *buffer, u32 *fb)
{
    pw = w; ph = h; sc = s < 256 ? 256 : s;
    gfx_w = w * 256 / sc; gfx_h = h * 256 / sc;
    back = buffer ? buffer : small_back;
    if (buffer) memset(buffer, 0, (unsigned long)w * h * 2);   /* (4.4) настоящий компьютер: в памяти мусор — полоски у края */
    lfb = fb;
    screen.e = fb && buffer && DEEP_OK ? DEEP_AT(0) : 0;
    if (screen.e) memset(screen.e, 0, w * h);
    screen.p = back; screen.w = gfx_w; screen.h = gfx_h;
    t = &screen;
}

/* Задать цвет палитры: r, g, b — от 0 до 63 */
void gfx_set_color(int i, int r, int g, int b)
{
    if (i < 0 || i > 2047) return;
    pal_true[i] = (u32)(r * 255 / 63) << 16 | (u32)(g * 255 / 63) << 8 | (u32)(b * 255 / 63);
    palette[i] = dim(pal_true[i]);
    if (i < 256) {
        low_map[i] = i;
        if (!lfb) { outb(0x3C8, i); outb(0x3C9, r * bright_pct / 100); outb(0x3C9, g * bright_pct / 100); outb(0x3C9, b * bright_pct / 100); }
    } else if (i < 384) low_map[i] = 64 + (i - 256) / 4;       /* фон стола: 32 оттенка вместо 128 */
    else {                                                     /* ближайший из 16 основных */
        int best = 0, bd = 1 << 30;
        for (int k = 0; k < 16; k++) {
            int dr = (int)(pal_true[k] >> 16 & 255) - r * 4, dg = (int)(pal_true[k] >> 8 & 255) - g * 4, db = (int)(pal_true[k] & 255) - b * 4;
            int d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = k; }
        }
        low_map[i] = best;
    }
}

/* Цвет фона стола в строке y: плавный переход, 128 оттенков (256..383) */
u16 gfx_bg_color(int y)
{
    int k = y * 128 / TASKBAR_Y;
    return 256 + (k < 0 ? 0 : k > 127 ? 127 : k);
}

/* "Увеличение рисунка": значок нарисован в клетках 32x24, а показать его надо
   размером, например, 24x18 — и на большом экране чётко, по настоящим точкам.
   Пока включено, gfx_rect (и всё, что через него) пересчитывает координаты:
   x -> zx + x * zsx / 256 (в 1/256 логической точки). */
static int zm_on, zm_x, zm_y, zm_sx, zm_sy;
void gfx_zoom(int x, int y, int sx256, int sy256) { zm_on = 1; zm_x = x; zm_y = y; zm_sx = sx256; zm_sy = sy256; }
void gfx_zoom_off(void) { zm_on = 0; }
int  gfx_zooming(void) { return zm_on; }
static void zoom_rect(int x, int y, int w, int h, u32 c)
{
    if (c == TRANSPARENT) return;
    c = dark_bg(c);
    int X0 = (zm_x + off_x) * 256 + x * zm_sx, X1 = X0 + w * zm_sx;     /* в 1/256 логической точки */
    int Y0 = (zm_y + off_y) * 256 + y * zm_sy, Y1 = Y0 + h * zm_sy;
    if (t == &screen && sc != 256) { prect((X0 * (sc >> 2)) >> 14, (Y0 * (sc >> 2)) >> 14, (X1 * (sc >> 2)) >> 14, (Y1 * (sc >> 2)) >> 14, c); return; }
    int x0 = (X0 + 128) >> 8, x1 = (X1 + 128) >> 8, y0 = (Y0 + 128) >> 8, y1 = (Y1 + 128) >> 8;
    if (x1 == x0 && w > 0) x1 = x0 + 1;                 /* тонкая линия не пропадает */
    if (y1 == y0 && h > 0) y1 = y0 + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > t->w) x1 = t->w;
    if (y1 > t->h) y1 = t->h;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) put(&t->p[j * t->w + i], c);
}

/* ---------- сглаженные фигуры для значков (в режиме увеличения) ----------
   Координаты значка — в 1/256 клетки; переводим в 1/256 настоящей точки и
   каждую точку на краю делим на 4x4 подточки: сколько внутри — столько цвета. */
typedef long long i64;
static i64 zpx(i64 d) { int S = t == &screen ? sc : 256; return ((i64)(zm_x + off_x) * 256 + d * zm_sx / 256) * S / 256; }
static i64 zpy(i64 d) { int S = t == &screen ? sc : 256; return ((i64)(zm_y + off_y) * 256 + d * zm_sy / 256) * S / 256; }
enum { AA_ELL, AA_CAP, AA_RRECT };
static int aa_in(int kind, const i64 *p, i64 X, i64 Y)
{
    if (kind == AA_ELL) {                                   /* p: cx, cy, rx, ry */
        i64 dx = X - p[0], dy = Y - p[1];
        return dx * dx * p[3] / 256 * p[3] + dy * dy * p[2] / 256 * p[2] <= p[2] * p[2] / 256 * p[3] * p[3];
    }
    if (kind == AA_CAP) {                                   /* отрезок p0..p1 толщиной 2*p4 */
        i64 vx = p[2] - p[0], vy = p[3] - p[1], wx = X - p[0], wy = Y - p[1], L = vx * vx + vy * vy, k = wx * vx + wy * vy;
        if (L == 0 || k <= 0) return wx * wx + wy * wy <= p[4] * p[4];                          /* ближе всего — начало */
        if (k >= L) { i64 ex = X - p[2], ey = Y - p[3]; return ex * ex + ey * ey <= p[4] * p[4]; }   /* конец */
        i64 cr = wx * vy - wy * vx;                                                              /* расстояние до прямой = cr / |v| (без деления) */
        return (cr >> 8) * (cr >> 8) <= (p[4] * p[4] * L >> 16);   /* (3.1) без потери точности у тонких линий */
    }
    /* AA_RRECT: p: x0, y0, x1, y1, r */
    i64 cx = X < p[0] + p[4] ? p[0] + p[4] : X > p[2] - p[4] ? p[2] - p[4] : X;
    i64 cy = Y < p[1] + p[4] ? p[1] + p[4] : Y > p[3] - p[4] ? p[3] - p[4] : Y;
    if (X < p[0] || X > p[2] || Y < p[1] || Y > p[3]) return 0;
    i64 ex = X - cx, ey = Y - cy;
    return ex * ex + ey * ey <= p[4] * p[4];
}
/* ---------- (3.1) сглаженные круги и линии для всего стола (часы, логотип) ----------
   Координаты — в 1/256 логической точки; переводим в 1/256 настоящей. */
static i64 lpx(i64 d) { int S = t == &screen ? sc : 256; return ((i64)off_x * 256 + d) * S / 256; }
static i64 lpy(i64 d) { int S = t == &screen ? sc : 256; return ((i64)off_y * 256 + d) * S / 256; }
static void aa_paint(int kind, const i64 *p, i64 bx0, i64 by0, i64 bx1, i64 by1, u16 c);
static void aa_ellipse(i64 cx, i64 cy, i64 rx, i64 ry, u16 c);
void gfx_aa_disc(int cx, int cy, int r, u16 c)
{
    if (zm_on) { aa_ellipse(cx, cy, r, r, c); return; }
    i64 p[4] = { lpx(cx), lpy(cy), lpx(cx + r) - lpx(cx), 0 };
    p[3] = p[2];
    aa_paint(AA_ELL, p, p[0] - p[2], p[1] - p[3], p[0] + p[2], p[1] + p[3], c);
}
void gfx_aa_line(int x0, int y0, int x1, int y1, int half, u16 c)    /* толщина 2*half, концы круглые */
{
    i64 p[5] = { lpx(x0), lpy(y0), lpx(x1), lpy(y1), lpx(half) - lpx(0) };
    if (p[4] < 64) p[4] = 64;
    aa_paint(AA_CAP, p, (p[0] < p[2] ? p[0] : p[2]) - p[4], (p[1] < p[3] ? p[1] : p[3]) - p[4], (p[0] > p[2] ? p[0] : p[2]) + p[4], (p[1] > p[3] ? p[1] : p[3]) + p[4], c);
}
/* Любая фигура: col(X, Y) — цвет в точке (X, Y в 1/256 точки от угла x,y) или -1.
   В каждой настоящей точке 4x4 пробы: средний цвет, прозрачность — сколько попало. */
void gfx_aa_fill(int x, int y, int w, int h, int (*col)(int X, int Y, void *ctx), void *ctx)
{
    int S = t == &screen ? sc : 256;
    u16 *buf = t == &screen ? back : t->p;
    int bw = t == &screen ? pw : t->w, bh = t == &screen ? ph : t->h;
    int X0 = (int)(lpx(x * 256) >> 8), Y0 = (int)(lpy(y * 256) >> 8), X1 = (int)((lpx((x + w) * 256) + 255) >> 8), Y1 = (int)((lpy((y + h) * 256) + 255) >> 8);
    int ox = (off_x + x) * 256, oy = (off_y + y) * 256;
    for (int py = Y0 < 0 ? 0 : Y0; py < Y1 && py < bh; py++)
        for (int px = X0 < 0 ? 0 : X0; px < X1 && px < bw; px++) {
            int n = 0, R = 0, G = 0, B = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    int lx = (px * 256 + sx * 64 + 32) * 256 / S - ox, ly = (py * 256 + sy * 64 + 32) * 256 / S - oy;
                    int c = col(lx, ly, ctx);
                    if (c < 0) continue;
                    u32 v = c_true(c);
                    R += v >> 16 & 255; G += v >> 8 & 255; B += v & 255; n++;
                }
            if (n) blend_at(&buf[py * bw + px], dark_bg(gfx_c24(R / n, G / n, B / n)), n == 16 ? 255 : n * 16);
        }
}
/* bx0..by1 — края в 1/256 настоящей точки */
static void aa_paint(int kind, const i64 *p, i64 bx0, i64 by0, i64 bx1, i64 by1, u16 c)
{
    if (c == TRANSPARENT) return;
    c = dark_bg(c);
    u16 *buf = t == &screen ? back : t->p;
    int bw = t == &screen ? pw : t->w, bh = t == &screen ? ph : t->h;
    int x0 = (int)(bx0 >> 8) - 1, y0 = (int)(by0 >> 8) - 1, x1 = (int)(bx1 >> 8) + 2, y1 = (int)(by1 >> 8) + 2;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > bw) x1 = bw;
    if (y1 > bh) y1 = bh;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            int n = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) n += aa_in(kind, p, (i64)x * 256 + sx * 64 + 32, (i64)y * 256 + sy * 64 + 32);
            if (n) blend_at(&buf[y * bw + x], c, n == 16 ? 255 : n * 16);
        }
}
static void aa_ellipse(i64 cx, i64 cy, i64 rx, i64 ry, u16 c)        /* всё — в 1/256 клетки значка */
{
    i64 p[4] = { zpx(cx), zpy(cy), zpx(cx + rx) - zpx(cx), zpy(cy + ry) - zpy(cy) };
    if (p[2] < 64) p[2] = 64;
    if (p[3] < 64) p[3] = 64;
    aa_paint(AA_ELL, p, p[0] - p[2], p[1] - p[3], p[0] + p[2], p[1] + p[3], c);
}
/* скруглённый прямоугольник (рамка значков, кнопки): радиус r клеток */
void gfx_rrect(int x, int y, int w, int h, int r, u16 c)
{
    if (!zm_on) { gfx_rect(x, y, w, h, c); return; }
    i64 p[5] = { zpx(x * 256), zpy(y * 256), zpx((x + w) * 256), zpy((y + h) * 256), zpx((x + r) * 256) - zpx(x * 256) };
    aa_paint(AA_RRECT, p, p[0], p[1], p[2], p[3], c);
}
/* плавный переход цвета сверху вниз */
void gfx_vgrad(int x, int y, int w, int h, u16 c1, u16 c2)
{
    u32 a = c_true(c1), b = c_true(c2);
    if (zm_on) {
        int X0 = (int)(zpx(x * 256) >> 8), X1 = (int)(zpx((x + w) * 256) >> 8), Y0 = (int)(zpy(y * 256) >> 8), Y1 = (int)(zpy((y + h) * 256) >> 8);
        u16 *buf = t == &screen ? back : t->p;
        int bw = t == &screen ? pw : t->w, bh = t == &screen ? ph : t->h;
        for (int j = Y0 < 0 ? 0 : Y0; j < Y1 && j < bh; j++) {
            int k = Y1 > Y0 + 1 ? (j - Y0) * 256 / (Y1 - Y0 - 1) : 0;
            u32 c = mix(a, b, k);
            for (int i = X0 < 0 ? 0 : X0; i < X1 && i < bw; i++) put(&buf[j * bw + i], c);
        }
        return;
    }
    for (int j = 0; j < h; j++) {
        int k = h > 1 ? j * 256 / (h - 1) : 0;
        gfx_rect(x, y + j, w, 1, mix(a, b, k));
    }
}

/* (4.6) полупрозрачная заливка окна: сквозь неё видно то, что уже нарисовано. Без размытия */
void gfx_glass(int x, int y, int w, int h, u16 c, u16 c2, int a)
{
    x += off_x; y += off_y;
    if (w <= 0 || h <= 0) return;
    int s = t == &screen ? sc : 256, bw = t == &screen ? pw : t->w, bh = t == &screen ? ph : t->h;
    u16 *buf = t == &screen ? back : t->p;
    int x0 = x * s / 256, y0 = y * s / 256, x1 = (x + w) * s / 256, y1 = (y + h) * s / 256, W = x1 - x0;
    u32 p = c_true(dark_bg(c)), q = c_true(dark_bg(c2));
    int na = 256 - a;
    int r = (p >> 16 & 255) * a, g = (p >> 8 & 255) * a, b = (p & 255) * a;
    for (int j = y0 < 0 ? 0 : y0; j < y1 && j < bh; j++)
        for (int i = x0 < 0 ? 0 : x0; i < x1 && i < bw; i++) {
            if (p != q) {                                       /* переход цвета (заголовок) */
                int k = (i - x0) * 256 / W;
                r = ((p >> 16 & 255) * (256 - k) + (q >> 16 & 255) * k) / 256 * a; g = ((p >> 8 & 255) * (256 - k) + (q >> 8 & 255) * k) / 256 * a; b = ((p & 255) * (256 - k) + (q & 255) * k) / 256 * a;
            }
            u16 *d = &buf[j * bw + i];
            u32 u = c_true(get(d));
            int R = (r + (int)(u >> 16 & 255) * na) >> 8, G = (g + (int)(u >> 8 & 255) * na) >> 8, B = (b + (int)(u & 255) * na) >> 8;
            put(d, gfx_c24(R, G, B));
        }
}

/* Затемнить прямоугольник (тени окон): a 0..255 */
void gfx_darken(int x, int y, int w, int h, int a)
{
    x += off_x; y += off_y;
    if (t != &screen || w <= 0 || h <= 0) return;
    int x0 = PX(x), y0 = PX(y), x1 = PX(x + w), y1 = PX(y + h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > pw) x1 = pw;
    if (y1 > ph) y1 = ph;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) blend_at(&back[j * pw + i], BLACK, a);
}

/* Скруглённые углы окон: до рисования окна запомнить, что под его углами,
   после — вернуть это за краем дуги (на краю — смешать: сглаживание) */
#define CR_MAX 16
static u32 cr_save[4][CR_MAX * CR_MAX];
static int cr_x0, cr_y0, cr_x1, cr_y1, cr_r, cr_on;
void gfx_corners_save(int x, int y, int w, int h, int r)
{
    cr_on = 0;
    if (t != &screen || !lfb) return;
    x += off_x; y += off_y;
    cr_x0 = PX(x); cr_y0 = PX(y); cr_x1 = PX(x + w); cr_y1 = PX(y + h); cr_r = PX(r);
    if (cr_r > CR_MAX) cr_r = CR_MAX;
    if (cr_r < 2 || cr_x0 < 0 || cr_y0 < 0 || cr_x1 > pw || cr_y1 > ph) return;
    for (int k = 0; k < 4; k++) {
        int bx = k & 1 ? cr_x1 - cr_r : cr_x0, by = k & 2 ? cr_y1 - cr_r : cr_y0;
        for (int j = 0; j < cr_r; j++) for (int i = 0; i < cr_r; i++) cr_save[k][j * cr_r + i] = get(&back[(by + j) * pw + bx + i]);
    }
    cr_on = 1;
}
void gfx_corners_restore(int top_only)
{
    if (!cr_on) return;
    cr_on = 0;
    int r = cr_r;
    for (int k = 0; k < (top_only ? 2 : 4); k++) {
        int bx = k & 1 ? cr_x1 - r : cr_x0, by = k & 2 ? cr_y1 - r : cr_y0;
        int cx = k & 1 ? 0 : r, cy = k & 2 ? 0 : r;        /* центр дуги (в 1/4 точки — ниже) */
        for (int j = 0; j < r; j++)
            for (int i = 0; i < r; i++) {
                int n = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        int dx = (i * 4 + sx) * 2 + 1 - cx * 8, dy = (j * 4 + sy) * 2 + 1 - cy * 8;
                        n += dx * dx + dy * dy <= r * r * 64;
                    }
                u16 *p = &back[(by + j) * pw + bx + i];
                if (n < 16) { u32 w = get(p); put(p, cr_save[k][j * r + i]); if (n) blend_at(p, w, n * 16); }
            }
    }
}

void gfx_rect(int x, int y, int w, int h, u32 c)
{
    if (zm_on) { zoom_rect(x, y, w, h, c); return; }
    x += off_x; y += off_y;
    if (x < 0) { w += x; x = 0; }           /* обрезаем по краям */
    if (y < 0) { h += y; y = 0; }
    if (x + w > t->w) w = t->w - x;
    if (y + h > t->h) h = t->h - y;
    if (w <= 0 || h <= 0) return;
    c = dark_bg(c);
    if (t == &screen && sc != 256) { prect(PX(x), PX(y), PX(x + w), PX(y + h), c); return; }
    for (int j = y; j < y + h; j++) row_fill(t->p + j * t->w + x, w, c == COLOR_BG ? bg24(j) : c);
}

void gfx_pixel(int x, int y, u32 c)
{
    if (zm_on) { zoom_rect(x, y, 1, 1, c); return; }
    x += off_x; y += off_y;
    if (x >= 0 && y >= 0 && x < t->w && y < t->h) {
        if (t == &screen && sc != 256) prect(PX(x), PX(y), PX(x + 1), PX(y + 1), c);
        else put(&t->p[y * t->w + x], c);
    }
}

/* Точка цвета c поверх того, что уже нарисовано, с прозрачностью a (0..255):
   так рисуются мягкие края букв из шрифтов сайтов */
void gfx_blend(int x, int y, u16 c, int a)
{
    x += off_x; y += off_y;
    if (x < 0 || y < 0 || x >= t->w || y >= t->h || a <= 0) return;
    if (t == &screen && sc != 256) {
        for (int j = PX(y); j < PX(y + 1); j++) for (int i = PX(x); i < PX(x + 1); i++) blend_at(&back[j * pw + i], c, a);
        return;
    }
    blend_at(&t->p[y * t->w + x], c, a);
}
void gfx_blend_px(u16 *p, u32 c, int a) { if (a > 0) blend_at(p, c, a); }   /* точка буфера: смешать с цветом c (a 0..255) */
static void blend_at(u16 *p, u32 c, int a)
{
    if (a >= 250) { put(p, c); return; }
    u32 f = c_true(c), b = c_true(get(p));
    int r = ((f >> 16 & 255) * a + (b >> 16 & 255) * (255 - a)) / 255;
    int g = ((f >> 8 & 255) * a + (b >> 8 & 255) * (255 - a)) / 255;
    int bl = ((f & 255) * a + (b & 255) * (255 - a)) / 255;
    put(p, gfx_c24(r, g, bl));   /* (4.0) края букв и значков — плавнее */
}

/* (4.7) рисунок-маска n x n (1 бит на точку, n кратно 8) в прямоугольник значка; c0 -> c1 (0xRRGGBB) сверху вниз.
   Каждая настоящая точка — среднее по своему кусочку маски: края гладкие при любом размере */
void gfx_mask(const u8 *m, int n, int x, int y, int w, int h, u32 c0, u32 c1)
{
    int zx = zm_on ? zm_sx : 256, zy = zm_on ? zm_sy : 256, s = t == &screen ? sc : 256;
    int X = ((zm_on ? zm_x : 0) + off_x) * 256 + x * zx, Y = ((zm_on ? zm_y : 0) + off_y) * 256 + y * zy;
    int x0 = X * (s >> 2) >> 14, y0 = Y * (s >> 2) >> 14, W = ((X + w * zx) * (s >> 2) >> 14) - x0, H = ((Y + h * zy) * (s >> 2) >> 14) - y0;
    int mw = t == &screen ? pw : t->w, mh = t == &screen ? ph : t->h;
    u16 *base = t == &screen ? back : t->p;
    for (int j = 0; j < H; j++) {
        int a0 = j * n / H, a1 = (j + 1) * n / H, k = H > 1 ? j * 255 / (H - 1) : 0, v[3];
        if (a1 <= a0) a1 = a0 + 1;
        for (int i = 0; i < 3; i++) { int p = c0 >> (16 - i * 8) & 255, q = c1 >> (16 - i * 8) & 255; v[i] = p + (q - p) * k / 255; }
        u32 c = gfx_c24(v[0], v[1], v[2]);
        if (y0 + j < 0 || y0 + j >= mh) continue;
        for (int i = 0; i < W; i++) {
            int b0 = i * n / W, b1 = (i + 1) * n / W, sum = 0;
            if (b1 <= b0) b1 = b0 + 1;
            if (x0 + i < 0 || x0 + i >= mw) continue;
            for (int q = a0; q < a1; q++) for (int p = b0; p < b1; p++) sum += m[(q * n + p) >> 3] >> (7 - (p & 7)) & 1;
            int al = sum * 255 / ((a1 - a0) * (b1 - b0));
            u16 *d = base + (y0 + j) * mw + x0 + i;
            if (*d == TRANSPARENT) al = al > 127 ? 255 : 0;          /* под точкой пусто (маленький экран) — смешивать не с чем */
            if (al) blend_at(d, c, al);
        }
    }
}

/* ---------- единый стиль (4.4): одна кнопка, одна карточка, одна тень на всю систему ----------
   gfx_square = 1 — прямые углы, как раньше (темы Windows 95 и «Классика», маленький экран) */
int gfx_square;
int gfx_style;                                      /* (4.7) ST_95 — Windows 95, ST_AERO — Frutiger Aero, ST_GNOME — Gnome, 0 — обычный */
/* выпуклая (или вдавленная) рамка в духе Windows 95: свет слева сверху */
void gfx_bevel(int x, int y, int w, int h, int down)
{
    gfx_rect(x, y, w, 1, down ? DARKGRAY : WHITE); gfx_rect(x, y, 1, h, down ? DARKGRAY : WHITE);
    gfx_rect(x, y + h - 1, w, 1, down ? WHITE : BLACK); gfx_rect(x + w - 1, y, 1, h, down ? WHITE : BLACK);
    if (h < 10) return;
    if (down) { gfx_rect(x + 1, y + 1, w - 2, 1, BLACK); gfx_rect(x + 1, y + 1, 1, h - 2, BLACK); }
    else { gfx_rect(x + 1, y + h - 2, w - 2, 1, DARKGRAY); gfx_rect(x + w - 2, y + 1, 1, h - 2, DARKGRAY); }
}
/* блик, как на стекле: верхняя половина светлее, снизу — отсвет */
void gfx_gloss(int x, int y, int w, int h)
{
    u16 c = RGBX(250, 254, 255);
    gfx_glass(x + 1, y + 1, w - 2, h / 2 - 1, c, c, 100);
    gfx_glass(x + 2, y + h - 3, w - 4, 2, c, c, 60);
}
u16 gfx_accent = BLUE;                              /* цвет темы: все синие кнопки рисуются им */
void gfx_round(int x, int y, int w, int h, int r, u16 c)
{
    if (gfx_square || !lfb || zm_on || w < 2 * r || h < 2 * r) { gfx_rect(x, y, w, h, c); return; }
    i64 p[5] = { lpx(x * 256), lpy(y * 256), lpx((x + w) * 256), lpy((y + h) * 256), 0 };
    p[4] = lpx((x + r) * 256) - p[0];
    gfx_rect(x + r, y, w - 2 * r, h, c);
    gfx_rect(x, y + r, r, h - 2 * r, c);
    gfx_rect(x + w - r, y + r, r, h - 2 * r, c);
    for (int k = 0; k < 4; k++) {                   /* углы — со сглаживанием */
        i64 ax = k & 1 ? p[2] - p[4] : p[0], ay = k & 2 ? p[3] - p[4] : p[1];
        aa_paint(AA_RRECT, p, ax + 256, ay + 256, ax + p[4] - 512, ay + p[4] - 512, c);
    }
}
/* мягкая тень под прямоугольником */
void gfx_shadow(int x, int y, int w, int h)
{
    if (gfx_style == ST_95) return;
    if (gfx_square || !lfb || t != &screen) { gfx_rect(x + 2, y + 2, w, h, BLACK); return; }
    for (int k = 0; k < 4; k++) {
        gfx_darken(x + w + k, y + 4 + k, 1, h - 4, 64 - k * 15);
        gfx_darken(x + 4 + k, y + h + k, w - 3, 1, 64 - k * 15);
    }
}
/* меню и окошки: тень, тонкая рамка, светлая середина */
void gfx_box(int x, int y, int w, int h)
{
    if (gfx_style == ST_95) { gfx_rect(x, y, w, h, LIGHTGRAY); gfx_bevel(x, y, w, h, 0); return; }
    gfx_shadow(x, y, w, h);
    gfx_round(x, y, w, h, 5, gfx_square ? BLACK : gfx_style == ST_AERO ? gfx_accent : DARKGRAY);
    if (gfx_style && !dark) { gfx_round(x + 1, y + 1, w - 2, h - 2, 4, gfx_style == ST_AERO ? RGBX(232, 244, 252) : RGBX(250, 250, 250)); return; }
    gfx_round(x + 1, y + 1, w - 2, h - 2, 4, LIGHTGRAY);
}
/* карточка с заголовком: все виджеты стола */
void gfx_card(int x, int y, int w, int h, const char *title)
{
    gfx_shadow(x, y, w, h);
    if (gfx_style == ST_95) gfx_bevel(x - 1, y - 1, w + 2, h + 2, 0);
    gfx_round(x, y, w, h, 5, WHITE);
    gfx_round(x, y, w, 12, 5, gfx_accent);
    gfx_rect(x, y + 6, w, 6, gfx_accent);
    if (gfx_style == ST_AERO) gfx_gloss(x + 1, y, w - 2, 12);
    gfx_text_fit(x + 5, y + 2, title, WHITE, w - 8, 0);
}
void gfx_button(int x, int y, int w, int h, const char *s, u16 bg)
{
    u16 ink = WHITE;
    if (gfx_style == ST_95 && *s) {                 /* серая выпуклая; что выбрано — видно по цвету букв */
        gfx_rect(x, y, w, h, LIGHTGRAY);
        gfx_bevel(x, y, w, h, 0);
        ink = dark || bg == DARKGRAY ? BLACK : bg == RED ? rgb_color(160, 0, 0) : bg == GREEN ? rgb_color(0, 100, 0) : rgb_color(0, 0, 128);
    } else {
        if (gfx_style == ST_GNOME && bg == DARKGRAY && !dark) { bg = RGBX(205, 205, 208); ink = BLACK; }
        gfx_round(x, y, w, h, gfx_style == ST_GNOME ? 5 : 3, bg == BLUE ? gfx_accent : bg);
        if (gfx_style == ST_AERO) gfx_gloss(x, y, w, h);
    }
    gfx_text_fit(x + 1, y + (h - 8) / 2, s, ink, w - 2, 1);
}
/* выключатель: включено — справа и в цвет темы */
void gfx_switch(int x, int y, int on)
{
    if (gfx_style == ST_95) {                       /* галочка */
        gfx_rect(x + 13, y, 13, 13, WHITE);
        gfx_bevel(x + 13, y, 13, 13, 1);
        if (on) for (int i = 0; i < 7; i++) gfx_rect(x + 16 + i, y + (i < 3 ? 5 + i : 9 - i), 1, 3, dark ? RGBX(232, 234, 236) : BLACK);
        return;
    }
    if (gfx_square || !lfb) { gfx_button(x, y, 40, 13, T(on ? "On" : "Off"), on ? GREEN : RED); return; }
    gfx_round(x + 6, y, 26, 13, 6, on ? gfx_accent : 25);
    gfx_aa_disc((x + (on ? 25 : 13)) * 256 - 128 + (on ? 0 : 0), y * 256 + 1664, 1152, WHITE);
}

/* Рамка толщиной 1 */
void gfx_frame(int x, int y, int w, int h, u16 c)
{
    gfx_rect(x, y, w, 1, c);
    gfx_rect(x, y + h - 1, w, 1, c);
    gfx_rect(x, y, 1, h, c);
    gfx_rect(x + w - 1, y, 1, h, c);
}

u8 *user_font8;                                     /* (4.1) свой шрифт из "Шрифтов" */
void gfx_char(int x, int y, char ch, u16 c)
{
    if (user_font8 && !sysfont_mono) {
        const u8 *g = user_font8 + (u8)ch * 8;
        c = dark_fg(c);
        for (int row = 0; row < 8; row++) for (int col = 0; col < 8; col++) if (g[row] & (0x80 >> col)) gfx_pixel(x + col, y + row, c);
        return;
    }
    if (sysfont_on() && lfb && !zm_on) { sysfont_char(x, y, (u8)ch, dark_fg(c), 8, 8, 0); return; }   /* сглаженный шрифт (ttf.c) */
    const u8 *glyph = glyph8((u8)ch);               /* латиница — из BIOS, кириллица — из cyr.c */
    c = dark_fg(c);
    for (int row = 0; row < 8; row++)
        for (int col = 0; col < 8; col++)
            if (glyph[row] & (0x80 >> col)) gfx_pixel(x + col, y + row, c);
}

/* Крупная буква 8x16 */
void gfx_char16(int x, int y, char ch, u16 c)
{
    if (user_font8) {                                       /* (4.1) свой шрифт: строки вдвое выше */
        const u8 *g = user_font8 + (u8)ch * 8;
        c = dark_fg(c);
        for (int row = 0; row < 16; row++) for (int col = 0; col < 8; col++) if (g[row / 2] & (0x80 >> col)) gfx_pixel(x + col, y + row, c);
        return;
    }
    if (sysfont_on() && lfb) { sysfont_char(x, y, (u8)ch, dark_fg(c), 8, 16, 0); return; }
    const u8 *glyph = vga_font16((u8)ch);
    c = dark_fg(c);
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 8; col++)
            if (glyph[row] & (0x80 >> col)) gfx_pixel(x + col, y + row, c);
}

void gfx_text16(int x, int y, const char *s, u16 c)
{
    for (; *s; s++, x += 8) {
        if ((u8)*s == UNI_MARK) { uni_text(x, y, s + 1, c, 1); return; }   /* дальше — UTF-8 (uni.c) */
        gfx_char16(x, y, *s, c);
    }
}

void gfx_text(int x, int y, const char *s, u16 c)
{
    s = T(s);                                       /* язык интерфейса: надписи из словаря (lang.c) */
    for (; *s; s++, x += 8) {
        if ((u8)*s == UNI_MARK) { uni_text(x, y, s + 1, c, 0); return; }   /* дальше — UTF-8 (uni.c) */
        gfx_char(x, y, *s, c);
    }
}

/* Текст с тенью (для подписей на фоне) */
int gfx_plain;                                       /* (4.6) светлые обои: подписи тёмные, без тени */
void gfx_text_shadow(int x, int y, const char *s, u16 c)
{
    if (gfx_plain) { gfx_text(x, y, s, BLACK); return; }
    gfx_text(x + 1, y + 1, s, BLACK);
    gfx_text(x, y, s, c);
}

/* Целый квадратный корень: наибольшее r, где r*r <= n */
int isqrt(int n)
{
    if (n <= 0) return 0;
    int r = 0;
    while ((r + 1) * (r + 1) <= n) r++;
    return r;
}

/* Закрашенный круг: в строке dy полуширина = sqrt(r*r - dy*dy) */
void gfx_disc(int cx, int cy, int r, u16 c)
{
    if (zm_on) { aa_ellipse(cx * 256 + 128, cy * 256 + 128, r * 256 + 128, r * 256 + 128, c); return; }
    for (int dy = -r; dy <= r; dy++) {
        int dx = isqrt(r * r - dy * dy);
        gfx_rect(cx - dx, cy + dy, 2 * dx + 1, 1, c);
    }
}

/* Закрашенный эллипс с полуосями rx, ry */
void gfx_ellipse(int cx, int cy, int rx, int ry, u16 c)
{
    if (zm_on) { aa_ellipse(cx * 256 + 128, cy * 256 + 128, rx * 256 + 128, ry * 256 + 128, c); return; }
    for (int dy = -ry; dy <= ry; dy++) {
        int dx = isqrt(rx * rx * (ry * ry - dy * dy) / (ry * ry));
        gfx_rect(cx - dx, cy + dy, 2 * dx + 1, 1, c);
    }
}

/* Отрезок (алгоритм Брезенхема: шагаем по одной точке и
   следим за накопленной ошибкой) */
void gfx_line(int x0, int y0, int x1, int y1, u16 c)
{
    if (zm_on) {                                    /* значок: сглаженная линия толщиной в клетку */
        i64 p[5] = { zpx(x0 * 256 + 128), zpy(y0 * 256 + 128), zpx(x1 * 256 + 128), zpy(y1 * 256 + 128), 0 };
        p[4] = (zpx(256) - zpx(0)) / 2;
        if (p[4] < 128) p[4] = 128;
        aa_paint(AA_CAP, p, (p[0] < p[2] ? p[0] : p[2]) - p[4], (p[1] < p[3] ? p[1] : p[3]) - p[4], (p[0] > p[2] ? p[0] : p[2]) + p[4], (p[1] > p[3] ? p[1] : p[3]) + p[4], c);
        return;
    }
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Перенести поверхность src в точку (x, y), растянув/сжав до
   w x h. Цвет transparent не переносим ("прозрачный") */
void gfx_blit_scaled(struct surface *src, int x, int y, int w, int h, u16 transparent)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            u16 c = src->p[(j * src->h / h) * src->w + i * src->w / w];
            if (c != transparent) gfx_pixel(x + i, y + j, c);
        }
}

static u16 xm[4096];   /* столбцы для gfx_blit8 и gfx_blit16 (обе рисует стол, по очереди). Номер < 4096: хватает 2 байт */
/* Картинка из 8-битных номеров цветов src (sw x sh; map: номер -> цвет палитры)
   в прямоугольник (x, y, w, h), растянутая или сжатая. На большом экране —
   сразу по настоящим точкам (окна программ /bin, развёрнутые на весь экран) */
void gfx_blit8(const u8 *src, int sw, int sh, const u16 *map, int x, int y, int w, int h)
{
    x += off_x; y += off_y;
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    int s = t == &screen ? sc : 256;
    u16 *buf = t == &screen ? back : t->p;
    int bw = t == &screen ? pw : t->w, bh = t == &screen ? ph : t->h;
    int x0 = x * s >> 8, y0 = y * s >> 8, x1 = (x + w) * s >> 8, y1 = (y + h) * s >> 8;
    int dw = x1 - x0, dh = y1 - y0;
    if (dw <= 0 || dh <= 0) return;
    int i0 = x0 < 0 ? 0 : x0, i1 = x1 > bw ? bw : x1, j0 = y0 < 0 ? 0 : y0, j1 = y1 > bh ? bh : y1;
    if (i1 - i0 > 4096) i1 = i0 + 4096;
    for (int i = i0; i < i1; i++) xm[i - i0] = (i - x0) * sw / dw;
    for (int j = j0; j < j1; j++) {
        const u8 *sr = src + (j - y0) * sh / dh * sw;
        u16 *dr = buf + j * bw;
        for (int i = i0; i < i1; i++) put(&dr[i], map[sr[xm[i - i0]]]);
    }
}

/* Картинка в цветах экрана src (sw x sh) в прямоугольник (x, y, w, h), растянутая или сжатая.
   На большом экране — сразу по настоящим точкам (видео во весь экран) */
void gfx_blit16(const u16 *src, int sw, int sh, int x, int y, int w, int h) { gfx_blit24(src, 0, sw, sh, x, y, w, h); }
void gfx_blit24(const u16 *src, const u8 *e, int sw, int sh, int x, int y, int w, int h)   /* e — слой младших битов или 0 */
{
    x += off_x; y += off_y;
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    int s = t == &screen ? sc : 256;
    u16 *buf = t == &screen ? back : t->p;
    int bw = t == &screen ? pw : t->w, bh = t == &screen ? ph : t->h;
    int x0 = x * s >> 8, y0 = y * s >> 8, x1 = (x + w) * s >> 8, y1 = (y + h) * s >> 8;
    int dw = x1 - x0, dh = y1 - y0;
    if (dw <= 0 || dh <= 0) return;
    int i0 = x0 < 0 ? 0 : x0, i1 = x1 > bw ? bw : x1, j0 = y0 < 0 ? 0 : y0, j1 = y1 > bh ? bh : y1;
    if (i1 - i0 > 4096) i1 = i0 + 4096;
    for (int i = i0; i < i1; i++) xm[i - i0] = (i - x0) * sw / dw;
    for (int j = j0; j < j1; j++) {
        const u16 *sr = src + (j - y0) * sh / dh * sw;
        u16 *dr = buf + j * bw;
        for (int i = i0; i < i1; i++) { const u16 *q = sr + xm[i - i0]; put(&dr[i], *q | (e ? (u32)e[q - src] << 16 : 0)); }
    }
}

/* Скопировать поверхность того же размера (например, готовый фон) */
void gfx_copy(struct surface *dst, struct surface *src)
{
    if (dst == &screen && sc != 256) {                       /* фон стола (логический) -> большой экран */
        static u16 xm[4096];   /* (4.3) номер столбца < 4096: хватает 2 байт (переменным 64-битного ядра тесно) */
        int xmax = pw < 4096 ? pw : 4096;
        for (int i = 0; i < xmax; i++) { int lx = i * 256 / sc; xm[i] = lx < src->w ? lx : src->w - 1; }
        for (int j = 0; j < ph; j++) {
            int ly = j * 256 / sc;
            if (ly >= src->h) ly = src->h - 1;
            const u16 *sr = src->p + ly * src->w;
            u16 *dr = back + j * pw;
            for (int i = 0; i < xmax; i++) put(&dr[i], sr[xm[i]] | (src->e ? (u32)src->e[sr - src->p + xm[i]] << 16 : 0));
        }
        return;
    }
    memcpy(dst->p, src->p, src->w * src->h * 2);
    if (dst->e) { if (src->e) memcpy(dst->e, src->e, src->w * src->h); else memset(dst->e, 0, src->w * src->h); }
}

/* ---------------- экран ---------------- */
/* Одна точка — сразу на экран (номер цвета -> настоящий цвет) */
static u32 at(int k) { return back[k] | (screen.e ? (u32)screen.e[k] << 16 : 0); }
static void put_screen(int k, u32 c)
{
    if (lfb) lfb[k] = c_scr(c);
    else VGA_MEM[k] = low_of(c);
}

/* ---------------- указатель мыши ---------------- */
static const char *cursor_shape[12] = {             /* (4.6) с хвостиком */
    "X.......", "XX......", "XoX.....", "XooX....", "XoooX...",
    "XooooX..", "XoooooX.", "XooooXXX", "XoXooX..", "XX.XooX.",
    "...XooX.", "....XX.."
};
static const char *busy_shape[12] = {        /* песочные часы: Runix занят */
    "XXXXXXX.", "XoooooX.", ".XoooX..", "..XoX...", "...X....",
    "..XoX...", ".XoooX..", "XoooooX.", "XXXXXXX.", "........",
    "........", "........"
};
static int cur_x = -1, cur_y, cur_shift, cur_xshift;
int gfx_busy;                               /* 1 — рисовать часики вместо стрелки */

/* Панель сверху: стол рисует кадр как обычно (панель внизу), а
   gfx_present показывает его "прокрученным" на gfx_shift строк:
   нижние строки (панель) — наверху экрана. Мышь (mouse_get)
   отвечает в координатах кадра, поэтому столу ничего не нужно знать. */
int gfx_shift, gfx_xshift, panel_vert;
/* (4.7) сдвиг — ровно настоящая ширина панели: PX(gfx_shift) при 150% на точку меньше, и у дальнего края оставалась полоска */
static int shift_y(void) { return gfx_shift ? ph - PX(gfx_h - gfx_shift) : 0; }
static int shift_x(void) { return gfx_xshift ? pw - PX(gfx_w - gfx_xshift) : 0; }
static int phys_row(int y) { return gfx_shift ? (y + shift_y()) % ph : y; }   /* строка кадра -> экрана (настоящие точки) */
static int phys_col(int x) { return gfx_xshift ? (x + shift_x()) % pw : x; } /* столбец (панель слева) */

/* (4.7) Край панели к столу — одна толщина со всех сторон, в настоящих точках (100 и 150% — 1, 200% — 2).
   Обычный gfx_rect шириной 1 при 150% давал то 1, то 2, то 3 точки: зависело от места */
void gfx_panel_edge(u16 c)
{
    if (gfx_style == ST_GNOME) return;
    int n = (sc + 64) >> 8, x = PX(gfx_w - (panel_vert ? PANEL_VW : 0)), y = PX(gfx_h - PANEL_H);
    int x0 = 0, y0 = 0, x1 = pw, y1 = ph;
    if (panel_vert) { x0 = gfx_xshift ? pw - n : x; x1 = x0 + n; }   /* слева кадр сдвинут: к столу обращён последний столбец */
    else { y0 = gfx_shift ? ph - n : y; y1 = y0 + n; }
    for (int j = y0; j < y1; j++) row_fill(back + j * pw + x0, x1 - x0, c);
}

/* Нарисовать указатель прямо на экране (x, y — в координатах кадра) */
static int cur_z = 1;                       /* указатель на большом экране — крупнее */
static void cursor_draw(int x, int y)
{
    y = phys_row(PX(y));
    x = phys_col(PX(x));
    int z = sc >= 448 ? 2 : 1;
    for (int j = 0; j < 12 * z; j++)
        for (int i = 0; i < 8 * z; i++) {
            char ch = (gfx_busy ? busy_shape : cursor_shape)[j / z][i / z];
            if (ch == '.' || x + i >= pw || y + j >= ph) continue;
            put_screen((y + j) * pw + x + i, ch == 'X' ? BLACK : WHITE);
        }
    cur_x = x; cur_y = y; cur_shift = shift_y(); cur_xshift = shift_x(); cur_z = z;
}

/* Стереть указатель: вернуть те точки из заднего буфера */
static void cursor_erase(void)
{
    if (cur_x < 0) return;
    int ps = cur_shift, pxs = cur_xshift;
    for (int j = 0; j < 12 * cur_z && cur_y + j < ph; j++) {
        int by = (cur_y + j - ps + ph) % ph;                  /* какая это строка кадра */
        for (int i = 0; i < 8 * cur_z && cur_x + i < pw; i++) {
            int bx = (cur_x + i - pxs + pw) % pw;
            put_screen((cur_y + j) * pw + cur_x + i, at(by * pw + bx));
        }
    }
    cur_x = -1;
}

/* (3.6) экранная лупа (F8): рядом с указателем — увеличенный в gfx_magnify раз кусок экрана */
int gfx_magnify;
static void magnify(int mx, int my)
{
    int z = gfx_magnify, cx = PX(mx), cy = PX(my), W = pw * 3 / 8, H = ph * 3 / 10;
    int lx = cx + 20, ly = cy + 20;
    if (lx + W + 2 > pw) lx = cx - 20 - W;
    if (ly + H + 2 > ph) ly = cy - 20 - H;
    if (lx < 2) lx = 2;
    if (ly < 2) ly = 2;
    for (int j = -2; j < H + 2; j++)
        for (int i = -2; i < W + 2; i++) {
            u32 c;
            if (i < 0 || j < 0 || i >= W || j >= H) c = (i < -1 || j < -1 || i > W || j > H) ? BLACK : YELLOW;
            else {
                int sx = cx - W / (2 * z) + i / z, sy = cy - H / (2 * z) + j / z;
                if (sx < 0) sx = 0;
                if (sy < 0) sy = 0;
                if (sx >= pw) sx = pw - 1;
                if (sy >= ph) sy = ph - 1;
                c = at(sy * pw + sx);
            }
            put_screen(phys_row(ly + j) * pw + phys_col(lx + i), c);
        }
}

void gfx_cursor(int x, int y)
{
    if (gfx_magnify) { gfx_present(x, y); return; }  /* с лупой — весь кадр заново */
    cursor_erase();
    cursor_draw(x, y);
}

/* Показать кадр без указателя (заставка, экран блокировки) */
void gfx_show(void)
{
    int n = pw * ph;
    if (lfb) for (int k = 0; k < n; k++) lfb[k] = c_scr(at(k));
    else for (int k = 0; k < n; k++) VGA_MEM[k] = low_of(back[k]);
    cur_x = -1;
}

/* Закрасить экран чёрным ("выключить"), не трогая задний буфер */
void gfx_blank(void)
{
    int n = pw * ph;
    if (lfb) for (int k = 0; k < n; k++) lfb[k] = 0;
    else memset(VGA_MEM, 0, n);
    cur_x = -1;
}

/* Показать кадр: задний буфер -> экран, сверху указатель */
void gfx_present(int mx, int my)
{
    if (!gfx_shift && !gfx_xshift) gfx_show();
    else {
        for (int y = 0; y < ph; y++) {
            int k = phys_row(y) * pw, b = y * pw;
            for (int x = 0; x < pw; x++) {
                int px = phys_col(x);
                if (lfb) lfb[k + px] = c_scr(at(b + x));
                else VGA_MEM[k + px] = low_of(back[b + x]);
            }
        }
        cur_x = -1;
    }
    if (gfx_magnify) magnify(mx, my);
    cursor_draw(mx, my);
}

/* (с 3.0) программная яркость 20..100%: экран темнее через палитру (скорость та же) */
void gfx_set_brightness(int pct)
{
    if (pct < 20) pct = 20;
    if (pct > 100) pct = 100;
    bright_pct = pct;
    dk[0] = pct * 256 / 100; dk[1] = gfx_warm ? dk[0] * 7 / 8 : dk[0]; dk[2] = gfx_warm ? dk[0] * 5 / 8 : dk[0];
    for (int i = 0; i < 2048; i++) palette[i] = dim(pal_true[i]);
    if (!lfb && vga_is_graphics()) for (int i = 0; i < 256; i++) {   /* (4.1) в текстовом режиме палитру не трогаем (экран становился чёрным) */
        u32 c = palette[i];
        outb(0x3C8, i); outb(0x3C9, (c >> 16 & 255) >> 2); outb(0x3C9, (c >> 8 & 255) >> 2); outb(0x3C9, (c & 255) >> 2);
    }
}

void gfx_set_warm(int on) { if (on != gfx_warm) { gfx_warm = on; gfx_set_brightness(bright_pct); } }

/* (с 3.1) надпись не шире maxw точек: не влезает — укоротить по буквам и поставить точку.
   center — по середине maxw. Работает и для Юникода (буквы не режутся пополам). */
void gfx_text_fit(int x, int y, const char *s, u16 c, int maxw, int center)
{
    s = T(s);
    int w = gfx_tw(s);
    if (w <= maxw) { gfx_text(x + (center ? (maxw - w) / 2 : 0), y, s, c); return; }
    static char b[256];
    int l = strlen(s); if (l > 250) l = 250;
    memcpy(b, s, l); b[l] = 0;
    while (l > 1) {
        do l--; while (l > 1 && ((u8)b[l] & 0xC0) == 0x80);      /* назад на целую букву UTF-8 */
        b[l] = '.'; b[l + 1] = 0;
        if (gfx_tw(b) <= maxw) break;
    }
    gfx_text(x, y, b, c);
}
