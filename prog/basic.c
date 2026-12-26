/* RUNIX-RIGHTS: files   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* ============================================================
   basic — язык программирования BASIC для Runix.

   Как в старых домашних компьютерах: пишешь строки с номерами,
   потом RUN.
       10 FOR I = 1 TO 5
       20 PRINT "Hello "; I
       30 NEXT I
       RUN
   Команды: RUN, LIST, NEW, SAVE "файл", LOAD "файл", HELP, BYE.
   basic игра.bas — сразу загрузить и запустить файл.

   Числа — целые (без дробей). Переменные: A, SCORE, NAME$
   (с $ — строка). Остановить программу — Esc.

   Интерпретатор: строку программы мы не переводим в машинный
   код, а читаем букву за буквой и сразу выполняем ("разбор
   рекурсивным спуском": выражение -> слагаемые -> множители).
   ============================================================ */
#include "app.h"

/* свои memcpy/memset: компилятор иногда зовёт их сам */
void *memcpy(void *d, const void *s, unsigned n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned n) { char *a = d; while (n--) *a++ = c; return d; }

#define MAX_LINES 400
#define LINE_LEN  120
#define STR_LEN   200
#define MAX_VARS  120
#define ARRAY_POOL 8000

/* ---------------- программа ---------------- */
struct line { int num; char text[LINE_LEN]; };
static struct line prog[MAX_LINES];
static int nlines;

/* ---------------- переменные ---------------- */
struct var { char name[10]; int is_str, n, arr, size; char s[STR_LEN]; };
static struct var vars[MAX_VARS];
static int nvars;
static int m_x, m_y, m_b;                               /* последний щелчок мышью (MOUSEX/Y/B) */
static void mouse_poll(void) { int x, y, b = mouse_click(&x, &y); if (b) { m_x = x; m_y = y; m_b = b; } }
static int pool[ARRAY_POOL], pool_used;

/* ---------------- значения ---------------- */
struct val { int is_str; int n; char *s; };
static char tmp[24][STR_LEN];               /* временные строки по кругу */
static int tmp_i;
static char *new_tmp(void) { tmp_i = (tmp_i + 1) % 24; tmp[tmp_i][0] = 0; return tmp[tmp_i]; }

/* ---------------- где мы ---------------- */
static int cur;                             /* номер строки в prog[] (-1 — набранная команда) */
static const char *p;                       /* текущая буква */
static char direct[LINE_LEN + 8];           /* команда без номера */
static int running, stop, err;
static int jumped;
static int pending_key;                     /* клавиша, прочитанная при проверке Esc */

struct frame { int kind, var, limit, step, line; const char *pos; };   /* FOR, GOSUB, WHILE */
static struct frame stack[40];
static int sp;
enum { F_FOR, F_GOSUB, F_WHILE };

/* ---------------- мелочи ---------------- */
static int is_alpha(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
static int is_digit(int c) { return c >= '0' && c <= '9'; }
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static void skip(void) { while (*p == ' ') p++; }
static void copy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }

static void num_str(int v, char *s)
{
    char t[12]; int k = 0, n = 0;
    unsigned u = v < 0 ? -(unsigned)v : (unsigned)v;
    do { t[k++] = '0' + u % 10; u /= 10; } while (u);
    if (v < 0) s[n++] = '-';
    while (k) s[n++] = t[--k];
    s[n] = 0;
}

static void error(const char *msg)
{
    if (err) return;
    err = 1;
    color(12);
    puts("Error");
    if (cur >= 0 && running) { puts(" in line "); print_num(prog[cur].num); }
    puts(": "); puts(msg); putc('\n');
    color(7);
}

/* Ключевое слово? (без учёта регистра, и чтобы дальше не шла буква) */
static int kw(const char *w)
{
    skip();
    const char *q = p;
    while (*w) { if (upper(*q) != *w) return 0; q++; w++; }
    if (is_alpha(*q) || is_digit(*q) || *q == '$') return 0;
    p = q;
    return 1;
}

/* Дальше идёт слово w? (не сдвигаясь) */
static int peek_kw(const char *w)
{
    const char *save = p;
    int r = kw(w);
    p = save;
    return r;
}

static int expect(char c)
{
    skip();
    if (*p == c) { p++; return 1; }
    char m[24] = "expected  ";
    m[9] = c;
    error(m);
    return 0;
}

static int find_line(int num)
{
    for (int i = 0; i < nlines; i++) if (prog[i].num == num) return i;
    return -1;
}

static void go_line(int num)
{
    int i = find_line(num);
    if (i < 0) { error("no such line"); return; }
    cur = i; p = prog[i].text; jumped = 1;
}

/* ---------------- переменные ---------------- */
static int read_name(char *name)
{
    skip();
    int n = 0;
    if (!is_alpha(*p)) return 0;
    while ((is_alpha(*p) || is_digit(*p)) && n < 8) name[n++] = upper(*p++);
    while (is_alpha(*p) || is_digit(*p)) p++;
    if (*p == '$') { name[n++] = '$'; p++; }
    name[n] = 0;
    return 1;
}

static int var_index(const char *name)
{
    for (int i = 0; i < nvars; i++) if (str_eq(vars[i].name, name)) return i;
    if (nvars == MAX_VARS) { error("too many variables"); return 0; }
    struct var *v = &vars[nvars];
    memset(v, 0, sizeof(*v));
    copy(v->name, name, 10);
    v->is_str = name[str_len(name) - 1] == '$';
    return nvars++;
}

/* ---------------- выражения ---------------- */
static struct val expr(void);

static struct val num(int n) { struct val v = { 0, n, 0 }; return v; }
static struct val str(char *s) { struct val v = { 1, 0, s }; return v; }

static int need_num(struct val v) { if (v.is_str) error("a number is needed here"); return v.n; }
static char *need_str(struct val v) { if (!v.is_str) { error("a string is needed here"); return new_tmp(); } return v.s; }

static int arg_num(void) { return need_num(expr()); }

static int str_cmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static int read_key(void)
{
    if (pending_key) { int k = pending_key; pending_key = 0; return k; }
    return key_ready() ? getkey() : 0;
}

static struct val func(void)
{
    /* функции, которые возвращают строку */
    if (kw("STR$")) { expect('('); char *s = new_tmp(); num_str(arg_num(), s); expect(')'); return str(s); }
    if (kw("CHR$")) { expect('('); char *s = new_tmp(); s[0] = arg_num(); s[1] = 0; expect(')'); return str(s); }
    int part = kw("LEFT$") ? 1 : kw("RIGHT$") ? 2 : kw("MID$") ? 3 : 0;
    if (part) {
        int is_mid = part == 3, is_right = part == 2;
        expect('(');
        char *src = need_str(expr()), *s = new_tmp();
        int len = str_len(src), a = 0, n;
        expect(',');
        if (is_mid) {
            a = arg_num() - 1;
            skip();
            if (*p == ',') { p++; n = arg_num(); } else n = len;
        } else {
            n = arg_num();
            if (is_right) a = len - n;
        }
        expect(')');
        if (a < 0) { n += a; a = 0; }
        if (a > len) a = len;
        if (n > len - a) n = len - a;
        if (n < 0) n = 0;
        for (int i = 0; i < n; i++) s[i] = src[a + i];
        s[n] = 0;
        return str(s);
    }
    if (kw("INKEY$")) { char *s = new_tmp(); int k = read_key(); s[0] = k < 128 ? k : 0; s[1] = 0; return str(s); }
    /* числовые */
    if (kw("RND")) { expect('('); int n = arg_num(); expect(')'); return num(n > 0 ? rnd(n) : 0); }
    if (kw("ABS")) { expect('('); int n = arg_num(); expect(')'); return num(n < 0 ? -n : n); }
    if (kw("LEN")) { expect('('); int n = str_len(need_str(expr())); expect(')'); return num(n); }
    if (kw("ASC")) { expect('('); int n = (unsigned char)need_str(expr())[0]; expect(')'); return num(n); }
    if (kw("VAL")) {
        expect('(');
        char *s = need_str(expr());
        expect(')');
        while (*s == ' ') s++;
        int neg = *s == '-'; if (neg) s++;
        int n = to_int(s, 0);
        return num(neg ? -n : n);
    }
    if (kw("SQR")) { expect('('); int n = arg_num(), r = 0; expect(')'); while ((r + 1) * (r + 1) <= n) r++; return num(r); }
    if (kw("INKEY")) return num(read_key());
    if (kw("TICKS")) return num(ticks());
    if (kw("TIME")) return num(time_hms());
    if (kw("RGB")) { expect('('); int r = arg_num(); expect(','); int g = arg_num(); expect(','); int b = arg_num(); expect(')'); return num(rgb(r, g, b)); }
    if (kw("MOUSEX")) { mouse_poll(); return num(m_x); }
    if (kw("MOUSEY")) { mouse_poll(); return num(m_y); }
    if (kw("MOUSEB")) { mouse_poll(); int b = m_b; m_b = 0; return num(b); }   /* 1 левая, 2 правая, 0 — щелчка не было */
    if (kw("WIDTH")) return num(win_width());
    if (kw("HEIGHT")) return num(win_height());
    return num(-0x7FFFFFFF);                                  /* "это не функция" */
}

static struct val primary(void)
{
    skip();
    if (*p == '(') { p++; struct val v = expr(); expect(')'); return v; }
    if (*p == '"') {
        char *s = new_tmp();
        int n = 0;
        p++;
        while (*p && *p != '"' && n < STR_LEN - 1) s[n++] = *p++;
        s[n] = 0;
        if (*p == '"') p++;
        return str(s);
    }
    if (is_digit(*p)) { int n = 0; while (is_digit(*p)) n = n * 10 + *p++ - '0'; return num(n); }
    if (is_alpha(*p)) {
        struct val f = func();
        if (f.is_str || f.n != -0x7FFFFFFF) return f;
        char name[10];
        read_name(name);
        struct var *v = &vars[var_index(name)];
        if (err) return num(0);
        skip();
        if (*p == '(') {                                   /* элемент массива */
            p++;
            int i = arg_num();
            expect(')');
            if (!v->arr) { error("array not declared (use DIM)"); return num(0); }
            if (i < 0 || i >= v->size) { error("array index out of range"); return num(0); }
            return num(pool[v->arr - 1 + i]);
        }
        if (v->is_str) { char *s = new_tmp(); copy(s, v->s, STR_LEN); return str(s); }
        return num(v->n);
    }
    error("syntax error");
    return num(0);
}

static struct val unary(void)
{
    skip();
    if (*p == '-') { p++; return num(-need_num(unary())); }
    if (*p == '+') { p++; return unary(); }
    return primary();
}

static struct val mul(void)
{
    struct val a = unary();
    for (;;) {
        skip();
        int op = 0;
        if (*p == '*' || *p == '/') op = *p++;
        else if (kw("MOD")) op = '%';
        else return a;
        int x = need_num(a), y = need_num(unary());
        if (op != '*' && y == 0) { error("division by zero"); return num(0); }
        a = num(op == '*' ? x * y : op == '/' ? x / y : x % y);
    }
}

static struct val add(void)
{
    struct val a = mul();
    for (;;) {
        skip();
        if (*p != '+' && *p != '-') return a;
        char op = *p++;
        struct val b = mul();
        if (op == '+' && a.is_str && b.is_str) {            /* строки склеиваются */
            char *s = new_tmp();
            int n = 0;
            for (char *q = a.s; *q && n < STR_LEN - 1; q++) s[n++] = *q;
            for (char *q = b.s; *q && n < STR_LEN - 1; q++) s[n++] = *q;
            s[n] = 0;
            a = str(s);
        } else {
            int x = need_num(a), y = need_num(b);
            a = num(op == '+' ? x + y : x - y);
        }
    }
}

static struct val compare(void)
{
    struct val a = add();
    skip();
    int op = 0;
    if (p[0] == '<' && p[1] == '>') { op = 'n'; p += 2; }
    else if (p[0] == '<' && p[1] == '=') { op = 'l'; p += 2; }
    else if (p[0] == '>' && p[1] == '=') { op = 'g'; p += 2; }
    else if (*p == '=' || *p == '<' || *p == '>') op = *p++;
    if (!op) return a;
    struct val b = add();
    int c;
    if (a.is_str && b.is_str) c = str_cmp(a.s, b.s);
    else { int x = need_num(a), y = need_num(b); c = x < y ? -1 : x > y; }
    int r = op == '=' ? c == 0 : op == 'n' ? c != 0 : op == '<' ? c < 0 : op == '>' ? c > 0 : op == 'l' ? c <= 0 : c >= 0;
    return num(r ? -1 : 0);                                 /* в BASIC "правда" — это -1 */
}

static struct val not_(void)
{
    if (kw("NOT")) return num(!need_num(not_()) ? -1 : 0);
    return compare();
}

static struct val and_(void)
{
    struct val a = not_();
    while (kw("AND")) { int x = need_num(a), y = need_num(not_()); a = num(x && y ? -1 : 0); }
    return a;
}

static struct val expr(void)
{
    struct val a = and_();
    while (kw("OR")) { int x = need_num(a), y = need_num(and_()); a = num(x || y ? -1 : 0); }
    return a;
}

/* ---------------- операторы ---------------- */
static void skip_to_end(void) { while (*p) p++; }

/* После IF ... THEN (ложь): найти ELSE в этой строке (не внутри кавычек) */
static int find_else(void)
{
    int q = 0;
    for (const char *s = p; *s; s++) {
        if (*s == '"') q = !q;
        if (!q && upper(s[0]) == 'E' && upper(s[1]) == 'L' && upper(s[2]) == 'S' && upper(s[3]) == 'E' &&
            !is_alpha(s[4]) && (s == p || !is_alpha(s[-1]))) { p = s + 4; return 1; }
    }
    return 0;
}

/* Найти слово (WEND, NEXT...) дальше по программе; nest — вложенность */
static int scan_for(const char *open, const char *close)
{
    int depth = 0, line = cur;
    const char *s = p;
    for (;;) {
        int q = 0;
        for (; *s; s++) {
            if (*s == '"') q = !q;
            if (q || (s != prog[line].text && is_alpha(s[-1]))) continue;
            const char *w = open; const char *t = s;
            while (*w && upper(*t) == *w) { t++; w++; }
            if (!*w && !is_alpha(*t)) { depth++; continue; }
            w = close; t = s;
            while (*w && upper(*t) == *w) { t++; w++; }
            if (!*w && !is_alpha(*t)) {
                if (depth == 0) { cur = line; p = t; jumped = 1; return 1; }
                depth--;
            }
        }
        if (line < 0 || ++line >= nlines) return 0;
        s = prog[line].text;
    }
}

static void assign(const char *name)
{
    int vi = var_index(name);
    if (err) return;
    struct var *v = &vars[vi];
    skip();
    int idx = -1;
    if (*p == '(') {
        p++; idx = arg_num(); expect(')');
        if (!v->arr) { error("array not declared (use DIM)"); return; }
        if (idx < 0 || idx >= v->size) { error("array index out of range"); return; }
    }
    if (!expect('=')) return;
    struct val x = expr();
    if (err) return;
    if (idx >= 0) pool[v->arr - 1 + idx] = need_num(x);
    else if (v->is_str) copy(v->s, need_str(x), STR_LEN);
    else v->n = need_num(x);
}

static void do_print(void)
{
    int newline = 1;
    for (;;) {
        skip();
        if (!*p || *p == ':' || peek_kw("ELSE")) break;
        if (*p == ';') { p++; newline = 0; continue; }
        if (*p == ',') { p++; puts("    "); newline = 0; continue; }
        struct val v = expr();
        if (err) return;
        if (v.is_str) puts(v.s);
        else print_num(v.n);
        newline = 1;
    }
    if (newline) putc('\n');
}

static void do_input(void)
{
    skip();
    if (*p == '"') {
        struct val pr = primary();
        puts(pr.s);
        skip();
        if (*p == ';') { p++; puts("? "); }               /* INPUT "Name"; N$ -> "Name? " */
        else if (*p == ',') p++;
    }
    else puts("? ");
    char name[10];
    if (!read_name(name)) { error("INPUT needs a variable"); return; }
    char buf[STR_LEN];
    read_line(buf, STR_LEN);
    struct var *v = &vars[var_index(name)];
    if (v->is_str) copy(v->s, buf, STR_LEN);
    else { const char *s = buf; while (*s == ' ') s++; int neg = *s == '-'; if (neg) s++; v->n = to_int(s, 0); if (neg) v->n = -v->n; }
}

static void statement(void);

static void do_if(void)
{
    int c = need_num(expr());
    if (err) return;
    if (!kw("THEN")) { kw("GOTO"); }
    skip();
    if (c) {
        if (is_digit(*p)) { int n = to_int(p, &p); go_line(n); }
        else statement();                                    /* остальное — как обычно */
    } else {
        if (!find_else()) { skip_to_end(); return; }
        skip();
        if (is_digit(*p)) { int n = to_int(p, &p); go_line(n); }
        else statement();
    }
}

static void do_for(void)
{
    char name[10];
    if (!read_name(name) || name[str_len(name) - 1] == '$') { error("FOR needs a number variable"); return; }
    int vi = var_index(name);
    if (!expect('=')) return;
    int start = arg_num();
    if (!kw("TO")) { error("FOR needs TO"); return; }
    int limit = arg_num(), step = 1;
    if (kw("STEP")) step = arg_num();
    if (err) return;
    vars[vi].n = start;
    while (sp && stack[sp - 1].kind == F_FOR && stack[sp - 1].var == vi) sp--;   /* тот же цикл заново */
    if (sp == 40) { error("too many nested loops"); return; }
    struct frame f = { F_FOR, vi, limit, step, cur, p };
    if ((step > 0 && start > limit) || (step < 0 && start < limit)) {           /* ни разу */
        if (!scan_for("FOR", "NEXT")) { error("FOR without NEXT"); return; }
        char n2[10]; const char *save = p; if (!read_name(n2)) p = save;
        return;
    }
    stack[sp++] = f;
}

static void do_next(void)
{
    char name[10];
    const char *save = p;
    int vi = -1;
    if (read_name(name)) vi = var_index(name); else p = save;
    while (sp && stack[sp - 1].kind == F_FOR && vi >= 0 && stack[sp - 1].var != vi) sp--;
    if (!sp || stack[sp - 1].kind != F_FOR) { error("NEXT without FOR"); return; }
    struct frame *f = &stack[sp - 1];
    vars[f->var].n += f->step;
    int v = vars[f->var].n;
    if ((f->step > 0 && v <= f->limit) || (f->step < 0 && v >= f->limit) || f->step == 0) {
        cur = f->line; p = f->pos; jumped = 1;
    } else sp--;
}

static void do_while(void)
{
    const char *start = p - 5;                               /* начало слова WHILE */
    int c = need_num(expr());
    if (err) return;
    if (c) {
        if (sp == 40) { error("too many nested loops"); return; }
        struct frame f = { F_WHILE, 0, 0, 0, cur, start };
        stack[sp++] = f;
    } else if (!scan_for("WHILE", "WEND")) error("WHILE without WEND");
}

static void do_wend(void)
{
    if (!sp || stack[sp - 1].kind != F_WHILE) { error("WEND without WHILE"); return; }
    sp--;
    cur = stack[sp].line; p = stack[sp].pos; jumped = 1;
    while (*p && upper(*p) != 'W') p++;
    kw("WHILE");
    do_while();
}

static void statement(void)
{
    skip();
    if (*p == ':') { p++; skip(); }      /* после прыжка (NEXT, RETURN) можем стоять на ':' */
    if (!*p) return;
    if (*p == '\'' || kw("REM")) { skip_to_end(); return; }
    if (*p == '?') { p++; do_print(); return; }
    if (kw("PRINT")) { do_print(); return; }
    if (kw("INPUT")) { do_input(); return; }
    if (kw("LET")) { char n[10]; if (read_name(n)) assign(n); else error("LET needs a variable"); return; }
    if (kw("IF")) { do_if(); return; }
    if (kw("ELSE")) { skip_to_end(); return; }               /* дошли из ветки THEN */
    if (kw("GOTO")) { go_line(arg_num()); return; }
    if (kw("GOSUB")) {
        int n = arg_num();
        if (sp == 40) { error("too many GOSUBs"); return; }
        struct frame f = { F_GOSUB, 0, 0, 0, cur, p };
        stack[sp++] = f;
        go_line(n);
        return;
    }
    if (kw("RETURN")) {
        while (sp && stack[sp - 1].kind != F_GOSUB) sp--;
        if (!sp) { error("RETURN without GOSUB"); return; }
        sp--; cur = stack[sp].line; p = stack[sp].pos; jumped = 1;
        return;
    }
    if (kw("FOR")) { do_for(); return; }
    if (kw("NEXT")) { do_next(); return; }
    if (kw("WHILE")) { do_while(); return; }
    if (kw("WEND")) { do_wend(); return; }
    if (kw("END") || kw("STOP")) { stop = 1; return; }
    if (kw("CLS")) { clear(); return; }
    if (kw("COLOR")) { color(arg_num() & 15); return; }
    if (kw("SLEEP")) { sleep_ms(arg_num()); return; }
    if (kw("BEEP")) { int f = arg_num(), ms = 100; skip(); if (*p == ',') { p++; ms = arg_num(); } beep(f, ms); return; }
    if (kw("PLAY")) {                       /* PLAY "T140 L8 C D E F G" — мелодия в фоне */
        struct val v = expr();
        if (!err) play(need_str(v));
        return;
    }
    if (kw("SOUND")) {                      /* SOUND частота, мс — нота в очередь (0 — пауза) */
        int f = arg_num(); expect(','); int ms = arg_num();
        if (!err) note(f, ms);
        return;
    }
    if (kw("DIM")) {
        char name[10];
        if (!read_name(name) || name[str_len(name) - 1] == '$') { error("DIM: only number arrays"); return; }
        struct var *v = &vars[var_index(name)];
        expect('(');
        int n = arg_num() + 1;
        expect(')');
        if (err) return;
        if (n < 1 || pool_used + n > ARRAY_POOL) { error("array is too big"); return; }
        v->arr = pool_used + 1; v->size = n;
        for (int i = 0; i < n; i++) pool[pool_used + i] = 0;
        pool_used += n;
        return;
    }
    /* графика — в окне RuniDesk */
    if (kw("PSET")) { int x = arg_num(); expect(','); int y = arg_num(); expect(','); int c = arg_num(); pixel(x, y, c); return; }
    if (kw("BOX")) {
        int x = arg_num(); expect(','); int y = arg_num(); expect(',');
        int w = arg_num(); expect(','); int h = arg_num(); expect(','); int c = arg_num();
        if (w > 0 && h > 0) fill_rect(x, y, w, h, c);
        return;
    }
    if (kw("GCLS")) { int c = 0; skip(); if (*p && *p != ':') c = arg_num(); fill_rect(0, 0, win_width(), win_height(), c); return; }
    if (kw("LINE")) {                                   /* LINE x1,y1,x2,y2,цвет */
        int x0 = arg_num(); expect(','); int y0 = arg_num(); expect(',');
        int x1 = arg_num(); expect(','); int y1 = arg_num(); expect(','); int c = arg_num();
        if (err) return;
        int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1, e = dx + dy;
        for (int k = 0; k < 2000; k++) {
            pixel(x0, y0, c);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * e;
            if (e2 >= dy) { e += dy; x0 += sx; }
            if (e2 <= dx) { e += dx; y0 += sy; }
        }
        return;
    }
    if (kw("CIRCLE")) {                                 /* CIRCLE x,y,r,цвет[,1 — закрашенный] */
        int cx = arg_num(); expect(','); int cy = arg_num(); expect(','); int r = arg_num(); expect(','); int c = arg_num();
        int fill = 0; skip(); if (*p == ',') { p++; fill = arg_num(); }
        if (err || r < 0 || r > 400) return;
        for (int dy = -r; dy <= r; dy++) {
            int dx = 0;
            while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
            if (fill) fill_rect(cx - dx, cy + dy, dx * 2 + 1, 1, c);
            else {
                int pdx = 0, ndy = dy < 0 ? dy + 1 : dy - 1;    /* контур: от ширины соседней строки до своей */
                while ((pdx + 1) * (pdx + 1) + ndy * ndy <= r * r) pdx++;
                if (dy == -r || dy == r) pdx = 0;
                fill_rect(cx - dx, cy + dy, dx - pdx + 1, 1, c);
                fill_rect(cx + pdx, cy + dy, dx - pdx + 1, 1, c);
            }
        }
        return;
    }
    if (kw("TEXT")) {
        int x = arg_num(); expect(','); int y = arg_num(); expect(',');
        struct val v = expr(); int c = 15;
        skip(); if (*p == ',') { p++; c = arg_num(); }
        char *s = v.is_str ? v.s : new_tmp();
        if (!v.is_str) num_str(v.n, s);
        draw_text(x, y, s, c);
        return;
    }
    char name[10];
    if (read_name(name)) { assign(name); return; }
    error("syntax error");
}

/* Выполнить строку (или команду) с текущего места до конца */
static void run_from(void)
{
    int count = 0;
    while (!err && !stop) {
        if (++count % 200 == 0 && key_ready()) {            /* Esc — стоп */
            int k = getkey();
            if (k == 27) { color(14); puts("Stopped (Esc)"); if (cur >= 0) { puts(" in line "); print_num(prog[cur].num); } putc('\n'); color(7); return; }
            pending_key = k;
        }
        jumped = 0;
        statement();
        if (err || stop) return;
        if (jumped) continue;
        skip();
        if (*p == ':') { p++; continue; }
        if (*p && !(upper(*p) == 'E' && kw("ELSE"))) { error("syntax error"); return; }
        if (cur < 0 || ++cur >= nlines) return;               /* следующая строка */
        p = prog[cur].text;
    }
}

static void clear_vars(void) { nvars = 0; pool_used = 0; sp = 0; }

static void run(void)
{
    clear_vars();
    err = stop = 0;
    if (!nlines) return;
    running = 1;
    cur = 0; p = prog[0].text;
    run_from();
    running = 0;
}

/* ---------------- редактирование программы ---------------- */
/* Внутри кавычек — как есть, остальное — заглавными */
static void normalize(char *s)
{
    int q = 0;
    for (; *s; s++) { if (*s == '"') q = !q; else if (!q) *s = upper(*s); }
}

static void store_line(int num, const char *text)
{
    int i = find_line(num);
    while (*text == ' ') text++;
    if (!*text) {                                           /* только номер — удалить строку */
        if (i >= 0) { for (int k = i; k < nlines - 1; k++) prog[k] = prog[k + 1]; nlines--; }
        return;
    }
    if (i < 0) {
        if (nlines == MAX_LINES) { error("program is too long"); return; }
        i = nlines;
        while (i > 0 && prog[i - 1].num > num) { prog[i] = prog[i - 1]; i--; }
        nlines++;
    }
    prog[i].num = num;
    copy(prog[i].text, text, LINE_LEN);
    normalize(prog[i].text);
}

static void list(int from, int to)
{
    for (int i = 0; i < nlines; i++) {
        if (prog[i].num < from || prog[i].num > to) continue;
        color(8); print_num(prog[i].num); color(7);
        putc(' '); puts(prog[i].text); putc('\n');
        if (key_ready() && getkey() == 27) return;
    }
}

static char filebuf[MAX_LINES * (LINE_LEN + 8)];

static void file_name(char *out)
{
    skip();
    int n = 0;
    if (*p == '"') p++;
    while (*p && *p != '"' && n < 60) out[n++] = *p++;
    out[n] = 0;
    int l = str_len(out), has_dot = 0;
    for (int i = 0; i < l; i++) if (out[i] == '.') has_dot = 1;
    if (!has_dot && l) copy(out + l, ".bas", 5);
}

static int load(const char *name)
{
    int n = read_file(name, filebuf, sizeof(filebuf) - 1);
    if (n < 0) return 0;
    filebuf[n] = 0;
    nlines = 0;
    for (char *s = filebuf; *s; ) {
        char *e = s;
        while (*e && *e != '\n') e++;
        int last = !*e;
        *e = 0;
        if (e > s && e[-1] == '\r') e[-1] = 0;
        const char *q = s;
        while (*q == ' ') q++;
        if (is_digit(*q)) { const char *rest; int num = to_int(q, &rest); store_line(num, rest); }
        if (last) break;
        s = e + 1;
    }
    return 1;
}

static void save(const char *name)
{
    int n = 0;
    for (int i = 0; i < nlines; i++) {
        char t[12];
        num_str(prog[i].num, t);
        for (char *q = t; *q; q++) filebuf[n++] = *q;
        filebuf[n++] = ' ';
        for (char *q = prog[i].text; *q; q++) filebuf[n++] = *q;
        filebuf[n++] = '\n';
    }
    if (write_file(name, filebuf, n)) { puts("Saved "); puts(name); putc('\n'); }
    else error("can not save the file");
}

static void help(void)
{
    color(14); puts("Runix BASIC\n"); color(7);
    puts("Lines with a number are stored:  10 PRINT \"HI\"\n");
    puts("RUN LIST NEW BYE  SAVE \"f\" LOAD \"f\"\n");
    puts("PRINT INPUT LET IF..THEN..ELSE GOTO\n");
    puts("GOSUB RETURN FOR..TO..STEP NEXT\n");
    puts("WHILE WEND DIM A(10) END REM CLS\n");
    puts("COLOR n  SLEEP ms  BEEP freq,ms\n");
    puts("PLAY \"T140 L8 C D E G\"  SOUND f,ms\n");
    puts("RND(n) ABS LEN VAL ASC SQR STR$ CHR$\n");
    puts("LEFT$ RIGHT$ MID$ INKEY INKEY$ TICKS\n");
    puts("In a window: PSET x,y,c  BOX x,y,w,h,c\n");
    puts("  TEXT x,y,\"s\",c  WIDTH HEIGHT\n");
    puts("  LINE x1,y1,x2,y2,c  GCLS c\n");
    puts("  CIRCLE x,y,r,c[,1=filled]  RGB(r,g,b)\n");
    puts("  MOUSEX MOUSEY MOUSEB (1 left, 2 right)\n");
    puts("Esc stops a program.\n");
}

/* Команда, набранная без номера строки */
static int command(char *line)
{
    p = line;
    if (kw("RUN")) { run(); return 1; }
    if (kw("LIST")) {
        int a = 0, b = 0x7FFFFFFF;
        skip();
        if (is_digit(*p)) { a = to_int(p, &p); b = a; }
        if (*p == '-') { p++; b = is_digit(*p) ? to_int(p, &p) : 0x7FFFFFFF; }
        list(a, b);
        return 1;
    }
    if (kw("NEW")) { nlines = 0; clear_vars(); return 1; }
    if (kw("SAVE")) { char f[72]; file_name(f); if (!f[0]) error("SAVE \"name\""); else save(f); return 1; }
    if (kw("LOAD")) {
        char f[72]; file_name(f);
        if (!load(f)) error("can not read the file");
        else { puts("Loaded "); print_num(nlines); puts(" lines\n"); }
        return 1;
    }
    if (kw("HELP")) { help(); return 1; }
    p = line;
    return 0;
}

int main(const char *args)
{
    rnd_seed = ticks();
    cur = -1;
    while (*args == ' ') args++;
    if (*args) {                                    /* basic файл.bas — запустить и выйти */
        if (!load(args)) { color(12); puts("basic: can not read "); puts(args); putc('\n'); color(7); return 1; }
        run();
        return err ? 1 : 0;
    }
    color(10); puts("Runix BASIC. "); color(7);
    puts("Type HELP, or a program:  10 PRINT \"HI\"  then RUN\n");
    for (;;) {
        color(14); puts("> "); color(7);
        char line[LINE_LEN];
        read_line(line, LINE_LEN);
        err = stop = 0;
        cur = -1;
        const char *q = line;
        while (*q == ' ') q++;
        if (!*q) continue;
        if (is_digit(*q)) { const char *rest; int n = to_int(q, &rest); store_line(n, rest); continue; }
        copy(direct, q, LINE_LEN);
        normalize(direct);
        p = direct;
        if (kw("BYE") || kw("EXIT") || kw("QUIT")) return 0;
        if (command(direct)) continue;
        p = direct;
        run_from();                                 /* сразу выполнить: PRINT 2+2 */
        if (!err && stop) stop = 0;
    }
}
