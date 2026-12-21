/* ruinst: 1.2 | Count lines, words and bytes: wc readme.txt, or: cat readme.txt | wc */
/* wc — как в Linux: строки, слова, байты. */
#include "../prog/app.h"

static char buf[262144];

int main(const char *args)
{
    int n;
    if (!args[0]) {                             /* без файла — читаем из канала | */
        n = read_stdin(buf, sizeof(buf));
        if (n < 0) { puts("Usage: wc FILE   or   COMMAND | wc\n"); return 1; }
    } else n = read_file(args, buf, sizeof(buf));
    if (n < 0) { color(12); puts("wc: can not read the file\n"); color(7); return 1; }
    int lines = 0, words = 0, in_word = 0;
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\n') lines++;
        int space = buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\t';
        if (!space && !in_word) words++;
        in_word = !space;
    }
    if (n && buf[n - 1] != '\n') lines++;
    print_num(lines); puts(" lines, "); print_num(words); puts(" words, ");
    print_num(n); puts(" bytes  "); puts(args[0] ? args : "(from the pipe)"); putc('\n');
    return 0;
}
