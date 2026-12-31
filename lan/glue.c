/* ============================================================
   glue.c — (4.7) модуль /sys/lan.bin (проводные карты Intel и Realtek)
   для Runix: журнал и вход в модуль. Сам драйвер — lan.c, em.inc, rge.inc.
   Карту находит ядро (wifi.c lan_card), грузит модуль lanmod.c.
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#define DRV "lan"
#include "lan.h"
/* куча не нужна; эти — для общих частей, которыми драйвер не пользуется */
#define POOL      (LAN_BASE + 0xFF000)
#define POOL_END  (LAN_BASE + 0x100000)
#define IOB_MEM   POOL
#define IOB_N     1
#define IOB_SZ    16
#include "../ath/athcommon.inc"
int snprintf(char *o, size_t size, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    fmt_v(o, (int)size, fmt, ap);
    __builtin_va_end(ap);
    return strlen(o);
}
static struct pci_device pdev;
#include "../ath/athpci.inc"
/* op 0 включить: n — адрес карты на шине, buf — struct lan_ops; 1 что с картой (команда net) */
int lan_api(int op, int n, char *buf)
{
    op &= 0xFF;                                      /* без отметки DEEP (wifi.c) */
    if (op == 0) {
        struct lan_ops *o = (struct lan_ops *)buf;
        u32 pa = (u32)n, id = pci_cfg_r(pa, 0), regs, flash;
        if (lan_mem() > LAN_MEM_MAX) { ath_dbg("lan: not enough memory"); return 0; }
        pdev.bus = pa >> 16 & 0xFF; pdev.devfn = pa >> 8 & 0xFF; pdev.vendor = id; pdev.device = id >> 16;
        wake_card();
        regs = pci_bar_map(pa, pdev.vendor == 0x10EC ? 0x18 : 0x10);
        if (!regs) { ath_dbg("lan: cannot reach the registers"); return 0; }
        flash = pdev.vendor == 0x8086 && pci_cfg_r(pa, 0x14) ? pci_bar_map(pa, 0x14) : 0;       /* память настроек у ICH8...I218 */
        ath_dbg("lan: card %04x:%04x at %02x:%02x.%d, registers %08x", pdev.vendor, pdev.device, pdev.bus, pdev.devfn >> 3, pdev.devfn & 7, regs);
        ath_pci_wr(&pdev, 4, (ath_pci_rd(&pdev, 4) & 0xFFFF) | 0x406);   /* память, DMA; прерывания не нужны: опрашиваем сами */
        if (!lan_start(pa, pdev.vendor, pdev.device, regs, flash, (void *)(LAN_BASE + 0x100000))) { ath_dbg("lan: the card did not start"); return 0; }
        o->tx = lan_tx; o->rx = lan_rx; o->name = lan_title(); memcpy(o->mac, lan_addr(), 6);
        return 1;
    }
    if (op == 1) {
        lan_show();
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } lan_header = { ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)lan_api };
