/* rzip.c — сжать файл в zlib (deflate) плотнее, чем zlib -9: тот же формат, распаковщик ядра прежний. (4.6)
   Идея: не "первое длинное совпадение", а самый дешёвый путь по всему файлу. Цена каждого хода — в битах
   по кодам Хаффмана прошлого прохода; проходов много, файл разрезан на блоки со своими кодами.
   cc -O2 tools/rzip.c -o build/rzip ; build/rzip ВХОД ВЫХОД */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned char u8; typedef unsigned u32;
static u8 *d; static int n;
static const int LB[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258}, LX[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const int DB[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577}, DX[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static u8 lsym[259], dsym[32769];
struct m { unsigned short len, dist; };
static struct m *M; static int *Mi;                         /* совпадения места p: M[Mi[p]..Mi[p+1]) — длина растёт, расстояние тоже */
static void matches(void)
{
    int *head = malloc(65536 * 4), *prev = malloc(n * 4 + 4), cap = 1 << 20, k = 0;
    memset(head, -1, 65536 * 4); M = malloc(cap * sizeof *M); Mi = malloc((n + 1) * 4);
    for (int p = 0; p < n; p++) {
        Mi[p] = k;
        if (p + 3 > n) continue;
        u32 h = ((d[p] | d[p + 1] << 8 | d[p + 2] << 16) * 2654435761u) >> 16;
        int best = 2, max = n - p < 258 ? n - p : 258, depth = 8192;
        for (int q = head[h]; q >= 0 && p - q <= 32768 && depth-- && best < max; q = prev[q]) {
            if (d[q + best] != d[p + best]) continue;
            int l = 0; while (l < max && d[q + l] == d[p + l]) l++;
            if (l > best) { best = l; if (k + 2 > cap) M = realloc(M, (cap *= 2) * sizeof *M); M[k].len = l; M[k].dist = p - q; k++; }
        }
        prev[p] = head[h]; head[h] = p;
    }
    Mi[n] = k; free(head); free(prev);
}
/* длины кодов не больше max бит (метод "упаковки и слияния") */
static void lengths(const u32 *f, int cnt, int max, u8 *out)
{
    struct it { unsigned long long w; int a, b, s; } *pool = malloc((max + 1) * 2 * cnt * sizeof *pool + 64);
    int *sy = malloc(cnt * 4 + 4), k = 0, pn = 0;
    memset(out, 0, cnt);
    for (int i = 0; i < cnt; i++) if (f[i]) sy[k++] = i;
    if (k < 2) { if (k) out[sy[0]] = 1; free(pool); free(sy); return; }
    for (int i = 1; i < k; i++) { int v = sy[i], j = i; while (j && f[sy[j - 1]] > f[v]) { sy[j] = sy[j - 1]; j--; } sy[j] = v; }
    int *cur = malloc(4 * k * 4), *nx = malloc(4 * k * 4), cn = 0;
    for (int lv = 0; lv < max; lv++) {
        int *pk = malloc(2 * k * 4 + 4), np = 0;
        for (int i = 0; i + 1 < cn; i += 2) { pool[pn] = (struct it){ pool[cur[i]].w + pool[cur[i + 1]].w, cur[i], cur[i + 1], -1 }; pk[np++] = pn++; }
        int a = 0, b = 0, o = 0;
        while (a < k || b < np) {
            if (b >= np || (a < k && f[sy[a]] <= pool[pk[b]].w)) { pool[pn] = (struct it){ f[sy[a]], -1, -1, sy[a] }; nx[o++] = pn++; a++; }
            else nx[o++] = pk[b++];
        }
        free(pk); cn = o; int *t = cur; cur = nx; nx = t;
    }
    int *st = malloc(pn * 4 + 4);
    for (int i = 0; i < 2 * k - 2; i++) { int sp = 0; st[sp++] = cur[i]; while (sp) { int x = st[--sp]; if (pool[x].s >= 0) out[pool[x].s]++; else { st[sp++] = pool[x].a; st[sp++] = pool[x].b; } } }
    free(st); free(cur); free(nx); free(pool); free(sy);
}
static u8 *ob; static size_t on; static u32 bb; static int bn;
static void bits(u32 v, int c) { while (c--) { bb |= (v & 1) << bn; v >>= 1; if (++bn == 8) { ob[on++] = bb; bb = 0; bn = 0; } } }
static void codes(const u8 *l, int cnt, u32 *c) { int bc[16] = { 0 }; u32 nc[16], x = 0; for (int i = 0; i < cnt; i++) bc[l[i]]++; bc[0] = 0; for (int i = 1; i < 16; i++) nc[i] = x = (x + bc[i - 1]) << 1; for (int i = 0; i < cnt; i++) if (l[i]) { u32 v = nc[l[i]]++, r = 0; for (int b = 0; b < l[i]; b++) r = r << 1 | (v >> b & 1); c[i] = r; } }
/* заголовок блока: длины кодов, сжатые повторами; вернуть цену в битах, write — ещё и записать */
static int header(const u8 *ll, const u8 *dl, int write)
{
    static const u8 ord[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    int hl = 286, hd = 30; while (hl > 257 && !ll[hl - 1]) hl--; while (hd > 1 && !dl[hd - 1]) hd--;
    u8 a[320]; memcpy(a, ll, hl); memcpy(a + hl, dl, hd); int t = hl + hd, best = 1 << 30, bm = 0;
    for (int pass = 0; pass < 9; pass++) {                 /* 8 способов повторов, потом запись лучшим */
        int md = pass == 8 ? bm : pass; if (pass == 8 && !write) break;
        int s[320], x[320], k = 0; u32 f[19] = { 0 };
        for (int i = 0; i < t; ) {
            int r = 1; while (i + r < t && a[i + r] == a[i]) r++;
            int left = r;
            if (!a[i]) { while (left >= 11 && !(md & 1)) { int q = left > 138 ? 138 : left; s[k] = 18; x[k++] = q - 11; left -= q; } while (left >= 3 && !(md & 2)) { int q = left > 10 ? 10 : left; s[k] = 17; x[k++] = q - 3; left -= q; } while (left--) { s[k] = 0; x[k++] = 0; } }
            else { s[k] = a[i]; x[k++] = 0; left--; while (left >= 3 && !(md & 4)) { int q = left > 6 ? 6 : left; s[k] = 16; x[k++] = q - 3; left -= q; } while (left-- > 0) { s[k] = a[i]; x[k++] = 0; } }
            i += r;
        }
        for (int i = 0; i < k; i++) f[s[i]]++;
        u8 cl[19]; lengths(f, 19, 7, cl);
        int hc = 19; while (hc > 4 && !cl[ord[hc - 1]]) hc--;
        int c = 14 + hc * 3; for (int i = 0; i < k; i++) c += cl[s[i]] + (s[i] == 16 ? 2 : s[i] == 17 ? 3 : s[i] == 18 ? 7 : 0);
        if (pass < 8) { if (c < best) { best = c; bm = pass; } continue; }
        u32 cc[19]; codes(cl, 19, cc);
        bits(hl - 257, 5); bits(hd - 1, 5); bits(hc - 4, 4); for (int i = 0; i < hc; i++) bits(cl[ord[i]], 3);
        for (int i = 0; i < k; i++) { bits(cc[s[i]], cl[s[i]]); if (s[i] > 15) bits(x[i], s[i] == 16 ? 2 : s[i] == 17 ? 3 : 7); }
    }
    return best;
}
struct st { u32 l[286], d[30]; };
static double price(struct st *s, u8 *ll, u8 *dl)
{
    s->l[256] = 1; u32 dd[30]; memcpy(dd, s->d, sizeof dd); int nz = 0; for (int i = 0; i < 30; i++) nz += !!dd[i];
    for (int i = 0; nz < 2 && i < 30; i++) if (!dd[i]) { dd[i] = 1; nz++; }   /* два кода расстояний — всегда полный набор */
    lengths(s->l, 286, 15, ll); lengths(dd, 30, 15, dl);
    double c = 3 + header(ll, dl, 0);
    for (int i = 0; i < 286; i++) c += (double)s->l[i] * (ll[i] + (i > 256 ? LX[i - 257] : 0));
    for (int i = 0; i < 30; i++) c += (double)s->d[i] * (dl[i] + DX[i]);
    return c;
}
#include <math.h>
#define SEG 4096
int main(int c, char **v)
{
    FILE *f = c > 2 ? fopen(v[1], "rb") : 0; if (!f) return 1;
    fseek(f, 0, 2); n = ftell(f); rewind(f); d = malloc(n + 300); if (fread(d, 1, n, f) != (size_t)n) return 1; fclose(f);
    for (int i = 0; i < 29; i++) for (int l = LB[i]; l < (i < 28 ? LB[i + 1] : 259); l++) lsym[l] = i;
    for (int i = 0; i < 30; i++) for (int x = DB[i]; x < (i < 29 ? DB[i + 1] : 32769); x++) dsym[x] = i;
    matches();
    int S = n / SEG + 1, *blk = malloc(S * 4), B = 1, *bl = malloc((n + 1) * 4), *bd = malloc((n + 1) * 4), iters = c > 3 ? atoi(v[3]) : 24;
    double *cost = malloc((n + 2) * sizeof *cost), best = 1e300;
    float (*cl)[259] = malloc(S * sizeof *cl), (*lit)[256] = malloc(S * sizeof *lit), (*cd)[30] = malloc(S * sizeof *cd);
    int *pl = malloc((n + 1) * 4), *pd = malloc((n + 1) * 4), pn = 0, *kl = malloc((n + 1) * 4), *kd = malloc((n + 1) * 4), kn = 0, *kb = malloc(S * 4);
    for (int i = 0; i < S; i++) blk[i] = 0;
    for (int i = 0; i < 256; i++) lit[0][i] = 8; for (int l = 3; l < 259; l++) cl[0][l] = 7 + LX[lsym[l]]; for (int i = 0; i < 30; i++) cd[0][i] = 5 + DX[i];
    struct st *seg = malloc(S * sizeof *seg); u8 ll[286], dl[30];
    for (int it = 0; it < iters; it++) {
        cost[n] = 0;                                       /* самый дешёвый путь — с конца файла */
        for (int p = n - 1; p >= 0; p--) {
            int b = blk[p / SEG]; double bc = lit[b][d[p]] + cost[p + 1]; int L = 1, D = 0, l = 3;
            for (int i = Mi[p]; i < Mi[p + 1]; i++) { float dc = cd[b][dsym[M[i].dist]]; for (; l <= M[i].len; l++) { double x = dc + cl[b][l] + cost[p + l]; if (x < bc) { bc = x; L = l; D = M[i].dist; } } }
            cost[p] = bc; bl[p] = L; bd[p] = D;
        }
        memset(seg, 0, S * sizeof *seg); pn = 0;
        for (int p = 0; p < n; p += bl[p]) { struct st *s = &seg[p / SEG]; pl[pn] = bd[p] ? bl[p] : d[p]; pd[pn++] = bd[p]; if (bd[p]) { s->l[257 + lsym[bl[p]]]++; s->d[dsym[bd[p]]]++; } else s->l[d[p]]++; }
        /* блоки: соседние сливаем, пока это дешевле */
        int *st0 = malloc((S + 1) * 4), k = S; double *pr = malloc(S * sizeof *pr), *mg = malloc(S * sizeof *mg), tot = 0;
        for (int i = 0; i < S; i++) { st0[i] = i; pr[i] = price(&seg[i], ll, dl); }
        #define JOIN(i) ({ struct st j_ = seg[i]; for (int q = 0; q < 286; q++) j_.l[q] += seg[(i) + 1].l[q]; for (int q = 0; q < 30; q++) j_.d[q] += seg[(i) + 1].d[q]; j_; })
        for (int i = 0; i + 1 < k; i++) { struct st j = JOIN(i); mg[i] = price(&j, ll, dl) - pr[i] - pr[i + 1]; }
        while (k > 1) {
            int w = 0; for (int i = 1; i + 1 < k; i++) if (mg[i] < mg[w]) w = i;
            if (mg[w] >= 0) break;
            seg[w] = JOIN(w); pr[w] = price(&seg[w], ll, dl);
            for (int i = w + 1; i + 1 < k; i++) { seg[i] = seg[i + 1]; pr[i] = pr[i + 1]; st0[i] = st0[i + 1]; mg[i] = mg[i + 1]; }
            k--;
            for (int i = w - 1; i <= w; i++) if (i >= 0 && i + 1 < k) { struct st j = JOIN(i); mg[i] = price(&j, ll, dl) - pr[i] - pr[i + 1]; }
        }
        B = k; for (int i = 0; i < k; i++) for (int s = st0[i]; s < (i + 1 < k ? st0[i + 1] : S); s++) blk[s] = i;
        for (int b = 0; b < k; b++) {
            tot += price(&seg[b], ll, dl);
            double sl = 0, sd = 0; for (int i = 0; i < 286; i++) sl += seg[b].l[i]; for (int i = 0; i < 30; i++) sd += seg[b].d[i];
            float e[286]; for (int i = 0; i < 286; i++) e[i] = seg[b].l[i] ? (it > iters - 6 ? ll[i] : log2(sl / seg[b].l[i])) : 13;
            for (int i = 0; i < 256; i++) lit[b][i] = e[i]; for (int l = 3; l < 259; l++) cl[b][l] = e[257 + lsym[l]] + LX[lsym[l]];
            for (int i = 0; i < 30; i++) cd[b][i] = (seg[b].d[i] ? (it > iters - 6 ? dl[i] : log2(sd / seg[b].d[i])) : 10) + DX[i];
        }
        if (tot < best) { best = tot; memcpy(kl, pl, pn * 4); memcpy(kd, pd, pn * 4); kn = pn; memcpy(kb, blk, S * 4); }
        free(st0); free(pr); free(mg);
    }
    ob = malloc(n * 2 + 1000); ob[on++] = 0x78; ob[on++] = 0xDA;
    int nb = kb[S - 1] + 1; memset(seg, 0, S * sizeof *seg);
    for (int i = 0, p = 0; i < kn; i++) { struct st *s = &seg[kb[p / SEG]]; if (kd[i]) { s->l[257 + lsym[kl[i]]]++; s->d[dsym[kd[i]]]++; p += kl[i]; } else { s->l[kl[i]]++; p++; } }
    for (int b = 0, i = 0, p = 0; b < nb; b++) {
        price(&seg[b], ll, dl); u32 lc[286], dc[30]; codes(ll, 286, lc); codes(dl, 30, dc);
        bits(b == nb - 1, 1); bits(2, 2); header(ll, dl, 1);
        for (; i < kn && kb[p / SEG] == b; i++) {
            if (kd[i]) { int a = lsym[kl[i]], q = dsym[kd[i]]; bits(lc[257 + a], ll[257 + a]); bits(kl[i] - LB[a], LX[a]); bits(dc[q], dl[q]); bits(kd[i] - DB[q], DX[q]); p += kl[i]; }
            else { bits(lc[kl[i]], ll[kl[i]]); p++; }
        }
        bits(lc[256], ll[256]);
    }
    if (bn) bits(0, 8 - bn);
    u32 a = 1, b = 0; for (int i = 0; i < n; i++) { a = (a + d[i]) % 65521; b = (b + a) % 65521; }
    ob[on++] = b >> 8; ob[on++] = b; ob[on++] = a >> 8; ob[on++] = a;
    f = fopen(v[2], "wb"); if (!f || fwrite(ob, 1, on, f) != on) return 1; fclose(f);
    return 0;
}
