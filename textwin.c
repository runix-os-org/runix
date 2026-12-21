/* ============================================================
   textwin.c — консольная игра в окне рабочего стола.

   Игры "Змейка", "Блоки", "Ракетка", "Крестики-нолики", "Пианино"
   рисуют прямо в текстовый экран 80x25. Из консоли (и из Terminal)
   они так и работают — на весь экран. А с рабочего стола (меню Runix)
   открываются в окне: игра работает в своей задаче, а всё, что она
   пишет на экран, попадает в буфер 80x25 (screen.c, textwin_task),
   клавиши окна — в её очередь (keyboard.c). Окно рисует этот буфер
   буквами 8x16 (шрифт текстового экрана) и растягивает под свой размер.
   ============================================================ */
#include "runix.h"

#define TW_W 640
#define TW_H 400
#define TW_PIX ((u8 *)(KBUF + 0x210000))      /* картинка окна 640x400: буквы 8x16, как на настоящем экране (в памяти 52 МБ) */

char textwin_title[24];
static void (*tw_game)(void);
static volatile int tw_done, tw_running;
static int keys[32], qh, qt;

int textwin_key_ready(void) { return qh != qt; }
int textwin_getkey(void)
{
    while (qh == qt) sleep_ms(20);
    int k = keys[qh];
    qh = (qh + 1) % 32;
    return k;
}

static void tw_task(void)
{
    tw_game();
    set_color(YELLOW, BLACK);
    puts("\nPress any key to close the window.");
    getkey();
    tw_done = 1;
    tw_running = 0;
    textwin_task = 0;
    task_exit();
}

/* Запустить игру в окне (одна за раз) */
void textwin_start(const char *title, void (*game)(void))
{
    if (tw_running) { desk_open(APP_TEXTWIN); return; }   /* уже идёт — показать её окно */
    int l = strlen(title);
    if (l > 22) l = 22;
    memcpy(textwin_title, title, l); textwin_title[l] = 0;
    textwin_reset();
    qh = qt = 0;
    tw_game = game;
    tw_done = 0;
    tw_running = 1;
    int t = task_create("textgame", tw_task);
    if (t < 0) { tw_running = 0; notify("Too many tasks."); return; }
    textwin_task = t;
    desk_open(APP_TEXTWIN);
}

int  textwin_running(void) { return tw_running; }
int  textwin_finished(void) { if (!tw_done) return 0; tw_done = 0; return 1; }   /* игра кончилась — окно закрыть (один раз) */
void textwin_close(void)                          /* окно закрыли — остановить игру */
{
    if (tw_running && textwin_task) task_kill(textwin_task);
    tw_running = 0;
    textwin_task = 0;
}

void textwin_draw(int x, int y, int w, int h)
{
    const u16 *c = textwin_cells();
    static u16 map[16];
    for (int i = 0; i < 16; i++) map[i] = i;
    for (int r = 0; r < 25; r++)                       /* буквы -> картинка 640x400 */
        for (int col = 0; col < 80; col++) {
            u16 v = c[r * 80 + col];
            u8 fg = v >> 8 & 15, bg = v >> 12 & 7;
            const u8 *g = vga_font16((u8)v);          /* шрифт текстового экрана: и рамки, и русские буквы */
            for (int j = 0; j < 16; j++) {
                u8 *p = TW_PIX + (r * 16 + j) * TW_W + col * 8, bits = g[j];
                for (int i = 0; i < 8; i++) p[i] = bits & (0x80 >> i) ? fg : bg;
            }
        }
    int s = w * 256 / TW_W, s2 = h * 256 / TW_H;     /* растянуть под окно, пропорции те же */
    if (s2 < s) s = s2;
    int dw = TW_W * s / 256, dh = TW_H * s / 256;
    if (dw != w || dh != h) gfx_rect(x, y, w, h, BLACK);
    gfx_blit8(TW_PIX, TW_W, TW_H, map, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh);
}

int textwin_key(int k)
{
    if (!tw_running) return 0;
    int next = (qt + 1) % 32;
    if (next != qh) { keys[qt] = k; qt = next; }
    return 1;                                         /* все клавиши — игре */
}
