/* ============================================================
   apps2.c — (4.1) три окна в модуле ext2:
     "Слайды"  — презентации: текст слайдов слева, слайд справа, F5 — показ;
     "Код"     — среда для программ: редактор с подсветкой и строками,
                 F5 — запустить (.js — JavaScript, .sh — скрипт оболочки);
     "Шрифты"  — редактор шрифта 8x8: нарисуй свои буквы и включи их
                 во всём Runix.
   Ядро (desk.c) зовёт x2(60..75): открыть / нарисовать / щелчок / клавиша.
   ============================================================ */
#include "js.h"
int  ext2_op(int op, int n, char *buf, const char *s);
int  desk_has_window(int app);
int  cyr_index(int code);
const u8 *glyph8(u8 ch);
void utf8_to_codes(const char *in, char *out, int max);
extern int sysfont_mono;
extern int apps2_esc;                               /* desk.c: 1 — Esc нужен окну (показ слайдов) */
extern u8 *user_font8;                              /* gfx.c: свой шрифт 8x8 (0 — обычный) */

/* ---------- общее: кнопки и путь в папке пользователя ---------- */
struct btn { int x, y, w, h, id; };
static struct btn bt[3][12];
static int nbt[3];
static void button(int a, int x, int y, int w, const char *t, int id, int ox, int oy)
{
    gfx_rrect(ox + x, oy + y, w, 16, 3, rgb_color(225, 228, 235));
    gfx_frame(ox + x, oy + y, w, 16, rgb_color(150, 155, 170));
    gfx_text_fit(ox + x + 2, oy + y + 4, t, BLACK, w - 4, 1);
    if (nbt[a] < 12) { struct btn *b = &bt[a][nbt[a]++]; b->x = x; b->y = y; b->w = w; b->h = 16; b->id = id; }
}
static int hit(int a, int x, int y)
{
    for (int i = 0; i < nbt[a]; i++) { struct btn *b = &bt[a][i]; if (x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h) return b->id; }
    return 0;
}
static void home_path(char *out, const char *name)
{
    if (name[0] == '/') { ksprintf(out, "%s", name); return; }
    const char *n = user_name();
    if (n[0]) ksprintf(out, "/home/%s/%s", n, name); else ksprintf(out, "/%s", name);
}
static const char *base_name(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }
static int ends(const char *s, const char *e) { int a = strlen(s), b = strlen(e); return a >= b && !strcmp(s + a - b, e); }

/* ---------- редактор текста (для слайдов и кода) ---------- */
struct ed { char *t; int len, cap, cur, top, left, mod, rows; };
static int ls_(struct ed *e, int p) { while (p > 0 && e->t[p - 1] != '\n') p--; return p; }
static int le_(struct ed *e, int p) { while (p < e->len && e->t[p] != '\n') p++; return p; }
static int line_of(struct ed *e, int p) { int l = 0; for (int i = 0; i < p && i < e->len; i++) if (e->t[i] == '\n') l++; return l; }
static int pos_of_line(struct ed *e, int l) { int p = 0; while (l > 0 && p < e->len) { if (e->t[p] == '\n') l--; p++; } return p; }
static void ed_set(struct ed *e, const char *s, int n)
{
    if (n > e->cap - 1) n = e->cap - 1;
    memcpy(e->t, s, n); e->len = n; e->t[n] = 0; e->cur = e->top = e->left = e->mod = 0;
    for (int i = 0; i < e->len; i++) if (e->t[i] == '\r' || e->t[i] == 0) e->t[i] = e->t[i] == '\r' ? ' ' : ' ';
}
static void ed_ins(struct ed *e, const char *s, int n)
{
    if (e->len + n >= e->cap) return;
    memmove(e->t + e->cur + n, e->t + e->cur, e->len - e->cur);
    memcpy(e->t + e->cur, s, n); e->len += n; e->cur += n; e->t[e->len] = 0; e->mod = 1;
}
static void ed_del(struct ed *e, int p, int n)
{
    if (p < 0 || p + n > e->len) return;
    memmove(e->t + p, e->t + p + n, e->len - p - n); e->len -= n; e->t[e->len] = 0;
    if (e->cur > p) e->cur = e->cur > p + n ? e->cur - n : p;
    e->mod = 1;
}
static int ed_key(struct ed *e, int k)
{
    int base = k >= 0x90 && k <= 0x95 ? k & ~0x10 : k;
    int col = e->cur - ls_(e, e->cur);
    int page = e->rows > 2 ? e->rows - 1 : 1;
    switch (base) {
    case KEY_LEFT: if (e->cur > 0) e->cur--; return 1;
    case KEY_RIGHT: if (e->cur < e->len) e->cur++; return 1;
    case KEY_HOME: e->cur = ls_(e, e->cur); return 1;
    case KEY_END: e->cur = le_(e, e->cur); return 1;
    case KEY_UP: case KEY_PGUP: {
        int n = base == KEY_UP ? 1 : page, p = ls_(e, e->cur);
        while (n-- && p > 0) p = ls_(e, p - 1);
        int end = le_(e, p); e->cur = p + col < end ? p + col : end; return 1;
    }
    case KEY_DOWN: case KEY_PGDN: {
        int n = base == KEY_DOWN ? 1 : page, p = ls_(e, e->cur);
        while (n--) { int en = le_(e, p); if (en >= e->len) break; p = en + 1; }
        int end = le_(e, p); e->cur = p + col < end ? p + col : end; return 1;
    }
    case KEY_DELETE: if (e->cur < e->len) ed_del(e, e->cur, 1); return 1;
    }
    if (k == '\b') { if (e->cur > 0) ed_del(e, e->cur - 1, 1); return 1; }
    if (k == '\n') {                                    /* новая строка — с тем же отступом */
        char b[64]; int s = ls_(e, e->cur), i = 0;
        b[0] = '\n';
        while (i < 60 && s + i < e->cur && e->t[s + i] == ' ') { b[1 + i] = ' '; i++; }
        ed_ins(e, b, 1 + i); return 1;
    }
    if (k == '\t') { ed_ins(e, "    ", 4); return 1; }
    if ((k >= 32 && k < 127) || cyr_index(k) >= 0) { char c = (char)k; ed_ins(e, &c, 1); return 1; }
    return 0;
}

/* подсветка: 0 — обычный текст, 1 — слово языка, 2 — строка, 3 — комментарий, 4 — число */
static int kind_js;                                     /* 1 — JavaScript, 2 — скрипт оболочки, 3 — слайды */
static const char *kw_js[] = { "let", "const", "var", "function", "return", "if", "else", "for", "while", "do", "break", "continue",
    "new", "class", "this", "true", "false", "null", "undefined", "typeof", "of", "in", "switch", "case", "default", "try", "catch", "throw", "async", "await", 0 };
static const char *kw_sh[] = { "if", "then", "else", "fi", "for", "in", "do", "done", "while", "case", "esac", "echo", "read", "function", 0 };
static int is_w(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$'; }
static void colors(struct ed *e, int s, int en, u8 *k)
{
    int n = en - s, i = 0;
    for (int j = 0; j < n; j++) k[j] = 0;
    if (kind_js == 3) {                                 /* слайды: заголовок, пункты, разделитель */
        if (e->t[s] == '#') for (int j = 0; j < n; j++) k[j] = 1;
        else if (n >= 3 && !memcmp(e->t + s, "---", 3)) for (int j = 0; j < n; j++) k[j] = 3;
        else if (e->t[s] == '-' || e->t[s] == '*') k[0] = 4;
        else if (n > 3 && (!memcmp(e->t + s, "bg:", 3))) for (int j = 0; j < n; j++) k[j] = 2;
        return;
    }
    const char **kw = kind_js == 2 ? kw_sh : kw_js;
    while (i < n) {
        char c = e->t[s + i];
        if ((kind_js == 1 && c == '/' && i + 1 < n && e->t[s + i + 1] == '/') || (kind_js == 2 && c == '#')) { while (i < n) k[i++] = 3; break; }
        if (c == '"' || c == '\'' || c == '`') {
            k[i++] = 2;
            while (i < n && e->t[s + i] != c) { if (e->t[s + i] == '\\' && i + 1 < n) k[i++] = 2; k[i++] = 2; }
            if (i < n) k[i++] = 2;
            continue;
        }
        if (c >= '0' && c <= '9' && (i == 0 || !is_w(e->t[s + i - 1]))) { while (i < n && (is_w(e->t[s + i]) || e->t[s + i] == '.')) k[i++] = 4; continue; }
        if (is_w(c)) {
            int j = i; while (j < n && is_w(e->t[s + j])) j++;
            int w = 0;
            for (int q = 0; kw[q]; q++) if ((int)strlen(kw[q]) == j - i && !memcmp(kw[q], e->t + s + i, j - i)) w = 1;
            while (i < j) k[i++] = w;
            continue;
        }
        i++;
    }
}
static void ed_draw(struct ed *e, int x, int y, int w, int h, int nums, int dark)
{
    u16 bg = dark ? rgb_color(30, 32, 40) : WHITE, fg = dark ? rgb_color(220, 220, 220) : BLACK;
    u16 pal[5] = { fg, dark ? rgb_color(110, 170, 255) : BLUE, dark ? rgb_color(230, 170, 110) : rgb_color(170, 60, 20),
                   dark ? rgb_color(110, 190, 110) : rgb_color(30, 130, 30), dark ? rgb_color(220, 130, 220) : MAGENTA };
    gfx_rect(x, y, w, h, bg);
    int lh = 10, rows = h / lh, nw = nums ? 32 : 2;
    if (rows < 1) return;
    e->rows = rows;
    int cl = line_of(e, e->cur), col = e->cur - ls_(e, e->cur), cols = (w - nw - 4) / 8;
    if (cl < e->top) e->top = cl;
    if (cl >= e->top + rows) e->top = cl - rows + 1;
    if (col < e->left) e->left = col;
    if (cols > 4 && col >= e->left + cols) e->left = col - cols + 1;
    if (nums) gfx_rect(x, y, nw - 4, h, dark ? rgb_color(45, 48, 58) : rgb_color(235, 235, 240));
    int p = pos_of_line(e, e->top);
    sysfont_mono = 1;
    static u8 k[1024];
    for (int r = 0; r < rows; r++) {
        int ln = e->top + r;
        if (p > e->len || (p == e->len && ln > cl && r > 0 && (e->len == 0 || e->t[e->len - 1] != '\n'))) break;
        int en = le_(e, p);
        if (en - p > 1000) en = p + 1000;
        int yy = y + r * lh + 1;
        if (nums) { char t[8]; ksprintf(t, "%3d", ln + 1); gfx_text(x + 2, yy, t, ln == cl ? fg : LIGHTGRAY); }
        if (ln == cl) gfx_rect(x + nw - 2, yy - 1, w - nw + 2, lh, dark ? rgb_color(40, 44, 56) : rgb_color(245, 245, 225));
        colors(e, p, en, k);
        for (int i = e->left; i < en - p && i - e->left < cols; i++) gfx_char(x + nw + (i - e->left) * 8, yy, e->t[p + i], pal[k[i]]);
        if (ln == cl) { int cx = x + nw + (col - e->left) * 8; if (col >= e->left && col - e->left <= cols) gfx_rect(cx, yy - 1, 2, 10, dark ? WHITE : BLACK); }
        if (en >= e->len) break;
        p = en + 1;
    }
    sysfont_mono = 0;
}
static void ed_click(struct ed *e, int lx, int ly, int nums)
{
    int nw = nums ? 32 : 2, ln = e->top + ly / 10, col = e->left + (lx - nw + 4) / 8;
    if (col < 0) col = 0;
    int p = pos_of_line(e, ln), en = le_(e, p);
    e->cur = p + col < en ? p + col : en;
}

/* =================== "Слайды" =================== */
static char sl_text[32768], sl_path[FS_PATH_MAX];
static struct ed sl = { sl_text, 0, sizeof(sl_text), 0, 0, 0, 0, 10 };
static int sl_show, sl_cur, sl_split = 1;
static char sl_msg[60];
static const char *sl_sample =
    "# My presentation\nMade in Runix 4.1\n---\n# How to make slides\n- A line --- starts a new slide\n- # at the start - the title\n"
    "- A minus at the start - a point\n- bg: blue - the color of the slide\n- F5 - show, arrows - next, Esc - stop\n---\nbg: green\n# The end\nThank you!\n";
static int sl_count(void) { int n = 1; for (int p = 0; p < sl.len; p = le_(&sl, p) + 1) { if (!memcmp(sl.t + p, "---", 3)) n++; if (le_(&sl, p) >= sl.len) break; } return n; }
static int sl_start(int idx)                            /* где начинается слайд idx */
{
    int p = 0;
    while (idx > 0 && p < sl.len) { int en = le_(&sl, p); if (!memcmp(sl.t + p, "---", 3)) idx--; p = en + 1; }
    return p;
}
static int sl_of_cursor(void)
{
    int n = 0;
    for (int p = 0; p < sl.len && p <= sl.cur; ) { int en = le_(&sl, p); if (!memcmp(sl.t + p, "---", 3) && en < sl.cur) n++; p = en + 1; }
    return n;
}
static void big_text(int x, int y, const char *s, int n, u16 c, int sc, int maxw)
{
    for (int i = 0; i < n && (i + 1) * 8 * sc <= maxw; i++) {
        const u8 *g = vga_font16((u8)s[i]);
        for (int r = 0; r < 16; r++) {
            u8 b = g[r];
            if (!b) continue;
            for (int q = 0; q < 8; q++) if (b & (0x80 >> q)) gfx_rect(x + (i * 8 + q) * sc, y + r * sc, sc, sc, c);
        }
    }
}
static u16 sl_color(const char *s, int n, int *light)
{
    static const struct { const char *n; int r, g, b, l; } cs[] = {
        { "blue", 30, 60, 150, 0 }, { "black", 10, 10, 14, 0 }, { "white", 250, 250, 250, 1 }, { "green", 30, 120, 60, 0 },
        { "red", 170, 30, 40, 0 }, { "purple", 100, 40, 140, 0 }, { "orange", 230, 130, 30, 1 }, { "gray", 90, 95, 105, 0 },
        { "yellow", 245, 220, 80, 1 }, { "sky", 140, 200, 245, 1 } };
    while (n > 0 && *s == ' ') { s++; n--; }
    for (unsigned i = 0; i < sizeof(cs) / sizeof(cs[0]); i++)
        if ((int)strlen(cs[i].n) <= n && !memcmp(s, cs[i].n, strlen(cs[i].n))) { *light = cs[i].l; return rgb_color(cs[i].r, cs[i].g, cs[i].b); }
    *light = 0; return rgb_color(30, 60, 150);
}
static void sl_draw_slide(int idx, int x, int y, int w, int h)
{
    int p = sl_start(idx), light = 0;
    u16 bg = rgb_color(30, 60, 150);
    for (int q = p; q < sl.len; ) {                     /* цвет фона: строка bg: */
        int en = le_(&sl, q);
        if (!memcmp(sl.t + q, "---", 3)) break;
        if (en - q > 3 && !memcmp(sl.t + q, "bg:", 3)) bg = sl_color(sl.t + q + 3, en - q - 3, &light);
        q = en + 1;
    }
    gfx_rect(x, y, w, h, bg);
    u16 fg = light ? BLACK : WHITE, acc = light ? rgb_color(150, 40, 20) : YELLOW;
    int sc = h / 140; if (sc < 1) sc = 1;
    {                                                   /* самая длинная строка должна влезть */
        int mx = 1;
        for (int q = p; q < sl.len; ) {
            int en = le_(&sl, q);
            if (!memcmp(sl.t + q, "---", 3)) break;
            if (sl.t[q] != '#' && memcmp(sl.t + q, "bg:", 3) && en - q + 2 > mx) mx = en - q + 2;
            if (en >= sl.len) break;
            q = en + 1;
        }
        while (sc > 1 && mx * 8 * sc > w * 9 / 10) sc--;
    }
    int ty = y + h / 12;
    while (p < sl.len) {
        int en = le_(&sl, p), n = en - p;
        const char *s = sl.t + p;
        if (n >= 3 && !memcmp(s, "---", 3)) break;
        if (n >= 3 && !memcmp(s, "bg:", 3)) { p = en + 1; continue; }
        if (n > 0 && s[0] == '#') {
            while (n > 0 && (*s == '#' || *s == ' ')) { s++; n--; }
            int ts = sc * 2, tw = n * 8 * ts;
            while (ts > 1 && tw > w - 16) { ts--; tw = n * 8 * ts; }
            big_text(x + (tw < w - 16 ? (w - tw) / 2 : 8), ty, s, n, acc, ts, w - 16);
            ty += 16 * ts + 6 * sc;
            gfx_rect(x + w / 6, ty - 3 * sc, w * 2 / 3, sc > 1 ? 2 : 1, acc);
            ty += 4 * sc;
        } else if (n > 0 && (s[0] == '-' || s[0] == '*')) {
            s++; n--; while (n > 0 && *s == ' ') { s++; n--; }
            gfx_disc(x + w / 10, ty + 8 * sc, 3 * sc, acc);
            big_text(x + w / 10 + 10 * sc, ty, s, n, fg, sc, w - w / 10 - 14 * sc);
            ty += 18 * sc;
        } else if (n > 0) {
            int tw = n * 8 * sc;
            big_text(x + (tw < w - 16 ? (w - tw) / 2 : 8), ty, s, n, fg, sc, w - 16);
            ty += 18 * sc;
        } else ty += 8 * sc;
        if (ty > y + h - 16 * sc) break;
        if (en >= sl.len) break;
        p = en + 1;
    }
    char t[24]; ksprintf(t, "%d / %d", idx + 1, sl_count());
    gfx_text(x + w - 8 * strlen(t) - 6, y + h - 12, t, light ? DARKGRAY : LIGHTGRAY);
}
static void sl_draw(int x, int y, int w, int h)
{
    nbt[0] = 0;
    if (sl_show) { sl_draw_slide(sl_cur, x, y, w, h); return; }
    gfx_rect(x, y, w, h, rgb_color(240, 241, 245));
    button(0, 4, 3, 44, "New", 1, x, y);
    button(0, 52, 3, 44, "Open", 2, x, y);
    button(0, 100, 3, 44, "Save", 3, x, y);
    button(0, 148, 3, 88, "Show (F5)", 4, x, y);
    button(0, 240, 3, 68, "+ Slide", 5, x, y);
    gfx_text_fit(x + 316, y + 7, sl_msg[0] ? sl_msg : (sl_path[0] ? base_name(sl_path) : "new.slides"), sl.mod ? rgb_color(170, 60, 20) : DARKGRAY, w - 320, 0);
    int ew = w * 2 / 5, top = 22;
    kind_js = 3;
    ed_draw(&sl, x + 2, y + top, ew, h - top - 2, 0, 0);
    int px = x + ew + 8, pw = w - ew - 12, ph = pw * 3 / 4;
    if (ph > h - top - 22) { ph = h - top - 22; pw = ph * 4 / 3; }
    int cur = sl_of_cursor();
    gfx_rect(px + 3, y + top + 3, pw, ph, rgb_color(170, 170, 180));
    sl_draw_slide(cur, px, y + top, pw, ph);
    char t[48]; ksprintf(t, "%s %d / %d", T("Slide"), cur + 1, sl_count());
    gfx_text(px, y + top + ph + 6, t, DARKGRAY);
}
static void sl_save(void)
{
    if (!sl_path[0]) {
        char n[40] = "my.slides";
        if (!desk_prompt("Save as (file name)", n, 38)) return;
        if (!ends(n, ".slides")) { int l = strlen(n); if (l < 30) ksprintf(n + l, ".slides"); }
        home_path(sl_path, n);
    }
    if (fs_write_file(sl_path, sl.t, sl.len) >= 0) { sl.mod = 0; ksprintf(sl_msg, "%s", T("Saved")); }
    else ksprintf(sl_msg, "%s", T("Can not save"));
}
static void sl_open_file(const char *path)
{
    static char tmp[32768];
    int n = fs_read_file(path, tmp, sizeof(tmp) - 1);
    if (n < 0) { ksprintf(sl_msg, "%s", T("File not found")); return; }
    ed_set(&sl, tmp, n); ksprintf(sl_path, "%s", path); sl_msg[0] = 0;
}
static void sl_show_on(int on)
{
    if (sl_show == on) return;
    sl_show = on; apps2_esc = on;
    if (on) sl_cur = sl_of_cursor();
    desk_maximize_top();
}
static void sl_button(int id)
{
    sl_msg[0] = 0;
    if (id == 1) { ed_set(&sl, sl_sample, strlen(sl_sample)); sl_path[0] = 0; }
    if (id == 2) {
        char n[60] = "";
        if (desk_prompt("Open file (name or /path)", n, 58)) {
            char p[FS_PATH_MAX]; home_path(p, n);
            if (!ends(p, ".slides") && strlen(p) < FS_PATH_MAX - 8) { char q[FS_PATH_MAX]; ksprintf(q, "%s.slides", p); static char t1[8]; if (fs_read_file(q, t1, 4) >= 0) ksprintf(p, "%s", q); }
            sl_open_file(p);
        }
    }
    if (id == 3) sl_save();
    if (id == 4) sl_show_on(1);
    if (id == 5) { sl.cur = sl.len; if (sl.len && sl.t[sl.len - 1] != '\n') ed_ins(&sl, "\n", 1); ed_ins(&sl, "---\n# ", 6); }
}
static void sl_click(int x, int y)
{
    if (sl_show) { sl_cur++; if (sl_cur >= sl_count()) sl_show_on(0); desk_redraw(); return; }
    int id = hit(0, x, y);
    if (id) { sl_button(id); desk_redraw(); return; }
    if (y > 22) ed_click(&sl, x - 2, y - 22, 0);
    desk_redraw();
}
static int sl_key(int k)
{
    if (sl_show) {
        if (k == KEY_ESC) sl_show_on(0);
        else if (k == KEY_RIGHT || k == ' ' || k == '\n' || k == KEY_PGDN || k == KEY_DOWN) { if (sl_cur < sl_count() - 1) sl_cur++; else sl_show_on(0); }
        else if (k == KEY_LEFT || k == KEY_PGUP || k == KEY_UP || k == '\b') { if (sl_cur > 0) sl_cur--; }
        else if (k == KEY_HOME) sl_cur = 0;
        desk_redraw();
        return 1;
    }
    if (k == KEY_F5_APPS) { sl_show_on(1); desk_redraw(); return 1; }
    if (k == 19) { sl_save(); desk_redraw(); return 1; }
    if (k == 16) {                                  /* (4.1) Ctrl+P — печать: слайд на страницу */
        ksprintf(sl_msg, "%s", print_job(sl.t, sl.len, 2, sl_path[0] ? base_name(sl_path) : "new.slides") ? T("Printing - see the Printer window") : T("Not printed"));
        desk_redraw(); return 1;
    }
    if (ed_key(&sl, k)) { sl_msg[0] = 0; desk_redraw(); return 1; }
    return 0;
}

/* =================== "Код" =================== */
static char cd_text[65536], cd_path[FS_PATH_MAX], cd_out[8192], cd_msg[60];
static struct ed cd = { cd_text, 0, sizeof(cd_text), 0, 0, 0, 0, 10 };
static int cd_outn, cd_outtop;
static const char *cd_sample_js =
    "// JavaScript in Runix. F5 - run, Ctrl+S - save\n"
    "let name = \"Runix\";\n"
    "console.log(\"Hello, \" + name + \"!\");\n\n"
    "function square(n) {\n    return n * n;\n}\n"
    "for (let i = 1; i <= 5; i++) {\n    console.log(i + \" * \" + i + \" = \" + square(i));\n}\n";
static const char *cd_sample_sh =
    "# Runix shell script. F5 - run\n"
    "name=Runix\necho Hello, $name!\n"
    "n=1\nwhile [ $n -le 5 ]; do\n    echo $n\n    n=$((n + 1))\ndone\n";
static void out_add(const char *s)
{
    for (; *s && cd_outn < (int)sizeof(cd_out) - 2; s++) cd_out[cd_outn++] = *s;
    cd_out[cd_outn] = 0;
}
static void out_ch(char c) { char b[2] = { c, 0 }; out_add(b); }
static void out_klog(const char *t)
{
    if (memcmp(t, "js", 2)) return;
    char b[200];
    utf8_to_codes(t, b, sizeof(b));
    if (!memcmp(b, "js log: ", 8)) out_add(b + 8); else out_add(b);
    out_add("\n");
}
static int cd_kind(void) { return ends(cd_path, ".sh") ? 2 : 1; }
static void cd_save(int ask)
{
    if (!cd_path[0] || ask) {
        char n[40] = "hello.js";
        if (!desk_prompt("Save as (name.js or name.sh)", n, 38)) return;
        if (!ends(n, ".js") && !ends(n, ".sh")) { int l = strlen(n); if (l < 34) ksprintf(n + l, ".js"); }
        home_path(cd_path, n);
    }
    if (fs_write_file(cd_path, cd.t, cd.len) >= 0) { cd.mod = 0; ksprintf(cd_msg, "%s", T("Saved")); }
    else ksprintf(cd_msg, "%s", T("Can not save"));
}
static void cd_run(void)
{
    cd_outn = 0; cd_out[0] = 0; cd_outtop = 0;
    if (cd_kind() == 2) {                                   /* скрипт оболочки: сохранить и выполнить, вывод — сюда */
        if (!cd_path[0] || cd.mod) cd_save(0);
        if (!cd_path[0]) return;
        char line[FS_PATH_MAX + 8]; ksprintf(line, "sh %s", cd_path);
        void (*old)(char) = putch_capture;
        putch_capture = out_ch;
        shell_exec(line);
        putch_capture = old;
    } else {                                                /* JavaScript: движок браузера */
        if (desk_has_window(APP_BROWSER)) { out_add(T("Close the browser first: programs run in its JavaScript engine.")); out_add("\n"); return; }
        static char html[65536 + 128];
        ksprintf(html, "<html><body><script>\n");
        int n = strlen(html);
        if (cd.len > (int)sizeof(html) - 64) { out_add("Too big\n"); return; }
        memcpy(html + n, cd.t, cd.len); n += cd.len;
        ksprintf(html + n, "\n</script></body></html>");
        n += strlen(html + n);
        void (*old)(const char *) = klog_hook;
        klog_hook = out_klog;
        ext2_op(9, n, html, "about:code");
        klog_hook = old;
    }
    if (!cd_outn) out_add(T("(the program printed nothing)"));
}
static void cd_draw(int x, int y, int w, int h)
{
    nbt[1] = 0;
    gfx_rect(x, y, w, h, rgb_color(240, 241, 245));
    button(1, 4, 3, 40, "New", 1, x, y);
    button(1, 48, 3, 40, "Open", 2, x, y);
    button(1, 92, 3, 40, "Save", 3, x, y);
    button(1, 136, 3, 80, "Run (F5)", 4, x, y);
    button(1, 220, 3, 34, cd_kind() == 2 ? "sh" : "JS", 5, x, y);
    char t[80];
    ksprintf(t, "%s%s", cd_msg[0] ? cd_msg : (cd_path[0] ? base_name(cd_path) : T("new program")), cd.mod ? " *" : "");
    gfx_text_fit(x + 262, y + 7, t, DARKGRAY, w - 266, 0);
    int top = 22, oh = (h - top) / 3;
    kind_js = cd_kind();
    ed_draw(&cd, x + 2, y + top, w - 4, h - top - oh - 4, 1, 1);
    int oy = y + h - oh - 1;
    gfx_rect(x + 2, oy, w - 4, oh, BLACK);
    gfx_text(x + 6, oy + 2, T("Output:"), LIGHTGRAY);
    int lines = (oh - 14) / 10, ln = 0, p = 0;
    int total = 0; for (int i = 0; i < cd_outn; i++) if (cd_out[i] == '\n') total++;
    if (cd_outtop > total) cd_outtop = total;
    while (p < cd_outn && ln < cd_outtop) { if (cd_out[p] == '\n') ln++; p++; }
    for (int r = 0; r < lines && p < cd_outn; r++) {
        int e = p; while (e < cd_outn && cd_out[e] != '\n') e++;
        char b[160]; int n = e - p < 159 ? e - p : 159;
        memcpy(b, cd_out + p, n); b[n] = 0;
        int err = !memcmp(b, "js", 2) || !memcmp(b, "E:", 2) || !memcmp(b, "script:", 7);
        gfx_text_fit(x + 6, oy + 13 + r * 10, b, err ? LIGHTRED : LIGHTGREEN, w - 12, 0);
        p = e + 1;
    }
}
static void cd_button(int id)
{
    cd_msg[0] = 0;
    if (id == 1) { ed_set(&cd, cd_sample_js, strlen(cd_sample_js)); cd_path[0] = 0; cd_outn = 0; cd_out[0] = 0; }
    if (id == 2) {
        char n[60] = "";
        if (desk_prompt("Open file (name or /path)", n, 58)) {
            char p[FS_PATH_MAX]; home_path(p, n);
            static char tmp[65536];
            int k = fs_read_file(p, tmp, sizeof(tmp) - 1);
            if (k < 0) ksprintf(cd_msg, "%s", T("File not found"));
            else { ed_set(&cd, tmp, k); ksprintf(cd_path, "%s", p); }
        }
    }
    if (id == 3) cd_save(cd_path[0] == 0);
    if (id == 4) cd_run();
    if (id == 5) {                                          /* JS <-> sh: пример на другом языке */
        if (cd_kind() == 2) { ed_set(&cd, cd_sample_js, strlen(cd_sample_js)); cd_path[0] = 0; }
        else { ed_set(&cd, cd_sample_sh, strlen(cd_sample_sh)); home_path(cd_path, "hello.sh"); cd.mod = 1; }
    }
}
static void cd_click(int x, int y)
{
    int id = hit(1, x, y);
    if (id) { cd_button(id); desk_redraw(); return; }
    if (y > 22) ed_click(&cd, x - 2, y - 22, 1);
    desk_redraw();
}
static int cd_key(int k)
{
    if (k == KEY_F5_APPS) { cd_run(); desk_redraw(); return 1; }
    if (k == 19) { cd_save(0); desk_redraw(); return 1; }
    if (k == KEY_WHEEL_DOWN) { cd_outtop++; desk_redraw(); return 1; }
    if (k == KEY_WHEEL_UP) { if (cd_outtop > 0) cd_outtop--; desk_redraw(); return 1; }
    if (ed_key(&cd, k)) { cd_msg[0] = 0; desk_redraw(); return 1; }
    return 0;
}

/* =================== "Шрифты" =================== */
#define USER_FONT_MEM ((u8 *)0x6FAF000)                     /* 2 КБ (111.68 МБ): свой шрифт, когда он включён; нужно 128 МБ */
static u8 fnt[2048];
static int fn_ch = 'A', fn_paint = -1, fn_loaded, gx0, gy0, gcs, tx0, ty0;
static char fn_msg[60];
static void fn_default(int c) { memcpy(fnt + c * 8, glyph8((u8)c), 8); }
static void fn_load(void)
{
    char p[FS_PATH_MAX]; home_path(p, "myfont.r8f");
    if (fs_read_file(p, (char *)fnt, 2048) != 2048) for (int c = 0; c < 256; c++) fn_default(c);
    fn_loaded = 1;
}
static void fn_text(int x, int y, const char *s, u16 col, int sc)
{
    for (int i = 0; s[i]; i++)
        for (int r = 0; r < 8; r++) for (int q = 0; q < 8; q++)
            if (fnt[(u8)s[i] * 8 + r] & (0x80 >> q)) gfx_rect(x + (i * 8 + q) * sc, y + r * sc, sc, sc, col);
}
static int fn_w = 520, fn_h = 330;
static int cs_of(int w, int h) { int cs = (w - tx0 - 8) / 16, c2 = (h - 26 - 50) / 14; if (c2 < cs) cs = c2; if (cs > 18) cs = 18; if (cs < 10) cs = 10; return cs; }
static void fn_draw(int x, int y, int w, int h)
{
    if (!fn_loaded) fn_load();
    nbt[2] = 0;
    gfx_rect(x, y, w, h, rgb_color(240, 241, 245));
    button(2, 4, 3, 72, "Save", 1, x, y);
    button(2, 80, 3, 128, user_font8 ? "Use: ON" : "Use in Runix", 2, x, y);
    button(2, 212, 3, 112, "Normal font", 3, x, y);
    button(2, 328, 3, 108, "Clear letter", 4, x, y);
    button(2, 440, 3, 108, "Undo letter", 5, x, y);
    gcs = (h - 80) / 8; if (gcs > 24) gcs = 24; if (gcs < 8) gcs = 8;
    gx0 = 8; gy0 = 26;
    for (int r = 0; r < 8; r++) for (int q = 0; q < 8; q++) {
        int on = fnt[fn_ch * 8 + r] & (0x80 >> q);
        gfx_rect(x + gx0 + q * gcs, y + gy0 + r * gcs, gcs - 1, gcs - 1, on ? BLACK : WHITE);
    }
    gfx_frame(x + gx0 - 1, y + gy0 - 1, gcs * 8 + 1, gcs * 8 + 1, LIGHTGRAY);
    char t[40]; ksprintf(t, "%s: %c  (%d)", T("Letter"), fn_ch >= 32 ? fn_ch : '?', fn_ch);
    gfx_text(x + gx0, y + gy0 + gcs * 8 + 6, t, BLACK);
    tx0 = gx0 + gcs * 8 + 16; ty0 = 26;                   /* все 224 буквы: 14 рядов по 16 */
    int cs = cs_of(w, h);
    for (int c = 32; c < 256; c++) {
        int i = c - 32, cx = x + tx0 + (i % 16) * cs, cy = y + ty0 + (i / 16) * cs;
        if (c == fn_ch) gfx_rect(cx - 1, cy - 1, cs, cs, LIGHTBLUE);
        for (int r = 0; r < 8; r++) for (int q = 0; q < 8; q++)
            if (fnt[c * 8 + r] & (0x80 >> q)) gfx_pixel(cx + 1 + q, cy + 1 + r, BLACK);
    }
    int py = y + h - 40;
    gfx_rect(x + 4, py - 4, w - 8, 38, WHITE);
    fn_text(x + 8, py, "Runix 4.1: Hello, world! 0123456789", BLACK, 1);
    static char ru[40];
    if (!ru[0]) { int n = 0; for (int c = 0xA0; c <= 0xAF; c++) ru[n++] = (char)c; ru[n++] = ' '; for (int c = 0xDE; c <= 0xEF; c++) ru[n++] = (char)c; ru[n] = 0; }
    fn_text(x + 8, py + 10, ru, BLACK, 1);
    char one[2] = { (char)fn_ch, 0 }; char word[12];
    ksprintf(word, "%c%c%c", fn_ch, fn_ch, fn_ch);
    fn_text(x + w - 8 - 24 * 2 - 8, py + 2, word, BLUE, 2);
    (void)one;
    if (fn_msg[0]) gfx_text_fit(x + 8, py + 22, fn_msg, DARKGRAY, w - 16, 0);
}

static void fn_save(void)
{
    char p[FS_PATH_MAX]; home_path(p, "myfont.r8f");
    if (fs_write_file(p, fnt, 2048) >= 0) ksprintf(fn_msg, "%s %s", T("Saved:"), p); else ksprintf(fn_msg, "%s", T("Can not save"));
}
static void fn_pixel(int x, int y, int set)
{
    int q = (x - gx0) / gcs, r = (y - gy0) / gcs;
    if (x < gx0 || y < gy0 || q < 0 || q > 7 || r < 0 || r > 7) return;
    u8 *b = &fnt[fn_ch * 8 + r];
    int on = *b & (0x80 >> q);
    if (set < 0) set = !on;
    if (set) *b |= 0x80 >> q; else *b &= ~(0x80 >> q);
    fn_paint = set;
    if (user_font8) memcpy(USER_FONT_MEM, fnt, 2048);      /* шрифт включён — сразу видно везде */
}
static void fn_click(int x, int y)
{
    fn_msg[0] = 0;
    int id = hit(2, x, y);
    if (id == 1) fn_save();
    if (id == 2) {
        if (user_font8) { user_font8 = 0; fs_setting_set(SET_MYFONT, 0); }
        else if (1024 + BOOT_MEM_KB < 128 * 1024) ksprintf(fn_msg, "%s", T("Your own font needs 128 MB of memory"));
        else { fn_save(); memcpy(USER_FONT_MEM, fnt, 2048); user_font8 = USER_FONT_MEM; fs_setting_set(SET_MYFONT, 1); ksprintf(fn_msg, "%s", T("Your font is on in all of Runix")); }
    }
    if (id == 3) { user_font8 = 0; fs_setting_set(SET_MYFONT, 0); }
    if (id == 4) memset(fnt + fn_ch * 8, 0, 8);
    if (id == 5) fn_default(fn_ch);
    if (id) { if (user_font8) memcpy(USER_FONT_MEM, fnt, 2048); desk_redraw(); return; }
    fn_pixel(x, y, -1);
    int cs = cs_of(fn_w, fn_h);
    if (x >= tx0 && y >= ty0 && x < tx0 + 16 * cs && y < ty0 + 14 * cs) { int c = 32 + ((y - ty0) / cs) * 16 + (x - tx0) / cs; if (c < 256) fn_ch = c; }
    desk_redraw();
}
static void fn_drag(int x, int y) { if (fn_paint >= 0) { fn_pixel(x, y, fn_paint); desk_redraw(); } }
static int fn_key(int k)
{
    if (k == KEY_LEFT && fn_ch > 32) fn_ch--;
    else if (k == KEY_RIGHT && fn_ch < 255) fn_ch++;
    else if (k == KEY_UP && fn_ch >= 48) fn_ch -= 16;
    else if (k == KEY_DOWN && fn_ch < 240) fn_ch += 16;
    else if (k == 19) fn_save();
    else if ((k > 32 && k < 127) || cyr_index(k) >= 0) fn_ch = k;
    else return 0;
    desk_redraw();
    return 1;
}

int apps2_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 60: if (!sl.len && !sl_path[0]) ed_set(&sl, sl_sample, strlen(sl_sample)); sl_show = 0; apps2_esc = 0; return 1;
    case 61: sl_draw(p[0], p[1], p[2], p[3]); return 1;
    case 62: sl_click(p[0], p[1]); return 1;
    case 63: return sl_key(n);
    case 64: if (!cd.len && !cd_path[0]) ed_set(&cd, cd_sample_js, strlen(cd_sample_js)); return 1;
    case 65: cd_draw(p[0], p[1], p[2], p[3]); return 1;
    case 66: cd_click(p[0], p[1]); return 1;
    case 67: return cd_key(n);
    case 68: fn_loaded = 0; return 1;
    case 69: fn_w = p[2]; fn_h = p[3]; fn_draw(p[0], p[1], p[2], p[3]); return 1;
    case 70: fn_click(p[0], p[1]); return 1;
    case 71: return fn_key(n);
    case 72: fn_drag(p[0], p[1]); return 1;
    case 73: fn_paint = -1; return 1;
    case 74: if (buf) { if (ends(buf, ".slides")) sl_open_file(buf); else { static char tmp[65536]; int k = fs_read_file(buf, tmp, sizeof(tmp) - 1); if (k >= 0) { ed_set(&cd, tmp, k); ksprintf(cd_path, "%s", buf); } } } return 1;
    case 75: return sl_show;
    }
    return -1;
}
