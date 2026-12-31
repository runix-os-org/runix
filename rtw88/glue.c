/* ============================================================
   glue.c — (4.7) Wi-Fi Realtek 802.11ac (rtw88) для Runix: модуль /sys/rtw88.bin.
   Драйвер — rtw88 из Linux (Realtek, GPL-2.0 или BSD-3-Clause), почти без правок;
   вместо ядра Linux — shim.h и mac.inc. Здесь: память, буферы, отложенная работа,
   поиск карты и "радио" для wlan.c. Карты: RTL8822CE, RTL8822BE, RTL8821CE, RTL8723DE.
   Скорости b/g, 2,4 ГГц. На настоящей карте не проверено (в QEMU таких карт нет).
   ============================================================ */
#include "main.h"
#include "pci.h"
#include "reg.h"
#include "tx.h"
#include "rx.h"
#include "fw.h"
#include "ps.h"
#include "mac.h"
#include "coex.h"
#include "phy.h"
extern const struct rtw_chip_info rtw8822c_hw_spec, rtw8822b_hw_spec, rtw8821c_hw_spec, rtw8723d_hw_spec;

/* ---- ядро Runix ---- */
#ifndef RTW_SIM
#define BASE 0xA000000ul                              /* ATH9_BASE; модуль до 1 МБ (RTW88_MAX), дальше память */
#else
#define BASE 0xA000000ul
#endif
#define POOL (BASE + 0x100000)
#define POOL_END (BASE + 0x390000)
#define WFW_BUF (BASE + 0x390000)
struct wradio { const char *name; u8 mac[6]; int (*tx)(const u8 *f, int len); int (*rx)(u8 *f, int max, int *rssi); void (*channel)(int ch); };
extern void klog(const char *s); extern void kprintf(const char *f, ...); extern void sleep_ms(u32 ms); extern u32 timer_ticks(void); extern u32 pci_bar_map(u32 pa, int r);
extern int rx_unpack(const u8 *in, int n, u8 *out, u32 max);
struct pdev { u8 bus, fn; };
static struct pdev card; static struct pci_dev pdev; static unsigned long bar2;
#ifndef RTW_SIM
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(p)); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
void udelay(unsigned long us) { if (us >= 20000) { sleep_ms((u32)us / 1000); return; } while (us--) inb(0x80); }   /* ~1 мкс */
#else
void outl(u16 p, u32 v); u32 inl(u16 p);
#endif
void rtw_msleep(u32 ms) { if (ms >= 20) sleep_ms(ms); else udelay(ms * 1000ul); }
unsigned long rtw_jiffies(void) { return timer_ticks(); }
static u32 cfg_rd(struct pdev *p, int r) { outl(0xCF8, 0x80000000u | p->bus << 16 | p->fn << 8 | (r & 0xFC)); return inl(0xCFC); }
static void cfg_wr(struct pdev *p, int r, u32 v) { outl(0xCF8, 0x80000000u | p->bus << 16 | p->fn << 8 | (r & 0xFC)); outl(0xCFC, v); }
static int cfg_cap(struct pdev *p, int cap)
{
    if (!(cfg_rd(p, 4) >> 16 & 0x10)) return 0;
    int at = cfg_rd(p, 0x34) & 0xFC;
    for (int n = 0; at && n < 48; n++) { u32 v = cfg_rd(p, at); if ((int)(v & 0xFF) == cap) return at; at = (v >> 8) & 0xFC; }
    return 0;
}
int pcie_capability_read_word(struct pci_dev *p, int r, u16 *v) { int c = cfg_cap(&card, 0x10); *v = c ? cfg_rd(&card, c + r) >> ((r & 2) * 8) : 0; return 0; }
void *rtw_bar(struct pci_dev *p, int n) { return (void *)bar2; }

/* ---- журнал ---- */
#define DLOG 20
static char dlog[DLOG][110]; static int dlog_n;
static void fmt_v(char *o, int size, const char *f, __builtin_va_list ap)
{
    int n = 0;
#define PUT(c) do { if (n < size - 1) o[n++] = (c); } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int zero = 0, w = 0, lng = 0; char t[24]; int k = 0; u64 v = 0; int neg = 0; u32 base = 10, rem;
        for (; *f == '#' || *f == '0' || *f == '-' || *f == '+'; f++) if (*f == '0') zero = 1;
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        if (*f == '.') { f++; w = 0; zero = 1; while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0'; }
        while (*f == 'l' || *f == 'z' || *f == 'h') { if (*f != 'h') lng++; f++; }
        if (*f == 's') { const char *s = __builtin_va_arg(ap, const char *); if (!s) s = "(null)"; while (*s) PUT(*s++); continue; }
        if (*f == 'c') { PUT((char)__builtin_va_arg(ap, int)); continue; }
        if (*f == 'p' && f[1] == 'M') { const u8 *m = __builtin_va_arg(ap, const u8 *); f++; for (int i = 0; i < 6; i++) { PUT("0123456789abcdef"[m[i] >> 4]); PUT("0123456789abcdef"[m[i] & 15]); if (i < 5) PUT(':'); } continue; }
        if (*f == 'd' || *f == 'i') { s64 x = lng > 1 ? __builtin_va_arg(ap, s64) : lng ? __builtin_va_arg(ap, long) : __builtin_va_arg(ap, int); if (x < 0) { neg = 1; v = -x; } else v = x; }
        else if (*f == 'u' || *f == 'x' || *f == 'X') { v = lng > 1 ? __builtin_va_arg(ap, u64) : lng ? __builtin_va_arg(ap, unsigned long) : __builtin_va_arg(ap, u32); if (*f != 'u') base = 16; }
        else { PUT('%'); if (*f != '%') PUT(*f); continue; }
        do { v = rtw_div64(v, base, &rem); t[k++] = "0123456789abcdef"[rem]; } while (v && k < 22);
        if (neg) PUT('-');
        while (k < w--) PUT(zero ? '0' : ' ');
        while (k) PUT(t[--k]);
    }
    o[n] = 0;
#undef PUT
}
int snprintf(char *o, int size, const char *f, ...) { __builtin_va_list ap; __builtin_va_start(ap, f); fmt_v(o, size, f, ap); __builtin_va_end(ap); int n = 0; while (o[n]) n++; return n; }
void rtw_log(const char *f, ...)
{
    char b[160]; __builtin_va_list ap; __builtin_va_start(ap, f); memcpy(b, "rtw88: ", 7); fmt_v(b + 7, sizeof(b) - 7, f, ap); __builtin_va_end(ap);
    int n = 0; while (b[n]) n++;
    while (n && b[n - 1] == '\n') b[--n] = 0;
    if (dlog_n < 200) klog(b);                          /* не засыпать общий журнал одним и тем же */
    b[109] = 0; memcpy(dlog[dlog_n++ % DLOG], b, 110);
}
u64 rtw_div64(u64 a, u32 b, u32 *rem)
{
    u64 q = 0, r = 0;
    for (int i = 63; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= 1ull << i; } }
    if (rem) *rem = (u32)r;
    return q;
}

/* ---- память: список кусков подряд; free настоящий (драйвер всё время берёт и отдаёт) ---- */
struct mem { u32 size, used; u32 pad[2]; };            /* size — вместе с заголовком, кратно 16 */
static void mem_init(void) { struct mem *m = (void *)POOL; m->size = POOL_END - POOL; m->used = 0; }
static void *mem_get(u32 n, u32 al)
{
    u32 need = ((n + 15) & ~15u) + sizeof(struct mem) + (al > 16 ? al : 0);
    for (unsigned long a = POOL; a < POOL_END; ) {
        struct mem *m = (void *)a;
        while (!m->used && a + m->size < POOL_END && !((struct mem *)(a + m->size))->used) m->size += ((struct mem *)(a + m->size))->size;
        if (!m->used && m->size >= need) {
            if (m->size - need >= 64) { struct mem *r = (void *)(a + need); r->size = m->size - need; r->used = 0; m->size = need; }
            m->used = 1;
            unsigned long p = a + sizeof(struct mem);
            if (al > 16) p = (p + al - 1) & ~(unsigned long)(al - 1);
            ((u32 *)p)[-1] = (u32)(p - a);              /* где заголовок */
            memset((void *)p, 0, n);
            return (void *)p;
        }
        a += m->size;
    }
    rtw_log("out of memory (%u bytes)", n);
#ifdef RTW_SIM
    { u32 c = 0, big = 0, fr = 0; for (unsigned long a = POOL; a < POOL_END; a += ((struct mem *)a)->size) { struct mem *m = (void *)a; if (m->used) { c++; if (m->size > 20000) rtw_log("  big %u", m->size); big += m->size; } else fr += m->size; } rtw_log("  blocks %u, used %u, free %u", c, big, fr); }
#endif
    return 0;
}
void *rtw_alloc(size_t n) { return mem_get(n, 16); }
void rtw_free(const void *p) { if (p && (unsigned long)p >= POOL && (unsigned long)p < POOL_END) ((struct mem *)((unsigned long)p - ((const u32 *)p)[-1]))->used = 0; }
void *rtw_dma_alloc(size_t n, dma_addr_t *a) { void *p = mem_get(n, 4096); *a = (u32)(unsigned long)p; return p; }
struct sk_buff *rtw_skb(u32 n)
{
    struct sk_buff *s = mem_get(sizeof(*s) + n + 64, 16);
    if (!s) return 0;
    s->head = s->data = (u8 *)(((unsigned long)(s + 1) + 15) & ~15ul); s->size = n;
    return s;
}
void rtw_skb_free(struct sk_buff *s) { rtw_free(s); }

/* ---- отложенная работа ---- */
static struct work_struct *works; static int in_poll, in_work;
int rtw_work_del(struct work_struct *w)
{
    if (!w->on) return 0;
    for (struct work_struct **p = &works; *p; p = &(*p)->next) if (*p == w) { *p = w->next; break; }
    w->on = 0;
    return 1;
}
int rtw_work_add(struct work_struct *w, unsigned long delay)
{
    if (!w->func) return 0;
    int was = w->on;
    if (was) return 0;
    w->on = 1; w->due = jiffies + delay; w->next = works; works = w;
    return !was;
}
void rtw_timer_run(struct work_struct *w) { struct timer_list *t = container_of(w, struct timer_list, work); t->fn(t); }
static void run_works(void)
{
    if (in_work) return;
    in_work = 1;
    for (int k = 0; k < 16; k++) {
        struct work_struct *w = works;
        while (w && time_after(w->due, jiffies)) w = w->next;
        if (!w) break;
        rtw_work_del(w); w->func(w);
    }
    in_work = 0;
}

/* ---- mac80211 ---- */
const struct ieee80211_ops rtw_ops;
struct ieee80211_vif rtw_vif0; struct ieee80211_sta rtw_sta0; int rtw_vif_on, rtw_sta_on;
static struct ieee80211_hw hw0; static struct wiphy wiphy0; static struct ieee80211_txq txq_v, txq_s[IEEE80211_NUM_TIDS + 1];
static struct rtw_dev *dev; static irq_handler_t irq_h, irq_t; static void *irq_d;
static int broken, joined, scan_on, curch; static u32 scan_last, broke_at, n_rx, n_bad, n_drop, n_tx, n_txerr; static u16 seq;
static_assert(sizeof(struct rtw_vif) <= sizeof(rtw_vif0.drv_priv)); static_assert(sizeof(struct rtw_sta_info) <= sizeof(rtw_sta0.drv_priv)); static_assert(sizeof(struct rtw_txq) <= sizeof(txq_v.drv_priv));
struct ieee80211_hw *ieee80211_alloc_hw(size_t n, const struct ieee80211_ops *o)
{
    memset(&hw0, 0, sizeof(hw0)); memset(&wiphy0, 0, sizeof(wiphy0));
    hw0.wiphy = &wiphy0; wiphy0.hw = &hw0; wiphy0.rts_threshold = ~0u;
    hw0.priv = rtw_alloc(n);
    return hw0.priv ? &hw0 : 0;
}
int rtw_irq_set(irq_handler_t h, irq_handler_t t, void *d) { irq_h = h; irq_t = t; irq_d = d; return 0; }
void rtw_restart(void) { if (!broken) { broken = 1; broke_at = jiffies; rtw_log("the firmware stopped, the card will be restarted"); } }
void ieee80211_tx_status_irqsafe(struct ieee80211_hw *h, struct sk_buff *k) { rtw_skb_free(k); }
u32 cfg80211_calculate_bitrate(struct rate_info *r) { return r->legacy; }
#define RXQ 64
static struct sk_buff *rxq[RXQ]; static int rx_h, rx_t;
void ieee80211_rx_napi(struct ieee80211_hw *h, struct ieee80211_sta *s, struct sk_buff *k, struct napi_struct *n)
{
    struct ieee80211_rx_status *st = IEEE80211_SKB_RXCB(k);
    if ((st->flag & (RX_FLAG_FAILED_FCS_CRC | RX_FLAG_NO_PSDU)) || k->len < 28) { n_bad++; rtw_skb_free(k); return; }
    n_rx++;
    if ((rx_t + 1) % RXQ == rx_h) { n_drop++; rtw_skb_free(k); return; }
    rxq[rx_t] = k; rx_t = (rx_t + 1) % RXQ;
}
struct sk_buff *rtw_template(int fc, struct ieee80211_vif *v)          /* ответы, которые карта шлёт сама */
{
    struct sk_buff *k = rtw_skb(200);
    if (!k) return 0;
    skb_reserve(k, 64);
    struct ieee80211_hdr_3addr *h = skb_put_zero(k, fc == 0xA4 ? 16 : fc & 0x80 && (fc & 0x0C) == 8 ? 26 : 24);
    int probe = fc == 0x40;
    h->frame_control = fc;
    if (fc == 0xA4) h->duration_id = v->cfg.aid | 0xC000;
    memcpy(h->addr1, probe ? (const u8 *)"\xFF\xFF\xFF\xFF\xFF\xFF" : ((struct rtw_vif *)v->drv_priv)->bssid, 6);
    memcpy(h->addr2, v->addr, 6);
    if (fc != 0xA4) memcpy(h->addr3, h->addr1, 6);
    if (probe) { static const u8 ie[] = { 0, 0, 1, 8, 0x82, 0x84, 0x8B, 0x96, 12, 18, 24, 36 }; skb_put_data(k, ie, sizeof(ie)); }
    if (fc == 0x80 || fc == 0x50) skb_put_zero(k, 12);
    return k;
}
static int fw_len;                                    /* сжатая прошивка в WFW_BUF: op 11 */
int rtw_firmware(const char *name, void (*cb)(const struct firmware *, void *), void *ctx)
{
    static struct firmware f;
    int wow = 0;
    for (const char *p = name; *p; p++) if (p[0] == 'w' && p[1] == 'o' && p[2] == 'w') wow = 1;
    if (wow) { static const struct firmware no; cb(&no, ctx); return 0; }          /* сон с Wi-Fi не нужен */
    const u8 *z = (const u8 *)WFW_BUF; u32 raw;
    memcpy(&raw, z + 4, 4);
    if (fw_len < 12 || raw > 0x60000) { rtw_log("no firmware (%s)", name); return -ENOENT; }
    u32 room = ((raw + 15) & ~15u) + 16384;            /* rx_unpack: рабочая память — сразу за данными */
    u8 *d = rtw_alloc(room);
    if (!d || rx_unpack(z, fw_len, d, room) != (int)raw) { rtw_log("the firmware file is broken"); return -EINVAL; }
    f.data = d; f.size = raw;
    cb(&f, ctx);
    return 0;
}
void rtw_poll(void)                                   /* вместо прерываний */
{
    if (in_poll || !irq_t || !dev) return;
    struct rtw_pci *p = (struct rtw_pci *)dev->priv;
    if (!p->running && !p->irq_enabled) return;
    in_poll = 1;
    if (rtw_read32(dev, REG_SYS_CFG1) == 0xFFFFFFFF) { if (!broken) rtw_log("the card is gone"); rtw_restart(); goto out; }
    irq_h(0, irq_d); irq_t(0, irq_d);
    if (p->napi.on && p->napi.enabled) for (int k = 0; k < 4 && p->napi.on; k++) p->napi.poll(&p->napi, 64);
out:
    in_poll = 0;
}
static void tick(void) { rtw_poll(); if (!broken) run_works(); }

/* ---- как mac80211.c: включить, сменить канал, войти в сеть, выйти ---- */
static const struct rtw_vif_port port0 = { .mac_addr = { .addr = 0x0610 }, .bssid = { .addr = 0x0618 }, .net_type = { .addr = 0x0100, .mask = 0x30000 }, .aid = { .addr = 0x06a8, .mask = 0x7ff }, .bcn_ctrl = { .addr = 0x0550, .mask = 0xff } };
#define VIF ((struct rtw_vif *)rtw_vif0.drv_priv)
static void set_edca(void)                            /* паузы перед отправкой, как у всех станций b/g */
{
    static const struct { u32 reg; u8 aifsn, cmin, cmax; u16 txop; } q[4] = { { REG_EDCA_VO_PARAM, 2, 2, 3, 47 }, { REG_EDCA_VI_PARAM, 2, 3, 4, 94 }, { REG_EDCA_BE_PARAM, 3, 4, 10, 0 }, { REG_EDCA_BK_PARAM, 7, 4, 10, 0 } };
    u8 slot = rtw_vif0.bss_conf.use_short_slot ? 9 : 20;
    for (int i = 0; i < 4; i++) {
        rtw_write32_mask(dev, q[i].reg, BIT_MASK_TXOP_LMT, q[i].txop);
        rtw_write32_mask(dev, q[i].reg, BIT_MASK_CWMAX, q[i].cmax);
        rtw_write32_mask(dev, q[i].reg, BIT_MASK_CWMIN, q[i].cmin);
        rtw_write32_mask(dev, q[i].reg, BIT_MASK_AIFS, q[i].aifsn * slot + 10);
    }
}
static void tune(int ch)
{
    struct ieee80211_supported_band *b = wiphy0.bands[NL80211_BAND_2GHZ];
    if (!b || ch < 1 || ch > b->n_channels) return;
    hw0.conf.chandef.chan = &b->channels[ch - 1]; hw0.conf.chandef.width = NL80211_CHAN_WIDTH_20_NOHT; hw0.conf.chandef.center_freq1 = b->channels[ch - 1].center_freq;
    rtw_vif0.bss_conf.chanreq.oper = hw0.conf.chandef;
    rtw_set_channel(dev);
    curch = ch;
}
static int bring_up(void)
{
    int e = rtw_core_start(dev);
    if (e) return e;
    memset(&rtw_vif0, 0, sizeof(rtw_vif0));
    rtw_vif0.type = NL80211_IFTYPE_STATION; rtw_vif0.txq = &txq_v; txq_v.vif = &rtw_vif0;
    memcpy(rtw_vif0.addr, dev->efuse.addr, 6);
    rtw_vif0.bss_conf.bssid = VIF->bssid; rtw_vif0.bss_conf.addr = rtw_vif0.addr; rtw_vif0.bss_conf.beacon_int = 100; rtw_vif0.bss_conf.dtim_period = 1; rtw_vif0.bss_conf.basic_rates = 0xF;
    rtw_txq_init(dev, &txq_v);
    INIT_LIST_HEAD(&VIF->rsvd_page_list); VIF->rsvd_page_inited = true;
    memset(dev->mac_id_map, 0, sizeof(dev->mac_id_map)); memset(dev->hw_port, 0, sizeof(dev->hw_port));
    VIF->mac_id = rtw_acquire_macid(dev); set_bit(0, dev->hw_port);
    VIF->port = 0; VIF->conf = &port0;
    rtw_add_rsvd_page_sta(dev, VIF);
    memcpy(VIF->mac_addr, rtw_vif0.addr, 6);
    VIF->net_type = RTW_NET_NO_LINK; VIF->bcn_ctrl = BIT_EN_BCN_FUNCTION;
    rtw_vif_on = 1; rtw_sta_on = joined = scan_on = 0;
    rtw_vif_port_config(dev, VIF, PORT_SET_MAC_ADDR | PORT_SET_NET_TYPE | PORT_SET_BCN_CTRL);
    dev->hal.rcr &= ~(BIT_CBSSID_BCN | BIT_CBSSID_DATA);  /* слышать маяки всех сетей */
    rtw_write32(dev, REG_RCR, dev->hal.rcr);
    set_edca();
    tune(curch ? curch : 1);
    return 0;
}
static void leave(void)
{
    if (joined) {
        rtw_vif0.cfg.assoc = false; VIF->aid = 0; VIF->net_type = RTW_NET_NO_LINK;
        rtw_coex_connect_notify(dev, COEX_ASSOCIATE_FINISH);
        rtw_coex_media_status_notify(dev, false);
    }
    joined = 0;
    if (rtw_sta_on) { rtw_sta_remove(dev, &rtw_sta0, true); rtw_sta_on = 0; }
    eth_zero_addr(VIF->bssid);
    rtw_vif_port_config(dev, VIF, PORT_SET_NET_TYPE | PORT_SET_AID | PORT_SET_BSSID);
}
static void scan_end(void) { if (scan_on) { scan_on = 0; rtw_core_scan_complete(dev, &rtw_vif0, false); } }
static void begin(const u8 *bssid)                    /* перед знакомством с точкой */
{
    scan_end(); leave();
    memset(&rtw_sta0, 0, sizeof(rtw_sta0));
    memcpy(rtw_sta0.addr, bssid, 6);
    rtw_sta0.deflink.supp_rates[NL80211_BAND_2GHZ] = 0xFFF; rtw_sta0.deflink.rx_nss = 1;
    for (int i = 0; i <= IEEE80211_NUM_TIDS; i++) { memset(&txq_s[i], 0, sizeof(txq_s[i])); txq_s[i].vif = &rtw_vif0; txq_s[i].sta = &rtw_sta0; txq_s[i].tid = i; txq_s[i].ac = IEEE80211_AC_BE; rtw_sta0.txq[i] = &txq_s[i]; }
    memcpy(VIF->bssid, bssid, 6);
    rtw_vif_port_config(dev, VIF, PORT_SET_BSSID);
    rtw_coex_connect_notify(dev, COEX_ASSOCIATE_START);
    rtw_chip_prepare_tx(dev);                         /* настройка передатчика под канал */
    rtw_sta_on = !rtw_sta_add(dev, &rtw_sta0, &rtw_vif0);
}
static void entered(int aid, int cap)                 /* точка приняла */
{
    rtw_vif0.cfg.assoc = true; rtw_vif0.cfg.aid = aid; rtw_vif0.bss_conf.use_short_slot = !!(cap & 0x400);
    VIF->aid = aid; VIF->net_type = RTW_NET_MGD_LINKED; joined = 1;
    rtw_coex_connect_notify(dev, COEX_ASSOCIATE_FINISH);
    rtw_vif_port_config(dev, VIF, PORT_SET_NET_TYPE | PORT_SET_AID);
    rtw_fw_download_rsvd_page(dev); rtw_send_rsvd_page_h2c(dev);
    rtw_fw_default_port(dev, VIF);
    rtw_coex_media_status_notify(dev, true);
    if (rtw_sta_on) rtw_update_sta_info(dev, (struct rtw_sta_info *)rtw_sta0.drv_priv, true);
    set_edca();
}
static int again(void)                                /* карта упала — включить заново, не чаще раза в 3 с */
{
    if (!broken) return 1;
    if (jiffies - broke_at < 300 && broken > 1) return 0;
    broken = 2; broke_at = jiffies;
    rtw_log("starting the card again");
    while (rx_h != rx_t) { rtw_skb_free(rxq[rx_h]); rx_h = (rx_h + 1) % RXQ; }
    if (rtw_vif_on) { rtw_remove_rsvd_page(dev, VIF); rtw_vif_on = 0; }
    if (rtw_sta_on) { rtw_sta_on = 0; dev->sta_cnt = 0; }
    clear_bit(RTW_FLAG_RESTARTING, dev->flags);
    rtw_core_stop(dev);
    while (works) rtw_work_del(works);
    if (bring_up()) return 0;
    broken = 0;
    return 1;
}
static int r_tx(const u8 *f, int len)
{
    int fc = f[0];
    if (len < 24 || len > 2304 || !again()) { n_txerr++; return 0; }
    tick();
    if (fc == 0x40) { if (!scan_on) { leave(); scan_on = 1; rtw_core_scan_start(dev, VIF, rtw_vif0.addr, false); } scan_last = jiffies; }
    if (fc == 0xB0) begin(f + 4);
    struct sk_buff *k = rtw_skb(len + 128);
    if (!k) { n_txerr++; return 0; }
    skb_reserve(k, 96); skb_put_data(k, f, len);
    struct ieee80211_hdr *h = (void *)k->data;
    h->seq_ctrl = seq << 4; seq = (seq + 1) & 0xFFF;
    skb_set_queue_mapping(k, (fc & 0x0C) == 8 ? IEEE80211_AC_BE : IEEE80211_AC_VO);
    struct ieee80211_tx_info *i = IEEE80211_SKB_CB(k);
    i->control.vif = &rtw_vif0;
    if (f[4] & 1) i->flags |= IEEE80211_TX_CTL_NO_ACK;
    struct ieee80211_tx_control c = { rtw_sta_on ? &rtw_sta0 : 0 };
    struct rtw_pci_tx_ring *q = &((struct rtw_pci *)dev->priv)->tx_rings[rtw_tx_queue_mapping(k)];
    for (int w = 0; w < 50 && !avail_desc(q->r.wp, q->r.rp, q->r.len); w++) { rtw_poll(); udelay(1000); }
    if (!avail_desc(q->r.wp, q->r.rp, q->r.len)) { rtw_skb_free(k); n_txerr++; rtw_restart(); return 0; }
    rtw_tx(dev, &c, k);
    n_tx++;
    if (fc == 0xC0 || fc == 0xA0) { for (int w = 0; w < 10; w++) { rtw_poll(); udelay(2000); } leave(); }
    return 1;
}
static int r_rx(u8 *f, int max, int *rssi)
{
    if (!broken) tick();
    if (scan_on && jiffies - scan_last > 100) scan_end();
    if (rx_h == rx_t) return 0;
    struct sk_buff *k = rxq[rx_h]; rx_h = (rx_h + 1) % RXQ;
    int n = k->len - 4, sig = IEEE80211_SKB_RXCB(k)->signal;                    /* без FCS */
    if (n > max) n = max;
    memcpy(f, k->data, n);
    rtw_skb_free(k);
    if (rssi) *rssi = sig;
    if ((f[0] == 0x10 || f[0] == 0x30) && n >= 30 && rtw_sta_on && !memcmp(f + 10, rtw_sta0.addr, 6) && !f[26] && !f[27]) entered((f[28] | f[29] << 8) & 0x3FFF, f[24] | f[25] << 8);
    if ((f[0] == 0xC0 || f[0] == 0xA0) && joined && !memcmp(f + 10, rtw_sta0.addr, 6) && !memcmp(f + 4, rtw_vif0.addr, 6)) leave();
    return n;
}
static void r_channel(int ch)
{
    if (broken || ch == curch) return;
    tick(); tune(ch);
    while (rx_h != rx_t) { rtw_skb_free(rxq[rx_h]); rx_h = (rx_h + 1) % RXQ; }
}
static char rname[48];
static struct wradio radio = { rname, { 0 }, r_tx, r_rx, r_channel };

/* ---- поиск карты ---- */
static const struct { u16 id; const char *name; const struct rtw_chip_info *chip; } ids[] = {
    { 0xC822, "RTL8822CE", &rtw8822c_hw_spec }, { 0xC82F, "RTL8822CE", &rtw8822c_hw_spec }, { 0xB822, "RTL8822BE", &rtw8822b_hw_spec },
    { 0xC821, "RTL8821CE", &rtw8821c_hw_spec }, { 0xD723, "RTL8723DE", &rtw8723d_hw_spec },
};
static int find_card(void)
{
    for (int b = 0; b < 256; b++) for (int fn = 0; fn < 256; fn++) {
        struct pdev p = { b, fn }; u32 v = cfg_rd(&p, 0);
        if ((v & 0xFFFF) == 0x10EC) for (int i = 0; i < ARRAY_SIZE(ids); i++) if (ids[i].id == v >> 16) { card = p; return i; }
        if (!(fn & 7) && ((v & 0xFFFF) == 0xFFFF || !v || !(cfg_rd(&p, 0x0C) & 0x800000))) fn += 7;
    }
    return -1;
}
static void no_aspm(struct pdev *p) { int c = cfg_cap(p, 0x10); if (c) { u32 v = cfg_rd(p, c + 0x10); if (v & 3) cfg_wr(p, c + 0x10, v & 0xFFFF & ~3u); } }
static void wake(void)
{
    int c = cfg_cap(&card, 1);
    if (c) { u32 v = cfg_rd(&card, c + 4); if (v & 3) { cfg_wr(&card, c + 4, v & 0x7FFC); sleep_ms(20); } }
    no_aspm(&card);
    for (int b = 0; b < card.bus; b++) for (int fn = 0; fn < 256; fn++) {
        struct pdev p = { b, fn }; u32 v = cfg_rd(&p, 0);
        if ((v & 0xFFFF) != 0xFFFF && v && (cfg_rd(&p, 0x0C) >> 16 & 0x7F) == 1 && (cfg_rd(&p, 0x18) >> 8 & 0xFF) == card.bus) no_aspm(&p);
        if (!(fn & 7) && ((v & 0xFFFF) == 0xFFFF || !v || !(cfg_rd(&p, 0x0C) & 0x800000))) fn += 7;
    }
    cfg_wr(&card, 4, (cfg_rd(&card, 4) & 0xFFFF) | 0x407);   /* порты, память, DMA; без прерываний */
}

/* op 0 включить (buf — struct wradio **), 1 что с картой, 7 включить заново, 8 сколько кадров слышно, 11 прошивка в WFW_BUF (n байт) */
int rtw88_api(int op, int n, char *buf)
{
    static int up, tried;
    op &= 0xFF;
    if (op == 11) { fw_len = n; return 1; }
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up) {
            if (tried++ >= 4) return -1;
            int i = find_card();
            if (i < 0) { rtw_log("no card"); return -1; }
            #ifdef RTW_SIM
bar2 = cfg_rd(&card, 0x18) & ~0xFu;
#else
            bar2 = pci_bar_map(0x80000000u | card.bus << 16 | card.fn << 8, 0x18);   /* и выше 4 ГБ */
#endif
            if (!bar2) { rtw_log("cannot reach the registers"); return -1; }
            rtw_log("%s at %x:%x, registers %x", ids[i].name, card.bus, card.fn >> 3, (u32)bar2);
            wake();
            mem_init(); works = 0; irq_t = 0; dev = 0; rtw_vif_on = rtw_sta_on = 0; broken = 0; rx_h = rx_t = 0; in_poll = in_work = 0;
            memset(&pdev, 0, sizeof(pdev));
            pdev.vendor = 0x10EC; pdev.device = ids[i].id; pdev.revision = cfg_rd(&card, 8) & 0xFF;
            struct pci_device_id id = { 0x10EC, ids[i].id, (unsigned long)ids[i].chip };
            int e = rtw_pci_probe(&pdev, &id);
            if (e) { rtw_log("the card did not start (%d)", e); return -1; }
            dev = hw0.priv;
            if ((e = bring_up())) { rtw_log("the radio did not start (%d)", e); return -1; }
            memcpy(radio.mac, rtw_vif0.addr, 6);
            snprintf(rname, sizeof(rname), "Realtek %s", ids[i].name);
            rtw_log("on, MAC %pM, firmware %s", rtw_vif0.addr, wiphy0.fw_version);
            up = 1;
        }
        *(struct wradio **)buf = &radio;
        return 1;
    }
    if (op == 7) { if (!up) return -1; broken = 1; return again() ? 1 : -1; }
    if (op == 8) { u32 *o = (u32 *)buf; o[0] = n_rx; o[1] = n_bad; o[2] = n_drop; o[3] = n_tx; return up; }
    if (op == 1) {
        kprintf("Wi-Fi driver (experimental): %s; frames in %u (broken %u, dropped %u), out %u (errors %u)%s\n", up ? rname : "off", n_rx, n_bad, n_drop, n_tx, n_txerr, broken ? ", STOPPED" : "");
        for (int i = dlog_n > DLOG ? dlog_n - DLOG : 0; i < dlog_n; i++) kprintf("  %s\n", dlog[i % DLOG]);
        return 1;
    }
    return -1;
}
#ifndef RTW_SIM
extern char __ath9_bss_start[], __ath9_bss_end[];
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } rtw88_header = { 0x39544152, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)rtw88_api };
#endif
