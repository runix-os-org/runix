/* athcommon.inc — общее для драйверов Atheros: память, буферы, журнал, PCI, net80211.
   Включают ath/athglue.c (ath5k) и ath9/glue9.c (ath9k). До включения: DRV, POOL, POOL_END, IOB_MEM, IOB_N, IOB_SZ */
static unsigned long pool_at;
static struct io_buffer iobs[IOB_N];
static u8 iob_used[IOB_N];

void *malloc(size_t n)
{
    if (!pool_at) pool_at = POOL;
    pool_at = (pool_at + 15) & ~15ul;
    if (pool_at + n > POOL_END) { ath_dbg("" DRV ": out of memory (%d bytes)", (int)n); return 0; }
    void *p = (void *)pool_at;
    pool_at += n;
    return p;
}
void *zalloc(size_t n) { void *p = malloc(n); if (p) memset(p, 0, n); return p; }
void *calloc(size_t n, size_t sz) { return zalloc(n * sz); }
void free(void *p) { (void)p; }                       /* всё берётся один раз при включении */
void *malloc_phys(size_t n, size_t align)
{
    if (!pool_at) pool_at = POOL;
    pool_at = (pool_at + align - 1) & ~(unsigned long)(align - 1);
    return malloc(n);
}
void free_phys(void *p, size_t n) { (void)p; (void)n; }

struct io_buffer *alloc_iob(size_t len)
{
    if (len > IOB_SZ) { ath_dbg("" DRV ": buffer %d is too big", (int)len); return 0; }
    for (int i = 0; i < IOB_N; i++)
        if (!iob_used[i]) {
            iob_used[i] = 1;
            struct io_buffer *b = &iobs[i];
            b->head = b->data = b->tail = (void *)(IOB_MEM + i * IOB_SZ);
            b->end = (char *)b->head + IOB_SZ;
            return b;
        }
    return 0;
}
void free_iob(struct io_buffer *b)
{
    if (!b) return;
    int i = b - iobs;
    if (i >= 0 && i < IOB_N) iob_used[i] = 0;
}

/* ---- журнал: свой маленький printf (драйвер пишет %lx, %p, %zd, %#x) ---- */
#define DLOG 16
static char dlog[DLOG][100];
static int dlog_n;
static void fmt_v(char *o, int size, const char *f, __builtin_va_list ap)
{
    int n = 0;
#define PUT(c) do { if (n < size - 1) o[n++] = (c); } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int alt = 0, zero = 0, left = 0, w = 0, lng = 0;
        for (;; f++) { if (*f == '#') alt = 1; else if (*f == '0') zero = 1; else if (*f == '-') left = 1; else break; }
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        while (*f == 'l' || *f == 'z' || *f == 'h') { if (*f != 'h') lng++; f++; }
        char t[24]; int k = 0;
        unsigned long v = 0; int neg = 0, base = 10;
        switch (*f) {
        case 's': { const char *s = __builtin_va_arg(ap, const char *); if (!s) s = "(null)";
                    int len = strlen(s); if (!left) while (len < w--) PUT(' ');
                    while (*s) PUT(*s++); if (left) while (len < w--) PUT(' '); continue; }
        case 'c': PUT((char)__builtin_va_arg(ap, int)); continue;
        case '%': PUT('%'); continue;
        case 'p': v = (unsigned long)__builtin_va_arg(ap, void *); base = 16; alt = 1; break;
        case 'd': case 'i': { long x = lng ? __builtin_va_arg(ap, long) : __builtin_va_arg(ap, int);
                              if (x < 0) { neg = 1; v = -x; } else v = x; break; }
        case 'x': case 'X': base = 16; /* дальше как u */
        case 'u': v = lng ? __builtin_va_arg(ap, unsigned long) : __builtin_va_arg(ap, unsigned int); break;
        default: PUT('%'); PUT(*f); continue;
        }
        do { int d = v % base; t[k++] = d < 10 ? '0' + d : 'a' + d - 10; v /= base; } while (v && k < 22);
        if (neg) PUT('-');
        if (alt && base == 16) { PUT('0'); PUT('x'); }
        while (k < w--) PUT(zero ? '0' : ' ');
        while (k) PUT(t[--k]);
    }
    o[n] = 0;
#undef PUT
}
void ath_dbg(const char *fmt, ...)
{
    char b[160];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    fmt_v(b, sizeof(b), fmt, ap);
    __builtin_va_end(ap);
    int n = strlen(b);
    while (n && (b[n - 1] == '\n' || b[n - 1] == ' ')) b[--n] = 0;
    klog(b);
    memcpy(dlog[dlog_n % DLOG], b, 99); dlog[dlog_n % DLOG][99] = 0;
    dlog_n++;
}

/* ---- PCI ---- */
u32 ath_pci_rd(struct pci_device *p, int r)
{ outl(0xCF8, 0x80000000u | p->bus << 16 | p->devfn << 8 | (r & 0xFC)); return inl(0xCFC); }
void ath_pci_wr(struct pci_device *p, int r, u32 v)
{ outl(0xCF8, 0x80000000u | p->bus << 16 | p->devfn << 8 | (r & 0xFC)); outl(0xCFC, v); }
int pci_find_capability(struct pci_device *p, int cap)
{
    if (!(ath_pci_rd(p, 4) >> 16 & 0x10)) return 0;
    int at = ath_pci_rd(p, 0x34) & 0xFC;
    for (int n = 0; at && n < 48; n++) {
        u32 v = ath_pci_rd(p, at);
        if ((int)(v & 0xFF) == cap) return at;
        at = (v >> 8) & 0xFC;
    }
    return 0;
}
void *pci_ioremap(struct pci_device *p, unsigned long a, size_t len)
{
    (void)p; (void)len;                              /* уже показано процессору: pci_bar_map (find_card) */
    return (void *)a;
}

/* ---- net80211 (то, что зовёт драйвер) ---- */
#define RXQ 16
static struct io_buffer *rxq[RXQ];
static int rxq_sig[RXQ], rxq_h, rxq_t;
static u32 n_rx, n_tx, n_txerr, n_rxerr;

struct net80211_device *net80211_alloc(size_t priv)
{
    struct net80211_device *d = zalloc(sizeof(*d));
    if (!d) return 0;
    d->netdev = zalloc(sizeof(struct net_device));
    d->priv = zalloc(priv);
    if (!d->netdev || !d->priv) return 0;
    return d;
}
int net80211_register(struct net80211_device *d, struct net80211_device_operations *ops, struct net80211_hw_info *hw)
{
    d->op = ops; d->hw = hw;
    d->nr_channels = hw->nr_channels;
    for (int i = 0; i < hw->nr_channels && i < NET80211_MAX_CHANNELS; i++) {
        d->channels[i] = hw->channels[i];
        int f = d->channels[i].center_freq;
        d->channels[i].channel_nr = f == 2484 ? 14 : f < 3000 ? (f - 2407) / 5 : (f - 5000) / 5;
        if (!d->channels[i].maxpower) d->channels[i].maxpower = 20;   /* дБм (обычно 17..20) */
    }
    d->nr_rates = hw->nr_rates[NET80211_BAND_2GHZ];
    for (int i = 0; i < d->nr_rates; i++) d->rates[i] = hw->rates[NET80211_BAND_2GHZ][i];
    memcpy(d->netdev->ll_addr, hw->hwaddr, ETH_ALEN);
    return 0;
}
void net80211_unregister(struct net80211_device *d) { (void)d; }
void net80211_free(struct net80211_device *d) { (void)d; }
void net80211_rx(struct net80211_device *d, struct io_buffer *b, int signal, u16 rate)
{
    (void)d; (void)rate;
    int nt = (rxq_t + 1) % RXQ;
    if (nt == rxq_h) { free_iob(b); return; }             /* очередь полна */
    rxq[rxq_t] = b; rxq_sig[rxq_t] = signal; rxq_t = nt;
    n_rx++;
}
void net80211_rx_err(struct net80211_device *d, struct io_buffer *b, int rc) { (void)d; (void)rc; n_rxerr++; if (b) free_iob(b); }
void net80211_tx_complete(struct net80211_device *d, struct io_buffer *b, int retries, int rc)
{ (void)d; (void)retries; if (rc) n_txerr++; free_iob(b); }
u16 net80211_duration(struct net80211_device *dev, int bytes, u16 rate)
{
    struct net80211_channel *chan = &dev->channels[dev->channel];
    u32 kbps = rate * 100;
    int erp = !(rate == 10 || rate == 20 || rate == 55 || rate == 110);
    if (chan->band == NET80211_BAND_5GHZ || erp) {
        int bps = (kbps * 4) / 1000, bits = 22 + (bytes << 3);
        return 16 + 20 + ((bits + bps - 1) / bps) * 4;
    }
    int phy = 144 + 48, data = ((bytes << 3) * 1000 + kbps - 1) / kbps;
    if (dev->phy_flags & NET80211_PHY_USE_SHORT_PREAMBLE) phy >>= 1;
    return 10 + phy + data;
}

