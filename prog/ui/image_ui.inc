/* ============================================================
   image.c — распаковка картинок PNG и JPEG.

   PNG: картинка сжата алгоритмом deflate (как в zip). Распаковка
   ("inflate"): коды Хаффмана — частые значения записаны короткими
   цепочками битов, редкие — длинными; плюс ссылки "повтори 20 байт,
   которые были 300 байт назад". Потом у каждой строки картинки свой
   "фильтр" (точка записана как разница с соседями) — снимаем его.

   JPEG: картинка разбита на квадратики 8x8. В каждом записаны не
   точки, а "волны" разной частоты (косинусы); мелкие волны отброшены
   при сжатии — поэтому JPEG маленький. Мы раскодируем числа (тоже
   коды Хаффмана), умножаем на таблицу квантования и складываем волны
   обратно в точки (обратное косинусное преобразование), а цвет
   переводим из YCbCr (яркость + два оттенка) в RGB.
   Поддерживается обычный ("baseline") и "progressive" JPEG, и GIF.

   Результат — точки по 3 байта (R, G, B) в области памяти IMG_RGB.
   ============================================================ */
#include "rui_shim.h"

#ifndef IMG_RGB
#define IMG_RGB   ((u8 *)0xC00000)      /* 12..20 МБ: готовая картинка RGB */
#define IMG_WORK  ((u8 *)0x1400000)     /* 20..28 МБ: рабочая память распаковщиков (последние 256 КБ — переменные коробки, box.h) */
#endif
#define MAX_PIXELS IMG_MAXPX

static const char *img_err;
static int fail_i(const char *e) { img_err = e; return 0; }

/* распаковка deflate — в ядре (inflate.c) */
int inflate(const u8 *src, int len, u8 *dst, int max);
extern const char *inflate_error;

/* ================= PNG ================= */
static u32 img_be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int paeth(int a, int b, int c)
{
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static int decode_png(const u8 *d, int n, int *w, int *h)
{
    static u8 pal[256][3];
    static u8 trans[256];
    u8 *idat = IMG_WORK;                                     /* сжатые данные — подряд */
    u8 *raw = IMG_WORK + 0x400000;                           /* распакованные строки */
    int idat_len = 0, W = 0, H = 0, depth = 0, ctype = 0, interlace = 0;
    for (int i = 0; i < 256; i++) trans[i] = 255;
    for (int pos = 8; pos + 12 <= n; ) {
        u32 len = img_be32(d + pos);
        const u8 *type = d + pos + 4, *body = d + pos + 8;
        if (len > (u32)(n - pos - 12)) break;                /* (4.5) длина блока — из файла: без знака и не дальше конца */
        if (!memcmp(type, "IHDR", 4)) {
            if (len < 13) return fail_i("broken PNG");
            W = img_be32(body); H = img_be32(body + 4); depth = body[8]; ctype = body[9]; interlace = body[12];
        } else if (!memcmp(type, "PLTE", 4)) {
            for (u32 i = 0; i < len / 3 && i < 256; i++) { pal[i][0] = body[i * 3]; pal[i][1] = body[i * 3 + 1]; pal[i][2] = body[i * 3 + 2]; }
        } else if (!memcmp(type, "tRNS", 4) && ctype == 3) {
            for (u32 i = 0; i < len && i < 256; i++) trans[i] = body[i];
        } else if (!memcmp(type, "IDAT", 4)) {
            if (idat_len + (int)len > 0x400000) return fail_i("picture is too big");
            memcpy(idat + idat_len, body, len);
            idat_len += len;
        } else if (!memcmp(type, "IEND", 4)) break;
        pos += 12 + len;
    }
    if (!W || !H) return fail_i("this PNG has no header");
    if (interlace) return fail_i("interlaced PNG is not supported");
    if (W < 1 || H < 1 || W > 4096 || H > 4096 || (u32)W * H > MAX_PIXELS) return fail_i("picture is too big");
    static const u8 chans[7] = { 1, 0, 3, 1, 2, 0, 4 };
    if (ctype > 6 || !chans[ctype] || (depth != 8 && depth != 16 && !((depth == 1 || depth == 2 || depth == 4) && (ctype == 0 || ctype == 3))))
        return fail_i("this kind of PNG is not supported");
    int ch = chans[ctype], bpp_bits = ch * depth, stride = (W * bpp_bits + 7) / 8, bpp = (bpp_bits + 7) / 8;
    if (idat_len < 2) return fail_i("broken PNG");
    if ((u32)(stride + 1) * H > 0x3C0000) return fail_i("picture is too big");   /* строки должны влезть в рабочую память */
    int got = inflate(idat + 2, idat_len - 2, raw, (stride + 1) * H);   /* +2: заголовок zlib */
    if (!got) return fail_i(inflate_error);
    if (got < (stride + 1) * H) return fail_i("broken PNG");
    /* снять фильтры: строка = байт-тип + данные; результат кладём на место */
    u8 *prev = 0;
    for (int y = 0; y < H; y++) {
        u8 *line = raw + y * (stride + 1), f = line[0], *cur = line + 1;
        for (int x = 0; x < stride; x++) {
            int a = x >= bpp ? cur[x - bpp] : 0, b = prev ? prev[x] : 0, c = (prev && x >= bpp) ? prev[x - bpp] : 0;
            switch (f) {
            case 1: cur[x] += a; break;
            case 2: cur[x] += b; break;
            case 3: cur[x] += (a + b) / 2; break;
            case 4: cur[x] += paeth(a, b, c); break;
            }
        }
        prev = cur;
    }
    /* в RGB (прозрачное — на белом фоне) */
    u8 *out = IMG_RGB;
    for (int y = 0; y < H; y++) {
        const u8 *s = raw + y * (stride + 1) + 1;
        for (int x = 0; x < W; x++, out += 3) {
            int r, g, b, al = 255;
            if (depth < 8) {
                int bit = x * depth, v = (s[bit / 8] >> (8 - depth - bit % 8)) & ((1 << depth) - 1);
                if (ctype == 3) { r = pal[v][0]; g = pal[v][1]; b = pal[v][2]; al = trans[v]; }
                else { r = g = b = v * 255 / ((1 << depth) - 1); }
            } else {
                int step = depth / 8;
                const u8 *p = s + x * ch * step;
                if (ctype == 0) r = g = b = p[0];
                else if (ctype == 2) { r = p[0]; g = p[step]; b = p[2 * step]; }
                else if (ctype == 3) { r = pal[p[0]][0]; g = pal[p[0]][1]; b = pal[p[0]][2]; al = trans[p[0]]; }
                else if (ctype == 4) { r = g = b = p[0]; al = p[step]; }
                else { r = p[0]; g = p[step]; b = p[2 * step]; al = p[3 * step]; }
            }
            out[0] = (r * al + 255 * (255 - al)) / 255;
            out[1] = (g * al + 255 * (255 - al)) / 255;
            out[2] = (b * al + 255 * (255 - al)) / 255;
        }
    }
    *w = W; *h = H;
    return 1;
}

/* ================= JPEG ================= */
static const u8 zigzag[64] = {
    0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
    35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };

struct jhuff { u8 vals[256]; int mincode[17], maxcode[18], valptr[17]; };
static struct jhuff jdc[4], jac[4];
static u16 qt[4][64];
static struct { int id, h, v, tq, td, ta, pred, w, hh; u8 *plane; } comp[3];
static int ncomp, jw, jh, hmax, vmax, restart_int;
static const u8 *jp;
static int jlen, jpos, jbits, jcnt, jmarker;

static int jbit(void)
{
    if (!jcnt) {
        if (jmarker || jpos >= jlen) { jbits = 0; jcnt = 8; }           /* дальше — маркер: подаём нули */
        else {
            int b = jp[jpos++];
            if (b == 0xFF) {
                int nx = jpos < jlen ? jp[jpos] : 0;
                if (nx == 0) jpos++;                                     /* FF 00 — это просто FF */
                else { jmarker = 1; jpos--; b = 0; }
            }
            jbits = b; jcnt = 8;
        }
    }
    jcnt--;
    return (jbits >> jcnt) & 1;
}

static int jreceive(int n)
{
    int v = 0;
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) v = (v << 1) | jbit();
    return v;
}

static int jextend(int v, int n) { return n && v < (1 << (n - 1)) ? v - (1 << n) + 1 : v; }

static int jdecode(const struct jhuff *h)
{
    int code = jbit(), l = 1;
    while (l <= 16 && code > h->maxcode[l]) { code = (code << 1) | jbit(); l++; }
    if (l > 16) return -1;
    return h->vals[h->valptr[l] + code - h->mincode[l]];
}

/* Обратное косинусное преобразование 8x8 (числа с фиксированной точкой: *4096) */
static int idct_cos[8][8];
static void idct_init(void)
{
    /* cos((2x+1)u*pi/16) * 4096; для u = 0 ещё * 1/sqrt(2) */
    static const short c[16] = { 4096, 4017, 3784, 3406, 2896, 2276, 1567, 799, 0, -799, -1567, -2276, -2896, -3406, -3784, -4017 };
    for (int x = 0; x < 8; x++)
        for (int u = 0; u < 8; u++) {
            int k = ((2 * x + 1) * u) % 32, v = k < 16 ? c[k] : -c[k - 16];
            idct_cos[x][u] = u == 0 ? v * 2896 / 4096 : v;
        }
}

static void idct(const int *in, u8 *out, int stride)
{
    int tmp[64];
    for (int y = 0; y < 8; y++)                                          /* по строкам */
        for (int x = 0; x < 8; x++) {
            int s = 0;
            for (int u = 0; u < 8; u++) s += in[y * 8 + u] * idct_cos[x][u];
            tmp[y * 8 + x] = s >> 12;
        }
    for (int x = 0; x < 8; x++)                                          /* по столбцам */
        for (int y = 0; y < 8; y++) {
            int s = 0;
            for (int v = 0; v < 8; v++) s += tmp[v * 8 + x] * idct_cos[y][v];
            int p = (s >> 14) + 128;                                     /* /4096 и /4 (множитель 1/4 из формулы) */
            out[y * stride + x] = p < 0 ? 0 : p > 255 ? 255 : p;
        }
}

static int decode_block(int c, u8 *out, int stride)
{
    int blk[64];
    for (int i = 0; i < 64; i++) blk[i] = 0;
    int t = jdecode(&jdc[comp[c].td]);
    if (t < 0) return 0;
    if (t > 16) return 0;
    int diff = t ? jextend(jreceive(t), t) : 0;
    comp[c].pred += diff;
    blk[0] = comp[c].pred * qt[comp[c].tq][0];
    for (int k = 1; k < 64; ) {
        int rs = jdecode(&jac[comp[c].ta]);
        if (rs < 0) return 0;
        int r = rs >> 4, s = rs & 15;
        if (!s) { if (r != 15) break; k += 16; continue; }
        k += r;
        if (k > 63) break;
        blk[zigzag[k]] = jextend(jreceive(s), s) * qt[comp[c].tq][k];
        k++;
    }
    idct(blk, out, stride);
    return 1;
}

/* ---------- progressive JPEG ----------
   Картинка приходит несколькими "проходами" (scan): сначала грубые
   средние цвета блоков (DC), потом всё более мелкие волны (AC), потом
   уточнения по одному биту. Поэтому храним числа ВСЕХ блоков
   (coef) и только в самом конце превращаем их в точки. */
static short *coef[3];
static int progressive, eobrun;

static short *block_at(int c, int by, int bx) { return coef[c] + (by * (comp[c].w / 8) + bx) * 64; }

static int dc_scan(int c, short *b, int ah, int al)
{
    if (!ah) {
        int t = jdecode(&jdc[comp[c].td]);
        if (t < 0 || t > 16) return 0;
        comp[c].pred += t ? jextend(jreceive(t), t) : 0;
        b[0] = (short)(comp[c].pred * (1 << al));
    } else if (jbit()) b[0] |= (short)(1 << al);
    return 1;
}

static int ac_first(int c, short *b, int ss, int se, int al)
{
    if (eobrun) { eobrun--; return 1; }
    for (int k = ss; k <= se; ) {
        int rs = jdecode(&jac[comp[c].ta]);
        if (rs < 0) return 0;
        int r = rs >> 4, sz = rs & 15;
        if (!sz) {
            if (r < 15) { eobrun = (1 << r) - 1; if (r) eobrun += jreceive(r); break; }
            k += 16; continue;
        }
        k += r;
        if (k > 63) return 0;
        b[zigzag[k]] = (short)(jextend(jreceive(sz), sz) * (1 << al));
        k++;
    }
    return 1;
}

static void refine(short *p, int bit)
{
    if (jbit() && !(*p & bit)) *p += *p > 0 ? bit : -bit;
}

static int ac_refine(int c, short *b, int ss, int se, int al)
{
    int bit = 1 << al, k = ss;
    if (eobrun) {
        eobrun--;
        for (; k <= se; k++) if (b[zigzag[k]]) refine(&b[zigzag[k]], bit);
        return 1;
    }
    while (k <= se) {
        int rs = jdecode(&jac[comp[c].ta]);
        if (rs < 0) return 0;
        int r = rs >> 4, sz = rs & 15, val = 0;
        if (!sz) {
            if (r < 15) { eobrun = (1 << r) - 1; if (r) eobrun += jreceive(r); r = 64; }
        } else val = jbit() ? bit : -bit;
        while (k <= se) {
            short *p = &b[zigzag[k++]];
            if (*p) refine(p, bit);
            else { if (r == 0) { *p = (short)val; break; } r--; }
        }
    }
    return 1;
}

static int prog_block(int c, short *b, int ss, int se, int ah, int al)
{
    if (ss == 0) return dc_scan(c, b, ah, al);
    return ah ? ac_refine(c, b, ss, se, al) : ac_first(c, b, ss, se, al);
}

static void restart_check(int *count)
{
    if (restart_int && *count == restart_int) {                          /* метка RSTn */
        *count = 0; jcnt = 0;
        if (jmarker || (jpos + 1 < jlen && jp[jpos] == 0xFF)) { jpos += 2; jmarker = 0; }
        for (int c = 0; c < ncomp; c++) comp[c].pred = 0;
        eobrun = 0;
    }
}

static int prog_scan(int ns, const int *ci, int ss, int se, int ah, int al)
{
    int count = 0;
    eobrun = 0;
    for (int c = 0; c < ncomp; c++) comp[c].pred = 0;
    if (ns == 1) {                                  /* один цвет: блоки по порядку */
        int c = ci[0];
        int bw = ((jw * comp[c].h + hmax - 1) / hmax + 7) / 8, bh = ((jh * comp[c].v + vmax - 1) / vmax + 7) / 8;
        for (int by = 0; by < bh; by++)
            for (int bx = 0; bx < bw; bx++) {
                restart_check(&count);
                if (!prog_block(c, block_at(c, by, bx), ss, se, ah, al)) return 0;
                count++;
            }
        return 1;
    }
    int mx = comp[0].w / (8 * comp[0].h), my = comp[0].hh / (8 * comp[0].v);
    for (int y = 0; y < my; y++)
        for (int x = 0; x < mx; x++) {
            restart_check(&count);
            for (int i = 0; i < ns; i++) {
                int c = ci[i];
                for (int v = 0; v < comp[c].v; v++)
                    for (int hh = 0; hh < comp[c].h; hh++)
                        if (!prog_block(c, block_at(c, y * comp[c].v + v, x * comp[c].h + hh), ss, se, ah, al)) return 0;
            }
            count++;
        }
    return 1;
}

/* Все проходы прочитаны: числа -> точки */
static void prog_finish(void)
{
    for (int c = 0; c < ncomp; c++)
        for (int by = 0; by < comp[c].hh / 8; by++)
            for (int bx = 0; bx < comp[c].w / 8; bx++) {
                const short *b = block_at(c, by, bx);
                int blk[64];
                for (int k = 0; k < 64; k++) blk[zigzag[k]] = b[zigzag[k]] * qt[comp[c].tq][k];
                idct(blk, comp[c].plane + by * 8 * comp[c].w + bx * 8, comp[c].w);
            }
}

/* Плоскости Y, Cb, Cr -> RGB: оттенки берём с меньшей картинки (если её сжали вдвое) */
static void jpeg_rgb(void)
{
    u8 *out = IMG_RGB;
    for (int y = 0; y < jh; y++)
        for (int x = 0; x < jw; x++, out += 3) {
            int Y = comp[0].plane[(y * comp[0].v / vmax) * comp[0].w + x * comp[0].h / hmax];
            if (ncomp == 1) { out[0] = out[1] = out[2] = Y; continue; }
            int cb = comp[1].plane[(y * comp[1].v / vmax) * comp[1].w + x * comp[1].h / hmax] - 128;
            int cr = comp[2].plane[(y * comp[2].v / vmax) * comp[2].w + x * comp[2].h / hmax] - 128;
            int r = Y + (91881 * cr >> 16), g = Y - ((22554 * cb + 46802 * cr) >> 16), b = Y + (116130 * cb >> 16);
            out[0] = r < 0 ? 0 : r > 255 ? 255 : r;
            out[1] = g < 0 ? 0 : g > 255 ? 255 : g;
            out[2] = b < 0 ? 0 : b > 255 ? 255 : b;
        }
}

static int decode_jpeg(const u8 *d, int n, int *w, int *h)
{
    int pos = 2, ready = 0, scans = 0;
    ncomp = 0; restart_int = 0; jw = jh = 0; progressive = 0;
    idct_init();
    while (pos + 4 <= n) {
        if (d[pos] != 0xFF) { pos++; continue; }
        int m = d[pos + 1];
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0xFF) { pos += m == 0xFF ? 1 : 2; continue; }
        if (m == 0xD9) break;
        int len = d[pos + 2] << 8 | d[pos + 3];
        const u8 *s = d + pos + 4;
        if (len < 2 || pos + 2 + len > n) break;
        const int sl = len - 2;                                          /* (4.5) сколько байт в s: дальше не читаем */
        if (m == 0xDB) {                                                 /* таблицы квантования */
            for (int k = 0; k < sl; ) {
                int pq = s[k] >> 4, tq = s[k] & 3;
                k++;
                if (k + (pq ? 128 : 64) > sl) return fail_i("broken JPEG");
                for (int i = 0; i < 64; i++) { qt[tq][i] = pq ? (s[k] << 8 | s[k + 1]) : s[k]; k += pq ? 2 : 1; }
            }
        } else if (m == 0xC0 || m == 0xC1 || m == 0xC2) {                /* размер и компоненты */
            if (ncomp || sl < 6 || sl < 6 + s[5] * 3) return fail_i("broken JPEG");   /* второй заголовок размера — обман: память уже размечена */
            progressive = m == 0xC2;
            jh = s[1] << 8 | s[2]; jw = s[3] << 8 | s[4]; ncomp = s[5];
            if (ncomp != 1 && ncomp != 3) return fail_i("this kind of JPEG is not supported");
            hmax = vmax = 1;
            for (int i = 0; i < ncomp; i++) {
                comp[i].id = s[6 + i * 3]; comp[i].h = s[7 + i * 3] >> 4; comp[i].v = s[7 + i * 3] & 15; comp[i].tq = s[8 + i * 3] & 3;
                if (comp[i].h < 1 || comp[i].h > 4 || comp[i].v < 1 || comp[i].v > 4) return fail_i("broken JPEG");
                if (comp[i].h > hmax) hmax = comp[i].h;
                if (comp[i].v > vmax) vmax = comp[i].v;
            }
        } else if (m == 0xC3 || (m >= 0xC5 && m <= 0xCF && m != 0xC8 && m != 0xCC)) {
            return fail_i("this kind of JPEG is not supported");
        } else if (m == 0xC4) {                                          /* таблицы Хаффмана */
            for (int k = 0; k + 17 <= sl; ) {
                int tc = s[k] >> 4, th = s[k] & 3;
                struct jhuff *hf = tc ? &jac[th] : &jdc[th];
                const u8 *cnt = s + k + 1;
                int total = 0;
                for (int i = 0; i < 16; i++) total += cnt[i];
                if (total > 256 || k + 17 + total > sl) return fail_i("broken JPEG");
                memcpy(hf->vals, s + k + 17, total);
                int code = 0, idx = 0;
                for (int l = 1; l <= 16; l++) {
                    hf->valptr[l] = idx;
                    hf->mincode[l] = code;
                    code += cnt[l - 1];
                    idx += cnt[l - 1];
                    hf->maxcode[l] = cnt[l - 1] ? code - 1 : -1;
                    code <<= 1;
                }
                hf->maxcode[17] = 0x7FFFFFFF;
                k += 17 + total;
            }
        } else if (m == 0xDD) {
            if (sl < 2) return fail_i("broken JPEG");
            restart_int = s[0] << 8 | s[1];
        } else if (m == 0xDA) {                                          /* начало данных */
            if (!jw || !jh) return fail_i("broken JPEG");
            if (jw > 4096 || jh > 4096 || (u32)jw * jh > MAX_PIXELS) return fail_i("picture is too big");
            int mcuw = 8 * hmax, mcuh = 8 * vmax, mx = (jw + mcuw - 1) / mcuw, my = (jh + mcuh - 1) / mcuh;
            if (!ready) {                                                /* память под плоскости (и числа блоков) */
                u8 *mem = IMG_WORK;
                for (int c = 0; c < ncomp; c++) {
                    comp[c].w = mx * comp[c].h * 8; comp[c].hh = my * comp[c].v * 8;
                    comp[c].plane = mem; mem += comp[c].w * comp[c].hh;
                }
                for (int c = 0; c < ncomp && progressive; c++) {
                    coef[c] = (short *)mem;
                    mem += comp[c].w * comp[c].hh * 2;
                }
                if (mem > IMG_WORK + 0x7C0000) return fail_i("picture is too big");
                if (progressive) memset(coef[0], 0, mem - (u8 *)coef[0]);
                ready = 1;
            }
            int ns = sl ? s[0] : 0, ci[3] = { 0, 0, 0 };
            if (ns < 1 || ns > ncomp || sl < 4 + ns * 2 || ++scans > 200) return fail_i("broken JPEG");
            for (int i = 0; i < ns; i++) {
                int have = 0;
                for (int c = 0; c < ncomp; c++)
                    if (comp[c].id == s[1 + i * 2]) { comp[c].td = (s[2 + i * 2] >> 4) & 3; comp[c].ta = s[2 + i * 2] & 3; ci[i] = c; have = 1; }   /* таблиц — по 4 */
                if (!have) return fail_i("broken JPEG");
            }
            jp = d; jlen = n; jpos = pos + 2 + len; jcnt = 0; jmarker = 0;
            if (progressive) {
                int ss = s[1 + ns * 2], se = s[2 + ns * 2], ah = s[3 + ns * 2] >> 4, al = s[3 + ns * 2] & 15;
                if (ss > 63 || se > 63 || ss > se || al > 13) return fail_i("broken JPEG");
                if (!prog_scan(ns, ci, ss, se, ah, al)) return fail_i("broken JPEG");
                int p = pos + 2 + len;                                   /* следующий маркер (не RSTn и не FF 00) */
                while (p + 1 < n && !(d[p] == 0xFF && d[p + 1] && d[p + 1] != 0xFF && (d[p + 1] < 0xD0 || d[p + 1] > 0xD7))) p++;
                pos = p;
                continue;
            }
            int count = 0;
            for (int c = 0; c < ncomp; c++) comp[c].pred = 0;
            for (int y = 0; y < my; y++)
                for (int x = 0; x < mx; x++) {
                    restart_check(&count);
                    for (int c = 0; c < ncomp; c++)
                        for (int v = 0; v < comp[c].v; v++)
                            for (int hh = 0; hh < comp[c].h; hh++) {
                                u8 *o = comp[c].plane + ((y * comp[c].v + v) * 8) * comp[c].w + (x * comp[c].h + hh) * 8;
                                if (!decode_block(c, o, comp[c].w)) return fail_i("broken JPEG");
                            }
                    count++;
                }
            jpeg_rgb();
            *w = jw; *h = jh;
            return 1;
        }
        pos += 2 + len;
    }
    if (progressive && ready) {                                          /* все проходы прочитаны */
        prog_finish();
        jpeg_rgb();
        *w = jw; *h = jh;
        return 1;
    }
    return fail_i("broken JPEG");
}

/* ================= GIF =================
   Точки — номера цветов из таблицы (до 256 цветов), сжатые LZW:
   каждый код — это "строка, которая уже была, плюс одна точка".
   Показываем первый кадр (у анимированных GIF кадров много). */
static u16 lzw_prefix[4096];
static u8  lzw_suffix[4096], lzw_stack[4097];

/* cb — для анимации: после каждого кадра cb(W, H, задержка в сотых секунды);
   cb вернул 0 — хватит. Без cb — только первый кадр. */
static int gif_frames(const u8 *d, int n, int *w, int *h, int (*cb)(int w, int h, int delay));
static int decode_gif(const u8 *d, int n, int *w, int *h) { return gif_frames(d, n, w, h, 0); }

static int gif_frames(const u8 *d, int n, int *w, int *h, int (*cb)(int w, int h, int delay))
{
    if (n < 13) return fail_i("broken GIF");
    int W = d[6] | d[7] << 8, H = d[8] | d[9] << 8, flags = d[10], pos = 13;
    if (!W || !H) return fail_i("broken GIF");
    if (W > 4096 || H > 4096 || (u32)W * H > MAX_PIXELS) return fail_i("picture is too big");
    const u8 *gct = 0;
    if (flags & 0x80) { gct = d + 13; pos += 3 * (2 << (flags & 7)); }
    int transp = -1, delay = 10, dispose = 0, frames = 0;
    int pdisp = 0, prx = 0, pry = 0, prw = 0, prh = 0;                   /* как убрать прошлый кадр */
    memset(IMG_RGB, 255, W * H * 3);                                     /* прозрачное — белым */
    while (pos < n) {
        int b = d[pos++];
        if (b == 0x21) {                                                 /* расширение */
            if (pos >= n) break;
            int label = d[pos++];
            if (label == 0xF9 && pos + 4 < n && d[pos] >= 4) {          /* как показывать следующий кадр */
                if (d[pos + 1] & 1) transp = d[pos + 4];
                dispose = (d[pos + 1] >> 2) & 7;
                delay = d[pos + 2] | d[pos + 3] << 8;
            }
            while (pos < n && d[pos]) pos += d[pos] + 1;
            pos++;
        } else if (b == 0x2C) {                                          /* кадр */
            if (pos + 10 > n) break;
            int ix = d[pos] | d[pos + 1] << 8, iy = d[pos + 2] | d[pos + 3] << 8;
            int iw = d[pos + 4] | d[pos + 5] << 8, ih = d[pos + 6] | d[pos + 7] << 8, fl = d[pos + 8];
            pos += 9;
            if ((pdisp == 2 || pdisp == 3) && prx < W)                                /* прошлый кадр — стереть до фона */
                for (int yy = pry; yy < pry + prh && yy < H; yy++)
                    memset(IMG_RGB + (yy * W + prx) * 3, 255, (prx + prw > W ? W - prx : prw) * 3);
            const u8 *ct = gct;
            if (fl & 0x80) { ct = d + pos; pos += 3 * (2 << (fl & 7)); }
            if (!ct || pos >= n) return fail_i("broken GIF");
            int minsize = d[pos++];
            if (minsize < 2 || minsize > 8) return fail_i("broken GIF");
            u8 *buf = IMG_WORK;                                          /* кусочки данных — подряд */
            int blen = 0;
            while (pos < n && d[pos]) {
                int l = d[pos];
                if (pos + 1 + l > n || blen + l > 0x400000) break;
                memcpy(buf + blen, d + pos + 1, l);
                blen += l; pos += l + 1;
            }
            u8 *idx = IMG_WORK + 0x400000;
            int total = iw * ih, outn = 0;
            if ((u32)total > MAX_PIXELS) return fail_i("picture is too big");
            int clear = 1 << minsize, eoi = clear + 1, size = minsize + 1, next = clear + 2, old = -1, first = 0;
            for (int i = 0; i < clear; i++) { lzw_prefix[i] = 0; lzw_suffix[i] = (u8)i; }
            u32 acc = 0; int nb = 0, bp = 0;
            while (outn < total) {
                while (nb < size && bp < blen) { acc |= (u32)buf[bp++] << nb; nb += 8; }
                if (nb < size) break;
                int code = acc & ((1 << size) - 1);
                acc >>= size; nb -= size;
                if (code == clear) { size = minsize + 1; next = clear + 2; old = -1; continue; }
                if (code == eoi) break;
                if (old < 0) {
                    if (code >= clear) break;
                    idx[outn++] = (u8)code; first = code; old = code;
                    continue;
                }
                int in = code, sp = 0;
                if (code >= next) { if (code > next) break; lzw_stack[sp++] = (u8)first; code = old; }
                while (code >= clear && sp < 4096) { lzw_stack[sp++] = lzw_suffix[code]; code = lzw_prefix[code]; }
                first = code;
                lzw_stack[sp++] = (u8)first;
                while (sp && outn < total) idx[outn++] = lzw_stack[--sp];
                if (next < 4096) {
                    lzw_prefix[next] = (u16)old; lzw_suffix[next] = (u8)first; next++;
                    if (next == (1 << size) && size < 12) size++;
                }
                old = in;
            }
            const u8 *ctend = d + n;
            int interlace = fl & 0x40, row = 0, pass = 0;
            static const int istart[4] = { 0, 4, 2, 1 }, istep[4] = { 8, 8, 4, 2 };
            for (int r = 0; r < ih; r++) {
                int y = r;
                if (interlace) {                                         /* строки через 8, 4, 2... */
                    while (pass < 4 && row >= ih) { pass++; if (pass < 4) row = istart[pass]; }
                    y = row;
                    row += istep[pass];
                }
                if (iy + y >= H) continue;
                for (int x = 0; x < iw && ix + x < W; x++) {
                    int k = r * iw + x;
                    if (k >= outn) break;
                    int c = idx[k];
                    if (c == transp || ct + c * 3 + 3 > ctend) continue;
                    u8 *o = IMG_RGB + ((iy + y) * W + ix + x) * 3;
                    o[0] = ct[c * 3]; o[1] = ct[c * 3 + 1]; o[2] = ct[c * 3 + 2];
                }
            }
            *w = W; *h = H;
            frames++;
            if (!cb) return 1;
            if (!cb(W, H, delay)) return 1;
            pdisp = dispose; prx = ix; pry = iy; prw = iw; prh = ih;
            transp = -1; delay = 10; dispose = 0;
            while (pos < n && d[pos]) pos += d[pos] + 1;                 /* хвост данных кадра */
            pos++;
            continue;
        } else break;                                                    /* 0x3B — конец */
    }
    if (frames) return 1;
    return fail_i("broken GIF");
}

/* Все кадры GIF: после каждого cb(rgb, w, h, задержка). Кадров или 0 */
static int (*user_cb)(const u8 *rgb, int w, int h, int delay);
static int nframes;
static int frame_cb(int w, int h, int delay) { nframes++; return user_cb(IMG_RGB, w, h, delay); }
int image_gif_frames(const u8 *data, int len, int (*cb)(const u8 *rgb, int w, int h, int delay), const char **err)
{
    int w, h;
    img_err = "broken GIF";
    user_cb = cb; nframes = 0;
    if (len < 6 || memcmp(data, "GIF8", 4) || !gif_frames(data, len, &w, &h, frame_cb)) { *err = img_err; return 0; }
    return nframes;
}

int svg_decode(const u8 *data, int len, u8 **rgb, int *pw, int *ph, const char **err);   /* svg.c */
int webp_decode(const u8 *data, int len, u8 **rgb, int *w, int *h, const char **err); /* webp.c */
/* (4.7) BMP: раньше его разбирал только Просмотр (до 256x192 и прямо в ядре), теперь — вместе со всеми, в коробке.
   Без сжатия: 1, 4, 8, 16, 24, 32 бита на точку; битовые маски — обычные (5-5-5, 5-6-5, 8-8-8) */
static int decode_bmp(const u8 *d, int len, int *pw, int *ph)
{
    #define L16(o) (d[o] | d[(o) + 1] << 8)
    #define L32(o) (d[o] | d[(o) + 1] << 8 | d[(o) + 2] << 16 | (u32)d[(o) + 3] << 24)
    if (len < 54) return fail_i("BMP: the file is too short");
    u32 off = L32(10), hs = L32(14), comp = L32(30), ncol = L32(46);
    int w = (int)L32(18), h = (int)L32(22), bpp = L16(28), up = h > 0;
    if (w < 1 || w > 16384 || h == 0 || h < -16384 || h > 16384) return fail_i("BMP: bad size");
    if (h < 0) h = -h;
    if (w * h > MAX_PIXELS) return fail_i("the picture is too big");
    if (hs < 40 || hs > (u32)len - 14 || (comp != 0 && !(comp == 3 && (bpp == 16 || bpp == 32))) ||
        (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)) return fail_i("this kind of BMP is not supported");
    int row = (w * bpp + 31) / 32 * 4, g6 = 0;
    if (off > (u32)len || (u32)row * h > (u32)len - off) return fail_i("BMP: the file is cut off");
    if (comp == 3 && bpp == 16 && len >= 62) g6 = L32(58) == 0x7E0;
    const u8 *pal = d + 14 + hs;
    if (bpp <= 8) { if (!ncol || ncol > 1u << bpp) ncol = 1u << bpp; if (ncol * 4 > (u32)len - 14 - hs) return fail_i("BMP: no palette"); }
    u8 *o = IMG_RGB;
    for (int y = 0; y < h; y++) {
        const u8 *p = d + off + (up ? h - 1 - y : y) * row;
        for (int x = 0; x < w; x++, o += 3) {
            if (bpp <= 8) {
                u32 i = p[x * bpp / 8] >> (8 - bpp - x * bpp % 8) & ((1 << bpp) - 1);
                const u8 *c = pal + (i < ncol ? i : 0) * 4;
                o[0] = c[2]; o[1] = c[1]; o[2] = c[0];
            } else if (bpp == 16) {
                int v = p[x * 2] | p[x * 2 + 1] << 8, r = v >> (g6 ? 11 : 10) & 31, b = v & 31, g = g6 ? v >> 5 & 63 : (v >> 5 & 31) * 63 / 31;
                o[0] = r * 255 / 31; o[1] = g * 255 / 63; o[2] = b * 255 / 31;
            } else { const u8 *c = p + x * (bpp / 8); o[0] = c[2]; o[1] = c[1]; o[2] = c[0]; }
        }
    }
    *pw = w; *ph = h;
    return 1;
}

static int svg_like(const u8 *d, int len)                   /* текст, и в начале есть "<svg" */
{
    int i = 0;
    if (len > 3 && d[0] == 0xEF && d[1] == 0xBB) i = 3;
    while (i < len && (d[i] == ' ' || d[i] == '\n' || d[i] == '\r' || d[i] == '\t')) i++;
    if (i >= len || d[i] != '<') return 0;
    for (int k = i; k + 4 < len && k < 4096; k++) if (!memcmp(d + k, "<svg", 4)) return 1;
    return 0;
}

/* Распаковать PNG или JPEG. 1 — получилось: *rgb, *w, *h; 0 — ошибка (*err) */
int image_decode(const u8 *data, int len, u8 **rgb, int *w, int *h, const char **err)
{
    int ok;
    img_err = "unknown picture format";
    if (len >= 8 && data[0] == 0x89 && !memcmp(data + 1, "PNG", 3)) ok = decode_png(data, len, w, h);
    else if (len >= 4 && data[0] == 0xFF && data[1] == 0xD8) ok = decode_jpeg(data, len, w, h);
    else if (len >= 6 && !memcmp(data, "GIF8", 4)) ok = decode_gif(data, len, w, h);
    else if (len >= 54 && data[0] == 'B' && data[1] == 'M' && !memcmp(data + 6, "\0\0\0\0", 4)) ok = decode_bmp(data, len, w, h);
    else if (svg_like(data, len)) { int r = svg_decode(data, len, rgb, w, h, err); return r; }   /* SVG — svg.c */
    else if (len >= 16 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4)) return webp_decode(data, len, rgb, w, h, err);   /* webp.c */
    else ok = 0;
    *rgb = IMG_RGB;
    *err = img_err;
    return ok;
}
