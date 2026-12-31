/* ============================================================
   rui.h — (4.3) окно для больших программ-редакторов (Магазин):
   кадр 640x480 (256 цветов), сглаженные шрифты Runix (DejaVu:
   обычный, жирный, моноширинный — /sys/font*.ttf, рисует ttf.c
   ядра), кнопки, поле ввода, выбор файла, мышь и клавиши.
   Подключают writer, imaged, musiced, cide (ports/...).
   Цвета: 0..215 — куб 6x6x6 (ui_rgb), 216..255 — 40 серых.
   ============================================================ */
#ifndef RUI_H
#define RUI_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <runix.h>
#include "rui_shim.h"
#include "rzip.h"                      /* (4.4) шрифты в /sys бывают сжатыми (RXZ1) */
#include "ttf_ui.inc"

static const char runix_window_app[] __attribute__((used)) = "@@RUNIX-WINDOW-APP@@";   /* Terminal на столе откроет окно */
#define UW 640
#define UH 480
static u8 ui_fb[UW * UH], ui_pal[768];
static int ui_cx0, ui_cy0, ui_cx1 = UW, ui_cy1 = UH;        /* где можно рисовать */
static struct ttf_face ui_font[3];
static struct ttf_cache ui_cache;
static int ui_fonts_ok;
static int ui_ru;
static const char *ui_tr(const char *u);
#define T(r, e) (ui_ru ? ui_tr(r) : (e))         /* надпись: русская (UTF-8 в исходнике -> коды Runix) или английская */

/* клавиши (как в ядре) */
#define K_UP 0x80
#define K_DOWN 0x81
#define K_LEFT 0x82
#define K_RIGHT 0x83
#define K_HOME 0x84
#define K_END 0x85
#define K_DEL 0x86
#define K_PGUP 0x87
#define K_PGDN 0x88
#define K_MENU 0x89
#define K_SHIFT 0x10
#define K_WHUP 0x9C
#define K_WHDN 0x9D
#define CTRL(c) ((c) & 31)

/* ---------- цвета ---------- */
static int ui_rgb(int r, int g, int b)
{
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx - mn < 12) { int v = (r + g + b) / 3; return 216 + (v * 39 + 127) / 255; }   /* почти серый — из 40 серых */
    return (r * 5 + 127) / 255 * 36 + (g * 5 + 127) / 255 * 6 + (b * 5 + 127) / 255;
}
static void ui_col(int c, int *r, int *g, int *b) { *r = ui_pal[c * 3]; *g = ui_pal[c * 3 + 1]; *b = ui_pal[c * 3 + 2]; }
static int ui_mix(int bg, int fg, int a)                     /* смесь двух цветов, a 0..255 — доля fg */
{
    int r1, g1, b1, r2, g2, b2;
    ui_col(bg, &r1, &g1, &b1); ui_col(fg, &r2, &g2, &b2);
    return ui_rgb(r1 + (r2 - r1) * a / 255, g1 + (g2 - g1) * a / 255, b1 + (b2 - b1) * a / 255);
}
/* частые цвета */
static int C_BG, C_PANEL, C_LINE, C_TEXT, C_DIM, C_WHITE, C_ACCENT, C_SEL, C_RED, C_GREEN, C_BLUE, C_HOVER;

/* ---------- рисование ---------- */
static void ui_clip(int x, int y, int w, int h) { ui_cx0 = x < 0 ? 0 : x; ui_cy0 = y < 0 ? 0 : y; ui_cx1 = x + w > UW ? UW : x + w; ui_cy1 = y + h > UH ? UH : y + h; }
static void ui_noclip(void) { ui_cx0 = ui_cy0 = 0; ui_cx1 = UW; ui_cy1 = UH; }
static inline void ui_px(int x, int y, int c) { if (x >= ui_cx0 && y >= ui_cy0 && x < ui_cx1 && y < ui_cy1) ui_fb[y * UW + x] = (u8)c; }
static void ui_fill(int x, int y, int w, int h, int c)
{
    int x0 = x < ui_cx0 ? ui_cx0 : x, y0 = y < ui_cy0 ? ui_cy0 : y, x1 = x + w > ui_cx1 ? ui_cx1 : x + w, y1 = y + h > ui_cy1 ? ui_cy1 : y + h;
    for (int j = y0; j < y1; j++) memset(ui_fb + j * UW + x0, c, x1 > x0 ? x1 - x0 : 0);
}
static void ui_rect(int x, int y, int w, int h, int c) { ui_fill(x, y, w, 1, c); ui_fill(x, y + h - 1, w, 1, c); ui_fill(x, y, 1, h, c); ui_fill(x + w - 1, y, 1, h, c); }
static void ui_line(int x0, int y0, int x1, int y1, int c)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        ui_px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
static void ui_round(int x, int y, int w, int h, int c)      /* прямоугольник со скруглёнными углами */
{
    ui_fill(x + 2, y, w - 4, h, c); ui_fill(x, y + 2, w, h - 4, c);
    ui_fill(x + 1, y + 1, 1, h - 2, c); ui_fill(x + w - 2, y + 1, 1, h - 2, c);
}

/* ---------- буквы ---------- */
#define F_REG 0
#define F_BOLD 1
#define F_MONO 2
static int ui_load_font(int i, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *m = malloc(n);
    if (!m || fread(m, 1, n, f) != (size_t)n) { fclose(f); return 0; }
    fclose(f);
    if (n >= 12 && !memcmp(m, "RXZ1", 4)) {                     /* (4.4) сжатый шрифт: распаковать */
        int raw = m[4] | m[5] << 8 | m[6] << 16;
        u8 *d = malloc(raw);
        if (!d || z_inflate(m + 10, n - 10, d, raw) != raw) { free(m); free(d); return 0; }
        free(m); m = d; n = raw;
    }
    return ttf_parse(&ui_font[i], m, n);
}
/* ширина буквы (в 1/64 точки) */
static int ui_adv64(int font, int px, int code) { return ttf_adv64(&ui_font[font], px, ttf_gid(&ui_font[font], code_to_cp(code))); }
static int ui_asc(int px) { return px * 15 / 16; }          /* от верха строки до линии букв */
/* нарисовать n букв (наши коды) с верхним левым углом строки x, y; italic — наклон. Ответ — x конца */
static int ui_text_ex(int x, int y, int font, int px, int c, const char *s, int n, int italic)
{
    if (n < 0) n = strlen(s);
    if (!ui_fonts_ok) { for (int i = 0; i < n; i++) x += px / 2; return x; }
    int x64 = x * 64, base = y + ui_asc(px);
    for (int i = 0; i < n; i++) {
        int ch = (u8)s[i];
        if (ch == '\t') { x64 += ui_adv64(font, px, ' ') * 4; continue; }
        const struct ttf_gent *g = ttf_glyph(&ui_cache, &ui_font[font], font, px, 256, code_to_cp(ch));
        if (g && g->w) {
            const u8 *bm = ui_cache.pool + g->off;
            int gx = (x64 + 32) / 64 + g->left;
            for (int j = 0; j < g->h; j++) {
                int yy = base + g->top + j;
                if (yy < ui_cy0 || yy >= ui_cy1) continue;
                int sh = italic ? (base - yy) / 4 : 0;
                for (int k = 0; k < g->w; k++) {
                    int a = bm[j * g->w + k];
                    if (!a) continue;
                    int xx = gx + k + sh;
                    if (xx < ui_cx0 || xx >= ui_cx1) continue;
                    u8 *p = &ui_fb[yy * UW + xx];
                    *p = a > 240 ? (u8)c : (u8)ui_mix(*p, c, a);
                }
            }
        }
        x64 += ui_adv64(font, px, ch);
    }
    return (x64 + 63) / 64;
}
static int ui_text(int x, int y, int font, int px, int c, const char *s) { return ui_text_ex(x, y, font, px, c, s, -1, 0); }
static int ui_text_w(int font, int px, const char *s, int n)
{
    if (n < 0) n = strlen(s);
    int w = 0;
    for (int i = 0; i < n; i++) w += (u8)s[i] == '\t' ? ui_adv64(font, px, ' ') * 4 : ui_adv64(font, px, (u8)s[i]);
    return (w + 63) / 64;
}
static void ui_text_c(int x, int y, int w, int font, int px, int c, const char *s) { ui_text(x + (w - ui_text_w(font, px, s, -1)) / 2, y, font, px, c, s); }
/* UTF-8 -> наши коды (и обратно) */
static int ui_from_utf8(const char *in, char *out, int max)
{
    int k = 0;
    for (const u8 *q = (const u8 *)in; *q && k < max - 1; q++) {
        unsigned cp = *q;
        if (cp >= 0xC0 && cp < 0xE0 && q[1]) { cp = ((cp & 0x1F) << 6) | (q[1] & 0x3F); q++; }
        else if (cp >= 0xE0 && cp < 0xF0 && q[1] && q[2]) { cp = ((cp & 0x0F) << 12) | ((q[1] & 0x3F) << 6) | (q[2] & 0x3F); q += 2; }
        else if (cp >= 0xF0) { q += 3; continue; }
        else if (cp >= 0x80) continue;
        if (cp == 0xA0) cp = ' ';
        if (cp == 0x2013 || cp == 0x2014) cp = '-';
        if (cp == 0x2018 || cp == 0x2019) cp = '\'';
        if (cp == 0x201C || cp == 0x201D || cp == 0xAB || cp == 0xBB) cp = '"';
        out[k++] = (char)(cp < 128 ? (int)cp : rx_charmap((int)(0x80000000u | cp)));
    }
    out[k] = 0;
    return k;
}
static int ui_to_utf8(const char *in, int n, char *out, int max)
{
    int k = 0;
    if (n < 0) n = strlen(in);
    for (int i = 0; i < n && k < max - 4; i++) {
        unsigned c = (u8)in[i];
        if (c >= 128) c = code_to_cp(c);
        if (c < 0x80) out[k++] = c;
        else if (c < 0x800) { out[k++] = 0xC0 | c >> 6; out[k++] = 0x80 | (c & 63); }
        else { out[k++] = 0xE0 | c >> 12; out[k++] = 0x80 | (c >> 6 & 63); out[k++] = 0x80 | (c & 63); }
    }
    out[k] = 0;
    return k;
}

/* русские надписи из исходника (UTF-8) — в коды букв Runix; один раз на каждую строку */
static const char *ui_tr(const char *u)
{
    static const char *src[400]; static char *dst[400]; static int n;
    int ascii = 1;
    for (const char *p = u; *p; p++) if ((u8)*p >= 0x80) { ascii = 0; break; }
    if (ascii) return u;
    for (int i = 0; i < n; i++) if (src[i] == u) return dst[i];
    int l = strlen(u);
    char *d = malloc(l + 1);
    if (!d) return u;
    ui_from_utf8(u, d, l + 1);
    if (n < 400) { src[n] = u; dst[n++] = d; }
    return d;
}
static int ui_yes(const char *a)                /* ответ "да": y, д (и Enter без ответа — нет) */
{
    int c = (u8)a[0];
    return c == 'y' || c == 'Y' || c == 'l' || c == 'L' || c == rx_charmap((int)(0x80000000u | 0x434)) || c == rx_charmap((int)(0x80000000u | 0x414));
}

/* ---------- события ---------- */
enum { EV_NONE, EV_KEY, EV_CLICK, EV_RCLICK };
struct ui_ev { int type, key, x, y; };
static int ui_mx, ui_my, ui_mb, ui_over;                   /* где мышь сейчас, кнопки, над окном */
static int ui_poll(struct ui_ev *e)
{
    int b = rx_mouse_at(&ui_mx, &ui_my);
    ui_mb = b < 0 ? 0 : b & 3; ui_over = b >= 0 && (b & 8);
    e->type = EV_NONE;
    int k = rx_getkey_nowait();
    if (k >= 0) { e->type = EV_KEY; e->key = k; return 1; }
    int c = rx_click(&e->x, &e->y);
    if (c) { e->type = c == 2 ? EV_RCLICK : EV_CLICK; return 1; }
    return 0;
}
static void ui_show(void) { rx_fb(ui_fb, UW, UH, ui_pal); }
static int ui_in(int x, int y, int w, int h, int px, int py) { return px >= x && py >= y && px < x + w && py < y + h; }

/* ---------- готовые части ---------- */
static void ui_button(int x, int y, int w, int h, const char *label, int on)
{
    int hov = ui_over && ui_in(x, y, w, h, ui_mx, ui_my);
    ui_round(x, y, w, h, on ? C_ACCENT : hov ? C_HOVER : C_PANEL);
    ui_rect(x + 1, y, w - 2, 1, on ? C_ACCENT : C_LINE);
    ui_text_c(x, y + (h - 15) / 2, w, F_REG, 13, on ? C_WHITE : C_TEXT, label);
}
static void ui_status(const char *s)                       /* полоса снизу */
{
    ui_fill(0, UH - 20, UW, 20, C_PANEL); ui_fill(0, UH - 21, UW, 1, C_LINE);
    ui_text(8, UH - 18, F_REG, 12, C_DIM, s);
}
/* модальное окошко: ввод строки. 1 — Enter, 0 — Esc */
static void (*ui_redraw_cb)(void);                         /* перерисовать программу под окошком */
static int ui_ask(const char *title, char *buf, int max)
{
    int len = strlen(buf);
    for (;;) {
        if (ui_redraw_cb) ui_redraw_cb();
        int w = 440, h = 110, x = (UW - w) / 2, y = 150;
        ui_fill(x + 4, y + 4, w, h, ui_rgb(60, 60, 60));
        ui_fill(x, y, w, h, C_WHITE); ui_rect(x, y, w, h, C_LINE);
        ui_text(x + 14, y + 12, F_BOLD, 15, C_TEXT, title);
        ui_fill(x + 14, y + 44, w - 28, 28, C_BG); ui_rect(x + 14, y + 44, w - 28, 28, C_ACCENT);
        int sw = ui_text_w(F_REG, 15, buf, len), off = sw > w - 50 ? sw - (w - 50) : 0;
        ui_clip(x + 16, y + 46, w - 32, 24);
        int ex = ui_text(x + 20 - off, y + 49, F_REG, 15, C_TEXT, buf);
        ui_fill(ex + 1, y + 49, 2, 18, C_ACCENT);
        ui_noclip();
        ui_text(x + 14, y + 82, F_REG, 12, C_DIM, T("Enter — готово, Esc — отмена", "Enter - OK, Esc - cancel"));
        ui_show();
        struct ui_ev e;
        while (!ui_poll(&e)) rx_sleep(15);
        if (e.type != EV_KEY) continue;
        if (e.key == '\n' || e.key == '\r') return 1;
        if (e.key == 27) return 0;
        if (e.key == '\b') { if (len) buf[--len] = 0; }
        else if ((e.key >= 32 && e.key < 127) || (e.key >= 0xA0 && e.key <= 0xFF)) { if (len < max - 1) { buf[len++] = e.key; buf[len] = 0; } }
    }
}
static void ui_msg(const char *title, const char *text)
{
    for (;;) {
        if (ui_redraw_cb) ui_redraw_cb();
        int w = 460, h = 120, x = (UW - w) / 2, y = 150;
        ui_fill(x + 4, y + 4, w, h, ui_rgb(60, 60, 60));
        ui_fill(x, y, w, h, C_WHITE); ui_rect(x, y, w, h, C_LINE);
        ui_text(x + 14, y + 12, F_BOLD, 15, C_TEXT, title);
        ui_text(x + 14, y + 44, F_REG, 13, C_TEXT, text);
        ui_button(x + w - 100, y + h - 38, 86, 26, "OK", 1);
        ui_show();
        struct ui_ev e;
        while (!ui_poll(&e)) rx_sleep(15);
        if (e.type == EV_KEY && (e.key == '\n' || e.key == 27 || e.key == ' ')) return;
        if (e.type == EV_CLICK && ui_in(x + w - 100, y + h - 38, 86, 26, e.x, e.y)) return;
    }
}
/* выбрать файл: папки и файлы с нужными концами (".docx|.txt"); save — можно набрать новое имя.
   path — на входе папка или файл, на выходе выбранный путь. 1 — выбран */
static int ui_has_ext(const char *n, const char *exts)
{
    int l = strlen(n);
    for (const char *p = exts; *p; ) {
        const char *e = p; while (*e && *e != '|') e++;
        int el = e - p;
        if (l >= el) { int ok = 1; for (int i = 0; i < el; i++) { int a = n[l - el + i], b = p[i]; if (a >= 'A' && a <= 'Z') a += 32; if (a != b) { ok = 0; break; } } if (ok) return 1; }
        p = *e ? e + 1 : e;
    }
    return 0;
}
static int ui_pick(const char *title, char *path, int max, const char *exts, int save)
{
    static char dir[256], name[128];
    static char items[400][64]; static u8 isdir[400];
    struct stat st;
    strncpy(dir, path, sizeof dir - 1); dir[sizeof dir - 1] = 0;
    name[0] = 0;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {             /* файл: папка + имя */
        char *sl = strrchr(dir, '/');
        if (sl) { strncpy(name, sl + 1, sizeof name - 1); *sl = 0; if (!dir[0]) strcpy(dir, "/"); }
        if (stat(dir, &st) != 0) strcpy(dir, "/");
    }
    int sel = 0, top = 0, reload = 1, n = 0, typed = 0, nav = 0;   /* nav — выбирали стрелками или мышью */      /* typed — имя набрали руками (Enter берёт его) */
    if (!save) name[0] = 0;
    for (;;) {
        if (reload) {
            n = 0; reload = 0; sel = 0; top = 0;
            if (strcmp(dir, "/")) { strcpy(items[n], ".."); isdir[n++] = 1; }
            DIR *d = opendir(dir);
            struct dirent *de;
            for (int pass = 0; pass < 2 && d; pass++) {
                rewinddir(d);
                while ((de = readdir(d)) && n < 400) {
                    if (de->d_name[0] == '.') continue;
                    int isd = de->d_type == 4;
                    if (pass == 0 && !isd) continue;
                    if (pass == 1 && (isd || !ui_has_ext(de->d_name, exts))) continue;
                    strncpy(items[n], de->d_name, 63); items[n][63] = 0; isdir[n++] = isd;
                }
            }
            if (d) closedir(d);
        }
        if (ui_redraw_cb) ui_redraw_cb();
        int w = 500, h = 380, x = (UW - w) / 2, y = 40, rows = 12;
        ui_fill(x + 4, y + 4, w, h, ui_rgb(60, 60, 60));
        ui_fill(x, y, w, h, C_WHITE); ui_rect(x, y, w, h, C_LINE);
        ui_text(x + 14, y + 10, F_BOLD, 15, C_TEXT, title);
        ui_text(x + 14, y + 32, F_REG, 12, C_DIM, dir);
        ui_fill(x + 14, y + 52, w - 28, rows * 20 + 4, C_BG);
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        for (int i = 0; i < rows && top + i < n; i++) {
            int k = top + i, yy = y + 54 + i * 20;
            if (k == sel) ui_fill(x + 15, yy, w - 30, 20, C_SEL);
            ui_text(x + 22, yy + 2, isdir[k] ? F_BOLD : F_REG, 13, C_TEXT, items[k]);
            if (isdir[k]) ui_text(x + w - 40, yy + 2, F_REG, 13, C_DIM, "/");
        }
        int fy = y + 64 + rows * 20;
        ui_text(x + 14, fy + 4, F_REG, 13, C_TEXT, T("Имя:", "Name:"));
        ui_fill(x + 60, fy, w - 74, 24, C_BG); ui_rect(x + 60, fy, w - 74, 24, save ? C_ACCENT : C_LINE);
        int ex = ui_text(x + 66, fy + 4, F_REG, 13, C_TEXT, name);
        if (save) ui_fill(ex + 1, fy + 4, 2, 16, C_ACCENT);
        ui_button(x + w - 200, y + h - 36, 90, 26, T("Отмена", "Cancel"), 0);
        ui_button(x + w - 100, y + h - 36, 86, 26, save ? T("Сохранить", "Save") : T("Открыть", "Open"), 1);
        ui_text(x + 14, y + h - 30, F_REG, 11, C_DIM, T("Стрелки, Enter; набрать имя", "Arrows, Enter; type a name"));
        ui_show();
        struct ui_ev e;
        while (!ui_poll(&e)) rx_sleep(15);
        int choose = -1, ok = 0;
        if (e.type == EV_CLICK) {
            if (ui_in(x + w - 200, y + h - 36, 90, 26, e.x, e.y)) return 0;
            if (ui_in(x + w - 100, y + h - 36, 86, 26, e.x, e.y)) ok = 1;
            int r = (e.y - y - 54) / 20;
            if (ui_in(x + 15, y + 54, w - 30, rows * 20, e.x, e.y) && top + r < n) {
                if (sel == top + r) choose = sel; else { sel = top + r; typed = 0; nav = 1; if (!isdir[sel]) strcpy(name, items[sel]); }
            }
        } else if (e.type == EV_KEY) {
            int k = e.key;
            if (k == 27) return 0;
            if (k == K_UP && sel > 0) sel--;
            else if (k == K_DOWN && sel < n - 1) sel++;
            else if (k == K_PGUP) sel = sel > rows ? sel - rows : 0;
            else if (k == K_PGDN) sel = sel + rows < n ? sel + rows : n - 1;
            else if (k == '\n') { if (n && nav && isdir[sel]) choose = sel; else if (name[0]) ok = 1; else if (n) choose = sel; }
            else if (k == '\b') { int l = strlen(name); if (l) name[l - 1] = 0; typed = 1; }
            else if ((k >= 32 && k < 127) || (k >= 0xA0 && k <= 0xFF)) {
                if (!typed) name[0] = 0;                          /* первая буква — вместо подсказанного имени */
                int l = strlen(name); if (l < 120) { name[l] = k; name[l + 1] = 0; } typed = 1;
            }
            if ((k == K_UP || k == K_DOWN || k == K_PGUP || k == K_PGDN) && n) { typed = 0; nav = 1; if (!isdir[sel]) strcpy(name, items[sel]); }
        }
        if (choose >= 0 && choose < n) {
            if (isdir[choose]) {
                if (!strcmp(items[choose], "..")) { char *sl = strrchr(dir, '/'); if (sl && sl != dir) *sl = 0; else strcpy(dir, "/"); }
                else { int l = strlen(dir); snprintf(dir + l, sizeof dir - l, "%s%s", strcmp(dir, "/") ? "/" : "", items[choose]); }
                reload = 1; nav = 0;
            } else { strcpy(name, items[choose]); ok = 1; }
        }
        if (ok && name[0]) {
            if (name[0] == '/') snprintf(path, max, "%s", name);    /* набрали полный путь */
            else snprintf(path, max, "%s/%s", strcmp(dir, "/") ? dir : "", name);
            return 1;
        }
    }
}

static void ui_init(void)
{
    ui_ru = rx_lang_ru();
    for (int i = 0; i < 216; i++) { ui_pal[i * 3] = i / 36 * 51; ui_pal[i * 3 + 1] = i / 6 % 6 * 51; ui_pal[i * 3 + 2] = i % 6 * 51; }
    for (int i = 0; i < 40; i++) { int v = i * 255 / 39; ui_pal[(216 + i) * 3] = ui_pal[(216 + i) * 3 + 1] = ui_pal[(216 + i) * 3 + 2] = v; }
    C_BG = ui_rgb(245, 245, 245); C_PANEL = ui_rgb(228, 228, 228); C_LINE = ui_rgb(190, 190, 190); C_TEXT = ui_rgb(25, 25, 25);
    C_DIM = ui_rgb(110, 110, 110); C_WHITE = ui_rgb(255, 255, 255); C_ACCENT = ui_rgb(0, 102, 204); C_SEL = ui_rgb(153, 204, 255);
    C_RED = ui_rgb(204, 0, 0); C_GREEN = ui_rgb(0, 153, 51); C_BLUE = ui_rgb(0, 51, 204); C_HOVER = ui_rgb(210, 210, 210);
    if (rx_fb(ui_fb, UW, UH, ui_pal) < 0) {                     /* кадр бывает только в окне рабочего стола */
        printf("%s\n", T("Эта программа работает в окне рабочего стола: desk, потом запустите её там.", "This program runs in a desktop window: type desk, then start it there."));
        exit(1);
    }
    int ok = ui_load_font(F_REG, "/sys/font.ttf");
    if (!ui_load_font(F_BOLD, "/sys/fontb.ttf")) ui_font[F_BOLD] = ui_font[F_REG];
    if (!ui_load_font(F_MONO, "/sys/fontm.ttf")) ui_font[F_MONO] = ui_font[F_REG];
#ifndef UI_CACHE
#define UI_CACHE 0x200000
#endif
    u8 *cm = malloc(UI_CACHE);
    if (ok && cm) { ttf_cache_init(&ui_cache, cm, UI_CACHE); ui_fonts_ok = 1; }
    memset(ui_fb, C_BG, sizeof ui_fb);
}
#endif
