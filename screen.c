/* ============================================================
   screen.c — драйвер текстового экрана 80x25.

   В текстовом режиме экран — это память с адреса 0xB8000.
   На каждую клетку 2 байта: символ и цвет (младшие 4 бита —
   цвет букв, старшие — цвет фона). Пишем туда — и буква
   появляется на экране. BIOS для этого не нужен.

   Мигающий курсор двигаем сами — через порты видеокарты
   0x3D4/0x3D5.
   ============================================================ */
#include "runix.h"

#define COLS 80
#define ROWS 25
static volatile u16 *VGA = (volatile u16 *)0xB8000;   /* клетки экрана; при fbcon — своя копия (видеопамять текста в графике не читается) */
static u16 fb_shadow[80 * 25];

static int row, col;

/* Консольная игра в окне рабочего стола (textwin.c): её задача пишет не на
   настоящий экран, а в свой буфер 80x25 — со своим курсором и цветом */
static u16 tw_mem[COLS * ROWS];
static int tw_row, tw_col;
static u8  tw_color = LIGHTGRAY;
int  textwin_task;                          /* номер задачи игры в окне (0 — нет) */
static int tw(void) { return textwin_task && task_current() == textwin_task; }
const u16 *textwin_cells(void) { return tw_mem; }
void textwin_reset(void) { for (int i = 0; i < COLS * ROWS; i++) tw_mem[i] = (LIGHTGRAY << 8) | ' '; tw_row = tw_col = 0; tw_color = LIGHTGRAY; }
static void tw_putch(char c)
{
    if (c == '\n') { tw_col = 0; tw_row++; }
    else if (c == '\r') tw_col = 0;
    else if (c == '\b') { if (tw_col > 0) tw_col--; }
    else { tw_mem[tw_row * COLS + tw_col] = (tw_color << 8) | (u8)c; if (++tw_col == COLS) { tw_col = 0; tw_row++; } }
    if (tw_row == ROWS) {
        memmove(tw_mem, tw_mem + COLS, COLS * (ROWS - 1) * 2);
        for (int i = 0; i < COLS; i++) tw_mem[(ROWS - 1) * COLS + i] = (tw_color << 8) | ' ';
        tw_row = ROWS - 1;
    }
    desk_redraw();
}

/* Если задан — вся печать идёт ему (окно Terminal в RuniDesk) */
void (*putch_hook)(char c);

/* ------------------------------------------------------------
   fbcon — консоль в кадровом буфере (шаг к загрузке на UEFI: там нет
   текстового режима VGA, есть только картинка — "GOP"). Клетки 80x25
   по-прежнему лежат в памяти 0xB8000, а каждая изменённая клетка ещё и
   рисуется буквой 8x16 в буфер (32 бита на точку).
   ------------------------------------------------------------ */
static u32 *fb;
int screen_is_fb(void) { return fb != 0; }      /* экран рисуем сами (UEFI): все наши буквы есть */
static int fb_w, fb_h, fb_ox, fb_oy;
static int fb_s = 256;                          /* (4.4) увеличение букв в 1/256: заполнить экран (1024x768 -> 1.6) */
static const u32 fb_pal[16] = { 0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
                                0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF };
static int fb_px(int c) { return c * fb_s >> 8; }   /* точка 640x400 -> точка экрана */
static void fb_cell(int x, int y, u16 v)
{
    if (!fb) return;
    const u8 *g = vga_font16((u8)v);
    u32 f = fb_pal[v >> 8 & 15], b = fb_pal[v >> 12 & 15];
    int x0 = fb_px(x * 8), x1 = fb_px(x * 8 + 8), y0 = fb_px(y * 16), y1 = fb_px(y * 16 + 16);
    u32 *p = fb + (fb_oy + y0) * fb_w + fb_ox;
    for (int j = y0; j < y1; j++, p += fb_w) {
        u8 row = g[((j << 8) / fb_s) - y * 16 < 16 ? ((j << 8) / fb_s) - y * 16 : 15];
        for (int i = x0; i < x1; i++) {
            int gi = ((i << 8) / fb_s) - x * 8;
            if (gi > 7) gi = 7;
            p[i] = row & (0x80 >> gi) ? f : b;
        }
    }
}
static void fb_all(void);
/* включить: буфер lfb, w x h точек (0 — выключить) */
void fbcon_snapshot(void) { for (int i = 0; i < 80 * 25; i++) fb_shadow[i] = ((volatile u16 *)0xB8000)[i]; }   /* до смены режима */
void fbcon_hold(void) { fb = 0; }             /* (4.1) VESA: экран занят графикой, буквы — только в копию */
void fbcon_set(u32 *lfb, int w, int h)
{
    if (!lfb) { if (fb) for (int i = 0; i < 80 * 25; i++) ((volatile u16 *)0xB8000)[i] = fb_shadow[i]; VGA = (volatile u16 *)0xB8000; fb = 0; return; }
    VGA = fb_shadow;
    fb = lfb; fb_w = w; fb_h = h;
    fb_s = (w << 8) / 640 < (h << 8) / 400 ? (w << 8) / 640 : (h << 8) / 400;   /* (4.4) весь экран, пропорции 640x400 */
    if (fb_s < 256) fb_s = 256;
    fb_ox = (w - fb_px(640)) / 2; fb_oy = (h - fb_px(400)) / 2;
    if (fb_ox < 0 || fb_oy < 0) { fb = 0; return; }
    if (fb) { for (int i = 0; i < w * h; i++) fb[i] = 0; fb_all(); }
}
int fbcon_on(void) { return fb != 0; }
static u8  color = LIGHTGRAY;

/* Канал (|) и запись в файл (>): печать задачи capture_task
   собирается в буфер, а не на экран (shell.c) */
void (*putch_capture)(char c);
int capture_task;

static void move_cursor(void)
{
    if (fb) {                                   /* курсор — черта под клеткой */
        static int lr = -1, lc;
        if (lr >= 0) fb_cell(lc, lr, VGA[lr * 80 + lc]);
        int y0 = fb_px(row * 16 + 14), y1 = fb_px(row * 16 + 16), x0 = fb_px(col * 8), x1 = fb_px(col * 8 + 8);
        u32 *p = fb + (fb_oy + y0) * fb_w + fb_ox;
        for (int j = y0; j < y1; j++, p += fb_w) for (int i = x0; i < x1; i++) p[i] = 0xAAAAAA;
        lr = row; lc = col;
    }
    if (vga_vesa) return;                       /* (4.1) регистров текстового режима не трогаем */
    u16 pos = row * COLS + col;
    outb(0x3D4, 14); outb(0x3D5, pos >> 8);   /* старший байт позиции */
    outb(0x3D4, 15); outb(0x3D5, pos & 0xFF); /* младший байт */
}

void set_color(u8 fg, u8 bg) { if (tw()) tw_color = (bg << 4) | (fg & 0x0F); else color = (bg << 4) | (fg & 0x0F); }
u8   get_color(void)         { return tw() ? tw_color : color; }

void screen_clear(void)
{
    if (tw()) { for (int i = 0; i < COLS * ROWS; i++) tw_mem[i] = (tw_color << 8) | ' '; tw_row = tw_col = 0; desk_redraw(); return; }
    if (putch_capture && task_current() == capture_task) return;
    if (putch_hook) { putch_hook('\f'); return; }   /* \f — "очистить" */
    for (int i = 0; i < COLS * ROWS; i++)
        VGA[i] = (color << 8) | ' ';
    row = col = 0;
    fb_all();
    move_cursor();
}
static void fb_all(void) { if (fb) for (int i = 0; i < COLS * ROWS; i++) fb_cell(i % COLS, i / COLS, VGA[i]); }

void screen_init(void)
{
    if (vga_vesa) { color = LIGHTGRAY; screen_clear(); return; }   /* (4.1) VESA: регистров текстового режима нет */
    outb(0x3D4, 0x0A); outb(0x3D5, 0x0E); /* курсор — две нижние линии */
    outb(0x3D4, 0x0B); outb(0x3D5, 0x0F);
    inb(0x3DA);                           /* мигание выкл.: фону доступны все 16 цветов */
    outb(0x3C0, 0x30);
    u8 m = inb(0x3C1);
    outb(0x3C0, m & ~0x08);
    color = LIGHTGRAY;
    screen_clear();
}

/* Всё сдвинуть на строку вверх, нижнюю строку очистить */
static void scroll(void)
{
    memmove((void *)VGA, (void *)(VGA + COLS), COLS * (ROWS - 1) * 2);
    for (int i = 0; i < COLS; i++)
        VGA[(ROWS - 1) * COLS + i] = (color << 8) | ' ';
    row = ROWS - 1;
    fb_all();
}

/* ------------------------------------------------------------
   Коды ANSI (с 2.8): ESC [ ... — как у терминалов Unix. Нужны
   экранным программам (редактор kilo и др.): курсор в строку и
   столбец (H), стереть экран (J) и строку (K), сдвиг (A B C D),
   цвета (m: 30-37, 40-47, 90-97, 1 — ярко, 7 — наоборот).
   В окне Terminal то же делает term.c (term_ansi).
   ------------------------------------------------------------ */
static int ae, an[4], ani, aq;
static const u8 ansi_vga[8] = { BLACK, RED, GREEN, BROWN, BLUE, MAGENTA, CYAN, LIGHTGRAY };
static int a_bold, a_rev, a_fg = LIGHTGRAY, a_bg = BLACK;
static void ansi_apply_color(void)
{
    int fg = a_fg, bg = a_bg;
    if (a_bold && fg < 8) fg += 8;
    if (a_rev) { int t = fg; fg = bg; bg = t & 7; }
    set_color(fg, bg & 7);
}
static void vga_clear_from(int r, int c)
{
    for (int i = r * COLS + c; i < COLS * ROWS; i++) { VGA[i] = (color << 8) | ' '; fb_cell(i % COLS, i / COLS, VGA[i]); }
}
static int ansi_used;                       /* программа рисовала по экрану (H/J) — после неё очистить */
void screen_ansi_done(void)
{
    a_bold = a_rev = 0; a_fg = LIGHTGRAY; a_bg = BLACK; ae = 0;
    if (ansi_used && !putch_hook) { ansi_used = 0; set_color(LIGHTGRAY, BLACK); screen_clear(); }
    ansi_used = 0;
}
static void ansi_do(char f)
{
    int n0 = an[0], n1 = an[1];
    if (f == 'H' || f == 'f' || f == 'J') ansi_used = 1;
    if (f == 'm') {
        for (int i = 0; i <= ani && i < 4; i++) {
            int v = an[i];
            if (v == 0) { a_bold = a_rev = 0; a_fg = LIGHTGRAY; a_bg = BLACK; }
            else if (v == 1) a_bold = 1;
            else if (v == 22) a_bold = 0;
            else if (v == 7) a_rev = 1;
            else if (v == 27) a_rev = 0;
            else if (v >= 30 && v <= 37) a_fg = ansi_vga[v - 30];
            else if (v == 39) a_fg = LIGHTGRAY;
            else if (v >= 40 && v <= 47) a_bg = ansi_vga[v - 40];
            else if (v == 49) a_bg = BLACK;
            else if (v >= 90 && v <= 97) a_fg = ansi_vga[v - 90] + 8;
        }
        ansi_apply_color();
        return;
    }
    if (aq) { if ((f == 'h' || f == 'l') && n0 == 1049 && putch_hook) term_ansi(f == 'h' ? 'S' : 's', 0, 0); return; }   /* ESC[?...: экран программы */
    if (putch_hook) { term_ansi(f, n0, n1); return; }
    switch (f) {
    case 'H': case 'f': row = n0 ? n0 - 1 : 0; col = n1 ? n1 - 1 : 0; if (row >= ROWS) row = ROWS - 1; if (col >= COLS) col = COLS - 1; break;
    case 'J': if (n0 == 2) { vga_clear_from(0, 0); } else vga_clear_from(row, col); break;
    case 'K': for (int x = col; x < COLS; x++) { VGA[row * COLS + x] = (color << 8) | ' '; fb_cell(x, row, VGA[row * COLS + x]); } break;
    case 'A': row -= n0 ? n0 : 1; if (row < 0) row = 0; break;
    case 'B': row += n0 ? n0 : 1; if (row >= ROWS) row = ROWS - 1; break;
    case 'C': col += n0 ? n0 : 1; if (col >= COLS) col = COLS - 1; break;
    case 'D': col -= n0 ? n0 : 1; if (col < 0) col = 0; break;
    }
    move_cursor();
}
/* 1 — буква съедена разбором ESC [ ... */
static int ansi_feed(char c)
{
    if (!ae) { if (c != 27) return 0; ae = 1; return 1; }
    if (ae == 1) { if (c == '[') { ae = 2; ani = 0; aq = 0; an[0] = an[1] = an[2] = an[3] = 0; } else ae = 0; return 1; }
    if (c == '?') { aq = 1; return 1; }
    if (c >= '0' && c <= '9') { if (ani < 4) an[ani] = an[ani] * 10 + c - '0'; return 1; }
    if (c == ';') { if (ani < 3) ani++; return 1; }
    ae = 0;
    ansi_do(c);
    return 1;
}

void putch(char c)
{
    if (tw()) { tw_putch(c); return; }
    if (putch_capture && task_current() == capture_task) { putch_capture(c); return; }
    {                                                   /* (с 3.0) после метки UNI_MARK — UTF-8: показываем похожими буквами */
        static int u8m, u8n; static unsigned u8c;
        if ((u8)c == UNI_MARK) { u8m = 1; u8n = 0; return; }
        if (u8m) {
            u8 b = (u8)c;
            if (c == '\n') u8m = 0;
            else if (b >= 0x80) {
                if (b >= 0xC0) { u8n = b >= 0xE0 ? 2 : 1; u8c = b & (b >= 0xE0 ? 0x0F : 0x1F); return; }
                u8c = u8c << 6 | (b & 0x3F);
                if (--u8n > 0) return;
                c = (char)cp_to_code(u8c);
            }
        }
    }
    if (ansi_feed(c)) return;
    if (serial_on) serial_putch(c);
    if (putch_hook) { putch_hook(c); return; }
    if (c == '\n') {
        col = 0;
        row++;
    } else if (c == '\r') {
        col = 0;
    } else if (c == '\b') {
        if (col > 0) col--;
        else if (row > 0) { row--; col = COLS - 1; }   /* длинная команда: назад на строку выше */
    } else {
        u8 ch = fb ? (u8)c : (u8)code_plain((u8)c);   /* (3.0) в текстовом режиме VGA нет букв à ù ő... — простые */
        VGA[row * COLS + col] = (color << 8) | ch;
        fb_cell(col, row, VGA[row * COLS + col]);
        if (++col == COLS) { col = 0; row++; }
    }
    if (row == ROWS) scroll();
    move_cursor();
}

void puts(const char *s)
{
    while (*s) putch(*s++);
}

/* Положить букву c цветом attr в клетку (x, y) — для редактора */
void screen_put(int x, int y, char c, u8 attr)
{
    if (tw()) { if (x >= 0 && y >= 0 && x < COLS && y < ROWS) tw_mem[y * COLS + x] = (attr << 8) | (u8)c; desk_redraw(); return; }
    VGA[y * COLS + x] = (attr << 8) | (u8)c;
    fb_cell(x, y, VGA[y * COLS + x]);
}

void screen_cursor(int x, int y)
{
    if (tw()) { tw_row = y; tw_col = x; return; }
    row = y;
    col = x;
    move_cursor();
}

/* Показать или спрятать мигающий курсор (в играх он мешает) */
void screen_cursor_visible(int on)
{
    if (tw() || vga_vesa) return;
    outb(0x3D4, 0x0A);
    outb(0x3D5, on ? 0x0E : 0x20);     /* бит 5 = "курсор выключен" */
}
