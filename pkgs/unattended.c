/* ruinst: 1.1 | Unattended upgrades: install Runix and Store updates at night by itself, keep the clock exact */
/* rxz */
/* ============================================================
   unattended — (4.3) автообслуживание сервера, как
   unattended-upgrades в Debian. Пакет Магазина, служба:
       server service add unattended    (или systemctl enable unattended)

   Каждую ночь (обычно в 04:00):
     - update yes      — новая версия Runix (подпись проверяет ядро);
     - ruinst upgrade  — новые версии программ из Магазина;
     - если обновилось ядро и включено reboot on — перезагрузка
       (службы поднимутся сами).
   Каждые 6 часов — точное время из интернета (timedatectl sync).

     unattended               работать (службой)
     unattended now           сделать всё сейчас
     unattended time 04:00    когда
     unattended reboot on|off перезагружаться ли после обновления ядра
     unattended log           журнал (/var/unattended.log)
   ============================================================ */
#include "srv.h"

#define CONF "/var/unattended.conf"
#define LOG  "/var/unattended.log"
static int hh = 4, mm = 0, rb = 1;
static char out[6000];

static void conf_load(void)
{
    char b[100];
    int n = read_file(CONF, b, sizeof b - 1);
    if (n <= 0) return;
    b[n] = 0;
    for (char *p = b; *p; p++) {
        if (!sncmp(p, "time ", 5)) { hh = (p[5] - '0') * 10 + p[6] - '0'; mm = (p[8] - '0') * 10 + p[9] - '0'; if (hh < 0 || hh > 23 || mm < 0 || mm > 59) { hh = 4; mm = 0; } }
        if (!sncmp(p, "reboot ", 7)) rb = p[8] == 'n';
    }
}
static void conf_save(void)
{
    char b[60];
    int n = fmt(b, sizeof b, "time %02d:%02d\nreboot %s\n", hh, mm, rb ? "on" : "off");
    write_file(CONF, b, n);
}
static void log_line(const char *m)
{
    static char lb[8000];
    int n = read_file(LOG, lb, sizeof lb - 200);
    if (n < 0) n = 0;
    if (n > 6000) { int c = n - 4000; while (c < n && lb[c - 1] != '\n') c++; memmove(lb, lb + c, n - c); n -= c; }
    char d[40]; int t = time_hms();
    u32 now = now_unix(), days = now / 86400; int y = 1970;
    for (;;) { int dy = (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 366 : 365; if (days < (u32)dy) break; days -= dy; y++; }
    static const int md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; int mo = 0;
    while (mo < 12) { int l = md[mo] + (mo == 1 && y % 4 == 0 && (y % 100 || y % 400 == 0)); if (days < (u32)l) break; days -= l; mo++; }
    fmt(d, sizeof d, "%d-%02d-%02d %02d:%02d  ", y, mo + 1, (int)days + 1, t / 10000, t / 100 % 100);
    n += fmt(lb + n, 200, "%s%s\n", d, m);
    write_file(LOG, lb, n);
    if (!in_bg()) { puts(m); puts("\n"); }
}
static int run(const char *cmd)                       /* команда ядра, её вывод — в out */
{
    char c[120];
    fmt(c, sizeof c, "%s > /var/.ua_out", cmd);
    spawn(c);
    int n = read_file("/var/.ua_out", out, sizeof out - 1);
    if (n < 0) n = 0;
    out[n] = 0;
    f_unlink("/var/.ua_out");
    return n;
}
static int contains(const char *w) { int l = slen(w); for (const char *p = out; *p; p++) if (!sncmp(p, w, l)) return 1; return 0; }
static void do_all(void)
{
    char m[160];
    run("timedatectl sync");
    log_line(contains("Synchronized") ? "time: synchronized (NTP)" : "time: the time server did not answer");
    { u32 st; if (f_stat("/bin/snapshot", &st) == 1 || f_stat("/apps/snapshot", &st) == 1) { char c[60]; fmt(c, sizeof c, "snapshot create before-update-%u", now_unix() / 86400); run(c); log_line("snapshot taken before the update (snapshot list)"); } }
    run("update yes");
    int kernel = contains("Updated:");
    if (kernel) log_line("Runix: updated (signed update installed)");
    else if (contains("up to date")) log_line("Runix: up to date");
    else if (contains("NOT signed")) log_line("Runix: update REFUSED - bad signature");
    else log_line("Runix: no answer from the update server");
    run("ruinst upgrade");
    int k = 0; for (const char *p = out; *p; p++) if (!sncmp(p, "Upgrading ", 10)) k++;
    fmt(m, sizeof m, "Store programs: %d upgraded", k); log_line(m);
    if (kernel && rb) { log_line("reboot to start the new version"); sleep_ms(2000); spawn("reboot"); }
    else if (kernel) log_line("a reboot is needed to start the new version (reboot is off)");
}

int main(const char *args)
{
    char w[16], v[16];
    const char *p = next_word(args, w, sizeof w);
    next_word(p, v, sizeof v);
    conf_load();
    if (!sncmp(w, "now", 4)) { do_all(); return 0; }
    if (!sncmp(w, "time", 5)) {
        if (slen(v) != 5 || v[2] != ':') { puts(T("Так: unattended time 04:00\n", "Usage: unattended time 04:00\n")); return 1; }
        hh = (v[0] - '0') * 10 + v[1] - '0'; mm = (v[3] - '0') * 10 + v[4] - '0';
        if (hh > 23 || mm > 59 || hh < 0 || mm < 0) { puts(T("Нет такого времени.\n", "No such time.\n")); return 1; }
        conf_save(); puts(T("Сохранил.\n", "Saved.\n")); return 0;
    }
    if (!sncmp(w, "reboot", 7)) { rb = !sncmp(v, "on", 3); conf_save(); puts(rb ? T("После обновления ядра — перезагрузка.\n", "Reboot after a kernel update: on.\n") : T("Без перезагрузки.\n", "No reboot.\n")); return 0; }
    if (!sncmp(w, "log", 4)) { static char lb[8000]; int n = read_file(LOG, lb, sizeof lb - 1); if (n <= 0) { puts(T("Журнал пуст.\n", "The log is empty.\n")); return 0; } lb[n] = 0; puts(lb); return 0; }
    if (w[0]) { puts(T("unattended [now | time 04:00 | reboot on|off | log]\n", "unattended [now | time 04:00 | reboot on|off | log]\n")); return 1; }
    char info[120];
    fmt(info, sizeof info, T("Обновления каждую ночь в %02d:%02d, перезагрузка: %s. Время — каждые 6 часов.", "Updates every night at %02d:%02d, reboot: %s. Clock sync every 6 hours."), hh, mm, rb ? "on" : "off");
    if (!in_bg()) status_draw(T("Автообслуживание", "Unattended upgrades"), info);
    int last_day = -1; u32 last_sync = 0;
    run("timedatectl sync"); last_sync = now_unix();
    for (;;) {
        for (int i = 0; i < 30; i++) { sleep_ms(1000); if (!in_bg() && want_stop()) return 0; }
        conf_load();
        int t = time_hms(), day = (int)(now_unix() / 86400);
        if (t / 10000 == hh && t / 100 % 100 >= mm && t / 100 % 100 < mm + 5 && day != last_day) { last_day = day; do_all(); }
        if (now_unix() - last_sync > 6 * 3600) { last_sync = now_unix(); run("timedatectl sync"); }
    }
}
