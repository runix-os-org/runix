/* ============================================================
   brotli.c — распаковщик Brotli (RFC 7932). Нужен шрифтам WOFF2.

   Brotli похож на сжатие ZIP: поток — это команды "вставь N новых
   байтов, потом скопируй M байтов, бывших D байтов назад". Числа
   записаны кодами Хаффмана; кодов бывает много, и выбор кода зависит
   от "контекста" — двух предыдущих байтов. Если D больше, чем уже
   распаковано, — это слово из встроенного словаря (122 КБ английских
   и других слов; файл /sys/brotli.dic), возможно, изменённое
   ("с большой буквы", "плюс ' the'" и т. п. — 121 вариант).
   Таблицы — в brotli_tab.inc (из исходников google/brotli, MIT).
   ============================================================ */
#include "runix.h"
#include "brotli_tab.inc"

static const u8 *ip;
static u32 ipos, ilen;                      /* в битах */
static int bad;
static u32 rb(int n)
{
    u32 v = 0;
    for (int i = 0; i < n; i++) {
        if (ipos >= ilen) { bad = 1; return 0; }
        v |= (u32)((ip[ipos >> 3] >> (ipos & 7)) & 1) << i;
        ipos++;
    }
    return v;
}

static u8 *wmem;
static u32 wused, wsize;
static void *wal(u32 n)
{
    n = (n + 7) & ~7u;
    if (wused + n > wsize) { bad = 1; return 0; }
    void *p = wmem + wused;
    wused += n;
    return p;
}

/* ---------- коды Хаффмана ---------- */
struct bh { u16 count[16]; u16 *sym; int single; };
static int bh_build(struct bh *h, const u8 *len, int n)
{
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    int nz = 0, last = 0;
    for (int i = 0; i < n; i++) if (len[i]) { h->count[len[i]]++; nz++; last = i; }
    h->single = 0;                                            /* (4.6) при ошибке код остаётся пустым, а не с мусором вместо таблицы */
    if (!nz) { bad = 1; return 0; }
    if (nz == 1) { h->single = last; return 1; }
    u16 off[16];
    off[1] = 0;
    for (int i = 1; i < 15; i++) off[i + 1] = off[i] + h->count[i];
    for (int i = 1, left = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) { bad = 1; return 0; } }   /* (4.6) кодов больше, чем бывает */
    h->sym = wal(nz * 2);
    if (!h->sym) return 0;
    h->single = -1;
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = i;
    return 1;
}
static int bh_read(const struct bh *h)
{
    if (h->single >= 0) return h->single;
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= rb(1);
        int cnt = h->count[len];
        if (code - first < cnt) return h->sym[index + code - first];
        index += cnt; first += cnt;
        first <<= 1; code <<= 1;
        if (bad) return 0;
    }
    bad = 1;
    return 0;
}

static u8 lens[1024];
static int read_code(struct bh *h, int n)
{
    memset(lens, 0, n);
    h->single = 0;
    int hskip = rb(2);
    if (hskip == 1) {                                         /* простой код: 1..4 символа */
        int nsym = rb(2) + 1, abits = 0;
        while ((1 << abits) < n) abits++;
        int s[4];
        for (int i = 0; i < nsym; i++) { s[i] = rb(abits); if (s[i] >= n) { bad = 1; return 0; } }
        if (nsym == 1) { h->single = s[0]; for (int i = 0; i < 16; i++) h->count[i] = 0; return 1; }
        if (nsym == 2) { lens[s[0]] = 1; lens[s[1]] = 1; }
        else if (nsym == 3) { lens[s[0]] = 1; lens[s[1]] = 2; lens[s[2]] = 2; }
        else if (!rb(1)) { for (int i = 0; i < 4; i++) lens[s[i]] = 2; }
        else { lens[s[0]] = 1; lens[s[1]] = 2; lens[s[2]] = 3; lens[s[3]] = 3; }
        return bh_build(h, lens, n);
    }
    static const u8 order[18] = { 1, 2, 3, 4, 0, 5, 17, 6, 16, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    static const u8 plen[16] = { 2, 2, 2, 3, 2, 2, 2, 4, 2, 2, 2, 3, 2, 2, 2, 4 };
    static const u8 pval[16] = { 0, 4, 3, 2, 0, 4, 3, 1, 0, 4, 3, 2, 0, 4, 3, 5 };
    u8 cl[18];
    memset(cl, 0, sizeof(cl));
    int space = 32, num = 0;
    for (int i = hskip; i < 18 && space > 0; i++) {
        u32 save = ipos;
        u32 peek = rb(4);
        if (bad) {                                          /* у самого конца: читаем сколько есть */
            bad = 0; ipos = save; peek = 0;
            for (int k = 0; k < 4 && ipos < ilen; k++) peek |= rb(1) << k;
        }
        ipos = save + plen[peek];
        int v = pval[peek];
        cl[order[i]] = v;
        if (v) { space -= 32 >> v; num++; }
    }
    if (num != 1 && space != 0) { bad = 1; return 0; }
    struct bh ch;
    u32 wsave = wused;
    if (!bh_build(&ch, cl, 18)) return 0;
    int prev = 8, rep = 0, rep_len = 0, sp = 32768;
    for (int s = 0; s < n && sp > 0; ) {
        int c = bh_read(&ch);
        if (bad) return 0;
        if (c < 16) {
            rep = 0;
            lens[s++] = c;
            if (c) { prev = c; sp -= 32768 >> c; }
        } else {
            int eb = c == 16 ? 2 : 3, nl = c == 16 ? prev : 0;
            if (rep_len != nl) { rep = 0; rep_len = nl; }
            int old = rep;
            if (rep > 0) { rep -= 2; rep <<= eb; }
            rep += rb(eb) + 3;
            int d = rep - old;
            if (s + d > n) { bad = 1; return 0; }
            for (int k = 0; k < d; k++) lens[s++] = nl;
            if (nl) sp -= d * (32768 >> nl);
        }
    }
    wused = wsave;
    return bh_build(h, lens, n);
}

static int vlu8(void)                                         /* число 0..255 переменной длины */
{
    if (!rb(1)) return 0;
    int n = rb(3);
    if (!n) return 1;
    return (1 << n) + rb(n);
}
static u32 block_len(struct bh *h) { int s = bh_read(h); if (s > 25) { bad = 1; return 0; } return kBlockLenPrefix[s].offset + rb(kBlockLenPrefix[s].nbits); }

static int read_ctxmap(u8 *map, int size, int ntrees)
{
    int rlemax = rb(1) ? rb(4) + 1 : 0;
    struct bh h;
    u32 wsave = wused;
    if (!read_code(&h, ntrees + rlemax)) return 0;
    for (int i = 0; i < size; ) {
        int c = bh_read(&h);
        if (bad) return 0;
        if (c == 0) map[i++] = 0;
        else if (c <= rlemax) {
            int reps = (1 << c) + rb(c);
            if (i + reps > size) { bad = 1; return 0; }
            while (reps--) map[i++] = 0;
        } else map[i++] = c - rlemax;
    }
    if (rb(1)) {                                              /* обратное "в начало списка" */
        u8 mtf[256];
        for (int i = 0; i < 256; i++) mtf[i] = i;
        for (int i = 0; i < size; i++) {
            int idx = map[i], v = mtf[idx];
            map[i] = v;
            for (int k = idx; k > 0; k--) mtf[k] = mtf[k - 1];
            mtf[0] = v;
        }
    }
    wused = wsave;
    return 1;
}

/* переключатель блоков: какой сейчас тип и сколько осталось */
struct blk { int n, cur, prev; u32 left; struct bh types, counts; };
static void blk_read(struct blk *b)
{
    b->n = vlu8() + 1;
    b->cur = 0; b->prev = 1;
    b->left = 1 << 24;
    if (b->n >= 2) {
        read_code(&b->types, b->n + 2);
        read_code(&b->counts, 26);
        b->left = block_len(&b->counts);
    }
}
static void blk_switch(struct blk *b)
{
    int s = bh_read(&b->types);
    int t = s == 0 ? b->prev : s == 1 ? b->cur + 1 : s - 2;
    if (t >= b->n) t -= b->n;
    b->prev = b->cur; b->cur = t;
    b->left = block_len(&b->counts);
}

/* слово словаря с преобразованием; длина или -1 */
static int dict_word(u8 *dst, const u8 *dict, int len, int id)
{
    if (len < 4 || len > 24 || !kDictSizeBits[len]) return -1;
    int nb = kDictSizeBits[len], idx = id & ((1 << nb) - 1), t = id >> nb;
    if (t >= 121) return -1;
    const u8 *word = dict + kDictOffsets[len] + idx * len;
    const u8 *pre = kPrefixSuffix + kPrefixSuffixMap[kTransformsData[t * 3]];
    int type = kTransformsData[t * 3 + 1];
    const u8 *suf = kPrefixSuffix + kPrefixSuffixMap[kTransformsData[t * 3 + 2]];
    int o = 0, pl = *pre++;
    while (pl--) dst[o++] = *pre++;
    int l = len;
    if (type <= 9) l -= type;
    else if (type >= 12 && type <= 20) { int skip = type - 11; word += skip; l -= skip; }
    for (int i = 0; i < l; i++) dst[o++] = word[i];
    if (type == 10 || type == 11) {                         /* С большой буквы / ВСЕ большие */
        u8 *p = dst + o - l;
        int rest = l;
        while (rest > 0) {
            int step;
            if (p[0] < 0xC0) { if (p[0] >= 'a' && p[0] <= 'z') p[0] ^= 32; step = 1; }
            else if (p[0] < 0xE0) { if (rest > 1) p[1] ^= 32; step = 2; }
            else { if (rest > 2) p[2] ^= 5; step = 3; }
            if (type == 10) break;
            p += step; rest -= step;
        }
    }
    int sl = *suf++;
    while (sl--) dst[o++] = *suf++;
    return o;
}

/* Распаковать: длина результата или -1. work — память для таблиц кодов (несколько МБ) */
int brotli_decode(const u8 *in, int inlen, u8 *out, int outmax, const u8 *dict, u8 *work, int worksize)
{
    ip = in; ipos = 0; ilen = (u32)inlen * 8; bad = 0;
    wmem = work; wsize = worksize; wused = 0;
    int wbits;
    if (!rb(1)) wbits = 16;
    else { int n = rb(3); if (n) wbits = 17 + n; else { n = rb(3); if (n == 1) return -1; wbits = n ? 8 + n : 17; } }
    u32 window = (1u << wbits) - 16;
    u32 pos = 0;
    int dist[4] = { 16, 15, 11, 4 }, di = 0;               /* последние расстояния (по кругу) */
    for (;;) {
        int last = rb(1);
        if (last && rb(1)) break;                          /* последний и пустой */
        int mn = rb(2);
        u32 mlen = 0;
        if (mn == 3) {                                      /* метаданные — пропустить */
            if (rb(1)) return -1;
            int nb = rb(2);
            u32 skip = 0;
            for (int i = 0; i < nb; i++) skip |= rb(8) << (8 * i);
            if (nb) skip++;
            ipos = (ipos + 7) & ~7u;
            ipos += skip * 8;
            if (last) break;
            continue;
        }
        for (int i = 0; i < mn + 4; i++) mlen |= rb(4) << (4 * i);
        mlen++;
        if (bad || pos + mlen > (u32)outmax) return -1;
        if (!last && rb(1)) {                               /* без сжатия */
            ipos = (ipos + 7) & ~7u;
            if (ipos / 8 + mlen > (u32)inlen) return -1;
            memcpy(out + pos, ip + ipos / 8, mlen);
            ipos += mlen * 8; pos += mlen;
            continue;
        }
        u32 wsave = wused;
        struct blk bl, bi, bd;
        blk_read(&bl); blk_read(&bi); blk_read(&bd);
        if (bad) return -1;
        int npost = rb(2), ndirect = rb(4) << npost;
        u8 *cmode = wal(bl.n);
        if (!cmode) return -1;
        for (int i = 0; i < bl.n; i++) cmode[i] = rb(2);
        int ntl = vlu8() + 1;
        u8 *cmapl = wal(64 * bl.n);
        if (!cmapl) return -1;
        memset(cmapl, 0, 64 * bl.n);
        if (ntl >= 2 && !read_ctxmap(cmapl, 64 * bl.n, ntl)) return -1;
        int ntd = vlu8() + 1;
        u8 *cmapd = wal(4 * bd.n);
        if (!cmapd) return -1;
        memset(cmapd, 0, 4 * bd.n);
        if (ntd >= 2 && !read_ctxmap(cmapd, 4 * bd.n, ntd)) return -1;
        struct bh *tl = wal(sizeof(struct bh) * ntl), *ti = wal(sizeof(struct bh) * bi.n), *td = wal(sizeof(struct bh) * ntd);
        if (!tl || !ti || !td) return -1;
        for (int i = 0; i < ntl; i++) read_code(&tl[i], 256);
        for (int i = 0; i < bi.n; i++) read_code(&ti[i], 704);
        int dsize = 16 + ndirect + (48 << npost);
        for (int i = 0; i < ntd; i++) read_code(&td[i], dsize);
        if (bad) return -1;
        u32 end = pos + mlen;
        while (pos < end) {
            if (!bi.left) blk_switch(&bi);
            bi.left--;
            int cmd = bh_read(&ti[bi.cur]);
            if (bad || cmd >= 704) return -1;
            u32 ins = kCmdLut[cmd].ins_off + rb(kCmdLut[cmd].ins_bits);
            u32 copy = kCmdLut[cmd].copy_off + rb(kCmdLut[cmd].copy_bits);
            for (u32 k = 0; k < ins; k++) {
                if (!bl.left) blk_switch(&bl);
                bl.left--;
                int p1 = pos > 0 ? out[pos - 1] : 0, p2 = pos > 1 ? out[pos - 2] : 0;
                const u8 *lut = kContextLookup + cmode[bl.cur] * 512;
                int ctx = lut[p1] | lut[256 + p2];
                out[pos++] = bh_read(&tl[cmapl[bl.cur * 64 + ctx]]);
                if (bad) return -1;
                if (pos >= end) break;
            }
            if (pos >= end) break;
            int dcode;
            if (kCmdLut[cmd].dist0 >= 0) dcode = 0;
            else {
                if (!bd.left) blk_switch(&bd);
                bd.left--;
                int dctx = copy > 4 ? 3 : copy - 2;
                dcode = bh_read(&td[cmapd[bd.cur * 4 + dctx]]);
                if (bad) return -1;
            }
            int d;
            if (dcode < 16) {
                static const signed char idx[16] = { 0, 1, 2, 3, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1 };
                static const signed char add[16] = { 0, 0, 0, 0, -1, 1, -2, 2, -3, 3, -1, 1, -2, 2, -3, 3 };
                d = dist[(di - 1 - idx[dcode]) & 3] + add[dcode];
                if (d <= 0) return -1;
            } else if (dcode < 16 + ndirect) d = dcode - 15;
            else {
                int x = dcode - ndirect - 16;
                int nb = 1 + (x >> (npost + 1));
                int hc = x >> npost, lc = x & ((1 << npost) - 1);
                int off = ((2 + (hc & 1)) << nb) - 4;
                d = ((off + (int)rb(nb)) << npost) + lc + ndirect + 1;
            }
            u32 maxd = pos < window ? pos : window;
            if ((u32)d > maxd) {                              /* слово из словаря */
                if (!dict) return -1;
                u8 word[96];                                 /* (4.6) сначала сюда: слово писалось за конец страницы */
                int n = dict_word(word, dict, copy, d - maxd - 1);
                if (n < 0 || pos + n > end) return -1;
                memcpy(out + pos, word, n);
                pos += n;
            } else {
                if (dcode != 0) { dist[di & 3] = d; di++; }
                if (pos + copy > end) return -1;
                for (u32 k = 0; k < copy; k++, pos++) out[pos] = out[pos - d];
            }
        }
        wused = wsave;
        if (last) break;
    }
    return bad ? -1 : (int)pos;
}
