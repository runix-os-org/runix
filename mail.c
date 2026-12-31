/* ============================================================
   mail.c — "Почта" (в модуле /sys/ext.bin): забрать письма и отправить.

   IMAP (порт 993, 143 — без шифрования): письма живут на сервере, и
   телефон видит то же самое — прочитано, удалено, отправлено:
     a1 LOGIN имя пароль, a2 LIST (какие есть папки), a3 SELECT папка,
     a4 FETCH 1:20 (UID FLAGS BODY.PEEK[...]) — заголовки,
     UID FETCH n BODY[] — письмо, UID COPY / STORE / EXPUNGE — в корзину.
     Длинное сервер шлёт как {число}, а потом ровно столько байт.
   POP3 (порт 995 или 110): просто забрать — USER, PASS, STAT, TOP, RETR, DELE.
   Отправка — SMTP (ниже).
   Разбирает письма не ядро, а коробка (mime.c, box.c): их пишут чужие люди.
   Ящик (сервер, порт, имя, пароль) — в файле .mail в домашней папке.
   ВНИМАНИЕ: пароль там лежит открытым текстом (программам он не виден: kguard.c).
   ============================================================ */
#include "runix.h"
#include "box/box.h"

#define RAW    ((char *)0xD00000)               /* письмо как пришло: до 14 МБ */
#define RAW_MAX 0xE00000
#define TEXT   ((char *)0xC00000)               /* письмо текстом: до 1 МБ */
#define TEXT_MAX 0xF0000
#define MAXMSG 20
static char server[64], user[64], pass[64], smtp[64];
static int port = 993, loaded, smtp_port = 465;
static struct { u32 num; int seen; char from[48], subject[64]; } msgs[MAXMSG];   /* num: POP3 — номер, IMAP — UID */
static int nmsg, total, sel;
/* (4.1) папки: 0 Входящие (на сервере), 1 Отправленные, 2 Сохранённые, 3 Корзина —
   письма текстом в ~/Mail/Sent, ~/Mail/Saved, ~/Mail/Trash */
static const char *fold_names[4] = { "Inbox", "Sent", "Saved letters", "Trash" };
static const char *fold_dirs[4] = { "", "Sent", "Saved", "Trash" };
static int folder;
static struct { char file[28], from[36], subject[56]; } loc[MAXMSG];
static int nloc, del_arm = -1;
static char status[80];
static char f_sent[64], f_trash[64];            /* папки на сервере IMAP: как их там зовут ("" — нет) */
static struct mime_res mres;
static int secure_conn;
static int imap(void) { return port == 993 || port == 143; }
static int remote(void) { return !folder || (imap() && ((folder == 1 && f_sent[0]) || (folder == 3 && f_trash[0]))); }   /* эта папка — на сервере */
static u8 rbuf[2048];
static int rn, rp;

static void cfg_path(char *p)
{
    const char *u = user_name();
    if (u[0]) ksprintf(p, "/home/%s/.mail", u); else ksprintf(p, "/.mail");
}

static void load_cfg(void)
{
    if (loaded) return;
    loaded = 1;
    char p[FS_PATH_MAX], b[400];
    cfg_path(p);
    int n = fs_read_file(p, b, sizeof(b) - 1);
    if (n <= 0) return;
    b[n] = 0;
    char *f[6] = { server, 0, user, pass, smtp, 0 };
    char *q = b;
    for (int i = 0; i < 6 && *q; i++) {
        char *e = q;
        while (*e && *e != '\n') e++;
        if (*e) *e++ = 0;
        int ok;
        if (i == 1) port = atoi(q, &ok);
        else if (i == 5) smtp_port = atoi(q, &ok);
        else ksprintf(f[i], "%s", q);
        q = e;
    }
}

static void save_cfg(void)
{
    char p[FS_PATH_MAX], b[400];
    cfg_path(p);
    ksprintf(b, "%s\n%d\n%s\n%s\n%s\n%d\n", server, port, user, pass, smtp, smtp_port);
    fs_write_file(p, b, strlen(b));
}

/* ---------- соединение (с TLS или без) и строки ---------- */
static int c_write(const char *s)
{
    int n = strlen(s);
    return secure_conn ? tls_write(s, n) > 0 : tcp_write(s, n) > 0;
}

static int c_getc(void)
{
    if (rp >= rn) {
        rn = secure_conn ? tls_read(rbuf, sizeof(rbuf), 10000) : tcp_read(rbuf, sizeof(rbuf), 10000);
        rp = 0;
        if (rn <= 0) { rn = 0; return -1; }
    }
    return rbuf[rp++];
}

static int c_line(char *out, int max)               /* строка без \r\n; -1 — связь кончилась */
{
    int n = 0, c;
    while ((c = c_getc()) >= 0) {
        if (c == '\n') break;
        if (c != '\r' && n < max - 1) out[n++] = c;
    }
    out[n] = 0;
    return c < 0 && !n ? -1 : n;
}

static int cmd(const char *line, char *resp, int max)  /* команда -> ответ "+OK"? */
{
    if (line && !c_write(line)) return 0;
    if (c_line(resp, max) < 0) return 0;
    return resp[0] == '+';
}

static int open_to(const char *host, int prt, int tls)
{
    for (int i = 0; i < 300 && !tcp_trylock(); i++) sleep_ms(10);
    if (!net_up() && !net_init()) { tcp_unlock(); ksprintf(status, "no network"); return 0; }
    u32 ip = (!strcmp(host, "mac")) ? str_to_ip("10.0.2.2") : (host[0] >= '0' && host[0] <= '9') ? str_to_ip(host) : dns_lookup(host);
    if (!ip) { tcp_unlock(); ksprintf(status, "server not found: %s", host); return 0; }
    if (!tcp_connect(ip, prt)) { tcp_unlock(); ksprintf(status, "no answer from %s:%d", host, prt); return 0; }
    secure_conn = tls;
    if (secure_conn && !tls_connect(host)) { tcp_close(); tcp_unlock(); ksprintf(status, "TLS failed: %s", tls_error()); return 0; }
    rn = rp = 0;
    return 1;
}
static int open_conn(void) { return open_to(server, port, port == 995 || port == 993); }

static void close_conn(void)
{
    char r[128];
    if (imap()) c_write("zz LOGOUT\r\n"); else cmd("QUIT\r\n", r, sizeof(r));
    if (secure_conn) tls_close();
    tcp_finish();
    tcp_unlock();
}

/* UTF-8 -> наши буквы; можно на месте (out == s) */
static int utf8_ours(const u8 *s, int n, char *out, int max)
{
    int k = 0;
    for (int i = 0; i < n && k < max - 1; i++) {
        u8 c = s[i];
        if (c < 0x80) { out[k++] = c; continue; }
        if (c < 0xC0) continue;
        int m = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        u32 cp = c & (0x3F >> m);
        while (m-- && i + 1 < n && (s[i + 1] & 0xC0) == 0x80) cp = cp << 6 | (s[++i] & 0x3F);
        const char *sm = cp >= 0x2600 ? smile_of(cp) : 0;                         /* (4.7) смайлик -> " :) " */
        if (sm && k < max - 5 && (out != (const char *)s || k + 4 <= i + 1)) { if (k && out[k - 1] != ' ' && out[k - 1] != '\n') out[k++] = ' '; out[k++] = sm[0]; out[k++] = sm[1]; if (i + 1 < n && s[i + 1] > ' ') out[k++] = ' '; continue; }
        out[k++] = cp == 0xA0 ? ' ' : (char)cp_to_code(cp);
    }
    out[k] = 0;
    return k;
}
static void ours(const char *u, char *out, int max) { utf8_ours((const u8 *)u, strlen(u), out, max); }

/* ---------- IMAP ---------- */
static int im_tag, lit;                             /* lit — сколько байт пришло в RAW (-1 — не было) */
static char im[1024];                               /* строка ответа; после {число} — её продолжение */
static int im_line(void)
{
    int n = 0;
    lit = -1;
    for (;;) {
        int g = c_line(im + n, sizeof(im) - n);
        if (g < 0) return 0;
        n += g;
        if (!n || im[n - 1] != '}') return 1;
        int k = n - 2, len = 0, mul = 1;
        for (; k >= 0 && im[k] >= '0' && im[k] <= '9' && mul <= 100000000; k--, mul *= 10) len += (im[k] - '0') * mul;
        if (k < 0 || im[k] != '{') return 1;
        for (int i = 0; i < len; i++) { int c = c_getc(); if (c < 0) return 0; if (i < RAW_MAX) RAW[i] = c; }
        lit = len < RAW_MAX ? len : RAW_MAX;
        n = k;
        im[n] = 0;
        if (n > (int)sizeof(im) - 200) return 1;
    }
}
static int im_run(const char *line, void (*on)(void))   /* команда; on — на каждую строку "* ...". 1 — "OK" */
{
    char t[12];
    int tl;
    ksprintf(t, "a%d ", ++im_tag); tl = strlen(t);
    if (!c_write(t) || !c_write(line) || !c_write("\r\n")) return 0;
    while (im_line()) {
        if (!strncmp(im, t, tl)) return !strncmp(im + tl, "OK", 2);
        if (im[0] == '*' && on) on();
    }
    ksprintf(im, "a0 connection lost");
    return 0;
}
static const char *im_find(const char *s, const char *w) { int l = strlen(w); for (; *s; s++) if (!strncmp(s, w, l)) return s + l; return 0; }
static void quote(const char *s, char *o, int max)      /* "строка" с \" и \\ */
{
    int n = 0;
    o[n++] = '"';
    for (; *s && n < max - 3; s++) { if (*s == '"' || *s == '\\') o[n++] = '\\'; o[n++] = *s; }
    o[n++] = '"'; o[n] = 0;
}
static void on_list(void)                               /* * LIST (\HasNoChildren \Sent) "/" "Sent Items" */
{
    char *to = im_find(im, "\\Sent") ? f_sent : im_find(im, "\\Trash") ? f_trash : 0;
    if (!to || lit >= 0) return;
    int e = strlen(im), b = e, n = 0;
    if (e && im[e - 1] == '"') { b = --e; while (b > 0 && !(im[b - 1] == '"' && (b < 2 || im[b - 2] != '\\'))) b--; }
    else while (b > 0 && im[b - 1] != ' ') b--;
    for (; b < e && n < 62; b++) to[n++] = im[b];       /* внутри кавычек — уже с \", так и вернём */
    to[n] = 0;
}
static int im_open(void)                                /* войти и узнать папки */
{
    if (!open_conn()) return 0;
    char u[132], p[132], c[280];
    if (!im_line() || strncmp(im, "* OK", 4)) { ksprintf_n(status, sizeof(status), "server: %s", im); close_conn(); return 0; }
    quote(user, u, sizeof(u)); quote(pass, p, sizeof(p));
    ksprintf(c, "LOGIN %s %s", u, p);
    if (!im_run(c, 0)) { ksprintf(status, "%s", T("Wrong name or password")); close_conn(); return 0; }
    if (!f_sent[0] && !f_trash[0]) im_run("LIST \"\" \"*\"", on_list);
    return 1;
}
static void on_exists(void) { const char *e = im_find(im, " EXISTS"); if (e && !*e) { int ok; char t[12]; int n = 0; for (const char *q = im + 2; *q >= '0' && *q <= '9' && n < 9; q++) t[n++] = *q; t[n] = 0; total = atoi(t, &ok); } }
static int im_select(void)
{
    char c[90];
    ksprintf(c, "SELECT \"%s\"", folder == 1 ? f_sent : folder == 3 ? f_trash : "INBOX");
    total = 0;
    if (im_run(c, on_exists)) return 1;
    ksprintf_n(status, sizeof(status), "%s", im);
    close_conn();
    return 0;
}
static u32 num_after(const char *w) { const char *s = im_find(im, w); u32 v = 0; while (s && *s >= '0' && *s <= '9') v = v * 10 + *s++ - '0'; return v; }
static void set_head(int i, int len)                    /* заголовки письма (в RAW) -> строка i списка */
{
    mime_parse(RAW, len, TEXT, 0, &mres);
    ours(folder == 1 ? mres.to : mres.from, msgs[i].from, sizeof(msgs[0].from));
    ours(mres.subject, msgs[i].subject, sizeof(msgs[0].subject));
    if (!msgs[i].from[0]) ksprintf(msgs[i].from, "?");
}
static void on_head(void)                               /* * 12 FETCH (UID 345 FLAGS (\Seen) BODY[...] {200} */
{
    int i = total - (int)num_after("* ");
    if (!im_find(im, " FETCH ") || lit < 0 || i < 0 || i >= MAXMSG) return;
    msgs[i].num = num_after("UID ");
    msgs[i].seen = im_find(im, "\\Seen") != 0;
    set_head(i, lit);
    if (i >= nmsg) nmsg = i + 1;
}
static int got_len;
static void on_body(void) { if (lit >= 0) got_len = lit; }

/* ---------- проверить почту ---------- */
static int pop_open(void)                               /* POP3: войти */
{
    if (!open_conn()) return 0;
    char r[256], c[160];
    int ok = cmd(0, r, sizeof(r));                      /* приветствие */
    if (!ok) ksprintf_n(status, sizeof(status), "server: %s", r);
    ksprintf(c, "USER %s\r\n", user);
    if (ok) ok = cmd(c, r, sizeof(r));
    ksprintf(c, "PASS %s\r\n", pass);
    if (ok && !cmd(c, r, sizeof(r))) { ksprintf(status, "%s", T("Wrong name or password")); ok = 0; }
    if (!ok) close_conn();
    return ok;
}
static int pop_text(void)                               /* строки до "." -> RAW */
{
    static char r[1024];
    int n = 0;
    for (;;) {
        int l = c_line(r, sizeof(r));
        if (l < 0 || !strcmp(r, ".")) return n;
        char *q = r[0] == '.' ? r + 1 : r;              /* ".." в начале — это "." */
        l = strlen(q);
        if (n + l + 1 < RAW_MAX) { memcpy(RAW + n, q, l); n += l; RAW[n++] = '\n'; }
    }
}
static void check(void)
{
    if (!server[0]) { ksprintf(status, "%s", T("Set up your mailbox first (A)")); return; }
    ksprintf(status, "%s %s:%d ...", T("Connecting to"), server, port);
    desk_redraw(); desk_flush();
    char r[512], c[96];
    if (imap()) {
        if (!im_open()) return;
        if (!remote()) folder = 0;
        if (!im_select()) return;
        nmsg = 0;
        memset(msgs, 0, sizeof(msgs));
        ksprintf(c, "FETCH %d:%d (UID FLAGS BODY.PEEK[HEADER.FIELDS (FROM TO SUBJECT)])", total > MAXMSG ? total - MAXMSG + 1 : 1, total);
        if (total && !im_run(c, on_head)) ksprintf_n(r, 70, "%s", im); else r[0] = 0;
        close_conn();
        int fresh = 0;
        for (int i = 0; i < nmsg; i++) fresh += !msgs[i].seen;
        sel = 0;
        if (r[0]) ksprintf(status, "%s", r); else ksprintf(status, T("%d letters, new: %d"), total, fresh);
        return;
    }
    if (!pop_open()) return;
    if (!cmd("STAT\r\n", r, sizeof(r))) { ksprintf_n(status, sizeof(status), "STAT: %s", r); close_conn(); return; }
    int ok;
    total = atoi(r + 4, &ok);
    nmsg = 0;
    for (int m = total; m >= 1 && nmsg < MAXMSG; m--) {   /* новые — сверху */
        ksprintf(c, "TOP %d 0\r\n", m);
        if (!cmd(c, r, sizeof(r))) break;
        msgs[nmsg].num = m; msgs[nmsg].seen = 1;
        set_head(nmsg, pop_text());
        nmsg++;
    }
    close_conn();
    sel = 0;
    ksprintf(status, "%d %s", total, T("letters"));
}

/* ---------- (4.1) папки на диске ---------- */
static void fold_path(int f, char *p)
{
    const char *u = user_name();
    char base[FS_PATH_MAX];
    u32 sz;
    if (u[0]) ksprintf(base, "/home/%s/Mail", u); else ksprintf(base, "/Mail");
    if (fs_stat(base, &sz) != 2) fs_mkdir(base);
    ksprintf(p, "%s/%s", base, fold_dirs[f]);
    if (fs_stat(p, &sz) != 2) fs_mkdir(p);
}
static void head_of(const char *t, int n, const char *key, char *out, int max)   /* "From: ..." из начала письма */
{
    int kl = strlen(key);
    out[0] = 0;
    for (int i = 0; i < n; ) {
        int e = i;
        while (e < n && t[e] != '\n') e++;
        if (e == i) return;                                 /* пустая строка — заголовки кончились */
        if (e - i > kl && !memcmp(t + i, key, kl)) {
            int l = e - i - kl;
            if (l > max - 1) l = max - 1;
            memcpy(out, t + i + kl, l); out[l] = 0;
            return;
        }
        i = e + 1;
    }
}
static void load_folder(void)
{
    struct fs_item *it = (struct fs_item *)0x1B60000;   /* список — во временную память (модулю тесно) */
    char p[FS_PATH_MAX], f[FS_PATH_MAX + 50];
    fold_path(folder, p);
    int n = fs_list(p, it, 64);
    nloc = 0;
    while (nloc < MAXMSG) {                             /* новые сверху: имена — дата и время */
        int best = -1;
        for (int i = 0; i < n; i++) if (!it[i].is_dir && it[i].name[0] && strlen(it[i].name) < sizeof(loc[0].file) && (best < 0 || strcmp(it[i].name, it[best].name) > 0)) best = i;
        if (best < 0) break;
        ksprintf(loc[nloc].file, "%s", it[best].name);
        it[best].name[0] = 0;
        ksprintf(f, "%s/%s", p, loc[nloc].file);
        static char hb[600];
        int r = fs_read_file(f, hb, sizeof(hb) - 1);
        if (r < 0) r = 0;
        hb[r] = 0;
        head_of(hb, r, folder == 1 ? "To: " : "From: ", loc[nloc].from, sizeof(loc[0].from));
        head_of(hb, r, "Subject: ", loc[nloc].subject, sizeof(loc[0].subject));
        if (!loc[nloc].subject[0]) ksprintf(loc[nloc].subject, "(no subject)");
        nloc++;
    }
    if (sel >= nloc) sel = nloc ? nloc - 1 : 0;
}
static int save_to(int f, const char *t, int n)          /* письмо -> папка f, имя — дата и время */
{
    char p[FS_PATH_MAX], fn[FS_PATH_MAX + 40];
    struct datetime d;
    rtc_read(&d);
    fold_path(f, p);
    static int seq;
    ksprintf(fn, "%s/%04d%02d%02d-%02d%02d%02d-%d.txt", p, d.year, d.month, d.day, d.hour, d.min, d.sec, seq++ % 100);
    return fs_write_file(fn, t, n);
}
/* картинки письма (вложения .png .jpg .gif .bmp): первую — сразу в Просмотр */
static void show_pictures(const char *t, int n)
{
    for (int i = 0; i + 10 < n; i++) {
        if (t[i] != '/' || (i && t[i - 1] != ' ')) continue;
        char path[FS_PATH_MAX];
        int k = 0;
        while (i + k < n && t[i + k] != ',' && t[i + k] != ']' && t[i + k] != '\n' && k < FS_PATH_MAX - 1) { path[k] = t[i + k]; k++; }
        path[k] = 0;
        static const char *ext[] = { ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", ".PNG", ".JPG", ".JPEG", 0 };
        for (int e = 0; ext[e]; e++) {
            int el = strlen(ext[e]);
            u32 sz;
            if (k > el && !strcmp(path + k - el, ext[e]) && fs_stat(path, &sz) == 1) { viewer_open(path); return; }
        }
    }
}

/* ---------- прочитать письмо ---------- */
/* вложение -> папка Downloads; в текст письма — строка, куда сохранили. Сколько букв дописали */
static int save_attachment(const char *name, const u8 *d, int n, char *out, int room, int k)
{
    char dir[FS_PATH_MAX], fn[48], path[FS_PATH_MAX + 50], line[240];
    const char *u = user_name();
    if (u[0]) ksprintf(dir, "/home/%s/Downloads", u); else ksprintf(dir, "/Downloads");
    u32 sz;
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    int l = 0;
    for (const char *q = name; *q && l < 42; q++) fn[l++] = *q == '/' || *q == '\\' || *q == ':' || (*q == '.' && q == name) ? '_' : *q;
    fn[l] = 0;
    if (!l) ksprintf(fn, "attachment%d", k + 1);
    ksprintf(path, "%s/%s", dir, fn);
    for (int i = 2; i < 100 && fs_stat(path, &sz); i++) ksprintf(path, "%s/%d-%s", dir, i, fn);   /* (4.6) такой файл уже есть: не затирать */
    int ok = fs_write_file(path, d, n);
    ksprintf(line, ok ? "\n[%s: %s, %d KB]\n" : "\n[%s: %s - can not save]\n", T("Attachment saved"), path, (n + 1023) / 1024);
    int ll = strlen(line);
    if (ll > room) ll = room;
    if (ll <= 0) return 0;
    memcpy(out, line, ll);
    return ll;
}

static int last_len;                                /* (4.1) длина последнего прочитанного письма (текст — 0xC00000) */
static void read_msg_to(int i, int show)
{
    last_len = -1;
    if (i < 0 || i >= nmsg) return;
    char c[64];
    int n = -1;
    if (imap()) {
        if (!im_open() || !im_select()) return;
        got_len = -1;
        ksprintf(c, "UID FETCH %u %s", msgs[i].num, show ? "BODY[]" : "BODY.PEEK[]");
        if (im_run(c, on_body)) n = got_len;
        if (n >= 0 && show) msgs[i].seen = 1;
    } else {
        char r[256];
        if (!pop_open()) return;
        ksprintf(c, "RETR %d\r\n", (int)msgs[i].num);
        if (cmd(c, r, sizeof(r))) n = pop_text();
    }
    close_conn();
    if (n < 0) { ksprintf(status, "%s", T("Could not get the letter")); return; }
    if (!mime_parse(RAW, n, TEXT, TEXT_MAX, &mres)) { ksprintf(status, "%s", T("This letter is broken or harmful: it was stopped")); return; }
    int on = utf8_ours((u8 *)TEXT, mres.text_len, TEXT, TEXT_MAX + 1);
    for (int k = 0; k < mres.natt && show; k++) {
        char nm[64];
        ours(mres.att[k].name, nm, sizeof(nm));
        on += save_attachment(nm, (u8 *)RAW + mres.att[k].off, mres.att[k].len, TEXT + on, TEXT_MAX - on, k);
    }
    last_len = on;
    if (!show) return;
    if (fs_write_file("/tmp/mail.txt", TEXT, on)) reader_open("/tmp/mail.txt");
    show_pictures(TEXT, on);
}
static void read_msg(int i) { read_msg_to(i, 1); }

/* (4.1) S — сохранить письмо в "Сохранённые"; Del — в корзину (с сервера — удалить там) */
static void save_letter(void)
{
    if (!remote() || sel >= nmsg) return;
    read_msg_to(sel, 0);
    if (last_len > 0 && save_to(2, TEXT, last_len)) ksprintf(status, "%s", T("Saved in the folder Saved"));
}
static void delete_letter(void)
{
    int cnt = remote() ? nmsg : nloc;
    if (sel >= cnt) return;
    if (del_arm != sel) { del_arm = sel; ksprintf(status, "%s", T(folder == 3 ? "Delete forever? Press Del again" : "To the trash? Press Del again")); return; }
    del_arm = -1;
    if (remote()) {                                      /* с сервера: копию — в корзину, потом удалить там */
        int there = imap() && (folder == 3 || f_trash[0]);   /* корзина — на самом сервере */
        if (!there) read_msg_to(sel, 0);
        if (!there && (last_len <= 0 || !save_to(3, TEXT, last_len))) { ksprintf(status, "%s", T("Could not delete")); return; }
        char c[96];
        int ok = 1;
        if (imap()) {
            if (!im_open() || !im_select()) return;
            ksprintf(c, "UID COPY %u \"%s\"", msgs[sel].num, f_trash);
            if (there && folder != 3) ok = im_run(c, 0);
            ksprintf(c, "UID STORE %u +FLAGS (\\Deleted)", msgs[sel].num);
            if (ok) ok = im_run(c, 0) && im_run("EXPUNGE", 0);
        } else {
            if (!pop_open()) return;
            ksprintf(c, "DELE %d\r\n", (int)msgs[sel].num);
            ok = cmd(c, im, sizeof(im));
        }
        close_conn();                                    /* POP3: сервер удаляет только после QUIT */
        if (!ok) { ksprintf_n(status, sizeof(status), "%s: %s", T("Could not delete"), im); return; }
        for (int k = sel; k < nmsg - 1; k++) msgs[k] = msgs[k + 1];
        nmsg--;
        if (sel >= nmsg && sel) sel--;
        ksprintf(status, "%s", T(folder == 3 ? "Deleted" : "Moved to the trash"));
        return;
    }
    char p[FS_PATH_MAX], f[FS_PATH_MAX + 50], t[FS_PATH_MAX], to[FS_PATH_MAX + 50];
    fold_path(folder, p);
    ksprintf(f, "%s/%s", p, loc[sel].file);
    int ok;
    if (folder == 3) ok = fs_remove(f);
    else { fold_path(3, t); ksprintf(to, "%s/%s", t, loc[sel].file); ok = fs_rename(f, to); }
    ksprintf(status, "%s", ok ? T(folder == 3 ? "Deleted" : "Moved to the trash") : fs_error());
    load_folder();
}
static void open_local(int i)
{
    if (i < 0 || i >= nloc) return;
    char p[FS_PATH_MAX], f[FS_PATH_MAX + 50];
    fold_path(folder, p);
    ksprintf(f, "%s/%s", p, loc[i].file);
    reader_open(f);
    char *t = TEXT;
    int n = fs_read_file(f, t, 0xF0000);
    if (n > 0) show_pictures(t, n);
}
static void set_folder(int f)
{
    folder = f & 3; sel = 0; del_arm = -1;
    status[0] = 0;
    if (imap() && folder != 2 && server[0] && nmsg >= 0) { nmsg = 0; check(); if (folder == (f & 3) && remote()) return; folder = f & 3; status[0] = 0; }   /* папка на сервере */
    if (folder) load_folder();
}

/* ---------- окно ---------- */
/* ------------------------------------------------------------
   Отправка письма по SMTP:
     EHLO, (STARTTLS), AUTH LOGIN (имя и пароль в base64),
     MAIL FROM, RCPT TO, DATA ... строка "." , QUIT.
   Ответы — числа: 2xx и 3xx хорошо, 4xx/5xx — ошибка. Порт 465 —
   сразу TLS, 587 — сначала обычный разговор, потом STARTTLS.
   ------------------------------------------------------------ */
static void b64_encode(const u8 *s, int n, char *out)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int o = 0;
    for (int i = 0; i < n; i += 3) {
        u32 v = s[i] << 16 | (i + 1 < n ? s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        out[o++] = t[v >> 18 & 63]; out[o++] = t[v >> 12 & 63];
        out[o++] = i + 1 < n ? t[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = 0;
}

static int to_utf8(const char *s, char *out, int max)   /* наши русские буквы -> UTF-8 */
{
    int n = 0, sm, l = strlen(s);
    for (const u8 *p = (const u8 *)s; *p && n < max - 4; p++) {
        if ((sm = smile_at(s, (const char *)p - s, l)) >= 0) {                      /* (4.7) ":)" -> настоящий смайлик */
            u32 cp = smile_cp(sm);
            if (cp > 0xFFFF) { out[n++] = 0xF0 | cp >> 18; out[n++] = 0x80 | (cp >> 12 & 63); } else out[n++] = 0xE0 | cp >> 12;
            out[n++] = 0x80 | (cp >> 6 & 63); out[n++] = 0x80 | (cp & 63);
            p++; continue;
        }
        if (letter_key(*p)) {
            int cp = code_to_cp(*p);
            out[n++] = 0xC0 | (cp >> 6); out[n++] = 0x80 | (cp & 0x3F);
        } else out[n++] = *p;
    }
    out[n] = 0;
    return n;
}

static int smtp_reply(char *r, int max)             /* код ответа (последняя строка "250 ...") */
{
    for (;;) {
        if (c_line(r, max) < 0) return 0;
        if (r[3] != '-') { int ok; return atoi(r, &ok); }
    }
}
static int smtp_cmd(const char *line, char *r, int max)
{
    if (line && !c_write(line)) return 0;
    return smtp_reply(r, max);
}

static const char *mime_of(const char *name)
{
    int l = strlen(name);
    static const char *t[][2] = { { ".png", "image/png" }, { ".jpg", "image/jpeg" }, { ".jpeg", "image/jpeg" }, { ".gif", "image/gif" },
                                  { ".txt", "text/plain" }, { ".pdf", "application/pdf" }, { ".wav", "audio/wav" }, { ".html", "text/html" },
                                  { ".bmp", "image/bmp" }, { ".zip", "application/zip" }, { 0, 0 } };
    for (int i = 0; t[i][0]; i++) { int e = strlen(t[i][0]); if (l > e && !strcmp(name + l - e, t[i][0])) return t[i][1]; }
    return "application/octet-stream";
}

static char attach[FS_PATH_MAX];                    /* путь к вложению ("" — без него) */

/* IMAP: копию отправленного — в папку "Отправленные" на сервере, чтобы её видел и телефон */
static int sent_up(const char *to, const char *subject, const char *body)
{
    static char m[1700];
    char b[420], u[300];
    if (!imap() || im_find(server, "gmail") || !im_open()) return 0;   /* Gmail кладёт копию сам */
    int ok = 0;
    if (f_sent[0]) {
        b64_encode((const u8 *)u, to_utf8(subject, u, sizeof(u)), b);
        to_utf8(body, u, sizeof(u));
        ksprintf(m, "From: <%s>\r\nTo: <%s>\r\nSubject: =?UTF-8?B?%s?=\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n%s\r\n", user, to, b, u);
        if (attach[0]) { int l = strlen(m); to_utf8(attach, u, sizeof(u)); ksprintf(m + l, "\r\n[%s]\r\n", u); }
        ksprintf(b, "zy APPEND \"%s\" (\\Seen) {%d}\r\n", f_sent, strlen(m));
        if (c_write(b) && im_line() && im[0] == '+' && c_write(m) && c_write("\r\n"))
            while (im_line()) if (!strncmp(im, "zy ", 3)) { ok = !strncmp(im + 3, "OK", 2); break; }
    }
    close_conn();
    return ok;
}

static int smtp_send(const char *to, const char *subject, const char *body)
{
    static char r[256], line[400], u8s[300], b64[420];
    if (!smtp[0]) { ksprintf(status, "%s", T("No SMTP server: press A")); return 0; }
    ksprintf(status, "%s %s:%d ...", T("Sending via"), smtp, smtp_port);
    desk_redraw(); desk_flush();
    if (!open_to(smtp, smtp_port, smtp_port == 465)) return 0;
    int ok = smtp_cmd(0, r, sizeof(r)) == 220;
    if (ok) ok = smtp_cmd("EHLO runix\r\n", r, sizeof(r)) == 250;
    if (ok && smtp_port == 587) {                           /* STARTTLS: включить шифрование */
        ok = smtp_cmd("STARTTLS\r\n", r, sizeof(r)) == 220;
        if (ok && !tls_connect(smtp)) { ksprintf(status, "TLS failed: %s", tls_error()); ok = 0; }
        if (ok) { secure_conn = 1; rn = rp = 0; ok = smtp_cmd("EHLO runix\r\n", r, sizeof(r)) == 250; }
    }
    if (ok && user[0] && pass[0]) {                          /* вход */
        ok = smtp_cmd("AUTH LOGIN\r\n", r, sizeof(r)) == 334;
        if (ok) { b64_encode((const u8 *)user, strlen(user), b64); ksprintf(line, "%s\r\n", b64); ok = smtp_cmd(line, r, sizeof(r)) == 334; }
        if (ok) { b64_encode((const u8 *)pass, strlen(pass), b64); ksprintf(line, "%s\r\n", b64); ok = smtp_cmd(line, r, sizeof(r)) == 235; }
        if (!ok) ksprintf(status, "%s: %s", T("Login refused"), r);
    }
    if (ok) { ksprintf(line, "MAIL FROM:<%s>\r\n", user); ok = smtp_cmd(line, r, sizeof(r)) == 250; }
    if (ok) { ksprintf(line, "RCPT TO:<%s>\r\n", to); ok = smtp_cmd(line, r, sizeof(r)) / 100 == 2; }
    if (ok) ok = smtp_cmd("DATA\r\n", r, sizeof(r)) == 354;
    if (ok) {
        int n = to_utf8(subject, u8s, sizeof(u8s));
        b64_encode((const u8 *)u8s, n, b64);
        int an = -1;
        u8 *ad = (u8 *)0xC00000;                                 /* вложение — в рабочую память (до 4 МБ) */
        if (attach[0]) { an = fs_read_file(attach, ad, 0x400000); if (an < 0) { ksprintf(status, "%s: %s", T("No such file"), attach); ok = 0; } }
        ksprintf(line, "From: <%s>\r\nTo: <%s>\r\nSubject: =?UTF-8?B?%s?=\r\nMIME-Version: 1.0\r\nX-Mailer: Runix Mail\r\n", user, to, b64);
        if (ok) ok = c_write(line);
        if (ok && an >= 0) ok = c_write("Content-Type: multipart/mixed; boundary=\"RunixMailPart\"\r\n\r\n--RunixMailPart\r\n");
        if (ok) ok = c_write("Content-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: 8bit\r\n\r\n");
        n = to_utf8(body, u8s, sizeof(u8s));
        if (ok && u8s[0] == '.') ok = c_write(".");            /* строка с точки — удвоить точку */
        if (ok) ok = c_write(u8s);
        if (ok && an >= 0) {                                   /* вторая часть: файл в base64, строки по 76 букв */
            const char *nm = attach;
            for (const char *q = attach; *q; q++) if (*q == '/') nm = q + 1;
            char nu[120];
            to_utf8(nm, nu, sizeof(nu));
            ksprintf(line, "\r\n--RunixMailPart\r\nContent-Type: %s; name=\"%s\"\r\nContent-Disposition: attachment; filename=\"%s\"\r\n"
                           "Content-Transfer-Encoding: base64\r\n\r\n", mime_of(nm), nu, nu);
            ok = c_write(line);
            static char chunk[4096];
            int cn = 0;
            for (int i = 0; ok && i < an; i += 57) {
                char l64[80];
                b64_encode(ad + i, an - i < 57 ? an - i : 57, l64);
                int ll = strlen(l64);
                memcpy(chunk + cn, l64, ll); cn += ll;
                chunk[cn++] = '\r'; chunk[cn++] = '\n';
                if (cn > (int)sizeof(chunk) - 100) { chunk[cn] = 0; ok = c_write(chunk); cn = 0; }
                if (i % (57 * 400) == 0) { ksprintf(status, "%s %d / %d KB", T("Sending"), i / 1024, an / 1024); desk_redraw(); desk_flush(); }
            }
            if (ok && cn) { chunk[cn] = 0; ok = c_write(chunk); }
            if (ok) ok = c_write("--RunixMailPart--\r\n");
        }
        if (ok) ok = smtp_cmd("\r\n.\r\n", r, sizeof(r)) == 250;
    }
    if (!ok && !memcmp(status, T("Sending via"), 4)) ksprintf(status, "%s: %s", T("Not sent"), r);
    smtp_cmd("QUIT\r\n", r, sizeof(r));
    if (secure_conn) tls_close();
    tcp_finish();
    tcp_unlock();
    if (ok) {
        ksprintf(status, "%s %s", T("Sent to"), to);
        static char cp[700];                             /* (4.1) копия — в "Отправленные" */
        struct datetime d;
        rtc_read(&d);
        ksprintf(cp, "To: %s\nSubject: %s\nDate: %02d.%02d.%04d %02d:%02d\n\n%s\n", to, subject, d.day, d.month, d.year, d.hour, d.min, body);
        if (attach[0]) { int l = strlen(cp); ksprintf(cp + l, "\n[%s: %s]\n", T("Attachment"), attach); }
        if (!sent_up(to, subject, body)) save_to(1, cp, strlen(cp));
    }
    return ok;
}

static void compose(void)
{
    load_cfg();
    static char to[64], subject[64], body[200];
    int c = contacts_pick(to, 60);                 /* (4.7) из контактов или набрать */
    if (c < 0 || (!c && !desk_prompt("To (e-mail address)", to, 60)) || !to[0]) return;
    if (!desk_prompt("Subject", subject, 60)) return;
    body[0] = 0;
    if (!desk_prompt("Text of the letter", body, 196)) return;
    if (!attach[0]) { const char *u = user_name(); if (u[0]) ksprintf(attach, "/home/%s/Downloads/", u); else ksprintf(attach, "/Downloads/"); }
    if (!desk_prompt("Attach a file (path; empty - no file)", attach, FS_PATH_MAX - 2)) return;
    { int l = strlen(attach); if (l && attach[l - 1] == '/') attach[0] = 0; }   /* только папка — значит, без файла */
    status[0] = 0;
    if (smtp_send(to, subject, body) > 0 && !c) contacts_learn(to);
    attach[0] = 0;                                  /* следующее письмо — снова без файла */
}

void mail_draw(int x, int y, int w, int h)
{
    load_cfg();
    char s[100];
    gfx_button(x + 2, y + 2, 80, 14, T("Mailbox"), BLUE);
    gfx_button(x + 86, y + 2, 80, 14, T("Check"), GREEN);
    gfx_button(x + 170, y + 2, 80, 14, T("Write"), COLOR_ORANGE);
    ksprintf(s, "%s@%s:%d", user[0] ? user : "?", server[0] ? server : "?", port);
    s[(w - 262) / 8 > 0 ? (w - 262) / 8 : 0] = 0;
    gfx_text(x + 258, y + 5, s, DARKGRAY);
    for (int f = 0; f < 4; f++) {                       /* (4.1) папки */
        gfx_rect(x + 2 + f * 82, y + 18, 80, 13, f == folder ? WHITE : LIGHTGRAY);
        gfx_text_fit(x + 5 + f * 82, y + 21, T(fold_names[f]), f == folder ? BLUE : DARKGRAY, 74, 1);
    }
    gfx_rect(x, y + 31, w, h - 43, WHITE);
    int rem = remote(), cnt = rem ? nmsg : nloc;
    if (!cnt) gfx_text(x + 6, y + 37, T(folder ? "The folder is empty" : "No letters yet. A - mailbox, C - check, W - write"), DARKGRAY);
    else if (!status[0]) gfx_text(x + w - 4 - gfx_tw(T("S - save, Del - trash, Tab - folder")), y + h - 10, T("S - save, Del - trash, Tab - folder"), DARKGRAY);
    for (int i = 0; i < cnt && 35 + i * 11 < h - 14; i++) {
        int ry = y + 34 + i * 11;
        if (i == sel) gfx_rect(x + 1, ry - 1, w - 2, 11, i == del_arm ? LIGHTRED : LIGHTCYAN);
        char f[20];
        int k = 0;
        if (rem && !msgs[i].seen) gfx_rect(x + 151, ry + 2, 3, 3, RED);   /* непрочитанное */
        for (const char *p = !rem ? loc[i].from : msgs[i].from; *p && k < 18; p++) f[k++] = *p;
        f[k] = 0;
        gfx_text(x + 4, ry, f, BLUE);
        char sub[60];
        ksprintf(sub, "%s", !rem ? loc[i].subject : msgs[i].subject);
        sub[(w - 160) / 8 > 0 && (w - 160) / 8 < 59 ? (w - 160) / 8 : 59] = 0;
        gfx_text(x + 156, ry, sub, BLACK);
    }
    gfx_text(x + 4, y + h - 10, status, DARKGRAY);
}

static void setup(void)
{
    char b[64];
    ksprintf(b, "%s", server);
    if (!desk_prompt("Mail server (e.g. imap.gmail.com)", b, 60)) return;
    ksprintf(server, "%s", b);
    ksprintf(b, "%d", port);
    if (desk_prompt("Port: 993 - IMAP (as on the phone), 995 - POP3", b, 6)) { int ok; port = atoi(b, &ok); }
    ksprintf(b, "%s", user);
    if (desk_prompt("User name (e-mail)", b, 60)) ksprintf(user, "%s", b);
    b[0] = 0;
    if (desk_prompt("Password (stored as plain text!)", b, 60)) ksprintf(pass, "%s", b);
    ksprintf(b, "%s", smtp);
    if (desk_prompt("SMTP server for sending (e.g. smtp.gmail.com)", b, 60)) ksprintf(smtp, "%s", b);
    ksprintf(b, "%d", smtp_port);
    if (desk_prompt("SMTP port: 465 (TLS), 587 (STARTTLS) or 25", b, 6)) { int ok; smtp_port = atoi(b, &ok); }
    f_sent[0] = f_trash[0] = 0; nmsg = 0;
    save_cfg();
    ksprintf(status, "%s", T("Saved. C - check mail"));
}

void mail_click(int x, int y)
{
    if (y < 18 && x < 84) setup();
    else if (y < 18 && x < 168) check();
    else if (y < 18 && x < 252) compose();
    else if (y < 31 && x < 330) set_folder(x / 82);
    else if (y >= 33) { int i = (y - 33) / 11; if (i < (remote() ? nmsg : nloc)) { if (i == sel) { if (!remote()) open_local(i); else read_msg(i); } sel = i; del_arm = -1; } }
    desk_redraw();
}

int mail_key(int k)
{
    if (k == 'a' || k == 'A') setup();
    else if (k == 'c' || k == 'C') check();
    else if (k == 'w' || k == 'W') compose();
    else if (k == KEY_UP && sel > 0) sel--;
    else if (k == KEY_DOWN && sel < (remote() ? nmsg : nloc) - 1) sel++;
    else if (k == '\n') { if (!remote()) open_local(sel); else read_msg(sel); }
    else if (k == '\t') set_folder(folder + 1);
    else if (k == 's' || k == 'S') save_letter();
    else if (k == KEY_DELETE) delete_letter();
    else return 0;
    desk_redraw();
    return 1;
}
