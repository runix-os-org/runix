/* ruinst: 1.1 | Ad blocker for the whole home network (like Pi-hole): Runix becomes the DNS server */
/* rxz */
/* ============================================================
   adblock — (4.3) блокировщик рекламы для всей сети. Пакет Магазина.

     adblock              работать: DNS-сервер на порту 53
     adblock add САЙТ     блокировать ещё (и все его поддомены)
     adblock allow САЙТ   не блокировать (снять из списка)
     adblock list         свой список

   Как включить дома: в настройках роутера (DHCP → DNS-сервер)
   впишите адрес этого Runix — тогда реклама пропадёт на всех
   телефонах и компьютерах. Или только на одном телефоне:
   Wi-Fi → эта сеть → DNS → вручную → адрес Runix.

   Как работает: телефон спрашивает «где ads.example.com?»;
   рекламный — отвечаем «нигде» (0.0.0.0), обычный — узнаём
   адрес и отвечаем. Спрашивают не адрес IPv4 (IPv6 и прочее) —
   отвечаем «нет такого», и телефон спросит IPv4.
   Список — встроенный (известные рекламные и следящие сайты) и
   свой: /var/adblock.txt. Для сервера — службой:
   server service add adblock
   ============================================================ */
#include "srv.h"

static const char *builtin[] = {
    "doubleclick.net", "googlesyndication.com", "googleadservices.com", "google-analytics.com", "googletagmanager.com",
    "googletagservices.com", "adservice.google.com", "pagead2.googlesyndication.com", "app-measurement.com",
    "adnxs.com", "adsrvr.org", "advertising.com", "taboola.com", "outbrain.com", "criteo.com", "criteo.net",
    "scorecardresearch.com", "quantserve.com", "moatads.com", "rubiconproject.com", "pubmatic.com", "openx.net",
    "casalemedia.com", "smartadserver.com", "yieldmo.com", "media.net", "amazon-adsystem.com", "ads.yahoo.com",
    "adform.net", "bidswitch.net", "mathtag.com", "zedo.com", "popads.net", "propellerads.com", "exoclick.com",
    "adcolony.com", "unityads.unity3d.com", "applovin.com", "mopub.com", "inmobi.com", "chartboost.com", "vungle.com",
    "facebook.net", "ads.tiktok.com", "analytics.tiktok.com", "an.yandex.ru", "mc.yandex.ru", "adfox.ru", "ads.vk.com",
    "top-fwz1.mail.ru", "hotjar.com", "mixpanel.com", "segment.io", "branch.io", "appsflyer.com", "adjust.com",
    "crashlytics.com", "flurry.com", "ad.doubleclick.net", "adsafeprotected.com", "2mdn.net", 0 };
static char mine[4000];
static int mine_n;
static u32 asked, blocked;

static void load(void) { mine_n = read_file("/var/adblock.txt", mine, sizeof mine - 1); if (mine_n < 0) mine_n = 0; mine[mine_n] = 0; }
/* name — это сайт d или его поддомен? */
static int under(const char *name, const char *d, int dl)
{
    int nl = slen(name);
    if (nl < dl || sncase(name + nl - dl, d, dl)) return 0;
    return nl == dl || name[nl - dl - 1] == '.';
}
static int is_blocked(const char *name)
{
    for (int i = 0; builtin[i]; i++) if (under(name, builtin[i], slen(builtin[i]))) return 1;
    for (char *p = mine; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        int l = e - p; while (l && (p[l - 1] == '\r' || p[l - 1] == ' ')) l--;
        if (l > 0 && *p != '#' && *p != '!' && under(name, p, l)) return 1;
        p = *e ? e + 1 : e;
    }
    return 0;
}

/* разобрать вопрос: имя, тип; *qend — конец вопроса; 0 — не вопрос */
static int question(const u8 *m, int n, char *name, int *qtype, int *qend)
{
    if (n < 17 || (m[2] & 0x80) || m[4] != 0 || m[5] != 1) return 0;   /* это не вопрос / не один вопрос */
    int i = 12, k = 0;
    while (i < n && m[i]) {
        int l = m[i++];
        if (l > 63 || i + l > n || k + l + 1 > 250) return 0;
        if (k) name[k++] = '.';
        for (int j = 0; j < l; j++) { u8 c = m[i + j]; name[k++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
        i += l;
    }
    name[k] = 0;
    if (i + 5 > n) return 0;
    *qtype = m[i + 1] << 8 | m[i + 2];
    *qend = i + 5;
    return 1;
}

int main(const char *args)
{
    char w[100], a[100], m[300];
    load();
    const char *p = next_word(args, w, sizeof w);
    if (!sncmp(w, "add", 4) || !sncmp(w, "allow", 6)) {
        next_word(p, a, sizeof a);
        for (char *c = a; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        if (!a[0] || !sncmp(a, "http", 4)) { puts(T("Так: adblock add ads.example.com  (без http://)\n", "Usage: adblock add ads.example.com  (without http://)\n")); return 1; }
        int o = 0, had = 0;
        for (char *q = mine; *q; ) {                              /* убрать, если уже был */
            char *e = q; while (*e && *e != '\n') e++;
            int len = e - q + (*e ? 1 : 0);
            if (e - q == slen(a) && !sncmp(q, a, e - q)) had = 1; else { memmove(mine + o, q, len); o += len; }
            q += len;
        }
        mine_n = o;
        if (w[1] == 'd') { if (mine_n + slen(a) + 2 < (int)sizeof mine) mine_n += fmt(mine + mine_n, sizeof mine - mine_n, "%s\n", a); }
        write_file("/var/adblock.txt", mine, mine_n);
        if (w[1] == 'd') puts(T("Добавил.\n", "Added.\n"));
        else { int bi = 0; for (int i = 0; builtin[i]; i++) if (!sncmp(builtin[i], a, 100)) bi = 1;
               puts(had ? T("Убрал из списка.\n", "Removed from the list.\n") : bi ? T("Этот сайт во встроенном списке — его не снять.\n", "This site is in the built-in list - it can not be removed.\n") : T("Его и не было в списке.\n", "It was not in the list.\n")); }
        return 0;
    }
    if (!sncmp(w, "list", 5)) {
        puts(mine_n ? mine : T("Свой список пуст (встроенный работает всегда).\n", "Your list is empty (the built-in one always works).\n"));
        return 0;
    }
    if (!udp_bind(53)) { puts(T("Порт 53 занят другой программой (только одна может слушать UDP).\n", "Port 53 is taken by another program (only one may listen to UDP).\n")); return 1; }
    char ip[20], info[300];
    my_addr(ip);
    fmt(info, sizeof info, "%s %s\n%s", T("DNS-сервер:", "DNS server:"), ip, T("Впишите этот адрес как DNS в роутере или телефоне.", "Put this address as the DNS server in the router or phone."));
    status_draw(T("Блокировщик рекламы", "Ad blocker"), info);
    static u8 q[520], r[520];
    u32 shown = 0;
    for (;;) {
        if (want_stop()) break;
        unsigned src;
        int n = udp_recv(&src, q, 512);
        if (n <= 0) { sleep_ms(10); continue; }
        int sport = udp_last_port();
        char name[256]; int qt, qe;
        if (!question(q, n, name, &qt, &qe)) continue;
        asked++;
        memcpy(r, q, qe);
        r[2] = 0x81; r[3] = 0x80;                                  /* ответ, рекурсия есть */
        r[6] = r[7] = r[8] = r[9] = r[10] = r[11] = 0;
        int len = qe, bl = is_blocked(name);
        u32 addr = 0;
        if (bl) { blocked++; if (qt == 1) addr = 0; }
        else if (qt == 1) {
            addr = (u32)sys(SYS_NET, 6, (int)name, 0);
            if (!addr) r[3] = 0x83;                                /* нет такого (NXDOMAIN) */
        }
        if (qt == 1 && (bl || addr)) {                             /* одна запись A: имя — ссылка на вопрос (0xC00C) */
            u8 *x = r + len;
            x[0] = 0xC0; x[1] = 12; x[2] = 0; x[3] = 1; x[4] = 0; x[5] = 1;
            u32 ttl = bl ? 3600 : 300;
            x[6] = ttl >> 24; x[7] = ttl >> 16; x[8] = ttl >> 8; x[9] = ttl;
            x[10] = 0; x[11] = 4;
            x[12] = addr & 255; x[13] = addr >> 8 & 255; x[14] = addr >> 16 & 255; x[15] = addr >> 24;
            len += 16; r[7] = 1;
        }
        udp_reply(src, sport, r, len);
        if (bl) { fmt(m, sizeof m, "%s %s", T("блок:", "blocked:"), name); status_add(m); }
        if ((u32)ticks() - shown > 200 || bl) {
            shown = (u32)ticks();
            char inf2[400]; fmt(inf2, sizeof inf2, "%s\n%s %u, %s %u", info, T("вопросов:", "questions:"), asked, T("заблокировано:", "blocked:"), blocked);
            status_draw(T("Блокировщик рекламы", "Ad blocker"), inf2);
        }
    }
    udp_bind(0);
    return 0;
}
