/* ============================================================
   igc.c — (4.7) Intel I225 и I226 (2,5 Гбит/с) для модуля /sys/lan.bin.
   Включение микросхемы — из драйвера igc OpenBSD (igc.inc собран
   скриптом). Здесь — кольца, приём и отправка опросом; общее — в lan.c.
   ============================================================ */
#include "os.h"
#include "igc.h"
#define true 1
#define false 0
#define IGC_WRITE_FLUSH(a) IGC_READ_REG(a, IGC_STATUS)
#define IGC_READ_REG(a, r) bus_space_read_4(0, (unsigned long)(a)->hw_addr, r)
#define IGC_WRITE_REG(a, r, v) bus_space_write_4(0, (unsigned long)(a)->hw_addr, r, v)
#define IGC_READ_REG_ARRAY(a, r, o) IGC_READ_REG(a, (r) + ((o) << 2))
#define IGC_WRITE_REG_ARRAY(a, r, o, v) IGC_WRITE_REG(a, (r) + ((o) << 2), v)
#define DEBUGOUT(...) ((void)0)
#define DEBUGOUT1(...) ((void)0)
#define DEBUGOUT2(...) ((void)0)
#define DEBUGOUT3(...) ((void)0)
#define DEBUGOUT7(...) ((void)0)
#define DEBUGFUNC(f) ((void)0)
#define msec_delay(x) DELAY(1000 * (x))
#include "igc.inc"

static struct igc_hw hw;
static struct igc_rings R;
#define PA(p) ((unsigned long)(p))
#define RX ((union igc_adv_rx_desc *)R.rxd)
#define TX ((union igc_adv_tx_desc *)R.txd)
static int rx_at, tx_at, skip, link;

static void igc_give(int i) { RX[i].read.hdr_addr = 0; RX[i].read.pkt_addr = PA(R.rxb + i * R.size); }
static void igc_quiet(void) { IGC_WRITE_REG(&hw, IGC_EIMC, 0xffffffff); IGC_WRITE_REG(&hw, IGC_EIAC, 0); IGC_WRITE_REG(&hw, IGC_IMC, 0xffffffff); IGC_WRITE_FLUSH(&hw); }
int igc_up(void)                                     /* igc_init: сброс, кольца, приём и отправка */
{
    igc_quiet();
    IGC_WRITE_REG(&hw, IGC_CTRL_EXT, IGC_READ_REG(&hw, IGC_CTRL_EXT) | IGC_CTRL_EXT_DRV_LOAD);
    hw.fc.high_water = (34 << 10) - 2048; hw.fc.low_water = hw.fc.high_water - 16;
    hw.fc.requested_mode = igc_fc_full; hw.fc.pause_time = 0x0680; hw.fc.send_xon = true;
    igc_reset_hw(&hw);
    IGC_WRITE_REG(&hw, IGC_WUC, 0);
    if (igc_init_hw(&hw) < 0) { ath_dbg("lan: I225/I226 did not start"); return 0; }
    IGC_WRITE_REG(&hw, IGC_DMACR, ~IGC_DMACR_DMAC_EN);
    IGC_WRITE_REG(&hw, IGC_VET, ETHERTYPE_VLAN);
    igc_get_phy_info(&hw);
    igc_quiet();
    memset(R.rxd, 0, R.n * 16); memset(R.txd, 0, R.n * 16);
    for (int i = 0; i < R.n; i++) igc_give(i);
    rx_at = tx_at = skip = 0;
    IGC_WRITE_REG(&hw, IGC_TDLEN(0), R.n * 16); IGC_WRITE_REG(&hw, IGC_TDBAH(0), 0); IGC_WRITE_REG(&hw, IGC_TDBAL(0), PA(R.txd));
    IGC_WRITE_REG(&hw, IGC_TDT(0), 0); IGC_WRITE_REG(&hw, IGC_TDH(0), 0);
    IGC_WRITE_REG(&hw, IGC_TXDCTL(0), 0x1f | 1 << 8 | 1 << 16 | 1 << 22 | IGC_TXDCTL_GRAN | IGC_TXDCTL_QUEUE_ENABLE);
    IGC_WRITE_REG(&hw, IGC_TCTL, (IGC_READ_REG(&hw, IGC_TCTL) & ~IGC_TCTL_CT) | IGC_TCTL_PSP | IGC_TCTL_RTLC | IGC_TCTL_EN | IGC_COLLISION_THRESHOLD << IGC_CT_SHIFT);
    u32 rctl = IGC_READ_REG(&hw, IGC_RCTL);
    IGC_WRITE_REG(&hw, IGC_RCTL, rctl & ~IGC_RCTL_EN);
    rctl &= ~(3 << IGC_RCTL_MO_SHIFT | IGC_RCTL_SBP | IGC_RCTL_LPE | IGC_RCTL_VFE | IGC_RCTL_UPE);
    rctl |= IGC_RCTL_EN | IGC_RCTL_BAM | IGC_RCTL_SECRC | IGC_RCTL_MPE;      /* групповые пакеты (mDNS) — все */
    IGC_WRITE_REG(&hw, IGC_RXCSUM, IGC_READ_REG(&hw, IGC_RXCSUM) & ~IGC_RXCSUM_PCSD);
    IGC_WRITE_REG(&hw, IGC_RXDCTL(0), 0);
    IGC_WRITE_REG(&hw, IGC_RDLEN(0), R.n * 16); IGC_WRITE_REG(&hw, IGC_RDBAH(0), 0); IGC_WRITE_REG(&hw, IGC_RDBAL(0), PA(R.rxd));
    IGC_WRITE_REG(&hw, IGC_SRRCTL(0), R.size >> IGC_SRRCTL_BSIZEPKT_SHIFT | IGC_SRRCTL_DESCTYPE_ADV_ONEBUF);
    IGC_WRITE_REG(&hw, IGC_RDH(0), 0); IGC_WRITE_REG(&hw, IGC_RDT(0), 0);
    IGC_WRITE_REG(&hw, IGC_RXDCTL(0), IGC_RXDCTL_QUEUE_ENABLE | 8 | 8 << 8 | 4 << 16);
    IGC_WRITE_REG(&hw, IGC_RCTL, rctl);
    igc_clear_hw_cntrs_base_generic(&hw);
    igc_set_eee_i225(&hw, true, true, true);         /* экономия выключена: eee_disable */
    for (int t = 0; t < 10 && !(IGC_READ_REG(&hw, IGC_RXDCTL(0)) & IGC_RXDCTL_QUEUE_ENABLE); t++) sleep_ms(1);
    __sync_synchronize();
    IGC_WRITE_REG(&hw, IGC_RDT(0), R.n - 1);         /* все места, кроме одного, — карте */
    hw.mac.get_link_status = true; link = 0;
    return 1;
}
int igc_start_card(int dev, unsigned long regs, const struct igc_rings *r, u8 *mac)
{
    memset(&hw, 0, sizeof(hw)); R = *r;
    hw.back = &hw; hw.hw_addr = (void *)regs; hw.device_id = dev;
    igc_set_mac_type(&hw);
    if (igc_setup_init_funcs(&hw, true)) { ath_dbg("lan: I225/I226: the cable chip does not answer"); return 0; }
    hw.mac.autoneg = true; hw.phy.autoneg_wait_to_complete = false;
    hw.phy.autoneg_advertised = ADVERTISE_10_HALF | ADVERTISE_10_FULL | ADVERTISE_100_HALF | ADVERTISE_100_FULL | ADVERTISE_1000_FULL | ADVERTISE_2500_FULL;
    hw.phy.mdix = 0; hw.mac.max_frame_size = ETHER_MAX_LEN;
    hw.dev_spec._i225.eee_disable = true;
    igc_reset_hw(&hw);
    if (igc_validate_nvm_checksum(&hw) < 0 && igc_validate_nvm_checksum(&hw) < 0) ath_dbg("lan: settings checksum of the card is wrong, going on (nothing is written to the card)");
    if (igc_read_mac_addr(&hw) < 0) { ath_dbg("lan: cannot read the MAC address"); return 0; }
    memcpy(mac, hw.mac.addr, 6);
    if ((mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) { ath_dbg("lan: bad MAC address"); return 0; }
    return igc_up();
}
int igc_look(int *speed)                             /* раз в секунду: 1 — кабель есть */
{
    if (!link || !(IGC_READ_REG(&hw, IGC_STATUS) & IGC_STATUS_LU)) hw.mac.get_link_status = true;
    if (hw.mac.get_link_status) igc_check_for_link(&hw);
    int up = (IGC_READ_REG(&hw, IGC_STATUS) & IGC_STATUS_LU) != 0;
    if (up && !link) { u16 s = 0, d = 0; igc_get_speed_and_duplex(&hw, &s, &d); *speed = s; }
    return link = up;
}
int igc_send(const u8 *f, int len)
{
    union igc_adv_tx_desc *d = TX + tx_at;
    if (d->read.cmd_type_len) for (int t = 0; !(*(volatile u32 *)&d->wb.status & IGC_TXD_STAT_DD); t++) { if (t == 100) return 0; sleep_ms(1); }
    u8 *b = R.txb + tx_at * R.size;
    memcpy(b, f, len);
    d->read.buffer_addr = PA(b); d->read.olinfo_status = (u32)len << IGC_ADVTXD_PAYLEN_SHIFT;
    d->read.cmd_type_len = len | IGC_ADVTXD_DTYP_DATA | IGC_ADVTXD_DCMD_DEXT | IGC_ADVTXD_DCMD_EOP | IGC_ADVTXD_DCMD_IFCS | IGC_ADVTXD_DCMD_RS;
    tx_at = (tx_at + 1) % R.n;
    __sync_synchronize();
    IGC_WRITE_REG(&hw, IGC_TDT(0), tx_at);
    return 1;
}
int igc_recv(u8 *f, int max)                         /* 0 — пусто, -1 — испорченный, иначе длина */
{
    u32 st = *(volatile u32 *)&RX[rx_at].wb.upper.status_error;
    if (!(st & IGC_RXD_STAT_DD)) return 0;
    __sync_synchronize();
    int len = RX[rx_at].wb.upper.length, last = st & IGC_RXD_STAT_EOP;      /* сумму карта отрезала сама */
    if (!last || skip || (st & IGC_RXDEXT_STATERR_RXE) || len < 14 || len > R.size) len = -1;
    else { if (len > max) len = max; memcpy(f, R.rxb + rx_at * R.size, len); }
    skip = !last;
    igc_give(rx_at);
    __sync_synchronize();
    IGC_WRITE_REG(&hw, IGC_RDT(0), rx_at);
    rx_at = (rx_at + 1) % R.n;
    return len;
}
