/* ============================================================
   gifrec.c — запись экрана в анимированный GIF (модуль /sys/ext.bin).

   F9 на рабочем столе — начать, F9 ещё раз — остановить и сохранить.
   Стол 10 раз в секунду отдаёт нам кадр (номера цветов из палитры
   Runix, 2048 цветов). GIF умеет только 256 цветов: переводим каждый
   цвет в ближайший из куба 6x6x6 (216) + 24 серых + 16 основных.

   GIF = заголовок, таблица 256 цветов, потом кадры. Кадр — только
   прямоугольник, где что-то изменилось (остальное остаётся от прошлого
   кадра), сжатый LZW: повторяющиеся цепочки точек заменяются кодами
   из словаря, который растёт на ходу (и у распаковщика тоже).
   Вся работа — во временной памяти 0xC00000 (как у загрузок).
   ============================================================ */
#include "runix.h"
#include "h264enc.h"

#define MEM      ((u8 *)0xC00000)
#define HTAB     ((int *)(MEM))                       /* словарь LZW: 5003 ключа */
#define CTAB     ((u16 *)(MEM + 0x6000))              /* ... и их коды */
#define LUT      ((u8 *)(MEM + 0xA000))               /* цвет Runix (0..2047) -> цвет GIF */
#define PREV     ((u8 *)(MEM + 0x10000))              /* прошлый кадр (до 1024x768) */
#define CUR      ((u8 *)(MEM + 0xD0000))              /* этот кадр */
#define OUT      ((u8 *)(MEM + 0x190000))             /* сам GIF */
#define OUT_MAX  (0xF00000 - 0x190000 - 0x10000)
#define HSIZE    5003

static int rec, fw, fh, step, frames, full;
static u32 outn, last_tick, delay_at, start_tick;

int gifrec_active(void) { return rec; }

/* ============================================================
   Запись в MP4 (F9): свой кодировщик H.264 (h264enc.c). Кадр —
   только если экран изменился; макроблок, который не менялся, —
   P_Skip (почти ничего не весит). Каждые 20 секунд — ключевой кадр.
   Память (те же 15 МБ):
     +0        прошлый кадр (номера цветов), до 1280x800
     +0x200000 исходник Y, U, V
     +0x380000 кодировщик (восстановленный кадр)
     +0x580000 цвет Runix -> Y, U, V;  +0x590000 какие макроблоки изменились
     +0x5A0000 размеры и длительности кадров
     +0x600000 сам MP4 (до 9 МБ)
   ============================================================ */
#define M_PREV  ((u16 *)MEM)
#define M_Y     (MEM + 0x200000)
#define M_ENC   (MEM + 0x380000)
#define M_LUT   (MEM + 0x580000)
#define M_CHG   (MEM + 0x590000)
#define M_SIZES ((u32 *)(MEM + 0x5A0000))
#define M_DURS  ((u32 *)(MEM + 0x5B0000))
#define M_SYNC  ((u32 *)(MEM + 0x5C0000))
#define M_OUT   (MEM + 0x600000)
#define M_OUTMAX 0x900000
#define M_MAXF  4000
static int mp4_mode, nsync, last_idr;
static struct h264e enc;
static u8 sps[64], pps[64];
static int sps_len, pps_len;
static u32 mpos;
void gifrec_set_mp4(int on) { if (!rec) mp4_mode = on; }
static int mp4_start(int pw, int ph)
{
    step = pw > 1280 ? 2 : 1;
    fw = (pw / step) & ~1; fh = (ph / step) & ~1;
    if (fw > 1280 || fh > 800) return 0;
    if (h264e_init(&enc, fw, fh, 26, M_ENC, 0x200000)) return 0;
    for (int c = 0; c < 2048; c++) {                  /* цвет -> Y, U, V (BT.601, как у всех видео) */
        u32 v = gfx_rgb(c);
        int r = v >> 16 & 255, g = v >> 8 & 255, b = v & 255;
        M_LUT[c * 3] = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
        M_LUT[c * 3 + 1] = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
        M_LUT[c * 3 + 2] = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
    }
    int st = enc.stride, sh = enc.mbh * 16;
    memset(M_Y, 16, st * sh); memset(M_Y + st * sh, 128, st * sh / 2);
    memset(M_PREV, 0xFF, fw * fh * 2);
    sps_len = h264e_sps(&enc, sps, sizeof(sps)) - 4;
    pps_len = h264e_pps(&enc, pps, sizeof(pps)) - 4;
    mpos = MP4_HEAD; frames = 0; nsync = 0; full = 0;
    rec = 1;
    start_tick = last_tick = last_idr = timer_ticks();
    return 1;
}
static void mp4_frame(const u16 *buf, int pw)
{
    u32 now = timer_ticks();
    int st = enc.stride, sh = enc.mbh * 16, cst = st / 2, any = 0;
    u8 *Y = M_Y, *U = M_Y + st * sh, *V = U + cst * sh / 2;
    int idr = !frames || now - last_idr >= 20 * TIMER_HZ;
    for (int my = 0; my < enc.mbh; my++)
        for (int mx = 0; mx < enc.mbw; mx++) {
            int ch = idr && !frames;
            int x0 = mx * 16, y0 = my * 16, x1 = x0 + 16 > fw ? fw : x0 + 16, y1 = y0 + 16 > fh ? fh : y0 + 16;
            for (int y = y0; y < y1 && !ch; y++) {
                const u16 *s = buf + (y * step) * pw;
                u16 *p = M_PREV + y * fw;
                for (int x = x0; x < x1; x++) if (gfx_pal_of(s[x * step]) != p[x]) { ch = 1; break; }
            }
            M_CHG[my * enc.mbw + mx] = ch;
            if (!ch) continue;
            any = 1;
            for (int y = y0; y < y1; y++) {               /* этот макроблок: в Y, U, V */
                const u16 *s = buf + (y * step) * pw;
                u16 *p = M_PREV + y * fw;
                for (int x = x0; x < x1; x++) { int c = gfx_pal_of(s[x * step]); p[x] = c; Y[y * st + x] = M_LUT[c * 3]; }
            }
            for (int y = y0 / 2; y < y1 / 2; y++)
                for (int x = x0 / 2; x < x1 / 2; x++) {
                    int c0 = M_PREV[(2 * y) * fw + 2 * x], c1 = M_PREV[(2 * y) * fw + 2 * x + 1], c2 = M_PREV[(2 * y + 1) * fw + 2 * x], c3 = M_PREV[(2 * y + 1) * fw + 2 * x + 1];
                    U[y * cst + x] = (M_LUT[c0 * 3 + 1] + M_LUT[c1 * 3 + 1] + M_LUT[c2 * 3 + 1] + M_LUT[c3 * 3 + 1] + 2) >> 2;
                    V[y * cst + x] = (M_LUT[c0 * 3 + 2] + M_LUT[c1 * 3 + 2] + M_LUT[c2 * 3 + 2] + M_LUT[c3 * 3 + 2] + 2) >> 2;
                }
        }
    if (!any && frames) return;                       /* не изменилось — прошлый кадр просто дольше */
    if (frames >= M_MAXF) { full = 1; return; }
    if (frames) M_DURS[frames - 1] = (now - last_tick) * 1000 / TIMER_HZ ? (now - last_tick) * 1000 / TIMER_HZ : 10;
    int n = h264e_frame(&enc, Y, U, V, M_CHG, idr, M_OUT + mpos, M_OUTMAX - mpos - 0x40000);
    if (n < 0) { full = 1; return; }
    if (idr) { M_SYNC[nsync++] = frames + 1; last_idr = now; }
    M_SIZES[frames] = n; M_DURS[frames] = 100;
    mpos += n; frames++;
    last_tick = now;
    if (mpos > M_OUTMAX - 0x100000 || nsync >= 4000) full = 1;
}
static int mp4_stop(const char *path, char *err)
{
    if (!frames) { ksprintf(err, "no frames"); return 0; }
    u32 d = (timer_ticks() - last_tick) * 1000 / TIMER_HZ;
    M_DURS[frames - 1] = d < 100 ? 100 : d;
    int total = mp4_write(M_OUT, M_OUTMAX, mpos - MP4_HEAD, fw, fh, sps + 4, sps_len, pps + 4, pps_len, M_SIZES, M_DURS, frames, M_SYNC, nsync);
    if (total < 0) { ksprintf(err, "out of memory"); return 0; }
    if (!fs_write_file(path, M_OUT, total)) { ksprintf(err, "%s", fs_error()); return 0; }
    return total;
}

static void put(u8 b) { if (outn < OUT_MAX) OUT[outn++] = b; else full = 1; }
static void put16(int v) { put(v & 255); put(v >> 8); }

/* ---------- LZW: коды — в под-блоки по 255 байт ---------- */
static u32 bitbuf, blk_at;
static int bitcnt, blk_n;
static void out_byte(u8 b)
{
    if (blk_n == 0) { blk_at = outn; put(0); }        /* место под длину блока */
    put(b);
    if (++blk_n == 255) { OUT[blk_at] = 255; blk_n = 0; }
}
static void out_code(int code, int size)
{
    bitbuf |= (u32)code << bitcnt;
    bitcnt += size;
    while (bitcnt >= 8) { out_byte(bitbuf & 255); bitbuf >>= 8; bitcnt -= 8; }
}
static void lzw(const u8 *pix, int x0, int y0, int w, int h)
{
    put(8);                                           /* начальный размер кода: 8 бит */
    bitbuf = 0; bitcnt = 0; blk_n = 0;
    int size = 9, next = 258, prefix = -1;
    for (int i = 0; i < HSIZE; i++) HTAB[i] = -1;
    out_code(256, size);                              /* "очистить словарь" */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int c = pix[(y0 + y) * fw + x0 + x];
            if (prefix < 0) { prefix = c; continue; }
            int key = prefix << 8 | c, i = (c << 4 ^ prefix) % HSIZE;
            int found = -1;
            while (HTAB[i] >= 0) {
                if (HTAB[i] == key) { found = CTAB[i]; break; }
                if (++i == HSIZE) i = 0;
            }
            if (found >= 0) { prefix = found; continue; }
            out_code(prefix, size);
            if (next < 4096) {
                HTAB[i] = key; CTAB[i] = next++;
                if (next > (1 << size) && size < 12) size++;       /* коды не влезают — на бит длиннее (как в giflib: на шаг позже) */
            } else {                                  /* словарь полон — начать заново */
                out_code(256, size);
                for (int k = 0; k < HSIZE; k++) HTAB[k] = -1;
                size = 9; next = 258;
            }
            prefix = c;
        }
    if (prefix >= 0) out_code(prefix, size);
    out_code(257, size);                              /* конец */
    if (bitcnt) out_byte(bitbuf & 255);
    if (blk_n) OUT[blk_at] = blk_n;
    put(0);                                           /* блоков больше нет */
}

/* цвет GIF номер i: 0..15 — как в Runix, 16..231 — куб, 232..255 — серые */
static u32 gif_rgb(int i)
{
    if (i < 16) return gfx_rgb(i);
    if (i < 232) { int k = i - 16; return (u32)(k / 36 * 51) << 16 | (k / 6 % 6 * 51) << 8 | (k % 6 * 51); }
    int g = (i - 232) * 10 + 8;
    return (u32)g << 16 | g << 8 | g;
}

int gifrec_start(int pw, int ph)
{
    if (rec) return 1;
    if (mp4_mode) return mp4_start(pw, ph);
    step = (pw + 1023) / 1024;                        /* большой экран — уменьшаем (ширина до 1024) */
    if (step < 1) step = 1;
    fw = pw / step; fh = ph / step;
    if (fw * fh > 0xC0000) return 0;
    /* свои 256 цветов: те, что чаще всего на экране сейчас (плавный фон стола — без полос),
       остаток — из куба 6x6x6 (для того, что появится потом) */
    u32 *cnt = (u32 *)(MEM + 0xB000);
    u32 *gp = (u32 *)(MEM + 0xD000);
    memset(cnt, 0, 2048 * 4);
    for (int i = 0; i < pw * ph; i += 3) cnt[gfx_pal_of(screen.p[i])]++;
    int n = 0;
    while (n < 200) {
        int best = -1;
        for (int c = 0; c < 2048; c++) if (cnt[c] && (best < 0 || cnt[c] > cnt[best])) best = c;
        if (best < 0) break;
        gp[n++] = gfx_rgb(best); cnt[best] = 0;
    }
    for (int k = 0; n < 256; k++) gp[n++] = gif_rgb(16 + (k * 7) % 216);   /* куб, вразброс */
    for (int c = 0; c < 2048; c++) {                  /* таблица: цвет Runix -> ближайший из наших 256 */
        u32 v = gfx_rgb(c);
        int r = v >> 16 & 255, g = v >> 8 & 255, b = v & 255, best = 0, bd = 1 << 30;
        for (int k = 0; k < 256; k++) {
            int dr = (int)(gp[k] >> 16 & 255) - r, dg = (int)(gp[k] >> 8 & 255) - g, db = (int)(gp[k] & 255) - b;
            int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (d < bd) { bd = d; best = k; if (!d) break; }
        }
        LUT[c] = best;
    }
    outn = 0; full = 0; frames = 0; delay_at = 0;
    const char *hdr = "GIF89a";
    for (int i = 0; i < 6; i++) put(hdr[i]);
    put16(fw); put16(fh);
    put(0xF7); put(0); put(0);                        /* таблица 256 цветов */
    for (int i = 0; i < 256; i++) { u32 q = gp[i]; put(q >> 16); put(q >> 8); put(q); }
    const char *ns = "NETSCAPE2.0";                   /* крутить по кругу */
    put(0x21); put(0xFF); put(11);
    for (int i = 0; i < 11; i++) put(ns[i]);
    put(3); put(1); put16(0); put(0);
    rec = 1;
    start_tick = last_tick = timer_ticks();
    return 1;
}

/* Кадр: buf — экран (номера цветов), pw x ph настоящих точек */
void gifrec_frame(const u16 *buf, int pw, int ph)
{
    if (!rec || full) return;
    if (mp4_mode) { mp4_frame(buf, pw); return; }
    u32 now = timer_ticks();
    if (delay_at) {                                   /* прошлый кадр показывать столько, сколько прошло */
        int d = (int)(now - last_tick) * 100 / TIMER_HZ;
        if (d < 2) d = 2;
        OUT[delay_at] = d & 255; OUT[delay_at + 1] = d >> 8;
    }
    for (int y = 0; y < fh; y++) {
        const u16 *src = buf + (y * step) * pw;
        u8 *dst = CUR + y * fw;
        for (int x = 0; x < fw; x++) dst[x] = LUT[gfx_pal_of(src[x * step])];
    }
    (void)ph;
    int x0 = 0, y0 = 0, x1 = fw, y1 = fh;
    if (frames) {                                     /* что изменилось с прошлого кадра */
        x0 = fw; y0 = fh; x1 = 0; y1 = 0;
        for (int y = 0; y < fh; y++) {
            const u8 *a = CUR + y * fw, *b = PREV + y * fw;
            for (int x = 0; x < fw; x++)
                if (a[x] != b[x]) { if (x < x0) x0 = x; if (x >= x1) x1 = x + 1; if (y < y0) y0 = y; y1 = y + 1; }
        }
        if (x1 <= x0) return;                         /* ничего не изменилось — прошлый кадр просто дольше */
    }
    last_tick = now;
    put(0x21); put(0xF9); put(4); put(0x04);          /* кадр не стирать: следующий рисуется поверх */
    delay_at = outn; put16(10); put(0); put(0);
    put(0x2C); put16(x0); put16(y0); put16(x1 - x0); put16(y1 - y0); put(0);
    lzw(CUR, x0, y0, x1 - x0, y1 - y0);
    for (int y = y0; y < y1; y++) memcpy(PREV + y * fw + x0, CUR + y * fw + x0, x1 - x0);
    frames++;
    if (outn > OUT_MAX - 0x100000 || now - start_tick > 120 * TIMER_HZ) full = 1;   /* память или 2 минуты — хватит */
}

int gifrec_full(void) { return rec && full; }

/* Остановить и сохранить; размер файла или 0 (ошибка — в err) */
int gifrec_stop(const char *path, char *err)
{
    if (!rec) return 0;
    rec = 0;
    if (mp4_mode) return mp4_stop(path, err);
    if (!frames) { ksprintf(err, "no frames"); return 0; }
    put(0x3B);                                        /* конец файла */
    if (full && outn >= OUT_MAX) { ksprintf(err, "out of memory"); return 0; }
    if (!fs_write_file(path, OUT, outn)) { ksprintf(err, "%s", fs_error()); return 0; }
    return outn;
}
