/* ============================================================
   ed25519.h — (4.3) проверка подписи Ed25519 (ключи SSH ssh-ed25519).
   По TweetNaCl (Bernstein и др., общественное достояние): SHA-512,
   поле 2^255-19 по 16 «цифр», точки кривой Эдвардса.
   ed_verify(подпись 64, сообщение, длина, открытый ключ 32) -> 1 верно.
   ============================================================ */
#ifndef ED25519_H
#define ED25519_H
typedef long long i64;
typedef unsigned long long u64;
typedef i64 gf[16];

static u64 ed_rd64(const u8 *x) { u64 u = 0; for (int i = 0; i < 8; i++) u = u << 8 | x[i]; return u; }
static void ed_wr64(u8 *x, u64 u) { for (int i = 7; i >= 0; i--) { x[i] = (u8)u; u >>= 8; } }
static u64 ed_R(u64 x, int c) { return x >> c | x << (64 - c); }
static const u64 ed_K[80] = {
 0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
 0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
 0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
 0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
 0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
 0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
 0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
 0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
 0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
 0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL };
static void ed_blocks(u64 z[8], const u8 *m, u64 n)
{
    u64 a[8], b[8], w[16], t;
    for (int i = 0; i < 8; i++) a[i] = z[i];
    while (n >= 128) {
        for (int i = 0; i < 16; i++) w[i] = ed_rd64(m + 8 * i);
        for (int i = 0; i < 80; i++) {
            for (int j = 0; j < 8; j++) b[j] = a[j];
            t = a[7] + (ed_R(a[4],14) ^ ed_R(a[4],18) ^ ed_R(a[4],41)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + ed_K[i] + w[i % 16];
            b[7] = t + (ed_R(a[0],28) ^ ed_R(a[0],34) ^ ed_R(a[0],39)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
            b[3] += t;
            for (int j = 0; j < 8; j++) a[(j + 1) % 8] = b[j];
            if (i % 16 == 15) for (int j = 0; j < 16; j++) {
                u64 s0 = w[(j + 1) % 16], s1 = w[(j + 14) % 16];
                w[j] += w[(j + 9) % 16] + (ed_R(s0,1) ^ ed_R(s0,8) ^ (s0 >> 7)) + (ed_R(s1,19) ^ ed_R(s1,61) ^ (s1 >> 6));
            }
        }
        for (int i = 0; i < 8; i++) { a[i] += z[i]; z[i] = a[i]; }
        m += 128; n -= 128;
    }
}
static void ed_sha512(u8 *out, const u8 *m, u64 n)
{
    u64 z[8] = { 0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL };
    u8 x[256]; u64 b = n;
    ed_blocks(z, m, n);
    m += n - n % 128; n %= 128;
    for (u64 i = 0; i < 256; i++) x[i] = 0;
    for (u64 i = 0; i < n; i++) x[i] = m[i];
    x[n] = 128;
    n = 256 - 128 * (n < 112);
    x[n - 9] = b >> 61;
    ed_wr64(x + n - 8, b << 3);
    ed_blocks(z, x, n);
    for (int i = 0; i < 8; i++) ed_wr64(out + 8 * i, z[i]);
}
static const gf ed_gf0 = {0}, ed_gf1 = {1},
    ed_D = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203},
    ed_D2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406},
    ed_X = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169},
    ed_Y = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666},
    ed_I = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};
static void set25519(gf r, const gf a) { for (int i = 0; i < 16; i++) r[i] = a[i]; }
static void car25519(gf o) { for (int i = 0; i < 16; i++) { o[i] += (1LL << 16); i64 c = o[i] >> 16; o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15); o[i] -= c << 16; } }
static void sel25519(gf p, gf q, int b) { i64 c = ~(b - 1); for (int i = 0; i < 16; i++) { i64 t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; } }
static void pack25519(u8 *o, const gf n)
{
    gf m, t; int b;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    car25519(t); car25519(t); car25519(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        b = (m[15] >> 16) & 1; m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = t[i] & 0xff; o[2 * i + 1] = t[i] >> 8; }
}
static int ed_vn32(const u8 *x, const u8 *y) { u32 d = 0; for (int i = 0; i < 32; i++) d |= x[i] ^ y[i]; return (1 & ((d - 1) >> 8)) - 1; }
static int neq25519(const gf a, const gf b) { u8 c[32], d[32]; pack25519(c, a); pack25519(d, b); return ed_vn32(c, d); }
static u8 par25519(const gf a) { u8 d[32]; pack25519(d, a); return d[0] & 1; }
static void unpack25519(gf o, const u8 *n) { for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8); o[15] &= 0x7fff; }
static void A(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void Z(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void M(gf o, const gf a, const gf b)
{
    i64 t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    car25519(o); car25519(o);
}
static void S(gf o, const gf a) { M(o, a, a); }
static void inv25519(gf o, const gf i) { gf c; set25519(c, i); for (int a = 253; a >= 0; a--) { S(c, c); if (a != 2 && a != 4) M(c, c, i); } set25519(o, c); }
static void pow2523(gf o, const gf i) { gf c; set25519(c, i); for (int a = 250; a >= 0; a--) { S(c, c); if (a != 1) M(c, c, i); } set25519(o, c); }
static void ed_add(gf p[4], gf q[4])
{
    gf a, b, c, d, t, e, f, g, h;
    Z(a, p[1], p[0]); Z(t, q[1], q[0]); M(a, a, t);
    A(b, p[0], p[1]); A(t, q[0], q[1]); M(b, b, t);
    M(c, p[3], q[3]); M(c, c, ed_D2);
    M(d, p[2], q[2]); A(d, d, d);
    Z(e, b, a); Z(f, d, c); A(g, d, c); A(h, b, a);
    M(p[0], e, f); M(p[1], h, g); M(p[2], g, f); M(p[3], e, h);
}
static void ed_cswap(gf p[4], gf q[4], u8 b) { for (int i = 0; i < 4; i++) sel25519(p[i], q[i], b); }
static void ed_pack(u8 *r, gf p[4]) { gf tx, ty, zi; inv25519(zi, p[2]); M(tx, p[0], zi); M(ty, p[1], zi); pack25519(r, ty); r[31] ^= par25519(tx) << 7; }
static void ed_scalarmult(gf p[4], gf q[4], const u8 *s)
{
    set25519(p[0], ed_gf0); set25519(p[1], ed_gf1); set25519(p[2], ed_gf1); set25519(p[3], ed_gf0);
    for (int i = 255; i >= 0; --i) { u8 b = (s[i / 8] >> (i & 7)) & 1; ed_cswap(p, q, b); ed_add(q, p); ed_add(p, p); ed_cswap(p, q, b); }
}
static void ed_scalarbase(gf p[4], const u8 *s) { gf q[4]; set25519(q[0], ed_X); set25519(q[1], ed_Y); set25519(q[2], ed_gf1); M(q[3], ed_X, ed_Y); ed_scalarmult(p, q, s); }
static const u64 ed_L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10};
static void ed_modL(u8 *r, i64 x[64])
{
    i64 carry; int i, j;
    for (i = 63; i >= 32; --i) {
        carry = 0;
        for (j = i - 32; j < i - 12; ++j) { x[j] += carry - 16 * x[i] * (i64)ed_L[j - (i - 32)]; carry = (x[j] + 128) >> 8; x[j] -= carry << 8; }
        x[j] += carry; x[i] = 0;
    }
    carry = 0;
    for (j = 0; j < 32; ++j) { x[j] += carry - (x[31] >> 4) * (i64)ed_L[j]; carry = x[j] >> 8; x[j] &= 255; }
    for (j = 0; j < 32; ++j) x[j] -= carry * (i64)ed_L[j];
    for (i = 0; i < 32; ++i) { x[i + 1] += x[i] >> 8; r[i] = x[i] & 255; }
}
static void ed_reduce(u8 *r) { i64 x[64]; for (int i = 0; i < 64; i++) x[i] = (u64)r[i]; for (int i = 0; i < 64; i++) r[i] = 0; ed_modL(r, x); }
static int ed_unpackneg(gf r[4], const u8 p[32])
{
    gf t, chk, num, den, den2, den4, den6;
    set25519(r[2], ed_gf1); unpack25519(r[1], p);
    S(num, r[1]); M(den, num, ed_D); Z(num, num, r[2]); A(den, r[2], den);
    S(den2, den); S(den4, den2); M(den6, den4, den2); M(t, den6, num); M(t, t, den);
    pow2523(t, t); M(t, t, num); M(t, t, den); M(t, t, den); M(r[0], t, den);
    S(chk, r[0]); M(chk, chk, den);
    if (neq25519(chk, num)) M(r[0], r[0], ed_I);
    S(chk, r[0]); M(chk, chk, den);
    if (neq25519(chk, num)) return -1;
    if (par25519(r[0]) == (p[31] >> 7)) Z(r[0], ed_gf0, r[0]);
    M(r[3], r[0], r[1]);
    return 0;
}
/* 1 — подпись верна. Сообщение — до 4 КБ */
static int ed_verify(const u8 sig[64], const u8 *msg, int n, const u8 pk[32])
{
    static u8 buf[64 + 4096];
    u8 h[64], t[32]; gf p[4], q[4];
    if (n > 4096 || (sig[63] & 224)) return 0;
    if (ed_unpackneg(q, pk)) return 0;
    for (int i = 0; i < 32; i++) { buf[i] = sig[i]; buf[32 + i] = pk[i]; }
    for (int i = 0; i < n; i++) buf[64 + i] = msg[i];
    ed_sha512(h, buf, 64 + n);
    ed_reduce(h);
    ed_scalarmult(p, q, h);
    ed_scalarbase(q, sig + 32);
    ed_add(p, q);
    ed_pack(t, p);
    return ed_vn32(sig, t) == 0;
}
#endif
