/* ruinst: 1.1 | Network backup: copies of all files to another Runix on the network, on a schedule */
/* rxz */
/* ============================================================
   netbackup — (4.3) резервные копии на другой Runix по сети.
   Пакет Магазина.

   На ДРУГОМ Runix запустить файловый сервер:  fileshare
   (или облако: cloud). Здесь:

     netbackup to АДРЕС ИМЯ ПАРОЛЬ   куда класть (имя и пароль —
                                     того Runix; адрес — 192.168.1.5
                                     или 192.168.1.5:8100 для cloud)
     netbackup every ЧАСОВ          как часто (сначала 24)
     netbackup keep N               сколько копий хранить там (7)
     netbackup                      работать: копия по расписанию
     netbackup now                  сделать копию и отправить сейчас
     netbackup list                 какие копии лежат там
     netbackup get ИМЯ              забрать копию оттуда (потом:
                                    restore ПУТЬ)

   Копия — та же, что делает команда backup (все файлы и
   настройки), там она лежит в папке runix-backups. Большие
   копии идут кусками по 2 МБ — тому Runix нужен раздел /data.
   Настройки — /var/netbackup.conf.
   ============================================================ */
#include "srv.h"

#define BUF ((u8 *)0x500000)
#define CH 2000000
#define DIR "runix-backups"

static char host[80], user[40], pass[60];
static int port = 8000, every = 24, keep = 7;
static u32 last_ok;
static char lastmsg[120];

static void conf_load(void)
{
    static char c[600];
    int n = read_file("/var/netbackup.conf", c, sizeof c - 1);
    if (n <= 0) return;
    c[n] = 0;
    char w[100], h[80];
    const char *p = c;
    p = next_word(p, h, sizeof h); p = next_word(p, user, sizeof user); p = next_word(p, pass, sizeof pass);
    p = next_word(p, w, sizeof w); every = hnum(w) ? hnum(w) : 24;
    p = next_word(p, w, sizeof w); keep = hnum(w) ? hnum(w) : 7;
    p = next_word(p, w, sizeof w); last_ok = (u32)hnum(w);
    if (!sncmp(h, "-", 2)) h[0] = 0;
    scpy(host, h, sizeof host);
    port = 8000;
    for (char *q = host; *q; q++) if (*q == ':') { *q = 0; port = hnum(q + 1); break; }
}
static void conf_save(void)
{
    char c[600], hp[100];
    if (port != 8000) fmt(hp, sizeof hp, "%s:%d", host, port); else scpy(hp, host[0] ? host : "-", sizeof hp);
    int n = fmt(c, sizeof c, "%s %s %s %d %d %u\n", hp, user[0] ? user : "-", pass[0] ? pass : "-", every, keep, last_ok);
    write_file("/var/netbackup.conf", c, n);
}

/* ---------- HTTP к тому Runix ---------- */
static char head[16000];
static int body_at, head_n;
static int status_code(void) { const char *p = head; while (*p && *p != ' ') p++; return hnum(p + (*p == ' ')); }
/* запрос: метод, путь (UTF-8, уже с %), тело; ответ — код (0 — нет связи); тело ответа — head+body_at */
static int req(const char *method, const char *path, const void *body, int n, const char *extra)
{
    if (net_connect(host, port) <= 0) return 0;
    char up[120], u8b[120], auth[200], h[900];
    fmt(up, sizeof up, "%s:%s", user, pass);
    int l = to_utf8(up, u8b, sizeof u8b);
    b64_encode((const u8 *)u8b, l, auth);
    fmt(h, sizeof h, "%s %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Basic %s\r\nContent-Length: %u\r\nConnection: close\r\n%s\r\n",
        method, path, host, auth, (u32)n, extra ? extra : "");
    int ok = send_s(h) && send_all(body, n);
    int code = 0;
    if (ok) {
        head_n = recv_head(head, sizeof head, &body_at, 15000);
        if (head_n > 0) {
            code = status_code();
            int want = hnum(header(head, "Content-Length"));
            if (body_at >= 0 && want > 0 && body_at + want < (int)sizeof head) head_n = recv_more(head, head_n, body_at + want, 5000);
            head[head_n] = 0;
        }
    }
    net_close();
    return code;
}
static void say(const char *s) { scpy(lastmsg, s, sizeof lastmsg); status_add(s); }

/* ---------- сделать копию и отправить ---------- */
static int newest_pak(char *out)
{
    static char l[4000];
    int n = f_list("/backups", l, sizeof l - 1);
    if (n <= 0) return 0;
    l[n] = 0;
    out[0] = 0;
    for (char *p = l; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (ends(p, ".pak") && sncmp(p, out, 100) > 0) scpy(out, p, 100);
        *e = c; p = *e ? e + 1 : e;
    }
    return out[0] != 0;
}
static int send_now(void)
{
    char m[160], name[100], path[160], url[300], u8n[200];
    if (!host[0]) { say(T("Не задано куда: netbackup to АДРЕС ИМЯ ПАРОЛЬ", "No target: netbackup to ADDRESS NAME PASSWORD")); return 0; }
    say(T("делаю копию (backup)...", "making a backup..."));
    char before[100] = "";
    newest_pak(before);
    f_unlink("/tmp/.nb.out");
    spawn("backup > /tmp/.nb.out");
    char bo[300]; int bn = read_file("/tmp/.nb.out", bo, sizeof bo - 1); if (bn < 0) bn = 0; bo[bn] = 0;
    f_unlink("/tmp/.nb.out");
    u32 size = 0;
    if (newest_pak(name)) { fmt(path, sizeof path, "/backups/%s", name); f_stat(path, &size); }
    if (!name[0] || !size || !sncmp(name, before, 100)) {
        if (name[0] && !size) f_unlink(path);                          /* пустая (диск полон) — убрать */
        const char *e = bo; for (const char *q = bo; *q; q++) if (!sncmp(q, "backup: ", 8)) { e = q; break; }
        char ln[120]; int i = 0; while (e[i] && e[i] != '\n' && i < 119) { ln[i] = e[i]; i++; } ln[i] = 0;
        fmt(m, sizeof m, "%s %s", T("копия не получилась:", "the backup failed:"), ln[0] ? ln : "?");
        say(m); return 0;
    }
    int c = req("MKCOL", "/" DIR "/", "", 0, 0);
    if (!c) { fmt(m, sizeof m, "%s %s:%d", T("нет связи с", "can not reach"), host, port); say(m); return 0; }
    if (c == 401) { say(T("тот Runix не принял имя или пароль", "the other Runix rejected the name or password")); return 0; }
    to_utf8(name, u8n, sizeof u8n);
    int fd = f_open(path);
    if (fd < 0) return 0;
    u32 off = 0;
    int ok = 1;
    do {
        int want = size - off > CH ? CH : (int)(size - off);
        int got = want ? f_read(fd, BUF, want) : 0;
        if (got < 0 || got != want) { ok = 0; break; }
        fmt(url, sizeof url, "/" DIR "/%U?off=%u", u8n, off);
        int r = req("PUT", url, BUF, got, "Content-Type: application/octet-stream\r\n");
        if (r < 200 || r >= 300) {
            fmt(m, sizeof m, "%s %d%s", T("отправка не удалась: ответ", "upload failed: answer"), r,
                r == 413 || r == 409 ? T(" (тому Runix нужен раздел /data для больших файлов)", " (the other Runix needs a /data partition for big files)") : "");
            say(m); ok = 0; break;
        }
        off += got;
        fmt(m, sizeof m, "%s %s: %u / %u KB", T("отправляю", "sending"), name, off / 1024, size / 1024);
        nlines = nlines ? nlines - 1 : 0; status_add(m);
    } while (off < size);
    f_close(fd);
    if (!ok) return 0;
    last_ok = now_unix();
    conf_save();
    fmt(m, sizeof m, "%s %s (%u KB) -> %s", T("готово:", "done:"), name, size / 1024, host);
    say(m);
    /* старые копии там: оставить keep */
    for (int round = 0; round < 50; round++) {
        if (req("PROPFIND", "/" DIR "/", "", 0, "Depth: 1\r\n") != 207) break;
        int cnt = 0; char old[200] = "";
        for (const char *p = head + (body_at > 0 ? body_at : 0); *p; p++) {
            if (sncmp(p, "<D:href>", 8)) continue;
            p += 8;
            char hr[200]; int i = 0;
            while (*p && *p != '<' && i < 199) hr[i++] = *p++;
            hr[i] = 0;
            if (!ends(hr, ".pak")) continue;
            cnt++;
            if (!old[0] || sncmp(hr, old, 200) < 0) scpy(old, hr, sizeof old);
        }
        if (cnt <= keep || !old[0]) break;
        req("DELETE", old, "", 0, 0);
    }
    return 1;
}

static void list_remote(void)
{
    int c = req("PROPFIND", "/" DIR "/", "", 0, "Depth: 1\r\n");
    if (c != 207) { puts(c ? T("Там копий нет (или нет доступа).\n", "No backups there (or no access).\n") : T("Нет связи.\n", "Can not connect.\n")); return; }
    int cnt = 0;
    for (const char *p = head + (body_at > 0 ? body_at : 0); *p; p++) {
        if (sncmp(p, "<D:href>", 8)) continue;
        p += 8;
        char hr[200], d[200], cn[200]; int i = 0;
        while (*p && *p != '<' && i < 199) hr[i++] = *p++;
        hr[i] = 0;
        if (!ends(hr, ".pak")) continue;
        url_decode(hr + sizeof DIR + 1, d, sizeof d);
        from_utf8(d, cn, sizeof cn);
        puts("  "); puts(cn); puts("\n"); cnt++;
    }
    if (!cnt) puts(T("Там пока нет копий.\n", "No backups there yet.\n"));
    else puts(T("Забрать: netbackup get ИМЯ\n", "Fetch one: netbackup get NAME\n"));
}

static void get_remote(const char *name)
{
    char u8n[200], url[300], out[200], m[200];
    to_utf8(name, u8n, sizeof u8n);
    u32 z;
    int big = f_stat("/data", &z) == 2;
    if (big) { if (f_stat("/data/backups", &z) != 2) f_mkdir("/data/backups"); fmt(out, sizeof out, "/data/backups/%s", name); }
    else fmt(out, sizeof out, "/backups/%s", name);
    fmt(url, sizeof url, "/" DIR "/%U", u8n);
    if (net_connect(host, port) <= 0) { puts(T("Нет связи.\n", "Can not connect.\n")); return; }
    char up[120], u8b[120], auth[200], h[700];
    fmt(up, sizeof up, "%s:%s", user, pass);
    b64_encode((const u8 *)u8b, to_utf8(up, u8b, sizeof u8b), auth);
    fmt(h, sizeof h, "GET %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Basic %s\r\nConnection: close\r\n\r\n", url, host, auth);
    send_s(h);
    head_n = recv_head(head, sizeof head, &body_at, 15000);
    if (head_n <= 0 || body_at < 0 || status_code() != 200) { net_close(); fmt(m, sizeof m, "%s %d\n", T("Не получилось, ответ", "Failed, answer"), head_n > 0 ? status_code() : 0); puts(m); return; }
    u32 total = (u32)hnum(header(head, "Content-Length")), got = 0;
    int have = head_n - body_at, first = 1, ok = 1;
    memmove(BUF, head + body_at, have);
    for (;;) {
        int idle = 0;
        while (have < CH && got + have < total) {
            int r = net_recv_wait(BUF + have, CH - have);
            if (r < 0) break;
            if (r == 0) { idle += 200; if (idle > 15000) break; continue; }
            idle = 0; have += r;
        }
        if (!have) break;
        if (big) ok = file_append(out, BUF, have, first);
        else if (first && got + have >= total) ok = write_file(out, BUF, have) > 0;
        else { ok = 0; puts(T("Копия большая: нужен раздел /data.\n", "The backup is big: needs the /data partition.\n")); }
        if (!ok) break;
        got += have; have = 0; first = 0;
        fmt(m, sizeof m, "\r%u / %u KB  ", got / 1024, total / 1024); puts(m);
        if (got >= total) break;
    }
    net_close();
    if (ok && got == total && total) { fmt(m, sizeof m, "\n%s %s\n%s restore %s\n", T("Сохранено:", "Saved:"), out, T("Вернуть файлы:", "To get the files back:"), out); puts(m); }
    else puts(T("\nНе удалось скачать целиком.\n", "\nCould not download all of it.\n"));
}

int main(const char *args)
{
    char w[100], a1[80], a2[60], a3[60], m[300];
    conf_load();
    const char *p = next_word(args, w, sizeof w);
    if (!sncmp(w, "to", 3)) {
        p = next_word(p, a1, sizeof a1); p = next_word(p, a2, sizeof a2); next_word(p, a3, sizeof a3);
        if (!a1[0] || !a2[0] || !a3[0]) { puts(T("Так: netbackup to АДРЕС ИМЯ ПАРОЛЬ\n", "Usage: netbackup to ADDRESS NAME PASSWORD\n")); return 1; }
        scpy(host, a1, sizeof host); scpy(user, a2, sizeof user); scpy(pass, a3, sizeof pass);
        port = 8000;
        for (char *q = host; *q; q++) if (*q == ':') { *q = 0; port = hnum(q + 1); break; }
        int c = req("PROPFIND", "/", "", 0, "Depth: 0\r\n");
        conf_save();
        if (c == 207) fmt(m, sizeof m, "%s %s:%d\n", T("Готово, связь есть:", "Done, connected:"), host, port);
        else if (c == 401) fmt(m, sizeof m, "%s\n", T("Сохранил, но тот Runix не принял имя или пароль.", "Saved, but the other Runix rejected the name or password."));
        else fmt(m, sizeof m, "%s %s:%d %s\n", T("Сохранил, но сейчас нет связи с", "Saved, but can not reach"), host, port, T("(там запущен fileshare?)", "(is fileshare running there?)"));
        puts(m);
        return 0;
    }
    if (!sncmp(w, "every", 6)) { next_word(p, a1, sizeof a1); if (hnum(a1) > 0) every = hnum(a1); conf_save(); fmt(m, sizeof m, "%s %d %s\n", T("Копия каждые", "A backup every"), every, T("ч.", "h.")); puts(m); return 0; }
    if (!sncmp(w, "keep", 5)) { next_word(p, a1, sizeof a1); if (hnum(a1) > 0) keep = hnum(a1); conf_save(); fmt(m, sizeof m, "%s %d\n", T("Хранить там копий:", "Keep there:"), keep); puts(m); return 0; }
    if (!host[0] && w[0] != '-') { puts(T("Сначала: netbackup to АДРЕС ИМЯ ПАРОЛЬ (на том Runix запустите fileshare)\n", "First: netbackup to ADDRESS NAME PASSWORD (run fileshare on the other Runix)\n")); return 1; }
    if (!sncmp(w, "list", 5)) { list_remote(); return 0; }
    if (!sncmp(w, "get", 4)) { next_word(p, a1, sizeof a1); if (!a1[0]) { list_remote(); return 0; } get_remote(a1); return 0; }
    char info[300];
    fmt(info, sizeof info, "%s %s:%d (%s)   %s %d %s, %s %d",
        T("Куда:", "To:"), host, port, user, T("каждые", "every"), every, T("ч", "h"), T("хранить", "keep"), keep);
    if (!sncmp(w, "now", 4)) { status_draw(T("Копия на другой Runix", "Backup to another Runix"), info); int ok = send_now(); status_draw(T("Копия на другой Runix", "Backup to another Runix"), info); return ok ? 0 : 1; }
    status_draw(T("Копии на другой Runix — по расписанию", "Backups to another Runix - on a schedule"), info);
    u32 last_try = 0;
    for (;;) {
        if (want_stop()) break;
        u32 now = now_unix();
        if (now >= last_ok + (u32)every * 3600 && now >= last_try + 600) {      /* не вышло — снова через 10 минут */
            last_try = now;
            send_now();
            status_draw(T("Копии на другой Runix — по расписанию", "Backups to another Runix - on a schedule"), info);
        }
        sleep_ms(500);
    }
    puts(T("Остановлено.\n", "Stopped.\n"));
    return 0;
}
