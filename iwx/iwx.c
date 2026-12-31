/* ============================================================
   iwx.c — (4.7) Wi-Fi 6 Intel для Runix: AX101, AX200, AX201, AX203,
   AX210, AX211, AX411 и 9461/9462/9560 в новых ноутбуках.
   Работа с самой картой (core.inc, iwxreg.h, iwxvar.h) — из драйвера
   iwx OpenBSD, собрано скриптом почти без правок. Здесь — остальное:
   память, прошивка, кольца приёма и передачи, поиск сетей и
   "радио" для wlan.c (сам 802.11 и шифрование — там).
   Карте нужна прошивка Intel: ядро даёт группу файлов (tools/mkiwx.py).
   Только 2,4 ГГц и скорости b/g (до 54 Мбит/с), как у других карт.
   На настоящей карте пока не проверено (в QEMU таких карт нет).
   ============================================================ */
#include "os.h"
#include "iwxreg.h"
#include "iwxvar.h"

/* ---- память: 177..188 МБ (RTW89_BASE + 1 МБ; до этого — сам модуль).
   Сначала сюда распаковывается вся группа прошивок, нужная остаётся в начале, дальше — куча. */
#define AREA     (RTW89_BASE + 0x100000)
#define AREA_END (RTW89_BASE + 0xC00000)
#define TXBUFS   64
#define RXQ      64                                  /* кадры, которые ждёт wlan.c */
#define FRAME_SZ 2400

const u8 etherbroadcastaddr[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }, etheranyaddr[6];
const struct ieee80211_rateset ieee80211_std_rateset_11a = { 8, { 12, 18, 24, 36, 48, 72, 96, 108 } }, ieee80211_std_rateset_11b = { 4, { 2, 4, 11, 22 } }, ieee80211_std_rateset_11g = { 12, { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 } };
struct pci_device *iwx_pdev;
int iwx_broken;
static struct iwx_softc sc0;
static struct iwx_node bss;
static u8 *heap, *heap_end, *txbuf, *rxbuf;
static struct { u16 len; s8 rssi; } rxq_i[RXQ];
static int rxq_h, rxq_t, run_on;                     /* run_on: вступили в сеть */
static u32 n_rx, n_bad, n_tx, n_txerr, n_drop;
static struct mbuf rb_m[IWX_RX_MQ_RING_COUNT];

struct hb { u32 size, used; u64 pad; };              /* куча: блоки подряд, 16 байт заголовка */
void *iwx_heap_get(size_t n)
{
    n = (n + 31) & ~15ul;
    for (u8 *p = heap; p < heap_end; ) {
        struct hb *h = (struct hb *)p;
        if (!h->used) {
            for (struct hb *x; p + 16 + h->size < heap_end && !(x = (struct hb *)(p + 16 + h->size))->used; ) h->size += 16 + x->size;
            if (h->size >= n) {
                if (h->size >= n + 64) { struct hb *x = (struct hb *)(p + 16 + n); x->size = h->size - n - 16; x->used = 0; h->size = n; }
                h->used = 1;
                memset(p + 16, 0, n);
                return p + 16;
            }
        }
        p += 16 + h->size;
    }
    ath_dbg("iwx: out of memory (%d bytes)", (int)n);
    return 0;
}
void iwx_heap_put(void *p) { if ((u8 *)p > heap && (u8 *)p < heap_end) ((struct hb *)((u8 *)p - 16))->used = 0; }   /* файл прошивки — не в куче, его не освобождаем */
void *iwx_heap_array(size_t n, size_t size) { return n && size > 0x7FFFFFFF / n ? 0 : iwx_heap_get(n * size); }
static u32 heap_left(void) { u32 s = 0; for (u8 *p = heap; p < heap_end; p += 16 + ((struct hb *)p)->size) if (!((struct hb *)p)->used) s += ((struct hb *)p)->size; return s; }
struct mbuf *iwx_mget(size_t n)
{
    struct mbuf *m = iwx_heap_get(n + 16 + 64);
    if (m) { m->m_data = (u8 *)m + 16; m->m_len = n; }
    return m;
}
static void iwx_dma_contig_free(struct iwx_dma_info *d) { if (d->vaddr) iwx_heap_put(d->base); d->vaddr = d->base = 0; d->paddr = 0; }
static int iwx_dma_contig_alloc(bus_dma_tag_t t, struct iwx_dma_info *d, bus_size_t size, bus_size_t align)
{
    (void)t;
    if (align < 16) align = 16;
    if (size >= 4096 && align < 4096) align = 4096;  /* bus_dmamem_alloc в OpenBSD даёт целые страницы */
    if (!(d->base = iwx_heap_get(size + align))) { d->vaddr = 0; return ENOMEM; }
    d->vaddr = (void *)(((unsigned long)d->base + align - 1) & ~(unsigned long)(align - 1));
    d->size = size; d->paddr = (unsigned long)d->vaddr;
    return iwx_map(d->map, d->vaddr, size);
}

/* ---- ожидание ---- */
static void iwx_poll(struct iwx_softc *sc);
static const void *wait_what; static int wait_hit;
void iwx_woke(const void *what) { if (what == wait_what) wait_hit = 1; }
int iwx_wait_for(const void *what, u32 ms)
{
    const void *was = wait_what; int washit = wait_hit;
    int r = EWOULDBLOCK;
    wait_what = what; wait_hit = 0;
    u32 t0 = timer_ticks();
    for (u32 k = 0; ; k++) {
        iwx_poll(&sc0);
        if (wait_hit) { r = 0; break; }
        if (iwx_broken || (timer_ticks() - t0) * 10 > ms + 10) break;
        if (k < 1000) udelay(20); else sleep_ms(1);
    }
    wait_what = was; wait_hit = washit;
    return r;
}

/* ---- прошивка: группа файлов, сжатая вместе. "IWXG", сколько, записи {имя 24, начало, длина}, файлы ---- */
static u8 *pack_at; static int pack_len;
static struct { char name[24]; u8 *at; u32 len; } have[2]; static int have_n;
static int unpack_group(const char *fw, const char *pnvm)
{
    u8 *g = (u8 *)AREA, *to = g;
    u32 raw, cnt, max = AREA_END - AREA;
    if (!pack_len) { ath_dbg("iwx: no firmware file: start from the Runix flash drive once"); return ENOENT; }
    memcpy(&raw, pack_at + 4, 4);
    if (memcmp(pack_at, "RXZ1", 4) || raw < 1000 || raw > max - 0x8000 || rx_unpack(pack_at, pack_len, g, max) != (int)raw || memcmp(g, "IWXG", 4)) { ath_dbg("iwx: the firmware file is broken"); return EINVAL; }
    memcpy(&cnt, g + 4, 4);
    if (!cnt || cnt > 16) return EINVAL;
    struct { char name[24]; u32 at, len; } e[16];
    memcpy(e, g + 8, cnt * sizeof(e[0]));
    have_n = 0;
    for (u32 i = 0; i < cnt; i++) {                  /* нужные файлы идут в том же порядке, поэтому сдвиг к началу ничего не портит */
        if ((strncmp(e[i].name, fw, 24) && (!pnvm || strncmp(e[i].name, pnvm, 24))) || have_n == 2) continue;
        if (e[i].at > raw || e[i].len > raw - e[i].at) return EINVAL;
        memcpy(have[have_n].name, e[i].name, 24); have[have_n].at = to; have[have_n].len = e[i].len;
        memmove(to, g + e[i].at, e[i].len);
        to += (e[i].len + 15) & ~15u; have_n++;
    }
    if (!have_n) { ath_dbg("iwx: %s is not in the firmware file", fw); return ENOENT; }
    heap = to + 64; heap = (u8 *)(((unsigned long)heap + 4095) & ~4095ul); heap_end = (u8 *)AREA_END;
    ((struct hb *)heap)->size = heap_end - heap - 16; ((struct hb *)heap)->used = 0;
    return 0;
}
static int loadfirmware(const char *name, u_char **out, size_t *len)
{
    for (int i = 0; i < have_n; i++) if (!strncmp(have[i].name, name, 24)) { *out = have[i].at; *len = have[i].len; return 0; }
    ath_dbg("iwx: no firmware %s", name);
    return ENOENT;
}

static void iwx_got_frame(struct iwx_softc *sc, void *data, size_t max);
static void iwx_rx_tx_cmd(struct iwx_softc *sc, struct iwx_rx_packet *pkt, struct iwx_rx_data *data);
static void iwx_reset_tx_ring(struct iwx_softc *sc, struct iwx_tx_ring *r);
static void iwx_endscan(struct iwx_softc *sc) { sc->sc_flags &= ~(IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN); }
static void iwx_txd_done(struct iwx_softc *sc, struct iwx_tx_data *d) { (void)sc; d->m = 0; }      /* в очереди кадров m — просто отметка */
#define SYNC_RESP_STRUCT(v, pkt) do { v = (void *)((pkt) + 1); } while (0)
#include "core.inc"

/* ---- кольца ---- */
static int rings_alloc(struct iwx_softc *sc)
{
    int ax210 = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210;
    if (iwx_dma_contig_alloc(0, &sc->ctxt_info_dma, ax210 ? sizeof(struct iwx_context_info_gen3) : sizeof(struct iwx_context_info), 4096)) return ENOMEM;
    if (ax210 && (iwx_dma_contig_alloc(0, &sc->prph_scratch_dma, sizeof(struct iwx_prph_scratch), 4096) || iwx_dma_contig_alloc(0, &sc->prph_info_dma, 4096, 4096))) return ENOMEM;
    for (int q = 0; q < nitems(sc->txq); q++) {      /* 0 — команды, 1 — кадры; остальные (склейка кадров) не нужны */
        struct iwx_tx_ring *r = &sc->txq[q];
        r->qid = q;
        if (q > 1) continue;
        if (iwx_dma_contig_alloc(0, &r->desc_dma, IWX_TX_RING_COUNT * sizeof(struct iwx_tfh_tfd), 256) ||
            iwx_dma_contig_alloc(0, &r->bc_tbl, ax210 ? sizeof(struct iwx_gen3_bc_tbl_entry) * IWX_TFD_QUEUE_BC_SIZE_GEN3_AX210 : sizeof(struct iwx_agn_scd_bc_tbl), 128) ||
            iwx_dma_contig_alloc(0, &r->cmd_dma, IWX_TX_RING_COUNT * sizeof(struct iwx_device_cmd), 64)) return ENOMEM;
        r->desc = r->desc_dma.vaddr; r->cmd = r->cmd_dma.vaddr;
        for (int i = 0; i < IWX_TX_RING_COUNT; i++) r->data[i].cmd_paddr = r->cmd_dma.paddr + i * sizeof(struct iwx_device_cmd);
    }
    struct iwx_rx_ring *rx = &sc->rxq;
    if (iwx_dma_contig_alloc(0, &rx->free_desc_dma, (ax210 ? sizeof(struct iwx_rx_transfer_desc) : 8) * IWX_RX_MQ_RING_COUNT, 256) ||
        iwx_dma_contig_alloc(0, &rx->stat_dma, ax210 ? 16 : sizeof(*rx->stat), 16) ||
        iwx_dma_contig_alloc(0, &rx->used_desc_dma, (ax210 ? sizeof(struct iwx_rx_completion_desc) : 4) * IWX_RX_MQ_RING_COUNT, 256)) return ENOMEM;
    rx->desc = rx->free_desc_dma.vaddr;
    struct iwx_dma_info all = { 0 };
    if (iwx_dma_contig_alloc(0, &all, IWX_RX_MQ_RING_COUNT * IWX_RBUF_SIZE, 4096)) return ENOMEM;
    txbuf = iwx_heap_get(TXBUFS * FRAME_SZ); rxbuf = iwx_heap_get(RXQ * FRAME_SZ);
    if (!txbuf || !rxbuf) return ENOMEM;
    for (int i = 0; i < IWX_RX_MQ_RING_COUNT; i++) {
        rb_m[i].m_data = (u8 *)all.vaddr + i * IWX_RBUF_SIZE; rb_m[i].m_len = IWX_RBUF_SIZE;
        rx->data[i].m = &rb_m[i];
        iwx_map(rx->data[i].map, rb_m[i].m_data, IWX_RBUF_SIZE);
        iwx_update_rx_desc(sc, rx, i);
    }
    rx->stat = rx->stat_dma.vaddr;                   /* с этого места iwx_poll смотрит в кольцо */
    return 0;
}
static void iwx_reset_tx_ring(struct iwx_softc *sc, struct iwx_tx_ring *r)
{
    for (int i = 0; i < IWX_TX_RING_COUNT; i++) {
        if (r->data[i].m && r->qid == IWX_DQA_CMD_QUEUE) m_freem(r->data[i].m);
        r->data[i].m = 0;
    }
    if (r->bc_tbl.vaddr) memset(r->bc_tbl.vaddr, 0, r->bc_tbl.size);
    if (r->desc) memset(r->desc, 0, r->desc_dma.size);
    sc->qfullmsk &= ~(1u << r->qid); sc->qenablemsk &= ~(1u << r->qid);
    r->queued = r->cur = r->cur_hw = r->tail = r->tail_hw = r->tid = 0;
}

/* ---- ошибка прошивки: главное из её журнала ---- */
static void fw_died(struct iwx_softc *sc, const char *what, u32 c)
{
    u32 e[16];
    if (iwx_broken) return;
    iwx_broken = 1;
    ath_dbg("iwx: %s (%08x), last command 0x%x", what, c, sc->txq[0].cmd ? sc->txq[0].cmd[(sc->txq[0].cur - 1) & (IWX_TX_RING_COUNT - 1)].hdr_wide.opcode | sc->txq[0].cmd[(sc->txq[0].cur - 1) & (IWX_TX_RING_COUNT - 1)].hdr_wide.group_id << 8 : 0);
    if (sc->sc_uc.uc_lmac_error_event_table[0] >= 0x400000 && !iwx_read_mem(sc, sc->sc_uc.uc_lmac_error_event_table[0], e, 16) && e[0])
        ath_dbg("iwx: error %08x %s, data %08x %08x %08x, link %08x", e[1], iwx_desc_lookup(e[1]), e[7], e[8], e[9], e[4]);
    if (sc->sc_uc.uc_umac_error_event_table >= 0x400000 && !iwx_read_mem(sc, sc->sc_uc.uc_umac_error_event_table, e, 9) && e[0])
        ath_dbg("iwx: umac error %08x %s, data %08x %08x %08x", e[1], iwx_desc_lookup(e[1]), e[6], e[7], e[8]);
}
static void rx_ring(struct iwx_softc *sc)
{
    int any = 0, hw = *(volatile u16 *)sc->rxq.stat_dma.vaddr & 0xFFF & (IWX_RX_MQ_RING_COUNT - 1);       /* closed_rb_num — первое поле и у старых */
    mb();
    while (sc->rxq.cur != hw) {
        struct iwx_rx_data *d = &sc->rxq.data[sc->rxq.cur];
        iwx_rx_pkt(sc, d);
        ((struct iwx_rx_packet *)d->m->m_data)->len_n_flags = htole32(IWX_FH_RSCSR_FRAME_INVALID);
        sc->rxq.cur = (sc->rxq.cur + 1) % IWX_RX_MQ_RING_COUNT;
        any = 1;
    }
    if (any) IWX_WRITE(sc, IWX_RFH_Q0_FRBDCB_WIDX_TRG, (hw ? hw - 1 : IWX_RX_MQ_RING_COUNT - 1) & ~7);
}
/* посмотреть, что скажет карта (вместо iwx_intr) */
static void iwx_poll(struct iwx_softc *sc)
{
    static int inside;
    if (inside || !sc->sc_sh || !sc->rxq.stat) return;
    inside = 1;
    u32 r1 = IWX_READ(sc, IWX_CSR_INT), r2 = IWX_READ(sc, IWX_CSR_FH_INT_STATUS);
    if (r1 == 0xFFFFFFFF || (r1 & 0xFFFFFFF0) == 0xA5A5A5A0) { if (!iwx_broken) ath_dbg("iwx: the card is gone (%08x)", r1); iwx_broken = 1; goto out; }
    if (r1) IWX_WRITE(sc, IWX_CSR_INT, r1);
    if (r1 & IWX_CSR_INT_BIT_ALIVE) {                /* прошивка настроила приём: отдать ей буферы */
        for (int i = 0; i < IWX_RX_MQ_RING_COUNT; i++) iwx_update_rx_desc(sc, &sc->rxq, i);
        mb();
        IWX_WRITE(sc, IWX_RFH_Q0_FRBDCB_WIDX_TRG, 8);
    }
    if (r1 & IWX_CSR_INT_BIT_RF_KILL) { iwx_check_rfkill(sc); if (sc->sc_flags & IWX_FLAG_RFKILL) { ath_dbg("iwx: Wi-Fi is switched off by the button"); iwx_broken = 1; } }
    if (r1 & IWX_CSR_INT_BIT_SW_ERR) { fw_died(sc, "firmware stopped", r1); goto out; }
    if (r1 & IWX_CSR_INT_BIT_HW_ERR) { fw_died(sc, "hardware error", r1); goto out; }
    if ((r1 & IWX_CSR_INT_BIT_FH_TX) || (r2 & IWX_CSR_FH_INT_TX_MASK)) {
        IWX_WRITE(sc, IWX_CSR_FH_INT_STATUS, IWX_CSR_FH_INT_TX_MASK);
        sc->sc_fw_chunk_done = 1;
        wakeup(&sc->sc_fw);
    }
    if (r2 & IWX_CSR_FH_INT_RX_MASK) IWX_WRITE(sc, IWX_CSR_FH_INT_STATUS, IWX_CSR_FH_INT_RX_MASK);
    rx_ring(sc);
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
static void take_seen(struct iwx_softc *sc)          /* про нашу точку -> в bss */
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
static void iwx_got_frame(struct iwx_softc *sc, void *data, size_t max)
{
    struct iwx_rx_mpdu_desc *d = data;
    int ax210 = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210;
    size_t ds = ax210 ? sizeof(*d) : IWX_RX_DESC_SIZE_V1;
    if (max < ds) return;
    u32 st = d->status, len = d->mpdu_len;
    u8 *f = (u8 *)data + ds;
    if (len > max - ds) { n_bad++; return; }
    if (d->mac_flags2 & IWX_RX_MPDU_MFLG2_AMSDU) return;                /* склеенных кадров мы не просим */
    if (!(st & IWX_RX_MPDU_RES_STATUS_CRC_OK) || !(st & IWX_RX_MPDU_RES_STATUS_OVERRUN_OK)) { n_bad++; return; }
    if (len < 24 || (f[0] & 0x0C) == 0x04) return;
    int rssi = iwx_rxmq_get_signal_strength(sc, d);
    u32 stamp = ax210 ? d->v3.gp2_on_air_rise : d->v1.gp2_on_air_rise;
    n_rx++;
    if ((f[0] & 0xFC) == 0x80 || (f[0] & 0xFC) == 0x50) saw_beacon(f, len, stamp);
    int nt = (rxq_t + 1) % RXQ;
    if (len > FRAME_SZ || nt == rxq_h) { n_drop++; return; }
    u8 *to = rxbuf + rxq_t * FRAME_SZ;
    if (d->mac_flags2 & IWX_RX_MPDU_MFLG2_PAD) {     /* после заголовка (и IV) стоят 2 лишних байта */
        u32 h = ((f[1] & 3) == 3 ? 30 : 24) + ((f[0] & 0x8C) == 0x88 ? 2 : 0) + ((st & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) == IWX_RX_MPDU_RES_STATUS_SEC_CCM_ENC ? 8 : 0);
        if (len < h + 2) return;
        memcpy(to, f, h); memcpy(to + h, f + h + 2, len - h - 2); len -= 2;
    } else memcpy(to, f, len);
    rxq_i[rxq_t].len = len; rxq_i[rxq_t].rssi = rssi < -127 ? -127 : rssi > 0 ? 0 : rssi;
    rxq_t = nt;
}

/* ---- передача: скорость кадров данных выбирает прошивка (iwx_rs_init) ---- */
static int curch = 1;
static void iwx_rx_tx_cmd(struct iwx_softc *sc, struct iwx_rx_packet *pkt, struct iwx_rx_data *data)
{
    struct iwx_tx_resp *r = (void *)pkt->data;
    int q = pkt->hdr.qid & 0x7F;
    u32 ssn;
    (void)data;
    if (q != 1 || iwx_rx_packet_payload_len(pkt) < sizeof(*r) + 4 || r->frame_count > 1) return;
    int s = r->status.status & IWX_TX_STATUS_MSK;
    if (s != IWX_TX_STATUS_SUCCESS && s != IWX_TX_STATUS_DIRECT_DONE) n_txerr++;
    memcpy(&ssn, (u8 *)&r->status + r->frame_count * sizeof(r->status), 4);
    if (ssn < sc->max_tfd_queue_size && ((ssn - sc->txq[q].tail_hw) & (sc->max_tfd_queue_size - 1)) <= sc->txq[q].queued) iwx_txq_advance(sc, &sc->txq[q], ssn);
    wakeup(&sc->txq[q]);
}
static int send_frame(struct iwx_softc *sc, const u8 *f, int len)
{
    struct iwx_tx_ring *r = &sc->txq[1];
    if (r->queued >= TXBUFS - 2) iwx_wait_for(r, 50);
    if (r->queued >= TXBUFS - 2 || iwx_broken) { n_txerr++; return 0; }
    int i = r->cur, type = f[0] & 0x0C, many = f[4] & 1, h = 24, rest;
    struct iwx_tfh_tfd *desc = &r->desc[i];
    struct iwx_device_cmd *cmd = &r->cmd[i];
    u8 *b = txbuf + i % TXBUFS * FRAME_SZ;
    u32 fl = IWX_TX_FLAGS_ENCRYPT_DIS, rate = 0, as = IWX_TX_CMD_OFFLD_MH_SIZE((h / 2) & IWX_TX_CMD_OFFLD_MH_MASK);
    memset(desc, 0, sizeof(*desc)); memset(cmd, 0, sizeof(*cmd));
    cmd->hdr.code = IWX_TX_CMD; cmd->hdr.qid = r->qid; cmd->hdr.idx = i;
    if (many || type != 8 || !run_on) {              /* служебные и "для всех" — 1 Мбит/с */
        fl |= IWX_TX_FLAGS_CMD_RATE;
        rate = IWX_RATE_MCS_ANT_A_MSK | (sc->sc_rate_n_flags_version >= 2 ? IWX_RATE_MCS_CCK_MSK : IWX_RATE_MCS_CCK_MSK_V1 | iwx_rates[IWX_RIDX_CCK].plcp);
    }
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        struct iwx_tx_cmd_gen3 *tx = (void *)cmd->data;
        tx->len = len; tx->offload_assist = as; tx->flags = fl; tx->rate_n_flags = rate;
        memcpy(tx->hdr, f, h); rest = sizeof(*tx);
    } else {
        struct iwx_tx_cmd_gen2 *tx = (void *)cmd->data;
        tx->len = len; tx->offload_assist = as; tx->flags = fl; tx->rate_n_flags = rate;
        memcpy(tx->hdr, f, h); rest = sizeof(*tx);
    }
    rest += sizeof(struct iwx_cmd_header) + h - IWX_FIRST_TB_SIZE;
    memcpy(b, f + h, len - h);
#define TB(k, a, n) do { uint64_t a_ = (a); desc->tbs[k].tb_len = (n); memcpy(&desc->tbs[k].addr, &a_, 8); } while (0)
    TB(0, r->data[i].cmd_paddr, IWX_FIRST_TB_SIZE); TB(1, r->data[i].cmd_paddr + IWX_FIRST_TB_SIZE, rest);
    if (len > h) TB(2, (unsigned long)b, len - h);
    desc->num_tbs = len > h ? 3 : 2;
    r->data[i].m = &rb_m[0];                         /* отметка "в пути" */
    iwx_tx_update_byte_tbl(sc, r, i, len, desc->num_tbs);
    mb();
    r->cur = (r->cur + 1) % IWX_TX_RING_COUNT; r->queued++;
    r->cur_hw = (r->cur_hw + 1) % sc->max_tfd_queue_size;
    IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR, r->qid << 16 | r->cur_hw);
    n_tx++;
    return 1;
}

/* ---- включить карту и прошивку ---- */
static int start_all(struct iwx_softc *sc)
{
    int err;
    iwx_broken = 0; run_on = 0; rxq_h = rxq_t = 0;
    sc->sc_flags = 0; bss.in_phyctxt = 0; bss.in_ni.ni_associd = 0;
    for (int i = 0; i < IWX_TX_RING_COUNT; i++) { iwx_heap_put(sc->sc_cmd_resp_pkt[i]); sc->sc_cmd_resp_pkt[i] = 0; }
    sc->sc_generation++;
    if ((err = iwx_prepare_card_hw(sc)) || (err = iwx_start_hw(sc))) { ath_dbg("iwx: the card does not start (%d)", err); return err; }
    if (sc->sc_flags & IWX_FLAG_RFKILL) { ath_dbg("iwx: Wi-Fi is switched off by the button"); return EPERM; }
    if ((err = iwx_init_hw(sc)) || iwx_broken) { ath_dbg("iwx: the firmware does not start (%d)", err); iwx_stop_device(sc); return err ? err : EIO; }
    return 0;
}
static int restart(void) { iwx_stop_device(&sc0); iwx_broken = 0; sleep_ms(20); int e = start_all(&sc0); if (e) iwx_broken = 1; return e; }

static int attach(struct iwx_softc *sc)
{
    int err;
    memset(sc, 0, sizeof(*sc)); memset(&bss, 0, sizeof(bss));
    sc->sc_pid = iwx_pdev->device;
    sc->sc_cap_off = pci_find_capability(iwx_pdev, 0x10);
    if (!sc->sc_cap_off) { ath_dbg("iwx: not a PCIe card"); return ENODEV; }
    ath_pci_wr(iwx_pdev, 0x40, ath_pci_rd(iwx_pdev, 0x40) & ~0xFF00u);     /* RETRY_TIMEOUT: не мешать экономии процессора */
    sc->sc_sh = (unsigned long)pci_ioremap(iwx_pdev, iwx_pdev->membase, 0x4000);
    struct ieee80211com *ic = &sc->sc_ic;
    static const u8 g[12] = { 0x82, 0x84, 0x8B, 12, 18, 0x96, 24, 36, 48, 72, 96, 108 };
    ic->ic_if.if_softc = sc; ic->ic_opmode = IEEE80211_M_STA; ic->ic_bss = &bss.in_ni; ic->ic_flags = IEEE80211_F_SHSLOT;
    ic->ic_sup_rates[IEEE80211_MODE_11G].rs_nrates = 12; memcpy(ic->ic_sup_rates[IEEE80211_MODE_11G].rs_rates, g, 12);
    ic->ic_sup_rates[IEEE80211_MODE_11B] = ieee80211_std_rateset_11b;
    bss.in_ni.ni_ic = ic; bss.in_ni.ni_rates = ic->ic_sup_rates[IEEE80211_MODE_11G]; bss.in_ni.ni_intval = 100;
    static const struct ieee80211_edca_ac_params ac[4] = { { 4, 10, 3, 0 }, { 4, 10, 7, 0 }, { 3, 4, 2, 94 }, { 2, 3, 2, 47 } };
    memcpy(ic->ic_edca_ac, ac, sizeof(ac));
    for (int i = 0; i < nitems(sc->sc_phyctxt); i++) sc->sc_phyctxt[i].id = i;

    IWX_WRITE(sc, IWX_CSR_INT_MASK, 0); IWX_WRITE(sc, IWX_CSR_INT, ~0); IWX_WRITE(sc, IWX_CSR_FH_INT_STATUS, ~0);
    if ((err = iwx_pick(sc))) { ath_dbg("iwx: this card is not supported (%04x, revision %x)", sc->sc_pid, sc->sc_hw_rev); return err; }
    ath_dbg("iwx: Intel %04x, revision %x, radio %x, firmware %s", sc->sc_pid, sc->sc_hw_rev, sc->sc_hw_rf_id, sc->sc_fwname);
    if ((err = unpack_group(sc->sc_fwname, sc->sc_pnvm_name)) || (err = rings_alloc(sc))) return err;
    /* первый запуск — прочитать адрес карты и каналы */
    if ((err = iwx_prepare_card_hw(sc)) || (err = iwx_start_hw(sc))) { ath_dbg("iwx: the card does not start (%d)", err); return err; }
    err = iwx_run_init_mvm_ucode(sc, 1);
    iwx_stop_device(sc);
    if (err) { ath_dbg("iwx: the firmware does not start (%d)", err); return err; }
    for (int c = 15; c <= IEEE80211_CHAN_MAX; c++) ic->ic_channels[c].ic_flags = 0;
    ath_dbg("iwx: firmware %s, memory left %d KB", sc->sc_fwver, (int)(heap_left() >> 10));
    return start_all(sc);
}

/* ---- сети ---- */
static int do_scan(struct iwx_softc *sc)
{
    static u32 last;
    if ((sc->sc_flags & IWX_FLAG_SCANNING) || (last && timer_ticks() - last < 200)) return 1;
    int bg = (sc->sc_flags & IWX_FLAG_STA_ACTIVE) != 0, v = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC);
    int e = v == 14 ? iwx_umac_scan_v14(sc, bg) : v >= 15 && v != IWX_FW_CMD_VER_UNKNOWN ? iwx_umac_scan_v17(sc, bg) : ENOTSUP;
    if (e) { ath_dbg("iwx: scan did not start (%d, version %d)", e, v); return 0; }
    sc->sc_flags |= IWX_FLAG_SCANNING; last = timer_ticks() | 1;
    return 1;
}
static void drop_link(struct iwx_softc *sc)          /* уйти из сети */
{
    if (run_on) { run_on = 0; if (iwx_run_stop(sc)) iwx_broken = 1; }
    if (!iwx_broken && (sc->sc_flags & (IWX_FLAG_STA_ACTIVE | IWX_FLAG_BINDING_ACTIVE | IWX_FLAG_MAC_ACTIVE | IWX_FLAG_PHY_ACTIVE)) && iwx_deauth(sc)) iwx_broken = 1;
    bss.in_ni.ni_associd = 0;
}
static int join(struct iwx_softc *sc, const u8 *ap)  /* знакомство: настроить прошивку на точку и канал */
{
    if (!sc->sc_ic.ic_channels[curch].ic_flags) { ath_dbg("iwx: channel %d is not allowed for this card", curch); return 0; }
    if ((sc->sc_flags & IWX_FLAG_STA_ACTIVE) && !run_on && !iwx_broken && !memcmp(bss.in_macaddr, ap, 6) && bss.in_ni.ni_chan == &sc->sc_ic.ic_channels[curch]) {
        if (!(sc->sc_flags & IWX_FLAG_TE_ACTIVE)) iwx_schedule_session_protection(sc, &bss, bss.in_ni.ni_intval * 9);
        return 1;
    }
    for (int k = 0; k < 30 && (sc->sc_flags & IWX_FLAG_SCANNING); k++) { if (!k) iwx_scan_abort(sc); iwx_poll(sc); sleep_ms(10); }
    sc->sc_flags &= ~IWX_FLAG_SCANNING;
    drop_link(sc);
    if (iwx_broken && restart()) return 0;
    memcpy(bss.in_ni.ni_macaddr, ap, 6);
    bss.in_ni.ni_chan = &sc->sc_ic.ic_channels[curch]; bss.in_ni.ni_txrate = 0; bss.in_ni.ni_dtimperiod = 0; bss.in_ni.ni_intval = 0;
    take_seen(sc);
    int e = iwx_auth(sc);
    if (e || iwx_broken) { ath_dbg("iwx: cannot tune to the network (%d)", e); iwx_broken = 1; return 0; }
    return 1;
}
static int i_tx(const u8 *f, int len)
{
    struct iwx_softc *sc = &sc0;
    u8 fc = f[0];
    if (len < 24 || len > FRAME_SZ) return 0;
    if (iwx_broken) { static u32 t; if (t && timer_ticks() - t < 300) return 0; t = timer_ticks() | 1; ath_dbg("iwx: starting the card again"); if (restart()) return 0; }
    iwx_poll(sc);
    if (fc == 0x40) {                                /* "кто здесь?": прошивка сама обходит все каналы */
        int ok = curch == 1 || !(sc->sc_flags & IWX_FLAG_SCANNING) ? do_scan(sc) : 1;
        if (curch >= 13) for (int k = 0; k < 250 && (sc->sc_flags & IWX_FLAG_SCANNING) && !iwx_broken; k++) { iwx_poll(sc); sleep_ms(10); }
        return ok;
    }
    if (fc == 0xB0 && !join(sc, f + 4)) return 0;
    if (!(sc->sc_flags & IWX_FLAG_STA_ACTIVE)) return 0;
    int ok = send_frame(sc, f, len);
    if (fc == 0xC0 || fc == 0xA0) { for (int k = 0; k < 5; k++) { sleep_ms(10); iwx_poll(sc); } drop_link(sc); }
    iwx_poll(sc);
    return ok;
}
static int i_rx(u8 *f, int max, int *rssi)
{
    struct iwx_softc *sc = &sc0;
    iwx_poll(sc);
    if (rxq_h == rxq_t) return 0;
    const u8 *b = rxbuf + rxq_h * FRAME_SZ;
    int n = rxq_i[rxq_h].len;
    if (n > max) n = max;
    memcpy(f, b, n);
    if (rssi) *rssi = rxq_i[rxq_h].rssi;
    rxq_h = (rxq_h + 1) % RXQ;
    u8 fc = f[0] & 0xFC;
    if ((fc == 0x10 || fc == 0x30) && n >= 30 && !run_on && !iwx_broken && (sc->sc_flags & IWX_FLAG_STA_ACTIVE) && !memcmp(f + 10, bss.in_macaddr, 6) && !f[26] && !f[27]) {
        bss.in_ni.ni_associd = f[28] | f[29] << 8;   /* приняли в сеть: сказать прошивке */
        take_seen(sc);
        int e = iwx_run(sc);
        if (e) { ath_dbg("iwx: cannot work in the network (%d)", e); iwx_broken = 1; } else run_on = 1;
    }
    return n;
}
static void i_channel(int ch) { if (ch >= 1 && ch <= 14) curch = ch; }

int iwx_card(struct pci_device *p, struct wradio *r, char *name, int size)
{
    iwx_pdev = p;
    iwx_broken = 0;
    if (attach(&sc0)) { sc0.rxq.stat = 0; return 0; }
    memcpy(r->mac, sc0.sc_ic.ic_myaddr, 6);
    r->tx = i_tx; r->rx = i_rx; r->channel = i_channel;
    u32 rf = IWX_CSR_HW_RFID_TYPE(sc0.sc_hw_rf_id);
    snprintf(name, size, "Intel %s", p->device == 0x2723 ? "Wi-Fi 6 AX200" : p->device == 0x2725 ? "Wi-Fi 6 AX210" : rf == IWX_CFG_RF_TYPE_JF1 || rf == IWX_CFG_RF_TYPE_JF2 ? "Wireless 9560" :
             rf == IWX_CFG_RF_TYPE_HR1 ? "Wi-Fi 6 AX101" : rf == IWX_CFG_RF_TYPE_HR2 ? "Wi-Fi 6 AX201" : "Wi-Fi 6 AX211");
    return 1;
}
void iwx_give(u8 *at, int n) { pack_at = at; pack_len = n; }
int iwx_op(int op, u32 *o)
{
    if (op == 7) return restart() ? -1 : 1;
    if (op == 8) { o[0] = n_rx; o[1] = n_bad; o[2] = 0; o[3] = n_tx; return 1; }
    kprintf("Intel: frames in %u (broken %u, dropped %u), out %u (errors %u), rate %d, flags %x%s\n", n_rx, n_bad, n_drop, n_tx, n_txerr, bss.in_ni.ni_txrate, sc0.sc_flags, iwx_broken ? ", STOPPED" : "");
    return 1;
}
