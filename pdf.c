/* ============================================================
   pdf.c — PDF -> текст (в модуле /sys/ext.bin).

   PDF — это "объекты", а страницы нарисованы командами в
   "потоках" (stream ... endstream), обычно сжатых тем же deflate,
   что и PNG (/FlateDecode). Текст в командах выглядит так:
       (Hello) Tj            — напечатать строку
       [(Hel) -20 (lo)] TJ   — строку кусками (числа — сдвиги)
       0 -14 Td, T*, '       — перейти на новую строку
   Мы распаковываем потоки страниц, вынимаем строки в скобках и
   расставляем переводы строк. Картинки, шрифты и PDF со "своими"
   кодировками букв (часто — русский текст) так не прочитать —
   это "простой" PDF-просмотр.
   Команда pdf ФАЙЛ, или двойной щелчок по .pdf в Files:
   текст открывается в окне Reader.
   ============================================================ */
#include "runix.h"

int zlib_inflate(const u8 *src, int len, u8 *dst, int max);

#define PDF_BUF ((u8 *)0xC00000)        /* сам файл (до 4 МБ) */
#define PDF_MAX 0x400000
#define UNZ     ((u8 *)0x1000000)       /* распакованный поток (до 4 МБ) */
#define UNZ_MAX 0x400000
#define OUT     ((char *)0x1400000)     /* получившийся текст (до 1 МБ) */
#define OUT_MAX 0xFF000

static int on;                          /* сколько букв в OUT */
static int col;                         /* сколько букв в текущей строке */

static void out_c(char c)
{
    if (on >= OUT_MAX - 2) return;
    if (c == '\n') { if (on && OUT[on - 1] == '\n' && on > 1 && OUT[on - 2] == '\n') return; col = 0; }
    else col++;
    OUT[on++] = c;
}

static int is_ws(int c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0; }

/* Разобрать поток команд страницы */
static void content(const u8 *s, int n)
{
    double last_num = 0;
    for (int i = 0; i < n; ) {
        int c = s[i];
        if (c == '(') {                                     /* строка в скобках */
            int depth = 1;
            i++;
            while (i < n && depth) {
                int ch = s[i++];
                if (ch == '\\' && i < n) {
                    int e = s[i++];
                    if (e == 'n') ch = '\n'; else if (e == 'r') ch = ' '; else if (e == 't') ch = ' ';
                    else if (e >= '0' && e <= '7') {        /* \ddd — восьмеричный код */
                        int v = e - '0';
                        for (int k = 0; k < 2 && i < n && s[i] >= '0' && s[i] <= '7'; k++) v = v * 8 + s[i++] - '0';
                        ch = v;
                    } else ch = e;
                } else if (ch == '(') depth++;
                else if (ch == ')') { if (!--depth) break; }
                if (ch == '\n') out_c(' ');
                else if (ch >= 32 && ch < 127) out_c((char)ch);
                else if (ch == 0x93 || ch == 0x94) out_c('"');      /* “ ” в WinAnsi */
                else if (ch == 0x92 || ch == 0x91) out_c('\'');
                else if (ch == 0x96 || ch == 0x97) out_c('-');
                else if (ch >= 0xC0) out_c('?');
            }
            continue;
        }
        if (c == '<' && i + 1 < n && s[i + 1] == '<') { i += 2; continue; }   /* словарь — пропустить скобки */
        if (c == '<') {                                     /* <48656C6C6F> — строка в hex */
            i++;
            int v = 0, half = 0;
            while (i < n && s[i] != '>') {
                int h = s[i++], d = h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : -1;
                if (d < 0) continue;
                v = v * 16 + d;
                if (++half == 2) { if (v >= 32 && v < 127) out_c((char)v); v = 0; half = 0; }
            }
            i++;
            continue;
        }
        if ((c >= '0' && c <= '9') || c == '-' || c == '.') {    /* число: в TJ большое отрицательное — это пробел */
            int neg = c == '-';
            double v = 0, f = 0, k = 0.1;
            if (neg || c == '.') i++;
            while (i < n && s[i] >= '0' && s[i] <= '9') v = v * 10 + s[i++] - '0';
            if (i < n && s[i] == '.') { i++; while (i < n && s[i] >= '0' && s[i] <= '9') { f += (s[i++] - '0') * k; k /= 10; } }
            last_num = neg ? -(v + f) : v + f;
            continue;
        }
        if (c == ']' ) { i++; continue; }
        if (c >= 'A' && c <= 'z') {                         /* команда */
            int st = i;
            while (i < n && !is_ws(s[i]) && s[i] != '(' && s[i] != '[' && s[i] != '<' && s[i] != '/') i++;
            int l = i - st;
            const u8 *w = s + st;
            if ((l == 2 && (!memcmp(w, "Td", 2) || !memcmp(w, "TD", 2))) && last_num != 0) out_c('\n');   /* сдвиг вниз — новая строка */
            else if (l == 2 && !memcmp(w, "T*", 2)) out_c('\n');
            else if (l == 2 && !memcmp(w, "ET", 2)) out_c('\n');
            else if (l == 2 && !memcmp(w, "Tm", 2)) out_c('\n');
            else if (l == 2 && !memcmp(w, "TJ", 2)) out_c(' ');
            continue;
        }
        if (c == '\'' || c == '"') out_c('\n');
        if (c == '[') {                                     /* в TJ: пробел, если сдвиг большой */
            i++;
            continue;
        }
        i++;
        (void)last_num;
    }
}

static int find(const u8 *b, int n, int from, const char *w)
{
    int l = strlen(w);
    for (int i = from; i + l <= n; i++) if (b[i] == w[0] && !memcmp(b + i, w, l)) return i;
    return -1;
}

/* Перевести PDF в текст; out_path — куда записать (.txt). Страниц (потоков) или -1 */
int pdf_to_text(const char *path, const char *out_path, const char **err)
{
    int n = fs_read_file(path, PDF_BUF, PDF_MAX);
    if (n < 0) { *err = fs_error(); return -1; }
    if (n < 8 || memcmp(PDF_BUF, "%PDF", 4)) { *err = "this is not a PDF file"; return -1; }
    on = 0; col = 0;
    int streams = 0;
    for (int p = 0; ; ) {
        int s = find(PDF_BUF, n, p, "stream");
        if (s < 0) break;
        if (s >= 3 && !memcmp(PDF_BUF + s - 3, "end", 3)) { p = s + 6; continue; }
        int d = s - 1;                                      /* словарь потока — перед словом stream */
        while (d > 0 && !(PDF_BUF[d] == '<' && PDF_BUF[d - 1] == '<')) d--;
        int dict_len = s - d;
        const u8 *dict = PDF_BUF + d;
        int data = s + 6;
        if (data < n && PDF_BUF[data] == '\r') data++;
        if (data < n && PDF_BUF[data] == '\n') data++;
        int e = find(PDF_BUF, n, data, "endstream");
        if (e < 0) break;
        p = e + 9;
        int skip = 0;                                       /* не страница: картинка, шрифт, служебное */
        static const char *bad[] = { "/Image", "/FontFile", "/Length1", "/ObjStm", "/XRef", "/Metadata", "/DCTDecode", "/XObject", 0 };
        for (int k = 0; bad[k]; k++) if (find(dict, dict_len, 0, bad[k]) >= 0) skip = 1;
        if (skip) continue;
        int len = e - data;
        if (find(dict, dict_len, 0, "/FlateDecode") >= 0) {
            len = zlib_inflate(PDF_BUF + data, len, UNZ, UNZ_MAX);
            if (len <= 0) continue;
            content(UNZ, len);
        } else content(PDF_BUF + data, len);
        out_c('\n');
        streams++;
    }
    if (!on) { *err = "no text found (scanned pages or special fonts)"; return -1; }
    if (!fs_write_file(out_path, OUT, on)) { *err = fs_error(); return -1; }
    return streams;
}

void cmd_pdf(char *arg)
{
    if (!arg[0]) { kprintf("Usage: pdf FILE.pdf   (the text opens in the Reader window)\n"); return; }
    const char *err;
    int s = pdf_to_text(arg, "/tmp/pdf.txt", &err);
    if (s < 0) { kprintf("pdf: %s\n", err); return; }
    kprintf("PDF: %d parts, %d letters of text -> /tmp/pdf.txt\n", s, on);
    if (vga_is_graphics()) reader_open("/tmp/pdf.txt");
    else kprintf("Read it: cat /tmp/pdf.txt, or on the desktop: read /tmp/pdf.txt\n");
}

/* Двойной щелчок по .pdf в Files */
void pdf_open(const char *path)
{
    const char *err;
    if (pdf_to_text(path, "/tmp/pdf.txt", &err) < 0) { notify(err); return; }
    reader_open("/tmp/pdf.txt");
}
