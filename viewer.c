/* ============================================================
   viewer.c — просмотр картинок (окно Viewer).

   Открывает:
     .pic  — картинки Paint (все три вида: старые 80x50,
             RPIC и RPI2);
     .bmp  — самый простой формат картинок Windows: без сжатия,
             точки записаны подряд, по 3 байта (синий, зелёный,
             красный), строки — снизу вверх. Понимаем 24, 32
             и 8 бит на точку.
     .png, .jpg — сжатые картинки: их распаковывает image.c;
             большие уменьшаются до 256x192.

   У нас палитра, а не "любой цвет": каждой точке BMP подбираем
   ближайший из 125 цветов куба 5x5x5 (или оттенок серого).
   Клавиши: + и - меняют увеличение.

   Фоторедактор (для любой картинки, кроме анимации):
     R — повернуть направо, L — налево, H — отразить,
     B — светлее, D — темнее, G — чёрно-белая,
     C — обрезать: стрелки двигают рамку, Shift+стрелки меняют
         её размер, Enter — обрезать, Esc — передумать,
     U — вернуть как было, S — сохранить как .png.
     (3.6) K — контрастнее, N — негатив, P — сепия, O — мягче
     (размыть), E — резче (фильтры живут в модуле /sys/ext2.bin).
   ============================================================ */
#include "runix.h"

#define MAX_W 256
#define MAX_H 192

static u16 *const img = (u16 *)KB_VIEW_IMG, *const orig = (u16 *)KB_VIEW_ORIG;   /* MAX_W*MAX_H точек, в памяти 52 МБ */
#define tmp ((u16 *)0x1300000)                     /* временный буфер — в памяти больших загрузок (нужен на миг) */
static int iw, ih, zoom, is_pic, ow_, oh_, edited;
static int crop, cx0, cy0, cw0, ch0;               /* рамка обрезки */
static char name[FS_PATH_MAX];
static const char *err = "No picture. Open one from Files.";
static u8 *file = (u8 *)BIG(12);

/* Похоже на картинку, которую умеет image_decode: PNG, JPEG, GIF, WebP или SVG */
int picture_sniff(const u8 *f, int n)
{
    if (n >= 4 && f[1] == 'P' && f[2] == 'N' && f[3] == 'G') return 1;
    if (n >= 2 && f[0] == 0xFF && f[1] == 0xD8) return 1;
    if (n >= 4 && !memcmp(f, "GIF8", 4)) return 1;
    if (n >= 12 && !memcmp(f, "RIFF", 4) && !memcmp(f + 8, "WEBP", 4)) return 1;
    int i = 0;
    if (n > 3 && f[0] == 0xEF && f[1] == 0xBB) i = 3;
    while (i < n && (f[i] == ' ' || f[i] == '\n' || f[i] == '\r' || f[i] == '\t')) i++;
    if (i < n && f[i] == '<') for (int k = i; k + 4 < n && k < 4096; k++) if (!memcmp(f + k, "<svg", 4)) return 1;
    return 0;
}

/* Ближайший цвет палитры для r, g, b (0..255) */
static u16 nearest(int r, int g, int b)
{
    return rgb_color(r, g, b);                                        /* 2048 цветов (gfx.c) */
}

static int rd16(int o) { return file[o] | file[o + 1] << 8; }
static int rd32(int o) { return file[o] | file[o + 1] << 8 | file[o + 2] << 16 | file[o + 3] << 24; }

static int load_bmp(int n)
{
    if (n < 54) { err = "The file is too short."; return 0; }
    int off = rd32(10), w = rd32(18), h = rd32(22), bpp = rd16(28), comp = rd32(30);
    int flip = h > 0;                               /* обычно строки идут снизу вверх */
    if (h < 0) h = -h;
    if (comp != 0 || (bpp != 24 && bpp != 32 && bpp != 8)) { err = "This kind of BMP is not supported."; return 0; }
    if (w < 1 || h < 1 || w > MAX_W || h > MAX_H) { err = "The picture is too big (256x192 max)."; return 0; }
    int row = (w * bpp / 8 + 3) & ~3;               /* строки выровнены по 4 байта */
    if (off + row * h > n) { err = "The file is cut off (256 KB max)."; return 0; }
    for (int y = 0; y < h; y++) {
        const u8 *p = file + off + (flip ? h - 1 - y : y) * row;
        for (int x = 0; x < w; x++) {
            if (bpp == 8) { const u8 *c = file + 54 + p[x] * 4; img[y * w + x] = rgb_dither(c[2], c[1], c[0], x, y); }
            else { const u8 *c = p + x * (bpp / 8); img[y * w + x] = rgb_dither(c[2], c[1], c[0], x, y); }
        }
    }
    iw = w; ih = h;
    return 1;
}

static int load_pic(int n)
{
    if (n == 80 * 50) {
        for (int i = 0; i < 4000; i++) img[i] = file[i];
        iw = 80; ih = 50;
        return 1;
    }
    if (n < 8 || (memcmp(file, "RPIC", 4) != 0 && memcmp(file, "RPI2", 4) != 0)) { err = "This is not a picture."; return 0; }
    int wide = file[3] == '2', w = rd16(4), h = rd16(6);
    if (w < 1 || h < 1 || w > MAX_W || h > MAX_H || 8 + w * h * (wide ? 2 : 1) > n) { err = "The picture is broken."; return 0; }
    for (int i = 0; i < w * h; i++) img[i] = wide ? rd16(8 + i * 2) : file[8 + i];
    iw = w; ih = h;
    return 1;
}

/* PNG, JPEG или GIF из памяти -> точки нашей палитры в dst, уменьшив
   до maxw x maxh (каждая точка — среднее своего квадратика).
   1 — получилось. Нужно и браузеру: картинки на страницах. */
/* Уменьшить картинку RGB (w x h) до ow x oh: каждая точка — среднее своего квадратика */
static void downscale(const u8 *rgb, int w, int h, u16 *dst, int ow, int oh)
{
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) {
            int x0 = x * w / ow, x1 = (x + 1) * w / ow, y0 = y * h / oh, y1 = (y + 1) * h / oh;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            int r = 0, g = 0, b = 0, cnt = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) { const u8 *p = rgb + (yy * w + xx) * 3; r += p[0]; g += p[1]; b += p[2]; cnt++; }
            dst[y * ow + x] = rgb_dither(r / cnt, g / cnt, b / cnt, x, y);
        }
}

static void fit_size(int w, int h, int maxw, int maxh, int *ow, int *oh)
{
    *ow = w; *oh = h;
    if (*ow > maxw) { *oh = *oh * maxw / *ow; *ow = maxw; }
    if (*oh > maxh) { *ow = *ow * maxh / *oh; *oh = maxh; }
    if (*ow < 1) *ow = 1;
    if (*oh < 1) *oh = 1;
}

/* PNG, JPEG или GIF из памяти -> точки нашей палитры в dst, уменьшив
   до maxw x maxh. 1 — получилось. Нужно и браузеру: картинки на страницах. */
int picture_decode(const u8 *data, int n, u16 *dst, int maxw, int maxh, int *pw, int *ph, const char **e)
{
    u8 *rgb;
    int w, h;
    if (!image_decode(data, n, &rgb, &w, &h, e)) return 0;          /* распаковать (image.c) */
    fit_size(w, h, maxw, maxh, pw, ph);
    downscale(rgb, w, h, dst, *pw, *ph);
    return 1;
}

/* ---------- анимированный GIF: кадры храним здесь (1 МБ) ---------- */
#define ANIM_MEM (512 * 1024)                       /* 1 МБ кадров (в памяти 52 МБ, runix.h KB_ANIM) */
#define ANIM_MAX 64
static u16 *const anim_mem = (u16 *)KB_ANIM;
static u16 *anim_fr[ANIM_MAX];
static int anim_delay[ANIM_MAX], anim_n, anim_used, anim_total;
static u32 anim_t0;

static int anim_frame(const u8 *rgb, int w, int h, int delay)
{
    int ow, oh;
    fit_size(w, h, MAX_W, MAX_H, &ow, &oh);
    if (anim_n == ANIM_MAX || anim_used + ow * oh > ANIM_MEM) return 0;   /* больше не помещается */
    anim_fr[anim_n] = anim_mem + anim_used;
    downscale(rgb, w, h, anim_fr[anim_n], ow, oh);
    anim_delay[anim_n] = delay < 2 ? 10 : delay;                         /* 0 — браузеры показывают ~0.1 с */
    anim_total += anim_delay[anim_n];
    anim_used += ow * oh;
    anim_n++;
    iw = ow; ih = oh;
    return 1;
}

/* ---------- видео: AVI с кадрами JPEG (MJPEG) ----------
   AVI — коробка RIFF: заголовок (сколько микросекунд на кадр) и список
   "movi", где кадры лежат подряд кусками "00dc". В MJPEG каждый кадр —
   обычная картинка JPEG: её и распаковываем (image.c), когда подошло время.
   Файл держим в памяти обоев (80..88 МБ): она нужна, только пока ставят обои. */
#define VID_MEM  ((u8 *)0x5000000)
#define VID_MAX  0x780000                           /* файл — до 7.5 МБ */
#define VID_IDX  ((u32 *)0x5780000)                 /* где кадры: смещение и длина (до 2048) */
#define VID_PIX  ((u16 *)0x5790000)                 /* готовый кадр 320x240 */
#define VID_FR   2048
static int vid_n, vid_ms, vid_cur = -1, vid_paused, vid_pause_at;
static u32 vid_t0;

static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }


static int video_load(const char *path)
{
    vid_n = 0; vid_cur = -1; vid_paused = 0;
    if (!himem_ok()) { err = "Video needs 96 MB of memory."; return 0; }
    int n = fs_read_file(path, VID_MEM, VID_MAX);
    const u8 *d = VID_MEM;
    if (n < 64 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "AVI ", 4)) { err = "This is not an AVI video."; return 0; }
    vid_ms = 66;
    for (int i = 12; i + 8 < n && i < 4096; i++)          /* avih: микросекунд на кадр */
        if (!memcmp(d + i, "avih", 4)) { u32 us = le32(d + i + 8); if (us >= 1000 && us < 2000000) vid_ms = us / 1000; break; }
    int mv = -1;
    for (int i = 12; i + 12 < n; i++) if (!memcmp(d + i, "LIST", 4) && !memcmp(d + i + 8, "movi", 4)) { mv = i + 12; break; }
    if (mv < 0) { err = "AVI: no frames (movi)."; return 0; }
    for (int p = mv; p + 8 <= n && vid_n < VID_FR; ) {     /* кадры: "00dc" / "00db", длина, данные (до чётного) */
        u32 len = le32(d + p + 4);
        if (!memcmp(d + p, "LIST", 4)) { p += 12; continue; }
        if (len > (u32)n || p + 8 + (int)len > n) break;
        if ((d[p + 2] == 'd' && (d[p + 3] == 'c' || d[p + 3] == 'b')) && len > 4) {
            if (d[p + 8] != 0xFF || d[p + 9] != 0xD8) { err = "Runix plays only MJPEG AVI videos."; return 0; }
            VID_IDX[vid_n * 2] = p + 8; VID_IDX[vid_n * 2 + 1] = len;
            vid_n++;
        }
        if (!memcmp(d + p, "idx1", 4)) break;
        p += 8 + len + (len & 1);
    }
    if (!vid_n) { err = "AVI: no video frames."; return 0; }
    u8 *rgb;
    int w, h;
    if (!image_decode(VID_MEM + VID_IDX[0], VID_IDX[1], &rgb, &w, &h, &err)) { vid_n = 0; return 0; }
    fit_size(w, h, 320, 240, &iw, &ih);
    downscale(rgb, w, h, VID_PIX, iw, ih);
    vid_cur = 0;
    vid_t0 = timer_ticks();
    return 1;
}

static const u16 *video_frame(void)                   /* нужный по времени кадр (распаковать, если новый) */
{
    u32 ms = vid_paused ? (u32)vid_pause_at : (timer_ticks() - vid_t0) * 1000 / TIMER_HZ;
    int f = (int)(ms / (u32)(vid_ms ? vid_ms : 1)) % vid_n;
    if (f != vid_cur) {
        u8 *rgb;
        int w, h;
        const char *e;
        if (image_decode(VID_MEM + VID_IDX[f * 2], VID_IDX[f * 2 + 1], &rgb, &w, &h, &e)) downscale(rgb, w, h, VID_PIX, iw, ih);
        vid_cur = f;
    }
    return VID_PIX;
}

static int anim_paused, anim_cur, vw = 330, vh = 220;     /* GIF: пауза и кадр на паузе; размер окна (для щелчков) */
int viewer_animating(void) { return (anim_n > 1 && !anim_paused) || (vid_n > 1 && !vid_paused); }
/* кадр GIF, который идёт сейчас */
static int anim_now(void)
{
    if (anim_paused) return anim_cur;
    int t = (timer_ticks() - anim_t0) * (100 / TIMER_HZ) % anim_total;
    for (int k = 0; k < anim_n; k++) { if (t < anim_delay[k]) return k; t -= anim_delay[k]; }
    return 0;
}
/* кнопки "<", "пауза/пуск", ">" (GIF и видео): d = -1, 0, +1 */
static void media_ctl(int d)
{
    if (anim_n > 1) {
        if (d == 0) {
            if (anim_paused) {                              /* пуск с этого кадра */
                int t = 0;
                for (int k = 0; k < anim_cur; k++) t += anim_delay[k];
                anim_t0 = timer_ticks() - (u32)t * TIMER_HZ / 100;
                anim_paused = 0;
            } else { anim_cur = anim_now(); anim_paused = 1; }
        } else { if (!anim_paused) { anim_cur = anim_now(); anim_paused = 1; } anim_cur = (anim_cur + d + anim_n) % anim_n; }
    } else if (vid_n) {
        u32 now = (timer_ticks() - vid_t0) * 1000 / TIMER_HZ;
        if (d == 0) {
            if (vid_paused) { vid_t0 = timer_ticks() - (u32)vid_pause_at * TIMER_HZ / 1000; vid_paused = 0; }
            else { vid_pause_at = now; vid_paused = 1; }
        } else {
            int at = vid_paused ? vid_pause_at : (int)now;
            at += d * 5000;
            if (at < 0) at = 0;
            if (vid_paused) vid_pause_at = at; else vid_t0 = timer_ticks() - (u32)at * TIMER_HZ / 1000;
        }
    }
    desk_redraw();
}

/* Маленькая копия картинки (для значка на столе), не трогая окно Viewer */
int picture_thumb(const char *path, u16 *dst, int tw, int th, int *w, int *h)
{
    int n = fs_read_file(path, file, FILE_MAX);
    if (n < 4) return 0;
    if (!picture_sniff(file, n)) return 0;
    const char *e;
    return picture_decode(file, n, dst, tw, th, w, h, &e);
}

/* Прочитать картинку из файла в img. 1 — получилось */
static int load_any(const char *path)
{
    iw = ih = 0;
    anim_n = 0; anim_used = 0; anim_total = 0; anim_paused = 0; anim_cur = 0;
    vid_n = 0;
    int pl = strlen(path);
    if (pl > 4 && (!strcmp(path + pl - 4, ".avi") || !strcmp(path + pl - 4, ".AVI") || !strcmp(path + pl - 4, ".mp4") ||
                   !strcmp(path + pl - 4, ".MP4") || !strcmp(path + pl - 4, ".m4v") || !strcmp(path + pl - 4, ".mov"))) return video_load(path);
    int n = fs_read_file(path, file, FILE_MAX);
    if (n < 0) { err = "Can not read the file (256 KB max)."; return 0; }
    if (n >= 2 && file[0] == 'B' && file[1] == 'M') return load_bmp(n);
    if (picture_sniff(file, n)) {
        if (!memcmp(file, "GIF8", 4) && image_gif_frames(file, n, anim_frame, &err) > 1) {   /* анимация */
            memcpy(img, anim_fr[0], iw * ih * 2);
            anim_t0 = timer_ticks();
            return 1;
        }
        anim_n = 0;
        return picture_decode(file, n, img, MAX_W, MAX_H, &iw, &ih, &err);
    }
    return load_pic(n);
}

/* Для обоев: картинку path — в dst (не больше max точек). 1 — получилось */
int picture_copy(const char *path, u16 *dst, int max, int *w, int *h)
{
    if (!load_any(path) || iw * ih > max) return 0;
    memcpy(dst, img, iw * ih * 2);
    *w = iw; *h = ih;
    return 1;
}

const char *viewer_path(void) { return name; }

/* Открыть файл в окне Viewer */
void viewer_open(const char *path)
{
    int l = strlen(path);
    if (l >= FS_PATH_MAX) return;
    if ((l > 4 && (!strcmp(path + l - 4, ".mp4") || !strcmp(path + l - 4, ".MP4") || !strcmp(path + l - 4, ".m4v") || !strcmp(path + l - 4, ".mov"))) || (l > 5 && !strcmp(path + l - 5, ".m3u8"))) {
        video_open(path);                           /* ролики MP4 — в окне "Видео" */
        return;
    }
    memcpy(name, path, l + 1);
    zoom = 0;                                       /* 0 — подобрать само */
    is_pic = l > 4 && strcmp(path + l - 4, ".pic") == 0;
    load_any(path);
    memcpy(orig, img, iw * ih * 2); ow_ = iw; oh_ = ih;   /* для "вернуть как было" */
    crop = edited = 0;
    desk_open(APP_VIEWER);
    desk_redraw();
}

void viewer_draw(int x, int y, int w, int h)
{
    gfx_rect(x + 2, y + 2, w - 4, h - 16, DARKGRAY);
    if (!iw) { gfx_text(x + 8, y + 10, err, WHITE); return; }
    const u16 *pix = vid_n ? video_frame() : anim_n > 1 ? anim_fr[0] : img;     /* видео / анимация: какой кадр сейчас */
    vw = w; vh = h;
    if (anim_n > 1) pix = anim_fr[anim_now()];
    int fit = (w - 8) / iw < (h - 20) / ih ? (w - 8) / iw : (h - 20) / ih;
    if (fit < 1) fit = 1;
    int z = zoom ? zoom : fit;
    int ox = x + (w - iw * z) / 2, oy = y + 2 + (h - 16 - ih * z) / 2;
    if (ox < x + 2) ox = x + 2;
    if (oy < y + 2) oy = y + 2;
    for (int j = 0; j < ih; j++) {
        if (oy + j * z + z > y + h - 14) break;     /* не вылезать из окна */
        for (int i = 0; i < iw; ) {                 /* одинаковые соседние точки — одним куском */
            int run = 1;
            while (i + run < iw && pix[j * iw + i + run] == pix[j * iw + i]) run++;
            int rx = ox + i * z, rw = run * z;
            if (rx + rw > x + w - 2) rw = x + w - 2 - rx;
            if (rw > 0) gfx_rect(rx, oy + j * z, rw, z, pix[j * iw + i]);
            i += run;
        }
    }
    if (crop) {                                     /* рамка обрезки */
        int fx = ox + cx0 * z, fy = oy + cy0 * z;
        gfx_frame(fx, fy, cw0 * z, ch0 * z, YELLOW);
        gfx_frame(fx - 1, fy - 1, cw0 * z + 2, ch0 * z + 2, BLACK);
    }
    char s[100];
    const char *b = name;
    for (const char *p = name; *p; p++) if (*p == '/') b = p + 1;
    if (vid_n) ksprintf(s, "%s  %dx%d  %d/%d  %s", b, iw, ih, vid_cur + 1, vid_n, vid_paused ? T("Space - play") : T("Space - pause"));
    else if (anim_n > 1) ksprintf(s, "%s  %d/%d", b, anim_now() + 1, anim_n);
    else if (crop) ksprintf(s, "%s %dx%d  %s", T("Crop:"), cw0, ch0, T("arrows, Shift+arrows, Enter"));
    else ksprintf(s, "%s%s %dx%d  R L H B D G K N P O E C U S", edited ? "*" : "", b, iw, ih);
    s[(w - 50) / 8 > 0 ? (w - 50) / 8 : 0] = 0;
    gfx_text(x + 4, y + h - 11, s, BLACK);
    if (anim_n > 1 || vid_n) {                      /* кнопки: назад, пауза/пуск, вперёд */
        int paused = anim_n > 1 ? anim_paused : vid_paused;
        gfx_button(x + w - 86, y + h - 13, 22, 12, "<", BLUE);
        gfx_rect(x + w - 62, y + h - 13, 34, 12, paused ? GREEN : BLUE);
        if (paused) { for (int i = 0; i < 4; i++) gfx_rect(x + w - 49 + i, y + h - 11 + i, 1, 8 - i * 2, WHITE); }   /* треугольник "пуск" */
        else { gfx_rect(x + w - 50, y + h - 11, 2, 8, WHITE); gfx_rect(x + w - 45, y + h - 11, 2, 8, WHITE); }    /* "пауза" */
        gfx_button(x + w - 26, y + h - 13, 22, 12, ">", BLUE);
    } else if (is_pic) { gfx_button(x + w - 44, y + h - 13, 40, 12, "Edit", BLUE); }
}

void viewer_click(int x, int y)
{
    if ((anim_n > 1 || vid_n) && y >= vh - 13) {     /* кнопки управления */
        if (x >= vw - 86 && x < vw - 64) media_ctl(-1);
        else if (x >= vw - 62 && x < vw - 28) media_ctl(0);
        else if (x >= vw - 26 && x < vw - 4) media_ctl(1);
        return;
    }
    /* кнопка Edit — в правом нижнем углу; размер окна — как в таблице программ */
    if (is_pic && iw && y >= 220 - 14 - 13 && x >= 330 - 4 - 44) {
        paint_set_file(name);
        desk_open(APP_PAINT);
        paint_open();
    }
}

/* ---------- фоторедактор ---------- */
static void rotate(int right)
{
    for (int y = 0; y < ih; y++)
        for (int x = 0; x < iw; x++) {
            int nx = right ? ih - 1 - y : y, ny = right ? x : iw - 1 - x;   /* новая ширина — ih */
            tmp[ny * ih + nx] = img[y * iw + x];
        }
    int t = iw; iw = ih; ih = t;
    memcpy(img, tmp, iw * ih * 2);
}

static void light(int d)                            /* d > 0 — светлее, < 0 — темнее, 0 — серая */
{
    for (int i = 0; i < iw * ih; i++) {
        u32 c = gfx_rgb(img[i]);
        int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
        if (d == 0) { int v = (r * 3 + g * 6 + b) / 10; r = g = b = v; }
        else { r += d; g += d; b += d; }
        r = r < 0 ? 0 : r > 255 ? 255 : r;
        g = g < 0 ? 0 : g > 255 ? 255 : g;
        b = b < 0 ? 0 : b > 255 ? 255 : b;
        img[i] = nearest(r, g, b);
    }
}

static void save_png(void)
{
    char nm[40];
    const char *b = name;
    for (const char *p = name; *p; p++) if (*p == '/') b = p + 1;
    int l = 0;
    while (b[l] && b[l] != '.' && l < 24) { nm[l] = b[l]; l++; }
    memcpy(nm + l, "_edit", 6);
    if (!desk_prompt("Save the picture as (name)", nm, 30)) return;
    char dir[FS_PATH_MAX], path[FS_PATH_MAX + 48];
    int dl = b - name;
    memcpy(dir, name, dl); dir[dl] = 0;
    if (!dl) ksprintf(dir, "/");
    ksprintf(path, "%s%s%s.png", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", nm);
    if (png_save(path, img, iw, ih)) { notify("Saved"); notify(path); edited = 0; }
    else notify(fs_error());
}

int viewer_key(int k)
{
    if (!iw) return 0;
    if (anim_n > 1) {                               /* GIF: пробел — пауза, стрелки — кадр назад/вперёд */
        if (k == ' ') { media_ctl(0); return 1; }
        if (k == KEY_LEFT) { media_ctl(-1); return 1; }
        if (k == KEY_RIGHT) { media_ctl(1); return 1; }
    }
    if (vid_n) {                                    /* видео: пробел — пауза, стрелки — 5 секунд назад/вперёд */
        u32 now = (timer_ticks() - vid_t0) * 1000 / TIMER_HZ;
        if (k == ' ') {
            if (vid_paused) { vid_t0 = timer_ticks() - (u32)vid_pause_at * TIMER_HZ / 1000; vid_paused = 0; }
            else { vid_pause_at = now; vid_paused = 1; }
            desk_redraw();
            return 1;
        }
        if (k == KEY_LEFT || k == KEY_RIGHT) {
            int at = vid_paused ? vid_pause_at : (int)now;
            at += k == KEY_RIGHT ? 5000 : -5000;
            if (at < 0) at = 0;
            if (vid_paused) vid_pause_at = at; else vid_t0 = timer_ticks() - (u32)at * TIMER_HZ / 1000;
            desk_redraw();
            return 1;
        }
    }
    if (crop) {                                     /* обрезка: двигаем рамку */
        int step = 4;
        if (k == KEY_LEFT && cx0 >= step) cx0 -= step;
        else if (k == KEY_RIGHT && cx0 + cw0 + step <= iw) cx0 += step;
        else if (k == KEY_UP && cy0 >= step) cy0 -= step;
        else if (k == KEY_DOWN && cy0 + ch0 + step <= ih) cy0 += step;
        else if (k == (KEY_LEFT | KEY_SHIFT) && cw0 > step * 2) cw0 -= step;
        else if (k == (KEY_RIGHT | KEY_SHIFT) && cx0 + cw0 + step <= iw) cw0 += step;
        else if (k == (KEY_UP | KEY_SHIFT) && ch0 > step * 2) ch0 -= step;
        else if (k == (KEY_DOWN | KEY_SHIFT) && cy0 + ch0 + step <= ih) ch0 += step;
        else if (k == '\n') {
            for (int y = 0; y < ch0; y++) memcpy(tmp + y * cw0, img + (cy0 + y) * iw + cx0, cw0 * 2);
            iw = cw0; ih = ch0;
            memcpy(img, tmp, iw * ih * 2);
            crop = 0; edited = 1;
        }
        else if (k == KEY_ESC) crop = 0;
        desk_redraw();
        return 1;
    }
    if (anim_n <= 1 && !vid_n) {
        int done = 1;
        if (k == 'r' || k == 'R') rotate(1);
        else if (k == 'l' || k == 'L') rotate(0);
        else if (k == 'h' || k == 'H') {
            for (int y = 0; y < ih; y++)
                for (int x = 0; x < iw / 2; x++) { u16 t = img[y * iw + x]; img[y * iw + x] = img[y * iw + iw - 1 - x]; img[y * iw + iw - 1 - x] = t; }
        }
        else if (k == 'b' || k == 'B') light(24);
        else if (k == 'd' || k == 'D') light(-24);
        else if (k == 'g' || k == 'G') light(0);
        else if ((k | 32) == 'k' || (k | 32) == 'n' || (k | 32) == 'p' || (k | 32) == 'o' || (k | 32) == 'e')   /* (3.6) контраст, негатив, сепия, мягче, резче — модуль ext2 */
            x2(30, k | 32, (char *)img, (const char *)(unsigned long)(iw | ih << 16));
        else if (k == 'c' || k == 'C') { crop = 1; cx0 = iw / 10; cy0 = ih / 10; cw0 = iw - 2 * cx0; ch0 = ih - 2 * cy0; desk_redraw(); return 1; }
        else if (k == 'u' || k == 'U') { memcpy(img, orig, ow_ * oh_ * 2); iw = ow_; ih = oh_; edited = 0; desk_redraw(); return 1; }
        else if (k == 's' || k == 'S') { save_png(); desk_redraw(); return 1; }
        else done = 0;
        if (done) { edited = 1; desk_redraw(); return 1; }
    }
    int fit = zoom ? zoom : 1;
    if (k == '+' || k == '=') { zoom = fit + 1 > 8 ? 8 : fit + 1; desk_redraw(); return 1; }
    if (k == '-') { zoom = fit > 1 ? fit - 1 : 1; desk_redraw(); return 1; }
    if (k == '0') { zoom = 0; desk_redraw(); return 1; }
    return 0;
}
