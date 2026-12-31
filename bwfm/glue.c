/* ============================================================
   glue.c — (4.7) модуль /sys/bwfm.bin (Wi-Fi Broadcom) для Runix:
   поиск карты, журнал, прошивка и вход в модуль. Сам драйвер — bwfm.c.
   ============================================================ */
#include "../ath/compat.h"
#undef malloc
#define DRV "bwfm"
/* куча у драйвера своя (bwfm.c); эти — для общих частей, которыми он не пользуется */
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
int bwfm_start(u32 pa, struct wradio *r, char *name, const u8 *(*fw)(int chip, int rev, u32 *n));
int bwfm_state(u32 *o);
void bwfm_info(void);
void bwfm_stop(void);
volatile u8 *bw_reg, *bw_tcm;
static char rname[48];
static struct wradio radio = { rname };

static u8 *pack_at; static int pack_len;
static u32 card_pa(void) { return 0x80000000u | pdev.bus << 16 | pdev.devfn << 8; }
static int find_card(void)
{
    for (int b = 0; b < 256; b++) for (int f = 0; f < 256; f++) {
        pdev.bus = b; pdev.devfn = f;
        u32 v = ath_pci_rd(&pdev, 0);
        if ((v & 0xFFFF) == 0x14E4 && ath9k_known(0x14E4, v >> 16) == 10) { pdev.vendor = 0x14E4; pdev.device = v >> 16; return 1; }
        if (!(f & 7) && ((v & 0xFFFF) == 0xFFFF || !v || !(ath_pci_rd(&pdev, 0x0C) & 0x800000))) f += 7;
    }
    return 0;
}
/* прошивка: сжатый файл распаковать в конец памяти модуля (у драйвера там пусто) */
static const u8 *firmware(int chip, int rev, u32 *n)
{
    u8 *g = (u8 *)(RTW89_BASE + 0xB00000);
    u32 raw = 0;
    if (pack_len < 12) { ath_dbg("bwfm: no firmware file: start from the Runix flash drive once"); return 0; }
    memcpy(&raw, pack_at + 4, 4);
    if (memcmp(pack_at, "RXZ1", 4) || raw < 100000 || raw > 0xF0000 || rx_unpack(pack_at, pack_len, g, 0x100000) != (int)raw) { ath_dbg("bwfm: the firmware file is broken"); return 0; }
    *n = raw;
    return g;
}
static int start(void) { return bwfm_start(card_pa(), &radio, rname, firmware); }
/* op 0 включить (buf — struct wradio **), 1 что с картой, 7 включить заново, 8 сколько кадров слышно, 11 прошивка: n байт по адресу buf */
int bwfm_api(int op, int n, char *buf)
{
    static int up, tried;
    op &= 0xFF;                                      /* без отметки DEEP (wifi.c) */
    if (op == 11) { pack_at = (u8 *)buf; pack_len = n; return 1; }
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up) {
            if (tried++ >= 4) return -1;
            if (!find_card()) { ath_dbg("bwfm: no card"); return -1; }
            wake_card();
            ath_pci_wr(&pdev, 4, (ath_pci_rd(&pdev, 4) & 0xFFFF) | 0x406);   /* память, DMA; прерывания не нужны: опрашиваем сами */
            bw_reg = (volatile u8 *)(unsigned long)pci_bar_map(card_pa(), 0x10); bw_tcm = (volatile u8 *)(unsigned long)pci_bar_map(card_pa(), 0x18);
            ath_dbg("bwfm: card %04x:%04x at %02x:%02x.%d, registers %08lx, memory %08lx", pdev.vendor, pdev.device, pdev.bus, pdev.devfn >> 3, pdev.devfn & 7, (unsigned long)bw_reg, (unsigned long)bw_tcm);
            if (!bw_reg || !bw_tcm) { ath_dbg("bwfm: cannot reach the registers"); return -1; }
            if (!start()) { ath_dbg("bwfm: the card did not start"); return -1; }
            ath_dbg("bwfm: %s on, MAC %02x:%02x:%02x:%02x:%02x:%02x", rname, radio.mac[0], radio.mac[1], radio.mac[2], radio.mac[3], radio.mac[4], radio.mac[5]);
            up = 1;
        }
        *(struct wradio **)buf = &radio;
        return 1;
    }
    if (op == 7) { if (!up) return -1; bwfm_stop(); return start() ? 1 : -1; }
    if (op == 8) { u32 *o = (u32 *)buf; o[0] = o[1] = o[2] = o[3] = 0; return up ? bwfm_state(o) : 0; }
    if (op == 1) {
        kprintf("Wi-Fi driver (experimental): %s\n", up ? rname : "off");
        if (up) bwfm_info();
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } bwfm_header = { ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)bwfm_api };
