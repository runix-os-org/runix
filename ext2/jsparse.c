/* Runix JS: разбор текста программы в дерево */
#include "js.h"

enum { T_EOF, T_NUM, T_STR, T_TPL, T_ID, T_P, T_RE, T_PRIV };
/* знаки (T_P): код = номер в таблице */
static const char *const puncts[] = {
    ">>>=", "...", "===", "!==", "**=", "<<=", ">>=", ">>>", "&&=", "||=", "?\?=",
    "=>", "==", "!=", "<=", ">=", "&&", "||", "??", "?.", "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", "**",
    "{", "}", "(", ")", "[", "]", ";", ",", "<", ">", "+", "-", "*", "/", "%", "&", "|", "^", "!", "~", "?", ":", "=", ".", "@", 0 };
enum {
    P_USHR_EQ, P_DOTS, P_SEQ, P_SNE, P_POW_EQ, P_SHL_EQ, P_SHR_EQ, P_USHR, P_AND_EQ, P_OR_EQ, P_NUL_EQ,
    P_ARROW, P_EQ, P_NE, P_LE, P_GE, P_AND, P_OR, P_NUL, P_OPT, P_INC, P_DEC, P_ADD_EQ, P_SUB_EQ, P_MUL_EQ, P_DIV_EQ, P_MOD_EQ,
    P_BAND_EQ, P_BOR_EQ, P_XOR_EQ, P_SHL, P_SHR, P_POW,
    P_LB, P_RB, P_LP, P_RP, P_LS, P_RS, P_SEMI, P_COMMA, P_LT, P_GT, P_ADD, P_SUB, P_MUL, P_DIV, P_MOD, P_BAND, P_BOR, P_XOR,
    P_NOT, P_TILDE, P_Q, P_COLON, P_ASSIGN, P_DOT, P_AT
};

struct lex {
    const char *src; int len, pos, line;
    int t, p; int nl;                   /* тип, знак, перед токеном был перевод строки */
    int start, end;                     /* где токен в тексте */
    f64 num; struct jstr *s;            /* значение */
    int prev_t, prev_p;                 /* предыдущий токен (для / — деление или регулярное) */
    unsigned long long pst; int ctl;    /* (4.7) скобки: была ли перед "(" if/while/for — тогда после ")" стоит регулярное */
};
static struct lex L;
static const void *memchr_(const void *p, int c, int n);
static struct node *cur_fn;             /* функция, куда собираем var */
static int in_class_body;
static int lazy_on;                                      /* (4.1) ленивый разбор (ниже) */
static void lazy_body(struct node *f);
#ifdef JS_HOST
extern char *getenv(const char *);
static int getenv_nolazy(void) { return getenv("JST_NOLAZY") != 0; }
static int getenv_lazyall(void) { return getenv("JST_LAZYALL") != 0; }
#else
static int getenv_nolazy(void) { return 0; }
static int getenv_lazyall(void) { return 0; }
#endif

static void syntax(const char *what) __attribute__((noreturn));
static void syntax(const char *what)
{
    char m[160];
#ifdef JS_HOST
    { int b = L.start; while (b > 0 && L.start - b < 60 && L.src[b - 1] != '\n') b--;
      ksprintf(m, "%s (line %d) near: %.*s<HERE>%.30s", what, L.line, L.start - b, L.src + b, L.src + L.start); }
#else
    ksprintf(m, "%s (line %d)", what, L.line);
#endif
    js_throw_err("SyntaxError", m);
}

static int idstart(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c >= 128; }
static int idchar(int c) { return idstart(c) || (c >= '0' && c <= '9'); }

static void put_utf8(char *o, int *k, unsigned c)
{
    if (c < 0x80) o[(*k)++] = c;
    else if (c < 0x800) { o[(*k)++] = 0xC0 | c >> 6; o[(*k)++] = 0x80 | (c & 63); }
    else if (c < 0x10000) { o[(*k)++] = 0xE0 | c >> 12; o[(*k)++] = 0x80 | (c >> 6 & 63); o[(*k)++] = 0x80 | (c & 63); }
    else { o[(*k)++] = 0xF0 | c >> 18; o[(*k)++] = 0x80 | (c >> 12 & 63); o[(*k)++] = 0x80 | (c >> 6 & 63); o[(*k)++] = 0x80 | (c & 63); }
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

/* строка с \-экранированием: s[0..n) -> новая строка */
static struct jstr *unescape(const char *s, int n, int perm)
{
    static char buf[32768];                              /* (4.7) было 64 КБ: модулю тесно; длиннее — в памяти дерева */
    char *o = n < (int)sizeof buf ? buf : js_ast_alloc(n + 4);
    int k = 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (c != '\\' || i + 1 >= n) { o[k++] = c; continue; }
        c = s[++i];
        switch (c) {
        case 'n': o[k++] = '\n'; break;
        case 't': o[k++] = '\t'; break;
        case 'r': o[k++] = '\r'; break;
        case 'b': o[k++] = '\b'; break;
        case 'f': o[k++] = '\f'; break;
        case 'v': o[k++] = '\v'; break;
        case '0': if (i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9') { int v = 0; while (i < n && s[i] >= '0' && s[i] <= '7' && v < 32) v = v * 8 + s[i++] - '0'; i--; o[k++] = v; } else o[k++] = 0; break;
        case '\r': if (i + 1 < n && s[i + 1] == '\n') i++; break;
        case '\n': break;
        case 'x': if (i + 2 < n && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0) { put_utf8(o, &k, hexv(s[i + 1]) * 16 + hexv(s[i + 2])); i += 2; } else o[k++] = 'x'; break;
        case 'u': {
            unsigned v = 0;
            if (i + 1 < n && s[i + 1] == '{') { i += 2; while (i < n && s[i] != '}') { if (hexv(s[i]) >= 0) v = v * 16 + hexv(s[i]); i++; } }
            else { int j; for (j = 1; j <= 4 && i + j < n && hexv(s[i + j]) >= 0; j++) v = v * 16 + hexv(s[i + j]); i += j - 1; }
            if (v >= 0xD800 && v < 0xDC00 && i + 6 < n && s[i + 1] == '\\' && s[i + 2] == 'u') {   /* суррогатная пара */
                unsigned lo = 0; int ok = 1;
                for (int j = 3; j <= 6; j++) { int h = hexv(s[i + j]); if (h < 0) ok = 0; else lo = lo * 16 + h; }
                if (ok && lo >= 0xDC00 && lo < 0xE000) { v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); i += 6; }
            }
            put_utf8(o, &k, v);
            break;
        }
        default: o[k++] = c;
        }
    }
    return perm ? js_str_perm(o, k) : js_str_new(o, k);
}

static int regex_ok(void)
{
    if (L.prev_t == T_NUM || L.prev_t == T_STR || L.prev_t == T_TPL || L.prev_t == T_RE) return 0;
    if (L.prev_t == T_ID) {
        static const char *kw[] = { "return", "typeof", "case", "do", "else", "in", "of", "new", "delete", "void", "throw", "instanceof", "yield", "await", 0 };
        for (int i = 0; kw[i]; i++) if (L.s && !strcmp(L.s->d, kw[i])) return 1;
        return 0;
    }
    if (L.prev_t == T_P && L.prev_p == P_RP && L.ctl) return 1;      /* if (x) /re/.test(y) */
    if (L.prev_t == T_P && (L.prev_p == P_RP || L.prev_p == P_RS || L.prev_p == P_RB || L.prev_p == P_INC || L.prev_p == P_DEC)) return 0;
    return 1;
}

/* (4.7) Конец шаблона: i — сразу после `, ответ — место закрывающей `. Внутри ${...} бывают строки, комментарии,
   регулярные и новые шаблоны любой глубины; раньше апостроф во вложенном шаблоне ломал разбор всего скрипта. */
static int skip_tpl(const char *s, int i, int n, int lvl);
static int skip_expr(const char *s, int i, int n, int lvl)      /* i — сразу после "${", ответ — место закрывающей "}" */
{
    int depth = 0, prev = 0, w = 0;                      /* prev — последний значащий знак, w — где началось слово */
    while (i < n) {
        char c = s[i];
        if (c == '}') { if (!depth--) return i; }
        else if (c == '{') depth++;
        else if (c == '"' || c == '\'') { for (i++; i < n && s[i] != c; i++) if (s[i] == '\\') i++; }
        else if (c == '`') i = skip_tpl(s, i + 1, n, lvl + 1);
        else if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') i++; continue; }
        else if (c == '/' && i + 1 < n && s[i + 1] == '*') { i += 2; while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) i++; i += 2; continue; }
        else if (c == '/') {
            int re = !(idchar(prev) || prev == ')' || prev == ']' || prev == '}' || prev == '"' || prev == '\'' || prev == '`');
            if (!re && idchar(prev)) { int e = i; while (e > w && !idchar((u8)s[e - 1])) e--; re = (e - w == 6 && (!memcmp(s + w, "return", 6) || !memcmp(s + w, "typeof", 6))); }
            if (re) for (int cls = 0, j = i + 1; j < n && s[j] != '\n'; j++) {
                if (s[j] == '\\') j++; else if (s[j] == '[') cls = 1; else if (s[j] == ']') cls = 0; else if (s[j] == '/' && !cls) { i = j; break; }
            }
        }
        else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { i++; continue; }
        if (idchar((u8)c) && (!i || !idchar((u8)s[i - 1]))) w = i;
        prev = (u8)c; i++;
    }
    return n;
}
static int skip_tpl(const char *s, int i, int n, int lvl)
{
    if (lvl > 60) syntax("template is nested too deep");
    for (; i < n; i++) {
        if (s[i] == '\\') i++;
        else if (s[i] == '`') return i;
        else if (s[i] == '$' && i + 1 < n && s[i + 1] == '{') i = skip_expr(s, i + 2, n, lvl);
    }
    return n;
}

static void next(void)
{
    L.prev_t = L.t; L.prev_p = L.p;
    L.nl = 0;
    const char *s = L.src; int n = L.len;
    for (;;) {                                           /* пробелы и комментарии */
        if (L.pos >= n) break;
        char c = s[L.pos];
        if (c == '\n') { L.nl = 1; L.line++; L.pos++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { L.pos++; continue; }
        if ((u8)c == 0xC2 && L.pos + 1 < n && (u8)s[L.pos + 1] == 0xA0) { L.pos += 2; continue; }   /* неразрывный пробел */
        if ((u8)c == 0xEF && L.pos + 2 < n && (u8)s[L.pos + 1] == 0xBB && (u8)s[L.pos + 2] == 0xBF) { L.pos += 3; continue; }
        if ((u8)c == 0xE2 && L.pos + 2 < n && (u8)s[L.pos + 1] == 0x80 && ((u8)s[L.pos + 2] == 0xA8 || (u8)s[L.pos + 2] == 0xA9)) { L.nl = 1; L.pos += 3; continue; }
        if (c == '/' && L.pos + 1 < n && s[L.pos + 1] == '/') { while (L.pos < n && s[L.pos] != '\n') L.pos++; continue; }
        if (c == '/' && L.pos + 1 < n && s[L.pos + 1] == '*') {
            L.pos += 2;
            while (L.pos + 1 < n && !(s[L.pos] == '*' && s[L.pos + 1] == '/')) { if (s[L.pos] == '\n') { L.nl = 1; L.line++; } L.pos++; }
            L.pos += 2; continue;
        }
        if (c == '<' && L.pos + 3 < n && !memcmp(s + L.pos, "<!--", 4)) { while (L.pos < n && s[L.pos] != '\n') L.pos++; continue; }
        if (c == '-' && L.nl && L.pos + 2 < n && !memcmp(s + L.pos, "-->", 3)) { while (L.pos < n && s[L.pos] != '\n') L.pos++; continue; }
        break;
    }
    L.start = L.pos;
    if (L.pos >= n) { L.t = T_EOF; L.end = L.pos; return; }
    char c = s[L.pos];
    if (idstart((u8)c) || (c == '\\' && L.pos + 1 < n && s[L.pos + 1] == 'u')) {
        int b = L.pos;
        while (L.pos < n && (idchar((u8)s[L.pos]) || s[L.pos] == '\\')) L.pos++;
        L.t = T_ID;
        L.s = memchr_(s + b, '\\', L.pos - b) ? unescape(s + b, L.pos - b, 1) : js_str_perm(s + b, L.pos - b);
        L.end = L.pos; return;
    }
    if (c == '#' && L.pos + 1 < n && idstart((u8)s[L.pos + 1])) {   /* #приватное — просто имя с # */
        int b = L.pos++;
        while (L.pos < n && idchar((u8)s[L.pos])) L.pos++;
        L.t = T_ID; L.s = js_str_perm(s + b, L.pos - b); L.end = L.pos; return;
    }
    if ((c >= '0' && c <= '9') || (c == '.' && L.pos + 1 < n && s[L.pos + 1] >= '0' && s[L.pos + 1] <= '9')) {
        L.t = T_NUM;
        if (c == '0' && L.pos + 1 < n && ((s[L.pos + 1] | 32) == 'x' || (s[L.pos + 1] | 32) == 'o' || (s[L.pos + 1] | 32) == 'b')) {
            int base = (s[L.pos + 1] | 32) == 'x' ? 16 : (s[L.pos + 1] | 32) == 'o' ? 8 : 2;
            L.pos += 2;
            f64 v = 0;
            while (L.pos < n && (hexv(s[L.pos]) >= 0 || s[L.pos] == '_')) { if (s[L.pos] != '_') v = v * base + hexv(s[L.pos]); L.pos++; }
            if (L.pos < n && s[L.pos] == 'n') L.pos++;
            L.num = v; L.end = L.pos; return;
        }
        char tmp[80]; int k = 0, b = L.pos;
        while (L.pos < n && k < 78) {
            char d = s[L.pos];
            if ((d >= '0' && d <= '9') || d == '.') { tmp[k++] = d; L.pos++; continue; }
            if ((d == 'e' || d == 'E') && L.pos + 1 < n) { tmp[k++] = d; L.pos++; if (s[L.pos] == '+' || s[L.pos] == '-') tmp[k++] = s[L.pos++]; continue; }
            if (d == '_') { L.pos++; continue; }
            break;
        }
        (void)b;
        if (L.pos < n && s[L.pos] == 'n') L.pos++;     /* BigInt — как обычное число */
        extern f64 js_parse_num(const char *s, int len, int *used);
        int used;
        L.num = js_parse_num(tmp, k, &used);
        L.end = L.pos; return;
    }
    if (c == '"' || c == '\'') {
        int b = ++L.pos;
        while (L.pos < n && s[L.pos] != c) { if (s[L.pos] == '\\') L.pos++; else if (s[L.pos] == '\n') break; L.pos++; }
        if (L.pos >= n || s[L.pos] != c) syntax("unterminated string");
        L.s = unescape(s + b, L.pos - b, 1);
        L.pos++;
        L.t = T_STR; L.end = L.pos; return;
    }
    if (c == '`') {                                      /* шаблон: весь, с ${...} внутри */
        int b = ++L.pos;
        L.pos = skip_tpl(s, b, n, 0);
        for (int q = b; q < L.pos && q < n; q++) if (s[q] == '\n') L.line++;
        if (L.pos >= n) syntax("unterminated template");
        L.start = b; L.end = L.pos;
        L.pos++;
        L.t = T_TPL; return;
    }
    if (c == '/' && regex_ok()) {
        int b = ++L.pos, cls = 0;
        while (L.pos < n) {
            char d = s[L.pos];
            if (d == '\\') { L.pos += 2; continue; }
            if (d == '\n') syntax("unterminated regular expression");
            if (d == '[') cls = 1;
            else if (d == ']') cls = 0;
            else if (d == '/' && !cls) break;
            L.pos++;
        }
        L.s = js_str_perm(s + b, L.pos - b);
        L.pos++;
        int fb = L.pos;
        while (L.pos < n && idchar((u8)s[L.pos])) L.pos++;
        L.num = fb; L.start = fb; L.end = L.pos;
        L.t = T_RE; return;
    }
    static u8 plen[96]; static int pn;                   /* (4.3) длины знаков — один раз, и сразу мимо по первой букве */
    if (!pn) while (puncts[pn]) { plen[pn] = strlen(puncts[pn]); pn++; }
    for (int i = 0; i < pn; i++) {
        if (puncts[i][0] != c) continue;
        int l = plen[i];
        if (L.pos + l <= n && !memcmp(s + L.pos, puncts[i], l)) {
            if (i == P_OPT && L.pos + 2 < n && s[L.pos + 2] >= '0' && s[L.pos + 2] <= '9') continue;   /* a?.5:b */
            L.pos += l; L.t = T_P; L.p = i; L.end = L.pos;
            if (i == P_LP) L.pst = L.pst << 1 | (L.prev_t == T_ID && L.s && (!strcmp(L.s->d, "if") || !strcmp(L.s->d, "while") || !strcmp(L.s->d, "for")));
            else if (i == P_RP) { L.ctl = L.pst & 1; L.pst >>= 1; }
            return;
        }
    }
    syntax("unexpected character");
}

/* memchr без библиотеки */
static const void *memchr_(const void *p, int c, int n) { const u8 *s = p; for (int i = 0; i < n; i++) if (s[i] == c) return s + i; return 0; }

static int is_p(int p) { return L.t == T_P && L.p == p; }
static int is_id(const char *w) { return L.t == T_ID && !strcmp(L.s->d, w); }
static void expect(int p)
{
    if (!is_p(p)) { char m[60]; ksprintf(m, "expected '%s'", puncts[p]); syntax(m); }
    next();
}
static void semi(void)
{
    if (is_p(P_SEMI)) { next(); return; }
    if (is_p(P_RB) || L.t == T_EOF || L.nl) return;
    syntax("missing ;");
}

/* (4.0) имена файлов скриптов — для сообщений об ошибках "at файл:строка" */
#define NFILES 256
static const char *fnames[NFILES];
static int nfiles, js_parse_fid;
#ifdef JS_POSINFO
#define LINE_SHIFT 24
#else
#define LINE_SHIFT 20
#endif
const char *js_file_name(int line) { int f = (line >> LINE_SHIFT) & 255; return f > 0 && f <= nfiles ? fnames[f - 1] : "?"; }
int js_line_of(int line) { return line & ((1 << LINE_SHIFT) - 1); }
void js_files_reset(void) { nfiles = 0; js_parse_fid = 0; }
static struct jstr *js_num_perm(f64 v)                  /* (4.0) числовой ключ {1: ...} — в постоянную память (дерево сборщик не видит) */
{
    struct jstr *s = js_num_str(v);
    return js_str_perm(s->d, s->len);
}
static struct node *mk(int type)
{
#ifdef JS_HOST
    { extern unsigned long js_dbg_nodes; js_dbg_nodes++; }
#endif
    struct node *n = js_ast_alloc(sizeof(struct node));
#ifdef JS_POSINFO
    n->type = type; n->line = L.start | js_parse_fid << 24;  /* отладка на Mac: смещение в файле вместо строки */
#else
    n->type = type; n->line = L.line | js_parse_fid << 20;   /* (4.0) номер файла — в старших битах */
#endif
    return n;
}

static const char *reserved[] = { "break", "case", "catch", "class", "const", "continue", "debugger", "default", "delete", "do",
    "else", "export", "extends", "finally", "for", "function", "if", "import", "in", "instanceof", "new", "return", "super",
    "switch", "this", "throw", "try", "typeof", "var", "void", "while", "with", "null", "true", "false", 0 };
static int is_reserved(struct jstr *s) { for (int i = 0; reserved[i]; i++) if (!strcmp(s->d, reserved[i])) return 1; return 0; }

/* ---------- состояние для заглядывания вперёд ---------- */
static struct lex save(void) { return L; }
static void restore(struct lex s) { L = s; }

static struct node *expr(void);
static struct node *assign(void);
static struct node *stmt(void);
static struct node *func_rest(struct node *f, int arrow);
static int fn_pending_start = -1;                        /* (4.4) начало "function" для следующего func_rest */
static struct node *func_rest_at(struct node *f, int ks) { fn_pending_start = ks; return func_rest(f, 0); }
static struct node *pattern(void);
static struct node *class_def(void);
static struct node *unary(void);

static void add_var(struct node *pat)                    /* имена из шаблона -> список var функции */
{
    if (!pat || !cur_fn) return;
    switch (pat->type) {
    case N_ID: { struct node *v = mk(N_ID); v->s = pat->s; v->next = cur_fn->c; cur_fn->c = v; break; }
    case N_DEFAULT: case N_REST: add_var(pat->a); break;
    case N_PATTERN_ARR: for (struct node *e = pat->a; e; e = e->next) add_var(e); break;
    case N_PATTERN_OBJ: for (struct node *e = pat->a; e; e = e->next) add_var(e->type == N_PROP ? e->b : e); break;
    }
}

/* выражение -> шаблон (для (a, b) => и [a, b] = ...) */
static struct node *to_pattern(struct node *e)
{
    if (!e) return e;
    switch (e->type) {
    case N_ID: case N_MEMBER: case N_INDEX: case N_PATTERN_ARR: case N_PATTERN_OBJ: case N_DEFAULT: case N_REST: return e;
    case N_ASSIGN: if (e->op) break; { struct node *d = mk(N_DEFAULT); d->a = to_pattern(e->a); d->b = e->b; return d; }
    case N_SPREAD: { struct node *r = mk(N_REST); r->a = to_pattern(e->a); return r; }
    case N_ARR: {
        struct node *p = mk(N_PATTERN_ARR), **t = &p->a;
        for (struct node *x = e->a; x; ) { struct node *nx = x->next; x->next = 0; *t = x->type == N_HOLE ? x : to_pattern(x); t = &(*t)->next; x = nx; }
        return p;
    }
    case N_OBJ: {
        struct node *p = mk(N_PATTERN_OBJ), **t = &p->a;
        for (struct node *x = e->a; x; ) {
            struct node *nx = x->next; x->next = 0;
            if (x->type == N_SPREAD) { struct node *r = mk(N_REST); r->a = to_pattern(x->a); *t = r; }
            else { x->b = to_pattern(x->b); *t = x; }
            t = &(*t)->next; x = nx;
        }
        return p;
    }
    }
    syntax("invalid assignment target");
}

/* ---------- первичные выражения ---------- */
static struct node *template_lit(int b, int e)
{
    struct node *t = mk(N_TPL), **tail = &t->a;
    const char *s = L.src;
    int i = b, piece = b;
    while (i <= e) {
        if (i < e && s[i] == '\\') { i += 2; continue; }
        if (i == e || (s[i] == '$' && i + 1 < e && s[i + 1] == '{')) {
            struct node *str = mk(N_STR);
            str->s = unescape(s + piece, i - piece, 1);
            for (int q = piece; q < i; q++) if (s[q] == '\\') { str->a = mk(N_STR); str->a->s = js_str_perm(s + piece, i - piece); break; }   /* (4.7) String.raw: как написано */
            *tail = str; tail = &str->next;
            if (i == e) break;
            int j = skip_expr(s, i + 2, e, 0);
            struct lex sv = L;
            L.pos = i + 2; L.len = j; L.t = T_P; L.p = P_LP;
            next();
            struct node *x = expr();
            if (L.t != T_EOF) syntax("bad ${...} in template");
            int line = L.line;
            L = sv; L.line = line;
            *tail = x; tail = &x->next;
            i = j + 1; piece = i;
            continue;
        }
        i++;
    }
    return t;
}

static struct node *obj_lit(void)
{
    struct node *o = mk(N_OBJ), **tail = &o->a;
    next();
    while (!is_p(P_RB)) {
        struct node *p;
        if (is_p(P_DOTS)) { next(); p = mk(N_SPREAD); p->a = assign(); }
        else {
            p = mk(N_PROP);
            int fl = 0;
            if ((is_id("get") || is_id("set") || is_id("async")) ) {
                struct lex sv = save();
                const char *w = L.s->d;
                next();
                if (!is_p(P_COLON) && !is_p(P_COMMA) && !is_p(P_LP) && !is_p(P_RB) && !is_p(P_ASSIGN)) fl = w[0] == 'g' ? F_GET : w[0] == 's' ? F_SET : F_ASYNC;
                else restore(sv);
            }
            if (is_p(P_MUL)) { next(); fl |= F_GEN; }
            if (is_p(P_LS)) { next(); p->a = assign(); expect(P_RS); p->flags |= F_COMP; }
            else if (L.t == T_ID || L.t == T_STR) { p->s = L.s; next(); }
            else if (L.t == T_NUM) { p->s = js_num_perm(L.num); next(); }
            else syntax("bad property name");
            if (is_p(P_LP)) {                            /* метод */
                struct node *f = mk(N_FUNC);
                f->s = p->s; f->flags = (fl & (F_ASYNC | F_GEN)) | F_METHOD;
                p->b = func_rest(f, 0);
                p->flags |= F_METHOD | (fl & (F_GET | F_SET));
            } else if (is_p(P_COLON)) { next(); p->b = assign(); }
            else {                                       /* {a} и {a = 1} (в шаблоне) */
                struct node *id = mk(N_ID); id->s = p->s;
                p->flags |= F_SHORT;
                if (is_p(P_ASSIGN)) { next(); struct node *d = mk(N_ASSIGN); d->a = id; d->b = assign(); p->b = d; }
                else p->b = id;
            }
        }
        *tail = p; tail = &p->next;
        if (!is_p(P_RB)) expect(P_COMMA);
    }
    next();
    return o;
}

static struct node *arr_lit(void)
{
    struct node *a = mk(N_ARR), **tail = &a->a;
    next();
    while (!is_p(P_RS)) {
        struct node *e;
        if (is_p(P_COMMA)) { e = mk(N_HOLE); *tail = e; tail = &e->next; next(); continue; }
        if (is_p(P_DOTS)) { next(); e = mk(N_SPREAD); e->a = assign(); }
        else e = assign();
        *tail = e; tail = &e->next;
        if (!is_p(P_RS)) expect(P_COMMA);
    }
    next();
    return a;
}

/* после "(": это стрелка? (смотрим, что за парной скобкой идёт =>) */
static int arrow_ahead(void)
{
    js_time_check();                                     /* (4.6) тысячи вложенных скобок просматриваются заново на каждой: сработает предел времени */
    struct lex sv = save();
    int depth = is_p(P_LP) ? 0 : 1, r = 0;
    while (L.t != T_EOF) {
        if (L.t == T_P) {
            if (L.p == P_LP || L.p == P_LS || L.p == P_LB) depth++;
            else if (L.p == P_RP || L.p == P_RS || L.p == P_RB) { if (!--depth) { next(); r = is_p(P_ARROW) && !L.nl; break; } }
        }
        next();
    }
    restore(sv);
    return r;
}

static struct node *arrow_from_params(struct node *params, int async)
{
    struct node *f = mk(N_FUNC);
    f->flags = F_ARROW | (async ? F_ASYNC : 0);
    f->a = params;
    int n = 0; for (struct node *p = params; p; p = p->next) n++;
    f->op = n;
    expect(P_ARROW);
    struct node *save_fn = cur_fn;
    cur_fn = f;
    if (is_p(P_LB) && lazy_on) lazy_body(f);
    else if (is_p(P_LB)) {
        struct node *b = mk(N_BLOCK), **t = &b->a;
        next();
        while (!is_p(P_RB)) { if (L.t == T_EOF) syntax("missing }"); struct node *s = stmt(); *t = s; t = &s->next; }
        next();
        f->b = b;
    } else { f->b = assign(); f->flags |= F_EXPRBODY; }
    cur_fn = save_fn;
    if ((f->flags & F_ARGS) && save_fn) save_fn->flags |= F_ARGS;    /* arguments в стрелке — от внешней функции */
    return f;
}

static struct node *paren_params(void)                   /* после "(" — до ")" включительно */
{
    struct node *head = 0, **t = &head;
    while (!is_p(P_RP)) {
        struct node *p;
        if (is_p(P_DOTS)) { next(); p = mk(N_REST); p->a = pattern(); }
        else {
            p = pattern();
            if (is_p(P_ASSIGN)) { next(); struct node *d = mk(N_DEFAULT); d->a = p; d->b = assign(); p = d; }
        }
        *t = p; t = &p->next;
        if (!is_p(P_RP)) expect(P_COMMA);
    }
    next();
    return head;
}

static struct node *primary(void)
{
    struct node *n;
    switch (L.t) {
    case T_NUM: n = mk(N_NUM); n->n = L.num; next(); return n;
    case T_STR: n = mk(N_STR); n->s = L.s; next(); return n;
    case T_TPL: { int b = L.start, e = L.end; n = template_lit(b, e); next(); return n; }
    case T_RE: {
        n = mk(N_RE); n->s = L.s;
        struct node *fl = mk(N_STR); fl->s = js_str_perm(L.src + L.start, L.end - L.start);
        n->a = fl; next(); return n;
    }
    case T_P:
        if (L.p == P_LP) {
            if (arrow_ahead()) { next(); return arrow_from_params(paren_params(), 0); }
            next();
            n = expr();
            expect(P_RP);
            return n;
        }
        if (L.p == P_LS) return arr_lit();
        if (L.p == P_LB) return obj_lit();
        syntax("unexpected symbol");
    case T_ID: {
        struct jstr *w = L.s;
        if (!strcmp(w->d, "function")) {
            int fks = L.start;
            next();
            n = mk(N_FUNC);
            if (is_p(P_MUL)) { next(); n->flags |= F_GEN; }
            if (L.t == T_ID && !is_p(P_LP)) { n->s = L.s; next(); }
            return func_rest_at(n, fks);
        }
        if (!strcmp(w->d, "async")) {
            int aks = L.start;
            struct lex sv = save();
            next();
            if (is_id("function") && !L.nl) {
                next(); n = mk(N_FUNC); n->flags |= F_ASYNC;
                if (is_p(P_MUL)) { next(); n->flags |= F_GEN; }
                if (L.t == T_ID && !is_p(P_LP)) { n->s = L.s; next(); }
                return func_rest_at(n, aks);
            }
            if (L.t == T_ID && !L.nl) {                  /* async x => */
                struct node *id = mk(N_ID); id->s = L.s;
                struct lex sv2 = save(); next();
                if (is_p(P_ARROW)) return arrow_from_params(id, 1);
                restore(sv2);
            }
            if (is_p(P_LP) && !L.nl && arrow_ahead()) { next(); return arrow_from_params(paren_params(), 1); }
            restore(sv);
        }
        if (!strcmp(w->d, "class")) return class_def();
        if (!strcmp(w->d, "this")) { next(); return mk(N_THIS); }
        if (!strcmp(w->d, "null")) { next(); return mk(N_NULL); }
        if (!strcmp(w->d, "true")) { next(); return mk(N_TRUE); }
        if (!strcmp(w->d, "false")) { next(); return mk(N_FALSE); }
        if (!strcmp(w->d, "super")) { next(); return mk(N_SUPER); }
        if (!strcmp(w->d, "new")) {
            next();
            if (is_p(P_DOT)) { next(); next(); n = mk(N_THIS); n->op = 1; return n; }   /* new.target */
            n = mk(N_NEW);
            /* callee: член-выражение без вызова */
            struct node *c = primary();
            for (;;) {
                if (is_p(P_DOT)) { next(); struct node *m = mk(N_MEMBER); m->a = c; m->s = L.s; next(); c = m; }
                else if (is_p(P_LS)) { next(); struct node *m = mk(N_INDEX); m->a = c; m->b = expr(); expect(P_RS); c = m; }
                else break;
            }
            n->a = c;
            if (is_p(P_LP)) {
                next();
                struct node **t = &n->b;
                while (!is_p(P_RP)) {
                    struct node *e;
                    if (is_p(P_DOTS)) { next(); e = mk(N_SPREAD); e->a = assign(); } else e = assign();
                    *t = e; t = &e->next;
                    if (!is_p(P_RP)) expect(P_COMMA);
                }
                next();
            }
            return n;
        }
        if (w->d[0] == '#' && L.pos >= 0) {              /* (4.7) #поле in объект */
            struct jstr *pn = w; next();
            if (is_id("in")) { n = mk(N_STR); n->s = pn; return n; }
            n = mk(N_ID); n->s = pn; return n;
        }
        if (is_reserved(w) && strcmp(w->d, "arguments")) { char m[60]; ksprintf(m, "unexpected '%s'", w->d); syntax(m); }
        n = mk(N_ID); n->s = w;
        if (!strcmp(w->d, "arguments") && cur_fn) cur_fn->flags |= F_ARGS;
        next();
        if (is_p(P_ARROW) && !L.nl) return arrow_from_params(n, 0);
        return n;
    }
    default: syntax("unexpected end of the script");
    }
}

static struct node *call_args(struct node *callee, int opt)
{
    struct node *c = mk(N_CALL);
    c->a = callee;
    if (opt) c->flags |= F_OPT;
    struct node **t = &c->b;
    next();
    while (!is_p(P_RP)) {
        struct node *e;
        if (is_p(P_DOTS)) { next(); e = mk(N_SPREAD); e->a = assign(); } else e = assign();
        *t = e; t = &e->next;
        if (!is_p(P_RP)) expect(P_COMMA);
    }
    next();
    return c;
}

static struct node *postfix_chain(struct node *n)
{
    int chain = 0;
    for (;;) {
        if (is_p(P_DOT)) {
            next();
            if (L.t != T_ID) syntax("expected a name after .");
            struct node *m = mk(N_MEMBER); m->a = n; m->s = L.s; next(); n = m;
        } else if (is_p(P_OPT)) {
            next(); chain = 1;
            if (is_p(P_LP)) n = call_args(n, 1);
            else if (is_p(P_LS)) { next(); struct node *m = mk(N_INDEX); m->a = n; m->b = expr(); m->flags |= F_OPT; expect(P_RS); n = m; }
            else { struct node *m = mk(N_MEMBER); m->a = n; m->s = L.s; m->flags |= F_OPT; next(); n = m; }
        } else if (is_p(P_LS)) {
            next(); struct node *m = mk(N_INDEX); m->a = n; m->b = expr(); expect(P_RS); n = m;
        } else if (is_p(P_LP)) n = call_args(n, 0);
        else if (L.t == T_TPL && !L.nl) {                /* tag`...` */
            struct node *t = mk(N_TTAG); t->a = n; t->b = template_lit(L.start, L.end); next(); n = t;
        } else break;
    }
    if (chain) { struct node *c = mk(N_OPTCHAIN); c->a = n; n = c; }
    return n;
}

static struct node *postfix(void)
{
    struct node *n = postfix_chain(primary());
    if ((is_p(P_INC) || is_p(P_DEC)) && !L.nl) {
        struct node *u = mk(N_UPDATE); u->op = is_p(P_INC) ? '+' : '-'; u->a = n; next(); return u;
    }
    return n;
}

static struct node *unary(void)
{
    JS_SP_CHECK();                                       /* (4.6) ((((( сто тысяч раз */
    if (L.t == T_P) {
        int p = L.p;
        if (p == P_NOT || p == P_SUB || p == P_ADD || p == P_TILDE) {
            next(); struct node *n = mk(N_UNARY); n->op = p == P_NOT ? '!' : p == P_SUB ? '-' : p == P_ADD ? '+' : '~'; n->a = unary(); return n;
        }
        if (p == P_INC || p == P_DEC) { next(); struct node *n = mk(N_UPDATE); n->op = p == P_INC ? '+' : '-'; n->flags |= F_PREFIX; n->a = unary(); return n; }
    }
    if (L.t == T_ID) {
        int type = is_id("typeof") ? N_TYPEOF : is_id("delete") ? N_DELETE : is_id("void") ? N_VOID : 0;
        if (!type && is_id("await")) {
            struct lex sv = save(); next();
            if (!L.nl && !is_p(P_RP) && !is_p(P_SEMI) && !is_p(P_COMMA) && !is_p(P_ASSIGN) && !is_p(P_DOT) && !is_p(P_RB) && L.t != T_EOF) { restore(sv); type = N_AWAIT; }
            else restore(sv);
        }
        if (type) { next(); struct node *n = mk(type); n->a = unary(); return n; }
    }
    return postfix();
}

/* двоичные: приоритеты */
static int bin_prec(int *op)
{
    if (L.t == T_ID) {
        if (is_id("instanceof")) { *op = 'I'; return 10; }
        if (is_id("in")) { *op = 'N'; return 10; }
        return -1;
    }
    if (L.t != T_P) return -1;
    switch (L.p) {
    case P_NUL: *op = 'Q'; return 1;
    case P_OR: *op = 'O'; return 2;
    case P_AND: *op = 'A'; return 3;
    case P_BOR: *op = '|'; return 4;
    case P_XOR: *op = '^'; return 5;
    case P_BAND: *op = '&'; return 6;
    case P_EQ: *op = 'e'; return 7;
    case P_NE: *op = 'n'; return 7;
    case P_SEQ: *op = 'E'; return 7;
    case P_SNE: *op = 'X'; return 7;
    case P_LT: *op = '<'; return 10;
    case P_GT: *op = '>'; return 10;
    case P_LE: *op = 'l'; return 10;
    case P_GE: *op = 'g'; return 10;
    case P_SHL: *op = 'L'; return 11;
    case P_SHR: *op = 'R'; return 11;
    case P_USHR: *op = 'U'; return 11;
    case P_ADD: *op = '+'; return 12;
    case P_SUB: *op = '-'; return 12;
    case P_MUL: *op = '*'; return 13;
    case P_DIV: *op = '/'; return 13;
    case P_MOD: *op = '%'; return 13;
    case P_POW: *op = 'P'; return 14;
    }
    return -1;
}
static int no_in;
static struct node *binary(int minp)
{
    JS_SP_CHECK();                                       /* (4.6) ((((( сто тысяч раз */
    struct node *l = unary();
    for (;;) {
        int op, p = bin_prec(&op);
        if (p < 0 || p < minp || (op == 'N' && no_in)) break;
        next();
        struct node *r = binary(op == 'P' ? p : p + 1);  /* ** — справа налево */
        struct node *n = mk(op == 'O' || op == 'A' || op == 'Q' ? N_LOGIC : N_BIN);
        n->op = op; n->a = l; n->b = r;
        l = n;
    }
    return l;
}

static struct node *cond(void)
{
    struct node *c = binary(0);
    if (!is_p(P_Q)) return c;
    next();
    struct node *n = mk(N_COND);
    int s = no_in; no_in = 0;
    n->a = c; n->b = assign();
    no_in = s;
    expect(P_COLON);
    n->c = assign();
    return n;
}

static struct node *assign(void)
{
    JS_SP_CHECK();                                       /* (4.6) ((((( сто тысяч раз */
    if (is_id("yield")) { next(); struct node *n = mk(N_YIELD); if (is_p(P_MUL)) { next(); n->op = '*'; } if (!is_p(P_RP) && !is_p(P_SEMI) && !is_p(P_RB) && !is_p(P_COMMA) && !L.nl) n->a = assign(); else n->a = mk(N_UNDEF); return n; }
    struct node *l = cond();
    if (L.t != T_P) return l;
    int op = -1;
    switch (L.p) {
    case P_ASSIGN: op = 0; break;
    case P_ADD_EQ: op = '+'; break; case P_SUB_EQ: op = '-'; break; case P_MUL_EQ: op = '*'; break;
    case P_DIV_EQ: op = '/'; break; case P_MOD_EQ: op = '%'; break; case P_POW_EQ: op = 'P'; break;
    case P_SHL_EQ: op = 'L'; break; case P_SHR_EQ: op = 'R'; break; case P_USHR_EQ: op = 'U'; break;
    case P_BAND_EQ: op = '&'; break; case P_BOR_EQ: op = '|'; break; case P_XOR_EQ: op = '^'; break;
    case P_AND_EQ: op = 'A'; break; case P_OR_EQ: op = 'O'; break; case P_NUL_EQ: op = 'Q'; break;
    }
    if (op < 0) return l;
    next();
    struct node *n = mk(N_ASSIGN);
    n->op = op;
    n->a = op ? l : to_pattern(l);
    if (op && l->type != N_ID && l->type != N_MEMBER && l->type != N_INDEX) syntax("invalid assignment target");
    n->b = assign();
    return n;
}

static struct node *expr(void)
{
    struct node *e = assign();
    if (!is_p(P_COMMA)) return e;
    struct node *s = mk(N_SEQ), **t = &s->a;
    *t = e; t = &e->next;
    while (is_p(P_COMMA)) { next(); struct node *x = assign(); *t = x; t = &x->next; }
    return s;
}

/* ---------- шаблоны (деструктуризация) ---------- */
static struct node *pattern(void)
{
    JS_SP_CHECK();                                       /* (4.6) ((((( сто тысяч раз */
    if (is_p(P_LS)) {
        struct node *p = mk(N_PATTERN_ARR), **t = &p->a;
        next();
        while (!is_p(P_RS)) {
            struct node *e;
            if (is_p(P_COMMA)) { e = mk(N_HOLE); next(); *t = e; t = &e->next; continue; }
            if (is_p(P_DOTS)) { next(); e = mk(N_REST); e->a = pattern(); }
            else {
                e = pattern();
                if (is_p(P_ASSIGN)) { next(); struct node *d = mk(N_DEFAULT); d->a = e; d->b = assign(); e = d; }
            }
            *t = e; t = &e->next;
            if (!is_p(P_RS)) expect(P_COMMA);
        }
        next();
        return p;
    }
    if (is_p(P_LB)) {
        struct node *p = mk(N_PATTERN_OBJ), **t = &p->a;
        next();
        while (!is_p(P_RB)) {
            struct node *e;
            if (is_p(P_DOTS)) { next(); e = mk(N_REST); e->a = pattern(); }
            else {
                e = mk(N_PROP);
                if (is_p(P_LS)) { next(); e->a = assign(); expect(P_RS); e->flags |= F_COMP; }
                else if (L.t == T_ID || L.t == T_STR) { e->s = L.s; next(); }
                else if (L.t == T_NUM) { e->s = js_num_perm(L.num); next(); }
                else syntax("bad pattern");
                if (is_p(P_COLON)) { next(); e->b = pattern(); }
                else { struct node *id = mk(N_ID); id->s = e->s; e->b = id; }
                if (is_p(P_ASSIGN)) { next(); struct node *d = mk(N_DEFAULT); d->a = e->b; d->b = assign(); e->b = d; }
            }
            *t = e; t = &e->next;
            if (!is_p(P_RB)) expect(P_COMMA);
        }
        next();
        return p;
    }
    if (L.t != T_ID) syntax("expected a name");
    struct node *id = mk(N_ID); id->s = L.s; next();
    return id;
}

/* ---------- (4.1) ленивый разбор ----------
   У больших скриптов (YouTube: 10 МБ, 2 млн узлов) тело функции сначала только пропускаем (считая скобки),
   а разбираем при первом вызове — как V8. Большая часть кода никогда не вызывается: дерево в разы меньше. */
struct lazy { const char *src; int len, pos, line, start, fid; int fs, fe; };   /* fs..fe — текст функции для toString */
static int fn_kw_start = -1;                             /* (4.4) где начался текущий "function" */
static void lazy_body(struct node *f)                    /* текущий токен — '{' тела */
{
    struct lazy *z = js_ast_alloc(sizeof *z);
    z->src = L.src; z->len = L.len; z->pos = L.pos; z->line = L.line; z->start = L.start; z->fid = js_parse_fid;
    z->fs = fn_kw_start >= 0 ? fn_kw_start : L.start; fn_kw_start = -1; z->fe = -1;
    int depth = 1;
    next();
    for (;;) {
        if (L.t == T_EOF) syntax("missing } at the end of a function");
        if (L.t == T_P) { if (L.p == P_LB) depth++; else if (L.p == P_RB && --depth == 0) break; }
        else if (L.t == T_ID && L.s && L.s->len == 9 && !memcmp(L.s->d, "arguments", 9)) f->flags |= F_ARGS;
        next();
    }
    z->fe = L.start + 1;                                 /* после закрывающей } */
    next();
    f->b = 0; f->d = (struct node *)(void *)z;
}
/* (4.4) исходный текст функции (Function.prototype.toString, как в браузерах). 0 — неизвестен */
int js_fn_src(struct node *f, const char **p)
{
    struct lazy *z = f ? (struct lazy *)(void *)f->d : 0;
    if (!z || z->fe <= z->fs || z->fs < 0 || z->fe > z->len) return 0;
    *p = z->src + z->fs; return z->fe - z->fs;
}
/* разобрать отложенное тело (зовёт call_fn перед первым вызовом) */
void js_lazy_parse(struct node *f)
{
    struct lazy *z = (struct lazy *)(void *)f->d;
    struct lex sv = L; struct node *save_fn = cur_fn; int sfid = js_parse_fid, slazy = lazy_on, scls = in_class_body;
    memset(&L, 0, sizeof L);
    L.src = z->src; L.len = z->len; L.pos = z->pos; L.line = z->line; L.start = z->start; L.t = T_P; L.p = P_LB;
    js_parse_fid = z->fid; lazy_on = 1; in_class_body = 0;
    cur_fn = f;
    next();
    struct node *b = mk(N_BLOCK), **t = &b->a;
    while (!is_p(P_RB)) { if (L.t == T_EOF) syntax("missing } at the end of a function"); struct node *st = stmt(); *t = st; t = &st->next; }
    f->b = b;                                            /* (4.4) f->d (struct lazy) остаётся: из него toString */
    L = sv; cur_fn = save_fn; js_parse_fid = sfid; lazy_on = slazy; in_class_body = scls;
}

/* ---------- функции и классы ---------- */
static struct node *func_rest(struct node *f, int arrow)
{
    (void)arrow;
    int ks = fn_pending_start; fn_pending_start = -1;
    expect(P_LP);
    struct node *save_fn = cur_fn;
    cur_fn = f;
    f->a = paren_params();
    int n = 0; for (struct node *p = f->a; p; p = p->next) if (p->type != N_REST && p->type != N_DEFAULT) n++;
    f->op = n;
    if (!is_p(P_LB)) syntax("expected {");
    if (lazy_on) { fn_kw_start = ks; lazy_body(f); cur_fn = save_fn; return f; }
    next();
    struct node *b = mk(N_BLOCK), **t = &b->a;
    while (!is_p(P_RB)) { if (L.t == T_EOF) syntax("missing } at the end of a function"); struct node *s = stmt(); *t = s; t = &s->next; }
    next();
    f->b = b;
    cur_fn = save_fn;
    return f;
}

static struct node *class_def(void)
{
    next();
    struct node *c = mk(N_CLASS);
    if (L.t == T_ID && !is_id("extends")) { c->s = L.s; next(); }
    if (is_id("extends")) { next(); c->a = postfix_chain(primary()); }
    expect(P_LB);
    struct node **t = &c->b;
    in_class_body++;
    while (!is_p(P_RB)) {
        if (is_p(P_SEMI)) { next(); continue; }
        struct node *m = mk(N_PROP);
        int fl = 0;
        if (is_id("static")) {
            struct lex sv = save(); next();
            if (is_p(P_LP) || is_p(P_ASSIGN) || is_p(P_SEMI)) restore(sv);
            else if (is_p(P_LB)) {                       /* static { ... } */
                struct node *f = mk(N_FUNC); f->flags = F_METHOD;
                struct node *save_fn = cur_fn; cur_fn = f;
                next();
                struct node *b = mk(N_BLOCK), **bt = &b->a;
                while (!is_p(P_RB)) { struct node *s = stmt(); *bt = s; bt = &s->next; }
                next(); cur_fn = save_fn;
                f->b = b; m->b = f; m->flags = F_STATIC | F_METHOD; m->s = js_atom_c("%static");
                *t = m; t = &m->next; continue;
            } else fl |= F_STATIC;
        }
        if (is_id("get") || is_id("set") || is_id("async")) {
            struct lex sv = save(); const char *w = L.s->d; next();
            if (!is_p(P_LP) && !is_p(P_ASSIGN) && !is_p(P_SEMI) && !L.nl) fl |= w[0] == 'g' ? F_GET : w[0] == 's' ? F_SET : F_ASYNC;
            else restore(sv);
        }
        if (is_p(P_MUL)) { next(); fl |= F_GEN; }
        if (is_p(P_LS)) { next(); m->a = assign(); expect(P_RS); m->flags |= F_COMP; }
        else if (L.t == T_ID || L.t == T_STR) { m->s = L.s; next(); }
        else if (L.t == T_NUM) { m->s = js_num_perm(L.num); next(); }
        else syntax("bad class member");
        if (is_p(P_LP)) {
            struct node *f = mk(N_FUNC);
            f->s = m->s; f->flags = (fl & (F_ASYNC | F_GEN)) | F_METHOD;
            m->b = func_rest(f, 0);
            m->flags |= F_METHOD | (fl & (F_GET | F_SET | F_STATIC));
        } else {                                         /* поле: x = 1; */
            m->type = N_FIELD;
            m->flags |= fl & F_STATIC;
            if (is_p(P_ASSIGN)) {
                next();
                struct node *f = mk(N_FUNC);             /* как стрелка: this — объект */
                f->flags = F_METHOD | F_EXPRBODY;
                struct node *save_fn = cur_fn; cur_fn = f;
                f->b = assign();
                cur_fn = save_fn;
                m->b = f;
            }
            semi();
        }
        *t = m; t = &m->next;
    }
    in_class_body--;
    next();
    return c;
}

/* ---------- инструкции ---------- */
static struct node *block(void)
{
    struct node *b = mk(N_BLOCK), **t = &b->a;
    expect(P_LB);
    while (!is_p(P_RB)) { if (L.t == T_EOF) syntax("missing }"); struct node *s = stmt(); *t = s; t = &s->next; }
    next();
    return b;
}

static struct node *var_decl(int kind, int need_init)
{
    struct node *v = mk(N_VAR), **t = &v->a;
    v->flags = kind;
    next();
    for (;;) {
        struct node *d = mk(N_DEFAULT);
        d->a = pattern();
        if (!kind) add_var(d->a);
        if (is_p(P_ASSIGN)) { next(); d->b = assign(); }
        else if (need_init && kind == F_CONST && !(is_id("of") || is_id("in"))) syntax("const needs a value");
        *t = d; t = &d->next;
        if (!is_p(P_COMMA)) break;
        next();
    }
    return v;
}

static int is_decl_start(void)
{
    if (is_id("var")) return 1;
    if (is_id("const")) return 1;
    if (is_id("let")) { struct lex sv = save(); next(); int r = L.t == T_ID || is_p(P_LS) || is_p(P_LB); restore(sv); return r; }
    return 0;
}
static int decl_kind(void) { return is_id("var") ? 0 : is_id("let") ? F_LET : F_CONST; }

static struct node *stmt(void)
{
    JS_SP_CHECK();                                       /* (4.6) ((((( сто тысяч раз */
    struct node *n;
    if (L.t == T_P) {
        if (L.p == P_LB) return block();
        if (L.p == P_SEMI) { next(); return mk(N_EMPTY); }
    }
    if (L.t == T_ID) {
        const char *w = L.s->d;
        if (is_decl_start()) { n = var_decl(decl_kind(), 1); semi(); return n; }
        if (!strcmp(w, "function") || (!strcmp(w, "async") && 0)) {
            n = primary();
            if (n->s) { n->flags |= F_DECL; return n; }
            struct node *e = mk(N_EXPR); e->a = postfix_chain(n); semi(); return e;
        }
        if (!strcmp(w, "async")) {
            struct lex sv = save(); next();
            if (is_id("function") && !L.nl) {
                restore(sv);
                n = primary();
                if (n->s) { n->flags |= F_DECL; return n; }
                struct node *e = mk(N_EXPR); e->a = n; semi(); return e;
            }
            restore(sv);
        }
        if (!strcmp(w, "class")) {
            n = class_def();
            if (n->s) { struct node *v = mk(N_VAR); v->flags = F_LET; struct node *d = mk(N_DEFAULT); struct node *id = mk(N_ID); id->s = n->s; d->a = id; d->b = n; v->a = d; return v; }
            struct node *e = mk(N_EXPR); e->a = n; semi(); return e;
        }
        if (!strcmp(w, "if")) {
            next(); expect(P_LP); n = mk(N_IF); n->a = expr(); expect(P_RP);
            n->b = stmt();
            if (is_id("else")) { next(); n->c = stmt(); }
            return n;
        }
        if (!strcmp(w, "while")) { next(); expect(P_LP); n = mk(N_WHILE); n->a = expr(); expect(P_RP); n->b = stmt(); return n; }
        if (!strcmp(w, "do")) {
            next(); n = mk(N_DO); n->a = stmt();
            if (!is_id("while")) syntax("expected while");
            next(); expect(P_LP); n->b = expr(); expect(P_RP);
            if (is_p(P_SEMI)) next();
            return n;
        }
        if (!strcmp(w, "for")) {
            next();
            if (is_id("await")) next();
            expect(P_LP);
            struct node *init = 0;
            if (!is_p(P_SEMI)) {
                no_in = 1;
                if (is_decl_start()) init = var_decl(decl_kind(), 0);
                else init = expr();
                no_in = 0;
            }
            if (is_id("of") || is_id("in")) {
                n = mk(is_id("of") ? N_FOROF : N_FORIN);
                next();
                n->a = init->type == N_VAR ? init : to_pattern(init);
                n->b = is_id("of") ? assign() : expr();
                if (n->type == N_FOROF) n->b = n->b;
                expect(P_RP);
                n->c = stmt();
                return n;
            }
            n = mk(N_FOR);
            n->a = init;
            expect(P_SEMI);
            if (!is_p(P_SEMI)) n->b = expr();
            expect(P_SEMI);
            if (!is_p(P_RP)) n->c = expr();
            expect(P_RP);
            n->d = stmt();
            return n;
        }
        if (!strcmp(w, "return")) {
            next(); n = mk(N_RET);
            if (!is_p(P_SEMI) && !is_p(P_RB) && L.t != T_EOF && !L.nl) n->a = expr();
            semi(); return n;
        }
        if (!strcmp(w, "break") || !strcmp(w, "continue")) {
            n = mk(w[0] == 'b' ? N_BRK : N_CONT);
            next();
            if (L.t == T_ID && !L.nl) { n->s = L.s; next(); }
            semi(); return n;
        }
        if (!strcmp(w, "throw")) { next(); n = mk(N_THROW); n->a = expr(); semi(); return n; }
        if (!strcmp(w, "try")) {
            next(); n = mk(N_TRY); n->a = block();
            if (is_id("catch")) {
                next();
                if (is_p(P_LP)) { next(); n->b = pattern(); expect(P_RP); }
                n->c = block();
            }
            if (is_id("finally")) { next(); n->d = block(); }
            if (!n->c && !n->d) syntax("try needs catch or finally");
            return n;
        }
        if (!strcmp(w, "switch")) {
            next(); expect(P_LP); n = mk(N_SWITCH); n->a = expr(); expect(P_RP); expect(P_LB);
            struct node **t = &n->b;
            while (!is_p(P_RB)) {
                struct node *c = mk(N_CASE);
                if (is_id("case")) { next(); c->a = expr(); }
                else if (is_id("default")) next();
                else syntax("expected case");
                expect(P_COLON);
                struct node **st = &c->b;
                while (!is_id("case") && !is_id("default") && !is_p(P_RB)) { struct node *s = stmt(); *st = s; st = &s->next; }
                *t = c; t = &c->next;
            }
            next();
            return n;
        }
        if (!strcmp(w, "debugger")) { next(); semi(); return mk(N_EMPTY); }
        if (!strcmp(w, "import")) {                      /* модули не поддерживаем: пропустить строку */
            struct lex sv = save(); next();
            if (!is_p(P_LP) && !is_p(P_DOT)) { while (L.t != T_EOF && !is_p(P_SEMI) && !L.nl) next(); if (is_p(P_SEMI)) next(); return mk(N_EMPTY); }
            restore(sv);
        }
        if (!strcmp(w, "export")) {
            next();
            if (is_id("default")) { next(); n = mk(N_EXPR); n->a = assign(); semi(); return n; }
            return stmt();
        }
        /* метка: имя: */
        struct lex sv = save();
        struct jstr *name = L.s;
        next();
        if (is_p(P_COLON) && !is_reserved(name)) { next(); n = mk(N_LABEL); n->s = name; n->a = stmt(); return n; }
        restore(sv);
    }
    n = mk(N_EXPR);
    n->a = expr();
    semi();
    return n;
}

struct node *js_parse(const char *src, int len, const char *name)
{
#ifdef JS_HOST
    { extern int printf(const char *, ...); if (len > 50000) printf("== parse %d bytes: %.100s\n", len, name ? name : "?"); }
#endif
    if (name && nfiles < NFILES - 1) {                    /* имя — в постоянную память (как дерево) */
        int l = strlen(name); if (l > 120) { name += l - 120; l = 120; }   /* длинный адрес: конец важнее */
        char *c = js_ast_alloc(l + 1); memcpy(c, name, l); c[l] = 0;
        fnames[nfiles++] = c; js_parse_fid = nfiles;
    } else js_parse_fid = 0;
    int slazy = lazy_on;
    lazy_on = (len > 65536 || getenv_lazyall()) && !getenv_nolazy();
    if (lazy_on) { char *c = js_ast_alloc(len + 1); memcpy(c, src, len); c[len] = 0; src = c; }   /* текст нужен и потом */
    memset(&L, 0, sizeof L);
    L.src = src; L.len = len; L.line = 1; L.t = T_P; L.p = P_SEMI;
    struct node *prog = mk(N_PROG);
    struct node *save_fn = cur_fn;
    cur_fn = prog;
    next();
    struct node **t = &prog->a;
    while (L.t != T_EOF) { struct node *s = stmt(); *t = s; t = &s->next; }
    cur_fn = save_fn;
    lazy_on = slazy;
    return prog;
}

/* для new Function(...) и обработчиков onclick="...": тело функции */
struct node *js_parse_fn(const char *params, int plen, const char *body, int blen)
{
#ifdef JS_HOST
    { extern int printf(const char *, ...); if (blen > 50000) printf("== parse_fn %d bytes\n", blen); }
#endif
    static char buf[16384];
    char *b = plen + blen + 40 < (int)sizeof buf ? buf : js_ast_alloc(plen + blen + 40);
    int k = 0;
    memcpy(b + k, "(function(", 10); k += 10;
    memcpy(b + k, params, plen); k += plen;
    memcpy(b + k, "){\n", 3); k += 3;
    memcpy(b + k, body, blen); k += blen;
    memcpy(b + k, "\n})", 3); k += 3;
    char *copy = js_ast_alloc(k + 1);
    memcpy(copy, b, k);
    struct node *p = js_parse(copy, k, "function");
    return p->a ? p->a->a : 0;                           /* N_EXPR -> N_FUNC */
}
