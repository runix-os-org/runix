/* solitaire — пасьянс "Косынка" (в окне RuniDesk).
   Цель: собрать все карты по мастям от туза до короля в четыре
   "дома" справа вверху.
   Внизу 7 столбцов: карты кладут по убыванию, чередуя красные и
   чёрные (на чёрную восьмёрку — красную семёрку). В пустой
   столбец — только короля. Слева вверху колода: щелчок открывает
   следующую карту.
   Мышь: щёлкни карту, потом место, куда её положить.
         Правая кнопка (или второй щелчок по той же карте) —
         отправить карту в "дом".
   N — новая игра, Q — выход. */
#include "app.h"
RUNIX_WINDOW_APP;

void *memcpy(void *d, const void *s, unsigned n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }

#define CW 34
#define CH 22
#define COLX(i) (4 + (i) * 43)
#define TOP_Y 2
#define TAB_Y 28

static int stock[52], nstock, waste[52], nwaste;
static int found[4];                    /* сколько карт в доме масти (0..13) */
static int tab[7][24], ntab[7], up[7];  /* столбцы; up — сколько верхних карт открыто */
static int sel_pile = -1, sel_idx;      /* выбрано: 0..6 столбец, 7 — открытая карта колоды */
static int moves, won;

static int rank(int c) { return c % 13; }
static int suit(int c) { return c / 13; }      /* 0 червы, 1 бубны, 2 трефы, 3 пики */
static int red(int c) { return suit(c) < 2; }

static void new_game(void)
{
    int deck[52];
    for (int i = 0; i < 52; i++) deck[i] = i;
    for (int i = 51; i > 0; i--) { int j = rnd(i + 1), t = deck[i]; deck[i] = deck[j]; deck[j] = t; }
    int k = 0;
    for (int c = 0; c < 7; c++) { ntab[c] = 0; for (int i = 0; i <= c; i++) tab[c][ntab[c]++] = deck[k++]; up[c] = 1; }
    nstock = 0;
    while (k < 52) stock[nstock++] = deck[k++];
    nwaste = 0;
    for (int i = 0; i < 4; i++) found[i] = 0;
    sel_pile = -1; moves = 0; won = 0;
}

static void card(int x, int y, int c, int selected)
{
    static const char ranks[] = "A23456789TJQK";
    fill_rect(x, y, CW, CH, 0);
    fill_rect(x + 1, y + 1, CW - 2, CH - 2, selected ? 14 : 15);
    char s[3] = { ranks[rank(c)], (char)(3 + suit(c)), 0 };     /* 3..6 — значки мастей в шрифте */
    if (rank(c) == 9) { draw_text(x + 2, y + 2, "10", red(c) ? 12 : 0); s[0] = s[1]; s[1] = 0; draw_text(x + 19, y + 2, s, red(c) ? 12 : 0); }
    else draw_text(x + 3, y + 2, s, red(c) ? 12 : 0);
}

static void back(int x, int y)
{
    fill_rect(x, y, CW, CH, 0);
    fill_rect(x + 1, y + 1, CW - 2, CH - 2, 1);
    fill_rect(x + 4, y + 4, CW - 8, CH - 8, 9);
}

static void slot(int x, int y) { fill_rect(x, y, CW, CH, 2); fill_rect(x + 1, y + 1, CW - 2, CH - 2, 8); }

/* Шаг между открытыми картами столбца (сжимаем, если столбец длинный) */
static int step(int c)
{
    int down = ntab[c] - up[c], room = 128 - TAB_Y - CH - down * 3;
    int s = up[c] > 1 ? room / (up[c] - 1) : 9;
    return s > 9 ? 9 : s < 3 ? 3 : s;
}

static int card_y(int c, int i)
{
    int down = ntab[c] - up[c];
    return i < down ? TAB_Y + i * 3 : TAB_Y + down * 3 + (i - down) * step(c);
}

static void draw(void)
{
    fill_rect(0, 0, 304, 128, 2);
    if (nstock) back(COLX(0), TOP_Y); else slot(COLX(0), TOP_Y);
    if (nwaste) card(COLX(1), TOP_Y, waste[nwaste - 1], sel_pile == 7); else slot(COLX(1), TOP_Y);
    for (int s = 0; s < 4; s++) {
        if (found[s]) card(COLX(3 + s), TOP_Y, s * 13 + found[s] - 1, 0);
        else { slot(COLX(3 + s), TOP_Y); char t[2] = { (char)(3 + s), 0 }; draw_text(COLX(3 + s) + 13, TOP_Y + 7, t, s < 2 ? 4 : 0); }
    }
    for (int c = 0; c < 7; c++) {
        if (!ntab[c]) { slot(COLX(c), TAB_Y); continue; }
        for (int i = 0; i < ntab[c]; i++) {
            int y = card_y(c, i);
            if (i < ntab[c] - up[c]) back(COLX(c), y);
            else card(COLX(c), y, tab[c][i], sel_pile == c && i >= sel_idx);
        }
    }
    char s[12] = "moves    ";
    s[6] = '0' + moves / 100 % 10; s[7] = '0' + moves / 10 % 10; s[8] = '0' + moves % 10;
    draw_text(COLX(2) - 4, TOP_Y + 2, won ? "WIN!" : "", 14);
    if (won) draw_text(90, 60, "YOU WIN!  N - new game", 14);
    draw_text(COLX(2) - 6, TOP_Y + 13, s + 6, 15);
}

static int can_stack(int c, int onto) { return red(c) != red(onto) && rank(c) + 1 == rank(onto); }

/* Отправить верхнюю карту кучи pile в дом. 1 — получилось */
static int to_home(int pile)
{
    int c;
    if (pile == 7) { if (!nwaste) return 0; c = waste[nwaste - 1]; }
    else { if (!ntab[pile]) return 0; c = tab[pile][ntab[pile] - 1]; }
    if (found[suit(c)] != rank(c)) return 0;
    found[suit(c)]++;
    if (pile == 7) nwaste--;
    else { ntab[pile]--; if (up[pile] > 1) up[pile]--; else up[pile] = ntab[pile] ? 1 : 0; }
    moves++;
    note(880, 40);
    won = found[0] + found[1] + found[2] + found[3] == 52;
    if (won) play("T180 L8 O4 C E G > C < G > C4");
    return 1;
}

/* Перенести выбранное на столбец dst */
static void move_to(int dst)
{
    int first = sel_pile == 7 ? waste[nwaste - 1] : tab[sel_pile][sel_idx];
    int ok = ntab[dst] ? can_stack(first, tab[dst][ntab[dst] - 1]) : rank(first) == 12;
    if (!ok || dst == sel_pile) { note(200, 60); return; }
    if (sel_pile == 7) { tab[dst][ntab[dst]++] = waste[--nwaste]; up[dst]++; }
    else {
        int n = ntab[sel_pile] - sel_idx;
        for (int i = 0; i < n; i++) tab[dst][ntab[dst]++] = tab[sel_pile][sel_idx + i];
        up[dst] += n;
        ntab[sel_pile] -= n;
        up[sel_pile] -= n;
        if (up[sel_pile] < 1 && ntab[sel_pile]) up[sel_pile] = 1;      /* открыть карту под ними */
    }
    moves++;
    note(600, 30);
}

static void click(int mx, int my, int right)
{
    if (won) return;
    int col = (mx - 4) / 43;
    if (col < 0 || col > 6 || mx < COLX(col) || mx >= COLX(col) + CW) { sel_pile = -1; return; }
    if (my < TOP_Y + CH) {                                      /* верхний ряд */
        if (col == 0) {                                         /* колода */
            sel_pile = -1;
            if (nstock) waste[nwaste++] = stock[--nstock];
            else while (nwaste) stock[nstock++] = waste[--nwaste];   /* перевернуть обратно */
            note(400, 20);
        } else if (col == 1 && nwaste) {
            if (right || sel_pile == 7) { to_home(7); sel_pile = -1; }
            else sel_pile = 7;
        } else if (col >= 3 && sel_pile >= 0) {                 /* в дом */
            if (sel_pile == 7 || sel_idx == ntab[sel_pile] - 1) { if (!to_home(sel_pile)) note(200, 60); }
            sel_pile = -1;
        }
        return;
    }
    if (my < TAB_Y) return;
    int idx = -1;                                               /* по какой карте столбца щёлкнули */
    for (int i = ntab[col] - 1; i >= 0; i--) {
        int y = card_y(col, i), h = i == ntab[col] - 1 ? CH : card_y(col, i + 1) - y;
        if (my >= y && my < y + h) { idx = i; break; }
    }
    if (sel_pile >= 0 && !(sel_pile == col && idx == sel_idx)) { move_to(col); sel_pile = -1; return; }
    if (idx < 0 || idx < ntab[col] - up[col]) { sel_pile = -1; return; }       /* мимо или закрытая */
    if (right || (sel_pile == col && idx == sel_idx)) {
        if (idx == ntab[col] - 1) to_home(col);
        sel_pile = -1;
        return;
    }
    sel_pile = col; sel_idx = idx;
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("Solitaire needs a window and a mouse: in RuniDesk open\nRunix > Games, or type in Terminal:  win solitaire\n"); return 1; }
    rnd_seed = ticks();
    new_game();
    draw();
    for (;;) {
        int changed = 0, mx, my, btn;
        while ((btn = mouse_click(&mx, &my))) { click(mx, my, btn == 2); changed = 1; }
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'n' || k == 'N') new_game();
            if (k == ' ') click(COLX(0) + 2, TOP_Y + 2, 0);     /* пробел — следующая карта из колоды */
            changed = 1;
        }
        if (changed) draw();
        sleep_ms(30);
    }
}
