/* ============================================================
   Runix JS (3.6) — свой интерпретатор JavaScript для браузера.
   Живёт во втором модуле /sys/ext2.bin (с 128 МБ памяти).
   "Средний" JavaScript: функции и замыкания, объекты, массивы,
   классы, стрелки, шаблонные строки, деструктуризация, spread,
   регулярные выражения, JSON, Map/Set, Promise, async/await
   (упрощённо), таймеры, fetch, localStorage и дерево страницы (DOM).
   Тяжёлый JavaScript (большие фреймворки, YouTube) — потом.

   Память: дерево программы (AST) — в своей области, сбрасывается
   при новой странице; объекты — в куче со сборкой мусора
   (пометить и вымести; стек C просматривается осторожно).
   ============================================================ */
#ifndef RJS_H
#define RJS_H
#ifdef JS_HOST
#include "jshost.h"                      /* проверка на Mac */
#else
#include "../runix.h"
/* (4.0) дерево программы: 4 МБ с 0x8400000, а если памяти >= 288 МБ — большое, сразу за кучей (js_mem_plan) */
extern unsigned long js_heap_base, js_heap_size, js_ast_base, js_ast_size;
#define JS_AST_BASE   js_ast_base
#define JS_AST_SIZE   js_ast_size
/* куча объектов: 12 МБ с 0x8800000, а если памяти >= 288 МБ — до 256 МБ с 0xA000000 (js_mem_plan) */
#define JS_HEAP_BASE  js_heap_base
#define JS_HEAP_SIZE  js_heap_size
extern unsigned long js_bits_base;
#define JS_BITS_BASE  js_bits_base       /* где начинаются объекты (1 бит на 8 байт): 0x9900000 или (4.3) сразу за большой кучей */
void js_mem_plan(u32 mem_mb);
#endif
#ifndef JS_PAGE_MAX
#define JS_PAGE_MAX FILE_MAX            /* страница (HTML) после скриптов — не больше */
#endif
#ifndef JS_AST_SIZE
#define JS_AST_SIZE   0x400000u
#endif
#define JS_MEM_NEED_MB 160              /* столько памяти нужно компьютеру */

typedef double f64;

/* ---------- значения ---------- */
enum { JU, JNULL, JB, JN, JS, JO };     /* undefined, null, boolean, number, string, object */
typedef struct jv { int t; union { f64 n; struct jstr *s; struct jobj *o; int b; } u; } jv;
extern struct jobj *js_dda;

/* заголовок всего, что лежит в куче */
struct gch { u32 size; u8 kind, mark, perm, pad; };
enum { G_FREE, G_STR, G_OBJ, G_RAW, G_ENV, G_CO, G_BYTES };

struct jstr { struct gch h; int len; u32 hash; u8 atom, ascii; char d[]; };

/* свойство: ключ — "атом" (одинаковые строки — один указатель) */
#define P_CONST 1
#define P_HIDE  2                       /* не перечислять (for-in, Object.keys) */
#define P_GET   4                       /* get/set: v — функция-геттер, set — в extra */
struct jprop { struct jstr *k; jv v; u8 fl; };      /* (4.1) 40 -> 32 байта: у аксессора (P_GET) v — пара C_ACC {get, set} */

enum { C_OBJ, C_ARR, C_FUNC, C_NATIVE, C_BOUND, C_ERR, C_DATE, C_RE, C_MAP, C_SET, C_PROM, C_EL, C_ARGS, C_BOX, C_GEN, C_ABUF, C_TA, C_DV, C_ACC };
struct node;
struct jenv;
typedef jv (*jnative)(jv self, jv *a, int n, jv data);
struct jobj {
    struct gch h;
    u8 cls, ext;                        /* ext: 0 можно добавлять свойства */
    struct jobj *proto;
    struct jprop *p; int np, cp;        /* свойства */
    int *idx; int icap;                 /* хэш-указатель свойств (когда их много) */
    jv *a; int alen, acap;              /* массив */
    union {
        struct { struct node *fn; struct jenv *env; jv self; struct jobj *home; struct node *cls; } f;   /* функция */
        struct { jnative fn; jv data; const char *name; } nat;
        struct { struct jobj *target; jv self; jv *args; int n; } bnd;
        f64 date;
        struct { struct jstr *src; u8 g, i, m; int last; } re;
        struct { int state; jv val; jv *cb; int ncb, ccb; } prom;   /* state: 0 ждёт, 1 выполнен, 2 отклонён */
        void *el;                       /* узел DOM */
        struct { void *raw; struct jobj *buf; u32 off, len; u8 kind; } ta;   /* (4.0) ArrayBuffer, Uint8Array..., DataView */
        jv box;
        struct { jv get; struct jobj *set; } acc;
        struct { int *h; int cap, n; } coll;   /* (4.3) Map/Set: хэш ключей -> номер записи + 1 */   /* (4.1) геттер и сеттер свойства */
    } x;
};

/* окружение (область видимости) */
struct jenv { struct gch h; struct jenv *up; struct jstr **name; jv *val; u8 *fl; int n, cap; int *hx, hcap, hn, isfn; };   /* (4.3) hx — хэш имён, когда их много */

/* ---------- дерево программы ---------- */
enum {
    N_NUM, N_STR, N_TPL, N_ID, N_THIS, N_TRUE, N_FALSE, N_NULL, N_UNDEF, N_RE, N_ARR, N_OBJ, N_FUNC, N_CLASS,
    N_MEMBER, N_INDEX, N_CALL, N_NEW, N_UNARY, N_UPDATE, N_BIN, N_LOGIC, N_ASSIGN, N_COND, N_SEQ, N_SPREAD,
    N_TYPEOF, N_DELETE, N_VOID, N_AWAIT, N_SUPER, N_TTAG, N_HOLE, N_YIELD,
    N_VAR, N_BLOCK, N_EXPR, N_IF, N_FOR, N_FORIN, N_FOROF, N_WHILE, N_DO, N_RET, N_BRK, N_CONT, N_THROW,
    N_TRY, N_SWITCH, N_CASE, N_EMPTY, N_LABEL, N_PROP, N_PATTERN_OBJ, N_PATTERN_ARR, N_DEFAULT, N_REST, N_PROG, N_OPTCHAIN, N_FIELD
};
struct node {
    u16 type, op;
    u16 flags;                          /* разные: const/let, стрелка, async, вычисляемый ключ, optional ?. */
    int line;
    struct node *a, *b, *c;             /* дети */
    struct node *next;                  /* следующий в списке */
    struct jstr *s;                     /* имя / строка */
    union { struct node *d; f64 n; };   /* (4.0) d — у for и try, n — у числа: не бывают вместе (узел меньше) */
};
/* флаги */
#define F_LET    1
#define F_CONST  2
#define F_ARROW  4
#define F_ASYNC  8
#define F_COMP   16                     /* вычисляемый ключ [x] */
#define F_OPT    32                     /* ?. */
#define F_GET    64
#define F_SET    128
#define F_STATIC 256
#define F_METHOD 512
#define F_PREFIX 1024
#define F_SHORT  2048                   /* {a} — короткая запись */
#define F_EXPRBODY 4096                 /* стрелка без {} */
#define F_GEN    8192
#define F_DECL   16384                  /* объявление функции (поднимается) */
#define F_ARGS   32768                  /* в теле есть arguments */

/* ---------- состояние ---------- */
extern jv js_undef, js_null, js_true, js_false, js_hole;
/* (4.0) "дыра" в массиве (Array(3), [,,], длина больше): это undefined, но forEach/map/... её пропускают */
#define JS_HOLE_MAGIC 0x484F4C45
#define js_is_hole(v) ((v).t == JU && (v).u.b == JS_HOLE_MAGIC)
extern struct jobj *js_global, *P_Object, *P_Function, *P_Array, *P_String, *P_Number, *P_Boolean,
    *P_Error, *P_RegExp, *P_Date, *P_Map, *P_Set, *P_Promise, *P_Element;
extern int js_ok;                       /* память есть и интерпретатор готов */
extern char js_err[200];                /* последняя ошибка (для журнала) */

/* исключения: ловим через свой setjmp */
typedef void *jbuf[5];                  /* __builtin_setjmp / __builtin_longjmp */
struct jcatch { jbuf jb; struct jcatch *up; jv val; unsigned long depth; };
extern struct jcatch *js_trap;
void js_throw(jv v) __attribute__((noreturn));
void js_throw_err(const char *type, const char *msg) __attribute__((noreturn));

/* память */
void  js_mem_reset(void);
void *js_ast_alloc(int n);
void *js_alloc(int n, int kind);
void  js_gc(void);
void  js_gc_maybe(void);
void  js_root_add(jv *v);
void js_mark_value(jv v);
void js_mark_ptr(void *p);
jv   js_keys(jv v, int own);
jv   js_handler_fn(const char *code, int len);
jv   js_new_function(const char *params, int plen, const char *body, int blen);
void js_eval_init(void);
void js_eval_mark(void (*mark)(jv));
void js_lib_mark(void);
extern int js_new_call;
void js_timers_run(int force);
int  js_timers_pending(void);
void js_timers_clear(void);
void js_report(jv err);
unsigned long js_stack_limit(void);
void js_run_big(void (*fn)(void *), void *arg);
jv   js_call_safe(jv fn, jv self, jv *args, int n);
void js_tick(void);
void js_page_start(void);
extern u32 js_deadline;
extern int js_killed;
void js_time_check(void);
int  js_dispatch(jv target, jv ev);
void js_win_mark(void);
int  ext2_op(int op, int n, char *buf, const char *s);
extern u32 js_heap_used;

/* значения */
static inline jv jnum(f64 n) { jv v; v.t = JN; v.u.n = n; return v; }
static inline jv jbool(int b) { jv v; v.t = JB; v.u.b = !!b; return v; }
static inline jv jstrv(struct jstr *s) { jv v; v.t = JS; v.u.s = s; return v; }
static inline jv jobjv(struct jobj *o) { jv v; v.t = JO; v.u.o = o; return v; }
static inline int jis_obj(jv v, int cls) { return v.t == JO && v.u.o->cls == cls; }
struct jstr *js_str_new(const char *s, int len);
struct jstr *js_str_c(const char *s);
struct jstr *js_str_perm(const char *s, int len);      /* в области AST (не собирается) */
struct jstr *js_atom(struct jstr *s);
struct jstr *js_atom_c(const char *s);
struct jstr *js_str_cat(struct jstr *a, struct jstr *b);
int  js_str_eq(struct jstr *a, struct jstr *b);
int  js_str_cmp(struct jstr *a, struct jstr *b);
int  js_ulen(struct jstr *s);                           /* длина в буквах */
int  js_uoff(struct jstr *s, int i);                    /* буква i -> байт */
int  js_uchar(struct jstr *s, int i);                   /* код буквы i (или -1) */
struct jstr *js_usub(struct jstr *s, int from, int to); /* по буквам */

struct jobj *js_obj_new(struct jobj *proto, int cls);
jv js_acc_get(struct jprop *p);                          /* (4.1) геттер свойства-аксессора */
struct jobj *js_acc_setter(struct jprop *p);
void js_acc_put(struct jprop *p, int setter, jv f);      /* поменять геттер (0) или сеттер (1) */
struct jobj *js_arr_new(int n);
void js_arr_push(struct jobj *a, jv v);
void js_arr_set_len(struct jobj *a, int n);
jv   js_get(jv o, struct jstr *k);
jv   js_get_c(jv o, const char *k);
jv   js_get_idx(jv o, jv key);
void js_set(jv o, struct jstr *k, jv v);
void js_set_c(jv o, const char *k, jv v);
void js_set_idx(jv o, jv key, jv v);
void js_def(struct jobj *o, struct jstr *k, jv v, int fl);
void js_def_c(struct jobj *o, const char *k, jv v, int fl);
struct jprop *js_own(struct jobj *o, struct jstr *k);
int  js_has(jv o, struct jstr *k);
int  js_del(struct jobj *o, struct jstr *k);
struct jobj *js_fn_native(const char *name, jnative f, int nargs, jv data);
void js_method(struct jobj *o, const char *name, jnative f, int nargs);
struct jobj *js_err_new(const char *type, const char *msg);

/* превращения */
int  js_truthy(jv v);
f64  js_tonum(jv v);
int  js_toint(jv v);
u32  js_touint(jv v);
struct jstr *js_tostr(jv v);
jv   js_toprim(jv v, int hint);
struct jobj *js_toobj(jv v);
struct jstr *js_key(jv v);                              /* ключ свойства (атом) */
int  js_index_of(struct jstr *k);                      /* "12" -> 12, иначе -1 */
struct jstr *js_num_str(f64 n);
f64  js_str_num(struct jstr *s);
int  js_strict_eq(jv a, jv b);
int  js_loose_eq(jv a, jv b);
const char *js_typeof(jv v);
int  js_callable(jv v);

/* выполнение */
jv   js_call(jv f, jv self, jv *args, int n);
jv   js_construct(jv f, jv *args, int n);
struct node *js_parse(const char *src, int len, const char *name);
jv   js_run_prog(struct node *prog);
jv   js_eval_src(const char *src, int len, const char *name);   /* выполнить, ошибки — в журнал */
int  js_instanceof(jv v, jv ctor);
void js_microtasks(void);
jv   js_promise_new(struct jobj **out);
void js_promise_settle(struct jobj *p, int ok, jv v);
jv   js_await(jv v);
jv   js_iter_list(jv v, int *n);                       /* for-of: массив значений */
void js_stack_mark(void);                              /* где начинается стек JS (для сборки мусора) */
extern unsigned long js_stack_top;
extern unsigned long js_sp_lo;                          /* (4.6) ниже этого адреса стек трогать нельзя */
void js_sp_sync(void);                                 /* пересчитать js_sp_lo (сменился стек) */
void js_sp_over(void) __attribute__((noreturn));
/* проверка стека для рекурсий: два действия, можно ставить даже в eval() */
#define JS_SP_CHECK() do { if ((unsigned long)__builtin_frame_address(0) < js_sp_lo) js_sp_over(); } while (0)
void js_set_proto(struct jobj *o, struct jobj *p);

/* библиотека */
void js_lib_init(void);
/* (4.0) генераторы: jsgen.c */
extern struct jobj *P_Generator;
extern int js_gen_starting;
jv   js_gen_new(struct jobj *f, jv self, jv *args, int argc);
extern int js_async_body;
int  js_async_start(struct jobj *f, jv self, jv *args, int argc, jv *out);
int  js_async_wait(jv v, jv *out);
jv   js_yield(jv v);
jv   js_yield_star(jv src);
int  js_gen_is_return(jv v);
unsigned long js_gen_stack_limit(void);
void js_gen_scan(void *co, void (*mv)(jv), void (*mw)(unsigned long));
void js_gen_scan_chain(void (*mw)(unsigned long));
void js_gen_mark(void (*mv)(jv));
void js_gen_init(void);
/* (4.0) типизированные массивы: jsta.c */
jv   js_ta_get(struct jobj *t, u32 i);
void js_ta_set(struct jobj *t, u32 i, jv v);
int  js_ta_len(struct jobj *t);
struct jobj *js_u8_new(const u8 *d, u32 len);
void js_ta_scan(struct jobj *o, void (*mw)(unsigned long));
void js_ta_mark(void (*mv)(jv));
void js_ta_init(void);
jv   js_list_iter(jv arr);                             /* (4.0) итератор по массиву (next()) */
int  js_list_iter_arr(jv v, jv *arr);
void js_wrap_iter(struct jobj *proto, const char *name);
unsigned long js_depth_get(void);
void js_depth_set(unsigned long d);
void js_json_init(void);
void js_re_init(void);
jv   js_re_exec(struct jobj *re, struct jstr *s, int from, int *mstart, int *mend);
jv   js_json_stringify(jv v, jv indent);
jv   js_json_parse(struct jstr *s);
struct jobj *js_re_new(struct jstr *src, struct jstr *flags);
int  js_re_match(struct jobj *re, const char *s, int len, int from, int *cap, int ncap);

/* DOM и браузер */
void js_dom_init(void);
void js_dom_mark(void);
int  js_dom_dirty(void);
void js_trace(const char *s);
extern int js_log_on;

/* мелочи */
int  js_snprintf_num(char *out, f64 n);
f64  js_floor(f64 x);
f64  js_fmod(f64 a, f64 b);
f64  js_pow(f64 a, f64 b);
f64  js_sqrt(f64 x);
f64  js_sin(f64 x);
f64  js_cos(f64 x);
f64  js_tan(f64 x);
f64  js_atan2(f64 y, f64 x);
f64  js_log(f64 x);
f64  js_logb(f64 x, int base);
f64  js_exp(f64 x);
f64  js_nan(void);
f64  js_inf(void);
int  js_isnan(f64 x);
int  js_isfinite(f64 x);
u32  js_random(void);
#define JS_NAN js_nan()
#define JS_INF js_inf()

#endif
