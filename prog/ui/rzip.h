/* ============================================================
   rzip.h — (4.3) zip и deflate для редакторов: прочитать файл из
   .docx (это zip с XML внутри), записать свой .docx (zip без
   сжатия, "stored"), распаковать deflate (zip, PNG), CRC-32,
   Adler-32 и zlib "без сжатия" (для PNG).
   ============================================================ */
#ifndef RZIP_H
#define RZIP_H
#include <string.h>
#include <stdlib.h>

/* ---------- inflate (RFC 1951) ---------- */
struct zin { const unsigned char *p, *e; unsigned bits; int nb; };
static int zbit(struct zin *z, int n)
{
    while (z->nb < n) { if (z->p >= z->e) return -1; z->bits |= (unsigned)*z->p++ << z->nb; z->nb += 8; }
    int v = z->bits & ((1u << n) - 1); z->bits >>= n; z->nb -= n; return v;
}
struct zhuf { unsigned short cnt[16], sym[320]; };
static void zbuild(struct zhuf *h, const unsigned char *len, int n)
{
    unsigned short off[16];
    memset(h->cnt, 0, sizeof h->cnt);
    for (int i = 0; i < n; i++) h->cnt[len[i]]++;
    h->cnt[0] = 0; off[1] = 0;
    for (int i = 1; i < 15; i++) off[i + 1] = off[i] + h->cnt[i];
    for (int i = 0; i < n; i++) if (len[i]) h->sym[off[len[i]]++] = i;
}
static int zdec(struct zin *z, struct zhuf *h)
{
    int code = 0, first = 0, idx = 0;
    for (int l = 1; l < 16; l++) {
        int b = zbit(z, 1); if (b < 0) return -1;
        code |= b;
        int c = h->cnt[l];
        if (code - c < first) return h->sym[idx + code - first];
        idx += c; first += c; first <<= 1; code <<= 1;
    }
    return -1;
}
static const unsigned short zlb[] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const unsigned char zle[] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const unsigned short zdb[] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const unsigned char zde[] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
/* распаковать сырой deflate; ответ — сколько байт вышло, -1 — ошибка */
static int z_inflate(const unsigned char *src, int slen, unsigned char *dst, int dmax)
{
    struct zin z = { src, src + slen, 0, 0 };
    static struct zhuf lit, dist;
    int o = 0, last;
    do {
        last = zbit(&z, 1);
        int type = zbit(&z, 2);
        if (last < 0 || type < 0) return -1;
        if (type == 0) {
            z.bits = 0; z.nb = 0;
            if (z.p + 4 > z.e) return -1;
            int len = z.p[0] | z.p[1] << 8; z.p += 4;
            if (z.p + len > z.e || o + len > dmax) return -1;
            memcpy(dst + o, z.p, len); z.p += len; o += len;
            continue;
        }
        unsigned char lens[320];
        if (type == 1) {
            for (int i = 0; i < 144; i++) lens[i] = 8;
            for (int i = 144; i < 256; i++) lens[i] = 9;
            for (int i = 256; i < 280; i++) lens[i] = 7;
            for (int i = 280; i < 288; i++) lens[i] = 8;
            zbuild(&lit, lens, 288);
            for (int i = 0; i < 30; i++) lens[i] = 5;
            zbuild(&dist, lens, 30);
        } else if (type == 2) {
            int hl = zbit(&z, 5) + 257, hd = zbit(&z, 5) + 1, hc = zbit(&z, 4) + 4;
            static const unsigned char ord[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
            unsigned char cl[19]; memset(cl, 0, 19);
            for (int i = 0; i < hc; i++) cl[ord[i]] = zbit(&z, 3);
            struct zhuf ch; zbuild(&ch, cl, 19);
            int n = 0;
            while (n < hl + hd) {
                int s = zdec(&z, &ch);
                if (s < 0) return -1;
                if (s < 16) lens[n++] = s;
                else {
                    int rep, v = 0;
                    if (s == 16) { if (!n) return -1; v = lens[n - 1]; rep = 3 + zbit(&z, 2); }
                    else if (s == 17) rep = 3 + zbit(&z, 3);
                    else rep = 11 + zbit(&z, 7);
                    while (rep-- && n < hl + hd) lens[n++] = v;
                }
            }
            zbuild(&lit, lens, hl);
            zbuild(&dist, lens + hl, hd);
        } else return -1;
        for (;;) {
            int s = zdec(&z, &lit);
            if (s < 0) return -1;
            if (s < 256) { if (o >= dmax) return -1; dst[o++] = s; continue; }
            if (s == 256) break;
            s -= 257;
            if (s >= 29) return -1;
            int len = zlb[s] + zbit(&z, zle[s]);
            int ds = zdec(&z, &dist);
            if (ds < 0 || ds >= 30) return -1;
            int d = zdb[ds] + zbit(&z, zde[ds]);
            if (d > o || o + len > dmax) return -1;
            for (int i = 0; i < len; i++, o++) dst[o] = dst[o - d];
        }
    } while (!last);
    return o;
}

/* ---------- CRC-32 и Adler-32 ---------- */
static unsigned z_crc(unsigned crc, const unsigned char *p, int n)
{
    static unsigned t[256];
    if (!t[1]) for (unsigned i = 0; i < 256; i++) { unsigned c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
    crc = ~crc;
    while (n--) crc = t[(crc ^ *p++) & 255] ^ (crc >> 8);
    return ~crc;
}
static unsigned z_adler(const unsigned char *p, int n) { unsigned a = 1, b = 0; while (n--) { a = (a + *p++) % 65521; b = (b + a) % 65521; } return b << 16 | a; }

/* ---------- zip: прочитать ---------- */
static unsigned z16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned z32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
/* размер файла name внутри zip (распакованный), -1 — нет такого */
static int zip_size(const unsigned char *zip, int zl, const char *name)
{
    int nl = strlen(name);
    for (int i = zl - 22; i >= 0 && i >= zl - 65600; i--) {
        if (z32(zip + i) != 0x06054b50) continue;
        unsigned cd = z32(zip + i + 16), cnt = z16(zip + i + 10);
        const unsigned char *p = zip + cd;
        for (unsigned k = 0; k < cnt && p + 46 <= zip + zl; k++) {
            if (z32(p) != 0x02014b50) return -1;
            int fl = z16(p + 28), el = z16(p + 30), cl = z16(p + 32);
            if (fl == nl && !memcmp(p + 46, name, nl)) return (int)z32(p + 24);
            p += 46 + fl + el + cl;
        }
        return -1;
    }
    return -1;
}
/* файл name из zip (zip, zl) -> out; ответ — длина или -1 */
static int zip_read(const unsigned char *zip, int zl, const char *name, unsigned char *out, int max)
{
    int nl = strlen(name);
    for (int i = zl - 22; i >= 0 && i >= zl - 65600; i--) {
        if (z32(zip + i) != 0x06054b50) continue;
        unsigned cd = z32(zip + i + 16), cnt = z16(zip + i + 10);
        const unsigned char *p = zip + cd;
        for (unsigned k = 0; k < cnt && p + 46 <= zip + zl; k++) {
            if (z32(p) != 0x02014b50) return -1;
            int fl = z16(p + 28), el = z16(p + 30), cl = z16(p + 32);
            unsigned method = z16(p + 10), csize = z32(p + 20), usize = z32(p + 24), loc = z32(p + 42);
            if (fl == nl && !memcmp(p + 46, name, nl)) {
                if (loc + 30 > (unsigned)zl) return -1;
                const unsigned char *l = zip + loc;
                const unsigned char *data = l + 30 + z16(l + 26) + z16(l + 28);
                if (data + csize > zip + zl) return -1;
                if (method == 0) { if ((int)csize > max) return -1; memcpy(out, data, csize); return csize; }
                if (method == 8) { int n = z_inflate(data, csize, out, max); return n == (int)usize ? n : (n >= 0 ? n : -1); }
                return -1;
            }
            p += 46 + fl + el + cl;
        }
        return -1;
    }
    return -1;
}

/* ---------- zip: записать (без сжатия) ---------- */
struct zw { unsigned char *buf; int n, max; unsigned char cd[8192]; int cdn, cnt; };
static void zw_put(struct zw *z, const void *d, int n) { if (z->n + n <= z->max) memcpy(z->buf + z->n, d, n); z->n += n; }
static void zw_le(unsigned char *p, unsigned v, int n) { for (int i = 0; i < n; i++) p[i] = v >> (8 * i); }
static void zw_file(struct zw *z, const char *name, const void *data, int len)
{
    unsigned crc = z_crc(0, data, len);
    int nl = strlen(name);
    unsigned char h[30];
    memset(h, 0, 30);
    zw_le(h, 0x04034b50, 4); zw_le(h + 4, 20, 2); zw_le(h + 10, 0, 2); zw_le(h + 14, crc, 4); zw_le(h + 18, len, 4); zw_le(h + 22, len, 4); zw_le(h + 26, nl, 2);
    zw_le(h + 12, 0x5A21, 2);                                     /* дата: 2025-01-01 */
    int at = z->n;
    zw_put(z, h, 30); zw_put(z, name, nl); zw_put(z, data, len);
    unsigned char *c = z->cd + z->cdn;
    if (z->cdn + 46 + nl > (int)sizeof z->cd) return;
    memset(c, 0, 46);
    zw_le(c, 0x02014b50, 4); zw_le(c + 4, 20, 2); zw_le(c + 6, 20, 2); zw_le(c + 14, 0x5A21, 2); zw_le(c + 16, crc, 4); zw_le(c + 20, len, 4); zw_le(c + 24, len, 4);
    zw_le(c + 28, nl, 2); zw_le(c + 42, at, 4);
    memcpy(c + 46, name, nl);
    z->cdn += 46 + nl; z->cnt++;
}
static int zw_end(struct zw *z)
{
    int at = z->n;
    zw_put(z, z->cd, z->cdn);
    unsigned char e[22]; memset(e, 0, 22);
    zw_le(e, 0x06054b50, 4); zw_le(e + 8, z->cnt, 2); zw_le(e + 10, z->cnt, 2); zw_le(e + 12, z->cdn, 4); zw_le(e + 16, at, 4);
    zw_put(z, e, 22);
    return z->n <= z->max ? z->n : -1;
}
/* zlib "без сжатия" (для PNG): out — не меньше n + n/65535*5 + 11 */
static int z_store(const unsigned char *in, int n, unsigned char *out)
{
    int o = 0;
    out[o++] = 0x78; out[o++] = 0x01;
    int p = 0;
    do {
        int b = n - p > 65535 ? 65535 : n - p;
        out[o++] = p + b >= n;
        out[o++] = b; out[o++] = b >> 8; out[o++] = ~b; out[o++] = (~b) >> 8;
        memcpy(out + o, in + p, b); o += b; p += b;
    } while (p < n);
    unsigned a = z_adler(in, n);
    out[o++] = a >> 24; out[o++] = a >> 16; out[o++] = a >> 8; out[o++] = a;
    return o;
}

/* ---------- deflate: сжать (готовые коды Хаффмана + повторы LZ77) ----------
   Хуже настоящего zlib на ~15%, зато коротко. out — не меньше n + n/8 + 64 */
struct zo { unsigned char *p; int n; unsigned bits; int nb; };
static void zo_put(struct zo *o, unsigned v, int n) { o->bits |= v << o->nb; o->nb += n; while (o->nb >= 8) { o->p[o->n++] = o->bits; o->bits >>= 8; o->nb -= 8; } }
static void zo_code(struct zo *o, unsigned code, int len) { unsigned r = 0; for (int i = 0; i < len; i++) r |= ((code >> i) & 1) << (len - 1 - i); zo_put(o, r, len); }
static void zo_lit(struct zo *o, int v)
{
    if (v < 144) zo_code(o, 0x30 + v, 8); else if (v < 256) zo_code(o, 0x190 + v - 144, 9);
    else if (v < 280) zo_code(o, v - 256, 7); else zo_code(o, 0xC0 + v - 280, 8);
}
static void zo_match(struct zo *o, int len, int dist)
{
    int li = 28; while (zlb[li] > len) li--;
    zo_lit(o, 257 + li); zo_put(o, len - zlb[li], zle[li]);
    int di = 29; while (zdb[di] > dist) di--;
    zo_code(o, di, 5); zo_put(o, dist - zdb[di], zde[di]);
}
static int z_deflate(const unsigned char *in, int n, unsigned char *out)
{
    enum { HB = 15, WS = 32768 };
    int *head = malloc(sizeof(int) << HB), *prev = malloc(sizeof(int) * WS);
    struct zo o = { out, 0, 0, 0 };
    zo_put(&o, 1, 1); zo_put(&o, 1, 2);                    /* последний блок, готовые коды */
    if (!head || !prev) { for (int i = 0; i < n; i++) zo_lit(&o, in[i]); goto end; }
    for (int i = 0; i < (1 << HB); i++) head[i] = -1;
    for (int i = 0; i < n; ) {
        int best = 0, bd = 0;
        if (i + 3 <= n) {
            unsigned h = ((in[i] << 10) ^ (in[i + 1] << 5) ^ in[i + 2]) & ((1 << HB) - 1);
            int c = head[h], tries = 48;
            while (c >= 0 && i - c <= WS - 1 && tries--) {
                if (in[c + best] == in[i + best]) {
                    int l = 0, mx = n - i < 258 ? n - i : 258;
                    while (l < mx && in[c + l] == in[i + l]) l++;
                    if (l > best) { best = l; bd = i - c; if (l == mx) break; }
                }
                c = prev[c & (WS - 1)];
            }
            prev[i & (WS - 1)] = head[h]; head[h] = i;
        }
        if (best >= 3) {
            zo_match(&o, best, bd);
            for (int k = 1; k < best; k++) {               /* вставить пропущенные места в цепочки */
                int j = i + k;
                if (j + 3 <= n) { unsigned h = ((in[j] << 10) ^ (in[j + 1] << 5) ^ in[j + 2]) & ((1 << HB) - 1); prev[j & (WS - 1)] = head[h]; head[h] = j; }
            }
            i += best;
        } else zo_lit(&o, in[i++]);
    }
end:
    zo_lit(&o, 256);
    if (o.nb) zo_put(&o, 0, 8 - o.nb);
    free(head); free(prev);
    return o.n;
}
/* zlib = 2 байта заголовка + deflate + Adler-32 */
static int z_compress(const unsigned char *in, int n, unsigned char *out)
{
    out[0] = 0x78; out[1] = 0x9C;
    int k = 2 + z_deflate(in, n, out + 2);
    unsigned a = z_adler(in, n);
    out[k++] = a >> 24; out[k++] = a >> 16; out[k++] = a >> 8; out[k++] = a;
    return k;
}
#endif
