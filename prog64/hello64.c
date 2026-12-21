/* hello64 — первая 64-битная программа Runix (3.0).
   Те же системные вызовы (app.h), но регистры и числа — 64-битные. */
#include "../prog/app.h"

static void put_u64(unsigned long long v)
{
    char b[24]; int n = 0;
    do { b[n++] = '0' + v % 10; v /= 10; } while (v);
    while (n) putc(b[--n]);
}
int main(const char *args)
{
    (void)args;
    puts("Hello from a 64-bit program!\n");
    puts("Pointer size: ");
    put_u64(sizeof(void *) * 8);
    puts(" bits\n20! = ");
    unsigned long long f = 1;
    for (int i = 2; i <= 20; i++) f *= i;
    put_u64(f);
    puts("\n");
    unsigned long rsp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(rsp));
    puts(rsp >> 32 == 0 && sizeof(long) == 8 ? "Running in 64-bit long mode.\n" : "?\n");
    return 0;
}
