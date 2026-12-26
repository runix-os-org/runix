/* RUNIX-RIGHTS: net   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* battle — Морской бой против компьютера.
   Слева твоё поле, справа поле компьютера (его корабли не видны).
   Стрелки — прицел, Enter или пробел — выстрел (или щелчок мышью
   по клетке справа). Попал — стреляешь ещё раз.
   Флот: 4, 3, 3, 2, 2, 2, 1, 1, 1, 1. N — новая игра, Q — выход.
   По сети (два компьютера Runix): H — ждать соперника (порт 7778),
   J — подключиться к нему по адресу. Первым стреляет тот, кто ждал.
   По сети ходят строки: "S x y" — выстрел, "R x y r" — ответ
   (1 мимо, 2 попал, 3 потопил, 4 потопил последний — победа). */
#include "app.h"
RUNIX_WINDOW_APP;

#define N 10
#define C 10                    /* клетка, точек */
#define LX 14                   /* где поля */
#define RX 172
#define TY 14

enum { EMPTY, SHIP, MISS, HIT, SUNK };
static int me[N][N], pc[N][N];
static int cur_x, cur_y, over, my_turn, my_left, pc_left;
static int hunt_x = -1, hunt_y = -1;    /* компьютер добивает раненый корабль */
static const char *msg = "";
#define NET_PORT 7778
static int net, waiting_reply, menu = 1, typing_addr, na;   /* net: 1 — игра по сети */
static char addr[40], rx[128];
static int nrx;

static int can_place(int b[N][N], int x, int y, int len, int horiz)
{
    for (int i = 0; i < len; i++) {
        int cx = x + (horiz ? i : 0), cy = y + (horiz ? 0 : i);
        if (cx >= N || cy >= N) return 0;
        for (int dy = -1; dy <= 1; dy++)            /* корабли не касаются даже углами */
            for (int dx = -1; dx <= 1; dx++) {
                int ax = cx + dx, ay = cy + dy;
                if (ax >= 0 && ay >= 0 && ax < N && ay < N && b[ay][ax] == SHIP) return 0;
            }
    }
    return 1;
}

static void place_fleet(int b[N][N])
{
    static const int fleet[10] = { 4, 3, 3, 2, 2, 2, 1, 1, 1, 1 };
    for (;;) {
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) b[y][x] = EMPTY;
        int ok = 1;
        for (int s = 0; s < 10 && ok; s++) {
            int tries = 0;
            for (;;) {
                int h = rnd(2), x = rnd(N), y = rnd(N);
                if (can_place(b, x, y, fleet[s], h)) {
                    for (int i = 0; i < fleet[s]; i++) b[y + (h ? 0 : i)][x + (h ? i : 0)] = SHIP;
                    break;
                }
                if (++tries > 500) { ok = 0; break; }
            }
        }
        if (ok) return;
    }
}

/* Корабль, где клетка (x, y), потоплен целиком? Тогда отметить SUNK */
static int check_sunk(int b[N][N], int x, int y)
{
    int xs[4], ys[4], n = 0;
    int stack_x[8], stack_y[8], sp = 0;
    static int seen[N][N];
    for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) seen[i][j] = 0;
    stack_x[sp] = x; stack_y[sp++] = y; seen[y][x] = 1;
    while (sp) {
        sp--;
        int cx = stack_x[sp], cy = stack_y[sp];
        if (b[cy][cx] == SHIP) return 0;            /* живая палуба */
        if (n < 4) { xs[n] = cx; ys[n] = cy; n++; }
        static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) {
            int ax = cx + d[k][0], ay = cy + d[k][1];
            if (ax < 0 || ay < 0 || ax >= N || ay >= N || seen[ay][ax]) continue;
            if (b[ay][ax] == SHIP || b[ay][ax] == HIT) { seen[ay][ax] = 1; if (sp < 8) { stack_x[sp] = ax; stack_y[sp++] = ay; } }
        }
    }
    for (int i = 0; i < n; i++) {                   /* потоплен: и вокруг — промахи (там пусто) */
        b[ys[i]][xs[i]] = SUNK;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int ax = xs[i] + dx, ay = ys[i] + dy;
                if (ax >= 0 && ay >= 0 && ax < N && ay < N && b[ay][ax] == EMPTY) b[ay][ax] = MISS;
            }
    }
    return 1;
}

/* Выстрел по полю b. 0 — сюда уже стреляли, 1 — мимо, 2 — попал, 3 — потопил */
static int shoot(int b[N][N], int x, int y)
{
    if (b[y][x] == MISS || b[y][x] == HIT || b[y][x] == SUNK) return 0;
    if (b[y][x] == EMPTY) { b[y][x] = MISS; return 1; }
    b[y][x] = HIT;
    return check_sunk(b, x, y) ? 3 : 2;
}

static void new_game(void)
{
    place_fleet(me);
    place_fleet(pc);
    my_left = pc_left = 20;
    cur_x = cur_y = 0;
    over = 0; my_turn = 1;
    hunt_x = -1;
    msg = "Your turn: arrows + Enter, or click";
    if (net) {                                      /* по сети чужой флот неизвестен: поле — пустое */
        for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) pc[y][x] = EMPTY;
        waiting_reply = 0;
    }
}

static void cell(int ox, int x, int y, int v, int show_ships)
{
    int px = ox + x * C, py = TY + y * C;
    int col = 1;                                    /* море */
    if (v == SHIP && show_ships) col = 7;
    if (v == HIT) col = 12;
    if (v == SUNK) col = 4;
    fill_rect(px, py, C - 1, C - 1, col);
    if (v == MISS) fill_rect(px + 3, py + 3, 3, 3, 9);
    if (v == HIT || v == SUNK) { fill_rect(px + 2, py + 4, 5, 1, 14); fill_rect(px + 4, py + 2, 1, 5, 14); }
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 0);
    draw_text(LX, 3, "You", 10);
    draw_text(RX, 3, net ? "Friend" : "Computer", 12);
    if (menu) {                                     /* начало: с кем играть */
        fill_rect(0, 0, 304, 128, 1);
        draw_text(60, 10, "BATTLESHIP", 14);
        draw_text(30, 34, "C - play with the computer", 15);
        draw_text(30, 48, "H - network: wait for a friend", 15);
        draw_text(30, 62, "J - network: join a friend", 15);
        if (typing_addr) { draw_text(30, 82, "Address:", 11); fill_rect(100, 80, 190, 12, 0); draw_text(102, 82, addr, 15); }
        draw_text(30, 104, msg, 12);
        return;
    }
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            cell(LX, x, y, me[y][x], 1);
            cell(RX, x, y, pc[y][x], over);
        }
    if (!over) {                                    /* прицел */
        int px = RX + cur_x * C - 1, py = TY + cur_y * C - 1;
        fill_rect(px, py, C + 1, 1, 15); fill_rect(px, py + C, C + 1, 1, 15);
        fill_rect(px, py, 1, C + 1, 15); fill_rect(px + C, py, 1, C + 1, 15);
    }
    draw_text(LX + 104, 30, "vs", 8);
    fill_rect(0, 116, 304, 12, 8);
    draw_text(4, 118, msg, 15);
}

static void pc_turn(void)
{
    for (;;) {
        int x = 0, y = 0, tries = 0;
        if (hunt_x >= 0) {                          /* добиваем: соседние клетки раненого */
            static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            int found = 0;
            for (int pass = 0; pass < 2 && !found; pass++)
                for (int yy = 0; yy < N && !found; yy++)
                    for (int xx = 0; xx < N && !found; xx++) {
                        if (me[yy][xx] != HIT) continue;
                        for (int k = rnd(4), j = 0; j < 4; j++, k = (k + 1) % 4) {
                            int ax = xx + d[k][0], ay = yy + d[k][1];
                            if (ax >= 0 && ay >= 0 && ax < N && ay < N && (me[ay][ax] == EMPTY || me[ay][ax] == SHIP)) { x = ax; y = ay; found = 1; break; }
                        }
                    }
            if (!found) hunt_x = -1;
            else goto fire;
        }
        do { x = rnd(N); y = rnd(N); } while ((me[y][x] == MISS || me[y][x] == HIT || me[y][x] == SUNK) && ++tries < 500);
fire:
        sleep_ms(250);
        int r = shoot(me, x, y);
        if (r == 1) { note(200, 60); msg = "Computer missed. Your turn"; my_turn = 1; return; }
        if (r >= 2) {
            my_left--;
            note(r == 3 ? 150 : 300, 120);
            hunt_x = r == 2 ? x : -1; hunt_y = y;
            if (my_left == 0) { over = 1; msg = "Computer won. N - new game"; play("T120 L8 E D C"); return; }
            msg = r == 3 ? "Computer sank your ship!" : "Computer hit your ship!";
            draw();
        }
    }
}

/* ---------- игра по сети ---------- */
static void send_line(char c, int x, int y, int r)
{
    char b[12];
    int n = 0;
    b[n++] = c; b[n++] = ' '; b[n++] = '0' + x; b[n++] = ' '; b[n++] = '0' + y;
    if (r >= 0) { b[n++] = ' '; b[n++] = '0' + r; }
    b[n++] = '\n';
    net_send(b, n);
}

static void net_line(const char *l)                 /* пришла строка от соперника */
{
    int x = l[2] - '0', y = l[4] - '0';
    if (x < 0 || x >= N || y < 0 || y >= N) return;
    if (l[0] == 'S') {                              /* по мне выстрелили */
        int r = shoot(me, x, y);
        if (r == 0) r = 1;
        if (r >= 2) { my_left--; note(r == 3 ? 150 : 300, 120); if (!my_left) r = 4; }
        send_line('R', x, y, r);
        if (r == 4) { over = 1; msg = "Your friend won. N - new game"; play("T120 L8 E D C"); }
        else if (r == 1) { my_turn = 1; msg = "Friend missed. Your turn"; note(200, 60); }
        else msg = r == 3 ? "Friend sank your ship!" : "Friend hit your ship!";
    } else if (l[0] == 'R' && waiting_reply) {      /* ответ на мой выстрел */
        int r = l[6] - '0';
        waiting_reply = 0;
        if (r == 1) { pc[y][x] = MISS; note(250, 40); msg = "Miss. Friend's turn..."; my_turn = 0; return; }
        pc[y][x] = HIT;
        if (r >= 3) check_sunk(pc, x, y);           /* на моём "виде" — потопленный корабль */
        note(r >= 3 ? 900 : 700, 80);
        msg = r >= 3 ? "Sunk! Shoot again" : "Hit! Shoot again";
        if (r == 4) { over = 1; msg = "YOU WON! N - new game"; play("T180 L8 C E G >C"); }
    }
}

static void net_poll(void)
{
    int n = net_recv(rx + nrx, (int)sizeof(rx) - 1 - nrx);
    if (n < 0) { net = 0; over = 1; msg = "The connection is closed"; return; }
    nrx += n;
    for (;;) {
        int e = -1;
        for (int i = 0; i < nrx; i++) if (rx[i] == '\n') { e = i; break; }
        if (e < 0) break;
        rx[e] = 0;
        net_line(rx);
        for (int i = e + 1; i < nrx; i++) rx[i - e - 1] = rx[i];
        nrx -= e + 1;
    }
}

static void fire_at(int x, int y)
{
    if (over || !my_turn || waiting_reply) return;
    if (net) {
        if (pc[y][x] != EMPTY) { msg = "You already shot there"; return; }
        send_line('S', x, y, -1);
        waiting_reply = 1;
        msg = "...";
        return;
    }
    int r = shoot(pc, x, y);
    if (r == 0) { msg = "You already shot there"; return; }
    if (r == 1) { note(250, 40); msg = "Miss. Computer's turn..."; my_turn = 0; draw(); pc_turn(); return; }
    pc_left--;
    note(r == 3 ? 900 : 700, 80);
    msg = r == 3 ? "Sunk! Shoot again" : "Hit! Shoot again";
    if (pc_left == 0) { over = 1; msg = "YOU WON! N - new game"; play("T180 L8 C E G >C"); }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Battleship needs a window: Runix > Games, or in Terminal: win battle\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    msg = "";
    draw();
    int hosting = 0;
    for (;;) {
        int changed = 0;
        while (menu && key_ready()) {               /* начальное меню */
            int k = getkey();
            changed = 1;
            if (typing_addr) {
                if (k == KEY_ESC) typing_addr = 0;
                else if (k == '\b') { if (na) addr[--na] = 0; }
                else if (k == '\n' && na) {
                    msg = "Connecting...";
                    draw();
                    if (net_connect(addr, NET_PORT)) { net = 1; menu = 0; new_game(); my_turn = 0; msg = "Connected! Friend shoots first..."; }
                    else { msg = "No answer at this address"; typing_addr = 0; }
                }
                else if (k > ' ' && k < 127 && na < 38) { addr[na++] = k; addr[na] = 0; }
                continue;
            }
            if (k == 'q' || k == 'Q' || k == KEY_ESC) { net_close(); return 0; }
            if (k == 'c' || k == 'C') { menu = 0; net = 0; new_game(); }
            if (k == 'h' || k == 'H') { hosting = 1; msg = "Waiting for a friend on port 7778..."; }
            if (k == 'j' || k == 'J') { typing_addr = 1; na = 0; addr[0] = 0; msg = "Friend's address (or mac), Enter"; }
        }
        if (menu && hosting && net_listen(NET_PORT, 300)) {
            hosting = 0; net = 1; menu = 0; new_game(); my_turn = 1;
            msg = "Friend connected! Your turn";
            play("T200 L16 C E G");
            changed = 1;
        }
        if (menu) { if (changed) draw(); sleep_ms(20); continue; }
        if (net) { int was_turn = my_turn, wr = waiting_reply; const char *m = msg; net_poll(); if (my_turn != was_turn || wr != waiting_reply || m != msg) changed = 1; }
        while (key_ready()) {
            int k = getkey();
            changed = 1;
            if (k == 'q' || k == 'Q' || k == KEY_ESC) { net_close(); return 0; }
            if (k == 'n' || k == 'N') new_game();
            if (k == KEY_LEFT && cur_x > 0) cur_x--;
            if (k == KEY_RIGHT && cur_x < N - 1) cur_x++;
            if (k == KEY_UP && cur_y > 0) cur_y--;
            if (k == KEY_DOWN && cur_y < N - 1) cur_y++;
            if (k == '\n' || k == ' ') fire_at(cur_x, cur_y);
        }
        int mx, my;
        if (mouse_click(&mx, &my) == 1 && mx >= RX && mx < RX + N * C && my >= TY && my < TY + N * C) {
            cur_x = (mx - RX) / C; cur_y = (my - TY) / C;
            fire_at(cur_x, cur_y);
            changed = 1;
        }
        if (changed) draw();
        sleep_ms(20);
    }
}
