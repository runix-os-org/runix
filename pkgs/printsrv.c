/* ruinst: 1.3 | Print server: print from any phone or computer at home through Runix - a web page, or port 9100 */
/* rxz */
/* ============================================================
   printsrv — (4.3) сервер печати. Пакет Магазина.
   Нужен пакет printer (ruinst install printer) и принтер:
   printer setup 192.168.1.50

     printsrv       работать (для сервера — службой:
                    server service add printsrv)

   Как печатать:
     • с телефона или любого компьютера — страница
       http://АДРЕС:8700/ : выбрать файл (PDF, фото JPEG/PNG,
       текст) и нажать «Печатать» — без драйверов и приложений;
     • с компьютера как на принтер: «сетевой принтер по адресу»,
       протокол RAW / JetDirect / AppSocket, АДРЕС, порт 9100,
       драйвер — «Generic PDF» или «IPP Everywhere».
   Runix ставит задания в очередь (/var/print) и по одному
   отдаёт принтеру. Файл — до 2 МБ. Журнал — /var/print.log.
   ============================================================ */
#include "srv.h"

#define PORT 8700
#define RAW  9100
#define BODY ((u8 *)0x500000)
#define BODYMAX 0x200000
static char req[8192];
static int req_n, body_at, served, jobs, done_ok, done_bad;

static void log_line(const char *s)
{
    static char lb[6000];
    int n = read_file("/var/print.log", lb, sizeof lb - 200);
    if (n < 0) n = 0;
    if (n > 5000) { int cut = n - 3000; while (cut < n && lb[cut] != '\n') cut++; memmove(lb, lb + cut + 1, n - cut - 1); n -= cut + 1; }
    char st[24]; log_stamp(st);
    n += fmt(lb + n, 200, "%s %s\n", st, s);
    write_file("/var/print.log", lb, n);
}
static int printer_ready(char *addr)
{
    int n = read_file("/var/printer.txt", addr, 95);
    if (n <= 0) n = read_file("/etc/printer", addr, 95);
    if (n < 0) n = 0;
    while (n && (addr[n - 1] == '\n' || addr[n - 1] == '\r' || addr[n - 1] == ' ')) n--;
    addr[n] = 0;
    u32 z;
    return n > 0 && (f_stat("/bin/printer", &z) == 1 || f_stat("/data/bin/printer", &z) == 1);
}
/* в очередь: /var/print/НОМЕР-ИМЯ */
static void enqueue(const u8 *d, int n, const char *name)
{
    char p[160], nm[60]; int k = 0;
    for (const char *s = name; *s && k < 30; s++) nm[k++] = (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '-' ? *s : '_';
    nm[k] = 0;
    f_mkdir("/var/print");
    fmt(p, sizeof p, "/var/print/%u-%s", (u32)ticks() % 1000000, nm[0] ? nm : "job");
    write_file(p, d, n);
    jobs++;
    char m[200]; fmt(m, sizeof m, "%s %s (%u KB)", T("в очереди:", "queued:"), nm, (u32)(n + 1023) / 1024); status_add(m); log_line(m);
}
/* очередь -> принтер (по одному; сеть уже свободна) */
static void run_queue(void)
{
    static char l[3000];
    int n = f_list("/var/print", l, sizeof l - 1);
    if (n <= 0) return;
    l[n] = 0;
    char *e = l; while (*e && *e != '\n') e++;
    *e = 0;
    if (!l[0] || e[-1] == '/') return;
    char p[160], cmd[260], m[200];
    fmt(p, sizeof p, "/var/print/%s", l);
    static u8 t[0x40000];
    int k = fmt((char *)t, 200, "RUNIXPRINT text %s\n", l);
    int r = read_file(p, t + k, sizeof t - k);       /* целиком (маленький — значит может быть текстом) */
    int text = r > 0;
    for (int i = 0; text && i < r && i < 4096; i++) { u8 c = t[k + i]; if (c < 9 || (c > 13 && c < 32 && c != 27) || c == 0x7F) text = 0; }
    if (text && (t[k] == '%' || t[k] == 0x1B)) text = 0;   /* PDF, PostScript, команды принтера */
    if (text) {                                         /* простой текст: Runix сам сделает PDF (с русскими буквами) */
        write_file("/tmp/.printsrv.txt", t, k + r);
        fmt(cmd, sizeof cmd, "printer /tmp/.printsrv.txt > /tmp/.printsrv.out");
    } else fmt(cmd, sizeof cmd, "printer -raw %s %s > /tmp/.printsrv.out", p, l);
    int code = spawn(cmd);
    if (code == 0) done_ok++; else done_bad++;
    fmt(m, sizeof m, "%s %s", code == 0 ? T("напечатано:", "printed:") : T("НЕ напечатано:", "NOT printed:"), l);
    status_add(m); log_line(m);
    f_unlink(p);
}

static int read_body(int want)
{
    int have = req_n - body_at;
    if (want > BODYMAX) return -1;
    if (have > 0) memmove(BODY, req + body_at, have);
    return recv_more((char *)BODY, have, want, 8000);
}
static int find(const u8 *d, int n, const char *w, int from)
{
    int l = slen(w);
    for (int i = from; i + l <= n; i++) if (!sncmp((const char *)d + i, w, l)) return i;
    return -1;
}
static void page(const char *msg)
{
    static char pg[6000], lg[2500];
    char addr[96];
    int ready = printer_ready(addr);
    int n = read_file("/var/print.log", lg, sizeof lg - 1); if (n < 0) n = 0; lg[n] = 0;
    char *last = lg; if (n > 1200) { last = lg + n - 1200; while (*last && *last != '\n') last++; }
    for (char *c = last; *c; c++) if (*c == '<' || *c == '>' || *c == '&') *c = ' ';
    char ip[20]; my_addr(ip);
    fmt(pg, sizeof pg, "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>%s</title>"
        "<style>body{font-family:sans-serif;background:#eef2f6;margin:0}h1{font-size:20px;margin:0;padding:12px 16px;background:#2b5d9a;color:#fff}.w{max-width:520px;margin:0 auto;padding:14px}"
        ".b{background:#fff;border-radius:8px;padding:14px;margin:10px 0}button{font-size:17px;padding:10px 18px;background:#2b7de9;color:#fff;border:0;border-radius:6px}input{font-size:16px;margin:8px 0}"
        "pre{white-space:pre-wrap;font-size:13px;color:#445}.m{background:#e6f4e6;padding:10px;border-radius:6px}</style></head><body><h1>%s</h1><div class=w>%s%s%s"
        "<div class=b><form method=post action=/print enctype=multipart/form-data><div>%s</div><input type=file name=f accept='.pdf,.jpg,.jpeg,.png,.txt,image/*,application/pdf,text/plain'><br><button>%s</button></form></div>"
        "<div class=b>%s <b>%s</b><br>%s <b>%s:9100</b> (RAW / JetDirect)</div><div class=b><b>%s</b><pre>%s</pre></div></div></body></html>",
        T("Печать", "Print"), T("Печать через Runix", "Print through Runix"),
        msg[0] ? "<p class=m>" : "", msg, msg[0] ? "</p>" : "",
        T("Файл: PDF, фото (JPEG, PNG) или текст, до 2 МБ", "File: PDF, photo (JPEG, PNG) or text, up to 2 MB"), T("Печатать", "Print"),
        T("Принтер:", "Printer:"), ready ? addr : T("не настроен — в Runix: printer setup АДРЕС", "not set up - in Runix: printer setup ADDRESS"),
        T("Для компьютеров — сетевой принтер:", "For computers - a network printer:"), ip,
        T("Последние задания", "Recent jobs"), last[0] ? last : T("пока нет", "none yet"));
    http_text(200, "OK", "text/html; charset=utf-8", pg);
}

static void handle_web(void)
{
    char method[16], path[200];
    req_line(req, method, path, sizeof path);
    served++;
    if (!sncmp(method, "POST", 5) && !sncmp(path, "/print", 7)) {
        int want = hnum(header(req, "Content-Length"));
        int n = read_body(want);
        if (n < 0) { page(T("Файл больше 2 МБ.", "The file is bigger than 2 MB.")); return; }
        char ct[200], bd[100]; hval(header(req, "Content-Type"), ct, sizeof ct);
        const char *b = ct; while (*b && sncase(b, "boundary=", 9)) b++;
        if (!*b) { page("?"); return; }
        fmt(bd, sizeof bd, "--%s", b + 9);
        int s = find(BODY, n, bd, 0);
        int hd = s >= 0 ? find(BODY, n, "\r\n\r\n", s) : -1;
        if (hd < 0) { page("?"); return; }
        char fname[100] = "file"; int fn = find(BODY, hd, "filename=\"", s);
        if (fn >= 0) { int k = 0; fn += 10; while (fn < hd && BODY[fn] != '"' && k < 99) fname[k++] = BODY[fn++]; fname[k] = 0; }
        int ds = hd + 4;
        char endb[110]; fmt(endb, sizeof endb, "\r\n%s", bd);
        int de = find(BODY, n, endb, ds);
        if (de < 0) de = n;
        if (de - ds <= 0) { page(T("Файл не выбран.", "No file chosen.")); return; }
        char ad[96];
        if (!printer_ready(ad)) { page(T("Принтер не настроен: в Runix наберите printer setup АДРЕС-ПРИНТЕРА.", "No printer: in Runix type printer setup PRINTER-ADDRESS.")); return; }
        enqueue(BODY + ds, de - ds, fname);
        page(T("Принято! Отправляю на принтер — через минуту обновите страницу.", "Got it! Sending to the printer - reload the page in a minute."));
        return;
    }
    page("");
}
static void handle_raw(void)                         /* порт 9100: всё, что пришло до закрытия, — одно задание */
{
    int n = req_n;
    if (n > 0) memmove(BODY, req, n);
    for (int idle = 0; n < BODYMAX && idle < 3000; ) {
        int r = net_recv_wait(BODY + n, BODYMAX - n);
        if (r < 0) break;
        if (r == 0) { idle += 200; continue; }
        idle = 0; n += r;
    }
    if (n > 0) enqueue(BODY, n, "network");
}

int main(const char *args)
{
    (void)args;
    char ip[20], info[300], ad[96];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    int ready = printer_ready(ad);
    fmt(info, sizeof info, "%s http://%s:%d/   %s %s:9100\n%s %s", T("Страница:", "Page:"), ip, PORT, T("компьютерам:", "computers:"), ip,
        T("Принтер:", "Printer:"), ready ? ad : T("не настроен (printer setup АДРЕС)", "not set up (printer setup ADDRESS)"));
    status_draw(T("Сервер печати", "Print server"), info);
    for (;;) {
        if (want_stop()) break;
        int port = net_listen2(PORT, RAW, 300);
        if (port) {
            if (port == RAW) { req_n = 0; handle_raw(); }
            else {
                req_n = recv_head(req, sizeof req, &body_at, 4000);
                if (req_n > 0) { if (body_at < 0) body_at = req_n; handle_web(); }
            }
            net_close();
            status_draw(T("Сервер печати", "Print server"), info);
        } else {
            run_queue();                              /* сеть свободна — можно звать принтер */
            sleep_ms(30);
        }
    }
    return 0;
}
