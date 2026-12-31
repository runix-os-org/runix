/* ============================================================
   web.c — текстовый браузер (как Lynx): web АДРЕС

   1. Разбираем адрес: http://сайт:порт/путь
   2. Узнаём IP сайта (DNS) и скачиваем страницу (tcp.c, HTTP)
   3. Страница — это HTML: текст вперемешку с "тегами" <...>.
      Теги мы не показываем, а понимаем: <h1> — заголовок
      (жёлтым), <p> — новый абзац, <li> — пункт списка,
      <a href="..."> — ссылка (голубым и с номером [3]).
   4. Показываем текст страницами по 23 строки.

   http:// и https:// (шифрование TLS 1.3 — tls.c; сертификат
   сайта не проверяется, об этом пишем внизу экрана).
   И сайт на Mac: http://mac:8000/site/ (запусти repo.sh).
   ============================================================ */
#include "runix.h"

#define MAX_LINES 800
#define MAX_LINKS 300
#define COLS 80
#define ROWS 23                         /* строки 1..23; 0 и 24 — полоски */

static char *page = (char *)BIG(11);
static char lines[MAX_LINES][COLS];
static u8   attrs[MAX_LINES][COLS];
static u8   linkmap[MAX_LINES][COLS];   /* номер ссылки под каждой буквой (0 — нет): для щелчков мышью */
static int  wrap = COLS;                /* ширина строки: 80 в консоли, меньше — в окне */
static int  gui;                        /* страница рисуется для окна на столе */
static u8   cur_link;
static int  nlines, col;
static char links[MAX_LINKS][160];
static u8   link_img[MAX_LINKS];          /* эта ссылка — картинка (<img>) */
static int  nlinks;
static char title[64];
static void rich_render(const char *s, int len, int plain);   /* webdraw.inc: страница в окне — с оформлением */
static int rich_dirty = 1;
static int rich_h, gph = 300;
static int ghover;                              /* ссылка под мышью (0 — нет) */
static int wc_mode;                             /* кэш: 0 обычно, 1 и страницу из кэша ("назад"), 2 обновить (кэш не читать) */
static int wc_get(const char *u, u8 *dst, int max, char *final, int *flag);   /* webcache.inc */
static void wc_put(const char *u, const char *final, int flag, const u8 *data, int n);

/* ---------- картинки на странице (в окне) ----------
   Сначала страница показывается текстом, потом браузер скачивает
   до 6 картинок, уменьшает их и раскладывает страницу заново:
   под каждой картинкой оставлены пустые строки — там она и рисуется. */
#define WEB_IMG_FILE ((u8 *)BIG_END + CAGE_MEM)   /* 256 КБ за таблицей «клетки»: скачанный файл ((4.5) было прямо поверх неё: картинка с сайта стирала, кто заперт) */
#define WEB_PIX      ((u16 *)(himem_ok() ? 0x4400000 : 0x1F40000))    /* готовые точки: 8 МБ в верхней памяти (68..76 МБ) или 768 КБ после буферов экрана */
#define WEB_PIX_MAX  (himem_ok() ? 0x800000 / 2 : 0xC0000 / 2)
#define MAX_IMGS 24
static volatile int bg_state, bg_bytes;     /* фоновая загрузка (ниже, у gdownload) */
static volatile int bg_total; static u32 bg_t0;        /* (4.1) полоса загрузки: сколько всего, когда начали */
static void dl_bar(int x, int y, int w, const char *name, int got, int total, u32 t0);
static int dt_on, dt_h;                          /* (4.1) инструменты разработчика */
/* (4.1) память инструментов, вкладок и панели закладок: свободные 111.875..112 МБ (за TASK_PT, до BG_DL);
   есть, только когда памяти >= 128 МБ (wc_ram_ok) — модулю (ext.bin) самому места больше нет */
#define DT_MEM ((u8 *)0x6FE0000)
static void dt_draw(int x, int y, int w, int h);
static int wc_ram_ok(void);
static void gdownload(const char *u);
/* (4.3) реклама и слежка: картинки и скрипты с этих адресов не скачиваем (как uBlock).
   Свой список — /var/adblock.txt (тот же, что у сетевой службы adblock), строка — адрес */
static int ads_blocked;                             /* сколько на этой странице */
int web_ad_blocked(const char *u);                 /* adfilter.c (ядро) */
#define ad_blocked(u) (web_ad_blocked(u) ? (ads_blocked++, 1) : 0)
static int is_download(const char *u);
static char bg_name[32];
#define GIF_FR 24                          /* кадров анимированного GIF на странице */
static struct { char src[400]; int w, h, line, rows; u16 *pix; u8 nfr; u16 tot, dly[GIF_FR]; } imgs[MAX_IMGS];
/* точки картинки сейчас: у анимированного GIF — нужный по времени кадр */
static const u16 *img_pix(int k)
{
    if (imgs[k].nfr < 2 || !imgs[k].tot) return imgs[k].pix;
    u32 t = (timer_ticks() % (TIMER_HZ * 600)) * 100 / TIMER_HZ % imgs[k].tot;    /* сотые доли секунды */
    for (int f = 0; f < imgs[k].nfr; f++) { if (t < imgs[k].dly[f]) return imgs[k].pix + f * imgs[k].w * imgs[k].h; t -= imgs[k].dly[f]; }
    return imgs[k].pix;
}
/* кадры GIF: уменьшить до gf_w x gf_h и сложить подряд */
static u16 *gf_dst;
static int gf_room, gf_maxw, gf_maxh, gf_k, gf_n, gf_w, gf_h;
static int gif_cb(const u8 *rgb, int w, int h, int delay)
{
    if (!gf_n) {
        gf_w = w; gf_h = h;
        if (gf_w > gf_maxw) { gf_h = gf_h * gf_maxw / gf_w; gf_w = gf_maxw; }
        if (gf_h > gf_maxh) { gf_w = gf_w * gf_maxh / gf_h; gf_h = gf_maxh; }
        if (gf_w < 1) gf_w = 1;
        if (gf_h < 1) gf_h = 1;
    }
    if (gf_n >= GIF_FR || (gf_n + 1) * gf_w * gf_h > gf_room) return 0;
    u16 *d = gf_dst + gf_n * gf_w * gf_h;
    for (int y = 0; y < gf_h; y++) {
        int sy = y * h / gf_h;
        for (int x = 0; x < gf_w; x++) { const u8 *p = rgb + (sy * w + x * w / gf_w) * 3; d[y * gf_w + x] = rgb_dither(p[0], p[1], p[2], x, y); }
    }
    imgs[gf_k].dly[gf_n] = delay < 2 ? 10 : delay;                  /* 0 — браузеры показывают ~0.1 с */
    gf_n++;
    return 1;
}
/* Значок сайта .ico: внутри PNG или BMP. Берём самый большой до 64 точек.
   -> точки нашей палитры в dst (уменьшив до maxw x maxh). 1 — получилось */
static int ico_decode(const u8 *d, int n, u16 *dst, int maxw, int maxh, int *pw, int *ph)
{
    if (n < 22 || d[0] || d[1] || d[2] != 1 || d[3]) return 0;
    int cnt = d[4] | d[5] << 8, best = -1, bw = 0;
    for (int i = 0; i < cnt && 6 + i * 16 + 16 <= n; i++) {
        int w = d[6 + i * 16] ? d[6 + i * 16] : 256;
        if ((best < 0 || (w > bw && w <= 64) || (bw > 64 && w < bw))) { best = i; bw = w; }
    }
    if (best < 0) return 0;
    const u8 *e = d + 6 + best * 16;
    u32 size = e[8] | e[9] << 8 | e[10] << 16 | (u32)e[11] << 24, off = e[12] | e[13] << 8 | e[14] << 16 | (u32)e[15] << 24;
    if (off >= (u32)n || size > (u32)n - off) size = n - off;
    const u8 *p = d + off;
    const char *er;
    if (size > 8 && p[0] == 0x89 && p[1] == 'P') return picture_decode(p, size, dst, maxw, maxh, pw, ph, &er);
    if (size < 40) return 0;
    int w = p[4] | p[5] << 8, h = (p[8] | p[9] << 8) / 2, bpp = p[14] | p[15] << 8, hs = p[0] | p[1] << 8;
    if (w <= 0 || h <= 0 || w > 64 || h > 64) return 0;
    const u8 *pal = p + hs;
    int ncol = bpp <= 8 ? (p[32] | p[33] << 8 ? p[32] | p[33] << 8 : 1 << bpp) : 0;
    const u8 *px = pal + ncol * 4;
    int stride = (w * bpp + 31) / 32 * 4, mstride = (w + 31) / 32 * 4;
    const u8 *mask = px + stride * h;
    if (px + stride * h > p + size) return 0;
    if (bpp != 32 && bpp != 24 && bpp > 8) return 0;
    int mok = bpp != 32 && mask + mstride * h <= p + size;
    int ow = w, oh = h;
    if (ow > maxw) { oh = oh * maxw / ow; ow = maxw; }
    if (oh > maxh) { ow = ow * maxh / oh; oh = maxh; }
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) {                    /* (4.5) точку значка считаем сразу (без буфера 12 КБ — место модулю) */
            int sx = x * w / ow, sy = y * h / oh, r, g, b, a = 255;
            const u8 *row = px + (h - 1 - sy) * stride, *mrow = mask + (h - 1 - sy) * mstride;
            if (bpp == 32) { b = row[sx * 4]; g = row[sx * 4 + 1]; r = row[sx * 4 + 2]; a = row[sx * 4 + 3]; }
            else if (bpp == 24) { b = row[sx * 3]; g = row[sx * 3 + 1]; r = row[sx * 3 + 2]; }
            else {
                int idx = bpp == 8 ? row[sx] : bpp == 4 ? (row[sx / 2] >> (sx & 1 ? 0 : 4)) & 15 : (row[sx / 8] >> (7 - (sx & 7))) & 1;
                b = pal[idx * 4]; g = pal[idx * 4 + 1]; r = pal[idx * 4 + 2];
            }
            if (mok && (mrow[sx / 8] >> (7 - (sx & 7)) & 1)) a = 0;   /* прозрачное — на белом */
            dst[y * ow + x] = rgb_dither((r * a + 255 * (255 - a)) / 255, (g * a + 255 * (255 - a)) / 255, (b * a + 255 * (255 - a)) / 255, x, y);
        }
    *pw = ow; *ph = oh;
    return 1;
}
/* любая картинка (PNG, JPEG, GIF, WebP, SVG, BMP или .ico) */
static int web_picture(const u8 *d, int n, u16 *dst, int maxw, int maxh, int *pw, int *ph)
{
    const char *e;
    if (n > 4 && !d[0] && !d[1] && d[2] == 1 && !d[3]) return ico_decode(d, n, dst, maxw, maxh, pw, ph);
    return picture_decode(d, n, dst, maxw, maxh, pw, ph, &e);
}

int webw_animating(void)                    /* на странице есть анимированный GIF: столу надо перерисовывать окно */
{
    for (int k = 0; k < MAX_IMGS; k++) if (imgs[k].nfr > 1 && imgs[k].h > 0) return 1;
    return 0;
}
static int img_seen;                    /* сколько <img> уже встретили при разборе */

/* ---------- формы: поля ввода и кнопки отправки ----------
   Поле на странице — "[значение]", щелчок — набрать новое значение.
   Кнопка — "[ Текст ]", щелчок — отправить форму (GET или POST).
   Значения живут, пока не открыли другую страницу. */
#define MAX_FIELDS 40
#define MAX_FORMS 8
struct { int form, type; char name[32], value[64]; } fields[MAX_FIELDS];   /* type: 0 текст, 1 пароль, 2 скрытое, 3 кнопка; (3.6) не static — для JavaScript */
static struct { char action[160]; int post; } forms[MAX_FORMS];
int nfields;
static int field_seen, nforms, form_seen, cur_form = -1, in_button;
static u8 *dl_into;                     /* куда скачивать (0 — в page) */
#define DL_BIG ((u8 *)0xC00000)             /* большие загрузки: 12..28 МБ (та же память, что у backup) */
#define DL_MAX (0x1000000 - 0x2000)
static int glh = 9;
static int ghit_l = -1, ghit_c, ghit_n;   /* найденное на странице: строка, столбец, длина */                     /* высота строки в окне: 9 или 16 (крупный шрифт) */

#define WURL 2048                        /* (4.0) адрес: было 200 (у YouTube адреса скриптов длиннее 200); (4.4) 2048 — адреса видео YouTube ~1000–1300 */
static char url[WURL];                   /* текущий адрес */
static char host[64], path[WURL];
static int  port, secure;             /* secure — https:// */
static char history[8][200];
static int  nhist;

/* ---------------- вывод текста в строки ---------------- */
static u8 cur_attr = LIGHTGRAY;
static int keep_spaces;                 /* внутри <pre> пробелы важны */

static void new_line(void)
{
    if (nlines < MAX_LINES - 1) nlines++;
    memset(lines[nlines], ' ', COLS);
    memset(attrs[nlines], LIGHTGRAY, COLS);
    memset(linkmap[nlines], 0, COLS);
    col = 0;
}

static void emit(char c)
{
    if (c == '\n') { new_line(); return; }
    if (col >= wrap - 1) {              /* строка кончилась — переносим слово целиком */
        int sp = col - 1;
        while (sp > 0 && lines[nlines][sp] != ' ') sp--;
        if (c == ' ') { new_line(); return; }
        if (sp > 0 && col - sp < 30) {
            char w[COLS]; u8 a[COLS], lk[COLS];
            int n = col - sp - 1;
            memcpy(w, lines[nlines] + sp + 1, n);
            memcpy(a, attrs[nlines] + sp + 1, n);
            memcpy(lk, linkmap[nlines] + sp + 1, n);
            memset(lines[nlines] + sp, ' ', col - sp);
            memset(linkmap[nlines] + sp, 0, col - sp);
            new_line();
            memcpy(lines[nlines], w, n);
            memcpy(attrs[nlines], a, n);
            memcpy(linkmap[nlines], lk, n);
            col = n;
        } else new_line();
    }
    if (c == ' ' && col == 0 && !keep_spaces) return;   /* пробел в начале строки не нужен */
    lines[nlines][col] = c;
    attrs[nlines][col] = cur_attr;
    linkmap[nlines][col] = cur_link;
    col++;
}

static void emit_str(const char *s) { while (*s) emit(*s++); }

/* Закончить абзац: blank — ещё и пустая строка */
static void block(int blank)
{
    if (col > 0) new_line();
    if (blank && nlines > 0) {
        int empty = 1;
        for (int i = 0; i < COLS; i++) if (lines[nlines - 1][i] != ' ') empty = 0;
        if (!empty) new_line();
    }
}

/* ---------- цвета страницы (простой CSS) ----------
   color / background из style="...", <font color>, <body bgcolor>.
   Цвет приводим к ближайшему из 16 цветов Runix. Буква со "своим"
   цветом хранит в attrs бит 0x80 + номер цвета. */
static int starts_ci(const char *s, const char *w);
static void attr_value(const char *tag, int len, const char *name, char *out, int max);
static int page_bg = -1;                    /* фон страницы (-1 — белый) */
static u8 body_attr = LIGHTGRAY;            /* цвет текста страницы */
static u8 attr_stack[8];
static int attr_sp;
#define GAL_MAX 40                          /* все картинки страницы — для просмотра на весь экран */
static char gal_src[GAL_MAX][160];
static int gal_n;

static const u8 vga_rgb[16][3] = { {0,0,0},{0,0,170},{0,170,0},{0,170,170},{170,0,0},{170,0,170},{170,85,0},{170,170,170},
    {85,85,85},{85,85,255},{85,255,85},{85,255,255},{255,85,85},{255,85,255},{255,255,85},{255,255,255} };
static int hexd(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* "red", "#f00", "#ff0000", "rgb(255,0,0)" -> номер цвета 0..15 или -1 */
static int css_color(const char *s)
{
    while (*s == ' ' || *s == ':') s++;
    static const struct { const char *n; u8 r, g, b; } names[] = {
        {"black",0,0,0},{"white",255,255,255},{"red",255,0,0},{"green",0,128,0},{"blue",0,0,255},{"yellow",255,255,0},
        {"gray",128,128,128},{"grey",128,128,128},{"silver",192,192,192},{"navy",0,0,128},{"maroon",128,0,0},
        {"purple",128,0,128},{"teal",0,128,128},{"olive",128,128,0},{"lime",0,255,0},{"aqua",0,255,255},
        {"cyan",0,255,255},{"fuchsia",255,0,255},{"magenta",255,0,255},{"orange",255,165,0},{"brown",165,42,42},
        {"pink",255,192,203},{"darkblue",0,0,139},{"darkred",139,0,0},{"darkgreen",0,100,0},{"lightgray",211,211,211},
        {"lightblue",173,216,230},{"lightgreen",144,238,144},{"gold",255,215,0},{"violet",238,130,238},{0,0,0,0} };
    int r = -1, g = 0, b = 0;
    if (s[0] == '#') {
        int d[6], n = 0;
        while (n < 6 && hexd(s[1 + n]) >= 0) { d[n] = hexd(s[1 + n]); n++; }
        if (n == 3) { r = d[0] * 17; g = d[1] * 17; b = d[2] * 17; }
        else if (n == 6) { r = d[0] * 16 + d[1]; g = d[2] * 16 + d[3]; b = d[4] * 16 + d[5]; }
    } else if (starts_ci(s, "rgb(")) {
        const char *p = s + 4; int v[3] = { 0, 0, 0 };
        for (int k = 0; k < 3; k++) { while (*p == ' ') p++; while (*p >= '0' && *p <= '9') v[k] = v[k] * 10 + *p++ - '0'; while (*p == ' ' || *p == ',') p++; }
        r = v[0]; g = v[1]; b = v[2];
    } else
        for (int k = 0; names[k].n; k++) {
            int l = strlen(names[k].n);
            if (starts_ci(s, names[k].n) && !((s[l] | 32) >= 'a' && (s[l] | 32) <= 'z')) { r = names[k].r; g = names[k].g; b = names[k].b; break; }
        }
    if (r < 0) return -1;
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < 16; i++) {
        int dr = r - vga_rgb[i][0], dg = g - vga_rgb[i][1], db = b - vga_rgb[i][2], d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
/* цвет из style="color: ...; background: ..." (что = "color" или "background") */
static int style_color(const char *tag, int len, const char *what)
{
    char st[160];
    attr_value(tag, len, "style", st, sizeof(st));
    int wl = strlen(what);
    for (int i = 0; st[i]; i++) {
        if (!starts_ci(st + i, what) || (i && ((st[i - 1] | 32) >= 'a' && (st[i - 1] | 32) <= 'z') ) || st[i - (i ? 1 : 0)] == '-') continue;
        const char *p = st + i + wl;
        if (!strcmp(what, "background") && starts_ci(p, "-color")) p += 6;
        while (*p == ' ') p++;
        if (*p != ':') continue;
        return css_color(p + 1);
    }
    return -1;
}

static void reset_text(void)
{
    nlines = 0; col = 0; nlinks = 0; title[0] = 0; keep_spaces = 0;
    memset(link_img, 0, sizeof(link_img));
    memset(lines[0], ' ', COLS);
    memset(attrs[0], LIGHTGRAY, COLS);
    memset(linkmap[0], 0, COLS);
    cur_link = 0;
    cur_attr = LIGHTGRAY;
    page_bg = -1; attr_sp = 0; gal_n = 0; body_attr = LIGHTGRAY;
}

/* ---------------- HTML ---------------- */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int starts_ci(const char *s, const char *w)
{
    while (*w) if (lower(*s++) != *w++) return 0;
    return 1;
}

/* &amp; &lt; &#39; ... -> буква. *len — сколько символов съели */
static char entity(const char *s, int *len)
{
    static const struct { const char *n; char c; } t[] = {
        { "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' }, { "quot;", '"' }, { "apos;", '\'' },
        { "nbsp;", ' ' }, { "copy;", 'c' }, { "mdash;", '-' }, { "ndash;", '-' }, { "laquo;", '"' },
        { "raquo;", '"' }, { "hellip;", '.' }, { "rsquo;", '\'' }, { "lsquo;", '\'' },
        { "ldquo;", '"' }, { "rdquo;", '"' }, { "middot;", '*' }, { "bull;", '*' } };
    if (s[1] == '#') {
        int v = 0, i = 2, hex = lower(s[2]) == 'x';
        if (hex) i++;
        for (; s[i] && s[i] != ';' && i < 10; i++)
            v = hex ? v * 16 + (s[i] <= '9' ? s[i] - '0' : lower(s[i]) - 'a' + 10) : v * 10 + s[i] - '0';
        if (s[i] != ';') { *len = 1; return '&'; }
        *len = i + 1;
        if (v == 160) return ' ';
        if (v == 8211 || v == 8212) return '-';
        if (v == 8216 || v == 8217) return '\'';
        if (v == 8220 || v == 8221) return '"';
        return v >= 32 && v < 127 ? (char)v : '?';
    }
    for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (starts_ci(s + 1, t[i].n)) { *len = 1 + strlen(t[i].n); return t[i].c; }
    *len = 1;
    return '&';
}

/* Значение атрибута name="..." внутри тега */
static void attr_value(const char *tag, int len, const char *name, char *out, int max)
{
    out[0] = 0;
    int nl = strlen(name);
    for (int i = 0; i + nl < len; i++) {
        if (!starts_ci(tag + i, name) || tag[i + nl] != '=' || (i && tag[i - 1] > ' ')) continue;
        int j = i + nl + 1, n = 0;
        char q = (tag[j] == '"' || tag[j] == '\'') ? tag[j++] : ' ';
        while (j < len && tag[j] != q && tag[j] != '>' && n < max - 1) out[n++] = tag[j++];
        out[n] = 0;
        return;
    }
}

static void render_html(const char *s, int len)
{
    if (gui) { rich_render(s, len, 0); return; }
    int pre = 0, in_title = 0, in_link = 0, list_depth = 0, tn = 0, space = 0;
    for (int i = 0; i < len; ) {
        char c = s[i];
        if (c == '<') {
            if (starts_ci(s + i, "<!--")) {             /* комментарий */
                while (i < len && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++;
                i += 3;
                continue;
            }
            int start = i, end = i;
            while (end < len && s[end] != '>') end++;
            const char *t = s + start + 1;
            int close = *t == '/';
            if (close) t++;
            char name[12];
            int n = 0;
            while (n < 11 && ((t[n] >= 'a' && t[n] <= 'z') || (t[n] >= 'A' && t[n] <= 'Z') || (t[n] >= '0' && t[n] <= '9'))) { name[n] = lower(t[n]); n++; }
            name[n] = 0;
            i = end + 1;
            if (!close && (!strcmp(name, "script") || !strcmp(name, "style") || !strcmp(name, "select"))) {  /* пропустить всё до </script> (и списки выбора) */
                while (i < len && !(s[i] == '<' && s[i + 1] == '/' && starts_ci(s + i + 2, name))) i++;
                continue;
            }
            if (!strcmp(name, "title")) { in_title = !close; tn = 0; continue; }
            if (!close && (!strcmp(name, "body") || !strcmp(name, "html"))) {   /* фон страницы */
                char bg[24];
                attr_value(s + start, end - start, "bgcolor", bg, sizeof(bg));
                int c2 = bg[0] ? css_color(bg) : style_color(s + start, end - start, "background");
                if (c2 >= 0) page_bg = c2;
                int t2 = -1;
                attr_value(s + start, end - start, "text", bg, sizeof(bg));
                if (bg[0]) t2 = css_color(bg);
                if (t2 < 0) t2 = style_color(s + start, end - start, "color");
                if (t2 >= 0) cur_attr = body_attr = 0x80 | t2;
                continue;
            }
            if (!strcmp(name, "font") || !strcmp(name, "span")) {             /* цвет кусочка текста */
                if (close) { if (attr_sp) cur_attr = attr_stack[--attr_sp]; continue; }
                char fc[24];
                fc[0] = 0;
                if (name[0] == 'f') attr_value(s + start, end - start, "color", fc, sizeof(fc));
                int c2 = fc[0] ? css_color(fc) : style_color(s + start, end - start, "color");
                if (attr_sp < 8) attr_stack[attr_sp++] = cur_attr;
                if (c2 >= 0) cur_attr = 0x80 | c2;
                continue;
            }
            if (!close && (!strcmp(name, "p") || !strcmp(name, "div") || !strcmp(name, "h1") || !strcmp(name, "h2") || !strcmp(name, "td"))) {
                int c2 = style_color(s + start, end - start, "color");   /* <p style="color:red"> */
                if (c2 >= 0) { cur_attr = 0x80 | c2; }
            }
            if (close && (cur_attr & 0x80) && (!strcmp(name, "p") || !strcmp(name, "div") || !strcmp(name, "td"))) cur_attr = body_attr;
            if (gui && !strcmp(name, "form")) {         /* форма: куда и как отправлять */
                if (close) { cur_form = -1; continue; }
                if (form_seen < MAX_FORMS) {
                    int k = form_seen++;
                    if (k >= nforms) {
                        char m[8];
                        attr_value(s + start, end - start, "action", forms[k].action, sizeof(forms[k].action));
                        attr_value(s + start, end - start, "method", m, sizeof(m));
                        forms[k].post = (m[0] | 32) == 'p';
                        nforms = k + 1;
                    }
                    cur_form = k;
                }
                block(0);
                continue;
            }
            if (gui && cur_form >= 0 && (!strcmp(name, "input") || !strcmp(name, "textarea") || (!strcmp(name, "button") && !close))) {
                char ty[12], nm[32], val[64];
                attr_value(s + start, end - start, "type", ty, sizeof(ty));
                attr_value(s + start, end - start, "name", nm, sizeof(nm));
                attr_value(s + start, end - start, "value", val, sizeof(val));
                for (int q = 0; ty[q]; q++) ty[q] = lower(ty[q]);
                int type = !strcmp(ty, "hidden") ? 2 : !strcmp(ty, "password") ? 1 :
                           (!strcmp(ty, "submit") || !strcmp(name, "button")) ? 3 :
                           (!ty[0] || !strcmp(ty, "text") || !strcmp(ty, "search") || !strcmp(ty, "email") || !strcmp(ty, "url") || !strcmp(ty, "number") || !strcmp(name, "textarea")) ? 0 : -1;
                if (type < 0 || field_seen >= MAX_FIELDS || nlinks >= MAX_LINKS) continue;
                int k = field_seen++;
                if (k >= nfields) {                     /* новое поле: имя и начальное значение */
                    fields[k].form = cur_form; fields[k].type = type;
                    ksprintf(fields[k].name, "%s", nm);
                    ksprintf(fields[k].value, "%s", val);
                    if (type == 3 && !val[0]) ksprintf(fields[k].value, "Send");
                    nfields = k + 1;
                }
                if (type == 2) continue;                /* скрытое — не показываем */
                ksprintf(links[nlinks], "#field%d", k);
                link_img[nlinks] = type == 3 ? 3 : 2;
                u8 a = cur_attr;
                cur_attr = LIGHTCYAN;
                cur_link = ++nlinks;
                if (type == 3 && !strcmp(name, "button")) { emit_str("[ "); in_button = 1; cur_attr = a; continue; }   /* текст кнопки — внутри тега */
                emit('[');
                int vl = strlen(fields[k].value);
                if (type == 3) { emit(' '); emit_str(fields[k].value); emit(' '); }
                else for (int q = 0; q < 18; q++) emit(q < vl ? (type == 1 ? '*' : fields[k].value[q]) : '_');
                emit(']');
                cur_attr = a;
                cur_link = in_link;
                continue;
            }
            if (gui && !strcmp(name, "button") && close && in_button) { emit_str(" ]"); in_button = 0; cur_link = in_link; continue; }
            if (!strcmp(name, "br")) { emit('\n'); space = 0; continue; }
            if (!strcmp(name, "pre")) {
                pre = keep_spaces = !close;
                block(1);
                if (!close && s[i] == '\n') i++;          /* перевод строки сразу после <pre> */
                else if (!close && s[i] == '\r' && s[i + 1] == '\n') i += 2;
                continue;
            }
            if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
                if (close) {
                    if (name[1] == '1') emit_str(" ==");
                    cur_attr = LIGHTGRAY;
                    block(1);
                } else {
                    block(1);
                    cur_attr = name[1] == '1' ? YELLOW : WHITE;
                    if (name[1] == '1') emit_str("== ");
                }
                space = 0;
                continue;
            }
            if (!strcmp(name, "b") || !strcmp(name, "strong")) { cur_attr = close ? LIGHTGRAY : WHITE; continue; }   /* жирный */
            if (!strcmp(name, "p") || !strcmp(name, "blockquote") || !strcmp(name, "table") || !strcmp(name, "dl")) { block(1); space = 0; continue; }
            if (!strcmp(name, "div") || !strcmp(name, "tr") || !strcmp(name, "section") || !strcmp(name, "header") ||
                !strcmp(name, "footer") || !strcmp(name, "article") || !strcmp(name, "nav") || !strcmp(name, "dt") ||
                !strcmp(name, "dd") || !strcmp(name, "form") || !strcmp(name, "center") || !strcmp(name, "main")) { block(0); space = 0; continue; }
            if (!strcmp(name, "ul") || !strcmp(name, "ol")) {
                list_depth += close ? -1 : 1;
                if (list_depth < 0) list_depth = 0;
                block(list_depth == 0 || !close);
                continue;
            }
            if (!strcmp(name, "li") && !close) {
                block(0);
                for (int k = 0; k < list_depth; k++) emit_str("  ");
                u8 a = cur_attr; cur_attr = LIGHTGREEN; emit_str("* "); cur_attr = a;
                space = 0;
                continue;
            }
            if (!strcmp(name, "td") || !strcmp(name, "th")) { if (!close) emit_str("  "); continue; }
            if (!strcmp(name, "hr")) { block(0); for (int k = 0; k < 60 && k < wrap - 2; k++) emit('-'); block(0); continue; }
            if (!strcmp(name, "img") && !close) {       /* картинка: ссылка [picture], щелчок — открыть в Viewer */
                char alt[40], src[160];
                attr_value(s + start, end - start, "alt", alt, sizeof(alt));
                attr_value(s + start, end - start, "src", src, sizeof(src));
                if (gui && src[0] && memcmp(src, "data:", 5) && gal_n < GAL_MAX) memcpy(gal_src[gal_n++], src, sizeof(src));
                if (gui && src[0] && memcmp(src, "data:", 5) != 0 && img_seen < MAX_IMGS) {
                    int k = img_seen++;
                    if (!imgs[k].src[0]) memcpy(imgs[k].src, src, sizeof(src));
                    if (imgs[k].h > 0) {                    /* картинка уже скачана: место под неё */
                        block(0);
                        imgs[k].line = nlines;
                        imgs[k].rows = (imgs[k].h + 2 + glh - 1) / glh;
                        for (int q = 0; q < imgs[k].rows; q++) new_line();
                        continue;
                    }
                }
                int as_link = gui && src[0] && nlinks < MAX_LINKS && memcmp(src, "data:", 5) != 0;
                if (as_link) { memcpy(links[nlinks], src, sizeof(src)); link_img[nlinks] = 1; cur_link = ++nlinks; }
                u8 a = cur_attr;
                if (as_link) cur_attr = LIGHTCYAN;
                if (alt[0]) { emit_str("[picture: "); emit_str(alt); emit(']'); }
                else if (as_link) emit_str("[picture]");
                cur_attr = a;
                if (as_link) cur_link = in_link;            /* если картинка внутри ссылки — вернуть ту ссылку */
                continue;
            }
            if (!strcmp(name, "a")) {
                if (!close) {
                    char href[160];
                    attr_value(s + start, end - start, "href", href, sizeof(href));
                    if (href[0] && href[0] != '#' && nlinks < MAX_LINKS) {
                        memcpy(links[nlinks], href, sizeof(href));
                        in_link = ++nlinks;
                        cur_link = in_link;
                        cur_attr = LIGHTCYAN;
                    }
                } else if (in_link) {
                    if (!gui) {                         /* в консоли ссылки открывают по номеру */
                        char num[8];
                        ksprintf(num, "[%d]", in_link);
                        cur_attr = CYAN;
                        emit_str(num);
                    }
                    cur_attr = body_attr;
                    in_link = 0;
                    cur_link = 0;
                }
                continue;
            }
            continue;                                   /* остальные теги — просто не видны */
        }
        int el = 1;
        if (c == '&') c = entity(s + i, &el);
        i += el;
        if ((u8)c == 0xD0 || (u8)c == 0xD1) {            /* русская буква в UTF-8: два байта -> наш код */
            if (i < len && ((u8)s[i] & 0xC0) == 0x80) { c = (char)cyr_from_utf8((u8)c, (u8)s[i]); i++; }
            else c = '?';
            if (in_title) { if (tn < 40) { title[tn++] = c; title[tn] = 0; } continue; }
            if (space && col > 0) emit(' ');
            space = 0;
            if (pre) { emit(c); continue; }
            emit(c);
            continue;
        }
        if (in_title) {
            if ((u8)c >= 128) continue;                 /* значки не из ASCII в заголовке — пропустить */
            if (tn < 40 && (c != '\n' || tn)) { title[tn++] = c == '\n' ? ' ' : c; title[tn] = 0; }
            continue;
        }
        if ((u8)c >= 128) c = '?';                      /* прочие не-ASCII знаки — вопросительный */
        if (pre) { if (c == '\t') emit_str("    "); else if (c != '\r') emit(c); continue; }
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') { space = 1; continue; }
        if ((u8)c == '?' && (u8)s[i - 1] >= 128) {      /* один знак вместо 2-3 байт UTF-8 */
            while (i < len && ((u8)s[i] & 0xC0) == 0x80) i++;
        }
        if (space && col > 0) emit(' ');
        space = 0;
        emit(c);
    }
    block(0);
}

static void render_text(const char *s, int len)
{
    if (gui) { rich_render(s, len, 1); return; }
    for (int i = 0; i < len; i++) {
        char c = s[i];
        if (c == '\r') continue;
        if (c == '\t') { emit_str("    "); continue; }
        if ((u8)c == 0xD0 || (u8)c == 0xD1) {            /* русские буквы в текстовом файле (UTF-8) */
            if (i + 1 < len && ((u8)s[i + 1] & 0xC0) == 0x80) { emit((char)cyr_from_utf8((u8)c, (u8)s[i + 1])); i++; }
            else emit('?');
            continue;
        }
        emit((u8)c >= 128 ? '?' : c);
    }
    block(0);
}

/* Сообщение вместо страницы */
static void message(const char *head, const char *text)
{
    if (gui) {                                      /* в окне: красный заголовок и текст */
        static char html[700];
        int k;
        const char *parts[2] = { head, text };
        ksprintf(html, "<h2 style=\"color:#cc0000\">");
        k = strlen(html);
        for (int pi = 0; pi < 2; pi++) {
            for (const char *q = parts[pi]; *q && k < 600; q++) {
                if (*q == '<') { ksprintf(html + k, "&lt;"); k += 4; }
                else if (*q == '>') { ksprintf(html + k, "&gt;"); k += 4; }
                else if (*q == '&') { ksprintf(html + k, "&amp;"); k += 5; }
                else html[k++] = *q;
            }
            html[k] = 0;
            if (pi == 0) { ksprintf(html + k, "</h2><p>"); k = strlen(html); }
        }
        ksprintf(html + k, "</p>");
        k = strlen(html);
        reset_text();
        rich_dirty = 1;
        rich_render(html, k, 0);
        return;
    }
    reset_text();
    title[0] = 0;
    cur_attr = LIGHTRED; emit_str(head); block(1);
    cur_attr = LIGHTGRAY; emit_str(text); block(0);
}

/* ---------------- адреса ---------------- */
static int parse_url(const char *u)
{
    secure = 0;
    if (starts_ci(u, "https://")) { u += 8; secure = 1; }
    else if (starts_ci(u, "http://")) u += 7;
    int n = 0;
    while (*u && *u != '/' && *u != ':' && n < 63) host[n++] = *u++;
    host[n] = 0;
    port = secure ? 443 : 80;
    if (*u == ':') { u++; port = 0; while (*u >= '0' && *u <= '9') port = port * 10 + *u++ - '0'; }
    n = 0;
    if (*u != '/') path[n++] = '/';
    while (*u && n < WURL - 1) path[n++] = *u++;
    path[n] = 0;
    return host[0] ? 0 : -1;
}

static void url_join(const char *base, const char *h, char *out, int max);   /* webcss.inc */
/* Ссылка со страницы -> полный адрес */
/* (3.4) cap — размер out: длинная ссылка со страницы обрезается, а не портит память */
static void resolve_n(const char *href, char *out, unsigned long cap)
{
    if (cap == (unsigned long)-1) cap = 200;
    if (starts_ci(href, "http://") || starts_ci(href, "https://") || starts_ci(href, "file://")) { ksprintf_n(out, cap, "%s", href); return; }
    if (starts_ci(url, "file://")) { url_join(url, href, out, cap < 200 ? (int)cap : 200); return; }   /* страница с диска: рядом лежащий файл */
    const char *scheme = secure ? "https" : "http";
    if (href[0] == '/' && href[1] == '/') { ksprintf_n(out, cap, "%s:%s", scheme, href); return; }
    char base[200];
    if (port == (secure ? 443 : 80)) ksprintf(base, "%s://%s", scheme, host);
    else ksprintf(base, "%s://%s:%d", scheme, host, port);
    if (href[0] == '/') { ksprintf_n(out, cap, "%s%s", base, href); return; }
    char dir[160];                                      /* папка текущей страницы */
    int l = strlen(path);
    memcpy(dir, path, l + 1);
    while (l > 0 && dir[l - 1] != '/') l--;
    dir[l] = 0;
    while (href[0] == '.' && href[1] == '/') href += 2;
    while (href[0] == '.' && href[1] == '.' && href[2] == '/') {
        href += 3;
        if (l > 1) { l--; while (l > 0 && dir[l - 1] != '/') l--; dir[l] = 0; }
    }
    ksprintf_n(out, cap, "%s%s%s", base, dir, href);
}
#define resolve(href, out) resolve_n((href), (out), __builtin_object_size((out), 1))

static void start_page(void)
{
    static const char home[] =
        "<title>Runix Web - start page</title>"
        "<h1>Runix Web</h1>"
        "<p>A text web browser for Runix. It shows the text of web pages, "
        "without pictures. Links have numbers: type a number and press Enter to open it.</p>"
        "<h2>Try these sites</h2><ul>"
        "<li><a href=\"http://mac:8000/site/\">The Runix site on your Mac</a> (run ~/Runix/c/repo.sh on the Mac)"
        "<li><a href=\"https://www.google.com/\">Google</a> - search the internet"
        "<li><a href=\"http://info.cern.ch/\">info.cern.ch</a> - the very first website in the world (1991)"
        "<li><a href=\"http://example.com/\">example.com</a> - a tiny example page"
        "<li><a href=\"https://en.wikipedia.org/wiki/Operating_system\">Wikipedia: Operating system</a> (https)"
        "<li><a href=\"https://github.com/\">github.com</a> (https)"
        "</ul><h2>Keys</h2><ul>"
        "<li>Up, Down, PgUp, PgDn, Space - scroll"
        "<li>number + Enter - open a link"
        "<li>G - go to an address, B - back, R - reload, Esc - quit"
        "</ul><p>https:// works too: Runix encrypts with TLS 1.3 (X25519 + AES-128-GCM) "
        "and checks the site's certificate (RSA / ECDSA, trusted roots in /etc/ssl/roots.bin).</p>";
    static const char home_gui[] =
        "<title>Runix Web - start page</title>"
        "<h1>Runix Web</h1>"
        "<p>The web browser of Runix. It shows web pages with pictures (PNG, JPEG, GIF, WebP, SVG) and runs their JavaScript. "
        "Click a link with the mouse to open it.</p>"
        "<h2>Try these sites</h2><ul>"
        "<li><a href=\"https://www.google.com/\">Google</a> - search the internet"
        "<li><a href=\"http://info.cern.ch/\">info.cern.ch</a> - the very first website in the world (1991)"
        "<li><a href=\"https://en.wikipedia.org/wiki/Operating_system\">Wikipedia: Operating system</a>"
        "<li><a href=\"https://en.wikipedia.org/wiki/Linux\">Wikipedia: Linux</a>"
        "<li><a href=\"https://example.com/\">example.com</a> - a tiny example page"
        "<li><a href=\"https://www.youtube.com/\">YouTube</a> - fast view: search, topics, previews"
        "<li><a href=\"https://github.com/\">github.com</a>"
        "<li><a href=\"http://mac:8000/site/\">The Runix site on your Mac</a> (run ~/Runix/c/repo.sh on the Mac)"
        "</ul><h2>How to use</h2><ul>"
        "<li>Click the address field, type an address, press Enter (or the Go button)"
        "<li>Type words instead of an address - Runix Web searches the internet (DuckDuckGo)"
        "<li>&lt; back, &gt; forward, R reload, the house - this page, * bookmark"
        "<li>Z - bigger letters, I - pictures of the page full screen, Ctrl+T - new tab, Ctrl+F - find"
        "<li>Scroll: click the bar on the right, or press PgUp, PgDn, Space"
        "<li>V - reader mode (only the article), S - save the page with its pictures, D - downloads, F11 - full screen"
        "<li>Menus (the button with three lines), &lt;details&gt; and simple JavaScript buttons open with a click"
        "</ul><p>https:// pages are encrypted (TLS 1.3) and the site's certificate is checked: "
        "the status line says HTTPS: certificate verified.</p>";
    static const char home_ru[] =
        "<title>Runix Web - начало</title>"
        "<h1>Runix Web</h1>"
        "<p>Браузер Runix. Показывает страницы с картинками (PNG, JPEG, GIF, WebP, SVG) и запускает их JavaScript. "
        "Щёлкните ссылку мышью, чтобы её открыть.</p>"
        "<h2>Попробуйте сайты</h2><ul>"
        "<li><a href=\"https://www.google.com/\">Google</a> - поиск в интернете"
        "<li><a href=\"http://info.cern.ch/\">info.cern.ch</a> - самый первый сайт в мире (1991)"
        "<li><a href=\"https://ru.wikipedia.org/wiki/Операционная_система\">Википедия: Операционная система</a>"
        "<li><a href=\"https://en.wikipedia.org/wiki/Linux\">Wikipedia: Linux</a>"
        "<li><a href=\"https://example.com/\">example.com</a> - маленькая страница-пример"
        "<li><a href=\"https://www.youtube.com/\">YouTube</a> - быстрый вид: поиск, рубрики, превью"
        "<li><a href=\"https://github.com/\">github.com</a>"
        "</ul><h2>Как пользоваться</h2><ul>"
        "<li>Щёлкните поле адреса, наберите адрес, нажмите Enter (или кнопку Иди)"
        "<li>Наберите слова вместо адреса - Runix Web поищет их в интернете (DuckDuckGo)"
        "<li>&lt; - назад, &gt; - вперёд, R - обновить, домик - эта страница, * - в закладки"
        "<li>Z - крупные буквы, I - картинки страницы на весь экран"
        "<li>Ctrl+T - новая вкладка, Ctrl+W - закрыть, Tab - следующая"
        "<li>Ctrl+F - найти на странице, N - найти дальше"
        "<li>Листать: PgUp, PgDn, пробел, колесо мыши"
        "<li>V - режим чтения (только статья), S - сохранить страницу с картинками, D - загрузки, F11 - во весь экран"
        "<li>Меню (кнопка с тремя полосками), &lt;details&gt; и простые кнопки на JavaScript открываются щелчком"
        "</ul><p>Страницы https:// зашифрованы (TLS 1.3), а сертификат сайта проверяется: "
        "внизу написано HTTPS: certificate verified.</p>";
    reset_text();
    if (gui && lang_is_ru()) { render_html(home_ru, sizeof(home_ru) - 1); ksprintf(url, "about:start"); return; }
    if (gui) { render_html(home_gui, sizeof(home_gui) - 1); ksprintf(url, "about:start"); return; }
    render_html(home, sizeof(home) - 1);
    ksprintf(url, "about:start");
}

/* Скачать адрес u в page[]. Ответ — число байт; при ошибке < 0,
   а в dl_head / dl_text — что случилось. Адрес после
   перенаправлений остаётся в url. */
static const char *dl_head;
static char dl_text[160];
int page_n;                             /* (3.6) не static: страницу переписывает JavaScript (ext2) */

const char *web_fetch_error(void);
static int dl_fail(const char *head, const char *text)
{
    dl_head = head;
    ksprintf(dl_text, "%s", text);
    return -1;
}

static int download(const char *u, int flags, void (*progress)(const char *host))
{
    ksprintf(url, "%s", u);
    if (starts_ci(u, "file://")) {                  /* файл на диске Runix (сохранённая страница) */
        char fp[FS_PATH_MAX + 40];
        int l = 0;
        for (const char *q = u + 7; *q && *q != '?' && *q != '#' && l < (int)sizeof(fp) - 1; q++) {
            if (q[0] == '%' && q[1] == '2' && q[2] == '0') { fp[l++] = ' '; q += 2; } else fp[l++] = *q;
        }
        fp[l] = 0;
        host[0] = 0; secure = 0; port = 0;
        ksprintf(path, "%s", fp);
        int bigdl = dl_into == DL_BIG;
        int n = fs_read_file(fp, dl_into ? dl_into : (u8 *)page, bigdl ? DL_MAX : FILE_MAX);
        if (n < 0) return dl_fail("File not found.", fp);
        return n;
    }
    if (parse_url(u) < 0) return dl_fail("Bad address.", "Example: http://example.com");
    if (!net_up() && !net_init()) return dl_fail("No network.", "Runix could not get an address (DHCP). Check the network cable in VirtualBox.");
    for (int hop = 0; hop < 5; hop++) {             /* до 5 перенаправлений */
        u32 ip;
        char t[160];
        if (strcmp(host, "mac") == 0 || strcmp(host, "localhost") == 0) ip = str_to_ip("10.0.2.2");
        else if (host[0] >= '0' && host[0] <= '9') ip = str_to_ip(host);
        else ip = dns_lookup(host);
        if (!ip) { ksprintf(t, "Can not find the site %s (DNS gave no answer).", host); return dl_fail("Site not found.", t); }
        if (progress) progress(host);
        int bigdl = dl_into == DL_BIG;
        int n = http_fetch(ip, port, host, path, dl_into ? dl_into : (u8 *)page, bigdl ? DL_MAX : FILE_MAX,
                           flags | (secure ? HTTP_TLS : 0) | (bigdl ? HTTP_BIG : 0));
        if ((n == -301 || n == -302 || n == -303 || n == -307 || n == -308) && http_location[0]) {
            char next[200];
            resolve(http_location, next);
            ksprintf(url, "%s", next);
            if (parse_url(next) < 0) break;
            continue;
        }
        if (n == -2) { ksprintf(t, "Secure connection (TLS) failed: %s.", tls_error()); return dl_fail("HTTPS error.", t); }
        if (n == -1) return dl_fail("No connection.", "The site did not answer. For the Mac site run ~/Runix/c/repo.sh on the Mac.");
        if (n == -413) return dl_fail("Too big.", dl_into == DL_BIG ? "The file is bigger than 16 MB." : "The page is bigger than 256 KB - download it as a file (get).");
        if (n < 0) { ksprintf(t, "The server answered with error %d%s.", -n, n == -404 ? " (no such page)" : ""); return dl_fail("Error.", t); }
        return n;
    }
    return dl_fail("Too many redirects.", "The site sends Runix from one address to another.");
}

static char gstatus[80];

static void loading_bar(const char *h)
{
    char wait[80];
    ksprintf(wait, " Loading %s ...", h);
    if (gui) {                                  /* в окне: строка состояния, и сразу показать */
        ksprintf(gstatus, "Loading %s ...", h);
        desk_redraw();
        desk_flush();
        return;
    }
    for (int x = 0; x < 80; x++) screen_put(x, 24, x < (int)strlen(wait) ? wait[x] : ' ', BLACK | (LIGHTGRAY << 4));
}

/* Превратить скачанную страницу (page) в строки текста */
static void downloads_page(void);
static int greader, rdr_n;                       /* режим чтения (V): страница-статья в rd_buf */
static char *rd_buf;
static void about_render(void);
/* (4.1) Пароли сайтов: ~/.passwords, строка "сайт<TAB>имя<TAB>пароль" (пароль — шестнадцатеричными
   цифрами, чуть спутан: это не замок! Настоящая защита — homelock: файл в домашней папке шифруется) */
static int pw_done;                                 /* на этой странице уже подставили */
static void pw_file(char *p) { const char *u = user_name(); if (u[0]) ksprintf(p, "/home/%s/.passwords", u); else ksprintf(p, "/.passwords"); }
static int pw_find(const char *h, char *user, char *pass)
{
    char *b = (char *)0x1B60000;                    /* 4 КБ временной памяти (модулю тесно) */
    char p[FS_PATH_MAX];
    pw_file(p);
    int n = fs_read_file(p, b, 4095);
    if (n <= 0) return 0;
    b[n] = 0;
    int hl = strlen(h);
    for (char *l = b; *l; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char *t1 = l; while (t1 < e && *t1 != '\t') t1++;
        char *t2 = t1 + 1; while (t2 < e && *t2 != '\t') t2++;
        if (t2 < e && t1 - l == hl && !memcmp(l, h, hl) && t2 - t1 - 1 < 63) {
            memcpy(user, t1 + 1, t2 - t1 - 1); user[t2 - t1 - 1] = 0;
            int k = 0;
            for (char *q = t2 + 1; q + 1 < e && k < 63; q += 2) { pass[k] = (char)(((hexd(q[0]) << 4) | hexd(q[1])) ^ (0x5A + k * 7)); k++; }
            pass[k] = 0;
            return 1;
        }
        l = *e ? e + 1 : e;
    }
    return 0;
}
static void pw_store(const char *h, const char *user, const char *pass)
{
    char *b = (char *)0x1B60000, *o = (char *)0x1B62000;   /* временная память (модулю тесно) */
    char p[FS_PATH_MAX];
    pw_file(p);
    int n = fs_read_file(p, b, 4095), on = 0, hl = strlen(h);
    if (n < 0) n = 0;
    b[n] = 0;
    for (char *l = b; *l; ) {                       /* прежняя строка этого сайта — убрать */
        char *e = l; while (*e && *e != '\n') e++;
        if (!(e - l > hl && l[hl] == '\t' && !memcmp(l, h, hl)) && e > l) { memcpy(o + on, l, e - l); on += e - l; o[on++] = '\n'; }
        l = *e ? e + 1 : e;
    }
    if (on > 4000) on = 0;
    ksprintf(o + on, "%s\t%s\t", h, user);
    on += strlen(o + on);
    for (int k = 0; pass[k] && k < 63; k++) { ksprintf(o + on, "%02x", (u8)(pass[k] ^ (0x5A + k * 7))); on += 2; }
    o[on++] = '\n';
    fs_write_file(p, o, on);
}
/* поле пароля в форме: индекс пароля и имени (поле перед ним) */
static int pw_fields(int form, int *ui)
{
    *ui = -1;
    for (int i = 0; i < nfields; i++) {
        if (form >= 0 && fields[i].form != form) continue;
        if (fields[i].type == 0) *ui = i;
        if (fields[i].type == 1) return i;
    }
    return -1;
}
static void pw_js_sync(int k);                     /* ниже, после webjs.inc: поле -> JavaScript */
static int pw_autofill(void)
{
    if (pw_done || !nfields || !host[0]) return 0;
    int ui, pi = pw_fields(-1, &ui);
    if (pi < 0) return 0;
    pw_done = 1;
    char u[64], pw[64];
    if (!pw_find(host, u, pw) || fields[pi].value[0]) return 0;
    if (ui >= 0 && fields[ui].form == fields[pi].form) { ksprintf(fields[ui].value, "%s", u); pw_js_sync(ui); }
    ksprintf(fields[pi].value, "%s", pw);
    pw_js_sync(pi);
    memset(pw, 0, sizeof pw);
    notify("Saved password filled in");
    return 1;
}
static void render_page(void)
{
    if (gui && !page_n && !memcmp(url, "about:", 6)) { about_render(); return; }   /* свои страницы: нарисовать заново (с картинками) */
    if (gui && greader && rdr_n) {
        reset_text();
        img_seen = 0;
        field_seen = form_seen = 0; cur_form = -1; in_button = 0;
        rich_render(rd_buf, rdr_n, 0);
        return;
    }
    int n = page_n;
    reset_text();
    img_seen = 0;
    field_seen = form_seen = 0; cur_form = -1; in_button = 0;
    int html = 0;
    for (int i = 0; i < n && i < 2000; i++) if (page[i] == '<' && (lower(page[i + 1]) >= 'a' && lower(page[i + 1]) <= 'z')) { html = 1; break; }
    if (html) render_html(page, n); else render_text(page, n);
    if (gui && !pw_done && nfields && pw_autofill()) { { reset_text(); img_seen = 0; field_seen = form_seen = 0; cur_form = -1; in_button = 0; render_html(page, n); } }
    if (n == FILE_MAX) { block(1); cur_attr = DARKGRAY; emit_str("(the page is longer - Runix shows the first 256 KB)"); block(0); }
}

/* Скачать и показать адрес u */
/* ---------------- закладки, история, загрузки ---------------- */
#define HIST_MAX 30
static char visited[HIST_MAX][200];             /* последние открытые адреса (новые — в конце) */
static int nvisited;

static void hist_file_save(const char *u);     /* websug.inc */
static void remember_visit(const char *u)
{
    if (!memcmp(u, "about:", 6)) return;
    if (gui && !(nvisited && strcmp(visited[nvisited - 1], u) == 0)) hist_file_save(u);   /* в history.txt — для подсказок */
    if (nvisited && strcmp(visited[nvisited - 1], u) == 0) return;
    if (nvisited == HIST_MAX) { memmove(visited[0], visited[1], sizeof(visited[0]) * (HIST_MAX - 1)); nvisited--; }
    ksprintf(visited[nvisited++], "%s", u);
}

/* Где лежат закладки и загрузки: в домашней папке пользователя (или в корне) */
static void user_dir(char *out, const char *sub)
{
    const char *n = user_name();
    if (n[0]) ksprintf(out, "/home/%s/%s", n, sub); else ksprintf(out, "/%s", sub);
}

/* наши коды букв (cp) -> UTF-8: так названия с русскими буквами правильно лягут в файл */
static void codes_to_utf8(const char *in, char *out, int max)
{
    int n = 0;
    for (const u8 *q = (const u8 *)in; *q && n < max - 4; q++) {
        int cp = *q < 128 && *q >= 32 ? *q : code_to_cp(*q);
        if (cp == '|' || cp == '\n' || cp == '\r' || cp == '<' || cp == '>') cp = ' ';
        if (cp < 0x80) out[n++] = cp;
        else if (cp < 0x800) { out[n++] = 0xC0 | cp >> 6; out[n++] = 0x80 | (cp & 63); }
        else { out[n++] = 0xE0 | cp >> 12; out[n++] = 0x80 | (cp >> 6 & 63); out[n++] = 0x80 | (cp & 63); }
    }
    out[n] = 0;
}

/* закладка: строка "адрес|название|папка" в bookmarks.txt */
static int bb_loaded;                                  /* (4.1) панель закладок: 0 — перечитать */
#define BM_MAX 8192
static char bm_text[BM_MAX];                           /* bookmarks.txt: один буфер на всё */
static int bookmark_add(const char *u, const char *t, const char *folder)
{
    char *text = bm_text;
    char f[FS_PATH_MAX], tu[160], fu[100];
    user_dir(f, "bookmarks.txt");
    int n = fs_read_file(f, text, BM_MAX - 500);
    if (n < 0) n = 0;
    codes_to_utf8(t[0] ? t : u, tu, sizeof(tu));
    codes_to_utf8(folder, fu, sizeof(fu));
    if (fu[0]) ksprintf(text + n, "%s|%s|%s\n", u, tu, fu); else ksprintf(text + n, "%s|%s\n", u, tu);
    return fs_write_file(f, text, n + strlen(text + n));
}
int web_bookmark_add(const char *u, const char *t) { return bookmark_add(u, t, ""); }

static void bookmark_del(int line)                     /* убрать строку номер line */
{
    char *text = bm_text;
    char f[FS_PATH_MAX];
    user_dir(f, "bookmarks.txt");
    int n = fs_read_file(f, text, BM_MAX - 1);
    if (n <= 0) return;
    int a = 0, ln = 0;
    while (a < n && ln < line) { if (text[a] == '\n') ln++; a++; }
    if (a >= n) return;
    int b = a;
    while (b < n && text[b] != '\n') b++;
    if (b < n) b++;
    memmove(text + a, text + b, n - b);
    fs_write_file(f, text, n - (b - a));
}

/* Страница из списка: закладки (по папкам, со значками сайтов) или история */
static void list_page(int bookmarks)
{
    static char html_small[3072];                       /* (4.1) памяти мало — короткий список */
    char *html = wc_ram_ok() ? (char *)0x6FA8000 : html_small;   /* 24 КБ в свободной памяти (111.66 МБ): модулю не хватало места */
    unsigned long html_cap = wc_ram_ok() ? 24576 : sizeof(html_small);
    char *text = bm_text;
    int k;
    ksprintf(html, "<title>%s</title><h1>%s</h1>", bookmarks ? "Bookmarks" : "History",
                  bookmarks ? "Bookmarks" : "History (newest first)");
    k = strlen(html);
    int count = 0;
    if (bookmarks) {
        char f[FS_PATH_MAX];
        user_dir(f, "bookmarks.txt");
        int n = fs_read_file(f, text, BM_MAX - 1);
        if (n < 0) n = 0;
        text[n] = 0;
        static char *bu[100], *bt[100], *bf[100];
        static int bl[100];
        int nb = 0, line = 0;
        for (char *l = text; *l && nb < 100; line++) {         /* разрезать на "адрес", "название", "папка" */
            char *e = l;
            while (*e && *e != '\n') e++;
            int last = !*e;
            *e = 0;
            char *b1 = l;
            while (*b1 && *b1 != '|') b1++;
            if (*b1) {
                *b1 = 0;
                char *b2 = b1 + 1;
                while (*b2 && *b2 != '|') b2++;
                if (*b2) *b2++ = 0;
                bu[nb] = l; bt[nb] = b1 + 1; bf[nb] = b2; bl[nb] = line; nb++;
            }
            if (last) break;
            l = e + 1;
        }
        const char *folders[16];
        int nf = 0;
        folders[nf++] = "";
        for (int i = 0; i < nb; i++) {
            int seen = 0;
            for (int j = 0; j < nf; j++) if (!strcmp(folders[j], bf[i])) seen = 1;
            if (!seen && nf < 16) folders[nf++] = bf[i];   /* (строки — внутри bm_text) */
        }
        for (int j = 0; j < nf && k < (int)html_cap - 1600; j++) {
            int any = 0;
            for (int i = 0; i < nb; i++) if (!strcmp(bf[i], folders[j]) || (j == nf - 1 && nf == 16 && 0)) any = 1;
            if (!any) continue;
            if (folders[j][0]) { ksprintf(html + k, "<h2>%s</h2>", folders[j]); k = strlen(html); }
            ksprintf(html + k, "<ul style=\"list-style:none;padding-left:16px\">");
            k = strlen(html);
            for (int i = 0; i < nb && k < (int)html_cap - 1600; i++) {
                if (strcmp(bf[i], folders[j])) continue;
                char site[120];
                int sl = 0, slashes = 0;
                for (const char *q = bu[i]; *q && sl < 100; q++) { if (*q == '/' && ++slashes == 3) break; site[sl++] = *q; }
                site[sl] = 0;
                if (starts_ci(site, "http")) ksprintf(html + k, "<li><img src=\"%s/favicon.ico\" width=\"16\" height=\"16\"> ", site);
                else ksprintf(html + k, "<li>");
                k = strlen(html);
                ksprintf(html + k, "<a href=\"%s\">%s</a> <a href=\"about:bmdel?%d\" style=\"color:#b00000;text-decoration:none\">[x]</a>", bu[i], bt[i], bl[i]);
                k = strlen(html);
                count++;
            }
            ksprintf(html + k, "</ul>");
            k = strlen(html);
        }
        if (!count) { ksprintf(html + k, "<p>No bookmarks yet. Open a page and press the * button."); k = strlen(html); }
        else { ksprintf(html + k, "<p style=\"color:#808080\">[x] - delete the bookmark. The * button asks for a folder.</p>"); k = strlen(html); }
    } else {
        ksprintf(html + k, "<ul>");
        k = strlen(html);
        for (int i = nvisited - 1; i >= 0 && k < (html_cap > 8200 ? 7600 : (int)html_cap - 600); i--) { ksprintf(html + k, "<li><a href=\"%s\">%s</a>", visited[i], visited[i]); k = strlen(html); count++; }
        if (!count) { ksprintf(html + k, "<li>Nothing yet."); k = strlen(html); }
        ksprintf(html + k, "</ul>");
        k = strlen(html);
    }
    reset_text();
    render_html(html, k);
}

static void start_page(void);
static void about_render(void)
{
    if (!strcmp(url, "about:bookmarks")) list_page(1);
    else if (!strcmp(url, "about:history")) list_page(0);
    else if (!strcmp(url, "about:downloads")) downloads_page();
    else if (!strcmp(url, "about:start")) start_page();
}

static int is_video_url(const char *u)              /* .mp4 / .m4v / .mov (до "?" и "#") */
{
    int l = 0;
    while (u[l] && u[l] != '?' && u[l] != '#') l++;
    if (l < 5) return 0;
    const char *e = u + l - 4;
    return (e[0] == '.' && (lower(e[1]) == 'm' && ((lower(e[2]) == 'p' && e[3] == '4') || (lower(e[2]) == '4' && lower(e[3]) == 'v') || (lower(e[2]) == 'o' && lower(e[3]) == 'v'))));
}
static int is_download(const char *u)
{
    static const char *ext[] = { ".zip", ".pak", ".bmp", ".pic", ".png", ".jpg", ".jpeg", ".gif", ".webp", ".mus", ".bas",
                                 ".bin", ".pdf", ".gz", ".tar", ".exe", ".iso", ".img", ".mp3", ".flac", ".dat", ".7z", ".rar", ".dmg", ".deb",
                                 ".rpm", ".msi", ".apk", ".avi", ".wav", ".ogg", ".mp4", ".webm", ".xz", ".bz2", 0 };
    int l = strlen(u);
    for (int i = 0; ext[i]; i++) {
        int e = strlen(ext[i]);
        if (l > e) {
            int k = 0;
            while (k < e && lower(u[l - e + k]) == ext[i][k]) k++;
            if (k == e) return 1;
        }
    }
    return 0;
}

static void open_url(const char *u)
{
    rich_dirty = 1;                                 /* новая страница: разобрать заново */
    page_n = 0;
    memset(imgs, 0, sizeof(imgs));
    nfields = nforms = 0;                           /* другая страница — другие формы */
    pw_done = 0;
    ghit_l = -1;
    greader = 0;
    if (strcmp(u, "about:downloads") == 0) { ksprintf(url, "%s", u); downloads_page(); return; }
    if (strcmp(u, "about:start") == 0) { ksprintf(url, "%s", u); start_page(); return; }
    if (strcmp(u, "about:bookmarks") == 0) { ksprintf(url, "%s", u); list_page(1); return; }
    if (starts_ci(u, "about:bmdel?")) {                 /* [x] у закладки */
        int line = 0;
        for (const char *q = u + 12; *q >= '0' && *q <= '9'; q++) line = line * 10 + *q - '0';
        bookmark_del(line);
        bb_loaded = 0;
        ksprintf(url, "about:bookmarks");
        list_page(1);
        return;
    }
    if (strcmp(u, "about:history") == 0) { ksprintf(url, "%s", u); list_page(0); return; }
    int n = -1;
    if (gui && wc_mode == 1 && !http_post) {         /* "назад"/"вперёд": страница из кэша, без сети */
        char fin[200];
        int fl = 0;
        n = wc_get(u, (u8 *)page, FILE_MAX, fin, &fl);
        if (n > 0) { ksprintf(url, "%s", fin); parse_url(fin); tls_cert_ok = fl; }
    }
    int from_net = n <= 0;
    /* (4.0) страница больше 256 КБ (YouTube — почти 1 МБ): целиком в большой буфер, скрипты — по ней,
       а в окно — их итог (он меньше) */
    int big = from_net && gui && !http_post && himem_ok();
    if (from_net && big) {
        extern int js2_preload(void);
        js2_preload();
        dl_into = DL_BIG; n = download(u, 0, loading_bar); dl_into = 0;
        if (n >= 0 && n < FILE_MAX) { memcpy(page, DL_BIG, n); big = 0; }
    } else if (from_net) n = download(u, HTTP_TRUNC, loading_bar);
    if (from_net && n > 0 && gui && !http_post && !big) wc_put(u, url, tls_cert_ok, (const u8 *)page, n);
    http_post = 0;                                  /* POST — только для самой страницы, не для картинок */
    if (n < 0) { message(dl_head, dl_text); return; }
    if (big) {
        DL_BIG[n] = 0;
        int r = js2(1, n, (char *)DL_BIG, url);
        if (r > FILE_MAX - 1) r = FILE_MAX - 1;
        memcpy(page, DL_BIG, r); page[r] = 0; page_n = r;
        js2(7, 0, page, 0);                         /* скрипты дальше (таймеры, щелчки) пишут страницу сюда */
        remember_visit(url);
        render_page();
        return;
    }
    page[n] = 0;
    page_n = js2(1, n, page, url);                  /* (3.6) скрипты страницы (модуль ext2): HTML после них */
    remember_visit(url);
    render_page();
}

/* Имя файла из адреса: ".../docs/a.txt" -> "a.txt", иначе index.html */
static void name_from_path(char *out)
{
    const char *b = path;
    for (const char *q = path; *q && *q != '?'; q++) if (*q == '/') b = q + 1;
    int n = 0;
    while (b[n] && b[n] != '?' && b[n] != '#' && n < 23) { out[n] = b[n]; n++; }
    out[n] = 0;
    if (!n) ksprintf(out, "index.html");
}

/* ------------------------------------------------------------
   Команда get: скачать файл из интернета на диск
     get http://mac:8000/site/index.html
     get https://example.com page.html
   ------------------------------------------------------------ */
static void get_progress(const char *h) { kprintf("Connecting to %s ...\n", h); }
static int shown_kb;
static void get_bytes(int n)                    /* "  1536 KB" — раз в 64 КБ, в той же строке */
{
    if (n / 65536 == shown_kb / 64) return;
    shown_kb = n / 1024;
    kprintf("\r  received %d KB", shown_kb);
}

void cmd_get(char *arg)
{
    char *file = arg;
    shown_kb = 0;
    while (*file && *file != ' ') file++;
    if (*file) *file++ = 0;
    while (*file == ' ') file++;
    if (!arg[0]) { kprintf("Usage: get ADDRESS [FILE]\n  example: get https://example.com page.html\n"); return; }
    char u[200];
    if (starts_ci(arg, "http://") || starts_ci(arg, "https://")) ksprintf(u, "%s", arg);
    else ksprintf(u, "http://%s", arg);
    dl_into = DL_BIG;
    http_progress = get_bytes;
    int n = download(u, 0, get_progress);
    dl_into = 0;
    http_progress = 0;
    if (shown_kb) kprintf("\n");
    if (n < 0) { shell_set_color(LIGHTRED); kprintf("get: %s %s\n", dl_head, dl_text); shell_set_color(0); return; }
    char name[32];
    if (file[0]) { int l = strlen(file); if (l > 120) { kprintf("get: the file name is too long\n"); return; } }
    else { name_from_path(name); file = name; }
    if (!fs_write_file(file, DL_BIG, n)) { shell_set_color(LIGHTRED); kprintf("get: %s: %s.\n", file, fs_error()); shell_set_color(0); return; }
    web_mark_download(file, u);
    shell_set_color(LIGHTGREEN);
    kprintf("Saved %d bytes to %s%s\n", n, file, secure ? "  (downloaded over HTTPS)" : "");
    shell_set_color(0);
}

/* ---------------- экран ---------------- */
static int top;
static char typed[8];                       /* набираемый номер ссылки */

static void bar(int y, const char *s, u8 a)
{
    int n = strlen(s);
    for (int x = 0; x < 80; x++) screen_put(x, y, x < n ? s[x] : ' ', a);
}

static void draw(void)
{
    char t[120];
    ksprintf(t, " %s - %s", title[0] ? title : "Runix Web", url);
    t[80] = 0;
    bar(0, t, WHITE | (BLUE << 4));
    for (int y = 0; y < ROWS; y++) {
        int l = top + y;
        for (int x = 0; x < COLS; x++) {
            if (l <= nlines) screen_put(x, y + 1, lines[l][x], attrs[l][x]);
            else screen_put(x, y + 1, ' ', LIGHTGRAY);
        }
    }
    int pct = nlines <= ROWS ? 100 : (top + ROWS) * 100 / (nlines + 1);
    if (pct > 100) pct = 100;
    if (typed[0]) ksprintf(t, " Open link [%s] - press Enter            %d%%", typed, pct);
    else ksprintf(t, " %s%d links | number+Enter  G go  B back  S save  Esc quit  %d%%",
                  secure && strcmp(url, "about:start") ? (tls_cert_ok ? "HTTPS verified " : "HTTPS(no check) ") : "", nlinks, pct);
    bar(24, t, BLACK | (LIGHTGRAY << 4));
}

/* Ввести строку в нижней строке экрана (в out — начальный текст) */
static int ask_text(const char *prompt, char *out, int max)
{
    int n = strlen(out);
    for (;;) {
        char t[260];
        ksprintf(t, "%s%s_", prompt, out);
        t[80] = 0;
        bar(24, t, BLACK | (CYAN << 4));
        int k = getkey();
        if (k == KEY_ESC) return 0;
        if (k == '\n') break;
        if (k == '\b') { if (n) out[--n] = 0; continue; }
        if (k >= 32 && k < 127 && n < max) { out[n++] = k; out[n] = 0; }
    }
    return n > 0;
}

/* Ввести адрес */
static int ask_url(char *out)
{
    out[0] = 0;
    if (!ask_text(" Go to: ", out, 180)) return 0;
    char tmp[200];
    if (starts_ci(out, "http://") || starts_ci(out, "https://")) ksprintf(tmp, "%s", out);
    else ksprintf(tmp, "http://%s", out);
    ksprintf(out, "%s", tmp);
    return 1;
}

static void go(const char *u, int remember)
{
    if (remember && url[0]) {                    /* в историю — для "назад" */
        if (nhist == 8) { memmove(history[0], history[1], sizeof(history[0]) * 7); nhist--; }
        ksprintf(history[nhist++], "%.199s", url);
    }
    open_url(u);
    top = 0;
}

static char first_url[200];
static char gpend[200];                        /* открыть в окне браузера (из Files) */

static void browser(void)
{
    screen_cursor_visible(0);
    gui = 0; wrap = COLS;
    nhist = 0;
    url[0] = 0;
    typed[0] = 0;
    go(first_url[0] ? first_url : "about:start", 0);
    for (;;) {
        draw();
        int k = getkey();
        int page_rows = ROWS - 1, max_top = nlines - ROWS + 1;
        if (max_top < 0) max_top = 0;
        if (k >= '0' && k <= '9') { int l = strlen(typed); if (l < 3) { typed[l] = k; typed[l + 1] = 0; } continue; }
        if (k == '\b' && typed[0]) { typed[strlen(typed) - 1] = 0; continue; }
        if (k == '\n' && typed[0]) {
            int ok, n = atoi(typed, &ok);
            typed[0] = 0;
            if (n >= 1 && n <= nlinks) {
                char next[200];
                if (strcmp(url, "about:start") == 0) ksprintf(next, "%s", links[n - 1]);
                else resolve(links[n - 1], next);
                go(next, 1);
            }
            continue;
        }
        typed[0] = 0;
        if (k == KEY_ESC || k == 'q' || k == 'Q') break;
        else if (k == KEY_DOWN) { if (top < max_top) top++; }
        else if (k == KEY_UP) { if (top > 0) top--; }
        else if (k == KEY_PGDN || k == ' ') { top += page_rows; if (top > max_top) top = max_top; }
        else if (k == KEY_PGUP) { top -= page_rows; if (top < 0) top = 0; }
        else if (k == KEY_HOME) top = 0;
        else if (k == KEY_END) top = max_top;
        else if (k == 'g' || k == 'G') { char u[200]; if (ask_url(u)) go(u, 1); }
        else if (k == 'b' || k == 'B') { if (nhist) { char u[200]; ksprintf(u, "%s", history[--nhist]); go(u, 0); } }
        else if (k == 'r' || k == 'R') { char u[200]; ksprintf(u, "%.199s", url); go(u, 0); }
        else if ((k == 's' || k == 'S') && page_n) {         /* сохранить страницу в файл */
            char name[64], t[100];
            name_from_path(name);
            if (ask_text(" Save page as: ", name, 60)) {
                if (fs_write_file(name, page, page_n)) ksprintf(t, " Saved %d bytes to %s - press a key", page_n, name);
                else ksprintf(t, " Can not save: %s - press a key", fs_error());
                bar(24, t, WHITE | (GREEN << 4));
                getkey();
            }
        }
    }
    screen_cursor_visible(1);
    screen_clear();
}

void web_set_url(const char *u)
{
    if (!u[0]) { first_url[0] = 0; return; }
    if (u[0] == '!') { ksprintf(gpend, "%s", u + 1); return; }      /* "!адрес" — открыть в окне браузера на столе */
    if (starts_ci(u, "file://")) { ksprintf(first_url, "%s", u); ksprintf(gpend, "%s", u); return; }   /* Files: открыть .html в окне */
    if (starts_ci(u, "http://") || starts_ci(u, "https://") || starts_ci(u, "about:")) ksprintf(first_url, "%s", u);
    else ksprintf(first_url, "http://%s", u);
}

void web_browser(void) { browser(); }

/* ============================================================
   Браузер в окне RuniDesk (Runix → Programs → Browser).
   Та же "начинка" (скачивание, HTTPS, разбор HTML), но страница
   показана в окне: чёрный текст на белом, ссылки синие и
   подчёркнутые — по ним щёлкают мышью.
     < назад   R обновить   поле адреса (щёлкни и набери)   Go
     справа — полоса прокрутки; PgUp, PgDn, пробел — листать
     клавиши: G — адрес, B — назад, R — обновить
   Картинок и JavaScript нет: только текст страницы.
   ============================================================ */
static int gtop, gcols, grows = 10, gtyping, gstarted, gwidth = 300;
static char gaddr[200];
static char gfwd[8][200];                       /* "вперёд": куда ушли назад */
static int nfwd, gzoom;                         /* gzoom — крупные буквы (клавиша Z) */

/* Для других частей модуля (погода): скачать адрес u, не трогая
   открытую в браузере страницу. Длина (или -1); *data — где лежит */
static int fetch_into(const char *u, u8 *where)
{
    if (ad_blocked(u)) return -404;                 /* (4.3) реклама */
    if (starts_ci(u, "file:") && !starts_ci(url, "file:")) return -1;   /* (4.6) сайт просит файл с диска Runix */
    char su[WURL], sh[64], sp[WURL];
    int sport = port, ssec = secure, scert = tls_cert_ok;
    memcpy(su, url, WURL); memcpy(sh, host, 64); memcpy(sp, path, WURL);
    dl_into = where;
    int n = download(u, 0, 0);
    dl_into = 0;
    memcpy(url, su, WURL); memcpy(host, sh, 64); memcpy(path, sp, WURL);
    port = sport; secure = ssec; tls_cert_ok = scert;
    return n;
}
int web_fetch(const char *u, u8 **data) { *data = WEB_IMG_FILE; return fetch_into(u, WEB_IMG_FILE); }
const char *web_fetch_error(void) { return dl_text; }   /* почему не скачалось (для PeerTube) */
int web_fetch_big(const char *u, u8 **data) { *data = DL_BIG; return fetch_into(u, DL_BIG); }   /* до 16 МБ */
/* (4.4) POST от скрипта страницы (fetch / XMLHttpRequest): любые байты, свой Content-Type */
int web_fetch_post(const char *u, const u8 *body, int len, const char *ctype, const char *hdrs, u8 **data)
{
    http_post = (const char *)body; http_post_len = len; http_post_type = ctype ? ctype : "text/plain;charset=UTF-8"; http_last_status = 0;   /* (4.4) "" — без Content-Type */
    http_post_hdrs = hdrs && hdrs[0] ? hdrs : 0;
    *data = DL_BIG;
    int n = fetch_into(u, DL_BIG);
    http_post = 0; http_post_len = -1; http_post_type = 0; http_post_hdrs = 0;
    return n;
}

/* страница в окне: дерево, CSS, раскладка, рисование */
#include "webcss.inc"
#include "webstyle.inc"
#include "webjs.inc"
static void pw_js_sync(int k) { js2(4, k, js_url, 0); }
#include "webfont.inc"
#include "webcache.inc"
#include "weblay.inc"
/* (4.4) страница встроенного плеера YouTube (www.youtube.com/embed/...) с работающим JavaScript */
static int yt_starting;
static int yt_embed_page(void) { return js2_live && !memcmp(url, "https://www.youtube.com/embed/", 30); }
/* (4.4) субтитры плеера YouTube: плеер сам качает дорожку и ставит текст в .ytp-caption-segment —
   мы его читаем и пишем поверх видео. Качество — setPlaybackQualityRange самого плеера */
static int yt_cc, yt_cc_ok, yt_q = 1, yt_q_done, yt_next_done;   /* yt_q: 0 авто, 1 360p (на странице), 2 480p, 3 720p */
int yt_autostart;                                 /* (4.4) tube.c: ролик из приложения — пустить самим, качество — до пуска */
static char yt_cap[240];
#include "webdraw.inc"
static int fetch_images(int maxnew);
#include "webread.inc"
#include "websug.inc"

/* Скачать картинки страницы. Сколько получилось */
static int fetch_images(int maxnew)                 /* (4.4) maxnew: не больше стольких новых (0 — все) */
{
    char su[WURL], sh[64], sp[WURL];
    int sport = port, ssec = secure, scert = tls_cert_ok, got = 0;
    memcpy(su, url, WURL); memcpy(sh, host, 64); memcpy(sp, path, WURL);
    u16 *dst = WEB_PIX;
    for (int k = 0; k < MAX_IMGS; k++)                  /* (4.4) уже скачанные — не затирать: новые после них */
        if (imgs[k].pix && imgs[k].h > 0) { u16 *e = imgs[k].pix + imgs[k].w * imgs[k].h * (imgs[k].nfr > 1 ? imgs[k].nfr : 1); if (e > dst && e <= WEB_PIX + WEB_PIX_MAX) dst = e; }
    int maxw = gwidth - 40;
    if (maxw > (himem_ok() ? 1000 : 480)) maxw = himem_ok() ? 1000 : 480;
    for (int k = 0; k < img_seen && k < MAX_IMGS; k++) {   /* img_seen может вырасти: после раскладки нашлись новые (фоны) */
        int room = (int)(WEB_PIX + WEB_PIX_MAX - dst);
        int lim = himem_ok() ? 600 : 320;
        int maxh = room / maxw < lim ? room / maxw : lim;
        if (!imgs[k].src[0] || maxh < 24) continue;
        if (imgs[k].h) continue;                    /* уже скачана (или не вышло) */
        if (maxnew && got >= maxnew) break;
        ksprintf(gstatus, "Loading picture %d of %d ...", k + 1, img_seen);
        desk_redraw();
        desk_flush();
        int n = fetch_abs(imgs[k].src, WEB_IMG_FILE, FILE_MAX);   /* адрес уже полный (и может быть длинным) */
        memcpy(url, su, WURL); memcpy(host, sh, 64); memcpy(path, sp, WURL);   /* вернуть адрес страницы */
        port = sport; secure = ssec;
        const char *e;
        int w, h;
        imgs[k].nfr = 0;
        if (n > 6 && himem_ok() && !memcmp(WEB_IMG_FILE, "GIF8", 4)) {    /* GIF: может быть с кадрами */
            gf_dst = dst; gf_room = room / 2; gf_maxw = maxw; gf_maxh = maxh; gf_k = k; gf_n = 0;
            image_gif_frames(WEB_IMG_FILE, n, gif_cb, &e);
            if (gf_n > 1) {
                imgs[k].w = gf_w; imgs[k].h = gf_h; imgs[k].pix = dst; imgs[k].nfr = gf_n;
                imgs[k].tot = 0;
                for (int f = 0; f < gf_n; f++) imgs[k].tot += imgs[k].dly[f];
                dst += gf_n * gf_w * gf_h;
                got++;
                int keep = gtop;
                render_page();
                gtop = keep;
                desk_redraw();
                desk_flush();
                continue;
            }
        }
        (void)e;
        if (n > 0 && web_picture(WEB_IMG_FILE, n, dst, maxw, maxh, &w, &h)) {
            imgs[k].w = w; imgs[k].h = h; imgs[k].pix = dst;
            dst += w * h;
            got++;
            int keep = gtop;                        /* сразу показать: страница появляется по частям */
            render_page();
            gtop = keep;
            desk_redraw();
            desk_flush();
        } else { imgs[k].h = -1; char m[120]; ksprintf(m, "web: picture failed (%d bytes): %.80s", n, imgs[k].src); klog(m); }   /* не вышло — больше не пробуем */
    }
    tls_cert_ok = scert;
    gstatus[0] = 0;
    return got;
}

/* ---------- вкладки ----------
   У каждой вкладки свой адрес, заголовок, место прокрутки и история
   "назад". Страницу в памяти держим одну — открытой вкладки: при
   переключении она скачивается заново. */
#define MAX_TABS 6
#define GRAY_X DARKGRAY
static struct { char url[200], title[40]; int top, nhist; char hist[8][200]; } tabs[MAX_TABS];
static int ntabs = 1, cur_tab;
static void gload(const char *u, int remember);
int web_mem_lent;                                  /* память картинок/шрифтов одолжена видео 720p */
static int web_reload;
void video_give_back(void);                        /* video.c */

/* (4.1) панель закладок под вкладками и вкладки, которые помнятся после перезагрузки (tabs.txt) */
static int gpy = 30;                               /* где начинается страница (30, с панелью закладок — 44) */
#define NBB 10
static char bb_url[NBB][200], bb_title[NBB][20];
static int nbb;
static void bb_load(void)
{
    char f[FS_PATH_MAX];
    user_dir(f, "bookmarks.txt");
    char *t = (char *)DT_MEM + 0x1E000;
    nbb = 0; bb_loaded = 1;
    if (!wc_ram_ok()) return;
    int n = fs_read_file(f, t, 4095);
    if (n <= 0) return;
    t[n] = 0;
    for (char *l = t; *l && nbb < NBB; ) {
        char *e = l; while (*e && *e != '\n') e++;
        char save = *e; *e = 0;
        char *bar = l; while (*bar && *bar != '|') bar++;
        if (*bar == '|' && bar - l < 199 && bar > l) {
            memcpy(bb_url[nbb], l, bar - l); bb_url[nbb][bar - l] = 0;
            const u8 *q = (const u8 *)bar + 1; int k = 0;
            while (*q && *q != '|' && k < 19) {             /* UTF-8 -> наши коды букв */
                int cp = *q++;
                if (cp >= 0xC0) { int more = cp >= 0xE0 ? 2 : 1; cp &= 0x3F >> more; while (more-- && (*q & 0xC0) == 0x80) cp = cp << 6 | (*q++ & 0x3F); }
                int c = cp < 0x80 ? cp : cp_to_code(cp);
                bb_title[nbb][k++] = c > 0 ? c : '?';
            }
            bb_title[nbb][k] = 0;
            if (!k) { const char *h = bb_url[nbb]; if (starts_ci(h, "https://")) h += 8; else if (starts_ci(h, "http://")) h += 7; ksprintf(bb_title[nbb], "%.19s", h); }
            nbb++;
        }
        *e = save; l = *e ? e + 1 : e;
    }
}
static int bb_x(int i, int *w)                     /* где кнопка закладки i (от левого края окна) */
{
    int x = 2;
    for (int k = 0; k <= i; k++) {
        int ww = gfx_tw(bb_title[k]) + 10;
        if (k == i) { *w = ww; return x; }
        x += ww + 3;
    }
    return x;
}
static void tabs_persist(void)
{
    if (!gstarted || dl_into) return;                /* (4.5) идёт фоновое скачивание — в url сейчас чужой адрес */
    char f[FS_PATH_MAX];
    user_dir(f, "tabs.txt");
    if (!wc_ram_ok()) return;
    char *t = (char *)DT_MEM + 0x1F000, *old = (char *)DT_MEM + 0x1F500;   /* по 1280 байт */
    int n = 0;
    ksprintf(t, "%d\n", cur_tab); n = strlen(t);
    for (int i = 0; i < ntabs; i++) {
        const char *u = i == cur_tab ? url : tabs[i].url;
        if (!u[0] || !memcmp(u, "about:", 6)) u = "about:start";
        ksprintf(t + n, "%.199s\n", u); n += strlen(t + n);
    }
    int on = fs_read_file(f, old, 1279);
    if (on == n && !memcmp(old, t, n)) return;     /* не изменилось — диск не трогаем */
    fs_write_file(f, t, n);
}
static int tabs_restore(void)                      /* 1 — вкладки вернулись (открыта текущая) */
{
    char f[FS_PATH_MAX];
    user_dir(f, "tabs.txt");
    if (!wc_ram_ok()) return 0;
    char *t = (char *)DT_MEM + 0x1F000;
    int n = fs_read_file(f, t, 1279);
    if (n <= 0) return 0;
    t[n] = 0;
    int cur = 0, k = 0;
    char *l = t;
    while (*l >= '0' && *l <= '9') cur = cur * 10 + *l++ - '0';
    while (*l && *l != '\n') l++;
    if (*l) l++;
    memset(tabs, 0, sizeof(tabs));
    while (*l && k < MAX_TABS) {
        char *e = l; while (*e && *e != '\n') e++;
        int len = e - l < 199 ? e - l : 199;
        memcpy(tabs[k].url, l, len); tabs[k].url[len] = 0;
        if (len) k++;
        l = *e ? e + 1 : e;
    }
    if (!k) return 0;
    if (k == 1 && !strcmp(tabs[0].url, "about:start")) return 0;
    ntabs = k; cur_tab = cur < k ? cur : 0;
    return 1;
}

static void tab_save(void)
{
    ksprintf(tabs[cur_tab].url, "%.199s", url);
    memcpy(tabs[cur_tab].title, title, 39); tabs[cur_tab].title[39] = 0;
    tabs[cur_tab].top = gtop;
    tabs[cur_tab].nhist = nhist;
    memcpy(tabs[cur_tab].hist, history, sizeof(history));
}

static void tab_switch(int i)
{
    tab_save();
    cur_tab = i;
    nhist = tabs[i].nhist;
    memcpy(history, tabs[i].hist, sizeof(history));
    url[0] = 0;                                     /* чтобы gload не записал старый адрес в историю */
    wc_mode = 1; gload(tabs[i].url[0] ? tabs[i].url : "about:start", 0); wc_mode = 0;
    gtop = tabs[i].top;
    if (gtop > rich_h) gtop = 0;
}

static void tab_new(void)
{
    if (ntabs == MAX_TABS) { notify("Too many tabs (6)"); return; }
    tab_save();
    memset(&tabs[ntabs], 0, sizeof(tabs[0]));
    cur_tab = ntabs++;
    nhist = 0;
    url[0] = 0;
    gload("about:start", 0);
}

static void tab_close(int i)
{
    if (ntabs == 1) { nhist = 0; url[0] = 0; gload("about:start", 0); return; }
    if (i != cur_tab) {
        tab_save();
        memmove(&tabs[i], &tabs[i + 1], (ntabs - i - 1) * sizeof(tabs[0]));
        ntabs--;
        if (cur_tab > i) cur_tab--;
        tabs_persist();
        return;
    }
    memmove(&tabs[i], &tabs[i + 1], (ntabs - i - 1) * sizeof(tabs[0]));
    ntabs--;
    cur_tab = i < ntabs ? i : ntabs - 1;
    int k = cur_tab;
    cur_tab = k;
    nhist = tabs[k].nhist;
    memcpy(history, tabs[k].hist, sizeof(history));
    url[0] = 0;
    gload(tabs[k].url[0] ? tabs[k].url : "about:start", 0);
    gtop = tabs[k].top;
    if (gtop > rich_h) gtop = 0;
}

/* значок сайта для вкладки: <link rel="icon" href=...> или /favicon.ico */
static u16 gfav[12 * 12];
static int gfav_w, gfav_h;
static void fetch_favicon(void)
{
    gfav_w = 0;
    if (!page_n || !memcmp(url, "about:", 6) || starts_ci(url, "file:")) return;
    static char href[400], full[760];
    href[0] = 0;
    for (int i = 0; i + 6 < page_n && i < 100000; i++) {
        if (page[i] != '<' || !starts_ci(page + i + 1, "link")) continue;
        int e = tag_end(page, i, page_n);
        char rel[60];
        attr_value(page + i + 5, e - i - 5, "rel", rel, sizeof(rel));
        int icon = 0;
        for (int q = 0; rel[q]; q++) if (starts_ci(rel + q, "icon")) icon = 1;
        if (icon && !starts_ci(rel, "apple") && !starts_ci(rel, "mask")) { attr_value(page + i + 5, e - i - 5, "href", href, sizeof(href)); if (href[0]) break; }
        i = e;
    }
    if (href[0] && memcmp(href, "data:", 5)) url_join(url, href, full, sizeof(full));
    else {
        int sl = 0, slashes = 0;
        for (const char *q = url; *q && sl < 200; q++) { if (*q == '/' && ++slashes == 3) break; full[sl++] = *q; }
        ksprintf(full + sl, "/favicon.ico");
    }
    int n = fetch_abs(full, WEB_IMG_FILE, FILE_MAX);
    int w, h;
    if (n > 0 && web_picture(WEB_IMG_FILE, n, gfav, 12, 12, &w, &h)) { gfav_w = w; gfav_h = h; }
}

int tube_youtube(const char *u);                  /* (4.3) tube.c: youtube.com — быстрый вид без тяжёлого JavaScript */
static int im_stop;                                 /* (4.4) докачка картинок ничего не дала — ждать, пока страница поменяется */
static void gload(const char *u, int remember)
{
    if (lx_busy()) { notify("Close Chrome or Brave first: it uses the memory of the browser"); return; }   /* (4.6) или идёт его установка */
    im_stop = 0;
    yt_starting = 0; yt_cc_ok = 0; yt_q_done = 0; yt_next_done = 0; yt_cap[0] = 0;
    if (memcmp(u, "https://www.youtube.com/embed/", 30)) yt_autostart = 0;
    if (tube_youtube(u)) return;
    video_inline_stop();                            /* видео со старой страницы — выключить */
    if (web_mem_lent) video_give_back();           /* память картинок и шрифтов — снова браузеру */
    web_reload = 0;
    if (bg_state == 1 && memcmp(u, "about:", 6) && !starts_ci(u, "file:")) {   /* соединение занято фоновой загрузкой */
        ksprintf(gpend, "%s", u);                   /* откроем, когда файл докачается (webw_draw) */
        notify("The page will open when the download finishes");
        return;
    }
    gui = 1;
    gfav_w = 0;
    ghover = 0; rich_hover = 0;                     /* у новой страницы свои номера ссылок */
    if (gcols) wrap = gcols;
    gstatus[0] = 0;
    ads_blocked = 0;
    u32 t0 = timer_ticks();
    go(u, remember);
    u32 t1 = timer_ticks();
    gtop = 0;
    desk_redraw();                                  /* показать страницу сразу (ещё без шрифтов и картинок) */
    desk_flush();
    int yt_fast = yt_autostart && yt_embed_page();  /* (4.6) ролик из приложения YouTube: шрифты и картинки страницы под видео не видны */
    if (yt_fast) im_stop = 1;
    if (page_n && fonts_pending) {
        fonts_pending = 0;
        if (!yt_fast && fonts_load()) { render_page(); desk_redraw(); desk_flush(); }
    }
    int got = !yt_fast && (page_n || !memcmp(url, "about:", 6)) && img_seen ? fetch_images(0) : 0;   /* картинки — по одной, с показом каждой */
    (void)got;
    if (!yt_fast) fetch_favicon();
    u32 t2 = timer_ticks();
    {
        static char lm[160];
        ksprintf(lm, "web: page+styles+fonts %d ms, pictures %d ms, layout again %d ms (%d items)", (t1 - t0) * 10, (t2 - t1) * 10, (timer_ticks() - t2) * 10, ri_n);
        klog(lm);
    }
    gui = 0;
    gtop = 0;
    gstatus[0] = 0;
    if (ads_blocked) ksprintf(gstatus, "%s: %d", T("Ads and trackers blocked"), ads_blocked);   /* (4.3) */
    tabs_persist();
    desk_redraw();
}

/* Цвета консоли (светлое на чёрном) -> цвета страницы (тёмное на белом) */
static u8 page_color(u8 a)
{
    if (a & 0x80) {                                 /* свой цвет со страницы */
        u8 c = a & 15;
        if (page_bg >= 0 && c == page_bg) return page_bg < 8 ? WHITE : BLACK;   /* чтобы не пропал на фоне */
        return c;
    }
    if (page_bg >= 0 && page_bg < 8 && page_bg != LIGHTGRAY) {   /* тёмный фон — светлые цвета как есть */
        u8 c = a & 15;
        return c == LIGHTGRAY ? WHITE : c == LIGHTCYAN ? LIGHTCYAN : c;
    }
    switch (a & 15) {
    case YELLOW: return BLUE;           /* заголовок */
    case WHITE: return BLACK;           /* подзаголовок (рисуем жирным) */
    case LIGHTCYAN: return BLUE;        /* ссылка */
    case LIGHTGREEN: return GREEN;
    case LIGHTRED: return RED;
    case DARKGRAY: return DARKGRAY;
    }
    return BLACK;
}

static void gbutton(int x, int y, int w, const char *s, u8 bg)
{
    gfx_rect(x, y, w, 12, bg);
    s = T(s);                                       /* по-русски длина другая — центруем перевод */
    gfx_text(x + (w - gfx_tw(s)) / 2, y + 2, s, WHITE);
}

/* Память шрифтов и картинок сайтов (64..76 МБ) на время берёт видео 720p.
   Пока одолжена — окно браузера её не трогает; любое действие в браузере
   останавливает видео и возвращает память (страница загрузится заново). */
int web_mem_lent_get(void) { return web_mem_lent; }
void web_mem_lend(int on)
{
    if (on) { web_mem_lent = 1; return; }
    if (!web_mem_lent) return;
    web_mem_lent = 0;
    font_reset();                                  /* шрифты и буквы — заново */
    for (int k = 0; k < MAX_IMGS; k++) { imgs[k].pix = 0; imgs[k].w = imgs[k].h = 0; imgs[k].nfr = 0; }
    web_reload = url[0] && memcmp(url, "about:", 6);   /* страницу — заново, когда браузер понадобится (4.6: если она была) */
}
static int web_take_back(void)                     /* браузеру нужна его память */
{
    if (prog_big_busy() || lx_busy()) return 0;    /* её держит большая программа (Doom, Chrome...) — подождать */
    if (web_mem_lent) video_give_back();
    if (web_reload && url[0] && memcmp(url, "about:", 6)) { web_reload = 0; static char u[200]; ksprintf(u, "%.199s", url); gload(u, 0); return 1; }
    web_reload = 0;
    return 0;
}

int web_vid_visible(void) { return vid_shown; }
void webw_draw(int x, int y, int w, int h)
{
    if (web_mem_lent || web_reload) {
        gfx_rect(x, y, w, h, WHITE);
        if (lx_busy()) {
            gfx_text(x + 10, y + 12, T("The memory of the browser is used by Chrome or Brave."), BLACK);
            gfx_text(x + 10, y + 26, T("Close it (or wait until it is installed)."), DARKGRAY);
            return;
        }
        gfx_text(x + 10, y + 12, T(prog_big_active ? "The memory of the browser is used by a program (Doom...)." : "The memory of the browser is used by a video."), BLACK);
        gfx_text(x + 10, y + 26, T("Press any key or click here to get the page back."), DARKGRAY);
        return;
    }
    gwidth = w;
    gph = h - 42;
    grows = gph / 16;                               /* "строка" для листания — 16 точек */
    (void)0;
    if (!bb_loaded) bb_load();
    gpy = nbb ? 44 : 30;
    gph = h - 12 - gpy;
    dt_h = dt_on ? gph * 45 / 100 : 0;           /* (4.1) инструменты разработчика — нижняя часть окна */
    gph -= dt_h;
    grows = gph / 16;
    if (!gstarted) {
        gstarted = 1; gcols = w; nhist = 0; url[0] = 0;
        char u[200];
        if (!gpend[0] && tabs_restore()) ksprintf(u, "%s", tabs[cur_tab].url);   /* (4.1) вкладки с прошлого раза */
        else ksprintf(u, "%s", gpend[0] ? gpend : "about:start");
        gpend[0] = 0;
        if (is_download(u) && !starts_ci(u, "file://")) { gload("about:start", 0); gdownload(u); }   /* (4.1) файл — скачать */
        else gload(u, 0);
    }
    else if (gpend[0]) { char u[200]; ksprintf(u, "%s", gpend); gpend[0] = 0; if (is_download(u) && !starts_ci(u, "file://")) gdownload(u); else gload(u, 1); }   /* (4.1) файл — скачать */   /* Files попросили открыть страницу */
    if (w != gcols) {                           /* окно изменило ширину — разложить страницу заново */
        gcols = w;
        rich_zoom = gzoom ? 150 : 100;
        rich_relayout();
        if (gtop > rich_h - gph) gtop = rich_h - gph > 0 ? rich_h - gph : 0;
    }
    /* панель: назад, обновить, адрес, Go */
    gbutton(x + 2, y + 2, 14, "<", nhist ? BLUE : DARKGRAY);
    gbutton(x + 18, y + 2, 14, ">", nfwd ? BLUE : DARKGRAY);   /* вперёд */
    gbutton(x + 34, y + 2, 14, "R", BLUE);
    gbutton(x + 50, y + 2, 14, "", BLUE);                   /* домой: домик */
    gfx_line(x + 52, y + 7, x + 57, y + 3, WHITE); gfx_line(x + 57, y + 3, x + 62, y + 7, WHITE);
    gfx_rect(x + 54, y + 7, 7, 5, WHITE); gfx_rect(x + 56, y + 9, 2, 3, BLUE);
    gbutton(x + 66, y + 2, 14, "*", BROWN);                 /* в закладки */
    gbutton(x + 82, y + 2, 14, "B", GREEN);                 /* закладки */
    gbutton(x + 98, y + 2, 14, "H", GREEN);                 /* история */
    int bw = w - 116 - 34;
    gfx_rect(x + 116, y + 2, bw, 12, WHITE);
    gfx_frame(x + 116, y + 2, bw, 12, gtyping ? RED : DARKGRAY);
    const char *shown = gtyping ? gaddr : url;
    int fit = (bw - 8) / 8, sl = strlen(shown);
    char part[100];
    int from = gtyping && sl > fit ? sl - fit : 0;      /* набираем — виден конец */
    int n = sl - from < fit ? sl - from : fit;
    memcpy(part, shown + from, n); part[n] = 0;
    if (!gtyping && !strcmp(url, "about:start")) gfx_text(x + 119, y + 4, T("Search or address"), GRAY_X);
    else {
        if (gtyping == 2 && n) gfx_rect(x + 118, y + 3, n * 8 + 2, 10, BLUE);
        gfx_text(x + 119, y + 4, part, gtyping == 2 ? WHITE : secure && !gtyping ? GREEN : BLACK);
    }
    if (gtyping) gfx_rect(x + 119 + n * 8, y + 4, 2, 8, RED);
    gbutton(x + w - 32, y + 2, 28, "Go", GREEN);
    /* страница */
    /* вкладки */
    for (int i = 0; i < ntabs; i++) {
        int tx = x + 2 + i * 96;
        const char *tt = i == cur_tab ? (title[0] ? title : url) : (tabs[i].title[0] ? tabs[i].title : tabs[i].url);
        char lab[12];
        int n = 0, fav = i == cur_tab && gfav_w > 0;
        while (tt[n] && n < (fav ? 8 : 10)) { lab[n] = tt[n]; n++; }
        lab[n] = 0;
        gfx_rect(tx, y + 16, 94, 12, i == cur_tab ? WHITE : DARKGRAY);
        if (fav) for (int fy = 0; fy < gfav_h; fy++) for (int fx = 0; fx < gfav_w; fx++) gfx_pixel(tx + 2 + fx + (12 - gfav_w) / 2, y + 16 + fy + (12 - gfav_h) / 2, gfav[fy * gfav_w + fx]);
        gfx_text(tx + (fav ? 16 : 3), y + 18, lab, i == cur_tab ? BLACK : WHITE);
        gfx_rect(tx + 84, y + 18, 8, 8, i == cur_tab ? RED : GRAY_X);
        gfx_char(tx + 84, y + 18, 'x', WHITE);
    }
    if (ntabs < MAX_TABS) gbutton(x + 2 + ntabs * 96, y + 16, 14, "+", GREEN);
    if (nbb) {                                      /* (4.1) панель закладок */
        gfx_rect(x, y + 29, w, 14, rgb_color(230, 232, 240));
        for (int i = 0; i < nbb; i++) {
            int bw, bx = bb_x(i, &bw);
            if (bx + bw > w - 4) break;
            gfx_rrect(x + bx, y + 30, bw, 12, 3, rgb_color(200, 205, 225));
            gfx_text(x + bx + 5, y + 32, bb_title[i], BLACK);
        }
    }
    int px0 = x + 2, py0 = y + gpy, ph = gph;
    if (gtop > rich_h - ph) gtop = rich_h - ph > 0 ? rich_h - ph : 0;
    rich_draw(px0, py0, w - 17, ph, gtop);
    /* полоса прокрутки */
    int sx = x + w - 11, total = rich_h;
    gfx_rect(sx, py0, 9, ph, LIGHTGRAY);
    gfx_frame(sx, py0, 9, ph, DARKGRAY);
    if (total > ph) {
        int th = ph * ph / total, ty;
        if (th < 6) th = 6;
        ty = (ph - th) * gtop / (total - ph);
        gfx_rect(sx + 1, py0 + ty, 7, th, BLUE);
    }
    if (dt_on) dt_draw(x + 2, py0 + ph, w - 4, dt_h);
    sug_draw(x + 116, y + 15, w);                   /* подсказки — поверх страницы */
    /* строка состояния */
    char st[100];
    if (gstatus[0]) ksprintf(st, "%s", gstatus);
    else if (bg_state == 1) { dl_bar(x + 2, y + h - 11, w - 4, bg_name, bg_bytes, bg_total, bg_t0); return; }
    else if (ghover && ghover <= nlinks && link_img[ghover - 1] < 2) ksprintf(st, "%s", links[ghover - 1]);
    else ksprintf(st, "%s%s", secure && memcmp(url, "about:", 6) ? (tls_cert_ok ? "HTTPS: certificate verified | " : "HTTPS: NOT verified | ") : "", title[0] ? title : "Runix Web");
    st[(w - 8) / 8] = 0;
    gfx_text(x + 4, y + h - 9, st, gstatus[0] ? RED : DARKGRAY);
}

/* (4.1) полоса загрузки: имя, проценты, сколько из скольки, скорость, сколько осталось */
static void dl_bar(int x, int y, int w, const char *name, int got, int total, u32 t0)
{
    char t[120], a[16], b[16];
    int el = (int)(timer_ticks() - t0);                    /* сотые доли секунды */
    int speed = el > 50 ? (int)((u32)got / el * 100 + (u32)got % el * 100 / el) : 0;   /* байт в секунду */
    #define KBMB(o, v) do { if ((v) >= 1048576) ksprintf(o, "%d.%d MB", (v) / 1048576, (v) % 1048576 * 10 / 1048576); else ksprintf(o, "%d KB", (v) / 1024); } while (0)
    KBMB(a, got);
    gfx_rect(x, y, w, 10, rgb_color(225, 225, 230));
    if (total > 0 && got <= total) {
        int pct = (int)((u32)got / 1024 * 100 / ((u32)total / 1024 + 1));
        gfx_rect(x, y, (int)((u32)got / 1024 * (u32)w / ((u32)total / 1024 + 1)), 10, rgb_color(120, 200, 120));
        KBMB(b, total);
        if (speed > 0) { int left = (total - got) / speed; ksprintf(t, "%s %s: %d%%  %s / %s  %d KB/s  %d:%d%d", T("Downloading"), name, pct, a, b, speed / 1024, left / 60, left % 60 / 10, left % 10); }
        else ksprintf(t, "%s %s: %d%%  %s / %s", T("Downloading"), name, pct, a, b);
    } else {
        int pos = (int)(timer_ticks() / 4 % (w > 60 ? w - 40 : 1));   /* размер неизвестен: бегающий кусочек */
        gfx_rect(x + pos, y, 40, 10, rgb_color(120, 200, 120));
        ksprintf(t, "%s %s: %s  %d KB/s", T("Downloading"), name, a, speed / 1024);
    }
    #undef KBMB
    t[(w - 4) / 8] = 0;
    gfx_text(x + 3, y + 1, t, BLACK);
}

static int glast_kb;
static void gbytes(int n)                       /* строка состояния: сколько уже скачано */
{
    if (n / 65536 == glast_kb / 64) return;
    glast_kb = n / 1024;
    if (http_expect > 0 && n <= http_expect) ksprintf(gstatus, "Downloading... %d KB of %d KB (%d%%)", glast_kb, http_expect / 1024, (int)((u32)n / 1024 * 100 / ((u32)http_expect / 1024 + 1)));
    else ksprintf(gstatus, "Downloading... %d KB", glast_kb);
    desk_redraw();
    desk_flush();
}

static int gdl_wall;                            /* скачанную картинку — сразу в обои (клавиша W в просмотре) */

/* ---------- загрузка в фоне ----------
   Файл качает отдельная задача, а стол и браузер в это время работают.
   Место — 112..124 МБ (хвост кэша страниц), поэтому нужно 128 МБ памяти.
   Раз в секунду стол зовёт web_tick(): готово — сохраняем в Downloads. */
#define BG_DL  ((u8 *)0x7000000)
#define BG_MAX (0xC00000 - 0x2000)
static volatile int bg_state, bg_bytes, bg_len;     /* bg_state: 0 нет, 1 качаем, 2 готово, 3 ошибка */
static char bg_url[400], bg_name[32];
static void bg_progress(int n) { bg_bytes = n; if (http_expect > 0) bg_total = http_expect; }
int web_bg_busy(void) { return bg_state != 0; }     /* для mp3: память фоновой загрузки занята */
static void bg_task(void)
{
    static char full[400], host2[64], path2[320], nxt[400];
    ksprintf(full, "%s", bg_url);
    int r = -1;
    for (int hop = 0; hop < 5; hop++) {
        int sec = starts_ci(full, "https://");
        if (!sec && !starts_ci(full, "http://")) break;
        const char *u = full + (sec ? 8 : 7);
        int hn = 0, pt = sec ? 443 : 80;
        while (*u && *u != '/' && *u != ':' && hn < 63) host2[hn++] = *u++;
        host2[hn] = 0;
        if (*u == ':') { u++; pt = 0; while (*u >= '0' && *u <= '9') pt = pt * 10 + *u++ - '0'; }
        int pn = 0;
        if (*u != '/') path2[pn++] = '/';
        while (*u && *u != '#' && pn < 318) path2[pn++] = *u++;
        path2[pn] = 0;
        u32 ip = !strcmp(host2, "mac") || !strcmp(host2, "localhost") ? str_to_ip("10.0.2.2") : host2[0] >= '0' && host2[0] <= '9' ? str_to_ip(host2) : dns_lookup(host2);
        if (!ip) break;
        r = http_fetch_p(ip, pt, host2, path2, BG_DL, BG_MAX, HTTP_BIG | (sec ? HTTP_TLS : 0), bg_progress);
        if ((r == -301 || r == -302 || r == -303 || r == -307 || r == -308) && http_location[0]) {
            url_join(full, http_location, nxt, sizeof(nxt));
            ksprintf(full, "%s", nxt);
            continue;
        }
        break;
    }
    bg_len = r;
    bg_state = r > 0 ? 2 : 3;
    task_exit();
}

static void bg_start(const char *u)
{
    ksprintf(bg_url, "%s", u);
    const char *b = u;
    for (const char *q = u; *q && *q != '?'; q++) if (*q == '/') b = q + 1;
    int n = 0;
    while (b[n] && b[n] != '?' && b[n] != '#' && n < 23) { bg_name[n] = b[n]; n++; }
    bg_name[n] = 0;
    if (!n) ksprintf(bg_name, "download");
    bg_bytes = 0;
    bg_state = 1; bg_bytes = 0; bg_total = 0; bg_t0 = timer_ticks();
    if (task_create("download", bg_task) < 0) { bg_state = 0; notify("Can not start the download"); return; }
    char m[80];
    ksprintf(m, "%s: %s", T("Downloading in the background"), bg_name);
    notify(m);
}

/* стол, раз в секунду: фоновая загрузка кончилась? */
/* (3.6) ответ модуля JavaScript: 1 — страница другая, 2 — перейти (адрес в js_url), 8 — назад */
static void gback(void);
static void js2_after(int r, int go_now);

/* ---------- (4.1) инструменты разработчика (клавиша J): консоль JavaScript и дерево страницы ----------
   Консоль: пишешь JavaScript, Enter — выполнить на открытой странице; сюда же — console.log и ошибки
   скриптов. Дерево: теги страницы с id и class. Tab — переключить, стрелки и PgUp/PgDn — листать, Esc — закрыть. */
static int dt_mode, dt_top, dt_ilen;
#define DT_CON 60
#define dt_con ((char (*)[96])(DT_MEM + 0x1C980))    /* 60 строк консоли */
static char dt_in[160];
static int dt_ncon;
#define DT_EL 1300
#define dt_el ((char (*)[90])DT_MEM)                   /* 1300 строк дерева по 90 */
static int dt_nel;
static void utf8_codes(const char *in, char *out, int max)   /* UTF-8 -> наши коды букв */
{
    int k = 0;
    for (const u8 *q = (const u8 *)in; *q && k < max - 1; ) {
        int cp = *q++;
        if (cp >= 0xC0) { int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1; cp &= 0x3F >> more; while (more-- && (*q & 0xC0) == 0x80) cp = cp << 6 | (*q++ & 0x3F); }
        int c = cp < 0x80 ? cp : cp_to_code(cp);
        out[k++] = c > 0 ? c : '?';
    }
    out[k] = 0;
}
static void dt_add(const char *line)               /* строка в консоль (в наших кодах) */
{
    if (dt_ncon == DT_CON) { memmove(dt_con[0], dt_con[1], sizeof(dt_con[0]) * (DT_CON - 1)); dt_ncon--; }
    ksprintf(dt_con[dt_ncon++], "%.95s", line);
    if (dt_mode == 0) dt_top = 1 << 20;            /* к концу */
}
static void dt_klog(const char *t)                 /* из журнала: только сообщения JavaScript */
{
    if (memcmp(t, "js", 2)) return;
    char b[96];
    utf8_codes(t, b, sizeof(b));
    dt_add(b);
}
static void dt_build_el(void)                      /* дерево тегов из HTML страницы (после скриптов) */
{
    static const char *voids[] = { "br", "img", "input", "meta", "link", "hr", "source", "area", "base", "col", "embed", "param", "track", "wbr", 0 };
    int depth = 0;
    dt_nel = 0;
    if (!wc_ram_ok()) return;                      /* памяти меньше 128 МБ — дерева нет */
    for (int i = 0; i < page_n && dt_nel < DT_EL; i++) {
        if (page[i] != '<') continue;
        if (page[i + 1] == '!') {                   /* комментарий, DOCTYPE */
            if (page[i + 2] == '-') { const char *e = 0; for (int k = i + 4; k + 2 < page_n; k++) if (page[k] == '-' && page[k + 1] == '-' && page[k + 2] == '>') { e = page + k; break; } if (e) i = e - page + 2; }
            continue;
        }
        int close = page[i + 1] == '/';
        int p = i + 1 + close, n = 0;
        char tag[16];
        while (p < page_n && n < 15 && ((page[p] | 32) >= 'a' && (page[p] | 32) <= 'z' || (page[p] >= '0' && page[p] <= '9') || page[p] == '-')) tag[n++] = lower(page[p++]);
        tag[n] = 0;
        if (!n) continue;
        if (close) { if (depth > 0) depth--; continue; }
        int e = p; while (e < page_n && page[e] != '>') e++;
        char line[90]; int k = 0;
        for (int d = 0; d < depth && k < 40; d++) { line[k++] = ' '; line[k++] = ' '; }
        line[k++] = '<';
        for (int t = 0; tag[t] && k < 80; t++) line[k++] = tag[t];
        static const char *attrs[] = { "id", "class", "href", "src", "name", 0 };   /* важные свойства */
        for (int a = 0; attrs[a] && k < 80; a++) {
            int al = strlen(attrs[a]);
            for (int q = p; q + al + 1 < e; q++) {
                if ((page[q - 1] == ' ' || page[q - 1] == '\n' || page[q - 1] == '\t') && !memcmp(page + q, attrs[a], al) && page[q + al] == '=') {
                    int v = q + al + 1, qq = page[v] == '"' || page[v] == '\'' ? page[v++] : 0;
                    line[k++] = ' ';
                    for (int t = 0; attrs[a][t] && k < 84; t++) line[k++] = attrs[a][t];
                    line[k++] = '=';
                    while (v < e && k < 86 && (qq ? page[v] != qq : page[v] != ' ')) line[k++] = page[v++];
                    break;
                }
            }
        }
        line[k++] = '>'; line[k] = 0;
        char cl[90]; utf8_codes(line, cl, sizeof(cl));
        memcpy(dt_el[dt_nel++], cl, 90);
        int sc = !strcmp(tag, "script") || !strcmp(tag, "style");
        int vd = page[e - 1] == '/';
        for (int v = 0; voids[v]; v++) if (!strcmp(tag, voids[v])) vd = 1;
        if (sc) {                                   /* внутрь скриптов и стилей не смотрим */
            for (int q = e; q + 8 < page_n; q++) if (page[q] == '<' && page[q + 1] == '/' && (lower(page[q + 2]) == tag[0])) { e = q - 1; break; }
            depth++;                                /* закрывающий тег дальше вычтет */
        } else if (!vd) depth++;
        i = e;
    }
    dt_top = 0;
}
static void dt_eval(void)
{
    char b[200], u[480], res[300];
    ksprintf(b, "> %s", dt_in);
    dt_add(b);
    int k = 0;                                     /* наши коды -> UTF-8 (как есть: < > | — тоже) */
    for (const u8 *q = (const u8 *)dt_in; *q && k < (int)sizeof(u) - 4; q++) {
        int cp = *q < 128 && *q >= 32 ? *q : code_to_cp(*q);
        if (cp < 0x80) u[k++] = cp;
        else if (cp < 0x800) { u[k++] = 0xC0 | cp >> 6; u[k++] = 0x80 | (cp & 63); }
        else { u[k++] = 0xE0 | cp >> 12; u[k++] = 0x80 | (cp >> 6 & 63); u[k++] = 0x80 | (cp & 63); }
    }
    u[k] = 0;
    if (!js2_live && page_n > 0) {                 /* страница без скриптов: поднять JavaScript для неё */
        int n = js2_force(page, page_n, url);
        if (n < 0) { dt_add("(JavaScript needs the module /sys/ext2.bin and 160 MB of memory)"); return; }
        if (n > 0 && n < FILE_MAX) { page_n = n; page[n] = 0; }
        js2(7, 0, page, 0);
    }
    if (!js2_live) { dt_add("(JavaScript is not running on this page)"); return; }
    res[0] = 0;
    int r = js2(8, sizeof(res), res, u);
    if (r & 2) { ksprintf(js_url, "%s", res); }
    else { char c[96]; utf8_codes(res, c, sizeof(c)); dt_add(c[0] ? c : "undefined"); }
    if (r) js2_after(r, 1);
}
static const char *const yt_qn[4] = { "auto", "medium", "large", "hd720" };   /* 360p — видео остаётся на странице (больше — в окне Видео, память браузера) */
static void yt_quality(void)                      /* (4.4) качество: авто / 360 / 480 / 720 */
{
    char res[16], js[200]; res[0] = 0;
    ksprintf(js, "(()=>{const p=document.querySelector('#movie_player');if(!p||!p.setPlaybackQualityRange)return 0;p.setPlaybackQualityRange(%s'%s');return 1})()", yt_q == 0 ? "" : "'tiny',", yt_qn[yt_q]);
    int r = js2(8, sizeof(res), res, js);
    if (r) js2_after(r, 1);
    if (res[0] == '1') yt_q_done = 1;              /* плеера ещё нет — попробуем в следующий раз */
}
static void yt_play(void)                         /* (4.4) пуск плеера YouTube — как его собственная кнопка */
{
    char res[64]; res[0] = 0; yt_starting = 1; desk_redraw();
    if (yt_q) yt_quality();                       /* (4.4) качество, если выбрано Q, — до первых кусков видео */
    int r = js2(8, sizeof(res), res, "(()=>{const p=document.querySelector('#movie_player');if(p&&p.playVideo){p.playVideo();return 1}const v=document.querySelector('video');if(v)v.play();return 0})()");
    if (r) js2_after(r, 1);
}
static void yt_captions(void)                     /* (4.4) включить дорожку: язык системы, нет — перевод на него */
{
    char res[40], js[700]; res[0] = 0;
    const char *lg = lang_cur() == 1 ? "ru" : lang_cur() == 2 ? "uk" : "en";
    ksprintf(js, "(()=>{const p=document.querySelector('#movie_player');if(!p||!p.setOption)return 'no';try{p.loadModule&&p.loadModule('captions');"
                 "if(!%d){p.setOption('captions','track',{});p.unloadModule&&p.unloadModule('captions');return 'off'}"
                 "const l=p.getOption('captions','tracklist')||[];let t=l.find(x=>x.languageCode=='%s')||l.find(x=>x.kind!='asr')||l[0];if(!t)return 'none';"
                 "if(t.languageCode!='%s')t=Object.assign({},t,{translationLanguage:{languageCode:'%s'}});p.setOption('captions','track',t);return 'ok'}catch(e){return 'err'}})()",
             yt_cc, lg, lg, lg);
    int r = js2(8, sizeof(res), res, js);
    if (r) js2_after(r, 1);
    if (!strcmp(res, "ok") || !strcmp(res, "off")) yt_cc_ok = 1;
}
static void yt_tick(void)                         /* из web_tick: субтитры, качество, следующий ролик */
{
    if (!yt_embed_page()) return;
    if (yt_autostart) {                               /* ждём плеер: качество, потом пуск */
        char res[8], js[300]; res[0] = 0;
        ksprintf(js, "(()=>{const p=document.querySelector('#movie_player');if(!p||!p.playVideo||!p.setPlaybackQualityRange)return 0;%sp.playVideo();return 1})()",
                 yt_q ? "" : "/*auto*/");
        if (yt_q) yt_quality();
        if (yt_q_done || !yt_q) {
            int r = js2(8, sizeof(res), res, js);
            if (r) js2_after(r, 1);
            if (res[0] == '1') { yt_autostart = 0; yt_starting = 1; desk_redraw(); }
        }
    }
    if (yt_q && !yt_q_done) yt_quality();         /* выбранное Q — сразу, как появился плеер */
    if (!video_inline_mse_on()) return;
    if (yt_cc && !yt_cc_ok) { static u32 t; if (timer_ticks() - t > TIMER_HZ) { t = timer_ticks(); yt_captions(); } }
    if (yt_cc) {
        char res[240], c[240]; res[0] = 0;
        int r = js2(8, sizeof(res), res, "(()=>{let s='';document.querySelectorAll('.ytp-caption-segment').forEach(x=>s+=(s?' ':'')+x.textContent);return s})()");
        if (r) js2_after(r, 1);
        utf8_codes(res, c, sizeof(c));
        if (strcmp(c, yt_cap)) { ksprintf(yt_cap, "%s", c); desk_redraw(); }
    }
    if (!yt_next_done && (video_js(0, 0) & 8)) {      /* ролик кончился — следующий из YouTube (там же «Автовоспроизведение») */
        yt_next_done = 1;
        extern int tube_next_id(char *out);
        char id[16];
        if (tube_next_id(id)) notify("Next video");
    }
}
static void dt_toggle(void)
{
    if (!dt_on && !wc_ram_ok()) { notify("Developer tools need 128 MB of memory"); return; }
    dt_on = !dt_on;
    { extern int web_dt_open; web_dt_open = dt_on; }
    klog_hook = dt_on ? dt_klog : 0;
    if (dt_on) { dt_build_el(); if (!dt_ncon) dt_add("Runix developer tools. Type JavaScript, Enter - run. Tab - page tree, Esc - close."); dt_top = 1 << 20; }
    desk_redraw();
}
static void dt_draw(int x, int y, int w, int h)
{
    gfx_rect(x, y, w, h, rgb_color(30, 32, 40));
    gfx_rect(x, y, w, 12, rgb_color(60, 64, 80));
    static const char *tn[2] = { "Console", "Elements" };
    for (int t = 0; t < 2; t++) {
        const char *s2 = T(tn[t]);
        gfx_rect(x + 2 + t * 90, y + 1, 86, 10, dt_mode == t ? rgb_color(90, 120, 200) : rgb_color(60, 64, 80));
        gfx_text(x + 6 + t * 90, y + 2, s2, WHITE);
    }
    gfx_text(x + 190, y + 2, T("Tab - switch, Esc - close"), LIGHTGRAY);
    int lines = (h - 14 - (dt_mode == 0 ? 11 : 0)) / 10, total = dt_mode == 0 ? dt_ncon : dt_nel;
    if (dt_top > total - lines) dt_top = total - lines;
    if (dt_top < 0) dt_top = 0;
    int cols = (w - 8) / 8;
    for (int i = 0; i < lines && dt_top + i < total; i++) {
        char l[100];
        const char *src = dt_mode == 0 ? dt_con[dt_top + i] : dt_el[dt_top + i];
        ksprintf(l, "%s", src);
        if ((int)strlen(l) > cols) l[cols] = 0;
        u8 c = WHITE;
        if (dt_mode == 0) c = l[0] == '>' ? LIGHTCYAN : !memcmp(l, "js error", 8) ? LIGHTRED : !memcmp(l, "js warn", 7) ? YELLOW : !memcmp(l, "js", 2) ? LIGHTGRAY : LIGHTGREEN;
        else c = LIGHTCYAN;
        gfx_text(x + 4, y + 14 + i * 10, l, c);
    }
    if (dt_mode == 0) {
        int iy = y + h - 11;
        gfx_rect(x, iy - 1, w, 11, rgb_color(45, 48, 60));
        char l[200];
        ksprintf(l, "> %s", dt_in);
        int from = (int)strlen(l) > cols - 1 ? strlen(l) - (cols - 1) : 0;
        gfx_text(x + 4, iy, l + from, WHITE);
        gfx_rect(x + 4 + (int)(strlen(l) - from) * 8, iy, 2, 8, LIGHTCYAN);
    }
}
static int dt_key(int k)
{
    if (k == KEY_ESC) { dt_toggle(); return 1; }
    if (k == '\t') { dt_mode = !dt_mode; if (dt_mode) dt_build_el(); else dt_top = 1 << 20; desk_redraw(); return 1; }
    if (k == KEY_UP) dt_top--; else if (k == KEY_DOWN) dt_top++;
    else if (k == KEY_PGUP) dt_top -= 10; else if (k == KEY_PGDN) dt_top += 10;
    else if (dt_mode == 1) return 0;               /* в дереве остальные клавиши — браузеру */
    else if (k == '\n') { if (dt_ilen) { dt_eval(); dt_ilen = 0; dt_in[0] = 0; } }
    else if (k == '\b') { if (dt_ilen) dt_in[--dt_ilen] = 0; }
    else if (((k >= ' ' && k < 127) || letter_key(k)) && dt_ilen < (int)sizeof(dt_in) - 1) { dt_in[dt_ilen++] = (char)k; dt_in[dt_ilen] = 0; }
    else return 0;
    desk_redraw();
    return 1;
}

static void js2_after(int r, int go_now)
{
    if (r & 1) { int keep = gtop, g = gui; rich_dirty = 1; gui = 1; render_page(); gui = g; gtop = keep; if (gtop > rich_h - gph) gtop = rich_h - gph > 0 ? rich_h - gph : 0; }
    if (r & 2) js_nav = 1;
    if (r & 8) js_nav = 2;
    if (go_now && js_nav) { int k = js_nav; js_nav = 0; if (k == 1) gload(js_url, 1); else gback(); }
}
void web_tick(void)
{
    int r_changed = 0;
    if (js2_live) { int r = js2(3, 0, js_url, 0); if (r) { js2_after(r, 1); desk_redraw(); r_changed = r & 1; } }
    if (js2_live) yt_tick();
    if (js2_live && r_changed) im_stop = 0;
    if (page_n && !web_mem_lent && !gui && !im_stop) {  /* (4.4) скрипт вставил новые <img> (превью YouTube) — докачать по 3 */
        static u32 im_t;
        int want = 0;
        for (int k = 0; k < img_seen && k < MAX_IMGS; k++) if (imgs[k].src[0] && !imgs[k].h) { want = 1; break; }
        if (want && timer_ticks() - im_t > TIMER_HZ) {
            int keep = gtop;
            gui = 1; int got = fetch_images(3); if (!got) im_stop = 1; gui = 0;
            { char m[80]; ksprintf(m, "web: more pictures: %d of %d new", got, img_seen); klog(m); }
            gtop = keep;
            im_t = timer_ticks();
            desk_redraw();
        }
    }
    static u32 bg_t;                                 /* (4.1) web_tick теперь 5 раз в секунду; загрузки — как раньше, раз в секунду */
    if (timer_ticks() - bg_t < TIMER_HZ) return;
    bg_t = timer_ticks();
    if (bg_state == 1) { desk_redraw(); return; }       /* строка состояния браузера: сколько КБ */
    if (bg_state == 3) { bg_state = 0; char m[80]; ksprintf(m, "Download failed: %s", bg_name); notify(m); return; }
    if (bg_state != 2) return;
    bg_state = 0;
    char dir[FS_PATH_MAX], out[FS_PATH_MAX + 40], msg[80];
    user_dir(dir, "Downloads");
    u32 sz;
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    ksprintf(out, "%s/%s", dir, bg_name);
    if (!fs_write_file(out, BG_DL, bg_len)) { ksprintf(msg, "Can not save: %s", fs_error()); notify(msg); return; }
    web_mark_download(out, bg_url);
    dl_note(out, bg_len);
    ksprintf(msg, "Downloaded %s (%d KB)", bg_name, (bg_len + 1023) / 1024);
    notify(msg);
    const u8 *b = BG_DL;
    if (picture_sniff(b, bg_len) || (bg_len > 2 && b[0] == 'B' && b[1] == 'M')) viewer_open(out);
    else if (bg_len > 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WAVE", 4)) { if (wav_open(out)) wav_play(); desk_open(APP_PLAYER); }
    else if (rd_ends(out, ".avi")) viewer_open(out);
    else if ((rd_ends(out, ".mp3") || rd_ends(out, ".flac"))) { if (wav_open(out)) wav_play(); desk_open(APP_PLAYER); }
    desk_redraw();
}
/* Скачать файл u в папку Downloads, не трогая открытую страницу */
static int wc_ram_ok(void);
static void gdownload(const char *u)
{
    if (!gdl_wall && (starts_ci(u, "http://") || starts_ci(u, "https://")) && wc_ram_ok()) {   /* есть 128 МБ: качаем в фоне */
        if (bg_state) { notify("Another download is running"); return; }
        bg_start(u);
        desk_redraw();
        return;
    }
    char save_url[WURL], save_host[64], save_path[WURL], dir[FS_PATH_MAX], name[32], out[FS_PATH_MAX + 40], msg[80];
    int save_port = port, save_secure = secure, save_n = page_n;
    memcpy(save_url, url, WURL); memcpy(save_host, host, 64); memcpy(save_path, path, WURL);
    gui = 1;
    glast_kb = 0;
    dl_into = DL_BIG;
    http_progress = gbytes;
    int n = download(u, 0, loading_bar);
    dl_into = 0;
    http_progress = 0;
    gui = 0;
    gstatus[0] = 0;
    if (n < 0) { ksprintf(msg, "Download failed: %s", dl_head); notify(msg); }
    else {
        user_dir(dir, "Downloads");
        if (usbfs_mounted()) {                          /* флешка вставлена — спросить, куда */
            static const char *where[] = { "Downloads folder", "USB flash drive" };
            if (desk_menu(where, 2, 200, 120) == 1) ksprintf(dir, "/usb");
        }
        u32 sz;
        if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
        name_from_path(name);
        ksprintf(out, "%s/%s", dir, name);
        if (fs_write_file(out, DL_BIG, n)) {
            ksprintf(msg, "Downloaded %s (%d KB)", name, (n + 1023) / 1024);
            notify(msg);
            const u8 *b = DL_BIG;                            /* картинка — сразу показать */
            web_mark_download(out, u);
            dl_note(out, n);
            if (picture_sniff(b, n) || (n > 2 && b[0] == 'B' && b[1] == 'M')) { if (gdl_wall) desk_wallpaper_from(out); else viewer_open(out); }
            else if (n > 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WAVE", 4)) { if (wav_open(out)) wav_play(); desk_open(APP_PLAYER); }   /* звук — сразу играть */
            else if (rd_ends(out, ".avi")) viewer_open(out);                                     /* видео MJPEG — в Просмотрщик */
            else if ((rd_ends(out, ".mp3") || rd_ends(out, ".flac"))) { if (wav_open(out)) wav_play(); desk_open(APP_PLAYER); }   /* MP3 — тоже играть */
            else if (rd_ends(out, ".ogg") || rd_ends(out, ".mp4") || rd_ends(out, ".webm")) notify("Saved. Runix plays WAV and MP3 sounds");
        }
        else { ksprintf(msg, "Can not save: %s", fs_error()); notify(msg); }
    }
    memcpy(url, save_url, WURL); memcpy(host, save_host, 64); memcpy(path, save_path, WURL);
    port = save_port; secure = save_secure; page_n = save_n;   /* страница в page цела: файл качали в DL_BIG */
    desk_redraw();
}

static void gbookmark(void)
{
    if (!memcmp(url, "about:", 6)) { notify("This page can not be bookmarked"); return; }
    static char folder[32];                             /* папка — как в прошлый раз */
    extern int desk_prompt_enter;
    desk_prompt_enter = 0;
    if (!desk_prompt("Bookmark folder (empty - no folder)", folder, 30) && !desk_prompt_enter) return;
    if (bookmark_add(url, title, folder)) notify("Added to bookmarks"); else notify("Can not save the bookmark");
    bb_loaded = 0;
}

static void gsave_page(void)
{
    char dir[FS_PATH_MAX], name[32], out[FS_PATH_MAX + 40], msg[80];
    (void)dir; (void)name; (void)out; (void)msg;
    gsave_full();                                   /* страница + картинки, стили и шрифты в папке рядом (webread.inc) */
}

static void gscroll(int d)
{
    int max = rich_h - gph;
    if (max < 0) max = 0;
    gtop += d * 16;
    if (gtop > max) gtop = max;
    if (gtop < 0) gtop = 0;
    desk_redraw();
}

static void gback(void)
{
    if (!nhist) return;
    if (nfwd == 8) { memmove(gfwd[0], gfwd[1], sizeof(gfwd[0]) * 7); nfwd--; }
    ksprintf(gfwd[nfwd++], "%.199s", url);
    char u[200];
    ksprintf(u, "%s", history[--nhist]);
    wc_mode = 1; gload(u, 0); wc_mode = 0;
}

static void gforward(void)
{
    if (!nfwd) return;
    char u[200];
    ksprintf(u, "%s", gfwd[--nfwd]);
    int keep = nfwd;
    wc_mode = 1; gload(u, 1); wc_mode = 0;          /* текущий — в "назад" */
    nfwd = keep;
}

static int url_put(char *out, int n, int max, const char *v);
static void ggo(void)
{
    char u[220];
    gtyping = 0;
    if (!gaddr[0]) return;
    int has_dot = 0, has_space = 0;
    for (const char *p = gaddr; *p; p++) { if (*p == '.' || *p == ':' || *p == '/') has_dot = 1; if (*p == ' ') has_space = 1; }
    if (has_space || !has_dot) {                    /* не адрес — ищем в DuckDuckGo */
        ksprintf(u, "https://html.duckduckgo.com/html/?q=");
        int n = url_put(u, strlen(u), 199, gaddr);
        u[n] = 0;
        gload(u, 1);
        return;
    }
    if (starts_ci(gaddr, "http://") || starts_ci(gaddr, "https://") || starts_ci(gaddr, "about:") || starts_ci(gaddr, "file://")) ksprintf(u, "%s", gaddr);
    else if (gaddr[0] == '/') ksprintf(u, "file://%s", gaddr);      /* путь на диске: /Downloads/art.html */
    else ksprintf(u, "http://%s", gaddr);
    u[199] = 0;
    if (starts_ci(u, "file://") && gopen_local(u)) { desk_redraw(); return; }
    if (is_video_url(u) && !starts_ci(u, "file://")) { video_open_url(u); return; }   /* ролик — смотреть, не скачивая */
    if (is_download(u) && !starts_ci(u, "file://")) gdownload(u);           /* адрес файла — скачать */
    else gload(u, 1);
}

static void form_submit(int button);
/* Значение — в адрес: пробел -> "+", русские буквы -> %D0%9F..., прочее -> %XX */
static int url_put(char *out, int n, int max, const char *v)
{
    static const char hx[] = "0123456789ABCDEF";
    for (const u8 *p = (const u8 *)v; *p && n < max - 7; p++) {
        if (letter_key(*p)) {
            int cp = code_to_cp(*p);
            u8 b1 = 0xC0 | (cp >> 6), b2 = 0x80 | (cp & 0x3F);
            out[n++] = '%'; out[n++] = hx[b1 >> 4]; out[n++] = hx[b1 & 15];
            out[n++] = '%'; out[n++] = hx[b2 >> 4]; out[n++] = hx[b2 & 15];
        } else if (*p == ' ') out[n++] = '+';
        else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~') out[n++] = *p;
        else { out[n++] = '%'; out[n++] = hx[*p >> 4]; out[n++] = hx[*p & 15]; }
    }
    out[n] = 0;
    return n;
}

static void form_submit(int button)
{
    { int ui, pi = button < nfields ? pw_fields(fields[button].form, &ui) : -1;   /* (4.1) вход на сайт: сохранить пароль? */
      if (pi >= 0 && fields[pi].value[0] && host[0]) {
          char u[64], pw[64], q[120];
          const char *nu = ui >= 0 ? fields[ui].value : "";
          if (!pw_find(host, u, pw) || strcmp(u, nu) || strcmp(pw, fields[pi].value)) {
              ksprintf(q, "%s %s?", T("Save the password for"), host);
              if (desk_confirm(q)) { pw_store(host, nu, fields[pi].value); notify("Password saved"); }
          }
          memset(pw, 0, sizeof pw);
      } }
    int r = js2(5, button, js_url, 0);                 /* (3.6) onsubmit: скрипт может сделать всё сам */
    if (r & 4) { js_nav = 0; js2_after(r, 1); return; }
    int f = fields[button].form;
    if (f < 0 || f >= nforms) return;
    static char q[1024];
    int n = 0;
    for (int i = 0; i < nfields; i++) {
        if (fields[i].form != f || !fields[i].name[0]) continue;
        if (fields[i].type == 3 && i != button) continue;    /* из кнопок — только нажатая */
        if (n) q[n++] = '&';
        n = url_put(q, n, 900, fields[i].name);
        q[n++] = '=';
        n = url_put(q, n, 1000, fields[i].value);
    }
    q[n] = 0;
    char act[200], next[200];
    if (forms[f].action[0]) resolve(forms[f].action, act);
    else ksprintf(act, "%s", url);                      /* без action — на эту же страницу */
    if (forms[f].post) {
        http_post = q;
        gload(act, 1);
        http_post = 0;
    } else {
        int has_q = 0;
        for (const char *c = act; *c; c++) if (*c == '?') has_q = 1;
        int al = strlen(act);
        if (al + n + 2 >= (int)sizeof(next)) { notify("The form is too long"); return; }
        ksprintf(next, "%s%c%s", act, has_q ? '&' : '?', q);
        gload(next, 1);
    }
}

/* ------------------------------------------------------------
   Картинки страницы на весь экран: I (или щелчок по картинке).
   Стрелки — следующая / предыдущая, S — сохранить в Downloads,
   Esc — назад к странице.
   ------------------------------------------------------------ */
#define GAL_FILE ((u8 *)0xC00000)           /* скачанный файл: до 4 МБ (память больших загрузок) */
#define GAL_PIX  ((u16 *)0x1000000)         /* готовые точки: до 1024 x 768 */
static void gdownload(const char *u);
static void gallery(int k)
{
    if (!gal_n) { notify("No pictures on this page"); return; }
    if (k < 0 || k >= gal_n) k = 0;
    char su[WURL], sh[64], sp[WURL];
    int sport = port, ssec = secure, scert = tls_cert_ok;
    memcpy(su, url, WURL); memcpy(sh, host, 64); memcpy(sp, path, WURL);
    for (;;) {
        char full[200];
        resolve(gal_src[k], full);
        int W = SCREEN_W, H = SCREEN_H, w = 0, h = 0;
        const char *e = "";
        gfx_rect(0, 0, W, H, BLACK);
        gfx_text(8, H / 2, T("Loading the picture..."), WHITE);
        gfx_show();
        dl_into = DL_BIG;
        int n = download(full, 0, 0);
        dl_into = 0;
        memcpy(url, su, WURL); memcpy(host, sh, 64); memcpy(path, sp, WURL);
        port = sport; secure = ssec;
        int ok = n > 0 && n <= 0x400000 && picture_decode(GAL_FILE, n, GAL_PIX, W, H - 14, &w, &h, &e);
        gfx_rect(0, 0, W, H, BLACK);
        if (ok) {                                   /* маленькую — увеличить (во сколько раз влезет) */
            int z = W / w < (H - 14) / h ? W / w : (H - 14) / h;
            if (z < 1) z = 1;
            if (z > 6) z = 6;
            int ox = (W - w * z) / 2, oy = (H - 14 - h * z) / 2;
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) gfx_rect(ox + i * z, oy + j * z, z, z, GAL_PIX[j * w + i]);
        } else gfx_text(8, H / 2, n > 0x400000 ? T("The picture is too big (more than 4 MB)") : T("Can not show this picture"), LIGHTRED);
        char s[120];
        const char *b = gal_src[k];
        for (const char *q = gal_src[k]; *q; q++) if (*q == '/') b = q + 1;
        ksprintf(s, "%d / %d  %s", k + 1, gal_n, b);
        s[W / 8 - 34 > 10 ? W / 8 - 34 : 10] = 0;
        gfx_rect(0, H - 13, W, 13, DARKGRAY);
        gfx_text(4, H - 11, s, WHITE);
        const char *hint = T("<- -> pictures  S save  W wallpaper  Esc back");
        gfx_text(W - gfx_tw(hint) - 4, H - 11, hint, YELLOW);
        gfx_show();
        while (!key_ready()) sleep_ms(20);          /* ждём сами: иначе стол перерисовал бы экран */
        int key = getkey();
        if (key == KEY_ESC || key == 'q' || key == 'Q') break;
        if ((key == KEY_RIGHT || key == ' ' || key == KEY_PGDN) && k < gal_n - 1) k++;
        else if ((key == KEY_LEFT || key == KEY_PGUP) && k > 0) k--;
        else if (key == 's' || key == 'S') { gdownload(full); }
        else if (key == 'w' || key == 'W') { gdl_wall = 1; gdownload(full); gdl_wall = 0; break; }   /* в обои */
    }
    tls_cert_ok = scert;
    desk_redraw();
}
static int gal_index(const char *src)
{
    for (int i = 0; i < gal_n; i++) if (!strcmp(gal_src[i], src)) return i;
    return 0;
}

/* Ссылки в результатах поиска ведут через "duckduckgo.com/l/?uddg=АДРЕС" — сразу на АДРЕС */
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void unwrap_redirect(char *u)
{
    const char *p = u;
    while (*p && memcmp(p, "uddg=", 5)) p++;
    int ddg = 0;
    for (const char *q = u; *q; q++) if (starts_ci(q, "duckduckgo.com/l/")) ddg = 1;
    if (!*p || !ddg) return;
    char out[200];
    int n = 0;
    for (p += 5; *p && *p != '&' && n < 199; p++) {
        if (*p == '%' && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) { out[n++] = (char)(hexv(p[1]) * 16 + hexv(p[2])); p += 2; }
        else out[n++] = *p == '+' ? ' ' : *p;
    }
    out[n] = 0;
    if (n > 8) ksprintf(u, "%s", out);
}

/* Мышь над страницей: ссылка под указателем подчёркивается, её адрес — в строке состояния */
void webw_hover(int x, int y)
{
    int link = 0;
    if (y >= gpy && x < gwidth - 12) { int hit = rich_hit(x - 2, y - gpy + gtop); if (hit > 0 && hit <= nlinks) link = hit; }
    if (link != ghover) { ghover = link; rich_hover = link; desk_redraw(); }
}

void webw_click(int x, int y)
{
    if ((web_mem_lent || web_reload) && web_take_back()) { desk_redraw(); return; }
    int w = gwidth;
    if (y >= 16 && y < 29) {                        /* полоска вкладок */
        int i = (x - 2) / 96, in = (x - 2) % 96;
        if (i < ntabs) { if (in >= 84) tab_close(i); else if (i != cur_tab) tab_switch(i); }
        else if (i == ntabs && in < 14) tab_new();
        desk_redraw();
        return;
    }
    if (gtyping && nsug && x >= 116 && y >= 15 && y < 17 + nsug * 13) {     /* щелчок по подсказке */
        int i = (y - 17) / 13;
        if (i < 0) i = 0;
        if (i < nsug) { ksprintf(gaddr, "%s", sug_url[i]); nsug = 0; ggo(); }
        desk_redraw();
        return;
    }
    if (y < 16) {
        if (x >= 2 && x < 16) gback();
        else if (x >= 18 && x < 32) gforward();
        else if (x >= 34 && x < 48) { char u[200]; ksprintf(u, "%.199s", url); wc_mode = 2; gload(u, 0); wc_mode = 0; }
        else if (x >= 50 && x < 64) gload("about:start", 1);
        else if (x >= 66 && x < 80) gbookmark();
        else if (x >= 82 && x < 96) gload("about:bookmarks", 1);
        else if (x >= 98 && x < 112) gload("about:history", 1);
        else if (x >= w - 32) { if (gtyping) ggo(); }
        else if (x >= 116 && gtyping) gtyping = 1;          /* второй щелчок — снять выделение, дописать адрес */
        else if (x >= 116) { gtyping = 2;                   /* (4.5) 2 — адрес выделен весь: первая же буква его заменит */
            ksprintf(gaddr, "%s", strcmp(url, "about:start") ? url : ""); sug_load(); }
        desk_redraw();
        return;
    }
    gtyping = 0;
    if (nbb && y >= 29 && y < 43) {                  /* (4.1) панель закладок */
        for (int i = 0; i < nbb; i++) { int bw, bx = bb_x(i, &bw); if (x >= bx && x < bx + bw) { static char u[200]; ksprintf(u, "%s", bb_url[i]); gload(u, 1); break; } }
        desk_redraw();
        return;
    }
    if (x >= w - 12) { gscroll(y - gpy < gph / 2 ? -(grows - 1) : grows - 1); return; }    /* полоса прокрутки */
    if (ov_on && x - 2 >= ov_x && x - 2 < ov_x + ov_w && y - gpy >= ov_y && y - gpy < ov_y + ov_h) { video_click(x - 2 - ov_x, y - gpy - ov_y); desk_redraw(); return; }   /* (4.4) видео поверх страницы */
    if (yt_embed_page() && !video_inline_mse_on()) { yt_play(); desk_redraw(); return; }
    int hit = rich_hit(x - 2, y - gpy + gtop);
    if (hit < 0) { gallery(gal_index(imgs[-hit - 1].src)); return; }       /* щелчок по картинке на странице */
    for (int i = 0; hit > 0 && i < ri_n; i++) {                            /* экран видео на странице */
        struct item *it = &ritems[i];
        int py = y - gpy + gtop, px = x - 2;
        if (it->type != IT_VID || it->link != hit || px < it->x || px >= it->x + it->w || py < it->y || py >= it->y + it->h) continue;
        char next[200];
        resolve(links[hit - 1], next);
        if (video_inline_is(links[hit - 1]) == 2) video_click(px - it->x, py - it->y);   /* уже играет: пауза, перемотка, во весь экран */
        else video_open_inline(next, links[hit - 1]);
        desk_redraw();
        return;
    }
    int link = hit;
    if (link >= 1 && link <= nlinks && link_img[link - 1] >= 2 && link_img[link - 1] <= 3) {    /* поле или кнопка формы */
        int k = 0;
        for (const char *q = links[link - 1] + 6; *q >= '0' && *q <= '9'; q++) k = k * 10 + *q - '0';
        if (k < nfields) {
            if (link_img[link - 1] == 2) {              /* поле: набрать значение */
                char v[64];
                ksprintf(v, "%s", fields[k].value);
                if (desk_prompt(fields[k].name[0] ? fields[k].name : "Text", v, 60)) {
                    ksprintf(fields[k].value, "%s", v);
                    js_nav = 0; js2_after(js2(4, k, js_url, 0), 1);
                    int keep = gtop;
                    gui = 1; render_page(); gui = 0;
                    gtop = keep;
                }
            } else form_submit(k);                      /* кнопка: отправить */
        }
        desk_redraw();
        return;
    }
    if (link >= 1 && link <= nlinks && link_img[link - 1] == 4) {   /* переключатель: меню, details, флажок, onclick */
        int n = 0;
        for (const char *q = links[link - 1] + 4; *q >= '0' && *q <= '9'; q++) n = n * 10 + *q - '0';
        js_nav = 0;
        if (n > 0 && n < rn_n) rich_toggle(n);
        if (js_nav == 2) { gback(); desk_redraw(); return; }
        if (js_nav == 1) { char next[200]; resolve(js_url, next); gload(next, 1); desk_redraw(); return; }
        int keep = gtop;
        rich_relayout();
        gtop = keep;
        if (gtop > rich_h - gph) gtop = rich_h - gph > 0 ? rich_h - gph : 0;
        desk_redraw();
        return;
    }
    if (link >= 1 && link <= nlinks) {
        char next[200];
        if (!memcmp(url, "about:", 6)) ksprintf(next, "%s", links[link - 1]);
        else resolve(links[link - 1], next);
        unwrap_redirect(next);
        if (link_img[link - 1] == 1) { gallery(gal_index(links[link - 1])); return; }
        if (starts_ci(next, "file://") && gopen_local(next)) { desk_redraw(); return; }   /* файл с диска: картинка, звук... */   /* картинка — на весь экран */
        if ((link_img[link - 1] == 6 || is_video_url(next)) && !starts_ci(next, "file://")) { video_open_url(next); return; }   /* видео — смотреть по сети */
        if (link_img[link - 1] || is_download(next)) gdownload(next);   /* файл или картинка — сохранить в Downloads */
        else gload(next, 1);
    }
    desk_redraw();
}

/* Поиск на странице: Ctrl+F — спросить, N или Ctrl+G — дальше */
static char gfind[40];
static void gfind_next(void)
{
    int n = strlen(gfind);
    if (!n) return;
    int item, chr, from_i = 0, from_c = 0;
    if (ghit_l >= 0) { from_i = ghit_l; from_c = ghit_c + 1; }
    else for (int i = 0; i < ri_n; i++) if (ritems[i].y >= gtop) { from_i = i; break; }
    if (rich_find(gfind, from_i, from_c, &item, &chr) || rich_find(gfind, 0, 0, &item, &chr)) {
        ghit_l = item; ghit_c = chr; ghit_n = n;
        int y = ritems[item].y;
        if (y < gtop || y > gtop + gph - 24) { gtop = y - 40; if (gtop < 0) gtop = 0; }
        gstatus[0] = 0;
        return;
    }
    ghit_l = -1;
    ksprintf(gstatus, "Not found: %s", gfind);
}

int webw_key(int k)
{
    if ((web_mem_lent || web_reload) && web_take_back()) { desk_redraw(); return 1; }
    if (dt_on && !gtyping && dt_key(k)) return 1;
    if (!gtyping && (k == 'j' || k == 'J')) { dt_toggle(); return 1; }   /* (4.1) J — инструменты разработчика */
    if (!gtyping && k == 6) {                       /* Ctrl+F */
        if (desk_prompt("Find on the page", gfind, 38)) { ghit_l = -1; gfind_next(); }
        desk_redraw();
        return 1;
    }
    if (!gtyping && (k == 7 || k == 'n' || k == 'N') && gfind[0]) { gfind_next(); desk_redraw(); return 1; }
    if (!gtyping && (k == 20 || k == 't' || k == 'T')) { tab_new(); desk_redraw(); return 1; }        /* Ctrl+T — новая вкладка */
    if (!gtyping && (k == 'f' || k == 'F') && nfields) {   /* F — заполнить первую форму с клавиатуры и отправить */
        int f = -1, btn = -1;
        for (int i = 0; i < nfields; i++) if (fields[i].type != 2) { f = fields[i].form; break; }
        for (int i = 0; i < nfields; i++) {
            if (fields[i].form != f) continue;
            if (fields[i].type == 3) { if (btn < 0) btn = i; continue; }
            if (fields[i].type == 2) continue;
            char v[64];
            ksprintf(v, "%s", fields[i].value);
            if (!desk_prompt(fields[i].name[0] ? fields[i].name : "Text", v, 60)) { desk_redraw(); return 1; }
            ksprintf(fields[i].value, "%s", v);
        }
        if (btn < 0) { for (int i = 0; i < nfields; i++) if (fields[i].form == f) { btn = i; break; } }
        if (btn >= 0) form_submit(btn);
        desk_redraw();
        return 1;
    }
    if (!gtyping && (k == 23 || k == 'w' || k == 'W')) { tab_close(cur_tab); desk_redraw(); return 1; }   /* Ctrl+W — закрыть */
    if (!gtyping && k == '\t' && ntabs > 1) { tab_switch((cur_tab + 1) % ntabs); desk_redraw(); return 1; } /* Tab — следующая */
    if (gtyping) {
        int l = strlen(gaddr);
        if (k == '\n') { if (gsel >= 0 && gsel < nsug) ksprintf(gaddr, "%s", sug_url[gsel]); nsug = 0; ggo(); }
        else if (k == KEY_DOWN) { if (nsug) gsel = gsel + 1 < nsug ? gsel + 1 : 0; }
        else if (k == KEY_UP) { if (nsug) gsel = gsel > 0 ? gsel - 1 : nsug - 1; }
        else if (k == 1) gtyping = 2;                       /* Ctrl+A — выделить всё */
        else if (k == KEY_RIGHT || k == KEY_END) gtyping = 1;
        else if (k == '\b') { if (gtyping == 2) gaddr[0] = 0; else if (l) gaddr[l - 1] = 0; gtyping = 1; sug_update(); }
        else if (((k >= ' ' && k < 127) || letter_key(k)) && (l < 120 || gtyping == 2)) { if (gtyping == 2) l = 0; gtyping = 1; gaddr[l] = k; gaddr[l + 1] = 0; sug_update(); }
        else return 0;
        desk_redraw();
        return 1;
    }
    if (!gtyping && !dt_on && (k == ' ' || k == 'k' || k == 'K') && (ov_on || (yt_embed_page() && !video_inline_mse_on()))) {   /* (4.4) плеер YouTube: пуск / пауза */
        if (ov_on) video_key(' '); else yt_play();
        desk_redraw();
        return 1;
    }
    if (!gtyping && !dt_on && yt_embed_page()) {          /* (4.4) плеер YouTube: C — субтитры, Q — качество, P — картинка в картинке */
        if (k == 'c' || k == 'C') { yt_cc = !yt_cc; yt_cc_ok = 0; yt_cap[0] = 0; if (ov_on) yt_captions(); notify(yt_cc ? "Subtitles on" : "Subtitles off"); desk_redraw(); return 1; }
        if (k == 'q' || k == 'Q') {
            static const char *const qs[4] = { "Quality: auto", "Quality: 360p", "Quality: 480p (Video window)", "Quality: 720p (Video window)" };
            yt_q = (yt_q + 1) % 4; if (ov_on) yt_quality(); else yt_q_done = 0;
            notify(qs[yt_q]); desk_redraw(); return 1;
        }
        if ((k == 'p' || k == 'P' || k == 'f' || k == 'F' || k == KEY_LEFT || k == KEY_RIGHT) && ov_on) { video_key(k); desk_redraw(); return 1; }
    }
    if (!gtyping && (k == 'k' || k == 'K')) {          /* K — пуск / пауза видео на странице (первое видимое) */
        int best = -1;
        for (int i = 0; i < ri_n; i++) {
            if (ritems[i].type != IT_VID || !ritems[i].link || ritems[i].link > nlinks) continue;
            if (best < 0 || (ritems[i].y + ritems[i].h > gtop && ritems[best].y + ritems[best].h <= gtop)) best = i;
            if (ritems[i].y >= gtop) break;
        }
        if (best >= 0) {
            const char *key = links[ritems[best].link - 1];
            if (gtop > ritems[best].y || ritems[best].y + ritems[best].h > gtop + gph) { gtop = ritems[best].y - 8; if (gtop < 0) gtop = 0; }   /* видео — на экран */
            if (video_inline_is(key) == 2) video_key(' ');
            else { char next[200]; resolve(key, next); video_open_inline(next, key); }
            desk_redraw();
            return 1;
        }
    }
    if (k == 'g' || k == 'G' || k == 12) { gtyping = 1; gaddr[0] = 0; sug_load(); desk_redraw(); return 1; }   /* 12 — Ctrl+L */
    if (k == 'b' || k == 'B' || k == '\b') { gback(); return 1; }
    if (k == KEY_RIGHT) { gforward(); return 1; }
    if (k == 'i' || k == 'I') { gallery(0); return 1; }
    if (k == 'z' || k == 'Z') {                     /* крупнее / мельче */
        gzoom = !gzoom;
        gcols = 0;                                  /* разложить заново (в webw_draw) */
        desk_redraw();
        return 1;
    }
    if (k == 'r' || k == 'R') { char u[200]; ksprintf(u, "%.199s", url); wc_mode = 2; gload(u, 0); wc_mode = 0; return 1; }
    if (k == '*') { gbookmark(); return 1; }
    if (k == 'm' || k == 'M') { gload("about:bookmarks", 1); return 1; }
    if (k == 'h' || k == 'H') { gload("about:history", 1); return 1; }
    if (k == 's' || k == 'S') { gsave_page(); return 1; }
    if (k == 'v' || k == 'V') { greader_toggle(); return 1; }
    if (k == 'l' || k == 'L') { gtranslate_toggle(); return 1; }                   /* перевести страницу */
    if (k == 'k' || k == 'K') { gnight = !gnight; notify(gnight ? "Night mode: on (K - off)" : "Night mode: off"); desk_redraw(); return 1; }   /* ночной режим */                      /* режим чтения */
    if (k == 'd' || k == 'D') { gload("about:downloads", 1); return 1; }           /* загрузки */
    if (k == KEY_WHEEL_DOWN) { gscroll(3); return 1; }
    if (k == KEY_WHEEL_UP) { gscroll(-3); return 1; }
    if (k == KEY_PGDN || k == ' ') { gscroll(grows - 1); return 1; }
    if (k == KEY_PGUP) { gscroll(-(grows - 1)); return 1; }
    if (k == KEY_HOME) { gscroll(-100000); return 1; }
    if (k == KEY_END) { gscroll(100000); return 1; }
    return 0;
}
