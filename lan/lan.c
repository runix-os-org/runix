/* ============================================================
   lan.c — (4.7) новые проводные сетевые карты для Runix (модуль /sys/lan.bin):
     Intel: от 82571 до I219 (ICH8, ICH9, PCH...), I210, I211, I350;
     I225, I226 (igc.c); Realtek: RTL8125, RTL8126, RTL8127 (2,5, 5 и 10 Гбит/с).
   Включение микросхем — из драйверов em и rge OpenBSD (em.inc, rge.inc,
   собраны скриптом почти без правок). Здесь — остальное: кольца, приём,
   отправка, проверка кабеля. Прерывания выключены, всё опросом (как e1000.c).
   Realtek работает на прошивке из самой карты, без файла заплаток.
   Старые карты (e1000.c, rtl.c, bcm.c, pcnet.c) — в самой системе.
   ============================================================ */
#include "os.h"
#include "em.inc"
#include "rge.inc"
#include "lan.h"
#include "igc.h"

#define N     64                                     /* мест в каждом кольце */
#define BUFSZ 2048
#define RXCRC 4
static struct mem {
    u8 rxd[N * 32], txd[N * 32];                     /* кольца: описание — 16 или 32 байта */
    u8 rxb[N][BUFSZ], txb[N][BUFSZ];
} *M;                                                /* память даёт glue.c, выровнена на 4 КБ */
#define PA(p) ((unsigned long)(p))
static int rx_at, tx_at, kind, skip;                 /* kind: 1 Intel, 2 Realtek, 3 Intel I225/I226; skip — остаток слишком длинного пакета */
static u32 n_rx, n_tx, n_bad, n_txerr, looked;
static int link_on, speed;
static u8 mac[6];
static char name[48];

/* ---------------- Intel ---------------- */
static struct em_softc em;
static struct em_queue emq;
static struct em_map em_txm, em_rxm;

static int em_up(void)                               /* то же, что em_init */
{
    static const struct { int from, to, pba; } P[] = {
        { em_82571, em_82572, E1000_PBA_32K }, { em_82573, em_82573, E1000_PBA_12K }, { em_82574, em_82574, E1000_PBA_20K }, { em_82575, em_82580, E1000_PBA_32K },
        { em_i350, em_i350, E1000_PBA_32K }, { em_i210, em_i210, E1000_PBA_34K }, { em_ich8lan, em_ich8lan, E1000_PBA_8K }, { em_ich9lan, em_ich10lan, E1000_PBA_10K } };
    struct em_hw *hw = &em.hw;
    u32 pba = E1000_PBA_26K;                         /* PCH: 82577...I219 */
    for (int i = 0; i < (int)nitems(P); i++) if ((int)hw->mac_type >= P[i].from && (int)hw->mac_type <= P[i].to) pba = P[i].pba;
    em_disable_intr(&em);
    if (hw->mac_type >= em_pch_spt) em_flush_desc_rings(&em);
    em_reset_hw(hw);
    E1000_WRITE_REG(hw, PBA, pba);
    memcpy(hw->mac_addr, mac, 6);
    if (em_hardware_init(&em)) return 0;
    E1000_WRITE_REG(hw, VET, ETHERTYPE_VLAN);
    memset(M, 0, sizeof(*M));
    struct em_rx_desc *r = (void *)M->rxd;
    for (int i = 0; i < N; i++) r[i].buffer_addr = PA(M->rxb[i]);
    rx_at = tx_at = skip = 0;
    emq.tx.sc_tx_desc_head = 0; emq.rx.sc_rx_desc_head = 0;
    em_initialize_transmit_unit(&em);
    em_initialize_receive_unit(&em);
    E1000_WRITE_REG(hw, RDT(0), N - 1);              /* все места, кроме одного, — карте */
    E1000_WRITE_REG(hw, RCTL, E1000_READ_REG(hw, RCTL) | E1000_RCTL_MPE);   /* групповые пакеты (mDNS) — все */
    em_clear_hw_cntrs(hw);
    em_disable_intr(&em);
    hw->phy_reset_disable = TRUE;
    link_on = 0; looked = 0;
    return 1;
}
static int em_start_card(u32 pa, unsigned long regs, unsigned long flash, int dev)
{
    struct em_hw *hw = &em.hw;
    memset(&em, 0, sizeof(em)); memset(&emq, 0, sizeof(emq));
    em.osdep.em_pa.pa_tag = pa; em.osdep.em_pa.pa_id = (u32)dev << 16 | 0x8086;
    em.osdep.mem_bus_space_handle = regs; em.osdep.em_membase = regs;
    hw->back = &em.osdep;
    hw->pci_cmd_word = pci_conf_read(0, pa, 4); hw->vendor_id = 0x8086; hw->device_id = dev;
    hw->revision_id = pci_conf_read(0, pa, 8) & 0xFF;
    u32 sub = pci_conf_read(0, pa, 0x2C); hw->subsystem_vendor_id = sub; hw->subsystem_id = sub >> 16;
    if (em_set_mac_type(hw)) return 0;
    if (hw->mac_type == em_pchlan) hw->revision_id = dev & 0x0f;
    em.sc_tx_slots = em.sc_rx_slots = N;
    em.sc_rx_buffer_len = EM_RXBUFFER_2048;          /* задержки прерываний — нули: их у нас нет */
    hw->autoneg = 1; hw->wait_autoneg_complete = 0; hw->autoneg_advertised = AUTONEG_ADV_DEFAULT;
    hw->tbi_compatibility_en = TRUE; hw->phy_init_script = 0; hw->master_slave = em_ms_hw_default; hw->report_tx_early = 1;
    if (hw->mac_type >= em_pch_spt) { em.osdep.flash_bus_space_handle = regs; em.osdep.em_flashoffset = 0xe000; }
    else if (IS_ICH8(hw->mac_type)) { if (!flash) return 0; em.osdep.flash_bus_space_handle = flash; }
    em_txm.dm_segs[0].ds_addr = PA(M->txd); em_rxm.dm_segs[0].ds_addr = PA(M->rxd);
    emq.sc = &em; emq.tx.sc_tx_dma.dma_map = &em_txm; emq.rx.sc_rx_dma.dma_map = &em_rxm;
    emq.tx.sc_tx_desc_ring = (void *)M->txd; emq.rx.sc_rx_desc_ring = (void *)M->rxd;
    em.queues = &emq; em.num_queues = 1;
    em_init_eeprom_params(hw);
    hw->max_frame_size = ETHER_MAX_LEN;              /* большие пакеты не берём ни на одной карте */
    hw->min_frame_size = ETHER_MIN_LEN + ETHER_CRC_LEN;
    em_get_bus_info(hw);
    if (em_hardware_init(&em)) return 0;
    if (em_read_mac_addr(hw) < 0) { ath_dbg("lan: cannot read the MAC address"); return 0; }
    memcpy(mac, hw->mac_addr, 6);
    if ((mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) { ath_dbg("lan: bad MAC address"); return 0; }
    return em_up();
}
static void em_look(void)                            /* раз в секунду: кабель */
{
    struct em_hw *hw = &em.hw;
    int up = (E1000_READ_REG(hw, STATUS) & E1000_STATUS_LU) != 0;
    if (!up || !link_on) hw->get_link_status = TRUE;
    em_check_for_link(hw);
    up = (E1000_READ_REG(hw, STATUS) & E1000_STATUS_LU) != 0;
    if (up && !link_on) {
        em_get_speed_and_duplex(hw, &em.link_speed, &em.link_duplex);
        if (em.link_speed == SPEED_1000 && hw->mac_type >= em_82571 && hw->mac_type <= em_82580 && hw->mac_type != em_82573 && hw->mac_type != em_82574)
            E1000_WRITE_REG(hw, TARC0, E1000_READ_REG(hw, TARC0) | SPEED_MODE_BIT);
        em_config_collision_dist(hw);
        speed = em.link_speed;
    }
    link_on = up;
}
static int em_tx(const u8 *f, int len)
{
    struct em_tx_desc *d = (struct em_tx_desc *)M->txd + tx_at;
    if (d->lower.data) for (int t = 0; !(d->upper.data & E1000_TXD_STAT_DD); t++) { if (t == 100) return 0; sleep_ms(1); }
    memcpy(M->txb[tx_at], f, len);
    d->buffer_addr = PA(M->txb[tx_at]); d->upper.data = 0;
    d->lower.data = len | E1000_TXD_CMD_EOP | E1000_TXD_CMD_IFCS | E1000_TXD_CMD_RS;
    tx_at = (tx_at + 1) % N; emq.tx.sc_tx_desc_head = tx_at;
    __sync_synchronize();
    E1000_WRITE_REG(&em.hw, TDT(0), tx_at);
    return 1;
}
static int em_rx(u8 *f, int max)
{
    struct em_rx_desc *d = (struct em_rx_desc *)M->rxd + rx_at;
    u8 st = *(volatile u8 *)&d->status;
    if (!(st & E1000_RXD_STAT_DD)) return 0;
    __sync_synchronize();
    int len = d->length, last = st & E1000_RXD_STAT_EOP;
    if (em.hw.mac_type != em_i210 && em.hw.mac_type != em_i350) len -= RXCRC;     /* у этих двух сумму карта отрезала сама */
    if (!last || skip || (d->errors & E1000_RXD_ERR_FRAME_ERR_MASK) || len < 14 || len > BUFSZ) { n_bad++; len = -1; }
    else { if (len > max) len = max; memcpy(f, M->rxb[rx_at], len); n_rx++; }
    skip = !last;
    memset(d, 0, sizeof(*d)); d->buffer_addr = PA(M->rxb[rx_at]);
    __sync_synchronize();
    E1000_WRITE_REG(&em.hw, RDT(0), rx_at);          /* это место — снова карте */
    rx_at = (rx_at + 1) % N;
    return len;
}

/* ---------------- Realtek ---------------- */
static struct rge_softc rge;
#define RV2 (rge.rge_flags & RGE_FLAG_RXDESCV2)
#define TV2 (rge.rge_flags & RGE_FLAG_TXDESCV2)
static volatile u32 *rge_rst(int i) { return RV2 ? &((struct rge_rx_desc_v2 *)M->rxd)[i].rx_qword0.rge_cmdsts : &((struct rge_rx_desc *)M->rxd)[i].hi_qword1.rx_qword4.rge_cmdsts; }
static void rge_give(int i)                          /* место приёма — карте */
{
    if (RV2) { struct rge_rx_desc_v2 *d = (struct rge_rx_desc_v2 *)M->rxd + i; memset(d, 0, sizeof(*d)); d->qword0.rge_addr = PA(M->rxb[i]); }
    else { struct rge_rx_desc *d = (struct rge_rx_desc *)M->rxd + i; memset(d, 0, sizeof(*d)); d->hi_qword0.rge_addr = PA(M->rxb[i]); }
    __sync_synchronize();
    *rge_rst(i) = RGE_RDCMDSTS_OWN | (i == N - 1 ? RGE_RDCMDSTS_EOR : 0) | BUFSZ;
}
static void rge_rings(struct rge_softc *sc)
{
    memset(M, 0, sizeof(*M));
    for (int i = 0; i < N; i++) rge_give(i);
    if (TV2) ((struct rge_tx_desc_v2 *)M->txd)[N - 1].rge_cmdsts = RGE_TDCMDSTS_EOR; else ((struct rge_tx_desc *)M->txd)[N - 1].rge_cmdsts = RGE_TDCMDSTS_EOR;
    rx_at = tx_at = skip = 0;
    RGE_WRITE_4(sc, RGE_RXDESC_ADDR_LO, PA(M->rxd)); RGE_WRITE_4(sc, RGE_RXDESC_ADDR_HI, 0);
    RGE_WRITE_4(sc, RGE_TXDESC_ADDR_LO, PA(M->txd)); RGE_WRITE_4(sc, RGE_TXDESC_ADDR_HI, 0);
}
static void rge_filter(struct rge_softc *sc)         /* себе, всем и групповые */
{
    RGE_WRITE_4(sc, RGE_RXCFG, (RGE_READ_4(sc, RGE_RXCFG) & ~RGE_RXCFG_ALLPHYS) | RGE_RXCFG_INDIV | RGE_RXCFG_BROAD | RGE_RXCFG_MULTI);
    RGE_WRITE_4(sc, RGE_MAR0, 0xffffffff); RGE_WRITE_4(sc, RGE_MAR4, 0xffffffff);
}
static void rge_speed(struct rge_softc *sc)          /* rge_ifmedia_upd: скорость выбирают сами карта и роутер */
{
    RGE_PHY_CLRBIT(sc, 0xa428, 0x0200);
    if (RGE_TYPE_R26(sc) || RGE_TYPE_R27(sc)) RGE_PHY_CLRBIT(sc, 0xa5ea, 0x0007); else RGE_PHY_CLRBIT(sc, 0xa5ea, 0x0001);
    u16 v = rge_read_phy_ocp(sc, 0xa5d4) | RGE_ADV_2500TFDX;
    if (RGE_TYPE_R26(sc) || sc->rge_type == MAC_R27) v |= RGE_ADV_5000TFDX;
    if (sc->rge_type == MAC_R27) v |= RGE_ADV_10000TFDX;
    rge_write_phy(sc, 0, MII_ANAR, ANAR_TX_FD | ANAR_TX | ANAR_10_FD | ANAR_10 | ANAR_PAUSE_ASYM | ANAR_FC);
    rge_write_phy(sc, 0, MII_100T2CR, GTCR_ADV_1000TFDX | GTCR_ADV_1000THDX);
    rge_write_phy_ocp(sc, 0xa5d4, v);
    rge_write_phy(sc, 0, MII_BMCR, BMCR_RESET | BMCR_AUTOEN | BMCR_STARTNEG);
}
static int rge_up(void)
{
    struct rge_softc *sc = &rge;
    RGE_CLRBIT_4(sc, RGE_RXCFG, RGE_RXCFG_ALLPHYS | RGE_RXCFG_INDIV | RGE_RXCFG_MULTI | RGE_RXCFG_BROAD | RGE_RXCFG_RUNT | RGE_RXCFG_ERRPKT);
    if (rge_hw_reset(sc)) return 0;
    RGE_MAC_CLRBIT(sc, 0xc0ac, 0x1f80);
    rge_set_macaddr(sc, mac);
    if (rge_start_chip(sc)) return 0;
    RGE_WRITE_1(sc, RGE_CMD, RGE_CMD_TXENB | RGE_CMD_RXENB);
    RGE_WRITE_4(sc, RGE_IMR, 0);
    link_on = 0; looked = 0;
    return 1;
}
static int rge_start_card(u32 pa, unsigned long regs)
{
    struct rge_softc *sc = &rge;
    static const struct { u32 rev; u8 type, flags; } R[] = {
        { 0x60900000, MAC_R25, 0 }, { 0x64100000, MAC_R25B, 0 }, { 0x64900000, MAC_R26_1, 3 }, { 0x64a00000, MAC_R26_2, 3 },
        { 0x68100000, MAC_R25BP, 1 }, { 0x68800000, MAC_R25D_1, 1 }, { 0x68900000, MAC_R25D_2, 1 }, { 0x6c900000, MAC_R27, 3 } };
    int off, i;
    memset(sc, 0, sizeof(*sc));
    sc->rge_bhandle = regs; sc->sc_tag = pa; sc->sc_nqueues = sc->sc_ntxqs = 1; sc->sc_arpcom.ac_if.if_mtu = 1500;
    u32 rev = RGE_READ_4(sc, RGE_TXCFG) & RGE_TXCFG_HWREV;
    for (i = 0; i < (int)nitems(R) && R[i].rev != rev; i++) ;
    if (i == (int)nitems(R)) { ath_dbg("lan: unknown Realtek chip %08x", rev); return 0; }
    sc->rge_type = R[i].type; sc->rge_flags = R[i].flags;
    if (sc->rge_type == MAC_R27 && (rge_read_mac_ocp(sc, RGE_INT_HW_ID) & RGE_INT_HW_ID_MASK) == 0x07) { ath_dbg("lan: RTL8127 with an optical port is not supported"); return 0; }
    if (pci_get_capability(0, pa, PCI_CAP_PCIEXPRESS, &off, 0))      /* без экономии на шине: она у этих карт рвёт связь */
        pci_conf_write(0, pa, off + PCI_PCIE_LCSR, pci_conf_read(0, pa, off + PCI_PCIE_LCSR) & ~(PCI_PCIE_LCSR_ASPM_L0S | PCI_PCIE_LCSR_ASPM_L1 | PCI_PCIE_LCSR_ECPM));
    rge_get_macaddr(sc, mac);
    if ((mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) { ath_dbg("lan: bad MAC address"); return 0; }
    if (rge_chipinit(sc)) return 0;
    return rge_up();
}
static void rge_look(void)
{
    link_on = rge_get_link_status(&rge);
    if (link_on) { u32 s = RGE_READ_4((&rge), RGE_PHYSTAT); speed = s & RGE_PHYSTAT_10000MBPS ? 10000 : s & RGE_PHYSTAT_5000MBPS ? 5000 : s & (RGE_PHYSTAT_2500MBPS) ? 2500 : s & RGE_PHYSTAT_1000MBPS ? 1000 : s & RGE_PHYSTAT_100MBPS ? 100 : 10; }
}
static int rge_tx(const u8 *f, int len)
{
    struct rge_tx_desc *d1 = (struct rge_tx_desc *)M->txd + tx_at; struct rge_tx_desc_v2 *d2 = (struct rge_tx_desc_v2 *)M->txd + tx_at;
    volatile u32 *st = TV2 ? &d2->rge_cmdsts : &d1->rge_cmdsts;
    for (int t = 0; *st & RGE_TDCMDSTS_OWN; t++) { if (t == 100) return 0; sleep_ms(1); }
    memcpy(M->txb[tx_at], f, len);
    if (TV2) { d2->rge_extsts = 0; d2->rge_addr = PA(M->txb[tx_at]); } else { d1->rge_extsts = 0; d1->rge_addr = PA(M->txb[tx_at]); }
    __sync_synchronize();
    *st = RGE_TDCMDSTS_OWN | RGE_TDCMDSTS_SOF | RGE_TDCMDSTS_EOF | (tx_at == N - 1 ? RGE_TDCMDSTS_EOR : 0) | len;
    __sync_synchronize();
    tx_at = (tx_at + 1) % N;
    RGE_WRITE_2((&rge), RGE_TXSTART, RGE_TXSTART_START);
    return 1;
}
static int rge_rx(u8 *f, int max)
{
    u32 st = *rge_rst(rx_at), sof = rge_rxstatus_mask(&rge, CMDSTS_SOF), eof = rge_rxstatus_mask(&rge, CMDSTS_EOF);
    if (st & RGE_RDCMDSTS_OWN) return 0;
    __sync_synchronize();
    int len = (int)(st & RGE_RDCMDSTS_FRAGLEN) - RXCRC;
    if (!(st & sof) || !(st & eof) || (st & rge_rxstatus_mask(&rge, CMDSTS_RXERRSUM)) || len < 14 || len > BUFSZ) { n_bad++; len = -1; }
    else { if (len > max) len = max; memcpy(f, M->rxb[rx_at], len); n_rx++; }
    rge_give(rx_at);
    rx_at = (rx_at + 1) % N;
    return len;
}

/* ---------------- общее ---------------- */
static void look(int now)
{
    if (!now && looked && timer_ticks() - looked < 100) return;
    looked = timer_ticks() | 1;
    int was = link_on;
    if (kind == 1) em_look(); else if (kind == 3) link_on = igc_look(&speed); else rge_look();
    if (was != link_on) { if (link_on) ath_dbg("lan: cable on, %d Mbit/s", speed); else ath_dbg("lan: cable off"); }
}
/* I225 и I226 */
static const u16 igc_ids[] = { 0x15F2, 0x15F3, 0x15F8, 0x15F7, 0x3100, 0x3101, 0x3102, 0x5502, 0x5503, 0x0D9F, 0x125B, 0x125C, 0x125D, 0x125E };
static int is_igc(int dev) { for (int i = 0; i < (int)nitems(igc_ids); i++) if (igc_ids[i] == dev) return 1; return 0; }
static int igc_card(unsigned long regs, int dev)
{
    struct igc_rings r = { M->rxd, M->txd, M->rxb[0], M->txb[0], N, BUFSZ };
    link_on = 0; looked = 0;
    return igc_start_card(dev, regs, &r, mac);
}
static int igc_rx(u8 *f, int max) { int n = igc_recv(f, max); if (n > 0) n_rx++; else if (n < 0) n_bad++; return n; }
int lan_mem(void) { return sizeof(struct mem); }
int lan_start(u32 pa, int ven, int dev, unsigned long regs, unsigned long flash, void *mem)
{
    M = mem; kind = ven != 0x8086 ? 2 : is_igc(dev) ? 3 : 1;
    if (!(kind == 1 ? em_start_card(pa, regs, flash, dev) : kind == 3 ? igc_card(regs, dev) : rge_start_card(pa, regs))) { kind = 0; return 0; }
    snprintf(name, sizeof(name), "%s (%04x)", kind == 3 ? (dev >> 4 == 0x125 || dev == 0x3102 || dev == 0x5503) ? "Intel I226" : "Intel I225" : kind == 1 ? em.hw.mac_type >= em_pch_spt ? "Intel I219" : em.hw.mac_type == em_pch_lpt ? "Intel I217/I218" : em.hw.mac_type == em_i210 ? "Intel I210/I211" : "Intel PRO/1000" :
        RGE_TYPE_R26(&rge) ? "Realtek RTL8126" : RGE_TYPE_R27(&rge) ? "Realtek RTL8127" : "Realtek RTL8125", dev);
    for (int i = 0; i < 100 && !link_on; i++) { look(1); if (!link_on) sleep_ms(50); }      /* кабель: до 5 с */
    ath_dbg("lan: %s, MAC %02x:%02x:%02x:%02x:%02x:%02x, %s", name, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], link_on ? "cable OK" : "NO CABLE LINK");
    return 1;
}
int lan_again(void) { if (kind == 3) { link_on = 0; looked = 0; return igc_up(); } return kind && (kind == 1 ? em_up() : rge_up()); }
const u8 *lan_addr(void) { return mac; }
const char *lan_title(void) { return name; }
int lan_tx(const u8 *f, int len)
{
    static int fails; u8 s[60];
    if (!kind || len < 14 || len > 1514) return 0;
    look(0);
    if (!link_on) return 0;
    if (len < 60) { memcpy(s, f, len); memset(s + len, 0, 60 - len); f = s; len = 60; }
    if (kind == 1 ? em_tx(f, len) : kind == 3 ? igc_send(f, len) : rge_tx(f, len)) { n_tx++; fails = 0; return 1; }
    n_txerr++;
    if (++fails >= 3) { fails = 0; ath_dbg("lan: frames do not leave the card, starting it again"); lan_again(); }
    return 0;
}
int lan_rx(u8 *f, int max) { if (!kind) return 0; look(0); return kind == 1 ? em_rx(f, max) : kind == 3 ? igc_rx(f, max) : rge_rx(f, max); }
void lan_show(void) { kprintf("%s: %s", name, link_on ? "cable on" : "no cable"); if (link_on) kprintf(", %d Mbit/s", speed); kprintf("\nframes in %u (broken %u), out %u (errors %u)\n", n_rx, n_bad, n_tx, n_txerr); }
