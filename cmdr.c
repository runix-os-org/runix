/* ============================================================
   cmdr.c — "Коммандер": две панели с папками (модуль /sys/ext.bin).
   Как Norton/Total Commander: слева одна папка, справа другая.
     Tab — другая панель      стрелки — выбрать    Enter — открыть
     Backspace — папка выше   C — копировать в другую панель
     M — перенести туда       N — новая папка      R — переименовать
     D (Delete) — в корзину   щелчок мышью — выбрать, двойной — открыть
   ============================================================ */
#include "runix.h"

#define NMAX 96
struct panel { char dir[FS_PATH_MAX]; struct fs_item it[NMAX]; int n, sel, top; };
static struct panel pn[2];
static int act, inited;
static char msg[64];

static void join(const char *dir, const char *name, char *out)
{
    ksprintf(out, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
}
static void load(struct panel *p)
{
    int n = fs_list(p->dir, p->it, NMAX);
    if (n < 0) { ksprintf(p->dir, "/"); n = fs_list("/", p->it, NMAX); }
    p->n = n < 0 ? 0 : n;
    for (int i = 0; i < p->n; i++)                     /* папки — сверху, потом по имени */
        for (int j = i + 1; j < p->n; j++) {
            struct fs_item *a = &p->it[i], *b = &p->it[j];
            if ((b->is_dir && !a->is_dir) || (b->is_dir == a->is_dir && strcmp(b->name, a->name) < 0)) { struct fs_item t = *a; *a = *b; *b = t; }
        }
    if (p->sel >= p->n + 1) p->sel = p->n;             /* строка 0 — "..", остальные — файлы */
}
static void init(void)
{
    if (inited) return;
    inited = 1;
    ksprintf(pn[0].dir, "%s", fs_cwd());
    u32 sz;
    ksprintf(pn[1].dir, "%s", fs_stat("/mac", &sz) == 2 ? "/mac" : "/docs");
    load(&pn[0]); load(&pn[1]);
}
void cmdr_open(void) { init(); load(&pn[0]); load(&pn[1]); }

static void go_up(struct panel *p)
{
    int l = strlen(p->dir);
    if (l <= 1) return;
    while (l > 1 && p->dir[l - 1] != '/') l--;
    if (l > 1) l--;
    p->dir[l] = 0;
    p->sel = 0; p->top = 0;
    load(p);
}
static void enter(struct panel *p)
{
    if (p->sel == 0) { go_up(p); return; }
    struct fs_item *it = &p->it[p->sel - 1];
    if (it->is_dir) {
        char d[FS_PATH_MAX];
        join(p->dir, it->name, d);
        if (strlen(d) < FS_PATH_MAX - 1) { ksprintf(p->dir, "%s", d); p->sel = 0; p->top = 0; load(p); }
    } else files_open_path(p->dir, it->name);           /* файл — в своей программе, как в Files */
}
static void act_file(int what)                          /* 'c' копировать, 'm' перенести, 'd' удалить, 'r' переименовать */
{
    struct panel *p = &pn[act], *o = &pn[act ^ 1];
    if (p->sel == 0) return;
    struct fs_item *it = &p->it[p->sel - 1];
    char src[FS_PATH_MAX + 32], dst[FS_PATH_MAX + 32];
    join(p->dir, it->name, src);
    int ok = 0;
    if (what == 'c') { ok = file_copy(src, o->dir); ksprintf(msg, ok ? "%s: %s" : "%s: %s", T(ok ? "Copied" : "Can not copy"), it->name); }
    if (what == 'm') { join(o->dir, it->name, dst); ok = fs_rename(src, dst); ksprintf(msg, "%s: %s", T(ok ? "Moved" : "Can not move"), it->name); }
    if (what == 'd') { ok = trash_put(src) != 0; ksprintf(msg, "%s: %s", T(ok ? "Moved to the trash" : "Can not delete"), it->name); }
    if (what == 'r') {
        char nm[24];
        ksprintf(nm, "%s", it->name);
        if (!desk_prompt("New name", nm, 22) || !nm[0]) return;
        join(p->dir, nm, dst);
        ok = fs_rename(src, dst);
        ksprintf(msg, "%s", T(ok ? "Renamed" : "Can not rename"));
    }
    load(&pn[0]); load(&pn[1]);
}

void cmdr_draw(int x, int y, int w, int h)
{
    init();
    int pw = (w - 6) / 2, rows = (h - 30) / 10;
    for (int k = 0; k < 2; k++) {
        struct panel *p = &pn[k];
        int px = x + 2 + k * (pw + 2);
        gfx_rect(px, y + 2, pw, h - 16, k == act ? rgb_color(0, 0, 120) : rgb_color(0, 0, 80));
        gfx_rect(px, y + 2, pw, 12, k == act ? BLUE : DARKGRAY);
        char t[48];
        int maxc = pw / 8 - 1;
        int l = strlen(p->dir);
        ksprintf(t, "%s", l > maxc ? p->dir + l - maxc : p->dir);
        gfx_text(px + 4, y + 4, t, WHITE);
        if (p->sel < p->top) p->top = p->sel;
        if (p->sel >= p->top + rows) p->top = p->sel - rows + 1;
        for (int r = 0; r < rows && p->top + r <= p->n; r++) {
            int i = p->top + r, ry = y + 16 + r * 10;
            if (i == p->sel && k == act) gfx_rect(px + 1, ry - 1, pw - 2, 10, rgb_color(0, 160, 160));
            else if (i == p->sel) gfx_rect(px + 1, ry - 1, pw - 2, 10, rgb_color(40, 40, 140));
            if (i == 0) { gfx_text(px + 4, ry, "..", WHITE); continue; }
            struct fs_item *it = &p->it[i - 1];
            char nm[32];
            int nc = maxc - (it->is_dir ? 0 : 7);
            ksprintf(nm, "%s%s", it->name, it->is_dir ? "/" : "");
            if ((int)strlen(nm) > nc && nc > 0) nm[nc] = 0;
            gfx_text(px + 4, ry, nm, it->is_dir ? YELLOW : LIGHTCYAN);
            if (!it->is_dir) {
                char sz[12];
                if (it->size < 10000) ksprintf(sz, "%u", it->size); else ksprintf(sz, "%uK", it->size / 1024);
                gfx_text(px + pw - gfx_tw(sz) - 4, ry, sz, LIGHTGRAY);
            }
        }
    }
    gfx_rect(x + 2, y + h - 13, w - 4, 12, DARKGRAY);
    gfx_text(x + 4, y + h - 11, msg[0] ? msg : T("Tab Enter Bksp  C copy  M move  N folder  R rename  D delete"), WHITE);
}

void cmdr_click(int x, int y)
{
    static u32 last_t;
    static int last_i = -1;
    int w = 476, pw = (w - 6) / 2, k = x >= 2 + pw + 2 ? 1 : 0;   /* размер окна — как в таблице программ */
    act = k;
    struct panel *p = &pn[k];
    if (y >= 16) {
        int i = p->top + (y - 16) / 10;
        if (i <= p->n) {
            if (i == last_i && timer_ticks() - last_t < TIMER_HZ / 2) { p->sel = i; enter(p); last_i = -1; }
            else { p->sel = i; last_i = i; last_t = timer_ticks(); }
        }
    }
    msg[0] = 0;
    desk_redraw();
}

int cmdr_key(int k)
{
    struct panel *p = &pn[act];
    msg[0] = 0;
    if (k == '\t') act ^= 1;
    else if (k == KEY_UP) { if (p->sel > 0) p->sel--; }
    else if (k == KEY_DOWN) { if (p->sel < p->n) p->sel++; }
    else if (k == KEY_PGUP) { p->sel -= 10; if (p->sel < 0) p->sel = 0; }
    else if (k == KEY_PGDN) { p->sel += 10; if (p->sel > p->n) p->sel = p->n; }
    else if (k == '\n') enter(p);
    else if (k == '\b') go_up(p);
    else if (k == 'c' || k == 'C') act_file('c');
    else if (k == 'm' || k == 'M') act_file('m');
    else if (k == 'd' || k == 'D' || k == KEY_DELETE) act_file('d');
    else if (k == 'r' || k == 'R') act_file('r');
    else if (k == 'n' || k == 'N') {
        char nm[24] = "new_folder", d[FS_PATH_MAX + 32];
        if (desk_prompt("New folder", nm, 22) && nm[0]) { join(p->dir, nm, d); ksprintf(msg, "%s", T(fs_mkdir(d) ? "Folder created" : "Can not create the folder")); load(p); }
    }
    else return 0;
    desk_redraw();
    return 1;
}
