/* ruinst: 1.2 | Task scheduler (like cron): run commands by themselves at set times */
/* rxz */
/* ============================================================
   cron — (4.3) планировщик задач. Пакет Магазина.

     cron add "ВРЕМЯ" КОМАНДА   добавить задачу
     cron list                  список (с номерами)
     cron remove N              убрать задачу N
     cron                       работать (для сервера — службой:
                                server service add cron)

   ВРЕМЯ — пять полей, как в Unix:  минута час день месяц день_недели
       0 3 * * *        каждый день в 03:00
       0-59/15 * * * *  каждые 15 минут (как "звёздочка/15" в Unix)
       30 8 * * 1-5     в 08:30 по будням (1 — понедельник, 0 и 7 — воскресенье)
       0 0 1 * *        первого числа каждого месяца
   Можно и проще: @hourly, @daily, @weekly, @monthly, @reboot.
   Пример:  cron add "0 4 * * 0" netbackup now
   Задачи — /var/crontab, что выполнилось — /var/cron.log.
   ============================================================ */
#include "srv.h"

static char tab[3000];
static int tab_n;
static void load(void) { tab_n = read_file("/var/crontab", tab, sizeof tab - 1); if (tab_n < 0) tab_n = 0; tab[tab_n] = 0; }
static void save(void) { write_file("/var/crontab", tab, tab_n); }

/* одно поле: "*", "5", "1-5", "*\/15", "1,15,30"; подходит ли v */
static int field_ok(const char *f, int len, int v, int lo, int hi)
{
    char b[40]; if (len > 39) len = 39; memcpy(b, f, len); b[len] = 0;
    for (char *p = b; *p; ) {
        char *e = p; while (*e && *e != ',') e++;
        char c = *e; *e = 0;
        int a = lo, z = hi, step = 1;
        char *q = p;
        if (*q == '*') q++;
        else { a = hnum(q); while (*q >= '0' && *q <= '9') q++; z = a; if (*q == '-') { q++; z = hnum(q); while (*q >= '0' && *q <= '9') q++; } }
        if (*q == '/') { step = hnum(q + 1); if (step < 1) step = 1; if (z == a && p[0] != '*') z = hi; }
        if (v >= a && v <= z && (v - a) % step == 0) return 1;
        if (hi == 7 && v == 0 && a <= 7 && 7 <= z && (7 - a) % step == 0) return 1;   /* 7 — тоже воскресенье */
        *e = c; p = c ? e + 1 : e;
    }
    return 0;
}
/* строка "м ч д мес дн команда" -> подходит ли сейчас; *cmd — где команда */
static int line_due(const char *l, int mi, int h, int d, int mo, int wd, int boot, const char **cmd)
{
    const char *f[5]; int fl[5];
    const char *p = l;
    while (*p == ' ') p++;
    if (*p == '@') {
        const char *w = p; while (*p && *p != ' ') p++;
        int n = p - w; while (*p == ' ') p++;
        *cmd = p;
        if (n == 7 && !sncmp(w, "@reboot", 7)) return boot;
        if (boot) return 0;
        if (n == 7 && !sncmp(w, "@hourly", 7)) return mi == 0;
        if (n == 6 && !sncmp(w, "@daily", 6)) return mi == 0 && h == 0;
        if (n == 7 && !sncmp(w, "@weekly", 7)) return mi == 0 && h == 0 && wd == 0;
        if (n == 8 && !sncmp(w, "@monthly", 8)) return mi == 0 && h == 0 && d == 1;
        return 0;
    }
    for (int i = 0; i < 5; i++) { f[i] = p; while (*p && *p != ' ') p++; fl[i] = p - f[i]; if (!fl[i]) return 0; while (*p == ' ') p++; }
    *cmd = p;
    if (boot || !*p) return 0;
    return field_ok(f[0], fl[0], mi, 0, 59) && field_ok(f[1], fl[1], h, 0, 23) && field_ok(f[2], fl[2], d, 1, 31)
        && field_ok(f[3], fl[3], mo, 1, 12) && field_ok(f[4], fl[4], wd, 0, 7);
}
static void log_line(const char *s)
{
    static char b[8000];
    int n = read_file("/var/cron.log", b, sizeof b - 300);
    if (n < 0) n = 0;
    if (n > 7000) { int cut = n - 5000; while (cut < n && b[cut] != '\n') cut++; memmove(b, b + cut + 1, n - cut - 1); n -= cut + 1; }
    char st[24]; log_stamp(st);
    n += fmt(b + n, 300, "%s %s\n", st, s);
    write_file("/var/cron.log", b, n);
}
static void run_due(int boot)
{
    u32 t = now_unix(), days = t / 86400, sec = t % 86400;
    int wd = (int)((days + 4) % 7);                             /* 1970-01-01 — четверг */
    int z = (int)days + 719468, era = z / 146097, doe = z - era * 146097;      /* дата из дней ("civil from days") */
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int d = doy - (153 * mp + 2) / 5 + 1, mo = mp < 10 ? mp + 3 : mp - 9;
    load();
    for (char *p = tab; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        const char *cmd;
        if (*p != '#' && line_due(p, (int)(sec / 60 % 60), (int)(sec / 3600), d, mo, wd, boot, &cmd) && *cmd) {
            char m[220]; fmt(m, sizeof m, "run: %s", cmd);
            log_line(m); status_add(cmd);
            char full[300]; fmt(full, sizeof full, "%s > /tmp/.cron.out", cmd);
            int code = spawn(full);
            f_unlink("/tmp/.cron.out");
            if (code) { fmt(m, sizeof m, "  exit code %d", code); log_line(m); }
        }
        *e = c; p = c ? e + 1 : e;
    }
}

int main(const char *args)
{
    char w[20], m[300];
    load();
    const char *p = next_word(args, w, sizeof w);
    if (!sncmp(w, "add", 4)) {
        while (*p == ' ') p++;
        char when[60]; int k = 0;
        if (*p == '"') { p++; while (*p && *p != '"' && k < 59) when[k++] = *p++; if (*p == '"') p++; }
        else {                                                    /* без кавычек (их могла снять консоль): @слово или пять полей */
            int need = *p == '@' ? 1 : 5;
            for (int f = 0; f < need && *p; f++) {
                if (f) { if (k < 59) when[k++] = ' '; }
                while (*p && *p != ' ' && k < 59) when[k++] = *p++;
                while (*p == ' ') p++;
            }
        }
        when[k] = 0;
        while (*p == ' ') p++;
        fmt(m, sizeof m, "%s %s", when, p);
        int fields = 0; for (const char *q = when; *q; q++) if (*q != ' ' && (q == when || q[-1] == ' ')) fields++;
        if (!*p || (when[0] == '@' ? fields != 1 : fields != 5)) { puts(T("Так: cron add \"0 3 * * *\" КОМАНДА   (минута час день месяц день_недели)\n", "Usage: cron add \"0 3 * * *\" COMMAND   (minute hour day month weekday)\n")); return 1; }
        if (tab_n + slen(m) + 2 >= (int)sizeof tab) { puts(T("Слишком много задач.\n", "Too many tasks.\n")); return 1; }
        tab_n += fmt(tab + tab_n, sizeof tab - tab_n, "%s\n", m);
        save();
        puts(T("Добавил. Работает, пока запущен cron (на сервере: server service add cron).\n", "Added. It runs while cron is running (on a server: server service add cron).\n"));
        return 0;
    }
    if (!sncmp(w, "remove", 7)) {
        char a[10]; next_word(p, a, sizeof a);
        int n = hnum(a), i = 0, o = 0, found = 0;
        for (char *q = tab; *q; ) {
            char *e = q; while (*e && *e != '\n') e++;
            int len = e - q + (*e ? 1 : 0);
            int task = *q != '#' && *q != '\n';
            if (task) i++;
            if (task && i == n) found = 1; else { memmove(tab + o, q, len); o += len; }
            q += len;
        }
        tab_n = o; tab[o] = 0; save();
        puts(found ? T("Убрал.\n", "Removed.\n") : T("Нет такого номера (cron list).\n", "No such number (cron list).\n"));
        return 0;
    }
    if (!sncmp(w, "list", 5)) {
        int i = 0;
        for (char *q = tab; *q; ) {
            char *e = q; while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            if (*q && *q != '#') { fmt(m, sizeof m, "  %d. %s\n", ++i, q); puts(m); }
            *e = c; q = c ? e + 1 : e;
        }
        if (!i) puts(T("Задач нет. Пример: cron add \"0 3 * * *\" backup\n", "No tasks. Example: cron add \"0 3 * * *\" backup\n"));
        return 0;
    }
    status_draw(T("Планировщик задач (cron)", "Task scheduler (cron)"), T("Задачи — /var/crontab (cron list), журнал — /var/cron.log", "Tasks - /var/crontab (cron list), log - /var/cron.log"));
    run_due(1);
    u32 last_min = now_unix() / 60;
    for (;;) {
        if (want_stop()) break;
        sleep_ms(500);
        u32 mnow = now_unix() / 60;
        if (mnow == last_min) continue;
        last_min = mnow;
        run_due(0);
        status_draw(T("Планировщик задач (cron)", "Task scheduler (cron)"), T("Задачи — /var/crontab (cron list), журнал — /var/cron.log", "Tasks - /var/crontab (cron list), log - /var/cron.log"));
    }
    return 0;
}
