/* ============================================================
   webjs.inc — "живые" части страницы без настоящего JavaScript.

   1. Переключатели: меню-"гамбургер" (Bootstrap: data-toggle /
      data-bs-toggle="collapse", "dropdown"), кнопки с aria-controls,
      <details>/<summary>, флажки и подписи к ним (<label for>).
      Щелчок меняет состояние узла (F_SHOW, F_CHECKED, F_OPEN), страница
      раскладывается заново — меню раскрывается.
   2. Маленький JavaScript: для onclick="..." и ссылок javascript:...
      Понимаем только самое частое:
        document.getElementById('x') / document.querySelector('.y') / this
          .classList.add('c') / .remove('c') / .toggle('c')
          .style.display = 'none' | 'block' | ...
          .hidden = true | false
        alert('текст'), location.href = '...', window.location = '...',
        history.back()
      Остальное молча пропускаем. Программы <script> не выполняем.
   ============================================================ */

static int find_by_id(const char *s, int l)
{
    while (l && *s == ' ') { s++; l--; }
    int id = intern(s, l);
    if (!id) return 0;
    for (int n = 1; n < rn_n; n++) if (rnd[n].id == id && !(rnd[n].flags & F_TEXT)) return n;
    return 0;
}
static int find_by_class(const char *s, int l)
{
    int id = intern(s, l);
    if (!id) return 0;
    for (int n = 1; n < rn_n; n++) if (!(rnd[n].flags & F_TEXT)) for (int k = 0; k < 5; k++) if (rnd[n].cls[k] == id) return n;
    return 0;
}
/* "#id", ".class", "tag" (первое совпадение) */
static int find_sel(const char *s, int l)
{
    while (l && (*s == ' ' || *s == '"' || *s == '\'')) { s++; l--; }
    while (l && (s[l - 1] == ' ' || s[l - 1] == '"' || s[l - 1] == '\'')) l--;
    if (l <= 1) return 0;
    if (s[0] == '#') return find_by_id(s + 1, l - 1);
    if (s[0] == '.') return find_by_class(s + 1, l - 1);
    char nm[16];
    if (l > 15) return 0;
    for (int i = 0; i < l; i++) nm[i] = lower(s[i]);
    int t = tag_id(nm, l);
    for (int n = 1; n < rn_n; n++) if (rnd[n].tag == t) return n;
    return 0;
}

/* узел — переключатель? 1 — да */
static int is_toggler(int n)
{
    int t = rnd[n].tag;
    char a[64];
    if (t == T_SUMMARY) return rnd[rnd[n].parent].tag == T_DETAILS;
    if (t == T_INPUT) { node_attr(n, "type", a, sizeof(a)); return starts_ci(a, "checkbox") || starts_ci(a, "radio"); }
    if (t == T_LABEL) { node_attr(n, "for", a, sizeof(a)); if (a[0]) { int k = find_by_id(a, strlen(a)); return k && rnd[k].tag == T_INPUT; } return 0; }
    node_attr(n, "data-toggle", a, sizeof(a));
    if (!a[0]) node_attr(n, "data-bs-toggle", a, sizeof(a));
    if (a[0] && (starts_ci(a, "collapse") || starts_ci(a, "dropdown") || starts_ci(a, "offcanvas") || starts_ci(a, "tab"))) return 1;
    if (t == T_BUTTON || t == T_A) { node_attr(n, "aria-controls", a, sizeof(a)); if (a[0]) return 1; }
    node_attr(n, "onclick", a, sizeof(a));
    if (a[0]) return 2;                                       /* 2 — onclick: маленький JavaScript */
    return 0;
}

static void set_class(int n, int id, int mode)               /* mode: 1 добавить, 0 убрать, 2 переключить */
{
    if (!id) return;
    struct node *nd = &rnd[n];
    int at = -1;
    for (int k = 0; k < 5; k++) if (nd->cls[k] == id) at = k;
    if (mode == 2) mode = at < 0;
    if (mode && at < 0) { for (int k = 0; k < 5; k++) if (!nd->cls[k]) { nd->cls[k] = id; break; } }
    if (!mode && at >= 0) nd->cls[at] = 0;
    for (int k = 0; k < 12; k++) if (show_ids[k] == id) { if (mode) nd->flags |= F_SHOW; else nd->flags &= ~F_SHOW; }
}

/* ---------- маленький JavaScript ---------- */
static int js_nav;                                            /* 1 — после скрипта перейти на js_url, 2 — назад */
static char js_url[200];

static const char *js_skip(const char *p, const char *e) { while (p < e && (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r')) p++; return p; }
/* строка в кавычках: в out; указатель за ней */
static const char *js_str(const char *p, const char *e, char *out, int max)
{
    p = js_skip(p, e);
    out[0] = 0;
    if (p >= e || (*p != '\'' && *p != '"' && *p != '`')) return 0;
    char q = *p++;
    int n = 0;
    while (p < e && *p != q) { if (*p == '\\' && p + 1 < e) p++; if (n < max - 1) out[n++] = *p; p++; }
    out[n] = 0;
    return p < e ? p + 1 : p;
}
/* (с 3.0) функции из <script>: имя -> тело */
static struct { char name[24]; u32 off, len; } jfn[32];
static int njfn, js_depth;
static int strstr_n(const char *s, int n, const char *w) { int l = strlen(w); for (int i = 0; i + l <= n; i++) if (!memcmp(s + i, w, l)) return 1; return 0; }
/* найти парную скобку: p — на открывающей; вернуть за закрывающей */
static const char *js_match(const char *p, const char *e)
{
    char o = *p, c = o == '{' ? '}' : o == '(' ? ')' : ']', q = 0;
    int d = 0;
    for (; p < e; p++) {
        if (q) { if (*p == '\\') p++; else if (*p == q) q = 0; continue; }
        if (*p == '\'' || *p == '"' || *p == '`') q = *p;
        else if (*p == o) d++;
        else if (*p == c && --d == 0) return p + 1;
    }
    return e;
}
/* текст узла (первый кусок текста внутри): пишем на место старого, лишнее — пробелами */
static void js_set_text(int el, const char *t)
{
    int n = el;
    for (int guard = 0; n && !(rnd[n].flags & F_TEXT) && guard < 8; guard++) n = rnd[n].first;
    if (!n || !(rnd[n].flags & F_TEXT)) return;
    char *dst = (char *)rsrc + rnd[n].off;
    u32 l = strlen(t), cap = rnd[n].len;
    for (u32 i = 0; i < cap; i++) dst[i] = i < l ? (t[i] == '<' ? ' ' : t[i]) : ' ';
}
static void js_run(const char *p, const char *e, int self);
static int js_call(const char *x, const char *se, int self)   /* имя() — своя функция? */
{
    int l = 0;
    while (x + l < se && (x[l] == '_' || x[l] == '$' || (x[l] >= 'a' && x[l] <= 'z') || (x[l] >= 'A' && x[l] <= 'Z') || (x[l] >= '0' && x[l] <= '9'))) l++;
    if (!l || l > 23 || x + l >= se || x[l] != '(') return 0;
    for (int i = 0; i < njfn; i++)
        if ((int)strlen(jfn[i].name) == l && !memcmp(jfn[i].name, x, l)) {
            if (js_depth < 4) { js_depth++; js_run(rsrc + jfn[i].off, rsrc + jfn[i].off + jfn[i].len, self); js_depth--; }
            return 1;
        }
    return 0;
}
/* после загрузки страницы: запомнить функции, выполнить простые команды и onload */
static void js_load(void)
{
    njfn = 0;
    for (int k = 0; k < njsrc; k++) {
        const char *p = rsrc + jsrc[k].off, *e = p + jsrc[k].len;
        while (p < e) {
            p = js_skip(p, e);
            if (p >= e) break;
            if (p + 1 < e && p[0] == '/' && p[1] == '/') { while (p < e && *p != '\n') p++; continue; }
            if (p + 1 < e && p[0] == '/' && p[1] == '*') { p += 2; while (p + 1 < e && !(p[0] == '*' && p[1] == '/')) p++; p += 2; continue; }
            if (starts_ci(p, "function ")) {
                const char *n = js_skip(p + 9, e), *ne = n;
                while (ne < e && *ne != '(' && *ne != ' ') ne++;
                const char *b = ne;
                while (b < e && *b != '{') b++;
                if (b >= e) break;
                const char *be = js_match(b, e);
                if (njfn < 32 && ne - n > 0 && ne - n < 24) {
                    memcpy(jfn[njfn].name, n, ne - n); jfn[njfn].name[ne - n] = 0;
                    jfn[njfn].off = (b + 1) - rsrc; jfn[njfn].len = (be - 1) - (b + 1);
                    njfn++;
                }
                p = be;
                continue;
            }
            /* команда до ";" (или конца строки) на верхнем уровне */
            const char *st = p, *blk = 0;
            char q = 0; int d = 0;
            while (p < e && (q || d || (*p != ';' && *p != '\n'))) {
                if (q) { if (*p == '\\') p++; else if (*p == q) q = 0; }
                else if (*p == '\'' || *p == '"' || *p == '`') q = *p;
                else if (*p == '(' || *p == '{' || *p == '[') { if (*p == '{' && !blk) blk = p; d++; }
                else if (*p == ')' || *p == '}' || *p == ']') d--;
                p++;
            }
            const char *se = p;
            if (p < e) p++;
            int onload = starts_ci(st, "window.onload") || starts_ci(st, "onload") ||
                         ((starts_ci(st, "document.addeventlistener(") || starts_ci(st, "window.addeventlistener(")) &&
                          (strstr_n(st, se - st, "DOMContentLoaded") || strstr_n(st, se - st, "'load'") || strstr_n(st, se - st, "\"load\"")));
            if (blk && onload) { const char *be = js_match(blk, se); js_run(blk + 1, be - 1, 0); }
            else if (!blk) js_run(st, se, 0);
        }
    }
    js_nav = 0;                                               /* переходы при загрузке — не делаем */
}

/* выполнить кусок JavaScript (this — узел self) */
static void js2_after(int r, int go_now);
static void js_run(const char *p, const char *e, int self)
{
    char a[200], b[200];
    { int r = js2(2, 0, js_url, p); if (r) { js2_after(r, 0); return; } }   /* (3.6) onclick="rjs(N)" — настоящий JavaScript */
    while (p < e) {
        p = js_skip(p, e);
        if (p >= e) break;
        const char *st = p;
        int depth = 0;
        char q = 0;
        while (p < e && (q || depth || *p != ';')) {          /* до ";" на верхнем уровне */
            if (q) { if (*p == '\\') p++; else if (*p == q) q = 0; }
            else if (*p == '\'' || *p == '"') q = *p;
            else if (*p == '(') depth++;
            else if (*p == ')') depth--;
            p++;
        }
        const char *se = p;
        if (p < e) p++;
        /* кто: элемент */
        int el = -1;
        const char *x = js_skip(st, se);
        if (starts_ci(x, "document.getelementbyid(")) { x = js_str(x + 24, se, a, sizeof(a)); if (x) { el = find_by_id(a, strlen(a)); x = js_skip(x, se); if (x < se && *x == ')') x++; } }
        else if (starts_ci(x, "document.queryselector(")) { x = js_str(x + 23, se, a, sizeof(a)); if (x) { el = find_sel(a, strlen(a)); x = js_skip(x, se); if (x < se && *x == ')') x++; } }
        else if (starts_ci(x, "document.body")) { el = rbody; x += 13; }
        else if (starts_ci(x, "this.parentnode") || starts_ci(x, "this.parentelement")) { el = self > 0 ? rnd[self].parent : -1; x += starts_ci(x, "this.parentnode") ? 15 : 18; }
        else if (starts_ci(x, "this")) { el = self; x += 4; }
        if (!x) continue;                                 /* (4.7) getElementById(имя) без кавычек: дальше читался адрес 0 */
        if (el >= 0 && x) {
            if (!el) continue;
            x = js_skip(x, se);
            if (starts_ci(x, ".classlist.")) {
                x += 11;
                int mode = starts_ci(x, "add") ? 1 : starts_ci(x, "remove") ? 0 : starts_ci(x, "toggle") ? 2 : -1;
                while (x < se && *x != '(') x++;
                if (mode >= 0 && x < se && js_str(x + 1, se, b, sizeof(b))) set_class(el, intern(b, strlen(b)), mode);
            } else if (starts_ci(x, ".style.display")) {
                x += 14;
                while (x < se && *x != '=') x++;
                if (x < se && js_str(x + 1, se, b, sizeof(b))) rnd[el].xdisp = starts_ci(b, "none") ? 1 : starts_ci(b, "inline") ? 3 : 2;
            } else if (starts_ci(x, ".hidden")) {
                x += 7;
                while (x < se && *x != '=') x++;
                if (x < se) { x = js_skip(x + 1, se); rnd[el].xdisp = starts_ci(x, "true") ? 1 : 2; }
            } else if (starts_ci(x, ".textcontent") || starts_ci(x, ".innertext") || starts_ci(x, ".innerhtml")) {
                while (x < se && *x != '=') x++;
                if (x < se && js_str(x + 1, se, b, sizeof(b))) js_set_text(el, b);
            } else if (starts_ci(x, ".click()")) {
                if (rnd[el].tag == T_INPUT) rnd[el].flags ^= F_CHECKED;
            }
            continue;
        }
        if (starts_ci(x, "document.title")) {
            const char *y = x; while (y < se && *y != '=') y++;
            if (y < se && js_str(y + 1, se, b, sizeof(b))) utf8_to_codes(b, rtitle, 40);
            continue;
        }
        if (js_call(x, se, self)) continue;
        if (starts_ci(x, "alert(")) { if (js_str(x + 6, se, b, sizeof(b))) { char c[200]; utf8_to_codes(b, c, sizeof(c)); notify(c); } continue; }
        if (starts_ci(x, "history.back(") || starts_ci(x, "window.history.back(")) { js_nav = 2; continue; }
        if (starts_ci(x, "location.href") || starts_ci(x, "window.location") || starts_ci(x, "location.assign(") || starts_ci(x, "location =") || starts_ci(x, "document.location")) {
            const char *y = x;
            while (y < se && *y != '=' && *y != '(') y++;
            if (y < se && js_str(y + 1, se, b, sizeof(b)) && b[0]) { ksprintf(js_url, "%s", b); js_nav = 1; }
            continue;
        }
    }
}

/* щелчок по переключателю n */
static void rich_toggle(int n)
{
    int t = rnd[n].tag;
    char a[200];
    if (t == T_SUMMARY) { rnd[rnd[n].parent].flags ^= F_OPEN; return; }
    if (t == T_INPUT) { rnd[n].flags ^= F_CHECKED; return; }
    if (t == T_LABEL) { node_attr(n, "for", a, sizeof(a)); int k = find_by_id(a, strlen(a)); if (k) rnd[k].flags ^= F_CHECKED; return; }
    char on[300];
    node_attr(n, "onclick", on, sizeof(on));
    if (!on[0] && t == T_A) { node_attr(n, "href", on, sizeof(on)); if (!starts_ci(on, "javascript:")) on[0] = 0; else memmove(on, on + 11, strlen(on + 11) + 1); }
    if (on[0]) { js_run(on, on + strlen(on), n); return; }
    char kind[32];
    node_attr(n, "data-toggle", kind, sizeof(kind));
    if (!kind[0]) node_attr(n, "data-bs-toggle", kind, sizeof(kind));
    if (starts_ci(kind, "dropdown")) {                        /* выпадающее меню: родитель — "open", соседнее меню — "show" */
        int p = rnd[n].parent;
        rnd[p].flags ^= F_SHOW;
        int s = next_elem(n);
        if (s) rnd[s].flags = (rnd[s].flags & ~F_SHOW) | (rnd[p].flags & F_SHOW);
        return;
    }
    node_attr(n, "data-bs-target", a, sizeof(a));
    if (!a[0]) node_attr(n, "data-target", a, sizeof(a));
    if (!a[0]) { char c[100]; node_attr(n, "aria-controls", c, sizeof(c)); if (c[0]) ksprintf(a, "#%s", c); }
    if (!a[0]) node_attr(n, "href", a, sizeof(a));
    int k = a[0] == '#' || a[0] == '.' ? find_sel(a, strlen(a)) : 0;
    if (k) rnd[k].flags ^= F_SHOW;
    rnd[n].flags ^= F_SHOW;                                   /* и сам переключатель: "активный" вид */
}
