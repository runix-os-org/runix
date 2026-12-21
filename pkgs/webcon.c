/* ruinst: 1.2 | Web console: manage the server from a browser - overview, services, logs, terminal (like Cockpit) */
/* rxz */
/* ============================================================
   webcon — (4.3) веб-консоль сервера, как Cockpit в Debian:
   http://СЕРВЕР:9090 из браузера на телефоне или компьютере.

     Обзор       — процессор, память, диск, сеть, упавшие службы
     Службы      — список, запустить / остановить / перезапустить
     Журнал      — journalctl: всё или одна служба, только ошибки
     Терминал    — любая команда Runix, вывод — на странице

   Вход — имя и пароль пользователя Runix (с кодом с телефона —
   пароль и 6 цифр слитно). Каждый работает со СВОИМИ правами:
   обычный пользователь не остановит службу и не прочтёт чужое.
   Запуск: server service add webcon   (порт другой: webcon 9091)
   Снаружи лучше через HTTPS: proxy add ИМЯ 9090 — тогда
   https://ИМЯ/ идёт сюда через шифрованный веб-сервер.
   ============================================================ */
#include "srv.h"

#define OUT "/tmp/.webcon.out"
static int port = 9090;
static char req[8192], page[60000], out8[40000], outr[30000];
static int pn;
static void P(const char *f, ...) { __builtin_va_list ap; __builtin_va_start(ap, f); pn += vfmt(page + pn, sizeof page - pn, f, ap); __builtin_va_end(ap); }

/* команда Runix -> вывод (UTF-8), с правами вошедшего */
static const char *run(const char *cmd)
{
    char c[400];
    f_unlink(OUT);
    int redir = 0; for (const char *q = cmd; *q; q++) if (*q == '>') redir = 1;
    if (redir) scpy(c, cmd, sizeof c);              /* (1.1) сама пишет в файл */
    else fmt(c, sizeof c, "%s > %s", cmd, OUT);
    spawn(c);
    int n = read_file(OUT, outr, sizeof outr - 1);
    if (n < 0) n = 0;
    outr[n] = 0;
    f_unlink(OUT);
    to_utf8(outr, out8, sizeof out8);
    return out8;
}
static int is_admin_user(const char *who) { return sys(SYS_NET, 23, (int)who, 0) == 1; }

static void head(const char *who, const char *tab)
{
    pn = 0;
    P("<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Runix - web console</title><style>"
      "body{margin:0;font:15px system-ui,sans-serif;background:#f4f5f7;color:#222}header{background:#1d2b45;color:#fff;padding:10px 16px;display:flex;gap:18px;align-items:center;flex-wrap:wrap}"
      "header b{font-size:17px}header a{color:#cfd8e8;text-decoration:none}header a.on{color:#fff;border-bottom:2px solid #ffcf3f}header span{margin-left:auto;font-size:13px;color:#cfd8e8}"
      "main{padding:16px;max-width:1000px;margin:auto}.card{background:#fff;border:1px solid #dde;border-radius:8px;padding:14px;margin-bottom:14px}"
      "pre{background:#111;color:#ddd;padding:10px;border-radius:6px;overflow:auto;max-height:60vh;white-space:pre-wrap;font:13px monospace}"
      "table{border-collapse:collapse;width:100%%}td,th{padding:6px;border-bottom:1px solid #eee;text-align:left}"
      ".ok{color:#18803a;font-weight:600}.bad{color:#c0262d;font-weight:600}button,input,select{font:inherit;padding:5px 9px}"
      ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px}.big{font-size:24px;font-weight:600}.bar{height:8px;background:#e6e8ee;border-radius:4px}.bar i{display:block;height:8px;background:#3b6fd8;border-radius:4px}"
      "</style></head><body><header><b>Runix Server</b>");
    const char *tabs[4][2] = { { "/", "Overview" }, { "/svc", "Services" }, { "/log", "Logs" }, { "/term", "Terminal" } };
    for (int i = 0; i < 4; i++) P("<a href='%s'%s>%s</a>", tabs[i][0], !sncmp(tab, tabs[i][0], 9) ? " class=on" : "", tabs[i][1]);
    P("<span>%S%s</span></header><main>", who, is_admin_user(who) ? " (administrator)" : "");
}
static void send_page(void)
{
    P("</main></body></html>");
    http_head(200, "OK", "text/html; charset=utf-8", pn, "Cache-Control: no-store\r\n");
    send_all(page, pn);
}
static void overview(const char *who)
{
    head(who, "/");
    u32 st[8] = { 0 }; sys(SYS_NET, 16, (int)st, 0);
    int cpu = st[1] ? 100 - (int)(st[0] * 100 / st[1]) : 0; if (cpu < 0) cpu = 0;
    int du = st[5] ? (int)((st[5] - st[4]) / (st[5] / 100 + 1)) : 0;
    P("<div class=grid>");
    P("<div class=card>Processor<div class=big>%d%%</div><div class=bar><i style='width:%d%%'></i></div></div>", cpu, cpu);
    P("<div class=card>Disk used<div class=big>%d%%</div><div class=bar><i style='width:%d%%'></i></div>%u of %u MB free</div>", du, du, st[4] / 1024, st[5] / 1024);
    P("<div class=card>Memory<div class=big>%u MB</div>tasks: %u</div>", st[6], st[7]);
    P("<div class=card>Network<div class=big>%u MB</div>received, %u MB sent</div>", st[2] / 1024, st[3] / 1024);
    P("</div>");
    P("<div class=card><b>System</b><pre>%S", run("uptime"));
    P("%S", run("date"));
    P("%S</pre></div>", run("ipconf"));
    const char *f = run("systemctl --failed");
    P("<div class=card><b>Failed services</b><pre>%S</pre></div>", f[0] ? f : "systemctl is not installed (ruinst install systemctl)\n");
    send_page();
}
static void services(const char *who, const char *msg)
{
    head(who, "/svc");
    if (msg[0]) P("<div class=card>%S</div>", msg);
    const char *l = run("systemctl list");
    P("<div class=card><b>Services</b><pre>%S</pre>", l[0] ? l : "systemctl is not installed (ruinst install systemctl)\n");
    if (is_admin_user(who))
        P("<form method=post action='/svc'>Service <input name=n size=12 placeholder='name'> "
          "<button name=a value=start>Start</button> <button name=a value=stop>Stop</button> <button name=a value=restart>Restart</button> "
          "<button name=a value=enable>Enable</button> <button name=a value=disable>Disable</button></form>");
    else P("<p>Only the administrator can start and stop services.</p>");
    P("</div>");
    send_page();
}
static int name_ok(const char *s) { if (!*s || slen(s) > 20) return 0; for (; *s; s++) if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_')) return 0; return 1; }
static void logs(const char *who, const char *q)
{
    char u[24], pr[8], g[60], c[200], gg[60];
    form(q, "u", u, sizeof u); form(q, "p", pr, sizeof pr); form(q, "g", g, sizeof g);
    head(who, "/log");
    P("<div class=card><form>Service <input name=u size=10 value='%S'> <label><input type=checkbox name=p value=err%s> errors only</label> "
      "find <input name=g size=14 value='%S'> <button>Show</button></form></div>", u, pr[0] ? " checked" : "", g);
    int k = fmt(c, sizeof c, "journalctl -n 150");
    if (u[0] && name_ok(u)) k += fmt(c + k, sizeof c - k, " -u %s", u);
    if (pr[0]) k += fmt(c + k, sizeof c - k, " -p err");
    if (g[0]) { from_utf8(g, gg, sizeof gg); int ok = 1; for (char *s = gg; *s; s++) if (*s == ';' || *s == '>' || *s == '|' || *s == '<' || *s == ' ') ok = 0; if (ok) fmt(c + k, sizeof c - k, " -g %s", gg); }
    const char *o = run(c);
    P("<div class=card><pre>%S</pre></div>", o[0] ? o : "journalctl is not installed (ruinst install journalctl)\n");
    send_page();
}
static void term(const char *who, const char *cmd8)
{
    head(who, "/term");
    P("<div class=card><form method=post action='/term'><input name=c style='width:75%%' autofocus value='%S' placeholder='a Runix command, for example: df'> <button>Run</button></form>"
      "<p style='font-size:13px;color:#666'>The command runs with your rights. Commands that need the keyboard or a window do not work here.</p></div>", cmd8);
    if (cmd8[0]) {
        char c[300]; from_utf8(cmd8, c, sizeof c);
        int bad = 0;
        const char *deny[] = { "desk", "runidesk", "snake", "blocks", "paddle", "piano", "edit ", "logout", "lock", "saver", "install", "clean", "sleep", 0 };
        for (int i = 0; deny[i]; i++) if (!sncmp(c, deny[i], slen(deny[i]))) bad = 1;
        if (bad) P("<div class=card>This command needs the screen or the keyboard of the server.</div>");
        else { const char *o = run(c); P("<div class=card><b>$ %S</b><pre>%S</pre></div>", cmd8, o[0] ? o : "(no output)\n"); }
    }
    send_page();
}

int main(const char *args)
{
    int p = 0; for (const char *s = args; *s >= '0' && *s <= '9'; s++) p = p * 10 + *s - '0';
    if (p > 0 && p < 65536) port = p;
    char info[200]; fmt(info, sizeof info, "http://%s:%d", "SERVER", port);
    status_draw(T("Веб-консоль Runix (как Cockpit)", "Runix web console (like Cockpit)"), info);
    char method[8], path[300], who[32], body8[600];
    for (;;) {
        if (!in_bg() && want_stop()) break;
        if (!sys(SYS_NET, 1, port, 1000)) continue;
        int body = 0;
        int n = recv_head(req, sizeof req - 1, &body, 5000);
        if (n <= 0) { sys(SYS_NET, 4, 0, 0); continue; }
        int want = hnum(header(req, "Content-Length"));
        if (body > 0 && want > (int)sizeof req - 1 - body) want = sizeof req - 1 - body;
        if (body > 0 && want > 0) n = recv_more(req, n, body + want, 5000);
        req_line(req, method, path, sizeof path);
        /* вход: любой пользователь Runix (пароль[+код]) */
        const char *a = header(req, "Authorization"); int ok = 0;
        if (a && !sncase(a, "Basic ", 6)) {
            u8 up[160]; int k = b64_decode(a + 6, up, 159); up[k] = 0;
            char *c = (char *)up; while (*c && *c != ':') c++;
            if (*c) { *c = 0; char nm[64], ps[80]; from_utf8((char *)up, nm, 64); from_utf8(c + 1, ps, 80);
                      if (sys(SYS_NET, 14, (int)nm, (int)ps) == 1) { ok = 1; scpy(who, nm[0] ? nm : "admin", sizeof who); } }
        }
        if (!ok) { need_login("Runix web console"); sys(SYS_NET, 4, 0, 0); continue; }
        sys(SYS_NET, 24, (int)who, 0);                      /* дальше — с правами вошедшего */
        body8[0] = 0;
        if (!sncmp(method, "POST", 5) && body > 0) scpy(body8, req + body, sizeof body8);
        const char *q = query(req);
        if (!sncmp(path, "/svc", 4)) {
            char nm[32] = "", ac[16] = "", msg[200] = "";
            if (body8[0]) {
                form(body8, "n", nm, sizeof nm); form(body8, "a", ac, sizeof ac);
                int good = !sncmp(ac, "start", 6) || !sncmp(ac, "stop", 5) || !sncmp(ac, "restart", 8) || !sncmp(ac, "enable", 7) || !sncmp(ac, "disable", 8);
                if (!is_admin_user(who)) scpy(msg, "Only the administrator.", sizeof msg);
                else if (!good || !name_ok(nm)) scpy(msg, "Type the name of a service.", sizeof msg);
                else { char c[80]; fmt(c, sizeof c, "systemctl %s %s", ac, nm); const char *o = run(c); scpy(msg, o[0] ? o : c, sizeof msg); }
            }
            services(who, msg);
        } else if (!sncmp(path, "/log", 4)) logs(who, q);
        else if (!sncmp(path, "/term", 5)) { char c8[300] = ""; if (body8[0]) form(body8, "c", c8, sizeof c8); term(who, c8); }
        else if (!sncmp(path, "/", 2)) overview(who);
        else http_text(404, "Not Found", "text/plain", "not found\n");
        sys(SYS_NET, 24, 0, 0);                             /* снова как служба */
        sys(SYS_NET, 4, 0, 0);
    }
    return 0;
}
