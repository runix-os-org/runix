/* ============================================================
   os.h — (4.7) прослойка: куски драйвера iwx из OpenBSD (core.inc)
   собираются в Runix почти без правок. Здесь то немногое из ядра
   OpenBSD и его net80211, что им нужно: память, ожидание, регистры,
   структуры точки доступа. Сам 802.11 у Runix свой — wlan.c.
   ============================================================ */
#ifndef IWX_OS_H
#define IWX_OS_H
#include "../ath/compat.h"
#undef malloc
#undef free
typedef unsigned int u_int;
typedef unsigned char u_char;
typedef u8 u_int8_t;
typedef unsigned long bus_addr_t, bus_size_t;
typedef u32 pcireg_t;
typedef u16 pci_product_id_t;
#define PCI_SUBSYS_ID_REG 0x2C
/* номера карт: OpenBSD, pcidevs */
#define PCI_PRODUCT_INTEL_WL_22500_1 0x2723
#define PCI_PRODUCT_INTEL_WL_22500_2 0x02F0
#define PCI_PRODUCT_INTEL_WL_22500_3 0xA0F0
#define PCI_PRODUCT_INTEL_WL_22500_4 0x34F0
#define PCI_PRODUCT_INTEL_WL_22500_5 0x06F0
#define PCI_PRODUCT_INTEL_WL_22500_6 0x43F0
#define PCI_PRODUCT_INTEL_WL_22500_7 0x3DF0
#define PCI_PRODUCT_INTEL_WL_22500_8 0x4DF0
#define PCI_PRODUCT_INTEL_WL_22500_9 0x2725
#define PCI_PRODUCT_INTEL_WL_22500_10 0x2726
#define PCI_PRODUCT_INTEL_WL_22500_11 0x51F0
#define PCI_PRODUCT_INTEL_WL_22500_12 0x7A70
#define PCI_PRODUCT_INTEL_WL_22500_13 0x7AF0
#define PCI_PRODUCT_INTEL_WL_22500_14 0x7E40
#define PCI_PRODUCT_INTEL_WL_22500_15 0x7F70
#define PCI_PRODUCT_INTEL_WL_22500_16 0x54F0
#define PCI_PRODUCT_INTEL_WL_22500_17 0x51F1
#define PCI_PRODUCT_INTEL_WL_22500_18 0x7740
#define PCI_PRODUCT(v) ((u16)((v) >> 16))
#define IEEE80211_NUM_TID 16
#ifndef true
#define true 1
#define false 0
#endif
typedef u8 *caddr_t;
#define __packed __attribute__((packed))
#define nitems(a) (sizeof(a) / sizeof((a)[0]))
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define NBBY 8
static inline int iwx_fls(u32 v) { return v ? 32 - __builtin_clz(v) : 0; }
#define fls iwx_fls
#define flsl(x) iwx_fls((u32)(x))              /* здесь ему дают только размеры меньше 4 ГБ */
#define PAGE_SIZE 4096
#define setbit(a, i) ((a)[(i) / NBBY] |= 1 << ((i) % NBBY))
#define isset(a, i) ((a)[(i) / NBBY] & (1 << ((i) % NBBY)))
#define isclr(a, i) (!isset(a, i))
#define htole16(x) ((u16)(x))
#define htole32(x) ((u32)(x))
#define htole64(x) ((uint64_t)(x))
#define le16toh(x) ((u16)(x))
#define le32toh(x) ((u32)(x))
#define le64toh(x) ((uint64_t)(x))
#define letoh16 le16toh
#define letoh32 le32toh
#define letoh64 le64toh
#define le16_to_cpup(p) (*(const u16 *)(p))
#define le32_to_cpup(p) (*(const u32 *)(p))
#define EFBIG 27
#define EWOULDBLOCK 35
#define __predict_false(x) (x)
#define KASSERT(x) do { if (!(x)) ath_dbg("iwx: assert %s", #x); } while (0)
#define splassert(x) do { } while (0)
#define splnet() 0
#define splx(s) ((void)(s))
#define printf ath_dbg
#define panic ath_dbg
#define DEVNAME(sc) "iwx"
#define DPRINTF(x) do { } while (0)
#define DPRINTFN(n, x) do { } while (0)
#define DELAY(us) udelay(us)
int snprintf(char *o, size_t size, const char *fmt, ...);

/* ---- память: куча iwx.c ---- */
#define M_DEVBUF 0
#define M_NOWAIT 0
#define M_WAIT 0
#define M_CANFAIL 0
#define M_ZERO 1
void *iwx_heap_get(size_t n);
void iwx_heap_put(void *p);
#define malloc(n, type, flags) iwx_heap_get(n)       /* всегда чистая */
#define mallocarray(k, n, type, flags) iwx_heap_array(k, n)
void *iwx_heap_array(size_t n, size_t size);
#define free(p, type, n) iwx_heap_put(p)
struct mbuf { u8 *m_data; int m_len; };
#define MCLGETL(m, how, len) iwx_mget(len)
#define M_DONTWAIT 0
#define mtod(m, t) ((t)(m)->m_data)
#define m_freem(m) iwx_heap_put(m)
struct mbuf *iwx_mget(size_t n);

/* ---- память для карты: физический адрес = виртуальный ---- */
struct dma_seg { bus_addr_t ds_addr; bus_size_t ds_len; };
typedef struct bus_dmamap { struct dma_seg dm_segs[1]; } bus_dmamap_t[1];
typedef int bus_dma_tag_t, bus_dma_segment_t, pcitag_t, pci_chipset_tag_t, bus_space_tag_t;
typedef unsigned long bus_space_handle_t;
#define bus_dmamap_sync(...) mb()
#define bus_dmamap_unload(...) do { } while (0)
static inline int iwx_map(bus_dmamap_t m, void *p, size_t n) { m->dm_segs[0].ds_addr = (unsigned long)p; m->dm_segs[0].ds_len = n; return 0; }
#define bus_dmamap_load(tag, map, p, n, proc, fl) iwx_map(map, p, n)

/* ---- регистры карты ---- */
#ifndef IWX_SIM
#define bus_space_read_4(t, h, r) (*(volatile u32 *)((h) + (r)))
#define bus_space_write_4(t, h, r, v) (*(volatile u32 *)((h) + (r)) = (v))
#define bus_space_write_1(t, h, r, v) (*(volatile u8 *)((h) + (r)) = (v))
#else                                                /* проверка на Mac: вместо карты — программа (intel-wifi/sim) */
u32 sim_rd(u32 r); void sim_wr(u32 r, u32 v); void sim_delay(unsigned long us);
#define bus_space_read_4(t, h, r) sim_rd(r)
#define bus_space_write_4(t, h, r, v) sim_wr(r, v)
#define bus_space_write_1(t, h, r, v) sim_wr((r) | 0x80000000, v)
#define udelay sim_delay
#endif
#define bus_space_barrier(...) mb()
#define BUS_SPACE_BARRIER_READ 1
#define BUS_SPACE_BARRIER_WRITE 2
extern struct pci_device *iwx_pdev;
u32 ath_pci_rd(struct pci_device *p, int r);
void ath_pci_wr(struct pci_device *p, int r, u32 v);
#define pci_conf_read(c, t, r) ath_pci_rd(iwx_pdev, r)
#define pci_conf_write(c, t, r, v) ath_pci_wr(iwx_pdev, r, v)
#define PCI_PCIE_LCSR 0x10
#define PCI_PCIE_LCSR_ASPM_L0S 1
#define PCI_PCIE_LCSR_ASPM_L1 2
#define PCI_PCIE_DCSR2 0x28
#define PCI_PCIE_DCSR2_LTREN 0x400

/* ---- ожидание: прерываний нет, пока ждём — сами смотрим, что пришло ---- */
int iwx_wait_for(const void *what, u32 ms);
void iwx_woke(const void *what);
#define PCATCH 0
#define SEC_TO_NSEC(s) ((s) * 1000)                  /* здесь это миллисекунды */
#define MSEC_TO_NSEC(m) (m)
#define INFSLP 1000
#define tsleep_nsec(what, prio, name, t) iwx_wait_for(what, t)
#define wakeup(what) iwx_woke(what)
#define task_add(q, t) (iwx_broken = 1)              /* OpenBSD запускает карту заново; у нас — при следующем поиске сети */
extern int iwx_broken;

/* ---- 802.11 ---- */
#define ETHER_ADDR_LEN 6
#define ETHER_IS_MULTICAST(a) ((a)[0] & 1)
#define IEEE80211_ADDR_LEN 6
#define IEEE80211_ADDR_COPY(d, s) memcpy(d, s, 6)
#define IEEE80211_ADDR_EQ(a, b) (!memcmp(a, b, 6))
#define IEEE80211_NWID_LEN 32
extern const u8 etherbroadcastaddr[6], etheranyaddr[6];
#define ieee80211_frame iwx_80211_frame          /* имя занято прослойкой ath */
struct ieee80211_frame { u8 i_fc[2], i_dur[2], i_addr1[6], i_addr2[6], i_addr3[6], i_seq[2]; } __packed;
#define IEEE80211_FC0_VERSION_0 0
#define IEEE80211_FC0_TYPE_MGT 0
#define IEEE80211_FC0_SUBTYPE_PROBE_REQ 0x40
#define IEEE80211_FC1_DIR_NODS 0
#define IEEE80211_AID(x) ((x) & 0x3FFF)
#define IEEE80211_ELEMID_SSID 0
#define IEEE80211_ELEMID_DSPARMS 3
#define IEEE80211_DUR_TU 1024
#define IEEE80211_RATE_BASIC 0x80
#define IEEE80211_RATE_VAL 0x7F
#define IEEE80211_RATE_SIZE 8
#define IEEE80211_RATE_MAXSIZE 15
#define IEEE80211_CHAN_MAX 255
#define IEEE80211_CHAN_ANYC ((struct ieee80211_channel *)0)
#define IEEE80211_CHAN_CCK 0x20
#define IEEE80211_CHAN_OFDM 0x40
#define IEEE80211_CHAN_2GHZ 0x80
#define IEEE80211_CHAN_5GHZ 0x100
#define IEEE80211_CHAN_PASSIVE 0x200
#define IEEE80211_CHAN_DYN 0x400
#define IEEE80211_CHAN_40MHZ 0x10000                 /* каналов 40 МГц не бывает: мы на b/g */
#define IEEE80211_IS_CHAN_2GHZ(c) ((c)->ic_flags & IEEE80211_CHAN_2GHZ)
#define IEEE80211_IS_CHAN_5GHZ(c) ((c)->ic_flags & IEEE80211_CHAN_5GHZ)
struct ieee80211_channel { u16 ic_freq; u32 ic_flags; };
struct ieee80211_rateset { u8 rs_nrates, rs_rates[IEEE80211_RATE_MAXSIZE]; };
struct ieee80211_edca_ac_params { u8 ac_ecwmin, ac_ecwmax, ac_aifsn; u16 ac_txoplimit; };
enum { EDCA_AC_BK = 1, EDCA_AC_BE = 0, EDCA_AC_VI = 2, EDCA_AC_VO = 3 };
#define EDCA_NUM_AC 4
#define IEEE80211_F_SHPREAMBLE 1
#define IEEE80211_F_SHSLOT 2
#define IEEE80211_F_USEPROT 4
#define IEEE80211_F_PMGTON 0                         /* карта не дремлет */
#define IEEE80211_F_NOMIMO 1
#define IEEE80211_NODE_QOS 1
#define IEEE80211_HTOP0_SCO_SCN 0
#define IEEE80211_HTOP0_SCO_SCA 1
#define IEEE80211_HTOP0_SCO_SCB 3
#define IEEE80211_VHTOP0_CHAN_WIDTH_HT 0
#define IEEE80211_VHTOP0_CHAN_WIDTH_80 1
#define IEEE80211_VHTOP0_CHAN_WIDTH_160 2
enum { IEEE80211_MODE_AUTO, IEEE80211_MODE_11A, IEEE80211_MODE_11B, IEEE80211_MODE_11G, IEEE80211_MODE_MAX };
enum { IEEE80211_M_STA = 1, IEEE80211_M_MONITOR = 8 };
struct ieee80211com;
struct ieee80211_node {                              /* точка доступа */
    struct ieee80211com *ni_ic;
    struct ieee80211_channel *ni_chan;
    struct ieee80211_rateset ni_rates;
    u8 ni_macaddr[6], ni_tstamp[8];
    u32 ni_flags, ni_rstamp;
    u16 ni_intval, ni_associd;
    u8 ni_dtimcount, ni_dtimperiod;
    int ni_txrate, ni_txmcs, ni_vht_chan_center_freq_idx0, ni_primary_chan;
};
struct ifnet { void *if_softc; int if_flags; };
#define IFF_DEBUG 0
struct ieee80211com {
    struct ifnet ic_if;
    int ic_opmode;
    u32 ic_flags, ic_userflags;
    struct ieee80211_node *ic_bss;
    struct ieee80211_channel *ic_ibss_chan;
    struct ieee80211_channel ic_channels[IEEE80211_CHAN_MAX + 1];
    struct ieee80211_rateset ic_sup_rates[IEEE80211_MODE_MAX];
    struct ieee80211_edca_ac_params ic_edca_ac[EDCA_NUM_AC];
    u8 ic_myaddr[6];
    int ic_des_esslen;
    u8 ic_des_essid[32];
};
#define IC2IFP(ic) (&(ic)->ic_if)
#define ieee80211_min_basic_rate(ic) 2
#define ieee80211_ieee2mhz(c, fl) ((c) == 14 ? 2484 : (c) < 15 ? 2407 + 5 * (c) : 5000 + 5 * (c))
#define ieee80211_mhz2ieee(f, fl) ((f) == 2484 ? 14 : (f) < 3000 ? ((f) - 2407) / 5 : ((f) - 5000) / 5)
#define ieee80211_chan2ieee(ic, c) ((int)((c) - (ic)->ic_channels))
extern const struct ieee80211_rateset ieee80211_std_rateset_11a, ieee80211_std_rateset_11b, ieee80211_std_rateset_11g;
static inline u8 *ieee80211_add_rates(u8 *f, const struct ieee80211_rateset *r)
{ int n = MIN(r->rs_nrates, IEEE80211_RATE_SIZE); *f++ = 1; *f++ = n; memcpy(f, r->rs_rates, n); return f + n; }
static inline u8 *ieee80211_add_xrates(u8 *f, const struct ieee80211_rateset *r)
{ int n = r->rs_nrates - IEEE80211_RATE_SIZE; *f++ = 50; *f++ = n; memcpy(f, r->rs_rates + IEEE80211_RATE_SIZE, n); return f + n; }
#endif
