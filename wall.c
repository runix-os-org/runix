/* ============================================================
   wall.c — обои RuniDesk: те же картинки, что в Runix v0.8,
   только на C. Все собраны из кругов, эллипсов и линий.
   ============================================================ */
#include "runix.h"

const char *wall_names[WALL_COUNT] = {
    "None", "Flower", "Ball", "Atom", "Saturn", "Night", "Mountains", "Picture", "Dawn", "Sea", "Hills", "Dunes", "Lime", "Frutiger"
};

/* Обои из своей картинки: копия картинки лежит здесь, на экран растягивается
   по размеру стола (ближайшая точка — без сглаживания) */
static u16 pic[256 * 192];
static int pic_w, pic_h;

/* С верхней памятью (>= 96 МБ) — фото во весь экран: файл до 8 МБ читаем в 80..88 МБ,
   картинку под размер стола (2048 цветов, с подмешиванием) кладём в 88..94 МБ */
#define WALL_FILE ((u8 *)0x5000000)
#define WALL_PIX  ((u16 *)0x5800000)
#define WALL_PIX_MAX (0x600000 / 2)
static char big_path[FS_PATH_MAX], my_path[FS_PATH_MAX];   /* что лежит в WALL_PIX; картинка человека */
static int big_w, big_h, big_for_w, big_for_h;           /* размер картинки и для какого размера стола она готовилась */

/* (4.7) размер — в настоящих точках экрана: при масштабе 150% картинка не становится «кубиками» */
static int phys(void) { return vga_hires() && gfx_scale() != 256; }
static int wall_w(void) { return phys() ? WORK_W * gfx_scale() / 256 : WORK_W; }
int wall_full;                          /* (4.7) экран входа: панели нет, картинка до самого низа */
#define WALL_Y (wall_full ? gfx_h : TASKBAR_Y)
static int wall_h(void) { return phys() ? WALL_Y * gfx_scale() / 256 : WALL_Y; }
static void wall_px(int i, int r, int g, int b) { u32 c = gfx_c24(r, g, b); WALL_PIX[i] = c; if (screen.e) DEEP_AT(4)[i] = c >> 16; }
static int big_decode(void)
{
    int W = wall_w(), H = wall_h();
    big_w = 0;
    int n = fs_read_file(big_path, (char *)WALL_FILE, 0x800000);
    if (n < 4) return 0;
    const u8 *f = WALL_FILE;
    if (!picture_sniff(f, n)) return 0;
    u8 *rgb;
    int w, h;
    const char *e;
    if (!image_decode(f, n, &rgb, &w, &h, &e)) return 0;
    /* "cover": картинка закрывает весь стол, лишнее по краям обрезаем */
    int ow, oh;
    if (w * H > h * W) { oh = H; ow = w * H / h; } else { ow = W; oh = h * W / w; }
    if (ow < W) ow = W;
    if (oh < H) oh = H;
    if (ow * oh > WALL_PIX_MAX) return 0;
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) {
            int x0 = x * w / ow, x1 = (x + 1) * w / ow, y0 = y * h / oh, y1 = (y + 1) * h / oh;
            if (ow > w && oh > h) {                         /* (4.7) маленькая картинка: увеличить плавно */
                int fx = x * (w - 1) % (ow - 1) * 64 / (ow - 1), fy = y * (h - 1) % (oh - 1) * 64 / (oh - 1), c[3];
                const u8 *p = rgb + (y * (h - 1) / (oh - 1) * w + x * (w - 1) / (ow - 1)) * 3;
                int rt = fx ? 3 : 0, dn = fy ? w * 3 : 0;
                for (int k = 0; k < 3; k++)
                    c[k] = ((p[k] * (64 - fx) + p[k + rt] * fx) * (64 - fy) + (p[k + dn] * (64 - fx) + p[k + dn + rt] * fx) * fy) >> 12;
                wall_px(y * ow + x, c[0], c[1], c[2]);
                continue;
            }
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            int r = 0, g = 0, b = 0, cnt = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) { const u8 *p = rgb + (yy * w + xx) * 3; r += p[0]; g += p[1]; b += p[2]; cnt++; }
            wall_px(y * ow + x, r / cnt, g / cnt, b / cnt);
        }
    big_w = ow; big_h = oh; big_for_w = W; big_for_h = H;
    return 1;
}

int wall_set_picture(const char *path)
{
    if (himem_ok()) {
        ksprintf(big_path, "%s", path);
        if (big_decode()) { ksprintf(my_path, "%s", path); pic_w = 1; return 1; }
        big_w = my_path[0] = 0;
    }
    int w, h;
    if (!picture_copy(path, pic, 256 * 192, &w, &h)) return 0;
    pic_w = w; pic_h = h;
    return 1;
}

static void calm_wall(int n);
int wall_has_picture(void) { return pic_w > 0; }

/* (4.7) обои к теме Frutiger Aero: картинка из /sys. Нет её или мало памяти — холмы */
#define AERO_PIC "/sys/aero.web"
static void picture_wall(const char *path)
{
    if (!path && !pic_w) return;
    int W = WORK_W, H = WALL_Y;
    if (!path) path = my_path;
    if (path[0]) {
        int s = phys();
        W = wall_w(); H = wall_h();
        if (!big_w || strcmp(big_path, path) || big_for_w != W || big_for_h != H) {   /* другая картинка или размер стола — приготовить заново */
            ksprintf(big_path, "%s", path);
            if (!himem_ok() || !big_decode()) { big_w = 0; if (path != my_path) calm_wall(10); return; }
        }
        int ox = (big_w - W) / 2, oy = (big_h - H) / 2;
        if (ox < 0) ox = 0;
        if (oy < 0) oy = 0;
        for (int y = 0; y < H && y + oy < big_h; y++) {
            const u16 *srow = WALL_PIX + (y + oy) * big_w + ox;
            const u8 *e = DEEP_AT(4) + (y + oy) * big_w + ox;
            for (int x = 0; x < W && x + ox < big_w; x++) { u32 c = srow[x] | (screen.e ? (u32)e[x] << 16 : 0); if (s) gfx_blend_phys(x, y, c, 255); else gfx_pixel(x, y, c); }
        }
        return;
    }
    for (int y = 0; y < H; y++) {
        const u16 *srow = pic + (y * pic_h / H) * pic_w;
        for (int x = 0; x < W; x++) gfx_pixel(x, y, srow[x * pic_w / W]);
    }
}

/* sin(0..90 градусов) * 256 — для орбит атома */
static const u16 sin_q[91] = {
    0, 4, 9, 13, 18, 22, 27, 31, 36, 40, 44, 49, 53, 58, 62, 66, 71, 75, 79,
    83, 88, 92, 96, 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 139,
    143, 147, 150, 154, 158, 161, 165, 168, 171, 175, 178, 181, 184, 187,
    190, 193, 196, 199, 202, 204, 207, 210, 212, 215, 217, 219, 222, 224,
    226, 228, 230, 232, 234, 236, 237, 239, 241, 242, 243, 245, 246, 247,
    248, 249, 250, 251, 252, 253, 254, 254, 255, 255, 255, 256, 256, 256, 256
};

int isin(int deg)               /* sin * 256 для любого угла */
{
    deg %= 360;
    if (deg < 0) deg += 360;
    int sign = 1;
    if (deg >= 180) { deg -= 180; sign = -1; }
    if (deg > 90) deg = 180 - deg;
    return sign * sin_q[deg];
}
int icos(int deg) { return isin(deg + 90); }

static void flower(void)
{
    static const int petals[6][2] = { {24,0}, {12,21}, {-12,21}, {-24,0}, {-12,-21}, {12,-21} };
    gfx_rect(238, 96, 5, 92, GREEN);                /* стебель */
    gfx_ellipse(218, 150, 20, 7, LIGHTGREEN);       /* листья */
    gfx_ellipse(262, 128, 20, 7, LIGHTGREEN);
    for (int i = 0; i < 6; i++) gfx_disc(240 + petals[i][0], 80 + petals[i][1], 15, PINK);
    gfx_disc(240, 80, 13, YELLOW);
    gfx_disc(240, 80, 6, BROWN);
}

static void ball(void)
{
    gfx_ellipse(240, 152, 42, 6, DARKGRAY);         /* тень */
    static const u8 colors[4] = { LIGHTRED, YELLOW, LIGHTBLUE, WHITE };
    static const int widths[4] = { 50, 37, 24, 10 };
    for (int i = 0; i < 4; i++) gfx_ellipse(240, 96, widths[i], 50, colors[i]);
    gfx_disc(222, 72, 6, WHITE);                    /* блик */
}

/* Орбита: эллипс a x b, повёрнутый на угол tilt, с электроном */
static void orbit(int a, int b, int tilt, int electron)
{
    int c = icos(tilt), s = isin(tilt);
    for (int t = 0; t <= 360; t += 2) {
        int x = a * icos(t) / 256, y = b * isin(t) / 256;
        int rx = (x * c - y * s) / 256, ry = (x * s + y * c) / 256;
        gfx_rect(240 + rx, 96 + ry, 2, 2, LIGHTCYAN);
        if (t == electron) gfx_disc(240 + rx, 96 + ry, 4, YELLOW);
    }
}

static void atom(void)
{
    orbit(66, 20, 0, 30);
    orbit(66, 20, 60, 200);
    orbit(66, 20, 120, 110);
    gfx_disc(236, 92, 6, LIGHTRED);
    gfx_disc(244, 93, 6, LIGHTBLUE);
    gfx_disc(237, 100, 6, LIGHTBLUE);
    gfx_disc(244, 100, 6, LIGHTRED);
}

/* Половина кольца Сатурна: front = 0 — дальняя (верхняя), 1 — ближняя */
static void ring(int front)
{
    for (int dy = front ? 0 : -20; dy <= (front ? 20 : -1); dy++) {
        int outer = isqrt(80 * 80 * (400 - dy * dy) / 400);
        int inner = dy * dy <= 144 ? isqrt(52 * 52 * (144 - dy * dy) / 144) : -1;
        if (inner < 0) gfx_rect(240 - outer, 96 + dy, 2 * outer + 1, 1, LIGHTGRAY);
        else {
            gfx_rect(240 - outer, 96 + dy, outer - inner, 1, LIGHTGRAY);
            gfx_rect(240 + inner + 1, 96 + dy, outer - inner, 1, LIGHTGRAY);
        }
    }
}

static void saturn(void)
{
    ring(0);
    gfx_disc(240, 96, 36, COLOR_ORANGE);
    static const int bands[] = { -14, -13, -12, 2, 3, 4, 5, 16, 17 };
    for (int i = 0; i < 9; i++) {                   /* полосы на планете */
        int dx = isqrt(36 * 36 - bands[i] * bands[i]);
        gfx_rect(240 - dx, 96 + bands[i], 2 * dx + 1, 1, BROWN);
    }
    ring(1);
}

static void night(void)
{
    u32 seed = 4321;                                /* всегда те же звёзды */
    for (int i = 45; i > 0; i--) {
        seed = seed * 1103515245 + 12345;
        int x = (seed >> 16) % 320;
        seed = seed * 1103515245 + 12345;
        int y = (seed >> 16) % 170;
        if (SCREEN_W > 320) { x = x * 2 - 200 + (i % 2) * 37; y = y * 2 - 120; }   /* звёзды — по всему большому экрану */
        if (i % 4 == 0) {                           /* яркие — крестиком */
            gfx_rect(x - 1, y, 3, 1, YELLOW);
            gfx_rect(x, y - 1, 1, 3, YELLOW);
        } else gfx_pixel(x, y, WHITE);
    }
    gfx_disc(250, 60, 26, WHITE);                   /* месяц: круг... */
    gfx_disc(263, 52, 24, COLOR_BG);                /* ...минус круг цвета фона */
}

static void mountain(int px, int py, u8 c)
{
    for (int y = py; y < 172; y++) {
        int half = (y - py) * 3 / 2;
        gfx_rect(px - half, y, 2 * half + 1, 1, y - py < 12 ? WHITE : c);
    }
}

static void mountains(void)
{
    gfx_disc(262, 62, 22, YELLOW);
    mountain(180, 96, LIGHTGRAY);
    mountain(300, 92, LIGHTGRAY);
    mountain(240, 58, DARKGRAY);
    gfx_rect(0, 172, 320, 16, GREEN);
}

/* ============================================================
   Гладкие обои для большого экрана. Те же рисунки (в клетках 320x200),
   но каждая фигура рисуется сразу в настоящих точках экрана: точку на
   краю фигуры делим на 4x4 "подточки" и считаем, сколько из них внутри —
   столько и цвета (сглаживание). Поэтому края ровные при любом размере.
   ============================================================ */
typedef long long i64;
static u16 *cv;                       /* буфер настоящих точек */
static int cvw, cvh, cv_ks;           /* его размер; масштаб экрана (256 — 100%) */
static int cx0, cy0, cf;              /* клетка рисунка (x, y) -> точка cx0 + x * cf / 256 */

enum { S_ELL, S_RING, S_ORBIT, S_MOUNT, S_BAND, S_RECT, S_ELLF };
struct shp { int kind; u16 color; int a, b, c, d, e, f, g; };

/* (X, Y) — в клетках * 64. Внутри фигуры? */
static int inside(const struct shp *s, int X, int Y)
{
    switch (s->kind) {
    case S_ELL: {                                     /* эллипс: центр a,b; полуоси c,d */
        i64 dx = X - s->a * 64, dy = Y - s->b * 64, rx = s->c, ry = s->d;
        return dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry * 4096;
    }
    case S_RING: {                                    /* кольцо Сатурна: внешний c x d, внутренний e x f; g: 0 — верхняя половина, 1 — нижняя */
        i64 dx = X - s->a * 64, dy = Y - s->b * 64;
        if (s->g ? dy < 0 : dy >= 64) return 0;         /* дальняя половина — с запасом на клетку вниз: без шва посередине */
        i64 o = dx * dx * s->d * s->d + dy * dy * s->c * s->c, i = dx * dx * s->f * s->f + dy * dy * s->e * s->e;
        return o <= (i64)s->c * s->c * s->d * s->d * 4096 && i > (i64)s->e * s->e * s->f * s->f * 4096;
    }
    case S_ORBIT: {                                   /* орбита атома: эллипс c x d, повёрнут на e градусов, толщина 2 клетки */
        int dx = X - s->a * 64, dy = Y - s->b * 64, co = s->f, si = s->g;     /* f, g — cos и sin угла (готовы заранее) */
        i64 u = ((i64)dx * co + (i64)dy * si) >> 8, v = ((i64)-dx * si + (i64)dy * co) >> 8;
        i64 ro = s->c + 1, qo = s->d + 1, ri = s->c - 1, qi = s->d - 1;
        return u * u * qo * qo + v * v * ro * ro <= ro * ro * qo * qo * 4096 && u * u * qi * qi + v * v * ri * ri > ri * ri * qi * qi * 4096;
    }
    case S_MOUNT: {                                   /* гора: вершина a,b; склон 3/2; низ c; только верх d клеток (снег), 0 — вся */
        int dy = Y - s->b * 64, dx = X - s->a * 64;
        if (dy < 0 || Y >= s->c * 64 || (s->d && dy >= s->d * 64)) return 0;
        if (dx < 0) dx = -dx;
        return dx * 2 <= dy * 3;
    }
    case S_BAND: {                                    /* полоса b..b+1 внутри круга a(центр x), c(центр y), радиус d */
        if (Y < s->b * 64 || Y >= (s->b + 1) * 64) return 0;
        i64 dx = X - s->a * 64, dy = Y - s->c * 64;
        return dx * dx + dy * dy <= (i64)s->d * s->d * 4096;
    }
    case S_RECT: return X >= s->a * 64 && X < (s->a + s->c) * 64 && Y >= s->b * 64 && Y < (s->b + s->d) * 64;
    case S_ELLF: {                                    /* эллипс, всё в 1/64 клетки (плавное движение) */
        i64 dx = X - s->a, dy = Y - s->b, rx = s->c, ry = s->d;
        return dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry;
    }
    }
    return 0;
}

static void box(const struct shp *s, int *x0, int *y0, int *x1, int *y1)     /* края фигуры в клетках */
{
    switch (s->kind) {
    case S_ELL: case S_RING: case S_ORBIT: { int r = s->c > s->d ? s->c : s->d; r += 2; *x0 = s->a - r; *x1 = s->a + r; *y0 = s->b - r; *y1 = s->b + r; break; }
    case S_MOUNT: { int h = s->c - s->b; *x0 = s->a - h * 3 / 2 - 1; *x1 = s->a + h * 3 / 2 + 1; *y0 = s->b; *y1 = s->c; break; }
    case S_BAND: *x0 = s->a - s->d; *x1 = s->a + s->d; *y0 = s->b; *y1 = s->b + 1; break;
    case S_ELLF: *x0 = (s->a - s->c) / 64 - 1; *x1 = (s->a + s->c) / 64 + 1; *y0 = (s->b - s->d) / 64 - 1; *y1 = (s->b + s->d) / 64 + 1; break;
    default: *x0 = s->a; *y0 = s->b; *x1 = s->a + s->c; *y1 = s->b + s->d; break;
    }
}

static void paint(struct shp *s)
{
    if (s->kind == S_ORBIT) { s->f = icos(s->e); s->g = isin(s->e); }
    int x0, y0, x1, y1;
    box(s, &x0, &y0, &x1, &y1);
    int px0 = cx0 + x0 * cf / 256 - 1, px1 = cx0 + x1 * cf / 256 + 2, py0 = cy0 + y0 * cf / 256 - 1, py1 = cy0 + y1 * cf / 256 + 2;
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > cvw) px1 = cvw;
    if (py1 > cvh) py1 = cvh;
    for (int py = py0; py < py1; py++) {
        u16 col = s->color == COLOR_BG ? gfx_bg_color(py * 256 / cv_ks) : s->color;
        int Ya = (py - cy0) * 64 * 256 / cf, Yb = (py + 1 - cy0) * 64 * 256 / cf;
        for (int px = px0; px < px1; px++) {
            int Xa = (px - cx0) * 64 * 256 / cf, Xb = (px + 1 - cx0) * 64 * 256 / cf;
            if (cv[py * cvw + px] == col) continue;                        /* уже этого цвета (фон поверх фона) */
            int c4 = inside(s, Xa, Ya) + inside(s, Xb, Ya) + inside(s, Xa, Yb) + inside(s, Xb, Yb);
            if (c4 == 0) continue;                                         /* все углы снаружи — пусто */
            if (c4 == 4) { gfx_put(&cv[py * cvw + px], col); continue; }            /* все внутри — целиком */
            int n = 0;
            for (int sy = 0; sy < 4; sy++) {
                int Y = (((py - cy0) * 4 + sy) * 2 + 1) * 8 * 256 / cf;       /* подточка -> клетки * 64 */
                for (int sx = 0; sx < 4; sx++) n += inside(s, (((px - cx0) * 4 + sx) * 2 + 1) * 8 * 256 / cf, Y);
            }
            if (n) gfx_blend_px(&cv[py * cvw + px], col, n == 16 ? 255 : n * 16);
        }
    }
}

static void ell(int x, int y, int rx, int ry, u16 c) { struct shp s = { S_ELL, c, x, y, rx, ry, 0, 0, 0 }; paint(&s); }
static void ellf(int x, int y, int rx, int ry, u16 c) { struct shp s = { S_ELLF, c, x, y, rx, ry, 0, 0, 0 }; paint(&s); }   /* в 1/64 клетки */
static int live;                                      /* живые обои: то, что движется, рисуется поверх (wall_live) */
int wall_live_on(void) { return 0; }                     /* 3.1: живые обои убраны — всё стоит на месте */


static void smooth_wall(int n)
{
    switch (n) {
    case 1:                                                       /* цветок */
        { struct shp st = { S_RECT, GREEN, 238, 96, 5, 92, 0, 0, 0 }; paint(&st); }
        ell(218, 150, 20, 7, LIGHTGREEN); ell(262, 128, 20, 7, LIGHTGREEN);
        { static const int pt[6][2] = { {24,0}, {12,21}, {-12,21}, {-24,0}, {-12,-21}, {12,-21} };
          for (int i = 0; i < 6; i++) ell(240 + pt[i][0], 80 + pt[i][1], 15, 15, PINK); }
        ell(240, 80, 13, 13, YELLOW); ell(240, 80, 6, 6, BROWN);
        break;
    case 2:                                                       /* мяч */
        if (live) break;                                          /* прыгающий мяч — поверх (wall_live) */
        ell(240, 152, 42, 6, DARKGRAY);
        { static const u8 col[4] = { LIGHTRED, YELLOW, LIGHTBLUE, WHITE }; static const int wd[4] = { 50, 37, 24, 10 };
          for (int i = 0; i < 4; i++) ell(240, 96, wd[i], 50, col[i]); }
        ell(222, 72, 6, 6, WHITE);
        break;
    case 3: {                                                     /* атом */
        static const int el[3] = { 30, 200, 110 };
        for (int k = 0; k < 3; k++) {
            struct shp o = { S_ORBIT, LIGHTCYAN, 240, 96, 66, 20, k * 60, 0, 0 };
            paint(&o);
            if (live) continue;                                   /* электроны летают — поверх */
            int t = el[k], x = 66 * icos(t) / 256, y = 20 * isin(t) / 256, c = icos(k * 60), sn = isin(k * 60);
            ell(240 + (x * c - y * sn) / 256, 96 + (x * sn + y * c) / 256, 4, 4, YELLOW);
        }
        ell(236, 92, 6, 6, LIGHTRED); ell(244, 93, 6, 6, LIGHTBLUE); ell(237, 100, 6, 6, LIGHTBLUE); ell(244, 100, 6, 6, LIGHTRED);
        break;
    }
    case 4: {                                                     /* Сатурн */
        struct shp back = { S_RING, LIGHTGRAY, 240, 96, 80, 20, 52, 12, 0 }; paint(&back);
        ell(240, 96, 36, 36, COLOR_ORANGE);
        static const int bands[] = { -14, -13, -12, 2, 3, 4, 5, 16, 17 };
        for (int i = 0; i < 9; i++) { struct shp b = { S_BAND, BROWN, 240, 96 + bands[i], 96, 36, 0, 0, 0 }; paint(&b); }
        struct shp front = { S_RING, LIGHTGRAY, 240, 96, 80, 20, 52, 12, 1 }; paint(&front);
        break;
    }
    case 5: {                                                     /* ночь: звёзды и месяц */
        u32 seed = 4321;
        for (int i = 45; i > 0; i--) {
            seed = seed * 1103515245 + 12345; int x = (seed >> 16) % 320;
            seed = seed * 1103515245 + 12345; int y = (seed >> 16) % 170;
            if (WORK_W > 320) { x = x * 2 - 200 + (i % 2) * 37; y = y * 2 - 120; }
            if (i % 4 == 0) { if (!live) { ell(x, y, 2, 1, YELLOW); ell(x, y, 1, 2, YELLOW); } }   /* яркие — звёздочкой (живые — мерцают поверх) */
            else ell(x, y, 1, 1, WHITE);
        }
        ell(250, 60, 26, 26, WHITE);
        ell(263, 52, 24, 24, COLOR_BG);
        break;
    }
    case 6: {                                                     /* горы */
        ell(262, 62, 22, 22, YELLOW);
        static const int m[3][3] = { { 180, 96, LIGHTGRAY }, { 300, 92, LIGHTGRAY }, { 240, 58, DARKGRAY } };
        for (int i = 0; i < 3; i++) {
            struct shp a = { S_MOUNT, (u16)m[i][2], m[i][0], m[i][1], 172, 0, 0, 0, 0 }; paint(&a);
            struct shp sn = { S_MOUNT, WHITE, m[i][0], m[i][1], 172, 12, 0, 0, 0 }; paint(&sn);
        }
        break;
    }
    }
}

/* Нарисовать гладкие обои n в буфер текущей картинки (фон стола). 0 — не умеем (маленький экран) */
static int wall_smooth(int n);
static int ww_, hh_;                                  /* размер стола в настоящих точках */
static void canvas(int n)
{
    struct surface *cur = gfx_current();
    cv = cur->p;
    if (cur == &screen) { cvw = gfx_phys_w(); cvh = gfx_phys_h(); cv_ks = gfx_scale(); }
    else { cvw = cur->w; cvh = cur->h; cv_ks = 256; }
    int s = WORK_W * 256 / 320, s2 = TASKBAR_Y * 256 / 200;
    if (s2 < s) s = s2;
    cf = s * cv_ks / 256;                                   /* настоящих точек на клетку * 256 */
    int ww = WORK_W * cv_ks / 256, hh = TASKBAR_Y * cv_ks / 256, w = 320 * cf / 256, h = 200 * cf / 256;
    ww_ = ww; hh_ = hh;
    cx0 = (ww - w) / 2;
    cy0 = (hh - h) / 2 + (n == 6 ? 12 : 6) * cf / 256;
    if (n == 6) cy0 = hh - 16 * cf / 256 - 172 * cf / 256;  /* горы стоят на земле */
}
static int wall_smooth(int n)
{
    if (n < 1 || n > 6 || WORK_W <= 320) return 0;
    canvas(n);
    live = wall_live_on() && (n == 2 || n == 3 || n == 5 || n == 6);
    if (n == 6) {                                           /* земля во всю ширину */
        int gy = hh_ - 16 * cf / 256;
        for (int y = gy; y < hh_ && y < cvh; y++) for (int x = 0; x < ww_ && x < cvw; x++) gfx_put(&cv[y * cvw + x], GREEN);
    }
    smooth_wall(n);
    return 1;
}

/* ---------- живые обои: что движется — рисуем поверх готового фона каждый кадр ---------- */
int wall_is_live(int n) { return vga_hires() && WORK_W > 320 && wall_live_on() && (n == 2 || n == 3 || n == 5 || n == 6); }
static u32 hash(u32 v) { v ^= v >> 13; v *= 0x5bd1e995; v ^= v >> 15; return v; }
void wall_live(int n, u32 tk)
{
    if (!wall_is_live(n) || gfx_current() != &screen) return;
    canvas(n);
    if (n == 3) {                                           /* атом: электроны на орбитах */
        static const int el[3] = { 30, 200, 110 }, sp[3] = { 3, -2, 4 };
        for (int k = 0; k < 3; k++) {
            int a = el[k] + (int)(tk * sp[k] / 2 % 360), x = 66 * 64 * icos(a) / 256, y = 20 * 64 * isin(a) / 256, c = icos(k * 60), sn = isin(k * 60);
            ellf(240 * 64 + (x * c - y * sn) / 256, 96 * 64 + (x * sn + y * c) / 256, 4 * 64, 4 * 64, YELLOW);
        }
    } else if (n == 2) {                                    /* мяч прыгает */
        int ph = (int)(tk * 3 % 360), up = 40 * isin(ph < 180 ? ph : ph - 180) / 256;   /* высота 0..40 клеток */
        int sw = 42 * 64 - up * 64 * 42 / 100;                 /* тень меньше, когда мяч высоко */
        ellf(240 * 64, 152 * 64, sw, 6 * 64 - up * 64 * 3 / 100, DARKGRAY);
        static const u8 col[4] = { LIGHTRED, YELLOW, LIGHTBLUE, WHITE }; static const int wd[4] = { 50, 37, 24, 10 };
        int cy = (96 + 6 - up) * 64, sq = up < 4 ? (4 - up) * 64 * 2 : 0;   /* у земли чуть сплющен */
        for (int i = 0; i < 4; i++) ellf(240 * 64, cy + sq / 2, wd[i] * 64 + sq * wd[i] / 50, 50 * 64 - sq, col[i]);
        ellf(222 * 64, cy - 24 * 64, 6 * 64, 6 * 64, WHITE);
    } else if (n == 5) {                                    /* ночь: мерцающие звёзды и иногда падающая звезда */
        u32 seed = 4321;
        for (int i = 45; i > 0; i--) {
            seed = seed * 1103515245 + 12345; int x = (seed >> 16) % 320;
            seed = seed * 1103515245 + 12345; int y = (seed >> 16) % 170;
            if (WORK_W > 320) { x = x * 2 - 200 + (i % 2) * 37; y = y * 2 - 120; }
            if (i % 4) continue;
            int r = 64 + 40 + 50 * isin((int)(tk * 4 + i * 47) % 360) / 256;   /* 0.8..2.4 клетки */
            ellf(x * 64, y * 64, r * 2, r / 2, YELLOW); ellf(x * 64, y * 64, r / 2, r * 2, YELLOW);
            ellf(x * 64, y * 64, r / 2, r / 2, WHITE);
        }
        u32 cyc = tk / 900, ft = tk % 900;                  /* раз в 9 секунд — падающая звезда (1 секунда) */
        if (ft < 100) {
            int sx = (int)(hash(cyc) % 400) - 40, sy = (int)(hash(cyc + 7) % 60);
            for (int k = 0; k < 6; k++) {
                int f = (int)ft - k * 3;
                if (f < 0) break;
                ellf((sx + f * 2) * 64, (sy + f) * 64, (6 - k) * 20, (6 - k) * 20, k ? rgb_color(255, 255, 200 - k * 25) : WHITE);
            }
        }
    } else if (n == 6) {                                    /* горы: облака плывут, идёт снег */
        int dx0 = -cx0 * 256 / cf, dx1 = (ww_ - cx0) * 256 / cf, dy0 = -cy0 * 256 / cf, dy1 = (hh_ - cy0) * 256 / cf, span = dx1 - dx0 + 80;
        for (int k = 0; k < 3; k++) {
            int x = dx0 - 40 + (int)((tk * (k + 2) / 12 + (u32)(k * span / 3)) % span), y = 18 + k * 12;   /* разнесены по небу */
            ellf(x * 64, y * 64, 14 * 64, 5 * 64, WHITE); ellf((x - 9) * 64, (y + 2) * 64, 9 * 64, 4 * 64, WHITE); ellf((x + 10) * 64, (y + 2) * 64, 10 * 64, 4 * 64, WHITE);
        }
        int hgt = dy1 - dy0;
        for (int i = 0; i < 70; i++) {
            u32 h = hash(i * 2654435761u + 1);
            int sp = 3 + h % 5;
            int y = dy0 + (int)((h >> 8) % (u32)hgt * 64 + tk * sp * 64 / 25) % (hgt * 64) / 64;
            int x = dx0 + (int)(h >> 16) % (dx1 - dx0) + 3 * isin((int)(tk * 2 + i * 40) % 360) / 256;
            ellf(x * 64, y * 64, 60 + (h & 1) * 30, 60 + (h & 1) * 30, WHITE);
        }
    }
}

/* Рисунки рассчитаны на экран 320x200. На большом экране сдвигаем
   их так, чтобы они оказались справа и по центру по высоте. */
/* Обои нарисованы для экрана 320x200. На большом экране рисуем их
   в отдельную картинку 320x200 (с "прозрачным" фоном) и растягиваем
   на весь стол — пропорции сохраняются */
/* (4.4) спокойные обои во весь стол: небо переходом, внизу — силуэт (море, холмы, дюны). Без движения */
static void calm_wall(int n)
{
    int W = WORK_W, H = TASKBAR_Y;
    static const u8 sky[4][6] = { { 250, 214, 170,  120, 150, 200 },   /* рассвет: тёплый низ, голубой верх */
                                  { 200, 228, 240,   70, 130, 180 },   /* море */
                                  { 236, 240, 226,  140, 176, 200 },   /* холмы */
                                  { 250, 230, 200,  200, 170, 150 } };  /* дюны */
    static const u8 gnd[4][6] = { {  90,  96, 120,   60,  64,  90 },
                                  {  40, 100, 140,   20,  60, 100 },
                                  { 120, 160, 110,   80, 120,  80 },
                                  { 220, 180, 120,  190, 140,  90 } };
    int k = n - 8;
    const u8 *s = sky[k], *g = gnd[k];
    int hz = H * (k == 1 ? 60 : 66) / 100;                                       /* линия горизонта */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int edge = hz;
            if (k == 0) edge = hz + (isin((x * 180 / W + 30) % 360) * H / 30 >> 8);       /* дальние горы, пологие */
            else if (k == 2) edge = hz + (isin((x * 300 / W) % 360) * H / 22 >> 8) + (isin((x * 700 / W + 90) % 360) * H / 60 >> 8);
            else if (k == 3) edge = hz + (isin((x * 240 / W + 200) % 360) * H / 18 >> 8);
            int r, gg, b;
            if (y < edge) { int t = (edge - y) * 256 / (edge > 0 ? edge : 1);   /* небо: снизу s[0..2] -> вверху s[3..5] */
                r = s[0] + (s[3] - s[0]) * t / 256; gg = s[1] + (s[4] - s[1]) * t / 256; b = s[2] + (s[5] - s[2]) * t / 256;
                if (k == 0) { int dx = x - W * 7 / 10, dy = y - edge + H / 14; int d2 = dx * dx + dy * dy, R = H / 16;   /* солнце у горизонта */
                    if (d2 < R * R) { r = 255; gg = 236; b = 200; } else if (d2 < 9 * R * R) { int a = 256 - (isqrt(d2) - R) * 128 / R; if (a > 0) { r += (255 - r) * a / 512; gg += (230 - gg) * a / 512; b += (200 - b) * a / 512; } } }
            } else { int t = (y - edge) * 256 / (H - edge > 0 ? H - edge : 1);
                r = g[0] + (g[3] - g[0]) * t / 256; gg = g[1] + (g[4] - g[1]) * t / 256; b = g[2] + (g[5] - g[2]) * t / 256;
                if (k == 1 && ((y - edge) % 9 == 0) && ((x / 13 + y) % 7) < 3) { r += 18; gg += 18; b += 18; }   /* блики на воде */
            }
            gfx_pixel(x, y, gfx_c24(r, gg, b));
        }
    }
}
/* (4.6) «Лайм» — рисунок автора Runix. Не картинка, а кривые: x границы через каждые 100 точек по y (рисунок 2000 x 2000),
   между ними — плавно, края сглажены. Поэтому чётко на любом экране. Прижат к низу, лишнее срезается сверху */
static int lime_x(const short *g, int Y)              /* Y и ответ — в 1/16 точки рисунка */
{
    int k = Y / 1600, t = (Y % 1600) * 1024 / 1600;
    if (k < 0 || Y < 0) { k = 0; t = 0; }
    if (k > 19) { k = 19; t = 1024; }
    int b = g[k] * 16, c = g[k + 1] * 16, a = k ? g[k - 1] * 16 : 2 * b - c, d = k < 19 ? g[k + 2] * 16 : 2 * c - b;
    return b + ((((((3 * (b - c) + d - a) * t >> 10) + 2 * a - 5 * b + 4 * c - d) * t >> 10) + c - a) * t >> 11);
}
static int lime_a(int a) { return a < 0 ? 0 : a > 255 ? 255 : a; }
static void lime(void)
{
    static const short g[5][21] = {
        { -950, -900, -850, -800, -750, -700, -650, -600, -550, -500, -450, -380, -300, -215, -128, -42, 47, 136, 233, 329, 432 },     /* синий | голубой */
        { -700, -620, -540, -460, -380, -300, -240, -170, -32, 44, 121, 191, 259, 333, 413, 526, 665, 826, 1010, 1267, 1527 },         /* голубой | бирюзовый */
        { 130, 130, 140, 170, 231, 295, 357, 428, 512, 634, 791, 948, 1108, 1269, 1424, 1586, 1852, 2350, 2900, 3400, 3900 },          /* бирюзовый | зелёный */
        { -380, -330, -280, -230, -180, -128, -26, 24, 71, 117, 168, 230, 299, 383, 484, 595, 714, 838, 965, 1095, 1228 },             /* белые линии */
        { 19, 29, 42, 58, 80, 106, 138, 175, 223, 283, 355, 446, 560, 688, 818, 953, 1094, 1253, 1434, 1612, 1807 } };
    static const u8 st[9][4] = { { 58, 43, 125, 125 }, { 48, 58, 113, 141 }, { 31, 66, 149, 118 }, { 45, 88, 125, 99 }, { 22, 101, 126, 82 },   /* звёздочка: 9 мазков */
                                 { 41, 127, 122, 56 }, { 50, 138, 120, 34 }, { 76, 122, 97, 29 }, { 85, 143, 83, 43 } };
    static const u8 col[5][3] = { { 0, 165, 255 }, { 0, 246, 255 }, { 0, 255, 212 }, { 0, 255, 76 }, { 255, 255, 255 } };
    canvas(12);
    int D = ww_ > hh_ ? ww_ : hh_, ps = 32000 / D;             /* ps — точка экрана в 1/16 точки рисунка */
    if (ps < 1) ps = 1;
    for (int y = 0; y < hh_ && y < cvh; y++) {
        int Y = (D - hh_ + y) * 4000 / D * 8 + 8, gx[5], sl[5];
        for (int i = 0; i < 5; i++) {
            int s = (lime_x(g[i], Y + 80) - lime_x(g[i], Y - 80)) * 64 / 160;   /* наклон: по x на шаг по y, * 64 */
            if (s > 2000) s = 2000;
            gx[i] = lime_x(g[i], Y); sl[i] = isqrt(4096 + s * s);
        }
        for (int x = 0; x < ww_ && x < cvw; x++) {
            int X = (x + (D - ww_) / 2) * 4000 / D * 8 + 8, c[3] = { 0, 165, 255 };
            for (int i = 0; i < 14; i++) {
                int a;
                if (i < 5) {
                    int d = (X - gx[i]) * 64 / sl[i];          /* расстояние до кривой */
                    if (i > 2) d = 148 - (d < 0 ? -d : d);     /* линия шириной 18 точек */
                    a = lime_a(128 + d * 256 / ps);
                } else {                                       /* мазок: расстояние до отрезка */
                    const u8 *s = st[i - 5];
                    int px = X - (1570 + s[0]) * 16, py = Y - (1565 + s[1]) * 16, vx = s[2] - s[0], vy = s[3] - s[1];
                    if (px < -2600 || px > 2600 || py < -2600 || py > 2600) continue;
                    int k = (px * vx + py * vy) / 16 * 64 / (vx * vx + vy * vy);
                    k = k < 0 ? 0 : k > 64 ? 64 : k;
                    px -= vx * k / 4; py -= vy * k / 4;
                    a = lime_a(128 + (152 - isqrt(px * px + py * py)) * 256 / ps) * 168 / 255;
                }
                const u8 *n = col[i < 3 ? i + 1 : 4];
                if (a) for (int q = 0; q < 3; q++) c[q] += (n[q] - c[q]) * a / 255;
            }
            gfx_put(&cv[y * cvw + x], gfx_c24(c[0], c[1], c[2]));
        }
    }
}

void wall_draw(int n)
{
    if (n == 12) { lime(); return; }
    if (n == 13) { picture_wall(AERO_PIC); return; }
    if (n >= 8 && n <= 11) { calm_wall(n); return; }
    if (vga_hires() && wall_smooth(n)) return;          /* большой экран — гладкие */
    if (n >= 1 && n <= 6 && SCREEN_W > 320) {
        struct surface ws = { desk_scratch(), 320, 200 };
        struct surface *was = gfx_current();
        gfx_target(&ws);
        gfx_rect(0, 0, 320, 200, TRANSPARENT);
        gfx_offset(0, n == 6 ? 12 : 6);
        switch (n) { case 1: flower(); break; case 2: ball(); break; case 3: atom(); break;
                     case 4: saturn(); break; case 5: night(); break; case 6: mountains(); break; }
        gfx_offset(0, 0);
        gfx_target(was);
        int s = WORK_W * 256 / 320, s2 = TASKBAR_Y * 256 / 200;
        if (s2 < s) s = s2;
        int w = 320 * s / 256, h = 200 * s / 256;
        int x = (WORK_W - w) / 2, y = (TASKBAR_Y - h) / 2;
        if (n == 6) { y = TASKBAR_Y - h; gfx_rect(0, TASKBAR_Y - 16 * s / 256, SCREEN_W, 16 * s / 256, GREEN); }   /* горы — на земле */
        gfx_blit_scaled(&ws, x, y, w, h, TRANSPARENT);
        return;
    }
    int dx = WORK_W - 320 - (WORK_W - 320) / 6, dy = (TASKBAR_Y - 188) / 2;
    if (n == 6) {                                    /* горы стоят на земле во всю ширину */
        dy = TASKBAR_Y - 188;
        gfx_rect(0, TASKBAR_Y - 16, SCREEN_W, 16, GREEN);
    }
    gfx_offset(dx, dy);
    switch (n) {
    case 1: flower(); break;
    case 2: ball(); break;
    case 3: atom(); break;
    case 4: saturn(); break;
    case 5: night(); break;
    case 6: mountains(); break;
    case 7: gfx_offset(0, 0); picture_wall(0); break;
    }
    gfx_offset(0, 0);
}
