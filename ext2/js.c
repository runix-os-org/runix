/* Runix JS: память, сборка мусора, строки, объекты, превращения, математика */
#include "js.h"

jv js_hole = { JU, { .b = JS_HOLE_MAGIC } };
jv js_undef = { JU, { 0 } }, js_null = { JNULL, { 0 } }, js_true = { JB, { .b = 1 } }, js_false = { JB, { .b = 0 } };
struct jobj *js_global, *P_Object, *P_Function, *P_Array, *P_String, *P_Number, *P_Boolean,
    *P_Error, *P_RegExp, *P_Date, *P_Map, *P_Set, *P_Promise, *P_Element;
int js_ok;
char js_err[200];
struct jcatch *js_trap;
u32 js_heap_used;
jv js_oom;                               /* готовая ошибка "мало памяти" (без выделения) */
unsigned long js_stack_top;

/* ================= память ================= */
#ifndef JS_HOST
unsigned long js_heap_base = 0x8800000, js_heap_size = 0xC00000, js_ast_base = 0x8400000, js_ast_size = 0x400000, js_bits_base = 0x9900000;
void js_mem_plan(u32 mem_mb)
{
    if (mem_mb >= 288) {
        /* (4.0) всё, что выше 160 МБ (минус 32 МБ запаса и 4 МБ — там память USB, usb_mem в ehci.c), делят куча и дерево программы.
           (4.3) только первый 1 ГБ (выше — окно больших программ): куча до 2/3 — до ~550 МБ
           (было до 256), за ней карта начал объектов (1/64 кучи), потом дерево. Большая куча —
           редкие сборки мусора: тяжёлые сайты быстрее в разы */
        u32 top = (mem_mb > 1024 ? 1024 : mem_mb) & ~3u;                /* (4.7) ровно до памяти USB и камеры (CAM_MEM) */
        u32 a9 = mem_mb >= 500 ? 4 + DEEP_MB + wifi_mb() : mem_mb >= 320 ? 4 : 0;                     /* (4.5) 160..164 МБ — драйвер Wi-Fi ath9k (ATH9_BASE) */
        u32 tot = top - 160 - a9 - (mem_mb >= 320 ? 36 : 32), heap = tot * 2 / 3, bits, ast;
        if (heap > 768) heap = 768;
        bits = (heap + 63) / 64;
        ast = tot - heap - bits;
        js_heap_base = 0xA000000 + (a9 << 20); js_heap_size = (unsigned long)heap << 20;
        js_bits_base = js_heap_base + js_heap_size;
        js_ast_base = js_bits_base + ((unsigned long)bits << 20); js_ast_size = (unsigned long)ast << 20;
    } else if (mem_mb >= 232) {
        /* (4.4) 256 МБ: запаса для программ (слоты 8..15) тут нет — всё выше 160 МБ JavaScript.
           Плееру YouTube надо ~50 МБ дерева программы и ~25 МБ кучи: дереву 58%, куче остальное */
        u32 tot = mem_mb - 160 - 2, ast = tot * 58 / 100, heap = tot - ast - 1;
        js_heap_base = 0xA000000; js_heap_size = (unsigned long)heap << 20;
        js_bits_base = js_heap_base + js_heap_size;
        js_ast_base = js_bits_base + 0x100000; js_ast_size = (unsigned long)ast << 20;
    } else { js_heap_base = 0x8800000; js_heap_size = 0xC00000; js_ast_base = 0x8400000; js_ast_size = 0x400000; js_bits_base = 0x9900000; }
}
#endif
static u8 *ast_p, *ast_end;
static u8 *hp, *hend;                    /* куча: занято до hp */
void js_ux_clear(void);
#define HB ((u8 *)JS_HEAP_BASE)
#define BITS ((u8 *)JS_BITS_BASE)
#define NCLS 33                          /* списки свободных: 8..256 байт по 8, и большой */
static struct gch *freel[NCLS];
static u32 since_gc;
static u32 gc_limit = 0x300000;                         /* (4.1) после сборки: max(3 МБ, живое/2) — у YouTube 45 МБ живых, сборка каждые 3 МБ съедала 90% времени */
/* (4.0) таблица имён — в начале памяти дерева: размер по памяти (YouTube: 87 тысяч имён) */
static struct jstr **atoms;
static u32 atoms_n = 65536;
#define ATOMS atoms_n
static int natoms;
#define MAXROOTS 64
static jv *roots[MAXROOTS];
static int nroots;
static int gc_busy;

static void bit_set(u8 *p)   { u32 i = (u32)(p - HB) >> 3; BITS[i >> 3] |= 1 << (i & 7); }
static void bit_clr(u8 *p)   { u32 i = (u32)(p - HB) >> 3; BITS[i >> 3] &= ~(1 << (i & 7)); }

static void atoms_cache_reset(void);
void js_mem_reset(void)
{
    atoms_cache_reset();                                 /* (4.0) имена прошлой страницы — уже не в таблице */
    ast_p = (u8 *)JS_AST_BASE; ast_end = ast_p + JS_AST_SIZE;
    atoms_n = JS_AST_SIZE >= (32ul << 20) ? 262144 : JS_AST_SIZE > (8ul << 20) ? 131072 : 65536;
    atoms = (struct jstr **)ast_p; ast_p += ((unsigned long)atoms_n * sizeof(void *) + 7) & ~7ul;
    hp = HB; hend = HB + JS_HEAP_SIZE;
    memset(BITS, 0, JS_HEAP_SIZE / 64);
    memset(freel, 0, sizeof freel);
    memset(atoms, 0, (unsigned long)atoms_n * sizeof(void *));
    js_ux_clear();
    js_dda = 0; natoms = 0; nroots = 0; since_gc = 0; js_heap_used = 0; gc_limit = 0x300000;
    js_oom = js_undef;
}

void *js_ast_alloc(int n)
{
    n = (n + 7) & ~7;
    if (n < 0 || n > ast_end - ast_p) {
#ifdef JS_HOST
        { extern int printf(const char *, ...); { extern unsigned long js_dbg_re_bytes, js_dbg_re_n, js_dbg_nodes, js_dbg_perm_n, js_dbg_perm_b; printf("== ast full: want %d, used %ld, left %ld; nodes %lu (%lu KB), regex %lu (%lu KB), perm str %lu (%lu KB)\n", n, (long)(ast_p - (u8 *)JS_AST_BASE), (long)(ast_end - ast_p), js_dbg_nodes, js_dbg_nodes * sizeof(struct node) / 1024, js_dbg_re_n, js_dbg_re_bytes / 1024, js_dbg_perm_n, js_dbg_perm_b / 1024); } }
        { extern char *getenv(const char *); if (getenv("JST_ASTTRAP")) __builtin_trap(); }
#endif
        js_throw_err("RangeError", "the program is too big");
    }
    void *r = ast_p; ast_p += n;
    memset(r, 0, n);
    return r;
}

void js_root_add(jv *v) { for (int i = 0; i < nroots; i++) if (roots[i] == v) return; if (nroots < MAXROOTS) roots[nroots++] = v; }

static int cls_of(u32 sz) { return sz <= 256 ? (int)(sz >> 3) - 1 : NCLS - 1; }

#ifdef GCSTRESS
static struct gch *take_free0(u32 sz);
static struct gch *take_free(u32 sz)
{
    struct gch *g = take_free0(sz);
    if (g) { u8 *p = (u8 *)(g + 1) + sizeof(void *), *e = (u8 *)g + sz;
        for (; p < e; p++) if (*p != 0xAB) { printf("WRITE AFTER FREE: block %p size %u, byte at +%ld = %02x\n", (void *)g, g->size, (long)(p - (u8 *)g), *p); abort(); } }
    return g;
}
static struct gch *take_free0(u32 sz)
#else
static struct gch *take_free(u32 sz)
#endif
{
    int c = cls_of(sz);
    if (c < NCLS - 1) {
        struct gch *g = freel[c];
        if (g) { freel[c] = *(struct gch **)(g + 1); return g; }
    }
    struct gch **pp = &freel[NCLS - 1];                  /* большие: первый подходящий */
    for (struct gch *g = *pp; g; pp = (struct gch **)(g + 1), g = *pp) {
        if (g->size == sz || g->size >= sz + 32) {
            *pp = *(struct gch **)(g + 1);
            if (g->size > sz) {                          /* остаток — обратно */
                struct gch *r = (struct gch *)((u8 *)g + sz);
                r->size = g->size - sz; r->kind = G_FREE; r->mark = 0;
                bit_set((u8 *)r);
                int rc = cls_of(r->size);
                *(struct gch **)(r + 1) = freel[rc]; freel[rc] = r;
                g->size = sz;
            }
            return g;
        }
    }
    return 0;
}

extern int js_cs_line[]; extern int js_cs_depth(void); extern const char *js_file_name(int); extern int js_line_of(int);
static void oom(void)
{
    if (js_oom.t == JO) js_throw(js_oom);
    ksprintf(js_err, "out of memory for JavaScript");
    js_throw(js_null);
}
static struct gch *find_obj(unsigned long w);
void *js_alloc(int n, int kind)
{
    if (n < 0 || n > 0x40000000) js_throw_err("RangeError", "out of memory for JavaScript");   /* (4.6) размер переполнился */
    u32 sz = ((u32)n + 7) & ~7u;
    if (sz < 16) sz = 16;
    if (since_gc > gc_limit && !gc_busy) js_gc();
#ifdef GCSTRESS
    { static int cnt; if (!gc_busy && ++cnt % GCSTRESS == 0) js_gc(); }
#endif
    struct gch *g = take_free(sz);
    if (!g) {
        if (sz > (unsigned long)(hend - hp)) {
#ifdef JS_HOST
            printf("== oom? sz %u since_gc %u used %u top %lu\n", sz, since_gc, js_heap_used, (unsigned long)(hp - HB));
            { static int once; if (!once++) { unsigned long kb[8] = {0}, cl[20] = {0}, alen_tot = 0, np_tot = 0; int big = 0;
              for (u8 *p = HB; p < hp; p += ((struct gch *)p)->size) { struct gch *g = (struct gch *)p; if (g->kind < 8) kb[g->kind] += g->size;
                if (g->kind == G_OBJ) { struct jobj *o = (struct jobj *)g; if (o->cls < 20) cl[o->cls]++; alen_tot += o->alen; np_tot += o->np;
                  if ((o->alen > 20000 || o->np > 20000) && big++ < 12) { printf("   big cls %d alen %d np %d proto %p", o->cls, o->alen, o->np, (void *)o->proto);
                    for (int i = 0; i < o->np && i < 6; i++) printf(" [%.*s]", o->p[i].k ? o->p[i].k->len : 0, o->p[i].k ? o->p[i].k->d : "");
                    if (o->alen) { jv e = o->a[o->alen - 1]; printf(" last t=%d", e.t); if (e.t == JS) printf(" '%.40s'", ((struct jstr *)e.u.o)->d);
                      if (e.t == JO) { struct jobj *x = e.u.o; printf(" obj cls %d np %d", x->cls, x->np); for (int i = 0; i < x->np && i < 6; i++) printf(" (%.*s)", x->p[i].k ? x->p[i].k->len : 0, x->p[i].k ? x->p[i].k->d : ""); } }
                    printf("\n"); } } }
              printf("   kinds KB: str %lu obj %lu raw %lu env %lu co %lu bytes %lu; alen %lu np %lu\n", kb[1]>>10, kb[2]>>10, kb[3]>>10, kb[4]>>10, kb[5]>>10, kb[6]>>10, alen_tot, np_tot);
              for (int i = 0; i < 18; i++) printf("   cls %d: %lu\n", i, cl[i]);
              for (int i = js_cs_depth(); i >= 1 && i > js_cs_depth() - 30; i--) printf("   OOMTRACE %s:%d\n", js_file_name(js_cs_line[i]), js_line_of(js_cs_line[i])); } }
#endif
            if (since_gc < JS_HEAP_SIZE / 16) oom();   /* сборка только что была и не помогла */
            if (!gc_busy) js_gc();
            g = take_free(sz);
            if (!g && sz > (unsigned long)(hend - hp)) oom();
        }
        if (!g) { g = (struct gch *)hp; hp += sz; }
    }
#ifdef JS_HOST
    static int chk = -1; if (chk < 0) chk = getenv("JST_CHECK") != 0;
    if ((u8 *)g > HB && chk) { struct gch *pv = find_obj((unsigned long)g - 1);
      if (pv && (u8 *)pv + pv->size > (u8 *)g) { printf("ALLOC INSIDE LIVE %p (kind %d size %u): new %p size %u\n", (void *)pv, pv->kind, pv->size, (void *)g, sz); abort(); }
      for (u8 *q = (u8 *)g + 8; q < (u8 *)g + sz; q += 8) { u32 i = (u32)(q - HB) >> 3; if (BITS[i >> 3] & (1 << (i & 7))) { printf("ALLOC OVER %p (kind %d size %u): new %p size %u\n", (void *)q, ((struct gch *)q)->kind, ((struct gch *)q)->size, (void *)g, sz); abort(); } } }
#endif
#ifdef GCSTRESS
    for (u8 *q = (u8 *)g + 8; q < (u8 *)g + sz; q += 8) { u32 i = (u32)(q - HB) >> 3; if (BITS[i >> 3] & (1 << (i & 7))) { printf("ALLOC OVER OBJECT: new %p size %u covers start %p (kind %d size %u)\n", (void *)g, sz, (void *)q, ((struct gch *)q)->kind, ((struct gch *)q)->size); abort(); } }
#endif
    memset(g, 0, sz);
    g->size = sz; g->kind = kind;
    bit_set((u8 *)g);
    since_gc += sz;
    js_heap_used += sz;
    return g;
}

/* ---------- сборка мусора ---------- */
#define MSTK 16384
static struct gch *mstk[MSTK];
static int msp, moverflow;

static struct gch *find_obj(unsigned long w)
{
    if (w < (unsigned long)HB || w >= (unsigned long)hp) return 0;
    u32 i = (u32)(w - (unsigned long)HB) >> 3;
    for (;;) {
        if (BITS[i >> 3] & (1 << (i & 7))) {
            struct gch *g = (struct gch *)(HB + (i << 3));
            if (g->kind == G_FREE || w >= (unsigned long)g + g->size) return 0;
            return g;
        }
        if (!i) return 0;
        i--;
        if ((i & 7) == 7) while (i >= 8 && !BITS[i >> 3]) i -= 8;   /* пустые байты — сразу */
    }
}

static void mark_g(struct gch *g)
{
    if (!g || g->perm) return;
    if (g->mark) { if (g->mark == 2) { g->mark = 1; if (msp < MSTK) mstk[msp++] = g; else moverflow = 1; } return; }   /* 2 — прошли только часть: досмотреть всё */
    if ((u8 *)g < HB || (u8 *)g >= hp) return;
    g->mark = 1;
    if (g->kind == G_STR) return;
    if (msp < MSTK) mstk[msp++] = g; else moverflow = 1;
}
static void mark_v(jv v) { if (v.t == JS || v.t == JO) mark_g((struct gch *)v.u.o); }
static void mark_word(unsigned long w) { struct gch *g = find_obj(w); if (g) mark_g(g); }
void js_mark_value(jv v) { mark_v(v); }
void js_mark_ptr(void *p) { mark_word((unsigned long)p); }

/* (4.3) кусок G_RAW, который начинается прямо здесь: пометить «прочитан частично» (2) и не смотреть его слова */
static int raw_part(void *p)
{
    struct gch *g = (struct gch *)p - 1;
    if ((u8 *)g < HB || (u8 *)g >= hp) return 0;
    u32 i = (u32)((u8 *)g - HB) >> 3;
    if (!(BITS[i >> 3] & (1 << (i & 7))) || g->kind != G_RAW) return 0;
    if (!g->mark && !g->perm) g->mark = 2;
    return 1;
}
static void scan(struct gch *g)
{
    if (g->kind == G_RAW) {                              /* сырой кусок: каждое слово — может быть указатель */
        unsigned long *w = (unsigned long *)(g + 1), *e = (unsigned long *)((u8 *)g + g->size);
        for (; w < e; w++) mark_word(*w);
        return;
    }
    if (g->kind == G_ENV) {
        struct jenv *e = (struct jenv *)g;
        mark_g((struct gch *)e->up);
        if (e->name) { if (raw_part(e->name)) for (int i = 0; i < e->n; i++) mark_g((struct gch *)e->name[i]); else mark_word((unsigned long)e->name); }
        if (e->val) { if (raw_part(e->val)) for (int i = 0; i < e->n; i++) mark_v(e->val[i]); else mark_word((unsigned long)e->val); }
        if (e->fl && !raw_part(e->fl)) mark_word((unsigned long)e->fl);
        if (e->hx && !raw_part(e->hx)) mark_word((unsigned long)e->hx);
        return;
    }
    if (g->kind == G_BYTES) return;                      /* (4.0) байты ArrayBuffer: указателей нет */
    if (g->kind == G_CO) { js_gen_scan(g, mark_v, mark_word); return; }   /* (4.0) генератор: его стек */
    if (g->kind != G_OBJ) return;
    struct jobj *o = (struct jobj *)g;
    mark_g((struct gch *)o->proto);
    /* (4.3) свойства, хэш и массив — точно, по своим длинам, а не каждое слово наугад (быстрее в разы) */
    if (o->p) { if (raw_part(o->p)) for (int i = 0; i < o->np; i++) { mark_g((struct gch *)o->p[i].k); mark_v(o->p[i].v); } else mark_word((unsigned long)o->p); }
    if (o->idx && !raw_part(o->idx)) mark_word((unsigned long)o->idx);
    if (o->a) { if (raw_part(o->a)) for (int i = 0; i < o->alen; i++) mark_v(o->a[i]); else mark_word((unsigned long)o->a); }
    switch (o->cls) {
    case C_FUNC: mark_g((struct gch *)o->x.f.env); mark_v(o->x.f.self); mark_g((struct gch *)o->x.f.home); break;
    case C_NATIVE: mark_v(o->x.nat.data); break;
    case C_BOUND: mark_g((struct gch *)o->x.bnd.target); mark_v(o->x.bnd.self); if (o->x.bnd.args) mark_word((unsigned long)o->x.bnd.args); break;
    case C_RE: mark_g((struct gch *)o->x.re.src); break;
    case C_PROM: mark_v(o->x.prom.val); if (o->x.prom.cb) mark_word((unsigned long)o->x.prom.cb); break;
    case C_BOX: mark_v(o->x.box); break;
    case C_ACC: mark_v(o->x.acc.get); mark_g((struct gch *)o->x.acc.set); break;
    case C_MAP: case C_SET: if (o->x.coll.h && !raw_part(o->x.coll.h)) mark_word((unsigned long)o->x.coll.h); break;
    case C_EL: if (o->x.el) mark_word((unsigned long)o->x.el); break;
    case C_GEN: if (o->x.el) mark_g((struct gch *)o->x.el); break;
    case C_ABUF: case C_TA: case C_DV: js_ta_scan(o, mark_word); break;
    }
}

static void drain(void)
{
    for (;;) {
        while (msp) scan(mstk[--msp]);
        if (!moverflow) break;
        moverflow = 0;                                   /* стек переполнялся: пройти кучу ещё раз */
        for (u8 *p = HB; p < hp; p += ((struct gch *)p)->size) {
            struct gch *g = (struct gch *)p;
            if (g->mark && g->kind != G_STR && g->kind != G_FREE) scan(g);
            if (msp) while (msp) scan(mstk[--msp]);
        }
    }
}

extern void js_mark_roots(void);                         /* jseval.c / jslib.c / jsdom.c */

void js_gc(void)
{
    if (gc_busy || !js_ok) return;
    gc_busy = 1;
    msp = 0; moverflow = 0;
    js_ux_clear();
    js_mark_roots();
    for (int i = 0; i < nroots; i++) mark_v(*roots[i]);
    for (struct jcatch *c = js_trap; c; c = c->up) mark_v(c->val);
    /* стек C: всё, что похоже на указатель в кучу, считаем живым */
    __builtin_unwind_init();
    volatile unsigned long here = 0;
    unsigned long *sp = (unsigned long *)&here;
    if (js_stack_top > (unsigned long)sp)
        for (unsigned long *w = sp; w < (unsigned long *)js_stack_top; w++) mark_word(*w);
    js_gen_scan_chain(mark_word);                        /* (4.0) стеки тех, кто ждёт генератор */
    js_gen_mark(mark_v);
    js_ta_mark(mark_v);
    drain();
    /* слабая таблица атомов: убрать умершие */
    struct jstr *keep[1];
    (void)keep;
    int n = 0;
    unsigned long tbytes = (unsigned long)ATOMS * sizeof(void *);
    struct jstr **tmp = (unsigned long)(ast_end - ast_p) >= tbytes + 64 ? (struct jstr **)(((unsigned long)ast_end - tbytes) & ~7ul) : 0;
    for (u32 i = 0; i < ATOMS; i++) {
        struct jstr *s = atoms[i];
        if (!s) continue;
        if ((u8 *)s >= HB && (u8 *)s < hp && !s->h.mark && !s->h.perm) {   /* (4.0) вечные не убирать — иначе появятся двойники */
            if (tmp) atoms[i] = 0;
            else { s->h.mark = 1; n++; }                 /* (4.0) негде перестроить таблицу — пусть пока живёт */
        }
        else n++;
    }
    if (n != natoms) {                                   /* перестроить (открытая адресация); временно — в свободном конце памяти дерева */
        memcpy(tmp, atoms, tbytes);
        memset(atoms, 0, tbytes);
        natoms = 0;
        for (u32 i = 0; i < ATOMS; i++) if (tmp[i]) {
            u32 j = tmp[i]->hash & (ATOMS - 1);
            while (atoms[j]) j = (j + 1) & (ATOMS - 1);
            atoms[j] = tmp[i]; natoms++;
        }
    }
    /* вымести: неотмеченное — в свободные, соседние свободные — склеить */
    memset(freel, 0, sizeof freel);
    u32 used = 0;
    struct gch *run = 0;
    u8 *last_live_end = HB;
    for (u8 *p = HB; p < hp; ) {
        struct gch *g = (struct gch *)p;
        u32 sz = g->size;
        if (g->kind != G_FREE && (g->mark || g->perm)) {
#ifdef JS_HOST
            { static int chk = -1; if (chk < 0) chk = getenv("JST_ATOMCHECK") != 0;
              if (chk && g->kind == G_OBJ) { struct jobj *o = (struct jobj *)g;
                for (int i = 0; i < o->np; i++) { struct jstr *k = o->p[i].k; if (!k) continue;
                  u32 j = k->hash & (ATOMS - 1); struct jstr *f = 0;
                  while (atoms[j]) { struct jstr *t = atoms[j]; if (t->hash == k->hash && t->len == k->len && !memcmp(t->d, k->d, k->len)) { f = t; break; } j = (j + 1) & (ATOMS - 1); }
                  if (f != k) { printf("ATOMCHECK: key '%.40s' %p atom=%d perm=%d mark=%d inheap=%d; table has %p\n", k->d, (void *)k, k->atom, k->h.perm, k->h.mark, (u8 *)k >= HB && (u8 *)k < hp, (void *)f); fflush(stdout); if (getenv("JST_ATOMABORT")) abort(); }
                } } }
#endif
            g->mark = 0; used += sz; run = 0;
            last_live_end = p + sz;
        } else {
#ifdef JS_HOST
            { static unsigned long w; static int wn, ab; static int init; if (!init) { init = 1; char *e = getenv("JST_WATCH"); if (e) w = strtoul(e, 0, 16); e = getenv("JST_WATCH_N"); if (e) ab = atoi(e); }
              if (w && (unsigned long)p == w && g->kind != G_FREE) { wn++; printf("WATCH: freed %p kind %d cls %d (#%d)\n", (void *)p, g->kind, g->kind == G_OBJ ? ((struct jobj *)g)->cls : -1, wn); if (wn == ab) abort(); } }
#endif
            if (run) { run->size += sz; bit_clr(p); }
            else { run = g; g->kind = G_FREE; g->mark = 0; }
#ifdef GCSTRESS
            memset(p + (run == g ? sizeof(struct gch) + sizeof(void *) : 0), 0xAB, sz - (run == g ? sizeof(struct gch) + sizeof(void *) : 0));
#endif
        }
        p += sz;
    }
    /* хвост свободен — просто опустить hp */
    for (u8 *p = last_live_end; p < hp; p += 8) bit_clr(p);
    hp = last_live_end;
    for (u8 *p = HB; p < hp; p += ((struct gch *)p)->size) {
        struct gch *g = (struct gch *)p;
        if (g->kind == G_FREE && g->size >= 16) {
            int c = cls_of(g->size);
            if (c < NCLS - 1 && g->size != (u32)(c + 1) * 8) c = NCLS - 1;
            *(struct gch **)(g + 1) = freel[c]; freel[c] = g;
        }
    }
    js_heap_used = used;
    since_gc = 0;
    {   /* (4.3) реже: после сборки — сколько живого, но не меньше 1/8 кучи (на 256 МБ — 32 МБ);
           раньше max(3 МБ, живое/2), а в циклах — каждую треть этого: сборка съедала 70% времени */
        u32 lim = used, room = JS_HEAP_SIZE > used ? (u32)(JS_HEAP_SIZE - used) / 2 : 0;
        if (lim < JS_HEAP_SIZE / 8) lim = JS_HEAP_SIZE / 8;
        if (lim > room) lim = room;
        if (lim < 0x300000) lim = 0x300000;
        gc_limit = lim; }
    gc_busy = 0;
}

u32 js_deadline;                                         /* когда скрипт пора остановить (0 — без срока) */
int js_killed;
void js_time_check(void)
{
    if (js_killed || (js_deadline && (int)(timer_ticks() - js_deadline) > 0)) {
        js_killed = 1;
        js_throw_err("Error", "the script runs too long - Runix stopped it");
    }
}
#ifdef JS_HOST
void js_census(void)
{
    unsigned long cnt[20] = {0}, bytes[20] = {0}, kb[8] = {0};
    for (u8 *p = HB; p < hp; p += ((struct gch *)p)->size) { struct gch *g = (struct gch *)p; if (g->kind == G_FREE) continue; if (g->kind < 8) kb[g->kind] += g->size;
        if (g->kind == G_OBJ) { struct jobj *o = (struct jobj *)g; if (o->cls < 20) { cnt[o->cls]++; bytes[o->cls] += g->size; } } }
    { unsigned long np = 0, cp = 0, ic = 0, al = 0, ac = 0, nobj = 0, envn = 0, envb = 0;
      for (u8 *p = HB; p < hp; p += ((struct gch *)p)->size) { struct gch *g = (struct gch *)p;
        if (g->kind == G_OBJ) { struct jobj *o = (struct jobj *)g; nobj++; np += o->np; cp += o->cp; if (o->idx) ic += o->icap; al += o->alen; ac += o->acap; }
        if (g->kind == G_ENV) { envn++; envb += g->size; } }
      printf("== props np %lu cp %lu (x%u B) idx %lu; arr len %lu cap %lu; objs %lu (avg %lu B); env %lu avg %lu B\n", np, cp, (unsigned)sizeof(struct jprop), ic, al, ac, nobj, nobj ? (kb[2] / nobj) : 0, envn, envn ? envb / envn : 0); }
    printf("== census str %luK obj %luK raw %luK env %luK |", kb[1]>>10, kb[2]>>10, kb[3]>>10, kb[4]>>10);
    for (int i = 0; i < 18; i++) if (cnt[i]) printf(" c%d:%lu", i, cnt[i]);
    printf("\n");
}
#endif
void js_gc_maybe(void) { js_time_check(); if (since_gc > gc_limit / 4 * 3) js_gc(); }   /* (4.3) было 1/3 — лишние сборки */

/* ================= исключения ================= */
void js_throw(jv v)
{
#if defined(JS_HOST) && defined(JS_POSINFO)
    { extern char *getenv(const char *); static int on = -1; if (on < 0) on = getenv("JST_THROWU") != 0;
      if (on && v.t == JU) { extern int js_cs_line[]; extern int js_cs_depth(void); extern int js_cur_line; extern const char *js_file_name(int); extern int js_line_of(int);
        printf("THROWU at %s:%d\n", js_file_name(js_cur_line), js_line_of(js_cur_line));
        { extern int backtrace(void **, int); extern void backtrace_symbols_fd(void *const *, int, int); void *bt[8]; int n = backtrace(bt, 8); backtrace_symbols_fd(bt, n, 1); fflush(stdout); }
        for (int d = js_cs_depth(); d > 0 && d > js_cs_depth() - 12; d--) printf("   from %s:%d\n", js_file_name(js_cs_line[d]), js_line_of(js_cs_line[d])); } }
#endif
    if (!js_trap) { ksprintf(js_err, "uncaught error outside of a script"); for (;;) halt(); }
    js_trap->val = v;
    __builtin_longjmp(js_trap->jb, 1);
}
void js_throw_err(const char *type, const char *msg) { js_throw(jobjv(js_err_new(type, msg))); }

/* ================= строки ================= */
static u32 hash_bytes(const char *s, int n) { u32 h = 2166136261u; for (int i = 0; i < n; i++) h = (h ^ (u8)s[i]) * 16777619u; return h ? h : 1; }

static struct jstr *mkstr(const char *s, int len, int perm)
{
    struct jstr *r;
#ifdef JS_HOST
    if (perm) { extern unsigned long js_dbg_perm_n, js_dbg_perm_b; js_dbg_perm_n++; js_dbg_perm_b += sizeof(struct jstr) + len + 1; }
#endif
    if (perm) { r = js_ast_alloc(sizeof(struct jstr) + len + 1); r->h.perm = 1; r->h.kind = G_STR; }
    else r = js_alloc(sizeof(struct jstr) + len + 1, G_STR);
    r->len = len;
    int a = 1;
    for (int i = 0; i < len; i++) { r->d[i] = s[i]; if ((u8)s[i] >= 128) a = 0; }
    r->d[len] = 0;
    r->ascii = a;
    return r;
}
struct jstr *js_str_new(const char *s, int len) { return mkstr(s, len, 0); }
struct jstr *js_str_c(const char *s) { return mkstr(s, strlen(s), 0); }
struct jstr *js_str_perm(const char *s, int len)
{
    /* (4.0) сначала поискать готовое имя — не тратить память дерева на копию (у YouTube миллионы имён) */
    u32 h = hash_bytes(s, len), j = h & (ATOMS - 1);
    while (atoms[j]) {
        struct jstr *t = atoms[j];
        if (t->hash == h && t->len == len && !memcmp(t->d, s, len)) { t->h.perm = 1; return t; }
        j = (j + 1) & (ATOMS - 1);
    }
    return js_atom(mkstr(s, len, 1));
}

struct jstr *js_atom(struct jstr *s)
{
    if (s->atom) return s;
    if (!s->hash) s->hash = hash_bytes(s->d, s->len);
    if (natoms > ATOMS * 3 / 4 && !gc_busy) js_gc();     /* старые имена могли умереть */
    u32 j = s->hash & (ATOMS - 1);
    while (atoms[j]) {
        struct jstr *t = atoms[j];
        if (t->hash == s->hash && t->len == s->len && !memcmp(t->d, s->d, s->len)) {
            if (s->h.perm) t->h.perm = 1;                /* (4.0) для дерева программы: не собирать (дерево сборщик не видит) */
            return t;
        }
        j = (j + 1) & (ATOMS - 1);
    }
    if (natoms > ATOMS * 3 / 4) js_throw_err("RangeError", "too many names");
    s->atom = 1;
    atoms[j] = s; natoms++;
    return s;
}
struct jstr *js_atom_c(const char *s)
{
    int n = strlen(s);
    u32 h = hash_bytes(s, n), j = h & (ATOMS - 1);
    while (atoms[j]) {
        struct jstr *t = atoms[j];
        if (t->hash == h && t->len == n && !memcmp(t->d, s, n)) { t->h.perm = 1; return t; }   /* (4.0) имя из C — навсегда */
        j = (j + 1) & (ATOMS - 1);
    }
    struct jstr *r = mkstr(s, n, 1);
    r->hash = h;
    return js_atom(r);
}

struct jstr *js_str_cat(struct jstr *a, struct jstr *b)
{
    if (!a->len) return b;
    if (!b->len) return a;
    struct jstr *r = js_alloc(sizeof(struct jstr) + a->len + b->len + 1, G_STR);
    r->len = a->len + b->len;
    memcpy(r->d, a->d, a->len); memcpy(r->d + a->len, b->d, b->len);
    r->d[r->len] = 0;
    r->ascii = a->ascii && b->ascii;
    return r;
}
int js_str_eq(struct jstr *a, struct jstr *b) { return a == b || (a->len == b->len && !memcmp(a->d, b->d, a->len)); }
int js_str_cmp(struct jstr *a, struct jstr *b)
{
    int n = a->len < b->len ? a->len : b->len;
    int c = memcmp(a->d, b->d, n);
    return c ? c : a->len - b->len;
}

/* буквы UTF-8: считаем как в JavaScript (буквы до U+FFFF — по одной) */
static int ulen_at(u8 c) { return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }
/* (4.6) закладки для длинных строк с не-ASCII буквами: "какой байт у буквы номер k" — без счёта с начала строки.
   Раньше s[i] в цикле по такой строке был квадратичным: проверка в плеере YouTube тратила на это 80% времени */
#define UX_N 512
static struct uidx { struct jstr *s; int len, step, total, n; struct { int u, b; } e[UX_N]; } ux[6];
static int ux_next;
void js_ux_clear(void) { for (int i = 0; i < 6; i++) ux[i].s = 0; }     /* после сборки мусора на том же месте может быть другая строка */
static struct uidx *ux_of(struct jstr *s)
{
    for (int i = 0; i < 6; i++) if (ux[i].s == s && ux[i].len == s->len) return &ux[i];
    struct uidx *x = &ux[ux_next]; ux_next = (ux_next + 1) % 6;
    x->step = s->len / UX_N + 1; x->n = 0;
    int u = 0, b = 0;
    while (b < s->len) {
        if (u >= x->n * x->step && x->n < UX_N) { x->e[x->n].u = u; x->e[x->n++].b = b; }
        int l = ulen_at(s->d[b]); u += l == 4 ? 2 : 1; b += l;
    }
    x->total = u; x->len = s->len; x->s = s;
    return x;
}
int js_ulen(struct jstr *s)
{
    if (s->ascii) return s->len;
    if (s->len > 128) return ux_of(s)->total;
    int n = 0;
    for (int i = 0; i < s->len; i += ulen_at(s->d[i])) n += ulen_at(s->d[i]) == 4 ? 2 : 1;
    return n;
}
int js_uoff(struct jstr *s, int k)
{
    if (s->ascii) return k < 0 ? 0 : k > s->len ? s->len : k;
    int i = 0;
    if (s->len > 128 && k > 0) {
        struct uidx *x = ux_of(s); if (k >= x->total) return s->len;
        int j = k / x->step; if (j >= x->n) j = x->n - 1;
        while (j > 0 && x->e[j].u > k) j--;
        i = x->e[j].b; k -= x->e[j].u;
    }
    while (k > 0 && i < s->len) { int l = ulen_at(s->d[i]); k -= l == 4 ? 2 : 1; i += l; }
    return i > s->len ? s->len : i;
}
int js_b2u(struct jstr *s, int b)                    /* номер байта -> номер буквы */
{
    if (s->ascii) return b;
    int n = 0, i = 0;
    if (s->len > 128 && b > 0) {
        struct uidx *x = ux_of(s); int lo = 0, hi = x->n - 1;
        while (lo < hi) { int m = (lo + hi + 1) / 2; if (x->e[m].b <= b) lo = m; else hi = m - 1; }
        n = x->e[lo].u; i = x->e[lo].b;
    }
    while (i < b) { int l = ulen_at(s->d[i]); n += l == 4 ? 2 : 1; i += l; }
    return n;
}
int js_uchar(struct jstr *s, int k)
{
    if (k < 0) return -1;
    if (s->ascii) return k < s->len ? (u8)s->d[k] : -1;
    int i = js_uoff(s, k);
    if (i >= s->len) return -1;
    const u8 *p = (const u8 *)s->d + i;
    if (*p < 0x80) return *p;
    if (*p < 0xE0) return (*p & 31) << 6 | (p[1] & 63);
    if (*p < 0xF0) return (*p & 15) << 12 | (p[1] & 63) << 6 | (p[2] & 63);
    return (*p & 7) << 18 | (p[1] & 63) << 12 | (p[2] & 63) << 6 | (p[3] & 63);
}
struct jstr *js_usub(struct jstr *s, int from, int to)
{
    int a = js_uoff(s, from), b = js_uoff(s, to);
    if (b < a) b = a;
    return js_str_new(s->d + a, b - a);
}

/* ================= объекты ================= */
struct jobj *js_obj_new(struct jobj *proto, int cls)
{
    struct jobj *o = js_alloc(sizeof(struct jobj), G_OBJ);
    o->proto = proto; o->cls = cls;
    return o;
}
void js_set_proto(struct jobj *o, struct jobj *p)       /* (4.6) предок по кругу вешал бы поиск свойств навсегда */
{
    for (struct jobj *q = p; q; q = q->proto) if (q == o) js_throw_err("TypeError", "Cyclic __proto__ value");
    o->proto = p;
}
struct jobj *js_arr_new(int n)
{
    if (n > 4000000) js_throw_err("RangeError", "array is too long");   /* (4.6) new Array(268435457): размер переполнялся, писали мимо кучи */
    struct jobj *a = js_obj_new(P_Array, C_ARR);
    if (n > 0) {
        a->a = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + n * sizeof(jv), G_RAW) + 1);
        a->acap = n;
    }
    return a;
}
static void arr_grow(struct jobj *a, int need)
{
    if (need <= a->acap) return;
    if (need > 4000000) js_throw_err("RangeError", "array is too long");
    int cap = a->acap ? a->acap * 2 : 4;
    while (cap < need) cap *= 2;
    jv *n = (jv *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(jv), G_RAW) + 1);
    if (a->alen) memcpy(n, a->a, a->alen * sizeof(jv));
    a->a = n; a->acap = cap;
}
void js_arr_set_len(struct jobj *a, int n)
{
    if (n < 0) n = 0;
    arr_grow(a, n);
    for (int i = a->alen; i < n; i++) a->a[i] = js_hole;
    for (int i = n; i < a->alen; i++) a->a[i] = js_undef;   /* (4.6) за концом массива — чисто: кто читает по старой длине, не найдёт уже убранный объект */
    a->alen = n;
}
void js_arr_push(struct jobj *a, jv v) { arr_grow(a, a->alen + 1); a->a[a->alen++] = v; }

static void idx_build(struct jobj *o)
{
    int cap = 16;
    while (cap < o->np * 2) cap *= 2;
    o->idx = (int *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(int), G_RAW) + 1);
    o->icap = cap;
    for (int i = 0; i < o->np; i++) {
        u32 j = o->p[i].k->hash & (cap - 1);
        while (o->idx[j]) j = (j + 1) & (cap - 1);
        o->idx[j] = i + 1;
    }
}

struct jprop *js_own(struct jobj *o, struct jstr *k)
{
    if (o->idx) {
        u32 j = k->hash & (o->icap - 1);
        while (o->idx[j]) {
            struct jprop *p = &o->p[o->idx[j] - 1];
            if (p->k == k) return p;
            j = (j + 1) & (o->icap - 1);
        }
        return 0;
    }
    for (int i = 0; i < o->np; i++) if (o->p[i].k == k) return &o->p[i];
    return 0;
}

static struct jprop *prop_add(struct jobj *o, struct jstr *k)
{
    if (o->np == o->cp) {
        int cap = !o->cp ? 4 : o->cp < 16 ? o->cp * 2 : o->cp + o->cp / 2;   /* (4.1) крупнее — по полтора раза, меньше пустого места */
        struct jprop *n = (struct jprop *)((struct gch *)js_alloc(sizeof(struct gch) + cap * sizeof(struct jprop), G_RAW) + 1);
        if (o->np) memcpy(n, o->p, o->np * sizeof(struct jprop));
        o->p = n; o->cp = cap;
        o->idx = 0;
    }
    struct jprop *p = &o->p[o->np++];
    p->k = k; p->v = js_undef; p->fl = 0;
    if (o->np > 8) {
        if (!o->idx || o->np * 2 > o->icap) idx_build(o);
        else {
            u32 j = k->hash & (o->icap - 1);
            while (o->idx[j]) j = (j + 1) & (o->icap - 1);
            o->idx[j] = o->np;
        }
    }
    return p;
}

void js_def(struct jobj *o, struct jstr *k, jv v, int fl)
{
    k = js_atom(k);
    struct jprop *p = js_own(o, k);
    if (!p) p = prop_add(o, k);
    if ((fl & P_GET) && !(v.t == JO && v.u.o->cls == C_ACC)) { struct jobj *a = js_obj_new(0, C_ACC); a->x.acc.get = v; a->x.acc.set = 0; v = jobjv(a); }
    p->v = v; p->fl = fl;
}
jv js_acc_get(struct jprop *p) { return p->v.t == JO && p->v.u.o->cls == C_ACC ? p->v.u.o->x.acc.get : p->v; }
struct jobj *js_acc_setter(struct jprop *p) { return p->v.t == JO && p->v.u.o->cls == C_ACC ? p->v.u.o->x.acc.set : 0; }
void js_acc_put(struct jprop *p, int setter, jv f)      /* всегда новая пара: старую могли скопировать в другое свойство */
{
    jv g = js_acc_get(p); struct jobj *s = js_acc_setter(p);
    struct jobj *a = js_obj_new(0, C_ACC);
    a->x.acc.get = setter ? g : f; a->x.acc.set = setter ? (f.t == JO ? f.u.o : 0) : s;
    p->v = jobjv(a); p->fl |= P_GET;
}
void js_def_c(struct jobj *o, const char *k, jv v, int fl) { js_def(o, js_atom_c(k), v, fl); }

int js_del(struct jobj *o, struct jstr *k)
{
    struct jprop *p = js_own(o, k);
    if (!p) return 1;
    if (p->fl & P_CONST) return 0;
    int i = p - o->p;
    memmove(&o->p[i], &o->p[i + 1], (o->np - i - 1) * sizeof(struct jprop));
    o->np--;
    if (o->idx) { if (o->np > 8) idx_build(o); else o->idx = 0; }
    return 1;
}

struct jobj *js_fn_native(const char *name, jnative f, int nargs, jv data)
{
    struct jobj *o = js_obj_new(P_Function, C_NATIVE);
    o->x.nat.fn = f; o->x.nat.data = data; o->x.nat.name = name;
    (void)nargs;
    return o;
}
void js_method(struct jobj *o, const char *name, jnative f, int nargs)
{
    js_def_c(o, name, jobjv(js_fn_native(name, f, nargs, js_undef)), P_HIDE);
}

struct jobj *js_err_new(const char *type, const char *msg)
{
    struct jobj *e = js_obj_new(P_Error, C_ERR);
    jv ctor = js_get_c(jobjv(js_global), type);
    if (ctor.t == JO) { jv pr = js_get_c(ctor, "prototype"); if (pr.t == JO) e->proto = pr.u.o; }
    js_def_c(e, "message", jstrv(js_str_c(msg)), P_HIDE);
    { extern int js_cur_line; js_def_c(e, "%line", jnum(js_cur_line), P_HIDE); }
#ifdef JS_POSINFO
    {   extern int js_cs_line[]; extern int js_cs_depth(void); extern const char *js_file_name(int); extern int js_line_of(int);
        static char b[4000]; int k = 0, d = js_cs_depth();
        for (int i = d; i >= 1 && i > d - 25 && k < 3800; i--) {
            const char *fn = js_file_name(js_cs_line[i]); int fl = strlen(fn);
            k += snprintf(b + k, 4000 - k, "      called at %s:%d\n", fl > 20 ? fn + fl - 20 : fn, js_line_of(js_cs_line[i]));
        }
        js_def_c(e, "%stack", jstrv(js_str_new(b, k)), P_HIDE);
    }
#endif
    return e;
}

/* ---------- чтение и запись свойств ---------- */
extern jv js_fn_prop(struct jobj *f, struct jstr *k, int *found);   /* jseval.c: prototype, name, length */
extern int js_el_get(struct jobj *o, struct jstr *k, jv *out);     /* jsdom.c */
extern int js_el_set(struct jobj *o, struct jstr *k, jv v);
static struct jstr *A_length, *A_prototype, *A_constructor, *A_proto;
static void atoms_cache_reset(void) { A_length = A_prototype = A_constructor = A_proto = 0; }

int js_index_of(struct jstr *k)
{
    if (!k->len || k->len > 9 || (k->d[0] == '0' && k->len > 1)) return -1;
    int v = 0;
    for (int i = 0; i < k->len; i++) { if (k->d[i] < '0' || k->d[i] > '9') return -1; v = v * 10 + k->d[i] - '0'; }
    return v;
}

static jv get_from(struct jobj *o, struct jstr *k, jv self)
{
    if (!A_length) { A_length = js_atom_c("length"); A_prototype = js_atom_c("prototype"); A_constructor = js_atom_c("constructor"); A_proto = js_atom_c("__proto__"); }
    for (int depth = 0; o && depth < 100; depth++, o = o->proto) {
        if (o->cls == C_ARR || o->cls == C_ARGS) {
            if (k == A_length) return jnum(o->alen);
            int i = js_index_of(k);
            if (i >= 0) { if (i < o->alen) return o->a[i]; }
        }
        if (o->cls == C_EL) { jv r; if (js_el_get(o, k, &r)) return r; }
        if (o->cls == C_TA) { int i = js_index_of(k); if (i >= 0) return js_ta_get(o, i); }
        struct jprop *p = js_own(o, k);
        if (p) {
            if (p->fl & P_GET) { jv g = js_acc_get(p); return js_callable(g) ? js_call(g, self, 0, 0) : js_undef; }
            return p->v;
        }
        if (o->cls == C_FUNC || o->cls == C_NATIVE || o->cls == C_BOUND) {
            int f = 0; jv r = js_fn_prop(o, k, &f);
            if (f) return r;
        }
        if (k == A_proto) return o->proto ? jobjv(o->proto) : js_null;
    }
    return js_undef;
}

jv js_get(jv v, struct jstr *k)
{
    k = js_atom(k);
    switch (v.t) {
    case JO: return get_from(v.u.o, k, v);
    case JS:
        if (!A_length) get_from(P_Object, k, v);
        if (k == A_length) return jnum(js_ulen(v.u.s));
        { int i = js_index_of(k); if (i >= 0) { int c = js_uchar(v.u.s, i); return c < 0 ? js_undef : jstrv(js_usub(v.u.s, i, i + 1)); } }
        return get_from(P_String, k, v);
    case JN: return get_from(P_Number, k, v);
    case JB: return get_from(P_Boolean, k, v);
    default: {
        char m[120];
        ksprintf(m, "Cannot read properties of %s (reading '%s')", v.t == JU ? "undefined" : "null", k->d);
        js_throw_err("TypeError", m);
    }
    }
}
jv js_get_c(jv o, const char *k) { return js_get(o, js_atom_c(k)); }

jv js_get_idx(jv o, jv key)
{
    if (key.t == JN && o.t == JO && (o.u.o->cls == C_ARR || o.u.o->cls == C_ARGS)) {
        f64 d = key.u.n; int i = (int)d;
        if (i == d && i >= 0) return i < o.u.o->alen ? o.u.o->a[i] : get_from(o.u.o->proto, js_key(key), o);
    }
    if (key.t == JN && o.t == JO && o.u.o->cls == C_TA) {
        f64 d = key.u.n; int i = (int)d;
        if (i == d && i >= 0) return js_ta_get(o.u.o, i);
    }
    if (key.t == JN && o.t == JS) {
        f64 d = key.u.n; int i = (int)d;
        if (i == d && i >= 0) { int c = js_uchar(o.u.s, i); return c < 0 ? js_undef : jstrv(js_usub(o.u.s, i, i + 1)); }
    }
    return js_get(o, js_key(key));
}

void js_set(jv ov, struct jstr *k, jv v)
{
    k = js_atom(k);
    if (ov.t != JO) {
        if (ov.t == JU || ov.t == JNULL) {
            char m[120]; ksprintf(m, "Cannot set properties of %s (setting '%s')", ov.t == JU ? "undefined" : "null", k->d);
            js_throw_err("TypeError", m);
        }
        return;                                           /* у простых значений — молча */
    }
    struct jobj *o = ov.u.o;
    if (!A_length) get_from(o, k, ov);
    if (o->cls == C_ARR || o->cls == C_ARGS) {
        if (k == A_length) { js_arr_set_len(o, js_toint(v)); return; }
        int i = js_index_of(k);
        if (i >= 0) {
            if (i >= o->alen) { if (i > o->alen + 100000) js_throw_err("RangeError", "array index is too big"); js_arr_set_len(o, i + 1); }
            o->a[i] = v; return;
        }
    }
    if (o->cls == C_EL && js_el_set(o, k, v)) return;
    if (o->cls == C_TA) { int i = js_index_of(k); if (i >= 0) { js_ta_set(o, i, v); return; } }
    if (k == A_proto) { if (v.t == JO) js_set_proto(o, v.u.o); else if (v.t == JNULL) o->proto = 0; return; }
    struct jprop *p = js_own(o, k);
    if (p) {
        if (p->fl & P_GET) { struct jobj *st = js_acc_setter(p); if (st) js_call(jobjv(st), ov, &v, 1); return; }
        if (p->fl & P_CONST) return;
        p->v = v; return;
    }
    for (struct jobj *q = o->proto; q; q = q->proto) {   /* сеттер у предка? */
        struct jprop *pp = js_own(q, k);
        if (pp) { if (pp->fl & P_GET) { struct jobj *st = js_acc_setter(pp); if (st) js_call(jobjv(st), ov, &v, 1); return; } break; }
    }
    if (o->ext == 1) return;                              /* Object.freeze */
    p = prop_add(o, k);
    p->v = v;
}
void js_set_c(jv o, const char *k, jv v) { js_set(o, js_atom_c(k), v); }

void js_set_idx(jv o, jv key, jv v)
{
    if (key.t == JN && o.t == JO && o.u.o->cls == C_ARR) {
        f64 d = key.u.n; int i = (int)d;
        if (i == d && i >= 0) {
            struct jobj *a = o.u.o;
            if (i < a->alen) { a->a[i] = v; return; }
            if (i == a->alen) { js_arr_push(a, v); return; }
        }
    }
    if (key.t == JN && o.t == JO && o.u.o->cls == C_TA) {
        f64 d = key.u.n; int i = (int)d;
        if (i == d && i >= 0) { js_ta_set(o.u.o, i, v); return; }
    }
    js_set(o, js_key(key), v);
}

int js_has(jv v, struct jstr *k)
{
    if (v.t != JO) js_throw_err("TypeError", "'in' needs an object");
    k = js_atom(k);
    for (struct jobj *o = v.u.o; o; o = o->proto) {
        if ((o->cls == C_ARR) && (k == A_length || (js_index_of(k) >= 0 && js_index_of(k) < o->alen && !js_is_hole(o->a[js_index_of(k)])))) return 1;
        if (o->cls == C_TA && js_index_of(k) >= 0) return js_index_of(k) < js_ta_len(o);
        if (js_own(o, k)) return 1;
        if (o->cls == C_EL) { jv r; if (js_el_get(o, k, &r) && r.t != JU) return 1; }
    }
    return 0;
}

/* ================= превращения ================= */
struct jobj *js_dda;                                     /* (4.1) document.all: объект, который «притворяется» undefined (HTMLDDA) */
int js_truthy(jv v)
{
    switch (v.t) {
    case JB: return v.u.b;
    case JN: return v.u.n != 0 && !js_isnan(v.u.n);
    case JS: return v.u.s->len > 0;
    case JO: return v.u.o != js_dda || !js_dda;
    default: return 0;
    }
}

int js_callable(jv v) { return v.t == JO && (v.u.o->cls == C_FUNC || v.u.o->cls == C_NATIVE || v.u.o->cls == C_BOUND); }

jv js_toprim(jv v, int hint)                              /* hint: 0 число, 1 строка */
{
    if (v.t != JO) return v;
    struct jobj *o = v.u.o;
    if (o->cls == C_BOX) return o->x.box;
    if (o->cls == C_DATE && hint == 2) hint = 1;
    jv tp = js_get_c(v, "%prim");                         /* (4.7) [Symbol.toPrimitive] */
    if (js_callable(tp)) {
        jv h = jstrv(js_atom_c(hint == 1 ? "string" : hint == 2 ? "default" : "number")), r = js_call(tp, v, &h, 1);
        if (r.t != JO) return r;
        js_throw_err("TypeError", "Cannot convert object to primitive value");
    }
    if (hint == 2) hint = 0;                              /* (4.7) сложение: сначала valueOf, как у чисел */
    const char *order[2] = { hint ? "toString" : "valueOf", hint ? "valueOf" : "toString" };
    for (int i = 0; i < 2; i++) {
        jv f = js_get_c(v, order[i]);
        if (js_callable(f)) { jv r = js_call(f, v, 0, 0); if (r.t != JO) return r; }
    }
    js_throw_err("TypeError", "Cannot convert object to primitive value");
}

f64 js_tonum(jv v)
{
    switch (v.t) {
    case JN: return v.u.n;
    case JB: return v.u.b;
    case JNULL: return 0;
    case JS: return js_str_num(v.u.s);
    case JO: return js_tonum(js_toprim(v, 0));
    default: return JS_NAN;
    }
}
int js_toint(jv v)
{
    f64 d = js_tonum(v);
    if (js_isnan(d)) return 0;
    if (d > 2147483647.0) return 2147483647;
    if (d < -2147483648.0) return -2147483647 - 1;
    return (int)d;
}
u32 js_touint(jv v)                                       /* ToUint32 (для побитовых) */
{
    f64 d = js_tonum(v);
    if (!js_isfinite(d)) return 0;
    d = d < 0 ? -js_floor(-d) : js_floor(d);
    d = js_fmod(d, 4294967296.0);
    if (d < 0) d += 4294967296.0;
    return (u32)(unsigned long long)d;
}

struct jstr *js_tostr(jv v)
{
    switch (v.t) {
    case JS: return v.u.s;
    case JN: return js_num_str(v.u.n);
    case JB: return js_atom_c(v.u.b ? "true" : "false");
    case JNULL: return js_atom_c("null");
    case JU: return js_atom_c("undefined");
    default: return js_tostr(js_toprim(v, 1));
    }
}

struct jstr *js_key(jv v)
{
    if (v.t == JS) return js_atom(v.u.s);
    if (v.t == JN) {
        f64 d = v.u.n; int i = (int)d;
        if (i == d && i >= 0) { char b[12]; ksprintf(b, "%d", i); return js_atom_c(b); }
    }
    return js_atom(js_tostr(v));
}

struct jobj *js_toobj(jv v)
{
    if (v.t == JO) return v.u.o;
#if defined(JS_HOST) && defined(JS_POSINFO)
    if ((v.t == JU || v.t == JNULL) && getenv("JST_TOOBJ")) { jv lg = js_get_c(js_get_c(jobjv(js_global), "console"), "log"); jv av[1] = { jstrv(js_atom_c("TRACE")) }; if (js_callable(lg)) js_call(lg, js_undef, av, 1); }
#endif
    if (v.t == JU || v.t == JNULL) js_throw_err("TypeError", "Cannot convert undefined or null to object");
    struct jobj *b = js_obj_new(v.t == JS ? P_String : v.t == JN ? P_Number : P_Boolean, C_BOX);
    b->x.box = v;
    return b;
}

int js_strict_eq(jv a, jv b)
{
    if (a.t != b.t) return 0;
    switch (a.t) {
    case JU: case JNULL: return 1;
    case JB: return a.u.b == b.u.b;
    case JN: return a.u.n == b.u.n;
    case JS: return js_str_eq(a.u.s, b.u.s);
    default: return a.u.o == b.u.o;
    }
}
int js_loose_eq(jv a, jv b)
{
    if (a.t == b.t) return js_strict_eq(a, b);
    if ((a.t == JU || a.t == JNULL) && (b.t == JU || b.t == JNULL)) return 1;
    if (js_dda && (((a.t == JU || a.t == JNULL) && b.t == JO && b.u.o == js_dda) || ((b.t == JU || b.t == JNULL) && a.t == JO && a.u.o == js_dda))) return 1;
    if (a.t == JU || a.t == JNULL || b.t == JU || b.t == JNULL) return 0;
    if (a.t == JO && b.t != JO) return js_loose_eq(js_toprim(a, 0), b);
    if (b.t == JO && a.t != JO) return js_loose_eq(a, js_toprim(b, 0));
    return js_tonum(a) == js_tonum(b);
}

const char *js_typeof(jv v)
{
    switch (v.t) {
    case JU: return "undefined";
    case JNULL: return "object";
    case JB: return "boolean";
    case JN: return "number";
    case JS: return "string";
    default: if (js_dda && v.u.o == js_dda) return "undefined";
        return js_callable(v) ? "function" : "object";
    }
}

/* ================= числа ================= */
f64 js_nan(void) { union { u64 u; f64 d; } x; x.u = 0x7FF8000000000000ULL; return x.d; }
f64 js_inf(void) { union { u64 u; f64 d; } x; x.u = 0x7FF0000000000000ULL; return x.d; }
int js_isnan(f64 d) { return d != d; }
int js_isfinite(f64 d) { return d == d && d != JS_INF && d != -JS_INF; }

typedef long double ld;
f64 js_floor(f64 x)
{
    if (!js_isfinite(x)) return x;
    if (x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    long long i = (long long)x;
    f64 r = (f64)i;
    if (r > x) r -= 1;
    return r;
}
f64 js_fmod(f64 a, f64 b)
{
    ld x = a, y = b, r;
    if (b == 0 || !js_isfinite(a) || js_isnan(b)) return JS_NAN;
    if (!js_isfinite(b)) return a;
    __asm__ volatile("1: fprem; fnstsw %%ax; testb $4, %%ah; jnz 1b" : "=t"(r) : "0"(x), "u"(y) : "ax", "cc");
    return (f64)r;
}
f64 js_sqrt(f64 x) { ld r = x; __asm__ ("fsqrt" : "+t"(r)); return (f64)r; }
static ld big_reduce(ld x)                                /* fsin/fcos: |x| < 2^63 */
{
    ld twopi = 6.283185307179586476925L;
    if (x > 1e18L || x < -1e18L) return 0;
    return x;
    (void)twopi;
}
f64 js_sin(f64 x) { if (!js_isfinite(x)) return JS_NAN; ld r = big_reduce(x); __asm__ ("fsin" : "+t"(r)); return (f64)r; }
f64 js_cos(f64 x) { if (!js_isfinite(x)) return JS_NAN; ld r = big_reduce(x); __asm__ ("fcos" : "+t"(r)); return (f64)r; }
f64 js_tan(f64 x) { if (!js_isfinite(x)) return JS_NAN; ld r = big_reduce(x), one; __asm__ ("fptan" : "=t"(one), "=u"(r) : "0"(r)); return (f64)r; }
f64 js_atan2(f64 y, f64 x) { ld r; __asm__ ("fpatan" : "=t"(r) : "0"((ld)x), "u"((ld)y) : "st(1)"); return (f64)r; }
f64 js_log(f64 x)
{
    if (js_isnan(x) || x < 0) return JS_NAN;
    if (x == 0) return -JS_INF;
    if (x == JS_INF) return x;
    ld r; __asm__ ("fldln2; fxch; fyl2x" : "=t"(r) : "0"((ld)x));
    return (f64)r;
}
f64 js_logb(f64 x, int base)                             /* (4.7) log2 и log10 сразу: log10(1000) было 2.9999999999999996 */
{
    if (js_isnan(x) || x < 0) return JS_NAN;
    if (x == 0) return -JS_INF;
    if (x == JS_INF) return x;
    ld r;
    if (base == 2) __asm__ ("fld1; fxch; fyl2x" : "=t"(r) : "0"((ld)x));
    else __asm__ ("fldlg2; fxch; fyl2x" : "=t"(r) : "0"((ld)x));
    return (f64)r;
}
static ld exp2l_(ld x)                                    /* 2^x */
{
    ld i, f, r;
    __asm__ ("frndint" : "=t"(i) : "0"(x));
    f = x - i;
    __asm__ ("f2xm1" : "=t"(r) : "0"(f));
    r += 1;
    __asm__ ("fscale" : "=t"(r) : "0"(r), "u"(i));
    return r;
}
f64 js_exp(f64 x)
{
    if (js_isnan(x)) return x;
    if (x > 710) return JS_INF;
    if (x < -750) return 0;
    return (f64)exp2l_((ld)x * 1.442695040888963407359924681001892137L);
}
f64 js_pow(f64 a, f64 b)
{
    if (js_isnan(b)) return JS_NAN;
    if (b == 0) return 1;
    if (js_isnan(a)) return JS_NAN;
    if (b == (int)b && b > -1024 && b < 1024) {           /* целая степень — точно */
        int n = (int)b, neg = n < 0;
        if (neg) n = -n;
        ld r = 1, x = a;
        while (n) { if (n & 1) r *= x; x *= x; n >>= 1; }
        return (f64)(neg ? 1 / r : r);
    }
    if (a < 0) return JS_NAN;
    if (a == 0) return b > 0 ? 0 : JS_INF;
    if (a == JS_INF) return b > 0 ? JS_INF : 0;
    ld l; __asm__ ("fyl2x" : "=t"(l) : "0"((ld)a), "u"((ld)b) : "st(1)");   /* b*log2(a) */
    if (l > 16384) return JS_INF;
    if (l < -16384) return 0;
    return (f64)exp2l_(l);
}

static u32 rnd_s = 2463534242u;
u32 js_random(void)
{
    if (rnd_s == 2463534242u) rnd_s ^= timer_ticks() * 2654435761u;
    rnd_s ^= rnd_s << 13; rnd_s ^= rnd_s >> 17; rnd_s ^= rnd_s << 5;
    return rnd_s;
}

/* число -> текст (как JavaScript: самое короткое точное) */
static int digits_of(f64 x, int prec, char *dig, int *exp10)   /* x > 0: prec значащих цифр */
{
    ld v = x;
    int e = 0;
    static const ld p10[] = { 1e1L, 1e2L, 1e4L, 1e8L, 1e16L, 1e32L, 1e64L, 1e128L, 1e256L };
    if (v >= 10) { for (int i = 8; i >= 0; i--) if (v >= p10[i]) { v /= p10[i]; e += 1 << i; } }
    else if (v < 1) { for (int i = 8; i >= 0; i--) if (v * p10[i] < 10) { v *= p10[i]; e -= 1 << i; } }
    while (v >= 10) { v /= 10; e++; }
    while (v < 1) { v *= 10; e--; }
    /* prec цифр с округлением */
    ld scale = 1;
    for (int i = 1; i < prec; i++) scale *= 10;
    ld m = v * scale + 0.5L;
    unsigned long long q = (unsigned long long)m;
    unsigned long long lim = 1;
    for (int i = 0; i < prec; i++) lim *= 10;
    if (q >= lim) { q /= 10; e++; }
    for (int i = prec - 1; i >= 0; i--) { dig[i] = '0' + q % 10; q /= 10; }
    dig[prec] = 0;
    *exp10 = e;
    return prec;
}
int js_digits(f64 v, int prec, char *dig, int *e) { return digits_of(v, prec, dig, e); }   /* (4.7) для toPrecision и toExponential */
int js_snprintf_num(char *out, f64 n)
{
    char *o = out;
    if (js_isnan(n)) { memcpy(out, "NaN", 4); return 3; }
    if (n == 0) { out[0] = '0'; out[1] = 0; return 1; }
    if (n < 0) { *o++ = '-'; n = -n; }
    if (n == JS_INF) { memcpy(o, "Infinity", 9); return o - out + 8; }
    if (n < 9007199254740992.0 && n == js_floor(n)) {     /* целое; (4.7) больше 2^53 — общим путём: здесь 1e20 печаталось задом наперёд */
        char b[24]; int k = 0;
        unsigned long long u = (unsigned long long)n; do { b[k++] = '0' + u % 10; u /= 10; } while (u);
        while (k) *o++ = b[--k];
        *o = 0; return o - out;
    }
    char d[20]; int e = 0, p;
    for (p = 1; p <= 17; p++) {                            /* самое короткое, что читается обратно точно */
        digits_of(n, p, d, &e);
        char t[32]; int k = 0;
        t[k++] = d[0]; t[k++] = '.'; for (int i = 1; i < p; i++) t[k++] = d[i];
        t[k++] = 'e'; ksprintf(t + k, "%d", e);
        struct jstr tmp; (void)tmp;
        extern f64 js_parse_num(const char *s, int len, int *used);
        int used;
        if (js_parse_num(t, strlen(t), &used) == n) break;
    }
    if (p > 17) p = 17;
    while (p > 1 && d[p - 1] == '0') p--;
    if (e >= -6 && e < 21) {
        if (e < 0) { *o++ = '0'; *o++ = '.'; for (int i = -1; i > e; i--) *o++ = '0'; for (int i = 0; i < p; i++) *o++ = d[i]; }
        else {
            for (int i = 0; i <= e; i++) *o++ = i < p ? d[i] : '0';
            if (p > e + 1) { *o++ = '.'; for (int i = e + 1; i < p; i++) *o++ = d[i]; }
        }
    } else {
        *o++ = d[0];
        if (p > 1) { *o++ = '.'; for (int i = 1; i < p; i++) *o++ = d[i]; }
        *o++ = 'e'; *o++ = e < 0 ? '-' : '+';
        char b[8]; ksprintf(b, "%d", e < 0 ? -e : e);
        for (char *q = b; *q; q++) *o++ = *q;
    }
    *o = 0;
    return o - out;
}
struct jstr *js_num_str(f64 n)
{
    char b[40];
    int i = (int)n;
    if (i == n && i >= 0 && i < 10) { b[0] = '0' + i; b[1] = 0; return js_atom_c(b); }
    int k = js_snprintf_num(b, n);
    return js_str_new(b, k);
}

f64 js_parse_num(const char *s, int len, int *used)       /* десятичное число с начала; used — сколько букв */
{
    int i = 0, neg = 0;
    if (i < len && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
    if (len - i >= 8 && !memcmp(s + i, "Infinity", 8)) { *used = i + 8; return neg ? -JS_INF : JS_INF; }
    ld m = 0; int any = 0, e = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') { m = m * 10 + (s[i] - '0'); i++; any = 1; }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && s[i] >= '0' && s[i] <= '9') { m = m * 10 + (s[i] - '0'); e--; i++; any = 1; }
    }
    if (!any) { *used = 0; return JS_NAN; }
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        int j = i + 1, en = 0, x = 0, ok = 0;
        if (j < len && (s[j] == '+' || s[j] == '-')) { en = s[j] == '-'; j++; }
        while (j < len && s[j] >= '0' && s[j] <= '9') { if (x < 10000) x = x * 10 + s[j] - '0'; j++; ok = 1; }
        if (ok) { e += en ? -x : x; i = j; }
    }
    *used = i;
    static const ld p10[] = { 1e1L, 1e2L, 1e4L, 1e8L, 1e16L, 1e32L, 1e64L, 1e128L, 1e256L, 1e512L, 1e1024L, 1e2048L };
    int ae = e < 0 ? -e : e;
    ld sc = 1;
    for (int k = 0; k < 12 && ae; k++, ae >>= 1) if (ae & 1) sc *= p10[k];
    m = e < 0 ? m / sc : m * sc;
    f64 r = (f64)m;
    return neg ? -r : r;
}
f64 js_str_num(struct jstr *s)
{
    const char *p = s->d; int n = s->len;
    while (n && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) { p++; n--; }
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\n' || p[n - 1] == '\r')) n--;
    if (!n) return 0;
    if (n > 2 && p[0] == '0' && (p[1] | 32) >= 'b' && ((p[1] | 32) == 'x' || (p[1] | 32) == 'o' || (p[1] | 32) == 'b')) {
        int base = (p[1] | 32) == 'x' ? 16 : (p[1] | 32) == 'o' ? 8 : 2;
        f64 v = 0;
        for (int i = 2; i < n; i++) {
            int c = p[i], d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 99;
            if (d >= base) return JS_NAN;
            v = v * base + d;
        }
        return v;
    }
    int used;
    f64 r = js_parse_num(p, n, &used);
    return used == n ? r : JS_NAN;
}
#ifdef JS_HOST
void js_dbg_who(void *t)                                 /* отладка: кто в куче хранит указатель t */
{
    for (u8 *p = HB; p < hp; p += ((struct gch *)p)->size) {
        struct gch *g = (struct gch *)p;
        if (!g->size) { printf("zero size at %p\n", (void *)p); return; }
        for (unsigned long *w = (unsigned long *)(g + 1); (u8 *)w < p + g->size; w++)
            if (*w == (unsigned long)t) printf("ref in block %p kind %d size %u cls %d at +%ld mark %d\n", (void *)g, g->kind, g->size, g->kind == G_OBJ ? ((struct jobj *)g)->cls : -1, (long)((u8 *)w - p), g->mark);
    }
}
#endif
unsigned long js_ast_used(void) { return (unsigned long)(ast_p - (u8 *)JS_AST_BASE); }
unsigned long js_heap_top(void) { return (unsigned long)(hp - HB); }
#ifdef JS_HOST
int js_dbg_natoms(void) { return natoms; }
#endif
