/* ruinst: 1.1 | Media server: your music, videos and photos on a phone, TV or another computer */
/* rxz */
/* ============================================================
   media — (4.3) медиасервер. Пакет Магазина.

     media              музыка, видео и фото на порту 8200
     media ПАПКА ...    свои папки (до 6)

   По умолчанию — папки Music, Videos, Pictures всех домашних
   папок (/home/ИМЯ/...), а ещё /data и /usb, если есть.
   Открыть: в браузере телефона, телевизора или компьютера
   http://АДРЕС:8200/ — там плеер. Для VLC и других плееров —
   список http://АДРЕС:8200/all.m3u (Медиа -> Открыть URL).
   Файлы отдаются кусками (Range): перематывать можно.
   Без пароля — только для своей домашней сети.
   ============================================================ */
#include "srv.h"

#define PORT 8200
#define CHUNK ((u8 *)0x700000)
#define CHUNKSZ 0x20000
static char roots[12][120];
static int nroots;
static char req[4096];
static int body_at, served;
static char page[120000];
static int pk;
static char ls[16000];

static void P(const char *s) { int l = slen(s); if (pk + l < (int)sizeof page - 1) { memcpy(page + pk, s, l); pk += l; page[pk] = 0; } }
static int kind(const char *n)                      /* 1 музыка, 2 видео, 3 фото, 0 — не наше */
{
    static const char *a[] = { ".mp3", ".wav", ".ogg", ".m4a", ".flac", ".aac", 0 }, *v[] = { ".mp4", ".webm", ".mov", ".m4v", 0 }, *p[] = { ".jpg", ".jpeg", ".png", ".gif", ".webp", ".bmp", 0 };
    for (int i = 0; a[i]; i++) if (ends(n, a[i])) return 1;
    for (int i = 0; v[i]; i++) if (ends(n, v[i])) return 2;
    for (int i = 0; p[i]; i++) if (ends(n, p[i])) return 3;
    return 0;
}
static void add_root(const char *p) { u32 s; if (nroots < 12 && f_stat(p, &s) == 2) scpy(roots[nroots++], p, 120); }
static void default_roots(void)
{
    static char h[4000];
    int n = f_list("/home", h, sizeof h - 1); if (n < 0) n = 0; h[n] = 0;
    for (char *p = h; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (e > p && e[-1] == '/') {
            e[-1] = 0;
            static const char *sub[] = { "Music", "Videos", "Pictures", "Музыка", "Видео", "Фото" };
            for (int i = 0; i < 6; i++) { char d[120], cs[40]; from_utf8(sub[i], cs, sizeof cs); fmt(d, sizeof d, "/home/%s/%s", p, cs); add_root(d); }
            e[-1] = '/';
        }
        *e = c; p = *e ? e + 1 : e;
    }
    add_root("/data"); add_root("/usb");
}

/* обойти папки: каждому медиафайлу — вызов cb (путь в наших кодах, вид) */
static void walk(const char *dir, int depth, void (*cb)(const char *, int))
{
    if (depth > 3) return;
    static char lists[4][4000];
    char *l = lists[depth];
    int n = f_list(dir, l, 3999); if (n < 0) n = 0; l[n] = 0;
    for (char *p = l; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        char full[300];
        if (e > p && e[-1] == '/') { e[-1] = 0; if (*p != '.') { fmt(full, sizeof full, "%s/%s", dir, p); walk(full, depth + 1, cb); } e[-1] = '/'; }
        else if (kind(p)) { fmt(full, sizeof full, "%s/%s", dir, p); cb(full, kind(p)); }
        *e = c; p = *e ? e + 1 : e;
    }
}
static int want_kind, nfound;
static char host[80];
static void card(const char *path, int k)
{
    if (k != want_kind || pk > (int)sizeof page - 3000) return;
    char u[400], nm[200], b[1500];
    to_utf8(path, u, sizeof u);
    const char *base = path; for (const char *q = path; *q; q++) if (*q == '/') base = q + 1;
    to_utf8(base, nm, sizeof nm);
    if (k == 1) fmt(b, sizeof b, "<div class=c><div>🎵 %S</div><audio controls preload=none src=\"/f%U\"></audio></div>", nm, u);
    else if (k == 2) fmt(b, sizeof b, "<div class=c><div>🎬 %S</div><video controls preload=none width=320 src=\"/f%U\"></video></div>", nm, u);
    else fmt(b, sizeof b, "<a class=p href=\"/f%U\"><img loading=lazy src=\"/f%U\" alt=\"%S\"></a>", u, u, nm);
    P(b);
    nfound++;
}
static void m3u(const char *path, int k)
{
    if (k == 3 || pk > (int)sizeof page - 600) return;
    char u[400], b[700];
    to_utf8(path, u, sizeof u);
    const char *base = path; for (const char *q = path; *q; q++) if (*q == '/') base = q + 1;
    char nm[200]; to_utf8(base, nm, sizeof nm);
    fmt(b, sizeof b, "#EXTINF:-1,%s\nhttp://%s/f%U\n", nm, host, u);
    P(b);
}
static void index_page(void)
{
    pk = 0;
    P("<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content=\"width=device-width\"><title>Runix media</title><style>"
      "body{font-family:sans-serif;background:#16181d;color:#e8e8e8;margin:0}header{background:#3b2a6b;padding:14px 18px;font-size:20px}main{padding:12px 18px}"
      "h2{color:#c9b8ff;margin:22px 0 8px}.c{display:inline-block;background:#23262e;border-radius:8px;padding:8px;margin:5px;vertical-align:top}"
      "audio{width:280px}.p img{height:120px;margin:4px;border-radius:6px}a{color:#c9b8ff}</style></head><body><header>📺 Runix media</header><main>");
    static const char *title[] = { "", "Музыка|Music", "Видео|Videos", "Фото|Photos" };
    for (want_kind = 1; want_kind <= 3; want_kind++) {
        char h[80]; const char *t = title[want_kind]; int bar = 0; while (t[bar] != '|') bar++;
        char ru_[40]; memcpy(ru_, t, bar); ru_[bar] = 0;
        fmt(h, sizeof h, "<h2>%s</h2>", ru() ? ru_ : t + bar + 1); P(h);
        nfound = 0;
        for (int i = 0; i < nroots; i++) walk(roots[i], 0, card);
        if (!nfound) P(T("<p style=color:#888>Пусто</p>", "<p style=color:#888>Nothing here</p>"));
    }
    char b[300];
    fmt(b, sizeof b, "<p style=\"margin-top:30px;color:#888\">%s <a href=\"/all.m3u\">all.m3u</a></p></main></body></html>", T("Для VLC и других плееров — список:", "For VLC and other players - the playlist:"));
    P(b);
    http_head(200, "OK", "text/html; charset=utf-8", pk, 0);
    send_all(page, pk);
}
static int allowed(const char *p)                   /* отдаём только из своих папок */
{
    for (const char *q = p; *q; q++) if (q[0] == '.' && q[1] == '.') return 0;
    for (int i = 0; i < nroots; i++) { int l = slen(roots[i]); if (!sncmp(p, roots[i], l) && (p[l] == '/' || !p[l])) return 1; }
    return 0;
}
static void handle(void)
{
    int n = recv_head(req, sizeof req, &body_at, 4000);
    if (body_at < 0 || n <= 0) return;
    char method[16], url[500];
    req_line(req, method, url, sizeof url);
    served++;
    if (!sncmp(url, "/", 2)) { index_page(); return; }
    if (!sncmp(url, "/all.m3u", 9)) {
        hval(header(req, "Host"), host, sizeof host);
        pk = 0; P("#EXTM3U\n");
        for (int i = 0; i < nroots; i++) walk(roots[i], 0, m3u);
        http_head(200, "OK", "audio/x-mpegurl; charset=utf-8", pk, 0);
        send_all(page, pk);
        return;
    }
    if (!sncmp(url, "/f/", 3)) {
        char p[400]; from_utf8(url + 2, p, sizeof p);
        if (!allowed(p)) { http_text(403, "Forbidden", "text/plain", "no\n"); return; }
        const char *base = p; for (const char *q = p; *q; q++) if (*q == '/') base = q + 1;
        if (!header(req, "Range") || !sncmp(header(req, "Range"), "bytes=0-", 8)) status_add(base);
        send_file(p, CHUNK, CHUNKSZ, req);
        return;
    }
    http_text(404, "Not Found", "text/plain", "not found\n");
}

int main(const char *args)
{
    char w[120];
    const char *a = args;
    for (;;) { a = next_word(a, w, sizeof w); if (!w[0]) break; add_root(w); }
    if (!nroots) default_roots();
    char ip[20], info[1500];
    if (!net_my_ip()) net_listen(PORT, 10);
    my_addr(ip);
    int k = fmt(info, sizeof info, "  %s http://%s:%d/\n  VLC:   http://%s:%d/all.m3u\n\n%s\n", T("Браузер:", "Browser:"), ip, PORT, ip, PORT, T("Папки:", "Folders:"));
    for (int i = 0; i < nroots && k < (int)sizeof info - 200; i++) k += fmt(info + k, sizeof info - k, "  %s\n", roots[i]);
    if (!nroots) k += fmt(info + k, sizeof info - k, "  %s\n", T("(нет: положите файлы в /home/ИМЯ/Music, Videos или Pictures)", "(none: put files into /home/NAME/Music, Videos or Pictures)"));
    fmt(info + k, sizeof info - k, "\n%s", T("Без пароля — только для домашней сети.", "No password - for the home network only."));
    int last = -1;
    for (;;) {
        if (served != last) { last = served; status_draw(T("Медиасервер Runix", "Runix media server"), info); }
        if (want_stop()) break;
        if (net_listen(PORT, 400)) { handle(); net_close(); }
        else sleep_ms(20);
    }
    puts(T("Медиасервер остановлен.\n", "Media server stopped.\n"));
    return 0;
}
