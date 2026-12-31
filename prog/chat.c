/* RUNIX-RIGHTS: net   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* chat — чат между компьютерами Runix.
   (3.4) Сразу открывается чат "в своей сети": компьютеры с Runix в одной
   сети (дома, в классе) сами находят друг друга — без адресов и серверов.
   Каждые 3 секунды Runix говорит всем "я здесь" (UDP, порт 7778).
   Tab — кому писать: всем или одному. Esc — меню со старыми способами:
   чат между двумя компьютерами Runix (или Runix и любой
   программой, которая умеет TCP, например nc на Mac).
   R — "комната" на Mac (./repo.sh): там можно сколько угодно людей,
   /who — кто здесь, /game — игра "угадай число" для всех.
   Один нажимает W ("ждать друга") — его Runix ждёт на порту 7777.
   Другой нажимает C и набирает адрес первого. Дальше — пишите
   строки и нажимайте Enter. Q — выход.
   В VirtualBox у каждой машины своя "NAT"-сеть: чтобы машины
   увиделись, на ждущей сделайте проброс порта 7777 (Settings >
   Network > Advanced > Port Forwarding), а другая подключается к
   адресу mac (это компьютер-хозяин). */
#include "app.h"
#include "../smiles.inc"
RUNIX_WINDOW_APP;

#define PORT 7777
#define LAN_PORT 7778
#define W 304
#define LINES 10
#define LEN 37

/* (4.7) строка чата: вместо отдельно стоящих ":)" — лицо 9x9 */
static void chat_text(int x, int y, const char *s, int c)
{
    draw_text(x, y, s, c);
    for (int i = 0; s[i] && s[i + 1]; i++) {
        if (i && s[i - 1] != ' ') continue;
        char e = s[i + 2];
        if (e && e != ' ' && e != '.' && e != ',' && e != '!' && e != '?') continue;
        for (int k = 0; k < SMILES; k++) {
            if (s[i] != smiles[k].s[0] || s[i + 1] != smiles[k].s[1]) continue;
            int px = x + i * 8 + 3, kind = smiles[k].kind;
            fill_rect(x + i * 8, y, 16, 8, 0);
            for (int j = 0; j < 9; j++)
                for (int q = 0; q < 9; q++) {
                    int b = 0x100 >> q;
                    if (smiles[k].px[j] & b) fill_rect(px + q, y - 1 + j, 1, 1, 0);
                    else if (smile_face[kind == 5][j] & b) fill_rect(px + q, y - 1 + j, 1, 1, kind >= 4 ? 12 : 14);
                }
            if (kind == 1 || kind == 2) fill_rect(px + 4, y + 4 + (kind == 1), 2, 2, 12);
            if (kind == 3) fill_rect(px + 2, y + 3, 1, 3, 9);
            i++; break;
        }
    }
}

static char hist[LINES][LEN + 1];
static int hcolor[LINES], nh;
static char input[120], addr[40];
static int ni, na, mode;                /* 0 — выбор, 1 — ждём, 2 — набираем адрес, 3 — чат, 4 — закрыто, 5 — чат в своей сети */
static char me[16];
static char rx[512];
static int nrx, added;              /* added — сколько строк добавлено (чтобы перерисовать) */

static void add_line(const char *s, int color)
{
    int n = 0;
    for (;;) {                              /* длинную строку — на несколько */
        if (nh == LINES) { for (int i = 1; i < LINES; i++) { for (int k = 0; k <= LEN; k++) hist[i - 1][k] = hist[i][k]; hcolor[i - 1] = hcolor[i]; } nh--; }
        int k = 0;
        while (s[n] && k < LEN) hist[nh][k++] = s[n++];
        hist[nh][k] = 0;
        hcolor[nh++] = color;
        added++;
        if (!s[n]) break;
    }
}

static void ip_text(unsigned ip, char *out)
{
    int n = 0;
    for (int i = 0; i < 4; i++) {
        int v = (ip >> (i * 8)) & 255;
        if (v >= 100) out[n++] = '0' + v / 100;
        if (v >= 10) out[n++] = '0' + v / 10 % 10;
        out[n++] = '0' + v % 10;
        if (i < 3) out[n++] = '.';
    }
    out[n] = 0;
}

/* ---------- (3.4) чат в своей сети ---------- */
#define PEERS 16
static struct { unsigned ip; char name[16]; int seen; } peer[PEERS];
static int npeer, target = -1, lan_ok, next_hi;    /* target: -1 — всем, иначе номер в peer[] */

static void copy_clean(char *dst, const char *src, int max)   /* чужой текст: без управляющих букв */
{
    int n = 0;
    for (; *src && n < max - 1; src++) if ((unsigned char)*src >= ' ' && *src != 127) dst[n++] = *src;
    dst[n] = 0;
}
static int starts(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }

static void lan_send(unsigned ip, const char *kind, const char *text)
{
    char b[300];
    int n = 0;
    for (const char *p = "RNX1 "; *p; p++) b[n++] = *p;
    for (const char *p = kind; *p; p++) b[n++] = *p;
    b[n++] = ' ';
    for (int i = 0; me[i]; i++) b[n++] = me[i];
    if (text) { b[n++] = '\t'; for (int i = 0; text[i] && n < 298; i++) b[n++] = text[i]; }
    udp_send(ip, LAN_PORT, b, n);
}

static int peer_of(unsigned ip)
{
    for (int i = 0; i < npeer; i++) if (peer[i].ip == ip) return i;
    return -1;
}
static void peer_drop(int i, const char *why)
{
    char s[60] = "* ";
    int n = 2;
    for (int k = 0; peer[i].name[k]; k++) s[n++] = peer[i].name[k];
    for (const char *p = why; *p; p++) s[n++] = *p;
    s[n] = 0;
    add_line(s, 7);
    if (target == i) target = -1; else if (target > i) target--;
    for (int k = i + 1; k < npeer; k++) peer[k - 1] = peer[k];
    npeer--;
}

static void lan_start(void)
{
    mode = 5;
    nh = 0;
    lan_ok = udp_bind(LAN_PORT);
    if (!lan_ok) { add_line("No network (or the chat is already open).", 12); return; }
    add_line("Chat in your network. Friends with Runix", 14);
    add_line("appear by themselves. Tab - to whom.", 14);
    lan_send(UDP_ALL, "HI", 0);
    next_hi = ticks() + 300;
}

static void lan_poll(void)
{
    if (!lan_ok) return;
    char b[520];
    unsigned ip;
    int n;
    while ((n = udp_recv(&ip, b, 512)) > 0) {
        b[n] = 0;
        if (!starts(b, "RNX1 ")) continue;
        char *kind = b + 5, *name = kind;
        while (*name && *name != ' ') name++;
        if (!*name) continue;
        *name++ = 0;
        char *text = name;
        while (*text && *text != '\t') text++;
        if (*text) *text++ = 0;
        char nm[16], tx[200];
        copy_clean(nm, name, sizeof(nm));
        copy_clean(tx, text, sizeof(tx));
        if (!nm[0]) continue;
        int i = peer_of(ip);
        if (str_eq(kind, "BYE")) { if (i >= 0) peer_drop(i, " left"); continue; }
        if (i < 0 && npeer < PEERS) {                   /* новый друг */
            i = npeer++;
            peer[i].ip = ip;
            copy_clean(peer[i].name, nm, sizeof(peer[i].name));
            char s[60] = "* ";
            int k = 2;
            for (int q = 0; nm[q]; q++) s[k++] = nm[q];
            for (const char *p = " is here ("; *p; p++) s[k++] = *p;
            ip_text(ip, s + k); while (s[k]) k++;
            s[k++] = ')'; s[k] = 0;
            add_line(s, 10);
            note(660, 40);
            if (!str_eq(kind, "HI")) {} else lan_send(ip, "HI", 0);   /* ответить: "и я здесь" */
        }
        if (i >= 0) { peer[i].seen = ticks(); copy_clean(peer[i].name, nm, sizeof(peer[i].name)); }
        if (str_eq(kind, "ALL") || str_eq(kind, "PM")) {
            char s[240];
            int k = 0;
            for (int q = 0; nm[q]; q++) s[k++] = nm[q];
            const char *mid = str_eq(kind, "PM") ? " (to you): " : ": ";
            for (const char *p = mid; *p; p++) s[k++] = *p;
            for (int q = 0; tx[q] && k < 238; q++) s[k++] = tx[q];
            s[k] = 0;
            add_line(s, str_eq(kind, "PM") ? 13 : 11);
            note(880, 40);
        }
    }
    int now = ticks();
    if (now >= next_hi) { lan_send(UDP_ALL, "HI", 0); next_hi = now + 300; }   /* "я здесь" — каждые 3 с */
    for (int i = 0; i < npeer; i++) if (now - peer[i].seen > 1000) { peer_drop(i, " is gone"); i--; }   /* 10 с тишины */
}

static void lan_draw(void)
{
    fill_rect(0, 0, W, 12, 9);
    char s[48];
    int k = 0;
    const char *a = "Online: ";
    while (*a) s[k++] = *a++;
    if (npeer >= 10) s[k++] = '0' + npeer / 10;
    s[k++] = '0' + npeer % 10;
    a = "   To: ";
    while (*a) s[k++] = *a++;
    const char *t = target < 0 ? "everyone" : peer[target].name;
    while (*t && k < 40) s[k++] = *t++;
    a = " (Tab)";
    while (*a && k < 46) s[k++] = *a++;
    s[k] = 0;
    draw_text(4, 2, s, 15);
    for (int i = 0; i < nh; i++) chat_text(4, 15 + i * 9, hist[i], hcolor[i]);
}

static void lan_enter(void)
{
    input[ni] = 0;
    char line[160];
    int n = 0;
    if (target >= 0) { for (const char *p = "(to "; *p; p++) line[n++] = *p; for (int i = 0; peer[target].name[i]; i++) line[n++] = peer[target].name[i]; line[n++] = ')'; line[n++] = ' '; }
    for (int i = 0; me[i]; i++) line[n++] = me[i];
    line[n++] = ':'; line[n++] = ' ';
    for (int i = 0; i < ni && n < 158; i++) line[n++] = input[i];
    line[n] = 0;
    add_line(line, 15);
    if (target < 0) lan_send(UDP_ALL, "ALL", input);
    else lan_send(peer[target].ip, "PM", input);
    ni = 0;
}

static void draw(void)
{
    fill_rect(0, 0, W, 128, 1);
    if (mode == 5) {
        lan_draw();
        fill_rect(0, 104, W, 24, 0);
        if (!lan_ok) { draw_text(4, 110, "Esc - menu", 12); return; }
        int from = ni > LEN - 2 ? ni - (LEN - 2) : 0;
        char s[LEN + 2];
        int k = 0;
        s[k++] = '>';
        for (int i = from; i < ni && k < LEN; i++) s[k++] = input[i];
        s[k] = 0;
        draw_text(4, 110, s, 10);
        fill_rect(4 + k * 8, 110, 2, 8, 10);
        draw_text(W - 84, 120, "Esc - menu", 8);
        return;
    }
    if (mode == 0) {
        draw_text(8, 8, "CHAT", 14);
        draw_text(8, 22, "N - chat in your network (by itself)", 15);
        draw_text(8, 36, "W - wait for a friend (port 7777)", 15);
        draw_text(8, 50, "C - connect to a friend", 15);
        draw_text(8, 64, "R - room on the Mac (3 and more people)", 15);
        draw_text(8, 78, "Q - quit", 7);
        char s[48] = "Your address: ";
        ip_text(net_my_ip(), s + 14);
        draw_text(8, 96, s, 11);
        return;
    }
    if (mode == 1) { draw_text(8, 8, "Waiting for a friend on port 7777...", 14); draw_text(8, 24, "Q - stop", 7); return; }
    if (mode == 2) {
        draw_text(8, 8, "Friend's address (or mac), Enter:", 14);
        fill_rect(8, 24, 288, 12, 0);
        draw_text(10, 26, addr, 15);
        fill_rect(10 + na * 8, 26, 2, 8, 12);
        return;
    }
    for (int i = 0; i < nh; i++) chat_text(4, 3 + i * 9, hist[i], hcolor[i]);
    fill_rect(0, 104, W, 24, 0);
    if (mode == 4) { draw_text(4, 110, "Connection closed. Q - quit", 12); return; }
    int from = ni > LEN - 2 ? ni - (LEN - 2) : 0;   /* набираемое: виден конец */
    char s[LEN + 2];
    int k = 0;
    s[k++] = '>';
    for (int i = from; i < ni && k < LEN; i++) s[k++] = input[i];
    s[k] = 0;
    draw_text(4, 110, s, 10);
    fill_rect(4 + k * 8, 110, 2, 8, 10);
}

static void connected(void)
{
    mode = 3;
    add_line("Connected! Type and press Enter.", 14);
    char hello[40] = "* ";
    int n = 2;
    for (int i = 0; me[i]; i++) hello[n++] = me[i];
    const char *t = " joined the chat\n";
    while (*t) hello[n++] = *t++;
    net_send(hello, n);
    play("T200 L16 C E G");
}

static void receive(void)
{
    int n = net_recv(rx + nrx, (int)sizeof(rx) - 1 - nrx);
    if (n < 0) { mode = 4; add_line("Your friend left.", 12); return; }
    nrx += n;
    for (;;) {                                  /* целые строки — на экран */
        int e = -1;
        for (int i = 0; i < nrx; i++) if (rx[i] == '\n') { e = i; break; }
        if (e < 0) { if (nrx >= (int)sizeof(rx) - 1) { rx[nrx] = 0; add_line(rx, 11); nrx = 0; } break; }
        rx[e] = 0;
        if (e && rx[e - 1] == '\r') rx[e - 1] = 0;
        add_line(rx, 11);
        note(880, 40);
        for (int i = e + 1; i < nrx; i++) rx[i - e - 1] = rx[i];
        nrx -= e + 1;
    }
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Chat needs a window: Runix > Programs, or in Terminal: win chat\n"); return 1; }
    user_name(me);
    if (!me[0]) { const char *g = "guest"; for (int i = 0; g[i]; i++) me[i] = g[i]; }
    lan_start();                                    /* (3.4) сразу — чат в своей сети */
    draw();
    for (;;) {
        int changed = 0;
        while (key_ready()) {
            int k = getkey();
            changed = 1;
            if (mode == 5) {                            /* (3.4) чат в своей сети */
                if (k == KEY_ESC) { if (lan_ok) { lan_send(UDP_ALL, "BYE", 0); udp_bind(0); } lan_ok = 0; npeer = 0; target = -1; nh = 0; mode = 0; }
                else if (!lan_ok) {}
                else if (k == '\t') { target = target + 1 < npeer ? target + 1 : -1; }
                else if (k == '\b') { if (ni) ni--; }
                else if (k == '\n' && ni) lan_enter();
                else if (((k >= ' ' && k < 127) || k >= 0xA0) && ni < 110) input[ni++] = k;
                continue;
            }
            if (mode == 0) {
                if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
                if (k == 'n' || k == 'N') lan_start();
                if (k == 'w' || k == 'W') mode = 1;
                if (k == 'c' || k == 'C') { mode = 2; na = 0; addr[0] = 0; }
                if (k == 'r' || k == 'R') {             /* комната: помощник на Mac (./repo.sh), порт 7779 */
                    if (net_connect("mac", 7779)) { connected(); add_line("Room: /who - who is here, /game - guess game", 14); }
                    else beep(200, 200);
                }
            } else if (mode == 1) {
                if (k == 'q' || k == 'Q' || k == KEY_ESC) { net_close(); mode = 0; }
            } else if (mode == 2) {
                if (k == KEY_ESC) mode = 0;
                else if (k == '\b') { if (na) addr[--na] = 0; }
                else if (k == '\n' && na) {
                    draw_text(8, 44, "Connecting...", 14);
                    if (net_connect(addr, PORT)) connected();
                    else { mode = 0; beep(200, 200); }
                }
                else if (k > ' ' && k < 127 && na < 38) { addr[na++] = k; addr[na] = 0; }
            } else if (mode == 3) {
                if (k == KEY_ESC) { net_close(); return 0; }
                if (k == '\b') { if (ni) ni--; }
                else if (k == '\n' && ni) {
                    char line[160];
                    int n = 0;
                    for (int i = 0; me[i]; i++) line[n++] = me[i];
                    line[n++] = ':'; line[n++] = ' ';
                    for (int i = 0; i < ni; i++) line[n++] = input[i];
                    line[n] = 0;
                    add_line(line, 15);
                    line[n++] = '\n';
                    net_send(line, n);
                    ni = 0;
                }
                else if (((k >= ' ' && k < 127) || k >= 0xA0) && ni < 110) input[ni++] = k;
            } else if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
        }
        if (mode == 1 && net_listen(PORT, 300)) { connected(); changed = 1; }
        if (mode == 3) { int before = added; receive(); if (added != before || mode != 3) changed = 1; }
        if (mode == 5) { static int last_np, tick; int before = added; lan_poll(); if (added != before || npeer != last_np) changed = 1; last_np = npeer; if (++tick % 30 == 0) changed = 1; }
        if (changed) draw();
        sleep_ms(30);
    }
}
