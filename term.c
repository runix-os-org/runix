/* ============================================================
   term.c — окно Terminal в RuniDesk.

   Пока выполняется команда, putch_hook = term_putc: всё, что
   команда печатает, попадает не на текстовый экран, а в "экран
   терминала" — таблицу ROWS x COLS (буква + цвет), которая
   рисуется в окне. Поэтому команды консоли работают здесь
   без всяких переделок.

   cnsl — уйти в полноэкранную консоль (Ctrl+Z там вернёт назад).

   Вкладки (до 4): у каждой свой экран, своя строка ввода и своя
   текущая папка. Ctrl+T — новая, Ctrl+W — закрыть, Ctrl+N — следующая;
   или щелчок по вкладке сверху. Сейчас открытая вкладка лежит в
   text/colors..., остальные — в saved[] (при переключении меняем местами).
   ============================================================ */
#include "runix.h"

/* Хранится до 60 строк по 78 букв; сколько видно — зависит от
   размера окна (развернули — видно больше) и от шрифта. */
#define COLS 78
#define ROWS 50
#define TABS 4
#define BAR  12                             /* высота полоски вкладок */

static char text[ROWS][COLS];
static u8   colors[ROWS][COLS];
static int  row, col, started;
static int  cols = 37;                      /* ширина окна в буквах: по ней переносим строки */
static char input[256];                     /* длинные команды: адреса видео */
static int  input_len;

static struct tab_state {
    char text[ROWS][COLS];
    u8   colors[ROWS][COLS];
    int  row, col, input_len;
    char input[256], cwd[FS_PATH_MAX];
} saved[TABS];
static int ntabs = 1, cur_tab;
static volatile int busy, job_task, intr;   /* команда в своей задаче (см. term_key) */

static void tab_store(struct tab_state *t)
{
    memcpy(t->text, text, sizeof(text)); memcpy(t->colors, colors, sizeof(colors));
    t->row = row; t->col = col; t->input_len = input_len;
    memcpy(t->input, input, sizeof(input));
    ksprintf(t->cwd, "%s", fs_cwd());
}
static void tab_load(const struct tab_state *t)
{
    memcpy(text, t->text, sizeof(text)); memcpy(colors, t->colors, sizeof(colors));
    row = t->row; col = t->col; input_len = t->input_len;
    memcpy(input, t->input, sizeof(input));
    if (t->cwd[0]) fs_chdir(t->cwd);
}
static void tab_switch(int n)
{
    if (n == cur_tab || n < 0 || n >= ntabs) return;
    tab_store(&saved[cur_tab]);
    tab_load(&saved[n]);
    cur_tab = n;
    desk_redraw();
}
static void prompt(void);
static void tab_new(void)
{
    if (ntabs >= TABS) return;
    tab_store(&saved[cur_tab]);
    memset(text, 0, sizeof(text)); memset(colors, 0, sizeof(colors));
    row = col = input_len = 0;
    cur_tab = ntabs++;
    void (*old)(char) = putch_hook;
    extern void term_putc_pub(char c);
    putch_hook = term_putc_pub;
    char s[64];                                     /* (3.3) было 40 — строка длиннее */
    ksprintf(s, "Tab %d. Ctrl+T new, Ctrl+W close, Ctrl+N next\n", cur_tab + 1);
    set_color(YELLOW, BLACK); puts(s); set_color(LIGHTGRAY, BLACK);
    putch_hook = old;
    prompt();
}
static void tab_close(void)
{
    if (ntabs <= 1) return;
    for (int i = cur_tab; i < ntabs - 1; i++) saved[i] = saved[i + 1];
    ntabs--;
    if (cur_tab >= ntabs) cur_tab = ntabs - 1;
    tab_load(&saved[cur_tab]);
    desk_redraw();
}

static void newline(void)
{
    col = 0;
    if (++row < ROWS) return;
    row = ROWS - 1;                         /* прокрутка: всё на строку вверх */
    memmove(text, text[1], (ROWS - 1) * COLS);
    memmove(colors, colors[1], (ROWS - 1) * COLS);
    memset(text[ROWS - 1], 0, COLS);
}

static void term_putc(char c)
{
    if (c == '\f') {                        /* "очистить" (команда clear) */
        memset(text, 0, sizeof(text));
        row = col = 0;
    } else if (c == '\n') newline();
    else if (c == '\r') col = 0;
    else if (c == '\b') { if (col > 0) col--; else if (row > 0) { row--; col = cols - 1; } }   /* назад через перенос */
    else {
        text[row][col] = c;
        colors[row][col] = get_color();                /* буква и фон (фон — для экранных программ) */
        if (++col >= cols) newline();
    }
    desk_redraw();
}

void term_putc_pub(char c) { term_putc(c); }

/* Коды ANSI (screen.c разбирает, здесь — делаем). app_mode: программа рисует
   весь экран сама (kilo) — показываем строки с первой, а не последние. */
static int app_mode, vis_rows = 20;
int term_key(int k);
int term_pct = -1;                                  /* (4.7) идёт установка: полоска внизу окна, 0..100 (ext2/chrome.c) */
void term_type(const char *s) { term_open(); while (*s) term_key(*s++); }   /* (4.4) набрать команду (меню "Отчёт о железе") */
int term_size(void) { return (cols - 1) | vis_rows << 16; }   /* (на столбец меньше: перенос в последнем столбце сдвинул бы строки) */
void term_ansi(int op, int a, int b)
{
    switch (op) {
    case 'H': case 'f':
        app_mode = 1;
        row = a ? a - 1 : 0; col = b ? b - 1 : 0;
        if (row >= ROWS) row = ROWS - 1;
        if (col >= cols) col = cols - 1;
        break;
    case 'J':
        if (a == 2) { memset(text, 0, sizeof(text)); memset(colors, 0, sizeof(colors)); app_mode = 1; }
        else { for (int c = col; c < COLS; c++) { text[row][c] = 0; colors[row][c] = 0; }
               for (int r = row + 1; r < ROWS; r++) { memset(text[r], 0, COLS); memset(colors[r], 0, COLS); } }
        break;
    case 'K': for (int c = col; c < COLS; c++) { text[row][c] = 0; colors[row][c] = get_color() & 0xF0; } break;
    case 'A': row -= a ? a : 1; if (row < 0) row = 0; break;
    case 'B': row += a ? a : 1; if (row >= ROWS) row = ROWS - 1; break;
    case 'C': col += a ? a : 1; if (col >= cols) col = cols - 1; break;
    case 'D': col -= a ? a : 1; if (col < 0) col = 0; break;
    case 'S': app_mode = 1; memset(text, 0, sizeof(text)); memset(colors, 0, sizeof(colors)); row = col = 0; break;
    case 's': app_mode = 0; memset(text, 0, sizeof(text)); memset(colors, 0, sizeof(colors)); row = col = 0; break;
    }
    desk_redraw();
}

static void prompt(void)
{
    void (*old)(char) = putch_hook;
    putch_hook = term_putc;
    u8 c = get_color();
    set_color(YELLOW, BLACK);
    puts("runix> ");
    set_color(c & 0x0F, BLACK);
    putch_hook = old;
}

void term_open(void)
{
    if (started) return;
    started = 1;
    putch_hook = term_putc;
    set_color(YELLOW, BLACK);
    puts("RuniDesk Terminal. Type help.\n");
    puts("cnsl - go to the full-screen console.\n");
    set_color(LIGHTGRAY, BLACK);
    putch_hook = 0;
    prompt();
}

static void term_draw_inner(int x, int y, int w, int h);
/* (4.6) задачу команды убили (kill, Диспетчер задач) — Терминал снова свободен */
static void revive(void)
{
    if (!busy || task_alive(job_task)) return;
    busy = 0; app_mode = 0;
    void (*old)(char) = putch_hook;
    putch_hook = term_putc;
    kprintf("\n[stopped]\n"); prompt();
    putch_hook = old;
}
void term_draw(int x, int y, int w, int h)
{
    revive();
    sysfont_mono = 1;                           /* Терминал — моноширинным шрифтом */
    term_draw_inner(x, y, w, h);
    sysfont_mono = 0;
}
static void term_draw_inner(int x, int y, int w, int h)
{
    int big = fs_setting_get(SET_BIGFONT), lh = big ? 16 : sysfont_on() ? 12 : 9;   /* (4.5) сглаженные буквы выше: при 9 строки налезали */
    gfx_rect(x, y, w, h, BLACK);
    sysfont_mono = 0;                           /* полоска вкладок: 1, 2, 3, 4 и "+" */
    gfx_rect(x, y, w, BAR, DARKGRAY);
    for (int i = 0; i < ntabs; i++) {
        char lb[12];
        ksprintf(lb, "%d", i + 1);
        gfx_rect(x + 2 + i * 34, y + 1, 32, BAR - 1, i == cur_tab ? BLACK : 19);
        gfx_text(x + 2 + i * 34 + 12, y + 3, lb, i == cur_tab ? LIGHTGREEN : LIGHTGRAY);
    }
    if (ntabs < TABS) { gfx_rect(x + 2 + ntabs * 34, y + 1, 16, BAR - 1, 19); gfx_text(x + 6 + ntabs * 34, y + 3, "+", WHITE); }
    sysfont_mono = 1;
    y += BAR; h -= BAR;
    if (term_pct >= 0 && h > 60) {
        char pc[8]; int bw = w - 56, p = term_pct > 100 ? 100 : term_pct;
        h -= 18;
        ksprintf(pc, "%d%%", p);
        gfx_round(x + 6, y + h + 4, bw, 10, 4, DARKGRAY);
        if (bw * p / 100 > 8) gfx_round(x + 6, y + h + 4, bw * p / 100, 10, 4, LIGHTGREEN);
        gfx_text(x + bw + 14, y + h + 5, pc, WHITE);
    }
    cols = (w - 8) / 8;
    if (cols > COLS) cols = COLS;
    if (cols < 10) cols = 10;
    int vis = (h - 4) / lh;                 /* сколько строк помещается */
    vis_rows = vis < ROWS ? vis : ROWS;
    int first = app_mode ? 0 : row - vis + 1;   /* обычно — последние строки, с курсором внизу */
    if (first < 0) first = 0;
    int last = app_mode ? first + vis - 1 : row;
    for (int r = first; r <= last && r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            u8 bg = colors[r][c] >> 4;
            if (bg) gfx_rect(x + 4 + c * 8, y + 2 + (r - first) * lh, 8, lh, bg);   /* фон буквы (строка состояния редактора) */
            if ((u8)text[r][c] > ' ') {               /* (u8): русские буквы — коды 128+, со знаком они "меньше пробела" */
                u16 fg = (colors[r][c] & 0x0F) ? (colors[r][c] & 0x0F) : LIGHTGRAY;
                if (big) gfx_char16(x + 4 + c * 8, y + 2 + (r - first) * lh, text[r][c], fg);
                else gfx_char(x + 4 + c * 8, y + 2 + (r - first) * lh, text[r][c], fg);
            }
        }
    gfx_rect(x + 4 + col * 8, y + 2 + (row - first) * lh + lh - 2, 8, 1, WHITE); /* курсор */
}

/* щелчок по полоске вкладок */
void term_click(int x, int y)
{
    revive();
    if (y >= BAR || busy) return;                     /* пока команда работает, вкладки не переключаем */
    int i = (x - 2) / 34;
    if (x < 2 || i < 0) return;
    if (i < ntabs) tab_switch(i);
    else if (i == ntabs && (x - 2) % 34 < 16) tab_new();
}

/* ------------------------------------------------------------
   Долгие команды (программы /bin, скрипты) — в своей задаче "terminal":
   рабочий стол живёт, пока они работают. Клавиши, пока команда идёт,
   — в её очередь (getkey в той задаче берёт отсюда); Ctrl+C — стоп.
   ------------------------------------------------------------ */
static char job[256];
#define TQ 64
static u8 tq[TQ];
static volatile int tq_head, tq_tail;
int term_task(void) { return busy ? job_task : 0; }
int term_key_ready(void) { return tq_head != tq_tail; }
int term_getkey(void)
{
    while (tq_head == tq_tail) {
        if (intr) { intr = 0; return 3; }             /* Ctrl+C — как клавиша 3 */
        sleep_ms(10);
    }
    u8 k = tq[tq_tail];
    tq_tail = (tq_tail + 1) % TQ;
    return k;
}
int term_interrupted(void) { if (intr) { intr = 0; return 1; } return 0; }
static void job_main(void)
{
    putch_hook = term_putc;
    shell_exec(job);
    if (app_mode) { app_mode = 0; memset(text, 0, sizeof(text)); memset(colors, 0, sizeof(colors)); row = col = 0; }   /* экранная программа кончилась */
    set_color(LIGHTGRAY, BLACK);
    prompt();
    putch_hook = 0;
    busy = 0;
    desk_redraw();
}

int term_key(int k)
{
    revive();
    if (busy) {                                       /* команда работает: клавиши — ей */
        if (k == 3) { intr = 1; prog_request_stop(job_task); return 1; }   /* Ctrl+C */
        int n = (tq_head + 1) % TQ;
        if (n != tq_tail) { tq[tq_head] = (u8)k; tq_head = n; }
        return 1;
    }
    if (k == 21) { while (input_len > 0) term_key('\b'); return 1; }   /* (4.7) Ctrl+U: стереть строку */
    if (k == 20) { tab_new(); desk_redraw(); return 1; }          /* Ctrl+T */
    if (k == 23) { tab_close(); return 1; }                       /* Ctrl+W */
    if (k == 14) { tab_switch((cur_tab + 1) % ntabs); return 1; } /* Ctrl+N */
    if (k == '\n') {
        void (*old)(char) = putch_hook;
        putch_hook = term_putc;
        putch('\n');
        input[input_len] = 0;
        input_len = 0;
        if (shell_is_long(input)) {         /* программа или скрипт — в своей задаче */
            putch_hook = old;
            memcpy(job, input, sizeof(job));
            tq_head = tq_tail = 0; intr = 0;
            busy = 1;
            job_task = task_create("terminal", job_main);
            if (job_task < 0) { busy = 0; putch_hook = term_putc; shell_exec(input); putch_hook = old; prompt(); }
            return 1;
        }
        shell_exec(input);                  /* выполняем команду */
        putch_hook = old;
        prompt();
        return 1;
    }
    void (*old)(char) = putch_hook;
    putch_hook = term_putc;
    if (k == 22) {                          /* Ctrl+V: вставить из буфера обмена */
        for (const char *c = clip_text(0); *c && *c != '\n' && input_len < 250; c++)
            if (*c >= ' ' && *c < 127) { input[input_len++] = *c; putch(*c); }
    } else if (k == 3) {                    /* Ctrl+C: набранное — в буфер */
        if (input_len) clip_set(input, input_len);
    } else if (k == '\b') {
        if (input_len > 0) { input_len--; puts("\b \b"); }
    } else if (((k >= ' ' && k < 127) || letter_key(k)) && input_len < 250) {
        input[input_len++] = (char)k;
        putch((char)k);
    } else {
        putch_hook = old;
        return 0;                           /* стрелки — указателю мыши */
    }
    putch_hook = old;
    return 1;
}
