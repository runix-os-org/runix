/* ============================================================
   mwx.c — (4.7) Wi-Fi 6 и 7 MediaTek для Runix: MT7920, MT7921,
   MT7922 (она же AMD RZ616) и MT7925 (RZ717).
   Работа с самой картой (core.inc, mwxreg.h) — из драйвера mwx
   OpenBSD, собрано скриптом почти без правок. Здесь — остальное:
   память, прошивка, поиск сетей и "радио" для wlan.c
   (сам 802.11 и шифрование — там).
   Карте нужна прошивка MediaTek: ядро даёт группу файлов (tools/mkmwx.py).
   Только 2,4 ГГц и скорости b/g (до 54 Мбит/с), как у других карт.
   На настоящей карте пока не проверено (в QEMU таких карт нет).
   ============================================================ */
#include "os.h"
#include "mwxreg.h"

/* ---- память: 177..188 МБ (RTW89_BASE + 1 МБ; до этого — сам модуль).
   Сначала сюда распаковывается вся группа прошивок, нужная остаётся в начале, дальше — куча. */
#define AREA     (RTW89_BASE + 0x100000)
#define AREA_END (RTW89_BASE + 0xC00000)
#define RXQ      64                                  /* кадры, которые ждёт wlan.c */
#define FRAME_SZ 2400

struct pci_device *mwx_pdev;
int mwx_broken;
static u8 *heap, *heap_end, *rxbuf;
static struct { u16 len; s8 rssi; } rxq_i[RXQ];
static int rxq_h, rxq_t;
static u32 n_rx, n_bad, n_tx, n_txerr, n_drop;

struct hb { u32 size, used; u64 pad; };              /* куча: блоки подряд, 16 байт заголовка */
void *mwx_heap_get(size_t n)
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
    ath_dbg("mwx: out of memory (%d bytes)", (int)n);
    return 0;
}
void mwx_heap_put(void *p) { if ((u8 *)p > heap && (u8 *)p < heap_end) ((struct hb *)((u8 *)p - 16))->used = 0; }   /* файл прошивки — не в куче, его не освобождаем */
void *mwx_heap_array(size_t n, size_t size) { return n && size > 0x7FFFFFFF / n ? 0 : mwx_heap_get(n * size); }
static u32 heap_left(void) { u32 s = 0; for (u8 *p = heap; p < heap_end; p += 16 + ((struct hb *)p)->size) if (!((struct hb *)p)->used) s += ((struct hb *)p)->size; return s; }
int mwx_dma_get(void *to, size_t n)                  /* кольца: целые страницы, навсегда */
{
    u8 *p = mwx_heap_get(n + 4096);
    if (!p) return ENOMEM;
    *(void **)to = (void *)(((unsigned long)p + 4095) & ~4095ul);
    return 0;
}
/* буферы карты: 64 байта места спереди, обычный размер держим в своём списке — их берут на каждый кадр */
#define MB_USUAL (MCLBYTES + 256)
static struct mbuf *mb_free;
struct mbuf *mwx_mget(size_t n)
{
    int size = n + 256 <= MB_USUAL ? MB_USUAL : n + 256;
    struct mbuf *m = 0;
    if (size == MB_USUAL && mb_free) { m = mb_free; mb_free = m->m_next; }
    if (!m && !(m = mwx_heap_get(sizeof(*m) + 64 + size))) return 0;
    m->m_base = (u8 *)(((unsigned long)(m + 1) + 63) & ~63ul); m->m_size = size;
    m->m_data = m->m_base; m->m_len = m->m_pkthdr.len = n; m->m_next = m->m_nextpkt = 0;
    return m;
}
void mwx_mput(struct mbuf *m)
{
    for (struct mbuf *x; m; m = x) {
        x = m->m_next;
        if (m->m_size == MB_USUAL) { m->m_next = mb_free; mb_free = m; } else mwx_heap_put(m);
    }
}

/* ---- ожидание ---- */
struct mwx_softc;
static void look(void);
static const void *wait_what; static int wait_hit;
void mwx_woke(const void *what) { if (what == wait_what) wait_hit = 1; }
int mwx_wait_for(const void *what, u32 ms)
{
    const void *was = wait_what; int washit = wait_hit;
    int r = EWOULDBLOCK;
    wait_what = what; wait_hit = 0;
    u32 t0 = timer_ticks();
    for (u32 k = 0; ; k++) {
        look();
        if (wait_hit) { r = 0; break; }
        if (mwx_broken || (timer_ticks() - t0) * 10 > ms + 10) break;
        if (k < 1000) udelay(20); else sleep_ms(1);
    }
    wait_what = was; wait_hit = washit;
    return r;
}

/* ---- прошивка: группа файлов, сжатая вместе. "IWXG", сколько, записи {имя 24, начало, длина}, файлы ---- */
static u8 *pack_at; static int pack_len;
static struct { char name[24]; u8 *at; u32 len; } have[2]; static int have_n;
static int same(const char *in, const char *n)       /* имя в группе — без "mwx-" и "_hdr" */
{
    int k = strlen(in);
    n += 4;
    return !strncmp(in, n, k) && (!n[k] || !strcmp(n + k, "_hdr"));
}
static int unpack_group(const char *fw, const char *patch)
{
    u8 *g = (u8 *)AREA, *to = g;
    u32 raw, cnt, max = AREA_END - AREA;
    if (!pack_len) { ath_dbg("mwx: no firmware file: start from the Runix flash drive once"); return ENOENT; }
    memcpy(&raw, pack_at + 4, 4);
    if (memcmp(pack_at, "RXZ1", 4) || raw < 1000 || raw > max - 0x8000 || rx_unpack(pack_at, pack_len, g, max) != (int)raw || memcmp(g, "IWXG", 4)) { ath_dbg("mwx: the firmware file is broken"); return EINVAL; }
    memcpy(&cnt, g + 4, 4);
    if (!cnt || cnt > 16) return EINVAL;
    struct { char name[24]; u32 at, len; } e[16];
    memcpy(e, g + 8, cnt * sizeof(e[0]));
    have_n = 0;
    for (u32 i = 0; i < cnt; i++) {                  /* нужные файлы идут в том же порядке, поэтому сдвиг к началу ничего не портит */
        if ((!same(e[i].name, fw) && !same(e[i].name, patch)) || have_n == 2) continue;
        if (e[i].at > raw || e[i].len > raw - e[i].at) return EINVAL;
        memcpy(have[have_n].name, e[i].name, 24); have[have_n].at = to; have[have_n].len = e[i].len;
        memmove(to, g + e[i].at, e[i].len);
        to += (e[i].len + 15) & ~15u; have_n++;
    }
    if (have_n != 2) { ath_dbg("mwx: %s is not in the firmware file", fw); return ENOENT; }
    heap = to + 64; heap = (u8 *)(((unsigned long)heap + 4095) & ~4095ul); heap_end = (u8 *)AREA_END;
    ((struct hb *)heap)->size = heap_end - heap - 16; ((struct hb *)heap)->used = 0;
    return 0;
}
static int loadfirmware(const char *name, u_char **out, size_t *len)
{
    for (int i = 0; i < have_n; i++) if (same(have[i].name, name)) { *out = have[i].at; *len = have[i].len; return 0; }
    ath_dbg("mwx: no firmware %s", name);
    return ENOENT;
}


#undef DEVNAME
#define DEVNAME(sc) "mwx"
#undef DPRINTF
#define DPRINTF(...) do { } while (0)
const char *ether_sprintf(const u8 *a) { static char b[20]; snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]); return b; }
#include "core.inc"
#undef device
static struct mwx_softc sc0;
static struct mwx_node bss;
static void mwx_reset(struct mwx_softc *sc) { (void)sc; if (!mwx_broken) ath_dbg("mwx: the firmware stopped"); mwx_broken = 1; }
static struct mbuf *mwx_mcu_alloc_msg(size_t len)
{
    struct mbuf *m = mwx_mget(len + 64);
    if (!m) return 0;
    memset(m->m_data, 0, len + 64);
    m_adj(m, 64);                                    /* место под заголовок команды: он не больше 64 байт */
    return m;
}

/* ---- посмотреть, что скажет карта (вместо mwx_intr) ---- */
static void mwx_poll_card(struct mwx_softc *sc)
{
    static int inside;
    if (inside || !sc->sc_txq.mq_desc) return;
    inside = 1;
    u32 st = mwx_read(sc, MT_WFDMA0_HOST_INT_STA);
    if (st == 0xFFFFFFFF) { if (!mwx_broken) ath_dbg("mwx: the card is gone"); mwx_broken = 1; goto out; }
    if (st & sc->sc_intr_mask) mwx_write(sc, MT_WFDMA0_HOST_INT_STA, st & sc->sc_intr_mask);
    if (st & MT_INT_MCU_CMD) mwx_write(sc, MT_MCU_CMD, mwx_read(sc, MT_MCU_CMD));
    mwx_dma_tx_done(sc);
    mwx_dma_rx_done(sc, &sc->sc_rxfwdlq);
    if (sc->sc_rxmcuq.mq_desc) mwx_dma_rx_done(sc, &sc->sc_rxmcuq);
    mwx_dma_rx_done(sc, &sc->sc_rxq);
out:
    inside = 0;
}
static void look(void) { mwx_poll_card(&sc0); }

/* ---- приём ---- */
static void mwx_rx(struct mwx_softc *sc, struct mbuf *m, struct mbuf_list *ml)
{
    struct ieee80211_rxinfo i = { 0 };
    (void)ml;
    int bad = m->m_next || (sc->sc_hwtype == MWX_HW_MT7925 ? mt7925_mac_fill_rx(sc, m, &i) : mt7921_mac_fill_rx(sc, m, &i));   /* кадр из двух буферов — слишком большой, таких мы не просим */
    int len = m->m_len, nt = (rxq_t + 1) % RXQ;
    if (bad) n_bad++;
    else if (len >= 24 && (m->m_data[0] & 0x0C) != 0x04) {
        n_rx++;
        if (len > FRAME_SZ || nt == rxq_h) n_drop++;
        else {
            memcpy(rxbuf + rxq_t * FRAME_SZ, m->m_data, len);
            rxq_i[rxq_t].len = len; rxq_i[rxq_t].rssi = i.rxi_rssi < -127 ? -127 : i.rxi_rssi >= 0 ? -90 : i.rxi_rssi;
            rxq_t = nt;
        }
    }
    m_freem(m);
}

/* ---- включить карту и прошивку ---- */
static int curch = 1, tuned;                         /* tuned: карта знает нашу точку */
static int start_all(struct mwx_softc *sc)           /* то же, что mwx_preinit и mwx_init */
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct mwx_node *mn = &sc->sc_vif.vif_mn;
    int e, new = sc->sc_hwtype == MWX_HW_MT7925;
    mwx_broken = 0; tuned = 0; rxq_h = rxq_t = 0; sc->sc_flags = 0; sc->sc_fw_loaded = 0;
    for (int i = 0; i < 16; i++) { if (sc->sc_mcu_wait[i].mcu_m) m_freem(sc->sc_mcu_wait[i].mcu_m); memset(&sc->sc_mcu_wait[i], 0, sizeof(sc->sc_mcu_wait[i])); }
    for (int i = MT_PACKET_ID_FIRST; i < MWX_TXWI_MAX; i++) mwx_txwi_put(sc, &sc->sc_txwi.mt_data[i]);      /* кадры, которые так и не ушли */
    if ((e = mwx_mcu_fw_pmctrl(sc)) || (e = mwx_mcu_drv_pmctrl(sc))) return e;
    if ((e = mwx_init_hardware(sc)) || mwx_broken) return e ? e : EIO;
    for (int c = 1; c <= 13; c++) {
        ic->ic_channels[c].ic_freq = ieee80211_ieee2mhz(c, 0);
        ic->ic_channels[c].ic_flags = IEEE80211_CHAN_CCK | IEEE80211_CHAN_OFDM | IEEE80211_CHAN_DYN | IEEE80211_CHAN_2GHZ;
        setbit(ic->ic_chan_active, c);
    }
    mwx_mcu_set_deep_sleep(sc, 0);
    if (!new && (e = mt7921_mcu_set_mac_enable(sc, 0, 1))) return e;
    if ((e = new ? mt7925_mcu_set_channel_domain(sc) : mt7921_mcu_set_channel_domain(sc))) return e;
    if (!new && (e = mt7921_mcu_set_rate_txpower(sc))) return e;
    mwx_mac_reset_counters(sc);
    mwx_mac_wtbl_update(sc, mn->wcid);
    if ((e = mwx_mcu_uni_add_dev(sc, &sc->sc_vif, mn, 1))) return e;
    if ((e = new ? mt7925_mcu_set_tx(sc, &sc->sc_vif) : mt7921_mcu_set_tx(sc, &sc->sc_vif))) return e;
    mwx_clear(sc, MT_DMA_DCR0(0), MT_DMA_DCR0_RXD_G5_EN);
    return mwx_broken ? EIO : 0;
}
static int restart(void) { int e = start_all(&sc0); if (e) { ath_dbg("mwx: the card does not start (%d)", e); mwx_broken = 1; } return e; }

static int attach(struct mwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    int e, dev = mwx_pdev->device;
    memset(sc, 0, sizeof(*sc)); memset(&bss, 0, sizeof(bss)); mb_free = 0;
    sc->sc_memh = (unsigned long)pci_ioremap(mwx_pdev, mwx_pdev->membase, 0x100000);
    sc->sc_hwtype = dev == 0x7920 ? MWX_HW_MT7920 : dev == 0x7922 || dev == 0x0616 ? MWX_HW_MT7922 : dev == 0x7925 || dev == 0x0717 ? MWX_HW_MT7925 : MWX_HW_MT7921;
    sc->sc_intr_mask = sc->sc_hwtype == MWX_HW_MT7925 ? MT7925_INT_RX_DONE_ALL | MT7925_INT_TX_DONE_ALL | MT_INT_MCU_CMD : MT_INT_RX_DONE_ALL | MT_INT_TX_DONE_ALL | MT_INT_MCU_CMD;
    if (mwx_mcu_fw_pmctrl(sc) || mwx_mcu_drv_pmctrl(sc)) return EIO;
    u32 id = mwx_read(sc, MT_HW_CHIPID) & 0xFFFF, rev = mwx_read(sc, MT_HW_REV) & 0xFF;
    if (sc->sc_hwtype == MWX_HW_MT7921 && (mwx_read(sc, MT_HW_BOUND) & 0x80)) { id = 0x7920; sc->sc_hwtype = MWX_HW_MT7920; }
    ath_dbg("mwx: MediaTek MT%x, revision %x", id, rev);
    static const char *const f[4][2] = { { MT7920_FIRMWARE_WM, MT7920_ROM_PATCH }, { MT7921_FIRMWARE_WM, MT7921_ROM_PATCH }, { MT7922_FIRMWARE_WM, MT7922_ROM_PATCH }, { MT7925_FIRMWARE_WM, MT7925_ROM_PATCH } };
    if ((e = unpack_group(f[sc->sc_hwtype][0], f[sc->sc_hwtype][1]))) return e;
    if (!(rxbuf = mwx_heap_get(RXQ * FRAME_SZ))) return ENOMEM;
    if (sc->sc_hwtype == MWX_HW_MT7925) mwx_set(sc, MT_HW_EMI_CTL, MT_HW_EMI_CTL_SLPPROT_EN);
    mwx_set(sc, MT_MCU2HOST_SW_INT_ENA, MT_MCU_CMD_WAKE_RX_PCIE);
    if ((e = mwx_wfsys_reset(sc))) return e;
    mwx_write(sc, MT_WFDMA0_HOST_INT_ENA, 0);
    if ((e = mwx_txwi_alloc(sc, MWX_TXWI_MAX)) || (e = mwx_dma_alloc(sc))) return e;
    sc->sc_alpha2[0] = sc->sc_alpha2[1] = '0';
    ic->ic_if.if_softc = sc; ic->ic_opmode = IEEE80211_M_STA; ic->ic_bss = &bss.ni; ic->ic_ibss_chan = &ic->ic_channels[1]; ic->ic_state = IEEE80211_S_SCAN;
    bss.ni.ni_ic = ic; bss.ni.ni_chan = &ic->ic_channels[1]; bss.ni.ni_intval = 100; bss.wcid = 1;
    if (start_all(sc)) return EIO;
    memcpy(ic->ic_myaddr, sc->sc_lladdr, 6);
    ath_dbg("mwx: memory left %d KB", (int)(heap_left() >> 10));
    return 0;
}

/* ---- сети ---- */
static int do_scan(struct mwx_softc *sc)
{
    static u32 last;
    if ((sc->sc_flags & MWX_FLAG_SCANNING) || (last && timer_ticks() - last < 200)) return 1;
    int e;
    sc->sc_ic.ic_state = IEEE80211_S_SCAN;
    if (sc->sc_hwtype == MWX_HW_MT7925) { sc->sc_flags |= MWX_FLAG_SCANNING; e = mt7925_mcu_hw_scan(sc, 0); tuned = 0; }       /* поиск уводит карту на другой канал */
    else e = mt7921_mcu_hw_scan(sc, 0);
    if (e) { ath_dbg("mwx: scan did not start (%d)", e); return 0; }
    last = timer_ticks() | 1;
    return 1;
}
static int join(struct mwx_softc *sc, const u8 *ap)  /* знакомство: настроить прошивку на точку и канал */
{
    struct ieee80211_node *ni = &bss.ni;
    int new = sc->sc_hwtype == MWX_HW_MT7925, e;
    if (curch > 13) return 0;
    if (tuned && !memcmp(ni->ni_bssid, ap, 6) && ni->ni_chan == &sc->sc_ic.ic_channels[curch]) return 1;
    if (sc->sc_flags & MWX_FLAG_SCANNING) { if (new) mt7925_mcu_hw_scan_cancel(sc); else mt7921_mcu_hw_scan_cancel(sc); sleep_ms(20); }
    memcpy(ni->ni_macaddr, ap, 6); memcpy(ni->ni_bssid, ap, 6);
    ni->ni_chan = &sc->sc_ic.ic_channels[curch]; ni->ni_associd = 0; ni->ni_dtimperiod = 1; ni->ni_intval = 100;
    sc->sc_ic.ic_state = IEEE80211_S_AUTH; tuned = 0;
    e = new ? mt7925_set_channel(sc) : mt7921_set_channel(sc);
    if (!e) e = mwx_mcu_set_deep_sleep(sc, 0);
    if (!e) e = mwx_mac_wtbl_update(sc, bss.wcid);
    if (!e) e = new ? mt7925_mac_sta_update(sc, ni, 1) : mt7921_mac_sta_update(sc, ni, 1, 1);
    if (e || mwx_broken) { ath_dbg("mwx: cannot tune to the network (%d)", e); mwx_broken = 1; return 0; }
    return tuned = 1;
}
static int i_tx(const u8 *f, int len)
{
    struct mwx_softc *sc = &sc0;
    u8 fc = f[0];
    if (len < 24 || len > 2000) return 0;
    if (mwx_broken) { static u32 t; if (t && timer_ticks() - t < 300) return 0; t = timer_ticks() | 1; ath_dbg("mwx: starting the card again"); if (restart()) return 0; }
    mwx_poll_card(sc);
    if (fc == 0x40) {                                /* "кто здесь?": прошивка сама обходит все каналы */
        int ok = curch == 1 || !(sc->sc_flags & MWX_FLAG_SCANNING) ? do_scan(sc) : 1;
        if (curch >= 13) for (int k = 0; k < 250 && (sc->sc_flags & MWX_FLAG_SCANNING) && !mwx_broken; k++) { mwx_poll_card(sc); sleep_ms(10); }
        return ok;
    }
    if (fc == 0xB0 && !join(sc, f + 4)) return 0;
    if (!tuned) return 0;
    for (int k = 0; k < 50 && (mwx_dma_available_slots(&sc->sc_txq) < 4 || !LIST_FIRST(&sc->sc_txwi.mt_freelist)); k++) { mwx_poll_card(sc); sleep_ms(1); }
    struct mbuf *m = mwx_mget(len);
    if (!m) { n_txerr++; return 0; }
    memcpy(m->m_data, f, len);
    if (mwx_tx(sc, m, &bss.ni)) {
        static int fails;
        m_freem(m); n_txerr++;
        if (++fails > 20) { fails = 0; ath_dbg("mwx: frames do not leave the card"); mwx_broken = 1; }
        return 0;
    }
    n_tx++;
    if (fc == 0xC0 || fc == 0xA0) { for (int k = 0; k < 5; k++) { sleep_ms(10); mwx_poll_card(sc); } tuned = 0; }
    mwx_poll_card(sc);
    return 1;
}
static int i_rx(u8 *f, int max, int *rssi)
{
    struct mwx_softc *sc = &sc0;
    mwx_poll_card(sc);
    if (rxq_h == rxq_t) return 0;
    int n = rxq_i[rxq_h].len;
    if (n > max) n = max;
    memcpy(f, rxbuf + rxq_h * FRAME_SZ, n);
    if (rssi) *rssi = rxq_i[rxq_h].rssi;
    rxq_h = (rxq_h + 1) % RXQ;
    u8 fc = f[0] & 0xFC;
    if ((fc == 0x10 || fc == 0x30) && n >= 30 && tuned && !mwx_broken && !memcmp(f + 10, bss.ni.ni_bssid, 6) && !f[26] && !f[27]) {
        bss.ni.ni_associd = f[28] | f[29] << 8; sc->sc_ic.ic_state = IEEE80211_S_RUN;      /* приняли в сеть: сказать прошивке */
        if (sc->sc_hwtype == MWX_HW_MT7925) mt7925_mcu_set_rts_thresh(sc, 0x92b); else mt7921_mcu_set_rts_thresh(sc, 0x92b, 0);
    }
    return n;
}
static void i_channel(int ch) { if (ch >= 1 && ch <= 14) curch = ch; }

int mwx_card(struct pci_device *p, struct wradio *r, char *name, int size)
{
    static const char *const nm[4] = { "MT7920", "MT7921", "MT7922", "MT7925" };
    mwx_pdev = p;
    mwx_broken = 0;
    if (attach(&sc0)) { sc0.sc_txq.mq_desc = 0; return 0; }
    memcpy(r->mac, sc0.sc_lladdr, 6);
    r->tx = i_tx; r->rx = i_rx; r->channel = i_channel;
    snprintf(name, size, "MediaTek Wi-Fi %d %s", sc0.sc_hwtype == MWX_HW_MT7925 ? 7 : 6, nm[sc0.sc_hwtype]);
    return 1;
}
void mwx_give(u8 *at, int n) { pack_at = at; pack_len = n; }
int mwx_op(int op, u32 *o)
{
    if (op == 7) return restart() ? -1 : 1;
    if (op == 8) { o[0] = n_rx; o[1] = n_bad; o[2] = 0; o[3] = n_tx; return 1; }
    kprintf("MediaTek: frames in %u (broken %u, dropped %u), out %u (errors %u), flags %x%s\n", n_rx, n_bad, n_drop, n_tx, n_txerr, sc0.sc_flags, mwx_broken ? ", STOPPED" : "");
    return 1;
}
