/* ruinst: 1.2 | UPS guard: when the power goes out, the server shuts down neatly by itself */
/* rxz */
/* ============================================================
   ups — (4.3) работа от бесперебойника. Пакет Магазина.

     ups                    следить: батарея ноутбука (или ИБП
                            через NUT, если задан)
     ups nut АДРЕС [ИМЯ]    ИБП подключён к другому компьютеру /
                            роутеру / NAS с NUT (порт 3493; ИМЯ ИБП
                            там — обычно ups)
     ups battery            снова следить за батареей
     ups after МИНУТ        через сколько минут без света выключать
                            (сначала 5; 0 — только при «батарея
                            садится»)
     ups test               проверить, что видно сейчас

   Свет пропал — в журнал /var/ups.log и сигнал; вернулся — тоже.
   Прошло МИНУТ без света или батарея ниже 20% (у NUT — «LB») —
   сохраняет всё и выключает компьютер (shutdown).
   Для сервера — как служба: server service add ups
   Настройки — /var/ups.conf.
   ============================================================ */
#include "srv.h"

static char src[16] = "battery", host[80], upsname[40] = "ups";
static int after = 5;

static void conf_load(void)
{
    char c[300];
    int n = read_file("/var/ups.conf", c, sizeof c - 1);
    if (n <= 0) return;
    c[n] = 0;
    char w[20];
    const char *p = next_word(c, src, sizeof src);
    p = next_word(p, w, sizeof w); if (w[0]) after = hnum(w);
    p = next_word(p, host, sizeof host);
    next_word(p, upsname, sizeof upsname);
    if (!upsname[0]) scpy(upsname, "ups", sizeof upsname);
}
static void conf_save(void)
{
    char c[300];
    int n = fmt(c, sizeof c, "%s %d %s %s\n", src, after, host[0] ? host : "-", upsname);
    write_file("/var/ups.conf", c, n);
}
static void log_line(const char *s)
{
    static char b[8000];
    int n = read_file("/var/ups.log", b, sizeof b - 200);
    if (n < 0) n = 0;
    if (n > 6000) { int cut = n - 4000; while (cut < n && b[cut] != '\n') cut++; memmove(b, b + cut + 1, n - cut - 1); n -= cut + 1; }
    char st[24]; log_stamp(st);
    n += fmt(b + n, 200, "%s %s\n", st, s);
    write_file("/var/ups.log", b, n);
}

/* что сейчас: 1 — от сети, 0 — от батареи, -1 — не видно; *low — батарея садится, *pct — заряд (или -1) */
static int read_state(int *low, int *pct)
{
    *low = 0; *pct = -1;
    if (!sncmp(src, "nut", 4)) {
        if (!host[0] || net_connect(host, 3493) <= 0) return -1;
        char q[100], r[400]; int n = 0;
        fmt(q, sizeof q, "GET VAR %s ups.status\nGET VAR %s battery.charge\nLOGOUT\n", upsname, upsname);
        send_s(q);
        for (int idle = 0; n < (int)sizeof r - 1 && idle < 3000; ) {
            int k = net_recv_wait(r + n, sizeof r - 1 - n);
            if (k < 0) break;
            if (k == 0) { idle += 200; continue; }
            n += k; r[n] = 0;
            if (n > 10 && (r[n - 1] == '\n') && (!sncmp(r + n - 8, "OK Good", 7) || !sncmp(r + n - 8, "bye\n", 4))) break;
        }
        net_close();
        r[n] = 0;
        const char *s = 0, *c = 0;
        for (const char *p = r; *p; p++) {
            if (!sncmp(p, "ups.status \"", 12)) s = p + 12;
            if (!sncmp(p, "battery.charge \"", 16)) c = p + 16;
        }
        if (!s) return -1;
        if (c) *pct = hnum(c);
        int ob = 0;
        for (const char *p = s; *p && *p != '"'; p++) { if (!sncmp(p, "OB", 2)) ob = 1; if (!sncmp(p, "LB", 2)) *low = 1; }
        return !ob;
    }
    char out[300];
    f_unlink("/tmp/.ups.out");
    spawn("battery > /tmp/.ups.out");
    int n = read_file("/tmp/.ups.out", out, sizeof out - 1);
    f_unlink("/tmp/.ups.out");
    if (n <= 0) return -1;
    out[n] = 0;
    const char *b = out; while (*b && sncmp(b, "Battery: ", 9)) b++;
    if (!*b) return -1;
    *pct = hnum(b + 9);
    if (*pct < 20) *low = 1;
    for (const char *p = b; *p; p++) if (!sncmp(p, "on battery", 10)) return 0;
    return 1;
}

int main(const char *args)
{
    char w[80], a[80], b[40], m[200];
    conf_load();
    if (!sncmp(host, "-", 2)) host[0] = 0;
    const char *p = next_word(args, w, sizeof w);
    if (!sncmp(w, "nut", 4)) {
        p = next_word(p, a, sizeof a); next_word(p, b, sizeof b);
        if (!a[0]) { puts(T("Так: ups nut АДРЕС [ИМЯ_ИБП]\n", "Usage: ups nut ADDRESS [UPS_NAME]\n")); return 1; }
        scpy(src, "nut", sizeof src); scpy(host, a, sizeof host); scpy(upsname, b[0] ? b : "ups", sizeof upsname);
        conf_save();
        w[0] = 't'; w[1] = 'e'; w[2] = 's'; w[3] = 't'; w[4] = 0;
    } else if (!sncmp(w, "battery", 8)) { scpy(src, "battery", sizeof src); conf_save(); w[0] = 't'; w[1] = 'e'; w[2] = 's'; w[3] = 't'; w[4] = 0; }
    else if (!sncmp(w, "after", 6)) { next_word(p, a, sizeof a); after = hnum(a); conf_save(); fmt(m, sizeof m, "%s %d %s\n", T("Выключать через", "Shut down after"), after, T("мин без света.", "min without power.")); puts(m); return 0; }
    int low, pct;
    if (!sncmp(w, "test", 5)) {
        int st = read_state(&low, &pct);
        fmt(m, sizeof m, "%s %s%s: %s", T("Источник:", "Source:"), src, !sncmp(src, "nut", 4) ? " " : "", !sncmp(src, "nut", 4) ? host : "");
        puts(m); puts("\n");
        if (st < 0) puts(T("Ничего не видно: нет батареи / NUT не отвечает.\n", "Nothing seen: no battery / NUT does not answer.\n"));
        else { fmt(m, sizeof m, "%s%s, %s %d%%\n", st ? T("от сети", "on mains power") : T("ОТ БАТАРЕИ", "ON BATTERY"), low ? T(" (садится!)", " (low!)") : "", T("заряд", "charge"), pct); puts(m); }
        return 0;
    }
    char info[200];
    fmt(info, sizeof info, "%s %s %s  %s %d %s", T("Слежу:", "Watching:"), src, host, T("выключу через", "shut down after"), after, T("мин без света", "min without power"));
    status_draw(T("Бесперебойник", "UPS guard"), info);
    int was = 1;
    u32 since = 0, last = 0;
    int unseen = 0;
    for (;;) {
        if (want_stop()) break;
        if ((u32)ticks() - last < 1500) { sleep_ms(300); continue; }      /* раз в 15 секунд */
        last = (u32)ticks();
        int st = read_state(&low, &pct);
        if (st < 0) { if (unseen++ == 4) { log_line("can not see the power state (no battery / NUT?)"); status_add(T("не вижу питание", "can not see the power")); status_draw(T("Бесперебойник", "UPS guard"), info); } continue; }
        unseen = 0;
        if (st == 0 && was) { since = now_unix(); fmt(m, sizeof m, "power LOST - on battery (%d%%)", pct); log_line(m); status_add(T("свет пропал — от батареи", "power lost - on battery")); beep(880, 300); }
        if (st == 1 && !was) { log_line("power is back"); status_add(T("свет вернулся", "power is back")); }
        if (st != was) status_draw(T("Бесперебойник", "UPS guard"), info);
        was = st;
        if (st == 0 && (low || (after > 0 && now_unix() - since >= (u32)after * 60))) {
            fmt(m, sizeof m, "shutting down: %s (%d%%)", low ? "battery low" : "no power for too long", pct);
            log_line(m);
            status_add(T("выключаюсь...", "shutting down..."));
            status_draw(T("Бесперебойник", "UPS guard"), info);
            sleep_ms(2000);
            spawn("shutdown");
            return 0;
        }
    }
    return 0;
}
