/* RUNIX-RIGHTS: net   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* chess — шахматы против компьютера в окне RuniDesk.
   Ты — белые (внизу). Мышь: щёлкни фигуру, потом клетку. Клавиши:
   стрелки + пробел — то же самое, N — новая игра, Q — выход.
   Есть: все ходы фигур, шах, мат, пат. Нет: рокировки, взятия на
   проходе и выбора фигуры при превращении (пешка становится ферзём).
   Режимы (кнопки справа или клавиши 1-4):
     1 Лёгкий  — компьютер смотрит на 1 ход вперёд и часто ошибается,
     2 Средний — на 3 полухода (минимакс с альфа-бета отсечением),
     3 Сложный — на 4 полухода, сначала проверяет взятия,
     4 Онлайн  — игра с другим Runix через помощника на Mac.
   Фигуры — маленькие картинки 11x11 (силуэт + обводка). */
#include "app.h"
RUNIX_WINDOW_APP;

void *memcpy(void *d, const void *s, unsigned n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }

#define CELL 15
#define BX 4
#define BY 4

/* Клетка: 0 пусто; белые 1..6, чёрные -1..-6 (P=1 N=2 B=3 R=4 Q=5 K=6) */
typedef signed char board[64];
struct move { signed char from, to; };

static board b;
static int cur = 52, picked = -1, over, whose = 1;
static const char *msg = "Your move";
static const int value[7] = { 0, 100, 320, 330, 500, 900, 20000 };

static int side(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
static int absv(int v) { return v < 0 ? -v : v; }

static const int knight[8][2] = { {1,2},{2,1},{2,-1},{1,-2},{-1,-2},{-2,-1},{-2,1},{-1,2} };
static const int king[8][2] = { {1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1} };

/* Все "псевдо"-ходы стороны s (без проверки, что своего короля не подставил) */
static int pseudo(board bd, int s, struct move *out)
{
    int n = 0;
    for (int p = 0; p < 64; p++) {
        int v = bd[p];
        if (side(v) != s) continue;
        int t = absv(v), x = p % 8, y = p / 8;
        if (t == 1) {
            int dir = s > 0 ? -1 : 1, ny = y + dir;
            if (ny >= 0 && ny < 8) {
                if (!bd[ny * 8 + x]) {
                    out[n].from = p; out[n].to = ny * 8 + x; n++;
                    int start = s > 0 ? 6 : 1;
                    if (y == start && !bd[(y + 2 * dir) * 8 + x]) { out[n].from = p; out[n].to = (y + 2 * dir) * 8 + x; n++; }
                }
                for (int dx = -1; dx <= 1; dx += 2) {
                    int nx = x + dx;
                    if (nx >= 0 && nx < 8 && side(bd[ny * 8 + nx]) == -s) { out[n].from = p; out[n].to = ny * 8 + nx; n++; }
                }
            }
        } else if (t == 2 || t == 6) {
            for (int d = 0; d < 8; d++) {
                int nx = x + (t == 2 ? knight[d][0] : king[d][0]), ny = y + (t == 2 ? knight[d][1] : king[d][1]);
                if (nx < 0 || ny < 0 || nx > 7 || ny > 7 || side(bd[ny * 8 + nx]) == s) continue;
                out[n].from = p; out[n].to = ny * 8 + nx; n++;
            }
        } else {
            int d0 = t == 3 ? 1 : 0, d1 = t == 4 ? 4 : 8;            /* слон: диагонали, ладья: прямые, ферзь: всё */
            for (int d = 0; d < 8; d++) {
                int diag = d & 1;
                if ((t == 3 && !diag) || (t == 4 && diag)) continue;
                (void)d0; (void)d1;
                for (int k = 1; k < 8; k++) {
                    int nx = x + king[d][0] * k, ny = y + king[d][1] * k;
                    if (nx < 0 || ny < 0 || nx > 7 || ny > 7 || side(bd[ny * 8 + nx]) == s) break;
                    out[n].from = p; out[n].to = ny * 8 + nx; n++;
                    if (bd[ny * 8 + nx]) break;
                }
            }
        }
        if (n > 200) break;
    }
    return n;
}

static int attacked(board bd, int sq, int by)                         /* бьёт ли сторона by клетку sq */
{
    struct move ms[256];
    int n = pseudo(bd, by, ms);
    for (int i = 0; i < n; i++) if (ms[i].to == sq) return 1;
    return 0;
}

static int in_check(board bd, int s)
{
    for (int p = 0; p < 64; p++) if (bd[p] == 6 * s) return attacked(bd, p, -s);
    return 1;                                                         /* короля нет — считаем, что мат */
}

static void apply(board bd, struct move m)
{
    int v = bd[m.from];
    bd[m.from] = 0;
    if (absv(v) == 1 && (m.to / 8 == 0 || m.to / 8 == 7)) v = 5 * side(v);     /* в ферзи */
    bd[m.to] = v;
}

/* Настоящие (законные) ходы: не оставляют своего короля под шахом */
static int legal(board bd, int s, struct move *out)
{
    struct move ms[256];
    int n = pseudo(bd, s, ms), k = 0;
    for (int i = 0; i < n; i++) {
        board nb;
        memcpy(nb, bd, 64);
        apply(nb, ms[i]);
        if (!in_check(nb, s)) out[k++] = ms[i];
    }
    return k;
}

static int eval(board bd)                                             /* для белых: больше — лучше */
{
    int v = 0;
    for (int p = 0; p < 64; p++) {
        int c = bd[p], t = absv(c);
        if (!c) continue;
        int bonus = 0, x = p % 8, y = p / 8;
        if (t == 1) bonus = (c > 0 ? 6 - y : y - 1) * 4 + (x >= 2 && x <= 5 ? (x == 3 || x == 4 ? 10 : 4) : 0) * ((c > 0 ? 6 - y : y - 1) > 0);   /* пешки в центре — лучше */
        if (t == 2 || t == 3) bonus = 6 - (x < 4 ? 3 - x : x - 4) * 2 - (y < 4 ? 3 - y : y - 4) * 2;   /* ближе к центру */
        v += side(c) * (value[t] + bonus);
    }
    return v;
}

static void order(board bd, struct move *ms, int n)             /* взятия ценных фигур — вперёд */
{
    int k = 0;
    for (int i = 0; i < n; i++)
        if (bd[ms[i].to]) { struct move t = ms[k]; ms[k] = ms[i]; ms[i] = t; k++; }
    for (int i = 0; i < k; i++)
        for (int j = i + 1; j < k; j++)
            if (value[absv(bd[ms[j].to])] > value[absv(bd[ms[i].to])]) { struct move t = ms[i]; ms[i] = ms[j]; ms[j] = t; }
}

static int search(board bd, int s, int depth, int alpha, int beta)
{
    struct move ms[256];
    int n = legal(bd, s, ms);
    if (depth > 1) order(bd, ms, n);
    if (!n) return in_check(bd, s) ? -s * (100000 + depth) : 0;       /* мат или пат */
    if (depth == 0) return eval(bd);
    for (int i = 0; i < n; i++) {
        board nb;
        memcpy(nb, bd, 64);
        apply(nb, ms[i]);
        int v = search(nb, -s, depth - 1, alpha, beta);
        if (s > 0) { if (v > alpha) alpha = v; } else { if (v < beta) beta = v; }
        if (alpha >= beta) break;
    }
    return s > 0 ? alpha : beta;
}

/* игра по сети (клавиша O) — как в шашках: "комната" помощника на Mac, порт 7779.
   "CHS wait" — жду соперника (играю белыми), "CHS go" — я чёрные, "CHS m откуда куда" — ход */
static int online, paired, me = 1;
static int mode = 1;                                  /* 0 лёгкий, 1 средний, 2 сложный, 3 онлайн */
static int last_f = -1, last_t = -1;                  /* последний ход — подсветка */
static char nbuf[256];
static int nlen;
static int vis(int p) { return me == 1 ? p : 63 - p; }
static int numat(const char *s, int *i) { int v = 0; while (s[*i] == ' ') (*i)++; while (s[*i] >= '0' && s[*i] <= '9') v = v * 10 + s[(*i)++] - '0'; return v; }
static void new_game(void)
{
    static const signed char back[8] = { 4, 2, 3, 5, 6, 3, 2, 4 };
    for (int p = 0; p < 64; p++) b[p] = 0;
    for (int x = 0; x < 8; x++) { b[x] = -back[x]; b[8 + x] = -1; b[48 + x] = 1; b[56 + x] = back[x]; }
    picked = -1; over = 0; whose = 1; cur = 52; msg = "Your move"; last_f = last_t = -1;
}

/* Фигуры 11x11: '#' — тело, '+' — линия на теле, вокруг рисуется обводка */
static const char *const shape[7][11] = {
    { 0 },
    { "           ", "    ###    ", "   #####   ", "   #####   ", "    ###    ", "   #####   ",      /* пешка */
      "    ###    ", "    ###    ", "  #######  ", " ######### ", " ######### " },
    { "           ", "    # #    ", "   #####   ", "  ##+####  ", " ########  ", " ##  ####  ",      /* конь */
      "    #####  ", "   ######  ", "  #######  ", " ######### ", " ######### " },
    { "     #     ", "    ###    ", "   ###+#   ", "   ##+##   ", "   #####   ", "    ###    ",      /* слон */
      "   +++++   ", "    ###    ", "   #####   ", " ######### ", " ######### " },
    { "           ", " ## ### ## ", " ######### ", "  +++++++  ", "   #####   ", "   #####   ",      /* ладья */
      "   #####   ", "  +++++++  ", " ######### ", " ######### ", " ######### " },
    { " # # # # # ", " # # # # # ", " ######### ", "  #######  ", "  #######  ", "   #####   ",      /* ферзь */
      "   #####   ", "  +++++++  ", "  #######  ", " ######### ", " ######### " },
    { "     #     ", "    ###    ", "     #     ", " ### # ### ", "###########", "###########",      /* король */
      " ######### ", "  #######  ", "  +++++++  ", " ######### ", " ######### " },
};
static int body(int t, int x, int y) { return x >= 0 && y >= 0 && x < 11 && y < 11 && shape[t][y][x] != ' '; }
static void piece(int px, int py, int c)                               /* фигура c в клетке (px, py) */
{
    int t = absv(c);
    int fill = c > 0 ? 15 : grey(4), line = c > 0 ? grey(9) : grey(15);
    for (int y = -1; y < 12; y++)
        for (int x = -1; x < 12; x++) {
            int col = -1;
            if (body(t, x, y)) col = shape[t][y][x] == '+' ? line : fill;
            else if (body(t, x - 1, y) || body(t, x + 1, y) || body(t, x, y - 1) || body(t, x, y + 1)) col = 0;   /* обводка */
            if (col >= 0) pixel(px + 2 + x, py + 2 + y, col);
        }
}

static void button(int x, int y, const char *t, int on)
{
    fill_rect(x, y, 80, 12, on ? rgb(60, 110, 230) : grey(6));
    int n = 0; while (t[n]) n++;
    draw_text(x + 40 - n * 4, y + 2, t, on ? 15 : grey(18));
}

static void draw(void)
{
    struct move ms[256];
    int n = (whose == me && !over && picked >= 0) ? legal(b, me, ms) : 0;
    fill_rect(0, 0, 304, 128, 8);
    for (int p = 0; p < 64; p++) {
        int sp = vis(p);
        int x = BX + (sp % 8) * CELL, y = BY + (sp / 8) * CELL, dark = (p % 8 + p / 8) % 2;
        int target = 0;
        for (int i = 0; i < n; i++) if (ms[i].from == picked && ms[i].to == p) target = 1;
        int col = dark ? rgb(180, 135, 100) : rgb(255, 255, 204);
        if (p == last_f || p == last_t) col = dark ? rgb(170, 160, 60) : rgb(220, 220, 110);
        if (p == picked) col = rgb(120, 190, 90);
        fill_rect(x, y, CELL, CELL, col);
        if (target) {                                  /* куда можно пойти: точка или рамка (если там фигура) */
            if (b[p]) { fill_rect(x, y, CELL, 2, rgb(60, 150, 60)); fill_rect(x, y + CELL - 2, CELL, 2, rgb(60, 150, 60));
                        fill_rect(x, y, 2, CELL, rgb(60, 150, 60)); fill_rect(x + CELL - 2, y, 2, CELL, rgb(60, 150, 60)); }
            else fill_rect(x + 6, y + 6, 3, 3, rgb(60, 150, 60));
        }
        if (b[p]) piece(x, y, b[p]);
        if (sp == cur && !over) {
            fill_rect(x, y, CELL, 1, 14); fill_rect(x, y + CELL - 1, CELL, 1, 14);
            fill_rect(x, y, 1, CELL, 14); fill_rect(x + CELL - 1, y, 1, CELL, 14);
        }
    }
    draw_text(134, 4, "CHESS", 14);
    draw_text(134, 18, msg, over ? 12 : 10);
    static const char *names[4] = { "Easy", "Medium", "Hard", "Online" };
    for (int i = 0; i < 4; i++) button(134 + (i % 2) * 84, 34 + (i / 2) * 15, names[i], i == mode);
    draw_text(134, 70, online ? (paired ? (me == 1 ? "You play white" : "You play black") : "Waiting...") : "You play white", online ? 11 : 15);
    draw_text(134, 82, online ? "" : "PC plays black", 7);
    draw_text(134, 98, "Click a piece,", 7);
    draw_text(134, 108, "then a square.", 7);
    draw_text(134, 118, "1-4 mode N new Q", 7);
}

static void check_end(void)
{
    struct move ms[256];
    int n = legal(b, whose, ms);
    if (n) { msg = in_check(b, whose) ? (whose == me ? "Check! Your move" : "Check!") : (whose == me ? "Your move" : online ? "Opponent's move" : "Thinking..."); return; }
    over = 1;
    if (in_check(b, whose)) { msg = whose == me ? "Checkmate: you lose" : "Checkmate: you win!"; play(whose == me ? "T160 L8 O3 G E C4" : "T160 L8 O4 C E G > C4"); }
    else msg = "Stalemate: a draw";
}

static void computer(void)
{
    struct move ms[256];
    int n = legal(b, -1, ms);
    if (!n) { check_end(); return; }
    msg = "Thinking..."; draw();
    int best = 0, bv = 1 << 30;
    for (int i = 0; i < n; i++) {
        board nb;
        memcpy(nb, b, 64);
        apply(nb, ms[i]);
        int v;
        if (mode == 0) v = search(nb, 1, 0, -(1 << 30), 1 << 30) * 4 + rnd(600);     /* лёгкий: 1 ход, большие "ошибки" */
        else if (mode == 2) v = search(nb, 1, 3, -(1 << 30), bv / 4 + 1) * 4 + rnd(3); /* сложный: 4 полухода */
        else v = search(nb, 1, 2, -(1 << 30), 1 << 30) * 4 + rnd(3);              /* средний: 3 полухода */
        if (v < bv) { bv = v; best = i; }
    }
    last_f = ms[best].from; last_t = ms[best].to;
    apply(b, ms[best]);
    note(b[ms[best].to] ? 600 : 450, 40);
    whose = 1;
    check_end();
}

static void choose(int p)
{
    if (over || whose != me || (online && !paired)) return;
    struct move ms[256];
    int n = legal(b, me, ms);
    if (picked >= 0)
        for (int i = 0; i < n; i++)
            if (ms[i].from == picked && ms[i].to == p) {
                last_f = ms[i].from; last_t = ms[i].to;
                apply(b, ms[i]);
                note(700, 30);
                picked = -1; whose = -me;
                if (online) {                                  /* ход — сопернику */
                    char t[24]; int k = 0;
                    const char *h = "CHS m ";
                    while (*h) t[k++] = *h++;
                    if (ms[i].from >= 10) t[k++] = '0' + ms[i].from / 10;
                    t[k++] = '0' + ms[i].from % 10; t[k++] = ' ';
                    if (ms[i].to >= 10) t[k++] = '0' + ms[i].to / 10;
                    t[k++] = '0' + ms[i].to % 10; t[k++] = '\n';
                    net_send(t, k);
                    check_end();
                    return;
                }
                check_end();
                draw();
                if (!over) computer();
                return;
            }
    picked = -1;
    if (b[p] * me > 0) for (int i = 0; i < n; i++) if (ms[i].from == p) { picked = p; return; }
}

static void set_mode(int m)                                    /* новая игра в выбранном режиме */
{
    if (m < 0 || m > 3) return;
    if (online) { net_close(); online = 0; paired = 0; }
    me = 1;
    new_game();
    mode = m;
    if (m == 3) {
        if (net_connect("mac", 7779) < 0) { msg = "No helper on the Mac"; mode = 1; }
        else { online = 1; paired = 0; nlen = 0; net_send("CHS wait\n", 9); msg = "Waiting for a player"; }
    } else msg = m == 0 ? "Easy. Your move" : m == 1 ? "Medium. Your move" : "Hard. Your move";
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Chess needs a window: Runix > Games, or in Terminal: win chess\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    draw();
    for (;;) {
        int changed = 0, mx, my;
        while (mouse_click(&mx, &my)) {
            int x = (mx - BX) / CELL, y = (my - BY) / CELL;
            if (mx >= BX && my >= BY && x < 8 && y < 8) { cur = y * 8 + x; choose(vis(cur)); }
            else if (mx >= 134 && mx < 298 && my >= 34 && my < 64) set_mode((mx - 134) / 84 + (my - 34) / 15 * 2);
            changed = 1;
        }
        if (online) {                                          /* что пришло по сети */
            int r = net_recv(nbuf + nlen, (int)sizeof(nbuf) - 1 - nlen);
            if (r < 0) { online = 0; paired = 0; msg = "Connection lost"; changed = 1; }
            else if (r > 0) {
                nlen += r;
                for (int e; ; ) {
                    for (e = 0; e < nlen && nbuf[e] != '\n'; e++) ;
                    if (e >= nlen) break;
                    nbuf[e] = 0;
                    const char *t = nbuf;
                    if (t[0] == 'C' && t[1] == 'H' && t[2] == 'S' && t[3] == ' ') {
                        if (t[4] == 'w' && !paired) { net_send("CHS go\n", 7); new_game(); paired = 1; me = -1; cur = 11; msg = "Opponent's move"; }
                        else if (t[4] == 'g' && !paired) { new_game(); paired = 1; me = 1; msg = "Your move"; }
                        else if (t[4] == 'm' && paired && whose == -me) {
                            int i = 5, f = numat(t, &i), to = numat(t, &i);
                            struct move ms[256];
                            int n = legal(b, -me, ms);
                            for (int j = 0; j < n; j++) if (ms[j].from == f && ms[j].to == to) { last_f = f; last_t = to; apply(b, ms[j]); note(500, 40); break; }
                            whose = me;
                            check_end();
                        }
                    }
                    for (int j = e + 1; j < nlen; j++) nbuf[j - e - 1] = nbuf[j];
                    nlen -= e + 1;
                }
                changed = 1;
            }
        }
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'n' || k == 'N') set_mode(mode);
            if (k == KEY_LEFT && cur % 8 > 0) cur--;
            if (k == KEY_RIGHT && cur % 8 < 7) cur++;
            if (k == KEY_UP && cur >= 8) cur -= 8;
            if (k == KEY_DOWN && cur < 56) cur += 8;
            if (k == ' ' || k == '\n') choose(vis(cur));
            if (k >= '1' && k <= '4') set_mode(k - '1');
            if (k == 'o' || k == 'O') set_mode(3);
            changed = 1;
        }
        if (changed) draw();
        sleep_ms(30);
    }
}
