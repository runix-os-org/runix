/* ============================================================
   desk.c — RuniDesk: рабочий стол и оконный менеджер.

   Как устроен кадр:
     1. фон (переход цветов, обои, иконки) рисуется один раз
        в bg и потом просто копируется — это быстро;
     2. поверх — окна, от нижнего к верхнему;
     3. панель задач и меню;
     4. gfx_present() показывает кадр, сверху — указатель мыши.

   Окна хранятся в массиве wins[] по порядку "снизу вверх":
   последнее — верхнее (активное). Щелчок по окну поднимает
   его наверх, за заголовок окно можно перетаскивать.

   Приложения описаны в таблице apps[] внизу файла.
   ============================================================ */
#include "runix.h"
char tube_title[12] = "YouTube";               /* (4.4) окно YouTube (tube.c) */

#define MAX_WINS  12
#define GRAY2 LIGHTGRAY               /* пустой стол: кнопка чуть светлее фона панели */
/* Крупный интерфейс (Settings -> Big font): заголовки и меню — буквами 8x16 */
static int big_ui(void) { return fs_setting_get(SET_BIGFONT) == 1; }

/* Темы оформления целиком: фон стола (vga.c), заголовки, панель, меню.
   0 Runix 3.0 (с 3.0: плоский синий заголовок, круглые кнопки, тёмная панель),
   1 Лес (зелёная), 2 Ночь (тёмная), 3 Закат (красная), 4 Windows 95, 5 Океан,
   6 Конфета (розовая), 7 Графит (серая), 8 Классика (прежняя синяя), 9 Светлая (с 3.6) */
/* (4.1) 10 — своя тема (цвета в настройках SET_MYTHEME); (4.4) 11..13 — шалфей, песок, сланец; (4.7) 14 Frutiger Aero, 15 Gnome */
static int theme;
static u16 my_rgb(int o) { return rgb_color(fs_setting_get(SET_MYTHEME + o), fs_setting_get(SET_MYTHEME + o + 1), fs_setting_get(SET_MYTHEME + o + 2)); }
u16 ui_acc;                                  /* (4.7) цвет от обоев (comfort.c); 0 — цвета темы */
static u16 ui_title(void)
{
    if (ui_acc) return ui_acc;
    switch (theme % THEMES) {
    case 0: return rgb_color(41, 98, 255); case 8: return BLUE;
    case 1: return GREEN; case 2: return MAGENTA; case 3: return RED;
    case 4: return rgb_color(0, 0, 128); case 5: return rgb_color(0, 102, 153); case 6: return rgb_color(204, 51, 128);
    case 9: return rgb_color(30, 100, 200);
    case 10: return my_rgb(0);
    case 11: return rgb_color(92, 120, 98); case 12: return rgb_color(150, 118, 80); case 13: return rgb_color(70, 86, 104);
    case 14: return RGBX(36, 124, 206); case 15: case 16: return RGBX(233, 84, 32);
    default: return rgb_color(76, 76, 76);
    }
}
static u16 ui_title2(void)                    /* второй цвет заголовка: переход слева направо */
{
    switch (ui_acc ? 99 : theme % THEMES) {
    case 0: return rgb_color(41, 98, 255);           /* 3.0: плоский, без перелива */
    case 4: return rgb_color(0, 0, 128); case 14: return RGBX(70, 196, 150); case 5: return rgb_color(51, 178, 178); case 6: return rgb_color(255, 153, 204);
    case 7: return rgb_color(153, 153, 153);
    default: { u32 c = gfx_rgb(ui_title()); int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
               return rgb_color(r + (255 - r) / 3, g + (255 - g) / 3, b + (255 - b) / 3); }
    }
}
static u16 ui_button(void)
{
    if (ui_acc) return ui_acc;
    switch (theme % THEMES) {
    case 0: return rgb_color(41, 98, 255); case 8: return GREEN;
    case 4: return ui_title(); case 14: return RGBX(30, 132, 214); case 5: return rgb_color(0, 153, 153); case 6: return rgb_color(230, 76, 153); case 7: return rgb_color(102, 102, 102);
    case 9: return rgb_color(30, 110, 210);
    case 10: return my_rgb(3);
    case 11: return rgb_color(110, 140, 112); case 12: return rgb_color(176, 140, 96); case 13: return rgb_color(90, 108, 128);
    default: return ui_title();                     /* (4.4) кнопки — в цвет заголовков */
    }
}
static u16 ui_panel(void)  { int t = theme % THEMES; return t == 0 || t == 2 || t == 7 || t >= 15 || (t == 10 && fs_setting_get(SET_MYTHEME + 12) == 1) ? DARKGRAY : LIGHTGRAY; }
/* (4.7) части панели: чернила, кнопка (down — нажата), фон */
static u16 ink(void) { return gfx_style == ST_GNOME ? WHITE : BLACK; }
static u16 pbtn(int x, int y, int w, int h, int r, u16 c, int down)     /* ответ — цвет букв на ней */
{
    if (gfx_style == ST_95) {
        gfx_rect(x, y, w, h, down ? RGBX(224, 224, 224) : LIGHTGRAY);
        gfx_bevel(x, y, w, h, down);
        return BLACK;
    }
    gfx_round(x, y, w, h, r, c);
    if (gfx_style == ST_AERO) gfx_gloss(x, y, w, h);
    return WHITE;
}
static void panel_fill(int x, int y, int w, int h)
{
    gfx_rect(x, y, w, h, gfx_style == ST_GNOME ? RGBX(28, 26, 30) : ui_panel());
    if (gfx_style != ST_AERO) return;
    gfx_vgrad(x, y, w, h / 2, RGBX(214, 240, 252), RGBX(150, 210, 244));
    gfx_vgrad(x, y + h / 2, w, h - h / 2, RGBX(104, 186, 234), RGBX(150, 226, 214));
}
/* полоса сверху (Gnome): часы посередине, поэтому значки — ближе к правому краю */
#define BAR_R (panel_vert == 2 ? WORK_W + 40 : SCREEN_W)
int bar_clock(void)
{
    if (panel_vert != 2) return SCREEN_W - 44;
    int x = (SCREEN_W - 40) / 2 - PANEL_VW, m = BAR_R - 440;
    return x > m ? m : x;
}
static int ui_dark(void)   { return fs_setting_get(SET_DARK) || theme % THEMES == 2; }   /* "Ночь" — тёмные окна */
/* заголовок окна: плавный переход двух цветов темы */
static void title_fill(int x, int y, int w, int h)
{
    u32 a = gfx_rgb(ui_title()), b = gfx_rgb(ui_title2());
    int ar = a >> 16 & 255, ag = a >> 8 & 255, ab = a & 255, br = b >> 16 & 255, bg_ = b >> 8 & 255, bb = b & 255;
    for (int i = 0; i < w; i++) {
        int r = ar + (br - ar) * i / (w > 1 ? w - 1 : 1), g = ag + (bg_ - ag) * i / (w > 1 ? w - 1 : 1), bl = ab + (bb - ab) * i / (w > 1 ? w - 1 : 1);
        for (int j = 0; j < h; j++) gfx_pixel(x + i, y + j, rgb_dither(r, g, bl, i, j));
    }
}
#define TITLE_H   (big_ui() ? 18 : 14)
#define TB_Y(w)   ((w)->y + (TITLE_H - 7) / 2)     /* где кнопки заголовка (x, развернуть, свернуть) */
#define ICON_COLS ((WORK_W - 8) / 70)   /* сколько иконок в ряду: 4 на экране 320, 9 — на 640 */

struct window {
    int app; int x, y, w, h;
    int minimized;              /* свёрнуто: не рисуется, осталась кнопка на панели */
    int maximized, ox, oy;      /* развёрнуто на весь экран; ox, oy — где было */
    int snapped, sx, sy, sw, sh; /* прижато к половине экрана (1 — слева, 2 — справа); s* — как было */
    int full;                   /* (4.7) игра: развёрнута без панелей и заголовка, на весь экран */
    short fx, fy, fw, fh;       /* (4.7) экран сузился (панель сбоку): куда окно подвинули; где было — в s* (окно ведь не прижато) */
};
#define SEARCH_W (SCREEN_W >= 1000 ? 130 : 78)              /* (4.5) поле поиска на панели */
#define TASK_X0 (62 + SEARCH_W + 4)                            /* первая кнопка окна */
static char search_q[32];                                       /* (4.5) что набрано в поле поиска */
static int search_typing;
static void search_field(const char *q, int typing);
#define TASK_BUTTONS ((SCREEN_W - 292 - SEARCH_W - 4) / 49 > MAX_WINS ? MAX_WINS : (SCREEN_W - 292 - SEARCH_W - 4) / 49)   /* (4.4) +30: громкость и яркость */   /* кнопок окон на панели */

/* Четыре рабочих стола: у каждого свой список окон. Весь остальной код
   работает с "текущим" столом через эти два имени. */
#define WORKSPACES 4
static struct window ws_wins[WORKSPACES][MAX_WINS];
static int ws_n[WORKSPACES];
int cur_ws;
void switch_ws(int n);
#define wins  (ws_wins[cur_ws])
#define nwins (ws_n[cur_ws])
static u16 bg_small[320 * 200];         /* фон для экрана 320x200; для 640x480 — HIRES_BG */
static struct surface bg;
static u16 icon_pix[32 * 24];

/* Файлы и папки на столе — это содержимое папки Desktop пользователя */
#define DESK_ITEMS 24
static struct fs_item ditems[DESK_ITEMS];
static int nditems;
char desk_dir[48];

static void desk_dir_init(void)
{
    const char *n = user_name();
    if (n[0]) ksprintf(desk_dir, "/home/%s/Desktop", n);
    else ksprintf(desk_dir, "/Desktop");
    u32 sz;
    if (fs_ready() && fs_stat(desk_dir, &sz) != 2) fs_mkdir(desk_dir);
}

static void desk_scan(void)
{
    nditems = fs_ready() ? fs_list(desk_dir, ditems, DESK_ITEMS) : 0;
    if (nditems < 0) nditems = 0;
    int k = 0;                                      /* файлы с точки в начале имени (.wallpaper) — скрытые */
    for (int i = 0; i < nditems; i++) if (ditems[i].name[0] != '.') ditems[k++] = ditems[i];
    nditems = k;
}

/* Экран мог смениться (640x480 <-> 320x200): подогнать фон и окна */
static void fit_screen(void)
{
    bg.p = vga_hires() ? vga_hires_bg() : bg_small; bg.e = screen.e ? DEEP_AT(1) : 0;
    bg.w = SCREEN_W; bg.h = SCREEN_H;
    for (int s = 0; s < WORKSPACES; s++)            /* окна — внутрь нового экрана */
        for (int i = 0; i < ws_n[s]; i++) {
            struct window *w = &ws_wins[s][i];
            int whole = w->maximized || w->snapped;
            if (!whole && w->fw && w->x == w->fx && w->y == w->fy && w->w == w->fw && w->h == w->fh) { w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh; }   /* само окно не трогали — вернуть на место */
            int ax = w->x, ay = w->y, aw = w->w, ah = w->h;
            w->fw = 0;
            if (w->maximized) { w->w = WORK_W; w->h = TASKBAR_Y; }
            if (w->w > WORK_W) w->w = WORK_W;
            if (w->h > TASKBAR_Y) w->h = TASKBAR_Y;
            if (w->x + w->w > WORK_W) w->x = WORK_W - w->w;
            if (w->y + w->h > TASKBAR_Y) w->y = TASKBAR_Y - w->h;
            if (w->x < 0) w->x = 0;
            if (w->y < 0) w->y = 0;
            if (!whole && (w->x != ax || w->y != ay || w->w != aw || w->h != ah)) { w->sx = ax; w->sy = ay; w->sw = aw; w->sh = ah; w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h; }
        }
}

static struct surface icon_s = { icon_pix, 32, 24 };

static int wallpaper;
int bg_dirty;
static int dirty, leave, menu_open;
static int switch_req;                             /* (4.1) меню "Switch user" */
static int drag_win = -1, drag_dx, drag_dy, content_drag;
static int drag_zone, drag_sx, drag_sy, drag_px0;   /* куда прилипнет окно (0 — никуда); где было до перетаскивания */
static int icon_press = -1, icon_dragging, icon_px, icon_py;   /* перетаскивание значка */
static char fdrag_path[FS_PATH_MAX];                           /* перетаскивание файла из окна Files */
static int switching, switch_sel;                             /* Alt+Tab: показан список; какое окно выбрано */
static int fdrag_press, fdrag_on, fdrag_x0, fdrag_y0, fdrag_cx, fdrag_cy;
static int resize_win = -1;                                    /* изменение размера окна */
static int last_minute = -1;

static int cur_px, cur_py;        /* где указатель (для desk_flush) */

/* Settings: включили/выключили крупный шрифт — окна чуть выше/ниже */
void desk_bigfont_changed(int was_big)
{
    int d = (big_ui() ? 18 : 11) - (was_big ? 18 : 11);
    for (int sw = 0; sw < WORKSPACES; sw++)
        for (int i = 0; i < ws_n[sw]; i++) if (!ws_wins[sw][i].maximized) ws_wins[sw][i].h += d;
    bg_dirty = dirty = 1;
}

/* Settings: сменить размер экрана */
void desk_set_res(int r)
{
    if (!vga_set_res(r)) { notify("Needs more memory (or video memory)"); return; }
    fs_setting_set(SET_RES, r);
    fit_screen();
    bg_dirty = dirty = 1;
}

int desk_undo_ready;            /* Ctrl+Z в консоли вернёт на стол */
int desk_start_terminal;        /* открыть Terminal при входе */

extern const struct app apps[];
extern const int app_count;

/* ------------------------------------------------------------
   То, чем пользуются приложения
   ------------------------------------------------------------ */
void desk_redraw(void) { dirty = 1; }
static int chrome_ask;                              /* браузер только что открыли */
int find_window(int app);
static void close_window(int i);
/* (3.3) закрыть окно программы (Руни: "закрой его"). 1 — было открыто */
int desk_close_app(int app) { int i = find_window(app); if (i < 0) return 0; close_window(i); dirty = 1; return 1; }
void desk_bg_changed(void) { bg_dirty = dirty = 1; }   /* фон стола нарисовать заново (обои изменились) */
void desk_exit(void)   { leave = 1; }
int  desk_theme(void)  { return theme; }
int  desk_wallpaper(void) { return wallpaper; }

/* Картинка как обои: запоминаем путь в файле .wallpaper рядом с папкой Desktop */
static void wall_path_file(char *out) { ksprintf(out, "%s/.wallpaper", desk_dir); }

/* Фон экрана входа и блокировки (Settings > Display > Login screen) */
void desk_lock_background(void)
{
    int v = fs_setting_get(SET_LOCK_WALL), H = SCREEN_H;
    for (int y = 0; y < H; y++) gfx_rect(0, y, SCREEN_W, 1, gfx_bg_color(y * TASKBAR_Y / H));
    if (v == 1) return;
    int n = v == 0 ? fs_setting_get(SET_WALL) : v - 2;
    if (n < 0 || n >= WALL_COUNT || (n == 7 && !wall_has_picture())) n = 0;
    if (n == 2) n = 3;   /* картинку до входа не знаем */
    extern int wall_full;
    wall_full = 1; wall_draw(n); wall_full = 0;
}

/* Раз за включение: через 8 секунд тихо спросить Mac о новой версии */
#define NOTE_UPD "A new version of Runix is out"      /* (4.7) у этого уведомления есть кнопка */
static int upd_started;
static u32 upd_at;                                  /* (4.6) раз в сутки: список отозванных сертификатов */
static void upd_task(void)
{
    sleep_ms(8000);
    fs_system_task(task_current());                 /* список лежит в /etc/ssl: пишет система, а не пользователь */
    if (kbd_op(KBD_UPD, 2, 0)) notify(NOTE_UPD);
    kbd_op(KBD_DAILY, 0, 0);
}

void desk_wallpaper_from(const char *path)
{
    if (!wall_set_picture(path)) { notify("Can not use this picture"); return; }
    char f[FS_PATH_MAX];
    wall_path_file(f);
    fs_write_file(f, path, strlen(path));
    desk_set_look(theme, 7);
    notify("New wallpaper set");
}

void desk_set_look(int new_theme, int new_wall)
{
    if (new_wall == 7 && !wall_has_picture()) new_wall = 0;     /* картинки нет — пропустить этот пункт */
    if (new_wall == 2) new_wall = 3;                             /* 3.1: обоев Ball нет */
    int was = theme;
    theme = new_theme % THEMES;
    wallpaper = new_wall;
    vga_palette(theme);
    fs_setting_set(SET_THEME, theme);
    fs_setting_set(SET_WALL, wallpaper);
    if (was != theme && vga_is_graphics()) desk_apply_panel();         /* (4.7) у Gnome панель своя */
    bg_dirty = dirty = 1;
}

/* На время уйти в текстовый режим (редактор, игры...) и вернуться */
static void (*saved_hook)(char);
void desk_leave_graphics(void)
{
    saved_hook = putch_hook;
    putch_hook = 0;
    gfx_shift = gfx_xshift = panel_vert = 0;
    vga_text();
}
void desk_return_graphics(void)
{
    vga_graphics(theme);
    sysfont_load();                     /* сглаженный системный шрифт (/sys/font.ttf) */
    desk_apply_panel();
    putch_hook = saved_hook;
    bg_dirty = dirty = 1;
}

/* Окно приложения: где его содержимое (без рамки и заголовка) */
int desk_full_on;                                    /* (4.7) игра на весь экран: панелей и заголовка нет */
static int full_bar; static u32 full_t;              /* мышь у верхнего края — показать заголовок; когда развернули (подсказка про Esc) */
static int game_app(int a) { return a == APP_TEXTWIN || a == APP_G3D || a == APP_DUEL || (a >= APP_PROG0 && !pwin_is_ext(a - APP_PROG0)); }
static void content_rect(struct window *w, int *x, int *y, int *cw, int *ch)
{
    if (desk_full_on && w->full && w == &wins[nwins - 1]) { *x = *y = 0; *cw = SCREEN_W; *ch = SCREEN_H; return; }
    *x = w->x + 2; *y = w->y + TITLE_H + 1;
    *cw = w->w - 4; *ch = w->h - TITLE_H - 3;
}

/* ------------------------------------------------------------
   Увеличение. Почти все окна нарисованы под свой размер (кнопки
   калькулятора, вкладки настроек...). Когда окно развернули или
   растянули, его содержимое рисуется в отдельную картинку
   обычного размера, а она растягивается на всё окно.
   Терминал и браузер сами умеют занять больше места.
   ------------------------------------------------------------ */
#define ZOOM_MAX (400 * 280)
static u16 zoom_buf[ZOOM_MAX];
u16 *desk_scratch(void) { return zoom_buf; }     /* временная картинка (обои рисуются в неё) */
static struct surface zoom_s = { zoom_buf, 0, 0 };

static int adaptive(int app) { return app == APP_TERMINAL || app == APP_BROWSER || app == APP_READER || app >= APP_PROG0; }   /* окна программ растягивают картинку сами (pwin.c) */

/* Во сколько раз (x256) увеличено содержимое; ox, oy — отступ картинки */
static int win_zoom(struct window *w, int *bw, int *bh, int *ox, int *oy)
{
    int x, y, cw, ch;
    content_rect(w, &x, &y, &cw, &ch);
    *bw = apps[w->app].w - 4; *bh = apps[w->app].h - 11 - 3;                     /* обычный размер — с маленьким заголовком */
    *ox = *oy = 0;
    if (adaptive(w->app) || *bw <= 0 || *bh <= 0 || *bw * *bh > ZOOM_MAX) return 256;
    int s = cw * 256 / *bw, s2 = ch * 256 / *bh;
    if (s2 < s) s = s2;
    if (s < 256 + 24) return 256;                   /* почти не увеличено */
    if (s >= 512) s = s / 256 * 256;                /* в 2, 3... раза — буквы ровнее */
    *ox = (cw - *bw * s / 256) / 2;
    *oy = (ch - *bh * s / 256) / 2;
    return s;
}

/* Точка экрана -> точка внутри содержимого окна (с учётом увеличения).
   0 — мимо картинки. */
static int to_local(struct window *w, int px, int py, int *lx, int *ly)
{
    int x, y, cw, ch, bw, bh, ox, oy;
    content_rect(w, &x, &y, &cw, &ch);
    int s = win_zoom(w, &bw, &bh, &ox, &oy);
    *lx = px - x; *ly = py - y;
    if (s == 256) return 1;
    *lx = (*lx - ox) * 256 / s; *ly = (*ly - oy) * 256 / s;
    return *lx >= 0 && *ly >= 0 && *lx < bw && *ly < bh;
}

int desk_has_window(int app) { return find_window(app) >= 0; }   /* (3.6) для модуля ext2 */
int find_window(int app)
{
    for (int i = 0; i < nwins; i++) if (wins[i].app == app) return i;
    return -1;
}

static void to_front(int i)
{
    struct window w = wins[i];
    for (int k = i; k < nwins - 1; k++) wins[k] = wins[k + 1];
    wins[nwins - 1] = w;
}

/* ------------------------------------------------------------
   Анимация: рамка за 6 кадров плавно переезжает из одного
   прямоугольника в другой (окно открывается, сворачивается в
   панель задач, разворачивается). Выключается в Settings.
   ------------------------------------------------------------ */
int eco_on;                                 /* (4.7) экономный режим (comfort.c) */
static int hov_win = -1;                    /* над кнопкой какого окна стоит стрелка */
static int super_quiet;                     /* 1 — без анимации (восстанавливаем сеанс) */
static void render(void);
extern int term_pct;                                /* term.c: идёт установка, 0..100 */
static void animate(int x0, int y0, int w0, int h0, int x1, int y1, int w1, int h1)
{
    if (fs_setting_get(SET_ANIM_OFF) || vga_safe || !vga_is_graphics() || super_quiet || eco_on) return;
    int px, py, pb;
    mouse_get(&px, &py, &pb);
    for (int i = 1; i <= 6; i++) {
        int x = x0 + (x1 - x0) * i / 7, y = y0 + (y1 - y0) * i / 7;
        int w = w0 + (w1 - w0) * i / 7, h = h0 + (h1 - h0) * i / 7;
        render();
        gfx_frame(x, y, w, h, WHITE);
        gfx_frame(x + 1, y + 1, w - 2, h - 2, LIGHTBLUE);
        gfx_frame(x + 2, y + 2, w - 4, h - 4, WHITE);
        gfx_present(px, py);
        sleep_ms(12);
    }
    dirty = 1;
}

static void anim_task_button(int i, int *x, int *y, int *w, int *h)
{
    if (panel_vert) { *x = WORK_W + 4; *y = 34 + i * 15; *w = 32; *h = 13; return; }
    *x = TASK_X0 + i * 49; *y = TASKBAR_Y + 2; *w = 48; *h = 13;
}

/* ---------- картинка в картинке: маленькое видео поверх всех окон ----------
   Не окно, а наклейка: рисуется последней, ловит мышь первой.
   Полоска сверху — тащить; [^] — назад в окно Видео; [x] — закрыть. */
static int pip_on, pip_x, pip_y, pip_drag, pip_dx, pip_dy;
#define PIP_W 320
#define PIP_H (180 + 24 + 12)
static int inside(int px, int py, int x, int y, int w, int h);;
static int pip_closing;                             /* окно Видео закрывается ради наклейки: не останавливать */
static void close_window(int i);
void desk_pip(int on)
{
    int vi = find_window(APP_VIDEO);
    if (on) {
        if (!pip_on) { pip_x = WORK_W - PIP_W - 8; pip_y = TASKBAR_Y - PIP_H - 8; }
        pip_on = 1;
        if (vi >= 0) { pip_closing = 1; close_window(vi); pip_closing = 0; }
    } else {
        pip_on = 0;
        if (vi < 0) desk_open(APP_VIDEO);
    }
    dirty = 1;
}
static void pip_draw(void)
{
    if (!pip_on) return;
    gfx_rect(pip_x - 1, pip_y - 1, PIP_W + 2, PIP_H + 2, BLACK);
    gfx_rect(pip_x, pip_y, PIP_W, 12, ui_title());
    gfx_text(pip_x + 4, pip_y + 2, T("Video"), WHITE);
    gfx_rect(pip_x + PIP_W - 24, pip_y + 2, 9, 8, DARKGRAY); gfx_frame(pip_x + PIP_W - 22, pip_y + 3, 5, 5, WHITE);   /* в окно */
    gfx_rect(pip_x + PIP_W - 12, pip_y + 2, 9, 8, RED); gfx_char(pip_x + PIP_W - 11, pip_y + 2, 'x', WHITE);       /* закрыть */
    video_draw(pip_x, pip_y + 12, PIP_W, PIP_H - 12);
}
static int pip_press(int px, int py)                /* 1 — щелчок достался наклейке */
{
    if (!pip_on || !inside(px, py, pip_x, pip_y, PIP_W, PIP_H)) return 0;
    if (py < pip_y + 12) {
        if (px >= pip_x + PIP_W - 12) { pip_on = 0; video_closed(); }
        else if (px >= pip_x + PIP_W - 24) desk_pip(0);
        else { pip_drag = 1; pip_dx = px - pip_x; pip_dy = py - pip_y; }
    } else if (py >= pip_y + PIP_H - 24 && px >= pip_x + PIP_W - 64) {   /* кнопки "в окно" / "во весь экран" */
        int full = px >= pip_x + PIP_W - 34;
        desk_pip(0);
        if (full) desk_maximize_top();
    } else video_click(px - pip_x, py - pip_y - 12);
    dirty = 1;
    return 1;
}

static void close_window(int i)
{
    struct window c = wins[i];
    if (wins[i].app >= APP_PROG0) pwin_close(wins[i].app - APP_PROG0);   /* окно программы — остановить её */
    if (wins[i].app == APP_TEXTWIN) textwin_close();                     /* окно консольной игры — тоже */
    if (wins[i].app == APP_VIDEO && !pip_closing) video_closed();
    if (wins[i].app == APP_VEDIT) x2q(99, 0, 0, 0);
    if (wins[i].app == APP_DUEL) x2q(107, 0, 0, 0);
    if (wins[i].app == APP_G3D) x2q(115, 0, 0, 0);                      /* (4.1) Дуэль: уйти из боя, отпустить порт */                     /* (4.1) Видеоредактор: отдать память */        /* видео: запомнить место, остановить */
    if (wins[i].app == APP_BROWSER) video_inline_stop();                 /* видео на странице — тоже */
    for (int k = i; k < nwins - 1; k++) wins[k] = wins[k + 1];
    nwins--;
    if (!c.minimized) animate(c.x, c.y, c.w, c.h, c.x + c.w / 2 - 8, c.y + c.h / 2 - 6, 16, 12);   /* сжаться в точку */
}

/* Есть ли видимое окно сверху? (свёрнутые лежат в начале списка) */
static int has_top(void) { return nwins && !wins[nwins - 1].minimized; }

int desk_top_app(void) { return has_top() ? wins[nwins - 1].app : -1; }   /* какое окно сверху (для pwin_held) */

static const struct app *top_app(void)
{
    return has_top() ? &apps[wins[nwins - 1].app] : 0;
}

/* Свернуть: окно прячется и уходит в самый низ стопки */
static void minimize(int i)
{
    struct window w = wins[i];
    w.minimized = 1;
    for (int k = i; k > 0; k--) wins[k] = wins[k - 1];
    wins[0] = w;
    int bx, by, bw, bh;
    anim_task_button(0, &bx, &by, &bw, &bh);
    animate(w.x, w.y, w.w, w.h, bx, by, bw, bh);     /* улететь в панель задач */
}

/* Вернуть свёрнутое окно i (из панели задач) */
static void restore_window(int i)
{
    int bx, by, bw, bh;
    anim_task_button(i, &bx, &by, &bw, &bh);
    animate(bx, by, bw, bh, wins[i].x, wins[i].y, wins[i].w, wins[i].h);
    wins[i].minimized = 0;
    to_front(i);
}

/* Развернуть на весь экран / вернуть как было */
static void toggle_maximize(struct window *w);
void desk_set_app_size(int app, int w, int h)         /* окно программы — такого размера (если влезет) */
{
    int i = find_window(app);
    if (i < 0) return;
    if (w > WORK_W) w = WORK_W;
    if (h > TASKBAR_Y) h = TASKBAR_Y;
    wins[i].w = w; wins[i].h = h;
    if (wins[i].x + w > WORK_W) wins[i].x = WORK_W - w;
    if (wins[i].y + h > TASKBAR_Y) wins[i].y = TASKBAR_Y - h;
    if (wins[i].x < 0) wins[i].x = 0;
    if (wins[i].y < 0) wins[i].y = 0;
    dirty = 1;
}
void desk_maximize_top(void) { if (has_top()) { toggle_maximize(&wins[nwins - 1]); dirty = 1; } }
static void toggle_maximize(struct window *w)
{
    if (!w->maximized) {
        animate(w->x, w->y, w->w, w->h, 0, 0, WORK_W, TASKBAR_Y);
        w->ox = w->x; w->oy = w->y;
        w->x = 0; w->y = 0; w->w = WORK_W; w->h = TASKBAR_Y;
        w->maximized = 1;
        w->full = game_app(w->app); full_t = timer_ticks(); full_bar = 0;
    } else {
        w->full = 0;
        animate(0, 0, WORK_W, TASKBAR_Y, w->ox, w->oy, apps[w->app].w, apps[w->app].h);
        w->x = w->ox; w->y = w->oy;
        w->w = apps[w->app].w; w->h = apps[w->app].h + TITLE_H - 11;
        w->maximized = 0;
    }
}

/* PrintScreen: снимок стола в PNG — в папку Pictures */
static void take_screenshot(void)
{
    char dir[FS_PATH_MAX], path[FS_PATH_MAX + 32], msg[80];
    const char *n = user_name();
    if (n[0]) ksprintf(dir, "/home/%s/Pictures", n); else ksprintf(dir, "/Pictures");
    u32 sz;
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    struct datetime t;
    rtc_read(&t);
    ksprintf(path, "%s/shot_%02d%02d%02d.png", dir, t.hour, t.min, t.sec);
    render();                                       /* свежий кадр, без уведомлений сверху */
    int size = screenshot_save(path);
    if (size) ksprintf(msg, "%s: %s (%d KB)", T("Screenshot saved"), path + strlen(dir) + 1, (size + 1023) / 1024);
    else ksprintf(msg, "%s: %s", T("Screenshot failed"), fs_error());
    notify(msg);
    bg_dirty = dirty = 1;
}
void desk_screenshot(void) { take_screenshot(); }

/* ------------------------------------------------------------
   Редактор снимка (PrintScreen): кадр "замирает", сверху панель —
   обрезать, стрелка, рамка, карандаш, текст, отменить, сохранить.
   Кадр — в настоящих точках по адресу 112 МБ (память фоновых загрузок),
   рисуем по нему теми же gfx_* (на экран), а потом кадр = экран.
   ------------------------------------------------------------ */
static void wait_release(void);
#define FRZ  SHOT_FRAME
#define FRZ2 ((u16 *)0x7500000)                         /* для "отменить" и для обрезанного снимка */
static const char *ed_tools[8] = { "Crop", "Arrow", "Box", "Pen", "Text", "Undo", "Save", "Cancel" };
static int ed_x[9];                                     /* где начинается кнопка i (по ширине надписи на этом языке) */
static int ed_layout(void)
{
    int w = 0;
    for (int i = 0; i < 8; i++) w += gfx_tw(T(ed_tools[i])) + 10;
    int x = (SCREEN_W - (w + 6 * 16 + 4)) / 2;
    if (x < 2) x = 2;
    for (int i = 0; i < 8; i++) { ed_x[i] = x; x += gfx_tw(T(ed_tools[i])) + 10; }
    ed_x[8] = x;
    return ed_x[0];
}
static void ed_bar(int tool, u16 col)
{
    gfx_rect(ed_x[0] - 4, 0, ed_x[8] - ed_x[0] + 6 * 16 + 12, 18, BLACK);
    for (int i = 0; i < 8; i++) {
        u16 bg = i == tool ? ui_title() : i == 6 ? GREEN : i == 7 ? RED : DARKGRAY;
        gfx_rect(ed_x[i], 2, ed_x[i + 1] - ed_x[i] - 2, 14, bg);
        gfx_text(ed_x[i] + 4, 5, T(ed_tools[i]), WHITE);
    }
    static const u16 cols[6] = { RED, YELLOW, GREEN, LIGHTBLUE, WHITE, BLACK };
    for (int i = 0; i < 6; i++) {
        gfx_rect(ed_x[8] + 4 + i * 16, 2, 14, 14, cols[i]);
        if (cols[i] == col) gfx_frame(ed_x[8] + 3 + i * 16, 1, 16, 16, WHITE);
    }
}
static void ed_arrow(int x0, int y0, int x1, int y1, u16 c)
{
    for (int d = -1; d <= 1; d++) { gfx_line(x0 + d, y0, x1 + d, y1, c); gfx_line(x0, y0 + d, x1, y1 + d, c); }
    int dx = x1 - x0, dy = y1 - y0, len = isqrt(dx * dx + dy * dy);
    if (len < 4) return;
    for (int s = -1; s <= 1; s += 2) {                  /* наконечник: два отрезка под 30 градусов */
        int hx = x1 - (dx * 222 - s * dy * 128) / 256 * 12 / len, hy = y1 - (dy * 222 + s * dx * 128) / 256 * 12 / len;
        for (int d = -1; d <= 1; d++) gfx_line(x1 + d, y1, hx + d, hy, c);
    }
}
static void keep(int to, int from)                       /* кадры: 0 — экран, 1 — фон стола, 2 и 3 — редактор снимков */
{
    u16 *p[4] = { screen.p, vga_hires_bg(), FRZ, FRZ2 };
    int n = gfx_phys_w() * gfx_phys_h();
    memcpy(p[to], p[from], n * 2);
    if (screen.e) memcpy(DEEP_AT(to), DEEP_AT(from), n);
}
static void shot_editor(void)
{
    if (!vga_hires() || !himem_ok() || gfx_phys_w() * gfx_phys_h() > 0x240000) { take_screenshot(); return; }   /* до 1920x1200 */
    int pw = gfx_phys_w(), ph = gfx_phys_h();
    render();                                           /* кадр без уведомлений */
    keep(2, 0);
    keep(3, 2);
    int tool = 1, drag = 0, sx = 0, sy = 0, lx = 0, ly = 0, px, py, pb, crop = 0, cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
    u16 col = RED;
    ed_layout();
    wait_release();
    while (key_ready()) getkey();
    for (;;) {
        keep(0, 2);
        if (drag && tool == 1) ed_arrow(sx, sy, lx, ly, col);
        if (drag && tool == 2) { gfx_frame(sx < lx ? sx : lx, sy < ly ? sy : ly, (lx > sx ? lx - sx : sx - lx) + 1, (ly > sy ? ly - sy : sy - ly) + 1, col); }
        if (crop || (drag && tool == 0)) {              /* рамка обрезки: снаружи — темнее */
            int a = drag && tool == 0 ? (sx < lx ? sx : lx) : cx0, b = drag && tool == 0 ? (sy < ly ? sy : ly) : cy0;
            int c = drag && tool == 0 ? (sx > lx ? sx : lx) : cx1, d = drag && tool == 0 ? (sy > ly ? sy : ly) : cy1;
            gfx_darken(0, 0, SCREEN_W, b, 110); gfx_darken(0, d, SCREEN_W, SCREEN_H - d, 110);
            gfx_darken(0, b, a, d - b, 110); gfx_darken(c, b, SCREEN_W - c, d - b, 110);
            gfx_frame(a, b, c - a, d - b, WHITE);
        }
        ed_bar(tool, col);
        int bx = cx0 + 130 > SCREEN_W ? SCREEN_W - 130 : cx0, by = cy1 + 20 > SCREEN_H ? cy1 - 18 : cy1 + 4;   /* (4.7) текст с картинки (ocr.c) */
        if (crop && !drag) gfx_button(bx, by, 130, 14, "Copy the text", GREEN);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        int k = 0;
        for (;;) {                                      /* ждём мышь или клавишу */
            if (key_ready()) { k = getkey(); break; }
            int moved = mouse_get(&px, &py, &pb);
            if ((pb & 1) && !drag) {                    /* нажали */
                if (crop && inside(px, py, bx, by, 130, 14)) {
                    int s = gfx_scale(), a[6] = { pw, cx0 * s / 256, cy0 * s / 256, (cx1 - cx0) * s / 256, (cy1 - cy0) * s / 256 };
                    wait_release();
                    if (kbd_op(KBD_GNOME, 12, (long)a)) { bg_dirty = dirty = 1; return; }
                    break;
                }
                if (py < 18 && px >= ed_x[0] && px < ed_x[8]) {
                    int i = 0;
                    while (i < 7 && px >= ed_x[i + 1]) i++;
                    wait_release();
                    if (i < 5) tool = i;
                    if (i == 5) { keep(2, 3); crop = 0; }
                    if (i == 6) k = '\n';
                    if (i == 7) k = KEY_ESC;
                    break;
                }
                if (py < 18 && px >= ed_x[8] + 4 && px < ed_x[8] + 4 + 6 * 16) {
                    static const u16 cols[6] = { RED, YELLOW, GREEN, LIGHTBLUE, WHITE, BLACK };
                    col = cols[(px - ed_x[8] - 4) / 16];
                    wait_release();
                    break;
                }
                if (tool == 4) {                        /* текст: где щёлкнули */
                    wait_release();
                    char t[48]; t[0] = 0;
                    int tx = px, ty = py;
                    if (desk_prompt("Text on the screenshot", t, 40) && t[0]) {
                        keep(3, 2);
                        keep(0, 2);
                        gfx_rect(tx - 2, ty - 2, gfx_tw(t) + 4, 20, col == BLACK ? WHITE : BLACK);
                        gfx_text16(tx, ty, t, col);
                        keep(2, 0);
                    }
                    break;
                }
                keep(3, 2);                  /* для "отменить" */
                drag = 1; sx = lx = px; sy = ly = py;
                break;
            }
            if (drag && (pb & 1) && moved) {
                if (tool == 3) {                        /* карандаш — сразу в кадр */
                    keep(0, 2);
                    for (int d = 0; d < 2; d++) { gfx_line(lx + d, ly, px + d, py, col); gfx_line(lx, ly + d, px, py + d, col); }
                    keep(2, 0);
                }
                lx = px; ly = py;
                break;
            }
            if (drag && !(pb & 1)) {                    /* отпустили — нарисовать насовсем */
                drag = 0;
                keep(0, 2);
                if (tool == 1) ed_arrow(sx, sy, lx, ly, col);
                if (tool == 2) for (int d = 0; d < 2; d++) gfx_frame((sx < lx ? sx : lx) + d, (sy < ly ? sy : ly) + d, (lx > sx ? lx - sx : sx - lx) + 1 - 2 * d, (ly > sy ? ly - sy : sy - ly) + 1 - 2 * d, col);
                if (tool == 0) { cx0 = sx < lx ? sx : lx; cy0 = sy < ly ? sy : ly; cx1 = sx > lx ? sx : lx; cy1 = sy > ly ? sy : ly; crop = cx1 - cx0 > 4 && cy1 - cy0 > 4; }
                else keep(2, 0);
                break;
            }
            if (moved) { gfx_cursor(px, py); }
            sleep_ms(10);
        }
        if (k == 26) { keep(2, 3); crop = 0; }   /* Ctrl+Z */
        if (k == KEY_ESC) { bg_dirty = dirty = 1; return; }
        if (k == '\n') break;
    }
    /* сохранить: весь кадр или обрезанный кусок (настоящие точки) */
    int s = gfx_scale(), X0 = 0, Y0 = 0, W = pw, H = ph;
    if (crop) { X0 = cx0 * s / 256; Y0 = cy0 * s / 256; W = (cx1 - cx0) * s / 256; H = (cy1 - cy0) * s / 256; }
    for (int y = 0; y < H; y++) memcpy(FRZ2 + y * W, FRZ + (Y0 + y) * pw + X0, W * 2);
    char dir[FS_PATH_MAX], path[FS_PATH_MAX + 32], msg[80];
    const char *n = user_name();
    if (n[0]) ksprintf(dir, "/home/%s/Pictures", n); else ksprintf(dir, "/Pictures");
    u32 fsz;
    if (fs_stat(dir, &fsz) != 2) fs_mkdir(dir);
    struct datetime t;
    rtc_read(&t);
    ksprintf(path, "%s/shot_%02d%02d%02d.png", dir, t.hour, t.min, t.sec);
    int size = png_save(path, FRZ2, W, H);
    if (size) ksprintf(msg, "%s: %s (%d KB)", T("Screenshot saved"), path + strlen(dir) + 1, (size + 1023) / 1024);
    else ksprintf(msg, "%s: %s", T("Screenshot failed"), fs_error());
    notify(msg);
    bg_dirty = dirty = 1;
}

/* F9: запись экрана в GIF — начать / остановить и сохранить (в /data, если есть жёсткий диск, иначе в Pictures) */
static int rec_as_gif;                              /* F9 — MP4 (видео), Shift+F9 — GIF */
static int rec_sound, rec_t0;                       /* (4.3) звук пишется рядом: rec_ЧЧММСС.wav */
static char rec_wav[FS_PATH_MAX + 32];
int wav_ring_mode;                                  /* (4.3) wav.c пишет звук в кольцо SCR_AUD */
#define SCR_AUD ((u8 *)(HI_TASK_MEM + 0x3C0000))
static u32 scr_flushed;
static char scr_raw[FS_PATH_MAX + 40];
static void scr_flush(u32 len)                      /* кольцо -> .pcm */
{
    while (scr_flushed < len) {
        u32 at = scr_flushed & 0x1FFFF, n = len - scr_flushed;
        if (n > 0x20000 - at) n = 0x20000 - at;
        if (!fs_append(scr_raw, SCR_AUD + at, n, scr_flushed == 0)) return;
        scr_flushed += n;
    }
}
static int wav_record_to(const char *path)
{
    if (1024 + BOOT_MEM_KB < 128 * 1024) return 0;
    ksprintf(scr_raw, "%s.pcm", path); scr_flushed = 0;
    wav_ring_mode = 1;
    if (!wav_listen_start()) { wav_ring_mode = 0; return 0; }
    return 1;
}
static void wav_record_poll(void) { scr_flush((u32)wav_listen_poll()); }
static int wav_record_stop(const char *path)        /* после сохранения видео: память 0xC00000 свободна */
{
    int n; wav_listen_stop(&n); scr_flush((u32)n);
    wav_ring_mode = 0;
    u8 *h = (u8 *)0xC00000;
    n = fs_read_file(scr_raw, h + 44, 0xF00000 - 44);
    fs_remove(scr_raw);
    if (n <= 0) return 0;
    static const u8 hd[44] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0, 0x11,0x2B,0,0, 0x11,0x2B,0,0, 1,0,8,0, 'd','a','t','a' };
    memcpy(h, hd, 40);
    u32 v = 36 + n; h[4] = v; h[5] = v >> 8; h[6] = v >> 16; h[7] = v >> 24;
    h[40] = n; h[41] = n >> 8; h[42] = n >> 16; h[43] = n >> 24;
    return fs_write_file(path, h, 44 + n) ? n : 0;
}
static void rec_dir(char *dir)                      /* куда класть записи: /data, /mac или ~/Pictures */
{
    u32 sz; const char *n = user_name();
    if (fs_stat("/data", &sz) == 2) ksprintf(dir, "/data");
    else if (fs_stat("/mac", &sz) == 2) ksprintf(dir, "/mac");          /* нет жёсткого диска — в общую папку Mac (на дискете тесно) */
    else if (n[0]) ksprintf(dir, "/home/%s/Pictures", n); else ksprintf(dir, "/Pictures");
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
}
static void rec_toggle(void)
{
    if (!gifrec_active()) {
        gifrec_set_mp4(!rec_as_gif);
        if (!vga_hires() || !gifrec_start(gfx_phys_w(), gfx_phys_h())) { notify("Screen recording: not possible here"); return; }
        rec_sound = 0;
        if (!rec_as_gif) {                              /* (4.3) MP4 — и звук с микрофона рядом (.wav) */
            struct datetime t0; rtc_read(&t0);
            rec_t0 = t0.hour * 10000 + t0.min * 100 + t0.sec;
            rec_dir(rec_wav);
            ksprintf(rec_wav + strlen(rec_wav), "/rec_%06d.wav", rec_t0);
            rec_sound = wav_record_to(rec_wav);
        }
        notify(rec_sound ? "Recording the screen and sound... F9 - stop" : "Recording the screen... F9 - stop");
        return;
    }
    char dir[FS_PATH_MAX], path[FS_PATH_MAX + 32], msg[120], err[60];
    rec_dir(dir);
    struct datetime t;
    rtc_read(&t);
    if (rec_sound) ksprintf(path, "%s/rec_%06d.mp4", dir, rec_t0);   /* то же имя, что у звука */
    else ksprintf(path, "%s/rec_%02d%02d%02d.%s", dir, t.hour, t.min, t.sec, rec_as_gif ? "gif" : "mp4");
    int had_sound = rec_sound; rec_sound = 0;
    notify("Saving the recording...");
    dirty = 1; desk_flush();
    int size = gifrec_stop(path, err);
    int snd = had_sound ? wav_record_stop(rec_wav) : 0;     /* (4.3) видео сохранено — память свободна, собираем .wav */
    if (size) ksprintf(msg, "%s: %s (%d KB)%s", T("Recording saved"), path, (size + 1023) / 1024, snd > 0 ? " + .wav" : "");
    else ksprintf(msg, "%s: %s", T("Recording failed"), err);
    notify(msg);
    bg_dirty = dirty = 1;
}

/* Ctrl+Left / Ctrl+Right: окно на половину экрана (два окна рядом).
   Ctrl+Down: вернуть прежний размер (или свернуть) */
static void snap(struct window *w, int k)
{
    if (k == KEY_SNAP_D) {
        if (w->snapped) {
            animate(w->x, w->y, w->w, w->h, w->sx, w->sy, w->sw, w->sh);
            w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh;
            w->snapped = 0;
        } else if (w->maximized) toggle_maximize(w);
        else minimize(nwins - 1);
        return;
    }
    if (w->maximized) toggle_maximize(w);           /* сначала — обычный размер */
    if (!w->snapped) { w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h; }
    int half = WORK_W / 2, nx = k == KEY_SNAP_L ? 0 : WORK_W - half;
    animate(w->x, w->y, w->w, w->h, nx, 0, half, TASKBAR_Y);
    w->x = nx; w->y = 0; w->w = half; w->h = TASKBAR_Y;
    w->snapped = k == KEY_SNAP_L ? 1 : 2;
}

/* Окно тащат к краю экрана: слева/справа — половина, в углах — четверть,
   вверху — на весь экран. Пока тащат — видна рамка, куда оно встанет. */
static int zone_at(int px, int py)
{
    int left = px <= 2, right = px >= WORK_W - 3;                /* (px, py меньше нуля — указатель над панелью слева или сверху) */
    if (left || right) {
        if (py < TASKBAR_Y / 4) return left ? 3 : 4;            /* верхние четверти */
        if (py > TASKBAR_Y * 3 / 4) return left ? 5 : 6;        /* нижние */
        return left ? 1 : 2;
    }
    if (py <= 1) return 7;
    return 0;
}
static void zone_rect(int z, int *x, int *y, int *w, int *h)
{
    int hw = WORK_W / 2, hh = TASKBAR_Y / 2;
    *x = (z == 2 || z == 4 || z == 6) ? WORK_W - hw : 0;
    *y = (z == 5 || z == 6) ? TASKBAR_Y - hh : 0;
    *w = z == 7 ? WORK_W : hw;
    *h = (z >= 3 && z <= 6) ? hh : TASKBAR_Y;
}
static void snap_zone(struct window *w, int z)
{
    if (z == 7) { if (!w->maximized) { w->x = drag_sx; w->y = drag_sy; toggle_maximize(w); } return; }
    if (w->maximized) toggle_maximize(w);
    if (!w->snapped) { w->sx = drag_sx; w->sy = drag_sy; w->sw = w->w; w->sh = w->h; }
    int x, y, ww, hh;
    zone_rect(z, &x, &y, &ww, &hh);
    w->x = x; w->y = y; w->w = ww; w->h = hh;
    w->snapped = z;
}

static void recent_add(int app);
void desk_open(int app)
{
    if (app == APP_VIDEO) pip_on = 0;               /* видео снова в окне — наклейку убрать */
    if (app == APP_WIFI) { settings_wifi_tab(); app = APP_SETTINGS; }   /* Wi-Fi теперь — вкладка в Settings */
    const struct app *a = &apps[app];
    if (app < APP_PROG0 && parental_blocked(a->name)) { notify(T("Your parents have blocked this program.")); return; }   /* (3.3) */
    recent_add(app);
    if (a->w == 0) { if (a->open) a->open(); return; }  /* "действие", без окна */
    int i = find_window(app);
    if (i >= 0) { if (wins[i].minimized) restore_window(i); else to_front(i); dirty = 1; return; }
    for (int s = 0; s < WORKSPACES; s++)                /* окно уже открыто на другом столе — перейти туда */
        for (int k = 0; k < ws_n[s]; k++)
            if (ws_wins[s][k].app == app) { cur_ws = s; drag_win = -1; ws_wins[s][k].minimized = 0; to_front(k); dirty = bg_dirty = 1; return; }
    if (nwins == MAX_WINS) return;
    if (app == APP_BROWSER) chrome_ask = 1;
    struct window *w = &wins[nwins++];
    memset(w, 0, sizeof(*w));
    w->app = app;
    w->w = a->w; w->h = a->h + TITLE_H - 11;        /* крупный заголовок — окно чуть выше */
    if (w->w > WORK_W) w->w = WORK_W;               /* большое окно на маленьком экране */
    if (w->h > TASKBAR_Y) w->h = TASKBAR_Y;
    w->x = WORK_W - w->w - 6 - (nwins - 1) * 8;      /* каскадом */
    w->y = 6 + (nwins - 1) * 8;
    if (w->x < 0) w->x = 0;
    if (w->y + w->h > TASKBAR_Y) w->y = TASKBAR_Y - w->h;
    if (w->y < 0) w->y = 0;
    struct window nw = *w;
    nwins--;                                        /* анимация — пока окна ещё нет */
    animate(nw.x + nw.w / 2 - 8, nw.y + nw.h / 2 - 6, 16, 12, nw.x, nw.y, nw.w, nw.h);
    nwins++;
    if (a->open) a->open();
    dirty = 1;
}

/* ------------------------------------------------------------
   Рисование
   ------------------------------------------------------------ */
/* На столе — только эти значки; остальные программы — в меню Runix */
#define DESK_APPS 3
static const char *desk_app_names[DESK_APPS] = { "Files", "Terminal", "Trash" };   /* какие программы */
static const char *desk_labels[DESK_APPS]    = { "Files", "Console", "Trash" };    /* подписи: Console — это окно терминала */

static int app_by_name(const char *name)
{
    for (int n = 0; n < app_count; n++) if (strcmp(apps[n].name, name) == 0) return n;
    return 0;
}

/* (4.7) Программа просит открыть программу, файл, папку или сайт (SYS_DESK). Проверяем сразу, а открывает сам стол,
   в своей задаче. Уйти в консоль, выключить и перезагрузить так нельзя. */
#define REQ_MAX 4
static struct { int kind, app; char s[300]; } reqs[REQ_MAX];     /* kind: 1 сайт, 2 программа стола, 3 файл, 4 папка, 5 программа с диска */
static volatile int req_n;
int prog_big_busy(void);
void files_scan(void);
static int strchr_(const char *s, int c);
static int name_same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) { char x = *a, y = *b; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; }
    return *a == *b;
}
static u32 awake_at;                                /* (4.7) когда программа просила не включать заставку */
int desk_request(const char *what, const char *full)
{
    if (!what) { u32 t = timer_ticks(); awake_at = t ? t : 1; return 0; }
    extern int find_program(const char *name, char *path);
    int kind = 0, app = 0, l = strlen(what); char s[300]; u32 z; s[0] = 0;
    if (!l || l > 280) return -2;
    if (!full) { if (!runi_installed()) return -2; runi_reply(0, 0, 0); kind = 6; memcpy(s, what, l + 1); } else
    if (!memcmp(what, "http://", 7) || (l > 8 && !memcmp(what, "https://", 8))) {
        for (int i = 0; i < l; i++) if ((u8)what[i] <= ' ') return -2;
        kind = 1; memcpy(s, what, l + 1);
    }
    for (int n = 0; !kind && n < app_count && n < APP_PROG0; n++)
        if (apps[n].name && name_same(apps[n].name, what)) {
            static const char *const no[] = { "Console", "Reboot", "Restart", "Shut down", "Log out", "Lock", "Sleep", 0 };
            for (int i = 0; no[i]; i++) if (name_same(no[i], what)) return -3;
            if (parental_blocked(apps[n].name)) return -3;
            kind = 2; app = n;
        }
    if (!kind && full[0]) { int t = fs_stat(full, &z); if (t == 1 || t == 2) { kind = t + 2; ksprintf(s, "%s", full); } }
    if (!kind && !strchr_(what, '/') && l < 24 && find_program(what, s)) { if (parental_blocked(what)) return -3; kind = 5; }
    if (!kind) return -2;
    irq_off();
    int ok = req_n < REQ_MAX;
    if (ok) { reqs[req_n].kind = kind; reqs[req_n].app = app; memcpy(reqs[req_n].s, s, strlen(s) + 1); req_n++; }
    irq_on();
    return !ok ? -3 : kind == 1 && prog_big_busy() ? 1 : 0;      /* 1 — сайт откроется, когда большая программа закончится: у них с браузером одна память */
}
static void desk_request_step(void)
{
    if (!req_n) return;
    int kind, app, k = 0; static char s[304];
    if (prog_big_busy()) { while (k < req_n && reqs[k].kind == 1) k++; if (k == req_n) return; }
    irq_off();
    kind = reqs[k].kind; app = reqs[k].app; memcpy(s + 1, reqs[k].s, 300);
    req_n--; for (int i = k; i < req_n; i++) reqs[i] = reqs[i + 1];
    irq_on();
    char *p = s + 1;
    if (kind == 6) { runi_reply(p, 0, 0); return; }             /* (4.7) вопрос Руни от программы */
    if (kind == 1) { s[0] = '!'; web_set_url(s); desk_open(APP_BROWSER); }
    else if (kind == 2) desk_open(app);
    else if (kind == 5) pwin_start(p, "");
    else if (kind == 4) { if (fs_chdir(p)) { files_scan(); desk_open(APP_FILES); } }
    else {
        char d[FS_PATH_MAX]; char *b = p; for (char *q = p; *q; q++) if (*q == '/') b = q + 1;
        int n = b - p - 1; if (n <= 0) ksprintf(d, "/"); else { memcpy(d, p, n); d[n] = 0; }
        files_open_path(d, b);
    }
    dirty = 1;
}

/* Свои места значков: их можно перетащить мышью. Запоминаются в файле
   .icons (строки "имя|x|y") в папке Desktop. Значки программ (Files,
   Console, Trash) помечены в имени знаком @, чтобы не путать с файлами. */
#define ICONPOS_MAX 32
static struct { char key[26]; short x, y; } iconpos[ICONPOS_MAX];
static int niconpos;

static void icon_key(int n, char *key)
{
    if (n < DESK_APPS) ksprintf(key, "@%s", desk_app_names[n]);
    else { int l = strlen(ditems[n - DESK_APPS].name); if (l > 25) l = 25; memcpy(key, ditems[n - DESK_APPS].name, l); key[l] = 0; }   /* (ключ места значка — 25 букв) */
}

static int icon_custom(int n, int *x, int *y)
{
    char key[26];
    icon_key(n, key);
    for (int i = 0; i < niconpos; i++) if (strcmp(iconpos[i].key, key) == 0) { *x = iconpos[i].x; *y = iconpos[i].y; return 1; }
    return 0;
}

static void icon_pos(int n, int *x, int *y)
{
    if (icon_custom(n, x, y)) return;
    *x = 18 + (n % ICON_COLS) * 70;
    *y = 8 + (n / ICON_COLS) * 36;
}

static void icons_file(char *out) { ksprintf(out, "%s/.icons", desk_dir); }

static void icons_load(void)
{
    static char text[1024];
    char f[FS_PATH_MAX];
    niconpos = 0;
    icons_file(f);
    int n = fs_read_file(f, text, sizeof(text) - 1);
    if (n <= 0) return;
    text[n] = 0;
    for (char *l = text; *l && niconpos < ICONPOS_MAX; ) {
        char *e = l;
        while (*e && *e != '\n') e++;
        char *a = l, *b = 0, *c = 0;
        for (char *q = l; q < e; q++) if (*q == '|') { if (!b) { *q = 0; b = q + 1; } else if (!c) { *q = 0; c = q + 1; } }
        int last = !*e;
        *e = 0;
        if (b && c && strlen(a) < 25) {
            int ok;
            memcpy(iconpos[niconpos].key, a, strlen(a) + 1);
            iconpos[niconpos].x = atoi(b, &ok);
            iconpos[niconpos].y = atoi(c, &ok);
            niconpos++;
        }
        if (last) break;
        l = e + 1;
    }
}

static void icons_save(void)
{
    static char text[1024];
    int n = 0;
    for (int i = 0; i < niconpos && n < 950; i++) {
        ksprintf(text + n, "%s|%d|%d\n", iconpos[i].key, iconpos[i].x, iconpos[i].y);
        n += strlen(text + n);
    }
    char f[FS_PATH_MAX];
    icons_file(f);
    fs_write_file(f, text, n);
}

static void icon_set(int n, int x, int y)
{
    char key[26];
    icon_key(n, key);
    int i;
    for (i = 0; i < niconpos; i++) if (strcmp(iconpos[i].key, key) == 0) break;
    if (i == niconpos) { if (niconpos == ICONPOS_MAX) return; niconpos++; }
    memcpy(iconpos[i].key, key, strlen(key) + 1);
    iconpos[i].x = x; iconpos[i].y = y;
    icons_save();
}

/* Фон: переход цветов, обои, надпись, иконки */
static void ic_program(void);

/* ---------- значки файлов по типу ---------- */
void small_icon(void (*icon)(void), int x, int y, int w, int h);
static int strchr_(const char *s, int c) { for (; *s; s++) if (*s == c) return 1; return 0; }

/* ---------- помощники для новых значков (гладкие, с переходами цвета) ---------- */
static void ic_ring(int cx, int cy, int r, u16 c)      /* кольцо из коротких отрезков */
{
    for (int a = 0; a < 360; a += 20)
        gfx_line(cx + r * icos(a) / 256, cy + r * isin(a) / 256, cx + r * icos(a + 20) / 256, cy + r * isin(a + 20) / 256, c);
}
static void ic_folder_shape(int lines)
{
    gfx_rrect(3, 3, 12, 6, 2, rgb_color(196, 132, 24));                     /* язычок */
    gfx_rrect(3, 6, 26, 16, 2, rgb_color(204, 142, 30));
    gfx_rrect(3, 9, 26, 13, 2, rgb_color(236, 176, 44));
    gfx_vgrad(4, 10, 24, 11, rgb_color(255, 224, 110), rgb_color(244, 180, 40));
    if (lines) { gfx_rect(7, 13, 14, 1, rgb_color(170, 110, 20)); gfx_rect(7, 16, 10, 1, rgb_color(170, 110, 20)); }
}
static void ic_page(u16 line)                           /* лист с загнутым уголком */
{
    gfx_rrect(7, 1, 18, 22, 2, rgb_color(120, 120, 130));
    gfx_vgrad(8, 2, 16, 20, WHITE, rgb_color(225, 230, 240));
    gfx_rect(19, 2, 5, 5, rgb_color(200, 205, 215));
    gfx_line(19, 2, 24, 7, rgb_color(150, 150, 160));
    for (int l = 0; l < 4; l++) gfx_rrect(10, 9 + l * 3, l == 3 ? 7 : 11, 1, 0, line);
}
static void ic_f_folder(void) { ic_folder_shape(0); }
static void ic_f_doc(int c) { ic_page(c); }
static void ic_f_text(void) { ic_f_doc(LIGHTBLUE); }
static void ic_f_code(void) { ic_f_doc(GREEN); gfx_text(10, 14, "</", BLUE); }
static void ic_f_pic(void)
{
    gfx_rect(3, 3, 26, 18, DARKGRAY); gfx_rect(4, 4, 24, 16, LIGHTCYAN);
    gfx_disc(22, 8, 2, YELLOW);
    for (int i = 0; i < 9; i++) gfx_rect(6 + i, 17 - i, 18 - 2 * i > 0 ? 18 - 2 * i : 1, 1, GREEN);
}
static void ic_f_music(void) { gfx_disc(11, 18, 4, MAGENTA); gfx_disc(23, 15, 4, MAGENTA); gfx_rect(14, 3, 2, 15, MAGENTA); gfx_rect(26, 1, 2, 14, MAGENTA); gfx_rect(14, 2, 14, 3, MAGENTA); }
static void ic_f_archive(void) { gfx_rect(5, 4, 22, 18, BROWN); gfx_rect(5, 4, 22, 5, YELLOW); gfx_rect(14, 4, 4, 18, LIGHTGRAY); gfx_rect(13, 10, 6, 4, DARKGRAY); }
static void ic_f_web(void) { gfx_disc(16, 12, 10, LIGHTBLUE); gfx_ellipse(16, 12, 4, 10, BLUE); gfx_rect(6, 12, 21, 1, BLUE); gfx_rect(8, 7, 17, 1, BLUE); gfx_rect(8, 17, 17, 1, BLUE); }

/* (4.3) морской ёж — файл скачан с http-сайта: круглое тело и шипы во все стороны */
static void ic_f_urchin(void)
{
    static const short ang[9] = { 0, 38, 82, 121, 158, 200, 238, 282, 322 };   /* шипы — чуть неровно, как живые */
    static const u8 len[9] = { 11, 10, 11, 9, 11, 10, 11, 10, 9 };
    for (int s = 0; s < 9; s++)
        for (int w = -14; w <= 14; w += 2) {                          /* шип: от широкого основания к острому кончику */
            int a = ang[s] + w;
            gfx_line(16 + 5 * icos(a) / 256, 12 + 5 * isin(a) / 256, 16 + len[s] * icos(ang[s]) / 256, 12 + len[s] * isin(ang[s]) / 256, BLACK);
        }
    gfx_disc(16, 12, 6, BLACK);
}
void desk_urchin_icon(int x, int y, int w, int h) { small_icon(ic_f_urchin, x, y, w, h); }

static int ends(const char *n, const char *ext)
{
    int a = strlen(n), b = strlen(ext);
    if (a < b) return 0;
    for (int i = 0; i < b; i++) { int c = (u8)n[a - b + i]; if (c >= 'A' && c <= 'Z') c += 32; if (c != ext[i]) return 0; }
    return 1;
}

static void (*file_icon_fn(const char *name, int is_dir))(void)
{
    if (is_dir) return ic_f_folder;
    if (ends(name, ".png") || ends(name, ".jpg") || ends(name, ".jpeg") || ends(name, ".gif") || ends(name, ".bmp") || ends(name, ".pic") || ends(name, ".webp") || ends(name, ".svg")) return ic_f_pic;
    if (ends(name, ".mus") || ends(name, ".wav") || ends(name, ".mp3") || ends(name, ".flac") || ends(name, ".m4a")) return ic_f_music;
    if (ends(name, ".pak") || ends(name, ".zip")) return ic_f_archive;
    if (ends(name, ".html") || ends(name, ".htm")) return ic_f_web;
    if (ends(name, ".c") || ends(name, ".h") || ends(name, ".bas") || ends(name, ".asm") || ends(name, ".sall") || ends(name, ".cpp") || ends(name, ".rs") || ends(name, ".py") || ends(name, ".lua")) return ic_f_code;
    if (!strchr_(name, '.') || ends(name, ".rux") || exe_name(name)) return ic_program;
    return ic_f_text;
}

/* Значок файла в прямоугольнике (для окна Files) */
static const u8 *rux_ic;                            /* (4.5) значок из заголовка .rux: 16 цветов + точки 16x16 */
static void ic_rux(void)
{
    if (rux_ic[7] == 2) {                           /* значок рисует система: цветной квадрат, первая буква имени */
        u32 s = 0; for (const u8 *p = rux_ic + 20; *p; p++) s += *p;
        static const u8 c[6][3] = { { 60, 120, 220 }, { 40, 160, 90 }, { 210, 90, 50 }, { 150, 70, 200 }, { 200, 150, 30 }, { 30, 150, 170 } };
        const u8 *k = c[s % 6];
        gfx_rrect(5, 1, 22, 22, 5, rgb_color(k[0], k[1], k[2]));
        char t[2] = { rux_ic[20] >= 'a' && rux_ic[20] <= 'z' ? rux_ic[20] - 32 : rux_ic[20], 0 };
        gfx_text(12, 8, t, WHITE);
        return;
    }
    for (int i = 0; i < 256; i++) {
        int v = rux_ic[132 + i / 2] >> (i & 1 ? 0 : 4) & 15, x = i & 15, y = i >> 4;
        const u8 *p = rux_ic + 84 + v * 3;
        if (v) gfx_rect(4 + x * 3 / 2, y * 3 / 2, (x + 1) * 3 / 2 - x * 3 / 2, (y + 1) * 3 / 2 - y * 3 / 2, rgb_color(p[0], p[1], p[2]));
    }
}
void desk_file_icon(const char *name, int is_dir, int x, int y, int w, int h)
{
    if (!is_dir && ends(name, ".rux")) {
        char path[FS_PATH_MAX + 2]; u8 hd[260];
        ksprintf(path, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", name);
        if (rux_head(path, hd) && hd[7]) { rux_ic = hd; small_icon(ic_rux, x, y, w, h); return; }
    }
    small_icon(file_icon_fn(name, is_dir), x, y, w, h);
}

/* Превью картинок на столе: декодируем один раз, храним тут */
#define THUMBS 12
static struct { char name[48]; u16 pix[24 * 18]; int w, h, ok; } thumbs[THUMBS];
static int thumb_next;
static int thumb_get(const char *name)
{
    for (int i = 0; i < THUMBS; i++) if (thumbs[i].name[0] && !strcmp(thumbs[i].name, name)) return thumbs[i].ok ? i : -1;
    int i = thumb_next++ % THUMBS;
    ksprintf(thumbs[i].name, "%s", name);
    char p[FS_PATH_MAX + 32];
    ksprintf(p, "%s/%s", desk_dir, name);
    thumbs[i].ok = picture_thumb(p, thumbs[i].pix, 24, 18, &thumbs[i].w, &thumbs[i].h);
    return thumbs[i].ok ? i : -1;
}
/* Маленький значок (16x12) — из картинки 32x24 значка программы */
static void ic_newyear(void) { for (int i = 0; i < 9; i++) gfx_rect(15 - i % 5 - i / 3 * 2, 3 + i * 2, 2 + i % 5 * 2 + i / 3 * 4, 2, rgb_color(20, 130, 60)); gfx_rect(14, 21, 4, 3, BROWN); gfx_rect(14, 1, 4, 3, YELLOW); gfx_rect(12, 11, 2, 2, LIGHTRED); gfx_rect(18, 16, 2, 2, YELLOW); }
static void ic_web(void); static void ic_program(void); void ic_gemini(void); void ic_chatgpt(void); void ic_claude(void);
/* (4.7) программы, которые открывает Chrome или Brave: их значок; 0 — это наша программа */
static void (*ext_icon(const char *n))(void)
{
    return !strcmp(n, "Chrome") || !strcmp(n, "Brave") ? ic_web : !strcmp(n, "Gemini") ? ic_gemini : !strcmp(n, "ChatGPT") ? ic_chatgpt : !strcmp(n, "Claude") ? ic_claude : 0;
}
/* значок программы; у окна Chrome — значок сайта, который в нём открыт (по подписи окна) */
void (*app_icon(int a))(void)
{
    void (*e)(void) = a >= APP_PROG0 ? ext_icon(apps[a].name) : 0;
    return e ? e : apps[a].icon ? apps[a].icon : ic_program;
}
void small_icon(void (*icon)(void), int x, int y, int w, int h)
{
    if (!icon) return;
    gfx_dark(0);
    if (vga_hires()) {                              /* большой экран: значок — сразу нужного размера, по настоящим точкам */
        gfx_zoom(x, y, w * 256 / 32, h * 256 / 24);
        icon();
        gfx_zoom_off();
        return;
    }
    struct surface *was = gfx_current();            /* рисуем, возможно, в картинку окна (увеличение) */
    gfx_target(&icon_s);
    gfx_rect(0, 0, 32, 24, TRANSPARENT);
    icon();
    gfx_target(was);
    gfx_blit_scaled(&icon_s, x, y, w, h, TRANSPARENT);
}

/* ---------- ярлыки: файл ИМЯ.lnk на столе ----------
   внутри одна строка: "app ИМЯ_ПРОГРАММЫ" или "file /путь" */
static int lnk_read(const char *name, int *app, char *path)
{
    char p[FS_PATH_MAX + 32], b[FS_PATH_MAX + 8];
    ksprintf(p, "%s/%s", desk_dir, name);
    int n = fs_read_file(p, b, sizeof(b) - 1);
    if (n < 5) return 0;
    b[n] = 0;
    while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) b[--n] = 0;
    *app = -1; path[0] = 0;
    if (!memcmp(b, "app ", 4)) { for (int a = 0; a < APP_PROG0; a++) if (!strcmp(apps[a].name, b + 4)) *app = a; return *app >= 0; }
    if (!memcmp(b, "file ", 5)) { ksprintf(path, "%s", b + 5); return 1; }
    return 0;
}

static void lnk_arrow(int x, int y)                 /* стрелочка ярлыка в углу значка */
{
    gfx_rect(x, y, 9, 9, WHITE); gfx_frame(x, y, 9, 9, BLACK);
    gfx_line(x + 2, y + 6, x + 6, y + 2, BLACK); gfx_rect(x + 4, y + 2, 3, 1, BLACK); gfx_rect(x + 6, y + 2, 1, 3, BLACK);
}

void desk_make_shortcut(const char *what, const char *label)   /* what: "app Calc" или "file /путь" */
{
    char p[FS_PATH_MAX + 40], n[24];
    int l = 0;
    for (const char *c = label; *c && l < 18; c++) n[l++] = *c == '/' ? '_' : *c;
    n[l] = 0;
    ksprintf(p, "%s/%s.lnk", desk_dir, n);
    if (fs_write_file(p, what, strlen(what))) notify("Shortcut created");
    else notify(fs_error());
    bg_dirty = dirty = 1;
}

static int trash_full;                       /* в корзине что-то есть (значок) */
/* Большой экран с масштабом: фон стола (обои, значки, подписи) рисуем сразу в настоящих
   точках — прямо в кадр, и копию кадра храним (vga_hires_bg). Иначе — в картинку bg. */
/* кнопка «Пуск»: в теме Windows 95 — так и подписана, в Frutiger Aero — зелёная */
static const char *start_name(void) { return gfx_style == ST_95 ? "Start" : "Runix"; }
static u16 start_color(void) { return gfx_style == ST_AERO ? RGBX(70, 170, 50) : ui_button(); }
static int bg_phys(void) { return vga_hires() && gfx_scale() != 256; }
#define BGT (bg_phys() ? (struct surface *)0 : &bg)
static void render_bg(void)
{
    trash_full = fs_ready() && trash_count() > 0;
    gfx_target(BGT);
    gfx_rect(0, 0, SCREEN_W, TASKBAR_Y, COLOR_BG);  /* плавный переход цвета */
    wall_draw(wallpaper);
    gfx_target(BGT);
    gfx_plain = wallpaper == 12;
    if (SCREEN_W > 320) {                           /* на маленьком экране для надписи нет места */
        if (!gfx_plain) gfx_text(WORK_W - 74, TASKBAR_Y - 12, "RuniDesk", 256);
        gfx_text_shadow(WORK_W - 75, TASKBAR_Y - 13, "RuniDesk", WHITE);
    }
    for (int d = 0; d < DESK_APPS; d++) {
        int x, y, n = app_by_name(desk_app_names[d]);
        icon_pos(d, &x, &y);
        small_icon(apps[n].icon, x + 4, y + 3, 24, 18);   /* значок 32x24 — уменьшенный, на фон */
        gfx_target(BGT);
        int tw = gfx_tw(T(desk_labels[d]));
        gfx_text_shadow(x + 16 - tw / 2, y + 22, T(desk_labels[d]), WHITE);
    }
    desk_scan();
    for (int k = 0; k < nditems; k++) {             /* файлы и папки со стола */
        int x, y;
        icon_pos(DESK_APPS + k, &x, &y);
        int la, is_lnk = ends(ditems[k].name, ".lnk");
        char lp[FS_PATH_MAX];
        if (is_lnk && lnk_read(ditems[k].name, &la, lp)) {          /* ярлык: значок того, на что указывает */
            if (la >= 0) small_icon(app_icon(la), x + 4, y + 1, 24, 18);
            else {
                u32 sz;
                const char *b = lp;
                for (const char *c = lp; *c; c++) if (*c == '/') b = c + 1;
                small_icon(file_icon_fn(b, fs_stat(lp, &sz) == 2), x + 4, y + 1, 24, 18);
            }
            lnk_arrow(x + 4, y + 11);
            char label[9];
            int ln = strlen(ditems[k].name) - 4;
            if (ln > 8) ln = 8;
            memcpy(label, ditems[k].name, ln); label[ln] = 0;
            int tw = gfx_tw(T(label));
            gfx_text_shadow(x + 16 - tw / 2, y + 22, T(label), WHITE);
            continue;
        }
        int th = !ditems[k].is_dir && !(ditems[k].owner & FS_WEB_BIT) && file_icon_fn(ditems[k].name, 0) == ic_f_pic ? thumb_get(ditems[k].name) : -1;
        if (th >= 0) {                                  /* картинка — её уменьшенная копия в рамке */
            int tw = thumbs[th].w, tht = thumbs[th].h, tx = x + 16 - tw / 2, ty = y + 11 - tht / 2;
            gfx_rect(tx - 1, ty - 1, tw + 2, tht + 2, WHITE);
            for (int j = 0; j < tht; j++)
                for (int i = 0; i < tw; i++) gfx_pixel(tx + i, ty + j, thumbs[th].pix[j * tw + i]);
        } else small_icon(ditems[k].owner & FS_WEB_BIT ? ic_f_urchin : file_icon_fn(ditems[k].name, ditems[k].is_dir), x + 4, y + 1, 24, 18);
        char label[9];
        memcpy(label, ditems[k].name, 8);
        label[8] = 0;
        int tw = gfx_tw(label);
        gfx_text_shadow(x + 16 - tw / 2, y + 22, label, ditems[k].is_dir ? YELLOW : WHITE);
    }
    gfx_target(0);
    if (bg_phys()) keep(1, 0);   /* запомнить готовый фон */
    bg_dirty = 0;
}

/* ------------------------------------------------------------
   Уведомления: небольшая плашка в правом верхнем углу на 4 секунды.
   Если их несколько — показываем по очереди (в очереди до 4).
   ------------------------------------------------------------ */
#define NOTE_MAX 4
static char note_q[NOTE_MAX][60];
#define HIST_MAX 12                                 /* центр уведомлений: последние 12 */
static char hist_txt[HIST_MAX][60];
static int hist_hm[HIST_MAX], hist_head, hist_n, hist_unread;
static int note_head, note_count;
static u32 note_until;
static int note_x, note_upd;                        /* (4.7) где уведомление; 1 — про новую версию Runix */

void notify(const char *text)
{
    { char l[100]; ksprintf(l, "Desktop: %s", text); l[99] = 0; klog(l); }
    if (!vga_is_graphics()) return;                 /* в консоли — не нужно */
    irq_off();
    if (note_count < NOTE_MAX) {
        int i = (note_head + note_count++) % NOTE_MAX;
        int l = strlen(text);
        if (l > 58) l = 58;
        memcpy(note_q[i], text, l);
        note_q[i][l] = 0;
    }
    {                                               /* и в историю — для центра уведомлений */
        int i = (hist_head + hist_n) % HIST_MAX;
        if (hist_n < HIST_MAX) hist_n++; else hist_head = (hist_head + 1) % HIST_MAX;
        int l = strlen(text);
        if (l > 58) l = 58;
        memcpy(hist_txt[i], text, l);
        hist_txt[i][l] = 0;
        struct datetime t;
        rtc_read(&t);
        hist_hm[i] = t.hour * 100 + t.min;
        if (hist_unread < 99) hist_unread++;
    }
    irq_on();
    dirty = 1;
}

static u32 desk_started;                            /* (4.4) когда открылся стол: первую минуту уведомления без звука */
static void note_step(void)                          /* вызывается из главного цикла */
{
    if (note_until && timer_ticks() >= note_until) {
        note_until = 0;
        note_head = (note_head + 1) % NOTE_MAX;
        note_count--;
        dirty = 1;
    }
    if (!note_until && note_count) {
        note_upd = !strcmp(note_q[note_head], NOTE_UPD);
        note_until = timer_ticks() + (note_upd ? 20 : 4) * TIMER_HZ; dirty = 1;
    }
}

static void note_draw(void)
{
    if (!note_until || !note_count) return;
    const char *t = T(note_q[note_head]);
    int w = gfx_tw(t) + 16;
    if (note_upd) w += 78;
    if (w < 96) w = 96;
    int x = note_x = WORK_W - w - 6, y = 6;
    gfx_rect(x + 2, y + 2, w, 26, BLACK);
    gfx_rect(x, y, w, 26, BLACK);
    gfx_rect(x + 1, y + 1, w - 2, 24, LIGHTGRAY);
    gfx_rect(x + 1, y + 1, w - 2, 9, BLUE);
    gfx_text(x + 4, y + 2, "Runix", WHITE);
    gfx_text(x + 8, y + 14, t, BLACK);
    if (note_upd) gfx_button(x + w - 78, y + 11, 74, 13, T("Update"), GREEN);
    if (note_count > 1) { char n[8]; ksprintf(n, "+%d", note_count - 1); gfx_text(x + w - 24, y + 2, n, YELLOW); }
}

/* ------------------------------------------------------------
   Панель сбоку (слева или справа), 64 точки шириной. Кадр стола
   рисуется так, будто панель справа: полоса x >= WORK_W. Если она
   должна быть слева, gfx_present сдвигает столбцы (gfx_xshift).
   ------------------------------------------------------------ */
static void bell_draw(int bx, int by);
#define VBTN_Y 34                       /* первая кнопка окна: над ней Runix и поиск */
static int vbuttons(void) { return (SCREEN_H - VBTN_Y - 114) / 15; }    /* сколько кнопок окон влезает */
static int inside(int px, int py, int x, int y, int w, int h);
static void start_menu(void);

/* ---------- значки на панели: сеть, Bluetooth, батарея ---------- */
static int bat_ok, bat_pct, bat_chg, bat_warned;
static void battery_poll(void)                      /* раз в несколько секунд (главный цикл) */
{
    int p, c;
    int ok = battery_read(&p, &c);
    if (ok != bat_ok || p != bat_pct || c != bat_chg) dirty = 1;
    bat_ok = ok; bat_pct = p; bat_chg = c;
    if (!ok) return;
    if (!c && p <= 20 && !bat_warned) {             /* мало заряда — предупредить один раз */
        bat_warned = 1;
        static char m[60];
        ksprintf(m, "%s %d%%. %s", T("Low battery:"), p, T("Connect the charger!"));
        notify(m);
        for (int i = 0; i < 3; i++) sound_note(440, 150);
    }
    if (c || p > 25) bat_warned = 0;
}
static void net_icon(int x, int y)                  /* сеть: по проводу — экранчик, иначе (4.5) — веер Wi-Fi, как у всех */
{
    if (!net_up() || (wifi_connected && !machine_is_virtual())) { wifi_draw_bars(x, y - 1, wifi_current.rssi, wifi_connected); return; }
    u16 c = GREEN;
    gfx_rect(x, y, 10, 6, c);
    gfx_rect(x + 1, y + 1, 8, 4, LIGHTGREEN);
    gfx_rect(x + 4, y + 6, 2, 2, c);
    gfx_rect(x + 1, y + 8, 8, 1, c);
}
static void bt_icon(int x, int y)                   /* значок Bluetooth: "руна" */
{
    u16 c = usb_bluetooth() ? BLUE : DARKGRAY;
    gfx_line(x + 3, y, x + 3, y + 8, c);
    gfx_line(x + 3, y, x + 6, y + 2, c);
    gfx_line(x + 6, y + 2, x, y + 6, c);
    gfx_line(x + 3, y + 8, x + 6, y + 6, c);
    gfx_line(x + 6, y + 6, x, y + 2, c);
}
/* (4.4) громкость и яркость: значки на панели, щелчок — ползунок */
static void vol_icon(int x, int y)                  /* динамик */
{
    u16 c = snd_mute || !sound_volume() ? DARKGRAY : ink();
    gfx_rect(x, y + 3, 3, 4, c);
    for (int i = 0; i < 4; i++) gfx_rect(x + 3 + i, y + 3 - i, 1, 4 + i * 2, c);
    if (snd_mute || !sound_volume()) { gfx_line(x + 8, y + 2, x + 11, y + 7, RED); gfx_line(x + 11, y + 2, x + 8, y + 7, RED); }
    else { gfx_rect(x + 8, y + 3, 1, 4, c); if (sound_volume() > 50) gfx_rect(x + 10, y + 1, 1, 8, c); }
}
static void sun_icon(int x, int y)                  /* солнце */
{
    gfx_disc(x + 5, y + 5, 2, COLOR_ORANGE);
    gfx_rect(x + 5, y, 1, 2, COLOR_ORANGE); gfx_rect(x + 5, y + 9, 1, 2, COLOR_ORANGE);
    gfx_rect(x, y + 5, 2, 1, COLOR_ORANGE); gfx_rect(x + 9, y + 5, 2, 1, COLOR_ORANGE);
    gfx_rect(x + 1, y + 1, 1, 1, COLOR_ORANGE); gfx_rect(x + 9, y + 1, 1, 1, COLOR_ORANGE);
    gfx_rect(x + 1, y + 9, 1, 1, COLOR_ORANGE); gfx_rect(x + 9, y + 9, 1, 1, COLOR_ORANGE);
}
static void render(void);
/* Ползунок: kind 1 — громкость, 2 — яркость. Тянуть мышью или стрелками, Esc/щелчок мимо — закрыть */
static void level_popup(int kind, int bx, int by)
{
    int bw = 176, bh = 34, px, py, pb, held = 0;
    if (bx + bw > WORK_W) bx = WORK_W - bw;
    if (bx < 0) bx = 0;
    if (by < 0) by = 0;
    int sx = bx + 40, sw = 120, sy = by + 18;
    wait_release();
    gfx_busy = 0;
    for (;;) {
        int v = kind == 1 ? (snd_mute ? 0 : sound_volume()) : brightness_get();
        render();
        gfx_shadow(bx, by, bw, bh);
        gfx_round(bx, by, bw, bh, 6, DARKGRAY);
        if (kind == 1) vol_icon(bx + 8, by + 12); else sun_icon(bx + 8, by + 12);
        char t[40];
        ksprintf(t, "%s %d%%", kind == 1 ? T("Volume") : T("Brightness"), v);
        gfx_text(sx, by + 4, t, WHITE);
        gfx_rect(sx, sy, sw, 8, BLACK);
        gfx_rect(sx, sy, sw * v / 100, 8, kind == 1 ? LIGHTGREEN : YELLOW);
        gfx_frame(sx, sy, sw, 8, LIGHTGRAY);
        gfx_rect(sx + sw * v / 100 - 2, sy - 2, 5, 12, WHITE);          /* ручка */
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        int nv = -1;
        for (;;) {
            if (key_ready()) {
                int k = getkey();
                if (k == KEY_ESC || k == '\n') { dirty = 1; return; }
                if (k == KEY_LEFT || k == KEY_DOWN) { nv = v > 5 ? v - 5 : 0; break; }
                if (k == KEY_RIGHT || k == KEY_UP) { nv = v + 5; break; }
                continue;
            }
            int moved = mouse_get(&px, &py, &pb);
            if (pb & 1) {
                if (!held && !inside(px, py, bx, by, bw, bh)) { wait_release(); dirty = 1; return; }   /* щелчок мимо */
                held = 1;
                if (moved || inside(px, py, sx - 4, sy - 6, sw + 8, 20)) { nv = (px - sx) * 100 / sw; break; }
            } else if (held) held = 0;
            if (moved) gfx_cursor(px, py);
            sleep_ms(10);
        }
        if (nv < 0) nv = 0;
        if (nv > 100) nv = 100;
        if (kind == 1) { snd_vol = nv; snd_mute = 0; snd_vol_dirty = 1; sound_vol_save(); }
        else brightness_set(nv < 20 ? 20 : nv);
        if (!held) wait_release();
        dirty = 1;
    }
}
static void bat_icon(int x, int y, int text)        /* батарея и проценты */
{
    if (!bat_ok) { gfx_text(x, y + 1, "AC", DARKGRAY); return; }
    u16 c = bat_pct <= 20 ? RED : bat_pct <= 40 ? YELLOW : GREEN;
    gfx_rect(x, y, 14, 8, ink());
    gfx_rect(x + 14, y + 2, 2, 4, ink());
    gfx_rect(x + 1, y + 1, 12, 6, GRAY2);
    gfx_rect(x + 1, y + 1, 12 * bat_pct / 100, 6, c);
    if (bat_chg) { gfx_line(x + 7, y, x + 5, y + 4, YELLOW); gfx_line(x + 5, y + 4, x + 8, y + 4, YELLOW); gfx_line(x + 8, y + 4, x + 6, y + 8, YELLOW); }
    if (text) { char s[8]; ksprintf(s, "%d%%", bat_pct); gfx_text(x + 18, y, s, ink()); }
}
/* (4.3) пакет «Датчики» установлен? (смотрим раз в 3 секунды) и есть ли видеокарта */
static int sensors_on(void)
{
    static int on = -1; static u32 at;
    if (on < 0 || timer_ticks() - at >= 3 * TIMER_HZ) { u32 sz; on = fs_stat("/bin/sensors", &sz) == 1; at = timer_ticks(); }
    return on;
}
static int sensors_gpu(void)
{
    static int g = -1;
    if (g < 0) { u32 o[32]; char c[48], n[48]; sensors_get(o, c, n); g = o[17] != 0; }
    return g;
}

static void bat_click(void) { kbd_op(KBD_GNOME, 5, 0); }
static void bt_click(void) { notify(usb_bluetooth() ? "Bluetooth adapter found (USB)" : "Bluetooth: no adapter (plug one into USB)"); }
static void net_click(void)
{
    static char m[60];
    if (net_up()) { u32 ip = net_my_ip(); ksprintf(m, "%s %u.%u.%u.%u", T("Network: connected, address"), ip & 255, ip >> 8 & 255, ip >> 16 & 255, ip >> 24); }
    else ksprintf(m, "%s", T("Network: not connected"));
    notify(m);
}

static void bell_draw(int bx, int by)
{
    gfx_rect(bx + 3, by + 3, 6, 5, hist_unread ? YELLOW : DARKGRAY);
    gfx_rect(bx + 2, by + 7, 8, 2, hist_unread ? YELLOW : DARKGRAY);
    gfx_rect(bx + 5, by + 9, 2, 2, hist_unread ? YELLOW : DARKGRAY);
    if (hist_unread) {
        char n[4];
        ksprintf(n, "%d", hist_unread > 9 ? 9 : hist_unread);
        gfx_rect(bx + 11, by + 2, 8, 9, RED);
        gfx_text(bx + 11, by + 3, n, WHITE);
    }
}
/* (4.3) температура процессора; нет датчика — ничего */
static void temp_draw(int tx, int dy)
{
    int tc = cpu_temp_cached();
    if (tc <= 0) return;
    char tb[8];
    ksprintf(tb, "%d", tc);
    int dx = tx + strlen(tb) * 8;
    u16 col = tc >= cpu_temp_max() - 10 ? RED : tc >= 70 ? YELLOW : ui_panel() == DARKGRAY ? LIGHTGRAY : BLACK;
    gfx_text(tx, dy, tb, col);
    gfx_rect(dx + 1, dy, 2, 1, col); gfx_rect(dx + 1, dy + 3, 2, 1, col);      /* (4.5) знак градуса: в шрифте его нет */
    gfx_rect(dx, dy + 1, 1, 2, col); gfx_rect(dx + 3, dy + 1, 1, 2, col);
    gfx_text(dx + 5, dy, "C", col);
}

static void search(int first_key);
void open_ext(const char *name);
void desk_power(int i);
static int window_at(int px, int py);
/* (4.7) док слева (Gnome): закреплённые программы, потом остальные открытые; внизу — все программы */
#define DOCK_PIN 6
int dock_app(int i)                          /* какая программа на месте i; -1 — больше нет */
{
    static const char *pin[DOCK_PIN] = { "Browser", "Files", "Terminal", "Notepad", "Store", "Settings" };
    if (i < DOCK_PIN) return app_by_name(pin[i]);
    int last = -1;
    for (i -= DOCK_PIN; i >= 0; i--) {              /* по номеру программы: значки не прыгают, когда окно выходит вперёд */
        int best = -1;
        for (int k = 0; k < nwins; k++) {
            int a = wins[k].app, p = 0;
            for (int q = 0; q < DOCK_PIN; q++) if (app_by_name(pin[q]) == a) p = 1;
            if (!p && a > last && (best < 0 || a < best)) best = a;
        }
        if (best < 0) return -1;
        last = best;
    }
    return last;
}
static int dock_n(void) { return (TASKBAR_Y - 34) / 28; }
static void draw_dock(void)
{
    int X = WORK_W, a;
    panel_fill(X, 0, PANEL_VW, TASKBAR_Y);
    for (int i = 0; i < dock_n() && (a = dock_app(i)) >= 0; i++) {
        int y = 3 + i * 28, k = find_window(a);
        if (k >= 0 && k == nwins - 1 && !wins[k].minimized) gfx_round(X + 5, y, 32, 26, 5, RGBX(78, 72, 82));
        small_icon(app_icon(a), X + 8, y + 3, 26, 20);
        if (k >= 0) gfx_round(X + 1, y + 10, 3, 6, 1, gfx_accent);
    }
    for (int i = 0; i < 9; i++) gfx_round(X + 13 + i % 3 * 6, TASKBAR_Y - 24 + i / 3 * 6, 4, 4, 1, WHITE);
}
static void dock_click(int y)
{
    int i = (y - 2) / 28, a, k;
    if (y >= TASKBAR_Y - 28) { kbd_op(KBD_GNOME, y < TASKBAR_Y ? 3 : 0, 0); return; }   /* и уголок рядом с полосой: там логотип */
    if (i >= dock_n() || (a = dock_app(i)) < 0) return;
    if ((k = find_window(a)) >= 0 && k == nwins - 1 && !wins[k].minimized) minimize(k);
    else desk_open(a);
}
static void draw_vpanel(void)
{
    int X = WORK_W, H = SCREEN_H;
    panel_fill(X, 0, PANEL_VW, H);
    gfx_panel_edge(WHITE);
    u16 tc = pbtn(X + 2, 2, 60, 13, 3, start_color(), 0);
    logo_draw(X + 4, 3, 11);
    gfx_text_fit(X + 17, 5, start_name(), tc, 44, 0);
    gfx_round(X + 2, 18, 60, 13, 6, LIGHTGRAY);                  /* (4.7) поиск — как на панели снизу */
    gfx_disc(X + 10, 24, 4, DARKGRAY); gfx_disc(X + 10, 24, 2, LIGHTGRAY); gfx_rect(X + 13, 27, 3, 2, DARKGRAY);
    gfx_text_fit(X + 18, 21, "Search", DARKGRAY, 42, 0);
    for (int i = 0; i < nwins && i < vbuttons(); i++) {
        int by = VBTN_Y + i * 15, active = (i == nwins - 1) && !wins[i].minimized;
        tc = pbtn(X + 2, by, 60, 13, 3, wins[i].minimized ? BLACK : active ? ui_title() : DARKGRAY, active);
        void (*ic)(void) = app_icon(wins[i].app);
        small_icon(ic, X + 4, by + 2, 12, 9);
        char label[6];
        memcpy(label, T(apps[wins[i].app].name), 5);
        label[5] = 0;
        const char *ln = T(apps[wins[i].app].name);
        if (ln[0] == UNI_MARK) gfx_text_fit(X + 18, by + 3, ln, wins[i].minimized ? DARKGRAY : tc, 43, 0);   /* (4.7) буквы UTF-8 целиком */
        else gfx_text(X + 18, by + 3, label, wins[i].minimized ? DARKGRAY : tc);
    }
    for (int n = 0; n < WORKSPACES; n++) {                      /* рабочие столы 1..4 */
        int bx = X + 2 + n * 15;
        gfx_round(bx, H - 62, 14, 11, 3, n == cur_ws ? gfx_accent : ws_n[n] ? DARKGRAY : GRAY2);
        char d[2] = { '1' + n, 0 };
        gfx_text(bx + 3, H - 60, d, n == cur_ws ? WHITE : ws_n[n] ? LIGHTGRAY : DARKGRAY);
    }
    gfx_round(X + 2, H - 46, 22, 11, 3, kbd_name() ? RED : DARKGRAY);
    gfx_text(X + 5, H - 44, kbd_name() ? kbd_name() : "EN", WHITE);
    bell_draw(X + 32, H - 46);
    net_icon(X + 4, H - 78);
    bt_icon(X + 20, H - 78);
    vol_icon(X + 34, H - 79);                                   /* (4.4) громкость и яркость */
    sun_icon(X + 50, H - 79);
    bat_icon(X + 2, H - 94, 1);
    temp_draw(X + 4, H - 108);                                  /* (4.7) */
    if (machine_is_virtual() && net_up()) wifi_draw_bars(X + 6, H - 30, wifi_current.rssi, wifi_connected);
    struct datetime t;
    rtc_read(&t);
    char clock[8];
    ksprintf(clock, "%02d:%02d", t.hour, t.min);
    gfx_text(X + 12, H - 13, clock, ui_panel() == DARKGRAY ? WHITE : BLACK);
    last_minute = t.min;
}

static void notes_center(void);
void set_open_lang(void);
static void kbd_menu(int x, int y) { if (kbd_op(KBD_POPUP, x, y)) set_open_lang(); }   /* (4.5) табличка раскладок */
static void vpanel_click(int x, int y)                  /* x — от левого края панели */
{
    int H = SCREEN_H;
    if (panel_vert == 2) { dock_click(y); return; }
    if (inside(x, y, 0, 0, 64, 16)) { start_menu(); return; }
    if (inside(x, y, 0, 17, 64, 15)) { search(0); return; }
    for (int i = 0; i < nwins && i < vbuttons(); i++)
        if (inside(x, y, 0, VBTN_Y + i * 15, 64, 14)) {
            if (wins[i].minimized) restore_window(i);
            else if (i == nwins - 1) minimize(i);
            else to_front(i);
            return;
        }
    for (int n = 0; n < WORKSPACES; n++) if (inside(x, y, 2 + n * 15, H - 62, 14, 11)) { switch_ws(n); return; }
    if (inside(x, y, 2, H - 46, 22, 11)) { kbd_menu(WORK_W - 180, H - 120); return; }
    if (inside(x, y, 30, H - 47, 24, 13)) { notes_center(); return; }
    if (inside(x, y, 2, H - 80, 14, 12)) { net_click(); return; }
    if (inside(x, y, 18, H - 80, 12, 12)) { bt_click(); return; }
    if (inside(x, y, 32, H - 80, 15, 12)) { level_popup(1, WORK_W - 180, H - 120); return; }   /* (4.4) */
    if (inside(x, y, 48, H - 80, 14, 12)) { level_popup(2, WORK_W - 180, H - 120); return; }
    if (inside(x, y, 0, H - 96, 64, 12)) { bat_click(); return; }
    if (inside(x, y, 2, H - 32, 30, 14)) desk_open(APP_WIFI);
}

/* Панель — куда сказано в настройках */
void desk_apply_panel(void)
{
    int v = fs_setting_get(SET_PANEL_TOP);
    /* тема 16 — окна как в Gnome, а панель обычная, внизу, с кнопками приложений */
    if (theme == 15 && vga_hires() && SCREEN_W >= 600) v = 4;    /* (4.7) Gnome: полоса сверху и док слева */
    panel_vert = v == 4 ? 2 : v >= 2;
    gfx_shift = v == 1 || v == 4 ? PANEL_H : 0;
    gfx_xshift = v == 2 || v == 4 ? PANEL_VW : 0;
    fit_screen();
    bg_dirty = dirty = 1;
}

/* Центр уведомлений: колокольчик на панели или F12 — список последних */
/* (4.3) Win+V: история буфера обмена — выбрать, и оно вставится (как в Windows) */
int clip_hist_n(void); const char *clip_hist(int i, int *len);
int smile_req;                               /* нажали Win+. */
static void clip_history_menu(void)
{
    if (smile_req) { smile_req = 0; kbd_op(KBD_GNOME, 11, 0); return; }
    static char lines[11][48];
    static const char *items[12];
    int n = clip_hist_n();
    for (int i = 0; i < n; i++) {
        int len; const char *t = clip_hist(i, &len);
        int o = 0; lines[i][o++] = '0' + (i + 1) % 10; lines[i][o++] = ' ';
        for (int k = 0; k < len && o < 44; k++) { char c = t[k]; if (c == '\n' || c == '\r' || c == '\t') c = ' '; if ((u8)c < 32) continue; lines[i][o++] = c; }
        if (len > 42) { lines[i][o++] = '.'; lines[i][o++] = '.'; }
        lines[i][o] = 0; items[i] = lines[i];
    }
    items[n] = "Smileys...";
    int mw = 100;
    for (int i = 0; i < n; i++) { int l = gfx_tw(items[i]) + 20; if (l > mw) mw = l; }
    int x = (WORK_W - mw) / 2, y = 60;
    if (x < 0) x = 0;
    int r = desk_menu(items, n + 1, x, y);
    dirty = 1;
    if (r == n) kbd_op(KBD_GNOME, 11, 0);
    if (r < 0 || r >= n) return;
    int len; const char *t = clip_hist(r, &len);
    clip_set(t, len);                               /* (память истории — та же: копирование на месте безопасно) */
    kbd_inject(22);                                 /* Ctrl+V — вставить в окно сверху */
}

static void notes_center(void)
{
    static char lines[HIST_MAX + 1][72];
    static const char *items[HIST_MAX + 1];
    int n = 0;
    for (int k = hist_n - 1; k >= 0; k--) {                 /* новые — сверху */
        int i = (hist_head + k) % HIST_MAX;
        ksprintf(lines[n], "%02d:%02d  %s", hist_hm[i] / 100, hist_hm[i] % 100, T(hist_txt[i]));
        lines[n][44] = 0;
        items[n] = lines[n];
        n++;
    }
    if (!n) items[n++] = "No notifications";
    else items[n++] = "Clear all";
    hist_unread = 0;
    int mw = 0;
    for (int i = 0; i < n; i++) { int l = gfx_tw(T(items[i])) + 20; if (l > mw) mw = l; }
    int x = gfx_xshift && panel_vert == 1 ? 0 : WORK_W - mw - 4, y = gfx_shift || panel_vert ? 0 : TASKBAR_Y - n * (big_ui() ? 18 : 16) - 4;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    int r = desk_menu(items, n, x, y);
    if (r == n - 1 && hist_n) hist_n = 0;
    dirty = 1;
}

/* (4.7) кнопка заголовка: k 0 — закрыть, 1 — развернуть, 2 — свернуть */
static void win_button(struct window *w, int k)
{
    int x = w->x + w->w - 12 - k * 11, y = TB_Y(w) - 1, light = gfx_style != ST_AERO && (k || gfx_style == ST_95);
    u16 c = k ? LIGHTGRAY : RED, i;
    if (gfx_style == ST_95) { gfx_rect(x, y, 10, 10, c = LIGHTGRAY); gfx_bevel(x, y, 10, 10, 0); }
    else if (gfx_style == ST_GNOME) gfx_round(x, y, 10, 10, 5, k ? gfx_dark_get() ? DARKGRAY : RGBX(206, 206, 208) : gfx_accent);
    else { if (gfx_style == ST_AERO) c = k ? RGBX(60, 140, 210) : RGBX(214, 50, 40); gfx_round(x, y, 10, 10, 2, c); if (gfx_style == ST_AERO) gfx_gloss(x, y, 10, 10); }
    i = light && !(gfx_dark_get() && gfx_style) ? BLACK : gfx_dark_get() ? RGBX(232, 234, 236) : WHITE;   /* (белый прямоугольник в тёмном окне стал бы тёмным) */
    if (!k) { gfx_char(x + 1, y + gfx_square, 'x', i); return; }
    if (k == 1) { gfx_frame(x + 2, y + 2, 6, 6, i); if (w->maximized) gfx_frame(x + 3, y + 4, 4, 4, i); else if (gfx_style == ST_95) gfx_rect(x + 2, y + 3, 6, 1, i); return; }
    gfx_rect(x + 3, y + 6, gfx_style == ST_95 ? 4 : 5, gfx_style == ST_95 ? 1 : 2, i);
}
/* заголовок и рамка трёх особых стилей; середину окна уже залили */
static void win_style(struct window *w, int active)
{
    int x = w->x, y = w->y, W = w->w;
    const char *t = T(apps[w->app].title);
    u16 c = WHITE;
    int tx = x + 6;
    if (gfx_style == ST_95) {
        gfx_rect(x, y, W, w->h, LIGHTGRAY);
        gfx_bevel(x, y, W, w->h, 0);
        gfx_rect(x + 2, y + 2, W - 4, TITLE_H - 2, active ? ui_title() : DARKGRAY);
        if (!active) c = LIGHTGRAY;
    } else if (gfx_style == ST_AERO) {              /* стекло: сквозь заголовок видно, что позади; сверху — блик */
        int a = active ? 185 : 150;
        gfx_glass(x + 1, y + 1, W - 2, TITLE_H - 1, active ? ui_title() : RGBX(130, 165, 195), active ? ui_title2() : RGBX(160, 190, 200), a);
        gfx_gloss(x, y, W, TITLE_H);
        gfx_frame(x, y, W, w->h, active ? RGBX(24, 84, 140) : RGBX(110, 140, 165));
        gfx_rect(x + 1, y + 1, W - 2, 1, RGBX(220, 242, 255));
    } else {                                        /* Gnome: светлая шапка, название посередине */
        int d = gfx_dark_get();
        gfx_frame(x, y, W, w->h, d ? BLACK : RGBX(170, 170, 174));
        gfx_rect(x + 1, y + 1, W - 2, TITLE_H - 1, d ? RGBX(44, 44, 46) : active ? RGBX(235, 235, 237) : RGBX(246, 246, 247));
        gfx_rect(x + 1, y + TITLE_H - 1, W - 2, 1, d ? BLACK : RGBX(206, 206, 210));
        c = d ? WHITE : active ? BLACK : DARKGRAY;
        tx = x + (W - (big_ui() ? strlen(t) * 8 : gfx_tw(t))) / 2;
        if (tx < x + 6) tx = x + 6;
    }
    if (big_ui()) gfx_text16(tx, y + 1, t, c);
    else if (gfx_style == ST_AERO) gfx_text_shadow(tx, y + 4, t, c);
    else gfx_text(tx, y + 4, t, c);
}
static void render_window(struct window *w, int active)
{
    int dk = ui_dark() && w->app != APP_PAINT && w->app != APP_VIEWER && w->app < APP_PROG0;
    int round = vga_hires() && !w->maximized && !w->snapped && gfx_style != ST_95;
    if (gfx_style == ST_95) ;
    else if (!w->maximized && vga_hires()) {                         /* мягкая тень: полупрозрачная, светлеет к краю */
        for (int k = 0; k < 6; k++) {
            int a = 70 - k * 12;
            gfx_darken(w->x + w->w + k, w->y + 5 + k, 1, w->h - 5, a);
            gfx_darken(w->x + 5 + k, w->y + w->h + k, w->w - 5 + 1, 1, a);
        }
    } else if (!w->maximized) {                                 /* маленький экран: точки через одну */
        for (int j = 4; j < w->h + 4; j++)
            for (int i = 0; i < 4; i++) if ((i + j) & 1) gfx_pixel(w->x + w->w + i, w->y + j, BLACK);
        for (int j = 0; j < 4; j++)
            for (int i = 4; i < w->w; i++) if ((i + j) & 1) gfx_pixel(w->x + i, w->y + w->h + j, BLACK);
    }
    if (round) gfx_corners_save(w->x, w->y, w->w, w->h, 7);    /* скруглённые углы */
    gfx_dark(dk);
    int gl = vga_hires() && !eco_on && fs_setting_get(SET_GLASS) == 1;
    if (gl) {                                                   /* (4.6) полупрозрачное окно */
        int a = 218;                                            /* 15% прозрачности: видно, что позади, а буквы читаются */
        gfx_frame(w->x, w->y, w->w, w->h, gfx_square ? BLACK : DARKGRAY);
        gfx_glass(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - 1 - TITLE_H, LIGHTGRAY, LIGHTGRAY, a);
        if (!gfx_style)
        gfx_glass(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1, active ? ui_title() : DARKGRAY, active ? ui_title2() : DARKGRAY, a);
    } else if (gfx_style) gfx_rect(w->x + 1, w->y + TITLE_H, w->w - 2, w->h - TITLE_H - 1, LIGHTGRAY);
    else {
    gfx_rect(w->x, w->y, w->w, w->h, gfx_square ? BLACK : DARKGRAY);   /* рамка */
    gfx_rect(w->x + 1, w->y + 1, w->w - 2, w->h - 2, LIGHTGRAY);
    }
    if (gfx_style) win_style(w, active);
    else if (gl) ;
    else if (active) title_fill(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1);
    else gfx_rect(w->x + 1, w->y + 1, w->w - 2, TITLE_H - 1, DARKGRAY);
    if (gfx_style) ;
    else if (big_ui()) gfx_text16(w->x + 4, w->y + 1, T(apps[w->app].title), WHITE);
    else gfx_text(w->x + 6, w->y + 4, T(apps[w->app].title), WHITE);
    for (int k = 0; k < 3; k++) win_button(w, k);
    int x, y, cw, ch;
    content_rect(w, &x, &y, &cw, &ch);
    int bw, bh, ox, oy, s = win_zoom(w, &bw, &bh, &ox, &oy);
    if (cw <= 0 || ch <= 0) ;                                   /* (3.6) пустое окно — рисовать нечего (calc_draw с -4 копировал 4 ГБ) */
    else if (s == 256) apps[w->app].draw(x, y, cw, ch);
    else {
        zoom_s.w = bw; zoom_s.h = bh;
        gfx_target(&zoom_s);
        gfx_rect(0, 0, bw, bh, LIGHTGRAY);
        apps[w->app].draw(0, 0, bw, bh);
        gfx_target(0);
        gfx_rect(x, y, cw, ch, DARKGRAY);
        gfx_blit_scaled(&zoom_s, x + ox, y + oy, bw * s / 256, bh * s / 256, 0xFFFF);
    }
    gfx_dark(0);
    if (!w->maximized)                                          /* "ручка" в углу: за неё меняют размер */
        for (int i = 0; i < 3; i++) gfx_line(w->x + w->w - 3 - i * 3, w->y + w->h - 2, w->x + w->w - 2, w->y + w->h - 3 - i * 3, DARKGRAY);
    if (round) gfx_corners_restore(0);
}

static const char *menu_items[] = { "Console", "Reboot", "Shut down" };

/* ------------------------------------------------------------
   Виджеты на столе (справа сверху): часы со стрелками, календарь
   месяца и заметка-стикер (текст — в файле .note в папке Desktop;
   правая кнопка по заметке — изменить). Выключаются в Settings.
   ------------------------------------------------------------ */
static const short sin60[16] = { 0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000 };
static int wsin(int k) { k %= 60; if (k < 15) return sin60[k]; if (k < 30) return sin60[30 - k]; if (k < 45) return -sin60[k - 30]; return -sin60[60 - k]; }
static int wcos(int k) { return wsin(k + 15); }
static char note_text[200];
static int note_loaded;
#define WG_W 150
static int wg_x(void) { return WORK_W - WG_W - 8; }
/* Какие виджеты показаны (SET_WIDGETS_OFF: 1 — никаких; иначе биты) */
int desk_widget_on(int k)                           /* 0 часы, 1 календарь, 2 заметка, 3 "компьютер", 4 погода и деньги */
{
    int v = fs_setting_get(SET_WIDGETS_OFF);
    if (v == 1 || SCREEN_W < 600) return 0;
    if (k == 4) return !(v & 32);
    if (k == 5) return (v & 64) != 0;               /* "Процессор" (график) — включают сами */
    if (k == 6) return (v & 128) != 0;              /* "Новости" */
    if (k == 7) return (fs_setting_get(SET_WIDGETS2) & 1) != 0;   /* "Биткоин" */
    return k == 3 ? (v & 16) != 0 : !(v & (2 << k));
}
static const int wg_h[8] = { 98, 90, 76, 56, 56, 56, 72, 42 };  /* высота с промежутком */
static u8 cpu_hist[60];                             /* загрузка процессора за минуту, % */
static int cpu_pos;
static int wg_y(int k)                              /* где виджет k (выключенные место не занимают) */
{
    int y = 8;
    for (int i = 0; i < k; i++) if (desk_widget_on(i)) y += wg_h[i];
    return y;
}
static int note_y(void) { return wg_y(2); }

static void draw_widgets(void)
{
    struct datetime t;
    rtc_read(&t);
    int x = wg_x(), y;
    if (desk_widget_on(3)) {                        /* "компьютер": время работы, процессоры, диск */
        y = wg_y(3);
        gfx_card(x, y, WG_W, 50, "Computer");
        char s[40];
        u32 up = timer_ticks() / TIMER_HZ;
        ksprintf(s, "%s %u:%02u", T("Uptime"), up / 3600, up / 60 % 60);
        gfx_text(x + 4, y + 14, s, BLACK);
        ksprintf(s, "CPU: %d   %s %d", cpu_count(), T("tasks:"), task_count());
        gfx_text(x + 4, y + 25, s, BLACK);
        ksprintf(s, "%s %u KB", T("Disk free"), fs_free_bytes() / 1024);
        gfx_text(x + 4, y + 36, s, BLACK);
    }
    if (desk_widget_on(4)) weather_widget_draw(x, wg_y(4), WG_W);   /* погода и курс валют (модуль) */
    if (desk_widget_on(5)) {                        /* "Процессор": график загрузки за минуту */
        y = wg_y(5);
        char s[24];
        ksprintf(s, "%s %d%%", T("CPU"), cpu_hist[(cpu_pos + 59) % 60]);
        gfx_card(x, y, WG_W, 50, s);
        for (int i = 0; i < 60; i++) {
            int v = cpu_hist[(cpu_pos + i) % 60] * 36 / 100;
            gfx_rect(x + 2 + i * (WG_W - 4) / 60, y + 48 - v, (WG_W - 4) / 60 + 1, v, v > 27 ? LIGHTRED : gfx_accent);
        }
    }
    if (desk_widget_on(6)) extra_widget_draw(6, x, wg_y(6), WG_W);   /* новости (модуль) */
    if (desk_widget_on(7)) extra_widget_draw(7, x, wg_y(7), WG_W);   /* биткоин (модуль) */
    if (desk_widget_on(0)) {
    y = wg_y(0);
    /* часы */
    int cx = x + WG_W / 2, cy = y + 46, R = 42;
    /* (3.1) гладкие часы: всё в 1/256 точки, края сглажены */
    int CX = cx * 256 + 128, CY = cy * 256 + 128, RR = R * 256;
    gfx_aa_disc(CX + 512, CY + 512, RR, rgb_color(60, 60, 70));            /* тень */
    gfx_aa_disc(CX, CY, RR, rgb_color(250, 250, 250));
    gfx_aa_disc(CX, CY, RR - 640, rgb_color(175, 180, 190));               /* ободок */
    gfx_aa_disc(CX, CY, RR - 1024, WHITE);
    for (int k = 0; k < 60; k += 5) {
        int len = k % 15 ? 3 * 256 : 6 * 256, r0 = RR - 6 * 256;
        gfx_aa_line(CX + wsin(k) * r0 / 1000, CY - wcos(k) * r0 / 1000,
                    CX + wsin(k) * (r0 - len) / 1000, CY - wcos(k) * (r0 - len) / 1000, k % 15 ? 110 : 170, k % 15 ? DARKGRAY : BLACK);
    }
    int hk = (t.hour % 12) * 5 + t.min / 12;
    gfx_aa_line(CX, CY, CX + wsin(hk) * 20 * 256 / 1000, CY - wcos(hk) * 20 * 256 / 1000, 400, BLACK);      /* часовая */
    gfx_aa_line(CX, CY, CX + wsin(t.min) * 32 * 256 / 1000, CY - wcos(t.min) * 32 * 256 / 1000, 280, BLUE); /* минутная */
    gfx_aa_disc(CX, CY, 3 * 256, RED);
    }
    if (desk_widget_on(1)) {
    /* календарь */
    y = wg_y(1);
    static const char *mn[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    char s[32];
    ksprintf(s, "%s %d", T(mn[t.month - 1]), t.year);
    gfx_card(x, y, WG_W, 84, s);
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int dim = mdays[t.month - 1] + (t.month == 2 && t.year % 4 == 0);
    int yy = t.year, mm = t.month;                  /* день недели 1-го числа (0 — понедельник) */
    if (mm < 3) { mm += 12; yy--; }
    int wd = (1 + 13 * (mm + 1) / 5 + yy + yy / 4 - yy / 100 + yy / 400 + 5) % 7;
    int col = wd, row = 0;
    for (int d = 1; d <= dim; d++) {
        int dx = x + 4 + col * 21, dy = y + 15 + row * 11;
        ksprintf(s, "%2d", d);
        if (d == t.day) gfx_round(dx - 2, dy - 1, 20, 11, 4, gfx_accent);
        gfx_text(dx, dy, s, d == t.day ? WHITE : col >= 5 ? RED : BLACK);
        if (++col == 7) { col = 0; row++; }
    }
    }
    if (!desk_widget_on(2)) return;
    /* заметка */
    if (!note_loaded) {
        note_loaded = 1;
        char p[FS_PATH_MAX + 8];
        ksprintf(p, "%s/.note", desk_dir);
        int n = fs_read_file(p, note_text, sizeof(note_text) - 1);
        if (n < 0) ksprintf(note_text, "%s", Tt("Right click: write a note")); else note_text[n] = 0;
    }
    y = note_y();
    gfx_card(x, y, WG_W, 70, "Note");
    int lx = 0, ly = 0;
    for (const char *c = note_text; *c && ly < 6; c++) {   /* перенос по 18 букв */
        if (*c == '\n' || lx == 18) { lx = 0; ly++; if (*c == '\n') continue; if (ly >= 6) break; }
        if (lx == 0 && *c == ' ') continue;            /* пробел в начале строки не нужен */
        gfx_char(x + 4 + lx * 8, y + 14 + ly * 9, *c, BLACK);
        lx++;
    }
}

static void edit_note(void)
{
    char buf[80];
    int n = 0;
    for (const char *c = note_text; *c && n < 78; c++) buf[n++] = *c == '\n' ? ' ' : *c;
    buf[n] = 0;
    if (strcmp(note_text, Tt("Right click: write a note")) == 0) buf[0] = 0;
    if (!desk_prompt("Note", buf, 78)) return;
    char p[FS_PATH_MAX + 8];
    ksprintf(p, "%s/.note", desk_dir);
    fs_write_file(p, buf, strlen(buf));
    note_loaded = 0;
    dirty = 1;
}

/* (4.7) Игра на весь экран. Кадр не "прокручен" под панель (gfx_shift = 0), поэтому и мышь считается от угла экрана */
static void full_sync(void)
{
    int on = nwins && !switching && wins[nwins - 1].full && wins[nwins - 1].maximized && !wins[nwins - 1].minimized;
    if (on) gfx_shift = gfx_xshift = 0;
    else if (desk_full_on) { desk_full_on = 0; desk_apply_panel(); }
    desk_full_on = on;
}
static void full_leave(void) { full_sync(); if (desk_full_on) { toggle_maximize(&wins[nwins - 1]); full_sync(); dirty = 1; } }
static void render_full(struct window *w)
{
    gfx_target(0);
    gfx_rect(0, 0, SCREEN_W + 1, SCREEN_H + 1, BLACK);
    apps[w->app].draw(0, 0, SCREEN_W, SCREEN_H);
    if (full_bar) {                                 /* заголовок с кнопками */
        struct window b; memset(&b, 0, sizeof b);
        b.app = w->app; b.w = SCREEN_W; b.h = TITLE_H + 1; b.maximized = 1;
        gfx_rect(0, 0, SCREEN_W + 1, TITLE_H + 1, LIGHTGRAY);
        if (gfx_style) win_style(&b, 1);
        else { title_fill(0, 0, SCREEN_W, TITLE_H); if (big_ui()) gfx_text16(4, 1, T(apps[w->app].title), WHITE); else gfx_text(6, 4, T(apps[w->app].title), WHITE); }
        for (int k = 0; k < 3; k++) win_button(&b, k);
    } else if (timer_ticks() - full_t < 3 * TIMER_HZ) {
        const char *t = T("Esc - leave the full screen");
        int tw = gfx_tw(t) + 20, x = (SCREEN_W - tw) / 2;
        gfx_round(x, 10, tw, 20, 6, DARKGRAY); gfx_text(x + 10, 16, t, WHITE);
    }
}
static int full_press(int px, int py)               /* 1 — щелчок достался игре на весь экран */
{
    full_sync();
    if (!desk_full_on) return 0;
    struct window *w = &wins[nwins - 1];
    if (full_bar && py < TITLE_H + 1) {
        int k = (SCREEN_W - 2 - px) / 11;
        if (k == 0) close_window(nwins - 1); else if (k == 1) toggle_maximize(w); else if (k == 2) { toggle_maximize(w); minimize(nwins - 1); }
        return 1;
    }
    int lx, ly;
    if (to_local(w, px, py, &lx, &ly) && apps[w->app].click) apps[w->app].click(lx, ly);
    content_drag = 1;
    return 1;
}
static void render(void)
{
    full_sync();
    gfx_square = theme % THEMES == 4 || theme % THEMES == 8;    /* (4.4) единый стиль: старые темы — с прямыми углами */
    gfx_style = theme == 4 ? ST_95 : !vga_hires() ? 0 : theme == 14 ? ST_AERO : theme >= 15 ? ST_GNOME : 0;   /* (4.7) */
    gfx_accent = ui_button();
    if (desk_full_on) { render_full(&wins[nwins - 1]); return; }
    if (bg_dirty) render_bg();
    if (bg_phys()) keep(0, 1);
    else gfx_copy(&screen, &bg);
    gfx_target(0);
    wall_live(wallpaper, timer_ticks());                        /* живые обои: электроны, мяч, звёзды, снег */
    draw_widgets();
    for (int i = 0; i < nwins; i++)
        if (!wins[i].minimized) render_window(&wins[i], i == nwins - 1);
    pip_draw();
    if (drag_win >= 0 && drag_zone) {                           /* рамка: сюда встанет окно */
        int zx, zy, zw, zh;
        zone_rect(drag_zone, &zx, &zy, &zw, &zh);
        gfx_frame(zx + 3, zy + 3, zw - 6, zh - 6, WHITE);
        gfx_frame(zx + 4, zy + 4, zw - 8, zh - 8, ui_title());
        gfx_frame(zx + 5, zy + 5, zw - 10, zh - 10, ui_title());
        gfx_frame(zx + 6, zy + 6, zw - 12, zh - 12, WHITE);
    }

    if (osd_until && (int)(osd_until - timer_ticks()) > 0) {   /* (4.1) значок громкости / яркости */
        int bw = 220, bh = 46, bx = (WORK_W - bw) / 2, by = TASKBAR_Y - bh - 40;
        int v = osd_kind == 1 ? (snd_mute ? 0 : sound_volume()) : brightness_get();
        gfx_shadow(bx, by, bw, bh);
        gfx_round(bx, by, bw, bh, 6, DARKGRAY);
        if (osd_kind == 1) {                                    /* динамик */
            gfx_rect(bx + 10, by + 12, 6, 10, WHITE);
            for (int i = 0; i < 8; i++) gfx_rect(bx + 16 + i, by + 12 - i / 2, 1, 10 + (i / 2) * 2, WHITE);
            if (snd_mute || !v) { for (int i = 0; i < 9; i++) { gfx_rect(bx + 28 + i, by + 12 + i, 2, 1, LIGHTRED); gfx_rect(bx + 36 - i, by + 12 + i, 2, 1, LIGHTRED); } }
            else for (int a = 0; a < 3 && a * 34 < v; a++) gfx_rect(bx + 28 + a * 4, by + 13 - a * 2, 2, 8 + a * 4, WHITE);
        } else {                                                /* солнце */
            gfx_rect(bx + 14, by + 12, 10, 10, YELLOW);
            gfx_rect(bx + 18, by + 7, 2, 3, YELLOW); gfx_rect(bx + 18, by + 24, 2, 3, YELLOW);
            gfx_rect(bx + 9, by + 16, 3, 2, YELLOW); gfx_rect(bx + 26, by + 16, 3, 2, YELLOW);
        }
        char t[40];
        if (osd_kind == 1 && snd_mute) ksprintf(t, "%s", T("Sound off"));
        else ksprintf(t, "%s %d%%", osd_kind == 1 ? T("Volume") : T("Brightness"), v);
        gfx_text(bx + 48, by + 8, t, WHITE);
        gfx_rect(bx + 48, by + 24, 160, 10, BLACK);
        gfx_rect(bx + 48, by + 24, 160 * v / 100, 10, osd_kind == 1 ? LIGHTGREEN : YELLOW);
        gfx_frame(bx + 48, by + 24, 160, 10, LIGHTGRAY);
    }
    if (switching && nwins) {                                   /* Alt+Tab: список окон посередине */
        int bw = 300, bh = 18 + nwins * 18, bx = (WORK_W - bw) / 2, by = (TASKBAR_Y - bh) / 2;
        gfx_shadow(bx, by, bw, bh);
        gfx_round(bx, by, bw, bh, 6, DARKGRAY);
        gfx_text(bx + 8, by + 4, T("Windows (Alt+Tab)"), YELLOW);
        for (int k = 0; k < nwins; k++) {
            int i = nwins - 1 - k, ry = by + 16 + k * 18;   /* сверху — самое верхнее окно */
            if (i == switch_sel) gfx_round(bx + 3, ry - 1, bw - 6, 18, 4, gfx_accent);
            small_icon(app_icon(wins[i].app), bx + 6, ry + 2, 16, 12);
            gfx_text(bx + 28, ry + 4, T(apps[wins[i].app].title), wins[i].minimized ? LIGHTGRAY : WHITE);
        }
    }
    if (fdrag_on) {                                             /* файл "в руке": значок и имя у указателя */
        const char *nm = fdrag_path;
        for (const char *c = fdrag_path; *c; c++) if (*c == '/') nm = c + 1;
        int gx = fdrag_cx + 10, gy = fdrag_cy + 6, tw = gfx_tw(nm);
        gfx_rect(gx, gy, 12, 15, WHITE); gfx_frame(gx, gy, 12, 15, DARKGRAY);
        gfx_rect(gx + 2, gy + 4, 8, 1, LIGHTBLUE); gfx_rect(gx + 2, gy + 7, 8, 1, LIGHTBLUE);
        gfx_rect(gx + 15, gy + 3, tw + 4, 10, BLUE);
        gfx_text(gx + 17, gy + 4, nm, WHITE);
    }
    if (panel_vert == 1) { draw_vpanel(); goto panel_done; }
    panel_fill(0, TASKBAR_Y, SCREEN_W, PANEL_H);                    /* панель задач */
    gfx_panel_edge(WHITE);
    if (panel_vert) {                                           /* (4.7) Gnome: док и полоса сверху */
        draw_dock();
        kbd_op(KBD_GNOME, 2, 0);                                /* логотип, «Обзор» и дата (gnome.c) */
        goto tray;
    }
    if (gfx_style == ST_95) { gfx_rect(SCREEN_W - 294, TASKBAR_Y + 2, 292, 1, DARKGRAY); gfx_rect(SCREEN_W - 294, TASKBAR_Y + 2, 1, 13, DARKGRAY); gfx_rect(SCREEN_W - 294, TASKBAR_Y + 14, 292, 1, WHITE); }   /* утопленное место у часов */
    u16 tc = pbtn(2, TASKBAR_Y + 2, 56, 13, 3, start_color(), 0);
    logo_draw(4, TASKBAR_Y + 3, 11);
    gfx_text_fit(16, TASKBAR_Y + 5, start_name(), tc, 41, 0);
    search_field(search_q, search_typing);                      /* (4.5) поле поиска */
    for (int i = 0; i < nwins && i < TASK_BUTTONS; i++) {       /* кнопки окон */
        int bx = TASK_X0 + i * 49;
        int active = (i == nwins - 1) && !wins[i].minimized;
        tc = pbtn(bx, TASKBAR_Y + 2, 48, 13, 3, wins[i].minimized ? BLACK : active ? ui_title() : DARKGRAY, active);
        void (*ic)(void) = app_icon(wins[i].app);
        small_icon(ic, bx + 2, TASKBAR_Y + 4, 12, 9);
        char label[5];
        memcpy(label, T(apps[wins[i].app].name), 4);
        label[4] = 0;
        const char *ln = T(apps[wins[i].app].name);
        if (ln[0] == UNI_MARK) gfx_text_fit(bx + 15, TASKBAR_Y + 5, ln, wins[i].minimized ? DARKGRAY : tc, 32, 0);
        else gfx_text(bx + 15, TASKBAR_Y + 5, label, wins[i].minimized ? DARKGRAY : tc);
    }
tray:;
    int R = BAR_R;
    if (gifrec_active()) {                                      /* идёт запись экрана */
        if ((timer_ticks() / 50) & 1) gfx_disc(R - 392, TASKBAR_Y + 8, 3, RED);
        gfx_text(R - 386, TASKBAR_Y + 5, "REC", RED);
    }
    temp_draw(R - 321, TASKBAR_Y + 5);
    if (sensors_on()) {                                         /* (4.3) пакет «Датчики»: процессор, память, видеокарта */
        int y = TASKBAR_Y + 4, x = R - 332;
        gfx_rect(x + 2, y + 1, 7, 7, GRAY2);                    /* микросхема с ножками */
        gfx_rect(x + 4, y + 3, 3, 3, LIGHTGRAY);
        for (int k = 0; k < 3; k++) { gfx_rect(x, y + 2 + k * 2, 1, 1, LIGHTGRAY); gfx_rect(x + 10, y + 2 + k * 2, 1, 1, LIGHTGRAY);
                                      gfx_rect(x + 3 + k * 2, y, 1, 1, LIGHTGRAY); gfx_rect(x + 3 + k * 2, y + 8, 1, 1, LIGHTGRAY); }
        x = R - 348;                                     /* плашка памяти */
        gfx_rect(x, y + 2, 13, 5, GREEN);
        for (int k = 0; k < 4; k++) gfx_rect(x + 1 + k * 3, y + 3, 2, 3, BLACK);
        for (int k = 0; k < 6; k++) gfx_rect(x + 1 + k * 2, y + 7, 1, 2, YELLOW);
        if (sensors_gpu()) {                                    /* видеокарта с вентилятором */
            x = R - 366;
            gfx_rect(x, y + 1, 14, 7, DARKGRAY);
            gfx_disc(x + 5, y + 4, 2, LIGHTGRAY);
            gfx_rect(x + 9, y + 3, 4, 3, LIGHTGRAY);
            gfx_rect(x + 2, y + 8, 9, 1, YELLOW);
        }
    }
    vol_icon(R - 290, TASKBAR_Y + 3);                    /* (4.4) громкость и яркость */
    sun_icon(R - 274, TASKBAR_Y + 3);
    net_icon(R - 258, TASKBAR_Y + 4);                    /* сеть, Bluetooth, батарея */
    bt_icon(R - 242, TASKBAR_Y + 4);
    bat_icon(R - 228, TASKBAR_Y + 4, 1);
    bell_draw(R - 166, TASKBAR_Y + 2);                       /* колокольчик: центр уведомлений */
    gfx_round(R - 144, TASKBAR_Y + 2, 22, 13, 3, kbd_name() ? RED : DARKGRAY);   /* раскладка: EN / RU */
    gfx_text(R - 141, TASKBAR_Y + 5, kbd_name() ? kbd_name() : "EN", WHITE);
    for (int n = 0; n < WORKSPACES; n++) {                      /* кнопки рабочих столов 1..4 */
        int bx = R - 118 + n * 12;
        gfx_round(bx, TASKBAR_Y + 2, 11, 13, 3, n == cur_ws ? gfx_accent : ws_n[n] ? DARKGRAY : GRAY2);
        char d[2] = { '1' + n, 0 };
        gfx_text(bx + 2, TASKBAR_Y + 5, d, n == cur_ws ? WHITE : ws_n[n] ? LIGHTGRAY : DARKGRAY);
    }
    struct datetime t;
    rtc_read(&t);
    char clock[8];
    ksprintf(clock, "%02d:%02d", t.hour, t.min);
    gfx_text(bar_clock(), TASKBAR_Y + 5, clock, ui_panel() == DARKGRAY ? WHITE : BLACK);
    if (machine_is_virtual() && net_up()) wifi_draw_bars(R - 66, TASKBAR_Y + 3, wifi_current.rssi, wifi_connected);  /* Wi-Fi */
    last_minute = t.min;
panel_done:

    note_draw();
    if (icon_press >= 0 && icon_dragging) {                     /* значок "в руке" */
        char label[10];
        const char *nm = icon_press < DESK_APPS ? desk_labels[icon_press] : ditems[icon_press - DESK_APPS].name;
        memcpy(label, nm, 8); label[8] = 0;
        gfx_rect(cur_px - 18, cur_py - 12, 36, 24, LIGHTGRAY);
        gfx_frame(cur_px - 18, cur_py - 12, 36, 24, BLUE);
        gfx_text(cur_px - 16, cur_py - 3, label, BLACK);
    }
    if (menu_open) {                                            /* меню Runix */
        gfx_rect(2, TASKBAR_Y - 38, 84, 37, BLACK);
        gfx_rect(3, TASKBAR_Y - 37, 82, 35, LIGHTGRAY);
        for (int i = 0; i < 3; i++) gfx_text(8, TASKBAR_Y - 34 + i * 11, menu_items[i], BLACK);
    }
}

/* ------------------------------------------------------------
   Меню (по правой кнопке) и окошко ввода имени. Пока они на
   экране, стол ждёт: выбери пункт или нажми Esc.
   ------------------------------------------------------------ */
static int inside(int px, int py, int x, int y, int w, int h);

static void wait_release(void)
{
    int x, y, b;
    do { mouse_get(&x, &y, &b); sleep_ms(10); } while (b & 3);
}

static void (*const *menu_icons)(void);    /* значки пунктов для следующего desk_menu (0 — без значков) */
static int menu_typing, menu_typed;          /* меню Runix: буква на клавиатуре — начать поиск */

/* (4.4) меню с подменю: главное меню остаётся на экране, пока открыт раздел.
   menu_parent — что рисовать позади; щелчок по нему — desk_menu
   вернёт -4 и номер пункта в menu_parent_hit. menu_sel0 — с какого пункта начать. */
static struct { const char **items; int n, x, y, sel; void (*const *icons)(void); } menu_parent;
static int menu_parent_hit = -1;
static const char **menu_main;                 /* (4.7) главное меню: в теме Windows 95 слева синяя полоса с названием */
#define MBAND(it) (gfx_style == ST_95 && (it) == menu_main ? 18 : 0)
int menu_sel0;
static void menu_geom(const char **items, int n, int icons, int *x, int *y, int *w, int *h, int *rh, int *tx)
{
    *rh = big_ui() ? 18 : icons ? 16 : 13; *tx = (icons ? 22 : 6) + MBAND(items);
    while (*rh > 13 && n * *rh + 4 > TASKBAR_Y) --*rh;        /* (4.7) длинный список на маленьком экране: строки пониже, чтобы верхние не ушли за край */
    *w = 0; *h = n * *rh + 4;
    for (int i = 0; i < n; i++) if (gfx_tw(T(items[i])) + *tx + 6 > *w) *w = gfx_tw(T(items[i])) + *tx + 6;
    if (*x + *w > WORK_W) *x = WORK_W - *w;
    if (*y + *h > TASKBAR_Y) *y = TASKBAR_Y - *h;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}
static void menu_draw(const char **items, int n, void (*const *icons)(void), int x, int y, int w, int h, int rh, int tx, int sel)
{
    gfx_dark(ui_dark());                            /* тёмные окна — и меню тёмное */
    gfx_box(x, y, w, h);
    int bd = MBAND(items);
    if (bd) {                                       /* «Runix», повёрнутое набок */
        static const char nm[] = "Runix " RUNIX_VERSION;
        gfx_rect(x + 2, y + 2, bd - 2, h - 4, rgb_color(0, 0, 128));
        for (int i = 0; nm[i]; i++) for (int k = 0; k < 128; k++)
            if (vga_font16(nm[i])[k / 8] & 128 >> k % 8) gfx_rect(x + 2 + k / 8, y + h - 6 - i * 8 - k % 8, 1, 1, LIGHTGRAY);
    }
    for (int i = 0; i < n; i++) {
        if (i == sel) { gfx_round(x + 2 + bd, y + 2 + i * rh, w - 4 - bd, rh, 3, ui_title()); if (gfx_style == ST_AERO) gfx_gloss(x + 2, y + 2 + i * rh, w - 4, rh); }
        if (big_ui()) gfx_text16(x + tx, y + 3 + i * rh, T(items[i]), i == sel ? WHITE : BLACK);
        else gfx_text(x + tx, y + 4 + i * rh + (rh - 11) / 2, T(items[i]), i == sel ? WHITE : BLACK);
        if (icons && icons[i]) {
            int dk = fs_setting_get(SET_DARK);
            small_icon(icons[i], x + 3 + bd, y + 4 + i * rh, 16, 12);
            gfx_dark(dk);
        }
    }
    gfx_dark(0);
}
int desk_menu(const char **items, int n, int x, int y)
{
    void (*const *icons)(void) = menu_icons;
    menu_icons = 0;
    int typing = menu_typing;
    menu_typing = 0;
    int sel = menu_sel0 > 0 && menu_sel0 < n ? menu_sel0 : 0;
    menu_sel0 = 0;
    int w, h, rh, tx, px, py, pb;
    menu_geom(items, n, icons != 0, &x, &y, &w, &h, &rh, &tx);
    int has_p = menu_parent.items != 0, qx = menu_parent.x, qy = menu_parent.y, qw = 0, qh = 0, qrh = 0, qtx = 0;
    if (has_p) menu_geom(menu_parent.items, menu_parent.n, menu_parent.icons != 0, &qx, &qy, &qw, &qh, &qrh, &qtx);
    menu_parent_hit = -1;
    wait_release();
    gfx_busy = 0;                                   /* ждём человека — стрелка, а не часики */
    for (;;) {
        render();
        if (has_p) menu_draw(menu_parent.items, menu_parent.n, menu_parent.icons, qx, qy, qw, qh, qrh, qtx, menu_parent.sel);
        menu_draw(items, n, icons, x, y, w, h, rh, tx, sel);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        for (;;) {                                           /* ждём, что сделает человек */
            if (key_ready()) {
                int k = getkey();
                if (has_p && (k == KEY_ESC || k == KEY_LEFT)) { dirty = 1; return -5; }   /* назад в главное меню */
                if (k == KEY_ESC) { dirty = 1; return -1; }
                if (k == '\n' || k == ' ' || (!has_p && k == KEY_RIGHT && items[sel][strlen(items[sel]) - 1] == '>')) { dirty = 1; return sel; }
                if (typing && ((k > ' ' && k < 127) || letter_key(k))) { menu_typed = k; dirty = 1; return -3; }   /* буква — поиск */
                if (k == KEY_UP) sel = (sel + n - 1) % n;
                if (k == KEY_DOWN) sel = (sel + 1) % n;
                break;
            }
            int moved = mouse_get(&px, &py, &pb);
            int over = inside(px, py, x, y, w, h) ? (py - y - 2) / rh : -1;
            if (over >= n) over = -1;
            int pover = has_p && over < 0 && inside(px, py, qx, qy, qw, qh) ? (py - qy - 2) / qrh : -1;
            if (pover >= menu_parent.n) pover = -1;
            if (pb & 3) {
                wait_release(); dirty = 1;
                if ((pb & 1) && pover >= 0) { menu_parent_hit = pover; return -4; }   /* щелчок по главному меню */
                return (pb & 1) ? over : -1;
            }
            if (moved && over >= 0 && over != sel) { sel = over; break; }
            if (moved) gfx_cursor(px, py);
            sleep_ms(10);
        }
    }
}

/* Вопрос "Вы уверены?" с кнопками Yes / No. Y или Enter — да, N или Esc — нет.
   (4.3) desk_ask — то же с другим заголовком и кнопками; warn — жёлтый заголовок со знаком «!» */
u32 desk_ask_until;
int desk_ask(const char *title, const char *question, const char *yes, const char *no, int warn)
{
    int px, py, pb, W = warn ? 430 : 240, bw = 60;
    if (gfx_tw(T(yes)) + 12 > bw) bw = gfx_tw(T(yes)) + 12;    /* длинное слово на кнопке */
    if (gfx_tw(T(no)) + 12 > bw) bw = gfx_tw(T(no)) + 12;
    if (bw > (warn ? 130 : 78)) bw = warn ? 130 : 78;          /* две кнопки помещаются рядом */
    int x = (WORK_W - W) / 2, y = (TASKBAR_Y - 54) / 2;
    while (key_ready()) getkey();
    wait_release();
    gfx_busy = 0;                                   /* ждём человека — стрелка, а не часики */
    int bx1 = x + W / 6, bx2 = x + W - W / 6 - bw;
    for (;;) {
        render();
        gfx_dark(ui_dark());                        /* тёмные окна — и меню тёмное */
        gfx_box(x, y, W, 54);
        gfx_round(x + 1, y + 1, W - 2, 11, 4, warn ? YELLOW : RED);
        gfx_rect(x + 1, y + 6, W - 2, 6, warn ? YELLOW : RED);
        int tx = x + 5;
        if (warn) {                                 /* знак ⚠: треугольник с «!» */
            for (int r = 0; r < 9; r++) gfx_rect(x + 9 - r / 2, y + 2 + r, r + 1, 1, BLACK);
            gfx_rect(x + 9, y + 4, 1, 4, YELLOW); gfx_rect(x + 9, y + 9, 1, 1, YELLOW);
            tx = x + 20;
        }
        gfx_text(tx, y + 3, T(title), warn ? BLACK : WHITE);
        gfx_text_fit(x + 8, y + 17, T(question), BLACK, W - 16, 1);
        gfx_button(bx1, y + 34, bw, 14, T(yes), GREEN);
        gfx_button(bx2, y + 34, bw, 14, T(no), RED);
        gfx_dark(0);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        for (;;) {
            if (key_ready()) {
                int k = getkey();
                if (k == 'y' || k == 'Y') { dirty = 1; return 1; }
                if (k == 'n' || k == 'N' || k == KEY_ESC || k == '\n') { dirty = 1; return 0; }
            }
            if (desk_ask_until && (int)(timer_ticks() - desk_ask_until) > 0) { dirty = 1; return 0; }
            int moved = mouse_get(&px, &py, &pb);
            if (pb & 1) {
                wait_release();
                dirty = 1;
                if (inside(px, py, bx1, y + 34, bw, 14)) return 1;
                if (inside(px, py, bx2, y + 34, bw, 14)) return 0;
                break;
            }
            if (moved) gfx_cursor(px, py);
            sleep_ms(10);
        }
    }
}
int desk_confirm(const char *question) { return desk_ask("Are you sure?", question, "Yes", "No", 0); }

/* Предупреждение с кнопкой OK (текст переносится по словам). Enter, Esc или щелчок — закрыть */
void desk_warn(const char *title, const char *text)
{
    int px, py, pb, W = 360;
    static char lines[6][48];
    int nl = 0, cols = (W - 16) / 8;
    const char *t = T(text);
    while (*t && nl < 6) {                          /* по словам в строки */
        int n = strlen(t), cut = n <= cols ? n : cols;
        if (n > cols) { while (cut > 0 && t[cut] != ' ') cut--; if (!cut) cut = cols; }
        memcpy(lines[nl], t, cut); lines[nl][cut] = 0; nl++;
        t += cut; while (*t == ' ') t++;
    }
    int H = 34 + nl * 11;
    int x = (WORK_W - W) / 2, y = (TASKBAR_Y - H) / 2;
    while (key_ready()) getkey();
    wait_release();
    gfx_busy = 0;
    for (;;) {
        render();
        gfx_dark(ui_dark());
        gfx_box(x, y, W, H);
        gfx_round(x + 1, y + 1, W - 2, 11, 4, rgb_color(230, 150, 0));
        gfx_rect(x + 1, y + 6, W - 2, 6, rgb_color(230, 150, 0));
        gfx_text(x + 5, y + 3, T(title), BLACK);
        for (int i = 0; i < nl; i++) gfx_text(x + 8, y + 16 + i * 11, lines[i], BLACK);
        gfx_button(x + W / 2 - 30, y + H - 17, 60, 14, "OK", BLUE);
        gfx_dark(0);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        for (;;) {
            if (key_ready()) { int k = getkey(); if (k == '\n' || k == KEY_ESC || k == ' ') { dirty = 1; return; } }
            int moved = mouse_get(&px, &py, &pb);
            if (pb & 1) { wait_release(); dirty = 1; if (inside(px, py, x + W / 2 - 30, y + H - 17, 60, 14)) return; break; }
            if (moved) gfx_cursor(px, py);
            sleep_ms(10);
        }
    }
}

int web_dt_open;                                        /* (4.1) web.c: открыты инструменты разработчика (Esc — им) */
int desk_prompt_enter;                                  /* (4.1) последний desk_prompt закрыли Enter (а не Esc) — даже пустым */
int desk_prompt_hide;                                   /* (4.7) 1 — вместо букв звёздочки (пароль документа) */
int desk_prompt(const char *title, char *buf, int max)
{
    int n = strlen(buf), px, py, pb, was = 1;
    const int W = 300, vis = (W - 24) / 8;          /* сколько букв видно в поле */
    int x = (WORK_W - W) / 2, y = (TASKBAR_Y - 52) / 2;
    while (key_ready()) getkey();
    gfx_busy = 0;                                   /* ждём человека — стрелка, а не часики */
    for (;;) {
        render();
        gfx_dark(ui_dark());                        /* тёмные окна — и меню тёмное */
        gfx_box(x, y, W, 52);
        gfx_round(x + 1, y + 1, W - 2, 11, 4, ui_title());
        gfx_rect(x + 1, y + 6, W - 2, 6, ui_title());
        gfx_text(x + 5, y + 3, T(title), WHITE);
        gfx_rect(x + 8, y + 17, W - 16, 12, WHITE);
        gfx_frame(x + 8, y + 17, W - 16, 12, DARKGRAY);
        int from = n > vis - 1 ? n - (vis - 1) : 0;     /* длинный текст — виден конец */
        for (int i = from; i < n; i++) gfx_char(x + 11 + (i - from) * 8, y + 19, desk_prompt_hide ? '*' : buf[i], BLACK);
        gfx_rect(x + 11 + (n - from) * 8, y + 19, 2, 8, BLUE);
        gfx_button(x + 8, y + 34, 90, 13, "OK", GREEN);
        gfx_button(x + W - 98, y + 34, 90, 13, T("Cancel"), RED);
        gfx_dark(0);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        /* (4.7) ждать самим: getkey() без клавиши перерисовал бы стол поверх окошка */
        int k = 0;
        while (!k) {
            if (key_ready()) { k = getkey(); break; }
            int ox = px, oy = py;
            mouse_get(&px, &py, &pb);
            if (px != ox || py != oy) gfx_cursor(px, py);
            if ((pb & 1) && !was && inside(px, py, x + 8, y + 34, 90, 13)) k = '\n';
            if ((pb & 1) && !was && inside(px, py, x + W - 98, y + 34, 90, 13)) k = KEY_ESC;
            was = pb & 1;
            sleep_ms(8);
        }
        if (k == KEY_ESC) { wait_release(); dirty = 1; return 0; }
        if (k == '\n') { wait_release(); dirty = 1; desk_prompt_enter = 1; return n > 0; }
        if (k == KEY_CLIPHIST && smile_req) clip_history_menu();
        else if (k == '\b') { if (n) buf[--n] = 0; }
        else if (((k >= ' ' && k < 127) || letter_key(k)) && n < max) { buf[n++] = k; buf[n] = 0; }   /* любые буквы, пробел, / */
    }
}

/* ------------------------------------------------------------
   Мышь и клавиатура
   ------------------------------------------------------------ */
static int inside(int px, int py, int x, int y, int w, int h)
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

/* ------------------------------------------------------------
   Меню Runix (кнопка слева внизу, или Ctrl+R): разделы, а в
   каждом разделе — программы.
   ------------------------------------------------------------ */
static void ic_folder_programs(void), ic_games(void), ic_settings(void), ic_util(void),
            ic_lock(void), ic_console(void), ic_reboot(void), ic_power(void), ic_reader(void), ic_program(void);
static void ic_file(void) { ic_page(LIGHTBLUE); }
static void ic_folder(void) { ic_folder_shape(0); }

/* ------------------------------------------------------------
   Поиск: программы (по имени, и по-русски тоже) и файлы на диске.
   В меню Runix просто начните печатать — или пункт "Search...".
   ------------------------------------------------------------ */
#define FOUND_MAX 24
static char found_name[FOUND_MAX][FS_PATH_MAX];
static int  found_app[FOUND_MAX], nfound;

int has_ci(const char *s, const char *q)       /* q внутри s, без разницы большие/маленькие */
{
    int n = strlen(q);
    for (int i = 0; s[i]; i++) {
        int k = 0;
        while (k < n && s[i + k]) {
            int a = (u8)s[i + k], b = (u8)q[k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            int ia = cyr_index(a), ib = cyr_index(b);       /* кириллица: строчная = заглавная */
            if (ia >= 0 && ib >= 0) { a = ia % 33; b = ib % 33; }
            if (a != b) break;
            k++;
        }
        if (k == n) return 1;
    }
    return 0;
}

/* поиск в тексте файла: q_utf8 — запрос в UTF-8 (как в файлах), большие/маленькие латинские — всё равно */
static char q_utf8[100];
#define SEARCH_BUF ((char *)0xC00000)                 /* временная память (та же, что у загрузок) */
static int text_name(const char *n)
{
    static const char *ext[] = { ".txt", ".c", ".h", ".bas", ".md", ".html", ".htm", ".css", ".csv", ".log", ".sheet", ".asm", ".sh", ".py", ".sall", ".cpp", ".rs", ".lua", 0 };
    int l = strlen(n);
    for (int i = 0; ext[i]; i++) { int e = strlen(ext[i]); if (l > e && !strcmp(n + l - e, ext[i])) return 1; }
    return 0;
}
static int file_has(const char *path, u32 size)
{
    if (size == 0 || size > 65536 || !q_utf8[0]) return 0;
    int n = fs_read_file(path, SEARCH_BUF, 65536);
    int ql = strlen(q_utf8);
    for (int i = 0; i + ql <= n; i++) {
        int k = 0;
        while (k < ql) {
            int a = (u8)SEARCH_BUF[i + k], b = (u8)q_utf8[k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            k++;
        }
        if (k == ql) return 1;
    }
    return 0;
}

static void find_files(const char *dir, const char *q, int depth)
{
    if (depth > 4 || nfound >= FOUND_MAX) return;
    struct fs_item (*items)[64] = (struct fs_item (*)[64])0x1B50000;   /* (4.1) 19 КБ — в свободной памяти 27 МБ (ядро 64 бит упиралось в стек) */
    int n = fs_list(dir, items[depth], 64);
    for (int i = 0; i < n && nfound < FOUND_MAX; i++) {
        char p[FS_PATH_MAX + 32];
        ksprintf(p, "%s/%s", strcmp(dir, "/") ? dir : "", items[depth][i].name);
        if (strlen(p) >= FS_PATH_MAX) continue;
        if (items[depth][i].is_dir) {
            if (!strcmp(p, "/sys") || !strcmp(p, "/trash") || !strcmp(p, "/data") || !strcmp(p, "/usb") || !strcmp(p, "/mac") || !strcmp(p, "/data/webcache")) continue;
            if (has_ci(items[depth][i].name, q)) { ksprintf(found_name[nfound], "%s", p); found_app[nfound++] = -2; }
            find_files(p, q, depth + 1);
        } else if (has_ci(items[depth][i].name, q)) { ksprintf(found_name[nfound], "%s", p); found_app[nfound++] = -1; }
        else if (text_name(items[depth][i].name) && file_has(p, items[depth][i].size)) { ksprintf(found_name[nfound], "%s", p); found_app[nfound++] = -3; }   /* слово внутри файла */
    }
}

static int panel_query(char *q, int max);
/* (4.5) поле поиска на панели задач: щелчок — и печатаете прямо в нём */
static void search_field(const char *q, int typing)
{
    int x = 62, y = TASKBAR_Y + 2, w = SEARCH_W;
    if (gfx_style == ST_95) { gfx_rect(x, y, w, 13, WHITE); gfx_bevel(x, y, w, 13, 1); typing |= 2; }
    else gfx_round(x, y, w, 13, 6, typing ? WHITE : LIGHTGRAY);
    gfx_disc(x + 9, y + 6, 4, DARKGRAY);                      /* лупа */
    gfx_disc(x + 9, y + 6, 2, typing ? WHITE : LIGHTGRAY);
    gfx_rect(x + 12, y + 9, 3, 2, DARKGRAY);
    int vis = (w - 26) / 8, n = strlen(q), from = n > vis - 1 ? n - (vis - 1) : 0;
    if (typing & 1 || n) gfx_text(x + 18, y + 3, q + from, BLACK);
    else gfx_text(x + 18, y + 3, T("Search"), DARKGRAY);
    if (typing & 1 && (timer_ticks() / 50) % 2 == 0) gfx_rect(x + 18 + gfx_tw(q + from), y + 2, 1, 9, BLUE);
}
static int panel_query(char *q, int max)       /* 1 — Enter с текстом, 0 — Esc или щелчок мимо */
{
    int n = strlen(q), px, py, pb, r = -1;
    while (key_ready()) getkey();
    wait_release();
    gfx_busy = 0;
    ksprintf(search_q, "%s", q); search_typing = 1;
    while (r < 0) {
        render();
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        u32 t = timer_ticks();
        while (!key_ready() && timer_ticks() - t < 25) {      /* курсор мигает */
            mouse_get(&px, &py, &pb);
            if (pb & 3) { wait_release(); if (!inside(px, py, 62, TASKBAR_Y, SEARCH_W, PANEL_H)) r = 0; break; }
            gfx_cursor(px, py);
            sleep_ms(10);
        }
        if (r >= 0 || !key_ready()) continue;
        int k = getkey();
        if (k == KEY_ESC) r = 0;
        else if (k == '\n') r = n > 0;
        else if (k == '\b') { if (n) q[--n] = 0; }
        else if (((k >= ' ' && k < 127) || letter_key(k)) && n < max) { q[n++] = k; q[n] = 0; }
        ksprintf(search_q, "%s", q);
    }
    search_typing = 0; search_q[0] = 0; dirty = 1;
    return r;
}
void search_for(char *q);
static void search(int first_key)
{
    char q[32];
    q[0] = 0;
    if (first_key) { q[0] = (char)first_key; q[1] = 0; }
    if (panel_vert ? !desk_prompt("Search: programs and files", q, 30) || !q[0] : !panel_query(q, 30)) return;
    search_for(q);
}
void search_for(char *q)
{
    static const char *const ext[5] = { "Gemini", "ChatGPT", "Claude", "Chrome", "Brave" };
    for (int i = 0; i < 5 && strlen(q) > 2; i++)       /* (4.7) программы внутри Chrome и Brave — открыть сразу */
        if (has_ci(ext[i], q) && (i < 4 ? chrome_path(0) && !parental_blocked("chrome") : brave_path(0) && !parental_blocked("brave"))) { open_ext(ext[i]); return; }
    nfound = 0;
    for (int a = 0; a < APP_PROG0 && nfound < FOUND_MAX; a++)
        if (has_ci(apps[a].name, q) || has_ci(apps[a].title, q) || has_ci(T(apps[a].name), q) || has_ci(T(apps[a].title), q)) {
            ksprintf(found_name[nfound], "%s", T(apps[a].name));
            found_app[nfound++] = a;
        }
    {                                                 /* запрос -> UTF-8: так написан текст в файлах */
        int n = 0;
        for (const u8 *c = (const u8 *)q; *c && n < 95; c++) {
            int cp = *c < 128 ? *c : code_to_cp(*c);
            if (cp < 0x80) q_utf8[n++] = cp;
            else if (cp < 0x800) { q_utf8[n++] = 0xC0 | cp >> 6; q_utf8[n++] = 0x80 | (cp & 63); }
            else { q_utf8[n++] = 0xE0 | cp >> 12; q_utf8[n++] = 0x80 | (cp >> 6 & 63); q_utf8[n++] = 0x80 | (cp & 63); }
        }
        q_utf8[n] = 0;
        if (strlen(q) < 3) q_utf8[0] = 0;              /* по тексту — от 3 букв, иначе найдётся всё */
    }
    find_files("/", q, 0);
    u32 dsz;
    if (fs_stat("/data", &dsz) == 2) find_files("/data", q, 1);   /* раздел Data на жёстком диске */
    if (!nfound) { char m[60]; ksprintf(m, "%s: %s", T("Nothing found"), q); notify(m); return; }
    static const char *labels[FOUND_MAX];
    static char lab_text[FOUND_MAX][FS_PATH_MAX + 20];
    static void (*icons[FOUND_MAX])(void);
    for (int i = 0; i < nfound; i++) {
        labels[i] = found_name[i];
        if (found_app[i] == -3) { ksprintf(lab_text[i], "%s  (%s)", found_name[i], T("in the text")); labels[i] = lab_text[i]; }
        icons[i] = found_app[i] >= 0 ? (app_icon(found_app[i])) :
                   found_app[i] == -2 ? ic_folder : ic_file;
    }
    menu_icons = icons;
    int r = panel_vert ? desk_menu(labels, nfound, 40, 30) : desk_menu(labels, nfound, 62, gfx_shift ? 0 : TASKBAR_Y);   /* (4.5) над полем поиска */
    if (r < 0) return;
    if (found_app[r] >= 0) { desk_open(found_app[r]); return; }
    char *p = found_name[r], *slash = p;
    for (char *c = p; *c; c++) if (*c == '/') slash = c;
    if (found_app[r] == -2) { if (fs_chdir(p)) desk_open(APP_FILES); return; }
    char dir[FS_PATH_MAX];
    int dl = slash - p;
    memcpy(dir, p, dl); dir[dl] = 0;
    if (!dl) ksprintf(dir, "/");
    files_open_path(dir, slash + 1);
}

/* Последние открытые программы (до 5) — в байтах настроек 48..52 (номер + 1) */
static void recent_add(int app)
{
    if (app >= APP_PROG0 || !apps[app].icon || !strcmp(apps[app].name, "Trash") || !strcmp(apps[app].name, "Console")) return;
    int r[5], n = 0;
    r[n++] = app;
    for (int i = 0; i < 5 && n < 5; i++) {
        int v = fs_setting_get(SET_RECENT + i) - 1;
        if (v >= 0 && v != app && v < APP_PROG0) r[n++] = v;
    }
    for (int i = 0; i < 5; i++) {
        int v = i < n ? r[i] + 1 : 0;
        if (fs_setting_get(SET_RECENT + i) != v) fs_setting_set(SET_RECENT + i, v);
    }
}

void open_ext(const char *name);

void desk_power(int i)                              /* 0 — заблокировать, консоль, перезагрузка, выключить, сон, 5 — другой человек */
{
    if (i == 0) { if (user_has_password()) lock_screen(); }
    if (i == 1) leave = 1;
    if (i == 2 || i == 3) lx_quit_wait();
    if (i == 2) reboot();
    if (i == 3) shutdown();
    if (i == 4) { power_sleep(); bg_dirty = 1; }   /* (с 3.1) сон */
    if (i == 5) { switch_req = 1; leave = 1; }     /* (4.1) другой пользователь — вход заново */
    dirty = bg_dirty = 1;
}
/* (4.7) картинка окна над его кнопкой: какое окно под стрелкой на панели; нарисовать одно это окно */
static int btn_win(int x, int y)
{
    int i, a;
    if (panel_vert == 2) return x < WORK_W || (i = (y - 2) / 28) >= dock_n() || (a = dock_app(i)) < 0 ? -1 : find_window(a);
    if (panel_vert) i = x < WORK_W || y < VBTN_Y ? -1 : (y - VBTN_Y) / 15;
    else i = y < TASKBAR_Y || x < TASK_X0 || (x - TASK_X0) / 49 >= TASK_BUTTONS ? -1 : (x - TASK_X0) / 49;
    return i < nwins && (!panel_vert || i < vbuttons()) ? i : -1;
}
void desk_solo(int i, int *r)
{
    struct window *w = &wins[i];
    r[0] = w->x; r[1] = w->y; r[2] = w->w; r[3] = w->h;
    render_window(w, 1);
}
void desk_render(void) { render(); }
int desk_where(int px, int py) { int i = window_at(px, py); if (i >= 0) to_front(i); dirty = 1; return i; }
static void start_menu(void)
{
    if (panel_vert == 2 && ext_ready()) { kbd_op(KBD_GNOME, 0, 0); return; }   /* (4.7) «Обзор» (gnome.c) */
    /* сверху — поиск и последние программы, ниже — разделы и выключение */
    static const char *fixed[] = { "Programs  >", "Games     >", "System    >", "Utilities >",
                                    "Lock screen", "Full-screen console", "Reboot", "Shut down", "Sleep", "Switch user" };
    static const char *sections[4][36] = {
        { "Browser", "Weather", "Maps", "Translator", "Store", "Files", "Commander", "Notepad", "Table", "Slides", "Code", "Fonts", "Reader", "Player", "Video", "Video editor", "YouTube", "Composer", "Chat", "Mail", "Send files", "Learn", "Calc", "Paint", "Viewer", "Music", "Calendar", "Clock", 0 },
        { "Chess", "Checkers", "Solitaire", "Tetris", "Kolobok", "Arkanoid", "Invaders", "Race", "Jump", "Tanks", "Duel", "Crystals 3D", "Battleship", "Sokoban", "Pong", "Maze", "Mines", "Moles", "2048", "Snake 2", "Snake", "Blocks", "Paddle", "XO", "Records", 0 },
        { "Settings", "System", "Monitor", "Tasks", "Saver", "Program rights", "Disk space", "Hardware report", 0 },
        { "Utility", "Terminal", "Bytes", "Piano", "Trash", 0 },
    };
    static void (*const fixed_icons[10])(void) = { ic_folder_programs, ic_games, ic_settings, ic_util,
                                                  ic_lock, ic_console, ic_reboot, ic_power, ic_lock, ic_lock };
    static const char *top[16];
    static void (*icons_top[16])(void);
    int recent[5], nr = 0, n = 0;
    {   /* (4.6) установленные браузеры — в конце списка */
        int k = 0; while (sections[0][k] && strcmp(sections[0][k], "Runi") && !ext_icon(sections[0][k])) k++;
        if (runi_installed()) sections[0][k++] = "Runi";      /* (4.7) */
        if (chrome_path(0) && !parental_blocked("chrome")) { sections[0][k++] = "Chrome"; sections[0][k++] = "Gemini"; sections[0][k++] = "ChatGPT"; sections[0][k++] = "Claude"; }   /* (4.7) сайты в своём окне Chrome */
        if (brave_path(0) && !parental_blocked("brave")) sections[0][k++] = "Brave";
        sections[0][k] = 0;
    }
    for (int i = 0; i < 5; i++) {
        int v = fs_setting_get(SET_RECENT + i) - 1;
        if (v >= 0 && v < APP_PROG0) { recent[nr++] = v; top[n] = apps[v].name; icons_top[n++] = apps[v].icon; }
    }
    extern int find_program(const char *name, char *path);
    char nyp[FS_PATH_MAX + 8];
    int ny = fs_ready() && find_program("newyear", nyp);        /* (4.7) отсчёт до Нового года */
    if (ny) { top[n] = "New Year"; icons_top[n++] = ic_newyear; }
    int first_fixed = n;
    for (int i = 0; i < 10; i++) { top[n] = fixed[i]; icons_top[n++] = fixed_icons[i]; }
    menu_icons = icons_top;
    menu_typing = 1;
    int mrh = big_ui() ? 18 : 16;                   /* высота строки меню */
    menu_main = top;
    int my = gfx_shift || panel_vert ? 0 : TASKBAR_Y - n * mrh - 4;   /* панель сверху или сбоку — меню сверху (кадр "прокручен", см. gfx.c) */
    int tw = 0;                                     /* ширина меню */
    for (int i = 0; i < n; i++) if (gfx_tw(T(top[i])) + 28 > tw) tw = gfx_tw(T(top[i])) + 28;
    tw += MBAND(top);
    int mx = panel_vert && !gfx_xshift ? WORK_W - tw : 2;   /* панель справа — меню у её левого края */
    if (my < 0) my = 0;
    int r = desk_menu(top, n, mx, my);
  again:
    if (r == -3) { search(menu_typed); dirty = 1; return; }     /* начали печатать — поиск */
    if (r >= 0 && r < nr) { desk_open(recent[r]); dirty = 1; return; }
    if (ny && r == nr) { pwin_start(nyp, ""); dirty = 1; return; }
    int fi = r - first_fixed;                       /* номер среди постоянных пунктов */
    if (fi >= 0 && fi < 4) {
        int k = 0;
        static void (*icons[36])(void);
        while (sections[fi][k]) { icons[k] = ext_icon(sections[fi][k]) ? ext_icon(sections[fi][k]) : strcmp(sections[fi][k], "Hardware report") ? apps[app_by_name(sections[fi][k])].icon : ic_settings; k++; }
        menu_icons = icons;
        int sy = my + r * mrh;
        if (sy + k * mrh + 4 > TASKBAR_Y) sy = TASKBAR_Y - k * mrh - 4;
        if (sy < 0) sy = 0;
        int sw = 0;                                 /* подменю — справа от главного (панель справа — слева) */
        for (int i = 0; i < k; i++) if (gfx_tw(T(sections[fi][i])) + 28 > sw) sw = gfx_tw(T(sections[fi][i])) + 28;
        menu_parent.items = top; menu_parent.n = n; menu_parent.x = mx; menu_parent.y = my;   /* (4.4) главное меню — остаётся видно */
        menu_parent.sel = r; menu_parent.icons = icons_top;
        int a = desk_menu(sections[fi], k, mx > 2 ? mx - sw - 2 : 4 + tw, sy);
        menu_parent.items = 0;
        if (a >= 0 && ext_icon(sections[fi][a])) open_ext(sections[fi][a]);
        else if (a >= 0 && !strcmp(sections[fi][a], "Hardware report")) { desk_open(APP_TERMINAL); term_type("hwtest\n"); }   /* (4.4) отчёт на флешку */
        else if (a >= 0) desk_open(app_by_name(sections[fi][a]));
        else if (a == -4) { r = menu_parent_hit; goto again; }            /* щёлкнули другой пункт главного меню */
        else if (a == -5) {                                               /* Esc / стрелка влево — назад в главное меню */
            menu_icons = icons_top; menu_sel0 = r; menu_typing = 1;
            r = desk_menu(top, n, mx, my);
            if (r >= 0 || r == -3) goto again;
        }
    }
    desk_power(fi - 4);
}

static void open_trash(void)        /* значок Trash: окно Files в папке корзины */
{
    char p[FS_PATH_MAX];
    trash_path(p);
    if (fs_chdir(p)) desk_open(APP_FILES);
}

static void item_path(int k, char *path) { ksprintf(path, "%s/%s", desk_dir, ditems[k].name); }

static void open_desk_item(int k)
{
    int la;
    char lp[FS_PATH_MAX];
    if (ends(ditems[k].name, ".lnk") && lnk_read(ditems[k].name, &la, lp)) {   /* ярлык */
        if (la >= 0) { desk_open(la); return; }
        u32 sz;
        if (fs_stat(lp, &sz) == 2) { if (fs_chdir(lp)) desk_open(APP_FILES); return; }
        char dir[FS_PATH_MAX];
        const char *b = lp;
        for (const char *c = lp; *c; c++) if (*c == '/') b = c + 1;
        int dl = b - lp - 1;
        if (dl <= 0) ksprintf(dir, "/"); else { memcpy(dir, lp, dl); dir[dl] = 0; }
        files_open_path(dir, b);
        return;
    }
    if (ditems[k].is_dir) {
        char path[FS_PATH_MAX];
        item_path(k, path);
        if (fs_chdir(path)) desk_open(APP_FILES);
    } else files_open_path(desk_dir, ditems[k].name);
    bg_dirty = 1;
}

/* Правая кнопка мыши (или F10): меню того, на что показывает указатель */
static void on_right(int px, int py)
{
    char path[FS_PATH_MAX], name[48], to[FS_PATH_MAX];
    for (int i = nwins - 1; i >= 0; i--) {              /* над окном? */
        struct window *w = &wins[i];
        if (w->minimized || (!desk_full_on && !inside(px, py, w->x, w->y, w->w, w->h))) continue;
        if (i != nwins - 1) return;
        int x, y, cw, ch, lx, ly;
        content_rect(w, &x, &y, &cw, &ch);
        if (!inside(px, py, x, y, cw, ch) || !to_local(w, px, py, &lx, &ly)) return;
        if (w->app >= APP_PROG0) pwin_rclick(w->app, lx, ly);    /* окну программы */
        else if (w->app == APP_FILES) files_rclick(lx, ly, px, py);
        return;
    }
    if (py >= TASKBAR_Y || px >= WORK_W) return;
    if (desk_widget_on(4) && inside(px, py, wg_x(), wg_y(4), WG_W, 50)) {   /* погода и деньги: обновить */
        weather_widget_refresh();
        bg_dirty = dirty = 1;
        return;
    }
    if (desk_widget_on(2) && inside(px, py, wg_x(), note_y(), WG_W, 70)) {   /* заметка */
        static const char *nitems[] = { "Edit note", "Hide note" };
        int r = desk_menu(nitems, 2, px, py);
        if (r == 0) edit_note();
        if (r == 1) { int v = fs_setting_get(SET_WIDGETS_OFF); fs_setting_set(SET_WIDGETS_OFF, (v == 1 ? 14 : v) | 8); dirty = 1; }
        return;
    }
    for (int d = 0; d < DESK_APPS; d++) {               /* над значком Trash: Open / Empty trash */
        int x, y;
        icon_pos(d, &x, &y);
        if (!inside(px, py, x - 6, y, 44, 32) || strcmp(desk_app_names[d], "Trash") != 0) continue;
        static const char *titems[] = { "Open", "Empty trash" };
        int r = desk_menu(titems, 2, px, py);
        if (r == 0) open_trash();
        if (r == 1) {
            if (desk_confirm("Delete everything in the trash?")) { trash_empty_all(); }
        }
        dirty = 1;
        return;
    }
    for (int k = 0; k < nditems; k++) {                 /* над файлом или папкой на столе? */
        int x, y;
        icon_pos(DESK_APPS + k, &x, &y);
        if (!inside(px, py, x - 6, y, 44, 32)) continue;
        static const char *items[] = { "Open", "Rename", "Copy", "Delete (to trash)", "Set as wallpaper" };
        int nl = strlen(ditems[k].name);
        int is_pic = nl > 4 && (strcmp(ditems[k].name + nl - 4, ".pic") == 0 || strcmp(ditems[k].name + nl - 4, ".bmp") == 0);
        int r = desk_menu(items, is_pic ? 5 : 4, px, py);
        item_path(k, path);
        if (r == 0) open_desk_item(k);
        if (r == 1) {
            memcpy(name, ditems[k].name, 48);
            if (desk_prompt("New name", name, 23)) {
                ksprintf(to, "%s/%s", desk_dir, name);
                if (!fs_rename(path, to)) notify(fs_error());
            }
        }
        if (r == 2) { if (!ditems[k].is_dir) clip_set_file(path); }
        if (r == 3 && !trash_put(path)) notify(fs_error());
        if (r == 4) desk_wallpaper_from(path);
        bg_dirty = dirty = 1;
        return;
    }
    static const char *items[] = { "New folder", "New text file", "Paste file", "Next wallpaper", "Settings", "Terminal", "New shortcut", "Line up icons" };
    int r = desk_menu(items, 8, px, py);
    if (r == 7) {                                   /* все значки — снова ровными рядами */
        niconpos = 0;
        icons_save();
        bg_dirty = dirty = 1;
        return;
    }
    if (r == 6) {                                   /* ярлык программы: раздел, потом программа */
        static const char *secs[] = { "Programs  >", "Games     >", "System    >", "Utilities >" };
        static const char *lists[4][32] = {
            { "Browser", "Weather", "Maps", "Translator", "Store", "Files", "Commander", "Notepad", "Table", "Slides", "Code", "Fonts", "Reader", "Player", "Video", "Video editor", "YouTube", "Composer", "Chat", "Mail", "Send files", "Learn", "Calc", "Paint", "Viewer", "Music", "Calendar", "Clock", 0 },
            { "Chess", "Checkers", "Solitaire", "Tetris", "Kolobok", "Arkanoid", "Invaders", "Race", "Jump", "Tanks", "Duel", "Crystals 3D", "Battleship", "Sokoban", "Pong", "Maze", "Mines", "Moles", "2048", "Snake 2", "Snake", "Blocks", "Paddle", "XO", "Records", 0 },
            { "Settings", "System", "Monitor", "Tasks", "Saver", "Program rights", "Disk space", 0 },
            { "Utility", "Terminal", "Bytes", "Piano", 0 } };
        int sct = desk_menu(secs, 4, px, py);
        if (sct >= 0) {
            int k = 0;
            static void (*ic[32])(void);
            while (lists[sct][k]) { ic[k] = apps[app_by_name(lists[sct][k])].icon; k++; }
            menu_icons = ic;
            int a = desk_menu(lists[sct], k, px, py > TASKBAR_Y - k * 13 - 4 ? TASKBAR_Y - k * 13 - 4 : py);
            if (a >= 0) { char w[40]; ksprintf(w, "app %s", lists[sct][a]); desk_make_shortcut(w, T(lists[sct][a])); }
        }
    }
    if (r == 0 || r == 1) {
        ksprintf(name, r == 0 ? "folder" : "note.txt");
        if (desk_prompt(r == 0 ? "New folder: name" : "New text file: name", name, 23)) {
            ksprintf(path, "%s/%s", desk_dir, name);
            u32 sz;
            if (!fs_stat(path, &sz) && !(r == 0 ? fs_mkdir(path) : fs_write_file(path, "", 0))) notify(fs_error());
        }
    }
    if (r == 2) {
        const char *src = clip_file();
        if (src[0] && !file_copy(src, desk_dir)) notify(fs_error());
    }
    if (r == 3) desk_set_look(theme, (wallpaper + 1) % WALL_COUNT == 2 ? 3 : (wallpaper + 1) % WALL_COUNT);
    if (r == 4) desk_open(APP_SETTINGS);
    if (r == 5) desk_open(APP_TERMINAL);
    bg_dirty = dirty = 1;
}

static void on_press(int px, int py)
{
    dirty = 1;
    if (full_press(px, py)) return;
    if (pip_press(px, py)) return;                  /* картинка в картинке — поверх всего */
    if (note_until && note_upd && py < 32 && py >= 6 && px >= note_x && px < WORK_W - 6) { note_until = 1; settings_update_tab(); return; }   /* (4.7) */
    int menu_was_open = 0;
    if (menu_open) {                                /* (старое маленькое меню — больше не открывается) */
        menu_open = 0;
        if (inside(px, py, 2, TASKBAR_Y - 38, 84, 37)) {
            int item = (py - (TASKBAR_Y - 36)) / 11;
            if (item == 0) leave = 1;
            if (item == 1 || item == 2) lx_quit_wait();
            if (item == 1) reboot();
            if (item == 2) shutdown();
            return;
        }
    }
    if (panel_vert && px >= WORK_W) { vpanel_click(px - WORK_W, py); return; }   /* панель сбоку */
    if (py >= TASKBAR_Y) {                          /* панель задач */
        int R = BAR_R, my = gfx_shift ? 0 : py, ly = gfx_shift ? 4 : TASKBAR_Y - 40;   /* (4.7) полоса сверху — и меню сверху */
        if (inside(px, py, 0, TASKBAR_Y, panel_vert ? 88 : 58, PANEL_H) && !menu_was_open) { start_menu(); return; }
        if (!panel_vert && inside(px, py, 62, TASKBAR_Y, SEARCH_W, PANEL_H)) { search(0); return; }   /* (4.5) поле поиска */
        for (int i = 0; !panel_vert && i < nwins && i < TASK_BUTTONS; i++)
            if (inside(px, py, TASK_X0 + i * 49, TASKBAR_Y, 48, PANEL_H)) {
                if (wins[i].minimized) restore_window(i);     /* вернуть */
                else if (i == nwins - 1) minimize(i);       /* по активному — свернуть */
                else to_front(i);
                break;
            }
        if (panel_vert && inside(px, py, bar_clock() - 52, TASKBAR_Y, 96, PANEL_H)) { kbd_op(KBD_GNOME, 1, 0); return; }   /* (4.7) календарь */
        if (inside(px, py, R - 144, TASKBAR_Y, 22, PANEL_H)) { kbd_menu(px - 60, my); return; }
        if (inside(px, py, R - 168, TASKBAR_Y, 22, PANEL_H)) { notes_center(); return; }
        if (inside(px, py, R - 292, TASKBAR_Y, 15, PANEL_H)) { level_popup(1, R - 292 - 80, ly); return; }   /* (4.4) */
        if (inside(px, py, R - 276, TASKBAR_Y, 14, PANEL_H)) { level_popup(2, R - 276 - 80, ly); return; }
        if (inside(px, py, R - 260, TASKBAR_Y, 14, PANEL_H)) { net_click(); return; }
        if (inside(px, py, R - 244, TASKBAR_Y, 12, PANEL_H)) { bt_click(); return; }
        if (sensors_on()) {                                     /* (4.3) «Датчики» */
            if (inside(px, py, R - 230, TASKBAR_Y, 56, PANEL_H)) { pwin_start("/bin/sensors", "bat"); return; }
            if (inside(px, py, R - 333, TASKBAR_Y, 40, PANEL_H)) { pwin_start("/bin/sensors", "cpu"); return; }
            if (inside(px, py, R - 349, TASKBAR_Y, 15, PANEL_H)) { pwin_start("/bin/sensors", "ram"); return; }
            if (sensors_gpu() && inside(px, py, R - 367, TASKBAR_Y, 17, PANEL_H)) { pwin_start("/bin/sensors", "gpu"); return; }
        }
        if (inside(px, py, R - 230, TASKBAR_Y, 56, PANEL_H)) { bat_click(); return; }   /* щелчок по EN/RU */
        for (int n = 0; n < WORKSPACES; n++)
            if (inside(px, py, R - 118 + n * 12, TASKBAR_Y, 11, PANEL_H)) { switch_ws(n); return; }
        if (inside(px, py, R - 70, TASKBAR_Y, 20, PANEL_H)) desk_open(APP_WIFI); /* значок Wi-Fi */
        return;
    }
    for (int i = nwins - 1; i >= 0; i--) {          /* окна — сверху вниз */
        struct window *w = &wins[i];
        if (w->minimized || !inside(px, py, w->x, w->y, w->w, w->h)) continue;
        to_front(i);
        w = &wins[nwins - 1];
        if (inside(px, py, w->x + w->w - 11, TB_Y(w), 9, 8)) {
            close_window(nwins - 1);
            return;
        }
        if (inside(px, py, w->x + w->w - 22, TB_Y(w), 9, 8)) { toggle_maximize(w); return; }
        if (inside(px, py, w->x + w->w - 33, TB_Y(w), 9, 8)) { minimize(nwins - 1); return; }
        if (!w->maximized && inside(px, py, w->x + w->w - 9, w->y + w->h - 9, 9, 9)) {   /* правый нижний угол — менять размер */
            resize_win = nwins - 1;
            return;
        }
        if (py < w->y + TITLE_H) {                  /* заголовок — тащим окно */
            static u32 last_t;                      /* два щелчка по заголовку — развернуть / вернуть */
            static int last_app = -1;
            if (last_app == w->app && timer_ticks() - last_t < TIMER_HZ / 2) {
                last_app = -1;
                toggle_maximize(w);
                return;
            }
            last_app = w->app; last_t = timer_ticks();
            drag_win = nwins - 1;
            drag_dx = px - w->x;
            drag_dy = py - w->y;
            drag_sx = w->snapped ? w->sx : w->x; drag_sy = w->snapped ? w->sy : w->y;
            drag_px0 = px; drag_zone = 0;
            return;
        }
        int lx, ly;
        if (to_local(w, px, py, &lx, &ly) && apps[w->app].click) apps[w->app].click(lx, ly);
        int isd;
        if (w->app == APP_FILES && to_local(w, px, py, &lx, &ly) && files_path_at(lx, ly, fdrag_path, &isd)) {
            fdrag_press = 1; fdrag_x0 = px; fdrag_y0 = py;   /* может, это начало перетаскивания файла */
        }
        content_drag = 1;
        return;
    }
    for (int d = 0; d < DESK_APPS; d++) {           /* иконки */
        int x, y;
        icon_pos(d, &x, &y);
        if (inside(px, py, x - 6, y, 44, 32)) { icon_press = d; icon_px = px; icon_py = py; icon_dragging = 0; return; }
    }
    for (int k = 0; k < nditems; k++) {             /* файлы и папки на столе */
        int x, y;
        icon_pos(DESK_APPS + k, &x, &y);
        if (inside(px, py, x - 6, y, 44, 32)) { icon_press = DESK_APPS + k; icon_px = px; icon_py = py; icon_dragging = 0; return; }
    }
}

/* Отпустили значок после перетаскивания: куда он попал? */
/* Какое окно сверху в точке (номер или -1) */
static int window_at(int px, int py)
{
    for (int i = nwins - 1; i >= 0; i--)
        if (!wins[i].minimized && inside(px, py, wins[i].x, wins[i].y, wins[i].w, wins[i].h)) return i;
    return -1;
}

/* Файл path бросили в точку (px, py): в окно Files (в его папку или
   в папку под указателем), на корзину, на папку стола или на стол.
   src_icon — номер значка стола, если тащили со стола (иначе -1). */
static int drop_file(const char *path, int px, int py, int src_icon)
{
    char dest[FS_PATH_MAX];
    int wi = window_at(px, py);
    if (wi >= 0) {
        if (wins[wi].app != APP_FILES) { return 1; }
        int lx, ly, isd = 0;
        if (!to_local(&wins[wi], px, py, &lx, &ly) || !files_path_at(lx, ly, dest, &isd) || !isd)
            ksprintf(dest, "%s", fs_cwd());                             /* в папку, открытую в окне */
        if (strcmp(dest, path) == 0) return 1;
        notify(fs_rename(path, dest) ? "Moved into the folder" : fs_error());
        bg_dirty = dirty = 1;
        return 1;
    }
    if (src_icon >= 0) return 0;                    /* со стола на стол — это делает drop_icon */
    for (int d = 0; d < DESK_APPS; d++) {           /* на корзину */
        int x, y;
        icon_pos(d, &x, &y);
        if (inside(px, py, x - 6, y, 44, 32) && strcmp(desk_app_names[d], "Trash") == 0) {
            notify(trash_put(path) ? "Moved to the trash" : fs_error());
            bg_dirty = dirty = 1;
            return 1;
        }
    }
    for (int k = 0; k < nditems; k++) {             /* на папку стола */
        int x, y;
        icon_pos(DESK_APPS + k, &x, &y);
        if (ditems[k].is_dir && inside(px, py, x - 6, y, 44, 32)) {
            item_path(k, dest);
            notify(fs_rename(path, dest) ? "Moved into the folder" : fs_error());
            bg_dirty = dirty = 1;
            return 1;
        }
    }
    if (fs_rename(path, desk_dir)) { notify("Moved to the desktop"); }   /* на пустой стол */
    else { notify(fs_error()); }
    bg_dirty = dirty = 1;
    return 1;
}

static void drop_icon(int px, int py)
{
    int src = icon_press;
    char path[FS_PATH_MAX], to[FS_PATH_MAX + 24];
    if (src >= DESK_APPS) item_path(src - DESK_APPS, path);
    if (src >= DESK_APPS && drop_file(path, px, py, src)) return;      /* в окно Files */
    for (int d = 0; d < DESK_APPS && src >= DESK_APPS; d++) {          /* файл на корзину — удалить */
        int x, y;
        icon_pos(d, &x, &y);
        if (inside(px, py, x - 6, y, 44, 32) && strcmp(desk_app_names[d], "Trash") == 0) {
            notify(trash_put(path) ? "Moved to the trash" : fs_error());
            bg_dirty = dirty = 1;
            return;
        }
    }
    for (int k = 0; k < nditems && src >= DESK_APPS; k++) {              /* файл на папку — переложить внутрь */
        int x, y;
        icon_pos(DESK_APPS + k, &x, &y);
        if (DESK_APPS + k != src && ditems[k].is_dir && inside(px, py, x - 6, y, 44, 32)) {
            char dir[FS_PATH_MAX];
            item_path(k, dir);
            ksprintf(to, "%s", dir);
            notify(fs_rename(path, to) ? "Moved into the folder" : fs_error());
            bg_dirty = dirty = 1;
            return;
        }
    }
    int nx = px - 16, ny = py - 10;                                       /* пустое место — просто новое положение */
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx > WORK_W - 40) nx = WORK_W - 40;
    if (ny > TASKBAR_Y - 34) ny = TASKBAR_Y - 34;
    nx = (nx + 5) / 10 * 10; ny = (ny + 5) / 10 * 10;                   /* по сетке в 10 точек — ровнее */
    icon_set(src, nx, ny);
    bg_dirty = dirty = 1;
}

static void on_drag(int px, int py)
{
    if (pip_drag) {
        pip_x = px - pip_dx; pip_y = py - pip_dy;
        if (pip_x < 0) pip_x = 0;
        if (pip_y < 0) pip_y = 0;
        if (pip_x > WORK_W - PIP_W) pip_x = WORK_W - PIP_W;
        if (pip_y > TASKBAR_Y - PIP_H) pip_y = TASKBAR_Y - PIP_H;
        dirty = 1;
        return;
    }
    if (fdrag_press) {                                                    /* тащат файл из окна Files */
        int dx = px - fdrag_x0, dy = py - fdrag_y0;
        if (dx * dx + dy * dy > 36) fdrag_on = 1;
        fdrag_cx = px; fdrag_cy = py;
        if (fdrag_on) { dirty = 1; return; }
    }
    if (icon_press >= 0) {                                                /* тащат значок */
        int dx = px - icon_px, dy = py - icon_py;
        if (dx * dx + dy * dy > 16) icon_dragging = 1;
        dirty = 1;
        return;
    }
    if (resize_win >= 0) {                                                /* тянут угол окна */
        struct window *w = &wins[resize_win];
        int nw = px - w->x + 4, nh = py - w->y + 4;
        const struct app *ap = &apps[w->app];
        if (nw < ap->w) nw = ap->w;
        if (nh < ap->h) nh = ap->h;
        if (w->x + nw > WORK_W) nw = WORK_W - w->x;
        if (w->y + nh > TASKBAR_Y) nh = TASKBAR_Y - w->y;
        w->w = nw; w->h = nh;
        dirty = 1;
        return;
    }
    if (drag_win >= 0) {
        struct window *w = &wins[drag_win];
        if (gfx_xshift && px >= WORK_W) px -= SCREEN_W;          /* (4.7) над панелью слева или сверху: окно не прыгает на другой край */
        if (gfx_shift && py >= TASKBAR_Y) py -= SCREEN_H;
        drag_zone = zone_at(px, py);
        if ((w->snapped || w->maximized) && (px - drag_px0 > 4 || drag_px0 - px > 4 || py - w->y - drag_dy > 4)) {
            int nw = w->snapped ? w->sw : apps[w->app].w, nh = w->snapped ? w->sh : apps[w->app].h + TITLE_H - 11;
            if (drag_dx > nw - 30) drag_dx = nw / 2;         /* прилипшее окно стащили — прежний размер, под указателем */
            w->w = nw; w->h = nh;
            w->snapped = 0; w->maximized = 0;
        }
        w->x = px - drag_dx;
        w->y = py - drag_dy;
        if (w->y < 0) w->y = 0;
        if (w->y > TASKBAR_Y - TITLE_H) w->y = TASKBAR_Y - TITLE_H;
        if (w->x < 20 - w->w) w->x = 20 - w->w;
        if (w->x > WORK_W - 20) w->x = WORK_W - 20;
        dirty = 1;
        return;
    }
    const struct app *a = top_app();
    if (content_drag && a && a->drag) {
        int lx, ly;
        to_local(&wins[nwins - 1], px, py, &lx, &ly);
        a->drag(lx, ly);
    }
}

static void on_release(void)
{
    if (pip_drag) { pip_drag = 0; return; }
    if (fdrag_press) {
        int was = fdrag_on;
        fdrag_press = fdrag_on = 0;
        if (was) { drop_file(fdrag_path, cur_px, cur_py, -1); dirty = 1; return; }
    }
    if (icon_press >= 0) {                                               /* значок: щелчок открывает, перетаскивание — переносит */
        int id = icon_press;
        icon_press = -1;
        if (icon_dragging) { icon_dragging = 0; drop_icon(cur_px, cur_py); }
        else if (id < DESK_APPS) desk_open(app_by_name(desk_app_names[id]));
        else open_desk_item(id - DESK_APPS);
        dirty = 1;
        return;
    }
    resize_win = -1;
    if (drag_win >= 0 && drag_zone) { snap_zone(&wins[drag_win], drag_zone); bg_dirty = 1; }
    drag_win = -1; drag_zone = 0;
    content_drag = 0;
    dirty = 1;
    const struct app *a = top_app();
    if (a && a->release) a->release();
}

/* Перейти на рабочий стол n (0..3) */
void switch_ws(int n)
{
    if (n < 0 || n >= WORKSPACES || n == cur_ws) return;
    cur_ws = n;
    drag_win = -1; content_drag = 0; menu_open = 0;
    dirty = 1;
}

/* Верхнее окно — на следующий стол (и перейти туда) */
static void send_to_next_ws(void)
{
    if (!has_top()) return;
    int to = (cur_ws + 1) % WORKSPACES;
    if (ws_n[to] == MAX_WINS) { return; }
    struct window w = wins[nwins - 1];
    nwins--;
    ws_wins[to][ws_n[to]++] = w;
    switch_ws(to);
}

static void on_key(int k, int px, int py)
{
    if (k == KEY_LANG) { dirty = 1; return; }                 /* раскладка переключилась — только перерисовать индикатор */
    if (k >= KEY_WS1 && k < KEY_WS1 + WORKSPACES) { switch_ws(k - KEY_WS1); return; }
    if (k == KEY_WS5 && !(has_top() && (wins[nwins - 1].app == APP_SLIDES || wins[nwins - 1].app == APP_CODE))) { send_to_next_ws(); return; }   /* (4.1) в Слайдах и Коде F5 — показ / запуск */
    if (k == KEY_ESC && desk_full_on) { full_leave(); return; }     /* (4.7) первый Esc — из полного экрана, второй — игре */
    const struct app *a = top_app();
    if (k == 18) { full_leave(); start_menu(); return; }
    if (k == KEY_NOTES) { notes_center(); return; }
    if (k == KEY_CLIPHIST) { clip_history_menu(); return; }
    if (k == KEY_F8) {                                       /* (3.6) лупа: 2x, 3x, выкл. */
        gfx_magnify = gfx_magnify == 0 ? 2 : gfx_magnify == 2 ? 3 : 0;
        notify(gfx_magnify ? (gfx_magnify == 2 ? "Magnifier: 2x (F8 - 3x)" : "Magnifier: 3x (F8 - off)") : "Magnifier: off");
        dirty = 1;
        return;
    }
    if (k == KEY_SAY) {                                      /* (3.6) F7: прочитать вслух то, что скопировали */
        int n;
        const char *t = clip_text(&n);
        if (!t || n <= 0) { notify("Copy some text (Ctrl+C), then press F7 - Runi reads it aloud"); return; }
        x2(100, n, (char *)t, 0);
        return;
    }          /* Ctrl+R — меню Runix */
    if (k == KEY_PRTSC) { shot_editor(); return; }               /* снимок — сразу в редактор */
    if (k == KEY_REC) { if (!gifrec_active()) rec_as_gif = kbd_held[0x2A] || kbd_held[0x36]; rec_toggle(); return; }
    if (k == KEY_VOICE) {                                    /* (3.4) F6: голос — сначала показать "говорите", потом слушать */
        render();                                            /* плашка рисуется сразу (уведомления выезжают по кадрам) */
        {
            const char *t = T("Speak now! (Esc - cancel)");
            int w = gfx_tw(t) + 24, x = (WORK_W - w) / 2, y = SCREEN_H / 2 - 20;
            gfx_rect(x + 3, y + 3, w, 34, BLACK);
            gfx_rect(x, y, w, 34, BLACK);
            gfx_rect(x + 1, y + 1, w - 2, 32, BLUE);
            gfx_text(x + 12, y + 13, t, WHITE);
        }
        gfx_present(px, py);
        voice_hotkey();
        dirty = 1;
        return;
    }
    if (k == KEY_ALTTAB) {                          /* Alt+Tab: каждое нажатие Tab — следующее окно в списке */
        if (nwins < 2 && !(nwins == 1 && wins[0].minimized)) return;
        if (!switching) { switching = 1; switch_sel = nwins >= 2 ? nwins - 2 : 0; }
        else switch_sel = (switch_sel + nwins - 1) % nwins;
        dirty = 1;
        return;
    }
    if (k == KEY_ALT_UP) {                          /* Alt отпустили — это окно наверх */
        if (switching) {
            switching = 0;
            if (switch_sel < nwins) { wins[switch_sel].minimized = 0; to_front(switch_sel); }
            dirty = 1;
        }
        return;
    }
    if ((k == KEY_SNAP_L || k == KEY_SNAP_R || k == KEY_SNAP_D) && has_top()) { snap(&wins[nwins - 1], k); dirty = 1; return; }
    if (k == KEY_MAXIMIZE) {                                   /* F11 */
        static int web_fs = -1;                                /* браузер на весь экран: какой был размер экрана */
        if (has_top() && wins[nwins - 1].app == APP_BROWSER) {
            struct window *w = &wins[nwins - 1];
            if (web_fs < 0) {                                  /* в полный экран: 1024x768 — сайты покажут "широкое" оформление */
                web_fs = fs_setting_get(SET_RES);
                if (web_fs != RES_AUTO && vga_cur_w() < 1024 && vga_res_ok(2)) desk_set_res(2);
                if (!w->maximized) toggle_maximize(w);
            } else {                                           /* обратно */
                if (w->maximized) toggle_maximize(w);
                if (web_fs != fs_setting_get(SET_RES)) desk_set_res(web_fs);
                web_fs = -1;
            }
        } else if (has_top()) toggle_maximize(&wins[nwins - 1]);
        dirty = 1;
        return;
    }
    if (k == KEY_MENU) {                            /* F10 — "правая кнопка" там, где указатель */
        int b;
        mouse_get(&px, &py, &b);
        on_right(px, py);
        return;
    }
    if (k == KEY_ESC && has_top() && wins[nwins - 1].app == APP_SHEET && sheet_modified() &&
        !desk_confirm("Close without saving?")) return;
    if (k == KEY_ESC && has_top() && wins[nwins - 1].app == APP_NOTEPAD && notepad_ask_close() &&
        !desk_confirm("Close without saving?")) return;    /* в Блокноте несохранённый текст — спросить */
    if (k == KEY_ESC && !(has_top() && (pwin_wants_esc(wins[nwins - 1].app) || (wins[nwins - 1].app == APP_TEXTWIN && textwin_running()) ||
                          (wins[nwins - 1].app == APP_BROWSER && web_dt_open) || (apps2_esc && wins[nwins - 1].app == APP_SLIDES)))) {  /* Esc: закрыть окно (в браузере с инструментами разработчика — закрыть их) */
        if (menu_open) menu_open = 0;
        else if (has_top()) close_window(nwins - 1);
        else if (desk_confirm("Leave for the text console?")) leave = 1;   /* (4.5) окон нет — сначала спросить */
        dirty = 1;
        return;
    }
    if (a && a->key && a->key(k)) return;           /* окно само разобралось */
    if (k == KEY_WHEEL_UP || k == KEY_WHEEL_DOWN) return;   /* колесо над окном, которому оно не нужно */
    int step = (a && a->pen && a->pen()) ? 2 : 6;   /* стрелки — указатель */
    step = step * mouse_speed_pct() / 100 * 256 / gfx_scale();   /* с той же скоростью, что и мышь */
    if (step < 1) step = 1;
    if (k == KEY_LEFT)  mouse_move(-step, 0);
    if (k == KEY_RIGHT) mouse_move(step, 0);
    if (k == KEY_UP)    mouse_move(0, -step);
    if (k == KEY_DOWN)  mouse_move(0, step);
    if (k == '\n' || k == ' ') {                    /* "щелчок" — там, где указатель сейчас */
        int b;
        mouse_get(&px, &py, &b);                    /* (стрелки могли только что его сдвинуть) */
        on_press(px, py);
        on_release();
    }
}

/* ------------------------------------------------------------
   Главный цикл
   ------------------------------------------------------------ */
/* ------------------------------------------------------------
   Сеанс: при выключении, перезагрузке и выходе из стола —
   какие окна были открыты (и где), в файл /var/session.txt.
   При следующем входе на стол они открываются снова.
   Строка: "ws app x y w h свёрнуто развёрнуто файл"
   ------------------------------------------------------------ */
static int session_restored;

/* (4.1) у каждого пользователя — свои окна прошлого сеанса */
static const char *session_file(void)
{
    static char f[48];
    const char *u = user_name();
    if (!u || !u[0] || user_uid() == 1) return "/var/session.txt";   /* главный — как раньше */
    ksprintf(f, "/var/session-%s.txt", u);
    return f;
}
void desk_session_save(void)
{
    if (!fs_ready() || !session_restored) return;   /* стол ещё не открывали — старый сеанс не трогаем */
    static char t[4096];
    int n = 0;
    for (int s2 = 0; s2 < WORKSPACES; s2++)
        for (int i = 0; i < ws_n[s2] && n < 3800; i++) {
            struct window *w = &ws_wins[s2][i];
            if (w->app >= APP_PROG0) continue;          /* окна программ — нет */
            const char *f = w->app == APP_NOTEPAD ? notepad_path() : w->app == APP_READER ? reader_path() :
                            w->app == APP_VIEWER ? viewer_path() : "";
            ksprintf(t + n, "%d %d %d %d %d %d %d %d %s\n", s2, w->app, w->x, w->y, w->w, w->h, w->minimized, w->maximized, f);
            n += strlen(t + n);
        }
    u32 sz;
    if (fs_stat("/var", &sz) != 2) fs_mkdir("/var");
    fs_write_file(session_file(), t, n);
}

static int num(const char **p)
{
    int v = 0, neg = 0;
    while (**p == ' ') (*p)++;
    if (**p == '-') { neg = 1; (*p)++; }
    while (**p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return neg ? -v : v;
}

static void session_restore(void)
{
    if (session_restored) return;
    session_restored = 1;
    if (fs_setting_get(SET_SESSION_OFF) == 1) return;
    static char t[4096];
    int n = fs_read_file(session_file(), t, sizeof(t) - 1);
    if (n <= 0) return;
    t[n] = 0;
    int keep_anim = fs_setting_get(SET_ANIM_OFF);
    super_quiet = 1;                                /* без анимации открытия */
    for (const char *p = t; *p; ) {
        int s2 = num(&p), app = num(&p), x = num(&p), y = num(&p), w = num(&p), h = num(&p), mi = num(&p), ma = num(&p);
        while (*p == ' ') p++;
        char f[FS_PATH_MAX];
        int k = 0;
        while (*p && *p != '\n' && k < FS_PATH_MAX - 1) f[k++] = *p++;
        f[k] = 0;
        if (*p) p++;
        if (app < 0 || app >= APP_PROG0 || s2 < 0 || s2 >= WORKSPACES || ws_n[s2] >= MAX_WINS) continue;
        int was_ws = cur_ws;
        cur_ws = s2;
        u32 sz;
        if (app == APP_NOTEPAD && f[0] && fs_stat(f, &sz) == 1) notepad_open(f);
        else if (app == APP_READER && f[0] && fs_stat(f, &sz) == 1) reader_open(f);
        else if (app == APP_VIEWER && f[0] && fs_stat(f, &sz) == 1) viewer_open(f);
        else desk_open(app);
        int i = find_window(app);
        if (i >= 0) {
            struct window *wn = &wins[i];
            if (w >= 60 && h >= 30 && x > -w && y >= 0) { wn->x = x; wn->y = y; wn->w = w; wn->h = h; }
            wn->maximized = ma;
            if (ma) { wn->ox = 40; wn->oy = 40; }
            if (mi) minimize(i);
        }
        cur_ws = was_ws;
    }
    super_quiet = 0;
    (void)keep_anim;
    fit_screen();                                   /* окна — внутрь экрана (мог смениться размер) */
}

/* (4.6) открыли браузер: средний или новый компьютер — один раз предложить Chrome. Слабому не предлагаем: он его не потянет.
   Молчим и тогда, когда поставить некуда (нет флешки и раздела Data) или нет прав */
/* (4.7) спокойное окно с вопросом: значок, две строки, мелкая подсказка и две кнопки. Enter — да, Esc — нет */
static int calm_box(const char *title, const char *l1, const char *l2, const char *note, const char *yes, const char *no)
{
    int px, py, pb, W, H = note ? 126 : 108, bw = 100, a = gfx_tw(T(l1)) + 96, b = note ? gfx_tw(T(note)) + 32 : 0;
    W = a > b ? a : b;                              /* по самой длинной строке, но не шире экрана */
    if (W < 360) W = 360;
    if (W > WORK_W - 8) W = WORK_W - 8;
    while (key_ready()) getkey();
    wait_release();
    gfx_busy = 0;
    for (;;) {
        render();
        int x = (WORK_W - W) / 2, y = (TASKBAR_Y - H) / 2, by = y + H - 26;
        gfx_dark(ui_dark());
        gfx_box(x, y, W, H);
        small_icon(ic_web, x + 14, y + 18, 48, 36);
        gfx_text_fit(x + 76, y + 12, T(title), DARKGRAY, W - 90, 0);
        gfx_text_fit(x + 76, y + 32, T(l1), BLACK, W - 86, 0);
        gfx_text_fit(x + 76, y + 48, T(l2), BLACK, W - 86, 0);
        if (note) gfx_text_fit(x + 14, y + 76, T(note), DARKGRAY, W - 28, 1);
        gfx_button(x + W / 2 - bw - 10, by, bw, 16, T(yes), GREEN);
        gfx_button(x + W / 2 + 10, by, bw, 16, T(no), DARKGRAY);
        gfx_dark(0);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        for (;;) {
            if (key_ready()) {
                int k = getkey();
                if (k == '\n' || k == 'y' || k == 'Y') { dirty = 1; return 1; }
                if (k == KEY_ESC || k == 'n' || k == 'N') { dirty = 1; return 0; }
            }
            int moved = mouse_get(&px, &py, &pb);
            if (pb & 1) {
                wait_release();
                if (inside(px, py, x + W / 2 - bw - 10, by, bw, 16)) { dirty = 1; return 1; }
                if (inside(px, py, x + W / 2 + 10, by, bw, 16)) { dirty = 1; return 0; }
            }
            if (moved) gfx_cursor(px, py);
            sleep_ms(10);
        }
    }
}
static int inst_watch;                              /* Chrome ставится по кнопке: 1 — Терминал уже был открыт, 2 — открыли сами */
static void chrome_start(void)
{
    if (term_task()) { notify("The terminal is busy with another command."); return; }
    int had = find_window(APP_TERMINAL) >= 0;
    fs_setting_set(SET_CHROME, 0);                  /* 3 — поставит установщик, когда всё готово */
    desk_open(APP_TERMINAL);
    term_type("\x15" "ruinst install chrome\n");   /* команду пишет сам Runix; полоску рисует term.c (term_pct) */
    inst_watch = had ? 1 : 2;
    dirty = 1;
}
static void chrome_done(void)                       /* команда кончилась: Терминал убрать, сказать, что вышло */
{
    int w = inst_watch, i = find_window(APP_TERMINAL);
    inst_watch = 0;
    if ((fs_setting_get(SET_CHROME) & 2) && chrome_path(0)) {
        if (i >= 0) { if (w == 2) close_window(i); else if (!wins[i].minimized) minimize(i); }
        dirty = 1;
        if (calm_box("Google Chrome", "Chrome is installed.", "Open it now?", 0, "Open", "Later")) open_ext("Chrome");
    } else if (calm_box("Google Chrome", "Chrome is not installed yet.", "Check the internet and try again.", "What is ready will not be downloaded twice.", "Try again", "Later")) chrome_start();
}
static void chrome_offer(void)
{
    chrome_ask = 0;
    if (inst_watch || !chrome_fit() || (fs_setting_get(SET_CHROME) & 1) || !user_is_admin() || chrome_path(0) || brave_path(0) || !kbd_op(KBD_UPD, 5, 0)) return;
    int y = calm_box("Google Chrome", machine_is_virtual() ? "Your virtual machine can run the Chrome browser." : "Your computer can run the Chrome browser.", "Would you like to install it?",
                     "Later you can do it in the terminal: ruinst install chrome", "OK", "Cancel")
         && desk_ask("Google Chrome", "Install Google Chrome (380 MB)?", "Install", "No", 1);
    fs_setting_set(SET_CHROME, 1);                      /* второй раз не спрашиваем */
    if (y) chrome_start();
    dirty = 1;
}
void desk_run(void)
{
    if (putch_hook) { kprintf("You are already in RuniDesk.\n"); return; }
again:
    theme = fs_setting_get(SET_THEME) % THEMES;
    wallpaper = fs_setting_get(SET_WALL);
    if (wallpaper >= WALL_COUNT) wallpaper = 0;
    if (wallpaper == 2) wallpaper = 3;                          /* 3.1: Ball убран — вместо него Атом */
    vga_graphics(theme);
    sysfont_load();                     /* сглаженный системный шрифт (/sys/font.ttf) */
    desk_apply_panel();                 /* где панель: снизу, сверху, слева, справа */
    desk_dir_init();
    icons_load();
    if (wallpaper == 7 && !wall_has_picture()) {                /* картинка для обоев — из прошлого раза */
        char f[FS_PATH_MAX], path[FS_PATH_MAX];
        wall_path_file(f);
        int n = fs_read_file(f, path, FS_PATH_MAX - 1);
#ifdef DISTRO
        if (n <= 0) { ksprintf(path, "/sys/wall.img"); n = strlen(path); }     /* обои автора системы */
#endif
        if (n > 0) { path[n] = 0; wall_set_picture(path); }
        if (!wall_has_picture()) wallpaper = 0;
    }
    font_user_boot();                   /* (4.1) свой шрифт */
    mouse_boot();                       /* (обычно уже готова: проверили при загрузке) */
    leave = menu_open = 0;
    drag_win = -1;
    bg_dirty = dirty = 1;
    session_restore();                  /* окна прошлого сеанса */
    { static int kids_done; if (!kids_done && kids_mode()) { kids_done = 1; desk_open(APP_LEARN); } }   /* (3.6) Runix Kids: сразу "Учёба" */
    if (desk_start_terminal) { desk_start_terminal = 0; desk_open(APP_TERMINAL); }
    wifi_start_background();            /* Wi-Fi для значка — в фоновой задаче */
    if ((!upd_started || timer_ticks() - upd_at > 86400u * TIMER_HZ) && !safe_mode && fs_ready()) { upd_started = 1; upd_at = timer_ticks(); task_create("updcheck", upd_task); }

    int px, py, pb, prev_left = 0, prev_right = 0;
    mouse_get(&px, &py, &pb);
    u32 last_input = timer_ticks();     /* когда трогали мышь или клавиши (для заставки) */
    desk_started = timer_ticks();
    if (panic_last) {                   /* (4.4) прошлый раз ядро упало — показать, что и где */
        panic_last = 0;
        notify(T("Last time Runix stopped with an error. The report is open."));
        notepad_open("/var/panic.txt");
    }
    if (!desk_mouse_ok()) {             /* (4.4) мыши нет — как обойтись клавиатурой */
        static int told;
        if (!told) { told = 1; notify(T("No mouse: hold right Alt + arrows, Enter = click")); }
    }
    getkey_wait_hook = desk_flush;      /* программа в Terminal ждёт клавишу — показать окно */
    while (!leave) {
        cur_px = px; cur_py = py;
        mouse_watch();
        if (key_ready()) last_input = timer_ticks();
        while (key_ready() && !leave) on_key(getkey(), px, py);
        {                                                        /* (4.4) клавиши Fn + яркость (события EC через ACPI) */
            static u32 aml_tick;
            if (timer_ticks() - aml_tick >= TIMER_HZ / 10) {
                aml_tick = timer_ticks();
                int d = aml_poll();
                if (d) { brightness_set(brightness_get() + d * 10); osd_kind = 2; osd_until = timer_ticks() + 2 * TIMER_HZ; }
                static int lid_was = -1, lid_n;                  /* (4.4) крышку закрыли — сон (раз в секунду) */
                if (++lid_n >= 10) {
                    lid_n = 0;
                    int l = aml_lid();
                    if (l == 0 && lid_was == 1 && fs_setting_get(SET_LID_OFF) != 1) { power_sleep(); l = aml_lid(); last_input = timer_ticks(); dirty = 1; }
                    lid_was = l;
                }
            }
        }
        {                                                        /* (4.1) значок громкости появился / пропал */
            static u32 osd_seen;
            if (osd_until != osd_seen) { osd_seen = osd_until; dirty = 1; last_input = timer_ticks(); sound_vol_save(); }
            else if (osd_until && (int)(osd_until - timer_ticks()) <= 0) { osd_until = osd_seen = 0; dirty = 1; }
        }
        int moved = mouse_get(&px, &py, &pb);
        if (moved || pb || term_pct >= 0) last_input = timer_ticks();   /* (4.7) идёт установка с полоской — без заставки, экран не гаснет */
        if (timer_ticks() - last_input > 20 * TIMER_HZ && lx_busy() && x2q(126, 9, 0, 0) == 2) last_input = timer_ticks() - 10 * TIMER_HZ;   /* (4.6) в Chrome идёт видео */
        if (awake_at) { if ((int)(timer_ticks() - awake_at) < 15 * TIMER_HZ) last_input = timer_ticks(); else awake_at = 0; }
        u32 idle = timer_ticks() - last_input;           /* долго не трогали — заставка */
        u32 off = bat_ok && bat_chg && !fs_setting_get(SET_DISPLAY_OFF) ? 0 : (u32)display_off_minutes() * 60 * TIMER_HZ;   /* и выключение экрана; (4.7) «Авто» — ноутбук на зарядке не гаснет */
        int want_saver = saver_kind() != SAVER_OFF && idle >= (u32)saver_minutes() * 60 * TIMER_HZ;
        if (want_saver || (off && idle >= off)) {
            int was_dark = saver_run(want_saver ? saver_kind() : SAVER_OFF, off ? last_input + off : 0);
            if (was_dark && user_has_password()) lock_screen();   /* экран гас — спросить пароль */
            vga_palette(theme);
            mouse_get(&px, &py, &pb);
            last_input = timer_ticks();
            dirty = 1;
        }
        if (desk_full_on) {                          /* мышь у верхнего края — заголовок; через 3 секунды убрать подсказку */
            static int hint; int b = py < 2 || (full_bar && py < TITLE_H + 6), n = timer_ticks() - full_t < 3 * TIMER_HZ;
            if (b != full_bar || n != hint) { full_bar = b; hint = n; dirty = 1; }
        }
        int left = pb & 1;
        if (left && !prev_left) on_press(px, py);
        else if (left && moved) on_drag(px, py);
        if (!left && prev_left) on_release();
        prev_left = left;
        int right = pb & 2;                          /* правая кнопка — окну программы */
        if (right && !prev_right) { on_right(px, py); mouse_get(&px, &py, &pb); left = pb & 1; prev_left = left; right = pb & 2; }
        prev_right = right;
        static int hov_x = -1, hov_y = -1;
        if ((px != hov_x || py != hov_y) && !left && nwins && wins[nwins - 1].app == APP_BROWSER && !wins[nwins - 1].minimized) {   /* мышь над браузером: подсветить ссылку */
            int lx, ly;
            hov_x = px; hov_y = py;
            if (to_local(&wins[nwins - 1], px, py, &lx, &ly)) webw_hover(lx, ly);
        }
        const struct app *a = top_app();             /* перо Paint и стрелки */
        if (moved && !left && a && a->pen && a->pen() && a->drag) {
            int lx, ly;
            to_local(&wins[nwins - 1], px, py, &lx, &ly);
            a->drag(lx, ly);
        }
        note_step();
        static int seen_trash;                       /* корзина изменилась — перерисовать её значок */
        if (seen_trash != trash_version) { seen_trash = trash_version; bg_dirty = dirty = 1; }
        if (clock_ringing()) {                       /* будильник звонит — показать окно часов */
            int ci = find_window(APP_CLOCK);
            if (ci < 0 || wins[ci].minimized || ci != nwins - 1) desk_open(APP_CLOCK);
            last_input = timer_ticks();              /* и не засыпать */
        }
        /* (с 3.1) идёт видео (YouTube, MP4, ролик на странице) — без заставки, гашения экрана и сна */
        if (((find_window(APP_VIDEO) >= 0 || pip_on) && video_animating()) || (find_window(APP_BROWSER) >= 0 && video_inline_on()))
            last_input = timer_ticks();
        static u32 cpu_tick, cpu_idle0, cpu_t0;      /* загрузка процессора: раз в секунду */
        if (timer_ticks() - cpu_tick >= TIMER_HZ) {
            u32 now = timer_ticks(), idle = task_idle_ticks();
            if (cpu_t0) { u32 dt = now - cpu_t0, di = idle - cpu_idle0; cpu_hist[cpu_pos] = dt ? (u8)(100 - (di > dt ? dt : di) * 100 / dt) : 0; cpu_pos = (cpu_pos + 1) % 60; if (desk_widget_on(5)) dirty = 1; }
            cpu_tick = cpu_t0 = now; cpu_idle0 = idle;
        }
        if (desk_widget_on(6) && timer_ticks() % (8 * TIMER_HZ) < 2) dirty = 1;   /* новости листаются */
        if (clock_auto()) bg_dirty = dirty = 1;      /* (4.7) и точное время, и погода, и новости: как только есть сеть (weather.c) */
        static u32 auto_tick;                        /* "Авто": окно VirtualBox стало другого размера — подстроиться */
        if (fs_setting_get(SET_RES) == RES_AUTO && vga_hires() && timer_ticks() - auto_tick >= 2 * TIMER_HZ) {
            auto_tick = timer_ticks();
            int aw, ah;
            if (vga_auto_size(&aw, &ah) && (aw != vga_cur_w() || ah != vga_cur_h()) && vga_set_size(aw, ah)) { fit_screen(); bg_dirty = dirty = 1; }
        }
        if (power_button()) {                        /* кнопка питания (ACPI): сон или аккуратно выключиться */
          if (fs_setting_get(SET_PWR_SLEEP) == 1) { power_sleep(); bg_dirty = dirty = 1; }   /* (с 3.1) */
          else {
            notify("Power button: shutting down...");
            dirty = 1; desk_flush();
            sleep_ms(700);
            lx_quit_wait();
            shutdown();
          }
        }
        static u32 night_tick;                       /* ночной режим: раз в 30 секунд смотрим на часы */
        if (fs_setting_get(SET_NIGHT) == 1 && timer_ticks() - night_tick >= 30 * TIMER_HZ) {
            night_tick = timer_ticks();
            struct datetime t;
            rtc_read(&t);
            static int last_want = -1;
            int want = t.hour >= 20 || t.hour < 7;
            if (want != last_want) {                 /* только когда наступил вечер или утро: свой выбор днём не сбиваем */
                last_want = want;
                if (fs_setting_get(SET_DARK) != want) { fs_setting_set(SET_DARK, want); bg_dirty = dirty = 1; }
            }
        }
        static u32 live_tick;                        /* живые обои: 12 кадров в секунду, пока на столе нет окон */
        if (wall_is_live(wallpaper) && timer_ticks() - live_tick >= TIMER_HZ / 12) {
            int vis = 0;
            for (int i = 0; i < nwins; i++) if (!wins[i].minimized) vis = 1;
            if (!vis) { live_tick = timer_ticks(); dirty = 1; }
        }
        if (inst_watch && !term_task()) chrome_done();
        if (chrome_ask && !dirty) chrome_offer();
        pwin_desk_tick();                            /* (3.6) окна программ: первый кадр Doom / RunixBox */
        desk_request_step();                         /* (4.7) просьбы программ открыть что-то: после её же окна, чтобы оно не встало сверху */
        static u32 bk_tick;                          /* автокопия на Mac: раз в день, через минуту после входа */
        if (timer_ticks() > 60 * TIMER_HZ && (!bk_tick || timer_ticks() - bk_tick >= 300 * TIMER_HZ) && !net_busy()) {
            bk_tick = timer_ticks();
            struct datetime t;
            rtc_read(&t);
            u32 msz;
            if (fs_stat("/mac", &msz) == 2 && fs_stat("/mac/Runix-records", &msz) != 2) fs_mkdir("/mac/Runix-records");   /* общие рекорды игр */
            if (fs_setting_get(SET_AUTOBK_DAY) != t.day && fs_stat("/mac", &msz) == 2) {
                char nm[80];
                if (backup_to_mac(nm)) { fs_setting_set(SET_AUTOBK_DAY, t.day); notify("Backup copied to the Mac"); }
            }
        }
        static u32 ubk_tick;                         /* (4.1) копия на флешку по расписанию: проверка раз в минуту */
        if (timer_ticks() > 60 * TIMER_HZ && timer_ticks() - ubk_tick >= 60 * TIMER_HZ && !net_busy()) { ubk_tick = timer_ticks(); backup_usb_tick(); }
        if (textwin_finished()) { int ti = find_window(APP_TEXTWIN); if (ti >= 0) close_window(ti); dirty = 1; }   /* консольная игра кончилась */
        static u32 web_t;                            /* (4.1) браузер: таймеры JavaScript 5 раз в секунду (было раз в секунду — YouTube ждал по 30 с) */
        if (timer_ticks() - web_t >= TIMER_HZ / 5) { web_t = timer_ticks(); web_tick(); if (find_window(APP_MAPS) >= 0) x2q(82, 0, 0, 0); }   /* (4.1) Карты: докачать плитки */
        static u32 np_tick;                          /* Блокнот: автосохранение, раз в секунду */
        if (timer_ticks() - np_tick >= TIMER_HZ) { np_tick = timer_ticks(); usb_rescan(); if (find_window(APP_NOTEPAD) >= 0) notepad_tick(); gallery_tick();
            if (parental_tick()) { while (nwins) close_window(nwins - 1); parental_time_up(); login_graphics(); dirty = 1; }   /* (3.3) родители: время вышло */
        }
        static u32 mon_tick;                         /* монитор и часы: раз в секунду */
        int bi_ = find_window(APP_BROWSER);
        int wanim = bi_ >= 0 && !wins[bi_].minimized && webw_animating();   /* GIF на странице: 10 кадров в секунду */
        int vanim = ((find_window(APP_VIDEO) >= 0 || pip_on) && video_animating()) || (find_window(APP_BROWSER) >= 0 && video_inline_on());                       /* видео: 33 кадра в секунду */
        int anim = vanim || (find_window(APP_G3D) >= 0 && x2q(114, 0, 0, 0) > 0) || (find_window(APP_DUEL) >= 0 && x2q(106, 0, 0, 0) > 0) || (find_window(APP_VEDIT) >= 0 && x2q(98, 0, 0, 0) > 0) || (find_window(APP_VIEWER) >= 0 && viewer_animating()) || (find_window(APP_PLAYER) >= 0 && player_busy()) || (find_window(APP_CAM) >= 0 && !wins[find_window(APP_CAM)].minimized);
        u32 every = vanim ? 3 : anim ? TIMER_HZ / 20 : wanim ? TIMER_HZ / 10 : (find_window(APP_CLOCK) >= 0 && clock_fast()) ? TIMER_HZ / 10 : TIMER_HZ;   /* GIF — 20 кадров в секунду */
        if ((anim || wanim || find_window(APP_MONITOR) >= 0 || find_window(APP_CLOCK) >= 0 || find_window(APP_PODS) >= 0) && timer_ticks() - mon_tick >= every) {
            mon_tick = timer_ticks();
            dirty = 1;
        }
        if (!dirty && last_minute >= 0) {            /* часы: раз в минуту */
            struct datetime t;
            rtc_read(&t);
            if (t.min != last_minute) dirty = 1;
        }
        {                                           /* напоминания: раз в секунду смотрим, не новая ли минута */
            static u32 rem_tick;
            static int rem_min = -1;
            if (timer_ticks() - rem_tick >= TIMER_HZ) {
                rem_tick = timer_ticks();
                struct datetime t;
                rtc_read(&t);
                if (t.min != rem_min) { if (rem_min >= 0) cal_check_reminders(); rem_min = t.min; kbd_op(KBD_GNOME, 4, 0); }
                static int bat_n;
                if (bat_n++ % 5 == 0) battery_poll();       /* батарея — раз в 5 секунд */
            }
        }
        if (gfx_busy) { gfx_busy = 0; dirty = 1; }  /* долгая работа кончилась — снова стрелка */
        {                                           /* (4.7) стрелка полсекунды стоит на кнопке окна — показать его картинку */
            static int hw = -1; static u32 ht;
            int h = left || right || desk_full_on ? -1 : btn_win(px, py);
            if (h != hw) { if (hov_win >= 0) dirty = 1; hw = h; hov_win = -1; ht = timer_ticks(); }
            if (h >= 0 && hov_win < 0 && timer_ticks() - ht > TIMER_HZ / 2) { hov_win = h; dirty = 1; }
        }
        if (dirty) { if (hov_win >= 0) kbd_op(KBD_GNOME, 10, hov_win); else render(); gfx_present(px, py); dirty = 0; }
        if (gifrec_active()) {                       /* запись экрана: кадр 10 раз в секунду */
            static u32 rec_tick;
            if (timer_ticks() - rec_tick >= TIMER_HZ / 10) { rec_tick = timer_ticks(); gifrec_frame(screen.p, gfx_phys_w(), gfx_phys_h()); }
            if (rec_sound) wav_record_poll();          /* (4.3) звук: забрать из кольца карты (у HDA — 1/3 секунды) и дописать */
            if (gifrec_full()) rec_toggle();
            static int blink;
            if (((timer_ticks() / 50) & 1) != blink) { blink = (timer_ticks() / 50) & 1; dirty = 1; }   /* мигающая точка REC */
        }
        else if (moved) gfx_cursor(px, py);
        if (!leave) sleep_ms(10);           /* отдыхаем 1 тик, отдав процессор другим */
    }
    getkey_wait_hook = 0;
    desk_session_save();                /* ушли со стола — запомнить окна */
    if (switch_req) {                   /* (4.1) смена пользователя: окна прежнего — закрыть, вход, стол заново */
        switch_req = 0;
        super_quiet = 1;
        int was = cur_ws;
        for (cur_ws = 0; cur_ws < WORKSPACES; cur_ws++) while (nwins) close_window(nwins - 1);
        cur_ws = was;
        super_quiet = 0;
        session_restored = 0;
        putch_hook = 0;
        gfx_shift = gfx_xshift = panel_vert = 0;
        login_graphics();
        goto again;
    }
    gfx_shift = gfx_xshift = panel_vert = 0;
    vga_text();
    putch_hook = 0;
    set_color(YELLOW, BLACK);
    kprintf("You are in the console now. Got here by accident?\n");
    kprintf("Press Ctrl+Z to go back to RuniDesk.\n");
    set_color(LIGHTGRAY, BLACK);
    desk_undo_ready = 1;
}

int desk_mouse_ok(void) { return mouse_present() || usb_mouse_present(); }

/* Показать накопившиеся изменения сразу (пока команда в окне
   Terminal ждёт клавишу, главный цикл стола не работает) */
/* desk_flush зовут посреди долгой работы (загрузка, копирование) —
   значит, Runix занят: указатель — часики, пока не вернёмся в цикл стола */
void desk_flush(void)
{
    gfx_busy = 1;
    if (!dirty || !vga_is_graphics()) return;
    render();
    gfx_present(cur_px, cur_py);
    dirty = 0;
}

/* с рабочего стола консольные игры — в окне (textwin.c); из консоли — на весь экран, как раньше */
static void open_snake(void)  { textwin_start("Snake", game_snake); }
static void open_blocks(void) { textwin_start("Blocks", game_blocks); }
static void open_paddle(void) { textwin_start("Paddle", game_paddle); }
static void open_xo(void)     { textwin_start("XO", game_xo); }
static void open_piano(void)  { textwin_start("Piano", game_piano); }

/* ------------------------------------------------------------
   Иконки (рисуются в картинку 32x24, потом уменьшаются)
   ------------------------------------------------------------ */
static void ic_calc(void)
{
    gfx_rrect(6, 0, 20, 24, 3, rgb_color(50, 55, 70));
    gfx_vgrad(7, 1, 18, 22, rgb_color(90, 96, 115), rgb_color(45, 48, 60));
    gfx_rrect(8, 2, 16, 6, 1, rgb_color(150, 230, 150));
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) gfx_rrect(8 + i * 6, 10 + j * 5, 4, 3, 1, i == 2 && j == 2 ? rgb_color(255, 150, 40) : rgb_color(230, 232, 240));
}
static void ic_files(void) { ic_folder_shape(1); }
static void ic_paint(void)
{
    gfx_ellipse(15, 12, 13, 10, rgb_color(232, 206, 160));           /* палитра */
    gfx_disc(12, 18, 3, rgb_color(240, 240, 240));
    gfx_disc(8, 10, 3, rgb_color(230, 50, 50));
    gfx_disc(14, 6, 3, rgb_color(60, 120, 230));
    gfx_disc(21, 7, 3, rgb_color(60, 190, 80));
    gfx_disc(22, 14, 3, rgb_color(250, 210, 40));
    gfx_line(18, 23, 29, 3, rgb_color(150, 95, 40));                  /* кисточка */
    gfx_disc(29, 3, 1, rgb_color(40, 40, 40));
}
static void ic_cal(void)
{
    gfx_rrect(5, 1, 22, 22, 3, rgb_color(150, 150, 160));
    gfx_rrect(6, 2, 20, 20, 2, WHITE);
    gfx_vgrad(6, 2, 20, 6, rgb_color(250, 90, 80), rgb_color(200, 30, 30));
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 4; i++) gfx_rrect(8 + i * 4, 10 + j * 4, 3, 3, 1, i == 2 && j == 1 ? rgb_color(230, 50, 50) : rgb_color(120, 120, 130));
}
static void ic_term(void)
{
    gfx_rrect(2, 1, 28, 22, 3, rgb_color(120, 125, 140));
    gfx_vgrad(3, 2, 26, 5, rgb_color(90, 140, 240), rgb_color(30, 70, 180));
    gfx_rect(3, 7, 26, 15, rgb_color(15, 18, 25));
    gfx_line(6, 11, 9, 14, rgb_color(90, 240, 120)); gfx_line(9, 14, 6, 17, rgb_color(90, 240, 120));
    gfx_rect(12, 17, 6, 1, rgb_color(90, 240, 120));
}
static void ic_settings(void)       /* шестерёнка */
{
    u16 c = rgb_color(120, 128, 145);
    for (int a = 0; a < 360; a += 45) gfx_disc(16 + 9 * icos(a) / 256, 12 + 9 * isin(a) / 256, 2, c);   /* зубцы */
    gfx_disc(16, 12, 8, c);
    gfx_disc(16, 12, 6, rgb_color(170, 178, 195));
    gfx_disc(16, 12, 3, rgb_color(60, 65, 80));
}
static void ic_sys(void)
{
    gfx_rrect(4, 0, 24, 17, 2, rgb_color(70, 75, 90));
    gfx_vgrad(6, 2, 20, 12, rgb_color(70, 140, 250), rgb_color(20, 60, 170));
    gfx_rect(8, 10, 3, 3, rgb_color(120, 250, 140)); gfx_rect(12, 7, 3, 6, rgb_color(120, 250, 140)); gfx_rect(16, 4, 3, 9, rgb_color(120, 250, 140));
    gfx_rrect(11, 17, 10, 3, 1, rgb_color(150, 155, 170));
    gfx_rrect(8, 20, 16, 2, 1, rgb_color(120, 125, 140));
}
static void open_trash(void);
static void ic_trash(void)          /* ведро: полное — с бумажками и приоткрытой крышкой */
{
    if (trash_full) {
        gfx_rrect(11, 2, 6, 5, 1, WHITE); gfx_rrect(15, 1, 6, 6, 1, rgb_color(255, 220, 90));
        gfx_line(6, 4, 21, 0, rgb_color(90, 95, 110));
    } else {
        gfx_rrect(7, 3, 18, 3, 1, rgb_color(90, 95, 110));           /* крышка */
        gfx_rrect(13, 1, 6, 3, 1, rgb_color(90, 95, 110));
    }
    gfx_rrect(9, 6, 14, 17, 2, rgb_color(110, 115, 130));             /* ведро */
    gfx_vgrad(10, 7, 12, 15, rgb_color(225, 228, 236), rgb_color(160, 165, 178));
    for (int i = 0; i < 3; i++) gfx_rrect(12 + i * 3, 9, 1, 11, 0, rgb_color(120, 125, 140));
}

static void ic_console(void)
{
    gfx_rrect(2, 0, 28, 22, 3, rgb_color(90, 95, 110));
    gfx_vgrad(3, 1, 26, 20, rgb_color(30, 35, 50), rgb_color(8, 10, 16));
    gfx_line(6, 6, 10, 10, rgb_color(90, 240, 120)); gfx_line(10, 10, 6, 14, rgb_color(90, 240, 120));
    gfx_rect(13, 14, 7, 2, rgb_color(90, 240, 120));
}

static void ic_snake(void)
{
    static const int p[6][2] = { {2,10}, {9,10}, {16,10}, {16,17}, {23,17}, {30,17} };
    for (int i = 0; i < 6; i++) gfx_rect(p[i][0], p[i][1] - 6, 6, 6, i == 5 ? YELLOW : LIGHTGREEN);
    gfx_rect(23, 2, 6, 6, LIGHTRED);
}
static void ic_blocks(void)
{
    gfx_rect(5, 12, 7, 7, LIGHTRED);
    gfx_rect(13, 12, 7, 7, LIGHTBLUE);
    gfx_rect(21, 12, 7, 7, LIGHTGREEN);
    gfx_rect(13, 4, 7, 7, PINK);
}
static void ic_paddle(void)
{
    gfx_rect(2, 4, 3, 14, LIGHTGREEN);
    gfx_rect(27, 8, 3, 14, LIGHTRED);
    gfx_rect(14, 10, 4, 4, WHITE);
    gfx_rect(15, 0, 1, 24, DARKGRAY);
}
static void ic_xo(void)
{
    gfx_rect(5, 1, 22, 22, WHITE);
    gfx_rect(12, 2, 1, 20, DARKGRAY); gfx_rect(19, 2, 1, 20, DARKGRAY);
    gfx_rect(6, 8, 20, 1, DARKGRAY);  gfx_rect(6, 15, 20, 1, DARKGRAY);
    gfx_char(6, 1, 'X', GREEN);
    gfx_char(13, 8, 'O', RED);
    gfx_char(20, 15, 'X', GREEN);
}
static void ic_piano(void)
{
    gfx_rect(2, 2, 28, 20, WHITE);
    for (int i = 1; i < 7; i++) gfx_rect(2 + i * 4, 2, 1, 20, DARKGRAY);
    static const int b[4] = { 5, 9, 17, 21 };
    for (int i = 0; i < 4; i++) gfx_rect(b[i], 2, 3, 12, BLACK);
}

static void ic_monitor(void)
{
    gfx_rrect(2, 1, 28, 21, 3, rgb_color(70, 75, 90));
    gfx_rect(4, 3, 24, 17, rgb_color(10, 20, 15));
    u16 g = rgb_color(90, 240, 120);
    gfx_line(4, 15, 9, 9, g); gfx_line(9, 9, 14, 13, g); gfx_line(14, 13, 20, 5, g); gfx_line(20, 5, 27, 11, g);
}
static void ic_util(void)          /* ящик с инструментами */
{
    gfx_rrect(11, 1, 10, 6, 2, rgb_color(90, 95, 110));
    gfx_rrect(13, 3, 6, 3, 1, rgb_color(240, 240, 240));
    gfx_rrect(3, 5, 26, 17, 3, rgb_color(170, 40, 40));
    gfx_vgrad(4, 6, 24, 15, rgb_color(250, 90, 80), rgb_color(190, 40, 40));
    gfx_rect(4, 11, 24, 2, rgb_color(120, 25, 25));
    gfx_rrect(14, 12, 4, 4, 1, rgb_color(240, 200, 60));
}
static void ic_wifi(void)
{
    for (int r = 14; r >= 4; r -= 5) {              /* дуги из точек */
        for (int a = 225; a <= 315; a += 5)
            gfx_rect(16 + r * icos(a) / 256, 20 + r * isin(a) / 256, 2, 2, r == 4 ? WHITE : LIGHTCYAN);
    }
    gfx_rect(15, 19, 3, 3, WHITE);
}
static void wifi_open(void) { if (wifi_count < 0) wifi_refresh(); }

static void ic_tasks(void)          /* график нагрузки */
{
    gfx_rect(3, 2, 26, 20, BLACK);
    gfx_frame(3, 2, 26, 20, DARKGRAY);
    static const int hgt[8] = { 4, 9, 6, 13, 8, 15, 11, 7 };
    for (int i = 0; i < 8; i++) gfx_rect(5 + i * 3, 20 - hgt[i], 2, hgt[i], i % 3 ? LIGHTGREEN : YELLOW);
}

static void ic_viewer(void)         /* картинка в рамке: горы и солнце */
{
    gfx_rrect(3, 2, 26, 20, 2, rgb_color(120, 125, 140));
    gfx_vgrad(4, 3, 24, 18, rgb_color(120, 190, 255), rgb_color(200, 235, 255));
    gfx_disc(22, 7, 2, rgb_color(255, 220, 60));
    for (int i = 0; i < 9; i++) gfx_rect(11 - i, 11 + i, i * 2 + 1, 1, rgb_color(60, 160, 70));
    for (int i = 0; i < 6; i++) gfx_rect(20 - i, 14 + i, i * 2 + 1, 1, rgb_color(40, 130, 60));
}

static void ic_gallery(void)        /* (3.3) три фотографии веером */
{
    gfx_rrect(4, 5, 16, 14, 1, rgb_color(230, 230, 230));
    gfx_rect(5, 6, 14, 10, rgb_color(255, 160, 80));
    gfx_rrect(9, 3, 18, 15, 1, WHITE);
    gfx_vgrad(10, 4, 16, 11, rgb_color(120, 190, 255), rgb_color(200, 235, 255));
    gfx_disc(22, 7, 2, rgb_color(255, 220, 60));
    for (int i = 0; i < 5; i++) gfx_rect(15 - i, 10 + i, i * 2 + 1, 1, rgb_color(60, 160, 70));
    gfx_rrect(12, 9, 17, 14, 1, rgb_color(250, 250, 250));
    gfx_vgrad(13, 10, 15, 10, rgb_color(255, 120, 160), rgb_color(150, 60, 200));
    gfx_disc(20, 15, 3, rgb_color(255, 240, 120));
}

static void ic_store(void)          /* сумка с покупками */
{
    u16 h = rgb_color(150, 80, 20);
    gfx_line(11, 9, 11, 5, h); gfx_line(21, 9, 21, 5, h); gfx_line(11, 5, 13, 2, h); gfx_line(21, 5, 19, 2, h); gfx_line(13, 2, 19, 2, h);
    gfx_rrect(6, 8, 20, 15, 3, rgb_color(200, 100, 20));
    gfx_vgrad(7, 9, 18, 13, rgb_color(255, 170, 60), rgb_color(230, 110, 20));
    gfx_disc(16, 15, 3, WHITE);
}

static void ic_web(void)            /* глобус */
{
    gfx_disc(16, 12, 11, rgb_color(40, 110, 220));
    gfx_disc(15, 11, 9, rgb_color(70, 150, 245));
    gfx_ellipse(12, 9, 5, 4, rgb_color(70, 190, 90));
    gfx_ellipse(20, 15, 4, 3, rgb_color(70, 190, 90));
    gfx_ellipse(9, 16, 2, 2, rgb_color(70, 190, 90));
    gfx_disc(11, 6, 2, rgb_color(170, 210, 255));                       /* блик */
}

void ic_gemini(void)         /* (4.7) две звёздочки (близнецы): синяя сверху, сиреневая снизу. Рисунок свой */
{
    static const u8 a[12] = { 11, 9, 7, 6, 5, 4, 3, 3, 2, 2, 1, 0 }, b[5] = { 4, 2, 1, 1, 0 };
    for (int y = -11; y <= 11; y++) { int w = a[y < 0 ? -y : y], k = y + 11; gfx_rect(13 - w, 12 + y, w * 2 + 1, 1, rgb_color(50 + k * 6, 120 - k, 240 - k)); }
    for (int y = -4; y <= 4; y++) { int w = b[y < 0 ? -y : y]; gfx_rect(26 - w, 5 + y, w * 2 + 1, 1, rgb_color(190, 110, 225)); }
}

void ic_chatgpt(void) { kbd_op(KBD_GNOME, 14, 0); }     /* (4.7) ailogo.c */
void ic_claude(void)  { kbd_op(KBD_GNOME, 14, 1); }

static void ic_clock(void)          /* будильник */
{
    gfx_disc(8, 3, 3, rgb_color(220, 50, 50)); gfx_disc(24, 3, 3, rgb_color(220, 50, 50));
    gfx_disc(16, 13, 11, rgb_color(200, 40, 40));
    gfx_disc(16, 13, 9, WHITE);
    gfx_line(16, 13, 16, 6, rgb_color(30, 30, 40));
    gfx_line(16, 13, 21, 15, rgb_color(30, 30, 40));
    gfx_disc(16, 13, 1, rgb_color(220, 50, 50));
}

/* Сапёр и 2048 — программы из /bin, открываются в своих окнах */
static void open_mines(void) { pwin_start("/bin/mines", ""); }
static void open_2048(void)  { pwin_start("/bin/2048", ""); }
static void open_checkers(void)  { pwin_start("/bin/checkers", ""); }
static void open_solitaire(void) { pwin_start("/bin/solitaire", ""); }
static void open_snake2(void)    { pwin_start("/bin/snake2", ""); }
static void open_moles(void)     { pwin_start("/bin/moles", ""); }

static void ic_moles(void)
{
    gfx_rect(0, 0, 32, 24, GREEN);
    gfx_ellipse(16, 19, 12, 4, BLACK);
    gfx_disc(16, 12, 8, BROWN);
    gfx_rect(11, 9, 3, 3, WHITE); gfx_rect(18, 9, 3, 3, WHITE);
    gfx_rect(14, 14, 4, 3, LIGHTRED);
}
static void ic_records(void)
{
    gfx_rect(10, 18, 12, 4, BROWN);                 /* кубок */
    gfx_rect(14, 13, 4, 5, YELLOW);
    gfx_disc(16, 8, 7, YELLOW);
    gfx_rect(9, 1, 14, 7, YELLOW);
    gfx_rect(4, 3, 4, 7, YELLOW); gfx_rect(24, 3, 4, 7, YELLOW);
    gfx_rect(15, 4, 2, 6, COLOR_ORANGE);
}
static void open_music(void)     { pwin_start("/bin/music", "/docs/music/ode.mus"); }
/* Значки игр и программ из /bin (картинка 32x24) */
static void ic_chess(void)          /* король */
{
    gfx_rect(14, 1, 4, 9, BLACK); gfx_rect(11, 4, 10, 3, BLACK);
    gfx_disc(16, 13, 5, BLACK);
    gfx_rect(9, 17, 14, 3, BLACK); gfx_rect(7, 20, 18, 3, BLACK);
    gfx_pixel(15, 12, WHITE);
}
static void ic_checkers(void)       /* доска и две шашки */
{
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 4; i++) gfx_rect(4 + i * 6, 3 + j * 6, 6, 6, (i + j) & 1 ? BROWN : YELLOW);
    gfx_disc(13, 11, 4, RED); gfx_disc(21, 17, 4, BLACK);
}
static void ic_solitaire(void)      /* две карты */
{
    gfx_rect(4, 2, 14, 20, BLACK); gfx_rect(5, 3, 12, 18, WHITE);
    gfx_rect(13, 4, 15, 19, BLACK); gfx_rect(14, 5, 13, 17, WHITE);
    gfx_disc(18, 11, 2, RED); gfx_disc(22, 11, 2, RED);
    gfx_rect(17, 12, 7, 2, RED); gfx_rect(19, 14, 3, 2, RED);
}
static void ic_tetris(void)         /* фигурки */
{
    gfx_rect(4, 14, 24, 8, BLUE);
    gfx_rect(4, 8, 8, 6, RED); gfx_rect(12, 8, 4, 6, RED);
    gfx_rect(16, 2, 4, 12, YELLOW);
    gfx_rect(20, 8, 8, 6, GREEN);
    for (int i = 0; i < 6; i++) gfx_rect(4 + i * 4, 14, 1, 8, BLACK);
}
static void ic_pong(void)           /* две ракетки и мяч */
{
    gfx_rect(2, 0, 28, 23, BLACK);
    gfx_rect(4, 4, 2, 9, WHITE); gfx_rect(26, 10, 2, 9, WHITE);
    gfx_rect(15, 8, 3, 3, WHITE);
    for (int y = 1; y < 23; y += 4) gfx_rect(16, y, 1, 2, DARKGRAY);
}
static void ic_maze(void)           /* лабиринт */
{
    gfx_rect(3, 1, 26, 22, WHITE);
    gfx_frame(3, 1, 26, 22, BLUE);
    gfx_rect(8, 1, 2, 15, BLUE); gfx_rect(14, 7, 2, 16, BLUE); gfx_rect(20, 1, 2, 15, BLUE);
    gfx_disc(25, 19, 2, RED);
}
static void ic_music(void)          /* ноты */
{
    u16 c = rgb_color(110, 70, 220);
    gfx_ellipse(10, 18, 4, 3, c); gfx_ellipse(22, 15, 4, 3, c);
    gfx_rect(13, 3, 2, 15, c); gfx_rect(25, 1, 2, 14, c);
    gfx_line(14, 3, 26, 1, c); gfx_line(14, 4, 26, 2, c); gfx_line(14, 5, 26, 3, c);
}
static void ic_reader(void)         /* страница и лупа */
{
    gfx_rrect(4, 1, 18, 22, 2, rgb_color(120, 120, 130));
    gfx_vgrad(5, 2, 16, 20, WHITE, rgb_color(225, 230, 240));
    for (int l = 0; l < 5; l++) gfx_rect(7, 5 + l * 3, 12, 1, rgb_color(130, 135, 150));
    gfx_disc(22, 12, 5, rgb_color(200, 230, 255));
    ic_ring(22, 12, 6, rgb_color(40, 90, 200));
    gfx_line(26, 16, 30, 21, rgb_color(140, 90, 40)); gfx_line(27, 16, 31, 21, rgb_color(140, 90, 40));
}
static void ic_weather(void)        /* солнце за облаком */
{
    gfx_disc(20, 9, 7, rgb_color(255, 200, 40));
    gfx_disc(20, 9, 5, rgb_color(255, 230, 90));
    gfx_disc(11, 15, 6, rgb_color(225, 230, 240)); gfx_disc(19, 14, 7, rgb_color(240, 243, 250));
    gfx_rrect(5, 15, 24, 7, 3, rgb_color(240, 243, 250));
}
static void open_arkanoid(void) { pwin_start("/bin/arkanoid", ""); }
static void open_chat(void)     { pwin_start("/bin/chat", ""); }
static void ic_chat(void)           /* два облачка-реплики */
{
    gfx_rect(2, 2, 18, 11, LIGHTBLUE); gfx_rect(6, 13, 3, 3, LIGHTBLUE);
    gfx_rect(12, 10, 18, 11, LIGHTGREEN); gfx_rect(24, 21, 3, 3, LIGHTGREEN);
    gfx_rect(5, 6, 12, 1, WHITE); gfx_rect(15, 14, 12, 1, BLACK); gfx_rect(15, 17, 8, 1, BLACK);
}
static void open_battle(void)   { pwin_start("/bin/battle", ""); }
static void open_invaders(void) { pwin_start("/bin/invaders", ""); }
static void ic_invaders(void)       /* пришелец и кораблик */
{
    gfx_rect(10, 3, 12, 3, PINK); gfx_rect(6, 6, 20, 5, PINK);
    gfx_rect(10, 7, 3, 2, BLACK); gfx_rect(19, 7, 3, 2, BLACK);
    gfx_rect(6, 11, 3, 4, PINK); gfx_rect(23, 11, 3, 4, PINK);
    gfx_rect(15, 16, 2, 3, WHITE);
    gfx_rect(9, 21, 14, 3, LIGHTCYAN); gfx_rect(14, 19, 4, 2, LIGHTCYAN);
}
static void open_sokoban(void)  { pwin_start("/bin/sokoban", ""); }
static void open_race(void)     { pwin_start("/bin/race", ""); }
static void open_jump(void)     { pwin_start("/bin/jump", ""); }
static void open_tanks(void)    { pwin_start("/bin/tanks", ""); }
static void open_kolobok(void)   { pwin_start("/bin/kolobok", ""); }
static void ic_tube(void)           /* (4.4) YouTube: красная скруглённая кнопка с белым треугольником */
{
    gfx_rrect(3, 5, 26, 18, 5, rgb_color(255, 0, 51));
    for (int i = 0; i < 9; i++) gfx_rect(13, 9 + i, i < 5 ? i + 1 : 9 - i, 1, WHITE);
}
static void ic_runi(void)           /* Руни: синий шар, жёлтое кольцо, R (как логотип) */
{
    gfx_rrect(7, 1, 22, 22, 11, rgb_color(43, 92, 230));
    gfx_rect(2, 14, 28, 2, rgb_color(245, 197, 24)); gfx_rect(4, 16, 4, 2, rgb_color(245, 197, 24)); gfx_rect(26, 12, 4, 2, rgb_color(245, 197, 24));
    gfx_text(14, 7, "R", WHITE);
}
static void ic_video(void)          /* экран с кнопкой "пуск" и плёнка */
{
    gfx_rrect(2, 4, 28, 18, 3, rgb_color(30, 30, 40));
    for (int i = 0; i < 6; i++) { gfx_rect(4 + i * 4, 5, 2, 2, LIGHTGRAY); gfx_rect(4 + i * 4, 19, 2, 2, LIGHTGRAY); }
    gfx_rrect(5, 8, 22, 10, 2, rgb_color(230, 40, 40));
    for (int i = 0; i < 6; i++) gfx_rect(13 + i, 10 + i / 2, 1, 6 - (i / 2) * 2, WHITE);
}
static void ic_lan(void)            /* (3.6) два компьютера и стрелка между ними */
{
    for (int k = 0; k < 2; k++) {
        gfx_rrect(1 + k * 18, 5, 12, 9, 1, DARKGRAY);
        gfx_rect(2 + k * 18, 6, 10, 7, k ? rgb_color(120, 220, 140) : rgb_color(120, 180, 255));
        gfx_rect(5 + k * 18, 15, 4, 2, DARKGRAY);
    }
    gfx_rect(13, 9, 5, 2, COLOR_ORANGE);
    for (int i = 0; i < 4; i++) gfx_rect(16 + i, 7 + i, 1, 6 - 2 * i, COLOR_ORANGE);
}
static void ic_learn(void)          /* (3.6) "Учёба": яблоко и "1+2" */
{
    gfx_rrect(2, 3, 28, 19, 3, rgb_color(40, 120, 60));
    gfx_text(5, 9, "1+2", WHITE);
    gfx_disc(25, 16, 4, RED);
    gfx_rect(25, 10, 1, 3, BROWN);
}
/* (4.1) "Слайды", "Код", "Шрифты" — в модуле ext2 (apps2.c); здесь переходники */
int apps2_esc;
static int a2_xa[4];
static void a2_draw(int op, int x, int y, int w, int h)
{
    a2_xa[0] = x; a2_xa[1] = y; a2_xa[2] = w; a2_xa[3] = h;
    if (x2q(op, 0, (char *)a2_xa, 0) < 0) { gfx_rect(x, y, w, h, WHITE); gfx_text_fit(x + 8, y + 10, retro_mode() ? "Not in Runix Retro: this needs 160 MB of memory" : "Needs the module ext2.bin and 160 MB of memory", RED, w - 16, 0); }
}
static void a2_click(int op, int x, int y) { a2_xa[0] = x; a2_xa[1] = y; if (x2q(op, 0, (char *)a2_xa, 0) < 0) x2(op - 2, 0, 0, 0); }
static void g3d_open(void) { x2(110, 0, 0, 0); }   /* (4.1) 3D: Кристаллы */
static void g3d_draw(int x, int y, int w, int h) { a2_draw(111, x, y, w, h); }
static int g3d_key(int k) { return x2q(113, k, 0, 0) > 0; }
static void duel_open(void) { x2(102, 0, 0, 0); }   /* (4.1) Дуэль по сети */
static void duel_draw(int x, int y, int w, int h) { a2_draw(103, x, y, w, h); }
static void duel_click(int x, int y) { a2_click(104, x, y); }
static int duel_key(int k) { return x2q(105, k, 0, 0) > 0; }
static void vedit_win_open(void) { x2(92, 0, 0, 0); }   /* (4.1) Видеоредактор */
static void vedit_draw(int x, int y, int w, int h) { a2_draw(93, x, y, w, h); }
static void vedit_click(int x, int y) { a2_click(94, x, y); }
static int vedit_key(int k) { return x2q(95, k, 0, 0) > 0; }
static void vedit_drag(int x, int y) { a2_xa[0] = x; a2_xa[1] = y; x2q(96, 0, (char *)a2_xa, 0); }
static void vedit_release(void) { }
void vedit_open(const char *path)
{
    static char p[FS_PATH_MAX];
    ksprintf(p, "%s", path);
    if (x2(92, 0, 0, 0) < 0) return;
    desk_open(APP_VEDIT);
    notify(T("Opening the video..."));
    desk_flush();
    x2(97, 0, p, 0);
    desk_redraw();
}
static void transl_open(void) { x2(84, 0, 0, 0); }   /* (4.1) Переводчик */
static void transl_draw(int x, int y, int w, int h) { a2_draw(85, x, y, w, h); }
static void transl_click(int x, int y) { a2_click(86, x, y); }
static int transl_key(int k) { return x2q(87, k, 0, 0) > 0; }
static void transl_drag(int x, int y) { (void)x; (void)y; }
static void transl_release(void) { }
static void maps_open(void) { x2(76, 0, 0, 0); }   /* (4.1) Карты */
static void maps_draw(int x, int y, int w, int h) { a2_draw(77, x, y, w, h); }
static void maps_click(int x, int y) { a2_click(78, x, y); }
static int maps_key(int k) { return x2q(79, k, 0, 0) > 0; }
static void maps_drag(int x, int y) { a2_xa[0] = x; a2_xa[1] = y; x2q(80, 0, (char *)a2_xa, 0); }
static void maps_release(void) { x2q(81, 0, 0, 0); }
/* (4.6) окна из модуля: "Место на диске", "Байты", "Права программ" (win7_op в rights.c) */
static int w7a[4];
static void w7d(int op, int x, int y, int w, int h) { w7a[0] = x; w7a[1] = y; w7a[2] = w; w7a[3] = h; kbd_op(KBD_WINOP, op, (long)w7a); }
static void space_o(void) { kbd_op(KBD_WINOP, 0, 0); }
static void space_d(int x, int y, int w, int h) { w7d(1, x, y, w, h); }
static void space_c(int x, int y) { w7d(2, x, y, 0, 0); }
static int space_k(int k) { w7a[0] = k; return (int)kbd_op(KBD_WINOP, 3, (long)w7a); }
static void hex_d(int x, int y, int w, int h) { w7d(5, x, y, w, h); }
static void hex_c(int x, int y) { w7d(6, x, y, 0, 0); }
static int hex_k(int k) { w7a[0] = k; return (int)kbd_op(KBD_WINOP, 7, (long)w7a); }
static void rights_o(void) { kbd_op(KBD_WINOP, 8, 0); }
static void rights_d(int x, int y, int w, int h) { w7d(9, x, y, w, h); }
static void rights_c(int x, int y) { w7d(10, x, y, 0, 0); }
static int rights_k(int k) { w7a[0] = k; return (int)kbd_op(KBD_WINOP, 11, (long)w7a); }
/* (4.7) "Карточки", "Подкасты", "Время" (extras.c) */
static void cards_o(void) { kbd_op(KBD_WINOP, 12, 0); }
static void cards_d(int x, int y, int w, int h) { w7d(13, x, y, w, h); }
static void cards_c(int x, int y) { w7d(14, x, y, 0, 0); }
static int cards_k(int k) { w7a[0] = k; return (int)kbd_op(KBD_WINOP, 15, (long)w7a); }
static void pods_o(void) { kbd_op(KBD_WINOP, 16, 0); }
static void pods_d(int x, int y, int w, int h) { w7d(17, x, y, w, h); }
static void pods_c(int x, int y) { w7d(18, x, y, 0, 0); }
static int pods_k(int k) { w7a[0] = k; return (int)kbd_op(KBD_WINOP, 19, (long)w7a); }
static void time_d(int x, int y, int w, int h) { w7d(21, x, y, w, h); }
static void time_c(int x, int y) { w7d(22, x, y, 0, 0); }
static void cam_d(int x, int y, int w, int h) { w7d(23, x, y, w, h); }
static void cam_c(int x, int y) { w7d(24, x, y, 0, 0); }
static int cam_k(int k) { w7a[0] = k; return (int)kbd_op(KBD_WINOP, 25, (long)w7a); }
static void ic_cam(void)
{
    gfx_rrect(4, 5, 24, 16, 3, rgb_color(70, 80, 100)); gfx_rrect(10, 2, 12, 5, 2, rgb_color(70, 80, 100));
    gfx_disc(16, 13, 6, WHITE); gfx_disc(16, 13, 5, rgb_color(50, 120, 220)); gfx_disc(14, 11, 1, WHITE); gfx_disc(25, 8, 1, rgb_color(240, 90, 80));
}
static void ic_cards(void)
{
    gfx_rrect(8, 2, 20, 14, 2, rgb_color(90, 150, 240));
    gfx_rrect(3, 6, 20, 14, 2, DARKGRAY); gfx_rrect(4, 7, 18, 12, 2, WHITE);
    gfx_text(6, 9, "A", BLUE); gfx_text(14, 9, "?", RED);
}
static void ic_pods(void)
{
    gfx_disc(16, 10, 9, rgb_color(150, 70, 210)); gfx_disc(16, 10, 7, WHITE); gfx_disc(16, 10, 5, rgb_color(150, 70, 210));
    gfx_disc(16, 10, 2, WHITE); gfx_rrect(14, 13, 5, 9, 2, WHITE); gfx_rrect(15, 14, 3, 8, 1, rgb_color(150, 70, 210));
}
static void ic_time(void)
{
    gfx_disc(16, 12, 10, DARKGRAY); gfx_disc(16, 12, 8, WHITE);
    gfx_rect(16, 6, 1, 7, BLACK); gfx_rect(16, 12, 6, 1, RED);
}
void tools_open(int app, const char *path) { desk_open(app); kbd_op(KBD_WINOP, app == APP_HEX ? 4 : 0, (long)path); }
static void ic_space(void)                          /* круг-диаграмма */
{
    gfx_disc(16, 12, 10, rgb_color(70, 130, 220)); gfx_disc(16, 12, 4, rgb_color(225, 230, 240));
    for (int i = 0; i < 9; i++) gfx_rect(17, 11 - i, i < 4 ? 9 - i / 2 : 11 - i, 1, rgb_color(240, 120, 60));
}
static void ic_hex(void) { gfx_rrect(3, 2, 26, 20, 3, rgb_color(35, 40, 55)); gfx_text(8, 4, "4D", LIGHTGREEN); gfx_text(8, 13, "5A", YELLOW); }
static void ic_rights(void)                         /* щит и ключ */
{
    for (int i = 0; i < 20; i++) { int hw = i < 10 ? 10 : 20 - i; gfx_rect(16 - hw, 2 + i, hw, 1, rgb_color(60, 150, 90)); gfx_rect(16, 2 + i, hw, 1, rgb_color(40, 120, 70)); }
    gfx_disc(16, 9, 3, WHITE); gfx_rect(15, 11, 3, 7, WHITE); gfx_rect(18, 15, 2, 2, WHITE);
}
static void slides_open(void) { x2(60, 0, 0, 0); }
static void slides_draw(int x, int y, int w, int h) { a2_draw(61, x, y, w, h); }
static void slides_click(int x, int y) { a2_click(62, x, y); }
static int slides_key(int k) { return x2q(63, k, 0, 0) > 0; }
static void code_open(void) { x2(64, 0, 0, 0); }
static void code_draw(int x, int y, int w, int h) { a2_draw(65, x, y, w, h); }
static void code_click(int x, int y) { a2_click(66, x, y); }
static int code_key(int k) { return x2q(67, k, 0, 0) > 0; }
static void fonts_open(void) { x2(68, 0, 0, 0); }
static void fonts_draw(int x, int y, int w, int h) { a2_draw(69, x, y, w, h); }
static void fonts_click(int x, int y) { a2_click(70, x, y); }
static int fonts_key(int k) { return x2q(71, k, 0, 0) > 0; }
static void fonts_drag(int x, int y) { a2_xa[0] = x; a2_xa[1] = y; x2q(72, 0, (char *)a2_xa, 0); }
static void fonts_release(void) { x2q(73, 0, 0, 0); }
static int fonts_pen(void) { return 0; }
void apps2_open_file(const char *path)
{
    int l = strlen(path), sl = l > 7 && !strcmp(path + l - 7, ".slides");
    static char p[FS_PATH_MAX];
    ksprintf(p, "%s", path);
    if (x2(sl ? 60 : 64, 0, 0, 0) < 0) return;
    x2(74, 0, p, 0);
    desk_open(sl ? APP_SLIDES : APP_CODE);
}
void font_user_boot(void)                           /* (4.1) включённый свой шрифт — после входа */
{
    user_font8 = 0;
    if (fs_setting_get(SET_MYFONT) != 1) return;
    char p[FS_PATH_MAX];
    const char *n = user_name();
    if (n[0]) ksprintf(p, "/home/%s/myfont.r8f", n); else ksprintf(p, "/myfont.r8f");
    if (1024 + BOOT_MEM_KB < 128 * 1024) return;   /* память 111.68 МБ (рядом с закладками браузера) — нужно 128 МБ */
    if (fs_read_file(p, (char *)0x6FAF000, 2048) == 2048) user_font8 = (u8 *)0x6FAF000;
}
static void ic_duel(void)                           /* (4.1) Дуэль: два танка друг против друга */
{
    gfx_rect(2, 12, 10, 9, rgb_color(30, 100, 40)); gfx_rect(3, 13, 8, 7, rgb_color(90, 200, 90)); gfx_rect(11, 15, 5, 2, BLACK);
    gfx_rect(20, 4, 10, 9, rgb_color(30, 70, 140)); gfx_rect(21, 5, 8, 7, rgb_color(80, 150, 240)); gfx_rect(16, 7, 4, 2, BLACK);
    gfx_disc(18, 16, 1, YELLOW);
}
static void ic_g3d(void)                            /* (4.1) Кристаллы 3D: синий кристалл на клетчатом полу */
{
    gfx_rect(2, 18, 28, 8, rgb_color(80, 150, 80)); gfx_rect(8, 18, 6, 8, rgb_color(100, 180, 100)); gfx_rect(20, 18, 6, 8, rgb_color(100, 180, 100));
    for (int i = 0; i < 8; i++) { gfx_rect(16 - i, 3 + i, 1 + i * 2, 1, rgb_color(110 + i * 12, 180 + i * 8, 255)); gfx_rect(16 - i, 17 - i, 1 + i * 2, 1, rgb_color(60 + i * 8, 120 + i * 10, 230)); }
}
static void ic_vedit(void)                          /* (4.1) Видеоредактор: плёнка и ножницы */
{
    gfx_rect(2, 6, 22, 14, rgb_color(30, 30, 40));
    for (int i = 0; i < 5; i++) { gfx_rect(4 + i * 4, 7, 2, 2, LIGHTGRAY); gfx_rect(4 + i * 4, 17, 2, 2, LIGHTGRAY); }
    gfx_rect(5, 10, 7, 6, rgb_color(90, 160, 230)); gfx_rect(13, 10, 8, 6, rgb_color(230, 150, 60));
    gfx_line(20, 3, 29, 20, rgb_color(200, 200, 210)); gfx_line(29, 3, 20, 20, rgb_color(200, 200, 210));
    gfx_disc(20, 22, 2, RED); gfx_disc(29, 22, 2, RED);
}
static void ic_transl(void)                         /* (4.1) Переводчик: две карточки А и A */
{
    gfx_rect(3, 4, 15, 14, BLUE);
    gfx_text(7, 7, "A", WHITE);
    gfx_rect(13, 12, 15, 14, RED);
    gfx_rect(14, 13, 13, 12, WHITE);
    gfx_text(17, 15, "\xA0", RED);
}
static void ic_maps(void)                           /* (4.1) Карты: сложенная карта с меткой */
{
    gfx_rect(3, 4, 8, 17, rgb_color(170, 211, 223));
    gfx_rect(11, 2, 9, 17, rgb_color(205, 230, 190));
    gfx_rect(20, 4, 8, 17, rgb_color(170, 211, 223));
    gfx_rect(3, 12, 25, 2, rgb_color(250, 210, 120));
    gfx_disc(16, 8, 4, RED);
    gfx_rect(15, 11, 2, 5, RED);
    gfx_disc(16, 8, 1, WHITE);
}
static void ic_slides(void)
{
    gfx_rrect(2, 2, 28, 20, 2, rgb_color(230, 120, 40));
    gfx_rect(5, 5, 22, 14, WHITE);
    gfx_rect(8, 7, 16, 2, rgb_color(230, 120, 40));
    gfx_rect(8, 11, 12, 1, DARKGRAY); gfx_rect(8, 14, 10, 1, DARKGRAY);
}
static void ic_code(void)
{
    gfx_rrect(2, 2, 28, 20, 2, rgb_color(30, 32, 40));
    gfx_text(5, 8, "</>", rgb_color(110, 190, 255));
}
static void ic_fonts(void)
{
    gfx_rrect(2, 2, 28, 20, 2, WHITE);
    gfx_frame(2, 2, 28, 20, DARKGRAY);
    gfx_text(5, 8, "Aa", BLACK);
    gfx_rect(22, 6, 4, 4, BLACK); gfx_rect(22, 14, 4, 4, BLACK);
}
static int learn_xa[4];
static void learn_open(void) { x2(48, 0, 0, 0); }
static void learn_draw(int x, int y, int w, int h)
{
    learn_xa[0] = x; learn_xa[1] = y; learn_xa[2] = w; learn_xa[3] = h;
    if (x2q(49, 0, (char *)learn_xa, 0) < 0) { gfx_rect(x, y, w, h, WHITE); gfx_text_fit(x + 8, y + 10, retro_mode() ? "Not in Runix Retro: this needs 160 MB of memory" : "Needs the 3.6 module ext2.bin and 160 MB of memory", RED, w - 16, 0); }
}
static void learn_click(int x, int y) { learn_xa[0] = x; learn_xa[1] = y; if (x2q(50, 0, (char *)learn_xa, 0) < 0) x2(48, 0, 0, 0); }   /* модуля ещё нет — щелчок пробует загрузить снова */
static int learn_key(int k) { return x2q(51, k, 0, 0) > 0; }
/* (3.6) окно "Передача файлов" — в модуле ext2 (lan.c); здесь только переходники */
static int lan_xa[4];
static void lan_open(void) { x2(40, 0, 0, 0); }
static void lan_draw(int x, int y, int w, int h)
{
    lan_xa[0] = x; lan_xa[1] = y; lan_xa[2] = w; lan_xa[3] = h;
    if (x2q(41, 0, (char *)lan_xa, 0) < 0) { gfx_rect(x, y, w, h, WHITE); gfx_text_fit(x + 8, y + 10, retro_mode() ? "Not in Runix Retro: this needs 160 MB of memory" : "Needs the 3.6 module ext2.bin and 160 MB of memory", RED, w - 16, 0); }
}
static void lan_click(int x, int y) { lan_xa[0] = x; lan_xa[1] = y; x2q(42, 0, (char *)lan_xa, 0); }
static int lan_key(int k) { return x2q(43, k, 0, 0) > 0; }
static void ic_cmdr(void)           /* две синие панели со строчками */
{
    for (int k = 0; k < 2; k++) {
        gfx_rrect(2 + k * 15, 3, 13, 19, 1, rgb_color(20, 40, 160));
        gfx_rect(2 + k * 15, 3, 13, 3, k ? rgb_color(0, 170, 170) : rgb_color(90, 110, 220));
        for (int l = 0; l < 4; l++) gfx_rect(4 + k * 15, 8 + l * 3, 8 - (l & 1) * 3, 1, l == 1 && !k ? YELLOW : LIGHTCYAN);
    }
}
static void ic_jump(void)           /* герой в прыжке над землёй с монеткой */
{
    gfx_vgrad(2, 1, 28, 18, rgb_color(110, 180, 255), rgb_color(180, 220, 255));
    gfx_rect(2, 19, 28, 4, rgb_color(150, 90, 40)); gfx_rect(2, 19, 28, 2, rgb_color(60, 190, 70));
    gfx_disc(24, 6, 2, rgb_color(255, 210, 40));
    gfx_rrect(10, 4, 8, 3, 1, rgb_color(230, 40, 40));
    gfx_rect(11, 7, 6, 3, rgb_color(250, 200, 160));
    gfx_rrect(10, 10, 8, 5, 1, rgb_color(40, 90, 230));
    gfx_rect(9, 15, 3, 2, rgb_color(110, 60, 20)); gfx_rect(16, 14, 3, 2, rgb_color(110, 60, 20));
}
static void ic_kolobok(void)        /* Колобок на лесной дорожке и крошки */
{
    u16 d = rgb_color(70, 40, 0);
    gfx_rect(2, 2, 28, 22, rgb_color(10, 60, 20));
    gfx_rect(2, 19, 28, 5, rgb_color(40, 150, 50));
    gfx_disc(12, 13, 8, rgb_color(210, 120, 20)); gfx_disc(12, 13, 7, rgb_color(255, 205, 60));
    gfx_rect(9, 9, 2, 3, d); gfx_rect(14, 9, 2, 3, d);
    gfx_rect(9, 15, 1, 1, d); gfx_rect(10, 16, 5, 1, d); gfx_rect(15, 15, 1, 1, d);
    gfx_rect(22, 14, 2, 2, WHITE); gfx_rect(26, 14, 2, 2, WHITE);
}
static void ic_tanks(void)          /* танк на поле среди кирпичей */
{
    gfx_rect(2, 2, 28, 22, rgb_color(40, 50, 35));
    gfx_rect(2, 4, 8, 6, rgb_color(190, 80, 40)); gfx_rect(22, 14, 8, 6, rgb_color(190, 80, 40));
    gfx_rect(2, 6, 8, 1, rgb_color(110, 50, 30)); gfx_rect(22, 16, 8, 1, rgb_color(110, 50, 30));
    gfx_rect(11, 10, 3, 12, rgb_color(130, 110, 20)); gfx_rect(19, 10, 3, 12, rgb_color(130, 110, 20));
    gfx_rect(14, 11, 5, 10, rgb_color(230, 200, 40));
    gfx_rect(14, 14, 5, 5, rgb_color(130, 110, 20));
    gfx_rect(15, 4, 3, 10, rgb_color(130, 110, 20));
    gfx_rect(16, 2, 1, 2, WHITE);
}
static void ic_race(void)           /* дорога вдаль и машинка */
{
    gfx_rect(2, 2, 28, 8, LIGHTBLUE);
    gfx_rect(2, 10, 28, 14, GREEN);
    for (int y = 10; y < 24; y++) { int hw = 1 + (y - 10); gfx_rect(16 - hw, y, hw * 2, 1, DARKGRAY); }
    gfx_rect(15, 12, 2, 3, WHITE); gfx_rect(15, 18, 2, 3, WHITE);
    gfx_rect(10, 17, 12, 5, RED); gfx_rect(12, 14, 8, 3, RED); gfx_rect(13, 15, 6, 1, LIGHTCYAN);
    gfx_rect(10, 22, 3, 2, BLACK); gfx_rect(19, 22, 3, 2, BLACK);
}
static void ic_arkanoid(void)       /* кирпичи, мяч, ракетка */
{
    static const u8 c[3] = { LIGHTRED, YELLOW, LIGHTGREEN };
    for (int r = 0; r < 3; r++) for (int i = 0; i < 4; i++) gfx_rect(2 + i * 7, 1 + r * 4, 6, 3, c[r]);
    gfx_disc(18, 15, 2, WHITE);
    gfx_rect(9, 21, 14, 2, BLUE);
}
static void ic_battle(void)         /* кораблик на волнах */
{
    gfx_rect(2, 17, 28, 6, BLUE);
    gfx_rect(5, 12, 22, 5, DARKGRAY); gfx_rect(7, 17, 18, 1, DARKGRAY);
    gfx_rect(12, 7, 8, 5, LIGHTGRAY); gfx_rect(15, 2, 2, 5, BLACK);
    for (int i = 0; i < 4; i++) gfx_rect(4 + i * 7, 20, 4, 1, LIGHTCYAN);
}
static void ic_sokoban(void)        /* ящик и место для него */
{
    gfx_rect(3, 5, 16, 16, BROWN); gfx_rect(5, 7, 12, 12, YELLOW);
    gfx_line(5, 7, 16, 18, BROWN); gfx_line(16, 7, 5, 18, BROWN);
    gfx_rect(23, 13, 5, 5, LIGHTRED);
}
static void open_notepad(void) { }   /* пустой Блокнот: окно открывает таблица; текст — notepad_open */
static void ic_sheet(void)          /* клеточки таблицы */
{
    gfx_rect(3, 2, 26, 20, WHITE); gfx_frame(3, 2, 26, 20, DARKGRAY);
    gfx_rect(3, 2, 26, 5, GREEN);
    for (int i = 1; i < 3; i++) gfx_rect(3 + i * 9, 2, 1, 20, DARKGRAY);
    for (int j = 1; j < 4; j++) gfx_rect(3, 2 + j * 5, 26, 1, LIGHTGRAY);
}
static void ic_mail(void)           /* конверт */
{
    gfx_rrect(3, 5, 26, 16, 2, rgb_color(130, 135, 150));
    gfx_vgrad(4, 6, 24, 14, WHITE, rgb_color(225, 230, 240));
    gfx_line(4, 6, 16, 14, rgb_color(130, 135, 150)); gfx_line(27, 6, 16, 14, rgb_color(130, 135, 150));
    gfx_rrect(22, 7, 5, 5, 1, rgb_color(230, 60, 60));
}
static void ic_program(void)        /* окошко: программа из /bin */
{
    gfx_rect(3, 2, 26, 20, BLACK); gfx_rect(4, 3, 24, 18, WHITE);
    gfx_rect(4, 3, 24, 4, BLUE);
    gfx_rect(7, 10, 12, 2, DARKGRAY); gfx_rect(7, 14, 16, 2, DARKGRAY);
}
/* Значки пунктов меню Runix */
static void ic_folder_programs(void)
{
    gfx_rect(3, 4, 11, 4, BROWN); gfx_rect(3, 7, 26, 15, YELLOW);
    gfx_rect(9, 10, 14, 9, BLUE); gfx_rect(10, 13, 12, 5, WHITE);
}
static void ic_games(void)          /* джойстик */
{
    u16 b = rgb_color(70, 75, 95);
    gfx_disc(8, 14, 6, b); gfx_disc(24, 14, 6, b); gfx_rrect(6, 8, 20, 12, 5, b);
    gfx_rect(6, 13, 7, 2, WHITE); gfx_rect(8, 11, 2, 6, WHITE);
    gfx_disc(22, 12, 1, rgb_color(240, 70, 70)); gfx_disc(25, 15, 1, rgb_color(80, 220, 100));
    gfx_disc(19, 15, 1, rgb_color(80, 140, 255)); gfx_disc(22, 18, 1, rgb_color(255, 210, 50));
}
static void ic_lock(void)
{
    ic_ring(16, 9, 6, rgb_color(130, 135, 150));
    ic_ring(16, 9, 5, rgb_color(130, 135, 150));
    gfx_rrect(8, 10, 16, 13, 2, rgb_color(200, 150, 30));
    gfx_vgrad(9, 11, 14, 11, rgb_color(255, 225, 100), rgb_color(225, 165, 30));
    gfx_disc(16, 15, 2, rgb_color(60, 50, 30)); gfx_rect(15, 16, 2, 4, rgb_color(60, 50, 30));
}
static void ic_reboot(void)
{
    for (int a = 100; a <= 360; a += 6) gfx_rect(16 + 8 * isin(a) / 256 - 1, 12 - 8 * icos(a) / 256 - 1, 3, 3, GREEN);   /* дуга-стрелка */
    gfx_rect(17, 1, 8, 3, GREEN); gfx_rect(22, 1, 3, 8, GREEN);
}
static void ic_power(void)
{
    for (int a = 30; a <= 330; a += 6) gfx_rect(16 + 8 * isin(a) / 256 - 1, 13 - 8 * icos(a) / 256 - 1, 3, 3, RED);   /* кольцо с разрывом сверху */
    gfx_rect(15, 1, 3, 12, RED);
}
static void open_tetris(void)  { pwin_start("/bin/tetris", ""); }
static void open_pong(void)    { pwin_start("/bin/pong", ""); }
static void open_maze(void)    { pwin_start("/bin/maze", ""); }
static int ext_top(void)                        /* окно Chrome или Brave уже есть — наверх */
{
    int r = x2q(126, 8, 0, 0);
    if (r == 3 && x2q(126, 7, "https://www.google.com/", 0) == 1) return 1;     /* окно закрыли только что, браузер ещё дописывает своё — вернуть его */
    if (r != 2) return 0;
    for (int i = 0; i < PWIN_COUNT; i++) if (pwin_is_ext(i)) desk_open(APP_PROG0 + i);
    return 1;
}
static int browser_run(const char *path, const char *url)
{
    if (lx_busy()) { notify("Memory is busy (big program or 720p video)."); return 0; }
    if (fs_setting_get(SET_CHROME) & 2) return pwin_start(path, url) >= 0;
    char c[300]; ksprintf_n(c, sizeof(c), "%s %s\n", path, url);
    desk_open(APP_TERMINAL); term_type(c);
    return 1;
}
void open_ext(const char *name)
{
    char p[FS_PATH_MAX];
    const char *site = !strcmp(name, "Gemini") ? "https://gemini.google.com/app" : !strcmp(name, "ChatGPT") ? "https://chatgpt.com/" : !strcmp(name, "Claude") ? "https://claude.ai/new" : 0;
    if (site) { if (x2q(126, 8, 0, 0) >= 2 ? !(x2q(126, 7, (char *)site, 0) == 1 && ext_top()) && chrome_path(p) : chrome_path(p)) browser_run(p, site); return; }
    if (!ext_top() && (name[0] == 'C' ? chrome_path(p) : brave_path(p))) browser_run(p, name[0] == 'C' ? "https://www.google.com/" : "https://search.brave.com/");
}
static void open_chess(void)   { pwin_start("/bin/chess", ""); }

static void ic_mines(void)
{
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 4; i++) gfx_rect(2 + i * 7, j * 7 + 2, 6, 6, (i + j) % 3 ? LIGHTGRAY : DARKGRAY);
    gfx_disc(23, 16, 4, BLACK);                 /* мина */
    gfx_pixel(22, 15, WHITE);
    gfx_rect(9, 9, 1, 7, BLACK);                /* флажок */
    gfx_rect(10, 9, 4, 3, RED);
}

static void ic_2048(void)
{
    static const u8 c[4] = { YELLOW, COLOR_ORANGE, LIGHTRED, BROWN };
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) gfx_rect(4 + i * 13, 0 + j * 12, 12, 11, c[j * 2 + i]);
    gfx_text(5, 2, "2", BLACK); gfx_text(18, 2, "4", WHITE);
}

static void ic_saver(void)          /* монитор, а в нём Сатурн */
{
    gfx_rect(2, 0, 28, 19, DARKGRAY);
    gfx_rect(4, 2, 24, 15, BLACK);
    gfx_ellipse(16, 9, 10, 2, LIGHTGRAY);
    gfx_disc(16, 9, 4, COLOR_ORANGE);
    gfx_rect(7, 10, 19, 1, LIGHTGRAY);
    gfx_pixel(7, 4, WHITE); gfx_pixel(25, 14, WHITE); gfx_pixel(22, 4, WHITE);
    gfx_rect(12, 19, 8, 2, DARKGRAY);
    gfx_rect(8, 21, 16, 2, DARKGRAY);
}

static void console_open(void) { leave = 1; }

/* ------------------------------------------------------------
   Таблица приложений. Порядок = порядок иконок на столе.
   Номера (APP_...) объявлены в runix.h.
   ------------------------------------------------------------ */
const struct app apps[] = {
 /* подпись    заголовок       ширина высота иконка  открыть  рисовать   щелчок      клавиша   тащить   отпустить перо */
 { "Calc",     "Calculator",   204, 216, ic_calc,     0,          calc_draw,  calc_click,  calc_key,  0,          0,             0 },
 { "Files",    "Files",        200, 160, ic_files,    0,          files_draw, files_click, files_key, 0,          0,             0 },
 { "Paint",    "Paint",        560, 300, ic_paint,    paint_open, paint_draw, paint_click, paint_key, paint_drag, paint_release, paint_pen },
 { "Calendar", "Calendar",     360, 150, ic_cal,      cal_open,   cal_draw,   cal_click,   cal_key,         0,          0,             0 },
 { "Terminal", "Console (terminal)", 308, 184, ic_term,     term_open,  term_draw,  term_click,  term_key,  0,          0,             0 },
 { "Settings", "Settings",     476, 256, ic_settings, 0,          set_draw,   set_click,   set_key,       0,          0,             0 },
 { "System",   "System information", 300, 120, ic_sys, 0,         sys_draw,   0,           0,         0,          0,             0 },
 { "Monitor",  "System monitor", 236, 128, ic_monitor, 0,           mon_draw,   0,           0,         0,          0,             0 },
 { "Utility",  "Utilities",    292, 108, ic_util,     0,          util_draw,  util_click,  0,         0,          0,             0 },
 { "Wi-Fi",    "Wi-Fi",        236, 150, ic_wifi,     wifi_open,  wifiw_draw, wifiw_click, 0,         0,          0,             0 },
 { "Clock",    "Clock",        300, 150, ic_clock,    0,          clock_draw, clock_click, clock_key, 0,          0,             0 },
 { "Viewer",   "Picture viewer", 330, 220, ic_viewer, 0,          viewer_draw, viewer_click, viewer_key, 0,        0,             0 },
 { "Tasks",    "Task manager", 400, 232, ic_tasks,    0,          tasks_draw, tasks_click, tasks_key, 0,          0,             0 },
 { "Store",    "Store - programs for Runix", 480, 212, ic_store, 0, store_draw, store_click, store_key, 0,       0,             0 },
 { "Browser",  "Runix Web - browser", 600, 420, ic_web,  0,          webw_draw,  webw_click,  webw_key,  0,          0,             0 },
 { "Reader",   "Reader - text viewer", 420, 300, ic_reader, 0,   reader_draw, reader_click, reader_key, 0,       0,             0 },
 { "Weather",  "Weather",      360, 190, ic_weather, 0,       weather_draw, weather_click, weather_key, 0,     0,             0 },
 { "Player",   "Player - WAV, MP3, FLAC", 320, 122, ic_f_music, 0,       player_draw, player_click, player_key, 0,      0,             0 },
 { "Notepad",  "Notepad",      420, 300, ic_f_text,  open_notepad, notepad_draw, notepad_click, notepad_key, notepad_drag, 0,       0 },
 { "Table",    "Table",        460, 230, ic_sheet,   0,           sheet_draw, sheet_click, sheet_key, 0,          0,             0 },
 { "Composer", "Composer",     380, 140, ic_music,   0,           composer_draw, composer_click, composer_key, 0,    0,             0 },
 { "Mail",     "Mail",         440, 200, ic_mail,    0,           mail_draw,  mail_click,  mail_key,  0,          0,             0 },
 { "Saver",    "Screen saver", 236, 100, ic_saver,    0,          saver_draw, saver_click, 0,         0,          0,             0 },
 { "Snake",    "Snake",        0,   0,   ic_snake,    open_snake,  0,         0,           0,         0,          0,             0 },
 { "Blocks",   "Blocks",       0,   0,   ic_blocks,   open_blocks, 0,         0,           0,         0,          0,             0 },
 { "Paddle",   "Paddle",       0,   0,   ic_paddle,   open_paddle, 0,         0,           0,         0,          0,             0 },
 { "XO",       "XO",           0,   0,   ic_xo,       open_xo,     0,         0,           0,         0,          0,             0 },
 { "Piano",    "Piano",        0,   0,   ic_piano,    open_piano,  0,         0,           0,         0,          0,             0 },
 { "Mines",    "Mines",        0,   0,   ic_mines,    open_mines,  0,         0,           0,         0,          0,             0 },
 { "2048",     "2048",         0,   0,   ic_2048,     open_2048,   0,         0,           0,         0,          0,             0 },
 { "Checkers", "Checkers",     0,   0,   ic_checkers,     open_checkers, 0,       0,           0,         0,          0,             0 },
 { "Solitaire","Solitaire",    0,   0,   ic_solitaire,     open_solitaire, 0,      0,           0,         0,          0,             0 },
 { "Snake 2",  "Snake 2",      0,   0,   ic_snake,     open_snake2, 0,         0,           0,         0,          0,             0 },
 { "Music",    "Music",        0,   0,   ic_music,     open_music,  0,         0,           0,         0,          0,             0 },
 { "Chess",    "Chess",        0,   0,   ic_chess,     open_chess,  0,         0,           0,         0,          0,             0 },
 { "Tetris",   "Tetris",       0,   0,   ic_tetris,     open_tetris, 0,         0,           0,         0,          0,             0 },
 { "Pong",     "Pong",         0,   0,   ic_pong,     open_pong,   0,         0,           0,         0,          0,             0 },
 { "Maze",     "Maze",         0,   0,   ic_maze,     open_maze,   0,         0,           0,         0,          0,             0 },
 { "Arkanoid", "Arkanoid",     0,   0,   ic_arkanoid, open_arkanoid, 0,       0,           0,         0,          0,             0 },
 { "Battleship","Battleship",  0,   0,   ic_battle,   open_battle, 0,         0,           0,         0,          0,             0 },
 { "Sokoban",  "Sokoban",      0,   0,   ic_sokoban,  open_sokoban, 0,        0,           0,         0,          0,             0 },
 { "Chat",     "Chat",         0,   0,   ic_chat,     open_chat,   0,         0,           0,         0,          0,             0 },
 { "Trash",    "Trash",        0,   0,   ic_trash,    open_trash,  0,         0,           0,         0,          0,             0 },
 { "Console",  "Console",      0,   0,   ic_console,  console_open, 0,        0,           0,         0,          0,             0 },
 { "Moles",    "Moles",        0,   0,   ic_moles,    open_moles,  0,         0,           0,         0,          0,             0 },
 { "Records",  "Records - best results", 300, 220, ic_records, 0, rec_draw,   0,           rec_key,   0,          0,             0 },
 { "Invaders", "Invaders",     0,   0,   ic_invaders, open_invaders, 0,       0,           0,         0,          0,             0 },
 { "Race",     "Race - avoid the cars!", 0, 0,   ic_race,     open_race,   0,         0,           0,         0,          0,             0 },
 { "Jump",     "Jump - run and jump!", 0, 0,     ic_jump,     open_jump,   0,         0,           0,         0,          0,             0 },
 { "Tanks",    "Tanks - defend your base!", 0, 0, ic_tanks,   open_tanks,  0,         0,           0,         0,          0,             0 },
 { "Kolobok",  "Kolobok - run from the Fox!", 0, 0, ic_kolobok, open_kolobok, 0,       0,           0,         0,          0,             0 },
 { "Camera",   "Camera", 500, 400, ic_cam, 0, cam_d, cam_c, cam_k, 0, 0, 0 },
 { "Cards",    "Cards - learn words", 420, 230, ic_cards, cards_o, cards_d, cards_c, cards_k, 0, 0, 0 },
 { "Podcasts", "Podcasts", 520, 300, ic_pods, pods_o, pods_d, pods_c, pods_k, 0, 0, 0 },
 { "Screen time", "Screen time", 440, 260, ic_time, 0, time_d, time_c, 0, 0, 0, 0 },
 { "Disk space", "Disk space - what takes it up", 480, 300, ic_space, space_o, space_d, space_c, space_k, 0, 0, 0 },
 { "Bytes",    "Bytes - look at a file and change it", 612, 330, ic_hex, 0, hex_d, hex_c, hex_k, 0, 0, 0 },
 { "Program rights", "Program rights - internet and files", 480, 320, ic_rights, rights_o, rights_d, rights_c, rights_k, 0, 0, 0 },
 { "Crystals 3D", "Crystals 3D - walk in 3D, collect crystals", 560, 380, ic_g3d, g3d_open, g3d_draw, 0, g3d_key, 0, 0, 0 },
 { "Duel",     "Duel - tanks over the network", 560, 380, ic_duel, duel_open, duel_draw, duel_click, duel_key, 0, 0, 0 },
 { "Video editor", "Video editor", 600, 400, ic_vedit, vedit_win_open, vedit_draw, vedit_click, vedit_key, vedit_drag, vedit_release, fonts_pen },
 { "Translator", "Translator - Russian and English", 520, 330, ic_transl, transl_open, transl_draw, transl_click, transl_key, transl_drag, transl_release, fonts_pen },
 { "Maps",     "Maps - OpenStreetMap", 560, 360, ic_maps, maps_open, maps_draw, maps_click, maps_key, maps_drag, maps_release, fonts_pen },
 { "Slides",   "Slides - presentations", 560, 330, ic_slides, slides_open, slides_draw, slides_click, slides_key, 0, 0, 0 },
 { "Code",     "Code - write programs", 560, 360, ic_code, code_open, code_draw, code_click, code_key, 0, 0, 0 },
 { "Fonts",    "Fonts - draw your letters", 560, 330, ic_fonts, fonts_open, fonts_draw, fonts_click, fonts_key, fonts_drag, fonts_release, fonts_pen },
 { "Commander", "Commander - two panels", 476, 300, ic_cmdr, cmdr_open, cmdr_draw, cmdr_click, cmdr_key, 0,       0,             0 },
 { "Learn",    "Learn - count with Runi", 420, 250, ic_learn, learn_open, learn_draw, learn_click, learn_key, 0, 0, 0 },
 { "Send files", "Send files - to another Runix", 440, 210, ic_lan, lan_open, lan_draw, lan_click, lan_key, 0, 0, 0 },
 { "Gallery",  "Gallery - all pictures", 480, 320, ic_gallery, gallery_open, gallery_draw, gallery_click, gallery_key, 0, 0,     0 },
 { "Runi",     "Runi - assistant", 420, 280, ic_runi, runi_win_open, runi_draw, runi_click, runi_key, 0,       0,             0 },
 { "Video",    "Video",        560, 360, ic_video,   0,           video_draw, video_click, video_key, 0,          0,             0 },
 { tube_title, tube_title,     520, 340, ic_tube,    tube_open,   tube_draw,  tube_click,  tube_key,  0,          0,             0 },
 /* окно консольной игры (textwin.c): 80x25 букв 8x8 */
 { textwin_title, textwin_title, 644, 414, 0,      0,           textwin_draw, 0,         textwin_key, 0,         0,             0 },
 /* окна программ из /bin (pwin.c): иконок у них нет */
 { pwin_title[0], pwin_title[0], 308, 142, 0,         0,          pwin_draw0, pwin_click0, pwin_key0, 0,          0,             0 },
 { pwin_title[1], pwin_title[1], 308, 142, 0,         0,          pwin_draw1, pwin_click1, pwin_key1, 0,          0,             0 },
 { pwin_title[2], pwin_title[2], 308, 142, 0,         0,          pwin_draw2, pwin_click2, pwin_key2, 0,          0,             0 },
 { pwin_title[3], pwin_title[3], 308, 142, 0,         0,          pwin_draw3, pwin_click3, pwin_key3, 0,          0,             0 },
 { pwin_title[4], pwin_title[4], 308, 142, 0,         0,          pwin_draw4, pwin_click4, pwin_key4, 0,          0,             0 },
 { pwin_title[5], pwin_title[5], 308, 142, 0,         0,          pwin_draw5, pwin_click5, pwin_key5, 0,          0,             0 },
};
_Static_assert(APP_VIEWER == 11 && APP_TASKS == 12, "Viewer must stay the 12th entry of apps[]");
_Static_assert(APP_MAIL == 21, "Mail: 22nd entry of apps[]");
_Static_assert(APP_SHEET == 19 && APP_COMPOSER == 20, "Table, Composer: 20th and 21st entries of apps[]");
_Static_assert(APP_PLAYER == 17 && APP_NOTEPAD == 18, "Player, Notepad: 18th and 19th entries of apps[]");
_Static_assert(APP_READER == 15 && APP_WEATHER == 16, "Reader, Weather: 16th and 17th entries of apps[]");
_Static_assert(APP_STORE == 13 && APP_BROWSER == 14, "Store and Browser: 14th and 15th entries of apps[]");
_Static_assert(APP_CLOCK == 10, "Clock must stay the 11th entry of apps[]");
const int app_count = APP_PROG0;            /* сколько иконок на столе */
_Static_assert(sizeof(apps) / sizeof(apps[0]) == APP_PROG0 + PWIN_COUNT, "APP_PROG0 is wrong");
