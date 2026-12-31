/* ============================================================
   aac.c — свой декодер звука AAC-LC (ISO/IEC 14496-3) для Runix.
   Звук почти всех роликов MP4. Без чужого кода:
     - разбор кадра: SCE, CPE, LFE, DSE, FIL (CCE/PCE пропускаем);
     - коды Хаффмана 11 книг и масштабов (таблицы стандарта
       в tools/video/aac_tab.inc);
     - деквантование |q|^(4/3) * 2^((sf-100)/4), импульсы (pulse);
     - стерео M/S и интенсивное, шумовые полосы (PNS), TNS;
     - обратное MDCT через БПФ, окна sine и KBD, длинные и
       короткие блоки, наложение половин.
   Считает в float (сопроцессор x87; ядро сохраняет его при
   переключении задач). HE-AAC (SBR): играем основную часть.
   ============================================================ */
#include "aac.h"
#if __STDC_HOSTED__
#include <string.h>
#else
#include "runix.h"
#endif
#include "tools/video/aac_tab.inc"

/* x87: синус, косинус, корень — без математической библиотеки */
static double fsin_(double x) { double r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static double fcos_(double x) { double r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
static double fsqrt_(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
#define PI 3.14159265358979323846

/* ---------- биты ---------- */
int aac_dbg_pulse, aac_dbg_maxq, aac_dbg_pns, aac_dbg_is;
struct br { const unsigned char *p; int pos, size; };
static unsigned gb(struct br *b, int n)
{
    unsigned v = 0;
    while (n--) {
        int bit = b->pos < b->size ? (b->p[b->pos >> 3] >> (7 - (b->pos & 7))) & 1 : 0;
        v = (v << 1) | bit; b->pos++;
    }
    return v;
}
static unsigned peekb(struct br *b, int n) { int p = b->pos; unsigned v = gb(b, n); b->pos = p; return v; }

/* ---------- коды Хаффмана ---------- */
struct hc { unsigned code; unsigned char len; unsigned short idx; };
struct htab { struct hc *e; int n; };
#if __STDC_HOSTED__ || defined(IN_BOX)
static struct hc hmem[81 * 6 + 64 * 2 + 169 * 2 + 289 + 121];
#else
#define hmem ((struct hc *)(KBUF + 0x3D8000))         /* 11 КБ в свободном конце KBUF (после pow43): переменным модуля тесно */
#endif
static struct htab books[12], sfbook;
static int tabs_ready;
static unsigned noise_seed;                             /* начало — в tables(): у коробки переменных с начальным значением нет */
#if __STDC_HOSTED__ || defined(IN_BOX)
static float pow43[8192];
#else
#define pow43 ((float *)(KBUF + 0x3D0000))          /* 32 КБ в свободном конце KBUF: переменным модуля тесно */
#endif
static float gain4[4];
static float sine_l[1024], sine_s[128], kbd_l[1024], kbd_s[128];
static float tcos_l[512], tsin_l[512], tcos_s[64], tsin_s[64], pcos_l[512], psin_l[512], pcos_s[64], psin_s[64];
static unsigned short rev_l[512], rev_s[64];   /* БПФ на M/2: 512 и 64 */

static void hsort(struct htab *t)
{
    for (int i = 1; i < t->n; i++) {                   /* вставками: по длине кода */
        struct hc x = t->e[i]; int j = i - 1;
        while (j >= 0 && t->e[j].len > x.len) { t->e[j + 1] = t->e[j]; j--; }
        t->e[j + 1] = x;
    }
}
static int hread(struct br *b, struct htab *t)
{
    for (int i = 0; i < t->n; i++) {
        if (peekb(b, t->e[i].len) == t->e[i].code) { b->pos += t->e[i].len; return t->e[i].idx; }
    }
    return -1;
}
static double bessel_i0(double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 60; k++) { t *= (x / 2) / k; s += t * t; }
    return s;
}
static void kbd(float *w, int n, double alpha)          /* окно Кайзера-Бесселя: n — половина */
{
    static double sum[1025];                        /* статично: стек задачи в Runix всего 16 КБ */
    double tot = 0;
    for (int i = 0; i <= n; i++) {
        double r = 2.0 * i / n - 1.0;
        tot += bessel_i0(PI * alpha * fsqrt_(1.0 - r * r));
        sum[i] = tot;
    }
    for (int i = 0; i < n; i++) w[i] = (float)fsqrt_(sum[i] / tot);
}
static void tables(void)
{
    if (tabs_ready) return;
    static const unsigned short *codes[12] = { 0, aac_codes1, aac_codes2, aac_codes3, aac_codes4, aac_codes5, aac_codes6, aac_codes7, aac_codes8, aac_codes9, aac_codes10, aac_codes11 };
    static const unsigned char *bits[12] = { 0, aac_bits1, aac_bits2, aac_bits3, aac_bits4, aac_bits5, aac_bits6, aac_bits7, aac_bits8, aac_bits9, aac_bits10, aac_bits11 };
    static const int sizes[12] = { 0, 81, 81, 81, 81, 81, 81, 64, 64, 169, 169, 289 };
    int used = 0;
    for (int k = 1; k < 12; k++) {
        books[k].e = hmem + used; books[k].n = sizes[k];
        for (int i = 0; i < sizes[k]; i++) { books[k].e[i].code = codes[k][i]; books[k].e[i].len = bits[k][i]; books[k].e[i].idx = i; }
        used += sizes[k];
        hsort(&books[k]);
    }
    sfbook.e = hmem + used; sfbook.n = 121;
    for (int i = 0; i < 121; i++) { sfbook.e[i].code = aac_sf_code[i]; sfbook.e[i].len = aac_sf_bits[i]; sfbook.e[i].idx = i; }
    hsort(&sfbook);
    for (int i = 0; i < 8192; i++) {                    /* i^(4/3) = i * кубический корень (Ньютон) */
        double x = i, c = x > 1 ? x / 3 : x;
        for (int k = 0; k < 40 && x > 0; k++) c = c - (c * c * c - x) / (3 * c * c);
        pow43[i] = (float)(x * c);
    }
    gain4[0] = 1.0f; gain4[1] = 1.18920711500272f; gain4[2] = 1.41421356237310f; gain4[3] = 1.68179283050743f;
    for (int i = 0; i < 1024; i++) sine_l[i] = (float)fsin_(PI / 2048 * (i + 0.5));
    for (int i = 0; i < 128; i++) sine_s[i] = (float)fsin_(PI / 256 * (i + 0.5));
    kbd(kbd_l, 1024, 4.0); kbd(kbd_s, 128, 6.0);
    for (int i = 0; i < 512; i++) { double a = -PI * (4 * i + 1) / (4 * 1024); tcos_l[i] = (float)fcos_(a); tsin_l[i] = (float)fsin_(a); }   /* exp(-i pi (4k+1) / 4M) */
    for (int i = 0; i < 64; i++) { double a = -PI * (4 * i + 1) / (4 * 128); tcos_s[i] = (float)fcos_(a); tsin_s[i] = (float)fsin_(a); }
    for (int i = 0; i < 512; i++) { double a = -PI * i / 1024; pcos_l[i] = (float)fcos_(a); psin_l[i] = (float)fsin_(a); }   /* после БПФ: exp(-i pi k / M) */
    for (int i = 0; i < 64; i++) { double a = -PI * i / 128; pcos_s[i] = (float)fcos_(a); psin_s[i] = (float)fsin_(a); }
    for (int i = 0; i < 512; i++) { int r = 0; for (int b = 0; b < 9; b++) if (i & (1 << b)) r |= 1 << (8 - b); rev_l[i] = r; }   /* БПФ на 512 */
    for (int i = 0; i < 64; i++) { int r = 0; for (int b = 0; b < 6; b++) if (i & (1 << b)) r |= 1 << (5 - b); rev_s[i] = r; }     /* БПФ на 64 */
    noise_seed = 0x1F2E3D4C; tabs_ready = 1;
}
static float sf_gain(int sf)                            /* 2^((sf-100)/4) */
{
    int e = sf - 100, q = e >> 2;                       /* целая часть (вниз) */
    float g = gain4[e & 3];
    if (q > 0) while (q--) g *= 2.0f; else while (q++ < 0) g *= 0.5f;
    return g;
}

/* ---------- обратное MDCT (через комплексное БПФ на n/4 точек) ---------- */
struct cpx { float re, im; };
static void fft(struct cpx *z, int n)                   /* прямое БПФ, вход уже в бит-обратном порядке */
{
    for (int len = 2; len <= n; len <<= 1) {
        double a = -2 * PI / len;
        float wr = (float)fcos_(a), wi = (float)fsin_(a);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int j = 0; j < len / 2; j++) {
                struct cpx *u = &z[i + j], *v = &z[i + j + len / 2];
                float tr = v->re * cr - v->im * ci, ti = v->re * ci + v->im * cr;
                v->re = u->re - tr; v->im = u->im - ti;
                u->re += tr; u->im += ti;
                float nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
}
/* in: M = n/2 коэффициентов, out: n точек (n = 2048 или 256).
   x[i] = (1/M) * сумма X[k] cos(pi/M (i + M/2 + 1/2)(k + 1/2)) — формула стандарта (2/N).
   Сначала DCT-IV: y[m] = сумма X[k] cos(pi/M (m + 1/2)(k + 1/2)), её — через БПФ на M/2,
   потом x — из y по симметриям: y[2M-1-m] = -y[m], y[m+2M] = -y[m]. */
static void imdct(const float *in, float *out, int n)
{
    int M = n >> 1, h = M >> 1;
    const float *tc = n == 2048 ? tcos_l : tcos_s, *ts = n == 2048 ? tsin_l : tsin_s;
    const float *pc = n == 2048 ? pcos_l : pcos_s, *ps = n == 2048 ? psin_l : psin_s;
    const unsigned short *rev = n == 2048 ? rev_l : rev_s;
    static struct cpx z[512];                       /* статично: стек задачи мал */
    static float y[1024];
    for (int k = 0; k < h; k++) {                       /* (X[2k] + i X[M-1-2k]) * w[k], w = exp(-i pi (4k+1) / 4M) */
        float a = in[2 * k], b = in[M - 1 - 2 * k];
        int j = rev[k];
        z[j].re = a * tc[k] - b * ts[k];
        z[j].im = a * ts[k] + b * tc[k];
    }
    fft(z, h);
    for (int k = 0; k < h; k++) {
        float re = z[k].re * pc[k] - z[k].im * ps[k], im = z[k].re * ps[k] + z[k].im * pc[k];
        y[2 * k] = re; y[M - 1 - 2 * k] = -im;
    }
    float sc = 1.0f / M;
    for (int i = 0; i < n; i++) {
        int m = i + h;
        out[i] = sc * (m < M ? y[m] : m < 2 * M ? -y[2 * M - 1 - m] : -y[m - 2 * M]);
    }
}

/* ---------- один канал ---------- */
struct ics {
    int win_seq, win_shape, max_sfb, ngroups, glen[8], nwin, nswb;
    const unsigned short *swb;
    unsigned char cb[8][64];
    int sf[8][64];
    float coef[1024];
    int tns_on, n_filt[8], tlen[8][4], order[8][4], dir[8][4];
    float tcoef[8][4][20];
};

static int ics_info(struct aac *a, struct br *b, struct ics *s)
{
    gb(b, 1);
    s->win_seq = gb(b, 2); s->win_shape = gb(b, 1);
    s->ngroups = 1; s->glen[0] = 1;
    if (s->win_seq == 2) {
        s->max_sfb = gb(b, 4);
        int grp = gb(b, 7);
        for (int i = 0; i < 7; i++) {
            if (grp & (1 << (6 - i))) s->glen[s->ngroups - 1]++;
            else s->glen[s->ngroups++] = 1;
        }
        s->nwin = 8; s->swb = aac_swb_short[a->sfi]; s->nswb = aac_nswb_short[a->sfi];
    } else {
        s->max_sfb = gb(b, 6);
        if (gb(b, 1)) { a->err = "AAC prediction (Main/LTP)"; return -1; }
        s->nwin = 1; s->swb = aac_swb_long[a->sfi]; s->nswb = aac_nswb_long[a->sfi];
    }
    if (s->max_sfb > s->nswb) { a->err = "bad max_sfb"; return -1; }
    return 0;
}

static int ics_body(struct aac *a, struct br *b, struct ics *s, int common)
{
    int global = gb(b, 8);
    if (!common && ics_info(a, b, s) < 0) return -1;
    /* разделы: какая книга на какие полосы */
    int lb = s->nwin == 8 ? 3 : 5, esc = (1 << lb) - 1;
    for (int g = 0; g < s->ngroups; g++) {
        int k = 0;
        while (k < s->max_sfb) {
            int c = gb(b, 4), len = 0, inc;
            if (c == 12) { a->err = "bad codebook"; return -1; }
            while ((inc = gb(b, lb)) == esc) len += esc;
            len += inc;
            if (k + len > s->max_sfb) { a->err = "bad section"; return -1; }
            for (int i = 0; i < len; i++) s->cb[g][k + i] = c;
            k += len;
        }
        for (; k < 64; k++) s->cb[g][k] = 0;
    }
    /* масштабы */
    int sf = global, is_pos = 0, noise = global - 90, first_noise = 1;
    for (int g = 0; g < s->ngroups; g++)
        for (int k = 0; k < s->max_sfb; k++) {
            int c = s->cb[g][k];
            if (c == 0) s->sf[g][k] = 0;
            else if (c == 14 || c == 15) { is_pos += hread(b, &sfbook) - 60; s->sf[g][k] = is_pos; }
            else if (c == 13) {
                if (first_noise) { noise += (int)gb(b, 9) - 256; first_noise = 0; }
                else noise += hread(b, &sfbook) - 60;
                s->sf[g][k] = noise;
            } else {
                int d = hread(b, &sfbook);
                if (d < 0) { a->err = "bad scalefactor"; return -1; }
                sf += d - 60;
                if (sf < 0 || sf > 255) { a->err = "scalefactor out of range"; return -1; }
                s->sf[g][k] = sf;
            }
        }
    /* импульсы */
    int pulse = gb(b, 1), np = 0, pstart = 0, poff[4], pamp[4];
    if (pulse) {
        if (s->nwin == 8) { a->err = "pulse in short window"; return -1; }
        np = gb(b, 2) + 1; pstart = gb(b, 6);
        for (int i = 0; i < np; i++) { poff[i] = gb(b, 5); pamp[i] = gb(b, 4); }
    }
    /* TNS */
    s->tns_on = gb(b, 1);
    if (s->tns_on) {
        int is8 = s->nwin == 8;
        for (int w = 0; w < s->nwin; w++) {
            s->n_filt[w] = gb(b, is8 ? 1 : 2);
            if (!s->n_filt[w]) continue;
            int res = gb(b, 1);
            for (int f = 0; f < s->n_filt[w]; f++) {
                s->tlen[w][f] = gb(b, is8 ? 4 : 6);
                s->order[w][f] = gb(b, is8 ? 3 : 5);
                if (s->order[w][f] > (is8 ? 7 : 12)) { a->err = "bad TNS order"; return -1; }
                if (!s->order[w][f]) continue;
                s->dir[w][f] = gb(b, 1);
                int comp = gb(b, 1), clen = res + 3 - comp, rbits = res + 3;
                double iq = ((1 << (rbits - 1)) - 0.5) / (PI / 2), iqm = ((1 << (rbits - 1)) + 0.5) / (PI / 2);
                for (int i = 0; i < s->order[w][f]; i++) {
                    int v = gb(b, clen);
                    if (v & (1 << (clen - 1))) v -= 1 << clen;
                    s->tcoef[w][f][i] = (float)fsin_(v / (v >= 0 ? iq : iqm));
                }
            }
        }
    }
    if (gb(b, 1)) { a->err = "gain control (SSR)"; return -1; }
    /* спектр */
    memset(s->coef, 0, sizeof(s->coef));
    int win0 = 0;
    for (int g = 0; g < s->ngroups; g++) {
        for (int k = 0; k < s->max_sfb; k++) {
            int c = s->cb[g][k], w0 = s->swb[k], w1 = s->swb[k + 1];
            for (int w = win0; w < win0 + s->glen[g]; w++) {
                float *dst = s->coef + w * 128;
                if (c == 0 || c >= 13) continue;
                int dim = c < 5 ? 4 : 2, uns = c == 3 || c == 4 || c >= 7;
                int lav = c < 3 ? 1 : c < 5 ? 2 : c < 7 ? 4 : c < 9 ? 7 : c < 11 ? 12 : 16;
                int mod = uns ? lav + 1 : 2 * lav + 1, off = uns ? 0 : lav;
                for (int i = w0; i < w1; i += dim) {
                    int idx = hread(b, &books[c]);
                    if (idx < 0) { a->err = "bad spectral code"; return -1; }
                    int v[4];
                    if (dim == 4) { v[0] = idx / (mod * mod * mod) - off; v[1] = (idx / (mod * mod)) % mod - off; v[2] = (idx / mod) % mod - off; v[3] = idx % mod - off; }
                    else { v[0] = idx / mod - off; v[1] = idx % mod - off; }
                    if (uns) for (int j = 0; j < dim; j++) if (v[j] && gb(b, 1)) v[j] = -v[j];
                    if (c == 11) for (int j = 0; j < dim; j++) {
                        int av = v[j] < 0 ? -v[j] : v[j];
                        if (av == 16) {
                            int n = 0;
                            while (gb(b, 1)) { if (++n > 8) { a->err = "bad escape"; return -1; } }
                            av = (1 << (n + 4)) + gb(b, n + 4);
                            v[j] = v[j] < 0 ? -av : av;
                        }
                    }
                    for (int j = 0; j < dim; j++) dst[i + j] = (float)v[j];   /* пока целые: импульсы прибавятся ниже */
                }
            }
        }
        win0 += s->glen[g];
    }
    for (int i = 0; i < 1024; i++) { int q = (int)(s->coef[i] < 0 ? -s->coef[i] : s->coef[i]); if (q > aac_dbg_maxq) aac_dbg_maxq = q; }
    if (pulse) aac_dbg_pulse++;
    if (pulse) {
        int k = s->swb[pstart];
        for (int i = 0; i < np; i++) {
            k += poff[i];
            if (k >= 1024) break;
            if (s->coef[k] > 0) s->coef[k] += pamp[i]; else s->coef[k] -= pamp[i];
        }
    }
    /* деквантование и масштаб */
    win0 = 0;
    for (int g = 0; g < s->ngroups; g++) {
        for (int k = 0; k < s->max_sfb; k++) {
            int c = s->cb[g][k];
            if (c == 0 || c >= 13) continue;
            float gn = sf_gain(s->sf[g][k]);
            for (int w = win0; w < win0 + s->glen[g]; w++)
                for (int i = s->swb[k]; i < s->swb[k + 1]; i++) {
                    float q = s->coef[w * 128 + i];
                    int aq = (int)(q < 0 ? -q : q);
                    float r = aq < 8192 ? pow43[aq] : pow43[8191];
                    s->coef[w * 128 + i] = (q < 0 ? -r : r) * gn;
                }
        }
        win0 += s->glen[g];
    }
    return 0;
}

static void pns(struct ics *s)                          /* шумовые полосы */
{
    int win0 = 0;
    for (int g = 0; g < s->ngroups; g++) {
        for (int k = 0; k < s->max_sfb; k++) {
            if (s->cb[g][k] != 13) continue;
            aac_dbg_pns++;
            float gn = sf_gain(s->sf[g][k] + 100);
            for (int w = win0; w < win0 + s->glen[g]; w++) {
                float *c = s->coef + w * 128;
                double e = 0;
                for (int i = s->swb[k]; i < s->swb[k + 1]; i++) { noise_seed = noise_seed * 1664525 + 1013904223; c[i] = (float)(int)noise_seed; e += (double)c[i] * c[i]; }
                float sc = e > 0 ? (float)(gn / fsqrt_(e)) : 0;
                for (int i = s->swb[k]; i < s->swb[k + 1]; i++) c[i] *= sc;
            }
        }
        win0 += s->glen[g];
    }
}

int aac_dbg_notns;
static void tns(struct aac *a, struct ics *s)
{
    if (!s->tns_on || aac_dbg_notns) return;
    int maxb = s->nwin == 8 ? aac_tns_short[a->sfi] : aac_tns_long[a->sfi];
    int mmm = maxb < s->max_sfb ? maxb : s->max_sfb;
    if (!mmm) return;
    for (int w = 0; w < s->nwin; w++) {
        int bottom = s->nswb;
        for (int f = 0; f < s->n_filt[w]; f++) {
            int top = bottom;
            bottom = top - s->tlen[w][f]; if (bottom < 0) bottom = 0;
            int order = s->order[w][f];
            if (!order) continue;
            float lpc[20];
            for (int i = 0; i < order; i++) {                   /* коэффициенты отражения -> фильтр */
                float r = s->tcoef[w][f][i];                      /* знак: проверено против декодера Apple (93 дБ) */
                lpc[i] = r;
                for (int j = 0; j < (i + 1) >> 1; j++) {
                    float fj = lpc[j], bj = lpc[i - 1 - j];
                    lpc[j] = fj + r * bj;
                    lpc[i - 1 - j] = bj + r * fj;
                }
            }
            int start = s->swb[bottom < mmm ? bottom : mmm], end = s->swb[top < mmm ? top : mmm], size = end - start, inc = 1;
            if (size <= 0) continue;
            if (s->dir[w][f]) { inc = -1; start = end - 1; }
            float *c = s->coef + w * 128;
            for (int m = 0; m < size; m++, start += inc)
                for (int i = 1; i <= (m < order ? m : order); i++) c[start] -= c[start - i * inc] * lpc[i - 1];
        }
    }
}

/* окна и наложение: out — 1024 готовых точек канала ch */
int aac_dbg_seq[2], aac_dbg_tns[2], aac_dbg_shape[2];
static void synth(struct aac *a, struct ics *s, int ch, float *out)
{
    aac_dbg_seq[ch] = s->win_seq; aac_dbg_tns[ch] = s->tns_on; aac_dbg_shape[ch] = s->win_shape * 10 + a->prev_shape[ch];
    static float buf[2048], tmp[256];
    const float *lw_prev = a->prev_shape[ch] ? kbd_l : sine_l, *lw = s->win_shape ? kbd_l : sine_l;
    const float *sw_prev = a->prev_shape[ch] ? kbd_s : sine_s, *sw = s->win_shape ? kbd_s : sine_s;
    if (s->win_seq == 2) {
        memset(buf, 0, sizeof(buf));
        for (int w = 0; w < 8; w++) {
            imdct(s->coef + w * 128, tmp, 256);
            const float *l = w == 0 ? sw_prev : sw;
            float *d = buf + 448 + w * 128;
            for (int i = 0; i < 128; i++) { d[i] += tmp[i] * l[i]; d[128 + i] += tmp[128 + i] * sw[127 - i]; }
        }
    } else {
        imdct(s->coef, buf, 2048);
        if (s->win_seq == 3) {                         /* LONG_STOP */
            for (int i = 0; i < 448; i++) buf[i] = 0;
            for (int i = 0; i < 128; i++) buf[448 + i] *= sw_prev[i];
        } else for (int i = 0; i < 1024; i++) buf[i] *= lw_prev[i];
        if (s->win_seq == 1) {                         /* LONG_START */
            for (int i = 0; i < 128; i++) buf[1472 + i] *= sw[127 - i];
            for (int i = 1600; i < 2048; i++) buf[i] = 0;
        } else for (int i = 0; i < 1024; i++) buf[1024 + i] *= lw[1023 - i];
    }
    for (int i = 0; i < 1024; i++) { out[i] = buf[i] + a->overlap[ch][i]; a->overlap[ch][i] = buf[1024 + i]; }
    a->prev_shape[ch] = s->win_shape;
}

int aac_init(struct aac *a, const unsigned char *cfg, int len)
{
    static const int rates[13] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
    memset(a, 0, sizeof(*a));
    tables();
    struct br b = { cfg, 0, len * 8 };
    int aot = gb(&b, 5);
    if (aot == 31) aot = 32 + gb(&b, 6);
    a->sfi = gb(&b, 4);
    if (a->sfi == 15) { gb(&b, 24); a->err = "AAC: unusual sample rate"; return -1; }
    a->chans = gb(&b, 4);
    if (aot == 5 || aot == 29) {                       /* HE-AAC: основа — обычный AAC с половинной частотой */
        int e = gb(&b, 4); if (e == 15) gb(&b, 24);
        aot = gb(&b, 5);
    }
    a->aot = aot;
    if (aot != 2) { a->err = "AAC: only AAC-LC"; return -1; }
    if (gb(&b, 1)) { a->err = "AAC: 960 frames"; return -1; }
    if (a->sfi > 12) { a->err = "AAC: bad rate"; return -1; }
    a->rate = rates[a->sfi];
    if (a->chans == 0) a->chans = 2;
    a->ok = 1;
    return 0;
}

int aac_decode(struct aac *a, const unsigned char *frame, int len, short *out)
{
    static struct ics ch[2];
    static float pcm[2][1024], extra[1024];
    struct br b = { frame, 0, len * 8 };
    int got = 0, have_extra = 0;
    if (!a->ok) return -1;
    for (int guard = 0; guard < 32; guard++) {
        int id = gb(&b, 3);
        if (id == 7) break;                            /* END */
        if (id == 0 || id == 3) {                      /* SCE, LFE */
            gb(&b, 4);
            struct ics *s = &ch[got < 2 ? got : 1];
            if (ics_body(a, &b, s, 0) < 0) return -1;
            pns(s); tns(a, s);
            if (got < 2 && id == 0) { synth(a, s, got, pcm[got]); got++; }
            else if (got >= 2 || id == 3) { /* лишний канал (центр/НЧ в 5.1) — пропускаем */ }
        } else if (id == 1) {                          /* CPE */
            gb(&b, 4);
            if (got >= 2) { a->err = "AAC: more than 2 channels"; break; }
            struct ics *L = &ch[0], *R = &ch[1];
            int common = gb(&b, 1), ms = 0;
            unsigned char msu[8][64];
            memset(msu, 0, sizeof(msu));
            if (common) {
                if (ics_info(a, &b, L) < 0) return -1;
                *R = *L;
                ms = gb(&b, 2);
                if (ms == 1) for (int g = 0; g < L->ngroups; g++) for (int k = 0; k < L->max_sfb; k++) msu[g][k] = gb(&b, 1);
                if (ms == 2) memset(msu, 1, sizeof(msu));
            }
            if (got == 1) { memcpy(extra, pcm[0], sizeof(extra)); have_extra = 1; got = 0; }   /* был центр (SCE): подмешаем */
            if (ics_body(a, &b, L, common) < 0) return -1;
            if (common) { R->win_seq = L->win_seq; R->win_shape = L->win_shape; R->max_sfb = L->max_sfb; R->ngroups = L->ngroups;
                          for (int g = 0; g < 8; g++) R->glen[g] = L->glen[g]; R->nwin = L->nwin; R->swb = L->swb; R->nswb = L->nswb; }
            if (ics_body(a, &b, R, common) < 0) return -1;
            if (common && ms) {                         /* M/S: L = M + S, R = M - S */
                int w0 = 0;
                for (int g = 0; g < L->ngroups; g++) {
                    for (int k = 0; k < L->max_sfb; k++) {
                        if (!msu[g][k] || L->cb[g][k] >= 13 || R->cb[g][k] >= 13) continue;
                        for (int w = w0; w < w0 + L->glen[g]; w++)
                            for (int i = L->swb[k]; i < L->swb[k + 1]; i++) {
                                float m = L->coef[w * 128 + i], s = R->coef[w * 128 + i];
                                L->coef[w * 128 + i] = m + s; R->coef[w * 128 + i] = m - s;
                            }
                    }
                    w0 += L->glen[g];
                }
            }
            {                                           /* интенсивное стерео: правый = левый * масштаб */
                int w0 = 0;
                for (int g = 0; g < R->ngroups; g++) {
                    for (int k = 0; k < R->max_sfb; k++) {
                        int c = R->cb[g][k];
                        if (c != 14 && c != 15) continue;
                        aac_dbg_is++;
                        float sc = sf_gain(100 - R->sf[g][k]) * (c == 15 ? 1.0f : -1.0f);
                        if (ms && msu[g][k]) sc = -sc;              /* при M/S (1 — по полосам, 2 — везде) знак обратный */
                        for (int w = w0; w < w0 + R->glen[g]; w++)
                            for (int i = R->swb[k]; i < R->swb[k + 1]; i++) R->coef[w * 128 + i] = L->coef[w * 128 + i] * sc;
                    }
                    w0 += R->glen[g];
                }
            }
            pns(L); pns(R);
            tns(a, L); tns(a, R);
            synth(a, L, 0, pcm[0]); synth(a, R, 1, pcm[1]);
            got = 2;
        } else if (id == 4) {                          /* DSE: данные — пропустить */
            gb(&b, 4);
            int align = gb(&b, 1), cnt = gb(&b, 8);
            if (cnt == 255) cnt += gb(&b, 8);
            if (align) b.pos = (b.pos + 7) & ~7;
            b.pos += cnt * 8;
        } else if (id == 6) {                          /* FIL: заполнение (SBR) — пропустить */
            int cnt = gb(&b, 4);
            if (cnt == 15) cnt += gb(&b, 8) - 1;
            b.pos += cnt * 8;
        } else { a->err = "AAC: CCE/PCE not supported"; return -1; }
        if (b.pos > b.size) { a->err = "AAC: frame too short"; return -1; }
    }
    if (!got) return 0;
    for (int i = 0; i < 1024; i++) {
        float l = pcm[0][i], r = got > 1 ? pcm[1][i] : l;
        if (have_extra) { l += extra[i] * 0.7071f; r += extra[i] * 0.7071f; }
        int li = (int)(l + (l < 0 ? -0.5f : 0.5f)), ri = (int)(r + (r < 0 ? -0.5f : 0.5f));
        out[i * 2] = li < -32768 ? -32768 : li > 32767 ? 32767 : li;
        out[i * 2 + 1] = ri < -32768 ? -32768 : ri > 32767 ? 32767 : ri;
    }
    return 1024;
}
