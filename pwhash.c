/* ============================================================
   pwhash.c — настоящая защита паролей (с 3.0).

   Раньше пароль хранился 16-битным отпечатком: его подбирали за
   доли секунды. Теперь:
     соль  — 8 случайных байт (у каждого пароля своя);
     хеш   — SHA-256, повторённый 4096 раз над солью, прошлым
             хешем и паролем (подбирать медленно);
   строка вида  $r1$СОЛЬ$ХЕШ  лежит в /etc/shadow ("номер:строка"),
   читать этот файл может только администратор (fs.c).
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
    u32 w[64], a[8];
    for (int i = 0; i < 16; i++) w[i] = (u32)c->buf[i * 4] << 24 | c->buf[i * 4 + 1] << 16 | c->buf[i * 4 + 2] << 8 | c->buf[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 8; i++) a[i] = c->h[i];
    for (int i = 0; i < 64; i++) {
        u32 t1 = a[7] + (ROR(a[4], 6) ^ ROR(a[4], 11) ^ ROR(a[4], 25)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
        u32 t2 = (ROR(a[0], 2) ^ ROR(a[0], 13) ^ ROR(a[0], 22)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
        for (int j = 7; j > 0; j--) a[j] = a[j - 1];
        a[4] += t1; a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) c->h[i] += a[i];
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
static void derive(const u8 salt[8], const char *pass, u8 out[32])
{
    pass = pw_bytes(pass);
    int pl = strlen(pass);
    struct sha c;
    s_init(&c); s_add(&c, salt, 8); s_add(&c, pass, pl); s_end(&c, out);
    for (int i = 0; i < 4096; i++) { s_init(&c); s_add(&c, salt, 8); s_add(&c, out, 32); s_add(&c, pass, pl); s_end(&c, out); }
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

/* новая строка для пароля: "$r1$" + 16 + "$" + 64 (+0) — 86 байт */
void pw_make(const char *pass, char out[PW_LEN])
{
    u8 salt[8], h[32];
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    u32 s1 = lo ^ timer_ticks() * 2654435761u, s2 = hi ^ lo * 40503u ^ (u32)(BOOT_MEM_KB);
    for (int i = 0; i < 4; i++) { salt[i] = s1 >> (i * 8); salt[4 + i] = s2 >> (i * 8); }
    derive(salt, pass, h);
    memcpy(out, "$r1$", 4);
    hex(out + 4, salt, 8);
    out[20] = '$';
    hex(out + 21, h, 32);
}
/* подходит ли пароль к строке. 1 — да */
int pw_verify(const char *pass, const char *stored)
{
    u8 salt[8], want[32], h[32];
    if (memcmp(stored, "$r1$", 4) || stored[20] != '$' || !unhex(stored + 4, salt, 8) || !unhex(stored + 21, want, 32)) return 0;
    derive(salt, pass, h);
    int d = 0;
    for (int i = 0; i < 32; i++) d |= h[i] ^ want[i];  /* без раннего выхода */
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
