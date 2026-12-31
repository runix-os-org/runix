/* ============================================================
   space.c — окно "Место на диске" (в модуле /sys/ext.bin): что
   сколько занимает. Папки считаем вместе со всем, что внутри,
   большое — сверху, полоска — доля от папки. Щелчок или Enter —
   войти, Backspace — назад. Ничего не удаляет.
   ============================================================ */
#include "runix.h"

#define LVL_MAX 8                                   /* глубина папок */
#define PER 512                                     /* файлов в одной папке */
#define LIST(l) ((struct fs_item *)0x1B40000 + (l) * PER)   /* 8 x 30 КБ во временной памяти 27 МБ */
_Static_assert(0x1B40000 + LVL_MAX * PER * sizeof(struct fs_item) <= 0x1BC0000, "space: lists do not fit");
#define ROWS_MAX 64
static struct { char name[48]; u32 kb; u8 dir, more; } it[ROWS_MAX];
static int n_it, sel, top, rows = 1, stop;
static u32 sum_kb, seen;
static char at[FS_PATH_MAX];

static void progress(void)
{
    char s[60];
    ksprintf(s, "%s %u", T("Counting files:"), seen);
    gfx_rect(SCREEN_W / 2 - 110, SCREEN_H / 2 - 14, 220, 24, BLACK);
    gfx_frame(SCREEN_W / 2 - 110, SCREEN_H / 2 - 14, 220, 24, YELLOW);
    gfx_text_fit(SCREEN_W / 2 - 104, SCREEN_H / 2 - 6, s, YELLOW, 208, 1);
    gfx_show();
}
/* Размер папки в КБ (каждый файл — вверх до 1 КБ). *more — не всё удалось сосчитать */
static u32 weigh(const char *path, int lvl, u8 *more)
{
    if (lvl >= LVL_MAX || stop) { *more = 1; return 0; }
    struct fs_item *l = LIST(lvl);
    int n = fs_list(path, l, PER);
    if (n < 0) { *more = 1; return 0; }
    if (n >= PER) *more = 1;
    u32 kb = 0;
    for (int i = 0; i < n && !stop; i++) {
        if (!l[i].is_dir) kb += (l[i].size + 1023) / 1024;
        else {
            char p[FS_PATH_MAX];
            if (strlen(path) + strlen(l[i].name) + 2 > FS_PATH_MAX) { *more = 1; continue; }
            ksprintf(p, "%s/%s", path[1] ? path : "", l[i].name);
            kb += weigh(p, lvl + 1, more);
        }
        if (++seen % 200 == 0) { progress(); while (key_ready()) if (getkey() == KEY_ESC) stop = 1; }
    }
    return kb;
}
static void scan(void)
{
    struct fs_item *l = LIST(0);
    int n = fs_list(at, l, PER);
    n_it = 0; sum_kb = 0; seen = 0; stop = 0; sel = top = 0;
    int root = !at[1];
    for (int i = 0; i < n; i++) {
        u8 more = 0;
        u32 kb;
        char p[FS_PATH_MAX];
        if (root && l[i].is_dir && (!strcmp(l[i].name, "mac") || !strcmp(l[i].name, "usb") || !strcmp(l[i].name, "sd") || !strcmp(l[i].name, "data"))) { kb = 0; more = 2; }   /* другие диски: считаем, когда войдут */
        else if (l[i].is_dir) { ksprintf(p, "%s/%s", root ? "" : at, l[i].name); kb = weigh(p, 1, &more); }
        else { kb = (l[i].size + 1023) / 1024; seen++; }
        sum_kb += kb;
        int k = n_it;                               /* вставить по убыванию */
        while (k > 0 && it[k - 1].kb < kb) k--;
        if (k >= ROWS_MAX) continue;
        if (n_it < ROWS_MAX) n_it++;
        for (int j = n_it - 1; j > k; j--) it[j] = it[j - 1];
        memcpy(it[k].name, l[i].name, 48); it[k].kb = kb; it[k].dir = l[i].is_dir; it[k].more = more;
    }
    desk_redraw();
}
static void size_text(char *o, u32 kb)
{
    if (kb < 10000) ksprintf_n(o, 16, "%u %s", kb, T("KB"));
    else ksprintf_n(o, 16, "%u.%u %s", kb / 1024, kb % 1024 * 10 / 1024, T("MB"));
}
void space_open(const char *path)
{
    ksprintf(at, "%s", path && path[0] ? path : "/");
    scan();
}
static void enter(int i)
{
    if (i < 0 || i >= n_it || !it[i].dir || strlen(at) + strlen(it[i].name) + 2 > FS_PATH_MAX) return;
    int l = strlen(at);
    ksprintf(at + l, "%s%s", l > 1 ? "/" : "", it[i].name);
    scan();
}
static void up(void)
{
    int l = strlen(at);
    if (l < 2) return;
    while (l > 1 && at[l - 1] != '/') l--;
    at[l > 1 ? l - 1 : 1] = 0;
    scan();
}
void space_draw(int x, int y, int w, int h)
{
    char s[180], z[16];
    gfx_button(x + 2, y + 2, 60, 14, T("Up"), at[1] ? BLUE : DARKGRAY);
    gfx_text_fit(x + 68, y + 5, at, BLACK, w - 72, 0);
    gfx_rect(x, y + 18, w, h - 32, WHITE);
    rows = (h - 34) / 12;
    if (sel < top) top = sel;
    if (sel >= top + rows) top = sel - rows + 1;
    for (int r = 0; r < rows && top + r < n_it; r++) {
        int i = top + r, ry = y + 20 + r * 12, bw = w - 236;
        if (i == sel) gfx_rect(x + 1, ry - 1, w - 2, 12, LIGHTCYAN);
        gfx_text_fit(x + 4, ry + 1, it[i].name, it[i].dir ? BLUE : BLACK, 146, 0);
        if (bw > 10) {
            gfx_rect(x + 156, ry + 1, bw, 8, LIGHTGRAY);
            int full = !sum_kb ? 0 : sum_kb < 4000000 ? (int)(it[i].kb * (u32)bw / sum_kb) : (int)(it[i].kb / (sum_kb / bw));
            gfx_rect(x + 156, ry + 1, full, 8, i == 0 ? LIGHTRED : it[i].dir ? LIGHTBLUE : LIGHTGREEN);
        }
        if (it[i].more == 2) ksprintf(z, "%s", T("disk")); else { size_text(z, it[i].kb); if (it[i].more) { int l = strlen(z); if (l < 14) { z[l] = '+'; z[l + 1] = 0; } } }
        gfx_text(x + w - 6 - gfx_tw(z), ry + 1, z, BLACK);
    }
    size_text(z, sum_kb);
    ksprintf(s, "%s: %s", T("In this folder"), z);
    if (strncmp(at, "/mac", 4) && strncmp(at, "/usb", 4) && strncmp(at, "/data", 5)) { int l = strlen(s); size_text(z, fs_free_bytes() / 1024); ksprintf(s + l, "   %s: %s", T("free on the disk"), z); }
    if (stop) { int l = strlen(s); ksprintf(s + l, "   %s", T("(stopped: Esc)")); }
    gfx_text_fit(x + 4, y + h - 11, s, DARKGRAY, w - 8, 0);
}
void space_click(int x, int y)
{
    if (y < 18) { if (x < 64) up(); return; }
    int i = top + (y - 19) / 12;
    if (i < n_it) { if (i == sel) enter(i); else sel = i; }
    desk_redraw();
}
int space_key(int k)
{
    if (k == KEY_UP || k == KEY_WHEEL_UP) { if (sel) sel--; }
    else if (k == KEY_DOWN || k == KEY_WHEEL_DOWN) { if (sel < n_it - 1) sel++; }
    else if (k == KEY_PGUP) sel = sel > rows ? sel - rows : 0;
    else if (k == KEY_PGDN) sel = sel + rows < n_it ? sel + rows : n_it ? n_it - 1 : 0;
    else if (k == '\n') enter(sel);
    else if (k == '\b') up();
    else if (k == 'r' || k == 'R') scan();
    else return 0;
    desk_redraw();
    return 1;
}
