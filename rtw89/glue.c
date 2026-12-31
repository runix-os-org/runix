/* ============================================================
   glue.c — (4.7) Wi-Fi 6 Realtek (rtw89) для Runix: модуль /sys/rtw89.bin.
   Драйвер — rtw89 из Linux (Realtek, GPL-2.0 или BSD-3-Clause), почти без правок;
   вместо ядра Linux — shim.h, mac.inc, ax.inc, caps.inc. Здесь: память, буферы, отложенная работа,
   поиск карты и "радио" для wlan.c. Карты: RTL8851BE, RTL8852AE, RTL8852BE, RTL8852CE.
   Скорости b/g, 2,4 ГГц. На настоящей карте не проверено (в QEMU таких карт нет).
   ============================================================ */
#include "core.h"
#include "acpi.h"
#include "pci.h"
#include "reg.h"
#include "mac.h"
#include "phy.h"
#include "fw.h"
#include "ps.h"

/* ---- ядро Runix ---- */
#ifndef RTW_SIM
#define BASE 0xB000000ul                              /* RTW89_BASE; модуль до 3 МБ (RTW89_MAX), дальше память */
#else
#define BASE 0xB000000ul
#endif
#define POOL (BASE + 0x300000)
#define POOL_END (BASE + 0xC00000)
#define WFW_BUF 0xA390000ul                           /* runix.h: сюда ядро кладёт сжатую прошивку */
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

int rtw_cfg_read(int r, int n) { u32 v = cfg_rd(&card, r) >> ((r & 3) * 8); return n == 1 ? v & 0xFF : v; }
void rtw_cfg_write(int r, u32 v, int n) { u32 o = cfg_rd(&card, r); int s = (r & 3) * 8; if ((r & 0xFC) == 4) o &= 0xFFFF; cfg_wr(&card, r, n == 1 ? (o & ~(0xFFu << s)) | (v & 0xFF) << s : v); }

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
        if (*f == 'p' && f[1] == 'h') { const u8 *m = __builtin_va_arg(ap, const u8 *); f++; for (int i = 0; i < (w ? w : 4); i++) { PUT("0123456789abcdef"[m[i] >> 4]); PUT("0123456789abcdef"[m[i] & 15]); } continue; }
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
    char b[160]; __builtin_va_list ap; __builtin_va_start(ap, f); memcpy(b, "rtw89: ", 7); fmt_v(b + 7, sizeof(b) - 7, f, ap); __builtin_va_end(ap);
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

#ifndef __x86_64__                                    /* то, что 32-битный компилятор берёт из своей библиотеки */
u64 __udivdi3(u64 a, u64 b)
{
    u64 q = 0, r = 0; u32 m;
    if (!(b >> 32)) { if (!b) return 0; return rtw_div64(a, b, &m); }
    for (int i = 63; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= 1ull << i; } }
    return q;
}
u64 __umoddi3(u64 a, u64 b) { return b ? a - __udivdi3(a, b) * b : 0; }
s64 __divdi3(s64 a, s64 b) { u64 q = __udivdi3(a < 0 ? -a : a, b < 0 ? -b : b); return (a < 0) != (b < 0) ? -(s64)q : (s64)q; }
s64 __moddi3(s64 a, s64 b) { return a - __divdi3(a, b) * b; }
int __popcountsi2(u32 v) { int n = 0; for (; v; v &= v - 1) n++; return n; }
int __popcountdi2(u64 v) { return __popcountsi2(v) + __popcountsi2(v >> 32); }
int __ffsdi2(u64 v) { u32 l = v, h = v >> 32; return l ? __builtin_ctz(l) + 1 : h ? __builtin_ctz(h) + 33 : 0; }
#endif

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
    for (int k = 0; k < 32; k++) {
        struct work_struct *w = works;
        while (w && time_after(w->due, jiffies)) w = w->next;
        if (!w) break;
        rtw_work_del(w); w->func(w);
    }
    in_work = 0;
}

void rtw_wiphy_run(struct work_struct *w) { struct wiphy_work *x = container_of(w, struct wiphy_work, w); x->fn(0, x); }

/* ---- mac80211 ---- */
struct ieee80211_vif rtw_vif0; struct ieee80211_sta rtw_sta0; int rtw_vif_on, rtw_sta_on;
static struct ieee80211_hw hw0; static struct wiphy wiphy0; static struct ieee80211_txq txq_v, txq_s[IEEE80211_NUM_TIDS + 1];
static struct rtw89_dev *dev; static irq_handler_t irq_h, irq_t; static void *irq_d;
static int broken, joined, scan_on, curch; static u32 scan_last, broke_at, n_rx, n_bad, n_drop, n_tx, n_txerr; static u16 seq;
static_assert(sizeof(struct rtw89_vif) + sizeof(struct rtw89_vif_link) * 2 <= sizeof(rtw_vif0.drv_priv)); static_assert(sizeof(struct rtw89_sta) + sizeof(struct rtw89_sta_link) * 2 <= sizeof(rtw_sta0.drv_priv)); static_assert(sizeof(struct rtw89_txq) <= sizeof(txq_v.drv_priv));
static_assert(sizeof(struct ieee80211_tx_info) <= 320); static_assert(sizeof(struct ieee80211_rx_status) <= 320); static_assert(sizeof(struct rtw89_tx_skb_data) <= sizeof(((struct ieee80211_tx_info *)0)->status.status_driver_data)); static_assert(sizeof(struct rtw89_pci_tx_data) <= 32);
struct ieee80211_hw *ieee80211_alloc_hw(size_t n, const struct ieee80211_ops *o)
{
    memset(&hw0, 0, sizeof(hw0)); memset(&wiphy0, 0, sizeof(wiphy0));
    hw0.wiphy = &wiphy0; wiphy0.hw = &hw0; wiphy0.rts_threshold = ~0u; hw0.queues = 4;
    hw0.priv = rtw_alloc(n);
    return hw0.priv ? &hw0 : 0;
}
int rtw_irq_set(irq_handler_t h, irq_handler_t t, void *d) { irq_h = h; irq_t = t; irq_d = d; return 0; }
void rtw_restart(void) { if (!broken) { broken = 1; broke_at = jiffies; rtw_log("the firmware stopped, the card will be restarted"); } }
void ieee80211_tx_status_irqsafe(struct ieee80211_hw *h, struct sk_buff *k) { rtw_skb_free(k); }
void ieee80211_schedule_txq(struct ieee80211_hw *h, struct ieee80211_txq *q) { }
void ieee80211_stop_tx_ba_cb_irqsafe(struct ieee80211_vif *v, const u8 *a, u16 tid) { }
u32 cfg80211_calculate_bitrate(struct rate_info *r) { return r->legacy; }
/* таблиц ACPI с пределами мощности не читаем: работают пределы из самой прошивки */
int rtw89_acpi_evaluate_dsm(struct rtw89_dev *d, enum rtw89_acpi_dsm_func f, struct rtw89_acpi_dsm_result *r) { return -ENOENT; }
int rtw89_acpi_evaluate_rtag(struct rtw89_dev *d, struct rtw89_acpi_rtag_result *r) { return -ENOENT; }
int rtw89_acpi_evaluate_sar(struct rtw89_dev *d, struct rtw89_sar_cfg_acpi *c) { return -ENOENT; }
int rtw89_acpi_evaluate_dynamic_sar_indicator(struct rtw89_dev *d, struct rtw89_sar_cfg_acpi *c, bool *x) { return -ENOENT; }
enum rtw89_acpi_sar_subband rtw89_acpi_sar_get_subband(struct rtw89_dev *d, u32 f) { return 0; }
enum rtw89_band rtw89_acpi_sar_subband_to_band(struct rtw89_dev *d, enum rtw89_acpi_sar_subband s) { return RTW89_BAND_2G; }
int rtw89_phy_bb_wrap_dtp_en(struct rtw89_dev *d, enum rtw89_phy_idx p, bool e) { return 0; }          /* это для Wi-Fi 7 */
void rtw89_phy_bb_wrap_dtp_set_pwr_ctrl(struct rtw89_dev *d, u8 m, bool e, s8 p) { }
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
    memcpy(h->addr1, probe ? (const u8 *)"\xFF\xFF\xFF\xFF\xFF\xFF" : v->bss_conf.bssid, 6);
    memcpy(h->addr2, v->addr, 6);
    if (fc != 0xA4) memcpy(h->addr3, h->addr1, 6);
    if (probe) { static const u8 ie[] = { 0, 0, 1, 8, 0x82, 0x84, 0x8B, 0x96, 12, 18, 24, 36 }; skb_put_data(k, ie, sizeof(ie)); }
    if (fc == 0x80 || fc == 0x50) skb_put_zero(k, 12);
    return k;
}
static int fw_len; static const char *fw_name; static struct firmware fw_f; static struct rtw89_driver_info drv0;       /* сжатая прошивка в WFW_BUF: op 11 */
int rtw_request_fw(const struct firmware **f, const char *name)       /* драйвер перебирает версии: отвечаем только на ту, что у нас есть */
{
    int i = 0;
    *f = 0;
    while (name[i] && name[i] == fw_name[i]) i++;
    if (name[i] || fw_name[i]) { rtw_log("no %s, only %s", name, fw_name); return -ENOENT; }
    if (!fw_f.data) {
        const u8 *z = (const u8 *)WFW_BUF; u32 raw;
        memcpy(&raw, z + 4, 4);
        if (fw_len < 16 || raw > 0x400000) { rtw_log("no firmware (%s)", name); return -ENOENT; }
        u32 room = ((raw + 15) & ~15u) + 16384;        /* rx_unpack: рабочая память — сразу за данными */
        u8 *d = rtw_alloc(room);
        if (!d || rx_unpack(z, fw_len, d, room) != (int)raw) { rtw_log("the firmware file is broken"); return -EINVAL; }
        fw_f.data = d; fw_f.size = raw;
    }
    *f = &fw_f;
    return 0;
}
void rtw_poll(void)                                   /* вместо прерываний */
{
    if (in_poll || !irq_t || !dev) return;
    struct rtw89_pci *p = (struct rtw89_pci *)dev->priv;
    if (!p->running) return;
    in_poll = 1;
    if (rtw89_read32(dev, R_AX_SYS_CFG1) == 0xFFFFFFFF) { if (!broken) rtw_log("the card is gone"); rtw_restart(); goto out; }
    irq_h(0, irq_d); irq_t(0, irq_d);
    if (dev->napi.enabled) for (int k = 0; k < 4; k++) { dev->napi.on = 1; if (dev->napi.poll(&dev->napi, 64) < 64) break; }
out:
    in_poll = 0;
}
static void tick(void) { rtw_poll(); if (!broken) run_works(); }

/* ---- то, что в Linux делает mac80211: зовём входы драйвера (mac80211.c) в том же порядке ---- */
#define OPS dev->ops
#define BSS rtw_vif0.bss_conf
static u8 bss_id[6];
static void set_edca(void)                            /* паузы перед отправкой, как у всех станций b/g */
{
    static const struct { u8 aifsn; u16 cmin, cmax, txop; } q[4] = { { 2, 7, 15, 47 }, { 2, 15, 31, 94 }, { 3, 31, 1023, 0 }, { 7, 31, 1023, 0 } };
    for (int i = 0; i < 4; i++) { struct ieee80211_tx_queue_params p = { .txop = q[i].txop, .cw_min = q[i].cmin, .cw_max = q[i].cmax, .aifs = q[i].aifsn }; OPS->conf_tx(&hw0, &rtw_vif0, 0, i, &p); }
}
static void tune(int ch)
{
    struct ieee80211_supported_band *b = wiphy0.bands[NL80211_BAND_2GHZ];
    if (!b || ch < 1 || ch > b->n_channels) return;
    cfg80211_chandef_create(&hw0.conf.chandef, &b->channels[ch - 1], 0);
    BSS.chanreq.oper = hw0.conf.chandef;
    OPS->config(&hw0, 0, IEEE80211_CONF_CHANGE_CHANNEL);
    curch = ch;
}
static void all_nets(void) { unsigned f = FIF_BCN_PRBRESP_PROMISC | FIF_ALLMULTI; OPS->configure_filter(&hw0, FIF_BCN_PRBRESP_PROMISC | FIF_ALLMULTI, &f, 0); }     /* слышать маяки всех сетей */
static int bring_up(void)
{
    int e = OPS->start(&hw0);
    if (e) return e;
    memset(&rtw_vif0, 0, sizeof(rtw_vif0)); memset(&txq_v, 0, sizeof(txq_v)); memset(bss_id, 0, 6);
    rtw_vif0.type = NL80211_IFTYPE_STATION; rtw_vif0.txq = &txq_v; txq_v.vif = &rtw_vif0;
    memcpy(rtw_vif0.addr, wiphy0.perm_addr, 6);
    BSS.bssid = bss_id; BSS.addr = rtw_vif0.addr; BSS.beacon_int = 100; BSS.dtim_period = 1; BSS.basic_rates = 0xF; BSS.vif = &rtw_vif0; rtw_vif0.link_conf[0] = &BSS;
    rtw_vif_on = 1; rtw_sta_on = joined = scan_on = 0;
    if ((e = OPS->add_interface(&hw0, &rtw_vif0))) return e;
    tune(curch ? curch : 1);
    all_nets(); set_edca();
    return 0;
}
static void state(int a, int b) { int e = OPS->sta_state(&hw0, &rtw_vif0, &rtw_sta0, a, b); if (e) rtw_log("station %d -> %d: error %d", a, b, e); }
static void leave(void)
{
    if (joined) {
        rtw_vif0.cfg.assoc = false; rtw_vif0.cfg.aid = 0;
        OPS->vif_cfg_changed(&hw0, &rtw_vif0, BSS_CHANGED_ASSOC);
        state(IEEE80211_STA_AUTHORIZED, IEEE80211_STA_ASSOC); state(IEEE80211_STA_ASSOC, IEEE80211_STA_AUTH);
    }
    joined = 0;
    if (rtw_sta_on) { state(IEEE80211_STA_AUTH, IEEE80211_STA_NONE); state(IEEE80211_STA_NONE, IEEE80211_STA_NOTEXIST); rtw_sta_on = 0; }
    if (!is_zero_ether_addr(bss_id)) { eth_zero_addr(bss_id); OPS->link_info_changed(&hw0, &rtw_vif0, &BSS, BSS_CHANGED_BSSID); }
}
static void scan_end(void) { if (scan_on) { scan_on = 0; OPS->sw_scan_complete(&hw0, &rtw_vif0); all_nets(); } }
static void begin(const u8 *bssid)                    /* перед знакомством с точкой */
{
    scan_end(); leave();
    memset(&rtw_sta0, 0, sizeof(rtw_sta0));
    memcpy(rtw_sta0.addr, bssid, 6);
    struct ieee80211_link_sta *l = &rtw_sta0.deflink;
    rtw_sta0.link[0] = l; l->sta = &rtw_sta0; memcpy(l->addr, bssid, 6); l->supp_rates[NL80211_BAND_2GHZ] = 0xFFF; l->rx_nss = 1;
    for (int i = 0; i <= IEEE80211_NUM_TIDS; i++) { memset(&txq_s[i], 0, sizeof(txq_s[i])); txq_s[i].vif = &rtw_vif0; txq_s[i].sta = &rtw_sta0; txq_s[i].tid = i; txq_s[i].ac = IEEE80211_AC_BE; rtw_sta0.txq[i] = &txq_s[i]; }
    memcpy(bss_id, bssid, 6);
    OPS->link_info_changed(&hw0, &rtw_vif0, &BSS, BSS_CHANGED_BSSID);
    rtw_sta_on = 1;
    int e = OPS->sta_state(&hw0, &rtw_vif0, &rtw_sta0, IEEE80211_STA_NOTEXIST, IEEE80211_STA_NONE);
    if (e) { rtw_sta_on = 0; rtw_log("station: error %d", e); }
}
static void entered(int aid, int cap)                 /* точка приняла */
{
    if (joined) return;
    state(IEEE80211_STA_NONE, IEEE80211_STA_AUTH); state(IEEE80211_STA_AUTH, IEEE80211_STA_ASSOC);
    rtw_vif0.cfg.assoc = true; rtw_vif0.cfg.aid = aid; rtw_sta0.aid = aid; memcpy(rtw_vif0.cfg.ap_addr, rtw_sta0.addr, 6); BSS.use_short_slot = !!(cap & 0x400);
    joined = 1;
    OPS->vif_cfg_changed(&hw0, &rtw_vif0, BSS_CHANGED_ASSOC);
    set_edca();
    state(IEEE80211_STA_ASSOC, IEEE80211_STA_AUTHORIZED);
}
static int start_card(void);
static void rx_clear(void) { while (rx_h != rx_t) { rtw_skb_free(rxq[rx_h]); rx_h = (rx_h + 1) % RXQ; } }
static int again(void)                                /* карта упала — всё с начала, не чаще раза в 3 с */
{
    if (!broken) return 1;
    if (jiffies - broke_at < 300 && broken > 1) return 0;
    broken = 2; broke_at = jiffies;
    rtw_log("starting the card again");
    if (start_card()) { broken = 2; return 0; }
    return 1;
}
static int r_tx(const u8 *f, int len)
{
    int fc = f[0], was = seq;
    if (len < 24 || len > 2304 || !again()) { n_txerr++; return 0; }
    tick();
    if (fc == 0x40) { if (!scan_on) { leave(); scan_on = 1; OPS->sw_scan_start(&hw0, &rtw_vif0, rtw_vif0.addr); all_nets(); } scan_last = jiffies; }
    if (fc == 0xB0) begin(f + 4);
    struct sk_buff *k = rtw_skb(len + 256);
    if (!k) { n_txerr++; return 0; }
    skb_reserve(k, 192); skb_put_data(k, f, len);
    struct ieee80211_hdr *h = (void *)k->data;
    h->seq_ctrl = was << 4; seq = (was + 1) & 0xFFF;
    skb_set_queue_mapping(k, (fc & 0x0C) == 8 ? IEEE80211_AC_BE : IEEE80211_AC_VO);
    struct ieee80211_tx_info *i = IEEE80211_SKB_CB(k);
    i->control.vif = &rtw_vif0;
    if (f[4] & 1) i->flags |= IEEE80211_TX_CTL_NO_ACK;
    struct ieee80211_tx_control c = { rtw_sta_on ? &rtw_sta0 : 0 };
    u32 qsel = (fc & 0x0C) == 8 ? RTW89_TX_QSEL_BE_0 : RTW89_TX_QSEL_B0_MGMT; u8 ch = rtw89_core_get_ch_dma(dev, qsel);
    int w = 0;
    for (; w < 50 && !dev->hci.ops->check_and_reclaim_tx_resource(dev, ch); w++) { rtw_poll(); udelay(1000); }
    if (w == 50) { rtw_skb_free(k); n_txerr++; rtw_log("the transmit queue is stuck"); rtw_restart(); return 0; }
    OPS->tx(&hw0, &c, k);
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
    rx_clear();
}
static char rname[48];
static struct wradio radio = { rname, { 0 }, r_tx, r_rx, r_channel };

/* ---- поиск карты ---- */
/* три модуля из одних и тех же файлов: rtw89a (8852A), rtw89b (8851B и 8852B), rtw89c (8852C) — чужих карт в модуле нет, адрес их описания 0 */
extern const struct rtw89_driver_info rtw89_8851be_info __attribute__((weak)), rtw89_8852ae_info __attribute__((weak)), rtw89_8852be_info __attribute__((weak)), rtw89_8852ce_info __attribute__((weak));
static const struct { u16 id; const char *name, *fw; const struct rtw89_driver_info *info; } ids[] = {
    { 0xB851, "RTL8851BE", "rtw89/rtw8851b_fw-1.bin", &rtw89_8851be_info }, { 0x8852, "RTL8852AE", "rtw89/rtw8852a_fw-1.bin", &rtw89_8852ae_info }, { 0xA85A, "RTL8852AE", "rtw89/rtw8852a_fw-1.bin", &rtw89_8852ae_info },
    { 0xB852, "RTL8852BE", "rtw89/rtw8852b_fw-2.bin", &rtw89_8852be_info }, { 0xB85B, "RTL8852BE", "rtw89/rtw8852b_fw-2.bin", &rtw89_8852be_info }, { 0xC852, "RTL8852CE", "rtw89/rtw8852c_fw-2.bin", &rtw89_8852ce_info },
};
static int find_card(void)
{
    for (int b = 0; b < 256; b++) for (int fn = 0; fn < 256; fn++) {
        struct pdev p = { b, fn }; u32 v = cfg_rd(&p, 0);
        if ((v & 0xFFFF) == 0x10EC) for (int i = 0; i < ARRAY_SIZE(ids); i++) if (ids[i].info && ids[i].id == v >> 16) { card = p; return i; }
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

static int start_card(void)
{
    int i = find_card(), e;
    if (i < 0) { rtw_log("no card"); return -1; }
    #ifdef RTW_SIM
bar2 = cfg_rd(&card, 0x18) & ~0xFu;
#else
    bar2 = pci_bar_map(0x80000000u | card.bus << 16 | card.fn << 8, 0x18);   /* и выше 4 ГБ */
#endif
    if (!bar2) { rtw_log("cannot reach the registers"); return -1; }
    rtw_log("%s at %x:%x, registers %x", ids[i].name, card.bus, card.fn >> 3, (u32)bar2);
    wake();
    mem_init(); works = 0; irq_t = 0; dev = 0; rtw_vif_on = rtw_sta_on = joined = scan_on = 0; broken = 0; rx_h = rx_t = 0; in_poll = in_work = 0; fw_f.data = 0;
    memset(&pdev, 0, sizeof(pdev));
    pdev.vendor = 0x10EC; pdev.device = ids[i].id; pdev.revision = cfg_rd(&card, 8) & 0xFF; pdev.subsystem_vendor = cfg_rd(&card, 0x2C); pdev.subsystem_device = cfg_rd(&card, 0x2C) >> 16;
    fw_name = ids[i].fw;
    struct pci_device_id id = { 0x10EC, ids[i].id, (unsigned long)ids[i].info };
    if ((e = rtw89_pci_probe(&pdev, &id))) { rtw_log("the card did not start (%d)", e); return -1; }
    dev = hw0.priv;
    if (wiphy0.reg_notifier) { struct regulatory_request q = { .initiator = NL80211_REGDOM_SET_BY_CORE, .alpha2 = "00" }; wiphy0.reg_notifier(&wiphy0, &q); }        /* в Linux это делает cfg80211: сначала правила для всего мира */
    if ((e = bring_up())) { rtw_log("the radio did not start (%d)", e); return -1; }
    memcpy(radio.mac, rtw_vif0.addr, 6);
    snprintf(rname, sizeof(rname), "Realtek %s", ids[i].name);
    rtw_log("on, MAC %pM, firmware %s", rtw_vif0.addr, wiphy0.fw_version);
    return 0;
}

/* op 0 включить (buf — struct wradio **), 1 что с картой, 7 включить заново, 8 сколько кадров слышно, 11 прошивка в WFW_BUF (n байт) */
int rtw89_api(int op, int n, char *buf)
{
    static int up, tried;
    op &= 0xFF;
    if (op == 11) { fw_len = n; return 1; }
    if (op == 0) {
        *(struct wradio **)buf = 0;
        if (!up && (tried++ >= 4 || start_card())) return -1;
        up = 1;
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
__attribute__((section(".ext_header"), used)) const struct { u32 magic, build; unsigned long bss, end; const void *api; } rtw89_header = { 0x39544152, BUILD_ID, (unsigned long)__ath9_bss_start, (unsigned long)__ath9_bss_end, (void *)rtw89_api };
#endif
