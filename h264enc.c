/* ============================================================
   h264enc.c — свой кодировщик видео H.264 и упаковка в MP4 (для
   записи экрана в Runix). Простой, но настоящий: файлы играет любой
   проигрыватель (QuickTime, браузер, VLC, телефон).

   Профиль Baseline, CAVLC (коды переменной длины), один кусок (slice)
   на кадр, без фильтра блочности (тогда наша "картинка у декодера"
   совпадает с настоящей бит в бит — проверено эталоном macOS).

   Кадры:
     IDR (первый и раз в N кадров) — все макроблоки (16x16) внутренние;
     P — макроблок, который не изменился, — P_Skip (копия из прошлого
         кадра, 1-2 бита); изменился — снова внутренний.
   Внутренний макроблок — Intra16x16: предсказание (сверху, слева или
   среднее), остаток — преобразование 4x4, квантование, DC — Адамар.
   Яркость Y — полная, цвет U, V — вполовину (4:2:0).

   Таблицы кодов — те же, что у декодера (tools/video/h264_tab.inc).
   На Mac собирается для проверки: tools/video/enctest.c
   ============================================================ */
#include "h264enc.h"
#if __STDC_HOSTED__
#include <string.h>
#else
#include "runix.h"
#endif
#include "tools/video/h264_tab.inc"

typedef unsigned char u8_;

/* ---------- биты: пишем RBSP сразу с "защитой от 00 00 0x" (байт 03) ---------- */
struct bw { u8_ *p, *end; unsigned acc; int n, zeros, over; };
static void bw_byte(struct bw *b, unsigned v)
{
    if (b->p + 2 >= b->end) { b->over = 1; return; }
    if (b->zeros >= 2 && v <= 3) { *b->p++ = 3; b->zeros = 0; }
    *b->p++ = v;
    b->zeros = v ? 0 : b->zeros + 1;
}
static void bw_put(struct bw *b, unsigned v, int n)        /* n <= 24 */
{
    b->acc = (b->acc << n) | (v & ((1u << n) - 1)); b->n += n;
    while (b->n >= 8) { b->n -= 8; bw_byte(b, (b->acc >> b->n) & 255); }
}
static void bw_ue(struct bw *b, unsigned v)
{
    v++;
    int len = 0; while ((v >> len) > 1) len++;
    bw_put(b, 0, len);
    if (len + 1 > 24) { bw_put(b, v >> 12, len + 1 - 12); bw_put(b, v & 4095, 12); }
    else bw_put(b, v, len + 1);
}
static void bw_se(struct bw *b, int v) { bw_ue(b, v > 0 ? 2 * v - 1 : -2 * v); }
static void bw_trailing(struct bw *b) { bw_put(b, 1, 1); if (b->n) bw_put(b, 0, 8 - b->n); }

/* ---------- таблицы квантования ---------- */
static const int MF[6][3] = { { 13107, 5243, 8066 }, { 11916, 4660, 7490 }, { 10082, 4194, 6554 }, { 9362, 3647, 5825 }, { 8192, 3355, 5243 }, { 7282, 2893, 4559 } };
static const int V6[6][3] = { { 10, 16, 13 }, { 11, 18, 14 }, { 13, 20, 16 }, { 14, 23, 18 }, { 16, 25, 20 }, { 18, 29, 23 } };
static int cls(int i) { int r = i >> 2, c = i & 3; return ((r | c) & 1) == 0 ? 0 : (r & 1) && (c & 1) ? 1 : 2; }   /* a, b, c */
static const u8_ zz[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };
static const u8_ qpc_tab[52] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,29,30,31,32,32,33,34,34,35,35,36,36,37,37,37,38,38,38,39,39,39,39 };

static void fdct4(const int *x, int *y)               /* y = Cf x CfT */
{
    int t[16];
    for (int i = 0; i < 4; i++) {
        int a = x[i * 4], b = x[i * 4 + 1], c = x[i * 4 + 2], d = x[i * 4 + 3];
        int s0 = a + d, s1 = b + c, d0 = a - d, d1 = b - c;
        t[i * 4] = s0 + s1; t[i * 4 + 2] = s0 - s1; t[i * 4 + 1] = 2 * d0 + d1; t[i * 4 + 3] = d0 - 2 * d1;
    }
    for (int j = 0; j < 4; j++) {
        int a = t[j], b = t[4 + j], c = t[8 + j], d = t[12 + j];
        int s0 = a + d, s1 = b + c, d0 = a - d, d1 = b - c;
        y[j] = s0 + s1; y[8 + j] = s0 - s1; y[4 + j] = 2 * d0 + d1; y[12 + j] = d0 - 2 * d1;
    }
}
static void idct4(int *d)                              /* обратное, как у декодера: (x + 32) >> 6 */
{
    int t[16];
    for (int i = 0; i < 4; i++) {
        int a = d[i * 4], b = d[i * 4 + 1], c = d[i * 4 + 2], e = d[i * 4 + 3];
        int e0 = a + c, e1 = a - c, e2 = (b >> 1) - e, e3 = b + (e >> 1);
        t[i * 4] = e0 + e3; t[i * 4 + 1] = e1 + e2; t[i * 4 + 2] = e1 - e2; t[i * 4 + 3] = e0 - e3;
    }
    for (int j = 0; j < 4; j++) {
        int a = t[j], b = t[4 + j], c = t[8 + j], e = t[12 + j];
        int e0 = a + c, e1 = a - c, e2 = (b >> 1) - e, e3 = b + (e >> 1);
        d[j] = (e0 + e3 + 32) >> 6; d[4 + j] = (e1 + e2 + 32) >> 6; d[8 + j] = (e1 - e2 + 32) >> 6; d[12 + j] = (e0 - e3 + 32) >> 6;
    }
}
static int quant(int w, int mf, int qbits, int f) { int s = w < 0; if (s) w = -w; int z = (w * mf + f) >> qbits; if (z > 2000) z = 2000; return s ? -z : z; }
static int clip8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* ---------- CAVLC: один блок коэффициентов (уже в порядке зигзага) ---------- */
static int cavlc(struct bw *b, const int *c, int maxn, int nc)
{
    int tc = 0, t1 = 0, last = -1;
    for (int i = 0; i < maxn; i++) if (c[i]) { tc++; last = i; }
    int lev[16], run[16], k = 0;                      /* от высоких частот к низким */
    for (int i = last, zeros = 0; i >= 0; i--) {
        if (c[i]) { if (k) run[k - 1] = zeros; lev[k++] = c[i]; zeros = 0; }
        else zeros++;
    }
    if (k) run[k - 1] = 0;
    for (int i = 0; i < tc && i < 3; i++) { if (lev[i] == 1 || lev[i] == -1) t1++; else break; }
    if (nc == -1) bw_put(b, t_chroma_dc_coeff_token_bits[tc * 4 + t1], t_chroma_dc_coeff_token_len[tc * 4 + t1]);
    else { int t = nc < 2 ? 0 : nc < 4 ? 1 : nc < 8 ? 2 : 3; bw_put(b, t_coeff_token_bits[t * 68 + tc * 4 + t1], t_coeff_token_len[t * 68 + tc * 4 + t1]); }
    if (!tc) return 0;
    for (int i = 0; i < t1; i++) bw_put(b, lev[i] < 0, 1);
    int sl = tc > 10 && t1 < 3 ? 1 : 0;
    for (int i = t1; i < tc; i++) {
        int l = lev[i], code = l > 0 ? 2 * l - 2 : -2 * l - 1;
        if (i == t1 && t1 < 3) code -= 2;
        if (sl == 0) {
            if (code < 14) bw_put(b, 1, code + 1);
            else if (code < 30) { bw_put(b, 1, 15); bw_put(b, code - 14, 4); }
            else { bw_put(b, 1, 16); bw_put(b, code - 30, 12); }
        } else {
            if (code < (15 << sl)) { bw_put(b, 1, (code >> sl) + 1); bw_put(b, code & ((1 << sl) - 1), sl); }
            else { bw_put(b, 1, 16); bw_put(b, code - (15 << sl), 12); }
        }
        if (sl == 0) sl = 1;
        int a = l < 0 ? -l : l;
        if (a > (3 << (sl - 1)) && sl < 6) sl++;
    }
    int tz = last + 1 - tc;
    if (tc < maxn) {
        if (maxn == 4) bw_put(b, t_chroma_dc_total_zeros_bits[(tc - 1) * 4 + tz], t_chroma_dc_total_zeros_len[(tc - 1) * 4 + tz]);
        else bw_put(b, t_total_zeros_bits[(tc - 1) * 16 + tz], t_total_zeros_len[(tc - 1) * 16 + tz]);
    }
    for (int i = 0, zl = tz; i < tc - 1 && zl > 0; i++) {
        int zi = zl > 7 ? 7 : zl;
        bw_put(b, t_run_bits[(zi - 1) * 16 + run[i]], t_run_len[(zi - 1) * 16 + run[i]]);
        zl -= run[i];
    }
    return tc;
}

/* ---------- память и заголовки ---------- */
int h264e_init(struct h264e *e, int w, int h, int qp, void *mem, unsigned memsize)
{
    memset(e, 0, sizeof(*e));
    e->w = w; e->h = h; e->qp = qp;
    e->mbw = (w + 15) / 16; e->mbh = (h + 15) / 16;
    e->stride = e->mbw * 16;
    unsigned ys = e->stride * e->mbh * 16, cs = ys / 4;
    unsigned need = ys + 2 * cs + (e->mbw * 4) * (e->mbh * 4) + 2 * (e->mbw * 2) * (e->mbh * 2);
    if (need > memsize) return -1;
    u8_ *m = mem;
    e->y = m; m += ys; e->u = m; m += cs; e->v = m; m += cs;
    e->nzy = m; m += (e->mbw * 4) * (e->mbh * 4);
    e->nzc[0] = m; m += (e->mbw * 2) * (e->mbh * 2);
    e->nzc[1] = m;
    memset(e->y, 0, ys); memset(e->u, 128, cs); memset(e->v, 128, cs);
    return 0;
}
static int nal_begin(struct bw *b, u8_ *out, int max, int type, int ref)
{
    if (max < 16) return -1;
    b->p = out + 4; b->end = out + max; b->acc = 0; b->n = 0; b->zeros = 0; b->over = 0;
    *b->p++ = (ref << 5) | type;
    return 0;
}
static int nal_end(struct bw *b, u8_ *out)            /* длина — в 4 байта спереди (как в MP4) */
{
    if (b->over) return -1;
    unsigned l = b->p - out - 4;
    out[0] = l >> 24; out[1] = l >> 16; out[2] = l >> 8; out[3] = l;
    return l + 4;
}
int h264e_sps(struct h264e *e, unsigned char *out, int max)
{
    struct bw b;
    if (nal_begin(&b, out, max, 7, 3)) return -1;
    bw_put(&b, 66, 8); bw_put(&b, 0xC0, 8); bw_put(&b, 40, 8);      /* Baseline (совместимо с Main), уровень 4.0 */
    bw_ue(&b, 0);                                     /* sps_id */
    bw_ue(&b, 0);                                     /* frame_num — 4 бита */
    bw_ue(&b, 2);                                     /* порядок показа = порядок кадров */
    bw_ue(&b, 1);                                     /* один опорный кадр */
    bw_put(&b, 0, 1);
    bw_ue(&b, e->mbw - 1); bw_ue(&b, e->mbh - 1);
    bw_put(&b, 1, 1); bw_put(&b, 1, 1);               /* только кадры; direct_8x8 */
    int cr = e->mbw * 16 - e->w, cb = e->mbh * 16 - e->h;
    if (cr || cb) { bw_put(&b, 1, 1); bw_ue(&b, 0); bw_ue(&b, cr / 2); bw_ue(&b, 0); bw_ue(&b, cb / 2); }
    else bw_put(&b, 0, 1);
    bw_put(&b, 0, 1);                                 /* без VUI */
    bw_trailing(&b);
    return nal_end(&b, out);
}
int h264e_pps(struct h264e *e, unsigned char *out, int max)
{
    (void)e;
    struct bw b;
    if (nal_begin(&b, out, max, 8, 3)) return -1;
    bw_ue(&b, 0); bw_ue(&b, 0);
    bw_put(&b, 0, 1); bw_put(&b, 0, 1);               /* CAVLC */
    bw_ue(&b, 0);                                     /* одна группа кусков */
    bw_ue(&b, 0); bw_ue(&b, 0);
    bw_put(&b, 0, 1); bw_put(&b, 0, 2);
    bw_se(&b, 0); bw_se(&b, 0); bw_se(&b, 0);
    bw_put(&b, 1, 1);                                 /* управление фильтром — в заголовке куска */
    bw_put(&b, 0, 1); bw_put(&b, 0, 1);
    bw_trailing(&b);
    return nal_end(&b, out);
}

/* ---------- один макроблок Intra16x16 ---------- */
static int sad16(const u8_ *s, int ss, const int *pred)
{
    int r = 0;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) { int d = s[y * ss + x] - pred[y * 16 + x]; r += d < 0 ? -d : d; }
    return r;
}
static int nz_at(struct h264e *e, const u8_ *grid, int gw, int gx, int gy, int *ok)   /* число коэффициентов соседнего блока */
{
    (void)e;
    if (gx < 0 || gy < 0) { *ok = 0; return 0; }
    *ok = 1;
    return grid[gy * gw + gx];
}
static int nc_of(struct h264e *e, const u8_ *grid, int gw, int gx, int gy)
{
    int oa, ob, a = nz_at(e, grid, gw, gx - 1, gy, &oa), b = nz_at(e, grid, gw, gx, gy - 1, &ob);
    return oa && ob ? (a + b + 1) >> 1 : oa ? a : ob ? b : 0;
}
static void intra_mb(struct h264e *e, struct bw *b, int mx, int my, const u8_ *sy, const u8_ *su, const u8_ *sv, int pslice)
{
    int st = e->stride, cst = st / 2, qp = e->qp, qpc = qpc_tab[qp];
    u8_ *ry = e->y + my * 16 * st + mx * 16;
    int left = mx > 0, top = my > 0;
    /* предсказание яркости: выбрать лучшее из вертикального, горизонтального, среднего */
    static int pred[3][256];
    int have[3] = { top, left, 1 }, best = 2, bsad = 1 << 30;
    int dc = 128, sum = 0;
    if (top) for (int x = 0; x < 16; x++) sum += ry[-st + x];
    if (left) for (int y = 0; y < 16; y++) sum += ry[y * st - 1];
    if (top && left) dc = (sum + 16) >> 5; else if (top || left) dc = (sum + 8) >> 4;
    for (int i = 0; i < 256; i++) {
        int x = i & 15, y = i >> 4;
        pred[0][i] = top ? ry[-st + x] : 0;
        pred[1][i] = left ? ry[y * st - 1] : 0;
        pred[2][i] = dc;
    }
    const u8_ *s = sy + my * 16 * st + mx * 16;
    for (int m = 0; m < 3; m++) if (have[m]) { int v = sad16(s, st, pred[m]); if (v < bsad) { bsad = v; best = m; } }
    const int *P = pred[best];
    /* остаток яркости: 16 блоков 4x4 */
    static int coef[16][16], dcs[16];
    int qbits = 15 + qp / 6, f = (1 << qbits) / 3, cbp_l = 0;
    for (int k = 0; k < 16; k++) {
        int bx = (k & 3) * 4, by = (k >> 2) * 4, r[16], w[16];
        for (int i = 0; i < 16; i++) r[i] = s[(by + (i >> 2)) * st + bx + (i & 3)] - P[(by + (i >> 2)) * 16 + bx + (i & 3)];
        fdct4(r, w);
        dcs[k] = w[0];
        coef[k][0] = 0;
        for (int i = 1; i < 16; i++) { coef[k][i] = quant(w[i], MF[qp % 6][cls(i)], qbits, f); if (coef[k][i]) cbp_l = 15; }
    }
    int hd[16], qdc[16];                              /* DC: Адамар 4x4, /2 */
    {
        int t[16];
        for (int i = 0; i < 4; i++) { int a = dcs[i * 4], bb = dcs[i * 4 + 1], c = dcs[i * 4 + 2], d = dcs[i * 4 + 3];
            t[i * 4] = a + bb + c + d; t[i * 4 + 1] = a + bb - c - d; t[i * 4 + 2] = a - bb - c + d; t[i * 4 + 3] = a - bb + c - d; }
        for (int j = 0; j < 4; j++) { int a = t[j], bb = t[4 + j], c = t[8 + j], d = t[12 + j];
            hd[j] = (a + bb + c + d) >> 1; hd[4 + j] = (a + bb - c - d) >> 1; hd[8 + j] = (a - bb - c + d) >> 1; hd[12 + j] = (a - bb + c - d) >> 1; }
        for (int i = 0; i < 16; i++) qdc[i] = quant(hd[i], MF[qp % 6][0], qbits + 1, 2 * f);
    }
    /* цвет: два блока 8x8 по 4 блока 4x4, DC — Адамар 2x2 */
    static int ccoef[2][4][16], cdc[2][4];
    int cbp_c = 0, cqbits = 15 + qpc / 6, cf = (1 << cqbits) / 3;
    static int cpred[2][64];
    for (int c = 0; c < 2; c++) {
        const u8_ *src = (c ? sv : su) + my * 8 * cst + mx * 8;
        u8_ *rc = (c ? e->v : e->u) + my * 8 * cst + mx * 8;
        int wdc[4];
        for (int bk = 0; bk < 4; bk++) {
            int xo = (bk & 1) * 4, yo = (bk >> 1) * 4, st_ = 0, sl_ = 0, p;
            for (int i = 0; i < 4; i++) { if (top) st_ += rc[-cst + xo + i]; if (left) sl_ += rc[(yo + i) * cst - 1]; }
            if ((xo == 0 && yo == 0) || (xo && yo)) p = top && left ? (st_ + sl_ + 4) >> 3 : left ? (sl_ + 2) >> 2 : top ? (st_ + 2) >> 2 : 128;
            else if (xo) p = top ? (st_ + 2) >> 2 : left ? (sl_ + 2) >> 2 : 128;
            else p = left ? (sl_ + 2) >> 2 : top ? (st_ + 2) >> 2 : 128;
            int r[16], w[16];
            for (int i = 0; i < 16; i++) { int x = xo + (i & 3), y = yo + (i >> 2); cpred[c][y * 8 + x] = p; r[i] = src[y * cst + x] - p; }
            fdct4(r, w);
            wdc[bk] = w[0];
            ccoef[c][bk][0] = 0;
            for (int i = 1; i < 16; i++) { ccoef[c][bk][i] = quant(w[i], MF[qpc % 6][cls(i)], cqbits, cf); if (ccoef[c][bk][i]) cbp_c = 2; }
        }
        int h4[4] = { wdc[0] + wdc[1] + wdc[2] + wdc[3], wdc[0] - wdc[1] + wdc[2] - wdc[3], wdc[0] + wdc[1] - wdc[2] - wdc[3], wdc[0] - wdc[1] - wdc[2] + wdc[3] };
        for (int i = 0; i < 4; i++) { cdc[c][i] = quant(h4[i], MF[qpc % 6][0], cqbits + 1, 2 * cf); if (cdc[c][i] && !cbp_c) cbp_c = 1; }
    }
    /* запись */
    bw_ue(b, (pslice ? 5 : 0) + 1 + best + 4 * cbp_c + (cbp_l ? 12 : 0));
    bw_ue(b, 0);                                      /* цвет: среднее */
    bw_se(b, 0);                                      /* mb_qp_delta */
    int gw = e->mbw * 4, gx0 = mx * 4, gy0 = my * 4;
    { int zc[16]; for (int i = 0; i < 16; i++) zc[i] = qdc[zz[i]]; cavlc(b, zc, 16, nc_of(e, e->nzy, gw, gx0, gy0)); }
    for (int i8 = 0; i8 < 4; i8++)
        for (int i4 = 0; i4 < 4; i4++) {
            int bx = (i8 & 1) * 2 + (i4 & 1), by = (i8 >> 1) * 2 + (i4 >> 1), k = by * 4 + bx;
            int n = 0;
            if (cbp_l) { int zc[15]; for (int i = 0; i < 15; i++) zc[i] = coef[k][zz[i + 1]]; n = cavlc(b, zc, 15, nc_of(e, e->nzy, gw, gx0 + bx, gy0 + by)); }
            e->nzy[(gy0 + by) * gw + gx0 + bx] = n;
        }
    if (cbp_c) for (int c = 0; c < 2; c++) cavlc(b, cdc[c], 4, -1);
    int cgw = e->mbw * 2;
    for (int c = 0; c < 2; c++)
        for (int bk = 0; bk < 4; bk++) {
            int bx = bk & 1, by = bk >> 1, n = 0;
            if (cbp_c == 2) { int zc[15]; for (int i = 0; i < 15; i++) zc[i] = ccoef[c][bk][zz[i + 1]]; n = cavlc(b, zc, 15, nc_of(e, e->nzc[c], cgw, mx * 2 + bx, my * 2 + by)); }
            e->nzc[c][(my * 2 + by) * cgw + mx * 2 + bx] = n;
        }
    /* восстановить, как декодер (картинка для следующих предсказаний) */
    {
        int t[16], ls = 16 * V6[qp % 6][0];
        for (int i = 0; i < 4; i++) { int a = qdc[i * 4], bb = qdc[i * 4 + 1], c = qdc[i * 4 + 2], d = qdc[i * 4 + 3];
            t[i * 4] = a + bb + c + d; t[i * 4 + 1] = a + bb - c - d; t[i * 4 + 2] = a - bb - c + d; t[i * 4 + 3] = a - bb + c - d; }
        int dq[16];
        for (int i = 0; i < 4; i++) { int a = t[i], bb = t[4 + i], c = t[8 + i], d = t[12 + i];
            int ff[4] = { a + bb + c + d, a + bb - c - d, a - bb - c + d, a - bb + c - d };
            for (int j = 0; j < 4; j++) { int v = ff[j]; dq[j * 4 + i] = qp >= 36 ? (v * ls) << (qp / 6 - 6) : (v * ls + (1 << (5 - qp / 6))) >> (6 - qp / 6); } }
        for (int k = 0; k < 16; k++) {
            int d[16], bx = (k & 3) * 4, by = (k >> 2) * 4;
            d[0] = dq[k];
            for (int i = 1; i < 16; i++) d[i] = cbp_l ? (coef[k][i] * V6[qp % 6][cls(i)]) << (qp / 6) : 0;
            idct4(d);
            for (int i = 0; i < 16; i++) { int x = bx + (i & 3), y = by + (i >> 2); ry[y * st + x] = clip8(P[y * 16 + x] + d[i]); }
        }
    }
    for (int c = 0; c < 2; c++) {
        u8_ *rc = (c ? e->v : e->u) + my * 8 * cst + mx * 8;
        int *q = cdc[c], ls = 16 * V6[qpc % 6][0];
        int ff[4] = { q[0] + q[1] + q[2] + q[3], q[0] - q[1] + q[2] - q[3], q[0] + q[1] - q[2] - q[3], q[0] - q[1] - q[2] + q[3] };
        for (int bk = 0; bk < 4; bk++) {
            int d[16], xo = (bk & 1) * 4, yo = (bk >> 1) * 4;
            d[0] = ((ff[bk] * ls) << (qpc / 6)) >> 5;
            for (int i = 1; i < 16; i++) d[i] = cbp_c == 2 ? (ccoef[c][bk][i] * V6[qpc % 6][cls(i)]) << (qpc / 6) : 0;
            idct4(d);
            for (int i = 0; i < 16; i++) { int x = xo + (i & 3), y = yo + (i >> 2); rc[y * cst + x] = clip8(cpred[c][y * 8 + x] + d[i]); }
        }
    }
}

#ifdef H264E_INTER                                    /* только в модуле ext2 (видеоредактор): модулю ext тесно */
/* ---------- (4.1) движение: P_L0_16x16 (один вектор на макроблок, целые пиксели) ----------
   Вектор пишется как разница с предсказанным (медиана соседей A слева, B сверху,
   C сверху-справа или D сверху-слева) — правила 8.4.1.3 стандарта. */
int h264e_inter(struct h264e *e, void *mem, unsigned memsize)
{
    unsigned ys = e->stride * e->mbh * 16, cs = ys / 4, nmb = e->mbw * e->mbh;
    if (ys + 2 * cs + nmb * 5 + 16 > memsize) return -1;
    u8_ *m = mem;
    e->ry = m; m += ys; e->ru = m; m += cs; e->rv = m; m += cs;
    e->mvs = (short *)m; m += nmb * 4;
    e->mbref = (signed char *)m;
    e->inter = 1;
    return 0;
}
static int nb(struct h264e *e, int mx, int my, int *r, int *vx, int *vy)
{
    *r = -1; *vx = *vy = 0;
    if (mx < 0 || my < 0 || mx >= e->mbw) return 0;
    int i = my * e->mbw + mx;
    *r = e->mbref[i];
    if (*r >= 0) { *vx = e->mvs[2 * i]; *vy = e->mvs[2 * i + 1]; }
    return 1;
}
static int med3(int a, int b, int c) { int mx = a > b ? a : b, mn = a < b ? a : b; return c > mx ? mx : c < mn ? mn : c; }
static void mvpred(struct h264e *e, int mx, int my, int *px, int *py)
{
    int ra, rb, rc, ax, ay, bx, by, cx, cy;
    int aa = nb(e, mx - 1, my, &ra, &ax, &ay), ab = nb(e, mx, my - 1, &rb, &bx, &by), ac = nb(e, mx + 1, my - 1, &rc, &cx, &cy);
    if (!ac) ac = nb(e, mx - 1, my - 1, &rc, &cx, &cy);
    if (!ab && !ac && aa) { rb = rc = ra; bx = cx = ax; by = cy = ay; }
    int n = (ra == 0) + (rb == 0) + (rc == 0);
    if (n == 1) {
        if (ra == 0) { *px = ax; *py = ay; } else if (rb == 0) { *px = bx; *py = by; } else { *px = cx; *py = cy; }
        return;
    }
    *px = med3(ax, bx, cx); *py = med3(ay, by, cy);
}
static void skipmv(struct h264e *e, int mx, int my, int *px, int *py)
{
    int ra, rb, ax, ay, bx, by;
    int aa = nb(e, mx - 1, my, &ra, &ax, &ay), ab = nb(e, mx, my - 1, &rb, &bx, &by);
    if (!aa || !ab || (ra == 0 && !ax && !ay) || (rb == 0 && !bx && !by)) { *px = *py = 0; return; }
    mvpred(e, mx, my, px, py);
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* предсказание из опорного кадра: яркость 16x16 (dx, dy — целые пиксели), цвет 8x8 (вектор цвета — половина, с дробной частью) */
static void mc(struct h264e *e, int mx, int my, int qx, int qy, int *py, int *pu, int *pv)
{
    int st = e->stride, H = e->mbh * 16, W = e->mbw * 16, dx = qx >> 2, dy = qy >> 2;
    for (int y = 0; y < 16; y++) {
        int yy = clampi(my * 16 + y + dy, 0, H - 1);
        for (int x = 0; x < 16; x++) py[y * 16 + x] = e->ry[yy * st + clampi(mx * 16 + x + dx, 0, W - 1)];
    }
    int cst = st / 2, CH = H / 2, CW = W / 2, fx = qx & 7, fy = qy & 7, ix = qx >> 3, iy = qy >> 3;
    for (int c = 0; c < 2; c++) {
        const u8_ *R = c ? e->rv : e->ru;
        int *p = c ? pv : pu;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                int x0 = clampi(mx * 8 + x + ix, 0, CW - 1), x1 = clampi(mx * 8 + x + ix + 1, 0, CW - 1);
                int y0 = clampi(my * 8 + y + iy, 0, CH - 1), y1 = clampi(my * 8 + y + iy + 1, 0, CH - 1);
                p[y * 8 + x] = ((8 - fx) * (8 - fy) * R[y0 * cst + x0] + fx * (8 - fy) * R[y0 * cst + x1] + (8 - fx) * fy * R[y1 * cst + x0] + fx * fy * R[y1 * cst + x1] + 32) >> 6;
            }
    }
}
static int sad_at(struct h264e *e, const u8_ *s, int mx, int my, int dx, int dy, int best)   /* блок целиком внутри кадра */
{
    int st = e->stride, r = 0;
    const u8_ *R = e->ry + (my * 16 + dy) * st + mx * 16 + dx;
    for (int y = 0; y < 16; y++) {
        const u8_ *a = s + y * st, *b = R + y * st;
        for (int x = 0; x < 16; x++) { int d = a[x] - b[x]; r += d < 0 ? -d : d; }
        if (r >= best) return r;
    }
    return r;
}
static int intra_sad(struct h264e *e, int mx, int my, const u8_ *s)   /* грубо: как хорошо предскажет Intra16x16 */
{
    int st = e->stride, top = my > 0, left = mx > 0, sum = 0, dc = 128;
    const u8_ *ry = e->y + my * 16 * st + mx * 16;
    if (top) for (int x = 0; x < 16; x++) sum += ry[-st + x];
    if (left) for (int y = 0; y < 16; y++) sum += ry[y * st - 1];
    if (top && left) dc = (sum + 16) >> 5; else if (top || left) dc = (sum + 8) >> 4;
    int b0 = 0, b1 = 0, b2 = 0;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int v = s[y * st + x], d;
            d = v - dc; b2 += d < 0 ? -d : d;
            if (top) { d = v - ry[-st + x]; b0 += d < 0 ? -d : d; }
            if (left) { d = v - ry[y * st - 1]; b1 += d < 0 ? -d : d; }
        }
    int b = b2;
    if (top && b0 < b) b = b0;
    if (left && b1 < b) b = b1;
    return b;
}
static void inter_mb(struct h264e *e, struct bw *b, int mx, int my, int qx, int qy, const u8_ *sy, const u8_ *su, const u8_ *sv)
{
    int st = e->stride, cst = st / 2, qp = e->qp, qpc = qpc_tab[qp];
    static int P[256], PC[2][64];
    mc(e, mx, my, qx, qy, P, PC[0], PC[1]);
    const u8_ *s = sy + my * 16 * st + mx * 16;
    u8_ *ry = e->y + my * 16 * st + mx * 16;
    static int coef[16][16];
    int qbits = 15 + qp / 6, f = (1 << qbits) / 6, cbp_l = 0;
    for (int k = 0; k < 16; k++) {
        int bx = (k & 3) * 4, by = (k >> 2) * 4, r[16], w[16], any = 0;
        for (int i = 0; i < 16; i++) r[i] = s[(by + (i >> 2)) * st + bx + (i & 3)] - P[(by + (i >> 2)) * 16 + bx + (i & 3)];
        fdct4(r, w);
        for (int i = 0; i < 16; i++) { coef[k][i] = quant(w[i], MF[qp % 6][cls(i)], qbits, f); if (coef[k][i]) any = 1; }
        if (any) cbp_l |= 1 << (((by >> 3) << 1) | (bx >> 3));
    }
    static int ccoef[2][4][16], cdc[2][4];
    int cbp_c = 0, cqbits = 15 + qpc / 6, cf = (1 << cqbits) / 6;
    for (int c = 0; c < 2; c++) {
        const u8_ *src = (c ? sv : su) + my * 8 * cst + mx * 8;
        int wdc[4];
        for (int bk = 0; bk < 4; bk++) {
            int xo = (bk & 1) * 4, yo = (bk >> 1) * 4, r[16], w[16];
            for (int i = 0; i < 16; i++) { int x = xo + (i & 3), y = yo + (i >> 2); r[i] = src[y * cst + x] - PC[c][y * 8 + x]; }
            fdct4(r, w);
            wdc[bk] = w[0];
            ccoef[c][bk][0] = 0;
            for (int i = 1; i < 16; i++) { ccoef[c][bk][i] = quant(w[i], MF[qpc % 6][cls(i)], cqbits, cf); if (ccoef[c][bk][i]) cbp_c = 2; }
        }
        int h4[4] = { wdc[0] + wdc[1] + wdc[2] + wdc[3], wdc[0] - wdc[1] + wdc[2] - wdc[3], wdc[0] + wdc[1] - wdc[2] - wdc[3], wdc[0] - wdc[1] - wdc[2] + wdc[3] };
        for (int i = 0; i < 4; i++) { cdc[c][i] = quant(h4[i], MF[qpc % 6][0], cqbits + 1, 2 * cf); if (cdc[c][i] && !cbp_c) cbp_c = 1; }
    }
    int pmx, pmy;
    mvpred(e, mx, my, &pmx, &pmy);
    int cbp = cbp_l | (cbp_c << 4), code = 0;
    while (t_inter_cbp[code] != cbp) code++;
    bw_ue(b, 0);                                      /* P_L0_16x16 */
    bw_se(b, qx - pmx); bw_se(b, qy - pmy);
    bw_ue(b, code);
    if (cbp) bw_se(b, 0);
    int gw = e->mbw * 4, gx0 = mx * 4, gy0 = my * 4;
    for (int i8 = 0; i8 < 4; i8++)
        for (int i4 = 0; i4 < 4; i4++) {
            int bx = (i8 & 1) * 2 + (i4 & 1), by = (i8 >> 1) * 2 + (i4 >> 1), k = by * 4 + bx, n = 0;
            if (cbp_l & (1 << i8)) { int zc[16]; for (int i = 0; i < 16; i++) zc[i] = coef[k][zz[i]]; n = cavlc(b, zc, 16, nc_of(e, e->nzy, gw, gx0 + bx, gy0 + by)); }
            e->nzy[(gy0 + by) * gw + gx0 + bx] = n;
        }
    if (cbp_c) for (int c = 0; c < 2; c++) cavlc(b, cdc[c], 4, -1);
    int cgw = e->mbw * 2;
    for (int c = 0; c < 2; c++)
        for (int bk = 0; bk < 4; bk++) {
            int bx = bk & 1, by = bk >> 1, n = 0;
            if (cbp_c == 2) { int zc[15]; for (int i = 0; i < 15; i++) zc[i] = ccoef[c][bk][zz[i + 1]]; n = cavlc(b, zc, 15, nc_of(e, e->nzc[c], cgw, mx * 2 + bx, my * 2 + by)); }
            e->nzc[c][(my * 2 + by) * cgw + mx * 2 + bx] = n;
        }
    for (int k = 0; k < 16; k++) {                    /* восстановить, как декодер */
        int d[16], bx = (k & 3) * 4, by = (k >> 2) * 4, on = cbp_l & (1 << (((by >> 3) << 1) | (bx >> 3)));
        for (int i = 0; i < 16; i++) d[i] = on ? (coef[k][i] * V6[qp % 6][cls(i)]) << (qp / 6) : 0;
        if (on) idct4(d);
        for (int i = 0; i < 16; i++) { int x = bx + (i & 3), y = by + (i >> 2); ry[y * st + x] = clip8(P[y * 16 + x] + d[i]); }
    }
    for (int c = 0; c < 2; c++) {
        u8_ *rc = (c ? e->v : e->u) + my * 8 * cst + mx * 8;
        int *q = cdc[c], ls = 16 * V6[qpc % 6][0];
        int ff[4] = { q[0] + q[1] + q[2] + q[3], q[0] - q[1] + q[2] - q[3], q[0] + q[1] - q[2] - q[3], q[0] - q[1] - q[2] + q[3] };
        for (int bk = 0; bk < 4; bk++) {
            int d[16], xo = (bk & 1) * 4, yo = (bk >> 1) * 4;
            d[0] = cbp_c ? ((ff[bk] * ls) << (qpc / 6)) >> 5 : 0;
            for (int i = 1; i < 16; i++) d[i] = cbp_c == 2 ? (ccoef[c][bk][i] * V6[qpc % 6][cls(i)]) << (qpc / 6) : 0;
            if (cbp_c) idct4(d);
            for (int i = 0; i < 16; i++) { int x = xo + (i & 3), y = yo + (i >> 2); rc[y * cst + x] = clip8(PC[c][y * 8 + x] + d[i]); }
        }
    }
    int i = my * e->mbw + mx;
    e->mbref[i] = 0; e->mvs[2 * i] = qx; e->mvs[2 * i + 1] = qy;
}
/* P_Skip: копия из опорного кадра со своим вектором; 1 — подходит (почти без ошибки) */
static int try_skip(struct h264e *e, int mx, int my, const u8_ *sy, const u8_ *su, const u8_ *sv)
{
    int qx, qy, st = e->stride, cst = st / 2;
    skipmv(e, mx, my, &qx, &qy);
    static int P[256], PC[2][64];
    mc(e, mx, my, qx, qy, P, PC[0], PC[1]);
    const u8_ *s = sy + my * 16 * st + mx * 16;
    int tot = 0;
    for (int k = 0; k < 16; k++) {
        int bx = (k & 3) * 4, by = (k >> 2) * 4, r = 0;
        for (int i = 0; i < 16; i++) { int d = s[(by + (i >> 2)) * st + bx + (i & 3)] - P[(by + (i >> 2)) * 16 + bx + (i & 3)]; r += d < 0 ? -d : d; }
        if (r > 40) return 0;
        tot += r;
    }
    if (tot > 320) return 0;
    for (int c = 0; c < 2; c++) {
        const u8_ *src = (c ? sv : su) + my * 8 * cst + mx * 8;
        int r = 0;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { int d = src[y * cst + x] - PC[c][y * 8 + x]; r += d < 0 ? -d : d; }
        if (r > 96) return 0;
    }
    u8_ *ry = e->y + my * 16 * st + mx * 16;
    for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) ry[y * st + x] = P[y * 16 + x];
    for (int c = 0; c < 2; c++) {
        u8_ *rc = (c ? e->v : e->u) + my * 8 * cst + mx * 8;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) rc[y * cst + x] = PC[c][y * 8 + x];
    }
    int i = my * e->mbw + mx;
    e->mbref[i] = 0; e->mvs[2 * i] = qx; e->mvs[2 * i + 1] = qy;
    return 1;
}
/* лучший вектор: (0,0), предсказанный, потом поиск вокруг лучшего (шаг 2 пикселя, потом рядом) */
static int search(struct h264e *e, int mx, int my, const u8_ *sy, int *bqx, int *bqy)
{
    int st = e->stride, W = e->mbw * 16, H = e->mbh * 16;
    const u8_ *s = sy + my * 16 * st + mx * 16;
    int pmx, pmy;
    mvpred(e, mx, my, &pmx, &pmy);
    int bx = 0, by = 0, best = sad_at(e, s, mx, my, 0, 0, 1 << 30) + 8;
    int cx = pmx >> 2, cy = pmy >> 2;
    if ((cx || cy) && mx * 16 + cx >= 0 && my * 16 + cy >= 0 && mx * 16 + cx + 16 <= W && my * 16 + cy + 16 <= H) {
        int v = sad_at(e, s, mx, my, cx, cy, best);
        if (v < best) { best = v; bx = cx; by = cy; }
    }
    if (best > 256) {
        int ox = bx, oy = by;
        for (int r = 8; r >= 1; r >>= 1) {
            int fx = ox, fy = oy;
            for (int dy = -r; dy <= r; dy += r)
                for (int dx = -r; dx <= r; dx += r) {
                    int x = fx + dx, y = fy + dy;
                    if ((!dx && !dy) || x < -24 || x > 24 || y < -24 || y > 24) continue;
                    if (mx * 16 + x < 0 || my * 16 + y < 0 || mx * 16 + x + 16 > W || my * 16 + y + 16 > H) continue;
                    int v = sad_at(e, s, mx, my, x, y, best);
                    int pen = ((x * 4 - pmx) < 0 ? pmx - x * 4 : x * 4 - pmx) + ((y * 4 - pmy) < 0 ? pmy - y * 4 : y * 4 - pmy);
                    v += pen >> 2;
                    if (v < best) { best = v; ox = x; oy = y; }
                }
        }
        bx = ox; by = oy;
    }
    *bqx = bx * 4; *bqy = by * 4;
    return best;
}

#endif

/* ---------- кадр ----------
   y, u, v — исходник (ширина строки — stride, как у e); changed — по байту на макроблок
   (0 — тот же, что в прошлом кадре: P_Skip), или 0 — все изменились. */
int h264e_frame(struct h264e *e, const unsigned char *sy, const unsigned char *su, const unsigned char *sv,
                const unsigned char *changed, int idr, unsigned char *out, int max)
{
    struct bw b;
    if (!e->frames) idr = 1;
    if (idr) e->frame_num = 0;
    if (nal_begin(&b, out, max, idr ? 5 : 1, idr ? 3 : 2)) return -1;
    bw_ue(&b, 0);                                     /* первый макроблок */
    bw_ue(&b, idr ? 7 : 5);                           /* I или P (все куски кадра — такие) */
    bw_ue(&b, 0);
    bw_put(&b, e->frame_num & 15, 4);
    if (idr) bw_ue(&b, e->idr_id++ & 1);
    if (!idr) { bw_put(&b, 0, 1); bw_put(&b, 0, 1); }  /* число опорных — как в PPS; список не менять */
    if (idr) { bw_put(&b, 0, 1); bw_put(&b, 0, 1); } else bw_put(&b, 0, 1);
    bw_se(&b, e->qp - 26);
    bw_ue(&b, 1);                                     /* фильтр блочности выключен */
    int skip = 0, gw = e->mbw * 4, cgw = e->mbw * 2;
#ifdef H264E_INTER
    if (e->inter && !idr) {                           /* (4.1) с движением: опорный — прошлый кадр */
        unsigned ys = e->stride * e->mbh * 16;
        memcpy(e->ry, e->y, ys); memcpy(e->ru, e->u, ys / 4); memcpy(e->rv, e->v, ys / 4);
    }
#endif
    for (int my = 0; my < e->mbh; my++)
        for (int mx = 0; mx < e->mbw; mx++) {
            int mb = my * e->mbw + mx;
#ifdef H264E_INTER
            if (e->inter) {
                if (idr) { e->mbref[mb] = -1; e->mvs[2 * mb] = e->mvs[2 * mb + 1] = 0; }
                else {
                    if (try_skip(e, mx, my, sy, su, sv)) {
                        skip++; e->stat_skip++;
                        for (int k = 0; k < 16; k++) e->nzy[(my * 4 + (k >> 2)) * gw + mx * 4 + (k & 3)] = 0;
                        for (int c = 0; c < 2; c++) for (int k = 0; k < 4; k++) e->nzc[c][(my * 2 + (k >> 1)) * cgw + mx * 2 + (k & 1)] = 0;
                        continue;
                    }
                    int qx, qy, ic = intra_sad(e, mx, my, sy + my * 16 * e->stride + mx * 16);
                    int ec = search(e, mx, my, sy, &qx, &qy);
                    bw_ue(&b, skip); skip = 0;
                    if (ec <= ic + 64) { inter_mb(e, &b, mx, my, qx, qy, sy, su, sv); e->stat_inter++; }
                    else { intra_mb(e, &b, mx, my, sy, su, sv, 1); e->mbref[mb] = -1; e->mvs[2 * mb] = e->mvs[2 * mb + 1] = 0; e->stat_intra++; }
                    if (b.over) return -1;
                    continue;
                }
            }
#endif
            if (!idr && changed && !changed[mb]) {    /* P_Skip: коэффициентов нет */
                skip++;
                for (int k = 0; k < 16; k++) e->nzy[(my * 4 + (k >> 2)) * gw + mx * 4 + (k & 3)] = 0;
                for (int c = 0; c < 2; c++) for (int k = 0; k < 4; k++) e->nzc[c][(my * 2 + (k >> 1)) * cgw + mx * 2 + (k & 1)] = 0;
                continue;
            }
            if (!idr) { bw_ue(&b, skip); skip = 0; }
            intra_mb(e, &b, mx, my, sy, su, sv, !idr);
            if (b.over) return -1;
        }
    if (!idr && skip) bw_ue(&b, skip);
    bw_trailing(&b);
    e->frame_num++;
    e->frames++;
    return nal_end(&b, out);
}

#ifndef H264E_INTER                                   /* видеоредактор пишет MP4 сам (со звуком) */
/* ---------- MP4: ftyp, mdat (кадры), moov (таблицы) ---------- */
static unsigned char *mp, *mend;
static void w8(unsigned v) { if (mp < mend) *mp++ = v; }
static void w16(unsigned v) { w8(v >> 8); w8(v); }
static void w32(unsigned v) { w16(v >> 16); w16(v); }
static void wtag(const char *t) { for (int i = 0; i < 4; i++) w8(t[i]); }
static unsigned char *box(const char *t) { unsigned char *p = mp; w32(0); wtag(t); return p; }
static void box_end(unsigned char *p) { unsigned l = mp - p; p[0] = l >> 24; p[1] = l >> 16; p[2] = l >> 8; p[3] = l; }
static void wzero(int n) { while (n--) w8(0); }
static void matrix(void) { w32(0x10000); w32(0); w32(0); w32(0); w32(0x10000); w32(0); w32(0); w32(0); w32(0x40000000); }

/* out — уже лежат: [место под ftyp+заголовок mdat = MP4_HEAD байт][кадры подряд].
   sizes, durs — по кадру (длительность в мс), syncs — номера ключевых (с 1).
   Возвращает общий размер файла. */
int mp4_write(unsigned char *out, unsigned max, unsigned data_len, int w, int h,
              const unsigned char *sps, int sps_len, const unsigned char *pps, int pps_len,
              const unsigned *sizes, const unsigned *durs, int n, const unsigned *syncs, int nsync)
{
    unsigned total_ms = 0;
    for (int i = 0; i < n; i++) total_ms += durs[i];
    mp = out; mend = out + max;
    unsigned char *b = box("ftyp"); wtag("isom"); w32(0x200); wtag("isom"); wtag("iso2"); wtag("avc1"); wtag("mp41"); box_end(b);
    w32(8 + data_len); wtag("mdat");                  /* = MP4_HEAD (32 + 8) */
    mp = out + MP4_HEAD + data_len;
    unsigned char *moov = box("moov");
    b = box("mvhd"); w32(0); w32(0); w32(0); w32(1000); w32(total_ms); w32(0x10000); w16(0x100); wzero(10); matrix(); wzero(24); w32(2); box_end(b);
    unsigned char *trak = box("trak");
    b = box("tkhd"); w32(3); w32(0); w32(0); w32(1); w32(0); w32(total_ms); wzero(8); w16(0); w16(0); w16(0); w16(0); matrix(); w32(w << 16); w32(h << 16); box_end(b);
    unsigned char *mdia = box("mdia");
    b = box("mdhd"); w32(0); w32(0); w32(0); w32(1000); w32(total_ms); w16(0x55C4); w16(0); box_end(b);
    b = box("hdlr"); w32(0); w32(0); wtag("vide"); wzero(12); { const char *s = "Runix screen"; while (*s) w8(*s++); w8(0); } box_end(b);
    unsigned char *minf = box("minf");
    b = box("vmhd"); w32(1); w16(0); w16(0); w16(0); w16(0); box_end(b);
    unsigned char *dinf = box("dinf"); unsigned char *dref = box("dref"); w32(0); w32(1); b = box("url "); w32(1); box_end(b); box_end(dref); box_end(dinf);
    unsigned char *stbl = box("stbl");
    unsigned char *stsd = box("stsd"); w32(0); w32(1);
    unsigned char *avc1 = box("avc1"); wzero(6); w16(1); wzero(16); w16(w); w16(h); w32(0x480000); w32(0x480000); w32(0); w16(1);
    { const char *s = "Runix H.264"; int l = 0; while (s[l]) l++; w8(l); for (int i = 0; i < 31; i++) w8(i < l ? s[i] : 0); }
    w16(24); w16(0xFFFF);
    b = box("avcC"); w8(1); w8(sps[1]); w8(sps[2]); w8(sps[3]); w8(0xFF); w8(0xE1);
    w16(sps_len); for (int i = 0; i < sps_len; i++) w8(sps[i]);
    w8(1); w16(pps_len); for (int i = 0; i < pps_len; i++) w8(pps[i]);
    box_end(b); box_end(avc1); box_end(stsd);
    b = box("stts"); w32(0);                          /* длительности: подряд одинаковые — одной записью */
    { unsigned char *cnt = mp; w32(0); int runs = 0;
      for (int i = 0; i < n; ) { int j = i; while (j < n && durs[j] == durs[i]) j++; w32(j - i); w32(durs[i]); runs++; i = j; }
      cnt[0] = runs >> 24; cnt[1] = runs >> 16; cnt[2] = runs >> 8; cnt[3] = runs; }
    box_end(b);
    b = box("stss"); w32(0); w32(nsync); for (int i = 0; i < nsync; i++) w32(syncs[i]); box_end(b);
    b = box("stsc"); w32(0); w32(1); w32(1); w32(n); w32(1); box_end(b);   /* один кусок со всеми кадрами */
    b = box("stsz"); w32(0); w32(0); w32(n); for (int i = 0; i < n; i++) w32(sizes[i]); box_end(b);
    b = box("stco"); w32(0); w32(1); w32(MP4_HEAD); box_end(b);
    box_end(stbl); box_end(minf); box_end(mdia); box_end(trak); box_end(moov);
    if (mp >= mend) return -1;
    return mp - out;
}
#endif
