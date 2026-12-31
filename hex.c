/* ============================================================
   hex.c — окно "Байты" (в модуле /sys/ext.bin): любой файл как он
   есть, байт за байтом: место, 16 байт шестнадцатеричными числами
   и те же байты буквами. Файл читаем кусками — размер не важен;
   правки держим отдельно (до 512 байт) и записываем по Ctrl+S.
   Длина файла не меняется: только замена байтов.
   ============================================================ */
#include "runix.h"

#define EDITS 512
#define SAVE_MAX 0xF00000                           /* сохранить можно файл до 15 МБ: переписываем целиком */
static struct { u32 at; u8 v; } ed[EDITS];
static int n_ed, half, text_mode, rows = 16;
static u32 size, cur, top;
static char path[FS_PATH_MAX], msg[80];
static u8 win[1024];
static u32 win_at = 0xFFFFFFFF;
static int win_n;

static int byte_at(u32 a)                           /* -1 — за концом */
{
    if (a >= size) return -1;
    for (int i = n_ed - 1; i >= 0; i--) if (ed[i].at == a) return ed[i].v;
    if (a < win_at || a >= win_at + win_n) {
        win_at = a & ~255u;
        win_n = fs_read_at(path, win_at, win, sizeof(win));
        if (win_n <= (int)(a - win_at)) { win_at = 0xFFFFFFFF; win_n = 0; return -1; }
    }
    return win[a - win_at];
}
static int changed(u32 a) { for (int i = 0; i < n_ed; i++) if (ed[i].at == a) return 1; return 0; }
static void put(u32 a, int v)
{
    if (a >= size) return;
    if (n_ed >= EDITS) { ksprintf(msg, "%s", T("Too many changes: save first (Ctrl+S)")); return; }
    ed[n_ed].at = a; ed[n_ed++].v = (u8)v;
}
void hex_open(const char *p)
{
    if (!p || !p[0]) return;
    u32 z;
    n_ed = half = text_mode = 0; cur = top = 0; win_at = 0xFFFFFFFF; win_n = 0; msg[0] = 0;
    if (fs_stat(p, &z) != 1) { path[0] = 0; size = 0; ksprintf(msg, "%s", T("No such file")); return; }
    ksprintf(path, "%s", p);
    size = z;
}
static int ask_save(void);
static void ask_open(void)
{
    if (!ask_save()) return;
    char p[FS_PATH_MAX];
    ksprintf(p, "%s", path[0] ? path : "/");
    if (desk_prompt("Open file (path)", p, FS_PATH_MAX - 2)) hex_open(p);
}
static void save(void)
{
    if (!n_ed) return;
    u8 *b = (u8 *)0xC00000;
    if (size > SAVE_MAX) { ksprintf(msg, "%s", T("The file is bigger than 15 MB: can only look")); return; }
    int n = fs_read_file(path, b, SAVE_MAX);
    if (n != (int)size) { ksprintf(msg, "%s", T("The file has changed on the disk: open it again")); return; }
    for (int i = 0; i < n_ed; i++) if (ed[i].at < size) b[ed[i].at] = ed[i].v;
    if (!fs_write_file(path, b, n)) { ksprintf(msg, "%s", fs_error()); return; }
    ksprintf(msg, "%s", T("Saved"));
    n_ed = 0; win_at = 0xFFFFFFFF; win_n = 0;
}
static int ask_save(void)                           /* 0 — не закрывать */
{
    if (n_ed && desk_ask(T("Bytes"), T("Save the changes?"), T("Save"), T("Do not save"), 0)) { save(); return !n_ed; }
    return 1;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void go_to(void)
{
    static char s[16];
    if (!desk_prompt("Go to byte (100 or 0x64)", s, 12) || !s[0]) return;
    int hx = s[0] == '0' && (s[1] | 32) == 'x';
    u32 v = 0;
    for (const char *q = s + hx * 2; *q; q++) { int d = hexv(*q); if (d < 0 || (!hx && d > 9)) { ksprintf(msg, "%s", T("This is not a number")); return; } v = v * (hx ? 16 : 10) + d; }
    cur = v < size ? v : size ? size - 1 : 0;
    half = 0;
}
static void find(int again)                         /* буквы как есть или байты: 0x4D5A */
{
    static char s[40];
    static u8 w[40];
    static int n;
    if (!again || !n) {
        if (!desk_prompt("Find: text or bytes like 0x4D5A", s, 36) || !s[0]) return;
        n = 0;
        if (s[0] == '0' && (s[1] | 32) == 'x') for (const char *q = s + 2; hexv(q[0]) >= 0 && hexv(q[1]) >= 0; q += 2) w[n++] = (u8)(hexv(q[0]) * 16 + hexv(q[1]));
        else for (const char *q = s; *q; q++) w[n++] = (u8)*q;
        if (!n) return;
    }
    for (u32 a = cur + 1; a + n <= size; a++) {
        if (byte_at(a) != w[0]) continue;
        int k = 1;
        while (k < n && byte_at(a + k) == w[k]) k++;
        if (k == n) { cur = a; half = 0; ksprintf(msg, "%s", T("Found. N - next")); return; }
        if (!(a & 0xFFFFF)) halt();
    }
    ksprintf(msg, "%s", T("Not found below"));
}
static int cols(int w) { return w >= 580 ? 16 : 8; }
static int nc = 16;
void hex_draw(int x, int y, int w, int h)
{
    char s[200];
    gfx_button(x + 2, y + 2, 70, 14, T("Open"), BLUE);
    gfx_button(x + 76, y + 2, 80, 14, T("Save"), n_ed ? GREEN : DARKGRAY);
    gfx_button(x + 160, y + 2, 70, 14, T("Find"), COLOR_ORANGE);
    gfx_button(x + 234, y + 2, 80, 14, T("Go to"), COLOR_ORANGE);
    gfx_text_fit(x + 320, y + 5, path, DARKGRAY, w - 324, 0);
    gfx_rect(x, y + 18, w, h - 42, WHITE);
    nc = cols(w); rows = (h - 46) / 10;
    if (rows < 1) rows = 1;
    if (cur < top) top = cur - cur % nc;
    if (cur >= top + rows * nc) top = cur - cur % nc - (rows - 1) * nc;
    top -= top % nc;
    if (!path[0]) gfx_text_fit(x + 8, y + 26, T("Open a file: here, or the right button in Files"), DARKGRAY, w - 16, 0);
    int xt = x + 78 + nc * 24 + 10;
    for (int r = 0; r < rows && path[0]; r++) {
        u32 a = top + r * nc;
        int ry = y + 21 + r * 10;
        if (a >= size) break;
        ksprintf(s, "%08x", a);
        gfx_text(x + 4, ry, s, DARKGRAY);
        for (int c = 0; c < nc; c++) {
            int v = byte_at(a + c), hx = x + 78 + c * 24 + (c >= 8 ? 6 : 0);
            if (v < 0) break;
            if (a + c == cur) { gfx_rect(hx - 1, ry - 1, 18, 10, text_mode ? LIGHTGRAY : YELLOW); gfx_rect(xt + c * 8, ry - 1, 8, 10, text_mode ? YELLOW : LIGHTGRAY); }
            u16 col = changed(a + c) ? RED : v ? BLACK : DARKGRAY;
            ksprintf(s, "%02x", v);
            gfx_text(hx, ry, s, col);
            s[0] = v < 32 || v == 127 ? '.' : (char)v; s[1] = 0;
            gfx_text(xt + c * 8, ry, s, col);
        }
    }
    int v0 = path[0] ? byte_at(cur) : -1;
    if (v0 >= 0) {
        int v1 = byte_at(cur + 1), v2 = byte_at(cur + 2), v3 = byte_at(cur + 3);
        ksprintf(s, "%s %u %s %u   = %d", T("Byte"), cur, T("of"), size, v0);
        int l = strlen(s);
        if (v1 >= 0) { ksprintf(s + l, "   16: %u", v0 | v1 << 8); l = strlen(s); }
        if (v1 >= 0 && v2 >= 0 && v3 >= 0) ksprintf(s + l, "   32: %u", v0 | v1 << 8 | v2 << 16 | (u32)v3 << 24);
        gfx_text_fit(x + 4, y + h - 22, s, BLACK, w - 8, 0);
    }
    if (msg[0]) ksprintf(s, "%s", msg);
    else if (n_ed) ksprintf(s, "%s: %d. %s", T("Changed bytes"), n_ed, T("Ctrl+S - save, Ctrl+Z - undo"));
    else ksprintf(s, "%s", T("Type 0-9 a-f to change; Tab - letters; G - go to; S - find"));
    gfx_text_fit(x + 4, y + h - 11, s, DARKGRAY, w - 8, 0);
}
void hex_click(int x, int y)
{
    msg[0] = 0;
    if (y < 18) { if (x < 74) ask_open(); else if (x < 158) save(); else if (x < 232) find(0); else if (x < 316) go_to(); desk_redraw(); return; }
    int r = (y - 20) / 10, xt = 78 + nc * 24 + 10, c;
    if (r < 0 || r >= rows) return;
    if (x >= xt) { c = (x - xt) / 8; text_mode = 1; }
    else { int q = x - 78; if (q >= 8 * 24) q -= 6; c = q / 24; if (q < 0) return; text_mode = 0; }
    if (c < nc && top + r * nc + c < size) { cur = top + r * nc + c; half = 0; }
    desk_redraw();
}
int hex_key(int k)
{
    u32 last = size ? size - 1 : 0;
    int d;
    if (k == 19) { save(); desk_redraw(); return 1; }
    msg[0] = 0;
    if (k == KEY_LEFT) { if (cur) cur--; half = 0; }
    else if (k == KEY_RIGHT) { if (cur < last) cur++; half = 0; }
    else if (k == KEY_UP) { if (cur >= (u32)nc) cur -= nc; half = 0; }
    else if (k == KEY_DOWN) { if (cur + nc <= last) cur += nc; half = 0; }
    else if (k == KEY_PGUP || k == KEY_WHEEL_UP) { u32 s = nc * (k == KEY_PGUP ? rows : 3); cur = cur >= s ? cur - s : cur % nc; half = 0; }
    else if (k == KEY_PGDN || k == KEY_WHEEL_DOWN) { u32 s = nc * (k == KEY_PGDN ? rows : 3); cur = cur + s <= last ? cur + s : last; half = 0; }
    else if (k == KEY_HOME) { cur -= cur % nc; half = 0; }
    else if (k == KEY_END) { cur += nc - 1 - cur % nc; if (cur > last) cur = last; half = 0; }
    else if (k == '\t') { text_mode = !text_mode; half = 0; }
    else if (k == 26) { if (n_ed) { cur = ed[--n_ed].at; half = 0; } }
    else if (!text_mode && (k == 'n' || k == 'N')) find(1);
    else if (text_mode && path[0] && ((k >= 32 && k < 127) || letter_key(k))) { put(cur, k); if (cur < last) cur++; }
    else if (!text_mode && path[0] && k > 0 && k < 127 && (d = hexv(k)) >= 0) {
        int v = byte_at(cur);
        if (v >= 0) {
            if (!half) { put(cur, d << 4 | (v & 15)); half = 1; }
            else { if (n_ed && ed[n_ed - 1].at == cur) ed[n_ed - 1].v = (u8)((v & 0xF0) | d); half = 0; if (cur < last) cur++; }
        }
    }
    else if (k == 'g' || k == 'G') go_to();
    else if (k == 'o' || k == 'O') ask_open();
    else if (k == 's' || k == 'S' || k == 6) find(0);
    else return 0;
    desk_redraw();
    return 1;
}
