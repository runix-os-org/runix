/* ============================================================
   gallery.c — Галерея (Runix 3.3): все картинки плиткой.

   Ищет картинки (png, jpg, bmp, gif, webp, pic) в домашней папке,
   на Рабочем столе, в /data, /usb и /mac (и на один уровень глубже).
   Щелчок или Enter — открыть в Просмотре (там R/L — повернуть).
   S или кнопка "Слайд-шоу" — показывать по очереди, каждые 3 секунды.
   Превью 64x48 хранятся в большой памяти BIG(13) + 0x20000.
   ============================================================ */
#include "runix.h"

#define GMAX 160
#define TW 64
#define TH 48
#define TCACHE 24
static char path_store[GMAX][80];
static int n_pics, sel, top, scanned, slide_on, slide_i;
static u32 slide_t;
static struct { int idx, ok, w, h; } tc[TCACHE];
static int tc_next;
#define TPIX(i) ((u16 *)(BIG(13) + 0x20000) + (i) * TW * TH)
_Static_assert(0x20000 + TCACHE * TW * TH * 2 <= BIG_SIZE, "gallery: превью не влезают в BIG(13)");

static void button(int x, int y, int w, int h, const char *s, u16 bg)
{
    gfx_button(x, y, w, h, s, bg);
}

static int is_pic(const char *n)
{
    int l = strlen(n);
    static const char *ext[] = { ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp", ".pic", 0 };
    for (int i = 0; ext[i]; i++) {
        int e = strlen(ext[i]);
        if (l > e) {
            int ok = 1;
            for (int k = 0; k < e; k++) { char c = n[l - e + k]; if (c >= 'A' && c <= 'Z') c += 32; if (c != ext[i][k]) { ok = 0; break; } }
            if (ok) return 1;
        }
    }
    return 0;
}

static void scan_dir(const char *dir, int depth)
{
    static struct fs_item it[2][48];
    if (depth > 1 || n_pics >= GMAX) return;
    int n = fs_list(dir, it[depth], 48);
    for (int i = 0; i < n && n_pics < GMAX; i++) {
        char p[FS_PATH_MAX];
        if (strlen(dir) + strlen(it[depth][i].name) + 2 >= 80) continue;
        ksprintf(p, "%s/%s", strcmp(dir, "/") ? dir : "", it[depth][i].name);
        if (it[depth][i].is_dir) { if (it[depth][i].name[0] != '.') scan_dir(p, depth + 1); }
        else if (is_pic(it[depth][i].name)) {
            int dup = 0;
            for (int k = 0; k < n_pics && !dup; k++) dup = !strcmp(path_store[k], p);
            if (!dup) memcpy(path_store[n_pics++], p, strlen(p) + 1);
        }
    }
}

static void scan(void)
{
    n_pics = 0;
    for (int i = 0; i < TCACHE; i++) tc[i].idx = -1;
    char home[48];
    const char *u = user_name();
    if (u[0]) ksprintf(home, "/home/%s", u); else ksprintf(home, "/home");
    scan_dir(home, 0);
    static const char *more[] = { "/data", "/usb", "/mac", 0 };
    u32 sz;
    for (int i = 0; more[i]; i++) if (fs_stat(more[i], &sz) == 2) scan_dir(more[i], 0);
    scanned = 1;
    if (sel >= n_pics) sel = n_pics ? n_pics - 1 : 0;
}

void gallery_open(void) { scan(); top = 0; sel = 0; slide_on = 0; }

static int thumb(int idx)                              /* номер превью в кэше или -1 */
{
    for (int i = 0; i < TCACHE; i++) if (tc[i].idx == idx) return tc[i].ok ? i : -1;
    int i = tc_next++ % TCACHE;
    tc[i].idx = idx;
    tc[i].ok = picture_thumb(path_store[idx], TPIX(i), TW, TH, &tc[i].w, &tc[i].h);
    return tc[i].ok ? i : -1;
}

static int cols_of(int w) { int c = (w - 8) / (TW + 12); return c < 1 ? 1 : c; }
static int rows_of(int h) { int r = (h - 30) / (TH + 22); return r < 1 ? 1 : r; }
static int gw = 480, gh = 320;

void gallery_draw(int x, int y, int w, int h)
{
    gw = w; gh = h;
    if (!scanned) scan();
    gfx_rect(x, y, w, h, rgb_color(40, 40, 48));
    int cols = cols_of(w), rows = rows_of(h);
    if (sel < top) top = sel / cols * cols;
    if (sel >= top + cols * rows) top = (sel / cols - rows + 1) * cols;
    char s[80];
    ksprintf(s, "%d %s", n_pics, T("pictures"));
    gfx_text(x + 6, y + 6, s, WHITE);
    button(x + w - 214, y + 3, 100, 14, slide_on ? T("Stop") : T("Slide show"), slide_on ? RED : GREEN);
    button(x + w - 108, y + 3, 100, 14, T("Refresh"), BLUE);
    if (!n_pics) {
        gfx_text(x + 10, y + 40, T("No pictures yet. Put .png or .jpg files into your home folder,"), LIGHTGRAY);
        gfx_text(x + 10, y + 52, T("on a USB stick (/usb) or into the Mac folder (/mac)."), LIGHTGRAY);
        return;
    }
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            int i = top + r * cols + c;
            if (i >= n_pics) break;
            int tx = x + 8 + c * (TW + 12), ty = y + 24 + r * (TH + 22);
            if (i == sel) gfx_rect(tx - 3, ty - 3, TW + 6, TH + 18, rgb_color(60, 110, 220));
            gfx_rect(tx, ty, TW, TH, BLACK);
            int t = thumb(i);
            if (t >= 0) {
                int ox = (TW - tc[t].w) / 2, oy = (TH - tc[t].h) / 2;
                gfx_blit16(TPIX(t), tc[t].w, tc[t].h, tx + ox, ty + oy, tc[t].w, tc[t].h);
            } else gfx_text(tx + 24, ty + 20, "?", RED);
            const char *nm = path_store[i];
            for (const char *p = nm; *p; p++) if (*p == '/') nm = p + 1;
            int l = strlen(nm);
            if (l > 8) l = 8;
            memcpy(s, nm, l); s[l] = 0;
            gfx_text(tx + (TW - gfx_tw(s)) / 2, ty + TH + 3, s, WHITE);
        }
    if (n_pics > cols * rows) {
        ksprintf(s, "%d-%d", top + 1, top + cols * rows < n_pics ? top + cols * rows : n_pics);
        gfx_text(x + 6, y + h - 10, s, LIGHTGRAY);
    }
}

static void open_sel(void) { if (sel < n_pics) viewer_open(path_store[sel]); }

static void slide(int on)
{
    slide_on = on && n_pics;
    if (!slide_on) return;
    slide_i = sel;
    viewer_open(path_store[slide_i]);
    desk_maximize_top();
    slide_t = timer_ticks();
}

/* раз в секунду (desk.c): слайд-шоу */
void gallery_tick(void)
{
    if (!slide_on) return;
    if (desk_top_app() != APP_VIEWER) { slide_on = 0; return; }        /* закрыли Просмотр — хватит */
    if (timer_ticks() - slide_t < 3 * TIMER_HZ) return;
    slide_t = timer_ticks();
    slide_i = (slide_i + 1) % n_pics;
    viewer_open(path_store[slide_i]);
    desk_redraw();
}

void gallery_click(int x, int y)
{
    if (y < 20 && x >= gw - 214 && x < gw - 114) { slide(!slide_on); desk_redraw(); return; }
    if (y < 20 && x >= gw - 108) { scan(); desk_redraw(); return; }
    int cols = cols_of(gw), c = (x - 8) / (TW + 12), r = (y - 24) / (TH + 22);
    if (x < 8 || y < 24 || c >= cols || r >= rows_of(gh)) return;
    int i = top + r * cols + c;
    if (i >= n_pics) return;
    if (i == sel) open_sel();                       /* второй щелчок — открыть */
    sel = i;
    desk_redraw();
}

int gallery_key(int k)
{
    int cols = cols_of(gw), rows = rows_of(gh);
    if (k == KEY_RIGHT && sel + 1 < n_pics) sel++;
    else if (k == KEY_LEFT && sel > 0) sel--;
    else if (k == KEY_DOWN && sel + cols < n_pics) sel += cols;
    else if (k == KEY_UP && sel >= cols) sel -= cols;
    else if (k == KEY_PGDN) { sel += cols * rows; if (sel >= n_pics) sel = n_pics ? n_pics - 1 : 0; }
    else if (k == KEY_PGUP) { sel -= cols * rows; if (sel < 0) sel = 0; }
    else if (k == '\n') open_sel();
    else if (k == 's' || k == 'S') slide(!slide_on);
    else if (k == 'r' || k == 'R') scan();
    else return 0;
    desk_redraw();
    return 1;
}
int gallery_count(void) { if (!scanned) scan(); return n_pics; }
