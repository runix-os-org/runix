/* ruinst: 1.0 | Snapshots: save the whole system with a name and roll back to it (like Timeshift) */
/* rxz */
/* ============================================================
   snapshot — (4.3) снимки системы: всё (файлы и настройки)
   сохранить под именем и потом откатиться к нему.

     snapshot create ИМЯ    снимок сейчас (например: before-update)
     snapshot list          все снимки
     snapshot restore ИМЯ   вернуть всё как было (спросит y/n)
     snapshot delete ИМЯ    удалить
     snapshot keep 5        хранить не больше 5 (старые — удаляются)

   Снимок — копия как у команды backup, но с именем и в своей папке
   /var/snapshots (обычные копии /backups сервер чистит сам).
   unattended перед обновлением делает снимок «before-update».
   ============================================================ */
#include "srv.h"

#define DIR "/var/snapshots"
static char out[3000], lst[3000];

static int run(const char *cmd)
{
    char c[120];
    fmt(c, sizeof c, "%s > /var/.snap_out", cmd);
    spawn(c);
    int n = read_file("/var/.snap_out", out, sizeof out - 1);
    if (n < 0) n = 0;
    out[n] = 0;
    f_unlink("/var/.snap_out");
    return n;
}
static int keep_n(void) { char b[8]; int n = read_file(DIR "/.keep", b, 7); if (n <= 0) return 10; b[n] = 0; int k = hnum(b); return k > 0 ? k : 10; }
static int list(int show)                          /* сколько снимков; самый старый — в out */
{
    int n = f_list(DIR, lst, sizeof lst - 1);
    if (n < 0) n = 0;
    lst[n] = 0;
    int cnt = 0; char oldest[64] = "";
    for (char *p = lst; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char nm[64]; int k = e - p; if (k > 63) k = 63; memcpy(nm, p, k); nm[k] = 0;
        if (k > 4 && ends(nm, ".pak")) {
            cnt++;
            char path[96]; u32 sz = 0; fmt(path, sizeof path, DIR "/%s", nm); f_stat(path, &sz);
            if (show) { char l[120]; nm[k - 4] = 0; fmt(l, sizeof l, "  %-40s %u KB\n", nm + 16, sz / 1024); puts(l); nm[k - 4] = '.'; }
            if (!oldest[0] || sncmp(nm, oldest, 64) < 0) scpy(oldest, nm, 64);
        }
        p = *e ? e + 1 : e;
    }
    scpy(out, oldest, sizeof out);
    return cnt;
}
static int find(const char *name, char *path)       /* файл снимка по имени */
{
    list(0);
    int l = slen(name);
    for (char *p = lst; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        if (e - p == 16 + l + 4 && !sncmp(p + 16, name, l) && !sncmp(p + 16 + l, ".pak", 4)) { int k = e - p; fmt(path, 96, DIR "/"); memcpy(path + slen(path), p, k); path[slen(DIR) + 1 + k] = 0; return 1; }
        p = *e ? e + 1 : e;
    }
    return 0;
}

int main(const char *args)
{
    char w[16], nm[40];
    const char *p = next_word(args, w, sizeof w);
    next_word(p, nm, sizeof nm);
    for (int i = 0; nm[i]; i++) if (!((nm[i] >= 'a' && nm[i] <= 'z') || (nm[i] >= 'A' && nm[i] <= 'Z') || (nm[i] >= '0' && nm[i] <= '9') || nm[i] == '-' || nm[i] == '_')) nm[i] = '-';
    if (f_stat(DIR, 0) != 2) f_mkdir(DIR);
    if (!sncmp(w, "create", 7)) {
        if (!nm[0]) scpy(nm, "manual", sizeof nm);
        char path[96];
        if (find(nm, path)) { puts(T("Снимок с таким именем уже есть.\n", "A snapshot with this name already exists.\n")); return 1; }
        puts(T("Делаю снимок всей системы...\n", "Taking a snapshot of the whole system...\n"));
        run("backup");
        char *s = out; while (*s && sncmp(s, "Saved ", 6)) s++;
        if (!*s) { puts(out); return 1; }
        char from[96]; int k = 0; s += 6; while (*s && *s != ':' && k < 95) from[k++] = *s++; from[k] = 0;
        const char *base = from; for (const char *q = from; *q; q++) if (*q == '/') base = q + 1;
        char stamp[20]; k = 0; while (base[k] && base[k] != '.' && k < 15) { stamp[k] = base[k]; k++; } while (k < 15) stamp[k++] = '0'; stamp[15] = 0;
        char to[96]; fmt(to, sizeof to, DIR "/%s-%s.pak", stamp, nm);
        if (!f_rename(from, to)) { puts(T("Не смог перенести копию в /var/snapshots.\n", "Could not move the copy to /var/snapshots.\n")); return 1; }
        char l[160]; fmt(l, sizeof l, T("Снимок «%s» готов. Откатиться: snapshot restore %s\n", "Snapshot \"%s\" saved. Roll back: snapshot restore %s\n"), nm, nm); puts(l);
        int kn = keep_n();
        while (list(0) > kn && out[0]) { char op[96]; fmt(op, sizeof op, DIR "/%s", out); f_unlink(op); }
        return 0;
    }
    if (!sncmp(w, "list", 5) || !w[0]) {
        if (!list(1)) puts(T("Снимков пока нет: snapshot create ИМЯ\n", "No snapshots yet: snapshot create NAME\n"));
        return 0;
    }
    if (!sncmp(w, "restore", 8) || !sncmp(w, "delete", 7)) {
        char path[96];
        if (!nm[0] || !find(nm, path)) { puts(T("Нет такого снимка (snapshot list).\n", "No such snapshot (snapshot list).\n")); return 1; }
        if (w[0] == 'd') { f_unlink(path); puts(T("Удалён.\n", "Deleted.\n")); return 0; }
        char c[120]; fmt(c, sizeof c, "restore %s", path); spawn(c);
        return 0;
    }
    if (!sncmp(w, "keep", 5)) {
        int k = hnum(nm); if (k < 1 || k > 99) { puts(T("Так: snapshot keep 5\n", "Usage: snapshot keep 5\n")); return 1; }
        char b[8]; int n = fmt(b, sizeof b, "%d", k); write_file(DIR "/.keep", b, n); puts(T("Сохранил.\n", "Saved.\n"));
        return 0;
    }
    puts(T("snapshot create|list|restore|delete ИМЯ, snapshot keep 5\n", "snapshot create|list|restore|delete NAME, snapshot keep 5\n"));
    return 1;
}
