/* Runix JS (4.0): генераторы — function*, yield, yield*.
   Каждый генератор работает на своём стеке (кусок кучи JS, 256 КБ):
   yield запоминает регистры и переходит на стек того, кто позвал next(),
   а следующий next() — обратно. Сборщик мусора просматривает стеки
   приостановленных генераторов как обычный стек C. */
#include "js.h"

#define CO_STACK 0x40000u                               /* стек генератора: 256 КБ */
#define CO_MARGIN 0xC000u                               /* запас снизу: прерывания и встроенные функции */

struct co {
    struct gch h;                                        /* G_CO */
    void *sp;                                            /* где стек остановился */
    struct co *back;                                     /* кто нас запустил (0 — основной стек) */
    int state;                                           /* 0 новый, 1 ждёт на yield, 2 работает, 3 закончил */
    int mode;                                            /* внутрь: 0 next, 1 throw, 2 return; наружу: 0 yield, 1 конец, 2 ошибка */
    jv fn, self, args, xfer;
    unsigned long top;                                   /* верх стека */
    unsigned long size;                                  /* размер стека */
    int async;                                           /* (4.4) async-функция: await ждёт по-настоящему */
    jv aprom;                                            /* её промис-результат */
    struct jobj *gobj;                                   /* её объект (C_GEN): им её продолжают */
};

/* переключить стек: сохранить регистры и sp в *save, перейти на to */
void js_co_swap(void **save, void *to);
#if defined(__x86_64__)
#ifdef __APPLE__
#define CO_SYM "_js_co_swap"
#else
#define CO_SYM "js_co_swap"
#endif
__asm__(".text\n.globl " CO_SYM "\n" CO_SYM ":\n"
        "  push %rbp\n  push %rbx\n  push %r12\n  push %r13\n  push %r14\n  push %r15\n"
        "  mov %rsp, (%rdi)\n  mov %rsi, %rsp\n"
        "  pop %r15\n  pop %r14\n  pop %r13\n  pop %r12\n  pop %rbx\n  pop %rbp\n  ret\n");
#define CO_REGS 6
#else
__asm__(".text\n.globl js_co_swap\njs_co_swap:\n"
        "  movl 4(%esp), %eax\n  movl 8(%esp), %edx\n"
        "  push %ebp\n  push %ebx\n  push %esi\n  push %edi\n"
        "  movl %esp, (%eax)\n  movl %edx, %esp\n"
        "  pop %edi\n  pop %esi\n  pop %ebx\n  pop %ebp\n  ret\n");
#define CO_REGS 4
#endif

static struct co *cur;                                   /* какой генератор сейчас работает (0 — никакой) */
static void *main_sp;                                    /* основной стек, пока работает генератор */
static unsigned long main_top;
struct jobj *P_Generator;
static struct jobj *ret_tok;                             /* "исключение" для gen.return(): пропускает catch, выполняет finally */
int js_gen_starting;                                     /* jseval.c: call_fn выполняет тело, а не создаёт генератор */

int js_gen_is_return(jv v) { return v.t == JO && ret_tok && v.u.o == ret_tok; }
unsigned long js_gen_stack_limit(void) { return cur ? cur->size - CO_MARGIN - 64 : 0; }

static void **back_spp(struct co *c) { return c->back ? &c->back->sp : &main_sp; }

static void co_entry(void)
{
    struct co *c = cur;
    struct jcatch t; t.up = 0; t.val = js_undef; t.depth = 0;
    js_trap = &t;
    if (__builtin_setjmp(t.jb) == 0) {
        struct jobj *ar = c->args.u.o;
        if (c->async) js_async_body = 1; else js_gen_starting = 1;
        jv v = js_call(c->fn, c->self, ar->a, ar->alen);
        if (c->async) { js_trap = 0; js_promise_settle(c->aprom.u.o, 1, v); v = js_undef; }
        c->xfer = v; c->mode = 1;
    } else {
        if (js_gen_is_return(t.val)) { c->mode = 1; }      /* xfer уже содержит значение return() */
        else if (c->async && !js_killed) { js_trap = 0; js_promise_settle(c->aprom.u.o, 0, t.val); c->xfer = js_undef; c->mode = 1; }
        else { c->xfer = t.val; c->mode = 2; }
    }
    js_trap = 0;
    c->state = 3;
    js_co_swap(&c->sp, *back_spp(c));
    for (;;) ;                                            /* сюда не возвращаемся */
}

static jv result(jv v, int done)
{
    struct jobj *r = js_obj_new(P_Object, C_OBJ);
    js_def_c(r, "value", v, 0);
    js_def_c(r, "done", done ? js_true : js_false, 0);
    return jobjv(r);
}

/* запустить генератор дальше; mode: 0 next, 1 throw, 2 return. Вернёт {value, done} */
static jv resume(struct jobj *g, int mode, jv val)
{
    struct co *c = (struct co *)g->x.el;
    if (!c || c->state == 3) {
        if (mode == 1) js_throw(val);
        return result(mode == 2 ? val : js_undef, 1);
    }
    if (c->state == 2) js_throw_err("TypeError", "Generator is already running");
    if (c->state == 0 && mode) {                          /* ещё не начинался: throw/return сразу заканчивают */
        c->state = 3; g->x.el = 0;
        if (mode == 1) js_throw(val);
        return result(val, 1);
    }
    if (c->state == 0) {                                  /* первый запуск: стек, будто js_co_swap вернётся в co_entry */
        unsigned long *s = (unsigned long *)(c->top & ~15ul);
        *--s = 0;                                         /* "адрес возврата" co_entry (она не возвращается) */
        *--s = (unsigned long)co_entry;                   /* ret из js_co_swap: на 16 байт ровно, как при call */
        for (int i = 0; i < CO_REGS; i++) *--s = 0;
        c->sp = s;
    }
    struct jcatch *my_trap = js_trap;
    unsigned long my_top = js_stack_top, my_depth = js_depth_get();
    if (!cur) main_top = js_stack_top;
    c->back = cur; c->mode = mode; c->xfer = val; c->state = 2;
    cur = c;
    js_stack_top = c->top; js_sp_sync();
    js_co_swap(back_spp(c), c->sp);
    /* генератор остановился на yield, закончил или бросил ошибку */
    cur = c->back;
    js_trap = my_trap; js_stack_top = my_top; js_sp_sync(); js_depth_set(my_depth);
    jv x = c->xfer;
    c->xfer = js_undef;
    if (c->state == 3) { g->x.el = 0; c->fn = c->self = c->args = js_undef; }   /* стек больше не нужен: соберётся */
    else c->state = 1;
    if (c->mode == 2) js_throw(x);
    return result(x, c->mode == 1);
}

/* yield v: внутри генератора — отдать v тому, кто позвал next() */
static jv yield_raw(jv v)
{
    struct co *c = cur;
    if (!c) js_throw_err("SyntaxError", "yield outside of a generator");
    struct jcatch *my_trap = js_trap;
    unsigned long my_depth = js_depth_get();
    c->xfer = v; c->mode = 0;
    js_co_swap(&c->sp, *back_spp(c));
    /* снова next()/throw()/return() */
    js_trap = my_trap; js_depth_set(my_depth);
    jv x = c->xfer;
    c->xfer = js_undef;
    if (c->mode == 1) js_throw(x);
    if (c->mode == 2) { c->xfer = x; js_throw(jobjv(ret_tok)); }   /* выйти, выполнив finally */
    return x;
}
jv js_yield(jv v) { return yield_raw(v); }

/* yield* iterable: отдавать всё из другого итератора; значение — его return */
jv js_yield_star(jv src)
{
    jv it = src;
    if (src.t == JO && src.u.o->cls != C_GEN) {
        jv f = js_get_c(src, "%iter");
        if (js_callable(f)) it = js_call(f, src, 0, 0);
    }
    if (it.t == JS || (it.t == JO && it.u.o->cls == C_ARR)) {   /* строка, массив: по элементам */
        int n; jv l = js_iter_list(it, &n);
        for (int i = 0; i < l.u.o->alen; i++) yield_raw(l.u.o->a[i]);
        return js_undef;
    }
    jv nx = js_get_c(it, "next");
    if (!js_callable(nx)) js_throw_err("TypeError", "yield*: the value is not iterable");
    jv send = js_undef;
    for (;;) {
        jv r = js_call(nx, it, &send, 1);
        if (r.t != JO) js_throw_err("TypeError", "iterator result is not an object");
        if (js_truthy(js_get_c(r, "done"))) return js_get_c(r, "value");
        send = yield_raw(js_get_c(r, "value"));
    }
}

/* function* f() вызвали: создать объект-генератор (тело ещё не выполняется) */
jv js_gen_new(struct jobj *f, jv self, jv *args, int argc)
{
    struct jobj *ar = js_arr_new(argc);
    for (int i = 0; i < argc; i++) ar->a[ar->alen++] = args[i];
    volatile jv arv = jobjv(ar);                         /* на стеке C: сборщик его видит */
    struct co *c = js_alloc(sizeof(struct co) + CO_STACK, G_CO);
    c->fn = jobjv(f); c->self = self; c->args = (jv)arv; c->xfer = js_undef;
    c->state = 0; c->back = 0; c->sp = 0; c->async = 0; c->aprom = js_undef;
    c->size = CO_STACK;
    c->top = (unsigned long)c + sizeof(struct co) + CO_STACK - 16;
    jv pr = js_get_c(jobjv(f), "prototype");             /* у генератора свой prototype (как в браузере) */
    struct jobj *proto = P_Generator;
    if (pr.t == JO) { proto = pr.u.o; if (proto->proto == P_Object) proto->proto = P_Generator; }
    struct jobj *g = js_obj_new(proto, C_GEN);
    g->x.el = c;
    return jobjv(g);
}

/* сборщик мусора: стек приостановленного генератора и его значения */
void js_gen_scan(void *p, void (*mv)(jv), void (*mw)(unsigned long))
{
    struct co *c = p;
    mv(c->fn); mv(c->self); mv(c->args); mv(c->xfer); mv(c->aprom);
    if (c->async && c->gobj) mv(jobjv(c->gobj));
    if (c->state == 1 || c->state == 2)
        for (unsigned long *w = (unsigned long *)c->sp; w && (unsigned long)w < c->top; w++) mw(*w);
}
/* сборщик мусора: стеки всех, кто сейчас ждёт внутри next() (цепочка) */
void js_gen_scan_chain(void (*mw)(unsigned long))
{
    if (!cur) return;
    for (struct co *c = cur->back; c; c = c->back)
        for (unsigned long *w = (unsigned long *)c->sp; (unsigned long)w < c->top; w++) mw(*w);
    for (unsigned long *w = (unsigned long *)main_sp; w && (unsigned long)w < main_top; w++) mw(*w);
}
/* ---------- (4.4) async-функции на своём стеке ----------
   Раньше await "ждал", прокручивая таймеры на месте (до 200 раз), а потом шёл дальше,
   даже если промис не выполнился. Теперь async-функция работает на своём стеке (как
   генератор): await незаконченного промиса отдаёт управление тому, кто её позвал, а
   продолжает её then() этого промиса. Готовые стеки — в запас (их много: каждый вызов). */
#define AS_STACK 0x40000u                               /* 256 КБ: около 250 вложенных вызовов */
#define AS_POOL 24
int js_async_body;                                       /* jseval.c: выполнить тело async-функции как есть */
static int as_live;
static struct jobj *as_pool[AS_POOL];
static int as_npool;
#ifdef JS_HOST
static int as_max(void) { return getenv("JST_OLDASYNC") ? 0 : 40; }
#else
static int as_max(void) { unsigned long m = JS_HEAP_SIZE / 4 / AS_STACK; return m > 400 ? 400 : (int)m; }   /* не больше четверти кучи */
#endif
static void as_after(struct jobj *g, struct co *c)    /* закончилась — стек в запас */
{
    if (c->state != 3) return;
    as_live--;
    c->fn = c->self = c->args = c->xfer = c->aprom = js_undef;
    if (as_npool < AS_POOL) { c->state = 0; g->x.el = c; as_pool[as_npool++] = g; }
}
static void as_go(struct jobj *g, int mode, jv val)
{
    struct co *c = (struct co *)g->x.el;
    if (!c || c->state != 1) return;
    resume(g, mode, val);
    as_after(g, c);
}
static jv as_ok(jv self, jv *a, int n, jv data);
static jv as_err(jv self, jv *a, int n, jv data);
/* then() ожидаемого промиса: продолжить функцию (если она сейчас работает — чуть позже) */
static jv as_step(jv data, int mode, jv val)
{
    struct jobj *g = data.u.o;
    struct co *c = (struct co *)g->x.el;
    if (c && c->state == 2) {                          /* сама себя не продолжишь: в очередь снова */
        struct jobj *p; jv pv = js_promise_new(&p);
        js_promise_settle(p, mode == 0, val);
        jv fns[2] = { jobjv(js_fn_native("", as_ok, 1, data)), jobjv(js_fn_native("", as_err, 1, data)) };
        js_call(js_get_c(pv, "then"), pv, fns, 2);
        return js_undef;
    }
    as_go(g, mode, val);
    return js_undef;
}
static jv as_ok(jv self, jv *a, int n, jv data) { (void)self; return as_step(data, 0, n ? a[0] : js_undef); }
static jv as_err(jv self, jv *a, int n, jv data) { (void)self; return as_step(data, 1, n ? a[0] : js_undef); }
int js_async_start(struct jobj *f, jv self, jv *args, int argc, jv *out)
{
    if (as_live >= as_max()) return 0;                 /* стеков слишком много: по-старому */
    struct jobj *g; struct co *c;
    if (as_npool) { g = as_pool[--as_npool]; c = (struct co *)g->x.el; }
    else {
        c = js_alloc(sizeof(struct co) + AS_STACK, G_CO);
        c->fn = c->self = c->args = c->xfer = c->aprom = js_undef; c->state = 3;
        volatile struct co *keepc = c; (void)keepc;
        g = js_obj_new(P_Generator, C_GEN); g->x.el = c;
    }
    c->gobj = g;
    volatile jv keep = jobjv(g); (void)keep;
    struct jobj *ar = js_arr_new(argc);
    for (int i = 0; i < argc; i++) ar->a[ar->alen++] = args[i];
    struct jobj *p;
    c->fn = jobjv(f); c->self = self; c->args = jobjv(ar); c->xfer = js_undef;
    c->aprom = js_promise_new(&p);
    c->state = 0; c->back = 0; c->sp = 0; c->async = 1; c->size = AS_STACK;
    c->top = (unsigned long)c + sizeof(struct co) + AS_STACK - 16;
    as_live++;
    *out = c->aprom;
    resume(g, 0, js_undef);
    as_after(g, c);
    return 1;
}
/* await внутри async-функции на своём стеке: 1 — дождались (*out — значение; отказ — исключение) */
int js_async_wait(jv v, jv *out)
{
    struct co *c = cur;
    if (!c || !c->async || c->state != 2) return 0;
    jv fns[2];
    fns[0] = jobjv(js_fn_native("", as_ok, 1, jobjv(c->gobj)));
    fns[1] = jobjv(js_fn_native("", as_err, 1, jobjv(c->gobj)));
    js_call(js_get_c(v, "then"), v, fns, 2);
    *out = yield_raw(js_undef);
    return 1;
}
void js_gen_reset(void) { cur = 0; main_sp = 0; js_gen_starting = 0; js_async_body = 0; as_live = 0; as_npool = 0; }
void js_gen_mark(void (*mv)(jv)) { if (ret_tok) mv(jobjv(ret_tok)); if (P_Generator) mv(jobjv(P_Generator)); for (int i = 0; i < as_npool; i++) mv(jobjv(as_pool[i])); }

#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data
static struct jobj *as_gen(jv self)
{
    if (self.t != JO || self.u.o->cls != C_GEN) js_throw_err("TypeError", "not a generator");
    return self.u.o;
}
NATIVE(gen_next)   { UNUSED; return resume(as_gen(self), 0, ARG(0)); }
NATIVE(gen_throw)  { UNUSED; return resume(as_gen(self), 1, ARG(0)); }
NATIVE(gen_return) { UNUSED; return resume(as_gen(self), 2, ARG(0)); }
NATIVE(gen_self)   { UNUSED; return self; }

void js_gen_init(void)
{
    js_gen_reset();
    P_Generator = js_obj_new(P_Object, C_OBJ);
    js_method(P_Generator, "next", gen_next, 1);
    js_method(P_Generator, "throw", gen_throw, 1);
    js_method(P_Generator, "return", gen_return, 1);
    js_def_c(P_Generator, "%iter", jobjv(js_fn_native("[Symbol.iterator]", gen_self, 0, js_undef)), P_HIDE);
    js_def_c(P_Generator, "%tag", jstrv(js_atom_c("Generator")), P_HIDE);
    ret_tok = js_obj_new(P_Object, C_OBJ);
}
