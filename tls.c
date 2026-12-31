/* ============================================================
   tls.c — TLS 1.3: шифрованный канал для HTTPS.

   Рукопожатие (handshake):
     1. Мы шлём ClientHello: "умею TLS 1.3, шифр AES-128-GCM,
        вот мой открытый ключ X25519".
     2. Сервер отвечает ServerHello со своим открытым ключом.
        Из двух ключей у нас и у сервера получается один и тот
        же общий секрет (crypto.c, x25519), а из него — ключи
        шифрования (HKDF).
     3. Дальше всё зашифровано: сервер шлёт свой сертификат
        и Finished — "печать" всего разговора. Мы проверяем
        печать и отвечаем своим Finished.
     4. Готово: запрос и страница идут зашифрованными.

   Сертификат сервера проверяем (x509.c): имя сайта, срок, подписи
   цепочки до доверенного корня, и подпись сервера под разговором
   (CertificateVerify). Ограничения: нет проверки отзыва сертификатов
   (OCSP/CRL), ключи только RSA и ECDSA P-256/P-384.
   ============================================================ */
#include "runix.h"

#define REC_MAX (16384 + 2048)                 /* (4.4) как в TLS 1.2 (RFC 5246): ya.ru, vk.com, mail.ru шлют записи больше 16640 */

/* (4.1) всё о разговоре — в структуре: главное соединение и боковое (WebSocket браузера,
   его память даёт модуль JavaScript — tls_side_mem). Чьё — решает tcp_side_now() */
struct tls_ctx {
    struct aes128 rkey, wkey;           /* ключи: читать (от сервера) и писать */
    u8 riv[12], wiv[12];
    u32 rseq, wseq;                     /* номера записей — часть "одноразового числа" */
    int encrypted;                      /* TLS 1.3: оба направления; TLS 1.2: чтение (после ChangeCipherSpec сервера) */
    int wenc;                           /* TLS 1.2: запись шифруется (после нашего ChangeCipherSpec) */
    int v12;                            /* разговор идёт по TLS 1.2 */
    struct sha256 transcript;           /* отпечаток всего рукопожатия */
    u8 *rec, *pt;                       /* одна запись; расшифрованное */
    int pt_len, pt_pos, closed;
    int wide, hs_len;
    int cert_got, sig_ok;               /* (4.5) сертификат прислан и проверен; подпись сервера верна */
    u8 p256_priv[32], p256_pub[65], p384_priv[48], p384_pub[97];
    u8 client_random[32], server_random[32];
};
static u8 rec_main[REC_MAX + 5], pt_main[REC_MAX];
static struct tls_ctx tmain_ctx = { .rec = rec_main, .pt = pt_main };
static struct tls_ctx *tside_ctx;
static struct tls_ctx *TX(void) { return tcp_side_now() && tside_ctx ? tside_ctx : &tmain_ctx; }
static struct tls_ctx *X = &tmain_ctx;              /* чей разговор сейчас (ставится под замком) */
int tls_side_mem(void *mem, int size)
{
    if (size < (int)sizeof(struct tls_ctx) + 2 * REC_MAX + 5) return 0;
    struct tls_ctx *c = mem;
    memset(c, 0, sizeof(*c));
    c->rec = (u8 *)mem + sizeof(*c);
    c->pt = c->rec + REC_MAX + 5;
    tside_ctx = c;
    return 1;
}
int tls_side_need(void) { return sizeof(struct tls_ctx) + 2 * REC_MAX + 5; }
int tls_pending(void) { struct tls_ctx *c = TX(); return c->pt_pos < c->pt_len; }
#define rkey (X->rkey)
#define wkey (X->wkey)
#define riv (X->riv)
#define wiv (X->wiv)
#define rseq (X->rseq)
#define wseq (X->wseq)
#define encrypted (X->encrypted)
#define wenc (X->wenc)
#define v12 (X->v12)
#define transcript (X->transcript)
#define rec (X->rec)
#define pt (X->pt)
#define pt_len (X->pt_len)
#define pt_pos (X->pt_pos)
#define closed (X->closed)
#define wide (X->wide)
#define hs_len (X->hs_len)
#define cert_got (X->cert_got)
#define sig_ok (X->sig_ok)
#define p256_priv (X->p256_priv)
#define p256_pub (X->p256_pub)
#define p384_priv (X->p384_priv)
#define p384_pub (X->p384_pub)
#define client_random (X->client_random)
#define server_random (X->server_random)
/* замок: временные буферы ниже общие — два соединения в разных задачах по очереди */
static volatile int mx_owner = -1, mx_depth;
static int mx_take(int wait)
{
    for (;;) {
        irq_off();
        int me = task_current();
        if (mx_owner < 0 || mx_owner == me || !task_alive(mx_owner)) {
            if (mx_owner != me) mx_depth = 0;
            mx_owner = me; mx_depth++;
            irq_on();
            X = TX();
            return 1;
        }
        irq_on();
        if (!wait) return 0;
        sleep_ms(2);
    }
}
static void mx_give(void) { irq_off(); if (--mx_depth <= 0) { mx_depth = 0; mx_owner = -1; } irq_on(); }
void tls_task_gone(int t) { irq_off(); if (mx_owner == t) { mx_owner = -1; mx_depth = 0; } irq_on(); }
static const char *err_text = "";

const char *tls_error(void) { return err_text; }
static int fail(const char *e) { err_text = e; return 0; }

/* ---------------- чтение ровно n байт из TCP ---------------- */
static int read_exact(u8 *buf, int n)
{
    int got = 0;
    while (got < n) {
        int r = tcp_read(buf + got, n - got, 10000);
        if (r <= 0) return 0;
        got += r;
    }
    return 1;
}

/* Одноразовое число: iv XOR номер записи */
static void nonce(const u8 iv[12], u32 seq, u8 out[12])
{
    memcpy(out, iv, 12);
    out[8] ^= seq >> 24; out[9] ^= seq >> 16; out[10] ^= seq >> 8; out[11] ^= seq;
}

/* Прочитать запись. Ответ: тип содержимого (22 рукопожатие,
   23 данные, 21 тревога), 0 — ошибка. Данные — в pt[0..*len) */
static int read_record(int *len)
{
    if (!read_exact(rec, 5)) return fail("connection closed");
    int type = rec[0], n = rec[3] << 8 | rec[4];
    if (!memcmp(rec, "HTTP/", 5)) return fail("the server answered without encryption (a filter or proxy in this network blocks the site?)");   /* (4.4) */
    if (n > REC_MAX) return fail("record is too big");
    if (!read_exact(rec + 5, n)) return fail("connection closed");
    if (!encrypted || type == 20) {             /* 20 — ChangeCipherSpec: просто пропустить */
        memcpy(pt, rec + 5, n);
        *len = n;
        return type;
    }
    if (v12) {                                  /* TLS 1.2 GCM: явные 8 байт числа + шифр + метка; тип — открытый */
        if (n < 24) return fail("unexpected record");
        u8 nc[12], aad[13];
        memcpy(nc, riv, 4); memcpy(nc + 4, rec + 5, 8);
        memset(aad, 0, 4); aad[4] = rseq >> 24; aad[5] = rseq >> 16; aad[6] = rseq >> 8; aad[7] = rseq; rseq++;
        aad[8] = type; aad[9] = 3; aad[10] = 3; aad[11] = (n - 24) >> 8; aad[12] = n - 24;
        if (!aes_gcm(&rkey, nc, aad, 13, rec + 13, pt, n - 24, rec + 5 + n - 16, 0)) return fail("decryption failed (bad tag)");
        *len = n - 24;
        return type;
    }
    if (type != 23 || n < 17) return fail("unexpected record");
    u8 nc[12];
    nonce(riv, rseq++, nc);
    if (!aes_gcm(&rkey, nc, rec, 5, rec + 5, pt, n - 16, rec + 5 + n - 16, 0))
        return fail("decryption failed (bad tag)");
    n -= 16;
    while (n > 0 && pt[n - 1] == 0) n--;        /* нули-заполнитель */
    if (n == 0) return fail("empty record");
    *len = n - 1;
    return pt[n - 1];                           /* настоящий тип — последний байт */
}

static int write_record(int type, const u8 *data, int len)
{
    static u8 out[REC_MAX + 5 + 32];
    if (v12 ? !wenc : !encrypted) {
        out[0] = type; out[1] = 3; out[2] = type == 22 && !v12 ? 1 : 3;
        out[3] = len >> 8; out[4] = len;
        memcpy(out + 5, data, len);
        return tcp_write(out, len + 5);
    }
    if (v12) {                                  /* TLS 1.2 GCM */
        u8 nc[12], aad[13];
        memcpy(nc, wiv, 4); memset(nc + 4, 0, 4); nc[8] = wseq >> 24; nc[9] = wseq >> 16; nc[10] = wseq >> 8; nc[11] = wseq;
        memcpy(aad, nc + 4, 8); wseq++;
        aad[8] = type; aad[9] = 3; aad[10] = 3; aad[11] = len >> 8; aad[12] = len;
        out[0] = type; out[1] = 3; out[2] = 3;
        out[3] = (len + 24) >> 8; out[4] = len + 24;
        memcpy(out + 5, nc + 4, 8);
        aes_gcm(&wkey, nc, aad, 13, data, out + 13, len, out + 13 + len, 1);
        return tcp_write(out, len + 5 + 24);
    }
    static u8 inner[REC_MAX];
    memcpy(inner, data, len);
    inner[len] = type;
    int n = len + 1;
    out[0] = 23; out[1] = 3; out[2] = 3;
    out[3] = (n + 16) >> 8; out[4] = n + 16;
    u8 nc[12];
    nonce(wiv, wseq++, nc);
    aes_gcm(&wkey, nc, out, 5, inner, out + 5, n, out + 5 + n, 1);
    return tcp_write(out, n + 5 + 16);
}

/* Ключи из секрета: key (16 байт) и iv (12 байт) */
static void set_keys(struct aes128 *k, u8 iv[12], const u8 secret[32])
{
    u8 key[16];
    hkdf_expand_label(secret, "key", 0, 0, key, 16);
    hkdf_expand_label(secret, "iv", 0, 0, iv, 12);
    aes128_init(k, key);
}

static void derive(const u8 secret[32], const char *label, u8 out[32])
{
    u8 h[32];
    sha256_final(&transcript, h);
    hkdf_expand_label(secret, label, h, 32, out, 32);
}

/* ---------------- ClientHello ---------------- */
static int put16(u8 *p, int v) { p[0] = v >> 8; p[1] = v; return 2; }

int ecdh_mul(int bytes, const u8 *k, const u8 *px, const u8 *py, u8 *ox, u8 *oy);   /* pubkey.c */
int tls_alert;                                  /* последний отказ сервера (40 — не договорились) */
static char wide_host[8][64];                   /* такие сайты — запомнить */

/* ---------------- TLS 1.2: PRF (P_SHA256) ---------------- */
static void prf12(const u8 *secret, int slen, const char *label, const u8 *seed, int seedlen, u8 *out, int olen)
{
    static u8 ls[128], a[32], buf[32 + 128], h[32];
    int ll = strlen(label);
    memcpy(ls, label, ll); memcpy(ls + ll, seed, seedlen);
    int lsl = ll + seedlen;
    hmac_sha256(secret, slen, ls, lsl, a);              /* A(1) */
    while (olen > 0) {
        memcpy(buf, a, 32); memcpy(buf + 32, ls, lsl);
        hmac_sha256(secret, slen, buf, 32 + lsl, h);
        int k = olen < 32 ? olen : 32;
        memcpy(out, h, k); out += k; olen -= k;
        hmac_sha256(secret, slen, a, 32, a);           /* A(i+1) */
    }
}
static int client_hello(u8 *m, const char *host, const u8 pub[32])
{
    int n = 4;
    m[n++] = 3; m[n++] = 3;                     /* "TLS 1.2" — так положено писать и в 1.3 */
    random_bytes(m + n, 32); memcpy(client_random, m + n, 32); n += 32;   /* случайное число */
    m[n++] = 32; random_bytes(m + n, 32); n += 32;  /* session id (для совместимости) */
    n += put16(m + n, 6); n += put16(m + n, 0x1301);  /* шифры: TLS_AES_128_GCM_SHA256 (1.3), */
    n += put16(m + n, 0xC02B); n += put16(m + n, 0xC02F);   /* ECDHE-ECDSA/RSA-AES128-GCM-SHA256 (1.2) */
    m[n++] = 1; m[n++] = 0;                     /* сжатие: нет */
    int ext = n; n += 2;
    int hl = strlen(host);                      /* длину проверил tls_connect1 */
    n += put16(m + n, 0); n += put16(m + n, hl + 5);  /* server_name: имя сайта */
    n += put16(m + n, hl + 3); m[n++] = 0; n += put16(m + n, hl);
    memcpy(m + n, host, hl); n += hl;
    if (wide) { n += put16(m + n, 10); n += put16(m + n, 8); n += put16(m + n, 6); n += put16(m + n, 0x001d); n += put16(m + n, 0x0017); n += put16(m + n, 0x0018); }
    else { n += put16(m + n, 10); n += put16(m + n, 4); n += put16(m + n, 2); n += put16(m + n, 0x001d); }   /* x25519 */
    n += put16(m + n, 11); n += put16(m + n, 2); m[n++] = 1; m[n++] = 0;                  /* ec_point_formats: без сжатия (1.2) */
    n += put16(m + n, 0xff01); n += put16(m + n, 1); m[n++] = 0;                          /* renegotiation_info (1.2) */
    static const u16 sig[] = { 0x0403, 0x0804, 0x0401, 0x0503, 0x0805, 0x0501, 0x0806, 0x0601 };
    n += put16(m + n, 13); n += put16(m + n, 2 + 2 * 8); n += put16(m + n, 2 * 8);
    for (int i = 0; i < 8; i++) n += put16(m + n, sig[i]);
    n += put16(m + n, 43); n += put16(m + n, 5); m[n++] = 4; n += put16(m + n, 0x0304); n += put16(m + n, 0x0303);  /* TLS 1.3 и 1.2 */
    int ks = 36 + (wide ? 4 + 65 + 4 + 97 : 0);
    n += put16(m + n, 51); n += put16(m + n, ks + 2); n += put16(m + n, ks);           /* key_share */
    n += put16(m + n, 0x001d); n += put16(m + n, 32); memcpy(m + n, pub, 32); n += 32;
    if (wide) {
        n += put16(m + n, 0x0017); n += put16(m + n, 65); memcpy(m + n, p256_pub, 65); n += 65;
        n += put16(m + n, 0x0018); n += put16(m + n, 97); memcpy(m + n, p384_pub, 97); n += 97;
    }
    n += put16(m + n, 45); n += put16(m + n, 2); m[n++] = 1; m[n++] = 1;                /* psk modes */
    put16(m + ext, n - ext - 2);
    m[0] = 1;                                   /* тип: ClientHello */
    m[1] = (n - 4) >> 16; m[2] = (n - 4) >> 8; m[3] = n - 4;
    return n;
}

/* ---------------- проверка сертификата (x509.c) ---------------- */
int tls_check = 1;                      /* 0 — не проверять (команда tlscheck off) */
int tls_cert_ok;                        /* последнее соединение: сертификат проверен и верен */
#define CERTBUF_MAX 24576
#define certbuf ((u8 *)(KBUF + 0x3E6000))       /* сертификаты — копия (буфер рукопожатия потом сдвигается); в KBUF: переменным модуля тесно */

static int check_certificate(const u8 *m, int mlen, const char *host)
{
    const u8 *certs[8];
    int lens[8], n = 0, used = 0;
    int p = v12 ? 0 : 1 + m[0];                         /* request context (только 1.3) */
    if (p + 3 > mlen) return fail("broken certificate message");
    int end = p + 3 + (m[p] << 16 | m[p + 1] << 8 | m[p + 2]);
    p += 3;
    while (p + 3 <= end && p + 3 <= mlen && n < 8) {
        int cl = m[p] << 16 | m[p + 1] << 8 | m[p + 2];
        p += 3;
        if (p + cl > mlen || used + cl > CERTBUF_MAX) return fail("certificates are too big");
        memcpy(certbuf + used, m + p, cl);
        certs[n] = certbuf + used; lens[n] = cl; n++;
        used += cl;
        p += cl;
        if (v12) continue;                              /* в 1.2 у сертификатов нет расширений */
        if (p + 2 > mlen) break;
        p += 2 + (m[p] << 8 | m[p + 1]);               /* расширения записи — пропускаем */
    }
    tls_cert_ok = 0;
    if (!tls_check) { cert_got = 1; return 1; }
    if (!x509_verify(certs, lens, n, host)) {
        static char e[80];
        ksprintf(e, "certificate: %s", x509_error());
        return fail(e);
    }
    cert_got = 1;
    return 1;
}

static int check_cert_verify(const u8 *m, int mlen)
{
    if (!cert_got) return fail("the server sent no certificate");
    if (!tls_check) { sig_ok = 1; return 1; }
    if (mlen < 4) return fail("broken CertificateVerify");
    int scheme = m[0] << 8 | m[1], sl = m[2] << 8 | m[3];
    if (4 + sl > mlen) return fail("broken CertificateVerify");
    static u8 content[64 + 34 + 32];
    memset(content, 0x20, 64);                          /* 64 пробела, строка-метка, ноль, отпечаток */
    memcpy(content + 64, "TLS 1.3, server CertificateVerify", 33);
    content[97] = 0;
    sha256_final(&transcript, content + 98);
    if (!x509_verify_server_sig(scheme, content, 130, m + 4, sl)) {
        static char e[80];
        ksprintf(e, "server signature: %s", x509_error());
        return fail(e);
    }
    tls_cert_ok = 1; sig_ok = 1;
    return 1;
}

void cmd_tlscheck(char *arg)
{
    if (strcmp(arg, "off") == 0) tls_check = 0;
    else if (strcmp(arg, "on") == 0) tls_check = 1;
    else if (arg[0]) { kprintf("Usage: tlscheck on | tlscheck off\n"); return; }
    kprintf("HTTPS certificate check: %s\n", tls_check ? "ON (sites are verified)" : "OFF (NOT safe: any site could pretend)");
}

/* ---------------- рукопожатие ---------------- */
#define HS_MAX 40000
#define hs ((u8 *)(KBUF + 0x3DC000))              /* собираем сообщения рукопожатия (в KBUF, 40 КБ) */

static int tls_connect1(const char *host);
/* Подключиться; если сайт не принял x25519 (отказ 40, у некоторых — 0) — заново с P-256 и P-384.
   reconnect — снова открыть TCP (сервер после отказа закрывает соединение) */
static int tls_connect_retry0(const char *host, int (*reconnect)(void))
{
    wide = 0;
    for (int i = 0; i < 8; i++) if (!strcmp(wide_host[i], host)) wide = 1;
    tls_alert = -1;
    int ok = tls_connect1(host);
    if (!ok && (tls_alert == 40 || !tls_alert) && !wide && reconnect && reconnect()) {
        wide = 1;
        ok = tls_connect1(host);
        if (ok) { static int next; ksprintf(wide_host[next], "%s", strlen(host) < 63 ? host : ""); next = (next + 1) % 8; }
    }
    wide = 0;
    if (ok) { static char lm[100]; ksprintf(lm, "tls %s %s, certificate %s", v12 ? "1.2" : "1.3", host, tls_cert_ok ? "verified" : "NOT verified"); klog(lm); }
    return ok;
}
int tls_connect_retry(const char *host, int (*reconnect)(void)) { mx_take(1); int r = tls_connect_retry0(host, reconnect); mx_give(); return r; }
int tls_connect(const char *host) { return tls_connect_retry(host, 0); }
static int tls_connect1(const char *host)
{
    u8 priv[32], pub[32], shared[48], zero[32];
    int shared_len = 32;
    static u8 ch[600];
    encrypted = 0; wenc = 0; v12 = 0; rseq = wseq = 0; pt_len = pt_pos = 0; closed = 0; hs_len = 0; tls_cert_ok = 0;
    u8 master12[48], pre[48];
    int pre_len = 0, cert_req = 0;
    cert_got = sig_ok = 0;
    err_text = "";
    if (strlen(host) > 200) return fail("the site name is too long");   /* (4.5) ch — 600 байт */
    memset(zero, 0, 32);
    random_bytes(priv, 32);
    x25519_base(pub, priv);                     /* наш открытый ключ */
    if (wide) {                                 /* ещё ключи P-256 и P-384 */
        random_bytes(p256_priv, 32); p256_priv[0] &= 0x7F; p256_priv[31] |= 1;
        random_bytes(p384_priv, 48); p384_priv[0] &= 0x7F; p384_priv[47] |= 1;
        p256_pub[0] = 4; p384_pub[0] = 4;
        if (!ecdh_mul(32, p256_priv, 0, 0, p256_pub + 1, p256_pub + 33) || !ecdh_mul(48, p384_priv, 0, 0, p384_pub + 1, p384_pub + 49)) return fail("can not make a key");
    }
    sha256_init(&transcript);
    int chl = client_hello(ch, host, pub);
    sha256_update(&transcript, ch, chl);
    if (!write_record(22, ch, chl)) return fail("can not send");

    u8 hs_secret[32], c_hs[32], s_hs[32], master[32];
    int got_sh = 0, done = 0;
    while (!done) {
        int len, type = read_record(&len);
        if (!type) return 0;
        if (type == 20) { if (v12) { if (!wenc || encrypted) return fail("unexpected message"); encrypted = 1; rseq = 0; } continue; }   /* 1.2: дальше сервер шифрует */
        if (type == 21) { static char a[40]; tls_alert = len > 1 ? pt[1] : 0; ksprintf(a, "the server refused (alert %d)", tls_alert); return fail(a); }
        if (type != 22) return fail("unexpected message");
        if (hs_len + len > HS_MAX) return fail("handshake is too big");
        memcpy(hs + hs_len, pt, len);
        hs_len += len;
        /* разбираем целые сообщения */
        while (hs_len >= 4) {
            int mlen = hs[1] << 16 | hs[2] << 8 | hs[3], mtype = hs[0];
            if (hs_len < 4 + mlen) break;
            u8 *m = hs + 4;
            /* (4.5) порядок сообщений: до ServerHello — ничего другого, второй ServerHello — тоже обман */
            if ((mtype == 2) == (got_sh != 0)) return fail("unexpected handshake message");
            if (mtype == 2 && !got_sh) {                       /* ServerHello */
                if (mlen < 38 || 35 + m[34] + 3 > mlen) return fail("broken ServerHello");
                static const u8 hrr[8] = { 0xCF, 0x21, 0xAD, 0x74, 0xE5, 0x9A, 0x61, 0x11 };
                if (memcmp(m + 2, hrr, 8) == 0) { tls_alert = 40; return fail("the server wants another key type"); }   /* повторим с P-256/P-384 */
                memcpy(server_random, m + 2, 32);
                int p = 2 + 32;
                p += 1 + m[p];                                  /* session id */
                int suite = m[p] << 8 | m[p + 1];
                if (suite != 0x1301 && suite != 0xC02B && suite != 0xC02F) return fail("the server chose another cipher");
                p += 3;
                int end = p + 2 <= mlen ? p + 2 + (m[p] << 8 | m[p + 1]) : p;   /* в 1.2 расширений может не быть */
                if (end > mlen) end = mlen;
                p += 2;
                int have_key = 0, tls13 = 0;
                while (p + 4 <= end) {
                    int et = m[p] << 8 | m[p + 1], el = m[p + 2] << 8 | m[p + 3];
                    u8 *e = m + p + 4;
                    if (el > end - p - 4) return fail("broken ServerHello");
                    if (et == 51 && el >= 36 && (e[0] << 8 | e[1]) == 0x001d) {
                        x25519(shared, priv, e + 4);           /* общий секрет! */
                        have_key = 1;
                    }
                    if (et == 51 && wide && el >= 4 && (e[0] << 8 | e[1]) == 0x0017 && el >= 4 + 65 && e[4] == 4) {   /* P-256: секрет = x */
                        if (ecdh_mul(32, p256_priv, e + 5, e + 37, shared, 0)) { have_key = 1; shared_len = 32; }
                    }
                    if (et == 51 && wide && el >= 4 && (e[0] << 8 | e[1]) == 0x0018 && el >= 4 + 97 && e[4] == 4) {   /* P-384 */
                        if (ecdh_mul(48, p384_priv, e + 5, e + 53, shared, 0)) { have_key = 1; shared_len = 48; }
                    }
                    if (et == 43 && el >= 2 && (e[0] << 8 | e[1]) == 0x0304) tls13 = 1;
                    p += 4 + el;
                }
                if (!tls13) {                                   /* TLS 1.2: ключ придёт в ServerKeyExchange */
                    if (suite == 0x1301 || m[0] != 3 || m[1] != 3) return fail("the server does not speak TLS 1.2/1.3");
                    v12 = 1;
                    sha256_update(&transcript, hs, 4 + mlen);
                    got_sh = 1;
                    goto next;
                }
                if (suite != 0x1301) return fail("the server chose another cipher");
                if (!have_key) return fail("no key from the server");
                sha256_update(&transcript, hs, 4 + mlen);
                /* ключи рукопожатия */
                u8 early[32], derived[32], empty[32];
                hkdf_extract(zero, 32, zero, 32, early);
                sha256("", 0, empty);
                hkdf_expand_label(early, "derived", empty, 32, derived, 32);
                hkdf_extract(derived, 32, shared, shared_len, hs_secret);
                derive(hs_secret, "c hs traffic", c_hs);
                derive(hs_secret, "s hs traffic", s_hs);
                set_keys(&rkey, riv, s_hs);
                set_keys(&wkey, wiv, c_hs);
                encrypted = 1;
                got_sh = 1;
            } else if (v12 && mtype == 12) {                   /* 1.2 ServerKeyExchange: ключ ECDHE сервера + подпись */
                if (!cert_got) return fail("the server sent no certificate");
                if (mlen < 8 || m[0] != 3) return fail("unsupported key exchange");
                int curve = m[1] << 8 | m[2], pkl = m[3];
                if (4 + pkl + 4 > mlen) return fail("broken ServerKeyExchange");
                const u8 *pk = m + 4;
                int scheme = m[4 + pkl] << 8 | m[5 + pkl], sl = m[6 + pkl] << 8 | m[7 + pkl];
                if (8 + pkl + sl > mlen) return fail("broken ServerKeyExchange");
                if (tls_check) {                                /* подписано: два случайных числа + параметры */
                    static u8 signed_data[64 + 4 + 133];
                    if (pkl > 133) return fail("broken ServerKeyExchange");
                    memcpy(signed_data, client_random, 32); memcpy(signed_data + 32, server_random, 32);
                    memcpy(signed_data + 64, m, 4 + pkl);
                    if (!x509_verify_server_sig(scheme, signed_data, 68 + pkl, m + 8 + pkl, sl)) {
                        static char e[80]; ksprintf(e, "server signature: %s", x509_error()); return fail(e);
                    }
                    tls_cert_ok = 1;
                }
                sig_ok = 1;
                if (curve == 0x001d && pkl == 32) { x25519(pre, priv, pk); pre_len = 32; }
                else if (curve == 0x0017 && pkl == 65 && pk[0] == 4) {
                    random_bytes(p256_priv, 32); p256_priv[0] &= 0x7F; p256_priv[31] |= 1; p256_pub[0] = 4;
                    if (!ecdh_mul(32, p256_priv, 0, 0, p256_pub + 1, p256_pub + 33) || !ecdh_mul(32, p256_priv, pk + 1, pk + 33, pre, 0)) return fail("key exchange failed");
                    pre_len = 32;
                } else if (curve == 0x0018 && pkl == 97 && pk[0] == 4) {
                    random_bytes(p384_priv, 48); p384_priv[0] &= 0x7F; p384_priv[47] |= 1; p384_pub[0] = 4;
                    if (!ecdh_mul(48, p384_priv, 0, 0, p384_pub + 1, p384_pub + 49) || !ecdh_mul(48, p384_priv, pk + 1, pk + 49, pre, 0)) return fail("key exchange failed");
                    pre_len = 48;
                } else return fail("unsupported key exchange curve");
                sha256_update(&transcript, hs, 4 + mlen);
                hs_secret[0] = curve >> 8; hs_secret[1] = curve;   /* запомнить кривую */
            } else if (v12 && mtype == 13) {                   /* 1.2: сервер просит наш сертификат — пошлём пустой */
                cert_req = 1;
                sha256_update(&transcript, hs, 4 + mlen);
            } else if (v12 && mtype == 14) {                   /* 1.2 ServerHelloDone: наш ключ, ChangeCipherSpec, Finished */
                sha256_update(&transcript, hs, 4 + mlen);
                if (!pre_len || !cert_got || !sig_ok) return fail("no key from the server");
                if (wenc) return fail("unexpected handshake message");
                if (cert_req) { static const u8 ec[7] = { 11, 0, 0, 3, 0, 0, 0 }; sha256_update(&transcript, ec, 7); if (!write_record(22, ec, 7)) return fail("can not send"); }
                int curve = hs_secret[0] << 8 | hs_secret[1];
                static u8 cke[4 + 1 + 97];
                const u8 *mine = curve == 0x001d ? pub : curve == 0x0017 ? p256_pub : p384_pub;
                int ml = curve == 0x001d ? 32 : curve == 0x0017 ? 65 : 97;
                cke[0] = 16; cke[1] = 0; cke[2] = 0; cke[3] = 1 + ml; cke[4] = ml;
                memcpy(cke + 5, mine, ml);
                sha256_update(&transcript, cke, 5 + ml);
                if (!write_record(22, cke, 5 + ml)) return fail("can not send");
                u8 seed[64], kb[40];
                memcpy(seed, client_random, 32); memcpy(seed + 32, server_random, 32);
                prf12(pre, pre_len, "master secret", seed, 64, master12, 48);
                memcpy(seed, server_random, 32); memcpy(seed + 32, client_random, 32);
                prf12(master12, 48, "key expansion", seed, 64, kb, 40);
                aes128_init(&wkey, kb); aes128_init(&rkey, kb + 16);
                memset(wiv, 0, 12); memset(riv, 0, 12);
                memcpy(wiv, kb + 32, 4); memcpy(riv, kb + 36, 4);
                static const u8 ccs[6] = { 20, 3, 3, 0, 1, 1 };
                tcp_write(ccs, 6);
                wenc = 1; wseq = 0;
                u8 h[32], fin[4 + 12];
                sha256_final(&transcript, h);
                fin[0] = 20; fin[1] = 0; fin[2] = 0; fin[3] = 12;
                prf12(master12, 48, "client finished", h, 32, fin + 4, 12);
                sha256_update(&transcript, fin, 16);
                if (!write_record(22, fin, 16)) return fail("can not send");
            } else if (v12 && mtype == 20) {                   /* 1.2 Finished сервера (уже шифрованный) */
                if (!wenc || !encrypted) return fail("unexpected handshake message");
                u8 h[32], want[12];
                sha256_final(&transcript, h);
                prf12(master12, 48, "server finished", h, 32, want, 12);
                if (mlen != 12 || memcmp(want, m, 12) != 0) return fail("server Finished is wrong");
                done = 1;
            } else if (mtype == 20) {                          /* Finished сервера */
                if (!cert_got || !sig_ok) return fail("the server sent no certificate");   /* (4.5) без сертификата не верим */
                u8 fk[32], want[32], h[32];
                hkdf_expand_label(s_hs, "finished", 0, 0, fk, 32);
                sha256_final(&transcript, h);
                hmac_sha256(fk, 32, h, 32, want);
                if (mlen != 32 || memcmp(want, m, 32) != 0) return fail("server Finished is wrong");
                sha256_update(&transcript, hs, 4 + mlen);
                /* ключи для данных */
                u8 derived[32], empty[32], c_ap[32], s_ap[32];
                sha256("", 0, empty);
                hkdf_expand_label(hs_secret, "derived", empty, 32, derived, 32);
                hkdf_extract(derived, 32, zero, 32, master);
                derive(master, "c ap traffic", c_ap);
                derive(master, "s ap traffic", s_ap);
                /* наш Finished (ещё ключами рукопожатия) */
                u8 cfk[32], fin[4 + 32];
                hkdf_expand_label(c_hs, "finished", 0, 0, cfk, 32);
                sha256_final(&transcript, h);
                fin[0] = 20; fin[1] = 0; fin[2] = 0; fin[3] = 32;
                hmac_sha256(cfk, 32, h, 32, fin + 4);
                static const u8 ccs[6] = { 20, 3, 3, 0, 1, 1 };   /* для совместимости */
                tcp_write(ccs, 6);
                if (!write_record(22, fin, 36)) return fail("can not send");
                set_keys(&rkey, riv, s_ap); rseq = 0;
                set_keys(&wkey, wiv, c_ap); wseq = 0;
                done = 1;
            } else {
                /* Certificate — проверить цепочку; CertificateVerify — подпись сервера
                   (её проверяем ДО того, как добавить в отпечаток: подписан отпечаток "до неё") */
                if (mtype == 11 && cert_got) return fail("unexpected handshake message");
                if (mtype == 11 && !check_certificate(m, mlen, host)) return 0;
                if (mtype == 15 && !check_cert_verify(m, mlen)) return 0;
                sha256_update(&transcript, hs, 4 + mlen);
            }
        next:
            memmove(hs, hs + 4 + mlen, hs_len - 4 - mlen);
            hs_len -= 4 + mlen;
            if (done) break;
        }
    }
    return 1;
}

static int tls_write0(const void *data, int len)
{
    const u8 *d = data;
    while (len > 0) {
        int n = len < 16000 ? len : 16000;
        if (!write_record(23, d, n)) return 0;
        d += n; len -= n;
    }
    return 1;
}

/* Как tcp_read: >0 байт, 0 — тишина, -1 — конец */
static int tls_read0(u8 *buf, int max, int timeout_ms)
{
    (void)timeout_ms;
    while (pt_pos >= pt_len) {
        if (closed) return -1;
        int len, type = read_record(&len);
        if (!type) { closed = 1; return -1; }
        if (type == 21) { closed = 1; return -1; }     /* close_notify: "я всё" */
        if (type != 23) continue;                      /* NewSessionTicket и т.п. — пропустить */
        pt_len = len; pt_pos = 0;
    }
    int n = pt_len - pt_pos < max ? pt_len - pt_pos : max;
    memcpy(buf, pt + pt_pos, n);
    pt_pos += n;
    return n;
}

static void tls_close0(void)
{
    if (encrypted && !closed) {
        static const u8 alert[2] = { 1, 0 };           /* close_notify */
        write_record(21, alert, 2);
    }
    encrypted = 0;
}

int tls_write(const void *data, int len) { mx_take(1); int r = tls_write0(data, len); mx_give(); return r; }
int tls_read(u8 *buf, int max, int timeout_ms) { mx_take(1); int r = tls_read0(buf, max, timeout_ms); mx_give(); return r; }
void tls_close(void) { mx_take(1); tls_close0(); mx_give(); }
int tls_try_read(u8 *buf, int max)       /* (4.1) боковое: не ждать, если TLS занят другим — 0 */
{
    if (!mx_take(0)) return 0;
    int r = tls_read0(buf, max, 0);
    mx_give();
    return r;
}
