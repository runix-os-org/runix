/* ============================================================
   aml.c — (4.4) маленький интерпретатор ACPI (язык AML).

   На настоящем ноутбуке заряд батареи, зарядка и клавиши Fn
   (яркость) описаны не в регистрах, а ПРОГРАММОЙ в таблицах
   ACPI (DSDT/SSDT), которую написал производитель. Её надо
   выполнить:
     _BST  — состояние батареи: { заряжается?, ток, осталось, вольты }
     _BIF / _BIX — сведения: полная ёмкость и т.д.
     _Qxx  — "событие" контроллера EC (нажали Fn+яркость...),
             внутри — Notify(экран, 0x86/0x87) = ярче/темнее.
   Здесь — только то, что для этого нужно: методы, переменные,
   поля в памяти / портах / PCI / EC, If/While, арифметика,
   пакеты. Пространство имён не строим (памяти мало): нужное
   имя каждый раз ищем, проходя таблицы (это быстро — ~1 мс).

   Команда  acpi  — что нашлось; acpi call \_SB.BAT0._BST — выполнить.
   ============================================================ */
#include "../runix.h"
/* (живёт в модуле /sys/ath.bin: ядру тесно; ядро зовёт через ath_call 2/3/4 — wifi.c) */

int acpi_table_count(void);
const u8 *acpi_table_get(int i);
const u8 *acpi_dsdt(void);

/* ---------- таблицы с программой: DSDT и все SSDT ---------- */
#define MAXT 12
static const u8 *tb[MAXT]; static u32 tl[MAXT]; static int ntb = -1;
static void tables(void)
{
    if (ntb >= 0) return;
    ntb = 0;
    const u8 *d = acpi_dsdt();
    if (d) { tb[ntb] = d + 36; tl[ntb++] = *(const u32 *)(d + 4) - 36; }
    for (int i = 0; i < acpi_table_count() && ntb < MAXT; i++) {
        const u8 *t = acpi_table_get(i);
        if (t && !memcmp(t, "SSDT", 4)) { tb[ntb] = t + 36; tl[ntb++] = *(const u32 *)(t + 4) - 36; }
    }
}

/* ---------- значения ---------- */
enum { V_INT, V_STR, V_BUF, V_PKG, V_REF, V_OBJ, V_BF = 40 };   /* BF: поле внутри буфера (CreateDWordField): s — байт, n — бит */
struct val { u8 t; u32 n; u64 i; const u8 *s; };   /* PKG: i — номер в pool, n — элементов; REF: i — номер в pool */
/* (переменным ядра тесно) большие таблицы — в KBUF + 0x264000..0x274000 (64 КБ, свободно) */
#define AML_MEM (KBUF + 0x264000)
#define POOL 384
#define pool ((struct val *)AML_MEM)                               /* 384 x 24..32 = до 12 КБ */
static int pool_n;
#define sbuf ((u8 *)(AML_MEM + 0x3000))                            /* 2 КБ */
#define SBUF 2048
static int sbuf_n;
static int mem_ok(void) { return 1024 + BOOT_MEM_KB >= (KBUF + KBUF_SIZE) / 1024; }
/* 64-битное деление без libgcc (в 32-битном ядре его нет) */
static u64 udiv(u64 a, u64 b, u64 *rem)
{
    if (!b) { if (rem) *rem = 0; return 0; }
    if (!(a >> 32) && !(b >> 32)) { if (rem) *rem = (u32)a % (u32)b; return (u32)a / (u32)b; }
    u64 q = 0, r = 0;
    for (int k = 63; k >= 0; k--) { r = r << 1 | ((a >> k) & 1); if (r >= b) { r -= b; q |= 1ull << k; } }
    if (rem) *rem = r;
    return q;
}
static int err;                                     /* ошибка: метод не выполнить */
static const u8 *err_at;                            /* где споткнулись (для acpi call) */
#define FAIL(at) do { if (!err) err_at = (at); err = 1; } while (0)
static struct val vint(u64 x) { struct val v = { V_INT, 0, x, 0 }; return v; }
static u64 toint(struct val v)
{
    if (v.t == V_INT) return v.i;
    if ((v.t == V_BUF || v.t == V_STR) && v.s) { u64 x = 0; for (u32 k = 0; k < v.n && k < 8; k++) x |= (u64)v.s[k] << (8 * k); return x; }
    return 0;
}

/* ---------- пути ---------- */
struct path { u8 n; u32 s[16]; };
struct nstr { u8 root, up, n; u32 s[16]; };
static const u8 *ip;                                /* где читаем AML */
static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static int lead(u8 b) { return b == '\\' || b == '^' || b == '_' || (b >= 'A' && b <= 'Z') || b == 0x2E || b == 0x2F; }
static u32 pkglen(void)
{
    u8 b = *ip++; int n = b >> 6;
    if (!n) return b & 0x3F;
    u32 l = b & 0x0F;
    for (int k = 0; k < n; k++) l |= (u32)(*ip++) << (4 + 8 * k);
    return l;
}
static void nstring(struct nstr *ns)
{
    ns->root = ns->up = ns->n = 0;
    if (*ip == '\\') { ns->root = 1; ip++; } else while (*ip == '^') { ns->up++; ip++; }
    int c = 1;
    if (*ip == 0) { ip++; return; }
    if (*ip == 0x2E) { ip++; c = 2; } else if (*ip == 0x2F) { ip++; c = *ip++; }
    for (int k = 0; k < c; k++) { if (ns->n < 16) ns->s[ns->n++] = rd32(ip); ip += 4; }
}
static void resolve(const struct path *sc, const struct nstr *ns, struct path *o)
{
    o->n = 0;
    if (!ns->root) { *o = *sc; o->n = ns->up >= o->n ? 0 : o->n - ns->up; }
    for (int k = 0; k < ns->n && o->n < 16; k++) o->s[o->n++] = ns->s[k];
}
static int same(const struct path *a, const struct path *b) { return a->n == b->n && !memcmp(a->s, b->s, a->n * 4); }
static u32 seg(const char *s) { return rd32((const u8 *)s); }
static int parse_path(const char *t, struct path *o)        /* "\_SB.BAT0._BST" -> путь */
{
    o->n = 0;
    if (*t == '\\') t++;
    while (*t && o->n < 16) {
        char b[4] = { '_', '_', '_', '_' };
        for (int k = 0; k < 4 && *t && *t != '.'; k++) { char c = *t++; b[k] = c >= 'a' && c <= 'z' ? c - 32 : c; }
        while (*t && *t != '.') t++;
        if (*t == '.') t++;
        o->s[o->n++] = rd32((const u8 *)b);
    }
    return o->n;
}

/* ---------- объекты (находим проходом по таблицам) ---------- */
enum { O_NONE, O_METHOD, O_NAME, O_REGION, O_FIELD, O_IFIELD, O_DEVICE, O_SCOPE, O_MUTEX, O_OTHER };
struct obj {
    u8 type, flags, acc;
    const u8 *p, *end;              /* METHOD: тело; NAME: данные; REGION: после имени (тип, адрес, длина) */
    struct path path;               /* полное имя (и scope метода) */
    struct path a, b;               /* FIELD: регион; IFIELD: индекс и данные */
    u32 boff, blen;
};
static struct path want; static struct obj *res; static int found;
static int dry;                                     /* только пропустить, ничего не делать */
static struct path *devs; static int ndevs, maxdevs;   /* режим "собрать все устройства" */

/* (4.5) Ограничитель глубины: программа ACPI Acer 5315 вложена так глубоко, что 16 КБ стека задачи не хватало —
   портилась память соседней задачи (паника через минуты). Теперь ACPI идёт на стеке 128 КБ (wifi.c: ath_call),
   а если и он кончается — честная ошибка вместо порчи памяти. */
static unsigned long stk_lo;
#define LOW() ((unsigned long)__builtin_frame_address(0) < stk_lo)
static struct val eval(void *c);
static void aml_notify(u32 objseg, int value);
struct ctx { struct path sc; struct val arg[7], loc[8], ret; int done, brk; u32 ln_seg[12]; struct val ln_val[12]; int ln_n; };
static void dry_eval(const struct path *sc)
{
    struct ctx c; memset(&c, 0, sizeof(c)); c.sc = *sc;
    int d = dry; dry = 1; eval(&c); dry = d;
}
static void skip_term(const struct path *sc) { dry_eval(sc); }
static void hit(const struct path *pa, u8 type, const u8 *p, const u8 *end)
{
    if (devs && (type == O_DEVICE) && ndevs < maxdevs) devs[ndevs++] = *pa;
    if (found || !same(pa, &want)) return;
    found = 1; res->type = type; res->p = p; res->end = end; res->path = *pa;
}
static int nm_off = -1; static struct path nm_dev;      /* (4.5) acpi fan: напечатать имена полей EC в этом байте */
static void fieldlist(const u8 *end, const struct path *sc, u8 kind, const struct path *a, const struct path *b, u8 flags)
{
    u32 bit = 0; u8 acc = flags;
    while (ip < end && !found) {
        u8 c = *ip;
        if (c == 0) { ip++; bit += pkglen(); }
        else if (c == 1) { acc = (acc & 0xF0) | (ip[1] & 0x0F); ip += 3; }
        else if (c == 3) ip += 4;
        else if (c == 2) { ip++; if (*ip == 0x11) { const u8 *st = ++ip; ip = st + pkglen(); } else { struct nstr ns; nstring(&ns); } }
        else {
            struct path pa = *sc; u32 s = rd32(ip); ip += 4;
            u32 n = pkglen();
            if (pa.n < 16) pa.s[pa.n++] = s;
            if (nm_off >= 0 && kind == O_FIELD && same(sc, &nm_dev) && bit < (u32)nm_off * 8 + 8 && bit + n > (u32)nm_off * 8) {
                char sg[5]; memcpy(sg, &s, 4); sg[4] = 0; kprintf(" %s", sg); if (n < 8) kprintf(":%u", bit & 7);
            }
            if (same(&pa, &want)) {
                found = 1; res->type = kind; res->path = pa; res->a = *a; if (b) res->b = *b;
                res->boff = bit; res->blen = n; res->acc = acc;
            }
            bit += n;
        }
    }
}
static void walk(const u8 *end, const struct path *sc)
{
    if (LOW()) { ip = end; return; }
    while (ip < end && !found) {
        const u8 *st = ip; u8 op = *ip++;
        struct nstr ns; struct path pa;
        if (op == 0x10 || op == 0xA0 || op == 0xA1 || op == 0xA2) {           /* Scope / If / Else / While */
            u32 l = pkglen(); const u8 *e = st + 1 + l;
            if (op == 0x10) { nstring(&ns); resolve(sc, &ns, &pa); hit(&pa, O_SCOPE, ip, e); walk(e, &pa); }
            else { if (op != 0xA1) dry_eval(sc); walk(e, sc); }
            ip = e;
        } else if (op == 0x14) {                                               /* Method */
            u32 l = pkglen(); const u8 *e = st + 1 + l;
            nstring(&ns); resolve(sc, &ns, &pa); u8 fl = *ip++;
            hit(&pa, O_METHOD, ip, e); if (found && same(&pa, &want)) res->flags = fl;
            ip = e;
        } else if (op == 0x08) {                                               /* Name */
            nstring(&ns); resolve(sc, &ns, &pa); hit(&pa, O_NAME, ip, 0);
            if (!found) skip_term(sc);
        } else if (op == 0x06) { nstring(&ns); nstring(&ns); }                 /* Alias */
        else if (op == 0x15) { nstring(&ns); ip += 2; }                         /* External */
        else if (op == 0x5B) {
            u8 x = *ip++;
            if (x == 0x82 || x == 0x85 || x == 0x83 || x == 0x84) {            /* Device, ThermalZone, Processor, PowerRes */
                u32 l = pkglen(); const u8 *e = st + 2 + l;
                nstring(&ns); resolve(sc, &ns, &pa);
                if (x == 0x83) ip += 6; else if (x == 0x84) ip += 3;
                hit(&pa, x == 0x82 ? O_DEVICE : O_SCOPE, ip, e);
                walk(e, &pa); ip = e;
            } else if (x == 0x80) {                                            /* OperationRegion */
                nstring(&ns); resolve(sc, &ns, &pa); hit(&pa, O_REGION, ip, 0);
                ip++; dry_eval(sc); dry_eval(sc);
            } else if (x == 0x81 || x == 0x86 || x == 0x87) {                  /* Field, IndexField, BankField */
                u32 l = pkglen(); const u8 *e = st + 2 + l;
                struct nstr n1, n2; struct path a, b;
                nstring(&n1); resolve(sc, &n1, &a);
                if (x != 0x81) { nstring(&n2); resolve(sc, &n2, &b); }
                if (x == 0x87) dry_eval(sc);
                u8 fl = *ip++;
                fieldlist(e, sc, x == 0x86 ? O_IFIELD : x == 0x81 ? O_FIELD : O_OTHER, &a, x == 0x86 ? &b : 0, fl);
                ip = e;
            } else if (x == 0x01) { nstring(&ns); resolve(sc, &ns, &pa); hit(&pa, O_MUTEX, ip, 0); ip++; }
            else if (x == 0x02) { nstring(&ns); resolve(sc, &ns, &pa); hit(&pa, O_OTHER, ip, 0); }
            else { ip = st; skip_term(sc); }
        } else { ip = st; skip_term(sc); if (ip == st) ip++; }
    }
}
/* найти объект: имя из одного сегмента ищется и в родительских областях (правило ACPI) */
#define CACHE 48
#define cache ((struct obj *)(AML_MEM + 0x3800))                    /* 48 x ~220 = до 11 КБ */
static int cache_n;
static int find_abs(const struct path *pa, struct obj *o)
{
    for (int k = 0; k < cache_n; k++) if (same(&cache[k].path, pa)) { *o = cache[k]; return o->type != O_NONE; }
    tables();
    want = *pa; res = o; found = 0; memset(o, 0, sizeof(*o));
    const u8 *sip = ip; int sdry = dry;
    for (int t = 0; t < ntb && !found; t++) { struct path root = { 0 }; ip = tb[t]; dry = 1; walk(tb[t] + tl[t], &root); }
    ip = sip; dry = sdry;
    if (!found) { o->type = O_NONE; o->path = *pa; }
    if (cache_n < CACHE) cache[cache_n++] = *o; else cache[(pa->s[pa->n ? pa->n - 1 : 0]) % CACHE] = *o;
    return found;
}
static int lookup(const struct path *sc, const struct nstr *ns, struct obj *o)
{
    struct path pa;
    resolve(sc, ns, &pa);
    if (find_abs(&pa, o)) return 1;
    if (ns->root || ns->up || ns->n != 1) return 0;
    struct path s2 = *sc;
    while (s2.n) { s2.n--; struct path q = s2; q.s[q.n++] = ns->s[0]; if (find_abs(&q, o)) return 1; }
    return 0;
}

/* ---------- контроллер EC (порты 0x62/0x66) ---------- */
static int ec_wait(int obf)
{
    for (int k = 0; k < 50000; k++) { u8 st = inb(0x66); if (obf ? (st & 1) : !(st & 2)) return 1; inb(0x80); }
    return 0;
}
static int ec_rd(u8 a)
{
    if (!ec_wait(0)) return 0; outb(0x66, 0x80);
    if (!ec_wait(0)) return 0; outb(0x62, a);
    if (!ec_wait(1)) return 0; return inb(0x62);
}
static void ec_wr(u8 a, u8 v)
{
    if (!ec_wait(0)) return; outb(0x66, 0x81);
    if (!ec_wait(0)) return; outb(0x62, a);
    if (!ec_wait(0)) return; outb(0x62, v);
    ec_wait(0);
}

/* ---------- поля: чтение и запись ---------- */
static struct val call(const struct path *pa, struct val *args, int nargs);
static int region(const struct path *pa, u8 *space, u64 *base)
{
    struct obj o;
    if (!find_abs(pa, &o) || o.type != O_REGION) return 0;
    const u8 *sip = ip; ip = o.p; *space = *ip++;
    struct ctx c; memset(&c, 0, sizeof(c)); c.sc = o.path; c.sc.n--;
    *base = toint(eval(&c)); eval(&c);
    ip = sip;
    return 1;
}
static u64 unit_rw(u8 space, u64 addr, int w, int wr, u64 v, const struct path *rp)
{
    u64 r = 0;
    if (space == 3) {                                       /* EmbeddedControl: по байту */
        for (int k = 0; k < w; k++) { if (wr) ec_wr((u8)(addr + k), (u8)(v >> (8 * k))); else r |= (u64)ec_rd((u8)(addr + k)) << (8 * k); }
    } else if (space == 1) {                                /* SystemIO */
        u16 port = (u16)addr;
        if (w == 1) { if (wr) outb(port, (u8)v); else r = inb(port); }
        else if (w == 2) { if (wr) outw(port, (u16)v); else r = inw(port); }
        else { if (wr) outl(port, (u32)v); else r = inl(port); }
    } else if (space == 0) {                                /* SystemMemory */
        if (addr >= 0x100000000ull || addr < 0x1000) return 0;
        paging_map_4mb((u32)addr & ~0x3FFFFFu);
        volatile u8 *p = (volatile u8 *)(unsigned long)addr;
        if (w == 1) { if (wr) *p = (u8)v; else r = *p; }
        else if (w == 2) { if (wr) *(volatile u16 *)p = (u16)v; else r = *(volatile u16 *)p; }
        else { if (wr) *(volatile u32 *)p = (u32)v; else r = *(volatile u32 *)p; }
    } else if (space == 2) {                                /* PCI_Config: устройство — _ADR родителя */
        struct path dp = *rp; dp.n--; dp.s[dp.n++] = seg("_ADR");
        u32 adr = (u32)toint(call(&dp, 0, 0));
        u32 a = 0x80000000u | ((adr >> 16) & 31) << 11 | (adr & 7) << 8 | ((u32)addr & 0xFC);
        outl(0xCF8, a);
        u32 sh = ((u32)addr & 3) * 8, x = inl(0xCFC);
        if (wr) { u32 m = w == 4 ? 0xFFFFFFFFu : ((1u << (w * 8)) - 1) << sh; x = (x & ~m) | (((u32)v << sh) & m); outl(0xCF8, a); outl(0xCFC, x); }
        else r = (x >> sh) & (w == 4 ? 0xFFFFFFFFu : (1u << (w * 8)) - 1);
    }
    return r;
}
static int accw(u8 acc) { int t = acc & 0x0F; return t == 2 ? 2 : t == 3 ? 4 : t == 4 ? 4 : 1; }
static void field_write(struct obj *f, u64 v);
static u64 field_read(struct obj *f)
{
    int w = accw(f->acc); u64 r = 0;
    u8 space = 0; u64 base = 0;
    if (f->type == O_FIELD && !region(&f->a, &space, &base)) return 0;
    for (u32 b = f->boff & ~(u32)(w * 8 - 1); b < f->boff + f->blen && b < f->boff + 64; b += w * 8) {
        u64 u;
        if (f->type == O_IFIELD) {
            struct obj ix, dt;
            if (!find_abs(&f->a, &ix) || !find_abs(&f->b, &dt)) return 0;
            field_write(&ix, b / 8);
            u = field_read(&dt);
        } else u = unit_rw(space, base + b / 8, w, 0, 0, &f->a);
        int lo = (int)b - (int)f->boff;                     /* где эти биты в ответе */
        if (lo >= 0) r |= u << lo; else r |= u >> -lo;
    }
    return f->blen >= 64 ? r : r & ((1ull << f->blen) - 1);
}
static void field_write(struct obj *f, u64 v)
{
    int w = accw(f->acc);
    u8 space = 0; u64 base = 0;
    if (f->type == O_FIELD && !region(&f->a, &space, &base)) return;
    for (u32 b = f->boff & ~(u32)(w * 8 - 1); b < f->boff + f->blen && b < f->boff + 64; b += w * 8) {
        int lo = (int)b - (int)f->boff;
        u64 part = lo >= 0 ? v >> lo : v << -lo;
        u32 from = b < f->boff ? f->boff - b : 0, to = b + w * 8 > f->boff + f->blen ? f->boff + f->blen - b : (u32)w * 8;
        u64 mask = (to - from >= 64 ? ~0ull : ((1ull << (to - from)) - 1)) << from;
        if (f->type == O_IFIELD) {
            struct obj ix, dt;
            if (!find_abs(&f->a, &ix) || !find_abs(&f->b, &dt)) return;
            field_write(&ix, b / 8);
            u64 old = mask == ((1ull << (w * 8)) - 1) ? 0 : field_read(&dt);
            field_write(&dt, (old & ~mask) | (part & mask));
        } else {
            u64 old = mask == (w == 4 ? 0xFFFFFFFFull : (1ull << (w * 8)) - 1) ? 0 : unit_rw(space, base + b / 8, w, 0, 0, &f->a);
            if ((f->acc >> 5 & 3) == 1) old = ~0ull; else if ((f->acc >> 5 & 3) == 2) old = 0;
            unit_rw(space, base + b / 8, w, 1, (old & ~mask) | (part & mask), &f->a);
        }
    }
}

/* ---------- переменные Name(): своё значение после записи ---------- */
#define NV 48
static const u8 *nv_key[NV]; static struct val nv_val[NV]; static int nv_n;
static struct val *nv_get(const u8 *key) { for (int k = 0; k < nv_n; k++) if (nv_key[k] == key) return &nv_val[k]; return 0; }
static struct val *nv_put(const u8 *key, struct val v)
{
    struct val *p = nv_get(key);
    if (!p && nv_n < NV) { nv_key[nv_n] = key; p = &nv_val[nv_n++]; }
    if (p) *p = v;
    return p;
}

/* ---------- выполнение ---------- */
static struct val name_value(struct ctx *c, struct obj *o)
{
    if (o->type == O_NAME) {
        struct val *p = nv_get(o->p);
        if (p) return *p;
        const u8 *sip = ip; ip = o->p;
        struct ctx c2; memset(&c2, 0, sizeof(c2)); c2.sc = o->path; c2.sc.n--;
        struct val v = eval(&c2);
        ip = sip;
        if (v.t == V_PKG || v.t == V_BUF) nv_put(o->p, v);    /* пакет — изменяемый: запомнить */
        return v;
    }
    if (o->type == O_FIELD || o->type == O_IFIELD) return vint(field_read(o));
    if (o->type == O_METHOD) return call(&o->path, 0, 0);
    (void)c;
    struct val v = { V_OBJ, 0, 0, 0 }; return v;
}
/* куда записать (SuperName) */
enum { G_NONE, G_LOC, G_ARG, G_OBJ, G_REF, G_LN };
static int ln_find(struct ctx *c, const struct nstr *ns)
{
    if (ns->root || ns->up || ns->n != 1) return -1;
    for (int k = 0; k < c->ln_n; k++) if (c->ln_seg[k] == ns->s[0]) return k;
    return -1;
}
struct tgt { u8 k; int i; struct obj o; };
static void target(struct ctx *c, struct tgt *t)
{
    u8 op = *ip;
    t->k = G_NONE;
    if (op == 0x00) { ip++; return; }
    if (op >= 0x60 && op <= 0x67) { ip++; t->k = G_LOC; t->i = op - 0x60; return; }
    if (op >= 0x68 && op <= 0x6E) { ip++; t->k = G_ARG; t->i = op - 0x68; return; }
    if (op == 0x5B && ip[1] == 0x31) { ip += 2; return; }        /* Debug */
    if (lead(op)) {
        struct nstr ns; nstring(&ns);
        if (dry) return;
        int li = ln_find(c, &ns);
        if (li >= 0) { t->k = G_LN; t->i = li; return; }
        if (lookup(&c->sc, &ns, &t->o)) t->k = G_OBJ; else FAIL(ip - 4);
        return;
    }
    struct val r = eval(c);                                        /* Index(...) / DerefOf / RefOf */
    if (r.t == V_REF) { t->k = G_REF; t->i = (int)r.i; }
}
static struct val *refslot(struct ctx *c, struct val v)
{
    (void)c;
    if (v.t == V_REF && v.i < POOL) return &pool[v.i];
    return 0;
}
static struct val bf_read(const struct val *f)
{
    u64 x = 0;
    if (f->n == 1) return vint(*f->s >> f->i & 1);
    for (u32 k = 0; k < f->n / 8; k++) x |= (u64)f->s[k] << (8 * k);
    return vint(x);
}
static void bf_write(struct val *f, u64 x)
{
    u8 *b = (u8 *)f->s;
    if (f->n == 1) { *b = (*b & ~(1 << f->i)) | (x & 1) << f->i; return; }
    for (u32 k = 0; k < f->n / 8; k++) b[k] = x >> (8 * k);
}
static void bf_make(struct ctx *c, struct val buf, u64 bit, u32 bits, const struct nstr *ns, const u8 *st)
{
    if (dry) return;
    if ((buf.t != V_BUF && buf.t != V_STR) || !bits || bit + bits > (u64)buf.n * 8 || !ns->n || c->ln_n >= 12 || (bits > 1 && ((bit | bits) & 7))) { FAIL(st); return; }
    struct val f = { V_BF, bits, bit & 7, buf.s + (u32)(bit >> 3) };
    if (bits > 64) { f.t = V_BUF; f.n = bits / 8; f.i = 0; }
    c->ln_seg[c->ln_n] = ns->s[ns->n - 1]; c->ln_val[c->ln_n++] = f;
}
static void store(struct ctx *c, struct tgt *t, struct val v)
{
    if (dry) return;
    if (t->k == G_LOC) c->loc[t->i] = v;
    else if (t->k == G_LN) {
        struct val *f = &c->ln_val[t->i];
        if (f->t == V_BF) bf_write(f, toint(v)); else *f = v;
    }
    else if (t->k == G_ARG) { if (c->arg[t->i].t == V_REF) { struct val *p = refslot(c, c->arg[t->i]); if (p) *p = v; } else c->arg[t->i] = v; }
    else if (t->k == G_REF) {
        struct val *p = &pool[t->i];
        if (p->t == V_BUF + 16) { u8 *b = (u8 *)p->s; *b = (u8)toint(v); }     /* байт буфера */
        else *p = v;
    } else if (t->k == G_OBJ) {
        if (t->o.type == O_FIELD || t->o.type == O_IFIELD) field_write(&t->o, toint(v));
        else if (t->o.type == O_NAME) nv_put(t->o.p, v);
    }
}
static struct val pkg_new(u32 n)
{
    struct val v = { V_PKG, 0, 0, 0 };
    if (pool_n + n > POOL) { err = 1; return v; }
    v.i = pool_n; v.n = n; pool_n += n;
    for (u32 k = 0; k < n; k++) pool[v.i + k] = vint(0);
    return v;
}
static struct val mkbuf(u32 n)
{
    struct val v = { V_BUF, 0, 0, 0 };
    if (sbuf_n + n > SBUF) { err = 1; return v; }
    v.s = sbuf + sbuf_n; v.n = n; memset(sbuf + sbuf_n, 0, n); sbuf_n += n;
    return v;
}
static struct val op2(struct ctx *c, u8 op)
{
    u64 a = toint(eval(c)), b = toint(eval(c)), r = 0;
    struct tgt t; target(c, &t);
    switch (op) {
    case 0x72: r = a + b; break;   case 0x74: r = a - b; break;   case 0x77: r = a * b; break;
    case 0x79: r = b >= 64 ? 0 : a << b; break;  case 0x7A: r = b >= 64 ? 0 : a >> b; break;
    case 0x7B: r = a & b; break;   case 0x7C: r = ~(a & b); break; case 0x7D: r = a | b; break;
    case 0x7E: r = ~(a | b); break; case 0x7F: r = a ^ b; break;
    case 0x85: udiv(a, b, &r); break;
    }
    store(c, &t, vint(r));
    return vint(r);
}
static void block(struct ctx *c, const u8 *end);
static int nargs_of(struct obj *o) { return o->type == O_METHOD ? (o->flags & 7) : 0; }
static int depth;
static struct val eval(void *cv)
{
    struct ctx *c = cv;
    struct val z = vint(0);
    if (err) return z;
    if (LOW()) { FAIL(ip); return z; }
    const u8 *st = ip; u8 op = *ip++;
    switch (op) {
    case 0x00: return vint(0);
    case 0x01: return vint(1);
    case 0xFF: return vint(~0ull);
    case 0x0A: ip += 1; return vint(st[1]);
    case 0x0B: ip += 2; return vint(st[1] | st[2] << 8);
    case 0x0C: ip += 4; return vint(rd32(st + 1));
    case 0x0E: ip += 8; return vint(rd32(st + 1) | (u64)rd32(st + 5) << 32);
    case 0x0D: { struct val v = { V_STR, 0, 0, ip }; while (*ip) ip++; v.n = ip - v.s; ip++; return v; }
    case 0x11: {                                                    /* Buffer */
        u32 l = pkglen(); const u8 *e = st + 1 + l;
        u32 n = (u32)toint(eval(c));
        if (dry) { ip = e; return z; }
        struct val v = mkbuf(n > 1024 ? 1024 : n);
        if (v.s) memcpy((u8 *)v.s, ip, (u32)(e - ip) < v.n ? (u32)(e - ip) : v.n);
        ip = e; return v;
    }
    case 0x12: case 0x13: {                                         /* Package / VarPackage */
        u32 l = pkglen(); const u8 *e = st + 1 + l;
        u32 n = op == 0x12 ? *ip++ : (u32)toint(eval(c));
        struct val v = dry ? z : pkg_new(n > 64 ? 64 : n);
        for (u32 k = 0; ip < e; k++) {
            struct val x;
            if (lead(*ip)) { struct nstr ns; nstring(&ns); x = vint(0); x.t = V_OBJ; }   /* ссылки на имена — не нужны */
            else x = eval(c);
            if (!dry && k < v.n) pool[v.i + k] = x;
        }
        ip = e; return v;
    }
    case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: return c->loc[op - 0x60];
    case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: {
        struct val v = c->arg[op - 0x68];
        if (v.t == V_REF) { struct val *p = refslot(c, v); if (p) return *p; }
        return v;
    }
    case 0x70: { struct val v = eval(c); struct tgt t; target(c, &t); store(c, &t, v); return v; }   /* Store */
    case 0x72: case 0x74: case 0x77: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: case 0x85:
        return op2(c, op);
    case 0x78: {                                                    /* Divide(a, b, остаток, частное) */
        u64 a = toint(eval(c)), b = toint(eval(c));
        struct tgt r1, r2; target(c, &r1); target(c, &r2);
        u64 m, q = udiv(a, b, &m);
        store(c, &r1, vint(m)); store(c, &r2, vint(q));
        return vint(q);
    }
    case 0x75: case 0x76: {                                         /* Increment / Decrement */
        const u8 *s2 = ip; struct val v = eval(c); ip = s2;
        struct tgt t; target(c, &t);
        u64 r = toint(v) + (op == 0x75 ? 1 : -1);
        store(c, &t, vint(r)); return vint(r);
    }
    case 0x80: { u64 a = toint(eval(c)); struct tgt t; target(c, &t); store(c, &t, vint(~a)); return vint(~a); }   /* Not */
    case 0x81: case 0x82: {                                         /* FindSetLeftBit / FindSetRightBit */
        u64 a = toint(eval(c)), r = 0; struct tgt t; target(c, &t);
        if (a) { if (op == 0x81) { r = 64; while (!(a >> 63)) { a <<= 1; r--; } } else { r = 1; while (!(a & 1)) { a >>= 1; r++; } } }
        store(c, &t, vint(r)); return vint(r);
    }
    case 0x83: { struct val v = eval(c); struct val *p = refslot(c, v); return p ? (p->t == V_BUF + 16 ? vint(*p->s) : *p) : v; }   /* DerefOf */
    case 0x71: { struct tgt t; target(c, &t); return z; }          /* RefOf — не нужно */
    case 0x87: {                                                    /* SizeOf */
        struct val v; if (lead(*ip)) { struct nstr ns; nstring(&ns); struct obj o; v = !dry && lookup(&c->sc, &ns, &o) ? name_value(c, &o) : z; } else v = eval(c);
        return vint(v.t == V_INT ? 8 : v.n);
    }
    case 0x88: {                                                    /* Index(что, номер, куда) */
        struct val s = eval(c); u64 k = toint(eval(c));
        struct tgt t; target(c, &t);
        struct val r = { V_REF, 0, 0, 0 };
        if (dry) return r;
        if (s.t == V_PKG && k < s.n) r.i = s.i + k;
        else if ((s.t == V_BUF || s.t == V_STR) && k < s.n && pool_n < POOL) {    /* байт буфера */
            pool[pool_n].t = V_BUF + 16; pool[pool_n].s = s.s + k; pool[pool_n].i = s.s[k]; r.i = pool_n++;
        } else { FAIL(st); return z; }
        store(c, &t, r);
        return r;
    }
    case 0x90: case 0x91: { u64 a = toint(eval(c)), b = toint(eval(c)); return vint((op == 0x90 ? (a && b) : (a || b)) ? ~0ull : 0); }
    case 0x92: {                                                    /* LNot (и LNotEqual / LLessEqual / LGreaterEqual) */
        if (*ip == 0x93 || *ip == 0x94 || *ip == 0x95) { struct val v = eval(c); return vint(toint(v) ? 0 : ~0ull); }
        return vint(toint(eval(c)) ? 0 : ~0ull);
    }
    case 0x93: case 0x94: case 0x95: {
        struct val va = eval(c), vb = eval(c);
        int r;
        if (va.t == V_STR && vb.t == V_STR) { r = va.n == vb.n && !memcmp(va.s, vb.s, va.n) ? 0 : 1; if (op != 0x93) r = 1; }
        else { u64 a = toint(va), b = toint(vb); r = op == 0x93 ? a != b : op == 0x94 ? !(a > b) : !(a < b); }
        return vint(r ? 0 : ~0ull);
    }
    case 0x99: case 0x96: case 0x9C: { struct val v = eval(c); if (op == 0x9C) eval(c); struct tgt t; target(c, &t); if (op == 0x99) v = vint(toint(v)); store(c, &t, v); return v; }   /* ToInteger / ToBuffer / ToString */
    case 0x97: case 0x98: { eval(c); struct tgt t; target(c, &t); return z; }      /* ToDecimalString / ToHexString — не нужны */
    case 0x9D: { struct val v = eval(c); struct tgt t; target(c, &t); store(c, &t, v); return v; }   /* CopyObject */
    case 0x73: case 0x84: { struct val a = eval(c), b = eval(c); struct tgt t; target(c, &t); (void)b; store(c, &t, a); return a; }   /* Concatenate — грубо */
    case 0x9E: { struct val a = eval(c); eval(c); eval(c); struct tgt t; target(c, &t); return a; }   /* Mid */
    case 0x8E: { struct tgt t; target(c, &t); return vint(1); }    /* ObjectType */
    case 0x86: {                                                    /* Notify(объект, значение) */
        struct tgt t; target(c, &t); u64 v = toint(eval(c));
        if (!dry) aml_notify(t.k == G_OBJ ? t.o.path.s[t.o.path.n - 1] : 0, (int)v);
        return z;
    }
    case 0xA3: case 0xCC: return z;                                 /* Noop, BreakPoint */
    case 0xA4: { struct val v = eval(c); if (!dry) { c->ret = v; c->done = 1; } return v; }   /* Return */
    case 0xA5: if (!dry) c->brk = 1; return z;                      /* Break */
    case 0xA0: {                                                    /* If ... [Else] */
        u32 l = pkglen(); const u8 *e = st + 1 + l;
        u64 cond = toint(eval(c));
        if (!dry && cond) { block(c, e); ip = e; if (*ip == 0xA1) { const u8 *s2 = ip++; ip = s2 + 1 + pkglen(); } return z; }
        ip = e;
        if (*ip == 0xA1) { const u8 *s2 = ip++; u32 l2 = pkglen(); const u8 *e2 = s2 + 1 + l2; if (!dry) block(c, e2); ip = e2; }
        return z;
    }
    case 0xA1: { u32 l = pkglen(); ip = st + 1 + l; return z; }    /* одинокий Else */
    case 0xA2: {                                                    /* While */
        u32 l = pkglen(); const u8 *e = st + 1 + l, *cs = ip;
        if (dry) { ip = e; return z; }
        for (int guard = 0; guard < 100000 && !err; guard++) {
            ip = cs;
            if (!toint(eval(c))) break;
            block(c, e);
            if (c->done) break;
            if (c->brk) { c->brk = 0; break; }
        }
        ip = e; return z;
    }
    case 0x08: {                                                    /* Name внутри метода — своя переменная */
        struct nstr ns; nstring(&ns); struct val v = eval(c);
        if (!dry && ns.n && c->ln_n < 12) { c->ln_seg[c->ln_n] = ns.s[ns.n - 1]; c->ln_val[c->ln_n++] = v; }
        return z;
    }
    case 0x14: { u32 l = pkglen(); ip = st + 1 + l; return z; }    /* Method внутри метода — пропустить */
    case 0x10: { u32 l = pkglen(); ip = st + 1 + l; return z; }
    case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8F: {       /* CreateDWord/Word/Byte/Bit/QWordField(буфер, место, имя) */
        struct val b = eval(c); u64 at = toint(eval(c)); struct nstr ns; nstring(&ns);
        u32 bits = op == 0x8A ? 32 : op == 0x8B ? 16 : op == 0x8C ? 8 : op == 0x8D ? 1 : 64;
        bf_make(c, b, op == 0x8D ? at : at * 8, bits, &ns, st); return z;
    }
    case 0x5B: {
        u8 x = *ip++;
        switch (x) {
        case 0x30: return vint(2);                                  /* Revision */
        case 0x31: return z;                                        /* Debug */
        case 0x33: return vint((u64)timer_ticks() * 100000);        /* Timer (100 нс) */
        case 0x23: { struct tgt t; target(c, &t); ip += 2; return vint(0); }   /* Acquire — всегда успех */
        case 0x27: case 0x24: case 0x26: { struct tgt t; target(c, &t); return z; }   /* Release, Signal, Reset */
        case 0x25: { struct tgt t; target(c, &t); eval(c); return vint(0); }   /* Wait */
        case 0x21: { u64 us = toint(eval(c)); if (!dry) for (u64 k = 0; k < us; k++) inb(0x80); return z; }   /* Stall */
        case 0x22: { u64 ms = toint(eval(c)); if (!dry && ms) sleep_ms(ms > 1000 ? 1000 : (int)ms); return z; }   /* Sleep */
        case 0x12: {                                                /* CondRefOf(имя, куда) */
            struct nstr ns; nstring(&ns); struct obj o; int ok = !dry && lookup(&c->sc, &ns, &o);
            struct tgt t; target(c, &t);
            return vint(ok ? ~0ull : 0);
        }
        case 0x01: { struct nstr ns; nstring(&ns); ip++; return z; }   /* Mutex */
        case 0x02: { struct nstr ns; nstring(&ns); return z; }          /* Event */
        case 0x80: { struct nstr ns; nstring(&ns); ip++; eval(c); eval(c); return z; }   /* OperationRegion внутри метода */
        case 0x81: case 0x86: case 0x87: case 0x82: case 0x83: case 0x84: case 0x85: { u32 l = pkglen(); ip = st + 2 + l; return z; }
        case 0x13: { struct val b = eval(c); u64 at = toint(eval(c)); u32 nb = (u32)toint(eval(c)); struct nstr ns; nstring(&ns); bf_make(c, b, at, nb, &ns, st); return z; }   /* CreateField */
        case 0x1F: case 0x20: case 0x29: return z;                  /* Load... — не нужно */
        default: FAIL(st); return z;
        }
    }
    default:
        if (lead(op)) {                                             /* имя: переменная, поле или вызов метода */
            ip = st;
            struct nstr ns; nstring(&ns);
            if (dry) return z;
            u32 last = ns.n ? ns.s[ns.n - 1] : 0;
            if (last == seg("_OSI")) {                              /* "Вы Windows?" — да (как Linux) */
                struct val a = eval(c);
                return vint(a.t == V_STR && a.n >= 7 && !memcmp(a.s, "Windows", 7) ? ~0ull : 0);
            }
            if (last == seg("_OS_") && ns.n == 1) { struct val v = { V_STR, 20, 0, (const u8 *)"Microsoft Windows NT" }; return v; }
            if (last == seg("_REV") && ns.n == 1) return vint(2);
            int li = ln_find(c, &ns);
            if (li >= 0) return c->ln_val[li].t == V_BF ? bf_read(&c->ln_val[li]) : c->ln_val[li];
            struct obj o;
            if (!lookup(&c->sc, &ns, &o)) { FAIL(st); return z; }
            if (o.type == O_METHOD) {
                struct val a[7]; int n = nargs_of(&o);
                for (int k = 0; k < n; k++) a[k] = eval(c);
                return call(&o.path, a, n);
            }
            return name_value(c, &o);
        }
        FAIL(st);
        return z;
    }
}
static void block(struct ctx *c, const u8 *end)
{
    while (ip < end && !err && !c->done && !c->brk) eval(c);
}
static struct val call(const struct path *pa, struct val *args, int nargs)
{
    struct val z = vint(0);
    struct obj o;
    if (!find_abs(pa, &o)) return z;
    if (o.type != O_METHOD) return name_value(0, &o);
    if (depth > 8) { err = 1; return z; }
    struct ctx c; memset(&c, 0, sizeof(c));
    c.sc = o.path;
    for (int k = 0; k < nargs && k < 7; k++) c.arg[k] = args[k];
    const u8 *sip = ip; int sdry = dry;
    ip = o.p; dry = 0; depth++;
    block(&c, o.end);
    depth--; ip = sip; dry = sdry;
    return c.ret;
}

/* ---------- то, что нужно Runix ---------- */
static int busy, inited;
static unsigned long lo_of[TASK_MAX];                 /* у каждой задачи — свой предел стека */
void aml_stack(unsigned long lo) { lo_of[task_current()] = lo; }
/* взять ACPI себе. Проверка и захват — одной командой процессора: стол и фоновые задачи зовут ACPI одновременно */
static int aml_take(void)
{
    if (__sync_lock_test_and_set(&busy, 1)) return 0;
    stk_lo = lo_of[task_current()];
    return 1;
}
static struct path bat_dev, ec_dev, lid_dev; static int has_bat = -1, has_ec, has_lid;
static u64 bat_full;
static int notify_up, notify_down;
static void aml_notify(u32 objseg, int value)
{
    (void)objseg;
    if (value == 0x86) notify_up++;                               /* экран: ярче */
    if (value == 0x87) notify_down++;                             /* темнее */
}
static void top_reset(void)
{
    pool_n = 0; sbuf_n = 0; err = 0; depth = 0;
    for (int k = 0; k < nv_n; k++) if (nv_val[k].t == V_PKG || nv_val[k].t == V_BUF) { nv_key[k] = nv_key[nv_n - 1]; nv_val[k] = nv_val[nv_n - 1]; nv_n--; k--; }
}
static struct val call_s(const struct path *dev, const char *m, struct val *a, int n)
{
    struct path p = *dev; p.s[p.n++] = seg(m);
    return call(&p, a, n);
}
static int has(const struct path *dev, const char *m) { struct path p = *dev; p.s[p.n++] = seg(m); struct obj o; return find_abs(&p, &o); }
/* устройство с этим _HID (EISA-номер или строка) */
static int hid_skip;                                  /* сколько подходящих устройств пропустить (их бывает несколько) */
static int find_hid(u32 eisa, const char *str, struct path *out)
{
    struct path *list = (struct path *)(AML_MEM + 0x7000);        /* 96 x 68 = 6.5 КБ */
    tables();
    devs = list; ndevs = 0; maxdevs = 96;
    struct path none = { 1, { 0xFFFFFFFF } }; static struct obj o;
    want = none; res = &o; found = 0;
    for (int t = 0; t < ntb; t++) { struct path root = { 0 }; ip = tb[t]; dry = 1; walk(tb[t] + tl[t], &root); }
    dry = 0; devs = 0;
    for (int k = 0; k < ndevs; k++) {
        if (!has(&list[k], "_HID")) continue;
        top_reset();
        struct val v = call_s(&list[k], "_HID", 0, 0);
        if (err) continue;
        if ((v.t == V_INT && v.i == eisa) || (v.t == V_STR && str && v.n == (u32)strlen(str) && !memcmp(v.s, str, v.n))) { if (hid_skip-- > 0) continue; hid_skip = 0; *out = list[k]; return 1; }
    }
    return 0;
}
static void init(void)
{
    if (inited) return;
    inited = 1;
    if (!mem_ok()) { has_bat = 0; return; }
    tables();
    if (!ntb) { has_bat = 0; return; }
    has_ec = find_hid(0x090CD041, "PNP0C09", &ec_dev);          /* контроллер EC */
    if (has_ec && has(&ec_dev, "_REG")) {                        /* "EC готов" — иначе методы батареи его не трогают */
        struct val a[2] = { vint(3), vint(1) };
        top_reset(); call_s(&ec_dev, "_REG", a, 2);
    }
    has_bat = find_hid(0x0A0CD041, "PNP0C0A", &bat_dev);         /* батарея */
    has_lid = find_hid(0x0D0CD041, "PNP0C0D", &lid_dev) && has(&lid_dev, "_LID");   /* (4.4) крышка ноутбука */
    char l[80];
    ksprintf(l, "acpi: %d AML tables, EC %s, battery %s, lid %s", ntb, has_ec ? "yes" : "no", has_bat ? "yes" : "no", has_lid ? "yes" : "no");
    klog(l);
}
/* заряд: 1 — есть батарея */
int aml_bat_m(int *pct, int *charging)
{
    if (!aml_take()) return 0;
    init();
    int ok = 0;
    if (has_bat > 0) {
        top_reset();
        u64 sta = has(&bat_dev, "_STA") ? toint(call_s(&bat_dev, "_STA", 0, 0)) : 0x1F;
        if (!err && (sta & 0x10)) {
            if (!bat_full) {                                        /* полная ёмкость: _BIX[3] или _BIF[2] */
                top_reset();
                struct val v = has(&bat_dev, "_BIX") ? call_s(&bat_dev, "_BIX", 0, 0) : call_s(&bat_dev, "_BIF", 0, 0);
                int ix = has(&bat_dev, "_BIX") ? 3 : 2;
                if (!err && v.t == V_PKG && v.n > (u32)ix) { bat_full = toint(pool[v.i + ix]); if (bat_full == 0xFFFFFFFF || bat_full == 0) bat_full = toint(pool[v.i + ix - 1]); }
                if (bat_full == 0xFFFFFFFF) bat_full = 0;
            }
            top_reset();
            struct val v = call_s(&bat_dev, "_BST", 0, 0);
            if (!err && v.t == V_PKG && v.n >= 3 && bat_full) {
                u64 st = toint(pool[v.i]), rem = toint(pool[v.i + 2]);
                if (rem != 0xFFFFFFFF) {
                    int p = (int)udiv(rem * 100, bat_full, 0);
                    *pct = p > 100 ? 100 : p;
                    *charging = (st & 2) || !(st & 1);
                    ok = 1;
                }
            }
        }
    }
    busy = 0;
    return ok;
}
/* (4.7) здоровье батареи: ёмкость новой, полная ёмкость сейчас, сколько раз заряжали (0 — не сообщает) */
int aml_bat_info_m(int *o)
{
    if (!aml_take()) return 0;
    init();
    int ok = 0;
    if (has_bat > 0) {
        top_reset();
        int x = has(&bat_dev, "_BIX") != 0;
        struct val v = call_s(&bat_dev, x ? "_BIX" : "_BIF", 0, 0);
        if (!err && v.t == V_PKG && v.n > (x ? 8u : 2u)) {
            u64 a = toint(pool[v.i + 1 + x]), b = toint(pool[v.i + 2 + x]), c = x ? toint(pool[v.i + 8]) : 0;
            if (a && b && a < 0x7FFFFFFF && b < 0x7FFFFFFF) { o[0] = (int)a; o[1] = (int)b; o[2] = c < 100000 ? (int)c : 0; ok = 1; }
        }
    }
    busy = 0;
    return ok;
}
/* события EC (клавиши Fn...): звать часто (раз в 0.1 с). Ответ: +1 ярче, -1 темнее, 0 ничего */
int aml_poll_m(void)
{
    if ((inited && !has_ec) || !mem_ok() || !aml_take()) return 0;
    init();
    if (has_ec) for (int n = 0; n < 4 && (inb(0x66) & 0x20); n++) {   /* SCI_EVT: у EC есть событие */
        if (!ec_wait(0)) break;
        outb(0x66, 0x84);                                         /* "какое?" */
        if (!ec_wait(1)) break;
        u8 q = inb(0x62);
        if (!q) break;
        static const char hx[] = "0123456789ABCDEF";
        char m[5] = { '_', 'Q', hx[q >> 4], hx[q & 15], 0 };
        if (has(&ec_dev, m)) { top_reset(); call_s(&ec_dev, m, 0, 0); }
    }
    int r = notify_up > notify_down ? 1 : notify_down > notify_up ? -1 : 0;
    notify_up = notify_down = 0;
    busy = 0;
    return r;
}

/* (4.4) крышка: 1 открыта, 0 закрыта, -1 нет такого устройства */
int aml_lid_m(void)
{
    if (!mem_ok() || !aml_take()) return -1;
    init();
    int r = -1;
    if (has_lid) { top_reset(); struct val v = call_s(&lid_dev, "_LID", 0, 0); if (!err) r = toint(v) ? 1 : 0; }
    busy = 0;
    return r;
}

/* ------------------------------------------------------------
   Включить радио Wi-Fi на ноутбуках Acer (и eMachines, Gateway).
   Кнопка Wi-Fi там — не выключатель: радио включает прошивка,
   когда её попросят через WMI (методы внутри ACPI). Не попросить —
   карта запускается, но не слышит ни одной сети. Способ взят из
   драйвера acer-wmi ядра Linux (GPL): GUID, номера методов и числа.
   ------------------------------------------------------------ */
static int wmi_find(const u8 *guid, struct path *dev, char *method)
{
    for (int skip = 0; skip < 4; skip++) {
        hid_skip = skip;
        int ok = find_hid(0x140CD041, "PNP0C14", dev);
        hid_skip = 0;
        if (!ok) return 0;
        if (!has(dev, "_WDG")) continue;
        top_reset();
        struct val v = call_s(dev, "_WDG", 0, 0);              /* таблица: GUID 16 байт, буквы метода 2, сколько, флаги */
        if (err || v.t != V_BUF) continue;
        for (u32 k = 0; k + 20 <= v.n; k += 20)
            if (!memcmp(v.s + k, guid, 16)) { ksprintf(method, "WM%c%c", v.s[k + 16], v.s[k + 17]); return 1; }
    }
    return 0;
}
static int wmi_call(const struct path *dev, const char *m, u32 id, const u32 *in, int n, u32 *out)
{
    top_reset();
    struct val a[3] = { vint(0), vint(id), mkbuf(n * 4) };
    if (err || !has(dev, m)) return 0;
    memcpy((u8 *)a[2].s, in, n * 4);
    struct val r = call_s(dev, m, a, 3);
    *out = (u32)toint(r);
    return !err;
}
int aml_wifi_m(char *msg)
{
    static const u8 wmid[16] = { 0x58, 0xF2, 0xF4, 0x6A, 0x01, 0xB4, 0xFD, 0x42, 0xBE, 0x91, 0x3D, 0x4A, 0xC2, 0xD7, 0xC0, 0xD3 };
    static const u8 amw0[16] = { 0x1D, 0x37, 0xC3, 0x67, 0xA3, 0x95, 0x37, 0x4C, 0xBB, 0x61, 0xDD, 0x47, 0xB4, 0x91, 0xDA, 0xAB };
    if (!mem_ok()) { ksprintf(msg, "ACPI: not enough memory"); return 0; }
    for (int k = 0; !aml_take(); k++) { if (k > 300) { ksprintf(msg, "ACPI is busy"); return 0; } sleep_ms(10); }   /* (4.5) подождать, а не бросить: без этого радио не включится */
    init();
    struct path dev; char m[5];
    int done = 0;
    ksprintf(msg, "no Acer Wi-Fi switch in ACPI");
    if (ntb > 0 && wmi_find(wmid, &dev, m)) {                     /* новый способ: 1 — спросить, 4 — включить */
        u32 was = 9, now = 9, r, zero = 0, one = 1;
        wmi_call(&dev, m, 1, &zero, 1, &was);
        int ok = wmi_call(&dev, m, 4, &one, 1, &r);
        wmi_call(&dev, m, 1, &zero, 1, &now);
        ksprintf(msg, "Acer radio switch (WMID): was %u, now %u%s", was, now, ok ? "" : " - the call failed");
        done = 1;
    }
    const u8 *d = acpi_dsdt();
    int acer = done || (d && (!memcmp(d + 10, "ACR", 3) || !memcmp(d + 10, "Acer", 4) || !memcmp(d + 10, "ACER", 4)));
    if (ntb > 0 && acer && wmi_find(amw0, &dev, m)) {             /* старый способ (AMW0): "есть радио?" и "включить" */
        u32 q[4] = { 0x9610, 0xA235, 0, 0 }, on[4] = { 0x9610, 0x135, 0, 0 }, r = 0, r2 = 0;
        int ok = wmi_call(&dev, m, 1, q, 4, &r);
        if (ok && ((r & 1) || done)) ok = wmi_call(&dev, m, 1, on, 4, &r2);
        int n = done ? strlen(msg) : 0;
        ksprintf(msg + n, "%sAcer radio switch (AMW0): %x%s", done ? "; " : "", r, ok ? "" : " - the call failed");
        done = 1;
    }
    busy = 0;
    return done;
}

/* ---------- команда acpi ---------- */
static void show(struct val v, int deep)
{
    if (v.t == V_INT) kprintf("0x%x%08x", (u32)(v.i >> 32), (u32)v.i);
    else if (v.t == V_STR) { kprintf("\""); for (u32 k = 0; k < v.n && k < 60; k++) kprintf("%c", v.s[k]); kprintf("\""); }
    else if (v.t == V_BUF) { kprintf("Buffer(%u){", v.n); for (u32 k = 0; k < v.n && k < 16; k++) kprintf(" %x", v.s[k]); kprintf(" }"); }
    else if (v.t == V_PKG && deep < 2) { kprintf("Package(%u){\n", v.n); for (u32 k = 0; k < v.n; k++) { kprintf("   [%u] ", k); show(pool[v.i + k], deep + 1); kprintf("\n"); } kprintf("}"); }
    else kprintf("(object)");
}
/* (4.5) Вентилятор Acer 5315: в режиме ACPI он стоит, пока прошивка не выполнит _WAK (после сна он работает и в Linux).
   Запустить _WAK(3) можно и без сна. acpi fan — ещё и сравнить память EC в режимах BIOS, ACPI и после _WAK. */
static int wake(void)
{
    struct path p; struct obj o; parse_path("\\_WAK", &p);
    if (!find_abs(&p, &o)) return -1;
    struct val a = vint(3);
    top_reset(); call(&p, &a, 1);
    return !err;
}
static u8 ecm[6][256];
static void ec_dump(int k) { for (int i = 0; i < 256; i++) ecm[k][i] = (u8)ec_rd((u8)i); }
static void fan_study(void)
{
    if (!has_ec || acpi_mode(-1) < 0) { kprintf("No EC or the ACPI mode can not be switched.\n"); return; }
    kprintf("Reading the EC in the BIOS mode...\n");
    acpi_mode(0); sleep_ms(2000); ec_dump(0); sleep_ms(1000); ec_dump(1);
    kprintf("...in the ACPI mode...\n");
    acpi_mode(1); sleep_ms(2000); ec_dump(2); sleep_ms(1000); ec_dump(3);
    int w = wake();
    kprintf("...after _WAK(3): %s\n", w < 0 ? "no such method" : w ? "done" : "error");
    sleep_ms(2000); ec_dump(4); sleep_ms(1000); ec_dump(5);
    kprintf("EC   BIOS ACPI WAKE\n");
    int n = 0;
    nm_dev = ec_dev;
    for (int i = 0; i < 256; i++) {
        u8 a = ecm[0][i], b = ecm[2][i], c = ecm[4][i];
        if (a != ecm[1][i] || b != ecm[3][i] || c != ecm[5][i] || (a == b && b == c) || n++ > 24) continue;   /* то, что меняется само, — не режим */
        kprintf("%02x    %02x   %02x   %02x ", i, a, b, c);
        struct path no = { 1, { 0 } }; struct obj o;
        nm_off = i; find_abs(&no, &o); nm_off = -1; cache_n = 0;
        kprintf("\n");
    }
    kprintf("Different bytes: %d. Listen: is the fan running now?\n", n);
}
static int hexv(char **s) { while (**s == ' ') (*s)++; int v = 0, n = 0; for (;; (*s)++, n++) { char c = **s; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 87 : c >= 'A' && c <= 'F' ? c - 55 : -1; if (d < 0) break; v = v * 16 + d; } return n ? v : -1; }
void aml_cmd_m(char *arg)
{
    while (*arg == ' ') arg++;
    if (!aml_take()) return;
    init();
    if (!strncmp(arg, "call ", 5)) {
        struct path p; parse_path(arg + 5, &p);
        struct obj o;
        if (!find_abs(&p, &o)) { kprintf("Not found: %s\n", arg + 5); busy = 0; return; }
        top_reset();
        struct val v = call(&p, 0, 0);
        if (err) {
            kprintf("Error: could not run it (unknown AML command or name).\n");
            if (err_at) { kprintf("  at:"); for (int k = 0; k < 12; k++) kprintf(" %x", err_at[k]); kprintf("\n"); }
        }
        else { show(v, 0); kprintf("\n"); }
    } else if (!strcmp(arg, "fan")) fan_study();
    else if (!strcmp(arg, "wake")) { acpi_mode(1); int w = wake(); klog(w > 0 ? "fan: ACPI mode + _WAK" : "fan: _WAK failed"); }
    else if (!strncmp(arg, "ec ", 3) && has_ec) {                 /* acpi ec 93 — прочитать байт EC, acpi ec 93 14 — записать (hex) */
        char *s = arg + 3; int a = hexv(&s), v = hexv(&s);
        if (a >= 0 && a < 256) { if (v >= 0 && v < 256) ec_wr((u8)a, (u8)v); kprintf("EC %02x = %02x\n", a, ec_rd((u8)a)); }
    } else {
        kprintf("ACPI: %d tables with AML (DSDT + SSDT)\n", ntb);
        kprintf("Embedded controller (EC): %s\n", has_ec ? "yes" : "no");
        kprintf("Battery device: %s\n", has_bat > 0 ? "yes" : "no");
        if (has_lid) { top_reset(); struct val v = call_s(&lid_dev, "_LID", 0, 0); kprintf("Lid: %s\n", err ? "error" : toint(v) ? "open" : "closed"); }
        else kprintf("Lid: no\n");
        if (has_bat > 0) {
            kprintf("  path: ");
            for (int k = 0; k < bat_dev.n; k++) { char sg[5]; memcpy(sg, &bat_dev.s[k], 4); sg[4] = 0; kprintf("%s%s", k ? "." : "\\", sg); }
            kprintf("\n");
            kprintf("  _STA = "); top_reset(); show(call_s(&bat_dev, "_STA", 0, 0), 0); kprintf("\n");   /* первым: так делает и Windows */
            const char *bi = has(&bat_dev, "_BIX") ? "_BIX" : "_BIF";
            kprintf("  %s = ", bi); top_reset(); show(call_s(&bat_dev, bi, 0, 0), 0); kprintf("%s\n", err ? "  (error)" : "");
            if (err && err_at) { kprintf("  at:"); for (int k = 0; k < 12; k++) kprintf(" %x", err_at[k]); kprintf("\n"); }
            kprintf("  _BST = "); top_reset(); show(call_s(&bat_dev, "_BST", 0, 0), 0); kprintf("%s\n", err ? "  (error)" : "");
        }
        if (has_ec) { kprintf("  EC path: "); for (int k = 0; k < ec_dev.n; k++) { char sg[5]; memcpy(sg, &ec_dev.s[k], 4); sg[4] = 0; kprintf("%s%s", k ? "." : "\\", sg); } kprintf("\n"); }
        kprintf("Run a method: acpi call \\_SB.PCI0.BAT0._BIF (the path from above)\n");
    }
    busy = 0;
}
