/* ============================================================
   shot.c — снимок экрана в PNG (в модуле /sys/ext.bin).

   PNG = подпись + куски (chunk): IHDR (размер), IDAT (точки),
   IEND. Точки сжаты алгоритмом deflate — тем же, что мы умеем
   распаковывать (image.c). Здесь — упаковка попроще:
   "повтори N байт, которые были D байт назад" (LZ77, ищем через
   таблицу по трём байтам) и фиксированные коды Хаффмана.
   Экран почти весь из ровных цветов, поэтому сжимается в разы.
   ============================================================ */
#include "runix.h"

#define RAW  ((u8 *)0xC00000)                 /* строки точек (1 + W*3 байт на строку) */
#define OUT  ((u8 *)0x1300000)                /* готовый PNG */
#define OUT_MAX 0x900000

static u32 crc_table[256];
static void crc_init(void)
{
    for (u32 n = 0; n < 256; n++) {
        u32 c = n;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}
static u32 crc(const u8 *p, int n)
{
    u32 c = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* ---------- запись битов (младший бит — первым) ---------- */
static u8 *op, *op_end;
static int op_over;
static u32 bitbuf;
static int bitcnt;
static void put_bits(u32 v, int n)
{
    bitbuf |= v << bitcnt;
    bitcnt += n;
    while (bitcnt >= 8) { *op++ = bitbuf & 255; bitbuf >>= 8; bitcnt -= 8; }
}
static u32 rev(u32 v, int n) { u32 r = 0; for (int i = 0; i < n; i++) { r = (r << 1) | (v & 1); v >>= 1; } return r; }

/* фиксированный код Хаффмана для буквы/длины 0..287 */
static void put_lit(int v)
{
    if (v < 144) put_bits(rev(0x30 + v, 8), 8);
    else if (v < 256) put_bits(rev(0x190 + v - 144, 9), 9);
    else if (v < 280) put_bits(rev(v - 256, 7), 7);
    else put_bits(rev(0xC0 + v - 280, 8), 8);
}

static const u16 lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const u8  lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const u16 dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const u8  dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static void put_match(int len, int dist)
{
    int i = 28;
    while (lbase[i] > len) i--;
    put_lit(257 + i);
    if (lext[i]) put_bits(len - lbase[i], lext[i]);
    int d = 29;
    while (dbase[d] > dist) d--;
    put_bits(rev(d, 5), 5);
    if (dext[d]) put_bits(dist - dbase[d], dext[d]);
}

#define HBITS 13
#define head ((u32 *)(KBUF + 0x3F6000))          /* 32 КБ в свободном конце KBUF (после кэша macfs): переменным модуля тесно */

/* deflate (один блок с фиксированными кодами) */
static void deflate(const u8 *in, int n)
{
    bitbuf = 0; bitcnt = 0;
    put_bits(1, 1);                         /* последний блок */
    put_bits(1, 2);                         /* тип 1: фиксированные коды */
    memset(head, 0xFF, (1 << HBITS) * 4);
    int i = 0;
    while (i < n) {
        int best = 0, bdist = 0;
        if (i + 3 <= n) {
            u32 h = ((in[i] << 10) ^ (in[i + 1] << 5) ^ in[i + 2]) & ((1 << HBITS) - 1);
            u32 cand = head[h];
            head[h] = i;
            /* кандидаты: по таблице, и "ровно строка выше" / "предыдущая точка" — частые на экране */
            u32 tries[3] = { cand, (u32)(i - 3), 0xFFFFFFFFu };
            for (int t = 0; t < 2; t++) {
                u32 c = tries[t];
                if (c == 0xFFFFFFFFu || c >= (u32)i || i - c > 32768) continue;
                int l = 0;
                while (l < 258 && i + l < n && in[c + l] == in[i + l]) l++;
                if (l > best) { best = l; bdist = i - c; }
            }
        }
        if (best >= 3) {
            put_match(best, bdist);
            for (int k = 1; k < best && i + k + 3 <= n; k++) {   /* запомнить и пропущенные места */
                u32 h = ((in[i + k] << 10) ^ (in[i + k + 1] << 5) ^ in[i + k + 2]) & ((1 << HBITS) - 1);
                head[h] = i + k;
            }
            i += best;
        } else put_lit(in[i++]);
        if (op > op_end - 1024) { op_over = 1; break; }
    }
    put_lit(256);                           /* конец блока */
    if (bitcnt) put_bits(0, 8 - bitcnt);
}

/* (4.4) для архивов .zip: сжать in -> out (сырой deflate). Длина или -1 (не влезло) */
int deflate_to(const u8 *in, int n, u8 *out, int max)
{
    op = out; op_end = out + max; op_over = 0;
    deflate(in, n);
    return op_over ? -1 : (int)(op - out);
}
u32 zip_crc32(const u8 *p, int n) { if (!crc_table[1]) crc_init(); return crc(p, n); }

static void be32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static void chunk(const char *type, u8 *start)  /* start — где 4 байта длины; данные уже записаны до op */
{
    u32 len = op - (start + 8);
    be32(start, len);
    memcpy(start + 4, type, 4);
    be32(op, crc(start + 4, len + 4));
    op += 4;
}

/* Снять экран (заднюю картинку стола) в файл path. Размер файла или 0 */
int screenshot_save(const char *path) { return png_save(path, screen.p, gfx_phys_w(), gfx_phys_h()); }   /* настоящий размер */

/* Точки нашей палитры (w x h) -> файл PNG. Размер файла или 0 */
int png_save(const char *path, const u16 *pix, int w, int h)
{
    crc_init();
    u8 *r = RAW;
    for (int y = 0; y < h; y++) {               /* номер цвета -> R, G, B */
        *r++ = 0;                               /* фильтр строки: "нет" */
        const u16 *row = pix + y * w;
        for (int x = 0; x < w; x++) {
            u32 c = gfx_rgb(row[x] | (pix == screen.p && screen.e ? (u32)screen.e[row + x - pix] << 16 : 0));
            *r++ = c >> 16; *r++ = c >> 8; *r++ = c;
        }
    }
    int rawn = r - RAW;
    op = OUT; op_end = OUT + OUT_MAX;
    static const u8 sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    memcpy(op, sig, 8); op += 8;
    u8 *c = op; op += 8;                        /* IHDR */
    be32(op, w); be32(op + 4, h);
    op[8] = 8; op[9] = 2; op[10] = 0; op[11] = 0; op[12] = 0;   /* 8 бит, RGB */
    op += 13;
    chunk("IHDR", c);
    c = op; op += 8;                            /* IDAT: zlib = 2 байта + deflate + adler32 */
    *op++ = 0x78; *op++ = 0x01;
    deflate(RAW, rawn);
    u32 a = 1, b = 0;
    for (int i = 0; i < rawn; i++) { a = (a + RAW[i]) % 65521; b = (b + a) % 65521; }
    be32(op, b << 16 | a); op += 4;
    chunk("IDAT", c);
    c = op; op += 8;
    chunk("IEND", c);
    int n = op - OUT;
    if (!fs_write_file(path, OUT, n)) return 0;
    return n;
}
