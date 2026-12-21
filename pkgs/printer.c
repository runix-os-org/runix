/* ruinst: 1.1 | Printer: print from Notepad, Sheet and Slides on a network printer (IPP) */
/* ============================================================
   printer — (4.1) печать на сетевой принтер. Пакет Магазина:
   ставится, только если нужен, и хранится сжатым (RXZ1).

   Делает PDF (страницы A4, шрифт /sys/font.ttf встроен — печатаются
   и русские буквы) и шлёт его принтеру по IPP (порт 631): так
   печатают Mac, Linux и Android, почти все сетевые принтеры его
   понимают.

     printer                  настройка: адрес принтера, пробная страница
     printer setup АДРЕС      запомнить принтер (192.168.1.50, имя, :порт/путь)
     printer ЗАДАНИЕ          напечатать (задание готовит Runix: Блокнот,
                              Таблица, Слайды, команда print)
     printer -pdf ВЫХОД ЗАДАНИЕ   не печатать, а сохранить PDF

   Задание — файл в UTF-8: первая строка "RUNIXPRINT вид имя",
   вид: text (текст, # заголовки), table (CSV), slides (--- между слайдами).
   ============================================================ */
#include "../prog/app.h"

#define TXT   ((unsigned char *)0x500000)       /* задание: до 512 КБ */
#define TXTMAX 0x80000
#define FONT  ((unsigned char *)0x580000)       /* шрифт: до 256 КБ */
#define FONTMAX 0x40000
#define PDF   ((unsigned char *)0x5C0000)       /* PDF: до 2 МБ */
#define PMAX  0x200000
#define REQ   ((unsigned char *)0x7C0000)       /* ответ принтера */

typedef unsigned char u8;
typedef unsigned int u32;

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static int spre(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }
static void mcpy(void *d, const void *s, int n) { for (int i = 0; i < n; i++) ((u8 *)d)[i] = ((const u8 *)s)[i]; }
static char *itoa_(int v, char *b)
{
    char t[12]; int n = 0, neg = v < 0; unsigned u = neg ? -v : v;
    do { t[n++] = '0' + u % 10; u /= 10; } while (u);
    int k = 0; if (neg) b[k++] = '-';
    while (n) b[k++] = t[--n];
    b[k] = 0; return b;
}

/* ---------- шрифт TrueType: ширины и номера букв ---------- */
static int upem = 2048, asc = 1900, desc_ = -480, nhm, nglyph, cmap4 = -1, hmtx = -1;
static int fl;
static int be16(int o) { return FONT[o] << 8 | FONT[o + 1]; }
static int sbe16(int o) { int v = be16(o); return v >= 0x8000 ? v - 0x10000 : v; }
static u32 be32(int o) { return (u32)FONT[o] << 24 | FONT[o + 1] << 16 | FONT[o + 2] << 8 | FONT[o + 3]; }
static int table(const char *tag)
{
    int n = be16(4);
    for (int i = 0; i < n; i++) {
        int r = 12 + i * 16;
        if (FONT[r] == tag[0] && FONT[r + 1] == tag[1] && FONT[r + 2] == tag[2] && FONT[r + 3] == tag[3]) return (int)be32(r + 8);
    }
    return -1;
}
static int font_load(void)
{
    fl = read_file("/sys/font.ttf", FONT, FONTMAX);
    if (fl < 100) return 0;
    int h = table("head"), hh = table("hhea"), mp = table("maxp"), cm = table("cmap");
    hmtx = table("hmtx");
    if (h < 0 || hh < 0 || mp < 0 || cm < 0 || hmtx < 0) return 0;
    upem = be16(h + 18); asc = sbe16(hh + 4); desc_ = sbe16(hh + 6); nhm = be16(hh + 34); nglyph = be16(mp + 4);
    int nt = be16(cm + 2);
    for (int i = 0; i < nt; i++) {
        int pl = be16(cm + 4 + i * 8), en = be16(cm + 6 + i * 8), off = cm + (int)be32(cm + 8 + i * 8);
        if (be16(off) == 4 && (pl == 0 || (pl == 3 && en == 1))) { cmap4 = off; break; }
    }
    return cmap4 >= 0 && upem > 0;
}
static int gid(int cp)
{
    if (cp > 0xFFFF) return 0;
    int segx2 = be16(cmap4 + 6), ends = cmap4 + 14, starts = ends + segx2 + 2, deltas = starts + segx2, ranges = deltas + segx2;
    for (int i = 0; i < segx2 / 2; i++) {
        if (cp > be16(ends + i * 2)) continue;
        int st = be16(starts + i * 2);
        if (cp < st) return 0;
        int ro = be16(ranges + i * 2), d = be16(deltas + i * 2);
        if (!ro) return (cp + d) & 0xFFFF;
        int g = be16(ranges + i * 2 + ro + (cp - st) * 2);
        return g ? (g + d) & 0xFFFF : 0;
    }
    return 0;
}
static int adv(int g) { int i = g < nhm ? g : nhm - 1; return be16(hmtx + i * 4) * 1000 / upem; }   /* 1/1000 кегля */

/* ---------- UTF-8 ---------- */
static int next_cp(const u8 *t, int len, int *i)
{
    u8 c = t[*i];
    if (c < 0x80) { (*i)++; return c; }
    int l = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    u32 cp = l == 2 ? (c & 31) : l == 3 ? (c & 15) : l == 4 ? (c & 7) : '?';
    for (int k = 1; k < l && *i + k < len; k++) cp = cp << 6 | (t[*i + k] & 63);
    *i += l;
    return (int)cp;
}
static int text_w(const u8 *t, int a, int b, int fs)  /* ширина куска строки в пунктах */
{
    int w = 0;
    for (int i = a; i < b; ) { int cp = next_cp(t, b, &i); if (cp == '*' || cp == '\r') continue; if (cp == '\t') cp = ' '; w += adv(gid(cp)); }
    return w * fs / 1000;
}

/* ---------- PDF ---------- */
static int n, nobj, npages, too_big;
static u32 xref[4096];
static int page_obj[600];
static u8 used[65536 / 8];
static int PW = 595, PH = 842;                  /* A4 (слайды — лёжа) */
static void out(const char *s) { int l = slen(s); if (n + l < PMAX - 8) { mcpy(PDF + n, s, l); n += l; } else too_big = 1; }
static void outn(int v) { char b[12]; out(itoa_(v, b)); }
static void obj_begin(int id) { if (id < 4096) xref[id] = n; outn(id); out(" 0 obj\n"); }
/* страница: поток команд копим, в конце — объект */
static int content_id, len_at, start_at;
static void page_begin(void)
{
    content_id = ++nobj;
    obj_begin(content_id);
    out("<< /Length ");
    len_at = n; out("0000000000 >>\nstream\n");
    start_at = n;
}
static void page_end(void)
{
    u32 v = n - start_at;
    for (int d = 9; d >= 0; d--) { PDF[len_at + d] = v || d == 9 ? '0' + v % 10 : ' '; v /= 10; }
    out("\nendstream\nendobj\n");
    int pg = ++nobj;
    obj_begin(pg);
    out("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "); outn(PW); out(" "); outn(PH);
    out("] /Resources << /Font << /F1 3 0 R >> >> /Contents "); outn(content_id); out(" 0 R >>\nendobj\n");
    if (npages < 600) page_obj[npages++] = pg;
}
static void pcolor(int r, int g, int b, int fill)   /* 0..255 */
{
    char t[8];
    int v[3] = { r, g, b };
    for (int k = 0; k < 3; k++) { int x = v[k] * 1000 / 255; out(itoa_(x / 1000, t)); out("."); t[0] = '0' + x % 1000 / 100; t[1] = '0' + x % 100 / 10; t[2] = '0' + x % 10; t[3] = 0; out(t); out(" "); }
    out(fill ? "rg\n" : "RG\n");
}
static void text(int x, int y, int fs, const u8 *t, int a, int b)
{
    out("BT /F1 "); outn(fs); out(" Tf "); outn(x); out(" "); outn(y); out(" Td <");
    static const char hx[] = "0123456789abcdef";
    for (int i = a; i < b; ) {
        int cp = next_cp(t, b, &i);
        if (cp == '*' || cp == '\r') continue;
        if (cp == '\t') cp = ' ';
        int g = gid(cp);
        used[g / 8] |= 1 << (g % 8);
        char h[5] = { hx[g >> 12 & 15], hx[g >> 8 & 15], hx[g >> 4 & 15], hx[g & 15], 0 };
        out(h);
    }
    out("> Tj ET\n");
}
static void line(int x0, int y0, int x1, int y1) { outn(x0); out(" "); outn(y0); out(" m "); outn(x1); out(" "); outn(y1); out(" l S\n"); }
static void rect(int x, int y, int w, int h) { outn(x); out(" "); outn(y); out(" "); outn(w); out(" "); outn(h); out(" re f\n"); }

/* ---------- виды заданий ---------- */
static void do_text(const u8 *t, int len)
{
    const int M = 56, LH = 15, FS = 11;
    int i = 0;
    while (i < len) {
        page_begin();
        pcolor(0, 0, 0, 1);
        int y = PH - M;
        while (i < len && y > M) {
            int e = i; while (e < len && t[e] != '\n') e++;
            int head = 0, fs = FS;
            if (e - i >= 2 && t[i] == '#') { head = 1; fs = 16; y -= 8; while (i < e && (t[i] == '#' || t[i] == ' ')) i++; }
            for (;;) {                                         /* строка с переносом по ширине */
                int x = 0, j = i, last_sp = -1, cut = e;
                while (j < e) {
                    int k = j, cp = next_cp(t, e, &k);
                    if (cp == '*') { j = k; continue; }
                    int w = adv(gid(cp == '\t' ? ' ' : cp)) * fs / 1000;
                    if (x + w > PW - 2 * M) { cut = last_sp > i ? last_sp : j; break; }
                    if (cp == ' ') last_sp = j;
                    x += w; j = k;
                }
                if (j >= e) cut = e;
                if (cut == i && cut < e) cut = j > i ? j : i + 1;
                text(M, y - fs + 4, fs, t, i, cut);
                y -= head ? LH + 8 : LH;
                i = cut;
                while (i < e && t[i] == ' ') i++;
                if (i >= e || y <= M) break;
            }
            if (i >= e) i = e + 1;
        }
        page_end();
        if (too_big) return;
    }
}
/* CSV: ячейки через запятую (в кавычках — можно с запятой) */
static int csv_cell(const u8 *t, int e, int *i, int *a, int *b)
{
    if (*i > e) return 0;
    if (*i < e && t[*i] == '"') {
        (*i)++; *a = *i;
        while (*i < e && t[*i] != '"') (*i)++;
        *b = *i;
        while (*i < e && t[*i] != ',') (*i)++;
    } else {
        *a = *i;
        while (*i < e && t[*i] != ',') (*i)++;
        *b = *i;
    }
    (*i)++;
    return 1;
}
static void do_table(const u8 *t, int len)
{
    const int M = 40, FS = 9, RH = 15;
    int colw[64], ncol = 0;
    for (int c = 0; c < 64; c++) colw[c] = 0;
    for (int i = 0; i < len; ) {                               /* ширины столбцов — по самой длинной ячейке */
        int e = i; while (e < len && t[e] != '\n') e++;
        int p = i, a, b, c = 0;
        while (c < 64 && csv_cell(t, e, &p, &a, &b)) { int w = text_w(t, a, b, FS) + 8; if (w > 200) w = 200; if (w < 30) w = 30; if (w > colw[c]) colw[c] = w; c++; }
        if (c > ncol) ncol = c;
        i = e + 1;
    }
    int total = 0;
    for (int c = 0; c < ncol; c++) total += colw[c];
    if (total > 842 - 2 * M) PW = 842, PH = 595;              /* широкая таблица — лёжа */
    int i = 0;
    while (i < len) {
        page_begin();
        int y = PH - M;
        out("0.5 w\n");
        while (i < len && y - RH > M) {
            int e = i; while (e < len && t[e] != '\n') e++;
            int p = i, a, b, c = 0, x = M;
            pcolor(150, 150, 160, 0);
            line(M, y, M + total < PW - M ? M + total : PW - M, y);
            while (c < ncol && csv_cell(t, e, &p, &a, &b)) {
                if (x + colw[c] > PW - M) break;
                pcolor(150, 150, 160, 0);
                line(x, y, x, y - RH);
                int w = text_w(t, a, b, FS), k = b;
                while (w > colw[c] - 6 && k > a) { k--; while (k > a && (t[k] & 0xC0) == 0x80) k--; w = text_w(t, a, k, FS); }
                int num = a < k && ((t[a] >= '0' && t[a] <= '9') || t[a] == '-');
                pcolor(0, 0, 0, 1);
                text(num ? x + colw[c] - 4 - w : x + 4, y - RH + 4, FS, t, a, k);   /* числа — вправо */
                x += colw[c]; c++;
            }
            pcolor(150, 150, 160, 0);
            line(x, y, x, y - RH);
            y -= RH;
            line(M, y, x, y);
            i = e + 1;
        }
        page_end();
        if (too_big) return;
    }
}
static int hexd(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0; }
static void do_slides(const u8 *t, int len)
{
    PW = 842; PH = 595;
    int i = 0;
    while (i < len) {
        int e = i;                                             /* слайд: до строки "---" */
        for (;;) {
            int le = e; while (le < len && t[le] != '\n') le++;
            if (le - e >= 3 && t[e] == '-' && t[e + 1] == '-' && t[e + 2] == '-') break;
            if (le >= len) { e = len; break; }
            e = le + 1;
        }
        int r = 255, g = 255, b = 255;
        for (int p = i; p < e; ) {                             /* bg: цвет (#rrggbb или имя) */
            int le = p; while (le < e && t[le] != '\n') le++;
            if (spre((const char *)t + p, "bg:")) {
                int q = p + 3; while (q < le && t[q] == ' ') q++;
                if (t[q] == '#' && le - q >= 7) { r = hexd(t[q + 1]) * 16 + hexd(t[q + 2]); g = hexd(t[q + 3]) * 16 + hexd(t[q + 4]); b = hexd(t[q + 5]) * 16 + hexd(t[q + 6]); }
                else if (spre((const char *)t + q, "blue")) { r = 40; g = 80; b = 160; }
                else if (spre((const char *)t + q, "black")) { r = 20; g = 20; b = 24; }
                else if (spre((const char *)t + q, "green")) { r = 40; g = 120; b = 70; }
                else if (spre((const char *)t + q, "red")) { r = 170; g = 40; b = 40; }
            }
            p = le + 1;
        }
        int dark = r * 3 + g * 6 + b < 1200;
        page_begin();
        if (r != 255 || g != 255 || b != 255) { pcolor(r, g, b, 1); rect(0, 0, PW, PH); }
        int y = PH - 90;
        for (int p = i; p < e && y > 50; ) {
            int le = p; while (le < e && t[le] != '\n') le++;
            int a = p, z = le;
            while (z > a && (t[z - 1] == '\r' || t[z - 1] == ' ')) z--;
            if (spre((const char *)t + a, "bg:") || a == z) { if (a == z && y < PH - 90) y -= 10; p = le + 1; continue; }
            if (t[a] == '#') {
                while (a < z && (t[a] == '#' || t[a] == ' ')) a++;
                int fs = 36;
                while (fs > 16 && text_w(t, a, z, fs) > PW - 100) fs -= 2;
                if (dark) pcolor(255, 255, 255, 1); else pcolor(20, 40, 90, 1);
                text((PW - text_w(t, a, z, fs)) / 2, y, fs, t, a, z);
                y -= fs + 26;
            } else {
                int bullet = t[a] == '-' || t[a] == '*';
                if (bullet) { a++; while (a < z && t[a] == ' ') a++; }
                int fs = 22, x = bullet ? 110 : 80;
                if (dark) pcolor(235, 235, 240, 1); else pcolor(30, 30, 30, 1);
                if (bullet) { if (dark) pcolor(150, 200, 255, 1); else pcolor(40, 90, 200, 1); rect(84, y + 5, 9, 9); if (dark) pcolor(235, 235, 240, 1); else pcolor(30, 30, 30, 1); }
                for (;;) {                                     /* перенос по ширине */
                    int cut = z, x2 = 0, last = -1;
                    for (int q = a; q < z; ) { int k = q, cp = next_cp(t, z, &k); int w = adv(gid(cp)) * fs / 1000; if (x + x2 + w > PW - 60) { cut = last > a ? last : q; break; } if (cp == ' ') last = q; x2 += w; q = k; }
                    if (cut <= a) cut = z;
                    text(x, y, fs, t, a, cut);
                    y -= fs + 12;
                    a = cut; while (a < z && t[a] == ' ') a++;
                    if (a >= z || y < 50) break;
                }
            }
            p = le + 1;
        }
        page_end();
        if (too_big) return;
        i = e;
        while (i < len && t[i] != '\n') i++;
        i++;
    }
}
static int make_pdf(const u8 *t, int len, int kind)
{
    n = 0; nobj = 6; npages = 0; too_big = 0;
    for (int i = 0; i < (int)sizeof(used); i++) used[i] = 0;
    out("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");
    if (kind == 1) do_table(t, len); else if (kind == 2) do_slides(t, len); else do_text(t, len);
    if (!npages) { page_begin(); page_end(); }
    obj_begin(1); out("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    obj_begin(2); out("<< /Type /Pages /Kids [");
    for (int p = 0; p < npages; p++) { outn(page_obj[p]); out(" 0 R "); }
    out("] /Count "); outn(npages); out(" >>\nendobj\n");
    obj_begin(3); out("<< /Type /Font /Subtype /Type0 /BaseFont /DejaVuSans /Encoding /Identity-H /DescendantFonts [4 0 R] >>\nendobj\n");
    obj_begin(4); out("<< /Type /Font /Subtype /CIDFontType2 /BaseFont /DejaVuSans /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /FontDescriptor 5 0 R /CIDToGIDMap /Identity /DW 600 /W [");
    for (int g = 0; g < nglyph && g < 65536; g++) if (used[g / 8] >> (g % 8) & 1) { outn(g); out(" ["); outn(adv(g)); out("] "); }
    out("] >>\nendobj\n");
    obj_begin(5); out("<< /Type /FontDescriptor /FontName /DejaVuSans /Flags 32 /FontBBox [-1021 -463 1793 1232] /ItalicAngle 0 /Ascent ");
    outn(asc * 1000 / upem); out(" /Descent "); outn(desc_ * 1000 / upem); out(" /CapHeight 729 /StemV 80 /FontFile2 6 0 R >>\nendobj\n");
    obj_begin(6); out("<< /Length "); outn(fl); out(" /Length1 "); outn(fl); out(" >>\nstream\n");
    if (n + fl + 65536 >= PMAX) too_big = 1;
    if (too_big) return 0;
    mcpy(PDF + n, FONT, fl); n += fl;
    out("\nendstream\nendobj\n");
    int xr = n;
    out("xref\n0 "); outn(nobj + 1); out("\n0000000000 65535 f \n");
    for (int k = 1; k <= nobj; k++) {
        char e[21]; u32 v = xref[k];
        for (int d = 9; d >= 0; d--) { e[d] = '0' + v % 10; v /= 10; }
        mcpy(e + 10, " 00000 n \n", 11); out(e);
    }
    out("trailer\n<< /Size "); outn(nobj + 1); out(" /Root 1 0 R >>\nstartxref\n"); outn(xr); out("\n%%EOF\n");
    return too_big ? 0 : n;
}

/* ---------- принтер: адрес и IPP ---------- */
static char printer[96];
static int load_printer(void)
{
    int l = read_file("/var/printer.txt", printer, sizeof(printer) - 1);
    if (l <= 0) l = read_file("/etc/printer", printer, sizeof(printer) - 1);   /* как было в Runix 3.1 */
    if (l <= 0) { printer[0] = 0; return 0; }
    printer[l] = 0;
    while (l && (printer[l - 1] == '\n' || printer[l - 1] == ' ' || printer[l - 1] == '\r')) printer[--l] = 0;
    return l > 0;
}
static int ipp_attr(u8 *p, int tag, const char *name, const char *val)
{
    int nl = slen(name), vl = slen(val), k = 0;
    p[k++] = tag; p[k++] = nl >> 8; p[k++] = nl; mcpy(p + k, name, nl); k += nl;
    p[k++] = vl >> 8; p[k++] = vl; mcpy(p + k, val, vl); k += vl;
    return k;
}
static const char *doc_format = "application/pdf";   /* (4.3) printer -raw: готовый файл (PDF, JPEG, ...) как есть */
static int send_ipp(int pdf_len, const char *job)
{
    char host[64], path[64] = "/ipp/print", b[12];
    int port = 631, k = 0;
    while (printer[k] && printer[k] != ':' && printer[k] != '/' && k < 63) { host[k] = printer[k]; k++; }
    host[k] = 0;
    const char *p = printer + k;
    if (*p == ':') { p++; port = 0; while (*p >= '0' && *p <= '9') port = port * 10 + *p++ - '0'; }
    if (*p == '/') scpy(path, p, sizeof path);
    static u8 h[1024];
    char uri[180], user[16];
    int hl = 0;
    scpy(uri, "ipp://", sizeof uri); scpy(uri + slen(uri), host, 64); scpy(uri + slen(uri), ":", 2); scpy(uri + slen(uri), itoa_(port, b), 12); scpy(uri + slen(uri), path, 64);
    user_name(user);
    h[hl++] = 2; h[hl++] = 0; h[hl++] = 0; h[hl++] = 2;          /* IPP 2.0, Print-Job */
    h[hl++] = 0; h[hl++] = 0; h[hl++] = 0; h[hl++] = 1;
    h[hl++] = 0x01;
    hl += ipp_attr(h + hl, 0x47, "attributes-charset", "utf-8");
    hl += ipp_attr(h + hl, 0x48, "attributes-natural-language", "en");
    hl += ipp_attr(h + hl, 0x45, "printer-uri", uri);
    hl += ipp_attr(h + hl, 0x42, "requesting-user-name", user[0] ? user : "runix");
    hl += ipp_attr(h + hl, 0x42, "job-name", job);
    hl += ipp_attr(h + hl, 0x49, "document-format", doc_format);
    h[hl++] = 0x03;
    puts("Sending to "); puts(uri); puts(" ...\n");
    if (!net_connect(host, port)) { puts("Can not connect to the printer. Is it on, and is the address right?\n"); return 0; }
    static char req[400];
    scpy(req, "POST ", 400); scpy(req + slen(req), path, 64);
    scpy(req + slen(req), " HTTP/1.1\r\nHost: ", 40); scpy(req + slen(req), host, 64); scpy(req + slen(req), ":", 2); scpy(req + slen(req), itoa_(port, b), 12);
    scpy(req + slen(req), "\r\nContent-Type: application/ipp\r\nContent-Length: ", 80); scpy(req + slen(req), itoa_(hl + pdf_len, b), 12);
    scpy(req + slen(req), "\r\nConnection: close\r\n\r\n", 40);
    int ok = 0;
    if (net_send(req, slen(req)) > 0 && net_send(h, hl) > 0) {
        int sent = 0;
        while (sent < pdf_len) {                                  /* по кусочкам: видно, сколько ушло */
            int c = pdf_len - sent > 32768 ? 32768 : pdf_len - sent;
            if (net_send(PDF + sent, c) <= 0) break;
            sent += c;
        }
        if (sent == pdf_len) {
            int got = 0, t0 = ticks();
            while (got < 4000 && ticks() - t0 < 1500) {
                int m = net_recv(REQ + got, 4000 - got);
                if (m < 0) break;
                if (m == 0) { sleep_ms(30); continue; }
                got += m;
            }
            int body = -1;
            for (int q = 0; q + 3 < got; q++) if (REQ[q] == '\r' && REQ[q + 1] == '\n' && REQ[q + 2] == '\r' && REQ[q + 3] == '\n') { body = q + 4; break; }
            if (body >= 0 && body + 4 <= got) {
                int st = REQ[body + 2] << 8 | REQ[body + 3];
                if (st < 0x100) { ok = 1; puts("The printer took the job.\n"); }
                else { puts("The printer said no (code "); puts(itoa_(st, b)); puts("): it may not print PDF.\n"); }
            } else puts("No answer from the printer.\n");
        } else puts("Sending failed.\n");
    } else puts("Sending failed.\n");
    net_close();
    return ok;
}

/* ---------- окно настройки ---------- */
static int edit_line(char *buf, int max)
{
    int l = slen(buf);
    puts(buf);
    for (;;) {
        int k = getkey();
        if (k == '\n' || k == '\r') { putc('\n'); return 1; }
        if (k == KEY_ESC) { putc('\n'); return 0; }
        if (k == '\b') { if (l) { l--; buf[l] = 0; puts("\b \b"); } continue; }
        if (k >= ' ' && k < 127 && l < max - 1) { buf[l++] = (char)k; buf[l] = 0; putc((char)k); }
    }
}
static int save_printer(const char *a)
{
    scpy(printer, a, sizeof printer);
    return write_file("/var/printer.txt", printer, slen(printer));
}
static const char test_page[] =
    "# Runix printer test\n"
    "If you can read this, printing from Runix works.\n"
    "Русские буквы тоже печатаются: Съешь же ещё этих мягких французских булок.\n"
    "\n"
    "Notepad, Sheet and Slides: Ctrl+P.\n";
static int print_buf(const u8 *t, int len, int kind, const char *name, const char *pdf_out)
{
    if (!font_load()) { puts("No font /sys/font.ttf - can not make the PDF.\n"); return 0; }
    puts("Making the PDF ...\n");
    int l = make_pdf(t, len, kind);
    if (!l) { puts("The document is too big to print at once.\n"); return 0; }
    char b[12];
    puts(itoa_(npages, b)); puts(npages == 1 ? " page, " : " pages, "); puts(itoa_((l + 1023) / 1024, b)); puts(" KB\n");
    if (pdf_out) {
        if (write_file(pdf_out, PDF, l)) { puts("Saved: "); puts(pdf_out); puts("\n"); return 1; }
        puts("Can not save the PDF there.\n"); return 0;
    }
    return send_ipp(l, name);
}
static void setup_screen(void)
{
    for (;;) {
        clear();
        color(11); puts("Printer for Runix\n\n"); color(7);
        load_printer();
        puts("Printer: "); puts(printer[0] ? printer : "(not set yet)"); puts("\n\n");
        puts("A - set the printer's address (like 192.168.1.50)\n");
        puts("T - print a test page\n");
        puts("Esc - close\n\n");
        color(8);
        puts("The printer must be in the same network and understand IPP\n");
        puts("(almost every Wi-Fi or network printer does). Its address is\n");
        puts("in the printer's menu (Network / Wi-Fi) or on its info page.\n");
        puts("Printing: Notepad, Sheet, Slides - Ctrl+P; Terminal - print FILE.\n");
        color(7);
        int k = getkey();
        if (k == KEY_ESC || k == 'q' || k == 'Q') return;
        if (k == 'a' || k == 'A') {
            char a[96]; scpy(a, printer, sizeof a);
            puts("\nAddress (Enter - save, Esc - cancel): ");
            if (edit_line(a, sizeof a) && a[0]) puts(save_printer(a) ? "Saved.\n" : "Can not save.\n");
            sleep_ms(800);
        }
        if (k == 't' || k == 'T') {
            putc('\n');
            if (!printer[0]) puts("Set the address first (A).\n");
            else print_buf((const u8 *)test_page, slen(test_page), 0, "Runix test page", 0);
            puts("Any key - back\n"); getkey();
        }
    }
}

int main(const char *args)
{
    while (*args == ' ') args++;
    if (!*args) { setup_screen(); return 0; }
    if (spre(args, "setup")) {
        const char *a = args + 5; while (*a == ' ') a++;
        if (*a) { char t[96]; scpy(t, a, sizeof t); if (!save_printer(t)) { puts("Can not save /var/printer.txt\n"); return 1; } }
        if (load_printer()) { puts("Printer: "); puts(printer); puts(" (IPP)\n"); }
        else puts("Usage: printer setup 192.168.1.50   (the printer's address)\n");
        return 0;
    }
    if (spre(args, "-raw ")) {                     /* (4.3) printer -raw ФАЙЛ [ИМЯ] — от сервера печати (printsrv) */
        const char *a = args + 5; while (*a == ' ') a++;
        char f[96]; int k = 0; while (*a && *a != ' ' && k < 95) f[k++] = *a++; f[k] = 0;
        while (*a == ' ') a++;
        int len = read_file(f, PDF, PMAX);
        if (len <= 0) { puts("Can not read "); puts(f); puts("\n"); return 1; }
        if (!load_printer()) { puts("No printer yet: printer setup ADDRESS\n"); return 1; }
        doc_format = spre((const char *)PDF, "%PDF") ? "application/pdf" : (PDF[0] == 0xFF && PDF[1] == 0xD8) ? "image/jpeg" :
                     (PDF[0] == 0x89 && PDF[1] == 'P') ? "image/png" : spre((const char *)PDF, "%!") ? "application/postscript" : "application/octet-stream";
        return send_ipp(len, *a ? a : "Runix") ? 0 : 1;
    }
    char pdf_out[96]; int to_pdf = 0;
    if (spre(args, "-pdf ")) {
        args += 5; while (*args == ' ') args++;
        int k = 0; while (*args && *args != ' ' && k < 95) pdf_out[k++] = *args++;
        pdf_out[k] = 0; to_pdf = 1;
        while (*args == ' ') args++;
    }
    char job[96]; scpy(job, args, sizeof job);
    int len = read_file(job, TXT, TXTMAX);
    if (len <= 0) { puts("Can not read "); puts(job); puts("\n"); return 1; }
    int kind = 0, s = 0;
    char name[64] = "Runix";
    if (len > 11 && spre((const char *)TXT, "RUNIXPRINT ")) {     /* задание от Runix: вид и имя */
        int p = 11;
        if (spre((const char *)TXT + p, "table")) kind = 1; else if (spre((const char *)TXT + p, "slides")) kind = 2;
        while (p < len && TXT[p] != ' ' && TXT[p] != '\n') p++;
        if (TXT[p] == ' ') { p++; int k = 0; while (p < len && TXT[p] != '\n' && k < 63) name[k++] = TXT[p++]; name[k] = 0; }
        while (p < len && TXT[p] != '\n') p++;
        s = p + 1;
    }
    if (!to_pdf && !load_printer()) { puts("No printer yet. Open Printer (or: printer setup ADDRESS).\n"); if (in_window()) { puts("Any key - close\n"); getkey(); } return 1; }
    puts("Printing: "); puts(name); puts("\n");
    int ok = print_buf(TXT + s, len - s, kind, name, to_pdf ? pdf_out : 0);
    if (in_window()) { puts(ok ? "\nDone. Closing ...\n" : "\nAny key - close\n"); if (ok) sleep_ms(1500); else getkey(); }
    return ok ? 0 : 1;
}
