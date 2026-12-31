/* ============================================================
   glue.c — (4.7) модуль /sys/mwx.bin (Wi-Fi 6 и 7 MediaTek) для Runix:
   поиск карты, журнал и вход в модуль. Сам драйвер — mwx.c и core.inc.
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#define DRV "mwx"
/* куча у драйвера своя (mwx.c); эти — для общих частей, которыми он не пользуется */
#define POOL      (RTW89_BASE + 0xFF000)
#define POOL_END  (RTW89_BASE + 0x100000)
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
int mwx_card(struct pci_device *p, struct wradio *r, char *name, int size);
int mwx_op(int op, u32 *o);
void mwx_give(u8 *at, int n);
static char rname[48];
static struct wradio radio = { rname };

static int find_card(void)
{
    for (int b = 0; b < 256; b++) for (int f = 0; f < 256; f++) {
        pdev.bus = b; pdev.devfn = f;
        u32 v = ath_pci_rd(&pdev, 0);
        if ((v & 0xFFFF) == 0x14C3 && ath9k_known(0x14C3, v >> 16) == 9) {
            pdev.vendor = 0x14C3; pdev.device = v >> 16;
            if (!(pdev.membase = pci_bar_map(0x80000000u | b << 16 | f << 8, 0x10))) { ath_dbg("mwx: cannot reach the registers"); return 0; }
            return 1;
        }
        if (!(f & 7) && ((v & 0xFFFF) == 0xFFFF || !v || !(ath_pci_rd(&pdev, 0x0C) & 0x800000))) f += 7;
    }
    return 0;
}
/* op 0 включить (buf — struct wradio **), 1 что с картой, 7 включить заново, 8 сколько кадров слышно, 11 прошивка: n байт по адресу buf */
int mwx_api(int op, int n, char *buf)
{
    static int up, tried;
    op &= 0xFF;                                      /* без отметки DEEP (wifi.c) */
    if (op == 11) { mwx_give((u8 *)buf, n); return 1; }
#ifdef WIFI_TEST
    int mwx_test(void); if (op == 12) return mwx_test();
#endif
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up) {
            if (tried++ >= 4) return -1;
            if (!find_card()) { ath_dbg("mwx: no card"); return -1; }
            ath_dbg("mwx: card %04x:%04x at %02x:%02x.%d, registers %08lx", pdev.vendor, pdev.device, pdev.bus, pdev.devfn >> 3, pdev.devfn & 7, pdev.membase);
            wake_card();
            ath_pci_wr(&pdev, 4, (ath_pci_rd(&pdev, 4) & 0xFFFF) | 0x406);   /* память, DMA; прерывания не нужны: опрашиваем сами */
            if (!mwx_card(&pdev, &radio, rname, sizeof(rname))) { ath_dbg("mwx: the card did not start"); return -1; }
            ath_dbg("mwx: %s on, MAC %02x:%02x:%02x:%02x:%02x:%02x", rname, radio.mac[0], radio.mac[1], radio.mac[2], radio.mac[3], radio.mac[4], radio.mac[5]);
            up = 1;
        }
        *(struct wradio **)buf = &radio;
        return 1;
    }
    if (op == 7) return up ? mwx_op(7, 0) : -1;
    if (op == 8) { u32 *o = (u32 *)buf; o[0] = o[1] = o[2] = o[3] = 0; return up ? mwx_op(8, o) : 0; }
    if (op == 1) {
        kprintf("Wi-Fi driver (experimental): %s\n", up ? rname : "off");
        if (up) mwx_op(1, 0);
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } mwx_header = { ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)mwx_api };
