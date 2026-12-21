/* ============================================================
   pubkey.c — проверка подписей: RSA и ECDSA, плюс SHA-384/512.

   Подпись — это число, которое может сделать только владелец
   секретного ключа, а проверить — любой, у кого есть открытый.
     RSA:   подпись s; считаем s^e mod n (e, n — открытый ключ) —
            должен получиться отпечаток (хеш) подписанных данных.
     ECDSA: точки на эллиптической кривой (P-256 или P-384):
            из подписи (r, s) и хеша считаем точку u1*G + u2*Q;
            её координата x должна совпасть с r.
   Числа здесь огромные (до 4096 бит), поэтому своя арифметика
   "больших чисел": кусками по 32 бита и умножение Монтгомери —
   оно берёт остаток от деления без самого деления.
   ============================================================ */
#include "runix.h"

/* ---------------- SHA-512 / SHA-384 ---------------- */
static const u64 K512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};
static const u64 H512_INIT[8] = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
};
static const u64 H384_INIT[8] = {
    0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL, 0x9159015a3070dd17ULL, 0x152fecd8f70e5939ULL,
    0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL, 0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL
};

static u64 ror64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }

static void sha512_block(u64 h[8], const u8 *b)
{
    u64 w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = 0;
        for (int k = 0; k < 8; k++) w[i] = (w[i] << 8) | b[i * 8 + k];
    }
    for (int i = 16; i < 80; i++) {
        u64 s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        u64 s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u64 a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 80; i++) {
        u64 t1 = hh + (ror64(e, 14) ^ ror64(e, 18) ^ ror64(e, 41)) + ((e & f) ^ (~e & g)) + K512[i] + w[i];
        u64 t2 = (ror64(a, 28) ^ ror64(a, 34) ^ ror64(a, 39)) + ((a & bb) ^ (a & c) ^ (bb & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

/* SHA-512 (out 64 байта) или SHA-384 (out 48 байт) */
void sha512_384(const void *data, int len, u8 *out, int is384)
{
    u64 h[8];
    u8 blk[128];
    const u8 *d = data;
    memcpy(h, is384 ? H384_INIT : H512_INIT, 64);
    int full = len / 128;
    for (int i = 0; i < full; i++) sha512_block(h, d + i * 128);
    int rest = len - full * 128;
    memset(blk, 0, 128);
    memcpy(blk, d + full * 128, rest);
    blk[rest] = 0x80;
    if (rest >= 112) { sha512_block(h, blk); memset(blk, 0, 128); }
    u32 bitlen = (u32)len * 8;
    blk[124] = bitlen >> 24; blk[125] = bitlen >> 16; blk[126] = bitlen >> 8; blk[127] = bitlen;
    blk[123] = (u32)len >> 29;
    sha512_block(h, blk);
    int n = is384 ? 6 : 8;
    for (int i = 0; i < n; i++) for (int k = 0; k < 8; k++) out[i * 8 + k] = h[i] >> (56 - k * 8);
}

/* Хеш по номеру: 1 SHA-256, 2 SHA-384, 3 SHA-512. Длина или 0 */
int hash_any(int kind, const void *d, int len, u8 *out)
{
    if (kind == 1) { sha256(d, len, out); return 32; }
    if (kind == 2) { sha512_384(d, len, out, 1); return 48; }
    if (kind == 3) { sha512_384(d, len, out, 0); return 64; }
    return 0;
}

/* ---------------- большие числа ---------------- */
#define BN_MAX 130                              /* до 4160 бит */
typedef u32 bn[BN_MAX];

static void bn_from_bytes(u32 *a, int limbs, const u8 *b, int len)
{
    for (int i = 0; i < limbs; i++) a[i] = 0;
    for (int i = 0; i < len; i++) {
        int bit = (len - 1 - i) * 8;
        if (bit / 32 < limbs) a[bit / 32] |= (u32)b[i] << (bit % 32);
    }
}

static void bn_to_bytes(const u32 *a, u8 *b, int len)
{
    for (int i = 0; i < len; i++) { int bit = (len - 1 - i) * 8; b[i] = a[bit / 32] >> (bit % 32); }
}

static int bn_cmp(const u32 *a, const u32 *b, int n)
{
    for (int i = n - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

static u32 bn_sub(u32 *r, const u32 *a, const u32 *b, int n)       /* r = a - b, ответ — заём */
{
    u64 borrow = 0;
    for (int i = 0; i < n; i++) {
        u64 t = (u64)a[i] - b[i] - borrow;
        r[i] = (u32)t;
        borrow = (t >> 32) & 1;
    }
    return borrow;
}

static u32 bn_add(u32 *r, const u32 *a, const u32 *b, int n)
{
    u64 carry = 0;
    for (int i = 0; i < n; i++) { u64 t = (u64)a[i] + b[i] + carry; r[i] = (u32)t; carry = t >> 32; }
    return carry;
}

static int bn_is_zero(const u32 *a, int n) { for (int i = 0; i < n; i++) if (a[i]) return 0; return 1; }

/* Модуль для умножения Монтгомери: m, n0 = -m^-1 mod 2^32, r2 = R^2 mod m */
struct mod { u32 m[BN_MAX], r2[BN_MAX], one[BN_MAX]; u32 n0; int n; };

static void mod_init(struct mod *M, const u32 *m, int n)
{
    M->n = n;
    for (int i = 0; i < n; i++) M->m[i] = m[i];
    u32 inv = 1;                                            /* m[0]^-1 по Ньютону */
    for (int i = 0; i < 5; i++) inv *= 2 - m[0] * inv;
    M->n0 = -inv;
    u32 x[BN_MAX];                                         /* r2: удваиваем 1, отнимая m, 2*32*n раз */
    for (int i = 0; i < n; i++) x[i] = 0;
    x[0] = 1;
    for (int k = 0; k < 64 * n; k++) {
        u32 top = x[n - 1] >> 31;
        for (int i = n - 1; i > 0; i--) x[i] = (x[i] << 1) | (x[i - 1] >> 31);
        x[0] <<= 1;
        if (top || bn_cmp(x, m, n) >= 0) bn_sub(x, x, m, n);
    }
    for (int i = 0; i < n; i++) M->r2[i] = x[i];
    for (int i = 0; i < n; i++) M->one[i] = 0;
    M->one[0] = 1;
}

/* r = a * b / R mod m */
static void mont_mul(const struct mod *M, u32 *r, const u32 *a, const u32 *b)
{
    int n = M->n;
    u32 t[BN_MAX + 2];
    for (int i = 0; i < n + 2; i++) t[i] = 0;
    for (int i = 0; i < n; i++) {
        u64 c = 0;
        for (int j = 0; j < n; j++) { c += (u64)a[j] * b[i] + t[j]; t[j] = (u32)c; c >>= 32; }
        c += t[n]; t[n] = (u32)c; t[n + 1] = (u32)(c >> 32);
        u32 m = t[0] * M->n0;
        c = (u64)m * M->m[0] + t[0];
        c >>= 32;
        for (int j = 1; j < n; j++) { c += (u64)m * M->m[j] + t[j]; t[j - 1] = (u32)c; c >>= 32; }
        c += t[n]; t[n - 1] = (u32)c; c >>= 32;
        t[n] = t[n + 1] + (u32)c;
        t[n + 1] = 0;
    }
    if (t[n] || bn_cmp(t, M->m, n) >= 0) bn_sub(t, t, M->m, n);
    for (int i = 0; i < n; i++) r[i] = t[i];
}

static void to_mont(const struct mod *M, u32 *r, const u32 *a) { mont_mul(M, r, a, M->r2); }
static void from_mont(const struct mod *M, u32 *r, const u32 *a) { mont_mul(M, r, a, M->one); }

/* r = a^e mod m (a и r — в обычном виде), e — байты (старший первый) */
static void mod_exp(const struct mod *M, u32 *r, const u32 *a, const u8 *e, int elen)
{
    u32 base[BN_MAX], acc[BN_MAX];
    to_mont(M, base, a);
    to_mont(M, acc, M->one);
    for (int i = 0; i < elen; i++)
        for (int b = 7; b >= 0; b--) {
            mont_mul(M, acc, acc, acc);
            if ((e[i] >> b) & 1) mont_mul(M, acc, acc, base);
        }
    from_mont(M, r, acc);
}

/* ---------------- RSA ---------------- */
static struct mod rsa_m;

/* s^e mod n -> em (k байт, k — длина n). 1 — получилось */
static int rsa_public(const u8 *n, int nlen, const u8 *e, int elen, const u8 *sig, int slen, u8 *em)
{
    while (nlen > 1 && n[0] == 0) { n++; nlen--; }
    if (nlen > (BN_MAX - 2) * 4 || slen > nlen) return 0;
    int limbs = (nlen + 3) / 4;
    u32 mm[BN_MAX], s[BN_MAX], r[BN_MAX];
    bn_from_bytes(mm, limbs, n, nlen);
    bn_from_bytes(s, limbs, sig, slen);
    if (bn_cmp(s, mm, limbs) >= 0) return 0;
    mod_init(&rsa_m, mm, limbs);
    mod_exp(&rsa_m, r, s, e, elen);
    bn_to_bytes(r, em, nlen);
    return nlen;
}

/* RSA PKCS#1 v1.5: em = 00 01 FF..FF 00 DigestInfo(хеш) */
int rsa_verify_pkcs1(const u8 *n, int nlen, const u8 *e, int elen, const u8 *sig, int slen, int hash_kind, const u8 *hash)
{
    static const u8 di256[19] = { 0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20 };
    static const u8 di384[19] = { 0x30,0x41,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x02,0x05,0x00,0x04,0x30 };
    static const u8 di512[19] = { 0x30,0x51,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x03,0x05,0x00,0x04,0x40 };
    static u8 em[BN_MAX * 4];
    int k = rsa_public(n, nlen, e, elen, sig, slen, em);
    if (!k) return 0;
    int hl = hash_kind == 1 ? 32 : hash_kind == 2 ? 48 : 64;
    const u8 *di = hash_kind == 1 ? di256 : hash_kind == 2 ? di384 : di512;
    int tlen = 19 + hl;
    if (k < tlen + 11 || em[0] != 0 || em[1] != 1) return 0;
    for (int i = 2; i < k - tlen - 1; i++) if (em[i] != 0xFF) return 0;
    if (em[k - tlen - 1] != 0) return 0;
    return memcmp(em + k - tlen, di, 19) == 0 && memcmp(em + k - hl, hash, hl) == 0;
}

/* RSA-PSS (MGF1 с тем же хешем, соль длиной в хеш) — так подписывает сервер в TLS 1.3 */
int rsa_verify_pss(const u8 *n, int nlen, const u8 *e, int elen, const u8 *sig, int slen, int hash_kind, const u8 *mhash)
{
    static u8 em[BN_MAX * 4], db[BN_MAX * 4], mp[8 + 64 + 64];
    while (nlen > 1 && n[0] == 0) { n++; nlen--; }
    int k = rsa_public(n, nlen, e, elen, sig, slen, em);
    if (!k) return 0;
    int hl = hash_kind == 1 ? 32 : hash_kind == 2 ? 48 : 64;
    int modbits = nlen * 8;
    for (u8 top = n[0]; !(top & 0x80); top <<= 1) modbits--;
    int embits = modbits - 1, emlen = (embits + 7) / 8;
    const u8 *e_m = em + (k - emlen);                       /* если длина em на байт меньше k */
    if (emlen < hl * 2 + 2 || e_m[emlen - 1] != 0xBC) return 0;
    int dblen = emlen - hl - 1;
    const u8 *h = e_m + dblen;
    /* dbMask = MGF1(H): хеш(H || счётчик) подряд */
    for (int done = 0, c = 0; done < dblen; c++) {
        u8 in[64 + 4], out[64];
        memcpy(in, h, hl);
        in[hl] = c >> 24; in[hl + 1] = c >> 16; in[hl + 2] = c >> 8; in[hl + 3] = c;
        hash_any(hash_kind, in, hl + 4, out);
        for (int i = 0; i < hl && done < dblen; i++, done++) db[done] = e_m[done] ^ out[i];
    }
    db[0] &= 0xFF >> (8 * emlen - embits);
    int i = 0;
    while (i < dblen - hl - 1 && db[i] == 0) i++;
    if (db[i] != 0x01 || dblen - i - 1 != hl) return 0;   /* соль — ровно hl байт */
    memset(mp, 0, 8);
    memcpy(mp + 8, mhash, hl);
    memcpy(mp + 8 + hl, db + i + 1, hl);
    u8 hh[64];
    hash_any(hash_kind, mp, 8 + 2 * hl, hh);
    return memcmp(hh, h, hl) == 0;
}

/* ---------------- ECDSA на кривых P-256 и P-384 ---------------- */
struct curve { int bytes; const u8 *p, *n, *gx, *gy; };
static const u8 p256_p[32] = { 0xFF,0xFF,0xFF,0xFF,0x00,0x00,0x00,0x01,0,0,0,0,0,0,0,0,0,0,0,0,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF };
static const u8 p256_n[32] = { 0xFF,0xFF,0xFF,0xFF,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xBC,0xE6,0xFA,0xAD,0xA7,0x17,0x9E,0x84,0xF3,0xB9,0xCA,0xC2,0xFC,0x63,0x25,0x51 };
static const u8 p256_gx[32] = { 0x6B,0x17,0xD1,0xF2,0xE1,0x2C,0x42,0x47,0xF8,0xBC,0xE6,0xE5,0x63,0xA4,0x40,0xF2,0x77,0x03,0x7D,0x81,0x2D,0xEB,0x33,0xA0,0xF4,0xA1,0x39,0x45,0xD8,0x98,0xC2,0x96 };
static const u8 p256_gy[32] = { 0x4F,0xE3,0x42,0xE2,0xFE,0x1A,0x7F,0x9B,0x8E,0xE7,0xEB,0x4A,0x7C,0x0F,0x9E,0x16,0x2B,0xCE,0x33,0x57,0x6B,0x31,0x5E,0xCE,0xCB,0xB6,0x40,0x68,0x37,0xBF,0x51,0xF5 };
static const u8 p384_p[48] = { 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFE,0xFF,0xFF,0xFF,0xFF,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0xFF,0xFF };
static const u8 p384_n[48] = { 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
    0xC7,0x63,0x4D,0x81,0xF4,0x37,0x2D,0xDF,0x58,0x1A,0x0D,0xB2,0x48,0xB0,0xA7,0x7A,0xEC,0xEC,0x19,0x6A,0xCC,0xC5,0x29,0x73 };
static const u8 p384_gx[48] = { 0xAA,0x87,0xCA,0x22,0xBE,0x8B,0x05,0x37,0x8E,0xB1,0xC7,0x1E,0xF3,0x20,0xAD,0x74,0x6E,0x1D,0x3B,0x62,0x8B,0xA7,0x9B,0x98,
    0x59,0xF7,0x41,0xE0,0x82,0x54,0x2A,0x38,0x55,0x02,0xF2,0x5D,0xBF,0x55,0x29,0x6C,0x3A,0x54,0x5E,0x38,0x72,0x76,0x0A,0xB7 };
static const u8 p384_gy[48] = { 0x36,0x17,0xDE,0x4A,0x96,0x26,0x2C,0x6F,0x5D,0x9E,0x98,0xBF,0x92,0x92,0xDC,0x29,0xF8,0xF4,0x1D,0xBD,0x28,0x9A,0x14,0x7C,
    0xE9,0xDA,0x31,0x13,0xB5,0xF0,0xB8,0xC0,0x0A,0x60,0xB1,0xCE,0x1D,0x7E,0x81,0x9D,0x7A,0x43,0x1D,0x7C,0x90,0xEA,0x0E,0x5F };

static struct mod F, N;                        /* поле (по p) и порядок кривой (по n) */
static int L;                                  /* сколько 32-битных кусков */
struct pt { u32 x[12], y[12], z[12]; int inf; };   /* точка (Якоби: x/z^2, y/z^3), всё в виде Монтгомери */

static void fadd(u32 *r, const u32 *a, const u32 *b) { u32 c = bn_add(r, a, b, L); if (c || bn_cmp(r, F.m, L) >= 0) bn_sub(r, r, F.m, L); }
static void fsub(u32 *r, const u32 *a, const u32 *b) { if (bn_sub(r, a, b, L)) bn_add(r, r, F.m, L); }
static void fmul(u32 *r, const u32 *a, const u32 *b) { mont_mul(&F, r, a, b); }

static void pt_double(struct pt *r, const struct pt *p)
{
    if (p->inf || bn_is_zero(p->y, L)) { r->inf = 1; return; }
    u32 d[12], g[12], b[12], a[12], t1[12], t2[12], x3[12], z3[12], y3[12];
    fmul(d, p->z, p->z);                       /* delta = Z^2 */
    fmul(g, p->y, p->y);                       /* gamma = Y^2 */
    fmul(b, p->x, g);                          /* beta = X*gamma */
    fsub(t1, p->x, d); fadd(t2, p->x, d); fmul(a, t1, t2);
    fadd(t1, a, a); fadd(a, t1, a);            /* alpha = 3(X-delta)(X+delta), так как a = -3 */
    fmul(x3, a, a);
    fadd(t1, b, b); fadd(t1, t1, t1); fadd(t2, t1, t1);   /* t1 = 4beta, t2 = 8beta */
    fsub(x3, x3, t2);
    fadd(t2, p->y, p->z); fmul(z3, t2, t2); fsub(z3, z3, g); fsub(z3, z3, d);
    fsub(t1, t1, x3); fmul(y3, a, t1);
    fmul(t2, g, g); fadd(t2, t2, t2); fadd(t2, t2, t2); fadd(t2, t2, t2);   /* 8 gamma^2 */
    fsub(y3, y3, t2);
    memcpy(r->x, x3, L * 4); memcpy(r->y, y3, L * 4); memcpy(r->z, z3, L * 4);
    r->inf = 0;
}

static void pt_add(struct pt *r, const struct pt *p, const struct pt *q)
{
    if (p->inf) { *r = *q; return; }
    if (q->inf) { *r = *p; return; }
    u32 z1z1[12], z2z2[12], u1[12], u2[12], s1[12], s2[12], h[12], rr[12], hh[12], hhh[12], t[12], x3[12], y3[12], z3[12];
    fmul(z1z1, p->z, p->z); fmul(z2z2, q->z, q->z);
    fmul(u1, p->x, z2z2); fmul(u2, q->x, z1z1);
    fmul(t, q->z, z2z2); fmul(s1, p->y, t);
    fmul(t, p->z, z1z1); fmul(s2, q->y, t);
    if (bn_cmp(u1, u2, L) == 0) {
        if (bn_cmp(s1, s2, L) == 0) { pt_double(r, p); return; }
        r->inf = 1; return;
    }
    fsub(h, u2, u1); fsub(rr, s2, s1);
    fmul(hh, h, h); fmul(hhh, hh, h);
    fmul(t, u1, hh);                           /* U1*H^2 */
    fmul(x3, rr, rr); fsub(x3, x3, hhh); fsub(x3, x3, t); fsub(x3, x3, t);
    fsub(y3, t, x3); fmul(y3, rr, y3); fmul(t, s1, hhh); fsub(y3, y3, t);
    fmul(z3, p->z, q->z); fmul(z3, z3, h);
    memcpy(r->x, x3, L * 4); memcpy(r->y, y3, L * 4); memcpy(r->z, z3, L * 4);
    r->inf = 0;
}

static void pt_mul(struct pt *r, const struct pt *p, const u32 *k)    /* r = k * p (k — обычное число) */
{
    struct pt acc;
    acc.inf = 1;
    for (int i = L * 32 - 1; i >= 0; i--) {
        pt_double(&acc, &acc);
        if ((k[i / 32] >> (i % 32)) & 1) pt_add(&acc, &acc, p);
    }
    *r = acc;
}

/* Проверить подпись (r, s) хеша hash (hl байт) открытым ключом — точкой (qx, qy) */
int ecdsa_verify(int bytes, const u8 *qx, const u8 *qy, const u8 *rb, int rlen, const u8 *sb, int slen, const u8 *hash, int hl)
{
    const u8 *cp, *cn, *cgx, *cgy;
    if (bytes == 32) { cp = p256_p; cn = p256_n; cgx = p256_gx; cgy = p256_gy; }
    else if (bytes == 48) { cp = p384_p; cn = p384_n; cgx = p384_gx; cgy = p384_gy; }
    else return 0;
    L = bytes / 4;
    while (rlen > bytes && *rb == 0) { rb++; rlen--; }
    while (slen > bytes && *sb == 0) { sb++; slen--; }
    if (rlen > bytes || slen > bytes) return 0;
    u32 p[12], n[12], r[12], s[12], e[12], w[12], u1[12], u2[12], t[12];
    bn_from_bytes(p, L, cp, bytes); bn_from_bytes(n, L, cn, bytes);
    bn_from_bytes(r, L, rb, rlen); bn_from_bytes(s, L, sb, slen);
    if (bn_is_zero(r, L) || bn_is_zero(s, L) || bn_cmp(r, n, L) >= 0 || bn_cmp(s, n, L) >= 0) return 0;
    bn_from_bytes(e, L, hash, hl > bytes ? bytes : hl);   /* хеш длиннее кривой — берём начало */
    if (bn_cmp(e, n, L) >= 0) bn_sub(e, e, n, L);
    mod_init(&F, p, L);
    mod_init(&N, n, L);
    u8 nm2[48];                                            /* w = s^(n-2) mod n = 1/s */
    u32 n2[12], two[12] = { 2 };
    bn_sub(n2, n, two, L);
    bn_to_bytes(n2, nm2, bytes);
    mod_exp(&N, w, s, nm2, bytes);
    to_mont(&N, t, e); mont_mul(&N, u1, t, w);              /* u1 = e*w */
    to_mont(&N, t, r); mont_mul(&N, u2, t, w);              /* u2 = r*w */
    struct pt G, Q, A, B;
    u32 tmp[12];
    bn_from_bytes(tmp, L, cgx, bytes); to_mont(&F, G.x, tmp);
    bn_from_bytes(tmp, L, cgy, bytes); to_mont(&F, G.y, tmp);
    to_mont(&F, G.z, F.one); G.inf = 0;
    bn_from_bytes(tmp, L, qx, bytes); if (bn_cmp(tmp, p, L) >= 0) return 0; to_mont(&F, Q.x, tmp);
    bn_from_bytes(tmp, L, qy, bytes); if (bn_cmp(tmp, p, L) >= 0) return 0; to_mont(&F, Q.y, tmp);
    to_mont(&F, Q.z, F.one); Q.inf = 0;
    pt_mul(&A, &G, u1);
    pt_mul(&B, &Q, u2);
    pt_add(&A, &A, &B);
    if (A.inf) return 0;
    /* x = X / Z^2: обратное через степень p-2 */
    u32 zi[12], z2[12], x[12], pm2[12];
    u8 pm2b[48];
    bn_sub(pm2, p, two, L);
    bn_to_bytes(pm2, pm2b, bytes);
    from_mont(&F, tmp, A.z);
    mod_exp(&F, zi, tmp, pm2b, bytes);                     /* 1/Z (обычный вид) */
    to_mont(&F, zi, zi);
    fmul(z2, zi, zi);
    fmul(x, A.x, z2);
    from_mont(&F, x, x);
    if (bn_cmp(x, n, L) >= 0) bn_sub(x, x, n, L);
    return bn_cmp(x, r, L) == 0;
}

/* ECDH на P-256 / P-384 (обмен ключами TLS 1.3, когда сайт не умеет x25519):
   (ox, oy) = k * точка; точка 0 — образующая G. 1 — получилось */
int ecdh_mul(int bytes, const u8 *k, const u8 *px, const u8 *py, u8 *ox, u8 *oy)
{
    const u8 *cp, *cn, *cgx, *cgy;
    if (bytes == 32) { cp = p256_p; cn = p256_n; cgx = p256_gx; cgy = p256_gy; }
    else if (bytes == 48) { cp = p384_p; cn = p384_n; cgx = p384_gx; cgy = p384_gy; }
    else return 0;
    L = bytes / 4;
    u32 p[12], n[12], kk[12], tmp[12], two[12] = { 2 };
    bn_from_bytes(p, L, cp, bytes); bn_from_bytes(n, L, cn, bytes);
    bn_from_bytes(kk, L, k, bytes);
    if (bn_is_zero(kk, L) || bn_cmp(kk, n, L) >= 0) return 0;
    mod_init(&F, p, L);
    struct pt P, R;
    bn_from_bytes(tmp, L, px ? px : cgx, bytes); if (bn_cmp(tmp, p, L) >= 0) return 0; to_mont(&F, P.x, tmp);
    bn_from_bytes(tmp, L, py ? py : cgy, bytes); if (bn_cmp(tmp, p, L) >= 0) return 0; to_mont(&F, P.y, tmp);
    to_mont(&F, P.z, F.one); P.inf = 0;
    pt_mul(&R, &P, kk);
    if (R.inf) return 0;
    u32 zi[12], z2[12], z3[12], x[12], y[12], pm2[12];
    u8 pm2b[48];
    bn_sub(pm2, p, two, L);
    bn_to_bytes(pm2, pm2b, bytes);
    from_mont(&F, tmp, R.z);
    mod_exp(&F, zi, tmp, pm2b, bytes);                     /* 1/Z */
    to_mont(&F, zi, zi);
    fmul(z2, zi, zi); fmul(z3, z2, zi);
    fmul(x, R.x, z2); fmul(y, R.y, z3);
    from_mont(&F, x, x); from_mont(&F, y, y);
    bn_to_bytes(x, ox, bytes);
    if (oy) bn_to_bytes(y, oy, bytes);
    return 1;
}

/* (4.3) подписать хеш (32 байта) закрытым ключом d на P-256: (r, s) по 32 байта. Для HTTPS-сервера */
int ecdsa_sign_p256(const u8 d[32], const u8 hash[32], u8 rb[32], u8 sb[32])
{
    u32 n[8], k[8], r[8], s[8], e[8], dd[8], kinv[8], t[8], rd[8], sum[8], n2[8], two[8] = { 2 };
    u8 kb[32], x[32], nm2[32];
    for (int tries = 0; tries < 8; tries++) {
        random_bytes(kb, 32);
        if (!ecdh_mul(32, kb, 0, 0, x, 0)) continue;           /* x(k*G); ecdh_mul ставит L = 8 */
        L = 8;
        bn_from_bytes(n, 8, p256_n, 32);
        mod_init(&N, n, 8);
        bn_from_bytes(k, 8, kb, 32);
        bn_from_bytes(r, 8, x, 32);
        if (bn_cmp(r, n, 8) >= 0) bn_sub(r, r, n, 8);
        if (bn_is_zero(r, 8)) continue;
        bn_from_bytes(e, 8, hash, 32);
        if (bn_cmp(e, n, 8) >= 0) bn_sub(e, e, n, 8);
        bn_from_bytes(dd, 8, d, 32);
        bn_sub(n2, n, two, 8);
        bn_to_bytes(n2, nm2, 32);
        mod_exp(&N, kinv, k, nm2, 32);                          /* 1/k */
        to_mont(&N, t, r); mont_mul(&N, rd, t, dd);             /* r*d */
        u32 c = bn_add(sum, e, rd, 8);
        if (c || bn_cmp(sum, n, 8) >= 0) bn_sub(sum, sum, n, 8);
        to_mont(&N, t, sum); mont_mul(&N, s, t, kinv);          /* s = (e + r*d) / k */
        if (bn_is_zero(s, 8)) continue;
        bn_to_bytes(r, rb, 32); bn_to_bytes(s, sb, 32);
        return 1;
    }
    return 0;
}
