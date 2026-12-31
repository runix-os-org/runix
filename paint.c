/* ============================================================
   paint.c — Paint для RuniDesk.

   Картинка 200x120 точек, по 2 байта (номер цвета) на точку.
   На экране каждая точка — квадратик 2x2.

   Инструменты: Pen (карандаш), Line (линия), Rect (прямоугольник),
   Oval (овал), Fill (заливка — "ведро с краской": закрашивает
   всю область одного цвета).
   Цвета: 173 — четыре страницы палитры (кнопка 1/4): 16 обычных,
   32 "радуги" и куб 5x5x5 из всех сочетаний красного, зелёного, синего.
   Файл: имя в поле внизу (щёлкни по нему и набери), кнопки
   Open и Save. Старые картинки Runix (80x50, 4000 байт) тоже
   открываются.
   Клавиши: P — перо (рисовать стрелками), Ctrl+Z — отменить,
   Ctrl+S — сохранить, Ctrl+E — сохранить как PNG.

   Формат файла .pic: "RPI2", ширина и высота (по 2 байта),
   дальше точки подряд, по 2 байта на точку (номер цвета 0..511).
   ============================================================ */
#include "runix.h"


#define PW 200
#define PH 120
#define paint_io ((u8 *)0x1B60000)        /* (с 3.1) один буфер на сохранение и открытие; (4.4) во временной памяти 27 МБ — модулю тесно */
#define CANVAS_X 2      /* где холст внутри окна */
#define CANVAS_Y 2
#define TOOLS_X (CANVAS_X + PW * 2 + 6)
#define PAL_Y (CANVAS_Y + PH * 2 + 6)
#define FILE_Y (PAL_Y + 20)

enum { T_PEN, T_LINE, T_RECT, T_OVAL, T_FILL, T_SPRAY, T_ERASE, T_SELECT, T_GRAD };
static const char *tool_names[9] = { "Pen", "Line", "Rect", "Oval", "Fill", "Spray", "Eraser", "Select", "Blend" };
#define TW 70                            /* (4.7) кнопка: слова целиком */
#define TOOLS_X2 (TOOLS_X + TW + 4)          /* вторая колонка кнопок */
static int bsize = 1;                   /* толщина кисти: 1..4 */
static int filled;                      /* фигуры закрашенные */
static int sel_on, sel_x0, sel_y0, sel_x1, sel_y1;    /* выделение: прямоугольник */
static u16 *const clip = (u16 *)KB_PAINT;            /* PW*PH точек — в памяти 52 МБ */
static u16 clip_w, clip_h;            /* вырезанный/скопированный кусок */
static int pasting;                     /* ждём щелчок, куда вставить */
static void sel_norm(int *x0, int *y0, int *x1, int *y1);
static void snapshot(void);

/* Два слоя: нижний (layer0) и верхний (top). У верхнего пустые точки — CLEAR (прозрачные).
   pic — тот слой, на котором сейчас рисуем: весь старый код рисует через него. */
#define CLEAR 0xFFFF
#define PIC_BYTES (PW * PH * 2)
static u16 *const layer0 = (u16 *)(KB_PAINT + 0x10000), *const top = (u16 *)(KB_PAINT + 0x20000), *const undo_pic = (u16 *)(KB_PAINT + 0x30000);    /* точка — номер цвета */
static u16 *pic = layer0;
static int layer, top_used;                 /* 0 — нижний слой, 1 — верхний */
#define tmp_pic ((u16 *)0x1300000)          /* склейка слоёв для сохранения — в памяти больших загрузок (на миг) */
static u16 color, color2 = BLACK;           /* color2 — прошлый цвет: второй цвет перехода */
static void flatten(u16 *out) { for (int i = 0; i < PW * PH; i++) out[i] = top[i] != CLEAR ? top[i] : layer0[i]; }
static int page;                            /* страница палитры: 0..3 */
static int tool, pen, last_x = -1, last_y, can_undo;
static int start_x, start_y, shaping;       /* фигура: откуда тянем */
static int moved, pending;                  /* фигура в два щелчка: ждём второй */
static char name[40] = "/paint.pic";
static int typing;                          /* набираем имя файла */
static const char *msg;

/* Палитра по страницам, 48 цветов на каждой:
   страница 0 — 16 обычных и 32 "радуги" (96..127),
   страницы 1..3 — куб 5x5x5 (COLOR_EXTRA + 0..124). 0xFFFF — пусто */
static u16 pal_color(int i)
{
    if (page == 0) return i < 16 ? i : 96 + (i - 16);
    int k = (page - 1) * 48 + i;
    return k < 125 ? COLOR_EXTRA + k : 0xFFFF;
}

static void clear_pic(void) { for (int i = 0; i < PW * PH; i++) pic[i] = layer ? CLEAR : WHITE; }

static void load(void)
{
    u8 *buf = paint_io;
    layer = 0; pic = layer0; top_used = 0;
    for (int i = 0; i < PW * PH; i++) top[i] = CLEAR;
    clear_pic();
    int n = fs_read_file(name, buf, 8 + PIC_BYTES);
    if (n == 80 * 50) {                                  /* старая картинка 80x50 */
        for (int y = 0; y < 50; y++) for (int x = 0; x < 80; x++) pic[y * PW + x] = buf[y * 80 + x];
        msg = "Old pic";
    } else if (n >= 8 && (memcmp(buf, "RPIC", 4) == 0 || memcmp(buf, "RPI2", 4) == 0)) {
        int wide = buf[3] == '2';                        /* RPI2: по 2 байта на точку (512 цветов) */
        int w = buf[4] | buf[5] << 8, h = buf[6] | buf[7] << 8;
        for (int y = 0; y < h && y < PH; y++)
            for (int x = 0; x < w && x < PW; x++) {
                int k = 8 + (y * w + x) * (wide ? 2 : 1);
                if (k + wide < n) pic[y * PW + x] = wide ? (buf[k] | buf[k + 1] << 8) : buf[k];
            }
        msg = "Opened";
    } else msg = n < 0 ? "New" : "Not a pic";
}

static void save(void)
{
    u8 *buf = paint_io;
    memcpy(buf, "RPI2", 4);
    buf[4] = PW; buf[5] = 0; buf[6] = PH; buf[7] = 0;
    flatten(tmp_pic);                                   /* в файл — оба слоя вместе */
    memcpy(buf + 8, tmp_pic, PIC_BYTES);
    msg = fs_write_file(name, buf, 8 + PIC_BYTES) ? "Saved!" : "Can't save";
}

/* Сохранить ещё и в PNG: имя — то же, но .png */
static void save_png(void)
{
    static char p[48];
    int l = strlen(name);
    ksprintf(p, "%s", name);
    if (l > 4 && !strcmp(p + l - 4, ".pic")) p[l - 4] = 0;
    if ((int)strlen(p) + 4 < (int)sizeof(p)) ksprintf(p + strlen(p), ".png");
    flatten(tmp_pic);
    msg = png_save(p, tmp_pic, PW, PH) ? "PNG saved" : "Can't save";
}

/* Открыть другой файл (например, щелчком в окне Files) */
void paint_set_file(const char *path)
{
    int l = strlen(path);
    if (l < (int)sizeof(name)) memcpy(name, path, l + 1);
}

void paint_open(void)
{
    pen = 0; can_undo = 0; last_x = -1; msg = 0; typing = 0; shaping = 0;
    load();
}

static void small_button(int x, int y, int w, const char *s, u8 bg)
{
    gfx_button(x, y, w, 12, s, bg);
}

void paint_draw(int x, int y, int w, int h)
{
    (void)w; (void)h;
    gfx_frame(x + CANVAS_X - 1, y + CANVAS_Y - 1, PW * 2 + 2, PH * 2 + 2, BLACK);
    for (int j = 0; j < PH; j++) {                           /* соседние точки одного цвета — одним куском */
        u16 row[PW];
        for (int i = 0; i < PW; i++) { u16 t = top[j * PW + i]; row[i] = t != CLEAR ? t : layer0[j * PW + i]; }
        for (int i = 0; i < PW; ) {
            int run = 1;
            while (i + run < PW && row[i + run] == row[i]) run++;
            gfx_rect(x + CANVAS_X + i * 2, y + CANVAS_Y + j * 2, run * 2, 2, row[i]);
            i += run;
        }
    }
    small_button(x + TOOLS_X, y + 130, TW, tool_names[T_GRAD], tool == T_GRAD ? GREEN : BLUE);   /* слои и переход */
    small_button(x + TOOLS_X2, y + 130, TW, layer ? "Layer 2" : "Layer 1", layer ? COLOR_ORANGE : BROWN);
    small_button(x + TOOLS_X, y + 145, TW, "Merge", top_used ? BLUE : DARKGRAY);
    gfx_text(x + TOOLS_X, y + 162, layer ? "Top layer" : "Bottom layer", DARKGRAY);
    small_button(x + TOOLS_X, y + 188, TW * 2 + 4, T("Pipette"), BLUE);   /* (4.7) цвет любой точки экрана */
    gfx_frame(x + 302, y + PAL_Y + 3, 12, 12, BLACK);        /* второй цвет (начало перехода) */
    gfx_rect(x + 303, y + PAL_Y + 4, 10, 10, color2);
    for (int t = 0; t < 5; t++)                              /* инструменты: первая колонка */
        small_button(x + TOOLS_X, y + 2 + t * 15, TW, tool_names[t], t == tool ? GREEN : BLUE);
    for (int t = 5; t < 8; t++)                              /* вторая колонка: Spray, Erase, Select */
        small_button(x + TOOLS_X2, y + 2 + (t - 5) * 15, TW, tool_names[t], t == tool ? GREEN : BLUE);
    char sz[40];
    ksprintf(sz, "%s %d", T("Size"), bsize);
    small_button(x + TOOLS_X2, y + 47, TW, sz, BROWN);
    small_button(x + TOOLS_X2, y + 62, TW, filled ? "Solid" : "Outline", filled ? GREEN : DARKGRAY);
    small_button(x + TOOLS_X2, y + 77, TW, "Copy", BLUE);
    small_button(x + TOOLS_X2, y + 92, TW, "Cut", BLUE);
    small_button(x + TOOLS_X2, y + 107, TW, pasting ? "Here" : "Paste", pasting ? RED : BLUE);
    small_button(x + TOOLS_X, y + 82, TW, "Undo", can_undo ? BROWN : DARKGRAY);
    small_button(x + TOOLS_X, y + 97, TW, "New", RED);
    if (sel_on) {                                            /* рамка выделения */
        int x0, y0, x1, y1;
        sel_norm(&x0, &y0, &x1, &y1);
        gfx_frame(x + CANVAS_X + x0 * 2 - 1, y + CANVAS_Y + y0 * 2 - 1, (x1 - x0 + 1) * 2 + 2, (y1 - y0 + 1) * 2 + 2, YELLOW);
    }
    gfx_text(x + TOOLS_X, y + 114, pen ? "PEN" : "P:pen", pen ? RED : DARKGRAY);
    for (int c = 0; c < 48; c++) {                           /* палитра: 2 ряда по 24 */
        int px = x + CANVAS_X + (c % 24) * 10, py = y + PAL_Y + (c / 24) * 9;
        if (pal_color(c) != 0xFFFF) gfx_rect(px, py, 9, 8, pal_color(c));
    }
    char pg[8];                                              /* страницы палитры */
    ksprintf(pg, "%d/4", page + 1);
    small_button(x + 268, y + PAL_Y + 3, 30, pg, BLUE);
    gfx_frame(x + 246, y + PAL_Y - 1, 20, 19, BLACK);        /* выбранный цвет */
    gfx_rect(x + 247, y + PAL_Y, 18, 17, color);
    /* файл */
    gfx_rect(x + CANVAS_X, y + FILE_Y, 130, 12, WHITE);
    gfx_frame(x + CANVAS_X, y + FILE_Y, 130, 12, typing ? RED : DARKGRAY);
    int nl = strlen(name), from = nl > 15 ? nl - 15 : 0;     /* длинное имя — хвост */
    gfx_text(x + CANVAS_X + 3, y + FILE_Y + 2, name + from, BLACK);
    if (typing) gfx_rect(x + CANVAS_X + 3 + (nl - from) * 8, y + FILE_Y + 2, 2, 8, RED);
    small_button(x + 136, y + FILE_Y, 70, "Open", BLUE);
    small_button(x + 210, y + FILE_Y, 80, "Save", GREEN);
    small_button(x + 294, y + FILE_Y, 40, "PNG", BROWN);           /* сохранить и как .png (откроется и на Mac) */
    gfx_text(x + 340, y + FILE_Y + 2, typing ? "Enter=ok" : msg ? msg : "", typing ? RED : BLACK);
}

/* Координаты окна -> точка картинки. 0 — мимо холста */
static int to_pic(int x, int y, int *px, int *py)
{
    *px = (x - CANVAS_X) / 2;
    *py = (y - CANVAS_Y) / 2;
    return x >= CANVAS_X && y >= CANVAS_Y && *px < PW && *py < PH;
}

static void put(int px, int py)
{
    int c = tool == T_ERASE ? (layer ? CLEAR : WHITE) : color;
    if (layer) top_used = 1;
    int off = bsize / 2;                                   /* кисть — квадрат bsize x bsize вокруг точки */
    for (int j = 0; j < bsize; j++)
        for (int i = 0; i < bsize; i++) {
            int x = px - off + i, y = py - off + j;
            if (x >= 0 && y >= 0 && x < PW && y < PH) pic[y * PW + x] = c;
        }
}

/* Распылитель: горсть случайных точек вокруг (px, py) */
static void spray(int px, int py)
{
    static unsigned seed = 12345;
    int r = 2 + bsize * 2;
    for (int n = 0; n < 6 + bsize * 3; n++) {
        seed = seed * 1103515245 + 12345;
        int dx = (int)((seed >> 16) % (2 * r + 1)) - r;
        seed = seed * 1103515245 + 12345;
        int dy = (int)((seed >> 16) % (2 * r + 1)) - r;
        if (dx * dx + dy * dy > r * r) continue;
        int x = px + dx, y = py + dy;
        if (x >= 0 && y >= 0 && x < PW && y < PH) pic[y * PW + x] = color;
    }
}

/* Выделенный прямоугольник по порядку: x0<=x1, y0<=y1 */
static void sel_norm(int *x0, int *y0, int *x1, int *y1)
{
    *x0 = sel_x0 < sel_x1 ? sel_x0 : sel_x1; *x1 = sel_x0 < sel_x1 ? sel_x1 : sel_x0;
    *y0 = sel_y0 < sel_y1 ? sel_y0 : sel_y1; *y1 = sel_y0 < sel_y1 ? sel_y1 : sel_y0;
}

static void do_copy(int cut)
{
    int x0, y0, x1, y1;
    if (!sel_on) { msg = "Select first"; return; }
    sel_norm(&x0, &y0, &x1, &y1);
    clip_w = x1 - x0 + 1; clip_h = y1 - y0 + 1;
    for (int j = 0; j < clip_h; j++) for (int i = 0; i < clip_w; i++) clip[j * clip_w + i] = pic[(y0 + j) * PW + x0 + i];
    if (cut) {
        snapshot();
        for (int j = y0; j <= y1; j++) for (int i = x0; i <= x1; i++) pic[j * PW + i] = layer ? CLEAR : WHITE;
    }
    msg = cut ? "Cut" : "Copied";
}

static void do_paste(int x0, int y0)
{
    if (!clip_w) { msg = "Nothing copied"; return; }
    snapshot();
    for (int j = 0; j < clip_h; j++)
        for (int i = 0; i < clip_w; i++)
            if (x0 + i < PW && y0 + j < PH) pic[(y0 + j) * PW + x0 + i] = clip[j * clip_w + i];
    msg = "Pasted";
}

/* Линия (алгоритм Брезенхема) */
static void line(int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put(x0, y0);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void shape(int x0, int y0, int x1, int y1)
{
    if (tool == T_LINE) { line(x0, y0, x1, y1); return; }
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (tool == T_RECT) {
        if (filled) { int t = bsize; bsize = 1; for (int y = y0; y <= y1; y++) line(x0, y, x1, y); bsize = t; return; }
        line(x0, y0, x1, y0); line(x0, y1, x1, y1);
        line(x0, y0, x0, y1); line(x1, y0, x1, y1);
        return;
    }
    if (filled) {                                            /* закрашенный овал: строка за строкой */
        int t = bsize; bsize = 1;
        int rx = x1 - x0, ry = y1 - y0;
        for (int y = y0; y <= y1; y++) {
            int dy2 = 2 * y - (y0 + y1);                     /* от -ry до +ry (удвоенное) */
            int span = ry ? isqrt(rx * rx * (ry * ry - dy2 * dy2) / (ry * ry)) : rx;
            int cx2 = x0 + x1;
            for (int x = (cx2 - span + 1) / 2; x <= (cx2 + span) / 2; x++) put(x, y);
        }
        bsize = t;
        return;
    }
    /* овал, вписанный в прямоугольник: точки по углу 0..360 */
    int cx2 = x0 + x1, cy2 = y0 + y1, rx = x1 - x0, ry = y1 - y0;   /* удвоенные — чтобы без дробей */
    int px = -1, py = 0;
    for (int a = 0; a <= 360; a += 3) {
        int x = (cx2 + rx * icos(a) / 256 + 1) / 2, y = (cy2 + ry * isin(a) / 256 + 1) / 2;
        if (px >= 0) line(px, py, x, y);
        px = x; py = y;
    }
}

/* Заливка: от точки закрашиваем отрезками по строкам (так нужен маленький список, а не вся картинка) */
static void fill(int x, int y)
{
    static u32 st[2048];
    u16 from = pic[y * PW + x];
    if (from == color) return;
    if (layer) top_used = 1;
    int sp = 0;
    st[sp++] = y << 16 | x;
    while (sp) {
        u32 v = st[--sp];
        int cy = v >> 16, cx = v & 0xFFFF;
        if (pic[cy * PW + cx] != from) continue;
        int lx = cx, rx = cx;
        while (lx > 0 && pic[cy * PW + lx - 1] == from) lx--;
        while (rx < PW - 1 && pic[cy * PW + rx + 1] == from) rx++;
        for (int i = lx; i <= rx; i++) pic[cy * PW + i] = color;
        for (int ny = cy - 1; ny <= cy + 1; ny += 2) {       /* строки выше и ниже: начало каждого куска того же цвета */
            if (ny < 0 || ny >= PH) continue;
            for (int i = lx; i <= rx; i++)
                if (pic[ny * PW + i] == from && (i == lx || pic[ny * PW + i - 1] != from) && sp < 2048) st[sp++] = ny << 16 | i;
        }
    }
}

/* Переход цвета: от точки (x0,y0) цветом color2 к (x1,y1) цветом color — на весь слой или в выделении */
static void gradient(int x0, int y0, int x1, int y1)
{
    u32 a = gfx_rgb(color2), b = gfx_rgb(color);
    int ar = a >> 16 & 255, ag = a >> 8 & 255, ab = a & 255, br = b >> 16 & 255, bg = b >> 8 & 255, bb = b & 255;
    int dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    if (!len2) len2 = 1;
    int fx0 = 0, fy0 = 0, fx1 = PW - 1, fy1 = PH - 1;
    if (sel_on) sel_norm(&fx0, &fy0, &fx1, &fy1);
    for (int y = fy0; y <= fy1; y++)
        for (int x = fx0; x <= fx1; x++) {
            int t = ((x - x0) * dx + (y - y0) * dy) * 256 / len2;    /* где точка между началом и концом: 0..256 */
            if (t < 0) t = 0;
            if (t > 256) t = 256;
            pic[y * PW + x] = rgb_dither(ar + (br - ar) * t / 256, ag + (bg - ag) * t / 256, ab + (bb - ab) * t / 256, x, y);
        }
    if (layer) top_used = 1;
}

static void snapshot(void)
{
    memcpy(undo_pic, pic, PIC_BYTES);    /* для Ctrl+Z (у слоя, на котором рисуем) */
    if (layer) top_used = 1;
    can_undo = 1;
    msg = 0;
}

static void undo(void)
{
    if (can_undo) { memcpy(pic, undo_pic, PIC_BYTES); can_undo = 0; msg = "Undone"; }
    last_x = -1;
    shaping = pending = 0;
}

static int in(int x, int y, int bx, int by, int bw, int bh) { return x >= bx && y >= by && x < bx + bw && y < by + bh; }

void paint_click(int x, int y)
{
    int px, py;
    typing = 0;
    if (to_pic(x, y, &px, &py)) {
        if (pending && tool >= T_LINE && tool <= T_OVAL) {  /* второй щелчок — конец фигуры */
            memcpy(pic, undo_pic, PIC_BYTES);
            shape(start_x, start_y, px, py);
            pending = 0;
            msg = 0;
            desk_redraw();
            return;
        }
        if (pasting) { do_paste(px, py); pasting = 0; desk_redraw(); return; }
        if (tool == T_SELECT) { sel_on = 1; sel_x0 = sel_x1 = px; sel_y0 = sel_y1 = py; shaping = 1; moved = 0; msg = 0; desk_redraw(); return; }
        snapshot();
        if (tool == T_PEN || tool == T_ERASE) { put(px, py); last_x = px; last_y = py; }
        else if (tool == T_SPRAY) { spray(px, py); last_x = px; }
        else if (tool == T_FILL) fill(px, py);
        else if (tool == T_GRAD) { shaping = 1; moved = 0; start_x = px; start_y = py; }
        else { shaping = 1; moved = 0; start_x = px; start_y = py; put(px, py); }
    }
    pending = 0;
    for (int t = 0; t < 5; t++) if (in(x, y, TOOLS_X, 2 + t * 15, TW, 12)) { tool = t; pen = 0; }
    for (int t = 5; t < 8; t++) if (in(x, y, TOOLS_X2, 2 + (t - 5) * 15, TW, 12)) { tool = t; pen = 0; if (t != T_SELECT) sel_on = 0; }
    if (in(x, y, TOOLS_X2, 47, TW, 12)) bsize = bsize % 4 + 1;
    if (in(x, y, TOOLS_X2, 62, TW, 12)) filled = !filled;
    if (in(x, y, TOOLS_X2, 77, TW, 12)) do_copy(0);
    if (in(x, y, TOOLS_X2, 92, TW, 12)) do_copy(1);
    if (in(x, y, TOOLS_X2, 107, TW, 12)) { if (clip_w) { pasting = 1; msg = "Click to paste"; } else msg = "Nothing copied"; }
    if (in(x, y, TOOLS_X, 130, TW, 12)) { tool = T_GRAD; pen = 0; }
    if (in(x, y, TOOLS_X2, 130, TW, 12)) { layer = !layer; pic = layer ? top : layer0; can_undo = 0; msg = layer ? "Top layer" : "Bottom layer"; }
    if (in(x, y, TOOLS_X, 145, TW, 12) && top_used) {        /* слить слои: верхний — на нижний */
        for (int i = 0; i < PW * PH; i++) if (top[i] != CLEAR) { layer0[i] = top[i]; top[i] = CLEAR; }
        top_used = 0; layer = 0; pic = layer0; can_undo = 0; msg = "Merged";
    }
    if (in(x, y, TOOLS_X, 188, TW * 2 + 4, 12)) { int r, g, b; if (pipette(&r, &g, &b)) { color2 = color; color = rgb16(r, g, b); } }
    if (in(x, y, TOOLS_X, 82, TW, 12)) undo();
    if (in(x, y, TOOLS_X, 97, TW, 12)) { snapshot(); clear_pic(); }
    for (int c = 0; c < 48; c++)
        if (in(x, y, CANVAS_X + (c % 24) * 10, PAL_Y + (c / 24) * 9, 9, 8) && pal_color(c) != 0xFFFF && pal_color(c) != color) { color2 = color; color = pal_color(c); }
    if (in(x, y, 268, PAL_Y + 3, 30, 12)) page = (page + 1) % 4;      /* ещё цвета */
    if (in(x, y, CANVAS_X, FILE_Y, 130, 12)) typing = 1;
    if (in(x, y, 136, FILE_Y, 70, 12)) { can_undo = 0; load(); }
    if (in(x, y, 210, FILE_Y, 80, 12)) save();
    if (in(x, y, 294, FILE_Y, 40, 12)) save_png();
    desk_redraw();
}

void paint_drag(int x, int y)
{
    int px, py;
    if (!to_pic(x, y, &px, &py)) { if (tool == T_PEN || tool == T_ERASE) last_x = -1; return; }
    if (tool == T_SELECT) { if (shaping) { sel_x1 = px; sel_y1 = py; } }
    else if (tool == T_PEN || tool == T_ERASE) {
        if (last_x < 0) { snapshot(); put(px, py); }
        else line(last_x, last_y, px, py);
        last_x = px; last_y = py;
    } else if (tool == T_SPRAY) spray(px, py);
    else if (shaping) {                    /* фигура "тянется" за мышью */
        if (px != start_x || py != start_y) moved = 1;
        memcpy(pic, undo_pic, PIC_BYTES);
        if (tool == T_GRAD) gradient(start_x, start_y, px, py); else shape(start_x, start_y, px, py);
    }
    desk_redraw();
}

void paint_release(void)
{
    if (!pen) last_x = -1;
    if (tool == T_SELECT) { shaping = 0; return; }
    if (shaping && !moved && tool != T_GRAD) { pending = 1; msg = "2nd click"; }   /* не тянули — ждём второй щелчок */
    shaping = 0;
}

int paint_pen(void) { return pen && !typing; }

int paint_key(int k)
{
    if (typing) {                       /* набираем имя файла */
        int l = strlen(name);
        if (k == '\n') typing = 0;
        else if (k == '\b') { if (l) name[l - 1] = 0; }
        else if (k > ' ' && k < 127 && l < (int)sizeof(name) - 1) { name[l] = k; name[l + 1] = 0; }
        else return 0;
        desk_redraw();
        return 1;
    }
    if (k == 'p' || k == 'P') {         /* перо вверх / вниз */
        pen = !pen;                     /* перо вниз: стрелки рисуют текущим инструментом */
        last_x = -1;
        desk_redraw();
        return 1;
    }
    if (k >= '1' && k <= '9') { tool = k - '1'; if (tool != T_SELECT) sel_on = 0; desk_redraw(); return 1; }   /* 1..8 — инструмент */
    if (k == 26) { undo(); desk_redraw(); return 1; }   /* Ctrl+Z */
    if (k == 19) { save(); desk_redraw(); return 1; }   /* Ctrl+S — сохранить */
    if (k == 5) { save_png(); desk_redraw(); return 1; }  /* Ctrl+E — сохранить как PNG */
    if (k == 3) { do_copy(0); desk_redraw(); return 1; }               /* Ctrl+C */
    if (k == 24) { do_copy(1); desk_redraw(); return 1; }              /* Ctrl+X */
    if (k == 22) { if (clip_w) { pasting = 1; msg = "Click to paste"; } desk_redraw(); return 1; }   /* Ctrl+V */
    if (k == '[' || k == ']') { bsize = k == ']' ? (bsize < 4 ? bsize + 1 : 4) : (bsize > 1 ? bsize - 1 : 1); desk_redraw(); return 1; }
    return 0;
}
