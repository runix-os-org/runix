/* ruinst: 1.1 | reader: read books - EPUB, FB2 and TXT, page by page, remembers where you stopped */
/* rxz */
/* ============================================================
   reader — (4.3) читалка книг: EPUB, FB2, TXT (как FBReader).

     reader КНИГА.epub | КНИГА.fb2 | КНИГА.txt

   Пробел, PgDn, стрелка вниз — дальше; b, PgUp, стрелка вверх — назад;
   Home — в начало; 1..9 — на 10%..90% книги; q или Esc — выйти.
   Где остановились — помнит (~/.reader), в следующий раз — оттуда же.

   EPUB — это zip: META-INF/container.xml -> .opf (список глав по
   порядку) -> главы XHTML. Сжатое распаковывает ядро (SYS_CRYPTO 8).
   FB2 — XML: <title>, <p>, кодировка UTF-8 или windows-1251.
   ============================================================ */
#include "srv.h"

#define SYS_CRYPTO 48
#define SYS_TERMSIZE 44
static u8 file[1024 * 1024];
static int fn;
static char text[1100 * 1024];                      /* книга текстом (UTF-8), абзацы — \n */
static int tn;
static u8 chap[512 * 1024];
static char book[150];

static int inflate_k(const u8 *src, int len, u8 *dst, int max)
{
    u32 a[10] = { (u32)src, (u32)len, (u32)dst, (u32)max, 0, 0, 0, 0, 0, 0 };
    return sys(SYS_CRYPTO, 8, (int)a, 0);
}
static u32 g16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 g32(const u8 *p) { return g16(p) | g16(p + 2) << 16; }

/* ---------- текст ---------- */
static int last_nl = 1;
static void tc(int c) { if (tn < (int)sizeof text - 8) { text[tn++] = (char)c; last_nl = c == '\n'; } }
static void tu(u32 cp)                               /* символ Юникода -> UTF-8 */
{
    if (cp == 0x2013 || cp == 0x2014 || cp == 0x2212) { tc('-'); return; }      /* знаков, которых нет в шрифте Runix, — похожие */
    if (cp == 0x2018 || cp == 0x2019) { tc('\''); return; }
    if (cp == 0x201C || cp == 0x201D || cp == 0x201E || cp == 0xAB || cp == 0xBB) { tc('"'); return; }
    if (cp == 0x2026) { tc('.'); tc('.'); tc('.'); return; }
    if (cp == 0xA0) { tc(' '); return; }
    if (cp < 0x80) tc(cp);
    else if (cp < 0x800) { tc(0xC0 | cp >> 6); tc(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { tc(0xE0 | cp >> 12); tc(0x80 | (cp >> 6 & 63)); tc(0x80 | (cp & 63)); }
}
static void para(void) { if (!last_nl) tc('\n'); }
static const unsigned short cp1251[64] = {                      /* 0x80..0xBF windows-1251 */
    0x402,0x403,0x201A,0x453,0x201E,0x2026,0x2020,0x2021,0x20AC,0x2030,0x409,0x2039,0x40A,0x40C,0x40B,0x40F,
    0x452,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x20,0x2122,0x459,0x203A,0x45A,0x45C,0x45B,0x45F,
    0xA0,0x40E,0x45E,0x408,0xA4,0x490,0xA6,0xA7,0x401,0xA9,0x404,0xAB,0xAC,0xAD,0xAE,0x407,
    0xB0,0xB1,0x406,0x456,0x491,0xB5,0xB6,0xB7,0x451,0x2116,0x454,0xBB,0x458,0x405,0x455,0x457 };
static int win1251;
static int tag_is(const char *t, int tl, const char *name)   /* <name ...> или </name> */
{
    int k = 0; if (t[0] == '/') k = 1;
    int nl = slen(name);
    if (tl - k < nl || sncase(t + k, name, nl)) return 0;
    char c = t[k + nl]; return c == 0 || c == ' ' || c == '>' || c == '/' || c == '\t' || c == '\n' || k + nl == tl;
}
/* HTML/XML -> текст: блоки — с новой строки, заголовки — отдельной строкой */
static void html_text(const u8 *h, int n, int fb2)
{
    int skip = 0;                                    /* внутри <head>, <script>, <style>, <binary> */
    for (int i = 0; i < n; ) {
        u8 c = h[i];
        if (c == '<') {
            int e = i + 1; while (e < n && h[e] != '>') e++;
            const char *t = (const char *)h + i + 1; int tl = e - i - 1;
            if (tl > 3 && !sncmp(t, "!--", 3)) { int k = i + 4; while (k + 2 < n && !(h[k] == '-' && h[k + 1] == '-' && h[k + 2] == '>')) k++; i = k + 3; continue; }
            int close = t[0] == '/';
            if (tag_is(t, tl, "head") || tag_is(t, tl, "script") || tag_is(t, tl, "style") || tag_is(t, tl, "binary")) skip = !close;
            else if (!skip) {
                if (tag_is(t, tl, "p") || tag_is(t, tl, "div") || tag_is(t, tl, "br") || tag_is(t, tl, "li") || tag_is(t, tl, "tr")
                    || tag_is(t, tl, "v") || tag_is(t, tl, "stanza") || tag_is(t, tl, "empty-line") || tag_is(t, tl, "subtitle")) para();
                else if (tag_is(t, tl, "h1") || tag_is(t, tl, "h2") || tag_is(t, tl, "h3") || tag_is(t, tl, "title") || tag_is(t, tl, "section")) {
                    para(); if (!close && !fb2) tc('\n');
                    if (fb2 && tag_is(t, tl, "title") && !close) tc('\n');
                }
                if (tag_is(t, tl, "empty-line")) tc('\n');
            }
            i = e + 1; continue;
        }
        if (skip) { i++; continue; }
        if (c == '&') {
            int e = i + 1; while (e < n && e - i < 10 && h[e] != ';') e++;
            const char *t = (const char *)h + i + 1; int tl = e - i - 1; u32 cp = 0;
            if (e < n && h[e] == ';') {
                if (t[0] == '#') { if (t[1] == 'x' || t[1] == 'X') for (int k = 2; k < tl; k++) cp = cp * 16 + (u32)hexv(t[k]); else for (int k = 1; k < tl; k++) cp = cp * 10 + (t[k] - '0'); }
                else if (!sncmp(t, "amp;", 4)) cp = '&'; else if (!sncmp(t, "lt;", 3)) cp = '<'; else if (!sncmp(t, "gt;", 3)) cp = '>';
                else if (!sncmp(t, "quot;", 5)) cp = '"'; else if (!sncmp(t, "apos;", 5)) cp = '\''; else if (!sncmp(t, "nbsp;", 5)) cp = ' ';
                else if (!sncmp(t, "mdash;", 6)) cp = 0x2014; else if (!sncmp(t, "ndash;", 6)) cp = 0x2013; else if (!sncmp(t, "laquo;", 6)) cp = 0xAB; else if (!sncmp(t, "raquo;", 6)) cp = 0xBB;
                else if (!sncmp(t, "hellip;", 7)) cp = 0x2026;
            }
            if (cp) { tu(cp); i = e + 1; continue; }
        }
        if (c == '\r' || c == '\n' || c == '\t') { if (!last_nl && tn && text[tn - 1] != ' ') tc(' '); i++; continue; }
        if (c == ' ' && (last_nl || (tn && text[tn - 1] == ' '))) { i++; continue; }
        if (win1251 && c >= 0x80) { tu(c >= 0xC0 ? 0x410 + (c - 0xC0) : cp1251[c - 0x80]); i++; continue; }
        if (c >= 0xE0 && c < 0xF0 && i + 2 < n) { tu((u32)(c & 15) << 12 | (u32)(h[i + 1] & 63) << 6 | (h[i + 2] & 63)); i += 3; continue; }   /* «—» и прочие — через tu() */
        if (c >= 0xC2 && c < 0xE0 && i + 1 < n) { tu((u32)(c & 31) << 6 | (h[i + 1] & 63)); i += 2; continue; }
        if (c >= 0xF0) { i += 4; continue; }
        tc(c); i++;
    }
    para();
}

/* ---------- EPUB (zip) ---------- */
static int zip_find(const char *name, int *len)       /* распаковать файл из zip в chap; длина или -1 */
{
    int eocd = -1;
    for (int i = fn - 22; i >= 0 && i > fn - 70000; i--) if (g32(file + i) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) return -1;
    u32 cd = g32(file + eocd + 16), cnt = g16(file + eocd + 10);
    int nl = slen(name);
    for (u32 k = 0, p = cd; k < cnt && p + 46 < (u32)fn; k++) {
        if (g32(file + p) != 0x02014b50) return -1;
        u32 meth = g16(file + p + 10), csz = g32(file + p + 20), usz = g32(file + p + 24);
        u32 fl = g16(file + p + 28), xl = g16(file + p + 30), cl = g16(file + p + 32), off = g32(file + p + 42);
        if ((int)fl == nl && !memcmp(file + p + 46, name, nl)) {
            if (off + 30 > (u32)fn) return -1;
            u32 d = off + 30 + g16(file + off + 26) + g16(file + off + 28);
            if (d + csz > (u32)fn || usz > sizeof chap) return -1;
            int got;
            if (meth == 0) { memcpy(chap, file + d, csz); got = csz; }
            else if (meth == 8) got = inflate_k(file + d, csz, chap, sizeof chap);
            else return -1;
            *len = got;
            return got;
        }
        p += 46 + fl + xl + cl;
    }
    return -1;
}
static const char *attr(const char *t, int tl, const char *name, char *o, int max)   /* значение name="..." в теге */
{
    int nl = slen(name); o[0] = 0;
    for (int i = 0; i + nl + 2 < tl; i++) if ((i == 0 || t[i - 1] == ' ' || t[i - 1] == '\n' || t[i - 1] == '\t') && !sncmp(t + i, name, nl) && t[i + nl] == '=' && (t[i + nl + 1] == '"' || t[i + nl + 1] == '\'')) {
        char q = t[i + nl + 1]; int k = 0, j = i + nl + 2;
        while (j < tl && t[j] != q && k < max - 1) o[k++] = t[j++];
        o[k] = 0; return o;
    }
    return 0;
}
static void url_dec(char *s) { char *o = s; for (char *p = s; *p; p++) { if (p[0] == '%' && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) { *o++ = (char)(hexv(p[1]) * 16 + hexv(p[2])); p += 2; } else *o++ = *p; } *o = 0; }
static int load_epub(void)
{
    int len;
    if (zip_find("META-INF/container.xml", &len) < 0) return 0;
    chap[len < (int)sizeof chap ? len : (int)sizeof chap - 1] = 0;
    char opf[200] = "";
    for (int i = 0; i < len; i++) if (chap[i] == '<' && !sncmp((char *)chap + i + 1, "rootfile ", 9)) { int e = i; while (e < len && chap[e] != '>') e++; attr((char *)chap + i, e - i, "full-path", opf, sizeof opf); break; }
    if (!opf[0]) return 0;
    char dir[200]; scpy(dir, opf, sizeof dir); { int l = slen(dir); while (l > 0 && dir[l - 1] != '/') l--; dir[l] = 0; }
    if (zip_find(opf, &len) < 0) return 0;
    static char o[200000]; if (len > (int)sizeof o - 1) len = sizeof o - 1; memcpy(o, chap, len); o[len] = 0;
    static char ids[400][48], hrefs[400][160]; int ni = 0;
    for (int i = 0; i < len && ni < 400; i++) if (o[i] == '<' && !sncmp(o + i + 1, "item ", 5)) {
        int e = i; while (e < len && o[e] != '>') e++;
        char mt[80]; attr(o + i, e - i, "media-type", mt, sizeof mt);
        if (!sncmp(mt, "application/xhtml+xml", 22) || !sncmp(mt, "text/html", 10)) { attr(o + i, e - i, "id", ids[ni], 48); attr(o + i, e - i, "href", hrefs[ni], 160); url_dec(hrefs[ni]); ni++; }
    }
    int chapters = 0;
    for (int i = 0; i < len; i++) if (o[i] == '<' && !sncmp(o + i + 1, "itemref ", 8)) {
        int e = i; while (e < len && o[e] != '>') e++;
        char id[48]; if (!attr(o + i, e - i, "idref", id, sizeof id)) continue;
        for (int k = 0; k < ni; k++) if (!sncmp(ids[k], id, 48)) {
            char full[360]; fmt(full, sizeof full, "%s%s", dir, hrefs[k]);
            int cl; if (zip_find(full, &cl) > 0) { html_text(chap, cl, 0); tc('\n'); chapters++; }
            break;
        }
    }
    return chapters > 0;
}
static int load_fb2(void)
{
    int n = fn; const u8 *h = file;
    char enc[32]; win1251 = 0;
    for (int i = 0; i < 200 && i < n; i++) if (h[i] == '?' && h[i + 1] == '>') { if (attr((const char *)h, i, "encoding", enc, sizeof enc) && !sncase(enc, "windows-1251", 12)) win1251 = 1; break; }
    int b = 0; for (int i = 0; i + 5 < n; i++) if (!sncmp((const char *)h + i, "<body", 5)) { b = i; break; }
    html_text(h + b, n - b, 1);
    return tn > 0;
}

/* ---------- показ ---------- */
static int cols = 80, rows = 25;
static int line_at[60000], nlines;                  /* начало каждой строки экрана в out8 */
static char *out8;                                   /* книга в буквах Runix */
static int layout_raw;                               /* .txt уже в буквах Runix: не перекодировать */
static void layout(void)
{
    if (!layout_raw) from_utf8(text, text, sizeof text);   /* на месте: из UTF-8 букв не больше */
    char *rx = text; out8 = rx;
    int w = cols - 2, n = slen(rx);
    nlines = 0;
    for (int i = 0; i < n && nlines < 60000; ) {
        line_at[nlines++] = i;
        int e = i, last_sp = -1;
        while (e < n && rx[e] != '\n' && e - i < w) { if (rx[e] == ' ') last_sp = e; e++; }
        if (e < n && rx[e] != '\n' && last_sp > i) e = last_sp + 1;
        i = e < n && rx[e] == '\n' ? e + 1 : e;
    }
}
static void show(int top)
{
    clear();
    color(15); { char t[200]; int pct = nlines ? (top * 100 / nlines) : 0; fmt(t, sizeof t, " %s  %d%%\n", book, pct); puts(t); }
    color(7);
    for (int r = 0; r < rows - 3 && top + r < nlines; r++) {
        int s = line_at[top + r], e = top + r + 1 < nlines ? line_at[top + r + 1] : slen(out8);
        char l[300]; int k = 0; puts(" ");
        for (int i = s; i < e && k < 298; i++) if (out8[i] != '\n') l[k++] = out8[i];
        l[k] = 0; puts(l); puts("\n");
    }
    color(8); puts(T(" Пробел — дальше, b — назад, 1..9 — %, q — выйти", " Space - next, b - back, 1..9 - %, q - quit")); color(7);
}
static char posf[96];
static int pos_get(void)
{
    static char b[8000]; int n = read_file(posf, b, sizeof b - 1); if (n <= 0) return 0; b[n] = 0;
    int bl = slen(book);
    for (char *p = b; *p; ) { char *e = p; while (*e && *e != '\n') e++; if (e - p > bl && p[bl] == '\t' && !sncmp(p, book, bl)) return hnum(p + bl + 1); p = *e ? e + 1 : e; }
    return 0;
}
static void pos_set(int off)
{
    static char b[8000], nb[8200]; int n = read_file(posf, b, sizeof b - 1); if (n < 0) n = 0; b[n] = 0;
    int bl = slen(book), m = 0;
    for (char *p = b; *p; ) { char *e = p; while (*e && *e != '\n') e++; if (!(e - p > bl && p[bl] == '\t' && !sncmp(p, book, bl)) && m + (e - p) + 2 < 7000) { memcpy(nb + m, p, e - p); m += e - p; nb[m++] = '\n'; } p = *e ? e + 1 : e; }
    m += fmt(nb + m, 200, "%s\t%d\n", book, off);
    write_file(posf, nb, m);
}

int main(const char *args)
{
    bss_clear();
    while (*args == ' ') args++;
    scpy(book, args, sizeof book);
    { int l = slen(book); while (l && book[l - 1] == ' ') book[--l] = 0; }
    if (!book[0]) { puts(T("reader КНИГА.epub|.fb2|.txt\n", "reader BOOK.epub|.fb2|.txt\n")); return 1; }
    int fd = f_open(book); if (fd < 0) { puts(T("Нет такой книги.\n", "No such book.\n")); return 1; }
    fn = f_read(fd, file, sizeof file); f_close(fd);
    if (fn <= 0) { puts(T("Не прочитать файл.\n", "Can not read the file.\n")); return 1; }
    if (fn == (int)sizeof file) puts(T("Книга большая: читаю первый 1 МБ.\n", "A big book: reading the first 1 MB.\n"));
    int ok;
    if (fn > 4 && file[0] == 'P' && file[1] == 'K') ok = load_epub();
    else if (ends(book, ".fb2") || (fn > 5 && file[0] == '<')) ok = load_fb2();
    else {                                           /* .txt: UTF-8 (знаки — через tu) или уже буквы Runix */
        int utf = 0; for (int i = 0; i + 1 < fn && i < 65536; i++) if (file[i] >= 0xC2 && file[i] <= 0xEF && (file[i + 1] & 0xC0) == 0x80) { utf = 1; break; }
        if (utf) for (int i = 0; i < fn; ) {
            u8 c = file[i];
            if (c >= 0xE0 && c < 0xF0 && i + 2 < fn) { tu((u32)(c & 15) << 12 | (u32)(file[i + 1] & 63) << 6 | (file[i + 2] & 63)); i += 3; }
            else if (c >= 0xC2 && c < 0xE0 && i + 1 < fn) { tu((u32)(c & 31) << 6 | (file[i + 1] & 63)); i += 2; }
            else { if (c != '\r') tc(c); i++; }
        }
        else { for (int i = 0; i < fn; i++) if (file[i] != '\r') tc(file[i]); text[tn] = 0; }
        ok = 1;
        if (!utf) { text[tn] = 0; layout_raw = 1; }
    }
    if (!ok || !tn) { puts(T("Не получилось разобрать книгу.\n", "Could not read this book.\n")); return 1; }
    text[tn] = 0;
    u32 ts = (u32)sys(SYS_TERMSIZE, 0, 0, 0);
    if ((ts & 0xFFFF) >= 30 && (ts >> 16) >= 10) { cols = ts & 0xFFFF; rows = ts >> 16; }
    layout();
    char u[16]; user_name(u); fmt(posf, sizeof posf, u[0] ? "/home/%s/.reader" : "/.reader", u);
    int off = pos_get(), top = 0;
    for (int i = 0; i < nlines; i++) if (line_at[i] <= off) top = i; else break;
    int page = rows - 3;
    if (sys(SYS_NET, 25, 0, 0) == 1 || in_bg()) {    /* из ssh / веб-консоли клавиш нет: просто текст (с места закладки), 200 строк */
        for (int r = 0; r < 200 && top + r < nlines; r++) {
            int s = line_at[top + r], e = top + r + 1 < nlines ? line_at[top + r + 1] : slen(out8);
            char l[300]; int k = 0;
            for (int i = s; i < e && k < 298; i++) if (out8[i] != '\n') l[k++] = out8[i];
            l[k] = 0; puts(l); puts("\n");
        }
        if (top + 200 < nlines) puts(T("... (дальше — в окне Runix: reader КНИГА)\n", "... (the rest - at the Runix screen: reader BOOK)\n"));
        return 0;
    }
    for (;;) {
        show(top);
        int k = getkey();
        if (!k || k == 'q' || k == 'Q' || k == 27) break;
        if (k == ' ' || k == 0x88 || k == 0x81 || k == '\n') { if (top + page < nlines) top += page; }
        else if (k == 'b' || k == 0x87 || k == 0x80) { top -= page; if (top < 0) top = 0; }
        else if (k == 0x84) top = 0;
        else if (k >= '1' && k <= '9') top = nlines * (k - '0') / 10;
    }
    pos_set(nlines ? line_at[top] : 0);
    clear();
    return 0;
}
