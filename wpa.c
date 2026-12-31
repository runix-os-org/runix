/* ============================================================
   wpa.c — защита Wi-Fi WPA2 (с 3.3). Одинакова для любого
   Wi-Fi-адаптера: драйвер только передаёт кадры туда-обратно.

   Как телефон подключается к домашнему Wi-Fi с паролем:
     1. Из пароля и имени сети делаем общий ключ PMK (32 байта):
        PBKDF2 — SHA-1 4096 раз (медленно нарочно, против перебора).
     2. "Рукопожатие" из 4 сообщений (EAPOL-Key): роутер и мы
        обмениваемся случайными числами (ANonce, SNonce) и из них
        и PMK оба получают ключ сеанса PTK. Пароль по воздуху
        не летит никогда — только доказательство (MIC), что мы его знаем.
     3. В 3-м сообщении роутер присылает групповой ключ GTK
        (для широковещательных пакетов), завёрнутый ключом KEK.
     4. Дальше каждый пакет шифруется AES-CCMP ключом TK:
        AES в режиме счётчика + 8 байт подписи (MIC).
   Всё проверено на примерах из стандарта IEEE 802.11 (wpa_selftest).
   ============================================================ */
#ifdef HOSTTEST
#include "hoststub.h"
#else
#include "runix.h"
#endif

/* ---------- SHA-1 ---------- */
struct sha1 { u32 h[5]; u32 len; u8 buf[64]; int n; };
#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))
static void sha1_block(struct sha1 *c)
{
    u32 w[80], a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 16; i++) w[i] = (u32)c->buf[i * 4] << 24 | c->buf[i * 4 + 1] << 16 | c->buf[i * 4 + 2] << 8 | c->buf[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        u32 k, fn;
        if (i < 20) { fn = (b & d) | (~b & e); k = 0x5A827999; }
        else if (i < 40) { fn = b ^ d ^ e; k = 0x6ED9EBA1; }
        else if (i < 60) { fn = (b & d) | (b & e) | (d & e); k = 0x8F1BBCDC; }
        else { fn = b ^ d ^ e; k = 0xCA62C1D6; }
        u32 t = ROL(a, 5) + fn + f + k + w[i];
        f = e; e = d; d = ROL(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e; c->h[4] += f;
}
static void sha1_init(struct sha1 *c)
{
    c->h[0] = 0x67452301; c->h[1] = 0xEFCDAB89; c->h[2] = 0x98BADCFE; c->h[3] = 0x10325476; c->h[4] = 0xC3D2E1F0;
    c->len = 0; c->n = 0;
}
static void sha1_add(struct sha1 *c, const void *d, int n)
{
    const u8 *p = d;
    while (n--) { c->buf[c->n++] = *p++; c->len++; if (c->n == 64) { sha1_block(c); c->n = 0; } }
}
static void sha1_end(struct sha1 *c, u8 out[20])
{
    u32 bits = c->len * 8;
    u8 one = 0x80, z = 0;
    sha1_add(c, &one, 1);
    while (c->n != 56) sha1_add(c, &z, 1);
    u8 l[8] = { 0, 0, 0, 0, bits >> 24, bits >> 16, bits >> 8, bits };
    sha1_add(c, l, 8);
    for (int i = 0; i < 20; i++) out[i] = c->h[i / 4] >> (24 - i % 4 * 8);
}
void sha1(const void *d, int n, u8 out[20]) { struct sha1 c; sha1_init(&c); sha1_add(&c, d, n); sha1_end(&c, out); }

/* HMAC-SHA1 из нескольких кусков данных (до 4) */
static void hmac_sha1_v(const u8 *key, int kl, int parts, const void **d, const int *l, u8 out[20])
{
    u8 k[64], kh[20], in[20];
    memset(k, 0, 64);
    if (kl > 64) { sha1(key, kl, kh); memcpy(k, kh, 20); } else memcpy(k, key, kl);
    struct sha1 c;
    u8 pad[64];
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha1_init(&c); sha1_add(&c, pad, 64);
    for (int i = 0; i < parts; i++) sha1_add(&c, d[i], l[i]);
    sha1_end(&c, in);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha1_init(&c); sha1_add(&c, pad, 64); sha1_add(&c, in, 20); sha1_end(&c, out);
}
void hmac_sha1(const u8 *key, int kl, const void *d, int n, u8 out[20])
{
    const void *dd[1] = { d }; int ll[1] = { n };
    hmac_sha1_v(key, kl, 1, dd, ll, out);
}

/* PMK = PBKDF2-HMAC-SHA1(пароль, имя сети, 4096, 32 байта) */
void wpa_pmk(const char *pass, const u8 *ssid, int sl, u8 pmk[32])
{
    int pl = strlen(pass);
    for (int blk = 1; blk <= 2; blk++) {
        u8 salt[40], u[20], t[20];
        memcpy(salt, ssid, sl);
        salt[sl] = 0; salt[sl + 1] = 0; salt[sl + 2] = 0; salt[sl + 3] = blk;
        hmac_sha1((const u8 *)pass, pl, salt, sl + 4, u);
        memcpy(t, u, 20);
        for (int i = 1; i < 4096; i++) {
            hmac_sha1((const u8 *)pass, pl, u, 20, u);
            for (int j = 0; j < 20; j++) t[j] ^= u[j];
        }
        memcpy(pmk + (blk - 1) * 20, t, blk == 1 ? 20 : 12);
    }
}

/* PRF из стандарта: HMAC-SHA1(ключ, "метка" 0 данные счётчик), сколько нужно байт */
void wpa_prf(const u8 *key, int kl, const char *label, const u8 *data, int dl, u8 *out, int ol)
{
    u8 zero = 0, h[20];
    for (u8 i = 0; ol > 0; i++) {
        const void *d[4] = { label, &zero, data, &i };
        int l[4] = { (int)strlen(label), 1, dl, 1 };
        hmac_sha1_v(key, kl, 4, d, l, h);
        int n = ol < 20 ? ol : 20;
        memcpy(out, h, n);
        out += n; ol -= n;
    }
}

static int mem_lt(const u8 *a, const u8 *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return a[i] < b[i]; return 0; }

/* PTK (48 байт: KCK 16 | KEK 16 | TK 16) из PMK, адресов и двух случайных чисел */
void wpa_ptk(const u8 pmk[32], const u8 aa[6], const u8 spa[6], const u8 anonce[32], const u8 snonce[32], u8 ptk[48])
{
    u8 d[76];
    int a = mem_lt(aa, spa, 6);
    memcpy(d, a ? aa : spa, 6); memcpy(d + 6, a ? spa : aa, 6);
    a = mem_lt(anonce, snonce, 32);
    memcpy(d + 12, a ? anonce : snonce, 32); memcpy(d + 44, a ? snonce : anonce, 32);
    wpa_prf(pmk, 32, "Pairwise key expansion", d, 76, ptk, 48);
}

/* RFC 3394: развернуть ключ, завёрнутый KEK. n — длина in (кратна 8, >= 24). 1 — подпись сошлась */
int aes_unwrap(const u8 kek[16], const u8 *in, int n, u8 *out)
{
    struct aes128 k;
    int m = n / 8 - 1;
    u8 a[8], b[16];
    if (n < 24 || n % 8) return 0;
    aes128_init(&k, kek);
    memcpy(a, in, 8);
    memcpy(out, in + 8, m * 8);
    for (int j = 5; j >= 0; j--)
        for (int i = m; i >= 1; i--) {
            u32 t = m * j + i;
            memcpy(b, a, 8);
            b[7] ^= t; b[6] ^= t >> 8; b[5] ^= t >> 16; b[4] ^= t >> 24;
            memcpy(b + 8, out + (i - 1) * 8, 8);
            aes128_decrypt(&k, b, b);
            memcpy(a, b, 8);
            memcpy(out + (i - 1) * 8, b + 8, 8);
        }
    for (int i = 0; i < 8; i++) if (a[i] != 0xA6) return 0;
    return 1;
}

/* RFC 3394: завернуть ключ (нужно виртуальному роутеру). n кратно 8; out — n + 8 байт */
void aes_wrap(const u8 kek[16], const u8 *in, int n, u8 *out)
{
    struct aes128 k;
    int m = n / 8;
    u8 a[8], b[16];
    aes128_init(&k, kek);
    memset(a, 0xA6, 8);
    memcpy(out + 8, in, n);
    for (int j = 0; j < 6; j++)
        for (int i = 1; i <= m; i++) {
            memcpy(b, a, 8); memcpy(b + 8, out + i * 8, 8);
            aes128_encrypt(&k, b, b);
            u32 t = m * j + i;
            memcpy(a, b, 8);
            a[7] ^= t; a[6] ^= t >> 8; a[5] ^= t >> 16; a[4] ^= t >> 24;
            memcpy(out + i * 8, b + 8, 8);
        }
    memcpy(out, a, 8);
}

/* ---------- AES-CCMP: шифрование кадров Wi-Fi ----------
   hdr — заголовок 802.11 (24 байта, 30 с A4, +2 с QoS), pn — номер пакета (48 бит).
   Получается: заголовок | CCMP-заголовок 8 байт | шифр | MIC 8 байт. */
static int ccmp_aad(const u8 *hdr, int hl, u8 *aad, u8 nonce[13], const u8 pn[6])
{
    int qos = (hdr[0] & 0x8C) == 0x88;                      /* данные с QoS */
    int a4 = (hdr[1] & 3) == 3;
    int n = 0;
    aad[n++] = hdr[0] & 0x8F;                                /* подтип не защищаем */
    aad[n++] = (hdr[1] & 0xC7) | 0x40;                       /* без retry/pwr/more, с "защищено" */
    memcpy(aad + n, hdr + 4, 18); n += 18;                   /* A1 A2 A3 */
    aad[n++] = hdr[22] & 0x0F; aad[n++] = 0;                 /* только номер фрагмента */
    int o = 24;
    if (a4) { memcpy(aad + n, hdr + 24, 6); n += 6; o = 30; }
    if (qos) { aad[n++] = hdr[o] & 0x0F; aad[n++] = 0; }
    (void)hl;
    nonce[0] = qos ? hdr[o] & 0x0F : 0;
    memcpy(nonce + 1, hdr + 10, 6);                          /* A2 — отправитель */
    for (int i = 0; i < 6; i++) nonce[7 + i] = pn[5 - i];    /* PN старшим байтом вперёд */
    return n;
}
static void ccm_core(const struct aes128 *k, const u8 nonce[13], const u8 *aad, int al, u8 *data, int dl, u8 mic[8], int enc)
{
    u8 x[16], b[16], s[16];
    /* подпись (CBC-MAC) по открытому тексту */
    b[0] = 0x59; memcpy(b + 1, nonce, 13); b[14] = dl >> 8; b[15] = dl;   /* флаги: AAD есть, M=8, L=2 */
    aes128_encrypt(k, b, x);
    u8 ab[48];
    memset(ab, 0, sizeof(ab));
    ab[0] = al >> 8; ab[1] = al; memcpy(ab + 2, aad, al);
    for (int p = 0; p < al + 2; p += 16) { for (int i = 0; i < 16; i++) x[i] ^= ab[p + i]; aes128_encrypt(k, x, x); }
    /* счётчик: A_i = 01 nonce i */
    u8 a[16];
    a[0] = 0x01; memcpy(a + 1, nonce, 13);
    for (int p = 0, ctr = 1; p < dl; p += 16, ctr++) {
        int n = dl - p < 16 ? dl - p : 16;
        a[14] = ctr >> 8; a[15] = ctr;
        aes128_encrypt(k, a, s);
        if (enc) for (int i = 0; i < n; i++) x[i] ^= data[p + i];
        for (int i = 0; i < n; i++) data[p + i] ^= s[i];
        if (!enc) for (int i = 0; i < n; i++) x[i] ^= data[p + i];
        aes128_encrypt(k, x, x);
    }
    a[14] = a[15] = 0;
    aes128_encrypt(k, a, s);
    for (int i = 0; i < 8; i++) mic[i] = x[i] ^ s[i];
}
/* зашифровать: out = заголовок(с битом "защищено") + 8 + len + 8. Возвращает длину */
int ccmp_encrypt(const u8 tk[16], u64 pnv, const u8 *hdr, int hl, const u8 *data, int len, int keyid, u8 *out)
{
    struct aes128 k;
    u8 pn[6], aad[32], nonce[13];
    for (int i = 0; i < 6; i++) pn[i] = pnv >> (8 * i);
    aes128_init(&k, tk);
    memcpy(out, hdr, hl);
    out[1] |= 0x40;
    u8 *c = out + hl;
    c[0] = pn[0]; c[1] = pn[1]; c[2] = 0; c[3] = 0x20 | keyid << 6; c[4] = pn[2]; c[5] = pn[3]; c[6] = pn[4]; c[7] = pn[5];
    int al = ccmp_aad(hdr, hl, aad, nonce, pn);
    if (c + 8 != data) memmove(c + 8, data, len);           /* можно шифровать на месте */
    ccm_core(&k, nonce, aad, al, c + 8, len, c + 8 + len, 1);
    return hl + 8 + len + 8;
}
/* расшифровать кадр на месте. Возвращает длину открытых данных (с frame + hl + 8) или -1; *pn_out — номер пакета */
int ccmp_decrypt(const u8 tk[16], u8 *frame, int fl, int hl, u64 *pn_out)
{
    struct aes128 k;
    u8 pn[6], aad[32], nonce[13], mic[8];
    if (fl < hl + 16) return -1;
    u8 *c = frame + hl;
    if (!(c[3] & 0x20)) return -1;                           /* не CCMP */
    pn[0] = c[0]; pn[1] = c[1]; pn[2] = c[4]; pn[3] = c[5]; pn[4] = c[6]; pn[5] = c[7];
    int dl = fl - hl - 16;
    aes128_init(&k, tk);
    int al = ccmp_aad(frame, hl, aad, nonce, pn);
    ccm_core(&k, nonce, aad, al, c + 8, dl, mic, 0);
    int d = 0;
    for (int i = 0; i < 8; i++) d |= mic[i] ^ c[8 + dl + i];
    if (d) return -1;
    if (pn_out) { *pn_out = 0; for (int i = 5; i >= 0; i--) *pn_out = *pn_out << 8 | pn[i]; }
    return dl;
}

/* ---------- рукопожатие (мы — "клиент", supplicant) ----------
   EAPOL-Key (после заголовка 802.1X 4 байта):
     4 тип 2 (RSN) | 5 info(2) | 7 длина ключа | 9 счётчик(8) | 17 nonce(32) | 49 IV(16)
     | 65 RSC(8) | 73 резерв(8) | 81 MIC(16) | 97 длина данных(2) | 99 данные */
#define KI_VER     7
#define KI_PAIR    (1 << 3)
#define KI_INSTALL (1 << 6)
#define KI_ACK     (1 << 7)
#define KI_MIC     (1 << 8)
#define KI_SECURE  (1 << 9)
#define KI_ENC     (1 << 12)

/* RSN-описание нашей сети: WPA2, шифр CCMP, вход по паролю (PSK) */
const u8 wpa_rsn_ie[22] = { 0x30, 20, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 2, 0, 0 };

static void eapol_mic(const u8 kck[16], u8 *f, int fl)
{
    u8 h[20];
    memset(f + 81, 0, 16);
    hmac_sha1(kck, 16, f, fl, h);
    memcpy(f + 81, h, 16);
}
static int eapol_mic_ok(const u8 kck[16], const u8 *f, int fl)
{
    static u8 tmp[300];
    u8 h[20];
    if (fl > (int)sizeof(tmp)) return 0;
    memcpy(tmp, f, fl);
    memset(tmp + 81, 0, 16);
    hmac_sha1(kck, 16, tmp, fl, h);
    int d = 0;
    for (int i = 0; i < 16; i++) d |= h[i] ^ f[81 + i];
    return d == 0;
}
/* ответ: такой же заголовок, свой info, свой nonce, MIC */
static int eapol_reply(struct wpa_sta *s, const u8 *in, u16 info, const u8 *nonce, const u8 *kd, int kdl, u8 *out)
{
    int fl = 99 + kdl;
    memset(out, 0, fl);
    out[0] = in[0] == 1 ? 1 : 2; out[1] = 3; out[2] = (fl - 4) >> 8; out[3] = fl - 4;
    out[4] = 2;
    out[5] = info >> 8; out[6] = info;
    memcpy(out + 9, in + 9, 8);                               /* счётчик — как у роутера */
    if (nonce) memcpy(out + 17, nonce, 32);
    out[97] = kdl >> 8; out[98] = kdl;
    if (kdl) memcpy(out + 99, kd, kdl);
    eapol_mic(s->ptk, out, fl);
    return fl;
}
/* найти групповой ключ (KDE dd .. 00-0F-AC 01) в расшифрованных данных */
static void take_gtk(struct wpa_sta *s, const u8 *d, int n)
{
    for (int i = 0; i + 2 <= n; ) {
        int t = d[i], l = d[i + 1];
        if (t == 0xDD && l >= 6 + 16 && i + 2 + l <= n && d[i + 2] == 0 && d[i + 3] == 0x0F && d[i + 4] == 0xAC && d[i + 5] == 1) {
            s->gtk_id = d[i + 6] & 3;
            memcpy(s->gtk, d + i + 8, 16);
            s->have_gtk = 1;
        }
        if (t == 0 && l == 0) break;
        i += 2 + l;
    }
}

/* начать: пароль, имя сети, адреса роутера (AA) и наш (SPA) */
void wpa_start(struct wpa_sta *s, const char *pass, const u8 *ssid, int sl, const u8 aa[6], const u8 spa[6])
{
    memset(s, 0, sizeof(*s));
    wpa_pmk(pass, ssid, sl, s->pmk);
    memcpy(s->aa, aa, 6); memcpy(s->spa, spa, 6);
}

/* Пришёл кадр EAPOL (без 802.11/LLC-заголовка). Ответ — в out, длина (0 — не отвечать).
   s->state: 0 ждём 1-е, 1 ждём 3-е, 2 подключено; s->error — понятная причина */
int wpa_eapol_rx(struct wpa_sta *s, const u8 *f, int fl, u8 *out)
{
    if (fl < 99 || f[1] != 3 || f[4] != 2) return 0;
    u16 info = f[5] << 8 | f[6];
    int kdl = f[97] << 8 | f[98];
    if (99 + kdl > fl) return 0;
    if ((info & KI_VER) != 2) { s->error = "router wants another key version (only WPA2-PSK with AES)"; return 0; }
    if (s->replay_ok && mem_lt(f + 9, s->replay, 8)) return 0;    /* старый, повтор */
    if ((info & KI_PAIR) && (info & KI_ACK) && !(info & KI_MIC)) {     /* сообщение 1 */
        memcpy(s->anonce, f + 17, 32);
        if (!s->snonce_set) { random_bytes(s->snonce, 32); s->snonce_set = 1; }
        wpa_ptk(s->pmk, s->aa, s->spa, s->anonce, s->snonce, s->ptk);
        s->state = 1;
        return eapol_reply(s, f, 2 | KI_PAIR | KI_MIC, s->snonce, s->rsn ? s->rsn : wpa_rsn_ie, s->rsn ? s->rsn[1] + 2 : (int)sizeof(wpa_rsn_ie), out);
    }
    if (!eapol_mic_ok(s->ptk, f, fl)) { s->error = "wrong Wi-Fi password"; return 0; }
    memcpy(s->replay, f + 9, 8); s->replay_ok = 1;
    static u8 kd[256];
    int kn = 0;
    if ((info & KI_ENC) && kdl >= 24) {
        if (kdl > (int)sizeof(kd) + 8 || !aes_unwrap(s->ptk + 16, f + 99, kdl, kd)) { s->error = "can not unwrap the group key"; return 0; }
        kn = kdl - 8;
    }
    if ((info & KI_PAIR) && (info & KI_ACK) && (info & KI_INSTALL)) {  /* сообщение 3 */
        if (memcmp(f + 17, s->anonce, 32)) { s->error = "router changed its nonce"; return 0; }
        take_gtk(s, kd, kn);
        s->state = 2;
        return eapol_reply(s, f, 2 | KI_PAIR | KI_MIC | KI_SECURE, 0, 0, 0, out);
    }
    if (!(info & KI_PAIR) && (info & KI_ACK)) {                         /* новый групповой ключ */
        take_gtk(s, kd, kn);
        return eapol_reply(s, f, 2 | KI_MIC | KI_SECURE, 0, 0, 0, out);
    }
    return 0;
}

/* ---------- wpatest: примеры из стандарта IEEE 802.11 и RFC ---------- */
#ifndef HOSTTEST
static int unhex(const char *s, u8 *o) { int n = 0; while (s[0] && s[1]) { int v = 0; for (int k = 0; k < 2; k++) { char c = s[k]; v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10); } o[n++] = v; s += 2; } return n; }
static int same(const char *name, const u8 *got, const char *want)
{
    u8 w[64];
    int n = unhex(want, w), ok = !memcmp(got, w, n);
    kprintf("  %s %s\n", name, ok ? "OK" : "FAIL");
    return ok;
}
void cmd_wpatest(char *arg)
{
    (void)arg;
    u8 o[64], k[20], tk[16], hdr[24], pt[20], kek[16], wr[24];
    int good = 0;
    kprintf("WPA2 self-test:\n");
    sha1("abc", 3, o); good += same("SHA-1       ", o, "a9993e364706816aba3e25717850c26c9cd0d89d");
    memset(k, 0x0b, 20); hmac_sha1(k, 20, "Hi There", 8, o); good += same("HMAC-SHA1   ", o, "b617318655057264e28bc0b6fb378c8ef146be00");
    kprintf("  (password -> key takes a moment)\n");
    wpa_pmk("password", (const u8 *)"IEEE", 4, o); good += same("PBKDF2 (PMK)", o, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
    for (int i = 0; i < 16; i++) kek[i] = i;
    unhex("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5", wr);
    good += aes_unwrap(kek, wr, 24, o) && same("AES unwrap  ", o, "00112233445566778899aabbccddeeff");
    unhex("c97c1f67ce371185514a8a19f2bdd52f", tk); unhex("0848c32c0fd2e128a57c5030f1844408abaea5b8fcba8033", hdr); unhex("f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050", pt);
    static u8 fr[80];
    int n = ccmp_encrypt(tk, 0xB5039776E70CULL, hdr, 24, pt, 20, 0, fr);
    good += same("CCMP encrypt", fr + 24, "0ce70020769703b5f3d0a2fe9a3dbf2342a643e43246e80c3c04d0197845ce0b16f97623");
    good += ccmp_decrypt(tk, fr, n, 24, 0) == 20 && same("CCMP decrypt", fr + 32, "f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050");
    kprintf("%d of 6 passed%s\n", good, good == 6 ? ": Wi-Fi security works." : ".");
}
#endif
