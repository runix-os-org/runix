/* ============================================================
   iwm.c — (4.7) Wi-Fi Intel 2013–2019 годов для Runix:
   3160, 3165, 3168, 7260, 7265, 8260, 8265, 9260, 9560.
   Работа с самой картой (core.inc, iwmreg.h, iwmvar.h) — из драйвера
   iwm OpenBSD, собрано скриптом почти без правок. Здесь — остальное:
   память, прошивка, кольца приёма и передачи, поиск сетей и
   "радио" для wlan.c (сам 802.11 и шифрование — там).
   Карте нужна прошивка Intel (iwm-*.fw): её ищет fw_load.
   Только 2,4 ГГц и скорости b/g (до 54 Мбит/с), как у других карт.
   На настоящей карте пока не проверено (в QEMU таких карт нет).
   ============================================================ */
#include "os.h"
#include "iwmreg.h"
#include "iwmvar.h"

/* ---- память: 160 МБ + 512 КБ (после модуля) .. 164 МБ. Карта Intel в компьютере — значит, Atheros из этого модуля нет ----
   Сначала сюда распаковывается прошивка; её начало (нужные части) остаётся, дальше — буферы. */
#define AREA     (ATH9_BASE + 0x80000)
#define AREA_END (ATH9_BASE + 0x400000)
#define FW_PACK  (AREA_END - 0x70000)                /* сжатый файл, до 448 КБ */
#define HEAP_SZ  0x20000
#define TXBUFS   64
#define RXQ      64                                  /* кадры, которые ждёт wlan.c */
#define FRAME_SZ 2400

const u8 etherbroadcastaddr[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }, etheranyaddr[6];
struct pci_device *iwm_pdev;
int iwm_broken;
static struct iwm_softc sc0;
static struct iwm_node bss;
static unsigned long big_at;
static u8 *heap, *txbuf, *rxbuf;
static struct { u16 len; s8 rssi; } rxq_i[RXQ];
static int rxq_h, rxq_t;
static u32 n_rx, n_bad, n_tx, n_txerr, n_drop;
static struct mbuf rb_m[IWM_RX_BUFS];

static void *big_get(size_t n, size_t align)         /* кольца и буферы: берутся один раз */
{
    unsigned long a = (big_at + align - 1) & ~(unsigned long)(align - 1);
    if (a + n > AREA_END) { ath_dbg("iwm: out of memory (%d bytes)", (int)n); return 0; }
    big_at = a + n;
    memset((void *)a, 0, n);
    return (void *)a;
}
struct hb { u32 size, used; u64 pad; };              /* куча: блоки подряд, 16 байт заголовка */
void *iwm_heap_get(size_t n)
{
    n = (n + 15) & ~15ul;
    for (u8 *p = heap; p < heap + HEAP_SZ; ) {
        struct hb *h = (struct hb *)p;
        if (!h->used) {
            for (struct hb *x; p + 16 + h->size < heap + HEAP_SZ && !(x = (struct hb *)(p + 16 + h->size))->used; ) h->size += 16 + x->size;
            if (h->size >= n) {
                if (h->size >= n + 64) { struct hb *x = (struct hb *)(p + 16 + n); x->size = h->size - n - 16; x->used = 0; h->size = n; }
                h->used = 1;
                memset(p + 16, 0, n);
                return p + 16;
            }
        }
        p += 16 + h->size;
    }
    ath_dbg("iwm: small memory is full (%d)", (int)n);
    return 0;
}
void iwm_heap_put(void *p) { if (p) ((struct hb *)((u8 *)p - 16))->used = 0; }
struct mbuf *iwm_mget(size_t n)
{
    struct mbuf *m = iwm_heap_get(n + 16);
    if (m) { m->m_data = (u8 *)m + 16; m->m_len = n; }
    return m;
}
static int iwm_dma_contig_alloc(bus_dma_tag_t t, struct iwm_dma_info *d, bus_size_t size, bus_size_t align)
{
    (void)t;
    d->vaddr = big_get(size, align);
    if (!d->vaddr) return ENOMEM;
    d->size = size; d->paddr = (unsigned long)d->vaddr;
    return 0;
}

/* ---- ожидание ---- */
static void iwm_poll(struct iwm_softc *sc);
static const void *wait_what; static int wait_hit;
void iwm_woke(const void *what) { if (what == wait_what) wait_hit = 1; }
int iwm_wait_for(const void *what, u32 ms)
{
    const void *was = wait_what; int washit = wait_hit;
    int r = EWOULDBLOCK;
    wait_what = what; wait_hit = 0;
    u32 t0 = timer_ticks();
    for (u32 k = 0; ; k++) {
        iwm_poll(&sc0);
        if (wait_hit) { r = 0; break; }
        if (iwm_broken || (timer_ticks() - t0) * 10 > ms + 10) break;
        if (k < 1000) udelay(20); else sleep_ms(1);
    }
    wait_what = was; wait_hit = washit;
    return r;
}

/* ---- прошивку (сжатую) ядро кладёт в WFW_BUF до включения: wlan.c, wfw_get ---- */
static int fw_given;
void iwm_give(int n) { fw_given = n; }
static int loadfirmware(const char *name, u_char **out, size_t *len)
{
    u8 *t = (u8 *)FW_PACK;
    int n = fw_given;
    if (!n) { ath_dbg("iwm: no firmware file %s.fw: start from the Runix flash drive once", name); return ENOENT; }
    u32 raw; memcpy(&raw, t + 4, 4);
    if (memcmp(t, "RXZ1", 4) || raw < 1000 || raw > FW_PACK - AREA - 0x10000 || rx_unpack(t, n, (u8 *)AREA, FW_PACK - AREA) != (int)raw) { ath_dbg("iwm: %s.fw is broken", name); return EINVAL; }
    *out = (u_char *)AREA; *len = raw;
    return 0;
}

static void iwm_got_frame(struct iwm_softc *sc, void *data, size_t max);
static void iwm_rx_tx_cmd(struct iwm_softc *sc, struct iwm_rx_packet *pkt, struct iwm_rx_data *data);
static void iwm_reset_tx_ring(struct iwm_softc *sc, struct iwm_tx_ring *r);
static void iwm_reset_rx_ring(struct iwm_softc *sc, struct iwm_rx_ring *r);
static void iwm_endscan(struct iwm_softc *sc) { sc->sc_flags &= ~(IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN); }
#define SYNC_RESP_STRUCT(v, pkt) do { v = (void *)((pkt) + 1); } while (0)
#include "core.inc"

/* ---- кольца ---- */
static int rings_alloc(struct iwm_softc *sc)
{
    static struct iwm_dma_info spare;                /* очереди, которыми не пользуемся */
    int dqa = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT) != 0;
    if (iwm_dma_contig_alloc(0, &sc->fw_dma, IWM_FH_MEM_TB_MAX_LENGTH, 16) || iwm_dma_contig_alloc(0, &sc->kw_dma, 4096, 4096) ||
        iwm_dma_contig_alloc(0, &sc->ict_dma, IWM_ICT_SIZE, 4096) ||
        iwm_dma_contig_alloc(0, &sc->sched_dma, nitems(sc->txq) * sizeof(struct iwm_agn_scd_bc_tbl), 1024) ||
        iwm_dma_contig_alloc(0, &spare, IWM_TX_RING_COUNT * sizeof(struct iwm_tfd), 256)) return ENOMEM;
    for (int q = 0; q < nitems(sc->txq); q++) {
        struct iwm_tx_ring *r = &sc->txq[q];
        r->qid = q;
        r->desc_dma = spare; r->desc = spare.vaddr;
        if (q != (dqa ? IWM_DQA_CMD_QUEUE : IWM_CMD_QUEUE) && q != (dqa ? IWM_DQA_MIN_MGMT_QUEUE : 0)) continue;
        if (iwm_dma_contig_alloc(0, &r->desc_dma, IWM_TX_RING_COUNT * sizeof(struct iwm_tfd), 256) ||
            iwm_dma_contig_alloc(0, &r->cmd_dma, IWM_TX_RING_COUNT * sizeof(struct iwm_device_cmd), 16)) return ENOMEM;
        r->desc = r->desc_dma.vaddr; r->cmd = r->cmd_dma.vaddr;
        r->data = big_get(IWM_TX_RING_COUNT * sizeof(struct iwm_tx_data), 16);
        if (!r->data) return ENOMEM;
        for (int i = 0; i < IWM_TX_RING_COUNT; i++) {
            r->data[i].cmd_paddr = r->cmd_dma.paddr + i * sizeof(struct iwm_device_cmd);
            r->data[i].scratch_paddr = r->data[i].cmd_paddr + sizeof(struct iwm_cmd_header) + offsetof(struct iwm_tx_cmd, scratch);
        }
    }
    struct iwm_rx_ring *rx = &sc->rxq;
    int count = sc->sc_mqrx_supported ? IWM_RX_MQ_RING_COUNT : IWM_RX_RING_COUNT;
    if (iwm_dma_contig_alloc(0, &rx->free_desc_dma, count * (sc->sc_mqrx_supported ? 8 : 4), 256) ||
        iwm_dma_contig_alloc(0, &rx->stat_dma, sizeof(*rx->stat), 16) || iwm_dma_contig_alloc(0, &rx->used_desc_dma, count * 4, 256)) return ENOMEM;
    rx->desc = rx->free_desc_dma.vaddr; rx->stat = rx->stat_dma.vaddr;
    u8 *b = big_get(IWM_RX_BUFS * IWM_RBUF_SIZE, 4096);
    txbuf = big_get(TXBUFS * FRAME_SZ, 16);
    rxbuf = big_get(RXQ * FRAME_SZ, 16);
    if (!b || !txbuf || !rxbuf) return ENOMEM;
    for (int i = 0; i < IWM_RX_BUFS; i++) rb_m[i].m_data = b + i * IWM_RBUF_SIZE;
    /* мест в кольце больше, чем буферов: буфер i % IWM_RX_BUFS. Карте отдаём не дальше IWM_RX_BUFS вперёд (rx_ring) */
    for (int i = 0; i < count; i++) {
        unsigned long a = (unsigned long)rb_m[i % IWM_RX_BUFS].m_data;
        rx->data[i].m = &rb_m[i % IWM_RX_BUFS];
        if (sc->sc_mqrx_supported) ((uint64_t *)rx->desc)[i] = a; else ((u32 *)rx->desc)[i] = a >> 8;
    }
    return 0;
}
static void iwm_reset_rx_ring(struct iwm_softc *sc, struct iwm_rx_ring *r) { (void)sc; r->cur = 0; if (r->stat) memset(r->stat, 0, sizeof(*r->stat)); }
static void iwm_reset_tx_ring(struct iwm_softc *sc, struct iwm_tx_ring *r)
{
    for (int i = 0; r->data && i < IWM_TX_RING_COUNT; i++) {
        if (r->data[i].m && r->qid == sc->cmdqid) m_freem(r->data[i].m);     /* в очереди кадров m — просто отметка */
        r->data[i].m = 0;
    }
    if (r->desc) memset(r->desc, 0, r->desc_dma.size);
    sc->qfullmsk &= ~(1u << r->qid); sc->qenablemsk &= ~(1u << r->qid);
    if (r->qid == sc->cmdqid && r->queued > 0 && sc->sc_device_family == IWM_DEVICE_FAMILY_7000) iwm_nic_unlock(sc);
    r->queued = r->cur = r->tail = 0;
}

/* ---- ошибка прошивки: главное из её журнала ---- */
static void fw_died(struct iwm_softc *sc, const char *what, u32 c)
{
    u32 e[16];
    if (iwm_broken) return;
    iwm_broken = 1;
    ath_dbg("iwm: %s (%08x), last command 0x%x", what, c, sc->txq[sc->cmdqid].cmd ? sc->txq[sc->cmdqid].cmd[(sc->txq[sc->cmdqid].cur - 1) & 255].hdr.code : 0);
    if (sc->sc_uc.uc_error_event_table >= 0x800000 && !iwm_read_mem(sc, sc->sc_uc.uc_error_event_table, e, 16) && e[0])
        ath_dbg("iwm: error %08x %s, data %08x %08x %08x, link %08x", e[1], iwm_desc_lookup(e[1]), e[7], e[8], e[9], e[4]);
    if (sc->sc_uc.uc_umac_error_event_table >= 0x800000 && !iwm_read_mem(sc, sc->sc_uc.uc_umac_error_event_table, e, 9) && e[0])
        ath_dbg("iwm: umac error %08x %s, data %08x %08x %08x", e[1], iwm_desc_lookup(e[1]), e[6], e[7], e[8]);
}
static void rx_ring(struct iwm_softc *sc)
{
    int count = sc->sc_mqrx_supported ? IWM_RX_MQ_RING_COUNT : IWM_RX_RING_COUNT, any = 0;
    int hw = *(volatile u16 *)&sc->rxq.stat->closed_rb_num & 0xFFF & (count - 1);
    mb();
    while (sc->rxq.cur != hw) {
        struct iwm_rx_data *d = &sc->rxq.data[sc->rxq.cur];
        iwm_rx_pkt(sc, d);
        ((struct iwm_rx_packet *)d->m->m_data)->len_n_flags = htole32(IWM_FH_RSCSR_FRAME_INVALID);
        sc->rxq.cur = (sc->rxq.cur + 1) % count;
        any = 1;
    }
    if (any) IWM_WRITE(sc, sc->sc_mqrx_supported ? IWM_RFH_Q0_FRBDCB_WIDX_TRG : IWM_FH_RSCSR_CHNL0_WPTR, ((sc->rxq.cur + IWM_RX_BUFS - 8) & (count - 1)) & ~7);
}
/* посмотреть, что скажет карта (вместо iwm_intr) */
static void iwm_poll(struct iwm_softc *sc)
{
    static int inside;
    if (inside || !sc->sc_sh || !sc->rxq.stat) return;
    inside = 1;
    u32 r1 = IWM_READ(sc, IWM_CSR_INT), r2 = IWM_READ(sc, IWM_CSR_FH_INT_STATUS);
    if (r1 == 0xFFFFFFFF || (r1 & 0xFFFFFFF0) == 0xA5A5A5A0) { if (!iwm_broken) ath_dbg("iwm: the card is gone (%08x)", r1); iwm_broken = 1; goto out; }
    if (r1) IWM_WRITE(sc, IWM_CSR_INT, r1);
    if (r1 & IWM_CSR_INT_BIT_RF_KILL) { iwm_check_rfkill(sc); if (sc->sc_flags & IWM_FLAG_RFKILL) { ath_dbg("iwm: Wi-Fi is switched off by the button"); iwm_broken = 1; } }
    if (r1 & IWM_CSR_INT_BIT_SW_ERR) { fw_died(sc, "firmware stopped", r1); goto out; }
    if (r1 & IWM_CSR_INT_BIT_HW_ERR) { fw_died(sc, "hardware error", r1); goto out; }
    if ((r1 & IWM_CSR_INT_BIT_FH_TX) || (r2 & IWM_CSR_FH_INT_TX_MASK)) {
        IWM_WRITE(sc, IWM_CSR_FH_INT_STATUS, IWM_CSR_FH_INT_TX_MASK);
        sc->sc_fw_chunk_done = 1;
        wakeup(&sc->sc_fw);
    }
    if (r2 & IWM_CSR_FH_INT_RX_MASK) IWM_WRITE(sc, IWM_CSR_FH_INT_STATUS, IWM_CSR_FH_INT_RX_MASK);
    if (sc->sc_fw_chunk_done) rx_ring(sc);           /* пока прошивка не загружена, кольца приёма нет */
out:
    inside = 0;
}

/* ---- точки доступа, которые слышно: маяки говорят, как часто и когда (нужно прошивке) ---- */
#define SEEN 32
static struct seen { u8 mac[6], tsf[8], dtim_n, dtim_per, erp, valid; u16 intval; u32 stamp; } seen[SEEN];
static void saw_beacon(const u8 *f, int n, u32 stamp)
{
    static int next;
    struct seen *s = 0;
    if (n < 36) return;
    for (int i = 0; i < SEEN; i++) if (seen[i].valid && !memcmp(seen[i].mac, f + 16, 6)) s = &seen[i];
    if (!s) { s = &seen[next++ % SEEN]; memset(s, 0, sizeof(*s)); s->valid = 1; memcpy(s->mac, f + 16, 6); }
    memcpy(s->tsf, f + 24, 8); s->stamp = stamp; s->intval = f[32] | f[33] << 8;
    for (int p = 36; p + 2 <= n && p + 2 + f[p + 1] <= n; p += 2 + f[p + 1]) {
        if (f[p] == 5 && f[p + 1] >= 4) { s->dtim_n = f[p + 2]; s->dtim_per = f[p + 3]; }
        if (f[p] == 42 && f[p + 1] >= 1) s->erp = f[p + 2];
    }
}
static void take_seen(struct iwm_softc *sc)          /* про нашу точку -> в bss */
{
    struct ieee80211_node *ni = &bss.in_ni;
    for (int i = 0; i < SEEN; i++) if (seen[i].valid && !memcmp(seen[i].mac, ni->ni_macaddr, 6)) {
        memcpy(ni->ni_tstamp, seen[i].tsf, 8); ni->ni_rstamp = seen[i].stamp;
        ni->ni_intval = seen[i].intval; ni->ni_dtimcount = seen[i].dtim_n; ni->ni_dtimperiod = seen[i].dtim_per;
        sc->sc_ic.ic_flags = IEEE80211_F_SHSLOT | (seen[i].erp & 2 ? IEEE80211_F_USEPROT : 0);
    }
    if (!ni->ni_intval) ni->ni_intval = 100;
}

/* ---- приём ---- */
static void iwm_got_frame(struct iwm_softc *sc, void *data, size_t max)
{
    u8 *f; u32 len, stamp, st; int rssi, pad = 0;
    if (sc->sc_mqrx_supported) {
        struct iwm_rx_mpdu_desc *d = data;
        if (max < sizeof(*d)) return;
        st = d->status; len = d->mpdu_len; f = (u8 *)data + sizeof(*d);
        if (len > max - sizeof(*d)) { n_bad++; return; }
        rssi = iwm_rxmq_get_signal_strength(sc, d); stamp = d->v1.gp2_on_air_rise;
        pad = d->mac_flags2 & IWM_RX_MPDU_MFLG2_PAD ? 2 : 0;
        if (d->mac_flags2 & IWM_RX_MPDU_MFLG2_AMSDU) return;            /* склеенных кадров мы не просим */
    } else {
        struct iwm_rx_mpdu_res_start *r = data;
        if (max < sizeof(*r) + 4) return;
        len = r->byte_count; f = (u8 *)data + sizeof(*r);
        if (len > max - sizeof(*r) - 4 || sc->sc_last_phy_info.cfg_phy_cnt > 20) { n_bad++; return; }
        memcpy(&st, f + len, 4);
        rssi = iwm_get_signal_strength(sc, &sc->sc_last_phy_info); stamp = sc->sc_last_phy_info.system_timestamp;
    }
    if (!(st & IWM_RX_MPDU_RES_STATUS_CRC_OK) || !(st & IWM_RX_MPDU_RES_STATUS_OVERRUN_OK)) { n_bad++; return; }
    if (len < 24 || (f[0] & 0x0C) == 0x04) return;
    n_rx++;
    if ((f[0] & 0xFC) == 0x80 || (f[0] & 0xFC) == 0x50) saw_beacon(f, len, stamp);
    int nt = (rxq_t + 1) % RXQ;
    if (len > FRAME_SZ || nt == rxq_h) { n_drop++; return; }
    u8 *to = rxbuf + rxq_t * FRAME_SZ;
    if (pad) {                                       /* 9000: после заголовка (и IV) стоят 2 лишних байта */
        u32 h = ((f[1] & 3) == 3 ? 30 : 24) + ((f[0] & 0x8C) == 0x88 ? 2 : 0) + ((st & IWM_RX_MPDU_RES_STATUS_SEC_ENC_MSK) == IWM_RX_MPDU_RES_STATUS_SEC_CCM_ENC ? 8 : 0);
        if (len < h + 2) return;
        memcpy(to, f, h); memcpy(to + h, f + h + 2, len - h - 2); len -= 2;
    } else memcpy(to, f, len);
    rxq_i[rxq_t].len = len; rxq_i[rxq_t].rssi = rssi < -127 ? -127 : rssi > 0 ? 0 : rssi;
    rxq_t = nt;
}

/* ---- передача ---- */
static int curch = 1, run_on;                        /* run_on: вступили в сеть */
static int rt_n, rt_bad, rt_want;                    /* скорость: сколько кадров, сколько повторов */
static void iwm_rx_tx_cmd(struct iwm_softc *sc, struct iwm_rx_packet *pkt, struct iwm_rx_data *data)
{
    struct iwm_tx_resp *r = (void *)pkt->data;
    int q = pkt->hdr.qid & 0x7F;
    u32 ssn;
    (void)data;
    if (q >= nitems(sc->txq) || !sc->txq[q].data || q == sc->cmdqid || iwm_rx_packet_len(pkt) < sizeof(*r) + 4 || r->frame_count > 1) return;
    struct iwm_tx_ring *ring = &sc->txq[q];
    int s = r->status.status & IWM_TX_STATUS_MSK;
    if (s != IWM_TX_STATUS_SUCCESS && s != IWM_TX_STATUS_DIRECT_DONE) n_txerr++;
    rt_n++; rt_bad += r->failure_frame;
    memcpy(&ssn, (u8 *)&r->status + r->frame_count * sizeof(r->status), 4);
    for (int to = ssn & 0xFFF & (IWM_TX_RING_COUNT - 1), k = 0; ring->tail != to && k < IWM_TX_RING_COUNT; k++) {
        struct iwm_tx_data *d = &ring->data[ring->tail];
        if (d->m) { iwm_reset_sched(sc, q, ring->tail, IWM_STATION_ID); d->m = 0; ring->queued--; }
        ring->tail = (ring->tail + 1) % IWM_TX_RING_COUNT;
    }
    wakeup(ring);
}
static int send_frame(struct iwm_softc *sc, const u8 *f, int len)
{
    int q = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ? IWM_DQA_MIN_MGMT_QUEUE : 0;
    struct iwm_tx_ring *r = &sc->txq[q];
    if (r->queued >= TXBUFS - 2) iwm_wait_for(r, 50);
    if (r->queued >= TXBUFS - 2 || iwm_broken) { n_txerr++; return 0; }
    int i = r->cur, type = f[0] & 0x0C, many = f[4] & 1, h = 24;
    struct iwm_tfd *desc = &r->desc[i];
    struct iwm_device_cmd *cmd = &r->cmd[i];
    struct iwm_tx_cmd *tx = (void *)cmd->data;
    u8 *b = txbuf + i % TXBUFS * FRAME_SZ;
    memset(desc, 0, sizeof(*desc)); memset(cmd, 0, sizeof(*cmd));
    cmd->hdr.code = IWM_TX_CMD; cmd->hdr.qid = q; cmd->hdr.idx = i;
    tx->rts_retry_limit = IWM_RTS_DFAULT_RETRY_LIMIT; tx->data_retry_limit = IWM_LOW_RETRY_LIMIT;
    u32 fl = IWM_TX_CMD_FLG_BT_DIS | IWM_TX_CMD_FLG_SEQ_CTL;
    if (many || type != 8 || !run_on) {              /* служебные и "для всех" — 1 Мбит/с */
        tx->rate_n_flags = iwm_valid_siso_ant_rate_mask(sc) | IWM_RATE_MCS_CCK_MSK | iwm_rates[IWM_RIDX_CCK].plcp;
        tx->data_retry_limit = IWM_MGMT_DFAULT_RETRY_LIMIT;
    } else fl |= IWM_TX_CMD_FLG_STA_RATE;            /* по таблице скоростей (iwm_setrates) */
    if (!many) fl |= IWM_TX_CMD_FLG_ACK;
    if (type == 8 && !many && (sc->sc_ic.ic_flags & IEEE80211_F_USEPROT)) fl |= IWM_TX_CMD_FLG_PROT_REQUIRE;
    tx->sta_id = IWM_STATION_ID;
    tx->pm_frame_timeout = type ? 0 : (f[0] & 0xF0) == 0 || (f[0] & 0xF0) == 0x20 ? 3 : 2;
    tx->len = len; tx->tid_tspec = type == 8 ? IWM_TID_NON_QOS : IWM_MAX_TID_COUNT;
    tx->life_time = IWM_TX_CMD_LIFE_TIME_INFINITE;
    tx->dram_lsb_ptr = r->data[i].scratch_paddr; tx->dram_msb_ptr = iwm_get_dma_hi_addr(r->data[i].scratch_paddr);
    tx->tx_flags = fl;
    memcpy((u8 *)(tx + 1), f, h);
    memcpy(b, f + h, len - h);
    unsigned long c = r->data[i].cmd_paddr;
    u32 rest = sizeof(struct iwm_cmd_header) + sizeof(*tx) + h - 16;
#define TB(k, a, n) do { u32 lo_ = (u32)(a); memcpy(&desc->tbs[k].lo, &lo_, 4); desc->tbs[k].hi_n_len = (u16)(iwm_get_dma_hi_addr(a) | (n) << 4); } while (0)
    TB(0, c, 16); TB(1, c + 16, rest);
    if (len > h) TB(2, (unsigned long)b, len - h);
    desc->num_tbs = len > h ? 3 : 2;
    r->data[i].m = &rb_m[0];                         /* отметка "в пути" */
    mb();
    iwm_update_sched(sc, q, i, tx->sta_id, len);
    r->cur = (r->cur + 1) % IWM_TX_RING_COUNT; r->queued++;
    IWM_WRITE(sc, IWM_HBUS_TARG_WRPTR, q << 8 | r->cur);
    n_tx++;
    return 1;
}
static void rate_step(struct iwm_softc *sc)          /* много повторов — медленнее, мало — быстрее */
{
    if (!run_on || rt_n < 40) return;
    int was = bss.in_ni.ni_txrate, r = was;
    if (rt_bad * 3 > rt_n) { if (r > 0) r--; rt_want = 0; }
    else if (rt_bad * 10 < rt_n && ++rt_want >= 3) { if (r < bss.in_ni.ni_rates.rs_nrates - 1) r++; rt_want = 0; }
    rt_n = rt_bad = 0;
    if (r != was) { bss.in_ni.ni_txrate = r; iwm_setrates(&bss, 1); }
}

/* ---- включить карту и прошивку ---- */
static int start_all(struct iwm_softc *sc)
{
    int err;
    iwm_broken = 0; run_on = 0; rxq_h = rxq_t = 0;
    sc->sc_flags = 0; bss.in_phyctxt = 0; bss.tfd_queue_msk = 0; bss.tid_disable_ampdu = 0xFFFF;
    for (int i = 0; i < IWM_TX_RING_COUNT; i++) { iwm_heap_put(sc->sc_cmd_resp_pkt[i]); sc->sc_cmd_resp_pkt[i] = 0; }
    sc->sc_generation++;
    if ((err = iwm_start_hw(sc))) { ath_dbg("iwm: the card does not start (%d)", err); return err; }
    if (sc->sc_flags & IWM_FLAG_RFKILL) { ath_dbg("iwm: Wi-Fi is switched off by the button"); return EPERM; }
    if ((err = iwm_init_hw(sc)) || iwm_broken) { ath_dbg("iwm: the firmware does not start (%d)", err); iwm_stop_device(sc); return err ? err : EIO; }
    return 0;
}
static int restart(void) { iwm_stop_device(&sc0); iwm_broken = 0; sleep_ms(20); int e = start_all(&sc0); if (e) iwm_broken = 1; return e; }

static const struct { u16 dev; const char *fw, *name; u8 fam, hostint, sdp, integ; u16 xtal; } cards[] = {
    { 0x08B3, "iwm-3160-17", "3160", 1, 1, 0, 0, 0 }, { 0x08B4, "iwm-3160-17", "3160", 1, 1, 0, 0, 0 },
    { 0x3165, "iwm-7265D-29", "3165", 1, 0, 0, 0, 0 }, { 0x3166, "iwm-7265D-29", "3165", 1, 0, 0, 0, 0 },
    { 0x24FB, "iwm-3168-29", "3168", 1, 0, 1, 0, 0 },
    { 0x08B1, "iwm-7260-17", "7260", 1, 1, 0, 0, 0 }, { 0x08B2, "iwm-7260-17", "7260", 1, 1, 0, 0, 0 },
    { 0x095A, "iwm-7265-17", "7265", 1, 0, 0, 0, 0 }, { 0x095B, "iwm-7265-17", "7265", 1, 0, 0, 0, 0 },
    { 0x24F3, "iwm-8000C-36", "8260", 2, 0, 0, 0, 0 }, { 0x24F4, "iwm-8000C-36", "8260", 2, 0, 0, 0, 0 },
    { 0x24FD, "iwm-8265-36", "8265", 2, 0, 0, 0, 0 },
    { 0x2526, "iwm-9260-46", "9260", 3, 0, 0, 0, 0 },
    { 0x9DF0, "iwm-9000-46", "9560", 3, 0, 0, 1, 650 }, { 0xA370, "iwm-9000-46", "9560", 3, 0, 0, 1, 650 }, { 0x31DC, "iwm-9000-46", "9560", 3, 0, 0, 1, 670 },
};
static int attach(struct iwm_softc *sc, const char **name)
{
    int k = -1, err;
    for (int i = 0; i < nitems(cards); i++) if (cards[i].dev == iwm_pdev->device) k = i;
    if (k < 0) return ENODEV;
    *name = cards[k].name;
    memset(sc, 0, sizeof(*sc)); memset(&bss, 0, sizeof(bss));
    sc->sc_cap_off = pci_find_capability(iwm_pdev, 0x10);
    if (!sc->sc_cap_off) { ath_dbg("iwm: not a PCIe card"); return ENODEV; }
    ath_pci_wr(iwm_pdev, 0x40, ath_pci_rd(iwm_pdev, 0x40) & ~0xFF00u);     /* RETRY_TIMEOUT: не мешать экономии процессора */
    sc->sc_sh = (unsigned long)pci_ioremap(iwm_pdev, iwm_pdev->membase, 0x2000);
    sc->sc_fwname = cards[k].fw; sc->sc_device_family = cards[k].fam;
    sc->host_interrupt_operation_mode = cards[k].hostint;
    sc->nvm_type = cards[k].fam == 1 ? cards[k].sdp ? IWM_NVM_SDP : IWM_NVM : IWM_NVM_EXT;
    sc->sc_fwdmasegsz = cards[k].fam == 1 ? IWM_FWDMASEGSZ : IWM_FWDMASEGSZ_8000;
    sc->sc_nvm_max_section_size = cards[k].fam == 1 ? 16384 : 32768;
    sc->sc_mqrx_supported = cards[k].fam == 3; sc->sc_integrated = cards[k].integ; sc->sc_xtal_latency = cards[k].xtal;
    if (iwm_pdev->device == 0x31DC) sc->sc_extra_phy_config = IWM_FW_PHY_CFG_SHARED_CLK;
    struct ieee80211com *ic = &sc->sc_ic;
    static const u8 g[12] = { 0x82, 0x84, 0x8B, 12, 18, 0x96, 24, 36, 48, 72, 96, 108 };
    ic->ic_if.if_softc = sc; ic->ic_opmode = IEEE80211_M_STA; ic->ic_bss = &bss.in_ni; ic->ic_flags = IEEE80211_F_SHSLOT;
    ic->ic_sup_rates[IEEE80211_MODE_11G].rs_nrates = 12; memcpy(ic->ic_sup_rates[IEEE80211_MODE_11G].rs_rates, g, 12);
    bss.in_ni.ni_ic = ic; bss.in_ni.ni_rates = ic->ic_sup_rates[IEEE80211_MODE_11G]; bss.in_ni.ni_intval = 100;
    static const struct ieee80211_edca_ac_params ac[4] = { { 4, 10, 3, 0 }, { 4, 10, 7, 0 }, { 3, 4, 2, 94 }, { 2, 3, 2, 47 } };
    memcpy(ic->ic_edca_ac, ac, sizeof(ac));

    sc->sc_hw_rev = IWM_READ(sc, IWM_CSR_HW_REV);
    if (sc->sc_device_family >= IWM_DEVICE_FAMILY_8000) {     /* номер ревизии: новый вид -> старый */
        sc->sc_hw_rev = (sc->sc_hw_rev & 0xFFF0) | (IWM_CSR_HW_REV_STEP(sc->sc_hw_rev << 2) << 2);
        if (iwm_prepare_card_hw(sc)) { ath_dbg("iwm: the card is busy (used by the computer's firmware)"); return EIO; }
        IWM_SETBITS(sc, IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
        DELAY(2);
        if (!iwm_poll_bit(sc, IWM_CSR_GP_CNTRL, IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, 25000) || !iwm_nic_lock(sc)) { ath_dbg("iwm: the card does not wake up"); return EIO; }
        u32 v = iwm_read_prph(sc, IWM_WFPM_CTRL_REG);
        iwm_write_prph(sc, IWM_WFPM_CTRL_REG, v | IWM_ENABLE_WFPM);
        v = iwm_read_prph(sc, IWM_AUX_MISC_REG);
        if (((v >> IWM_HW_STEP_LOCATION_BITS) & 0xF) == 3) sc->sc_hw_rev = (sc->sc_hw_rev & 0xFFFFFFF3) | IWM_SILICON_C_STEP << 2;
        iwm_nic_unlock(sc);
    }
    ath_dbg("iwm: Intel %s, revision %x", *name, sc->sc_hw_rev);
    if ((err = iwm_read_firmware(sc))) return err;
    /* от файла нужны части для запуска и работы; дальше (сон, запись эфира) — место под буферы */
    big_at = AREA + 256;
    for (int t = IWM_UCODE_TYPE_REGULAR; t <= IWM_UCODE_TYPE_INIT; t++)
        for (int i = 0; i < sc->sc_fw.fw_sects[t].fw_count; i++) {
            unsigned long e = (unsigned long)sc->sc_fw.fw_sects[t].fw_sect[i].fws_data + sc->sc_fw.fw_sects[t].fw_sect[i].fws_len;
            if (e > big_at) big_at = e;
        }
    if (!(heap = big_get(HEAP_SZ, 16))) return ENOMEM;
    ((struct hb *)heap)->size = HEAP_SZ - 16;
    if ((err = rings_alloc(sc))) return err;
    IWM_WRITE(sc, IWM_CSR_INT, 0xFFFFFFFF);
    /* первый запуск — прочитать адрес карты и каналы */
    if ((err = iwm_prepare_card_hw(sc)) || (err = iwm_start_hw(sc))) { ath_dbg("iwm: the card does not start (%d)", err); return err; }
    err = iwm_run_init_mvm_ucode(sc, 1);
    iwm_stop_device(sc);
    if (err) { ath_dbg("iwm: the firmware does not start (%d)", err); return err; }
    for (int c = 14; c <= IEEE80211_CHAN_MAX; c++) ic->ic_channels[c].ic_flags = 0;
    ath_dbg("iwm: firmware %s, memory left %d KB", sc->sc_fwver, (int)((AREA_END - big_at) >> 10));
    return start_all(sc);
}

/* ---- сети ---- */
static int do_scan(struct iwm_softc *sc)
{
    static u32 last;
    if ((sc->sc_flags & IWM_FLAG_SCANNING) || (last && timer_ticks() - last < 200)) return 1;
    int bg = (sc->sc_flags & IWM_FLAG_STA_ACTIVE) != 0;
    int e = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_UMAC_SCAN) ? iwm_umac_scan(sc, bg) : iwm_lmac_scan(sc, bg);
    if (e) { ath_dbg("iwm: scan did not start (%d)", e); return 0; }
    sc->sc_flags |= IWM_FLAG_SCANNING; last = timer_ticks() | 1;
    return 1;
}
static void drop_link(struct iwm_softc *sc)          /* уйти из сети (iwm_run_stop без склейки кадров + iwm_deauth) */
{
    if (run_on) {
        run_on = 0;
        iwm_sf_config(sc, IWM_SF_INIT_OFF);
        iwm_disable_beacon_filter(sc);
        if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) iwm_update_quotas(sc, &bss, 0);
        iwm_mac_ctxt_cmd(sc, &bss, IWM_FW_CTXT_ACTION_MODIFY, 0);
        iwm_led_disable(sc);
    }
    if ((sc->sc_flags & (IWM_FLAG_STA_ACTIVE | IWM_FLAG_BINDING_ACTIVE | IWM_FLAG_MAC_ACTIVE)) && iwm_deauth(sc)) iwm_broken = 1;
    bss.in_ni.ni_associd = 0;
}
static int join(struct iwm_softc *sc, const u8 *ap)  /* знакомство: настроить прошивку на точку и канал */
{
    if (!sc->sc_ic.ic_channels[curch].ic_flags) { ath_dbg("iwm: channel %d is not allowed for this card", curch); return 0; }
    if ((sc->sc_flags & IWM_FLAG_STA_ACTIVE) && !run_on && !memcmp(bss.in_macaddr, ap, 6) && bss.in_ni.ni_chan == &sc->sc_ic.ic_channels[curch]) {
        iwm_protect_session(sc, &bss, bss.in_ni.ni_intval * 9, bss.in_ni.ni_intval / 2);
        return 1;
    }
    for (int k = 0; k < 30 && (sc->sc_flags & IWM_FLAG_SCANNING); k++) { if (!k) iwm_scan_abort(sc); iwm_poll(sc); sleep_ms(10); }
    sc->sc_flags &= ~IWM_FLAG_SCANNING;
    drop_link(sc);
    if (iwm_broken && restart()) return 0;
    memcpy(bss.in_ni.ni_macaddr, ap, 6);
    bss.in_ni.ni_chan = &sc->sc_ic.ic_channels[curch]; bss.in_ni.ni_txrate = 0; bss.in_ni.ni_dtimperiod = 0; bss.in_ni.ni_intval = 0;
    take_seen(sc);
    int e = iwm_auth(sc);
    if (e || iwm_broken) { ath_dbg("iwm: cannot tune to the network (%d)", e); iwm_broken = 1; return 0; }
    return 1;
}
static int i_tx(const u8 *f, int len)
{
    struct iwm_softc *sc = &sc0;
    u8 fc = f[0];
    if (len < 24 || len > FRAME_SZ) return 0;
    if (iwm_broken) { static u32 t; if (t && timer_ticks() - t < 300) return 0; t = timer_ticks() | 1; ath_dbg("iwm: starting the card again"); if (restart()) return 0; }
    iwm_poll(sc);
    if (fc == 0x40) {                                /* "кто здесь?": прошивка сама обходит все каналы */
        int ok = curch == 1 || !(sc->sc_flags & IWM_FLAG_SCANNING) ? do_scan(sc) : 1;
        if (curch >= 13) for (int k = 0; k < 250 && (sc->sc_flags & IWM_FLAG_SCANNING) && !iwm_broken; k++) { iwm_poll(sc); sleep_ms(10); }
        return ok;
    }
    if (fc == 0xB0 && !join(sc, f + 4)) return 0;
    if (!(sc->sc_flags & IWM_FLAG_STA_ACTIVE)) return 0;
    int ok = send_frame(sc, f, len);
    if (fc == 0xC0 || fc == 0xA0) { for (int k = 0; k < 5; k++) { sleep_ms(10); iwm_poll(sc); } drop_link(sc); }
    iwm_poll(sc);
    rate_step(sc);
    return ok;
}
static int i_rx(u8 *f, int max, int *rssi)
{
    struct iwm_softc *sc = &sc0;
    iwm_poll(sc);
    if (rxq_h == rxq_t) return 0;
    const u8 *b = rxbuf + rxq_h * FRAME_SZ;
    int n = rxq_i[rxq_h].len;
    if (n > max) n = max;
    memcpy(f, b, n);
    if (rssi) *rssi = rxq_i[rxq_h].rssi;
    rxq_h = (rxq_h + 1) % RXQ;
    u8 fc = f[0] & 0xFC;
    if ((fc == 0x10 || fc == 0x30) && n >= 30 && !run_on && (sc->sc_flags & IWM_FLAG_STA_ACTIVE) && !memcmp(f + 10, bss.in_macaddr, 6) && !f[26] && !f[27]) {
        bss.in_ni.ni_associd = f[28] | f[29] << 8;   /* приняли в сеть: сказать прошивке */
        take_seen(sc);
        int e = iwm_run(sc);
        rt_n = rt_bad = rt_want = 0;
        if (e) { ath_dbg("iwm: cannot work in the network (%d)", e); iwm_broken = 1; } else run_on = 1;
    }
    return n;
}
static void i_channel(int ch) { if (ch >= 1 && ch <= 14) curch = ch; }

/* ---- для glue9.c ---- */
int iwm_card(struct pci_device *p, struct wradio *r, char *name, int size)
{
    const char *m = "?";
    iwm_pdev = p;
    heap = 0; big_at = 0; iwm_broken = 0;
    if (attach(&sc0, &m)) { memset(&sc0.rxq, 0, sizeof(sc0.rxq)); return 0; }
    memcpy(r->mac, sc0.sc_ic.ic_myaddr, 6);
    r->tx = i_tx; r->rx = i_rx; r->channel = i_channel;
    snprintf(name, size, "Intel Wireless %s", m);
    return 1;
}
int iwm_op(int op, u32 *o)
{
    if (op == 7) return restart() ? -1 : 1;
    if (op == 8) { o[0] = n_rx; o[1] = n_bad; o[2] = 0; o[3] = n_tx; return 1; }
    kprintf("Intel: frames in %u (broken %u, dropped %u), out %u (errors %u), rate %d, flags %x%s\n", n_rx, n_bad, n_drop, n_tx, n_txerr, bss.in_ni.ni_txrate, sc0.sc_flags, iwm_broken ? ", STOPPED" : "");
    return 1;
}
