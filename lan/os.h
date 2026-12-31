/* os.h — (4.7) прослойка для проводных карт: куски драйверов em и rge из OpenBSD собираются почти без правок.
   Здесь то немногое из ядра OpenBSD, что им нужно: регистры, паузы, настройки PCI. */
#ifndef LAN_OS_H
#define LAN_OS_H
#include "../ath/compat.h"
#undef malloc
#undef DBG
#undef free
typedef unsigned int u_int;
typedef unsigned char u_char;
typedef u8 u_int8_t;
typedef u16 u_int16_t;
typedef u32 u_int32_t;
typedef uint64_t u_int64_t;
typedef int boolean_t;
#ifndef bool
#define bool int
#endif
#define _KERNEL
typedef unsigned long bus_addr_t, bus_size_t, bus_space_handle_t;
typedef int bus_space_tag_t, pci_chipset_tag_t;
typedef u32 pcireg_t, pcitag_t;
struct pci_attach_args { pci_chipset_tag_t pa_pc; pcitag_t pa_tag; u32 pa_id; };
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#ifndef __aligned
#define __aligned(n) __attribute__((aligned(n)))
#endif
#define nitems(a) (sizeof(a) / sizeof((a)[0]))
#define htole16(x) ((u16)(x))
#define htole32(x) ((u32)(x))
#define htole64(x) ((uint64_t)(x))
#define letoh16 htole16
#define letoh32 htole32
#define letoh64 htole64
#define bcopy(a, b, n) memmove(b, a, n)
#undef bzero
#define bzero(a, n) memset(a, 0, n)
#undef TRUE
#undef FALSE
#define TRUE 1
#define FALSE 0
#define printf ath_dbg
#define panic ath_dbg
#define KASSERT(x) do { if (!(x)) ath_dbg("lan: assert %s", #x); } while (0)
#define splnet() 0
#define splx(s) ((void)(s))
#undef ETIMEDOUT
#define ETIMEDOUT 60
#undef EIO
#define EIO 5
#undef EAGAIN
#define EAGAIN 35
#define DELAY(us) lan_delay(us)
#define delay(us) lan_delay(us)
#ifdef LAN_SIM
void sim_us(unsigned long n);
#define udelay(n) sim_us(n)
#endif
static inline void lan_delay(unsigned long us) { if (us >= 2000) sleep_ms((us + 999) / 1000); else udelay(us); }
static inline int lan_fls(u32 v) { return v ? 32 - __builtin_clz(v) : 0; }
#define fls lan_fls
/* регистры */
#ifdef LAN_SIM
u32 sim_rd(u32 r, int n); void sim_wr(u32 r, u32 v, int n); u32 sim_pci_rd(u32 r); void sim_pci_wr(u32 r, u32 v);
#define bus_space_read_4(t, h, r) sim_rd((h) + (r), 4)
#define bus_space_read_2(t, h, r) ((u16)sim_rd((h) + (r), 2))
#define bus_space_read_1(t, h, r) ((u8)sim_rd((h) + (r), 1))
#define bus_space_write_4(t, h, r, v) sim_wr((h) + (r), v, 4)
#define bus_space_write_2(t, h, r, v) sim_wr((h) + (r), (u16)(v), 2)
#define bus_space_write_1(t, h, r, v) sim_wr((h) + (r), (u8)(v), 1)
#define pci_conf_read(c, t, r) sim_pci_rd(r)
#define pci_conf_write(c, t, r, v) sim_pci_wr(r, v)
#else
#define bus_space_read_4(t, h, r) (*(volatile u32 *)((h) + (r)))
#define bus_space_read_2(t, h, r) (*(volatile u16 *)((h) + (r)))
#define bus_space_read_1(t, h, r) (*(volatile u8 *)((h) + (r)))
#define bus_space_write_4(t, h, r, v) (*(volatile u32 *)((h) + (r)) = (v))
#define bus_space_write_2(t, h, r, v) (*(volatile u16 *)((h) + (r)) = (v))
#define bus_space_write_1(t, h, r, v) (*(volatile u8 *)((h) + (r)) = (v))
#define pci_conf_read(c, t, r) lan_pci_rd(t, r)
#define pci_conf_write(c, t, r, v) lan_pci_wr(t, r, v)
u32 pci_cfg_r(u32 a, int r); void pci_cfg_w(u32 a, int r, u32 v);
/* с 0x100 — расширенные настройки PCIe: через порты 0xCF8 их не достать (номер регистра там 8 бит). Читаем ноль, запись пропускаем */
static inline u32 lan_pci_rd(u32 t, int r) { return r < 256 ? pci_cfg_r(t, r) : 0; }
static inline void lan_pci_wr(u32 t, int r, u32 v) { if (r < 256) pci_cfg_w(t, r, v); }
#endif
#define bus_space_barrier(t, h, o, l, f) __sync_synchronize()
#define PCI_COMMAND_STATUS_REG 4
#define PCI_CAP_PCIEXPRESS 0x10
#define PCI_PCIE_LCSR 0x10
#define PCI_PCIE_LCSR_ASPM_L0S 1
#define PCI_PCIE_LCSR_ASPM_L1 2
#define PCI_PCIE_LCSR_ECPM 0x100
static inline int pci_get_capability(pci_chipset_tag_t c, pcitag_t t, int cap, int *off, pcireg_t *val)
{
    if (!(pci_conf_read(c, t, 4) & 0x100000)) return 0;
    for (int o = pci_conf_read(c, t, 0x34) & 0xFC, n = 0; o && n < 48; n++) {
        u32 v = pci_conf_read(c, t, o);
        if ((v & 0xFF) == (u32)cap) { if (off) *off = o; if (val) *val = v; return 1; }
        o = v >> 8 & 0xFC;
    }
    return 0;
}
#define ETHER_ADDR_LEN 6
#define ETHER_HDR_LEN 14
#define ETHER_CRC_LEN 4
#define ETHER_MIN_LEN 64
#define ETHER_MAX_LEN 1518
#define ETHER_VLAN_ENCAP_LEN 4
#define ETHERTYPE_VLAN 0x8100
/* регистры PHY (стандарт IEEE 802.3) */
#define MII_BMCR 0
#define BMCR_RESET 0x8000
#define BMCR_AUTOEN 0x1000
#define BMCR_PDOWN 0x0800
#define BMCR_STARTNEG 0x0200
#define MII_ANAR 4
#define ANAR_FC 0x0400
#define ANAR_PAUSE_ASYM 0x0800
#define ANAR_TX_FD 0x0100
#define ANAR_TX 0x0080
#define ANAR_10_FD 0x0040
#define ANAR_10 0x0020
#define MII_100T2CR 9
#define GTCR_ADV_1000TFDX 0x0200
#define GTCR_ADV_1000THDX 0x0100
#endif
