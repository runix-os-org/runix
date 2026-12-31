/* emsoft.h — то, чем em.inc пользуется из структур драйвера OpenBSD: одна очередь, кольца стоят в lan.c */
struct em_seg { bus_addr_t ds_addr; };
struct em_map { struct em_seg dm_segs[1]; };
struct em_dma_alloc { struct em_map *dma_map; };
struct em_softc;
struct em_queue {
    struct em_softc *sc; uint32_t me;
    struct { struct em_dma_alloc sc_tx_dma; struct em_tx_desc *sc_tx_desc_ring; u_int sc_tx_desc_head; uint32_t sc_txd_cmd; } tx;
    struct { struct em_dma_alloc sc_rx_dma; struct em_rx_desc *sc_rx_desc_ring; u_int sc_rx_desc_head; } rx;
};
struct em_softc {
    struct { char dv_xname[16]; } sc_dev; struct em_hw hw; struct em_osdep osdep;
    uint32_t part_num, tx_int_delay, tx_abs_int_delay, rx_int_delay, rx_abs_int_delay, tx_fifo_head, sc_rx_buffer_len; uint16_t link_speed, link_duplex;
    u_int sc_tx_slots, sc_rx_slots; int num_queues, msix, legacy_irq; struct em_queue *queues;
};
#define DEVNAME(sc) "em"
static int em_smart_pwr_down;
/* сетевой процессор Intel EP80579: таких карт в нашем списке (ids.inc) нет, его частям хватит пустышек */
#define gcu_miibus_readreg(...) 0
#define gcu_miibus_writereg(...) 0
#define RTL8211_E_PHY_ID 0x001CC915
#define RGEPHY_CR 0
#define RGEPHY_LC 0
#define RGEPHY_SR 0
#define RGEPHY_PS 0
#define RGEPHY_LC_P2 0
#define RGEPHY_PS_PAGE_2 0
#define RGEPHY_CR_ASSERT_CRS 0
#define RGEPHY_CR_MDI_MASK 0
#define RGEPHY_LC_PULSE_42MS 0
#define RGEPHY_LC_LINK 0
#define RGEPHY_LC_DUPLEX 0
#define RGEPHY_LC_RX 0
