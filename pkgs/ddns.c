/* ruinst: 1.2 | Dynamic DNS: reach your server from outside home by a name (DuckDNS, Dynu, No-IP and others) */
/* rxz */
/* ============================================================
   ddns — (4.3) доступ к серверу не только из дома. Пакет Магазина.

   У дома обычно «плавающий» адрес в интернете — сегодня один,
   завтра другой. ddns раз в 10 минут узнаёт этот адрес и, если
   он сменился, сообщает службе имён — и имя вроде
   myrunix.duckdns.org всегда ведёт к вашему серверу.

     ddns duckdns ИМЯ ТОКЕН     DuckDNS (бесплатно, duckdns.org):
                                ИМЯ — без .duckdns.org
     ddns url АДРЕС             любая другая служба: её адрес
                                обновления; {ip} заменится адресом
                                (Dynu, No-IP, FreeDNS дают такой)
     ddns                       работать (для сервера — службой:
                                server service add ddns)
     ddns now                   обновить сейчас

   Чтобы снаружи было видно облако или сайт, в роутере нужно
   открыть порт («проброс портов» / port forwarding) на адрес этого
   Runix: например 8100 для облака. Открывайте только то, что
   нужно, и ставьте хорошие пароли (их подбор Runix блокирует).
   Настройки — /var/ddns.conf, журнал — /var/ddns.log.
   ============================================================ */
#include "srv.h"

static char kind[16], a[200], b[100], last_ip[20];
static char resp[4000];

static void conf_load(void)
{
    char c[500];
    int n = read_file("/var/ddns.conf", c, sizeof c - 1);
    if (n <= 0) return;
    c[n] = 0;
    for (int i = 0; i < n; i++) if (c[i] == '\n' || c[i] == '\r') c[i] = ' ';
    const char *p = next_word(c, kind, sizeof kind);
    p = next_word(p, a, sizeof a); p = next_word(p, b, sizeof b); next_word(p, last_ip, sizeof last_ip);
    if (!sncmp(b, "-", 2)) b[0] = 0;
    if (!sncmp(last_ip, "-", 2)) last_ip[0] = 0;
}
static void conf_save(void)
{
    char c[500];
    int n = fmt(c, sizeof c, "%s %s %s %s\n", kind, a, b[0] ? b : "-", last_ip[0] ? last_ip : "-");
    write_file("/var/ddns.conf", c, n);
}
static void log_line(const char *s)
{
    static char lb[6000];
    int n = read_file("/var/ddns.log", lb, sizeof lb - 200);
    if (n < 0) n = 0;
    if (n > 5000) { int cut = n - 3000; while (cut < n && lb[cut] != '\n') cut++; memmove(lb, lb + cut + 1, n - cut - 1); n -= cut + 1; }
    char st[24]; log_stamp(st);
    n += fmt(lb + n, 200, "%s %s\n", st, s);
    write_file("/var/ddns.log", lb, n);
}
static int get(const char *url)                       /* https/http GET -> resp; длина или -1 */
{
    unsigned bm[2] = { (unsigned)resp, sizeof resp - 1 };
    int n = sys(SYS_NET, 8, (int)url, (int)bm);
    if (n < 0) return -1;
    if (n > (int)sizeof resp - 1) n = sizeof resp - 1;
    resp[n] = 0;
    return n;
}
/* узнать свой адрес в интернете */
static int public_ip(char *ip)
{
    static const char *svc[] = { "https://api.ipify.org", "https://ifconfig.me/ip", "https://icanhazip.com", 0 };
    for (int i = 0; svc[i]; i++) {
        if (get(svc[i]) <= 0) continue;
        int k = 0, dots = 0;
        for (const char *p = resp; *p && k < 15; p++) { if ((*p >= '0' && *p <= '9') || *p == '.') { ip[k++] = *p; if (*p == '.') dots++; } else if (k) break; }
        ip[k] = 0;
        if (dots == 3 && k >= 7) return 1;
    }
    return 0;
}
static int update(int force)
{
    char ip[20], url[600], m[300];
    if (!kind[0]) { puts(T("Сначала: ddns duckdns ИМЯ ТОКЕН  или  ddns url АДРЕС\n", "First: ddns duckdns NAME TOKEN  or  ddns url ADDRESS\n")); return 0; }
    if (!public_ip(ip)) { status_add(T("не узнал свой адрес (нет интернета?)", "could not get my address (no internet?)")); return 0; }
    if (!force && !sncmp(ip, last_ip, 20)) return 1;
    if (!sncmp(kind, "duckdns", 8)) fmt(url, sizeof url, "https://www.duckdns.org/update?domains=%s&token=%s&ip=%s", a, b, ip);
    else {                                              /* {ip} -> адрес */
        int k = 0;
        for (const char *p = a; *p && k < (int)sizeof url - 20; ) {
            if (!sncmp(p, "{ip}", 4)) { for (const char *q = ip; *q; q++) url[k++] = *q; p += 4; }
            else url[k++] = *p++;
        }
        url[k] = 0;
    }
    int n = get(url);
    int ok = n > 0 && (sncmp(kind, "duckdns", 8) || !sncmp(resp, "OK", 2));
    for (int i = 0; resp[i]; i++) if (resp[i] == '\n' || resp[i] == '\r') { resp[i] = 0; break; }
    if (n > 0 && slen(resp) > 60) resp[60] = 0;
    fmt(m, sizeof m, "%s %s (%s)", ok ? T("адрес обновлён:", "address updated:") : T("НЕ обновлён:", "NOT updated:"), ip, n > 0 ? resp : T("нет ответа", "no answer"));
    status_add(m); log_line(m);
    if (ok) { scpy(last_ip, ip, sizeof last_ip); conf_save(); }
    return ok;
}

int main(const char *args)
{
    char w[20];
    conf_load();
    const char *p = next_word(args, w, sizeof w);
    if (!sncmp(w, "duckdns", 8)) {
        p = next_word(p, a, sizeof a); next_word(p, b, sizeof b);
        for (int i = 0; a[i]; i++) if (a[i] == '.') { a[i] = 0; break; }      /* myname.duckdns.org -> myname */
        if (!a[0] || !b[0]) { puts(T("Так: ddns duckdns ИМЯ ТОКЕН\n", "Usage: ddns duckdns NAME TOKEN\n")); return 1; }
        scpy(kind, "duckdns", sizeof kind); last_ip[0] = 0; conf_save();
        puts(T("Сохранил. Обновить сейчас: ddns now\n", "Saved. Update now: ddns now\n"));
        return 0;
    }
    if (!sncmp(w, "url", 4)) {
        next_word(p, a, sizeof a);
        if (sncmp(a, "http", 4)) { puts(T("Так: ddns url https://...{ip}...\n", "Usage: ddns url https://...{ip}...\n")); return 1; }
        scpy(kind, "url", sizeof kind); b[0] = 0; last_ip[0] = 0; conf_save();
        puts(T("Сохранил. Обновить сейчас: ddns now\n", "Saved. Update now: ddns now\n"));
        return 0;
    }
    if (!sncmp(w, "now", 4)) { int ok = update(1); puts(nlines ? lines[nlines - 1] : ""); puts("\n"); return ok ? 0 : 1; }
    char info[300];
    fmt(info, sizeof info, "%s %s%s   %s %s", T("Служба:", "Service:"), kind[0] ? kind : "-", !sncmp(kind, "duckdns", 8) ? "" : "",
        T("адрес сейчас:", "address now:"), last_ip[0] ? last_ip : "?");
    if (!sncmp(kind, "duckdns", 8)) { char t[300]; fmt(t, sizeof t, "%s  (%s.duckdns.org)", info, a); scpy(info, t, sizeof info); }
    status_draw(T("Имя для сервера (DDNS)", "Server name (DDNS)"), info);
    u32 last = 0;
    for (;;) {
        if (want_stop()) break;
        if (last && (u32)ticks() - last < 60000) { sleep_ms(500); continue; }   /* раз в 10 минут */
        last = (u32)ticks() | 1;
        update(0);
        status_draw(T("Имя для сервера (DDNS)", "Server name (DDNS)"), info);
    }
    return 0;
}
