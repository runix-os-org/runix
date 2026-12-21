/* ruinst: 1.2 | Chip-8 emulator with 3 built-in games; chip8 FILE.ch8 plays any Chip-8 game */
/* chip8 — эмулятор Chip-8 (Runix 3.3).
   Chip-8 — маленькая "учебная приставка" 1970-х: экран 64x32 точки,
   16 кнопок (0-F), 4 КБ памяти, 35 команд. Игры для неё пишут до сих пор.
   Здесь экран — полублоки: одна буква экрана = две точки по высоте.
   Кнопки Chip-8         клавиатура          джойстик
       1 2 3 C            1 2 3 4
       4 5 6 D            Q W E R           вверх = 5 (W), вниз = 8 (S)
       7 8 9 E            A S D F           влево = 7 (A), вправо = 9 (D)
       A 0 B F            Z X C V           кнопка (Enter, пробел) = 6 (E)
   Esc — выход. Встроенные игры: Камни, Пинг-понг, Звездопад (написаны для Runix).
   (1.1) Из Терминала на рабочем столе — открывается в своём окне и рисует
   точками (каждая точка Chip-8 — 3x3). В Консоли и на приставке — буквами. */
#include "../prog/app.h"
#include "chip8_roms.h"
RUNIX_WINDOW_APP;

static int win;                                 /* 1 — работаем в окне рабочего стола */
#define WS 3                                    /* окно: размер точки Chip-8 */
#define WX 56                                   /* окно: где экран Chip-8 (304x128) */
#define WY 3

static unsigned char mem[4096], V[16], disp[32][64], shown[16][64], wshown[32][64], ST, DT;
static unsigned short I, pc, stk[16];
static int sp, wait_reg = -1;
static unsigned wait_since;                     /* Fx0A: ждать НОВОЕ нажатие (не то, что держат с игры) */
static unsigned held[16];                       /* до какого тика кнопка считается нажатой */
static const unsigned char font[80] = {
    0xF0,0x90,0x90,0x90,0xF0, 0x20,0x60,0x20,0x20,0x70, 0xF0,0x10,0xF0,0x80,0xF0, 0xF0,0x10,0xF0,0x10,0xF0,
    0x90,0x90,0xF0,0x10,0x10, 0xF0,0x80,0xF0,0x10,0xF0, 0xF0,0x80,0xF0,0x90,0xF0, 0xF0,0x10,0x20,0x40,0x40,
    0xF0,0x90,0xF0,0x90,0xF0, 0xF0,0x90,0xF0,0x10,0xF0, 0xF0,0x90,0xF0,0x90,0x90, 0xE0,0x90,0xE0,0x90,0xE0,
    0xF0,0x80,0x80,0x80,0xF0, 0xE0,0x90,0x90,0x90,0xE0, 0xF0,0x80,0xF0,0x80,0xF0, 0xF0,0x80,0xF0,0x80,0x80 };

#define X0 8
#define Y0 4

static void frame(void)
{
    if (win) {
        fill_rect(0, 0, 304, 128, 0);
        fill_rect(WX - 2, WY - 2, 64 * WS + 4, 32 * WS + 4, 8);
        fill_rect(WX, WY, 64 * WS, 32 * WS, 0);
        for (int y = 0; y < 32; y++) for (int x = 0; x < 64; x++) wshown[y][x] = 0;
        return;
    }
    for (int x = -1; x <= 64; x++) { put_at(X0 + x, Y0 - 1, CH_LOWER, 0x08); put_at(X0 + x, Y0 + 16, CH_UPPER, 0x08); }
    for (int y = 0; y < 16; y++) { put_at(X0 - 1, Y0 + y, CH_BLOCK, 0x08); put_at(X0 + 64, Y0 + y, CH_BLOCK, 0x08); }
    for (int y = 0; y < 16; y++) for (int x = 0; x < 64; x++) shown[y][x] = 0xFF;
}
static void show(void)
{
    if (win) {                                  /* окно: только изменившиеся точки */
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 64; x++)
                if (disp[y][x] != wshown[y][x]) { wshown[y][x] = disp[y][x]; fill_rect(WX + x * WS, WY + y * WS, WS, WS, disp[y][x] ? 10 : 0); }
        return;
    }
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 64; x++) {
            int v = disp[y * 2][x] | disp[y * 2 + 1][x] << 1;
            if (v == shown[y][x]) continue;
            shown[y][x] = v;
            put_at(X0 + x, Y0 + y, v == 3 ? CH_BLOCK : v == 1 ? CH_UPPER : v == 2 ? CH_LOWER : ' ', 0x0A);
        }
}

/* клавиша Runix -> кнопка Chip-8 (-1 — не наша) */
static int keymap(int k)
{
    static const char kb[16] = { 'x', '1', '2', '3', 'q', 'w', 'e', 'a', 's', 'd', 'z', 'c', '4', 'r', 'f', 'v' };
    if (k >= 'A' && k <= 'Z') k += 32;
    for (int i = 0; i < 16; i++) if (kb[i] == k) return i;
    if (k == KEY_UP) return 5;
    if (k == KEY_DOWN) return 8;
    if (k == KEY_LEFT) return 7;
    if (k == KEY_RIGHT) return 9;
    if (k == '\n' || k == '\r' || k == ' ') return 6;
    return -1;
}
static int down(int b, unsigned now) { return (int)(held[b & 15] - now) > 0; }

static int step(unsigned now)
{
    unsigned op = mem[pc & 0xFFF] << 8 | mem[(pc + 1) & 0xFFF];
    pc = (pc + 2) & 0xFFF;
    int x = op >> 8 & 15, y = op >> 4 & 15, n = op & 15, kk = op & 0xFF, nnn = op & 0xFFF;
    switch (op >> 12) {
    case 0:
        if (op == 0x00E0) { for (int r = 0; r < 32; r++) for (int c = 0; c < 64; c++) disp[r][c] = 0; }
        else if (op == 0x00EE) { if (sp <= 0) return 0; pc = stk[--sp]; }
        break;
    case 1: pc = nnn; break;
    case 2: if (sp >= 16) return 0; stk[sp++] = pc; pc = nnn; break;
    case 3: if (V[x] == kk) pc += 2; break;
    case 4: if (V[x] != kk) pc += 2; break;
    case 5: if (V[x] == V[y]) pc += 2; break;
    case 6: V[x] = kk; break;
    case 7: V[x] += kk; break;
    case 8: {
        int a = V[x], b = V[y], f;
        switch (n) {
        case 0: V[x] = b; break;
        case 1: V[x] = a | b; V[15] = 0; break;
        case 2: V[x] = a & b; V[15] = 0; break;
        case 3: V[x] = a ^ b; V[15] = 0; break;
        case 4: f = a + b > 255; V[x] = a + b; V[15] = f; break;
        case 5: f = a >= b; V[x] = a - b; V[15] = f; break;
        case 6: f = b & 1; V[x] = b >> 1; V[15] = f; break;
        case 7: f = b >= a; V[x] = b - a; V[15] = f; break;
        case 14: f = b >> 7; V[x] = b << 1; V[15] = f; break;
        }
        break;
    }
    case 9: if (V[x] != V[y]) pc += 2; break;
    case 10: I = nnn; break;
    case 11: pc = (nnn + V[0]) & 0xFFF; break;
    case 12: V[x] = rnd(256) & kk; break;
    case 13: {
        int px = V[x] & 63, py = V[y] & 31;
        V[15] = 0;
        for (int r = 0; r < n && py + r < 32; r++) {
            int bits = mem[(I + r) & 0xFFF];
            for (int c = 0; c < 8 && px + c < 64; c++)
                if (bits & 0x80 >> c) {
                    if (disp[py + r][px + c]) V[15] = 1;
                    disp[py + r][px + c] ^= 1;
                }
        }
        break;
    }
    case 14:
        if (kk == 0x9E && down(V[x], now)) pc += 2;
        if (kk == 0xA1 && !down(V[x], now)) pc += 2;
        break;
    case 15:
        switch (kk) {
        case 0x07: V[x] = DT; break;
        case 0x0A: wait_reg = x; wait_since = now; break;
        case 0x15: DT = V[x]; break;
        case 0x18: ST = V[x]; break;
        case 0x1E: I = (I + V[x]) & 0xFFF; break;
        case 0x29: I = (V[x] & 15) * 5; break;
        case 0x33: mem[I & 0xFFF] = V[x] / 100; mem[(I + 1) & 0xFFF] = V[x] / 10 % 10; mem[(I + 2) & 0xFFF] = V[x] % 10; break;
        case 0x55: for (int i = 0; i <= x; i++) mem[(I + i) & 0xFFF] = V[i]; I = (I + x + 1) & 0xFFF; break;
        case 0x65: for (int i = 0; i <= x; i++) V[i] = mem[(I + i) & 0xFFF]; I = (I + x + 1) & 0xFFF; break;
        }
        break;
    }
    return 1;
}

static int run(const unsigned char *rom, int len, const char *title)
{
    for (int i = 0; i < 4096; i++) mem[i] = 0;
    for (int i = 0; i < 80; i++) mem[i] = font[i];
    if (len > 4096 - 512) len = 4096 - 512;
    for (int i = 0; i < len; i++) mem[512 + i] = rom[i];
    for (int r = 0; r < 32; r++) for (int c = 0; c < 64; c++) disp[r][c] = 0;
    for (int i = 0; i < 16; i++) { V[i] = 0; held[i] = 0; }
    pc = 512; I = 0; sp = 0; DT = ST = 0; wait_reg = -1;
    clear();
    if (win) {
        frame();
        draw_text(WX, 108, title, 14);
        draw_text(4, 118, "Arrows, Enter, Esc - quit", 8);
    } else {
        text_at(X0, 1, title, 0x0E);
        text_at(X0, 22, "Arrows/WASD - move, Enter/Space - button, Esc - quit", 0x08);
        text_at(X0, 23, "Keys 1234 QWER ASDF ZXCV = Chip-8 keys 1 2 3 C 4 5 6 D 7 8 9 E A 0 B F", 0x08);
        frame();
    }
    unsigned last = ticks();
    for (;;) {
        unsigned now = ticks();
        while (key_ready()) {
            int k = getkey();
            if (k == KEY_ESC) { music_stop(); clear(); return 0; }
            int b = keymap(k);
            if (b < 0) continue;
            held[b] = now + 20;                     /* держат — повторы придут раньше, чем 0,2 с */
            if (wait_reg >= 0 && (int)(now - wait_since) > 80) { V[wait_reg] = b; wait_reg = -1; }
        }
        int ticks60 = (int)(now - last) * 60 / 100;     /* таймеры Chip-8 — 60 раз в секунду */
        if (ticks60 > 0) {
            last += ticks60 * 100 / 60;
            DT = DT > ticks60 ? DT - ticks60 : 0;
            if (ST) { ST = ST > ticks60 ? ST - ticks60 : 0; if (!music_busy()) note(440, 40); }
        }
        for (int i = 0; i < 12 && wait_reg < 0; i++)    /* ~700 команд в секунду */
            if (!step(now)) { clear(); puts("chip8: the game crashed (stack).\n"); return 0; }
        show();
        sleep_ms(16);
    }
}

static unsigned char filebuf[4096];
int main(const char *args)
{
    rnd_seed = ticks();
    win = in_window();
    if (win) big_window();                      /* точки покрупнее */
    if (args && *args) {
        int n = read_file(args, filebuf, sizeof filebuf);
        if (n <= 0) { puts("chip8: can not read "); puts(args); puts("\n"); return 1; }
        run(filebuf, n, args);
        return 0;
    }
    int sel = 0;
    for (;;) {
        if (win) {                              /* меню в окне */
            fill_rect(0, 0, 304, 128, 1);
            draw_text(88, 4, "CHIP-8 for Runix", 14);
            for (int i = 0; i <= NROMS; i++) {
                const char *name = i < NROMS ? roms[i].name : "Quit";
                int y = 20 + i * 22;
                if (i == sel) fill_rect(20, y - 2, 264, 12, 7);
                draw_text(28, y, name, i == sel ? 0 : 15);
                if (i < NROMS) draw_text(28, y + 10, roms[i].help, 7);
            }
            draw_text(4, 118, "Up/Down, Enter, Esc - quit", 8);
        } else {
        clear();
        text_at(28, 3, "CHIP-8 for Runix", 0x0E);
        text_at(10, 5, "A little game console from the 1970s, inside Runix.", 0x07);
        text_at(10, 6, "Other games: chip8 FILE.ch8 (many are free on the internet).", 0x07);
        for (int i = 0; i <= NROMS; i++) {
            const char *name = i < NROMS ? roms[i].name : "Quit";
            int a = i == sel ? 0x70 : 0x0F;
            for (int k = 0; k < 36; k++) put_at(22 + k, 9 + i * 2, ' ', a);
            text_at(24, 9 + i * 2, name, a);
            if (i < NROMS) text_at(24, 10 + i * 2, roms[i].help, 0x08);
        }
        text_at(14, 21, "Up/Down - choose, Enter - play, Esc - quit", 0x07);
        }
        int k = getkey();
        if (k == KEY_UP || k == 'w' || k == 'W') sel = (sel + NROMS) % (NROMS + 1);
        else if (k == KEY_DOWN || k == 's' || k == 'S') sel = (sel + 1) % (NROMS + 1);
        else if (k == KEY_ESC || k == '\t') { clear(); return 0; }
        else if (k == '\n' || k == '\r' || k == ' ') {
            if (sel == NROMS) { clear(); return 0; }
            run(roms[sel].data, roms[sel].len, roms[sel].name);
        }
    }
}
