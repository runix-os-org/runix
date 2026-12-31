/* Runix JS: выполнение дерева программы */
#include "js.h"

static struct jstr *A_eval, *A_this, *A_home, *A_ctor, *A_arguments, *A_prototype, *A_constructor, *A_name, *A_length,
    *A_message, *A_raw, *A_then, *A_default, *A_static;
static struct jenv *script_env;                          /* let/const верхнего уровня (общие для всех скриптов) */
static int depth;
int js_page_gen;
int js_new_call;                                         /* для встроенных: 1 — вызвали через new, 2 — через super() */

enum { CF_NORM, CF_BREAK, CF_CONT, CF_RET };
static jv cf_val;
static struct jstr *cf_label;

static jv eval(struct node *n, struct jenv *e);
#if defined(JS_HOST) && defined(JS_POSINFO)
int js_dbg_badline;
#endif
static jv eval_ttag(struct node *n, struct jenv *e);
static int exec(struct node *n, struct jenv *e);
static jv call_fn(struct jobj *f, jv self, jv *args, int argc, int ctor);
static void bind(struct node *p, jv v, struct jenv *e, int mode);
static void hoist(struct node *list, struct jenv *e);
static jv make_fn(struct node *fn, struct jenv *e, struct jobj *home);
static int js_short;

/* ================= окружения ================= */
#define HX_MIN 12
#define HX_H(k) ((u32)(((unsigned long)(k) >> 3) * 2654435761u))
static struct jenv *env_new(struct jenv *up, int cap)
{
    struct jenv *e = js_alloc(sizeof(struct jenv), G_ENV);
    e->up = up;
    if (cap < 2) cap = 2;
    e->name = (struct jstr **)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(void *), G_RAW) + 1);
    e->val = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(jv), G_RAW) + 1);
    e->fl = (u8 *)((struct gch *)js_alloc(sizeof(struct gch) + cap, G_RAW) + 1);
    e->cap = cap;
    return e;
}
static int env_find(struct jenv *e, struct jstr *k);
static jv *env_own(struct jenv *e, struct jstr *k)
{
    int i = env_find(e, k);
    return i >= 0 ? &e->val[i] : 0;
}
static void env_def(struct jenv *e, struct jstr *k, jv v, int fl)
{
    { int i = env_find(e, k); if (i >= 0) { e->val[i] = v; e->fl[i] = fl; return; } }
    if (e->n == e->cap) {
        int cap = e->cap * 2;
        struct jstr **nn = (struct jstr **)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(void *), G_RAW) + 1);
        jv *nv = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(jv), G_RAW) + 1);
        u8 *nf = (u8 *)((struct gch *)js_alloc(sizeof(struct gch) + cap, G_RAW) + 1);
        memcpy(nn, e->name, e->n * sizeof(void *)); memcpy(nv, e->val, e->n * sizeof(jv)); memcpy(nf, e->fl, e->n);
        e->name = nn; e->val = nv; e->fl = nf; e->cap = cap;
    }
    e->name[e->n] = k; e->val[e->n] = v; e->fl[e->n] = fl; e->n++;
    if (e->hx && e->hn == e->n - 1 && e->n * 2 <= e->hcap) {   /* хэш есть и в нём место — дописать */
        u32 j = HX_H(k) & (e->hcap - 1); while (e->hx[j]) j = (j + 1) & (e->hcap - 1);
        e->hx[j] = e->n; e->hn = e->n;
    }
}
static struct jenv *env_clone(struct jenv *e)
{
    struct jenv *c = env_new(e->up, e->cap);
    memcpy(c->name, e->name, e->n * sizeof(void *)); memcpy(c->val, e->val, e->n * sizeof(jv)); memcpy(c->fl, e->fl, e->n);
    c->n = e->n;
    return c;
}
/* (4.3) у больших окружений (модуль YouTube — тысячи переменных) — хэш имён: раньше каждое имя искали перебором */
static void hx_build(struct jenv *e)
{
    int cap = 32; while (cap < e->n * 2) cap *= 2;
    e->hx = 0; e->hn = 0;
    int *h = (int *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(int), G_RAW) + 1);
    for (int i = 0; i < e->n; i++) { u32 j = HX_H(e->name[i]) & (cap - 1); while (h[j]) j = (j + 1) & (cap - 1); h[j] = i + 1; }
    e->hx = h; e->hcap = cap; e->hn = e->n;
}
static int env_find(struct jenv *e, struct jstr *k)
{
    if (e->n < HX_MIN) { for (int i = 0; i < e->n; i++) if (e->name[i] == k) return i; return -1; }
    if (!e->hx || e->hn != e->n) hx_build(e);
    for (u32 j = HX_H(k) & (e->hcap - 1); e->hx[j]; j = (j + 1) & (e->hcap - 1)) if (e->name[e->hx[j] - 1] == k) return e->hx[j] - 1;
    return -1;
}
static jv *lookup(struct jenv *e, struct jstr *k, u8 **fl)
{
    for (; e; e = e->up) { int i = env_find(e, k); if (i >= 0) { if (fl) *fl = &e->fl[i]; return &e->val[i]; } }
    return 0;
}

static void ref_error(struct jstr *k)
{
    char m[120]; ksprintf(m, "%s is not defined", k->d);
    js_throw_err("ReferenceError", m);
}
static jv get_var(struct jenv *e, struct jstr *k)
{
    jv *p = lookup(e, k, 0);
    if (p) return *p;
    struct jprop *gp = js_own(js_global, k);
    if (gp) return (gp->fl & P_GET) ? js_get(jobjv(js_global), k) : gp->v;
    jv v = js_get(jobjv(js_global), k);                 /* через прототип (Object.prototype...) */
    if (v.t == JU && !js_has(jobjv(js_global), k)) ref_error(k);
    return v;
}
static void set_var(struct jenv *e, struct jstr *k, jv v)
{
    u8 *fl;
    jv *p = lookup(e, k, &fl);
    if (p) {
        if (*fl & P_CONST) js_throw_err("TypeError", "Assignment to constant variable.");
        *p = v; return;
    }
    js_set(jobjv(js_global), k, v);
}

/* ================= стек и ошибки ================= */
int js_cur_line;                                          /* (4.0) строка текущей инструкции (для ошибок) */
static int tcount;
static void stack_check(void)
{
    if (!(++tcount & 255)) js_time_check();
    volatile unsigned long here;
    unsigned long sp = (unsigned long)&here;
#ifdef DBG
    if (js_stack_top - sp > js_stack_limit()) printf("depth %d used %lu\n", depth, js_stack_top - sp);
#endif
    if (depth > 100000 || (js_stack_top && js_stack_top - sp > js_stack_limit())) js_throw_err("RangeError", "Maximum call stack size exceeded");
}

static void not_fn(struct node *callee)
{
    char m[140];
    if (callee->type == N_ID) ksprintf(m, "%s is not a function", callee->s->d);
    else if (callee->type == N_MEMBER) ksprintf(m, "%s%s%s is not a function", callee->a->type == N_ID ? callee->a->s->d : "", callee->a->type == N_ID ? "." : "", callee->s->d);
    else ksprintf(m, "the value is not a function");
    js_throw_err("TypeError", m);
}

/* ================= функции ================= */
jv js_fn_prop(struct jobj *f, struct jstr *k, int *found)
{
    if (!A_prototype) return js_undef;
    if (f->cls == C_FUNC) {
        struct node *fn = f->x.f.fn;
        if (k == A_prototype) {
            if (fn && (fn->flags & (F_ARROW | F_METHOD))) return js_undef;
            struct jobj *p = js_obj_new(P_Object, C_OBJ);
            js_def(p, A_constructor, jobjv(f), P_HIDE);
            js_def(f, A_prototype, jobjv(p), P_HIDE);
            *found = 1;
            return jobjv(p);
        }
        if (k == A_name) { *found = 1; struct node *cl = f->x.f.cls; return cl ? jstrv(cl->s ? cl->s : js_atom_c("")) : jstrv(fn && fn->s ? fn->s : js_atom_c("")); }   /* (4.7) у класса с constructor имя было "constructor" */
        if (k == A_length) { *found = 1; return jnum(fn ? fn->op : 0); }
    } else if (f->cls == C_NATIVE) {
        if (k == A_name) { *found = 1; return jstrv(js_str_c(f->x.nat.name ? f->x.nat.name : "")); }
        if (k == A_length) { *found = 1; return jnum(1); }
    } else if (f->cls == C_BOUND) {
        if (k == A_name) { *found = 1; return jstrv(js_str_c("bound")); }
    }
    return js_undef;
}

/* (4.4) имя безымянной функции по месту: var f = function(){}, {a: () => 1}, x = function(){} */
static void infer_name(jv v, struct jstr *k)
{
    if (v.t != JO || v.u.o->cls != C_FUNC || !k || js_own(v.u.o, A_name)) return;
    js_def(v.u.o, A_name, jstrv(k), P_HIDE);
}
static jv make_fn(struct node *fn, struct jenv *e, struct jobj *home)
{
    struct jobj *f = js_obj_new(P_Function, C_FUNC);
    f->x.f.fn = fn; f->x.f.env = e; f->x.f.home = home; f->x.f.self = js_undef;
    return jobjv(f);
}

/* var-имена функции, функции-объявления в списке */
static void hoist_vars(struct node *fn, struct jenv *e, int global)
{
    for (struct node *v = fn->c; v; v = v->next) {
        if (global) { if (!js_own(js_global, v->s)) js_def(js_global, v->s, js_undef, 0); }
        else if (!env_own(e, v->s)) env_def(e, v->s, js_undef, 0);
    }
}
static void hoist(struct node *list, struct jenv *e)
{
    for (struct node *s = list; s; s = s->next)
        if (s->type == N_FUNC && (s->flags & F_DECL)) {
            jv f = make_fn(s, e, 0);
            if (e == script_env) js_def(js_global, s->s, f, 0);
            else env_def(e, s->s, f, 0);
        }
}

static void init_fields(struct jobj *cls_fn, jv self)
{
    struct node *c = cls_fn->x.f.cls;
    if (!c) return;
    for (struct node *m = c->b; m; m = m->next) {
        if (m->type != N_FIELD || (m->flags & F_STATIC)) continue;
        jv key = (m->flags & F_COMP) ? jstrv(js_tostr(eval(m->a, cls_fn->x.f.env))) : jstrv(m->s);
        jv v = js_undef;
        if (m->b) { jv f = make_fn(m->b, cls_fn->x.f.env, cls_fn->x.f.home); v = js_call(f, self, 0, 0); }
        js_set(self, js_key(key), v);
    }
}

static jv run_body(struct jobj *f, struct node *fn, struct jenv *e)
{
    if (fn->flags & F_EXPRBODY) return eval(fn->b, e);
    hoist(fn->b->a, e);
    for (struct node *s = fn->b->a; s; s = s->next) {
        int r = exec(s, e);
        if (r == CF_RET) return cf_val;
        if (r != CF_NORM) break;
    }
    (void)f;
    return js_undef;
}

#ifdef JS_POSINFO
int js_cs_line[8192];                                    /* отладка: строки вызванных функций по глубине */
int js_cs_depth(void) { return depth; }
#endif
static jv call_fn(struct jobj *f, jv self, jv *args, int argc, int ctor)
{
    struct node *fn = f->x.f.fn;
    stack_check();
    if (fn && !fn->b && fn->d) { extern void js_lazy_parse(struct node *); js_lazy_parse(fn); }   /* (4.1) ленивый разбор */
    depth++;
#ifdef JS_POSINFO
    if (depth < 8192) js_cs_line[depth] = js_cur_line;    /* откуда позвали */
#endif
    struct jenv *e = env_new(f->x.f.env, 8);
    e->isfn = 1;
    if (!fn) {                                           /* класс без constructor */
        struct jobj *parent = f->x.f.cls && f->x.f.cls->a ? f->proto : 0;
        if (parent && js_callable(jobjv(parent))) {
            if (parent->cls == C_FUNC) call_fn(parent, self, args, argc, 1);
            else { int s = js_new_call; js_new_call = 2; js_call(jobjv(parent), self, args, argc); js_new_call = s; }
        }
        init_fields(f, self);
        depth--;
        return js_undef;
    }
    if ((fn->flags & F_GEN) && !js_gen_starting) { depth--; return js_gen_new(f, self, args, argc); }   /* (4.0) */
    js_gen_starting = 0;
    int as_body = js_async_body; js_async_body = 0;      /* (4.4) тело async-функции на её стеке */
    if ((fn->flags & F_ASYNC) && !(fn->flags & F_GEN) && !as_body) { jv ar; if (js_async_start(f, self, args, argc, &ar)) { depth--; return ar; } }
    if (!(fn->flags & F_ARROW)) {
        if (self.t == JU || self.t == JNULL) self = jobjv(js_global);
        env_def(e, A_this, self, 0);
        if (f->x.f.home) env_def(e, A_home, jobjv(f->x.f.home), 0);
        if (f->x.f.cls) env_def(e, A_ctor, jobjv(f), 0);
        if (fn->flags & F_ARGS) {
            struct jobj *a = js_arr_new(argc);
            for (int i = 0; i < argc; i++) a->a[i] = args[i];
            a->alen = argc;
            env_def(e, A_arguments, jobjv(a), 0);
        }
        if (fn->s && !(fn->flags & (F_DECL | F_METHOD))) env_def(e, fn->s, jobjv(f), 0);   /* имя функции-выражения */
    }
    int i = 0;
    for (struct node *p = fn->a; p; p = p->next, i++) {
        if (p->type == N_REST) {
            struct jobj *r = js_arr_new(argc > i ? argc - i : 0);
            for (int k = i; k < argc; k++) r->a[r->alen++] = args[k];
            bind(p->a, jobjv(r), e, 1);
            break;
        }
        bind(p, i < argc ? args[i] : js_undef, e, 1);
    }
    hoist_vars(fn, e, 0);
    if (ctor && f->x.f.cls && !f->x.f.cls->a) init_fields(f, self);
    jv r;
    if ((fn->flags & F_ASYNC) && !as_body) {            /* стеков не хватило: как раньше, сразу */
        struct jobj *pr; jv pv = js_promise_new(&pr);
        struct jcatch c; c.up = js_trap; c.val = js_undef; c.depth = depth;
        js_trap = &c;
        if (__builtin_setjmp(c.jb) == 0) {
            jv v = run_body(f, fn, e);
            js_trap = c.up;
            js_promise_settle(pr, 1, v);
        } else {
            js_trap = c.up; depth = c.depth;
            if (js_killed) js_throw(c.val);
            js_promise_settle(pr, 0, c.val);
        }
        r = pv;
    } else r = run_body(f, fn, e);
    depth--;
    return r;
}

jv js_call(jv fv, jv self, jv *args, int n)
{
    if (fv.t != JO) js_throw_err("TypeError", "the value is not a function");
    struct jobj *f = fv.u.o;
    switch (f->cls) {
    case C_FUNC: return call_fn(f, self, args, n, 0);
    case C_NATIVE: { int s = js_new_call; js_new_call = 0; stack_check(); depth++; jv r = f->x.nat.fn(self, args, n, f->x.nat.data); depth--; js_new_call = s; return r; }
    case C_BOUND: {
        JS_SP_CHECK();
        int tot = f->x.bnd.n + n;
        jv *all = tot ? (jv *)((struct gch *)js_alloc(sizeof(struct gch) + tot * sizeof(jv), G_RAW) + 1) : 0;
        for (int i = 0; i < f->x.bnd.n; i++) all[i] = f->x.bnd.args[i];
        for (int i = 0; i < n; i++) all[f->x.bnd.n + i] = args[i];
        return js_call(jobjv(f->x.bnd.target), f->x.bnd.self, all, tot);
    }
    }
    js_throw_err("TypeError", "the value is not a function");
}

jv js_construct(jv fv, jv *args, int n)
{
    JS_SP_CHECK();
    if (fv.t != JO) js_throw_err("TypeError", "the value is not a constructor");
    struct jobj *f = fv.u.o;
    if (f->cls == C_BOUND) {                             /* (4.0) new от bind: с заранее привязанными аргументами */
        int tot = f->x.bnd.n + n;
        if (!f->x.bnd.n) return js_construct(jobjv(f->x.bnd.target), args, n);
        jv *all = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + tot * sizeof(jv), G_RAW) + 1);
        for (int i = 0; i < f->x.bnd.n; i++) all[i] = f->x.bnd.args[i];
        for (int i = 0; i < n; i++) all[f->x.bnd.n + i] = args[i];
        return js_construct(jobjv(f->x.bnd.target), all, tot);
    }
    if (f->cls == C_NATIVE) {
        int s = js_new_call; js_new_call = 1;
        jv r = f->x.nat.fn(js_undef, args, n, f->x.nat.data);
        js_new_call = s;
        return r;
    }
    if (f->cls != C_FUNC || (f->x.f.fn && (f->x.f.fn->flags & (F_ARROW | F_METHOD)) && !f->x.f.cls)) js_throw_err("TypeError", "the value is not a constructor");
    jv pr = js_get(fv, A_prototype);
    struct jobj *o = js_obj_new(pr.t == JO ? pr.u.o : P_Object, C_OBJ);
    /* наследник встроенного (Error, Array, Map...): объект делает предок */
    struct jobj *base = f;
    while (base->cls == C_FUNC && base->x.f.cls && base->x.f.cls->a && base->proto) base = base->proto;
    if (base != f && base->cls == C_NATIVE) {
        jv b = js_construct(jobjv(base), args, n);
        if (b.t == JO) { js_set_proto(b.u.o, o->proto); o = b.u.o; }
    }
    jv r = call_fn(f, jobjv(o), args, n, 1);
    return r.t == JO ? r : jobjv(o);
}

int js_instanceof(jv v, jv ctor)
{
    if (!js_callable(ctor)) js_throw_err("TypeError", "Right-hand side of 'instanceof' is not callable");
    if (v.t != JO) return 0;
    jv p = js_get(ctor, A_prototype);
    if (p.t != JO) return 0;
    for (struct jobj *o = v.u.o->proto; o; o = o->proto) if (o == p.u.o) return 1;
    return 0;
}

/* ================= перебор ================= */
jv js_iter_list(jv v, int *n)
{
    if (v.t == JO && (v.u.o->cls == C_ARR || v.u.o->cls == C_ARGS)) { *n = v.u.o->alen; return v; }
    if (v.t == JO && v.u.o->cls == C_TA) {
        int len = js_ta_len(v.u.o);
        struct jobj *a = js_arr_new(len);
        for (int i = 0; i < len; i++) a->a[a->alen++] = js_ta_get(v.u.o, i);
        *n = len; return jobjv(a);
    }
    if (v.t == JS) {
        struct jstr *s = v.u.s;
        int cnt = js_ulen(s);
        struct jobj *a = js_arr_new(cnt);
        for (int i = 0, off = 0; off < s->len; i++) {
            int l = (u8)s->d[off] < 0x80 ? 1 : (u8)s->d[off] < 0xE0 ? 2 : (u8)s->d[off] < 0xF0 ? 3 : 4;
            if (off + l > s->len) l = s->len - off;       /* оборванная буква в конце */
            a->a[a->alen++] = jstrv(js_str_new(s->d + off, l));
            off += l;
        }
        *n = a->alen;
        return jobjv(a);
    }
    if (v.t == JO) {
        jv it = js_get_c(v, "%iter");                    /* Map, Set и [Symbol.iterator]() */
        if (js_callable(it)) {
            jv r = js_call(it, v, 0, 0);
            if (r.t == JO && r.u.o->cls == C_ARR) { *n = r.u.o->alen; return r; }
            jv la; if (js_list_iter_arr(r, &la)) { *n = la.u.o->alen; return la; }
            if (r.t == JO) v = r;
        }
        jv nx = js_get_c(v, "next");                     /* итератор: next() -> {value, done} */
        if (js_callable(nx)) {
            struct jobj *a = js_arr_new(0);
            for (int k = 0; k < 100000; k++) {
                jv r = js_call(nx, v, 0, 0);
                if (r.t != JO || js_truthy(js_get_c(r, "done"))) break;
                js_arr_push(a, js_get_c(r, "value"));
            }
            *n = a->alen;
            return jobjv(a);
        }
        jv len = js_get(v, A_length);                    /* похоже на массив */
        if (len.t == JN && v.u.o->cls == C_EL) {
            int cnt = js_toint(len);
            struct jobj *a = js_arr_new(cnt);
            for (int i = 0; i < cnt; i++) a->a[a->alen++] = js_get_idx(v, jnum(i));
            *n = cnt; return jobjv(a);
        }
    }
    js_throw_err("TypeError", "the value is not iterable");
}

/* ключи для for-in и Object.keys */
static void sort_index_keys(jv *a, int n)                /* сортировка кучей: ключей бывают тысячи, часто уже по порядку */
{
    int ok = 1;
    for (int i = 1; i < n && ok; i++) ok = js_index_of(a[i - 1].u.s) < js_index_of(a[i].u.s);
    if (ok) return;
    for (int s = n / 2 - 1, e = n; e > 1; ) {
        if (s < 0) { jv t = a[0]; a[0] = a[--e]; a[e] = t; }
        int i = s < 0 ? 0 : s; s = s < 0 ? -1 : s - 1;
        for (int c; (c = 2 * i + 1) < e; i = c) {
            if (c + 1 < e && js_index_of(a[c].u.s) < js_index_of(a[c + 1].u.s)) c++;
            if (js_index_of(a[i].u.s) >= js_index_of(a[c].u.s)) break;
            jv t = a[i]; a[i] = a[c]; a[c] = t;
        }
    }
}
jv js_keys(jv v, int own)
{
    struct jobj *r = js_arr_new(0);
    if (v.t == JS) { int n = js_ulen(v.u.s); for (int i = 0; i < n; i++) js_arr_push(r, jstrv(js_tostr(jnum(i)))); return jobjv(r); }
    if (v.t != JO) return jobjv(r);
    int lvl = 0;
    for (struct jobj *o = v.u.o; o && lvl < 50; o = o->proto, lvl++) {
        if (o->cls == C_ARR || o->cls == C_ARGS) for (int i = 0; i < o->alen; i++) { if (!js_is_hole(o->a[i])) js_arr_push(r, jstrv(js_tostr(jnum(i)))); }
        int nums = 0, at = r->alen;                       /* (4.7) ключи-числа идут первыми и по возрастанию */
        for (int i = 0; i < o->np; i++) {
            char c = o->p[i].k->d[0];
            if (c < '0' || c > '9' || (o->p[i].fl & P_HIDE)) continue;
            int x = js_index_of(o->p[i].k), dup = 0;
            if (x < 0) continue;
            if (lvl) for (int j = 0; j < at; j++) if (r->a[j].u.s == o->p[i].k) { dup = 1; break; }
            if (dup) { nums++; continue; }
            js_arr_push(r, jstrv(o->p[i].k));
            nums++;
        }
        if (r->alen - at > 1) sort_index_keys(r->a + at, r->alen - at);
        for (int i = 0; i < o->np; i++) {
            if (o->p[i].fl & P_HIDE) continue;
            if (o->p[i].k->d[0] == '%') continue;
            if (nums && o->p[i].k->d[0] >= '0' && o->p[i].k->d[0] <= '9' && js_index_of(o->p[i].k) >= 0) continue;
            int dup = 0;
            if (lvl) for (int j = 0; j < r->alen; j++) if (r->a[j].u.s == o->p[i].k) { dup = 1; break; }
            if (!dup) js_arr_push(r, jstrv(o->p[i].k));
        }
        if (own) break;
    }
    return jobjv(r);
}

/* ================= присваивание по шаблону ================= */
/* mode: 0 — присвоить, 1 — let/параметр, 2 — const, 3 — var */
__attribute__((noinline)) static void bind(struct node *p, jv v, struct jenv *e, int mode)
{
    switch (p->type) {
    case N_ID:
        if (mode == 0 || mode == 3) set_var(e, p->s, v);
        else env_def(e, p->s, v, mode == 2 ? P_CONST : 0);
        return;
    case N_DEFAULT:
        if (v.t == JU && p->b) v = eval(p->b, e);
        bind(p->a, v, e, mode);
        return;
    case N_MEMBER: { jv o = eval(p->a, e); js_set(o, p->s, v); return; }
    case N_INDEX: { jv o = eval(p->a, e); jv k = eval(p->b, e); js_set_idx(o, k, v); return; }
    case N_PATTERN_ARR: {
        int n; jv list = js_iter_list(v, &n);
        int i = 0;
        for (struct node *x = p->a; x; x = x->next, i++) {
            if (x->type == N_HOLE) continue;
            if (x->type == N_REST) {
                struct jobj *r = js_arr_new(0);
                for (int k = i; k < n; k++) js_arr_push(r, list.u.o->a[k]);
                bind(x->a, jobjv(r), e, mode);
                break;
            }
            bind(x, i < n ? list.u.o->a[i] : js_undef, e, mode);
        }
        return;
    }
    case N_PATTERN_OBJ: {
        if (v.t == JU || v.t == JNULL) js_throw_err("TypeError", "Cannot destructure undefined or null");
        struct jobj *used = js_arr_new(0);
        for (struct node *x = p->a; x; x = x->next) {
            if (x->type == N_REST) {
                struct jobj *r = js_obj_new(P_Object, C_OBJ);
                jv ks = js_keys(v, 1);
                for (int i = 0; i < ks.u.o->alen; i++) {
                    struct jstr *k = js_atom(ks.u.o->a[i].u.s);
                    int skip = 0;
                    for (int j = 0; j < used->alen; j++) if (used->a[j].u.s == k) skip = 1;
                    if (!skip) js_def(r, k, js_get(v, k), 0);
                }
                bind(x->a, jobjv(r), e, mode);
                break;
            }
            struct jstr *k = (x->flags & F_COMP) ? js_key(eval(x->a, e)) : js_atom(x->s);
            js_arr_push(used, jstrv(k));
            bind(x->b, js_get(v, k), e, mode);
        }
        return;
    }
    }
    js_throw_err("SyntaxError", "invalid assignment target");
}

/* ================= операции ================= */
__attribute__((noinline)) static jv add(jv a, jv b)
{
    if (a.t == JN && b.t == JN) return jnum(a.u.n + b.u.n);
    a = js_toprim(a, 2); b = js_toprim(b, 2);
    if (a.t == JS || b.t == JS) return jstrv(js_str_cat(js_tostr(a), js_tostr(b)));
    return jnum(js_tonum(a) + js_tonum(b));
}
static int less(jv a, jv b, int *undef)                  /* a < b; undef — NaN */
{
    a = js_toprim(a, 0); b = js_toprim(b, 0);
    *undef = 0;
    if (a.t == JS && b.t == JS) return js_str_cmp(a.u.s, b.u.s) < 0;
    f64 x = js_tonum(a), y = js_tonum(b);
    if (js_isnan(x) || js_isnan(y)) { *undef = 1; return 0; }
    return x < y;
}
static jv binop(int op, jv a, jv b)
{
    int u;
    switch (op) {
    case '+': return add(a, b);
    case '-': return jnum(js_tonum(a) - js_tonum(b));
    case '*': return jnum(js_tonum(a) * js_tonum(b));
    case '/': return jnum(js_tonum(a) / js_tonum(b));
    case '%': return jnum(js_fmod(js_tonum(a), js_tonum(b)));
    case 'P': return jnum(js_pow(js_tonum(a), js_tonum(b)));
    case '<': return jbool(less(a, b, &u));
    case '>': return jbool(less(b, a, &u));
    case 'l': { int r = less(b, a, &u); return jbool(!u && !r); }
    case 'g': { int r = less(a, b, &u); return jbool(!u && !r); }
    case 'e': return jbool(js_loose_eq(a, b));
    case 'n': return jbool(!js_loose_eq(a, b));
    case 'E': return jbool(js_strict_eq(a, b));
    case 'X': return jbool(!js_strict_eq(a, b));
    case '&': return jnum((i32)(js_touint(a) & js_touint(b)));
    case '|': return jnum((i32)(js_touint(a) | js_touint(b)));
    case '^': return jnum((i32)(js_touint(a) ^ js_touint(b)));
    case 'L': return jnum((i32)(js_touint(a) << (js_touint(b) & 31)));
    case 'R': return jnum((i32)js_touint(a) >> (js_touint(b) & 31));
    case 'U': return jnum((f64)(js_touint(a) >> (js_touint(b) & 31)));
    case 'I': return jbool(js_instanceof(a, b));
    case 'N': return jbool(js_has(b, js_key(a)));
    }
    return js_undef;
}

static jv this_val(struct jenv *e)
{
    jv *t = lookup(e, A_this, 0);
    return t ? *t : jobjv(js_global);
}

__attribute__((noinline)) static int eval_args(struct node *list, struct jenv *e, jv **out)
{
    int n = 0, spread = 0;
    for (struct node *a = list; a; a = a->next) { n++; if (a->type == N_SPREAD) spread = 1; }
    if (!n) { *out = 0; return 0; }
    if (!spread) {
        jv *v = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + n * sizeof(jv), G_RAW) + 1);
        int i = 0;
        for (struct node *a = list; a; a = a->next) v[i++] = eval(a, e);
        *out = v;
        return n;
    }
    struct jobj *all = js_arr_new(0);
    for (struct node *a = list; a; a = a->next) {
        if (a->type == N_SPREAD) {
            int k; jv l = js_iter_list(eval(a->a, e), &k);
            for (int i = 0; i < k; i++) js_arr_push(all, l.u.o->a[i]);
        } else js_arr_push(all, eval(a, e));
    }
    *out = all->a;
    return all->alen;
}

/* super: объект, где искать (прототип "дома" метода) */
static struct jobj *super_obj(struct jenv *e)
{
    jv *h = lookup(e, A_home, 0);
    if (!h || h->t != JO) js_throw_err("SyntaxError", "'super' keyword unexpected here");
    return h->u.o->proto;
}

__attribute__((noinline)) static jv eval_class(struct node *c, struct jenv *e)
{
    jv parent = js_undef;
    if (c->a) {
        parent = eval(c->a, e);
        if (parent.t != JNULL && !js_callable(parent)) js_throw_err("TypeError", "Class extends value is not a constructor");
    }
    struct jenv *ce = env_new(e, 2);
    struct jobj *proto = js_obj_new(P_Object, C_OBJ);
    if (parent.t == JO) { jv pp = js_get(parent, A_prototype); proto->proto = pp.t == JO ? pp.u.o : 0; }
    else if (parent.t == JNULL) proto->proto = 0;
    struct node *ctor = 0;
    for (struct node *m = c->b; m; m = m->next)
        if (m->type == N_PROP && !(m->flags & (F_STATIC | F_COMP)) && m->s && !strcmp(m->s->d, "constructor")) ctor = m->b;
    struct jobj *F = js_obj_new(parent.t == JO ? parent.u.o : P_Function, C_FUNC);
    F->x.f.fn = ctor; F->x.f.env = ce; F->x.f.home = proto; F->x.f.cls = c; F->x.f.self = js_undef;
    js_def(F, A_prototype, jobjv(proto), P_HIDE);
    js_def(proto, A_constructor, jobjv(F), P_HIDE);
    if (c->s) env_def(ce, c->s, jobjv(F), P_CONST);
    for (struct node *m = c->b; m; m = m->next) {
        if (m->type != N_PROP || m->b == ctor) continue;
        struct jobj *target = (m->flags & F_STATIC) ? F : proto;
        if (m->s == A_static && (m->flags & F_STATIC)) { js_call(make_fn(m->b, ce, F), jobjv(F), 0, 0); continue; }
        struct jstr *k = (m->flags & F_COMP) ? js_key(eval(m->a, ce)) : js_atom(m->s);
        jv f = make_fn(m->b, ce, target);
        if (m->flags & (F_GET | F_SET)) {
            struct jprop *p = js_own(target, k);
            if (!p || !(p->fl & P_GET)) { js_def(target, k, js_undef, P_GET | P_HIDE); p = js_own(target, k); }
            js_acc_put(p, !(m->flags & F_GET), f);
        } else js_def(target, k, f, P_HIDE);
    }
    for (struct node *m = c->b; m; m = m->next) {        /* статические поля */
        if (m->type != N_FIELD || !(m->flags & F_STATIC)) continue;
        struct jstr *k = (m->flags & F_COMP) ? js_key(eval(m->a, ce)) : js_atom(m->s);
        jv v = m->b ? js_call(make_fn(m->b, ce, F), jobjv(F), 0, 0) : js_undef;
        js_def(F, k, v, 0);
    }
    return jobjv(F);
}

__attribute__((noinline)) static jv eval_obj(struct node *n, struct jenv *e)
{
    struct jobj *o = js_obj_new(P_Object, C_OBJ);
    for (struct node *p = n->a; p; p = p->next) {
        if (p->type == N_SPREAD) {
            jv src = eval(p->a, e);
            if (src.t == JO || src.t == JS) {
                jv ks = js_keys(src, 1);
                for (int i = 0; i < ks.u.o->alen; i++) { struct jstr *k = js_atom(ks.u.o->a[i].u.s); js_def(o, k, js_get(src, k), 0); }
            }
            continue;
        }
        struct jstr *k = (p->flags & F_COMP) ? js_key(eval(p->a, e)) : js_atom(p->s);
        if (p->flags & (F_GET | F_SET)) {
            jv f = make_fn(p->b, e, o);
            struct jprop *pr = js_own(o, k);
            if (!pr || !(pr->fl & P_GET)) { js_def(o, k, js_undef, P_GET); pr = js_own(o, k); }
            js_acc_put(pr, !(p->flags & F_GET), f);
            continue;
        }
        jv v = (p->flags & F_METHOD) ? make_fn(p->b, e, o) : eval(p->b, e);
        if (!(p->flags & F_METHOD) && p->b && (p->b->type == N_FUNC || p->b->type == N_CLASS) && !p->b->s) infer_name(v, k);
        if (k == js_atom_c("__proto__") && !(p->flags & F_COMP)) { if (v.t == JO) js_set_proto(o, v.u.o); else if (v.t == JNULL) o->proto = 0; continue; }
        js_def(o, k, v, 0);
    }
    return jobjv(o);
}

__attribute__((noinline)) static jv eval_tpl(struct node *n, struct jenv *e)
{
    struct jstr *r = js_atom_c("");
    for (struct node *p = n->a; p; p = p->next) {
        jv v = eval(p, e);
        r = js_str_cat(r, js_tostr(p->type == N_STR ? v : js_toprim(v, 1)));
    }
    return jstrv(r);
}

/* присваивание с операцией: target op= value */
__attribute__((noinline)) static jv assign_op(struct node *n, struct jenv *e)
{
    struct node *t = n->a;
    int op = n->op;
    jv obj = js_undef, key = js_undef, cur;
    if (t->type == N_ID) cur = get_var(e, t->s);
    else if (t->type == N_MEMBER) { obj = eval(t->a, e); key = jstrv(t->s); cur = js_get(obj, t->s); }
    else { obj = eval(t->a, e); key = eval(t->b, e); cur = js_get_idx(obj, key); }
    jv v;
    if (op == 'A' || op == 'O' || op == 'Q') {
        int keep = op == 'A' ? !js_truthy(cur) : op == 'O' ? js_truthy(cur) : (cur.t != JU && cur.t != JNULL);
        if (keep) return cur;
        v = eval(n->b, e);
    } else v = binop(op, cur, eval(n->b, e));
    if (t->type == N_ID) set_var(e, t->s, v);
    else if (t->type == N_MEMBER) js_set(obj, key.u.s, v);
    else js_set_idx(obj, key, v);
    return v;
}

__attribute__((noinline)) static jv eval_call(struct node *n, struct jenv *e)
{
    struct node *c = n->a;
    jv self = js_undef, f;
    if (c->type == N_SUPER) {                            /* super(...) в конструкторе */
        jv *ct = lookup(e, A_ctor, 0);
        if (!ct) js_throw_err("SyntaxError", "'super' keyword unexpected here");
        struct jobj *me = ct->u.o, *parent = me->proto;
        jv th = this_val(e);
        jv *args; int argc = eval_args(n->b, e, &args);
        if (parent && parent->cls == C_FUNC) call_fn(parent, th, args, argc, 1);
        else if (parent && parent->cls == C_NATIVE) { int s = js_new_call; js_new_call = 2; parent->x.nat.fn(th, args, argc, parent->x.nat.data); js_new_call = s; }
        init_fields(me, th);
        return js_undef;
    }
    if (c->type == N_MEMBER || c->type == N_INDEX) {
        if (c->a->type == N_SUPER) { self = this_val(e); jv so = jobjv(super_obj(e)); f = c->type == N_MEMBER ? js_get(so, c->s) : js_get_idx(so, eval(c->b, e)); }
        else {
            self = eval(c->a, e);
            if (js_short) return js_undef;
            if ((c->flags & F_OPT) && (self.t == JU || self.t == JNULL)) { js_short = 1; return js_undef; }
            f = c->type == N_MEMBER ? js_get(self, c->s) : js_get_idx(self, eval(c->b, e));
        }
    } else {
        f = eval(c, e);
        if (js_short) return js_undef;
    }
    if ((n->flags & F_OPT) && (f.t == JU || f.t == JNULL)) { js_short = 1; return js_undef; }
    if (!js_callable(f)) not_fn(c);
    jv *args; int argc = eval_args(n->b, e, &args);
    /* (4.4) прямой eval(строка): код видит переменные вокруг (BotGuard YouTube так собирает свои функции) */
    if (c->type == N_ID && c->s == A_eval && f.t == JO && f.u.o->cls == C_NATIVE && argc > 0 && args[0].t == JS && e != script_env) {
        extern void *js_eval_native_ptr(void);
        if ((void *)f.u.o->x.nat.fn == js_eval_native_ptr()) {
            struct jstr *src = args[0].u.s;
#ifdef JS_HOST
            { extern struct jstr *js_host_eval_hook(struct jstr *); src = js_host_eval_hook(src); }
#endif
            int was = src->h.perm; src->h.perm = 1;
            struct node *prog = js_parse(src->d, src->len, "eval");
            src->h.perm = was;
            hoist_vars(prog, e, 0);
            hoist(prog->a, e);
            jv last = js_undef;
            for (struct node *st = prog->a; st; st = st->next) {
                if (st->type == N_EXPR) { last = eval(st->a, e); continue; }
                int r = exec(st, e);
                if (r != CF_NORM) break;
            }
            return last;
        }
    }
    return js_call(f, self, args, argc);
}

__attribute__((noinline)) static jv eval_update(struct node *n, struct jenv *e)
{
    struct node *t = n->a;
    jv obj = js_undef, key = js_undef;
    f64 old;
    if (t->type == N_ID) old = js_tonum(get_var(e, t->s));
    else if (t->type == N_MEMBER) { obj = eval(t->a, e); old = js_tonum(js_get(obj, t->s)); }
    else if (t->type == N_INDEX) { obj = eval(t->a, e); key = eval(t->b, e); old = js_tonum(js_get_idx(obj, key)); }
    else js_throw_err("SyntaxError", "invalid ++/-- target");
    jv nv = jnum(n->op == '+' ? old + 1 : old - 1);
    if (t->type == N_ID) set_var(e, t->s, nv);
    else if (t->type == N_MEMBER) js_set(obj, t->s, nv);
    else js_set_idx(obj, key, nv);
    return (n->flags & F_PREFIX) ? nv : jnum(old);
}

__attribute__((noinline)) static jv eval_ttag(struct node *n, struct jenv *e)
{
        jv self = js_undef, tag;                          /* (4.7) obj.tag`...`: this — obj */
        if (n->a->type == N_MEMBER && n->a->a->type != N_SUPER) { self = eval(n->a->a, e); tag = js_get(self, n->a->s); }
        else tag = eval(n->a, e);
        struct jobj *strs = js_arr_new(0), *raw = js_arr_new(0);
        jv vals[32]; int nv = 1;
        int i = 0;
        for (struct node *p = n->b->a; p; p = p->next, i++) {
            if (i % 2 == 0) { js_arr_push(strs, jstrv(p->s)); js_arr_push(raw, jstrv(p->a ? p->a->s : p->s)); }
            else if (nv < 32) vals[nv++] = eval(p, e);
        }
        js_def(strs, A_raw, jobjv(raw), P_HIDE);
        vals[0] = jobjv(strs);
        jv *args = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + nv * sizeof(jv), G_RAW) + 1);
        memcpy(args, vals, nv * sizeof(jv));
        return js_call(tag, self, args, nv);
    }

static jv eval(struct node *n, struct jenv *e)
{
    JS_SP_CHECK();                                       /* (4.6) 1+1+1+... сто тысяч раз: рекурсия без вызовов функций */
    switch (n->type) {
    case N_NUM: return jnum(n->n);
    case N_STR: return jstrv(n->s);
    case N_TPL: return eval_tpl(n, e);
    case N_ID: return get_var(e, n->s);
    case N_THIS: {
        jv t = this_val(e);
        if (!n->op) return t;                             /* (4.7) new.target: класс нового объекта */
        if (t.t != JO || t.u.o == js_global) return js_undef;
        jv c = js_get(t, A_constructor); return js_callable(c) ? c : js_undef;
    }
    case N_TRUE: return js_true;
    case N_FALSE: return js_false;
    case N_NULL: return js_null;
    case N_UNDEF: return js_undef;
    case N_RE: return jobjv(js_re_new(n->s, n->a->s));
    case N_ARR: {
        struct jobj *a = js_arr_new(0);
        for (struct node *x = n->a; x; x = x->next) {
            if (x->type == N_HOLE) js_arr_push(a, js_hole);
            else if (x->type == N_SPREAD) { int k; jv l = js_iter_list(eval(x->a, e), &k); for (int i = 0; i < k; i++) js_arr_push(a, l.u.o->a[i]); }
            else js_arr_push(a, eval(x, e));
        }
        return jobjv(a);
    }
    case N_OBJ: return eval_obj(n, e);
    case N_FUNC: return make_fn(n, e, 0);
    case N_CLASS: return eval_class(n, e);
    case N_OPTCHAIN: { js_short = 0; jv v = eval(n->a, e); if (js_short) v = js_undef; js_short = 0; return v; }
    case N_MEMBER: {
        if (n->a->type == N_SUPER) return js_get(jobjv(super_obj(e)), n->s);
        jv o = eval(n->a, e);
        if (js_short) return js_undef;
        if ((n->flags & F_OPT) && (o.t == JU || o.t == JNULL)) { js_short = 1; return js_undef; }
#if defined(JS_HOST) && defined(JS_POSINFO)
        if (o.t == JU || o.t == JNULL) js_dbg_badline = n->line;
#endif
        return js_get(o, n->s);
    }
    case N_INDEX: {
        if (n->a->type == N_SUPER) return js_get_idx(jobjv(super_obj(e)), eval(n->b, e));
        jv o = eval(n->a, e);
        if (js_short) return js_undef;
        if ((n->flags & F_OPT) && (o.t == JU || o.t == JNULL)) { js_short = 1; return js_undef; }
        jv k = eval(n->b, e);
#if defined(JS_HOST) && defined(JS_POSINFO)
        if (o.t == JU || o.t == JNULL) js_dbg_badline = n->line;
#endif
        return js_get_idx(o, k);
    }
    case N_CALL: return eval_call(n, e);
    case N_NEW: {
        jv f = eval(n->a, e);
        if (!js_callable(f)) not_fn(n->a);
        jv *args; int argc = eval_args(n->b, e, &args);
        return js_construct(f, args, argc);
    }
    case N_UNARY: {
        jv v = eval(n->a, e);
        switch (n->op) {
        case '!': return jbool(!js_truthy(v));
        case '-': return jnum(-js_tonum(v));
        case '+': return jnum(js_tonum(v));
        default: return jnum((i32)~js_touint(v));
        }
    }
    case N_TYPEOF:
        if (n->a->type == N_ID) {
            jv *p = lookup(e, n->a->s, 0);
            if (!p && !js_has(jobjv(js_global), n->a->s)) return jstrv(js_atom_c("undefined"));
        }
        return jstrv(js_atom_c(js_typeof(eval(n->a, e))));
    case N_VOID: eval(n->a, e); return js_undef;
    case N_DELETE: {
        struct node *t = n->a;
        if (t->type == N_MEMBER) { jv o = eval(t->a, e); if (o.t == JO) return jbool(js_del(o.u.o, js_atom(t->s))); return js_true; }
        if (t->type == N_INDEX) {
            jv o = eval(t->a, e), k = eval(t->b, e);
            if (o.t == JO) {
                if (o.u.o->cls == C_ARR && k.t == JN) { int i = (int)k.u.n; if (i == k.u.n && i >= 0 && i < o.u.o->alen) o.u.o->a[i] = js_hole; return js_true; }   /* (4.7) остаётся дыра, а не undefined */
                return jbool(js_del(o.u.o, js_key(k)));
            }
        }
        return js_true;
    }
    case N_AWAIT: return js_await(eval(n->a, e));
    case N_YIELD: { jv v = eval(n->a, e); return n->op == '*' ? js_yield_star(v) : js_yield(v); }
    case N_UPDATE: return eval_update(n, e);
    case N_BIN: { jv a = eval(n->a, e); jv b = eval(n->b, e); return binop(n->op, a, b); }
    case N_LOGIC: {
        jv a = eval(n->a, e);
        if (n->op == 'A') return js_truthy(a) ? eval(n->b, e) : a;
        if (n->op == 'O') return js_truthy(a) ? a : eval(n->b, e);
        return (a.t == JU || a.t == JNULL) ? eval(n->b, e) : a;
    }
    case N_ASSIGN:
        if (n->op) return assign_op(n, e);
        if (n->a->type == N_MEMBER || n->a->type == N_INDEX) {   /* (4.0) как в JS: сначала объект и ключ, потом значение */
            struct node *t = n->a;
            jv obj = eval(t->a, e);
            if (t->type == N_MEMBER) {
                jv v = eval(n->b, e);
                js_set(obj, t->s, v);
                return v;
            }
            jv key = eval(t->b, e);
            if (key.t == JO) key = jstrv(js_key(key));   /* ключ-объект: в строку до правой части */
            jv v = eval(n->b, e);
            js_set_idx(obj, key, v);
            return v;
        }
        {
            jv v = eval(n->b, e);
            if (n->a->type == N_ID) {                    /* безымянной функции — имя переменной */
                if ((n->b->type == N_FUNC || n->b->type == N_CLASS) && !n->b->s) infer_name(v, n->a->s);
                set_var(e, n->a->s, v);
            } else bind(n->a, v, e, 0);
            return v;
        }
    case N_COND: return js_truthy(eval(n->a, e)) ? eval(n->b, e) : eval(n->c, e);
    case N_SEQ: { jv v = js_undef; for (struct node *x = n->a; x; x = x->next) v = eval(x, e); return v; }
    case N_TTAG: return eval_ttag(n, e);
    case N_SUPER: return jobjv(super_obj(e));
    }
    js_throw_err("SyntaxError", "this kind of expression is not supported");
}

/* ================= инструкции ================= */
/* (4.7) function внутри блока видна и после него: if (x) { function f() {} } f();
   Только если такого имени снаружи нет — в строгом коде блоки не мешают друг другу. */
#define FL_LEAK 64
static void leak_block_fn(struct jstr *k, struct jenv *e)
{
    int i = env_find(e, k);
    if (i < 0 || !e->up) return;
    u8 *fl; jv *o = lookup(e->up, k, &fl);
    if (o) { if (*fl & FL_LEAK) *o = e->val[i]; return; }
    if (js_own(js_global, k)) return;
    struct jenv *f = e->up;
    while (f->up && !f->isfn) f = f->up;
    if (!f->isfn) js_def(js_global, k, e->val[i], 0);
    else env_def(f, k, e->val[i], FL_LEAK);
}
static int block_needs_env(struct node *list)
{
    for (struct node *s = list; s; s = s->next)
        if ((s->type == N_VAR && s->flags) || (s->type == N_FUNC && (s->flags & F_DECL))) return 1;
    return 0;
}

static int loop_body(struct node *body, struct jenv *e, struct jstr *label, int *stop)
{
    int r = exec(body, e);
    *stop = 0;
    if (r == CF_BREAK) { if (!cf_label || cf_label == label) { cf_label = 0; *stop = 1; return CF_NORM; } *stop = 1; return r; }
    if (r == CF_CONT) { if (!cf_label || cf_label == label) { cf_label = 0; return CF_NORM; } *stop = 1; return r; }
    if (r == CF_RET) { *stop = 1; return r; }
    return CF_NORM;
}

static struct jstr *cur_label;

__attribute__((noinline)) static int exec_for(struct node *n, struct jenv *e, struct jstr *label)
{
    struct jenv *le = e;
    int perit = 0;
    if (n->a && n->a->type == N_VAR && n->a->flags) { le = env_new(e, 4); perit = 1; }
    if (n->a) { if (n->a->type == N_VAR) exec(n->a, le); else eval(n->a, le); }
    for (int guard = 0; ; guard++) {
        if (n->b && !js_truthy(eval(n->b, le))) break;
        int stop, r = loop_body(n->d, le, label, &stop);
        if (stop) return r;
        if (perit) le = env_clone(le);
        if (n->c) eval(n->c, le);
        if ((guard & 1023) == 1023) js_gc_maybe();
    }
    return CF_NORM;
}

__attribute__((noinline)) static int exec_forin(struct node *n, struct jenv *e, struct jstr *label, int of)
{
    jv src = eval(n->b, e);
    int cnt;
    jv list;
    if (of && src.t == JO && src.u.o->cls != C_ARR && src.u.o->cls != C_ARGS && src.u.o->cls != C_TA) {
        /* (4.0) итератор (генератор и др.): брать по одному, как в браузере — можно бесконечный */
        jv it = src, f = js_get_c(src, "%iter");
        if (js_callable(f)) it = js_call(f, src, 0, 0);
        jv la;
        if (js_list_iter_arr(it, &la)) { list = la; cnt = la.u.o->alen; goto have_list; }
        if (it.t == JO && it.u.o->cls == C_ARR) { list = it; cnt = it.u.o->alen; goto have_list; }
        jv nx = js_get_c(it, "next");
        if (!js_callable(nx)) { list = js_iter_list(src, &cnt); goto have_list; }
        struct node *tg = n->a;
        int md = 0;
        if (tg->type == N_VAR) { md = tg->flags == F_CONST ? 2 : tg->flags == F_LET ? 1 : 3; tg = tg->a->a; }
        for (int i = 0;; i++) {
            jv r = js_call(nx, it, 0, 0);
            if (r.t != JO) js_throw_err("TypeError", "iterator result is not an object");
            if (js_truthy(js_get_c(r, "done"))) break;
            struct jenv *ie = (md == 1 || md == 2) ? env_new(e, 2) : e;
            bind(tg, js_get_c(r, "value"), ie, md);
            int stop, rr = loop_body(n->c, ie, label, &stop);
            if (stop) {                                    /* break/return: сказать итератору (finally в генераторе) */
                jv rf = js_get_c(it, "return");
                if (js_callable(rf)) js_call(rf, it, 0, 0);
                return rr;
            }
            if ((i & 1023) == 1023) js_gc_maybe();
        }
        return CF_NORM;
    }
    if (of) list = js_iter_list(src, &cnt);
    else { if (src.t == JU || src.t == JNULL) return CF_NORM; list = js_keys(src, 0); cnt = list.u.o->alen; }
have_list:;
    struct node *target = n->a;
    int mode = 0;
    if (target->type == N_VAR) { mode = target->flags == F_CONST ? 2 : target->flags == F_LET ? 1 : 3; target = target->a->a; }
    for (int i = 0; i < (of && list.u.o->cls == C_ARR ? list.u.o->alen : cnt); i++) {
        jv v = list.u.o->a[i];
        struct jenv *ie = (mode == 1 || mode == 2) ? env_new(e, 2) : e;
        bind(target, v, ie, mode);
        int stop, r = loop_body(n->c, ie, label, &stop);
        if (stop) return r;
        if ((i & 1023) == 1023) js_gc_maybe();
    }
    return CF_NORM;
}

__attribute__((noinline)) static int exec_try(struct node *n, struct jenv *e)
{
    volatile int r = CF_NORM;
    volatile int thrown = 0;
    struct jcatch c; c.up = js_trap; c.val = js_undef; c.depth = depth;
    js_trap = &c;
    int saved_depth = depth;
    if (__builtin_setjmp(c.jb) == 0) {
        r = exec(n->a, e);
        js_trap = c.up;
    } else {
        js_trap = c.up; depth = saved_depth; js_short = 0;
        if (js_killed) js_throw(c.val);
        if (js_gen_is_return(c.val) && !n->d) js_throw(c.val);   /* gen.return(): catch пропустить */
        if (js_gen_is_return(c.val)) { thrown = 1; goto fin; }
#if defined(JS_HOST) && defined(JS_POSINFO)
        if (getenv("JST_CATCHLOG") && c.val.t == JO) { jv sv = c.val; struct jstr *ms = 0; if (sv.u.o->cls == C_ERR) { ms = js_tostr(js_get_c(sv, "message")); jv st = js_get_c(sv, "stack"); jv ln = js_get_c(sv, "%line"); extern const char *js_file_name(int); extern int js_line_of(int);
            printf("CAUGHT %s: %.300s @ %s:%d by try at %d bad %d\n", js_tostr(js_get_c(sv, "name"))->d, ms->d, ln.t == JN ? js_file_name((int)ln.u.n) : "?", ln.t == JN ? js_line_of((int)ln.u.n) : 0, js_line_of(n->line), js_line_of(js_dbg_badline)); (void)st; } }
        if (getenv("JST_CATCHLOG") && !(c.val.t == JO && c.val.u.o->cls == C_ERR)) { extern const char *js_file_name(int); extern int js_line_of(int); printf("CAUGHT-NONERR t=%d %.200s @ %s:%d\n", c.val.t, c.val.t == JO ? "(object)" : js_tostr(c.val)->d, js_file_name(n->line), js_line_of(n->line)); }
#endif
        if (n->c) {
            struct jcatch c2; c2.up = js_trap; c2.val = js_undef; c2.depth = depth;
            if (n->d) js_trap = &c2;
            if (!n->d || __builtin_setjmp(c2.jb) == 0) {
                struct jenv *ce = env_new(e, 2);
                if (n->b) bind(n->b, c.val, ce, 1);
                r = exec(n->c, ce);
                if (n->d) js_trap = c2.up;
            } else { js_trap = c2.up; depth = saved_depth; thrown = 1; c.val = c2.val; }
        } else thrown = 1;
    }
fin:
    if (n->d) {
        jv sv = cf_val; struct jstr *sl = cf_label;
        int fr = exec(n->d, e);
        if (fr != CF_NORM) return fr;
        cf_val = sv; cf_label = sl;
    }
    if (thrown) js_throw(c.val);
    return r;
}

static int exec(struct node *n, struct jenv *e)
{
    JS_SP_CHECK();
    js_cur_line = n->line;
    switch (n->type) {
    case N_EXPR: eval(n->a, e); return CF_NORM;
    case N_VAR:
        for (struct node *d = n->a; d; d = d->next) {
            if (!n->flags && !d->b) continue;            /* var x; — уже поднято */
            jv v = d->b ? eval(d->b, e) : js_undef;
            if (d->b && (d->b->type == N_FUNC || d->b->type == N_CLASS) && !d->b->s && d->a->type == N_ID) infer_name(v, d->a->s);   /* (4.4) имя для .name — не в узел: иначе внутри функции имя указывало бы на неё саму */
            bind(d->a, v, e, n->flags == F_CONST ? 2 : n->flags == F_LET ? 1 : 3);
        }
        return CF_NORM;
    case N_FUNC: if (e != script_env && (n->flags & F_DECL) && n->s) leak_block_fn(n->s, e); return CF_NORM;   /* объявление: уже поднято */
    case N_EMPTY: return CF_NORM;
    case N_BLOCK: {
        struct jenv *be = e;
        if (block_needs_env(n->a)) { be = env_new(e, 4); hoist(n->a, be); }
        for (struct node *s = n->a; s; s = s->next) { int r = exec(s, be); if (r != CF_NORM) return r; }
        return CF_NORM;
    }
    case N_IF:
        if (js_truthy(eval(n->a, e))) return exec(n->b, e);
        return n->c ? exec(n->c, e) : CF_NORM;
    case N_FOR: { struct jstr *l = cur_label; cur_label = 0; return exec_for(n, e, l); }
    case N_FORIN: case N_FOROF: { struct jstr *l = cur_label; cur_label = 0; return exec_forin(n, e, l, n->type == N_FOROF); }
    case N_WHILE: {
        struct jstr *l = cur_label; cur_label = 0;
        for (int g = 0; js_truthy(eval(n->a, e)); g++) { int stop, r = loop_body(n->b, e, l, &stop); if (stop) return r; if ((g & 1023) == 1023) js_gc_maybe(); }
        return CF_NORM;
    }
    case N_DO: {
        struct jstr *l = cur_label; cur_label = 0;
        do { int stop, r = loop_body(n->a, e, l, &stop); if (stop) return r; } while (js_truthy(eval(n->b, e)));
        return CF_NORM;
    }
    case N_RET: cf_val = n->a ? eval(n->a, e) : js_undef; return CF_RET;
    case N_BRK: cf_label = n->s; return CF_BREAK;
    case N_CONT: cf_label = n->s; return CF_CONT;
    case N_THROW:
#if defined(JS_HOST) && defined(JS_POSINFO)
        { jv tv = eval(n->a, e); if (tv.t == JU && getenv("JST_THROWU")) { extern const char *js_file_name(int); extern int js_line_of(int); printf("THROW-STMT at %s:%d kind=%d\n", js_file_name(n->line), js_line_of(n->line), n->a ? n->a->type : -1); } js_throw(tv); }
#endif
        js_throw(eval(n->a, e));
    case N_TRY: return exec_try(n, e);
    case N_SWITCH: {
        jv d = eval(n->a, e);
        struct node *start = 0;
        for (struct node *c = n->b; c && !start; c = c->next) if (c->a && js_strict_eq(d, eval(c->a, e))) start = c;
        if (!start) for (struct node *c = n->b; c; c = c->next) if (!c->a) start = c;
        struct jenv *se = env_new(e, 4);
        for (struct node *c = start; c; c = c->next) {
            hoist(c->b, se);
            for (struct node *s = c->b; s; s = s->next) {
                int r = exec(s, se);
                if (r == CF_BREAK && !cf_label) return CF_NORM;
                if (r != CF_NORM) return r;
            }
        }
        return CF_NORM;
    }
    case N_LABEL: {
        /* (4.1) метка — только циклу прямо под ней; у блока a:{ for(...) } цикл внутри чужой метки не получает */
        { int t = n->a ? n->a->type : 0; cur_label = (t == N_FOR || t == N_FORIN || t == N_FOROF || t == N_WHILE || t == N_DO || t == N_LABEL) ? n->s : 0; }
        int r = exec(n->a, e);
        cur_label = 0;
        if (r == CF_BREAK && cf_label == n->s) { cf_label = 0; return CF_NORM; }
        return r;
    }
    }
    eval(n, e);
    return CF_NORM;
}

/* ================= запуск ================= */
void js_eval_init(void)
{
    A_this = js_atom_c("this"); A_home = js_atom_c("%home"); A_ctor = js_atom_c("%ctor"); A_arguments = js_atom_c("arguments");
    A_prototype = js_atom_c("prototype"); A_constructor = js_atom_c("constructor"); A_name = js_atom_c("name");
    A_length = js_atom_c("length"); A_message = js_atom_c("message"); A_raw = js_atom_c("raw"); A_then = js_atom_c("then");
    A_default = js_atom_c("default"); A_static = js_atom_c("%static"); A_eval = js_atom_c("eval");
    script_env = env_new(0, 64);
    env_def(script_env, A_this, jobjv(js_global), 0);
    depth = 0; js_short = 0; cur_label = 0;
    js_page_gen++;
}
unsigned long js_depth_get(void) { return (unsigned long)depth; }
void js_depth_set(unsigned long d) { depth = (int)d; }
void js_eval_mark(void (*mark)(jv)) { mark(jobjv((struct jobj *)script_env)); mark(cf_val); }

jv js_run_prog(struct node *prog)
{
    hoist_vars(prog, script_env, 1);
    hoist(prog->a, script_env);
    jv last = js_undef;
    for (struct node *s = prog->a; s; s = s->next) {
        if (s->type == N_EXPR) { last = eval(s->a, script_env); continue; }
        int r = exec(s, script_env);
        if (r != CF_NORM) break;
    }
    return last;
}

/* обработчик из атрибута onclick="..." : функция с параметром event */
jv js_handler_fn(const char *code, int len)
{
    extern struct node *js_parse_fn(const char *params, int plen, const char *body, int blen);
    struct node *f = js_parse_fn("event", 5, code, len);
    if (!f) return js_undef;
    return make_fn(f, script_env, 0);
}
jv js_new_function(const char *params, int plen, const char *body, int blen)
{
    extern struct node *js_parse_fn(const char *params, int plen, const char *body, int blen);
    struct node *f = js_parse_fn(params, plen, body, blen);
    return f ? make_fn(f, script_env, 0) : js_undef;
}
