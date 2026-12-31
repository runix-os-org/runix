/* Runix JS: дерево страницы (DOM) — разбор HTML, элементы, селекторы, события, сборка обратно */
#include "js.h"

/* данные узла (сырой кусок в куче: все указатели внутри живут) */
struct del {
    struct jobj *self, *parent, *first, *last, *prev, *next;
    struct jstr *tag;                    /* атом в нижнем регистре: "div"; у текста — 0 */
    struct jobj *attrs;                  /* имя -> строка (по порядку) */
    struct jstr *text;                   /* текст, комментарий */
    struct jobj *ls;                     /* слушатели: тип -> массив [функция, once, ...] */
    struct jobj *style, *clist, *dset;   /* el.style, el.classList, el.dataset (по запросу) */
    struct jstr *val;                    /* value, если меняли (input, textarea, select) */
    int type;                            /* 1 элемент, 3 текст, 8 комментарий, 9 документ, 11 кусок; 100 style, 101 classList, 102 dataset */
    int checked;                         /* -1 — как в атрибуте */
};
#define D(o) ((struct del *)(o)->x.el)
static const void *memchr_(const void *p, int c, int n) { const u8 *q = p; for (int i = 0; i < n; i++) if (q[i] == (u8)c) return q + i; return 0; }
#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data

struct jobj *js_doc;                     /* document */
static struct jobj *P_Style, *P_CList, *P_DSet;
int js_dom_changed;                      /* дерево поменялось — страницу собрать заново */
static struct jobj *cur_script;
static jv win_ls;                        /* слушатели window */

/* ---------- атомы ---------- */
enum { K_nodeType = 1, K_nodeName, K_tagName, K_parentNode, K_parentElement, K_childNodes, K_children, K_firstChild,
    K_lastChild, K_firstElementChild, K_lastElementChild, K_nextSibling, K_previousSibling, K_nextElementSibling,
    K_previousElementSibling, K_textContent, K_innerText, K_innerHTML, K_outerHTML, K_id, K_className, K_classList,
    K_style, K_value, K_checked, K_disabled, K_href, K_src, K_dataset, K_ownerDocument, K_isConnected, K_nodeValue,
    K_data, K_body, K_head, K_documentElement, K_title, K_hidden, K_name, K_type, K_childElementCount, K_selected,
    K_selectedIndex, K_options, K_cssText, K_length, K_offsetWidth, K_offsetHeight, K_clientWidth, K_clientHeight,
    K_scrollTop, K_scrollLeft, K_scrollHeight, K_scrollWidth, K_offsetTop, K_offsetLeft, K_readyState, K_cookie,
    K_forms, K_images, K_links, K_currentScript, K_activeElement, K_defaultView, K_placeholder, K_alt, K_action,
    K_method, K_target, K_rel, K_htmlFor, K_lang, K_dir, K_tabIndex, K_contentEditable, K_scripts, K_URL,
    K_referrer, K_domain, K_documentURI, K_naturalWidth, K_naturalHeight, K_width, K_height, K_complete, K_localName,
    K_attributes, K_shadowRoot, K_isContentEditable, K_content, K_form, K_labels, K_files, K_multiple, K_required,
    K_readOnly, K_maxLength, K_min, K_max, K_step, K_pattern, K_autofocus, K_defaultValue, K_text, K_label, K_open,
    K_valueAsNumber, K_baseURI, K_hash, K_pathname, K_search, K_host, K_hostname, K_origin, K_protocol, K_port,
    K_namespaceURI, K_N };
static const char *knames[] = { 0, "nodeType", "nodeName", "tagName", "parentNode", "parentElement", "childNodes", "children",
    "firstChild", "lastChild", "firstElementChild", "lastElementChild", "nextSibling", "previousSibling", "nextElementSibling",
    "previousElementSibling", "textContent", "innerText", "innerHTML", "outerHTML", "id", "className", "classList", "style",
    "value", "checked", "disabled", "href", "src", "dataset", "ownerDocument", "isConnected", "nodeValue", "data", "body",
    "head", "documentElement", "title", "hidden", "name", "type", "childElementCount", "selected", "selectedIndex",
    "options", "cssText", "length", "offsetWidth", "offsetHeight", "clientWidth", "clientHeight", "scrollTop",
    "scrollLeft", "scrollHeight", "scrollWidth", "offsetTop", "offsetLeft", "readyState", "cookie", "forms", "images",
    "links", "currentScript", "activeElement", "defaultView", "placeholder", "alt", "action", "method", "target", "rel",
    "htmlFor", "lang", "dir", "tabIndex", "contentEditable", "scripts", "URL", "referrer", "domain", "documentURI",
    "naturalWidth", "naturalHeight", "width", "height", "complete", "localName", "attributes", "shadowRoot",
    "isContentEditable", "content", "form", "labels", "files", "multiple", "required", "readOnly", "maxLength", "min",
    "max", "step", "pattern", "autofocus", "defaultValue", "text", "label", "open", "valueAsNumber", "baseURI", "hash",
    "pathname", "search", "host", "hostname", "origin", "protocol", "port", "namespaceURI" };
static struct jstr *katoms[K_N];
static int kid(struct jstr *k) { for (int i = 1; i < K_N; i++) if (katoms[i] == k) return i; return 0; }

static struct jstr *T_script, *T_style, *T_textarea, *T_title, *T_input, *T_select, *T_option, *T_a, *T_body, *T_head,
    *T_html, *T_form, *T_noscript, *T_template, *T_img, *T_button, *T_li, *T_td, *T_th, *T_tr, *T_p, *T_label, *T_class,
    *T_id, *T_onclick, *T_value, *T_checked, *T_selected, *T_style_a, *T_A_click;

static int is_tag(struct jobj *o, struct jstr *t) { return o && o->cls == C_EL && D(o)->type == 1 && D(o)->tag == t; }

/* ---------- узлы ---------- */
/* (4.0) прототипы как в браузере */
static struct jobj *P_ETarget, *P_Node, *P_HTMLEl, *P_CData, *P_Text, *P_Comment, *P_Doc, *P_Frag, *P_SVG;
static struct jobj *tag_protos;                       /* "div" -> HTMLDivElement.prototype */
static int el_direct;                                  /* js_el_get/js_el_set вызваны из геттера прототипа */
static struct jobj *proto_for(int type, struct jstr *tag)
{
    switch (type) {
    case 1: {
        if (tag && tag_protos) { struct jprop *p = js_own(tag_protos, tag); if (p && p->v.t == JO) return p->v.u.o; }
        return P_HTMLEl ? P_HTMLEl : P_Element;
    }
    case 3: return P_Text ? P_Text : P_Element;
    case 8: return P_Comment ? P_Comment : P_Element;
    case 9: return P_Doc ? P_Doc : P_Element;
    case 11: return P_Frag ? P_Frag : P_Element;
    }
    return P_Element;
}
static struct jobj *node_new(int type, struct jstr *tag)
{
    struct jobj *o = js_obj_new(proto_for(type, tag), C_EL);
    struct del *d = (struct del *)((struct gch *)js_alloc(sizeof(struct gch) + sizeof(struct del), G_RAW) + 1);
    o->x.el = d;
    d->self = o; d->type = type; d->tag = tag; d->checked = -1;
    if (type == 1 || type == 9) d->attrs = js_obj_new(0, C_OBJ);
    return o;
}
static struct jobj *el_owner(struct jobj *o) { return D(o)->parent; }     /* для style/classList/dataset: элемент */

static struct jstr *attr_get(struct jobj *o, struct jstr *name)
{
    struct del *d = D(o);
    if (!d->attrs) return 0;
    struct jprop *p = js_own(d->attrs, js_atom(name));
    return p ? js_tostr(p->v) : 0;
}
static struct jstr *attr_c(struct jobj *o, const char *name) { return attr_get(o, js_atom_c(name)); }
/* (4.0) MutationObserver: о каждом изменении — в JS (__rjs.mut), если кто-то наблюдает */
static int mut_on;
static void mut(int kind, struct jobj *target, struct jobj *added, struct jobj *removed, struct jobj *prev, struct jobj *next, struct jstr *attr, jv old)
{
    if (!mut_on || !js_ok) return;
    jv r = js_get_c(jobjv(js_global), "__rjs");
    if (r.t != JO) return;
    jv f = js_get_c(r, "mut");
    if (!js_callable(f)) return;
    static const char *kn[] = { "childList", "attributes", "characterData" };
    jv av[8] = { jstrv(js_atom_c(kn[kind])), jobjv(target), added ? jobjv(added) : js_null, removed ? jobjv(removed) : js_null,
                 prev ? jobjv(prev) : js_null, next ? jobjv(next) : js_null, attr ? jstrv(attr) : js_null, old };
    js_call(f, r, av, 8);
}
/* (4.1) текст узла поменялся — MutationObserver(characterData); на этом YouTube строит свои микрозадачи */
static void set_cdata(struct jobj *o, jv v)
{
    struct jstr *old = D(o)->text, *nw = js_tostr(v);
    D(o)->text = nw; js_dom_changed = 1;
    if (mut_on) mut(2, o, 0, 0, 0, 0, 0, old ? jstrv(old) : js_null);
}
static void attr_set(struct jobj *o, struct jstr *name, struct jstr *v)
{
    struct del *d = D(o);
    if (!d->attrs) return;
    name = js_atom(name);
    if (mut_on) { struct jprop *op = js_own(d->attrs, name); mut(1, o, 0, 0, 0, 0, name, op ? op->v : js_null); }
    js_def(d->attrs, name, jstrv(v), 0);
    if (name == T_style_a) d->style = 0;
    if (name == T_value && d->tag != T_input) d->val = 0;
    if (name == T_checked) d->checked = -1;
    js_dom_changed = 1;
}
static void attr_del(struct jobj *o, struct jstr *name)
{
    struct del *d = D(o);
    if (!d->attrs) return;
    if (mut_on) { struct jprop *op = js_own(d->attrs, js_atom(name)); if (!op) return; mut(1, o, 0, 0, 0, 0, js_atom(name), op->v); }
    js_del(d->attrs, js_atom(name));
    if (js_atom(name) == T_style_a) d->style = 0;
    js_dom_changed = 1;
}

static int is_ancestor(struct jobj *a, struct jobj *b) { for (; b; b = D(b)->parent) if (a == b) return 1; return 0; }
static void detach(struct jobj *c)
{
    struct del *d = D(c);
    if (!d->parent) return;
    struct del *p = D(d->parent);
    if (mut_on) mut(0, d->parent, 0, c, d->prev, d->next, 0, js_null);
    if (d->prev) D(d->prev)->next = d->next; else p->first = d->next;
    if (d->next) D(d->next)->prev = d->prev; else p->last = d->prev;
    d->parent = d->prev = d->next = 0;
    js_dom_changed = 1;
}
static void run_inserted_script(struct jobj *s);
static void script_inserted(struct jobj *s);
static int doc_connected(struct jobj *o) { while (o && D(o)->parent) o = D(o)->parent; return o == js_doc; }
static void insert_before(struct jobj *parent, struct jobj *c, struct jobj *ref)
{
    if (!parent || parent->cls != C_EL || c->cls != C_EL) js_throw_err("TypeError", "parameter is not of type 'Node'");
    if (is_ancestor(c, parent)) js_throw_err("HierarchyRequestError", "The new child element contains the parent.");
    if (D(c)->type == 11) {                              /* кусок: переносим его детей */
        while (D(c)->first) insert_before(parent, D(c)->first, ref);
        return;
    }
    detach(c);
    struct del *p = D(parent), *d = D(c);
    d->parent = parent;
    if (ref && D(ref)->parent == parent) {
        d->next = ref; d->prev = D(ref)->prev;
        if (D(ref)->prev) D(D(ref)->prev)->next = c; else p->first = c;
        D(ref)->prev = c;
    } else {
        d->prev = p->last; d->next = 0;
        if (p->last) D(p->last)->next = c; else p->first = c;
        p->last = c;
    }
    js_dom_changed = 1;
    if (mut_on) mut(0, parent, c, 0, d->prev, d->next, 0, js_null);
    if (d->tag == T_script && doc_connected(c)) script_inserted(c);
}
static void append(struct jobj *p, struct jobj *c) { insert_before(p, c, 0); }
static struct jobj *tmpl_content(struct jobj *o);
/* (4.1) element.attributes: getNamedItem / item, как у NamedNodeMap */
NATIVE(attrs_named) { UNUSED; if (self.t != JO) return js_null; struct jobj *r = self.u.o; struct jstr *k = js_tostr(ARG(0));
    for (u32 i = 0; i < r->alen; i++) { jv nm = js_get_c(r->a[i], "name"); if (nm.t == JS && nm.u.s->len == k->len && !memcmp(nm.u.s->d, k->d, k->len)) return r->a[i]; }
    return js_null; }
NATIVE(attrs_item) { UNUSED; if (self.t != JO) return js_null; struct jobj *r = self.u.o; int i = js_toint(ARG(0));
    return i >= 0 && (u32)i < r->alen ? r->a[i] : js_null; }

static struct jobj *text_node(const char *s, int n)
{
    struct jobj *t = node_new(3, 0);
    D(t)->text = js_str_new(s, n);
    return t;
}

/* ---------- сущности (&amp;) ---------- */
static int put_utf8(char *o, int c)
{
    if (c < 0x80) { o[0] = c; return 1; }
    if (c < 0x800) { o[0] = 0xC0 | c >> 6; o[1] = 0x80 | (c & 63); return 2; }
    if (c < 0x10000) { o[0] = 0xE0 | c >> 12; o[1] = 0x80 | (c >> 6 & 63); o[2] = 0x80 | (c & 63); return 3; }
    o[0] = 0xF0 | c >> 18; o[1] = 0x80 | (c >> 12 & 63); o[2] = 0x80 | (c >> 6 & 63); o[3] = 0x80 | (c & 63); return 4;
}
static const struct { const char *n; u16 c; } ents[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xA0 }, { "copy", 0xA9 },
    { "reg", 0xAE }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "hellip", 0x2026 },
    { "times", 0xD7 }, { "bull", 0x2022 }, { "middot", 0xB7 }, { "deg", 0xB0 }, { "euro", 0x20AC }, { "trade", 0x2122 },
    { "rsquo", 0x2019 }, { "lsquo", 0x2018 }, { "rdquo", 0x201D }, { "ldquo", 0x201C }, { "larr", 0x2190 }, { "rarr", 0x2192 },
    { "uarr", 0x2191 }, { "darr", 0x2193 }, { "hearts", 0x2665 }, { "star", 0x2606 }, { "check", 0x2713 }, { "para", 0xB6 },
    { "sect", 0xA7 }, { "plusmn", 0xB1 }, { "divide", 0xF7 }, { "frac12", 0xBD }, { "pound", 0xA3 }, { "yen", 0xA5 },
    { "cent", 0xA2 }, { "zwj", 0x200D }, { "zwnj", 0x200C }, { "shy", 0xAD }, { "iexcl", 0xA1 }, { "iquest", 0xBF }, { 0, 0 } };
static struct jstr *decode(const char *s, int n)
{
    if (!memchr_(s, '&', n)) return js_str_new(s, n);
    char *b = (char *)((struct gch *)js_alloc(sizeof(struct gch) + n + 8, G_RAW) + 1);
    int k = 0;
    for (int i = 0; i < n; ) {
        if (s[i] == '&') {
            int c = -1, j = i + 1;
            if (j < n && s[j] == '#') {
                j++; int v = 0, hex = j < n && (s[j] | 32) == 'x';
                if (hex) j++;
                int st = j;
                while (j < n && j - st < 7) {
                    int ch = s[j], d = ch >= '0' && ch <= '9' ? ch - '0' : hex && (ch | 32) >= 'a' && (ch | 32) <= 'f' ? (ch | 32) - 'a' + 10 : -1;
                    if (d < 0) break;
                    v = v * (hex ? 16 : 10) + d; j++;
                }
                if (j > st) { c = v > 0x10FFFF || v == 0 ? 0xFFFD : v; if (j < n && s[j] == ';') j++; }
            } else {
                int st = j;
                while (j < n && j - st < 8 && ((s[j] | 32) >= 'a' && (s[j] | 32) <= 'z' || (s[j] >= '0' && s[j] <= '9'))) j++;
                for (int e = 0; ents[e].n; e++)
                    if ((int)strlen(ents[e].n) == j - st && !memcmp(ents[e].n, s + st, j - st)) { c = ents[e].c; break; }
                if (c >= 0 && j < n && s[j] == ';') j++;
            }
            if (c >= 0 && k + 4 <= n + 4) { k += put_utf8(b + k, c); i = j; continue; }
        }
        b[k++] = s[i++];
    }
    return js_str_new(b, k);
}

/* ---------- разбор HTML ---------- */
static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int name_ch(int c) { return c > ' ' && c != '>' && c != '/' && c != '=' && c != '"' && c != '\''; }
static int ieq(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (lc(a[i]) != lc(b[i])) return 0; return 1; }
static struct jstr *lower_atom(const char *s, int n)
{
    char b[64];
    if (n > 63) n = 63;
    for (int i = 0; i < n; i++) b[i] = lc(s[i]);
    return js_str_perm(b, n);
}
static int in_list(struct jstr *t, const char *list)       /* " br img " */
{
    const char *p = list;
    while (*p) {
        while (*p == ' ') p++;
        const char *s = p;
        while (*p && *p != ' ') p++;
        if (p - s == t->len && !memcmp(s, t->d, t->len)) return 1;
    }
    return 0;
}
static const char *VOIDS = "br img input meta link hr area base col embed source track wbr param keygen";
static const char *RAWS = "script style textarea title xmp noscript template";
static const char *CLOSE_P = "p div ul ol table h1 h2 h3 h4 h5 h6 pre form section article header footer nav aside blockquote dl hr main figure fieldset address details menu";

static struct jobj *find_open(struct jobj *cur, struct jobj *root, struct jstr *t, const char *stop)
{
    for (struct jobj *o = cur; o && o != root; o = D(o)->parent) {
        if (D(o)->tag == t) return o;
        if (stop && D(o)->tag && in_list(D(o)->tag, stop)) return 0;
    }
    return 0;
}

static void html_parse(const char *s, int n, struct jobj *root)
{
    struct jobj *cur = root;
    int i = 0, guard = 0;
    while (i < n && guard++ < 2000000) {
        if (s[i] != '<' || i + 1 >= n || !(s[i + 1] == '/' || s[i + 1] == '!' || s[i + 1] == '?' || (s[i + 1] | 32) >= 'a' && (s[i + 1] | 32) <= 'z')) {
            int st = i;
            i++;
            while (i < n && !(s[i] == '<' && i + 1 < n && (s[i + 1] == '/' || s[i + 1] == '!' || s[i + 1] == '?' || ((s[i + 1] | 32) >= 'a' && (s[i + 1] | 32) <= 'z')))) i++;
            struct jobj *t = node_new(3, 0);
            D(t)->text = decode(s + st, i - st);
            append(cur, t);
            continue;
        }
        if (s[i + 1] == '!' && i + 3 < n && s[i + 2] == '-' && s[i + 3] == '-') {
            int j = i + 4;
            while (j + 2 < n && !(s[j] == '-' && s[j + 1] == '-' && s[j + 2] == '>')) j++;
            struct jobj *c = node_new(8, 0);
            D(c)->text = js_str_new(s + i + 4, (j < n ? j : n) - i - 4);
            append(cur, c);
            i = j + 3;
            continue;
        }
        if (s[i + 1] == '!' || s[i + 1] == '?') { while (i < n && s[i] != '>') i++; i++; continue; }
        if (s[i + 1] == '/') {
            int j = i + 2, st = j;
            while (j < n && name_ch(s[j])) j++;
            struct jstr *t = lower_atom(s + st, j - st);
            while (j < n && s[j] != '>') j++;
            i = j + 1;
            struct jobj *o = find_open(cur, root, t, 0);
            if (o) cur = D(o)->parent;
            continue;
        }
        int j = i + 1, st = j;
        while (j < n && name_ch(s[j])) j++;
        struct jstr *t = lower_atom(s + st, j - st);
        struct jobj *el = node_new(1, t);
        int self_close = 0;
        for (;;) {                                       /* атрибуты */
            while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r' || s[j] == '/')) { if (s[j] == '/' && j + 1 < n && s[j + 1] == '>') self_close = 1; j++; }
            if (j >= n || s[j] == '>') break;
            int as = j;
            while (j < n && name_ch(s[j])) j++;
            if (j == as) { j++; continue; }
            struct jstr *an = lower_atom(s + as, j - as);
            while (j < n && (s[j] == ' ' || s[j] == '\n' || s[j] == '\t' || s[j] == '\r')) j++;
            struct jstr *av = js_atom_c("");
            if (j < n && s[j] == '=') {
                j++;
                while (j < n && (s[j] == ' ' || s[j] == '\n' || s[j] == '\t')) j++;
                if (j < n && (s[j] == '"' || s[j] == '\'')) {
                    char q = s[j++]; int vs = j;
                    while (j < n && s[j] != q) j++;
                    av = decode(s + vs, j - vs);
                    j++;
                } else {
                    int vs = j;
                    while (j < n && s[j] > ' ' && s[j] != '>') j++;
                    av = decode(s + vs, j - vs);
                }
            }
            if (!js_own(D(el)->attrs, an)) js_def(D(el)->attrs, an, jstrv(av), 0);
        }
        i = j + 1;
        /* неявные закрытия */
        if (in_list(t, CLOSE_P)) { struct jobj *p = find_open(cur, root, T_p, "div section article td th li body"); if (p) cur = D(p)->parent; }
        if (t == T_li) { struct jobj *p = find_open(cur, root, T_li, "ul ol"); if (p) cur = D(p)->parent; }
        if (t == T_option) { struct jobj *p = find_open(cur, root, T_option, "select"); if (p) cur = D(p)->parent; }
        if (t == T_tr) { struct jobj *p = find_open(cur, root, T_tr, "table"); if (p) cur = D(p)->parent; }
        if (t == T_td || t == T_th) { struct jobj *p = find_open(cur, root, T_td, "tr table"); if (!p) p = find_open(cur, root, T_th, "tr table"); if (p) cur = D(p)->parent; }
        if ((t->len == 2 && (t->d[0] == 'd') && (t->d[1] == 't' || t->d[1] == 'd'))) {
            struct jobj *p = find_open(cur, root, js_atom_c("dd"), "dl"); if (!p) p = find_open(cur, root, js_atom_c("dt"), "dl");
            if (p) cur = D(p)->parent;
        }
        D(el)->parent = 0;
        {   /* без запуска скриптов при разборе */
            struct del *p = D(cur), *d = D(el);
            d->parent = cur; d->prev = p->last;
            if (p->last) D(p->last)->next = el; else p->first = el;
            p->last = el;
        }
        if (self_close || in_list(t, VOIDS)) continue;
        if (in_list(t, RAWS)) {
            int k = i;
            while (k < n && !(s[k] == '<' && k + 1 < n && s[k + 1] == '/' && k + 2 + t->len <= n && ieq(s + k + 2, t->d, t->len))) k++;
            if (k > i) {
                struct jobj *tx = node_new(3, 0);
                D(tx)->text = (t == T_textarea || t == T_title) ? decode(s + i, k - i) : js_str_new(s + i, k - i);
                struct del *p = D(el), *d = D(tx);
                d->parent = el; p->first = p->last = tx;
            }
            while (k < n && s[k] != '>') k++;
            i = k + 1;
            continue;
        }
        cur = el;
    }
    js_dom_changed = 1;
}

/* ---------- обход ---------- */
static struct jobj *next_in(struct jobj *o, struct jobj *root)   /* следующий узел по порядку внутри root */
{
    if (D(o)->first) return D(o)->first;
    while (o && o != root) {
        if (D(o)->next) return D(o)->next;
        o = D(o)->parent;
    }
    return 0;
}
static struct jobj *find_tag(struct jobj *root, struct jstr *t)
{
    for (struct jobj *o = root; o; o = next_in(o, root)) if (D(o)->type == 1 && D(o)->tag == t) return o;
    return 0;
}
static void text_of(struct jobj *o, struct jobj *acc, int inner)   /* acc: массив кусков */
{
    JS_SP_CHECK();
    struct del *d = D(o);
    if (d->type == 3) { js_arr_push(acc, jstrv(d->text)); return; }
    if (d->type == 8) return;
    if (inner && (d->tag == T_script || d->tag == T_style)) return;
    for (struct jobj *c = d->first; c; c = D(c)->next) text_of(c, acc, inner);
}
static struct jstr *joined(struct jobj *acc)
{
    int total = 0;
    for (int i = 0; i < acc->alen; i++) total += acc->a[i].u.s->len;
    struct jstr *r = js_alloc(sizeof(struct jstr) + total + 1, G_STR);
    r->len = total; r->ascii = 1;
    int k = 0;
    for (int i = 0; i < acc->alen; i++) { struct jstr *s = acc->a[i].u.s; memcpy(r->d + k, s->d, s->len); k += s->len; if (!s->ascii) r->ascii = 0; }
    r->d[k] = 0;
    return r;
}
static struct jstr *text_content(struct jobj *o, int inner) { struct jobj *acc = js_arr_new(0); text_of(o, acc, inner); return joined(acc); }
static void remove_children(struct jobj *o) { while (D(o)->first) detach(D(o)->first); }

/* ---------- сборка HTML ---------- */
struct sbuf { struct jobj *acc; };
static char *dbuf; static int dlen, dmax;                /* (4.1) страница для показа — сразу в буфер, без 130 тыс. кусков-строк в куче */
static void out_s(struct jobj *acc, const char *s, int n)
{
    if (n <= 0) return;
    if (dbuf) { if (dlen + n > dmax - 1) n = dmax - 1 - dlen; if (n > 0) { memcpy(dbuf + dlen, s, n); dlen += n; } return; }
    js_arr_push(acc, jstrv(js_str_new(s, n)));
}
static void out_c(struct jobj *acc, const char *s) { out_s(acc, s, strlen(s)); }
static void out_esc(struct jobj *acc, struct jstr *s, int attr)
{
    int st = 0;
    for (int i = 0; i < s->len; i++) {
        u8 c = s->d[i];
        const char *rep = c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : attr && c == '"' ? "&quot;" : 0;
        if (c == 0xC2 && i + 1 < s->len && (u8)s->d[i + 1] == 0xA0) { out_s(acc, s->d + st, i - st); out_c(acc, "&nbsp;"); i++; st = i + 1; continue; }
        if (!rep) continue;
        out_s(acc, s->d + st, i - st); out_c(acc, rep); st = i + 1;
    }
    out_s(acc, s->d + st, s->len - st);
}
static struct jstr *style_text(struct jobj *st);
static int has_click(struct jobj *o);
static struct jobj *rjs_tab;                             /* номер в onclick="rjs(N)" -> элемент */
static int ser_mark, deleg;                              /* собираем страницу для показа; есть общий слушатель щелчков */

static int el_checked(struct jobj *o)
{
    struct del *d = D(o);
    if (d->checked >= 0) return d->checked;
    return attr_get(o, d->tag == T_option ? T_selected : T_checked) != 0;
}
static struct jstr *el_value(struct jobj *o)
{
    struct del *d = D(o);
    if (d->val) return d->val;
    if (d->tag == T_textarea) return text_content(o, 0);
    if (d->tag == T_select) {
        struct jobj *first = 0;
        for (struct jobj *c = o; c; c = next_in(c, o)) if (is_tag(c, T_option)) {
            if (!first) first = c;
            if (el_checked(c)) { first = c; break; }
        }
        if (!first) return js_atom_c("");
        struct jstr *v = attr_get(first, T_value);
        return v ? v : text_content(first, 1);
    }
    struct jstr *v = attr_get(o, T_value);
    return v ? v : js_atom_c(d->tag == T_input ? "" : "");
}

static void ser(struct jobj *acc, struct jobj *o, int depth)
{
    struct del *d = D(o);
    if (depth > 400) return;
    if (d->type == 3) {
        struct jobj *p = d->parent;
        if (p && (D(p)->tag == T_script || D(p)->tag == T_style)) out_s(acc, d->text->d, d->text->len);
        else out_esc(acc, d->text, 0);
        return;
    }
    if (d->type == 8) { if (!ser_mark) { out_c(acc, "<!--"); out_s(acc, d->text->d, d->text->len); out_c(acc, "-->"); } return; }
    if (d->type == 9 || d->type == 11) { for (struct jobj *c = d->first; c; c = D(c)->next) ser(acc, c, depth + 1); return; }
    if (ser_mark && (d->tag == T_script || d->tag == T_noscript || d->tag == T_template)) return;
    out_c(acc, "<"); out_s(acc, d->tag->d, d->tag->len);
    int mark = ser_mark && rjs_tab && has_click(o);
    int is_input = d->tag == T_input, is_opt = d->tag == T_option;
    for (int i = 0; i < d->attrs->np; i++) {
        struct jstr *k = d->attrs->p[i].k;
        if (k == T_style_a && d->style) continue;
        if (is_input && (k == T_value || k == T_checked)) continue;
        if (is_opt && k == T_selected) continue;
        if (mark && k == T_onclick) continue;
        out_c(acc, " "); out_s(acc, k->d, k->len);
        out_c(acc, "=\""); out_esc(acc, js_tostr(d->attrs->p[i].v), 1); out_c(acc, "\"");
    }
    if (d->style) { struct jstr *s = style_text(d->style); if (s->len) { out_c(acc, " style=\""); out_esc(acc, s, 1); out_c(acc, "\""); } }
    if (is_input) {
        struct jstr *v = el_value(o);
        if (v->len || d->val) { out_c(acc, " value=\""); out_esc(acc, v, 1); out_c(acc, "\""); }
        if (el_checked(o)) out_c(acc, " checked");
    }
    if (is_opt && el_checked(o)) out_c(acc, " selected");
    if (ser_mark && (is_input || d->tag == T_textarea || d->tag == T_select || d->tag == T_button) && !attr_c(o, "name")) {
        char b[24]; ksprintf(b, " name=\"rjs_f%d\"", rjs_tab->alen);
        out_c(acc, b);
        js_arr_push(rjs_tab, jobjv(o));
    }
    if (mark) {
        char b[24]; ksprintf(b, " onclick=\"rjs(%d)\"", rjs_tab->alen);
        out_c(acc, b);
        js_arr_push(rjs_tab, jobjv(o));
    }
    out_c(acc, ">");
    if (in_list(d->tag, VOIDS)) return;
    if (d->tag == T_textarea) out_esc(acc, el_value(o), 0);
    else for (struct jobj *c = d->first; c; c = D(c)->next) ser(acc, c, depth + 1);
    out_c(acc, "</"); out_s(acc, d->tag->d, d->tag->len); out_c(acc, ">");
}
static struct jstr *serialize(struct jobj *o, int inner)
{
    struct jobj *acc = js_arr_new(0);
    int saved = ser_mark; ser_mark = 0;
    if (inner) { for (struct jobj *c = D(o)->first; c; c = D(c)->next) ser(acc, c, 0); }
    else ser(acc, o, 0);
    ser_mark = saved;
    return joined(acc);
}

/* ---------- style ---------- */
static struct jstr *css_name(struct jstr *k)              /* backgroundColor -> background-color */
{
    char b[80]; int n = 0;
    for (int i = 0; i < k->len && n < 76; i++) {
        char c = k->d[i];
        if (c >= 'A' && c <= 'Z') { b[n++] = '-'; b[n++] = c + 32; } else b[n++] = c;
    }
    if (n > 4 && !memcmp(b, "css-", 4)) { memmove(b, b + 3, n - 3); n -= 3; }
    return js_str_perm(b, n);
}
static struct jobj *style_of(struct jobj *el)
{
    struct del *d = D(el);
    if (d->style) return d->style;
    struct jobj *st = node_new(100, 0);
    st->proto = P_Style;
    D(st)->parent = el;
    D(st)->attrs = js_obj_new(0, C_OBJ);
    struct jstr *s = attr_get(el, T_style_a);
    if (s) {                                             /* "a: b; c: d" */
        int i = 0;
        while (i < s->len) {
            while (i < s->len && (s->d[i] == ' ' || s->d[i] == ';' || s->d[i] == '\n')) i++;
            int ks = i;
            while (i < s->len && s->d[i] != ':' && s->d[i] != ';') i++;
            if (i >= s->len || s->d[i] != ':') break;
            int ke = i++;
            while (ke > ks && s->d[ke - 1] == ' ') ke--;
            while (i < s->len && s->d[i] == ' ') i++;
            int vs = i, par = 0;
            while (i < s->len && (s->d[i] != ';' || par)) { if (s->d[i] == '(') par++; if (s->d[i] == ')') par--; i++; }
            int ve = i;
            while (ve > vs && s->d[ve - 1] == ' ') ve--;
            js_def(D(st)->attrs, lower_atom(s->d + ks, ke - ks), jstrv(js_str_new(s->d + vs, ve - vs)), 0);
        }
    }
    d->style = st;
    return st;
}
static struct jstr *style_text(struct jobj *st)
{
    char *sb = dbuf; dbuf = 0;                           /* (4.4) при сборке страницы out_s писал прямо в неё: style="" терялся */
    struct jobj *acc = js_arr_new(0);
    struct jobj *m = D(st)->attrs;
    for (int i = 0; i < m->np; i++) {
        struct jstr *v = js_tostr(m->p[i].v);
        if (!v->len) continue;
        if (acc->alen) out_c(acc, " ");
        out_s(acc, m->p[i].k->d, m->p[i].k->len); out_c(acc, ": "); out_s(acc, v->d, v->len); out_c(acc, ";");
    }
    dbuf = sb;
    return joined(acc);
}
NATIVE(st_setprop) { UNUSED; struct jobj *st = self.u.o; js_def(D(st)->attrs, js_atom(js_tostr(ARG(0))), jstrv(js_tostr(ARG(1))), 0); js_dom_changed = 1; return js_undef; }
NATIVE(st_getprop) { UNUSED; struct jprop *p = js_own(D(self.u.o)->attrs, js_atom(js_tostr(ARG(0)))); return p ? p->v : jstrv(js_atom_c("")); }
NATIVE(st_remprop) { UNUSED; js_del(D(self.u.o)->attrs, js_atom(js_tostr(ARG(0)))); js_dom_changed = 1; return js_undef; }

/* ---------- classList ---------- */
static struct jobj *class_words(struct jobj *el)
{
    struct jobj *r = js_arr_new(0);
    struct jstr *c = attr_get(el, T_class);
    if (!c) return r;
    int i = 0;
    while (i < c->len) {
        while (i < c->len && (c->d[i] == ' ' || c->d[i] == '\t' || c->d[i] == '\n')) i++;
        int st = i;
        while (i < c->len && c->d[i] != ' ' && c->d[i] != '\t' && c->d[i] != '\n') i++;
        if (i > st) js_arr_push(r, jstrv(js_str_perm(c->d + st, i - st)));
    }
    return r;
}
static int has_class(struct jobj *el, struct jstr *w)
{
    struct jstr *c = attr_get(el, T_class);
    if (!c) return 0;
    for (int i = 0; i + w->len <= c->len; i++)
        if ((i == 0 || c->d[i - 1] == ' ' || c->d[i - 1] == '\t' || c->d[i - 1] == '\n') && !memcmp(c->d + i, w->d, w->len) &&
            (i + w->len == c->len || c->d[i + w->len] == ' ' || c->d[i + w->len] == '\t' || c->d[i + w->len] == '\n')) return 1;
    return 0;
}
static void class_write(struct jobj *el, struct jobj *words)
{
    struct jobj *acc = js_arr_new(0);
    for (int i = 0; i < words->alen; i++) { if (i) out_c(acc, " "); out_s(acc, words->a[i].u.s->d, words->a[i].u.s->len); }
    attr_set(el, T_class, joined(acc));
}
static struct jobj *cl_el(jv self) { if (self.t != JO || self.u.o->cls != C_EL || D(self.u.o)->type != 101) js_throw_err("TypeError", "Illegal invocation"); return D(self.u.o)->parent; }
static void cl_change(struct jobj *el, struct jstr *w, int mode)    /* 1 добавить, 0 убрать */
{
    w = js_atom(w);
    struct jobj *ws = class_words(el);
    int at = -1;
    for (int i = 0; i < ws->alen; i++) if (js_atom(ws->a[i].u.s) == w) at = i;
    if (mode && at < 0) { js_arr_push(ws, jstrv(w)); class_write(el, ws); }
    if (!mode && at >= 0) { memmove(ws->a + at, ws->a + at + 1, (ws->alen - at - 1) * sizeof(jv)); ws->alen--; class_write(el, ws); }
}
NATIVE(cl_add) { UNUSED; struct jobj *el = cl_el(self); for (int i = 0; i < n; i++) cl_change(el, js_tostr(a[i]), 1); return js_undef; }
NATIVE(cl_remove) { UNUSED; struct jobj *el = cl_el(self); for (int i = 0; i < n; i++) cl_change(el, js_tostr(a[i]), 0); return js_undef; }
NATIVE(cl_contains) { UNUSED; return jbool(has_class(cl_el(self), js_tostr(ARG(0)))); }
NATIVE(cl_toggle)
{
    UNUSED; struct jobj *el = cl_el(self); struct jstr *w = js_tostr(ARG(0));
    int on = n > 1 ? js_truthy(a[1]) : !has_class(el, w);
    cl_change(el, w, on);
    return jbool(on);
}
NATIVE(cl_replace) { UNUSED; struct jobj *el = cl_el(self); if (!has_class(el, js_tostr(ARG(0)))) return js_false; cl_change(el, js_tostr(ARG(0)), 0); cl_change(el, js_tostr(ARG(1)), 1); return js_true; }
NATIVE(cl_item) { UNUSED; struct jobj *ws = class_words(cl_el(self)); int i = js_toint(ARG(0)); return i >= 0 && i < ws->alen ? ws->a[i] : js_null; }
NATIVE(cl_tostr) { UNUSED; struct jstr *c = attr_get(cl_el(self), T_class); return jstrv(c ? c : js_atom_c("")); }
NATIVE(cl_foreach) { UNUSED; struct jobj *ws = class_words(cl_el(self)); for (int i = 0; i < ws->alen; i++) { jv x[2] = { ws->a[i], jnum(i) }; js_call(ARG(0), js_undef, x, 2); } return js_undef; }
NATIVE(cl_iter) { UNUSED; return jobjv(class_words(cl_el(self))); }

/* ---------- селекторы ---------- */
struct sel { const char *s, *e; };
static int sel_simple(struct jobj *o, const char **pp, const char *e);
static int match_compound(struct jobj *o, const char *s, const char *e)  /* "div.a#b[x]" */
{
    if (!o || o->cls != C_EL || D(o)->type != 1) return 0;
    const char *p = s;
    while (p < e) if (!sel_simple(o, &p, e)) return 0;
    return 1;
}
static int is_ident(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || (u8)c >= 0x80 || c == '\\'; }
static struct jstr *ident(const char **pp, const char *e)
{
    const char *p = *pp; char b[128]; int n = 0;
    while (p < e && is_ident(*p) && n < 127) { if (*p == '\\' && p + 1 < e) p++; b[n++] = *p++; }
    *pp = p;
    return js_str_new(b, n);
}
static int elem_index(struct jobj *o, int from_end, int same_type)
{
    int k = 1;
    for (struct jobj *c = from_end ? D(o)->next : D(o)->prev; c; c = from_end ? D(c)->next : D(c)->prev)
        if (D(c)->type == 1 && (!same_type || D(c)->tag == D(o)->tag)) k++;
    return k;
}
static int nth_ok(const char *s, const char *e, int k)       /* "2n+1", "odd", "3" */
{
    while (s < e && *s == ' ') s++;
    while (e > s && e[-1] == ' ') e--;
    if (e - s == 3 && !memcmp(s, "odd", 3)) return k % 2 == 1;
    if (e - s == 4 && !memcmp(s, "even", 4)) return k % 2 == 0;
    int A = 0, B = 0, sign = 1, num = 0, has = 0;
    const char *p = s;
    if (p < e && *p == '-') { sign = -1; p++; } else if (p < e && *p == '+') p++;
    while (p < e && *p >= '0' && *p <= '9') { num = num * 10 + *p++ - '0'; has = 1; }
    if (p < e && *p == 'n') {
        A = sign * (has ? num : 1); p++;
        while (p < e && *p == ' ') p++;
        int bs = 1;
        if (p < e && (*p == '+' || *p == '-')) { bs = *p == '-' ? -1 : 1; p++; }
        while (p < e && *p == ' ') p++;
        while (p < e && *p >= '0' && *p <= '9') B = B * 10 + *p++ - '0';
        B *= bs;
    } else B = sign * num;
    if (!A) return k == B;
    return (k - B) % A == 0 && (k - B) / A >= 0;
}
static int match_list(struct jobj *o, const char *s, const char *e);
static int sel_simple(struct jobj *o, const char **pp, const char *e)
{
    const char *p = *pp;
    struct del *d = D(o);
    if (*p == '*') { *pp = p + 1; return 1; }
    if (*p == '#') { p++; struct jstr *id = ident(&p, e); *pp = p; struct jstr *v = attr_get(o, T_id); return v && js_str_eq(v, id); }
    if (*p == '.') { p++; struct jstr *c = ident(&p, e); *pp = p; return has_class(o, c); }
    if (*p == '[') {
        p++;
        while (p < e && *p == ' ') p++;
        struct jstr *an = ident(&p, e);
        char b[64]; int bl = an->len > 63 ? 63 : an->len;
        for (int i = 0; i < bl; i++) b[i] = lc(an->d[i]);
        struct jstr *v = attr_get(o, js_str_new(b, bl));
        while (p < e && *p == ' ') p++;
        int op = 0;
        if (p < e && *p != ']') { op = *p == '=' ? '=' : *p; p += *p == '=' ? 1 : 2; }
        struct jstr *want = 0;
        if (op) {
            while (p < e && *p == ' ') p++;
            if (p < e && (*p == '"' || *p == '\'')) { char q = *p++; const char *st = p; while (p < e && *p != q) p++; want = js_str_new(st, p - st); p++; }
            else want = ident(&p, e);
            while (p < e && *p != ']') p++;
        }
        if (p < e) p++;
        *pp = p;
        if (!v) return 0;
        if (!op) return 1;
        int vl = v->len, wl = want->len;
        switch (op) {
        case '=': return js_str_eq(v, want);
        case '^': return vl >= wl && !memcmp(v->d, want->d, wl);
        case '$': return vl >= wl && !memcmp(v->d + vl - wl, want->d, wl);
        case '*': for (int i = 0; i + wl <= vl; i++) if (!memcmp(v->d + i, want->d, wl)) return 1; return 0;
        case '~': {
            for (int i = 0; i + wl <= vl; i++)
                if ((i == 0 || v->d[i - 1] == ' ') && !memcmp(v->d + i, want->d, wl) && (i + wl == vl || v->d[i + wl] == ' ')) return 1;
            return 0;
        }
        case '|': return js_str_eq(v, want) || (vl > wl && !memcmp(v->d, want->d, wl) && v->d[wl] == '-');
        }
        return 0;
    }
    if (*p == ':') {
        p++;
        if (p < e && *p == ':') p++;
        struct jstr *ps = ident(&p, e);
        const char *as = 0, *ae = 0;
        if (p < e && *p == '(') {
            int dep = 1; as = ++p;
            while (p < e && dep) { if (*p == '(') dep++; if (*p == ')') dep--; p++; }
            ae = p - 1;
        }
        *pp = p;
        const char *nm = ps->d;
        if (!strcmp(nm, "not")) return as && !match_list(o, as, ae);
        if (!strcmp(nm, "is") || !strcmp(nm, "where") || !strcmp(nm, "matches")) return as && match_list(o, as, ae);
        if (!strcmp(nm, "has")) { if (!as) return 0; for (struct jobj *c = d->first; c; c = next_in(c, o)) if (match_list(c, as, ae)) return 1; return 0; }
        if (!strcmp(nm, "first-child")) return elem_index(o, 0, 0) == 1;
        if (!strcmp(nm, "last-child")) return elem_index(o, 1, 0) == 1;
        if (!strcmp(nm, "only-child")) return elem_index(o, 0, 0) == 1 && elem_index(o, 1, 0) == 1;
        if (!strcmp(nm, "first-of-type")) return elem_index(o, 0, 1) == 1;
        if (!strcmp(nm, "last-of-type")) return elem_index(o, 1, 1) == 1;
        if (!strcmp(nm, "nth-child")) return as && nth_ok(as, ae, elem_index(o, 0, 0));
        if (!strcmp(nm, "nth-last-child")) return as && nth_ok(as, ae, elem_index(o, 1, 0));
        if (!strcmp(nm, "nth-of-type")) return as && nth_ok(as, ae, elem_index(o, 0, 1));
        if (!strcmp(nm, "checked")) return el_checked(o);
        if (!strcmp(nm, "disabled")) return attr_c(o, "disabled") != 0;
        if (!strcmp(nm, "enabled")) return attr_c(o, "disabled") == 0;
        if (!strcmp(nm, "empty")) return d->first == 0;
        if (!strcmp(nm, "root")) return d->parent == js_doc;
        if (!strcmp(nm, "scope")) return 1;
        return 0;                                        /* :hover, :focus и прочее — нет */
    }
    struct jstr *t = ident(&p, e);
    *pp = p;
    if (!t->len) { *pp = e; return 0; }
    return t->len == d->tag->len && ieq(t->d, d->tag->d, t->len);
}
/* сложный: "a b > c + d ~ e" — с конца */
static int match_complex(struct jobj *o, const char *s, const char *e)
{
    while (e > s && e[-1] == ' ') e--;
    const char *p = e;
    int dep = 0;
    while (p > s) {                                      /* начало последнего составного */
        char c = p[-1];
        if (c == ')' || c == ']') dep++;
        else if (c == '(' || c == '[') dep--;
        else if (!dep && (c == ' ' || c == '>' || c == '+' || c == '~')) break;
        p--;
    }
    if (!match_compound(o, p, e)) return 0;
    if (p == s) return 1;
    const char *q = p;
    while (q > s && q[-1] == ' ') q--;
    char comb = ' ';
    if (q > s && (q[-1] == '>' || q[-1] == '+' || q[-1] == '~')) { comb = q[-1]; q--; }
    while (q > s && q[-1] == ' ') q--;
    if (comb == '>') { struct jobj *par = D(o)->parent; return par && match_complex(par, s, q); }
    if (comb == '+') { struct jobj *x = D(o)->prev; while (x && D(x)->type != 1) x = D(x)->prev; return x && match_complex(x, s, q); }
    if (comb == '~') { for (struct jobj *x = D(o)->prev; x; x = D(x)->prev) if (D(x)->type == 1 && match_complex(x, s, q)) return 1; return 0; }
    for (struct jobj *x = D(o)->parent; x && D(x)->type == 1; x = D(x)->parent) if (match_complex(x, s, q)) return 1;
    return 0;
}
static int match_list(struct jobj *o, const char *s, const char *e)
{
    if (!o || o->cls != C_EL || D(o)->type != 1) return 0;
    while (s < e) {
        const char *p = s;
        int dep = 0;
        while (p < e && (dep || *p != ',')) { if (*p == '(' || *p == '[') dep++; if (*p == ')' || *p == ']') dep--; p++; }
        const char *a = s;
        while (a < p && *a == ' ') a++;
        if (a < p && match_complex(o, a, p)) return 1;
        s = p + 1;
    }
    return 0;
}
static int sel_ok(struct jstr *s) { return s->len > 0; }
static jv query(struct jobj *root, struct jstr *sel, int all)
{
    if (!sel_ok(sel)) js_throw_err("SyntaxError", "'' is not a valid selector");
    struct jobj *r = all ? js_arr_new(0) : 0;
    const char *s = sel->d, *e = s + sel->len;
    if (sel->len > 1 && s[0] == '#' && !memchr_(s + 1, ' ', sel->len - 1) && !memchr_(s + 1, '.', sel->len - 1) &&
        !memchr_(s + 1, '[', sel->len - 1) && !memchr_(s + 1, ':', sel->len - 1) && !memchr_(s + 1, ',', sel->len - 1) && !memchr_(s + 1, '>', sel->len - 1) && !all) {
        struct jstr *id = js_str_new(s + 1, sel->len - 1);   /* быстро: #id */
        for (struct jobj *o = D(root)->first; o; o = next_in(o, root)) if (D(o)->type == 1) { struct jstr *v = attr_get(o, T_id); if (v && js_str_eq(v, id)) return jobjv(o); }
        return js_null;
    }
    for (struct jobj *o = D(root)->first; o; o = next_in(o, root))
        if (match_list(o, s, e)) { if (!all) return jobjv(o); js_arr_push(r, jobjv(o)); }
    return all ? jobjv(r) : js_null;
}

/* ---------- события ---------- */
static struct jstr *A_type, *A_target, *A_currentTarget, *A_defaultPrevented, *A_stop, *A_bubbles, *A_on;
static jv make_event(struct jstr *type, int bubbles)
{
    struct jobj *ev = js_obj_new(P_Object, C_OBJ);
    jv E = js_get_c(jobjv(js_global), "Event");
    jv pr = js_callable(E) ? js_get_c(E, "prototype") : js_undef;
    if (pr.t == JO) ev->proto = pr.u.o;
    js_def(ev, A_type, jstrv(type), 0);
    js_def(ev, A_bubbles, jbool(bubbles), 0);
    js_def(ev, A_defaultPrevented, js_false, 0);
    js_def_c(ev, "timeStamp", jnum(timer_ticks() * 10), 0);
    js_def_c(ev, "isTrusted", js_true, 0);
    return jobjv(ev);
}
static jv on_handler(struct jobj *node, struct jstr *type)      /* el.onclick или атрибут onclick="..." */
{
    char b[64]; ksprintf(b, "on%s", type->d);
    struct jstr *k = js_atom_c(b);
    struct jprop *p = node ? js_own(node, k) : js_own(js_global, k);
    if (p && js_callable(p->v)) return p->v;
    if (node && D(node)->attrs) {
        struct jstr *code = attr_get(node, k);
        if (code && code->len) {
            char *src = js_ast_alloc(code->len + 1);
            memcpy(src, code->d, code->len);
            jv f = js_handler_fn(src, code->len);
            if (js_callable(f)) js_def(node, k, f, P_HIDE);
            return f;
        }
    }
    return js_undef;
}
static void fire_at(jv ev, struct jobj *ls_holder, jv cur, struct jobj *node, struct jstr *type)
{
    js_def(ev.u.o, A_currentTarget, cur, 0);
    jv h = on_handler(node, type);
    if (js_callable(h)) {
        jv r = js_call(h, cur, &ev, 1);
        if (r.t == JB && !r.u.b) js_def(ev.u.o, A_defaultPrevented, js_true, 0);
    }
    if (!ls_holder) return;
    struct jprop *p = js_own(ls_holder, type);
    if (!p || !jis_obj(p->v, C_ARR)) return;
    struct jobj *list = p->v.u.o;
    int cnt = list->alen;
    jv *copy = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + (cnt ? cnt : 1) * sizeof(jv), G_RAW) + 1);
    memcpy(copy, list->a, cnt * sizeof(jv));
    for (int i = 0; i + 1 < cnt; i += 2) {
        jv f = copy[i];
        if (copy[i + 1].t == JN && copy[i + 1].u.n == 1) {      /* once */
            for (int k = 0; k + 1 < list->alen; k += 2) if (list->a[k].t == JO && list->a[k].u.o == f.u.o) { memmove(list->a + k, list->a + k + 2, (list->alen - k - 2) * sizeof(jv)); list->alen -= 2; break; }
        }
        if (js_callable(f)) js_call(f, cur, &ev, 1);
        else if (f.t == JO) { jv he = js_get_c(f, "handleEvent"); if (js_callable(he)) js_call(he, f, &ev, 1); }
        jv st = js_get(ev, A_stop);
        if (st.t == JN && st.u.n == 2) break;
    }
}
/* событие type на узле; 1 — не отменено */
int js_dispatch(jv target, jv ev)
{
    struct jstr *type = js_atom(js_tostr(js_get(ev, A_type)));
    js_def(ev.u.o, A_target, target, 0);
    js_def_c(ev.u.o, "srcElement", target, 0);
    int bubbles = js_truthy(js_get(ev, A_bubbles));
    if (target.t == JO && target.u.o == js_global) { fire_at(ev, win_ls.u.o, target, 0, type); return !js_truthy(js_get(ev, A_defaultPrevented)); }
    if (target.t != JO || target.u.o->cls != C_EL || D(target.u.o)->type >= 100) {   /* (4.0) свой EventTarget (не узел) */
        struct jprop *p = target.t == JO ? js_own(target.u.o, js_atom_c("%ls")) : 0;
        if (p && p->v.t == JO) fire_at(ev, p->v.u.o, target, 0, type);
        return !js_truthy(js_get(ev, A_defaultPrevented));
    }
    struct jobj *path[256]; int np = 0;
    for (struct jobj *o = target.u.o; o && np < 255; o = D(o)->parent) path[np++] = o;
    for (int i = 0; i < np; i++) {
        struct jobj *o = path[i];
        fire_at(ev, D(o)->ls, jobjv(o), o, type);
        if (!bubbles || js_truthy(js_get(ev, A_stop))) break;
    }
    if (bubbles && !js_truthy(js_get(ev, A_stop)) && np && path[np - 1] == js_doc) fire_at(ev, win_ls.u.o, jobjv(js_global), 0, type);
    return !js_truthy(js_get(ev, A_defaultPrevented));
}
static void add_listener(struct jobj **holder, jv type, jv fn, jv opt)
{
    if (!js_callable(fn) && fn.t != JO) return;
    if (!*holder) *holder = js_obj_new(0, C_OBJ);
    struct jstr *t = js_atom(js_tostr(type));
    struct jprop *p = js_own(*holder, t);
    struct jobj *list;
    if (p && jis_obj(p->v, C_ARR)) list = p->v.u.o; else { list = js_arr_new(0); js_def(*holder, t, jobjv(list), 0); }
    for (int i = 0; i < list->alen; i += 2) if (list->a[i].t == JO && list->a[i].u.o == fn.u.o) return;
    int once = opt.t == JO && js_truthy(js_get_c(opt, "once"));
    js_arr_push(list, fn); js_arr_push(list, jnum(once));
    js_dom_changed = 1;                                  /* может появиться новая кнопка */
}
static void remove_listener(struct jobj *holder, jv type, jv fn)
{
    if (!holder || fn.t != JO) return;
    struct jprop *p = js_own(holder, js_atom(js_tostr(type)));
    if (!p || !jis_obj(p->v, C_ARR)) return;
    struct jobj *l = p->v.u.o;
    for (int i = 0; i + 1 < l->alen; i += 2) if (l->a[i].t == JO && l->a[i].u.o == fn.u.o) { memmove(l->a + i, l->a + i + 2, (l->alen - i - 2) * sizeof(jv)); l->alen -= 2; return; }
}
static int ls_has(struct jobj *holder, const char *t)
{
    if (!holder) return 0;
    struct jprop *p = js_own(holder, js_atom_c(t));
    return p && jis_obj(p->v, C_ARR) && p->v.u.o->alen;
}
static int clicky(struct jobj *o)
{
    struct del *d = D(o);
    if (ls_has(d->ls, "click") || ls_has(d->ls, "mousedown") || ls_has(d->ls, "mouseup") || ls_has(d->ls, "pointerdown") || ls_has(d->ls, "touchstart") || ls_has(d->ls, "pointerup")) return 1;
    struct jprop *p = js_own(o, js_atom_c("onclick"));
    if (p && js_callable(p->v)) return 1;
    return attr_get(o, T_onclick) != 0;
}
static int has_click(struct jobj *o)
{
    struct del *d = D(o);
    if (d->type != 1) return 0;
    if (d->tag == T_input || d->tag == T_select || d->tag == T_textarea) {
        struct jstr *ty = attr_c(o, "type");
        if (!ty || !(ty->len == 6 && !memcmp(ty->d, "button", 6)) && !(ty->len == 6 && !memcmp(ty->d, "submit", 6))) return 0;
    }
    if (d->tag == T_a) { struct jstr *h = attr_c(o, "href"); if (h && h->len > 1 && h->d[0] != '#' && !(h->len > 10 && !memcmp(h->d, "javascript", 10))) return 0; }
    if (clicky(o)) return 1;
    if (!deleg) return 0;
    /* общий слушатель выше: кнопки, ссылки и "листья" — тоже щёлкаются */
    int up = 0;
    for (struct jobj *x = d->parent; x; x = D(x)->parent) if (clicky(x)) { up = 1; break; }
    if (!up && !ls_has(D(js_doc)->ls, "click") && !ls_has(win_ls.u.o, "click")) return 0;
    if (d->tag == T_button || d->tag == T_a || d->tag == T_li || d->tag == T_td || d->tag == T_th || d->tag == T_img || d->tag == T_label) return 1;
    if (attr_c(o, "role") || attr_c(o, "data-action") || attr_c(o, "data-id")) return 1;
    for (struct jobj *c = d->first; c; c = D(c)->next) if (D(c)->type == 1) return 0;
    return d->first != 0;                                /* лист с текстом */
}

/* ---------- свойства элементов ---------- */
static jv kids(struct jobj *o, int elems)
{
    struct jobj *r = js_arr_new(0);
    for (struct jobj *c = D(o)->first; c; c = D(c)->next) if (!elems || D(c)->type == 1) js_arr_push(r, jobjv(c));
    return jobjv(r);
}
static jv sib(struct jobj *o, int next, int elems)
{
    for (struct jobj *c = next ? D(o)->next : D(o)->prev; c; c = next ? D(c)->next : D(c)->prev) if (!elems || D(c)->type == 1) return jobjv(c);
    return js_null;
}
static jv first_el(struct jobj *o, int last)
{
    for (struct jobj *c = last ? D(o)->last : D(o)->first; c; c = last ? D(c)->prev : D(c)->next) if (D(c)->type == 1) return jobjv(c);
    return js_null;
}
static jv objv_or_null(struct jobj *o) { return o ? jobjv(o) : js_null; }
static struct jstr *upper_tag(struct jstr *t)
{
    char b[64]; int n = t->len > 63 ? 63 : t->len;
    for (int i = 0; i < n; i++) b[i] = t->d[i] >= 'a' && t->d[i] <= 'z' ? t->d[i] - 32 : t->d[i];
    return js_str_new(b, n);
}
static jv attr_or(struct jobj *o, const char *name, const char *dflt)
{
    struct jstr *v = attr_c(o, name);
    return jstrv(v ? v : js_atom_c(dflt));
}
extern const char *js_page_url(void);
static jv abs_url(struct jobj *o, const char *name)
{
    struct jstr *v = attr_c(o, name);
    if (!v) return jstrv(js_atom_c(""));
    extern struct jstr *js_resolve(struct jstr *rel);
    return jstrv(js_resolve(v));
}
static void set_text(struct jobj *o, jv v)
{
    remove_children(o);
    struct jstr *s = v.t == JNULL ? js_atom_c("") : js_tostr(v);
    if (s->len) { struct jobj *t = node_new(3, 0); D(t)->text = s; append(o, t); }
    js_dom_changed = 1;
}
static void set_html(struct jobj *o, struct jstr *s)
{
    remove_children(o);
    html_parse(s->d, s->len, o);
    js_dom_changed = 1;
}
static jv collect(struct jobj *root, struct jstr *tag)
{
    struct jobj *r = js_arr_new(0);
    for (struct jobj *o = D(root)->first; o; o = next_in(o, root)) if (D(o)->type == 1 && (!tag || D(o)->tag == tag)) js_arr_push(r, jobjv(o));
    return jobjv(r);
}
extern struct jstr *js_cookie;
static jv form_of(struct jobj *o) { for (struct jobj *x = D(o)->parent; x; x = D(x)->parent) if (is_tag(x, T_form)) return jobjv(x); return js_null; }

int js_el_get(struct jobj *o, struct jstr *k, jv *out)
{
    struct del *d = D(o);
    int direct = el_direct; el_direct = 0;
    if (d->type < 100 && !direct && P_Node) return 0;    /* (4.0) узлы: через геттеры прототипов (их можно подменить) */
    if (d->type == 100) {                                /* style */
        if (k == katoms[K_cssText]) { *out = jstrv(style_text(o)); return 1; }
        if (js_own(o, k) || k->d[0] == '%') return 0;
        if (js_has(jobjv(P_Style), k)) return 0;
        struct jprop *p = js_own(d->attrs, css_name(k));
        *out = p ? p->v : jstrv(js_atom_c(""));
        return 1;
    }
    if (d->type == 101) {
        if (k == katoms[K_length]) { *out = jnum(class_words(d->parent)->alen); return 1; }
        if (k == katoms[K_value]) { struct jstr *c = attr_get(d->parent, T_class); *out = jstrv(c ? c : js_atom_c("")); return 1; }
        int i = js_index_of(k);
        if (i >= 0) { struct jobj *w = class_words(d->parent); *out = i < w->alen ? w->a[i] : js_undef; return 1; }
        return 0;
    }
    if (d->type == 102) {                                /* dataset: fooBar -> data-foo-bar */
        if (k->d[0] == '%' || js_own(o, k)) return 0;
        struct jstr *cn = css_name(k);
        char b[90]; ksprintf(b, "data-%s", cn->d);
        struct jstr *v = attr_c(d->parent, b);
        *out = v ? jstrv(v) : js_undef;
        return 1;
    }
    int id = kid(k);
    if (!id) {
        int i = js_index_of(k);                          /* form.elements[0], select[0] */
        (void)i;
        return 0;
    }
    if (js_own(o, k)) return 0;
    switch (id) {
    case K_nodeType: *out = jnum(d->type); return 1;
    case K_nodeName: *out = jstrv(d->type == 1 ? upper_tag(d->tag) : js_atom_c(d->type == 3 ? "#text" : d->type == 8 ? "#comment" : d->type == 9 ? "#document" : "#document-fragment")); return 1;
    case K_tagName: if (d->type != 1) return 0; *out = jstrv(upper_tag(d->tag)); return 1;
    case K_localName: if (d->type != 1) return 0; *out = jstrv(d->tag); return 1;
    case K_parentNode: *out = objv_or_null(d->parent); return 1;
    case K_parentElement: *out = d->parent && D(d->parent)->type == 1 ? jobjv(d->parent) : js_null; return 1;
    case K_childNodes: *out = kids(o, 0); return 1;
    case K_children: *out = kids(o, 1); return 1;
    case K_childElementCount: { int c = 0; for (struct jobj *x = d->first; x; x = D(x)->next) if (D(x)->type == 1) c++; *out = jnum(c); return 1; }
    case K_firstChild: *out = objv_or_null(d->first); return 1;
    case K_lastChild: *out = objv_or_null(d->last); return 1;
    case K_firstElementChild: *out = first_el(o, 0); return 1;
    case K_lastElementChild: *out = first_el(o, 1); return 1;
    case K_nextSibling: *out = sib(o, 1, 0); return 1;
    case K_previousSibling: *out = sib(o, 0, 0); return 1;
    case K_nextElementSibling: *out = sib(o, 1, 1); return 1;
    case K_previousElementSibling: *out = sib(o, 0, 1); return 1;
    case K_textContent: if (d->type == 9) { *out = js_null; return 1; } *out = jstrv(d->type == 3 || d->type == 8 ? d->text : text_content(o, 0)); return 1;
    case K_innerText: case K_text: if (id == K_text && d->tag != T_a && d->tag != T_option && d->tag != T_script) return 0; *out = jstrv(d->type == 3 ? d->text : text_content(o, 1)); return 1;
    case K_nodeValue: case K_data: if (d->type == 3 || d->type == 8) { *out = jstrv(d->text); return 1; } if (id == K_nodeValue) { *out = js_null; return 1; } return 0;
    case K_length: if (d->type == 3 || d->type == 8) { *out = jnum(js_ulen(d->text)); return 1; }
        if (d->tag == T_select || d->tag == T_form) { int c = 0; for (struct jobj *x = o; x; x = next_in(x, o)) if (x != o && (is_tag(x, T_option) || (d->tag == T_form && (is_tag(x, T_input) || is_tag(x, T_select) || is_tag(x, T_textarea) || is_tag(x, T_button))))) c++; *out = jnum(c); return 1; }
        return 0;
    case K_innerHTML: *out = jstrv(serialize(o, 1)); return 1;
    case K_outerHTML: *out = jstrv(serialize(o, 0)); return 1;
    case K_id: if (d->type != 1) return 0; *out = attr_or(o, "id", ""); return 1;
    case K_className: if (d->type != 1) return 0; *out = attr_or(o, "class", ""); return 1;
    case K_classList: {
        if (d->type != 1) return 0;
        if (!d->clist) { d->clist = node_new(101, 0); d->clist->proto = P_CList; D(d->clist)->parent = o; }
        *out = jobjv(d->clist); return 1;
    }
    case K_dataset: {
        if (d->type != 1) return 0;
        if (!d->dset) { d->dset = node_new(102, 0); d->dset->proto = P_DSet; D(d->dset)->parent = o; }
        *out = jobjv(d->dset); return 1;
    }
    case K_style: if (d->type != 1) return 0; *out = jobjv(style_of(o)); return 1;
    case K_value: case K_defaultValue:
        if (d->type != 1) return 0;
        if (d->tag == T_input || d->tag == T_textarea || d->tag == T_select || d->tag == T_option || d->tag == T_button || attr_get(o, T_value))
        { *out = jstrv(id == K_defaultValue ? (attr_get(o, T_value) ? attr_get(o, T_value) : js_atom_c("")) : d->tag == T_option && !attr_get(o, T_value) ? text_content(o, 1) : el_value(o)); return 1; }
        return 0;
    case K_valueAsNumber: *out = jnum(js_str_num(el_value(o))); return 1;
    case K_checked: case K_selected: *out = jbool(el_checked(o)); return 1;
    case K_selectedIndex: {
        int i = 0, sel = -1, first = -1;
        for (struct jobj *x = o; x; x = next_in(x, o)) if (is_tag(x, T_option)) { if (first < 0) first = i; if (el_checked(x) && sel < 0) sel = i; i++; }
        *out = jnum(sel >= 0 ? sel : first); return 1;
    }
    case K_options: { struct jobj *r = js_arr_new(0); for (struct jobj *x = o; x; x = next_in(x, o)) if (is_tag(x, T_option)) js_arr_push(r, jobjv(x)); *out = jobjv(r); return 1; }
    case K_disabled: case K_hidden: case K_multiple: case K_required: case K_readOnly: case K_autofocus: case K_open: {
        if (d->type != 1) return 0;
        const char *nm = id == K_readOnly ? "readonly" : k->d;
        *out = jbool(attr_c(o, nm) != 0); return 1;
    }
    case K_href: if (d->type == 1 && (d->tag == T_a || d->tag == js_atom_c("link") || d->tag == js_atom_c("area") || d->tag == js_atom_c("base"))) { *out = abs_url(o, "href"); return 1; } return 0;
    case K_src: if (d->type == 1) { *out = abs_url(o, "src"); return 1; } return 0;
    case K_action: if (d->tag == T_form) { *out = abs_url(o, "action"); return 1; } return 0;
    case K_name: case K_type: case K_placeholder: case K_alt: case K_method: case K_target: case K_rel: case K_lang: case K_dir:
    case K_label: case K_min: case K_max: case K_step: case K_pattern:
        if (d->type != 1) return 0;
        if (id == K_type && d->tag == T_input) { *out = attr_or(o, "type", "text"); return 1; }
        if (id == K_type && d->tag == T_button) { *out = attr_or(o, "type", "submit"); return 1; }
        if (id == K_method) { *out = attr_or(o, "method", "get"); return 1; }
        *out = attr_or(o, k->d, ""); return 1;
    case K_htmlFor: *out = attr_or(o, "for", ""); return 1;
    case K_maxLength: { struct jstr *v = attr_c(o, "maxlength"); *out = jnum(v ? js_str_num(v) : -1); return 1; }
    case K_tabIndex: { struct jstr *v = attr_c(o, "tabindex"); *out = jnum(v ? js_str_num(v) : -1); return 1; }
    case K_width: case K_height: case K_naturalWidth: case K_naturalHeight: {
        if (d->type != 1) return 0;
        struct jstr *v = attr_c(o, id == K_width || id == K_naturalWidth ? "width" : "height");
        *out = jnum(v ? js_str_num(v) : 0); return 1;
    }
    case K_complete: *out = js_true; return 1;
    case K_ownerDocument: *out = d->type == 9 ? js_null : jobjv(js_doc); return 1;
    case K_isConnected: *out = jbool(doc_connected(o)); return 1;
    case K_offsetWidth: case K_clientWidth: case K_scrollWidth: *out = jnum(d->type == 1 ? 600 : 0); return 1;
    case K_offsetHeight: case K_clientHeight: case K_scrollHeight: *out = jnum(d->type == 1 ? 20 : 0); return 1;
    case K_scrollTop: case K_scrollLeft: case K_offsetTop: case K_offsetLeft: *out = jnum(0); return 1;
    case K_contentEditable: *out = attr_or(o, "contenteditable", "inherit"); return 1;
    case K_isContentEditable: *out = js_false; return 1;
    case K_attributes: {
        struct jobj *r = js_arr_new(0);
        if (d->attrs) for (int i = 0; i < d->attrs->np; i++) {
            struct jobj *at = js_obj_new(P_Object, C_OBJ);
            js_def_c(at, "name", jstrv(d->attrs->p[i].k), 0); js_def_c(at, "value", d->attrs->p[i].v, 0);
            js_def_c(at, "nodeName", jstrv(d->attrs->p[i].k), 0); js_def_c(at, "localName", jstrv(d->attrs->p[i].k), 0);
            js_def_c(at, "nodeValue", d->attrs->p[i].v, 0); js_def_c(at, "nodeType", jnum(2), 0); js_def_c(at, "ownerElement", jobjv(o), 0);
            js_arr_push(r, jobjv(at));
        }
        js_def_c(r, "getNamedItem", jobjv(js_fn_native("getNamedItem", attrs_named, 1, js_undef)), P_HIDE);
        js_def_c(r, "item", jobjv(js_fn_native("item", attrs_item, 1, js_undef)), P_HIDE);
        *out = jobjv(r); return 1;
    }
    case K_shadowRoot: *out = js_null; return 1;
    case K_content: if (d->tag == T_template) { *out = jobjv(tmpl_content(o)); return 1; } return 0;
    case K_namespaceURI: if (d->type != 1) { *out = js_null; return 1; }
        { int svg = 0; for (struct jobj *p = o->proto; p; p = p->proto) if (p == P_SVG) svg = 1;
          *out = jstrv(js_atom_c(svg ? "http://www.w3.org/2000/svg" : "http://www.w3.org/1999/xhtml")); } return 1;
    case K_form: *out = form_of(o); return 1;
    case K_labels: *out = jobjv(js_arr_new(0)); return 1;
    case K_files: *out = jobjv(js_arr_new(0)); return 1;
    }
    if (d->type == 9) switch (id) {                       /* document */
    case K_body: { struct jobj *b = find_tag(o, T_body); *out = objv_or_null(b); return 1; }
    case K_head: { struct jobj *h = find_tag(o, T_head); *out = objv_or_null(h); return 1; }
    case K_documentElement: { *out = first_el(o, 0); return 1; }
    case K_title: { struct jobj *t = find_tag(o, T_title); *out = jstrv(t ? text_content(t, 0) : js_atom_c("")); return 1; }
    case K_readyState: *out = jstrv(js_atom_c("complete")); return 1;
    case K_cookie: *out = jstrv(js_cookie ? js_cookie : js_atom_c("")); return 1;
    case K_forms: *out = collect(o, T_form); return 1;
    case K_images: *out = collect(o, T_img); return 1;
    case K_links: *out = collect(o, T_a); return 1;
    case K_scripts: *out = collect(o, T_script); return 1;
    case K_currentScript: *out = objv_or_null(cur_script); return 1;
    case K_activeElement: { struct jobj *b = find_tag(o, T_body); *out = objv_or_null(b); return 1; }
    case K_defaultView: *out = jobjv(js_global); return 1;
    case K_URL: case K_documentURI: case K_baseURI: *out = jstrv(js_str_c(js_page_url())); return 1;
    case K_referrer: *out = jstrv(js_atom_c("")); return 1;
    case K_domain: case K_hidden: *out = id == K_hidden ? js_false : js_get_c(js_get_c(jobjv(js_global), "location"), "hostname"); return 1;
    }
    if (d->type == 1 && d->tag == T_a) switch (id) {       /* ссылка: части адреса */
    case K_hash: case K_pathname: case K_search: case K_host: case K_hostname: case K_origin: case K_protocol: case K_port: {
        jv U = js_get_c(jobjv(js_global), "URL");
        if (!js_callable(U)) return 0;
        jv h = abs_url(o, "href");
        jv u = js_construct(U, &h, 1);
        *out = js_get(u, k); return 1;
    }
    }
    return 0;
}

static void set_checked(struct jobj *o, int on)
{
    struct del *d = D(o);
    d->checked = on;
    if (on && d->tag == T_input) {                       /* радиокнопка: остальные с тем же name — выкл */
        struct jstr *ty = attr_c(o, "type"), *nm = attr_c(o, "name");
        if (ty && nm && ty->len == 5 && !memcmp(ty->d, "radio", 5))
            for (struct jobj *x = js_doc; x; x = next_in(x, js_doc))
                if (x != o && is_tag(x, T_input)) { struct jstr *n2 = attr_c(x, "name"); if (n2 && js_str_eq(n2, nm)) D(x)->checked = 0; }
    }
    if (on && d->tag == T_option) for (struct jobj *x = d->parent; x && D(x)->tag != T_select; x = 0) (void)x;
    if (on && d->tag == T_option) {
        struct jobj *s = d->parent;
        while (s && D(s)->tag != T_select) s = D(s)->parent;
        if (s) { D(s)->val = 0; for (struct jobj *x = s; x; x = next_in(x, s)) if (x != o && is_tag(x, T_option)) D(x)->checked = 0; }
    }
    js_dom_changed = 1;
}

int js_el_set(struct jobj *o, struct jstr *k, jv v)
{
    struct del *d = D(o);
    int direct = el_direct; el_direct = 0;
    if (d->type < 100 && !direct && P_Node) return 0;
    if (d->type == 100) {
        if (k->d[0] == '%') return 0;
        if (k == katoms[K_cssText]) { D(o)->attrs = js_obj_new(0, C_OBJ); struct jobj *el = d->parent; attr_set(el, T_style_a, js_tostr(v)); D(el)->style = 0; struct jobj *ns = style_of(el); D(o)->attrs = D(ns)->attrs; D(el)->style = o; js_dom_changed = 1; return 1; }
        js_def(d->attrs, css_name(k), jstrv(v.t == JNULL ? js_atom_c("") : js_tostr(v)), 0);
        js_dom_changed = 1;
        return 1;
    }
    if (d->type == 102) {
        if (k->d[0] == '%') return 0;
        char b[90]; ksprintf(b, "data-%s", css_name(k)->d);
        attr_set(d->parent, js_atom_c(b), js_tostr(v));
        return 1;
    }
    if (d->type == 101) return 0;
    int id = kid(k);
    if (!id) return 0;
    switch (id) {
    case K_textContent: case K_innerText:
        if (d->type == 3 || d->type == 8) { set_cdata(o, v); return 1; }
        set_text(o, v); return 1;
    case K_nodeValue: case K_data: if (d->type == 3 || d->type == 8) { set_cdata(o, v); return 1; } return 0;
    case K_innerHTML: if (d->type != 1 && d->type != 11) return 0; set_html(o, js_tostr(v)); return 1;
    case K_outerHTML: {
        struct jobj *p = d->parent;
        if (!p) return 1;
        struct jobj *frag = node_new(11, 0);
        struct jstr *s = js_tostr(v);
        html_parse(s->d, s->len, frag);
        insert_before(p, frag, o);
        detach(o);
        return 1;
    }
    case K_id: case K_className: case K_name: case K_type: case K_placeholder: case K_alt: case K_href: case K_src: case K_title:
    case K_htmlFor: case K_target: case K_rel: case K_lang: case K_dir: case K_action: case K_method: case K_min: case K_max:
    case K_step: case K_pattern: case K_label: case K_width: case K_height: case K_tabIndex: case K_maxLength:
        if (d->type != 1) break;
        {
            const char *nm = id == K_className ? "class" : id == K_htmlFor ? "for" : id == K_tabIndex ? "tabindex" : id == K_maxLength ? "maxlength" : k->d;
            attr_set(o, js_atom_c(nm), js_tostr(v));
        }
        return 1;
    case K_value:
        if (d->type != 1) break;
        if (d->tag == T_select) {
            struct jstr *want = js_tostr(v);
            for (struct jobj *x = o; x; x = next_in(x, o)) if (is_tag(x, T_option)) {
                struct jstr *ov = attr_get(x, T_value); if (!ov) ov = text_content(x, 1);
                if (js_str_eq(ov, want)) { set_checked(x, 1); break; }
            }
            return 1;
        }
        if (d->tag == T_input || d->tag == T_textarea) { d->val = v.t == JNULL ? js_atom_c("") : js_tostr(v); js_dom_changed = 1; return 1; }
        attr_set(o, T_value, js_tostr(v));
        return 1;
    case K_checked: case K_selected: set_checked(o, js_truthy(v)); return 1;
    case K_selectedIndex: { int want = js_toint(v), i = 0; for (struct jobj *x = o; x; x = next_in(x, o)) if (is_tag(x, T_option)) { if (i == want) set_checked(x, 1); else D(x)->checked = 0; i++; } js_dom_changed = 1; return 1; }
    case K_disabled: case K_hidden: case K_multiple: case K_required: case K_readOnly: case K_autofocus: case K_open:
        if (d->type != 1) break;
        { const char *nm = id == K_readOnly ? "readonly" : k->d;
          if (js_truthy(v)) attr_set(o, js_atom_c(nm), js_atom_c("")); else attr_del(o, js_atom_c(nm)); }
        return 1;
    case K_style: if (d->type != 1) break; attr_set(o, T_style_a, js_tostr(v)); return 1;
    case K_classList: if (d->type != 1) break; attr_set(o, T_class, js_tostr(v)); return 1;
    case K_scrollTop: case K_scrollLeft: return 1;
    }
    if (d->type == 9) switch (id) {
    case K_title: { struct jobj *t = find_tag(o, T_title); if (!t) { struct jobj *h = find_tag(o, T_head); if (!h) return 1; t = node_new(1, T_title); append(h, t); } set_text(t, v); return 1; }
    case K_cookie: {
        struct jstr *s = js_tostr(v);
        int e = 0; while (e < s->len && s->d[e] != ';') e++;
        struct jstr *pair = js_str_new(s->d, e);
        if (!js_cookie || !js_cookie->len) js_cookie = pair;
        else {
            int eq = 0; while (eq < pair->len && pair->d[eq] != '=') eq++;
            struct jstr *c = js_cookie, *r = js_atom_c("");
            int i = 0, found = 0;
            while (i < c->len) {                         /* заменить старое значение с тем же именем */
                int st = i; while (i < c->len && c->d[i] != ';') i++;
                int ks = st; while (ks < i && c->d[ks] == ' ') ks++;
                struct jstr *part = js_str_new(c->d + ks, i - ks);
                if (part->len > eq && !memcmp(part->d, pair->d, eq + 1)) { part = pair; found = 1; }
                if (r->len) r = js_str_cat(r, js_atom_c("; "));
                r = js_str_cat(r, part);
                i++;
            }
            if (!found) r = js_str_cat(js_str_cat(r, js_atom_c("; ")), pair);
            js_cookie = r;
        }
        return 1;
    }
    case K_body: return 1;
    }
    return 0;
}

/* ---------- методы ---------- */
static struct jobj *node_this(jv self)
{
    if (self.t != JO || self.u.o->cls != C_EL || D(self.u.o)->type >= 100) js_throw_err("TypeError", "Illegal invocation");
    return self.u.o;
}
static struct jobj *node_arg(jv v)
{
    if (v.t == JS) return text_node(v.u.s->d, v.u.s->len);
    if (v.t != JO || v.u.o->cls != C_EL || D(v.u.o)->type >= 100) js_throw_err("TypeError", "parameter 1 is not of type 'Node'.");
    return v.u.o;
}
NATIVE(m_appendChild) { UNUSED; struct jobj *c = node_arg(ARG(0)); append(node_this(self), c); return jobjv(c); }
NATIVE(m_insertBefore) { UNUSED; struct jobj *c = node_arg(ARG(0)); insert_before(node_this(self), c, ARG(1).t == JO ? ARG(1).u.o : 0); return jobjv(c); }
NATIVE(m_removeChild) { UNUSED; struct jobj *c = node_arg(ARG(0)); if (D(c)->parent != node_this(self)) js_throw_err("NotFoundError", "The node to be removed is not a child of this node."); detach(c); return jobjv(c); }
NATIVE(m_replaceChild) { UNUSED; struct jobj *p = node_this(self), *nw = node_arg(ARG(0)), *old = node_arg(ARG(1)); insert_before(p, nw, old); detach(old); return jobjv(old); }
NATIVE(m_remove) { UNUSED; detach(node_this(self)); return js_undef; }
NATIVE(m_append) { UNUSED; struct jobj *p = node_this(self); for (int i = 0; i < n; i++) append(p, node_arg(a[i])); return js_undef; }
NATIVE(m_prepend) { UNUSED; struct jobj *p = node_this(self), *f = D(p)->first; for (int i = 0; i < n; i++) insert_before(p, node_arg(a[i]), f); return js_undef; }
NATIVE(m_before) { UNUSED; struct jobj *o = node_this(self); if (!D(o)->parent) return js_undef; for (int i = 0; i < n; i++) insert_before(D(o)->parent, node_arg(a[i]), o); return js_undef; }
NATIVE(m_after) { UNUSED; struct jobj *o = node_this(self), *nx = D(o)->next, *p = D(o)->parent; if (!p) return js_undef; for (int i = 0; i < n; i++) insert_before(p, node_arg(a[i]), nx); return js_undef; }
NATIVE(m_replaceWith) { UNUSED; struct jobj *o = node_this(self), *p = D(o)->parent; if (!p) return js_undef; for (int i = 0; i < n; i++) insert_before(p, node_arg(a[i]), o); detach(o); return js_undef; }
NATIVE(m_replaceChildren) { UNUSED; struct jobj *p = node_this(self); remove_children(p); for (int i = 0; i < n; i++) append(p, node_arg(a[i])); return js_undef; }
NATIVE(m_getAttribute) { UNUSED; struct jobj *o = node_this(self); struct jstr *nm = js_tostr(ARG(0)); char b[64]; int l = nm->len > 63 ? 63 : nm->len; for (int i = 0; i < l; i++) b[i] = lc(nm->d[i]); struct jstr *v = D(o)->attrs ? attr_get(o, js_str_new(b, l)) : 0;
    if (v && js_str_eq(js_str_new(b, l), T_style_a) && D(o)->style) v = style_text(D(o)->style);
    return v ? jstrv(v) : js_null; }
NATIVE(m_setAttribute) { UNUSED; struct jobj *o = node_this(self); struct jstr *nm = js_tostr(ARG(0)); if (D(o)->type != 1) return js_undef; attr_set(o, lower_atom(nm->d, nm->len), js_tostr(ARG(1))); return js_undef; }
NATIVE(m_removeAttribute) { UNUSED; struct jobj *o = node_this(self); struct jstr *nm = js_tostr(ARG(0)); if (D(o)->type == 1) attr_del(o, lower_atom(nm->d, nm->len)); return js_undef; }
NATIVE(m_hasAttribute) { UNUSED; struct jobj *o = node_this(self); struct jstr *nm = js_tostr(ARG(0)); return jbool(D(o)->type == 1 && attr_get(o, lower_atom(nm->d, nm->len))); }
NATIVE(m_toggleAttribute)
{
    UNUSED; struct jobj *o = node_this(self); struct jstr *nm = js_tostr(ARG(0)), *k = lower_atom(nm->d, nm->len);
    int on = n > 1 ? js_truthy(a[1]) : !attr_get(o, k);
    if (on) attr_set(o, k, js_atom_c("")); else attr_del(o, k);
    return jbool(on);
}
NATIVE(m_getAttributeNames) { UNUSED; struct jobj *o = node_this(self), *r = js_arr_new(0); if (D(o)->attrs) for (int i = 0; i < D(o)->attrs->np; i++) js_arr_push(r, jstrv(D(o)->attrs->p[i].k)); return jobjv(r); }
static struct jobj **gen_ls(jv self)                    /* (4.0) слушатели у не-узла: скрытое свойство %ls */
{
    static struct jobj *h;
    struct jprop *p = js_own(self.u.o, js_atom_c("%ls"));
    if (!p) { js_def(self.u.o, js_atom_c("%ls"), jobjv(js_obj_new(0, C_OBJ)), P_HIDE); p = js_own(self.u.o, js_atom_c("%ls")); }
    h = p->v.u.o; return &h;
}
static int not_node(jv self) { return self.t == JO && (self.u.o->cls != C_EL || D(self.u.o)->type >= 100); }
NATIVE(w_addEventListener); NATIVE(w_removeEventListener); NATIVE(w_dispatchEvent);
NATIVE(m_addEventListener)
{
    if (self.t == JO && self.u.o == js_global) return w_addEventListener(self, a, n, data);
    if (not_node(self)) { add_listener(gen_ls(self), ARG(0), ARG(1), ARG(2)); return js_undef; }
    UNUSED; struct jobj *o = node_this(self); add_listener(&D(o)->ls, ARG(0), ARG(1), ARG(2)); if (o == js_doc || D(o)->tag == T_body || D(o)->tag == T_html) deleg = 1; return js_undef; }
NATIVE(m_removeEventListener)
{
    if (self.t == JO && self.u.o == js_global) return w_removeEventListener(self, a, n, data);
    if (not_node(self)) { remove_listener(*gen_ls(self), ARG(0), ARG(1)); return js_undef; }
    UNUSED; remove_listener(D(node_this(self))->ls, ARG(0), ARG(1)); return js_undef; }
NATIVE(m_dispatchEvent)
{
    if (self.t == JO && self.u.o == js_global) return w_dispatchEvent(self, a, n, data);
    if (not_node(self)) { if (ARG(0).t != JO) return js_false; return jbool(js_dispatch(self, ARG(0))); }
    UNUSED; node_this(self); if (ARG(0).t != JO) return js_false; return jbool(js_dispatch(self, ARG(0))); }
NATIVE(m_click) { UNUSED; struct jobj *o = node_this(self); js_dispatch(jobjv(o), make_event(js_atom_c("click"), 1)); return js_undef; }
NATIVE(m_nothing) { UNUSED; return js_undef; }
NATIVE(m_querySelector) { UNUSED; return query(node_this(self), js_tostr(ARG(0)), 0); }
NATIVE(m_querySelectorAll) { UNUSED; return query(node_this(self), js_tostr(ARG(0)), 1); }
NATIVE(m_matches) { UNUSED; struct jstr *s = js_tostr(ARG(0)); return jbool(match_list(node_this(self), s->d, s->d + s->len)); }
NATIVE(m_closest) { UNUSED; struct jstr *s = js_tostr(ARG(0)); for (struct jobj *o = node_this(self); o; o = D(o)->parent) if (match_list(o, s->d, s->d + s->len)) return jobjv(o); return js_null; }
NATIVE(m_contains) { UNUSED; if (ARG(0).t != JO || ARG(0).u.o->cls != C_EL) return js_false; return jbool(is_ancestor(node_this(self), ARG(0).u.o)); }
NATIVE(m_hasAttributes) { UNUSED; struct jobj *o = node_this(self); return jbool(D(o)->attrs && D(o)->attrs->np > 0); }
NATIVE(et_ctor) { UNUSED; return jobjv(js_obj_new(P_ETarget, C_OBJ)); }
NATIVE(m_hasChildNodes) { UNUSED; return jbool(D(node_this(self))->first != 0); }
NATIVE(m_getElementsByTagName)
{
    UNUSED; struct jobj *root = node_this(self); struct jstr *t = js_tostr(ARG(0));
    if (t->len == 1 && t->d[0] == '*') return collect(root, 0);
    return collect(root, lower_atom(t->d, t->len));
}
NATIVE(m_getElementsByClassName)
{
    UNUSED; struct jobj *root = node_this(self), *r = js_arr_new(0);
    struct jobj *want = js_arr_new(0);
    struct jstr *s = js_tostr(ARG(0));
    for (int i = 0; i < s->len; ) { while (i < s->len && s->d[i] == ' ') i++; int st = i; while (i < s->len && s->d[i] != ' ') i++; if (i > st) js_arr_push(want, jstrv(js_str_new(s->d + st, i - st))); }
    for (struct jobj *o = D(root)->first; o; o = next_in(o, root)) if (D(o)->type == 1) {
        int ok = want->alen > 0;
        for (int i = 0; i < want->alen && ok; i++) if (!has_class(o, want->a[i].u.s)) ok = 0;
        if (ok) js_arr_push(r, jobjv(o));
    }
    return jobjv(r);
}
NATIVE(m_getElementById)
{
    UNUSED; struct jobj *root = node_this(self); struct jstr *id = js_tostr(ARG(0));
    for (struct jobj *o = D(root)->first; o; o = next_in(o, root)) if (D(o)->type == 1) { struct jstr *v = attr_get(o, T_id); if (v && js_str_eq(v, id)) return jobjv(o); }
    return js_null;
}
NATIVE(m_getElementsByName)
{
    UNUSED; struct jobj *r = js_arr_new(0); struct jstr *nm = js_tostr(ARG(0));
    for (struct jobj *o = D(js_doc)->first; o; o = next_in(o, js_doc)) if (D(o)->type == 1) { struct jstr *v = attr_c(o, "name"); if (v && js_str_eq(v, nm)) js_arr_push(r, jobjv(o)); }
    return jobjv(r);
}
/* (4.1) template.content — один и тот же фрагмент навсегда (раньше каждый раз новый, со второго раза пустой) */
static struct jobj *tmpl_content(struct jobj *o)
{
    struct jstr *k = js_atom_c("%content");
    struct jprop *p = js_own(o, k);
    struct jobj *f;
    if (p && p->v.t == JO) f = p->v.u.o;
    else { f = node_new(11, 0); js_def(o, k, jobjv(f), P_HIDE); }
    struct jobj *t = D(o)->first;
    if (t && !D(t)->next && D(t)->type == 3 && D(t)->text) {   /* <template> из HTML разобран как сырой текст: разобрать как HTML */
        struct jstr *x = D(t)->text; detach(t); html_parse(x->d, x->len, f);
    }
    while (D(o)->first) append(f, D(o)->first);           /* дети, вставленные через innerHTML, тоже уходят в content */
    return f;
}
static struct jobj *clone(struct jobj *o, int deep);
static void clone_content(struct jobj *from, struct jobj *to)
{
    struct jprop *p = js_own(from, js_atom_c("%content"));
    if (p && p->v.t == JO) js_def(to, js_atom_c("%content"), jobjv(clone(p->v.u.o, 1)), P_HIDE);
}
static struct jobj *clone(struct jobj *o, int deep)
{
    JS_SP_CHECK();
    struct del *d = D(o);
    struct jobj *c = node_new(d->type, d->tag);
    if (d->text) D(c)->text = d->text;
    if (d->attrs) for (int i = 0; i < d->attrs->np; i++) js_def(D(c)->attrs, d->attrs->p[i].k, d->attrs->p[i].v, 0);
    if (d->style) { struct jstr *s = style_text(d->style); js_def(D(c)->attrs, T_style_a, jstrv(s), 0); }
    D(c)->val = d->val; D(c)->checked = d->checked;
    if (deep) for (struct jobj *x = d->first; x; x = D(x)->next) {
        struct jobj *cc = clone(x, 1);
        struct del *p = D(c), *dd = D(cc);
        dd->parent = c; dd->prev = p->last;
        if (p->last) D(p->last)->next = cc; else p->first = cc;
        p->last = cc;
    }
    if (deep && d->tag == T_template && d->type == 1) clone_content(o, c);
    return c;
}
NATIVE(m_cloneNode) { UNUSED; return jobjv(clone(node_this(self), js_truthy(ARG(0)))); }
NATIVE(m_insertAdjacentHTML)
{
    UNUSED; struct jobj *o = node_this(self);
    struct jstr *pos = js_tostr(ARG(0)), *h = js_tostr(ARG(1));
    struct jobj *frag = node_new(11, 0);
    html_parse(h->d, h->len, frag);
    if (pos->len >= 9 && ieq(pos->d, "beforebegin", 11) && D(o)->parent) insert_before(D(o)->parent, frag, o);
    else if (ieq(pos->d, "afterbegin", 10)) insert_before(o, frag, D(o)->first);
    else if (ieq(pos->d, "beforeend", 9)) append(o, frag);
    else if (ieq(pos->d, "afterend", 8) && D(o)->parent) insert_before(D(o)->parent, frag, D(o)->next);
    return js_undef;
}
NATIVE(m_insertAdjacentElement)
{
    UNUSED; struct jobj *o = node_this(self), *c = node_arg(ARG(1));
    struct jstr *pos = js_tostr(ARG(0));
    if (ieq(pos->d, "beforebegin", 11) && D(o)->parent) insert_before(D(o)->parent, c, o);
    else if (ieq(pos->d, "afterbegin", 10)) insert_before(o, c, D(o)->first);
    else if (ieq(pos->d, "beforeend", 9)) append(o, c);
    else if (D(o)->parent) insert_before(D(o)->parent, c, D(o)->next);
    return jobjv(c);
}
NATIVE(m_insertAdjacentText) { UNUSED; struct jstr *t = js_tostr(ARG(1)); jv args[2] = { ARG(0), jobjv(text_node(t->d, t->len)) }; return m_insertAdjacentElement(self, args, 2, data); }
NATIVE(m_rect)
{
    UNUSED; struct jobj *r = js_obj_new(P_Object, C_OBJ);
    static const char *k[] = { "x", "y", "top", "left", "right", "bottom", "width", "height" };
    static const int v[] = { 0, 0, 0, 0, 600, 20, 600, 20 };
    for (int i = 0; i < 8; i++) js_def_c(r, k[i], jnum(v[i]), 0);
    return jobjv(r);
}
NATIVE(m_rects) { UNUSED; struct jobj *r = js_arr_new(1); js_arr_push(r, m_rect(self, a, n, data)); return jobjv(r); }
NATIVE(m_normalize) { UNUSED; return js_undef; }
NATIVE(m_isEqualNode) { UNUSED; return jbool(ARG(0).t == JO && ARG(0).u.o == self.u.o); }
NATIVE(m_compareDocumentPosition) { UNUSED; return jnum(0); }
NATIVE(m_getRootNode) { UNUSED; struct jobj *o = node_this(self); while (D(o)->parent) o = D(o)->parent; return jobjv(o); }
NATIVE(m_attachShadow) { UNUSED; return jobjv(node_this(self)); }
NATIVE(m_form_reset) { UNUSED; struct jobj *f = node_this(self); for (struct jobj *x = f; x; x = next_in(x, f)) if (x->cls == C_EL && D(x)->type == 1) { D(x)->val = 0; D(x)->checked = -1; } js_dom_changed = 1; return js_undef; }
NATIVE(m_form_submit) { UNUSED; struct jobj *f = node_this(self); js_dispatch(jobjv(f), make_event(js_atom_c("submit"), 1)); return js_undef; }
NATIVE(m_select_add) { UNUSED; append(node_this(self), node_arg(ARG(0))); return js_undef; }
NATIVE(m_item) { UNUSED; return js_undef; }

/* document.* */
NATIVE(d_createElement) { UNUSED; struct jstr *t = js_tostr(ARG(0)); return jobjv(node_new(1, lower_atom(t->d, t->len))); }
NATIVE(d_createElementNS) { UNUSED; struct jstr *t = js_tostr(ARG(1)); return jobjv(node_new(1, lower_atom(t->d, t->len))); }
/* (4.1) play() — обещание (сайты пишут el.play().catch(...)); new Audio(src), new Image(w, h) */
NATIVE(m_play) { UNUSED; struct jobj *p; jv r = js_promise_new(&p); js_promise_settle(p, 1, js_undef); return r; }
NATIVE(m_canplay) { UNUSED; return jstrv(js_atom_c("")); }
NATIVE(g_Audio) { UNUSED; struct jobj *o = node_new(1, js_atom_c("audio")); if (n > 0 && ARG(0).t != JU) attr_set(o, js_atom_c("src"), js_tostr(ARG(0))); return jobjv(o); }
NATIVE(g_Image) { UNUSED; struct jobj *o = node_new(1, js_atom_c("img"));
    if (n > 0 && ARG(0).t != JU) attr_set(o, js_atom_c("width"), js_tostr(ARG(0)));
    if (n > 1 && ARG(1).t != JU) attr_set(o, js_atom_c("height"), js_tostr(ARG(1))); return jobjv(o); }
NATIVE(d_createTextNode) { UNUSED; struct jstr *t = js_tostr(ARG(0)); return jobjv(text_node(t->d, t->len)); }
NATIVE(d_createComment) { UNUSED; struct jobj *c = node_new(8, 0); D(c)->text = js_tostr(ARG(0)); return jobjv(c); }
NATIVE(d_createFragment) { UNUSED; return jobjv(node_new(11, 0)); }
NATIVE(d_createEvent) { UNUSED; return make_event(js_atom_c(""), 0); }
NATIVE(d_write)
{
    UNUSED; struct jobj *frag = node_new(11, 0);
    for (int i = 0; i < n; i++) { struct jstr *s = js_tostr(a[i]); html_parse(s->d, s->len, frag); }
    struct jobj *at = cur_script;
    if (at && D(at)->parent) insert_before(D(at)->parent, frag, D(at)->next);
    else { struct jobj *b = find_tag(js_doc, T_body); append(b ? b : js_doc, frag); }
    return js_undef;
}
NATIVE(d_hasFocus) { UNUSED; return js_true; }
NATIVE(d_execCommand) { UNUSED; return js_false; }

/* window.addEventListener */
NATIVE(w_addEventListener) { UNUSED; struct jobj *h = win_ls.u.o; add_listener(&h, ARG(0), ARG(1), ARG(2)); if (!strcmp(js_tostr(ARG(0))->d, "click")) deleg = 1; return js_undef; }
NATIVE(w_removeEventListener) { UNUSED; remove_listener(win_ls.u.o, ARG(0), ARG(1)); return js_undef; }
NATIVE(w_dispatchEvent) { UNUSED; if (ARG(0).t != JO) return js_false; return jbool(js_dispatch(jobjv(js_global), ARG(0))); }
NATIVE(w_getComputedStyle) { UNUSED; if (ARG(0).t != JO || ARG(0).u.o->cls != C_EL || D(ARG(0).u.o)->type != 1) return jobjv(js_obj_new(P_Object, C_OBJ)); return jobjv(style_of(ARG(0).u.o)); }
NATIVE(ev_ctor)
{
    UNUSED; jv ev = make_event(js_atom(js_tostr(ARG(0))), ARG(1).t == JO && js_truthy(js_get(ARG(1), A_bubbles)));
    if (ARG(1).t == JO) {
        jv ks = js_keys(ARG(1), 1);
        for (int i = 0; i < ks.u.o->alen; i++) js_set(ev, js_atom(ks.u.o->a[i].u.s), js_get(ARG(1), js_atom(ks.u.o->a[i].u.s)));
    }
    if (data.t == JO) { jv p = js_get_c(data, "prototype"); if (p.t == JO) ev.u.o->proto = p.u.o; }
    return ev;
}
NATIVE(ev_prevent) { UNUSED; if (self.t == JO) js_set(self, A_defaultPrevented, js_true); return js_undef; }
NATIVE(ev_stop) { UNUSED; if (self.t == JO) js_set(self, A_stop, js_true); return js_undef; }
NATIVE(ev_stopnow) { UNUSED; if (self.t == JO) js_set(self, A_stop, jnum(2)); return js_undef; }
NATIVE(ev_path) { UNUSED; struct jobj *r = js_arr_new(0); jv t = js_get(self, A_target); if (t.t == JO && t.u.o->cls == C_EL) for (struct jobj *o = t.u.o; o; o = D(o)->parent) js_arr_push(r, jobjv(o)); js_arr_push(r, jobjv(js_global)); return jobjv(r); }

/* ---------- скрипты страницы ---------- */
extern void js_run_script_el(struct jobj *s, struct jstr *code, struct jstr *src);
/* (4.0) вставленный скриптом <script src>: как в браузере — потом (после текущего кода), а не сразу */
NATIVE(script_later) { UNUSED; run_inserted_script(data.u.o); return js_undef; }
static void script_inserted(struct jobj *s)
{
    if (!attr_c(s, "src")) { run_inserted_script(s); return; }
    jv st = js_get_c(jobjv(js_global), "setTimeout");
    if (!js_callable(st)) { run_inserted_script(s); return; }
    jv av[2] = { jobjv(js_fn_native("script", script_later, 0, jobjv(s))), jnum(0) };
    js_call(st, jobjv(js_global), av, 2);
}
static void run_inserted_script(struct jobj *s)
{
    if (js_own(s, js_atom_c("%ran"))) return;
    js_def_c(s, "%ran", js_true, P_HIDE);
    struct jstr *src = attr_c(s, "src");
    struct jstr *ty = attr_c(s, "type");
    if (ty && ty->len && !(ty->len >= 10 && !memcmp(ty->d, "text/javas", 10)) && !(ty->len == 6 && !memcmp(ty->d, "module", 6)) && !(ty->len >= 15 && !memcmp(ty->d, "application/jav", 15))) return;
    struct jobj *saved = cur_script;
    cur_script = s;
    js_run_script_el(s, src ? 0 : text_content(s, 0), src);
    cur_script = saved;
}
/* все <script> страницы по порядку */
void js_run_page_scripts(void)
{
    struct jobj *list = js_arr_new(0);
    for (struct jobj *o = js_doc; o; o = next_in(o, js_doc)) if (is_tag(o, T_script)) js_arr_push(list, jobjv(o));
    for (int i = 0; i < list->alen; i++) if (doc_connected(list->a[i].u.o)) run_inserted_script(list->a[i].u.o);
    cur_script = 0;
}

void js_dom_load(const char *html, int n)
{
    html_parse(html, n, js_doc);
    /* нет <html>/<body> — достроить */
    struct jobj *h = find_tag(js_doc, T_html), *b = find_tag(js_doc, T_body), *hd = find_tag(js_doc, T_head);
    if (!h) {
        h = node_new(1, T_html);
        struct jobj *keep = js_arr_new(0);
        for (struct jobj *c = D(js_doc)->first; c; c = D(c)->next) js_arr_push(keep, jobjv(c));
        for (int i = 0; i < keep->alen; i++) detach(keep->a[i].u.o);
        append(js_doc, h);
        if (!hd) { hd = node_new(1, T_head); append(h, hd); }
        if (!b) { b = node_new(1, T_body); append(h, b); }
        for (int i = 0; i < keep->alen; i++) {
            struct jobj *c = keep->a[i].u.o;
            if (c == hd || c == b) continue;
            struct jstr *t = D(c)->tag;
            if (t == T_title || t == js_atom_c("meta") || t == js_atom_c("link") || (t == T_style && !find_tag(js_doc, T_body))) append(hd, c);
            else append(b, c);
        }
    } else if (!b) {
        b = node_new(1, T_body);
        struct jobj *keep = js_arr_new(0);
        for (struct jobj *c = D(h)->first; c; c = D(c)->next) if (D(c)->tag != T_head) js_arr_push(keep, jobjv(c));
        append(h, b);
        for (int i = 0; i < keep->alen; i++) append(b, keep->a[i].u.o);
    }
    js_dom_changed = 0;
}

/* собрать страницу для показа: out — куда, max; длина или -1 (не влезла) */
#ifdef JS_HOST
void js_dom_census(void)
{
    extern int printf(const char *, ...);
    int n = 0; for (struct jobj *o = js_doc; o; o = next_in(o, js_doc)) n++;
    printf("== dom: in document %d, rjs_tab %d\n", n, rjs_tab ? rjs_tab->alen : -1);
}
#endif
int js_dom_render(char *out, int max)
{
    rjs_tab = js_arr_new(0);
    ser_mark = 1;
    dbuf = out; dlen = 0; dmax = max;                    /* длиннее max — обрезается (как раньше большие страницы) */
    out_c(0, "<!DOCTYPE html>\n");
    ser(0, js_doc, 0);
    ser_mark = 0;
    int k = dlen;
    dbuf = 0;
    out[k] = 0;
    js_dom_changed = 0;
    return k;
}
jv js_rjs_target(int i) { return rjs_tab && i >= 0 && i < rjs_tab->alen ? rjs_tab->a[i] : js_undef; }
struct jobj *js_find_named(const char *name)              /* поле формы по имени (или rjs_fN) */
{
    if (!memcmp(name, "rjs_f", 5)) { int i = 0; for (const char *q = name + 5; *q >= '0' && *q <= '9'; q++) i = i * 10 + *q - '0'; jv t = js_rjs_target(i); return t.t == JO ? t.u.o : 0; }
    struct jstr *nm = js_str_c(name);
    for (struct jobj *o = js_doc; o; o = next_in(o, js_doc))
        if (D(o)->type == 1 && (D(o)->tag == T_input || D(o)->tag == T_textarea || D(o)->tag == T_select)) { struct jstr *v = attr_c(o, "name"); if (v && js_str_eq(v, nm)) return o; }
    return 0;
}
/* пользователь набрал значение: в поле, события input и change */
void js_field_typed(struct jobj *o, struct jstr *v)
{
    if (D(o)->tag == T_select) { jv vv = jstrv(v); js_el_set(o, katoms[K_value], vv); }
    else D(o)->val = v;
    js_dispatch(jobjv(o), make_event(js_atom_c("input"), 1));
    js_dispatch(jobjv(o), make_event(js_atom_c("change"), 1));
}
int js_el_value_eq(struct jobj *o, struct jstr *v) { return js_str_eq(el_value(o), v); }
void js_field_quiet(struct jobj *o, struct jstr *v) { if (D(o)->tag == T_select) js_el_set(o, katoms[K_value], jstrv(v)); else D(o)->val = v; }
/* щелчок: флажки и радиокнопки переключаются, ссылки — переход (если не отменили); вернуть адрес ссылки */
struct jstr *js_click(struct jobj *o)
{
    struct del *d = D(o);
    struct jstr *ty = d->tag == T_input ? attr_c(o, "type") : 0;
    int box = ty && ((ty->len == 8 && !memcmp(ty->d, "checkbox", 8)) || (ty->len == 5 && !memcmp(ty->d, "radio", 5)));
    int was = box ? el_checked(o) : 0;
    if (box) set_checked(o, ty->d[0] == 'r' ? 1 : !was);
    jv ev = make_event(js_atom_c("click"), 1);
    js_def_c(ev.u.o, "button", jnum(0), 0); js_def_c(ev.u.o, "detail", jnum(1), 0);
    js_def_c(ev.u.o, "clientX", jnum(0), 0); js_def_c(ev.u.o, "clientY", jnum(0), 0);
    int ok = js_dispatch(jobjv(o), ev);
    if (box && !ok) { d->checked = was; return 0; }
    if (box) { js_dispatch(jobjv(o), make_event(js_atom_c("input"), 1)); js_dispatch(jobjv(o), make_event(js_atom_c("change"), 1)); }
    if (!ok) return 0;
    for (struct jobj *x = o; x; x = D(x)->parent) {      /* ссылка (сама или выше) */
        if (is_tag(x, T_a)) { struct jstr *h = attr_c(x, "href"); if (h && h->len && h->d[0] != '#' && !(h->len > 10 && !memcmp(h->d, "javascript", 10))) return h; break; }
        if (is_tag(x, T_button)) {                       /* кнопка в форме: submit */
            struct jstr *bt = attr_c(x, "type");
            jv f = form_of(x);
            if (f.t == JO && (!bt || (bt->len == 6 && !memcmp(bt->d, "submit", 6)))) js_dispatch(f, make_event(js_atom_c("submit"), 1));
            break;
        }
    }
    return 0;
}
/* браузер нажал кнопку формы o: 1 — браузеру ничего не делать (скрипт обработал или формы нет) */
int js_press(struct jobj *o)
{
    if (!js_dispatch(jobjv(o), make_event(js_atom_c("click"), 1))) return 1;
    jv f = form_of(o);
    if (f.t != JO) return 1;
    struct jstr *bt = attr_c(o, "type");
    if (bt && ((bt->len == 6 && !memcmp(bt->d, "button", 6)) || (bt->len == 5 && !memcmp(bt->d, "reset", 5)))) return 1;
    return !js_dispatch(f, make_event(js_atom_c("submit"), 1));
}
/* отправка формы из браузера: 1 — скрипт отменил (сам обработал) */
int js_submit(struct jobj *field)
{
    jv f = form_of(field);
    if (f.t != JO) return 0;
    return !js_dispatch(f, make_event(js_atom_c("submit"), 1));
}
void js_fire_loaded(void)
{
    js_dispatch(jobjv(js_doc), make_event(js_atom_c("DOMContentLoaded"), 1));
    js_dispatch(jobjv(js_global), make_event(js_atom_c("load"), 0));
    js_dispatch(jobjv(js_global), make_event(js_atom_c("pageshow"), 0));
}

/* (4.0) свойства узлов — геттеры/сеттеры на прототипах (как в браузере: их можно взять и подменить) */
NATIVE(acc_get)
{
    (void)a; (void)n;
    if (self.t != JO || self.u.o->cls != C_EL) return js_undef;
    jv r; el_direct = 1;
    int ok = js_el_get(self.u.o, data.u.s, &r);
    el_direct = 0;
    return ok ? r : js_undef;
}
NATIVE(acc_set)
{
    if (self.t != JO || self.u.o->cls != C_EL) return js_undef;
    el_direct = 1;
    int ok = js_el_set(self.u.o, data.u.s, ARG(0));
    el_direct = 0;
    if (!ok) js_def(self.u.o, data.u.s, ARG(0), 0);       /* не наше свойство: просто запомнить у узла */
    return js_undef;
}
/* (4.1) Как в Chrome: у HTMLElement нет text/value/src/href/...; они на HTMLAnchorElement, HTMLInputElement и т. д.
   Иначе защита Polymer (polymer_resin) видит "text" in <yt-formatted-string> и заменяет названия видео на "zClosurez". */
static const struct { const char *k, *tags; } tag_keys[] = {
    { "text", "a script option title" }, { "label", "option optgroup track" },
    { "value", "input button select textarea option li output progress meter data param" },
    { "name", "input button select textarea form iframe img a meta object fieldset output map slot embed param frame" },
    { "type", "input button script style link a ol li source embed object" },
    { "src", "img script iframe video audio source input embed track frame" }, { "href", "a link base area" },
    { "disabled", "input button select textarea option optgroup fieldset link style" }, { "checked", "input" },
    { "selected", "option" }, { "selectedIndex", "select" }, { "options", "select" }, { "open", "details dialog" },
    { "content", "template meta" }, { "width", "img canvas video iframe embed object input" },
    { "height", "img canvas video iframe embed object input" }, { "alt", "img input area" },
    { "placeholder", "input textarea" }, { "form", "input button select textarea option label fieldset output object legend" },
    { "target", "a form base area link" }, { "action", "form" }, { "method", "form" }, { "rel", "a link area form" },
    { "min", "input meter" }, { "max", "input meter progress" }, { "step", "input" }, { "pattern", "input" },
    { "multiple", "input select" }, { "required", "input select textarea" }, { "readOnly", "input textarea" },
    { "maxLength", "input textarea" }, { "files", "input" }, { "valueAsNumber", "input" },
    { "defaultValue", "input textarea output" }, { "naturalWidth", "img" }, { "naturalHeight", "img" }, { "complete", "img" },
    { "labels", "input button select textarea meter output progress" }, { "htmlFor", "label output" },
    { "hash", "a area" }, { "pathname", "a area" }, { "search", "a area" }, { "host", "a area" }, { "hostname", "a area" },
    { "origin", "a area" }, { "protocol", "a area" }, { "port", "a area" }, { 0, 0 } };
NATIVE(d_all) { UNUSED; jv id = ARG(0); if (id.t == JN) { int i = (int)id.u.n, k = 0; for (struct jobj *o = js_doc; o; o = next_in(o, js_doc)) if (D(o)->type == 1 && k++ == i) return jobjv(o); return js_null; }
    struct jstr *s = js_tostr(id); for (struct jobj *o = js_doc; o; o = next_in(o, js_doc)) if (D(o)->type == 1) { struct jstr *v = attr_c(o, "id"); if (v && js_str_eq(v, s)) return jobjv(o); } return js_null; }
static int tag_only(const char *nm) { for (int i = 0; tag_keys[i].k; i++) if (!strcmp(tag_keys[i].k, nm)) return 1; return 0; }
static void acc_def(struct jobj *proto, const char *name)
{
    struct jstr *k = js_atom_c(name);
    js_def(proto, k, jobjv(js_fn_native(name, acc_get, 0, jstrv(k))), P_HIDE | P_GET);
    js_acc_put(js_own(proto, k), 1, jobjv(js_fn_native(name, acc_set, 1, jstrv(k))));
}
NATIVE(d_importNode) { (void)self; (void)data; jv x = ARG(0); if (x.t != JO || x.u.o->cls != C_EL) js_throw_err("TypeError", "parameter 1 is not of type 'Node'"); return m_cloneNode(x, a + 1, n > 0 ? n - 1 : 0, js_undef); }
NATIVE(d_adoptNode) { UNUSED; jv x = ARG(0); if (x.t == JO && x.u.o->cls == C_EL) detach(x.u.o); return x; }

static const struct { const char *n; jnative f; } elm[] = {
    { "appendChild", m_appendChild }, { "insertBefore", m_insertBefore }, { "removeChild", m_removeChild }, { "replaceChild", m_replaceChild },
    { "remove", m_remove }, { "append", m_append }, { "prepend", m_prepend }, { "before", m_before }, { "after", m_after },
    { "replaceWith", m_replaceWith }, { "replaceChildren", m_replaceChildren }, { "getAttribute", m_getAttribute },
    { "setAttribute", m_setAttribute }, { "removeAttribute", m_removeAttribute }, { "hasAttribute", m_hasAttribute },
    { "toggleAttribute", m_toggleAttribute }, { "getAttributeNames", m_getAttributeNames }, { "hasAttributes", m_hasAttributes }, { "addEventListener", m_addEventListener },
    { "removeEventListener", m_removeEventListener }, { "dispatchEvent", m_dispatchEvent }, { "click", m_click },
    { "focus", m_nothing }, { "blur", m_nothing }, { "scrollIntoView", m_nothing }, { "scrollTo", m_nothing }, { "scroll", m_nothing },
    { "scrollBy", m_nothing }, { "animate", m_nothing }, { "setPointerCapture", m_nothing }, { "releasePointerCapture", m_nothing },
    { "querySelector", m_querySelector }, { "querySelectorAll", m_querySelectorAll }, { "matches", m_matches },
    { "webkitMatchesSelector", m_matches }, { "closest", m_closest }, { "contains", m_contains }, { "hasChildNodes", m_hasChildNodes },
    { "getElementsByTagName", m_getElementsByTagName }, { "getElementsByClassName", m_getElementsByClassName },
    { "cloneNode", m_cloneNode }, { "insertAdjacentHTML", m_insertAdjacentHTML }, { "insertAdjacentElement", m_insertAdjacentElement },
    { "insertAdjacentText", m_insertAdjacentText }, { "getBoundingClientRect", m_rect }, { "getClientRects", m_rects },
    { "normalize", m_normalize }, { "isEqualNode", m_isEqualNode }, { "isSameNode", m_isEqualNode },
    { "compareDocumentPosition", m_compareDocumentPosition }, { "getRootNode", m_getRootNode }, { "attachShadow", m_attachShadow },
    { "reset", m_form_reset }, { "requestSubmit", m_form_submit }, { "submit", m_form_submit }, { "add", m_select_add },
    { "select", m_nothing }, { "setSelectionRange", m_nothing }, { "checkValidity", m_hasChildNodes }, { "reportValidity", m_hasChildNodes },
    { "showModal", m_nothing }, { "show", m_nothing }, { "close", m_nothing }, { "play", m_play }, { "pause", m_nothing }, { "canPlayType", m_canplay },
    { "load", m_nothing }, { "getContext", m_item }, { "getElementById", m_getElementById }, { 0, 0 } };

NATIVE(ev_init)                                         /* e.initEvent(type, bubbles, cancelable) / initCustomEvent(..., detail) */
{
    (void)data;
    if (self.t != JO) return js_undef;
    js_set(self, A_type, jstrv(js_tostr(ARG(0))));
    js_set(self, A_bubbles, jbool(js_truthy(ARG(1))));
    js_set_c(self, "cancelable", jbool(js_truthy(ARG(2))));
    if (n > 3) js_set_c(self, "detail", a[3]);
    return js_undef;
}
NATIVE(g_mut_on) { UNUSED; mut_on = 1; return js_undef; }

void js_dom_init(void)
{
    mut_on = 0;
    for (int i = 1; i < K_N; i++) katoms[i] = js_atom_c(knames[i]);
    T_script = js_atom_c("script"); T_style = js_atom_c("style"); T_textarea = js_atom_c("textarea"); T_title = js_atom_c("title");
    T_input = js_atom_c("input"); T_select = js_atom_c("select"); T_option = js_atom_c("option"); T_a = js_atom_c("a");
    T_body = js_atom_c("body"); T_head = js_atom_c("head"); T_html = js_atom_c("html"); T_form = js_atom_c("form");
    T_noscript = js_atom_c("noscript"); T_template = js_atom_c("template"); T_img = js_atom_c("img"); T_button = js_atom_c("button");
    T_li = js_atom_c("li"); T_td = js_atom_c("td"); T_th = js_atom_c("th"); T_tr = js_atom_c("tr"); T_p = js_atom_c("p");
    T_label = js_atom_c("label"); T_class = js_atom_c("class"); T_id = js_atom_c("id"); T_onclick = js_atom_c("onclick");
    T_value = js_atom_c("value"); T_checked = js_atom_c("checked"); T_selected = js_atom_c("selected"); T_style_a = js_atom_c("style");
    A_type = js_atom_c("type"); A_target = js_atom_c("target"); A_currentTarget = js_atom_c("currentTarget");
    A_defaultPrevented = js_atom_c("defaultPrevented"); A_stop = js_atom_c("%stop"); A_bubbles = js_atom_c("bubbles");
    js_dom_changed = 0; cur_script = 0; rjs_tab = 0; deleg = 0; ser_mark = 0;

    /* (4.0) EventTarget <- Node <- Element <- HTMLElement <- HTMLDivElement...; CharacterData <- Text/Comment; Document; DocumentFragment */
    P_ETarget = js_obj_new(P_Object, C_OBJ); P_Node = js_obj_new(P_ETarget, C_OBJ); P_Element = js_obj_new(P_Node, C_OBJ);
    P_HTMLEl = js_obj_new(P_Element, C_OBJ); P_SVG = js_obj_new(P_Element, C_OBJ); P_CData = js_obj_new(P_Node, C_OBJ);
    P_Text = js_obj_new(P_CData, C_OBJ); P_Comment = js_obj_new(P_CData, C_OBJ);
    P_Doc = js_obj_new(P_Node, C_OBJ); P_Frag = js_obj_new(P_Node, C_OBJ);
    static const char *m_et[] = { "addEventListener", "removeEventListener", "dispatchEvent", 0 };
    static const char *m_node[] = { "appendChild", "insertBefore", "removeChild", "replaceChild", "cloneNode", "contains", "hasChildNodes",
        "normalize", "isEqualNode", "isSameNode", "compareDocumentPosition", "getRootNode", 0 };
    static const char *m_child[] = { "remove", "before", "after", "replaceWith", 0 };
    static const char *m_parent[] = { "append", "prepend", "replaceChildren", "querySelector", "querySelectorAll", "getElementsByTagName",
        "getElementsByClassName", "getElementById", 0 };
    for (int i = 0; elm[i].n; i++) {
        const char *nm = elm[i].n; struct jobj *where = P_HTMLEl;
        for (int k = 0; m_et[k]; k++) if (!strcmp(nm, m_et[k])) where = P_ETarget;
        for (int k = 0; m_node[k]; k++) if (!strcmp(nm, m_node[k])) where = P_Node;
        if (where == P_HTMLEl && (!strncmp(nm, "getAttribute", 12) || !strncmp(nm, "setAttribute", 12) || !strcmp(nm, "removeAttribute") ||
            !strncmp(nm, "hasAttribute", 12) || !strcmp(nm, "toggleAttribute") || !strcmp(nm, "matches") || !strcmp(nm, "webkitMatchesSelector") ||
            !strcmp(nm, "closest") || !strncmp(nm, "insertAdjacent", 14) || !strcmp(nm, "getBoundingClientRect") || !strcmp(nm, "getClientRects") ||
            !strcmp(nm, "attachShadow") || !strncmp(nm, "scroll", 6) || !strcmp(nm, "animate") || !strcmp(nm, "setPointerCapture") ||
            !strcmp(nm, "releasePointerCapture"))) where = P_Element;
        for (int k = 0; m_child[k]; k++) if (!strcmp(nm, m_child[k])) { where = P_Element; js_method(P_CData, nm, elm[i].f, 1); }
        for (int k = 0; m_parent[k]; k++) if (!strcmp(nm, m_parent[k])) {
            where = P_Element; js_method(P_Doc, nm, elm[i].f, 1); js_method(P_Frag, nm, elm[i].f, 1);
        }
        if (!strcmp(nm, "getElementById")) continue;       /* у Element его нет */
        js_method(where, nm, elm[i].f, 1);
    }
    /* свойства-геттеры (с сеттерами) — на своих прототипах */
    static const char *a_node[] = { "nodeType", "nodeName", "parentNode", "parentElement", "childNodes", "firstChild", "lastChild",
        "nextSibling", "previousSibling", "textContent", "nodeValue", "ownerDocument", "isConnected", "baseURI", 0 };
    static const char *a_el[] = { "tagName", "localName", "id", "className", "classList", "children", "firstElementChild", "lastElementChild",
        "nextElementSibling", "previousElementSibling", "childElementCount", "innerHTML", "outerHTML", "attributes", "shadowRoot",
        "scrollTop", "scrollLeft", "scrollHeight", "scrollWidth", "clientWidth", "clientHeight", 0 };
    static const char *a_cd[] = { "data", "length", "nextElementSibling", "previousElementSibling", 0 };
    static const char *a_doc[] = { "body", "head", "documentElement", "title", "readyState", "cookie", "forms", "images", "links", "scripts",
        "currentScript", "activeElement", "defaultView", "URL", "referrer", "domain", "documentURI", "children", "firstElementChild",
        "lastElementChild", "childElementCount", 0 };
    static const char *a_frag[] = { "children", "firstElementChild", "lastElementChild", "childElementCount", 0 };
    for (int i = 1; i < K_N; i++) {
        const char *nm = knames[i]; int placed = 0;
        if (!strcmp(nm, "cssText") || !strcmp(nm, "length")) { if (!strcmp(nm, "length")) acc_def(P_CData, nm); continue; }
        for (int k = 0; a_node[k]; k++) if (!strcmp(nm, a_node[k])) { acc_def(P_Node, nm); placed = 1; }
        for (int k = 0; a_el[k]; k++) if (!strcmp(nm, a_el[k])) { acc_def(P_Element, nm); placed = 1; }
        for (int k = 0; a_cd[k]; k++) if (!strcmp(nm, a_cd[k])) { acc_def(P_CData, nm); placed = 1; }
        for (int k = 0; a_doc[k]; k++) if (!strcmp(nm, a_doc[k])) { acc_def(P_Doc, nm); placed = 2; }
        for (int k = 0; a_frag[k]; k++) if (!strcmp(nm, a_frag[k])) acc_def(P_Frag, nm);
        if (tag_only(nm)) continue;                    /* (4.1) такие — только на прототипах своих тегов (ниже) */
        if (!placed || (placed == 2 && !strcmp(nm, "title"))) acc_def(P_HTMLEl, nm);
    }
    P_Style = js_obj_new(P_Object, C_OBJ);
    js_method(P_Style, "setProperty", st_setprop, 2); js_method(P_Style, "getPropertyValue", st_getprop, 1);
    js_method(P_Style, "removeProperty", st_remprop, 1);
    P_CList = js_obj_new(P_Object, C_OBJ);
    js_method(P_CList, "add", cl_add, 1); js_method(P_CList, "remove", cl_remove, 1); js_method(P_CList, "contains", cl_contains, 1);
    js_method(P_CList, "toggle", cl_toggle, 1); js_method(P_CList, "replace", cl_replace, 2); js_method(P_CList, "item", cl_item, 1);
    js_method(P_CList, "toString", cl_tostr, 0); js_method(P_CList, "forEach", cl_foreach, 1); js_method(P_CList, "%iter", cl_iter, 0);
    js_wrap_iter(P_CList, "%iter");
    P_DSet = js_obj_new(P_Object, C_OBJ);

    /* конструкторы: Node, Element, HTMLElement, ... и по тегам */
    static const struct { const char *n; struct jobj **p; } base[] = {
        { "EventTarget", &P_ETarget }, { "Node", &P_Node }, { "Element", &P_Element }, { "HTMLElement", &P_HTMLEl },
        { "CharacterData", &P_CData }, { "Text", &P_Text }, { "Comment", &P_Comment }, { "Document", &P_Doc },
        { "HTMLDocument", &P_Doc }, { "DocumentFragment", &P_Frag }, { "SVGElement", &P_SVG }, { "ShadowRoot", &P_Frag }, { 0, 0 } };
    for (int i = 0; base[i].n; i++) {
        struct jobj *c = js_fn_native(base[i].n, i == 0 ? et_ctor : m_nothing, 0, js_undef);
        js_def_c(c, "prototype", jobjv(*base[i].p), P_HIDE);
        if (strcmp(base[i].n, "HTMLDocument") && strcmp(base[i].n, "ShadowRoot")) js_def_c(*base[i].p, "constructor", jobjv(c), P_HIDE);
        js_def_c(js_global, base[i].n, jobjv(c), P_HIDE);
        if (i == 1) {
            static const char *nk[] = { "ELEMENT_NODE", "ATTRIBUTE_NODE", "TEXT_NODE", "CDATA_SECTION_NODE", "COMMENT_NODE", "DOCUMENT_NODE",
                "DOCUMENT_TYPE_NODE", "DOCUMENT_FRAGMENT_NODE", "DOCUMENT_POSITION_DISCONNECTED", "DOCUMENT_POSITION_PRECEDING",
                "DOCUMENT_POSITION_FOLLOWING", "DOCUMENT_POSITION_CONTAINS", "DOCUMENT_POSITION_CONTAINED_BY" };
            static const int nv[] = { 1, 2, 3, 4, 8, 9, 10, 11, 1, 2, 4, 8, 16 };
            for (int k = 0; k < 13; k++) { js_def_c(c, nk[k], jnum(nv[k]), P_HIDE); js_def_c(P_Node, nk[k], jnum(nv[k]), P_HIDE); }
        }
    }
    {   /* CDATASection, ProcessingInstruction (как Text), Window (прототип window) */
        static const char *more[] = { "CDATASection", "ProcessingInstruction", "Attr", "DocumentType", "Window", 0 };
        for (int i = 0; more[i]; i++) {
            struct jobj *pr = js_obj_new(i < 2 ? P_CData : i == 4 ? P_ETarget : P_Node, C_OBJ);
            struct jobj *c = js_fn_native(more[i], m_nothing, 0, js_undef);
            js_def_c(c, "prototype", jobjv(pr), P_HIDE); js_def_c(pr, "constructor", jobjv(c), P_HIDE);
            js_def_c(js_global, more[i], jobjv(c), P_HIDE);
            if (i == 4 && js_global->proto == P_Object) { js_global->proto = pr; js_def_c(pr, "%tag", jstrv(js_atom_c("Window")), P_HIDE); }
        }
    }
    tag_protos = js_obj_new(0, C_OBJ);
    static const char *tags[] = { "div", "Div", "input", "Input", "button", "Button", "a", "Anchor", "img", "Image", "form", "Form",
        "select", "Select", "textarea", "TextArea", "canvas", "Canvas", "span", "Span", "template", "Template", "li", "LI",
        "table", "Table", "script", "Script", "iframe", "IFrame", "video", "Video", "audio", "Audio", "style", "Style", "link", "Link",
        "p", "Paragraph", "body", "Body", "head", "Head", "html", "Html", "slot", "Slot", "option", "Option", "label", "Label",
        "ul", "UList", "ol", "OList", "h1", "Heading", "h2", "Heading", "h3", "Heading", "h4", "Heading", "meta", "Meta",
        "title", "Title", "br", "BR", "hr", "HR", "pre", "Pre", "source", "Source", "tr", "TableRow", "td", "TableCell",
        "th", "TableCell", "dialog", "Dialog", "picture", "Picture", "unknown", "Unknown",
        "area", "Area", "base", "Base", "object", "Object", "embed", "Embed", "fieldset", "FieldSet", "output", "Output",
        "progress", "Progress", "meter", "Meter", "optgroup", "OptGroup", "legend", "Legend", "track", "Track", "details", "Details",
        "data", "Data", "param", "Param", "map", "Map", "frame", "Frame", 0 };
    for (int i = 0; tags[i]; i += 2) {
        char cn[48]; ksprintf(cn, "HTML%sElement", tags[i + 1]);
        jv old = js_get_c(jobjv(js_global), cn);
        struct jobj *pr;
        if (old.t == JO) pr = js_get_c(old, "prototype").u.o;
        else {
            pr = js_obj_new(P_HTMLEl, C_OBJ);
            struct jobj *c = js_fn_native(cn, m_nothing, 0, js_undef);
            js_def_c(c, "prototype", jobjv(pr), P_HIDE); js_def_c(pr, "constructor", jobjv(c), P_HIDE);
            js_def_c(js_global, cn, jobjv(c), P_HIDE);
        }
        if (strcmp(tags[i], "unknown")) js_def_c(tag_protos, tags[i], jobjv(pr), 0);
    }
    for (int i = 0; tag_keys[i].k; i++) {               /* (4.1) свойства, которые есть только у некоторых тегов */
        const char *t = tag_keys[i].tags;
        while (*t) {
            char tn[16]; int l = 0;
            while (*t && *t != ' ' && l < 15) tn[l++] = *t++;
            tn[l] = 0; while (*t == ' ') t++;
            jv pr = js_get_c(jobjv(tag_protos), tn);
            if (pr.t == JO) acc_def(pr.u.o, tag_keys[i].k);
        }
    }
    { jv vp = js_get_c(js_get_c(jobjv(js_global), "HTMLVideoElement"), "prototype"); struct jobj *c = js_fn_native("HTMLMediaElement", m_nothing, 0, js_undef);
      js_def_c(c, "prototype", vp, P_HIDE); js_def_c(js_global, "HTMLMediaElement", jobjv(c), P_HIDE); }
    js_doc = node_new(9, 0);
    js_def_c(js_global, "document", jobjv(js_doc), P_HIDE);
    {   /* (4.1) document.all — как в браузерах: есть, но typeof "undefined", ложно и == undefined (а === нет).
           Без него защита Polymer считала undefined === document.all и портила пустые значения ("zClosurez") */
        struct jobj *all = js_fn_native("HTMLAllCollection", d_all, 1, js_undef);
        js_def_c(P_Doc, "all", jobjv(all), P_HIDE); js_dda = all; }
    { struct jobj *c = js_fn_native("Audio", g_Audio, 1, js_undef); js_def_c(c, "prototype", js_get_c(js_get_c(jobjv(js_global), "HTMLAudioElement"), "prototype"), P_HIDE); js_def_c(js_global, "Audio", jobjv(c), P_HIDE);
      c = js_fn_native("Image", g_Image, 2, js_undef); js_def_c(c, "prototype", js_get_c(js_get_c(jobjv(js_global), "HTMLImageElement"), "prototype"), P_HIDE); js_def_c(js_global, "Image", jobjv(c), P_HIDE); }
    static const struct { const char *n; jnative f; } dm[] = {
        { "createElement", d_createElement }, { "createElementNS", d_createElementNS }, { "createTextNode", d_createTextNode },
        { "createComment", d_createComment }, { "createDocumentFragment", d_createFragment }, { "createEvent", d_createEvent },
        { "getElementsByName", m_getElementsByName }, { "write", d_write }, { "writeln", d_write },
        { "hasFocus", d_hasFocus }, { "execCommand", d_execCommand }, { "open", m_nothing }, { "close", m_nothing },
        { "importNode", d_importNode }, { "adoptNode", d_adoptNode }, { "elementFromPoint", m_nothing }, { 0, 0 } };
    for (int i = 0; dm[i].n; i++) js_method(P_Doc, dm[i].n, dm[i].f, 1);
    win_ls = jobjv(js_obj_new(0, C_OBJ));
    js_method(js_global, "addEventListener", w_addEventListener, 2);
    js_method(js_global, "removeEventListener", w_removeEventListener, 2);
    js_method(js_global, "dispatchEvent", w_dispatchEvent, 1);
    js_method(js_global, "getComputedStyle", w_getComputedStyle, 1);
    static const char *evs[] = { "Event", "CustomEvent", "MouseEvent", "KeyboardEvent", "InputEvent", "FocusEvent", "UIEvent", "PointerEvent", "TouchEvent", "SubmitEvent", "ErrorEvent", "MessageEvent",
        "AnimationEvent", "TransitionEvent", "PopStateEvent", "HashChangeEvent", "ProgressEvent", "WheelEvent", "DragEvent", "ClipboardEvent",
        "CompositionEvent", "StorageEvent", "PageTransitionEvent", "BeforeUnloadEvent", "PromiseRejectionEvent", "SecurityPolicyViolationEvent",
        "MediaQueryListEvent", "ToggleEvent", "DeviceOrientationEvent", "DeviceMotionEvent", "GamepadEvent", "BeforeInputEvent", "TrackEvent", 0 };
    struct jobj *evp = js_obj_new(P_Object, C_OBJ);
    js_method(evp, "preventDefault", ev_prevent, 0); js_method(evp, "stopPropagation", ev_stop, 0);
    js_method(evp, "stopImmediatePropagation", ev_stopnow, 0); js_method(evp, "composedPath", ev_path, 0);
    js_method(evp, "initEvent", ev_init, 3); js_method(evp, "initCustomEvent", ev_init, 4);
    js_method(js_global, "__rjs_mut_on", g_mut_on, 0);
    for (int i = 0; evs[i]; i++) {
        struct jobj *c = js_fn_native(evs[i], ev_ctor, 1, js_undef);
        c->x.nat.data = jobjv(c);
        js_def_c(c, "prototype", jobjv(evp), P_HIDE);
        js_def_c(js_global, evs[i], jobjv(c), P_HIDE);
    }
}
void js_dom_mark(void)
{
    if (js_doc) js_mark_value(jobjv(js_doc));
    if (rjs_tab) js_mark_value(jobjv(rjs_tab));
    if (cur_script) js_mark_value(jobjv(cur_script));
    js_mark_value(win_ls);
    if (tag_protos) js_mark_value(jobjv(tag_protos));
    if (P_Node) { js_mark_value(jobjv(P_Node)); js_mark_value(jobjv(P_HTMLEl)); js_mark_value(jobjv(P_Doc)); js_mark_value(jobjv(P_Frag)); js_mark_value(jobjv(P_Text)); }
    if (P_Style) { js_mark_value(jobjv(P_Style)); js_mark_value(jobjv(P_CList)); js_mark_value(jobjv(P_DSet)); js_mark_value(jobjv(P_Element)); }
}
