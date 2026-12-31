/* ============================================================
   inflate.c — распаковка deflate (сжатие zlib/PNG/gzip), в ядре.
   Нужна ещё до модуля: сам /sys/ext.bin лежит на дискете сжатым
   (так на дискете на 200 КБ больше места). Модуль (картинки PNG,
   шрифты, PDF) пользуется этой же функцией.
   Коды Хаффмана: частые значения записаны короткими кодами,
   повторы — ссылкой назад ("длина, расстояние").
   ============================================================ */
#include "runix.h"

#ifdef IN_BOX
const char *inflate_error;                      /* в коробке (box/) переменные — только с нуля */
#else
const char *inflate_error = "";
#endif
static int fail_i(const char *e) { inflate_error = e; return 0; }

struct huff { short count[16]; short symbol[320]; };
/* (4.5) состояние — у каждого вызова своё (на стеке): раньше было одно на всех, и две задачи портили распаковку друг другу */
struct inf { const u8 *in_p; int in_len, in_pos, in_bad; u32 bitbuf; int bitcnt; u8 *out_p; int out_len, out_max; struct huff lc, dc; u8 lengths[320]; };
#define in_p    (S->in_p)
#define in_len  (S->in_len)
#define in_pos  (S->in_pos)
#define in_bad  (S->in_bad)
#define bitbuf  (S->bitbuf)
#define bitcnt  (S->bitcnt)
#define out_p   (S->out_p)
#define out_len (S->out_len)
#define out_max (S->out_max)
#define bits(n) bits_(S, n)
#define huff_decode(h) huff_decode_(S, h)

static int bits_(struct inf *S, int n)
{
    while (bitcnt < n) {
        if (in_pos >= in_len) { in_bad = 1; return 0; }
        bitbuf |= (u32)in_p[in_pos++] << bitcnt;
        bitcnt += 8;
    }
    int v = bitbuf & ((1u << n) - 1);
    bitbuf >>= n;
    bitcnt -= n;
    return v;
}

static int huff_build(struct huff *h, const u8 *len, int n)
{
    short offs[16];
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (int i = 1, left = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) return 0; }   /* (4.6) кодов больше, чем бывает: читали бы мимо таблицы */
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = offs[i] + h->count[i];
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = i;
    return 1;
}

static int huff_decode_(struct inf *S, const struct huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= bits(1);
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
        if (in_bad) return -1;
    }
    return -1;
}

static const short lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const short lext[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const short dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const short dext[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static int inflate_codes(struct inf *S, const struct huff *lc, const struct huff *dc)
{
    for (;;) {
        int sym = huff_decode(lc);
        if (sym < 0 || in_bad) return fail_i("broken compressed data");
        if (sym < 256) { if (out_len >= out_max) return fail_i("data is too big"); out_p[out_len++] = sym; continue; }
        if (sym == 256) return 1;
        sym -= 257;
        if (sym >= 29) return fail_i("broken compressed data");
        int len = lbase[sym] + bits(lext[sym]);
        int ds = huff_decode(dc);
        if (ds < 0 || ds >= 30) return fail_i("broken compressed data");
        int dist = dbase[ds] + bits(dext[ds]);
        if (dist > out_len) return fail_i("broken compressed data");
        if (out_len + len > out_max) return fail_i("data is too big");
        for (int i = 0; i < len; i++, out_len++) out_p[out_len] = out_p[out_len - dist];
    }
}

/* src (len байт, без заголовка zlib) -> dst (до max). Сколько байт получилось; 0 — ошибка (inflate_error) */
int inflate(const u8 *src, int len, u8 *dst, int max)
{
    struct inf st, *S = &st;
    u8 *lengths = S->lengths;
    in_p = src; in_len = len; in_pos = 0; in_bad = 0; bitbuf = 0; bitcnt = 0;
    out_p = dst; out_len = 0; out_max = max;
    int last;
    do {
        last = bits(1);
        int type = bits(2);
        if (in_bad) return fail_i("broken compressed data");
        if (type == 0) {                                     /* без сжатия */
            bitbuf = 0; bitcnt = 0;
            if (in_pos + 4 > in_len) return fail_i("broken compressed data");
            int n = in_p[in_pos] | in_p[in_pos + 1] << 8;
            in_pos += 4;
            if (in_pos + n > in_len || out_len + n > out_max) return fail_i("broken compressed data");
            memcpy(out_p + out_len, in_p + in_pos, n);
            in_pos += n; out_len += n;
        } else if (type == 1) {                              /* готовые ("фиксированные") коды */
            int i = 0;
            for (; i < 144; i++) lengths[i] = 8;
            for (; i < 256; i++) lengths[i] = 9;
            for (; i < 280; i++) lengths[i] = 7;
            for (; i < 288; i++) lengths[i] = 8;
            huff_build(&S->lc, lengths, 288);
            for (i = 0; i < 30; i++) lengths[i] = 5;
            huff_build(&S->dc, lengths, 30);
            if (!inflate_codes(S, &S->lc, &S->dc)) return 0;
        } else if (type == 2) {                              /* коды записаны в самом блоке */
            static const u8 order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
            int nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4;
            if (nlen > 286 || ndist > 30) return fail_i("broken compressed data");
            for (int i = 0; i < 19; i++) lengths[order[i]] = i < ncode ? bits(3) : 0;
            if (!huff_build(&S->lc, lengths, 19)) return fail_i("broken compressed data");
            int idx = 0;
            while (idx < nlen + ndist) {
                int sym = huff_decode(&S->lc);
                if (sym < 0 || in_bad) return fail_i("broken compressed data");
                if (sym < 16) { lengths[idx++] = sym; continue; }
                int rep, val = 0;
                if (sym == 16) { if (!idx) return fail_i("broken compressed data"); val = lengths[idx - 1]; rep = 3 + bits(2); }
                else if (sym == 17) rep = 3 + bits(3);
                else rep = 11 + bits(7);
                if (idx + rep > nlen + ndist) return fail_i("broken compressed data");
                while (rep--) lengths[idx++] = val;
            }
            if (!huff_build(&S->lc, lengths, nlen) || !huff_build(&S->dc, lengths + nlen, ndist)) return fail_i("broken compressed data");
            if (!inflate_codes(S, &S->lc, &S->dc)) return 0;
        } else return fail_i("broken compressed data");
    } while (!last);
    return out_len;
}

