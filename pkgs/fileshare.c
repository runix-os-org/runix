/* ruinst: 1.1 | File server: share a folder with the home network (browser, Mac Finder, Windows - WebDAV) */
/* rxz */
/* ============================================================
   fileshare — (4.3) файловый сервер для домашней сети. Пакет Магазина.

     fileshare              общая папка /home/ИМЯ/Shared (создаст сама)
     fileshare ПАПКА        поделиться другой папкой
     fileshare -ro ПАПКА    только смотреть и скачивать

   Порт 8000. Открыть:
     в браузере        http://АДРЕС:8000/  (список, скачать, загрузить)
     Mac Finder        Переход -> Подключение к серверу -> http://АДРЕС:8000/
     Windows           Этот компьютер -> Подключить сетевой диск ->
                       http://АДРЕС:8000/
   Вход — имя и пароль администратора Runix.

   Протокол — WebDAV (HTTP + методы PROPFIND, PUT, DELETE, MKCOL,
   MOVE, COPY, LOCK): его понимают Finder, Windows и Linux без
   установки чего-либо.
   ============================================================ */
#include "srv.h"

#ifdef CLOUD
#define PORT 8100                               /* (4.3) облако: у каждого пользователя своя папка */
#else
#define PORT 8000
#endif
#define BODY ((u8 *)0x500000)                   /* загружаемый файл: до 2.5 МБ */
#define BODYMAX 0x280000
#define CHUNK ((u8 *)0x780000)                  /* кусок файла при отдаче: 64 КБ */
#define CHUNKSZ 0x10000

static char root[200];                          /* наша папка (наши коды) */
static int readonly, served;
static int big_ok;                              /* (4.3) папка на /data, /usb или /mac: файлы любого размера (кусками) */
#ifdef CLOUD
static char cur_user[24];
static u32 quota_mb(void);
static u32 tree_kb(const char *p, int depth);
#endif
static int on_big(const char *p) { return !sncmp(p, "/data", 5) || !sncmp(p, "/usb", 4) || !sncmp(p, "/mac", 4); }
static char req[8192];
static int req_n, body_at;

/* путь из запроса (UTF-8, "/a/b") -> путь в Runix (наши коды); 0 — нельзя (..) */
static int map_path(const char *url, char *out)
{
    for (const char *p = url; *p; p++) if (p[0] == '.' && p[1] == '.') return 0;
    char c[400];
    from_utf8(url, c, sizeof c);
    int l = slen(c);
    while (l > 1 && c[l - 1] == '/') c[--l] = 0;
    if (!sncmp(c, "/", 2)) c[0] = 0;
    fmt(out, 400, "%s%s", root, c);
    return 1;
}
static const char *base_name(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/' && p[1]) b = p + 1; return b; }

/* ---------- PROPFIND: список для Finder и Windows ---------- */
static char xml[24000];
static int xn;
static void x(const char *s) { int l = slen(s); if (xn + l < (int)sizeof xml - 1) { memcpy(xml + xn, s, l); xn += l; xml[xn] = 0; } }
static void prop_entry(const char *href_utf8, const char *name_utf8, int dir, u32 size)
{
    char b[1400];
    fmt(b, sizeof b, "<D:response><D:href>%U</D:href><D:propstat><D:prop><D:displayname>%S</D:displayname>"
        "<D:resourcetype>%s</D:resourcetype>%s"
        "<D:getlastmodified>Mon, 14 Dec 2026 12:00:00 GMT</D:getlastmodified><D:creationdate>2026-12-14T12:00:00Z</D:creationdate>",
        href_utf8, name_utf8, dir ? "<D:collection/>" : "", dir ? "" : "<D:getcontenttype>application/octet-stream</D:getcontenttype>");
    x(b);
    if (!dir) { fmt(b, sizeof b, "<D:getcontentlength>%u</D:getcontentlength>", size); x(b); }
    x("<D:supportedlock><D:lockentry><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype></D:lockentry></D:supportedlock>");
    x("</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>");
}
static char names[16000];
static void propfind(const char *url, const char *path)
{
    u32 size;
    int t = f_stat(path, &size);
    if (!t) { http_text(404, "Not Found", "text/plain", "not found\n"); return; }
    const char *d = header(req, "Depth");
    int depth1 = !d || *d != '0';
    xn = 0;
    x("<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\">");
    char u[600], nm[300];
    scpy(u, url, sizeof u);
    if (t == 2 && u[slen(u) - 1] != '/') { int l = slen(u); u[l] = '/'; u[l + 1] = 0; }
    char bn[300]; to_utf8(base_name(path), bn, sizeof bn);
    prop_entry(u, slen(url) <= 1 ? "Runix" : bn, t == 2, size);
    if (t == 2 && depth1) {
        int n = f_list(path, names, sizeof names - 1);
        if (n < 0) n = 0;
        names[n] = 0;
        for (char *p = names; *p; ) {
            char *e = p; while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            int dir = e > p && e[-1] == '/';
            if (dir) e[-1] = 0;
            if (*p != '.') {
                char full[500], h[800];
                fmt(full, sizeof full, "%s/%s", path, p);
                u32 sz = 0; f_stat(full, &sz);
                to_utf8(p, nm, sizeof nm);
                fmt(h, sizeof h, "%s%s%s", u, nm, dir ? "/" : "");
                prop_entry(h, nm, dir, sz);
            }
            if (dir) e[-1] = '/';
            *e = c;
            p = *e ? e + 1 : e;
        }
    }
    x("</D:multistatus>");
    http_head(207, "Multi-Status", "application/xml; charset=utf-8", xn, 0);
    send_all(xml, xn);
}

/* ---------- страница для браузера (4.3: и для телефона — облако) ---------- */
static void listing(const char *url, const char *path)
{
    static char pg[64000];
    int k = 0;
    char u[600];
    scpy(u, url, sizeof u);
#ifdef CLOUD
    const char *title = T("Облако Runix", "Runix cloud");
#else
    const char *title = T("Файлы Runix", "Runix files");
#endif
    k += fmt(pg + k, sizeof pg - k, "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
        "<title>%s</title><style>body{font-family:system-ui,sans-serif;background:#f2f4f7;margin:0;color:#223}"
        "header{background:#2b5d8a;color:#fff;padding:14px 16px;font-size:19px}header small{display:block;font-size:13px;opacity:.8;margin-top:3px;word-break:break-all}"
        "main{padding:12px;max-width:900px;margin:auto}a{color:#1d4f7a;text-decoration:none}"
        ".it{display:flex;align-items:center;background:#fff;border-radius:10px;padding:10px;margin:6px 0;gap:10px}"
        ".ic{width:48px;height:48px;border-radius:8px;background:#e3e9f0;display:flex;align-items:center;justify-content:center;font-size:24px;overflow:hidden;flex:none}"
        ".ic img{width:48px;height:48px;object-fit:cover}.nm{flex:1;min-width:0;word-break:break-all}.s{color:#889;font-size:13px}"
        "button,.b{border:0;background:#e8eef5;color:#234;border-radius:8px;padding:8px 10px;font-size:14px;cursor:pointer}"
        ".bar{display:flex;gap:8px;flex-wrap:wrap;margin:8px 0}.main{background:#2b7de9;color:#fff;font-size:16px;padding:12px 16px}"
        "#st{margin:6px 0;color:#2b5d8a;font-weight:bold}</style></head><body><header>%s<small>%S</small></header><main>", title, title, u);
    if (!readonly)
        k += fmt(pg + k, sizeof pg - k, "<div class=bar><label class=\"b main\">%s<input type=file multiple hidden onchange=\"up(this.files)\"></label>"
            "<button onclick=\"mk()\">%s</button></div><div id=st></div>", T("⬆ Загрузить файлы", "⬆ Upload files"), T("📁 Новая папка", "📁 New folder"));
#ifdef CLOUD
    { u32 mb = quota_mb(), kb = tree_kb(root, 0);
      if (mb) { u32 pct = kb / 10 / (mb ? mb : 1); if (pct > 100) pct = 100;
        k += fmt(pg + k, sizeof pg - k, "<div class=s>%s %u.%u %s %u %s<div style=\"background:#dde3ea;border-radius:4px;height:6px;margin-top:4px\"><div style=\"background:%s;height:6px;border-radius:4px;width:%u%%\"></div></div></div>",
                 T("Занято", "Used"), kb / 1024, kb % 1024 * 10 / 1024, T("МБ из", "MB of"), mb, T("МБ", "MB"), pct >= 90 ? "#d0453a" : "#2b7de9", pct); } }
#endif
    if (slen(u) > 1) k += fmt(pg + k, sizeof pg - k, "<a class=it href=\"..\"><span class=ic>⬅</span><span class=nm>%s</span></a>", T("Наверх", "Up"));
    int n = f_list(path, names, sizeof names - 1);
    if (n < 0) n = 0;
    names[n] = 0;
    int cnt = 0;
    for (int pass = 0; pass < 2; pass++)                      /* сначала папки, потом файлы */
    for (char *p = names; *p && k < (int)sizeof pg - 3000; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        int dir = e > p && e[-1] == '/';
        char nm[300], full[500];
        if (dir) e[-1] = 0;
        if (*p != '.' && dir == !pass) {
            fmt(full, sizeof full, "%s/%s", path, p);
            u32 sz = 0; f_stat(full, &sz);
            to_utf8(p, nm, sizeof nm);
            cnt++;
            if (dir) k += fmt(pg + k, sizeof pg - k, "<div class=it><a class=ic href=\"%U/\">📁</a><a class=nm href=\"%U/\">%S</a>", nm, nm, nm);
            else {
                const char *m = mime_of(p);
                int img = !sncmp(m, "image/", 6), med = !sncmp(m, "audio/", 6) || !sncmp(m, "video/", 6);
                if (img) k += fmt(pg + k, sizeof pg - k, "<div class=it><a class=ic href=\"%U\"><img loading=lazy src=\"%U\"></a>", nm, nm);
                else k += fmt(pg + k, sizeof pg - k, "<div class=it><a class=ic href=\"%U\">%s</a>", nm, med ? "🎵" : "📄");
                char szs[40];
                if (sz < 10240) fmt(szs, sizeof szs, "%u %s", sz, T("байт", "B"));
                else if (sz < 10485760) fmt(szs, sizeof szs, "%u %s", sz / 1024, T("КБ", "KB"));
                else fmt(szs, sizeof szs, "%u %s", sz / 1048576, T("МБ", "MB"));
                k += fmt(pg + k, sizeof pg - k, "<a class=nm href=\"%U\">%S<br><span class=s>%s</span></a>", nm, nm, szs);
#ifdef CLOUD
                k += fmt(pg + k, sizeof pg - k, "<button onclick=\"act('share',this)\" data-n=\"%S\">🔗</button>", nm);
#endif
            }
            if (!readonly) k += fmt(pg + k, sizeof pg - k, "<button onclick=\"act('ren',this)\" data-n=\"%S\">✏️</button><button onclick=\"act('del',this)\" data-n=\"%S\">🗑</button>", nm, nm);
            k += fmt(pg + k, sizeof pg - k, "</div>");
        }
        if (dir) e[-1] = '/';
        *e = c;
        p = *e ? e + 1 : e;
    }
    if (!cnt) k += fmt(pg + k, sizeof pg - k, "<p class=s>%s</p>", T("Здесь пока пусто.", "Nothing here yet."));
    k += fmt(pg + k, sizeof pg - k,
        "<noscript><form method=post enctype=\"multipart/form-data\"><input type=file name=f> <input type=submit value=\"%s\"></form></noscript>"
        "<p class=s>%s</p></main><script>"
        "var BIG=%d,MAX=2500000,CH=2000000,st=document.getElementById('st');"
        "function post(b,f){var x=new XMLHttpRequest();x.open('POST',location.pathname);x.setRequestHeader('Content-Type','application/x-www-form-urlencoded');x.onload=function(){f(x)};x.send(b)}"
        "function mk(){var n=prompt('%s');if(n)post('mkdir='+encodeURIComponent(n),function(){location.reload()})}"
        "function act(k,el){var n=el.getAttribute('data-n'),v='';if(k=='ren'){v=prompt('%s',n);if(!v||v==n)return}"
        "if(k=='del'&&!confirm('%s '+n+'?'))return;"
        "post(k+'='+encodeURIComponent(n)+'&to='+encodeURIComponent(v),function(x){if(k=='share')prompt('%s',location.origin+x.responseText);else location.reload()})}"
        "function up(fl){var i=0;function one(){if(i>=fl.length){location.reload();return}var f=fl[i++],off=0;"
        "if(!BIG&&f.size>MAX){alert(f.name+': %s');one();return}"
        "function part(){var end=Math.min(off+CH,f.size),x=new XMLHttpRequest();x.open('PUT',encodeURIComponent(f.name)+'?off='+off);"
        "x.onload=function(){if(x.status>=300){alert(f.name+': '+x.status+' '+x.responseText);one();return}off=end;"
        "st.textContent=f.name+' — '+Math.round(off*100/(f.size||1))+'%%';if(off<f.size)part();else one()};"
        "x.onerror=function(){alert(f.name+': %s');one()};x.send(f.slice(off,end))}part()}one()}</script></body></html>",
        T("Загрузить", "Upload"),
#ifdef CLOUD
        T("Облако Runix: откройте этот адрес на телефоне. Ссылка 🔗 — файл для того, у кого нет пароля.", "Runix cloud: open this address on your phone. The 🔗 link gives a file to someone without a password."),
#else
        T("Файловый сервер Runix. В Finder: Переход → Подключение к серверу → этот адрес.", "Runix file server. Mac Finder: Go → Connect to Server → this address."),
#endif
        big_ok, T("Имя новой папки", "New folder name"), T("Новое имя", "New name"), T("Удалить", "Delete"), T("Ссылка на файл (скопируйте):", "Link to the file (copy it):"),
        T("больше 2,5 МБ — здесь так нельзя (нужен раздел /data)", "bigger than 2.5 MB - not possible here (needs the /data partition)"),
        T("сеть оборвалась", "network error"));
    http_head(200, "OK", "text/html; charset=utf-8", k, 0);
    send_all(pg, k);
}

/* тело запроса: по Content-Length или кусками (chunked — так шлёт Finder) */
static int read_body(void)
{
    int have = req_n - body_at;
    if (have > 0) memmove(BODY, req + body_at, have);
    const char *te = header(req, "Transfer-Encoding");
    if (te && !sncase(te, "chunked", 7)) {
        int raw = have;                         /* читаем всё до "0\r\n\r\n", потом склеиваем куски */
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
        return o;
    }
    int want = hnum(header(req, "Content-Length"));
    if (want > BODYMAX) return -1;
    return recv_more((char *)BODY, have, want, 5000);
}

static int remove_tree(const char *p, int depth);
#ifdef CLOUD
static void share_make(const char *full);
#endif
static void upload_form(const char *path, int len)       /* браузер: multipart/form-data */
{
    char msg[300];
    const char *ct = header(req, "Content-Type");
    BODY[len] = 0;
    if (ct && !sncase(ct, "multipart/form-data", 19)) {
        const char *b = ct; while (*b && sncmp(b, "boundary=", 9)) b++;
        if (!*b) { http_text(400, "Bad Request", "text/plain", "no boundary\n"); return; }
        char bound[100]; int bl = 2; bound[0] = '-'; bound[1] = '-';
        for (b += 9; *b && *b != '\r' && *b != ';' && bl < 98; b++) bound[bl++] = *b;
        bound[bl] = 0;
        u8 *p = BODY, *end = BODY + len;
        u8 *fnm = 0;
        for (u8 *q = p; q + 10 < end; q++) if (!sncmp((char *)q, "filename=\"", 10)) { fnm = q + 10; break; }
        if (!fnm) { http_text(400, "Bad Request", "text/plain", "no file\n"); return; }
        char fname[200]; int fl = 0;
        while (fnm < end && *fnm != '"' && fl < 199) fname[fl++] = *fnm++;
        fname[fl] = 0;
        char *bs = fname; for (char *c = fname; *c; c++) if (*c == '/' || *c == '\\') bs = c + 1;   /* Windows шлёт полный путь */
        u8 *data = fnm; while (data + 4 <= end && sncmp((char *)data, "\r\n\r\n", 4)) data++;
        data += 4;
        u8 *de = data;
        while (de + bl <= end && sncmp((char *)de, bound, bl)) de++;
        if (de - data >= 2) de -= 2;                /* \r\n перед границей */
        char cn[200], full[500];
        from_utf8(bs, cn, sizeof cn);
        if (!*cn) { http_text(400, "Bad Request", "text/plain", "empty name\n"); return; }
        fmt(full, sizeof full, "%s/%s", path, cn);
        int ok = write_file(full, data, de - data) > 0 || de == data;
        fmt(msg, sizeof msg, "%s %s (%d)", ok ? T("загружен", "uploaded") : T("НЕ загружен", "NOT uploaded"), cn, (int)(de - data));
    } else {
        char nm[200], cn[200], full[500], to[200], tc[200], full2[500];
        const char *q = (const char *)BODY;
        int what = form(q, "mkdir", nm, sizeof nm) ? 0 : form(q, "del", nm, sizeof nm) ? 1 : form(q, "ren", nm, sizeof nm) ? 2 : form(q, "share", nm, sizeof nm) ? 3 : -1;
        from_utf8(nm, cn, sizeof cn);
        for (char *c = cn; *c; c++) if (*c == '/') *c = '_';
        if (!*cn || !sncmp(cn, ".", 2) || !sncmp(cn, "..", 3) || what < 0) { http_text(400, "Bad Request", "text/plain", "bad name\n"); return; }
        fmt(full, sizeof full, "%s/%s", path, cn);
        int ok = 0;
        if (what == 0) { ok = f_mkdir(full); fmt(msg, sizeof msg, "%s %s", ok ? T("папка", "folder") : T("НЕ создана папка", "NOT created folder"), cn); }
        else if (what == 1) { ok = remove_tree(full, 0); fmt(msg, sizeof msg, "%s %s", ok ? T("удалено:", "deleted:") : T("НЕ удалено:", "NOT deleted:"), cn); }
        else if (what == 2) {
            form(q, "to", to, sizeof to); from_utf8(to, tc, sizeof tc);
            for (char *c = tc; *c; c++) if (*c == '/') *c = '_';
            fmt(full2, sizeof full2, "%s/%s", path, tc);
            u32 z; ok = *tc && sncmp(tc, "..", 3) && !f_stat(full2, &z) && f_rename(full, full2);
            fmt(msg, sizeof msg, "%s %s -> %s", ok ? T("переименовано:", "renamed:") : T("НЕ переименовано:", "NOT renamed:"), cn, tc);
        }
#ifdef CLOUD
        else { share_make(full); return; }
#endif
        if (!ok) { status_add(msg); http_text(409, "Conflict", "text/plain; charset=utf-8", "failed\n"); return; }
    }
    status_add(msg);
    char loc[700], u[600];
    req_line(req, loc, u, sizeof u);
    fmt(loc, sizeof loc, "Location: %U\r\n", u);
    http_head(303, "See Other", "text/plain", 0, loc);
}

static int copy_file(const char *a, const char *b)
{
    u32 sz;
    if (f_stat(a, &sz) != 1 || sz > BODYMAX) return 0;
    int n = read_file(a, BODY, BODYMAX);
    return n >= 0 && (write_file(b, BODY, n) > 0 || n == 0);
}
static int remove_tree(const char *p, int depth)
{
    u32 sz;
    int t = f_stat(p, &sz);
    if (t == 2 && depth < 8) {
        static char lst[8][4000];
        char *l = lst[depth];
        int n = f_list(p, l, 3999); if (n < 0) n = 0; l[n] = 0;
        for (char *q = l; *q; ) {
            char *e = q; while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            if (e > q && e[-1] == '/') e[-1] = 0;
            char full[500]; fmt(full, sizeof full, "%s/%s", p, q);
            remove_tree(full, depth + 1);
            *e = c; q = *e ? e + 1 : e;
        }
    }
    return f_unlink(p);
}

/* папка без "/" в конце — браузеру на адрес с "/" (иначе ссылки на файлы поедут) */
static int t_dir_fix(const char *url, const char *method)
{
    char p[400]; u32 z;
    if (method[0] != 'G' || !map_path(url, p) || f_stat(p, &z) != 2 || url[slen(url) - 1] == '/' || header(req, "Depth")) return 0;
    char loc[700]; fmt(loc, sizeof loc, "Location: %U/\r\n", url);
    http_head(301, "Moved", "text/plain", 0, loc);
    return 1;
}
#ifdef CLOUD
/* вход любого пользователя Runix своим паролем; папка — своя: /data/cloud/ИМЯ (большие файлы) или /home/ИМЯ/Cloud */
static int cloud_login(char *who)
{
    const char *a = header(req, "Authorization");
    if (!a || sncase(a, "Basic ", 6)) return 0;
    u8 up[128]; int n = b64_decode(a + 6, up, 127); up[n] = 0;
    char *c = (char *)up; while (*c && *c != ':') c++;
    if (!*c) return 0;
    *c = 0;
    char name[64], pass[64];
    from_utf8((char *)up, name, 64); from_utf8(c + 1, pass, 64);
    for (char *q = name; *q; q++) if (*q == '/' || *q == '.') return 0;
    if (!name[0] || !user_ok_pw(name, pass)) return 0;
    scpy(who, name, 24);
    scpy(cur_user, name, sizeof cur_user);
    u32 z;
    if (f_stat("/data", &z) == 2) { if (f_stat("/data/cloud", &z) != 2) f_mkdir("/data/cloud"); fmt(root, sizeof root, "/data/cloud/%s", name); }
    else { fmt(root, sizeof root, "/home/%s", name); if (f_stat(root, &z) != 2) f_mkdir(root); fmt(root, sizeof root, "/home/%s/Cloud", name); }
    if (f_stat(root, &z) != 2) f_mkdir(root);
    big_ok = on_big(root);
    return 1;
}
/* (4.3) квоты: /var/cloud.quota — строки "ИМЯ МБ" и "* МБ" (для всех остальных); нет строки — без ограничения */
static u32 quota_mb(void)
{
    static char q[1000];
    int n = read_file("/var/cloud.quota", q, sizeof q - 1);
    if (n <= 0) return 0;
    q[n] = 0;
    u32 all = 0;
    for (char *p = q; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char nm[40], mb[20]; const char *r = next_word(p, nm, sizeof nm); next_word(r, mb, sizeof mb);
        if (!sncmp(nm, cur_user, 40)) return (u32)hnum(mb);
        if (!sncmp(nm, "*", 2)) all = (u32)hnum(mb);
        p = *e ? e + 1 : e;
    }
    return all;
}
static u32 tree_kb(const char *p, int depth)              /* сколько КБ занимает папка */
{
    u32 sz, kb = 0;
    int t = f_stat(p, &sz);
    if (t == 1) return (sz + 1023) / 1024;
    if (t != 2 || depth >= 8) return 0;
    static char lst[8][3000];
    char *l = lst[depth];
    int n = f_list(p, l, 2999); if (n < 0) n = 0; l[n] = 0;
    for (char *q = l; *q; ) {
        char *e = q; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        int d = e > q && e[-1] == '/';
        if (d) e[-1] = 0;
        char full[500]; fmt(full, sizeof full, "%s/%s", p, q);
        kb += tree_kb(full, depth + 1);
        if (d) e[-1] = '/';
        *e = c; q = *e ? e + 1 : e;
    }
    return kb;
}
static int quota_ok(u32 add_bytes)                        /* 0 — не влезет */
{
    u32 mb = quota_mb();
    if (!mb) return 1;
    return tree_kb(root, 0) + add_bytes / 1024 <= mb * 1024;
}
static void quota_full(void) { http_text(507, "Insufficient Storage", "text/plain; charset=utf-8", "quota: your cloud is full\n"); }
/* ссылки: /var/cloud.shares — строки "МЕТКА ПУТЬ" */
static char shares[8000];
static void share_make(const char *full)
{
    u32 z;
    if (f_stat(full, &z) != 1) { http_text(404, "Not Found", "text/plain", "not found\n"); return; }
    int n = read_file("/var/cloud.shares", shares, sizeof shares - 600);
    if (n < 0) n = 0;
    shares[n] = 0;
    char tok[20];
    for (char *p = shares; *p; ) {                                     /* уже есть — та же ссылка */
        char *e = p; while (*e && *e != '\n') e++;
        if (e - p > 11 && !sncmp(p + 11, full, e - p - 11) && slen(full) == e - p - 11) { scpy(tok, p, 11); goto have; }
        p = *e ? e + 1 : e;
    }
    { u32 h = now_unix() * 2654435761u ^ (u32)ticks() * 40503u ^ (u32)n * 977u;
      for (const char *c = full; *c; c++) h = (h ^ (u8)*c) * 16777619u;
      u32 g = h * 2246822519u ^ (u32)ticks();
      fmt(tok, sizeof tok, "%x%x", h | 0x10000000u, g | 0x10000000u); tok[10] = 0; }
    n += fmt(shares + n, 600, "%s %s\n", tok, full);
    if (n > (int)sizeof shares - 700) { int cut = 0; while (cut < n && shares[cut] != '\n') cut++; memmove(shares, shares + cut + 1, n - cut - 1); n -= cut + 1; }
    write_file("/var/cloud.shares", shares, n);
have:;
    char b[40]; fmt(b, sizeof b, "/s/%s", tok);
    http_text(200, "OK", "text/plain", b);
}
static void share_get(const char *tok)
{
    int n = read_file("/var/cloud.shares", shares, sizeof shares - 1);
    if (n < 0) n = 0;
    shares[n] = 0;
    if (slen(tok) == 10)
        for (char *p = shares; *p; ) {
            char *e = p; while (*e && *e != '\n') e++;
            if (e - p > 11 && !sncmp(p, tok, 10) && p[10] == ' ') {
                char full[400]; int l = e - p - 11; if (l > 399) l = 399;
                memcpy(full, p + 11, l); full[l] = 0;
                char m[300], cn[200]; scpy(cn, full, sizeof cn);
                fmt(m, sizeof m, "%s %s", T("по ссылке:", "via link:"), cn); status_add(m); served++;
                send_file(full, CHUNK, CHUNKSZ, req);
                return;
            }
            p = *e ? e + 1 : e;
        }
    http_text(404, "Not Found", "text/plain; charset=utf-8", "link not found\n");
}
#endif

static void handle(void)
{
    req_n = recv_head(req, sizeof req, &body_at, 4000);
    if (body_at < 0) return;
    char method[16], url[500], path[400], who[24];
    req_line(req, method, url, sizeof url);
    if (!sncmp(method, "OPTIONS", 8)) {                      /* без пароля: Windows сначала спрашивает это */
        http_head(200, "OK", "text/plain", 0, "DAV: 1, 2\r\nMS-Author-Via: DAV\r\nAllow: OPTIONS, GET, HEAD, POST, PUT, DELETE, PROPFIND, PROPPATCH, MKCOL, MOVE, COPY, LOCK, UNLOCK\r\n");
        return;
    }
#ifdef CLOUD
    if (!sncmp(url, "/s/", 3) && (method[0] == 'G' || method[0] == 'H')) { share_get(url + 3); return; }   /* ссылка «поделиться» — без пароля */
    if (!cloud_login(who)) { need_login("Runix cloud"); return; }
#else
    if (!basic_ok(req, who)) { need_login("Runix files"); return; }
#endif
    if (t_dir_fix(url, method)) return;
    if (!map_path(url, path)) { http_text(403, "Forbidden", "text/plain", "no\n"); return; }
    u32 size;
    int t = f_stat(path, &size);
    int write = sncmp(method, "GET", 4) && sncmp(method, "HEAD", 5) && sncmp(method, "PROPFIND", 9);
    if (write && readonly && sncmp(method, "LOCK", 5) && sncmp(method, "UNLOCK", 7)) { http_text(403, "Forbidden", "text/plain", "read-only\n"); return; }
    char m[300], cn[300];
    from_utf8(url, cn, sizeof cn);
    served++;
    if (!sncmp(method, "PROPFIND", 9)) { propfind(url, path); return; }
    if (!sncmp(method, "GET", 4) || !sncmp(method, "HEAD", 5)) {
        if (t == 2) { if (method[0] == 'G') listing(url, path); else http_head(200, "OK", "text/html; charset=utf-8", 0, 0); return; }
        if (t != 1) { http_text(404, "Not Found", "text/plain", "not found\n"); return; }
        if (method[0] == 'H') { http_head(200, "OK", mime_of(path), size, "Accept-Ranges: bytes\r\n"); return; }
        fmt(m, sizeof m, "%s %s %s", who, T("скачивает", "downloads"), cn); status_add(m);
        send_file(path, CHUNK, CHUNKSZ, req);
        return;
    }
    if (!sncmp(method, "POST", 5)) {
        int n = read_body();
        if (n < 0) { http_text(413, "Too Large", "text/plain", "too large (2.5 MB max)\n"); return; }
#ifdef CLOUD
        if (n > 2000 && !quota_ok(n)) { quota_full(); return; }
#endif
        upload_form(t == 2 ? path : root, n);
        return;
    }
    if (!sncmp(method, "PUT", 4)) {
        char offs[16];
        if (form(query(req), "off", offs, sizeof offs)) {          /* (4.3) загрузка кусками (страница сама режет файл): ?off=СМЕЩЕНИЕ */
            u32 off = (u32)hnum(offs), have = 0;
            int n = read_body();
            if (n < 0) { http_text(413, "Too Large", "text/plain", "part too large\n"); return; }
#ifdef CLOUD
            if (!quota_ok(n)) { if (off) f_unlink(path); quota_full(); return; }
#endif
            int ok;
            if (on_big(path)) {
                if (off && (f_stat(path, &have) != 1 || have != off)) { http_text(409, "Conflict", "text/plain", "wrong offset\n"); return; }
                ok = file_append(path, BODY, n, off == 0) || (n == 0 && off == 0 && write_file(path, "", 0) >= 0);
            } else {
                if (off) { http_text(413, "Too Large", "text/plain; charset=utf-8", "big files need /data\n"); return; }
                ok = write_file(path, BODY, n) > 0 || (n == 0 && write_file(path, "", 0) >= 0);
            }
            if (!ok) { http_text(507, "Insufficient Storage", "text/plain", "can not write\n"); return; }
            if (off == 0) { fmt(m, sizeof m, "%s %s %s", who, T("загружает", "uploads"), cn); status_add(m); }
            http_head(201, "Created", "text/plain", 0, 0);
            return;
        }
        int n = read_body();
        if (n < 0) { http_text(413, "Too Large", "text/plain", "too large\n"); return; }
        int ok = write_file(path, BODY, n) > 0 || n == 0;
        if (n == 0 && t != 1) ok = write_file(path, "", 0) >= 0;
        fmt(m, sizeof m, "%s %s %s (%d)", who, ok ? T("записал", "saved") : T("НЕ записал", "could NOT save"), cn, n); status_add(m);
        if (ok) http_head(t == 1 ? 204 : 201, t == 1 ? "No Content" : "Created", "text/plain", 0, 0);
        else http_text(507, "Insufficient Storage", "text/plain", "can not write\n");
        return;
    }
    if (!sncmp(method, "MKCOL", 6)) {
        if (t) { http_text(405, "Method Not Allowed", "text/plain", "exists\n"); return; }
        int ok = f_mkdir(path);
        fmt(m, sizeof m, "%s: %s %s", who, T("папка", "folder"), cn); status_add(m);
        http_head(ok ? 201 : 409, ok ? "Created" : "Conflict", "text/plain", 0, 0);
        return;
    }
    if (!sncmp(method, "DELETE", 7)) {
        if (!t) { http_text(404, "Not Found", "text/plain", "not found\n"); return; }
        if (slen(path) <= slen(root)) { http_text(403, "Forbidden", "text/plain", "no\n"); return; }
        int ok = remove_tree(path, 0);
        fmt(m, sizeof m, "%s %s %s", who, T("удалил", "deleted"), cn); status_add(m);
        http_head(ok ? 204 : 409, ok ? "No Content" : "Conflict", "text/plain", 0, 0);
        return;
    }
    if (!sncmp(method, "MOVE", 5) || !sncmp(method, "COPY", 5)) {
        char dst[600], durl[500], dpath[400];
        hval(header(req, "Destination"), dst, sizeof dst);
        const char *p = dst;                                   /* http://адрес:8000/путь -> /путь */
        if (!sncmp(p, "http", 4)) { while (*p && sncmp(p, "://", 3)) p++; if (*p) p += 3; while (*p && *p != '/') p++; }
        url_decode(p, durl, sizeof durl);
        if (!map_path(durl, dpath) || !t) { http_text(400, "Bad Request", "text/plain", "bad destination\n"); return; }
        u32 ds; int dt = f_stat(dpath, &ds);
        const char *ow = header(req, "Overwrite");
        if (dt && ow && *ow == 'F') { http_head(412, "Precondition Failed", "text/plain", 0, 0); return; }
        if (dt == 1) f_unlink(dpath);
        int ok = method[0] == 'M' ? f_rename(path, dpath) : (t == 1 && copy_file(path, dpath));
        fmt(m, sizeof m, "%s: %s %s", who, method[0] == 'M' ? T("переименовал", "renamed") : T("скопировал", "copied"), cn); status_add(m);
        http_head(ok ? (dt ? 204 : 201) : 409, ok ? (dt ? "No Content" : "Created") : "Conflict", "text/plain", 0, 0);
        return;
    }
    if (!sncmp(method, "LOCK", 5)) {                           /* Finder пишет файлы только с "замком": даём (один пользователь — нечего сторожить) */
        read_body();
        char tok[64], b[900];
        fmt(tok, sizeof tok, "opaquelocktoken:runix-%u-%u", now_unix(), (u32)ticks());
        int n = fmt(b, sizeof b, "<?xml version=\"1.0\" encoding=\"utf-8\"?><D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock>"
            "<D:locktype><D:write/></D:locktype><D:lockscope><D:exclusive/></D:lockscope><D:depth>0</D:depth>"
            "<D:timeout>Second-3600</D:timeout><D:locktoken><D:href>%s</D:href></D:locktoken></D:activelock></D:lockdiscovery></D:prop>", tok);
        char e[120]; fmt(e, sizeof e, "Lock-Token: <%s>\r\n", tok);
        if (!t) write_file(path, "", 0);                       /* LOCK на новый файл — создаёт пустой */
        http_head(200, "OK", "application/xml; charset=utf-8", n, e);
        send_all(b, n);
        return;
    }
    if (!sncmp(method, "UNLOCK", 7)) { http_head(204, "No Content", "text/plain", 0, 0); return; }
    if (!sncmp(method, "PROPPATCH", 10)) {                     /* даты и атрибуты Finder — делаем вид, что записали */
        read_body();
        char b[700];
        int n = fmt(b, sizeof b, "<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\"><D:response><D:href>%U</D:href>"
                    "<D:propstat><D:prop/><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response></D:multistatus>", url);
        http_head(207, "Multi-Status", "application/xml; charset=utf-8", n, 0);
        send_all(b, n);
        return;
    }
    http_text(405, "Method Not Allowed", "text/plain", "not supported\n");
}

#ifdef CLOUD
int main(const char *args)
{
    char w[20], a[40], b[20];
    const char *ap = next_word(args, w, sizeof w);
    if (!sncmp(w, "quota", 6)) {                           /* cloud quota ИМЯ МБ  /  cloud quota * МБ  /  cloud quota */
        static char q[1000];
        int n = read_file("/var/cloud.quota", q, sizeof q - 100); if (n < 0) n = 0; q[n] = 0;
        ap = next_word(ap, a, sizeof a); next_word(ap, b, sizeof b);
        if (!a[0]) { puts(n ? q : T("Квот нет: место не ограничено.\n", "No quotas: space is not limited.\n"));
                     puts(T("cloud quota ИМЯ МБ — лимит пользователю, cloud quota * МБ — всем остальным, 0 — убрать\n", "cloud quota NAME MB - limit for a user, cloud quota * MB - for everyone else, 0 - remove\n")); return 0; }
        int o = 0;
        for (char *p = q; *p; ) {
            char *e = p; while (*e && *e != '\n') e++;
            int len = e - p + (*e ? 1 : 0);
            char nm[40]; next_word(p, nm, sizeof nm);
            if (sncmp(nm, a, 40)) { memmove(q + o, p, len); o += len; }
            p += len;
        }
        if (hnum(b) > 0) o += fmt(q + o, 100, "%s %d\n", a, hnum(b));
        write_file("/var/cloud.quota", q, o);
        puts(T("Готово.\n", "Done.\n"));
        return 0;
    }
    char ip[20], info[700];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    u32 z; int data = f_stat("/data", &z) == 2;
    fmt(info, sizeof info, "%s  http://%s:%d/\n\n%s\n%s\n%s",
        T("Адрес (и на телефоне):", "Address (on the phone too):"), ip, PORT,
        T("Вход: имя и пароль любого пользователя Runix — у каждого своя папка.", "Sign in: any Runix user's name and password - each has their own folder."),
        data ? T("Файлы — на разделе /data/cloud: любого размера.", "Files go to /data/cloud: any size.")
             : T("Раздела /data нет: файлы в /home/ИМЯ/Cloud, каждый до 2,5 МБ.", "No /data partition: files go to /home/NAME/Cloud, up to 2.5 MB each."),
        T("Кнопка-ссылка у файла — скачать без пароля (список: /var/cloud.shares).", "The link button on a file - download without a password (list: /var/cloud.shares)."));
    status_draw(T("Облако Runix", "Runix cloud"), info);
    int last = served;
    for (;;) {
        if (want_stop()) break;
        if (net_listen(PORT, 400)) { handle(); net_close(); }
        else sleep_ms(30);
        if (served != last) { last = served; status_draw(T("Облако Runix", "Runix cloud"), info); }
    }
    puts(T("Облако остановлено.\n", "Cloud stopped.\n"));
    return 0;
}
#else
int main(const char *args)
{
    char w[200], user[16];
    const char *a = next_word(args, w, sizeof w);
    if (!sncmp(w, "-ro", 4)) { readonly = 1; a = next_word(a, w, sizeof w); }
    (void)a;
    if (w[0]) scpy(root, w, sizeof root);
    else { user_name(user); fmt(root, sizeof root, "/home/%s/Shared", user[0] ? user : "Admin"); }
    int rl = slen(root);
    while (rl > 1 && root[rl - 1] == '/') root[--rl] = 0;
    big_ok = on_big(root);
    u32 sz;
    if (f_stat(root, &sz) != 2) {
        char par[200]; scpy(par, root, sizeof par);       /* родительская папка (Live CD: /home/ИМЯ ещё нет) */
        for (int i = slen(par) - 1; i > 0; i--) if (par[i] == '/') { par[i] = 0; if (f_stat(par, &sz) != 2) f_mkdir(par); break; }
        if (!f_mkdir(root)) { puts(T("Нет такой папки: ", "No such folder: ")); puts(root); puts("\n"); return 1; }
        char rd[260], txt[300];
        fmt(rd, sizeof rd, "%s/readme.txt", root);
        int n = fmt(txt, sizeof txt, "%s", T("Это общая папка Runix: её видят компьютеры домашней сети (fileshare).\n", "This is the Runix shared folder: computers on the home network can see it (fileshare).\n"));
        write_file(rd, txt, n);
    }
    char ip[20], info[600];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    fmt(info, sizeof info, "%s %s%s\n\n  %s  http://%s:%d/\n  Mac Finder:  %s\n  Windows:     %s\n\n%s",
        T("Папка:", "Folder:"), root, readonly ? T(" (только чтение)", " (read-only)") : "",
        T("Браузер:", "Browser:"), ip, PORT,
        T("Переход -> Подключение к серверу -> этот адрес", "Go -> Connect to Server -> this address"),
        T("Подключить сетевой диск -> этот адрес", "Map network drive -> this address"),
        T("Вход: имя и пароль администратора Runix.", "Sign in: the Runix administrator's name and password."));
    status_draw(T("Файловый сервер Runix", "Runix file server"), info);
    int last = served;
    for (;;) {
        if (want_stop()) break;
        if (net_listen(PORT, 400)) { handle(); net_close(); }
        else sleep_ms(30);
        if (served != last) { last = served; status_draw(T("Файловый сервер Runix", "Runix file server"), info); }
    }
    puts(T("Файловый сервер остановлен.\n", "File server stopped.\n"));
    return 0;
}
#endif
