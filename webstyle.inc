/* ============================================================
   webstyle.inc — селекторы CSS, таблицы стилей, стиль узла.

   Правило CSS = селектор + объявления. Селектор разобран на части
   ("div.menu > a:first-child" -> три части со связками). Для узла
   перебираем правила от слабых к сильным и применяем их объявления.
   ============================================================ */

/* ---------- селекторы ---------- */
struct comp { u8 comb, tag, ncls, pseudo; u16 id; u16 cls[3]; u16 an, av; u8 aop, pe; };   /* (4.4) pe: 1 ::before, 2 ::after */
struct rule { u16 comp0; u8 ncomp, flags; u16 spec, d0, nd, minw, maxw; u8 rtag; u16 rid, rcls; };
#define RC_SMALL 1500
#define RR_SMALL 1000
#define RD_SMALL 3000
static struct comp rcomps_small[RC_SMALL];
static struct rule rrules_small[RR_SMALL];
static struct decl rdecls_small[RD_SMALL];
static u16 rsort_small[RR_SMALL];
static struct comp *rcomps = rcomps_small;
static struct rule *rrules = rrules_small;
static struct decl *rdecls = rdecls_small;
static u16 *rsort = rsort_small;
static int rc_max = RC_SMALL, rr_max = RR_SMALL, rd_max = RD_SMALL;
static int rc_n, rr_n, rd_n, rich_author, rich_pe;     /* rich_pe — на странице есть ::before / ::after */

static void face_rule(const char *s, int len);   /* webfont.inc */
static int ident_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || (u8)c >= 128; }

/* один селектор (без запятых) -> части в rcomps. Возвращает число частей, 0 — не умеем */
static int sel_compile(const char *s, int len, int *spec_out)
{
    int start = rc_n, n = 0, comb = 0, ids = 0, cls = 0, tags = 0, i = 0;
    while (i < len) {
        int sawsp = 0;
        while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) { i++; sawsp = 1; }
        if (i >= len) break;
        if (s[i] == '>' || s[i] == '+' || s[i] == '~') {
            comb = s[i++];
            while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n')) i++;
        } else if (n > 0 && sawsp) comb = ' ';
        if (rc_n >= rc_max || n >= 6 || i >= len) goto bad;
        struct comp *c = &rcomps[rc_n];
        memset(c, 0, sizeof(*c));
        c->comb = n ? comb : 0;
        while (i < len && s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '>' && s[i] != '+' && s[i] != '~') {
            char ch = s[i];
            if (ch == '*') i++;
            else if (ident_char(ch) && ch != '-' ) {
                int a = i;
                while (i < len && ident_char(s[i])) i++;
                char nm[CTAG_LEN];
                if (i - a >= CTAG_LEN) goto bad;
                for (int k = 0; k < i - a; k++) nm[k] = lower(s[a + k]);
                int t = tag_lookup(nm, i - a, 0);           /* (4.4) свой тег — только если он есть на странице */
                if (t == T_UNK) goto bad;
                c->tag = t; tags++;
            } else if (ch == '.' || ch == '#') {
                int a = ++i;
                while (i < len && ident_char(s[i])) i++;
                if (i == a || (i < len && s[i] == '\\')) goto bad;
                int id = rich_css_filter ? intern_find(s + a, i - a) : intern(s + a, i - a);   /* (4.4) класса/id нет на странице — правило никогда не подойдёт */
                if (!id) goto bad;
                if (ch == '.') { if (c->ncls >= 3) goto bad; c->cls[c->ncls++] = id; cls++; }
                else { c->id = id; ids++; }
            } else if (ch == '[') {
                int a = ++i;
                while (i < len && s[i] != ']' && s[i] != '=' && s[i] != '~' && s[i] != '|' && s[i] != '^' && s[i] != '$' && s[i] != '*') i++;
                int ne = i;
                while (ne > a && s[ne - 1] == ' ') ne--;
                if (c->aop || ne == a) goto bad;
                c->an = intern_lc(s + a, ne - a);
                if (!c->an) goto bad;
                c->aop = 1;
                if (i < len && s[i] != ']') {
                    char op = s[i];
                    if (op != '=') i++;
                    if (i >= len || s[i] != '=') goto bad;
                    i++;
                    c->aop = op == '=' ? 2 : op == '~' ? 3 : op == '^' ? 4 : op == '$' ? 5 : op == '*' ? 6 : 7;
                    while (i < len && s[i] == ' ') i++;
                    char q = (s[i] == '"' || s[i] == '\'') ? s[i++] : 0;
                    int va = i;
                    while (i < len && (q ? s[i] != q : (s[i] != ']' && s[i] != ' '))) i++;
                    c->av = intern_lc(s + va, i - va);
                    if (!c->av && i > va) {                 /* (4.5) значения нет в таблице: раньше оно становилось пустым и подходило всем («^» по всей Википедии) */
                        int f = rich_css_filter;
                        if (in_n < IN_MAX * 3 / 4 && ipool_n < IPOOL * 3 / 4) { rich_css_filter = 0; c->av = intern_lc(s + va, i - va); rich_css_filter = f; }
                        if (!c->av) goto bad;
                    }
                    if (q && i < len) i++;
                    while (i < len && s[i] == ' ') i++;
                }
                if (i >= len || s[i] != ']') goto bad;
                i++;
                cls++;
            } else if (ch == ':') {
                int dbl = i + 1 < len && s[i + 1] == ':';
                if (dbl) i++;
                int a = ++i;
                while (i < len && (ident_char(s[i]))) i++;
                int pl = i - a;
                if ((pl == 6 && starts_ci(s + a, "before")) || (pl == 5 && starts_ci(s + a, "after"))) {   /* (4.4) ::before / ::after */
                    c->pe = pl == 6 ? 1 : 2; tags++;
                    if (i < len) goto bad;                  /* псевдоэлемент — только в конце */
                    continue;
                }
                if (dbl) goto bad;
                if (i < len && s[i] == '(') {               /* (4.4) :not(...), :nth-child(...), :nth-of-type(...) */
                    int ab = ++i, dep = 1;
                    while (i < len && dep) { if (s[i] == '(') dep++; else if (s[i] == ')') dep--; i++; }
                    if (dep) goto bad;
                    const char *arg = s + ab; int al = i - 1 - ab;
                    while (al > 0 && arg[0] == ' ') { arg++; al--; }
                    while (al > 0 && arg[al - 1] == ' ') al--;
                    if (pl == 3 && starts_ci(s + a, "not")) {
                        if (al == 11 && starts_ci(arg, ":last-child")) c->pseudo = 7;
                        else if (al == 12 && starts_ci(arg, ":first-child")) c->pseudo = 6;
                        else if (al > 1 && arg[0] == '.' && !c->aop) {
                            int k = 1; while (k < al && ident_char(arg[k])) k++;
                            if (k != al) goto bad;
                            c->aop = 10; c->av = intern(arg + 1, al - 1);
                        } else if (al > 3 && arg[0] == '[' && arg[al - 1] == ']' && !c->aop) {
                            int k = 1; while (k < al - 1 && ident_char(arg[k])) k++;
                            if (k != al - 1) goto bad;
                            c->aop = 11; c->an = intern_lc(arg + 1, al - 2);
                        }
                        /* прочее внутри :not() — считаем, что подходит */
                    } else if ((pl == 9 && starts_ci(s + a, "nth-child")) || (pl == 11 && starts_ci(s + a, "nth-of-type")) ||
                               (pl == 14 && starts_ci(s + a, "nth-last-child"))) {
                        if (c->aop) goto bad;
                        int A = 0, B = 0, k = 0, neg = 0;
                        if (al == 3 && starts_ci(arg, "odd")) { A = 2; B = 1; }
                        else if (al == 4 && starts_ci(arg, "even")) { A = 2; B = 0; }
                        else {
                            if (k < al && (arg[k] == '-' || arg[k] == '+')) { neg = arg[k] == '-'; k++; }
                            int v = 0, dig = 0; while (k < al && arg[k] >= '0' && arg[k] <= '9') { v = v * 10 + arg[k++] - '0'; dig = 1; }
                            if (k < al && (arg[k] == 'n' || arg[k] == 'N')) {
                                A = dig ? v : 1; if (neg) A = -A; k++;
                                while (k < al && arg[k] == ' ') k++;
                                int sg = 1; if (k < al && (arg[k] == '+' || arg[k] == '-')) { sg = arg[k] == '-' ? -1 : 1; k++; }
                                while (k < al && arg[k] == ' ') k++;
                                v = 0; while (k < al && arg[k] >= '0' && arg[k] <= '9') v = v * 10 + arg[k++] - '0';
                                B = sg * v;
                            } else B = neg ? -v : v;
                            if (k != al) goto bad;
                        }
                        c->aop = pl == 9 ? 12 : pl == 11 ? 13 : 14; c->an = A + 1000; c->av = B + 1000;
                    } else goto bad;
                    cls++;
                    continue;
                }
                if (pl == 11 && starts_ci(s + a, "first-child")) c->pseudo = 1;
                else if (pl == 10 && starts_ci(s + a, "last-child")) c->pseudo = 2;
                else if (pl == 4 && starts_ci(s + a, "root")) c->pseudo = 3;
                else if (pl == 10 && starts_ci(s + a, "only-child")) c->pseudo = 4;
                else if (pl == 7 && starts_ci(s + a, "checked")) c->pseudo = 5;
                else if (pl == 13 && starts_ci(s + a, "first-of-type")) c->pseudo = 8;
                else if (pl == 12 && starts_ci(s + a, "last-of-type")) c->pseudo = 9;
                else if (pl == 5 && starts_ci(s + a, "empty")) c->pseudo = 10;
                else if ((pl == 4 && starts_ci(s + a, "link")) || (pl == 8 && starts_ci(s + a, "any-link"))) {
                    if (c->aop) goto bad;
                    c->an = intern("href", 4); c->aop = 1;
                } else goto bad;
                cls++;
            } else goto bad;
        }
        rc_n++; n++;
    }
    if (!n) goto bad;
    *spec_out = (ids > 7 ? 7 : ids) << 12 | (cls > 15 ? 15 : cls) << 8 | (tags > 255 ? 255 : tags);
    return n;
bad:
    rc_n = start;
    return 0;
}

/* (4.4) один селектор: :is(a, b) / :where() / :matches() — раскрываем в несколько ("x :is(a,b) y" -> "x a y", "x b y") */
static int is_budget;
static void rule_add_sel(const char *sel, int sl, int d0, int nd, int minw, int maxw, int author, int depth)
{
    for (int i = 0; i + 4 < sl && depth < 4; i++) {
        if (sel[i] != ':') continue;
        int k = i + 1;
        if (sel[k] == '-') { while (k < sl && sel[k] != '(' && k - i < 16) k++; if (!(starts_ci(sel + i + 1, "-webkit-any(") || starts_ci(sel + i + 1, "-moz-any("))) continue; }
        else if (starts_ci(sel + k, "is(")) k += 2;
        else if (starts_ci(sel + k, "where(")) k += 5;
        else if (starts_ci(sel + k, "matches(")) k += 7;
        else continue;
        if (sel[k] != '(') continue;
        int q = k + 1, dep = 1;
        while (q < sl && dep) { if (sel[q] == '(') dep++; else if (sel[q] == ')') dep--; if (dep) q++; }
        if (dep) return;
        for (int a = k + 1, j = k + 1, d = 0; j <= q; j++) {
            char c = j < q ? sel[j] : ',';
            if (c == '(' || c == '[') d++; else if (c == ')' || c == ']') d--;
            if (c != ',' || d > 0) continue;
            int b = j;
            while (a < b && sel[a] == ' ') a++;
            while (b > a && sel[b - 1] == ' ') b--;
            char buf[400];
            int n1 = i, n2 = b - a, n3 = sl - q - 1;
            if (b > a && n1 + n2 + n3 < (int)sizeof(buf) && is_budget-- > 0) {
                memcpy(buf, sel, n1); memcpy(buf + n1, sel + a, n2); memcpy(buf + n1 + n2, sel + q + 1, n3);
                rule_add_sel(buf, n1 + n2 + n3, d0, nd, minw, maxw, author, depth + 1);
            }
            a = j + 1;
        }
        return;
    }
    if (rr_n >= rr_max) return;
    int c0 = rc_n, spec = 0;
    int nc = sel_compile(sel, sl, &spec);
    if (nc) {
        struct rule *r = &rrules[rr_n++];
        r->comp0 = c0; r->ncomp = nc; r->flags = author | rcomps[c0 + nc - 1].pe << 1;
        if (rcomps[c0 + nc - 1].pe) rich_pe = 1;
        r->spec = (author ? 0x8000 : 0) | spec;
        r->d0 = d0; r->nd = nd; r->minw = minw; r->maxw = maxw;
        struct comp *last = &rcomps[c0 + nc - 1];
        r->rtag = last->tag; r->rid = last->id; r->rcls = last->ncls ? last->cls[0] : 0;
        if (author) rich_author++;
    }
}

static void rule_add_list(const char *sel, int sl, int d0, int nd, int minw, int maxw, int author)
{
    int a = 0, depth = 0;
    for (int i = 0; i <= sl; i++) {
        char c = i < sl ? sel[i] : ',';
        if (c == '[' || c == '(') depth++;
        else if (c == ']' || c == ')') depth--;
        if (c == ',' && depth <= 0) {
            int b = i;
            while (a < b && (sel[a] == ' ' || sel[a] == '\n' || sel[a] == '\t' || sel[a] == '\r')) a++;
            while (b > a && (sel[b - 1] == ' ' || sel[b - 1] == '\n' || sel[b - 1] == '\t' || sel[b - 1] == '\r')) b--;
            if (b > a && rr_n < rr_max) { is_budget = 32; rule_add_sel(sel + a, b - a, d0, nd, minw, maxw, author, 0); }
            a = i + 1;
        }
    }
}

/* ---------- проверка: подходит ли узел под селектор ---------- */
static int has_cls(const struct node *nd, int id)
{
    for (int k = 0; k < 5; k++) if (nd->cls[k] == id) return 1;
    if (nd->flags & F_SHOW) for (int k = 0; k < 12; k++) if (show_ids[k] == id) return 1;   /* открыто щелчком */
    return 0;
}

static int node_has_attr(int n, const char *name, int nl)
{
    const char *t = rsrc + rnd[n].off;
    int len = rnd[n].len;
    for (int i = 1; i + nl <= len; i++) {
        if (t[i - 1] > ' ') continue;
        int ok = 1;
        for (int k = 0; k < nl; k++) if (lower(t[i + k]) != name[k]) { ok = 0; break; }
        if (!ok) continue;
        char e = i + nl < len ? t[i + nl] : ' ';
        if (e == '=' || e <= ' ' || e == '/') return 1;
    }
    return 0;
}

static int prev_elem(int n)
{
    int p = rnd[n].parent, prev = 0;
    for (int k = rnd[p].first; k && k != n; k = rnd[k].next) if (!(rnd[k].flags & F_TEXT)) prev = k;
    return prev;
}
static int next_elem(int n)
{
    for (int k = rnd[n].next; k; k = rnd[k].next) if (!(rnd[k].flags & F_TEXT)) return k;
    return 0;
}

static int match_comp(int n, const struct comp *c)
{
    const struct node *nd = &rnd[n];
    if (nd->flags & F_TEXT) return 0;
    if (c->tag && nd->tag != c->tag) return 0;
    if (c->id && nd->id != c->id) return 0;
    for (int k = 0; k < c->ncls; k++) if (!has_cls(nd, c->cls[k])) return 0;
    if (c->pseudo) {
        if (c->pseudo == 1 && prev_elem(n)) return 0;
        if (c->pseudo == 2 && next_elem(n)) return 0;
        if (c->pseudo == 3 && !(n == 0 || (nd->tag == T_HTML && nd->parent == 0))) return 0;
        if (c->pseudo == 4 && (prev_elem(n) || next_elem(n))) return 0;
        if (c->pseudo == 5 && !(nd->flags & F_CHECKED)) return 0;
        if (c->pseudo == 6 && !prev_elem(n)) return 0;
        if (c->pseudo == 7 && !next_elem(n)) return 0;
        if (c->pseudo == 8 || c->pseudo == 9) {
            if (c->pseudo == 8) { for (int k = prev_elem(n); k; k = prev_elem(k)) if (rnd[k].tag == nd->tag) return 0; }
            else { for (int k = next_elem(n); k; k = next_elem(k)) if (rnd[k].tag == nd->tag) return 0; }
        }
        if (c->pseudo == 10) { for (int k = nd->first; k; k = rnd[k].next) if (!(rnd[k].flags & F_TEXT) || rnd[k].len) return 0; }
    }
    if (c->aop >= 10) {                                         /* (4.4) :not(.x), :not([a]), :nth-*() */
        if (c->aop == 10) return !has_cls(nd, c->av);
        if (c->aop == 11) { int nl = itab[c->an].len; char name[64]; if (nl > 63) return 1; memcpy(name, ipool + itab[c->an].off, nl); name[nl] = 0; return !node_has_attr(n, name, nl); }
        int A = (int)c->an - 1000, B = (int)c->av - 1000, idx = 1;
        if (c->aop == 14) { for (int k = next_elem(n); k; k = next_elem(k)) idx++; }
        else for (int k = prev_elem(n); k; k = prev_elem(k)) if (c->aop == 12 || rnd[k].tag == nd->tag) idx++;
        if (A == 0) return idx == B;
        return (idx - B) % A == 0 && (idx - B) / A >= 0;
    }
    if (c->aop) {
        char name[64], val[160];
        int nl = itab[c->an].len;
        memcpy(name, ipool + itab[c->an].off, nl); name[nl] = 0;
        if (c->aop == 1) return node_has_attr(n, name, nl);
        if (!c->av && (c->aop != 2 || !node_has_attr(n, name, nl))) return 0;   /* [a=""] — только у кого атрибут есть; ~= ^= $= *= с пустым — никому */
        node_attr(n, name, val, sizeof(val));
        const char *want = ipool + itab[c->av].off;
        int wl = itab[c->av].len, vl = strlen(val);
        for (int k = 0; k < vl; k++) val[k] = lower(val[k]);
        if (c->aop == 2) return vl == wl && !memcmp(val, want, wl);
        if (c->aop == 4) return vl >= wl && !memcmp(val, want, wl);
        if (c->aop == 5) return vl >= wl && !memcmp(val + vl - wl, want, wl);
        if (c->aop == 6) { for (int k = 0; k + wl <= vl; k++) if (!memcmp(val + k, want, wl)) return 1; return 0; }
        if (c->aop == 7) return vl >= wl && !memcmp(val, want, wl) && (vl == wl || val[wl] == '-');
        for (int k = 0; k + wl <= vl; k++)                       /* ~= : слово в списке */
            if (!memcmp(val + k, want, wl) && (k == 0 || val[k - 1] == ' ') && (k + wl == vl || val[k + wl] == ' ')) return 1;
        return 0;
    }
    return 1;
}

static int match_sel(int n, const struct comp *cs, int k)
{
    if (!match_comp(n, &cs[k])) return 0;
    if (k == 0) return 1;
    int comb = cs[k].comb;
    if (comb == '>') { int p = rnd[n].parent; return n != 0 && match_sel(p, cs, k - 1); }
    if (comb == ' ') {
        for (int p = n ? rnd[n].parent : 0; ; p = rnd[p].parent) {
            if (n == 0) return 0;
            if (match_sel(p, cs, k - 1)) return 1;
            if (p == 0) return 0;
        }
    }
    if (comb == '+') { int p = prev_elem(n); return p && match_sel(p, cs, k - 1); }
    if (comb == '~') {
        int par = rnd[n].parent;
        for (int p = rnd[par].first; p && p != n; p = rnd[p].next) if (!(rnd[p].flags & F_TEXT) && match_sel(p, cs, k - 1)) return 1;
        return 0;
    }
    return 0;
}

/* корень страницы: <html> (или сам узел 0, если тегов нет) */
static int root_node(void)
{
    for (int k = rnd[0].first; k; k = rnd[k].next) if (rnd[k].tag == T_HTML) return k;
    return 0;
}

/* ---------- разбор таблицы стилей ---------- */
static int css_block_end(const char *s, int j, int len)
{
    int depth = 0;
    char q = 0;
    for (; j < len; j++) {
        char c = s[j];
        if (q) { if (c == '\\') j++; else if (c == q) q = 0; continue; }
        if (c == '"' || c == '\'') q = c;
        else if (c == '/' && j + 1 < len && s[j + 1] == '*') { j += 2; while (j + 1 < len && !(s[j] == '*' && s[j + 1] == '/')) j++; j++; }
        else if (c == '{') depth++;
        else if (c == '}') { depth--; if (depth <= 0) return j + 1; }
    }
    return len;
}

static int media_px(const char *p)
{
    int x = 0;
    while (*p == ' ') p++;
    if (!num100b(&p, p + 12, &x)) return -1;
    int v = x / 100;
    if (starts_ci(p, "em") || starts_ci(p, "rem")) v = x * 16 / 100;
    return v;
}

/* "@media screen and (min-width: 600px)" -> диапазон ширин страницы */
static void media_eval(const char *s, int len, int *minw, int *maxw)
{
    char q[260];
    if (len > 255) len = 255;
    for (int i = 0; i < len; i++) q[i] = lower(s[i]);
    q[len] = 0;
    int ulo = 65535, uhi = 0;
    for (char *a = q; ; ) {
        char *b = a;
        while (*b && *b != ',') b++;
        char save = *b;
        *b = 0;
        int ok = 1, lo = 0, hi = 65535;
        int isprint = strstr_c(a, "print") != 0 && !strstr_c(a, "screen") && !strstr_c(a, "all");
        if (isprint || strstr_c(a, "dark") || strstr_c(a, "reduce") || strstr_c(a, "forced-colors") || strstr_c(a, "prefers-contrast: more")) ok = 0;
        const char *m;
        if ((m = strstr_c(a, "min-width:"))) { int v = media_px(m + 10); if (v >= 0) lo = v; }
        if ((m = strstr_c(a, "max-width:"))) { int v = media_px(m + 10); if (v >= 0) hi = v; }
        if ((m = strstr_c(a, "(width >="))) { int v = media_px(m + 9); if (v >= 0) lo = v; }
        if ((m = strstr_c(a, "(width <="))) { int v = media_px(m + 9); if (v >= 0) hi = v; }
        if (strstr_c(a, "min-height") || strstr_c(a, "max-height")) {}
        if (ok) { if (lo < ulo) ulo = lo; if (hi > uhi) uhi = hi; }
        *b = save;
        if (!save) break;
        a = b + 1;
    }
    if (ulo > uhi) { *minw = 65535; *maxw = 0; return; }
    if (ulo > *minw) *minw = ulo;
    if (uhi < *maxw) *maxw = uhi;
}

static void css_parse(const char *s, int len, int minw, int maxw, int author, int depth)
{
    int i = 0;
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++;
        if (i + 1 < len && s[i] == '/' && s[i + 1] == '*') { i += 2; while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++; i += 2; continue; }
        if (i + 3 < len && s[i] == '<' && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') { i += 4; continue; }
        if (i + 2 < len && s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>') { i += 3; continue; }
        if (i >= len) break;
        if (s[i] == '}') { i++; continue; }
        if (s[i] == '@') {
            int a = i + 1;
            while (a < len && (ident_char(s[a]))) a++;
            int nl = a - (i + 1);
            int j = a;
            char q = 0;
            while (j < len && (q || (s[j] != ';' && s[j] != '{'))) { if (q) { if (s[j] == q) q = 0; } else if (s[j] == '"' || s[j] == '\'') q = s[j]; j++; }
            if (j >= len) break;
            if (s[j] == ';') { i = j + 1; continue; }
            int be = css_block_end(s, j, len);
            int inner_len = be - 1 - (j + 1);
            if (inner_len < 0) inner_len = 0;
            if (nl == 9 && starts_ci(s + i + 1, "font-face")) face_rule(s + j + 1, inner_len);
            else if (depth < 3 && nl == 5 && starts_ci(s + i + 1, "media")) {
                int mn = minw, mx = maxw;
                media_eval(s + a, j - a, &mn, &mx);
                if (mn <= mx) css_parse(s + j + 1, inner_len, mn, mx, author, depth + 1);      /* условие никогда не выполнится (тёмная тема, печать) — пропускаем и переменные */
            } else if (depth < 3 && nl == 8 && starts_ci(s + i + 1, "supports")) css_parse(s + j + 1, inner_len, minw, maxw, author, depth + 1);
            else if (depth < 3 && nl == 5 && starts_ci(s + i + 1, "layer")) css_parse(s + j + 1, inner_len, minw, maxw, author, depth + 1);
            i = be;
            continue;
        }
        int j = i, depth2 = 0;
        char q = 0;
        while (j < len && (q || depth2 || s[j] != '{')) {
            if (q) { if (s[j] == q) q = 0; }
            else if (s[j] == '"' || s[j] == '\'') q = s[j];
            else if (s[j] == '[' || s[j] == '(') depth2++;
            else if (s[j] == ']' || s[j] == ')') depth2--;
            j++;
        }
        if (j >= len) break;
        int be = css_block_end(s, j, len);
        int blen = be - 1 - (j + 1);
        if (blen < 0) blen = 0;
#ifdef RICH_DEBUG
        if (getenv("DBGSEL") && memmem(s + i, j - i, getenv("DBGSEL"), strlen(getenv("DBGSEL")))) fprintf(stderr, "SEL at %d rr=%d rd=%d rc=%d: %.*s\n", i, rr_n, rd_n, rc_n, j - i > 120 ? 120 : j - i, s + i);
#endif
        if (rr_n < rr_max - 4 && rd_n < rd_max - 40 && rc_n < rc_max - 8) {
            int r0 = rr_n;
            if (rich_css_filter) {                          /* (4.4) сначала селектор: не подходит странице — объявления даже не разбираем */
                int c0 = rc_n;
                rule_add_list(s + i, j - i, rd_n, 1, minw, maxw, author);
                rc_n = c0;
                if (rr_n == r0) { i = be; continue; }
                rr_n = r0;                                  /* подходит — добавим как обычно, ниже */
            }
            var_mode = 1; npend = 0; pvpool_n = 0;
            int nd = css_decls(s + j + 1, blen, rdecls + rd_n, rd_max - rd_n);
            if (nd > 0) { rule_add_list(s + i, j - i, rd_n, nd, minw, maxw, author); if (rr_n > r0) rd_n += nd; }
            if (npend) {                                    /* переменные: только если правило подходит корню страницы */
                int rooty = 0;
                for (int r = r0; r < rr_n && !rooty; r++) {
                    const struct rule *ru = &rrules[r];
                    if (ru->minw > rich_w || ru->maxw < rich_w) continue;
                    for (int cand = 0; cand < 3 && !rooty; cand++) {
                        int node = cand == 0 ? root_node() : cand == 1 ? rbody : 0;
                        if (cand == 2 && root_node() == 0) break;
                        if ((cand == 1 && !rbody) ) continue;
                        if (match_sel(node, &rcomps[ru->comp0], ru->ncomp - 1)) rooty = 1;
                    }
                }
                if (rooty) for (int k = 0; k < npend; k++) set_var(itab[pend[k].name].len ? ipool + itab[pend[k].name].off : "", itab[pend[k].name].len, pvpool + pend[k].off, pend[k].len);
            }
            var_mode = 0;
        }
        i = be;
    }
}

/* правила от слабых к сильным: сначала по силе селектора, при равенстве — по порядку в файле */
static void rules_sort(void)
{
    for (int i = 0; i < rr_n; i++) rsort[i] = i;
    for (int gap = rr_n / 2; gap > 0; gap /= 2)
        for (int i = gap; i < rr_n; i++) {
            int v = rsort[i];
            int j = i;
            while (j >= gap && (rrules[rsort[j - gap]].spec > rrules[v].spec || (rrules[rsort[j - gap]].spec == rrules[v].spec && rsort[j - gap] > v))) { rsort[j] = rsort[j - gap]; j -= gap; }
            rsort[j] = v;
        }
}

/* ---------- встроенная таблица браузера (как у настоящих браузеров) ---------- */
static const char UA_CSS[] =
    "html,body,div,section,article,aside,nav,header,footer,main,address,blockquote,center,dir,form,fieldset,figure,figcaption,"
    "details,summary,hgroup,menu,p,pre,ul,ol,dl,dt,dd,h1,h2,h3,h4,h5,h6,hr,caption,legend{display:block}"
    "head,script,style,title,meta,link,base,template,svg,canvas,iframe,object,embed,area,map,datalist,source,"
    "track,param,dialog,option,optgroup,select,col,colgroup{display:none}"
    "[hidden]{display:none}"
    "li{display:list-item}table{display:table;border-spacing:2px}tr{display:table-row}td,th{display:table-cell;padding:1px}"
    "thead,tbody,tfoot{display:table-row-group}"
    "body{margin:8px}"
    "h1{font-size:32px;font-weight:bold;margin:21px 0}h2{font-size:24px;font-weight:bold;margin:20px 0}"
    "h3{font-size:19px;font-weight:bold;margin:18px 0}h4{font-size:16px;font-weight:bold;margin:21px 0}"
    "h5{font-size:13px;font-weight:bold;margin:22px 0}h6{font-size:11px;font-weight:bold;margin:25px 0}"
    "p,dl,fieldset,figure{margin:16px 0}blockquote{margin:16px 40px}"
    "ul,ol,menu,dir{margin:16px 0;padding-left:40px}ul ul,ul ol,ol ul,ol ol{margin:0}dd{margin-left:40px}"
    "pre{margin:16px 0;white-space:pre}"
    "b,strong,th{font-weight:bold}th{text-align:center}center{text-align:-webkit-center}"
    "a[href]{color:#0000ee;text-decoration:underline}"
    "u,ins{text-decoration:underline}s,del,strike{text-decoration:line-through}"
    "small,sub,sup{font-size:13px}big{font-size:19px}mark{background:#ffff00}"
    "code,kbd,samp,tt{font-size:14px;font-family:monospace}pre{font-family:monospace}"
    "hr{margin:8px 0;border-top:1px solid #808080;border-bottom:1px solid #ffffff;height:0}"
    "button,input,textarea,select{display:inline-block;background:#ffffff;color:#000000;border:2px solid #808080;padding:2px 4px}"
    "button,input[type=submit],input[type=button],input[type=reset]{background:#e0e0e0;text-align:center;padding:2px 8px}"
    "input[type=hidden]{display:none}input[type=checkbox],input[type=radio]{padding:0}"
    "fieldset{border:1px solid #808080;padding:4px 8px}legend{padding:0 4px}"
    "caption{text-align:center}summary{font-weight:bold}"
    "audio,video{display:inline-block;background:#e6ecf6;color:#1d3c78;border:1px solid #7f93bd;padding:3px 10px;margin:2px 0}";

/* ---------- стиль узла ---------- */
struct style {
    u8 display, bold, deco, align, pre, nowrap, upper, vis, lstyle, fdir, fwrap, just, alni, flt, bsz, bgset, coll, pos, ovf;
    u8 bw[4];
    u8 gw, gh;
    u16 fpx, color, bg, bcol;
    short lhm, lhpx, grow, gap, gcols, gmin, spacing;
    len_t m[4], p[4], w, minw, maxw, h, minh, maxh, basis;
    u8 gspan, mask;
    u8 gdir, bgsize, bgrep, bgpos, rad, shadow;
    short bgx, bgy;                               /* background-position в точках (спрайты) */   /* переход цвета, фоновая картинка, скругление, тень */
    u16 bg2;
    u16 ffam[3];                        /* font-family: до трёх имён */
    u8 face, fsyn;
    u8 clr;                             /* clear: 1 left, 2 right, 3 both */
    u8 bgclip, tfill;                   /* background-clip:text — фон виден только сквозь буквы; tfill: 1 переход сверху вниз, 2 слева направо, 3 картинка */
    u16 tc1, tc2;                       /* цвета перехода для букв (или номер картинки в tc2) */                      /* шрифт сайта (номер + 1, 0 — встроенный); fsyn — жирный "наведением" */
    short bgimg;                        /* фоновая картинка: смещение в upool + 1 (0 — нет) */
    short offx;                         /* left/top у absolute: далеко за экраном — спрятано */
    len_t ofs[4];                       /* (4.4) top right bottom left */
    len_t trx, try_;                    /* (4.4) transform: translate */
    short z, order, arw, arh;           /* z-index, order (flex), aspect-ratio */
    u8 aself, tovf, ital, fade, shrink0, sronly, bstyle, bga, ib_auto, lclamp;   /* ib_auto: строчный с фоном/отступами — сделан inline-block нами */   /* align-self, text-overflow, курсив, opacity (100 — нет), flex-shrink:0, спрятано "для чтецов", пунктир, прозрачность фона */
    u16 content;                        /* ::before / ::after: строка в upool + 1 */
};

static int rich_zoom = 100;             /* крупные буквы: 100 или 150 процентов */
static int canvas_bg = WHITE;           /* цвет всей страницы (фон html/body) */
static int canvas_set, canvas_gdir, canvas_img = -1, canvas_mode;
static u16 canvas_bg2;

static void style_init_child(struct style *st, const struct style *par)
{
    memset(st, 0, sizeof(*st));
    st->display = D_INLINE;
    st->bcol = 0xFFFF;
    if (par) {
        st->fpx = par->fpx; st->color = par->color; st->bold = par->bold; st->deco = par->deco; st->align = par->align;
        st->pre = par->pre; st->nowrap = par->nowrap; st->upper = par->upper; st->vis = par->vis; st->lstyle = par->lstyle;
        st->lhm = par->lhm; st->spacing = par->spacing; st->coll = par->coll;
        st->tfill = par->tfill; st->tc1 = par->tc1; st->tc2 = par->tc2;
        st->ffam[0] = par->ffam[0]; st->ffam[1] = par->ffam[1]; st->ffam[2] = par->ffam[2];
        st->ital = par->ital; st->fade = par->fade;
    } else { st->fpx = 16; st->color = BLACK; st->spacing = 0; st->fade = 100; }
}

static void len_from(len_t *l, const struct decl *d)
{
    l->a = d->a; l->b = d->b; l->c = d->c;
    l->kind = (d->kind & 7) == K_AUTO ? 1 : 2;
}
static int rl(const len_t *l, int base, int em) { return l->kind != 2 ? 0 : l->a + l->b * base / 10000 + l->c * em / 100; }

/* применить одно объявление к стилю */
static void apply_decl(struct style *st, const struct decl *d, const struct style *par)
{
    int k = d->kind & 7;
    if (k == K_INHERIT) {
        if (!par) return;
        switch (d->prop) {
        case P_COLOR: st->color = par->color; break;
        case P_FSIZE: st->fpx = par->fpx; break;
        case P_TALIGN: st->align = par->align; break;
        case P_FWEIGHT: st->bold = par->bold; break;
        case P_BG: st->bg = par->bg; st->bgset = par->bgset; break;
        case P_DISPLAY: st->display = par->display; break;
        }
        return;
    }
    switch (d->prop) {
    case P_DISPLAY: st->display = d->a; break;
    case P_COLOR: if (k == K_VAL) st->color = d->a; break;
    case P_BG:
        if (k == K_TRANSP) st->bgset = 0;
        else if (k == K_CUR) { st->bg = st->color; st->bgset = 1; st->bga = 0; }
        else { st->bg = d->a; st->bgset = 1; st->bga = d->b > 0 && d->b < 100 ? d->b : 0; }
        break;
    case P_FSIZE: {
        int base = par ? par->fpx : 16;
        int v = d->a + d->b * base / 10000 + d->c * base / 100;
        st->fpx = v < 1 ? 1 : v > 400 ? 400 : v;
        break; }
    case P_FWEIGHT: st->bold = d->a; break;
    case P_TALIGN: st->align = d->a; break;
    case P_TDECO: st->deco = d->a; break;
    case P_TTRANS: st->upper = d->a; break;
    case P_LH: st->lhm = d->a; break;
    case P_WSPACE: st->pre = d->a == 1; st->nowrap = d->a == 2; break;
    case P_MT: case P_MR: case P_MB: case P_ML: len_from(&st->m[d->prop - P_MT], d); break;
    case P_PT: case P_PR: case P_PB: case P_PL: len_from(&st->p[d->prop - P_PT], d); break;
    case P_WIDTH: len_from(&st->w, d); break;
    case P_MINW: len_from(&st->minw, d); break;
    case P_MAXW: len_from(&st->maxw, d); break;
    case P_HEIGHT: len_from(&st->h, d); break;
    case P_MINH: len_from(&st->minh, d); break;
    case P_BWT: case P_BWR: case P_BWB: case P_BWL: st->bw[d->prop - P_BWT] = d->a > 40 ? 40 : d->a < 0 ? 0 : d->a; break;
    case P_BCOL: if (k == K_VAL) st->bcol = d->a; else if (k == K_CUR) st->bcol = 0xFFFF; break;
    case P_FLOAT: st->flt = d->a; break;
    case P_VIS: st->vis = d->a; break;
    case P_LSTYLE: st->lstyle = d->a; break;
    case P_FDIR: st->fdir = d->a; break;
    case P_FWRAP: st->fwrap = d->a; break;
    case P_JUST: st->just = d->a; break;
    case P_ALIGNI: st->alni = d->a; break;
    case P_GAP: st->gap = d->a + d->c * 16 / 100; break;
    case P_GROW: st->grow = d->a; break;
    case P_BASIS: len_from(&st->basis, d); break;
    case P_GRIDCOLS: st->gcols = d->a; st->gmin = d->b; break;
    case P_BOXSZ: st->bsz = d->a; break;
    case P_COLLAPSE: st->coll = d->a; break;
    case P_POS: st->pos = d->a; break;
    case P_GSPAN: st->gspan = d->a; break;
    case P_MASK: st->mask = d->a; break;
    case P_BG2: st->bg2 = d->a; st->gdir = d->b; break;
    case P_BGIMG: st->bgimg = d->a; break;
    case P_BGSIZE: st->bgsize = d->a; break;
    case P_BGREP: st->bgrep = d->a; break;
    case P_BGPOS: st->bgpos = d->a; st->bgx = d->b; st->bgy = d->c; break;
    case P_RAD: st->rad = d->a; break;
    case P_SHADOW: st->shadow = d->a; break;
    case P_BGCLIP: st->bgclip = d->a; break;
    case P_CLEAR: st->clr = d->a; break;
    case P_FFAM: st->ffam[0] = d->a; st->ffam[1] = d->b; st->ffam[2] = d->c; break;
    case P_OVF: st->ovf = d->a; break;
    case P_MAXH: len_from(&st->maxh, d); break;
    case P_LEFT: case P_TOP: case P_RIGHT: case P_BOTTOM: {
        static const u8 si[4] = { 3, 0, 1, 2 };                 /* P_LEFT, P_TOP, P_RIGHT, P_BOTTOM -> top right bottom left */
        int s = d->prop == P_LEFT ? 3 : d->prop == P_TOP ? 0 : d->prop == P_RIGHT ? 1 : 2; (void)si;
        len_from(&st->ofs[s], d);
        if (d->a < -400 && d->b == 0 && (s == 3 || s == 0)) st->offx = -1;
        break; }
    case P_Z: st->z = d->a; break;
    case P_ORDER: st->order = d->a; break;
    case P_ASELF: st->aself = d->a; break;
    case P_SHRINK: st->shrink0 = d->a; break;
    case P_ASPECT: st->arw = d->a; st->arh = d->b; break;
    case P_TOVF: st->tovf = d->a; break;
    case P_ITAL: st->ital = d->a; break;
    case P_FADE: st->fade = (par ? par->fade : 100) * d->a / 100; break;
    case P_TRX: len_from(&st->trx, d); break;
    case P_TRY: len_from(&st->try_, d); break;
    case P_CONTENT: st->content = d->a; break;
    case P_SRONLY: st->sronly = d->a; break;
    case P_LCLAMP: st->lclamp = d->a > 20 ? 20 : d->a; break;
    case P_BSTYLE: st->bstyle = d->a; break;
    case P_SPACING: st->spacing = d->a; break;
    }
}

/* размер буквы по размеру шрифта CSS: 8x8, 8x16 (обычный текст 16px) или крупнее */
static void font_metrics(int px, int *gw, int *gh)
{
    px = px * rich_zoom / 100;
    if (px <= 12) { *gw = 8; *gh = 8; }
    else if (px < 20) { *gw = 8; *gh = 16; }
    else { *gw = px / 2; *gh = px; if (*gw > 40) { *gw = 40; *gh = 80; } }
}

static void pick_face(struct style *st);   /* webfont.inc */
static int rbg(const char *full);          /* weblay.inc */
static void finish_style(struct style *st)
{
    pick_face(st);
    int fgw, fgh;
    font_metrics(st->fpx, &fgw, &fgh);
    if (st->mask) { st->bgset = 0; st->gdir = 0; st->bgimg = 0; }
    if (st->bgclip && (st->gdir || st->bgimg)) {          /* буквы, залитые переходом или картинкой (текстурой) */
        if (st->bgimg) { int k = rbg(upool + st->bgimg - 1); if (k >= 0) { st->tfill = 3; st->tc2 = k; } }
        else { st->tfill = st->gdir; st->tc1 = st->bg; st->tc2 = st->bg2; }
        st->bgset = 0; st->gdir = 0; st->bgimg = 0;
    }                          /* иконка-маска (mask-image): без маски был бы сплошной квадрат */
    st->gw = fgw; st->gh = fgh;
    int base = st->gh == 8 ? 11 : st->gh;
    if (st->lhm == 0) st->lhpx = st->gh == 8 ? 12 : st->gh + st->gh / 4;
    else if (st->lhm > 0) st->lhpx = base * st->lhm / 100;
    else st->lhpx = -st->lhm * rich_zoom / 100;
    if (st->lhpx < st->gh + 2) st->lhpx = st->gh + 2;
    if (st->lhpx > 200) st->lhpx = 200;
    if (st->lclamp) {                                       /* (4.4) -webkit-line-clamp: не выше N строк, одна строка — с «…» */
        if (st->lclamp == 1) { st->nowrap = 1; st->tovf = 1; }
        st->maxh.kind = 2; st->maxh.a = st->lclamp * st->lhpx; st->maxh.b = st->maxh.c = 0;
        if (!st->ovf) st->ovf = 2;
    }
    if (st->bcol == 0xFFFF) st->bcol = st->color;
    if (st->fade && st->fade < 100) {                            /* (4.4) opacity: цвета ближе к белому */
        u32 c = gfx_rgb(st->color); int f = st->fade;
        st->color = rgb_color(((c >> 16 & 255) * f + 255 * (100 - f)) / 100, ((c >> 8 & 255) * f + 255 * (100 - f)) / 100, ((c & 255) * f + 255 * (100 - f)) / 100);
        if (st->bgset) { if (!st->bga) st->bga = f; else st->bga = st->bga * f / 100; if (st->bga < 3) st->bgset = 0; }
    }
    if (st->display != D_NONE) {                            /* спрятанное сайтом: вынесено из потока или нулевой высоты */
        int zero_h = st->h.kind == 2 && st->h.b == 0 && st->h.a == 0 && st->h.c == 0;
        int zero_mh = st->maxh.kind == 2 && st->maxh.b == 0 && st->maxh.a == 0 && st->maxh.c == 0;
        int tiny = (st->w.kind == 2 && st->w.b == 0 && st->w.c == 0 && st->w.a <= 1) || (st->h.kind == 2 && st->h.b == 0 && st->h.c == 0 && st->h.a <= 1);
        if (st->pos == 2 || (st->ovf && (zero_h || zero_mh)) || (st->offx && st->pos) || (st->pos == 1 && (st->sronly || (tiny && st->ovf)))) st->display = D_NONE;   /* (4.4) absolute — рисуем; fixed — как раньше, нет */
    }
    if (st->flt && (st->display == D_INLINE || st->display == D_BLOCK)) st->display = D_IBLOCK;
    if (st->display == D_INLINE) {
        int ph = rl(&st->p[1], 0, st->fpx) + rl(&st->p[3], 0, st->fpx);
        if (st->bgset || st->bgimg || st->bw[0] || st->bw[1] || st->bw[2] || st->bw[3] || ph > 0) { st->display = D_IBLOCK; st->ib_auto = 1; }
    }
}

static int atoi_s(const char *s);
/* атрибуты старого HTML: bgcolor, width, align, color... */
static int hint_color(const char *v)
{
    int kind, l = strlen(v);
    int c = css_col(v, l, &kind);
    if (c < 0 && l == 6) { char b[8]; b[0] = '#'; memcpy(b + 1, v, 7); c = css_col(b, 7, &kind); }
    return kind == K_VAL ? c : -1;
}
static void hint_len(len_t *l, const char *v)
{
    int x;
    const char *p = v;
    if (!num100b(&p, v + strlen(v), &x)) return;
    l->kind = 2; l->c = 0;
    if (*p == '%') { l->a = 0; l->b = x; } else { l->a = x / 100; l->b = 0; }
}
static void hints(int n, struct style *st)
{
    int t = rnd[n].tag;
    char a[48];
    if (t == T_BODY || t == T_HTML) {
        node_attr(n, "bgcolor", a, sizeof(a));
        if (a[0]) { int c = hint_color(a); if (c >= 0) { st->bg = c; st->bgset = 1; } }
        node_attr(n, "text", a, sizeof(a));
        if (a[0]) { int c = hint_color(a); if (c >= 0) st->color = c; }
    } else if (t == T_TABLE || t == T_TD || t == T_TH || t == T_TR) {
        node_attr(n, "bgcolor", a, sizeof(a));
        if (a[0]) { int c = hint_color(a); if (c >= 0) { st->bg = c; st->bgset = 1; } }
        node_attr(n, "width", a, sizeof(a));
        if (a[0] && t != T_TR) hint_len(&st->w, a);
        node_attr(n, "align", a, sizeof(a));
        if (a[0]) { if (starts_ci(a, "center")) { st->align = 1; if (t == T_TABLE) { st->m[1].kind = 1; st->m[3].kind = 1; } } else if (starts_ci(a, "right")) st->align = 2; else if (starts_ci(a, "left")) st->align = 0; }
        if (t == T_TABLE) {
            node_attr(n, "cellspacing", a, sizeof(a));
            if (a[0]) st->spacing = atoi_s(a);
        } else if (t == T_TD || t == T_TH) {
            int tb = rnd[n].parent;
            for (int up = 0; up < 3 && tb && rnd[tb].tag != T_TABLE; up++) tb = rnd[tb].parent;
            if (tb && rnd[tb].tag == T_TABLE) {
                node_attr(tb, "border", a, sizeof(a));
                if (a[0] && atoi_s(a) > 0) { for (int s = 0; s < 4; s++) st->bw[s] = 1; st->bcol = 8; }
                node_attr(tb, "cellpadding", a, sizeof(a));
                if (a[0]) { int v = atoi_s(a); for (int s = 0; s < 4; s++) { st->p[s].kind = 2; st->p[s].a = v; st->p[s].b = st->p[s].c = 0; } }
            }
            node_attr(n, "nowrap", a, sizeof(a));
            if (node_has_attr(n, "nowrap", 6)) st->nowrap = 1;
        }
    } else if (t == T_FONT) {
        node_attr(n, "color", a, sizeof(a));
        if (a[0]) { int c = hint_color(a); if (c >= 0) st->color = c; }
        node_attr(n, "size", a, sizeof(a));
        if (a[0]) {
            static const short px[] = { 10, 13, 16, 18, 24, 32, 48 };
            int v = atoi_s(a + (a[0] == '+' || a[0] == '-'));
            if (a[0] == '+') v = 3 + v; else if (a[0] == '-') v = 3 - v; else v = v - 1;
            if (v < 0) v = 0; if (v > 6) v = 6;
            st->fpx = px[v];
        }
    } else if (t == T_DIV || t == T_P || t == T_H1 || t == T_H2 || t == T_H3 || t == T_H4 || t == T_UL) {
        node_attr(n, "align", a, sizeof(a));
        if (a[0]) st->align = starts_ci(a, "center") ? 1 : starts_ci(a, "right") ? 2 : 0;
    } else if (t == T_IMG) {                                /* <img align="left"> — картинка с обтеканием */
        node_attr(n, "align", a, sizeof(a));
        if (starts_ci(a, "left")) st->flt = 1; else if (starts_ci(a, "right")) st->flt = 2;
    } else if (t == T_HR) {
        node_attr(n, "width", a, sizeof(a));
        if (a[0]) hint_len(&st->w, a);
    }
}

static int atoi_s(const char *s) { int v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return v; }

/* стиль узла n; par — стиль родителя */
/* (4.4) стиль ::before (which 1) или ::after (2) узла n со стилем el; 0 — нет такого (или без content) */
static int compute_pseudo(int n, const struct style *el, int which, struct style *st)
{
    if (!rich_pe) return 0;
    const struct node *nd = &rnd[n];
    u16 mi[24];
    int nm = 0;
    for (int j = 0; j < rr_n && nm < 24; j++) {
        const struct rule *r = &rrules[rsort[j]];
        if ((r->flags >> 1 & 3) != which) continue;
        if (r->rtag && r->rtag != nd->tag) continue;
        if (r->rid && r->rid != nd->id) continue;
        if (r->rcls && !has_cls(nd, r->rcls)) continue;
        if (r->minw > rich_w || r->maxw < rich_w) continue;
        if (!match_sel(n, &rcomps[r->comp0], r->ncomp - 1)) continue;
        mi[nm++] = rsort[j];
    }
    if (!nm) return 0;
    style_init_child(st, el);
    for (int imp = 0; imp < 2; imp++)
        for (int j = 0; j < nm; j++) {
            const struct rule *r = &rrules[mi[j]];
            for (int k = 0; k < r->nd; k++) if (!(rdecls[r->d0 + k].kind & 0x80) == !imp) apply_decl(st, &rdecls[r->d0 + k], el);
        }
    finish_style(st);
    return st->content && st->display != D_NONE;
}

static void compute_style(int n, const struct style *par, struct style *st)
{
    style_init_child(st, par);
    if (rnd[n].flags & F_TEXT) { finish_style(st); return; }
    if (rnd[n].tag == T_TABLE && par && par->align == 3) st->align = 0;       /* таблица в <center> стоит по центру, а текст в её ячейках — нет */
    const struct node *nd = &rnd[n];
    hints(n, st);
    u16 mi[120];
    int nm = 0;
    for (int j = 0; j < rr_n; j++) {
        const struct rule *r = &rrules[rsort[j]];
        if (r->rtag && r->rtag != nd->tag) continue;
        if (r->rid && r->rid != nd->id) continue;
        if (r->rcls && !has_cls(nd, r->rcls)) continue;
        if (r->minw > rich_w || r->maxw < rich_w) continue;
        if (r->flags & 6) continue;                                 /* (4.4) правило для ::before / ::after */
        if (!match_sel(n, &rcomps[r->comp0], r->ncomp - 1)) continue;
        mi[nm++] = rsort[j];
        if (nm == 120) break;
    }
    for (int j = 0; j < nm; j++) {
        const struct rule *r = &rrules[mi[j]];
#ifdef RICH_DEBUG
        if (getenv("DBGSTYLE") && nd->tag == T_TABLE) for (int k = 0; k < r->nd; k++) if (rdecls[r->d0 + k].prop == P_DISPLAY) fprintf(stderr, "  RULE#%d spec=%04x display=%d\n", mi[j], r->spec, rdecls[r->d0 + k].a);
#endif
        for (int k = 0; k < r->nd; k++) if (!(rdecls[r->d0 + k].kind & 0x80)) apply_decl(st, &rdecls[r->d0 + k], par);
    }
    static char sbuf[700];
    static struct decl sd[48];
    int ns = 0;
    node_attr(n, "style", sbuf, sizeof(sbuf));
    if (sbuf[0]) {
        ns = css_decls(sbuf, strlen(sbuf), sd, 48);
        for (int k = 0; k < ns; k++) if (!(sd[k].kind & 0x80)) apply_decl(st, &sd[k], par);
    }
    for (int j = 0; j < nm; j++) {
        const struct rule *r = &rrules[mi[j]];
        for (int k = 0; k < r->nd; k++) if (rdecls[r->d0 + k].kind & 0x80) apply_decl(st, &rdecls[r->d0 + k], par);
    }
    for (int k = 0; k < ns; k++) if (sd[k].kind & 0x80) apply_decl(st, &sd[k], par);
    finish_style(st);
    if ((nd->flags & F_SHOW) && st->display == D_NONE) st->display = D_BLOCK;       /* открыли щелчком — показать */
    if (nd->parent && rnd[nd->parent].tag == T_DETAILS && !(rnd[nd->parent].flags & F_OPEN) && nd->tag != T_SUMMARY) st->display = D_NONE;   /* закрытый <details> */
    if (nd->xdisp) st->display = nd->xdisp == 1 ? D_NONE : nd->xdisp == 2 ? D_BLOCK : D_INLINE;   /* style.display из JavaScript */
}
