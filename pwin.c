/* ============================================================
   pwin.c — программы из /bin в окнах RuniDesk.

   Программа работает в своей задаче (как "rain &"), а вместо
   экрана у неё — картинка окна (304 x 128 точек). Всё, что она
   печатает (puts), рисуется в окне буквами 8x8: 38 столбцов,
   16 строк. Клавиши, нажатые в этом окне, и щелчки мыши по нему
   достаются ей. А ещё есть графика: точки, прямоугольники, текст
   в любом месте (системные вызовы 15..19, prog.c).

   Рабочий стол (desk.c) просто показывает картинку в окне.
   ============================================================ */
#include "runix.h"

#define PW_W  304
#define PW_H  128
#define PCOLS (PW_W / 8)
#define PROWS (PW_H / 8)
#define QLEN  32

struct pwin {
    int  used, task, finished;
    u8   pix[PW_W * PW_H];
    int  cx, cy;                    /* курсор текста (в буквах) */
    u8   color;
    int  keys[QLEN], qh, qt;        /* очередь клавиш */
    int  click, mx, my;             /* последний щелчок */
    int  vx, vy, vw, vh;            /* где в окне картинка и какого размера (окно растянули — картинка тоже) */
    u32  fb;                        /* кадр большой программы (Doom): физический адрес, 0 — нет */
    int  fbw, fbh;
    u16  fbmap[256];                /* его палитра -> цвета Runix */
    int  bye;                       /* (4.6) Chrome закрылся сам: окно убрать */
    int  fbnew;                     /* (3.6) первый кадр: окно наверх и побольше — это сделает стол (pwin_desk_tick) */
    u8   ext;                       /* (4.6) окно ведёт модуль (Chrome, ext2/lxwin.inc) */
    int  ox, oy;                    /* (4.3) где картинка на экране (для мыши: наведение, перетаскивание) */
};

static struct pwin *const pw = (struct pwin *)KB_PWIN;   /* PWIN_COUNT окон — в памяти 52 МБ */
_Static_assert(sizeof(struct pwin) * PWIN_COUNT <= 0x40000, "pwin: окна не влезают в KB_PWIN");
char pwin_title[PWIN_COUNT][24];

/* ---------------- рисование в картинку окна ---------------- */
static void px(struct pwin *w, int x, int y, u8 c)
{
    if (x >= 0 && y >= 0 && x < PW_W && y < PW_H) w->pix[y * PW_W + x] = c;
}

static void rect(struct pwin *w, int x, int y, int rw, int rh, u8 c)
{
    for (int j = y; j < y + rh; j++) for (int i = x; i < x + rw; i++) px(w, i, j, c);
}

static void glyph(struct pwin *w, int x, int y, char ch, u8 fg, int bg)
{
    const u8 *f = glyph8((u8)ch);
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++) {
            if (f[j] & (0x80 >> i)) px(w, x + i, y + j, fg);
            else if (bg >= 0) px(w, x + i, y + j, bg);
        }
}

static void scroll(struct pwin *w)
{
    memmove(w->pix, w->pix + PW_W * 8, PW_W * (PW_H - 8));
    memset(w->pix + PW_W * (PW_H - 8), BLACK, PW_W * 8);
    w->cy = PROWS - 1;
}

/* ---------------- то, что вызывает prog.c ---------------- */
void pwin_putc(int i, char c)
{
    struct pwin *w = &pw[i];
    if (c == '\n') { w->cx = 0; if (++w->cy >= PROWS) scroll(w); }
    else if (c == '\r') w->cx = 0;
    else if (c == '\b') { if (w->cx) w->cx--; rect(w, w->cx * 8, w->cy * 8, 8, 8, BLACK); }
    else if (c == '\t') { do pwin_putc(i, ' '); while (w->cx % 4); return; }
    else {
        glyph(w, w->cx * 8, w->cy * 8, c, w->color, BLACK);
        if (++w->cx >= PCOLS) { w->cx = 0; if (++w->cy >= PROWS) scroll(w); }
    }
    desk_redraw();
}

void pwin_color(int i, int c) { pw[i].color = c ? c : LIGHTGRAY; }
void pwin_text_mode(int i) { pw[i].fb = 0; pw[i].color = LIGHTGRAY; pwin_clear(i); }    /* (4.3) SYS_CHAIN: кадр IDE -> текст программы */
void pwin_text_mode_keep(int i) { pw[i].fb = 0; desk_redraw(); }
void pwin_clear(int i) { memset(pw[i].pix, BLACK, sizeof(pw[i].pix)); pw[i].cx = pw[i].cy = 0; desk_redraw(); }

void pwin_put_at(int i, int x, int y, int ch, int attr)
{
    if (x < 0 || y < 0 || x >= PCOLS || y >= PROWS) return;
    glyph(&pw[i], x * 8, y * 8, ch, attr & 15, (attr >> 4) & 7);
    desk_redraw();
}

int pwin_key_ready(int i) { return pw[i].qh != pw[i].qt; }

int pwin_getkey(int i)
{
    struct pwin *w = &pw[i];
    while (w->qh == w->qt) sleep_ms(20);          /* ждём, не занимая процессор */
    int k = w->keys[w->qh];
    w->qh = (w->qh + 1) % QLEN;
    return k;
}

void pwin_pixel(int i, int x, int y, int c) { px(&pw[i], x, y, c); desk_redraw(); }
void pwin_rect(int i, int x, int y, int rw, int rh, int c)
{
    if (rw > PW_W) rw = PW_W;
    if (rh > PW_H) rh = PW_H;
    rect(&pw[i], x, y, rw, rh, c);
    desk_redraw();
}
void pwin_text(int i, int x, int y, const char *s, int c)
{
    for (; *s && x < PW_W; s++, x += 8) glyph(&pw[i], x, y, *s, c, -1);
    desk_redraw();
}
u32 pwin_size(void) { return PW_W | (PW_H << 16); }
/* (3.3) программа просит окно побольше (картинка растянется в 2 раза) */
static u8 pw_big[PWIN_COUNT];                     /* окно уже попросили сделать больше (до того, как оно открылось) */
void pwin_big(int i) { pw_big[i] = 1; desk_set_app_size(APP_PROG0 + i, PW_W * 2 + 8, PW_H * 2 + 24); }

/* Держат ли клавишу (скан-код sc, серые — 128 + код)? Только если это окно — сверху */
/* кадр игры: 8 бит на точку, своя палитра (RGB, 768 байт); окно — побольше, чтобы было видно */
void pwin_fb(int i, u32 phys, int w, int h, const u8 *pal)
{
    struct pwin *p = &pw[i];
    int first = !p->fb;
    p->fb = phys; p->fbw = w; p->fbh = h;
    if (pal) for (int k = 0; k < 256; k++) p->fbmap[k] = rgb_color(pal[k * 3], pal[k * 3 + 1], pal[k * 3 + 2]);
    if (first) p->fbnew = 1;                        /* (3.6) не отсюда: это задача программы, а стол в это время рисует окна —
                                                       desk_open отсюда портил список окон (окно 0x0 -> calc_draw(-4) -> memcpy на 4 ГБ) */
    desk_redraw();
}
/* (4.6) окно, которое рисует модуль: своё у программы уже есть или берём свободное. -1 — нет места */
int pwin_ext_open(const char *title, int me)        /* me — задача программы */
{
    int i = -1;
    for (int k = 0; k < PWIN_COUNT; k++) if (pw[k].used && !pw[k].finished && pw[k].task == me) i = k;
    for (int k = 0; k < PWIN_COUNT && i < 0; k++) if (!pw[k].used) { i = k; memset(&pw[k], 0, sizeof(pw[k])); pw[k].used = 1; pw[k].color = LIGHTGRAY; pw[k].task = me; }
    if (i < 0) return -1;
    ksprintf_n(pwin_title[i], 24, "%s", title);
    pw[i].ext = 1; pw[i].fbnew = 1;
    desk_redraw();
    return i;
}
void pwin_ext_end(int i, int code) { if (!pw[i].used || !pw[i].ext || pw[i].task != task_current()) return; pw[i].ext = 0; pw[i].bye = code == 0; pwin_finished(i, code); }
void pwin_ext_bye(int i) { if (pw[i].used && pw[i].ext) pw[i].bye = 1; }     /* закрыть окно на следующем круге стола */
int pwin_is_ext(int i) { return pw[i].used && pw[i].ext; }
void pwin_desk_tick(void)                           /* (3.6) зовёт стол, в своей задаче */
{
    for (int i = 0; i < PWIN_COUNT; i++) if (pw[i].used && pw[i].ext) x2q(126, 3, 0, 0);
    for (int i = 0; i < PWIN_COUNT; i++) {
        struct pwin *p = &pw[i];
        if (p->used && p->bye) { p->bye = 0; desk_close_app(APP_PROG0 + i); continue; }   /* Chrome закрылся сам — окно не нужно */
        if (!p->used || !p->fbnew) continue;
        p->fbnew = 0;
        if (p->ext) { desk_open(APP_PROG0 + i); desk_set_app_size(APP_PROG0 + i, SCREEN_W > 1100 ? 1000 : SCREEN_W - 80, SCREEN_H > 760 ? 640 : SCREEN_H - 70); continue; }
        int z = p->fbw >= 400 ? 1 : 2;              /* большой кадр (RunixBox 640x480) — как есть */
        desk_open(APP_PROG0 + i);                   /* игра — наверх, окно побольше */
        desk_set_app_size(APP_PROG0 + i, p->fbw * z + 8, p->fbh * z + 24);
    }
}

int pwin_held(int i, int sc)
{
    if (sc < 0 || sc > 255 || desk_top_app() != APP_PROG0 + i) return 0;
    return kbd_held[sc];
}

/* Щелчок: x | y << 16 | бит 31 "был щелчок"; 0 — щелчков не было */
u32 pwin_mouse(int i)
{
    struct pwin *w = &pw[i];
    if (!w->click) return 0;
    u32 right = w->click == 2 ? 0x40000000u : 0;     /* бит 30 — правая кнопка */
    w->click = 0;
    return (u32)w->mx | ((u32)w->my << 16) | 0x80000000u | right;
}

/* (4.3) где мышь сейчас (для рисования и наведения): x | y << 12 | кнопки << 24 | бит 27 — над картинкой | бит 31.
   Только когда окно — верхнее; иначе 0 */
u32 pwin_mouse_abs(int i)
{
    struct pwin *w = &pw[i];
    int mx, my, b;
    mouse_get(&mx, &my, &b);
    if (desk_top_app() != APP_PROG0 + i || w->vw <= 0 || w->vh <= 0) return 0;
    int W = w->fb ? w->fbw : PW_W, H = w->fb ? w->fbh : PW_H;
    int x = (mx - w->ox) * W / w->vw, y = (my - w->oy) * H / w->vh;
    int in = x >= 0 && y >= 0 && x < W && y < H;
    if (x < 0) x = 0; if (y < 0) y = 0; if (x >= W) x = W - 1; if (y >= H) y = H - 1;
    return (u32)x | (u32)y << 12 | (u32)(b & 7) << 24 | (u32)in << 27 | 0x80000000u;
}

/* Мышь для игр: сдвиг dx, dy (по 12 бит со знаком) | кнопки << 24 | бит 31.
   Только когда окно программы — верхнее; иначе 0 */
u32 pwin_mouse_rel(int i)
{
    int dx, dy, b = mouse_rel(&dx, &dy);
    if (desk_top_app() != APP_PROG0 + i) return 0;
    if (dx > 2047) dx = 2047; if (dx < -2047) dx = -2047;
    if (dy > 2047) dy = 2047; if (dy < -2047) dy = -2047;
    return ((u32)dx & 0xFFF) | ((u32)dy & 0xFFF) << 12 | (u32)(b & 7) << 24 | 0x80000000u;
}

/* Программа закончилась (сама или с ошибкой) */
void pwin_finished(int i, int code)
{
    if (!pw[i].used || pw[i].task != task_current()) return;   /* (4.6) окно уже закрыли, место могло достаться другой */
    pw[i].fb = 0;                                    /* память кадра возвращается браузеру — не рисовать её */
    struct pwin *w = &pw[i];
    w->finished = 1;
    w->color = code < 0 ? LIGHTRED : DARKGRAY;
    if (w->cx) pwin_putc(i, '\n');
    const char *m = code == -1 ? "[crashed - close the window]" :
                    code == -4 ? "[no free memory for programs]" : "[finished - close the window]";
    for (const char *p = m; *p; p++) pwin_putc(i, *p);
}

/* ---------------- то, что вызывает рабочий стол ---------------- */
/* Запустить программу в новом окне */
int pwin_start(const char *path, const char *args)
{
    if (!rux_warn(path)) return -7;                 /* (4.5) неизвестный автор — человек отказался */
    int i = -1;
    for (int k = 0; k < PWIN_COUNT; k++) if (!pw[k].used) { i = k; break; }
    if (i < 0) return -6;                           /* окон для программ больше нет */
    struct pwin *w = &pw[i];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->color = LIGHTGRAY;
    const char *name = path;
    for (const char *p = path; *p; p++) if (*p == '/') name = p + 1;
    int l = strlen(name);
    if (l > 4 && !strcmp(name + l - 4, ".rux")) l -= 4;     /* (4.5) chess.rux -> chess */
    if (l > 22) l = 22;
    if (!strcmp(name, "newyear")) { name = T("New Year"); l = strlen(name); }   /* (4.7) */
    memcpy(pwin_title[i], name, l);
    pwin_title[i][l] = 0;
    pw_big[i] = 0;
    int t = prog_start(path, args, i);
    if (t < 0) { w->used = 0; return t; }
    w->task = t;
    desk_open(APP_PROG0 + i);
    if (pw_big[i]) desk_set_app_size(APP_PROG0 + i, PW_W * 2 + 8, PW_H * 2 + 24);   /* программа уже успела попросить окно побольше */
    return t;
}

/* Окно закрыли: программу — остановить */
void pwin_close(int i)
{
    struct pwin *w = &pw[i];
    if (!w->used) return;
    if (w->ext) { w->ext = 0; w->used = 0; x2q(126, 4, 0, 0); return; }   /* Chrome закроется сам, допишет своё */
    if (!w->finished && task_alive(w->task)) task_kill(w->task);
    w->used = 0;
}

/* Окно программы ещё работает — тогда Esc достаётся ей, а не столу */
int pwin_wants_esc(int app)
{
    int i = app - APP_PROG0;
    return i >= 0 && i < PWIN_COUNT && pw[i].used && !pw[i].finished;
}

/* (4.7) Игра на весь экран: форма экрана другая — растянуть чуть неровно (до 15%, глазу не видно),
   а что останется по краям — цветом фона самой игры: его больше всего по краю картинки. -1 — обычное окно */
extern int desk_full_on;
static int full_fit(int *dw, int *dh, int cw, int ch, const u8 *p, int W, int H)
{
    if (!desk_full_on) return -1;
    int a = *dw * 115 / 100, b = *dh * 115 / 100, best = 0;
    if (*dw < cw) *dw = a < cw ? a : cw;
    if (*dh < ch) *dh = b < ch ? b : ch;
    u16 *n = desk_scratch();                        /* увеличение окон сейчас не нужно: игра занимает весь экран */
    memset(n, 0, 512);
    for (int i = 0; i < W; i++) { n[p[i]]++; n[p[(H - 1) * W + i]]++; }
    for (int j = 0; j < H; j++) { n[p[j * W]]++; n[p[j * W + W - 1]]++; }
    for (int i = 1; i < 256; i++) if (n[i] > n[best]) best = i;
    return best;
}
static void draw(int i, int x, int y, int cw, int ch)
{
    struct pwin *w = &pw[i];
    if (!w->finished && !task_alive(w->task)) {     /* убили командой kill */
        w->finished = 1;
        w->fb = 0;
        w->color = YELLOW;
        if (w->cx) pwin_putc(i, '\n');
        for (const char *p = "[stopped]"; *p; p++) pwin_putc(i, *p);
    }
    if (w->ext) { int q[4] = { x, y, cw, ch }; x2q(126, 0, (char *)q, 0); return; }
    static u16 pmap[256];                           /* цвета программ: 0..15 как у букв, 16..231 куб 6x6x6, 232..255 серые */
    if (!pmap[255]) for (int v = 0; v < 256; v++) {
        if (v < 16) pmap[v] = v;
        else if (v < 232) { int k = v - 16; pmap[v] = rgb_color(k / 36 * 51, k / 6 % 6 * 51, k % 6 * 51); }
        else pmap[v] = rgb_color((v - 232) * 10 + 8, (v - 232) * 10 + 8, (v - 232) * 10 + 8);
    }
    if (w->fb) {                                    /* кадр игры: вписать в окно */
        int s = cw * 256 / w->fbw, s2 = ch * 256 / w->fbh;
        if (s2 < s) s = s2;
        int dw = w->fbw * s / 256, dh = w->fbh * s / 256;
        if (dw < 1 || dh < 1) return;
        int bk = full_fit(&dw, &dh, cw, ch, (const u8 *)w->fb, w->fbw, w->fbh);
        w->vx = (cw - dw) / 2; w->vy = (ch - dh) / 2; w->vw = dw; w->vh = dh;
        if (dw != cw || dh != ch) gfx_rect(x, y, cw, ch, bk < 0 ? BLACK : w->fbmap[bk]);
        gfx_blit8((const u8 *)w->fb, w->fbw, w->fbh, w->fbmap, x + w->vx, y + w->vy, dw, dh);
        w->ox = x + w->vx; w->oy = y + w->vy;
        return;
    }
    /* окно растянули или развернули — картинка растёт вместе с ним (пропорции те же, по краям — чёрное) */
    int s = cw * 256 / PW_W, s2 = ch * 256 / PW_H;
    if (s2 < s) s = s2;
    if (s >= 256 && s < 256 * 5 / 4) s = 256;       /* чуть больше — не растягивать: буквы останутся ровными */
    int dw = PW_W * s / 256, dh = PW_H * s / 256;
    if (dw < 1 || dh < 1) return;
    int bk = full_fit(&dw, &dh, cw, ch, w->pix, PW_W, PW_H);
    w->vx = (cw - dw) / 2; w->vy = (ch - dh) / 2; w->vw = dw; w->vh = dh;
    if (dw != cw || dh != ch) gfx_rect(x, y, cw, ch, bk < 0 ? BLACK : pmap[bk]);
    gfx_blit8(w->pix, PW_W, PW_H, pmap, x + w->vx, y + w->vy, dw, dh);
    w->ox = x + w->vx; w->oy = y + w->vy;
}

static int key(int i, int k)
{
    struct pwin *w = &pw[i];
    if (w->finished) return 0;
    if (w->ext) { x2q(126, 2, (char *)&k, 0); return 1; }
    int next = (w->qt + 1) % QLEN;
    if (next != w->qh) { w->keys[w->qt] = k; w->qt = next; }
    return 1;                                       /* все клавиши — программе */
}

/* точка окна -> точка картинки программы (окно могли растянуть) */
static void to_pix(struct pwin *w, int *x, int *y)
{
    if (w->vw <= 0 || w->vh <= 0) return;
    int W = w->fb ? w->fbw : PW_W, H = w->fb ? w->fbh : PW_H;   /* (4.3) кадр большой программы — в его точках */
    *x = (*x - w->vx) * W / w->vw;
    *y = (*y - w->vy) * H / w->vh;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
    if (*x >= W) *x = W - 1;
    if (*y >= H) *y = H - 1;
}
static void click(int i, int x, int y) { if (pw[i].ext) { int q[2] = { x, y }; x2q(126, 1, (char *)q, 0); return; } to_pix(&pw[i], &x, &y); pw[i].mx = x; pw[i].my = y; pw[i].click = 1; }

/* Правая кнопка мыши (desk.c): например, флажок в Сапёре */
void pwin_rclick(int app, int x, int y)
{
    int i = app - APP_PROG0;
    if (i < 0 || i >= PWIN_COUNT || !pw[i].used) return;
    to_pix(&pw[i], &x, &y);
    pw[i].mx = x; pw[i].my = y; pw[i].click = 2;
}

#define PW_FUNCS(n) \
    void pwin_draw##n(int x, int y, int w, int h) { draw(n, x, y, w, h); } \
    int  pwin_key##n(int k) { return key(n, k); } \
    void pwin_click##n(int x, int y) { click(n, x, y); }
PW_FUNCS(0)
PW_FUNCS(1)
PW_FUNCS(2)
PW_FUNCS(3)
PW_FUNCS(4)
PW_FUNCS(5)
