/* ruinst: 1.0 | xlsx: save tables as Excel .xlsx - from .csv or a Runix table (.sheet), formulas too */
/* rxz */
/* ============================================================
   xlsx — (4.3) таблицу — в настоящий файл Excel (.xlsx), который
   откроют Excel, LibreOffice, Numbers, Google Таблицы.

     xlsx ФАЙЛ.csv  [ВЫХОД.xlsx]     из CSV (запятая или точка с запятой)
     xlsx ФАЙЛ.sheet [ВЫХОД.xlsx]    из таблицы Runix (формулы =A1+B1 — тоже)

   .xlsx — это zip с XML внутри. Здесь zip без сжатия (так можно),
   строки — прямо в ячейках (inlineStr), числа — числами.
   ============================================================ */
#include "srv.h"

#define ROWS 1000
#define COLS 52
static u8 out[1024 * 1024];
static int on;
static char src[400 * 1024 + 1];
static int utf_in;                                   /* файл уже в UTF-8 (CSV из Excel/Mac) */
static char sheet[900 * 1024];
static int sn;
static u32 crc_tab[256];

/* ---- ячейки: строка за строкой (из CSV — сразу; из .sheet — собираем) ---- */
static char *cells[ROWS][COLS];
static char pool[500000];
static int pn, maxr, maxc;
static void put_cell(int r, int c, const char *v, int len)
{
    if (r < 0 || r >= ROWS || c < 0 || c >= COLS || pn + len + 1 > (int)sizeof pool) return;
    cells[r][c] = pool + pn; memcpy(pool + pn, v, len); pool[pn + len] = 0; pn += len + 1;
    if (r + 1 > maxr) maxr = r + 1;
    if (c + 1 > maxc) maxc = c + 1;
}

static void S(const char *s) { while (*s && sn < (int)sizeof sheet - 1) sheet[sn++] = *s++; }
static void Sx(const char *s)                        /* XML-экранирование, в UTF-8 */
{
    char u[1200]; if (utf_in) scpy(u, s, sizeof u); else to_utf8(s, u, sizeof u);
    for (const char *p = u; *p; p++) {
        if (*p == '&') S("&amp;"); else if (*p == '<') S("&lt;"); else if (*p == '>') S("&gt;"); else if (*p == '"') S("&quot;");
        else if ((u8)*p >= 32 || *p == '\t' || *p == '\n') { if (sn < (int)sizeof sheet - 1) sheet[sn++] = *p; }
    }
}
static int is_num(const char *v)
{
    const char *p = v; if (*p == '-' || *p == '+') p++;
    int d = 0, dot = 0; for (; *p; p++) { if (*p >= '0' && *p <= '9') d++; else if ((*p == '.' || *p == ',') && !dot) dot = 1; else return 0; }
    return d > 0 && slen(v) < 18;
}
static void colname(int c, char *o) { if (c < 26) { o[0] = 'A' + c; o[1] = 0; } else { o[0] = 'A' + c / 26 - 1; o[1] = 'A' + c % 26; o[2] = 0; } }
static void build_sheet(void)
{
    sn = 0;
    S("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
    for (int r = 0; r < maxr; r++) {
        char t[64]; fmt(t, sizeof t, "<row r=\"%d\">", r + 1); S(t);
        for (int c = 0; c < maxc; c++) {
            const char *v = cells[r][c]; if (!v || !v[0]) continue;
            char ref[8], cn[4]; colname(c, cn); fmt(ref, sizeof ref, "%s%d", cn, r + 1);
            if (v[0] == '=' && v[1]) { fmt(t, sizeof t, "<c r=\"%s\"><f>", ref); S(t); Sx(v + 1); S("</f></c>"); }
            else if (is_num(v)) { char n[24]; scpy(n, v, sizeof n); for (int i = 0; n[i]; i++) if (n[i] == ',') n[i] = '.'; fmt(t, sizeof t, "<c r=\"%s\"><v>", ref); S(t); S(n); S("</v></c>"); }
            else { fmt(t, sizeof t, "<c r=\"%s\" t=\"inlineStr\"><is><t xml:space=\"preserve\">", ref); S(t); Sx(v); S("</t></is></c>"); }
        }
        S("</row>");
    }
    S("</sheetData></worksheet>");
}

/* ---- zip без сжатия ---- */
static u32 crc32(const u8 *d, int n)
{
    if (!crc_tab[1]) for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_tab[i] = c; }
    u32 c = 0xFFFFFFFFu; for (int i = 0; i < n; i++) c = crc_tab[(c ^ d[i]) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static void w16(u32 v) { out[on++] = v; out[on++] = v >> 8; }
static void w32(u32 v) { w16(v & 0xFFFF); w16(v >> 16); }
struct ent { const char *name; u32 off, crc, len; };
static struct ent ents[8];
static int ne;
static void add(const char *name, const void *d, int n)
{
    struct ent *e = &ents[ne++];
    e->name = name; e->off = on; e->crc = crc32(d, n); e->len = n;
    int nl = slen(name);
    w32(0x04034b50); w16(20); w16(0x0800); w16(0); w16(0); w16(0x21); w32(e->crc); w32(n); w32(n); w16(nl); w16(0);
    memcpy(out + on, name, nl); on += nl;
    memcpy(out + on, d, n); on += n;
}
static void finish(void)
{
    u32 cd = on;
    for (int i = 0; i < ne; i++) {
        struct ent *e = &ents[i]; int nl = slen(e->name);
        w32(0x02014b50); w16(20); w16(20); w16(0x0800); w16(0); w16(0); w16(0x21); w32(e->crc); w32(e->len); w32(e->len);
        w16(nl); w16(0); w16(0); w16(0); w16(0); w32(0); w32(e->off);
        memcpy(out + on, e->name, nl); on += nl;
    }
    u32 cl = on - cd;
    w32(0x06054b50); w16(0); w16(0); w16(ne); w16(ne); w32(cl); w32(cd); w16(0);
}

static void read_csv(const char *t, int n)
{
    int semi = 0, comma = 0;
    for (int i = 0; i < n && t[i] != '\n'; i++) { if (t[i] == ';') semi++; else if (t[i] == ',') comma++; }
    char sep = semi > comma ? ';' : ',';
    int r = 0, c = 0, i = 0;
    static char v[4096];
    while (i < n && r < ROWS) {
        int vl = 0;
        if (t[i] == '"') {                           /* "в кавычках, ""так"" можно" */
            i++;
            while (i < n) { if (t[i] == '"') { if (i + 1 < n && t[i + 1] == '"') { if (vl < 4095) v[vl++] = '"'; i += 2; continue; } i++; break; } if (vl < 4095) v[vl++] = t[i]; i++; }
        }
        while (i < n && t[i] != sep && t[i] != '\n' && t[i] != '\r') { if (vl < 4095) v[vl++] = t[i]; i++; }
        put_cell(r, c, v, vl);
        if (i < n && t[i] == sep) { c++; i++; continue; }
        while (i < n && (t[i] == '\r')) i++;
        if (i < n && t[i] == '\n') i++;
        r++; c = 0;
    }
}
static void read_sheet(const char *t, int n)          /* строки «A1<TAB>значение» */
{
    for (int i = 0; i < n; ) {
        int e = i; while (e < n && t[e] != '\n') e++;
        int k = i, c = -1, r = 0;
        if (t[k] >= 'A' && t[k] <= 'Z') { c = t[k] - 'A'; k++; if (t[k] >= 'A' && t[k] <= 'Z') { c = (c + 1) * 26 + t[k] - 'A'; k++; } }
        while (k < e && t[k] >= '0' && t[k] <= '9') r = r * 10 + t[k++] - '0';
        if (c >= 0 && r > 0 && k < e && t[k] == '\t') put_cell(r - 1, c, t + k + 1, e - k - 1);
        i = e + 1;
    }
}

int main(const char *args)
{
    bss_clear();
    char in[150] = "", o[160] = "";
    const char *p = args; while (*p == ' ') p++;
    int i = 0; while (*p && *p != ' ' && i < 149) in[i++] = *p++; in[i] = 0;
    while (*p == ' ') p++;
    i = 0; while (*p && *p != ' ' && i < 149) o[i++] = *p++; o[i] = 0;
    if (!in[0]) { puts(T("xlsx ФАЙЛ.csv|ФАЙЛ.sheet [ВЫХОД.xlsx]\n", "xlsx FILE.csv|FILE.sheet [OUT.xlsx]\n")); return 1; }
    int n = read_file(in, src, sizeof src - 1);
    if (n < 0) { puts(T("Нет такого файла.\n", "No such file.\n")); return 1; }
    src[n] = 0;
    {   /* UTF-8, если все «высокие» байты — правильные последовательности (текст Runix так не выглядит) */
        int high = 0, bad = 0;
        for (int k = 0; k < n && k < 65536 && !bad; ) {
            u8 c = (u8)src[k];
            if (c < 0x80) { k++; continue; }
            int need = c >= 0xC2 && c <= 0xDF ? 1 : c >= 0xE0 && c <= 0xEF ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
            if (need < 0) { bad = 1; break; }
            for (int j = 1; j <= need; j++) if (k + j >= n || ((u8)src[k + j] & 0xC0) != 0x80) bad = 1;
            high = 1; k += need + 1;
        }
        utf_in = high && !bad;
    }
    if (ends(in, ".sheet")) read_sheet(src, n); else read_csv(src, n);
    if (!o[0]) { scpy(o, in, sizeof o); int l = slen(o); int d = l; while (d > 0 && o[d] != '.' && o[d] != '/') d--; if (d > 0 && o[d] == '.') o[d] = 0; fmt(o + slen(o), 8, ".xlsx"); }
    build_sheet();
    static const char ct[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/></Types>";
    static const char rels[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>";
    static const char wb[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>";
    static const char wbr[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/></Relationships>";
    add("[Content_Types].xml", ct, sizeof ct - 1);
    add("_rels/.rels", rels, sizeof rels - 1);
    add("xl/workbook.xml", wb, sizeof wb - 1);
    add("xl/_rels/workbook.xml.rels", wbr, sizeof wbr - 1);
    add("xl/worksheets/sheet1.xml", sheet, sn);
    finish();
    if (write_file(o, out, on) < 0) { puts(T("Не записать файл.\n", "Can not write the file.\n")); return 1; }
    char m[220]; fmt(m, sizeof m, T("Готово: %s (%d строк, %d столбцов, %d КБ)\n", "Done: %s (%d rows, %d columns, %d KB)\n"), o, maxr, maxc, (on + 1023) / 1024);
    puts(m);
    return 0;
}
