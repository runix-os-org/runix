/* ============================================================
   bwfm.c — (4.7) Wi-Fi Broadcom PCI Express с "умной" прошивкой:
   BCM4350, 4354, 4356, 4358, 4371, 43570, 43602 (ноутбуки 2014–2018,
   в том числе MacBook 2015–2017).

   Такой чип сам ищет сети, знакомится с роутером и шифрует. Система
   даёт ему команды ("найди", "войди в сеть", "вот ключ") через кольца
   сообщений в общей памяти, а он в ответ присылает события и кадры
   Ethernet. Стек Runix (wlan.c) привык к простому радио, поэтому для
   него мы изображаем роутер: найденные сети — кадры-маяки, удачный
   вход — ответы "знакомство ок" и "вступление ок". Рукопожатие WPA2
   проходит в wpa.c, готовые ключи отдаём чипу (radio.key).

   Порядок работы с чипом — по драйверу bwfm из OpenBSD:
   Copyright (c) 2010-2016 Broadcom Corporation
   Copyright (c) 2016,2017 Patrick Wildt <patrick@blueri.se>   (лицензия ISC, см. bwfmreg.h)
   ============================================================ */
#include "os.h"
#include "bwfmreg.h"
#include "if_bwfm_pci.h"

#define DRVN "bwfm"
#include "fullmac.inc"

/* ---------- память драйвера: сразу за модулем ---------- */
#define MEM      (RTW89_BASE + 0x100000)
#define MEM_END  (RTW89_BASE + 0xB00000)           /* дальше — распакованная прошивка (glue.c) */
#define PKT      2048
#define N_RX     255                                /* буферов для кадров */
#define N_CTL    16                                 /* и для ответов и событий, по 8 КБ */
#define N_TX     256
#define N_CMD    8
#define N_FLOW   512
static u32 mem_at;
static u8 *mem(u32 n) { mem_at = (mem_at + 63) & ~63u; u8 *p = (u8 *)M(mem_at); if (mem_at + n > MEM_END) return 0; mem_at += n; memset(p, 0, n); return p; }

static u32 pa;                                      /* где карта на шине PCI */
static int chip, crev, up, shver;
static u32 rambase, ramsize, shared, sflags;

/* ---------- ядра внутри чипа ---------- */
static struct core { u16 id; u8 rev; u32 base, wrap; } cores[24];
static int ncore;
static u32 win = 1;
static void window(u32 a) { a &= ~0xFFFu; if (a != win) { cfg_wr(pa, BWFM_PCI_BAR0_WINDOW, a); if (cfg_rd(pa, BWFM_PCI_BAR0_WINDOW) != a) cfg_wr(pa, BWFM_PCI_BAR0_WINDOW, a); win = a; } }
static u32 br(u32 a) { window(a); return reg_rd(a & 0xFFF); }
static void bw(u32 a, u32 v) { window(a); reg_wr(a & 0xFFF, v); }
static struct core *core(int id, int k) { for (int i = 0; i < ncore; i++) if (cores[i].id == id && !k--) return &cores[i]; return 0; }
static u32 pcie(u32 r) { return reg_rd(0x2000 + r); }                   /* регистры ядра PCIe видны всегда */
static void pcie_wr(u32 r, u32 v) { reg_wr(0x2000 + r, v); }

static int regaddr(u32 *e, u32 *base, u32 *wrap)
{
    u32 v = br(*e); int t = v & 15, wt;
    *base = *wrap = 0;
    if (t == BWFM_DMP_DESC_MASTER_PORT) { wt = BWFM_DMP_SLAVE_TYPE_MWRAP; *e += 4; }
    else if ((t & ~8) == BWFM_DMP_DESC_ADDRESS) wt = BWFM_DMP_SLAVE_TYPE_SWRAP;
    else return 0;
    for (int k = 0; k < 200 && (!*base || !*wrap); k++) {
        for (int j = 0; ; j++) {
            v = br(*e); t = v & 15;
            if (t == BWFM_DMP_DESC_COMPONENT) return 1;
            if (t == BWFM_DMP_DESC_EOT || j > 200) return 0;
            *e += 4;
            if ((t & ~8) == BWFM_DMP_DESC_ADDRESS) break;
        }
        if (t & 8) *e += 4;
        int sz = v >> 4 & 3, st = v >> 6 & 3;
        if (sz == BWFM_DMP_SLAVE_SIZE_DESC) *e += br(*e) & 8 ? 8 : 4;
        if (sz > BWFM_DMP_SLAVE_SIZE_8K) continue;
        if (!*base && st == BWFM_DMP_SLAVE_TYPE_SLAVE) *base = v & BWFM_DMP_SLAVE_ADDR_BASE;
        if (!*wrap && st == wt) *wrap = v & BWFM_DMP_SLAVE_ADDR_BASE;
    }
    return 1;
}
static void find_cores(void)
{
    u32 e = br(BWFM_CHIP_BASE + BWFM_CHIP_REG_EROMPTR), base, wrap; int t = 0;
    ncore = 0;
    for (int k = 0; k < 1000 && t != BWFM_DMP_DESC_EOT; k++) {
        u32 a = br(e); t = a & 15; e += 4;
        if (t != BWFM_DMP_DESC_COMPONENT) continue;
        u32 b = br(e); t = b & 15; e += 4;
        if (t != BWFM_DMP_DESC_COMPONENT) return;
        int id = a >> 8 & 0xFFF, wraps = (b >> 14 & 31) + (b >> 19 & 31);
        if (!wraps && id != BWFM_AGENT_CORE_PMU && id != BWFM_AGENT_CORE_GCI) continue;
        if (!regaddr(&e, &base, &wrap) || ncore == 24) continue;
        cores[ncore].id = id; cores[ncore].rev = b >> 24; cores[ncore].base = base; cores[ncore++].wrap = wrap;
    }
}
static void c_off(struct core *c, u32 pre, u32 rst)
{
    if (!(br(c->wrap + BWFM_AGENT_RESET_CTL) & 1)) {
        bw(c->wrap + BWFM_AGENT_IOCTL, pre | 3); br(c->wrap + BWFM_AGENT_IOCTL);
        bw(c->wrap + BWFM_AGENT_RESET_CTL, 1); US(20);
        for (int i = 0; i < 300 && br(c->wrap + BWFM_AGENT_RESET_CTL) != 1; i++) ;
    }
    bw(c->wrap + BWFM_AGENT_IOCTL, rst | 3); br(c->wrap + BWFM_AGENT_IOCTL);
}
static void c_reset(struct core *c, u32 pre, u32 rst, u32 post)
{
    c_off(c, pre, rst);
    for (int i = 0; i < 50 && br(c->wrap + BWFM_AGENT_RESET_CTL) & 1; i++) { bw(c->wrap + BWFM_AGENT_RESET_CTL, 0); US(60); }
    bw(c->wrap + BWFM_AGENT_IOCTL, post | 1); br(c->wrap + BWFM_AGENT_IOCTL);
}
static void halt_cpu(void)                          /* процессор чипа — стоп, радио — выключить */
{
    struct core *c = core(BWFM_AGENT_CORE_ARM_CR4, 0);
    u32 v = br(c->wrap + BWFM_AGENT_IOCTL) & BWFM_AGENT_IOCTL_ARMCR4_CPUHALT;
    c_reset(c, v, BWFM_AGENT_IOCTL_ARMCR4_CPUHALT, BWFM_AGENT_IOCTL_ARMCR4_CPUHALT);
    for (int i = 0; (c = core(BWFM_AGENT_CORE_80211, i)); i++) c_off(c, BWFM_AGENT_D11_IOCTL_PHYRESET | BWFM_AGENT_D11_IOCTL_PHYCLOCKEN, BWFM_AGENT_D11_IOCTL_PHYCLOCKEN);
}
static u32 pcie_cfg(u32 r) { pcie_wr(BWFM_PCI_PCIE2REG_CONFIGADDR, r); return pcie(BWFM_PCI_PCIE2REG_CONFIGDATA); }
static int chip_start(void)
{
    win = 1;
    u32 v = br(BWFM_CHIP_BASE);
    chip = v & 0xFFFF; crev = v >> 16 & 15;
    if (v == 0xFFFFFFFFu || v >> 28 != BWFM_CHIP_CHIPID_TYPE_SOCI_AI) { ath_dbg("bwfm: the chip does not answer (%08x)", v); return 0; }
    find_cores();
    struct core *cr4 = core(BWFM_AGENT_CORE_ARM_CR4, 0), *cc = core(BWFM_AGENT_CORE_CHIPCOMMON, 0), *pc = core(BWFM_AGENT_CORE_PCIE2, 0);
    ath_dbg(chip > 0xA000 ? "bwfm: chip BCM%d rev %d, %d cores" : "bwfm: chip BCM%x rev %d, %d cores", chip, crev, ncore);
    if (!cr4 || !cc || !pc) { ath_dbg("bwfm: this chip is built differently"); return 0; }
    halt_cpu();
    u32 lc = cfg_rd(pa, BWFM_PCI_CFGREG_LINK_STATUS_CTRL);
    cfg_wr(pa, BWFM_PCI_CFGREG_LINK_STATUS_CTRL, lc & ~BWFM_PCI_CFGREG_LINK_STATUS_CTRL_ASPM_ENAB);
    bw(cc->base + BWFM_CHIP_REG_WATCHDOG, 4); MS(100);                  /* сброс всего чипа */
    win = 1; window(pc->base);
    if (pc->rev <= 13) {
        static const u16 keep[] = { BWFM_PCI_CFGREG_STATUS_CMD, BWFM_PCI_CFGREG_PM_CSR, BWFM_PCI_CFGREG_MSI_CAP, BWFM_PCI_CFGREG_MSI_ADDR_L, BWFM_PCI_CFGREG_MSI_ADDR_H, BWFM_PCI_CFGREG_MSI_DATA,
            BWFM_PCI_CFGREG_LINK_STATUS_CTRL2, BWFM_PCI_CFGREG_RBAR_CTRL, BWFM_PCI_CFGREG_PML1_SUB_CTRL1, BWFM_PCI_CFGREG_REG_BAR2_CONFIG, BWFM_PCI_CFGREG_REG_BAR3_CONFIG };
        for (unsigned i = 0; i < sizeof(keep) / 2; i++) { u32 x = pcie_cfg(keep[i]); pcie_wr(BWFM_PCI_PCIE2REG_CONFIGDATA, x); }
    }
    v = pcie(BWFM_PCI_PCIE2REG_MAILBOXINT); if (v != 0xFFFFFFFFu) pcie_wr(BWFM_PCI_PCIE2REG_MAILBOXINT, v);
    halt_cpu();
    v = br(cr4->base + BWFM_ARMCR4_CAP); ramsize = 0; rambase = 0x180000;
    for (u32 i = 0; i < (v & 15) + (v >> 4 & 15); i++) { bw(cr4->base + BWFM_ARMCR4_BANKIDX, i); u32 x = br(cr4->base + BWFM_ARMCR4_BANKINFO); ramsize += ((x & 0x7F) + 1) * (x & BWFM_ARMCR4_BANKINFO_BLK_1K_MASK ? 1024 : 8192); }
    window(pc->base);
    v = pcie_cfg(BWFM_PCI_CFGREG_REG_BAR2_CONFIG); pcie_wr(BWFM_PCI_PCIE2REG_CONFIGDATA, v);
    return 1;
}

/* ---------- прошивка ---------- */
static int boot_fw(const u8 *f, u32 n)
{
    if (n >= BWFM_RAMSIZE + 8 && get32(f + BWFM_RAMSIZE) == BWFM_RAMSIZE_MAGIC) ramsize = get32(f + BWFM_RAMSIZE + 4);
    if (ramsize < 0x40000 || rambase + ramsize > 0x400000 || n > ramsize - 4) { ath_dbg("bwfm: the firmware (%d) does not fit, chip memory %d", n, ramsize); return 0; }
    if (chip == 43602) {
        struct core *c = core(BWFM_AGENT_CORE_ARM_CR4, 0);
        bw(c->base + 0x40, 5); bw(c->base + 0x4C, 0); bw(c->base + 0x40, 7); bw(c->base + 0x4C, 0);
    }
    for (u32 i = 0; i < n; i += 4) { u32 v = 0; memcpy(&v, f + i, n - i < 4 ? n - i : 4); tcm_wr32(rambase + i, v); }
    for (u32 i = 0; i < n / 4 * 4; i += 4) if (tcm_rd32(rambase + i) != get32(f + i)) { ath_dbg("bwfm: chip memory error at %x", i); return 0; }
    tcm_wr32(rambase + ramsize - 4, 0);
    struct core *c;
    if (chip == 43602 && (c = core(BWFM_AGENT_INTERNAL_MEM, 0))) c_reset(c, 0, 0, 0);
    tcm_wr32(0, get32(f));                          /* первая команда процессору — на вход прошивки */
    c_reset(core(BWFM_AGENT_CORE_ARM_CR4, 0), BWFM_AGENT_IOCTL_ARMCR4_CPUHALT, 0, 0);
    shared = 0;
    for (int i = 0; i < 100 && !shared; i++) { MS(50); shared = tcm_rd32(rambase + ramsize - 4); }
    if (shared < rambase || shared > rambase + ramsize - 0x80 || shared & 3) { ath_dbg("bwfm: the firmware did not start (%08x)", shared); return 0; }
    sflags = tcm_rd32(shared); shver = sflags & BWFM_SHARED_INFO_VERSION_MASK;
    if (shver < BWFM_SHARED_INFO_MIN_VERSION || shver > BWFM_SHARED_INFO_MAX_VERSION) { ath_dbg("bwfm: firmware interface %d is unknown", shver); return 0; }
    return 1;
}

/* ---------- кольца ---------- */
struct ring { u32 w_at, r_at, w, r, n, sz; u8 *m; };
static struct ring h_ctl, h_rx, d_ctl, d_tx, d_rx, flow;
static u8 *idx_mem; static int idx_sz;
static u32 idx_rd(u32 a) { mb(); return idx_sz ? *(volatile u16 *)(idx_mem + a) : tcm_rd16(a); }
static void idx_wr(u32 a, u32 v) { mb(); if (idx_sz) *(volatile u16 *)(idx_mem + a) = v; else tcm_wr16(a, v); }
static int ring_new(struct ring *q, int n, int sz, u32 w, u32 r, int k, int step, u32 *desc)
{
    memset(q, 0, sizeof(*q)); q->w_at = w + k * step; q->r_at = r + k * step; q->n = n; q->sz = sz;
    idx_wr(q->r_at, 0); idx_wr(q->w_at, 0);
    if (!(q->m = mem(n * sz))) return 0;
    if (desc) {
        tcm_wr32(*desc + BWFM_RING_MEM_BASE_ADDR_LOW, bus(q->m)); tcm_wr32(*desc + BWFM_RING_MEM_BASE_ADDR_HIGH, 0);
        tcm_wr16(*desc + BWFM_RING_MAX_ITEM, n); tcm_wr16(*desc + BWFM_RING_LEN_ITEMS, sz);
        *desc += BWFM_RING_MEM_SZ;
    }
    return 1;
}
static void *slot(struct ring *q)                   /* свободное место; запись видна чипу только после push */
{
    q->r = idx_rd(q->r_at);
    if (q->r >= q->n || (q->w + 1) % q->n == q->r) return 0;
    void *p = q->m + q->w * q->sz; memset(p, 0, q->sz);
    return p;
}
static void bell(void) { pcie_wr(sflags & BWFM_SHARED_INFO_SHARED_DAR ? BWFM_PCI_64_PCIE2REG_H2D_MAILBOX_0 : BWFM_PCI_PCIE2REG_H2D_MAILBOX_0, 1); }
static void push(struct ring *q) { q->w = (q->w + 1) % q->n; idx_wr(q->w_at, q->w); mb(); bell(); }

static u8 *rx_mem, *ctl_mem, *tx_mem, *cmd_mem;
static u8 tx_used[N_TX]; static int tx_busy;
static u32 rx_off;
static int flow_on;                                 /* 0 нет, 1 открываем, 2 открыта, 3 закрываем */
static void post_rx(int id)
{
    struct msgbuf_rx_bufpost *q = slot(&h_rx);
    if (!q) return;
    q->msg.msgtype = MSGBUF_TYPE_RXBUF_POST; q->msg.request_id = id; q->data_buf_len = PKT; q->data_buf_addr.low_addr = bus(rx_mem + id * PKT);
    push(&h_rx);
}
static void post_ctl(int id)                        /* 0..7 — под ответы на команды, 8..15 — под события */
{
    struct msgbuf_rx_ioctl_resp_or_event *q = slot(&h_ctl);
    if (!q) return;
    q->msg.msgtype = id < 8 ? MSGBUF_TYPE_IOCTLRESP_BUF_POST : MSGBUF_TYPE_EVENT_BUF_POST;
    q->msg.request_id = 0x1000 + id; q->host_buf_len = MSGBUF_MAX_CTL_PKT_SIZE; q->host_buf_addr.low_addr = bus(ctl_mem + id * MSGBUF_MAX_CTL_PKT_SIZE);
    push(&h_ctl);
}
static int rings_start(void)
{
    struct bwfm_pci_ringinfo ri;
    u32 at = tcm_rd32(shared + BWFM_SHARED_RING_INFO_ADDR), wd, rd, wh, rh, step = 4, subs, comps = 3;
    if (at < rambase || at > rambase + ramsize - sizeof(ri)) { ath_dbg("bwfm: bad ring table %08x", at); return 0; }
    if (shver >= 6) {
        u32 cap = shver | BWFM_SHARED_HOST_CAP_DS_NO_OOB_DW;
        if (sflags & BWFM_SHARED_INFO_HOSTRDY_DB1) cap |= BWFM_SHARED_HOST_CAP_H2D_ENABLE_HOSTRDY;
        if (sflags & BWFM_SHARED_INFO_SHARED_DAR) cap |= BWFM_SHARED_HOST_CAP_H2D_DAR;
        tcm_wr32(shared + BWFM_SHARED_HOST_CAP, cap); tcm_wr32(shared + BWFM_SHARED_HOST_CAP2, 0);
    }
    rx_off = tcm_rd32(shared + BWFM_SHARED_RX_DATAOFFSET); if (rx_off > 256) rx_off = 0;
    for (u32 i = 0; i < sizeof(ri); i += 2) { u16 v = tcm_rd16(at + i); memcpy((u8 *)&ri + i, &v, 2); }
    subs = shver >= 6 ? ri.max_submissionrings : ri.max_flowrings; if (shver >= 6) comps = ri.max_completionrings;
    if (subs < 3 || subs > 2048 || comps < 3 || comps > 2048) { ath_dbg("bwfm: bad ring count %d %d", subs, comps); return 0; }
    idx_sz = !(sflags & BWFM_SHARED_INFO_DMA_INDEX) ? 0 : sflags & BWFM_SHARED_INFO_DMA_2B_IDX ? 2 : 4;
    if (idx_sz) {                                   /* указатели колец — в нашей памяти */
        step = idx_sz;
        if (!(idx_mem = mem((subs + comps) * step * 2))) return 0;
        wh = 0; rh = subs * step; wd = rh + subs * step; rd = wd + comps * step;
        ri.h2d_w_idx_hostaddr_low = bus(idx_mem) + wh; ri.h2d_r_idx_hostaddr_low = bus(idx_mem) + rh;
        ri.d2h_w_idx_hostaddr_low = bus(idx_mem) + wd; ri.d2h_r_idx_hostaddr_low = bus(idx_mem) + rd;
        ri.h2d_w_idx_hostaddr_high = ri.h2d_r_idx_hostaddr_high = ri.d2h_w_idx_hostaddr_high = ri.d2h_r_idx_hostaddr_high = 0;
        for (u32 i = 0; i < sizeof(ri); i += 2) { u16 v; memcpy(&v, (u8 *)&ri + i, 2); tcm_wr16(at + i, v); }
    } else { wh = ri.h2d_w_idx_ptr; rh = ri.h2d_r_idx_ptr; wd = ri.d2h_w_idx_ptr; rd = ri.d2h_r_idx_ptr; }
    u32 d = ri.ringmem;
    if (!ring_new(&h_ctl, 64, 40, wh, rh, 0, step, &d) || !ring_new(&h_rx, 1024, 32, wh, rh, 1, step, &d) || !ring_new(&d_ctl, 64, 24, wd, rd, 0, step, &d)
        || !ring_new(&d_tx, 1024, shver >= 7 ? 24 : 16, wd, rd, 1, step, &d) || !ring_new(&d_rx, 1024, shver >= 7 ? 40 : 32, wd, rd, 2, step, &d)
        || !ring_new(&flow, N_FLOW, 48, wh, rh, 2, step, 0)) return 0;
    u8 *scr = mem(64), *upd = mem(1024);
    rx_mem = mem(N_RX * PKT); ctl_mem = mem(N_CTL * MSGBUF_MAX_CTL_PKT_SIZE); tx_mem = mem(N_TX * PKT); cmd_mem = mem(N_CMD * PKT);
    if (!cmd_mem || !tx_mem || !ctl_mem || !rx_mem || !upd) return 0;
    tcm_wr32(shared + BWFM_SHARED_DMA_SCRATCH_ADDR_LOW, bus(scr)); tcm_wr32(shared + BWFM_SHARED_DMA_SCRATCH_ADDR_HIGH, 0); tcm_wr32(shared + BWFM_SHARED_DMA_SCRATCH_LEN, 8);
    tcm_wr32(shared + BWFM_SHARED_DMA_RINGUPD_ADDR_LOW, bus(upd)); tcm_wr32(shared + BWFM_SHARED_DMA_RINGUPD_ADDR_HIGH, 0); tcm_wr32(shared + BWFM_SHARED_DMA_RINGUPD_LEN, 1024);
    window(core(BWFM_AGENT_CORE_PCIE2, 0)->base);
    pcie_wr(BWFM_PCI_PCIE2REG_MAILBOXMASK, 0);      /* прерывания не нужны: кольца смотрим сами */
    if (sflags & BWFM_SHARED_INFO_HOSTRDY_DB1) pcie_wr(sflags & BWFM_SHARED_INFO_SHARED_DAR ? BWFM_PCI_64_PCIE2REG_H2D_MAILBOX_1 : BWFM_PCI_PCIE2REG_H2D_MAILBOX_1, 1);
    int most = tcm_rd16(shared + BWFM_SHARED_MAX_RXBUFPOST); if (!most || most > N_RX) most = N_RX;
    for (int i = 0; i < most; i++) post_rx(i);
    for (int i = 0; i < N_CTL; i++) post_ctl(i);
    memset(tx_used, 0, sizeof(tx_used)); tx_busy = 0;
    return 1;
}

/* ---------- приём сообщений чипа ---------- */
static struct { int wait, id, status, len; u8 *buf; int max; } cmd;
static u16 cmd_no; static u8 cmd_used[N_CMD];
static void event(const u8 *p, u32 n)
{
    struct bwfm_event e;
    if (n < sizeof(e)) return;
    memcpy(&e, p, sizeof(e));
    if (p[12] != 0x88 || p[13] != 0x6C || memcmp(e.hdr.oui, BWFM_BRCM_OUI, 3)) return;
    u32 type = swab32(e.msg.event_type), st = swab32(e.msg.status), fl = swab16(e.msg.flags), dl = swab32(e.msg.datalen);
    if (dl > n - sizeof(e)) return;
    ev_do(type, st, fl, p + sizeof(e), dl);
}
static void msg_in(const u8 *b)
{
    const struct msgbuf_common_hdr *h = (const void *)b;
    u32 id = h->request_id;
    switch (h->msgtype) {
    case MSGBUF_TYPE_IOCTLPTR_REQ_ACK: if (id < N_CMD) cmd_used[id] = 0; break;
    case MSGBUF_TYPE_IOCTL_CMPLT: {
        const struct msgbuf_ioctl_resp_hdr *r = (const void *)b;
        if (id < 0x1000 || id >= 0x1008) { n_bad++; break; }
        if (cmd.wait && r->trans_id == cmd.id) {
            cmd.wait = 0; cmd.status = (s16)r->compl_hdr.status; cmd.len = r->resp_len;
            int k = cmd.len < cmd.max ? cmd.len : cmd.max;
            if (cmd.buf && k > 0) memcpy(cmd.buf, ctl_mem + (id - 0x1000) * MSGBUF_MAX_CTL_PKT_SIZE, k);
        }
        post_ctl(id - 0x1000);
        break; }
    case MSGBUF_TYPE_WL_EVENT: {
        const struct msgbuf_rx_event *r = (const void *)b;
        if (id < 0x1008 || id >= 0x1010) { n_bad++; break; }
        if (r->event_data_len + rx_off <= MSGBUF_MAX_CTL_PKT_SIZE) event(ctl_mem + (id - 0x1000) * MSGBUF_MAX_CTL_PKT_SIZE + rx_off, r->event_data_len);
        post_ctl(id - 0x1000);
        break; }
    case MSGBUF_TYPE_TX_STATUS: if (id - 1 < N_TX && tx_used[id - 1]) { tx_used[id - 1] = 0; tx_busy--; } break;
    case MSGBUF_TYPE_RX_CMPLT: {
        const struct msgbuf_rx_complete *r = (const void *)b;
        if (id >= N_RX) { n_bad++; break; }
        u32 o = r->data_offset ? r->data_offset : rx_off;
        if (o + r->data_len <= PKT) frame_in(rx_mem + id * PKT + o, r->data_len); else n_bad++;
        post_rx(id);
        break; }
    case MSGBUF_TYPE_FLOW_RING_CREATE_CMPLT: { const struct msgbuf_flowring_create_resp *r = (const void *)b; if (flow_on == 1) flow_on = r->compl_hdr.status ? 0 : 2; if (r->compl_hdr.status) ath_dbg("bwfm: no transmit queue (%d)", r->compl_hdr.status); break; }
    case MSGBUF_TYPE_FLOW_RING_DELETE_CMPLT: if (flow_on == 3) flow_on = 0; break;
    }
}
static void lost(const char *s) { if (!dead) ath_dbg("bwfm: %s", s); dead = 1; link_down(); }
static void ring_in(struct ring *q)
{
    q->w = idx_rd(q->w_at);
    if (q->w >= q->n) { lost("the card is lost"); return; }
    for (int k = 0; q->r != q->w && k < 64; k++) {
        msg_in(q->m + q->r * q->sz + rx_off);
        q->r = (q->r + 1) % q->n; idx_wr(q->r_at, q->r);
    }
}
static void poll(void)
{
    static int in;
    if (in || dead || !h_ctl.m) return;
    in = 1;
    ring_in(&d_ctl); ring_in(&d_tx);
    if (joining != 1 && joining != 2 && q_w - q_r < Q_N - 24) ring_in(&d_rx);      /* пока входим — рукопожатие подождёт в кольце */
    static u32 mbt;
    if (timer_ticks() - mbt > 5) {                  /* прошивка просится подремать или упала */
        mbt = timer_ticks();
        u32 a = tcm_rd32(shared + BWFM_SHARED_DTOH_MB_DATA_ADDR), v = a >= rambase && a < rambase + ramsize ? tcm_rd32(a) : 0;
        if (a == 0xFFFFFFFFu) lost("the card is lost");
        else if (v) {
            tcm_wr32(a, 0);
            if (v & BWFM_PCI_D2H_DEV_FWHALT) lost("the firmware stopped");
            if (v & BWFM_PCI_D2H_DEV_DS_ENTER_REQ) {
                u32 h = tcm_rd32(shared + BWFM_SHARED_HTOD_MB_DATA_ADDR);
                if (h >= rambase && h < rambase + ramsize) { tcm_wr32(h, BWFM_PCI_H2D_HOST_DS_ACK); cfg_wr(pa, BWFM_PCI_REG_SBMBX, 1); if (core(BWFM_AGENT_CORE_PCIE2, 0)->rev <= 13) cfg_wr(pa, BWFM_PCI_REG_SBMBX, 1); }
            }
        }
    }
    in = 0;
}

/* ---------- команды прошивке ---------- */
static int dcmd(int c, void *buf, int n, int back)  /* 1 — вышло; back — ответ положить в buf */
{
    struct msgbuf_ioctl_req_hdr *q; int k = 0;
    if (dead || n > 1518) return 0;
    for (int i = 0; ; i++) {
        for (k = 0; k < N_CMD && cmd_used[k]; k++) ;
        if (k < N_CMD && (q = slot(&h_ctl))) break;
        if (i > 200) return 0;
        poll(); US(1000);
    }
    memcpy(cmd_mem + k * PKT, buf, n); cmd_used[k] = 1;
    cmd.id = ++cmd_no; cmd.wait = 1; cmd.status = -1; cmd.buf = back ? buf : 0; cmd.max = n;
    q->msg.msgtype = MSGBUF_TYPE_IOCTLPTR_REQ; q->msg.request_id = k; q->cmd = c; q->trans_id = cmd.id;
    q->input_buf_len = q->output_buf_len = n; q->req_buf_addr.low_addr = bus(cmd_mem + k * PKT);
    push(&h_ctl);
    for (int i = 0; i < 20000 && cmd.wait && !dead; i++) { poll(); if (cmd.wait) US(100); }
    if (cmd.wait) { cmd.wait = 0; ath_dbg("bwfm: command %d: no answer", c); return 0; }
    cmd_err = cmd.status;
    return cmd.status >= 0;
}
static void flow_close(void)
{
    if (flow_on == 2) {
        struct msgbuf_tx_flowring_delete_req *q = slot(&h_ctl);
        if (q) { q->msg.msgtype = MSGBUF_TYPE_FLOW_RING_DELETE; q->flow_ring_id = 2; flow_on = 3; push(&h_ctl); }
        for (int i = 0; i < 1000 && flow_on == 3 && !dead; i++) { poll(); US(1000); }
    }
    if (flow_on == 3) ath_dbg("bwfm: the transmit queue does not close");
    flow_on = 0; memset(tx_used, 0, sizeof(tx_used)); tx_busy = 0;
}
static int flow_open(const u8 *da)
{
    if (flow_on == 2) return 1;
    flow.w = flow.r = 0; idx_wr(flow.r_at, 0); idx_wr(flow.w_at, 0);
    struct msgbuf_tx_flowring_create_req *q = slot(&h_ctl);
    if (!q) return 0;
    q->msg.msgtype = MSGBUF_TYPE_FLOW_RING_CREATE; q->flow_ring_id = 2; memcpy(q->da, da, 6); memcpy(q->sa, R->mac, 6);
    q->flow_ring_addr.low_addr = bus(flow.m); q->max_items = N_FLOW; q->len_item = 48;
    flow_on = 1; push(&h_ctl);
    for (int i = 0; i < 2000 && flow_on == 1 && !dead; i++) { poll(); US(1000); }
    if (flow_on == 1) { flow_on = 0; ath_dbg("bwfm: no transmit queue"); }
    return flow_on == 2;
}
static void net_closed(void) { flow_close(); }
static void tx_wait(void) { for (int i = 0; i < 200 && tx_busy && !dead; i++) { poll(); US(1000); } }
static int eth_out(const u8 *da, const u8 *d, int n)
{
    int k;
    if (!flow_open(da)) return 0;
    for (int i = 0; ; i++) {
        for (k = 0; k < N_TX && tx_used[k]; k++) ;
        if (k < N_TX) break;
        if (i > 50 || dead) { n_drop++; return 0; }
        poll(); US(1000);
    }
    struct msgbuf_tx_msghdr *q = slot(&flow);
    if (!q) { n_drop++; return 0; }
    u8 *e = tx_mem + k * PKT;
    memcpy(e, da, 6); memcpy(e + 6, R->mac, 6); memcpy(e + 12, d, n);
    q->msg.msgtype = MSGBUF_TYPE_TX_POST; q->msg.request_id = k + 1; q->flags = BWFM_MSGBUF_PKT_FLAGS_FRAME_802_3; q->seg_cnt = 1;
    memcpy(q->txhdr, e, 14); q->data_len = n - 2; q->data_buf_addr.low_addr = bus(e + 14);
    tx_used[k] = 1; tx_busy++;
    push(&flow);
    return 1;
}
/* ---------- вход ---------- */
int bwfm_start(u32 where, struct wradio *r, char *name, const u8 *(*fw)(int chip, int rev, u32 *n))
{
    u32 n = 0; const u8 *f;
    pa = where; R = r; mem_at = MEM; dead = up = link = joining = scanning = flow_on = 0; q_w = q_r = 0; h_ctl.m = 0; cmd.wait = 0;
    memset(cmd_used, 0, sizeof(cmd_used));
    if (!(qm = mem(Q_N * Q_SZ)) || !chip_start()) return 0;
    if (!(f = fw(chip, crev, &n))) { ath_dbg("bwfm: no firmware for this chip"); return 0; }
    if (!boot_fw(f, n) || !rings_start()) return 0;
    if (!setup()) return 0;
    r->tx = tx; r->rx = rx; r->channel = channel; r->key = key;
    ksprintf(name, chip > 0xA000 ? "Broadcom BCM%d" : "Broadcom BCM%x", chip);
    up = 1;
    return 1;
}
int bwfm_state(u32 *o) { o[0] = n_rx + n_ev; o[1] = n_bad; o[2] = n_drop; o[3] = n_tx; return up && !dead; }
void bwfm_stop(void) { if (ncore) halt_cpu(); cfg_wr(pa, 4, cfg_rd(pa, 4) & 0xFFFF & ~4u); cfg_wr(pa, 4, (cfg_rd(pa, 4) & 0xFFFF) | 6); }      /* заново: чип не должен писать в старые кольца */
void bwfm_info(void) { kprintf("  link %d, frames in %d, out %d, events %d, bad %d, dropped %d%s\n", link, n_rx, n_tx, n_ev, n_bad, n_drop, dead ? " - the card stopped" : ""); }
