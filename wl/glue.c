/* ============================================================
   glue.c — (4.7) модуль /sys/wl.bin (Wi-Fi Broadcom через закрытый
   драйвер самой Broadcom): поиск карты, журнал и вход в модуль.
   Прослойка — wl.c. Файла Broadcom здесь нет, его даёт ядро (op 11).
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#define DRV "wl"
/* куча у драйвера своя (wl.c); эти — для общих частей, которыми он не пользуется */
#define POOL      (RTW89_BASE + 0xFF000)
#define POOL_END  (RTW89_BASE + 0x100000)
#define IOB_MEM   POOL
#define IOB_N     1
#define IOB_SZ    16
#include "../ath/athcommon.inc"
static struct pci_device pdev;
#include "../ath/athpci.inc"
int wl_load(const u8 *gz, u32 n, int sha);
int wl_start(u32 pa, u16 dev, void *regs, u8 *bar1, u32 bar1n, struct wradio *r, char *name);
int wl_stage(void), wl_state(u32 *o);
void wl_info(void);
static char rname[48];
static struct wradio radio = { rname };
static u32 card_pa(void) { return 0x80000000u | pdev.bus << 16 | pdev.devfn << 8; }
static int find_card(void)
{
    for (int b = 0; b < 256; b++) for (int f = 0; f < 256; f++) {
        pdev.bus = b; pdev.devfn = f;
        u32 v = ath_pci_rd(&pdev, 0);
        if ((v & 0xFFFF) == 0x14E4 && ath9k_known(0x14E4, v >> 16) == 11) { pdev.vendor = 0x14E4; pdev.device = v >> 16; return 1; }
        if (!(f & 7) && ((v & 0xFFFF) == 0xFFFF || !v || !(ath_pci_rd(&pdev, 0x0C) & 0x800000))) f += 7;
    }
    return 0;
}
static u32 bar_size(u32 pa, int r)                  /* сколько байт за этим адресом */
{
    u32 cmd = pci_cfg_r(pa, 4) & 0xFFFF, was = pci_cfg_r(pa, r);
    if (was & 1) return 0;
    pci_cfg_w(pa, 4, cmd & ~2u); pci_cfg_w(pa, r, 0xFFFFFFFF);
    u32 v = pci_cfg_r(pa, r);
    pci_cfg_w(pa, r, was); pci_cfg_w(pa, 4, cmd);
    v &= ~0xFu;
    return v ? ~v + 1 : 0;
}
#include "setup.inc"
/* op 0 включить (buf — struct wradio **), 1 что с картой, 7 включить заново, 8 сколько кадров слышно, 20 поставить драйвер (вопросы в терминале) */
int wl_api(int op, int n, char *buf)
{
    static int up; static void *regs, *b1; static u32 b1n;
    op &= 0xFF;                                      /* без отметки DEEP (wifi.c) */
    if (op == 20) return setup();
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up) {
            if (wl_stage() != 1 && !kept()) { ath_dbg("wl: the driver from Broadcom is not installed: wifi driver"); return -1; }
            if (!find_card()) { ath_dbg("wl: no card"); return -1; }
            u32 pa = card_pa();
            wake_card();
            ath_pci_wr(&pdev, 4, (ath_pci_rd(&pdev, 4) & 0xFFFF) | 0x406);   /* память, DMA; прерывания не нужны: опрашиваем сами */
            u32 v = pci_cfg_r(pa, 0x40); if (v & 0xFF00) pci_cfg_w(pa, 0x40, v & 0xFFFF00FF);     /* иначе PCI Express мешает карте спать */
            b1n = bar_size(pa, 0x18);
            regs = (void *)(unsigned long)pci_bar_map(pa, 0x10); b1 = b1n ? (void *)(unsigned long)pci_bar_map(pa, 0x18) : 0;
            if (b1n > 0x400000) b1n = 0x400000;      /* столько показывает pci_bar_map */
            if (!b1) b1n = 0;
            ath_dbg("wl: card %04x:%04x at %02x:%02x.%d, registers %08lx, memory %08lx (%d KB)", pdev.vendor, pdev.device, pdev.bus, pdev.devfn >> 3, pdev.devfn & 7, (unsigned long)regs, (unsigned long)b1, b1n >> 10);
            if (!regs) { ath_dbg("wl: cannot reach the registers"); return -1; }
            if (!wl_start(pa, pdev.device, regs, b1, b1n, &radio, rname)) { ath_dbg("wl: the card did not start"); return -1; }
            ath_dbg("wl: %s on, MAC %02x:%02x:%02x:%02x:%02x:%02x", rname, radio.mac[0], radio.mac[1], radio.mac[2], radio.mac[3], radio.mac[4], radio.mac[5]);
            up = 1;
        }
        *(struct wradio **)buf = &radio;
        return 1;
    }
    if (op == 7) return up && wl_start(card_pa(), pdev.device, regs, b1, b1n, &radio, rname) ? 1 : -1;
    if (op == 8) { u32 *o = (u32 *)buf; o[0] = o[1] = o[2] = o[3] = 0; return up ? wl_state(o) : 0; }
    if (op == 1) {
        kprintf("Wi-Fi driver (Broadcom wl, experimental): %s\n", up ? rname : "off");
        if (wl_stage()) wl_info();
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } wl_header = { ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)wl_api };
