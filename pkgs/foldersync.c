/* ruinst: 1.0 | foldersync: keep two folders the same both ways (like Syncthing / Unison) - USB stick, second disk, shared folder */
/* rxz */
/* ============================================================
   foldersync — (4.3) две папки — одинаковые, в обе стороны
   (как Syncthing или Unison): флешка, второй диск, общая папка Mac.

     foldersync ПАПКА1 ПАПКА2           один раз
     foldersync ПАПКА1 ПАПКА2 --watch   и дальше каждую минуту (Esc — стоп)
     foldersync ПАПКА1 ПАПКА2 --dry     только показать, что сделал бы

   Как решает: помнит, какими файлы были в прошлый раз
   (ПАПКА1/.foldersync — путь и «отпечаток» содержимого).
     поменяли с одной стороны   -> копирует на другую;
     поменяли с обеих           -> побеждает ПАПКА1, а другой вариант
                                   сохраняется рядом: ИМЯ.conflict;
     удалили с одной стороны    -> удаляет и с другой;
     новый файл                 -> копирует.
   ============================================================ */
#include "srv.h"

#define MAXF 3000
struct fe { char rel[120]; u32 ha, hb, st; u8 ina, inb, ins; };
static struct fe fl[MAXF];
static int nf;
static char A[120], B[120];
static u8 buf[65536];
static int dry, n_copy, n_del, n_conf;

static u32 fhash(const char *path, int *ok)          /* FNV-1a по содержимому и размеру */
{
    int fd = f_open(path); *ok = fd >= 0;
    if (fd < 0) return 0;
    u32 h = 2166136261u, total = 0;
    for (;;) { int r = f_read(fd, buf, sizeof buf); if (r <= 0) break; for (int i = 0; i < r; i++) { h ^= buf[i]; h *= 16777619u; } total += r; }
    f_close(fd);
    h ^= total; h *= 16777619u;
    return h ? h : 1;
}
static struct fe *get(const char *rel)
{
    for (int i = 0; i < nf; i++) if (!sncmp(fl[i].rel, rel, 120)) return &fl[i];
    if (nf >= MAXF) return 0;
    struct fe *e = &fl[nf++]; memset(e, 0, sizeof *e); scpy(e->rel, rel, sizeof e->rel);
    return e;
}
static void walk(const char *root, const char *rel, int side, int depth)
{
    if (depth > 8) return;
    char dir[256]; fmt(dir, sizeof dir, "%s%s%s", root, rel[0] ? "/" : "", rel);
    static char l[8][4000];
    int n = f_list(dir, l[depth], sizeof l[0] - 1);
    if (n < 0) return;
    l[depth][n] = 0;
    for (char *p = l[depth]; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char nm[64]; int k = e - p; if (k > 63) k = 63; memcpy(nm, p, k); nm[k] = 0;
        p = *e ? e + 1 : e;
        if (!k || nm[0] == '.' || ends(nm, ".conflict")) continue;
        char r2[120];
        if (nm[k - 1] == '/') { nm[k - 1] = 0; fmt(r2, sizeof r2, "%s%s%s", rel, rel[0] ? "/" : "", nm); walk(root, r2, side, depth + 1); continue; }
        fmt(r2, sizeof r2, "%s%s%s", rel, rel[0] ? "/" : "", nm);
        struct fe *f = get(r2); if (!f) continue;
        char full[256]; fmt(full, sizeof full, "%s/%s", root, r2);
        int ok; u32 h = fhash(full, &ok);
        if (!ok) continue;
        if (side) { f->inb = 1; f->hb = h; } else { f->ina = 1; f->ha = h; }
    }
}
static void mkdirs(const char *path)                 /* папки на пути к файлу */
{
    char p[256]; scpy(p, path, sizeof p);
    for (int i = 1; p[i]; i++) if (p[i] == '/') { p[i] = 0; u32 z; if (f_stat(p, &z) != 2) f_mkdir(p); p[i] = '/'; }
}
static int copy(const char *from, const char *to)
{
    if (dry) return 1;
    mkdirs(to);
    int fd = f_open(from); if (fd < 0) return 0;
    int first = 1, ok = 1;
    for (;;) {
        int r = f_read(fd, buf, sizeof buf);
        if (r < 0) { ok = 0; break; }
        if (first) { if (write_file(to, buf, r > 0 ? r : 0) < 0) { ok = 0; break; } first = 0; }
        else if (r > 0 && !file_append(to, buf, r, 0)) { ok = 0; break; }
        if (r < (int)sizeof buf) break;
    }
    f_close(fd);
    return ok;
}
static void say(const char *what, const char *rel) { if (in_bg()) return; char o[200]; fmt(o, sizeof o, "  %-8s %s\n", what, rel); puts(o); }
static void state_load(void)
{
    char sp[140]; fmt(sp, sizeof sp, "%s/.foldersync", A);
    static char sb[300000];
    int n = read_file(sp, sb, sizeof sb - 1); if (n <= 0) return; sb[n] = 0;
    for (char *p = sb; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char *t = p; while (t < e && *t != '\t') t++;
        if (t < e && t - p < 120) {
            char rel[120]; memcpy(rel, p, t - p); rel[t - p] = 0;
            u32 h = 0; for (char *q = t + 1; q < e; q++) h = h * 16 + hexv(*q);
            struct fe *f = get(rel); if (f) { f->ins = 1; f->st = h; }
        }
        p = *e ? e + 1 : e;
    }
}
static void state_save(void)
{
    if (dry) return;
    static char sb[300000]; int n = 0;
    for (int i = 0; i < nf; i++) if (fl[i].ina && fl[i].inb && fl[i].ha == fl[i].hb && n < (int)sizeof sb - 140)
        n += fmt(sb + n, 140, "%s\t%x\n", fl[i].rel, fl[i].ha);
    char sp[140]; fmt(sp, sizeof sp, "%s/.foldersync", A);
    write_file(sp, sb, n);
}
static int sync_once(void)
{
    nf = 0; n_copy = n_del = n_conf = 0;
    state_load();
    walk(A, "", 0, 0); walk(B, "", 1, 0);
    for (int i = 0; i < nf; i++) {
        struct fe *f = &fl[i];
        char pa[256], pb[256]; fmt(pa, sizeof pa, "%s/%s", A, f->rel); fmt(pb, sizeof pb, "%s/%s", B, f->rel);
        if (f->ina && f->inb) {
            if (f->ha == f->hb) continue;
            if (f->ins && f->st == f->ha) { if (copy(pb, pa)) { f->ha = f->hb; n_copy++; say("<-", f->rel); } }
            else if (f->ins && f->st == f->hb) { if (copy(pa, pb)) { f->hb = f->ha; n_copy++; say("->", f->rel); } }
            else {                                       /* поменяли с обеих сторон */
                char pc[270]; fmt(pc, sizeof pc, "%s.conflict", pb);
                copy(pb, pc);
                if (copy(pa, pb)) { f->hb = f->ha; n_conf++; say("conflict", f->rel); }
            }
        } else if (f->ina) {
            if (f->ins && f->st == f->ha) { if (!dry) f_unlink(pa); f->ina = 0; n_del++; say("deleted", f->rel); }   /* удалили во второй */
            else if (copy(pa, pb)) { f->inb = 1; f->hb = f->ha; n_copy++; say("->", f->rel); }
        } else if (f->inb) {
            if (f->ins && f->st == f->hb) { if (!dry) f_unlink(pb); f->inb = 0; n_del++; say("deleted", f->rel); }
            else if (copy(pb, pa)) { f->ina = 1; f->ha = f->hb; n_copy++; say("<-", f->rel); }
        }
    }
    state_save();
    return n_copy + n_del + n_conf;
}
static const char *word(const char *p, char *w, int max)
{
    while (*p == ' ') p++;
    int i = 0; while (*p && *p != ' ' && i < max - 1) w[i++] = *p++;
    w[i] = 0; return p;
}

int main(const char *args)
{
    bss_clear();
    char w[120]; int watch = 0;
    const char *p = args;
    A[0] = B[0] = 0;
    for (;;) {
        p = word(p, w, sizeof w); if (!w[0]) break;
        if (!sncmp(w, "--watch", 8)) watch = 1;
        else if (!sncmp(w, "--dry", 6)) dry = 1;
        else if (!A[0]) scpy(A, w, sizeof A); else scpy(B, w, sizeof B);
    }
    int la = slen(A), lb = slen(B);
    while (la > 1 && A[la - 1] == '/') A[--la] = 0;
    while (lb > 1 && B[lb - 1] == '/') B[--lb] = 0;
    u32 z;
    if (!A[0] || !B[0]) { puts(T("foldersync ПАПКА1 ПАПКА2 [--watch] [--dry]\n", "foldersync FOLDER1 FOLDER2 [--watch] [--dry]\n")); return 1; }
    if (f_stat(A, &z) != 2) { puts(T("Нет первой папки.\n", "The first folder does not exist.\n")); return 1; }
    if (f_stat(B, &z) != 2) { if (dry || !f_mkdir(B)) { if (f_stat(B, &z) != 2) { puts(T("Нет второй папки.\n", "The second folder does not exist.\n")); return 1; } } }
    if (!sncmp(A, B, 120) || (!sncmp(A, B, la) && B[la] == '/') || (!sncmp(B, A, lb) && A[lb] == '/')) { puts(T("Папки не должны быть одна внутри другой.\n", "One folder must not be inside the other.\n")); return 1; }
    for (;;) {
        sync_once();
        char o[160]; fmt(o, sizeof o, T("%s%d файлов, скопировано %d, удалено %d, конфликтов %d\n", "%s%d files, copied %d, deleted %d, conflicts %d\n"), dry ? "(--dry) " : "", nf, n_copy, n_del, n_conf);
        if (!in_bg()) puts(o);
        if (!watch) break;
        for (int i = 0; i < 60; i++) { sleep_ms(1000); if (!in_bg() && want_stop()) return 0; }
    }
    return 0;
}
