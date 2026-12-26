/* ============================================================
   compat.h — (4.4) прослойка: драйвер Wi-Fi Atheros ath5k из iPXE
   (ISC / BSD / MIT) собирается в Runix почти без правок.
   Здесь — то немногое из iPXE, что ему нужно: списки, буферы
   пакетов (io_buffer), PCI, память, задержки, net80211 (только
   структуры — сам 802.11 у Runix свой: wlan.c).
   ============================================================ */
#ifndef ATH_COMPAT_H
#define ATH_COMPAT_H
#include "../runix.h"

typedef signed char s8;
typedef signed short s16;
typedef signed int s32;
typedef signed long long s64;
typedef unsigned long size_t;
typedef long ssize_t;
typedef s8 int8_t; typedef s16 int16_t; typedef s32 int32_t; typedef s64 int64_t;
typedef u8 uint8_t; typedef u16 uint16_t; typedef u32 uint32_t; typedef unsigned long long uint64_t;
typedef unsigned long physaddr_t;
#ifndef NULL
#define NULL ((void *)0)
#endif
#define offsetof(t, m) __builtin_offsetof(t, m)
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define FILE_LICENCE(x)
#define FILE_SECBOOT(x)
#define __unused __attribute__((unused))
#define __pci_driver
#define unlikely(x) (x)
#define likely(x) (x)
#define mb() __asm__ volatile("" ::: "memory")
#define wmb() mb()
#define rmb() mb()
#define barrier() mb()
#define assert(x) do { } while (0)
/* порядок байт процессора. Без этих строк "#if __BYTE_ORDER == __BIG_ENDIAN" было 0 == 0, то есть верно,
   и карты Atheros читали дескрипторы задом наперёд (нашлось 2026-12-21) */
#define __LITTLE_ENDIAN 1234
#define __BIG_ENDIAN 4321
#define __BYTE_ORDER __LITTLE_ENDIAN
#define cpu_to_le32(x) (x)
#define le32_to_cpu(x) (x)
#define cpu_to_le16(x) (x)
#define le16_to_cpu(x) (x)
#define bswap_16(x) __builtin_bswap16(x)
#define bswap_32(x) __builtin_bswap32(x)
#define ETH_ALEN 6
#define TICKS_PER_SEC 100
#define DBGLVL_MAX 0

int memcmp(const void *a, const void *b, u32 n);
void *calloc(size_t n, size_t sz);

/* ---- сообщения: в журнал Runix (klog), "wifi debug" их покажет ---- */
void ath_dbg(const char *fmt, ...);
#define DBG(...) ath_dbg(__VA_ARGS__)
#define DBG2(...) do { } while (0)
#define DBGP(...) do { } while (0)
#define DBGC(o, ...) ath_dbg(__VA_ARGS__)
#define DBGC2(o, ...) do { } while (0)
static inline const char *strerror(int e) { (void)e; return "error"; }

/* ---- коды ошибок ---- */
#define EPERM 1
#define ENOENT 2
#define EIO 5
#define ENXIO 6
#define EAGAIN 11
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define ENODEV 19
#define EINVAL 22
#define ENOSPC 28
#define ERANGE 34
#define ENOBUFS 105
#define ENOTSUP 95
#define ETIMEDOUT 110
#define EINPROGRESS 115
#define ECANCELED 125
#define ERRFILE 0
#define ERRFILE_ath5k 0

/* ---- задержки и время ---- */
static inline void udelay(unsigned long us) { while (us--) inb(0x80); }   /* ~1 мкс */
static inline void mdelay(unsigned long ms) { if (ms >= 20) sleep_ms(ms); else udelay(ms * 1000); }
static inline unsigned long currticks(void) { return timer_ticks(); }
static inline unsigned long ticks_per_sec(void) { return 100; }

/* ---- регистры (память устройства) ---- */
static inline u32 readl(volatile void *a) { return *(volatile u32 *)a; }
static inline void writel(u32 v, volatile void *a) { *(volatile u32 *)a = v; }
static inline unsigned long virt_to_bus(const void *p) { return (unsigned long)p; }
static inline void iounmap(void *p) { (void)p; }

/* ---- память ---- */
void *malloc(size_t n);
void *zalloc(size_t n);
void free(void *p);
void *malloc_phys(size_t n, size_t align);
void free_phys(void *p, size_t n);

/* ---- списки (как в Linux/iPXE) ---- */
struct list_head { struct list_head *next, *prev; };
#define INIT_LIST_HEAD(l) do { (l)->next = (l); (l)->prev = (l); } while (0)
static inline void list_add_tail(struct list_head *n, struct list_head *h)
{ n->prev = h->prev; n->next = h; h->prev->next = n; h->prev = n; }
static inline void list_del(struct list_head *e)
{ e->prev->next = e->next; e->next->prev = e->prev; e->next = e->prev = 0; }
static inline int list_empty(const struct list_head *h) { return h->next == h; }
#define list_entry(p, t, m) container_of(p, t, m)
#define list_first_entry(h, t, m) list_entry((h)->next, t, m)
static inline void list_add(struct list_head *n, struct list_head *h)
{ n->next = h->next; n->prev = h; h->next->prev = n; h->next = n; }
#define list_for_each_entry(p, h, m) \
    for (p = list_entry((h)->next, __typeof__(*p), m); &p->m != (h); p = list_entry(p->m.next, __typeof__(*p), m))
#define list_for_each_entry_safe(p, n, h, m) \
    for (p = list_entry((h)->next, __typeof__(*p), m), n = list_entry(p->m.next, __typeof__(*p), m); \
         &p->m != (h); p = n, n = list_entry(n->m.next, __typeof__(*n), m))

/* (ath9k) ещё списки: кусок списка, переливание, "один ли", "последний ли" */
static inline int list_is_singular(const struct list_head *h) { return !list_empty(h) && h->next == h->prev; }
static inline int list_is_last(const struct list_head *e, const struct list_head *h) { return e->next == h; }
static inline void list_splice_tail_init(struct list_head *l, struct list_head *h)
{
    if (list_empty(l)) return;
    struct list_head *f = l->next, *e = l->prev, *p = h->prev;
    p->next = f; f->prev = p; e->next = h; h->prev = e;
    INIT_LIST_HEAD(l);
}
static inline void list_cut_position(struct list_head *l, struct list_head *h, struct list_head *e)
{   /* начало списка h до e включительно — в l */
    if (list_empty(h) || e == h) { INIT_LIST_HEAD(l); return; }
    struct list_head *n = e->next;
    l->next = h->next; l->next->prev = l; l->prev = e; e->next = l;
    h->next = n; n->prev = h;
}
int snprintf(char *o, size_t size, const char *fmt, ...);
#define DBGIO(...) do { } while (0)

/* ---- буфер пакета ---- */
struct io_buffer { struct list_head list; void *head, *data, *tail, *end; };
struct io_buffer *alloc_iob(size_t len);
void free_iob(struct io_buffer *iob);
static inline void *iob_put(struct io_buffer *b, size_t n) { void *o = b->tail; b->tail = (char *)b->tail + n; return o; }
static inline void *iob_reserve(struct io_buffer *b, size_t n) { b->data = (char *)b->data + n; b->tail = (char *)b->tail + n; return b->data; }
static inline struct io_buffer *alloc_iob_raw(size_t len, size_t align, size_t off) { (void)align; (void)off; return alloc_iob(len); }   /* буферы ath9 выровнены по 4 КБ */
static inline void *iob_pull(struct io_buffer *b, size_t n) { b->data = (char *)b->data + n; return b->data; }
static inline size_t iob_len(struct io_buffer *b) { return (char *)b->tail - (char *)b->data; }
static inline size_t iob_tailroom(struct io_buffer *b) { return (char *)b->end - (char *)b->tail; }

/* ---- PCI ---- */
struct device { int dummy; };
struct pci_device_id { const char *name; u16 vendor, device; unsigned long driver_data; };
#define PCI_ROM(v, d, n, desc, data) { n, v, d, data }
struct pci_device {
    unsigned long membase;
    int bus, devfn, irq;
    u16 vendor, device;
    struct pci_device_id *id;
    void *priv;
};
struct pci_driver {
    struct pci_device_id *ids;
    int id_count;
    int (*probe)(struct pci_device *);
    void (*remove)(struct pci_device *);
};
#define PCI_CACHE_LINE_SIZE 0x0C
#define PCI_LATENCY_TIMER 0x0D
#define PCI_CAP_ID_EXP 0x10
u32 ath_pci_rd(struct pci_device *p, int r);
void ath_pci_wr(struct pci_device *p, int r, u32 v);
static inline int pci_read_config_byte(struct pci_device *p, int r, u8 *v) { *v = ath_pci_rd(p, r) >> ((r & 3) * 8); return 0; }
static inline int pci_read_config_word(struct pci_device *p, int r, u16 *v) { *v = ath_pci_rd(p, r) >> ((r & 2) * 8); return 0; }
static inline int pci_read_config_dword(struct pci_device *p, int r, u32 *v) { *v = ath_pci_rd(p, r); return 0; }
static inline int pci_write_config_byte(struct pci_device *p, int r, u8 v)
{ u32 o = ath_pci_rd(p, r); int s = (r & 3) * 8; ath_pci_wr(p, r, (o & ~(0xFFu << s)) | (u32)v << s); return 0; }
static inline int pci_write_config_word(struct pci_device *p, int r, u16 v)
{ u32 o = ath_pci_rd(p, r); int s = (r & 2) * 8; ath_pci_wr(p, r, (o & ~(0xFFFFu << s)) | (u32)v << s); return 0; }
static inline int pci_write_config_dword(struct pci_device *p, int r, u32 v) { ath_pci_wr(p, r, v); return 0; }
int pci_find_capability(struct pci_device *p, int cap);
void *pci_ioremap(struct pci_device *p, unsigned long bus_addr, size_t len);
static inline void adjust_pci_device(struct pci_device *p) { ath_pci_wr(p, 4, ath_pci_rd(p, 4) | 6); }
static inline void pci_set_drvdata(struct pci_device *p, void *d) { p->priv = d; }
static inline void *pci_get_drvdata(struct pci_device *p) { return p->priv; }

/* ---- net80211: только то, что видит драйвер ---- */
#define NET80211_BAND_2GHZ 0
#define NET80211_BAND_5GHZ 1
#define NET80211_NR_BANDS 2
#define NET80211_BAND_BIT_2GHZ (1 << 0)
#define NET80211_BAND_BIT_5GHZ (1 << 1)
#define NET80211_MODE_A (1 << 0)
#define NET80211_MODE_B (1 << 1)
#define NET80211_MODE_G (1 << 2)
#define NET80211_MODE_N (1 << 3)
#define NET80211_HW_RX_HAS_FCS (1 << 1)
#define NET80211_SIGNAL_NONE 0
#define NET80211_SIGNAL_ARBITRARY 1
#define NET80211_SIGNAL_DB 2
#define NET80211_SIGNAL_DBM 3
#define NET80211_CFG_CHANNEL (1 << 0)
#define NET80211_CFG_RATE (1 << 1)
#define NET80211_CFG_ASSOC (1 << 2)
#define NET80211_CFG_PHY_PARAMS (1 << 3)
#define NET80211_PHY_USE_PROTECTION (1 << 1)
#define NET80211_PHY_USE_SHORT_PREAMBLE (1 << 2)
#define NET80211_PHY_USE_SHORT_SLOT (1 << 3)
#define NET80211_ASSOCIATED (1 << 1)
#define NET80211_MAX_RATES 16
#define NET80211_MAX_CHANNELS 40
#define IEEE80211_MAX_LEN 2352
#define IEEE80211_TYP_FRAME_HEADER_LEN 24

struct net80211_channel {
    u8 band;
    u16 center_freq;
    u8 channel_nr;
    u8 maxpower;
    u16 hw_value;
};
struct net80211_hw_info {
    u8 hwaddr[ETH_ALEN];
    int modes, bands, flags;
    int signal_type, signal_max;
    struct net80211_channel channels[NET80211_MAX_CHANNELS];
    int nr_channels;
    u16 rates[NET80211_NR_BANDS][NET80211_MAX_RATES];
    int nr_rates[NET80211_NR_BANDS];
    unsigned channel_change_time;
};
struct net_device { u8 ll_addr[ETH_ALEN]; struct device *dev; };
struct net80211_device;
struct net80211_device_operations {
    int (*open)(struct net80211_device *dev);
    void (*close)(struct net80211_device *dev);
    int (*transmit)(struct net80211_device *dev, struct io_buffer *iob);
    void (*poll)(struct net80211_device *dev);
    void (*irq)(struct net80211_device *dev, int enable);
    int (*config)(struct net80211_device *dev, int changed);
};
/* (ath9k) шифрование делает wlan.c сам — карта шлёт кадры как есть */
enum { NET80211_CRYPT_NONE, NET80211_CRYPT_WEP, NET80211_CRYPT_TKIP, NET80211_CRYPT_CCMP, NET80211_CRYPT_UNKNOWN };
struct net80211_crypto { int algorithm; };
struct ieee80211_frame { u16 fc, duration; u8 addr1[6], addr2[6], addr3[6]; u16 seq; u8 data[0]; } __attribute__((packed));
#define IEEE80211_FC_TYPE 0x000C
#define IEEE80211_FC_SUBTYPE 0x00F0
#define IEEE80211_TYPE_MGMT 0x0000
#define IEEE80211_STYPE_BEACON 0x0080
#define IEEE80211_STYPE_PROBE_RESP 0x0050
extern const u8 eth_broadcast[6];
#define PCI_SUBSYSTEM_ID 0x2E
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif
#ifndef EADDRNOTAVAIL
#define EADDRNOTAVAIL 99
#endif
struct net80211_device {
    struct net80211_crypto *crypto;   /* (ath9k) */
    int aid;                          /* (ath9k) номер в сети после ассоциации */
    void *priv;
    struct net_device *netdev;
    struct net80211_device_operations *op;
    struct net80211_hw_info *hw;
    struct net80211_channel channels[NET80211_MAX_CHANNELS];
    int nr_channels, channel;
    u16 rates[NET80211_MAX_RATES];
    int nr_rates, rate, rtscts_rate;
    u8 bssid[ETH_ALEN];
    int state, phy_flags;
};
struct net80211_device *net80211_alloc(size_t priv_size);
int net80211_register(struct net80211_device *dev, struct net80211_device_operations *ops, struct net80211_hw_info *hw);
void net80211_unregister(struct net80211_device *dev);
void net80211_free(struct net80211_device *dev);
void net80211_rx(struct net80211_device *dev, struct io_buffer *iob, int signal, u16 rate);
void net80211_rx_err(struct net80211_device *dev, struct io_buffer *iob, int rc);
void net80211_tx_complete(struct net80211_device *dev, struct io_buffer *iob, int retries, int rc);
u16 net80211_duration(struct net80211_device *dev, int bytes, u16 rate);
static inline u16 net80211_cts_duration(struct net80211_device *dev, int size)
{
    return net80211_duration(dev, 10, dev->rates[dev->rtscts_rate]) +
           net80211_duration(dev, size, dev->rates[dev->rate]) +
           net80211_duration(dev, 14, dev->rates[dev->rate]);
}
#endif
