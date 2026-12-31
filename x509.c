/* ============================================================
   x509.c — проверка сертификатов сайтов (для HTTPS).

   Сертификат — это "паспорт" сайта: имя (например, github.com),
   открытый ключ, срок действия и подпись того, кто его выдал
   (центр сертификации). Сайт присылает цепочку:
       github.com  <- подписан промежуточным центром
       промежуточный центр  <- подписан корневым
   Корневые центры мы знаем заранее: их список лежит в файле
   /etc/ssl/roots.bin (его собирает tools/make_roots.py из списка
   доверенных корней macOS). Проверяем:
     1) имя в сертификате совпадает с адресом сайта;
     2) срок действия не кончился (по часам Runix);
     3) каждая подпись в цепочке верна, а цепочка доходит до
        известного корня.
   Если всё так — подменить сайт нельзя (без ключа центра).

   Сертификаты записаны в DER: "тег, длина, содержимое", вложенно.
   ============================================================ */
#include "runix.h"

struct cert {
    const u8 *tbs; int tbs_len;            /* подписанная часть целиком */
    const u8 *serial; int serial_len;
    const u8 *issuer; int issuer_len;      /* кто выдал (как есть, для сравнения) */
    const u8 *subject; int subject_len;    /* кому выдан */
    int key;                               /* 1 RSA, 2 EC P-256, 3 EC P-384 */
    const u8 *k1; int k1_len;              /* RSA: n; EC: точка 04||x||y */
    const u8 *k2; int k2_len;              /* RSA: e */
    int sig_alg;                           /* hash_kind + 10 * (1 RSA PKCS#1, 2 ECDSA) */
    const u8 *sig; int sig_len;
    int ca;                                /* (4.5) basicConstraints CA:TRUE — может подписывать другие сертификаты */
    int no_sign;                           /* keyUsage есть, а права подписывать сертификаты в нём нет */
    const u8 *san; int san_len;            /* альтернативные имена (DNS) */
    char not_before[16], not_after[16];
};

static const char *xerr;
static int xfail(const char *e) { xerr = e; return 0; }

/* Прочитать элемент DER: тег, содержимое. Ответ — следующий элемент, или 0 */
static const u8 *der(const u8 *p, const u8 *end, int *tag, const u8 **c, int *clen)
{
    if (p + 2 > end) return 0;
    *tag = p[0];
    int len = p[1], hl = 2;
    if (len & 0x80) {
        int nb = len & 0x7F;
        if (nb < 1 || nb > 3 || p + 2 + nb > end) return 0;
        len = 0;
        for (int i = 0; i < nb; i++) len = (len << 8) | p[2 + i];
        hl += nb;
    }
    if (p + hl + len > end) return 0;
    *c = p + hl;
    *clen = len;
    return p + hl + len;
}

static int oid_is(const u8 *c, int len, const u8 *oid, int olen) { return len == olen && memcmp(c, oid, olen) == 0; }

static const u8 OID_RSA[9] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x01 };
static const u8 OID_RSA256[9] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0B };
static const u8 OID_RSA384[9] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0C };
static const u8 OID_RSA512[9] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0D };
static const u8 OID_EC[7] = { 0x2A,0x86,0x48,0xCE,0x3D,0x02,0x01 };
static const u8 OID_ECDSA256[8] = { 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x02 };
static const u8 OID_ECDSA384[8] = { 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x03 };
static const u8 OID_ECDSA512[8] = { 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x04 };
static const u8 OID_P256[8] = { 0x2A,0x86,0x48,0xCE,0x3D,0x03,0x01,0x07 };
static const u8 OID_P384[5] = { 0x2B,0x81,0x04,0x00,0x22 };
static const u8 OID_SAN[3] = { 0x55,0x1D,0x11 };
static const u8 OID_BC[3] = { 0x55,0x1D,0x13 }, OID_KU[3] = { 0x55,0x1D,0x0F };

static int sig_alg_of(const u8 *c, int len)
{
    int tag, ol;
    const u8 *oid;
    if (!der(c, c + len, &tag, &oid, &ol) || tag != 0x06) return 0;
    if (oid_is(oid, ol, OID_RSA256, 9)) return 11;
    if (oid_is(oid, ol, OID_RSA384, 9)) return 12;
    if (oid_is(oid, ol, OID_RSA512, 9)) return 13;
    if (oid_is(oid, ol, OID_ECDSA256, 8)) return 21;
    if (oid_is(oid, ol, OID_ECDSA384, 8)) return 22;
    if (oid_is(oid, ol, OID_ECDSA512, 8)) return 23;
    return 0;
}

static void read_time(int tag, const u8 *c, int len, char *out)
{
    int n = 0;
    if (tag == 0x17 && len >= 12) {                       /* UTCTime: ГГММДДЧЧММСС */
        out[0] = c[0] < '5' ? '2' : '1'; out[1] = c[0] < '5' ? '0' : '9'; n = 2;
        for (int i = 0; i < 12; i++) out[n++] = c[i];
    } else if (tag == 0x18 && len >= 14) {                /* GeneralizedTime: ГГГГММДДЧЧММСС */
        for (int i = 0; i < 14; i++) out[n++] = c[i];
    }
    out[n] = 0;
}

/* Разобрать сертификат (DER) */
static int parse(const u8 *d, int len, struct cert *x)
{
    int tag, l;
    const u8 *c, *end = d + len;
    memset(x, 0, sizeof(*x));
    if (!der(d, end, &tag, &c, &l) || tag != 0x30) return xfail("broken certificate");
    const u8 *ce = c + l, *p = c;
    const u8 *tbs_start = p, *tc;
    int tl;
    p = der(p, ce, &tag, &tc, &tl);
    if (!p || tag != 0x30) return xfail("broken certificate");
    x->tbs = tbs_start; x->tbs_len = p - tbs_start;
    const u8 *s = tc, *se = tc + tl, *q;
    if (s < se && s[0] == 0xA0) { s = der(s, se, &tag, &q, &l); if (!s) return xfail("broken certificate"); }   /* версия */
    s = der(s, se, &tag, &q, &l);                          /* серийный номер */
    if (s) { x->serial = q; x->serial_len = l; s = der(s, se, &tag, &q, &l); }   /* алгоритм (повтор) */
    if (!s) return xfail("broken certificate");
    const u8 *iss = s;
    s = der(s, se, &tag, &q, &l);
    if (!s) return xfail("broken certificate");
    x->issuer = iss; x->issuer_len = s - iss;
    s = der(s, se, &tag, &q, &l);                          /* срок действия */
    if (!s || tag != 0x30) return xfail("broken certificate");
    int t1, t2, l1, l2;
    const u8 *v1, *v2, *vn;
    vn = der(q, q + l, &t1, &v1, &l1);
    if (vn && der(vn, q + l, &t2, &v2, &l2)) { read_time(t1, v1, l1, x->not_before); read_time(t2, v2, l2, x->not_after); }
    const u8 *sub = s;
    s = der(s, se, &tag, &q, &l);
    if (!s) return xfail("broken certificate");
    x->subject = sub; x->subject_len = s - sub;
    s = der(s, se, &tag, &q, &l);                          /* открытый ключ */
    if (!s || tag != 0x30) return xfail("broken certificate");
    {
        int at, al, ot, ol, pt, pl, bt, bl;
        const u8 *ac, *oc, *pc, *bc, *an;
        an = der(q, q + l, &at, &ac, &al);                 /* алгоритм ключа */
        if (!an || !der(an, q + l, &bt, &bc, &bl) || bt != 0x03 || bl < 2) return xfail("broken key");
        const u8 *on = der(ac, ac + al, &ot, &oc, &ol);
        if (!on) return xfail("broken key");
        bc++; bl--;                                         /* BIT STRING: первый байт — "неиспользованные биты" */
        if (oid_is(oc, ol, OID_RSA, 9)) {
            int st, sl, nt, nl, et, el;
            const u8 *sc, *nc, *ec, *nn;
            if (!der(bc, bc + bl, &st, &sc, &sl)) return xfail("broken RSA key");
            nn = der(sc, sc + sl, &nt, &nc, &nl);
            if (!nn || !der(nn, sc + sl, &et, &ec, &el)) return xfail("broken RSA key");
            x->key = 1; x->k1 = nc; x->k1_len = nl; x->k2 = ec; x->k2_len = el;
        } else if (oid_is(oc, ol, OID_EC, 7) && der(on, ac + al, &pt, &pc, &pl)) {
            if (oid_is(pc, pl, OID_P256, 8) && bl == 65) x->key = 2;
            else if (oid_is(pc, pl, OID_P384, 5) && bl == 97) x->key = 3;
            else return xfail("unsupported elliptic curve");
            x->k1 = bc; x->k1_len = bl;
        } else return xfail("unsupported key type");
    }
    while (s && s < se) {                                   /* расширения: ищем имена (SAN) */
        const u8 *was = s;
        s = der(s, se, &tag, &q, &l);
        if (!s) break;
        if (tag != 0xA3) continue;
        int et, el;
        const u8 *ec;
        if (!der(q, q + l, &et, &ec, &el)) break;
        for (const u8 *e = ec; e && e < ec + el; ) {
            int xt, xl;
            const u8 *xc;
            e = der(e, ec + el, &xt, &xc, &xl);
            if (!e) break;
            int ot, ol, vt, vl;
            const u8 *oc, *vc, *nx = der(xc, xc + xl, &ot, &oc, &ol);
            int is_bc = nx && oid_is(oc, ol, OID_BC, 3), is_ku = nx && oid_is(oc, ol, OID_KU, 3);
            if (!nx || !(is_bc || is_ku || oid_is(oc, ol, OID_SAN, 3))) continue;
            if (nx < xc + xl && nx[0] == 0x01) nx = der(nx, xc + xl, &vt, &vc, &vl);   /* "критичное" */
            if (nx && der(nx, xc + xl, &vt, &vc, &vl) && vt == 0x04) {
                int st, sl;
                const u8 *sc;
                if (!der(vc, vc + vl, &st, &sc, &sl)) continue;
                if (is_bc) { int bt, bl; const u8 *bc; if (st == 0x30 && sl && der(sc, sc + sl, &bt, &bc, &bl) && bt == 0x01 && bl == 1 && bc[0]) x->ca = 1; }
                else if (is_ku) { if (st != 0x03 || sl < 2 || !(sc[1] & 0x04)) x->no_sign = 1; }   /* бит 5 — keyCertSign */
                else { x->san = sc; x->san_len = sl; }
            }
        }
        (void)was;
    }
    p = der(p, ce, &tag, &q, &l);                          /* алгоритм подписи */
    if (!p) return xfail("broken certificate");
    x->sig_alg = sig_alg_of(q, l);
    p = der(p, ce, &tag, &q, &l);                          /* подпись */
    if (!p || tag != 0x03 || l < 2) return xfail("broken certificate");
    x->sig = q + 1; x->sig_len = l - 1;
    return 1;
}

/* Проверить подпись над данными data ключом key */
static int check_sig(int key_type, const u8 *k1, int k1l, const u8 *k2, int k2l,
                     int alg, const u8 *data, int dlen, const u8 *sig, int slen)
{
    u8 h[64];
    int kind = alg % 10, hl = hash_any(kind, data, dlen, h);
    if (!hl) return 0;
    if (alg / 10 == 1) return key_type == 1 && rsa_verify_pkcs1(k1, k1l, k2, k2l, sig, slen, kind, h);
    if (alg / 10 == 2) {
        if (key_type != 2 && key_type != 3) return 0;
        int bytes = key_type == 2 ? 32 : 48, tag, rl, sl;
        const u8 *sc, *rc, *s2c, *nx;
        if (!der(sig, sig + slen, &tag, &sc, &sl) || tag != 0x30) return 0;
        nx = der(sc, sc + sl, &tag, &rc, &rl);
        if (!nx || !der(nx, sc + sl, &tag, &s2c, &slen)) return 0;
        return ecdsa_verify(bytes, k1 + 1, k1 + 1 + bytes, rc, rl, s2c, slen, h, hl);
    }
    if (alg / 10 == 3) return key_type == 1 && rsa_verify_pss(k1, k1l, k2, k2l, sig, slen, kind, h);
    return 0;
}

/* ---------------- доверенные корни ---------------- */
static u8 *roots;
static int roots_len, roots_loaded;

static int load_roots(void)
{
    if (roots_loaded && (!roots_len || !memcmp(roots, "RROOTS1", 7))) return roots_len > 0;   /* (4.6) смена языка берёт ту же память — тогда читаем заново */
    roots_loaded = 1;
    roots = (u8 *)BIG(13);
    roots_len = fs_read_file("/etc/ssl/roots.bin", roots, FILE_MAX);
    if (roots_len < 12 || memcmp(roots, "RROOTS1", 7) != 0) roots_len = 0;
    return roots_len > 0;
}

/* Найти корень по имени выдавшего и проверить им подпись сертификата x */
static int verify_by_root(const struct cert *x)
{
    u8 h[32];
    sha256(x->issuer, x->issuer_len, h);
    for (int pos = 12; pos + 35 <= roots_len; ) {
        const u8 *e = roots + pos;
        int type = e[32], l1 = e[33] << 8 | e[34];
        const u8 *k1 = e + 35;
        int l2 = k1[l1] << 8 | k1[l1 + 1];
        const u8 *k2 = k1 + l1 + 2;
        pos += 35 + l1 + 2 + l2;
        if (memcmp(e, h, 32) != 0) continue;
        if (check_sig(type, k1, l1, k2, l2, x->sig_alg, x->tbs, x->tbs_len, x->sig, x->sig_len)) return 1;
    }
    return 0;
}

/* Подходит ли имя сайта к имени из сертификата ("*.example.com" — одна часть) */
static int name_match(const char *host, const u8 *pat, int plen)
{
    int hl = strlen(host);
    if (plen > 2 && pat[0] == '*' && pat[1] == '.') {
        const char *dot = host;
        while (*dot && *dot != '.') dot++;
        if (!*dot || dot == host) return 0;
        host = dot; hl = strlen(dot); pat++; plen--;
    }
    if (hl != plen) return 0;
    for (int i = 0; i < hl; i++) {
        int a = host[i], b = pat[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

static int host_ok(const struct cert *x, const char *host)
{
    for (const u8 *p = x->san; p && p < x->san + x->san_len; ) {
        int tag, l;
        const u8 *c;
        p = der(p, x->san + x->san_len, &tag, &c, &l);
        if (!p) break;
        if (tag == 0x82 && name_match(host, c, l)) return 1;   /* dNSName */
    }
    return 0;
}

/* ---------------- отозванные сертификаты (4.6) ----------------
   Бывает, что сертификат украли или выдали по ошибке: подпись верна, а верить нельзя. Mozilla ведёт
   общий список таких (OneCRL, им пользуется Firefox) — в основном удостоверяющие центры. Раз в сутки
   качаем самые новые 900 записей (JSON, ~240 КБ), разбираем в коробке (crl.c) и храним по 8 байт
   отпечатка "имя выдавшего + номер" в /etc/ssl/revoked.bin: "RREV1", число, день, отпечатки. */
#define CRL_FILE "/etc/ssl/revoked.bin"
#define CRL_URL "https://firefox.settings.services.mozilla.com/v1/buckets/security-state/collections/onecrl/records?_fields=issuerName,serialNumber&_sort=-last_modified&_limit=900"
static void crl_hash(const u8 *iss, int il, const u8 *ser, int sl, u8 *o)
{
    struct sha256 c;
    u8 h[32];
    while (sl > 1 && !*ser) { ser++; sl--; }
    sha256_init(&c); sha256_update(&c, iss, il); sha256_update(&c, ser, sl); sha256_final(&c, h);
    memcpy(o, h, 8);
}
int crl_info(u32 *day)                                  /* сколько записей и от какого дня (ГГГГММДД) */
{
    u32 h[4];
    *day = 0;
    if (fs_read_at(CRL_FILE, 0, h, 16) != 16 || memcmp(h, "RREV1", 5) || h[2] > 4096) return 0;
    *day = h[3];
    return (int)h[2];
}
static int revoked(const struct cert *x)
{
    static u8 b[1024];
    u8 k[8];
    u32 day;
    int n = crl_info(&day);
    if (!n || !x->serial) return 0;
    crl_hash(x->issuer, x->issuer_len, x->serial, x->serial_len, k);
    for (int at = 0; at < n * 8; ) {
        int g = fs_read_at(CRL_FILE, 16 + at, b, n * 8 - at < 1024 ? n * 8 - at : 1024);
        if (g < 8) return 0;
        g &= ~7;
        for (int i = 0; i < g; i += 8) if (!memcmp(b + i, k, 8)) return 1;
        at += g;
    }
    return 0;
}
int web_fetch_big(const char *u, u8 **data);
int crl_parse(const char *js, int n, u8 *out, int max, u32 *last);
int crl_update(int now)                                 /* 1 — список свежий. now — даже если сегодня уже брали */
{
    struct datetime t;
    u32 day, today, cnt;
    rtc_read(&t);
    today = t.year * 10000 + t.month * 100 + t.day;
    int have = crl_info(&day);
    if (have && day == today && !now) return 1;
    u8 *d, *o = (u8 *)0x1A00000, *f = (u8 *)0x1B00000;  /* ответ коробки и готовый файл: конец области загрузок */
    int n = web_fetch_big(CRL_URL, &d);
    if (n < 1000 || n > 0x800000) return 0;
    int len = crl_parse((const char *)d, n, o, 0x80000, &cnt), k = 0;
    for (int p = 0; p + 3 <= len && k < 4096; ) {
        int il = o[p] << 8 | o[p + 1], sl = o[p + 2];
        if (p + 3 + il + sl > len) break;
        crl_hash(o + p + 3, il, o + p + 3 + il, sl, f + 16 + k++ * 8);
        p += 3 + il + sl;
    }
    if (k < 100 || k * 2 < have) return 0;              /* подозрительно мало: старый список лучше */
    memset(f, 0, 16);
    memcpy(f, "RREV1", 5); memcpy(f + 8, &k, 4); memcpy(f + 12, &today, 4);
    if (!fs_write_file(CRL_FILE, f, 16 + k * 8)) return 0;
    klog("tls: the list of revoked certificates is updated");
    return 1;
}

static struct cert chain[8];
static int nchain;

/* Проверить цепочку сертификатов для сайта host. 1 — можно доверять */
int x509_verify(const u8 **certs, const int *lens, int n, const char *host)
{
    xerr = "";
    if (n < 1) return xfail("no certificate");
    if (!load_roots()) return xfail("no list of trusted roots (/etc/ssl/roots.bin)");
    if (n > 8) n = 8;
    nchain = n;
    for (int i = 0; i < n; i++) if (!parse(certs[i], lens[i], &chain[i])) return 0;
    if (!host_ok(&chain[0], host)) return xfail("the certificate is for another site");
    char now[16];
    struct datetime t;
    rtc_read(&t);
    ksprintf(now, "%04d%02d%02d%02d%02d%02d", t.year, t.month, t.day, t.hour, t.min, t.sec);
    int cur = 0;
    for (int step = 0; step < 8; step++) {
        struct cert *x = &chain[cur];
        if (!x->not_after[0] || !x->not_before[0]) return xfail("broken certificate");   /* (4.6) срок не прочитался — раньше сертификат считался вечным */
        if (t.year >= 2024 && x->not_after[0] && strcmp(now, x->not_after) > 0) return xfail("the certificate has expired");
        if (t.year >= 2024 && x->not_before[0] && strcmp(now, x->not_before) < 0) return xfail("the certificate is not valid yet");
        if (revoked(x)) return xfail("the certificate was revoked: it can not be trusted");   /* (4.6) */
        if (!x->sig_alg) return xfail("unsupported signature algorithm");
        if (verify_by_root(x)) return 1;                    /* дошли до доверенного корня */
        int next = -1;                                       /* кто его подписал — ищем в присланной цепочке */
        for (int i = 0; i < n; i++)
            if (i != cur && chain[i].subject_len == x->issuer_len && !memcmp(chain[i].subject, x->issuer, x->issuer_len)) { next = i; break; }
        if (next < 0) return xfail("the issuer is not trusted");
        struct cert *p = &chain[next];
        if (!p->ca || p->no_sign) return xfail("a certificate in the chain may not sign others");   /* (4.5) иначе владелец любого сайта выдал бы себя за чужой */
        if (!check_sig(p->key, p->k1, p->k1_len, p->k2, p->k2_len, x->sig_alg, x->tbs, x->tbs_len, x->sig, x->sig_len))
            return xfail("a signature in the chain is wrong");
        cur = next;
    }
    return xfail("the chain is too long");
}

/* TLS 1.3: подпись сервера под всем разговором (CertificateVerify) ключом из первого сертификата */
int x509_verify_server_sig(int scheme, const u8 *data, int dlen, const u8 *sig, int slen)
{
    struct cert *x = &chain[0];
    int alg;
    switch (scheme) {
    case 0x0403: alg = 21; break;                  /* ecdsa_secp256r1_sha256 */
    case 0x0503: alg = 22; break;                  /* ecdsa_secp384r1_sha384 */
    case 0x0804: alg = 31; break;                  /* rsa_pss_rsae_sha256 */
    case 0x0401: alg = 11; break;                  /* rsa_pkcs1_sha256 (TLS 1.2) */
    case 0x0501: alg = 12; break;
    case 0x0601: alg = 13; break;
    case 0x0805: alg = 32; break;
    case 0x0806: alg = 33; break;
    default: return xfail("unsupported server signature");
    }
    if (!check_sig(x->key, x->k1, x->k1_len, x->k2, x->k2_len, alg, data, dlen, sig, slen))
        return xfail("the server signature is wrong");
    return 1;
}

const char *x509_error(void) { return xerr; }
