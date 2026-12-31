/* ============================================================
   svg.c — картинки SVG (значки, логотипы на сайтах).

   SVG — это текст: <svg> с фигурами внутри (path, rect, circle,
   ellipse, line, polyline, polygon), группы <g> с transform.
   Фигуру переводим в многоугольник (дуги и кривые режем на отрезки),
   переводим в точки картинки и закрашиваем со сглаживанием —
   так же, как буквы шрифтов (ttf.c). Обводка (stroke) — это тоже
   закраска: вокруг каждого отрезка — прямоугольник нужной толщины.
   Считаем в целых числах: координаты SVG — в 1/256, точки картинки — в 1/64.
   Не умеем: градиенты (берём серый), <use>, CSS-классы, текст.
   Результат — RGB в IMG_RGB (как у PNG и JPEG), фон белый.
   ============================================================ */
#include "runix.h"

#ifndef SVG_RGB
#define SVG_RGB   ((u8 *)0xC00000)          /* как IMG_RGB в image.c */
#define SVG_WORK  ((u8 *)0x1400000)         /* как IMG_WORK */
#endif
#define SE_MAX    60000
#define SP_MAX    20000

struct sedge { int x0, y0, x1, y1; };
static struct sedge *se;                    /* отрезки текущей фигуры (в 1/64 точки) */
static int nse;
static int *spx, *spy;                      /* точки контура для обводки */
static u8 *spbrk;                           /* 1 — с этой точки начинается новый контур */
static int nsp;
static int W, H;                            /* размер картинки */

/* ---------- числа ---------- */
static int sv_space(char c) { return c == ' ' || c == ',' || c == '\n' || c == '\r' || c == '\t'; }
/* число -> в 1/256; 0 — нет числа */
static int sv_num(const char **pp, const char *end, int *out)
{
    const char *p = *pp;
    while (p < end && sv_space(*p)) p++;
    int neg = 0, got = 0;
    if (p < end && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; }
    int v = 0;
    while (p < end && *p >= '0' && *p <= '9') { if (v < 1000000) v = v * 10 + (*p - '0'); p++; got = 1; }
    v *= 256;
    if (p < end && *p == '.') {
        p++;
        int div = 1, frac = 0;
        while (p < end && *p >= '0' && *p <= '9') { if (div < 100000) { frac = frac * 10 + (*p - '0'); div *= 10; } p++; got = 1; }
        v += frac * 256 / div;
    }
    if (!got) return 0;
    if (p < end && (*p == 'e' || *p == 'E') && p + 1 < end && ((p[1] >= '0' && p[1] <= '9') || p[1] == '-' || p[1] == '+')) {
        p++;
        int eneg = 0, e = 0;
        if (*p == '-' || *p == '+') { eneg = *p == '-'; p++; }
        while (p < end && *p >= '0' && *p <= '9') { e = e * 10 + *p - '0'; p++; }
        for (int i = 0; i < e && i < 9; i++) { if (eneg) v /= 10; else if (v < 0x0CCCCCCC) v *= 10; }
    }
    *out = neg ? -v : v;
    *pp = p;
    return 1;
}

/* ---------- матрица 2x3: a b c d — в 1/65536, e f — в 1/256 ---------- */
struct mat { int a, b, c, d, e, f; };
static long long mul16(long long x, long long y) { return (x * y) >> 16; }
static struct mat m_mul(const struct mat *p, const struct mat *q)   /* сначала q, потом p */
{
    struct mat r;
    r.a = (int)(mul16(p->a, q->a) + mul16(p->c, q->b));
    r.b = (int)(mul16(p->b, q->a) + mul16(p->d, q->b));
    r.c = (int)(mul16(p->a, q->c) + mul16(p->c, q->d));
    r.d = (int)(mul16(p->b, q->c) + mul16(p->d, q->d));
    r.e = (int)(mul16(p->a, q->e) + mul16(p->c, q->f) + p->e);
    r.f = (int)(mul16(p->b, q->e) + mul16(p->d, q->f) + p->f);
    return r;
}
static struct mat cur;                      /* текущая матрица: SVG -> точки картинки (в 1/256) */
static void dev(int x, int y, int *X, int *Y)  /* точка SVG (1/256) -> точка картинки (1/64) */
{
    *X = (int)((mul16(cur.a, x) + mul16(cur.c, y) + cur.e) >> 2);
    *Y = (int)((mul16(cur.b, x) + mul16(cur.d, y) + cur.f) >> 2);
}

static void parse_transform(const char *s, const char *end, struct mat *m)
{
    while (s < end) {
        while (s < end && (sv_space(*s))) s++;
        const char *nm = s;
        while (s < end && *s != '(') s++;
        int nl = s - nm;
        if (s >= end) return;
        s++;
        int v[6], n = 0;
        while (n < 6 && sv_num(&s, end, &v[n])) n++;
        while (s < end && *s != ')') s++;
        if (s < end) s++;
        struct mat t = { 65536, 0, 0, 65536, 0, 0 };
        if (nl >= 6 && !memcmp(nm, "matrix", 6) && n == 6) { t.a = v[0] * 256; t.b = v[1] * 256; t.c = v[2] * 256; t.d = v[3] * 256; t.e = v[4]; t.f = v[5]; }
        else if (nl >= 9 && !memcmp(nm, "translate", 9)) { t.e = v[0]; t.f = n > 1 ? v[1] : 0; }
        else if (nl >= 5 && !memcmp(nm, "scale", 5)) { t.a = v[0] * 256; t.d = (n > 1 ? v[1] : v[0]) * 256; }
        else if (nl >= 6 && !memcmp(nm, "rotate", 6)) {
            int deg = v[0] / 256, c = icos(deg) * 256, sn = isin(deg) * 256;
            t.a = c; t.b = sn; t.c = -sn; t.d = c;
            if (n == 3) {                           /* rotate(a, cx, cy) */
                struct mat t1 = { 65536, 0, 0, 65536, v[1], v[2] }, t2 = { 65536, 0, 0, 65536, -v[1], -v[2] };
                struct mat r = m_mul(&t, &t2);
                t = m_mul(&t1, &r);
            }
        }
        *m = m_mul(m, &t);
    }
}

/* ---------- контуры ---------- */
static int pen_x, pen_y, pen_ok, start_x, start_y;   /* в 1/64 точки картинки */
static void sv_move(int x, int y)
{
    int X, Y;
    dev(x, y, &X, &Y);
    if (pen_ok && (pen_x != start_x || pen_y != start_y) && nse < SE_MAX) { se[nse].x0 = pen_x; se[nse].y0 = pen_y; se[nse].x1 = start_x; se[nse].y1 = start_y; nse++; }   /* замкнуть прошлый */
    pen_x = start_x = X; pen_y = start_y = Y; pen_ok = 1;
    if (nsp < SP_MAX) { spx[nsp] = X; spy[nsp] = Y; spbrk[nsp] = 1; nsp++; }
}
static void sv_line(int x, int y)
{
    int X, Y;
    dev(x, y, &X, &Y);
    if (!pen_ok) { sv_move(x, y); return; }
    if (nse < SE_MAX && Y != pen_y) { se[nse].x0 = pen_x; se[nse].y0 = pen_y; se[nse].x1 = X; se[nse].y1 = Y; nse++; }
    pen_x = X; pen_y = Y;
    if (nsp < SP_MAX) { spx[nsp] = X; spy[nsp] = Y; spbrk[nsp] = 0; nsp++; }
}
static void sv_close(void)
{
    if (!pen_ok) return;
    if (nse < SE_MAX && start_y != pen_y) { se[nse].x0 = pen_x; se[nse].y0 = pen_y; se[nse].x1 = start_x; se[nse].y1 = start_y; nse++; }
    if (nsp < SP_MAX) { spx[nsp] = start_x; spy[nsp] = start_y; spbrk[nsp] = 0; nsp++; }
    pen_x = start_x; pen_y = start_y;
}
static void sv_finish(void)                 /* для заливки каждый контур замкнут */
{
    if (pen_ok && (pen_x != start_x || pen_y != start_y) && nse < SE_MAX) { se[nse].x0 = pen_x; se[nse].y0 = pen_y; se[nse].x1 = start_x; se[nse].y1 = start_y; nse++; }
    pen_ok = 0;
}

/* кривые: точки в 1/256 координат SVG */
static void sv_cubic(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3)
{
    const int n = 12;
    for (int k = 1; k <= n; k++) {
        long long t = k * 256 / n, u = 256 - t;
        long long a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        sv_line((int)((a * x0 + b * x1 + c * x2 + d * x3) >> 24), (int)((a * y0 + b * y1 + c * y2 + d * y3) >> 24));
    }
}
static void sv_quad(int x0, int y0, int x1, int y1, int x2, int y2)
{
    const int n = 10;
    for (int k = 1; k <= n; k++) {
        long long t = k * 256 / n, u = 256 - t;
        sv_line((int)((u * u * x0 + 2 * u * t * x1 + t * t * x2) >> 16), (int)((u * u * y0 + 2 * u * t * y1 + t * t * y2) >> 16));
    }
}

/* угол (градусы 0..359) направления (x, y) */
static int iatan2(int y, int x)
{
    if (!x && !y) return 0;
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    int mn = ax < ay ? ax : ay, mx = ax < ay ? ay : ax;
    while (mx > 0x7FFFFF) { mx >>= 1; mn >>= 1; }
    int r = mx ? mn * 256 / mx : 0;                         /* 0..256 */
    int deg = (45 * r + r * (256 - r) / 256 * (1402 + 380 * r / 256) / 100 / 256 * 256 / 256) / 256;
    if (ay > ax) deg = 90 - deg;
    if (x < 0) deg = 180 - deg;
    if (y < 0) deg = 360 - deg;
    return deg % 360;
}

/* дуга эллипса (команда A): из (x1,y1) в (x2,y2), всё в 1/256 */
static void sv_arc(int x1, int y1, int rx, int ry, int phi, int fa, int fs, int x2, int y2)
{
    if (rx < 0) rx = -rx;
    if (ry < 0) ry = -ry;
    if (!rx || !ry || (x1 == x2 && y1 == y2)) { sv_line(x2, y2); return; }
    /* считаем в 1/16 (чтобы квадраты влезали в 32 бита) */
    int X1 = x1 / 16, Y1 = y1 / 16, X2 = x2 / 16, Y2 = y2 / 16, RX = rx / 16, RY = ry / 16;
    if (RX < 1) RX = 1;
    if (RY < 1) RY = 1;
    int c = icos(phi), s = isin(phi);
    int dx = (X1 - X2) / 2, dy = (Y1 - Y2) / 2;
    int x1p = (c * dx + s * dy) / 256, y1p = (-s * dx + c * dy) / 256;
    int ux = x1p * 256 / RX, uy = y1p * 256 / RY;               /* x1'/rx, y1'/ry в 1/256 */
    int lam = ux * ux + uy * uy;                                 /* 65536 = 1 */
    if (lam > 65536) {
        int k = isqrt(lam);                                      /* в 1/256 */
        RX = RX * k / 256 + 1; RY = RY * k / 256 + 1;
        ux = x1p * 256 / RX; uy = y1p * 256 / RY;
        lam = ux * ux + uy * uy;
    }
    int coef = 0;
    if (lam > 0 && lam < 65536) coef = isqrt((65536 - lam) * 256 / lam * 256);   /* в 1/256 */
    if (fa == fs) coef = -coef;
    int cxp = coef * (RX * y1p / RY) / 256, cyp = -coef * (RY * x1p / RX) / 256;
    int cx = (c * cxp - s * cyp) / 256 + (X1 + X2) / 2, cy = (s * cxp + c * cyp) / 256 + (Y1 + Y2) / 2;
    int t1 = iatan2((y1p - cyp) * 256 / RY, (x1p - cxp) * 256 / RX);
    int t2 = iatan2((-y1p - cyp) * 256 / RY, (-x1p - cxp) * 256 / RX);
    int dt = t2 - t1;
    if (fs && dt < 0) dt += 360;
    if (!fs && dt > 0) dt -= 360;
    int n = (dt < 0 ? -dt : dt) / 10 + 2;
    for (int k = 1; k < n; k++) {
        int t = t1 + dt * k / n;
        int px = RX * icos(t) / 256, py = RY * isin(t) / 256;
        sv_line(((c * px - s * py) / 256 + cx) * 16, ((s * px + c * py) / 256 + cy) * 16);
    }
    sv_line(x2, y2);
}

/* path d="M 10 10 L ..." */
static void sv_path(const char *p, const char *end)
{
    int x = 0, y = 0, sx = 0, sy = 0, cx = 0, cy = 0;          /* текущая точка, начало контура, прошлая опорная */
    char cmd = 0, prev = 0;
    while (p < end) {
        while (p < end && sv_space(*p)) p++;
        if (p >= end) break;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) { cmd = *p++; if (cmd == 'Z' || cmd == 'z') { sv_close(); x = sx; y = sy; prev = cmd; continue; } }
        else if (!cmd) break;
        int rel = cmd >= 'a', v[7];
        char C = cmd & ~32;
        int need = C == 'M' || C == 'L' || C == 'T' ? 2 : C == 'H' || C == 'V' ? 1 : C == 'C' ? 6 : C == 'S' || C == 'Q' ? 4 : C == 'A' ? 7 : 0;
        if (!need) { p++; continue; }
        int ok = 1;
        for (int i = 0; i < need; i++) {
            if (C == 'A' && (i == 3 || i == 4)) {               /* флаги дуги: одна цифра, могут идти без пробела */
                while (p < end && sv_space(*p)) p++;
                if (p < end && (*p == '0' || *p == '1')) { v[i] = (*p - '0') * 256; p++; } else { ok = 0; break; }
                continue;
            }
            if (!sv_num(&p, end, &v[i])) { ok = 0; break; }
        }
        if (!ok) break;
        int ox = rel ? x : 0, oy = rel ? y : 0;
        switch (C) {
        case 'M': x = v[0] + ox; y = v[1] + oy; sv_move(x, y); sx = x; sy = y; cmd = rel ? 'l' : 'L'; break;
        case 'L': x = v[0] + ox; y = v[1] + oy; sv_line(x, y); break;
        case 'H': x = v[0] + ox; sv_line(x, y); break;
        case 'V': y = v[0] + oy; sv_line(x, y); break;
        case 'C': sv_cubic(x, y, v[0] + ox, v[1] + oy, v[2] + ox, v[3] + oy, v[4] + ox, v[5] + oy); cx = v[2] + ox; cy = v[3] + oy; x = v[4] + ox; y = v[5] + oy; break;
        case 'S': {
            int c1x = x, c1y = y;
            if ((prev & ~32) == 'C' || (prev & ~32) == 'S') { c1x = 2 * x - cx; c1y = 2 * y - cy; }
            sv_cubic(x, y, c1x, c1y, v[0] + ox, v[1] + oy, v[2] + ox, v[3] + oy);
            cx = v[0] + ox; cy = v[1] + oy; x = v[2] + ox; y = v[3] + oy; break; }
        case 'Q': sv_quad(x, y, v[0] + ox, v[1] + oy, v[2] + ox, v[3] + oy); cx = v[0] + ox; cy = v[1] + oy; x = v[2] + ox; y = v[3] + oy; break;
        case 'T': {
            int c1x = x, c1y = y;
            if ((prev & ~32) == 'Q' || (prev & ~32) == 'T') { c1x = 2 * x - cx; c1y = 2 * y - cy; }
            sv_quad(x, y, c1x, c1y, v[0] + ox, v[1] + oy);
            cx = c1x; cy = c1y; x = v[0] + ox; y = v[1] + oy; break; }
        case 'A': sv_arc(x, y, v[0], v[1], v[2] / 256, v[3] != 0, v[4] != 0, v[5] + ox, v[6] + oy); x = v[5] + ox; y = v[6] + oy; break;
        }
        prev = C;
    }
}

/* ---------- закраска ---------- */
static void fill_edges(int r, int g, int b, int alpha, int evenodd)
{
    if (!nse || alpha <= 0) return;
    int mny = 1 << 30, mxy = -(1 << 30);
    for (int i = 0; i < nse; i++) {
        int a = se[i].y0 < se[i].y1 ? se[i].y0 : se[i].y1, z = se[i].y0 < se[i].y1 ? se[i].y1 : se[i].y0;
        if (a < mny) mny = a;
        if (z > mxy) mxy = z;
    }
    int j0 = mny >> 6, j1 = (mxy + 63) >> 6;
    if (j0 < 0) j0 = 0;
    if (j1 > H) j1 = H;
    static int row[1024], xs[512], ds[512];
    for (int j = j0; j < j1; j++) {
        int minx = W, maxx = -1;
        for (int sub = 0; sub < 4; sub++) {
            int ys = j * 64 + 8 + sub * 16, n = 0;
            for (int q = 0; q < nse && n < 512; q++) {
                int y0 = se[q].y0, y1 = se[q].y1;
                int lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;
                if (ys < lo || ys >= hi) continue;
                int x = se[q].x0 + (ys - y0) * (se[q].x1 - se[q].x0) / (y1 - y0);
                int d = y1 > y0 ? 1 : -1, k = n++;
                while (k > 0 && xs[k - 1] > x) { xs[k] = xs[k - 1]; ds[k] = ds[k - 1]; k--; }
                xs[k] = x; ds[k] = d;
            }
            if (sub == 0) for (int i = 0; i < W; i++) row[i] = 0;
            int wind = 0;
            for (int q = 0; q < n; q++) {
                int was = wind;
                wind += ds[q];
                int inside = evenodd ? (q & 1) : was != 0;
                if (!inside || q == 0) continue;
                int xa = xs[q - 1], xb = xs[q];
                if (xa < 0) xa = 0;
                if (xb > W * 64) xb = W * 64;
                if (xb <= xa) continue;
                int p0 = xa >> 6, p1 = (xb - 1) >> 6;
                if (p0 < minx) minx = p0;
                if (p1 > maxx) maxx = p1;
                if (p0 == p1) row[p0] += xb - xa;
                else {
                    row[p0] += 64 - (xa & 63);
                    for (int pp = p0 + 1; pp < p1; pp++) row[pp] += 64;
                    row[p1] += ((xb - 1) & 63) + 1;
                }
            }
        }
        for (int i = minx; i <= maxx; i++) {
            int a = row[i] >= 256 ? 256 : row[i];
            a = a * alpha / 256;
            if (!a) continue;
            u8 *px = SVG_RGB + (j * W + i) * 3;
            px[0] = (r * a + px[0] * (256 - a)) >> 8;
            px[1] = (g * a + px[1] * (256 - a)) >> 8;
            px[2] = (b * a + px[2] * (256 - a)) >> 8;
        }
    }
}

/* обводка: вдоль каждого отрезка — прямоугольник, в каждой точке — восьмиугольник ("круглые" стыки) */
static void add_poly(const int *x, const int *y, int n)
{
    long long area = 0;
    for (int i = 0; i < n; i++) { int k = (i + 1) % n; area += (long long)x[i] * y[k] - (long long)x[k] * y[i]; }
    for (int i = 0; i < n && nse < SE_MAX; i++) {
        int a = area >= 0 ? i : n - 1 - i, b = area >= 0 ? (i + 1) % n : (n - 1 - i + n - 1) % n;   /* все — в одну сторону: при наложении не вычитаются */
        if (y[a] == y[b]) continue;
        se[nse].x0 = x[a]; se[nse].y0 = y[a]; se[nse].x1 = x[b]; se[nse].y1 = y[b]; nse++;
    }
}
static void stroke_path(int hw)                             /* hw — половина толщины, в 1/64 */
{
    nse = 0;
    if (hw < 16) hw = 16;
    for (int i = 0; i < nsp; i++) {
        if (i + 1 < nsp && !spbrk[i + 1]) {
            int dx = spx[i + 1] - spx[i], dy = spy[i + 1] - spy[i];
            int len = isqrt(dx / 4 * (dx / 4) + dy / 4 * (dy / 4)) * 4;
            if (len > 0) {
                int nx = -dy * hw / len, ny = dx * hw / len;
                int qx[4] = { spx[i] + nx, spx[i + 1] + nx, spx[i + 1] - nx, spx[i] - nx };
                int qy[4] = { spy[i] + ny, spy[i + 1] + ny, spy[i + 1] - ny, spy[i] - ny };
                add_poly(qx, qy, 4);
            }
        }
        if (hw >= 48) {                                     /* толстая линия — скруглить стык */
            int ox[8], oy[8];
            for (int k = 0; k < 8; k++) { ox[k] = spx[i] + hw * icos(k * 45) / 256; oy[k] = spy[i] + hw * isin(k * 45) / 256; }
            add_poly(ox, oy, 8);
        }
    }
}

/* ---------- цвета и атрибуты ---------- */
struct sv_style { int fill, stroke, sw, op, fop, sop, evenodd; };   /* цвет 0xRRGGBB, -1 нет, -2 серый (градиент); sw в 1/256 */
static int hx(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static int sv_color(const char *v, int l)
{
    while (l && *v == ' ') { v++; l--; }
    while (l && v[l - 1] == ' ') l--;
    if (!l) return -3;
    if (l >= 4 && !memcmp(v, "none", 4)) return -1;
    if (l >= 4 && !memcmp(v, "url(", 4)) return -2;
    if (l >= 12 && (!memcmp(v, "currentColor", 12) || !memcmp(v, "currentcolor", 12))) return 0x202020;
    if (v[0] == '#') {
        if (l == 4) return hx(v[1]) * 17 << 16 | hx(v[2]) * 17 << 8 | hx(v[3]) * 17;
        if (l >= 7) return hx(v[1]) << 20 | hx(v[2]) << 16 | hx(v[3]) << 12 | hx(v[4]) << 8 | hx(v[5]) << 4 | hx(v[6]);
        return -3;
    }
    if (l > 4 && !memcmp(v, "rgb", 3)) {
        const char *p = v, *e = v + l;
        while (p < e && *p != '(') p++;
        p++;
        int c[3] = { 0, 0, 0 };
        for (int i = 0; i < 3; i++) { int x; if (sv_num(&p, e, &x)) c[i] = x / 256; if (p < e && *p == '%') { c[i] = c[i] * 255 / 100; p++; } }
        return (c[0] & 255) << 16 | (c[1] & 255) << 8 | (c[2] & 255);
    }
    static const struct { const char *n; int c; } names[] = { {"black",0},{"white",0xffffff},{"red",0xff0000},{"green",0x008000},
        {"blue",0x0000ff},{"yellow",0xffff00},{"gray",0x808080},{"grey",0x808080},{"orange",0xffa500},{"purple",0x800080},
        {"silver",0xc0c0c0},{"navy",0x000080},{"teal",0x008080},{"lime",0x00ff00},{"maroon",0x800000},{"transparent",-1},{0,0} };
    for (int i = 0; names[i].n; i++) if ((int)strlen(names[i].n) == l && !memcmp(v, names[i].n, l)) return names[i].c;
    return -3;
}

/* атрибут name="..." внутри тега t..te */
static int sv_attr(const char *t, const char *te, const char *name, const char **v, int *vl)
{
    int nl = strlen(name);
    for (const char *p = t; p + nl < te; p++) {
        if (p > t && !sv_space(p[-1])) continue;
        if (memcmp(p, name, nl) || p[nl] != '=') continue;
        const char *q = p + nl + 1;
        char qc = q < te && (*q == '"' || *q == '\'') ? *q++ : ' ';
        const char *e = q;
        while (e < te && *e != qc && *e != '>') e++;
        *v = q; *vl = e - q;
        return 1;
    }
    return 0;
}
static void apply_prop(struct sv_style *st, const char *n, int nl, const char *v, int vl)
{
    int x;
    const char *p = v;
    if (nl == 4 && !memcmp(n, "fill", 4)) { int c = sv_color(v, vl); if (c != -3) st->fill = c; }
    else if (nl == 6 && !memcmp(n, "stroke", 6)) { int c = sv_color(v, vl); if (c != -3) st->stroke = c; }
    else if (nl == 12 && !memcmp(n, "stroke-width", 12)) { if (sv_num(&p, v + vl, &x)) st->sw = x; }
    else if (nl == 7 && !memcmp(n, "opacity", 7)) { if (sv_num(&p, v + vl, &x)) st->op = st->op * x / 256; }
    else if (nl == 12 && !memcmp(n, "fill-opacity", 12)) { if (sv_num(&p, v + vl, &x)) st->fop = x; }
    else if (nl == 14 && !memcmp(n, "stroke-opacity", 14)) { if (sv_num(&p, v + vl, &x)) st->sop = x; }
    else if (nl == 9 && !memcmp(n, "fill-rule", 9)) st->evenodd = vl >= 7 && !memcmp(v, "evenodd", 7);
    else if (nl == 7 && !memcmp(n, "display", 7) && vl >= 4 && !memcmp(v, "none", 4)) st->op = 0;
}
static void read_style(struct sv_style *st, const char *t, const char *te)
{
    static const char *props[] = { "fill", "stroke", "stroke-width", "opacity", "fill-opacity", "stroke-opacity", "fill-rule", "display", 0 };
    const char *v;
    int vl;
    for (int i = 0; props[i]; i++) if (sv_attr(t, te, props[i], &v, &vl)) apply_prop(st, props[i], strlen(props[i]), v, vl);
    if (sv_attr(t, te, "style", &v, &vl)) {                 /* style="fill:#f00; stroke:none" */
        const char *p = v, *e = v + vl;
        while (p < e) {
            while (p < e && (*p == ' ' || *p == ';')) p++;
            const char *n = p;
            while (p < e && *p != ':') p++;
            int nl = p - n;
            while (nl && n[nl - 1] == ' ') nl--;
            if (p >= e) break;
            p++;
            const char *vs = p;
            while (p < e && *p != ';') p++;
            apply_prop(st, n, nl, vs, p - vs);
        }
    }
}

static void draw_shape(const struct sv_style *st)
{
    sv_finish();
    if (st->op <= 0) return;
    int fill = st->fill == -2 ? 0x909090 : st->fill;
    if (fill >= 0) fill_edges(fill >> 16 & 255, fill >> 8 & 255, fill & 255, st->op * st->fop / 256, st->evenodd);
    int stroke = st->stroke == -2 ? 0x909090 : st->stroke;
    if (stroke >= 0 && st->sw > 0) {
        int sc = isqrt((int)(((long long)cur.a * cur.a + (long long)cur.b * cur.b) >> 16));   /* масштаб: 1/256 */
        int hw = (int)(((long long)st->sw * sc) >> 11);         /* половина толщины, в 1/64 точки */
        stroke_path(hw);
        fill_edges(stroke >> 16 & 255, stroke >> 8 & 255, stroke & 255, st->op * st->sop / 256, 0);
    }
}

static int attr_num(const char *t, const char *te, const char *name, int def)
{
    const char *v;
    int vl, x;
    if (!sv_attr(t, te, name, &v, &vl)) return def;
    const char *p = v;
    return sv_num(&p, v + vl, &x) ? x : def;
}

/* ---------- главное: текст SVG -> картинка RGB ---------- */
int svg_decode(const u8 *data, int len, u8 **rgb, int *pw, int *ph, const char **err)
{
    const char *s = (const char *)data, *end = s + len;
    const char *t = 0;
    for (const char *p = s; p + 4 < end && p < s + 4096; p++) if (!memcmp(p, "<svg", 4)) { t = p; break; }
    if (!t) { *err = "not an SVG picture"; return 0; }
    const char *te = t;
    while (te < end && *te != '>') te++;
    /* размер: width/height или viewBox */
    int vb[4] = { 0, 0, 0, 0 }, nvb = 0;
    const char *v;
    int vl;
    if (sv_attr(t, te, "viewBox", &v, &vl)) { const char *p = v; while (nvb < 4 && sv_num(&p, v + vl, &vb[nvb])) nvb++; }
    int w = attr_num(t, te, "width", 0), h = attr_num(t, te, "height", 0);
    if (sv_attr(t, te, "width", &v, &vl) && vl && v[vl - 1] == '%') w = 0;
    if (sv_attr(t, te, "height", &v, &vl) && vl && v[vl - 1] == '%') h = 0;
    if (nvb == 4 && vb[2] > 0 && vb[3] > 0) {
        if (!w && !h) { w = vb[2]; h = vb[3]; }
        else if (!w) w = h / 256 * (vb[2] / 256) / (vb[3] / 256 > 0 ? vb[3] / 256 : 1) * 256;
        else if (!h) h = w / 256 * (vb[3] / 256) / (vb[2] / 256 > 0 ? vb[2] / 256 : 1) * 256;
    }
    if (w <= 0 || h <= 0) { w = 150 * 256; h = 150 * 256; }
    if (nvb != 4 || vb[2] <= 0 || vb[3] <= 0) { vb[0] = vb[1] = 0; vb[2] = w; vb[3] = h; }
    /* картинка: самая длинная сторона — 256..512 точек (маленькие значки рисуем крупнее: потом уменьшат красиво) */
    int iw = w / 256, ih = h / 256, big = iw > ih ? iw : ih;
    if (big < 1) big = 1;
    int target = big < 256 ? 256 : big > 512 ? 512 : big;
    W = iw * target / big; H = ih * target / big;
    if (W < 1) W = 1;
    if (H < 1) H = 1;
    memset(SVG_RGB, 255, W * H * 3);
    se = (struct sedge *)SVG_WORK;
    spx = (int *)(SVG_WORK + SE_MAX * sizeof(struct sedge));
    spy = spx + SP_MAX;
    spbrk = (u8 *)(spy + SP_MAX);
    /* viewBox -> картинка: сохраняем пропорции, по центру */
    int vw = vb[2] >> 4, vh = vb[3] >> 4;                   /* в 1/16 */
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    int sx = (W << 20) / vw, sy = (H << 20) / vh;           /* масштаб в 1/65536 */
    int sc = sx < sy ? sx : sy;
    struct mat root = { sc, 0, 0, sc, 0, 0 };
    root.e = (int)((((long long)W << 8) - (((long long)vb[2] * sc) >> 16)) >> 1) - (int)(((long long)vb[0] * sc) >> 16);
    root.f = (int)((((long long)H << 8) - (((long long)vb[3] * sc) >> 16)) >> 1) - (int)(((long long)vb[1] * sc) >> 16);
    struct { struct mat m; struct sv_style st; } stack[24];
    int sp = 0;
    struct sv_style base = { 0, -1, 256, 256, 256, 256, 0 };
    read_style(&base, t, te);
    stack[0].m = root; stack[0].st = base;
    for (const char *p = te + 1; p < end; ) {
        while (p < end && *p != '<') p++;
        if (p >= end) break;
        const char *tag = p + 1;
        const char *tend = tag;
        while (tend < end && *tend != '>') tend++;
        if (tend >= end) break;
        p = tend + 1;
        if (*tag == '!' || *tag == '?') continue;
        if (*tag == '/') {                                   /* закрывающий: </g> — снять группу */
            if (tend - tag >= 2 && tag[1] == 'g' && (tag[2] == '>' || sv_space(tag[2])) && sp > 0) sp--;
            if (tend - tag >= 4 && !memcmp(tag + 1, "svg", 3) && sp > 0) sp--;
            continue;
        }
        int nl = 0;
        while (tag + nl < tend && !sv_space(tag[nl]) && tag[nl] != '/' && tag[nl] != '>') nl++;
        int selfclose = tend[-1] == '/';
        /* то, что не рисуется, — пропускаем вместе с содержимым */
        if ((nl == 4 && !memcmp(tag, "defs", 4)) || (nl == 8 && !memcmp(tag, "clipPath", 8)) || (nl == 4 && !memcmp(tag, "mask", 4)) ||
            (nl == 6 && !memcmp(tag, "symbol", 6)) || (nl == 5 && !memcmp(tag, "style", 5)) || (nl == 5 && !memcmp(tag, "title", 5)) ||
            (nl == 8 && !memcmp(tag, "metadata", 8)) || (nl == 14 && !memcmp(tag, "linearGradient", 14)) || (nl == 14 && !memcmp(tag, "radialGradient", 14)) ||
            (nl == 4 && !memcmp(tag, "desc", 4)) || (nl == 6 && !memcmp(tag, "filter", 6)) || (nl == 7 && !memcmp(tag, "pattern", 7)) || (nl == 4 && !memcmp(tag, "text", 4))) {
            if (selfclose) continue;
            char close[20];
            close[0] = '<'; close[1] = '/';
            int cl = 2;
            for (int i = 0; i < nl && cl < 18; i++) close[cl++] = tag[i];
            close[cl] = 0;
            while (p + cl < end && memcmp(p, close, cl)) p++;
            continue;
        }
        struct mat m = stack[sp].m;
        struct sv_style st = stack[sp].st;
        st.op = stack[sp].st.op;
        read_style(&st, tag, tend);
        if (sv_attr(tag, tend, "transform", &v, &vl)) parse_transform(v, v + vl, &m);
        if ((nl == 1 && tag[0] == 'g') || (nl == 3 && !memcmp(tag, "svg", 3)) || (nl == 1 && tag[0] == 'a')) {
            if (!selfclose && sp < 23) { sp++; stack[sp].m = m; stack[sp].st = st; }
            continue;
        }
        cur = m;
        nse = 0; nsp = 0; pen_ok = 0;
        if (nl == 4 && !memcmp(tag, "path", 4)) { if (sv_attr(tag, tend, "d", &v, &vl)) sv_path(v, v + vl); }
        else if (nl == 4 && !memcmp(tag, "rect", 4)) {
            int x = attr_num(tag, tend, "x", 0), y = attr_num(tag, tend, "y", 0), rw = attr_num(tag, tend, "width", 0), rh = attr_num(tag, tend, "height", 0);
            int rx = attr_num(tag, tend, "rx", -1), ry = attr_num(tag, tend, "ry", -1);
            if (rx < 0) rx = ry < 0 ? 0 : ry;
            if (ry < 0) ry = rx;
            if (rx > rw / 2) rx = rw / 2;
            if (ry > rh / 2) ry = rh / 2;
            if (rw > 0 && rh > 0) {
                if (rx > 0 && ry > 0) {
                    sv_move(x + rx, y); sv_line(x + rw - rx, y); sv_arc(x + rw - rx, y, rx, ry, 0, 0, 1, x + rw, y + ry);
                    sv_line(x + rw, y + rh - ry); sv_arc(x + rw, y + rh - ry, rx, ry, 0, 0, 1, x + rw - rx, y + rh);
                    sv_line(x + rx, y + rh); sv_arc(x + rx, y + rh, rx, ry, 0, 0, 1, x, y + rh - ry);
                    sv_line(x, y + ry); sv_arc(x, y + ry, rx, ry, 0, 0, 1, x + rx, y);
                } else { sv_move(x, y); sv_line(x + rw, y); sv_line(x + rw, y + rh); sv_line(x, y + rh); }
                sv_close();
            }
        } else if ((nl == 6 && !memcmp(tag, "circle", 6)) || (nl == 7 && !memcmp(tag, "ellipse", 7))) {
            int cx = attr_num(tag, tend, "cx", 0), cy = attr_num(tag, tend, "cy", 0);
            int rx = nl == 6 ? attr_num(tag, tend, "r", 0) : attr_num(tag, tend, "rx", 0);
            int ry = nl == 6 ? rx : attr_num(tag, tend, "ry", 0);
            if (rx > 0 && ry > 0) {
                for (int k = 0; k <= 48; k++) {
                    int a = k * 360 / 48;
                    int px = cx + (int)(((long long)rx * icos(a)) >> 8), py = cy + (int)(((long long)ry * isin(a)) >> 8);
                    if (k == 0) sv_move(px, py); else sv_line(px, py);
                }
                sv_close();
            }
        } else if (nl == 4 && !memcmp(tag, "line", 4)) {
            sv_move(attr_num(tag, tend, "x1", 0), attr_num(tag, tend, "y1", 0));
            sv_line(attr_num(tag, tend, "x2", 0), attr_num(tag, tend, "y2", 0));
            st.fill = -1;
        } else if ((nl == 8 && !memcmp(tag, "polyline", 8)) || (nl == 7 && !memcmp(tag, "polygon", 7))) {
            if (sv_attr(tag, tend, "points", &v, &vl)) {
                const char *q = v;
                int x, y, first = 1;
                while (sv_num(&q, v + vl, &x) && sv_num(&q, v + vl, &y)) { if (first) sv_move(x, y); else sv_line(x, y); first = 0; }
                if (nl == 7) sv_close();
            }
        } else continue;
        draw_shape(&st);
    }
    *rgb = SVG_RGB;
    *pw = W; *ph = H;
    return 1;
}
