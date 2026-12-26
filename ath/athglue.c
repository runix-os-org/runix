/* ============================================================
   athglue.c — (4.4) Wi-Fi Atheros AR5xxx / AR2425 (ath5k) для Runix.
   Сам драйвер — файлы ath5k_*.c из iPXE (почти без правок).
   Здесь: память, PCI, очередь принятых кадров и "радио" для
   wlan.c (сканирование, WPA2 и DHCP живут там).
   Карты: 168C:001C (AR5007EG / AR5006EX, Acer Aspire 5315 и др.),
          168C:0013..001D (AR5212, AR2413, AR5413, AR2417).
   ============================================================ */
#include "ath5k.h"
#include "base.h"

/* ---- память (79 МБ, свободное место после словаря Brotli): модуль до 128 КБ (ATH_BASE),
   за ним структуры драйвера (64 КБ) и буферы кадров (140 КБ; до включения там лежит сжатый файл модуля) ---- */
#define POOL      (ATH_BASE + 0x20000)
#define POOL_END  (ATH_BASE + 0x30000)
#define IOB_MEM   (ATH_BASE + 0x30000)
#define IOB_N     56
#define IOB_SZ    2560                       /* кадр 802.11 (2352) + выравнивание до строки кэша: ath5k_rx_iob_alloc просит до 2559 */
_Static_assert(IOB_SZ >= (IEEE80211_MAX_LEN + 127) / 128 * 128 + 127, "буфер мал для приёма");
_Static_assert(IOB_MEM + IOB_N * IOB_SZ <= 0x5000000, "буферы залезли в память видео");
#define DRV "ath5k"
#include "athcommon.inc"

/* ---- "радио" для wlan.c ---- */
extern struct pci_driver ath5k_pci_driver;
struct wradio {                                      /* как в wlan.c */
    const char *name;
    u8 mac[6];
    int (*tx)(const u8 *f, int len);
    int (*rx)(u8 *f, int max, int *rssi);
    void (*channel)(int ch);
};
static struct pci_device pdev;
static struct net80211_device *dev;
static int up;
static char rname[48];

static int ath_tx(const u8 *f, int len)
{
    if (!up || len < 10 || len > IOB_SZ - 64) return 0;
    struct ath5k_softc *sc = dev->priv;
    u8 fc = f[0];
    /* служебные кадры (fc: тип 0) — 1 Мбит/с; данные — 11 Мбит/с (b и g) */
    sc->hw_rate = (fc & 0x0C) == 0x08 ? ATH5K_RATE_CODE_11M : ATH5K_RATE_CODE_1M;
    sc->hw_rtscts_rate = ATH5K_RATE_CODE_1M;
    /* знакомство / вступление: сказать карте адрес точки (фильтр широковещательных данных) */
    if (fc == 0xB0 || fc == 0x00 || fc == 0x20) {
        memcpy(dev->bssid, f + 4, 6); dev->state = NET80211_ASSOCIATED;
        dev->op->config(dev, NET80211_CFG_ASSOC);
    } else if (fc == 0xC0 || fc == 0xA0) {
        dev->state = 0;
        dev->op->config(dev, NET80211_CFG_ASSOC);
    }
    struct io_buffer *b = alloc_iob(len + 64);
    if (!b) { n_txerr++; return 0; }
    memcpy(iob_put(b, len), f, len);
    if (dev->op->transmit(dev, b)) { free_iob(b); n_txerr++; return 0; }
    n_tx++;
    dev->op->poll(dev);
    return 1;
}
static int ath_rx(u8 *f, int max, int *rssi)
{
    if (!up) return 0;
    dev->op->poll(dev);
    if (rxq_h == rxq_t) return 0;
    struct io_buffer *b = rxq[rxq_h];
    int sig = rxq_sig[rxq_h];
    rxq_h = (rxq_h + 1) % RXQ;
    int n = iob_len(b) - 4;                              /* без FCS */
    if (n > 26 && (*(u8 *)b->data & 0x8C) == 0x88) { memmove((u8 *)b->data + 26, (u8 *)b->data + 28, n - 28 > 0 ? n - 28 : 0); n -= 2; }   /* QoS: карта вставила 2 байта, чтобы данные шли с кратного 4 */
    if (n > max) n = max;
    if (n > 0) memcpy(f, b->data, n);
    free_iob(b);
    if (rssi) *rssi = sig - 95;                          /* дБ над шумом -> примерно дБм */
    return n > 0 ? n : 0;
}
static void ath_channel(int ch)
{
    if (!up) return;
    int f = ch == 14 ? 2484 : 2407 + 5 * ch;
    for (int i = 0; i < dev->nr_channels; i++)
        if (dev->channels[i].center_freq == f) {
            if (dev->channel == i) return;
            dev->channel = i;
            if (dev->op->config(dev, NET80211_CFG_CHANNEL)) ath_dbg("ath5k: channel %d did not switch", ch);
            while (rxq_h != rxq_t) { free_iob(rxq[rxq_h]); rxq_h = (rxq_h + 1) % RXQ; }   /* кадры старого канала — выбросить и вернуть буферы */
            return;
        }
}
static struct wradio radio = { rname, { 0 }, ath_tx, ath_rx, ath_channel };

/* Все карты, которые знает ath5k (список ath5k_nics в ath5k.c: 17 моделей,
   Atheros 5210/5211/5212/2413/5413/2417/2425 и 3Com на чипе Atheros) */
extern struct pci_device_id ath5k_nics[];
extern int ath5k_nics_n;
static int find_card(void)
{
    for (int b = 0; b < 16; b++)
        for (int d = 0; d < 32; d++)
            for (int f = 0; f < 8; f++) {
                pdev.bus = b; pdev.devfn = d << 3 | f;
                u32 v = ath_pci_rd(&pdev, 0);
                if ((v & 0xFFFF) == 0xFFFF || !v) { if (!f) break; continue; }
                for (int k = 0; k < ath5k_nics_n; k++)
                    if ((v & 0xFFFF) == ath5k_nics[k].vendor && (v >> 16) == ath5k_nics[k].device) {
                        pdev.vendor = v & 0xFFFF; pdev.device = v >> 16;
                        u32 bar = ath_pci_rd(&pdev, 0x10);
                        if ((bar & 6) == 4 && ath_pci_rd(&pdev, 0x14)) { ath_dbg("ath5k: registers above 4 GB"); return 0; }
                        pdev.membase = bar & ~0xFul;
                        pdev.id = &ath5k_nics[k];
                        ath_dbg("ath5k: found %s", ath5k_nics[k].name);
                        return 1;
                    }
                if ((v & 0xFFFF) == 0x168C) ath_dbg("ath5k: 168c:%04x is a newer Atheros card (ath9k/ath10k), not supported", v >> 16);
                if (!f && !(ath_pci_rd(&pdev, 0x0C) & 0x800000)) break;   /* не многофункциональное */
            }
    return 0;
}

#include "athpci.inc"

/* op 0: включить, в buf — адрес struct wradio * (0 — нет карты). op 1: что с картой (на экран) */
int aml_bat_m(int *pct, int *charging);     /* aml.c: ACPI */
int aml_poll_m(void);
void aml_cmd_m(char *arg);
int aml_lid_m(void);
int aml_wifi_m(char *msg);
void aml_stack(unsigned long lo);
extern unsigned ath_crc, ath_phy;
static char radio_msg[160];
/* (4.5) На Acer 5315 радио слушается прошивку только в режиме ACPI, а вентилятор — только в режиме BIOS (команда fan bios).
   Поэтому: ненадолго ACPI, включить радио, вернуть вентилятор BIOS. Если и после этого карта глухая (deaf) —
   значит, режим BIOS сам гасит радио: тогда остаёмся в ACPI, а от перегрева бережёт cool_down (thermal.c). */
static int deaf;
static void radio_on(void)
{
    int bios = acpi_mode(-1) == 0;
    radio_msg[0] = 0;
    if (bios) { acpi_mode(1); sleep_ms(200); }
    aml_wifi_m(radio_msg);
    if (bios && !deaf) { sleep_ms(100); acpi_mode(0); }
    ath_dbg("%s%s", radio_msg, !bios ? "" : !deaf ? " [ACPI, then the fan back to the BIOS]" : " [stays in ACPI: the BIOS mode turns the radio off]");
}
int ath_api(int op, int n, char *buf)
{
    (void)n;
    aml_stack((unsigned long)__builtin_frame_address(0) - (op & DEEP ? 0x1D800 : 6144));   /* (4.5) остаток — прерываниям и последнему шагу */
    op &= 0xFF;
    if (op == 2) return aml_bat_m((int *)buf, (int *)buf + 1);   /* (4.4) батарея через ACPI */
    if (op == 3) { *(int *)buf = aml_poll_m(); return 0; }       /* события EC (Fn + яркость) */
    if (op == 4) { aml_cmd_m(buf); return 0; }
    if (op == 9) { radio_on(); return 1; }              /* (4.5) включить радио кнопкой ноутбука — для ath9k */
    if (op == 5) { *(int *)buf = aml_lid_m(); return 0; }   /* (4.4) крышка */                   /* команда acpi */
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up) {
            static int tried;
            if (tried >= 4) return -1;
            if (tried++) { pool_at = 0; memset(iob_used, 0, sizeof(iob_used)); rxq_h = rxq_t = 0; }   /* ещё раз с чистого листа */
            if (!find_card()) { ath_dbg("ath5k: no Atheros card"); return -1; }
            ath_dbg("ath5k: card %04x:%04x at %02x:%02x, registers %08lx", pdev.vendor, pdev.device, pdev.bus, pdev.devfn >> 3, pdev.membase);
            radio_on();
            wake_card();
            int rc = ath5k_pci_driver.probe(&pdev);
            if (rc) { ath_dbg("ath5k: probe failed (%d)", rc); return -1; }
            dev = pci_get_drvdata(&pdev);
            struct ath5k_softc *sc = dev->priv;
            dev->channel = 0;
            rc = dev->op->open(dev);
            if (rc) { ath_dbg("ath5k: start failed (%d)", rc); return -1; }
            dev->op->config(dev, NET80211_CFG_CHANNEL);      /* мощность передачи для первого канала */
            memcpy(radio.mac, dev->netdev->ll_addr, 6);
            ksprintf(rname, "Atheros AR%04x (%04x:%04x)", sc->ah->ah_mac_srev, pdev.vendor, pdev.device);
            ath_dbg("ath5k: on, MAC %02x:%02x:%02x:%02x:%02x:%02x, %d channels",
                    radio.mac[0], radio.mac[1], radio.mac[2], radio.mac[3], radio.mac[4], radio.mac[5], dev->nr_channels);
            up = 1;
        }
        *(struct wradio **)buf = &radio;
        return 1;
    }
    if (op == 7) {                                       /* карта ничего не слышит: радио и карту — включить заново */
        if (!up) return -1;
        deaf++;
        radio_on();
        wake_card();
        dev->op->close(dev);
        sleep_ms(50);
        int rc = dev->op->open(dev);
        dev->op->config(dev, NET80211_CFG_CHANNEL);
        ath_dbg("ath5k: heard nothing, restarted the card (%d)", rc);
        return rc ? -1 : 1;
    }
    if (op == 8) { u32 *o = (u32 *)buf; o[0] = n_rx; o[1] = ath_crc; o[2] = ath_phy; o[3] = n_tx; return up; }   /* слышит ли карта */
    if (op == 1) {
        if (!radio_msg[0]) radio_on();
        kprintf("Atheros: %s; frames in %u (errors %u), out %u (errors %u)\n",
                up ? rname : "off", n_rx, n_rxerr, n_tx, n_txerr);
        kprintf("Broken frames %u, noise %u (both 0 and in 0 - the radio is off)\n", ath_crc, ath_phy);
        kprintf("  %s\n", radio_msg);
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}

/* заголовок модуля /sys/ath.bin (грузит wifi.c: ath_call) */
extern char __ath_bss_start[], __ath_bss_end[];
__attribute__((section(".ext_header"), used))
const struct ext_header ath_header = {
    ATH_MAGIC, BUILD_ID, (unsigned long)__ath_bss_start, (unsigned long)__ath_bss_end, (const struct ext_api *)(void *)ath_api,
};
