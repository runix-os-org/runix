/* ============================================================
   srv.h — (4.3) общее для серверов из Магазина: строки, файлы,
   UTF-8, HTTP (запрос, ответ, вход по паролю), окно состояния.
   Подключают fileshare, rterm, mailsrv, chatsrv, media, alerts.
   ============================================================ */
#ifndef SRV_H
#define SRV_H
#include "../prog/app.h"
#pragma GCC diagnostic ignored "-Wunused-function"

typedef unsigned char u8;
typedef unsigned int u32;

void *memcpy(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned n) { u8 *a = d; while (n--) *a++ = (u8)c; return d; }
void *memmove(void *d, const void *s, unsigned n) { u8 *a = d; const u8 *b = s; if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; } return d; }
static int memcmp(const void *a, const void *b, unsigned n) { const u8 *x = a, *y = b; for (unsigned i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i]; return 0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scpy(char *d, const char *s, int max) { int i = 0; while (s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = 0; }
static int sncmp(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) { if (a[i] != b[i]) return 1; if (!a[i]) return 0; } return 0; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int sncase(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) { if (lower(a[i]) != lower(b[i])) return 1; if (!a[i]) return 0; } return 0; }
static int ends(const char *s, const char *e) { int a = slen(s), b = slen(e); return a >= b && !sncase(s + a - b, e, b + 1); }

/* маленький sprintf: %s %d %u %x %c %S (HTML-экранирование) %U (URL-кодирование) */
static char *out_p, *out_e;
static void o_c(int c) { if (out_p < out_e) *out_p++ = (char)c; }
static void o_s(const char *s) { while (*s) o_c(*s++); }
static void o_u(u32 v, int base) { char b[12]; int i = 0; do { b[i++] = "0123456789abcdef"[v % base]; v /= base; } while (v); while (i) o_c(b[--i]); }
static int vfmt(char *buf, int max, const char *f, __builtin_va_list ap)
{
    out_p = buf; out_e = buf + max - 1;
    for (; *f; f++) {
        if (*f != '%') { o_c(*f); continue; }
        f++;
        int left = 0, zero = 0, w = 0;                    /* (4.3) ширина: %02d, %-16s, %5u */
        if (*f == '-') { left = 1; f++; }
        if (*f == '0') { zero = 1; f++; }
        while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
        char *st = out_p;
        if (*f == 's') o_s(__builtin_va_arg(ap, const char *));
        else if (*f == 'd') { int v = __builtin_va_arg(ap, int); if (v < 0) { o_c('-'); v = -v; } o_u((u32)v, 10); }
        else if (*f == 'u') o_u(__builtin_va_arg(ap, u32), 10);
        else if (*f == 'x') o_u(__builtin_va_arg(ap, u32), 16);
        else if (*f == 'c') o_c(__builtin_va_arg(ap, int));
        else if (*f == 'S') { for (const char *s = __builtin_va_arg(ap, const char *); *s; s++)
                                  if (*s == '<') o_s("&lt;"); else if (*s == '>') o_s("&gt;"); else if (*s == '&') o_s("&amp;"); else if (*s == '"') o_s("&quot;"); else o_c(*s); }
        else if (*f == 'U') { for (const u8 *s = (const u8 *)__builtin_va_arg(ap, const char *); *s; s++)
                                  if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '/' || *s == '.' || *s == '-' || *s == '_') o_c(*s);
                                  else { o_c('%'); o_c("0123456789ABCDEF"[*s >> 4]); o_c("0123456789ABCDEF"[*s & 15]); } }
        else o_c(*f);
        int len = out_p - st;
        if (w > len && out_p + (w - len) <= out_e) {
            int pad = w - len;
            if (left) { while (pad--) *out_p++ = ' '; }
            else { for (int i = len - 1; i >= 0; i--) st[i + pad] = st[i]; char pc = zero ? '0' : ' '; int sg = zero && len && st[pad] == '-'; if (sg) { st[0] = '-'; st[pad] = '0'; } for (int i = sg; i < pad + sg - (sg ? 0 : 0) && i < pad + sg; i++) if (i != pad || !sg) st[i] = pc; out_p += pad; }
        }
    }
    *out_p = 0;
    return out_p - buf;
}
static int fmt(char *buf, int max, const char *f, ...) { __builtin_va_list ap; __builtin_va_start(ap, f); int n = vfmt(buf, max, f, ap); __builtin_va_end(ap); return n; }

/* ---------- файлы (системные вызовы, как в libc портов) ---------- */
#define SYS_OPEN 26
#define SYS_CLOSE 27
#define SYS_READ 28
#define SYS_WRITE 29
#define SYS_LSEEK 30
#define SYS_STAT 31
#define SYS_UNLINK 32
#define SYS_MKDIR 33
#define SYS_RENAME 34
#define SYS_LISTDIR 38
#define SYS_DATE 43
#define SYS_SPAWN 45
#define SYS_LANG 46
#define SYS_CHARMAP 47
static int f_stat(const char *p, u32 *size) { u32 s = 0; int t = sys(SYS_STAT, (int)p, (int)&s, 0); if (size) *size = s; return t; }   /* 0 нет, 1 файл, 2 папка */
static int f_open(const char *p) { return sys(SYS_OPEN, (int)p, 0, 0); }
static int f_read(int fd, void *b, int n) { return sys(SYS_READ, fd, (int)b, n); }
static int f_seek(int fd, int pos) { return sys(SYS_LSEEK, fd, pos, 0); }
static void f_close(int fd) { sys(SYS_CLOSE, fd, 0, 0); }
static int f_unlink(const char *p) { return sys(SYS_UNLINK, (int)p, 0, 0) == 0; }
static int f_mkdir(const char *p) { return sys(SYS_MKDIR, (int)p, 0, 0) == 0; }
static int f_rename(const char *a, const char *b) { return sys(SYS_RENAME, (int)a, (int)b, 0) == 0; }
static int f_list(const char *p, char *out, int max) { return sys(SYS_LISTDIR, (int)p, (int)out, max); }   /* "имя\n", папки — "имя/\n" */
static u32 now_unix(void) { return (u32)sys(SYS_DATE, 0, 0, 0); }
static void log_stamp(char *o)                       /* (4.3) «2026-12-16 11:30» — для журналов (journalctl сортирует по ней) */
{
    u32 t = now_unix(), days = t / 86400, sec = t % 86400; int y = 1970, m = 0;
    for (;;) { int dy = (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 366 : 365; if (days < (u32)dy) break; days -= dy; y++; }
    static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    for (; m < 11; m++) { int l = ml[m] + (m == 1 && y % 4 == 0 && (y % 100 || y % 400 == 0)); if (days < (u32)l) break; days -= l; }
    fmt(o, 20, "%d-%02d-%02d %02u:%02u", y, m + 1, (int)days + 1, sec / 3600, sec / 60 % 60);
}
static int spawn(const char *cmd) { return sys(SYS_SPAWN, (int)cmd, 0, 0); }
static int ru(void) { return sys(SYS_LANG, 0, 0, 0) == 1; }
#define T(r, e) (ru() ? (r) : (e))
/* (4.3) переменные выше 512 КБ — с нуля (ядра до 4.3 обнуляли только первые 512 КБ программы).
   Звать первым делом в main у программ с большими массивами. */
extern char __bss_start[], __bss_end[];
static void bss_clear(void) { for (char *p = __bss_start; p < __bss_end; p++) *p = 0; }

/* ---------- буквы: наши коды <-> UTF-8 ---------- */
static unsigned short cp_of[128];
static void charmap_init(void) { for (int i = 0; i < 128; i++) cp_of[i] = (unsigned short)sys(SYS_CHARMAP, 128 + i, 0, 0); }
static int to_utf8(const char *in, char *out, int max)   /* наш текст -> UTF-8 */
{
    int k = 0;
    if (!cp_of[0]) charmap_init();
    for (const u8 *p = (const u8 *)in; *p && k < max - 4; p++) {
        u32 c = *p < 128 ? *p : cp_of[*p - 128];
        if (c < 0x80) out[k++] = (char)c;
        else if (c < 0x800) { out[k++] = (char)(0xC0 | c >> 6); out[k++] = (char)(0x80 | (c & 63)); }
        else { out[k++] = (char)(0xE0 | c >> 12); out[k++] = (char)(0x80 | (c >> 6 & 63)); out[k++] = (char)(0x80 | (c & 63)); }
    }
    out[k] = 0;
    return k;
}
static int from_utf8(const char *in, char *out, int max)  /* UTF-8 -> наш текст */
{
    int k = 0;
    if (!cp_of[0]) charmap_init();
    for (const u8 *q = (const u8 *)in; *q && k < max - 1; q++) {
        u32 cp = *q;
        if (cp >= 0xC0 && cp < 0xE0 && q[1]) { cp = ((cp & 0x1F) << 6) | (q[1] & 0x3F); q++; }
        else if (cp >= 0xE0 && cp < 0xF0 && q[1] && q[2]) { cp = ((cp & 0x0F) << 12) | ((q[1] & 0x3F) << 6) | (q[2] & 0x3F); q += 2; }
        else if (cp >= 0xF0) { q += 3; continue; }
        else if (cp >= 0x80) continue;
        if (cp < 128) { out[k++] = (char)cp; continue; }
        int c = '?';
        for (int i = 0; i < 128; i++) if (cp_of[i] == cp) { c = 128 + i; break; }
        out[k++] = (char)c;
    }
    out[k] = 0;
    return k;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static void url_decode(const char *in, char *out, int max)   /* %D0%9F -> байты; + -> пробел */
{
    int k = 0;
    for (; *in && k < max - 1; in++) {
        if (*in == '%' && hexv(in[1]) >= 0 && hexv(in[2]) >= 0) { out[k++] = (char)(hexv(in[1]) * 16 + hexv(in[2])); in += 2; }
        else if (*in == '+') out[k++] = ' ';
        else out[k++] = *in;
    }
    out[k] = 0;
}
static int b64_decode(const char *in, u8 *out, int max)
{
    int v = 0, bits = 0, k = 0;
    for (; *in && *in != '\r' && *in != '\n'; in++) {
        int c = *in, d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) continue;
        v = v << 6 | d; bits += 6;
        if (bits >= 8) { bits -= 8; if (k < max) out[k++] = (u8)(v >> bits); }
    }
    return k;
}
static int b64_encode(const u8 *in, int n, char *out)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int k = 0;
    for (int i = 0; i < n; i += 3) {
        u32 v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[k++] = t[v >> 18]; out[k++] = t[v >> 12 & 63];
        out[k++] = i + 1 < n ? t[v >> 6 & 63] : '='; out[k++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[k] = 0;
    return k;
}
static void ip_str(u32 ip, char *o) { fmt(o, 16, "%u.%u.%u.%u", ip & 255, ip >> 8 & 255, ip >> 16 & 255, ip >> 24); }

/* ---------- сеть ---------- */
static int send_all(const void *b, int n)
{
    return n <= 0 || net_send(b, n) > 0;       /* ядро шлёт всё сразу: 1 — ушло, 0 — соединение порвалось */
}
static int send_s(const char *s) { return send_all(s, slen(s)); }
/* прочитать до пустой строки (или до max); ответ — сколько байт, *body — где тело */
static int recv_head(char *buf, int max, int *body, int wait_ms)
{
    int n = 0, idle = 0;
    *body = -1;
    while (n < max - 1) {
        int r = net_recv_wait(buf + n, max - 1 - n);
        if (r < 0) break;
        if (r == 0) { idle += 200; if (idle >= wait_ms) break; continue; }
        idle = 0;
        n += r; buf[n] = 0;
        for (int i = n - r > 3 ? n - r - 3 : 0; i + 3 < n; i++)
            if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') { *body = i + 4; return n; }
    }
    buf[n] = 0;
    return n;
}
static int recv_more(char *buf, int have, int want, int wait_ms)   /* дочитать тело до want байт */
{
    int idle = 0;
    while (have < want) {
        int r = net_recv_wait(buf + have, want - have);
        if (r < 0) break;
        if (r == 0) { idle += 200; if (idle >= wait_ms) break; continue; }
        idle = 0; have += r;
    }
    return have;
}
static const char *header(const char *req, const char *name)   /* значение заголовка или 0 */
{
    int l = slen(name);
    for (const char *p = req; *p; p++) {
        if (p != req && p[-1] != '\n') continue;
        if (p[0] == '\r' && p[1] == '\n') return 0;
        if (!sncase(p, name, l) && p[l] == ':') { p += l + 1; while (*p == ' ') p++; return p; }
    }
    return 0;
}
static int hnum(const char *v) { int n = 0; if (v) while (*v >= '0' && *v <= '9') n = n * 10 + *v++ - '0'; return n; }
static void hval(const char *v, char *out, int max) { int i = 0; if (v) while (*v && *v != '\r' && *v != '\n' && i < max - 1) out[i++] = *v++; out[i] = 0; }
/* "GET /путь HTTP/1.1" -> метод и путь (уже декодированный, в UTF-8) */
static void req_line(const char *req, char *method, char *path, int pmax)
{
    int i = 0;
    while (*req && *req != ' ' && i < 15) method[i++] = *req++;
    method[i] = 0;
    while (*req == ' ') req++;
    char raw[512]; i = 0;
    while (*req && *req != ' ' && *req != '?' && i < 511) raw[i++] = *req++;
    raw[i] = 0;
    url_decode(raw, path, pmax);
}
static const char *query(const char *req) { while (*req && *req != ' ') req++; while (*req == ' ') req++; while (*req && *req != ' ' && *req != '?') req++; return *req == '?' ? req + 1 : ""; }
/* поле формы name=значение (из a=1&b=2) -> UTF-8 */
static int form(const char *q, const char *name, char *out, int max)
{
    int l = slen(name);
    for (const char *p = q; *p; ) {
        if (!sncmp(p, name, l) && p[l] == '=') {
            p += l + 1;
            char raw[1024]; int i = 0;
            while (*p && *p != '&' && *p != ' ' && *p != '\r' && i < 1023) raw[i++] = *p++;
            raw[i] = 0;
            url_decode(raw, out, max);
            return 1;
        }
        while (*p && *p != '&') p++;
        if (*p) p++;
    }
    out[0] = 0;
    return 0;
}
/* вход по паролю администратора Runix (Basic): 1 — пускаем */
static int basic_ok(const char *req, char *who)
{
    const char *a = header(req, "Authorization");
    if (!a || sncase(a, "Basic ", 6)) return 0;
    u8 up[128]; int n = b64_decode(a + 6, up, 127); up[n] = 0;
    char *c = (char *)up; while (*c && *c != ':') c++;
    if (!*c) return 0;
    *c = 0;
    char name[64], pass[64];
    from_utf8((char *)up, name, 64); from_utf8(c + 1, pass, 64);
    if (!admin_ok(name, pass)) return 0;
    if (who) scpy(who, name, 24);
    return 1;
}
static void http_head(int code, const char *status, const char *type, long len, const char *extra)
{
    char h[600];
    if (len >= 0) fmt(h, sizeof h, "HTTP/1.1 %d %s\r\nServer: Runix\r\nContent-Type: %s\r\nContent-Length: %u\r\nConnection: close\r\n%s\r\n", code, status, type, (u32)len, extra ? extra : "");
    else fmt(h, sizeof h, "HTTP/1.1 %d %s\r\nServer: Runix\r\nContent-Type: %s\r\nConnection: close\r\n%s\r\n", code, status, type, extra ? extra : "");
    send_s(h);
}
static void http_text(int code, const char *status, const char *type, const char *body)
{
    int n = slen(body);
    http_head(code, status, type, n, 0);
    send_all(body, n);
}
static void need_login(const char *realm)
{
    char e[120]; fmt(e, sizeof e, "WWW-Authenticate: Basic realm=\"%s\", charset=\"UTF-8\"\r\n", realm);
    static const char b[] = "<html><body><h1>401</h1><p>Runix: administrator name and password.</p></body></html>";
    http_head(401, "Unauthorized", "text/html; charset=utf-8", sizeof b - 1, e);
    send_all(b, sizeof b - 1);
}
static const char *mime_of(const char *p)
{
    static const char *t[] = { ".html", "text/html; charset=utf-8", ".htm", "text/html; charset=utf-8", ".txt", "text/plain; charset=utf-8",
        ".css", "text/css", ".js", "text/javascript", ".png", "image/png", ".jpg", "image/jpeg", ".jpeg", "image/jpeg", ".gif", "image/gif",
        ".bmp", "image/bmp", ".webp", "image/webp", ".svg", "image/svg+xml", ".mp3", "audio/mpeg", ".wav", "audio/wav", ".ogg", "audio/ogg",
        ".m4a", "audio/mp4", ".flac", "audio/flac", ".mp4", "video/mp4", ".webm", "video/webm", ".mov", "video/quicktime", ".pdf", "application/pdf",
        ".zip", "application/zip", ".mid", "audio/midi", 0 };
    for (int i = 0; t[i]; i += 2) if (ends(p, t[i])) return t[i + 1];
    return "application/octet-stream";
}
/* отдать файл (с Range — видео и музыку можно перематывать); buf — кусок памяти для чтения */
static void send_file(const char *path, u8 *buf, int bufsz, const char *req)
{
    u32 size;
    int fd = f_open(path);
    if (fd < 0 || f_stat(path, &size) != 1) { if (fd >= 0) f_close(fd); http_text(404, "Not Found", "text/plain", "not found\n"); return; }
    u32 from = 0, to = size ? size - 1 : 0;
    const char *r = header(req, "Range");
    int part = 0;
    if (r && !sncmp(r, "bytes=", 6) && size) {
        r += 6;
        u32 a = 0, b = 0; int hb = 0;
        while (*r >= '0' && *r <= '9') a = a * 10 + *r++ - '0';
        if (*r == '-') { r++; while (*r >= '0' && *r <= '9') { b = b * 10 + *r++ - '0'; hb = 1; } }
        if (a < size) { from = a; to = hb && b < size && b >= a ? b : size - 1; part = 1; }
    }
    u32 len = size ? to - from + 1 : 0;
    char e[120];
    if (part) fmt(e, sizeof e, "Accept-Ranges: bytes\r\nContent-Range: bytes %u-%u/%u\r\n", from, to, size);
    else fmt(e, sizeof e, "Accept-Ranges: bytes\r\n");
    http_head(part ? 206 : 200, part ? "Partial Content" : "OK", mime_of(path), len, e);
    f_seek(fd, from);
    while (len) {
        int want = len > (u32)bufsz ? bufsz : (int)len;
        int got = f_read(fd, buf, want);
        if (got <= 0 || !send_all(buf, got)) break;
        len -= got;
    }
    f_close(fd);
}

/* ---------- окно состояния: заголовок, адрес, журнал ---------- */
static char lines[8][78];
static int nlines;
static int in_bg(void) { static int v = -1; if (v < 0) v = sys(SYS_NET, 18, 0, 0) == 1; return v; }   /* (4.3) запущен службой сервера: на экран не пишем */
static void status_draw(const char *title, const char *info)
{
    if (in_bg()) return;
    clear();
    color(14); puts(title); puts("\n");
    color(7); puts(info); puts("\n\n");
    color(8); puts(T("Последнее:\n", "Recent:\n"));
    color(7);
    for (int i = 0; i < nlines; i++) { puts("  "); puts(lines[i]); puts("\n"); }
    color(8); puts(T("\nEsc или q — остановить.\n", "\nEsc or q - stop.\n"));
    color(7);
}
static void status_add(const char *s)
{
    if (nlines == 8) { for (int i = 0; i < 7; i++) scpy(lines[i], lines[i + 1], 78); nlines = 7; }
    int h = time_hms();
    fmt(lines[nlines++], 78, "%c%c:%c%c  %s", '0' + h / 100000, '0' + h / 10000 % 10, '0' + h / 1000 % 10, '0' + h / 100 % 10, s);
}
static int want_stop(void) { if (sys(SYS_NET, 25, 0, 0) == 1) return 1; if (!key_ready()) return 0; int k = getkey(); return k == 27 || k == 'q' || k == 'Q'; }
static void my_addr(char *o) { ip_str(net_my_ip(), o); }
#endif
