/* ============================================================
   tlss.c — (4.3) HTTPS-сервер: TLS 1.2 со стороны сервера.

   Один набор, который понимают все браузеры и curl:
     TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256 (0xC02B),
     обмен ключами x25519 (или P-256), подпись ECDSA P-256 + SHA-256.
   Ключ и сертификат сервер делает сам при первом запуске:
     /etc/https.key (32 байта), /etc/https.crt (DER, "Runix Server",
     на 10 лет). Сертификат свой, не от удостоверяющего центра —
     браузер предупредит один раз, зато пароль страницы управления
     и всё остальное идёт по сети зашифрованным.
   Записи (records): 5 байт заголовка, внутри AES-128-GCM
   (4 байта соли из ключей + 8 байт номера записи).
   Буферы — в большой памяти BIG(10)+0x20000 (httpd читает файлы
   в первые 128 КБ, когда соединение защищённое).
   ============================================================ */
#include "runix.h"

int ecdh_mul(int bytes, const u8 *k, const u8 *px, const u8 *py, u8 *ox, u8 *oy);
int ecdsa_sign_p256(const u8 d[32], const u8 hash[32], u8 r[32], u8 s[32]);

u8 *httpd_mem(void);                             /* httpd.c: память этой задачи (4.7: гостей сразу несколько). Сертификат — один на всех */
#define IN   ((u8 *)(httpd_mem() + 0x20000))        /* запись от браузера (до 18 КБ) */
#define OUT  ((u8 *)(httpd_mem() + 0x25000))        /* наша запись */
#define HS   ((u8 *)(httpd_mem() + 0x2A000))        /* все сообщения рукопожатия (для Finished): до 16 КБ */
#define CERT ((u8 *)(BIG(10) + 0x2E000))        /* сертификат DER */
#define PLAIN ((u8 *)(httpd_mem() + 0x30000))
#define MSG   ((u8 *)(httpd_mem() + 0x3A000))       /* (4.3) наше сообщение рукопожатия: до 8 КБ (цепочка сертификатов) */       /* расшифрованные данные браузера */

static u8 key_d[32], pub_x[32], pub_y[32];
static int cert_len, have_key;
struct tlss { int hs_len_, enc_on_, plain_at_, plain_len_; u32 cseq_, sseq_; u8 civ_[4], siv_[4]; struct aes128 ckey_, skey_; };
#define TS ((struct tlss *)(httpd_mem() + 0x3E000))
#define hs_len (TS->hs_len_)
#define ckey (TS->ckey_)
#define skey (TS->skey_)
#define civ (TS->civ_)
#define siv (TS->siv_)
#define cseq (TS->cseq_)
#define sseq (TS->sseq_)
#define enc_on (TS->enc_on_)
#define plain_at (TS->plain_at_)
#define plain_len (TS->plain_len_)

/* ---------------- PRF TLS 1.2 (P_SHA256) ---------------- */
static void prf(const u8 *secret, int slen, const char *label, const u8 *seed, int seedlen, u8 *out, int olen)
{
    u8 ls[128], a[32], buf[32 + 128];
    int ll = strlen(label);
    memcpy(ls, label, ll); memcpy(ls + ll, seed, seedlen);
    int lsl = ll + seedlen;
    hmac_sha256(secret, slen, ls, lsl, a);                    /* A(1) */
    while (olen > 0) {
        memcpy(buf, a, 32); memcpy(buf + 32, ls, lsl);
        u8 o[32];
        hmac_sha256(secret, slen, buf, 32 + lsl, o);
        int n = olen < 32 ? olen : 32;
        memcpy(out, o, n); out += n; olen -= n;
        hmac_sha256(secret, slen, a, 32, a);                  /* A(i+1) */
    }
}

/* ---------------- DER: ключ и сертификат ---------------- */
static int der(u8 *o, int tag, const u8 *body, int len)      /* тег + длина + тело; ответ — сколько байт */
{
    int k = 0;
    o[k++] = tag;
    if (len < 128) o[k++] = len;
    else if (len < 256) { o[k++] = 0x81; o[k++] = len; }
    else { o[k++] = 0x82; o[k++] = len >> 8; o[k++] = len; }
    memmove(o + k, body, len);
    return k + len;
}
static int der_int(u8 *o, const u8 *v, int len)              /* INTEGER без лишних нулей, с 0 впереди при старшем бите */
{
    while (len > 1 && !v[0] && !(v[1] & 0x80)) { v++; len--; }
    u8 t[40]; int k = 0;
    if (v[0] & 0x80) t[k++] = 0;
    memcpy(t + k, v, len); k += len;
    return der(o, 0x02, t, k);
}
static int sig_der(u8 *o, const u8 r[32], const u8 s[32])    /* подпись ECDSA: SEQUENCE { r, s } */
{
    u8 t[80]; int k = der_int(t, r, 32);
    k += der_int(t + k, s, 32);
    return der(o, 0x30, t, k);
}
static const u8 oid_ecdsa_sha256[] = { 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02 };
static const u8 oid_ecpub[] = { 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01 };
static const u8 oid_p256[] = { 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07 };
static int name(u8 *o)                                        /* Name: CN=Runix Server */
{
    static const u8 cn[] = { 0x06, 0x03, 0x55, 0x04, 0x03 };
    u8 a[64], b[64]; int k;
    memcpy(a, cn, 5); k = 5;
    k += der(a + k, 0x0C, (const u8 *)"Runix Server", 12);
    k = der(b, 0x30, a, k);                                   /* AttributeTypeAndValue */
    k = der(a, 0x31, b, k);                                   /* SET */
    return der(o, 0x30, a, k);                                /* SEQUENCE (RDNSequence) */
}
static int make_cert(void)
{
    static u8 tbs[600], t[600], c[700];
    int k = 0, n;
    u8 v[3] = { 0xA0, 0x03, 0x02 }; (void)v;
    static const u8 ver[] = { 0xA0, 0x03, 0x02, 0x01, 0x02 };   /* [0] INTEGER 2 = v3 */
    memcpy(tbs, ver, 5); k = 5;
    u8 serial[8]; random_bytes(serial, 8); serial[0] &= 0x7F; serial[0] |= 1;
    k += der_int(tbs + k, serial, 8);
    k += der(tbs + k, 0x30, oid_ecdsa_sha256, sizeof oid_ecdsa_sha256);
    k += name(tbs + k);
    {                                                         /* срок: 2026-01-01 .. 2036-01-01 */
        u8 a[40]; int m = der(a, 0x17, (const u8 *)"260101000000Z", 13);
        m += der(a + m, 0x17, (const u8 *)"360101000000Z", 13);
        k += der(tbs + k, 0x30, a, m);
    }
    k += name(tbs + k);
    {                                                         /* открытый ключ */
        u8 alg[40], spk[120], pt[66];
        memcpy(alg, oid_ecpub, sizeof oid_ecpub); memcpy(alg + sizeof oid_ecpub, oid_p256, sizeof oid_p256);
        int al = der(t, 0x30, alg, sizeof oid_ecpub + sizeof oid_p256);
        pt[0] = 0; pt[1] = 4; memcpy(pt + 2, pub_x, 32); memcpy(pt + 34, pub_y, 32);   /* BIT STRING: 0 лишних бит, 04 x y */
        int bl = der(spk, 0x03, pt, 66);
        memcpy(t + al, spk, bl);
        k += der(tbs + k, 0x30, t, al + bl);
    }
    {                                                         /* [3] расширения: basicConstraints CA:false не обязателен; имя "runix" */
        static const u8 san_oid[] = { 0x06, 0x03, 0x55, 0x1D, 0x11 };
        u8 a[60], b[60]; int m;
        m = der(a, 0x82, (const u8 *)"runix", 5);             /* dNSName */
        m = der(b, 0x30, a, m);                               /* GeneralNames */
        m = der(a, 0x04, b, m);                               /* OCTET STRING */
        memmove(a + sizeof san_oid, a, m); memcpy(a, san_oid, sizeof san_oid); m += sizeof san_oid;
        m = der(b, 0x30, a, m);                               /* Extension */
        m = der(a, 0x30, b, m);                               /* Extensions */
        k += der(tbs + k, 0xA3, a, m);
    }
    n = der(t, 0x30, tbs, k);                                 /* TBSCertificate */
    u8 h[32], r[32], s[32];
    sha256(t, n, h);
    if (!ecdsa_sign_p256(key_d, h, r, s)) return 0;
    memcpy(c, t, n);
    memcpy(c + n, oid_ecdsa_sha256, sizeof oid_ecdsa_sha256);
    int m = der(t, 0x30, c + n, sizeof oid_ecdsa_sha256); memcpy(c + n, t, m); n += m;
    u8 sd[80]; int sl = sig_der(sd, r, s);
    u8 bs[90]; bs[0] = 0; memcpy(bs + 1, sd, sl);
    n += der(c + n, 0x03, bs, sl + 1);
    cert_len = der(CERT, 0x30, c, n);
    return 1;
}
static int load_key(void)
{
    if (have_key && !https_reload) return 1;
    https_reload = 0;
    u8 d[32];
    int ok = fs_read_file("/etc/https.key", d, 32) == 32;
    if (!ok) {
        random_bytes(d, 32);
        d[0] &= 0x7F;                                          /* меньше порядка кривой */
        if (!fs_write_file("/etc/https.key", d, 32)) klog("https: can not save /etc/https.key");
    }
    memcpy(key_d, d, 32);
    if (!ecdh_mul(32, key_d, 0, 0, pub_x, pub_y)) return 0;
    int cl = fs_read_file("/etc/https.crt", CERT, 0x2000);
    if (cl > 0 && cl < 0x2000) memset(CERT + cl, 0, 8);
    if (cl > 100 && ok) cert_len = cl;
    else { if (!make_cert()) return 0; fs_write_file("/etc/https.crt", CERT, cert_len); klog("https: made a new certificate /etc/https.crt"); }
    have_key = 1;
    return 1;
}

/* ---------------- записи ---------------- */
static int rec_send(int type, const u8 *data, int len)
{
    u8 *o = OUT;
    if (!enc_on) {
        o[0] = type; o[1] = 3; o[2] = 3; o[3] = len >> 8; o[4] = len;
        memcpy(o + 5, data, len);
        return tcp_write(o, len + 5) > 0;
    }
    u8 nonce[12], aad[13];
    memcpy(nonce, siv, 4);
    for (int i = 0; i < 8; i++) nonce[4 + i] = (i < 4 ? 0 : sseq >> (8 * (7 - i)));
    for (int i = 0; i < 8; i++) aad[i] = nonce[4 + i];
    aad[8] = type; aad[9] = 3; aad[10] = 3; aad[11] = len >> 8; aad[12] = len;
    int cl = 8 + len + 16;
    o[0] = type; o[1] = 3; o[2] = 3; o[3] = cl >> 8; o[4] = cl;
    memcpy(o + 5, nonce + 4, 8);
    aes_gcm(&skey, nonce, aad, 13, data, o + 13, len, o + 13 + len, 1);
    sseq++;
    return tcp_write(o, cl + 5) > 0;
}
/* прочитать одну запись: тип; данные — в IN+5, длина — *len (расшифрованная — в PLAIN) */
static int rec_read(int *len, u8 **data, int timeout)
{
    int got = 0;
    while (got < 5) { int r = tcp_read(IN + got, 5 - got, timeout); if (r <= 0) return -1; got += r; }
    int l = IN[3] << 8 | IN[4];
    if (l > 18432) return -1;
    while (got < 5 + l) { int r = tcp_read(IN + got, 5 + l - got, timeout); if (r <= 0) return -1; got += r; }
    int type = IN[0];
    if (!enc_on || type == 20) { *len = l; *data = IN + 5; return type; }
    if (l < 24) return -1;
    u8 nonce[12], aad[13];
    memcpy(nonce, civ, 4); memcpy(nonce + 4, IN + 5, 8);
    int pl = l - 24;
    for (int i = 0; i < 8; i++) aad[i] = (i < 4 ? 0 : cseq >> (8 * (7 - i)));
    aad[8] = type; aad[9] = 3; aad[10] = 3; aad[11] = pl >> 8; aad[12] = pl;
    if (!aes_gcm(&ckey, nonce, aad, 13, IN + 13, PLAIN, pl, IN + 13 + pl, 0)) return -1;
    cseq++;
    *len = pl; *data = PLAIN;
    return type;
}
static void hs_add(const u8 *m, int len) { if (hs_len + len <= 0x4000) { memcpy(HS + hs_len, m, len); hs_len += len; } }
static int hs_send(const u8 *m, int len) { hs_add(m, len); return rec_send(22, m, len); }

/* (4.7) математика ключей (pubkey.c) — одна на всех, вместе с браузером: под замком только она, а не всё ожидание гостя */
static int m_key(void) { if (have_key && !https_reload) return 1; tcp_lock_wait(); int r = load_key(); tcp_unlock(); return r; }
static int m_mul(const u8 *k, const u8 *x, const u8 *y, u8 *ox, u8 *oy) { tcp_lock_wait(); int r = ecdh_mul(32, k, x, y, ox, oy); tcp_unlock(); return r; }
static int m_sign(const u8 *h, u8 *r, u8 *s) { tcp_lock_wait(); int k = ecdsa_sign_p256(key_d, h, r, s); tcp_unlock(); return k; }
static void m_x(u8 *o, const u8 *k, const u8 *p) { tcp_lock_wait(); if (p) x25519(o, k, p); else x25519_base(o, k); tcp_unlock(); }
/* рукопожатие после tcp_accept; 1 — можно говорить */
int tlss_accept(void)
{
    enc_on = 0; cseq = sseq = 0; hs_len = 0; plain_at = plain_len = 0;
    if (!m_key()) return 0;
    int len; u8 *d;
    /* ClientHello (может прийти и несколькими записями — собираем в HS) */
    int need = -1;
    while (need < 0 || hs_len < need) {
        int t = rec_read(&len, &d, 5000);
        if (t != 22) return 0;
        hs_add(d, len);
        if (hs_len >= 4 && need < 0) { if (HS[0] != 1) return 0; need = 4 + (HS[1] << 16 | HS[2] << 8 | HS[3]); if (need > 0x4000) return 0; }
    }
    const u8 *ch = HS + 4, *end = HS + need;
    u8 crand[32], srand[32];
    if (end - ch < 38) return 0;
    memcpy(crand, ch + 2, 32);
    const u8 *p = ch + 34;
    p += 1 + p[0];                                            /* session id */
    int cs_len = p[0] << 8 | p[1]; p += 2;
    int ok_suite = 0, reneg = 0;
    for (int i = 0; i + 1 < cs_len; i += 2) { int s = p[i] << 8 | p[i + 1]; if (s == 0xC02B) ok_suite = 1; if (s == 0x00FF) reneg = 1; }
    p += cs_len;
    p += 1 + p[0];                                            /* сжатие */
    int x25519_ok = 0, p256_ok = 0, sig_ok = 0, has_sigext = 0;
    if (p + 2 <= end) {
        int el = p[0] << 8 | p[1]; p += 2;
        const u8 *ee = p + el; if (ee > end) ee = end;
        while (p + 4 <= ee) {
            int et = p[0] << 8 | p[1], l = p[2] << 8 | p[3];
            const u8 *v = p + 4;
            if (et == 10 && l >= 2) { int gl = v[0] << 8 | v[1]; for (int i = 2; i + 1 < 2 + gl && i + 1 < l; i += 2) { int g = v[i] << 8 | v[i + 1]; if (g == 29) x25519_ok = 1; if (g == 23) p256_ok = 1; } }
            if (et == 13 && l >= 2) { has_sigext = 1; int sl = v[0] << 8 | v[1]; for (int i = 2; i + 1 < 2 + sl && i + 1 < l; i += 2) if (v[i] == 4 && v[i + 1] == 3) sig_ok = 1; }
            if (et == 0xFF01) reneg = 1;
            p += 4 + l;
        }
    }
    if (!has_sigext) sig_ok = 1;
    if (!ok_suite || !sig_ok || (!x25519_ok && !p256_ok)) { u8 al[2] = { 2, 40 }; rec_send(21, al, 2); return 0; }   /* handshake_failure */
    /* ServerHello */
    u8 *m = MSG;
    random_bytes(srand, 32);
    int k = 4;
    m[k++] = 3; m[k++] = 3;
    memcpy(m + k, srand, 32); k += 32;
    m[k++] = 0;                                               /* без номера сессии */
    m[k++] = 0xC0; m[k++] = 0x2B; m[k++] = 0;
    int ext_at = k; k += 2;
    if (reneg) { m[k++] = 0xFF; m[k++] = 0x01; m[k++] = 0; m[k++] = 1; m[k++] = 0; }
    m[k++] = 0; m[k++] = 11; m[k++] = 0; m[k++] = 2; m[k++] = 1; m[k++] = 0;   /* ec_point_formats: uncompressed */
    m[ext_at] = (k - ext_at - 2) >> 8; m[ext_at + 1] = k - ext_at - 2;
    m[0] = 2; m[1] = 0; m[2] = (k - 4) >> 8; m[3] = k - 4;
    if (!hs_send(m, k)) return 0;
    /* Certificate */
    k = 7;                                                    /* (4.3) цепочка: несколько DER подряд (Let's Encrypt) */
    for (int o = 0, l; o + 4 < cert_len; o += l) {
        u8 *c = CERT + o;
        l = c[1] == 0x82 ? (c[2] << 8 | c[3]) + 4 : c[1] == 0x81 ? c[2] + 3 : c[1] + 2;
        if (c[0] != 0x30 || o + l > cert_len) break;
        m[k++] = l >> 16; m[k++] = l >> 8; m[k++] = l;
        memcpy(m + k, c, l); k += l;
    }
    m[4] = (k - 7) >> 16; m[5] = (k - 7) >> 8; m[6] = k - 7;
    m[0] = 11; m[1] = (k - 4) >> 16; m[2] = (k - 4) >> 8; m[3] = k - 4;
    if (!hs_send(m, k)) return 0;
    /* ServerKeyExchange: свой временный ключ + подпись */
    u8 eph[32], epub[65];
    int group = x25519_ok ? 29 : 23, plen;
    random_bytes(eph, 32);
    if (group == 29) { m_x(epub, eph, 0); plen = 32; }
    else { eph[0] &= 0x7F; eph[0] |= 1; epub[0] = 4; if (!m_mul(eph, 0, 0, epub + 1, epub + 33)) return 0; plen = 65; }
    k = 4;
    int params = k;
    m[k++] = 3; m[k++] = 0; m[k++] = group; m[k++] = plen;
    memcpy(m + k, epub, plen); k += plen;
    {
        struct sha256 c; u8 h[32], r[32], s[32];
        sha256_init(&c); sha256_update(&c, crand, 32); sha256_update(&c, srand, 32); sha256_update(&c, m + params, k - params); sha256_final(&c, h);
        if (!m_sign(h, r, s)) return 0;
        m[k++] = 4; m[k++] = 3;
        u8 sd[80]; int sl = sig_der(sd, r, s);
        m[k++] = sl >> 8; m[k++] = sl; memcpy(m + k, sd, sl); k += sl;
    }
    m[0] = 12; m[1] = 0; m[2] = (k - 4) >> 8; m[3] = k - 4;
    if (!hs_send(m, k)) return 0;
    u8 done[4] = { 14, 0, 0, 0 };
    if (!hs_send(done, 4)) return 0;
    /* ClientKeyExchange */
    int t = rec_read(&len, &d, 10000);
    if (t != 22 || len < 5 || d[0] != 16) return 0;
    int ml = 4 + (d[1] << 16 | d[2] << 8 | d[3]);
    if (ml > len) return 0;
    u8 pre[32];
    int pk_len = d[4];
    if (group == 29) { if (pk_len != 32) return 0; m_x(pre, eph, d + 5); }
    else { if (pk_len != 65 || d[5] != 4) return 0; if (!m_mul(eph, d + 6, d + 38, pre, 0)) return 0; }
    hs_add(d, ml);
    /* ключи */
    u8 seed[64], master[48], kb[40];
    memcpy(seed, crand, 32); memcpy(seed + 32, srand, 32);
    prf(pre, 32, "master secret", seed, 64, master, 48);
    memcpy(seed, srand, 32); memcpy(seed + 32, crand, 32);
    prf(master, 48, "key expansion", seed, 64, kb, 40);
    aes128_init(&ckey, kb); aes128_init(&skey, kb + 16);
    memcpy(civ, kb + 32, 4); memcpy(siv, kb + 36, 4);
    /* ChangeCipherSpec + Finished от браузера */
    t = rec_read(&len, &d, 10000);
    if (t != 20) return 0;
    enc_on = 1;
    u8 h[32];
    sha256(HS, hs_len, h);
    u8 want[12];
    prf(master, 48, "client finished", h, 32, want, 12);
    t = rec_read(&len, &d, 10000);
    if (t != 22 || len != 16 || d[0] != 20 || memcmp(d + 4, want, 12)) { klog("https: the browser's Finished does not match"); return 0; }
    hs_add(d, 16);
    /* наши ChangeCipherSpec + Finished */
    enc_on = 0;
    u8 ccs = 1;
    if (!rec_send(20, &ccs, 1)) return 0;
    enc_on = 1;
    sha256(HS, hs_len, h);
    u8 fin[16] = { 20, 0, 0, 12 };
    prf(master, 48, "server finished", h, 32, fin + 4, 12);
    if (!rec_send(22, fin, 16)) return 0;
    return 1;
}
int tlss_write(const void *data, int len)
{
    const u8 *p = data;
    int left = len;
    while (left > 0) {
        int n = left > 16384 ? 16384 : left;
        if (!rec_send(23, p, n)) return -1;
        p += n; left -= n;
    }
    return len;
}
int tlss_read(u8 *buf, int max, int timeout_ms)
{
    while (plain_at >= plain_len) {
        int len; u8 *d;
        int t = rec_read(&len, &d, timeout_ms);
        if (t < 0) return -1;
        if (t == 21) return -1;                               /* alert: закрыли */
        if (t != 23) continue;
        memmove(PLAIN, d, len);
        plain_at = 0; plain_len = len;
    }
    int n = plain_len - plain_at < max ? plain_len - plain_at : max;
    memcpy(buf, PLAIN + plain_at, n);
    plain_at += n;
    return n;
}
void tlss_close(void)
{
    u8 al[2] = { 1, 0 };                                      /* close_notify */
    if (enc_on) rec_send(21, al, 2);
    enc_on = 0;
}
