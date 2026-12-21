/* ============================================================
   tr.c — (4.1) "Переводчик": русский <-> английский без интернета.

   Словарь — /sys/dict.rxz (пакет "dict" в Магазине; делает
   tools/dict/mkdict.py из FreeDict + частот слов). Внутри текст:
       #EN\n  слово<TAB>перевод1, перевод2\n ...  #RU\n ...
   строки отсортированы — ищем делением пополам. Русские буквы —
   кодами Runix (один байт), как печатает клавиатура.
   Переводим слово за словом: сначала фразы из 3 и 2 слов ("thank you",
   "как дела"), потом слово; нет слова — пробуем убрать окончание
   (cats -> cat, столы -> стол, говорила -> говорить).
   "-" в словаре — слово пропускаем (артикли, is/are).
   Язык — сам: есть русские буквы — переводим на английский.
   ============================================================ */
#ifndef TR_TEST
#include "js.h"
#endif

#if !defined(JS_HOST) || defined(TR_TEST)
#define DICT_MEM ((char *)0x9400000)        /* 1 МБ, свободно у модуля JavaScript */
#define DICT_MAX 0x100000
#define READ_BUF ((u8 *)0x1A00000)          /* временная память: сжатый файл */
#define MAXL 56000
#ifdef TR_TEST
static u32 line_at[MAXL];
#else
#define line_at ((u32 *)0x9FC8000)          /* 224 КБ: за кэшем плиток "Карт" (22 x 128 КБ с 0x9D00000), до 0xA000000 */
#endif
static int nen, nru, loaded;                /* строки: [0, nen) — английские, [nen, nen+nru) — русские */
static u8 up2low[256];
static char in[1200], out[2400], alts[200];
static int ru_in, win_w = 520, win_h = 330;

static void make_low(void)
{
    for (int c = 0; c < 256; c++) up2low[c] = c;
    for (int c = 'A'; c <= 'Z'; c++) up2low[c] = c + 32;
    int code[66];
    for (int i = 0; i < 66; i++) code[i] = -1;
    for (int c = 0; c < 256; c++) { int i = cyr_index(c); if (i >= 0) code[i] = c; }
    for (int i = 0; i < 33; i++) if (code[i] >= 0 && code[i + 33] >= 0) up2low[code[i]] = code[i + 33];
    if (code[39] >= 0 && code[38] >= 0) { up2low[code[39]] = code[38]; if (code[6] >= 0) up2low[code[6]] = code[38]; }   /* ё -> е */
}
static int is_cyr(int c) { return cyr_index(c) >= 0; }
static int is_up(int c) { return (c >= 'A' && c <= 'Z') || (cyr_index(c) >= 0 && cyr_index(c) < 33); }
static int to_up(int c)
{
    if (c >= 'a' && c <= 'z') return c - 32;
    for (int u = 0; u < 256; u++) if (u != c && up2low[u] == c && is_cyr(u) && cyr_index(u) < 33) return u;
    return c;
}

static int dict_load(void)
{
    if (loaded > 0) return 1;                           /* не было — поищем снова: могли поставить из Магазина */
    static const char *const where[] = { "/sys/dict.rxz", "/data/dict.rxz", "/usb/dict.rxz", "/mac/dict.rxz", 0 };
    make_low();
    loaded = -1;
    for (int i = 0; where[i]; i++) {
        int n = fs_read_file(where[i], READ_BUF, 0x600000);
        if (n < 12 || memcmp(READ_BUF, "RXZ1", 4)) continue;
        u32 sz = READ_BUF[4] | READ_BUF[5] << 8 | READ_BUF[6] << 16 | (u32)READ_BUF[7] << 24;
        if (sz >= DICT_MAX || inflate(READ_BUF + 10, n - 10, (u8 *)DICT_MEM, DICT_MAX) != (int)sz) continue;
        DICT_MEM[sz] = 0;
        int sec = 0;
        nen = nru = 0;
        for (u32 p = 0; p < sz && nen + nru < MAXL; ) {
            u32 e = p;
            while (e < sz && DICT_MEM[e] != '\n') e++;
            if (DICT_MEM[p] == '#') sec = DICT_MEM[p + 1] == 'R';
            else { line_at[nen + nru] = p; if (sec) nru++; else nen++; }
            p = e + 1;
        }
        loaded = nen > 0 && nru > 0 ? 1 : -1;
        if (loaded > 0) break;
    }
    return loaded > 0;
}

/* найти слово (маленькими буквами): перевод до конца строки или 0 */
static const char *find(int ru, const char *w)
{
    int lo = ru ? nen : 0, hi = ru ? nen + nru - 1 : nen - 1, wl = strlen(w);
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const u8 *l = (const u8 *)DICT_MEM + line_at[mid];
        int c = 0, k = 0;
        for (; k < wl; k++) { if (l[k] == '\t' || l[k] != (u8)w[k]) { c = l[k] == '\t' ? 1 : (int)(u8)w[k] - (int)l[k]; break; } }
        if (!c && k == wl) { if (l[k] == '\t') return (const char *)l + k + 1; c = -1; }
        if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    return 0;
}

static int ends(const char *w, int n, const char *e) { int l = strlen(e); return n > l + 1 && !memcmp(w + n - l, e, l); }
/* русское окончание по-кодам Runix: строку окончаний пишем кириллицей — переводим как текст */
static void ru_codes(const char *utf, char *o) { utf8_to_codes(utf, o, 10); }

static int fcut;                                 /* как нашли английское слово: 1 -s, 2 -ed, 3 -ing, 4 -er/-ly, 0 как есть */
/* слово с окончанием -> словарная форма */
static const char *find_form(int ru, const char *w, char *base)
{
    int n = strlen(w);
    const char *t = 0;
    if (!ru && n > 5 && (ends(w, n, "ed") || ends(w, n, "ing"))) {   /* opened -> open: сначала основа, но interesting — прилагательное */
        t = ends(w, n, "ing") ? find(0, w) : 0;
        if (t) { int l = 0; while (t[l] && t[l] != ',' && t[l] != '\n' && t[l] != ' ') l++;
                 char a[64]; int k = l < 63 ? l : 63; memcpy(a, t, k); a[k] = 0; int m = strlen(a);
                 char e2[8]; utf8_to_codes("ый", e2, 8); char e3[8]; utf8_to_codes("ий", e3, 8);
                 if (m > 3 && (!strcmp(a + m - 2, e2) || !strcmp(a + m - 2, e3))) { ksprintf_n(base, 64, "%s", w); return t; } }
        t = 0;
    }
    else {
        t = find(ru, w);
        if (t && (ru || cyr_index((u8)t[0]) < 0 || cyr_index((u8)t[0]) >= 33)) { ksprintf_n(base, 64, "%s", w); return t; }
    }
    const char *exact = t ? t : find(ru, w);           /* "Виндоуз" для windows — лучше окна; запасной */
    char b[140];
    if (n > 60) return 0;
    if (!ru) {
        static const char *const cut[][2] = { { "'s", "" }, { "ies", "y" }, { "ied", "y" }, { "ves", "f" }, { "es", "" }, { "s", "" },
                                             { "ing", "" }, { "ing", "e" }, { "ed", "e" }, { "ed", "" }, { "d", "" },
                                             { "est", "" }, { "er", "" }, { "ly", "" }, { 0, 0 } };
        for (int i = 0; cut[i][0]; i++)
            if (ends(w, n, cut[i][0]) && n - (int)strlen(cut[i][0]) >= 3) {
                int l = n - strlen(cut[i][0]);
                memcpy(b, w, l); ksprintf_n(b + l, 64, "%s", cut[i][1]);
                int kind = i == 0 ? 0 : i == 2 ? 2 : i < 6 ? 1 : i < 8 ? 3 : i < 11 ? 2 : 4;
                if ((t = find(0, b))) { ksprintf_n(base, 64, "%s", b); fcut = kind; return t; }
                if (l > 2 && b[l - 1] == b[l - 2] && !cut[i][1][0]) {   /* stopped -> stop */
                    b[l - 1] = 0;
                    if ((t = find(0, b))) { ksprintf_n(base, 64, "%s", b); fcut = kind; return t; }
                }
            }
        if (exact) ksprintf_n(base, 64, "%s", w);
        return exact;
    }
    static char end[80][10], lem[20][10];
    static int ready;
    static const char *const ends_u[] = { "ться", "тся", "ешься", "ется", "ются", "ался", "алась", "ались", "ого", "его", "ому", "ему",
        "ыми", "ими", "ами", "ями", "ешь", "ете", "ает", "яет", "ают", "яют", "ует", "ла", "ло", "ли", "ой", "ей", "ую", "юю", "ая", "яя",
        "ое", "ее", "ые", "ие", "ый", "ий", "ов", "ев", "ам", "ям", "ах", "ях", "ом", "ем", "ет", "ит", "ут", "ют", "ат", "ят", "ть",
        "л", "у", "ю", "а", "я", "о", "е", "ы", "и", "ь", "м", 0 };
    static const char *const lem_u[] = { "ть", "", "ться", "ой", "ый", "ий", "а", "я", "о", "е", "ь", "ти", "ить", "ать", "еть", "й", "ок", "ец", 0 };
    static int ne, nl;
    if (!ready) {
        for (ne = 0; ends_u[ne] && ne < 80; ne++) ru_codes(ends_u[ne], end[ne]);
        for (nl = 0; lem_u[nl] && nl < 20; nl++) ru_codes(lem_u[nl], lem[nl]);
        ready = 1;
    }
    {                                                   /* люблю -> любить, хожу -> ходить, плачу -> платить */
        static const char *const mut[][2] = { { "лю", "ить" }, { "жу", "дить" }, { "жу", "зить" }, { "чу", "тить" }, { "шу", "сить" }, { "щу", "стить" }, { 0, 0 } };
        for (int i = 0; mut[i][0]; i++) {
            char e[10], l2[10]; ru_codes(mut[i][0], e); ru_codes(mut[i][1], l2);
            int el = strlen(e);
            if (n - el < 2 || memcmp(w + n - el, e, el)) continue;
            memcpy(b, w, n - el);
            ksprintf_n(b + n - el, 64, "%s", l2);
            if ((t = find(1, b))) { ksprintf_n(base, 64, "%s", b); return t; }
        }
    }
    static char adje[24][10], verbe[24][10];
    static int na, nv;
    if (!nv) { static const char *const v_u[] = { "ет", "ит", "ут", "ют", "ат", "ят", "ешь", "ишь", "ем", "им", "ете", "ите", "л", "ла", "ло", "ли", "ает", "яет", "ают", "яют", "ует", 0 };
               for (nv = 0; v_u[nv]; nv++) ru_codes(v_u[nv], verbe[nv]); }
    if (!na) { static const char *const a_u[] = { "ая", "яя", "ое", "ее", "ые", "ие", "ую", "юю", "ого", "его", "ому", "ему", "ым", "ых", "ыми", "их", "ими", 0 };
               for (na = 0; a_u[na]; na++) ru_codes(a_u[na], adje[na]); }
    for (int i = 0; i < ne; i++) {
        int el = strlen(end[i]);
        if (n - el < 2 || memcmp(w + n - el, end[i], el)) continue;
        int adj = 0, verb = 0;
        for (int q = 0; q < na; q++) if (!strcmp(end[i], adje[q])) adj = 1;
        for (int q = 0; q < nv; q++) if (!strcmp(end[i], verbe[q])) verb = 1;
        for (int pass = adj || verb ? 0 : 1; pass < 2; pass++)
            for (int j = 0; j < nl; j++) {
                int isadj = j >= 3 && j <= 5;               /* "ой", "ый", "ий" */
                int isverb = j == 0 || j == 2 || (j >= 11 && j <= 14);   /* ть ться ти ить ать еть */
                if (pass == 0 && !(adj ? isadj : isverb)) continue;
                memcpy(b, w, n - el);
                ksprintf_n(b + n - el, 64, "%s", lem[j]);
                if ((t = find(1, b))) { ksprintf_n(base, 64, "%s", b); return t; }
            }
    }
    if (exact) ksprintf_n(base, 64, "%s", w);
    return exact;
}

static int word_ch(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '\'' || is_cyr(c); }

static void put(char **o, const char *s, int n, int cap)
{
    while (n-- > 0 && *s && *o < out + sizeof out - 2) {
        int c = (u8)*s++;
        if (cap) { c = to_up(c); cap = 0; }
        *(*o)++ = c;
    }
}

/* русское имя — латиницей */
static void translit(char **o, const char *s, int n)
{
    static const char *const lat[33] = { "a", "b", "v", "g", "d", "e", "yo", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
        "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "shch", "", "y", "", "e", "yu", "ya" };
    for (int i = 0; i < n; i++) {
        int c = (u8)s[i], x = cyr_index(c);
        if (x < 0) { put(o, s + i, 1, 0); continue; }
        const char *l = lat[x % 33];
        put(o, l, strlen(l), x < 33);
    }
}
#include "trgram.inc"

/* текст с переносом по словам; строки — в рамке */
static void wrap_text(int x, int y, int w, int h, const char *s, u16 col)
{
    char line[200];
    int n = 0, ly = y;
    for (const char *p = s; ; ) {
        const char *e = p;
        while (*e && *e != ' ' && *e != '\n') e++;
        char tmp[200];
        int wl = e - p < 180 ? e - p : 180;
        memcpy(tmp, line, n);
        int m = n;
        if (m && m < 190) tmp[m++] = ' ';
        memcpy(tmp + m, p, wl < 190 - m ? wl : 190 - m);
        m += wl < 190 - m ? wl : 190 - m;
        tmp[m] = 0;
        if (n && gfx_tw(tmp) > w) {                     /* не влезло — новая строка */
            line[n] = 0;
            if (ly + 10 <= y + h) gfx_text(x, ly, line, col);
            ly += 11; n = 0;
            memcpy(line, p, wl); n = wl;
        } else { memcpy(line, tmp, m); n = m; }
        if (*e == '\n' || !*e) {
            line[n] = 0;
            if (ly + 10 <= y + h) gfx_text(x, ly, line, col);
            ly += 11; n = 0;
            if (!*e) break;
        }
        p = e + 1;
    }
}

static void button(int x, int y, int w, const char *s, u16 c)
{
    gfx_rect(x, y, w, 14, c);
    gfx_text(x + (w - gfx_tw(s)) / 2, y + 3, s, WHITE);
}

static void tr_draw(int x, int y, int w, int h)
{
    win_w = w; win_h = h;
    gfx_rect(x, y, w, h, rgb_color(236, 240, 246));
    int half = (h - 40) / 2;
    gfx_text(x + 6, y + 4, ru_in || !in[0] ? T("Russian -> English (the language is detected by itself)") : T("English -> Russian (the language is detected by itself)"), DARKGRAY);
    gfx_rect(x + 4, y + 16, w - 8, half, WHITE);
    gfx_rect(x + 4, y + 16, w - 8, 1, DARKGRAY);
    if (in[0]) wrap_text(x + 8, y + 20, w - 16, half - 6, in, BLACK);
    else gfx_text(x + 8, y + 20, T("Type text here (or Ctrl+V)..."), DARKGRAY);
    if (!in[0]) gfx_text_fit(x + 8, y + 14 + half - 12, T("Dictionary: FreeDict / Wiktionary (CC BY-SA 3.0)"), DARKGRAY, w - 16, 0);
    int by = y + 18 + half;
    button(x + 4, by, 90, T("Copy"), BLUE);
    button(x + 98, by, 90, T("Swap"), BLUE);
    button(x + 192, by, 70, T("Clear"), RED);
    int oy = by + 18;
    gfx_rect(x + 4, oy, w - 8, h - (oy - y) - 4, rgb_color(250, 250, 236));
    if (loaded < 0 && in[0]) {
        wrap_text(x + 8, oy + 4, w - 16, 60, T("No dictionary. Install it: Store -> Dictionary (dict), or the command: ruinst install dict"), RED);
        return;
    }
    wrap_text(x + 8, oy + 4, w - 16, h - (oy - y) - (alts[0] ? 24 : 10), out, BLACK);
    if (alts[0]) {
        char a[240];
        ksprintf(a, "%s %s", T("Also:"), alts);
        gfx_text_fit(x + 8, y + h - 16, a, DARKGRAY, w - 16, 0);
    }
}

static int tr_key(int k)
{
    int n = strlen(in);
    if (k == '\b') { if (n) in[n - 1] = 0; }
    else if (k == '\n') { if (n < (int)sizeof in - 2) { in[n] = '\n'; in[n + 1] = 0; } }
    else if (k == 22) {                                 /* Ctrl+V */
        int l;
        const char *c = clip_text(&l);
        for (int i = 0; c && i < l && n < (int)sizeof in - 2; i++) in[n++] = c[i] == '\r' ? ' ' : c[i];
        in[n] = 0;
    }
    else if (k == 3) clip_set(out, strlen(out));      /* Ctrl+C — перевод */
    else if (k == 27) in[0] = 0;
    else if ((k >= 32 && k < 127) || is_cyr(k)) { if (n < (int)sizeof in - 2) { in[n] = k; in[n + 1] = 0; } }
    else return 0;
    translate();
    desk_redraw();
    return 1;
}

static void tr_click(int x, int y)
{
    int half = (win_h - 40) / 2, by = 18 + half;
    if (y >= by && y < by + 14) {
        if (x >= 4 && x < 94) { clip_set(out, strlen(out)); notify(T("The translation is copied")); }
        else if (x >= 98 && x < 188) { ksprintf_n(in, sizeof in, "%s", out); translate(); }
        else if (x >= 192 && x < 262) { in[0] = out[0] = alts[0] = 0; }
        desk_redraw();
    }
}

/* для Руни и терминала: перевести строку (коды Runix) -> out; 0 — нет словаря */
int tr_line(const char *s, char *res, int max)
{
    static char keep_in[sizeof in], keep_out[sizeof out], keep_alts[sizeof alts];   /* окно переводчика не трогаем */
    memcpy(keep_in, in, sizeof in); memcpy(keep_out, out, sizeof out); memcpy(keep_alts, alts, sizeof alts);
    int k_ru = ru_in;
    ksprintf_n(in, sizeof in, "%s", s);
    translate();
    int ok = loaded > 0;
    if (ok) ksprintf_n(res, max, "%s", out);
    memcpy(in, keep_in, sizeof in); memcpy(out, keep_out, sizeof out); memcpy(alts, keep_alts, sizeof alts);
    ru_in = k_ru;
    return ok;
}

int tr_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 84: dict_load(); return 1;
    case 85: tr_draw(p[0], p[1], p[2], p[3]); return 1;
    case 86: tr_click(p[0], p[1]); return 1;
    case 87: return tr_key(n);
    case 88: return tr_line(buf, buf, n);           /* терминал: translate ТЕКСТ */
    }
    return -1;
}
#else
int tr_op(int op, int n, char *buf) { (void)op; (void)n; (void)buf; return -1; }
#endif
