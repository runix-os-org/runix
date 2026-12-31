/* ============================================================
   office.c — файлы Windows и Mac для Блокнота и Таблицы (с 3.0,
   в модуле /sys/ext.bin).

   Читаем:  .docx (Word), .odt (LibreOffice), .rtf (WordPad, TextEdit)
            -> простой текст для Блокнота;
            .xlsx (Excel, Numbers) -> клетки Таблицы (первый лист).
   Пишем:   .docx и .rtf — из текста Блокнота (Word, Pages, TextEdit
            и LibreOffice их открывают).
   .docx/.xlsx/.odt — это zip с XML внутри. Zip читаем сами (сжатие —
   inflate.c), а пишем без сжатия (так проще, и так можно).
   Оформление (жирный, размеры) пока не переносим — только текст,
   абзацы и табуляции.
   ============================================================ */
#include "runix.h"
#include "box/box.h"

#define ZBUF ((u8 *)0x1200000)          /* рабочая память: файл zip (до 2 МБ) */
#define XBUF ((u8 *)0x1400000)          /* распакованный XML (до 4 МБ) */
#define ZMAX 0x200000
#define XMAX 0x400000

static char *strstr(const char *h, const char *w) { int l = strlen(w); for (; *h; h++) if (!memcmp(h, w, l)) return (char *)h; return 0; }
static u32 rd16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

/* достать файл name из zip; длина или -1 */
static int zip_get(const u8 *z, int zl, const char *name, u8 *out, int max)
{
    int nl = strlen(name);
    int e = zl - 22;
    while (e >= 0 && rd32(z + e) != 0x06054b50) e--;        /* конец центрального каталога */
    if (e < 0) return -1;
    u32 cnt = rd16(z + e + 10), off = rd32(z + e + 16);
    for (u32 i = 0; i < cnt && zl >= 46 && off <= (u32)zl - 46; i++) {
        const u8 *c = z + off;
        if (rd32(c) != 0x02014b50) return -1;
        u32 meth = rd16(c + 10), csz = rd32(c + 20), usz = rd32(c + 24), fl = rd16(c + 28), xl = rd16(c + 30), cl = rd16(c + 32), lo = rd32(c + 42);
        if ((int)fl == nl && off + 46 + fl <= (u32)zl && !memcmp(c + 46, name, nl)) {
            if (lo > (u32)zl - 30) return -1;                /* (4.6) суммы переполнялись, размер csz не проверялся */
            const u8 *l = z + lo;
            const u8 *d = l + 30 + rd16(l + 26) + rd16(l + 28);
            if (d > z + zl || csz > (u32)(z + zl - d) || usz > (u32)max) return -1;
            if (meth == 0) { if (csz > (u32)max) return -1; memcpy(out, d, csz); return csz; }
            if (meth == 8) { int n = box_inflate(d, csz, out, max); return n > 0 || usz == 0 ? n : -1; }
            return -1;
        }
        off += 46 + fl + xl + cl;
    }
    return -1;
}

static int ends(const char *s, const char *e) { int a = strlen(s), b = strlen(e); if (a < b) return 0; for (int i = 0; i < b; i++) if ((s[a - b + i] | 32) != e[i]) return 0; return 1; }

/* &amp; &lt; &gt; &quot; &apos; &#N; -> буквы (UTF-8) */
static int put_utf8(char *o, u32 cp) { if (cp < 0x80) { o[0] = cp; return 1; } if (cp < 0x800) { o[0] = 0xC0 | cp >> 6; o[1] = 0x80 | (cp & 63); return 2; } if (cp > 0xFFFF) { if (cp > 0x10FFFF) { *o = '?'; return 1; } o[0] = 0xF0 | cp >> 18; o[1] = 0x80 | (cp >> 12 & 63); o[2] = 0x80 | (cp >> 6 & 63); o[3] = 0x80 | (cp & 63); return 4; }   /* (4.7) смайлики */ o[0] = 0xE0 | cp >> 12; o[1] = 0x80 | (cp >> 6 & 63); o[2] = 0x80 | (cp & 63); return 3; }
static int entity(const char *p, char *o, int *used)
{
    static const char *nm[5] = { "amp;", "lt;", "gt;", "quot;", "apos;" };
    static const char ch[5] = { '&', '<', '>', '"', '\'' };
    for (int i = 0; i < 5; i++) { int l = strlen(nm[i]); if (!memcmp(p + 1, nm[i], l)) { *o = ch[i]; *used = l + 1; return 1; } }
    if (p[1] == '#') {
        u32 v = 0; int k = 2, hex = p[2] == 'x';
        if (hex) k++;
        for (; p[k] && p[k] != ';' && k < 10; k++) v = hex ? v * 16 + ((p[k] | 32) >= 'a' ? (p[k] | 32) - 'a' + 10 : p[k] - '0') : v * 10 + p[k] - '0';
        if (p[k] == ';') { *used = k + 1; return put_utf8(o, v); }
    }
    *o = '&'; *used = 1; return 1;
}

/* XML документа -> текст: конец абзаца — '\n', табуляция — '\t' */
static int xml_text(const char *x, int xl, char *out, int max, const char *para, const char *tab)
{
    int n = 0, pl = strlen(para), tl = strlen(tab);
    for (int i = 0; i < xl && n < max - 4; ) {
        if (x[i] == '<') {
            if (!memcmp(x + i, para, pl)) out[n++] = '\n';
            else if (!memcmp(x + i, tab, tl)) out[n++] = '\t';
            else if (!memcmp(x + i, "<w:br", 5) || !memcmp(x + i, "<text:line-break", 16)) out[n++] = '\n';
            while (i < xl && x[i] != '>') i++;
            i++;
            continue;
        }
        if (x[i] == '&') { int u; n += entity(x + i, out + n, &u); i += u; continue; }
        if (x[i] == '\r' || x[i] == '\n') { i++; continue; }
        out[n++] = x[i++];
    }
    while (n && out[n - 1] == '\n') n--;
    out[n++] = '\n';
    return n;
}

/* (с 3.1) Word -> текст с метками Markdown: **жирный**, *курсив*, "# " — заголовок */
static int md_n, md_max, md_eb, md_ei;
static char *md_o;
static void md_put(const char *s, int l) { while (l-- > 0 && md_n < md_max - 8) md_o[md_n++] = *s++; }
static void md_state(int b, int it)                         /* перейти к оформлению b/it (закрыть, потом открыть) */
{
    if (md_ei && !it) { md_put("*", 1); md_ei = 0; }
    if (md_eb && !b) { md_put("**", 2); md_eb = 0; }
    if (b && !md_eb) { md_put("**", 2); md_eb = 1; }
    if (it && !md_ei) { md_put("*", 1); md_ei = 1; }
}
static int xattr_on(const char *x, const char *e)            /* <w:b/> или <w:b w:val="1"> — да; val="0"/"false" — нет */
{
    for (const char *p = x; p + 6 < e; p++) if (!memcmp(p, "w:val=\"", 7)) return !(p[7] == '0' || p[7] == 'f');
    return 1;
}
static int docx_md(const char *x, int xl, char *out, int max)
{
    md_o = out; md_n = 0; md_max = max; md_eb = md_ei = 0;
    int rb = 0, ri = 0, head = 0, in_rpr = 0;
    for (int i = 0; i < xl; ) {
        if (x[i] == '<') {
            int j = i; while (j < xl && x[j] != '>') j++;
            const char *t = x + i;
            if (!memcmp(t, "<w:p>", 5) || !memcmp(t, "<w:p ", 5)) { head = 0; }
            else if (!memcmp(t, "</w:p>", 6)) { md_state(0, 0); md_put("\n", 1); head = 0; }
            else if (!memcmp(t, "<w:pStyle ", 10)) {
                for (const char *p = t; p < x + j; p++) if (!memcmp(p, "Heading", 7) || !memcmp(p, "heading", 7) || !memcmp(p, "Title", 5)) { if (!head) md_put("# ", 2); head = 1; break; }
            }
            else if (!memcmp(t, "<w:r>", 5) || !memcmp(t, "<w:r ", 5)) { rb = ri = 0; }
            else if (!memcmp(t, "<w:rPr", 6)) in_rpr = x[j - 1] != '/';
            else if (!memcmp(t, "</w:rPr>", 8)) in_rpr = 0;
            else if (in_rpr && (!memcmp(t, "<w:b/>", 6) || !memcmp(t, "<w:b ", 5))) rb = xattr_on(t, x + j);
            else if (in_rpr && (!memcmp(t, "<w:i/>", 6) || !memcmp(t, "<w:i ", 5))) ri = xattr_on(t, x + j);
            else if (!memcmp(t, "<w:tab/>", 8)) md_put("\t", 1);
            else if (!memcmp(t, "<w:br", 5)) { md_state(0, 0); md_put("\n", 1); }
            i = j + 1;
            continue;
        }
        if (x[i] == '\r' || x[i] == '\n') { i++; continue; }
        md_state(head ? 0 : rb, ri);                         /* в заголовке жирный не нужен */
        if (x[i] == '&') { char e[4]; int u, k = entity(x + i, e, &u); md_put(e, k); i += u; continue; }
        md_put(x + i, 1); i++;
    }
    while (md_n && out[md_n - 1] == '\n') md_n--;
    out[md_n++] = '\n';
    return md_n;
}

/* RTF -> текст: убрать {\*...}, таблицы шрифтов и цветов, команды; \par — абзац */
static int rtf_text(const char *s, int sl, char *out, int max)
{
    int n = 0, depth = 0, skip_at = -1;
    int b = 0, it = 0, fs = 24, line_start = 1, head = 0;      /* (с 3.1) жирный, курсив, размер — в метки Markdown */
    static u8 sb[64], si[64], sfs[64];
    md_o = out; md_n = 0; md_max = max; md_eb = md_ei = 0;
#define RTF_TEXT(ch) do { if (line_start) { line_start = 0; head = fs >= 32; if (head) md_put("# ", 2); } md_state(head ? 0 : b, it); md_put(ch, 1); n = md_n; } while (0)
    for (int i = 0; i < sl && n < max - 4; ) {
        char c = s[i];
        if (c == '{') { if (depth < 0) depth = 0; if (depth < 63) { sb[depth] = b; si[depth] = it; sfs[depth] = fs; } depth++; i++; if (skip_at < 0 && (!memcmp(s + i, "\\*", 2) || !memcmp(s + i, "\\fonttbl", 8) || !memcmp(s + i, "\\colortbl", 9) || !memcmp(s + i, "\\stylesheet", 11) || !memcmp(s + i, "\\info", 5) || !memcmp(s + i, "\\pict", 5))) skip_at = depth; continue; }
        if (c == '}') { if (depth == skip_at) skip_at = -1; depth--; if (depth >= 0 && depth < 63) { b = sb[depth]; it = si[depth]; fs = sfs[depth]; } i++; continue; }
        if (c == '\\') {
            i++;
            if (s[i] == '\\' || s[i] == '{' || s[i] == '}') { if (skip_at < 0) RTF_TEXT(&s[i]); i++; continue; }
            if (s[i] == '\'') {                                 /* \'hh — буква Windows-1252 */
                int v = 0;
                for (int k = 1; k <= 2; k++) { char h = s[i + k] | 32; v = v * 16 + (h >= 'a' ? h - 'a' + 10 : h - '0'); }
                i += 3;
                if (skip_at < 0) { char u8b[4]; int k = put_utf8(u8b, v); for (int q = 0; q < k; q++) RTF_TEXT(&u8b[q]); }
                continue;
            }
            if (s[i] == '\n' || s[i] == '\r') {                /* "\" + конец строки = новый абзац (так пишет TextEdit) */
                i++;
                if (skip_at < 0) { md_state(0, 0); md_put("\n", 1); n = md_n; line_start = 1; }
                continue;
            }
            char w[32]; int wl = 0;
            while (i < sl && ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z')) { if (wl < 31) w[wl++] = s[i]; i++; }   /* длинные слова (\cocoatextscaling) — целиком */
            w[wl] = 0;
            int neg = 0, num = 0, has = 0;
            if (s[i] == '-') { neg = 1; i++; }
            while (i < sl && s[i] >= '0' && s[i] <= '9') { num = num * 10 + s[i++] - '0'; has = 1; }
            if (s[i] == ' ') i++;
            if (skip_at >= 0) continue;
            if (!strcmp(w, "par") || !strcmp(w, "line")) { md_state(0, 0); md_put("\n", 1); n = md_n; line_start = 1; }
            else if (!strcmp(w, "tab")) RTF_TEXT("\t");
            else if (!strcmp(w, "u") && has) { char u8b[4]; int k = put_utf8(u8b, neg ? 65536 - num : num); for (int q = 0; q < k; q++) RTF_TEXT(&u8b[q]); if (s[i] == '?') i++; }
            else if (!strcmp(w, "b")) b = !has || num != 0;
            else if (!strcmp(w, "i")) it = !has || num != 0;
            else if (!strcmp(w, "plain")) { b = it = 0; fs = 24; }
            else if (!strcmp(w, "fs") && has) fs = num;
            continue;
        }
        if (c == '\r' || c == '\n') { i++; continue; }
        if (skip_at < 0) RTF_TEXT(&s[i]);
        i++;
    }
    md_state(0, 0);
    return md_n;
#undef RTF_TEXT
}

/* Блокнот: файл Word/LibreOffice/RTF -> текст. Длина; -1 — не такой файл; -2 — не смогли */
static int read_utf8(const char *path, char *out, int max);
int office_read_text(const char *path, char *out, int max)
{
    char *tmp = (char *)XBUF + 0x300000;                /* UTF-8 -> наши коды букв (как у Блокнота) */
    int n = read_utf8(path, tmp, max < 0x100000 ? max : 0x100000);
    if (n < 0) return n;
    tmp[n] = 0;
    utf8_to_codes(tmp, out, max);
    return strlen(out);
}
static int read_utf8(const char *path, char *out, int max)
{
    int docx = ends(path, ".docx"), odt = ends(path, ".odt"), rtf = ends(path, ".rtf");
    if (!docx && !odt && !rtf) return -1;
    int zl = fs_read_file(path, ZBUF, ZMAX);
    if (zl <= 0) return -2;
    if (rtf) return rtf_text((const char *)ZBUF, zl, out, max);
    int xl = zip_get(ZBUF, zl, docx ? "word/document.xml" : "content.xml", XBUF, 0x300000);
    if (xl <= 0) return -2;
    return docx ? docx_md((const char *)XBUF, xl, out, max)
                : xml_text((const char *)XBUF, xl, out, max, "</text:p>", "<text:tab");
}

/* ---------- запись: zip без сжатия ---------- */
static u32 crc_tab[256];
static u32 crc32(const u8 *p, int n)
{
    if (!crc_tab[1]) for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1; crc_tab[i] = c; }
    u32 c = 0xFFFFFFFF;
    while (n--) c = crc_tab[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}
static void w16(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; }
static void w32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static struct { const char *name; u32 off, size, crc; } zent[4];
static int zn, zpos;
static void zip_add(const char *name, const u8 *d, int n)
{
    u8 *p = ZBUF + zpos;
    int nl = strlen(name);
    u32 c = crc32(d, n);
    memset(p, 0, 30);
    w32(p, 0x04034b50); w16(p + 4, 20); w32(p + 14, c); w32(p + 18, n); w32(p + 22, n); w16(p + 26, nl);
    memcpy(p + 30, name, nl);
    memcpy(p + 30 + nl, d, n);
    zent[zn].name = name; zent[zn].off = zpos; zent[zn].size = n; zent[zn].crc = c; zn++;
    zpos += 30 + nl + n;
}
static int zip_finish(void)
{
    u32 cd = zpos;
    for (int i = 0; i < zn; i++) {
        u8 *p = ZBUF + zpos;
        int nl = strlen(zent[i].name);
        memset(p, 0, 46);
        w32(p, 0x02014b50); w16(p + 4, 20); w16(p + 6, 20); w32(p + 16, zent[i].crc); w32(p + 20, zent[i].size); w32(p + 24, zent[i].size);
        w16(p + 28, nl); w32(p + 42, zent[i].off);
        memcpy(p + 46, zent[i].name, nl);
        zpos += 46 + nl;
    }
    u8 *p = ZBUF + zpos;
    memset(p, 0, 22);
    w32(p, 0x06054b50); w16(p + 8, zn); w16(p + 10, zn); w32(p + 12, zpos - cd); w32(p + 16, cd);
    return zpos + 22;
}
static int xml_esc(char *o, const char *s, int n)
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (c == '&') { memcpy(o + k, "&amp;", 5); k += 5; }
        else if (c == '<') { memcpy(o + k, "&lt;", 4); k += 4; }
        else if (c == '>') { memcpy(o + k, "&gt;", 4); k += 4; }
        else if (c == '\t') { static const char tb[] = "</w:t><w:tab/><w:t xml:space=\"preserve\">"; memcpy(o + k, tb, sizeof(tb) - 1); k += sizeof(tb) - 1; }
        else k += put_utf8(o + k, code_to_cp((u8)c));      /* наш код буквы -> UTF-8 */
    }
    return k;
}
/* (с 3.1) строка с метками Markdown -> куски: f(текст, длина, жирный, курсив) */
static void md_runs(const char *t, int l, void (*f)(const char *, int, int, int))
{
    int b = 0, it = 0, st = 0;
    for (int i = 0; i <= l; i++) {
        int m = i < l && t[i] == '*' ? (i + 1 < l && t[i + 1] == '*' ? 2 : 1) : 0;
        if (i == l || m) {
            if (i > st) f(t + st, i - st, b, it);
            if (m == 2) b ^= 1; else if (m == 1) it ^= 1;
            i += m ? m - 1 : 0;
            st = i + 1;
        }
    }
}
static char *wr_x; static int wr_n, wr_head;
static void docx_run(const char *t, int l, int b, int it)
{
    ksprintf(wr_x + wr_n, "<w:r><w:rPr>%s%s%s</w:rPr><w:t xml:space=\"preserve\">", b || wr_head ? "<w:b/>" : "", it ? "<w:i/>" : "", wr_head ? "<w:sz w:val=\"32\"/>" : "");
    wr_n += strlen(wr_x + wr_n);
    wr_n += xml_esc(wr_x + wr_n, t, l);
    memcpy(wr_x + wr_n, "</w:t></w:r>", 12); wr_n += 12;
}
static void rtf_run(const char *t, int l, int b, int it)
{
    int any = b || it || wr_head;                         /* пробел после команд — только если они есть */
    ksprintf(wr_x + wr_n, "{%s%s%s%s", b || wr_head ? "\\b" : "", it ? "\\i" : "", wr_head ? "\\fs32" : "", any ? " " : "");
    wr_n += strlen(wr_x + wr_n);
    for (int i = 0; i < l; i++) {
        u8 c = t[i];
        if (c == '\t') { memcpy(wr_x + wr_n, "\\tab ", 5); wr_n += 5; continue; }
        if (c == '\\' || c == '{' || c == '}') { wr_x[wr_n++] = '\\'; wr_x[wr_n++] = c; continue; }
        if (c < 0x80) { wr_x[wr_n++] = c; continue; }
        u32 cp = code_to_cp(c);
        ksprintf(wr_x + wr_n, "\\u%d?", cp > 32767 ? (int)cp - 65536 : (int)cp); wr_n += strlen(wr_x + wr_n);
    }
    wr_x[wr_n++] = '}';
}
static int md_head(const char **t, int *l)                   /* "# " в начале строки — заголовок */
{
    if (*l >= 2 && (*t)[0] == '#') { int k = 0; while (k < *l && ((*t)[k] == '#' || (*t)[k] == ' ')) k++; *t += k; *l -= k; return 1; }
    return 0;
}

/* Блокнот: сохранить текст как .docx или .rtf. 1 — сохранили, 0 — ошибка, -1 — не такой файл */
int office_write_text(const char *path, const char *t, int len)
{
    char *x = (char *)XBUF;
    int n = 0;
    if (ends(path, ".rtf")) {
        ksprintf(x, "{\\rtf1\\ansi\\ansicpg1252\\deff0{\\fonttbl{\\f0 Helvetica;}}\\f0\\fs24 ");
        wr_x = x; wr_n = strlen(x);
        for (int i = 0; i < len; ) {                          /* по строкам: метки Markdown -> \b \i \fs32 */
            int e = i; while (e < len && t[e] != '\n') e++;
            const char *ln = t + i; int l = e - i;
            if (wr_n + l * 8 + 64 > XMAX) break;
            wr_head = md_head(&ln, &l);
            md_runs(ln, l, rtf_run);
            if (e < len) { memcpy(wr_x + wr_n, "\\par\n", 5); wr_n += 5; }
            i = e + 1;
        }
        n = wr_n;
        x[n++] = '}';
        return fs_write_file(path, x, n) ? 1 : 0;
    }
    if (!ends(path, ".docx")) return -1;
    static const char ct[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/></Types>";
    static const char rels[] = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>";
    ksprintf(x, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>");
    n = strlen(x);
    for (int i = 0; i <= len; ) {
        int e = i;
        while (e < len && t[e] != '\n') e++;
        if (n + (e - i) * 6 + 200 > XMAX) break;
        const char *ln = t + i; int l = e - i;
        memcpy(x + n, "<w:p>", 5); n += 5;
        wr_x = x; wr_n = n;
        wr_head = md_head(&ln, &l);                          /* (с 3.1) оформление: жирный, курсив, заголовок */
        md_runs(ln, l, docx_run);
        n = wr_n;
        memcpy(x + n, "</w:p>", 6); n += 6;
        i = e + 1;
        if (e >= len) break;
    }
    { static const char e[] = "</w:body></w:document>"; memcpy(x + n, e, sizeof(e) - 1); n += sizeof(e) - 1; }
    zn = 0; zpos = 0;
    zip_add("[Content_Types].xml", (const u8 *)ct, sizeof(ct) - 1);
    zip_add("_rels/.rels", (const u8 *)rels, sizeof(rels) - 1);
    zip_add("word/document.xml", (const u8 *)x, n);
    int zl = zip_finish();
    return fs_write_file(path, ZBUF, zl) ? 1 : 0;
}

/* Таблица: .xlsx -> клетки (первый лист). set(строка, столбец, текст). Сколько клеток; -1 — ошибка */
int office_read_xlsx(const char *path, void (*set)(int r, int c, const char *v))
{
    int zl = fs_read_file(path, ZBUF, ZMAX);
    if (zl <= 0) return -1;
    char *ss = (char *)XBUF, *sh = (char *)XBUF + 0x200000;
    int sl = zip_get(ZBUF, zl, "xl/sharedStrings.xml", (u8 *)ss, 0x200000 - 1);
    if (sl < 0) sl = 0;
    ss[sl] = 0;
    int hl = zip_get(ZBUF, zl, "xl/worksheets/sheet1.xml", (u8 *)sh, 0x200000 - 1);
    if (hl <= 0) return -1;
    sh[hl] = 0;
    u32 *soff = (u32 *)(XBUF + 0x3F0000);           /* где начинается каждая общая строка <si> (рабочая память, до 2000) */
    int ns = 0;
    for (int i = 0; i < sl && ns < 2000; i++) if (!memcmp(ss + i, "<si>", 4) || !memcmp(ss + i, "<si ", 4)) soff[ns++] = i;
    int cells = 0;
    for (char *p = sh; (p = strstr(p, "<c ")) != 0; ) {
        char *ce = p; while (*ce && *ce != '>') ce++;
        int selfclose = ce > p && ce[-1] == '/';
        char *r = strstr(p, " r=\"");
        int row = 0, col = 0;
        if (r && r < ce) { r += 4; while (*r >= 'A' && *r <= 'Z') col = col * 26 + *r++ - 'A' + 1; while (*r >= '0' && *r <= '9') row = row * 10 + *r++ - '0'; }
        char *ty = strstr(p, " t=\"");
        int shared = ty && ty < ce && ty[4] == 's', inl = ty && ty < ce && ty[4] == 'i';
        p = ce + 1;
        if (selfclose || !row || !col) continue;
        char *end = strstr(p, "</c>");
        if (!end) break;
        char val[64]; int vn = 0;
        char *f = strstr(p, "<f>"), *v = strstr(p, "<v>"), *is = strstr(p, "<t");
        if (f && f < end) {                          /* формула — как в Таблице: "=..." */
            val[vn++] = '=';
            for (char *q = f + 3; *q && *q != '<' && vn < 63; q++) val[vn++] = *q;
        } else if (inl && is && is < end) {
            while (*is && *is != '>') is++;
            for (char *q = is + 1; *q && *q != '<' && vn < 63; q++) val[vn++] = *q;
        } else if (v && v < end) {
            char *q = v + 3;
            if (shared) {
                int k = 0; while (*q >= '0' && *q <= '9') k = k * 10 + *q++ - '0';
                if (k < ns) {
                    char *s = ss + soff[k], *se = strstr(s, "</si>");
                    for (char *t = s; t && se && t < se && vn < 63; ) {   /* все <t>...</t> внутри <si> */
                        t = strstr(t, "<t"); if (!t || t >= se) break;
                        while (*t && *t != '>') t++;
                        for (t++; *t && *t != '<' && vn < 63; t++) val[vn++] = *t;
                    }
                }
            } else for (; *q && *q != '<' && vn < 63; q++) val[vn++] = *q;
        }
        val[vn] = 0;
        char clean[64]; int cn = 0;                   /* &amp; и т.п. */
        for (int i = 0; val[i] && cn < 60; ) { if (val[i] == '&') { int u; cn += entity(val + i, clean + cn, &u); i += u; } else clean[cn++] = val[i++]; }
        clean[cn] = 0;
        if (cn) { set(row - 1, col - 1, clean); cells++; }
        p = end + 4;
    }
    return cells;
}

/* ============================================================
   (4.7) Простой текст: на диске — UTF-8, как у всех, в Блокноте —
   наши коды букв. И документы под паролем.
   ============================================================ */
/* Файл -> текст. Длина; -1 — нет файла; -2 — не прочли документ; -3 — это не текст;
   -4 — больше 64 КБ.
   Знаки, которых у нас нет, теряются: doc_lossy = 1 (тогда не сохраняем поверх сами) */
int doc_lossy;
static int raw_codes(const char *path) { return ends(path, ".c") || ends(path, ".h") || ends(path, ".bas") || ends(path, ".sh") || !memcmp(path, "/etc/", 5); }
static int disk_utf8;                                   /* открытый файл был в UTF-8 */
static int decode(char *in, int n, char *out, int max)
{
    in[n] = 0;
    if (n > 2 && !memcmp(in, "\xEF\xBB\xBF", 3)) in += 3, n -= 3;
    disk_utf8 = text_is_utf8(in, n);
    if (!disk_utf8) { if (n > max) return -4; memcpy(out, in, n); return n; }
    utf8_to_codes(in, out, max);
    int l = strlen(out), k = 0;
    if (l >= max - 1) return -4;                          /* обрезать нельзя: сохранили бы кусок */
    for (int i = 0; i < l; i++) { char u[4]; int m = put_utf8(u, (u8)out[i] < 0x80 ? (u8)out[i] : code_to_cp((u8)out[i])); if (memcmp(in + k, u, m)) { doc_lossy = 1; break; } k += m; }
    if (k != n) doc_lossy = 1;
    return l;
}
int doc_read(const char *path, char *out, int max)
{
    doc_lossy = 0; disk_utf8 = 0;
    int n = office_read_text(path, out, max);
    if (n != -1) return n;
    char *in = (char *)XBUF;
    n = fs_read_file(path, in, XMAX - 1);
    if (n < 0) return -1;
    for (int i = 0; i < n && i < 4096; i++) if (!in[i]) return -3;      /* нулевой байт бывает только не в тексте */
    return decode(in, n, out, max);
}
static int encode(const char *t, int len, char *o)
{
    int k = 0;
    for (int i = 0; i < len; i++) k += put_utf8(o + k, (u8)t[i] < 0x80 ? (u8)t[i] : code_to_cp((u8)t[i]));
    return k;
}
int doc_write(const char *path, const char *t, int len)
{
    int o = office_write_text(path, t, len);
    if (o != -1) return o;
    if (raw_codes(path) && !disk_utf8) return fs_write_file(path, t, len) ? 1 : 0;   /* программы и настройки — как были */
    return fs_write_file(path, XBUF, encode(t, len, (char *)XBUF)) ? 1 : 0;
}

/* Документ под паролем: "RXDOCLK1", повторы 4, соль 16, число 12, печать 16, дальше
   текст (UTF-8), закрытый AES-128-GCM. Ключ — из пароля (PBKDF2, pwhash.c).
   Неверный пароль или испорченный файл — печать не сойдётся. */
#define DL_HEAD 56
static u8 dl_key[16], dl_top[28];
int doc_locked(const char *path)
{
    char h[8];
    return fs_read_at(path, 0, h, 8) == 8 && !memcmp(h, "RXDOCLK1", 8);
}
static void dl_make(const char *pass) { kdf(pass, strlen(pass), dl_top + 12, 16, (u32)dl_top[8] << 24 | dl_top[9] << 16 | dl_top[10] << 8 | dl_top[11], dl_key, 16); }
/* pass — новый пароль; 0 — тем же ключом (сохранить ещё раз) */
int doc_lock_write(const char *path, const char *t, int len, const char *pass)
{
    if (pass) {
        u32 it = kdf_iter();
        memcpy(dl_top, "RXDOCLK1", 8);
        dl_top[8] = it >> 24; dl_top[9] = it >> 16; dl_top[10] = it >> 8; dl_top[11] = it;
        random_bytes(dl_top + 12, 16);
        dl_make(pass);
    }
    u8 *plain = XBUF, *f = XBUF + 0x100000;
    int n = encode(t, len, (char *)plain);
    memcpy(f, dl_top, 28);
    random_bytes(f + 28, 12);
    struct aes128 a;
    aes128_init(&a, dl_key);
    aes_gcm(&a, f + 28, f, 28, plain, f + DL_HEAD, n, f + 40, 1);
    int ok = fs_write_file(path, f, n + DL_HEAD);
    wipe(plain, n); wipe(&a, sizeof a);
    return ok ? 1 : 0;
}
int doc_unlock(const char *path, const char *pass, char *out, int max)      /* длина; -1 — пароль не подошёл */
{
    u8 *f = XBUF + 0x100000, *plain = XBUF, top0[28], key0[16];
    int n = fs_read_file(path, f, 0x100000);
    if (n < DL_HEAD || memcmp(f, "RXDOCLK1", 8)) return -1;
    if (((u32)f[8] << 24 | f[9] << 16 | f[10] << 8 | f[11]) > 5000000u) return -1;   /* чужой файл не заставит считать вечно */
    memcpy(top0, dl_top, 28); memcpy(key0, dl_key, 16);
    memcpy(dl_top, f, 28);
    dl_make(pass);
    struct aes128 a;
    aes128_init(&a, dl_key);
    int ok = aes_gcm(&a, f + 28, f, 28, f + DL_HEAD, plain, n - DL_HEAD, f + 40, 0);
    wipe(&a, sizeof a);
    if (!ok) { memcpy(dl_top, top0, 28); memcpy(dl_key, key0, 16); wipe(key0, 16); return -1; }   /* открытый сейчас документ остаётся со своим ключом */
    wipe(key0, 16);
    doc_lossy = 0;
    int l = decode((char *)plain, n - DL_HEAD, out, max);
    wipe(plain, n);
    return l;
}
