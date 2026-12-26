/* ============================================================
   sshx.h — (4.5) сильные шифры для SSH (rterm). Всё внутри пакета:
   работает и на старых ядрах Runix, где этого нет.
     gcm256_key / gcm256     — AES-256-GCM
     ed_pub / ed_sign        — подпись Ed25519 (ключ сервера)
     mlkem_encaps            — ML-KEM-768 (FIPS 203): обмен ключами,
                               который не вскроет и квантовый компьютер
   Проверка: сверено с hashlib, образцом NIST и настоящим OpenSSH 10.6.
   ============================================================ */
#ifndef SSHX_H
#define SSHX_H
#include "ed25519.h"
typedef unsigned short u16;
typedef short i16;

/* ---------- AES-256 ---------- */
static u8 x_sbox[256];
struct gcm256 { u32 rk[60]; u32 m[16][4]; };
static u32 x_rol(u32 v, int n) { return v << n | v >> (32 - n); }
static void x_sbox_init(void)                       /* таблицу замен строим сами: обратный элемент поля + поворот */
{
    u8 p = 1, q = 1;
    do {
        p = p ^ (u8)(p << 1) ^ (p & 0x80 ? 0x1B : 0);
        q ^= q << 1; q ^= q << 2; q ^= q << 4; if (q & 0x80) q ^= 0x09;
        u8 r1 = q << 1 | q >> 7, r2 = q << 2 | q >> 6, r3 = q << 3 | q >> 5, r4 = q << 4 | q >> 4;
        x_sbox[p] = q ^ r1 ^ r2 ^ r3 ^ r4 ^ 0x63;
    } while (p != 1);
    x_sbox[0] = 0x63;
}
static u32 x_sub(u32 w) { return x_sbox[w & 255] | (u32)x_sbox[w >> 8 & 255] << 8 | (u32)x_sbox[w >> 16 & 255] << 16 | (u32)x_sbox[w >> 24] << 24; }
static void aes256_enc(const struct gcm256 *g, const u8 *in, u8 *out)
{
    u32 s[4], t[4];
    memcpy(s, in, 16);
    for (int i = 0; i < 4; i++) s[i] ^= g->rk[i];
    for (int r = 1; r <= 14; r++) {
        for (int c = 0; c < 4; c++) {
            u32 w = x_sbox[s[c] & 255] | (u32)x_sbox[s[(c + 1) & 3] >> 8 & 255] << 8 | (u32)x_sbox[s[(c + 2) & 3] >> 16 & 255] << 16 | (u32)x_sbox[s[(c + 3) & 3] >> 24] << 24;
            if (r != 14) {
                u32 x2 = ((w & 0x7f7f7f7f) << 1) ^ ((w >> 7 & 0x01010101) * 0x1b), x3 = x2 ^ w;
                w = x2 ^ x_rol(x3, 24) ^ x_rol(w, 16) ^ x_rol(w, 8);
            }
            t[c] = w ^ g->rk[r * 4 + c];
        }
        memcpy(s, t, 16);
    }
    memcpy(out, s, 16);
}
static void gcm256_key(struct gcm256 *g, const u8 key[32])
{
    if (!x_sbox[0]) x_sbox_init();
    memcpy(g->rk, key, 32);
    u8 rc = 1;
    for (int i = 8; i < 60; i++) {
        u32 t = g->rk[i - 1];
        if (i % 8 == 0) { t = x_sub(x_rol(t, 24)) ^ rc; rc <<= 1; }
        else if (i % 8 == 4) t = x_sub(t);
        g->rk[i] = g->rk[i - 8] ^ t;
    }
    u8 h[16]; memset(h, 0, 16); aes256_enc(g, h, h);   /* таблица для «печати» GHASH: по 4 бита (способ Шоупа) */
    memset(g->m, 0, sizeof g->m);
    for (int i = 0; i < 4; i++) g->m[8][i] = (u32)h[i * 4] << 24 | h[i * 4 + 1] << 16 | h[i * 4 + 2] << 8 | h[i * 4 + 3];
    for (int n = 4; n; n >>= 1) {
        u32 *v = g->m[n * 2], *o = g->m[n];
        o[3] = v[3] >> 1 | v[2] << 31; o[2] = v[2] >> 1 | v[1] << 31; o[1] = v[1] >> 1 | v[0] << 31;
        o[0] = v[0] >> 1 ^ (v[3] & 1 ? 0xe1000000 : 0);
    }
    for (int n = 2; n < 16; n <<= 1) for (int i = 1; i < n; i++) for (int k = 0; k < 4; k++) g->m[n + i][k] = g->m[n][k] ^ g->m[i][k];
}
static void x_mul(u8 x[16], const u32 m[16][4])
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
static void x_ghash(u8 y[16], const struct gcm256 *g, const u8 *d, int n)
{
    for (int i = 0; i < n; i += 16) { for (int k = 0; k < 16 && i + k < n; k++) y[k] ^= d[i + k]; x_mul(y, g->m); }
}
/* как aes_gcm ядра: enc 1 — зашифровать, 0 — проверить печать и расшифровать (на месте). 1 — хорошо, 0 — подделка */
static int gcm256(const struct gcm256 *g, const u8 iv[12], const u8 *aad, int al, u8 *d, int n, u8 tag[16], int enc)
{
    u8 y[16], ctr[16], ek[16], t[16], len[16];
    memset(y, 0, 16); memset(len, 0, 16);
    x_ghash(y, g, aad, al);
    for (int i = 0; i < 4; i++) { len[4 + i] = (u32)al * 8 >> (24 - i * 8); len[12 + i] = (u32)n * 8 >> (24 - i * 8); }
    memcpy(ctr, iv, 12); ctr[12] = ctr[13] = ctr[14] = 0; ctr[15] = 1;
    aes256_enc(g, ctr, t);
    if (!enc) {                                      /* сначала печать, потом расшифровка: подделку не трогаем */
        x_ghash(y, g, d, n); x_ghash(y, g, len, 16);
        u8 bad = 0; for (int i = 0; i < 16; i++) bad |= y[i] ^ t[i] ^ tag[i];
        if (bad) return 0;
    }
    for (int i = 0; i < n; i += 16) {
        for (int k = 15; k >= 12; k--) if (++ctr[k]) break;
        aes256_enc(g, ctr, ek);
        for (int k = 0; k < 16 && i + k < n; k++) d[i + k] ^= ek[k];
    }
    if (enc) { x_ghash(y, g, d, n); x_ghash(y, g, len, 16); for (int i = 0; i < 16; i++) tag[i] = y[i] ^ t[i]; }
    return 1;
}

/* ---------- подпись Ed25519 (по TweetNaCl) ---------- */
static void ed_expand(const u8 seed[32], u8 d[64]) { ed_sha512(d, seed, 32); d[0] &= 248; d[31] &= 127; d[31] |= 64; }
static void ed_pub(const u8 seed[32], u8 pk[32]) { u8 d[64]; gf p[4]; ed_expand(seed, d); ed_scalarbase(p, d); ed_pack(pk, p); memset(d, 0, 64); }
static void ed_sign(const u8 seed[32], const u8 pk[32], const u8 *msg, int n, u8 sig[64])   /* сообщение — до 200 байт */
{
    u8 d[64], b[64 + 200], r[64], h[64]; gf p[4]; i64 x[64];
    ed_expand(seed, d);
    memcpy(b, d + 32, 32); memcpy(b + 32, msg, n); ed_sha512(r, b, 32 + n); ed_reduce(r);
    ed_scalarbase(p, r); ed_pack(sig, p);
    memcpy(b, sig, 32); memcpy(b + 32, pk, 32); memcpy(b + 64, msg, n); ed_sha512(h, b, 64 + n); ed_reduce(h);
    for (int i = 0; i < 64; i++) x[i] = i < 32 ? r[i] : 0;
    for (int i = 0; i < 32; i++) for (int j = 0; j < 32; j++) x[i + j] += (i64)h[i] * d[j];
    ed_modL(sig + 32, x);
    for (volatile u8 *w = d; w < d + 64; w++) *w = 0;
    for (volatile u8 *w = r; w < r + 64; w++) *w = 0;
}

/* ---------- SHA-3 / SHAKE (FIPS 202) ---------- */
struct keccak { u64 s[25]; int rate, pos; };
static void keccak_f(u64 *s)
{
    static const u8 rot[24] = { 1, 3, 6, 10, 15, 21, 28, 36, 45, 55, 2, 14, 27, 41, 56, 8, 25, 43, 62, 18, 39, 61, 20, 44 };
    static const u8 pil[24] = { 10, 7, 11, 17, 18, 3, 5, 16, 8, 21, 24, 4, 15, 23, 19, 13, 12, 2, 20, 14, 22, 9, 6, 1 };
    u8 lf = 1;
    for (int r = 0; r < 24; r++) {
        u64 c[5], t;
        for (int i = 0; i < 5; i++) c[i] = s[i] ^ s[i + 5] ^ s[i + 10] ^ s[i + 15] ^ s[i + 20];
        for (int i = 0; i < 5; i++) { t = c[(i + 4) % 5] ^ (c[(i + 1) % 5] << 1 | c[(i + 1) % 5] >> 63); for (int j = 0; j < 25; j += 5) s[j + i] ^= t; }
        t = s[1];
        for (int i = 0; i < 24; i++) { u64 b = s[pil[i]]; s[pil[i]] = t << rot[i] | t >> (64 - rot[i]); t = b; }
        for (int j = 0; j < 25; j += 5) { for (int i = 0; i < 5; i++) c[i] = s[j + i]; for (int i = 0; i < 5; i++) s[j + i] = c[i] ^ (~c[(i + 1) % 5] & c[(i + 2) % 5]); }
        for (int j = 0; j < 7; j++) {                /* число раунда — из регистра сдвига */
            if (lf & 1) s[0] ^= (u64)1 << ((1 << j) - 1);
            lf = lf & 0x80 ? (u8)(lf << 1) ^ 0x71 : lf << 1;
        }
    }
}
static void k_init(struct keccak *k, int rate, const u8 *d, int n, u8 pad)   /* принять всё сообщение сразу */
{
    memset(k, 0, sizeof *k); k->rate = rate;
    u8 *s = (u8 *)k->s; int p = 0;
    for (int i = 0; i < n; i++) { s[p++] ^= d[i]; if (p == rate) { keccak_f(k->s); p = 0; } }
    s[p] ^= pad; s[rate - 1] ^= 0x80;
    keccak_f(k->s);
}
static void k_out(struct keccak *k, u8 *o, int n) { for (int i = 0; i < n; i++) { if (k->pos == k->rate) { keccak_f(k->s); k->pos = 0; } o[i] = ((u8 *)k->s)[k->pos++]; } }
static void sha3_256(const u8 *d, int n, u8 *o) { struct keccak k; k_init(&k, 136, d, n, 6); k_out(&k, o, 32); }
static void sha3_512(const u8 *d, int n, u8 *o) { struct keccak k; k_init(&k, 72, d, n, 6); k_out(&k, o, 64); }

/* ---------- ML-KEM-768 ---------- */
#define KQ 3329
#define KEM_EK 1184
#define KEM_CT 1088
static i16 kz[128];                                  /* 17 в степени (номер задом наперёд) */
static void kem_init(void) { for (int i = 0; i < 128; i++) { int e = 0; for (int b = 0; b < 7; b++) e |= (i >> b & 1) << (6 - b); int v = 1; while (e--) v = v * 17 % KQ; kz[i] = v; } }
static int kq(int v) { v %= KQ; return v + (v >> 31 & KQ); }
static void ntt(i16 *f)
{
    int i = 1;
    for (int l = 128; l >= 2; l >>= 1) for (int s = 0; s < 256; s += 2 * l) {
        int z = kz[i++];
        for (int j = s; j < s + l; j++) { int t = z * f[j + l] % KQ; f[j + l] = kq(f[j] - t); f[j] = kq(f[j] + t); }
    }
}
static void ntt_inv(i16 *f)
{
    int i = 127;
    for (int l = 2; l <= 128; l <<= 1) for (int s = 0; s < 256; s += 2 * l) {
        int z = kz[i--];
        for (int j = s; j < s + l; j++) { int t = f[j]; f[j] = kq(t + f[j + l]); f[j + l] = z * kq(f[j + l] - t) % KQ; }
    }
    for (int j = 0; j < 256; j++) f[j] = f[j] * 3303 % KQ;
}
static void mul_add(i16 *r, const i16 *a, const i16 *b)   /* r += a * b (в виде NTT) */
{
    for (int i = 0; i < 128; i++) {
        int g = kz[i] * kz[i] % KQ * 17 % KQ;             /* 17^(2*номер + 1) */
        int a0 = a[2 * i], a1 = a[2 * i + 1], b0 = b[2 * i], b1 = b[2 * i + 1];
        r[2 * i] = (r[2 * i] + a0 * b0 + a1 * b1 % KQ * g) % KQ;
        r[2 * i + 1] = (r[2 * i + 1] + a0 * b1 + a1 * b0) % KQ;
    }
}
static void kem_uniform(i16 *f, const u8 rho[32], int a, int b)
{
    u8 s[34]; memcpy(s, rho, 32); s[32] = a; s[33] = b;
    struct keccak k; k_init(&k, 168, s, 34, 0x1F);
    for (int n = 0; n < 256; ) {
        u8 c[3]; k_out(&k, c, 3);
        int x = c[0] | (c[1] & 15) << 8, y = c[1] >> 4 | c[2] << 4;
        if (x < KQ) f[n++] = x;
        if (y < KQ && n < 256) f[n++] = y;
    }
}
static void kem_noise(i16 *f, const u8 r[32], int nonce)   /* маленькие случайные числа -2..2 */
{
    u8 s[33], b[128]; memcpy(s, r, 32); s[32] = nonce;
    struct keccak k; k_init(&k, 136, s, 33, 0x1F); k_out(&k, b, 128);
    for (int i = 0; i < 256; i++) { int v = b[i / 2] >> (i % 2 * 4); f[i] = kq((v & 1) + (v >> 1 & 1) - (v >> 2 & 1) - (v >> 3 & 1)); }
}
static void kem_pack(u8 *o, const i16 *f, int d)           /* сжать до d бит и сложить подряд */
{
    memset(o, 0, 32 * d);
    for (int i = 0, p = 0; i < 256; i++) {
        u32 v = ((((u32)f[i] << d) + KQ / 2) / KQ) & ((1u << d) - 1);
        for (int b = 0; b < d; b++, p++) o[p >> 3] |= (v >> b & 1) << (p & 7);
    }
}
/* ek — открытый ключ клиента (1184), m — 32 случайных байта -> ct (1088) и общий секрет ss (32). 0 — ключ негодный */
static int mlkem_encaps(const u8 *ek, const u8 m[32], u8 *ct, u8 ss[32])
{
    static i16 t[3][256], y[3][256], a[256], u[256], v[256], e[256];
    u8 g[64], kr[64];
    if (!kz[0]) kem_init();
    for (int i = 0; i < 3; i++) for (int j = 0; j < 128; j++) {
        const u8 *c = ek + i * 384 + j * 3;
        t[i][2 * j] = c[0] | (c[1] & 15) << 8; t[i][2 * j + 1] = c[1] >> 4 | c[2] << 4;
        if (t[i][2 * j] >= KQ || t[i][2 * j + 1] >= KQ) return 0;
    }
    memcpy(g, m, 32); sha3_256(ek, KEM_EK, g + 32); sha3_512(g, 64, kr);
    for (int i = 0; i < 3; i++) { kem_noise(y[i], kr + 32, i); ntt(y[i]); }
    for (int i = 0; i < 3; i++) {
        memset(u, 0, sizeof u);
        for (int j = 0; j < 3; j++) { kem_uniform(a, ek + 1152, i, j); mul_add(u, a, y[j]); }
        ntt_inv(u); kem_noise(e, kr + 32, 3 + i);
        for (int j = 0; j < 256; j++) u[j] = (u[j] + e[j]) % KQ;
        kem_pack(ct + i * 320, u, 10);
    }
    memset(v, 0, sizeof v);
    for (int j = 0; j < 3; j++) mul_add(v, t[j], y[j]);
    ntt_inv(v); kem_noise(e, kr + 32, 6);
    for (int j = 0; j < 256; j++) v[j] = (v[j] + e[j] + (-(m[j >> 3] >> (j & 7) & 1) & 1665)) % KQ;
    kem_pack(ct + 960, v, 4);
    memcpy(ss, kr, 32);
    for (int i = 0; i < 64; i++) ((volatile u8 *)kr)[i] = ((volatile u8 *)g)[i] = 0;
    memset(y, 0, sizeof y); memset(e, 0, sizeof e);
    return 1;
}
#endif
