/* ============================================================
   git.c — простой git для Runix (с 3.1, в модуле).

     git clone https://github.com/ИМЯ/РЕПО [ПАПКА] [-b ВЕТКА]
     git pull [ПАПКА]          скачать свежую версию поверх
     git status [ПАПКА]        откуда папка и какая ветка

   Это не настоящий git: история коммитов не скачивается. GitHub
   (и Codeberg, GitLab) отдают снимок репозитория одним zip-файлом —
   его и берём, распаковываем, а адрес запоминаем в файле .gitsource.
   Так нужно в 1000 раз меньше кода, а для "взять исходники и
   собрать" этого хватает.
   ============================================================ */
#include "runix.h"
#include "box/box.h"

int web_fetch_big(const char *u, u8 **data);

#define ZIP_MAX  0xA00000                   /* zip — до 10 МБ (в памяти загрузок, 12 МБ) */
#define OUT      ((u8 *)0x1600000)          /* распакованный файл — до 5.75 МБ (22..27.75 МБ; (4.7) дальше — память коробки) */
#define OUT_MAX  0x5C0000

static int strstr_c(const char *s, const char *w) { int l = strlen(w); for (; *s; s++) if (!memcmp(s, w, l)) return 1; return 0; }
static char last_err[48];
static u32 r16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 r32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

/* "https://github.com/a/b(.git)" -> адрес zip-снимка ветки */
static int zip_url(const char *url, const char *branch, char *out)
{
    char u[200];
    int l = strlen(url);
    if (l > 190) return 0;
    memcpy(u, url, l + 1);
    if (l > 4 && !strcmp(u + l - 4, ".git")) u[l -= 4] = 0;
    while (l && u[l - 1] == '/') u[--l] = 0;
    const char *b = branch && branch[0] ? branch : "HEAD";
    if (strstr_c(u, "github.com/")) ksprintf(out, "%s/archive/%s%s.zip", u, branch && branch[0] ? "refs/heads/" : "", b);
    else if (strstr_c(u, "codeberg.org/")) ksprintf(out, "%s/archive/%s.zip", u, branch && branch[0] ? b : "main");
    else if (strstr_c(u, "gitlab.com/")) { const char *n = u + l; while (n > u && n[-1] != '/') n--; ksprintf(out, "%s/-/archive/%s/%s-%s.zip", u, branch && branch[0] ? b : "main", n, branch && branch[0] ? b : "main"); }
    else return 0;
    return 1;
}

static void mkdirs(const char *dir, const char *rel)      /* создать папки по пути rel (без последней части) */
{
    char p[FS_PATH_MAX];
    int dl = strlen(dir);
    memcpy(p, dir, dl);
    for (int i = 0; rel[i]; i++)
        if (rel[i] == '/') {
            if (dl + i + 2 >= FS_PATH_MAX) return;
            p[dl] = '/'; memcpy(p + dl + 1, rel, i); p[dl + 1 + i] = 0;
            u32 sz;
            if (fs_stat(p, &sz) != 2) fs_mkdir(p);
        }
}

/* распаковать zip в dir, убрав первую папку ("repo-main/"). Сколько файлов; -1 — не zip */
static int unpack(const u8 *z, int zl, const char *dir, int *skipped)
{
    int e = zl - 22;
    while (e >= 0 && r32(z + e) != 0x06054b50) e--;
    if (e < 0) return -1;
    u32 cnt = r16(z + e + 10), off = r32(z + e + 16), files = 0;
    *skipped = 0;
    for (u32 i = 0; i < cnt && zl >= 46 && off <= (u32)zl - 46; i++) {
        const u8 *c = z + off;
        if (r32(c) != 0x02014b50) break;
        u32 meth = r16(c + 10), csz = r32(c + 20), usz = r32(c + 24), fl = r16(c + 28), xl = r16(c + 30), cl = r16(c + 32), lo = r32(c + 42);
        char name[256];
        int nl = fl < 255 ? fl : 255;
        memcpy(name, c + 46, nl); name[nl] = 0;
        off += 46 + fl + xl + cl;
        const char *rel = name;                             /* без первой папки */
        while (*rel && *rel != '/') rel++;
        if (*rel == '/') rel++;
        if (!*rel || rel[strlen(rel) - 1] == '/') { if (*rel) mkdirs(dir, rel); continue; }   /* папка */
        if (lo > (u32)zl - 30) break;                        /* (4.7) суммы переполнялись */
        const u8 *l = z + lo, *d = l + 30 + r16(l + 26) + r16(l + 28);
        if (d > z + zl || csz > (u32)(z + zl - d) || csz > OUT_MAX || usz > OUT_MAX) { (*skipped)++; continue; }
        int n;
        if (meth == 0) { memcpy(OUT, d, csz); n = csz; }
        else if (meth == 8) n = usz ? box_inflate(d, csz, OUT, OUT_MAX) : 0;
        else { (*skipped)++; continue; }
        if (n < 0 || (u32)n != usz) { (*skipped)++; continue; }
        mkdirs(dir, rel);
        char p[FS_PATH_MAX];
        if (strlen(dir) + strlen(rel) + 2 >= FS_PATH_MAX) { (*skipped)++; continue; }
        ksprintf(p, "%s/%s", dir, rel);
        if (fs_write_file(p, OUT, n)) files++;
        else { (*skipped)++; ksprintf(last_err, "%s", fs_error()); fs_remove(p); }   /* не записался — не оставлять пустой */
    }
    return files;
}

static void abs_dir(const char *d, char *out)
{
    if (d[0] == '/') ksprintf(out, "%s", d);
    else ksprintf(out, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", d);
}

static int fetch_unpack(const char *url, const char *branch, const char *dir)
{
    char zu[300];
    if (!zip_url(url, branch, zu)) { kprintf("git: only github.com, codeberg.org and gitlab.com addresses.\n"); return 0; }
    kprintf("Downloading %s ...\n", zu);
    u8 *z;
    int n = web_fetch_big(zu, &z);
    if (n <= 0) { kprintf("git: download failed (no network, wrong name or branch?)\n"); return 0; }
    if (n > ZIP_MAX) { kprintf("git: the repository is too big for Runix (%d KB, up to %d KB).\n", n / 1024, ZIP_MAX / 1024); return 0; }
    u32 sz;
    if (fs_stat(dir, &sz) != 2 && !fs_mkdir(dir)) { kprintf("git: can not create %s: %s\n", dir, fs_error()); return 0; }
    int skipped;
    last_err[0] = 0;
    int files = unpack(z, n, dir, &skipped);
    if (files < 0) { kprintf("git: the answer is not a zip archive.\n"); return 0; }
    char src[FS_PATH_MAX + 16], info[400];
    ksprintf(src, "%s/.gitsource", dir);
    ksprintf(info, "%s\n%s\n", url, branch && branch[0] ? branch : "");
    fs_write_file(src, info, strlen(info));
    kprintf("%d files in %s", files, dir);
    if (skipped) kprintf(" (%d not written: %s)", skipped, last_err[0] ? last_err : "too big");
    kprintf("\n");
    if (skipped && last_err[0]) kprintf("Not enough room? Clone into /data, /usb or /mac: git clone URL /data/NAME\n");
    return 1;
}

static int read_source(const char *dir, char *url, char *branch)
{
    char p[FS_PATH_MAX + 16], b[400];
    ksprintf(p, "%s/.gitsource", dir);
    int n = fs_read_file(p, b, sizeof(b) - 1);
    if (n <= 0) return 0;
    b[n] = 0;
    int i = 0, k = 0;
    while (b[i] && b[i] != '\n' && k < 199) url[k++] = b[i++];
    url[k] = 0;
    if (b[i]) i++;
    k = 0;
    while (b[i] && b[i] != '\n' && k < 63) branch[k++] = b[i++];
    branch[k] = 0;
    return url[0] != 0;
}

void cmd_git(char *arg)
{
    char *w[6]; int n = 0;
    for (char *p = arg; *p && n < 6; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        w[n++] = p;
        while (*p && *p != ' ') p++;
    }
    char dir[FS_PATH_MAX], url[200], branch[64] = "";
    if (n >= 2 && !strcmp(w[0], "clone")) {
        const char *d = 0;
        for (int i = 2; i < n; i++) {
            if (!strcmp(w[i], "-b") && i + 1 < n) { ksprintf(branch, "%s", w[++i]); continue; }
            d = w[i];
        }
        if (!d) {                                           /* папка — имя репозитория */
            static char nm[64];
            const char *e = w[1] + strlen(w[1]);
            while (e > w[1] && e[-1] == '/') e--;
            const char *s = e; while (s > w[1] && s[-1] != '/') s--;
            int l = e - s; if (l > 4 && !memcmp(e - 4, ".git", 4)) l -= 4; if (l > 47) l = 47;
            memcpy(nm, s, l); nm[l] = 0;
            d = nm;
        }
        abs_dir(d, dir);
        fetch_unpack(w[1], branch, dir);
        return;
    }
    if (n >= 1 && (!strcmp(w[0], "pull") || !strcmp(w[0], "status"))) {
        abs_dir(n >= 2 ? w[1] : ".", dir);
        if (n < 2) ksprintf(dir, "%s", fs_cwd());
        if (!read_source(dir, url, branch)) { kprintf("git: %s is not a folder made by git clone.\n", dir); return; }
        if (w[0][0] == 's') { kprintf("%s\n  from %s, branch %s\n  (Runix git keeps a snapshot, without history)\n", dir, url, branch[0] ? branch : "default"); return; }
        fetch_unpack(url, branch, dir);
        return;
    }
    kprintf("Usage:\n  git clone https://github.com/NAME/REPO [FOLDER] [-b BRANCH]\n"
            "  git pull [FOLDER]     get the newest version\n"
            "  git status [FOLDER]   where the folder came from\n"
            "Runix git downloads a snapshot of the files (no history).\n");
}
