/* ruinst: 1.1 | Chat server: a chat room for friends through the internet - they only need a browser */
/* rxz */
/* ============================================================
   chatsrv — (4.3) сервер чата. Пакет Магазина.

     chatsrv              комната чата на порту 8900
     chatsrv ПАРОЛЬ       комната с паролем (его вводят один раз)

   Друзья открывают в браузере http://АДРЕС:8900/ — с телефона,
   Mac, Windows или Runix. Через интернет: в роутере
   "проброс портов" (port forwarding) 8900 -> адрес Runix, и
   друзьям — внешний адрес роутера (его показывают сайты вроде
   "мой IP").
   Сообщения хранятся в /var/chat.txt (последние 200 видно всем,
   кто зайдёт).
   Страница обновляется сама (каждые 2 с, без JavaScript — тоже,
   кнопкой "Обновить").
   ============================================================ */
#include "srv.h"

#define PORT 8900
#define MAXMSG 200
struct msg { u32 id, time; char name[24], text[300]; };   /* в UTF-8 */
static struct msg msgs[MAXMSG];
static int nmsg;
static u32 next_id = 1;
static char pass[64];
static char req[6000];
static int req_n, body_at, served;
static char page[90000];
static int pk;

static void P(const char *s) { int l = slen(s); if (pk + l < (int)sizeof page - 1) { memcpy(page + pk, s, l); pk += l; page[pk] = 0; } }
static void save(void)
{
    static char b[80000];
    int k = 0;
    for (int i = 0; i < nmsg && k < (int)sizeof b - 400; i++)
        k += fmt(b + k, sizeof b - k, "%u\t%u\t%s\t%s\n", msgs[i].id, msgs[i].time, msgs[i].name, msgs[i].text);
    write_file("/var/chat.txt", b, k);
}
static void load(void)
{
    static char b[80000];
    int n = read_file("/var/chat.txt", b, sizeof b - 1);
    if (n <= 0) return;
    b[n] = 0;
    for (char *p = b; *p && nmsg < MAXMSG; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        char *f[4]; int nf = 0; f[nf++] = p;
        for (char *q = p; *q && nf < 4; q++) if (*q == '\t') { *q = 0; f[nf++] = q + 1; }
        if (nf == 4) {
            struct msg *m = &msgs[nmsg++];
            m->id = hnum(f[0]); m->time = hnum(f[1]);
            scpy(m->name, f[2], sizeof m->name); scpy(m->text, f[3], sizeof m->text);
            if (m->id >= next_id) next_id = m->id + 1;
        }
        *e = c; p = *e ? e + 1 : e;
    }
}
static void add(const char *name, const char *text)
{
    if (nmsg == MAXMSG) { memmove(msgs, msgs + 1, sizeof msgs[0] * (MAXMSG - 1)); nmsg--; }
    struct msg *m = &msgs[nmsg++];
    m->id = next_id++; m->time = now_unix();
    scpy(m->name, name, sizeof m->name);
    char *o = m->text; int i = 0;
    for (const char *t = text; *t && i < (int)sizeof m->text - 1; t++) o[i++] = *t == '\t' || *t == '\n' || *t == '\r' ? ' ' : *t;
    o[i] = 0;
    save();
    char sn[24], st[60], s[90];
    from_utf8(name, sn, sizeof sn); from_utf8(text, st, sizeof st);
    fmt(s, sizeof s, "%s: %s", sn, st);
    status_add(s);
}
static void hm(u32 t, char *o) { t %= 86400; fmt(o, 8, "%c%c:%c%c", '0' + t / 36000, '0' + t / 3600 % 10, '0' + t % 3600 / 600, '0' + t % 600 / 60); }

/* сообщения после id — кусок HTML (его и страница, и обновление через fetch) */
static void items(u32 after)
{
    char b[900], t[8];
    for (int i = 0; i < nmsg; i++) if (msgs[i].id > after) {
        hm(msgs[i].time, t);
        fmt(b, sizeof b, "<div class=m data-id=%u><span class=t>%s</span> <b>%S</b>: %S</div>", msgs[i].id, t, msgs[i].name, msgs[i].text);
        P(b);
    }
}
static int cookie_ok(void)
{
    if (!pass[0]) return 1;
    const char *c = header(req, "Cookie");
    char want[80]; fmt(want, sizeof want, "rk=%U", pass);
    for (; c && *c && *c != '\r'; c++) if (!sncmp(c, want, slen(want))) return 1;
    return 0;
}
static void main_page(const char *name)
{
    pk = 0;
    char b[2000];
    fmt(b, sizeof b, "<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width\"><title>%s</title>"
        "<noscript><meta http-equiv=refresh content=\"5\"></noscript>"
        "<style>body{font-family:sans-serif;margin:0;background:#eef2f5}header{background:#2e6b4f;color:#fff;padding:12px 16px;font-size:19px}"
        "#l{padding:10px 16px 120px}.m{background:#fff;border-radius:8px;padding:7px 10px;margin:6px 0;max-width:700px}.t{color:#999;font-size:12px}"
        "form{position:fixed;bottom:0;left:0;right:0;background:#dde4ea;padding:10px;display:flex;gap:6px}input{font-size:16px;padding:7px}"
        "#x{flex:1}</style></head><body><header>%s</header><div id=l>", T("Чат Runix", "Runix chat"), T("💬 Чат Runix", "💬 Runix chat"));
    P(b);
    items(0);
    fmt(b, sizeof b, "</div><form method=post action=\"/say\"><input name=n id=n size=8 placeholder=\"%s\" value=\"%S\"><input name=t id=x autofocus autocomplete=off placeholder=\"%s\">"
        "<input type=submit value=\"%s\"></form>"
        "<script>var L=document.getElementById('l');function last(){var d=L.querySelectorAll('.m');return d.length?d[d.length-1].dataset.id:0}"
        "function poll(){fetch('/new?after='+last()).then(r=>r.text()).then(h=>{if(h){L.insertAdjacentHTML('beforeend',h);scrollTo(0,1e9)}}).catch(()=>{})}"
        "setInterval(poll,2000);scrollTo(0,1e9);"
        "document.forms[0].onsubmit=function(e){e.preventDefault();var n=document.getElementById('n').value,t=document.getElementById('x');if(!t.value)return;"
        "localStorage.n=n;fetch('/say',{method:'POST',body:'n='+encodeURIComponent(n)+'&t='+encodeURIComponent(t.value)}).then(poll);t.value=''};"
        "if(!document.getElementById('n').value&&localStorage.n)document.getElementById('n').value=localStorage.n;</script></body></html>",
        T("Имя", "Name"), name, T("Сообщение…", "Message…"), T("Отправить", "Send"));
    P(b);
    http_head(200, "OK", "text/html; charset=utf-8", pk, "Cache-Control: no-store\r\n");
    send_all(page, pk);
}
static void login_page(int wrong)
{
    char b[1200];
    int n = fmt(b, sizeof b, "<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width\"><title>Runix chat</title></head>"
        "<body style=\"font-family:sans-serif;padding:30px\"><h2>%s</h2>%s<form method=post action=\"/login\"><input type=password name=p autofocus> <input type=submit value=\"%s\"></form></body></html>",
        T("Чат Runix: пароль комнаты", "Runix chat: the room password"), wrong ? T("<p style=color:red>Не тот пароль.</p>", "<p style=color:red>Wrong password.</p>") : "", T("Войти", "Enter"));
    http_head(200, "OK", "text/html; charset=utf-8", n, 0);
    send_all(b, n);
}

static void handle(void)
{
    req_n = recv_head(req, sizeof req - 1, &body_at, 4000);
    if (body_at < 0) return;
    int want = hnum(header(req, "Content-Length"));
    if (want > 3000) want = 3000;
    req_n = recv_more(req, req_n, body_at + want, 3000);
    req[req_n] = 0;
    const char *body = req + body_at;
    char method[16], url[300];
    req_line(req, method, url, sizeof url);
    served++;
    if (!sncmp(url, "/login", 7) && method[0] == 'P') {
        char p[64]; form(body, "p", p, sizeof p);
        if (!sncmp(p, pass, 64)) {
            char e[200]; fmt(e, sizeof e, "Set-Cookie: rk=%U; Max-Age=31536000; Path=/\r\nLocation: /\r\n", pass);
            http_head(303, "See Other", "text/plain", 0, e);
        } else { sleep_ms(1000); login_page(1); }
        return;
    }
    if (!cookie_ok()) { login_page(0); return; }
    if (!sncmp(url, "/new", 5)) {
        char a[16]; form(query(req), "after", a, sizeof a);
        pk = 0; page[0] = 0;
        items(hnum(a));
        http_head(200, "OK", "text/html; charset=utf-8", pk, "Cache-Control: no-store\r\n");
        send_all(page, pk);
        return;
    }
    if (!sncmp(url, "/say", 5) && method[0] == 'P') {
        char n[64], t[400];
        form(body, "n", n, sizeof n); form(body, "t", t, sizeof t);
        if (!n[0]) scpy(n, T("Гость", "Guest"), sizeof n);
        if (t[0]) add(n, t);
        char e[200]; fmt(e, sizeof e, "Location: /?n=%U\r\n", n);
        http_head(303, "See Other", "text/plain", 0, e);
        return;
    }
    if (!sncmp(url, "/", 2)) {
        char n[64]; form(query(req), "n", n, sizeof n);
        main_page(n);
        return;
    }
    http_text(404, "Not Found", "text/plain", "not found\n");
}

int main(const char *args)
{
    char w[64];
    next_word(args, w, sizeof w);
    to_utf8(w, pass, sizeof pass);
    load();
    char ip[20], info[700];
    if (!net_my_ip()) net_listen(PORT, 10);
    my_addr(ip);
    fmt(info, sizeof info, "  %s http://%s:%d/\n  %s%s\n\n%s\n%s",
        T("Дома:", "At home:"), ip, PORT, T("Пароль комнаты: ", "Room password: "), w[0] ? w : T("нет (chatsrv ПАРОЛЬ — с паролем)", "none (chatsrv PASSWORD - with one)"),
        T("Через интернет: в роутере проброс порта 8900 на этот адрес,", "Through the internet: in the router forward port 8900 to this address,"),
        T("а друзьям — внешний адрес роутера: http://ВНЕШНИЙ-АДРЕС:8900/", "and give friends the router's outside address: http://OUTSIDE-ADDRESS:8900/"));
    int last = -1;
    for (;;) {
        if (nmsg + served != last) { last = nmsg + served; status_draw(T("Сервер чата Runix", "Runix chat server"), info); }
        if (want_stop()) break;
        if (net_listen(PORT, 400)) { handle(); net_close(); }
        else sleep_ms(20);
    }
    puts(T("Сервер чата остановлен.\n", "Chat server stopped.\n"));
    return 0;
}
