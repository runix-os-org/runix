/* ============================================================
   fullmac.inc — (4.7) верхняя половина драйверов Broadcom: общая для
   bwfm.c (умный чип, кольца сообщений) и ../wl/wl.c (закрытый драйвер wl).
   Обе нижние половины понимают одни и те же команды и события.
   Снизу нужны: poll(), dcmd(), eth_out(), net_closed(), tx_wait().
   Наверх, для wlan.c, изображаем простое радио: найденные сети — кадры-маяки,
   удачный вход — ответы роутера "знакомство ок" и "вступление ок".
   ============================================================ */
static struct wradio *R;
static u32 n_rx, n_tx, n_ev, n_bad, n_drop;
static int dead;
static void poll(void);
static int dcmd(int c, void *buf, int n, int back);  /* команда: 1 — вышло; back — ответ положить в buf */
static int eth_out(const u8 *da, const u8 *d, int n); /* отправить кадр Ethernet: кому и всё после двух адресов */
static void net_closed(void);                         /* связь кончилась */
static void tx_wait(void);                            /* дождаться, пока всё отправленное уйдёт */
static int cmd_err;                                   /* что ответили на последнюю команду */
#ifdef FM_WL                                         /* wl ищет сети и рассказывает о входе немного иначе */
static int scan_go(void);
static void joined(void);
#endif

/* ---------- кадры, которые мы изображаем для wlan.c ---------- */
#define Q_N 96
#define Q_SZ 1600
static u8 *qm; static u16 ql[Q_N]; static s8 qr[Q_N]; static u32 q_w, q_r;
static u8 *q_put(int n, int rssi) { if (q_w - q_r >= Q_N || n > Q_SZ) { n_drop++; return 0; } int k = q_w++ % Q_N; ql[k] = n; qr[k] = rssi; return qm + k * Q_SZ; }
static u8 ap[6];                                    /* роутер, к которому идём */
static int link, joining, scanning;
static int chan_now;
static void mgmt(int fc, const u8 *body, int n)
{
    u8 *f = q_put(24 + n, -50);
    if (!f) return;
    memset(f, 0, 24); f[0] = fc; memcpy(f + 4, R->mac, 6); memcpy(f + 10, ap, 6); memcpy(f + 16, ap, 6); memcpy(f + 24, body, n);
}
static void link_down(void) { if (link) { static const u8 why[2] = { 3, 0 }; mgmt(0xC0, why, 2); } link = 0; }

static int chan_of(u32 s, int d11n)                 /* главный канал из "описания канала" */
{
    int c = s & 0xFF;
    if (d11n) { if ((s & BWFM_CHANSPEC_D11N_BW_MASK) == BWFM_CHANSPEC_D11N_BW_40) c += (s & BWFM_CHANSPEC_D11N_SB_MASK) == BWFM_CHANSPEC_D11N_SB_L ? -2 : 2; return c; }
    int sb = s >> 8 & 7, bwd = s >> 11 & 7;
    return bwd == 3 ? c + (sb ? 2 : -2) : bwd == 4 ? c - 6 + 4 * (sb & 3) : bwd == 5 ? c - 14 + 4 * sb : c;
}
static int io_ver;
static void one_bss(const u8 *b, u32 len)           /* найденная сеть -> кадр-маяк */
{
    struct bwfm_bss_info s;
    memcpy(&s, b, sizeof(s));
    u32 io = s.ie_offset, il = s.ie_length;
    if (io < 60 || io > len || il > len - io) return;
    if (il > 1400) il = 1400;
    int n = 36, has_ch = 0;
    u8 *f = q_put(36 + il + 3, (s16)s.rssi);
    if (!f) return;
    memset(f, 0, 36); f[0] = 0x80; memset(f + 4, 0xFF, 6); memcpy(f + 10, s.bssid, 6); memcpy(f + 16, s.bssid, 6);
    f[32] = s.beacon_period; f[33] = s.beacon_period >> 8; f[34] = s.capability; f[35] = s.capability >> 8;
    for (u32 i = 0; i + 2 <= il; ) {
        int l = b[io + i + 1] + 2;
        if (i + l > il) break;
        if (b[io + i] == 3) has_ch = 1;
        memcpy(f + n, b + io + i, l); n += l; i += l;
    }
    if (!has_ch) { f[n++] = 3; f[n++] = 1; f[n++] = chan_of(s.chanspec, io_ver == 1); }
    ql[(q_w - 1) % Q_N] = n;
}
static u8 early[400]; static u32 early_n;
static void frame_in(const u8 *e, u32 n)            /* кадр Ethernet -> кадр 802.11 "из сети" */
{
    if (n < 14 || n > 1514 || (e[12] << 8 | e[13]) < 0x600) return;
    if (!link) {                                    /* событие "вошли" ещё в пути, а рукопожатие уже началось — придержать */
        if (joining == 1 && e[12] == 0x88 && e[13] == 0x8E && n <= sizeof(early)) { memcpy(early, e, n); early_n = n; }
        return;
    }
    u8 *f = q_put(n + 18, -50);
    if (!f) return;
    n_rx++;
    memset(f, 0, 24); f[0] = 0x08; f[1] = 0x02; memcpy(f + 4, e, 6); memcpy(f + 10, ap, 6); memcpy(f + 16, e + 6, 6);
    f[24] = f[25] = 0xAA; f[26] = 3; f[27] = f[28] = f[29] = 0; memcpy(f + 30, e + 12, n - 12);
}
/* вошли: ответ роутера кладём в очередь сразу — следом, в ту же миллисекунду, может прийти начало рукопожатия */
static void entered(void) { static const u8 ok[6] = { 0x11, 0, 0, 0, 1, 0xC0 }; if (joining != 1) return; joining = 2; link = 1; mgmt(0x10, ok, 6); if (early_n) frame_in(early, early_n); early_n = 0; }
static void ev_do(u32 type, u32 st, u32 fl, const u8 *d, u32 dl)
{
    n_ev++;
    switch (type) {
    case BWFM_E_ESCAN_RESULT:
        if (st != BWFM_E_STATUS_PARTIAL) { scanning = 0; break; }
        if (dl < 12) break;
        for (u32 at = 12; at + sizeof(struct bwfm_bss_info) <= dl; ) {
            u32 l = get32(d + at + 4);
            if (l < sizeof(struct bwfm_bss_info) || l > dl - at) break;
            one_bss(d + at, l); at += l;
        }
        break;
    case BWFM_E_SET_SSID:                           /* чем кончился вход в сеть */
        if (st == BWFM_E_STATUS_SUCCESS) entered(); else if (joining) { joining = -1; link = 0; }
        break;
    case BWFM_E_AUTH: case BWFM_E_ASSOC:
        if (joining == 1 && st != BWFM_E_STATUS_SUCCESS) ath_dbg(DRVN ": the router refused (event %d, status %d)", type, st);
        break;
    case BWFM_E_DEAUTH: case BWFM_E_DEAUTH_IND: case BWFM_E_DISASSOC: case BWFM_E_DISASSOC_IND: link_down(); break;
    case BWFM_E_LINK: if (!(fl & 1)) { if (joining == 1) joining = -1; link_down(); }
#ifdef FM_WL
        else entered();
#endif
        break;
    }
}

/* ---------- команды ---------- */
static int c_int(int c, u32 v) { return dcmd(c, &v, 4, 0); }
static u8 vb[1518]; static int hush;
static int var_set(const char *name, const void *d, int n)
{
    int l = strlen(name) + 1;
    if (l + n > (int)sizeof(vb)) return 0;
    memcpy(vb, name, l); memcpy(vb + l, d, n);
    int ok = dcmd(BWFM_C_SET_VAR, vb, l + n, 0);
    if (!ok && !hush) ath_dbg(DRVN ": %s: refused (%d)", name, cmd_err);
    return ok;
}
static int v_int(const char *name, u32 v) { return var_set(name, &v, 4); }
static int var_get(const char *name, void *d, int n)
{
    int l = strlen(name) + 1, t = l + n;
    memset(vb, 0, t); memcpy(vb, name, l);
    if (!dcmd(BWFM_C_GET_VAR, vb, t, 1)) return 0;
    memcpy(d, vb, n);
    return 1;
}
static int scan_ver;
static int setup(void)
{
    u32 v = 0; u8 ev[(BWFM_E_LAST + 7) / 8];
    if (!dcmd(BWFM_C_GET_VERSION, &v, 4, 1)) { ath_dbg(DRVN ": the firmware does not answer"); return 0; }
    io_ver = v;
    if (!var_get("cur_etheraddr", R->mac, 6)) return 0;
    v = 0; scan_ver = var_get("scan_ver", &v, 4) ? v : 0;
    char fv[64]; memset(fv, 0, sizeof(fv));
    if (var_get("ver", fv, 60)) { for (int i = 0; fv[i]; i++) if (fv[i] == '\n') fv[i] = 0; ath_dbg(DRVN ": %s", fv); }
    v_int("mpc", 1);
    static const u8 pref[8] = { BWFM_JOIN_PREF_RSSI_DELTA, 2, BWFM_JOIN_PREF_RSSI_BOOST, BWFM_JOIN_PREF_BAND_5G, BWFM_JOIN_PREF_RSSI, 2, 0, 0 };
    var_set("join_pref", pref, 8);
    static const u8 want[] = { BWFM_E_SET_SSID, BWFM_E_IF, BWFM_E_LINK, BWFM_E_AUTH, BWFM_E_ASSOC, BWFM_E_DEAUTH, BWFM_E_DEAUTH_IND, BWFM_E_DISASSOC, BWFM_E_DISASSOC_IND, BWFM_E_ESCAN_RESULT };
    memset(ev, 0, sizeof(ev));
    for (unsigned i = 0; i < sizeof(want); i++) ev[want[i] / 8] |= 1 << want[i] % 8;
#ifdef FM_WL
    hush = 1; var_set("event_msgs", ev, sizeof(ev)); hush = 0;       /* он и так сообщает обо всём */
#else
    if (!var_set("event_msgs", ev, sizeof(ev))) return 0;
#endif
    c_int(BWFM_C_SET_SCAN_CHANNEL_TIME, 40); c_int(BWFM_C_SET_SCAN_UNASSOC_TIME, 40); c_int(BWFM_C_SET_SCAN_PASSIVE_TIME, 120);
    c_int(BWFM_C_SET_PM, BWFM_PM_CAM);
    if (!c_int(BWFM_C_UP, 0)) return 0;
    c_int(BWFM_C_SET_INFRA, 1); c_int(BWFM_C_SET_AP, 0);
    hush = 1; v_int("arp_ol", 0); v_int("arpoe", 0); v_int("ndoe", 0); v_int("toe", 0); hush = 0;     /* есть не во всякой прошивке */
    v_int("sup_wpa", 0);                            /* рукопожатие WPA2 — наше (wpa.c) */
    return 1;
}

/* ---------- поиск, вход, выход ---------- */
static void scan_start(void)
{
    int ok;
    if (scanning || (chan_now != 1 && chan_now)) return;      /* один поиск сразу по всем каналам, на первом */
#ifdef FM_WL
    scanning = 1; ok = scan_go();
#else
    if (scan_ver) {
        struct bwfm_escan_params_v2 q;
        memset(&q, 0, sizeof(q));
        q.version = 2; q.action = WL_ESCAN_ACTION_START; q.sync_id = 0x1234;
        q.scan_params.version = 2; q.scan_params.length = sizeof(q.scan_params); memset(q.scan_params.bssid, 0xFF, 6); q.scan_params.bss_type = DOT11_BSSTYPE_ANY;
        q.scan_params.nprobes = q.scan_params.active_time = q.scan_params.passive_time = q.scan_params.home_time = ~0u;
        scanning = 1; ok = var_set("escan", &q, sizeof(q));
    } else {
        struct bwfm_escan_params_v0 q;
        memset(&q, 0, sizeof(q));
        q.version = BWFM_ESCAN_REQ_VERSION; q.action = WL_ESCAN_ACTION_START; q.sync_id = 0x1234;
        memset(q.scan_params.bssid, 0xFF, 6); q.scan_params.bss_type = DOT11_BSSTYPE_ANY; q.scan_params.scan_type = BWFM_SCANTYPE_ACTIVE;
        q.scan_params.nprobes = q.scan_params.active_time = q.scan_params.passive_time = q.scan_params.home_time = ~0u;
        scanning = 1; ok = var_set("escan", &q, sizeof(q));
    }
#endif
    if (!ok) scanning = 0;
}
static void channel(int ch)                         /* wlan.c обходит каналы сам; чип — все сразу. На последнем подождём его */
{
    chan_now = ch;
    if (ch != 13) return;
    for (int i = 0; i < 700 && scanning && !dead; i++) { poll(); MS(10); }
}
static void leave_net(void) { u32 v[3] = { 3, 0, 0 }; memcpy(v + 1, ap, 6); if (link) { link = 0; dcmd(BWFM_C_DISASSOC, v, 12, 0); } net_closed(); }
static int join(const u8 *ssid, int sl, const u8 *rsn)
{
    struct bwfm_ext_join_params p;
    leave_net();
#ifdef FM_WL
    hush = 1; v_int("wsec_restrict", 1); if (rsn) var_set("wpaie", rsn, rsn[1] + 2); hush = 0;
    if (rsn) {
#else
    if (rsn) { var_set("wpaie", rsn, rsn[1] + 2);
#endif
         v_int("wpa_auth", BWFM_WPA_AUTH_WPA2_PSK); v_int("wsec", BWFM_WSEC_AES); }
    else { v_int("wpa_auth", BWFM_WPA_AUTH_DISABLED); v_int("wsec", BWFM_WSEC_NONE); }
    v_int("auth", BWFM_AUTH_OPEN); v_int("mfp", BWFM_MFP_NONE);
    memset(&p, 0, sizeof(p));
    p.ssid.len = sl; memcpy(p.ssid.ssid, ssid, sl); memcpy(p.assoc.bssid, ap, 6);
    p.scan.scan_type = 0xFF; p.scan.nprobes = p.scan.active_time = p.scan.passive_time = p.scan.home_time = ~0u;
    early_n = 0;
    joining = 1;
#ifndef FM_WL
    if (!var_set("join", &p, sizeof(p)))
#endif
    {
        struct bwfm_join_params j;
        memset(&j, 0, sizeof(j)); j.ssid = p.ssid; memcpy(j.assoc.bssid, ap, 6);
        joining = 1;
        if (!dcmd(BWFM_C_SET_SSID, &j, sizeof(j), 0)) joining = -1;
    }
    for (int i = 0; i < 500 && joining == 1 && !dead; i++) { poll(); if (joining == 1) MS(10); }
    int ok = joining == 2;
    if (joining == 1) ath_dbg(DRVN ": no answer from the router");
    if (!ok) link = 0;
    joining = 0;
#ifdef FM_WL
    if (ok) joined();
#endif
    return ok;
}

/* ---------- радио для wlan.c ---------- */
static int send_eth(const u8 *f, int n)             /* 802.11 "в сеть" (открытый) -> Ethernet */
{
    int hl = f[0] & 0x80 ? 26 : 24, dl = n - hl - 6;
    if (!link || dl < 2 || dl > 1502 || f[1] & 0x40) return 0;
    if (!eth_out(f + 16, f + hl + 6, dl)) return 0;
    n_tx++;
    return n;
}
static int tx(const u8 *f, int n)
{
    if (dead || n < 24) return 0;
    if ((f[0] >> 2 & 3) == 2) return send_eth(f, n);
    switch (f[0]) {
    case 0x40: scan_start(); return n;
    case 0xB0: { static const u8 ok[6] = { 0, 0, 2, 0, 0, 0 }; if (link) leave_net(); memcpy(ap, f + 4, 6); mgmt(0xB0, ok, 6); return n; }     /* знакомиться будет сам чип */
    case 0x00: {
        const u8 *ss = 0, *rsn = 0;
        for (int i = 28; i + 2 <= n && i + 2 + f[i + 1] <= n; i += 2 + f[i + 1]) { if (f[i] == 0) ss = f + i; if (f[i] == 48) rsn = f + i; }
        if (!ss || ss[1] > 32) return 0;
        if (link) return n;
        static const u8 no[6] = { 0x11, 0, 1, 0, 1, 0xC0 };
        if (!join(ss + 2, ss[1], rsn)) mgmt(0x10, no, 6);
        return n; }
    case 0xC0: case 0xA0: leave_net(); return n;
    }
    return 0;
}
static int rx(u8 *f, int max, int *rssi)
{
    if (q_r == q_w) poll();
    if (q_r == q_w) return 0;
    int k = q_r % Q_N, n = ql[k] < max ? ql[k] : max;
    memcpy(f, qm + k * Q_SZ, n); *rssi = qr[k]; q_r++;
    return n;
}
static void one_key(const u8 *k, int id, const u8 *ea)
{
    struct bwfm_wsec_key q;
    memset(&q, 0, sizeof(q));
    q.index = id; q.len = 16; memcpy(q.data, k, 16); q.algo = BWFM_CRYPTO_ALGO_AES_CCM;
    if (ea) memcpy(q.ea, ea, 6);
#ifdef FM_WL
    if (!dcmd(45, &q, sizeof(q), 0)) ath_dbg("wl: the key was refused (%d)", cmd_err);
#else
    else q.flags = BWFM_WSEC_PRIMARY_KEY;
    var_set("wsec_key", &q, sizeof(q));
#endif
}
static int key(const u8 *tk, const u8 *gtk, int id)
{
    tx_wait();                                      /* последнее сообщение рукопожатия уходит ещё открытым */
    if (tk) one_key(tk, 0, ap);
    if (gtk) one_key(gtk, id, 0);
    return !dead;
}

