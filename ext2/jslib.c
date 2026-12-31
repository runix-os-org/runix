/* Runix JS: встроенные объекты — Object, Function, Array, String, Number, Math, Date,
   Error, Map, Set, Promise, таймеры, console, кодирование адресов */
#include "js.h"

static const void *mchr(const void *p, int c, unsigned n) { const u8 *q = p; for (unsigned i = 0; i < n; i++) if (q[i] == (u8)c) return q + i; return 0; }
#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data

static struct jobj *mk_ctor(const char *name, jnative f, struct jobj *proto)
{
    struct jobj *c = js_fn_native(name, f, 1, js_undef);
    if (proto) { js_def_c(c, "prototype", jobjv(proto), P_HIDE); js_def_c(proto, "constructor", jobjv(c), P_HIDE); }
    js_def_c(js_global, name, jobjv(c), P_HIDE);
    return c;
}
static struct jobj *arr_this(jv self)
{
    if (self.t == JO && (self.u.o->cls == C_ARR || self.u.o->cls == C_ARGS)) return self.u.o;
    js_throw_err("TypeError", "this method needs an array");
}
static jv *raw_arr(int n) { return (jv *)((struct gch *)js_alloc(sizeof(struct gch) + (n ? n : 1) * sizeof(jv), G_RAW) + 1); }
static int rel_index(jv v, int len, int dflt)            /* отрицательный — от конца */
{
    if (v.t == JU) return dflt;
    f64 d = js_tonum(v);
    if (js_isnan(d)) d = 0;
    if (d < 0) { d += len; if (d < 0) d = 0; }
    if (d > len) d = len;
    return (int)d;
}

/* ================= Object ================= */
NATIVE(obj_ctor) { UNUSED; jv v = ARG(0); if (v.t == JU || v.t == JNULL) return jobjv(js_obj_new(P_Object, C_OBJ)); return jobjv(js_toobj(v)); }
NATIVE(obj_keys) { UNUSED; return js_keys(jobjv(js_toobj(ARG(0))), 1); }
NATIVE(obj_values)
{
    UNUSED; jv o = jobjv(js_toobj(ARG(0)));
    jv ks = js_keys(o, 1);
    struct jobj *r = js_arr_new(ks.u.o->alen);
    for (int i = 0; i < ks.u.o->alen; i++) r->a[r->alen++] = js_get(o, ks.u.o->a[i].u.s);
    return jobjv(r);
}
NATIVE(obj_entries)
{
    UNUSED; jv o = jobjv(js_toobj(ARG(0)));
    jv ks = js_keys(o, 1);
    struct jobj *r = js_arr_new(ks.u.o->alen);
    for (int i = 0; i < ks.u.o->alen; i++) {
        struct jobj *p = js_arr_new(2);
        p->a[0] = ks.u.o->a[i]; p->a[1] = js_get(o, ks.u.o->a[i].u.s); p->alen = 2;
        r->a[r->alen++] = jobjv(p);
    }
    return jobjv(r);
}
NATIVE(obj_assign)
{
    UNUSED; jv t = ARG(0);
    if (t.t != JO) t = jobjv(js_toobj(t));
    for (int i = 1; i < n; i++) {
        if (a[i].t != JO && a[i].t != JS) continue;
        jv ks = js_keys(a[i], 1);
        for (int k = 0; k < ks.u.o->alen; k++) js_set(t, ks.u.o->a[k].u.s, js_get(a[i], ks.u.o->a[k].u.s));
    }
    return t;
}
static void define_prop(jv o, struct jstr *k, jv d);
NATIVE(obj_create)
{
    UNUSED; struct jobj *o = js_obj_new(ARG(0).t == JO ? ARG(0).u.o : 0, C_OBJ);
    if (ARG(1).t == JO) {                                /* (4.4) описания свойств — полностью: get/set, writable... (BotGuard) */
        jv ks = js_keys(ARG(1), 1);
        for (int i = 0; i < ks.u.o->alen; i++) {
            jv d = js_get(ARG(1), ks.u.o->a[i].u.s);
            if (d.t == JO) define_prop(jobjv(o), ks.u.o->a[i].u.s, d);
        }
    }
    return jobjv(o);
}
NATIVE(obj_freeze) { UNUSED; if (ARG(0).t == JO) ARG(0).u.o->ext = 1; return ARG(0); }
NATIVE(obj_freeze2) { struct jobj *o = ARG(0).t == JO ? ARG(0).u.o : 0; if (o) for (int i = 0; i < o->np; i++) if (!(o->p[i].fl & P_GET)) o->p[i].fl |= P_CONST; return obj_freeze(self, a, n, data); }   /* (4.7) freeze: и старые поля не меняются */
NATIVE(obj_isfrozen) { UNUSED; return jbool(ARG(0).t != JO || ARG(0).u.o->ext == 1); }
NATIVE(obj_getproto) { UNUSED; struct jobj *o = js_toobj(ARG(0)); return o->proto ? jobjv(o->proto) : js_null; }
NATIVE(obj_setproto) { UNUSED; if (ARG(0).t == JO) js_set_proto(ARG(0).u.o, ARG(1).t == JO ? ARG(1).u.o : 0); return ARG(0); }
static void define_prop(jv o, struct jstr *k, jv d)
{
    if (o.t != JO) js_throw_err("TypeError", "Object.defineProperty called on non-object");
    if (d.t != JO) js_throw_err("TypeError", "Property description must be an object");
    jv g = js_get_c(d, "get"), s = js_get_c(d, "set");
    k = js_atom(k);
    struct jprop *p = js_own(o.u.o, k);
    /* (4.0) как в JS: поля, которых нет в описании, остаются прежними; get: undefined — убирает геттер */
    int has_g = js_has(d, js_atom_c("get")), has_s = js_has(d, js_atom_c("set")), has_e = js_has(d, js_atom_c("enumerable"));
    int fl = has_e ? (js_truthy(js_get_c(d, "enumerable")) ? 0 : P_HIDE) : p ? (p->fl & P_HIDE) : P_HIDE;
    if (has_g || has_s) {
        int was_acc = p && (p->fl & P_GET);
        jv ng = has_g ? (js_callable(g) ? g : js_undef) : was_acc ? js_acc_get(p) : js_undef;
        struct jobj *ns = has_s ? (js_callable(s) ? s.u.o : 0) : was_acc ? js_acc_setter(p) : 0;
        js_def(o.u.o, k, ng, P_GET | fl);
        p = js_own(o.u.o, k);
        js_acc_put(p, 1, ns ? jobjv(ns) : js_undef);
        return;
    }
    jv v = js_get_c(d, "value");
    if (p && !js_has(d, js_atom_c("value"))) { p->fl = (p->fl & ~P_HIDE) | fl; return; }
    if (o.u.o->cls == C_ARR && js_index_of(k) >= 0) { js_set(o, k, v); return; }
    js_def(o.u.o, k, v, fl | (js_truthy(js_get_c(d, "writable")) ? 0 : 0));
}
NATIVE(obj_defprop) { UNUSED; define_prop(ARG(0), js_key(ARG(1)), ARG(2)); return ARG(0); }
NATIVE(obj_defprops)
{
    UNUSED; jv ks = js_keys(ARG(1), 1);
    for (int i = 0; i < ks.u.o->alen; i++) define_prop(ARG(0), ks.u.o->a[i].u.s, js_get(ARG(1), ks.u.o->a[i].u.s));
    return ARG(0);
}
NATIVE(obj_getownnames)
{
    UNUSED; struct jobj *o = js_toobj(ARG(0)), *r = js_arr_new(0);
    if (o->cls == C_ARR) { for (int i = 0; i < o->alen; i++) js_arr_push(r, jstrv(js_tostr(jnum(i)))); js_arr_push(r, jstrv(js_atom_c("length"))); }
    for (int i = 0; i < o->np; i++) if (o->p[i].k->d[0] != '%') js_arr_push(r, jstrv(o->p[i].k));
    return jobjv(r);
}
NATIVE(obj_getowndesc)
{
    UNUSED; if (ARG(0).t != JO) return js_undef;
    struct jprop *p = js_own(ARG(0).u.o, js_key(ARG(1)));
    if (!p) return js_undef;
    struct jobj *d = js_obj_new(P_Object, C_OBJ);
    if (p->fl & P_GET) { struct jobj *st = js_acc_setter(p); js_def_c(d, "get", js_acc_get(p), 0); js_def_c(d, "set", st ? jobjv(st) : js_undef, 0); }
    else { js_def_c(d, "value", p->v, 0); js_def_c(d, "writable", js_true, 0); }
    js_def_c(d, "enumerable", jbool(!(p->fl & P_HIDE)), 0);
    js_def_c(d, "configurable", js_true, 0);
    return jobjv(d);
}
NATIVE(obj_fromentries)
{
    UNUSED; struct jobj *o = js_obj_new(P_Object, C_OBJ);
    int cnt; jv l = js_iter_list(ARG(0), &cnt);
    for (int i = 0; i < cnt; i++) { jv p = l.u.o->a[i]; js_def(o, js_key(js_get_idx(p, jnum(0))), js_get_idx(p, jnum(1)), 0); }
    return jobjv(o);
}
NATIVE(obj_is) { UNUSED; jv x = ARG(0), y = ARG(1); if (x.t == JN && y.t == JN && js_isnan(x.u.n) && js_isnan(y.u.n)) return js_true; if (x.t == JN && y.t == JN && x.u.n == 0 && y.u.n == 0) return jbool((1 / x.u.n < 0) == (1 / y.u.n < 0)); return jbool(js_strict_eq(x, y)); }
NATIVE(op_hasown)
{
    UNUSED; if (self.t != JO) return js_false;
    struct jstr *k = js_key(ARG(0));
    struct jobj *o = self.u.o;
    if ((o->cls == C_ARR || o->cls == C_ARGS) && js_index_of(k) >= 0) return jbool(js_index_of(k) < o->alen);
    /* (4.1) у элемента — тоже только свои свойства (раньше вся цепочка: Polymer думал, что data задано, и считал с undefined) */
    return jbool(js_own(o, k) != 0);
}
NATIVE(obj_hasown2) { UNUSED; return op_hasown(ARG(0), a + 1, n - 1, data); }
NATIVE(op_tostring)
{
    UNUSED;
    if (self.t == JU) return jstrv(js_str_c("[object Undefined]"));
    if (self.t == JNULL) return jstrv(js_str_c("[object Null]"));
    if (self.t == JO && self.u.o->cls == C_ARR) return jstrv(js_str_c("[object Array]"));
    if (self.t == JO && self.u.o->cls == C_ERR) { jv f = js_get_c(self, "toString"); (void)f; }
    if (js_callable(self)) return jstrv(js_str_c("[object Function]"));
    if (self.t == JO && self.u.o->cls == C_DATE) return jstrv(js_str_c("[object Date]"));
    /* (4.0) как в браузере: по виду объекта и Symbol.toStringTag */
    if (self.t == JS) return jstrv(js_str_c("[object String]"));
    if (self.t == JN) return jstrv(js_str_c("[object Number]"));
    if (self.t == JB) return jstrv(js_str_c("[object Boolean]"));
    if (self.t == JO) {
        jv tg = js_get_c(self, "%tag");
        if (tg.t == JS) { char b[96]; ksprintf(b, "[object %.80s]", tg.u.s->d); return jstrv(js_str_c(b)); }
        switch (self.u.o->cls) {
        case C_RE: return jstrv(js_str_c("[object RegExp]"));
        case C_ERR: return jstrv(js_str_c("[object Error]"));
        case C_ARGS: return jstrv(js_str_c("[object Arguments]"));
        case C_MAP: return jstrv(js_str_c("[object Map]"));
        case C_SET: return jstrv(js_str_c("[object Set]"));
        case C_PROM: return jstrv(js_str_c("[object Promise]"));
        case C_EL: {
            jv c = js_get_c(self, "constructor"), nm = c.t == JO ? js_get_c(c, "name") : js_undef;
            if (nm.t == JS && nm.u.s->len) { char b[96]; ksprintf(b, "[object %.80s]", nm.u.s->d); return jstrv(js_str_c(b)); }
            break;
        }
        }
    }
    return jstrv(js_str_c("[object Object]"));
}
NATIVE(op_valueof) { UNUSED; return self.t == JO && self.u.o->cls == C_BOX ? self.u.o->x.box : self; }
NATIVE(op_isproto)
{
    UNUSED; if (self.t != JO || ARG(0).t != JO) return js_false;
    for (struct jobj *o = ARG(0).u.o->proto; o; o = o->proto) if (o == self.u.o) return js_true;
    return js_false;
}

/* ================= Function ================= */
NATIVE(fn_call) { UNUSED; return js_call(self, ARG(0), n > 1 ? a + 1 : 0, n > 1 ? n - 1 : 0); }
NATIVE(fn_apply)
{
    UNUSED; jv args = ARG(1);
    if (args.t == JU || args.t == JNULL) return js_call(self, ARG(0), 0, 0);
    int cnt; jv l = js_iter_list(args, &cnt);
    return js_call(self, ARG(0), l.u.o->a, cnt);
}
NATIVE(fn_bind)
{
    UNUSED; if (!js_callable(self)) js_throw_err("TypeError", "Bind must be called on a function");
    struct jobj *b = js_obj_new(P_Function, C_BOUND);
    b->x.bnd.target = self.u.o; b->x.bnd.self = ARG(0);
    b->x.bnd.n = n > 1 ? n - 1 : 0;
    if (b->x.bnd.n) { b->x.bnd.args = raw_arr(b->x.bnd.n); for (int i = 1; i < n; i++) b->x.bnd.args[i - 1] = a[i]; }
    return jobjv(b);
}
/* (4.4) как в браузерах: встроенные — "function max() { [native code] }" (сайты так проверяют, что функция настоящая) */
NATIVE(fn_tostring)
{
    UNUSED; char b[160];
    if (self.t == JO && (self.u.o->cls == C_NATIVE || self.u.o->cls == C_BOUND)) {
        jv nm = js_get(self, js_atom_c("name"));
        ksprintf(b, "function %.100s() {\n    [native code]\n}", nm.t == JS ? nm.u.s->d : "");
        return jstrv(js_str_c(b));
    }
    if (self.t == JO && self.u.o->cls == C_FUNC) {
        extern int js_fn_src(struct node *f, const char **p);
        const char *src; int l = js_fn_src(self.u.o->x.f.fn, &src);
        if (l > 0) return jstrv(js_str_new(src, l));     /* настоящий текст функции, как в браузерах */
        jv nm = js_get(self, js_atom_c("name"));
        ksprintf(b, "function %.100s() { [code] }", nm.t == JS ? nm.u.s->d : "");
        return jstrv(js_str_c(b));
    }
    js_throw_err("TypeError", "Function.prototype.toString requires that 'this' be a Function");
}
NATIVE(fn_ctor)
{
    UNUSED;
    if (!n) return js_new_function("", 0, "", 0);
    struct jstr *params = js_atom_c("");
    for (int i = 0; i < n - 1; i++) { if (i) params = js_str_cat(params, js_atom_c(",")); params = js_str_cat(params, js_tostr(a[i])); }
    struct jstr *body = js_tostr(a[n - 1]);
    char *pc = js_ast_alloc(params->len + 1), *bc = js_ast_alloc(body->len + 1);
    memcpy(pc, params->d, params->len); memcpy(bc, body->d, body->len);
    return js_new_function(pc, params->len, bc, body->len);
}

/* ================= Array ================= */
NATIVE(arr_ctor)
{
    UNUSED;
    if (n == 1 && a[0].t == JN) {
        int len = js_toint(a[0]);
        if (len < 0 || len != a[0].u.n) js_throw_err("RangeError", "Invalid array length");
        struct jobj *r = js_arr_new(len); js_arr_set_len(r, len); return jobjv(r);
    }
    struct jobj *r = js_arr_new(n);
    for (int i = 0; i < n; i++) r->a[i] = a[i];
    r->alen = n;
    return jobjv(r);
}
NATIVE(arr_isarray) { UNUSED; return jbool(jis_obj(ARG(0), C_ARR)); }
NATIVE(arr_from)
{
    UNUSED; jv src = ARG(0), fn = ARG(1);
    struct jobj *r = js_arr_new(0);
    if (src.t == JU || src.t == JNULL) return jobjv(r);
    int cnt; jv l;
    if (src.t == JO && src.u.o->cls != C_ARR && src.u.o->cls != C_MAP && src.u.o->cls != C_SET && js_get_c(src, "%iter").t == JU && js_get_c(src, "next").t == JU) {
        cnt = js_toint(js_get_c(src, "length"));        /* {length: 3} */
        if (cnt < 0) cnt = 0;
        if (cnt > 1000000) cnt = 1000000;
        for (int i = 0; i < cnt; i++) js_arr_push(r, js_get_idx(src, jnum(i)));
    } else {
        l = js_iter_list(src, &cnt);
        for (int i = 0; i < cnt; i++) js_arr_push(r, l.u.o->a[i]);
    }
    if (self.t == JO && self.u.o->cls == C_FUNC) { jv p = js_get_c(self, "prototype"); if (p.t == JO) r->proto = p.u.o; }   /* (4.7) class S extends Array: S.from() */
    if (js_callable(fn)) for (int i = 0; i < r->alen; i++) { jv args[2] = { r->a[i], jnum(i) }; r->a[i] = js_call(fn, js_undef, args, 2); }
    return jobjv(r);
}
NATIVE(arr_of) { UNUSED; struct jobj *r = js_arr_new(n); for (int i = 0; i < n; i++) r->a[i] = a[i]; r->alen = n; return jobjv(r); }
NATIVE(arr_push) { UNUSED; struct jobj *o = arr_this(self); for (int i = 0; i < n; i++) js_arr_push(o, a[i]); return jnum(o->alen); }
NATIVE(arr_pop) { UNUSED; struct jobj *o = arr_this(self); if (!o->alen) return js_undef; jv v = o->a[--o->alen]; o->a[o->alen] = js_undef; return v; }
NATIVE(arr_shift)
{
    UNUSED; struct jobj *o = arr_this(self);
    if (!o->alen) return js_undef;
    jv v = o->a[0];
    memmove(o->a, o->a + 1, (o->alen - 1) * sizeof(jv));
    o->a[--o->alen] = js_undef;
    return v;
}
NATIVE(arr_unshift)
{
    UNUSED; struct jobj *o = arr_this(self);
    int old = o->alen;
    js_arr_set_len(o, old + n);
    memmove(o->a + n, o->a, old * sizeof(jv));
    for (int i = 0; i < n; i++) o->a[i] = a[i];
    return jnum(o->alen);
}
NATIVE(arr_slice)
{
    UNUSED;
    if (self.t == JS) return js_undef;
    struct jobj *o = arr_this(self);
    int len = o->alen, b = rel_index(ARG(0), len, 0), e = rel_index(ARG(1), len, len);
    struct jobj *r = js_arr_new(e > b ? e - b : 0);
    for (int i = b; i < e; i++) r->a[r->alen++] = o->a[i];
    return jobjv(r);
}
NATIVE(arr_splice)
{
    UNUSED; struct jobj *o = arr_this(self);
    int len = o->alen, start = rel_index(ARG(0), len, 0);
    int del = n < 2 ? len - start : js_toint(ARG(1));
    if (n == 0) del = 0;
    if (del < 0) del = 0;
    if (del > len - start) del = len - start;
    if (len > o->alen) {                                 /* (4.6) valueOf() аргумента укоротил сам массив */
        len = o->alen; if (start > len) start = len; if (del > len - start) del = len - start;
    }
    int ins = n > 2 ? n - 2 : 0;
    struct jobj *r = js_arr_new(del);
    for (int i = 0; i < del; i++) r->a[r->alen++] = o->a[start + i];
    int nl = len - del + ins;
    if (nl > len) js_arr_set_len(o, nl);
    memmove(o->a + start + ins, o->a + start + del, (len - start - del) * sizeof(jv));
    for (int i = 0; i < ins; i++) o->a[start + i] = a[2 + i];
    js_arr_set_len(o, nl);
    return jobjv(r);
}
NATIVE(arr_concat)
{
    UNUSED; struct jobj *r = js_arr_new(0);
    jv all[1]; (void)all;
    for (int k = -1; k < n; k++) {
        jv v = k < 0 ? self : a[k];
        if (jis_obj(v, C_ARR) || jis_obj(v, C_ARGS)) for (int i = 0; i < v.u.o->alen; i++) js_arr_push(r, v.u.o->a[i]);
        else js_arr_push(r, v);
    }
    return jobjv(r);
}
static struct jstr *join(struct jobj *o, struct jstr *sep, int depth)
{
    if (depth > 20) return js_atom_c("");
    int total = 0, cnt = o->alen;                         /* (4.6) toString() элемента мог удлинить массив — писали за parts */
    struct jstr **parts = (struct jstr **)raw_arr(cnt);
    for (int i = 0; i < cnt; i++) {
        jv v = i < o->alen ? o->a[i] : js_undef;
        struct jstr *s = v.t == JU || v.t == JNULL ? js_atom_c("") : jis_obj(v, C_ARR) ? join(v.u.o, js_atom_c(","), depth + 1) : js_tostr(v);
        parts[i] = s; total += s->len + (i ? sep->len : 0);
    }
    struct jstr *r = js_str_new("", 0);
    if (total) {
        r = js_alloc(sizeof(struct jstr) + total + 1, G_STR);
        r->len = total; r->ascii = 1;
        int k = 0;
        for (int i = 0; i < cnt; i++) {
            if (i) { memcpy(r->d + k, sep->d, sep->len); k += sep->len; if (!sep->ascii) r->ascii = 0; }
            memcpy(r->d + k, parts[i]->d, parts[i]->len); k += parts[i]->len;
            if (!parts[i]->ascii) r->ascii = 0;
        }
        r->d[k] = 0;
    }
    return r;
}
NATIVE(arr_join) { UNUSED; return jstrv(join(arr_this(self), ARG(0).t == JU ? js_atom_c(",") : js_tostr(ARG(0)), 0)); }
NATIVE(arr_tostring) { UNUSED; if (!jis_obj(self, C_ARR)) return jstrv(js_atom_c("")); return jstrv(join(self.u.o, js_atom_c(","), 0)); }
NATIVE(arr_reverse)
{
    UNUSED; struct jobj *o = arr_this(self);
    for (int i = 0, j = o->alen - 1; i < j; i++, j--) { jv t = o->a[i]; o->a[i] = o->a[j]; o->a[j] = t; }
    return self;
}
static int same_zero(jv x, jv y) { if (x.t == JN && y.t == JN && js_isnan(x.u.n) && js_isnan(y.u.n)) return 1; return js_strict_eq(x, y); }
NATIVE(arr_indexof)
{
    UNUSED; struct jobj *o = arr_this(self);
    for (int i = rel_index(ARG(1), o->alen, 0); i < o->alen; i++) if (!js_is_hole(o->a[i]) && js_strict_eq(o->a[i], ARG(0))) return jnum(i);
    return jnum(-1);
}
NATIVE(arr_lastindexof)
{
    UNUSED; struct jobj *o = arr_this(self);
    for (int i = o->alen - 1; i >= 0; i--) if (!js_is_hole(o->a[i]) && js_strict_eq(o->a[i], ARG(0))) return jnum(i);
    return jnum(-1);
}
NATIVE(arr_includes)
{
    UNUSED; struct jobj *o = arr_this(self);
    for (int i = rel_index(ARG(1), o->alen, 0); i < o->alen; i++) if (same_zero(o->a[i], ARG(0))) return js_true;
    return js_false;
}
/* перебор с функцией: kind 0 forEach, 1 map, 2 filter, 3 some, 4 every, 5 find, 6 findIndex, 7 findLast, 8 findLastIndex */
static jv iterate(jv self, jv *a, int n, int kind)
{
    struct jobj *o = arr_this(self);
    jv fn = ARG(0), th = ARG(1);
    if (!js_callable(fn)) js_throw_err("TypeError", "callback is not a function");
    struct jobj *r = kind == 1 ? js_arr_new(o->alen) : kind == 2 ? js_arr_new(0) : 0;
    if (kind == 1) js_arr_set_len(r, o->alen);
    int len = o->alen;
    int back = kind == 7 || kind == 8;
    for (int k = 0; k < len && k < o->alen; k++) {
        int i = back ? len - 1 - k : k;
        if (kind <= 4 && js_is_hole(o->a[i])) continue;     /* (4.0) дыры пропускаем (find — нет, как в JS) */
        jv args[3] = { o->a[i], jnum(i), self };
        if (js_is_hole(args[0])) args[0] = js_undef;
        jv v = js_call(fn, th, args, 3);
        switch (kind) {
        case 1: r->a[i] = v; break;
        case 2: if (js_truthy(v)) js_arr_push(r, args[0]); break;
        case 3: if (js_truthy(v)) return js_true; break;
        case 4: if (!js_truthy(v)) return js_false; break;
        case 5: case 7: if (js_truthy(v)) return args[0]; break;
        case 6: case 8: if (js_truthy(v)) return jnum(i); break;
        }
    }
    switch (kind) {
    case 1: case 2: return jobjv(r);
    case 3: return js_false;
    case 4: return js_true;
    case 6: case 8: return jnum(-1);
    default: return js_undef;
    }
}
NATIVE(arr_foreach) { UNUSED; return iterate(self, a, n, 0); }
NATIVE(arr_map) { UNUSED; return iterate(self, a, n, 1); }
NATIVE(arr_filter) { UNUSED; return iterate(self, a, n, 2); }
NATIVE(arr_some) { UNUSED; return iterate(self, a, n, 3); }
NATIVE(arr_every) { UNUSED; return iterate(self, a, n, 4); }
NATIVE(arr_find) { UNUSED; return iterate(self, a, n, 5); }
NATIVE(arr_findindex) { UNUSED; return iterate(self, a, n, 6); }
NATIVE(arr_findlast) { UNUSED; return iterate(self, a, n, 7); }
NATIVE(arr_findlastindex) { UNUSED; return iterate(self, a, n, 8); }
static jv reduce(jv self, jv *a, int n, int right)
{
    struct jobj *o = arr_this(self);
    jv fn = ARG(0);
    if (!js_callable(fn)) js_throw_err("TypeError", "callback is not a function");
    int len = o->alen, k = 0;
    jv acc;
    if (n >= 2) acc = a[1];
    else {
        while (k < len && js_is_hole(o->a[right ? len - 1 - k : k])) k++;
        if (k >= len) js_throw_err("TypeError", "Reduce of empty array with no initial value");
        acc = o->a[right ? len - 1 - k : k]; k++;
    }
    for (; k < len && k < o->alen + 0; k++) {
        int i = right ? len - 1 - k : k;
        if (js_is_hole(o->a[i])) continue;
        jv args[4] = { acc, o->a[i], jnum(i), self };
        acc = js_call(fn, js_undef, args, 4);
    }
    return acc;
}
NATIVE(arr_reduce) { UNUSED; return reduce(self, a, n, 0); }
NATIVE(arr_reduceright) { UNUSED; return reduce(self, a, n, 1); }
static jv sort_fn;
static int sort_cmp(jv x, jv y)
{
    if (x.t == JU) return y.t == JU ? 0 : 1;
    if (y.t == JU) return -1;
    if (js_callable(sort_fn)) {
        jv args[2] = { x, y };
        f64 d = js_tonum(js_call(sort_fn, js_undef, args, 2));
        return d < 0 ? -1 : d > 0 ? 1 : 0;
    }
    return js_str_cmp(js_tostr(x), js_tostr(y));
}
static void msort(jv *v, jv *tmp, int n)
{
    if (n < 2) return;
    if (n < 8) {                                         /* вставками */
        for (int i = 1; i < n; i++) { jv x = v[i]; int j = i - 1; while (j >= 0 && sort_cmp(v[j], x) > 0) { v[j + 1] = v[j]; j--; } v[j + 1] = x; }
        return;
    }
    int m = n / 2;
    msort(v, tmp, m); msort(v + m, tmp, n - m);
    int i = 0, j = m, k = 0;
    while (i < m && j < n) tmp[k++] = sort_cmp(v[j], v[i]) < 0 ? v[j++] : v[i++];
    while (i < m) tmp[k++] = v[i++];
    while (j < n) tmp[k++] = v[j++];
    memcpy(v, tmp, n * sizeof(jv));
}
NATIVE(arr_sort)
{
    UNUSED; struct jobj *o = arr_this(self);
    jv saved = sort_fn;
    sort_fn = ARG(0);
    js_root_add(&sort_fn);
    jv *tmp = raw_arr(o->alen);
    msort(o->a, tmp, o->alen);
    sort_fn = saved;
    return self;
}
NATIVE(arr_fill)
{
    UNUSED; struct jobj *o = arr_this(self);
    int b = rel_index(ARG(1), o->alen, 0), e = rel_index(ARG(2), o->alen, o->alen);
    for (int i = b; i < e; i++) o->a[i] = ARG(0);
    return self;
}
static void flat_into(struct jobj *r, struct jobj *o, int depth)
{
    JS_SP_CHECK();                                       /* a[0] = a; a.flat(Infinity) */
    for (int i = 0; i < o->alen; i++) {
        if (depth > 0 && jis_obj(o->a[i], C_ARR)) flat_into(r, o->a[i].u.o, depth - 1);
        else js_arr_push(r, o->a[i]);
    }
}
NATIVE(arr_flat) { UNUSED; struct jobj *r = js_arr_new(0); flat_into(r, arr_this(self), ARG(0).t == JU ? 1 : js_toint(ARG(0))); return jobjv(r); }
NATIVE(arr_flatmap) { UNUSED; jv m = arr_map(self, a, n, data); struct jobj *r = js_arr_new(0); flat_into(r, m.u.o, 1); return jobjv(r); }
NATIVE(arr_at) { UNUSED; struct jobj *o = arr_this(self); int i = js_toint(ARG(0)); if (i < 0) i += o->alen; return i >= 0 && i < o->alen ? o->a[i] : js_undef; }
NATIVE(arr_keys) { UNUSED; struct jobj *o = arr_this(self), *r = js_arr_new(o->alen); for (int i = 0; i < o->alen; i++) r->a[r->alen++] = jnum(i); return jobjv(r); }
NATIVE(arr_values) { UNUSED; return arr_slice(self, 0, 0, data); }
NATIVE(arr_entries)
{
    UNUSED; struct jobj *o = arr_this(self), *r = js_arr_new(o->alen);
    for (int i = 0; i < o->alen; i++) { struct jobj *p = js_arr_new(2); p->a[0] = jnum(i); p->a[1] = o->a[i]; p->alen = 2; r->a[r->alen++] = jobjv(p); }
    return jobjv(r);
}

/* ================= String ================= */
static struct jstr *this_str(jv self)
{
    if (self.t == JS) return self.u.s;
    if (self.t == JO && self.u.o->cls == C_BOX && self.u.o->x.box.t == JS) return self.u.o->x.box.u.s;
    return js_tostr(self);
}
NATIVE(str_ctor)
{
    UNUSED; struct jstr *s = n ? js_tostr(a[0]) : js_atom_c("");
    if (js_new_call == 1) { struct jobj *b = js_obj_new(P_String, C_BOX); b->x.box = jstrv(s); return jobjv(b); }
    return jstrv(s);
}
NATIVE(str_fromcharcode)
{
    UNUSED; char sb[256], *buf = n <= 60 ? sb : (char *)raw_arr(n * 4 / sizeof(jv) + 2); int k = 0;   /* (4.7) раньше после 1000 байт обрезалось */
    int cps = data.t == JN;                              /* fromCodePoint */
    for (int i = 0; i < n; i++) {
        unsigned c = js_touint(a[i]);
        if (!cps) c &= 0xFFFF; else if (c > 0x10FFFF) js_throw_err("RangeError", "Invalid code point");
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) {
            unsigned lo = js_touint(a[i + 1]) & 0xFFFF;
            if (lo >= 0xDC00 && lo < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i++; }
        }
        if (c < 0x80) buf[k++] = c;
        else if (c < 0x800) { buf[k++] = 0xC0 | c >> 6; buf[k++] = 0x80 | (c & 63); }
        else if (c < 0x10000) { buf[k++] = 0xE0 | c >> 12; buf[k++] = 0x80 | (c >> 6 & 63); buf[k++] = 0x80 | (c & 63); }
        else { buf[k++] = 0xF0 | c >> 18; buf[k++] = 0x80 | (c >> 12 & 63); buf[k++] = 0x80 | (c >> 6 & 63); buf[k++] = 0x80 | (c & 63); }
    }
    return jstrv(js_str_new(buf, k));
}
NATIVE(str_raw)
{
    UNUSED; jv raw = js_get_c(ARG(0), "raw");
    struct jstr *r = js_atom_c("");
    if (!jis_obj(raw, C_ARR)) return jstrv(r);
    for (int i = 0; i < raw.u.o->alen; i++) {
        r = js_str_cat(r, js_tostr(raw.u.o->a[i]));
        if (i + 1 < raw.u.o->alen && i + 1 < n) r = js_str_cat(r, js_tostr(a[i + 1]));
    }
    return jstrv(r);
}
NATIVE(str_charat) { UNUSED; struct jstr *s = this_str(self); int i = js_toint(ARG(0)); return js_uchar(s, i) < 0 ? jstrv(js_atom_c("")) : jstrv(js_usub(s, i, i + 1)); }
NATIVE(str_charcodeat) { UNUSED; int c = js_uchar(this_str(self), js_toint(ARG(0))); return c < 0 ? jnum(JS_NAN) : jnum(c > 0xFFFF ? 0xD800 + ((c - 0x10000) >> 10) : c); }
NATIVE(str_codepointat) { UNUSED; int c = js_uchar(this_str(self), js_toint(ARG(0))); return c < 0 ? js_undef : jnum(c); }
static int find_bytes(struct jstr *s, struct jstr *w, int from)
{
    for (int i = from; i + w->len <= s->len; i++) if (!memcmp(s->d + i, w->d, w->len)) return i;
    return -1;
}
int js_b2u(struct jstr *s, int b);
#define byte_to_u js_b2u
NATIVE(str_indexof)
{
    UNUSED; struct jstr *s = this_str(self), *w = js_tostr(ARG(0));
    int r = find_bytes(s, w, js_uoff(s, js_toint(ARG(1))));
    return jnum(r < 0 ? -1 : byte_to_u(s, r));
}
NATIVE(str_lastindexof)
{
    UNUSED; struct jstr *s = this_str(self), *w = js_tostr(ARG(0));
    int st = s->len - w->len;
    if (ARG(1).t != JU) { f64 f = js_tonum(ARG(1)); if (!js_isnan(f)) { int o = js_uoff(s, f < 0 ? 0 : js_toint(jnum(f))); if (o < st) st = o; } }   /* (4.7) откуда искать */
    for (int i = st; i >= 0; i--) if (!memcmp(s->d + i, w->d, w->len)) return jnum(byte_to_u(s, i));
    return jnum(-1);
}
NATIVE(str_includes) { UNUSED; struct jstr *s = this_str(self); return jbool(find_bytes(s, js_tostr(ARG(0)), js_uoff(s, js_toint(ARG(1)))) >= 0); }
NATIVE(str_startswith)
{
    UNUSED; struct jstr *s = this_str(self), *w = js_tostr(ARG(0));
    int off = js_uoff(s, js_toint(ARG(1)));
    return jbool(off + w->len <= s->len && !memcmp(s->d + off, w->d, w->len));
}
NATIVE(str_endswith)
{
    UNUSED; struct jstr *s = this_str(self), *w = js_tostr(ARG(0));
    int end = ARG(1).t == JU ? s->len : js_uoff(s, js_toint(ARG(1)));
    return jbool(end >= w->len && !memcmp(s->d + end - w->len, w->d, w->len));
}
NATIVE(str_slice)
{
    UNUSED; struct jstr *s = this_str(self); int len = js_ulen(s);
    int b = rel_index(ARG(0), len, 0), e = rel_index(ARG(1), len, len);
    return jstrv(e > b ? js_usub(s, b, e) : js_atom_c(""));
}
NATIVE(str_substring)
{
    UNUSED; struct jstr *s = this_str(self); int len = js_ulen(s);
    int b = js_toint(ARG(0)), e = ARG(1).t == JU ? len : js_toint(ARG(1));
    if (b < 0) b = 0;
    if (e < 0) e = 0;
    if (b > len) b = len;
    if (e > len) e = len;
    if (b > e) { int t = b; b = e; e = t; }
    return jstrv(js_usub(s, b, e));
}
NATIVE(str_substr)
{
    UNUSED; struct jstr *s = this_str(self); int len = js_ulen(s);
    int b = rel_index(ARG(0), len, 0), l = ARG(1).t == JU ? len - b : js_toint(ARG(1));
    if (l < 0) l = 0;
    if (b + l > len) l = len - b;
    return jstrv(js_usub(s, b, b + l));
}
static struct jstr *change_case(struct jstr *s, int up)
{
    struct jstr *r = js_str_new(s->d, s->len);
    u8 *d = (u8 *)r->d;
    for (int i = 0; i < r->len; i++) {
        if (d[i] < 0x80) { if (up && d[i] >= 'a' && d[i] <= 'z') d[i] -= 32; if (!up && d[i] >= 'A' && d[i] <= 'Z') d[i] += 32; continue; }
        if ((d[i] == 0xD0 || d[i] == 0xD1) && i + 1 < r->len) {   /* кириллица */
            unsigned c = (d[i] & 31) << 6 | (d[i + 1] & 63);
            if (up) { if (c >= 0x430 && c <= 0x44F) c -= 0x20; else if (c >= 0x450 && c <= 0x45F) c -= 0x50; }
            else { if (c >= 0x410 && c <= 0x42F) c += 0x20; else if (c >= 0x400 && c <= 0x40F) c += 0x50; }
            d[i] = 0xC0 | c >> 6; d[i + 1] = 0x80 | (c & 63);
            i++;
        }
    }
    return r;
}
NATIVE(str_upper) { UNUSED; return jstrv(change_case(this_str(self), 1)); }
NATIVE(str_lower) { UNUSED; return jstrv(change_case(this_str(self), 0)); }
static int is_ws(u8 c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static jv trim(jv self, int l, int r)
{
    struct jstr *s = this_str(self);
    int b = 0, e = s->len;
    /* (4.7) и неразрывный пробел (C2 A0), и метка BOM (EF BB BF) */
    if (l) while (b < e) { const u8 *q = (const u8 *)s->d + b; if (is_ws(*q)) b++; else if (e - b >= 2 && q[0] == 0xC2 && q[1] == 0xA0) b += 2; else if (e - b >= 3 && q[0] == 0xEF && q[1] == 0xBB && q[2] == 0xBF) b += 3; else break; }
    if (r) while (e > b) { const u8 *q = (const u8 *)s->d + e; if (is_ws(q[-1])) e--; else if (e - b >= 2 && q[-2] == 0xC2 && q[-1] == 0xA0) e -= 2; else if (e - b >= 3 && q[-3] == 0xEF && q[-2] == 0xBB && q[-1] == 0xBF) e -= 3; else break; }
    return jstrv(js_str_new(s->d + b, e - b));
}
NATIVE(str_trim) { UNUSED; return trim(self, 1, 1); }
NATIVE(str_trimstart) { UNUSED; return trim(self, 1, 0); }
NATIVE(str_trimend) { UNUSED; return trim(self, 0, 1); }
NATIVE(str_repeat)
{
    UNUSED; struct jstr *s = this_str(self); int k = js_toint(ARG(0));
    if (k < 0 || (u64)(u32)k * (u32)s->len > 8000000u) js_throw_err("RangeError", "Invalid count value");
    struct jstr *r = js_alloc(sizeof(struct jstr) + s->len * k + 1, G_STR);
    r->len = s->len * k; r->ascii = s->ascii;
    for (int i = 0; i < k; i++) memcpy(r->d + i * s->len, s->d, s->len);
    r->d[r->len] = 0;
    return jstrv(r);
}
static jv pad(jv self, jv *a, int n, int start)
{
    struct jstr *s = this_str(self);
    int want = js_toint(ARG(0)), have = js_ulen(s);
    struct jstr *f = ARG(1).t == JU ? js_atom_c(" ") : js_tostr(ARG(1));
    if (want <= have || !f->len) return jstrv(s);
    if (want > 8000000) js_throw_err("RangeError", "Invalid string length");
    struct jstr *p = f;
    while (js_ulen(p) < want - have) p = js_str_cat(p, p);   /* (4.6) удваиваем: по одной букве до миллиона — часы */
    p = js_usub(p, 0, want - have);
    return jstrv(start ? js_str_cat(p, s) : js_str_cat(s, p));
}
NATIVE(str_padstart) { UNUSED; return pad(self, a, n, 1); }
NATIVE(str_padend) { UNUSED; return pad(self, a, n, 0); }
NATIVE(str_concat) { UNUSED; struct jstr *s = this_str(self); for (int i = 0; i < n; i++) s = js_str_cat(s, js_tostr(a[i])); return jstrv(s); }
NATIVE(str_at) { UNUSED; struct jstr *s = this_str(self); int i = js_toint(ARG(0)), l = js_ulen(s); if (i < 0) i += l; return i >= 0 && i < l ? jstrv(js_usub(s, i, i + 1)) : js_undef; }
NATIVE(str_localecompare) { UNUSED; int c = js_str_cmp(this_str(self), js_tostr(ARG(0))); return jnum(c < 0 ? -1 : c > 0 ? 1 : 0); }
NATIVE(str_tostring) { UNUSED; return jstrv(this_str(self)); }
NATIVE(str_split)
{
    UNUSED; struct jstr *s = this_str(self);
    struct jobj *r = js_arr_new(0);
    int lim = ARG(1).t == JU ? 0x7FFFFFFF : js_toint(ARG(1));
    jv sep = ARG(0);
    if (sep.t == JU) { js_arr_push(r, jstrv(s)); return jobjv(r); }
    if (jis_obj(sep, C_RE)) {
        int pos = 0, from = 0;
        while (from <= s->len && r->alen < lim) {
            int ms, me;
            jv m = js_re_exec(sep.u.o, s, from, &ms, &me);
            if (m.t == JNULL) break;
            if (me == ms) { if (ms >= s->len) break; if (ms == pos) { from = ms + 1; continue; } }
            js_arr_push(r, jstrv(js_str_new(s->d + pos, ms - pos)));
            for (int g = 1; g < m.u.o->alen && r->alen < lim; g++) js_arr_push(r, m.u.o->a[g]);
            pos = me; from = me > ms ? me : me + 1;
        }
        if (r->alen < lim) js_arr_push(r, jstrv(js_str_new(s->d + pos, s->len - pos)));
        return jobjv(r);
    }
    struct jstr *w = js_tostr(sep);
    if (!w->len) {
        int cnt; jv l = js_iter_list(jstrv(s), &cnt);
        for (int i = 0; i < cnt && r->alen < lim; i++) js_arr_push(r, l.u.o->a[i]);
        return jobjv(r);
    }
    int pos = 0;
    for (;;) {
        if (r->alen >= lim) break;
        int f = find_bytes(s, w, pos);
        if (f < 0) { js_arr_push(r, jstrv(js_str_new(s->d + pos, s->len - pos))); break; }
        js_arr_push(r, jstrv(js_str_new(s->d + pos, f - pos)));
        pos = f + w->len;
    }
    return jobjv(r);
}
/* замена: $& $1 $` $' или функция */
static struct jstr *subst(struct jstr *s, jv repl, jv m, int ms, int me)
{
    if (js_callable(repl)) {
        int ng = m.t == JO ? m.u.o->alen : 1;
        jv *args = raw_arr(ng + 2);
        if (m.t == JO) for (int i = 0; i < ng; i++) args[i] = m.u.o->a[i];
        else args[0] = jstrv(js_str_new(s->d + ms, me - ms));
        args[ng] = jnum(byte_to_u(s, ms)); args[ng + 1] = jstrv(s);
        return js_tostr(js_call(repl, js_undef, args, ng + 2));
    }
    struct jstr *t = js_tostr(repl);
    if (!mchr(t->d, '$', t->len)) return t;
    struct jstr *r = js_atom_c("");
    int last = 0;
    for (int i = 0; i < t->len; i++) {
        if (t->d[i] != '$' || i + 1 >= t->len) continue;
        char c = t->d[i + 1];
        struct jstr *ins = 0; int skip = 2;
        if (c == '$') ins = js_atom_c("$");
        else if (c == '&') ins = js_str_new(s->d + ms, me - ms);
        else if (c == '`') ins = js_str_new(s->d, ms);
        else if (c == '\'') ins = js_str_new(s->d + me, s->len - me);
        else if (c >= '0' && c <= '9' && m.t == JO) {
            int g = c - '0';
            if (i + 2 < t->len && t->d[i + 2] >= '0' && t->d[i + 2] <= '9' && g * 10 + t->d[i + 2] - '0' < m.u.o->alen) { g = g * 10 + t->d[i + 2] - '0'; skip = 3; }
            if (g > 0 && g < m.u.o->alen) { jv v = m.u.o->a[g]; ins = v.t == JU ? js_atom_c("") : js_tostr(v); }
        }
        else if (c == '<' && m.t == JO) {                 /* (4.7) $<имя> */
            jv gr = js_get_c(m, "groups"); int q = i + 2;
            while (q < t->len && t->d[q] != '>') q++;
            if (gr.t == JO && q < t->len) { jv v = js_get(gr, js_str_new(t->d + i + 2, q - i - 2)); ins = v.t == JU ? js_atom_c("") : js_tostr(v); skip = q + 1 - i; }
        }
        if (!ins) continue;
        r = js_str_cat(r, js_str_cat(js_str_new(t->d + last, i - last), ins));
        last = i + skip; i += skip - 1;
    }
    return js_str_cat(r, js_str_new(t->d + last, t->len - last));
}
static jv replace(jv self, jv *a, int n, int all)
{
    struct jstr *s = this_str(self);
    jv pat = ARG(0), repl = ARG(1);
    struct jstr *r = js_atom_c("");
    if (jis_obj(pat, C_RE)) {
        int g = pat.u.o->x.re.g || all, pos = 0, from = 0;
        while (from <= s->len) {
            int ms, me;
            jv m = js_re_exec(pat.u.o, s, from, &ms, &me);
            if (m.t == JNULL) break;
            r = js_str_cat(r, js_str_cat(js_str_new(s->d + pos, ms - pos), subst(s, repl, m, ms, me)));
            pos = me;
            from = me > ms ? me : me + 1;
            if (!g) break;
        }
        return jstrv(js_str_cat(r, js_str_new(s->d + (pos > s->len ? s->len : pos), pos > s->len ? 0 : s->len - pos)));
    }
    struct jstr *w = js_tostr(pat);
    int pos = 0;
    for (;;) {
        int f = find_bytes(s, w, pos);
        if (f < 0 || (!w->len && f >= s->len && all)) break;
        r = js_str_cat(r, js_str_cat(js_str_new(s->d + pos, f - pos), subst(s, repl, js_undef, f, f + w->len)));
        pos = f + w->len;
        if (!all) break;
        if (!w->len) { if (pos < s->len) r = js_str_cat(r, js_str_new(s->d + pos, 1)); pos++; if (pos > s->len) break; }
    }
    if (pos > s->len) pos = s->len;
    return jstrv(js_str_cat(r, js_str_new(s->d + pos, s->len - pos)));
}
NATIVE(str_replace) { UNUSED; return replace(self, a, n, 0); }
NATIVE(str_replaceall) { UNUSED; return replace(self, a, n, 1); }
NATIVE(str_match)
{
    UNUSED; struct jstr *s = this_str(self);
    jv pat = ARG(0);
    struct jobj *re = jis_obj(pat, C_RE) ? pat.u.o : js_re_new(pat.t == JU ? js_atom_c("") : js_tostr(pat), js_atom_c(""));
    int ms, me;
    if (!re->x.re.g) { re->x.re.last = 0; return js_re_exec(re, s, 0, &ms, &me); }
    struct jobj *r = js_arr_new(0);
    int from = 0;
    while (from <= s->len) {
        jv m = js_re_exec(re, s, from, &ms, &me);
        if (m.t == JNULL) break;
        js_arr_push(r, jstrv(js_str_new(s->d + ms, me - ms)));
        from = me > ms ? me : me + 1;
    }
    return r->alen ? jobjv(r) : js_null;
}
NATIVE(str_matchall)
{
    UNUSED; struct jstr *s = this_str(self);
    jv pat = ARG(0);
    struct jobj *re = jis_obj(pat, C_RE) ? pat.u.o : js_re_new(js_tostr(pat), js_atom_c("g"));
    struct jobj *r = js_arr_new(0);
    int from = 0, ms, me;
    while (from <= s->len) {
        jv m = js_re_exec(re, s, from, &ms, &me);
        if (m.t == JNULL) break;
        js_arr_push(r, m);
        from = me > ms ? me : me + 1;
    }
    return jobjv(r);
}
NATIVE(str_search)
{
    UNUSED; struct jstr *s = this_str(self);
    struct jobj *re = jis_obj(ARG(0), C_RE) ? ARG(0).u.o : js_re_new(js_tostr(ARG(0)), js_atom_c(""));
    int ms, me;
    jv m = js_re_exec(re, s, 0, &ms, &me);
    return jnum(m.t == JNULL ? -1 : byte_to_u(s, ms));
}

/* ================= Number, Boolean ================= */
NATIVE(num_ctor)
{
    UNUSED; f64 v = n ? js_tonum(a[0]) : 0;
    if (js_new_call == 1) { struct jobj *b = js_obj_new(P_Number, C_BOX); b->x.box = jnum(v); return jobjv(b); }
    return jnum(v);
}
NATIVE(bool_ctor) { UNUSED; return jbool(js_truthy(ARG(0))); }
static f64 this_num(jv self) { if (self.t == JN) return self.u.n; if (self.t == JO && self.u.o->cls == C_BOX) return js_tonum(self.u.o->x.box); return js_tonum(self); }
NATIVE(num_tostring)
{
    UNUSED; f64 v = this_num(self);
    int radix = ARG(0).t == JU ? 10 : js_toint(ARG(0));
    if (radix == 10 || radix < 2 || radix > 36 || !js_isfinite(v)) return jstrv(js_num_str(v));
    char buf[80]; int k = 0, neg = v < 0;
    if (neg) v = -v;
    f64 ip = js_floor(v), fp = v - ip;
    char tmp[70]; int t = 0;
    do { int d = (int)js_fmod(ip, radix); tmp[t++] = "0123456789abcdefghijklmnopqrstuvwxyz"[d]; ip = js_floor(ip / radix); } while (ip > 0 && t < 68);
    if (neg) buf[k++] = '-';
    while (t) buf[k++] = tmp[--t];
    if (fp > 0) { buf[k++] = '.'; for (int i = 0; i < 20 && fp > 0; i++) { fp *= radix; int d = (int)fp; buf[k++] = "0123456789abcdefghijklmnopqrstuvwxyz"[d]; fp -= d; } }
    return jstrv(js_str_new(buf, k));
}
int js_digits(f64 v, int prec, char *dig, int *e);
NATIVE(num_tofixed)
{
    UNUSED; f64 v = this_num(self);
    int d = js_toint(ARG(0)), pad = 0;
    if (d < 0 || d > 100) js_throw_err("RangeError", "toFixed() digits argument must be between 0 and 100");
    if (!js_isfinite(v) || v >= 1e21 || v <= -1e21) return jstrv(js_num_str(v));
    char buf[420]; int k = 0;
    if (v < 0) { buf[k++] = '-'; v = -v; }
    while (d > 0 && v * js_pow(10, d) >= 1e17) { d--; pad++; }   /* (4.7) дальше точности нет — нули (раньше выходило "1.2e+22") */
    long double x = (long double)v * (long double)js_pow(10, d);   /* (4.7) точнее: (1.45).toFixed(1) — это 1.4 */
    f64 r = js_floor((f64)x);
    if (r > x) r -= 1;
    if (x - r >= 0.5L) r += 1;
    char ib[200]; int il                                     /* (4.6) было 40: (1).toFixed(50) портил стек */
        = js_snprintf_num(ib, r);
    if (d == 0) { memcpy(buf + k, ib, il); k += il; if (pad) buf[k++] = '.'; }
    else {
        while (il <= d) { memmove(ib + 1, ib, il + 1); ib[0] = '0'; il++; }
        memcpy(buf + k, ib, il - d); k += il - d;
        buf[k++] = '.';
        memcpy(buf + k, ib + il - d, d); k += d;
    }
    while (pad--) buf[k++] = '0';
    return jstrv(js_str_new(buf, k));
}
/* (4.7) p значащих цифр: обычная запись или с "e" */
static jv exp_form(f64 v, int p, int force)
{
    char dig[24] = "0", out[260]; int e = 0, k = 0, have = p > 17 ? 17 : p;
    if (v < 0) { out[k++] = '-'; v = -v; }
    if (v == 0) have = 1; else js_digits(v, have, dig, &e);
    #define DG(i) ((i) < have ? dig[i] : '0')
    if (force || e < -6 || e >= p) {
        out[k++] = DG(0);
        if (p > 1) { out[k++] = '.'; for (int i = 1; i < p; i++) out[k++] = DG(i); }
        ksprintf(out + k, "e%c%d", e < 0 ? '-' : '+', e < 0 ? -e : e); k += strlen(out + k);
    } else if (e < 0) {
        out[k++] = '0'; out[k++] = '.'; for (int i = -1; i > e; i--) out[k++] = '0';
        for (int i = 0; i < p; i++) out[k++] = DG(i);
    } else for (int i = 0; i < p; i++) { out[k++] = DG(i); if (i == e && i < p - 1) out[k++] = '.'; }
    return jstrv(js_str_new(out, k));
}
NATIVE(num_toprecision)
{
    UNUSED; f64 v = this_num(self);
    if (ARG(0).t == JU) return jstrv(js_num_str(v));
    int p = js_toint(ARG(0));
    if (!js_isfinite(v)) return jstrv(js_num_str(v));
    if (p < 1 || p > 100) js_throw_err("RangeError", "toPrecision() argument must be between 1 and 100");
    return exp_form(v, p, 0);
}
NATIVE(num_toexp)                                        /* (4.7) (1234.5).toExponential(2) -> "1.23e+3" */
{
    UNUSED; f64 v = this_num(self);
    if (!js_isfinite(v)) return jstrv(js_num_str(v));
    int d = js_toint(ARG(0));
    if (d < 0 || d > 100) js_throw_err("RangeError", "toExponential() argument must be between 0 and 100");
    if (ARG(0).t == JU) {                                /* сколько нужно цифр — по самой короткой записи */
        char s[40]; js_snprintf_num(s, v < 0 ? -v : v);
        int c = 0, z = 0; for (char *q = s; *q && *q != 'e'; q++) if (*q >= '0' && *q <= '9') { if (*q == '0') { if (c) z++; } else { c += z + 1; z = 0; } }
        d = c > 1 ? c - 1 : 0;
    }
    return exp_form(v, d + 1, 1);
}
NATIVE(num_tolocale)
{
    UNUSED; f64 v = this_num(self);
    struct jstr *s = js_num_str(js_floor(v * 1000 + 0.5) / 1000);
    int dot = -1;
    for (int i = 0; i < s->len; i++) if (s->d[i] == '.') dot = i;
    int il = dot < 0 ? s->len : dot, neg = s->d[0] == '-';
    if (il - neg <= 3) return jstrv(s);
    char buf[80]; int k = 0;
    for (int i = 0; i < il; i++) { if (i > neg && (il - i) % 3 == 0) buf[k++] = ','; buf[k++] = s->d[i]; }
    for (int i = il; i < s->len && k < 78; i++) buf[k++] = s->d[i];
    return jstrv(js_str_new(buf, k));
}
NATIVE(num_isinteger) { UNUSED; return jbool(ARG(0).t == JN && js_isfinite(ARG(0).u.n) && js_floor(ARG(0).u.n) == ARG(0).u.n); }
NATIVE(num_issafe) { f64 v = ARG(0).t == JN ? ARG(0).u.n : 0; return jbool(num_isinteger(self, a, n, data).u.b && v <= 9007199254740991.0 && v >= -9007199254740991.0); }
NATIVE(num_isnan2) { UNUSED; return jbool(ARG(0).t == JN && js_isnan(ARG(0).u.n)); }
NATIVE(num_isfinite2) { UNUSED; return jbool(ARG(0).t == JN && js_isfinite(ARG(0).u.n)); }
NATIVE(g_isnan) { UNUSED; return jbool(js_isnan(js_tonum(ARG(0)))); }
NATIVE(g_isfinite) { UNUSED; return jbool(js_isfinite(js_tonum(ARG(0)))); }
NATIVE(g_parsefloat)
{
    UNUSED; struct jstr *s = js_tostr(ARG(0));
    const char *p = s->d; int l = s->len;
    while (l && is_ws(*p)) { p++; l--; }
    extern f64 js_parse_num(const char *s, int len, int *used);
    int used; f64 v = js_parse_num(p, l, &used);
    return jnum(used ? v : JS_NAN);
}
NATIVE(g_parseint)
{
    UNUSED; struct jstr *s = js_tostr(ARG(0));
    const char *p = s->d; int l = s->len, neg = 0;
    while (l && is_ws(*p)) { p++; l--; }
    if (l && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; l--; }
    int radix = js_toint(ARG(1));
    if ((radix == 0 || radix == 16) && l > 1 && p[0] == '0' && (p[1] | 32) == 'x') { p += 2; l -= 2; radix = 16; }
    if (!radix) radix = 10;
    if (radix < 2 || radix > 36) return jnum(JS_NAN);
    f64 v = 0; int any = 0;
    for (; l; p++, l--) {
        int c = *p, d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
        if (d >= radix) break;
        v = v * radix + d; any = 1;
    }
    return jnum(any ? (neg ? -v : v) : JS_NAN);
}

/* ================= Math ================= */
#define MATH1(name, expr) NATIVE(name) { UNUSED; f64 x = js_tonum(ARG(0)); (void)x; return jnum(expr); }
MATH1(m_floor, js_floor(x))
MATH1(m_ceil, -js_floor(-x))
MATH1(m_round, js_floor(x + 0.5))
MATH1(m_trunc, x < 0 ? -js_floor(-x) : js_floor(x))
MATH1(m_abs, x < 0 ? -x : x)
MATH1(m_sign, js_isnan(x) ? x : x > 0 ? 1 : x < 0 ? -1 : x)
MATH1(m_sqrt, x < 0 ? JS_NAN : js_sqrt(x))
MATH1(m_cbrt, x < 0 ? -js_pow(-x, 1.0 / 3) : js_pow(x, 1.0 / 3))
MATH1(m_sin, js_sin(x))
MATH1(m_cos, js_cos(x))
MATH1(m_tan, js_tan(x))
MATH1(m_atan, js_atan2(x, 1))
MATH1(m_asin, js_atan2(x, js_sqrt(1 - x * x)))
MATH1(m_acos, js_atan2(js_sqrt(1 - x * x), x))
MATH1(m_log, js_log(x))
MATH1(m_log2, js_logb(x, 2))
MATH1(m_log10, js_logb(x, 10))
MATH1(m_exp, js_exp(x))
MATH1(m_fround, x)
NATIVE(m_atan2) { UNUSED; return jnum(js_atan2(js_tonum(ARG(0)), js_tonum(ARG(1)))); }
NATIVE(m_pow) { UNUSED; return jnum(js_pow(js_tonum(ARG(0)), js_tonum(ARG(1)))); }
NATIVE(m_random) { UNUSED; return jnum((js_random() >> 5) * (1.0 / 134217728.0) * 0.999999999 + (js_random() >> 6) * (1.0 / 9007199254740992.0)); }
static jv minmax(jv *a, int n, int mx)
{
    f64 r = mx ? -JS_INF : JS_INF;
    for (int i = 0; i < n; i++) {
        f64 v = js_tonum(a[i]);
        if (js_isnan(v)) return jnum(JS_NAN);
        if (mx ? v > r : v < r) r = v;
    }
    return jnum(r);
}
NATIVE(m_max) { UNUSED; return minmax(a, n, 1); }
NATIVE(m_min) { UNUSED; return minmax(a, n, 0); }
NATIVE(m_hypot) { UNUSED; f64 s = 0; for (int i = 0; i < n; i++) { f64 v = js_tonum(a[i]); s += v * v; } return jnum(js_sqrt(s)); }

/* ================= Error ================= */
NATIVE(err_ctor)
{
    UNUSED;
    struct jobj *e;
    if (js_new_call == 2 && self.t == JO) e = self.u.o;
    else {
        e = js_obj_new(P_Error, C_ERR);
        if (data.t == JO) { jv p = js_get_c(data, "prototype"); if (p.t == JO) e->proto = p.u.o; }
    }
    if (ARG(0).t != JU) js_def_c(e, "message", jstrv(js_tostr(ARG(0))), P_HIDE);
    if (ARG(1).t == JO) { jv c = js_get_c(ARG(1), "cause"); if (c.t != JU) js_def_c(e, "cause", c, P_HIDE); }
    js_def_c(e, "stack", jstrv(js_atom_c("")), P_HIDE);
    return jobjv(e);
}
NATIVE(err_tostring)
{
    UNUSED;
    struct jstr *name = js_tostr(js_get_c(self, "name")), *msg = js_tostr(js_get_c(self, "message"));
    if (!msg->len) return jstrv(name);
    return jstrv(js_str_cat(name, js_str_cat(js_atom_c(": "), msg)));
}
static void make_error(const char *name, struct jobj *proto)
{
    struct jobj *c = js_fn_native(name, err_ctor, 1, js_undef);
    c->x.nat.data = jobjv(c);
    js_def_c(c, "prototype", jobjv(proto), P_HIDE);
    js_def_c(proto, "constructor", jobjv(c), P_HIDE);
    js_def_c(proto, "name", jstrv(js_atom_c(name)), P_HIDE);
    js_def_c(proto, "message", jstrv(js_atom_c("")), P_HIDE);
    js_def_c(js_global, name, jobjv(c), P_HIDE);
}

/* ================= Date ================= */
static f64 days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (f64)era * 146097 + doe - 719468;
}
static void civil_from_days(f64 z, int *y, int *m, int *d)
{
    if (z > 1e8) z = 1e8;
    if (z < -1e8) z = -1e8;
    int zz = (int)z + 719468;
    int era = (zz >= 0 ? zz : zz - 146096) / 146097;
    int doe = (int)(zz - era * 146097);
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = (int)(yoe + era * 400) + (*m <= 2);
}
static f64 now_ms(void)
{
    struct datetime t;
    rtc_read(&t);
    static u32 base_tick; static int base_sec = -1;
    u32 tk = timer_ticks();
    if (t.sec != base_sec) { base_sec = t.sec; base_tick = tk; }
    int frac = (int)((tk - base_tick) * 10);
    if (frac > 999) frac = 999;
    return (days_from_civil(t.year, t.month, t.day) * 86400.0 + t.hour * 3600 + t.min * 60 + t.sec) * 1000 + frac;
}
static f64 make_time(f64 y, f64 mo, f64 d, f64 h, f64 mi, f64 s, f64 ms)
{
    if (!js_isfinite(y) || !js_isfinite(mo) || !js_isfinite(d)) return JS_NAN;
    f64 ym = y + js_floor(mo / 12);
    int mn = (int)js_fmod(mo, 12); if (mn < 0) mn += 12;
    f64 days = days_from_civil((int)ym, mn + 1, 1) + d - 1;
    return ((days * 24 + h) * 60 + mi) * 60000 + s * 1000 + ms;
}
/* (4.4) разбор даты: ISO 8601 со сдвигом пояса (+08:15, Z) и старые виды ("Dec 25, 1995 13:30:00 GMT+0300");
   строка с непонятными словами — NaN (раньше любая строка с цифрами давала дату: BotGuard/YouTube на этом считают) */
static int dg2(const char *p, int n) { int x = 0; for (int i = 0; i < n; i++) { if (p[i] < '0' || p[i] > '9') return -1; x = x * 10 + p[i] - '0'; } return x; }
static f64 parse_iso(const char *p)
{
    int sign = 1, y, mo = 1, d = 1, h = 0, mi = 0, sec = 0, ms = 0, off = 0, len;
    if (*p == '+' || *p == '-') { sign = *p == '-' ? -1 : 1; p++; if ((y = dg2(p, 6)) < 0) return JS_NAN; p += 6; y *= sign; }
    else { if ((y = dg2(p, 4)) < 0) return JS_NAN; p += 4; }
    int dateonly = 1;
    if (*p == '-') { if ((mo = dg2(p + 1, 2)) < 0) return JS_NAN; p += 3;
        if (*p == '-') { if ((d = dg2(p + 1, 2)) < 0) return JS_NAN; p += 3; } }
    if (*p == 'T' || *p == 't' || (*p == ' ' && p[1] >= '0' && p[1] <= '9')) {
        dateonly = 0;
        if ((h = dg2(p + 1, 2)) < 0 || p[3] != ':' || (mi = dg2(p + 4, 2)) < 0) return JS_NAN;
        p += 6;
        if (*p == ':') { if ((sec = dg2(p + 1, 2)) < 0) return JS_NAN; p += 3;
            if (*p == '.' || *p == ',') { p++; len = 0; ms = 0; while (*p >= '0' && *p <= '9') { if (len < 3) ms = ms * 10 + *p - '0'; len++; p++; } if (!len) return JS_NAN; while (len < 3) { ms *= 10; len++; } } }
    }
    int haveoff = 0;
    if (*p == 'Z' || *p == 'z') { p++; haveoff = 1; }
    else if ((*p == '+' || *p == '-') && !dateonly) {
        int sg = *p == '-' ? -1 : 1, oh, om; p++;
        if ((oh = dg2(p, 2)) < 0) return JS_NAN; p += 2; if (*p == ':') p++;
        if ((om = dg2(p, 2)) < 0) return JS_NAN; p += 2;
        off = sg * (oh * 60 + om); haveoff = 1;
    }
    if (*p) return JS_NAN;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 24 || mi > 59 || sec > 59 || (h == 24 && (mi || sec || ms))) return JS_NAN;
    (void)haveoff;                                   /* без пояса — местное время; у Runix местное = UTC */
    return make_time(y, mo - 1, d, h, mi, sec, ms) - off * 60000.0;
}
static f64 parse_date(struct jstr *s)
{
    const char *p = s->d;
    while (*p == ' ') p++;
    if (((p[0] >= '0' && p[0] <= '9') && dg2(p, 4) >= 0 && (p[4] == '-' || p[4] == 0 || p[4] == 'T')) || ((p[0] == '+' || p[0] == '-') && dg2(p + 1, 6) >= 0)) {
        f64 t = parse_iso(p);
        if (t == t || p[4] == '-' ) return t;        /* похоже на ISO, но с ошибкой — NaN */
    }
    /* старые виды: слова (месяцы, дни недели, GMT/UTC, AM/PM), числа, время чч:мм[:сс], сдвиг +hhmm */
    static const char *mon[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    int num[3], nn = 0, month = -1, h = 0, mi = 0, sec = 0, havet = 0, pm = -1, off = 0, haveoff = 0;
    while (*p) {
        char c = *p;
        if (c == ' ' || c == ',' || c == '/' || c == '-' && !(nn && haveoff == 0 && 0) || c == '.') {
            if (c == '-' && p[1] >= '0' && p[1] <= '9' && havet && !haveoff) { int sg = -1; p++; int x = 0, k = 0; while (*p >= '0' && *p <= '9') { x = x * 10 + *p++ - '0'; k++; } if (*p == ':') { p++; int m2 = 0; while (*p >= '0' && *p <= '9') m2 = m2 * 10 + *p++ - '0'; x = x * 100 + m2; k = 4; } off = sg * (k <= 2 ? x * 60 : (x / 100) * 60 + x % 100); haveoff = 1; continue; }
            p++; continue;
        }
        if (c == '+' ) { p++; int x = 0, k = 0; while (*p >= '0' && *p <= '9') { x = x * 10 + *p++ - '0'; k++; } if (!k) return JS_NAN; if (*p == ':') { p++; int m2 = 0; while (*p >= '0' && *p <= '9') m2 = m2 * 10 + *p++ - '0'; x = x * 100 + m2; k = 4; } off = (k <= 2 ? x * 60 : (x / 100) * 60 + x % 100); haveoff = 1; continue; }
        if (c >= '0' && c <= '9') {
            int x = 0; while (*p >= '0' && *p <= '9') x = x * 10 + *p++ - '0';
            if (*p == ':') {                         /* время */
                h = x; p++; mi = 0; while (*p >= '0' && *p <= '9') mi = mi * 10 + *p++ - '0';
                if (*p == ':') { p++; sec = 0; while (*p >= '0' && *p <= '9') sec = sec * 10 + *p++ - '0'; if (*p == '.') { p++; while (*p >= '0' && *p <= '9') p++; } }
                havet = 1; continue;
            }
            if (nn >= 3) return JS_NAN;
            num[nn++] = x; continue;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            char w[16]; int k = 0;
            while (((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) && k < 15) { char ch = *p++; w[k++] = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch; }
            w[k] = 0;
            if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) return JS_NAN;
            int ok = 0;
            if (k >= 3) for (int i = 0; i < 12; i++) if (!memcmp(w, mon[i], 3)) { month = i; ok = 1; }
            if (!ok && k >= 3) { static const char *dn[] = { "sun", "mon", "tue", "wed", "thu", "fri", "sat" }; for (int i = 0; i < 7; i++) if (!memcmp(w, dn[i], 3)) ok = 1; }
            if (!strcmp(w, "gmt") || !strcmp(w, "utc") || !strcmp(w, "z") || !strcmp(w, "ut")) { ok = 1; haveoff = 1; }
            if (!strcmp(w, "am")) { ok = 1; pm = 0; } if (!strcmp(w, "pm")) { ok = 1; pm = 1; }
            if (!strcmp(w, "t")) ok = 1;
            if (*p == '(') { while (*p && *p != ')') p++; if (*p) p++; ok = 1; }
            if (!ok) return JS_NAN;
            continue;
        }
        if (c == '(') { while (*p && *p != ')') p++; if (*p) p++; continue; }
        return JS_NAN;
    }
    int y, mo, d;
    if (month >= 0) {                                /* "Dec 25 1995" или "25 Dec 1995" */
        if (nn < 2) return JS_NAN;
        if (num[0] > 31) { y = num[0]; d = num[1]; } else { d = num[0]; y = num[1]; }
        mo = month;
    } else {                                         /* "12/25/1995" или "1995/12/25" */
        if (nn < 3) return JS_NAN;
        if (num[0] > 31) { y = num[0]; mo = num[1] - 1; d = num[2]; } else { mo = num[0] - 1; d = num[1]; y = num[2]; }
    }
    if (y < 50) y += 2000; else if (y < 100) y += 1900;
    if (pm == 1 && h < 12) h += 12; if (pm == 0 && h == 12) h = 0;
    if (mo < 0 || mo > 11 || d < 1 || d > 31 || h > 24 || mi > 59 || sec > 59) return JS_NAN;
    (void)havet;
    return make_time(y, mo, d, h, mi, sec, 0) - off * 60000.0;
}
NATIVE(date_ctor)
{
    UNUSED;
    f64 t;
    if (!n) t = now_ms();
    else if (n == 1) {
        if (jis_obj(a[0], C_DATE)) t = a[0].u.o->x.date;
        else { jv p = js_toprim(a[0], 0); t = p.t == JS ? parse_date(p.u.s) : js_tonum(p); }
    } else t = make_time(js_tonum(a[0]), js_tonum(ARG(1)), n > 2 ? js_tonum(a[2]) : 1, n > 3 ? js_tonum(a[3]) : 0, n > 4 ? js_tonum(a[4]) : 0, n > 5 ? js_tonum(a[5]) : 0, n > 6 ? js_tonum(a[6]) : 0);
    if (js_new_call != 1) { char b[40]; ksprintf(b, "%d", (int)(t / 1000)); return jstrv(js_str_c(b)); }
    struct jobj *d = js_obj_new(P_Date, C_DATE);
    d->x.date = js_isfinite(t) ? js_floor(t) : JS_NAN;
    return jobjv(d);
}
NATIVE(date_now) { UNUSED; return jnum(now_ms()); }
NATIVE(date_utc)                                         /* (4.0) Date.UTC(год, месяц, ...) */
{
    UNUSED;
    f64 v[7] = { 1970, 0, 1, 0, 0, 0, 0 };
    for (int i = 0; i < 7 && i < n; i++) v[i] = js_tonum(a[i]);
    if (v[0] >= 0 && v[0] <= 99 && v[0] == (int)v[0]) v[0] += 1900;
    return jnum(make_time(v[0], v[1], v[2], v[3], v[4], v[5], v[6]));
}
NATIVE(date_parse) { UNUSED; return jnum(parse_date(js_tostr(ARG(0)))); }
static f64 date_of(jv self) { if (!jis_obj(self, C_DATE)) js_throw_err("TypeError", "this is not a Date object."); return self.u.o->x.date; }
/* поле: 0 год, 1 месяц, 2 день, 3 часы, 4 минуты, 5 секунды, 6 мс, 7 день недели, 8 время */
NATIVE(date_get)
{
    UNUSED; f64 t = date_of(self);
    if (js_isnan(t)) return jnum(JS_NAN);
    int f = (int)data.u.n;
    if (f == 8) return jnum(t);
    f64 days = js_floor(t / 86400000.0);
    f64 ms = t - days * 86400000.0;
    int y, m, d; civil_from_days(days, &y, &m, &d);
    switch (f) {
    case 0: return jnum(y);
    case 1: return jnum(m - 1);
    case 2: return jnum(d);
    case 3: return jnum((int)(ms / 3600000));
    case 4: return jnum((int)(ms / 60000) % 60);
    case 5: return jnum((int)(ms / 1000) % 60);
    case 6: return jnum((int)ms % 1000);
    case 7: { int w = (int)js_fmod(days + 4, 7); return jnum(w < 0 ? w + 7 : w); }
    }
    return js_undef;
}
NATIVE(date_set)
{
    UNUSED; f64 t = date_of(self);
    int f = (int)data.u.n;
    if (f == 8) { self.u.o->x.date = js_tonum(ARG(0)); return jnum(self.u.o->x.date); }
    if (js_isnan(t)) t = 0;
    f64 days = js_floor(t / 86400000.0), ms = t - days * 86400000.0;
    int y, m, d; civil_from_days(days, &y, &m, &d);
    f64 v[7] = { y, m - 1, d, (int)(ms / 3600000), (int)(ms / 60000) % 60, (int)(ms / 1000) % 60, (int)ms % 1000 };
    for (int i = 0; i < n && f + i < 7; i++) v[f + i] = js_tonum(a[i]);
    self.u.o->x.date = make_time(v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
    return jnum(self.u.o->x.date);
}
NATIVE(date_iso)
{
    UNUSED; f64 t = date_of(self);
    if (js_isnan(t)) {                                   /* (4.7) ошибка только у toISOString */
        if (data.u.n == 7) return js_null;
        if (data.u.n != 0) return jstrv(js_atom_c("Invalid Date"));
        js_throw_err("RangeError", "Invalid time value");
    }
    f64 days = js_floor(t / 86400000.0), ms = t - days * 86400000.0;
    int y, m, d; civil_from_days(days, &y, &m, &d);
    char b[64];
    int kind = (int)data.u.n;
    static const char *wd[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" }, *mn[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int w = (int)js_fmod(days + 4, 7); if (w < 0) w += 7;
    int H = (int)(ms / 3600000), M = (int)(ms / 60000) % 60, S = (int)(ms / 1000) % 60;
    if (kind == 0 || kind == 7) ksprintf(b, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", y, m, d, H, M, S, (int)ms % 1000);
    else if (kind == 1) ksprintf(b, "%s %s %02d %04d %02d:%02d:%02d GMT+0000 (UTC)", wd[w], mn[m - 1], d, y, H, M, S);
    else if (kind == 6) ksprintf(b, "%s, %02d %s %04d %02d:%02d:%02d GMT", wd[w], d, mn[m - 1], y, H, M, S);   /* (4.7) toUTCString: так пишут куки */
    else if (kind == 2) ksprintf(b, "%02d.%02d.%04d", d, m, y);
    else if (kind == 3) ksprintf(b, "%02d:%02d:%02d", H, M, S);
    else if (kind == 4) ksprintf(b, "%02d.%02d.%04d, %02d:%02d:%02d", d, m, y, H, M, S);
    else ksprintf(b, "%s %s %02d %04d", wd[w], mn[m - 1], d, y);
    return jstrv(js_str_c(b));
}
NATIVE(date_tzo) { UNUSED; return jnum(0); }

/* ================= Map, Set ================= */
/* записи — в массиве a: у Map пары (ключ, значение), у Set — значения */
/* (4.3) Map и Set: при многих записях — хэш ключей (раньше каждый поиск перебирал все записи) */
static u32 coll_hash(jv k)
{
    u32 h = 2166136261u; const u8 *b; int n;
    switch (k.t) {
    case JS: b = (const u8 *)k.u.s->d; n = k.u.s->len; break;
    case JN: { static const f64 z = 0; if (js_isnan(k.u.n)) return 7; b = k.u.n == 0 ? (const u8 *)&z : (const u8 *)&k.u.n; n = 8; break; }   /* +0 и -0 — один ключ */
    case JO: return (u32)(((unsigned long)k.u.o >> 3) * 2654435761u);
    case JB: return 11 + k.u.b;
    default: return k.t;
    }
    for (int i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}
static void coll_build(struct jobj *o, int step)
{
    int cnt = o->alen / step, cap = 64;
    while (cap < cnt * 2) cap *= 2;
    o->x.coll.h = 0;
    int *h = (int *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(int), G_RAW) + 1);
    for (int i = 0; i < cnt; i++) { u32 j = coll_hash(o->a[i * step]) & (cap - 1); while (h[j]) j = (j + 1) & (cap - 1); h[j] = i + 1; }
    o->x.coll.h = h; o->x.coll.cap = cap; o->x.coll.n = cnt;
}
static int coll_find(struct jobj *o, jv k, int step)
{
    int cnt = o->alen / step;
    if (cnt < 16) { for (int i = 0; i < o->alen; i += step) if (same_zero(o->a[i], k)) return i; return -1; }
    if (!o->x.coll.h || o->x.coll.n != cnt) coll_build(o, step);
    for (u32 j = coll_hash(k) & (o->x.coll.cap - 1); o->x.coll.h[j]; j = (j + 1) & (o->x.coll.cap - 1)) {
        int i = (o->x.coll.h[j] - 1) * step;
        if (same_zero(o->a[i], k)) return i;
    }
    return -1;
}
static void coll_added(struct jobj *o, int step)            /* ключ дописан в конец: внести в хэш, если он был верным */
{
    int cnt = o->alen / step;
    if (!o->x.coll.h || o->x.coll.n != cnt - 1) return;
    if (cnt * 2 > o->x.coll.cap) { o->x.coll.h = 0; return; }
    u32 j = coll_hash(o->a[(cnt - 1) * step]) & (o->x.coll.cap - 1);
    while (o->x.coll.h[j]) j = (j + 1) & (o->x.coll.cap - 1);
    o->x.coll.h[j] = cnt; o->x.coll.n = cnt;
}
NATIVE(map_ctor)
{
    UNUSED; int set = (int)data.u.n;
    struct jobj *m = js_obj_new(set ? P_Set : P_Map, set ? C_SET : C_MAP);
    if (js_new_call == 2 && self.t == JO && (self.u.o->cls == C_OBJ || self.u.o->cls == m->cls)) { self.u.o->cls = m->cls; m = self.u.o; }
    if (ARG(0).t != JU && ARG(0).t != JNULL) {
        int cnt; jv l = js_iter_list(ARG(0), &cnt);
        for (int i = 0; i < cnt; i++) {
            jv x = l.u.o->a[i];
            if (set) { if (coll_find(m, x, 1) < 0) { js_arr_push(m, x); coll_added(m, 1); } }
            else {
                jv k = js_get_idx(x, jnum(0)), v = js_get_idx(x, jnum(1));
                int f = coll_find(m, k, 2);
                if (f >= 0) m->a[f + 1] = v; else { js_arr_push(m, k); js_arr_push(m, v); coll_added(m, 2); }
            }
        }
    }
    return jobjv(m);
}
static struct jobj *coll(jv self, int cls) { if (!jis_obj(self, cls)) js_throw_err("TypeError", "wrong object for Map/Set method"); return self.u.o; }
NATIVE(map_get) { UNUSED; struct jobj *m = coll(self, C_MAP); int f = coll_find(m, ARG(0), 2); return f < 0 ? js_undef : m->a[f + 1]; }
NATIVE(map_set) { UNUSED; struct jobj *m = coll(self, C_MAP); int f = coll_find(m, ARG(0), 2); if (f >= 0) m->a[f + 1] = ARG(1); else { js_arr_push(m, ARG(0)); js_arr_push(m, ARG(1)); coll_added(m, 2); } return self; }
NATIVE(map_has) { UNUSED; struct jobj *m = self.t == JO ? self.u.o : 0; if (!m || (m->cls != C_MAP && m->cls != C_SET)) return js_false; return jbool(coll_find(m, ARG(0), m->cls == C_MAP ? 2 : 1) >= 0); }
NATIVE(map_delete)
{
    UNUSED; if (self.t != JO || (self.u.o->cls != C_MAP && self.u.o->cls != C_SET)) return js_false;
    struct jobj *m = self.u.o; int step = m->cls == C_MAP ? 2 : 1;
    int f = coll_find(m, ARG(0), step);
    if (f < 0) return js_false;
    memmove(m->a + f, m->a + f + step, (m->alen - f - step) * sizeof(jv));
    js_arr_set_len(m, m->alen - step); m->x.coll.h = 0;
    return js_true;
}
NATIVE(map_clear) { UNUSED; if (self.t == JO && (self.u.o->cls == C_MAP || self.u.o->cls == C_SET)) { js_arr_set_len(self.u.o, 0); self.u.o->x.coll.h = 0; } return js_undef; }
NATIVE(map_size) { UNUSED; if (self.t != JO) return jnum(0); return jnum(self.u.o->cls == C_MAP ? self.u.o->alen / 2 : self.u.o->alen); }
NATIVE(set_add) { UNUSED; struct jobj *m = coll(self, C_SET); if (coll_find(m, ARG(0), 1) < 0) { js_arr_push(m, ARG(0)); coll_added(m, 1); } return self; }
/* что вернуть: 0 ключи, 1 значения, 2 пары */
NATIVE(coll_list)
{
    UNUSED; if (self.t != JO || (self.u.o->cls != C_MAP && self.u.o->cls != C_SET)) return jobjv(js_arr_new(0));
    struct jobj *m = self.u.o, *r = js_arr_new(0);
    int kind = (int)data.u.n, isset = m->cls == C_SET, step = isset ? 1 : 2;
    for (int i = 0; i < m->alen; i += step) {
        jv k = m->a[i], v = isset ? k : m->a[i + 1];
        if (kind == 0) js_arr_push(r, k);
        else if (kind == 1) js_arr_push(r, v);
        else { struct jobj *p = js_arr_new(2); p->a[0] = k; p->a[1] = v; p->alen = 2; js_arr_push(r, jobjv(p)); }
    }
    return jobjv(r);
}
NATIVE(coll_foreach)
{
    UNUSED; if (self.t != JO || (self.u.o->cls != C_MAP && self.u.o->cls != C_SET)) return js_undef;
    struct jobj *m = self.u.o; int isset = m->cls == C_SET, step = isset ? 1 : 2;
    for (int i = 0; i < m->alen; i += step) {
        jv args[3] = { isset ? m->a[i] : m->a[i + 1], m->a[i], self };
        js_call(ARG(0), ARG(1), args, 3);
    }
    return js_undef;
}

/* ================= Promise ================= */
static struct jobj *mq;                                  /* очередь: [что, значение, дочерний промис, успех] */
jv js_promise_new(struct jobj **out)
{
    struct jobj *p = js_obj_new(P_Promise, C_PROM);
    p->x.prom.val = js_undef;
    *out = p;
    return jobjv(p);
}
static void queue_job(jv handler, jv val, struct jobj *child, int ok)
{
    js_arr_push(mq, handler); js_arr_push(mq, val); js_arr_push(mq, child ? jobjv(child) : js_undef); js_arr_push(mq, jbool(ok));
}
static void settle_now(struct jobj *p, int ok, jv v)
{
    if (p->x.prom.state) return;
    p->x.prom.state = ok ? 1 : 2;
    p->x.prom.val = v;
    jv *cb = p->x.prom.cb; int cnt = p->x.prom.ncb;
    p->x.prom.cb = 0; p->x.prom.ncb = p->x.prom.ccb = 0;
    for (int i = 0; i < cnt; i += 3) queue_job(cb[i + (ok ? 0 : 1)], v, cb[i + 2].t == JO ? cb[i + 2].u.o : 0, ok);
}
NATIVE(prom_resolve_fn) { UNUSED; js_promise_settle(data.u.o, 1, ARG(0)); return js_undef; }
NATIVE(prom_reject_fn) { UNUSED; js_promise_settle(data.u.o, 0, ARG(0)); return js_undef; }
void js_promise_settle(struct jobj *p, int ok, jv v)
{
    if (p->x.prom.state) return;
    if (ok && v.t == JO) {
        if (v.u.o == p) { settle_now(p, 0, jobjv(js_err_new("TypeError", "Chaining cycle detected for promise"))); return; }
        jv th = js_get_c(v, "then");
        if (js_callable(th)) {                           /* промис или "thenable": дождаться его */
            jv fns[2] = { jobjv(js_fn_native("resolve", prom_resolve_fn, 1, jobjv(p))), jobjv(js_fn_native("reject", prom_reject_fn, 1, jobjv(p))) };
            js_call(th, v, fns, 2);
            return;
        }
    }
    settle_now(p, ok, v);
}
NATIVE(prom_ctor)
{
    UNUSED; struct jobj *p; jv pv = js_promise_new(&p);
    jv fns[2] = { jobjv(js_fn_native("resolve", prom_resolve_fn, 1, pv)), jobjv(js_fn_native("reject", prom_reject_fn, 1, pv)) };
    struct jcatch c; c.up = js_trap; c.val = js_undef;
    js_trap = &c;
    if (__builtin_setjmp(c.jb) == 0) { js_call(ARG(0), js_undef, fns, 2); js_trap = c.up; }
    else { js_trap = c.up; if (js_killed) js_throw(c.val); js_promise_settle(p, 0, c.val); }
    return pv;
}
static jv then(jv self, jv onok, jv onerr)
{
    if (!jis_obj(self, C_PROM)) js_throw_err("TypeError", "then() needs a Promise");
    struct jobj *p = self.u.o, *child;
    jv cv = js_promise_new(&child);
    if (!p->x.prom.state) {
        if (p->x.prom.ncb + 3 > p->x.prom.ccb) {
            int cap = p->x.prom.ccb ? p->x.prom.ccb * 2 : 6;
            jv *nc = raw_arr(cap);
            if (p->x.prom.ncb) memcpy(nc, p->x.prom.cb, p->x.prom.ncb * sizeof(jv));
            p->x.prom.cb = nc; p->x.prom.ccb = cap;
        }
        p->x.prom.cb[p->x.prom.ncb++] = onok; p->x.prom.cb[p->x.prom.ncb++] = onerr; p->x.prom.cb[p->x.prom.ncb++] = cv;
    } else queue_job(p->x.prom.state == 1 ? onok : onerr, p->x.prom.val, child, p->x.prom.state == 1);
    return cv;
}
NATIVE(prom_then) { UNUSED; return then(self, ARG(0), ARG(1)); }
NATIVE(prom_catch) { UNUSED; return then(self, js_undef, ARG(0)); }
NATIVE(prom_finally_pass) { UNUSED; js_call(data, js_undef, 0, 0); return ARG(0); }
NATIVE(prom_finally_throw) { UNUSED; js_call(data, js_undef, 0, 0); js_throw(ARG(0)); }
NATIVE(prom_finally)
{
    UNUSED; jv f = ARG(0);
    if (!js_callable(f)) return then(self, js_undef, js_undef);
    return then(self, jobjv(js_fn_native("", prom_finally_pass, 1, f)), jobjv(js_fn_native("", prom_finally_throw, 1, f)));
}
NATIVE(prom_static_resolve)
{
    UNUSED; if (jis_obj(ARG(0), C_PROM)) return ARG(0);
    struct jobj *p; jv pv = js_promise_new(&p);
    js_promise_settle(p, (int)data.u.n, ARG(0));
    return pv;
}
/* all / allSettled / race / any: kind 0..3 */
NATIVE(prom_comb_part)
{
    UNUSED;
    /* data: [родитель, результаты, счётчик, номер, вид, успех] */
    struct jobj *d = data.u.o;
    struct jobj *parent = d->a[0].u.o, *res = d->a[1].u.o, *cnt = d->a[2].u.o;
    int idx = (int)d->a[3].u.n, kind = (int)d->a[4].u.n, ok = d->a[5].u.b;
    if (parent->x.prom.state) return js_undef;
    if (kind == 2) { js_promise_settle(parent, ok, ARG(0)); return js_undef; }
    if (kind == 0 && !ok) { js_promise_settle(parent, 0, ARG(0)); return js_undef; }
    if (kind == 3 && ok) { js_promise_settle(parent, 1, ARG(0)); return js_undef; }
    jv v = ARG(0);
    if (kind == 1) {
        struct jobj *o = js_obj_new(P_Object, C_OBJ);
        js_def_c(o, "status", jstrv(js_atom_c(ok ? "fulfilled" : "rejected")), 0);
        js_def_c(o, ok ? "value" : "reason", v, 0);
        v = jobjv(o);
    }
    res->a[idx] = v;
    cnt->a[0].u.n -= 1;
    if (cnt->a[0].u.n <= 0) {
        if (kind == 3) js_promise_settle(parent, 0, jobjv(js_err_new("Error", "All promises were rejected")));
        else js_promise_settle(parent, 1, jobjv(res));
    }
    return js_undef;
}
NATIVE(prom_comb)
{
    UNUSED; int kind = (int)data.u.n;
    struct jobj *p; jv pv = js_promise_new(&p);
    int cnt; jv l = js_iter_list(ARG(0), &cnt);
    struct jobj *res = js_arr_new(cnt), *counter = js_arr_new(1);
    js_arr_set_len(res, cnt);
    counter->a[0] = jnum(cnt); counter->alen = 1;
    if (!cnt) { if (kind != 2) js_promise_settle(p, kind != 3, kind == 3 ? jobjv(js_err_new("Error", "All promises were rejected")) : jobjv(res)); return pv; }
    for (int i = 0; i < cnt; i++) {
        jv one = l.u.o->a[i];
        if (!jis_obj(one, C_PROM)) { jv arg = one; jv dv = jnum(1); one = prom_static_resolve(js_undef, &arg, 1, dv); }
        jv fns[2];
        for (int k = 0; k < 2; k++) {
            struct jobj *d = js_arr_new(6);
            d->a[0] = pv; d->a[1] = jobjv(res); d->a[2] = jobjv(counter); d->a[3] = jnum(i); d->a[4] = jnum(kind); d->a[5] = jbool(k == 0); d->alen = 6;
            fns[k] = jobjv(js_fn_native("", prom_comb_part, 1, jobjv(d)));
        }
        then(one, fns[0], fns[1]);
    }
    return pv;
}

void js_microtasks(void)
{
    for (int guard = 0; mq && mq->alen && guard < 100000; guard++) {
        jv h = mq->a[0], v = mq->a[1], ch = mq->a[2]; int ok = mq->a[3].u.b;
        memmove(mq->a, mq->a + 4, (mq->alen - 4) * sizeof(jv));
        mq->alen -= 4;
        struct jobj *child = ch.t == JO ? ch.u.o : 0;
        if (!js_callable(h)) { if (child) js_promise_settle(child, ok, v); continue; }
        struct jcatch c; c.up = js_trap; c.val = js_undef;
        js_trap = &c;
        if (__builtin_setjmp(c.jb) == 0) {
            jv r = js_call(h, js_undef, &v, 1);
            js_trap = c.up;
            if (child) js_promise_settle(child, 1, r);
        } else {
            js_trap = c.up;
            if (js_killed) js_throw(c.val);
            if (child) js_promise_settle(child, 0, c.val);
        }
    }
}

jv js_await(jv v)
{
    {   /* (4.4) в async-функции на своём стеке: всегда через очередь (даже готовое значение), как в браузерах */
        struct jobj *q; jv pv = v;
        if (!jis_obj(v, C_PROM)) { pv = js_promise_new(&q); js_promise_settle(q, 1, v); }
        jv r; if (js_async_wait(pv, &r)) return r;
    }
    if (!jis_obj(v, C_PROM)) {
        if (v.t == JO && js_callable(js_get_c(v, "then"))) { struct jobj *p; jv pv = js_promise_new(&p); js_promise_settle(p, 1, v); v = pv; }
        else return v;
    }
    struct jobj *p = v.u.o;
    if (!p->x.prom.state) { jv r; if (js_async_wait(v, &r)) return r; }   /* (4.4) в async-функции на своём стеке — ждать по-настоящему */
    for (int i = 0; i < 200 && !p->x.prom.state; i++) {
        js_microtasks();
        if (p->x.prom.state) break;
        if (!js_timers_pending()) break;
        js_timers_run(1);                                /* ждём таймер (setTimeout в промисе) — запустить сразу */
    }
    if (p->x.prom.state == 1) return p->x.prom.val;
    if (p->x.prom.state == 2) js_throw(p->x.prom.val);
    return js_undef;
}

/* ================= таймеры ================= */
#define MAXT 1024                                       /* (4.1) было 128: YouTube ставит больше — лишние терялись (id 0) */
static struct { int id; jv fn; jv args; u32 due, every; u8 used; } tm[MAXT];
static int next_tid = 1;
static jv add_timer(jv *a, int n, int repeat)
{
    jv fn = n ? a[0] : js_undef;
    if (fn.t == JS) fn = js_new_function("", 0, fn.u.s->d, fn.u.s->len);
    if (!js_callable(fn)) return jnum(0);
    int ms = n > 1 ? js_toint(a[1]) : 0;
    if (ms < 0) ms = 0;
    if (repeat && ms < 10) ms = 10;
    for (int i = 0; i < MAXT; i++) if (!tm[i].used) {
        tm[i].used = 1; tm[i].id = next_tid++; tm[i].fn = fn;
        struct jobj *ar = js_arr_new(0);
        for (int k = 2; k < n; k++) js_arr_push(ar, a[k]);
        tm[i].args = jobjv(ar);
        u32 ticks = (ms + 9) / 10;
        tm[i].due = timer_ticks() + ticks; tm[i].every = repeat ? (ticks ? ticks : 1) : 0;
        return jnum(tm[i].id);
    }
    return jnum(0);
}
NATIVE(g_settimeout) { UNUSED; return add_timer(a, n, 0); }
NATIVE(g_setinterval) { UNUSED; return add_timer(a, n, 1); }
NATIVE(g_raf) { UNUSED; jv args[2] = { ARG(0), jnum(16) }; return add_timer(args, 2, 0); }
NATIVE(g_cleartimer) { UNUSED; int id = js_toint(ARG(0)); for (int i = 0; i < MAXT; i++) if (tm[i].used && tm[i].id == id) tm[i].used = 0; return js_undef; }
int js_timers_due_within(int ticks) { u32 now = timer_ticks(); for (int i = 0; i < MAXT; i++) if (tm[i].used && (int)(now + ticks - tm[i].due) >= 0) return 1; return 0; }
/* (4.1) requestIdleCallback: колбэк получает deadline с timeRemaining() — планировщик YouTube без него работал в 20 раз медленнее */
NATIVE(idle_remaining) { UNUSED; return jnum(12); }
NATIVE(g_ric) { UNUSED; struct jobj *dl = js_obj_new(P_Object, C_OBJ);
    js_def_c(dl, "timeRemaining", jobjv(js_fn_native("timeRemaining", idle_remaining, 0, js_undef)), 0); js_def_c(dl, "didTimeout", js_false, 0);
    jv args[3] = { ARG(0), jnum(1), jobjv(dl) }; return add_timer(args, 3, 0); }
int js_timers_pending(void) { for (int i = 0; i < MAXT; i++) if (tm[i].used) return 1; return 0; }
extern void js_report(jv err);
void js_timers_run(int force)                            /* force: самый ранний — сразу (для await) */
{
    u32 now = timer_ticks();
    int best = -1;
    for (int i = 0; i < MAXT; i++) {
        if (!tm[i].used) continue;
        if (force == 1) { if (best < 0 || (int)(tm[i].due - tm[best].due) < 0) best = i; continue; }
        if ((int)(now + (force == 2 ? 2 : 0) - tm[i].due) < 0) continue;   /* force 2: и те, что вот-вот (кадр через 1-2 тика) */
        jv fn = tm[i].fn, args = tm[i].args;
        if (tm[i].every) tm[i].due = now + tm[i].every; else tm[i].used = 0;
        struct jcatch c; c.up = js_trap; c.val = js_undef;
        js_trap = &c;
        if (__builtin_setjmp(c.jb) == 0) { js_call(fn, js_undef, args.u.o->a, args.u.o->alen); js_trap = c.up; }
        else { js_trap = c.up; if (js_killed) js_throw(c.val); js_report(c.val); }
        js_microtasks();
    }
    if (force == 1 && best >= 0) {
        jv fn = tm[best].fn, args = tm[best].args;
        if (tm[best].every) tm[best].due = now + tm[best].every; else tm[best].used = 0;
        js_call(fn, js_undef, args.u.o->a, args.u.o->alen);
    }
}
void js_timers_clear(void) { memset(tm, 0, sizeof tm); }
NATIVE(g_queuemicrotask) { UNUSED; queue_job(ARG(0), js_undef, 0, 1); return js_undef; }

/* ================= console и мелочи ================= */
int js_log_on = 1;
static void log_args(const char *kind, jv *a, int n)
{
    static char line[300];
    int pos = 0;
#ifdef JS_POSINFO
    if (n && a[0].t == JS && a[0].u.s->len == 5 && !memcmp(a[0].u.s->d, "TRACE", 5)) {
        extern int js_cs_line[]; extern int js_cs_depth(void); extern const char *js_file_name(int); extern int js_line_of(int);
        for (int i = js_cs_depth(); i >= 1 && i > js_cs_depth() - 30; i--) { char b[120]; const char *fn = js_file_name(js_cs_line[i]); int fl = strlen(fn); ksprintf(b, "   TRACE %s:%d", fl > 12 ? fn + fl - 12 : fn, js_line_of(js_cs_line[i])); js_trace(b); }
    }
#endif
    const char *pre = kind;
    while (*pre && pos < 20) line[pos++] = *pre++;
    for (int i = 0; i < n && pos < 280; i++) {
        struct jstr *s;
        if (a[i].t == JO && !js_callable(a[i]) && a[i].u.o->cls != C_ERR) s = js_tostr(js_json_stringify(a[i], js_undef));
        else s = js_tostr(a[i]);
        if (i) line[pos++] = ' ';
        for (int j = 0; j < s->len && pos < 290; j++) line[pos++] = s->d[j];
    }
    line[pos] = 0;
    js_trace(line);
}
NATIVE(c_log) { UNUSED; log_args("js log: ", a, n); return js_undef; }
/* (4.0) eval(текст): выполнить в общей области (как "непрямой" eval в браузере) */
#ifdef JS_HOST
/* проверка на Mac: JST_EVALDUMP — сохранить большие eval; JST_EVALREPL=файл — подменить большой eval (отладка BotGuard) */
struct jstr *js_host_eval_hook(struct jstr *s)
{
    if (getenv("JST_EVALDUMP") && s->len > 2000) { static int en; char fn[40]; ksprintf(fn, "eval%d.js", ++en); FILE *f = fopen(fn, "wb"); if (f) { fwrite(s->d, 1, s->len, f); fclose(f); } printf("host: eval dump %s (%d)\n", fn, s->len); }
    const char *r = getenv("JST_EVALREPL");
    if (r && s->len > 60000) {
        FILE *f = fopen(r, "rb");
        if (f) { fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET); char *b = malloc(l + 1); fread(b, 1, l, f); fclose(f); s = js_str_new(b, (int)l); free(b); printf("host: eval replaced from %s (%ld)\n", r, l); }
    }
    return s;
}
#endif
NATIVE(g_eval)
{
    UNUSED;
    if (!n || a[0].t != JS) return ARG(0);
    struct jstr *s = a[0].u.s;
#ifdef JS_HOST
    s = js_host_eval_hook(s);
#endif
    int was = s->h.perm; s->h.perm = 1;                  /* текст не соберут, пока разбираем */
    struct node *prog = js_parse(s->d, s->len, "eval");
    s->h.perm = was;
    return js_run_prog(prog);
}
void *js_eval_native_ptr(void) { return (void *)g_eval; }   /* (4.4) для прямого eval (jseval.c) */
NATIVE(c_warn) { UNUSED; log_args("js warn: ", a, n); return js_undef; }
NATIVE(c_error)
{
    UNUSED; log_args("js error: ", a, n);
    for (int i = 0; i < n; i++) if (a[i].t == JO && a[i].u.o->cls == C_ERR) {   /* (4.0) где случилась ошибка */
        jv ln = js_get_c(a[i], "%line");
        if (ln.t == JN) {
            extern const char *js_file_name(int line); extern int js_line_of(int line);
            int l = (int)ln.u.n; const char *fn = js_file_name(l); int fl = strlen(fn);
            char b[200]; ksprintf(b, "js error:   (at %s%.50s:%d)", fl > 50 ? "..." : "", fl > 50 ? fn + fl - 50 : fn, js_line_of(l));
            js_trace(b);
#ifdef JS_POSINFO
            jv st = js_get_c(a[i], "%stack");
            if (st.t == JS) js_trace(st.u.s->d);
#endif
        }
    }
    return js_undef;
}
NATIVE(c_nothing) { UNUSED; return js_undef; }

static int uri_keep(int c, int comp)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return 1;
    if (mchr("-_.!~*'()", c, 9)) return 1;
    if (!comp && mchr(";,/?:@&=+$#", c, 11)) return 1;
    return 0;
}
static jv encode_uri(jv v, int comp)
{
    struct jstr *s = js_tostr(v);
    char *b = (char *)raw_arr(s->len * 3 / sizeof(jv) + 2);
    int k = 0;
    for (int i = 0; i < s->len; i++) {
        u8 c = s->d[i];
        if (c < 128 && uri_keep(c, comp)) b[k++] = c;
        else { b[k++] = '%'; b[k++] = "0123456789ABCDEF"[c >> 4]; b[k++] = "0123456789ABCDEF"[c & 15]; }
    }
    return jstrv(js_str_new(b, k));
}
static int hx(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static jv decode_uri(jv v, int plus)                    /* plus: 1 — "+" это пробел, 2 — decodeURI, 3 — decodeURIComponent */
{
    struct jstr *s = js_tostr(v);
    char *b = (char *)raw_arr(s->len / sizeof(jv) + 2);
    int k = 0;
    for (int i = 0; i < s->len; i++) {
        if (s->d[i] == '%' && i + 2 < s->len && hx(s->d[i + 1]) >= 0 && hx(s->d[i + 2]) >= 0) {
            int c = hx(s->d[i + 1]) * 16 + hx(s->d[i + 2]);
            if (plus == 2 && c && mchr(";,/?:@&=+$#", c, 11)) { b[k++] = '%'; continue; }   /* (4.7) decodeURI их не трогает */
            b[k++] = c; i += 2;
        }
        else if (plus >= 2 && s->d[i] == '%') js_throw_err("URIError", "URI malformed");   /* (4.7) сайты ловят эту ошибку */
        else if (plus == 1 && s->d[i] == '+') b[k++] = ' ';
        else b[k++] = s->d[i];
    }
    if (plus >= 2) for (int i = 0; i < k; ) {            /* получилась не UTF-8 */
        u8 c = b[i]; int l = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        for (int j = 1; j < l; j++) if (i + j >= k || ((u8)b[i + j] & 0xC0) != 0x80) l = 0;
        if (!l) js_throw_err("URIError", "URI malformed");
        i += l;
    }
    return jstrv(js_str_new(b, k));
}
NATIVE(g_encodeuricomp) { UNUSED; return encode_uri(ARG(0), 1); }
NATIVE(g_encodeuri) { UNUSED; return encode_uri(ARG(0), 0); }
NATIVE(g_decodeuri) { UNUSED; return decode_uri(ARG(0), data.t == JN ? 2 : 3); }
/* (4.4) btoa/atob — по стандарту: строка из символов 0..255 (Latin-1), внутри у нас UTF-8.
   Раньше atob отдавал сырые байты как UTF-8 — получались чужие символы (BotGuard YouTube читал не ту программу) */
NATIVE(g_btoa)
{
    UNUSED; struct jstr *s = js_tostr(ARG(0));
    static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    u8 *by = (u8 *)raw_arr(s->len / sizeof(jv) + 2);
    int nb = 0;
    for (int i = 0; i < s->len; ) {
        u8 c = (u8)s->d[i];
        if (c < 0x80) { by[nb++] = c; i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s->len) { int cp = (c & 31) << 6 | ((u8)s->d[i + 1] & 63); if (cp > 255) js_throw_err("InvalidCharacterError", "btoa: the string contains characters outside of the Latin1 range"); by[nb++] = cp; i += 2; }
        else js_throw_err("InvalidCharacterError", "btoa: the string contains characters outside of the Latin1 range");
    }
    char *b = (char *)raw_arr((nb + 2) / 3 * 4 / sizeof(jv) + 2);
    int k = 0;
    for (int i = 0; i < nb; i += 3) {
        u32 v = by[i] << 16 | (i + 1 < nb ? by[i + 1] << 8 : 0) | (i + 2 < nb ? by[i + 2] : 0);
        b[k++] = t[v >> 18]; b[k++] = t[v >> 12 & 63];
        b[k++] = i + 1 < nb ? t[v >> 6 & 63] : '='; b[k++] = i + 2 < nb ? t[v & 63] : '=';
    }
    return jstrv(js_str_new(b, k));
}
NATIVE(g_atob)
{
    UNUSED; struct jstr *s = js_tostr(ARG(0));
    char *b = (char *)raw_arr(s->len * 2 / sizeof(jv) + 2);
    int k = 0, bits = 0, nc = 0, pad = 0; u32 acc = 0;
    for (int i = 0; i < s->len; i++) {
        int c = (u8)s->d[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r') continue;
        if (c == '=') { pad++; continue; }
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0 || pad) js_throw_err("InvalidCharacterError", "atob: the string to be decoded is not correctly encoded");
        nc++;
        acc = acc << 6 | v; bits += 6;
        if (bits >= 8) { bits -= 8; u8 x = acc >> bits & 255; if (x < 0x80) b[k++] = x; else { b[k++] = 0xC0 | x >> 6; b[k++] = 0x80 | (x & 63); } }
    }
    if (nc % 4 == 1 || (pad && (nc + pad) % 4)) js_throw_err("InvalidCharacterError", "atob: the string to be decoded is not correctly encoded");
    return jstrv(js_str_new(b, k));
}
NATIVE(g_symbol)
{
    UNUSED; static int cnt;
    char b[64]; ksprintf(b, "%%sym%d_%s", ++cnt, ARG(0).t == JU ? "" : js_tostr(ARG(0))->d);
    return jstrv(js_atom(js_str_c(b)));
}
NATIVE(g_symbolfor) { UNUSED; char b[64]; ksprintf(b, "%%symfor_%s", js_tostr(ARG(0))->d); return jstrv(js_atom(js_str_c(b))); }   /* (4.7) одно имя — один символ (раньше каждый раз новый) */
NATIVE(g_structured) { UNUSED; return js_json_parse(js_tostr(js_json_stringify(ARG(0), js_undef))); }

/* (4.0) настоящие итераторы: keys()/values()/entries(), [Symbol.iterator]() — объект с next() */
static struct jobj *P_ListIter;
static struct jstr *A_ia, *A_ii;
NATIVE(li_next)
{
    UNUSED;
    if (self.t != JO) js_throw_err("TypeError", "not an iterator");
    jv arr = js_get(self, A_ia), iv = js_get(self, A_ii);
    int i = iv.t == JN ? (int)iv.u.n : 0;
    struct jobj *r = js_obj_new(P_Object, C_OBJ);
    if (arr.t == JO && i < arr.u.o->alen) {
        js_set(self, A_ii, jnum(i + 1));
        js_def_c(r, "value", arr.u.o->a[i], 0); js_def_c(r, "done", js_false, 0);
    } else { js_def_c(r, "value", js_undef, 0); js_def_c(r, "done", js_true, 0); }
    return jobjv(r);
}
NATIVE(li_self) { UNUSED; return self; }
jv js_list_iter(jv arr)
{
    struct jobj *it = js_obj_new(P_ListIter, C_OBJ);
    js_def(it, A_ia, arr, P_HIDE); js_def(it, A_ii, jnum(0), P_HIDE);
    return jobjv(it);
}
/* итератор из списка, ещё не тронутый — сразу его массив (для for-of, spread) */
int js_list_iter_arr(jv v, jv *arr)
{
    if (v.t != JO || !P_ListIter || v.u.o->proto != P_ListIter) return 0;
    jv i = js_get(v, A_ii);
    if (i.t != JN || i.u.n != 0) return 0;
    *arr = js_get(v, A_ia);
    return arr->t == JO;
}
NATIVE(iter_wrap) { jv r = js_call(data, self, a, n); return r.t == JO && r.u.o->cls == C_ARR ? js_list_iter(r) : r; }
void js_wrap_iter(struct jobj *proto, const char *name)
{
    jv f = js_get_c(jobjv(proto), name);
    if (!js_callable(f)) return;
    js_def_c(proto, name, jobjv(js_fn_native(name, iter_wrap, 0, f)), P_HIDE);
}

void js_lib_mark(void)
{
    if (P_ListIter) js_mark_value(jobjv(P_ListIter));
    js_mark_value(jobjv(js_global));
    if (mq) js_mark_value(jobjv(mq));
    for (int i = 0; i < MAXT; i++) if (tm[i].used) { js_mark_value(tm[i].fn); js_mark_value(tm[i].args); }
    js_mark_value(sort_fn);
}

void js_lib_init(void)
{
    /* прототипы — раньше всего */
    P_Object = js_obj_new(0, C_OBJ);
    P_Function = js_obj_new(P_Object, C_NATIVE);
    P_Array = js_obj_new(P_Object, C_ARR);
    P_String = js_obj_new(P_Object, C_OBJ);
    P_Number = js_obj_new(P_Object, C_OBJ);
    P_Boolean = js_obj_new(P_Object, C_OBJ);
    P_Error = js_obj_new(P_Object, C_OBJ);
    P_RegExp = js_obj_new(P_Object, C_OBJ);
    P_Date = js_obj_new(P_Object, C_OBJ);
    P_Map = js_obj_new(P_Object, C_OBJ);
    P_Set = js_obj_new(P_Object, C_OBJ);
    P_Promise = js_obj_new(P_Object, C_OBJ);
    js_global = js_obj_new(P_Object, C_OBJ);
    mq = js_arr_new(0);
    js_timers_clear();
    sort_fn = js_undef;
    struct jobj *G = js_global;

    js_def_c(G, "globalThis", jobjv(G), P_HIDE);
    js_def_c(G, "window", jobjv(G), P_HIDE);
    js_def_c(G, "self", jobjv(G), P_HIDE);
    js_def_c(G, "NaN", jnum(JS_NAN), P_HIDE | P_CONST);
    js_def_c(G, "Infinity", jnum(JS_INF), P_HIDE | P_CONST);
    js_def_c(G, "undefined", js_undef, P_HIDE | P_CONST);

    struct jobj *O = mk_ctor("Object", obj_ctor, P_Object);
    js_method(O, "keys", obj_keys, 1); js_method(O, "values", obj_values, 1); js_method(O, "entries", obj_entries, 1);
    js_method(O, "assign", obj_assign, 2); js_method(O, "create", obj_create, 2); js_method(O, "freeze", obj_freeze2, 1);
    js_method(O, "seal", obj_freeze, 1); js_method(O, "preventExtensions", obj_freeze, 1); js_method(O, "isFrozen", obj_isfrozen, 1);
    js_method(O, "getPrototypeOf", obj_getproto, 1); js_method(O, "setPrototypeOf", obj_setproto, 2);
    js_method(O, "defineProperty", obj_defprop, 3); js_method(O, "defineProperties", obj_defprops, 2);
    js_method(O, "getOwnPropertyNames", obj_getownnames, 1); js_method(O, "getOwnPropertyDescriptor", obj_getowndesc, 2);
    js_method(O, "fromEntries", obj_fromentries, 1); js_method(O, "is", obj_is, 2); js_method(O, "hasOwn", obj_hasown2, 2);
    js_method(P_Object, "hasOwnProperty", op_hasown, 1); js_method(P_Object, "toString", op_tostring, 0);
    js_method(P_Object, "toLocaleString", op_tostring, 0); js_method(P_Object, "valueOf", op_valueof, 0);
    js_method(P_Object, "isPrototypeOf", op_isproto, 1); js_method(P_Object, "propertyIsEnumerable", op_hasown, 1);

    struct jobj *F = mk_ctor("Function", fn_ctor, P_Function);
    (void)F;
    js_method(P_Function, "call", fn_call, 1); js_method(P_Function, "apply", fn_apply, 2);
    js_method(P_Function, "bind", fn_bind, 1); js_method(P_Function, "toString", fn_tostring, 0);

    struct jobj *A = mk_ctor("Array", arr_ctor, P_Array);
    js_method(A, "isArray", arr_isarray, 1); js_method(A, "from", arr_from, 1); js_method(A, "of", arr_of, 0);
    static const struct { const char *n; jnative f; } am[] = {
        { "push", arr_push }, { "pop", arr_pop }, { "shift", arr_shift }, { "unshift", arr_unshift }, { "slice", arr_slice },
        { "splice", arr_splice }, { "concat", arr_concat }, { "join", arr_join }, { "reverse", arr_reverse }, { "indexOf", arr_indexof },
        { "lastIndexOf", arr_lastindexof }, { "includes", arr_includes }, { "forEach", arr_foreach }, { "map", arr_map },
        { "filter", arr_filter }, { "some", arr_some }, { "every", arr_every }, { "find", arr_find }, { "findIndex", arr_findindex },
        { "findLast", arr_findlast }, { "findLastIndex", arr_findlastindex }, { "reduce", arr_reduce }, { "reduceRight", arr_reduceright },
        { "sort", arr_sort }, { "fill", arr_fill }, { "flat", arr_flat }, { "flatMap", arr_flatmap }, { "at", arr_at },
        { "keys", arr_keys }, { "values", arr_values }, { "entries", arr_entries }, { "toString", arr_tostring }, { "%iter", arr_values }, { 0, 0 } };
    for (int i = 0; am[i].n; i++) js_method(P_Array, am[i].n, am[i].f, 1);

    struct jobj *S = mk_ctor("String", str_ctor, P_String);
    js_method(S, "fromCharCode", str_fromcharcode, 1); js_def_c(S, "fromCodePoint", jobjv(js_fn_native("fromCodePoint", str_fromcharcode, 1, jnum(1))), P_HIDE); js_method(S, "raw", str_raw, 1);
    static const struct { const char *n; jnative f; } sm[] = {
        { "charAt", str_charat }, { "charCodeAt", str_charcodeat }, { "codePointAt", str_codepointat }, { "indexOf", str_indexof },
        { "lastIndexOf", str_lastindexof }, { "includes", str_includes }, { "startsWith", str_startswith }, { "endsWith", str_endswith },
        { "slice", str_slice }, { "substring", str_substring }, { "substr", str_substr }, { "toUpperCase", str_upper },
        { "toLowerCase", str_lower }, { "toLocaleUpperCase", str_upper }, { "toLocaleLowerCase", str_lower }, { "trim", str_trim },
        { "trimStart", str_trimstart }, { "trimEnd", str_trimend }, { "trimLeft", str_trimstart }, { "trimRight", str_trimend },
        { "split", str_split }, { "replace", str_replace }, { "replaceAll", str_replaceall }, { "match", str_match },
        { "matchAll", str_matchall }, { "search", str_search }, { "repeat", str_repeat }, { "padStart", str_padstart },
        { "padEnd", str_padend }, { "concat", str_concat }, { "at", str_at }, { "localeCompare", str_localecompare },
        { "normalize", str_tostring }, { "toString", str_tostring }, { "valueOf", str_tostring }, { 0, 0 } };
    for (int i = 0; sm[i].n; i++) js_method(P_String, sm[i].n, sm[i].f, 1);

    struct jobj *N = mk_ctor("Number", num_ctor, P_Number);
    js_method(N, "isInteger", num_isinteger, 1); js_method(N, "isSafeInteger", num_issafe, 1);
    js_method(N, "isNaN", num_isnan2, 1); js_method(N, "isFinite", num_isfinite2, 1);
    js_method(N, "parseFloat", g_parsefloat, 1); js_method(N, "parseInt", g_parseint, 2);
    js_def_c(N, "MAX_SAFE_INTEGER", jnum(9007199254740991.0), P_HIDE); js_def_c(N, "MIN_SAFE_INTEGER", jnum(-9007199254740991.0), P_HIDE);
    js_def_c(N, "EPSILON", jnum(2.220446049250313e-16), P_HIDE); js_def_c(N, "MAX_VALUE", jnum(1.7976931348623157e308), P_HIDE);
    js_def_c(N, "MIN_VALUE", jnum(5e-324), P_HIDE); js_def_c(N, "NaN", jnum(JS_NAN), P_HIDE);
    js_def_c(N, "POSITIVE_INFINITY", jnum(JS_INF), P_HIDE); js_def_c(N, "NEGATIVE_INFINITY", jnum(-JS_INF), P_HIDE);
    js_method(P_Number, "toString", num_tostring, 1); js_method(P_Number, "toFixed", num_tofixed, 1);
    js_method(P_Number, "toPrecision", num_toprecision, 1); js_method(P_Number, "toExponential", num_toexp, 1); js_method(P_Number, "toLocaleString", num_tolocale, 0);
    js_method(P_Number, "valueOf", op_valueof, 0);
    mk_ctor("Boolean", bool_ctor, P_Boolean);
    js_method(P_Boolean, "toString", str_tostring, 0); js_method(P_Boolean, "valueOf", op_valueof, 0);

    js_method(G, "parseInt", g_parseint, 2); js_method(G, "parseFloat", g_parsefloat, 1);
    js_method(G, "eval", g_eval, 1);
    js_method(G, "isNaN", g_isnan, 1); js_method(G, "isFinite", g_isfinite, 1);

    struct jobj *M = js_obj_new(P_Object, C_OBJ);
    js_def_c(G, "Math", jobjv(M), P_HIDE);
    static const struct { const char *n; jnative f; } mm[] = {
        { "floor", m_floor }, { "ceil", m_ceil }, { "round", m_round }, { "trunc", m_trunc }, { "abs", m_abs }, { "sign", m_sign },
        { "sqrt", m_sqrt }, { "cbrt", m_cbrt }, { "sin", m_sin }, { "cos", m_cos }, { "tan", m_tan }, { "atan", m_atan },
        { "asin", m_asin }, { "acos", m_acos }, { "log", m_log }, { "log2", m_log2 }, { "log10", m_log10 }, { "exp", m_exp },
        { "atan2", m_atan2 }, { "pow", m_pow }, { "random", m_random }, { "max", m_max }, { "min", m_min }, { "hypot", m_hypot },
        { "fround", m_fround }, { 0, 0 } };
    for (int i = 0; mm[i].n; i++) js_method(M, mm[i].n, mm[i].f, 1);
    js_def_c(M, "PI", jnum(3.141592653589793), P_HIDE); js_def_c(M, "E", jnum(2.718281828459045), P_HIDE);
    js_def_c(M, "LN2", jnum(0.6931471805599453), P_HIDE); js_def_c(M, "LN10", jnum(2.302585092994046), P_HIDE);
    js_def_c(M, "SQRT2", jnum(1.4142135623730951), P_HIDE); js_def_c(M, "LOG2E", jnum(1.4426950408889634), P_HIDE);
    js_def_c(M, "LOG10E", jnum(0.4342944819032518), P_HIDE); js_def_c(M, "SQRT1_2", jnum(0.7071067811865476), P_HIDE);

    make_error("Error", P_Error);
    js_method(P_Error, "toString", err_tostring, 0);
    static const char *errs[] = { "TypeError", "RangeError", "SyntaxError", "ReferenceError", "EvalError", "URIError", "AggregateError", 0 };
    for (int i = 0; errs[i]; i++) make_error(errs[i], js_obj_new(P_Error, C_OBJ));

    struct jobj *D = mk_ctor("Date", date_ctor, P_Date);
    js_method(D, "now", date_now, 0); js_method(D, "parse", date_parse, 1); js_method(D, "UTC", date_utc, 7);
    static const char *dg[] = { "getFullYear", "getMonth", "getDate", "getHours", "getMinutes", "getSeconds", "getMilliseconds", "getDay", "getTime" };
    static const char *dgu[] = { "getUTCFullYear", "getUTCMonth", "getUTCDate", "getUTCHours", "getUTCMinutes", "getUTCSeconds", "getUTCMilliseconds", "getUTCDay", "valueOf" };
    static const char *ds[] = { "setFullYear", "setMonth", "setDate", "setHours", "setMinutes", "setSeconds", "setMilliseconds", 0, "setTime" };
    for (int i = 0; i < 9; i++) {
        js_def_c(P_Date, dg[i], jobjv(js_fn_native(dg[i], date_get, 0, jnum(i))), P_HIDE);
        js_def_c(P_Date, dgu[i], jobjv(js_fn_native(dgu[i], date_get, 0, jnum(i))), P_HIDE);
        if (ds[i]) {
            js_def_c(P_Date, ds[i], jobjv(js_fn_native(ds[i], date_set, 1, jnum(i))), P_HIDE);
            char u[24]; ksprintf(u, "setUTC%s", ds[i] + 3);
            js_def_c(P_Date, u, jobjv(js_fn_native(ds[i], date_set, 1, jnum(i))), P_HIDE);
        }
    }
    static const char *dsn[] = { "toISOString", "toString", "toLocaleDateString", "toLocaleTimeString", "toLocaleString", "toDateString", "toJSON", "toUTCString", "toGMTString" };
    static const int dsk[] = { 0, 1, 2, 3, 4, 5, 7, 6, 6 };
    for (int i = 0; i < 9; i++) js_def_c(P_Date, dsn[i], jobjv(js_fn_native(dsn[i], date_iso, 0, jnum(dsk[i]))), P_HIDE);
    js_method(P_Date, "getTimezoneOffset", date_tzo, 0);
    js_def_c(P_Date, "getYear", jobjv(js_fn_native("getYear", date_get, 0, jnum(0))), P_HIDE);

    struct jobj *Mp = js_fn_native("Map", map_ctor, 0, jnum(0));
    js_def_c(Mp, "prototype", jobjv(P_Map), P_HIDE); js_def_c(P_Map, "constructor", jobjv(Mp), P_HIDE); js_def_c(G, "Map", jobjv(Mp), P_HIDE);
    struct jobj *St = js_fn_native("Set", map_ctor, 0, jnum(1));
    js_def_c(St, "prototype", jobjv(P_Set), P_HIDE); js_def_c(P_Set, "constructor", jobjv(St), P_HIDE); js_def_c(G, "Set", jobjv(St), P_HIDE);
    js_def_c(G, "WeakMap", jobjv(Mp), P_HIDE); js_def_c(G, "WeakSet", jobjv(St), P_HIDE);
    js_method(P_Map, "get", map_get, 1); js_method(P_Map, "set", map_set, 2); js_method(P_Map, "has", map_has, 1);
    js_method(P_Map, "delete", map_delete, 1); js_method(P_Map, "clear", map_clear, 0); js_method(P_Map, "forEach", coll_foreach, 1);
    js_method(P_Set, "add", set_add, 1); js_method(P_Set, "has", map_has, 1); js_method(P_Set, "delete", map_delete, 1);
    js_method(P_Set, "clear", map_clear, 0); js_method(P_Set, "forEach", coll_foreach, 1);
    for (int s = 0; s < 2; s++) {
        struct jobj *P = s ? P_Set : P_Map;
        js_def_c(P, "size", jobjv(js_fn_native("size", map_size, 0, js_undef)), P_GET | P_HIDE);
        js_def_c(P, "keys", jobjv(js_fn_native("keys", coll_list, 0, jnum(0))), P_HIDE);
        js_def_c(P, "values", jobjv(js_fn_native("values", coll_list, 0, jnum(1))), P_HIDE);
        js_def_c(P, "entries", jobjv(js_fn_native("entries", coll_list, 0, jnum(2))), P_HIDE);
        js_def_c(P, "%iter", jobjv(js_fn_native("iter", coll_list, 0, jnum(s ? 1 : 2))), P_HIDE);
    }

    struct jobj *Pr = mk_ctor("Promise", prom_ctor, P_Promise);
    js_method(P_Promise, "then", prom_then, 2); js_method(P_Promise, "catch", prom_catch, 1); js_method(P_Promise, "finally", prom_finally, 1);
    js_def_c(Pr, "resolve", jobjv(js_fn_native("resolve", prom_static_resolve, 1, jnum(1))), P_HIDE);
    js_def_c(Pr, "reject", jobjv(js_fn_native("reject", prom_static_resolve, 1, jnum(0))), P_HIDE);
    static const char *pc[] = { "all", "allSettled", "race", "any" };
    for (int i = 0; i < 4; i++) js_def_c(Pr, pc[i], jobjv(js_fn_native(pc[i], prom_comb, 1, jnum(i))), P_HIDE);

    js_method(G, "setTimeout", g_settimeout, 2); js_method(G, "setInterval", g_setinterval, 2);
    js_method(G, "clearTimeout", g_cleartimer, 1); js_method(G, "clearInterval", g_cleartimer, 1);
    js_method(G, "requestAnimationFrame", g_raf, 1); js_method(G, "cancelAnimationFrame", g_cleartimer, 1);
    js_method(G, "requestIdleCallback", g_ric, 1); js_method(G, "cancelIdleCallback", g_cleartimer, 1); js_method(G, "queueMicrotask", g_queuemicrotask, 1);
    js_method(G, "encodeURIComponent", g_encodeuricomp, 1); js_method(G, "encodeURI", g_encodeuri, 1);
    js_method(G, "decodeURIComponent", g_decodeuri, 1); js_def_c(G, "decodeURI", jobjv(js_fn_native("decodeURI", g_decodeuri, 1, jnum(1))), P_HIDE);
    js_method(G, "escape", g_encodeuricomp, 1); js_method(G, "unescape", g_decodeuri, 1);
    js_method(G, "btoa", g_btoa, 1); js_method(G, "atob", g_atob, 1);
    js_method(G, "structuredClone", g_structured, 1);
    struct jobj *Sy = js_fn_native("Symbol", g_symbol, 0, js_undef);
    js_def_c(G, "Symbol", jobjv(Sy), P_HIDE);
    js_def_c(Sy, "iterator", jstrv(js_atom_c("%iter")), P_HIDE);
    js_def_c(Sy, "asyncIterator", jstrv(js_atom_c("%aiter")), P_HIDE);
    js_def_c(Sy, "toStringTag", jstrv(js_atom_c("%tag")), P_HIDE);
    js_def_c(Sy, "toPrimitive", jstrv(js_atom_c("%prim")), P_HIDE);   /* (4.7) */
    js_method(Sy, "for", g_symbolfor, 1);

    struct jobj *C = js_obj_new(P_Object, C_OBJ);
    js_def_c(G, "console", jobjv(C), P_HIDE);
    js_method(C, "log", c_log, 1); js_method(C, "info", c_log, 1); js_method(C, "debug", c_log, 1);
    js_method(C, "warn", c_warn, 1); js_method(C, "error", c_error, 1); js_method(C, "trace", c_log, 1);
    static const char *noop[] = { "group", "groupEnd", "groupCollapsed", "time", "timeEnd", "table", "dir", "assert", "count", 0 };
    for (int i = 0; noop[i]; i++) js_method(C, noop[i], c_nothing, 0);

    A_ia = js_atom_c("%a"); A_ii = js_atom_c("%i");
    P_ListIter = js_obj_new(P_Object, C_OBJ);
    js_method(P_ListIter, "next", li_next, 0);
    js_def_c(P_ListIter, "%iter", jobjv(js_fn_native("[Symbol.iterator]", li_self, 0, js_undef)), P_HIDE);
    js_def_c(P_ListIter, "%tag", jstrv(js_atom_c("Array Iterator")), P_HIDE);
    static const char *ai[] = { "keys", "values", "entries", "%iter", 0 };
    for (int i = 0; ai[i]; i++) { js_wrap_iter(P_Array, ai[i]); js_wrap_iter(P_Map, ai[i]); js_wrap_iter(P_Set, ai[i]); }
    js_wrap_iter(P_String, "matchAll");
    js_json_init();
    js_re_init();
    extern jv js_oom;
    js_oom = jobjv(js_err_new("RangeError", "out of memory for JavaScript"));
    js_root_add(&js_oom);
}
