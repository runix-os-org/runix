/* ============================================================
   httpd.c — веб-сервер Runix: отдаёт файлы из папки /www.

     httpd start [ПАПКА]   запустить (в фоне)
     httpd stop            остановить
     httpd                 состояние

   Как работает: фоновая задача ждёт входящее соединение на
   порт 80 (tcp_accept), читает запрос "GET /путь HTTP/1.1",
   находит файл и отвечает "HTTP/1.0 200 OK" + сам файл.
   Если путь — папка: index.html, а если его нет — список файлов.

   С Mac: VirtualBox пересылает порт 8080 Mac'а на порт 80
   Runix — открой в Safari  http://localhost:8080/
   ============================================================ */
#include "runix.h"

static int running, task_id = -1, served;
/* (4.7) несколько гостей сразу: одинаковых задач httpd — до HW, у каждой своё соединение (tcp.c), свой запрос,
   свои буферы и своё шифрование. Кто медленный — держит только свою задачу. Память: у первой — BIG(10), у остальных —
   161..163 МБ. Там же драйвер Wi-Fi ath9: он работает — у нас одна задача; нас много — он не грузится (wlan.c) */
#define HW 8
#define HW_MEM   0xA100000u
#define HW_STEP  0x40000u
struct hwork { int secure_, req_len_, body_at_; char req_[4096]; };
static volatile int wt[HW];                              /* номер задачи + 1 */
int httpd_many;                                          /* память 161..163 МБ занята */
u8 *httpd_mem(void) { int t = task_current() + 1; for (int i = 1; i < HW; i++) if (wt[i] == t) return (u8 *)(unsigned long)(HW_MEM + (i - 1) * HW_STEP); return (u8 *)BIG(10); }
#define WK ((struct hwork *)(httpd_mem() + 0x3C000))
#define secure  (WK->secure_)
#define req     (WK->req_)
#define req_len (WK->req_len_)
#define body_at (WK->body_at_)
/* страница управления, прокси и скрипты сервера — по одному */
static volatile int one_t;
static void one(int on)
{
    if (!on) { one_t = 0; return; }
    for (;;) { irq_off(); int ok = !one_t || !task_alive(one_t - 1); if (ok) one_t = task_current() + 1; irq_on(); if (ok) return; sleep_ms(10); }
}
int tlss_accept(void); int tlss_write(const void *d, int len); int tlss_read(u8 *b, int max, int t); void tlss_close(void);
static int w_(const void *d, int len) { return secure ? tlss_write(d, len) : tcp_write(d, len); }
static int r_(u8 *b, int max, int t) { return secure ? tlss_read(b, max, t) : tcp_read(b, max, t); }
int httpd_secure(void) { return secure; }
static char root[FS_PATH_MAX] = "/www";

/* Есть ли w внутри s? */
static int strstr_simple(const char *s, const char *w)
{
    int n = strlen(w);
    for (; *s; s++) if (memcmp(s, w, n) == 0) return 1;
    return 0;
}

static const char *mime(const char *p)
{
    int l = strlen(p);
    const char *e = l > 4 ? p + l - 4 : p;
    if (!strcmp(e, "html") || !strcmp(e, ".htm")) return "text/html";
    if (!strcmp(e, ".txt") || !strcmp(e, ".bas") || !strcmp(e, ".mus")) return "text/plain";
    if (!strcmp(e, ".bmp")) return "image/bmp";
    if (!strcmp(e, ".png")) return "image/png";
    if (!strcmp(e, ".jpg") || !strcmp(e, "jpeg")) return "image/jpeg";
    if (!strcmp(e, ".gif")) return "image/gif";          /* (4.7) эти картинки браузер предлагал скачать */
    if (!strcmp(e, "webp")) return "image/webp";
    if (!strcmp(e, ".svg")) return "image/svg+xml";
    if (!strcmp(e, ".css")) return "text/css";
    return "application/octet-stream";
}

static void send_text(int code, const char *status, const char *type, const char *body, int len)
{
    char head[200];
    ksprintf(head, "HTTP/1.0 %d %s\r\nServer: Runix/1.4\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
             code, status, type, len);
    w_(head, strlen(head));
    if (len) w_(body, len);
}

static int esc(char *o, int max, const char *s)          /* (4.5) имя файла в HTML: < > & " — заменить, чтобы имя не стало кодом страницы */
{
    int n = 0;
    for (; *s && n < max - 7; s++) {
        const char *r = *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '&' ? "&amp;" : *s == '"' ? "&quot;" : *s == '\'' ? "&#39;" : 0;
        if (r) { int l = strlen(r); memcpy(o + n, r, l); n += l; } else o[n++] = *s;
    }
    o[n] = 0;
    return n;
}
/* Список файлов папки — маленькая HTML-страница */
static void send_listing(const char *dir, const char *url)
{
    char *page = (char *)httpd_mem();                  /* (4.5) тот же буфер, что у send_file: модулю тесно */
    struct fs_item *items = (struct fs_item *)(httpd_mem() + 0x10000);
    int n = fs_list(dir, items, 200), k = 0;
    char u[600], nm[300];
    esc(u, sizeof u, url);
    ksprintf(page, "<html><head><title>Runix: %s</title></head><body><h1>Index of %s</h1><ul>", u, u);
    k = strlen(page);
    for (int i = 0; i < n && k < 0xF000; i++) {
        esc(nm, sizeof nm, items[i].name);
        ksprintf(page + k, "<li><a href=\"%s%s%s\">%s%s</a>  %u bytes", u, url[strlen(url) - 1] == '/' ? "" : "/",
                 nm, nm, items[i].is_dir ? "/" : "", items[i].size);
        k += strlen(page + k);
    }
    ksprintf(page + k, "</ul><hr><p>Runix web server</p></body></html>");
    k += strlen(page + k);
    send_text(200, "OK", "text/html", page, k);
}

/* (3.5) значение заголовка (без учёта больших букв в имени): "Range", "Authorization"... */
const char *httpd_header(const char *name)
{
    int l = strlen(name);
    for (const char *p = req; *p && p < req + body_at; p++) {
        if (p != req && p[-1] != '\n') continue;
        int i = 0;
        for (; i < l; i++) { char a = p[i], b = name[i]; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) break; }
        if (i == l && p[l] == ':') { p += l + 1; while (*p == ' ') p++; return p; }
    }
    return 0;
}
/* (3.5) тело запроса (POST) — уже прочитано целиком (до 4 КБ) */
const char *httpd_body(int *len) { *len = req_len - body_at; return req + body_at; }
void httpd_send(int code, const char *status, const char *type, const char *body, int len) { send_text(code, status, type, body, len); }
void httpd_send_raw(const char *head, const char *body, int len) { w_(head, strlen(head)); if (len) w_(body, len); }

/* (3.5) отдать файл кусками (любой величины) и с Range: Магазин качает большие пакеты частями */
static void send_file(const char *path, u32 size)
{
    u32 from = 0, to = size ? size - 1 : 0;
    int partial = 0;
    const char *r = httpd_header("Range");
    if (r && !memcmp(r, "bytes=", 6) && size) {
        r += 6;
        u32 a = 0, b = 0; int hb = 0;
        while (*r >= '0' && *r <= '9') a = a * 10 + *r++ - '0';
        if (*r == '-') { r++; while (*r >= '0' && *r <= '9') { b = b * 10 + *r++ - '0'; hb = 1; } }
        if (a >= size) { send_text(416, "Range Not Satisfiable", "text/plain", "", 0); return; }
        from = a; to = hb && b < size ? b : size - 1;
        if (to < from) to = from;
        partial = 1;
    }
    char head[300];
    u32 len = size ? to - from + 1 : 0;
    if (partial) ksprintf(head, "HTTP/1.0 206 Partial Content\r\nServer: Runix\r\nContent-Type: %s\r\nContent-Length: %u\r\nContent-Range: bytes %u-%u/%u\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n",
                          mime(path), len, from, to, size);
    else ksprintf(head, "HTTP/1.0 200 OK\r\nServer: Runix\r\nContent-Type: %s\r\nContent-Length: %u\r\nAccept-Ranges: bytes\r\nConnection: close\r\n\r\n", mime(path), len);
    w_(head, strlen(head));
    u8 *buf = httpd_mem();
    while (len) {
        int want = len > 0x20000 ? 0x20000 : (int)len;   /* выше 128 КБ — буферы HTTPS и сертификат (tlss.c): не трогать и без шифрования */
        int got = fs_read_at(path, from, buf, want);
        if (got <= 0) break;
        if (w_(buf, got) <= 0) break;                /* гость ушёл */
        from += got; len -= got;
    }
}

static void handle(void)
{
    int n = 0;
    body_at = 0;
    u32 t0 = timer_ticks();                             /* (4.5) на весь запрос — 20 секунд: гость "по букве" не держит сервер вечно */
    while (n < (int)4096 - 1 && timer_ticks() - t0 < 20 * TIMER_HZ) {   /* заголовки кончаются пустой строкой */
        int r = r_((u8 *)req + n, 4096 - 1 - n, 3000);
        if (r <= 0) break;
        n += r;
        req[n] = 0;
        for (int i = 3; i < n; i++) if (req[i - 3] == '\r' && req[i - 2] == '\n' && req[i - 1] == '\r' && req[i] == '\n') { body_at = i + 1; break; }
        if (body_at) break;
    }
    req[n] = 0;
    if (!body_at) body_at = n;
    req_len = n;
    {                                                   /* (3.5) тело POST — дочитать (Content-Length) */
        const char *cl = httpd_header("Content-Length");
        int want = 0;
        if (cl) while (*cl >= '0' && *cl <= '9') { want = want * 10 + *cl++ - '0'; if (want > 1000000) want = 1000000; }
        while (req_len - body_at < want && req_len < (int)4096 - 1 && timer_ticks() - t0 < 20 * TIMER_HZ) {
            int r = r_((u8 *)req + req_len, 4096 - 1 - req_len, 3000);
            if (r <= 0) break;
            req_len += r;
        }
        req[req_len] = 0;
    }
    { int pp = proxy_port(httpd_header("Host")); if (pp) { one(1); proxy_pass(pp, req, req_len, w_, secure); one(0); served++; return; } }   /* (4.3) обратный прокси (debsrv.c) */
    int post = !memcmp(req, "POST ", 5);
    if (memcmp(req, "GET ", 4) != 0 && !post) { send_text(400, "Bad Request", "text/plain", "Only GET\n", 9); return; }
    char url[128], path[FS_PATH_MAX * 2];
    int i = 0;
    for (const char *p = req + (post ? 5 : 4); *p && *p != ' ' && *p != '?' && i < 127; p++) url[i++] = *p;
    url[i] = 0;
    if (strstr_simple(url, "..")) { send_text(403, "Forbidden", "text/plain", "No\n", 3); return; }   /* не выпускать за /www */
    if (!memcmp(url, "/admin", 6) && (url[6] == 0 || url[6] == '/')) { one(1); server_admin_page(post); one(0); served++; return; }   /* (3.5) Runix Server */
    if (post) { send_text(405, "Method Not Allowed", "text/plain", "Only GET\n", 9); return; }
    {
        const char *repo = server_store_dir();           /* (3.5) зеркало Магазина: http://СЕРВЕР/repo/... */
        if (repo && !memcmp(url, "/repo", 5) && (url[5] == 0 || url[5] == '/')) ksprintf(path, "%s%s", repo, url + 5);
        else {                                           /* (4.3) несколько сайтов: /www/sites/ИМЯ (по адресу из Host) */
            char h[48]; const char *hp = httpd_header("Host"); int k = 0; u32 z;
            if (hp) while (*hp > ' ' && *hp != ':' && *hp != '/' && k < 47) { char c = *hp++; h[k++] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
            h[k] = 0;
            ksprintf(path, "%s/sites/%s", root, h);
            if (!k || h[0] == '.' || fs_stat(path, &z) != 2) ksprintf(path, "%s%s", root, url);
            else ksprintf(path, "%s/sites/%s%s", root, h, url);
        }
    }
    int l = strlen(path);
    if (l > 1 && path[l - 1] == '/') path[--l] = 0;
    u32 sz;
    int t = fs_stat(path, &sz);
    if (t == 2) {                                       /* папка: index.html или список */
        char idx[FS_PATH_MAX * 2 + 16];
        ksprintf(idx, "%s/index.html", path);
        if (strlen(idx) < sizeof(path) && fs_stat(idx, &sz) == 1) { memcpy(path, idx, strlen(idx) + 1); t = 1; }
        else { send_listing(path, url); served++; return; }
    }
    if (t == 1 && l > 4 && !strcmp(path + l - 4, ".rjs")) {   /* (4.3) JavaScript на сервере: скрипты страницы — здесь, браузеру — готовый HTML */
        one(1); char *o; int m = rjs_render(path, req + (post ? 5 : 4), &o);
        if (m < 0) send_text(500, "Error", "text/plain", "JavaScript: no module or memory\n", 32); else send_text(200, "OK", "text/html; charset=utf-8", o, m);
        one(0); served++; return;
    }
    if (t != 1) {
        static const char nf[] = "<html><body><h1>404 - not found</h1><p>Runix has no such page.</p></body></html>";
        send_text(404, "Not Found", "text/html", nf, sizeof(nf) - 1);
        return;
    }
    send_file(path, sz);
    served++;
}

static void server_task(void)
{
    int me = -1; irq_off();
    for (int i = 0; i < (httpd_many ? HW : 1) && me < 0; i++) if (!wt[i] || !task_alive(wt[i] - 1)) { me = i; wt[i] = task_current() + 1; }
    irq_on();
    if (me < 0) return;
    memset(WK, 0, sizeof(struct hwork));
    while (running) {
        int got = tcp_accept2(80, 443, 500);            /* (4.3) своё соединение: замок не нужен */
        secure = got == 443;
        if (got && (!secure || tlss_accept())) { handle(); if (secure) tlss_close(); }
        if (got) tcp_finish();
        secure = 0;
    }
    if (!me) task_id = -1;
    wt[me] = 0;
}
static int tasks_start(void)                             /* первая — главная: без неё сервера нет; остальных — сколько вышло */
{
    httpd_many = BOOT_MEM_KB >= 319 * 1024 && *(volatile u32 *)ATH9_BASE != ATH9_MAGIC;
    task_id = task_create("httpd", server_task);
    if (task_id < 0) return 0;
    for (int i = 1; httpd_many && i < HW; i++) if ((!wt[i] || !task_alive(wt[i] - 1)) && task_create("httpd", server_task) < 0) break;
    return 1;
}

static void make_default_site(void)
{
    u32 sz;
    if (fs_stat(root, &sz) == 2) return;
    fs_mkdir(root);
    static const char page[] =
        "<html><head><title>Hello from Runix!</title></head><body>"
        "<h1>Hello from Runix!</h1>"
        "<p>This page is served by the Runix web server - a tiny operating system "
        "written from scratch. The file is /www/index.html: edit it in Runix and reload.</p>"
        "<ul><li><a href=\"/files/\">Files in /www/files</a></li></ul>"
        "</body></html>";
    char p[FS_PATH_MAX];
    ksprintf(p, "%s/index.html", root);
    fs_write_file(p, page, sizeof(page) - 1);
    ksprintf(p, "%s/files", root);
    fs_mkdir(p);
    ksprintf(p, "%s/files/hello.txt", root);
    fs_write_file(p, "Hello from Runix!\n", 18);
}

/* (3.5) для Runix Server: работает ли, сколько запросов, запустить тихо */
int httpd_running(void) { return running && task_id >= 0 && task_alive(task_id); }   /* задачу могли убить (kill) */
int httpd_served(void) { return served; }
static int hand_stop;                                   /* остановили командой — сторож сервера не перезапускает */
int httpd_hand_stopped(void) { return hand_stop; }
int httpd_start_quiet(void)
{
    if (httpd_running()) return 1;
    if (!net_up() && !net_init()) return 0;
    make_default_site();
    running = 1;
    if (!tasks_start()) { running = 0; return 0; }
    return 1;
}

void cmd_httpd(char *arg)
{
    if (memcmp(arg, "start", 5) == 0) {
        if (httpd_running()) { kprintf("The web server is already running (serving %s).\n", root); return; }
        const char *dir = arg + 5;
        while (*dir == ' ') dir++;
        if (*dir) { int l = strlen(dir); if (l >= FS_PATH_MAX) return; memcpy(root, dir, l + 1); }
        if (!net_up() && !net_init()) { kprintf("No network.\n"); return; }
        make_default_site();
        running = 1;
        hand_stop = 0;
        if (!tasks_start()) { running = 0; kprintf("Too many tasks.\n"); return; }
        char ip[16]; u8 mac[6]; u32 a, g, m, d;
        net_info(mac, &a, &g, &m, &d); ip_to_str(a, ip);
        shell_set_color(LIGHTGREEN);
        kprintf("Web server started: files from %s, port 80 (address %s).\n", root, ip);
        shell_set_color(0);
        kprintf("On the Mac open:  http://localhost:8080/   (VirtualBox forwards 8080 -> 80)\n");
        kprintf("Also https://%s/ (own certificate).\n", ip);
        return;
    }
    if (strcmp(arg, "stop") == 0) {
        if (!running) { kprintf("The web server is not running.\n"); return; }
        running = 0;
        hand_stop = 1;
        kprintf("Web server stopped (served %d requests).\n", served);
        return;
    }
    if (running) kprintf("Web server: running, files from %s, %d requests served.\n", root, served);
    else kprintf("Web server: stopped.  httpd start [FOLDER] - start (default /www)\n");
}
