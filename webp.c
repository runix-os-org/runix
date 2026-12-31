/* ============================================================
   webp.c — картинки WebP со сжатием с потерями (кодек VP8, RFC 6386).

   Картинка разбита на квадраты 16x16 ("макроблоки"). Для каждого:
     1. угадываем точки по соседям сверху и слева ("предсказание":
        целиком 16x16 или шестнадцатью квадратиками 4x4);
     2. добавляем поправку: она записана как частоты (коэффициенты)
        и превращается в точки обратным преобразованием;
     3. цвет хранится как яркость Y и два оттенка U, V (вдвое реже).
   Все числа в файле записаны "арифметическим кодом": каждый бит
   читается с известной вероятностью (функция get_bit).
   Сглаживание границ квадратов (loop filter) пропускаем.
   WebP без потерь (VP8L) — в webpl.c.
   ============================================================ */
#include "runix.h"

#ifndef WEBP_RGB
#define WEBP_RGB   ((u8 *)0xC00000)         /* как IMG_RGB */
#define WEBP_WORK  ((u8 *)0x1400000)        /* как IMG_WORK */
#endif

#include "webp_tab.inc"

static const u8 kZigzag[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };
static const u8 kBands[17] = { 0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7, 0 };
static const u8 kCat3[] = { 173, 148, 140, 0 }, kCat4[] = { 176, 155, 140, 135, 0 }, kCat5[] = { 180, 157, 141, 134, 130, 0 };
static const u8 kCat6[] = { 254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 0 };
static const u8 *const kCat3456[] = { kCat3, kCat4, kCat5, kCat6 };

/* ---------- чтение битов с вероятностью (RFC 6386, глава 7) ---------- */
struct bitr { const u8 *p, *end; u32 value; int range, count; };
static void br_init(struct bitr *b, const u8 *p, int n)
{
    b->p = p; b->end = p + n; b->range = 255; b->count = 0;
    b->value = 0;
    for (int i = 0; i < 2; i++) b->value = (b->value << 8) | (b->p < b->end ? *b->p++ : 0);
}
static int get_bit(struct bitr *b, int prob)
{
    u32 split = 1 + (((b->range - 1) * prob) >> 8);
    u32 big = split << 8;
    int bit;
    if (b->value >= big) { bit = 1; b->range -= split; b->value -= big; }
    else { bit = 0; b->range = split; }
    while (b->range < 128) {
        b->value <<= 1;
        b->range <<= 1;
        if (++b->count == 8) { b->count = 0; b->value |= b->p < b->end ? *b->p++ : 0; }
    }
    return bit;
}
static int get_val(struct bitr *b, int n) { int v = 0; while (n--) v = (v << 1) | get_bit(b, 128); return v; }
static int get_sval(struct bitr *b, int n) { int v = get_val(b, n); return get_bit(b, 128) ? -v : v; }

/* ---------- состояние декодера ---------- */
#define BPS 32
#define Y_OFF (BPS * 1 + 8)
#define U_OFF (Y_OFF + BPS * 16 + BPS)
#define V_OFF (U_OFF + 16)
#define MAXMBW 256                          /* до 4096 точек в ширину */

static u8 bands[4][8][3][11];
static int use_seg, upd_map, abs_delta, seg_q[4], seg_prob[3], skip_on, skip_p, nparts;
static int dq[4][3][2];                      /* [сегмент][y1, y2, uv][dc, ac] */
static struct bitr br, parts[8];
static u8 intra_t[MAXMBW * 4], intra_l[4];
static u8 top_y[MAXMBW][16], top_u[MAXMBW][8], top_v[MAXMBW][8];
static struct { u8 nz, nz_dc; } mbi[MAXMBW + 1];   /* [0] — левый сосед первого */
static u8 yuv[BPS * 17 + BPS * 9];
static short coeffs[384];
static u8 imodes[16], uvmode, is4x4;
static int mbw, mbh;
static u32 nzy, nzuv;

static int clip255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* ---------- коэффициенты ---------- */
static int large_value(struct bitr *b, const u8 *p)
{
    int v;
    if (!get_bit(b, p[3])) v = !get_bit(b, p[4]) ? 2 : 3 + get_bit(b, p[5]);
    else if (!get_bit(b, p[6])) {
        if (!get_bit(b, p[7])) v = 5 + get_bit(b, 159);
        else { v = 7 + 2 * get_bit(b, 165); v += get_bit(b, 145); }
    } else {
        int bit1 = get_bit(b, p[8]), bit0 = get_bit(b, p[9 + bit1]), cat = 2 * bit1 + bit0;
        v = 0;
        for (const u8 *t = kCat3456[cat]; *t; t++) v += v + get_bit(b, *t);
        v += 3 + (8 << cat);
    }
    return v;
}
/* номер последнего ненулевого + 1 */
static int get_coeffs(struct bitr *b, int type, int ctx, const int *q, int n, short *out)
{
    const u8 *p = bands[type][kBands[n]][ctx];
    for (; n < 16; n++) {
        if (!get_bit(b, p[0])) return n;
        while (!get_bit(b, p[1])) {
            n++;
            if (n == 16) return 16;
            p = bands[type][kBands[n]][0];
        }
        int v;
        const u8 (*nxt)[11] = bands[type][kBands[n + 1]];
        if (!get_bit(b, p[2])) { v = 1; p = nxt[1]; }
        else { v = large_value(b, p); p = nxt[2]; }
        if (get_bit(b, 128)) v = -v;
        out[kZigzag[n]] = v * q[n > 0];
    }
    return 16;
}

static void transform_wht(const short *in, short *out)
{
    int tmp[16];
    for (int i = 0; i < 4; i++) {
        int a0 = in[0 + i] + in[12 + i], a1 = in[4 + i] + in[8 + i], a2 = in[4 + i] - in[8 + i], a3 = in[0 + i] - in[12 + i];
        tmp[0 + i] = a0 + a1; tmp[8 + i] = a0 - a1; tmp[4 + i] = a3 + a2; tmp[12 + i] = a3 - a2;
    }
    for (int i = 0; i < 4; i++) {
        int dc = tmp[0 + i * 4] + 3;
        int a0 = dc + tmp[3 + i * 4], a1 = tmp[1 + i * 4] + tmp[2 + i * 4], a2 = tmp[1 + i * 4] - tmp[2 + i * 4], a3 = dc - tmp[3 + i * 4];
        out[0] = (a0 + a1) >> 3; out[16] = (a3 + a2) >> 3; out[32] = (a0 - a1) >> 3; out[48] = (a3 - a2) >> 3;
        out += 64;
    }
}

static u32 nz_bits(u32 c, int nz, int dc_nz) { c <<= 2; c |= nz > 3 ? 3 : nz > 1 ? 2 : dc_nz; return c; }

/* поправки одного макроблока; 1 — если всё нули */
static int parse_residuals(int mbx, struct bitr *tb, int seg)
{
    short *dst = coeffs;
    memset(coeffs, 0, sizeof(coeffs));
    int first, actype;
    const int (*q)[2] = dq[seg];
    if (!is4x4) {
        short dc[16];
        memset(dc, 0, sizeof(dc));
        int ctx = mbi[mbx + 1].nz_dc + mbi[0].nz_dc;
        int nz = get_coeffs(tb, 1, ctx, q[1], 0, dc);
        mbi[mbx + 1].nz_dc = mbi[0].nz_dc = nz > 0;
        if (nz > 1) transform_wht(dc, dst);
        else { int dc0 = (dc[0] + 3) >> 3; for (int i = 0; i < 256; i += 16) dst[i] = dc0; }
        first = 1; actype = 0;
    } else { first = 0; actype = 3; }
    u32 tnz = mbi[mbx + 1].nz & 0x0f, lnz = mbi[0].nz & 0x0f;
    u32 ny = 0, nuv = 0;
    for (int y = 0; y < 4; y++) {
        int l = lnz & 1;
        u32 c = 0;
        for (int x = 0; x < 4; x++) {
            int ctx = l + (tnz & 1);
            int nz = get_coeffs(tb, actype, ctx, q[0], first, dst);
            l = nz > first;
            tnz = (tnz >> 1) | (l << 7);
            c = nz_bits(c, nz, dst[0] != 0);
            dst += 16;
        }
        tnz >>= 4;
        lnz = (lnz >> 1) | (l << 7);
        ny = (ny << 8) | c;
    }
    u32 out_t = tnz, out_l = lnz >> 4;
    for (int ch = 0; ch < 4; ch += 2) {
        u32 c = 0;
        tnz = mbi[mbx + 1].nz >> (4 + ch);
        lnz = mbi[0].nz >> (4 + ch);
        for (int y = 0; y < 2; y++) {
            int l = lnz & 1;
            for (int x = 0; x < 2; x++) {
                int ctx = l + (tnz & 1);
                int nz = get_coeffs(tb, 2, ctx, q[2], 0, dst);
                l = nz > 0;
                tnz = (tnz >> 1) | (l << 3);
                c = nz_bits(c, nz, dst[0] != 0);
                dst += 16;
            }
            tnz >>= 2;
            lnz = (lnz >> 1) | (l << 5);
        }
        nuv |= c << (4 * ch);
        out_t |= (tnz << 4) << ch;
        out_l |= (lnz & 0xf0) << ch;
    }
    mbi[mbx + 1].nz = out_t;
    mbi[0].nz = out_l;
    nzy = ny; nzuv = nuv;
    return !(ny | nuv);
}

/* ---------- предсказание и обратное преобразование ---------- */
#define MUL1(a) ((((a) * 20091) >> 16) + (a))
#define MUL2(a) (((a) * 35468) >> 16)
#define STORE(x, y, v) dst[(x) + (y) * BPS] = clip255(dst[(x) + (y) * BPS] + ((v) >> 3))
static void transform_one(const short *in, u8 *dst)
{
    int C[16], *tmp = C;
    for (int i = 0; i < 4; i++) {
        int a = in[0] + in[8], b = in[0] - in[8];
        int c = MUL2(in[4]) - MUL1(in[12]), d = MUL1(in[4]) + MUL2(in[12]);
        tmp[0] = a + d; tmp[1] = b + c; tmp[2] = b - c; tmp[3] = a - d;
        tmp += 4; in++;
    }
    tmp = C;
    for (int i = 0; i < 4; i++) {
        int dc = tmp[0] + 4;
        int a = dc + tmp[8], b = dc - tmp[8];
        int c = MUL2(tmp[4]) - MUL1(tmp[12]), d = MUL1(tmp[4]) + MUL2(tmp[12]);
        STORE(0, 0, a + d); STORE(1, 0, b + c); STORE(2, 0, b - c); STORE(3, 0, a - d);
        tmp++; dst += BPS;
    }
}
static void transform_dc(const short *in, u8 *dst)
{
    int DC = in[0] + 4;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) STORE(i, j, DC);
}
static void do_transform(u32 bits, const short *src, u8 *dst)
{
    switch (bits >> 30) {
    case 3: case 2: transform_one(src, dst); break;
    case 1: transform_dc(src, dst); break;
    }
}
static void do_uv(u32 bits, const short *src, u8 *dst)
{
    if (!(bits & 0xff)) return;
    if (bits & 0xaa) {
        transform_one(src, dst); transform_one(src + 16, dst + 4);
        transform_one(src + 32, dst + 4 * BPS); transform_one(src + 48, dst + 4 * BPS + 4);
    } else {
        if (src[0]) transform_dc(src, dst);
        if (src[16]) transform_dc(src + 16, dst + 4);
        if (src[32]) transform_dc(src + 32, dst + 4 * BPS);
        if (src[48]) transform_dc(src + 48, dst + 4 * BPS + 4);
    }
}

static void true_motion(u8 *dst, int size)
{
    const u8 *top = dst - BPS;
    int tl = top[-1];
    for (int y = 0; y < size; y++) {
        int l = dst[-1];
        for (int x = 0; x < size; x++) dst[x] = clip255(top[x] + l - tl);
        dst += BPS;
    }
}
static void fill(u8 *dst, int size, int v) { for (int j = 0; j < size; j++) memset(dst + j * BPS, v, size); }
/* 16x16 и 8x8: mode 0 DC, 1 TM, 2 V, 3 H, 4 DC без верха, 5 DC без левого, 6 DC без обоих */
static void pred_big(u8 *dst, int size, int mode)
{
    int sh = size == 16 ? 4 : 3, dc = 0;
    switch (mode) {
    case 0: for (int j = 0; j < size; j++) dc += dst[-1 + j * BPS] + dst[j - BPS]; fill(dst, size, (dc + size) >> (sh + 1)); break;
    case 1: true_motion(dst, size); break;
    case 2: for (int j = 0; j < size; j++) memcpy(dst + j * BPS, dst - BPS, size); break;
    case 3: for (int j = 0; j < size; j++) memset(dst + j * BPS, dst[-1 + j * BPS], size); break;
    case 4: for (int j = 0; j < size; j++) dc += dst[-1 + j * BPS]; fill(dst, size, (dc + size / 2) >> sh); break;
    case 5: for (int j = 0; j < size; j++) dc += dst[j - BPS]; fill(dst, size, (dc + size / 2) >> sh); break;
    default: fill(dst, size, 0x80); break;
    }
}
#define AVG3(a, b, c) (((a) + 2 * (b) + (c) + 2) >> 2)
#define AVG2(a, b) (((a) + (b) + 1) >> 1)
#define DST(x, y) dst[(x) + (y) * BPS]
static void pred4(u8 *dst, int mode)
{
    const u8 *t = dst - BPS;
    int I = dst[-1], J = dst[-1 + BPS], K = dst[-1 + 2 * BPS], L = dst[-1 + 3 * BPS], X = t[-1];
    int A = t[0], B = t[1], C = t[2], D = t[3], E = t[4], F = t[5], G = t[6], Hh = t[7];
    switch (mode) {
    case 0: { int dc = 4; for (int i = 0; i < 4; i++) dc += t[i] + dst[-1 + i * BPS]; dc >>= 3; for (int i = 0; i < 4; i++) memset(dst + i * BPS, dc, 4); break; }
    case 1: true_motion(dst, 4); break;
    case 2: { u8 v[4] = { AVG3(X, A, B), AVG3(A, B, C), AVG3(B, C, D), AVG3(C, D, E) }; for (int i = 0; i < 4; i++) memcpy(dst + i * BPS, v, 4); break; }
    case 3: {
        int a = AVG3(X, I, J), b = AVG3(I, J, K), c = AVG3(J, K, L), d = AVG3(K, L, L);
        memset(dst, a, 4); memset(dst + BPS, b, 4); memset(dst + 2 * BPS, c, 4); memset(dst + 3 * BPS, d, 4); break; }
    case 4:
        DST(0, 3) = AVG3(J, K, L);
        DST(1, 3) = DST(0, 2) = AVG3(I, J, K);
        DST(2, 3) = DST(1, 2) = DST(0, 1) = AVG3(X, I, J);
        DST(3, 3) = DST(2, 2) = DST(1, 1) = DST(0, 0) = AVG3(A, X, I);
        DST(3, 2) = DST(2, 1) = DST(1, 0) = AVG3(B, A, X);
        DST(3, 1) = DST(2, 0) = AVG3(C, B, A);
        DST(3, 0) = AVG3(D, C, B);
        break;
    case 5:
        DST(0, 0) = DST(1, 2) = AVG2(X, A);
        DST(1, 0) = DST(2, 2) = AVG2(A, B);
        DST(2, 0) = DST(3, 2) = AVG2(B, C);
        DST(3, 0) = AVG2(C, D);
        DST(0, 3) = AVG3(K, J, I);
        DST(0, 2) = AVG3(J, I, X);
        DST(0, 1) = DST(1, 3) = AVG3(I, X, A);
        DST(1, 1) = DST(2, 3) = AVG3(X, A, B);
        DST(2, 1) = DST(3, 3) = AVG3(A, B, C);
        DST(3, 1) = AVG3(B, C, D);
        break;
    case 6:
        DST(0, 0) = AVG3(A, B, C);
        DST(1, 0) = DST(0, 1) = AVG3(B, C, D);
        DST(2, 0) = DST(1, 1) = DST(0, 2) = AVG3(C, D, E);
        DST(3, 0) = DST(2, 1) = DST(1, 2) = DST(0, 3) = AVG3(D, E, F);
        DST(3, 1) = DST(2, 2) = DST(1, 3) = AVG3(E, F, G);
        DST(3, 2) = DST(2, 3) = AVG3(F, G, Hh);
        DST(3, 3) = AVG3(G, Hh, Hh);
        break;
    case 7:
        DST(0, 0) = AVG2(A, B);
        DST(1, 0) = DST(0, 2) = AVG2(B, C);
        DST(2, 0) = DST(1, 2) = AVG2(C, D);
        DST(3, 0) = DST(2, 2) = AVG2(D, E);
        DST(0, 1) = AVG3(A, B, C);
        DST(1, 1) = DST(0, 3) = AVG3(B, C, D);
        DST(2, 1) = DST(1, 3) = AVG3(C, D, E);
        DST(3, 1) = DST(2, 3) = AVG3(D, E, F);
        DST(3, 2) = AVG3(E, F, G);
        DST(3, 3) = AVG3(F, G, Hh);
        break;
    case 8:
        DST(0, 0) = DST(2, 1) = AVG2(I, X);
        DST(0, 1) = DST(2, 2) = AVG2(J, I);
        DST(0, 2) = DST(2, 3) = AVG2(K, J);
        DST(0, 3) = AVG2(L, K);
        DST(3, 0) = AVG3(A, B, C);
        DST(2, 0) = AVG3(X, A, B);
        DST(1, 0) = DST(3, 1) = AVG3(I, X, A);
        DST(1, 1) = DST(3, 2) = AVG3(J, I, X);
        DST(1, 2) = DST(3, 3) = AVG3(K, J, I);
        DST(1, 3) = AVG3(L, K, J);
        break;
    default:
        DST(0, 0) = AVG2(I, J);
        DST(2, 0) = DST(0, 1) = AVG2(J, K);
        DST(2, 1) = DST(0, 2) = AVG2(K, L);
        DST(1, 0) = AVG3(I, J, K);
        DST(3, 0) = DST(1, 1) = AVG3(J, K, L);
        DST(3, 1) = DST(1, 2) = AVG3(K, L, L);
        DST(3, 2) = DST(2, 2) = DST(0, 3) = DST(1, 3) = DST(2, 3) = DST(3, 3) = L;
        break;
    }
}
static int check_mode(int mbx, int mby, int mode)
{
    if (mode != 0) return mode;
    if (mbx == 0) return mby == 0 ? 6 : 5;
    return mby == 0 ? 4 : 0;
}

/* режимы предсказания одного макроблока (из первой части файла) */
static void parse_modes(int mbx, int *seg, int *skip)
{
    u8 *top = intra_t + 4 * mbx;
    *seg = 0;
    if (upd_map) *seg = !get_bit(&br, seg_prob[0]) ? get_bit(&br, seg_prob[1]) : get_bit(&br, seg_prob[2]) + 2;
    *skip = skip_on ? get_bit(&br, skip_p) : 0;
    is4x4 = !get_bit(&br, 145);
    if (!is4x4) {
        int ymode = get_bit(&br, 156) ? (get_bit(&br, 128) ? 1 : 3) : (get_bit(&br, 163) ? 2 : 0);
        imodes[0] = ymode;
        memset(top, ymode, 4);
        memset(intra_l, ymode, 4);
    } else {
        u8 *modes = imodes;
        for (int y = 0; y < 4; y++) {
            int ymode = intra_l[y];
            for (int x = 0; x < 4; x++) {
                const u8 *prob = kBModesProba[top[x]][ymode];
                ymode = !get_bit(&br, prob[0]) ? 0 : !get_bit(&br, prob[1]) ? 1 : !get_bit(&br, prob[2]) ? 2 :
                        !get_bit(&br, prob[3]) ? (!get_bit(&br, prob[4]) ? 3 : (!get_bit(&br, prob[5]) ? 4 : 5)) :
                        (!get_bit(&br, prob[6]) ? 6 : (!get_bit(&br, prob[7]) ? 7 : (!get_bit(&br, prob[8]) ? 8 : 9)));
                top[x] = ymode;
            }
            memcpy(modes, top, 4);
            modes += 4;
            intra_l[y] = ymode;
        }
    }
    uvmode = !get_bit(&br, 142) ? 0 : !get_bit(&br, 114) ? 2 : get_bit(&br, 183) ? 1 : 3;
}

static const u16 kScan[16] = {
    0 + 0 * BPS, 4 + 0 * BPS, 8 + 0 * BPS, 12 + 0 * BPS, 0 + 4 * BPS, 4 + 4 * BPS, 8 + 4 * BPS, 12 + 4 * BPS,
    0 + 8 * BPS, 4 + 8 * BPS, 8 + 8 * BPS, 12 + 8 * BPS, 0 + 12 * BPS, 4 + 12 * BPS, 8 + 12 * BPS, 12 + 12 * BPS };

/* кадр VP8 (data — после "VP8 " и длины) -> RGB */
static int vp8_decode(const u8 *d, int n, int *pw, int *ph, const char **err)
{
    if (n < 10) { *err = "WebP: too short"; return 0; }
    u32 bits = d[0] | d[1] << 8 | d[2] << 16;
    if (bits & 1) { *err = "WebP: not a key frame"; return 0; }
    int plen = bits >> 5;
    if (d[3] != 0x9d || d[4] != 0x01 || d[5] != 0x2a) { *err = "WebP: bad VP8 header"; return 0; }
    int w = (d[6] | d[7] << 8) & 0x3fff, h = (d[8] | d[9] << 8) & 0x3fff;
    d += 10; n -= 10;
    if (w < 1 || h < 1 || plen > n) { *err = "WebP: bad size"; return 0; }
    mbw = (w + 15) >> 4; mbh = (h + 15) >> 4;
    if (mbw > MAXMBW || (long long)w * h * 3 > 0x800000 || mbw * 16 * mbh * 16 * 3 / 2 > 0x700000) { *err = "WebP: picture is too big"; return 0; }
    br_init(&br, d, plen);
    get_bit(&br, 128); get_bit(&br, 128);                  /* цветовое пространство, обрезка */
    use_seg = get_bit(&br, 128); upd_map = 0;
    seg_prob[0] = seg_prob[1] = seg_prob[2] = 255;
    for (int s = 0; s < 4; s++) seg_q[s] = 0;
    if (use_seg) {
        upd_map = get_bit(&br, 128);
        if (get_bit(&br, 128)) {
            abs_delta = get_bit(&br, 128);
            for (int s = 0; s < 4; s++) seg_q[s] = get_bit(&br, 128) ? get_sval(&br, 7) : 0;
            for (int s = 0; s < 4; s++) if (get_bit(&br, 128)) get_sval(&br, 6);
        }
        if (upd_map) for (int s = 0; s < 3; s++) seg_prob[s] = get_bit(&br, 128) ? get_val(&br, 8) : 255;
    }
    get_bit(&br, 128); get_val(&br, 6); get_val(&br, 3);   /* фильтр: тип, сила, резкость — не используем */
    if (get_bit(&br, 128) && get_bit(&br, 128)) for (int i = 0; i < 8; i++) if (get_bit(&br, 128)) get_sval(&br, 6);
    /* части с коэффициентами */
    const u8 *buf = d + plen;
    int left = n - plen;
    nparts = 1 << get_val(&br, 2);
    if (left < 3 * (nparts - 1)) { *err = "WebP: cut off"; return 0; }
    const u8 *ps = buf + 3 * (nparts - 1);
    int sl = left - 3 * (nparts - 1);
    for (int p = 0; p < nparts - 1; p++) {
        int sz = buf[p * 3] | buf[p * 3 + 1] << 8 | buf[p * 3 + 2] << 16;
        if (sz > sl) sz = sl;
        br_init(&parts[p], ps, sz);
        ps += sz; sl -= sz;
    }
    br_init(&parts[nparts - 1], ps, sl);
    /* квантование */
    int base = get_val(&br, 7);
    int dy1 = get_bit(&br, 128) ? get_sval(&br, 4) : 0, dy2dc = get_bit(&br, 128) ? get_sval(&br, 4) : 0;
    int dy2ac = get_bit(&br, 128) ? get_sval(&br, 4) : 0, duvdc = get_bit(&br, 128) ? get_sval(&br, 4) : 0;
    int duvac = get_bit(&br, 128) ? get_sval(&br, 4) : 0;
    for (int s = 0; s < 4; s++) {
        int q = use_seg ? seg_q[s] + (abs_delta ? 0 : base) : base;
        #define CL(v, m) ((v) < 0 ? 0 : (v) > (m) ? (m) : (v))
        dq[s][0][0] = kDcTable[CL(q + dy1, 127)];
        dq[s][0][1] = kAcTable[CL(q, 127)];
        dq[s][1][0] = kDcTable[CL(q + dy2dc, 127)] * 2;
        dq[s][1][1] = kAcTable[CL(q + dy2ac, 127)] * 101581 >> 16;
        if (dq[s][1][1] < 8) dq[s][1][1] = 8;
        dq[s][2][0] = kDcTable[CL(q + duvdc, 117)];
        dq[s][2][1] = kAcTable[CL(q + duvac, 127)];
    }
    get_bit(&br, 128);                                       /* update_proba */
    for (int t = 0; t < 4; t++) for (int b = 0; b < 8; b++) for (int c = 0; c < 3; c++) for (int p = 0; p < 11; p++)
        bands[t][b][c][p] = get_bit(&br, CoeffsUpdateProba[t][b][c][p]) ? get_val(&br, 8) : CoeffsProba0[t][b][c][p];
    skip_on = get_bit(&br, 128);
    if (skip_on) skip_p = get_val(&br, 8);
    /* плоскости Y, U, V */
    int yw = mbw * 16, uvw = mbw * 8;
    u8 *Y = WEBP_WORK, *U = Y + yw * mbh * 16, *V = U + uvw * mbh * 8;
    memset(intra_t, 0, mbw * 4);
    memset(mbi, 0, sizeof(mbi));
    u8 *yd = yuv + Y_OFF, *ud = yuv + U_OFF, *vd = yuv + V_OFF;
    for (int mby = 0; mby < mbh; mby++) {
        struct bitr *tb = &parts[mby & (nparts - 1)];
        memset(intra_l, 0, 4);
        mbi[0].nz = mbi[0].nz_dc = 0;
        for (int j = 0; j < 16; j++) yd[j * BPS - 1] = 129;
        for (int j = 0; j < 8; j++) { ud[j * BPS - 1] = 129; vd[j * BPS - 1] = 129; }
        if (mby > 0) yd[-1 - BPS] = ud[-1 - BPS] = vd[-1 - BPS] = 129;
        else { memset(yd - BPS - 1, 127, 16 + 4 + 1); memset(ud - BPS - 1, 127, 9); memset(vd - BPS - 1, 127, 9); }
        for (int mbx = 0; mbx < mbw; mbx++) {
            int seg, skip;
            parse_modes(mbx, &seg, &skip);
            if (!skip) parse_residuals(mbx, tb, seg);
            else {
                mbi[0].nz = mbi[mbx + 1].nz = 0;
                if (!is4x4) mbi[0].nz_dc = mbi[mbx + 1].nz_dc = 0;
                nzy = nzuv = 0;
                memset(coeffs, 0, sizeof(coeffs));
            }
            if (mbx > 0) {                                  /* левые точки — от прошлого макроблока */
                for (int j = -1; j < 16; j++) memcpy(yd + j * BPS - 4, yd + j * BPS + 12, 4);
                for (int j = -1; j < 8; j++) { memcpy(ud + j * BPS - 4, ud + j * BPS + 4, 4); memcpy(vd + j * BPS - 4, vd + j * BPS + 4, 4); }
            }
            if (mby > 0) { memcpy(yd - BPS, top_y[mbx], 16); memcpy(ud - BPS, top_u[mbx], 8); memcpy(vd - BPS, top_v[mbx], 8); }
            u32 bitsy = nzy;
            if (is4x4) {
                u8 *tr = yd - BPS + 16;
                if (mby > 0) { if (mbx >= mbw - 1) memset(tr, top_y[mbx][15], 4); else memcpy(tr, top_y[mbx + 1], 4); }
                memcpy(tr + BPS * 4, tr, 4); memcpy(tr + BPS * 8, tr, 4); memcpy(tr + BPS * 12, tr, 4);
                for (int k = 0; k < 16; k++, bitsy <<= 2) {
                    u8 *dst = yd + kScan[k];
                    pred4(dst, imodes[k]);
                    do_transform(bitsy, coeffs + k * 16, dst);
                }
            } else {
                pred_big(yd, 16, check_mode(mbx, mby, imodes[0]));
                if (bitsy) for (int k = 0; k < 16; k++, bitsy <<= 2) do_transform(bitsy, coeffs + k * 16, yd + kScan[k]);
            }
            int um = check_mode(mbx, mby, uvmode);
            pred_big(ud, 8, um);
            pred_big(vd, 8, um);
            do_uv(nzuv, coeffs + 256, ud);
            do_uv(nzuv >> 8, coeffs + 320, vd);
            if (mby < mbh - 1) { memcpy(top_y[mbx], yd + 15 * BPS, 16); memcpy(top_u[mbx], ud + 7 * BPS, 8); memcpy(top_v[mbx], vd + 7 * BPS, 8); }
            for (int j = 0; j < 16; j++) memcpy(Y + (mby * 16 + j) * yw + mbx * 16, yd + j * BPS, 16);
            for (int j = 0; j < 8; j++) { memcpy(U + (mby * 8 + j) * uvw + mbx * 8, ud + j * BPS, 8); memcpy(V + (mby * 8 + j) * uvw + mbx * 8, vd + j * BPS, 8); }
        }
    }
    /* YUV -> RGB */
    u8 *o = WEBP_RGB;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int yy = Y[y * yw + x] - 16, u = U[(y >> 1) * uvw + (x >> 1)] - 128, v = V[(y >> 1) * uvw + (x >> 1)] - 128;
            *o++ = clip255((298 * yy + 409 * v + 128) >> 8);
            *o++ = clip255((298 * yy - 100 * u - 208 * v + 128) >> 8);
            *o++ = clip255((298 * yy + 516 * u + 128) >> 8);
        }
    *pw = w; *ph = h;
    return 1;
}

int vp8l_decode(const u8 *d, int n, int *pw, int *ph, const char **err);   /* webpl.c */

u8 *vp8l_alpha(const u8 *d, int n, int w, int h);

/* (4.7) прозрачность картинки "с потерями": кусочек ALPH. Прозрачное — на белый фон, как у PNG */
static void apply_alpha(const u8 *a, int n, int w, int h)
{
    if (n < 1) return;
    int comp = a[0] & 3, filt = a[0] >> 2 & 3;
    u8 *p;
    if (comp == 0) { if (n - 1 < w * h) return; p = WEBP_WORK; memcpy(p, a + 1, w * h); }
    else if (comp != 1 || !(p = vp8l_alpha(a + 1, n - 1, w, h))) return;
    for (int y = 0; filt && y < h; y++)                    /* хранится разница с соседом: слева, сверху или наклон */
        for (int x = 0; x < w; x++) {
            u8 *q = p + y * w + x;
            int pr = !x && !y ? 0 : !x ? q[-w] : !y ? q[-1] : filt == 1 ? q[-1] : filt == 2 ? q[-w] : clip255(q[-1] + q[-w] - q[-w - 1]);
            *q += pr;
        }
    u8 *o = WEBP_RGB;
    for (int i = 0; i < w * h; i++, o += 3) for (int k = 0; k < 3; k++) o[k] = (o[k] * p[i] + 255 * (255 - p[i])) / 255;
}

/* файл WebP: "RIFF" размер "WEBP", дальше кусочки: "VP8 " (с потерями), "VP8L" (без потерь), "VP8X" (расширенный) */
int webp_decode(const u8 *data, int len, u8 **rgb, int *w, int *h, const char **err)
{
    *rgb = WEBP_RGB;
    if (len < 20 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WEBP", 4)) { *err = "not a WebP picture"; return 0; }
    const u8 *al = 0; int aln = 0;
    for (int off = 12; off + 8 <= len; ) {
        u32 sz = data[off + 4] | data[off + 5] << 8 | data[off + 6] << 16 | (u32)data[off + 7] << 24;
        const u8 *c = data + off + 8;
        int avail = len - off - 8;
        if (sz > (u32)avail) sz = avail;       /* (4.6) без знака: размер 0xFFFFFFF8 зацикливал браузер */
        if (!memcmp(data + off, "VP8 ", 4)) { int ok = vp8_decode(c, sz, w, h, err); if (ok && al) apply_alpha(al, aln, *w, *h); return ok; }
        if (!memcmp(data + off, "ALPH", 4)) { al = c; aln = sz; }
        if (!memcmp(data + off, "VP8L", 4)) return vp8l_decode(c, sz, w, h, err);
        off += 8 + ((sz + 1) & ~1u);
    }
    *err = "WebP: no picture inside";
    return 0;
}
