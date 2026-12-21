/* ruinst: 1.2 | journalctl: read all server logs in one place, filter, follow, clean old ones (like Debian) */
/* rxz */
/* ============================================================
   journalctl — (4.3) журналы сервера в одном месте, как в Debian.

     journalctl                 последние строки всех журналов /var/(*).log
     journalctl -u ИМЯ          одной службы (/var/ИМЯ.log + server.log)
     journalctl -p err          только ошибки (error, fail, denied, wrong...)
     journalctl -g СЛОВО        строки с этим словом
     journalctl -n 100          сколько строк (обычно 40)
     journalctl -f              следить: новые строки сразу (q — выход)
     journalctl --disk-usage    сколько места занимают
     journalctl --vacuum-size=200K   урезать журналы до размера
     journalctl --daemon        служба «journald»: раз в час журналы
                                больше 64 КБ уезжают в ИМЯ.log.1
                                (server service add journalctl --daemon)
   ============================================================ */
#include "srv.h"

static char files[40][24];
static int nf;
static char buf[24000];
static char jl[400][150];
static int nl;

static void scan(void)
{
    char l[2000];
    nf = 0;
    int n = f_list("/var", l, sizeof l - 1);
    if (n < 0) n = 0;
    l[n] = 0;
    for (char *p = l; *p && nf < 40; ) {
        char *e = p; while (*e && *e != '\n') e++;
        int k = e - p;
        if (k > 4 && k < 23 && !sncmp(e - 4, ".log", 4)) { memcpy(files[nf], p, k); files[nf][k] = 0; nf++; }
        p = *e ? e + 1 : e;
    }
}
static int has(const char *p, const char *e, const char *w)
{
    int l = slen(w);
    for (const char *q = p; q + l <= e; q++) if (!sncase(q, w, l)) return 1;
    return 0;
}
static int is_err(const char *p, const char *e)
{
    static const char *bad[] = { "error", "fail", "denied", "wrong", "refused", "can not", "cannot", "not installed", "stopped - restarted", "blocked", "ошибк", "не удал" };
    for (int i = 0; i < 12; i++) if (has(p, e, bad[i])) return 1;
    return 0;
}
static void add_line(const char *tag, const char *p, const char *e)
{
    if (nl == 400) { for (int i = 1; i < 400; i++) scpy(jl[i - 1], jl[i], 150); nl = 399; }
    int k = fmt(jl[nl], 150, "%s: ", tag);
    int m = e - p; if (m > 149 - k) m = 149 - k;
    memcpy(jl[nl] + k, p, m); jl[nl][k + m] = 0;
    nl++;
}
/* строки журнала начинаются с даты «2026-12-15 20:34» — по ней и сортируем */
static int older(const char *a, const char *b)
{
    while (*a && *a != ' ') a++; while (*b && *b != ' ') b++;
    a++; b++;
    int da = a[4] == '-', db = b[4] == '-';             /* (1.1) старые строки без даты — в начало */
    if (da != db) return db;
    if (!da) return 0;
    for (int i = 0; i < 16; i++) { if (a[i] != b[i]) return a[i] < b[i]; if (!a[i]) break; }
    return 0;
}
static void collect(const char *unit, int errs, const char *grep)
{
    nl = 0;
    for (int f = 0; f < nf; f++) {
        char tag[24], path[40];
        scpy(tag, files[f], sizeof tag); tag[slen(tag) - 4] = 0;
        int ul = unit ? slen(unit) : 0;
        int own = unit && !sncmp(tag, unit, ul + 1);
        if (unit && !own && sncmp(tag, "server", 7)) continue;
        fmt(path, sizeof path, "/var/%s", files[f]);
        int n = read_file(path, buf, sizeof buf - 1);
        if (n <= 0) continue;
        buf[n] = 0;
        for (const char *p = buf; *p; ) {
            const char *e = p; while (*e && *e != '\n') e++;
            int ok = e > p;
            if (ok && unit && !own) ok = has(p, e, unit);
            if (ok && errs) ok = is_err(p, e);
            if (ok && grep) ok = has(p, e, grep);
            if (ok) add_line(tag, p, e);
            p = *e ? e + 1 : e;
        }
    }
    for (int i = 1; i < nl; i++)                          /* по времени (вставками: строк немного) */
        for (int j = i; j > 0 && older(jl[j], jl[j - 1]); j--) { char t[150]; scpy(t, jl[j], 150); scpy(jl[j], jl[j - 1], 150); scpy(jl[j - 1], t, 150); }
}
static void show(int from)
{
    for (int i = from; i < nl; i++) {
        const char *s = jl[i];
        int bad = is_err(s, s + slen(s));
        color(bad ? 12 : 7); puts(s); puts("\n");
    }
    color(7);
}
static u32 total_size(void)
{
    u32 t = 0;
    for (int f = 0; f < nf; f++) { char p[40]; u32 sz; fmt(p, sizeof p, "/var/%s", files[f]); if (f_stat(p, &sz) == 1) t += sz; }
    return t;
}
static void shrink(const char *name, u32 keep, int to_old)   /* оставить конец файла */
{
    char p[40], p1[44]; u32 sz;
    fmt(p, sizeof p, "/var/%s", name);
    if (f_stat(p, &sz) != 1 || sz <= keep) return;
    int n = read_file(p, buf, sizeof buf);
    if (n <= 0) return;
    if (to_old) { fmt(p1, sizeof p1, "%s.1", p); write_file(p1, buf, n); }
    int cut = n - (int)keep; if (cut < 0) cut = 0;
    while (cut < n && buf[cut - 1] != '\n') cut++;
    write_file(p, buf + cut, n - cut);
}

int main(const char *args)
{
    char w[24], unit[16] = "", grep[32] = "";
    int count = 40, errs = 0, follow = 0;
    const char *p = args;
    scan();
    for (;;) {
        p = next_word(p, w, sizeof w);
        if (!w[0]) break;
        if (!sncmp(w, "-u", 3)) { p = next_word(p, unit, sizeof unit); for (int i = 0; unit[i]; i++) if (unit[i] == '.') unit[i] = 0; }
        else if (!sncmp(w, "-n", 3)) { char v[8]; p = next_word(p, v, sizeof v); count = hnum(v); if (count < 1) count = 40; if (count > 400) count = 400; }
        else if (!sncmp(w, "-p", 3)) { char v[8]; p = next_word(p, v, sizeof v); errs = 1; }
        else if (!sncmp(w, "-g", 3) || !sncmp(w, "--grep", 7)) p = next_word(p, grep, sizeof grep);
        else if (!sncmp(w, "-f", 3) || !sncmp(w, "--follow", 9)) follow = 1;
        else if (!sncmp(w, "-e", 3) || !sncmp(w, "--no-pager", 11) || !sncmp(w, "-x", 3)) ;
        else if (!sncmp(w, "--disk-usage", 13)) {
            char b[120]; u32 t = total_size();
            fmt(b, sizeof b, T("Журналы занимают %u.%u КБ (%d файлов в /var).\n", "Logs take up %u.%u KB (%d files in /var).\n"), t / 1024, t % 1024 * 10 / 1024, nf);
            puts(b); return 0;
        }
        else if (!sncmp(w, "--vacuum-size=", 14)) {
            u32 kb = hnum(w + 14); if (kb < 4) kb = 4;
            u32 per = kb * 1024 / (nf ? nf : 1);
            for (int f = 0; f < nf; f++) shrink(files[f], per, 0);
            char b[100]; u32 t = total_size(); fmt(b, sizeof b, T("Готово: теперь %u КБ.\n", "Done: now %u KB.\n"), t / 1024); puts(b);
            return 0;
        }
        else if (!sncmp(w, "--rotate", 9)) { for (int f = 0; f < nf; f++) shrink(files[f], 8192, 1); puts(T("Старые части — в /var/ИМЯ.log.1\n", "Old parts are in /var/NAME.log.1\n")); return 0; }
        else if (!sncmp(w, "--daemon", 9)) {
            for (;;) {                                    /* journald: раз в час */
                scan();
                for (int f = 0; f < nf; f++) shrink(files[f], 32768, 1);
                for (int i = 0; i < 3600; i++) { sleep_ms(1000); if (!in_bg() && want_stop()) return 0; }
            }
        }
        else { puts(T("journalctl [-u ИМЯ] [-p err] [-g СЛОВО] [-n 40] [-f] [--disk-usage] [--vacuum-size=200K]\n", "journalctl [-u NAME] [-p err] [-g WORD] [-n 40] [-f] [--disk-usage] [--vacuum-size=200K]\n")); return 1; }
    }
    collect(unit[0] ? unit : 0, errs, grep[0] ? grep : 0);
    if (!nl) puts(T("-- Нет записей --\n", "-- No entries --\n"));
    show(nl > count ? nl - count : 0);
    if (!follow) return 0;
    char last[150] = "";
    if (nl) scpy(last, jl[nl - 1], 150);
    color(8); puts(T("-- слежу за новыми строками (q — выход) --\n", "-- following new lines (q - quit) --\n")); color(7);
    for (;;) {
        for (int i = 0; i < 20; i++) { sleep_ms(100); if (want_stop()) return 0; }
        scan();
        collect(unit[0] ? unit : 0, errs, grep[0] ? grep : 0);
        int from = nl;
        for (int i = nl - 1; i >= 0; i--) if (!sncmp(jl[i], last, 150)) { from = i + 1; break; }
        if (!last[0]) from = 0;
        if (from < nl) { show(from); scpy(last, jl[nl - 1], 150); }
    }
}
