/* ============================================================
   security.c — (с 3.3) защита от переполнения стека ("канарейки").

   Компилятор (-fstack-protector-strong) кладёт в каждую функцию с
   массивами метку — копию __stack_chk_guard — между массивами и
   адресом возврата. Перед выходом из функции метку сверяют: если
   какой-то массив переполнили и затёрли метку, значит, затёрт и
   адрес возврата — дальше идти нельзя (так обычно и взламывают:
   подсовывают свой адрес возврата). Тогда — __stack_chk_fail:
   остановиться, но не выполнить чужой код.
   Метка случайная при каждом запуске (такт процессора), поэтому
   угадать её заранее нельзя.
   ============================================================ */
#include "runix.h"

unsigned long __stack_chk_guard = (unsigned long)0x5D8B2E94A71C36F1ULL;

__attribute__((no_stack_protector)) void security_init(void)
{
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    unsigned long g = __stack_chk_guard ^ ((unsigned long)hi << 16) ^ lo ^ ((unsigned long)lo << 21);
    ((u8 *)&g)[0] = 0;                      /* нулевой байт: строковые функции на нём остановятся */
    __stack_chk_guard = g;
}

__attribute__((noreturn)) void __stack_chk_fail(void)
{
    __asm__ volatile("cli");
    set_color(WHITE, RED);
    kprintf("\n *** Runix: stack overflow detected - stopped to protect the system. Restart the computer. *** \n");
    kprintf(" (at %x)\n", (u32)(unsigned long)__builtin_return_address(0));   /* (3.3) где — чтобы найти ошибку */
    for (;;) __asm__ volatile("cli; hlt");
}
