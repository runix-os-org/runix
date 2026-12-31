/* ============================================================
   gnome.c — «Обзор» и календарь для стиля Gnome (4.7).

   Щелчок по логотипу (или клавиша Super): стол уменьшается, сверху поиск
   и рабочие столы, снизу док. Кнопка из девяти точек — все программы.
   Анимации нет: картинка стола снимается один раз, поэтому и слабый
   компьютер открывает «Обзор» сразу.
   ============================================================ */
#include "runix.h"

/* из desk.c */
void desk_render(void);
void desk_solo(int i, int *r);                    /* нарисовать одно окно; r — где оно */
void desk_power(int i);
int  desk_where(int px, int py);                  /* щёлкнули по окну в этой точке кадра: вывести вперёд */
void search_for(char *q);
void small_icon(void (*icon)(void), int x, int y, int w, int h);
int  has_ci(const char *s, const char *q);
void switch_ws(int n);
int  bar_clock(void);
int  dock_app(int i);
int  find_window(int app);
void open_ext(const char *name);
void (*app_icon(int a))(void); void ic_gemini(void); void ic_chatgpt(void); void ic_claude(void);
extern int cur_ws;

#define BG    gfx_c24(34, 34, 38)
#define CARD  gfx_c24(56, 56, 61)
#define DARK_ gfx_c24(74, 74, 80)
#define DOCK_H 46
#define MAXI 120

static int hit(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }
static void released(void) { int x, y, b; do { mouse_get(&x, &y, &b); sleep_ms(10); } while (b & 3); }

/* ---------- уменьшенный стол ---------- */
static u16 *pv; static u8 *pe;                    /* картинка и младшие биты цвета */
static int pvw, pvh, vx, vy, vw, vh, sv[3];       /* её размер; место на экране; gfx_shift, gfx_xshift */
static void shrink(const u16 *src, const u8 *e, int sw, int sh, int stride)
{
    for (int y = 0; y < pvh; y++)
        for (int x = 0; x < pvw; x++) {
            int x0 = x * sw / pvw, x1 = (x + 1) * sw / pvw, y0 = y * sh / pvh, y1 = (y + 1) * sh / pvh, n = 0, r = 0, g = 0, b = 0;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++) {
                    int k = j * stride + i;
                    u32 c = gfx_rgb(src[k] | (e ? (u32)e[k] << 16 : 0));
                    r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; n++;
                }
            u32 c = gfx_c24(r / n, g / n, b / n);
            pv[y * pvw + x] = c;
            if (pe) pe[y * pvw + x] = c >> 16;
        }
}
static void snapshot(void)
{
    int sc = gfx_scale(), ww = WORK_W, wh = TASKBAR_Y;
    desk_render();
    vh = SCREEN_H - 62 - DOCK_H - 22; vw = ww * vh / wh;
    if (vw > SCREEN_W - 100) { vw = SCREEN_W - 100; vh = wh * vw / ww; }
    vx = (SCREEN_W - vw) / 2; vy = 56 + (SCREEN_H - 62 - DOCK_H - 16 - vh) / 2;
    pvw = ((vx + vw) * sc >> 8) - (vx * sc >> 8); pvh = ((vy + vh) * sc >> 8) - (vy * sc >> 8);
    int room = 112000;                            /* временная картинка стола; с третьим байтом цвета — место редактора снимков */
    pv = desk_scratch(); pe = 0;
    if (screen.e) { room = 0x480000 / 3; pv = (u16 *)DEEP_AT(2); }
    while (pvw * pvh > room) { pvw = pvw * 7 / 8; pvh = pvh * 7 / 8; }
    if (screen.e) pe = (u8 *)(pv + pvw * pvh);
    shrink(screen.p, screen.e, ww * sc >> 8, wh * sc >> 8, gfx_phys_w());
}

/* картинка окна над его кнопкой на панели */
static void hover(int i)
{
    int r[4], px, py, b, sc = gfx_scale(), st = gfx_phys_w(), w = 176, h;
    desk_solo(i, r);
    if (r[0] < 0) { r[2] += r[0]; r[0] = 0; }
    if (r[1] < 0) { r[3] += r[1]; r[1] = 0; }
    if (r[0] + r[2] > WORK_W) r[2] = WORK_W - r[0];
    if (r[1] + r[3] > TASKBAR_Y) r[3] = TASKBAR_Y - r[1];
    if (r[2] < 8 || r[3] < 8) { desk_render(); return; }
    h = r[3] * w / r[2];
    if (h > 130) { h = 130; w = r[2] * h / r[3]; }
    if (w > r[2]) { w = r[2]; h = r[3]; }
    pvw = w * sc >> 8; pvh = h * sc >> 8;
    pv = desk_scratch(); pe = 0;
    if (screen.e) { pv = (u16 *)DEEP_AT(2); pe = (u8 *)(pv + pvw * pvh); }
    if (pvw < 1 || pvh < 1 || (!pe && pvw * pvh > 112000)) { desk_render(); return; }
    int o = (r[1] * sc >> 8) * st + (r[0] * sc >> 8);
    shrink(screen.p + o, screen.e ? screen.e + o : 0, r[2] * sc >> 8, r[3] * sc >> 8, st);
    desk_render();
    mouse_get(&px, &py, &b);
    int x = panel_vert ? (gfx_xshift ? 8 : WORK_W - w - 8) : px - w / 2, y = panel_vert ? py - h / 2 : gfx_shift ? 8 : TASKBAR_Y - h - 8;
    if (x + w > WORK_W - 6) x = WORK_W - w - 6;
    if (y + h > TASKBAR_Y - 6) y = TASKBAR_Y - h - 6;
    if (x < 6) x = 6;
    if (y < 6) y = 6;
    gfx_shadow(x - 4, y - 4, w + 8, h + 8);
    gfx_round(x - 4, y - 4, w + 8, h + 8, 5, CARD);
    gfx_blit24(pv, pe, pvw, pvh, x, y, w, h);
}

/* ---------- все программы ---------- */
static short it[MAXI]; static int nit;            /* номер в apps или -1 Chrome, -2 Gemini, -3 Brave, -4 ChatGPT, -5 Claude */
static const char *const ext_n[5] = { "Chrome", "Gemini", "Brave", "ChatGPT", "Claude" };
static const char *it_name(int k) { return it[k] < 0 ? ext_n[-1 - it[k]] : T(apps[it[k]].name); }
static void collect(const char *q)
{
    nit = 0;
    for (int a = -5; a < app_count && nit < MAXI; a++) {
        if (a < 0) { if ((a == -3 ? !brave_path(0) : !chrome_path(0)) || parental_blocked(a == -3 ? "brave" : "chrome")) continue; }
        else if (!apps[a].icon || !apps[a].name || !apps[a].name[0] || a >= APP_PROG0) continue;
        const char *n = a < 0 ? ext_n[-1 - a] : apps[a].name;
        if (q[0] && !has_ci(n, q) && (a < 0 || (!has_ci(T(n), q) && !has_ci(apps[a].title, q) && !has_ci(T(apps[a].title), q)))) continue;
        int k = nit++;                            /* по алфавиту */
        it[k] = a;
        for (; k > 0 && strcmp(it_name(k), it_name(k - 1)) < 0; k--) { short t = it[k]; it[k] = it[k - 1]; it[k - 1] = t; }
    }
}
static void icon_of(int a, int x, int y, int w, int h) { small_icon(a == -2 ? ic_gemini : a == -4 ? ic_chatgpt : a == -5 ? ic_claude : a < 0 ? apps[APP_BROWSER].icon : app_icon(a), x, y, w, h); }
static void start(int a) { if (a < 0) open_ext(ext_n[-1 - a]); else desk_open(a); }

#define CW_ 92
#define CH_ 60
static int cols(void) { int c = (SCREEN_W - 40) / CW_; return c > 9 ? 9 : c; }
static int rows(void) { return (SCREEN_H - 62 - DOCK_H - 34) / CH_; }
static int gx(void) { return (SCREEN_W - cols() * CW_) / 2; }
#define GY 58

/* ---------- рисование ---------- */
/* край соседнего стола: его обои (фон стола лежит готовым) */
static void wall_part(int x, int y, int w, int h, int right)
{
    const u16 *b = vga_hires_bg();
    int sc = gfx_scale(), pw = gfx_phys_w(), full = h * WORK_W / TASKBAR_Y;
    if (!vga_hires()) { gfx_round(x, y, w, h, 6, DARK_); return; }
    gfx_corners_save(x, y, w, h, 8);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int k = ((j * TASKBAR_Y / h) * sc >> 8) * pw + (((right ? full - w + i : i) * WORK_W / full) * sc >> 8);
            gfx_pixel(x + i, y + j, b[k] | (screen.e ? (u32)DEEP_AT(1)[k] << 16 : 0));
        }
    gfx_corners_restore(0);
}
static int dock_x(int *n)
{
    int k = 0, a;
    while (k < 12 && (k + 2) * 46 + 20 < SCREEN_W && (a = dock_app(k)) >= 0) k++;
    *n = k;
    return (SCREEN_W - (k + 1) * 46 - 8) / 2;
}
static void dots9(int x, int y) { for (int i = 0; i < 9; i++) gfx_round(x + i % 3 * 8, y + i / 3 * 8, 5, 5, 2, WHITE); }
static void draw(int grid, int sel, const char *q)
{
    char s[60];
    struct datetime t;
    int W = SCREEN_W, H = SCREEN_H, n;
    gfx_rect(0, 0, W, H, BG);
    for (int i = 0, x = 8; i < 4; i++) {           /* рабочие столы: нынешний — длинная чёрточка */
        int w = i == cur_ws ? 22 : 8;
        gfx_round(x, 5, w, 8, 4, i == cur_ws ? WHITE : DARKGRAY); x += w + 5;
    }
    rtc_read(&t);
    ksprintf(s, "%02d.%02d  %02d:%02d", t.day, t.month, t.hour, t.min);
    gfx_text((W - gfx_tw(s)) / 2, 5, s, WHITE);
    gfx_aa_disc((W - 13) * 256, 9 * 256, 5 * 256 + 128, WHITE);                   /* выключение: кольцо с чёрточкой */
    gfx_aa_disc((W - 13) * 256, 9 * 256, 4 * 256, BG);
    gfx_rect(W - 15, 2, 4, 6, BG);
    gfx_aa_line((W - 13) * 256, 3 * 256 + 128, (W - 13) * 256, 8 * 256, 190, WHITE);
    int sx = (W - 230) / 2;
    gfx_round(sx, 25, 230, 20, 9, CARD);
    gfx_disc(sx + 13, 34, 4, LIGHTGRAY); gfx_disc(sx + 13, 34, 2, CARD); gfx_rect(sx + 16, 37, 3, 2, LIGHTGRAY);
    if (q[0]) { gfx_text(sx + 26, 31, q, WHITE); gfx_rect(sx + 27 + gfx_tw(q), 29, 1, 12, WHITE); }
    else gfx_text_fit(sx + 26, 31, T("Find a program"), LIGHTGRAY, 196, 0);
    if (!grid) {
        for (int d = -1; d <= 1; d += 2)           /* соседние столы выглядывают по бокам: обои без окон */
            if (cur_ws + d >= 0 && cur_ws + d < 4) {
                int x = d < 0 ? 0 : vx + vw + 24, w = d < 0 ? vx - 24 : W - x;
                if (w > 4) wall_part(x, vy + 12, w, vh - 24, d < 0);
            }
        gfx_corners_save(vx, vy, vw, vh, 8);
        gfx_blit24(pv, pe, pvw, pvh, vx, vy, vw, vh);
        gfx_corners_restore(0);
    } else {
        int per = cols() * rows(), first = sel / per * per;
        if (!nit) gfx_text_fit(0, H / 2 - 20, T("Nothing found"), LIGHTGRAY, W, 1);
        for (int k = first; k < nit && k < first + per; k++) {
            int x = gx() + (k - first) % cols() * CW_, y = GY + (k - first) / cols() * CH_;
            if (k == sel) gfx_round(x + 2, y, CW_ - 4, CH_ - 4, 8, CARD);
            icon_of(it[k], x + CW_ / 2 - 20, y + 6, 40, 30);
            gfx_text_fit(x + 4, y + 42, it_name(k), WHITE, CW_ - 8, 1);
        }
        for (int p = 0, np = (nit + per - 1) / per; np > 1 && p < np; p++) gfx_round(W / 2 - np * 8 + p * 16, H - DOCK_H - 22, 8, 8, 4, p == first / per ? WHITE : DARKGRAY);
    }
    int dx = dock_x(&n), y = H - DOCK_H - 6;
    gfx_round(dx, y, (n + 1) * 46 + 8, DOCK_H, 12, CARD);
    for (int i = 0; i < n; i++) {
        int a = dock_app(i);
        icon_of(a, dx + 7 + i * 46, y + 6, 40, 30);
        if (find_window(a) >= 0) gfx_round(dx + 25 + i * 46, y + DOCK_H - 6, 4, 4, 2, WHITE);
    }
    gfx_rect(dx + 5 + n * 46, y + 8, 1, DOCK_H - 16, DARK_);
    if (grid) gfx_round(dx + 10 + n * 46, y + 5, 36, 36, 8, DARK_);
    dots9(dx + 17 + n * 46, y + 12);
}

/* «Обзор». Выход: щелчок мимо, Esc или выбранная программа */
static void overview(int grid)
{
    static const char *const pw[] = { "Lock screen", "Full-screen console", "Reboot", "Shut down", "Sleep", "Switch user" };
    char q[24] = "";
    int sel = 0, go = 0, run = 0, n, px, py, pb, qn = 0;
    snapshot();
    sv[0] = gfx_shift; sv[1] = gfx_xshift;
    gfx_shift = gfx_xshift = 0;
    collect(q);
    released();
    gfx_busy = 0;
    while (!go) {
        struct datetime t; rtc_read(&t);
        int was = t.min;
        draw(grid || qn, sel, q);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        for (u32 t0 = timer_ticks();;) {
            if (key_ready()) {
                int k = getkey(), G = grid || qn, per = cols() * rows();
                if (k == KEY_ESC) { if (qn) { qn = 0; q[0] = 0; collect(q); sel = 0; } else if (grid) grid = 0; else go = 1; }
                else if (k == '\n') { if (qn && !nit) go = 3; else if (G) { run = it[sel]; go = 2; } else go = 1; }
                else if (k == '\b') { if (qn) { q[--qn] = 0; collect(q); sel = 0; } }
                else if (k == KEY_RIGHT || k == KEY_LEFT) { int d = k == KEY_RIGHT ? 1 : -1; if (G) sel += d; else if (cur_ws + d >= 0 && cur_ws + d < 4) { switch_ws(cur_ws + d); go = 9; } }
                else if (k == KEY_DOWN) { if (G) sel += cols(); else grid = 1; }
                else if (k == KEY_UP) sel -= cols();
                else if (k == KEY_PGDN || k == KEY_WHEEL_DOWN) sel += per;
                else if (k == KEY_PGUP || k == KEY_WHEEL_UP) sel -= per;
                else if (((k >= ' ' && k < 127) || letter_key(k)) && qn < 22 && (qn || k != ' ')) { q[qn++] = k; q[qn] = 0; collect(q); sel = 0; }
                if (sel >= nit) sel = nit - 1;
                if (sel < 0) sel = 0;
                break;
            }
            int moved = mouse_get(&px, &py, &pb), G = grid || qn, per = cols() * rows(), over = -1;
            if (G && px >= gx() && py >= GY && px < gx() + cols() * CW_ && py < GY + rows() * CH_) { over = sel / per * per + (py - GY) / CH_ * cols() + (px - gx()) / CW_; if (over >= nit) over = -1; }
            if (pb & 1) {
                released();
                int dx = dock_x(&n), H = SCREEN_H, W = SCREEN_W;
                if (py >= H - DOCK_H - 6 && px >= dx && px < dx + (n + 1) * 46 + 8) {
                    int i = (px - dx - 4) / 46;
                    if (i < n) { run = dock_app(i); go = 2; } else { grid = !G; qn = 0; q[0] = 0; collect(q); sel = 0; }
                }
                else if (py < 20 && px > W - 30) go = 4;
                else if (py < 20 && px > W / 2 - 60 && px < W / 2 + 60) go = 5;
                else if (py < 20 && px < 90) {                              /* чёрточки столов */
                    int x = 8, i = 0;
                    for (; i < 3; i++) { x += (i == cur_ws ? 22 : 8) + 5; if (px < x) break; }
                    if (i == cur_ws) go = 1; else { switch_ws(i); go = 9; }
                }
                else if (hit(px, py, (W - 230) / 2, 25, 230, 20)) ;
                else if (over >= 0) { run = it[over]; go = 2; }
                else if (G) { int np = (nit + per - 1) / per, p = (px - W / 2 + np * 8) / 16; if (py > H - DOCK_H - 28 && px >= W / 2 - np * 8 && p < np) sel = p * per; }
                else if (hit(px, py, vx, vy, vw, vh)) go = 6;
                else if (py > vy && py < vy + vh && (px < vx - 20 || px > vx + vw + 20)) { int d = px < vx ? -1 : 1; if (cur_ws + d >= 0 && cur_ws + d < 4) { switch_ws(cur_ws + d); go = 9; } }
                else go = 1;
                break;
            }
            if (pb & 2) { released(); go = 1; break; }
            if (moved && over >= 0 && over != sel) { sel = over; break; }
            if (moved) gfx_cursor(px, py);
            if (timer_ticks() - t0 > TIMER_HZ) { t0 = timer_ticks(); rtc_read(&t); if (t.min != was) break; }
            sleep_ms(10);
        }
        if (go == 9) {                                                      /* другой стол: снять его картинку */
            gfx_shift = sv[0]; gfx_xshift = sv[1]; snapshot(); gfx_shift = gfx_xshift = 0; go = 0;
        }
    }
    gfx_shift = sv[0]; gfx_xshift = sv[1];
    desk_redraw();
    if (go == 2) start(run);
    if (go == 3) search_for(q);
    if (go == 4) desk_power(desk_menu((const char **)pw, 6, WORK_W - 200, 0));
    if (go == 5) kbd_do(KBD_GNOME, 1, 0);
    if (go == 6) desk_where((px - vx) * WORK_W / vw, (py - vy) * TASKBAR_Y / vh);
}

/* ---------- календарь под часами ---------- */
static int dim(int m, int y) { return m == 2 ? 28 + ((y % 4 == 0 && y % 100) || y % 400 == 0) : 30 + ((m + (m > 7)) & 1); }
static int wday(int y, int m, int d) { static const u8 k[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 }; y -= m < 3; return (y + y / 4 - y / 100 + y / 400 + k[m - 1] + d + 6) % 7; }   /* 0 — понедельник */
static void calendar(void)
{
    static const char *const mon[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    static const char *const wd[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
    enum { W = 224, H = 176, C = 30 };
    struct datetime t;
    rtc_read(&t);
    int m = t.month, y = t.year, px, py, pb, x = bar_clock() - W / 2, y0 = 4;
    if (x < 2) x = 2;
    released();
    gfx_busy = 0;
    for (;;) {
        char s[40];
        desk_render();
        gfx_shadow(x, y0, W, H);
        gfx_round(x, y0, W, H, 10, CARD);
        gfx_round(x + 6, y0 + 6, 20, 16, 6, DARK_); gfx_text(x + 12, y0 + 10, "<", WHITE);
        gfx_round(x + W - 26, y0 + 6, 20, 16, 6, DARK_); gfx_text(x + W - 20, y0 + 10, ">", WHITE);
        ksprintf(s, "%s %d", T(mon[m - 1]), y);
        gfx_text_fit(x + 30, y0 + 10, s, WHITE, W - 60, 1);
        for (int i = 0; i < 7; i++) gfx_text_fit(x + 7 + i * C, y0 + 30, T(wd[i]), LIGHTGRAY, C, 1);
        for (int d = 1, k = wday(y, m, 1); d <= dim(m, y); d++, k++) {
            int cx = x + 7 + k % 7 * C, cy = y0 + 44 + k / 7 * 18;
            if (d == t.day && m == t.month && y == t.year) gfx_round(cx + 4, cy - 4, C - 8, 16, 7, gfx_accent);
            ksprintf(s, "%d", d);
            gfx_text_fit(cx, cy, s, k % 7 > 4 ? LIGHTGRAY : WHITE, C, 1);
        }
        gfx_round(x + 8, y0 + H - 22, W - 16, 16, 6, DARK_);
        gfx_text_fit(x + 12, y0 + H - 18, T("Open the calendar"), WHITE, W - 24, 1);
        mouse_get(&px, &py, &pb);
        gfx_present(px, py);
        int d = 0;
        while (!d) {
            if (key_ready()) {
                int k = getkey();
                if (k == KEY_LEFT || k == KEY_PGUP || k == KEY_WHEEL_UP) d = -1;
                else if (k == KEY_RIGHT || k == KEY_PGDN || k == KEY_WHEEL_DOWN) d = 1;
                else { desk_redraw(); if (k == '\n') desk_open(APP_CAL); return; }
                break;
            }
            int moved = mouse_get(&px, &py, &pb);
            if (pb & 3) {
                released();
                if (hit(px, py, x + 2, y0 + 2, 28, 24)) d = -1;
                else if (hit(px, py, x + W - 30, y0 + 2, 28, 24)) d = 1;
                else if (!hit(px, py, x, y0, W, H)) { desk_redraw(); return; }
                else if (py > y0 + H - 26) { desk_redraw(); desk_open(APP_CAL); return; }
            }
            if (moved) gfx_cursor(px, py);
            sleep_ms(10);
        }
        m += d;
        if (m == 0) { m = 12; y--; }
        if (m == 13) { m = 1; y++; }
    }
}

/* 0 — «Обзор», 1 — календарь, 2 — дорисовать полосу сверху, 3 — все программы, дальше — comfort.c */
long gnome_op(int op, long b)
{
    if (op == 10) { hover((int)b); return 0; }
    if (op == 14) { ai_logo((int)(long)b); return 1; }
    if (op == 13) { const int *a = (const int *)b; int k = smile_at(RD_BUF, a[0], a[1]); if (k >= 0) smile_draw(a[2], a[3], k, 1); return k >= 0; }
    if (op == 12) return ocr_screen((const int *)b);
    if (op == 11) { smile_pick(); return 0; }
    if (op > 3) return comfort_op(op, (int *)b);
    if (op == 1) calendar();
    else if (op == 2) {
        struct datetime t; char s[12];
        rtc_read(&t); ksprintf(s, "%02d.%02d", t.day, t.month);
        logo_draw(WORK_W + 14, TASKBAR_Y + 2, 12);
        gfx_text(4, TASKBAR_Y + 5, T("Activities"), WHITE);
        gfx_text(bar_clock() - 48, TASKBAR_Y + 5, s, WHITE);
    }
    else overview(op == 3);
    return 0;
}
