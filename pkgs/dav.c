/* ruinst: 1.1 | Calendar and contacts server (CalDAV/CardDAV): one calendar and address book for iPhone, Mac, Android, Thunderbird */
/* rxz */
/* ============================================================
   dav — (4.3) свой календарь и контакты на сервере Runix.
   Пакет Магазина. Порт 5232.

     dav            работать (для сервера — службой:
                    server service add dav)

   У каждого пользователя Runix — свой календарь (cal) и своя
   адресная книга (contacts). Вход — имя и пароль Runix.
   Подключить:
     iPhone/iPad:  Настройки → Календарь → Учётные записи →
                   Другое → CalDAV (и CardDAV для контактов):
                   сервер  АДРЕС:5232, имя, пароль
     Android:      приложение DAVx5 → «Вход по URL»:
                   http://АДРЕС:5232/
     Mac:          Календарь → Добавить учётную запись → Другое →
                   CalDAV (вручную): http://АДРЕС:5232/
     Thunderbird:  Новый календарь → в сети → http://АДРЕС:5232/ИМЯ/cal/

   Хранится в /var/dav/ИМЯ/cal (.ics) и /var/dav/ИМЯ/contacts (.vcf) —
   их тоже копирует резервная копия (backup) и twin.
   ============================================================ */
#include "srv.h"

#define PORT 5232
#define BODY ((u8 *)0x500000)                   /* запрос: до 1 МБ */
#define BODYMAX 0x100000
#define OUT  ((char *)0x600000)                 /* ответ: до 1.5 МБ */
#define OUTMAX 0x180000
#define TMP  ((char *)0x780000)                 /* один файл: до 256 КБ */
#define TMPMAX 0x40000

static char req[8192];
static int req_n, body_at, served;
static char who[24];
static char *ob; static int on;
static void O(const char *s) { while (*s && on < OUTMAX - 1) ob[on++] = *s++; ob[on] = 0; }
static void OF(const char *f, const char *a, const char *b)
{
    char t[600]; fmt(t, sizeof t, f, a, b); O(t);
}

static int read_body(void)
{
    int have = req_n - body_at;
    if (have > 0) memmove(BODY, req + body_at, have);
    int want = hnum(header(req, "Content-Length"));
    const char *te = header(req, "Transfer-Encoding");
    if (te && !sncase(te, "chunked", 7)) {              /* куски: читаем до "0\r\n\r\n" и склеиваем */
        int raw = have;
        for (int idle = 0; raw < BODYMAX && idle < 5000; ) {
            if (raw >= 5 && !sncmp((char *)BODY + raw - 5, "0\r\n\r\n", 5)) break;
            int r = net_recv_wait(BODY + raw, BODYMAX - raw);
            if (r < 0) break;
            if (r == 0) { idle += 200; continue; }
            idle = 0; raw += r;
        }
        int o = 0, i = 0;
        while (i < raw) {
            int sz = 0, h;
            while (i < raw && (h = hexv(BODY[i])) >= 0) { sz = sz * 16 + h; i++; }
            while (i < raw && BODY[i] != '\n') i++;
            i++;
            if (sz <= 0 || i + sz > raw) break;
            memmove(BODY + o, BODY + i, sz); o += sz; i += sz + 2;
        }
        BODY[o] = 0;
        return o;
    }
    if (want > BODYMAX - 1) return -1;
    int n = recv_more((char *)BODY, have, want, 5000);
    BODY[n] = 0;
    return n;
}
static int login(void)
{
    const char *a = header(req, "Authorization");
    if (!a || sncase(a, "Basic ", 6)) return 0;
    u8 up[128]; int n = b64_decode(a + 6, up, 127); up[n] = 0;
    char *c = (char *)up; while (*c && *c != ':') c++;
    if (!*c) return 0;
    *c = 0;
    char name[64], pass[64];
    from_utf8((char *)up, name, 64); from_utf8(c + 1, pass, 64);
    for (char *q = name; *q; q++) if (*q == '/' || *q == '.' || *q == ' ') return 0;
    if (!name[0] || !user_ok_pw(name, pass)) return 0;
    scpy(who, name, sizeof who);
    return 1;
}
static void need_auth(void)
{
    static const char b[] = "Runix calendar: name and password\n";
    http_head(401, "Unauthorized", "text/plain", sizeof b - 1, "WWW-Authenticate: Basic realm=\"Runix calendar\", charset=\"UTF-8\"\r\n");
    send_all(b, sizeof b - 1);
}
static u32 hash(const char *d, int n) { u32 h = 2166136261u; for (int i = 0; i < n; i++) { h ^= (u8)d[i]; h *= 16777619u; } return h; }
static void etag_of(const char *path, char *e)
{
    int n = read_file(path, TMP, TMPMAX);
    if (n < 0) n = 0;
    fmt(e, 40, "\"%x-%x\"", (u32)n, hash(TMP, n));
}
/* имя файла из адреса: только безопасные буквы, длинное — укоротить */
static void safe_name(const char *in, char *out)
{
    int k = 0, l = slen(in);
    for (int i = 0; in[i] && k < 60; i++) {
        char c = in[i];
        out[k++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' ? c : '_';
    }
    out[k] = 0;
    if (k > 47) {                                           /* RunixFS: имя до 47 букв */
        const char *ext = in + l - 4;
        fmt(out + 30, 20, "%x%s", hash(in, l), ext[0] == '.' ? ext : "");
    }
}
static void xml_head(void) { ob = OUT; on = 0; O("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:multistatus xmlns:D=\"DAV:\" xmlns:C=\"urn:ietf:params:xml:ns:caldav\" xmlns:A=\"urn:ietf:params:xml:ns:carddav\" xmlns:CS=\"http://calendarserver.org/ns/\">\n"); }
static void xml_send(void)
{
    O("</D:multistatus>\n");
    http_head(207, "Multi-Status", "application/xml; charset=utf-8", on, 0);
    send_all(OUT, on);
}
static void resp_open(const char *href) { OF("<D:response><D:href>%s</D:href><D:propstat><D:prop>", href, 0); }
static void resp_close(void) { O("</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>\n"); }
static void principal_props(void)
{
    char u[40]; fmt(u, sizeof u, "/%s/", who);
    OF("<D:current-user-principal><D:href>%s</D:href></D:current-user-principal><D:principal-URL><D:href>%s</D:href></D:principal-URL>", u, u);
    OF("<C:calendar-home-set><D:href>%s</D:href></C:calendar-home-set><A:addressbook-home-set><D:href>%s</D:href></A:addressbook-home-set>", u, u);
    OF("<C:calendar-user-address-set><D:href>mailto:%s@runix</D:href></C:calendar-user-address-set><D:displayname>%s</D:displayname>", who, who);
}
static const char *PRIV = "<D:current-user-privilege-set><D:privilege><D:all/></D:privilege><D:privilege><D:read/></D:privilege><D:privilege><D:write/></D:privilege><D:privilege><D:write-content/></D:privilege><D:privilege><D:bind/></D:privilege><D:privilege><D:unbind/></D:privilege></D:current-user-privilege-set>";

static char lst[16000];
static int list_dir(const char *dir) { int n = f_list(dir, lst, sizeof lst - 1); if (n < 0) n = 0; lst[n] = 0; return n; }
static u32 ctag_of(const char *dir)
{
    static char l2[16000];
    int n = f_list(dir, l2, sizeof l2 - 1); if (n < 0) n = 0; l2[n] = 0;
    u32 h = hash(l2, n);
    for (char *p = l2; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        char f[200]; fmt(f, sizeof f, "%s/%s", dir, p);
        int k = read_file(f, TMP, TMPMAX); if (k < 0) k = 0;
        h = h * 31 + hash(TMP, k);
        *e = c; p = c ? e + 1 : e;
    }
    return h;
}
/* коллекция: cal или contacts */
static void coll_props(int cal, const char *dir)
{
    char t[300];
    if (cal) {
        O("<D:resourcetype><D:collection/><C:calendar/></D:resourcetype><D:displayname>Runix</D:displayname>");
        O("<C:supported-calendar-component-set><C:comp name=\"VEVENT\"/><C:comp name=\"VTODO\"/></C:supported-calendar-component-set>");
        O("<D:supported-report-set><D:supported-report><D:report><C:calendar-multiget/></D:report></D:supported-report><D:supported-report><D:report><C:calendar-query/></D:report></D:supported-report></D:supported-report-set>");
    } else {
        O("<D:resourcetype><D:collection/><A:addressbook/></D:resourcetype><D:displayname>Runix</D:displayname>");
        O("<D:supported-report-set><D:supported-report><D:report><A:addressbook-multiget/></D:report></D:supported-report><D:supported-report><D:report><A:addressbook-query/></D:report></D:supported-report></D:supported-report-set>");
    }
    fmt(t, sizeof t, "<CS:getctag>\"%x\"</CS:getctag><D:getetag>\"%x\"</D:getetag>", ctag_of(dir), ctag_of(dir));
    O(t); O(PRIV);
}
static void item_resp(const char *href, const char *path, int cal, int with_data)
{
    char e[40];
    etag_of(path, e);                                    /* (заодно читает файл в TMP) */
    resp_open(href);
    OF("<D:getetag>%s</D:getetag><D:getcontenttype>%s</D:getcontenttype><D:resourcetype/>", e, cal ? "text/calendar; charset=utf-8" : "text/vcard; charset=utf-8");
    if (with_data) {
        int n = read_file(path, TMP, TMPMAX - 1); if (n < 0) n = 0; TMP[n] = 0;
        O(cal ? "<C:calendar-data>" : "<A:address-data>");
        for (int i = 0; i < n && on < OUTMAX - 20; i++) {   /* &, <, > — экранировать */
            char c = TMP[i];
            if (c == '&') O("&amp;"); else if (c == '<') O("&lt;"); else if (c == '>') O("&gt;"); else if (c != '\r') ob[on++] = c;
        }
        ob[on] = 0;
        O(cal ? "</C:calendar-data>" : "</A:address-data>");
    }
    resp_close();
}
static void not_found(const char *href) { OF("<D:response><D:href>%s</D:href><D:status>HTTP/1.1 404 Not Found</D:status></D:response>\n", href, 0); }

static void handle(void)
{
    char method[16], path[300];
    req_line(req, method, path, sizeof path);
    served++;
    if (!sncmp(method, "OPTIONS", 8)) { http_head(200, "OK", "text/plain", 0, "DAV: 1, 2, 3, calendar-access, addressbook\r\nAllow: OPTIONS, GET, HEAD, PUT, DELETE, PROPFIND, REPORT\r\n"); return; }
    if (!sncmp(path, "/.well-known/", 13)) { http_head(301, "Moved", "text/plain", 0, "Location: /\r\n"); return; }
    if (!sncmp(method, "GET", 4) && !sncmp(path, "/", 2) && !header(req, "Authorization")) {
        char ip[20], pg[1400]; my_addr(ip);
        fmt(pg, sizeof pg, "<html><head><meta charset=utf-8><meta name=viewport content='width=device-width'><title>Runix</title></head><body style='font-family:sans-serif;max-width:560px;margin:30px auto'>"
            "<h2>%s</h2><p>%s <b>http://%s:%d/</b></p><p>%s</p></body></html>",
            T("Календарь и контакты Runix", "Runix calendar and contacts"), T("Адрес для телефона и компьютера:", "Address for a phone and a computer:"), ip, PORT,
            T("iPhone: Настройки → Календарь → Учётные записи → Другое → CalDAV. Android: DAVx5. Имя и пароль — как в Runix.",
              "iPhone: Settings → Calendar → Accounts → Other → CalDAV. Android: DAVx5. Name and password - the Runix ones."));
        http_text(200, "OK", "text/html; charset=utf-8", pg);
        return;
    }
    if (!login()) { need_auth(); return; }
    int body = read_body();
    if (body < 0) { http_text(413, "Too Large", "text/plain", "too large\n"); return; }
    /* куда: /, /ИМЯ/, /ИМЯ/cal/, /ИМЯ/cal/ФАЙЛ */
    char seg[3][120]; int ns = 0;
    for (const char *p = path; *p && ns < 3; ) {
        while (*p == '/') p++;
        if (!*p) break;
        int k = 0; while (*p && *p != '/' && k < 119) seg[ns][k++] = *p++;
        seg[ns][k] = 0; ns++;
    }
    if (ns >= 1 && sncmp(seg[0], who, 24)) { http_text(403, "Forbidden", "text/plain", "not yours\n"); return; }
    int cal = 1;
    if (ns >= 2) { if (!sncmp(seg[1], "cal", 4)) cal = 1; else if (!sncmp(seg[1], "contacts", 9)) cal = 0; else { http_text(404, "Not Found", "text/plain", "no\n"); return; } }
    char udir[60], dir[100], file[200], fname[64], href[300];
    u32 z;
    f_mkdir("/var/dav");
    fmt(udir, sizeof udir, "/var/dav/%s", who); if (f_stat(udir, &z) != 2) f_mkdir(udir);
    fmt(dir, sizeof dir, "%s/cal", udir); if (f_stat(dir, &z) != 2) f_mkdir(dir);
    fmt(dir, sizeof dir, "%s/contacts", udir); if (f_stat(dir, &z) != 2) f_mkdir(dir);
    fmt(dir, sizeof dir, "%s/%s", udir, cal ? "cal" : "contacts");
    if (ns == 3) { safe_name(seg[2], fname); fmt(file, sizeof file, "%s/%s", dir, fname); }
    int depth = hnum(header(req, "Depth"));
    { const char *d = header(req, "Depth"); if (!d) depth = ns <= 2 ? 1 : 0; else if (!sncase(d, "infinity", 8)) depth = 1; }

    if (!sncmp(method, "PROPFIND", 9)) {
        xml_head();
        if (ns <= 1) {
            resp_open(ns == 0 ? "/" : path); principal_props();
            O("<D:resourcetype><D:collection/><D:principal/></D:resourcetype>"); resp_close();
            if (ns == 1 && depth >= 1) {
                char h[80];
                fmt(h, sizeof h, "/%s/cal/", who, 0); resp_open(h); fmt(dir, sizeof dir, "%s/cal", udir); coll_props(1, dir); resp_close();
                fmt(h, sizeof h, "/%s/contacts/", who, 0); resp_open(h); fmt(dir, sizeof dir, "%s/contacts", udir); coll_props(0, dir); resp_close();
            }
        } else if (ns == 2) {
            fmt(href, sizeof href, "/%s/%s/", who, cal ? "cal" : "contacts");
            resp_open(href); coll_props(cal, dir); principal_props(); resp_close();
            if (depth >= 1) {
                list_dir(dir);
                for (char *p = lst; *p; ) {
                    char *e = p; while (*e && *e != '\n') e++;
                    char c = *e; *e = 0;
                    if (*p && e[-1] != '/') { char f[200]; fmt(f, sizeof f, "%s/%s", dir, p); fmt(href, sizeof href, "/%s/%s/%s", who, cal ? "cal" : "contacts", p); item_resp(href, f, cal, 0); }
                    *e = c; p = c ? e + 1 : e;
                }
            }
        } else {
            if (f_stat(file, &z) != 1) { http_text(404, "Not Found", "text/plain", "no\n"); return; }
            item_resp(path, file, cal, 0);
        }
        xml_send();
        return;
    }
    if (!sncmp(method, "REPORT", 7)) {
        if (ns != 2) { http_text(403, "Forbidden", "text/plain", "no\n"); return; }
        xml_head();
        const char *b = (const char *)BODY;
        int multiget = 0;
        for (const char *p = b; *p; p++) if (!sncmp(p, "multiget", 8)) { multiget = 1; break; }
        if (multiget) {                                   /* нужные файлы — по <href> */
            for (const char *p = b; *p; p++) {
                if (sncmp(p, "href>", 5)) continue;
                const char *s = p; while (s > b && *s != '<') s--;
                if (s[1] == '/') continue;
                const char *t = p + 5; char hr[300]; int k = 0;
                while (*t && *t != '<' && k < 299) hr[k++] = *t++;
                hr[k] = 0;
                char dec[300]; url_decode(hr, dec, sizeof dec);
                const char *nm = dec + slen(dec); while (nm > dec && nm[-1] != '/') nm--;
                safe_name(nm, fname);
                char f[200]; fmt(f, sizeof f, "%s/%s", dir, fname);
                if (f_stat(f, &z) == 1) item_resp(hr, f, cal, 1); else not_found(hr);
            }
        } else {                                          /* calendar-query / addressbook-query: отдаём всё */
            list_dir(dir);
            for (char *p = lst; *p; ) {
                char *e = p; while (*e && *e != '\n') e++;
                char c = *e; *e = 0;
                if (*p && e[-1] != '/') { char f[200]; fmt(f, sizeof f, "%s/%s", dir, p); fmt(href, sizeof href, "/%s/%s/%s", who, cal ? "cal" : "contacts", p); item_resp(href, f, cal, 1); }
                *e = c; p = c ? e + 1 : e;
            }
        }
        xml_send();
        return;
    }
    if (ns != 3) {
        if (!sncmp(method, "GET", 4) || !sncmp(method, "HEAD", 5)) { http_text(200, "OK", "text/plain", "Runix calendar\n"); return; }
        http_text(405, "Method Not Allowed", "text/plain", "no\n");
        return;
    }
    char e[40], extra[80];
    if (!sncmp(method, "GET", 4) || !sncmp(method, "HEAD", 5)) {
        int n = read_file(file, TMP, TMPMAX);
        if (n < 0) { http_text(404, "Not Found", "text/plain", "no\n"); return; }
        fmt(e, sizeof e, "\"%x-%x\"", (u32)n, hash(TMP, n));
        fmt(extra, sizeof extra, "ETag: %s\r\n", e);
        http_head(200, "OK", cal ? "text/calendar; charset=utf-8" : "text/vcard; charset=utf-8", n, extra);
        if (method[0] == 'G') send_all(TMP, n);
        return;
    }
    if (!sncmp(method, "PUT", 4)) {
        int existed = f_stat(file, &z) == 1;
        const char *inm = header(req, "If-None-Match");
        if (inm && inm[0] == '*' && existed) { http_text(412, "Precondition Failed", "text/plain", "exists\n"); return; }
        const char *im = header(req, "If-Match");
        if (im && existed) { char want[40]; hval(im, want, sizeof want); etag_of(file, e); if (sncmp(want, e, 40) && want[0] != '*') { http_text(412, "Precondition Failed", "text/plain", "changed\n"); return; } }
        if (body > TMPMAX) { http_text(413, "Too Large", "text/plain", "too large\n"); return; }
        if (write_file(file, BODY, body) <= 0) { http_text(507, "Insufficient Storage", "text/plain", "can not write\n"); return; }
        fmt(e, sizeof e, "\"%x-%x\"", (u32)body, hash((const char *)BODY, body));
        fmt(extra, sizeof extra, "ETag: %s\r\n", e);
        http_head(existed ? 204 : 201, existed ? "No Content" : "Created", "text/plain", 0, extra);
        char m[120]; fmt(m, sizeof m, "%s: %s %s", who, existed ? T("изменил", "changed") : T("добавил", "added"), cal ? T("событие", "an event") : T("контакт", "a contact")); status_add(m);
        return;
    }
    if (!sncmp(method, "DELETE", 7)) {
        if (!f_unlink(file)) { http_text(404, "Not Found", "text/plain", "no\n"); return; }
        http_head(204, "No Content", "text/plain", 0, 0);
        char m[120]; fmt(m, sizeof m, "%s: %s %s", who, T("удалил", "deleted"), cal ? T("событие", "an event") : T("контакт", "a contact")); status_add(m);
        return;
    }
    http_text(405, "Method Not Allowed", "text/plain", "no\n");
}

int main(const char *args)
{
    (void)args;
    charmap_init();
    char ip[20], info[300];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    fmt(info, sizeof info, "%s  http://%s:%d/\n%s", T("Адрес:", "Address:"), ip, PORT,
        T("iPhone: Настройки → Календарь → Учётные записи → Другое → CalDAV / CardDAV", "iPhone: Settings → Calendar → Accounts → Other → CalDAV / CardDAV"));
    status_draw(T("Календарь и контакты", "Calendar and contacts"), info);
    for (;;) {
        if (want_stop()) break;
        if (net_listen(PORT, 300)) {
            req_n = recv_head(req, sizeof req, &body_at, 4000);
            if (req_n > 0) { if (body_at < 0) body_at = req_n; handle(); }
            net_close();
            status_draw(T("Календарь и контакты", "Calendar and contacts"), info);
        } else sleep_ms(30);
    }
    return 0;
}
