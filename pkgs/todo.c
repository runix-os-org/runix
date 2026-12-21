/* ruinst: 1.0 | A to-do list: todo add buy milk, todo, todo done 1 */
/* todo — список дел в файле /docs/todo.txt (строка = дело).
     todo              показать
     todo add ТЕКСТ    добавить
     todo done N       вычеркнуть дело номер N
     todo clear        очистить всё */
#include "../prog/app.h"

#define FILE "/docs/todo.txt"
static char buf[8192], out[8192];

static void show(int n)
{
    if (n <= 0) { puts("Nothing to do. Add: todo add TEXT\n"); return; }
    int no = 1;
    for (int i = 0; i < n; no++) {
        color(14); print_num(no); puts(". "); color(15);
        while (i < n && buf[i] != '\n') putc(buf[i++]);
        i++;
        putc('\n');
    }
    color(7);
}

int main(const char *args)
{
    char cmd[8];
    const char *rest = next_word(args, cmd, sizeof(cmd));
    int n = read_file(FILE, buf, sizeof(buf) - 100);
    if (n < 0) n = 0;
    if (str_eq(cmd, "add") && rest[0]) {
        int len = str_len(rest);
        if (n + len + 1 >= (int)sizeof(buf)) { puts("The list is full.\n"); return 1; }
        for (int i = 0; i < len; i++) buf[n++] = rest[i];
        buf[n++] = '\n';
        write_file(FILE, buf, n);
        puts("Added.\n");
    } else if (str_eq(cmd, "done") && rest[0]) {
        int want = to_int(rest, 0), no = 1, m = 0;
        for (int i = 0; i < n; no++) {                  /* копируем все строки, кроме want */
            int start = i;
            while (i < n && buf[i] != '\n') i++;
            i++;
            if (no != want) for (int k = start; k < i && k < n; k++) out[m++] = buf[k];
        }
        write_file(FILE, out, m);
        for (int k = 0; k < m; k++) buf[k] = out[k];
        n = m;
        puts("Done! ");
        beep(880, 80);
        show(n);
    } else if (str_eq(cmd, "clear")) {
        write_file(FILE, buf, 0);
        puts("The list is empty now.\n");
    } else show(n);
    return 0;
}
