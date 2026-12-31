/* ============================================================
   glue9.c — (4.5) Wi-Fi Atheros 802.11n (ath9k) для Runix.
   Сам драйвер — ath9/*.c и ath9/core/*.c из iPXE (почти без правок).
   Здесь: память модуля, поиск карты и "радио" для wlan.c.
   Карты: AR5416, AR9160, AR9280, AR9285, AR9287, AR2427
   AR9300, AR9485 (список — ath9k_known в wifi.c). AR9300 и AR9485
   принимают и передают кадры по-другому (EDMA): в iPXE этого нет,
   дописано здесь по образцу Linux 3.0 (ищите "Runix" в core/).
   (4.7) Wi-Fi Intel (iwm/) — тоже в этом модуле.
   Ещё здесь Realtek RTL8180/RTL8185 (rtl/, 802.11b/g, тоже из iPXE).
   На настоящей карте не проверено (в QEMU таких карт нет).
   ============================================================ */
#include "ath9k.h"

#define DRV "wifi"
/* 160..164 МБ (ATH9_BASE): модуль 512 КБ, структуры 1 МБ, буферы кадров по 4 КБ */
#define POOL      (ATH9_BASE + 0x80000)
#define POOL_END  (ATH9_BASE + 0x180000)
#define IOB_MEM   (ATH9_BASE + 0x200000)
#define IOB_N     160
#define IOB_SZ    4096
#include "../ath/athcommon.inc"
#undef malloc
const u8 eth_broadcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
int snprintf(char *o, size_t size, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    fmt_v(o, (int)size, fmt, ap);
    __builtin_va_end(ap);
    return strlen(o);
}
unsigned ath9_crc, ath9_phy;

extern struct pci_driver ath_pci_driver;
static struct pci_device pdev;
static struct net80211_device *dev;
static struct net80211_crypto no_crypto = { NET80211_CRYPT_NONE };   /* шифрует wlan.c */
static int up, rtl;                                 /* rtl: карта Realtek */
int rtl818x_probe(struct pci_device *pdev);
static char rname[48];
int iwm_card(struct pci_device *p, struct wradio *r, char *name, int size);   /* (4.7) Intel: iwm/iwm.c */
int iwm_op(int op, u32 *o);
void iwm_give(int n);
static int intel;

static int a9_tx(const u8 *f, int len)
{
    if (!up || len < 10 || len > 2300) return 0;
    u8 fc = f[0];
    int rate = (fc & 0x0C) == 0x08 ? 3 : 0;          /* служебные кадры — 1 Мбит/с, данные — 11 */
    if (rtl) { dev->rate = dev->rtscts_rate = rate; dev->op->config(dev, NET80211_CFG_RATE); }
    else ((struct ath_softc *)dev->priv)->hw_rix = rate;   /* номер в ath9k_legacy_rates */
    if (fc == 0xB0 || fc == 0x00 || fc == 0x20) {    /* знакомство / вступление: сказать карте адрес точки */
        memcpy(dev->bssid, f + 4, 6); dev->state = NET80211_ASSOCIATED;
        dev->op->config(dev, NET80211_CFG_ASSOC);
    } else if (fc == 0xC0 || fc == 0xA0) {
        dev->state = 0;
        dev->op->config(dev, NET80211_CFG_ASSOC);
    }
    struct io_buffer *b = alloc_iob(len + 64);
    if (!b) { n_txerr++; dev->op->poll(dev); return 0; }
    memcpy(iob_put(b, len), f, len);
    if (dev->op->transmit(dev, b)) { n_txerr++; if (rtl) { free_iob(b); dev->op->poll(dev); } return 0; }   /* ath9k возвращает буфер сам */
    n_tx++;
    dev->op->poll(dev);
    return 1;
}
static int a9_rx(u8 *f, int max, int *rssi)
{
    if (!up) return 0;
    dev->op->poll(dev);
    if (rxq_h == rxq_t) return 0;
    struct io_buffer *b = rxq[rxq_h];
    int sig = rxq_sig[rxq_h];
    rxq_h = (rxq_h + 1) % RXQ;
    int n = (int)iob_len(b) - 4;                     /* без FCS */
    if (n > 26 && (*(u8 *)b->data & 0x8C) == 0x88) { memmove((u8 *)b->data + 26, (u8 *)b->data + 28, n - 28 > 0 ? n - 28 : 0); n -= 2; }   /* QoS: карта вставила 2 байта, чтобы данные шли с кратного 4 */
    if (n > max) n = max;
    if (n > 0) memcpy(f, b->data, n);
    free_iob(b);
    if (rssi) *rssi = sig - 95;
    return n > 0 ? n : 0;
}
static void a9_channel(int ch)
{
    if (!up) return;
    int f = ch == 14 ? 2484 : 2407 + 5 * ch;
    for (int i = 0; i < dev->nr_channels; i++)
        if (dev->channels[i].center_freq == f) {
            if (dev->channel == i) return;
            dev->channel = i;
            if (dev->op->config(dev, NET80211_CFG_CHANNEL)) ath_dbg("channel %d did not switch", ch);
            while (rxq_h != rxq_t) { free_iob(rxq[rxq_h]); rxq_h = (rxq_h + 1) % RXQ; }
            return;
        }
}
static struct wradio radio = { rname, { 0 }, a9_tx, a9_rx, a9_channel };

extern struct pci_device_id ath_pci_id_table[];
static int find_card(void)
{
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++)
            for (int f = 0; f < 8; f++) {
                pdev.bus = b; pdev.devfn = d << 3 | f;
                u32 v = ath_pci_rd(&pdev, 0);
                if ((v & 0xFFFF) == 0xFFFF || !v) { if (!f) break; continue; }
                if (ath9k_known(v & 0xFFFF, v >> 16)) {
                    pdev.vendor = v & 0xFFFF; pdev.device = v >> 16;
                    u32 bar = ath_pci_rd(&pdev, 0x10);
                    rtl = ath9k_known(pdev.vendor, pdev.device) == 2;
                    if (rtl) { pdev.membase = bar & ~3u; if (!(bar & 1) || !pdev.membase) { ath_dbg("rtl818x: no ports"); return 0; } return 1; }
                    intel = ath9k_known(pdev.vendor, pdev.device) == 3;
                    pdev.membase = pci_bar_map(0x80000000u | b << 16 | pdev.devfn << 8, 0x10);   /* (4.7) и выше 4 ГБ */
                    if (!pdev.membase) { ath_dbg("ath9k: cannot reach the registers"); return 0; }
                    for (int k = 0; k < ath_pci_driver.id_count; k++) if (ath_pci_id_table[k].device == pdev.device) pdev.id = &ath_pci_id_table[k];
                    return 1;
                }
                if (!f && !(ath_pci_rd(&pdev, 0x0C) & 0x800000)) break;
            }
    return 0;
}
#include "../ath/athpci.inc"

/* op 0 включить (buf — struct wradio **), 1 что с картой, 7 включить заново, 8 сколько кадров слышно */
int ath9_api(int op, int n, char *buf)
{
    op &= 0xFF;                                      /* без отметки DEEP (wifi.c) */
    (void)n;
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up) {
            static int tried;
            if (tried >= 4) return -1;
            if (tried++) { pool_at = 0; memset(iob_used, 0, sizeof(iob_used)); rxq_h = rxq_t = 0; }
            if (!find_card()) { ath_dbg("no card"); return -1; }
            ath_dbg("card %04x:%04x at %02x:%02x, registers %08lx", pdev.vendor, pdev.device, pdev.bus, pdev.devfn >> 3, pdev.membase);
            wake_card();
            ath_pci_wr(&pdev, 4, (ath_pci_rd(&pdev, 4) & 0xFFFF) | 0x407);   /* порты, память, DMA; прерывания не нужны: опрашиваем сами */
            if (intel) {
                if (!iwm_card(&pdev, &radio, rname, sizeof(rname))) { ath_dbg("the Intel card did not start"); return -1; }
                ath_dbg("%s on, MAC %02x:%02x:%02x:%02x:%02x:%02x", rname, radio.mac[0], radio.mac[1], radio.mac[2], radio.mac[3], radio.mac[4], radio.mac[5]);
                up = 1;
                *(struct wradio **)buf = &radio;
                return 1;
            }
            int rc = rtl ? rtl818x_probe(&pdev) : ath_pci_driver.probe(&pdev);
            if (rc) { ath_dbg("probe failed (%d)", rc); return -1; }
            dev = pci_get_drvdata(&pdev);
            dev->crypto = &no_crypto;
            dev->channel = 0;
            if (!dev->nr_channels || dev->channels[0].band != NET80211_BAND_2GHZ) { ath_dbg("no 2.4 GHz radio"); return -1; }
            rc = dev->op->open(dev);
            if (rc) { ath_dbg("start failed (%d)", rc); return -1; }
            dev->op->config(dev, NET80211_CFG_CHANNEL);
            memcpy(radio.mac, dev->netdev->ll_addr, 6);
            if (rtl) {                               /* скорость 1 Мбит/с и короткие паузы (b/g) */
                dev->rate = dev->rtscts_rate = 0;
                dev->op->config(dev, NET80211_CFG_RATE);
            } else { char hw[40]; ath9k_hw_name(((struct ath_softc *)dev->priv)->sc_ah, hw, sizeof(hw)); ath_dbg("%s", hw); }
            snprintf(rname, sizeof(rname), "%s (%04x:%04x)", rtl ? "Realtek RTL818x" : pdev.id ? pdev.id->name : "Atheros", pdev.vendor, pdev.device);
            ath_dbg("on, MAC %02x:%02x:%02x:%02x:%02x:%02x, %d channels",
                    radio.mac[0], radio.mac[1], radio.mac[2], radio.mac[3], radio.mac[4], radio.mac[5], dev->nr_channels);
            up = 1;
        }
        *(struct wradio **)buf = &radio;
        return 1;
    }
    if (op == 11) { iwm_give(n); return 1; }         /* wlan.c: прошивка лежит в WFW_BUF */
    if (intel && up && (op == 7 || op == 8)) return iwm_op(op, (u32 *)buf);
    if (op == 7) {
        if (!up) return -1;
        wake_card();
        dev->op->close(dev);
        sleep_ms(50);
        int rc = dev->op->open(dev);
        dev->op->config(dev, NET80211_CFG_CHANNEL);
        ath_dbg("heard nothing, restarted the card (%d)", rc);
        return rc ? -1 : 1;
    }
    if (op == 8) { u32 *o = (u32 *)buf; o[0] = n_rx; o[1] = ath9_crc; o[2] = ath9_phy; o[3] = n_tx; return up; }
    if (op == 1) {
        kprintf("Wi-Fi driver (experimental): %s; frames in %u (errors %u), out %u (errors %u)\n", up ? rname : "off", n_rx, n_rxerr, n_tx, n_txerr);
        if (intel) iwm_op(1, 0);
        else kprintf("Broken frames %u, noise %u (both 0 and in 0 - the radio is off)\n", ath9_crc, ath9_phy);
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used))
const struct ext_header ath9_header = {
    ATH9_MAGIC, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (const struct ext_api *)(void *)ath9_api,
};
