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
#include "box/box.h"

/* Распаковать данные zlib (2 байта заголовка + deflate) — для PDF. Длина или 0 */
int zlib_inflate(const u8 *src, int len, u8 *dst, int max)
{
    if (len < 3) return 0;
    return inflate(src + 2, len - 2, dst, max);
}

#define PDF_BUF ((u8 *)0xC00000)        /* сам файл (до 4 МБ) */
#define PDF_MAX 0x400000
#define OUT     ((char *)0x1400000)     /* получившийся текст (до 1 МБ) */
#define OUT_MAX 0xFF000
static int on;                          /* сколько букв в OUT */

/* Перевести PDF в текст (разбор — pdftext.c в коробке); out_path — куда записать (.txt). Страниц (потоков) или -1 */
int pdf_to_text(const char *path, const char *out_path, const char **err)
{
    int parts = 0, n = fs_read_file(path, PDF_BUF, PDF_MAX);
    if (n < 0) { *err = fs_error(); return -1; }
    on = pdf_text(PDF_BUF, n, OUT, OUT_MAX, &parts, err);
    if (!on) return -1;
    if (!fs_write_file(out_path, OUT, on)) { *err = fs_error(); return -1; }
    return parts;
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
