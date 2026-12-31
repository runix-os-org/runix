/* ============================================================
   glue.c — (4.7) модуль /sys/igpu.bin (видеокарты Intel HD, UHD, Iris)
   для Runix: журнал и вход в модуль. Сам драйвер — igpu.c.
   Карту находит и модуль грузит ядро: igpumod.c.
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#define DRV "igpu"
#include "igpu.h"
#define POOL      (IGPU_BASE + 0xFF000)              /* куча не нужна */
#define POOL_END  (IGPU_BASE + 0x100000)
#define IOB_MEM   POOL
#define IOB_N     1
#define IOB_SZ    16
#include "../ath/athcommon.inc"
volatile u32 *ig_io;
int igpu_api(int op, int n, char *buf)
{
    op &= 0xFF;
    switch (op) {
    case 0: { int *a = (int *)buf; ig_io = (volatile u32 *)(unsigned long)(u32)n; return ig_start(a[0], a[1], a[2], a[3]); }
    case 1: ig_info(); for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]); return 1;
    case 2: return ig_light(n);
    case 3: return ig_light_get();
    case 4: return ig_panel(n);
    case 5: return ig_can(n >> 16, n & 0xFFFF);
    case 6: return ig_size(n >> 16, n & 0xFFFF);
    case 7: return ig_native();
    case 8: return ig_monitor();
    case 9: return ig_clone(n);
    case 10: return ig_cloned();
    }
    return -1;
}
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } igpu_header = { ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)igpu_api };
