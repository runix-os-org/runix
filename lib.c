/* ============================================================
   lib.c — маленькая "стандартная библиотека" ядра:
   работа со строками, памятью и kprintf (свой printf).
   ============================================================ */
#include "runix.h"

int strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
}

int strncmp(const char *a, const char *b, int n)
{
    while (n > 0 && *a && *a == *b) { a++; b++; n--; }
    if (n == 0) return 0;
    return (u8)*a - (u8)*b;
}

int memcmp(const void *a, const void *b, u32 n)
{
    const u8 *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}

void *memset(void *d, int v, u32 n)
{
    u8 *p = d;
    while (n--) *p++ = (u8)v;
    return d;
}

void *memcpy(void *d, const void *s, u32 n)
{
    u8 *dp = d;
    const u8 *sp = s;
    while (n--) *dp++ = *sp++;
    return d;
}

/* Как memcpy, но области могут перекрываться */
void *memmove(void *d, const void *s, u32 n)
{
    u8 *dp = d;
    const u8 *sp = s;
    if (dp < sp) {
        while (n--) *dp++ = *sp++;
    } else {
        dp += n; sp += n;
        while (n--) *--dp = *--sp;
    }
    return d;
}

/* Текст -> число. *ok = 0, если это не число */
int atoi(const char *s, int *ok)
{
    int v = 0, neg = 0, digits = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++; digits++;
    }
    if (ok) *ok = (digits > 0 && *s == 0);
    return neg ? -v : v;
}

/* Куда kvprintf отправляет буквы: на экран (putch) или в строку
   (для ksprintf). Так одна функция умеет и то, и другое. */
static char *sbuf;
static unsigned long sleft;                 /* (3.4) сколько ещё влезает (вместе с нулём в конце) */
int ksprintf_cut;
static void out_buf(char c) { if (sleft > 1) { *sbuf++ = c; sleft--; } else if (sleft == 1) { ksprintf_cut++; sleft = 0; } }
static void (*out)(char) = putch;

/* Напечатать число в системе счисления base (10 или 16) */
static void print_uint(u32 v, int base, int width, char pad)
{
    char buf[12];
    int i = 0;
    do {
        int d = v % base;
        buf[i++] = d < 10 ? '0' + d : 'A' + d - 10;
        v /= base;
    } while (v);
    while (i < width) buf[i++] = pad;
    while (i) out(buf[--i]);
}

/* ------------------------------------------------------------
   kprintf — как printf: %s строка, %d число, %u без знака,
   %x шестнадцатеричное, %c буква, %% знак процента.
   Можно указать ширину: %2d, %02d, %08x.
   ------------------------------------------------------------ */
void kvprintf(const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out(*fmt); continue; }
        fmt++;
        char pad = ' ';
        int width = 0, left = 0;
        if (*fmt == '-') { left = 1; fmt++; }               /* (4.3) %-30s: влево, пробелы после */
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        int prec = -1;                                   /* (4.0) %.80s и %.*s: не больше стольких букв */
        if (*fmt == '.') {
            fmt++; prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; if (prec < 0) prec = -1; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0');
        }
        switch (*fmt) {
        case 's': { const char *t0 = va_arg(ap, const char *); int k = 0;
                    if (!t0) t0 = "(null)";
                    int len = 0; while (t0[len] && (prec < 0 || len < prec)) len++;
                    if (!left) for (int i = len; i < width; i++) out(' ');   /* (4.3) ширина и у строк */
                    for (const char *t = t0; *t && (prec < 0 || k < prec); t++, k++) out(*t);
                    if (left) for (int i = len; i < width; i++) out(' ');
                    break; }
        case 'c': out((char)va_arg(ap, int)); break;
        case 'u': print_uint(va_arg(ap, u32), 10, width, pad); break;
        case 'x': print_uint(va_arg(ap, u32), 16, width, pad); break;
        case 'd': {
            i32 v = va_arg(ap, i32);
            if (v < 0) { out('-'); print_uint((u32)(-v), 10, width ? width - 1 : 0, pad); }
            else print_uint((u32)v, 10, width, pad);
            break;
        }
        case '%': out('%'); break;
        default: out('%'); out(*fmt); break;
        }
    }
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
}

/* Как kprintf, но результат — в строку buf (а не на экран) */
void ksprintf_n(char *buf, unsigned long size, const char *fmt, ...)
{
    if (!size) return;
    va_list ap;
    va_start(ap, fmt);
    unsigned long f; __asm__ volatile("pushf; pop %0; cli" : "=r"(f));   /* (4.5) sbuf и out — одни на всех: задачу не прерывать (строки разных задач смешивались) */
    sbuf = buf;
    sleft = size;
    out = out_buf;
    kvprintf(fmt, ap);
    out = putch;
    *sbuf = 0;
    if (f & 0x200) irq_on();
    va_end(ap);
}
