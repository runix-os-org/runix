/* ============================================================
   ocr.c — текст с картинки (4.7, модуль). Без нейросетей и интернета:
   сравниваем каждую букву с буквами шрифта Runix.

   1. Точки -> «чернила» 0..255: фон — самый частый цвет, текст — что от
      него отличается (поэтому белое на тёмном тоже читается).
   2. Строки — по пустым рядам, места разрезов между буквами — по пустым
      и почти пустым столбцам (в мелком тексте буквы слипаются).
   3. Каждый кусок между разрезами растягиваем в клетку 16x16 и ищем самую
      похожую букву из трёх шрифтов (обычный, жирный, моноширинный).
      Высоту над строкой тоже сравниваем: «,» и «'», «с» и «С».
   4. Разрезов больше, чем букв («ы» — два куска), поэтому выбираем путь
      по строке с наименьшей общей ошибкой (динамическое программирование).
   5. Одинаковые на вид буквы (рус. «а» и лат. «a», «0» и «О») — по соседям.
   ============================================================ */
#include "runix.h"

#define G 16                                      /* клетка образца */
#define MAXC 700                                  /* разрезов в строке */
struct tmpl { u8 px[G * G]; u16 cp; short top, bot, lsb, rsb; u16 asp, rare; };   /* top, bot, поля — в 1/64 размера шрифта; asp = 64*ширина/высота */
#define TMAX 480
struct ocr {
    struct tmpl t[TMAX];
    u32 col[4096];                                /* чернил в столбце */
    u16 cut[MAXC], from[MAXC], pick[MAXC];
    u32 cost[MAXC];
    u8 gapy[MAXC];                                /* разрез — пустое место (а не тонкое) */
    u16 end[MAXC];                                /* где кончились чернила слева от разреза */
    u8 cell[G * G];
    struct { u16 cp, x0, x1; short lsb, rsb; } res[MAXC];
    u8 font[];                                    /* кэш шрифта */
};
#define FONT_ROOM 0x90000

static const char lat[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,:;!?-+=()/\"'%&*#@<>[]_$";
static int nt, npx;

/* кусок картинки -> клетка GxG (средняя яркость с долями точек) */
static void fit(const u8 *s, int stride, int w, int h, u8 *o)
{
    for (int j = 0; j < G; j++)
        for (int i = 0; i < G; i++) {
            int x0 = i * w * 16 / G, x1 = (i + 1) * w * 16 / G, y0 = j * h * 16 / G, y1 = (j + 1) * h * 16 / G;   /* в 1/16 точки */
            u32 sum = 0, area = 0;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            for (int y = y0 >> 4; y <= (y1 - 1) >> 4; y++) {
                int a = y * 16 > y0 ? y * 16 : y0, b = y * 16 + 16 < y1 ? y * 16 + 16 : y1;
                for (int x = x0 >> 4; x <= (x1 - 1) >> 4; x++) {
                    int c = x * 16 > x0 ? x * 16 : x0, d = x * 16 + 16 < x1 ? x * 16 + 16 : x1;
                    u32 k = (b - a) * (d - c);
                    sum += k * s[y * stride + x]; area += k;
                }
            }
            o[j * G + i] = sum / area;
        }
}

static void make_templates(struct ocr *O, const struct ttf_face *const *face, int px)
{
    struct ttf_cache c;
    if (npx == px && nt) return;
    npx = px; nt = 0;
    ttf_cache_init(&c, O->font, FONT_ROOM);
    for (int f = 0; f < 3; f++)
        for (int k = 0; k < (int)sizeof(lat) - 1 + 66 && nt < TMAX; k++) {
            int n = k - ((int)sizeof(lat) - 1), cp = n < 0 ? lat[k] : n == 64 ? 0x401 : n == 65 ? 0x451 : 0x410 + n;
            int gid = face[f] ? ttf_gid(face[f], cp) : 0;
            if (!gid || (f && k >= 62 && n < 0)) continue;                    /* знаки — только из обычного шрифта */
            const struct ttf_gent *g = ttf_glyph(&c, face[f], f, px, 256, cp);
            if (!g || !g->w) continue;
            const u8 *b = c.pool + g->off;
            int x0 = g->w, x1 = 0, y0 = g->h, y1 = 0;
            for (int y = 0; y < g->h; y++) for (int x = 0; x < g->w; x++) if (b[y * g->w + x] > 70) {
                if (x < x0) x0 = x;
                if (x >= x1) x1 = x + 1;
                if (y < y0) y0 = y;
                if (y >= y1) y1 = y + 1;
            }
            if (x1 <= x0) continue;
            struct tmpl *t = &O->t[nt++];
            fit(b + y0 * g->w + x0, g->w, x1 - x0, y1 - y0, t->px);
            t->cp = cp; t->top = (g->top + y0) * 64 / px; t->bot = (g->top + y1) * 64 / px; t->asp = (x1 - x0) * 64 / (y1 - y0);
            t->rare = 0;                                      /* редкие знаки — только если похоже намного больше */
            for (const char *q = "[]<>_@$*&%#='\""; *q; q++) if (*q == cp) t->rare = 2500;
            t->lsb = (g->left + x0) * 64 / px; t->rsb = ttf_adv64(face[f], px, gid) / px - (g->left + x1) * 64 / px;
        }
}

/* самая похожая буква для куска [x0,x1) строки; base — линия букв. Ответ — ошибка, *best — образец */
static u32 match(struct ocr *O, const u8 *img, int w, int y0, int y1, int x0, int x1, int base, int px, int *best)
{
    int a = y1, b = y0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (img[y * w + x] > 80) { if (y < a) a = y; if (y >= b) b = y + 1; }
    *best = -1;
    if (b <= a) return 1 << 20;
    int bw = x1 - x0, bh = b - a, asp = bw * 64 / bh, top = (a - base) * 64 / px, bot = (b - base) * 64 / px;
    u32 m = 1 << 20;
    fit(img + a * w + x0, w, bw, bh, O->cell);
    for (int i = 0; i < nt; i++) {
        const struct tmpl *t = &O->t[i];
        int dt = top - t->top, db = bot - t->bot, r = asp > t->asp ? asp * 64 / (t->asp + 1) : t->asp * 64 / (asp + 1);
        if (dt < 0) dt = -dt;
        if (db < 0) db = -db;
        if (dt > 22 || db > 22 || (r > 150 && bw > 2 && bh > 2)) continue;
        u32 e = (dt + db) * 170 + (r > 72 ? (r - 72) * 45 : 0) + t->rare;
        for (int k = 0; k < G * G && e < m; k++) { int d = O->cell[k] - t->px[k]; e += (d * d) >> 8; }
        if (e < m) { m = e; *best = i; }
    }
    return m;
}

static const char hl[] = "ABCEHKMOPTXaceopxyu3";
static const u16 hr[] = { 0x410, 0x412, 0x421, 0x415, 0x41D, 0x41A, 0x41C, 0x41E, 0x420, 0x422, 0x425, 0x430, 0x441, 0x435, 0x43E, 0x440, 0x445, 0x443, 0x438, 0x417 };
static int twin(int cp, int to_ru)
{
    for (int i = 0; i < (int)sizeof(hl) - 1; i++) {
        if (to_ru && cp == hl[i] && hl[i] != 'u' && hl[i] != '3') return hr[i];
        if (!to_ru && cp == hr[i] && hl[i] != 'u' && hl[i] != '3') return hl[i];
    }
    return 0;
}
static int is_ru(int c) { return c >= 0x401; }
static int is_lat(int c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }
static int is_dig(int c) { return c >= '0' && c <= '9'; }

/* слово out[a..b): все буквы — одного алфавита; 0 и О, 3 и З, l и I — по соседям. prev — алфавит прошлого слова */
static int fix_word(u16 *o, int a, int b, int prev)
{
    int ru = 0, la = 0, dg = 0;
    for (int i = a; i < b; i++) {
        if (is_dig(o[i])) dg++;
        else if (is_ru(o[i]) && !twin(o[i], 0)) ru++;
        else if (is_lat(o[i]) && !twin(o[i], 1) && o[i] != 'l' && o[i] != 'I') la++;
    }
    int let = 0;
    for (int i = a; i < b; i++) if (is_ru(o[i]) || is_lat(o[i])) let++;
    int want = ru > la ? 1 : la > ru ? 0 : prev;
    for (int i = a; i < b; i++) {
        int c = o[i], l = i > a ? o[i - 1] : 0, r = i + 1 < b ? o[i + 1] : 0;
        int nd = (is_dig(l) || is_dig(r)) && dg >= let - 1;
        if ((c == 'O' || c == 0x41E || c == 'o' || c == 0x43E) && nd) { o[i] = '0'; continue; }
        if (c == 0x417 && nd) { o[i] = '3'; continue; }
        if ((c == 'l' || c == 'I' || c == '|' || c == 'j' || c == ']' || c == '[') && nd) { o[i] = '1'; continue; }
        if (c == '0' && let > dg) c = i > a && !(l >= 0x410 && l <= 0x42F) && !(l >= 'A' && l <= 'Z') ? 'o' : 'O';
        else if (c == '3' && want && let > dg) c = 0x417;
        else if (c == 'I' && i > a && ((l >= 'a' && l <= 'z') || (r >= 'a' && r <= 'z'))) c = 'l';
        else if (c == 'l' && !want && (i == a) && (b == a + 1 || (r >= 'A' && r <= 'Z'))) c = 'I';
        int t = want ? twin(c, 1) : twin(c, 0);
        o[i] = t ? t : c;
        if (want && ru && c == 'u') o[i] = 0x438;
    }
    /* высота «с» и «С», «о» и «О» почти не различима в мелком тексте: заглавная внутри строчного слова — строчная */
    for (int i = a + 1; i < b; i++) {
        int c = o[i], l = o[i - 1], sm = (l >= 'a' && l <= 'z') || (l >= 0x430 && l <= 0x451);
        if (!sm) continue;
        if (c == 'C' || c == 'O' || c == 'S' || c == 'V' || c == 'W' || c == 'X' || c == 'Z') o[i] = c + 32;
        else if (c >= 0x410 && c <= 0x42F) o[i] = c + 32;
    }
    return ru || la ? want : prev;
}

/* строка y0..y1 -> O->res; ответ — сколько букв, *err — средняя ошибка */
static int read_line(struct ocr *O, const u8 *img, int w, int y0, int y1, int base, int px, u32 *err)
{
    int n = 0, open = 0, min_w = px / 8 < 1 ? 1 : px / 8;
    u32 thin = px * 45;                                    /* столбец почти без чернил: тут буквы, может быть, слиплись */
    for (int x = 0; x < w; x++) { u32 s = 0; for (int y = y0; y < y1; y++) { int v = img[y * w + x]; if (v > 50) s += v; } O->col[x] = s; }
    int xs = 0, xe = w;
    while (xs < w && O->col[xs] < 90) xs++;
    while (xe > xs && O->col[xe - 1] < 90) xe--;
    if (xe <= xs) return 0;
    O->cut[0] = xs; O->gapy[0] = 1; O->end[0] = xs; n = 1; open = 1;
    for (int x = xs + 1; x < xe && n < MAXC - 1; x++) {
        if (O->col[x] < 90) {
            int e = x;
            while (x < xe && O->col[x] < 90) x++;
            O->end[n] = e; O->cut[n] = x; O->gapy[n++] = 1;
        } else if (x - O->cut[n - 1] >= min_w && O->col[x] < thin && O->col[x] <= O->col[x - 1] && O->col[x] < O->col[x + 1 < xe ? x + 1 : x] + 1) {
            O->end[n] = x; O->cut[n] = x; O->gapy[n++] = 0;       /* тонкое место: режем, столбец достаётся правой букве */
        }
    }
    (void)open;
    O->end[n] = xe; O->cut[n] = xe; O->gapy[n] = 1;
    O->cost[0] = 0;
    for (int j = 1; j <= n; j++) {
        O->cost[j] = 0xFFFFFFFF; O->from[j] = j - 1; O->pick[j] = 0xFFFF;
        for (int i = j - 1; i >= 0 && j - i <= 8; i--) {
            int wd = O->end[j] - O->cut[i], hole = 0, bt;
            if (wd > px * 5 / 4) break;
            for (int k = i + 1; k < j; k++) if (O->cut[k] - O->end[k] > hole) hole = O->cut[k] - O->end[k];
            if (hole > px / 5 + 1) break;
            if (wd < 1 || O->cost[i] == 0xFFFFFFFF) continue;
            u32 e = match(O, img, w, y0, y1, O->cut[i], O->end[j], base, px, &bt);
            u32 c = O->cost[i] + (e >> 4) * (wd + px / 6) / px * 4 + 260 + (O->gapy[j] ? 0 : 90);
            if (c < O->cost[j]) { O->cost[j] = c; O->from[j] = i; O->pick[j] = bt < 0 ? 0xFFFF : bt; }
        }
    }
    *err = O->cost[n] / (u32)((xe - xs) * 8 / px + 1);
    int k = 0;
    for (int j = n; j > 0; j = O->from[j]) k++;
    int all = k;
    for (int j = n; j > 0; j = O->from[j]) {
        int t = O->pick[j]; k--;
        O->res[k].cp = t == 0xFFFF ? '?' : O->t[t].cp; O->res[k].x0 = O->cut[O->from[j]]; O->res[k].x1 = O->end[j];
        O->res[k].lsb = t == 0xFFFF ? 4 : O->t[t].lsb; O->res[k].rsb = t == 0xFFFF ? 4 : O->t[t].rsb;
    }
    return all;
}

/* img: яркость w x h (портится); out — символы Юникода, строки через \n. mem — память OCR_MEM. Ответ — длина */
int ocr_run(u8 *img, int w, int h, u16 *out, int max, u8 *mem, const struct ttf_face *const *face)
{
    struct ocr *O = (struct ocr *)mem;
    static u32 hist[256];
    int bg = 0, far = 1, n = 0, prev = lang_is_ru();
    if (w > 4096 || w < 3 || h < 5) return 0;
    nt = npx = 0;
    memset(hist, 0, sizeof(hist));
    for (int i = 0; i < w * h; i++) hist[img[i]]++;
    for (int i = 0; i < 256; i++) if (hist[i] > hist[bg]) bg = i;
    u32 left = w * h / 200 + 2;                               /* цвет букв: самый далёкий от фона, кроме редких точек */
    for (int d = 255; d > 0; d--) { u32 k = (bg + d < 256 ? hist[bg + d] : 0) + (bg - d >= 0 ? hist[bg - d] : 0); if (k >= left) { far = d; break; } left -= k; }
    if (far < 25) return 0;
    for (int i = 0; i < w * h; i++) { int d = img[i] - bg; if (d < 0) d = -d; d = d * 255 / far; img[i] = d > 255 ? 255 : d; }
    for (int y = 0; y < h; ) {
        #define ROW(yy) ({ u32 s_ = 0; const u8 *p_ = img + (yy) * w; for (int x_ = 0; x_ < w; x_++) if (p_[x_] > 80) s_++; s_; })
        if (ROW(y) == 0) { y++; continue; }
        int y0 = y, holes = 0, e;
        for (e = y; y < h; y++) {                             /* строка: до пустого ряда; точка над i/ё и черта могут отстоять на ряд-два */
            if (ROW(y)) { e = y + 1; holes = 0; }
            else if (++holes > (e - y0 < 5 ? 2 : (e - y0) / 9)) break;
        }
        if (e - y0 < 5 || ROW((y0 + e) / 2) > (u32)w * 9 / 10) continue;       /* черта, рамка */
        /* линия букв: ряд, под которым чернил резко меньше */
        int base = e, drop = 0;
        for (int yy = y0 + (e - y0) / 2; yy < e; yy++) { int a = ROW(yy), b = yy + 1 < e ? (int)ROW(yy + 1) : 0; if (a - b > drop) { drop = a - b; base = yy + 1; } }
        int up = base - y0, bestn = 0, bpx = 0;
        u32 be = 0xFFFFFFFF;
        static const u8 div[4] = { 47, 58, 36, 52 };             /* высота самой высокой буквы в 1/64 размера: заглавная, Ё и Й, строчная, б */
        for (int v = 0; v < 4; v++) {
            int px = (up * 64 + div[v] / 2) / div[v];
            u32 er;
            if (px < 7) px = 7;
            if (px > 120) px = 120;
            make_templates(O, face, px);
            int k = read_line(O, img, w, y0, e, base, px, &er);
            if (k && er < be) { be = er; bpx = px; bestn = k; }
        }
        if (!bestn) continue;
        u32 er;
        make_templates(O, face, bpx);
        bestn = read_line(O, img, w, y0, e, base, bpx, &er);
        int ws = n;
        for (int i = 0; i < bestn && n < max - 3; i++) {
            if (i) {
                int gap = (O->res[i].x0 - O->res[i - 1].x1) * 64 / bpx - (O->res[i].lsb + O->res[i - 1].rsb);
                if (gap > 9) { prev = fix_word(out, ws, n, prev); out[n++] = ' '; ws = n; }
            }
            out[n++] = O->res[i].cp;
        }
        prev = fix_word(out, ws, n, prev);
        out[n++] = '\n';
    }
    return n;
}
u32 ocr_mem(void) { return sizeof(struct ocr) + FONT_ROOM; }

/* a: ширина кадра, x, y, w, h (настоящие точки). Кадр редактора снимков -> текст в буфер обмена; 1 — что-то прочитали */
long ocr_screen(const int *a)
{
    const u16 *p = SHOT_FRAME;
    u8 *img = (u8 *)0xC00000, *mem = (u8 *)0x1000000;            /* большая рабочая память 12..28 МБ */
    u16 *out = (u16 *)(mem + 0x300000);
    static const struct ttf_face *face[3];
    static char msg[90];
    int w = a[3], h = a[4], z = w < 1300 && h < 700 ? 2 : 1;      /* мелкий экранный текст — вдвое крупнее, со сглаживанием */
    for (int i = 0; i < 3; i++) face[i] = sysfont_face(i);
    if (!face[0] || w < 8 || h < 8) { notify("No text found here"); return 0; }
    notify("Reading the text..."); desk_redraw(); desk_flush();
    for (int y = 0; y < h * z; y++)
        for (int x = 0; x < w * z; x++) {
            int l = 0;
            for (int k = 0; k < z * z; k++) {                      /* z = 2: среднее четырёх соседей */
                int sx = (x + (k & 1)) / z, sy = (y + (k >> 1)) / z;
                if (sx >= w) sx = w - 1;
                if (sy >= h) sy = h - 1;
                u32 c = gfx_rgb(p[(a[2] + sy) * a[0] + a[1] + sx]);
                l += ((c >> 16 & 255) * 77 + (c >> 8 & 255) * 150 + (c & 255) * 29) >> 8;
            }
            img[y * w * z + x] = l / (z * z);
        }
    int n = ocr_run(img, w * z, h * z, out, 20000, mem, face);
    char *t = (char *)out;                                        /* символы Юникода -> наши буквы, на том же месте */
    for (int i = 0; i < n; i++) t[i] = (char)cp_to_code(out[i]);
    while (n && t[n - 1] <= ' ' && t[n - 1] >= 0) n--;
    if (n < 1) { notify("No text found here"); return 0; }
    clip_set(t, n);
    int k = 0;
    ksprintf(msg, "%s ", T("Text copied, Ctrl+V to paste:"));
    for (k = strlen(msg); k < 84 && n-- > 0; t++) msg[k++] = *t == '\n' ? ' ' : *t;
    msg[k] = 0;
    notify(msg);
    return 1;
}
