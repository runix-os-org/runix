/* Runix JS (4.0): ArrayBuffer, типизированные массивы (Uint8Array и др.),
   DataView, TextEncoder / TextDecoder. Байты лежат в куче JS одним
   куском (G_BYTES — сборщик не ищет в нём указатели). */
#include "js.h"

#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data

enum { K_I8, K_U8, K_U8C, K_I16, K_U16, K_I32, K_U32, K_F32, K_F64, K_N };
static const char *knames[K_N] = { "Int8Array", "Uint8Array", "Uint8ClampedArray", "Int16Array", "Uint16Array",
                                   "Int32Array", "Uint32Array", "Float32Array", "Float64Array" };
static const u8 ksize[K_N] = { 1, 1, 1, 2, 2, 4, 4, 4, 8 };
static struct jobj *P_ABuf, *P_TA[K_N], *P_TAbase, *P_DView, *C_TAc[K_N];
static struct jstr *A_byteLength, *A_byteOffset, *A_buffer;

/* ---------- ArrayBuffer ---------- */
static struct jobj *abuf_new(u32 len)
{
    if (len > 0x10000000u) js_throw_err("RangeError", "Array buffer allocation failed");
    u8 *raw = js_alloc(sizeof(struct gch) + (len ? len : 1), G_BYTES);
    volatile u8 *keep = raw;                              /* на стеке: сборщик видит */
    struct jobj *b = js_obj_new(P_ABuf, C_ABUF);
    b->x.ta.raw = (void *)keep; b->x.ta.len = len;
    memset(raw + sizeof(struct gch), 0, len);
    return b;
}
static u8 *abuf_data(struct jobj *b) { return (u8 *)b->x.ta.raw + sizeof(struct gch); }

/* ---------- элементы ---------- */
static u8 *ta_ptr(struct jobj *t, u32 i) { return abuf_data(t->x.ta.buf) + t->x.ta.off + i * ksize[t->x.ta.kind]; }
jv js_ta_get(struct jobj *t, u32 i)
{
    if (i >= t->x.ta.len) return js_undef;
    u8 *p = ta_ptr(t, i);
    switch (t->x.ta.kind) {
    case K_I8: return jnum(*(signed char *)p);
    case K_U8: case K_U8C: return jnum(*p);
    case K_I16: { short v; memcpy(&v, p, 2); return jnum(v); }
    case K_U16: { u16 v; memcpy(&v, p, 2); return jnum(v); }
    case K_I32: { i32 v; memcpy(&v, p, 4); return jnum(v); }
    case K_U32: { u32 v; memcpy(&v, p, 4); return jnum(v); }
    case K_F32: { float v; memcpy(&v, p, 4); return jnum(v); }
    default: { f64 v; memcpy(&v, p, 8); return jnum(v); }
    }
}
static u32 to_u32(f64 d)                                  /* как ToUint32: по модулю 2^32 */
{
    if (d != d || d == 1.0 / 0.0 || d == -1.0 / 0.0) return 0;
    d = d < 0 ? -js_floor(-d) : js_floor(d);
    f64 m = d - 4294967296.0 * js_floor(d / 4294967296.0);
    return (u32)m;
}
void js_ta_set(struct jobj *t, u32 i, jv v)
{
    if (i >= t->x.ta.len) return;
    f64 d = js_tonum(v);
    u8 *p = ta_ptr(t, i);
    switch (t->x.ta.kind) {
    case K_I8: case K_U8: *p = (u8)to_u32(d); break;
    case K_U8C: *p = d != d || d <= 0 ? 0 : d >= 255 ? 255 : (u8)(d + 0.5 - ((d - (int)d) == 0.5 && !((int)d & 1))); break;
    case K_I16: case K_U16: { u16 x = (u16)to_u32(d); memcpy(p, &x, 2); break; }
    case K_I32: case K_U32: { u32 x = to_u32(d); memcpy(p, &x, 4); break; }
    case K_F32: { float x = (float)d; memcpy(p, &x, 4); break; }
    default: memcpy(p, &d, 8);
    }
}
int js_ta_len(struct jobj *t) { return (int)t->x.ta.len; }
/* (4.4) байты ArrayBuffer / типизированного массива / DataView (для MSE): длина или -1 */
int js_bytes_of(jv v, const u8 **p)
{
    if (v.t != JO) return -1;
    struct jobj *o = v.u.o;
    if (o->cls == C_ABUF) { *p = abuf_data(o); return (int)o->x.ta.len; }
    if (o->cls == C_TA) { *p = ta_ptr(o, 0); return (int)(o->x.ta.len * ksize[o->x.ta.kind]); }
    if (o->cls == C_DV) { *p = abuf_data(o->x.ta.buf) + o->x.ta.off; return (int)o->x.ta.len; }
    return -1;
}

static struct jobj *ta_make(int kind, struct jobj *buf, u32 off, u32 len)
{
    volatile struct jobj *keep = buf;
    struct jobj *t = js_obj_new(P_TA[kind], C_TA);
    t->x.ta.buf = (struct jobj *)keep; t->x.ta.off = off; t->x.ta.len = len; t->x.ta.kind = kind;
    return t;
}
static struct jobj *ta_new(int kind, u32 len) { return ta_make(kind, abuf_new(len * ksize[kind]), 0, len); }
struct jobj *js_u8_new(const u8 *d, u32 len)            /* для fetch().arrayBuffer() и др. */
{
    struct jobj *t = ta_new(K_U8, len);
    if (d && len) memcpy(ta_ptr(t, 0), d, len);
    return t;
}
static struct jobj *ta_this(jv self)
{
    if (self.t == JO && self.u.o->cls == C_TA) return self.u.o;
    js_throw_err("TypeError", "this is not a typed array");
}

/* new Uint8Array(длина | массив | буфер, смещение, длина) */
NATIVE(ta_ctor)
{
    (void)self;
    int kind = (int)data.u.n;
    jv x = ARG(0);
    if (x.t == JO && x.u.o->cls == C_ABUF) {
        u32 blen = x.u.o->x.ta.len, off = n > 1 ? (u32)js_toint(a[1]) : 0;
        if (off % ksize[kind] || off > blen) js_throw_err("RangeError", "start offset should be a multiple of the element size");
        u32 len = n > 2 && a[2].t != JU ? (u32)js_toint(a[2]) : (blen - off) / ksize[kind];
        if (len > (blen - off) / ksize[kind])            /* (4.6) умножение переполнялось: 0x40000000 * 4 = 0 — массив на всю память */
            js_throw_err("RangeError", "Invalid typed array length");
        return jobjv(ta_make(kind, x.u.o, off, len));
    }
    if (x.t == JO) {                                       /* массив, другой типизированный, итерируемое */
        struct jobj *src = x.u.o;
        if (src->cls == C_TA) {
            struct jobj *t = ta_new(kind, src->x.ta.len);
            for (u32 i = 0; i < src->x.ta.len; i++) js_ta_set(t, i, js_ta_get(src, i));
            return jobjv(t);
        }
        int cnt; jv l = js_iter_list(x, &cnt);
        struct jobj *arr = l.u.o;
        struct jobj *t = ta_new(kind, arr->alen);
        for (int i = 0; i < arr->alen; i++) js_ta_set(t, i, arr->a[i]);
        return jobjv(t);
    }
    f64 d = x.t == JU ? 0 : js_tonum(x);
    if (d < 0 || d != d || d > 0x10000000) js_throw_err("RangeError", "Invalid typed array length");
    return jobjv(ta_new(kind, (u32)d));
}
NATIVE(abuf_ctor) { UNUSED; f64 d = js_tonum(ARG(0)); if (d < 0 || d != d) d = 0; return jobjv(abuf_new((u32)d)); }
NATIVE(abuf_isview) { UNUSED; jv x = ARG(0); return jbool(x.t == JO && (x.u.o->cls == C_TA || x.u.o->cls == C_DV)); }
NATIVE(abuf_slice)
{
    UNUSED;
    if (self.t != JO || self.u.o->cls != C_ABUF) js_throw_err("TypeError", "not an ArrayBuffer");
    int len = (int)self.u.o->x.ta.len;
    int s = n > 0 ? js_toint(a[0]) : 0, e = n > 1 && a[1].t != JU ? js_toint(a[1]) : len;
    if (s < 0) s += len; if (e < 0) e += len;
    if (s < 0) s = 0; if (e > len) e = len; if (e < s) e = s;
    struct jobj *b = abuf_new(e - s);
    memcpy(abuf_data(b), abuf_data(self.u.o) + s, e - s);
    return jobjv(b);
}
NATIVE(abuf_bytelen) { UNUSED; return self.t == JO && self.u.o->cls == C_ABUF ? jnum(self.u.o->x.ta.len) : jnum(0); }

NATIVE(ta_length) { UNUSED; return self.t == JO && self.u.o->cls == C_TA ? jnum(self.u.o->x.ta.len) : jnum(0); }
NATIVE(ta_bytelen) { UNUSED; return self.t == JO && self.u.o->cls == C_TA ? jnum(self.u.o->x.ta.len * ksize[self.u.o->x.ta.kind]) : (self.t == JO && self.u.o->cls == C_DV ? jnum(self.u.o->x.ta.len) : jnum(0)); }
NATIVE(ta_byteoff) { UNUSED; return self.t == JO && (self.u.o->cls == C_TA || self.u.o->cls == C_DV) ? jnum(self.u.o->x.ta.off) : jnum(0); }
NATIVE(ta_buffer) { UNUSED; return self.t == JO && (self.u.o->cls == C_TA || self.u.o->cls == C_DV) ? jobjv(self.u.o->x.ta.buf) : js_undef; }

static void range(int len, jv *a, int n, int *s, int *e)
{
    *s = n > 0 && a[0].t != JU ? js_toint(a[0]) : 0;
    *e = n > 1 && a[1].t != JU ? js_toint(a[1]) : len;
    if (*s < 0) *s += len; if (*e < 0) *e += len;
    if (*s < 0) *s = 0; if (*e > len) *e = len; if (*s > len) *s = len; if (*e < *s) *e = *s;
}
NATIVE(ta_subarray)
{
    (void)data; struct jobj *t = ta_this(self); int s, e;
    range((int)t->x.ta.len, a, n, &s, &e);
    return jobjv(ta_make(t->x.ta.kind, t->x.ta.buf, t->x.ta.off + s * ksize[t->x.ta.kind], e - s));
}
NATIVE(ta_slice)
{
    (void)data; struct jobj *t = ta_this(self); int s, e;
    range((int)t->x.ta.len, a, n, &s, &e);
    struct jobj *r = ta_new(t->x.ta.kind, e - s);
    if (e > s) memcpy(ta_ptr(r, 0), ta_ptr(t, s), (e - s) * ksize[t->x.ta.kind]);
    return jobjv(r);
}
NATIVE(ta_set)
{
    (void)data; struct jobj *t = ta_this(self);
    int off = n > 1 ? js_toint(a[1]) : 0;
    jv x = ARG(0);
    if (x.t != JO) return js_undef;
    if (x.u.o->cls == C_TA) {
        struct jobj *s = x.u.o;
        if (off < 0 || off + s->x.ta.len > t->x.ta.len) js_throw_err("RangeError", "offset is out of bounds");
        if (s->x.ta.kind == t->x.ta.kind) memmove(ta_ptr(t, off), ta_ptr(s, 0), s->x.ta.len * ksize[s->x.ta.kind]);
        else for (u32 i = 0; i < s->x.ta.len; i++) js_ta_set(t, off + i, js_ta_get(s, i));
        return js_undef;
    }
    int cnt; jv l = js_iter_list(x, &cnt);
    if (off < 0 || off + l.u.o->alen > (int)t->x.ta.len) js_throw_err("RangeError", "offset is out of bounds");
    for (int i = 0; i < l.u.o->alen; i++) js_ta_set(t, off + i, l.u.o->a[i]);
    return js_undef;
}
NATIVE(ta_fill)
{
    (void)data; struct jobj *t = ta_this(self); int s, e;
    range((int)t->x.ta.len, a + 1, n > 0 ? n - 1 : 0, &s, &e);
    for (int i = s; i < e; i++) js_ta_set(t, i, ARG(0));
    return self;
}
NATIVE(ta_indexof)
{
    struct jobj *t = ta_this(self); int last = (int)data.u.n;
    f64 v = js_tonum(ARG(0)); int len = (int)t->x.ta.len;
    if (last == 2) { for (int i = 0; i < len; i++) if (js_tonum(js_ta_get(t, i)) == v) return js_true; return js_false; }
    if (last) { for (int i = len - 1; i >= 0; i--) if (js_tonum(js_ta_get(t, i)) == v) return jnum(i); return jnum(-1); }
    int from = n > 1 ? js_toint(a[1]) : 0; if (from < 0) from += len; if (from < 0) from = 0;
    for (int i = from; i < len; i++) if (js_tonum(js_ta_get(t, i)) == v) return jnum(i);
    return jnum(-1);
}
NATIVE(ta_reverse)
{
    (void)a; (void)n; (void)data; struct jobj *t = ta_this(self);
    for (int i = 0, j = (int)t->x.ta.len - 1; i < j; i++, j--) { jv x = js_ta_get(t, i); js_ta_set(t, i, js_ta_get(t, j)); js_ta_set(t, j, x); }
    return self;
}
NATIVE(ta_copywithin)
{
    (void)data; struct jobj *t = ta_this(self); int len = (int)t->x.ta.len;
    int tg = js_toint(ARG(0)); if (tg < 0) tg += len; if (tg < 0) tg = 0;
    int s, e; range(len, a + 1, n > 0 ? n - 1 : 0, &s, &e);
    int cnt = e - s; if (tg + cnt > len) cnt = len - tg;
    if (cnt > 0) memmove(ta_ptr(t, tg), ta_ptr(t, s), cnt * ksize[t->x.ta.kind]);
    return self;
}
/* остальное (join, forEach, map, ...) — через обычный массив */
static jv to_arr(struct jobj *t)
{
    struct jobj *r = js_arr_new((int)t->x.ta.len);
    for (u32 i = 0; i < t->x.ta.len; i++) r->a[r->alen++] = js_ta_get(t, i);
    return jobjv(r);
}
NATIVE(ta_via_array)                                       /* data: имя метода Array.prototype; map/filter/sort/... — снова в тот же тип */
{
    struct jobj *t = ta_this(self);
    jv arr = to_arr(t);
    struct jstr *m = data.u.s;
    jv f = js_get(arr, m);
    jv r = js_call(f, arr, a, n);
    int back = !strcmp(m->d, "map") || !strcmp(m->d, "filter") || !strcmp(m->d, "sort") || !strcmp(m->d, "toSorted") || !strcmp(m->d, "toReversed") || !strcmp(m->d, "with");
    if (!strcmp(m->d, "sort")) {                          /* sort — на месте */
        if (r.t != JO || r.u.o->cls != C_ARR) return self;   /* (4.6) Array.prototype.sort могли подменить */
        for (u32 i = 0; i < t->x.ta.len && i < (u32)r.u.o->alen; i++) js_ta_set(t, i, r.u.o->a[i]);
        return self;
    }
    if (back && r.t == JO && r.u.o->cls == C_ARR) {
        struct jobj *o = ta_new(t->x.ta.kind, r.u.o->alen);
        for (int i = 0; i < r.u.o->alen; i++) js_ta_set(o, i, r.u.o->a[i]);
        return jobjv(o);
    }
    return r;
}
NATIVE(ta_from)                                            /* Uint8Array.from(x, map) / .of(...) */
{
    (void)self;
    int kind = (int)js_tonum(js_get_c(data, "k")), of = js_truthy(js_get_c(data, "of"));
    struct jobj *t;
    if (of) { t = ta_new(kind, n); for (int i = 0; i < n; i++) js_ta_set(t, i, a[i]); return jobjv(t); }
    int cnt; jv l = js_iter_list(ARG(0).t == JO && ARG(0).u.o->cls == C_TA ? to_arr(ARG(0).u.o) : ARG(0), &cnt);
    t = ta_new(kind, l.u.o->alen);
    jv mf = ARG(1);
    for (int i = 0; i < l.u.o->alen; i++) {
        jv v = l.u.o->a[i];
        if (js_callable(mf)) { jv ar[2] = { v, jnum(i) }; v = js_call(mf, ARG(2), ar, 2); }
        js_ta_set(t, i, v);
    }
    return jobjv(t);
}

/* ---------- DataView ---------- */
NATIVE(dv_ctor)
{
    UNUSED;
    jv b = ARG(0);
    if (b.t != JO || b.u.o->cls != C_ABUF) js_throw_err("TypeError", "First argument to DataView constructor must be an ArrayBuffer");
    u32 blen = b.u.o->x.ta.len, off = n > 1 ? (u32)js_toint(a[1]) : 0;
    u32 len = n > 2 && a[2].t != JU ? (u32)js_toint(a[2]) : blen - off;
    if (off > blen || len > blen - off) js_throw_err("RangeError", "Start offset is outside the bounds of the buffer");
    volatile struct jobj *keep = b.u.o;
    struct jobj *d = js_obj_new(P_DView, C_DV);
    d->x.ta.buf = (struct jobj *)keep; d->x.ta.off = off; d->x.ta.len = len;
    return jobjv(d);
}
NATIVE(dv_get)                                             /* data: размер*16 + вид (0 int, 1 uint, 2 float) */
{
    if (self.t != JO || self.u.o->cls != C_DV) js_throw_err("TypeError", "not a DataView");
    struct jobj *d = self.u.o;
    int code = (int)data.u.n, sz = code >> 4, kind = code & 15;
    int at = js_toint(ARG(0)), le = n > 1 && js_truthy(a[1]);
    if (at < 0 || (u32)sz > d->x.ta.len || (u32)at > d->x.ta.len - sz) js_throw_err("RangeError", "Offset is outside the bounds of the DataView");
    u8 *p = abuf_data(d->x.ta.buf) + d->x.ta.off + at, b[8];
    for (int i = 0; i < sz; i++) b[i] = le ? p[i] : p[sz - 1 - i];   /* в b — младший байт первым */
    u64 v = 0; for (int i = sz - 1; i >= 0; i--) v = v << 8 | b[i];
    if (kind == 2) { if (sz == 4) { u32 x = (u32)v; float f; memcpy(&f, &x, 4); return jnum(f); } f64 f; memcpy(&f, &v, 8); return jnum(f); }
    if (kind == 0) { if (sz == 1) return jnum((signed char)v); if (sz == 2) return jnum((short)v); return jnum((i32)v); }
    return jnum((f64)v);
}
NATIVE(dv_set)
{
    if (self.t != JO || self.u.o->cls != C_DV) js_throw_err("TypeError", "not a DataView");
    struct jobj *d = self.u.o;
    int code = (int)data.u.n, sz = code >> 4, kind = code & 15;
    int at = js_toint(ARG(0)), le = n > 2 && js_truthy(a[2]);
    if (at < 0 || (u32)sz > d->x.ta.len || (u32)at > d->x.ta.len - sz) js_throw_err("RangeError", "Offset is outside the bounds of the DataView");
    f64 x = js_tonum(ARG(1));
    u64 v;
    if (kind == 2) { if (sz == 4) { float f = (float)x; u32 u; memcpy(&u, &f, 4); v = u; } else memcpy(&v, &x, 8); }
    else v = to_u32(x);
    u8 *p = abuf_data(d->x.ta.buf) + d->x.ta.off + at;
    for (int i = 0; i < sz; i++) { u8 byte = (u8)(v >> (8 * i)); if (le) p[i] = byte; else p[sz - 1 - i] = byte; }
    return js_undef;
}

/* ---------- TextEncoder / TextDecoder (UTF-8) ---------- */
NATIVE(te_ctor) { UNUSED; struct jobj *o = js_obj_new((struct jobj *)data.u.o, C_OBJ); js_def_c(o, "encoding", jstrv(js_atom_c("utf-8")), 0); return jobjv(o); }
NATIVE(te_encode) { UNUSED; struct jstr *s = js_tostr(ARG(0).t == JU ? jstrv(js_atom_c("")) : ARG(0)); return jobjv(js_u8_new((const u8 *)s->d, s->len)); }
NATIVE(td_decode)
{
    UNUSED;
    jv x = ARG(0);
    if (x.t != JO) return jstrv(js_atom_c(""));
    struct jobj *o = x.u.o;
    if (o->cls == C_ABUF) return jstrv(js_str_new((const char *)abuf_data(o), (int)o->x.ta.len));
    if (o->cls == C_DV) return jstrv(js_str_new((const char *)abuf_data(o->x.ta.buf) + o->x.ta.off, (int)o->x.ta.len));
    if (o->cls == C_TA) {
        if (ksize[o->x.ta.kind] == 1) return jstrv(js_str_new((const char *)ta_ptr(o, 0), (int)o->x.ta.len));
        u32 bytes = o->x.ta.len * ksize[o->x.ta.kind];
        return jstrv(js_str_new((const char *)ta_ptr(o, 0), (int)bytes));
    }
    return jstrv(js_atom_c(""));
}

/* сборщик мусора */
void js_ta_scan(struct jobj *o, void (*mw)(unsigned long))
{
    if (o->cls == C_ABUF) { if (o->x.ta.raw) mw((unsigned long)o->x.ta.raw); }
    else if (o->x.ta.buf) mw((unsigned long)o->x.ta.buf);
}
void js_ta_mark(void (*mv)(jv))
{
    if (!P_ABuf) return;
    mv(jobjv(P_ABuf)); mv(jobjv(P_TAbase)); mv(jobjv(P_DView));
    for (int k = 0; k < K_N; k++) { mv(jobjv(P_TA[k])); mv(jobjv(C_TAc[k])); }
}

static void getter(struct jobj *o, const char *name, jnative f)
{
    js_def_c(o, name, jobjv(js_fn_native(name, f, 0, js_undef)), P_HIDE | P_GET);
}
void js_ta_init(void)
{
    A_byteLength = js_atom_c("byteLength"); A_byteOffset = js_atom_c("byteOffset"); A_buffer = js_atom_c("buffer");
    struct jobj *G = js_global;
    P_ABuf = js_obj_new(P_Object, C_OBJ);
    struct jobj *AB = js_fn_native("ArrayBuffer", abuf_ctor, 1, js_undef);
    js_def_c(AB, "prototype", jobjv(P_ABuf), P_HIDE); js_def_c(P_ABuf, "constructor", jobjv(AB), P_HIDE);
    js_def_c(G, "ArrayBuffer", jobjv(AB), P_HIDE);
    js_method(AB, "isView", abuf_isview, 1);
    js_method(P_ABuf, "slice", abuf_slice, 2);
    getter(P_ABuf, "byteLength", abuf_bytelen);
    js_def_c(G, "SharedArrayBuffer", jobjv(AB), P_HIDE);

    P_TAbase = js_obj_new(P_Object, C_OBJ);
    getter(P_TAbase, "length", ta_length); getter(P_TAbase, "byteLength", ta_bytelen);
    getter(P_TAbase, "byteOffset", ta_byteoff); getter(P_TAbase, "buffer", ta_buffer);
    js_method(P_TAbase, "subarray", ta_subarray, 2); js_method(P_TAbase, "slice", ta_slice, 2);
    js_method(P_TAbase, "set", ta_set, 2); js_method(P_TAbase, "fill", ta_fill, 1);
    js_def_c(P_TAbase, "indexOf", jobjv(js_fn_native("indexOf", ta_indexof, 1, jnum(0))), P_HIDE);
    js_def_c(P_TAbase, "lastIndexOf", jobjv(js_fn_native("lastIndexOf", ta_indexof, 1, jnum(1))), P_HIDE);
    js_def_c(P_TAbase, "includes", jobjv(js_fn_native("includes", ta_indexof, 1, jnum(2))), P_HIDE);
    js_method(P_TAbase, "reverse", ta_reverse, 0); js_method(P_TAbase, "copyWithin", ta_copywithin, 2);
    static const char *via[] = { "join", "forEach", "map", "filter", "reduce", "reduceRight", "some", "every", "find", "findIndex",
        "findLast", "findLastIndex", "sort", "toString", "toLocaleString", "keys", "values", "entries", "at", "toSorted", "toReversed", "with", 0 };
    for (int i = 0; via[i]; i++)
        js_def_c(P_TAbase, via[i], jobjv(js_fn_native(via[i], ta_via_array, 1, jstrv(js_atom_c(via[i])))), P_HIDE);
    js_def_c(P_TAbase, "%iter", jobjv(js_fn_native("values", ta_via_array, 0, jstrv(js_atom_c("values")))), P_HIDE);

    for (int k = 0; k < K_N; k++) {
        P_TA[k] = js_obj_new(P_TAbase, C_OBJ);
        struct jobj *c = js_fn_native(knames[k], ta_ctor, 1, jnum(k));
        C_TAc[k] = c;
        js_def_c(c, "prototype", jobjv(P_TA[k]), P_HIDE); js_def_c(P_TA[k], "constructor", jobjv(c), P_HIDE);
        js_def_c(c, "BYTES_PER_ELEMENT", jnum(ksize[k]), P_HIDE); js_def_c(P_TA[k], "BYTES_PER_ELEMENT", jnum(ksize[k]), P_HIDE);
        js_def_c(P_TA[k], "%tag", jstrv(js_atom_c(knames[k])), P_HIDE);
        for (int of = 0; of < 2; of++) {
            struct jobj *d = js_obj_new(P_Object, C_OBJ);
            js_def_c(d, "k", jnum(k), 0); js_def_c(d, "of", of ? js_true : js_false, 0);
            js_def_c(c, of ? "of" : "from", jobjv(js_fn_native(of ? "of" : "from", ta_from, 1, jobjv(d))), P_HIDE);
        }
        js_def_c(G, knames[k], jobjv(c), P_HIDE);
    }

    P_DView = js_obj_new(P_Object, C_OBJ);
    struct jobj *DV = js_fn_native("DataView", dv_ctor, 1, js_undef);
    js_def_c(DV, "prototype", jobjv(P_DView), P_HIDE); js_def_c(P_DView, "constructor", jobjv(DV), P_HIDE);
    js_def_c(G, "DataView", jobjv(DV), P_HIDE);
    getter(P_DView, "byteLength", ta_bytelen); getter(P_DView, "byteOffset", ta_byteoff); getter(P_DView, "buffer", ta_buffer);
    static const struct { const char *n; int code; } dv[] = {
        { "Int8", 0x10 }, { "Uint8", 0x11 }, { "Int16", 0x20 }, { "Uint16", 0x21 }, { "Int32", 0x40 }, { "Uint32", 0x41 },
        { "Float32", 0x42 }, { "Float64", 0x82 }, { 0, 0 } };
    for (int i = 0; dv[i].n; i++) {
        char nm[24];
        ksprintf(nm, "get%s", dv[i].n); js_def_c(P_DView, nm, jobjv(js_fn_native("get", dv_get, 1, jnum(dv[i].code))), P_HIDE);
        ksprintf(nm, "set%s", dv[i].n); js_def_c(P_DView, nm, jobjv(js_fn_native("set", dv_set, 2, jnum(dv[i].code))), P_HIDE);
    }

    struct jobj *PE = js_obj_new(P_Object, C_OBJ), *PD = js_obj_new(P_Object, C_OBJ);
    js_method(PE, "encode", te_encode, 1); js_method(PD, "decode", td_decode, 1);
    struct jobj *TE = js_fn_native("TextEncoder", te_ctor, 0, jobjv(PE)), *TD = js_fn_native("TextDecoder", te_ctor, 0, jobjv(PD));
    js_def_c(TE, "prototype", jobjv(PE), P_HIDE); js_def_c(TD, "prototype", jobjv(PD), P_HIDE);
    js_def_c(G, "TextEncoder", jobjv(TE), P_HIDE); js_def_c(G, "TextDecoder", jobjv(TD), P_HIDE);
}
