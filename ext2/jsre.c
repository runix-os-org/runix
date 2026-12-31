/* Runix JS: регулярные выражения (перебор с возвратом) и JSON */
#include "js.h"

/* ================= разбор шаблона в команды ================= */
enum { O_CHAR = 1, O_ANY, O_ANYNL, O_CLASS, O_BOL, O_EOL, O_WB, O_NWB, O_SPLIT, O_JMP, O_SAVE, O_BREF, O_LOOK, O_MARK, O_REP, O_MATCH };
/* виды классов внутри [ ]: lo == -1, hi — вид */
enum { K_D = 1, K_W, K_S, K_ND, K_NW, K_NS, K_L };

struct reprog { int ncap, nreg, icase, multi, dotall, len; struct jstr *names[16]; int code[]; };

#define CMAX 96000                                      /* (4.0) было 24000: у YouTube шаблон из 2000 названий HTML-символов */
static int cb[CMAX], cn;                                 /* код при сборке */
static const u8 *ps, *pe;                                /* шаблон */
static int ngroups, nregs, re_icase;
static struct jstr *gnames[16];

static void re_err(const char *m) { char b[120]; ksprintf(b, "Invalid regular expression: %s", m); js_throw_err("SyntaxError", b); }
static void emit(int v) { if (cn >= CMAX) re_err("too big"); cb[cn++] = v; }
static void insert(int at, int k) { if (cn + k > CMAX) re_err("too big"); memmove(cb + at + k, cb + at, (cn - at) * sizeof(int)); cn += k; }

static int fold(int c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0x410 && c <= 0x42F) return c + 0x20;
    if (c >= 0x400 && c <= 0x40F) return c + 0x50;
    return c;
}
static int upper(int c)
{
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 0x430 && c <= 0x44F) return c - 0x20;
    if (c >= 0x450 && c <= 0x45F) return c - 0x50;
    return c;
}
static int dec(const u8 *s, const u8 *e, int *l)         /* UTF-8 -> код */
{
    u8 c = s[0];
    if (c < 0x80 || s + 1 >= e) { *l = 1; return c; }
    if (c < 0xE0) { *l = 2; return (c & 31) << 6 | (s[1] & 63); }
    if (c < 0xF0 || s + 3 >= e + 1) { *l = s + 2 < e ? 3 : 2; return *l == 3 ? (c & 15) << 12 | (s[1] & 63) << 6 | (s[2] & 63) : '?'; }
    *l = 4; return (c & 7) << 18 | (s[1] & 63) << 12 | (s[2] & 63) << 6 | (s[3] & 63);
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static int is_word(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static int is_space(int c)
{
    return c == ' ' || (c >= 9 && c <= 13) || c == 0xA0 || c == 0xFEFF || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) ||
           c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}
static int kind_has(int k, int c)
{
    switch (k) {
    case K_D: return c >= '0' && c <= '9';
    case K_W: return is_word(c);
    case K_S: return is_space(c);
    case K_ND: return !(c >= '0' && c <= '9');
    case K_NW: return !is_word(c);
    case K_NS: return !is_space(c);
    case K_L: return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0xC0;
    }
    return 0;
}

/* \x.. внутри и вне [ ]; возвращает код буквы или -(вид) для \d \w ... */
static int escape(int in_class)
{
    if (ps >= pe) re_err("\\ at end of pattern");
    int c = *ps++, l;
    switch (c) {
    case 'd': return -K_D;
    case 'w': return -K_W;
    case 's': return -K_S;
    case 'D': return -K_ND;
    case 'W': return -K_NW;
    case 'S': return -K_NS;
    case 'p': case 'P':
        if (ps < pe && *ps == '{') { while (ps < pe && *ps != '}') ps++; if (ps < pe) ps++; }
        return c == 'p' ? -K_L : -K_NW;
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'v': return '\v';
    case 'f': return '\f';
    case '0': return 0;
    case 'b': return in_class ? 8 : 'b';
    case 'c': if (ps < pe) return *ps++ & 31; return 'c';
    case 'x': if (ps + 1 < pe && hexv(ps[0]) >= 0 && hexv(ps[1]) >= 0) { int v = hexv(ps[0]) * 16 + hexv(ps[1]); ps += 2; return v; } return 'x';
    case 'u':
        if (ps < pe && *ps == '{') { int v = 0; ps++; while (ps < pe && hexv(*ps) >= 0) v = v * 16 + hexv(*ps++); if (ps < pe) ps++; return v; }
        if (ps + 3 < pe && hexv(ps[0]) >= 0 && hexv(ps[1]) >= 0 && hexv(ps[2]) >= 0 && hexv(ps[3]) >= 0) {
            int v = hexv(ps[0]) << 12 | hexv(ps[1]) << 8 | hexv(ps[2]) << 4 | hexv(ps[3]); ps += 4;
            if (v >= 0xD800 && v < 0xDC00 && ps + 5 < pe && ps[0] == '\\' && ps[1] == 'u') {    /* пара суррогатов */
                int lo = hexv(ps[2]) << 12 | hexv(ps[3]) << 8 | hexv(ps[4]) << 4 | hexv(ps[5]);
                if (lo >= 0xDC00 && lo < 0xE000) { ps += 6; v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); }
            }
            return v;
        }
        return 'u';
    }
    ps--;
    c = dec(ps, pe, &l); ps += l;
    return c;
}

static void parse_class(void)
{
    int neg = 0;
    if (ps < pe && *ps == '^') { neg = 1; ps++; }
    emit(O_CLASS); emit(neg); int npos = cn; emit(0);
    int cnt = 0, first = 1;
    while (ps < pe && (*ps != ']' || (first && 0))) {
        first = 0;
        int lo, l;
        if (*ps == '\\') { ps++; lo = escape(1); }
        else { lo = dec(ps, pe, &l); ps += l; }
        if (lo < 0) { emit(-1); emit(-lo); cnt++; continue; }
        int hi = lo;
        if (ps + 1 < pe && *ps == '-' && ps[1] != ']') {
            ps++;
            if (*ps == '\\') { ps++; hi = escape(1); if (hi < 0) { emit(lo); emit(lo); emit('-'); emit('-'); emit(-1); emit(-hi); cnt += 3; continue; } }
            else { hi = dec(ps, pe, &l); ps += l; }
        }
        emit(lo); emit(hi); cnt++;
    }
    if (ps >= pe) re_err("missing ]");
    ps++;
    cb[npos] = cnt;
}

static void alt(void);

static void atom(void)
{
    int c = *ps, l;
    switch (c) {
    case '.': ps++; emit(O_ANY); return;
    case '^': ps++; emit(O_BOL); return;
    case '$': ps++; emit(O_EOL); return;
    case '[': ps++; parse_class(); return;
    case '(': {
        ps++;
        if (ps + 1 < pe && ps[0] == '?') {
            int kind = -1;
            if (ps[1] == ':') { ps += 2; alt(); }
            else if (ps[1] == '=') kind = 0;
            else if (ps[1] == '!') kind = 1;
            else if (ps[1] == '<' && ps + 2 < pe && ps[2] == '=') { kind = 2; ps++; }
            else if (ps[1] == '<' && ps + 2 < pe && ps[2] == '!') { kind = 3; ps++; }
            else if (ps[1] == '<') {                     /* (?<имя>...) */
                ps += 2;
                const u8 *n0 = ps;
                while (ps < pe && *ps != '>') ps++;
                int g = ++ngroups;
                if (g < 16) gnames[g] = js_str_perm((const char *)n0, ps - n0);
                if (ps < pe) ps++;
                emit(O_SAVE); emit(g * 2); alt(); emit(O_SAVE); emit(g * 2 + 1);
                goto close;
            } else re_err("invalid group");
            if (kind >= 0) {
                ps += 2;
                emit(O_LOOK); emit(kind); int lpos = cn; emit(0);
                alt(); emit(O_MATCH);
                cb[lpos] = cn - lpos - 1;
            }
        } else {
            int g = ++ngroups;
            emit(O_SAVE); emit(g * 2); alt(); emit(O_SAVE); emit(g * 2 + 1);
        }
    close:
        if (ps >= pe || *ps != ')') re_err("missing )");
        ps++;
        return;
    }
    case '\\': {
        ps++;
        if (ps < pe && *ps == 'b') { ps++; emit(O_WB); return; }
        if (ps < pe && *ps == 'B') { ps++; emit(O_NWB); return; }
        if (ps < pe && *ps >= '1' && *ps <= '9') { int g = 0; while (ps < pe && *ps >= '0' && *ps <= '9') g = g * 10 + *ps++ - '0'; emit(O_BREF); emit(g); return; }
        if (ps + 1 < pe && *ps == 'k' && ps[1] == '<') {
            ps += 2; const u8 *n0 = ps;
            while (ps < pe && *ps != '>') ps++;
            struct jstr *nm = js_str_perm((const char *)n0, ps - n0);
            if (ps < pe) ps++;
            int g = 0;
            for (int i = 1; i < 16; i++) if (gnames[i] == nm) g = i;
            emit(O_BREF); emit(g);
            return;
        }
        int v = escape(0);
        if (v < 0) { emit(O_CLASS); emit(0); emit(1); emit(-1); emit(-v); return; }
        emit(O_CHAR); emit(re_icase ? fold(v) : v);
        return;
    }
    }
    c = dec(ps, pe, &l); ps += l;
    emit(O_CHAR); emit(re_icase ? fold(c) : c);
}

/* {n,m}: 1 — разобрано */
static int braces(int *mn, int *mx)
{
    const u8 *p = ps + 1;
    int a = 0, b, any = 0;
    while (p < pe && *p >= '0' && *p <= '9') { a = a * 10 + *p++ - '0'; any = 1; }
    if (!any) return 0;
    b = a;
    if (p < pe && *p == ',') {
        p++; b = -1;
        if (p < pe && *p >= '0' && *p <= '9') { b = 0; while (p < pe && *p >= '0' && *p <= '9') b = b * 10 + *p++ - '0'; }
    }
    if (p >= pe || *p != '}') return 0;
    ps = p + 1;
    *mn = a > 1000 ? 1000 : a; *mx = b > 1000 ? 1000 : b;
    return 1;
}

static void wrap_opt(int at, int lazy)                   /* [at,cn) -> необязательно */
{
    int L = cn - at;
    insert(at, 3);
    cb[at] = O_SPLIT; cb[at + 1] = lazy ? L : 0; cb[at + 2] = lazy ? 0 : L;
}
static void wrap_plus(int at, int lazy, int star)       /* MARK r; тело; REP r g назад */
{
    int r = nregs++;
    insert(at, 2);
    cb[at] = O_MARK; cb[at + 1] = r;
    emit(O_REP); emit(r); emit(!lazy); emit(0);
    cb[cn - 1] = at - cn;                                /* назад к MARK (от конца команды) */
    if (star) wrap_opt(at, lazy);
}

static void seq(void)
{
    while (ps < pe && *ps != '|' && *ps != ')') {
        int at = cn;
        atom();
        if (ps >= pe) break;
        int mn, mx, q = *ps;
        if (q == '*') { mn = 0; mx = -1; ps++; }
        else if (q == '+') { mn = 1; mx = -1; ps++; }
        else if (q == '?') { mn = 0; mx = 1; ps++; }
        else if (q == '{' && braces(&mn, &mx)) {}
        else continue;
        int lazy = 0;
        if (ps < pe && *ps == '?') { lazy = 1; ps++; }
        int L = cn - at;
        if (mn == 0 && mx == -1) wrap_plus(at, lazy, 1);
        else if (mn == 1 && mx == -1) wrap_plus(at, lazy, 0);
        else if (mn == 0 && mx == 1) wrap_opt(at, lazy);
        else {
            int body[512];
            if (L > 512) re_err("repeat too big");
            memcpy(body, cb + at, L * sizeof(int));
            cn = at;
            for (int i = 0; i < mn; i++) { if (cn + L > CMAX) re_err("too big"); memcpy(cb + cn, body, L * sizeof(int)); cn += L; }
            if (mx == -1) { int s = cn; if (cn + L > CMAX) re_err("too big"); memcpy(cb + cn, body, L * sizeof(int)); cn += L; wrap_plus(s, lazy, 1); }
            else {   /* (4.4) x{0,3} = (x(x(x)?)?)? — вложенно: иначе откат перебирает все сочетания (у YouTube {1,63}) */
                static int st_[1000]; int ns = 0;
                for (int i = mn; i < mx; i++) { st_[ns++] = cn; if (cn + L > CMAX) re_err("too big"); memcpy(cb + cn, body, L * sizeof(int)); cn += L; }
                while (ns > 0) wrap_opt(st_[--ns], lazy);
            }
        }
    }
}

static void alt(void)
{
    JS_SP_CHECK();
    int bstart = cn, jumps[64], nj = 0;
    seq();
    while (ps < pe && *ps == '|') {
        ps++;
        insert(bstart, 3);
        cb[bstart] = O_SPLIT; cb[bstart + 1] = 0;
        emit(O_JMP); emit(0);
        if (nj < 64) jumps[nj++] = cn - 2;
        cb[bstart + 2] = cn - (bstart + 3);
        bstart = cn;
        seq();
    }
    for (int i = 0; i < nj; i++) cb[jumps[i] + 1] = cn - (jumps[i] + 2);
}

/* кэш собранных шаблонов (на страницу) */
#define RCACHE 1024                                     /* (4.0) было 256; и сравнение по тексту: new RegExp(строка) — каждый раз новая строка */
static struct { struct jstr *src; u32 hash; int fl; struct reprog *p; } rc[RCACHE];
static int rcn, rnext;
static u32 re_hash(struct jstr *s) { u32 h = 2166136261u; for (int i = 0; i < s->len; i++) h = (h ^ (u8)s->d[i]) * 16777619u; return h; }

static struct reprog *compile(struct jstr *src, int icase, int multi, int dotall)
{
    int fl = icase | multi << 1 | dotall << 2;
    u32 hs = re_hash(src);
    for (int i = 0; i < rcn; i++)
        if (rc[i].fl == fl && (rc[i].src == src || (rc[i].hash == hs && rc[i].src->len == src->len && !memcmp(rc[i].src->d, src->d, src->len)))) return rc[i].p;
    ps = (const u8 *)src->d; pe = ps + src->len;
    cn = 0; ngroups = 0; nregs = 0; re_icase = icase;
    memset(gnames, 0, sizeof gnames);
    emit(O_SAVE); emit(0);
    alt();
    if (ps < pe) re_err("unmatched )");
    emit(O_SAVE); emit(1); emit(O_MATCH);
#ifdef JS_HOST
    { extern unsigned long js_dbg_re_bytes, js_dbg_re_n; js_dbg_re_bytes += sizeof(struct reprog) + cn * sizeof(int); js_dbg_re_n++; }
#endif
    struct reprog *p = js_ast_alloc(sizeof(struct reprog) + cn * sizeof(int));
    p->ncap = ngroups + 1; p->nreg = nregs; p->icase = icase; p->multi = multi; p->dotall = dotall; p->len = cn;
    memcpy(p->names, gnames, sizeof gnames);
    memcpy(p->code, cb, cn * sizeof(int));
    {   /* текст шаблона — постоянная копия (строка src может умереть) */
        struct jstr *keep = src->h.perm ? src : js_str_perm(src->d, src->len);
        int k = rcn < RCACHE ? rcn++ : (rnext++ % RCACHE);
        rc[k].src = keep; rc[k].hash = hs; rc[k].fl = fl; rc[k].p = p;
    }
    return p;
}

/* ================= поиск ================= */
#define BTMAX 60000
static struct { int kind, a, b; } bt[BTMAX];
static int btn;
static long steps;
static const u8 *S, *SE;
static int *CAP, *REG;
static struct reprog *RP;

static int class_has(const int *c, int ch)
{
    int neg = c[1], n = c[2], in = 0;
    const int *r = c + 3;
    for (int i = 0; i < n && !in; i++) {
        if (r[i * 2] == -1) { in = kind_has(r[i * 2 + 1], ch); continue; }
        if (ch >= r[i * 2] && ch <= r[i * 2 + 1]) in = 1;
        else if (RP->icase) {
            int f = fold(ch), u = upper(ch);
            if ((f >= r[i * 2] && f <= r[i * 2 + 1]) || (u >= r[i * 2] && u <= r[i * 2 + 1])) in = 1;
        }
    }
    return in != neg;
}
static int word_at(int sp) { return sp >= 0 && S + sp < SE && is_word(S[sp]); }
static int prev_char(int sp) { if (sp <= 0) return -1; int k = sp - 1; while (k > 0 && (S[k] & 0xC0) == 0x80) k--; int l; return dec(S + k, SE, &l); }

static int run(int pc, int sp, int endpos)
{
    const int *code = RP->code;
    int base = btn, len = SE - S;
    for (;;) {
        if (++steps > 3000000) { btn = base; return -2; }
        const int *op = code + pc;
        switch (op[0]) {
        case O_CHAR: {
            if (sp >= len) goto fail;
            int l, c = dec(S + sp, SE, &l);
            if (RP->icase) c = fold(c);
            if (c != op[1]) goto fail;
            sp += l; pc += 2; continue;
        }
        case O_ANY: {
            if (sp >= len) goto fail;
            int l, c = dec(S + sp, SE, &l);
            if (!RP->dotall && (c == '\n' || c == '\r' || c == 0x2028 || c == 0x2029)) goto fail;
            sp += l; pc += 1; continue;
        }
        case O_CLASS: {
            if (sp >= len) goto fail;
            int l, c = dec(S + sp, SE, &l);
            if (!class_has(op, c)) goto fail;
            sp += l; pc += 3 + op[2] * 2; continue;
        }
        case O_BOL: if (sp == 0 || (RP->multi && (S[sp - 1] == '\n' || S[sp - 1] == '\r'))) { pc++; continue; } goto fail;
        case O_EOL: if (sp == len || (RP->multi && (S[sp] == '\n' || S[sp] == '\r'))) { pc++; continue; } goto fail;
        case O_WB: case O_NWB: {
            int pc_ = prev_char(sp);
            int a = pc_ >= 0 && is_word(pc_), b = word_at(sp);
            if ((a != b) == (op[0] == O_WB)) { pc++; continue; }
            goto fail;
        }
        case O_SPLIT:
            if (btn >= BTMAX) { btn = base; return -2; }
            bt[btn].kind = 0; bt[btn].a = pc + 3 + op[2]; bt[btn].b = sp; btn++;
            pc += 3 + op[1]; continue;
        case O_JMP: pc += 2 + op[1]; continue;
        case O_SAVE:
            if (btn >= BTMAX) { btn = base; return -2; }
            bt[btn].kind = 1; bt[btn].a = op[1]; bt[btn].b = CAP[op[1]]; btn++;
            CAP[op[1]] = sp; pc += 2; continue;
        case O_MARK:
            if (btn >= BTMAX) { btn = base; return -2; }
            bt[btn].kind = 2; bt[btn].a = op[1]; bt[btn].b = REG[op[1]]; btn++;
            REG[op[1]] = sp; pc += 2; continue;
        case O_REP: {
            int out = pc + 4, back = pc + 4 + op[3];
            if (REG[op[1]] == sp) { pc = out; continue; }   /* тело пустое — дальше не крутим */
            if (btn >= BTMAX) { btn = base; return -2; }
            bt[btn].kind = 0; bt[btn].b = sp;
            if (op[2]) { bt[btn].a = out; pc = back; } else { bt[btn].a = back; pc = out; }
            btn++;
            continue;
        }
        case O_BREF: {
            int g = op[1];
            if (g >= RP->ncap || CAP[g * 2] < 0 || CAP[g * 2 + 1] < 0) { pc += 2; continue; }
            int s0 = CAP[g * 2], l = CAP[g * 2 + 1] - s0;
            if (sp + l > len) goto fail;
            if (RP->icase) { for (int i = 0; i < l; i++) if (fold(S[s0 + i]) != fold(S[sp + i])) goto fail; }
            else if (memcmp(S + s0, S + sp, l)) goto fail;
            sp += l; pc += 2; continue;
        }
        case O_LOOK: {
            int kind = op[1], sub = pc + 3, ok = 0;
            if (kind < 2) ok = run(sub, sp, -1) >= 0;
            else for (int j = sp; j >= 0; j--) {
                if (j < len && (S[j] & 0xC0) == 0x80) continue;
                if (run(sub, j, sp) >= 0) { ok = 1; break; }
            }
            if (kind & 1) ok = !ok;
            if (!ok) goto fail;
            pc = sub + op[2]; continue;
        }
        case O_MATCH:
            if (endpos >= 0 && sp != endpos) goto fail;
            btn = base;
            return sp;
        }
    fail:
        for (;;) {
            if (btn == base) return -1;
            btn--;
            if (bt[btn].kind == 1) CAP[bt[btn].a] = bt[btn].b;
            else if (bt[btn].kind == 2) REG[bt[btn].a] = bt[btn].b;
            else { pc = bt[btn].a; sp = bt[btn].b; break; }
        }
    }
}

static struct reprog *prog_of(struct jobj *re)
{
    return compile(re->x.re.src, re->x.re.i, re->x.re.m, js_get_c(jobjv(re), "dotAll").t == JB && js_get_c(jobjv(re), "dotAll").u.b);
}

static int sticky(struct jobj *re) { jv y = js_get_c(jobjv(re), "sticky"); return y.t == JB && y.u.b; }

/* найти с байта from; null или массив совпадения */
jv js_re_exec(struct jobj *re, struct jstr *s, int from, int *ms, int *me)
{
    int stick = sticky(re);                              /* (4.6) до prog_of: свой get sticky() мог запустить другой поиск и подменить RP и CAP */
    struct reprog *p = prog_of(re);
    int caps[200], regs[256];               /* (4.4) до 100 групп: у плеера YouTube регулярка на 57 групп */
    if (p->ncap > 100 || p->nreg > 256) js_throw_err("SyntaxError", "regular expression too complex");
    RP = p; S = (const u8 *)s->d; SE = S + s->len; CAP = caps; REG = regs;
    steps = 0;
    int first = p->code[2] == O_CHAR && !p->icase ? p->code[3] : -1;   /* быстрый пропуск */
    for (int st = from; st <= s->len; st++) {
        if (st < s->len && (S[st] & 0xC0) == 0x80) continue;
        if (first >= 0 && first < 128 && !stick) {
            while (st < s->len && S[st] != first) st++;
            if (st >= s->len) break;
        }
        for (int i = 0; i < p->ncap * 2; i++) caps[i] = -1;
        for (int i = 0; i < p->nreg; i++) regs[i] = -1;
        btn = 0;
        int r = run(0, st, -1);
        if (r == -2) break;
        if (r >= 0) {
            *ms = caps[0]; *me = caps[1];
            struct jobj *m = js_arr_new(p->ncap);
            for (int g = 0; g < p->ncap; g++)
                m->a[m->alen++] = caps[g * 2] >= 0 && caps[g * 2 + 1] >= caps[g * 2] ? jstrv(js_str_new(s->d + caps[g * 2], caps[g * 2 + 1] - caps[g * 2])) : js_undef;
            int ui = 0;
            for (int i = 0; i < caps[0]; ) { int l = (u8)s->d[i] < 0x80 ? 1 : (u8)s->d[i] < 0xE0 ? 2 : (u8)s->d[i] < 0xF0 ? 3 : 4; ui += l == 4 ? 2 : 1; i += l; }
            js_def_c(m, "index", jnum(ui), 0);
            js_def_c(m, "input", jstrv(s), 0);
            jv groups = js_undef;
            for (int g = 1; g < p->ncap && g < 16; g++) if (p->names[g]) {
                if (groups.t == JU) groups = jobjv(js_obj_new(P_Object, C_OBJ));
                js_def(groups.u.o, p->names[g], m->a[g], 0);
            }
            js_def_c(m, "groups", groups, 0);
            return jobjv(m);
        }
        if (stick) break;
    }
    return js_null;
}

static const char *flag_str(struct jobj *re, char *b)
{
    int k = 0;
    if (js_truthy(js_get_c(jobjv(re), "hasIndices"))) b[k++] = 'd';
    if (re->x.re.g) b[k++] = 'g';
    if (re->x.re.i) b[k++] = 'i';
    if (re->x.re.m) b[k++] = 'm';
    if (js_truthy(js_get_c(jobjv(re), "dotAll"))) b[k++] = 's';
    if (js_truthy(js_get_c(jobjv(re), "unicode"))) b[k++] = 'u';
    if (sticky(re)) b[k++] = 'y';
    b[k] = 0;
    return b;
}

struct jobj *js_re_new(struct jstr *src, struct jstr *flags)
{
    struct jobj *re = js_obj_new(P_RegExp, C_RE);
    re->x.re.src = js_atom(src);
    int dotall = 0;
    for (int i = 0; i < flags->len; i++) {
        switch (flags->d[i]) {
        case 'g': re->x.re.g = 1; break;
        case 'i': re->x.re.i = 1; break;
        case 'm': re->x.re.m = 1; break;
        case 's': dotall = 1; js_def_c(re, "dotAll", js_true, P_HIDE); break;
        case 'y': js_def_c(re, "sticky", js_true, P_HIDE); break;
        case 'u': js_def_c(re, "unicode", js_true, P_HIDE); break;
        case 'd': js_def_c(re, "hasIndices", js_true, P_HIDE); break;
        case 'v': break;
        default: js_throw_err("SyntaxError", "Invalid regular expression flags");
        }
    }
    compile(re->x.re.src, re->x.re.i, re->x.re.m, dotall);   /* ошибки — сразу */
    js_def_c(re, "lastIndex", jnum(0), P_HIDE);
    js_def_c(re, "source", jstrv(re->x.re.src), P_HIDE);
    js_def_c(re, "global", jbool(re->x.re.g), P_HIDE);
    js_def_c(re, "ignoreCase", jbool(re->x.re.i), P_HIDE);
    js_def_c(re, "multiline", jbool(re->x.re.m), P_HIDE);
    char fb[10];
    js_def_c(re, "flags", jstrv(js_str_c(flag_str(re, fb))), P_HIDE);
    return re;
}

#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data

static struct jobj *re_this(jv self) { if (!jis_obj(self, C_RE)) js_throw_err("TypeError", "this is not a RegExp"); return self.u.o; }
int js_b2u(struct jstr *s, int b);
#define u2b js_uoff                                       /* индекс JS -> байт и обратно: js.c */
#define b2u js_b2u
NATIVE(re_exec)
{
    UNUSED; struct jobj *re = re_this(self);
    struct jstr *s = js_tostr(ARG(0));
    int glob = re->x.re.g || sticky(re);
    int from = 0;
    if (glob) {
        int li = js_toint(js_get_c(self, "lastIndex"));
        if (li > js_ulen(s)) { js_set_c(self, "lastIndex", jnum(0)); return js_null; }
        from = u2b(s, li);
    }
    int ms, me;
    jv m = js_re_exec(re, s, from, &ms, &me);
    if (glob) js_set_c(self, "lastIndex", jnum(m.t == JNULL ? 0 : b2u(s, me > ms ? me : me)));
    if (glob && m.t != JNULL && me == ms) {               /* пустое совпадение: не застрять */
        jv li = js_get_c(self, "lastIndex");
        (void)li;
    }
    return m;
}
NATIVE(re_test) { UNUSED; return jbool(re_exec(self, a, n, data).t != JNULL); }
NATIVE(re_tostring)
{
    UNUSED; struct jobj *re = re_this(self);
    char fb[10];
    struct jstr *r = js_str_cat(js_atom_c("/"), js_str_cat(re->x.re.src, js_atom_c("/")));
    return jstrv(js_str_cat(r, js_str_c(flag_str(re, fb))));
}
NATIVE(re_ctor)
{
    UNUSED; jv p = ARG(0), f = ARG(1);
    struct jstr *src = jis_obj(p, C_RE) ? p.u.o->x.re.src : p.t == JU ? js_atom_c("(?:)") : js_tostr(p);
    struct jstr *fl;
    if (f.t != JU) fl = js_tostr(f);
    else if (jis_obj(p, C_RE)) { char fb[10]; fl = js_str_c(flag_str(p.u.o, fb)); }
    else fl = js_atom_c("");
    return jobjv(js_re_new(src, fl));
}

/* ================= JSON ================= */
static struct jstr *json_quote(struct jstr *s)
{
    int extra = 2;
    for (int i = 0; i < s->len; i++) { u8 c = s->d[i]; if (c == '"' || c == '\\') extra++; else if (c < 0x20) extra += 5; }
    struct jstr *r = js_alloc(sizeof(struct jstr) + s->len + extra + 1, G_STR);
    char *o = r->d; int k = 0;
    o[k++] = '"';
    for (int i = 0; i < s->len; i++) {
        u8 c = s->d[i];
        if (c == '"' || c == '\\') { o[k++] = '\\'; o[k++] = c; }
        else if (c < 0x20) {
            o[k++] = '\\';
            if (c == '\n') o[k++] = 'n';
            else if (c == '\r') o[k++] = 'r';
            else if (c == '\t') o[k++] = 't';
            else if (c == '\b') o[k++] = 'b';
            else if (c == '\f') o[k++] = 'f';
            else { o[k++] = 'u'; o[k++] = '0'; o[k++] = '0'; o[k++] = "0123456789abcdef"[c >> 4]; o[k++] = "0123456789abcdef"[c & 15]; }
        } else o[k++] = c;
    }
    o[k++] = '"'; o[k] = 0;
    r->len = k; r->ascii = s->ascii;
    return r;
}

/* сборка строки кусками */
struct sb { char *d; int n, cap; };
static void sb_put(struct sb *b, const char *s, int n)
{
    if (b->n + n + 1 > b->cap) {
        int cap = (b->n + n + 1) * 2;
        if (cap < 256) cap = 256;
        if (cap > 16 * 1024 * 1024) js_throw_err("RangeError", "Invalid string length");
        char *nd = (char *)((struct gch *)js_alloc(sizeof(struct gch) + cap, G_RAW) + 1);
        if (b->n) memcpy(nd, b->d, b->n);
        b->d = nd; b->cap = cap;
    }
    memcpy(b->d + b->n, s, n); b->n += n;
}
static void sb_str(struct sb *b, struct jstr *s) { sb_put(b, s->d, s->len); }

static jv json_replacer;
static struct jstr *json_gap;
static jv json_stack[64];
static int json_depth;

static void indent(struct sb *b)
{
    if (!json_gap || !json_gap->len) return;
    sb_put(b, "\n", 1);
    for (int i = 0; i < json_depth; i++) sb_str(b, json_gap);
}
static int ser(struct sb *b, jv holder, struct jstr *key, jv v)
{
    if (v.t == JO) {
        jv tj = js_get_c(v, "toJSON");
        if (js_callable(tj)) { jv k = jstrv(key); v = js_call(tj, v, &k, 1); }
    }
    if (js_callable(json_replacer)) { jv args[2] = { jstrv(key), v }; v = js_call(json_replacer, holder, args, 2); }
    if (v.t == JO && v.u.o->cls == C_BOX) v = v.u.o->x.box;
    switch (v.t) {
    case JU: return 0;
    case JNULL: sb_put(b, "null", 4); return 1;
    case JB: if (v.u.b) sb_put(b, "true", 4); else sb_put(b, "false", 5); return 1;
    case JN: if (!js_isfinite(v.u.n)) sb_put(b, "null", 4); else sb_str(b, js_num_str(v.u.n)); return 1;
    case JS: sb_str(b, json_quote(v.u.s)); return 1;
    }
    if (js_callable(v)) return 0;
    for (int i = 0; i < json_depth; i++) if (json_stack[i].u.o == v.u.o) js_throw_err("TypeError", "Converting circular structure to JSON");
    if (json_depth >= 63) js_throw_err("RangeError", "JSON too deep");
    json_stack[json_depth++] = v;
    struct jobj *o = v.u.o;
    if (o->cls == C_ARR || o->cls == C_ARGS) {
        sb_put(b, "[", 1);
        for (int i = 0; i < o->alen; i++) {
            if (i) sb_put(b, ",", 1);
            indent(b);
            if (!ser(b, v, js_tostr(jnum(i)), o->a[i])) sb_put(b, "null", 4);
        }
        json_depth--;
        if (o->alen) indent(b);
        sb_put(b, "]", 1);
        return 1;
    }
    sb_put(b, "{", 1);
    jv ks = js_keys(v, 1);
    if (o->cls == C_EL || o->cls == C_MAP || o->cls == C_SET) ks = jobjv(js_arr_new(0));
    if (jis_obj(json_replacer, C_ARR)) ks = json_replacer;
    int any = 0;
    for (int i = 0; i < ks.u.o->alen; i++) {
        struct jstr *k = js_key(ks.u.o->a[i]);
        int mark = b->n;
        if (any) sb_put(b, ",", 1);
        indent(b);
        sb_str(b, json_quote(k));
        sb_put(b, json_gap && json_gap->len ? ": " : ":", json_gap && json_gap->len ? 2 : 1);
        if (!ser(b, v, k, js_get(v, k))) { b->n = mark; continue; }
        any = 1;
    }
    json_depth--;
    if (any) indent(b);
    sb_put(b, "}", 1);
    return 1;
}
jv js_json_stringify(jv v, jv ind)
{
    struct sb b = { 0, 0, 0 };
    int was_depth = json_depth; struct jstr *was_gap = json_gap;   /* (4.6) stringify внутри toJSON сбивал счётчик в минус: писали перед json_stack */
    json_gap = 0;
    if (ind.t == JN) { int k = js_toint(ind); if (k > 10) k = 10; json_gap = k > 0 ? js_str_new("          ", k) : 0; }
    else if (ind.t == JS) json_gap = ind.u.s;
    json_depth = 0;
    jv holder = jobjv(js_obj_new(P_Object, C_OBJ));
    int some = ser(&b, holder, js_atom_c(""), v);
    json_depth = was_depth; json_gap = was_gap;
    if (!some) return js_undef;
    return jstrv(js_str_new(b.d, b.n));
}

static const char *jp, *jpe;
static void jws(void) { while (jp < jpe && (*jp == ' ' || *jp == '\t' || *jp == '\n' || *jp == '\r')) jp++; }
static void jbad(void)
{
    char m[80];
    if (jp >= jpe) ksprintf(m, "Unexpected end of JSON input");
    else ksprintf(m, "Unexpected token %c in JSON", *jp);
    js_throw_err("SyntaxError", m);
}
static struct jstr *jstring(void)
{
    jp++;
    struct sb b = { 0, 0, 0 };
    const char *st = jp;
    while (jp < jpe && *jp != '"') {
        if ((u8)*jp < 0x20) jbad();
        if (*jp != '\\') { jp++; continue; }
        sb_put(&b, st, jp - st);
        jp++;
        if (jp >= jpe) jbad();
        char c = *jp++, o;
        switch (c) {
        case 'n': o = '\n'; break;
        case 'r': o = '\r'; break;
        case 't': o = '\t'; break;
        case 'b': o = '\b'; break;
        case 'f': o = '\f'; break;
        case 'u': {
            if (jp + 4 > jpe) jbad();
            int v = 0;
            for (int i = 0; i < 4; i++) { int h = hexv(jp[i]); if (h < 0) jbad(); v = v * 16 + h; }
            jp += 4;
            if (v >= 0xD800 && v < 0xDC00 && jp + 6 <= jpe && jp[0] == '\\' && jp[1] == 'u') {
                int lo = 0;
                for (int i = 0; i < 4; i++) lo = lo * 16 + (hexv(jp[2 + i]) < 0 ? 0 : hexv(jp[2 + i]));
                if (lo >= 0xDC00 && lo < 0xE000) { jp += 6; v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); }
            }
            char u[4]; int k = 0;
            if (v < 0x80) u[k++] = v;
            else if (v < 0x800) { u[k++] = 0xC0 | v >> 6; u[k++] = 0x80 | (v & 63); }
            else if (v < 0x10000) { u[k++] = 0xE0 | v >> 12; u[k++] = 0x80 | (v >> 6 & 63); u[k++] = 0x80 | (v & 63); }
            else { u[k++] = 0xF0 | v >> 18; u[k++] = 0x80 | (v >> 12 & 63); u[k++] = 0x80 | (v >> 6 & 63); u[k++] = 0x80 | (v & 63); }
            sb_put(&b, u, k);
            st = jp;
            continue;
        }
        default: o = c;
        }
        sb_put(&b, &o, 1);
        st = jp;
    }
    if (jp >= jpe) jbad();
    struct jstr *r;
    if (!b.n) r = js_str_new(st, jp - st);
    else { sb_put(&b, st, jp - st); r = js_str_new(b.d, b.n); }
    jp++;
    return r;
}
static jv jvalue(int depth)
{
    if (depth > 500) js_throw_err("RangeError", "JSON too deep");
    jws();
    if (jp >= jpe) jbad();
    char c = *jp;
    if (c == '{') {
        jp++;
        struct jobj *o = js_obj_new(P_Object, C_OBJ);
        jws();
        if (jp < jpe && *jp == '}') { jp++; return jobjv(o); }
        for (;;) {
            jws();
            if (jp >= jpe || *jp != '"') jbad();
            struct jstr *k = js_atom(jstring());
            jws();
            if (jp >= jpe || *jp != ':') jbad();
            jp++;
            jv v = jvalue(depth + 1);
            if (js_index_of(k) >= 0) js_set(jobjv(o), k, v); else js_def(o, k, v, 0);
            jws();
            if (jp < jpe && *jp == ',') { jp++; continue; }
            if (jp < jpe && *jp == '}') { jp++; return jobjv(o); }
            jbad();
        }
    }
    if (c == '[') {
        jp++;
        struct jobj *a = js_arr_new(0);
        jws();
        if (jp < jpe && *jp == ']') { jp++; return jobjv(a); }
        for (;;) {
            js_arr_push(a, jvalue(depth + 1));
            jws();
            if (jp < jpe && *jp == ',') { jp++; continue; }
            if (jp < jpe && *jp == ']') { jp++; return jobjv(a); }
            jbad();
        }
    }
    if (c == '"') return jstrv(jstring());
    if (c == 't' && jpe - jp >= 4 && !memcmp(jp, "true", 4)) { jp += 4; return js_true; }
    if (c == 'f' && jpe - jp >= 5 && !memcmp(jp, "false", 5)) { jp += 5; return js_false; }
    if (c == 'n' && jpe - jp >= 4 && !memcmp(jp, "null", 4)) { jp += 4; return js_null; }
    if (c == '-' || (c >= '0' && c <= '9')) {
        extern f64 js_parse_num(const char *s, int len, int *used);
        int neg = c == '-';
        if (neg) jp++;
        if (jp + 1 < jpe && *jp == '0' && jp[1] >= '0' && jp[1] <= '9') jbad();   /* (4.7) 01 — не число JSON */
        int used; f64 v = js_parse_num(jp, jpe - jp, &used);
        if (!used) jbad();
        jp += used;
        return jnum(neg ? -v : v);
    }
    jbad();
    return js_undef;
}
jv js_json_parse(struct jstr *s)
{
    jp = s->d; jpe = s->d + s->len;
    jv v = jvalue(0);
    jws();
    if (jp < jpe) jbad();
    return v;
}
static jv revive(jv holder, struct jstr *key, jv fn)
{
    JS_SP_CHECK();
    jv v = js_get(holder, key);
    if (v.t == JO) {
        jv ks = js_keys(v, 1);
        for (int i = 0; i < ks.u.o->alen; i++) {
            struct jstr *k = js_atom(ks.u.o->a[i].u.s);
            jv nv = revive(v, k, fn);
            if (nv.t == JU) js_del(v.u.o, k); else js_set(v, k, nv);
        }
    }
    jv args[2] = { jstrv(key), v };
    return js_call(fn, holder, args, 2);
}
NATIVE(json_parse_n)
{
    UNUSED; jv v = js_json_parse(js_tostr(ARG(0)));
    if (js_callable(ARG(1))) {
        struct jobj *h = js_obj_new(P_Object, C_OBJ);
        js_def_c(h, "", v, 0);
        return revive(jobjv(h), js_atom_c(""), ARG(1));
    }
    return v;
}
NATIVE(json_stringify_n)
{
    UNUSED; jv saved = json_replacer;
    json_replacer = ARG(1);
    jv r = js_json_stringify(ARG(0), ARG(2));
    json_replacer = saved;
    return r;
}

void js_json_init(void)
{
    json_replacer = js_undef;
    js_root_add(&json_replacer);
    struct jobj *J = js_obj_new(P_Object, C_OBJ);
    js_def_c(js_global, "JSON", jobjv(J), P_HIDE);
    js_method(J, "parse", json_parse_n, 2);
    js_method(J, "stringify", json_stringify_n, 3);
}

void js_re_init(void)
{
    rcn = 0; rnext = 0;
    struct jobj *R = js_fn_native("RegExp", re_ctor, 2, js_undef);
    js_def_c(R, "prototype", jobjv(P_RegExp), P_HIDE);
    js_def_c(P_RegExp, "constructor", jobjv(R), P_HIDE);
    js_def_c(js_global, "RegExp", jobjv(R), P_HIDE);
    js_method(P_RegExp, "exec", re_exec, 1);
    js_method(P_RegExp, "test", re_test, 1);
    js_method(P_RegExp, "toString", re_tostring, 0);
}
