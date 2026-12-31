/* ============================================================
   reader.c — Reader: просмотр больших текстов с поиском.

   Файл до 1 МБ читается целиком в память (60..64 МБ, за буферами
   экрана). Строки переносятся по ширине окна, поэтому окно можно
   развернуть или растянуть.
     стрелки, PgUp, PgDn, Home, End, колесо — листать
     Ctrl+F — найти (без разницы, большие буквы или маленькие)
     N или Ctrl+G — найти дальше
   Открыть: Files -> правая кнопка -> Read text, или read ФАЙЛ.
   ============================================================ */
#include "runix.h"

#define RD_MAX  0xFF000
#define MAX_VL  60000                       /* строк на экране после переноса */

static char rd_path[FS_PATH_MAX];
static int  rd_len, rd_ok;
static u32  vl_start[MAX_VL];               /* где начинается каждая экранная строка */
static int  nvl, top, cols = -1, rows = 10;
static char find_text[40];
static int  hit = -1, hit_len;              /* найденное место (смещение в файле) */
static char msg[60];

static void layout(int c)                   /* разложить текст на строки по c букв */
{
    cols = c;
    nvl = 0;
    int i = 0;
    while (i < rd_len && nvl < MAX_VL) {
        vl_start[nvl++] = i;
        int n = 0, last_sp = -1;
        while (i + n < rd_len && RD_BUF[i + n] != '\n' && n < c) {
            if (RD_BUF[i + n] == ' ') last_sp = n;
            n++;
        }
        if (i + n < rd_len && RD_BUF[i + n] == '\n') { i += n + 1; continue; }
        if (n == c && last_sp > c / 2) n = last_sp + 1;    /* перенос по пробелу */
        i += n;
    }
    if (!nvl) vl_start[nvl++] = 0;
}

static int line_of(int off)
{
    int lo = 0, hi = nvl - 1;
    while (lo < hi) { int m = (lo + hi + 1) / 2; if ((int)vl_start[m] <= off) lo = m; else hi = m - 1; }
    return lo;
}

const char *reader_path(void) { return rd_path; }

void reader_open(const char *path)
{
    ksprintf(rd_path, "%s", path);
    rd_len = fs_read_file(path, RD_BUF, RD_MAX);
    rd_ok = rd_len >= 0;
    if (rd_len > 7 && (!memcmp(RD_BUF, "PK\3\4", 4) || !memcmp(RD_BUF, "{\\rtf", 5) || !memcmp(RD_BUF, "RXDOCLK1", 8))) { notepad_open(path); return; }   /* (4.7) документ Word или под паролем — его понимает Блокнот */
    if (rd_len >= RD_MAX) rd_len = RD_MAX - 1;
    if (rd_len > 0 && text_is_utf8(RD_BUF, rd_len)) { RD_BUF[rd_len] = 0; utf8_to_codes(RD_BUF, RD_BUF, RD_MAX); rd_len = strlen(RD_BUF); }
    if (!rd_ok) { ksprintf(msg, "%s", fs_error()); rd_len = 0; }
    else msg[0] = 0;
    for (int i = 0; i < rd_len; i++)        /* \r и табуляция — пробелами */
        if (RD_BUF[i] == '\r' || RD_BUF[i] == '\t') RD_BUF[i] = ' ';
    cols = -1; top = 0; hit = -1;
    desk_open(APP_READER);
    desk_redraw();
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static void find_next(int from)
{
    int n = strlen(find_text);
    if (!n) return;
    for (int pass = 0; pass < 2; pass++) {               /* до конца, потом с начала */
        for (int i = pass ? 0 : from; i + n <= rd_len; i++) {
            int k = 0;
            while (k < n && lower(RD_BUF[i + k]) == lower(find_text[k])) k++;
            if (k == n) {
                hit = i; hit_len = n;
                int l = line_of(i);
                if (l < top || l >= top + rows) top = l > 2 ? l - 2 : 0;
                ksprintf(msg, pass ? "Found (from the start again)" : "Found");
                return;
            }
        }
    }
    hit = -1;
    ksprintf(msg, "Not found: %s", find_text);
}

static void reader_draw_inner(int x, int y, int w, int h);
void reader_draw(int x, int y, int w, int h)
{
    sysfont_mono = 1;                           /* текст и код — моноширинным шрифтом */
    reader_draw_inner(x, y, w, h);
    sysfont_mono = 0;
}
static void reader_draw_inner(int x, int y, int w, int h)
{
    int big = fs_setting_get(SET_BIGFONT), lh = big ? 16 : 10;
    int c = (w - 16) / 8;
    if (c < 10) c = 10;
    if (c != cols) { int off = nvl ? vl_start[top] : 0; layout(c); top = line_of(off); }
    rows = (h - 14) / lh;
    if (rows < 1) rows = 1;
    gfx_rect(x, y, w, h - 12, WHITE);
    if (!rd_path[0]) {
        gfx_text(x + 6, y + 6, T("Reader: big texts with search."), BLACK);
        gfx_text(x + 6, y + 20, T("Files: right click a file > Read text"), DARKGRAY);
        gfx_text(x + 6, y + 32, T("or in the terminal: read FILE"), DARKGRAY);
    }
    for (int r = 0; r < rows && top + r < nvl; r++) {
        int l = top + r, s = vl_start[l], e = l + 1 < nvl ? (int)vl_start[l + 1] : rd_len;
        for (int i = s, cx = 0; i < e && cx < cols; i++, cx++) {
            char ch = RD_BUF[i];
            if (ch == '\n') break;
            int px = x + 4 + cx * 8, py = y + 2 + r * lh;
            int in_hit = hit >= 0 && i >= hit && i < hit + hit_len;
            if (in_hit) gfx_rect(px, py - 1, 8, lh, YELLOW);
            int a[4] = { i, e, px + 3, py + (big ? 3 : 0) };                      /* (4.7) смайлик ( :) :D 8) XD ^^ <3 ) — картинкой, рисует модуль */
            if ((ch == ':' || ch == ';' || ch == '8' || ch == 'X' || ch == '^' || ch == '<') && kbd_op(KBD_GNOME, 13, (long)a)) { i++; cx++; }
            else if ((u8)ch > ' ') { if (big) gfx_char16(px, py, ch, BLACK); else gfx_char(px, py, ch, BLACK); }
        }
    }
    /* полоса прокрутки */
    int sh = h - 12;
    gfx_rect(x + w - 8, y, 8, sh, LIGHTGRAY);
    if (nvl > rows) {
        int th = sh * rows / nvl, ty = (sh - th) * top / (nvl - rows > 0 ? nvl - rows : 1);
        if (th < 6) th = 6;
        gfx_rect(x + w - 7, y + ty, 6, th, BLUE);
    }
    char st[100];
    int pct = nvl <= rows ? 100 : (top + rows) * 100 / nvl;
    if (pct > 100) pct = 100;
    ksprintf(st, "%s  %d%%  %s", msg[0] ? msg : "Ctrl+F find, N next", pct, rd_path);
    st[(w - 8) / 8] = 0;
    gfx_text(x + 4, y + h - 10, st, msg[0] && msg[0] == 'N' ? RED : DARKGRAY);
}

int reader_key(int k)
{
    int max_top = nvl - rows > 0 ? nvl - rows : 0;
    if (k == 6) {                                   /* Ctrl+F */
        if (desk_prompt("Find", find_text, 38)) find_next(hit >= 0 ? hit + 1 : (int)vl_start[top]);
    } else if (k == 7 || k == 'n' || k == 'N') {          /* Ctrl+G или N — дальше */
        if (find_text[0]) find_next(hit >= 0 ? hit + 1 : (int)vl_start[top]);
    } else if (k == KEY_DOWN || k == KEY_WHEEL_DOWN) top += k == KEY_WHEEL_DOWN ? 3 : 1;
    else if (k == KEY_UP || k == KEY_WHEEL_UP) top -= k == KEY_WHEEL_UP ? 3 : 1;
    else if (k == KEY_PGDN || k == ' ') top += rows - 1;
    else if (k == KEY_PGUP) top -= rows - 1;
    else if (k == KEY_HOME) top = 0;
    else if (k == KEY_END) top = max_top;
    else return 0;
    if (top > max_top) top = max_top;
    if (top < 0) top = 0;
    desk_redraw();
    return 1;
}

void reader_click(int x, int y) { (void)x; (void)y; }

void cmd_read(char *arg)
{
    if (!arg[0]) { kprintf("Usage: read FILE  (opens the Reader window on the desktop)\n"); return; }
    u32 sz;
    if (fs_stat(arg, &sz) != 1) { kprintf("read: %s: no such file\n", arg); return; }
    char full[FS_PATH_MAX];
    if (arg[0] == '/') ksprintf(full, "%s", arg);
    else ksprintf(full, "%s%s%s", fs_cwd(), strcmp(fs_cwd(), "/") ? "/" : "", arg);
    if (!vga_is_graphics()) { kprintf("Reader works on the desktop: open the terminal there (desk) and type read %s\n", arg); return; }
    reader_open(full);
}
