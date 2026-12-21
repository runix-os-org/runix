/* ruinst: 1.2 | Find lines with a word: grep WORD FILE, or: cat FILE | grep WORD */
/* grep — как в Linux: показать строки файла, где есть слово
   (найденное выделяется цветом). */
#include "../prog/app.h"

static char buf[262144];

/* есть ли w в строке s длиной n? позиция или -1 */
static int find(const char *s, int n, const char *w, int wl)
{
    for (int i = 0; i + wl <= n; i++) {
        int k = 0;
        while (k < wl && s[i + k] == w[k]) k++;
        if (k == wl) return i;
    }
    return -1;
}

int main(const char *args)
{
    char word[40];
    const char *file = next_word(args, word, sizeof(word));
    if (!word[0]) { puts("Usage: grep WORD FILE   or   COMMAND | grep WORD\n"); return 1; }
    int n, piped = !file[0];
    if (piped) {                                /* без файла — читаем из канала | */
        n = read_stdin(buf, sizeof(buf));
        if (n < 0) { puts("Usage: grep WORD FILE   or   COMMAND | grep WORD\n"); return 1; }
    } else n = read_file(file, buf, sizeof(buf));
    if (n < 0) { color(12); puts("grep: can not read the file\n"); color(7); return 1; }
    int wl = str_len(word), found = 0, line_no = 1;
    for (int start = 0; start < n; line_no++) {
        int end = start;
        while (end < n && buf[end] != '\n') end++;
        int p = find(buf + start, end - start, word, wl);
        if (p >= 0) {
            found++;
            if (!piped) { color(8); print_num(line_no); puts(": "); }   /* из канала — строки как есть */
            for (int i = start; i < end; i++) {         /* найденное — жёлтым */
                color(i >= start + p && i < start + p + wl ? 14 : 7);
                putc(buf[i]);
            }
            putc('\n');
        }
        start = end + 1;
    }
    color(7);
    if (!found && !piped) puts("Nothing found.\n");
    return found ? 0 : 1;
}
