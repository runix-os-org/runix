/* ============================================================
   uvc.c — (4.7) веб-камеры USB (USB Video Class) и окно «Камера».
   В модуле /sys/ext.bin.

   Камера в «описании» перечисляет форматы и размеры кадра. Мы просим
   MJPEG (каждый кадр — картинка JPEG) или YUY2 (точки как есть), не
   больше 640x480, договариваемся (PROBE / COMMIT) и включаем поток.
   Поток — пакеты 8000 раз в секунду; в начале каждого — заголовок:
   бит 0 меняется с каждым новым кадром, бит 1 — «кадр закончился».
   Самим USB занимаются xhci.c и ehci.c (struct uvc_hw).

   Камера включена, только пока её окно на экране: закрыли или
   свернули — через две секунды выключится (и лампочка погаснет).
   Память — CAM_MEM (3 МБ под памятью контроллеров USB), нужно 320 МБ.
   ============================================================ */
#include "runix.h"

#define FB       614400                             /* кадр 640x480 по 2 байта */
#define FBUF(i)  (CAM_MEM + 0x130000 + (i) * FB)
#define PIX      ((u16 *)(CAM_MEM + 0x130000 + 2 * FB))
#define CFG      (CAM_MEM + 0x4000)                 /* описание камеры, до 4 КБ */
_Static_assert(0x130000 + 3 * FB <= 0x300000, "uvc: память");

static struct uvc_hw *H;                            /* камера есть */
static int vs, mj, fi, fr, W, Ht, pcl, cfgl;        /* интерфейс потока, MJPEG?, номера формата и кадра, размер, длина PROBE */
static u32 ival;
static volatile int on, wr_, pos, fid, bad, reading, ready_len, seq;     /* поток: какой буфер пишем, сколько уже... */
static u32 maxpay, bpos;
static int shown, pw, ph, ww, wh, tries, frames, fps;
static u32 seen_t, fps_t, last_f;
static char msg[90];

static u32 g16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 g32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void p32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* ---------- поток (зовут из прерывания таймера) ---------- */
static void finish(void)
{
    u8 *b = FBUF(wr_);
    int ok = pos && !bad && !reading && (mj ? pos > 200 && b[0] == 0xFF && b[1] == 0xD8 : pos == W * Ht * 2);
    if (ok) { ready_len = pos; wr_ ^= 1; seq++; }   /* готовый кадр — в другом буфере */
    pos = bad = 0;
}
static void head(const u8 *p, int n, int *skip)
{
    int hl = n >= 2 ? p[0] : 0;
    if (hl < 2 || hl > n) { *skip = -1; bad = 1; return; }
    if ((p[1] & 1) != fid) { if (pos) finish(); bad = 0; fid = p[1] & 1; }
    if (p[1] & 0x40) bad = 1;
    *skip = hl;
}
static void body(const u8 *p, int n)
{
    if (n > FB - pos) { bad = 1; n = FB - pos; }
    if (n > 0) { memcpy(FBUF(wr_) + pos, p, n); pos += n; }
}
void uvc_packet(const u8 *p, int n)                 /* изохронный пакет: заголовок и данные */
{
    int h;
    if (n < 0) bad = 1;                             /* пакет потерялся: кадр уже с дырой */
    if (!on || n < 2) return;
    head(p, n, &h);
    if (h < 0) return;
    body(p + h, n - h);
    if (p[1] & 2) finish();
}
void uvc_bulk(const u8 *p, int n, int last)         /* камера без изохронной точки: одна посылка кусками */
{
    static u8 fl;
    int h = 0;
    if (n < 0) { bad = 1; n = 0; }
    if (!on) return;
    if (!bpos && n) { head(p, n, &h); fl = h < 0 ? 0 : p[1]; if (h < 0) h = n; }
    body(p + h, n - h);
    bpos += n;
    if (last || (maxpay && bpos >= maxpay)) { if (bpos && (fl & 2)) finish(); bpos = 0; }
}

/* ---------- описание камеры ---------- */
/* лучший кадр: MJPEG лучше YUY2, но сначала — ближе к 640x480 снизу */
static int score(int m, int w, int h)
{
    if (w < 16 || h < 16 || w > 1920 || h > 1200 || (!m && w * h * 2 > FB)) return 0;
    int s = w <= 640 && h <= 480 ? 1000 + w : 700 - w / 4;
    return s * 2 + m;
}
static int parse(const u8 *c, int n)
{
    static const u8 yuy2[8] = { 'Y', 'U', 'Y', '2', 0, 0, 0x10, 0 };
    int ifc = -1, vsi = 0, vc = 0, f = 0, kind = -1, best = 0;
    pcl = 26;
    for (int p = 0; p + 2 <= n && c[p] >= 2 && p + c[p] <= n; p += c[p]) {
        const u8 *d = c + p;
        int l = d[0];
        if (d[1] == 4 && l >= 9) { ifc = d[2]; vsi = d[5] == 0x0E && d[6] == 2; vc = d[5] == 0x0E && d[6] == 1; kind = -1; }
        if (d[1] != 0x24 || l < 3) continue;
        if (vc && d[2] == 1 && l >= 5) pcl = g16(d + 3) >= 0x150 ? 48 : g16(d + 3) >= 0x110 ? 34 : 26;
        if (!vsi) continue;
        if (d[2] == 6 && l >= 4) { kind = 1; f = d[3]; }
        else if (d[2] == 4 && l >= 13) { kind = memcmp(d + 5, yuy2, 8) ? -1 : 0; f = d[3]; }
        else if (d[2] == 0x10 || d[2] == 0x0A || d[2] == 0x0C) kind = -1;
        else if (l >= 25 && kind >= 0 && d[2] == (kind ? 7 : 5)) {
            int s = score(kind, g16(d + 5), g16(d + 7));
            if (s > best) { best = s; vs = ifc; mj = kind; fi = f; fr = d[3]; W = g16(d + 5); Ht = g16(d + 7); ival = g32(d + 21); }
        }
    }
    return best > 0;
}
/* вариант (alt) интерфейса с точкой, которой хватит на need байт за раз */
struct alt { int alt, ep, iso, mps, burst, mult, iv, size; };
static int find_alt(const u8 *c, int n, u32 need, struct alt *a)
{
    int cur = -1, good = 0;
    memset(a, 0, sizeof(*a));
    for (int p = 0; p + 2 <= n && c[p] >= 2 && p + c[p] <= n; p += c[p]) {
        const u8 *d = c + p;
        if (d[1] == 4 && d[0] >= 9) cur = d[2] == vs ? d[3] : -1;
        if (d[1] != 5 || d[0] < 7 || cur < 0 || !(d[2] & 0x80)) continue;
        struct alt b = { cur, d[2] & 15, (d[3] & 3) == 1, (int)(g16(d + 4) & 0x7FF), (int)(g16(d + 4) >> 11 & 3), 0, d[6], 0 };
        if (!b.iso && (d[3] & 3) != 2) continue;
        const u8 *e = d + d[0];
        if (p + d[0] + 6 <= n && e[0] >= 6 && e[1] == 0x30) { b.burst = e[2] & 15; b.mult = b.iso ? e[3] & 3 : 0; }
        b.size = b.iso ? b.mps * (b.burst + 1) * (b.mult + 1) : b.mps;
        if (!b.ep || !b.mps || (b.iso && b.size > 3072)) continue;
        int g = !b.iso || (u32)b.size >= need;
        if (!a->ep || (g && (!good || b.size < a->size)) || (!g && !good && b.size > a->size)) { *a = b; good = g; }
    }
    return a->ep != 0;
}
int uvc_probe(struct uvc_hw *h, const u8 *dd)
{
    if (H || usb_low || (dd[4] != 0xEF && dd[4] != 0x0E && dd[4])) return 0;
    u8 *c = CFG;
    memset(c, 0, 16);
    if (h->ctrl(0x80, 6, 0x0200, 0, 9, c) < 9) return 0;
    int n = g16(c + 2);
    if (n < 40) return 0;                           /* камера о себе рассказывает много */
    if (n > 4096) n = 4096;
    if (h->ctrl(0x80, 6, 0x0200, 0, n, c) < n || !parse(c, n)) return 0;
    if (h->ctrl(0x00, 9, c[5], 0, 0, 0) < 0) return 0;
    cfgl = n; H = h; on = 0; tries = 0; shown = seq;
    char l[90];
    ksprintf(l, "USB camera: %s %d x %d", mj ? "MJPEG" : "YUY2", W, Ht);
    klog(l);
    return 1;
}
void uvc_gone(void) { if (H) klog("USB camera: unplugged"); H = 0; on = 0; pw = 0; }

/* ---------- включить и выключить ---------- */
static int start(void)
{
    static u8 pc[48];
    struct alt a;
    memset(pc, 0, 48);
    pc[0] = 1; pc[2] = fi; pc[3] = fr; p32(pc + 4, ival ? ival : 333333);
    if (H->ctrl(0x21, 1, 0x100, vs, pcl, pc) < 0) return 1;            /* PROBE: хотим так */
    if (H->ctrl(0xA1, 0x81, 0x100, vs, pcl, pc) < 0) return 2;         /* а как согласна камера? */
    if (pc[2] != fi || pc[3] != fr) return 3;
    maxpay = g32(pc + 22);
    if (H->ctrl(0x21, 1, 0x200, vs, pcl, pc) < 0) return 4;            /* COMMIT: договорились */
    if (!find_alt(CFG, cfgl, maxpay ? maxpay : 3072, &a)) return 5;
    if (!H->open(a.ep, a.iso, a.mps, a.burst, a.mult, a.iv, a.size)) return 6;
    if (a.iso && H->ctrl(0x01, 11, a.alt, vs, 0, 0) < 0) { H->close(); return 7; }
    wr_ = pos = bad = reading = ready_len = 0; bpos = 0; fid = -1; last_f = timer_ticks();
    on = 1;
    H->run();
    return 0;
}
static void stop(void)
{
    if (!on) return;
    on = 0;
    if (!H) return;
    H->close();
    H->ctrl(0x01, 11, 0, vs, 0, 0);                 /* alt 0 — потока нет */
}
void uvc_tick(void)                                 /* раз в секунду */
{
    int want = H && seen_t && timer_ticks() - seen_t < 2 * TIMER_HZ;
    if (!want) { stop(); tries = 0; return; }
    if (on && seq != fps) { last_f = timer_ticks(); fps = seq; }
    if (on && timer_ticks() - last_f > 4 * TIMER_HZ && tries < 4) { stop(); klog("USB camera: no picture, starting again"); }
    if (!on && tries < 4) {
        int r = start();
        tries++;
        if (r) { char l[60]; ksprintf(l, "USB camera: did not start (step %d)", r); klog(l); }
    }
}

/* ---------- кадр ---------- */
/* Камеры часто не кладут в JPEG таблицы Хаффмана (они у всех одинаковые, из стандарта): вставить */
static const u8 dht_bits[4][17] = {
    { 0x00, 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 }, { 0x10, 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7D },
    { 0x01, 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 }, { 0x11, 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77 } };
static const u8 ac0[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,0x22,0x71,0x14,0x32,0x81,0x91,0xA1,0x08,0x23,0x42,0xB1,0xC1,0x15,0x52,0xD1,0xF0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0A,0x16,0x17,0x18,0x19,0x1A,0x25,0x26,0x27,0x28,0x29,0x2A,0x34,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,0xC4,0xC5,
    0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE1,0xE2,0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,0xF9,0xFA };
static const u8 ac1[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xA1,0xB1,0xC1,0x09,0x23,0x33,0x52,0xF0,
    0x15,0x62,0x72,0xD1,0x0A,0x16,0x24,0x34,0xE1,0x25,0xF1,0x17,0x18,0x19,0x1A,0x26,0x27,0x28,0x29,0x2A,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,
    0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE2,0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,0xF9,0xFA };
static int add_dht(u8 *b, int n)                    /* новая длина; в буфере есть место */
{
    int p = 2;
    while (p + 4 <= n && b[p] == 0xFF && b[p + 1] != 0xDA) { if (b[p + 1] == 0xC4) return n; p += 2 + (b[p + 2] << 8 | b[p + 3]); }
    if (p + 4 > n || b[p] != 0xFF || n + 420 > FB) return n;
    memmove(b + p + 420, b + p, n - p);
    u8 *o = b + p;
    *o++ = 0xFF; *o++ = 0xC4; *o++ = 1; *o++ = 0xA2;                    /* 418 байт */
    for (int t = 0; t < 4; t++) {
        memcpy(o, dht_bits[t], 17); o += 17;
        if (t & 1) { memcpy(o, t == 1 ? ac0 : ac1, 162); o += 162; } else for (int i = 0; i < 12; i++) *o++ = i;
    }
    return n + 420;
}
static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void take(void)                              /* новый кадр -> PIX в цветах экрана */
{
    if (!on || seq == shown || !ready_len) return;
    reading = 1; __asm__ volatile("" : : : "memory");                   /* пока читаем, буфер не меняют */
    u8 *b = FBUF(wr_ ^ 1);
    shown = seq;
    if (mj) {
        u8 *rgb; int w, h; const char *e;
        ready_len = add_dht(b, ready_len);
        if (image_decode(b, ready_len, &rgb, &w, &h, &e) && w > 0 && h > 0) {
            int k = 1;
            while ((w / k) * (h / k) > FB / 2) k++;
            pw = w / k; ph = h / k;
            for (int y = 0; y < ph; y++) { const u8 *s = rgb + y * k * w * 3; u16 *o = PIX + y * pw; for (int x = 0; x < pw; x++, s += 3 * k) *o++ = rgb_color(s[0], s[1], s[2]); }
            frames++;
        }
    } else {
        u16 *o = PIX;
        pw = W & ~1; ph = Ht;
        for (int y = 0; y < ph; y++) {
            const u8 *s = b + y * W * 2;
            for (int x = 0; x < pw; x += 2, s += 4) {
                int u = s[1] - 128, v = s[3] - 128, r = 409 * v + 128, g = -100 * u - 208 * v + 128, l = 516 * u + 128;
                for (int k = 0; k < 4; k += 2) { int c = 298 * (s[k] - 16); *o++ = rgb_color(clamp((c + r) >> 8), clamp((c + g) >> 8), clamp((c + l) >> 8)); }
            }
        }
        frames++;
    }
    __asm__ volatile("" : : : "memory"); reading = 0;
}

/* ---------- окно «Камера» ---------- */
static void photo(void)
{
    char dir[FS_PATH_MAX], path[FS_PATH_MAX + 32];
    const char *u = user_name();
    u32 sz; struct datetime t; int ok;
    if (!on || !pw) return;
    if (u[0]) ksprintf(dir, "/home/%s/Pictures", u); else ksprintf(dir, "/Pictures");
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    rtc_read(&t);
    ksprintf(path, "%s/photo_%02d%02d_%02d%02d%02d.%s", dir, t.month, t.day, t.hour, t.min, t.sec, mj ? "jpg" : "png");
    if (mj) { reading = 1; __asm__ volatile("" : : : "memory"); ready_len = add_dht(FBUF(wr_ ^ 1), ready_len); ok = fs_write_file(path, FBUF(wr_ ^ 1), ready_len); reading = 0; ok = fs_stat(path, &sz) == 1 && sz > 0; }
    else ok = png_save(path, PIX, pw, ph);
    ksprintf(msg, "%s: %s", T(ok ? "Photo saved to Pictures" : "Can't save the photo"), ok ? path + strlen(dir) + 1 : fs_error());
}
static void draw(int x, int y, int w, int h)
{
    ww = w; wh = h;
    if (!seen_t || timer_ticks() - seen_t > 2 * TIMER_HZ) { msg[0] = 0; pw = 0; shown = seq; }
    seen_t = timer_ticks(); if (!seen_t) seen_t = 1;
    take();
    int bh = h - 26;
    gfx_rect(x, y, w, bh, BLACK);
    if (pw && H) {
        int dw = w, dh = w * ph / pw;
        if (dh > bh) { dh = bh; dw = bh * pw / ph; }
        gfx_blit16(PIX, pw, ph, x + (w - dw) / 2, y + (bh - dh) / 2, dw, dh);
    } else gfx_text_fit(x + 12, y + bh / 2 - 4, T(usb_low ? "The camera needs 320 MB of memory" : !H ? "No camera found. Plug in a USB camera." : tries >= 4 && !on ? "The camera does not answer" : "Turning the camera on..."), WHITE, w - 24, 0);
    gfx_button(x + 6, y + h - 21, 110, 16, "Take a photo", on && pw ? BLUE : DARKGRAY);
    gfx_text_fit(x + 124, y + h - 17, msg[0] ? msg : T("On only while this window is open"), DARKGRAY, w - 130, 1);
}
long uvc_win(int op, int *a)                        /* extras.c: 23 рисовать, 24 щелчок, 25 клавиша */
{
    if (op == 23) draw(a[0], a[1], a[2], a[3]);
    else if (op == 24) { if (a[1] >= wh - 21 && a[1] < wh - 5 && a[0] >= 6 && a[0] < 116) photo(); }
    else if (op == 25 && (a[0] == ' ' || a[0] == '\n')) { photo(); return 1; }
    return 0;
}
