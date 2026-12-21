/* ruinst: 1.1 | DHCP server: Runix gives out addresses in your home network instead of the router */
/* rxz */
/* ============================================================
   dhcpd — (4.3) сервер DHCP, как isc-dhcp-server в Debian.
   Раздаёт компьютерам и телефонам дома адреса, адрес роутера и
   DNS (если стоит adblock — сам Runix: реклама режется у всех).

   ВАЖНО: в сети должен быть ОДИН сервер DHCP. Сначала выключите
   DHCP в роутере, и у самого Runix поставьте постоянный адрес:
       ipconf static 192.168.1.2/24 gw 192.168.1.1 dns 1.1.1.1

     dhcpd setup 192.168.1.100 192.168.1.199   раздавать этот диапазон
     dhcpd router 192.168.1.1                  адрес роутера (шлюз)
     dhcpd dns 192.168.1.2                     DNS для всех (обычно — сам Runix)
     dhcpd fixed AA:BB:CC:DD:EE:FF 192.168.1.50  постоянный адрес устройству
     dhcpd leases                              кому что выдано
     dhcpd                                     работать (службой: systemctl enable dhcpd)
     dhcpd off                                 выключить раздачу
   Настройки — /var/dhcpd.conf, выдачи — /var/dhcpd.leases.
   ============================================================ */
#include "srv.h"

#define CONF "/var/dhcpd.conf"
#define LEASES "/var/dhcpd.leases"
#define LEASE_S 86400
static u32 from_ip, to_ip, router, dns, mask = 0x00FFFFFF, me;
static int on;
static struct { u8 mac[6]; u32 ip, until; char name[24]; } ls[128];
static int nls;
static struct { u8 mac[6]; u32 ip; } fx[32];
static int nfx;

static int ip_parse(const char *s, u32 *ip)
{
    u32 v = 0; int part = 0, x = 0, k = 0;
    for (;; s++) {
        if (*s >= '0' && *s <= '9') { x = x * 10 + *s - '0'; k++; if (x > 255) return 0; continue; }
        if (!k) return 0;
        v |= (u32)x << (part * 8); part++; x = 0; k = 0;
        if (*s == '.' && part < 4) continue;
        break;
    }
    if (part != 4) return 0;
    *ip = v; return 1;
}
static u32 host(u32 ip) { return (ip >> 24) | (ip >> 8 & 0xFF00) | (ip << 8 & 0xFF0000) | (ip << 24); }   /* сетевой порядок -> число */
static u32 net_(u32 h) { return host(h); }
static int mac_parse(const char *s, u8 *m)
{
    for (int i = 0; i < 6; i++) { int a = hexv(s[0]), b = hexv(s[1]); if (a < 0 || b < 0) return 0; m[i] = a * 16 + b; s += 2; if (i < 5) { if (*s != ':' && *s != '-') return 0; s++; } }
    return 1;
}
static void mac_str(const u8 *m, char *o) { fmt(o, 20, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]); }

static void conf_load(void)
{
    static char b[3000];
    me = (u32)sys(SYS_NET, 5, 0, 0);
    from_ip = (me & 0x00FFFFFF) | (100u << 24); to_ip = (me & 0x00FFFFFF) | (199u << 24);
    router = (me & 0x00FFFFFF) | (1u << 24); dns = me; on = 0; nfx = 0;
    int n = read_file(CONF, b, sizeof b - 1);
    if (n <= 0) return;
    b[n] = 0;
    for (const char *p = b; *p; ) {
        char w[12], a[24], c[24];
        const char *q = next_word(p, w, sizeof w); q = next_word(q, a, sizeof a); next_word(q, c, sizeof c);
        if (!sncmp(w, "on", 3)) on = 1;
        else if (!sncmp(w, "range", 6)) { ip_parse(a, &from_ip); ip_parse(c, &to_ip); }
        else if (!sncmp(w, "router", 7)) ip_parse(a, &router);
        else if (!sncmp(w, "dns", 4)) ip_parse(a, &dns);
        else if (!sncmp(w, "fixed", 6) && nfx < 32 && mac_parse(a, fx[nfx].mac) && ip_parse(c, &fx[nfx].ip)) nfx++;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}
static void conf_save(void)
{
    static char b[3000];
    char a[16], c[16], d[16];
    int n = 0;
    ip_str(from_ip, a); ip_str(to_ip, c); n += fmt(b + n, 100, "%srange %s %s\n", on ? "on\n" : "", a, c);
    ip_str(router, a); ip_str(dns, c); n += fmt(b + n, 100, "router %s\ndns %s\n", a, c);
    for (int i = 0; i < nfx; i++) { char m[20]; mac_str(fx[i].mac, m); ip_str(fx[i].ip, d); n += fmt(b + n, 60, "fixed %s %s\n", m, d); }
    write_file(CONF, b, n);
}
static void leases_load(void)
{
    static char b[8000];
    nls = 0;
    int n = read_file(LEASES, b, sizeof b - 1);
    if (n <= 0) return;
    b[n] = 0;
    for (const char *p = b; *p && nls < 128; ) {
        char m[20], a[20], t[12], nm[24];
        const char *q = next_word(p, m, sizeof m); q = next_word(q, a, sizeof a); q = next_word(q, t, sizeof t); next_word(q, nm, sizeof nm);
        if (mac_parse(m, ls[nls].mac) && ip_parse(a, &ls[nls].ip)) { ls[nls].until = hnum(t); scpy(ls[nls].name, nm, 24); nls++; }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}
static void leases_save(void)
{
    static char b[8000];
    int n = 0;
    for (int i = 0; i < nls; i++) { char m[20], a[16]; mac_str(ls[i].mac, m); ip_str(ls[i].ip, a); n += fmt(b + n, 80, "%s %s %u %s\n", m, a, ls[i].until, ls[i].name[0] ? ls[i].name : "-"); }
    write_file(LEASES, b, n);
}
static int taken(u32 ip, const u8 *mac)
{
    if (ip == me || ip == router || ip == dns) return 1;
    for (int i = 0; i < nfx; i++) if (fx[i].ip == ip && memcmp(fx[i].mac, mac, 6)) return 1;
    u32 now = now_unix();
    for (int i = 0; i < nls; i++) if (ls[i].ip == ip && memcmp(ls[i].mac, mac, 6) && ls[i].until > now) return 1;
    return 0;
}
static u32 pick(const u8 *mac, u32 want)
{
    for (int i = 0; i < nfx; i++) if (!memcmp(fx[i].mac, mac, 6)) return fx[i].ip;
    for (int i = 0; i < nls; i++) if (!memcmp(ls[i].mac, mac, 6)) return ls[i].ip;   /* тот же, что был */
    u32 a = host(from_ip), b = host(to_ip);
    if (want && host(want) >= a && host(want) <= b && !taken(want, mac)) return want;
    for (u32 h = a; h <= b; h++) if (!taken(net_(h), mac)) return net_(h);
    u32 now = now_unix(); int old = -1;                /* всё занято — самый давно кончившийся */
    for (int i = 0; i < nls; i++) if (ls[i].until < now && (old < 0 || ls[i].until < ls[old].until)) old = i;
    return old >= 0 ? ls[old].ip : 0;
}
static void remember(const u8 *mac, u32 ip, const char *name)
{
    int k = -1;
    for (int i = 0; i < nls; i++) if (!memcmp(ls[i].mac, mac, 6) || ls[i].ip == ip) { k = i; break; }
    if (k < 0) { if (nls == 128) { k = 0; for (int i = 1; i < nls; i++) if (ls[i].until < ls[k].until) k = i; } else k = nls++; }
    memcpy(ls[k].mac, mac, 6); ls[k].ip = ip; ls[k].until = now_unix() + LEASE_S;
    int j = 0; for (int i = 0; name[i] && j < 23; i++) if (name[i] > ' ' && name[i] < 127) ls[k].name[j++] = name[i];
    ls[k].name[j] = 0;
    leases_save();
}
static u8 *opt(u8 *o, int len, int code, int *ol)
{
    for (int i = 0; i < len; ) {
        if (o[i] == 255) break;
        if (o[i] == 0) { i++; continue; }
        if (i + 1 >= len) break;
        if (o[i] == code) { *ol = o[i + 1]; return o + i + 2; }
        i += 2 + o[i + 1];
    }
    return 0;
}
static void reply(u8 *rq, int type, u32 yi)
{
    static u8 pk[8 + 400];
    u32 *h = (u32 *)pk;
    u8 *d = pk + 8;
    memset(d, 0, 300);
    d[0] = 2; d[1] = 1; d[2] = 6;
    memcpy(d + 4, rq + 4, 4);                           /* xid */
    memcpy(d + 10, rq + 10, 2);                         /* flags */
    memcpy(d + 16, &yi, 4);
    memcpy(d + 20, &me, 4);
    memcpy(d + 28, rq + 28, 16);                        /* MAC */
    d[236] = 99; d[237] = 130; d[238] = 83; d[239] = 99;
    int k = 240;
    d[k++] = 53; d[k++] = 1; d[k++] = type;
    d[k++] = 54; d[k++] = 4; memcpy(d + k, &me, 4); k += 4;
    if (type != 6) {
        u32 lt = LEASE_S; u8 l4[4] = { lt >> 24, lt >> 16, lt >> 8, lt };
        d[k++] = 51; d[k++] = 4; memcpy(d + k, l4, 4); k += 4;
        d[k++] = 1; d[k++] = 4; memcpy(d + k, &mask, 4); k += 4;
        d[k++] = 3; d[k++] = 4; memcpy(d + k, &router, 4); k += 4;
        d[k++] = 6; d[k++] = 4; memcpy(d + k, &dns, 4); k += 4;
    }
    d[k++] = 255;
    if (k < 300) k = 300;
    h[0] = 0xFFFFFFFFu; h[1] = 68;                      /* всем: у клиента ещё нет адреса */
    sys(SYS_NET, 21, (int)pk, k);
}

int main(const char *args)
{
    char w[12], a[24], b[24];
    const char *p = next_word(args, w, sizeof w); p = next_word(p, a, sizeof a); next_word(p, b, sizeof b);
    conf_load();
    if (!sncmp(w, "setup", 6)) {
        if (!ip_parse(a, &from_ip) || !ip_parse(b, &to_ip) || host(from_ip) > host(to_ip)) { puts(T("Так: dhcpd setup 192.168.1.100 192.168.1.199\n", "Usage: dhcpd setup 192.168.1.100 192.168.1.199\n")); return 1; }
        on = 1; conf_save();
        puts(T("Сохранил. Не забудьте выключить DHCP в роутере. Запуск: systemctl enable dhcpd\n", "Saved. Remember to switch DHCP off in the router. Start: systemctl enable dhcpd\n"));
        return 0;
    }
    if (!sncmp(w, "router", 7)) { if (!ip_parse(a, &router)) return 1; conf_save(); puts(T("Сохранил.\n", "Saved.\n")); return 0; }
    if (!sncmp(w, "dns", 4)) { if (!ip_parse(a, &dns)) return 1; conf_save(); puts(T("Сохранил.\n", "Saved.\n")); return 0; }
    if (!sncmp(w, "fixed", 6)) {
        if (nfx >= 32 || !mac_parse(a, fx[nfx].mac) || !ip_parse(b, &fx[nfx].ip)) { puts(T("Так: dhcpd fixed AA:BB:CC:DD:EE:FF 192.168.1.50\n", "Usage: dhcpd fixed AA:BB:CC:DD:EE:FF 192.168.1.50\n")); return 1; }
        nfx++; conf_save(); puts(T("Сохранил.\n", "Saved.\n")); return 0;
    }
    if (!sncmp(w, "off", 4)) { on = 0; conf_save(); puts(T("Раздача выключена.\n", "Switched off.\n")); return 0; }
    if (!sncmp(w, "leases", 7)) {
        leases_load();
        u32 now = now_unix();
        if (!nls) puts(T("Пока никому ничего не выдано.\n", "No leases yet.\n"));
        for (int i = 0; i < nls; i++) { char m[20], ip[16], l[100]; mac_str(ls[i].mac, m); ip_str(ls[i].ip, ip); fmt(l, sizeof l, "%-16s %s  %-20s %s\n", ip, m, ls[i].name, ls[i].until > now ? "active" : "expired"); puts(l); }
        return 0;
    }
    if (w[0]) { puts(T("dhcpd [setup A Б | router IP | dns IP | fixed MAC IP | leases | off]\n", "dhcpd [setup FROM TO | router IP | dns IP | fixed MAC IP | leases | off]\n")); return 1; }
    if (!on) { puts(T("Сначала: dhcpd setup 192.168.1.100 192.168.1.199 (и выключите DHCP в роутере)\n", "First: dhcpd setup 192.168.1.100 192.168.1.199 (and switch DHCP off in the router)\n")); return 1; }
    leases_load();
    if (!sys(SYS_NET, 9, 67, 0)) { puts(T("Порт 67 занят.\n", "Port 67 is busy.\n")); return 1; }
    char info[120], f1[16], f2[16];
    ip_str(from_ip, f1); ip_str(to_ip, f2);
    fmt(info, sizeof info, "%s %s - %s", T("Раздаю адреса", "Giving out"), f1, f2);
    status_draw("DHCP", info);
    static u8 in[4 + 600];
    for (;;) {
        if (!in_bg() && want_stop()) break;
        int n = sys(SYS_NET, 11, (int)in, sizeof in);
        if (n < 240) { sleep_ms(30); continue; }
        u8 *d = in + 4;
        if (d[0] != 1 || d[236] != 99 || d[239] != 99) continue;
        int ol; u8 *t = opt(d + 240, n - 240, 53, &ol);
        if (!t) continue;
        u8 mac[6]; memcpy(mac, d + 28, 6);
        char name[24] = ""; u8 *hn = opt(d + 240, n - 240, 12, &ol);
        if (hn) { int k = ol < 23 ? ol : 23; memcpy(name, hn, k); name[k] = 0; }
        u32 want = 0; u8 *rq = opt(d + 240, n - 240, 50, &ol);
        if (rq && ol == 4) memcpy(&want, rq, 4);
        if (!want) memcpy(&want, d + 12, 4);           /* ciaddr — продлевает свой */
        char m[20], ip[16], l[120]; mac_str(mac, m);
        if (*t == 1) {                                  /* DISCOVER */
            u32 yi = pick(mac, want);
            if (!yi) { status_add(T("адреса кончились!", "out of addresses!")); continue; }
            reply(d, 2, yi);
        } else if (*t == 3) {                           /* REQUEST */
            u8 *sid = opt(d + 240, n - 240, 54, &ol);
            if (sid && ol == 4 && memcmp(sid, &me, 4)) continue;   /* выбрали другой сервер */
            u32 yi = pick(mac, want);
            if (!yi || (want && yi != want)) { reply(d, 6, 0); continue; }   /* NAK: начни сначала */
            reply(d, 5, yi);
            remember(mac, yi, name);
            ip_str(yi, ip); fmt(l, sizeof l, "%s -> %s %s", m, ip, name); status_add(l);
        } else if (*t == 7) {                           /* RELEASE */
            for (int i = 0; i < nls; i++) if (!memcmp(ls[i].mac, mac, 6)) { ls[i].until = 0; leases_save(); }
        }
    }
    sys(SYS_NET, 9, 0, 0);
    return 0;
}
