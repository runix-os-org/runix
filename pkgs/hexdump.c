/* ruinst: 1.0 | Show the bytes of a file in hex: hexdump /bin/hello */
/* hexdump — байты файла по 16 в строке: адрес, шестнадцатеричные
   числа и те же байты буквами (непечатные — точкой). */
#include "../prog/app.h"

static unsigned char buf[32768];

int main(const char *args)
{
    if (!args[0]) { puts("Usage: hexdump FILE\n"); return 1; }
    int n = read_file(args, buf, sizeof(buf));
    if (n < 0) { color(12); puts("hexdump: can not read the file\n"); color(7); return 1; }
    for (int off = 0; off < n; off += 16) {
        if (off && off % (16 * 20) == 0) {             /* по 20 строк — ждём клавишу */
            color(8); puts("-- more (any key, Esc - stop) --"); color(7);
            if (getkey() == 27) { putc('\n'); break; }
            puts("\r                                  \r");
        }
        color(8); print_hex(off, 6); puts("  ");
        color(11);
        for (int i = 0; i < 16; i++) {
            if (off + i < n) { print_hex(buf[off + i], 2); putc(' '); }
            else puts("   ");
        }
        color(7); putc(' ');
        for (int i = 0; i < 16 && off + i < n; i++) {
            unsigned char c = buf[off + i];
            putc(c >= 32 && c < 127 ? c : '.');
        }
        putc('\n');
    }
    return 0;
}
