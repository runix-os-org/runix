/* ruinst: 1.1 | acme: a free real HTTPS certificate from Let's Encrypt, renews itself every 60 days */
/* rxz */
/* ============================================================
   acme — (4.3) настоящий сертификат HTTPS от Let's Encrypt
   (как certbot в Debian). Браузеры больше не предупреждают.

     acme issue ДОМЕН [ПОЧТА]     получить (домен должен смотреть на этот
                                   компьютер, порт 80 открыт из интернета)
     acme issue ДОМЕН --staging   пробный (сертификат не настоящий,
                                   зато лимитов нет) — сначала лучше так
     acme renew                   обновить, если старше 60 дней
     acme status                  что получено и когда
     acme --daemon                служба: раз в сутки acme renew
     --server АДРЕС               другой сервер ACME (для проверки)

   Как это работает (RFC 8555, ACME):
     ключ учётной записи P-256 (/var/acme/account.key) подписывает
     каждый запрос (JWS ES256); заказ на домен; Let's Encrypt даёт
     слово-задачу — кладём его в /www/.well-known/acme-challenge/,
     он заходит по http://ДОМЕН/... и видит; отправляем запрос на
     сертификат (CSR, свой ключ P-256 домена) — получаем цепочку.
     Ставит её команда ядра «https use» (/etc пишет только ядро).
   Подпись ECDSA, SHA-256, случайные числа — в ядре (SYS_CRYPTO).
   ============================================================ */
#include "srv.h"

#define SYS_CRYPTO 48
#define DIRV "/var/acme"
#define WK "/www/.well-known/acme-challenge"
static int cr(int op, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4)
{
    u32 a[10] = { a0, a1, a2, a3, a4, 0, 0, 0, 0, 0 };
    return sys(SYS_CRYPTO, op, (int)a, 0);
}
static void sha(const void *d, int n, u8 *o) { cr(1, (u32)d, n, (u32)o, 0, 0); }

static char host[80], dirpath[160];
static int port = 443, tls = 1;
static char nonce[128], kid[200];
static u8 acc_d[32], acc_x[32], acc_y[32];
static char jwk[200], thumb[48];
static u8 rsp[24000];
static int rsp_n, code;
static char *body;
static char loc[300];
static char logb[200];

static const char *cut(const char *b) { static char c[140]; int i = 0; while (b[i] && i < 139) { c[i] = b[i] == '\n' || b[i] == '\r' ? ' ' : b[i]; i++; } c[i] = 0; return c; }
static int daemon_mode;                              /* (4.3) только служба молчит на экране */
static void say(const char *s) { if (!daemon_mode) { puts(s); puts("\n"); } char l[260]; fmt(l, sizeof l, "%s\n", s);
    char old[3000]; int n = read_file(DIRV "/acme.log", old, 2000); if (n < 0) n = 0; if (n > 1500) { memmove(old, old + n - 1500, 1500); n = 1500; }
    int ll = slen(l); memcpy(old + n, l, ll); write_file(DIRV "/acme.log", old, n + ll); }

/* ---------- base64url ---------- */
static int b64u(const u8 *in, int n, char *out)
{
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    int k = 0;
    for (int i = 0; i < n; i += 3) {
        u32 v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[k++] = A[v >> 18 & 63]; out[k++] = A[v >> 12 & 63];
        if (i + 1 < n) out[k++] = A[v >> 6 & 63];
        if (i + 2 < n) out[k++] = A[v & 63];
    }
    out[k] = 0;
    return k;
}

/* ---------- адрес https://хост[:порт]/путь ---------- */
static int split_url(const char *u, char *h, int *pt, int *tl, char *path)
{
    *tl = !sncmp(u, "https://", 8);
    if (!*tl && sncmp(u, "http://", 7)) return 0;
    u += *tl ? 8 : 7;
    int i = 0; while (*u && *u != '/' && *u != ':' && i < 79) h[i++] = *u++; h[i] = 0;
    *pt = *tl ? 443 : 80;
    if (*u == ':') { u++; *pt = 0; while (*u >= '0' && *u <= '9') *pt = *pt * 10 + *u++ - '0'; }
    scpy(path, *u ? u : "/", 300);
    return 1;
}

/* ---------- запрос ---------- */
static void hdr(const char *name, char *out, int max)
{
    out[0] = 0;
    int nl = slen(name);
    for (char *p = (char *)rsp; p < body - 2; p++)
        if (*p == '\n' && !sncase(p + 1, name, nl) && p[1 + nl] == ':') { hval(p + 2 + nl + (p[2 + nl] == ' '), out, max); return; }
}
static void dechunk(void)
{
    char te[40]; hdr("Transfer-Encoding", te, sizeof te);
    if (sncase(te, "chunked", 7)) return;
    char *r = body, *w = body;
    for (;;) {
        int n = 0, h; while ((h = hexv(*r)) >= 0) { n = n * 16 + h; r++; }
        while (*r && *r != '\n') r++;
        if (*r) r++;
        if (n <= 0 || r + n > (char *)rsp + rsp_n) break;
        memmove(w, r, n); w += n; r += n + 2;
    }
    *w = 0;
}
static int request(const char *method, const char *url, const char *ctype, const char *data, int dl)
{
    char h[80], path[300]; int pt, tl;
    if (!split_url(url, h, &pt, &tl, path)) return 0;
    static char req[9000];
    int n = fmt(req, sizeof req, "%s %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Runix-acme/1.0\r\nAccept: application/json\r\n", method, path, h);
    if (data) n += fmt(req + n, sizeof req - n, "Content-Type: %s\r\nContent-Length: %d\r\n", ctype, dl);
    n += fmt(req + n, sizeof req - n, "\r\n");
    if (data) { if (n + dl >= (int)sizeof req) return 0; memcpy(req + n, data, dl); n += dl; }
    u32 a[7] = { (u32)h, (u32)pt, (u32)tl, (u32)req, (u32)n, (u32)rsp, sizeof rsp };
    rsp_n = sys(SYS_NET, 22, (int)a, 0);
    if (rsp_n <= 12) { code = 0; body = (char *)rsp; rsp[0] = 0; return 0; }
    rsp[rsp_n] = 0;
    code = (rsp[9] - '0') * 100 + (rsp[10] - '0') * 10 + rsp[11] - '0';
    body = (char *)rsp;
    for (int i = 0; i + 3 < rsp_n; i++) if (rsp[i] == '\r' && rsp[i + 1] == '\n' && rsp[i + 2] == '\r' && rsp[i + 3] == '\n') { body = (char *)rsp + i + 4; break; }
    dechunk();
    char nn[128]; hdr("Replay-Nonce", nn, sizeof nn); if (nn[0]) scpy(nonce, nn, sizeof nonce);
    hdr("Location", loc, sizeof loc);
    return 1;
}

/* ---------- JSON: значение строки по ключу (после from) ---------- */
static const char *jfind(const char *from, const char *key)
{
    int kl = slen(key);
    for (const char *p = from; *p; p++)
        if (*p == '"' && !sncmp(p + 1, key, kl) && p[1 + kl] == '"') {
            p += kl + 2; while (*p == ' ' || *p == ':' || *p == '\n' || *p == '\r' || *p == '\t') p++;
            return p;
        }
    return 0;
}
static int jstr(const char *from, const char *key, char *out, int max)
{
    out[0] = 0;
    const char *p = jfind(from, key);
    if (!p || *p != '"') return 0;
    p++; int i = 0;
    while (*p && *p != '"' && i < max - 1) { if (*p == '\\' && p[1]) p++; out[i++] = *p++; }
    out[i] = 0;
    return i;
}

/* ---------- ключи ---------- */
static int key_load(const char *path, u8 *d, u8 *x, u8 *y)
{
    if (read_file(path, d, 32) != 32) {
        cr(0, (u32)d, 32, 0, 0, 0); d[0] &= 0x7F; d[0] |= 1;
        if (write_file(path, d, 32) < 0) return 0;
    }
    return cr(5, (u32)d, (u32)x, (u32)y, 0, 0) == 1;
}
static void make_jwk(void)
{
    char xs[48], ys[48];
    b64u(acc_x, 32, xs); b64u(acc_y, 32, ys);
    fmt(jwk, sizeof jwk, "{\"crv\":\"P-256\",\"kty\":\"EC\",\"x\":\"%s\",\"y\":\"%s\"}", xs, ys);   /* порядок букв — для отпечатка (RFC 7638) */
    u8 h[32]; sha(jwk, slen(jwk), h); b64u(h, 32, thumb);
}

/* ---------- подписанный запрос (JWS, ES256) ---------- */
static char jws[8000];
static char newNonce[200];
static int post(const char *url, const char *payload)            /* payload 0 — POST-as-GET */
{
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!nonce[0] && newNonce[0]) request("GET", newNonce, 0, 0, 0);
        static char prot[600], pb[900], ppl[5000], si[6000];
        if (kid[0]) fmt(prot, sizeof prot, "{\"alg\":\"ES256\",\"kid\":\"%s\",\"nonce\":\"%s\",\"url\":\"%s\"}", kid, nonce, url);
        else fmt(prot, sizeof prot, "{\"alg\":\"ES256\",\"jwk\":%s,\"nonce\":\"%s\",\"url\":\"%s\"}", jwk, nonce, url);
        b64u((const u8 *)prot, slen(prot), pb);
        if (payload) b64u((const u8 *)payload, slen(payload), ppl); else ppl[0] = 0;
        int n = fmt(si, sizeof si, "%s.%s", pb, ppl);
        u8 h[32], rs[64]; char sg[100];
        sha(si, n, h);
        if (cr(6, (u32)acc_d, (u32)h, (u32)rs, (u32)(rs + 32), 0) != 1) return 0;
        b64u(rs, 64, sg);
        int jl = fmt(jws, sizeof jws, "{\"protected\":\"%s\",\"payload\":\"%s\",\"signature\":\"%s\"}", pb, ppl, sg);
        nonce[0] = 0;
        if (!request("POST", url, "application/jose+json", jws, jl)) return 0;
        if (code == 400 && jfind(body, "type") && !sncmp(jfind(body, "type") + 1, "urn:ietf:params:acme:error:badNonce", 35)) continue;   /* старое слово — ещё раз */
        return 1;
    }
    return 1;
}

/* ---------- DER для запроса сертификата (CSR) ---------- */
static int der(u8 *o, int tag, const u8 *c, int n)
{
    int k = 0;
    o[k++] = tag;
    if (n < 128) o[k++] = n; else if (n < 256) { o[k++] = 0x81; o[k++] = n; } else { o[k++] = 0x82; o[k++] = n >> 8; o[k++] = n; }
    memmove(o + k, c, n);
    return k + n;
}
static int der_int(u8 *o, const u8 *v, int n)
{
    while (n > 1 && !v[0]) { v++; n--; }
    u8 t[40]; int k = 0;
    if (v[0] & 0x80) t[k++] = 0;
    memcpy(t + k, v, n);
    return der(o, 2, t, k + n);
}
static const u8 OID_CN[] = { 6, 3, 0x55, 4, 3 };
static const u8 OID_EC[] = { 6, 7, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 2, 1 };
static const u8 OID_P256[] = { 6, 8, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 3, 1, 7 };
static const u8 OID_EXTREQ[] = { 6, 9, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 1, 9, 14 };
static const u8 OID_SAN[] = { 6, 3, 0x55, 29, 17 };
static const u8 OID_ECDSA256[] = { 6, 8, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 4, 3, 2 };
static int make_csr(const char *dom, const u8 *d, const u8 *x, const u8 *y, u8 *out)
{
    static u8 a[2000], b[2000], cri[2000];
    int dl = slen(dom), n, k;
    /* subject: CN=домен */
    n = 0; memcpy(a, OID_CN, 5); n = 5; n += der(a + n, 0x0C, (const u8 *)dom, dl);
    n = der(b, 0x30, a, n); n = der(a, 0x31, b, n); int subj = der(cri + 3, 0x30, a, n);   /* cri+3: место под версию */
    /* ключ */
    u8 pk[66]; pk[0] = 0; pk[1] = 4; memcpy(pk + 2, x, 32); memcpy(pk + 34, y, 32);
    memcpy(a, OID_EC, 9); memcpy(a + 9, OID_P256, 10); n = der(b, 0x30, a, 19);
    n += der(b + n, 3, pk, 66);
    int spki = der(cri + 3 + subj, 0x30, b, n);
    /* расширение: subjectAltName = DNS:домен */
    n = der(a, 0x82, (const u8 *)dom, dl); n = der(b, 0x30, a, n);           /* GeneralNames */
    k = der(a + 5, 4, b, n); memcpy(a, OID_SAN, 5); n = der(b, 0x30, a, k + 5);   /* Extension */
    n = der(a, 0x30, b, n);                                                  /* Extensions */
    n = der(b, 0x31, a, n);                                                  /* SET */
    memcpy(a, OID_EXTREQ, 11); memcpy(a + 11, b, n); n = der(b, 0x30, a, n + 11);   /* Attribute */
    int attrs = der(cri + 3 + subj + spki, 0xA0, b, n);
    cri[0] = 2; cri[1] = 1; cri[2] = 0;                                      /* version 0 */
    int cl = der(a, 0x30, cri, 3 + subj + spki + attrs);                     /* CertificationRequestInfo */
    /* подпись */
    u8 h[32], rs[64]; sha(a, cl, h);
    if (cr(6, (u32)d, (u32)h, (u32)rs, (u32)(rs + 32), 0) != 1) return 0;
    n = der_int(b, rs, 32); n += der_int(b + n, rs + 32, 32);
    u8 sv[80]; sv[0] = 0; k = der(sv + 1, 0x30, b, n);
    memcpy(cri, a, cl); n = cl;
    n += der(cri + n, 0x30, OID_ECDSA256, 10);
    n += der(cri + n, 3, sv, k + 1);
    return der(out, 0x30, cri, n);
}

/* ---------- PEM -> DER подряд ---------- */
static int pem_chain(const char *p, u8 *out, int max)
{
    int n = 0;
    for (;;) {
        const char *s = p; while (*s && sncmp(s, "-----BEGIN CERTIFICATE-----", 27)) s++;
        if (!*s) break;
        s += 27;
        const char *e = s; while (*e && sncmp(e, "-----END CERTIFICATE-----", 25)) e++;
        if (!*e) break;
        static char b[8000]; int k = 0;
        for (const char *q = s; q < e && k < 7999; q++) if (*q > ' ') b[k++] = *q;
        b[k] = 0;
        int l = b64_decode(b, out + n, max - n);
        if (l <= 0) break;
        n += l; p = e + 25;
    }
    return n;
}

static void wait_ms(int ms) { sleep_ms(ms); }

/* ---------- получить ---------- */
static int issue(const char *dom, const char *mail, const char *dir_url)
{
    char m[300];
    f_mkdir(DIRV);
    fmt(m, sizeof m, "acme: %s via %s", dom, dir_url); say(m);
    char h[80], p[300];
    if (!split_url(dir_url, h, &port, &tls, p)) { say("acme: bad server address"); return 0; }
    scpy(dirpath, dir_url, sizeof dirpath);
    if (!request("GET", dir_url, 0, 0, 0) || code != 200) { fmt(m, sizeof m, "acme: no answer from %s (code %d)", dir_url, code); say(m); return 0; }
    static char newAccount[200], newOrder[200];
    jstr(body, "newNonce", newNonce, 200); jstr(body, "newAccount", newAccount, 200); jstr(body, "newOrder", newOrder, 200);
    if (!newNonce[0] || !newOrder[0]) { say("acme: strange directory"); return 0; }
    request("GET", newNonce, 0, 0, 0);
    if (!nonce[0]) { say("acme: no nonce"); return 0; }
    /* учётная запись */
    char ak[80]; fmt(ak, sizeof ak, DIRV "/account-%s.key", h);
    if (!key_load(ak, acc_d, acc_x, acc_y)) { say("acme: account key failed"); return 0; }
    make_jwk(); kid[0] = 0;
    static char pay[400];
    if (mail && mail[0]) fmt(pay, sizeof pay, "{\"termsOfServiceAgreed\":true,\"contact\":[\"mailto:%s\"]}", mail);
    else fmt(pay, sizeof pay, "{\"termsOfServiceAgreed\":true}");
    if (!post(newAccount, pay) || (code != 200 && code != 201) || !loc[0]) { fmt(m, sizeof m, "acme: account refused (%d): %s", code, cut(body)); say(m); return 0; }
    scpy(kid, loc, sizeof kid);
    /* заказ */
    fmt(pay, sizeof pay, "{\"identifiers\":[{\"type\":\"dns\",\"value\":\"%s\"}]}", dom);
    if (!post(newOrder, pay) || code != 201) { fmt(m, sizeof m, "acme: order refused (%d): %s", code, cut(body)); say(m); return 0; }
    static char order[300], finalize[300], authz[300];
    scpy(order, loc, sizeof order);
    jstr(body, "finalize", finalize, sizeof finalize);
    const char *az = jfind(body, "authorizations");
    if (!az || *az != '[') { say("acme: no authorizations"); return 0; }
    { const char *q = az + 1; while (*q == ' ' || *q == '\n' || *q == '\r') q++; if (*q != '"') { say("acme: bad authorizations"); return 0; } q++; int i = 0; while (*q && *q != '"' && i < 299) authz[i++] = *q++; authz[i] = 0; }
    /* задача http-01 */
    if (!post(authz, 0) || code != 200) { say("acme: can not read the authorization"); return 0; }
    char st[24]; jstr(body, "status", st, sizeof st);
    if (sncmp(st, "valid", 6)) {
        const char *c = body; while (*c && sncmp(c, "\"http-01\"", 9)) c++;
        if (!*c) { say("acme: no http-01 challenge"); return 0; }
        const char *o = c; while (o > body && *o != '{') o--;
        static char curl[300], token[100];
        jstr(o, "url", curl, sizeof curl); jstr(o, "token", token, sizeof token);
        for (const char *t = token; *t; t++) if (!((*t >= 'a' && *t <= 'z') || (*t >= 'A' && *t <= 'Z') || (*t >= '0' && *t <= '9') || *t == '-' || *t == '_')) { say("acme: bad token"); return 0; }
        if (!curl[0] || !token[0]) { say("acme: bad challenge"); return 0; }
        static char ka[200], f1[200], f2[200];
        int kal = fmt(ka, sizeof ka, "%s.%s", token, thumb);
        f_mkdir("/www"); f_mkdir("/www/.well-known"); f_mkdir(WK);
        fmt(f1, sizeof f1, WK "/%s", token);
        if (write_file(f1, ka, kal) < 0) { say("acme: can not write " WK); return 0; }
        char sd[120]; u32 z; fmt(sd, sizeof sd, "/www/sites/%s", dom); f2[0] = 0;
        if (f_stat(sd, &z) == 2) {                                         /* у домена свой сайт — и туда */
            char t2[160]; fmt(t2, sizeof t2, "%s/.well-known", sd); f_mkdir(t2); fmt(t2, sizeof t2, "%s/.well-known/acme-challenge", sd); f_mkdir(t2);
            fmt(f2, sizeof f2, "%s/%s", t2, token); write_file(f2, ka, kal);
        }
        say("acme: the challenge file is ready, Let's Encrypt is checking http://DOMAIN/.well-known/...");
        if (!post(curl, "{}") || code != 200) { fmt(m, sizeof m, "acme: challenge refused (%d): %s", code, cut(body)); say(m); f_unlink(f1); if (f2[0]) f_unlink(f2); return 0; }
        int ok = 0;
        for (int t = 0; t < 30; t++) {
            wait_ms(2000);
            if (!post(authz, 0)) continue;
            jstr(body, "status", st, sizeof st);
            if (!sncmp(st, "valid", 6)) { ok = 1; break; }
            if (!sncmp(st, "invalid", 8)) break;
        }
        f_unlink(f1); if (f2[0]) f_unlink(f2);
        if (!ok) { const char *dt = jfind(body, "detail"); fmt(m, sizeof m, "acme: the domain check failed: %s", cut(dt ? dt : body)); say(m);
                   say("acme: does the domain point to this computer and is port 80 open from the internet?"); return 0; }
    }
    say("acme: the domain is confirmed");
    /* ключ домена и запрос сертификата */
    static u8 dd[32], dx[32], dy[32], csr[1500];
    static char csr64[2100];
    char dk[120]; fmt(dk, sizeof dk, DIRV "/%s.key.new", dom); f_unlink(dk);
    if (!key_load(dk, dd, dx, dy)) { say("acme: domain key failed"); return 0; }
    int cl = make_csr(dom, dd, dx, dy, csr);
    write_file(DIRV "/last.csr", csr, cl);
    b64u(csr, cl, csr64);
    static char fin[2200]; fmt(fin, sizeof fin, "{\"csr\":\"%s\"}", csr64);
    if (!post(finalize, fin) || code != 200) { fmt(m, sizeof m, "acme: finalize refused (%d): %s", code, cut(body)); say(m); return 0; }
    static char certurl[300]; certurl[0] = 0;
    for (int t = 0; t < 30; t++) {
        jstr(body, "status", st, sizeof st);
        if (!sncmp(st, "valid", 6)) { jstr(body, "certificate", certurl, sizeof certurl); break; }
        if (!sncmp(st, "invalid", 8)) break;
        wait_ms(2000);
        post(order, 0);
    }
    if (!certurl[0]) { say("acme: the certificate was not issued"); return 0; }
    if (!post(certurl, 0) || code != 200) { say("acme: can not download the certificate"); return 0; }
    static u8 chain[8192];
    int chl = pem_chain(body, chain, sizeof chain);
    if (chl < 100) { say("acme: bad certificate answer"); return 0; }
    char kf[120], cf[120];
    fmt(kf, sizeof kf, DIRV "/%s.key", dom); fmt(cf, sizeof cf, DIRV "/%s.crt", dom);
    f_unlink(kf); f_rename(dk, kf);
    write_file(cf, chain, chl);
    char info[200]; int il = fmt(info, sizeof info, "%s %u %s %s\n", dom, now_unix(), mail && mail[0] ? mail : "-", dir_url);
    write_file(DIRV "/cert.info", info, il);
    char cmd[300]; fmt(cmd, sizeof cmd, "https use %s %s", kf, cf);
    spawn(cmd);
    fmt(m, sizeof m, "acme: DONE - https://%s has a real certificate now (%d bytes chain)", dom, chl); say(m);
    return 1;
}

static const char *LE = "https://acme-v02.api.letsencrypt.org/directory";
static const char *LES = "https://acme-staging-v02.api.letsencrypt.org/directory";

static int renew(int force)
{
    char b[400]; int n = read_file(DIRV "/cert.info", b, 399);
    if (n <= 0) { say("acme: nothing issued yet (acme issue DOMAIN)"); return 0; }
    b[n] = 0;
    char dom[100], mail[120], url[200]; u32 when = 0; int i = 0; const char *p = b;
    while (*p > ' ' && i < 99) dom[i++] = *p++; dom[i] = 0; while (*p == ' ') p++;
    while (*p >= '0' && *p <= '9') when = when * 10 + *p++ - '0'; while (*p == ' ') p++;
    i = 0; while (*p > ' ' && i < 119) mail[i++] = *p++; mail[i] = 0; while (*p == ' ') p++;
    i = 0; while (*p > ' ' && i < 199) url[i++] = *p++; url[i] = 0;
    u32 age = (now_unix() - when) / 86400;
    if (!force && age < 60) { char m[120]; fmt(m, sizeof m, "acme: %s is %u days old, renew after 60", dom, age); say(m); return 1; }
    return issue(dom, mail[0] == '-' ? "" : mail, url[0] ? url : LE);
}

int main(const char *args)
{
    char a[8][160]; int na = 0;
    for (const char *p = args; *p && na < 8; ) {
        while (*p == ' ') p++; if (!*p) break;
        int i = 0; while (*p && *p != ' ' && i < 159) a[na][i++] = *p++; a[na][i] = 0; na++;
    }
    const char *server = LE; int staging = 0;
    for (int i = 0; i < na; i++) {
        if (!sncmp(a[i], "--staging", 10)) staging = 1;
        if (!sncmp(a[i], "--server", 9) && i + 1 < na) server = a[i + 1];
    }
    if (staging && server == LE) server = LES;
    if (na >= 2 && !sncmp(a[0], "issue", 6)) {
        const char *mail = na >= 3 && a[2][0] != '-' ? a[2] : "";
        return issue(a[1], mail, server) ? 0 : 1;
    }
    if (na >= 1 && !sncmp(a[0], "renew", 6)) return renew(na >= 2 && !sncmp(a[1], "--force", 8)) ? 0 : 1;
    if (na >= 1 && !sncmp(a[0], "--daemon", 9)) {
        daemon_mode = 1; say("acme: service started, checks once a day");
        for (;;) { renew(0); for (int h = 0; h < 24 * 60; h++) wait_ms(60000); }
    }
    if (na >= 1 && !sncmp(a[0], "status", 7)) {
        char b[400]; int n = read_file(DIRV "/cert.info", b, 399);
        if (n <= 0) { puts("No certificate from Let's Encrypt yet.\n"); return 0; }
        b[n] = 0; u32 when = 0; const char *p = b; while (*p > ' ') p++; while (*p == ' ') p++; while (*p >= '0' && *p <= '9') when = when * 10 + *p++ - '0';
        char m[300]; fmt(m, sizeof m, "Certificate: %s", b); puts(m);
        fmt(m, sizeof m, "Age: %u days (renews at 60, valid 90). Log: " DIRV "/acme.log\n", (now_unix() - when) / 86400); puts(m);
        return 0;
    }
    puts("acme - a real HTTPS certificate from Let's Encrypt\n"
          "  acme issue DOMAIN [MAIL]        get it (the domain points here, port 80 open)\n"
          "  acme issue DOMAIN --staging     a test one first (no limits)\n"
          "  acme renew [--force]            renew if older than 60 days\n"
          "  acme status                     what you have\n"
          "  server service add acme --daemon   renew by itself\n");
    return 0;
}
