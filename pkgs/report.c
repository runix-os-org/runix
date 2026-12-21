/* ruinst: 1.1 | Weekly server report: uptime, free space, disk health, errors, backups - by mail and to the phone */
/* rxz */
/* ============================================================
   report — (4.3) отчёт о сервере. Пакет Магазина.

     report            собрать отчёт сейчас и показать
     report send       собрать и отправить: письмом администратору
                       (в почтовый ящик сервера mailsrv: /var/mail/ИМЯ)
                       и на телефон, если настроены оповещения
                       (alerts phone / alerts telegram)
   Каждую неделю само:  cron add "0 9 * * 1" report send
                        (понедельник, 09:00)

   В отчёте: сколько работает сервер, место на диске, память,
   здоровье диска (diskwatch), службы, ошибки и неверные пароли
   из журналов за неделю, последние резервные копии.
   ============================================================ */
#include "srv.h"

static char rep[12000], out[16000];
static int rk;
static int valid_utf8(const char *s)
{
    for (const u8 *p = (const u8 *)s; *p; ) {
        int n = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
        if (n < 0) return 0;
        p++;
        for (int i = 0; i < n; i++, p++) if ((*p & 0xC0) != 0x80) return 0;
    }
    return 1;
}
static void R0(const char *s);
static void R(const char *s)                       /* текст ядра (свои коды) -> UTF-8; наш — уже UTF-8 */
{
    if (valid_utf8(s)) { R0(s); return; }
    static char u[20000];
    to_utf8(s, u, sizeof u); R0(u);
}
static void R0(const char *s) { int l = slen(s); if (rk + l < (int)sizeof rep - 1) { memcpy(rep + rk, s, l); rk += l; rep[rk] = 0; } }
static int run(const char *cmd)
{
    char c[200];
    f_unlink("/tmp/.rep.out");
    fmt(c, sizeof c, "%s > /tmp/.rep.out", cmd);
    spawn(c);
    int n = read_file("/tmp/.rep.out", out, sizeof out - 1);
    f_unlink("/tmp/.rep.out");
    if (n < 0) n = 0;
    out[n] = 0;
    for (int i = 0; i < n; i++) if ((u8)out[i] < 32 && out[i] != '\n') out[i] = ' ';
    return n;
}
static int find(const char *h, const char *w) { int l = slen(w); for (; *h; h++) if (!sncase(h, w, l)) return 1; return 0; }
/* строки файла с этими словами -> в отчёт (не больше max), счёт */
static int grep_file(const char *path, const char *w1, const char *w2, int max)
{
    static char b[16000];
    int n = read_file(path, b, sizeof b - 1);
    if (n <= 0) return 0;
    b[n] = 0;
    int cnt = 0;
    for (char *p = b; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (find(p, w1) || (w2 && find(p, w2))) { if (cnt < max) { R("  "); R(p); R("\n"); } cnt++; }
        *e = c; p = c ? e + 1 : e;
    }
    if (cnt > max) { char t[60]; fmt(t, sizeof t, "  ... %s %d\n", T("всего", "total"), cnt); R(t); }
    return cnt;
}
static void build(void)
{
    char t[200];
    rk = 0;
    int h = time_hms();
    u32 d = now_unix() / 86400;
    int z = (int)d + 719468, era = z / 146097, doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int day = doy - (153 * mp + 2) / 5 + 1, mo = mp < 10 ? mp + 3 : mp - 9, yr = yoe + era * 400 + (mo <= 2);
    fmt(t, sizeof t, "%s %d-%c%c-%c%c %c%c:%c%c\n\n", T("Отчёт сервера Runix,", "Runix server report,"), yr, '0' + mo / 10, '0' + mo % 10, '0' + day / 10, '0' + day % 10,
        '0' + h / 100000, '0' + h / 10000 % 10, '0' + h / 1000 % 10, '0' + h / 100 % 10);
    R(t);
    run("server"); R(out); R("\n");
    run("df"); R(T("Диск:\n", "Disk:\n")); R(out); R("\n");
    u32 z2; if (f_stat("/bin/diskwatch", &z2) == 1 || f_stat("/data/bin/diskwatch", &z2) == 1) { run("diskwatch"); R(T("Здоровье диска:\n", "Disk health:\n")); R(out); R("\n"); }
    R(T("Ошибки за последнее время:\n", "Recent errors:\n"));
    int e = grep_file("/var/server.log", "error", "can not", 10);
    e += grep_file("/var/alerts.log", "low", "lost", 10);
    e += grep_file("/var/diskwatch.log", "WARNING", "BAD", 5);
    e += grep_file("/var/ups.log", "LOST", "shutting", 5);
    if (!e) R(T("  нет\n", "  none\n"));
    R(T("\nНеверные пароли и блокировки:\n", "\nWrong passwords and blocks:\n"));
    int pw = grep_file("/var/server.log", "WRONG password", "locked", 10);
    run("log");
    { static char lg[16000]; scpy(lg, out, sizeof lg); int c = 0;
      for (char *p = lg; *p; ) { char *q = p; while (*q && *q != '\n') q++; char cc = *q; *q = 0; if (find(p, "wrong passwords")) { if (c < 10) { R("  "); R(p); R("\n"); } c++; } *q = cc; p = cc ? q + 1 : q; }
      pw += c; }
    if (!pw) R(T("  нет\n", "  none\n"));
    R(T("\nРезервные копии:\n", "\nBackups:\n"));
    static char bl[3000];
    int n = f_list("/backups", bl, sizeof bl - 1);
    if (n > 0) { bl[n] = 0; int c = 0; for (char *p = bl; *p && c < 7; ) { char *q = p; while (*q && *q != '\n') q++; char cc = *q; *q = 0; if (ends(p, ".pak")) { R("  "); R(p); R("\n"); c++; } *q = cc; p = cc ? q + 1 : q; } if (!c) R(T("  нет\n", "  none\n")); }
    else R(T("  нет — сделайте: backup\n", "  none - make one: backup\n"));
}

static void mail_admin(void)
{
    char user[16]; user_name(user);
    if (!user[0]) scpy(user, "Admin", sizeof user);
    char dir[80], p[120], nb[16];
    f_mkdir("/var/mail");
    fmt(dir, sizeof dir, "/var/mail/%s", user);
    f_mkdir(dir);
    fmt(p, sizeof p, "%s/next", dir);
    int k = read_file(p, nb, 15); if (k < 0) k = 0; nb[k] = 0;
    int v = hnum(nb) + 1;
    write_file(p, nb, fmt(nb, sizeof nb, "%d", v));
    static char m[26000];
    const char *u8 = rep;
    int ml = fmt(m, sizeof m, "From: Runix Server <report@runix>\r\nTo: %s\r\nSubject: %s\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n",
                 user, T("Runix: weekly report", "Runix: weekly report"));
    for (const char *s = u8; *s && ml < (int)sizeof m - 4; s++) { if (*s == '\n') m[ml++] = '\r'; m[ml++] = *s; }
    fmt(p, sizeof p, "%s/%d.eml", dir, v);
    write_file(p, m, ml);
    char t[160]; fmt(t, sizeof t, "%s %s\n", T("Письмо положено в ящик:", "Mail put into the mailbox:"), p); puts(t);
}
static void phone(void)
{
    char conf[400], kind[16], a[200], b[100];
    int n = read_file("/var/alerts.conf", conf, sizeof conf - 1);
    if (n <= 0) return;
    conf[n] = 0;
    const char *p = next_word(conf, kind, sizeof kind); p = next_word(p, a, sizeof a); next_word(p, b, sizeof b);
    if (!a[0]) return;
    char shortr[600]; int k = 0;                      /* коротко: первые строки */
    for (int i = 0, lines = 0; rep[i] && k < 500 && lines < 12; i++) { shortr[k++] = rep[i]; if (rep[i] == '\n') lines++; }
    shortr[k] = 0;
    char url[3000]; const char *u8 = shortr;
    if (!sncmp(kind, "phone", 6)) fmt(url, sizeof url, "https://ntfy.sh/%s/publish?title=Runix&message=%U", a, u8);
    else if (!sncmp(kind, "telegram", 9)) fmt(url, sizeof url, "https://api.telegram.org/bot%s/sendMessage?chat_id=%s&text=%U", a, b, u8);
    else return;
    static char resp[2000];
    unsigned bm[2] = { (unsigned)resp, sizeof resp };
    puts(sys(SYS_NET, 8, (int)url, (int)bm) >= 0 ? T("Коротко — на телефон.\n", "Short version - to the phone.\n") : T("На телефон отправить не вышло.\n", "Could not send to the phone.\n"));
}

int main(const char *args)
{
    char w[20];
    next_word(args, w, sizeof w);
    build();
    if (sncmp(w, "send", 5)) { puts(rep); return 0; }
    mail_admin();
    phone();
    return 0;
}
