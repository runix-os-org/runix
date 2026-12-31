/* ============================================================
   wlan.c — Wi-Fi по-настоящему (с 3.3): кадры 802.11.

   Wi-Fi-карта ("радио") умеет только одно: отправить кадр в
   эфир и поймать кадр из эфира. Всё остальное — здесь, и это
   одинаково для любой карты:
     поиск сетей      шлём "кто здесь?" (probe), роутеры отвечают
                      своим именем (SSID), каналом и защитой;
     подключение      "знакомство" (auth) и "вступление" (assoc);
     пароль           4 сообщения WPA2 (wpa.c) — ключи сеанса;
     данные           кадр Ethernet <-> кадр 802.11: другие адреса
                      (их три: роутер, мы, получатель) + 8 байт LLC,
                      и всё шифруется AES-CCMP.
   Как только подключились, сетевой стек (net.c) шлёт свои кадры
   Ethernet через нас, а не через провод — и получает адрес по DHCP.

   Пока настоящих драйверов нет, есть "виртуальное радио" (wifi sim):
   внутри Runix живёт маленький роутер RunixSim с паролем, он
   по-честному проводит рукопожатие и шифрует, а пакеты выпускает
   в интернет через проводную карту. Так проверяется всё, кроме
   самой карты. Драйвер карты потом даёт свои tx/rx — и всё.
   ============================================================ */
#include "runix.h"

/* ---------- радио: то, что даёт драйвер карты ---------- */
static struct wradio *radio;

/* ---------- найденные сети ---------- */
#define WL_MAX 24
struct wbss { u8 bssid[6]; char ssid[33]; int ch, rssi, secure, wpa2; u8 tkip, sae; };
static struct wbss bss[WL_MAX];
static int nbss;

/* ---------- наше подключение ---------- */
static struct wpa_sta sta;
static struct wbss cur;
static int state;                       /* 0 нет, 1 знакомство, 2 вступление, 3 рукопожатие, 4 подключено */
static int open_net;                    /* сеть без пароля */
static u64 tx_pn;
static u16 seq;
static const char *why;                 /* почему не вышло */
static int scan_ch;                     /* какой канал слушаем (если маяк его не назвал) */
static int quiet;                       /* 1 — из окна или в фоне: ничего не печатать */
static volatile int busy;               /* радио занято: поиск или подключение */
#define say(...) do { if (!quiet) kprintf(__VA_ARGS__); } while (0)

/* Запомненная сеть: /etc/wifi.net (программам /etc закрыт). Пароля там нет —
   только ключ этой сети (PMK), посчитанный из пароля и имени: к другому он не подойдёт */
#define NET_FILE "/etc/wifi.net"
static struct { char magic[4]; char ssid[33]; u8 open, r[2]; u8 pmk[32]; } known;
static int known_ok(void)
{
    if (!memcmp(known.magic, "RWF1", 4)) return 1;
    return fs_read_file(NET_FILE, &known, sizeof(known)) == (int)sizeof(known) && !memcmp(known.magic, "RWF1", 4);
}
static void known_save(const char *ssid, int open, const u8 *pmk)
{
    memset(&known, 0, sizeof(known));
    memcpy(known.magic, "RWF1", 4); memcpy(known.ssid, ssid, strlen(ssid));
    known.open = open;
    if (!open) memcpy(known.pmk, pmk, 32);
    if (radio->channel) fs_write_file(NET_FILE, &known, sizeof(known));    /* виртуальную сеть (wifi sim) — только до выключения */
}
static void known_forget(void) { memset(&known, 0, sizeof(known)); fs_remove(NET_FILE); }
static char link_title[64];

static const u8 bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static const u8 rates[] = { 1, 8, 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24 };
static u8 txb[1600], rxb[1600];

/* заголовок 802.11: тип/подтип, флаги, адреса */
static int hdr(u8 *f, u8 fc0, u8 fc1, const u8 *a1, const u8 *a2, const u8 *a3)
{
    f[0] = fc0; f[1] = fc1; f[2] = f[3] = 0;
    memcpy(f + 4, a1, 6); memcpy(f + 10, a2, 6); memcpy(f + 16, a3, 6);
    f[22] = seq << 4; f[23] = seq >> 4; seq++;
    return 24;
}
static int ie(u8 *p, int id, const void *d, int n) { p[0] = id; p[1] = n; memcpy(p + 2, d, n); return n + 2; }

/* ---------- приём: разбор маяков и ответов ---------- */
static void note_bss(const u8 *f, int n, int rssi)
{
    if (n < 36) return;
    struct wbss b;
    memset(&b, 0, sizeof(b));
    memcpy(b.bssid, f + 16, 6);
    b.rssi = rssi;
    b.secure = (f[34] & 0x10) != 0;                 /* бит "Privacy" */
    for (int i = 36; i + 2 <= n; ) {
        int id = f[i], l = f[i + 1];
        if (i + 2 + l > n) break;
        if (id == 0 && l <= 32) { memcpy(b.ssid, f + i + 2, l); b.ssid[l] = 0; }
        if (id == 3 && l >= 1) b.ch = f[i + 2];
        if (id == 48) {                             /* RSN: чем шифруют и как проверяют пароль */
            b.wpa2 = 1;
            const u8 *d = f + i + 2;
            if (l >= 6 && d[5] == 2) b.tkip = 1;    /* общий ключ — старый TKIP */
            int ak = l >= 8 ? 8 + 4 * (d[6] | d[7] << 8) : 99;
            if (ak + 2 <= l) { int psk = 0; for (int k = 0; k < (d[ak] | d[ak + 1] << 8) && ak + 6 + 4 * k <= l; k++) if (d[ak + 5 + 4 * k] == 2) psk = 1; b.sae = !psk; }
        }
        i += 2 + l;
    }
    if (!b.ssid[0]) return;                         /* скрытая сеть */
    if (!b.ch) b.ch = scan_ch;
    for (int i = 0; i < nbss; i++)
        if (!memcmp(bss[i].bssid, b.bssid, 6)) { if (rssi > bss[i].rssi) bss[i].rssi = rssi; return; }
    if (nbss < WL_MAX) { bss[nbss++] = b; return; }
    int w = 0;                                      /* мест нет — вместо самой слабой */
    for (int i = 1; i < nbss; i++) if (bss[i].rssi < bss[w].rssi) w = i;
    if (rssi > bss[w].rssi) bss[w] = b;
}

/* кадр данных 802.11 (уже расшифрованный) -> кадр Ethernet на том же месте.
   Возвращает начало кадра Ethernet (внутри f), длину — в *el (0 — не наш формат) */
static u8 *to_eth(u8 *f, int hl, int n, int *el)
{
    u8 *d = f + hl, da[6], sa[6];
    int dl = n - hl;
    *el = 0;
    if (dl < 8 || d[0] != 0xAA || d[1] != 0xAA || d[2] != 3) return f;
    memcpy(da, f + 4, 6);                           /* кому: A1 */
    memcpy(sa, f + 16, 6);                          /* от кого: A3 (из сети за роутером) */
    u8 *e = d + 6 - 12;                             /* тип остаётся на месте, адреса — перед ним */
    memcpy(e, da, 6); memcpy(e + 6, sa, 6);
    *el = 12 + dl - 6;
    return e;
}

static void send_eapol(const u8 *e, int n, int encrypt);
static u32 d_one, d_all, d_bad, d_nokey, d_out, d_again;   /* (4.5) для wifi debug: расшифровано нам / всем, не вышло, нет общего ключа, отправлено, повторы рукопожатия */
/* Принять один кадр из эфира. Если это данные для нас — *eth указывает на кадр Ethernet (внутри f), длина */
static u8 card_tk[16], card_gtk[16];                       /* какие ключи уже у карты */
static int handle(u8 *f, int n, int rssi, u8 **eth)
{
    if (n < 24) return 0;
    int type = f[0] >> 2 & 3, sub = f[0] >> 4;
    if (type == 0) {                                /* управление */
        if (sub == 8 || sub == 5) note_bss(f, n, rssi);                      /* маяк, ответ на поиск */
        if (memcmp(f + 4, radio->mac, 6) || memcmp(f + 16, cur.bssid, 6)) return 0;
        if (sub == 11 && state == 1 && n >= 30 && f[28] == 0 && f[29] == 0) state = 2;            /* знакомство: ок */
        else if (sub == 11 && state == 1) why = "the router refused (authentication)";
        if (sub == 1 && state == 2 && n >= 30) {                                                 /* вступление */
            if (f[26] | f[27]) { why = "the router refused to let us in"; return 0; }
            state = open_net ? 4 : 3;
        }
        if ((sub == 12 || sub == 10) && state) { state = 0; why = "the router disconnected us"; }  /* deauth/disassoc */
        return 0;
    }
    if (type != 2 || !(f[1] & 2)) return 0;         /* только данные "из сети" */
    if (memcmp(f + 10, cur.bssid, 6)) return 0;
    int group = f[4] & 1;
    if (!group && memcmp(f + 4, radio->mac, 6)) return 0;
    if (f[0] & 0x40) return 0;                      /* пустой кадр (без данных) */
    int hl = (f[0] & 0x80) ? 26 : 24;               /* QoS — ещё 2 байта */
    int enc = f[1] & 0x40;
    if (f[1] & 0x40) {                              /* зашифровано */
        if (state < 3) return 0;
        const u8 *key = group ? sta.gtk : sta.ptk + 32;
        if (group && !sta.have_gtk) { d_nokey++; return 0; }
        int dl = ccmp_decrypt(key, f, n, hl, 0);
        if (dl < 0) { d_bad++; return 0; }
        if (group) d_all++; else d_one++;
        memmove(f + hl, f + hl + 8, dl);            /* убрать CCMP-заголовок */
        n = hl + dl;
    } else if (state == 4 && !open_net && !radio->key) {   /* key: расшифровала сама карта */
        /* в защищённой сети открытым может прийти только рукопожатие */
        if (n < hl + 8 || f[hl + 6] != 0x88 || f[hl + 7] != 0x8E) return 0;
    }
    int el;
    u8 *e = to_eth(f, hl, n, &el);
    *eth = e;
    if (el >= 14 && e[12] == 0x88 && e[13] == 0x8E) {         /* EAPOL: рукопожатие */
        static u8 rep[256];
        sta.rsn = radio->rsn;
        int rl = wpa_eapol_rx(&sta, e + 14, el - 14, rep);
        /* (4.5) роутер не услышал наше последнее сообщение и повторил своё открыто — значит, ключей у него ещё нет:
           отвечать тоже открыто, иначе он не поймёт */
        if (state == 4 && !enc) d_again++;
        if (rl) send_eapol(rep, rl, enc != 0);
        if (radio->key && sta.state == 2) {                       /* (4.7) шифрует карта: отдать ей ключи. Те же самые второй раз не ставим — иначе начнётся старый счётчик */
            int nt = state == 3 || memcmp(card_tk, sta.ptk + 32, 16), ng = sta.have_gtk && (state == 3 || memcmp(card_gtk, sta.gtk, 16));
            if (nt || ng) radio->key(nt ? sta.ptk + 32 : 0, ng ? sta.gtk : 0, sta.gtk_id);
            memcpy(card_tk, sta.ptk + 32, 16); memcpy(card_gtk, sta.gtk, 16);
        }
        if (sta.state == 2 && state == 3) { state = 4; tx_pn = 1; }
        if (sta.error) why = sta.error;
        return 0;
    }
    return el;
}

/* ---------- передача ---------- */
static int send_data(const u8 *dst, u16 type, const u8 *pl, int n, int encrypt)
{
    if (n > 1500) return 0;
    u8 h[24];
    hdr(h, 0x08, 0x01, cur.bssid, radio->mac, dst);         /* данные, "в сеть" */
    u8 *plain = txb + 32;                                   /* открытый текст — сразу на своём месте */
    static const u8 llc[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };
    memmove(plain + 8, pl, n);
    memcpy(plain, llc, 6); plain[6] = type >> 8; plain[7] = type;
    if (encrypt && !radio->key) return radio->tx(txb, ccmp_encrypt(sta.ptk + 32, tx_pn++, h, 24, plain, n + 8, 0, txb));
    memcpy(txb, h, 24); memmove(txb + 24, plain, n + 8);
    return radio->tx(txb, 24 + n + 8);
}
static void send_eapol(const u8 *e, int n, int encrypt) { send_data(cur.bssid, 0x888E, e, n, encrypt); }   /* как пришло, так и отвечаем */

/* для net.c: отправить кадр Ethernet (dst 6, src 6, тип 2, данные) */
static int eth_send(const void *fr, int len)
{
    const u8 *e = fr;
    if (state != 4 || len < 14) return 0;
    d_out++;
    return send_data(e, e[12] << 8 | e[13], e + 14, len - 14, !open_net);
}
/* для net.c: принять кадр Ethernet */
static int eth_recv(void *out, int max)
{
    u8 *eth;
    for (int k = 0; k < 8; k++) {
        int rssi, n = radio->rx(rxb, sizeof(rxb), &rssi);
        if (n <= 0) return 0;
        int el = handle(rxb, n, rssi, &eth);
        if (el > 0 && el <= max) { memcpy(out, eth, el); return el; }
    }
    return 0;
}

/* слушать эфир ms миллисекунд (или пока cond не станет истиной) */
static void listen(int ms, int want_state)
{
    u8 *eth;
    u32 end = timer_ticks() + ms * TIMER_HZ / 1000 + 1;
    while ((int)(end - timer_ticks()) > 0) {
        int rssi, n = radio->rx(rxb, sizeof(rxb), &rssi);
        if (n > 0) handle(rxb, n, rssi, &eth);
        else halt();
        if (want_state && (state >= want_state || why)) return;
    }
}

static void scan(void)
{
    nbss = 0;
    u8 *p = txb;
    for (int ch = 1; ch <= 13; ch++) {
        scan_ch = ch;
        if (radio->channel) radio->channel(ch);
        int n = hdr(p, 0x40, 0, bcast, radio->mac, bcast);         /* "кто здесь?" */
        n += ie(p + n, 0, "", 0);
        n += ie(p + n, 1, rates + 2, 8);
        radio->tx(p, n);
        listen(radio->channel ? 120 : 30, 0);
        if (!radio->channel) break;                                 /* виртуальное радио слышит все каналы сразу */
    }
    for (int i = 0; i < nbss; i++)                                  /* сильные сверху */
        for (int j = i + 1; j < nbss; j++)
            if (bss[j].rssi > bss[i].rssi) { struct wbss t = bss[i]; bss[i] = bss[j]; bss[j] = t; }
    if (state == 4 && radio->channel) radio->channel(cur.ch);       /* были подключены — вернуться на свой канал */
}

/* Слышит ли карта хоть что-нибудь: [0] кадров, [1] битых, [2] помех, [3] отправлено */
/* ---------- (4.5) модуль /sys/ath9.bin: Atheros 802.11n (ath9k) ----------
   Ищем: на диске; на флешке Runix (пустое место между разделами) — без интернета; в интернете (кабель). */
static int (*a9_api)(int, int, char *);
static int use9;                                    /* 1 — в компьютере карта для ath9k */
extern int httpd_many;                              /* httpd.c: там сейчас буферы веб-сервера (4.7) */
/* (4.7) файл прошивки или модуля: from 0 — /sys, 1 — флешка Runix, 2 — место на диске (install.c), 3 — сервер (подпись, SHA-256). Сколько байт, 0 — нет */
int wfw_read(const char *name, u8 *t, u32 max, int from)
{
    static u8 m[4096];
    char path[32];
    int n = 0;
    ksprintf(path, "/sys/%s", name);
    if (!from) { n = fs_read_file(path, t, max); return n >= 12 && !memcmp(t, "RXZ1", 4) ? n : 0; }
    if (from == 3) {
        u8 *d;
        klog("wifi: downloading the firmware ...");
        n = update_get(name, &d);
        if (n < 12 || n > (int)max) return 0;
        memcpy(t, d, n);
    } else {
        int hd = from == 2;
        if (hd ? ramdisk_active() || !fs_on_hard_disk() : !usb_disk_present()) return 0;
        if (!(hd ? ata_read(0, m) : usb_disk_read(0, 1, m)) || m[510] != 0x55 || m[511] != 0xAA) return 0;
        u32 at[4]; int na = 0;
        for (int i = 0; i < 4; i++) {
            const u8 *p = m + 446 + i * 16; u32 st, sz;
            memcpy(&st, p + 8, 4); memcpy(&sz, p + 12, 4);
            if (p[4] == 0xEF) at[na++] = hd ? st - WFW_SECT : st + sz;       /* диск: перед разделом EFI, флешка: после */
            else if (hd && p[4] == 0x7F) at[na++] = st + sz + MODS_SECT;     /* рядом с другой системой */
        }
        for (int a = 0; a < na && !n; a++) {
            int ok = 1;
            for (int i = 0; hd && ok && i < 8; i++) ok = ata_read(at[a] + i, m + i * 512);
            if (!hd) ok = usb_disk_read(at[a], 8, m);
            if (!ok || memcmp(m, "RUNIX-FW", 8)) continue;
            for (int i = 0; i < WFW_MAX && !n; i++) {
                struct wfw_ent e; memcpy(&e, m + 32 + i * sizeof(e), sizeof(e));
                if (strncmp(e.name, name, sizeof(e.name)) || e.len < 12 || e.len + 4095 > max || (e.build && e.build != (u32)BUILD_ID)) continue;
                u32 sum = 0;
                for (u32 q = 0; ok && q < e.len; q += hd ? 512 : 4096) ok = hd ? ata_read(at[a] + e.at + q / 512, t + q) : usb_disk_read(at[a] + e.at + q / 512, 8, t + q);
                for (u32 q = 0; ok && q < e.len; q++) sum = sum * 31 + t[q];
                if (ok && sum == e.sum) n = e.len; else klog("wifi: the firmware file is damaged");
                break;
            }
        }
    }
    if (n && from != 2 && fs_on_hard_disk() && !ramdisk_active()) fs_write_file(path, t, n);
    return n;
}
static int wfw_get(const char *name, u8 *t, u32 max) { int n = 0; for (int f = 0; f < 4 && !n; f++) n = wfw_read(name, t, max, f); return n; }
void *mod_load(const char *name, u32 at, u32 max, int n, const u8 *t)      /* распаковать модуль, проверить сборку: вход в него или 0 */
{
    u8 *base = (u8 *)(unsigned long)at;
    if (n < 12 || memcmp(t, "RXZ1", 4)) return 0;
    u32 raw = t[4] | t[5] << 8 | t[6] << 16 | (u32)t[7] << 24;
    const struct ext_header *h = (const struct ext_header *)base;
    if (raw > max || rx_unpack(t, n, base, max) != (int)raw) { klog("wifi: the driver file is broken"); return 0; }
    if (h->magic != ATH9_MAGIC || h->build_id != BUILD_ID) { klog("wifi: the driver file is from another build"); return 0; }
    if (h->bss_start < at || h->bss_end > at + max) { klog("wifi: the driver file is too big"); return 0; }
    memset((void *)h->bss_start, 0, h->bss_end - h->bss_start);
    paging_exec(at, at == ATH9_BASE ? 0x200000 : max);
    char s[60]; ksprintf(s, "driver %s loaded", name); klog(s);
    return (void *)h->api;
}
static int mod_start(const char *name, u32 at, u32 max, int n, const u8 *t)
{
    void *api = mod_load(name, at, max, n, t);
    if (!api) return 0;
    *(u32 *)ATH9_BASE = ATH9_MAGIC;                 /* память от 160 МБ занята драйвером (смотрит httpd) */
    a9_api = (int (*)(int, int, char *))api;
    return 1;
}
static int ath9_load(void)
{
    static u32 tried;
    u8 *t = (u8 *)(ATH9_BASE + 0x300000), *d;
    if (a9_api) return 1;
    if (tried && timer_ticks() - tried < 1000) return 0;
    tried = timer_ticks() + 1;
    if (1024 + BOOT_MEM_KB < 320 * 1024 || httpd_many) { klog("wifi: needs 320 MB of memory (and: httpd stop)"); return 0; }
    if (use9 >= 4) {                                /* (4.7) Realtek 802.11ac, Wi-Fi 6 Realtek, Intel и MediaTek: свой модуль */
        const char *f9[2];
        if (use9 > 4 && !wifi_mb()) { klog("wifi: this card needs 512 MB of memory"); return 0; }
        if (!wifi_files(f9)) return 0;
        for (int f = 0; f < 4 && !a9_api; f++) mod_start(f9[0], use9 == 4 ? ATH9_BASE : RTW89_BASE, use9 == 4 ? RTW88_MAX : use9 >= 8 ? IWX_MAX : RTW89_MAX, wfw_read(f9[0], t, 0x90000, f), t);
        return a9_api != 0;
    }
    int n = fs_read_file("/sys/ath9.bin", t, ATH9_MAX), from = 0;
    if (n < 12 || memcmp(t, "RXZ1", 4)) n = 0;
    for (; from < 3; from++) {
        if (from == 1) {                            /* флешка */
            n = 0;
            if (!usb_disk_present() || !usb_disk_read(ATH9_USB, 1, t) || memcmp(t, "RATH9BIN", 8)) continue;
            int len = *(u32 *)(t + 8);
            if (*(u32 *)(t + 12) != (u32)BUILD_ID) { klog("wifi: the flash drive has another build"); continue; }
            if (len < 12 || len > ATH9_MAX) continue;
            for (int s = 0; s < len; s += 4096) if (!usb_disk_read(ATH9_USB + 1 + s / 512, 8, t + s)) { len = 0; break; }
            n = len;
        } else if (from == 2) {
            klog("wifi: downloading ath9.bin ...");
            n = update_get("ath9.bin", &d);
            if (n < 12 || n > ATH9_MAX) { klog("wifi: no driver file: start from the Runix flash drive or plug in a cable once"); return 0; }
            memcpy(t, d, n);
        }
        if (!mod_start("ath9.bin", ATH9_BASE, ATH9_MAX, n, t)) continue;
        if (from && !fs_write_file("/sys/ath9.bin", t, n)) klog("wifi: no room on the disk for /sys/ath9.bin - it stays in memory");
        return 1;
    }
    return 0;
}
static int card_call(int op, int n, char *buf)      /* драйвер той карты, что стоит в компьютере */
{
    if (!use9) return ath_call(op, n, buf);
    if (op == 0) ath_call(9, 0, 0);                 /* кнопка Wi-Fi ноутбука (ACPI) — в ath.bin */
    if (!ath9_load()) return -1;
    if (op == 20 && use9 == 11) return a9_api(op, n, buf);     /* вопросы хозяину — не на общем большом стеке */
    if (op == 0 && use9 >= 3 && use9 != 11) {                     /* (4.7) Intel и Realtek: сначала прошивка */
        const char *f[2]; int k = wifi_files(f), big = use9 >= 8, len = k ? wfw_get(f[k - 1], (u8 *)(big ? IWX_PACK : WFW_BUF), big ? 0x200000 : 0x70000) : 0;
        if (!len) { klog("wifi: no firmware file: start from the Runix flash drive or plug in a cable once"); return -1; }
        a9_api(11, len, (char *)(big ? IWX_PACK : WFW_BUF));
    }
    return deep_call(a9_api, op, n, buf);
}
static int hears(u32 *o) { o[0] = o[1] = o[2] = o[3] = 0; return radio && radio->channel && card_call(8, 0, (char *)o) > 0; }
static void scan2(void)                                             /* поиск; карта молчит — включить радио заново и ещё раз */
{
    u32 a[4], b[4];
    int real = hears(a);
    scan();
    if (real && !nbss && hears(b) && b[0] == a[0] && b[1] == a[1] && b[2] == a[2] && card_call(7, 0, 0) > 0) scan();
}

static int bars(int rssi) { return rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1; }

static int connect(const char *ssid, const char *pass)
{
    why = 0;
    if (!nbss) scan2();
    int k = -1;
    for (int i = 0; i < nbss; i++) if (!strcmp(bss[i].ssid, ssid)) { k = i; break; }
    if (k < 0) { scan(); for (int i = 0; i < nbss; i++) if (!strcmp(bss[i].ssid, ssid)) { k = i; break; } }
    if (k < 0) { why = "no such network nearby"; return 0; }
    cur = bss[k];
    open_net = !cur.secure;
    int saved = known_ok() && !strcmp(known.ssid, cur.ssid) && known.open == open_net && (!pass || !pass[0]);
    if (cur.sae) { why = "this network is WPA3 only: turn on WPA2 in the router"; return 0; }
    if (cur.secure && !cur.wpa2) { why = "this network uses old WEP/WPA1 security (unsafe, not supported)"; return 0; }
    if (cur.secure && !saved && (!pass || strlen(pass) < 8)) { why = "the Wi-Fi password is 8 characters or longer"; return 0; }
    if (radio->channel) radio->channel(cur.ch);
    net_use_link(0, 0, 0, 0);
    if (!open_net) {
        if (saved) {
            memset(&sta, 0, sizeof(sta));
            memcpy(sta.pmk, known.pmk, 32); memcpy(sta.aa, cur.bssid, 6); memcpy(sta.spa, radio->mac, 6);
        } else {
            say("Checking the password (a few seconds)...\n");
            wpa_start(&sta, pass, (const u8 *)cur.ssid, strlen(cur.ssid), cur.bssid, radio->mac);
        }
    }
    state = 1;
    u8 *p = txb;
    int n = hdr(p, 0xB0, 0, cur.bssid, radio->mac, cur.bssid);     /* знакомство: открытое, шаг 1 */
    p[n++] = 0; p[n++] = 0; p[n++] = 1; p[n++] = 0; p[n++] = 0; p[n++] = 0;
    for (int k2 = 0; k2 < 3 && state == 1 && !why; k2++) { radio->tx(p, n); listen(400, 2); }   /* не ответил — повторить */
    if (state < 2) { if (!why) why = "the router does not answer"; state = 0; return 0; }
    n = hdr(p, 0x00, 0, cur.bssid, radio->mac, cur.bssid);         /* вступление */
    p[n++] = cur.secure ? 0x11 : 0x01; p[n++] = 0; p[n++] = 10; p[n++] = 0;
    n += ie(p + n, 0, cur.ssid, strlen(cur.ssid));
    n += ie(p + n, 1, rates + 2, 8);
    if (!open_net) { memcpy(p + n, wpa_rsn_ie, sizeof(wpa_rsn_ie)); n += sizeof(wpa_rsn_ie); }
    for (int k2 = 0; k2 < 3 && state == 2 && !why; k2++) { radio->tx(p, n); listen(400, 3); }
    if (state < 3) { if (cur.tkip) why = "mixed WPA/WPA2 mode: choose WPA2 (AES) in the router"; if (!why) why = "the router does not let us in"; state = 0; return 0; }
    if (!open_net) {
        listen(4000, 4);
        if (state < 4) { if (!why) why = "wrong Wi-Fi password?"; state = 0; return 0; }
    }
    ksprintf(link_title, "Wi-Fi %s (%s)", cur.ssid, radio->name);
    net_use_link(link_title, radio->mac, eth_send, eth_recv);
    if (!saved) known_save(cur.ssid, open_net, sta.pmk);   /* (виртуальную сеть не запоминаем) */
    return 1;
}

/* ============================================================
   Виртуальное радио и роутер RunixSim (для проверки без карты)
   ============================================================ */
#define SIM_SSID "RunixSim"
#define SIM_PASS "runix-wifi"
static const u8 ap_mac[6] = { 0x02, 0x52, 0x55, 0x4E, 0x58, 0x01 };
static struct {
    u8 pmk[32], ptk[48], gtk[16], anonce[32], sta[6];
    int st;                                     /* 0 никого, 1 знакомы, 2 вступили, 3 ждём 4-е, 4 подключён */
    u64 pn, gpn, replay;
} ap;
/* Роутер не копит готовые кадры: в очереди только "что ответить",
   а сам кадр собирается в момент приёма (sim_rx) — так почти не нужно памяти */
enum { EV_PROBE0, EV_PROBE1, EV_PROBE2, EV_AUTH, EV_ASSOC, EV_M1, EV_M3 };
#define QN 8
static u8 evq[QN], ev_h, ev_t, probe_to[6];
static void ev_put(int e) { if ((ev_t + 1) % QN != ev_h) { evq[ev_t] = e; ev_t = (ev_t + 1) % QN; } }

static int ap_beacon(u8 *f, const u8 *to, int sub, const char *ssid, const u8 *bssid, int ch, int sec)
{
    int n = 0;
    f[n++] = sub << 4; f[n++] = 0; f[n++] = 0; f[n++] = 0;
    memcpy(f + n, to, 6); memcpy(f + n + 6, bssid, 6); memcpy(f + n + 12, bssid, 6); n += 18;
    f[n++] = 0; f[n++] = 0;
    memset(f + n, 0, 8); n += 8;                                    /* время */
    f[n++] = 100; f[n++] = 0;                                       /* раз в 100 мс */
    f[n++] = sec ? 0x11 : 0x01; f[n++] = 0;
    n += ie(f + n, 0, ssid, strlen(ssid));
    n += ie(f + n, 1, rates + 2, 8);
    u8 c = ch; n += ie(f + n, 3, &c, 1);
    if (sec) { memcpy(f + n, wpa_rsn_ie, sizeof(wpa_rsn_ie)); n += sizeof(wpa_rsn_ie); }
    return n;
}
static void ap_hdr(u8 *f, u8 fc0, u8 fc1, const u8 *a1, const u8 *a3)
{
    f[0] = fc0; f[1] = fc1; f[2] = f[3] = 0;
    memcpy(f + 4, a1, 6); memcpy(f + 10, ap_mac, 6); memcpy(f + 16, a3, 6);
    f[22] = f[23] = 0;
}
/* EAPOL-Key от роутера прямо в кадр f (открытый, до установки ключей). Длина кадра */
static int ap_key(u8 *f, u16 info, const u8 *kd, int kdl, int mic)
{
    static const u8 llc[8] = { 0xAA, 0xAA, 3, 0, 0, 0, 0x88, 0x8E };
    ap_hdr(f, 0x08, 0x02, ap.sta, ap_mac);
    memcpy(f + 24, llc, 8);
    u8 *e = f + 32;
    int fl = 99 + kdl;
    memset(e, 0, fl);
    e[0] = 2; e[1] = 3; e[2] = (fl - 4) >> 8; e[3] = fl - 4; e[4] = 2;
    e[5] = info >> 8; e[6] = info; e[8] = 16;
    ap.replay++;
    for (int i = 0; i < 8; i++) e[9 + i] = ap.replay >> (56 - 8 * i);
    memcpy(e + 17, ap.anonce, 32);
    e[97] = kdl >> 8; e[98] = kdl;
    if (kdl) memcpy(e + 99, kd, kdl);
    if (mic) { u8 h[20]; hmac_sha1(ap.ptk, 16, e, fl, h); memcpy(e + 81, h, 16); }
    return 32 + fl;
}
static int ap_mic_ok(u8 *e, int fl)                 /* e — наш буфер: MIC обнуляем и возвращаем */
{
    u8 h[20], m[16];
    if (fl < 99) return 0;
    memcpy(m, e + 81, 16); memset(e + 81, 0, 16);
    hmac_sha1(ap.ptk, 16, e, fl, h);
    memcpy(e + 81, m, 16);
    return !memcmp(h, m, 16);
}
static int sim_bad;
static void ap_got_eapol(u8 *e, int fl)
{
    if (fl < 99) return;
    u16 info = e[5] << 8 | e[6];
    if (ap.st == 2 && (info & (1 << 8)) && !(info & (1 << 9))) {          /* 2-е: проверить пароль */
        wpa_ptk(ap.pmk, ap_mac, ap.sta, ap.anonce, e + 17, ap.ptk);
        if (!ap_mic_ok(e, fl)) { ap.st = 0; return; }                       /* пароль не тот — молчим, как роутер */
        ap.st = 3;
        ev_put(EV_M3);
    } else if (ap.st == 3 && (info & (1 << 9))) {                             /* 4-е */
        if (sim_bad >= 100) { sim_bad -= 100; ev_put(EV_M3); return; }          /* 4-е потерялось: роутер повторяет 3-е */
        if (ap_mic_ok(e, fl)) { ap.st = 4; ap.pn = ap.gpn = 1; }
    }
}
static int sim_tx(const u8 *cf, int n)
{
    u8 *f = (u8 *)cf;                                                       /* это наш txb: можно менять на месте */
    if (n < 24) return 0;
    int type = f[0] >> 2 & 3, sub = f[0] >> 4;
    if (type == 0 && sub == 4) {                                            /* поиск: отвечают все "соседи" */
        memcpy(probe_to, f + 10, 6);
        ev_put(EV_PROBE0); ev_put(EV_PROBE1); ev_put(EV_PROBE2);
        return 1;
    }
    if (memcmp(f + 4, ap_mac, 6)) return 1;                                 /* не нашему роутеру */
    if (type == 0 && sub == 11) { memcpy(ap.sta, f + 10, 6); ap.st = 1; ev_put(EV_AUTH); return 1; }   /* знакомство */
    if (type == 0 && sub == 0 && ap.st >= 1) {                              /* вступление -> и сразу 1-е сообщение */
        ap.st = 2;
        random_bytes(ap.anonce, 32);
        ev_put(EV_ASSOC); ev_put(EV_M1);
        return 1;
    }
    if (type != 2 || !(f[1] & 1) || memcmp(f + 10, ap.sta, 6)) return 1;  /* данные от нашей станции */
    u8 da[6];
    memcpy(da, f + 16, 6);
    int dl;
    u8 *l;
    if (f[1] & 0x40) {
        if (ap.st != 4) return 1;
        dl = ccmp_decrypt(ap.ptk + 32, f, n, 24, 0);
        if (dl < 0) return 1;
        l = f + 32;
    } else { l = f + 24; dl = n - 24; }
    if (dl < 8 || l[0] != 0xAA) return 1;
    u16 et = l[6] << 8 | l[7];
    if (et == 0x888E) { ap_got_eapol(l + 8, dl - 8); return 1; }
    if (ap.st != 4 || !(f[1] & 0x40)) return 1;                             /* без ключа данные не пускаем */
    u8 *eth = l + 6 - 12;                                                   /* -> в провод: кадр Ethernet на месте */
    memcpy(eth, da, 6); memcpy(eth + 6, ap.sta, 6);
    net_raw_send(eth, 12 + dl - 6);
    return 1;
}
static int sim_bad;                                 /* (4.5) wifi sim bad: сколько ещё потерять — как настоящий роутер вдали */
static int sim_rx(u8 *f, int max, int *rssi)
{
    static const u8 nb1[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 }, nb2[6] = { 0x02, 0x66, 0x77, 0x88, 0x99, 0xAA };
    *rssi = -42;
    if (ev_h != ev_t) {
        int e = evq[ev_h], n = 0;
        ev_h = (ev_h + 1) % QN;
        switch (e) {
        case EV_PROBE0: return ap_beacon(f, probe_to, 5, SIM_SSID, ap_mac, 6, 1);
        case EV_PROBE1: *rssi = -71; return ap_beacon(f, probe_to, 5, "Neighbours_WiFi", nb1, 11, 1);
        case EV_PROBE2: *rssi = -80; return ap_beacon(f, probe_to, 5, "Cafe Guest", nb2, 1, 0);
        case EV_AUTH:
            ap_hdr(f, 0xB0, 0, ap.sta, ap_mac); n = 24;
            f[n++] = 0; f[n++] = 0; f[n++] = 2; f[n++] = 0; f[n++] = 0; f[n++] = 0;
            return n;
        case EV_ASSOC:
            ap_hdr(f, 0x10, 0, ap.sta, ap_mac); n = 24;
            f[n++] = 0x11; f[n++] = 0; f[n++] = 0; f[n++] = 0; f[n++] = 1; f[n++] = 0xC0;
            return n + ie(f + n, 1, rates + 2, 8);
        case EV_M1: return ap_key(f, 2 | 8 | 128, 0, 0, 0);
        case EV_M3: {
            u8 kd[48], w[56];
            static const u8 kde[8] = { 0xDD, 22, 0x00, 0x0F, 0xAC, 1, 1, 0 };
            memcpy(kd, wpa_rsn_ie, 22); memcpy(kd + 22, kde, 8); memcpy(kd + 30, ap.gtk, 16);
            kd[46] = 0xDD; kd[47] = 0;                                      /* добивка до кратного 8 */
            aes_wrap(ap.ptk + 16, kd, 48, w);
            return ap_key(f, 2 | 8 | 64 | 128 | 256 | 512 | 4096, w, 56, 1);
        }
        }
        return 0;
    }
    if (ap.st != 4 || max < 1600) return 0;
    /* из провода -> в эфир. Кадр Ethernet кладём так, чтобы его тип встал на место в зашифрованном кадре:
       заголовок 24 | CCMP 8 | LLC 6 + тип 2 + данные | MIC 8 */
    u8 *eth = f + 32 + 6 - 12;
    int n = net_raw_recv(eth, max - 26 - 16);
    if (n < 14 || (!(eth[0] & 1) && memcmp(eth, ap.sta, 6))) return 0;
    if (sim_bad && n > 300) { sim_bad--; return 0; }                /* ответ с адресом потерялся */
    u8 h[24], da[6], sa[6];
    memcpy(da, eth, 6); memcpy(sa, eth + 6, 6);
    ap_hdr(h, 0x08, 0x02, da, sa);
    static const u8 llc[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };
    memcpy(f + 32, llc, 6);
    int grp = da[0] & 1;
    return ccmp_encrypt(grp ? ap.gtk : ap.ptk + 32, grp ? ap.gpn++ : ap.pn++, h, 24, f + 32, n - 12 + 6, grp ? 1 : 0, f);
}
static struct wradio sim_radio = { "virtual radio", { 0 }, sim_tx, sim_rx, 0 };
static int sim_on(void)
{
    if (!net_raw_mac(sim_radio.mac)) return 0;          /* адрес — как у проводной карты: DHCP VirtualBox отвечает на него */
    memset(&ap, 0, sizeof(ap));
    wpa_pmk(SIM_PASS, (const u8 *)SIM_SSID, 8, ap.pmk);
    random_bytes(ap.gtk, 16);
    ev_h = ev_t = 0;
    radio = &sim_radio; state = 0;
    return 1;
}

/* ============================================================
   Команда wifi (часть в wifi.c — без аргументов, "глазами Mac")
   ============================================================ */
static void show_scan(void)
{
    kprintf("Wi-Fi networks (%s):\n", radio->name);
    for (int i = 0; i < nbss; i++) {
        kprintf("  [");
        for (int b = 1; b <= 4; b++) kprintf(b <= bars(bss[i].rssi) ? "|" : ".");
        kprintf("] %s  %s  ch %d, %d dBm\n", bss[i].secure ? (bss[i].wpa2 ? "WPA2" : "WEP ") : "open", bss[i].ssid, bss[i].ch, bss[i].rssi);
    }
    if (!nbss) kprintf("  nothing found\n");
}
/* ---------- Broadcom: какая карта и что про неё известно (список — ssb и bcma из Linux) ---------- */
static const struct { u16 dev; u8 kind; const char *chip; } bcms[] = {   /* 1 — открытый драйвер b43, 2 — brcmsmac, 3 — только закрытый */
    { 0x4301, 1, "BCM4301" }, { 0x4307, 1, "BCM4307" }, { 0x4306, 1, "BCM4306" }, { 0x4320, 1, "BCM4306" },
    { 0x4311, 1, "BCM4311" }, { 0x4312, 1, "BCM4311" }, { 0x4315, 1, "BCM4312" }, { 0x4318, 1, "BCM4318" }, { 0x4319, 1, "BCM4318" },
    { 0x4321, 1, "BCM4321" }, { 0x4328, 1, "BCM4321" }, { 0x4329, 1, "BCM4321" }, { 0x4322, 1, "BCM4322" }, { 0x432B, 1, "BCM4322" }, { 0x432C, 1, "BCM4322" },
    { 0xA8D8, 2, "BCM43224" }, { 0x4353, 2, "BCM43224" }, { 0x4357, 2, "BCM43225" }, { 0x4727, 2, "BCM4313" }, { 0x0576, 2, "BCM4313" },
    { 0x4331, 1, "BCM4331" }, { 0x4358, 1, "BCM43227" }, { 0x4359, 1, "BCM43228" }, { 0xA8DB, 1, "BCM43217" },
    { 0x43A9, 3, "BCM43217" }, { 0x43AA, 3, "BCM43131" }, { 0x43B2, 3, "BCM4352" }, { 0x43A1, 3, "BCM4360" }, { 0x43A2, 3, "BCM4360" },
    { 0x43A0, 3, "BCM4360" }, { 0x4360, 3, "BCM4360" }, { 0x43B1, 3, "BCM4352" }, { 0x4365, 3, "BCM43142" },
};
static char card_line[100];
static int card_kind;                               /* 0 нет карты, 1 Atheros с драйвером, 2 другая */
static void card_report(u16 v, u16 d, const char *maker)
{
    if (card_kind == 1) return;
    card_kind = ath5k_known(v, d) || ath9k_known(v, d) ? 1 : 2;
    use9 = ath9k_known(v, d);
    const char *chip = "";
    int kind = 0;
    if (v == 0x14E4) for (unsigned i = 0; i < sizeof(bcms) / sizeof(bcms[0]); i++) if (bcms[i].dev == d) { chip = bcms[i].chip; kind = bcms[i].kind; }
    ksprintf(card_line, "%s %s (%04x:%04x)%s", maker, chip, v, d, card_kind == 1 ? "" : kind == 3 ? (sizeof(long) == 4 ? " - needs the 64-bit Runix" : " - closed driver only") : " - no driver yet");
    if (!quiet) kprintf("  Wi-Fi card: %s\n", card_line);
}
static void find_cards(void) { card_kind = 0; card_line[0] = 0; wifi_find_cards(card_report); }

/* включить настоящую карту (драйвер — модуль /sys/ath.bin). 1 — радио есть */
static int radio_start(void)
{
    if (radio) return 1;
    if (machine_is_virtual()) return 0;
    struct wradio *r = 0;
    if (!card_line[0]) { int q = quiet; quiet = 1; find_cards(); quiet = q; }
    if (card_call(0, 0, (char *)&r) > 0 && r) radio = r;
    return radio != 0;
}
static void to_panel(void)                          /* значок Wi-Fi на панели */
{
    wifi_connected = state == 4;
    memset(&wifi_current, 0, sizeof(wifi_current));
    if (state == 4) { memcpy(wifi_current.ssid, cur.ssid, strlen(cur.ssid) < 31 ? strlen(cur.ssid) : 31); wifi_current.rssi = cur.rssi; wifi_current.channel = cur.ch; wifi_current.secure = cur.secure; }
    desk_redraw();
}
static void leave(void)
{
    if (state && radio) {
        u8 *p = txb;
        int n = hdr(p, 0xC0, 0, cur.bssid, radio->mac, cur.bssid);     /* "до свидания" */
        p[n++] = 3; p[n++] = 0;
        radio->tx(p, n);
    }
    state = 0;
    net_use_link(0, 0, 0, 0);
    to_panel();
}

/* ============================================================
   Settings > Wi-Fi: список сетей. Щелчок по сети — подключиться.
   op 0 рисовать, 1 щелчок, 2 фоновая задача (автоподключение), 3 — наша ли это вкладка
   ============================================================ */
#define UI_ROWS 13
#define UI_BTN  184                                 /* строка кнопок */
static int scanned, by_user_off;
static char ui_msg[120];
static void ui_button(int x, int y, int w, const char *t, u8 c) { gfx_button(x, y, w, 14, t, c); }
/* (4.7) карта, которой нужен драйвер Broadcom, а его ещё не ставили */
static int need_driver(void)
{
    static u32 at; static int need; u32 z;
    if (use9 != 11 || radio) return 0;
    if (!at || timer_ticks() - at > 5 * TIMER_HZ) { at = timer_ticks() | 1; need = fs_stat("/data/" WL_KEPT, &z) != 1 && fs_stat("/usb/" WL_KEPT, &z) != 1; }
    return need;
}
static void ui_show(const char *t) { ksprintf(ui_msg, "%s", T(t)); desk_redraw(); desk_flush(); }
static void ui_draw(int x, int y, int w)
{
    char s[140];
    if (state == 4) {
        char ip[20] = "";
        if (net_up()) { u8 mac[6]; u32 a, g, m, d; net_info(mac, &a, &g, &m, &d); ip_to_str(a, ip); }
        ksprintf(s, "%s: %s  %s", T("Connected"), cur.ssid, ip[0] ? ip : T("no network"));
        gfx_text(x + 6, y + 4, s, GREEN);
    } else if (radio) { ksprintf(s, "%s: %s", T("Wi-Fi card"), radio->name); gfx_text(x + 6, y + 4, s, BLUE); }
    else {
        if (!card_line[0]) { int q = quiet; quiet = 1; find_cards(); quiet = q; }
        if (!card_kind) gfx_text(x + 6, y + 4, T("No Wi-Fi card found."), RED);
        else { ksprintf(s, "%s: %s", T("Wi-Fi card"), card_line); gfx_text(x + 6, y + 4, s, card_kind == 1 ? BLUE : RED); }
        if (card_kind == 2) gfx_text(x + 6, y + 20, T("Runix cannot use this card yet. A cable works."), DARKGRAY);
    }
    if (need_driver()) {
        gfx_text(x + 6, y + 24, T("This card needs a driver from Broadcom."), BLACK);
        gfx_text(x + 6, y + 36, T("Free, 2.9 MB. No internet? The file can be on a USB drive."), DARKGRAY);
        ui_button(x + 6, y + 54, 170, T("Install the driver"), GREEN);
    }
    for (int i = 0; i < nbss && i < UI_ROWS; i++) {
        int yy = y + 20 + i * 12, me = state == 4 && !memcmp(bss[i].bssid, cur.bssid, 6);
        if (me) gfx_rect(x + 2, yy - 2, w - 4, 12, YELLOW);
        wifi_draw_bars(x + 6, yy, bss[i].rssi, 1);
        if (bss[i].secure) { gfx_rect(x + 22, yy + 3, 5, 4, DARKGRAY); gfx_frame(x + 23, yy + 1, 3, 3, DARKGRAY); }   /* замочек */
        gfx_text_fit(x + 34, yy, bss[i].ssid, BLACK, 230, 0);
        const char *t = me ? T("connected") : !bss[i].secure ? T("no password") : !bss[i].wpa2 ? "WEP/WPA1" : bss[i].sae ? "WPA3" :
                        known_ok() && !strcmp(known.ssid, bss[i].ssid) ? T("saved") : "WPA2";
        gfx_text(x + 280, yy, t, me ? GREEN : DARKGRAY);
    }
    if (scanned && !nbss && radio) {                /* ничего нет: объяснить */
        u32 h[4]; int real = hears(h);
        gfx_text(x + 6, y + 24, T("No networks found."), RED);
        if (real && !h[0] && !h[1] && !h[2]) {
            gfx_text(x + 6, y + 40, T("The card hears nothing at all: its radio is off."), BLACK);
            gfx_text(x + 6, y + 52, T("Press the Wi-Fi button on the laptop, then Refresh."), BLACK);
        } else if (real) gfx_text(x + 6, y + 40, T("The radio works. Is the router on 2.4 GHz?"), BLACK);
        if (real) { ksprintf(s, "in %u  broken %u  noise %u  out %u", h[0], h[1], h[2], h[3]); gfx_text(x + 6, y + 68, s, DARKGRAY); }
        if (real) gfx_text(x + 6, y + 80, T("Still nothing? Terminal: wifi debug - and send a photo."), DARKGRAY);
    }
    if (card_kind != 2 || radio) ui_button(x + 6, y + UI_BTN, 112, T(scanned ? "Refresh" : "Find networks"), BLUE);
    if (state == 4) ui_button(x + 124, y + UI_BTN, 96, T("Disconnect"), RED);
    if (known_ok()) ui_button(x + 226, y + UI_BTN, 150, T("Forget the network"), DARKGRAY);
    if (busy == 2 && !ui_msg[0]) gfx_text(x + 382, y + UI_BTN + 3, T("Connecting..."), BLUE);
    if (ui_msg[0]) gfx_text_fit(x + 6, y + UI_BTN - 13, ui_msg, BLUE, w - 12, 0);
}
static int go_online(const char *ssid, const char *pass)    /* подключиться и получить адрес; ответ — для окна */
{
    if (!connect(ssid, pass)) { to_panel(); return 0; }
    to_panel();
    if (!net_init()) { why = "connected, but the router gave no address (DHCP)"; return 0; }
    return 1;
}
static void ui_click(int x, int y)
{
    if (busy) return;
    if (need_driver() && y >= 54 && y < 68 && x >= 6 && x < 176) {
        if (term_task()) { notify("The terminal is busy with another command."); return; }
        desk_open(APP_TERMINAL); term_type("\x15" "wifi driver\n");
        return;
    }
    busy = 1; quiet = 1;
    if (y >= UI_BTN && y < UI_BTN + 14) {
        if (x >= 6 && x < 118) {
            ui_show(radio ? "Looking for networks..." : "Starting the Wi-Fi card...");
            if (!radio_start()) { find_cards(); ui_show(card_kind ? "The card did not start. Terminal: wifi debug" : "No Wi-Fi card found."); }
            else { scan2(); scanned = 1; ui_msg[0] = 0; }
        } else if (x >= 124 && x < 220 && state == 4) { leave(); by_user_off = 1; ui_msg[0] = 0; }
        else if (x >= 226 && x < 376 && known_ok()) { known_forget(); ui_msg[0] = 0; }
    } else if (y >= 18 && (y - 18) / 12 < nbss && (y - 18) / 12 < UI_ROWS) {
        struct wbss b = bss[(y - 18) / 12];
        int have = known_ok() && !strcmp(known.ssid, b.ssid);
        char pw[66]; pw[0] = 0;
        if (state == 4 && !memcmp(b.bssid, cur.bssid, 6)) goto out;      /* уже в ней */
        if (b.secure && b.wpa2 && !b.sae && !have && !desk_prompt("Wi-Fi password", pw, 63)) goto out;
        ksprintf(ui_msg, "%s: %s...", T("Connecting"), b.ssid);
        desk_redraw(); desk_flush();
        if (state) leave();
        by_user_off = 0;
        int ok = go_online(b.ssid, pw);
        if (!ok && have && sta.error) known_forget();                    /* пароль сменили: спросить новый в следующий раз */
        memset(pw, 0, sizeof(pw));
        if (ok) { ui_msg[0] = 0; char m[80]; ksprintf(m, "%s: %s", T("Connected"), b.ssid); notify(m); }
        else ksprintf(ui_msg, "%s: %s", T("Not connected"), T(why ? why : "?"));
    }
out:
    busy = 0; quiet = 0;
    desk_redraw();
}
static void background(void)                        /* задача: подключиться к запомненной сети и вернуть связь, если пропала */
{
    int wait = 0, tries = 0;
    for (;;) {
        if (state == 4) tries = 0, wait = 10;
        else if (!busy && !by_user_off && known_ok() && --wait <= 0) {
            busy = 2; quiet = 1;
            desk_redraw();
            if (radio_start()) {
                nbss = 0;
                if (go_online(known.ssid, 0)) { char m[80]; ksprintf(m, "%s: %s", T("Connected"), cur.ssid); notify(m); }
                scanned = 1;
            }
            quiet = 0; busy = 0;
            wait = tries++ < 3 ? 15 : 60;
            desk_redraw();
        }
        static int told;
        if (told < 4 && ++told == 4) { if (!card_line[0]) { int q = quiet; quiet = 1; find_cards(); quiet = q; } if (need_driver()) { ath9_load(); notify("The Wi-Fi card needs a driver: Settings - Wi-Fi"); } }   /* наш модуль — в память сразу: флешку Runix могут вынуть, чтобы вставить другую, с файлом Broadcom */
        static int was;
        if (was != (state == 4)) { was = state == 4; to_panel(); }
        sleep_ms(1000);
    }
}
/* (4.7) Wi-Fi прямо в установщике (install.c, шаг 5).
   op 0 — найти сети: сколько; -1 нет карты, -2 нет драйвера, -3 песочница (сеть даёт хозяин), -4 карта не включилась
   op 1 — сеть i: имя в out; ответ: полосок 1..4 | 8 с паролем | 16 подходит | 32 пароль уже запомнен | 64 мы в ней
   op 2 — подключиться к сети i с паролем pass: 1 — в сети; 0 — почему нет, в out */
int wlan_setup(int op, int i, const char *pass, char *out)
{
    int r = 0;
    if (op == 1) {
        if (i < 0 || i >= nbss) return 0;
        struct wbss *b = &bss[i];
        ksprintf(out, "%s", b->ssid);
        return bars(b->rssi) | (b->secure ? 8 : 0) | (!b->secure || (b->wpa2 && !b->sae) ? 16 : 0) |
               (known_ok() && !strcmp(known.ssid, b->ssid) ? 32 : 0) | (state == 4 && !memcmp(b->bssid, cur.bssid, 6) ? 64 : 0);
    }
    for (int k = 0; busy && k < 200; k++) sleep_ms(100);        /* стол как раз подключается сам — подождать */
    if (busy) { ksprintf(out, "%s", T("Wi-Fi is busy, try again")); return op == 0 ? -4 : 0; }
    busy = 1; quiet = 1;
    if (op == 0) {
        if (!radio && machine_is_virtual()) r = -3;
        else if (!radio_start()) { find_cards(); r = !card_kind ? -1 : card_kind == 2 ? -2 : need_driver() ? -5 : -4; }
        else { scan2(); scanned = 1; r = nbss; }
    } else if (op == 2 && i >= 0 && i < nbss && radio) {
        struct wbss b = bss[i];
        int have = known_ok() && !strcmp(known.ssid, b.ssid);
        if (state) leave();
        by_user_off = 0;
        r = go_online(b.ssid, pass);
        if (!r && have && sta.error) known_forget();             /* пароль сменили: спросить новый */
        ksprintf(out, "%s", r ? "" : T(why ? why : "?"));
    }
    busy = 0; quiet = 0;
    return r;
}

int wlan_ui(int op, int x, int y, int w)
{
    if (op == 2) { background(); return 0; }
    if (!radio && machine_is_virtual()) return 0;  /* в песочнице без "wifi sim" — сети глазами Mac (apps.c) */
    if (op == 0) ui_draw(x, y, w);
    if (op == 1) ui_click(x, y);
    return 1;
}

void wlan_cmd(char *a)
{
    while (*a == ' ') a++;
    if (!strncmp(a, "cards", 5)) {                                  /* просто "wifi" на настоящем компьютере */
        find_cards();
        if (!card_kind) kprintf("  No Wi-Fi card found.\n");
        else if (card_kind == 1) kprintf("Choose a network: Settings > Wi-Fi (or: wifi scan, wifi connect NAME PASSWORD).\n");
        else kprintf("No driver for this card yet. Send a photo of this line. A cable works.\n");
        return;
    }
    if (busy && strncmp(a, "debug", 5) && strncmp(a, "status", 6)) { kprintf("Wi-Fi is busy connecting, try again in a few seconds.\n"); return; }
    if (!strncmp(a, "sim", 3)) {
        sim_bad = !strncmp(a, "sim bad", 7) ? 102 : 0;
        if (!sim_on()) { kprintf("wifi sim needs a network card for the way out.\n"); return; }
        kprintf("Virtual radio is on. A virtual router \"" SIM_SSID "\" (password " SIM_PASS ")\n"
                "is nearby; it lets you out to the internet through the cable.\n"
                "Try: wifi scan, then wifi connect " SIM_SSID " " SIM_PASS "\n");
        return;
    }
    if (!strncmp(a, "driver", 6)) {                                 /* (4.7) драйвер Broadcom */
        if (!card_line[0]) find_cards();
        if (use9 != 11) { kprintf("%s\n", T("This is only for Broadcom cards that need a closed driver.")); return; }
        busy = 1; int k = card_call(20, 0, 0); busy = 0;
        if (!a9_api) { kprintf("%s\n", T("The driver file is on the Runix flash drive: put it back and repeat.")); return; }
        if (k <= 0) return;
        if (radio_start()) kprintf("Wi-Fi card: %s\n%s\n", radio->name, T("Now choose a network: Settings - Wi-Fi"));
        else kprintf("The Wi-Fi card is here, but it did not start. Details: wifi debug\n");
        desk_redraw();
        return;
    }
    if (!strncmp(a, "debug", 5)) {                                  /* (4.4) что с картой Atheros */
        if (!card_line[0]) find_cards();
        kprintf("Data: in %u + %u for all, not decrypted %u, no group key %u, out %u, handshake repeats %u, state %d\n", d_one, d_all, d_bad, d_nokey, d_out, d_again, state);
        if (card_call(1, 0, 0) < 0) kprintf("The Wi-Fi driver (/sys/%s) is not loaded. See: log\n", use9 == 11 ? "wl.bin" : use9 == 10 ? "bwfm.bin" : use9 == 9 ? "mwx.bin" : use9 == 8 ? "iwx.bin" : use9 > 4 ? "rtw89*.bin" : use9 == 4 ? "rtw88.bin" : use9 ? "ath9.bin" : "ath.bin");
        return;
    }
    if (!radio && !machine_is_virtual()) {                          /* (4.4) настоящая карта Atheros: модуль /sys/ath.bin */
        int have = wifi_find_cards(0);
        if (have) kprintf("Starting the Wi-Fi card...\n");
        if (radio_start()) kprintf("Wi-Fi card: %s\n", radio->name);
        else if (have && need_driver()) { kprintf("%s wifi driver\n", T("This card needs a driver from Broadcom.")); return; }
        else if (have) { kprintf("The Wi-Fi card is here, but it did not start. Details: wifi debug\n"); return; }
    }
    if (!radio) {
        kprintf("No Wi-Fi adapter with a Runix driver yet. Plug in a USB Wi-Fi adapter\n"
                "(RTL8188 or MT7601U), or try everything with: wifi sim\n");
        return;
    }
    if (!strncmp(a, "forget", 6)) { known_forget(); kprintf("The saved network is forgotten.\n"); return; }
    if (!strncmp(a, "scan", 4)) { busy = 1; scan2(); scanned = 1; busy = 0; show_scan(); return; }
    if (!strncmp(a, "connect", 7)) {
        char *s = a + 7;
        while (*s == ' ') s++;
        char ssid[40], *p = 0;
        int i = 0;
        if (*s == '"') { s++; while (*s && *s != '"' && i < 32) ssid[i++] = *s++; if (*s) s++; }
        else while (*s && *s != ' ' && i < 32) ssid[i++] = *s++;
        ssid[i] = 0;
        while (*s == ' ') s++;
        if (*s) p = s;
        if (!ssid[0]) { kprintf("Usage: wifi connect NAME PASSWORD   (a name with spaces in \"quotes\")\n"); return; }
        busy = 1; by_user_off = 0;
        int okc = connect(ssid, p);
        busy = 0; to_panel();
        if (!okc) { kprintf("Not connected: %s\n", why ? why : "?"); return; }
        kprintf("Connected to %s. Getting an address...\n", cur.ssid);
        if (net_init()) {
            u8 mac[6]; u32 ip, gw, mask, dns;
            char s1[20], s2[20];
            net_info(mac, &ip, &gw, &mask, &dns);
            ip_to_str(ip, s1); ip_to_str(gw, s2);
            kprintf("Online through Wi-Fi: address %s, router %s\n", s1, s2);
        } else kprintf("Connected, but the router gave no address (DHCP).\n");
        return;
    }
    if (!strncmp(a, "off", 3) || !strncmp(a, "disconnect", 10)) {
        leave(); by_user_off = 1;
        if (!strncmp(a, "off", 3) && radio == &sim_radio) radio = 0;
        kprintf("Wi-Fi off. The network goes through the cable again.\n");
        return;
    }
    if (!strncmp(a, "status", 6)) {
        kprintf("Adapter: %s\n", radio->name);
        if (state == 4) kprintf("Connected to %s (%s), channel %d, %d dBm\n", cur.ssid, open_net ? "open" : "WPA2, AES", cur.ch, cur.rssi);
        else kprintf("Not connected.%s%s\n", why ? " Last problem: " : "", why ? why : "");
        return;
    }
    kprintf("Usage: wifi scan | wifi connect NAME PASSWORD | wifi status | wifi off | wifi forget | wifi sim | wifi debug\n");
}
