/* ============================================================
   glue.c — (4.7) модуль /sys/radeon.bin (видеокарты AMD Radeon) для
   Runix: журнал, поиск BIOS карты и вход в модуль. Сам драйвер —
   radeon.c и atom.c. Карту находит и модуль грузит ядро: igpumod.c.
   Место в памяти — то же, что у igpu.bin: работает только один из них.
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#define DRV "radeon"
#include "../igpu/igpu.h"
#define POOL      (IGPU_BASE + 0xFF000)              /* куча не нужна */
#define POOL_END  (IGPU_BASE + 0x100000)
#define IOB_MEM   POOL
#define IOB_N     1
#define IOB_SZ    16
#include "../ath/athcommon.inc"
volatile u32 *ig_io;
int acpi_table_count(void); const u8 *acpi_table_get(int i);
int rd_start(int d, int w, int h, const u8 *(*find)(int i, u32 *n), u8 *buf, u32 max);
#define BIOS_COPY ((u8 *)(IGPU_BASE + 0xA0000))      /* копия BIOS карты: 256 КБ, модуль и его переменные кончаются раньше */
#define BIOS_MAX  0x40000
static u32 card_pa;

#ifdef RADEON_TEST                                   /* проверка в QEMU: регистры HD 5470 — просто память, BIOS — testbios.h */
#include "testbios.h"
#define fake ((u32 *)0x1E000000)
static void test_card(int *a)
{
    int w = a[2], h = a[3];
    memset(fake, 0, 0x100000);
    a[0] = 0x68E0;
    fake[0x6800 / 4] = 1; fake[0x6804 / 4] = 2; fake[0x6E70 / 4] = 1; fake[0x6E04 / 4] = 1920; fake[0x6E34 / 4] = 1200;
    fake[0x6818 / 4] = w; fake[0x6834 / 4] = w; fake[0x6838 / 4] = h; fake[0x6B04 / 4] = h; fake[0x6D74 / 4] = (u32)w << 16 | h; fake[0x172C / 4] = 0xFF00;
    make_bios((u8 *)0x1E040000, 1, 1, 3, 0x20, 1);
}
#endif

static const u8 *find(int i, u32 *n)
{
#ifdef RADEON_TEST
    *n = 0x8000; return i ? 0 : (const u8 *)0x1E040000;
#endif
    if (i == 0) {                                    /* UEFI: таблица ACPI "VFCT" — заголовок 36, номер 16, где начало (4) */
        for (int k = 0; k < acpi_table_count(); k++) {
            const u8 *t = acpi_table_get(k);
            if (!t || memcmp(t, "VFCT", 4)) continue;
            u32 len = readl((void *)(t + 4)), at = len >= 76 ? readl((void *)(t + 52)) : len;
            while (at < len && len - at > 28) {      /* шина, устройство, функция, производитель и карта, подсистема, ревизия, длина */
                const u8 *v = t + at; u32 sz = readl((void *)(v + 24));
                at += 28;
                if (sz > len - at) break;
                if (sz && readl((void *)v) == (card_pa >> 16 & 0xFF) && readl((void *)(v + 4)) == (card_pa >> 11 & 31) && readl((void *)(v + 8)) == (card_pa >> 8 & 7) && readl((void *)(v + 12)) == pci_cfg_r(card_pa, 0)) { *n = sz; return v + 28; }
                at += sz;
            }
        }
    } else if (i == 1) { *n = 0x10000; return (const u8 *)0xC0000; }     /* обычный BIOS: копия в тени */
    return 0;
}

int igpu_api(int op, int n, char *buf)
{
    op &= 0xFF;
    switch (op) {
    case 0: {
        int *a = (int *)buf;
        ig_io = (volatile u32 *)(unsigned long)(u32)n; card_pa = a[1];
#ifdef RADEON_TEST
        ig_io = fake; test_card(a);
#endif
        return rd_start(a[0], a[2], a[3], find, BIOS_COPY, BIOS_MAX); }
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
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } radeon_header = { ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)igpu_api };
