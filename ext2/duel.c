/* ============================================================
   duel.c — (4.1) "Дуэль": танковый бой вдвоём по сети (модуль ext2).

   Компьютеры Runix в одной сети (дома, в классе) видят друг друга:
   пока окно открыто, раз в секунду в сеть летит "D1H ИМЯ СВОБОДЕН"
   (UDP 8770, всем). Щёлкнул по соседу — приглашение; он нажал
   Enter — бой. Пригласивший — "хозяин": он считает весь бой (танки,
   снаряды, попадания) 25 раз в секунду и шлёт гостю картинку боя;
   гость шлёт только свои клавиши. Нет соседа — бой с Руни (компьютер).

   Стрелки или WASD — ехать, пробел — стрелять. До 5 попаданий.
   ============================================================ */
#include "js.h"

#ifndef JS_HOST
#define PORT 8770
#define FW 320
#define FH 200
#define TS 10                                  /* клетка поля */
#define TK 12                                  /* танк 12x12 */
#define WIN 5
#define HZ 25

static const char *const MAP[20] = {
    "################################",
    "#..............................#",
    "#..............................#",
    "#....####............####......#",
    "#..............##..............#",
    "#..............##..............#",
    "#.......#..............#.......#",
    "#.......#....######....#.......#",
    "#.......#..............#.......#",
    "#..............................#",
    "#..............................#",
    "#.......#..............#.......#",
    "#.......#....######....#.......#",
    "#.......#..............#.......#",
    "#..............##..............#",
    "#..............##..............#",
    "#......####............####....#",
    "#..............................#",
    "#..............................#",
    "################################" };

struct tank { int x, y, dir, dead, safe, score, cool; };
struct shot { int on, x, y, dir; };
static struct tank tk[2];
static struct shot sh[2];
static int mode;                               /* 0 лобби, 1 бой хозяином, 2 бой гостем, 3 бой с Руни */
static int over, winner, me;                   /* me — мой танк (0 хозяин, 1 гость) */
static u32 peer_ip, last_rx, t0, ticks_done, last_hello, inv_from, inv_at, inv_to;
static int in_bits;                            /* клавиши гостя (у хозяина) */
static char peer_name[32], status[120];
static int win_w = 560, win_h = 380, opened;
#define MAXP 10
static struct { u32 ip, seen; int busy; char name[32]; } P[MAXP];
static int np;
static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };   /* вверх, вправо, вниз, влево */

static int wall(int x, int y) { if (x < 0 || y < 0 || x >= FW || y >= FH) return 1; return MAP[y / TS][x / TS] == '#'; }
static int box_free(int x, int y, int w, int h) { return !wall(x, y) && !wall(x + w - 1, y) && !wall(x, y + h - 1) && !wall(x + w - 1, y + h - 1) && !wall(x + w / 2, y) && !wall(x + w / 2, y + h - 1) && !wall(x, y + h / 2) && !wall(x + w - 1, y + h / 2); }
static void spawn(int i) { tk[i].x = i ? FW - 30 - TK : 30; tk[i].y = i ? 30 : FH - 30 - TK; tk[i].dir = i ? 2 : 0; tk[i].dead = 0; tk[i].safe = HZ; tk[i].cool = 0; }
static void new_game(void) { memset(tk, 0, sizeof tk); memset(sh, 0, sizeof sh); spawn(0); spawn(1); over = 0; winner = -1; t0 = timer_ticks(); ticks_done = 0; }

/* bits: 1 вверх, 2 вправо, 4 вниз, 8 влево, 16 огонь */
static void step_tank(int i, int bits)
{
    struct tank *t = &tk[i];
    if (t->dead) { if (--t->dead == 0) spawn(i); return; }
    if (t->safe) t->safe--;
    if (t->cool) t->cool--;
    int d = -1;
    for (int k = 0; k < 4; k++) if (bits & (1 << k)) { d = k; break; }
    if (d >= 0) {
        t->dir = d;
        for (int s = 0; s < 3; s++) {
            int nx = t->x + DX[d], ny = t->y + DY[d];
            struct tank *o = &tk[!i];
            int hit = !o->dead && nx < o->x + TK && nx + TK > o->x && ny < o->y + TK && ny + TK > o->y;
            if (!box_free(nx, ny, TK, TK) || hit) break;
            t->x = nx; t->y = ny;
        }
    }
    if ((bits & 16) && !sh[i].on && !t->cool) {
        sh[i].on = 1; sh[i].dir = t->dir; t->cool = 8;
        sh[i].x = t->x + TK / 2 + DX[t->dir] * (TK / 2 + 1); sh[i].y = t->y + TK / 2 + DY[t->dir] * (TK / 2 + 1);
    }
}
static void step_shot(int i)
{
    struct shot *s = &sh[i];
    if (!s->on) return;
    for (int k = 0; k < 8 && s->on; k++) {
        s->x += DX[s->dir]; s->y += DY[s->dir];
        if (wall(s->x, s->y)) { s->on = 0; break; }
        struct tank *o = &tk[!i];
        if (!o->dead && s->x >= o->x && s->x < o->x + TK && s->y >= o->y && s->y < o->y + TK) {
            s->on = 0;
            if (o->safe) break;
            o->dead = HZ; tk[i].score++;
            if (tk[i].score >= WIN) { over = 1; winner = i; }
        }
        if (sh[!i].on && sh[!i].x / 3 == s->x / 3 && sh[!i].y / 3 == s->y / 3) { s->on = 0; sh[!i].on = 0; }   /* снаряды столкнулись */
    }
}
static int bot_bits(void)                       /* Руни: подъехать на одну линию и стрелять */
{
    static int wander, wdir;
    struct tank *b = &tk[1], *p = &tk[0];
    if (b->dead || p->dead) return 0;
    int dx = (p->x + TK / 2) - (b->x + TK / 2), dy = (p->y + TK / 2) - (b->y + TK / 2), bits = 0;
    if (wander > 0) { wander--; return 1 << wdir; }
    if (dx > -6 && dx < 6) { bits = dy < 0 ? 1 : 4; if (b->dir == (dy < 0 ? 0 : 2)) bits |= 16; }
    else if (dy > -6 && dy < 6) { bits = dx < 0 ? 8 : 2; if (b->dir == (dx < 0 ? 3 : 1)) bits |= 16; }
    else bits = (dx < 0 ? -dx : dx) < (dy < 0 ? -dy : dy) ? (dx < 0 ? 8 : 2) : (dy < 0 ? 1 : 4);
    int d = bits & 1 ? 0 : bits & 2 ? 1 : bits & 4 ? 2 : 3;
    if (!box_free(b->x + DX[d] * 3, b->y + DY[d] * 3, TK, TK)) { wander = 10 + (int)(timer_ticks() % 15); wdir = (d + 1 + (int)(timer_ticks() % 2) * 2) % 4; }
    if ((timer_ticks() & 7) == 0) bits |= 16;
    return bits;
}
static int my_bits(void)
{
    int b = 0;
    if (kbd_held[128 + 0x48] || kbd_held[0x11]) b |= 1;
    if (kbd_held[128 + 0x4D] || kbd_held[0x20]) b |= 2;
    if (kbd_held[128 + 0x50] || kbd_held[0x1F]) b |= 4;
    if (kbd_held[128 + 0x4B] || kbd_held[0x1E]) b |= 8;
    if (kbd_held[0x39] || kbd_held[0x1D]) b |= 16;
    return b;
}

/* ---------- сеть ---------- */
static void send_str(u32 ip, const char *s) { net_app_send(ip, PORT, s, strlen(s)); }
static void send_state(void)
{
    u8 b[64]; int n = 0;
    memcpy(b, "D1S", 3); n = 3;
    for (int i = 0; i < 2; i++) {
        b[n++] = tk[i].x; b[n++] = tk[i].x >> 8; b[n++] = tk[i].y; b[n++] = tk[i].dir; b[n++] = tk[i].dead; b[n++] = tk[i].safe; b[n++] = tk[i].score;
        b[n++] = sh[i].on; b[n++] = sh[i].x; b[n++] = sh[i].x >> 8; b[n++] = sh[i].y; b[n++] = sh[i].dir;
    }
    b[n++] = over; b[n++] = winner + 1;
    net_app_send(peer_ip, PORT, b, n);
}
static void got_state(const u8 *b, int n)
{
    if (n < 3 + 24 + 2) return;
    int k = 3;
    for (int i = 0; i < 2; i++) {
        tk[i].x = b[k] | b[k + 1] << 8; tk[i].y = b[k + 2]; tk[i].dir = b[k + 3] & 3; tk[i].dead = b[k + 4]; tk[i].safe = b[k + 5]; tk[i].score = b[k + 6];
        sh[i].on = b[k + 7]; sh[i].x = b[k + 8] | b[k + 9] << 8; sh[i].y = b[k + 10]; sh[i].dir = b[k + 11] & 3;
        k += 12;
    }
    over = b[k]; winner = b[k + 1] - 1;
}
static void got_peer(u32 ip, const char *s)
{
    int busy = s[0] == '1';
    const char *nm = s[0] && s[1] == ' ' ? s + 2 : s;
    int k = -1;
    for (int i = 0; i < np; i++) if (P[i].ip == ip) k = i;
    if (k < 0) { if (np == MAXP) return; k = np++; }
    P[k].ip = ip; P[k].seen = timer_ticks(); P[k].busy = busy;
    ksprintf_n(P[k].name, sizeof P[k].name, "%s", nm);
    desk_redraw();
}
static const char *name_of(u32 ip) { for (int i = 0; i < np; i++) if (P[i].ip == ip) return P[i].name; return "?"; }
static void start_net(int host, u32 ip)
{
    peer_ip = ip; ksprintf_n(peer_name, sizeof peer_name, "%s", name_of(ip));
    mode = host ? 1 : 2; me = host ? 0 : 1;
    new_game(); last_rx = timer_ticks(); inv_from = inv_to = 0; status[0] = 0;
    desk_redraw();
}
static void net_rx(void)
{
    u8 b[520]; u32 src;
    int n;
    while ((n = net_app_recv(&src, b, sizeof b - 1)) > 0) {
        b[n] = 0;
        if (n < 3 || memcmp(b, "D1", 2) || src == net_my_ip()) continue;
        char c = b[2];
        if (c == 'H') { if (n > 4) got_peer(src, (char *)b + 4); continue; }
        if (c == 'V' && mode == 0) { inv_from = src; inv_at = timer_ticks(); desk_redraw(); continue; }
        if (c == 'A' && mode == 0 && src == inv_to) { start_net(1, src); continue; }
        if (c == 'N' && src == inv_to) { inv_to = 0; ksprintf(status, "%s %s.", name_of(src), T("does not want to play now")); desk_redraw(); continue; }
        if (src != peer_ip) continue;
        last_rx = timer_ticks();
        if (c == 'I' && mode == 1 && n >= 4) in_bits = b[3];
        else if (c == 'S' && mode == 2) { got_state(b, n); desk_redraw(); }
        else if (c == 'R' && mode == 1 && over) new_game();
        else if (c == 'Q' && (mode == 1 || mode == 2)) { mode = 0; ksprintf(status, "%s %s.", peer_name, T("left the game")); desk_redraw(); }
    }
}
static void hello(void)
{
    if (timer_ticks() - last_hello < TIMER_HZ) return;
    last_hello = timer_ticks();
    char s[64];
    const char *u = user_name();
    ksprintf(s, "D1H %d %s", mode == 0 ? 0 : 1, u[0] ? u : "Runix");
    send_str(0xFFFFFFFFu, s);
    for (int i = 0; i < np; i++) if (timer_ticks() - P[i].seen > 4 * TIMER_HZ) { P[i] = P[--np]; i--; desk_redraw(); }
    if (inv_from && timer_ticks() - inv_at > 15 * TIMER_HZ) { inv_from = 0; desk_redraw(); }
}

/* ---------- окно ---------- */
static int sx(int x, int w) { return x * w / FW; }
static void draw_field(int x, int y, int w, int h)
{
    gfx_rect(x, y, w, h, rgb_color(46, 52, 40));
    for (int r = 0; r < 20; r++)
        for (int c = 0; c < 32; c++)
            if (MAP[r][c] == '#') {
                int x0 = x + sx(c * TS, w), x1 = x + sx((c + 1) * TS, w), y0 = y + r * TS * h / FH, y1 = y + (r + 1) * TS * h / FH;
                gfx_rect(x0, y0, x1 - x0, y1 - y0, rgb_color(150, 90, 60));
                gfx_rect(x0, y0, x1 - x0, 1, rgb_color(190, 120, 80));
            }
    for (int i = 0; i < 2; i++) {
        struct tank *t = &tk[i];
        u16 c = i ? rgb_color(80, 150, 240) : rgb_color(90, 200, 90), dk = i ? rgb_color(30, 70, 140) : rgb_color(30, 100, 40);
        int X = x + sx(t->x, w), Y = y + t->y * h / FH, S = sx(TK, w), SH = TK * h / FH;
        if (t->dead) { gfx_disc(X + S / 2, Y + SH / 2, S / 2 + (t->dead & 3), rgb_color(250, 160, 40)); continue; }
        if (t->safe && (t->safe & 2)) continue;           /* мигает после появления */
        gfx_rect(X, Y, S, SH, dk);
        gfx_rect(X + 2, Y + 2, S - 4, SH - 4, c);
        int cx = X + S / 2, cy = Y + SH / 2;
        gfx_disc(cx, cy, S / 4, dk);
        int ex = cx + DX[t->dir] * (S * 3 / 4), ey = cy + DY[t->dir] * (SH * 3 / 4);
        gfx_line(cx, cy, ex, ey, BLACK); gfx_line(cx + (DY[t->dir] != 0), cy + (DX[t->dir] != 0), ex + (DY[t->dir] != 0), ey + (DX[t->dir] != 0), BLACK);
        if (sh[i].on) gfx_disc(x + sx(sh[i].x, w), y + sh[i].y * h / FH, 2, YELLOW);
    }
    for (int i = 0; i < 2; i++) if (sh[i].on && tk[i].dead) gfx_disc(x + sx(sh[i].x, w), y + sh[i].y * h / FH, 2, YELLOW);
}
static void btn(int x, int y, int w, const char *s, u16 c) { gfx_rect(x, y, w, 18, c); gfx_text_fit(x + 4, y + 5, s, WHITE, w - 8, 1); }
static void duel_draw(int x, int y, int w, int h)
{
    win_w = w; win_h = h;
    if (mode == 0) {
        gfx_rect(x, y, w, h, rgb_color(36, 40, 46));
        gfx_text(x + 10, y + 8, T("Duel - tank battle for two"), WHITE);
        gfx_text_fit(x + 10, y + 24, T("Arrows or WASD - drive, Space - shoot. First to 5 hits wins."), LIGHTGRAY, w - 20, 0);
        gfx_text(x + 10, y + 46, T("Players in your network (click to invite):"), rgb_color(150, 220, 255));
        if (!np) gfx_text_fit(x + 16, y + 64, T("Nobody yet. Open Duel on another Runix computer in the same network."), LIGHTGRAY, w - 32, 0);
        for (int i = 0; i < np; i++) {
            int yy = y + 62 + i * 20;
            gfx_rect(x + 10, yy, w - 20, 18, P[i].busy ? rgb_color(60, 60, 66) : rgb_color(50, 90, 60));
            char s[80]; char ip[20]; ip_to_str(P[i].ip, ip);
            ksprintf(s, "%s  (%s)%s", P[i].name, ip, P[i].busy ? T(" - playing") : "");
            gfx_text_fit(x + 16, yy + 5, s, WHITE, w - 32, 0);
        }
        if (inv_from) {
            int yy = y + h - 74;
            gfx_rect(x + 10, yy, w - 20, 22, rgb_color(200, 140, 40));
            char s[100]; ksprintf(s, "%s %s", name_of(inv_from), T("invites you to a duel! Enter - yes, Esc - no"));
            gfx_text_fit(x + 16, yy + 7, s, WHITE, w - 32, 0);
        } else if (inv_to) {
            char s[100]; ksprintf(s, "%s %s...", T("Waiting for"), name_of(inv_to));
            gfx_text_fit(x + 10, y + h - 66, s, YELLOW, w - 20, 0);
        } else if (status[0]) gfx_text_fit(x + 10, y + h - 66, status, rgb_color(255, 150, 150), w - 20, 0);
        btn(x + 10, y + h - 40, 220, T("Play with Runi (computer)"), rgb_color(60, 110, 200));
        char ip[20], s[60]; ip_to_str(net_my_ip(), ip); ksprintf(s, "%s %s", T("My address:"), ip);
        gfx_text(x + 240, y + h - 35, s, DARKGRAY);
        return;
    }
    int top = 18, fw = w, fh = (h - top) ;
    if (fw * FH > fh * FW) fw = fh * FW / FH; else fh = fw * FH / FW;
    int fx = x + (w - fw) / 2, fy = y + top + (h - top - fh) / 2;
    gfx_rect(x, y, w, h, BLACK);
    draw_field(fx, fy, fw, fh);
    char s[120];
    const char *n0 = mode == 3 ? T("You") : mode == 1 ? T("You") : peer_name, *n1 = mode == 3 ? "Runi" : mode == 1 ? peer_name : T("You");
    ksprintf(s, "%s %d", n0, tk[0].score); gfx_text(x + 8, y + 4, s, rgb_color(90, 200, 90));
    ksprintf(s, "%d %s", tk[1].score, n1); gfx_text(x + w - 8 - gfx_tw(s), y + 4, s, rgb_color(80, 150, 240));
    gfx_text(x + w / 2 - gfx_tw(T("Esc - leave")) / 2, y + 4, T("Esc - leave"), DARKGRAY);
    if (over) {
        int iw = winner == me;
        const char *t = iw ? T("You won!") : T("You lost...");
        gfx_rect(x + w / 2 - 120, y + h / 2 - 24, 240, 48, iw ? rgb_color(40, 140, 60) : rgb_color(150, 50, 50));
        gfx_text(x + w / 2 - gfx_tw(t) / 2, y + h / 2 - 16, t, WHITE);
        gfx_text(x + w / 2 - gfx_tw(T("Enter - play again")) / 2, y + h / 2 + 4, T("Enter - play again"), WHITE);
    }
}
static void leave(void)
{
    if (mode == 1 || mode == 2) { send_str(peer_ip, "D1Q"); send_str(peer_ip, "D1Q"); }
    mode = 0; peer_ip = 0;
    desk_redraw();
}
static void duel_click(int x, int y)
{
    if (mode) return;
    if (y >= win_h - 40 && y < win_h - 22 && x >= 10 && x < 230) { mode = 3; me = 0; new_game(); desk_redraw(); return; }
    int i = (y - 62) / 20;
    if (y >= 62 && i < np && x >= 10 && x < win_w - 10 && !P[i].busy) {
        inv_to = P[i].ip; status[0] = 0;
        send_str(inv_to, "D1V");
        desk_redraw();
    }
}
static int duel_key(int k)
{
    if (mode == 0) {
        if (inv_from && k == '\n') { u32 ip = inv_from; send_str(ip, "D1A"); send_str(ip, "D1A"); start_net(0, ip); return 1; }
        if (inv_from && k == KEY_ESC) { send_str(inv_from, "D1N"); inv_from = 0; desk_redraw(); return 1; }
        return 0;
    }
    if (k == KEY_ESC) { leave(); return 1; }
    if (k == '\n' && over) { if (mode == 2) send_str(peer_ip, "D1R"); else new_game(); desk_redraw(); return 1; }
    return 1;                                       /* стрелки и пробел — наши (ехать — по нажатым клавишам) */
}
static int duel_tick(void)
{
    if (!opened) { net_app_bind(PORT); opened = 1; if (!net_local()) net_init(); }
    net_rx();
    hello();
    if (mode == 0) return 0;
    if ((mode == 1 || mode == 2) && timer_ticks() - last_rx > 4 * TIMER_HZ) { mode = 0; ksprintf(status, "%s %s.", T("Lost the connection with"), peer_name); desk_redraw(); return 0; }
    u32 want = (timer_ticks() - t0) * HZ / TIMER_HZ;
    int n = 0;
    while (ticks_done < want && n < 5) {
        ticks_done++; n++;
        if (mode == 2) { u8 b[4] = { 'D', '1', 'I', (u8)my_bits() }; net_app_send(peer_ip, PORT, b, 4); continue; }
        if (over) { if (mode == 1) send_state(); continue; }
        int b0 = my_bits(), b1 = mode == 3 ? bot_bits() : in_bits;
        step_tank(0, b0); step_tank(1, b1);
        step_shot(0); step_shot(1);
        if (mode == 1) send_state();
    }
    if (ticks_done < want) ticks_done = want;
    if (n) desk_redraw();
    return 1;
}
static void duel_close(void) { leave(); net_app_bind(0); opened = 0; np = 0; inv_from = inv_to = 0; status[0] = 0; }

int duel_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 102: opened = 0; mode = 0; return 1;
    case 103: duel_draw(p[0], p[1], p[2], p[3]); return 1;
    case 104: duel_click(p[0], p[1]); return 1;
    case 105: return duel_key(n);
    case 106: return duel_tick();
    case 107: duel_close(); return 1;
    }
    return -1;
}
#else
int duel_op(int op, int n, char *buf) { (void)op; (void)n; (void)buf; return -1; }
#endif
