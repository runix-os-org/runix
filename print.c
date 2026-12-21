/* ============================================================
   print.c — печать (с 3.1, в модуле; с 4.1 — через пакет "printer").

   Сама печать (PDF + IPP) теперь — программа /bin/printer из
   Магазина (ruinst install printer): ставится, только если нужна,
   и хранится сжатой. Здесь — только задание для неё:
   /var/print-job.txt в UTF-8, первая строка "RUNIXPRINT вид имя".

     print setup АДРЕС     принтер: 192.168.1.50 или имя (порт 631)
     print ФАЙЛ            напечатать текст, .docx, .rtf, .odt, .csv, .slides
     print pdf ФАЙЛ ВЫХОД  только сделать PDF (печать "в файл")
   Блокнот, Таблица, Слайды: Ctrl+P.
   ============================================================ */
#include "runix.h"

#define JOB "/var/print-job.txt"
#define JBUF ((u8 *)0x1600000)              /* задание в UTF-8 — до 1 МБ */
#define JMAX 0x100000

static const char *printer_prog(void)       /* где стоит программа (или 0) */
{
    static const char *const where[] = { "/bin/printer", "/data/bin/printer", "/usb/bin/printer", "/mac/bin/printer", 0 };
    u32 sz;
    for (int i = 0; where[i]; i++) if (fs_stat(where[i], &sz) == 1) return where[i];
    return 0;
}
int printer_installed(void) { return printer_prog() != 0; }

/* записать задание. utf8: текст уже в UTF-8; иначе — в наших кодах. kind: 0 текст, 1 таблица (CSV), 2 слайды */
static int write_job(const char *t, int len, int utf8, int kind, const char *name)
{
    static const char *const kinds[] = { "text", "table", "slides" };
    int n = 0;
    char head[120];
    ksprintf(head, "RUNIXPRINT %s ", kinds[kind < 0 || kind > 2 ? 0 : kind]);
    memcpy(JBUF, head, strlen(head)); n = strlen(head);
    for (const char *q = name; *q && n < 100; q++) {             /* имя: наши коды -> UTF-8 */
        int cp = code_to_cp((u8)*q);
        if (cp < 0x80) JBUF[n++] = cp < ' ' ? '_' : cp;
        else if (cp < 0x800) { JBUF[n++] = 0xC0 | cp >> 6; JBUF[n++] = 0x80 | (cp & 63); }
        else { JBUF[n++] = 0xE0 | cp >> 12; JBUF[n++] = 0x80 | (cp >> 6 & 63); JBUF[n++] = 0x80 | (cp & 63); }
    }
    JBUF[n++] = '\n';
    for (int i = 0; i < len && n < JMAX - 4; i++) {
        u8 c = t[i];
        if (utf8 || c < 0x80) { JBUF[n++] = c; continue; }
        int cp = code_to_cp(c);
        if (cp < 0x800) { JBUF[n++] = 0xC0 | cp >> 6; JBUF[n++] = 0x80 | (cp & 63); }
        else { JBUF[n++] = 0xE0 | cp >> 12; JBUF[n++] = 0x80 | (cp >> 6 & 63); JBUF[n++] = 0x80 | (cp & 63); }
    }
    return fs_write_file(JOB, JBUF, n);
}

/* Блокнот, Таблица, Слайды (Ctrl+P): текст в наших кодах -> окно программы "Принтер".
   1 — пошло печататься, 0 — нет программы (сказали, где взять) */
int print_job(const char *t, int len, int kind, const char *name)
{
    const char *p = printer_prog();
    if (!p) { notify("To print, install Printer: Store -> Printer (ruinst install printer)"); return 0; }
    if (!write_job(t, len, 0, kind, name)) { notify("Can not write /var/print-job.txt"); return 0; }
    return pwin_start(p, JOB) >= 0;
}
int print_text(const char *t, int len, const char *name) { return print_job(t, len, 0, name); }   /* как было в 3.1 */

void cmd_print(char *arg)
{
    while (*arg == ' ') arg++;
    const char *p = printer_prog();
    if (!p) { kprintf("Printing needs the Printer package: ruinst install printer\n"); return; }
    if (!*arg || !memcmp(arg, "setup", 5)) { prog_run(p, arg); return; }
    int to_pdf = !memcmp(arg, "pdf ", 4);
    char *file = to_pdf ? arg + 4 : arg, *dst = 0;
    while (*file == ' ') file++;
    if (to_pdf) { dst = file; while (*dst && *dst != ' ') dst++; if (*dst) *dst++ = 0; while (*dst == ' ') dst++; }
    if (!file[0] || (to_pdf && !dst[0])) { kprintf("Usage:\n  print setup ADDRESS   the printer (IPP, port 631)\n  print FILE            print a text, .docx, .rtf, .odt, .csv or .slides file\n  print pdf FILE OUT    make a PDF file instead\n"); return; }
    char *t = (char *)0x1300000;                   /* текст — до 256 КБ */
    int len = office_read_text(file, t, 0x40000);   /* Word и т.п. -> наши коды */
    int utf8 = 0;
    if (len == -1) {                                /* простой текст: UTF-8 (с Mac) или наши коды (Runix) */
        len = fs_read_file(file, t, 0x40000);
        int good = 0, bad = 0;
        for (int q = 0; q < len; q++) {
            u8 c = t[q];
            if (c < 0x80) continue;
            if ((c & 0xE0) == 0xC0 && q + 1 < len && ((u8)t[q + 1] & 0xC0) == 0x80) { good++; q++; }
            else if ((c & 0xF0) == 0xE0 && q + 2 < len && ((u8)t[q + 1] & 0xC0) == 0x80) { good++; q += 2; }
            else bad++;
        }
        utf8 = good > bad;
    }
    if (len < 0) { kprintf("print: can not read %s\n", file); return; }
    const char *name = file; for (const char *q = file; *q; q++) if (*q == '/') name = q + 1;
    int l = strlen(name), kind = 0;
    if (l > 4 && !strcmp(name + l - 4, ".csv")) kind = 1;
    if (l > 7 && !strcmp(name + l - 7, ".slides")) kind = 2;
    if (!write_job(t, len, utf8, kind, name)) { kprintf("print: %s\n", fs_error()); return; }
    char a[FS_PATH_MAX + 40];
    if (to_pdf) ksprintf(a, "-pdf %s %s", dst, JOB); else ksprintf(a, "%s", JOB);
    prog_run(p, a);
}
