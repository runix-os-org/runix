/* ============================================================
   flac.c — FLAC: музыка без потерь (RFC 9639). Работает в коробке (box.c).

   Файл: "fLaC", блоки сведений (нужен STREAMINFO: частота, каналы,
   сколько отсчётов), потом кадры. В кадре каждый канал — подкадр:
     CONSTANT — одно число на весь кадр;   VERBATIM — как есть;
     FIXED    — предсказание по 0..4 прошлым отсчётам;
     LPC      — по 1..32 прошлым с коэффициентами из файла.
   Предсказание ошибается чуть-чуть; ошибки ("остатки") записаны
   кодом Райса: частое число — короче. Сумма = точный звук.
   Читаем кусками, так что размер файла не важен. Звук отдаём
   лучшим, какой влезет: 16 бит стерео -> 16 моно -> 8 моно -> реже.
   ============================================================ */
#include "runix.h"
#include "box/box.h"

#ifndef WIN
#define WIN    ((u8 *)0x1B00000)                /* окно файла: 640 КБ */
#define SMP(c) ((int *)0x1BA0000 + (c) * 16384) /* отсчёты двух каналов: 128 КБ */
#endif
#define WIN_SZ 0xA0000
#define BLK_MAX 16384

static int (*rdf)(u32, void *, int);
static u32 fsize, wpos, wlen, bp;               /* wpos — место окна в файле, bp — байт внутри окна */
static u32 acc;                                 /* непрочитанные биты последнего байта */
static int nbit, over;

static int fill(void)                           /* прочитанное — выбросить, дочитать окно */
{
    u32 left = wlen - bp;
    if (bp) { memmove(WIN, WIN + bp, left); wpos += bp; bp = 0; wlen = left; }
    while (wlen < WIN_SZ && wpos + wlen < fsize) {
        u32 n = WIN_SZ - wlen, r = fsize - wpos - wlen;
        if (n > r) n = r;
        if (n > 0x10000) n = 0x10000;
        int g = rdf(wpos + wlen, WIN + wlen, n);
        if (g <= 0 || (u32)g > n) { fsize = wpos + wlen; break; }
        wlen += g;
    }
    return wlen > bp;
}
static inline u32 byte(void)
{
    if (bp >= wlen && !fill()) { over = 1; return 0; }
    return WIN[bp++];
}
static u32 bits(int n)                          /* n: 0..32 */
{
    unsigned long long v = acc & ((1u << nbit) - 1);
    while (nbit < n) { v = v << 8 | byte(); nbit += 8; }
    nbit -= n;
    acc = (u32)v & 0xFF;
    return (u32)(v >> nbit);
}
static int sbits(int n) { if (!n) return 0; u32 v = bits(n); return n < 32 ? (int)(v << (32 - n)) >> (32 - n) : (int)v; }
static int unary(void)                          /* сколько нулей до единицы */
{
    int k = 0;
    for (;;) {
        if (!nbit) { acc = byte(); nbit = 8; if (over) return 0; }
        u32 v = acc & ((1u << nbit) - 1);
        if (!v) { k += nbit; nbit = 0; if (k > 1 << 24) { over = 1; return 0; } continue; }
        while (!(v >> (nbit - 1) & 1)) { k++; nbit--; }
        nbit--;
        return k;
    }
}

static int residual(int *s, int n, int order)   /* остатки — на места s[order..n) */
{
    int m = bits(2);
    if (m > 1) return 0;
    int pb = m ? 5 : 4, po = bits(4), parts = 1 << po, i = order;
    if ((n >> po) << po != n || (n >> po) < order) return 0;
    for (int p = 0; p < parts; p++) {
        int k = bits(pb), end = (n >> po) * (p + 1);
        if (k == (m ? 31 : 15)) { int b = bits(5); for (; i < end; i++) s[i] = sbits(b); }
        else for (; i < end; i++) { u32 q = (u32)unary() << k | (k ? bits(k) : 0); s[i] = (int)(q >> 1) ^ -(int)(q & 1); if (over) return 0; }
    }
    return !over;
}

static int subframe(int *s, int n, int bps)
{
    if (bits(1)) return 0;
    int type = bits(6), waste = 0;
    if (bits(1)) waste = unary() + 1;
    bps -= waste;
    if (bps < 1 || bps > 25) return 0;
    if (type == 0) { int v = sbits(bps); for (int i = 0; i < n; i++) s[i] = v; }
    else if (type == 1) for (int i = 0; i < n; i++) s[i] = sbits(bps);
    else if (type >= 8 && type <= 12) {
        int o = type - 8;
        if (o > n) return 0;
        for (int i = 0; i < o; i++) s[i] = sbits(bps);
        if (!residual(s, n, o)) return 0;
        for (int i = o; i < n; i++) {
            u32 a = o > 0 ? s[i - 1] : 0, b = o > 1 ? s[i - 2] : 0, c = o > 2 ? s[i - 3] : 0, d = o > 3 ? s[i - 4] : 0;
            s[i] = (int)((u32)s[i] + (o == 0 ? 0 : o == 1 ? a : o == 2 ? 2 * a - b : o == 3 ? 3 * a - 3 * b + c : 4 * a - 6 * b + 4 * c - d));
        }
    } else if (type >= 32) {
        int o = type - 31, cf[32];
        if (o > n) return 0;
        for (int i = 0; i < o; i++) s[i] = sbits(bps);
        int prec = bits(4) + 1, sh = sbits(5);
        if (prec == 16 || sh < 0) return 0;
        for (int i = 0; i < o; i++) cf[i] = sbits(prec);
        if (!residual(s, n, o)) return 0;
        for (int i = o; i < n; i++) {
            long long sum = 0;
            const int *h = s + i - 1;
            for (int j = 0; j < o; j++) sum += (long long)cf[j] * h[-j];
            s[i] = (int)((u32)s[i] + (u32)(sum >> sh));
        }
    } else return 0;
    if (waste) for (int i = 0; i < n; i++) s[i] = (int)((u32)s[i] << waste);
    return !over;
}

int flac_to_pcm(int (*rd)(u32 off, void *buf, int n), u32 size, u8 *out, u32 max, struct pcm_info *pi, void (*progress)(int pct), const char **err)
{
    rdf = rd; fsize = size; wpos = wlen = bp = acc = 0; nbit = over = 0;
    *err = "not a FLAC file";
    fill();
    if (wlen > 10 && !memcmp(WIN, "ID3", 3)) {  /* иногда впереди метка ID3 */
        u32 n = 10 + (WIN[6] << 21 | WIN[7] << 14 | WIN[8] << 7 | WIN[9]);
        wpos = n; wlen = bp = 0; fill();
    }
    if (wlen < 42 || memcmp(WIN, "fLaC", 4)) return 0;
    bp = 4;
    int rate = 0, ch = 0, bps = 0;
    u32 total = 0;                              /* без 64-битных делений: в 32-битном ядре их нет */
    for (int last = 0; !last && !over; ) {
        last = bits(1);
        int type = bits(7);
        u32 len = bits(24);
        if (type == 0 && len >= 34) {
            bits(32); bits(32); bits(16);       /* размеры блоков и кадров */
            rate = bits(20); ch = bits(3) + 1; bps = bits(5) + 1;
            u32 hi = bits(4); total = bits(32); if (hi || total > 0x7FFFFFFF) total = 0x7FFFFFFF;
            len -= 18;
        }
        if (len <= wlen - bp) bp += len;        /* обложка бывает большой: перепрыгнуть */
        else { wpos += bp + len; wlen = bp = 0; if (wpos >= fsize) return 0; fill(); }
    }
    if (over || !rate) return 0;
    *err = "this kind of FLAC is not supported";
    if (ch > 2 || bps < 8 || bps > 24 || rate < 4000 || rate > 192000) return 0;
    /* во что превратить: шаг по отсчётам (Sound Blaster — до 48 кГц), каналы, биты */
    int step = 1, oc = ch, ob = 16;
    while (rate / step > 48000) step++;
    u32 tot = total ? total : 0x7FFFFFFF, room = max;
    if (tot / step > room / (oc * 2)) oc = 1;
    if (tot / step > room / 2) ob = 8;
    while (total && total / step > room && step < 8) step++;
    pi->rate = rate / step; pi->chans = oc; pi->bits = ob;
    *err = "broken FLAC";
    u32 o = 0;
    u32 pos = 0;
    int pct = -1, bad = 0, fsz = oc * ob / 8, phase = 0;
    while (!over) {
        nbit = 0;
        if (wlen - bp < 65536) fill();
        if (wlen - bp < 6) break;
        const u8 *f = WIN + bp;
        if (f[0] != 0xFF || (f[1] & 0xFE) != 0xF8) { bp++; if (++bad > 1 << 20) break; continue; }   /* ищем начало кадра */
        u32 start = bp;
        bp += 2;
        int bs = bits(4), sr = bits(4), ca = bits(4), ss = bits(3), n;
        bits(1);
        int lead = bits(8);                     /* номер кадра, как в UTF-8: он не нужен */
        for (int m = 0x40; lead & 0x80 && lead & m; m >>= 1) bits(8);
        n = bs == 1 ? 192 : bs >= 2 && bs <= 5 ? 576 << (bs - 2) : bs == 6 ? (int)bits(8) + 1 : bs == 7 ? (int)bits(16) + 1 : 256 << (bs - 8);
        if (sr == 12) bits(8); else if (sr == 13 || sr == 14) bits(16);
        u8 crc = 0;                             /* CRC-8 заголовка: не случайные ли это два байта */
        for (u32 i = start; i < bp && bp > start; i++) { crc ^= WIN[i]; for (int b = 0; b < 8; b++) crc = crc & 0x80 ? crc << 1 ^ 7 : crc << 1; }
        static const u8 sbps[8] = { 0, 8, 12, 0, 16, 20, 24, 0 };
        int fb = ss ? sbps[ss] : bps;
        if (bits(8) != crc || bs == 0 || n > BLK_MAX || n < 1 || !fb || (ca < 8 ? ca + 1 != ch : ca > 10 || ch != 2)) { bp = start + 1; bad++; continue; }
        int ok = 1;
        for (int c = 0; c < ch && ok; c++) ok = subframe(SMP(c), n, fb + ((ca == 8 && c == 1) || (ca == 9 && c == 0) || (ca == 10 && c == 1)));
        if (!ok) { if (over) break; if (++bad > 1000) break; bp = bp > start ? start + 2 : bp; continue; }
        nbit = 0; bits(16);                     /* CRC-16 кадра */
        int *l = SMP(0), *r = ch == 2 ? SMP(1) : l;
        if (ca == 8) for (int i = 0; i < n; i++) r[i] = l[i] - r[i];             /* левый + разность */
        else if (ca == 9) for (int i = 0; i < n; i++) l[i] += r[i];              /* разность + правый */
        else if (ca == 10) for (int i = 0; i < n; i++) { int s = r[i], m = l[i] * 2 | (s & 1); l[i] = (m + s) >> 1; r[i] = (m - s) >> 1; }
        int i = phase;
        for (; i < n; i += step) {
            int a = fb > 16 ? l[i] >> (fb - 16) : l[i] << (16 - fb), b = fb > 16 ? r[i] >> (fb - 16) : r[i] << (16 - fb);
            if (o + fsz > max) goto done;
            if (oc == 1) a = (a + b) >> 1;
            if (ob == 8) { int v = (a + 128) >> 8; out[o++] = (u8)((v > 127 ? 127 : v) + 128); }
            else { out[o++] = a; out[o++] = a >> 8; if (oc == 2) { out[o++] = b; out[o++] = b >> 8; } }
        }
        phase = i - n;
        pos += n;
        int p = total ? (int)(pos / (total / 100 + 1)) : 0;
        if (progress && p / 5 != pct) { pct = p / 5; progress(p > 100 ? 100 : p); }
    }
done:
    if (o) *err = "";
    return (int)o;
}
