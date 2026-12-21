/* ruinst: 1.1 | Server stats: CPU, network and disk graphs for the last 24 hours on a web page */
/* rxz */
/* ============================================================
   stats — (4.3) статистика сервера. Пакет Магазина.

     stats        следить и показывать (порт 8300)

   Раз в 10 секунд: нагрузка процессора, сколько пришло и ушло по
   сети, место на диске, число задач. Каждую минуту — точка на
   графике; хранится последние сутки (1440 точек), и после
   перезапуска тоже: /var/stats.dat (раз в 10 минут).
   Страница: http://АДРЕС:8300/ — вход администратора Runix.
   Графики — SVG, страница сама обновляется раз в минуту.
   ============================================================ */
#include "srv.h"

#define PORT 8300
#define N 1440                                   /* минут в сутках */

struct hist {
    u32 magic, last_min;                         /* last_min — номер минуты (с 1970) последней точки */
    u8 cpu[N], disk[N];                          /* % */
    u32 rx[N], tx[N];                            /* КБ за минуту */
    u8 cpumax[N];                                /* самый занятый замер минуты, % */
};
static struct hist H;
static u32 prev[8], cur[8];
static u32 acc_cpu, acc_n, acc_max, acc_rx, acc_tx, started;
static int now_cpu, now_disk;
static u32 now_rx, now_tx;                       /* КБ/с */
static char req[4096];
static int served;

static void hist_load(void)
{
    if (read_file("/var/stats.dat", &H, sizeof H) != (int)sizeof H || H.magic != 0x53545431) { memset(&H, 0, sizeof H); H.magic = 0x53545431; }
}
static void hist_save(void) { write_file("/var/stats.dat", &H, sizeof H); }
/* сдвинуть сутки до минуты m (пропущенные минуты — нули: сервер был выключен) */
static void hist_to(u32 m)
{
    if (!H.last_min || m < H.last_min || m - H.last_min >= N) { if (H.last_min && m - H.last_min < N * 4) {} memset(H.cpu, 0, sizeof H.cpu); memset(H.disk, 0, sizeof H.disk); memset(H.rx, 0, sizeof H.rx); memset(H.tx, 0, sizeof H.tx); memset(H.cpumax, 0, sizeof H.cpumax); H.last_min = m; return; }
    u32 d = m - H.last_min;
    if (!d) return;
    memmove(H.cpu, H.cpu + d, N - d); memset(H.cpu + N - d, 0, d);
    memmove(H.cpumax, H.cpumax + d, N - d); memset(H.cpumax + N - d, 0, d);
    memmove(H.disk, H.disk + d, N - d); memset(H.disk + N - d, 0, d);
    memmove(H.rx, H.rx + d, (N - d) * 4); memset(H.rx + N - d, 0, d * 4);
    memmove(H.tx, H.tx + d, (N - d) * 4); memset(H.tx + N - d, 0, d * 4);
    H.last_min = m;
}

static void sample(void)
{
    sys_stats(cur);
    if (prev[1] && cur[1] > prev[1]) {
        u32 dt = cur[1] - prev[1], di = cur[0] - prev[0];
        if (di > dt) di = dt;
        now_cpu = (int)(100 - di * 100 / dt);
        now_rx = (cur[2] - prev[2]) * 100 / dt; now_tx = (cur[3] - prev[3]) * 100 / dt;
        acc_cpu += now_cpu; acc_n++; if ((u32)now_cpu > acc_max) acc_max = now_cpu;
        acc_rx += cur[2] - prev[2]; acc_tx += cur[3] - prev[3];
    }
    now_disk = cur[5] ? (int)((cur[5] - cur[4]) / (cur[5] / 100 + 1)) : 0;
    if (now_disk > 100) now_disk = 100;
    for (int i = 0; i < 8; i++) prev[i] = cur[i];
    u32 m = now_unix() / 60;
    if (m != H.last_min) {                       /* минута кончилась: точка */
        if (H.last_min && acc_n) {
            hist_to(H.last_min);
            H.cpu[N - 1] = (u8)(acc_cpu / acc_n); H.cpumax[N - 1] = (u8)acc_max;
            H.rx[N - 1] = acc_rx; H.tx[N - 1] = acc_tx; H.disk[N - 1] = (u8)now_disk;
        }
        hist_to(m);
        acc_cpu = acc_n = acc_max = acc_rx = acc_tx = 0;
        if (m % 10 == 0) hist_save();
    }
}

/* ---------- страница ---------- */
static char pg[60000];
static int k;
static void P(const char *s) { int l = slen(s); if (k + l < (int)sizeof pg - 1) { memcpy(pg + k, s, l); k += l; } }
static void Pf(const char *f, u32 a, u32 b, u32 c)
{
    char t[400]; fmt(t, sizeof t, f, a, b, c); P(t);
}
static void kb_str(char *o, u32 kb) { if (kb < 1024) fmt(o, 24, "%u KB", kb); else if (kb < 1048576) fmt(o, 24, "%u.%u MB", kb / 1024, kb % 1024 * 10 / 1024); else fmt(o, 24, "%u.%u GB", kb / 1048576, kb / 1024 % 1024 * 10 / 1024); }

/* график: значения v[0..N-1] (старые слева), max — верх; вторая линия — v2 (или 0) */
static void chart(const char *title, const u32 *v, const u32 *v2, u32 max, const char *unit, const char *c1, const char *c2, const char *l1, const char *l2)
{
    char t[300];
    if (!max) max = 1;
    fmt(t, sizeof t, "<div class=card><h3>%s</h3><svg viewBox=\"0 0 720 150\" preserveAspectRatio=\"none\">", title); P(t);
    for (int g = 1; g < 4; g++) Pf("<line x1=0 x2=720 y1=%u y2=%u stroke=#e5e9ef />", g * 35, g * 35, 0);
    for (int h = 0; h <= 24; h += 6) Pf("<line y1=0 y2=140 x1=%u x2=%u stroke=#eef1f5 />", h * 30, h * 30, 0);
    for (int w = 0; w < 2; w++) {
        const u32 *a = w ? v2 : v;
        if (!a) continue;
        fmt(t, sizeof t, "<polyline fill=none stroke-width=1.5 stroke=\"%s\" points=\"", w ? c2 : c1); P(t);
        for (int i = 0; i < N; i += 2) {                 /* 720 точек: по две минуты */
            u32 x = a[i] > a[i + 1] ? a[i] : a[i + 1];
            if (x > max) x = max;
            Pf("%u,%u ", i / 2, 140 - x * 138 / max, 0);
        }
        P("\"/>");
    }
    fmt(t, sizeof t, "</svg><div class=ax><span>-24 %s</span><span>-18</span><span>-12</span><span>-6</span><span>%s</span></div>", T("ч", "h"), T("сейчас", "now")); P(t);
    fmt(t, sizeof t, "<div class=lg><b style=\"color:%s\">━</b> %s", c1, l1); P(t);
    if (v2) { fmt(t, sizeof t, " &nbsp; <b style=\"color:%s\">━</b> %s", c2, l2); P(t); }
    fmt(t, sizeof t, " <span class=s>(%s %u %s)</span></div></div>", T("верх графика:", "top:"), max, unit); P(t);
}
static u32 A[N], B[N];
static void page(void)
{
    k = 0;
    char t[600], a1[24], a2[24], a3[24];
    u32 up = (u32)ticks() / 100;
    P("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><meta http-equiv=refresh content=60>");
    fmt(t, sizeof t, "<title>%s</title>", T("Статистика Runix", "Runix stats")); P(t);
    P("<style>body{font-family:system-ui,sans-serif;background:#f2f4f7;margin:0;color:#223}header{background:#2b5d8a;color:#fff;padding:14px 16px;font-size:19px}"
      "main{padding:12px;max-width:900px;margin:auto}.row{display:flex;flex-wrap:wrap;gap:8px}.n{background:#fff;border-radius:10px;padding:10px 14px;flex:1;min-width:130px}"
      ".n b{display:block;font-size:22px;margin-top:2px}.card{background:#fff;border-radius:10px;padding:10px 14px;margin:10px 0}h3{margin:2px 0 8px;font-size:16px}"
      "svg{width:100%;height:150px;background:#fafbfc}.ax{display:flex;justify-content:space-between;color:#889;font-size:12px}.lg{font-size:13px;margin-top:4px}.s{color:#889}</style></head><body>");
    fmt(t, sizeof t, "<header>%s</header><main><div class=row>", T("Статистика сервера Runix", "Runix server stats")); P(t);
    fmt(t, sizeof t, "<div class=n>%s<b>%d%%</b></div>", T("Процессор", "CPU"), now_cpu); P(t);
    kb_str(a1, now_rx); kb_str(a2, now_tx);
    fmt(t, sizeof t, "<div class=n>%s<b>↓ %s/s</b>↑ %s/s</div>", T("Сеть", "Network"), a1, a2); P(t);
    kb_str(a1, cur[5] - cur[4]); kb_str(a2, cur[5]);
    fmt(t, sizeof t, "<div class=n>%s<b>%d%%</b>%s / %s</div>", T("Диск занят", "Disk used"), now_disk, a1, a2); P(t);
    kb_str(a3, cur[6] * 1024);
    fmt(t, sizeof t, "<div class=n>%s<b>%s</b>%s %u</div>", T("Память", "Memory"), a3, T("задач:", "tasks:"), cur[7]); P(t);
    fmt(t, sizeof t, "<div class=n>%s<b>%u %s %u %s</b></div></div>", T("Работает", "Up"), up / 3600, T("ч", "h"), up / 60 % 60, T("мин", "min")); P(t);
    /* процессор */
    u32 mx = 100;
    for (int i = 0; i < N; i++) { A[i] = H.cpu[i]; B[i] = H.cpumax[i]; }
    chart(T("Процессор, % (за сутки)", "CPU, % (last 24 h)"), A, B, mx, "%", "#2b7de9", "#f0a020", T("в среднем за минуту", "minute average"), T("пик", "peak"));
    /* сеть */
    mx = 0;
    for (int i = 0; i < N; i++) { A[i] = H.rx[i]; B[i] = H.tx[i]; if (A[i] > mx) mx = A[i]; if (B[i] > mx) mx = B[i]; }
    { u32 r = 16; while (r < mx) r *= 2; mx = r; }
    chart(T("Сеть, КБ за минуту", "Network, KB per minute"), A, B, mx, T("КБ", "KB"), "#2ca05a", "#d0453a", T("пришло", "in"), T("ушло", "out"));
    u32 trx = 0, ttx = 0; for (int i = 0; i < N; i++) { trx += H.rx[i]; ttx += H.tx[i]; }
    kb_str(a1, trx); kb_str(a2, ttx);
    fmt(t, sizeof t, "<p class=s>%s ↓ %s, ↑ %s</p>", T("За сутки:", "In 24 hours:"), a1, a2); P(t);
    /* диск */
    for (int i = 0; i < N; i++) A[i] = H.disk[i];
    chart(T("Диск занят, %", "Disk used, %"), A, 0, 100, "%", "#7b4bc4", "", T("занято", "used"), "");
    fmt(t, sizeof t, "<p class=s>%s</p></main></body></html>", T("Замер — раз в 10 секунд, точка — минута. Страница обновляется сама раз в минуту. Пустые места — сервер был выключен.",
        "Measured every 10 seconds, one point per minute. The page reloads itself every minute. Gaps - the server was off.")); P(t);
}

static void handle(void)
{
    int body;
    int n = recv_head(req, sizeof req, &body, 3000);
    if (n <= 0 || body < 0) return;
    if (!basic_ok(req, 0)) { need_login("Runix stats"); return; }
    char method[16], url[200];
    req_line(req, method, url, sizeof url);
    served++;
    if (!sncmp(url, "/stats.json", 12)) {
        char j[300];
        int l = fmt(j, sizeof j, "{\"cpu\":%d,\"rx_kbs\":%u,\"tx_kbs\":%u,\"disk_used\":%d,\"mem_mb\":%u,\"tasks\":%u}", now_cpu, now_rx, now_tx, now_disk, cur[6], cur[7]);
        http_head(200, "OK", "application/json", l, 0); send_all(j, l);
        return;
    }
    page();
    http_head(200, "OK", "text/html; charset=utf-8", k, 0);
    send_all(pg, k);
}

int main(const char *args)
{
    (void)args;
    hist_load();
    sample();
    char ip[20], info[400];
    my_addr(ip);
    if (!net_my_ip()) { net_listen(PORT, 10); my_addr(ip); }
    fmt(info, sizeof info, "%s  http://%s:%d/\n%s", T("Графики:", "Graphs:"), ip, PORT, T("Вход: имя и пароль администратора Runix.", "Sign in: the Runix administrator's name and password."));
    started = (u32)ticks();
    u32 last = (u32)ticks(), shown = 0;
    for (;;) {
        if (want_stop()) break;
        if ((u32)ticks() - last >= 1000) { last = (u32)ticks(); sample(); }
        if ((u32)ticks() - shown >= 1000 || !shown) {
            shown = (u32)ticks();
            char l[160], a[24], b[24]; kb_str(a, now_rx); kb_str(b, now_tx);
            nlines = 0;
            fmt(l, sizeof l, "%s %d%%   %s %s/s, %s %s/s   %s %d%%   %s %u",
                T("ЦП", "CPU"), now_cpu, T("сеть ↓", "net in"), a, T("↑", "out"), b, T("диск", "disk"), now_disk, T("страниц:", "pages:"), (u32)served);
            status_add(l);
            status_draw(T("Статистика сервера Runix", "Runix server stats"), info);
        }
        if (net_listen(PORT, 300)) { handle(); net_close(); }
        else sleep_ms(30);
    }
    hist_save();
    puts(T("Статистика остановлена (сохранена в /var/stats.dat).\n", "Stats stopped (saved to /var/stats.dat).\n"));
    return 0;
}
