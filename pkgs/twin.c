/* ruinst: 1.2 | Disk twin: keeps a copy of all your files on a second disk, updated every few minutes */
/* rxz */
/* ============================================================
   twin — (4.3) второй диск — копия первого. Пакет Магазина.

     twin to /usb            куда копировать: флешка / второй диск
                             (/usb, /sd, /data, /mac)
     twin every МИНУТ        как часто сверять (сначала 10)
     twin                    работать (для сервера — службой:
                             server service add twin)
     twin now                сверить и скопировать сейчас
     twin restore            вернуть всё со второго диска

   Что копирует: /home, /www, /etc, /var (кроме журналов) и /data
   (если копия не на нём). Новые и изменившиеся файлы — сразу;
   удалённые на первом диске — удаляет и во втором (но не раньше
   чем через сутки: вдруг удалили по ошибке).
   Это «зеркало» на уровне файлов: если первый диск умрёт, всё,
   что успело скопироваться, лежит на втором (в папке runix-twin).
   Настройки — /var/twin.conf.
   ============================================================ */
#include "srv.h"

#define BUF ((u8 *)0x500000)
#define BUFSZ 0x200000
#define BUF2 ((u8 *)0x700000)                /* 256 КБ: сверка маленьких файлов */
static char dst[80];
static int every = 10;
static u32 copied, same, removed, failed;

static void conf_load(void)
{
    char c[200]; int n = read_file("/var/twin.conf", c, sizeof c - 1);
    if (n <= 0) return;
    c[n] = 0;
    for (int i = 0; i < n; i++) if (c[i] == '\n' || c[i] == '\r') c[i] = ' ';
    char w[20]; const char *p = next_word(c, dst, sizeof dst); next_word(p, w, sizeof w);
    if (hnum(w) > 0) every = hnum(w);
    if (!sncmp(dst, "-", 2)) dst[0] = 0;
}
static void conf_save(void) { char c[200]; write_file("/var/twin.conf", c, fmt(c, sizeof c, "%s %d\n", dst[0] ? dst : "-", every)); }
static int big_fs(const char *p) { return !sncmp(p, "/data", 5) || !sncmp(p, "/usb", 4) || !sncmp(p, "/sd", 3) || !sncmp(p, "/mac", 4); }

static int copy_file(const char *a, const char *b, u32 size)
{
    if (!big_fs(b)) { if (size > BUFSZ) return 0; int n = read_file(a, BUF, BUFSZ); return n >= 0 && (write_file(b, BUF, n) > 0 || n == 0); }
    int fd = f_open(a);
    if (fd < 0) return 0;
    u32 off = 0; int ok = 1;
    if (!size) ok = write_file(b, "", 0) >= 0;
    while (off < size) {
        int want = size - off > BUFSZ ? BUFSZ : (int)(size - off);
        int got = f_read(fd, BUF, want);
        if (got <= 0) { ok = 0; break; }
        if (!file_append(b, BUF, got, off == 0)) { ok = 0; break; }
        off += got;
    }
    f_close(fd);
    return ok;
}
static int same_file(const char *a, const char *b, u32 sa)
{
    u32 sb;
    if (f_stat(b, &sb) != 1 || sb != sa) return 0;
    if (sa > 0x40000) return 1;                       /* большие — по размеру (сверять каждый раз дорого) */
    int n1 = read_file(a, BUF, 0x40000), n2 = read_file(b, BUF2, 0x40000);
    if (n1 != n2 || n1 < 0) return 0;
    for (int i = 0; i < n1; i++) if (BUF[i] != BUF2[i]) return 0;
    return 1;
}
static void sync_dir(const char *src, const char *to, int depth)
{
    if (depth > 10) return;
    u32 z;
    if (f_stat(to, &z) != 2) f_mkdir(to);
    static char lst[11][4000];
    char *l = lst[depth];
    int n = f_list(src, l, 3999); if (n < 0) n = 0; l[n] = 0;
    for (char *q = l; *q; ) {
        char *e = q; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        int d = e > q && e[-1] == '/';
        if (d) e[-1] = 0;
        char a[400], b[400];
        fmt(a, sizeof a, "%s/%s", src, q); fmt(b, sizeof b, "%s/%s", to, q);
        int skip = !sncmp(a, dst, slen(dst)) || ends(a, ".log") || !sncmp(a, "/etc/shadow", 12);   /* пароли программам не читать */
        if (!skip) {
            if (d) sync_dir(a, b, depth + 1);
            else { u32 sz; if (f_stat(a, &sz) == 1) { if (same_file(a, b, sz)) same++; else if (copy_file(a, b, sz)) copied++; else failed++; } }
        }
        if (d) e[-1] = '/';
        *e = c; q = *e ? e + 1 : e;
    }
}
/* удалённые на первом диске: удалить и во втором, если пропали больше суток назад (/var/twin.gone: "ВРЕМЯ ПУТЬ") */
static char gone[6000];
static void prune(const char *src, const char *to, int depth)
{
    if (depth > 10) return;
    static char lst[11][4000];
    char *l = lst[depth];
    int n = f_list(to, l, 3999); if (n < 0) n = 0; l[n] = 0;
    for (char *q = l; *q; ) {
        char *e = q; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        int d = e > q && e[-1] == '/';
        if (d) e[-1] = 0;
        char a[400], b[400]; u32 z;
        fmt(a, sizeof a, "%s/%s", src, q); fmt(b, sizeof b, "%s/%s", to, q);
        if (d) prune(a, b, depth + 1);
        else if (!f_stat(a, &z)) {
            u32 now = now_unix(), when = 0; int found = 0;
            for (char *g = gone; *g; ) { char *ge = g; while (*ge && *ge != '\n') ge++; char t[20]; const char *r = next_word(g, t, sizeof t); while (*r == ' ') r++;
                if (ge - r == slen(b) && !sncmp(r, b, ge - r)) { when = (u32)hnum(t); found = 1; break; } g = *ge ? ge + 1 : ge; }
            if (!found) { int gl = slen(gone); if (gl < (int)sizeof gone - 450) fmt(gone + gl, 450, "%u %s\n", now, b); }
            else if (now - when > 86400) { f_unlink(b); removed++; }
        }
        if (d) e[-1] = '/';
        *e = c; q = *e ? e + 1 : e;
    }
}
static const char *roots[] = { "/home", "/www", "/etc", "/var", "/data", 0 };
static void run_once(void)
{
    char m[200], to[200];
    u32 z;
    if (!dst[0]) { status_add(T("не задано куда: twin to /usb", "no target: twin to /usb")); return; }
    char top[100]; scpy(top, dst, sizeof top); { char *s2 = top + 1; while (*s2 && *s2 != '/') s2++; *s2 = 0; }
    if (f_stat(top, &z) != 2) { fmt(m, sizeof m, "%s %s", T("второго диска нет:", "the second disk is missing:"), top); status_add(m); return; }
    copied = same = removed = failed = 0;
    fmt(to, sizeof to, "%s/runix-twin", dst);
    if (f_stat(to, &z) != 2) f_mkdir(to);
    int gn = read_file("/var/twin.gone", gone, sizeof gone - 1); if (gn < 0) gn = 0; gone[gn] = 0;
    for (int i = 0; roots[i]; i++) {
        if (!sncmp(dst, roots[i], slen(roots[i]))) continue;
        if (f_stat(roots[i], &z) != 2) continue;
        char t[300]; fmt(t, sizeof t, "%s%s", to, roots[i]);
        sync_dir(roots[i], t, 0);
        prune(roots[i], t, 0);
    }
    write_file("/var/twin.gone", gone, slen(gone));
    fmt(m, sizeof m, "%s %u, %s %u, %s %u%s", T("скопировано", "copied"), copied, T("без изменений", "unchanged"), same, T("удалено", "removed"), removed,
        failed ? T(", ОШИБКИ!", ", ERRORS!") : "");
    status_add(m);
}
static void restore_all(void)
{
    char from[200], m[200]; u32 z;
    fmt(from, sizeof from, "%s/runix-twin", dst);
    if (f_stat(from, &z) != 2) { puts(T("Копии нет.\n", "No copy found.\n")); return; }
    copied = same = failed = 0;
    for (int i = 0; roots[i]; i++) {
        char t[300]; fmt(t, sizeof t, "%s%s", from, roots[i]);
        if (f_stat(t, &z) == 2) sync_dir(t, roots[i], 0);
    }
    fmt(m, sizeof m, "%s %u, %s %u, %s %u\n", T("Вернул файлов:", "Restored files:"), copied, T("и так совпадали:", "already the same:"), same, T("не вышло:", "failed:"), failed);
    puts(m);
}

int main(const char *args)
{
    char w[20], a[80];
    conf_load();
    const char *p = next_word(args, w, sizeof w);
    if (!sncmp(w, "to", 3)) {
        next_word(p, a, sizeof a);
        if (a[0] != '/') { puts(T("Так: twin to /usb\n", "Usage: twin to /usb\n")); return 1; }
        scpy(dst, a, sizeof dst); conf_save();
        puts(T("Сохранил. Сделать копию сейчас: twin now\n", "Saved. Copy now: twin now\n"));
        return 0;
    }
    if (!sncmp(w, "every", 6)) { next_word(p, a, sizeof a); if (hnum(a) > 0) every = hnum(a); conf_save(); puts(T("Готово.\n", "Done.\n")); return 0; }
    if (!sncmp(w, "restore", 8)) { restore_all(); return 0; }
    char info[200];
    fmt(info, sizeof info, "%s %s/runix-twin   %s %d %s", T("Копия:", "Copy:"), dst[0] ? dst : "?", T("каждые", "every"), every, T("мин", "min"));
    if (!sncmp(w, "now", 4)) { run_once(); puts(nlines ? lines[nlines - 1] : ""); puts("\n"); return 0; }
    status_draw(T("Второй диск — копия первого", "Disk twin"), info);
    u32 last = 0;
    for (;;) {
        if (want_stop()) break;
        if (last && (u32)ticks() - last < (u32)every * 6000) { sleep_ms(500); continue; }
        last = (u32)ticks() | 1;
        run_once();
        status_draw(T("Второй диск — копия первого", "Disk twin"), info);
    }
    return 0;
}
