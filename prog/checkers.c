/* RUNIX-RIGHTS: net   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* checkers — шашки против компьютера (в окне RuniDesk).
   Ты играешь белыми (снизу), компьютер — красными.
   Правила (английские шашки): ходят по диагонали на одну клетку
   вперёд; бить обязательно — перепрыгнуть шашку соперника, можно
   несколько подряд; дошедшая до края становится дамкой (K) и
   ходит также назад.
   Мышь: щёлкни свою шашку, потом клетку, куда пойти.
   Клавиши: стрелки и пробел — то же самое, N — новая игра, Q — выход.

   Компьютер думает "минимаксом": перебирает свои ходы, на каждый —
   твои ответы, и так на 5 ходов вперёд, и выбирает ход, после
   которого даже при лучшей твоей игре у него останется больше шашек. */
#include "app.h"
RUNIX_WINDOW_APP;

void *memcpy(void *d, const void *s, unsigned n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned n) { char *a = d; while (n--) *a++ = c; return d; }

#define CELL 15
#define BX 4
#define BY 4

typedef signed char board[64];          /* 0 пусто, 1 белая, 2 белая дамка, -1 красная, -2 красная дамка */
struct move { signed char from, to, ncap, cap[12]; };

static board b;
static int cur = 60, picked = -1, over, thinking;
static const char *msg = "Your move";
/* игра по сети (клавиша O): через "комнату" помощника на Mac (порт 7779 — каждая строка от одного
   уходит всем остальным). Кто нажал O первым, ждёт ("CHK wait") и ходит первым (белые);
   второй отвечает "CHK go" и играет чёрными — его доска перевёрнута. Ход: "CHK m откуда куда". */
static int online, paired, me = 1, myturn = 1;
static char nbuf[256];
static int nlen;
static int vis(int p) { return me == 1 ? p : 63 - p; }      /* клетка доски <-> клетка на экране */
static void net_line(const char *t, int n) { net_send(t, n); }
static int numat(const char *s, int *i) { int v = 0; while (s[*i] == ' ') (*i)++; while (s[*i] >= '0' && s[*i] <= '9') v = v * 10 + s[(*i)++] - '0'; return v; }

static int side(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

/* Продолжения взятия шашкой с клетки pos (рекурсия: несколько подряд) */
static int jumps(board bd, int pos, int piece, struct move *cur_m, struct move *out, int n, int max)
{
    int found = 0, x = pos % 8, y = pos / 8;
    for (int d = 0; d < 4; d++) {
        int dx = d & 1 ? 1 : -1, dy = d & 2 ? 1 : -1;
        if (piece == 1 && dy > 0) continue;             /* простая белая — только вверх */
        if (piece == -1 && dy < 0) continue;
        int mx = x + dx, my = y + dy, tx = x + 2 * dx, ty = y + 2 * dy;
        if (tx < 0 || ty < 0 || tx > 7 || ty > 7) continue;
        int mid = my * 8 + mx, to = ty * 8 + tx;
        if (side(bd[mid]) != -side(piece) || bd[to] != 0) continue;
        if (cur_m->ncap >= 12) continue;
        found = 1;
        signed char saved = bd[mid];
        bd[mid] = 0; bd[pos] = 0; bd[to] = piece;
        struct move m = *cur_m;
        m.cap[m.ncap++] = mid; m.to = to;
        int crowned = (piece == 1 && ty == 0) || (piece == -1 && ty == 7);
        int before = n;
        if (!crowned) n = jumps(bd, to, piece, &m, out, n, max);
        if (n == before && n < max) out[n++] = m;       /* дальше бить нечего — ход закончен */
        bd[mid] = saved; bd[pos] = piece; bd[to] = 0;
    }
    (void)found;
    return n;
}

/* Все ходы стороны s. Если есть взятия — только они (бить обязательно) */
static int gen(board bd, int s, struct move *out, int max)
{
    int n = 0;
    for (int p = 0; p < 64; p++) {
        if (side(bd[p]) != s) continue;
        struct move m; m.from = p; m.to = p; m.ncap = 0;
        n = jumps(bd, p, bd[p], &m, out, n, max);
    }
    if (n) return n;
    for (int p = 0; p < 64; p++) {
        if (side(bd[p]) != s) continue;
        int x = p % 8, y = p / 8;
        for (int d = 0; d < 4; d++) {
            int dx = d & 1 ? 1 : -1, dy = d & 2 ? 1 : -1;
            if (bd[p] == 1 && dy > 0) continue;
            if (bd[p] == -1 && dy < 0) continue;
            int tx = x + dx, ty = y + dy;
            if (tx < 0 || ty < 0 || tx > 7 || ty > 7 || bd[ty * 8 + tx]) continue;
            if (n < max) { out[n].from = p; out[n].to = ty * 8 + tx; out[n].ncap = 0; n++; }
        }
    }
    return n;
}

static void apply(board bd, const struct move *m)
{
    int piece = bd[m->from];
    bd[m->from] = 0;
    for (int i = 0; i < m->ncap; i++) bd[m->cap[i]] = 0;
    if (piece == 1 && m->to / 8 == 0) piece = 2;        /* в дамки */
    if (piece == -1 && m->to / 8 == 7) piece = -2;
    bd[m->to] = piece;
}

/* Оценка для красных: шашка 10, дамка 16, чуть-чуть за продвижение */
static int score(board bd)
{
    int v = 0;
    for (int p = 0; p < 64; p++) {
        int c = bd[p];
        if (c == -1) v += 10 + p / 8 / 2;
        if (c == -2) v += 16;
        if (c == 1) v -= 10 + (7 - p / 8) / 2;
        if (c == 2) v -= 16;
    }
    return v;
}

static int search(board bd, int s, int depth, int alpha, int beta)
{
    struct move ms[40];
    int n = gen(bd, s, ms, 40);
    if (!n) return s == -1 ? -1000 - depth : 1000 + depth;     /* ходов нет — проиграл */
    if (depth == 0) return score(bd);
    for (int i = 0; i < n; i++) {
        board nb;
        memcpy(nb, bd, 64);
        apply(nb, &ms[i]);
        int v = search(nb, -s, depth - 1, alpha, beta);
        if (s == -1) { if (v > alpha) alpha = v; }              /* красные хотят больше */
        else { if (v < beta) beta = v; }                         /* белые — меньше */
        if (alpha >= beta) break;                                /* дальше смотреть незачем */
    }
    return s == -1 ? alpha : beta;
}

static void new_game(void)
{
    for (int p = 0; p < 64; p++) {
        int dark = (p % 8 + p / 8) % 2;
        b[p] = !dark ? 0 : p / 8 < 3 ? -1 : p / 8 > 4 ? 1 : 0;
    }
    picked = -1; over = 0; cur = 5 * 8 + 0; msg = "Your move";
    if ((cur % 8 + cur / 8) % 2 == 0) cur++;
}

static void draw(void)
{
    struct move ms[40];
    int n = (!over && !thinking && (!online || myturn)) ? gen(b, me, ms, 40) : 0;
    fill_rect(0, 0, 304, 128, 8);
    for (int p = 0; p < 64; p++) {
        int sp = vis(p);                                         /* где эта клетка на экране */
        int x = BX + (sp % 8) * CELL, y = BY + (sp / 8) * CELL, dark = (p % 8 + p / 8) % 2;
        int c = dark ? 6 : 7, target = 0;
        for (int i = 0; i < n; i++) if (ms[i].from == picked && ms[i].to == p) target = 1;
        fill_rect(x, y, CELL, CELL, target ? 2 : p == picked ? 3 : c);
        if (b[p]) {
            int col = b[p] > 0 ? 15 : 12;
            for (int j = -5; j <= 5; j++) {                      /* круглая шашка */
                int w = j < -3 || j > 3 ? 3 : j < -1 || j > 1 ? 5 : 6;
                if (j == -5 || j == 5) w = 2;
                fill_rect(x + 7 - w, y + 7 + j, 2 * w + 1, 1, col);
            }
            if (b[p] == 2 || b[p] == -2) draw_text(x + 4, y + 4, "K", 0);
        }
        if (sp == cur && !over) {                                /* рамка-указатель */
            fill_rect(x, y, CELL, 1, 14); fill_rect(x, y + CELL - 1, CELL, 1, 14);
            fill_rect(x, y, 1, CELL, 14); fill_rect(x + CELL - 1, y, 1, CELL, 14);
        }
    }
    int w = 0, r = 0;
    for (int p = 0; p < 64; p++) { if (b[p] > 0) w++; if (b[p] < 0) r++; }
    char s[20] = "You:    ";
    s[5] = '0' + w / 10; s[6] = '0' + w % 10; s[7] = 0;
    draw_text(134, 8, "CHECKERS", 14);
    draw_text(134, 26, s, 15);
    s[0] = 'P'; s[1] = 'C'; s[2] = ':'; s[3] = ' '; s[4] = ' '; s[5] = '0' + r / 10; s[6] = '0' + r % 10;
    draw_text(134, 38, s, 12);
    draw_text(134, 58, msg, over ? 14 : 10);
    draw_text(134, 86, online ? (paired ? (me == 1 ? "Online: white" : "Online: red") : "Online: waiting...") : "Click a piece,", online ? 11 : 7);
    draw_text(134, 96, online ? "" : "then a square.", 7);
    draw_text(134, 112, "N new O online Q", 7);
}

static void computer(void)
{
    struct move ms[40];
    int n = gen(b, -1, ms, 40);
    if (!n) { over = 1; msg = "You win!"; play("T160 L8 O4 C E G > C4"); return; }
    thinking = 1; msg = "Thinking..."; draw();
    int best = 0, bv = -100000;
    for (int i = 0; i < n; i++) {
        board nb;
        memcpy(nb, b, 64);
        apply(nb, &ms[i]);
        int v = search(nb, 1, 4, -100000, 100000) * 8 + rnd(4);      /* чуть случайности среди равных */
        if (v > bv) { bv = v; best = i; }
    }
    apply(b, &ms[best]);
    note(ms[best].ncap ? 300 : 500, 60);
    thinking = 0;
    struct move mine[40];
    if (!gen(b, 1, mine, 40)) { over = 1; msg = "Computer wins"; play("T160 L8 O3 G E C4"); }
    else msg = "Your move";
}

/* Игрок выбрал клетку p */
static void after_opponent(void)                             /* ход соперника сделан — есть ли ходы у нас */
{
    struct move mine[40];
    if (!gen(b, me, mine, 40)) { over = 1; msg = "You lose"; play("T160 L8 O3 G E C4"); }
    else msg = "Your move";
}
static void choose(int p)
{
    if (over || (online && (!paired || !myturn))) return;
    struct move ms[40];
    int n = gen(b, me, ms, 40);
    if (picked >= 0) {
        for (int i = 0; i < n; i++)
            if (ms[i].from == picked && ms[i].to == p) {
                apply(b, &ms[i]);
                note(ms[i].ncap ? 900 : 700, 50);
                picked = -1;
                if (online) {                                    /* отправить ход сопернику */
                    char t[32]; int k = 0;
                    const char *h = "CHK m ";
                    while (*h) t[k++] = *h++;
                    if (ms[i].from >= 10) t[k++] = '0' + ms[i].from / 10; t[k++] = '0' + ms[i].from % 10; t[k++] = ' ';
                    if (ms[i].to >= 10) t[k++] = '0' + ms[i].to / 10; t[k++] = '0' + ms[i].to % 10; t[k++] = '\n';
                    net_line(t, k);
                    myturn = 0;
                    struct move th[40];
                    if (!gen(b, -me, th, 40)) { over = 1; msg = "You win!"; play("T160 L8 O4 C E G > C4"); }
                    else msg = "Opponent's move";
                    return;
                }
                draw();
                computer();
                return;
            }
    }
    picked = -1;
    if (side(b[p]) == me) {
        int can = 0;
        for (int i = 0; i < n; i++) if (ms[i].from == p) can = 1;
        if (can) picked = p;
        else msg = n && ms[0].ncap ? "You must capture!" : "No moves here";
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Checkers needs a window: in RuniDesk open Runix > Games,\nor type in Terminal:  win checkers\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    draw();
    for (;;) {
        int changed = 0, mx, my;
        while (mouse_click(&mx, &my)) {
            int x = (mx - BX) / CELL, y = (my - BY) / CELL;
            if (mx >= BX && my >= BY && x < 8 && y < 8) { cur = y * 8 + x; choose(vis(cur)); }
            changed = 1;
        }
        if (online) {                                    /* что пришло по сети */
            int r = net_recv(nbuf + nlen, (int)sizeof(nbuf) - 1 - nlen);
            if (r < 0) { online = 0; paired = 0; msg = "Connection lost"; changed = 1; }
            else if (r > 0) {
                nlen += r;
                for (int e; ; ) {
                    for (e = 0; e < nlen && nbuf[e] != '\n'; e++) ;
                    if (e >= nlen) break;
                    nbuf[e] = 0;
                    const char *t = nbuf;
                    if (t[0] == 'C' && t[1] == 'H' && t[2] == 'K' && t[3] == ' ') {
                        if (t[4] == 'w' && !paired) { net_line("CHK go\n", 7); paired = 1; me = -1; myturn = 0; new_game(); msg = "Opponent's move"; }
                        else if (t[4] == 'g' && !paired) { paired = 1; me = 1; myturn = 1; new_game(); msg = "Your move"; }
                        else if (t[4] == 'm' && paired && !myturn) {
                            int i = 5, f = numat(t, &i), to = numat(t, &i);
                            struct move ms[40];
                            int n = gen(b, -me, ms, 40);
                            for (int j = 0; j < n; j++) if (ms[j].from == f && ms[j].to == to) { apply(b, &ms[j]); note(500, 60); break; }
                            myturn = 1;
                            after_opponent();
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
            if (k == 'n' || k == 'N') new_game();
            if (k == KEY_LEFT && cur % 8 > 0) cur--;
            if (k == KEY_RIGHT && cur % 8 < 7) cur++;
            if (k == KEY_UP && cur >= 8) cur -= 8;
            if (k == KEY_DOWN && cur < 56) cur += 8;
            if (k == ' ' || k == '\n') choose(vis(cur));
            if ((k == 'o' || k == 'O') && !online) {     /* игра по сети */
                if (net_connect("mac", 7779) < 0) msg = "No helper on the Mac (repo.sh)";
                else { online = 1; paired = 0; nlen = 0; new_game(); net_line("CHK wait\n", 9); msg = "Waiting for a player"; }
            }
            changed = 1;
        }
        if (changed) draw();
        sleep_ms(30);
    }
}
