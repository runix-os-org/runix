/* ruinst: 1.3 | Alerts: watches the computer and tells you about trouble - on screen, by sound, on your phone */
/* rxz */
/* ============================================================
   alerts — (4.3) оповещения о сбоях. Пакет Магазина.

     alerts                      следить (раз в минуту)
     alerts phone ТЕМА           ещё и на телефон: приложение ntfy
                                 (ntfy.sh, бесплатно), подписаться
                                 на ТЕМУ — придумайте длинную
     alerts telegram ТОКЕН ЧАТ   или в Telegram: бот (@BotFather) и
                                 номер чата
     alerts test                 пробное оповещение

   Что проверяет:
     - место на диске: меньше 10% свободно;
     - сеть: пропала (и когда вернулась);
     - журнал Runix Server (/var/server.log): перезапуски, ошибки,
       неверные пароли на странице управления;
     - журнал системы: ошибки дисков (ATA, AHCI, NVMe, USB);
     - память: меньше 5% свободно;
     - (1.1) службы, которые не работают (systemctl --failed),
       и отказ автообновления из-за подписи.
   Всё записывает в /var/alerts.log. Настройки — /var/alerts.conf.
   ============================================================ */
#include "srv.h"

static char conf[400];
static char out[16000];
static int alerts_n;
static char last_txt[200];

static void log_line(const char *s)
{
    static char b[20000];
    int n = read_file("/var/alerts.log", b, sizeof b - 300);
    if (n < 0) n = 0;
    if (n > 15000) { int cut = n - 12000; while (cut < n && b[cut] != '\n') cut++; memmove(b, b + cut + 1, n - cut - 1); n -= cut + 1; }
    char st[24]; log_stamp(st);
    n += fmt(b + n, 300, "%s %s\n", st, s);
    write_file("/var/alerts.log", b, n);
}
static void push(const char *codes)                  /* на телефон: ntfy или Telegram (через https ядра) */
{
    char u8t[400], url[900], kind[16], a[200], b[100];
    const char *p = next_word(conf, kind, sizeof kind);
    p = next_word(p, a, sizeof a);
    next_word(p, b, sizeof b);
    if (!kind[0] || !a[0]) return;
    to_utf8(codes, u8t, sizeof u8t);
    char tx[400]; fmt(tx, sizeof tx, "Runix: %s", u8t);
    if (!sncmp(kind, "phone", 6)) fmt(url, sizeof url, "https://ntfy.sh/%s/publish?title=Runix&message=%U", a, tx);
    else if (!sncmp(kind, "telegram", 9)) fmt(url, sizeof url, "https://api.telegram.org/bot%s/sendMessage?chat_id=%s&text=%U", a, b, tx);
    else return;
    /* %U оставляет "/" и "." как есть — для текста это хорошо */
    static char resp[2000];
    unsigned bm[2] = { (unsigned)resp, sizeof resp };
    int n = sys(SYS_NET, 8, (int)url, (int)bm);
    if (n < 0) log_line("(could not send to the phone - no internet?)");
}
static void alert(const char *s)
{
    if (!sncmp(s, last_txt, 200)) return;            /* одно и то же — не повторять каждую минуту */
    scpy(last_txt, s, sizeof last_txt);
    alerts_n++;
    status_add(s);
    log_line(s);
    beep(880, 150); sleep_ms(80); beep(660, 250);
    push(s);
}
static int run_cap(const char *cmd)                  /* вывод команды Runix -> out */
{
    char c[200];
    f_unlink("/tmp/.alerts.out");
    fmt(c, sizeof c, "%s > /tmp/.alerts.out", cmd);
    spawn(c);
    int n = read_file("/tmp/.alerts.out", out, sizeof out - 1);
    if (n < 0) n = 0;
    out[n] = 0;
    f_unlink("/tmp/.alerts.out");
    return n;
}
static const char *find(const char *h, const char *w) { int l = slen(w); for (; *h; h++) if (!sncase(h, w, l)) return h; return 0; }
static int num_before(const char *s, const char *word)   /* "... 123 KB free" -> 123 */
{
    const char *w = find(s, word);
    if (!w) return -1;
    while (w > s && w[-1] == ' ') w--;
    while (w > s && w[-1] == ' ') w--;
    const char *e = w;
    while (w > s && w[-1] >= '0' && w[-1] <= '9') w--;
    if (w == e) return -1;
    return hnum(w);
}

static u32 slog_seen, klog_seen;
static int net_was = 1;
static void check(void)
{
    char m[200];
    /* место на диске: "(NN% used)" */
    run_cap("df");
    const char *u = find(out, "% used");
    if (u) { const char *q = u; while (q > out && q[-1] >= '0' && q[-1] <= '9') q--; int used = hnum(q);
        if (used >= 90) { fmt(m, sizeof m, "%s %d%%", T("Мало места на диске: занято", "Low disk space: used"), used); alert(m); } }
    /* память */
    run_cap("mem");
    int fr = num_before(out, "free"), tot = num_before(out, "total");
    if (fr >= 0 && tot > 0 && fr * 20 < tot) { fmt(m, sizeof m, "%s %d / %d", T("Мало памяти:", "Low memory:"), fr, tot); alert(m); }
    /* сеть */
    u32 me = net_my_ip();
    int up = me != 0;
    if (up) {                                       /* роутер отвечает? (в VirtualBox и QEMU он 10.0.2.2, дома обычно .1) */
        char gw[20], c[40];
        if ((me & 0xFFFFFF) == 0x00020A) scpy(gw, "10.0.2.2", sizeof gw);
        else fmt(gw, sizeof gw, "%u.%u.%u.1", me & 255, me >> 8 & 255, me >> 16 & 255);
        fmt(c, sizeof c, "ping %s", gw);
        run_cap(c);
        up = !find(out, "0 of 4");
    }
    if (!up && net_was) alert(T("Сеть пропала", "The network is lost"));
    if (up && !net_was) { last_txt[0] = 0; alert(T("Сеть вернулась", "The network is back")); }
    net_was = up;
    /* журнал сервера: новые строки с бедой */
    static char b[20000];
    int n = read_file("/var/server.log", b, sizeof b - 1);
    if (n > 0) {
        b[n] = 0;
        if ((u32)n < slog_seen) slog_seen = 0;
        if (slog_seen) for (char *p = b + slog_seen; *p; ) {
            char *e = p; while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            if (find(p, "lost") || find(p, "restart") || find(p, "error") || find(p, "fail") || find(p, "locked") || find(p, "can not") || find(p, "wrong"))
                { fmt(m, sizeof m, "%s %s", T("Сервер:", "Server:"), p); alert(m); }
            *e = c; p = *e ? e + 1 : e;
        }
        slog_seen = n;
    }
    /* (1.1) службы: упали и не поднимаются (systemctl --failed) */
    { u32 st; if (f_stat("/bin/systemctl", &st) == 1) {
        run_cap("systemctl --failed");
        for (char *p = out; *p; ) {
            char *e = p; while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            const char *f = find(p, ".service");
            if (f && find(p, "failed")) { char nm[40]; int k = 0; const char *q = p; while (*q == ' ' || *q == '*') q++; while (q < f && k < 39) nm[k++] = *q++; nm[k] = 0; fmt(m, sizeof m, "%s %s", T("Служба не работает:", "Service is down:"), nm); alert(m); }
            *e = c; p = *e ? e + 1 : e;
        }
    } }
    /* (1.1) автообновления: отказ из-за подписи */
    { static u32 ua_seen; char *ub = out; int un = read_file("/var/unattended.log", ub, sizeof out - 1);
      if (un > 0) { ub[un] = 0; if ((u32)un < ua_seen) ua_seen = 0; if (ua_seen && find(ub + ua_seen, "REFUSED")) alert(T("Обновление Runix отклонено: неверная подпись!", "Runix update refused: bad signature!")); ua_seen = un; } }
    /* журнал системы: ошибки дисков */
    n = run_cap("log");
    if ((u32)n < klog_seen) klog_seen = 0;
    if (klog_seen) for (char *p = out + klog_seen; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if ((find(p, "error") || find(p, "timeout")) && (find(p, "disk") || find(p, "ATA") || find(p, "AHCI") || find(p, "NVMe") || find(p, "USB") || find(p, "SD")))
            { fmt(m, sizeof m, "%s %s", T("Диск:", "Disk:"), p); alert(m); }
        *e = c; p = *e ? e + 1 : e;
    }
    klog_seen = n;
}

int main(const char *args)
{
    char w[30];
    const char *rest = next_word(args, w, sizeof w);
    read_file("/var/alerts.conf", conf, sizeof conf - 1);
    if (!sncmp(w, "phone", 6) || !sncmp(w, "telegram", 9)) {
        int k = fmt(conf, sizeof conf, "%s %s", w, rest);
        write_file("/var/alerts.conf", conf, k);
        puts(T("Запомнил. Пробное оповещение...\n", "Saved. Sending a test alert...\n"));
        push(T("пробное оповещение", "test alert"));
        puts(T("Пришло на телефон? Если нет — проверьте тему или токен.\n", "Did it arrive on the phone? If not, check the topic or the token.\n"));
        return 0;
    }
    if (!sncmp(w, "off", 4)) { write_file("/var/alerts.conf", "", 0); puts(T("Телефон отключён.\n", "Phone alerts are off.\n")); return 0; }
    if (!sncmp(w, "test", 5)) { alert(T("Пробное оповещение", "Test alert")); return 0; }
    char info[600];
    char kind[16]; next_word(conf, kind, sizeof kind);
    fmt(info, sizeof info, "%s\n  %s\n  %s %s\n\n%s",
        T("Раз в минуту проверяю: место на диске, память, сеть, журналы сервера и дисков.", "Every minute I check: disk space, memory, network, server and disk logs."),
        T("Беда — пишу сюда, пищу и записываю в /var/alerts.log.", "Trouble - I write it here, beep and log it to /var/alerts.log."),
        T("На телефон:", "To the phone:"), kind[0] ? kind : T("нет (alerts phone ТЕМА или alerts telegram ТОКЕН ЧАТ)", "no (alerts phone TOPIC or alerts telegram TOKEN CHAT)"),
        T("Работает в фоне: окно можно свернуть.", "Runs in the background: you can minimise the window."));
    int last = -1, t0 = ticks() - 6000;
    log_line("alerts started");
    for (;;) {
        if (alerts_n != last) { last = alerts_n; status_draw(T("Оповещения Runix", "Runix alerts"), info); }
        if (want_stop()) break;
        if (ticks() - t0 >= 6000) { t0 = ticks(); check(); }
        sleep_ms(200);
    }
    log_line("alerts stopped");
    puts(T("Оповещения выключены.\n", "Alerts are off.\n"));
    return 0;
}
