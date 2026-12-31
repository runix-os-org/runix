/* Runix JS: запуск программ, свой большой стек, ошибки в журнал */
#include "js.h"

#ifndef JS_HOST
#define JS_STACK_BASE 0x9500000u                         /* 4 МБ стека для JavaScript (до 0x9900000) */
#define JS_STACK_SIZE 0x400000u
/* перейти на стек top и вызвать fn(arg); потом вернуться на старый стек */
void js_switch(void (*fn)(void *), void *arg, unsigned long top);
#if defined(__x86_64__)
__asm__(".text\n.globl js_switch\njs_switch:\n"
        "  mov %rsp, -8(%rdx)\n  lea -16(%rdx), %rsp\n  mov %rdi, %rax\n  mov %rsi, %rdi\n"
        "  call *%rax\n  mov 8(%rsp), %rsp\n  ret\n");
#else
__asm__(".text\n.globl js_switch\njs_switch:\n"
        "  movl 4(%esp), %ecx\n  movl 8(%esp), %edx\n  movl 12(%esp), %eax\n"
        "  movl %esp, -4(%eax)\n  leal -16(%eax), %esp\n  movl %edx, (%esp)\n"
        "  call *%ecx\n  movl 12(%esp), %esp\n  ret\n");
#endif
#endif

static int on_stack;
static void (*guard_fn)(void *);
static void guard_job(void *arg)                         /* (4.4) последняя страховка: ошибка вне скрипта (нехватка памяти при показе) — */
{                                                        /* выключить скрипты страницы, а не остановить всю систему */
    struct jcatch c; c.up = 0; c.val = js_undef; c.depth = 0;
    struct jcatch *save = js_trap;
    js_trap = &c;
    if (__builtin_setjmp(c.jb) == 0) guard_fn(arg);
    else { js_ok = 0; ksprintf(js_err, "uncaught error outside of a script"); }
    js_trap = save;
}
void js_run_big(void (*fn)(void *), void *arg)
{
    if (on_stack) { fn(arg); return; }
    on_stack = 1;
    guard_fn = fn;
#ifdef JS_HOST
    volatile int here;
    js_stack_top = (unsigned long)&here + 256;
    js_sp_sync();
    guard_job(arg);
#else
    js_stack_top = JS_STACK_BASE + JS_STACK_SIZE - 16;
    js_sp_sync();
    js_switch(guard_job, arg, JS_STACK_BASE + JS_STACK_SIZE);
#endif
    on_stack = 0;
}
unsigned long js_sp_lo;
void js_sp_sync(void) { js_sp_lo = js_stack_top - js_stack_limit(); }
void js_sp_over(void) { js_throw_err("RangeError", "Maximum call stack size exceeded"); }
unsigned long js_stack_limit(void)
{
    if (js_gen_stack_limit()) return js_gen_stack_limit();   /* (4.0) внутри генератора — его маленький стек */
#ifdef JS_HOST
    return 6 * 1024 * 1024;
#else
    return JS_STACK_SIZE - 96 * 1024;
#endif
}

static void mk(jv v) { js_mark_value(v); }
void js_mark_roots(void)
{
    js_lib_mark();
    js_eval_mark(mk);
    js_dom_mark();
    js_win_mark();
}

/* ошибка: "TypeError: x is not a function" — в журнал */
void js_report(jv e)
{
    struct jcatch c; c.up = js_trap; c.val = js_undef;
    js_trap = &c;
    char line[240];
    if (__builtin_setjmp(c.jb) == 0) {
        struct jstr *s;
        extern jv js_oom;
        if (e.t == JO && js_oom.t == JO && e.u.o == js_oom.u.o) s = js_atom_c("RangeError: out of memory for JavaScript");
        else if (e.t == JO && e.u.o->cls == C_ERR) {
            struct jstr *n = js_tostr(js_get_c(e, "name")), *m = js_tostr(js_get_c(e, "message"));
            s = js_str_cat(n, js_str_cat(js_atom_c(": "), m));
        } else s = js_tostr(e);
        jv ln = e.t == JO ? js_get_c(e, "%line") : js_undef;
        extern const char *js_file_name(int line); extern int js_line_of(int line);
        if (ln.t == JN) { int l = (int)ln.u.n; { const char *fn = js_file_name(l); int fl = strlen(fn); ksprintf(line, "js uncaught %.150s (at %s%.50s:%d)", s->d, fl > 50 ? "..." : "", fl > 50 ? fn + fl - 50 : fn, js_line_of(l)); } }
        else ksprintf(line, "js uncaught %s", s->d);
#ifdef JS_HOST
        if (e.t == JO && getenv("JST_CATCHLOG")) { jv ar = js_get_c(e, "args"); if (ar.t == JO) { jv js = js_get_c(js_get_c(jobjv(js_global), "JSON"), "stringify"); jv av[1] = { ar }; jv r = js_call(js, js_undef, av, 1); if (r.t == JS) printf("UNCAUGHT-ARGS %.1500s\n", r.u.s->d); } }
#endif
    } else ksprintf(line, "js uncaught error");
    js_trap = c.up;
    ksprintf(js_err, "%s", line + 12);
    js_trace(line);
}

struct evjob { const char *src; int len; const char *name; jv result; int ok; };
static void eval_job(void *p)
{
    struct evjob *j = p;
    struct jcatch c; c.up = js_trap; c.val = js_undef;
    js_trap = &c;
    if (__builtin_setjmp(c.jb) == 0) {
        struct node *prog = js_parse(j->src, j->len, j->name);
        j->result = js_run_prog(prog);
        js_trap = c.up;
        j->ok = 1;
    } else {
        js_trap = c.up;
        js_report(c.val);
        j->ok = 0;
    }
    js_microtasks();
}
jv js_eval_src(const char *src, int len, const char *name)
{
    struct evjob j = { src, len, name, js_undef, 0 };
    js_run_big(eval_job, &j);
    return j.ok ? j.result : js_undef;
}

/* вызов функции снаружи (клик, таймер): ошибки — в журнал */
struct calljob { jv fn, self; jv *args; int n; jv result; };
static void call_job(void *p)
{
    struct calljob *j = p;
    struct jcatch c; c.up = js_trap; c.val = js_undef;
    js_trap = &c;
    if (__builtin_setjmp(c.jb) == 0) { j->result = js_call(j->fn, j->self, j->args, j->n); js_trap = c.up; }
    else { js_trap = c.up; js_report(c.val); }
    js_microtasks();
}
jv js_call_safe(jv fn, jv self, jv *args, int n)
{
    struct calljob j = { fn, self, args, n, js_undef };
    js_run_big(call_job, &j);
    return j.result;
}

static void tick_job(void *p) { (void)p; js_timers_run(0); js_microtasks(); js_gc_maybe(); }
void js_tick(void) { if (js_ok && js_timers_pending()) js_run_big(tick_job, 0); }

/* новая страница: всё с нуля */
static void init_job(void *p)
{
    int *ok = p;
    struct jcatch c; c.up = 0; c.val = js_undef;
    js_trap = &c;
    if (__builtin_setjmp(c.jb) == 0) {
        js_mem_reset();
        { extern void js_files_reset(void); js_files_reset(); }
        js_lib_init();
        js_gen_init();
        js_ta_init();                                /* (4.0) Uint8Array и др. */                               /* (4.0) генераторы */
        js_eval_init();
        js_dom_init();
        *ok = 1;
    }
    js_trap = 0;
}
void js_page_start(void)
{
    int ok = 0;
    js_ok = 0;
    js_trap = 0;
    js_err[0] = 0;
    js_run_big(init_job, &ok);
    js_ok = ok;
}
