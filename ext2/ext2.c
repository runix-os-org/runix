/* ============================================================
   ext2.c — второй модуль ядра /sys/ext2.bin (с 3.6): JavaScript
   для браузера. Лежит с 128 МБ (0x8000000), грузится только когда
   странице нужен JavaScript и в компьютере >= 160 МБ памяти.
   Ядро зовёт одну функцию ext2_op (см. jswin.c).
   ============================================================ */
#include "js.h"
extern char __e2_bss_start[], __e2_bss_end[];
extern int js_log_on;
void js_trace(const char *s) { if (js_log_on) klog(s); }
__attribute__((section(".ext_header"), used))
const struct ext_header ext2_header = {
    EXT2_MAGIC, BUILD_ID, (unsigned long)__e2_bss_start, (unsigned long)__e2_bss_end, (const struct ext_api *)(void *)ext2_op,
};
