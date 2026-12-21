/* ============================================================
   ws.c — (4.1) WebSocket для браузера: ws:// и wss://.

   WebSocket — "трубка", которая остаётся открытой: сервер может
   прислать сообщение в любой момент (чаты, игры, биржи). Начало —
   обычный HTTP-запрос "Upgrade: websocket", сервер отвечает
   "101 Switching Protocols", и дальше по тому же соединению идут
   кадры: байт "что это" (текст 1, двоичный 2, закрыть 8, ping 9,
   pong 10), длина, у наших кадров — ещё 4 байта маски (XOR).

   У Runix одно главное сетевое соединение на всю систему (им грузятся
   страницы). WebSocket идёт по второму, "боковому" (tcp_side): его
   память — здесь, в модуле. Одна трубка за раз. Страница проверяет
   почту трубки таймером (setInterval в JS, 10 раз в секунду).
   ============================================================ */
#include "js.h"

#define ARG(i) ((i) < n ? a[i] : js_undef)
#define NATIVE(name) static jv name(jv self, jv *a, int n, jv data)
#define UNUSED (void)self; (void)a; (void)n; (void)data

#ifndef JS_HOST
const char *js_page_url(void);
static u8 side_tcp[65536 + 256];               /* приём бокового TCP */
static u8 side_tls[40 * 1024];                 /* разговор TLS (wss://) */
static u8 wsin[70000];                           /* пришло, ещё не разобрано на кадры */
static u8 msg[65536];                           /* сообщение из нескольких кадров */
static int ws_on, ws_tls, mem_ok, in_n, msg_n;

static int s_write(const u8 *d, int n) { return ws_tls ? tls_write(d, n) : tcp_write(d, n); }

static int frame(int op, const u8 *d, int n)   /* наш кадр: всегда с маской */
{
    static u8 fb[66000];
    if (n > (int)sizeof fb - 16) return 0;
    int h = 0;
    fb[h++] = 0x80 | op;
    if (n < 126) fb[h++] = 0x80 | n;
    else { fb[h++] = 0x80 | 126; fb[h++] = n >> 8; fb[h++] = n; }
    u8 m[4];
    random_bytes(m, 4);
    memcpy(fb + h, m, 4); h += 4;
    for (int i = 0; i < n; i++) fb[h + i] = d[i] ^ m[i & 3];
    return s_write(fb, h + n);
}

void ws_close_now(void)
{
    if (!ws_on) return;
    tcp_side(1);
    u8 c[2] = { 1000 >> 8, 1000 & 255 };       /* 1000 — "закрыто нормально" */
    frame(8, c, 2);
    if (ws_tls) tls_close();
    tcp_close();
    tcp_side(0);
    ws_on = 0; in_n = msg_n = 0;
}

static void b64(const u8 *s, int n, char *out)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int o = 0;
    for (int i = 0; i < n; i += 3) {
        u32 v = s[i] << 16 | (i + 1 < n ? s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        out[o++] = t[v >> 18 & 63]; out[o++] = t[v >> 12 & 63];
        out[o++] = i + 1 < n ? t[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = 0;
}

static int s_read(u8 *b, int max, int t) { return ws_tls ? tls_read(b, max, t) : tcp_read(b, max, t); }

NATIVE(w_open)
{
    UNUSED;
    ws_close_now();
    struct jstr *u = js_tostr(ARG(0));
    const char *s = u->d;
    int tls = 0;
    if (!memcmp(s, "wss://", 6)) { tls = 1; s += 6; }
    else if (!memcmp(s, "ws://", 5)) s += 5;
    else if (!memcmp(s, "https://", 8)) { tls = 1; s += 8; }
    else if (!memcmp(s, "http://", 7)) s += 7;
    else return jnum(0);
    char host[128], hosthdr[140], path[600];
    int port = tls ? 443 : 80, k = 0;
    while (*s && *s != '/' && *s != ':' && *s != '?' && *s != '#' && k < 127) host[k++] = *s++;
    host[k] = 0;
    if (*s == ':') { s++; port = 0; while (*s >= '0' && *s <= '9') port = port * 10 + *s++ - '0'; }
    k = 0;
    if (*s != '/') path[k++] = '/';
    while (*s && *s != '#' && k < (int)sizeof path - 1) path[k++] = *s++;
    path[k] = 0;
    if (port == (tls ? 443 : 80)) ksprintf(hosthdr, "%s", host); else ksprintf(hosthdr, "%s:%d", host, port);
    char origin[160];                           /* откуда страница: схема://сайт */
    const char *pu = js_page_url();
    k = 0;
    for (int sl = 0; pu[k] && k < 159; k++) { if (pu[k] == '/' && ++sl == 3) break; origin[k] = pu[k]; }
    origin[k] = 0;
    if (memcmp(origin, "http", 4)) ksprintf(origin, "null");
    if (!mem_ok) mem_ok = tcp_side_mem(side_tcp, sizeof side_tcp) && tls_side_mem(side_tls, sizeof side_tls);
    if (!mem_ok) { klog("ws: no memory for the second connection"); return jnum(0); }
    if (!net_up() && !net_init()) return jnum(0);
    u32 ip = (host[0] >= '0' && host[0] <= '9') ? str_to_ip(host) : !strcmp(host, "localhost") ? str_to_ip("127.0.0.1") : dns_lookup(host);
    if (!ip) return jnum(0);
    tcp_side(1);
    ws_tls = tls;
    int ok = tcp_connect(ip, port);
    if (ok && tls) ok = tls_connect(host);
    if (ok) {
        u8 key[16]; char k64[28];
        random_bytes(key, 16);
        b64(key, 16, k64);
        static char req[1400];
        ksprintf_n(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                   "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nOrigin: %s\r\nUser-Agent: Mozilla/5.0 (Runix) RunixBrowser/4.1\r\n\r\n",
                   path, hosthdr, k64, origin);
        ok = s_write((const u8 *)req, strlen(req));
    }
    in_n = 0;
    int hdr_end = -1;
    u32 until = timer_ticks() + 8 * TIMER_HZ;
    while (ok && hdr_end < 0 && timer_ticks() < until && in_n < (int)sizeof wsin - 2048) {
        int r = s_read(wsin + in_n, 2048, 1000);
        if (r < 0) { ok = 0; break; }
        in_n += r;
        for (int i = 3; i < in_n; i++) if (wsin[i - 3] == '\r' && wsin[i - 2] == '\n' && wsin[i - 1] == '\r' && wsin[i] == '\n') { hdr_end = i + 1; break; }
    }
    if (ok && (hdr_end < 12 || memcmp(wsin + 9, "101", 3))) ok = 0;   /* "HTTP/1.1 101 Switching Protocols" */
    if (!ok) {
        char l[120]; ksprintf_n(l, sizeof l, "ws: %s:%d - no websocket (%s)", host, port, tls ? tls_error() : "tcp");
        klog(l);
        if (tls) tls_close();
        tcp_close();
        tcp_side(0);
        in_n = 0;
        return jnum(0);
    }
    memmove(wsin, wsin + hdr_end, in_n - hdr_end);   /* сразу за ответом — может уже быть кадр */
    in_n -= hdr_end;
    tcp_side(0);
    ws_on = 1; msg_n = 0;
    return jnum(1);
}

NATIVE(w_send)
{
    UNUSED;
    if (!ws_on) return jnum(0);
    struct jstr *s = js_tostr(ARG(0));
    tcp_side(1);
    int ok = frame(1, (const u8 *)s->d, s->len);
    tcp_side(0);
    return jnum(ok);
}

NATIVE(w_close) { UNUSED; ws_close_now(); return js_undef; }

/* что пришло: [["m", текст], ...], ["c", код, причина] — закрыли */
NATIVE(w_poll)
{
    UNUSED;
    if (!ws_on) return js_null;
    tcp_side(1);
    int gone = 0;
    for (int g = 0; g < 64 && in_n < (int)sizeof wsin - 17000; g++) {
        int r;
        if (ws_tls) {
            if (!tls_pending() && !tcp_avail()) { u8 z; if (tcp_read(&z, 0, 0) < 0) gone = 1; break; }
            r = tls_try_read(wsin + in_n, sizeof wsin - in_n);
        } else {
            r = tcp_read(wsin + in_n, sizeof wsin - in_n, 0);
        }
        if (r < 0) { gone = 1; break; }
        if (r == 0) break;
        in_n += r;
    }
    struct jobj *out = js_arr_new(2);
    int p = 0;
    while (in_n - p >= 2) {
        u8 b0 = wsin[p], b1 = wsin[p + 1];
        int op = b0 & 15, fin = b0 >> 7, h = 2;
        u32 len = b1 & 127;
        if (len == 126) { if (in_n - p < 4) break; len = wsin[p + 2] << 8 | wsin[p + 3]; h = 4; }
        else if (len == 127) { if (in_n - p < 10) break; len = (u32)wsin[p + 6] << 24 | wsin[p + 7] << 16 | wsin[p + 8] << 8 | wsin[p + 9]; h = 10; }
        int masked = b1 >> 7;
        if (masked) h += 4;
        if (len > sizeof msg) { gone = 1; break; }          /* больше 64 КБ — не умеем */
        if ((u32)(in_n - p - h) < len) break;               /* кадр пришёл не весь — в следующий раз */
        u8 *d = wsin + p + h;
        if (masked) for (u32 i = 0; i < len; i++) d[i] ^= wsin[p + h - 4 + (i & 3)];
        if (op <= 2) {                                      /* текст / двоичный / продолжение */
            if (msg_n + (int)len <= (int)sizeof msg) { memcpy(msg + msg_n, d, len); msg_n += len; }
            if (fin) {
                struct jobj *e = js_arr_new(2);
                js_arr_push(e, jstrv(js_atom_c("m")));
                js_arr_push(e, jstrv(js_str_new((const char *)msg, msg_n)));
                js_arr_push(out, jobjv(e));
                msg_n = 0;
            }
        } else if (op == 9) frame(10, d, len);              /* ping -> pong */
        else if (op == 8) {                                 /* сервер закрывает */
            int code = len >= 2 ? d[0] << 8 | d[1] : 1005;
            struct jobj *e = js_arr_new(3);
            js_arr_push(e, jstrv(js_atom_c("c")));
            js_arr_push(e, jnum(code));
            js_arr_push(e, jstrv(js_str_new(len > 2 ? (const char *)d + 2 : "", len > 2 ? (int)len - 2 : 0)));
            js_arr_push(out, jobjv(e));
            u8 c[2] = { d[0], d[1] };
            if (len >= 2) frame(8, c, 2); else frame(8, 0, 0);
            if (ws_tls) tls_close();
            tcp_close();
            ws_on = 0; in_n = msg_n = 0; p = 0;
            tcp_side(0);
            return jobjv(out);
        }
        p += h + len;
    }
    if (p) { memmove(wsin, wsin + p, in_n - p); in_n -= p; }
    if (gone) {
        struct jobj *e = js_arr_new(3);
        js_arr_push(e, jstrv(js_atom_c("c")));
        js_arr_push(e, jnum(1006));                         /* оборвалось без "закрыть" */
        js_arr_push(e, jstrv(js_atom_c("")));
        js_arr_push(out, jobjv(e));
        tcp_close();
        ws_on = 0; in_n = msg_n = 0;
    }
    tcp_side(0);
    return jobjv(out);
}

void ws_register(struct jobj *R)
{
    ws_close_now();                                         /* новая страница — старую трубку закрыть */
    js_method(R, "wsopen", w_open, 1); js_method(R, "wssend", w_send, 1);
    js_method(R, "wspoll", w_poll, 0); js_method(R, "wsclose", w_close, 0);
}
#else
void ws_register(struct jobj *R) { (void)R; }
#endif
