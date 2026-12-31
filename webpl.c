/* ============================================================
   webpl.c — WebP без потерь (VP8L): значки и логотипы.

   Точки идут подряд; каждая — либо цвет (4 числа: зелёный, красный,
   синий, прозрачность), либо "повтори N точек, что были D назад",
   либо цвет из "кэша" недавних цветов. Числа сжаты кодами Хаффмана
   (как в PNG/ZIP). Перед этим картинку могли преобразовать — мы
   отменяем преобразования в обратном порядке:
     - предсказатель: точка = соседи + поправка;
     - цвет: красный/синий зависят от зелёного;
     - "минус зелёный": красный и синий хранились без зелёного;
     - палитра: в точке — номер цвета (иногда по несколько в байте).
   Числа таблицы смещений kCodeToPlane — из стандарта WebP (libwebp, BSD).
   ============================================================ */
#include "runix.h"

#ifndef WEBP_RGB
#define WEBP_RGB   ((u8 *)0xC00000)
#define WEBP_WORK  ((u8 *)0x1400000)
#endif
#define WORK_SIZE  0x800000

static const u8 kCodeToPlane[120] = {
  0x18, 0x07, 0x17, 0x19, 0x28, 0x06, 0x27, 0x29, 0x16, 0x1a, 0x26, 0x2a, 0x38, 0x05, 0x37, 0x39, 0x15, 0x1b, 0x36, 0x3a,
  0x25, 0x2b, 0x48, 0x04, 0x47, 0x49, 0x14, 0x1c, 0x35, 0x3b, 0x46, 0x4a, 0x24, 0x2c, 0x58, 0x45, 0x4b, 0x34, 0x3c, 0x03,
  0x57, 0x59, 0x13, 0x1d, 0x56, 0x5a, 0x23, 0x2d, 0x44, 0x4c, 0x55, 0x5b, 0x33, 0x3d, 0x68, 0x02, 0x67, 0x69, 0x12, 0x1e,
  0x66, 0x6a, 0x22, 0x2e, 0x54, 0x5c, 0x43, 0x4d, 0x65, 0x6b, 0x32, 0x3e, 0x78, 0x01, 0x77, 0x79, 0x53, 0x5d, 0x11, 0x1f,
  0x64, 0x6c, 0x42, 0x4e, 0x76, 0x7a, 0x21, 0x2f, 0x75, 0x7b, 0x31, 0x3f, 0x63, 0x6d, 0x52, 0x5e, 0x00, 0x74, 0x7c, 0x41,
  0x4f, 0x10, 0x20, 0x62, 0x6e, 0x30, 0x73, 0x7d, 0x51, 0x5f, 0x40, 0x72, 0x7e, 0x61, 0x6f, 0x50, 0x71, 0x7f, 0x60, 0x70 };
static const u8 kOrder[19] = { 17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };

/* ---------- биты (младший — первый) ---------- */
static const u8 *bp, *bend;
static u32 bpos, blen;
static int bad;
static u32 rbits(int n)
{
    u32 v = 0;
    for (int i = 0; i < n; i++) {
        if (bpos >= blen) { bad = 1; return 0; }
        v |= (u32)((bp[bpos >> 3] >> (bpos & 7)) & 1) << i;
        bpos++;
    }
    return v;
}

/* ---------- память: всё берём по порядку из рабочей области ---------- */
static u32 wused;
static void *walloc(u32 n)
{
    n = (n + 7) & ~7u;
    if (wused + n > WORK_SIZE) { bad = 1; return 0; }
    void *p = WEBP_WORK + wused;
    wused += n;
    return p;
}

/* ---------- код Хаффмана ---------- */
struct huff { u16 count[16]; u16 *sym; int single, nsym; };
static int huff_build(struct huff *h, const u8 *len, int n)
{
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    int nz = 0, last = 0;
    for (int i = 0; i < n; i++) if (len[i]) { h->count[len[i]]++; nz++; last = i; }
    h->single = -1;
    if (nz == 0) return 0;
    if (nz == 1) { h->single = last; return 1; }             /* один символ — битов не тратит */
    u16 offs[16];
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = offs[i] + h->count[i];
    h->sym = walloc(nz * 2);
    if (!h->sym) return 0;
    for (int i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = i;
    return 1;
}
static int huff_read(const struct huff *h)
{
    if (h->single >= 0) return h->single;
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= rbits(1);
        int cnt = h->count[len];
        if (code - first < cnt) return h->sym[index + code - first];
        index += cnt; first += cnt;
        first <<= 1; code <<= 1;
        if (bad) return 0;
    }
    bad = 1;
    return 0;
}

static u8 lens[2328 + 8];
static int read_code(struct huff *h, int n)
{
    memset(lens, 0, n);
    if (rbits(1)) {                                          /* простой код: 1 или 2 символа */
        int ns = rbits(1) + 1;
        int first8 = rbits(1);
        int s0 = rbits(first8 ? 8 : 1);
        if (s0 < n) lens[s0] = 1;
        if (ns == 2) { int s1 = rbits(8); if (s1 < n) lens[s1] = 1; }
        if (ns == 1) { h->single = s0; for (int i = 0; i < 16; i++) h->count[i] = 0; return 1; }
        return huff_build(h, lens, n);
    }
    u8 cl[19];
    memset(cl, 0, sizeof(cl));
    int ncl = rbits(4) + 4;
    for (int i = 0; i < ncl && i < 19; i++) cl[kOrder[i]] = rbits(3);
    struct huff ch;
    u32 save = wused;
    if (!huff_build(&ch, cl, 19)) return 0;
    int maxs = n;
    if (rbits(1)) { int nb = 2 + 2 * rbits(3); maxs = 2 + rbits(nb); if (maxs > n) return 0; }
    int prev = 8, s = 0;
    while (s < n) {
        if (maxs-- == 0) break;
        int c = huff_read(&ch);
        if (bad) return 0;
        if (c < 16) { lens[s++] = c; if (c) prev = c; }
        else {
            int rep = c == 16 ? 3 + rbits(2) : c == 17 ? 3 + rbits(3) : 11 + rbits(7);
            int v = c == 16 ? prev : 0;
            if (s + rep > n) return 0;
            while (rep--) lens[s++] = v;
        }
    }
    wused = save;
    return huff_build(h, lens, n);
}

static int prefix_value(int sym)
{
    if (sym < 4) return sym + 1;
    int eb = (sym - 2) >> 1, off = (2 + (sym & 1)) << eb;
    return off + rbits(eb) + 1;
}

/* одна картинка из потока: точки ARGB (main — основная, с мета-кодами) */
static int decode_stream(int w, int h, int main, u32 **out);

static int decode_pixels(int w, int h, u32 *px, int cache_bits, int hbits, const u32 *himg, int hw, int ngroups, struct huff (*grp)[5])
{
    static u32 cache[2048];
    int cs = cache_bits ? 1 << cache_bits : 0;
    for (int i = 0; i < cs; i++) cache[i] = 0;
    int total = w * h, i = 0;
    struct huff *g = grp[0];
    u32 last_cached = 0;
    while (i < total && !bad) {
        int x = i % w, y = i / w;
        if (hbits) {
            int gi = (himg[(y >> hbits) * hw + (x >> hbits)] >> 8) & 0xffff;
            if (gi >= ngroups) { bad = 1; return 0; }
            g = grp[gi];
        }
        int s = huff_read(&g[0]);
        if (s < 256) {
            int r = huff_read(&g[1]), b = huff_read(&g[2]), a = huff_read(&g[3]);
            px[i++] = (u32)a << 24 | r << 16 | s << 8 | b;
        } else if (s < 256 + 24) {
            int len = prefix_value(s - 256);
            int ds = huff_read(&g[4]);
            if (bad || ds < 0 || ds > 39) { bad = 1; return 0; }   /* (4.7) испорченный код: -1 уводил за таблицу */
            int dist = prefix_value(ds);
            if (dist > 120) dist -= 120;
            else {
                int dc = kCodeToPlane[dist - 1], yo = dc >> 4, xo = 8 - (dc & 0xf);
                dist = yo * w + xo;
                if (dist < 1) dist = 1;
            }
            if (dist > i || i + len > total) { bad = 1; return 0; }
            for (int k = 0; k < len; k++, i++) px[i] = px[i - dist];
        } else {
            int ci = s - 280;
            if (ci >= cs) { bad = 1; return 0; }
            while (last_cached < (u32)i) { u32 c = px[last_cached++]; cache[(0x1e35a7bdu * c) >> (32 - cache_bits)] = c; }
            px[i++] = cache[ci];
        }
        if (cs) while (last_cached < (u32)i) { u32 c = px[last_cached++]; cache[(0x1e35a7bdu * c) >> (32 - cache_bits)] = c; }
    }
    return !bad;
}

static int decode_stream(int w, int h, int main, u32 **out)
{
    int cache_bits = 0;
    if (rbits(1)) { cache_bits = rbits(4); if (cache_bits < 1 || cache_bits > 11) { bad = 1; return 0; } }
    int hbits = 0, hw = 0, ngroups = 1;
    u32 *himg = 0;
    if (main && rbits(1)) {                                   /* разные коды в разных местах картинки */
        hbits = rbits(3) + 2;
        hw = (w + (1 << hbits) - 1) >> hbits;
        int hh = (h + (1 << hbits) - 1) >> hbits;
        if (!decode_stream(hw, hh, 0, &himg)) return 0;
        for (int k = 0; k < hw * hh; k++) { int gi = (himg[k] >> 8) & 0xffff; if (gi + 1 > ngroups) ngroups = gi + 1; }
    }
    if (ngroups > 2000) { bad = 1; return 0; }
    struct huff (*grp)[5] = walloc(sizeof(struct huff) * 5 * ngroups);
    if (!grp) return 0;
    static const int asize[5] = { 256 + 24, 256, 256, 256, 40 };
    for (int gi = 0; gi < ngroups; gi++)
        for (int k = 0; k < 5; k++) {
            int n = asize[k] + (k == 0 && cache_bits ? 1 << cache_bits : 0);
            if (!read_code(&grp[gi][k], n)) { bad = 1; return 0; }
        }
    u32 *px = walloc((u32)w * h * 4);
    if (!px) return 0;
    if (!decode_pixels(w, h, px, cache_bits, hbits, himg, hw, ngroups, grp)) return 0;
    *out = px;
    return 1;
}

/* ---------- преобразования ---------- */
static u32 avg2(u32 a, u32 b) { return (((a ^ b) & 0xfefefefeu) >> 1) + (a & b); }
static int clip(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static int sub3(int a, int b, int c) { int pb = b - c, pa = a - c; return (pb < 0 ? -pb : pb) - (pa < 0 ? -pa : pa); }
static u32 sel(u32 a, u32 b, u32 c)
{
    int d = sub3(a >> 24, b >> 24, c >> 24) + sub3(a >> 16 & 255, b >> 16 & 255, c >> 16 & 255) +
            sub3(a >> 8 & 255, b >> 8 & 255, c >> 8 & 255) + sub3(a & 255, b & 255, c & 255);
    return d <= 0 ? a : b;
}
static u32 cas_full(u32 a, u32 b, u32 c)
{
    u32 r = 0;
    for (int s = 0; s < 32; s += 8) r |= (u32)clip((int)(a >> s & 255) + (int)(b >> s & 255) - (int)(c >> s & 255)) << s;
    return r;
}
static u32 cas_half(u32 a, u32 b, u32 c)
{
    u32 av = avg2(a, b), r = 0;
    for (int s = 0; s < 32; s += 8) { int x = av >> s & 255, y = c >> s & 255; r |= (u32)clip(x + (x - y) / 2) << s; }
    return r;
}
static u32 add_px(u32 a, u32 b)
{
    return (((a & 0xff00ff00u) + (b & 0xff00ff00u)) & 0xff00ff00u) | (((a & 0x00ff00ffu) + (b & 0x00ff00ffu)) & 0x00ff00ffu);
}
static void inv_predict(u32 *px, int w, int h, int bits, const u32 *sub)
{
    int sw = (w + (1 << bits) - 1) >> bits;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u32 *p = px + y * w + x, pred;
            if (y == 0) pred = x == 0 ? 0xff000000u : p[-1];
            else if (x == 0) pred = p[-w];
            else {
                int mode = (sub[(y >> bits) * sw + (x >> bits)] >> 8) & 15;
                u32 L = p[-1], T = p[-w], TL = p[-w - 1], TR = p[-w + 1];
                switch (mode) {
                case 0: pred = 0xff000000u; break;
                case 1: pred = L; break;
                case 2: pred = T; break;
                case 3: pred = TR; break;
                case 4: pred = TL; break;
                case 5: pred = avg2(avg2(L, TR), T); break;
                case 6: pred = avg2(L, TL); break;
                case 7: pred = avg2(L, T); break;
                case 8: pred = avg2(TL, T); break;
                case 9: pred = avg2(T, TR); break;
                case 10: pred = avg2(avg2(L, TL), avg2(T, TR)); break;
                case 11: pred = sel(T, L, TL); break;
                case 12: pred = cas_full(L, T, TL); break;
                default: pred = cas_half(L, T, TL); break;
                }
            }
            *p = add_px(*p, pred);
        }
}
static int cdelta(int t, int c) { return ((signed char)t * (signed char)c) >> 5; }
static void inv_color(u32 *px, int w, int h, int bits, const u32 *sub)
{
    int sw = (w + (1 << bits) - 1) >> bits;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u32 m = sub[(y >> bits) * sw + (x >> bits)], *p = px + y * w + x;
            int g2r = m & 255, g2b = m >> 8 & 255, r2b = m >> 16 & 255;
            int g = *p >> 8 & 255, r = *p >> 16 & 255, b = *p & 255;
            r = (r + cdelta(g2r, g)) & 255;
            b = (b + cdelta(g2b, g) + cdelta(r2b, r)) & 255;
            *p = (*p & 0xff00ff00u) | (u32)r << 16 | b;
        }
}

/* точки ARGB w x h: поток уже открыт, заголовок прочитан */
static u32 *vp8l_pixels(int w, int h, const char **err)
{
    if ((long long)w * h * 3 > 0x800000 || (long long)w * h * 4 > WORK_SIZE / 2) { *err = "WebP: picture is too big"; return 0; }
    struct { int type, bits, xw; u32 *sub; int nsub; } tr[4];
    int ntr = 0, xw = w;
    while (rbits(1) && ntr < 4 && !bad) {
        int t = rbits(2);
        tr[ntr].type = t; tr[ntr].xw = xw; tr[ntr].sub = 0;
        if (t == 0 || t == 1) {
            int b = rbits(3) + 2;
            tr[ntr].bits = b;
            if (!decode_stream((xw + (1 << b) - 1) >> b, (h + (1 << b) - 1) >> b, 0, &tr[ntr].sub)) break;
        } else if (t == 3) {
            int ncol = rbits(8) + 1;
            int b = ncol > 16 ? 0 : ncol > 4 ? 1 : ncol > 2 ? 2 : 3;
            tr[ntr].bits = b; tr[ntr].nsub = ncol;
            if (!decode_stream(ncol, 1, 0, &tr[ntr].sub)) break;
            for (int i = 1; i < ncol; i++) tr[ntr].sub[i] = add_px(tr[ntr].sub[i], tr[ntr].sub[i - 1]);
            xw = (xw + (1 << b) - 1) >> b;
        }
        ntr++;
    }
    u32 *px = 0;
    if (bad || !decode_stream(xw, h, 1, &px)) { *err = "WebP: broken lossless data"; return 0; }
    /* отменяем преобразования с конца */
    for (int k = ntr - 1; k >= 0; k--) {
        int tw = tr[k].xw;
        if (tr[k].type == 0) inv_predict(px, tw, h, tr[k].bits, tr[k].sub);
        else if (tr[k].type == 1) inv_color(px, tw, h, tr[k].bits, tr[k].sub);
        else if (tr[k].type == 2) { for (int i = 0; i < tw * h; i++) { u32 g = px[i] >> 8 & 255; px[i] = (px[i] & 0xff00ff00u) | (((px[i] >> 16 & 255) + g) & 255) << 16 | (((px[i] & 255) + g) & 255); } }
        else {                                               /* палитра: номера -> цвета (в новую память — ширина растёт) */
            int b = tr[k].bits, bpp = 8 >> b, mask = (1 << bpp) - 1, pw2 = (tw + (1 << b) - 1) >> b;
            u32 *np = walloc((u32)tw * h * 4);
            if (!np) { *err = "WebP: no memory"; return 0; }
            for (int y = 0; y < h; y++)
                for (int x = 0; x < tw; x++) {
                    u32 packed = px[y * pw2 + (x >> b)] >> 8 & 255;
                    int idx = b ? (packed >> ((x & ((1 << b) - 1)) * bpp)) & mask : packed;
                    np[y * tw + x] = idx < tr[k].nsub ? tr[k].sub[idx] : 0;
                }
            px = np;
        }
    }
    return px;
}

/* (4.7) прозрачность обычного WebP (кусочек ALPH): тот же поток без заголовка, прозрачность — в зелёном. Байт на точку или 0 */
u8 *vp8l_alpha(const u8 *d, int n, int w, int h)
{
    const char *e;
    if (n < 1) return 0;
    bp = d; blen = (u32)n * 8; bpos = 0; bad = 0; wused = 0; bend = d + n;
    u32 *px = vp8l_pixels(w, h, &e);
    if (!px) return 0;
    u8 *o = (u8 *)px;
    for (int i = 0; i < w * h; i++) { u32 c = px[i]; o[i] = c >> 8; }
    return o;
}

int vp8l_decode(const u8 *d, int n, int *pw, int *ph, const char **err)
{
    if (n < 5 || d[0] != 0x2f) { *err = "WebP: bad lossless header"; return 0; }
    bp = d + 1; blen = (u32)(n - 1) * 8; bpos = 0; bad = 0; wused = 0; bend = d + n;
    int w = rbits(14) + 1, h = rbits(14) + 1;
    rbits(1); rbits(3);
    u32 *px = vp8l_pixels(w, h, err);
    if (!px) return 0;
    /* ARGB -> RGB на белом фоне (прозрачное — белое) */
    u8 *o = WEBP_RGB;
    for (int i = 0; i < w * h; i++) {
        u32 c = px[i];
        int a = c >> 24, r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
        *o++ = (r * a + 255 * (255 - a)) / 255;
        *o++ = (g * a + 255 * (255 - a)) / 255;
        *o++ = (b * a + 255 * (255 - a)) / 255;
    }
    *pw = w; *ph = h;
    return 1;
}
