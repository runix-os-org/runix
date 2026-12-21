/* ruinst: 1.1 | Server panel: all services on one web page - status, start, stop, restart, logs */
/* rxz */
/* ============================================================
   panel — (4.3) единая панель управления сервером. Пакет Магазина.

     panel        http://АДРЕС:8500/  (вход администратора)

   На одной странице:
     - состояние сервера (server status);
     - службы (server service): работает или нет, сколько раз
       поднималась; кнопки «перезапустить», «остановить»,
       «добавить»;
     - ссылки на страницы служб (облако, статистика, чат...);
     - журналы: сервер, cron, ИБП, диск, оповещения, копии.
   Для сервера — сама служба: server service add panel
   ============================================================ */
#include "srv.h"

#define PORT 8500
static char req[4096], pg[60000], out[12000];
static int k;
static void P(const char *s) { int l = slen(s); if (k + l < (int)sizeof pg - 1) { memcpy(pg + k, s, l); k += l; } }
static void PS(const char *codes)                     /* текст Runix -> UTF-8, с экранированием */
{
    static char u[12000];
    to_utf8(codes, u, sizeof u);
    for (const char *s = u; *s; s++) {
        if (*s == '<') P("&lt;"); else if (*s == '>') P("&gt;"); else if (*s == '&') P("&amp;");
        else if (k < (int)sizeof pg - 2) pg[k++] = *s;
    }
}
static int run(const char *cmd)                       /* вывод команды -> out */
{
    char c[260];
    f_unlink("/tmp/.panel.out");
    fmt(c, sizeof c, "%s > /tmp/.panel.out", cmd);
    spawn(c);
    int n = read_file("/tmp/.panel.out", out, sizeof out - 1);
    f_unlink("/tmp/.panel.out");
    if (n < 0) n = 0;
    out[n] = 0;
    for (int i = 0; i < n; i++) if ((u8)out[i] < 32 && out[i] != '\n') out[i] = ' ';   /* цвета консоли */
    return n;
}
/* номер задачи по имени программы из ps; -1 — нет */
static char psout[4000];
static int task_of(const char *name)
{
    int l = slen(name);
    for (char *p = psout; *p; p++) {
        if (p != psout && p[-1] != '\n') continue;
        int id = hnum(p + (*p == ' '));
        const char *q = p; while (*q == ' ' || (*q >= '0' && *q <= '9')) q++;
        while (*q == ' ') q++;
        if (!sncmp(q, name, l) && (q[l] == ' ' || q[l] == '\n' || q[l] == 0) && id > 0) return id;
    }
    return -1;
}

struct link { const char *name; int port; const char *ru, *en; };
static const struct link links[] = {
    { "cloud", 8100, "Облако", "Cloud" }, { "stats", 8300, "Статистика", "Stats" }, { "fileshare", 8000, "Общая папка", "Shared folder" },
    { "chatsrv", 8900, "Чат", "Chat" }, { "media", 8200, "Музыка и видео", "Media" }, { "wake", 8400, "Включить компьютер", "Wake on LAN" },
    { 0, 0, 0, 0 } };
static const char *logs[] = { "/var/server.log", "/var/cron.log", "/var/ups.log", "/var/diskwatch.log", "/var/alerts.log", 0 };

static void page(const char *note, const char *showlog)
{
    char t[600], ip[20];
    my_addr(ip);
    k = 0;
    P("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
    fmt(t, sizeof t, "<title>%s</title>", T("Панель сервера Runix", "Runix server panel")); P(t);
    P("<style>body{font-family:system-ui,sans-serif;background:#f2f4f7;margin:0;color:#223}header{background:#2b5d8a;color:#fff;padding:14px 16px;font-size:19px}"
      "main{padding:12px;max-width:960px;margin:auto}.card{background:#fff;border-radius:10px;padding:12px 14px;margin:10px 0}h3{margin:0 0 8px;font-size:16px}"
      "pre{white-space:pre-wrap;font-size:13px;margin:0;max-height:420px;overflow:auto}table{border-collapse:collapse;width:100%}td{padding:6px 4px;border-top:1px solid #eef1f5}"
      ".on{color:#1a8a3a;font-weight:bold}.off{color:#c03a2b;font-weight:bold}button{border:0;background:#e8eef5;border-radius:7px;padding:6px 10px;cursor:pointer;margin:2px}"
      "input{padding:6px;border:1px solid #ccd;border-radius:6px}.n{background:#e3f4e8;padding:10px;border-radius:8px}a{color:#1d4f7a}.l a{display:inline-block;margin:4px 10px 4px 0}</style></head><body>");
    fmt(t, sizeof t, "<header>%s</header><main>", T("Панель сервера Runix", "Runix server panel")); P(t);
    if (note && *note) { P("<pre class=n>"); PS(note); P("</pre>"); }
    /* состояние */
    run("server");
    fmt(t, sizeof t, "<div class=card><h3>%s</h3><pre>", T("Состояние", "Status")); P(t); PS(out); P("</pre></div>");
    /* службы */
    run("ps"); scpy(psout, out, sizeof psout);
    static char conf[1500];
    int cn = read_file("/etc/server.conf", conf, sizeof conf - 1); if (cn < 0) cn = 0; conf[cn] = 0;
    fmt(t, sizeof t, "<div class=card><h3>%s</h3><table>", T("Службы", "Services")); P(t);
    int any = 0;
    for (char *p = conf; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (!sncmp(p, "service ", 8)) {
            char nm[40]; next_word(p + 8, nm, sizeof nm);
            int id = task_of(nm);
            char un[200]; to_utf8(p + 8, un, sizeof un);
            fmt(t, sizeof t, "<tr><td><b>%S</b></td><td class=%s>%s</td><td style=text-align:right><form method=post style=display:inline>"
                "<input type=hidden name=n value=\"%S\"><button name=a value=restart>%s</button><button name=a value=stop>%s</button></form></td></tr>",
                un, id > 0 ? "on" : "off", id > 0 ? T("работает", "running") : T("не работает", "stopped"), nm,
                T("Перезапустить", "Restart"), T("Убрать", "Remove")); P(t);
            any = 1;
        }
        *e = c; p = c ? e + 1 : e;
    }
    if (!any) { fmt(t, sizeof t, "<tr><td>%s</td></tr>", T("Служб пока нет.", "No services yet.")); P(t); }
    fmt(t, sizeof t, "</table><form method=post style=margin-top:8px><input name=n placeholder=\"%s\"> <button name=a value=add>%s</button></form>"
        "<p style=color:#889;font-size:13px>%s</p></div>",
        T("например: cloud  или  cron", "for example: cloud  or  cron"), T("Добавить службу", "Add a service"),
        T("Служба запускается сама при включении и поднимается, если упала. Сначала её надо поставить из Магазина.", "A service starts by itself at boot and restarts if it stops. Install it from the Store first.")); P(t);
    /* ссылки */
    fmt(t, sizeof t, "<div class=card><h3>%s</h3><div class=l>", T("Страницы служб", "Service pages")); P(t);
    for (int i = 0; links[i].name; i++) if (task_of(links[i].name) > 0) { fmt(t, sizeof t, "<a href=\"http://%s:%d/\">%s</a>", ip, links[i].port, T(links[i].ru, links[i].en)); P(t); }
    fmt(t, sizeof t, "<a href=\"http://%s/admin\">%s</a></div></div>", ip, T("Старая страница управления", "Classic admin page")); P(t);
    /* журналы */
    fmt(t, sizeof t, "<div class=card><h3>%s</h3><div class=l>", T("Журналы", "Logs")); P(t);
    for (int i = 0; logs[i]; i++) { u32 z; if (f_stat(logs[i], &z) == 1) { fmt(t, sizeof t, "<a href=\"/?log=%s\">%s</a>", logs[i] + 5, logs[i] + 5); P(t); } }
    P("</div>");
    if (showlog && *showlog) {
        char path[80]; fmt(path, sizeof path, "/var/%s", showlog);
        int ok = 0; for (int i = 0; logs[i]; i++) if (!sncmp(logs[i], path, 80)) ok = 1;
        static char lb[10000];
        int n = ok ? read_file(path, lb, sizeof lb - 1) : -1;
        if (n > 0) { lb[n] = 0; int from = n > 6000 ? n - 6000 : 0; while (from && lb[from - 1] != '\n') from++; P("<pre>"); PS(lb + from); P("</pre>"); }
    }
    P("</div><p style=color:#889;font-size:13px>Runix</p></main></body></html>");
}

static void handle(void)
{
    int body;
    int n = recv_head(req, sizeof req - 400, &body, 3000);
    if (n <= 0 || body < 0) return;
    if (!basic_ok(req, 0)) { need_login("Runix panel"); return; }
    char method[16], url[100], note[600] = "", lg[40] = "";
    req_line(req, method, url, sizeof url);
    form(query(req), "log", lg, sizeof lg);
    for (char *c = lg; *c; c++) if (*c == '/') *c = 0;
    if (method[0] == 'P') {
        int want = hnum(header(req, "Content-Length"));
        if (want > 300) want = 300;
        n = recv_more(req, n, body + want, 3000); req[n] = 0;
        char a[20], nm8[120], nm[80], cmd[200];
        form(req + body, "a", a, sizeof a); form(req + body, "n", nm8, sizeof nm8);
        from_utf8(nm8, nm, sizeof nm);
        for (char *c = nm; *c; c++) if (*c == '>' || *c == '|' || *c == ';' || *c == '&') *c = ' ';   /* не дать дописать свою команду */
        char first[40]; next_word(nm, first, sizeof first);
        if (first[0] && !sncmp(a, "add", 4)) fmt(cmd, sizeof cmd, "server service add %s", nm);
        else if (first[0] && !sncmp(a, "stop", 5)) fmt(cmd, sizeof cmd, "server service remove %s", first);
        else if (first[0] && !sncmp(a, "restart", 8)) {
            run("ps"); scpy(psout, out, sizeof psout);
            int id = task_of(first);
            if (id > 0) fmt(cmd, sizeof cmd, "kill %d", id); else cmd[0] = 0;
            if (!cmd[0]) scpy(note, T("Она и так не работает — сервер поднимет её за 10 секунд.", "It is not running - the server will start it within 10 seconds."), sizeof note);
        } else cmd[0] = 0;
        if (cmd[0]) {
            run(cmd);
            scpy(note, out, sizeof note);
            if (!sncmp(a, "restart", 8)) { int l = slen(note); fmt(note + l, sizeof note - l, "%s", T("Сервер поднимет её за 10 секунд.", "The server will start it again within 10 seconds.")); }
            status_add(cmd);
        }
    }
    page(note, lg);
    http_head(200, "OK", "text/html; charset=utf-8", k, 0);
    send_all(pg, k);
}

int main(const char *args)
{
    (void)args;
    char ip[20], info[200];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    fmt(info, sizeof info, "%s  http://%s:%d/\n%s", T("Панель:", "Panel:"), ip, PORT, T("Вход: имя и пароль администратора Runix.", "Sign in: the Runix administrator's name and password."));
    status_draw(T("Панель сервера Runix", "Runix server panel"), info);
    for (;;) {
        if (want_stop()) break;
        if (net_listen(PORT, 400)) { handle(); net_close(); status_draw(T("Панель сервера Runix", "Runix server panel"), info); }
        else sleep_ms(30);
    }
    return 0;
}
