/* ruinst: 1.1 | systemctl: start, stop, restart, enable and check server services, like in Debian */
/* rxz */
/* ============================================================
   systemctl — (4.3) службы Runix Server, как в Debian. Пакет Магазина.

     systemctl                     все службы и их состояние
     systemctl status ИМЯ          подробно + последние строки журнала
     systemctl start|stop|restart ИМЯ
     systemctl enable ИМЯ [АРГ]    запускать при загрузке (server service add)
     systemctl disable ИМЯ         не запускать (server service remove)
     systemctl is-active ИМЯ       active / inactive (код выхода 0 / 3)
     systemctl --failed            что не работает, хотя должно
     systemctl reboot | poweroff

   Службы — строки «service ...» в /etc/server.conf; сторож ядра
   (server.c) поднимает упавшие за 10 секунд. stop записывает имя в
   /var/svc.hold — тогда сторож её не трогает, пока не будет start.
   ============================================================ */
#include "srv.h"

#define HOLD "/var/svc.hold"
static char conf[1600], psb[3000], hold[400];
static char names[24][16], argsv[24][40];
static int nsvc;

static void load(void)
{
    int n = read_file("/etc/server.conf", conf, sizeof conf - 1);
    if (n < 0) n = 0;
    conf[n] = 0;
    nsvc = 0;
    for (const char *p = conf; *p && nsvc < 24; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        if (!sncmp(p, "service ", 8)) {
            const char *q = p + 8; while (*q == ' ') q++;
            int k0 = 0; while (q < e && *q != ' ' && *q != '\r' && k0 < 15) names[nsvc][k0++] = *q++;   /* до пробела или конца строки */
            names[nsvc][k0] = 0;
            while (*q == ' ') q++;
            int k = 0; while (q < e && k < 39) argsv[nsvc][k++] = *q++;
            argsv[nsvc][k] = 0;
            nsvc++;
        }
        p = *e ? e + 1 : e;
    }
    spawn("ps > /var/.sc_ps");
    n = read_file("/var/.sc_ps", psb, sizeof psb - 1);
    if (n < 0) n = 0;
    psb[n] = 0;
    n = read_file(HOLD, hold, sizeof hold - 1);
    if (n < 0) n = 0;
    hold[n] = 0;
}
static int task_of(const char *nm)                 /* номер задачи службы или -1 */
{
    int l = slen(nm); if (l > 15) l = 15;
    for (const char *p = psb; *p; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        int id = 0, k = 0;
        const char *q = p; while (*q == ' ') q++;
        while (*q >= '0' && *q <= '9') { id = id * 10 + *q++ - '0'; k++; }
        while (*q == ' ') q++;
        if (k && !sncmp(q, nm, l) && (q[l] == ' ' || q + l >= e)) return id;
        p = *e ? e + 1 : e;
    }
    return -1;
}
static int held(const char *nm)
{
    int l = slen(nm);
    for (const char *p = hold; *p; ) {
        if (!sncmp(p, nm, l) && (p[l] == '\n' || !p[l])) return 1;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}
static void hold_set(const char *nm, int on)
{
    char o[400]; int k = 0, l = slen(nm);
    for (const char *p = hold; *p; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        if (!(e - p == l && !sncmp(p, nm, l)) && e > p && k + (e - p) + 2 < (int)sizeof o) { memcpy(o + k, p, e - p); k += e - p; o[k++] = '\n'; }
        p = *e ? e + 1 : e;
    }
    if (on && k + l + 2 < (int)sizeof o) { memcpy(o + k, nm, l); k += l; o[k++] = '\n'; }
    write_file(HOLD, o, k);
    o[k] = 0; scpy(hold, o, sizeof hold);
}
static int known(const char *nm) { for (int i = 0; i < nsvc; i++) if (!sncmp(names[i], nm, 16)) return 1; return 0; }
static void dot(int c) { color(c); puts("* "); color(7); }

static void list(int failed_only)
{
    int bad = 0;
    color(15); puts(failed_only ? "  UNIT                 STATE\n" : "  UNIT                 ENABLED   ACTIVE\n"); color(7);
    for (int i = 0; i < nsvc; i++) {
        int t = task_of(names[i]), h = held(names[i]);
        if (failed_only && (t >= 0 || h)) continue;
        if (t < 0 && !h) bad++;
        char b[120];
        dot(t >= 0 ? 10 : h ? 8 : 12);
        fmt(b, sizeof b, "%s.service", names[i]); puts(b);
        for (int k = slen(b); k < 21; k++) puts(" ");
        if (failed_only) { color(12); puts("failed\n"); color(7); continue; }
        puts("enabled   ");
        if (t >= 0) { color(10); fmt(b, sizeof b, "active (running) task %d\n", t); puts(b); }
        else if (h) { color(8); puts("inactive (stopped by systemctl stop)\n"); }
        else { color(12); puts("failed (not running - see: systemctl status "); puts(names[i]); puts(")\n"); }
        color(7);
    }
    if (failed_only && !bad) puts(T("  Всё работает: упавших служб нет.\n", "  All good: no failed services.\n"));
    else if (!failed_only) { char b[80]; fmt(b, sizeof b, "\n%d %s\n", nsvc, T("служб (встроенные — веб-сайт и /admin: server)", "services (built-in web and /admin: server)")); puts(b); }
}
static void show_log(const char *nm, int max)
{
    static char lb[12000];
    char path[48], out[20][160]; int no = 0;
    fmt(path, sizeof path, "/var/%s.log", nm);
    int n = read_file(path, lb, sizeof lb - 1);
    int from_own = n > 0;
    if (n <= 0) n = read_file("/var/server.log", lb, sizeof lb - 1);
    if (n <= 0) return;
    lb[n] = 0;
    int l = slen(nm);
    for (const char *p = lb; *p; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        int ok = from_own;
        if (!ok) for (const char *q = p; q + l <= e; q++) if (!sncmp(q, nm, l)) { ok = 1; break; }
        if (ok && e > p) { int k = e - p; if (k > 159) k = 159; if (no == 20) { for (int i = 1; i < 20; i++) scpy(out[i - 1], out[i], 160); no = 19; } memcpy(out[no], p, k); out[no][k] = 0; no++; }
        p = *e ? e + 1 : e;
    }
    for (int i = no > max ? no - max : 0; i < no; i++) { puts(out[i]); puts("\n"); }
}
static void status(const char *nm)
{
    int t = task_of(nm), h = held(nm), k = known(nm);
    char b[160];
    dot(t >= 0 ? 10 : h || !k ? 8 : 12);
    fmt(b, sizeof b, "%s.service\n", nm); puts(b);
    fmt(b, sizeof b, "     Loaded: %s\n", k ? "loaded (/etc/server.conf; enabled)" : "not a service (systemctl enable NAME)"); puts(b);
    puts("     Active: ");
    if (t >= 0) { color(10); fmt(b, sizeof b, "active (running)"); puts(b); color(7); fmt(b, sizeof b, "  task %d\n", t); puts(b); }
    else if (h) puts("inactive (dead) - stopped by systemctl stop\n");
    else if (k) { color(12); puts("failed"); color(7); puts(" - the watchdog restarts it within 10 seconds\n"); }
    else puts("inactive (dead)\n");
    for (int i = 0; i < nsvc; i++) if (!sncmp(names[i], nm, 16) && argsv[i][0]) { fmt(b, sizeof b, "   Command: %s %s\n", nm, argsv[i]); puts(b); }
    puts("\n");
    show_log(nm, 10);
}

/* (4.3) здоровье системы, как systemctl is-system-running + проверки сервера */
static int health(int quiet)
{
    int bad = 0, warn = 0; char b[200];
    #define LINE_(ok, txt) do { if (!quiet) { dot((ok) == 2 ? 10 : (ok) == 1 ? 14 : 12); puts(txt); puts("\n"); } if ((ok) == 0) bad++; else if ((ok) == 1) warn++; } while (0)
    int failed = 0; for (int i = 0; i < nsvc; i++) if (task_of(names[i]) < 0 && !held(names[i])) failed++;
    fmt(b, sizeof b, failed ? "services: %d failed (systemctl --failed)" : "services: all %d running", failed ? failed : nsvc); LINE_(failed ? 0 : 2, b);
    u32 st[8] = { 0 }; sys(SYS_NET, 16, (int)st, 0);
    int free_pc = st[5] ? (int)(st[4] / (st[5] / 100 + 1)) : 100;
    fmt(b, sizeof b, "disk: %d%% free (%u MB)", free_pc, st[4] / 1024); LINE_(free_pc < 5 ? 0 : free_pc < 15 ? 1 : 2, b);
    static char o[3000]; int n;
    spawn("raid > /var/.sc_h"); n = read_file("/var/.sc_h", o, sizeof o - 1); if (n < 0) n = 0; o[n] = 0;
    { int deg = 0, on = 0; for (char *q = o; *q; q++) { if (!sncmp(q, "DEGRADED", 8)) deg = 1; if (!sncmp(q, ": ON", 4)) on = 1; }
      if (deg) LINE_(0, "RAID-1: DEGRADED - one disk is missing"); else if (on) LINE_(2, "RAID-1: both disks in the mirror"); else if (!quiet) { dot(8); puts("RAID-1: off\n"); } }
    n = read_file("/var/unattended.log", o, sizeof o - 1);
    if (n > 0) { o[n] = 0; int ref = 0; for (char *q = o; *q; q++) if (!sncmp(q, "REFUSED", 7)) ref = 1;
                 LINE_(ref ? 0 : 2, ref ? "updates: an update was REFUSED (bad signature) - see /var/unattended.log" : "updates: automatic, last run fine"); }
    else LINE_(1, "updates: automatic updates are off (ruinst install unattended)");
    n = read_file("/var/acme/cert.info", o, sizeof o - 1);
    if (n > 0) { o[n] = 0; u32 when = 0; char *q = o; while (*q > ' ') q++; while (*q == ' ') q++; while (*q >= '0' && *q <= '9') when = when * 10 + *q++ - '0';
                 u32 age = (now_unix() - when) / 86400; fmt(b, sizeof b, "HTTPS certificate: Let's Encrypt, %u days old (expires at 90)", age); LINE_(age > 80 ? 0 : age > 65 ? 1 : 2, b); }
    spawn("timedatectl > /var/.sc_h"); n = read_file("/var/.sc_h", o, sizeof o - 1); if (n < 0) n = 0; o[n] = 0;
    { int sy = 0; for (char *q = o; *q; q++) if (!sncmp(q, "synchronized: yes", 17)) sy = 1; LINE_(sy ? 2 : 1, sy ? "clock: synchronized (NTP)" : "clock: not synchronized yet (timedatectl sync)"); }
    f_unlink("/var/.sc_h");
    const char *state = bad ? "degraded" : "running";
    if (!quiet) { puts("\n"); color(bad ? 12 : warn ? 14 : 10); puts("System: "); puts(state); color(7); fmt(b, sizeof b, " (%d problems, %d warnings)\n", bad, warn); puts(b); }
    else { puts(state); puts("\n"); }
    return bad ? 1 : 0;
}

int main(const char *args)
{
    char w[20], nm[16], rest[60];
    const char *p = next_word(args, w, sizeof w);
    p = next_word(p, nm, sizeof nm);
    while (*p == ' ') p++;
    scpy(rest, p, sizeof rest);
    for (int i = 0; nm[i]; i++) if (!sncmp(nm + i, ".service", 9)) { nm[i] = 0; break; }
    load();
    if (!w[0] || !sncmp(w, "list-units", 11) || !sncmp(w, "list", 5)) { list(0); return 0; }
    if (!sncmp(w, "--failed", 9) || !sncmp(w, "failed", 7)) { list(1); return 0; }
    if (!sncmp(w, "health", 7)) return health(0);
    if (!sncmp(w, "is-system-running", 18)) return health(1);
    if (!sncmp(w, "reboot", 7)) { spawn("reboot"); return 0; }
    if (!sncmp(w, "poweroff", 9)) { spawn("shutdown"); return 0; }
    if (!nm[0]) { puts(T("Так: systemctl status|start|stop|restart|enable|disable|is-active ИМЯ\n", "Usage: systemctl status|start|stop|restart|enable|disable|is-active NAME\n")); return 1; }
    if (!sncmp(w, "status", 7)) { status(nm); return task_of(nm) >= 0 ? 0 : 3; }
    if (!sncmp(w, "is-active", 10)) { int a = task_of(nm) >= 0; puts(a ? "active\n" : "inactive\n"); return a ? 0 : 3; }
    if (!sncmp(w, "is-enabled", 11)) { int a = known(nm); puts(a ? "enabled\n" : "disabled\n"); return a ? 0 : 1; }
    char c[80];
    int t = task_of(nm);
    if (!sncmp(w, "stop", 5)) {
        hold_set(nm, 1);
        if (t >= 0) { fmt(c, sizeof c, "kill %d", t); spawn(c); }
        puts(T("Остановлена (до systemctl start).\n", "Stopped (until systemctl start).\n"));
        return 0;
    }
    if (!sncmp(w, "start", 6)) {
        if (!known(nm)) { puts(T("Это не служба. Сначала: systemctl enable ", "Not a service. First: systemctl enable ")); puts(nm); puts("\n"); return 5; }
        hold_set(nm, 0);
        if (t >= 0) { puts(T("Уже работает.\n", "Already running.\n")); return 0; }
        for (int i = 0; i < 24; i++) { sleep_ms(500); load(); if (task_of(nm) >= 0) { puts(T("Запущена.\n", "Started.\n")); return 0; } }
        puts(T("Не запустилась за 12 секунд: systemctl status ", "Did not start within 12 seconds: systemctl status ")); puts(nm); puts("\n");
        return 1;
    }
    if (!sncmp(w, "restart", 8) || !sncmp(w, "reload", 7)) {
        if (!known(nm)) { puts(T("Это не служба.\n", "Not a service.\n")); return 5; }
        hold_set(nm, 0);
        if (t >= 0) { fmt(c, sizeof c, "kill %d", t); spawn(c); }
        int gone = t < 0;                       /* номер задачи может достаться ей же: ждём «пропала — появилась» */
        for (int i = 0; i < 30; i++) { sleep_ms(500); load(); int t2 = task_of(nm); if (t2 < 0) gone = 1; else if (gone || t2 != t) { puts(T("Перезапущена.\n", "Restarted.\n")); return 0; } }
        puts(T("Не поднялась за 12 секунд: systemctl status ", "Did not come back within 12 seconds: systemctl status ")); puts(nm); puts("\n");
        return 1;
    }
    if (!sncmp(w, "enable", 7)) {
        if (known(nm)) { puts(T("Уже включена.\n", "Already enabled.\n")); return 0; }
        fmt(c, sizeof c, "server service add %s %s", nm, rest); spawn(c);
        hold_set(nm, 0);
        return 0;
    }
    if (!sncmp(w, "disable", 8)) { fmt(c, sizeof c, "server service remove %s", nm); spawn(c); hold_set(nm, 0); return 0; }
    puts(T("Не знаю такой команды. systemctl без слов — список.\n", "Unknown command. systemctl alone - the list.\n"));
    return 1;
}
