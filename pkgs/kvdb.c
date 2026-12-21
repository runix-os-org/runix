/* ruinst: 1.1 | kvdb: a small database for sites and scripts - tables of keys and values, from the console or over HTTP */
/* rxz */
/* ============================================================
   kvdb — (4.3) маленькая база данных: таблицы «ключ → значение»,
   как Redis. Для скриптов, сайтов и своих программ.

   В консоли:
     kvdb set ТАБЛИЦА КЛЮЧ ЗНАЧЕНИЕ     записать
     kvdb get ТАБЛИЦА КЛЮЧ              прочитать
     kvdb del ТАБЛИЦА КЛЮЧ              удалить
     kvdb list ТАБЛИЦА [НАЧАЛО]         все ключи (или начинающиеся с...)
     kvdb incr ТАБЛИЦА КЛЮЧ             +1 (счётчик посещений)
     kvdb tables                        все таблицы
     kvdb dump ТАБЛИЦА                  всё как JSON
   Службой (порт 8900, вход — имя и пароль администратора):
     GET  /ТАБЛИЦА/КЛЮЧ                 значение (404 — нет)
     PUT  /ТАБЛИЦА/КЛЮЧ  (тело)         записать
     DELETE /ТАБЛИЦА/КЛЮЧ               удалить
     POST /ТАБЛИЦА/КЛЮЧ/incr            +1, ответ — новое число
     GET  /ТАБЛИЦА                      всё как JSON
     GET  /ТАБЛИЦА?prefix=user:         только эти ключи
   Данные — /var/kvdb/ТАБЛИЦА.db (строки «ключ<TAB>значение»;
   запись — сначала во временный файл, потом замена: не бьётся).
   ============================================================ */
#include "srv.h"

#define DIR "/var/kvdb"
#define PORT 8900
#define MAXF 200000
static char db[MAXF], nb[MAXF + 4200];
static int dbn;
static char cur[40];

static int name_ok(const char *s) { if (!*s || slen(s) > 32) return 0; for (; *s; s++) if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-')) return 0; return 1; }
static int load(const char *t)
{
    char p[64]; fmt(p, sizeof p, DIR "/%s.db", t);
    dbn = read_file(p, db, MAXF - 1);
    if (dbn < 0) dbn = 0;
    db[dbn] = 0;
    scpy(cur, t, sizeof cur);
    return 1;
}
static int save(void)
{
    char p[64], tmp[64];
    fmt(p, sizeof p, DIR "/%s.db", cur); fmt(tmp, sizeof tmp, DIR "/%s.new", cur);
    if (write_file(tmp, db, dbn) < 0) return 0;
    f_unlink(p);
    return f_rename(tmp, p);
}
/* найти строку ключа: начало строки или -1 */
static int find(const char *k, int *vstart, int *end)
{
    int kl = slen(k);
    for (int i = 0; i < dbn; ) {
        int e = i; while (e < dbn && db[e] != '\n') e++;
        if (e - i > kl && !memcmp(db + i, k, kl) && db[i + kl] == '\t') { *vstart = i + kl + 1; *end = e; return i; }
        i = e + 1;
    }
    return -1;
}
static int get(const char *k, char *v, int max)
{
    int vs, e, at = find(k, &vs, &e);
    if (at < 0) return -1;
    int l = e - vs; if (l > max - 1) l = max - 1;
    memcpy(v, db + vs, l); v[l] = 0;
    return l;
}
static void del_line(int at, int e) { int to = e < dbn ? e + 1 : e; memmove(db + at, db + to, dbn - to); dbn -= to - at; db[dbn] = 0; }
static int set(const char *k, const char *v, int vl)
{
    for (int i = 0; i < vl; i++) if (v[i] == '\n' || v[i] == '\t') return 0;   /* в значении нельзя: строка — запись */
    int vs, e, at = find(k, &vs, &e);
    if (at >= 0) del_line(at, e);
    int kl = slen(k);
    if (dbn + kl + vl + 2 >= MAXF) return 0;
    memcpy(db + dbn, k, kl); dbn += kl; db[dbn++] = '\t';
    memcpy(db + dbn, v, vl); dbn += vl; db[dbn++] = '\n'; db[dbn] = 0;
    return 1;
}
static int key_ok(const char *k) { if (!*k || slen(k) > 200) return 0; for (; *k; k++) if (*k == '\t' || *k == '\n' || *k == '\r') return 0; return 1; }
static int json_s(char *o, int max, const char *s, int l)   /* строка JSON */
{
    int n = 0;
    if (n < max) o[n++] = '"';
    for (int i = 0; i < l && n < max - 7; i++) {
        char c = s[i];
        if (c == '"' || c == '\\') { o[n++] = '\\'; o[n++] = c; }
        else if ((u8)c < 32) n += fmt(o + n, 8, "\\u%04x", (u8)c);
        else o[n++] = c;
    }
    if (n < max) o[n++] = '"';
    return n;
}
static int dump(char *o, int max, const char *prefix)
{
    int n = 0, pl = prefix ? slen(prefix) : 0, first = 1;
    o[n++] = '{';
    for (int i = 0; i < dbn; ) {
        int e = i; while (e < dbn && db[e] != '\n') e++;
        int t = i; while (t < e && db[t] != '\t') t++;
        if (t < e && (!pl || (t - i >= pl && !memcmp(db + i, prefix, pl))) && n < max - 400) {
            if (!first) o[n++] = ',';
            first = 0;
            n += json_s(o + n, max - n, db + i, t - i);
            o[n++] = ':';
            n += json_s(o + n, max - n, db + t + 1, e - t - 1);
        }
        i = e + 1;
    }
    o[n++] = '}'; o[n++] = '\n'; o[n] = 0;
    return n;
}
static long incr(const char *k)
{
    char v[24]; long x = 0;
    if (get(k, v, sizeof v) > 0) { int neg = v[0] == '-'; for (const char *p = v + neg; *p >= '0' && *p <= '9'; p++) x = x * 10 + *p - '0'; if (neg) x = -x; }
    x++;
    int l = fmt(v, sizeof v, "%d", (int)x);
    set(k, v, l);
    return x;
}

static void serve(void)
{
    static char req[8192];
    char method[8], path[300], who[32];
    status_draw("kvdb", T("База данных: порт 8900 (вход — имя и пароль администратора)", "Database: port 8900 (sign in as the administrator)"));
    for (;;) {
        if (!in_bg() && want_stop()) return;
        if (!sys(SYS_NET, 1, PORT, 1000)) continue;
        int body = 0;
        int n = recv_head(req, sizeof req - 1, &body, 5000);
        if (n <= 0) { sys(SYS_NET, 4, 0, 0); continue; }
        int want = hnum(header(req, "Content-Length"));
        if (want > (int)sizeof req - 1 - body) want = sizeof req - 1 - body;
        n = recv_more(req, n, body + want, 5000);
        req_line(req, method, path, sizeof path);
        if (!basic_ok(req, who)) { need_login("kvdb"); sys(SYS_NET, 4, 0, 0); continue; }
        char t[40] = "", k[220] = "", op[12] = "";
        const char *p = path; if (*p == '/') p++;
        int i = 0; while (*p && *p != '/' && *p != '?' && i < 39) t[i++] = *p++; t[i] = 0;
        if (*p == '/') { p++; char raw[220]; i = 0; while (*p && *p != '?' && i < 219) raw[i++] = *p++; raw[i] = 0;
            int l = slen(raw); if (l > 5 && !sncmp(raw + l - 5, "/incr", 6)) { raw[l - 5] = 0; scpy(op, "incr", sizeof op); }
            url_decode(raw, k, sizeof k); }
        if (!t[0]) {                                     /* список таблиц */
            char l[3000]; int ln = f_list(DIR, l, sizeof l - 1); if (ln < 0) ln = 0; l[ln] = 0;
            char o[3200]; int on = 0; o[on++] = '[';
            for (char *q = l; *q; ) { char *e = q; while (*e && *e != '\n') e++; if (e - q > 3 && !sncmp(e - 3, ".db", 3)) { if (on > 1) o[on++] = ','; on += json_s(o + on, sizeof o - on, q, e - q - 3); } q = *e ? e + 1 : e; }
            o[on++] = ']'; o[on++] = '\n'; o[on] = 0;
            http_text(200, "OK", "application/json", o);
        } else if (!name_ok(t)) http_text(400, "Bad Request", "text/plain", "bad table name\n");
        else {
            load(t);
            if (!sncmp(method, "GET", 4) && !k[0]) {
                char pre[100] = ""; form(query(req), "prefix", pre, sizeof pre);
                int on = dump(nb, sizeof nb, pre[0] ? pre : 0);
                http_head(200, "OK", "application/json", on, 0); send_all(nb, on);
            } else if (!key_ok(k)) http_text(400, "Bad Request", "text/plain", "bad key\n");
            else if (!sncmp(method, "GET", 4)) {
                int l = get(k, nb, 64000);
                if (l < 0) http_text(404, "Not Found", "text/plain", "no such key\n");
                else { http_head(200, "OK", "text/plain; charset=utf-8", l, 0); send_all(nb, l); }
            } else if (!sncmp(method, "PUT", 4) || (!sncmp(method, "POST", 5) && !op[0])) {
                int vl = n - body; if (vl < 0) vl = 0;
                while (vl > 0 && (req[body + vl - 1] == '\n' || req[body + vl - 1] == '\r')) vl--;
                if (set(k, req + body, vl) && save()) http_text(200, "OK", "text/plain", "OK\n");
                else http_text(400, "Bad Request", "text/plain", "value too big or has a line break / tab\n");
            } else if (!sncmp(method, "POST", 5)) {
                char o[24]; fmt(o, sizeof o, "%d\n", (int)incr(k)); save();
                http_text(200, "OK", "text/plain", o);
            } else if (!sncmp(method, "DELETE", 7)) {
                int vs, e, at = find(k, &vs, &e);
                if (at < 0) http_text(404, "Not Found", "text/plain", "no such key\n");
                else { del_line(at, e); save(); http_text(200, "OK", "text/plain", "deleted\n"); }
            } else http_text(405, "Method Not Allowed", "text/plain", "GET PUT POST DELETE\n");
        }
        char m[120]; fmt(m, sizeof m, "%s %s %s", who, method, path); status_add(m);
        sys(SYS_NET, 4, 0, 0);
    }
}

int main(const char *args)
{
    char w[12], t[40], k[220];
    const char *p = next_word(args, w, sizeof w);
    p = next_word(p, t, sizeof t);
    p = next_word(p, k, sizeof k);
    while (*p == ' ') p++;
    if (f_stat(DIR, 0) != 2) f_mkdir(DIR);
    if (!w[0]) { serve(); return 0; }
    if (!sncmp(w, "tables", 7)) { char l[3000]; int n = f_list(DIR, l, sizeof l - 1); if (n < 0) n = 0; l[n] = 0; for (char *q = l; *q; ) { char *e = q; while (*e && *e != '\n') e++; if (e - q > 3 && !sncmp(e - 3, ".db", 3)) { *(e - 3) = 0; puts(q); puts("\n"); } q = *e ? e + 1 : e; } return 0; }
    if (!name_ok(t)) { puts(T("kvdb set|get|del|list|incr|dump ТАБЛИЦА [КЛЮЧ] [ЗНАЧЕНИЕ], kvdb tables, kvdb (служба, порт 8900)\n", "kvdb set|get|del|list|incr|dump TABLE [KEY] [VALUE], kvdb tables, kvdb (service, port 8900)\n")); return 1; }
    load(t);
    if (!sncmp(w, "dump", 5)) { dump(nb, sizeof nb, 0); puts(nb); return 0; }
    if (!sncmp(w, "list", 5)) {
        int pl = slen(k);
        for (int i = 0; i < dbn; ) { int e = i; while (e < dbn && db[e] != '\n') e++; int tt = i; while (tt < e && db[tt] != '\t') tt++;
            if (!pl || (tt - i >= pl && !memcmp(db + i, k, pl))) { char c = db[tt]; db[tt] = 0; puts(db + i); puts("\n"); db[tt] = c; }
            i = e + 1; }
        return 0;
    }
    if (!key_ok(k)) { puts(T("Нужен ключ.\n", "A key is needed.\n")); return 1; }
    if (!sncmp(w, "get", 4)) { char v[4000]; if (get(k, v, sizeof v) < 0) { puts(T("(нет)\n", "(none)\n")); return 1; } puts(v); puts("\n"); return 0; }
    if (!sncmp(w, "set", 4)) { if (!set(k, p, slen(p)) || !save()) { puts(T("Не записалось.\n", "Not saved.\n")); return 1; } puts("OK\n"); return 0; }
    if (!sncmp(w, "incr", 5)) { char o[24]; fmt(o, sizeof o, "%d\n", (int)incr(k)); save(); puts(o); return 0; }
    if (!sncmp(w, "del", 4)) { int vs, e, at = find(k, &vs, &e); if (at < 0) { puts(T("(нет)\n", "(none)\n")); return 1; } del_line(at, e); save(); puts(T("Удалено.\n", "Deleted.\n")); return 0; }
    puts(T("Не знаю такой команды.\n", "Unknown command.\n"));
    return 1;
}
