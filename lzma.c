/* ============================================================
   lzma.c — распаковать LZMA (4.7). Так сжаты ядро и модули: на
   10-15% плотнее deflate, поэтому на диске хватает места на всё.

   LZMA — тоже "повтори N байт, которые были D байт назад", но
   каждый бит записан "диапазонным кодом": чем вероятнее бит,
   тем меньше места он занимает. Вероятности (p[], по 11 бит)
   подстраиваются на ходу, одинаково при сжатии и распаковке.

   Настройки постоянные: lc=3, lp=0, pb=0 (tools/rxl.py).
   Этот же файл собирается в распаковщик ядра (stub/).
   ============================================================ */
typedef unsigned char L8; typedef unsigned short L16; typedef unsigned int L32;

struct lz { const L8 *s, *e; L32 range, code; };
static int bit(struct lz *z, L16 *p)
{
    if (z->range < 1u << 24) { z->range <<= 8; z->code = z->code << 8 | (z->s < z->e ? *z->s++ : 0); }
    L32 b = (z->range >> 11) * *p;
    if (z->code < b) { z->range = b; *p += (2048 - *p) >> 5; return 0; }
    z->range -= b; z->code -= b; *p -= *p >> 5;
    return 1;
}
static L32 tree(struct lz *z, L16 *p, int n)
{
    L32 m = 1;
    for (int i = 0; i < n; i++) m = m << 1 | bit(z, p + m);
    return m - (1u << n);
}
static L32 rtree(struct lz *z, L16 *p, int n)      /* младший бит — первым */
{
    L32 m = 1, v = 0;
    for (int i = 0; i < n; i++) { int b = bit(z, p + m); m = m << 1 | b; v |= (L32)b << i; }
    return v;
}
/* длина повтора: выбор (2), короткие 3 бита, средние 3 бита, длинные 8 бит */
static L32 len(struct lz *z, L16 *p)
{
    if (!bit(z, p)) return 2 + tree(z, p + 2, 3);
    if (!bit(z, p + 1)) return 10 + tree(z, p + 10, 3);
    return 18 + tree(z, p + 18, 8);
}
enum { P_MATCH = 0, P_REP = 12, P_REP0 = 24, P_REP1 = 36, P_REP2 = 48, P_LONG0 = 60, P_LEN = 72, P_RLEN = 346, P_SLOT = 620,
       P_POS = 876, P_ALIGN = 1004, P_LIT = 1020, P_ALL = 1020 + 0x300 * 8 };
_Static_assert(P_ALL * 2 <= 16384, "lzma: 16 KB of probabilities");

/* src[0..n) -> ровно raw байт в dst; w — 16 КБ рабочей памяти (чётный адрес). Ответ: raw или -1 */
int lzma_unpack(const L8 *src, int n, L8 *dst, int raw, L16 *w)
{
    struct lz z = { src + 5, src + n, 0xFFFFFFFF, 0 };
    L32 rep[4] = { 0, 0, 0, 0 }, o = 0, end = raw;
    int st = 0;
    if (n < 6 || raw < 1) return -1;
    for (int i = 0; i < P_ALL; i++) w[i] = 1024;
    for (int i = 1; i < 5; i++) z.code = z.code << 8 | src[i];
    while (o < end) {
        L32 l;
        if (z.s >= z.e && z.code == 0 && o + 1 < end && z.range == 0) return -1;
        if (!bit(&z, w + P_MATCH + st)) {                     /* один байт как есть */
            L16 *p = w + P_LIT + 0x300 * (o ? dst[o - 1] >> 5 : 0);
            L32 m = 1;
            if (st >= 7) {                                    /* после повтора — с подсказкой: что было бы дальше */
                L32 mb = dst[o - rep[0] - 1];
                do { L32 k = mb >> 7 & 1; mb <<= 1; L32 b = bit(&z, p + ((1 + k) << 8) + m); m = m << 1 | b; if (k != b) break; } while (m < 0x100);
            }
            while (m < 0x100) m = m << 1 | bit(&z, p + m);
            dst[o++] = m;
            st = st < 4 ? 0 : st < 10 ? st - 3 : st - 6;
            continue;
        }
        if (bit(&z, w + P_REP + st)) {                        /* одно из четырёх прошлых расстояний */
            if (!o) return -1;
            if (!bit(&z, w + P_REP0 + st)) {
                if (!bit(&z, w + P_LONG0 + st)) {
                    if (rep[0] >= o) return -1;
                    dst[o] = dst[o - rep[0] - 1]; o++;
                    st = st < 7 ? 9 : 11;
                    continue;
                }
            } else {
                L32 d;
                if (!bit(&z, w + P_REP1 + st)) d = rep[1];
                else {
                    if (!bit(&z, w + P_REP2 + st)) d = rep[2]; else { d = rep[3]; rep[3] = rep[2]; }
                    rep[2] = rep[1];
                }
                rep[1] = rep[0]; rep[0] = d;
            }
            l = len(&z, w + P_RLEN);
            st = st < 7 ? 8 : 11;
        } else {
            rep[3] = rep[2]; rep[2] = rep[1]; rep[1] = rep[0];
            l = len(&z, w + P_LEN);
            st = st < 7 ? 7 : 10;
            L32 s = tree(&z, w + P_SLOT + 64 * (l < 6 ? l - 2 : 3), 6), d = s;
            if (s >= 4) {
                int k = (s >> 1) - 1;
                d = (2 | (s & 1)) << k;
                if (s < 14) d += rtree(&z, w + P_POS + d - s, k);
                else {
                    L32 r = 0;
                    for (int i = k - 4; i > 0; i--) {
                        if (z.range < 1u << 24) { z.range <<= 8; z.code = z.code << 8 | (z.s < z.e ? *z.s++ : 0); }
                        z.range >>= 1; r <<= 1;
                        if (z.code >= z.range) { z.code -= z.range; r |= 1; }
                    }
                    d += (r << 4) + rtree(&z, w + P_ALIGN, 4);
                }
            }
            rep[0] = d;
        }
        if (rep[0] >= o || l > end - o) return -1;
        for (; l; l--, o++) dst[o] = dst[o - rep[0] - 1];
    }
    return (int)o;
}

#ifndef LZMA_STUB
#include "runix.h"
/* файл t (n байт) вида "RXZ1", размер, данные -> dst (место max). После размера стоит "LZ" — LZMA, иначе — zlib.
   Рабочая память — сразу за распакованным (там потом переменные модуля). Ответ — размер или -1 */
int rx_unpack(const u8 *t, int n, u8 *dst, u32 max)
{
    if (n < 16 || memcmp(t, "RXZ1", 4)) return -1;
    u32 raw = t[4] | t[5] << 8 | t[6] << 16 | (u32)t[7] << 24, r = (raw + 15) & ~15u;
    if (!raw || raw > max) return -1;
    if (t[8] != 'L' || t[9] != 'Z') return inflate(t + 10, n - 10, dst, max) == (int)raw ? (int)raw : -1;
    if (r + 16384 > max) return -1;
    return lzma_unpack(t + 10, n - 10, dst, raw, (L16 *)(dst + r));
}
#endif
