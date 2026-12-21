/* ruinst: 1.1 | search: full-text search - find files by the words inside them (txt, html, md, csv, code, docs) */
/* rxz */
/* ============================================================
   search — (4.3) поиск по содержимому файлов (как Spotlight / поиск
   Windows): какие файлы содержат эти слова.

     search СЛОВА...                 в своей папке (/home/ИМЯ)
     search СЛОВА... --in ПАПКА      в другой папке (и вложенных)
     search СЛОВА... --all           везде, куда пускают права

   Ищет все слова сразу, большие и маленькие буквы — одинаково.
   Текстовые файлы: .txt .md .html .htm .css .js .rjs .c .h .py .sh
   .csv .json .xml .conf .log .ini .fb2 .svg и файлы без расширения.
   Русские слова находит и в Runix-кодировке, и в UTF-8.
   Лучшие (где слов больше) — сверху, с куском строки.
   ============================================================ */
#include "srv.h"

#define MAXW 6
#define MAXR 400
static char words[MAXW][64], wutf[MAXW][128];
static int nw;
static u8 data[2 * 1024 * 1024 + 1];
struct res { char path[150]; int score; char snip[90]; };
static struct res res[MAXR];
static int nres, nfiles;
static const char *exts[] = { ".txt", ".md", ".html", ".htm", ".css", ".js", ".rjs", ".c", ".h", ".py", ".sh", ".csv", ".json",
                              ".xml", ".conf", ".log", ".ini", ".fb2", ".svg", ".tex", ".rtf", ".sheet", ".note", 0 };

static u8 low_tab[256];                              /* маленькие буквы: латиница и кириллица (по таблице букв Runix) */
static void low_init(void)
{
    charmap_init();
    for (int i = 0; i < 256; i++) low_tab[i] = (u8)(i >= 'A' && i <= 'Z' ? i + 32 : i);
    for (int i = 128; i < 256; i++) {
        u32 c = cp_of[i - 128], want = 0;
        if (c >= 0x410 && c <= 0x42F) want = c + 0x20; else if (c == 0x401) want = 0x451;
        if (want) for (int j = 128; j < 256; j++) if (cp_of[j - 128] == want) { low_tab[i] = (u8)j; break; }
    }
}
#define low8(c) low_tab[(u8)(c)]
static int is_text_name(const char *nm)
{
    int dot = -1; for (int i = 0; nm[i]; i++) if (nm[i] == '.') dot = i;
    if (dot <= 0) return 1;
    for (int i = 0; exts[i]; i++) if (ends(nm, exts[i])) return 1;
    return 0;
}
static int find_ci(const u8 *d, int n, const char *w, int from)   /* позиция или -1 */
{
    int wl = slen(w); if (!wl) return -1;
    int c0 = low8(w[0]);
    for (int i = from; i + wl <= n; i++) {
        if (low8(d[i]) != c0) continue;
        int k = 1; while (k < wl && low8(d[i + k]) == low8(w[k])) k++;
        if (k == wl) return i;
    }
    return -1;
}
static int find_utf(const u8 *d, int n, const char *w, int from)  /* UTF-8: латиница без регистра, кириллица — как есть и с заглавной */
{
    int wl = slen(w); if (!wl) return -1;
    for (int i = from; i + wl <= n; i++) {
        int k = 0;
        while (k < wl) {
            u8 a = d[i + k], b = (u8)w[k];
            /* кириллица в UTF-8: D0 90..D0 AF заглавные, D0 B0..D1 8F строчные; Ё = D0 81, ё = D1 91 */
            if (k + 1 < wl && a == 0xD0 && i + k + 1 < n && ((d[i + k + 1] >= 0x90 && d[i + k + 1] <= 0xAF) || d[i + k + 1] == 0x81)) {
                if (d[i + k + 1] == 0x81) { if (b == 0xD1 && (u8)w[k + 1] == 0x91) { k += 2; continue; } }
                else {
                u8 a2 = d[i + k + 1], b1 = b, b2 = (u8)w[k + 1];
                int la = a2 >= 0x90 && a2 <= 0x9F ? 0xD0B0 + (a2 - 0x90) : a2 >= 0xA0 && a2 <= 0xAF ? 0xD180 + (a2 - 0xA0) : 0xD000 | a2;
                if ((la >> 8) == b1 && (la & 255) == b2) { k += 2; continue; }
                }
            }
            if (a == b || (a < 128 && lower(a) == lower(b))) { k++; continue; }
            break;
        }
        if (k == wl) return i;
    }
    return -1;
}
static void snippet(const u8 *d, int n, int at, char *o, int utf)
{
    int s = at; while (s > 0 && d[s - 1] != '\n' && at - s < 30) s--;
    int e = at; while (e < n && d[e] != '\n' && e - s < 200) e++;
    char tmp[220]; int k = 0;
    for (int i = s; i < e && k < 219; i++) { u8 c = d[i]; if (c == '\t' || c == '\r') c = ' '; if (c < 32) continue; tmp[k++] = c; }
    tmp[k] = 0;
    if (utf) { char t2[220]; from_utf8(tmp, t2, sizeof t2); scpy(tmp, t2, sizeof tmp); }
    int l = slen(tmp); if (l > 80) { tmp[77] = '.'; tmp[78] = '.'; tmp[79] = '.'; tmp[80] = 0; }
    scpy(o, tmp, 90);
}
static void check(const char *path)
{
    int fd = f_open(path); if (fd < 0) return;
    int n = f_read(fd, data, sizeof data - 1); f_close(fd);
    if (n <= 0) return;
    data[n] = 0;
    int bin = 0; for (int i = 0; i < n && i < 512; i++) if (!data[i]) { bin = 1; break; }
    if (bin) return;
    nfiles++;
    int score = 0, first = -1, futf = 0;
    for (int w = 0; w < nw; w++) {
        int c = 0, pos = 0, at, u = 0;
        while ((at = find_ci(data, n, words[w], pos)) >= 0 && c < 99) { if (first < 0 || (w == 0 && c == 0)) first = at; c++; pos = at + 1; }
        if (!c && wutf[w][0]) { pos = 0; while ((at = find_utf(data, n, wutf[w], pos)) >= 0 && c < 99) { if (w == 0 && !u) { first = at; futf = 1; } u = 1; c++; pos = at + 1; } }
        if (!c) return;                              /* нужны все слова */
        score += c;
    }
    /* имя файла с этими словами — выше */
    for (int w = 0; w < nw; w++) if (find_ci((const u8 *)path, slen(path), words[w], 0) >= 0) score += 20;
    struct res *r;
    if (nres < MAXR) r = &res[nres++];
    else { int mi = 0; for (int i = 1; i < MAXR; i++) if (res[i].score < res[mi].score) mi = i; if (res[mi].score >= score) return; r = &res[mi]; }
    scpy(r->path, path, sizeof r->path); r->score = score;
    snippet(data, n, first < 0 ? 0 : first, r->snip, futf);
}
static void walk(const char *dir, int depth)
{
    if (depth > 10 || (key_ready() && getkey() == 27)) return;   /* Esc — хватит (want_stop из ssh сразу «стоп») */
    static char l[11][6000];
    int n = f_list(dir, l[depth], sizeof l[0] - 1);
    if (n < 0) return;
    l[depth][n] = 0;
    for (char *p = l[depth]; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char nm[64]; int k = e - p; if (k > 63) k = 63; memcpy(nm, p, k); nm[k] = 0;
        p = *e ? e + 1 : e;
        if (!k || nm[0] == '.') continue;
        char full[200]; fmt(full, sizeof full, "%s%s%s", dir, dir[1] ? "/" : "", nm);
        if (nm[k - 1] == '/') {
            full[slen(full) - 1] = 0;
            if (!sncmp(full, "/trash", 7) || !sncmp(full, "/sys", 5) || !sncmp(full, "/bin", 5) || !sncmp(full, "/dev", 5) || !sncmp(full, "/proc", 6)) continue;
            walk(full, depth + 1);
            continue;
        }
        if (is_text_name(nm)) check(full);
    }
}

int main(const char *args)
{
    bss_clear();
    char in[120] = "", u[16]; int all = 0;
    user_name(u); low_init();
    const char *p = args;
    for (;;) {
        while (*p == ' ') p++;
        if (!*p) break;
        char w[120]; int i = 0; while (*p && *p != ' ' && i < 119) w[i++] = *p++; w[i] = 0;
        if (!sncmp(w, "--in", 5)) { while (*p == ' ') p++; i = 0; while (*p && *p != ' ' && i < 119) in[i++] = *p++; in[i] = 0; continue; }
        if (!sncmp(w, "--all", 6)) { all = 1; continue; }
        if (nw < MAXW) { for (int j = 0; w[j]; j++) w[j] = (char)low8(w[j]); scpy(words[nw], w, 64); to_utf8(w, wutf[nw], 128); if (!sncmp(wutf[nw], w, 128)) wutf[nw][0] = 0; nw++; }
    }
    if (!nw) { puts(T("search СЛОВА... [--in ПАПКА | --all]\n", "search WORDS... [--in FOLDER | --all]\n")); return 1; }
    if (!in[0]) { if (all) scpy(in, "/", sizeof in); else fmt(in, sizeof in, u[0] ? "/home/%s" : "/", u); }
    char o[200]; fmt(o, sizeof o, T("Ищу в %s ...\n", "Searching in %s ...\n"), in); puts(o);
    walk(in, 0);
    for (int i = 1; i < nres; i++) for (int j = i; j > 0 && res[j].score > res[j - 1].score; j--) { struct res t = res[j]; res[j] = res[j - 1]; res[j - 1] = t; }
    int show = nres < 30 ? nres : 30;
    for (int i = 0; i < show; i++) {
        color(14); puts(res[i].path); color(8); fmt(o, sizeof o, "  (%d)\n", res[i].score); puts(o);
        color(7); puts("    "); puts(res[i].snip); puts("\n");
    }
    color(7);
    fmt(o, sizeof o, T("Найдено файлов: %d (просмотрено %d)%s\n", "Found: %d files (looked at %d)%s\n"), nres, nfiles, nres > 30 ? T(", показаны лучшие 30", ", the best 30 shown") : "");
    puts(o);
    return nres ? 0 : 1;
}
