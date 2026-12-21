/* ============================================================
   script.c — скрипты оболочки (с 2.7), похоже на sh в Unix.

     name=Anna                 переменная (без пробелов вокруг =)
     echo Hello $name          подставить ($name или ${name})
     n=$((n + 1))              посчитать
     files=$(ls | wc)          вывод команды — в переменную
     if [ $n -gt 3 ]; then echo big; else echo small; fi
     while [ $n -lt 10 ]; do n=$((n+1)); done
     for f in a b c; do echo $f; done
     read name                 спросить строку с клавиатуры
     sh hello.sh arg1 arg2     выполнить файл ($1, $2, $# — аргументы)
     hello.sh                  то же (файл с концом .sh)
     mkdir x && cd x           && — дальше, если удалось; || — если нет
     greet() { echo Hi $1; }   своя функция: greet Anna
     case $x in a|b) echo ab;; *) echo other;; esac

   Проверки [ ... ]:  = != (строки), -eq -ne -lt -le -gt -ge (числа),
   -f ФАЙЛ, -d ПАПКА, -e есть такое, -z пусто, -n не пусто, ! — наоборот,
   -a — и, -o — или. Ещё true, false и любая команда: "успех", если
   она не напечатала ошибку ($? — 0 или 1).
   Esc (в консоли) или Ctrl+C (в окне Terminal) — прервать скрипт.
   ============================================================ */
#include "runix.h"
static int has_ch(const char *s, int c) { for (; *s; s++) if (*s == c) return 1; return 0; }
/* шаблон с * и ? (для case) */
static int glob_match(const char *p, const char *s)
{
    if (!*p) return !*s;
    if (*p == '*') { for (;; s++) { if (glob_match(p + 1, s)) return 1; if (!*s) return 0; } }
    if (!*s) return 0;
    if (*p == '?' || *p == *s) return glob_match(p + 1, s + 1);
    return 0;
}

void shell_exec_raw(char *line);
int  shell_capture(char *cmd, char *out, int max);
extern int shell_status;

#define NV 64
static struct { char name[24]; char val[160]; } vars[NV];
#define MAXLINES 600
#define LINE 256
#define DEPTH 4
static char *args[10];                     /* $0..$9 текущего скрипта */
static int nargs;
static int brk, cont, quit, depth;

/* ---------------- переменные ---------------- */
static int var_find(const char *n) { for (int i = 0; i < NV; i++) if (vars[i].name[0] && !strcmp(vars[i].name, n)) return i; return -1; }
const char *script_get(const char *n)
{
    static char num[12];
    if (n[0] >= '0' && n[0] <= '9' && !n[1]) { int k = n[0] - '0'; return k < nargs && args[k] ? args[k] : ""; }
    if (!strcmp(n, "#")) { ksprintf(num, "%d", nargs > 0 ? nargs - 1 : 0); return num; }
    if (!strcmp(n, "?")) { ksprintf(num, "%d", shell_status); return num; }
    int i = var_find(n);
    return i < 0 ? "" : vars[i].val;
}
void script_set(const char *n, const char *v)
{
    int i = var_find(n);
    if (i < 0) for (i = 0; i < NV && vars[i].name[0]; i++) ;
    if (i >= NV) return;
    int l = strlen(n); if (l > 23) l = 23;
    memcpy(vars[i].name, n, l); vars[i].name[l] = 0;
    l = strlen(v); if (l > 159) l = 159;
    memcpy(vars[i].val, v, l); vars[i].val[l] = 0;
}
static int is_name_ch(char c, int first) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (!first && c >= '0' && c <= '9'); }

/* ---------------- счёт $(( )) ---------------- */
static const char *ap;
static long a_expr(void);
static void a_sp(void) { while (*ap == ' ') ap++; }
static long a_atom(void)
{
    a_sp();
    if (*ap == '(') { ap++; long v = a_expr(); a_sp(); if (*ap == ')') ap++; return v; }
    if (*ap == '-') { ap++; return -a_atom(); }
    if (*ap == '!') { ap++; return !a_atom(); }
    if (*ap == '$') ap++;
    if (is_name_ch(*ap, 1)) {                       /* имя переменной (можно без $) */
        char n[24]; int k = 0;
        while (is_name_ch(*ap, 0)) { if (k < 23) n[k++] = *ap; ap++; }
        n[k] = 0;
        const char *s = script_get(n); int neg = 0; long v = 0;
        if (*s == '-') { neg = 1; s++; }
        while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0';
        return neg ? -v : v;
    }
    long v = 0;
    while (*ap >= '0' && *ap <= '9') v = v * 10 + *ap++ - '0';
    return v;
}
static long a_mul(void)
{
    long v = a_atom();
    for (;;) {
        a_sp();
        char o = *ap;
        if (o != '*' && o != '/' && o != '%') return v;
        ap++;
        long r = a_atom();
        if (o == '*') v *= r; else if (!r) v = 0; else if (o == '/') v /= r; else v %= r;
    }
}
static long a_add(void)
{
    long v = a_mul();
    for (;;) { a_sp(); if (*ap == '+') { ap++; v += a_mul(); } else if (*ap == '-') { ap++; v -= a_mul(); } else return v; }
}
static long a_expr(void)
{
    long v = a_add();
    for (;;) {
        a_sp();
        if (ap[0] == '<' && ap[1] == '=') { ap += 2; v = v <= a_add(); }
        else if (ap[0] == '>' && ap[1] == '=') { ap += 2; v = v >= a_add(); }
        else if (ap[0] == '=' && ap[1] == '=') { ap += 2; v = v == a_add(); }
        else if (ap[0] == '!' && ap[1] == '=') { ap += 2; v = v != a_add(); }
        else if (ap[0] == '<') { ap++; v = v < a_add(); }
        else if (ap[0] == '>') { ap++; v = v > a_add(); }
        else return v;
    }
}

/* ---------------- подстановка ----------------
   $имя ${имя} $1 $# $? $((счёт)) $(команда). В '...' — ничего не
   подставляем. Кавычки убираем, если strip. */
static void expand(const char *s, char *out, int max, int strip)
{
    int o = 0, sq = 0, dq = 0;
#define PUT(c) do { if (o < max - 1) out[o++] = (c); } while (0)
    while (*s) {
        char c = *s;
        if (c == '\'' && !dq) { sq = !sq; if (!strip) PUT(c); s++; continue; }
        if (c == '"' && !sq) { dq = !dq; if (!strip) PUT(c); s++; continue; }
        if (c == '\\' && s[1] && !sq) { PUT(s[1]); s += 2; continue; }
        if (strip && (sq || dq) && (c == '|' || c == '>' || c == '&' || c == ' ' || c == '<')) { PUT(c == '|' ? 1 : c == '>' ? 2 : c == '&' ? 4 : c == '<' ? 6 : 5); s++; continue; }   /* в кавычках — просто буква */
        if (c != '$' || sq) { PUT(c); s++; continue; }
        s++;
        if (s[0] == '(' && s[1] == '(') {           /* $(( счёт )) */
            const char *e = s + 2; int lvl = 0;
            while (*e && !(lvl == 0 && e[0] == ')' && e[1] == ')')) { if (*e == '(') lvl++; if (*e == ')') lvl--; e++; }
            char ex[LINE]; int l = e - (s + 2); if (l > LINE - 1) l = LINE - 1;
            memcpy(ex, s + 2, l); ex[l] = 0;
            char ex2[LINE]; expand(ex, ex2, LINE, 1);
            ap = ex2;
            char num[24]; ksprintf(num, "%d", (int)a_expr());
            for (char *p = num; *p; p++) PUT(*p);
            s = *e ? e + 2 : e;
            continue;
        }
        if (s[0] == '(') {                          /* $( команда ) */
            const char *e = s + 1; int lvl = 1;
            while (*e) { if (*e == '(') lvl++; if (*e == ')' && --lvl == 0) break; e++; }
            char cmd[LINE]; int l = e - (s + 1); if (l > LINE - 1) l = LINE - 1;
            memcpy(cmd, s + 1, l); cmd[l] = 0;
            char cmd2[LINE]; expand(cmd, cmd2, LINE, 0);
            static char res[2048];
            int n = shell_capture(cmd2, res, sizeof(res) - 1);
            while (n > 0 && (res[n - 1] == '\n' || res[n - 1] == ' ')) n--;   /* хвостовые переводы строк — прочь */
            for (int i = 0; i < n; i++) PUT(res[i] == '\n' ? ' ' : res[i]);
            s = *e ? e + 1 : e;
            continue;
        }
        char n[24]; int k = 0;
        if (*s == '{') { s++; while (*s && *s != '}') { if (k < 23) n[k++] = *s; s++; } if (*s) s++; }
        else if ((*s >= '0' && *s <= '9') || *s == '#' || *s == '?') n[k++] = *s++;
        else while (is_name_ch(*s, k == 0)) { if (k < 23) n[k++] = *s; s++; }
        n[k] = 0;
        if (!k) { PUT('$'); continue; }
        for (const char *v = script_get(n); *v; v++) PUT(*v);
    }
    out[o] = 0;
#undef PUT
}

/* Разбить на слова (кавычки держат пробелы, пустое "" — тоже слово),
   с подстановкой. Возвращает число слов. */
#define NW 32
static int words(const char *s, char w[][LINE], int max)
{
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        char raw[LINE]; int k = 0, sq = 0, dq = 0, lvl = 0;
        while (*s && (sq || dq || lvl || (*s != ' ' && *s != '\t'))) {
            if (*s == '\'' && !dq) sq = !sq;
            else if (*s == '"' && !sq) dq = !dq;
            else if (!sq && *s == '(' && k && raw[k - 1] == '$') lvl++;
            else if (!sq && lvl && *s == '(') lvl++;
            else if (!sq && lvl && *s == ')') lvl--;
            if (k < LINE - 1) raw[k++] = *s;
            s++;
        }
        raw[k] = 0;
        expand(raw, w[n], LINE, 1);
        int quoted = has_ch(raw, '"') || has_ch(raw, '\'');
        if (!quoted && !has_ch(raw, '$')) { n++; continue; }
        if (!quoted && has_ch(w[n], ' ')) {         /* $x без кавычек со словами внутри — делим ("for f in $(ls)") */
            char tmp[LINE]; memcpy(tmp, w[n], LINE);
            char *p = tmp;
            while (*p && n < max) {
                while (*p == ' ') p++;
                if (!*p) break;
                char *st = p; while (*p && *p != ' ') p++;
                int l = p - st; memcpy(w[n], st, l); w[n][l] = 0; n++;
            }
            continue;
        }
        if (!quoted && !w[n][0]) continue;           /* пустая переменная без кавычек — не слово */
        n++;
    }
    return n;
}

/* ---------------- проверки [ ] ---------------- */
static int num(const char *s, long *v) { int neg = 0; long x = 0; if (*s == '-') { neg = 1; s++; } if (!*s) return 0; while (*s) { if (*s < '0' || *s > '9') return 0; x = x * 10 + *s++ - '0'; } *v = neg ? -x : x; return 1; }
static int test1(char w[][LINE], int n)
{
    if (n == 0) return 0;
    if (!strcmp(w[0], "!")) return !test1(w + 1, n - 1);
    for (int i = 1; i < n - 1; i++) {               /* -o слабее -a */
        if (!strcmp(w[i], "-o")) return test1(w, i) || test1(w + i + 1, n - i - 1);
    }
    for (int i = 1; i < n - 1; i++)
        if (!strcmp(w[i], "-a")) return test1(w, i) && test1(w + i + 1, n - i - 1);
    if (n == 1) return w[0][0] != 0;
    if (n == 2) {
        u32 sz;
        if (!strcmp(w[0], "-z")) return !w[1][0];
        if (!strcmp(w[0], "-n")) return w[1][0] != 0;
        if (!strcmp(w[0], "-f")) return fs_stat(w[1], &sz) == 1;
        if (!strcmp(w[0], "-d")) return fs_stat(w[1], &sz) == 2;
        if (!strcmp(w[0], "-e")) return fs_stat(w[1], &sz) != 0;
        return 0;
    }
    const char *o = w[1];
    if (!strcmp(o, "=") || !strcmp(o, "==")) return !strcmp(w[0], w[2]);
    if (!strcmp(o, "!=")) return strcmp(w[0], w[2]) != 0;
    long a, b;
    if (!num(w[0], &a) || !num(w[2], &b)) return 0;
    if (!strcmp(o, "-eq")) return a == b;
    if (!strcmp(o, "-ne")) return a != b;
    if (!strcmp(o, "-lt")) return a < b;
    if (!strcmp(o, "-le")) return a <= b;
    if (!strcmp(o, "-gt")) return a > b;
    if (!strcmp(o, "-ge")) return a >= b;
    return 0;
}
static int run_simple(char *l);
/* ---------------- && и || ----------------
   a && b — b, если a удалась ($? = 0); a || b — b, если нет */
static int run_list(char *l)
{
    char *cmd[16]; char op[16]; int n = 0, sq = 0, dq = 0, lvl = 0;
    cmd[n++] = l;
    for (char *p = l; *p && n < 16; p++) {
        if (*p == '\'' && !dq) sq = !sq;
        else if (*p == '"' && !sq) dq = !dq;
        else if (!sq && *p == '(' && p > l && (p[-1] == '$' || lvl)) lvl++;
        else if (!sq && *p == ')' && lvl) lvl--;
        else if (!sq && !dq && !lvl && ((p[0] == '&' && p[1] == '&') || (p[0] == '|' && p[1] == '|'))) {
            op[n - 1] = p[0]; *p = 0; p[1] = 0; cmd[n++] = p + 2; p++;
        }
    }
    run_simple(cmd[0]);
    for (int i = 1; i < n && !quit && !brk && !cont; i++) {
        int ok = shell_status == 0;
        if ((op[i - 1] == '&' && ok) || (op[i - 1] == '|' && !ok)) run_simple(cmd[i]);
    }
    for (int i = 1; i < n; i++) { cmd[i][-2] = op[i - 1]; cmd[i][-1] = op[i - 1]; }   /* вернуть строку как была (цикл её прочтёт снова) */
    return 0;
}
static int cond(char *c)
{
    while (*c == ' ') c++;
    if (c[0] == '!' && c[1] == ' ') return !cond(c + 2);
    static char w[NW][LINE];
    if (c[0] == '[' && (c[1] == ' ' || !c[1])) {
        int n = words(c + 1, w, NW);
        if (n && !strcmp(w[n - 1], "]")) n--;
        return test1(w, n);
    }
    if (!strncmp(c, "test ", 5)) { int n = words(c + 5, w, NW); return test1(w, n); }
    run_list(c);
    return shell_status == 0;
}

/* ---------------- строки скрипта ---------------- */
struct sc { char *line[MAXLINES]; int n; };
static int esc_pressed(void)
{
    if (term_task() && task_current() == term_task()) return term_interrupted();   /* в своей задаче Terminal: Ctrl+C */
    static u32 last;
    if (putch_hook && timer_ticks() - last >= TIMER_HZ / 10) {   /* в окне Terminal: показать, что напечатали (рабочий стол ждёт нас) */
        last = timer_ticks();
        desk_flush();
    }
    if (!key_ready()) return 0;
    int k = getkey();
    return k == KEY_ESC || k == 3;
}
/* ---------------- свои функции ---------------- */
#define NFN 12
static struct { char name[24]; char body[2000]; } fns[NFN];
static int fn_find(const char *n, int len) { for (int i = 0; i < NFN; i++) if (fns[i].name[0] && (int)strlen(fns[i].name) == len && !memcmp(fns[i].name, n, len)) return i; return -1; }
static void run_text(char *t);
static void err_at(const char *msg);
static char texts[DEPTH][12288];                     /* (4.3) было 16384, потом 14848: ядру 64 бит тесно (Дуэль, Видеоредактор, сервер) */
static void fn_call(int f, char *argstr)
{
    if (depth >= DEPTH) { err_at("too deep (functions call each other?)"); return; }
    char *old_args[10]; int old_n = nargs;
    memcpy(old_args, args, sizeof(args));
    static char abuf[DEPTH][LINE];
    char *a = abuf[depth];
    expand(argstr, a, LINE, 1);
    args[0] = fns[f].name; nargs = 1;
    for (char *p = a; *p && nargs < 10; ) {
        while (*p == ' ') p++;
        if (!*p) break;
        args[nargs++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    for (int i = 1; i < nargs; i++) for (char *q = args[i]; *q; q++) if (*q == 5) *q = ' ';
    ksprintf(texts[depth], "%s", fns[f].body);
    run_text(texts[depth]);
    quit = 0;                                       /* return — выйти только из функции */
    memcpy(args, old_args, sizeof(args)); nargs = old_n;
}
/* Это определение функции? "имя() {" или "function имя {"; длина имени — в *nl */
static int fn_header(const char *l, int *nl, const char **rest)
{
    const char *p = l;
    if (!strncmp(p, "function ", 9)) p += 9;
    const char *st = p;
    while (is_name_ch(*p, p == st)) p++;
    if (p == st) return 0;
    *nl = p - st;
    const char *q = p;
    while (*q == ' ') q++;
    int paren = q[0] == '(' && q[1] == ')';
    if (!paren && st == l) return 0;
    if (paren) q += 2;
    while (*q == ' ') q++;
    if (*q && *q != '{') return 0;
    *rest = q;
    return st - l + 1;                               /* где начинается имя (+1) */
}

/* одна простая команда: name=value, встроенные слова скрипта или команда оболочки */
static int run_simple(char *l)
{
    while (*l == ' ') l++;
    if (!*l) return 0;
    char *eq = l;
    while (is_name_ch(*eq, eq == l)) eq++;
    if (eq != l && *eq == '=') {                    /* x=... */
        *eq = 0;
        char v[LINE]; expand(eq + 1, v, LINE, 1);
        script_set(l, v);
        *eq = '=';
        shell_status = 0;
        return 0;
    }
    if (!strcmp(l, "break")) { brk = 1; return 0; }
    if (!strcmp(l, "continue")) { cont = 1; return 0; }
    if (!strcmp(l, "exit") || !strncmp(l, "exit ", 5) || !strcmp(l, "return")) { quit = 1; if (l[4] == ' ') { long v = 0; num(l + 5, &v); shell_status = v; } return 0; }
    if (!strcmp(l, "true")) { shell_status = 0; return 0; }
    if (!strcmp(l, "false")) { shell_status = 1; return 0; }
    if (!strncmp(l, "read ", 5)) {                  /* read имя */
        char nm[24]; int k = 0; char *p = l + 5;
        while (*p == ' ') p++;
        while (is_name_ch(*p, k == 0) && k < 23) nm[k++] = *p++;
        nm[k] = 0;
        char in[160];
        shell_read_line(in, sizeof(in), 0);
        script_set(nm, in);
        shell_status = 0;
        return 0;
    }
    if (!strcmp(l, "set")) { for (int i = 0; i < NV; i++) if (vars[i].name[0]) kprintf("%s=%s\n", vars[i].name, vars[i].val); return 0; }
    if (!strncmp(l, "unset ", 6)) { int i = var_find(l + 6); if (i >= 0) vars[i].name[0] = 0; return 0; }
    if (!strncmp(l, "shift", 5)) { if (nargs > 1) { for (int i = 1; i < nargs - 1; i++) args[i] = args[i + 1]; nargs--; } return 0; }
    if ((l[0] == '[' && (l[1] == ' ' || !l[1])) || !strncmp(l, "test ", 5)) { shell_status = !cond(l); return 0; }
    {                                                /* своя функция? */
        int k = 0; while (l[k] && l[k] != ' ') k++;
        int f = fn_find(l, k);
        if (f >= 0) { char *a = l + k; while (*a == ' ') a++; fn_call(f, a); return 0; }
    }
    static char x[DEPTH + 1][LINE * 2];                /* (скрипт может звать скрипт) */
    char *buf = x[depth < DEPTH ? depth : DEPTH];
    expand(l, buf, LINE * 2, 1);
    shell_status = 0;
    shell_exec_raw(buf);
    return 0;
}

/* найти конец блока: от строки i (после if/while/for) — где кончается
   на нашем уровне; stops — слова, на которых остановиться ("else","fi") */
static int kw(const char *l, const char *w) { int n = strlen(w); return !strncmp(l, w, n) && (l[n] == 0 || l[n] == ' '); }
static int opens(const char *l) { return kw(l, "if") || kw(l, "while") || kw(l, "until") || kw(l, "for") || kw(l, "case"); }
static int closes(const char *l) { return kw(l, "fi") || kw(l, "done") || kw(l, "esac"); }
static int find_end(struct sc *s, int i, int b, const char **stops)
{
    int lvl = 0;
    for (; i < b; i++) {
        const char *l = s->line[i];
        if (lvl == 0) for (int k = 0; stops[k]; k++) if (kw(l, stops[k])) return i;
        if (opens(l)) lvl++;
        else if (closes(l)) { if (lvl == 0) return i; lvl--; }
    }
    return -1;
}
static void err_at(const char *msg) { set_color(LIGHTRED, BLACK); kprintf("script: %s\n", msg); set_color(LIGHTGRAY, BLACK); quit = 1; shell_status = 1; }

static void run_block(struct sc *s, int a, int b)
{
    for (int i = a; i < b && !quit && !brk && !cont; ) {
        char *l = s->line[i];
        if (esc_pressed()) { kprintf("Stopped.\n"); quit = 1; return; }
        if (kw(l, "if")) {
            static const char *st[] = { "elif", "else", "fi", 0 };
            int j = i, done = 0;
            char *c = l + 2;
            for (;;) {
                if (j + 1 >= b || !kw(s->line[j + 1], "then")) { err_at("'then' expected after if"); return; }
                int e = find_end(s, j + 2, b, st);
                if (e < 0) { err_at("'fi' is missing"); return; }
                if (!done && cond(c)) { done = 1; run_block(s, j + 2, e); }
                if (quit) return;
                if (kw(s->line[e], "elif")) { j = e; c = s->line[e] + 4; continue; }
                if (kw(s->line[e], "else")) {
                    static const char *st2[] = { "fi", 0 };
                    int f = find_end(s, e + 1, b, st2);
                    if (f < 0) { err_at("'fi' is missing"); return; }
                    if (!done) run_block(s, e + 1, f);
                    e = f;
                }
                i = e + 1;
                break;
            }
            continue;
        }
        if (kw(l, "while") || kw(l, "until") || kw(l, "for")) {
            if (i + 1 >= b || !kw(s->line[i + 1], "do")) { err_at("'do' expected"); return; }
            static const char *st[] = { "done", 0 };
            int e = find_end(s, i + 2, b, st);
            if (e < 0) { err_at("'done' is missing"); return; }
            if (kw(l, "for")) {                    /* for x in a b c */
                char var[24]; int k = 0; char *p = l + 4;
                while (*p == ' ') p++;
                while (is_name_ch(*p, k == 0) && k < 23) var[k++] = *p++;
                var[k] = 0;
                while (*p == ' ') p++;
                if (strncmp(p, "in", 2)) { err_at("for NAME in WORDS"); return; }
                static char w[DEPTH + 1][NW][LINE];
                char (*ws)[LINE] = w[depth < DEPTH ? depth : DEPTH];
                int n = words(p + 2, ws, NW);
                for (int q = 0; q < n && !quit; q++) {
                    script_set(var, ws[q]);
                    run_block(s, i + 2, e);
                    cont = 0;
                    if (brk) { brk = 0; break; }
                    if (esc_pressed()) { kprintf("Stopped.\n"); quit = 1; }
                }
            } else {
                int until = kw(l, "until");
                char *c = l + (until ? 5 : 5);
                for (long guard = 0; !quit; guard++) {
                    int r = cond(c);
                    if (until ? r : !r) break;
                    run_block(s, i + 2, e);
                    cont = 0;
                    if (brk) { brk = 0; break; }
                    if (esc_pressed()) { kprintf("Stopped.\n"); quit = 1; }
                }
            }
            i = e + 1;
            continue;
        }
        if (kw(l, "case")) {                         /* case СЛОВО in  шаблон) команды ;;  ...  esac */
            static char w[NW][LINE];
            char *p = l + 4;
            int n = words(p, w, NW);
            if (n < 2 || strcmp(w[1], "in")) { err_at("case WORD in ... esac"); return; }
            char word[LINE]; memcpy(word, w[0], LINE);
            static const char *st[] = { ";;", 0 };
            int j = i + 1, done = 0, end = -1;
            while (j < b) {
                char *pl = s->line[j];
                if (kw(pl, "esac")) { end = j; break; }
                char *rp = pl; while (*rp && *rp != ')') rp++;
                if (!*rp) { err_at("case: 'pattern)' expected"); return; }
                int e = find_end(s, j + 1, b, st);
                if (e < 0) { err_at("'esac' is missing"); return; }
                if (!done) {
                    char pat[LINE]; int pl_n = rp - pl; if (pl_n > LINE - 1) pl_n = LINE - 1;
                    memcpy(pat, pl, pl_n); pat[pl_n] = 0;
                    char pat2[LINE]; expand(pat, pat2, LINE, 1);
                    for (char *a = pat2; *a && !done; ) {      /* шаблоны через | */
                        char *z = a; while (*z && *z != '|' && *z != 1) z++;
                        char sv = *z; *z = 0;
                        char *t = a; while (*t == ' ') t++;
                        int tl = strlen(t); while (tl && t[tl - 1] == ' ') t[--tl] = 0;
                        if (glob_match(t, word)) done = 1;
                        *z = sv; a = *z ? z + 1 : z;
                    }
                    if (done) {
                        char *first = rp + 1; while (*first == ' ') first++;
                        if (*first) { char tmp[LINE]; ksprintf(tmp, "%s", first); run_list(tmp); }
                        if (!quit) run_block(s, j + 1, e);
                    }
                }
                if (kw(s->line[e], "esac")) { end = e; break; }
                j = e + 1;
            }
            if (end < 0) { err_at("'esac' is missing"); return; }
            i = end + 1;
            continue;
        }
        {                                            /* определение функции: имя() { ... } */
            int nl; const char *rest;
            int at = fn_header(l, &nl, &rest);
            if (at) {
                const char *name = l + at - 1;
                int j = i + 1;
                static char body[2000]; int bl = 0;   /* (4.3) не на стеке: из ssh стек ядра и так глубокий */
                if (*rest == '{') rest++;
                else if (j < b && !strcmp(s->line[j], "{")) j++;
                else { err_at("function: '{' expected"); return; }
                while (*rest == ' ') rest++;
                int lvl = 0, closed = 0;
                if (*rest) { int k = strlen(rest); if (k > 1990) k = 1990; memcpy(body, rest, k); bl = k; body[bl++] = '\n'; }
                for (; j < b; j++) {
                    char *pl = s->line[j];
                    if (!strcmp(pl, "}")) { if (lvl == 0) { closed = 1; break; } lvl--; }
                    else { int k = strlen(pl); if (k && pl[k - 1] == '{') lvl++; }
                    int k = strlen(pl);
                    if (bl + k + 2 < (int)sizeof(body)) { memcpy(body + bl, pl, k); bl += k; body[bl++] = '\n'; }
                }
                if (!closed) { err_at("function: '}' is missing"); return; }
                body[bl] = 0;
                int f = fn_find(name, nl);
                if (f < 0) for (f = 0; f < NFN && fns[f].name[0]; f++) ;
                if (f >= NFN) { err_at("too many functions (12)"); return; }
                memcpy(fns[f].name, name, nl < 23 ? nl : 23); fns[f].name[nl < 23 ? nl : 23] = 0;
                memcpy(fns[f].body, body, bl + 1);
                i = j + 1;
                continue;
            }
        }
        if (kw(l, "then") || kw(l, "do") || kw(l, "fi") || kw(l, "done") || kw(l, "else") || kw(l, "elif") || kw(l, "esac") || !strcmp(l, ";;")) {
            err_at("unexpected word"); kprintf("  %s\n", l); return;
        }
        run_list(l);
        i++;
    }
}

/* Текст -> строки: деление по \n и ;, комментарии (#) убираем,
   "then echo x" -> "then" + "echo x". Текст портится (ставим нули). */
static void add_line(struct sc *s, char *l)
{
    while (*l == ' ' || *l == '\t') l++;
    int n = strlen(l);
    while (n && (l[n - 1] == ' ' || l[n - 1] == '\t' || l[n - 1] == '\r')) l[--n] = 0;
    if (!*l || s->n >= MAXLINES) return;
    static const char *lead[] = { "then", "do", "else", 0 };
    for (int k = 0; lead[k]; k++) {
        int m = strlen(lead[k]);
        if (!strncmp(l, lead[k], m) && l[m] == ' ') {
            static char kwbuf[DEPTH + 1][3][8];
            char *kb = kwbuf[depth < DEPTH ? depth : DEPTH][k];
            memcpy(kb, lead[k], m + 1);
            s->line[s->n++] = kb;
            add_line(s, l + m + 1);
            return;
        }
    }
    s->line[s->n++] = l;
}
static void parse(struct sc *s, char *t)
{
    s->n = 0;
    char *st = t;
    int sq = 0, dq = 0, lvl = 0;
    for (char *p = t; ; p++) {
        char c = *p;
        if (c == '\'' && !dq) sq = !sq;
        else if (c == '"' && !sq) dq = !dq;
        else if (!sq && c == '(' && p > t && (p[-1] == '$' || lvl)) lvl++;
        else if (!sq && c == ')' && lvl) lvl--;
        if (c == '#' && !sq && !dq && (p == st || p[-1] == ' ' || p[-1] == '\t')) {   /* комментарий — до конца строки */
            *p = 0; add_line(s, st);
            while (p[1] && p[1] != '\n') p++;
            st = p + 1;
            if (!p[1]) break;
            continue;
        }
        if (c == ';' && p[1] == ';' && !sq && !dq && !lvl) {   /* ;; — конец ветки case */
            *p = 0; add_line(s, st);
            static char semi[] = ";;";
            if (s->n < MAXLINES) s->line[s->n++] = semi;
            p++; st = p + 1;
            continue;
        }
        if (c == 0 || c == '\n' || (c == ';' && !sq && !dq && !lvl)) {
            *p = 0;
            add_line(s, st);
            st = p + 1;
            if (!c) break;
        }
    }
}

static struct sc scs[DEPTH];
static void run_text(char *t)
{
    if (depth >= DEPTH) { set_color(LIGHTRED, BLACK); kprintf("script: too deep (a script calls scripts)\n"); set_color(LIGHTGRAY, BLACK); return; }
    struct sc *s = &scs[depth];
    parse(s, t);
    depth++;
    run_block(s, 0, s->n);
    depth--;
    brk = cont = 0;
}

/* Строка из командной строки: надо ли её отдавать скрипту
   (переменные, ;, if/while/for)? */
int script_wants(const char *l)
{
    while (*l == ' ') l++;
    if (opens(l)) return 1;
    for (const char *p = l; *p; p++) if (*p == '$' || *p == ';' || (p[0] == '&' && p[1] == '&') || (p[0] == '|' && p[1] == '|')) return 1;
    { int nl; const char *rest; if (fn_header(l, &nl, &rest)) return 1; }
    { int k = 0; while (l[k] && l[k] != ' ') k++; if (fn_find(l, k) >= 0) return 1; }
    const char *e = l;
    while (is_name_ch(*e, e == l)) e++;
    if (e != l && *e == '=') return 1;
    if (!strcmp(l, "set") || !strncmp(l, "read ", 5) || !strncmp(l, "unset ", 6) || !strncmp(l, "[ ", 2) || !strncmp(l, "test ", 5)) return 1;
    return 0;
}
void script_line(char *l)
{
    if (depth >= DEPTH) { run_simple(l); return; }
    int n = strlen(l); if (n > (int)sizeof(texts[0]) - 1) n = sizeof(texts[0]) - 1;
    memcpy(texts[depth], l, n); texts[depth][n] = 0;
    quit = 0;
    run_text(texts[depth]);
    quit = 0;
}

/* sh ФАЙЛ [аргументы] */
int script_run_file(const char *path, char *argstr)
{
    if (depth >= DEPTH) { set_color(LIGHTRED, BLACK); kprintf("script: too deep\n"); set_color(LIGHTGRAY, BLACK); return 0; }
    char *t = texts[depth];
    int n = fs_read_file(path, t, sizeof(texts[0]) - 1);
    if (n < 0) return 0;
    t[n] = 0;
    char *old_args[10]; int old_n = nargs;
    memcpy(old_args, args, sizeof(args));
    static char abuf[DEPTH][LINE];
    char *a = abuf[depth];
    expand(argstr ? argstr : "", a, LINE, 0);
    static char pbuf[DEPTH][FS_PATH_MAX];
    ksprintf(pbuf[depth], "%s", path);
    args[0] = pbuf[depth]; nargs = 1;
    for (char *p = a; *p && nargs < 10; ) {         /* аргументы: по пробелам, "..." — одно */
        while (*p == ' ') p++;
        if (!*p) break;
        char q = 0;
        if (*p == '"' || *p == '\'') q = *p++;
        args[nargs++] = p;
        while (*p && (q ? *p != q : *p != ' ')) p++;
        if (*p) *p++ = 0;
    }
    quit = 0;
    run_text(t);
    quit = 0;
    memcpy(args, old_args, sizeof(args)); nargs = old_n;
    return 1;
}

void cmd_sh(char *arg)
{
    while (*arg == ' ') arg++;
    if (!*arg) {
        kprintf("Usage: sh FILE [ARGS]  - run a script (commands, one per line).\n");
        kprintf("Variables: x=5; echo $x  Count: $((x+1))  Output: $(ls | wc)\n");
        kprintf("if [ $x -gt 3 ]; then ...; else ...; fi   while ...; do ...; done\n");
        kprintf("for f in a b c; do echo $f; done   read name   exit   ($1 $# - arguments)\n");
        return;
    }
    char path[FS_PATH_MAX];
    char *p = arg;
    while (*p && *p != ' ') p++;
    int l = p - arg; if (l >= FS_PATH_MAX) l = FS_PATH_MAX - 1;
    memcpy(path, arg, l); path[l] = 0;
    while (*p == ' ') p++;
    if (!script_run_file(path, p)) { set_color(LIGHTRED, BLACK); kprintf("%s: %s.\n", path, fs_error()); set_color(LIGHTGRAY, BLACK); }
}
