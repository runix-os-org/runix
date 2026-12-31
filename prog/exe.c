/* exe — запуск простых программ Windows (.exe, 32 бита, консольные). (4.6)
   Ядро, встретив файл "MZ", запускает эту программу с аргументами  "путь к .exe" аргументы  — в клетке самой .exe.
   Здесь только упаковка: загрузчик с функциями Windows (prog/exe/win.c) собран отдельно под адрес 0x780000,
   чтобы освободить 4 МБ..7,5 МБ для самой .exe. */
#include "app.h"

__asm__(
    ".section .rodata\n"
    "exe_blob: .incbin \"build/exe_blob.bin\"\n"
    "exe_blob_end:\n"
    ".previous\n");
extern const char exe_blob[], exe_blob_end[];

int main(const char *args)
{
    if (!args[0]) { puts("usage: PROGRAM.exe [arguments]  - simple 32-bit Windows console programs\n"); return 1; }
    /* копируем и уходим, больше не трогая ни стек, ни этот код */
    __asm__ volatile(
        "cld\n rep movsb\n"
        "mov $0x7FFEE0, %%esp\n xor %%ebp, %%ebp\n"
        "mov $0x780000, %%eax\n jmp *%%eax\n"
        : : "S"(exe_blob), "D"(0x780000), "c"(exe_blob_end - exe_blob) : "eax", "memory");
    return 0;
}
