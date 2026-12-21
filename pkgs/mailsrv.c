/* ruinst: 1.1 | Home mail server: SMTP + POP3 - letters between the computers of your home */
/* rxz */
/* ============================================================
   mailsrv — (4.3) домашний почтовый сервер. Пакет Магазина.

     mailsrv            принимать письма (SMTP, порт 25) и отдавать
                        их почтовым программам (POP3, порт 110)

   Адрес — ИМЯ@АДРЕС-RUNIX (имя пользователя Runix), например
   test@192.168.1.20. В почтовой программе (Mail на Mac, Thunderbird,
   Outlook): сервер входящей почты POP3 — адрес Runix, порт 110;
   исходящей SMTP — тот же адрес, порт 25, без шифрования; вход —
   имя и пароль пользователя Runix.
   Письма хранятся в /var/mail/ИМЯ/ (по файлу на письмо, .eml).
   Письма наружу (в интернет) этот сервер не пересылает — только
   внутри дома.
   ============================================================ */
#include "srv.h"

#define BODY ((char *)0x500000)                 /* письмо: до 2 МБ */
#define BODYMAX 0x200000
static char line[1100];
static int got_n;
static char inb[4096];
static int in_n;
static int count_in, count_out;

/* одна строка от клиента (без \r\n); 0 — соединение кончилось */
static int get_line(char *o, int max, int wait_ms)
{
    int idle = 0;
    for (;;) {
        for (int i = 0; i < in_n; i++) if (inb[i] == '\n') {
            int l = i; if (l && inb[l - 1] == '\r') l--;
            if (l > max - 1) l = max - 1;
            memcpy(o, inb, l); o[l] = 0;
            memmove(inb, inb + i + 1, in_n - i - 1); in_n -= i + 1;
            return 1;
        }
        if (in_n >= (int)sizeof inb - 1) { in_n = 0; }       /* слишком длинная строка — выбросить */
        int r = net_recv_wait(inb + in_n, sizeof inb - 1 - in_n);
        if (r < 0) return 0;
        if (r == 0) { idle += 200; if (idle >= wait_ms) return 0; continue; }
        idle = 0; in_n += r;
    }
}
static void say(const char *s) { send_s(s); send_s("\r\n"); }

/* адрес из "<имя@где>" -> имя (наши коды); 0 — не наш пользователь */
static int local_user(const char *a, char *name)
{
    while (*a && *a != '<' && *a != ':') a++;
    if (*a == ':') a++;
    while (*a == ' ' || *a == '<') a++;
    char u[80]; int i = 0;
    while (*a && *a != '@' && *a != '>' && i < 79) u[i++] = *a++;
    u[i] = 0;
    from_utf8(u, name, 24);
    for (char *c = name; *c; c++) if (*c == '/' || *c == '.') return 0;
    return name[0] && user_exists(name);
}
static int next_num(const char *dir)
{
    char p[100], b[16]; fmt(p, sizeof p, "%s/next", dir);
    int n = read_file(p, b, 15); if (n < 0) n = 0; b[n] = 0;
    int v = hnum(b) + 1;
    int k = fmt(b, sizeof b, "%d", v);
    write_file(p, b, k);
    return v;
}

/* ---------- SMTP: принять письмо ---------- */
static void smtp(void)
{
    char rcpt[8][24]; int nr = 0, have_from = 0;
    char from[200] = "", helo[100] = "", peer[20];
    ip_str(net_peer_ip(), peer);
    say("220 runix ESMTP Runix mail server");
    while (get_line(line, sizeof line, 120000)) {
        char cmd[8]; int i;
        for (i = 0; i < 4 && line[i]; i++) cmd[i] = lower(line[i]);
        cmd[i] = 0;
        if (!sncmp(cmd, "ehlo", 4)) { scpy(helo, line + 5, sizeof helo); say("250-runix"); say("250-SIZE 2000000"); say("250-8BITMIME"); say("250 AUTH PLAIN LOGIN"); }
        else if (!sncmp(cmd, "helo", 4)) { scpy(helo, line + 5, sizeof helo); say("250 runix"); }
        else if (!sncmp(cmd, "auth", 4)) say("235 2.7.0 OK");              /* дома — свои: пускаем (пишем всё равно только своим) */
        else if (!sncmp(cmd, "mail", 4)) { scpy(from, line + 10, sizeof from); have_from = 1; nr = 0; say("250 OK"); }
        else if (!sncmp(cmd, "rcpt", 4)) {
            char nm[24];
            if (!have_from) say("503 MAIL first");
            else if (!local_user(line + 7, nm)) say("550 No such user here (only Runix users of this computer)");
            else if (nr >= 8) say("452 Too many recipients");
            else { scpy(rcpt[nr++], nm, 24); say("250 OK"); }
        }
        else if (!sncmp(cmd, "data", 4)) {
            if (!nr) { say("503 RCPT first"); continue; }
            say("354 End with <CRLF>.<CRLF>");
            int k = fmt(BODY, 400, "Received: from %s (%s) by runix (Runix mail server); %u\r\n", helo, peer, now_unix());
            int big = 0;
            while (get_line(line, sizeof line, 60000)) {
                if (!sncmp(line, ".", 2)) break;
                const char *l = line[0] == '.' ? line + 1 : line;            /* ".." в начале строки -> "." */
                int ll = slen(l);
                if (k + ll + 2 >= BODYMAX) { big = 1; continue; }
                memcpy(BODY + k, l, ll); k += ll; BODY[k++] = '\r'; BODY[k++] = '\n';
            }
            if (big) { say("552 Too big (2 MB max)"); nr = 0; continue; }
            int ok = 1;
            for (int r = 0; r < nr; r++) {
                char dir[60], p[100];
                f_mkdir("/var/mail");
                fmt(dir, sizeof dir, "/var/mail/%s", rcpt[r]);
                f_mkdir(dir);
                fmt(p, sizeof p, "%s/%d.eml", dir, next_num(dir));
                if (write_file(p, BODY, k) <= 0) ok = 0;
                char m[120]; fmt(m, sizeof m, "%s %s (%d %s)", T("письмо для", "letter for"), rcpt[r], k, T("байт", "bytes")); status_add(m);
                count_in++;
            }
            say(ok ? "250 OK: delivered" : "451 Can not save the letter");
            nr = 0; have_from = 0;
        }
        else if (!sncmp(cmd, "rset", 4)) { nr = 0; have_from = 0; say("250 OK"); }
        else if (!sncmp(cmd, "noop", 4)) say("250 OK");
        else if (!sncmp(cmd, "quit", 4)) { say("221 Bye"); return; }
        else say("502 Not implemented");
    }
}

/* ---------- POP3: забрать письма ---------- */
#define MAXM 300
static int mnum[MAXM], msize[MAXM], mdel[MAXM], nm;
static char ls[12000];
static void scan(const char *dir)
{
    nm = 0;
    int n = f_list(dir, ls, sizeof ls - 1); if (n < 0) n = 0; ls[n] = 0;
    for (char *p = ls; *p && nm < MAXM; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (ends(p, ".eml")) {
            char f[120]; u32 sz; fmt(f, sizeof f, "%s/%s", dir, p);
            f_stat(f, &sz);
            mnum[nm] = hnum(p); msize[nm] = sz; mdel[nm] = 0; nm++;
        }
        *e = c; p = *e ? e + 1 : e;
    }
    for (int i = 1; i < nm; i++) for (int j = i; j > 0 && mnum[j - 1] > mnum[j]; j--) {   /* по порядку прихода */
        int t = mnum[j]; mnum[j] = mnum[j - 1]; mnum[j - 1] = t; t = msize[j]; msize[j] = msize[j - 1]; msize[j - 1] = t;
    }
}
static void pop3(void)
{
    char user[24] = "", dir[60] = "", b[200];
    int authed = 0;
    say("+OK Runix POP3 ready");
    while (get_line(line, sizeof line, 300000)) {
        char cmd[8]; int i;
        for (i = 0; i < 4 && line[i]; i++) cmd[i] = lower(line[i]);
        cmd[i] = 0;
        const char *arg = line[4] == ' ' ? line + 5 : "";
        if (!sncmp(cmd, "capa", 4)) { say("+OK"); say("USER"); say("UIDL"); say("TOP"); say("."); continue; }
        if (!sncmp(cmd, "quit", 4)) {
            int d = 0;
            if (authed) for (i = 0; i < nm; i++) if (mdel[i]) { char f[100]; fmt(f, sizeof f, "%s/%d.eml", dir, mnum[i]); f_unlink(f); d++; }
            fmt(b, sizeof b, "+OK Bye (%d deleted)", d); say(b);
            return;
        }
        if (!authed) {
            if (!sncmp(cmd, "user", 4)) { from_utf8(arg, user, sizeof user); say("+OK"); }
            else if (!sncmp(cmd, "pass", 4)) {
                char pw[64]; from_utf8(arg, pw, sizeof pw);
                if (user[0] && user_ok_pw(user, pw)) {
                    authed = 1;
                    fmt(dir, sizeof dir, "/var/mail/%s", user);
                    scan(dir);
                    fmt(b, sizeof b, "+OK %d letters", nm); say(b);
                    char m[80]; fmt(m, sizeof m, "%s %s", user, T("забирает почту", "checks mail")); status_add(m);
                } else { sleep_ms(1500); say("-ERR Wrong name or password"); return; }   /* закрыть: пусть другие не ждут */
            }
            else say("-ERR USER and PASS first");
            continue;
        }
        int n = hnum(arg), ix = n - 1;
        int valid = ix >= 0 && ix < nm && !mdel[ix];
        if (!sncmp(cmd, "stat", 4)) { int c = 0, s = 0; for (i = 0; i < nm; i++) if (!mdel[i]) { c++; s += msize[i]; } fmt(b, sizeof b, "+OK %d %d", c, s); say(b); }
        else if (!sncmp(cmd, "list", 4) || !sncmp(cmd, "uidl", 4)) {
            int u = cmd[0] == 'u';
            if (*arg) { if (!valid) say("-ERR No such letter"); else { fmt(b, sizeof b, u ? "+OK %d runix-%d" : "+OK %d %d", n, u ? mnum[ix] : msize[ix]); say(b); } }
            else { say("+OK"); for (i = 0; i < nm; i++) if (!mdel[i]) { fmt(b, sizeof b, u ? "%d runix-%d" : "%d %d", i + 1, u ? mnum[i] : msize[i]); say(b); } say("."); }
        }
        else if (!sncmp(cmd, "retr", 4) || !sncmp(cmd, "top", 3)) {
            if (!valid) { say("-ERR No such letter"); continue; }
            int top = cmd[0] == 't', lines_max = 0;
            if (top) { const char *q = arg; while (*q && *q != ' ') q++; lines_max = hnum(q + (*q == ' ')); }
            char f[100]; fmt(f, sizeof f, "%s/%d.eml", dir, mnum[ix]);
            int len = read_file(f, BODY, BODYMAX);
            if (len < 0) { say("-ERR Can not read"); continue; }
            say("+OK");
            int in_body = 0, bl = 0;
            for (int p = 0; p < len; ) {                                  /* по строкам: "." в начале -> ".." */
                int e = p; while (e < len && BODY[e] != '\n') e++;
                int l = e; if (l > p && BODY[l - 1] == '\r') l--;
                if (top && in_body && bl >= lines_max) break;
                if (BODY[p] == '.') send_s(".");
                send_all(BODY + p, l - p); send_s("\r\n");
                if (in_body) bl++;
                if (l == p) in_body = 1;
                p = e + 1;
            }
            say(".");
            if (!top) count_out++;
        }
        else if (!sncmp(cmd, "dele", 4)) { if (!valid) say("-ERR No such letter"); else { mdel[ix] = 1; say("+OK Deleted"); } }
        else if (!sncmp(cmd, "rset", 4)) { for (i = 0; i < nm; i++) mdel[i] = 0; say("+OK"); }
        else if (!sncmp(cmd, "noop", 4)) say("+OK");
        else say("-ERR Not implemented");
    }
}

int main(const char *args)
{
    (void)args;
    char ip[20], info[700];
    if (!net_my_ip()) net_listen(25, 10);
    my_addr(ip);
    fmt(info, sizeof info, "%s %s@%s\n\n  %s %s, %s 110 (POP3)\n  %s %s, %s 25 (SMTP), %s\n  %s\n\n%s",
        T("Адреса:", "Addresses:"), T("ИМЯ", "NAME"), ip,
        T("Входящая почта:", "Incoming mail:"), ip, T("порт", "port"),
        T("Исходящая:     ", "Outgoing:     "), ip, T("порт", "port"), T("без шифрования", "no encryption"),
        T("Вход — имя и пароль пользователя Runix.", "Sign in: the Runix user's name and password."),
        T("Только внутри дома: наружу письма не уходят.", "Home only: letters do not go out to the internet."));
    int last = -1, act = 0;
    for (;;) {
        if (act != last) { last = act; status_draw(T("Почтовый сервер Runix", "Runix mail server"), info); }
        if (want_stop()) break;
        in_n = 0;
        int p = net_listen2(25, 110, 400);
        if (p == 25) { smtp(); net_close(); act++; }
        else if (p == 110) { pop3(); net_close(); act++; }
        else if (p) net_close();
        else sleep_ms(30);
    }
    (void)got_n;
    puts(T("Почтовый сервер остановлен.\n", "Mail server stopped.\n"));
    return 0;
}
