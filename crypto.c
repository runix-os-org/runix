/* ============================================================
   crypto.c — криптография для HTTPS (TLS 1.3).

   SHA-256   "отпечаток": из любых данных — 32 байта. Изменишь
             одну букву — отпечаток станет совсем другим.
   HMAC      отпечаток с секретным ключом (подпись "это от своих").
   HKDF      из одного секрета делает много ключей.
   X25519    обмен ключами Диффи-Хеллмана на эллиптической
             кривой: мы и сервер посылаем друг другу открытые
             числа, а общий секрет получается у обоих одинаковый —
             и никто, кто подслушивал, его вычислить не может.
   AES-128   шифр: 16 байт + ключ -> 16 "перемешанных" байт.
   GCM       режим AES: шифрует поток и добавляет "печать"
             (16 байт), по которой видно, что данные не меняли.

   Всё по стандартам (FIPS 180-4, RFC 2104, 5869, 7748, FIPS 197,
   NIST SP 800-38D). Учебная версия: не защищена от атак по
   времени, поэтому для настоящих секретов не годится.
   ============================================================ */
#include "runix.h"

/* ---------------- SHA-256 ---------------- */
static const u32 K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(struct sha256 *c, const u8 *b)
{
    u32 w[64], a, bb, cc, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (u32)b[i * 4] << 24 | b[i * 4 + 1] << 16 | b[i * 4 + 2] << 8 | b[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; bb = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & bb) ^ (a & cc) ^ (bb & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = bb; bb = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += bb; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

void sha256_init(struct sha256 *c)
{
    static const u32 iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(c->h, iv, 32);
    c->len = 0;
    c->n = 0;
}

void sha256_update(struct sha256 *c, const void *data, int len)
{
    const u8 *d = data;
    c->len += len;
    while (len > 0) {
        int take = 64 - c->n < len ? 64 - c->n : len;
        memcpy(c->buf + c->n, d, take);
        c->n += take; d += take; len -= take;
        if (c->n == 64) { sha_block(c, c->buf); c->n = 0; }
    }
}

void sha256_final(struct sha256 *c, u8 out[32])
{
    struct sha256 t = *c;                     /* копия: c можно продолжать (нужно для TLS) */
    u32 bits_hi = (u32)(t.len >> 29), bits_lo = (u32)(t.len << 3);
    u8 pad = 0x80, zero = 0;
    sha256_update(&t, &pad, 1);
    while (t.n != 56) sha256_update(&t, &zero, 1);
    u8 lenb[8] = { bits_hi >> 24, bits_hi >> 16, bits_hi >> 8, bits_hi, bits_lo >> 24, bits_lo >> 16, bits_lo >> 8, bits_lo };
    sha256_update(&t, lenb, 8);
    for (int i = 0; i < 8; i++) { out[i * 4] = t.h[i] >> 24; out[i * 4 + 1] = t.h[i] >> 16; out[i * 4 + 2] = t.h[i] >> 8; out[i * 4 + 3] = t.h[i]; }
}

void sha256(const void *data, int len, u8 out[32])
{
    struct sha256 c;
    sha256_init(&c);
    sha256_update(&c, data, len);
    sha256_final(&c, out);
}

/* ---------------- HMAC и HKDF ---------------- */
void hmac_sha256(const u8 *key, int klen, const void *data, int len, u8 out[32])
{
    u8 k[64], pad[64], inner[32];
    memset(k, 0, 64);
    if (klen > 64) sha256(key, klen, k); else memcpy(k, key, klen);
    struct sha256 c;
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256_init(&c); sha256_update(&c, pad, 64); sha256_update(&c, data, len); sha256_final(&c, inner);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha256_init(&c); sha256_update(&c, pad, 64); sha256_update(&c, inner, 32); sha256_final(&c, out);
}

void hkdf_extract(const u8 *salt, int slen, const u8 *ikm, int ilen, u8 out[32])
{
    hmac_sha256(salt, slen, ikm, ilen, out);
}

/* HKDF-Expand-Label из TLS 1.3: "tls13 " + метка */
void hkdf_expand_label(const u8 secret[32], const char *label, const u8 *ctx, int clen, u8 *out, int olen)
{
    u8 info[100], t[32 + 100 + 1], block[32];
    int ll = strlen(label), n = 0;
    info[n++] = olen >> 8; info[n++] = olen;
    info[n++] = 6 + ll;
    memcpy(info + n, "tls13 ", 6); n += 6;
    memcpy(info + n, label, ll); n += ll;
    info[n++] = clen;
    memcpy(info + n, ctx, clen); n += clen;
    int done = 0, prev = 0;
    for (u8 i = 1; done < olen; i++) {
        int tl = 0;
        if (prev) { memcpy(t, block, 32); tl = 32; }
        memcpy(t + tl, info, n); tl += n;
        t[tl++] = i;
        hmac_sha256(secret, 32, t, tl, block);
        prev = 1;
        int take = olen - done < 32 ? olen - done : 32;
        memcpy(out + done, block, take);
        done += take;
    }
}

/* ---------------- X25519 (как в TweetNaCl) ----------------
   Числа по модулю p = 2^255 - 19 хранятся 16 "кусками" по 16 бит */
typedef long long gf[16];
static const gf gf121665 = { 0xDB41, 1 };

static void car(gf o)
{
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16);
        long long c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void sel(gf p, gf q, int b)
{
    long long c = ~(b - 1);
    for (int i = 0; i < 16; i++) { long long t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}

static void pack(u8 *o, const gf n)
{
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car(t); car(t); car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = t[i] & 0xff; o[2 * i + 1] = t[i] >> 8; }
}

static void unpack(gf o, const u8 *n)
{
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((long long)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void A(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void Z(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }

static void M(gf o, const gf a, const gf b)
{
    long long t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car(o); car(o);
}

static void S(gf o, const gf a) { M(o, a, a); }

static void inv(gf o, const gf i)
{
    gf c;
    for (int a = 0; a < 16; a++) c[a] = i[a];
    for (int a = 253; a >= 0; a--) { S(c, c); if (a != 2 && a != 4) M(c, c, i); }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}

void x25519(u8 out[32], const u8 scalar[32], const u8 point[32])
{
    u8 z[32];
    gf x, a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = scalar[i];
    z[31] = (scalar[31] & 127) | 64;
    z[0] &= 248;
    unpack(x, point);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; i--) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        sel(a, b, r); sel(c, d, r);
        A(e, a, c); Z(a, a, c); A(c, b, d); Z(b, b, d);
        S(d, e); S(f, a); M(a, c, a); M(c, b, e);
        A(e, a, c); Z(a, a, c); S(b, a); Z(c, d, f);
        M(a, c, gf121665); A(a, a, d); M(c, c, a); M(a, d, f);
        M(d, b, x); S(b, e);
        sel(a, b, r); sel(c, d, r);
    }
    inv(c, c);
    M(a, a, c);
    pack(out, a);
}

void x25519_base(u8 out[32], const u8 scalar[32])
{
    static const u8 nine[32] = { 9 };
    x25519(out, scalar, nine);
}

/* ---------------- AES-128 ---------------- */
static const u8 sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16 };

static u8 xtime(u8 x) { return (x << 1) ^ ((x >> 7) * 0x1b); }

/* (4.6) ключ 16 байт (AES-128, 10 раундов) или 32 (AES-256, 14 раундов) */
static void aes_key(u8 *rk, const u8 *key, int kl)
{
    memcpy(rk, key, kl);
    u8 rcon = 1;
    for (int i = kl; i < (kl == 32 ? 240 : 176); i += 4) {
        u8 t[4] = { rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1] };
        if (i % kl == 0) {
            u8 x = t[0];
            t[0] = sbox[t[1]] ^ rcon; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[x];
            rcon = xtime(rcon);
        } else if (kl == 32 && i % 32 == 16) for (int k = 0; k < 4; k++) t[k] = sbox[t[k]];
        for (int k = 0; k < 4; k++) rk[i + k] = rk[i - kl + k] ^ t[k];
    }
}
void aes128_init(struct aes128 *a, const u8 key[16]) { aes_key(a->rk, key, 16); }
void aes256_init(struct aes256 *a, const u8 key[32]) { aes_key(a->rk, key, 32); }

/* (4.5) столбец — одним 32-битным числом (было побайтно, в несколько раз медленнее) */
static inline u32 x2w(u32 w) { return ((w & 0x7f7f7f7f) << 1) ^ ((w >> 7 & 0x01010101) * 0x1b); }
static inline u32 mix(u32 w) { u32 x2 = x2w(w), x3 = x2 ^ w; return x2 ^ (x3 >> 8 | x3 << 24) ^ (w >> 16 | w << 16) ^ (w >> 24 | w << 8); }   /* MixColumns: сразу четыре байта */
static void aes_enc(const u8 *rk, int nr, const u8 in[16], u8 out[16])
{
    u32 s[4], t[4], k[4];
    memcpy(s, in, 16); memcpy(k, rk, 16);
    for (int i = 0; i < 4; i++) s[i] ^= k[i];
    for (int r = 1; r <= nr; r++) {
        memcpy(k, rk + r * 16, 16);
        for (int c = 0; c < 4; c++) {                                       /* SubBytes + ShiftRows */
            u32 w = sbox[s[c] & 255] | (u32)sbox[s[(c + 1) & 3] >> 8 & 255] << 8 |
                    (u32)sbox[s[(c + 2) & 3] >> 16 & 255] << 16 | (u32)sbox[s[(c + 3) & 3] >> 24] << 24;
            t[c] = (r != nr ? mix(w) : w) ^ k[c];                           /* AddRoundKey */
        }
        memcpy(s, t, 16);
    }
    memcpy(out, s, 16);
}
void aes128_encrypt(const struct aes128 *a, const u8 in[16], u8 out[16]) { aes_enc(a->rk, 10, in, out); }
void aes256_encrypt(const struct aes256 *a, const u8 in[16], u8 out[16]) { aes_enc(a->rk, 14, in, out); }

/* (3.3) расшифровка. Обратную таблицу строим из прямой. (4.6) тоже по 4 байта сразу: обратный MixColumns —
   это прямой, перед которым к столбцу прибавили 4 * (w + w, повёрнутый на два байта) */
static u8 inv_sbox[256], inv_ready;
static void aes_dec(const u8 *rk, int nr, const u8 in[16], u8 out[16])
{
    if (!inv_ready) { for (int i = 0; i < 256; i++) inv_sbox[sbox[i]] = i; inv_ready = 1; }
    u32 s[4], t[4], k[4];
    memcpy(s, in, 16); memcpy(k, rk + nr * 16, 16);
    for (int i = 0; i < 4; i++) s[i] ^= k[i];
    for (int r = nr - 1; r >= 0; r--) {
        memcpy(k, rk + r * 16, 16);
        for (int c = 0; c < 4; c++) {                                       /* обратный ShiftRows + SubBytes */
            u32 w = inv_sbox[s[c] & 255] | (u32)inv_sbox[s[(c + 3) & 3] >> 8 & 255] << 8 |
                    (u32)inv_sbox[s[(c + 2) & 3] >> 16 & 255] << 16 | (u32)inv_sbox[s[(c + 1) & 3] >> 24] << 24;
            w ^= k[c];
            if (r) { u32 y = x2w(x2w(w ^ (w >> 16 | w << 16))); w = mix(w ^ y); }
            t[c] = w;
        }
        memcpy(s, t, 16);
    }
    memcpy(out, s, 16);
}
void aes128_decrypt(const struct aes128 *a, const u8 in[16], u8 out[16]) { aes_dec(a->rk, 10, in, out); }
void aes256_decrypt(const struct aes256 *a, const u8 in[16], u8 out[16]) { aes_dec(a->rk, 14, in, out); }

/* ---------------- GCM ---------------- */
/* Умножение в поле GF(2^128) — основа "печати" GHASH */
/* (4.5) по 4 бита, с таблицей 16 x 16 байт на ключ (способ Шоупа); было по одному биту — в десятки раз медленнее */
static void gf_table(u32 m[16][4], const u8 h[16])
{
    memset(m, 0, 256);
    for (int i = 0; i < 4; i++) m[8][i] = (u32)h[i * 4] << 24 | h[i * 4 + 1] << 16 | h[i * 4 + 2] << 8 | h[i * 4 + 3];
    for (int n = 4; n; n >>= 1) {                    /* сдвиг на бит = умножение на x */
        u32 *v = m[n * 2], *o = m[n], c = v[3] & 1;
        o[3] = v[3] >> 1 | v[2] << 31; o[2] = v[2] >> 1 | v[1] << 31; o[1] = v[1] >> 1 | v[0] << 31;
        o[0] = v[0] >> 1 ^ (c ? 0xe1000000 : 0);
    }
    for (int n = 2; n < 16; n <<= 1) for (int i = 1; i < n; i++) for (int k = 0; k < 4; k++) m[n + i][k] = m[n][k] ^ m[i][k];
}
static void gf_mul(u8 x[16], u32 m[16][4])
{
    static const u16 rem[16] = { 0x0000, 0x1c20, 0x3840, 0x2460, 0x7080, 0x6ca0, 0x48c0, 0x54e0, 0xe100, 0xfd20, 0xd940, 0xc560, 0x9180, 0x8da0, 0xa9c0, 0xb5e0 };
    u32 a = 0, b = 0, c = 0, d = 0;
    for (int i = 31; i >= 0; i--) {
        const u32 *t = m[i & 1 ? x[i / 2] & 15 : x[i / 2] >> 4];
        u32 r = d & 15;
        d = (d >> 4 | c << 28) ^ t[3]; c = (c >> 4 | b << 28) ^ t[2]; b = (b >> 4 | a << 28) ^ t[1];
        a = a >> 4 ^ (u32)rem[r] << 16 ^ t[0];
    }
    u32 z[4] = { a, b, c, d };
    for (int i = 0; i < 16; i++) x[i] = z[i / 4] >> (24 - i % 4 * 8);
}

static void ghash_blocks(u8 y[16], u32 m[16][4], const u8 *d, int len)
{
    for (int i = 0; i < len; i += 16) {
        int n = len - i < 16 ? len - i : 16;
        for (int k = 0; k < n; k++) y[k] ^= d[i + k];
        gf_mul(y, m);
    }
}

/* Зашифровать (enc=1) или расшифровать (enc=0) с проверкой печати.
   iv — 12 байт. Ответ: 1 — хорошо, 0 — печать не сошлась. */
int aes_gcm(const struct aes128 *a, const u8 iv[12], const u8 *aad, int alen,
            const u8 *in, u8 *out, int len, u8 tag[16], int enc)
{
    u8 h[16], j[16], ek[16], y[16], zero[16];
    memset(zero, 0, 16);
    aes128_encrypt(a, zero, h);
    u32 m[16][4];
    gf_table(m, h);
    memcpy(j, iv, 12); j[12] = 0; j[13] = 0; j[14] = 0; j[15] = 1;
    memset(y, 0, 16);
    ghash_blocks(y, m, aad, alen);
    if (!enc) ghash_blocks(y, m, in, len);
    u8 ctr[16];
    memcpy(ctr, j, 16);
    for (int i = 0; i < len; i += 16) {                 /* режим счётчика (CTR) */
        for (int k = 15; k >= 12; k--) if (++ctr[k]) break;
        aes128_encrypt(a, ctr, ek);
        int n = len - i < 16 ? len - i : 16;
        for (int k = 0; k < n; k++) out[i + k] = in[i + k] ^ ek[k];
    }
    if (enc) ghash_blocks(y, m, out, len);
    u8 lens[16];
    u32 ab = alen * 8, cb = len * 8;
    memset(lens, 0, 16);
    lens[4] = ab >> 24; lens[5] = ab >> 16; lens[6] = ab >> 8; lens[7] = ab;
    lens[12] = cb >> 24; lens[13] = cb >> 16; lens[14] = cb >> 8; lens[15] = cb;
    for (int k = 0; k < 16; k++) y[k] ^= lens[k];
    gf_mul(y, m);
    aes128_encrypt(a, j, ek);
    u8 t[16];
    for (int k = 0; k < 16; k++) t[k] = y[k] ^ ek[k];
    if (enc) { memcpy(tag, t, 16); return 1; }
    int diff = 0;
    for (int k = 0; k < 16; k++) diff |= t[k] ^ tag[k];
    return diff == 0;
}

/* ---------------- случайные байты ----------------
   Источник "случайности": счётчик тактов процессора (RDTSC),
   таймер и часы, всё перемешанное через SHA-256. */
void random_bytes(u8 *out, int len)
{
    static u8 pool[32];
    static u32 counter;
    while (len > 0) {
        u32 lo, hi;
        __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
        struct datetime t;
        rtc_read(&t);
        /* (4.5) ещё — генератор процессора (RDRAND, если есть) и дрожание времени обращений к часам */
        u32 mix[12] = { lo, hi, timer_ticks(), counter++, t.sec, t.min, t.hour, (u32)(unsigned long)out };
        u32 ca, cb, cc, cd;
        __asm__ volatile("cpuid" : "=a"(ca), "=b"(cb), "=c"(cc), "=d"(cd) : "a"(1), "c"(0));
        for (int i = 0; i < 4; i++) {
            u32 v = 0;
            if (cc & (1u << 30)) __asm__ volatile(".byte 0x0F, 0xC7, 0xF0" : "=a"(v) : : "cc");   /* rdrand eax */
            inb(0x61);
            __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
            mix[8 + i] = v ^ lo;
        }
        struct sha256 c;
        sha256_init(&c);
        sha256_update(&c, pool, 32);
        sha256_update(&c, mix, sizeof(mix));
        u8 block[32], np[32];                    /* (4.7) своя копия: две задачи сразу не получат одно и то же число */
        sha256_final(&c, np); memcpy(pool, np, 32);
        sha256(np, 32, block);
        int take = len < 32 ? len : 32;
        memcpy(out, block, take);
        out += take; len -= take;
    }
}

/* (4.3) шифры для программ (SYS_CRYPTO): адреса уже проверены в prog.c.
   a — 10 чисел (адреса и длины), смысл — по номеру op */
int ecdh_mul(int bytes, const u8 *k, const u8 *px, const u8 *py, u8 *ox, u8 *oy);
int ecdsa_sign_p256(const u8 d[32], const u8 hash[32], u8 r[32], u8 s[32]);
#define UP(i) ((u8 *)(unsigned long)a[i])
int crypto_op(int op, u32 *a)
{
    switch (op) {
    case 0: random_bytes(UP(0), a[1]); return 1;
    case 1: sha256(UP(0), a[1], UP(2)); return 1;
    case 2: hmac_sha256(UP(0), a[1], UP(2), a[3], UP(4)); return 1;
    case 3: if (a[2]) x25519(UP(0), UP(1), UP(2)); else x25519_base(UP(0), UP(1)); return 1;
    case 4: { struct aes128 k; aes128_init(&k, UP(0)); int r = aes_gcm(&k, UP(1), UP(2), a[3], UP(4), UP(5), a[6], UP(7), a[8]); memset(&k, 0, sizeof k); return r; }
    case 5: return ecdh_mul(32, UP(0), 0, 0, UP(1), UP(2));
    case 6: return ecdsa_sign_p256(UP(0), UP(1), UP(2), UP(3));
    case 7: return ecdsa_verify(32, UP(0), UP(1), UP(2), a[3], UP(4), a[5], UP(6), 32);
    }
    return -1;
}
