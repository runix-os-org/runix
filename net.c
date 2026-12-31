/* ============================================================
   net.c — сетевой стек Runix (очень маленький).

   Слои, как в настоящих ОС — каждый кладёт данные в свой
   "конверт" с заголовком:
     Ethernet  кадры между сетевыми картами (адреса — MAC, 6 байт)
     ARP       "у кого IP 10.0.2.2? скажите свой MAC"
     IPv4      пакеты между компьютерами (адреса — IP, 4 байта)
     ICMP      служебные сообщения; эхо-запрос и ответ — это ping
     UDP       простые сообщения "на порт"
     DHCP      (поверх UDP) "выдайте мне IP-адрес"
     DNS       (поверх UDP) "какой IP у example.com?"
     TCP       надёжная "трубка" для HTTP (tcp.c)

   В заголовках числа пишутся "старшим байтом вперёд"
   (big-endian), а x86 хранит наоборот — htons/htonl
   переставляют байты.

   VirtualBox в режиме NAT — это маленький роутер: он раздаёт
   адрес 10.0.2.15 по DHCP, шлюз 10.0.2.2, DNS 10.0.2.3, и
   выпускает пакеты в интернет через компьютер-хозяин.
   ============================================================ */
#include "runix.h"
static int nic_send(const void *f, int len);
static int nic_receive(void *f, int max);

static u16 htons(u16 v) { return (v >> 8) | (v << 8); }
static u32 htonl(u32 v) { return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24); }

static u8  my_mac[6];
static u32 my_ip, gateway, netmask, dns_server;   /* в сетевом порядке байт */
static int up;
static const u8 broadcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

struct eth  { u8 dst[6], src[6]; u16 type; } __attribute__((packed));
struct arp  { u16 htype, ptype; u8 hlen, plen; u16 op;
              u8 sha[6]; u32 spa; u8 tha[6]; u32 tpa; } __attribute__((packed));
struct ipv4 { u8 ver_ihl, tos; u16 len, id, frag; u8 ttl, proto; u16 csum;
              u32 src, dst; } __attribute__((packed));
struct icmp { u8 type, code; u16 csum, id, seq; } __attribute__((packed));
struct udp  { u16 sport, dport, len, csum; } __attribute__((packed));

static u8 frame[1600], out[1600];

/* ------------------------------------------------------------
   Контрольная сумма IP/ICMP: сумма 16-битных слов,
   переносы прибавляются обратно, в конце — инверсия
   ------------------------------------------------------------ */
static u16 checksum(const void *data, int len)
{
    const u8 *p = data;
    u32 sum = 0;
    for (int i = 0; i + 1 < len; i += 2) sum += (p[i] << 8) | p[i + 1];
    if (len & 1) sum += p[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return htons(~sum & 0xFFFF);
}

void ip_to_str(u32 ip, char *s)    /* ip — в сетевом порядке */
{
    u8 *b = (u8 *)&ip;
    ksprintf(s, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

/* "8.8.8.8" -> число. 0 — это не IP-адрес */
u32 str_to_ip(const char *s)
{
    u32 ip = 0;
    for (int part = 0; part < 4; part++) {
        int v = 0, digits = 0;
        while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); digits++; }
        if (!digits || v > 255) return 0;
        ((u8 *)&ip)[part] = v;
        if (part < 3) { if (*s != '.') return 0; s++; }
    }
    return *s ? 0 : ip;
}

/* ------------------------------------------------------------
   Ethernet
   ------------------------------------------------------------ */
/* (4.3) отправка — по одной задаче за раз (общие буферы пакетов); замок можно брать повторно */
static volatile int tx_owner = -1, tx_depth;
static void tx_lock(void)
{
    int me = task_current();
    for (;;) {
        irq_off();
        if (tx_owner >= 0 && tx_owner != me && !task_alive(tx_owner)) { tx_owner = -1; tx_depth = 0; }
        if (tx_owner < 0 || tx_owner == me) { tx_owner = me; tx_depth++; irq_on(); return; }
        irq_on();
        sleep_ms(1);
    }
}
static void tx_unlock(void) { irq_off(); if (--tx_depth <= 0) { tx_depth = 0; tx_owner = -1; } irq_on(); }
static void eth_send(const u8 *dst, u16 type, const void *payload, int len)
{
    tx_lock();
    struct eth *e = (struct eth *)out;
    memcpy(e->dst, dst, 6);
    memcpy(e->src, my_mac, 6);
    e->type = htons(type);
    memcpy(out + sizeof(*e), payload, len);
    nic_send(out, sizeof(*e) + len);
    tx_unlock();
}

/* ------------------------------------------------------------
   ARP: таблица "IP -> MAC"
   ------------------------------------------------------------ */
static struct { u32 ip; u8 mac[6]; } arp_table[8];
static int arp_count;

static void arp_remember(u32 ip, const u8 *mac)
{
    for (int i = 0; i < arp_count; i++)
        if (arp_table[i].ip == ip) { memcpy(arp_table[i].mac, mac, 6); return; }
    int i = arp_count < 8 ? arp_count++ : 0;
    arp_table[i].ip = ip;
    memcpy(arp_table[i].mac, mac, 6);
}

static void arp_send(u16 op, const u8 *tha, u32 tpa, const u8 *dst)
{
    struct arp a;
    a.htype = htons(1); a.ptype = htons(0x0800); a.hlen = 6; a.plen = 4;
    a.op = htons(op);
    memcpy(a.sha, my_mac, 6); a.spa = my_ip;
    memcpy(a.tha, tha, 6);    a.tpa = tpa;
    eth_send(dst, 0x0806, &a, sizeof(a));
}

/* ------------------------------------------------------------
   Приём: разобрать пришедший кадр. Что нас ждёт — запоминаем
   в "почтовых ящиках" ниже.
   ------------------------------------------------------------ */
static volatile int ping_got;          /* пришёл ответ на ping */
static u16 ping_wait_seq;
static u8  udp_box[1500];               /* последний UDP-пакет на наш порт */
static int udp_box_len;
static u16 udp_box_port, udp_box_sport; static u32 udp_box_ip;   /* (4.5) от кого пришёл */
/* (3.4) UDP для программ (чат в своей сети): один порт, очередь из 16 пакетов с адресом отправителя */
#define APPQ 16
static struct { u32 src; u16 len, sport; u8 d[512]; } app_q[APPQ];
static u16 app_last_sport;              /* (4.3) порт отправителя последнего пакета (ответить DNS-клиенту) */
static int app_h, app_t;
int (*net_udp_more)(u32 src, u16 sport, u16 dport, const u8 *d, int len);   /* (4.6) 1 — взяли */
static u16 app_port;
static int local_only;                  /* (3.4) нет DHCP — локальный адрес 169.254.x.y (см. net_local) */
static u32 local_ip;
static u32 lease;                       /* (4.7) срок адреса, см. dhcp_tick */
static void dhcp_tick(void), dhcp_renewed(const void *data, int len);

/* (4.3) mDNS: на вопрос «где ИМЯ.local?» (ИМЯ — /etc/hostname, сначала runix) отвечаем своим адресом —
   тогда в браузере телефона и компьютера можно набрать http://runix.local:8100 вместо цифр */
#define MDNS_IP 0xFB0000E0u                     /* 224.0.0.251 (как в памяти) */
static int udp_send(u32 dst, u16 sport, u16 dport, const void *data, int len);
static char host_name[32];
static void mdns_query(const u8 *m, int n)
{
    if (n < 17 || (m[2] & 0x80) || !my_ip || !(m[4] | m[5])) return;
    if (!host_name[0]) {
        int k = fs_ready() ? fs_read_file("/etc/hostname", host_name, sizeof host_name - 1) : -1;
        if (k < 0) k = 0;
        while (k && (host_name[k - 1] == '\n' || host_name[k - 1] == ' ' || host_name[k - 1] == '\r')) k--;
        host_name[k] = 0;
        if (!k) ksprintf(host_name, DISTRO_HOST);
    }
    int i = 12, hl = strlen(host_name);
    int l1 = m[i];                                     /* ИМЯ.local: две метки */
    if (l1 != hl || i + 1 + l1 + 7 > n) return;
    for (int j = 0; j < hl; j++) { u8 c = m[i + 1 + j]; if (c >= 'A' && c <= 'Z') c += 32; if (c != (u8)host_name[j]) return; }
    const u8 *q = m + i + 1 + l1;
    if (q[0] != 5 || ((q[1] | 32) != 'l') || ((q[2] | 32) != 'o') || ((q[3] | 32) != 'c') || ((q[4] | 32) != 'a') || ((q[5] | 32) != 'l') || q[6]) return;
    int qt = q[7] << 8 | q[8];
    if (qt != 1 && qt != 255) return;
    static u8 r[80];
    memset(r, 0, 12);
    r[2] = 0x84; r[7] = 1;                             /* ответ, «знаю точно», одна запись */
    int k = 12;
    r[k++] = (u8)hl; memcpy(r + k, host_name, hl); k += hl;
    memcpy(r + k, "\5local\0", 7); k += 7;
    r[k++] = 0; r[k++] = 1; r[k++] = 0x80; r[k++] = 1;  /* A, IN + «заменить старое» */
    r[k++] = 0; r[k++] = 0; r[k++] = 0; r[k++] = 120;   /* 2 минуты */
    r[k++] = 0; r[k++] = 4;
    memcpy(r + k, &my_ip, 4); k += 4;
    udp_send(MDNS_IP, 5353, 5353, r, k);
}
/* ------------------------------------------------------------
   (4.3) IPv6 — самое нужное серверу: свой адрес в сети (fe80::...),
   адрес в интернете от роутера (SLAAC: роутер говорит «префикс»,
   конец адреса — из MAC), ответы «это я» соседям (NDP) и на ping6.
   ------------------------------------------------------------ */
static u8 ll6[16], gl6[16], router6_mac[6];
static int have_gl6, have_router6;
static struct { u8 ip[16], mac[6]; } nb6[8];
static int nb6_next;
static volatile int ping6_got;
static u16 ping6_seq;
static void eui64(u8 *a)                                  /* конец адреса из MAC */
{
    a[8] = my_mac[0] ^ 2; a[9] = my_mac[1]; a[10] = my_mac[2]; a[11] = 0xFF;
    a[12] = 0xFE; a[13] = my_mac[3]; a[14] = my_mac[4]; a[15] = my_mac[5];
}
static void ip6_ready(void) { if (!ll6[0]) { memset(ll6, 0, 16); ll6[0] = 0xFE; ll6[1] = 0x80; eui64(ll6); } }
static int mine6(const u8 *a) { return !memcmp(a, ll6, 16) || (have_gl6 && !memcmp(a, gl6, 16)); }
static u16 csum6(const u8 *src, const u8 *dst, u8 nh, const u8 *d, int len)
{
    u32 s = 0;
    for (int i = 0; i < 16; i += 2) s += (src[i] << 8 | src[i + 1]) + (dst[i] << 8 | dst[i + 1]);
    s += len + nh;
    for (int i = 0; i + 1 < len; i += 2) s += d[i] << 8 | d[i + 1];
    if (len & 1) s += d[len - 1] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return htons(~s & 0xFFFF);
}
static void send6_mac(const u8 *mac, const u8 *src, const u8 *dst, u8 nh, u8 *d, int len)   /* d — ICMPv6: сумму поставим здесь */
{
    u8 p[1280];
    if (len > 1200) return;
    p[0] = 0x60; p[1] = p[2] = p[3] = 0;
    p[4] = len >> 8; p[5] = len; p[6] = nh; p[7] = 255;
    memcpy(p + 8, src, 16); memcpy(p + 24, dst, 16);
    if (nh == 58) { d[2] = d[3] = 0; u16 c = csum6(src, dst, nh, d, len); memcpy(d + 2, &c, 2); }
    memcpy(p + 40, d, len);
    eth_send(mac, 0x86DD, p, 40 + len);
}
static void mc_mac(const u8 *dst, u8 *mac) { mac[0] = mac[1] = 0x33; memcpy(mac + 2, dst + 12, 4); }
static void nb6_add(const u8 *ip, const u8 *mac)
{
    for (int i = 0; i < 8; i++) if (!memcmp(nb6[i].ip, ip, 16)) { memcpy(nb6[i].mac, mac, 6); return; }
    memcpy(nb6[nb6_next].ip, ip, 16); memcpy(nb6[nb6_next].mac, mac, 6); nb6_next = (nb6_next + 1) & 7;
}
static void ns6(const u8 *target)                         /* «у кого этот адрес?» */
{
    u8 dst[16] = { 0xFF, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0xFF }, mac[6], d[32];
    memcpy(dst + 13, target + 13, 3);
    mc_mac(dst, mac);
    memset(d, 0, 32); d[0] = 135; memcpy(d + 8, target, 16);
    d[24] = 1; d[25] = 1; memcpy(d + 26, my_mac, 6);
    send6_mac(mac, ll6, dst, 58, d, 32);
}
static int resolve6(const u8 *dst, u8 *mac)
{
    if (dst[0] == 0xFF) { mc_mac(dst, mac); return 1; }
    int onlink = (dst[0] == 0xFE && (dst[1] & 0xC0) == 0x80) || (have_gl6 && !memcmp(dst, gl6, 8));
    if (!onlink) { if (!have_router6) return 0; memcpy(mac, router6_mac, 6); return 1; }
    for (int t = 0; t < 3; t++) {
        for (int i = 0; i < 8; i++) if (!memcmp(nb6[i].ip, dst, 16)) { memcpy(mac, nb6[i].mac, 6); return 1; }
        ns6(dst);
        u32 end = timer_ticks() + TIMER_HZ / 2;
        while (timer_ticks() < end) { net_poll(); for (int i = 0; i < 8; i++) if (!memcmp(nb6[i].ip, dst, 16)) { memcpy(mac, nb6[i].mac, 6); return 1; } sleep_ms(10); }
    }
    return 0;
}
static int send6(const u8 *dst, u8 nh, u8 *d, int len)
{
    u8 mac[6];
    if (!resolve6(dst, mac)) return 0;
    const u8 *src = (dst[0] == 0xFE || !have_gl6) ? ll6 : gl6;
    send6_mac(mac, src, dst, nh, d, len);
    return 1;
}
static void ip6_input(const u8 *smac, u8 *p, int len)
{
    ip6_ready();
    if (len < 40 || (p[0] >> 4) != 6) return;
    int plen = p[4] << 8 | p[5];
    if (plen > len - 40) return;
    u8 *src = p + 8, *dst = p + 24, *d = p + 40;
    if (p[6] != 58 || plen < 8) return;                   /* только ICMPv6 */
    int type = d[0];
    if (type == 128 && (mine6(dst) || dst[0] == 0xFF)) {   /* ping6 к нам */
        static u8 r[1200];
        if (plen > 1200) return;
        memcpy(r, d, plen); r[0] = 129;
        nb6_add(src, smac);
        send6_mac(smac, mine6(dst) ? dst : ll6, src, 58, r, plen);
    } else if (type == 129 && (d[6] << 8 | d[7]) == ping6_seq) ping6_got = 1;
    else if (type == 135 && plen >= 24 && mine6(d + 8)) {  /* сосед спрашивает про наш адрес */
        u8 r[32];
        memset(r, 0, 32); r[0] = 136; r[4] = 0x60;          /* S (ответ на вопрос) + O */
        memcpy(r + 8, d + 8, 16); r[24] = 2; r[25] = 1; memcpy(r + 26, my_mac, 6);
        nb6_add(src, smac);
        send6_mac(smac, d + 8, src, 58, r, 32);
    } else if (type == 136 && plen >= 24) nb6_add(d + 8, smac);
    else if (type == 134 && plen >= 16) {                   /* роутер: префикс сети */
        memcpy(router6_mac, smac, 6); have_router6 = 1;
        for (int o = 16; o + 8 <= plen; ) {
            int ol = d[o + 1] * 8;
            if (!ol) break;
            if (d[o] == 3 && ol >= 32 && d[o + 2] == 64 && (d[o + 3] & 0x40)) { memcpy(gl6, d + o + 16, 8); eui64(gl6); have_gl6 = 1; }
            o += ol;
        }
    }
}
static void rs6(void)                                    /* «роутеры, отзовитесь» — сразу получить префикс */
{
    ip6_ready();
    u8 dst[16] = { 0xFF, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 }, mac[6], d[16];
    mc_mac(dst, mac);
    memset(d, 0, 16); d[0] = 133; d[8] = 1; d[9] = 1; memcpy(d + 10, my_mac, 6);
    send6_mac(mac, ll6, dst, 58, d, 16);
}
static void ip6_str(const u8 *a, char *o)
{
    int n = 0, zs = -1, zl = 0;
    for (int i = 0; i < 8; ) { int j = i; while (j < 8 && !a[j * 2] && !a[j * 2 + 1]) j++; if (j - i > zl && j - i > 1) { zs = i; zl = j - i; } i = j > i ? j : i + 1; }
    for (int i = 0; i < 8; i++) {
        if (i == zs) { o[n++] = ':'; if (!i) o[n++] = ':'; i += zl - 1; continue; }
        ksprintf(o + n, "%x%s", a[i * 2] << 8 | a[i * 2 + 1], i < 7 ? ":" : ""); n += strlen(o + n);
    }
    o[n] = 0;
}
static int ip6_parse(const char *s, u8 *a)
{
    u16 h[8], t[8]; int hn = 0, tn = 0, dbl = 0;
    memset(a, 0, 16);
    while (*s) {
        if (s[0] == ':' && s[1] == ':') { if (dbl) return 0; dbl = 1; s += 2; continue; }
        if (*s == ':') { s++; continue; }
        u32 v = 0; int k = 0;
        while (k < 5) { int c = *s, x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 87 : c >= 'A' && c <= 'F' ? c - 55 : -1; if (x < 0) break; v = v * 16 + x; s++; k++; }
        if (!k || k > 4) return 0;
        if (dbl) { if (tn >= 8) return 0; t[tn++] = v; } else { if (hn >= 8) return 0; h[hn++] = v; }
        if (*s && *s != ':') return 0;
    }
    if (hn + tn > 8 || (!dbl && hn != 8)) return 0;
    for (int i = 0; i < hn; i++) { a[i * 2] = h[i] >> 8; a[i * 2 + 1] = h[i]; }
    for (int i = 0; i < tn; i++) { int j = 8 - tn + i; a[j * 2] = t[i] >> 8; a[j * 2 + 1] = t[i]; }
    return 1;
}
void ipv6_info(void)
{
    char b[48];
    if (!up) return;
    ip6_ready();
    ip6_str(ll6, b); kprintf("  IPv6 %s (local)\n", b);
    if (have_gl6) { ip6_str(gl6, b); kprintf("  IPv6 %s (global)\n", b); }
    else kprintf("  IPv6: no router address yet\n");
}
void cmd_ping6(char *arg)
{
    while (*arg == ' ') arg++;
    u8 dst[16];
    if (!ip6_parse(arg, dst)) { kprintf("Usage: ping6 fe80::1   (an IPv6 address)\n"); return; }
    if (!up && !net_init()) { kprintf("No network.\n"); return; }
    ip6_ready();
    for (int n = 1; n <= 4; n++) {
        u8 d[40];
        memset(d, 'r', sizeof d); d[0] = 128; d[1] = 0; d[4] = 0x52; d[5] = 0x58; d[6] = n >> 8; d[7] = n;
        ping6_seq = n; ping6_got = 0;
        u32 t0 = timer_ticks();
        if (!send6(dst, 58, d, sizeof d)) { kprintf("No route to %s\n", arg); return; }
        while (!ping6_got && timer_ticks() - t0 < 2 * TIMER_HZ) { net_poll(); sleep_ms(5); }
        if (ping6_got) kprintf("reply from %s: seq=%d time=%d ms\n", arg, n, (timer_ticks() - t0) * 1000 / TIMER_HZ);
        else kprintf("no reply (seq=%d)\n", n);
        sleep_ms(500);
    }
}

static int arp_known(u32 ip) { for (int i = 0; i < arp_count; i++) if (arp_table[i].ip == ip) return 1; return 0; }
static void handle_frame(int len)
{
    struct eth *e = (struct eth *)frame;
    u8 *payload = frame + sizeof(*e);
    int plen = len - (int)sizeof(*e);                       /* (4.5) сколько на самом деле пришло: дальше в буфере — прошлый кадр */
    if (plen < 20) return;
    if (e->type == htons(0x0806)) {                         /* ARP */
        struct arp *a = (struct arp *)payload;
        if (plen < (int)sizeof(*a) || a->hlen != 6 || a->plen != 4 || a->ptype != htons(0x0800)) return;
        if (a->spa && a->spa != my_ip && (!my_ip || a->tpa == my_ip || arp_known(a->spa))) arp_remember(a->spa, a->sha);   /* чужие разговоры таблицу (8 мест) не вытесняют */
        if (a->op == htons(1) && my_ip && a->tpa == my_ip)  /* спрашивают нас */
            arp_send(2, a->sha, a->spa, a->sha);
        return;
    }
    if (e->type == htons(0x86DD)) { ip6_input(e->src, payload, plen); return; }   /* (4.3) IPv6 */
    if (e->type != htons(0x0800)) return;                   /* не IPv4 */
    struct ipv4 *ip = (struct ipv4 *)payload;
    int hl = (ip->ver_ihl & 0x0F) * 4;
    u8 *data = payload + hl;
    int dlen = htons(ip->len) - hl;
    if ((ip->ver_ihl >> 4) != 4 || hl < 20 || dlen < 0 || hl + dlen > plen) return;   /* (4.5) по длине из пакета читали бы и отвечали кусками чужих пакетов */
    if (ip->frag & htons(0x3FFF)) return;                   /* кусок разрезанного пакета: собирать не умеем, за целый не принимаем */
    if (my_ip && ip->dst != my_ip && ip->dst != 0xFFFFFFFFu && ip->dst != (my_ip | ~netmask) && (ip->dst & 0xF0) != 0xE0) return;   /* не нам */
    if (ip->proto == 1) {                                   /* ICMP */
        struct icmp *ic = (struct icmp *)data;
        if (dlen < (int)sizeof(*ic)) return;
        if (ic->type == 0 && ic->seq == htons(ping_wait_seq)) ping_got = 1;
        if (ic->type == 8 && my_ip && ip->dst == my_ip) {   /* нас пингуют — ответим */
            ic->type = 0;
            ic->csum = 0;
            ic->csum = checksum(ic, dlen);
            net_send_ip(ip->src, 1, ic, dlen);
        }
    } else if (ip->proto == 6) {                            /* TCP */
        if (ip->dst == my_ip && tcp_sum_ok(ip->src, ip->dst, data, dlen)) tcp_input(ip->src, data, dlen);
    } else if (ip->proto == 17) {                           /* UDP */
        struct udp *u = (struct udp *)data;
        if (dlen < (int)sizeof(*u)) return;
        int ulen = htons(u->len) - (int)sizeof(*u);      /* (3.4) не больше, чем реально пришло */
        if (ulen > dlen - (int)sizeof(*u)) ulen = dlen - (int)sizeof(*u);
        if (ulen < 0) ulen = 0;
        if (htons(u->dport) == 5353 && ip->dst == MDNS_IP) { mdns_query(data + sizeof(*u), ulen); return; }   /* (4.3) "кто такой runix.local?" */
        if (up && lease && htons(u->dport) == 68) dhcp_renewed(data + sizeof(*u), ulen);   /* (4.7) */
        else if (htons(u->dport) == udp_box_port) {
            udp_box_ip = ip->src; udp_box_sport = htons(u->sport);
            udp_box_len = ulen;
            if (udp_box_len > (int)sizeof(udp_box)) udp_box_len = sizeof(udp_box);
            memcpy(udp_box, data + sizeof(*u), udp_box_len);
        } else if (net_udp_more && net_udp_more(ip->src, htons(u->sport), htons(u->dport), data + sizeof(*u), ulen)) {   /* (4.6) сокеты больших программ Linux */
        } else if (app_port && htons(u->dport) == app_port && (ip->src || app_port == 67) && ip->src != my_ip && (app_t + 1) % APPQ != app_h) {   /* 0.0.0.0 — у отправителя ещё нет адреса */
            int l = ulen > 512 ? 512 : ulen;            /* (3.4) программе — в очередь (полна — пакет теряется) */
            app_q[app_t].src = ip->src; app_q[app_t].len = l; app_q[app_t].sport = htons(u->sport);
            memcpy(app_q[app_t].d, data + sizeof(*u), l);
            app_t = (app_t + 1) % APPQ;
        }
    }
}

/* (3.6) Кольцо приёма разбирает одна задача за раз: RunixBox качает кадры, а стол
   в это время спрашивает погоду / DNS — две задачи двигали rx_next вразнобой,
   и карта переставала принимать (даже ping). Та же задача (ARP изнутри) — можно. */
static volatile int poll_owner = -1;
static volatile int dns_owner = -1;
void net_task_gone(int t)                           /* (4.5) задачу убили: замки не должны достаться новой задаче с тем же номером */
{
    if (tx_owner == t) { tx_owner = -1; tx_depth = 0; }
    if (poll_owner == t) poll_owner = -1;
    if (dns_owner == t) dns_owner = -1;
}
void net_poll(void)
{
    int me = task_current(), mine = 0;
    irq_off();
    int o = poll_owner;
    if (o >= 0 && o != me && !task_alive(o)) o = poll_owner = -1;   /* задачу убили посреди опроса */
    if (o < 0) { poll_owner = me; mine = 1; }
    irq_on();
    if (!mine && o != me) return;                   /* опрашивает другая задача: её пакеты разойдутся и нам */
    int n;
    while ((n = nic_receive(frame, sizeof(frame))) != 0)
        if (n > 0) handle_frame(n);
    if (mine) { tcp_tick(); dhcp_tick(); poll_owner = -1; }
}

/* Узнать MAC по IP (спросить по ARP). 0 — не ответили */
static int arp_resolve(u32 ip, u8 *mac)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        for (int i = 0; i < arp_count; i++)
            if (arp_table[i].ip == ip) { memcpy(mac, arp_table[i].mac, 6); return 1; }
        static const u8 zero[6];
        arp_send(1, zero, ip, broadcast);
        u32 end = timer_ticks() + TIMER_HZ / 2;
        while (timer_ticks() < end) {
            net_poll();
            for (int i = 0; i < arp_count; i++)
                if (arp_table[i].ip == ip) { memcpy(mac, arp_table[i].mac, 6); return 1; }
            halt();
        }
    }
    return 0;
}

/* ------------------------------------------------------------
   IPv4: отправить пакет. Чужая сеть — через шлюз (роутер).
   ------------------------------------------------------------ */
static u16 ip_id;
int net_send_ip(u32 dst, u8 proto, const void *data, int len)
{
    static u8 pkt[1500];
    if (proto == 6 && (dst & 0xFF) == 127) { tcp_input(dst, (u8 *)data, len); return 1; }   /* (4.3) 127.0.0.1 — сам себе (обратный прокси) */
    if (proto == 6 && my_ip && dst == my_ip) { tcp_input(dst, (u8 *)data, len); return 1; }
    u8 mac[6];
    if (dst == 0xFFFFFFFFu) memcpy(mac, broadcast, 6);
    else if ((dst & 0xF0) == 0xE0) { mac[0] = 1; mac[1] = 0; mac[2] = 0x5E; mac[3] = (dst >> 8) & 0x7F; mac[4] = dst >> 16; mac[5] = dst >> 24; }   /* (4.3) групповой адрес (mDNS) */
    else {
        u32 hop = ((dst & netmask) == (my_ip & netmask)) ? dst : gateway;
        if (!arp_resolve(hop, mac)) return 0;
    }
    if (len > (int)sizeof(pkt) - 20) return 0;
    tx_lock();
    struct ipv4 *ip = (struct ipv4 *)pkt;
    ip->ver_ihl = 0x45; ip->tos = 0;
    ip->len = htons(sizeof(*ip) + len);
    ip->id = htons(++ip_id); ip->frag = 0;
    ip->ttl = (dst & 0xF0) == 0xE0 ? 255 : 64; ip->proto = proto;   /* (4.3) mDNS ждёт 255 */
    ip->src = my_ip; ip->dst = dst;
    ip->csum = 0;
    ip->csum = checksum(ip, sizeof(*ip));
    memcpy(pkt + sizeof(*ip), data, len);
    eth_send(mac, 0x0800, pkt, sizeof(*ip) + len);
    tx_unlock();
    return 1;
}

/* UDP (контрольную сумму можно не считать — 0 значит "нет") */
static int udp_send(u32 dst, u16 sport, u16 dport, const void *data, int len)
{
    if (len < 0 || len > 1400) return 0;
    u8 pkt[len + 8];                             /* (4.3) свой у каждого вызова: отправляют несколько задач */
    struct udp *u = (struct udp *)pkt;
    u->sport = htons(sport); u->dport = htons(dport);
    u->len = htons(sizeof(*u) + len); u->csum = 0;
    memcpy(pkt + sizeof(*u), data, len);
    return net_send_ip(dst, 17, pkt, sizeof(*u) + len);
}

int net_udp_to(u32 dst, u16 sport, u16 dport, const void *data, int len) { return my_ip ? udp_send(dst, sport, dport, data, len) : 0; }   /* (4.6) */
/* (4.3) ответить на последний пакет: с нашего порта на его порт (DNS) */
u16 net_app_last_sport(void) { return app_last_sport; }
u16 net_app_port(void) { return app_port; }
int net_app_reply(u32 dst, u16 dport, const void *data, int len)
{
    if (len < 0 || len > 512 || !app_port || !dport || !my_ip) return 0;
    return udp_send(dst, app_port, dport, data, len);
}
/* (3.4) UDP для программ. port 0 — отпустить */
void net_app_bind(u16 port) { app_port = port; app_h = app_t = 0; }
int net_app_send(u32 dst, u16 port, const void *data, int len)
{
    if (len < 0 || len > 512 || !port) return 0;
    if (!net_local()) return 0;
    if (!my_ip) return 0;                               /* идёт DHCP (адрес на миг 0) — пропустить, чат повторит */
    if (dst == 0xFFFFFFFFu && netmask) dst = (my_ip & netmask) | ~netmask;   /* "всем": broadcast своей сети */
    if (dst == ((my_ip & netmask) | ~netmask)) {        /* ARP для broadcast не нужен */
        static u8 pkt[600];
        tx_lock();
        struct ipv4 *ip = (struct ipv4 *)pkt;
        struct udp *u = (struct udp *)(pkt + sizeof(*ip));
        u->sport = htons(port); u->dport = htons(port); u->len = htons(sizeof(*u) + len); u->csum = 0;
        memcpy(pkt + sizeof(*ip) + sizeof(*u), data, len);
        ip->ver_ihl = 0x45; ip->tos = 0; ip->len = htons(sizeof(*ip) + sizeof(*u) + len);
        ip->id = htons(++ip_id); ip->frag = 0; ip->ttl = 64; ip->proto = 17;
        ip->src = my_ip; ip->dst = dst; ip->csum = 0; ip->csum = checksum(ip, sizeof(*ip));
        eth_send(broadcast, 0x0800, pkt, sizeof(*ip) + sizeof(*u) + len);
        tx_unlock();
        return 1;
    }
    return udp_send(dst, port, port, data, len);
}
int net_app_recv(u32 *src, void *buf, int max)
{
    if (!up && !local_only) return 0;
    net_poll();
    if (app_h == app_t) return 0;
    int l = app_q[app_h].len < max ? app_q[app_h].len : max;
    memcpy(buf, app_q[app_h].d, l);
    *src = app_q[app_h].src;
    app_last_sport = app_q[app_h].sport;
    app_h = (app_h + 1) % APPQ;
    return l;
}

/* Ждать UDP-пакет на порт (ms миллисекунд). Длина или 0 */
static int udp_wait(int ms)
{
    u32 end = timer_ticks() + ms * TIMER_HZ / 1000;
    while (timer_ticks() < end) {
        net_poll();
        if (udp_box_len) return udp_box_len;
        halt();
    }
    return 0;
}

/* ------------------------------------------------------------
   DHCP: DISCOVER -> OFFER -> REQUEST -> ACK
   ------------------------------------------------------------ */
/* (3.3) другая "карта" — Wi-Fi: см. ниже */
static int (*link_send)(const void *f, int len), (*link_recv)(void *f, int max);
struct dhcp {
    u8 op, htype, hlen, hops; u32 xid; u16 secs, flags;
    u32 ciaddr, yiaddr, siaddr, giaddr; u8 chaddr[16];
    u8 sname[64], file[128]; u32 magic; u8 options[312];
} __attribute__((packed));

/* Найти опцию DHCP номер code; адрес её данных или 0 */
static u8 *dhcp_option(struct dhcp *d, int code)    /* (4.5) опция целиком внутри пакета и не короче, чем нужно (адрес — 4 байта) */
{
    u8 *o = d->options, *end = o + sizeof(d->options);
    while (o < end && *o != 255) {
        if (*o == 0) { o++; continue; }
        if (o + 2 > end || o + 2 + o[1] > end) return 0;
        if (*o == code) return o[1] >= (code == 53 ? 1 : 4) ? o + 2 : 0;
        o += 2 + o[1];
    }
    return 0;
}

static struct dhcp dhcp_in;                         /* последний ответ */
static u32 dhcp_xid;
static u32 leased_at, renew_at;                     /* (4.7) адрес выдан на время lease (в тиках таймера; 0 — навсегда) */

/* Отправить просьбу. renew (4.7) — продлить адрес, который уже наш: он идёт в ciaddr, без опций 50 и 54 */
static void dhcp_send(int type, u32 offered, u32 server, int flags, u32 renew)
{
    static struct dhcp d;
    if (type == 1 || renew || !dhcp_xid) net_random((u8 *)&dhcp_xid, 4);
    memset(&d, 0, sizeof(d));
    d.op = 1; d.htype = 1; d.hlen = 6;
    d.xid = dhcp_xid;                               /* (4.5) случайный: чужой не подделает ответ вслепую */
    d.flags = flags;
    d.ciaddr = renew;
    memcpy(d.chaddr, my_mac, 6);
    d.magic = htonl(0x63825363);
    u8 *o = d.options;
    *o++ = 53; *o++ = 1; *o++ = type;               /* тип сообщения */
    if (offered) {                                  /* REQUEST: какой адрес хотим */
        *o++ = 50; *o++ = 4; memcpy(o, &offered, 4); o += 4;
        *o++ = 54; *o++ = 4; memcpy(o, &server, 4); o += 4;
    }
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51;  /* хотим: маску, шлюз, DNS, срок */
    *o++ = 255;
    udp_send(0xFFFFFFFFu, 68, 67, &d, sizeof(d));
}

/* Разобрать ответ в dhcp_in: его тип, 0 — не нам */
static int dhcp_take(const void *data, int len, int want)
{
    memset(&dhcp_in, 0, sizeof(dhcp_in));
    memcpy(&dhcp_in, data, len < (int)sizeof(dhcp_in) ? len : (int)sizeof(dhcp_in));
    if (dhcp_in.op != 2 || dhcp_in.xid != dhcp_xid || memcmp(dhcp_in.chaddr, my_mac, 6)) return 0;
    u8 *m = dhcp_option(&dhcp_in, 53);
    return m ? *m : want;
}

/* Роутер подтвердил (ACK): записать маску, шлюз, DNS и срок */
static void dhcp_apply(void)
{
    u8 *p;
    if ((p = dhcp_option(&dhcp_in, 1))) memcpy(&netmask, p, 4);
    if ((p = dhcp_option(&dhcp_in, 3))) memcpy(&gateway, p, 4);
    if ((p = dhcp_option(&dhcp_in, 6))) memcpy(&dns_server, p, 4);
    u32 s = 0;
    if ((p = dhcp_option(&dhcp_in, 51))) { memcpy(&s, p, 4); s = htonl(s); }
    if (s > 10000000) s = 10000000;                 /* "навсегда" (0xFFFFFFFF) — просто очень долго */
    lease = s * TIMER_HZ;
    leased_at = renew_at = timer_ticks();
}

/* (4.7) Продление, не мешая остальным: с половины срока просим каждую 1/16 срока, ответ придёт в dhcp_renewed.
   Срок вышел, а роутер молчит — адрес больше не наш: сеть "нет", кому нужна — спросит заново (net_init) */
static void dhcp_tick(void)
{
    u32 now = timer_ticks(), t = now - leased_at;
    if (!up || !lease || t < lease / 2) return;
    if (t >= lease) { up = 0; klog("DHCP: the address has expired"); return; }
    if (now - renew_at < lease / 16) return;
    renew_at = now;
    dhcp_send(3, 0, 0, 0, my_ip);
}
static void dhcp_renewed(const void *data, int len)
{
    int m = dhcp_take(data, len, 0);
    if (m == 5 && dhcp_in.yiaddr == my_ip) dhcp_apply();
    else if (m == 5 || m == 6) { up = 0; klog("DHCP: the router took the address back"); }
}

/* (4.5) По Wi-Fi кадры теряются, а широковещательный ответ никто не повторяет: спрашиваем до 5 раз,
   по очереди "ответьте всем" и "ответьте мне". Чужие ответы (в сети есть и другие) пропускаем */
static int dhcp_exchange(int type, u32 offered, u32 server)
{
    int tries = link_send ? 5 : 1;
    for (int t = 0; t < tries; t++) {
        udp_box_port = 68;
        udp_box_len = 0;
        dhcp_send(type, offered, server, t & 1 ? 0 : htons(0x8000), 0);   /* 0x8000 — ответьте всем (broadcast) */
        u32 end = timer_ticks() + 3 * TIMER_HZ;
        while ((int)(end - timer_ticks()) > 0 && udp_wait(500) >= 0) {
            if (!udp_box_len) continue;
            int want = type == 1 ? 2 : 5, m = dhcp_take(udp_box, udp_box_len, want);
            udp_box_len = 0;
            if (m == 6) return 0;                                        /* роутер отказал */
            if (m == want) return 1;
        }
    }
    return 0;
}

/* Какая карта: AMD PCnet или Intel e1000 (с 2.8) */
static const struct nic_ops { int (*init)(void); void (*mac)(u8 *); int (*send)(const void *, int), (*recv)(void *, int); const char *name; } nics[] = {
    { lan_init,   lan_mac,   lan_send,   lan_receive,   0 },                                 /* (4.7) новые Intel и Realtek — модуль; первым: часть этих карт знает и e1000.c, но хуже */
    { vnet_init,  vnet_mac,  vnet_send,  vnet_receive,  "VirtIO" },                          /* (4.7) облако */
    { pcnet_init, pcnet_mac, pcnet_send, pcnet_receive, "AMD PCnet" },
    { e1000_init, e1000_mac, e1000_send, e1000_receive, "Intel PRO/1000 (e1000)" },
    { bcm_init,   bcm_mac,   bcm_send,   bcm_receive,   "Broadcom BCM5906 (tg3)" },          /* (4.4) ноутбуки 2007–2009 — модуль */
    { rtl_init,   rtl_mac,   rtl_send,   rtl_receive,   0 },                                 /* (4.4) Realtek 8139, 8169, 8168, 810x — модуль */
    { unet_init,  unet_mac,  unet_send,  unet_receive,  0 },                                 /* (4.7) адаптер USB или телефон; ищется раньше всех: его подключили нарочно */
};
static const struct nic_ops *nic;
char bcm_diag[128];                                 /* для команды net: что с картой Broadcom (bcm.c) */
/* (3.3) другая "карта" — Wi-Fi (wlan.c в модуле): кадры Ethernet идут через неё */
static const char *link_name;
static int link_gen;                                /* (4.7) меняется, когда сеть переключили: провод <-> Wi-Fi */
static u8 card_mac[6];                              /* MAC провода (у Wi-Fi свой) */
const char *net_card_name(void) { return link_send ? link_name : !nic ? "none" : nic->name ? nic->name : nic == nics ? lan_name() : nic == nics + 6 ? unet_name() : rtl_name(); }
static int raw_init(void)
{
    for (int k = 0; !nic && k < 7; k++) {
        int i = k ? k - 1 : 6;
        if (vio_busy && (i == 2 || i == 3)) continue;        /* их память занял диск VirtIO */
        if (nics[i].init()) { nic = &nics[i]; nic->mac(card_mac); }
    }
    return nic != 0;
}
/* (4.7) адаптер USB появился (1) или его выдернули (0): адрес получим заново */
void net_usb(int on)
{
    static const struct nic_ops *was;
    if (on) { if (nic == nics + 6) return; was = nic; nic = nics + 6; }
    else { if (nic != nics + 6) return; nic = was; }
    if (nic) nic->mac(card_mac);
    if (link_send) return;                           /* сеть идёт по Wi-Fi — не трогаем */
    link_gen++; up = 0; my_ip = 0; arp_count = 0;
    if (nic) memcpy(my_mac, card_mac, 6);
}
/* сама сетевая карта (провод), мимо Wi-Fi: нужна виртуальному роутеру */
int net_raw_send(const void *f, int len) { return raw_init() ? nic->send(f, len) : 0; }
int net_raw_recv(void *f, int max) { return raw_init() ? nic->recv(f, max) : 0; }
int net_raw_mac(u8 mac[6]) { if (!raw_init()) return 0; memcpy(mac, card_mac, 6); return 1; }
/* переключить сеть на Wi-Fi (s, r — функции Wi-Fi) или обратно на провод (s = 0). Адрес получим заново (DHCP) */
void net_use_link(const char *name, const u8 mac[6], int (*s)(const void *, int), int (*r)(void *, int))
{
    link_send = s; link_recv = r; link_name = name; link_gen++;
    if (s && mac) memcpy(my_mac, mac, 6);
    else if (!s && nic) memcpy(my_mac, card_mac, 6);
    up = 0; my_ip = 0;
    arp_count = 0;
}
u32 net_rx_kb, net_tx_kb;                            /* (4.3) трафик для статистики сервера */
static u32 rx_rest, tx_rest;
static int nic_send(const void *f, int len) { tx_rest += len; net_tx_kb += tx_rest >> 10; tx_rest &= 1023; return link_send ? link_send(f, len) : nic->send(f, len); }
static int nic_receive(void *f, int max) { int n = link_recv ? link_recv(f, max) : nic->recv(f, max); if (n > 0) { rx_rest += n; net_rx_kb += rx_rest >> 10; rx_rest &= 1023; } return n; }

/* (3.4) Сеть без DHCP (два компьютера кабелем, сеть без роутера): локальный адрес
   169.254.x.y из MAC — как в Windows и macOS. Только для чата в своей сети:
   для остальных программ сеть по-прежнему "нет" (net_up() == 0). */
int net_local(void)
{
    if (up || local_only) return 1;
    if (net_init()) return 1;
    if (!link_send && !nic) return 0;                       /* сетевой карты нет */
    u8 c = 1 + my_mac[4] % 254, d = my_mac[5] ? (my_mac[5] == 255 ? 254 : my_mac[5]) : 1;
    local_ip = 169 | 254 << 8 | (u32)c << 16 | (u32)d << 24;   /* в сетевом порядке байт */
    my_ip = local_ip;
    netmask = 0x0000FFFF;                                   /* 255.255.0.0 */
    gateway = 0;
    local_only = 1;
    return 1;
}

/* (4.7) Адрес просит только одна задача, остальные ждут её ответа. Раньше погода, Магазин и Wi-Fi просили разом:
   одной роутер отвечал, а другая, не дождавшись, стирала полученный адрес - "подключено", а адрес 0.0.0.0 */
static int net_init1(void);
int net_init(void)
{
    static volatile int owner = -1;
    static u32 failed; static int failed_gen = -1;
    int me = task_current(), waited = 0;
    if (up) return 1;
    if (owner == me) return 0;
    for (;; waited = 1) {
        irq_off();
        if (owner < 0 || !task_alive(owner)) { owner = me; irq_on(); break; }
        irq_on(); sleep_ms(20);
    }
    int r = up;
    if (!r && !(waited && failed_gen == link_gen && timer_ticks() - failed < 2 * TIMER_HZ)) {   /* только что не вышло у другой задачи - не спрашивать по кругу */
        int g = link_gen;
        r = net_init1();
        if (r && g != link_gen) { up = 0; my_ip = 0; r = 0; }          /* пока ждали, сеть переключили: адрес не от неё */
        if (!r) { failed = timer_ticks(); failed_gen = g; }
    }
    owner = -1;
    return r;
}
static int net_init1(void)
{
    if (!link_send) { if (!raw_init()) return 0; memcpy(my_mac, card_mac, 6); }
    lease = 0;
    { u32 a, m, g, d; if (net_static_get(&a, &m, &g, &d)) { my_ip = a; netmask = m; gateway = g; dns_server = d; local_only = 0; up = 1; rs6(); return 1; } }   /* (4.3) ipconf static */
    u32 keep = local_only ? local_ip : 0;                   /* (3.4) не вышло — остаётся локальный адрес */
    my_ip = 0;
    if (!dhcp_exchange(1, 0, 0)) { my_ip = keep; return 0; }          /* DISCOVER */
    u32 offered = dhcp_in.yiaddr;
    u8 *sid = dhcp_option(&dhcp_in, 54);
    u32 server = 0;
    if (sid) memcpy(&server, sid, 4);
    if (!offered || !dhcp_exchange(3, offered, server) || !dhcp_in.yiaddr) { my_ip = keep; return 0; } /* REQUEST */
    local_only = 0;
    my_ip = dhcp_in.yiaddr;
    dhcp_apply();
    up = 1;
    rs6();                                                  /* (4.3) IPv6: спросить префикс у роутера */
    return 1;
}

int net_up(void) { return up; }
u32 net_my_ip(void) { return my_ip; }

/* ------------------------------------------------------------
   DNS: спросить у сервера IP-адрес имени (запись типа A)
   ------------------------------------------------------------ */
static u32 dns_query(const char *name);
/* (4.5) случайные байты для сети: генератор — в модуле; пока его нет — счётчик процессора и время */
void net_random(void *o, int n)
{
    u32 a[10] = { (u32)(unsigned long)o, (u32)n };
    if (crypto_op(0, a) == 1) return;
    static u32 s;
    for (int i = 0; i < n; i++) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); s = (s ^ lo ^ timer_ticks()) * 2654435761u; s ^= s >> 15; ((u8 *)o)[i] = s >> 11; }
}
/* Запомненные адреса: имя -> IP на 5 минут (у страницы бывает много картинок с одного сервера) */
static struct { char name[64]; u32 ip, when; } dns_cache[16];
static int dns_next;
u32 dns_lookup(const char *name)
{
    u32 now = timer_ticks();
    for (int i = 0; i < 16; i++)
        if (dns_cache[i].ip && !strcmp(dns_cache[i].name, name) && now - dns_cache[i].when < 300 * TIMER_HZ) return dns_cache[i].ip;
    for (;;) { irq_off(); if (dns_owner < 0 || !task_alive(dns_owner)) { dns_owner = task_current(); irq_on(); break; } irq_on(); sleep_ms(5); }
    u32 ip = dns_query(name);
    dns_owner = -1;
    if (ip && strlen(name) < 64) {
        int k = dns_next++ & 15;
        ksprintf(dns_cache[k].name, "%s", name);
        dns_cache[k].ip = ip; dns_cache[k].when = now;
    }
    return ip;
}

static u32 dns_query(const char *name)
{
    static u8 q[512];
    int n = 0;
    net_random(q, 4);                         /* (4.5) номер запроса и наш порт — случайные: чужой ответ не подсунуть */
    u16 myport = 49152 + ((q[2] << 8 | q[3]) & 0x3FFF);
    n = 2;
    q[n++] = 0x01; q[n++] = 0x00;               /* "ищи рекурсивно" */
    q[n++] = 0; q[n++] = 1;                     /* 1 вопрос */
    for (int i = 0; i < 6; i++) q[n++] = 0;
    const char *p = name;                       /* имя: "3www7example3com0" */
    while (*p) {
        const char *dot = p;
        while (*dot && *dot != '.') dot++;
        int part = dot - p;
        if (part == 0 || part > 63 || n + part > 12 + 254) return 0;   /* (4.5) имя — не длиннее 253 букв */
        q[n++] = part;
        memcpy(q + n, p, part); n += part;
        p = *dot ? dot + 1 : dot;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;                     /* тип A (IPv4-адрес) */
    q[n++] = 0; q[n++] = 1;                     /* класс IN */
    udp_box_port = myport;
    u8 *r = udp_box;
    int len = 0;
    for (u32 end = timer_ticks() + 3 * TIMER_HZ, first = 1; ; first = 0) {   /* чужие и испорченные ответы — мимо, ждём свой */
        udp_box_len = 0;
        if (first) udp_send(dns_server, myport, 53, q, n);
        int left = (int)(end - timer_ticks());
        if (left <= 0) return 0;
        len = udp_wait(left * (1000 / TIMER_HZ));
        if (len >= n && udp_box_ip == dns_server && udp_box_sport == 53 && r[0] == q[0] && r[1] == q[1] && (r[2] & 0x80) && !memcmp(r + 12, q + 12, n - 12)) break;
    }
    int answers = (r[6] << 8) | r[7];
    int i = 12;
    while (i < len && r[i]) i += r[i] + 1;      /* пропускаем вопрос */
    i += 5;
    for (int a = 0; a < answers && i + 12 <= len; a++) {
        if ((r[i] & 0xC0) == 0xC0) i += 2;      /* имя — ссылкой */
        else { while (i < len && r[i]) i += r[i] + 1; i++; }
        if (i + 10 > len) return 0;
        int type = (r[i] << 8) | r[i + 1];
        int rdlen = (r[i + 8] << 8) | r[i + 9];
        i += 10;
        if (type == 1 && rdlen == 4 && i + 4 <= len) { u32 ip; memcpy(&ip, r + i, 4); return ip; }
        i += rdlen;                             /* это не A (например, CNAME) */
    }
    return 0;
}

/* ------------------------------------------------------------
   NTP: точное время из интернета. Шлём серверу времени 48 байт
   (первый — 0x1B: "версия 3, я клиент"), он отвечает такими же
   48 байтами; в байтах 40..43 — секунды с 1 января 1900 года
   (по Гринвичу, UTC). 1 — получилось.
   ------------------------------------------------------------ */
int net_ntp(u32 server, u32 *secs1900)
{
    static u8 q[48];
    memset(q, 0, 48);
    q[0] = 0x1B;
    udp_box_port = 12300;
    udp_box_len = 0;
    udp_send(server, 12300, 123, q, 48);
    int len = udp_wait(3000);
    u8 *r = udp_box;
    if (len < 48 || udp_box_ip != server || udp_box_sport != 123 || (r[0] & 7) != 4 || !r[1]) return 0;   /* (4.5) ответ — от того, кого спросили, и он сам знает время */
    *secs1900 = (u32)r[40] << 24 | r[41] << 16 | r[42] << 8 | r[43];
    return *secs1900 != 0;
}

/* ------------------------------------------------------------
   ping: эхо-запрос ICMP. Время ответа в мс или -1
   ------------------------------------------------------------ */
int net_ping(u32 ip, int seq)
{
    static u8 pkt[64];
    struct icmp *ic = (struct icmp *)pkt;
    ic->type = 8; ic->code = 0;
    ic->id = htons(0x5258); ic->seq = htons(seq);
    for (int i = sizeof(*ic); i < (int)sizeof(pkt); i++) pkt[i] = 'a' + i % 26;
    ic->csum = 0;
    ic->csum = checksum(pkt, sizeof(pkt));
    ping_wait_seq = seq;
    ping_got = 0;
    u32 start = timer_ticks();
    if (!net_send_ip(ip, 1, pkt, sizeof(pkt))) return -1;
    while (timer_ticks() < start + 2 * TIMER_HZ) {
        net_poll();
        if (ping_got) return (timer_ticks() - start) * 1000 / TIMER_HZ;
        halt();
    }
    return -1;
}

void net_info(u8 *mac, u32 *ip, u32 *gw, u32 *mask, u32 *dns)
{
    memcpy(mac, my_mac, 6);
    *ip = my_ip; *gw = gateway; *mask = netmask; *dns = dns_server;
}
