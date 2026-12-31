/* ============================================================
   pwhash.c — защита паролей.

   (4.6) PBKDF2-HMAC-SHA256: соль 16 случайных байт и много повторов,
   чтобы каждая попытка подбора стоила дорого. Сколько повторов —
   меряем на этом компьютере (около 0,3 секунды, но не меньше 20 000)
   и пишем рядом:  $r2$СОЛЬ$ПОВТОРЫ$ХЕШ  в /etc/shadow ("номер:строка").
   Строки 3.0–4.5 ($r1$, SHA-256 4096 раз) понимаем; при верном пароле
   users.c сразу заменяет их на новые.
   Читать /etc/shadow может только администратор (fs.c).
   SHA-256 здесь свой, маленький: модуль с crypto.c грузится
   позже, а пароль нужен уже при входе.
   ============================================================ */
#include "runix.h"

struct sha { u32 h[8]; u32 len; u8 buf[64]; int n; };
static const u32 K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))
static void block(struct sha *c)
{
    u32 w[64];
    for (int i = 0; i < 16; i++) w[i] = (u32)c->buf[i * 4] << 24 | c->buf[i * 4 + 1] << 16 | c->buf[i * 4 + 2] << 8 | c->buf[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 A = c->h[0], B = c->h[1], C = c->h[2], D = c->h[3], E = c->h[4], F = c->h[5], G = c->h[6], H = c->h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = H + (ROR(E, 6) ^ ROR(E, 11) ^ ROR(E, 25)) + ((E & F) ^ (~E & G)) + K[i] + w[i];
        u32 t2 = (ROR(A, 2) ^ ROR(A, 13) ^ ROR(A, 22)) + ((A & B) ^ (A & C) ^ (B & C));
        H = G; G = F; F = E; E = D + t1; D = C; C = B; B = A; A = t1 + t2;
    }
    c->h[0] += A; c->h[1] += B; c->h[2] += C; c->h[3] += D; c->h[4] += E; c->h[5] += F; c->h[6] += G; c->h[7] += H;
}
static void s_init(struct sha *c)
{
    static const u32 iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(c->h, iv, 32); c->len = 0; c->n = 0;
}
static void s_add(struct sha *c, const void *d, int n)
{
    const u8 *p = d;
    while (n--) { c->buf[c->n++] = *p++; c->len++; if (c->n == 64) { block(c); c->n = 0; } }
}
static void s_end(struct sha *c, u8 out[32])
{
    u32 bits = c->len * 8;
    u8 one = 0x80, z = 0;
    s_add(c, &one, 1);
    while (c->n != 56) s_add(c, &z, 1);
    u8 l[8] = { 0, 0, 0, 0, bits >> 24, bits >> 16, bits >> 8, bits };
    s_add(c, l, 8);
    for (int i = 0; i < 32; i++) out[i] = c->h[i / 4] >> (24 - i % 4 * 8);
}

/* (4.5) буквы со значками в пароле — их UTF-8: код такой буквы меняется с раскладками (kbdlay.c), а Юникод — нет.
   Латиница и кириллица остаются байтами, как раньше: старые пароли подходят */
const char *pw_bytes(const char *pass)
{
    static char b[200];
    int n = 0;
    for (const u8 *p = (const u8 *)pass; *p && n < (int)sizeof(b) - 4; p++) {
        if (!letter_key(*p) || cyr_index(*p) >= 0) { b[n++] = *p; continue; }
        unsigned c = code_to_cp(*p);
        if (c >= 0x800) { b[n++] = 0xE0 | c >> 12; b[n++] = 0x80 | (c >> 6 & 63); } else b[n++] = 0xC0 | c >> 6;
        b[n++] = 0x80 | (c & 63);
    }
    b[n] = 0;
    return b;
}
/* (4.6) стереть секрет из памяти. volatile — чтобы компилятор не выбросил запись, которую "никто не прочтёт" */
__attribute__((noinline)) void wipe(void *p, unsigned long n) { volatile u8 *b = p; while (n--) *b++ = 0; __asm__ volatile("" : : "r"(p) : "memory"); }

/* (4.6) PBKDF2-HMAC-SHA256 (RFC 8018). Начала обоих хешей HMAC считаем один раз: повтор — два блока SHA-256 */
static void raw32(struct sha *c, const u32 h[8], const u32 in[8], u32 out[8])
{
    memcpy(c->h, h, 32);
    for (int i = 0; i < 8; i++) { c->buf[i * 4] = in[i] >> 24; c->buf[i * 4 + 1] = in[i] >> 16; c->buf[i * 4 + 2] = in[i] >> 8; c->buf[i * 4 + 3] = in[i]; }
    memset(c->buf + 32, 0, 32); c->buf[32] = 0x80; c->buf[62] = 3;          /* длина: 64 + 32 байта = 768 бит */
    block(c); memcpy(out, c->h, 32);
}
void kdf(const char *pass, int pl, const u8 *salt, int sl, u32 iter, u8 *out, int olen)
{
    struct sha c, in, ou; u8 k[64], x[64], d[32]; u32 u[8], t[8];
    memset(k, 0, 64);
    if (pl > 64) { s_init(&c); s_add(&c, pass, pl); s_end(&c, k); } else memcpy(k, pass, pl);
    for (int i = 0; i < 64; i++) x[i] = k[i] ^ 0x36;
    s_init(&in); s_add(&in, x, 64);
    for (int i = 0; i < 64; i++) x[i] = k[i] ^ 0x5C;
    s_init(&ou); s_add(&ou, x, 64);
    for (u32 b = 1; olen > 0; b++) {
        u8 n[4] = { b >> 24, b >> 16, b >> 8, b };
        c = in; s_add(&c, salt, sl); s_add(&c, n, 4); s_end(&c, d);
        c = ou; s_add(&c, d, 32); s_end(&c, d);
        for (int i = 0; i < 8; i++) t[i] = u[i] = (u32)d[i * 4] << 24 | d[i * 4 + 1] << 16 | d[i * 4 + 2] << 8 | d[i * 4 + 3];
        for (u32 r = 1; r < iter; r++) { raw32(&c, in.h, u, u); raw32(&c, ou.h, u, u); for (int i = 0; i < 8; i++) t[i] ^= u[i]; }
        for (int i = 0; i < 32 && olen > 0; i++, olen--) *out++ = t[i / 4] >> (24 - i % 4 * 8);
    }
    wipe(&c, sizeof c); wipe(&in, sizeof in); wipe(&ou, sizeof ou); wipe(k, 64); wipe(x, 64); wipe(d, 32); wipe(u, 32); wipe(t, 32);
}
#define KDF_MIN 20000u
#define KDF_MAX 600000u
/* сколько повторов этот компьютер делает за 0,3 секунды (меряем один раз) */
u32 kdf_iter(void)
{
    static u32 it;
    if (it) return it;
    struct sha c; u32 u[8] = { 1 }, h[8] = { 2 }, n = 0, t0 = timer_ticks();
    while (timer_ticks() == t0) { raw32(&c, h, u, u); if (++n > KDF_MIN * 2) return KDF_MIN; }     /* таймер стоит — не ждать вечно */
    t0 = timer_ticks(); n = 0;
    while (timer_ticks() - t0 < TIMER_HZ / 20) { for (int i = 0; i < 64; i++) raw32(&c, h, u, u); n += 32; }
    n = n * 6 / 1000 * 1000;
    return it = n < KDF_MIN ? KDF_MIN : n > KDF_MAX ? KDF_MAX : n;
}
static void derive(const u8 salt[8], const char *pass, u8 out[32])             /* как в 3.0–4.5 */
{
    int pl = strlen(pass);
    struct sha c;
    s_init(&c); s_add(&c, salt, 8); s_add(&c, pass, pl); s_end(&c, out);
    for (int i = 0; i < 4096; i++) { s_init(&c); s_add(&c, salt, 8); s_add(&c, out, 32); s_add(&c, pass, pl); s_end(&c, out); }
    wipe(&c, sizeof c);
}
static void hex(char *o, const u8 *b, int n) { static const char h[] = "0123456789abcdef"; for (int i = 0; i < n; i++) { o[i * 2] = h[b[i] >> 4]; o[i * 2 + 1] = h[b[i] & 15]; } o[n * 2] = 0; }
static int unhex(const char *s, u8 *b, int n)
{
    for (int i = 0; i < n * 2; i++) {
        int c = s[i], v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (v < 0) return 0;
        if (i & 1) b[i / 2] |= v; else b[i / 2] = v << 4;
    }
    return 1;
}

/* соль: дрожание счётчика тактов, пока спрашиваем медленный порт (генератор модуля ext ещё может быть не загружен) */
static void salt_make(u8 out[32])
{
    static u8 pool[32]; struct sha c;
    s_init(&c); s_add(&c, pool, 32);
    for (int i = 0; i < 64; i++) {
        u32 m[3];
        __asm__ volatile("rdtsc" : "=a"(m[0]), "=d"(m[1]));
        m[2] = timer_ticks() ^ (u32)inb(0x61) << 24 ^ (u32)BOOT_MEM_KB; s_add(&c, m, 12);
    }
    s_end(&c, pool); s_init(&c); s_add(&c, pool, 32); s_add(&c, "salt", 4); s_end(&c, out);
}
/* новая строка для пароля: "$r2$" + 32 + "$" + 8 + "$" + 64 (+0) — 111 байт */
void pw_make(const char *pass, char out[PW_LEN])
{
    u8 salt[32], h[32]; u32 it = kdf_iter();
    salt_make(salt); pass = pw_bytes(pass);
    kdf(pass, strlen(pass), salt, 16, it, h, 32);
    u8 n[4] = { it >> 24, it >> 16, it >> 8, it };
    memcpy(out, "$r2$", 4); hex(out + 4, salt, 16); out[36] = '$'; hex(out + 37, n, 4); out[45] = '$'; hex(out + 46, h, 32);
    wipe(h, 32); wipe((void *)pass, 200);
}
int pw_old(const char *stored) { return !memcmp(stored, "$r1$", 4); }          /* пора заменить на новую */
/* подходит ли пароль к строке. 1 — да */
int pw_net;                                        /* пароль пришёл по сети (users.c) */
int pw_verify(const char *pass, const char *stored)
{
    u8 salt[16], n[4], want[32], h[32]; int r2 = !memcmp(stored, "$r2$", 4);
    if (r2) { if (stored[36] != '$' || stored[45] != '$' || !unhex(stored + 4, salt, 16) || !unhex(stored + 37, n, 4) || !unhex(stored + 46, want, 32)) return 0; }
    else if (!pw_old(stored) || stored[20] != '$' || !unhex(stored + 4, salt, 8) || !unhex(stored + 21, want, 32)) return 0;
    /* браузер шлёт пароль с каждой страницей: верный помним (хеш со случайной солью), чтобы не считать заново */
    static u8 nsalt[32], seen[4][32]; static int nn; u8 tag[32]; struct sha c;
    int net = pw_net, pl;
    pass = pw_bytes(pass); pl = strlen(pass);
    if (net) {
        if (!nn) { salt_make(nsalt); nn = 1; }
        s_init(&c); s_add(&c, nsalt, 32); s_add(&c, stored, strlen(stored)); s_add(&c, pass, pl); s_end(&c, tag); wipe(&c, sizeof c);
        for (int i = 0; i < 4; i++) { int d = 0; for (int k = 0; k < 32; k++) d |= seen[i][k] ^ tag[k]; if (!d) { wipe((void *)pass, 200); return 1; } }
    }
    if (r2) {
        u32 it = (u32)n[0] << 24 | n[1] << 16 | n[2] << 8 | n[3];
        if (!it || it > KDF_MAX) { wipe((void *)pass, 200); return 0; }
        kdf(pass, pl, salt, 16, it, h, 32);
    } else derive(salt, pass, h);
    wipe((void *)pass, 200);
    int d = 0;
    for (int i = 0; i < 32; i++) d |= h[i] ^ want[i];  /* без раннего выхода */
    wipe(h, 32);
    if (!d && net) memcpy(seen[nn++ % 4], tag, 32);
    return d == 0;
}

/* (3.1) насколько пароль надёжный: 0 — слабый (красный), 1 — средний (жёлтый), 2 — надёжный (зелёный).
   Считаем длину и сколько разных видов знаков: маленькие буквы, большие, цифры, прочие (и русские). */
int pw_strength(const char *p)
{
    int len = strlen(p), lo = 0, up = 0, dg = 0, ot = 0, same = 1, seq = 1;
    for (int i = 0; i < len; i++) {
        unsigned char c = p[i];
        if (c >= 'a' && c <= 'z') lo = 1;
        else if (c >= 'A' && c <= 'Z') up = 1;
        else if (c >= '0' && c <= '9') dg = 1;
        else ot = 1;
        if (i && c != (unsigned char)p[0]) same = 0;           /* "2222", "aaaa" */
        if (i && c != (unsigned char)p[i - 1] + 1) seq = 0;    /* "1234", "abcd" */
    }
    static const char *bad[] = { "password", "qwerty", "qwertyui", "123456", "12345678", "123456789", "111111", "iloveyou", "admin", "runix", "letmein", "000000", 0 };
    for (int i = 0; bad[i]; i++) if (!strcmp(p, bad[i])) return 0;
    int kinds = lo + up + dg + ot;
    if (len < 8 || kinds < 2 || same || seq) return 0;
    if (len >= 12 && kinds >= 3) return 2;
    return 1;
}
