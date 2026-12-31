/* arm/rt32.c — у ARMv6 нет команды деления: компилятор зовёт эти функции сам */
typedef unsigned int u32; typedef unsigned long long u64; typedef long long i64;
#define BASE __attribute__((pcs("aapcs")))
/* Делит сопроцессор: double точен до 53 бит. n < 2^48, d < 2^32: до ближайшего целого не ближе 1/d,
   а ошибка округления меньше q * 2^-52 — целая часть всегда верная */
static inline double dbl(u32 v) { return (double)v; }
u32 rt_udiv(u32 n, u32 d, u32 *rem)
{
    if (n < d) { *rem = n; return 0; }
    if (!(d & (d - 1))) { if (!d) { *rem = n; return 0xFFFFFFFFu; } *rem = n & (d - 1); return n >> (31 - __builtin_clz(d)); }
    u32 q = (u32)(dbl(n) / dbl(d));
    *rem = n - q * d; return q;
}
u64 rt_uldiv(u64 n, u64 d, u64 *rem)
{
    if (!(d >> 32)) {
        u32 dd = (u32)d, r, hi = (u32)(n >> 32), lo = (u32)n;
        if (!hi) { u32 q = rt_udiv(lo, dd, &r); *rem = r; return q; }
        if (!dd) { *rem = n; return ~0ULL; }
        u32 q1 = rt_udiv(hi, dd, &r), q2, q3;                  /* столбиком: старшие 32 бита, потом по 16 */
        double f = dbl(dd);
        q2 = (u32)((dbl(r) * 65536.0 + dbl(lo >> 16)) / f); r = (r << 16 | lo >> 16) - q2 * dd;
        q3 = (u32)((dbl(r) * 65536.0 + dbl(lo & 0xFFFF)) / f); r = (r << 16 | (lo & 0xFFFF)) - q3 * dd;
        *rem = r; return (u64)q1 << 32 | (q2 << 16 | q3);
    }
    u64 q = 0;
    if (n >= d) { int s = __builtin_clzll(d) - __builtin_clzll(n); u64 b = d << s; for (; s >= 0; s--, b >>= 1) if (n >= b) { n -= b; q |= 1ULL << s; } }
    *rem = n; return q;
}
i64 rt_ldiv(i64 n, i64 d, i64 *rem)
{
    u64 r, q = rt_uldiv(n < 0 ? -(u64)n : n, d < 0 ? -(u64)d : d, &r);
    *rem = n < 0 ? -(i64)r : (i64)r;
    return (n < 0) != (d < 0) ? -(i64)q : (i64)q;
}
u32 __aeabi_uidiv(u32 n, u32 d) { u32 r; return rt_udiv(n, d, &r); }
int __aeabi_idiv(int n, int d) { u32 r, q = rt_udiv(n < 0 ? -(u32)n : n, d < 0 ? -(u32)d : d, &r); return (n < 0) != (d < 0) ? -(int)q : (int)q; }
u64 __aeabi_uidivmod(u32 n, u32 d) { u32 r, q = rt_udiv(n, d, &r); return (u64)r << 32 | q; }
u64 __aeabi_idivmod(int n, int d) { int q = __aeabi_idiv(n, d); return (u64)(u32)(n - q * d) << 32 | (u32)q; }
/* частное в r0:r1, остаток в r2:r3 */
__asm__(".syntax unified\n.arm\n.text\n"
".global __aeabi_uldivmod\n__aeabi_uldivmod:\n push {r11, lr}\n sub sp, sp, #16\n add r12, sp, #8\n str r12, [sp]\n bl rt_uldiv\n ldr r2, [sp, #8]\n ldr r3, [sp, #12]\n add sp, sp, #16\n pop {r11, pc}\n"
".global __aeabi_ldivmod\n__aeabi_ldivmod:\n push {r11, lr}\n sub sp, sp, #16\n add r12, sp, #8\n str r12, [sp]\n bl rt_ldiv\n ldr r2, [sp, #8]\n ldr r3, [sp, #12]\n add sp, sp, #16\n pop {r11, pc}\n");
BASE double __aeabi_ul2d(u64 v) { return (double)(u32)(v >> 32) * 4294967296.0 + (double)(u32)v; }
BASE double __aeabi_l2d(i64 v) { return (double)(int)(v >> 32) * 4294967296.0 + (double)(u32)v; }
BASE float __aeabi_l2f(i64 v) { return (float)__aeabi_l2d(v); }
BASE float __aeabi_ul2f(u64 v) { return (float)__aeabi_ul2d(v); }
BASE u64 __aeabi_d2ulz(double x) { if (!(x > 0)) return 0; u32 h = (u32)(x / 4294967296.0); return (u64)h << 32 | (u32)(x - (double)h * 4294967296.0); }
BASE i64 __aeabi_d2lz(double x) { return x < 0 ? -(i64)__aeabi_d2ulz(-x) : (i64)__aeabi_d2ulz(x); }
BASE i64 __aeabi_f2lz(float x) { return __aeabi_d2lz(x); }
BASE u64 __aeabi_f2ulz(float x) { return __aeabi_d2ulz(x); }
u64 __aeabi_llsl(u64 v, int n) { u32 l = v, h = v >> 32; if (n >= 32) { h = l << (n - 32); l = 0; } else if (n) { h = h << n | l >> (32 - n); l <<= n; } return (u64)h << 32 | l; }
u64 __aeabi_llsr(u64 v, int n) { u32 l = v, h = v >> 32; if (n >= 32) { l = h >> (n - 32); h = 0; } else if (n) { l = l >> n | h << (32 - n); h >>= n; } return (u64)h << 32 | l; }
i64 __aeabi_lasr(i64 v, int n) { u32 l = v; int h = v >> 32; if (n >= 32) { l = h >> (n - 32); h >>= 31; } else if (n) { l = l >> n | (u32)h << (32 - n); h >>= n; } return (i64)((u64)(u32)h << 32 | l); }
void __aeabi_memcpy(void *d, const void *s, u32 n) { u32 *a = d; const u32 *b = s; if (!(((u32)d | (u32)s) & 3)) for (; n >= 4; n -= 4) *a++ = *b++; unsigned char *x = (void *)a; const unsigned char *y = (void *)b; while (n--) { *x++ = *y++; __asm__(""); } }
void __aeabi_memcpy4(void *d, const void *s, u32 n) { __aeabi_memcpy(d, s, n); }
void __aeabi_memcpy8(void *d, const void *s, u32 n) { __aeabi_memcpy(d, s, n); }
void __aeabi_memset(void *d, u32 n, int c) { unsigned char *x = d; while (n--) { *x++ = c; __asm__(""); } }
void __aeabi_memset4(void *d, u32 n, int c) { __aeabi_memset(d, n, c); }
void __aeabi_memset8(void *d, u32 n, int c) { __aeabi_memset(d, n, c); }
void __aeabi_memclr(void *d, u32 n) { __aeabi_memset(d, n, 0); }
void __aeabi_memclr4(void *d, u32 n) { u32 *a = d; for (; n >= 4; n -= 4) { *a++ = 0; __asm__(""); } __aeabi_memset(a, n, 0); }
void __aeabi_memclr8(void *d, u32 n) { __aeabi_memclr4(d, n); }
void __aeabi_memmove(void *d, const void *s, u32 n) { if (d <= s || (char *)d >= (char *)s + n) { __aeabi_memcpy(d, s, n); return; } unsigned char *x = d; const unsigned char *y = s; while (n--) { x[n] = y[n]; __asm__(""); } }
void __aeabi_memmove4(void *d, const void *s, u32 n) { __aeabi_memmove(d, s, n); }
void __aeabi_memmove8(void *d, const void *s, u32 n) { __aeabi_memmove(d, s, n); }
