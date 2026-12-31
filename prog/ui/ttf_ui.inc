/* ============================================================
   ttf.c — шрифты TrueType: и системный шрифт Runix, и шрифты сайтов.

   Буква в таком шрифте — контур: точки, соединённые прямыми и
   дугами (кривые Безье). Чтобы нарисовать букву размером px:
     1. находим номер буквы по символу Юникода (таблица cmap);
     2. берём её точки (таблицы loca и glyf), масштабируем;
     3. дуги режем на короткие отрезки;
     4. каждую строку точек проверяем на 4 высотах: где контур
        "обходит" точку — там буква. Учитываем, какая доля точки
        закрыта, — получается мягкий край (сглаживание).
   Готовые буквы храним в кэше (struct ttf_cache): второй раз
   рисовать быстро.
   ============================================================ */
#include "rui_shim.h"

static u32 be16(const u8 *p) { return p[0] << 8 | p[1]; }
static int bs16(const u8 *p) { return (short)(p[0] << 8 | p[1]); }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* таблица шрифта по имени: head, cmap, hhea, hmtx, loca, glyf, maxp — запомнить */
int ttf_take(struct ttf_face *f, u32 tag, const u8 *p, u32 len)
{
    /* (4.6) короткая таблица — не таблица: дальше читаем поля по постоянным местам */
    if ((tag == 0x68656164 && len < 54) || (tag == 0x68686561 && len < 36) || (tag == 0x6D617870 && len < 6) || (tag == 0x636D6170 && len < 4)) return 0;
    if (tag == 0x68656164) f->head = p;
    else if (tag == 0x636D6170) { f->cmap = p; f->cmap_len = len; }
    else if (tag == 0x68686561) f->hhea = p;
    else if (tag == 0x686D7478) { f->hmtx = p; f->hmtx_len = len; }
    else if (tag == 0x6C6F6361) { f->loca = p; f->loca_len = len; }
    else if (tag == 0x676C7966) { f->glyf = p; f->glyf_len = len; }
    else if (tag == 0x6D617870) f->maxp = p;
    else return 0;
    return 1;
}

/* все таблицы на месте: прочитать размеры и выбрать таблицу символов. 1 — шрифт годится */
int ttf_finish(struct ttf_face *f)
{
    if (!f->head || !f->cmap || !f->hhea || !f->hmtx || !f->loca || !f->glyf || !f->maxp) return 0;
    f->upem = be16(f->head + 18);
    f->locfmt = bs16(f->head + 50);
    f->nglyphs = be16(f->maxp + 4);
    f->asc = bs16(f->hhea + 4);
    f->desc = bs16(f->hhea + 6);
    f->nhm = be16(f->hhea + 34);
    if (f->upem < 16 || f->upem > 16384 || !f->nhm) return 0;
    int nsub = be16(f->cmap + 2), score = 0;
    for (int i = 0; i < nsub && 4 + i * 8 + 8 <= (int)f->cmap_len; i++) {
        const u8 *r = f->cmap + 4 + i * 8;
        int plat = be16(r), enc = be16(r + 2);
        u32 off = be32(r + 4);
        if (off > f->cmap_len || f->cmap_len - off < 16) continue;   /* (4.6) без переполнения */
        int fmt = be16(f->cmap + off), sc = 0;
        if (fmt == 12 && (plat == 3 || plat == 0)) sc = 3;
        else if (fmt == 4 && plat == 3 && (enc == 1 || enc == 0)) sc = 2;
        else if (fmt == 4 && plat == 0) sc = 1;
        if (sc > score) { score = sc; f->cmapsub = f->cmap + off; f->cmapfmt = fmt; }
    }
    return score > 0;
}

/* файл .ttf целиком в памяти (данные должны остаться на месте). 1 — получилось */
int ttf_parse(struct ttf_face *f, const u8 *d, int n)
{
    memset(f, 0, sizeof(*f));
    if (n < 64) return 0;
    u32 sig = be32(d);
    if (sig != 0x00010000 && sig != 0x74727565) return 0;  /* 'OTTO' (CFF) не умеем */
    int nt = be16(d + 4);
    if (12 + nt * 16 > n) return 0;
    for (int t = 0; t < nt; t++) {
        const u8 *e = d + 12 + t * 16;
        u32 off = be32(e + 8), len = be32(e + 12);
        if (off > (u32)n || len > (u32)n - off) continue;   /* (4.6) сумма переполнялась: таблица "шрифта" где угодно в памяти */
        ttf_take(f, be32(e), d + off, len);
    }
    return ttf_finish(f);
}

/* символ Юникода -> номер буквы в шрифте (0 — нет такой) */
int ttf_gid(const struct ttf_face *f, u32 cp)
{
    const u8 *s = f->cmapsub, *end = f->cmap + f->cmap_len;
    if (!s) return 0;
    if (f->cmapfmt == 4) {
        if (cp > 0xFFFF) return 0;
        int segs = be16(s + 6) / 2;
        const u8 *ends = s + 14, *starts = ends + segs * 2 + 2, *deltas = starts + segs * 2, *ranges = deltas + segs * 2;
        if (end - s < 16 + segs * 8) return 0;
        for (int i = 0; i < segs; i++) {
            u32 e = be16(ends + i * 2);
            if (cp > e) continue;
            u32 st = be16(starts + i * 2);
            if (cp < st) return 0;
            u32 ro = be16(ranges + i * 2), delta = be16(deltas + i * 2);
            if (!ro) return (cp + delta) & 0xFFFF;
            const u8 *g = ranges + i * 2 + ro + (cp - st) * 2;
            if (g + 2 > end || g < s) return 0;
            u32 gi = be16(g);
            return gi ? (gi + delta) & 0xFFFF : 0;
        }
        return 0;
    }
    u32 ng = be32(s + 12);
    if (end - s < 16 || ng > (u32)(end - s - 16) / 12) return 0;
    int lo = 0, hi = (int)ng - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const u8 *g = s + 16 + mid * 12;
        u32 a = be32(g), b = be32(g + 4);
        if (cp < a) hi = mid - 1;
        else if (cp > b) lo = mid + 1;
        else return be32(g + 8) + (cp - a);
    }
    return 0;
}

int ttf_scale(const struct ttf_face *f, int px)          /* единицы шрифта -> 1/64 точки (в 1/65536) */
{
    if (f->upem <= 0 || px <= 0) return 0;                /* шрифт не готов (или сброшен) — не делить на ноль */
    if (px > 500) px = 500;
    return px * 64 * 65536 / f->upem;
}
int ttf_fs(int v, int S) { return (int)(((long long)v * S) >> 16); }

/* ширина буквы gid при размере px — в 1/64 точки */
int ttf_adv64(const struct ttf_face *f, int px, int gid)
{
    int i = gid < f->nhm ? gid : f->nhm - 1;
    int a = 4 * i + 2 <= (int)f->hmtx_len ? (int)be16(f->hmtx + 4 * i) : f->upem / 2;
    return ttf_fs(a, ttf_scale(f, px));
}

/* ---------- контур буквы: точки (в рабочей памяти кэша) ---------- */
#define GMAXP 1500
#define GMAXC 160
#define GMAXE 4000
struct gpt { int x, y; u8 on; };
struct gedge { int x0, y0, x1, y1; };
static struct gpt *gpts;                    /* рабочая память: GMAXP точек, потом GMAXE отрезков */
static struct gedge *ged;
static u16 gend[GMAXC];
static int gnp, gnc, gne, gparts;       /* gparts — сколько частей у составной буквы (4.6: шрифт-бомба завешивал систему) */

static void glyph_load(const struct ttf_face *f, int gid, int depth, int dx, int dy, int sx, int sy)
{
    if (depth > 4 || gid < 0 || gid >= f->nglyphs || ++gparts > 64) return;
    u32 o0, o1;
    if (f->locfmt == 0) { if ((u32)gid * 2 + 4 > f->loca_len) return; o0 = be16(f->loca + gid * 2) * 2; o1 = be16(f->loca + gid * 2 + 2) * 2; }
    else { if ((u32)gid * 4 + 8 > f->loca_len) return; o0 = be32(f->loca + gid * 4); o1 = be32(f->loca + gid * 4 + 4); }
    if (o1 <= o0 || o1 > f->glyf_len || o1 - o0 < 10) return;
    const u8 *g = f->glyf + o0, *end = f->glyf + o1;
    int nc = bs16(g);
    if (nc >= 0) {
        if (gnc + nc > GMAXC) return;
        const u8 *p = g + 10;
        int base = gnp, npts = 0;
        if (p + nc * 2 + 2 > end) return;
        for (int c = 0; c < nc; c++) { int e = be16(p + c * 2); gend[gnc + c] = base + e; npts = e + 1; }
        if (gnp + npts > GMAXP) return;
        p += nc * 2;
        p += 2 + be16(p);
        for (int i = 0; i < npts && p < end; ) {
            u8 fl = *p++;
            int rep = (fl & 8) && p < end ? *p++ : 0;
            for (int r = 0; r <= rep && i < npts; r++) gpts[base + i++].on = fl;
        }
        int x = 0, y = 0;
        for (int i = 0; i < npts; i++) {
            u8 fl = gpts[base + i].on;
            if (fl & 2) { if (p >= end) return; int d = *p++; x += (fl & 16) ? d : -d; }
            else if (!(fl & 16)) { if (p + 2 > end) return; x += bs16(p); p += 2; }
            gpts[base + i].x = x;
        }
        for (int i = 0; i < npts; i++) {
            u8 fl = gpts[base + i].on;
            if (fl & 4) { if (p >= end) return; int d = *p++; y += (fl & 32) ? d : -d; }
            else if (!(fl & 32)) { if (p + 2 > end) return; y += bs16(p); p += 2; }
            gpts[base + i].y = y;
        }
        for (int i = 0; i < npts; i++) {
            gpts[base + i].x = (gpts[base + i].x * sx >> 14) + dx;
            gpts[base + i].y = (gpts[base + i].y * sy >> 14) + dy;
            gpts[base + i].on &= 1;
        }
        gnp += npts; gnc += nc;
    } else {                                                /* составная буква: из других со сдвигом */
        const u8 *p = g + 10;
        int fl;
        do {
            if (p + 4 > end) return;
            fl = be16(p);
            int cg = be16(p + 2);
            p += 4;
            if (end - p < ((fl & 1) ? 4 : 2) + ((fl & 8) ? 2 : (fl & 0x40) ? 4 : (fl & 0x80) ? 8 : 0)) return;
            int a1, a2;
            if (fl & 1) { a1 = bs16(p); a2 = bs16(p + 2); p += 4; } else { a1 = (signed char)p[0]; a2 = (signed char)p[1]; p += 2; }
            int csx = 16384, csy = 16384;
            if (fl & 8) { csx = csy = bs16(p); p += 2; }
            else if (fl & 0x40) { csx = bs16(p); csy = bs16(p + 2); p += 4; }
            else if (fl & 0x80) { csx = bs16(p); csy = bs16(p + 6); p += 8; }
            int ox = (fl & 2) ? a1 : 0, oy = (fl & 2) ? a2 : 0;
            glyph_load(f, cg, depth + 1, dx + (ox * sx >> 14), dy + (oy * sy >> 14), sx * csx >> 14, sy * csy >> 14);
        } while (fl & 0x20);
    }
}

static void ged_add(int x0, int y0, int x1, int y1)
{
    if (y0 == y1 || gne >= GMAXE) return;
    ged[gne].x0 = x0; ged[gne].y0 = y0; ged[gne].x1 = x1; ged[gne].y1 = y1; gne++;
}
static void ged_quad(int x0, int y0, int cx, int cy, int x1, int y1, int n)
{
    int px = x0, py = y0;
    for (int k = 1; k <= n; k++) {
        int a = (n - k) * (n - k), b = 2 * (n - k) * k, c = k * k, d = n * n;
        int x = (a * x0 + b * cx + c * x1) / d, y = (a * y0 + b * cy + c * y1) / d;
        ged_add(px, py, x, y);
        px = x; py = y;
    }
}

/* ---------- кэш готовых букв ----------
   Память кэша: 256 КБ рабочих таблиц, 4096 записей, дальше — точки букв */
#define TTF_WORK  0x40000
#define TTF_NTAB  4096
void ttf_cache_init(struct ttf_cache *c, u8 *mem, u32 size)
{
    c->work = mem;
    c->tab = (struct ttf_gent *)(mem + TTF_WORK);
    c->pool = mem + TTF_WORK + TTF_NTAB * sizeof(struct ttf_gent);
    c->size = size - TTF_WORK - TTF_NTAB * sizeof(struct ttf_gent);
    ttf_cache_clear(c);
}
void ttf_cache_clear(struct ttf_cache *c)
{
    c->used = 0;
    for (int i = 0; i < TTF_NTAB; i++) c->tab[i].px = 0;
}

/* Буква code (символ Юникода; с 4.5 — не наш код: коды букв меняются с раскладками) шрифта f (fid — его номер в кэше) размером px, сжатая по ширине до xs/256.
   w x h долей 0..255; left/top — сдвиг от точки начала и от линии букв */
const struct ttf_gent *ttf_glyph(struct ttf_cache *c, const struct ttf_face *f, int fid, int px, int xs, int code)
{
    if (px < 4) px = 4;
    if (px > 200) px = 200;
    if (xs < 32) xs = 32;
    if (xs > 256) xs = 256;
    unsigned h = ((unsigned)fid * 131 + px * 31 + xs * 7 + code * 2654435761u) >> 4;
    for (int k = 0; k < 32; k++) {
        struct ttf_gent *e = &c->tab[(h + k) & (TTF_NTAB - 1)];
        if (e->px == px && e->fid == fid && e->code == code && e->xs == xs) return e;
        if (e->px) continue;
        gpts = (struct gpt *)c->work;
        ged = (struct gedge *)(c->work + 0x8000);
        gnp = gnc = gne = gparts = 0;
        glyph_load(f, ttf_gid(f, code), 0, 0, 0, 16384, 16384);
        int S = ttf_scale(f, px);
        int mnx = 1 << 30, mny = 1 << 30, mxx = -(1 << 30), mxy = -(1 << 30);
        for (int i = 0; i < gnp; i++) {
            gpts[i].x = ttf_fs(gpts[i].x, S) * xs / 256; gpts[i].y = -ttf_fs(gpts[i].y, S);
            if (gpts[i].x < mnx) mnx = gpts[i].x;
            if (gpts[i].x > mxx) mxx = gpts[i].x;
            if (gpts[i].y < mny) mny = gpts[i].y;
            if (gpts[i].y > mxy) mxy = gpts[i].y;
        }
        e->px = px; e->fid = fid; e->code = code; e->xs = xs;
        e->w = e->h = 0; e->left = e->top = 0; e->off = 0;
        if (!gnp) return e;
        int left = mnx >> 6, top = mny >> 6;
        int w = ((mxx + 63) >> 6) - left + 1, hh = ((mxy + 63) >> 6) - top + 1;
        if (w > 250 || hh > 250 || w < 1 || hh < 1) return e;
        if (c->used + w * hh > c->size) {                  /* кэш полон — начать заново */
            ttf_cache_clear(c);
            return ttf_glyph(c, f, fid, px, xs, code);
        }
        int ox = left * 64, oy = top * 64, steps = px > 40 ? 8 : px > 16 ? 5 : 3;
        for (int ci = 0, s = 0; ci < gnc; ci++) {           /* контуры: прямые и дуги -> отрезки */
            int e2 = gend[ci];
            if (e2 < s || e2 >= gnp) break;
            int cnt = e2 - s + 1, from, sx, sy;
            if (gpts[s].on) { sx = gpts[s].x; sy = gpts[s].y; from = 1; }
            else if (gpts[e2].on) { sx = gpts[e2].x; sy = gpts[e2].y; from = 0; cnt--; }
            else { sx = (gpts[s].x + gpts[e2].x) / 2; sy = (gpts[s].y + gpts[e2].y) / 2; from = 0; }
            int cx = sx, cy = sy, qx = 0, qy = 0, ctrl = 0;
            for (int q = from; q < cnt; q++) {
                int px2 = gpts[s + q].x, py2 = gpts[s + q].y;
                if (gpts[s + q].on) {
                    if (ctrl) ged_quad(cx - ox, cy - oy, qx - ox, qy - oy, px2 - ox, py2 - oy, steps);
                    else ged_add(cx - ox, cy - oy, px2 - ox, py2 - oy);
                    cx = px2; cy = py2; ctrl = 0;
                } else {
                    if (ctrl) { int mx = (qx + px2) / 2, my = (qy + py2) / 2; ged_quad(cx - ox, cy - oy, qx - ox, qy - oy, mx - ox, my - oy, steps); cx = mx; cy = my; }
                    qx = px2; qy = py2; ctrl = 1;
                }
            }
            if (ctrl) ged_quad(cx - ox, cy - oy, qx - ox, qy - oy, sx - ox, sy - oy, steps);
            else ged_add(cx - ox, cy - oy, sx - ox, sy - oy);
            s = e2 + 1;
        }
        u8 *bm = c->pool + c->used;
        static int row[256];
        for (int j = 0; j < hh; j++) {
            for (int i = 0; i < w; i++) row[i] = 0;
            for (int sub = 0; sub < 4; sub++) {
                int ys = j * 64 + 8 + sub * 16;
                int xsx[64], dirs[64], nx = 0;
                for (int q = 0; q < gne && nx < 64; q++) {
                    int y0 = ged[q].y0, y1 = ged[q].y1;
                    int lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;
                    if (ys < lo || ys >= hi) continue;
                    int x = ged[q].x0 + (ys - y0) * (ged[q].x1 - ged[q].x0) / (y1 - y0);
                    int d = y1 > y0 ? 1 : -1, kk = nx++;
                    while (kk > 0 && xsx[kk - 1] > x) { xsx[kk] = xsx[kk - 1]; dirs[kk] = dirs[kk - 1]; kk--; }
                    xsx[kk] = x; dirs[kk] = d;
                }
                int wind = 0;
                for (int q = 0; q < nx; q++) {
                    int was = wind;
                    wind += dirs[q];
                    if (was && q > 0) {                         /* [xsx[q-1], xsx[q]) — внутри буквы */
                        int xa = xsx[q - 1], xb = xsx[q];
                        if (xa < 0) xa = 0;
                        if (xb > w * 64) xb = w * 64;
                        if (xb <= xa) continue;
                        int p0 = xa >> 6, p1 = (xb - 1) >> 6;
                        if (p0 == p1) row[p0] += xb - xa;
                        else {
                            row[p0] += 64 - (xa & 63);
                            for (int pp = p0 + 1; pp < p1; pp++) row[pp] += 64;
                            row[p1] += ((xb - 1) & 63) + 1;
                        }
                    }
                }
            }
            for (int i = 0; i < w; i++) bm[j * w + i] = row[i] >= 255 ? 255 : row[i];
        }
        e->off = c->used; e->w = w; e->h = hh; e->left = left; e->top = top;
        c->used += (w * hh + 3) & ~3;
        return e;
    }
    return 0;
}
