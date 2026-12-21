/* ============================================================
   mail.c — "Почта": читать письма по POP3 (в модуле /sys/ext.bin).

   POP3 — простой разговор с почтовым сервером строками:
     USER имя / PASS пароль   — войти
     STAT                     — сколько писем
     TOP n 0                  — заголовки письма n (от кого, тема)
     RETR n                   — письмо целиком
     QUIT
   Ответ "+OK ..." — хорошо, "-ERR ..." — ошибка. Письмо кончается
   строкой из одной точки. Порт 995 — то же самое через TLS
   (шифрование, как в https), порт 110 — без шифрования.
   Темы вида =?UTF-8?B?...?= (base64) и =?UTF-8?Q?...?= раскодируем,
   русские буквы показываем. Письмо открывается в окне Reader.
   Ящик (сервер, порт, имя, пароль) — в файле .mail в домашней
   папке. ВНИМАНИЕ: пароль там лежит открытым текстом.
   ============================================================ */
#include "runix.h"

#define MAXMSG 20
static char server[64], user[64], pass[64], smtp[64];
static int port = 995, loaded, smtp_port = 465;
static struct { int num; char from[48], subject[64]; } msgs[MAXMSG];
static int nmsg, total, sel;
/* (4.1) папки: 0 Входящие (на сервере), 1 Отправленные, 2 Сохранённые, 3 Корзина —
   письма текстом в ~/Mail/Sent, ~/Mail/Saved, ~/Mail/Trash */
static const char *fold_names[4] = { "Inbox", "Sent", "Saved letters", "Trash" };
static const char *fold_dirs[4] = { "", "Sent", "Saved", "Trash" };
static int folder;
static struct { char file[28], from[36], subject[56]; } loc[MAXMSG];
static int nloc, del_arm = -1;
static char status[80];
static int secure_conn;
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
static int open_conn(void) { return open_to(server, port, port == 995); }

static void close_conn(void)
{
    char r[128];
    cmd("QUIT\r\n", r, sizeof(r));
    if (secure_conn) tls_close();
    tcp_finish();
    tcp_unlock();
}

/* ---------- раскодировать ---------- */
static int b64v(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int b64_decode(const char *s, int n, u8 *out)
{
    int k = 0, bitsv = 0, nb = 0;
    for (int i = 0; i < n; i++) {
        int v = b64v((u8)s[i]);
        if (v < 0) continue;
        bitsv = bitsv << 6 | v; nb += 6;
        if (nb >= 8) { nb -= 8; out[k++] = (u8)(bitsv >> nb); }
    }
    return k;
}

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

/* UTF-8 -> наши буквы (русские), прочее UTF-8 — '?' */
static int utf8_ours(const u8 *s, int n, char *out, int max)
{
    int k = 0;
    for (int i = 0; i < n && k < max - 1; i++) {
        u8 c = s[i];
        if ((c == 0xD0 || c == 0xD1) && i + 1 < n) { out[k++] = (char)cyr_from_utf8(c, s[i + 1]); i++; }
        else if (c >= 0xC0) { out[k++] = '?'; while (i + 1 < n && (s[i + 1] & 0xC0) == 0x80) i++; }
        else if (c >= 0x80) continue;
        else out[k++] = c;
    }
    out[k] = 0;
    return k;
}

/* Заголовок: "=?UTF-8?B?...?=" и "=?UTF-8?Q?...?=" — по-человечески */
static void header_text(const char *s, char *out, int max)
{
    static u8 tmp[512];
    int k = 0;
    for (const char *p = s; *p && k < 500; ) {
        if (p[0] == '=' && p[1] == '?') {
            const char *q1 = p + 2;
            while (*q1 && *q1 != '?') q1++;
            if (!*q1) break;
            int enc = q1[1] | 32;
            const char *data = q1 + 3, *end = data;
            while (*end && !(end[0] == '?' && end[1] == '=')) end++;
            if (enc == 'b') k += b64_decode(data, end - data, tmp + k);
            else for (const char *d = data; d < end && k < 500; d++) {
                if (*d == '_') tmp[k++] = ' ';
                else if (*d == '=' && hexv(d[1]) >= 0 && hexv(d[2]) >= 0) { tmp[k++] = hexv(d[1]) * 16 + hexv(d[2]); d += 2; }
                else tmp[k++] = *d;
            }
            p = *end ? end + 2 : end;
            while (*p == ' ' && p[1] == '=' && p[2] == '?') p++;   /* пробел между двумя кусками — лишний */
            continue;
        }
        tmp[k++] = *p++;
    }
    utf8_ours(tmp, k, out, max);
}

/* ---------- проверить почту ---------- */
static void check(void)
{
    if (!server[0]) { ksprintf(status, "%s", T("Set up your mailbox first (A)")); return; }
    ksprintf(status, "%s %s:%d ...", T("Connecting to"), server, port);
    desk_redraw(); desk_flush();
    if (!open_conn()) return;
    char r[512], c[160];
    if (!cmd(0, r, sizeof(r))) { ksprintf(status, "server: %s", r); close_conn(); return; }   /* приветствие */
    ksprintf(c, "USER %s\r\n", user);
    if (!cmd(c, r, sizeof(r))) { ksprintf(status, "USER: %s", r); close_conn(); return; }
    ksprintf(c, "PASS %s\r\n", pass);
    if (!cmd(c, r, sizeof(r))) { ksprintf(status, "%s", T("Wrong name or password")); close_conn(); return; }
    if (!cmd("STAT\r\n", r, sizeof(r))) { ksprintf(status, "STAT: %s", r); close_conn(); return; }
    int ok;
    total = atoi(r + 4, &ok);
    nmsg = 0;
    for (int m = total; m >= 1 && nmsg < MAXMSG; m--) {   /* новые — сверху */
        ksprintf(c, "TOP %d 0\r\n", m);
        if (!cmd(c, r, sizeof(r))) break;
        msgs[nmsg].num = m;
        ksprintf(msgs[nmsg].from, "?");
        ksprintf(msgs[nmsg].subject, "(no subject)");
        for (;;) {
            if (c_line(r, sizeof(r)) < 0 || !strcmp(r, ".")) break;
            if (!memcmp(r, "From: ", 6) || !memcmp(r, "from: ", 6)) header_text(r + 6, msgs[nmsg].from, sizeof(msgs[0].from));
            if (!memcmp(r, "Subject: ", 9) || !memcmp(r, "subject: ", 9)) header_text(r + 9, msgs[nmsg].subject, sizeof(msgs[0].subject));
        }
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
        static const char *ext[] = { ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".PNG", ".JPG", 0 };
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
    char dir[FS_PATH_MAX], fn[28], path[FS_PATH_MAX + 32], line[200];
    const char *u = user_name();
    if (u[0]) ksprintf(dir, "/home/%s/Downloads", u); else ksprintf(dir, "/Downloads");
    u32 sz;
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    int l = 0;
    for (const char *q = name; *q && l < 23; q++) fn[l++] = *q == '/' || *q == '\\' || *q == ':' ? '_' : *q;
    fn[l] = 0;
    if (!l) ksprintf(fn, "attachment%d", k + 1);
    ksprintf(path, "%s/%s", dir, fn);
    int ok = fs_write_file(path, d, n);
    ksprintf(line, ok ? "\n[%s: %s, %d KB]\n" : "\n[%s: %s - can not save]\n", T("Attachment saved"), path, (n + 1023) / 1024);
    int ll = strlen(line);
    if (ll > room) ll = room;
    memcpy(out, line, ll);
    return ll;
}

static int last_len;                                /* (4.1) длина последнего прочитанного письма (текст — 0xC00000) */
static void read_msg_to(int i, int show)
{
    last_len = -1;
    if (i < 0 || i >= nmsg) return;
    if (!open_conn()) return;
    char r[1024], c[64];
    char *out = (char *)0xC00000;                      /* текст письма — в рабочую память */
    u8 *att = (u8 *)0xD00000;                          /* вложение — следом (до 8 МБ) */
    int on = 0, in_body = 0, b64 = 0, qp = 0;
    int parts = 0, in_phdr = 0, p_b64 = 0, p_qp = 0, p_att = 0, p_html = 0, att_n = 0, saved = 0;
    char p_name[64];
    p_name[0] = 0;
    static u8 dec[1024];
    if (!cmd(0, r, sizeof(r))) { close_conn(); return; }
    ksprintf(c, "USER %s\r\n", user); cmd(c, r, sizeof(r));
    ksprintf(c, "PASS %s\r\n", pass);
    if (!cmd(c, r, sizeof(r))) { close_conn(); ksprintf(status, "%s", T("Wrong name or password")); return; }
    ksprintf(c, "RETR %d\r\n", msgs[i].num);
    if (!cmd(c, r, sizeof(r))) { close_conn(); ksprintf(status, "RETR: %s", r); return; }
    for (;;) {
        int n = c_line(r, sizeof(r));
        if (n < 0 || !strcmp(r, ".")) break;
        char *line = r[0] == '.' ? r + 1 : r;           /* ".." в начале — это "." */
        if (on > 0xF0000) continue;
        if (!in_body) {
            if (!line[0]) { in_body = 1; out[on++] = '\n'; continue; }
            if (!memcmp(line, "Content-Transfer-Encoding: base64", 33)) b64 = 1;
            if (!memcmp(line, "Content-Transfer-Encoding: quoted-printable", 43)) qp = 1;
            if (!memcmp(line, "From: ", 6) || !memcmp(line, "To: ", 4) || !memcmp(line, "Subject: ", 9) || !memcmp(line, "Date: ", 6)) {
                char h[200];
                int hl = line[0] == 'S' ? 9 : line[0] == 'T' ? 4 : 6;
                header_text(line + hl, h, sizeof(h));
                memcpy(out + on, line, hl); on += hl;
                int l = strlen(h); memcpy(out + on, h, l); on += l;
                out[on++] = '\n';
            }
            continue;
        }
        if (!memcmp(line, "--", 2) && line[2] && line[2] != ' ') {        /* граница части письма (multipart) */
            if (p_att && att_n > 0) on += save_attachment(p_name, att, att_n, out + on, 0xF0000 - on, saved++);
            parts = 1; in_phdr = 1; p_b64 = p_qp = p_att = p_html = att_n = 0; p_name[0] = 0;
            continue;
        }
        if (in_phdr) {                                  /* заголовки части: кодировка, имя файла */
            if (!line[0]) { in_phdr = 0; if (p_name[0]) p_att = 1; continue; }
            if (!memcmp(line, "Content-Transfer-Encoding: base64", 33) || !memcmp(line, "Content-Transfer-Encoding: BASE64", 33)) p_b64 = 1;
            if (!memcmp(line, "Content-Transfer-Encoding: quoted-printable", 43)) p_qp = 1;
            if (!memcmp(line, "Content-Type: text/html", 23)) p_html = 1;
            if (!memcmp(line, "Content-Disposition: attachment", 31)) p_att = 1;
            for (char *q = line; *q; q++)                /* filename="..." или name="..." */
                if ((!memcmp(q, "filename=", 9) || (!memcmp(q, "name=", 5) && (q == line || q[-1] == ' ' || q[-1] == ';')))) {
                    char *v = q + (q[0] == 'f' ? 9 : 5);
                    if (*v == '"') v++;
                    char raw[120];
                    int k = 0;
                    while (v[k] && v[k] != '"' && v[k] != ';' && k < 119) { raw[k] = v[k]; k++; }
                    raw[k] = 0;
                    header_text(raw, p_name, sizeof(p_name));
                    break;
                }
            continue;
        }
        if (parts && p_att) {                           /* вложение: копим (base64 -> байты) */
            if (p_b64 && att_n < 0x7F0000) att_n += b64_decode(line, strlen(line), att + att_n);
            else if (!p_b64 && att_n < 0x7F0000) { int ll = strlen(line); memcpy(att + att_n, line, ll); att_n += ll; att[att_n++] = '\n'; }
            continue;
        }
        if (parts && p_html) continue;                  /* та же буква в HTML — уже есть простым текстом */
        int l;
        int ub64 = parts ? p_b64 : b64, uqp = parts ? p_qp : qp;
        if (ub64) l = b64_decode(line, strlen(line), dec);
        else if (uqp) {
            l = 0;
            int soft = 0, ll = strlen(line);
            if (ll && line[ll - 1] == '=') { soft = 1; ll--; }
            for (int k = 0; k < ll; k++)
                if (line[k] == '=' && hexv(line[k + 1]) >= 0 && hexv(line[k + 2]) >= 0) { dec[l++] = hexv(line[k + 1]) * 16 + hexv(line[k + 2]); k += 2; }
                else dec[l++] = line[k];
            if (!soft) dec[l++] = '\n';
        } else { l = strlen(line); memcpy(dec, line, l); dec[l++] = '\n'; }
        on += utf8_ours(dec, l, out + on, 0xF0000 - on);
    }
    if (p_att && att_n > 0) on += save_attachment(p_name, att, att_n, out + on, 0xF0000 - on, saved++);
    close_conn();
    last_len = on;
    if (!show) return;
    if (fs_write_file("/tmp/mail.txt", out, on)) reader_open("/tmp/mail.txt");
    show_pictures(out, on);
}
static void read_msg(int i) { read_msg_to(i, 1); }

/* (4.1) S — сохранить письмо в "Сохранённые"; Del — в корзину (с сервера — удалить там) */
static void save_letter(void)
{
    if (folder != 0 || sel >= nmsg) return;
    read_msg_to(sel, 0);
    if (last_len > 0 && save_to(2, (char *)0xC00000, last_len)) ksprintf(status, "%s", T("Saved in the folder Saved"));
}
static void delete_letter(void)
{
    int cnt = folder ? nloc : nmsg;
    if (sel >= cnt) return;
    if (del_arm != sel) { del_arm = sel; ksprintf(status, "%s", T(folder == 3 ? "Delete forever? Press Del again" : "To the trash? Press Del again")); return; }
    del_arm = -1;
    if (folder == 0) {                                   /* с сервера: копию — в корзину, потом DELE */
        read_msg_to(sel, 0);
        if (last_len <= 0 || !save_to(3, (char *)0xC00000, last_len)) { ksprintf(status, "%s", T("Could not delete")); return; }
        if (!open_conn()) return;
        char r[256], c[64];
        int ok = cmd(0, r, sizeof(r));
        ksprintf(c, "USER %s\r\n", user); if (ok) ok = cmd(c, r, sizeof(r));
        ksprintf(c, "PASS %s\r\n", pass); if (ok) ok = cmd(c, r, sizeof(r));
        ksprintf(c, "DELE %d\r\n", msgs[sel].num); if (ok) ok = cmd(c, r, sizeof(r));
        close_conn();                                    /* QUIT — сервер удаляет только теперь */
        if (!ok) { ksprintf(status, "DELE: %s", r); return; }
        for (int k = sel; k < nmsg - 1; k++) msgs[k] = msgs[k + 1];
        nmsg--;
        if (sel >= nmsg && sel) sel--;
        ksprintf(status, "%s", T("Moved to the trash"));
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
    char *t = (char *)0xC00000;
    int n = fs_read_file(f, t, 0xF0000);
    if (n > 0) show_pictures(t, n);
}
static void set_folder(int f)
{
    folder = f & 3; sel = 0; del_arm = -1;
    if (folder) load_folder();
    status[0] = 0;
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
    int n = 0;
    for (const u8 *p = (const u8 *)s; *p && n < max - 3; p++) {
        int idx = cyr_index(*p);
        if (idx >= 0) {
            int small = idx >= 33, i = idx % 33;
            int cp = i == 6 ? (small ? 0x451 : 0x401) : 0x410 + (i > 6 ? i - 1 : i) + (small ? 0x20 : 0);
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
        save_to(1, cp, strlen(cp));
    }
    return ok;
}

static void compose(void)
{
    load_cfg();
    static char to[64], subject[64], body[200];
    if (!desk_prompt("To (e-mail address)", to, 60) || !to[0]) return;
    if (!desk_prompt("Subject", subject, 60)) return;
    body[0] = 0;
    if (!desk_prompt("Text of the letter", body, 196)) return;
    if (!attach[0]) { const char *u = user_name(); if (u[0]) ksprintf(attach, "/home/%s/Downloads/", u); else ksprintf(attach, "/Downloads/"); }
    if (!desk_prompt("Attach a file (path; empty - no file)", attach, FS_PATH_MAX - 2)) return;
    { int l = strlen(attach); if (l && attach[l - 1] == '/') attach[0] = 0; }   /* только папка — значит, без файла */
    status[0] = 0;
    smtp_send(to, subject, body);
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
    int cnt = folder ? nloc : nmsg;
    if (!cnt) gfx_text(x + 6, y + 37, T(folder ? "The folder is empty" : "No letters yet. A - mailbox, C - check, W - write"), DARKGRAY);
    else if (!status[0]) gfx_text(x + w - 4 - gfx_tw(T("S - save, Del - trash, Tab - folder")), y + h - 10, T("S - save, Del - trash, Tab - folder"), DARKGRAY);
    for (int i = 0; i < cnt && 35 + i * 11 < h - 14; i++) {
        int ry = y + 34 + i * 11;
        if (i == sel) gfx_rect(x + 1, ry - 1, w - 2, 11, i == del_arm ? LIGHTRED : LIGHTCYAN);
        char f[20];
        int k = 0;
        for (const char *p = folder ? loc[i].from : msgs[i].from; *p && k < 18; p++) f[k++] = *p;
        f[k] = 0;
        gfx_text(x + 4, ry, f, BLUE);
        char sub[60];
        ksprintf(sub, "%s", folder ? loc[i].subject : msgs[i].subject);
        sub[(w - 160) / 8 > 0 && (w - 160) / 8 < 59 ? (w - 160) / 8 : 59] = 0;
        gfx_text(x + 156, ry, sub, BLACK);
    }
    gfx_text(x + 4, y + h - 10, status, DARKGRAY);
}

static void setup(void)
{
    char b[64];
    ksprintf(b, "%s", server);
    if (!desk_prompt("POP3 server (e.g. pop.gmail.com)", b, 60)) return;
    ksprintf(server, "%s", b);
    ksprintf(b, "%d", port);
    if (desk_prompt("Port: 995 (TLS) or 110", b, 6)) { int ok; port = atoi(b, &ok); }
    ksprintf(b, "%s", user);
    if (desk_prompt("User name (e-mail)", b, 60)) ksprintf(user, "%s", b);
    b[0] = 0;
    if (desk_prompt("Password (stored as plain text!)", b, 60)) ksprintf(pass, "%s", b);
    ksprintf(b, "%s", smtp);
    if (desk_prompt("SMTP server for sending (e.g. smtp.gmail.com)", b, 60)) ksprintf(smtp, "%s", b);
    ksprintf(b, "%d", smtp_port);
    if (desk_prompt("SMTP port: 465 (TLS), 587 (STARTTLS) or 25", b, 6)) { int ok; smtp_port = atoi(b, &ok); }
    save_cfg();
    ksprintf(status, "%s", T("Saved. C - check mail"));
}

void mail_click(int x, int y)
{
    if (y < 18 && x < 84) setup();
    else if (y < 18 && x < 168) check();
    else if (y < 18 && x < 252) compose();
    else if (y < 31 && x < 330) set_folder(x / 82);
    else if (y >= 33) { int i = (y - 33) / 11; if (i < (folder ? nloc : nmsg)) { if (i == sel) { if (folder) open_local(i); else read_msg(i); } sel = i; del_arm = -1; } }
    desk_redraw();
}

int mail_key(int k)
{
    if (k == 'a' || k == 'A') setup();
    else if (k == 'c' || k == 'C') check();
    else if (k == 'w' || k == 'W') compose();
    else if (k == KEY_UP && sel > 0) sel--;
    else if (k == KEY_DOWN && sel < (folder ? nloc : nmsg) - 1) sel++;
    else if (k == '\n') { if (folder) open_local(sel); else read_msg(sel); }
    else if (k == '\t') set_folder(folder + 1);
    else if (k == 's' || k == 'S') save_letter();
    else if (k == KEY_DELETE) delete_letter();
    else return 0;
    desk_redraw();
    return 1;
}
