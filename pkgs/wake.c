/* ruinst: 1.2 | Wake on LAN: turn on sleeping computers over the network - from the console or a phone */
/* rxz */
/* ============================================================
   wake — (4.3) включение по сети (Wake-on-LAN). Пакет Магазина.

     wake add ИМЯ МАК      запомнить компьютер (МАК: 00:11:22:33:44:55)
     wake ИМЯ              разбудить его
     wake 00:11:22:33:44:55  разбудить по адресу
     wake list             кто запомнен
     wake remove ИМЯ       забыть
     wake web              страница с кнопками: http://АДРЕС:8400/
                           (с телефона; вход администратора)

   Как работает: в сеть уходит «волшебный пакет» (6 раз FF и 16 раз
   МАК-адрес). У спящего компьютера в BIOS/UEFI должно быть включено
   «Wake on LAN» (Power On by PCI-E / LAN), и он должен быть
   подключён проводом. Список — /var/wake.conf.
   ============================================================ */
#include "srv.h"

#define PORT 8400
static char list[2000];
static int list_n;

static int parse_mac(const char *s, u8 *m)
{
    for (int i = 0; i < 6; i++) {
        int a = hexv(s[0]), b = hexv(s[1]);
        if (a < 0 || b < 0) return 0;
        m[i] = (u8)(a * 16 + b); s += 2;
        if (i < 5) { if (*s != ':' && *s != '-') return 0; s++; }
    }
    return *s == 0 || *s == ' ' || *s == '\n' || *s == '\r';
}
static int magic(const u8 *m)
{
    u8 p[102];
    for (int i = 0; i < 6; i++) p[i] = 0xFF;
    for (int k = 0; k < 16; k++) memcpy(p + 6 + k * 6, m, 6);
    int ok = 0;
    for (int t = 0; t < 3; t++) { ok |= udp_send(UDP_ALL, 9, p, sizeof p); ok |= udp_send(UDP_ALL, 7, p, sizeof p); sleep_ms(50); }
    return ok;
}
static void load(void) { list_n = read_file("/var/wake.conf", list, sizeof list - 1); if (list_n < 0) list_n = 0; list[list_n] = 0; }
/* имя -> МАК (строка) из списка; 1 — нашли */
static void cut_nl(char *s) { for (; *s; s++) if (*s == '\n' || *s == '\r') { *s = 0; break; } }
static int find(const char *name, char *mac)
{
    for (char *p = list; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char n[40], m[40]; const char *q = next_word(p, n, sizeof n); next_word(q, m, sizeof m); cut_nl(n); cut_nl(m);
        if (n[0] && !sncmp(n, name, 40)) { if (mac) scpy(mac, m, 40); return 1; }
        p = *e ? e + 1 : e;
    }
    return 0;
}
static void save(void) { write_file("/var/wake.conf", list, list_n); }
static int wake_name(const char *what, char *msg)
{
    char mac[40]; u8 m[6];
    if (!find(what, mac)) scpy(mac, what, sizeof mac);
    if (!parse_mac(mac, m)) { fmt(msg, 160, "%s %s", T("Не знаю такого компьютера:", "Unknown computer:"), what); return 0; }
    if (!magic(m)) { fmt(msg, 160, "%s", T("Не удалось отправить (нет сети?)", "Could not send (no network?)")); return 0; }
    fmt(msg, 160, "%s %s (%s)", T("Разбудил:", "Woke up:"), what, mac);
    return 1;
}

static char req[4096];
static void web_page(const char *note)
{
    static char pg[12000];
    int k = fmt(pg, sizeof pg, "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>%s</title>"
        "<style>body{font-family:system-ui,sans-serif;background:#f2f4f7;margin:0}header{background:#2b5d8a;color:#fff;padding:14px 16px;font-size:19px}main{padding:12px;max-width:600px;margin:auto}"
        "form{margin:8px 0}button{width:100%%;padding:16px;font-size:18px;border:0;border-radius:10px;background:#fff;text-align:left}button small{color:#889;display:block;font-size:13px}"
        ".n{background:#e3f4e8;padding:10px;border-radius:8px}</style></head><body><header>%s</header><main>",
        T("Включить компьютер", "Wake a computer"), T("Включить компьютер по сети", "Wake a computer over the network"));
    if (note && *note) { char u[300]; to_utf8(note, u, sizeof u); k += fmt(pg + k, sizeof pg - k, "<p class=n>%S</p>", u); }
    int cnt = 0;
    for (char *p = list; *p && k < (int)sizeof pg - 600; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char n[40], m[40], un[100]; const char *q = next_word(p, n, sizeof n); next_word(q, m, sizeof m); cut_nl(n); cut_nl(m);
        if (n[0]) { to_utf8(n, un, sizeof un); k += fmt(pg + k, sizeof pg - k, "<form method=post><input type=hidden name=w value=\"%S\"><button>⏻ %S<small>%s</small></button></form>", un, un, m); cnt++; }
        p = *e ? e + 1 : e;
    }
    if (!cnt) k += fmt(pg + k, sizeof pg - k, "<p>%s</p>", T("Список пуст. На Runix: wake add ИМЯ МАК", "The list is empty. On Runix: wake add NAME MAC"));
    k += fmt(pg + k, sizeof pg - k, "</main></body></html>");
    http_head(200, "OK", "text/html; charset=utf-8", k, 0);
    send_all(pg, k);
}
static void web(void)
{
    char ip[20], info[200];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    fmt(info, sizeof info, "%s  http://%s:%d/", T("Кнопки:", "Buttons:"), ip, PORT);
    status_draw(T("Включение по сети", "Wake on LAN"), info);
    for (;;) {
        if (want_stop()) break;
        if (!net_listen(PORT, 400)) { sleep_ms(30); continue; }
        int body;
        int n = recv_head(req, sizeof req - 200, &body, 3000);
        if (n > 0 && body >= 0) {
            if (!basic_ok(req, 0)) need_login("Runix wake");
            else {
                char method[16], url[100], msg[160] = "";
                req_line(req, method, url, sizeof url);
                load();
                if (method[0] == 'P') {
                    int want = hnum(header(req, "Content-Length"));
                    if (want > 150) want = 150;
                    n = recv_more(req, n, body + want, 3000); req[n] = 0;
                    char w[100], cw[60];
                    form(req + body, "w", w, sizeof w);
                    from_utf8(w, cw, sizeof cw);
                    wake_name(cw, msg);
                    status_add(msg);
                    status_draw(T("Включение по сети", "Wake on LAN"), info);
                }
                web_page(msg);
            }
        }
        net_close();
    }
}

int main(const char *args)
{
    char w[60], a[60], b[60], msg[200];
    load();
    const char *p = next_word(args, w, sizeof w);
    if (!w[0] || !sncmp(w, "list", 5)) {
        if (!list_n) puts(T("Список пуст. Запомнить: wake add ИМЯ 00:11:22:33:44:55\n", "The list is empty. Add: wake add NAME 00:11:22:33:44:55\n"));
        else puts(list);
        puts(T("wake ИМЯ — разбудить, wake web — кнопки для телефона\n", "wake NAME - wake it, wake web - buttons for a phone\n"));
        return 0;
    }
    if (!sncmp(w, "add", 4)) {
        p = next_word(p, a, sizeof a); next_word(p, b, sizeof b);
        u8 m[6];
        if (!a[0] || !parse_mac(b, m)) { puts(T("Так: wake add ИМЯ 00:11:22:33:44:55\n", "Usage: wake add NAME 00:11:22:33:44:55\n")); return 1; }
        if (find(a, 0)) { puts(T("Такое имя уже есть.\n", "This name is already there.\n")); return 1; }
        list_n += fmt(list + list_n, sizeof list - list_n, "%s %s\n", a, b);
        save();
        puts(T("Запомнил.\n", "Saved.\n"));
        return 0;
    }
    if (!sncmp(w, "remove", 7)) {
        next_word(p, a, sizeof a);
        int o = 0, found = 0;
        for (char *q = list; *q; ) {
            char *e = q; while (*e && *e != '\n') e++;
            int len = e - q + (*e ? 1 : 0);
            char n[40]; next_word(q, n, sizeof n); cut_nl(n);
            if (!sncmp(n, a, 40)) found = 1; else { memmove(list + o, q, len); o += len; }
            q += len;
        }
        list_n = o; save();
        puts(found ? T("Забыл.\n", "Removed.\n") : T("Такого нет.\n", "Not found.\n"));
        return 0;
    }
    if (!sncmp(w, "web", 4)) { web(); return 0; }
    int ok = wake_name(w, msg);
    puts(msg); puts("\n");
    return ok ? 0 : 1;
}
