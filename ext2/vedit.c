/* ============================================================
   vedit.c — (4.1) "Видеоредактор" (модуль ext2).

   Ролики MP4 (H.264 + звук AAC): добавить несколько, обрезать
   (начало и конец по бегунку), разрезать, переставить, удалить,
   надпись на кусок, эффект (Ч/Б, сепия, ярче, негатив), плавное
   появление и исчезание, без звука. Сохранить — новый MP4: картинка
   заново кодируется своим кодировщиком (h264enc.c, с поиском
   движения), звук копируется кадрами AAC как есть (тишина там, где
   звука нет или он выключен).

   Память (как у окна "Видео" — его ролик останавливаем):
     0x5000000  файл куска целиком (до 7.5 МБ), 0x7000000 таблицы,
     0x7100000  декодер (видео больше 480p — ещё память браузера),
     0x5780000  кадр предпросмотра.
   Сохранение — во временной памяти 12..27 МБ (как запись экрана):
     кодировщик, таблицы, звук, готовый файл (до 7.5 МБ — столько
     "Видео" может открыть).
   ============================================================ */
#ifndef VE_TEST
#include "js.h"
#include "../h264.h"
#include "venc.h"
#include "../h264enc.h"
#include "../mp4.h"
#endif

#if !defined(JS_HOST) || defined(VE_TEST)
#ifndef VE_TEST
#define VID_MEM   ((u8 *)0x5000000)
#define VID_MAX   0x780000
#define MP4_TAB   ((u8 *)0x7000000)
#define MP4_TAB_SIZE 0xE0000
#define MP4_DEC   ((u8 *)0x7100000)
#define MP4_DEC_SIZE 0xA80000
#define XMEM      ((u8 *)0x4000000)
#define XMEM_SIZE 0xA00000
#define PRV       ((u8 *)0x5780000)                  /* предпросмотр: Y, U, V и картинка в цветах экрана (до 512 КБ) */
#define WORK      ((u8 *)0xC00000)                   /* сохранение: 12..27 МБ */
extern int video_mem_gen;                            /* video.c: окно "Видео" брало свою память */
void video_closed(void);
int web_bg_busy(void), web_mem_lent_get(void), gifrec_active(void), prog_big_busy(void);
void web_mem_lend(int on);
int key_ready(void), getkey(void);
#endif
#define ENC_MEM   (WORK)
#define INT_MEM   (WORK + 0x180000)
#define SRCP      (WORK + 0x300000)
#define T_VSZ     ((u32 *)(WORK + 0x480000))
#define T_VDUR    ((u32 *)(WORK + 0x490000))
#define T_SYNC    ((u32 *)(WORK + 0x4A0000))
#define T_ASZ     ((u32 *)(WORK + 0x4A4000))
#define ABUF      (WORK + 0x4C0000)
#define ABUF_MAX  0x180000
#define OUTB      (WORK + 0x640000)
#define OUT_MAX   0x780000
#define MAXVF     16000
#define MAXAF     28000

#define NCLIP 24
struct clip {
    char path[FS_PATH_MAX];
    int in, out, n;                    /* кадры [in, out) из n (по порядку показа) */
    int fus;                           /* микросекунд на кадр */
    int w, h;
    char text[60];
    u8 fx, fade, mute, color;
};
static struct clip C[NCLIP];
static int nclip, sel = -1;
static char msg[120];
static int msg_err;

/* ---------- источник: файл в памяти, таблицы, декодер ---------- */
static struct mp4 M;
static struct h264 *dec;
static char src_path[FS_PATH_MAX];
static int src_gen = -1, src_big;
static int dnext, dout, dflush, dec_ok;
static u8 acfg[64];                    /* звук результата: AudioSpecificConfig, частота, каналы */
static int acfg_len, arate, achan;

static void say(int err, const char *s) { ksprintf_n(msg, sizeof msg, "%s", s); msg_err = err; }
static u32 t2ms(u32 t, u32 ts) { if (!ts) ts = 1000; return t / ts * 1000 + t % ts * 1000 / ts; }

static void src_drop(void)
{
#ifndef VE_TEST
    if (src_big && src_gen == video_mem_gen && web_mem_lent_get()) web_mem_lend(0);
#endif
    src_big = 0; src_path[0] = 0; dec_ok = 0;
}
static void feed_cfg(void)
{
    const u8 *c = M.v.cfg;
    int o = 6, n = c[5] & 31;
    for (int i = 0; i < n && o + 2 < M.v.cfg_len; i++) { int l = c[o] << 8 | c[o + 1]; h264_nal(dec, c + o + 2, l); o += 2 + l; }
    n = c[o++];
    for (int i = 0; i < n && o + 2 < M.v.cfg_len; i++) { int l = c[o] << 8 | c[o + 1]; h264_nal(dec, c + o + 2, l); o += 2 + l; }
}
static int dec_reset(int from)                        /* декодер с ключевого кадра не позже from */
{
    while (from > 0 && M.v.key && !M.v.key[from]) from--;
    dec = h264_open(MP4_DEC, MP4_DEC_SIZE);
    if (!dec) return 0;
    feed_cfg();
    int sw, sh;
    if (h264_peek_size(dec, &sw, &sh) && sw * sh > 640 * 496) {
#ifndef VE_TEST
        if (!src_big) {
            if (prog_big_busy()) { say(1, T("This video is big: the memory is used by a program (Doom...).")); return 0; }
            web_mem_lend(1); src_big = 1;
        }
#endif
        h264_add_mem(dec, XMEM, XMEM_SIZE);
    }
    dnext = from; dout = from; dflush = 0; dec_ok = 1;
    return 1;
}
/* следующий кадр по порядку показа (номер — dout - 1); 0 — кончились. После — h264_done */
static struct h264_frame *dec_next(void)
{
    for (;;) {
        struct h264_frame *f = h264_out(dec);
        if (f) { dout++; return f; }
        if (h264_oom(dec)) return 0;
        if (dnext >= M.v.n) { if (dflush) return 0; h264_flush(dec); dflush = 1; continue; }
        const u8 *p = VID_MEM + M.v.off[dnext], *e = p + M.v.size[dnext];
        while (p + M.v.nal_len <= e) {
            u32 l = 0;
            for (int k = 0; k < M.v.nal_len; k++) l = l << 8 | *p++;
            if (l > (u32)(e - p)) break;
            if (h264_nal(dec, p, l) < 0) break;
            p += l;
        }
        dnext++;
    }
}
static int src_load(const char *path)                 /* файл куска -> память; 1 — готов */
{
#ifndef VE_TEST
    if (src_big && !web_mem_lent_get()) { src_big = 0; src_path[0] = 0; }   /* браузер забрал свою память */
    if (src_path[0] && !strcmp(src_path, path) && src_gen == video_mem_gen) return 1;
    video_closed();                                   /* окно "Видео" — стоп: его память у нас */
    src_gen = video_mem_gen;
#else
    if (src_path[0] && !strcmp(src_path, path)) return 1;
#endif
    src_path[0] = 0; dec_ok = 0;
    int n = fs_read_file(path, (char *)VID_MEM, VID_MAX);
    if (n < 16) { say(1, T("Can not read the file.")); return 0; }
    if (n >= VID_MAX) { say(1, T("The video is too big for the editor (up to 7.5 MB).")); return 0; }
    if (mp4_parse(&M, VID_MEM, n, MP4_TAB, MP4_TAB_SIZE) < 0) { ksprintf_n(msg, sizeof msg, "MP4: %s", M.err); msg_err = 1; return 0; }
    if (M.v.kind != 'v' || memcmp(M.v.codec, "avc1", 4) || !M.v.cfg_len) { say(1, T("Runix plays only H.264 (avc1) MP4 videos.")); return 0; }
    for (int i = 0; i < M.v.n; i++) if (M.v.off[i] > (u32)n || M.v.size[i] > (u32)n - M.v.off[i]) { M.v.n = i; break; }
    for (int i = 0; i < M.a.n; i++) if (M.a.off[i] > (u32)n || M.a.size[i] > (u32)n - M.a.off[i]) { M.a.n = i; break; }
    if (!M.v.n) { say(1, T("MP4: no video frames.")); return 0; }
    ksprintf_n(src_path, sizeof src_path, "%s", path);
    return 1;
}
static int clip_ms(const struct clip *c) { return (int)((u32)(c->out - c->in) * (u32)c->fus / 1000u); }
static int total_ms(void) { int t = 0; for (int i = 0; i < nclip; i++) t += clip_ms(&C[i]); return t; }

/* ---------- кадр куска -> плоскости результата: поля, эффект, появление, надпись ---------- */
static int clampb(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void draw_title(u8 *Y, u8 *U, u8 *V, int ds, int dw, int dh, const char *t)
{
    int n = strlen(t);
    if (!n) return;
    int s = dh / 100; if (s < 1) s = 1;
    while (s > 1 && n * 8 * s > dw - 8) s--;
    int tw = n * 8 * s, x0 = (dw - tw) / 2, y0 = dh - 8 * s - dh / 10, r = s > 2 ? s / 2 : 1;
    if (x0 < 0) x0 = 0;
    for (int pass = 0; pass < 2; pass++)              /* сначала тёмная обводка, потом белые буквы */
        for (int i = 0; i < n; i++) {
            const u8 *g = glyph8((u8)t[i]);
            for (int row = 0; row < 8; row++)
                for (int col = 0; col < 8; col++) {
                    if (!(g[row] & (0x80 >> col))) continue;
                    int px = x0 + (i * 8 + col) * s, py = y0 + row * s, e = pass ? 0 : r;
                    for (int yy = py - e; yy < py + s + e; yy++) {
                        if (yy < 0 || yy >= dh) continue;
                        for (int xx = px - e; xx < px + s + e; xx++) {
                            if (xx < 0 || xx >= dw) continue;
                            Y[yy * ds + xx] = pass ? 235 : 20;
                            U[(yy >> 1) * (ds >> 1) + (xx >> 1)] = 128; V[(yy >> 1) * (ds >> 1) + (xx >> 1)] = 128;
                        }
                    }
                }
        }
}
/* t — мс от начала куска; dpad — сколько строк заполнить (кратно 16 для кодировщика) */
static void render(struct h264_frame *fr, u8 *Y, u8 *U, u8 *V, int ds, int dw, int dh, int dpad, const struct clip *c, int t)
{
    int sw, sh, sst, cx, cy;
    h264_size(dec, &sw, &sh, &sst, &cx, &cy);
    memset(Y, 16, ds * dpad); memset(U, 128, (ds / 2) * (dpad / 2)); memset(V, 128, (ds / 2) * (dpad / 2));
    if (sw <= 0 || sh <= 0) return;
    int tw = dw, th = sh * dw / sw;
    if (th > dh) { th = dh; tw = sw * dh / sh; }
    tw &= ~1; th &= ~1;
    int ox = ((dw - tw) / 2) & ~1, oy = ((dh - th) / 2) & ~1;
    static int xm[2048];
    for (int x = 0; x < tw && x < 2048; x++) xm[x] = cx + x * sw / tw;
    for (int y = 0; y < th; y++) {
        const u8 *s = fr->y + (cy + y * sh / th) * sst;
        u8 *d = Y + (oy + y) * ds + ox;
        for (int x = 0; x < tw; x++) d[x] = s[xm[x]];
    }
    int cs = sst / 2;
    for (int x = 0; x < tw / 2 && x < 2048; x++) xm[x] = cx / 2 + x * (sw / 2) / (tw / 2 ? tw / 2 : 1);
    for (int y = 0; y < th / 2; y++) {
        int sy = cy / 2 + y * (sh / 2) / (th / 2);
        const u8 *su = fr->u + sy * cs, *sv = fr->v + sy * cs;
        u8 *du = U + (oy / 2 + y) * (ds / 2) + ox / 2, *dv = V + (oy / 2 + y) * (ds / 2) + ox / 2;
        for (int x = 0; x < tw / 2; x++) { du[x] = su[xm[x]]; dv[x] = sv[xm[x]]; }
    }
    int len = clip_ms(c), a = 256;                    /* появление / исчезание: 0.6 с */
    if (c->fade) {
        if (t < 600) a = t * 256 / 600;
        if (len - t < 600) { int b = (len - t) * 256 / 600; if (b < a) a = b; }
        if (a < 0) a = 0;
    }
    if (c->fx || a < 256)
        for (int y = 0; y < th; y++) {
            u8 *d = Y + (oy + y) * ds + ox;
            for (int x = 0; x < tw; x++) {
                int v = d[x];
                if (c->fx == 3) v = v * 5 / 4 + 12;
                else if (c->fx == 4) v = 255 - v;
                if (a < 256) v = 16 + (v - 16) * a / 256;
                d[x] = clampb(v);
            }
        }
    if (c->fx || a < 256)
        for (int y = 0; y < th / 2; y++) {
            u8 *du = U + (oy / 2 + y) * (ds / 2) + ox / 2, *dv = V + (oy / 2 + y) * (ds / 2) + ox / 2;
            for (int x = 0; x < tw / 2; x++) {
                int u = du[x], v = dv[x];
                if (c->fx == 1) u = v = 128;
                else if (c->fx == 2) { u = 114; v = 142; }
                else if (c->fx == 4) { u = 256 - u; v = 256 - v; }
                if (a < 256) { u = 128 + (u - 128) * a / 256; v = 128 + (v - 128) * a / 256; }
                du[x] = clampb(u); dv[x] = clampb(v);
            }
        }
    draw_title(Y, U, V, ds, dw, dh, c->text);
}

/* ---------- сохранение ---------- */
static const u8 sil2[] = { 0x21, 0x00, 0x49, 0x90, 0x02, 0x19, 0x00, 0x23, 0x80 };   /* тишина AAC-LC: стерео и моно */
static const u8 sil1[] = { 0x01, 0x40, 0x20, 0x07 };
static int na, alen, aover;
static void a_put(const u8 *p, int n)
{
    if (na >= MAXAF || alen + n > ABUF_MAX) { aover = 1; return; }
    memcpy(ABUF + alen, p, n); alen += n; T_ASZ[na++] = n;
}
static void a_silence(int frames) { for (int i = 0; i < frames; i++) a_put(achan == 1 ? sil1 : sil2, achan == 1 ? sizeof sil1 : sizeof sil2); }
static int audio_ok(void) { return M.a.kind == 'a' && !memcmp(M.a.codec, "mp4a", 4) && M.a.cfg_len == acfg_len && !memcmp(M.a.cfg, acfg, acfg_len) && M.a.rate == arate; }

/* MP4: ftyp, mdat (кадры видео, потом звук), moov с двумя дорожками */
static u8 *mp, *mend;
static void w8(u32 v) { if (mp < mend) *mp++ = v; }
static void w16(u32 v) { w8(v >> 8); w8(v); }
static void w32(u32 v) { w16(v >> 16); w16(v); }
static void wtag(const char *t) { for (int i = 0; i < 4; i++) w8(t[i]); }
static u8 *box(const char *t) { u8 *p = mp; w32(0); wtag(t); return p; }
static void box_end(u8 *p) { u32 l = mp - p; p[0] = l >> 24; p[1] = l >> 16; p[2] = l >> 8; p[3] = l; }
static void wzero(int n) { while (n--) w8(0); }
static void matrix(void) { w32(0x10000); w32(0); w32(0); w32(0); w32(0x10000); w32(0); w32(0); w32(0); w32(0x40000000); }
static void dinf(void) { u8 *d = box("dinf"), *r = box("dref"); w32(0); w32(1); u8 *b = box("url "); w32(1); box_end(b); box_end(r); box_end(d); }
static int mux(int nv, u32 vlen, int W, int H, const u8 *sps, int sl, const u8 *pps, int pl, int nsync)
{
    u32 vms = 0;
    for (int i = 0; i < nv; i++) vms += T_VDUR[i];
    memmove(OUTB + 40 + vlen, ABUF, alen);           /* звук — сразу за видео */
    mp = OUTB; mend = OUTB + OUT_MAX + 0x100000;
    u8 *b = box("ftyp"); wtag("isom"); w32(0x200); wtag("isom"); wtag("iso2"); wtag("avc1"); wtag("mp41"); box_end(b);
    w32(8 + vlen + alen); wtag("mdat");
    mp = OUTB + 40 + vlen + alen;
    u8 *moov = box("moov");
    b = box("mvhd"); w32(0); w32(0); w32(0); w32(1000); w32(vms); w32(0x10000); w16(0x100); wzero(10); matrix(); wzero(24); w32(na ? 3 : 2); box_end(b);
    u8 *trak = box("trak");
    /* видео */
    {
        u8 *th = box("tkhd"); w32(3); w32(0); w32(0); w32(1); w32(0); w32(vms); wzero(8); w16(0); w16(0); w16(0); w16(0); matrix(); w32(W << 16); w32(H << 16); box_end(th);
        u8 *mdia = box("mdia");
        b = box("mdhd"); w32(0); w32(0); w32(0); w32(1000); w32(vms); w16(0x55C4); w16(0); box_end(b);
        b = box("hdlr"); w32(0); w32(0); wtag("vide"); wzero(12); { const char *s = "Runix video"; while (*s) w8(*s++); w8(0); } box_end(b);
        u8 *minf = box("minf");
        b = box("vmhd"); w32(1); w16(0); w16(0); w16(0); w16(0); box_end(b);
        dinf();
        u8 *stbl = box("stbl"), *stsd = box("stsd"); w32(0); w32(1);
        u8 *avc1 = box("avc1"); wzero(6); w16(1); wzero(16); w16(W); w16(H); w32(0x480000); w32(0x480000); w32(0); w16(1);
        { const char *s = "Runix H.264"; int l = strlen(s); w8(l); for (int i = 0; i < 31; i++) w8(i < l ? s[i] : 0); }
        w16(24); w16(0xFFFF);
        b = box("avcC"); w8(1); w8(sps[1]); w8(sps[2]); w8(sps[3]); w8(0xFF); w8(0xE1);
        w16(sl); for (int i = 0; i < sl; i++) w8(sps[i]);
        w8(1); w16(pl); for (int i = 0; i < pl; i++) w8(pps[i]);
        box_end(b); box_end(avc1); box_end(stsd);
        b = box("stts"); w32(0);
        { u8 *cnt = mp; w32(0); int runs = 0;
          for (int i = 0; i < nv; ) { int j = i; while (j < nv && T_VDUR[j] == T_VDUR[i]) j++; w32(j - i); w32(T_VDUR[i]); runs++; i = j; }
          cnt[0] = runs >> 24; cnt[1] = runs >> 16; cnt[2] = runs >> 8; cnt[3] = runs; }
        box_end(b);
        b = box("stss"); w32(0); w32(nsync); for (int i = 0; i < nsync; i++) w32(T_SYNC[i]); box_end(b);
        b = box("stsc"); w32(0); w32(1); w32(1); w32(nv); w32(1); box_end(b);
        b = box("stsz"); w32(0); w32(0); w32(nv); for (int i = 0; i < nv; i++) w32(T_VSZ[i]); box_end(b);
        b = box("stco"); w32(0); w32(1); w32(40); box_end(b);
        box_end(stbl); box_end(minf); box_end(mdia);
    }
    box_end(trak);
    if (na) {                                         /* звук */
        u32 ad = (u32)na * 1024;
        trak = box("trak");
        u8 *th = box("tkhd"); w32(3); w32(0); w32(0); w32(2); w32(0); w32(t2ms(ad, arate)); wzero(8); w16(0); w16(1); w16(0x100); w16(0); matrix(); w32(0); w32(0); box_end(th);
        u8 *mdia = box("mdia");
        b = box("mdhd"); w32(0); w32(0); w32(0); w32(arate); w32(ad); w16(0x55C4); w16(0); box_end(b);
        b = box("hdlr"); w32(0); w32(0); wtag("soun"); wzero(12); { const char *s = "Runix sound"; while (*s) w8(*s++); w8(0); } box_end(b);
        u8 *minf = box("minf");
        b = box("smhd"); w32(0); w16(0); w16(0); box_end(b);
        dinf();
        u8 *stbl = box("stbl"), *stsd = box("stsd"); w32(0); w32(1);
        u8 *m4a = box("mp4a"); wzero(6); w16(1); wzero(8); w16(achan); w16(16); w16(0); w16(0); w32(arate > 65535 ? 0 : (u32)arate << 16);
        u8 *es = box("esds"); w32(0);
        w8(3); w8(23 + acfg_len); w16(2); w8(0);      /* ES_Descriptor */
        w8(4); w8(15 + acfg_len); w8(0x40); w8(0x15); w8(0); w16(0); w32(0); w32(0);   /* DecoderConfig: AAC, звук */
        w8(5); w8(acfg_len); for (int i = 0; i < acfg_len; i++) w8(acfg[i]);
        w8(6); w8(1); w8(2);
        box_end(es); box_end(m4a); box_end(stsd);
        b = box("stts"); w32(0); w32(1); w32(na); w32(1024); box_end(b);
        b = box("stsc"); w32(0); w32(1); w32(1); w32(na); w32(1); box_end(b);
        b = box("stsz"); w32(0); w32(0); w32(na); for (int i = 0; i < na; i++) w32(T_ASZ[i]); box_end(b);
        b = box("stco"); w32(0); w32(1); w32(40 + vlen); box_end(b);
        box_end(stbl); box_end(minf); box_end(mdia); box_end(trak);
    }
    box_end(moov);
    if (mp >= mend) return -1;
    return mp - OUTB;
}
static void progress(int done, int all);
static int cancelled(void);
/* сохранить всё в path; размер файла или 0 (текст ошибки — msg) */
static int export_to(const char *path)
{
    if (!nclip) { say(1, T("Add a video first.")); return 0; }
    /* размер результата: как у первого куска, но не больше 854x480 */
    int W = C[0].w, H = C[0].h;
    if (W > 854) { H = H * 854 / W; W = 854; }
    if (H > 480) { W = W * 480 / H; H = 480; }
    W &= ~1; H &= ~1;
    if (W < 16 || H < 16) { W = 640; H = 360; }
    /* звук: настройки первого куска со звуком */
    acfg_len = 0; arate = 0; achan = 0;
    for (int i = 0; i < nclip && !acfg_len; i++) {
        if (!src_load(C[i].path)) return 0;
        if (M.a.kind == 'a' && !memcmp(M.a.codec, "mp4a", 4) && M.a.cfg_len > 0 && M.a.cfg_len <= (int)sizeof acfg && (M.a.channels == 1 || M.a.channels == 2) && M.a.rate > 0) {
            acfg_len = M.a.cfg_len; memcpy(acfg, M.a.cfg, acfg_len); arate = M.a.rate; achan = M.a.channels;
        }
    }
    struct h264e e;
    if (h264e_init(&e, W, H, 27, ENC_MEM, 0x180000) || h264e_inter(&e, INT_MEM, 0x180000)) { say(1, T("Out of memory.")); return 0; }
    static u8 sps[64], pps[64];
    int sl = h264e_sps(&e, sps, sizeof sps) - 4, pl = h264e_pps(&e, pps, sizeof pps) - 4;
    int st = e.stride, sh16 = e.mbh * 16;
    u8 *Y = SRCP, *U = Y + st * sh16, *V = U + (st / 2) * (sh16 / 2);
    int nv = 0, nsync = 0, all = 0, done = 0;
    u32 vpos = 0, acc_us = 0, acc_ms = 0;
    na = 0; alen = 0; aover = 0;
    for (int i = 0; i < nclip; i++) all += C[i].out - C[i].in;
    for (int ci = 0; ci < nclip; ci++) {
        struct clip *c = &C[ci];
        if (!src_load(c->path) || !dec_reset(c->in)) return 0;
        int f0 = dout;
        (void)f0;
        for (;;) {
            struct h264_frame *fr = dec_next();
            if (!fr) break;
            int idx = dout - 1;
            if (idx < c->in) { h264_done(dec, fr); continue; }
            if (idx >= c->out) { h264_done(dec, fr); break; }
            int t = (int)((u32)(idx - c->in) * (u32)c->fus / 1000u);
            render(fr, Y, U, V, st, W, H, sh16, c, t);
            h264_done(dec, fr);
            if (nv >= MAXVF) { say(1, T("The video is too long.")); return 0; }
            int idr = nv % 60 == 0;
            int n = h264e_frame(&e, Y, U, V, 0, idr, OUTB + 40 + vpos, OUT_MAX - 40 - vpos - alen - 0x20000);
            if (n < 0 || 40 + vpos + n + alen > OUT_MAX - 0x20000) { say(1, T("The video is too big: it must fit into 7.5 MB. Make it shorter.")); return 0; }
            if (idr) T_SYNC[nsync++] = nv + 1;
            T_VSZ[nv] = n;
            acc_us += c->fus;                         /* длительность кадра в мс — без накопления ошибки */
            u32 ms = acc_us / 1000; T_VDUR[nv] = ms - acc_ms; acc_ms = ms;
            if (!T_VDUR[nv]) T_VDUR[nv] = 1;
            if (acc_us > 2000000000u) { acc_us -= 1000000000u; acc_ms -= 1000000u; }
            vpos += n; nv++; done++;
            if (done % 4 == 0) { progress(done, all); if (cancelled()) { say(1, T("Cancelled.")); return 0; } }
        }
        if (h264_oom(dec)) { say(1, T("The video is too big for the memory.")); return 0; }
        /* звук этого куска: кадры AAC с временем в [начало, конец), потом — ровно по видео */
        if (acfg_len) {
            u32 a0 = (u32)c->in * (u32)c->fus / 1000u, a1 = (u32)c->out * (u32)c->fus / 1000u;
            u32 vt = 0;
            for (int i = 0; i < nv; i++) vt += T_VDUR[i];
            int want = (int)(vt / 1000 * (u32)arate / 1024 + vt % 1000 * (u32)arate / 1024000);
            if (!c->mute && audio_ok())
                for (int i = 0; i < M.a.n && na < want; i++) {
                    u32 tm = t2ms(M.a.dts ? M.a.dts[i] : (u32)i * 1024u, M.a.timescale ? M.a.timescale : (u32)arate);   /* кадр AAC — 1024 отсчёта */
                    if (tm < a0) continue;
                    if (tm >= a1) break;
                    a_put(VID_MEM + M.a.off[i], M.a.size[i]);
                }
            if (na < want) a_silence(want - na);
            if (aover) { say(1, T("The video is too long.")); return 0; }
        }
    }
    if (!nv) { say(1, T("MP4: no video frames.")); return 0; }
    int total = mux(nv, vpos, W, H, sps + 4, sl, pps + 4, pl, nsync);
    if (total < 0 || total > OUT_MAX) { say(1, T("The video is too big: it must fit into 7.5 MB. Make it shorter.")); return 0; }
    if (!fs_write_file(path, OUTB, total)) { ksprintf_n(msg, sizeof msg, "%s: %s", T("Can not save"), fs_error()); msg_err = 1; return 0; }
    return total;
}
#endif

/* ============================================================
   окно
   ============================================================ */
#if !defined(JS_HOST) && !defined(VE_TEST)
static int win_w = 600, win_h = 400, playing, ph;      /* ph — бегунок, мс от начала */
static u32 play_t0; static int play_ph0;
static int pw, phh, prv_ok, prv_clip = -1, prv_frame = -1, exporting, exp_done, exp_all;
static int editing, picking, pick_top, npick;          /* ввод надписи; выбор файла */
static char edit_buf[60];
static char pick_name[64][FS_PATH_MAX];
static const char *fx_name(int f) { static const char *n[] = { "Normal", "Black and white", "Sepia", "Brighter", "Negative" }; return T(n[f % 5]); }

static void progress(int done, int all) { exporting = 1; exp_done = done; exp_all = all; desk_redraw(); desk_flush(); }
static int cancelled(void) { while (key_ready()) if (getkey() == KEY_ESC) return 1; return 0; }

static int clip_at(int t, int *frame)                 /* мс -> кусок и кадр в нём */
{
    for (int i = 0; i < nclip; i++) {
        int l = clip_ms(&C[i]);
        if (t < l || i == nclip - 1) {
            int f = C[i].in + (int)((u32)(t < 0 ? 0 : t) * 1000u / (u32)C[i].fus);
            if (f >= C[i].out) f = C[i].out - 1;
            if (f < C[i].in) f = C[i].in;
            *frame = f;
            return i;
        }
        t -= l;
    }
    return -1;
}
static int clip_start(int ci) { int t = 0; for (int i = 0; i < ci; i++) t += clip_ms(&C[i]); return t; }
static u16 *prv_pix(void)
{
    u8 *p = PRV + pw * phh + (pw / 2) * (phh / 2) * 2 + 16;
    return (u16 *)(((unsigned long)p + 15) & ~15ul);
}
static void make_preview(void)                         /* кадр под бегунком -> картинка предпросмотра */
{
    int f, ci = clip_at(ph, &f);
    if (ci < 0 || pw < 16 || phh < 16) { prv_ok = 0; return; }
    if (prv_ok && ci == prv_clip && f == prv_frame) return;
    struct clip *c = &C[ci];
    if (!src_load(c->path)) { prv_ok = 0; return; }
    if (!dec_ok || f < dout || f > dout + 90) { if (!dec_reset(f)) { prv_ok = 0; return; } }
    struct h264_frame *fr = 0;
    while ((fr = dec_next())) {
        if (dout - 1 >= f) break;
        h264_done(dec, fr);
    }
    if (!fr) { prv_ok = 0; dec_ok = 0; return; }
    int ds = pw, Wd = pw, Hd = phh;
    u8 *Y = PRV, *U = Y + ds * Hd, *V = U + (ds / 2) * (Hd / 2);
    u16 *px = prv_pix();
    render(fr, Y, U, V, ds, Wd, Hd, Hd, c, (int)((u32)(f - c->in) * (u32)c->fus / 1000u));
    h264_done(dec, fr);
    for (int y = 0; y < Hd; y++)
        for (int x = 0; x < Wd; x++) {
            int yy = (Y[y * ds + x] - 16) * 298, u = U[(y >> 1) * (ds / 2) + (x >> 1)] - 128, v = V[(y >> 1) * (ds / 2) + (x >> 1)] - 128;
            int r = (yy + 409 * v + 128) >> 8, g = (yy - 100 * u - 208 * v + 128) >> 8, b = (yy + 516 * u + 128) >> 8;
            px[y * Wd + x] = rgb_dither(clampb(r), clampb(g), clampb(b), x, y);
        }
    prv_ok = 1; prv_clip = ci; prv_frame = f;
}
static void tm(char *s, int ms) { int t = ms / 100; ksprintf(s, "%d:%d%d.%d", t / 600, t / 100 % 6, t / 10 % 10, t % 10); }
static void btn(int x, int y, int w, const char *s, u16 c, int on)
{
    gfx_rect(x, y, w, 16, on ? c : LIGHTGRAY);
    gfx_text_fit(x + 3, y + 4, s, on ? WHITE : DARKGRAY, w - 6, 1);
}
#define ROW1 (win_h - 86)
#define TLY  (win_h - 66)
#define ROW2 (win_h - 18)
static const char *row2[] = { "+ Video", "Split", "Delete", "<", ">", "Text", "Effect", "Fade", "Mute", "Save MP4" };
static int r2x[11];                                    /* кнопки нижнего ряда: ширина по надписи */
static void row2_layout(void)
{
    int sum = 0, tw[10];
    for (int i = 0; i < 10; i++) { tw[i] = gfx_tw(T(row2[i])); sum += tw[i]; }
    int pad = (win_w - 8 - sum) / 10;
    if (pad < 4) pad = 4;
    r2x[0] = 4;
    for (int i = 0; i < 10; i++) r2x[i + 1] = r2x[i] + tw[i] + pad;
}
static int row2_x(int i) { return r2x[i]; }
static int se_w(void) { int a = gfx_tw(T("[ Start here")), b = gfx_tw(T("End here ]")); return (a > b ? a : b) + 10; }
static u16 ccol(int i) { static const u8 c[6][3] = { { 70, 120, 200 }, { 200, 110, 60 }, { 80, 160, 90 }, { 160, 90, 170 }, { 190, 160, 50 }, { 60, 160, 170 } }; return rgb_color(c[i % 6][0], c[i % 6][1], c[i % 6][2]); }

static void ve_draw(int x, int y, int w, int h)
{
    win_w = w; win_h = h;
    gfx_rect(x, y, w, h, rgb_color(40, 42, 48));
    if (exporting) {
        gfx_text(x + 20, y + 30, T("Saving the video..."), WHITE);
        int bw = w - 40, k = exp_all ? exp_done * bw / exp_all : 0;
        gfx_rect(x + 20, y + 50, bw, 14, DARKGRAY);
        gfx_rect(x + 20, y + 50, k, 14, rgb_color(90, 200, 120));
        char s[60]; ksprintf(s, "%d / %d  (Esc - %s)", exp_done, exp_all, T("cancel"));
        gfx_text(x + 20, y + 72, s, LIGHTGRAY);
        return;
    }
    if (picking) {
        gfx_text(x + 8, y + 6, T("Choose a video (MP4):"), WHITE);
        if (!npick) gfx_text_fit(x + 8, y + 26, T("No MP4 files in Home, Videos, Pictures, Downloads, /data, /usb, /mac."), LIGHTGRAY, w - 16, 0);
        int rows = (h - 40) / 14;
        for (int i = 0; i < rows && pick_top + i < npick; i++) {
            gfx_rect(x + 6, y + 22 + i * 14, w - 12, 13, (i & 1) ? rgb_color(52, 55, 62) : rgb_color(46, 48, 55));
            gfx_text_fit(x + 10, y + 25 + i * 14, pick_name[pick_top + i], WHITE, w - 20, 0);
        }
        gfx_text(x + 8, y + h - 14, T("Click a file. Esc - back."), LIGHTGRAY);
        return;
    }
    /* предпросмотр */
    int ah = ROW1 - 8, aw = w - 8;
    int nw = aw, nh = aw * 9 / 16;
    if (nclip && C[0].w > 0 && C[0].h > 0) { nw = aw; nh = aw * C[0].h / C[0].w; }   /* как будет в файле: размер первого куска */
    if (nh > ah) { nw = nw * ah / nh; nh = ah; }
    if (nw > 480) { nh = nh * 480 / nw; nw = 480; }
    while (nw * nh > 480 * 270) { nw = nw * 15 / 16; nh = nh * 15 / 16; }   /* память предпросмотра — 512 КБ */
    nw &= ~3; nh &= ~1;
    if (nw != pw || nh != phh) { pw = nw; phh = nh; prv_ok = 0; }
    if (nclip) {
        if (!editing) make_preview();
        if (prv_ok) gfx_blit16(prv_pix(), pw, phh, x + (w - pw) / 2, y + 4 + (ah - phh) / 2, pw, phh);
        else gfx_rect(x + (w - pw) / 2, y + 4 + (ah - phh) / 2, pw, phh, BLACK);
    } else {
        gfx_rect(x + 4, y + 4, aw, ah, BLACK);
        gfx_text_fit(x + 14, y + 14 + ah / 2 - 10, T("Press \"+ Video\" to add an MP4 video."), WHITE, aw - 20, 1);
    }
    /* управление */
    int tot = total_ms();
    char a[32], b[32], s[80];
    tm(a, ph); tm(b, tot);
    btn(x + 4, y + ROW1, 30, "|<", BLUE, nclip);
    btn(x + 36, y + ROW1, 30, "<", BLUE, nclip);
    btn(x + 68, y + ROW1, 60, playing ? T("Pause") : T("Play"), rgb_color(40, 150, 70), nclip);
    btn(x + 130, y + ROW1, 30, ">", BLUE, nclip);
    ksprintf(s, "%s / %s", a, b);
    gfx_text(x + 168, y + ROW1 + 4, s, WHITE);
    btn(x + w - 4 - 2 * se_w() - 4, y + ROW1, se_w(), T("[ Start here"), rgb_color(120, 90, 160), sel >= 0);
    btn(x + w - 4 - se_w(), y + ROW1, se_w(), T("End here ]"), rgb_color(120, 90, 160), sel >= 0);
    /* дорожка */
    int ty = y + TLY, tw = w - 8;
    gfx_rect(x + 4, ty, tw, 30, rgb_color(28, 29, 33));
    if (tot > 0) {
        int t = 0;
        for (int i = 0; i < nclip; i++) {
            int l = clip_ms(&C[i]), x0 = x + 4 + (int)((u32)t * (u32)tw / (u32)tot), x1 = x + 4 + (int)((u32)(t + l) * (u32)tw / (u32)tot);
            if (x1 - x0 < 2) x1 = x0 + 2;
            gfx_rect(x0 + 1, ty + 2, x1 - x0 - 2, 26, ccol(C[i].color));
            if (i == sel) { gfx_frame(x0, ty, x1 - x0, 30, WHITE); gfx_frame(x0 + 1, ty + 1, x1 - x0 - 2, 28, WHITE); }
            const char *nm = C[i].path;
            for (const char *p = C[i].path; *p; p++) if (*p == '/') nm = p + 1;
            gfx_text_fit(x0 + 4, ty + 5, nm, WHITE, x1 - x0 - 8, 0);
            char fl[40]; int k = 0;
            if (C[i].text[0]) fl[k++] = 'T';
            if (C[i].fx) fl[k++] = 'E';
            if (C[i].fade) fl[k++] = 'F';
            if (C[i].mute) fl[k++] = 'M';
            fl[k] = 0;
            if (k) gfx_text_fit(x0 + 4, ty + 17, fl, rgb_color(255, 240, 160), x1 - x0 - 8, 0);
            t += l;
        }
        int px = x + 4 + (int)((u32)ph * (u32)tw / (u32)tot);
        gfx_rect(px, ty - 3, 2, 36, rgb_color(255, 80, 80));
    }
    /* строка: надпись или подсказка */
    int sy = y + TLY + 33;
    if (editing) {
        gfx_rect(x + 4, sy - 1, w - 8, 12, WHITE);
        ksprintf(s, "%s %s_", T("Text:"), edit_buf);
        gfx_text_fit(x + 6, sy + 1, s, BLACK, w - 12, 0);
    } else if (msg[0]) gfx_text_fit(x + 6, sy + 1, msg, msg_err ? rgb_color(255, 120, 120) : rgb_color(150, 230, 160), w - 12, 0);
    else if (sel >= 0 && sel < nclip) {
        tm(a, clip_ms(&C[sel]));
        ksprintf(s, "%d: %s  %dx%d  %s: %s%s%s", sel + 1, a, C[sel].w, C[sel].h, T("Effect"), fx_name(C[sel].fx), C[sel].fade ? T(", fade") : "", C[sel].mute ? T(", no sound") : "");
        gfx_text_fit(x + 6, sy + 1, s, LIGHTGRAY, w - 12, 0);
    }
    row2_layout();
    for (int i = 0; i < 10; i++) {
        int on = i == 0 || (i == 9 ? nclip > 0 : sel >= 0);
        u16 c = i == 0 ? rgb_color(40, 150, 70) : i == 2 ? RED : i == 9 ? rgb_color(220, 120, 30) : BLUE;
        btn(x + row2_x(i), y + ROW2, row2_x(i + 1) - row2_x(i) - 2, T(row2[i]), c, on);
    }
}

static void scan_dir(const char *dir, int depth)
{
    static struct fs_item it[64];
    int n = fs_list(dir, it, 64);
    for (int i = 0; i < n && npick < 64; i++) {
        int l = strlen(it[i].name);
        if (it[i].is_dir) continue;
        if (l > 4 && (!strcmp(it[i].name + l - 4, ".mp4") || !strcmp(it[i].name + l - 4, ".MP4") || !strcmp(it[i].name + l - 4, ".m4v") || !strcmp(it[i].name + l - 4, ".mov")))
            ksprintf_n(pick_name[npick++], FS_PATH_MAX, "%s/%s", dir[1] ? dir : "", it[i].name);
    }
    (void)depth;
}
static void pick_open(void)
{
    npick = 0; pick_top = 0; picking = 1;
    const char *u = user_name();
    char h[FS_PATH_MAX];
    static const char *sub[] = { "", "/Videos", "/Pictures", "/Downloads", "/Desktop", "/Documents", 0 };
    for (int i = 0; sub[i]; i++) { if (u[0]) ksprintf(h, "/home/%s%s", u, sub[i]); else ksprintf(h, "%s", sub[i][0] ? sub[i] : "/"); scan_dir(h, 0); }
    static const char *ext[] = { "/data", "/data/Videos", "/usb", "/usb/Videos", "/mac", "/mac/Movies", 0 };
    u32 sz;
    for (int i = 0; ext[i]; i++) if (fs_stat(ext[i], &sz) == 2) scan_dir(ext[i], 0);
    desk_redraw();
}
int vedit_add(const char *path)                        /* кусок — весь ролик */
{
    if (nclip >= NCLIP) { say(1, T("Too many pieces.")); return 0; }
    say(0, "");
    if (!src_load(path) || !dec_reset(0)) return 0;
    struct clip *c = &C[nclip];
    memset(c, 0, sizeof *c);
    ksprintf_n(c->path, sizeof c->path, "%s", path);
    c->n = M.v.n; c->in = 0; c->out = M.v.n;
    u32 ts = M.v.timescale ? M.v.timescale : 1, dms = t2ms(M.v.duration, ts);
    c->fus = M.v.n ? (int)(dms * 1000u / (u32)M.v.n) : 33333;
    if (c->fus < 5000 || c->fus > 1000000) c->fus = 33333;
    struct h264_frame *fr = dec_next();
    int w, h, st_, cx, cy;
    h264_size(dec, &w, &h, &st_, &cx, &cy);
    if (fr) h264_done(dec, fr);
    if (!fr || w <= 0) { if (h264_oom(dec)) say(1, T("The video is too big for the memory.")); else say(1, T("H.264: can not decode")); dec_ok = 0; return 0; }
    dec_ok = 0;
    c->w = w; c->h = h; c->color = nclip;
    sel = nclip++;
    ph = clip_start(sel);
    prv_ok = 0; prv_clip = -1;
    desk_redraw();
    return 1;
}
static void set_ph(int t) { int tot = total_ms(); if (t > tot - 1) t = tot - 1; if (t < 0) t = 0; ph = t; int f; int ci = clip_at(ph, &f); if (ci >= 0 && !playing) sel = ci; }
static void step(int d)                                /* на кадр вперёд / назад */
{
    int f, ci = clip_at(ph, &f);
    if (ci < 0) return;
    int fms = C[ci].fus / 1000; if (fms < 1) fms = 1;
    set_ph(ph + d * fms + (d > 0 ? 1 : 0));
}
static void do_save(void)
{
    if (web_bg_busy()) { say(1, T("Wait: a download is running.")); return; }
    if (gifrec_active()) { say(1, T("Stop the screen recording first.")); return; }
    char dir[FS_PATH_MAX], path[FS_PATH_MAX + 32];
    ksprintf(dir, "%s", C[0].path);
    int l = strlen(dir);
    while (l > 0 && dir[l - 1] != '/') l--;
    dir[l ? l - 1 : 0] = 0;
    if (!dir[0] || !memcmp(dir, "/sys", 4)) { const char *u = user_name(); if (u[0]) ksprintf(dir, "/home/%s", u); else dir[0] = 0; }
    struct datetime t; rtc_read(&t);
    ksprintf(path, "%s/edit_%02d%02d%02d.mp4", dir, t.hour, t.min, t.sec);
    playing = 0;
    exporting = 1; exp_done = 0; exp_all = 1;
    progress(0, 1);
    while (key_ready()) getkey();
    int sz = export_to(path);
    exporting = 0;
    prv_ok = 0; dec_ok = 0;
    if (sz) { ksprintf_n(msg, sizeof msg, "%s %s (%d KB)", T("Saved:"), path, (sz + 1023) / 1024); msg_err = 0; notify(msg); }
    desk_redraw();
}
static void ve_click(int x, int y)
{
    if (exporting) return;
    if (picking) {
        int i = (y - 22) / 14;
        if (y >= 22 && pick_top + i < npick && i >= 0) { picking = 0; vedit_add(pick_name[pick_top + i]); }
        desk_redraw();
        return;
    }
    if (editing) return;
    msg[0] = 0;
    if (y >= ROW2 && y < ROW2 + 16) {
        int i = 0;
        while (i < 10 && x >= row2_x(i + 1)) i++;
        if (x < 4 || i > 9) return;
        if (i == 0) { pick_open(); return; }
        if (i == 9) { if (nclip) do_save(); return; }
        if (sel < 0 || sel >= nclip) return;
        struct clip *c = &C[sel];
        if (i == 1) {                                  /* разрезать по бегунку */
            int f, ci = clip_at(ph, &f);
            if (ci < 0 || nclip >= NCLIP || f <= C[ci].in || f >= C[ci].out - 1) { say(1, T("Move the slider inside the piece first.")); }
            else {
                for (int k = nclip; k > ci + 1; k--) C[k] = C[k - 1];
                C[ci + 1] = C[ci]; C[ci].out = f; C[ci + 1].in = f; C[ci + 1].color = (C[ci].color + 1) % 6;
                nclip++; sel = ci + 1;
            }
        } else if (i == 2) {
            for (int k = sel; k < nclip - 1; k++) C[k] = C[k + 1];
            nclip--; if (sel >= nclip) sel = nclip - 1;
            set_ph(ph);
        } else if (i == 3 && sel > 0) { struct clip t = C[sel]; C[sel] = C[sel - 1]; C[sel - 1] = t; sel--; ph = clip_start(sel); }
        else if (i == 4 && sel < nclip - 1) { struct clip t = C[sel]; C[sel] = C[sel + 1]; C[sel + 1] = t; sel++; ph = clip_start(sel); }
        else if (i == 5) { editing = 1; ksprintf_n(edit_buf, sizeof edit_buf, "%s", c->text); }
        else if (i == 6) c->fx = (c->fx + 1) % 5;
        else if (i == 7) c->fade = !c->fade;
        else if (i == 8) c->mute = !c->mute;
        prv_ok = 0;
        desk_redraw();
        return;
    }
    if (y >= ROW1 && y < ROW1 + 16 && nclip) {
        if (x >= 4 && x < 34) { playing = 0; set_ph(0); }
        else if (x >= 36 && x < 66) { playing = 0; step(-1); }
        else if (x >= 68 && x < 128) { playing = !playing; if (playing) { if (ph >= total_ms() - 50) ph = 0; play_t0 = timer_ticks(); play_ph0 = ph; } }
        else if (x >= 130 && x < 160) { playing = 0; step(1); }
        else if (sel >= 0 && x >= win_w - 8 - 2 * se_w() && x < win_w - 8 - se_w()) {   /* начало куска — здесь */
            int f, ci = clip_at(ph, &f);
            if (ci == sel && f < C[sel].out - 1) { C[sel].in = f; ph = clip_start(sel); }
            else say(1, T("Put the slider on the selected piece."));
        } else if (sel >= 0 && x >= win_w - 4 - se_w() && x < win_w - 4) {
            int f, ci = clip_at(ph, &f);
            if (ci == sel && f > C[sel].in) { C[sel].out = f + 1; set_ph(clip_start(sel) + clip_ms(&C[sel]) - 1); }
            else say(1, T("Put the slider on the selected piece."));
        }
        prv_ok = 0;
        desk_redraw();
        return;
    }
    if (y >= TLY && y < TLY + 30 && nclip) {           /* дорожка: бегунок сюда, кусок — выбран */
        int tot = total_ms(), t = (int)((u32)(x - 4 < 0 ? 0 : x - 4) * (u32)tot / (u32)(win_w - 8));
        playing = 0;
        set_ph(t);
        int f; sel = clip_at(ph, &f);
        desk_redraw();
    }
}
static void ve_drag(int x, int y)
{
    if (exporting || picking || !nclip) return;
    if (y >= TLY - 10 && y < TLY + 40) { int tot = total_ms(); playing = 0; set_ph((int)((u32)(x - 4 < 0 ? 0 : x - 4) * (u32)tot / (u32)(win_w - 8))); desk_redraw(); }
}
static int ve_key(int k)
{
    if (exporting) return 1;
    if (picking) {
        if (k == KEY_ESC) picking = 0;
        else if ((k == KEY_DOWN || k == KEY_WHEEL_DOWN) && pick_top + 1 < npick) pick_top++;
        else if ((k == KEY_UP || k == KEY_WHEEL_UP) && pick_top > 0) pick_top--;
        desk_redraw();
        return 1;
    }
    if (editing) {
        int n = strlen(edit_buf);
        if (k == '\n') { ksprintf_n(C[sel].text, sizeof C[sel].text, "%s", edit_buf); editing = 0; prv_ok = 0; }
        else if (k == KEY_ESC) editing = 0;
        else if (k == '\b') { if (n) edit_buf[n - 1] = 0; }
        else if ((k >= 32 && k < 127) || letter_key(k)) { if (n < (int)sizeof edit_buf - 1) { edit_buf[n] = k; edit_buf[n + 1] = 0; } }
        else return 0;
        desk_redraw();
        return 1;
    }
    if (!nclip) return 0;
    if (k == ' ') { playing = !playing; if (playing) { if (ph >= total_ms() - 50) ph = 0; play_t0 = timer_ticks(); play_ph0 = ph; } }
    else if (k == KEY_LEFT) { playing = 0; step(-1); }
    else if (k == KEY_RIGHT) { playing = 0; step(1); }
    else if (k == (KEY_LEFT | KEY_SHIFT)) { playing = 0; set_ph(ph - 1000); }
    else if (k == (KEY_RIGHT | KEY_SHIFT)) { playing = 0; set_ph(ph + 1000); }
    else if (k == KEY_HOME) { playing = 0; set_ph(0); }
    else if (k == KEY_END) { playing = 0; set_ph(total_ms()); }
    else return 0;
    desk_redraw();
    return 1;
}
static int ve_anim(void)                               /* играет: бегунок по часам */
{
    if (!playing || exporting) return 0;
    int t = play_ph0 + (int)((timer_ticks() - play_t0) * 1000u / TIMER_HZ), tot = total_ms();
    if (t >= tot) { playing = 0; ph = tot - 1; desk_redraw(); return 0; }
    ph = t;
    int f; int ci = clip_at(ph, &f); if (ci >= 0) sel = ci;
    desk_redraw();
    return 1;
}
static void ve_close(void) { playing = 0; src_drop(); }

int vedit_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 92: if (!himem_ok()) return -1; return 1;
    case 93: ve_draw(p[0], p[1], p[2], p[3]); return 1;
    case 94: ve_click(p[0], p[1]); return 1;
    case 95: return ve_key(n);
    case 96: ve_drag(p[0], p[1]); return 1;
    case 97: return vedit_add(buf);
    case 98: return ve_anim();
    case 99: ve_close(); return 1;
    }
    return -1;
}
#elif !defined(VE_TEST)
int vedit_op(int op, int n, char *buf) { (void)op; (void)n; (void)buf; return -1; }
#endif
