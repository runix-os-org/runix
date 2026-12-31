/* Runix JS: окно браузера — location, history, navigator, fetch, XMLHttpRequest,
   localStorage, alert; и связь с браузером Runix (страница, щелчки, таймеры, поля) */
#include "js.h"

#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data

static char page_url[400];
static char nav_url[400];
static int nav_kind;                                     /* 1 — перейти на nav_url, 2 — назад */
struct jstr *js_cookie;
const char *js_page_url(void) { return page_url; }

/* ---------- адреса ---------- */
static int scheme_len(const char *u)
{
    int i = 0;
    while (u[i] && ((u[i] >= 'a' && u[i] <= 'z') || (u[i] >= 'A' && u[i] <= 'Z') || (i && ((u[i] >= '0' && u[i] <= '9') || u[i] == '+' || u[i] == '-' || u[i] == '.')))) i++;
    return i && u[i] == ':' ? i + 1 : 0;
}
static void resolve_to(const char *rel, const char *base, char *out, int max)
{
    int bl = strlen(base);
    if (bl > 2000) { ksprintf_n(out, max, "%s", rel); return; }   /* (4.6) длинная основа: писали мимо tmp */
    while (*rel == ' ' || *rel == '\n' || *rel == '\t') rel++;
    if (scheme_len(rel)) { ksprintf_n(out, max, "%s", rel); return; }
    int sl = scheme_len(base);
    if (rel[0] == '/' && rel[1] == '/') { ksprintf_n(out, max, "%s", base); out[sl < max ? sl : max - 1] = 0; ksprintf_n(out + strlen(out), max - strlen(out), "%s", rel); return; }
    int hs = sl + (base[sl] == '/' && base[sl + 1] == '/' ? 2 : 0), he = hs;
    while (he < bl && base[he] != '/' && base[he] != '?' && base[he] != '#') he++;
    char tmp[2048];
    if (rel[0] == '/') ksprintf(tmp, "%s", base), tmp[he] = 0, ksprintf_n(tmp + he, sizeof(tmp) - he, "%s", rel);
    else if (rel[0] == '#') {
        ksprintf(tmp, "%s", base);
        char *h = tmp; while (*h && *h != '#') h++; *h = 0;
        ksprintf_n(h, sizeof(tmp) - (h - tmp), "%s", rel);
    } else if (rel[0] == '?') {
        ksprintf(tmp, "%s", base);
        char *q = tmp + he; while (*q && *q != '?' && *q != '#') q++; *q = 0;
        ksprintf_n(q, sizeof(tmp) - (q - tmp), "%s", rel);
    } else if (!rel[0]) { ksprintf(tmp, "%s", base); char *h = tmp; while (*h && *h != '#') h++; *h = 0; }
    else {
        ksprintf(tmp, "%s", base);
        int e = he, last = he;
        while (e < bl && tmp[e] != '?' && tmp[e] != '#') { if (tmp[e] == '/') last = e; e++; }
        if (last == he) { tmp[he] = '/'; last = he; }
        tmp[last + 1] = 0;
        ksprintf_n(tmp + last + 1, sizeof(tmp) - last - 1, "%s", rel);
    }
    /* убрать ./ и ../ в пути */
    int ps = he, k = ps, o = ps;
    char *t = tmp;
    while (t[k] && t[k] != '?' && t[k] != '#') {
        if (t[k] == '/' && t[k + 1] == '.' && (t[k + 2] == '/' || !t[k + 2] || t[k + 2] == '?' || t[k + 2] == '#')) { k += 2; if (t[k] != '/') { t[o++] = '/'; } continue; }
        if (t[k] == '/' && t[k + 1] == '.' && t[k + 2] == '.' && (t[k + 3] == '/' || !t[k + 3] || t[k + 3] == '?' || t[k + 3] == '#')) {
            while (o > ps && t[o - 1] != '/') o--;
            if (o > ps) o--;
            k += 3;
            if (t[k] != '/') t[o++] = '/';
            continue;
        }
        t[o++] = t[k++];
    }
    while (t[k]) t[o++] = t[k++];
    t[o] = 0;
    ksprintf_n(out, max, "%s", tmp);
}
struct jstr *js_resolve(struct jstr *rel)
{
    char out[2048];
    resolve_to(rel->d, page_url, out, sizeof out);
    return js_str_c(out);
}

/* ---------- скачивание ---------- */
extern int web_fetch(const char *u, u8 **data);
static int fetch_text(const char *u, struct jstr **out)
{
    u8 *d;
    if (!memcmp(u, "data:", 5)) {                        /* data:,текст */
        const char *c = u; while (*c && *c != ',') c++;
        if (!*c) return -1;
        *out = js_str_c(c + 1);
        return 200;
    }
#ifdef JS_HOST
    (void)d;
    {   /* проверка на Mac: адрес -> файл по списку JST_MAP ("адрес файл" в строке) */
        const char *mp = getenv("JST_MAP"); FILE *f = mp ? fopen(mp, "r") : 0;
        char line[4096];
        while (f && fgets(line, sizeof line, f)) {
            char *sp = strchr(line, ' '); if (!sp) continue; *sp = 0;
            char *fn = sp + 1; fn[strcspn(fn, "\r\n")] = 0;
            if (strcmp(line, u)) continue;
            fclose(f);
            FILE *g = fopen(fn, "rb"); if (!g) return -1;
            fseek(g, 0, SEEK_END); long sz = ftell(g); fseek(g, 0, SEEK_SET);
            char *b = malloc(sz + 1); fread(b, 1, sz, g); fclose(g);
            *out = js_str_new(b, (int)sz); free(b);
            return 200;
        }
        if (f) fclose(f);
        if (mp && !strncmp(u, "https://", 8) && !strchr(u, '\'') && strlen(u) < 3000) {   /* скачать (только проверка на Mac) */
            static int cnt; char fn[64], cmd[4000];
            { extern int access(const char *, int); do ksprintf(fn, "dl%d.bin", ++cnt); while (access(fn, 0) == 0); }   /* не затирать уже скачанные */
            snprintf(cmd, sizeof cmd, "curl -s -L -A \"${JST_UA:-Runix/4.0}\" -o %s '%s'", fn, u);
            printf("host: download %s\n", u);
            if (system(cmd) == 0) {
                FILE *m = fopen(mp, "a"); if (m) { fprintf(m, "%s %s\n", u, fn); fclose(m); }
                FILE *g = fopen(fn, "rb");
                if (g) { fseek(g, 0, SEEK_END); long sz = ftell(g); fseek(g, 0, SEEK_SET);
                    char *b = malloc(sz + 1); fread(b, 1, sz, g); fclose(g); *out = js_str_new(b, (int)sz); free(b); return 200; }
            }
        }
        printf("host: no file for %s\n", u);
        *out = js_atom_c(""); return -1;
    }
#else
    /* (4.0) скрипты и fetch — до 16 МБ (у YouTube скрипт на 9,7 МБ): в большой буфер */
    extern int web_fetch_big(const char *u, u8 **data);
    int n = web_fetch_big(u, &d);
    if (n < 0) return -1;
    *out = js_str_new((const char *)d, n);
    return 200;
#endif
}

/* ---------- __rjs: помощники для начального скрипта ---------- */
NATIVE(r_url) { UNUSED; return jstrv(js_str_c(page_url)); }
NATIVE(r_nav)
{
    UNUSED; char out[400];
    resolve_to(js_tostr(ARG(0))->d, page_url, out, sizeof out);
    ksprintf(nav_url, "%s", out); nav_kind = 1;
    return js_undef;
}
NATIVE(r_back) { UNUSED; nav_kind = 2; return js_undef; }
NATIVE(r_seturl) { UNUSED; char out[400]; resolve_to(js_tostr(ARG(0))->d, page_url, out, sizeof out); ksprintf(page_url, "%s", out); return js_undef; }
NATIVE(r_resolve) { UNUSED; char out[2048]; resolve_to(js_tostr(ARG(0))->d, ARG(1).t == JU ? page_url : js_tostr(ARG(1))->d, out, sizeof out); return jstrv(js_str_c(out)); }
#ifdef JS_HOST
static int host_post(const char *u, const u8 *b, int bl, const char *ct, const char *hx, struct jstr **out)
{   /* проверка на Mac: POST через curl */
    static int cnt; char fn[64], bf[64], cmd[4400];
    ksprintf(fn, "post%d.bin", ++cnt); ksprintf(bf, "post%d.req", cnt);
    FILE *f = fopen(bf, "wb"); if (!f) return -1; fwrite(b, 1, bl, f); fclose(f);
    if (strchr(u, '\'') || strlen(u) > 3000) return -1;
    char hs[2000]; int hl = 0; hs[0] = 0;
    for (const char *q = hx; *q && hl < 1900; ) {   /* "K: V\r\n..." -> -H 'K: V' (без Content-Type: он отдельно) */
        const char *e = strstr(q, "\r\n"); if (!e) break;
        if (strncasecmp(q, "content-type:", 13) && !memchr(q, '\'', e - q)) hl += snprintf(hs + hl, sizeof hs - hl, " -H '%.*s'", (int)(e - q), q);
        q = e + 2;
    }
    snprintf(cmd, sizeof cmd, "curl -s -L -A \"${JST_UA:-Runix/4.0}\" -H 'Content-Type:%s%s'%s --data-binary @%s -D %s.hdr -o %s '%s'", ct[0] ? " " : "", ct, hs, bf, fn, fn, u);
    printf("host: POST %s (%d bytes) -> %s\n", u, bl, fn);
    if (system(cmd)) return -1;
    FILE *g = fopen(fn, "rb"); if (!g) return -1;
    fseek(g, 0, SEEK_END); long sz = ftell(g); fseek(g, 0, SEEK_SET);
    char *d = malloc(sz + 1); fread(d, 1, sz, g); fclose(g); *out = js_str_new(d, (int)sz); free(d);
    int code = 200; char hn[80]; ksprintf(hn, "%s.hdr", fn);
    FILE *h = fopen(hn, "rb");
    if (h) { char ln[300]; while (fgets(ln, sizeof ln, h)) if (!strncmp(ln, "HTTP/", 5)) { char *sp = strchr(ln, ' '); if (sp) code = atoi(sp + 1); } fclose(h); }
    return code;
}
#else
extern int web_fetch_post(const char *u, const u8 *body, int len, const char *ctype, const char *hdrs, u8 **data);
#endif
/* __r.fetch(адрес, метод, тело, Content-Type): GET/HEAD или (4.4) POST/PUT с телом — строкой или байтами */
NATIVE(r_fetch)
{
    UNUSED; struct jstr *u = js_tostr(ARG(0)), *m = js_tostr(ARG(1));
    char full[2048]; resolve_to(u->d, page_url, full, sizeof full);   /* (4.4) было 800: адрес видео YouTube обрезался -> 403 */
    if ((full[0] | 32) == 'f' && (full[1] | 32) == 'i' && (full[2] | 32) == 'l' && (full[3] | 32) == 'e' && full[4] == ':') return js_null;   /* (4.6) сайт читал бы файлы с диска */
    struct jstr *body;
    int st;
    if (m->len && strcmp(m->d, "GET") && strcmp(m->d, "HEAD")) {
        const u8 *b = (const u8 *)""; int bl = 0;
        if (ARG(2).t == JS) { struct jstr *bs = js_tostr(ARG(2)); b = (const u8 *)bs->d; bl = bs->len; }
        else if (ARG(2).t != JU && ARG(2).t != JN) { bl = js_bytes_of(ARG(2), &b); if (bl < 0) { struct jstr *bs = js_tostr(ARG(2)); b = (const u8 *)bs->d; bl = bs->len; } }
        /* (4.4) как любой браузер (стандарт Fetch): Origin и Referer — адрес ЭТОЙ страницы (не выдумка) */
        static char hx[1700]; char org[200]; int ol = 0;
        { const char *q = page_url; int sl = 0; while (q[sl] && q[sl] != ':') sl++;
          if (q[sl] == ':' && q[sl + 1] == '/' && q[sl + 2] == '/') { const char *e2 = q + sl + 3; while (*e2 && *e2 != '/' && *e2 != '?' && *e2 != '#') e2++; ol = (int)(e2 - q); if (ol > 190) ol = 0; } }
        memcpy(org, page_url, ol); org[ol] = 0;
        int same = ol && !strncmp(full, org, ol) && (full[ol] == '/' || full[ol] == 0 || full[ol] == '?');
        const char *uh = ARG(4).t == JS ? js_tostr(ARG(4))->d : "";
        if (ol && (!memcmp(org, "https://", 8) || !memcmp(org, "http://", 7)))
            ksprintf_n(hx, sizeof hx, "Origin: %s\r\nReferer: %s%s\r\n%.1500s", org, same ? page_url : org, same ? "" : "/", uh);
        else ksprintf_n(hx, sizeof hx, "%.1500s", uh);
        char ct[120]; ct[0] = 0;
        if (ARG(3).t == JS) ksprintf_n(ct, sizeof ct, "%s", js_tostr(ARG(3))->d);
        if (!ct[0] && ARG(2).t == JS) ksprintf(ct, "text/plain;charset=UTF-8");   /* (4.4) у байтов — без Content-Type, как в браузерах */
#ifdef JS_HOST
        st = host_post(full, b, bl, ct, hx, &body);
#else
        u8 *d; int n = web_fetch_post(full, b, bl, ct, hx, &d);
        if (n >= 0) { body = js_str_new((const char *)d, n); st = 200; }
        else if (http_last_status >= 200 && http_last_status < 600) { body = js_atom_c(""); st = http_last_status; }   /* (4.4) 403 и т.п. — ответ, а не сбой сети */
        else st = -1;
#endif
    } else st = fetch_text(full, &body);
    if (st < 0) return js_null;
    struct jobj *r = js_arr_new(2);
    js_arr_push(r, jnum(st)); js_arr_push(r, jstrv(body));
    return jobjv(r);
}
#ifdef JS_HOST
NATIVE(r_hlog) { UNUSED; printf("HLOG %s\n", js_tostr(ARG(0))->d); return js_undef; }
#endif
NATIVE(r_now) { UNUSED; return jnum((f64)timer_ticks() * 10); }
static void store_path(char *p, int max)
{
    char host[80]; int k = 0;
    const char *s = page_url + scheme_len(page_url);
    while (*s == '/') s++;
    while (*s && *s != '/' && *s != ':' && *s != '?' && k < 79) { char c = *s++; host[k++] = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ? c : '_'; }
    host[k] = 0;
    if (!k) ksprintf(host, "local");
#ifdef JS_HOST
    ksprintf_n(p, max, "/tmp/rjs_%s.json", host);
#else
    const char *u = user_name();
    if (u[0]) ksprintf_n(p, max, "/home/%s/.webstore/%s", u, host); else ksprintf_n(p, max, "/.webstore/%s", host);
#endif
}
NATIVE(r_sload)
{
    UNUSED;
#ifdef JS_HOST
    return jstrv(js_atom_c(""));
#else
    char p[200]; store_path(p, sizeof p);
    static char buf[65536];
    int n2 = fs_read_file(p, buf, sizeof buf - 1);
    if (n2 <= 0) return jstrv(js_atom_c(""));
    return jstrv(js_str_new(buf, n2));
#endif
}
NATIVE(r_ssave)
{
    UNUSED; struct jstr *s = js_tostr(ARG(0));
    if (s->len > 65000) js_throw_err("QuotaExceededError", "localStorage is full (64 KB in Runix)");
#ifndef JS_HOST
    char p[200], dir[200]; store_path(p, sizeof p);
    ksprintf(dir, "%s", p);
    char *sl = dir + strlen(dir); while (sl > dir && *sl != '/') sl--; *sl = 0;
    u32 sz; if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    fs_write_file(p, s->d, s->len);
#endif
    return js_undef;
}
static void say(const char *head, jv v)
{
    char t[240], c[240];
    struct jstr *s = js_tostr(v);
    ksprintf(t, "%s%s", head, s->d);
#ifdef JS_HOST
    (void)c; printf("%s\n", t);
#else
    utf8_to_codes(t, c, sizeof c);
    notify(c);
#endif
}
NATIVE(g_alert) { UNUSED; say("", ARG(0)); return js_undef; }
NATIVE(g_confirm) { UNUSED; say("? ", ARG(0)); return js_true; }
NATIVE(g_prompt) { UNUSED; say("? ", ARG(0)); return n > 1 ? jstrv(js_tostr(a[1])) : jstrv(js_atom_c("")); }

/* ---------- (4.4) <video> и MediaSource: ролик играет плеер Runix (video.c) ---------- */
#ifdef JS_HOST
static int video_js(int op, int arg) { (void)arg; return op == 10; }
static unsigned host_len[2]; static int video_mse_append(int k, const u8 *d, u32 n) { (void)d; if (host_len[k] + n > (k ? 0x80000u : 0x600000u)) return -2; host_len[k] += n; printf("host mse %d +%u = %u\n", k, n, host_len[k]); return 0; }
static void video_open_inline(const char *u, const char *k) { (void)u; (void)k; }
#else
int video_js(int op, int arg);
int video_mse_append(int k, const u8 *d, u32 n);
#endif
int js_bytes_of(jv v, const u8 **p);
NATIVE(r_vid) { UNUSED; return jnum(video_js((int)js_tonum(ARG(0)), (int)js_tonum(ARG(1)))); }
NATIVE(r_mse)                                           /* __r.mse(кольцо, байты): 0, -1 (не тот формат), -2 (полно) */
{
    UNUSED; const u8 *p; jv d = ARG(1);
    if (d.t == JO && d.u.o->cls != C_ABUF && d.u.o->cls != C_TA && d.u.o->cls != C_DV) d = js_get_c(d, "buffer");
    int len = js_bytes_of(d, &p);
    if (len < 0) js_throw_err("TypeError", "appendBuffer: need an ArrayBuffer or a typed array");
    return jnum(video_mse_append((int)js_tonum(ARG(0)), p, (u32)len));
}
NATIVE(r_vplay)                                         /* __r.vplay(src): играть на странице (ключ — как у ссылки) */
{
    UNUSED; struct jstr *s = js_tostr(ARG(0));
    char key[160], full[400];
    ksprintf_n(key, sizeof key, "%s", s->d);
    if (!memcmp(s->d, "blob:", 5)) ksprintf_n(full, sizeof full, "%s", s->d); else resolve_to(s->d, page_url, full, sizeof full);
    video_open_inline(full, key);
#ifndef JS_HOST
    desk_redraw();
#endif
    return js_undef;
}
static const char prelude_media[] =
/* (4.7) чего не хватало сайтам: методы массивов ES2023, Reflect, части Math, structuredClone со всеми видами данных */
"(()=>{const D=(o,m)=>{for(const k of Object.keys(m))if(!(k in o))Object.defineProperty(o,k,{value:m[k],writable:true,configurable:true,enumerable:false})},A=Array.prototype;"
"D(A,{toSorted(f){return this.slice().sort(f)},toReversed(){return this.slice().reverse()},toSpliced(...a){const r=this.slice();r.splice(...a);return r},"
"with(i,v){const r=this.slice(),n=r.length;i=Math.trunc(i)||0;if(i<0)i+=n;if(i<0||i>=n)throw new RangeError('Invalid index');r[i]=v;return r},"
"copyWithin(t,s,e){const n=this.length,F=(x,d)=>{x=x===undefined?d:Math.trunc(x)||0;return x<0?Math.max(n+x,0):Math.min(x,n)};t=F(t,0);const c=this.slice(F(s,0),F(e,n));for(let i=0;i<c.length&&t+i<n;i++)this[t+i]=c[i];return this}});"
"D(Object,{groupBy(l,f){const r={};let i=0;for(const x of l){const k=f(x,i++);(r[k]||(r[k]=[])).push(x)}return r},"
"getOwnPropertyDescriptors(o){const r={};for(const k of Object.getOwnPropertyNames(o))r[k]=Object.getOwnPropertyDescriptor(o,k);return r},isExtensible(o){return !Object.isFrozen(o)},isSealed(o){return Object.isFrozen(o)}});"
"D(Map,{groupBy(l,f){const r=new Map();let i=0;for(const x of l){const k=f(x,i++);if(r.has(k))r.get(k).push(x);else r.set(k,[x])}return r}});"
"D(Promise,{withResolvers(){const r={};r.promise=new Promise((a,b)=>{r.resolve=a;r.reject=b});return r}});"
"D(Math,{imul(a,b){a|=0;b|=0;return((a&65535)*(b&65535)+((((a>>>16)*(b&65535)+(a&65535)*(b>>>16))&65535)*65536))|0},"
"clz32(x){x=x>>>0;let n=32;while(x){n--;x=x>>>1}return n},sinh(x){return(Math.exp(x)-Math.exp(-x))/2},cosh(x){return(Math.exp(x)+Math.exp(-x))/2},"
"tanh(x){if(x>20)return 1;if(x<-20)return -1;const a=Math.exp(x),b=Math.exp(-x);return(a-b)/(a+b)},asinh(x){return x===0||!isFinite(x)?x:x<0?-Math.log(-x+Math.sqrt(x*x+1)):Math.log(x+Math.sqrt(x*x+1))},"
"acosh(x){return Math.log(x+Math.sqrt(x*x-1))},atanh(x){return Math.log((1+x)/(1-x))/2},"
"log1p(x){return Math.abs(x)<1e-5?x-x*x/2:Math.log(1+x)},expm1(x){return Math.abs(x)<1e-5?x+x*x/2:Math.exp(x)-1}});"
"if(!('Reflect'in globalThis))Object.defineProperty(globalThis,'Reflect',{writable:true,configurable:true,value:{get(o,k,r){return o[k]},set(o,k,v){o[k]=v;return true},has(o,k){return k in o},deleteProperty(o,k){return delete o[k]},"
"ownKeys(o){return Object.getOwnPropertyNames(o)},apply(f,t,a){return Function.prototype.apply.call(f,t,a)},construct(f,a,n){const o=new f(...a);if(n&&n!==f)Object.setPrototypeOf(o,n.prototype);return o},"
"getPrototypeOf(o){return Object.getPrototypeOf(o)},setPrototypeOf(o,p){Object.setPrototypeOf(o,p);return true},defineProperty(o,k,d){try{Object.defineProperty(o,k,d);return true}catch(e){return false}},"
"getOwnPropertyDescriptor(o,k){return Object.getOwnPropertyDescriptor(o,k)},isExtensible(o){return Object.isExtensible(o)},preventExtensions(o){Object.preventExtensions(o);return true}}});"
"const X=AggregateError;globalThis.AggregateError=function AggregateError(l,m,o){const e=new X(m,o);e.errors=[...l];return e};globalThis.AggregateError.prototype=X.prototype;X.prototype.constructor=globalThis.AggregateError;"
"globalThis.structuredClone=v=>{const m=new Map(),C=v=>{if(typeof v==='function')throw new DOMException('The object could not be cloned.','DataCloneError');if(v===null||typeof v!=='object')return v;if(m.has(v))return m.get(v);let r;"
"if(v instanceof Date)return new Date(v.getTime());if(v instanceof RegExp)return new RegExp(v.source,v.flags);if(v instanceof ArrayBuffer)return v.slice(0);if(ArrayBuffer.isView(v))return v.slice?v.slice():v;"
"if(v instanceof Map){r=new Map();m.set(v,r);for(const[a,b]of v)r.set(C(a),C(b));return r}if(v instanceof Set){r=new Set();m.set(v,r);for(const a of v)r.add(C(a));return r}"
"if(v instanceof Error){r=new v.constructor(v.message);r.stack=v.stack;return r}r=Array.isArray(v)?[]:{};m.set(v,r);if(Array.isArray(v))r.length=v.length;for(const k of Object.keys(v))r[k]=C(v[k]);return r};return C(v)};"
"})();"
/* (4.4) Intl — самое простое (плееру YouTube нужен для создания), английский вид; SVG-атрибуты с пространством имён */
"(()=>{const L=l=>Array.isArray(l)?l[0]:l||'en-US',S=c=>{c.supportedLocalesOf=l=>l==null?[]:[].concat(l);return c},"
"R=(t,o,x)=>Object.assign({locale:t._l,numberingSystem:'latn'},x,t._o);"
"const RU=l=>/^(ru|uk|be)/.test(String(l||'')),CUR={USD:'$',EUR:'€',GBP:'£',JPY:'¥',CNY:'CN¥',RUB:'₽',UAH:'₴',KZT:'₸',INR:'₹',KRW:'₩'};"
/* (4.7) 1,234.50 и $1,234.50; по-русски — 1 234,50 и 1 234,50 ₽ */
"class NumberFormat{constructor(l,o){this._l=L(l);this._o=o||{}}format(n){const o=this._o,ru=RU(this._l),cu=o.style==='currency';n=Number(n);if(n!==n)return'NaN';if(o.style==='percent')n*=100;const ng=n<0;n=Math.abs(n);"
"if(n===Infinity)return(ng?'-':'')+'∞';let mn=o.minimumFractionDigits!=null?+o.minimumFractionDigits:cu&&o.maximumFractionDigits==null&&o.currency!=='JPY'&&o.currency!=='KRW'?2:0,"
"mx=o.maximumFractionDigits!=null?+o.maximumFractionDigits:cu?(o.currency==='JPY'||o.currency==='KRW'?0:2):o.style==='percent'?0:3,sf='';if(mx<mn)mx=mn;"
"if(o.notation==='compact'){for(const[v,k]of[[1e12,ru?' трлн':'T'],[1e9,ru?' млрд':'B'],[1e6,ru?' млн':'M'],[1e3,ru?' тыс.':'K']])if(n>=v){n/=v;sf=k;break}mn=0;mx=n<10&&(sf||n%1)?1:0}"
"let s=o.maximumSignificantDigits?String(Number(n.toPrecision(o.maximumSignificantDigits))):n.toFixed(Math.min(20,mx)),d=s.indexOf('.'),i=d<0?s:s.slice(0,d),f=d<0?'':s.slice(d+1);while(f.length>mn&&f[f.length-1]==='0')f=f.slice(0,-1);"
"i=i.padStart(o.minimumIntegerDigits||1,'0');if(o.useGrouping!==false&&!(ru&&i.length<5))i=i.replace(/\\B(?=(\\d{3})+$)/g,ru?'\\u00a0':',');s=i+(f?(ru?',':'.')+f:'')+sf;const c=o.currencyDisplay==='code'?o.currency:CUR[o.currency]||o.currency;"
"if(cu)s=ru?s+'\\u00a0'+c:c+(c.length>1&&/[A-Z]$/.test(c)?'\\u00a0':'')+s;else if(o.style==='percent')s+=ru?'\\u00a0%':'%';else if(o.style==='unit')s+=' '+(o.unit||'');"
"return(ng&&/[1-9]/.test(s)?'-':o.signDisplay==='always'||o.signDisplay==='exceptZero'&&n?'+':'')+s}formatToParts(n){return[{type:'integer',value:this.format(n)}]}resolvedOptions(){return R(this,this._o,{style:'decimal'})}}"
"const MO=[['January','February','March','April','May','June','July','August','September','October','November','December'],['января','февраля','марта','апреля','мая','июня','июля','августа','сентября','октября','ноября','декабря']],"
"MR=['январь','февраль','март','апрель','май','июнь','июль','август','сентябрь','октябрь','ноябрь','декабрь'],WD=[['Sunday','Monday','Tuesday','Wednesday','Thursday','Friday','Saturday'],['воскресенье','понедельник','вторник','среда','четверг','пятница','суббота']],WS=['вс','пн','вт','ср','чт','пт','сб'],p2=x=>String(x).padStart(2,'0');"
"class DateTimeFormat{constructor(l,o){this._l=L(l);this._o=o||{}}format(d){d=d===undefined?new Date():new Date(d);if(isNaN(d))throw new RangeError('Invalid time value');let o=this._o;const ru=RU(this._l),k=ru?1:0;"
"if(o.dateStyle||o.timeStyle){const q=o.dateStyle,t=o.timeStyle;o=Object.assign({},q==='short'?{year:'2-digit',month:ru?'2-digit':'numeric',day:ru?'2-digit':'numeric'}:q?{year:'numeric',month:q==='medium'?'short':'long',day:'numeric',weekday:q==='full'?'long':undefined}:{},t?{hour:'numeric',minute:'2-digit',second:t==='short'?undefined:'2-digit'}:{},{hour12:o.hour12})}"
"const any=o.year||o.month||o.day||o.weekday,tm=o.hour||o.minute||o.second;if(!any&&!tm)o=Object.assign({year:'numeric',month:ru?'2-digit':'numeric',day:ru?'2-digit':'numeric'},o);"
"const Y=d.getFullYear(),M=d.getMonth(),y=o.year?(o.year==='2-digit'?p2(Y%100):String(Y)):'',D=o.day?(o.day==='2-digit'?p2(d.getDate()):String(d.getDate())):'';let w='',s='';"
"if(o.weekday)w=o.weekday==='long'?WD[k][d.getDay()]:ru?WS[d.getDay()]:WD[0][d.getDay()].slice(0,o.weekday==='narrow'?1:3);"
"if(o.month==='long'||o.month==='short'||o.month==='narrow'){let m=o.month==='long'?(ru&&!D?MR[M]:MO[k][M]):ru?(M===4?'мая':MO[1][M].slice(0,M===8||M===10?4:3)+'.'):MO[0][M].slice(0,o.month==='narrow'?1:3);"
"s=/GB|AU|NZ/.test(this._l)?[D,m,y].filter(x=>x).join(' '):ru?[D,m,y&&(D?y+' г.':y+' г.')].filter(x=>x).join(' '):D?m+' '+D+(y?', '+y:''):m+(y?' '+y:'')}"
"else{const m=o.month?(o.month==='2-digit'?p2(M+1):String(M+1)):'';s=(ru?[D,m,y]:/GB|AU|NZ|FR|ES|IT/.test(this._l)?[p2(D),p2(m),y]:[m,D,y]).filter(x=>x&&x!=='00').join(ru||/^de/.test(this._l)?'.':'/')}"
"if(w)s=s?w+', '+s:w;if(o.hour||o.minute||o.second){const h=d.getHours(),h12=o.hour12!=null?o.hour12:o.hourCycle?o.hourCycle[1]==='1'||o.hourCycle==='h12':/US|^en$/.test(this._l),H=h12?h%12||12:h,a=[];"
"if(o.hour)a.push(o.hour==='2-digit'||!h12?p2(H):String(H));if(o.minute)a.push(p2(d.getMinutes()));if(o.second)a.push(p2(d.getSeconds()));let t=a.join(':');if(h12&&o.hour)t+=' '+(h<12?'AM':'PM');s=s?s+', '+t:t}return s}"
"formatToParts(d){return[{type:'literal',value:this.format(d)}]}formatRange(a,b){return this.format(a)+' - '+this.format(b)}"
"resolvedOptions(){return R(this,0,{calendar:'gregory',timeZone:this._o.timeZone||'UTC'})}}"
"{const Dp=Date.prototype,N=Number.prototype,nl=N.toLocaleString,T={hour:'numeric',minute:'2-digit',second:'2-digit'},DY={year:'numeric',month:'numeric',day:'numeric'};"
"const H=(n,f)=>{const g=Dp[n];Object.defineProperty(Dp,n,{value:function(l,o){if(isNaN(this))return'Invalid Date';return l===undefined&&!o?g.call(this):new DateTimeFormat(l||navigator.language,f(o||{},RU(l||navigator.language))).format(this)},writable:true,configurable:true})},"
"dy=r=>r?{year:'numeric',month:'2-digit',day:'2-digit'}:DY,hd=o=>o.year||o.month||o.day||o.weekday||o.dateStyle,ht=o=>o.hour||o.minute||o.second||o.timeStyle;"
"H('toLocaleDateString',(o,r)=>hd(o)?o:Object.assign({},dy(r),o));H('toLocaleTimeString',(o,r)=>ht(o)?o:Object.assign({},T,o));H('toLocaleString',(o,r)=>hd(o)||ht(o)?o:Object.assign({},dy(r),T,o));"
"Object.defineProperty(N,'toLocaleString',{value:function(l,o){return l===undefined&&!o?nl.call(this):new NumberFormat(l||navigator.language,o).format(this)},writable:true,configurable:true})}"
/* (4.7) escape/unescape: по байту на букву, unescape(encodeURIComponent(s)) — так сайты делают UTF-8 для btoa */
"globalThis.escape=s=>String(s).replace(/[^A-Za-z0-9@*_+\\-.\\/]/g,c=>{let r='';for(let i=0;i<c.length;i++){const u=c.charCodeAt(i);r+=u<256?'%'+u.toString(16).toUpperCase().padStart(2,'0'):'%u'+u.toString(16).toUpperCase().padStart(4,'0')}return r});"
"globalThis.unescape=s=>String(s).replace(/%u([0-9a-f]{4})|%([0-9a-f]{2})/gi,(m,a,b)=>String.fromCharCode(parseInt(a||b,16)));"
"class PluralRules{constructor(l,o){this._l=L(l);this._o=o||{}}select(n){return n===1?'one':'other'}resolvedOptions(){return R(this,0,{pluralCategories:['one','other']})}}"
"class Collator{constructor(l,o){this._l=L(l);this._o=o||{};this.compare=(a,b)=>{a=String(a);b=String(b);if(this._o.sensitivity==='base'||this._o.sensitivity==='accent'){a=a.toLowerCase();b=b.toLowerCase()}return a<b?-1:a>b?1:0}}resolvedOptions(){return R(this,0,{})}}"
"class RelativeTimeFormat{constructor(l,o){this._l=L(l);this._o=o||{}}format(v,u){u=String(u).replace(/s$/,'');const a=Math.abs(v),w=a+' '+u+(a===1?'':'s');return v<0||Object.is(v,-0)?w+' ago':'in '+w}"
"formatToParts(v,u){return[{type:'literal',value:this.format(v,u)}]}resolvedOptions(){return R(this,0,{})}}"
"class ListFormat{constructor(l,o){this._l=L(l);this._o=o||{}}format(a){a=[...a];const w=this._o.type==='disjunction'?' or ':' and ';return a.length<3?a.join(w):a.slice(0,-1).join(', ')+','+w+a[a.length-1]}}"
"class DisplayNames{constructor(l,o){this._l=L(l);this._o=o||{}}of(c){return String(c)}}"
"class Locale{constructor(t){t=String(t);this.baseName=t;const p=t.split('-');this.language=p[0];this.region=p.find((x,i)=>i&&/^[A-Z]{2}$/.test(x))}toString(){return this.baseName}maximize(){return this}minimize(){return this}}"
"const I={NumberFormat:S(NumberFormat),DateTimeFormat:S(DateTimeFormat),PluralRules:S(PluralRules),Collator:S(Collator),RelativeTimeFormat:S(RelativeTimeFormat),ListFormat:S(ListFormat),DisplayNames:S(DisplayNames),Locale,"
"getCanonicalLocales:l=>l==null?[]:[].concat(l).map(String),supportedValuesOf:()=>[]};"
"Object.defineProperty(globalThis,'Intl',{value:I,writable:true,configurable:true});"
"const E=Element.prototype,ln=n=>String(n).replace(/^.*:/,'');"
"E.setAttributeNS=function(ns,n,v){this.setAttribute(String(n),v)};E.getAttributeNS=function(ns,n){const v=this.getAttribute(n);return v!=null?v:this.getAttribute('xlink:'+n)};"
"E.hasAttributeNS=function(ns,n){return this.getAttributeNS(ns,n)!=null};E.removeAttributeNS=function(ns,n){this.removeAttribute(n);this.removeAttribute('xlink:'+n)};void ln})();"
"(()=>{const V=(o,a)=>__r.vid(o,a||0);"
"class TimeRanges{constructor(r){this._r=r||[];this.length=this._r.length}start(i){if(i>=this.length)throw new DOMException('index','IndexSizeError');return this._r[i][0]}end(i){if(i>=this.length)throw new DOMException('index','IndexSizeError');return this._r[i][1]}}"
"const fire=(o,t)=>{const e=new Event(t);const h=o['on'+t];if(typeof h==='function'&&!(o instanceof Node))h.call(o,e);o.dispatchEvent(e)};"
"const ok=t=>{t=String(t).toLowerCase().trim();if(!/^(video|audio)\\/mp4\\b/.test(t))return false;const c=/codecs\\s*=\\s*\"?([^\";]*)/.exec(t);"
"return !c||c[1].split(',').every(x=>/^\\s*(avc1|avc3|mp4a)\\b/.test(x))};"
"class SourceBuffer extends EventTarget{constructor(ms,k){super();this._ms=ms;this._k=k;this.updating=false;this.mode='segments';this.timestampOffset=0;this.appendWindowStart=0;this.appendWindowEnd=Infinity;"
"this.onupdatestart=this.onupdate=this.onupdateend=this.onerror=this.onabort=null}"
"get buffered(){const r=[];for(let i=0;i<8;i++){const e=V(13,this._k|i<<1);if(e<=0)break;r.push([V(14,this._k|i<<1)/1000,e/1000])}return new TimeRanges(r)}"
"appendBuffer(d){if(this.updating)throw new DOMException('This SourceBuffer is still processing an appendBuffer or remove operation.','InvalidStateError');"
"if(this._ms.readyState==='ended')this._ms._set('open');if(this._ms.readyState!=='open')throw new DOMException('The MediaSource is not open.','InvalidStateError');"
"const r=__r.mse(this._k,d);if(r===-2)throw new DOMException('The SourceBuffer is full (Runix keeps about 6 MB ahead).','QuotaExceededError');"
"this.updating=true;fire(this,'updatestart');setTimeout(()=>{this.updating=false;if(r<0){fire(this,'error');fire(this,'updateend');this._ms.endOfStream('decode');return}fire(this,'update');fire(this,'updateend')},0)}"
"remove(a,b){if(this.updating)throw new DOMException('busy','InvalidStateError');V(16,Math.round(a*1000));V(17+this._k,b<2e6?Math.round(b*1000):2e9);this.updating=true;fire(this,'updatestart');setTimeout(()=>{this.updating=false;fire(this,'update');fire(this,'updateend')},0)}"
"abort(){if(this.updating){this.updating=false;fire(this,'abort');fire(this,'updateend')}}changeType(t){if(!ok(t))throw new DOMException('Runix plays only H.264 / AAC in MP4','NotSupportedError')}}"
"class MediaSource extends EventTarget{constructor(){super();this.readyState='closed';this.sourceBuffers=[];this.activeSourceBuffers=this.sourceBuffers;this._d=NaN;"
"this.onsourceopen=this.onsourceended=this.onsourceclose=null}"
"static isTypeSupported(t){return ok(t)}"
"get duration(){return this._d}set duration(v){v=+v;if(this.readyState!=='open')throw new DOMException('The MediaSource is not open.','InvalidStateError');this._d=v;V(12,isFinite(v)&&v>0?Math.round(v*1000):0);if(this._el)fire(this._el,'durationchange')}"
"addSourceBuffer(t){if(this.readyState!=='open')throw new DOMException('The MediaSource is not open.','InvalidStateError');"
"if(!ok(t))throw new DOMException('Runix plays only H.264 / AAC in MP4: '+t,'NotSupportedError');const k=/^\\s*audio/i.test(t)?1:0;"
"if(this.sourceBuffers.some(b=>b._k===k))throw new DOMException('Runix: one video and one audio SourceBuffer','QuotaExceededError');const b=new SourceBuffer(this,k);this.sourceBuffers.push(b);return b}"
"removeSourceBuffer(b){const i=this.sourceBuffers.indexOf(b);if(i<0)throw new DOMException('not found','NotFoundError');this.sourceBuffers.splice(i,1)}"
"endOfStream(e){if(this.readyState!=='open')return;if(!e)V(11);this._set('ended')}"
"setLiveSeekableRange(){}clearLiveSeekableRange(){}"
"_set(s){if(this.readyState===s)return;this.readyState=s;fire(this,s==='open'?'sourceopen':s==='ended'?'sourceended':'sourceclose')}"
"_open(el){if(this.readyState!=='closed')return;if(!V(10)){if(el)fire(el,'error');return}this._el=el;setTimeout(()=>this._set('open'),0)}}"
"MediaSource.canConstructInDedicatedWorker=false;"
"let n=0;const objs={};"
"URL.createObjectURL=o=>{const u='blob:runix/'+(++n);objs[u]=o;return u};URL.revokeObjectURL=u=>{delete objs[u]};URL._obj=u=>objs[u];"
"const P=HTMLVideoElement.prototype,AP=HTMLAudioElement.prototype;let cur=null,tick=0,last=0;"
"const mine=el=>el===cur&&(V(0)&1);"
"const skd=el=>{if(el._sk&&!(V(0)&4)){el._sk=0;fire(el,'timeupdate');fire(el,'seeked')}};"
"const poll=()=>{if(!cur){clearInterval(tick);tick=0;return}const el=cur,s=V(0);"
"if(s&1){if(!el._ld){el._ld=1;fire(el,'loadedmetadata');fire(el,'loadeddata');fire(el,'canplay');fire(el,'canplaythrough')}"
"if(s&8){if(!el._end){el._end=1;fire(el,'pause');fire(el,'ended')}}else el._end=0;"
"const p=!!(s&2);if(p!==el._p){el._p=p;fire(el,p?'pause':'playing')}"
"const q=V(15);if(q>=0){const p=document.querySelector('#movie_player');if(p&&p.seekTo)p.seekTo(q/1000,true);else el.currentTime=q/1000}skd(el);"
"if(s&4){if(!el._w){el._w=1;fire(el,'waiting')}}else if(el._w){el._w=0;fire(el,'playing')}"
"const t=V(1);if(t!==last){last=t;fire(el,'timeupdate')}}};"
"const start=el=>{if(cur!==el){cur=el;el._ld=0;el._p=true;el._end=0;el._w=0}if(!tick)tick=setInterval(poll,250)};"
"const src=el=>el.getAttribute('src')||((el.querySelector&&el.querySelector('source'))||{getAttribute(){return''}}).getAttribute('src')||'';"
"for(const Q of[P]){"
"Object.defineProperty(Q,'src',{get(){const s=this.getAttribute('src');return s?(/^blob:/.test(s)?s:__r.resolve(s)):''},set(v){v=String(v);this.setAttribute('src',v);const o=objs[v];"
"if(o instanceof MediaSource){this._ms=o;o._open(this)}else this._ms=null},configurable:true});"
"Object.defineProperty(Q,'srcObject',{get(){return this._ms||null},set(o){if(o instanceof MediaSource)this.src=URL.createObjectURL(o);else{this._ms=null;this.removeAttribute('src')}},configurable:true});"
"Object.defineProperty(Q,'currentSrc',{get(){return this.src},configurable:true});"
"Object.defineProperty(Q,'currentTime',{get(){return mine(this)?V(1)/1000:this._ct||0},set(v){v=+v||0;if(mine(this)){V(5,Math.round(v*1000));this._sk=1;fire(this,'seeking');setTimeout(()=>skd(this),0)}else this._ct=v},configurable:true});"
"Object.defineProperty(Q,'duration',{get(){if(this._ms)return this._ms._d;return mine(this)?V(2)/1000:NaN},configurable:true});"
"Object.defineProperty(Q,'paused',{get(){return mine(this)?!!(V(0)&2):this!==cur||!(V(0)&32)},configurable:true});"
"Object.defineProperty(Q,'ended',{get(){return mine(this)&&!!(V(0)&8)},configurable:true});"
"Object.defineProperty(Q,'readyState',{get(){if(mine(this))return V(0)&4?2:4;return this._ms&&this._ms.sourceBuffers.length?1:0},configurable:true});"
"Object.defineProperty(Q,'networkState',{get(){return mine(this)?1:this.src?2:0},configurable:true});"
"Object.defineProperty(Q,'videoWidth',{get(){return this._ms||mine(this)?V(6):0},configurable:true});"
"Object.defineProperty(Q,'videoHeight',{get(){return this._ms||mine(this)?V(7):0},configurable:true});"
"Object.defineProperty(Q,'buffered',{get(){const b=this._ms&&this._ms.sourceBuffers;if(b&&b.length>1){const x=b[0].buffered._r,y=b[1].buffered._r,r=[];for(const p of x)for(const q of y){const s=Math.max(p[0],q[0]),e=Math.min(p[1],q[1]);if(e>s)r.push([s,e])}return new TimeRanges(r)}return b&&b[0]?b[0].buffered:new TimeRanges(mine(this)?[[0,V(2)/1000]]:[])},configurable:true});"
"Object.defineProperty(Q,'seekable',{get(){const d=this.duration;return new TimeRanges(d>0&&isFinite(d)?[[0,d]]:[])},configurable:true});"
"Object.defineProperty(Q,'played',{get(){return new TimeRanges([])},configurable:true});"
"Q.play=function(){const s=src(this);if(!s)return Promise.reject(new DOMException('The element has no supported sources.','NotSupportedError'));"
"start(this);if(mine(this))V(3);else __r.vplay(s);fire(this,'play');return Promise.resolve()};"
"Q.pause=function(){if(mine(this))V(4);else if(cur===this)cur=null;};"
"Q.load=function(){};Q.fastSeek=function(t){this.currentTime=t};"
"Q.canPlayType=function(t){t=String(t).toLowerCase();if(ok(t))return 'probably';if(/^(video|audio)\\/mp4$|^audio\\/(mpeg|mp3|wav|x-wav)$|mpegurl/.test(t))return 'maybe';return ''};"
"for(const k of['volume','playbackRate','defaultPlaybackRate'])Object.defineProperty(Q,k,{get(){return this['_'+k]===undefined?1:this['_'+k]},set(v){this['_'+k]=+v;fire(this,k==='volume'?'volumechange':'ratechange')},configurable:true});"
"for(const k of['muted','autoplay','loop','controls','playsInline','defaultMuted'])Object.defineProperty(Q,k,{get(){return this['_'+k]===undefined?this.hasAttribute(k.toLowerCase()):this['_'+k]},set(v){this['_'+k]=!!v},configurable:true});"
"Object.defineProperty(Q,'preload',{get(){return this.getAttribute('preload')||'auto'},set(v){this.setAttribute('preload',v)},configurable:true});"
"Object.defineProperty(Q,'error',{get(){return null},configurable:true});Object.defineProperty(Q,'seeking',{get(){return !!this._sk},configurable:true});"
"Q.HAVE_NOTHING=0;Q.HAVE_METADATA=1;Q.HAVE_CURRENT_DATA=2;Q.HAVE_FUTURE_DATA=3;Q.HAVE_ENOUGH_DATA=4}"
"window.MediaSource=MediaSource;window.SourceBuffer=SourceBuffer;window.TimeRanges=TimeRanges;window.SourceBufferList=Array;window.WebKitMediaSource=undefined})();";

static const char prelude[] =
"var __r=__rjs;"
"var __dec=s=>{try{return decodeURIComponent(s.replace(/\\+/g,' '))}catch(e){return s}};"
"class URLSearchParams{constructor(q){this._p=[];if(q&&typeof q==='object'){if(q._p)this._p=q._p.map(p=>[p[0],p[1]]);else for(const k in q)this._p.push([k,String(q[k])]);return}"
"q=String(q==null?'':q);if(q[0]==='?')q=q.slice(1);for(const s of q.split('&')){if(!s)continue;const i=s.indexOf('=');this._p.push([__dec(i<0?s:s.slice(0,i)),__dec(i<0?'':s.slice(i+1))])}}"
"get(k){const e=this._p.find(p=>p[0]===k);return e?e[1]:null}getAll(k){return this._p.filter(p=>p[0]===k).map(p=>p[1])}"
"has(k){return this._p.some(p=>p[0]===k)}set(k,v){this.delete(k);this._p.push([k,String(v)])}append(k,v){this._p.push([k,String(v)])}"
"delete(k){this._p=this._p.filter(p=>p[0]!==k)}toString(){return this._p.map(p=>encodeURIComponent(p[0])+'='+encodeURIComponent(p[1])).join('&')}"
"forEach(f){this._p.forEach(p=>f(p[1],p[0],this))}entries(){return this._p.map(p=>[p[0],p[1]])}keys(){return this._p.map(p=>p[0])}"
"values(){return this._p.map(p=>p[1])}get size(){return this._p.length}sort(){this._p.sort((a,b)=>a[0]<b[0]?-1:a[0]>b[0]?1:0)}[Symbol.iterator](){return this.entries()}}"
"class URL{constructor(u,b){u=String(u);if(b!==undefined)u=__r.resolve(u,String(b));"
"const m=/^([a-zA-Z][a-zA-Z0-9+.-]*:)(?:\\/\\/(?:([^@\\/?#]*)@)?(\\[[^\\]]*\\]|[^\\/?#:]*)(?::(\\d*))?)?([^?#]*)(\\?[^#]*)?(#.*)?$/.exec(u);"
"if(!m)throw new TypeError(\"Failed to construct 'URL': Invalid URL\");this.protocol=m[1].toLowerCase();this.username='';this.password='';"
"this.hostname=(m[3]||'').toLowerCase();this.port=m[4]||'';this.pathname=m[5]||(m[3]!==undefined?'/':'');this.searchParams=new URLSearchParams(m[6]||'');this.hash=m[7]&&m[7].length>1?m[7]:''}"
"get search(){const q=this.searchParams.toString();return q?'?'+q:''}set search(v){this.searchParams=new URLSearchParams(v)}"
"get host(){return this.hostname+(this.port?':'+this.port:'')}get origin(){return this.protocol+'//'+this.host}"
"get href(){return this.protocol+(this.hostname||this.protocol==='file:'?'//':'')+this.host+this.pathname+this.search+this.hash}set href(v){const u=new URL(v);for(const k of['protocol','hostname','port','pathname','searchParams','hash'])this[k]=u[k]}"
"toString(){return this.href}toJSON(){return this.href}static canParse(u,b){try{new URL(u,b);return true}catch(e){return false}}}"
"var location={get href(){return __r.url()},set href(v){__r.nav(String(v))},assign(v){__r.nav(String(v))},replace(v){__r.nav(String(v))},reload(){__r.nav(__r.url())},toString(){return __r.url()}};"
"for(const k of['protocol','host','hostname','port','pathname','search','hash','origin'])Object.defineProperty(location,k,{get(){return new URL(__r.url())[k]},"
"set(v){if(k==='hash'){__r.seturl(__r.url().replace(/#.*$/,'')+(String(v)[0]==='#'?'':'#')+v);return}const u=new URL(__r.url());u[k]=v;__r.nav(u.href)},enumerable:true});"
"document.location=location;"
"var history={length:1,state:null,back(){__r.back()},forward(){},go(n){if(n<0)__r.back()},pushState(s,t,u){this.state=s;if(u!=null)__r.seturl(String(u))},replaceState(s,t,u){this.state=s;if(u!=null)__r.seturl(String(u))},scrollRestoration:'auto'};"
"var navigator={userAgent:'Mozilla/5.0 (Runix 4.0; x86) RunixBrowser/4.0',appName:'Netscape',appVersion:'5.0 (Runix)',language:'ru-RU',languages:['ru-RU','ru','en-US','en'],"
"platform:'Runix',vendor:'',onLine:true,cookieEnabled:true,hardwareConcurrency:1,maxTouchPoints:0,doNotTrack:null,webdriver:false,"
"clipboard:{writeText(){return Promise.resolve()},readText(){return Promise.resolve('')}},sendBeacon(){return true},vibrate(){return false},"
"permissions:{query(){return Promise.resolve({state:'denied'})}},mediaDevices:undefined,geolocation:{getCurrentPosition(o,e){if(e)e({code:1,message:'denied'})},watchPosition(){return 0},clearWatch(){}}};"
"var screen={width:1024,height:768,availWidth:1024,availHeight:740,colorDepth:24,pixelDepth:24,orientation:{type:'landscape-primary',angle:0,addEventListener(){}}};"
"var innerWidth=1024,innerHeight=700,outerWidth=1024,outerHeight=768,devicePixelRatio=1,scrollX=0,scrollY=0,pageXOffset=0,pageYOffset=0,screenX=0,screenY=0,"
"name='',closed=false,opener=null,isSecureContext=true,frames=[],length=0,status='';var top=window,parent=window,frameElement=null;"
"function scrollTo(){}function scrollBy(){}function scroll(){}function focus(){}function blur(){}function print(){}function stop(){}function open(u){if(u)__r.nav(String(u));return null}function close(){}function postMessage(){}"
"function matchMedia(q){q=String(q);let ok=true;const W=1024;q.replace(/\\((min|max)-width:\\s*([\\d.]+)(px|em|rem)?\\)/g,(s,k,v,u)=>{v=parseFloat(v)*(u==='em'||u==='rem'?16:1);if(k==='min'?W<v:W>v)ok=false});"
"if(/prefers-color-scheme:\\s*dark|prefers-reduced-motion:\\s*reduce|hover:\\s*none|pointer:\\s*coarse|print|orientation:\\s*portrait/.test(q))ok=false;"
"return{matches:ok,media:q,onchange:null,addListener(){},removeListener(){},addEventListener(){},removeEventListener(){}}}"
"var performance={now(){return __r.now()},mark(){},measure(){},clearMarks(){},getEntriesByType(){return[]},getEntriesByName(){return[]},timeOrigin:Date.now(),timing:{navigationStart:Date.now()}};"
"var crypto={getRandomValues(a){for(let i=0;i<a.length;i++)a[i]=Math.floor(Math.random()*256);return a},"
"randomUUID(){return'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g,c=>{const r=Math.random()*16|0;return(c==='x'?r:(r&3|8)).toString(16)})}};"
"class Storage{constructor(p){this._p=p;let d={};if(p)try{d=JSON.parse(__r.sload()||'{}')}catch(e){}Object.defineProperty(this,'_d',{value:d,writable:true})}"
"getItem(k){k=String(k);return Object.prototype.hasOwnProperty.call(this._d,k)?this._d[k]:null}setItem(k,v){this._d[String(k)]=String(v);this._s()}"
"removeItem(k){delete this._d[String(k)];this._s()}clear(){this._d={};this._s()}key(i){const k=Object.keys(this._d)[i];return k===undefined?null:k}"
"get length(){return Object.keys(this._d).length}_s(){if(this._p)__r.ssave(JSON.stringify(this._d))}}"
"var localStorage=new Storage(true),sessionStorage=new Storage(false);"
"class Headers{constructor(h){this._h={};if(h){if(h._h)h=h._h;if(Array.isArray(h))for(const[k,v]of h)this._h[String(k).toLowerCase()]=String(v);else for(const k in h)this._h[k.toLowerCase()]=String(h[k])}}"
"get(k){const v=this._h[String(k).toLowerCase()];return v===undefined?null:v}set(k,v){this._h[String(k).toLowerCase()]=String(v)}append(k,v){this.set(k,v)}"
"has(k){return String(k).toLowerCase()in this._h}delete(k){delete this._h[String(k).toLowerCase()]}forEach(f){for(const k in this._h)f(this._h[k],k,this)}entries(){return Object.entries(this._h)}[Symbol.iterator](){return this.entries()}}"
"class Response{constructor(b,i){i=i||{};this._b=b==null?'':String(b);this.status=i.status===undefined?200:i.status;this.ok=this.status>=200&&this.status<300;"
"this.statusText=this.ok?'OK':'';this.url=i.url||'';this.headers=new Headers(i.headers);this.redirected=false;this.type='basic';this.bodyUsed=false}"
"text(){this.bodyUsed=true;return Promise.resolve(this._b)}json(){this.bodyUsed=true;try{return Promise.resolve(JSON.parse(this._b))}catch(e){return Promise.reject(e)}}"
"blob(){const b=this._b;return Promise.resolve({size:b.length,type:'',text:()=>Promise.resolve(b)})}arrayBuffer(){return Promise.resolve(new TextEncoder().encode(this._b).buffer)}clone(){return new Response(this._b,this)}"
"static json(d,i){return new Response(JSON.stringify(d),i)}}"
"class Request{constructor(u,o){o=o||{};this.url=String(u&&u.url||u);this.method=(o.method||'GET').toUpperCase();this.headers=new Headers(o.headers);this.body=o.body}}"
"class DOMException extends Error{constructor(m,n){super(m===undefined?'':String(m));this.name=n||'Error';"
"this.code={IndexSizeError:1,HierarchyRequestError:3,NotFoundError:8,NotSupportedError:9,InvalidStateError:11,SyntaxError:12,SecurityError:18,NetworkError:19,AbortError:20,TimeoutError:23,DataCloneError:25}[this.name]||0}}"
"class AbortSignal extends EventTarget{constructor(){super();this.aborted=false;this.reason=undefined;this.onabort=null}"
"throwIfAborted(){if(this.aborted)throw this.reason}_abort(r){if(this.aborted)return;this.aborted=true;this.reason=r===undefined?new DOMException('signal is aborted without reason','AbortError'):r;"
"const e=new Event('abort');if(typeof this.onabort==='function')this.onabort(e);this.dispatchEvent(e)}"
"static abort(r){const s=new AbortSignal();s._abort(r);return s}static timeout(ms){const s=new AbortSignal();setTimeout(()=>s._abort(new DOMException('signal timed out','TimeoutError')),ms);return s}"
"static any(l){const s=new AbortSignal();for(const x of l){if(x.aborted){s._abort(x.reason);break}x.addEventListener('abort',()=>s._abort(x.reason))}return s}}"
"class AbortController{constructor(){this.signal=new AbortSignal()}abort(r){this.signal._abort(r)}}"
"function __hblk(h){let o='';const add=(k,v)=>{k=String(k);if(/^(host|origin|referer|content-type|content-length|connection|user-agent|cookie|accept-encoding|transfer-encoding)$/i.test(k)||/[\\r\\n:]/.test(k))return;o+=k+': '+String(v).replace(/[\\r\\n]/g,' ')+'\\r\\n'};"
"if(!h)return o;if(typeof h.forEach==='function'&&!Array.isArray(h))h.forEach((v,k)=>add(k,v));else if(Array.isArray(h))for(const p of h)add(p[0],p[1]);else for(const k in h)add(k,h[k]);return o}"
"function __hct(h){if(!h)return'';if(typeof h.get==='function')return h.get('content-type')||'';if(Array.isArray(h)){for(const p of h)if(String(p[0]).toLowerCase()==='content-type')return String(p[1]);return''}"
"for(const k in h)if(k.toLowerCase()==='content-type')return String(h[k]);return''}"
"function __body(b,ct){if(b==null)return[undefined,ct];if(typeof b==='string')return[b,ct];if(typeof URLSearchParams!=='undefined'&&b instanceof URLSearchParams)return[String(b),ct||'application/x-www-form-urlencoded;charset=UTF-8'];"
"if(typeof FormData!=='undefined'&&b instanceof FormData)return[b._p.map(p=>encodeURIComponent(p[0])+'='+encodeURIComponent(p[1])).join('&'),ct||'application/x-www-form-urlencoded'];"
"if(typeof Blob!=='undefined'&&b instanceof Blob)return[b._s,ct||b.type];if(b instanceof ArrayBuffer||ArrayBuffer.isView(b))return[b,ct];return[String(b),ct]}"
"function fetch(u,o){o=o||{};const m=(o.method||(u&&u.method)||'GET').toUpperCase();const url=typeof u==='string'?u:u&&u.url?u.url:String(u);"
"const hh=o.headers||(u&&u.headers),bb=__body(o.body!==undefined?o.body:u&&u.body,__hct(hh));"
"return new Promise((res,rej)=>{let r;try{r=__r.fetch(url,m,bb[0],bb[1],__hblk(hh))}catch(e){rej(e);return}if(r===null)rej(new TypeError('Failed to fetch'));else res(new Response(r[1],{status:r[0],url:__r.resolve(url)}))})}"
"class XMLHttpRequest{constructor(){this.readyState=0;this.status=0;this.statusText='';this.responseText='';this.response='';this.responseType='';this.responseURL='';"
"this.onload=null;this.onerror=null;this.onreadystatechange=null;this.withCredentials=false;this.timeout=0;this.upload={addEventListener(){}};this._l={}}"
"open(m,u,as){this._m=String(m).toUpperCase();this._u=String(u);this._a=as!==false;this.readyState=1;this._h={}}setRequestHeader(k,v){this._h[k]=v}getResponseHeader(h){return null}"
"getAllResponseHeaders(){return''}overrideMimeType(){}abort(){}addEventListener(t,f){(this._l[t]=this._l[t]||[]).push(f)}removeEventListener(){}"
"send(b){const x=this,bb=__body(b,__hct(this._h)),go=()=>{let r=null;try{r=__r.fetch(x._u,x._m,bb[0],bb[1],__hblk(x._h))}catch(e){}x.readyState=4;x.responseURL=__r.resolve(x._u);"
"if(r===null){x.status=0;x._f('readystatechange');x._f('error')}else{x.status=r[0];x.statusText='OK';x.responseText=r[1];"
"const rt=x.responseType;if(rt==='json'){try{x.response=JSON.parse(r[1])}catch(e){x.response=null}}else if(rt==='arraybuffer')x.response=new TextEncoder().encode(r[1]).buffer;"   /* (4.4) байты как есть (видео YouTube) */
"else if(rt==='blob')x.response=new Blob([new TextEncoder().encode(r[1])]);else x.response=r[1];if(rt&&rt!=='text')x.responseText='';"
"x._f('readystatechange');x._f('progress');x._f('load')}x._f('loadend')};"
"if(this._a)setTimeout(go,0);else go()}"
"_f(t){const e={type:t,target:this,currentTarget:this,loaded:this.responseText.length,total:this.responseText.length,lengthComputable:true};if(typeof this['on'+t]==='function')this['on'+t](e);for(const f of this._l[t]||[])f.call(this,e)}}"
"XMLHttpRequest.UNSENT=0;XMLHttpRequest.OPENED=1;XMLHttpRequest.DONE=4;"
"class FormData{constructor(f){this._p=[];if(f&&f.querySelectorAll)for(const e of f.querySelectorAll('input,select,textarea')){if(!e.name||e.disabled)continue;const t=e.type;"
"if((t==='checkbox'||t==='radio')&&!e.checked)continue;if(t==='submit'||t==='button'||t==='file')continue;this._p.push([e.name,e.value])}}"
"append(k,v){this._p.push([k,String(v)])}get(k){const e=this._p.find(p=>p[0]===k);return e?e[1]:null}getAll(k){return this._p.filter(p=>p[0]===k).map(p=>p[1])}"
"has(k){return this._p.some(p=>p[0]===k)}set(k,v){this.delete(k);this.append(k,v)}delete(k){this._p=this._p.filter(p=>p[0]!==k)}"
"entries(){return this._p.map(p=>[p[0],p[1]])}keys(){return this._p.map(p=>p[0])}values(){return this._p.map(p=>p[1])}forEach(f){this._p.forEach(p=>f(p[1],p[0],this))}[Symbol.iterator](){return this.entries()}}"
"class __Obs{constructor(f){this._f=f;this._t=[]}observe(t){this._t.push(t)}unobserve(){}disconnect(){this._t=[]}takeRecords(){return[]}}"
"var __mo=[],__mos=false;"
"class MutationObserver{constructor(f){this._f=f;this._t=[];this._q=[]}"
"observe(t,o){o=Object.assign({},o||{});if(o.attributeFilter||o.attributeOldValue)o.attributes=true;if(o.characterDataOldValue)o.characterData=true;"
"const e=this._t.find(x=>x.t===t);if(e)e.o=o;else this._t.push({t,o});if(!__mo.includes(this))__mo.push(this);if(!__r.mut){__r.mut=__mut;__rjs_mut_on()}}"
"disconnect(){this._t=[];this._q=[];const i=__mo.indexOf(this);if(i>=0)__mo.splice(i,1)}takeRecords(){const q=this._q;this._q=[];return q}}"
"function __mut(ty,tg,ad,rm,pv,nx,at,old){let any=false;for(const m of __mo)for(const{t,o}of m._t){"
"if(tg!==t&&!(o.subtree&&t.contains(tg)))continue;if(ty==='childList'?!o.childList:ty==='attributes'?(!o.attributes||(o.attributeFilter&&!o.attributeFilter.includes(at))):!o.characterData)continue;"
"m._q.push({type:ty,target:tg,addedNodes:ad?[ad]:[],removedNodes:rm?[rm]:[],previousSibling:pv,nextSibling:nx,attributeName:at,attributeNamespace:null,"
"oldValue:(o.attributeOldValue||o.characterDataOldValue)?old:null});any=true;break}"
"if(any&&!__mos){__mos=true;queueMicrotask(()=>{__mos=false;for(const m of __mo.slice()){const q=m.takeRecords();if(q.length)try{m._f(q,m)}catch(e){console.error(e)}}})}}"
"var NodeFilter={FILTER_ACCEPT:1,FILTER_REJECT:2,FILTER_SKIP:3,SHOW_ALL:-1,SHOW_ELEMENT:1,SHOW_ATTRIBUTE:2,SHOW_TEXT:4,SHOW_CDATA_SECTION:8,SHOW_COMMENT:128,SHOW_DOCUMENT:256,SHOW_DOCUMENT_FRAGMENT:1024};"
"class TreeWalker{constructor(r,w,f){this.root=r;this.whatToShow=w===undefined?-1:w;this.filter=f||null;this.currentNode=r}"
"_ok(n){if(!(this.whatToShow&(1<<(n.nodeType-1))))return 3;const f=this.filter;if(!f)return 1;return typeof f==='function'?f(n):f.acceptNode(n)}"
"_nx(n,skip){if(!skip&&n.firstChild)return n.firstChild;while(n&&n!==this.root){if(n.nextSibling)return n.nextSibling;n=n.parentNode}return null}"
"nextNode(){let n=this.currentNode;for(;;){let skip=false;n=this._nx(n,false);if(!n)return null;const r=this._ok(n);if(r===1){this.currentNode=n;return n}"
"if(r===2){let m=n;n=null;while(m&&m!==this.root){if(m.nextSibling){n=m.nextSibling;break}m=m.parentNode}if(!n)return null;const r2=this._ok(n);if(r2===1){this.currentNode=n;return n}}}}"
"previousNode(){let n=this.currentNode;while(n&&n!==this.root){let s=n.previousSibling;while(s){n=s;while(n.lastChild&&this._ok(n)!==2)n=n.lastChild;if(this._ok(n)===1){this.currentNode=n;return n}s=n.previousSibling}"
"n=n.parentNode;if(!n||n===this.root)return null;if(this._ok(n)===1){this.currentNode=n;return n}}return null}"
"parentNode(){let n=this.currentNode;while(n&&n!==this.root){n=n.parentNode;if(n&&this._ok(n)===1){this.currentNode=n;return n}}return null}"
"_kid(first){for(let n=first?this.currentNode.firstChild:this.currentNode.lastChild;n;n=first?n.nextSibling:n.previousSibling)if(this._ok(n)===1){this.currentNode=n;return n}return null}"
"firstChild(){return this._kid(true)}lastChild(){return this._kid(false)}"
"_sib(nxt){let n=this.currentNode;if(n===this.root)return null;for(let s=nxt?n.nextSibling:n.previousSibling;s;s=nxt?s.nextSibling:s.previousSibling)if(this._ok(s)===1){this.currentNode=s;return s}return null}"
"nextSibling(){return this._sib(true)}previousSibling(){return this._sib(false)}}"
"class NodeIterator extends TreeWalker{constructor(r,w,f){super(r,w,f);this._first=true}nextNode(){if(this._first){this._first=false;if(this._ok(this.root)===1)return this.root}return super.nextNode()}detach(){}}"
"Document.prototype.createTreeWalker=function(r,w,f){return new TreeWalker(r,w,f)};Document.prototype.createNodeIterator=function(r,w,f){return new NodeIterator(r,w,f)};"
"class Range{constructor(){this.startContainer=this.endContainer=document;this.startOffset=this.endOffset=0;this.collapsed=true;this.commonAncestorContainer=document}"
"setStart(n,o){this.startContainer=n;this.startOffset=o}setEnd(n,o){this.endContainer=n;this.endOffset=o}selectNode(n){this.startContainer=this.endContainer=n.parentNode}"
"selectNodeContents(n){this.startContainer=this.endContainer=n}collapse(){}setStartBefore(n){this.startContainer=n.parentNode}setEndAfter(n){this.endContainer=n.parentNode}"
"setStartAfter(n){this.startContainer=n.parentNode}setEndBefore(n){this.endContainer=n.parentNode}"
"createContextualFragment(h){const t=document.createElement('template');t.innerHTML=h;const f=document.createDocumentFragment();while(t.firstChild)f.appendChild(t.firstChild);return f}"
"getBoundingClientRect(){return{x:0,y:0,top:0,left:0,right:0,bottom:0,width:0,height:0}}getClientRects(){return[]}cloneRange(){return Object.assign(new Range(),this)}detach(){}"
"deleteContents(){}extractContents(){return document.createDocumentFragment()}cloneContents(){return document.createDocumentFragment()}insertNode(){}surroundContents(){}toString(){return''}}"
"Document.prototype.createRange=function(){return new Range()};"
"var __sel={rangeCount:0,isCollapsed:true,anchorNode:null,focusNode:null,type:'None',getRangeAt(){return new Range()},removeAllRanges(){},addRange(){},collapse(){},"
"selectAllChildren(){},toString(){return''},empty(){},extend(){},containsNode(){return false}};function getSelection(){return __sel}Document.prototype.getSelection=getSelection;"
"function BigInt(v){if(typeof v==='string')v=Number(v.replace(/n$/,''));if(typeof v!=='number'||v!==Math.trunc(v))throw new RangeError('The number cannot be converted to a BigInt');return v}"
"BigInt.asUintN=function(b,v){return v};BigInt.asIntN=function(b,v){return v};"
"class ResizeObserver extends __Obs{}class PerformanceObserver extends __Obs{}"
"class IntersectionObserver extends __Obs{observe(t){super.observe(t);setTimeout(()=>{let r=t.getBoundingClientRect(),n=0;"
/* (4.4) настоящих координат у нас нет: элемент, перед которым больше 3000 элементов, — далеко внизу, "не виден".
   Иначе бесконечная лента (YouTube) грузит ещё и ещё, пока не кончится память */
"for(let e=t;e&&n<4000;){let p=e.previousElementSibling;if(p){n+=1+p.getElementsByTagName('*').length;e=p}else{e=e.parentElement;n++}}"
"let v=n<3000+(window.scrollY||0)*4;"
"this._f([{target:t,isIntersecting:v,intersectionRatio:v?1:0,boundingClientRect:r,intersectionRect:r,rootBounds:{x:0,y:0,top:0,left:0,width:innerWidth,height:innerHeight,right:innerWidth,bottom:innerHeight},time:performance.now()}],this)},0)}}"
"function Image(w,h){const i=document.createElement('img');if(w)i.width=w;if(h)i.height=h;return i}"
"function Option(t,v,d,s){const o=document.createElement('option');if(t!==undefined)o.textContent=t;if(v!==undefined)o.value=v;if(s)o.selected=true;return o}"
"class Blob{constructor(p,o){this._s=Array.from(p||[],x=>typeof x==='string'?x:x instanceof Blob?x._s:(x instanceof ArrayBuffer||ArrayBuffer.isView(x))?new TextDecoder().decode(x):String(x)).join('');"   /* (4.4) байты — как есть */
"this.size=new TextEncoder().encode(this._s).length;this.type=o&&o.type||''}text(){return Promise.resolve(this._s)}"
"arrayBuffer(){return Promise.resolve(new TextEncoder().encode(this._s).buffer)}slice(a,b,t){const u=new TextEncoder().encode(this._s).slice(a,b);return new Blob([u],{type:t||''})}}"
"class FileReader{readAsText(b){setTimeout(()=>{this.result=b&&b._s||'';if(this.onload)this.onload({target:this})},0)}readAsDataURL(b){this.readAsText(b)}addEventListener(t,f){this['on'+t]=f}}"
"class Worker{constructor(){throw new Error('Workers are not supported in Runix yet')}}"
"class WebSocket extends EventTarget{constructor(u,pr){super();this.url=__r.resolve(String(u).replace(/^ws/,'http'),__r.url()).replace(/^http/,'ws');this.readyState=0;this.protocol='';this.extensions='';"
"this.bufferedAmount=0;this.binaryType='blob';this.onopen=this.onmessage=this.onclose=this.onerror=null;"
"setTimeout(()=>{if(this.readyState!==0)return;if(!__r.wsopen(this.url)){this.readyState=3;this._e('error',new Event('error'));this._c(1006,'',false);return}"
"this.readyState=1;this._e('open',new Event('open'));this._t=setInterval(()=>this._p(),100)},0)}"
"_e(t,e){try{if(typeof this['on'+t]==='function')this['on'+t].call(this,e)}catch(x){console.error(x)}this.dispatchEvent(e)}"
"_p(){if(this.readyState!==1)return;const r=__r.wspoll();if(!r)return;for(const m of r){if(m[0]==='m'){const e=new Event('message');e.data=m[1];e.origin=this.url;this._e('message',e)}else this._c(m[1],m[2],m[1]!==1006)}}"
"_c(c,r,w){clearInterval(this._t);this.readyState=3;const e=new Event('close');e.code=c;e.reason=r;e.wasClean=w;this._e('close',e)}"
"send(d){if(this.readyState===0)throw new DOMException('Still in CONNECTING state.','InvalidStateError');if(this.readyState!==1)return;__r.wssend(typeof d==='string'?d:String(d))}"
"close(c,r){if(this.readyState>1)return;const was=this.readyState;this.readyState=2;if(was===1)__r.wsclose();this._c(c||1000,r||'',true)}}"
"WebSocket.CONNECTING=0;WebSocket.OPEN=1;WebSocket.CLOSING=2;WebSocket.CLOSED=3;"
"class BroadcastChannel{postMessage(){}close(){}addEventListener(){}}class MessageChannel{constructor(){this.port1={postMessage(){},onmessage:null};this.port2=this.port1}}"
"var CSS={supports(){return false},escape(s){return String(s).replace(/[^a-zA-Z0-9_-]/g,c=>'\\\\'+c)}};"
"var visualViewport={width:1024,height:700,scale:1,addEventListener(){}};"
"document.fonts={ready:Promise.resolve(),load(){return Promise.resolve([])},check(){return true},addEventListener(){}};"
"document.visibilityState='visible';document.hidden=false;document.characterSet='UTF-8';document.compatMode='CSS1Compat';"
"document.implementation={createHTMLDocument(){return document}};document.styleSheets=[];document.documentMode=undefined;"
"window.AbortController=AbortController;window.AbortSignal=AbortSignal;window.DOMException=DOMException;window.Blob=Blob;window.FileReader=FileReader;window.FormData=FormData;window.Headers=Headers;window.IntersectionObserver=IntersectionObserver;window.MutationObserver=MutationObserver;window.NodeIterator=NodeIterator;window.PerformanceObserver=PerformanceObserver;window.Range=Range;window.Request=Request;window.ResizeObserver=ResizeObserver;window.Response=Response;window.Storage=Storage;window.TreeWalker=TreeWalker;window.URL=URL;window.URLSearchParams=URLSearchParams;window.XMLHttpRequest=XMLHttpRequest;window.Worker=Worker;window.BroadcastChannel=BroadcastChannel;window.MessageChannel=MessageChannel;window.WebSocket=WebSocket;window.WebKitMutationObserver=MutationObserver;";

void js_win_init(void)
{
    struct jobj *R = js_obj_new(P_Object, C_OBJ);
    js_def_c(js_global, "__rjs", jobjv(R), P_HIDE);
    js_method(R, "url", r_url, 0); js_method(R, "nav", r_nav, 1); js_method(R, "back", r_back, 0);
    js_method(R, "seturl", r_seturl, 1); js_method(R, "resolve", r_resolve, 2); js_method(R, "fetch", r_fetch, 5);
#ifdef JS_HOST
    js_method(R, "hlog", r_hlog, 1);
#endif
    js_method(R, "now", r_now, 0); js_method(R, "vid", r_vid, 2); js_method(R, "mse", r_mse, 2); js_method(R, "vplay", r_vplay, 1); js_method(R, "sload", r_sload, 0); js_method(R, "ssave", r_ssave, 1);
    { extern void ws_register(struct jobj *R); ws_register(R); }   /* (4.1) WebSocket */
    js_method(js_global, "alert", g_alert, 1); js_method(js_global, "confirm", g_confirm, 1); js_method(js_global, "prompt", g_prompt, 2);
    js_cookie = 0;
    js_eval_src(prelude, sizeof prelude - 1, "runix-prelude");
    js_eval_src(prelude_media, sizeof prelude_media - 1, "runix-media");
}

/* ---------- скрипты страницы ---------- */
static int js_heavy, js_code;                            /* (4.6) тяжёлая страница: по её размеру или по размеру скриптов (плеер YouTube: страница 157 КБ, скрипты 4 МБ) */
void js_run_script_el(struct jobj *s, struct jstr *code, struct jstr *src)
{
    extern int js_dispatch(jv target, jv ev);
    if (src) {
        char full[2048];
        resolve_to(src->d, page_url, full, sizeof full);
        struct jstr *body;
        int st = fetch_text(full, &body);
        jv ev = jobjv(js_obj_new(P_Object, C_OBJ));
        if (st < 0) {
            char m[300]; ksprintf(m, "js: can not load %s", full); js_trace(m);
            js_def_c(ev.u.o, "type", jstrv(js_atom_c("error")), 0);
        } else {
            /* (4.0) без копии в памяти дерева (у YouTube скрипты на 12 МБ): на время разбора и запуска — не собирать */
            js_code += body->len;
            if (!js_heavy && js_code > 512 * 1024) { js_heavy = 1; if (js_deadline) js_deadline = timer_ticks() + 18000; }
            int was = body->h.perm; body->h.perm = 1;
            js_eval_src(body->d, body->len, full);
            body->h.perm = was;
            js_def_c(ev.u.o, "type", jstrv(js_atom_c("load")), 0);
        }
        js_def_c(ev.u.o, "bubbles", js_false, 0);
        js_dispatch(jobjv(s), ev);
        return;
    }
    if (!code || !code->len) return;
    char *c = js_ast_alloc(code->len + 1);
    memcpy(c, code->d, code->len);
    js_eval_src(c, code->len, "inline script");
}

void js_win_mark(void) { if (js_cookie) js_mark_value(jstrv(js_cookie)); }

/* ============ связь с браузером ============ */
extern struct jobj *js_doc;
extern int js_dom_changed;
void js_dom_load(const char *html, int n);
void js_run_page_scripts(void);
int  js_dom_render(char *out, int max);
jv   js_rjs_target(int i);
struct jobj *js_find_named(const char *name);
void js_field_typed(struct jobj *o, struct jstr *v);
int  js_el_value_eq(struct jobj *o, struct jstr *v);
struct jstr *js_click(struct jobj *o);
int  js_submit(struct jobj *field);
void js_fire_loaded(void);

#ifndef JS_HOST
struct wfield { int form, type; char name[32], value[64]; };
extern struct wfield fields[];
extern int nfields, page_n;
#endif
static char *page_buf;
static int page_live;

/* значение поля браузера (наши коды букв или UTF-8) -> UTF-8 */
static struct jstr *field_utf8(const char *v)
{
    int n = strlen(v), utf = 1;
    for (int i = 0; i < n; ) {
        u8 c = v[i];
        int l = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (!l || i + l > n) { utf = 0; break; }
        for (int k = 1; k < l; k++) if (((u8)v[i + k] & 0xC0) != 0x80) utf = 0;
        if (!utf) break;
        i += l;
    }
    if (utf) return js_str_new(v, n);
    char b[300]; int k = 0;
    for (int i = 0; i < n && k < 290; i++) {
        u8 c = v[i];
#ifdef JS_HOST
        int cp = c;
#else
        int cp = c < 128 ? c : code_to_cp(c);
#endif
        if (cp < 0x80) b[k++] = cp;
        else if (cp < 0x800) { b[k++] = 0xC0 | cp >> 6; b[k++] = 0x80 | (cp & 63); }
        else { b[k++] = 0xE0 | cp >> 12; b[k++] = 0x80 | (cp >> 6 & 63); b[k++] = 0x80 | (cp & 63); }
    }
    return js_str_new(b, k);
}
static void sync_fields(void)
{
#ifndef JS_HOST
    for (int k = 0; k < nfields; k++) {
        if (!fields[k].name[0] || fields[k].type == 3) continue;
        struct jobj *o = js_find_named(fields[k].name);
        if (!o) continue;
        struct jstr *v = field_utf8(fields[k].value);
        extern void js_field_quiet(struct jobj *o, struct jstr *v);
        if (!js_el_value_eq(o, v)) js_field_quiet(o, v);
    }
#endif
}

struct opjob { int op, n; char *buf; const char *s; int ret; };
static int dom_loaded;                                  /* (4.0) страница уже разобрана в дерево */
static int finish(struct opjob *j)
{
    int r = 0;
    if (nav_kind == 1) { ksprintf_n(j->buf, 200, "%s", nav_url); r |= 2; }
    if (nav_kind == 2) r |= 8;
    nav_kind = 0;
    if (js_dom_changed && page_buf) {
        int m = js_dom_render(page_buf, JS_PAGE_MAX);
        if (m >= 0) {
#ifndef JS_HOST
            page_n = m; nfields = 0;
#endif
            r |= 1;
        }
    }
    return r;
}
static void op_job(void *p)
{
    struct opjob *j = p;
    struct jcatch c; c.up = js_trap; c.val = js_undef;
    js_trap = &c;
    if (j->op == 1) { js_heavy = j->n > 256 * 1024; js_code = 0; }
    js_deadline = timer_ticks() + (j->op == 1 ? (js_heavy ? 18000 : 1000) : js_heavy ? 6000 : 300);   /* 10 секунд на страницу (большую — 3 минуты), 3 — на щелчок; (4.4) таймеру тяжёлой — 60 (проверка BotGuard у YouTube на медленной машине) */
#ifdef JS_HOST
    if (getenv("JST_NODEADLINE")) js_deadline = 0;
#endif
    js_killed = 0;
    if (__builtin_setjmp(c.jb) == 0) {
        switch (j->op) {
        case 1:
            dom_loaded = 0;
            js_dom_load(j->buf, j->n);
            dom_loaded = 1;
            js_win_init();
            js_run_page_scripts();
            js_fire_loaded();
            js_microtasks();
            js_timers_run(0);
            js_microtasks();
            {
                int m = js_dom_render(page_buf, JS_PAGE_MAX);
                j->ret = m >= 0 ? m : j->n;
            }
            if (nav_kind == 1) { char m[460]; ksprintf(m, "js: the page wants to go to %s", nav_url); js_trace(m); }
            nav_kind = 0;
            break;
        case 2: {
            int i = 0;
            const char *q = j->s + 4;
            while (*q >= '0' && *q <= '9') i = i * 10 + *q++ - '0';
            sync_fields();
            jv t = js_rjs_target(i);
            if (t.t == JO) {
                struct jstr *href = js_click(t.u.o);
                js_microtasks();
                if (href && !nav_kind) { char out[400]; resolve_to(href->d, page_url, out, sizeof out); ksprintf(nav_url, "%s", out); nav_kind = 1; }
            }
            j->ret = finish(j) | 4;
            break;
        }
        case 3: {                                     /* (4.1) несколько кругов таймеров (кадры requestAnimationFrame) за раз, до ~80 мс */
            extern int js_timers_due_within(int ticks);
            u32 t0 = timer_ticks();
            do { js_timers_run(2); js_microtasks(); } while (js_timers_due_within(2) && timer_ticks() - t0 < 8);
            j->ret = finish(j);
        }
#ifdef DBGT
            printf("op3 changed=%d ret=%d\n", js_dom_changed, j->ret);
#endif
            break;
        case 8: {                                     /* (4.1) инструменты разработчика: выполнить строку из консоли */
            static char res[300];
            jv v = js_eval_src(j->s, strlen(j->s), "console");
            js_microtasks();
            struct jstr *t = (v.t == JO && !js_callable(v) && v.u.o->cls != C_ERR) ? js_tostr(js_json_stringify(v, js_undef)) : js_tostr(v);
            int m = t->len < (int)sizeof(res) - 1 ? t->len : (int)sizeof(res) - 1;
            memcpy(res, t->d, m); res[m] = 0;
            j->ret = finish(j);
            if (!(j->ret & 2)) { int k = m < j->n - 1 ? m : j->n - 1; memcpy(j->buf, res, k); j->buf[k] = 0; }
            break;
        }
        case 4:
#ifndef JS_HOST
            if (j->n >= 0 && j->n < nfields && fields[j->n].name[0]) {
                struct jobj *o = js_find_named(fields[j->n].name);
                if (o) js_field_typed(o, field_utf8(fields[j->n].value));
                js_microtasks();
            }
#endif
            j->ret = finish(j);
            break;
        case 5:
#ifndef JS_HOST
            sync_fields();
            if (j->n >= 0 && j->n < nfields) {
                extern int js_press(struct jobj *o);
                struct jobj *btn = fields[j->n].name[0] ? js_find_named(fields[j->n].name) : 0;
                if (btn) { int h = js_press(btn); js_microtasks(); j->ret = finish(j) | (h ? 4 : 0); break; }
                struct jobj *o = 0;
                for (int k = 0; k < nfields && !o; k++) if (fields[k].form == fields[j->n].form && fields[k].name[0]) o = js_find_named(fields[k].name);
                if (o && js_submit(o)) { js_microtasks(); j->ret = finish(j) | 4; break; }
            }
#endif
            j->ret = finish(j);
            break;
        }
        js_trap = c.up;
    } else {
        js_trap = c.up;
        js_report(c.val);
        j->ret = j->op == 1 ? j->n : finish(j) | (j->op == 2 ? 4 : 0);
        if (j->op == 1 && dom_loaded) {                  /* (4.0) страница уже в дереве: показать её (буфер мог занять скачанный скрипт) */
            struct jcatch c2; c2.up = js_trap; c2.val = js_undef;
            js_trap = &c2;
            js_deadline = 0;
            if (__builtin_setjmp(c2.jb) == 0) { int m = js_dom_render(page_buf, JS_PAGE_MAX); js_trap = c2.up; if (m >= 0) j->ret = m; }
            else js_trap = c2.up;
        }
    }
    js_deadline = 0;
}

static int has_script(const char *b, int n)
{
    for (int i = 0; i + 7 < n; i++)
        if (b[i] == '<' && (b[i + 1] | 32) == 's' && (b[i + 2] | 32) == 'c' && (b[i + 3] | 32) == 'r' && (b[i + 4] | 32) == 'i' && (b[i + 5] | 32) == 'p' && (b[i + 6] | 32) == 't') return 1;
    return 0;
}

/* Вход из браузера.
   op 1 — новая страница (buf, n — HTML, s — адрес): вернуть новую длину;
   op 2 — щелчок по onclick="rjs(N)" (s — текст), op 3 — таймеры, op 4 — в поле n набрали текст,
   op 5 — отправка формы кнопкой n. Ответ: 1 — страница поменялась, 2 — перейти на адрес (в buf),
   4 — обработано (браузеру ничего не делать), 8 — назад */
int ext2_op(int op, int n, char *buf, const char *s)
{
#ifndef JS_HOST
    if (op == 0) { js_mem_plan(n); return 0; }
#endif
    if (op == 6) return page_live;
#ifndef JS_HOST
    if (op >= 30) { extern int x2_op(int, int, char *, const char *); return x2_op(op, n, buf, s); }
#endif
    if (op == 1 || op == 9) {                              /* (4.1) 9 — то же, но и без <script> (консоль разработчика) */
        page_live = 0;
        js_ok = 0;
        if (op == 1 && !has_script(buf, n)) return n;
        page_buf = buf;
        ksprintf(page_url, "%s", s ? s : "");
        nav_kind = 0;
        js_page_start();
        if (!js_ok) { char m[260]; ksprintf(m, "js: can not start: %s", js_err); js_trace(m); return n; }
        struct opjob j = { 1, n, buf, s, n };
        js_run_big(op_job, &j);
        page_live = 1;
        return j.ret;
    }
    if (!page_live || !js_ok) return 0;
    if (op == 7) { page_buf = buf; return 0; }            /* (4.0) большую страницу браузер перенёс в свой буфер: дальше писать туда */
    if (op == 2 && (!s || memcmp(s, "rjs(", 4))) return 0;
#ifdef DBGT
    if (op == 3) printf("op3 pending=%d now=%u\n", js_timers_pending(), timer_ticks());
#endif
    if (op == 3 && !js_timers_pending()) return 0;
    struct opjob j = { op, n, buf, s, 0 };
    js_run_big(op_job, &j);
    return j.ret;
}
int ext2_live(void) { return page_live; }
