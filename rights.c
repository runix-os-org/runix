/* ============================================================
   rights.c — "Права программ" (в модуле /sys/ext.bin).

   Каждой программе — два выключателя: интернет и файлы человека.
   Встроенные (подписаны Runix) просят права в своём исходнике;
   здесь любое можно отобрать. Программы неизвестного автора живут в
   клетке (kguard.c); ответ на вопрос "пустить в интернет?" теперь
   запоминается, и его можно поменять.
   Файл /etc/rights.txt (меняет только администратор), строки:
     КЛЮЧ интернет файлы ИМЯ        (0 — как обычно, 1 — можно, 2 — нельзя)
   Ключ чужой программы — отпечаток её файла: подменили файл — это уже
   другая программа, и Runix спросит снова.
   Внизу окна — коробка для разбора файлов и список отозванных
   сертификатов (x509.c).
   ============================================================ */
#include "runix.h"

#define RFILE "/etc/rights.txt"
static char rb[4096];
static char tkey[TASK_MAX][20];                     /* ключ программы, работающей в задаче */

static void key_of(const char *path, char *k)       /* k — 20 байт */
{
    const char *b = path;
    for (const char *q = path; *q; q++) if (*q == '/') b = q + 1;
    if (!strncmp(path, "/bin/", 5) || rux_signed(path)) { ksprintf_n(k, 20, "=%s", b); for (; *k; k++) if (*k == ' ') *k = '_'; return; }
    u32 size = 0;
    struct sha256 c;
    u8 h[32];
    sha256_init(&c);
    fs_stat(path, &size);
    sha256_update(&c, (u8 *)&size, 4);
    if (size > 0x200000) sha256_update(&c, (const u8 *)path, strlen(path));   /* огромную (браузер) целиком не читаем: путь, размер, начало и конец */
    for (u32 at = 0; at < size; ) {
        int g = fs_read_at(path, at, CAGE_SCR, 4096);
        if (g <= 0) break;
        sha256_update(&c, CAGE_SCR, g);
        at += g;
        if (size > 0x200000 && at >= 0x20000 && at < size - 0x20000) at = size - 0x20000;
    }
    sha256_final(&c, h);
    for (int i = 0; i < 8; i++) ksprintf_n(k + i * 2, 4, "%02x", h[i]);
}
static int load(void) { int n = fs_read_file(RFILE, rb, sizeof(rb) - 1); if (n < 0) n = 0; rb[n] = 0; return n; }
static char *line_of(const char *k)                 /* строка с этим ключом в rb или 0 */
{
    int l = strlen(k);
    for (char *p = rb; *p; ) {
        if (!strncmp(p, k, l) && p[l] == ' ') return p;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}
static int get(const char *k)                       /* 0 — нет записи; 0x10 | интернет | файлы << 2 */
{
    load();
    char *p = line_of(k);
    if (!p) return 0;
    p += strlen(k) + 1;
    return p[0] < '0' || p[0] > '2' || p[1] != ' ' || p[2] < '0' || p[2] > '2' ? 0 : 0x10 | (p[0] - '0') | (p[2] - '0') << 2;
}
static int set(const char *k, int v, const char *name)   /* v < 0 — забыть */
{
    int n = load();
    char *p = line_of(k);
    if (p) { char *e = p; while (*e && *e != '\n') e++; if (*e) e++; memmove(p, e, rb + n - e + 1); n -= e - p; }
    if (v >= 0) {
        if (n + 64 > (int)sizeof(rb)) return 0;
        ksprintf_n(rb + n, 64, "%s %d %d %s\n", k, v & 3, v >> 2 & 3, name);
        n = strlen(rb);
    }
    return fs_write_file(RFILE, rb, n);
}
long right_get(const char *path, int task) { char k[20]; key_of(path, k); if (task >= 0 && task < TASK_MAX) memcpy(tkey[task], k, 20); return get(k); }
long right_set(const char *path, int v)             /* path 0 — программа этой задачи: v | задача << 8 */
{
    char k[20];
    const char *name;
    if (path) { key_of(path, k); name = path; for (const char *q = path; *q; q++) if (*q == '/') name = q + 1; }
    else { int t = v >> 8; if (t < 0 || t >= TASK_MAX || !tkey[t][0]) return 0; memcpy(k, tkey[t], 20); name = CAGE[t].name; int o = get(k); v = (v & 3) | (o & 12); }
    char nm[30];
    ksprintf_n(nm, sizeof(nm), "%s", name);
    return set(k, v & 15, nm);
}

/* ---------- окно ---------- */
#define MAXP 72
static struct { char key[20], name[30]; u8 def, own, builtin; } pr[MAXP];   /* def, own: интернет | файлы << 2 */
static int np, sel, top, rows = 1;
static char msg[90];

static void add(const char *key, const char *name, int def, int own, int bi)
{
    if (np >= MAXP) return;
    ksprintf(pr[np].key, "%s", key); ksprintf(pr[np].name, "%s", name);
    pr[np].def = def; pr[np].own = own; pr[np].builtin = bi; np++;
}
void rights_open(void)
{
    struct fs_item *l = (struct fs_item *)0x1B60000;
    char p[FS_PATH_MAX], k[20];
    np = 0; msg[0] = 0; sel = top = 0;
    load();
    for (char *q = rb; *q; ) {                      /* сначала программы, про которые человек уже отвечал */
        char *e = q;
        while (*e && *e != '\n') e++;
        int s = 0;
        while (q + s < e && q[s] != ' ' && s < 19) { k[s] = q[s]; s++; }
        k[s] = 0;
        if (k[0] && k[0] != '=' && q + s + 5 < e) {
            char nm[30];
            int l2 = e - (q + s + 5);
            if (l2 > 29) l2 = 29;
            memcpy(nm, q + s + 5, l2); nm[l2] = 0;
            add(k, nm, 2 | 2 << 2, (q[s + 1] - '0') | (q[s + 3] - '0') << 2, 0);
        }
        q = *e ? e + 1 : e;
    }
    int n = fs_list("/bin", l, 256);
    for (int i = 0; i < n; i++) {
        int nl = strlen(l[i].name);
        if (l[i].is_dir || nl < 5 || strcmp(l[i].name + nl - 4, ".rux")) continue;
        ksprintf(p, "/bin/%s", l[i].name);
        int s = rux_signed(p);
        key_of(p, k);
        int all = !s || (s & CR_ALL), g = get(k) & 15;
        char nm[30];
        ksprintf_n(nm, sizeof(nm), "%s", l[i].name);
        if (nl - 4 < 30) nm[nl - 4] = 0;
        add(k, nm, (all || (s & CR_NET) ? 1 : 2) | (all || (s & CR_FILES) ? 1 : 2) << 2, g, 1);
    }
}
static int now(int i, int what) { int o = pr[i].own >> what * 2 & 3; return o ? o : pr[i].def >> what * 2 & 3; }
static void flip(int i, int what)
{
    if (i < 0 || i >= np) return;
    if (!user_is_admin()) { ksprintf(msg, "%s", T("Only the administrator can change this")); return; }
    int v = now(i, what) == 1 ? 2 : 1, own = pr[i].own, d = pr[i].def >> what * 2 & 3;
    if (pr[i].builtin && v == d) v = 0;             /* вернули как было — запись не нужна */
    own = (own & ~(3 << what * 2)) | v << what * 2;
    if (!set(pr[i].key, own || !pr[i].builtin ? own : -1, pr[i].name)) { ksprintf(msg, "%s", fs_error()); return; }
    pr[i].own = own;
    ksprintf(msg, "%s", T("Saved: works from the next start of the program"));
}
static void forget(void)
{
    if (sel >= np || !user_is_admin() || !set(pr[sel].key, -1, "")) return;
    if (pr[sel].builtin) pr[sel].own = 0;
    else { for (int j = sel; j < np - 1; j++) pr[j] = pr[j + 1]; np--; if (sel && sel >= np) sel--; }
    ksprintf(msg, "%s", T("Forgotten: Runix will ask again"));
}
static void sw(int x, int y, int v)                 /* выключатель */
{
    int on = v == 1;
    gfx_rrect(x, y, 22, 9, 4, on ? GREEN : LIGHTGRAY);
    gfx_disc(x + (on ? 17 : 4), y + 4, 3, on ? WHITE : DARKGRAY);
    gfx_text(x + 27, y + 1, T(on ? "yes" : "no"), on ? GREEN : DARKGRAY);
}
void rights_draw(int x, int y, int w, int h)
{
    char s[160];
    int c1 = w - 200, c2 = w - 96;
    gfx_text(x + 6, y + 5, T("Program"), DARKGRAY);
    gfx_text_fit(x + c1, y + 5, T("Internet"), DARKGRAY, 96, 0);
    gfx_text_fit(x + c2, y + 5, T("My files"), DARKGRAY, 92, 0);
    gfx_rect(x, y + 16, w, h - 58, WHITE);
    rows = (h - 60) / 12;
    if (sel < top) top = sel;
    if (sel >= top + rows) top = sel - rows + 1;
    for (int r = 0; r < rows && top + r < np; r++) {
        int i = top + r, ry = y + 18 + r * 12;
        if (i == sel) gfx_rect(x + 1, ry - 1, w - 2, 12, LIGHTCYAN);
        gfx_text_fit(x + 6, ry + 1, pr[i].name, pr[i].builtin ? BLACK : BROWN, 120, 0);
        if (!pr[i].builtin) gfx_text_fit(x + 130, ry + 1, T("unknown author"), BROWN, c1 - 136, 0);
        else if (pr[i].own) gfx_text_fit(x + 130, ry + 1, T("changed"), RED, c1 - 136, 0);
        sw(x + c1, ry, now(i, 0)); sw(x + c2, ry, now(i, 1));
    }
    gfx_text_fit(x + 4, y + h - 39, msg[0] ? msg : T("Click a switch. Del - forget (Runix will ask again)"), msg[0] ? BLUE : DARKGRAY, w - 8, 0);
    gfx_button(x + w - 84, y + h - 28, 80, 12, T("Check"), BLUE);
    gfx_button(x + w - 84, y + h - 14, 80, 12, T("Update"), BLUE);
    ksprintf(s, "%s: %u, %s: %u", T("Files opened in the box"), box_runs, T("harmful stopped"), box_stops);
    gfx_text_fit(x + 4, y + h - 26, s, BLACK, w - 92, 0);
    u32 day; int n = crl_info(&day);
    if (n) ksprintf(s, "%s: %d (%02u.%02u.%04u)", T("Revoked certificates"), n, day % 100, day / 100 % 100, day / 10000);
    else ksprintf(s, "%s", T("The list of revoked certificates is not loaded yet"));
    gfx_text_fit(x + 4, y + h - 12, s, BLACK, w - 92, 0);
}
void rights_click(int x, int y, int w, int h)
{
    msg[0] = 0;
    if (x >= w - 84 && y >= h - 28) {
        if (y < h - 15) { int all, g = box_selftest(&all); ksprintf(msg, "%s: %d / %d", T("Attacks from inside the box stopped"), g, all); }
        else if (!user_is_admin()) ksprintf(msg, "%s", T("Only the administrator can change this"));
        else { ksprintf(msg, "%s", T("Downloading...")); desk_redraw(); desk_flush(); ksprintf(msg, "%s", T(crl_update(1) ? "The list is fresh" : "Could not download the list")); }
    } else if (y >= 16 && y < h - 42) {
        int i = top + (y - 17) / 12;
        if (i < np) { sel = i; if (x >= w - 96) flip(i, 1); else if (x >= w - 200) flip(i, 0); }
    }
    desk_redraw();
}
int rights_key(int k)
{
    if (k == KEY_UP || k == KEY_WHEEL_UP) { if (sel) sel--; }
    else if (k == KEY_DOWN || k == KEY_WHEEL_DOWN) { if (sel < np - 1) sel++; }
    else if (k == KEY_PGUP) sel = sel > rows ? sel - rows : 0;
    else if (k == KEY_PGDN) sel = sel + rows < np ? sel + rows : np ? np - 1 : 0;
    else if (k == 'i' || k == 'I') flip(sel, 0);
    else if (k == 'f' || k == 'F') flip(sel, 1);
    else if (k == KEY_DELETE) forget();
    else return 0;
    desk_redraw();
    return 1;
}

/* Все три окна — через одну дверь (kbd_op, KBD_WINOP): op = окно * 4 + что сделать */
long win7_op(int op, int *a)
{
    static int rw, rhh;
    switch (op) {
    case 0: space_open((const char *)a); return 0;
    case 1: space_draw(a[0], a[1], a[2], a[3]); return 0;
    case 2: space_click(a[0], a[1]); return 0;
    case 3: return space_key(a[0]);
    case 4: hex_open((const char *)a); return 0;
    case 5: hex_draw(a[0], a[1], a[2], a[3]); return 0;
    case 6: hex_click(a[0], a[1]); return 0;
    case 7: return hex_key(a[0]);
    case 8: rights_open(); return 0;
    case 9: rw = a[2]; rhh = a[3]; rights_draw(a[0], a[1], a[2], a[3]); return 0;
    case 10: rights_click(a[0], a[1], rw, rhh); return 0;
    case 11: return rights_key(a[0]);
    }
    return extras_op(op, a);
}
