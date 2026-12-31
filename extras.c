/* ============================================================
   extras.c — (4.7) окна «Подкасты», «Карточки», «Время» и адресная
   книга Почты (модуль /sys/ext.bin).

   Подкасты: поиск — открытый каталог iTunes (JSON), список выпусков —
   лента RSS, звук — MP3 частями (radio.c), весь выпуск не скачивается.
   Карточки: ~/Cards/имя.txt, на строке «слово = перевод». Знакомая
   карточка вернётся через 1, 3, 7, 14, 30 дней, незнакомая — сегодня же.
   Время: какое окно сверху — раз в минуту, за последние 7 дней.
   Контакты: ~/.contacts, на строке «имя = адрес».
   ============================================================ */
#include "runix.h"

int  desk_top_app(void);
int  web_fetch_big(const char *u, u8 **data);
void notepad_open(const char *p);
int  pod_play(const char *u, u32 from);           /* radio.c */
void pod_stop(void);
int  pod_state(u32 *sec, u32 *all);               /* 0 — тихо, 1 — играет, 2 — ждёт сеть, 3 — пауза */
void pod_pause(void);
void pod_seek(int by);
const char *pod_error(void);

static int hit(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }
static void home(char *p, const char *f) { const char *u = user_name(); if (u[0]) ksprintf(p, "/home/%s/%s", u, f); else ksprintf(p, "/%s", f); }
static u32 day_now(void)
{
    struct datetime t; rtc_read(&t);
    int y = t.year, m = t.month;
    if (m < 3) { y--; m += 12; }
    return 365 * y + y / 4 - y / 100 + y / 400 + (153 * m - 457) / 5 + t.day;
}
static void row_bg(int x, int y, int w, int h, int on) { if (on) gfx_round(x, y, w, h, 4, rgb_color(200, 220, 255)); }

/* ================= контакты ================= */
#define CN 24
#define UN 40
#define CM 300
/* переменным модуля тесно: всё большое — в свободном конце KBUF, за вторым буфером радио (при включении обнулён) */
static struct xmem {
    struct { char name[32], addr[60]; } ct[CN];
    char line[CN][48];
    struct usage { u32 day; struct { char name[14]; u16 m[7]; } a[UN]; } us;   /* m[0] — сегодня, m[6] — шесть дней назад */
    struct card { u32 hash; u16 due; u8 box, pad; } cs[CM];   /* знание карточек: файл имя.dat рядом с набором */
    u8 old[CM * 8];
    u16 c_off[CM];
    char u[600];
} *const X = (struct xmem *)(KBUF + 0x3C0000);
_Static_assert(sizeof(struct xmem) <= 0x2C00, "extras: memory");
#define ct (X->ct)
#define us (X->us)
#define cs (X->cs)
#define c_off (X->c_off)
static int nct;
static void ct_load(void)
{
    char p[80], b[2400];
    home(p, ".contacts"); nct = 0;
    int n = fs_read_file(p, b, sizeof(b) - 1);
    if (n <= 0) return;
    b[n] = 0;
    for (char *q = b; *q && nct < CN; ) {
        int a = 0, c = 0;
        while (*q && *q != '=' && *q != '\n') { if (a < 31) ct[nct].name[a++] = *q; q++; }
        while (a && ct[nct].name[a - 1] == ' ') a--;
        while (*q == '=' || *q == ' ') q++;
        while (*q && *q != '\n') { if (c < 59) ct[nct].addr[c++] = *q; q++; }
        if (*q) q++;
        ct[nct].name[a] = 0; ct[nct].addr[c] = 0;
        if (c) nct++;
    }
}
static int ct_save(void)
{
    char p[80], b[2400]; int n = 0;
    home(p, ".contacts"); b[0] = 0;
    for (int i = 0; i < nct; i++) { ksprintf(b + n, "%s = %s\n", ct[i].name, ct[i].addr); n += strlen(b + n); }
    return fs_write_file(p, b, n);
}
/* кому письмо: 1 — выбран контакт, 0 — набрать адрес, -1 — передумали */
int contacts_pick(char *to, int max)
{
    char (*line)[48] = X->line;
    const char *it[CN + 2];
    int px, py, b;
    ct_load();
    if (!nct) return 0;
    for (;;) {
        for (int i = 0; i < nct; i++) { char s[96]; ksprintf(s, "%s  %s", ct[i].name, ct[i].addr); s[47] = 0; ksprintf(line[i], "%s", s); it[i] = line[i]; }
        it[nct] = "Another address..."; it[nct + 1] = "Delete a contact...";
        mouse_get(&px, &py, &b);
        int r = desk_menu(it, nct + 2, px, py);
        if (r < 0) return -1;
        if (r < nct) { if ((int)strlen(ct[r].addr) >= max) return 0; ksprintf(to, "%s", ct[r].addr); return 1; }
        if (r == nct) return 0;
        r = desk_menu(it, nct, px, py);
        if (r >= 0 && r < nct) { for (int i = r; i < nct - 1; i++) ct[i] = ct[i + 1]; nct--; ct_save(); }
        if (!nct) return 0;
    }
}
/* письмо ушло на новый адрес — предложить запомнить */
void contacts_learn(const char *addr)
{
    char nm[32];
    ct_load();
    for (int i = 0; i < nct; i++) if (!strcmp(ct[i].addr, addr)) return;
    if (nct >= CN || strlen(addr) > 59) return;
    nm[0] = 0;
    if (!desk_prompt("Remember this address? Name:", nm, 30) || !nm[0]) return;
    for (char *q = nm; *q; q++) if (*q == '=') *q = '-';
    ksprintf(ct[nct].name, "%s", nm); ksprintf(ct[nct].addr, "%s", addr); nct++;
    if (!ct_save()) notify(fs_error());
}

/* ================= время за компьютером ================= */
static char us_who[32];
static int us_ok, us_week;
static void us_roll(void)
{
    u32 d = day_now();
    if (us.day == d) return;
    int k = us.day && d > us.day && d - us.day < 7 ? (int)(d - us.day) : 7;
    for (int i = 0; i < UN; i++) {
        int sum = 0;
        for (int j = 6; j >= 0; j--) { us.a[i].m[j] = j >= k ? us.a[i].m[j - k] : 0; sum += us.a[i].m[j]; }
        if (!sum) us.a[i].name[0] = 0;
    }
    us.day = d;
}
static void us_load(void)
{
    char p[80];
    if (us_ok && !strcmp(us_who, user_name())) { us_roll(); return; }
    us_ok = 1; ksprintf(us_who, "%s", user_name());
    home(p, ".usage");
    if (fs_read_file(p, &us, sizeof(us)) != (int)sizeof(us)) memset(&us, 0, sizeof(us));
    for (int i = 0; i < UN; i++) us.a[i].name[13] = 0;
    us_roll();
}
void usage_minute(void)
{
    static int n;
    int a = desk_top_app(), k, z = -1;
    char p[80], nm[14];
    if (1024 + BOOT_MEM_KB < (KBUF + KBUF_SIZE) / 1024) return;
    us_load();
    const char *s = a < 0 ? "Desktop" : apps[a].name && apps[a].name[0] ? apps[a].name : "Program";
    for (k = 0; k < 13 && s[k]; k++) nm[k] = s[k];
    nm[k] = 0;
    for (k = 0; k < UN; k++) { if (!strcmp(us.a[k].name, nm)) break; if (!us.a[k].name[0] && z < 0) z = k; }
    if (k == UN) { if (z < 0) return; k = z; memset(&us.a[k], 0, sizeof(us.a[k])); ksprintf(us.a[k].name, "%s", nm); }
    us.a[k].m[0]++;
    if (++n % 5 == 0) { home(p, ".usage"); fs_write_file(p, &us, sizeof(us)); }
}
static int us_sum(int i) { int s = 0; for (int j = 0; j < (us_week ? 7 : 1); j++) s += us.a[i].m[j]; return s; }
static void hm(char *o, int m) { if (m >= 60) ksprintf(o, "%d %s %d %s", m / 60, T("h"), m % 60, T("min")); else ksprintf(o, "%d %s", m, T("min")); }
static void time_draw(int x, int y, int w, int h)
{
    int all = 0, max = 1, last = 0x7FFFFFFF, li = -1;
    char s[40];
    us_load();
    gfx_rect(x, y, w, h, WHITE);
    for (int i = 0; i < UN; i++) if (us.a[i].name[0]) { int m = us_sum(i); all += m; if (m > max) max = m; }
    gfx_button(x + 8, y + 6, 90, 16, "Today", us_week ? DARKGRAY : BLUE);
    gfx_button(x + 104, y + 6, 90, 16, "7 days", us_week ? BLUE : DARKGRAY);
    hm(s, all); gfx_text(x + w - 12 - gfx_tw(s), y + 10, s, BLACK);
    for (int r = 0, ry = y + 32; ry + 18 < y + h; r++, ry += 18) {              /* по убыванию, без сортировки самого списка */
        int b = -1;
        for (int i = 0; i < UN; i++) {
            int m = us.a[i].name[0] ? us_sum(i) : 0;
            if (m && (m < last || (m == last && i > li)) && (b < 0 || m > us_sum(b))) b = i;
        }
        if (b < 0) { if (!r) gfx_text_fit(x, y + h / 2, T("Nothing yet: look here in a few minutes"), DARKGRAY, w, 1); break; }
        last = us_sum(b); li = b;
        gfx_text_fit(x + 8, ry + 3, T(us.a[b].name), BLACK, 116, 0);
        gfx_round(x + 128, ry + 1, 4 + (w - 128 - 104) * last / max, 11, 3, rgb_color(60, 130, 230));
        hm(s, last); gfx_text(x + w - 12 - gfx_tw(s), ry + 3, s, DARKGRAY);
    }
}
static void time_click(int x, int y) { if (hit(x, y, 8, 6, 90, 16)) us_week = 0; else if (hit(x, y, 104, 6, 90, 16)) us_week = 1; desk_redraw(); }

/* ================= карточки ================= */
static char set_name[48], cq[80], ca[80];
static int c_n, c_cur = -1, c_flip, c_left, c_all, cw_, ch_;
#define CTXT ((char *)0x1B40000)                    /* текст набора — временная память 27 МБ, читаем каждый раз */
#define CTXT_MAX 32000
static void c_path(char *p, const char *ext) { char f[64]; ksprintf(f, "Cards/%s%s", set_name, ext); home(p, f); }
static u32 c_hash(const char *s) { u32 h = 5381; while (*s && *s != '\n') h = h * 33 + (u8)*s++; return h ? h : 1; }
static int c_read(void)                             /* набор -> CTXT; начала строк с «=» — в c_off */
{
    char p[128];
    c_path(p, ".txt");
    int n = doc_read(p, CTXT, CTXT_MAX);
    c_n = 0;
    if (n < 0) n = 0;
    CTXT[n] = 0;
    for (int i = 0; i < n && c_n < CM; ) {
        int s = i, eq = 0;
        while (i < n && CTXT[i] != '\n') { if (CTXT[i] == '\r') CTXT[i] = ' '; if (CTXT[i] == '=' && i > s) eq = 1; i++; }
        if (eq) c_off[c_n++] = s;
        i++;
    }
    return c_n;
}
static void c_part(const char *s, char *o, int second)
{
    int k = 0;
    if (second) { while (*s && *s != '\n' && *s != '=') s++; if (*s == '=') s++; }
    while (*s == ' ') s++;
    while (*s && *s != '\n' && (second || *s != '=') && k < 79) o[k++] = *s++;
    while (k && o[k - 1] == ' ') k--;
    o[k] = 0;
}
static void c_next(void)                            /* следующая на сегодня: самая незнакомая */
{
    int was = c_cur, best = -1;
    u16 d = (u16)day_now();
    c_left = 0;
    for (int i = 0; i < c_n; i++) {
        if (!c_all && cs[i].due > d) continue;
        c_left++;
    }
    for (int j = 1; j <= c_n; j++) {
        int i = (was + j + c_n) % c_n;                /* не одну и ту же подряд */
        if ((c_all || cs[i].due <= d) && (best < 0 || cs[i].box < cs[best].box) && (i != was || c_left == 1)) best = i;
    }
    c_cur = best; c_flip = 0;
    if (best >= 0 && c_read() > best) { c_part(CTXT + c_off[best], cq, 0); c_part(CTXT + c_off[best], ca, 1); }
}
static void c_open(void)                            /* открыть набор set_name и его знание */
{
    u8 *old = X->old;
    char p[128];
    c_read();
    c_path(p, ".dat");
    int n = fs_read_file(p, old, CM * 8) / 8;
    for (int i = 0; i < c_n; i++) {
        cs[i].hash = c_hash(CTXT + c_off[i]); cs[i].due = 0; cs[i].box = 0; cs[i].pad = 0;
        for (int j = 0; j < n; j++) if (!memcmp(old + j * 8, &cs[i].hash, 4)) { memcpy(&cs[i], old + j * 8, 8); if (cs[i].box > 5) cs[i].box = 5; break; }
    }
    c_all = 0; c_cur = -1;
    c_next();
}
static void c_answer(int know)
{
    static const u8 days[6] = { 0, 1, 3, 7, 14, 30 };
    char p[128];
    if (c_cur < 0) return;
    if (know && cs[c_cur].box < 5) cs[c_cur].box++;
    if (!know) cs[c_cur].box = 0;
    cs[c_cur].due = (u16)(day_now() + days[cs[c_cur].box]);
    c_path(p, ".dat");
    if (!fs_write_file(p, cs, c_n * 8)) notify(fs_error());
    if (c_all && know && c_cur == c_n - 1) c_all = 0;
    c_next();
}
static int c_sets(int step)                         /* наборы в ~/Cards: перейти к соседнему; ответ — сколько их */
{
    struct fs_item *l = (struct fs_item *)0x1B50000;
    char p[80];
    home(p, "Cards");
    int n = fs_list(p, l, 64), k = 0, at = 0;
    for (int i = 0; i < n; i++) {
        int e = strlen(l[i].name);
        if (l[i].is_dir || e < 5 || strcmp(l[i].name + e - 4, ".txt")) continue;
        l[i].name[e - 4] = 0; if (i != k) l[k] = l[i];
        if (!strcmp(l[k].name, set_name)) at = k;
        k++;
    }
    if (k) ksprintf(set_name, "%s", l[(at + step + k) % k].name);
    return k;
}
static void cards_open(void)
{
    static const char ex[] = "dog = \xD1\x81\xD0\xBE\xD0\xB1\xD0\xB0\xD0\xBA\xD0\xB0\nwater = \xD0\xB2\xD0\xBE\xD0\xB4\xD0\xB0\nhouse = \xD0\xB4\xD0\xBE\xD0\xBC\nto read = \xD1\x87\xD0\xB8\xD1\x82\xD0\xB0\xD1\x82\xD1\x8C\nwinter = \xD0\xB7\xD0\xB8\xD0\xBC\xD0\xB0\nfriend = \xD0\xB4\xD1\x80\xD1\x83\xD0\xB3\n";
    char p[80];
    if (!c_sets(0)) {                               /* первый раз: набор для примера */
        home(p, "Cards"); fs_mkdir(p);
        home(p, "Cards/English.txt"); fs_write_file(p, ex, sizeof(ex) - 1);
        c_sets(0);
    }
    c_open();
}
static void cards_draw(int x, int y, int w, int h)
{
    char s[60];
    cw_ = w; ch_ = h;
    gfx_rect(x, y, w, h, rgb_color(236, 240, 248));
    gfx_button(x + 8, y + 6, 18, 16, "<", BLUE);
    gfx_text_fit(x + 30, y + 10, set_name, BLACK, 130, 1);
    gfx_button(x + 164, y + 6, 18, 16, ">", BLUE);
    gfx_button(x + 192, y + 6, 84, 16, "New set", GREEN);
    gfx_button(x + 282, y + 6, 84, 16, "Edit", DARKGRAY);
    gfx_shadow(x + 20, y + 34, w - 40, h - 86);
    gfx_round(x + 20, y + 34, w - 40, h - 86, 8, WHITE);
    int my = y + 34 + (h - 86) / 2;
    if (!c_n) gfx_text_fit(x + 24, my - 4, T("The set is empty. Edit: word = translation"), DARKGRAY, w - 48, 1);
    else if (c_cur < 0) {
        gfx_text_fit(x + 24, my - 16, T("That is all for today!"), GREEN, w - 48, 1);
        gfx_button(x + w / 2 - 80, my + 6, 160, 16, "Repeat all", BLUE);
    } else {
        gfx_text_fit(x + 28, my - (c_flip ? 22 : 4), cq, BLACK, w - 56, 1);
        if (c_flip) { gfx_rect(x + w / 2 - 40, my - 3, 80, 1, LIGHTGRAY); gfx_text_fit(x + 28, my + 10, ca, BLUE, w - 56, 1); }
        for (int i = 0; i < 5; i++) gfx_round(x + 32 + i * 10, y + 42, 7, 7, 3, i < cs[c_cur].box ? GREEN : LIGHTGRAY);
        ksprintf(s, "%s %d", T("Left:"), c_left); gfx_text(x + w - 32 - gfx_tw(s), y + 42, s, DARKGRAY);
        if (!c_flip) gfx_button(x + w / 2 - 80, y + h - 40, 160, 20, "Show the answer", BLUE);
        else { gfx_button(x + w / 2 - 150, y + h - 40, 140, 20, "I do not know", RED); gfx_button(x + w / 2 + 10, y + h - 40, 140, 20, "I know", GREEN); }
    }
}
static void cards_click(int x, int y)
{
    char p[128];
    if (hit(x, y, 8, 6, 18, 16) || hit(x, y, 164, 6, 18, 16)) { c_sets(x < 100 ? -1 : 1); c_open(); }
    else if (hit(x, y, 192, 6, 84, 16)) {
        char nm[32]; nm[0] = 0;
        if (desk_prompt("Name of the new set", nm, 30) && nm[0]) {
            for (char *q = nm; *q; q++) if (*q == '/') *q = '-';
            u32 sz;
            ksprintf(set_name, "%s", nm); c_path(p, ".txt");
            if (fs_stat(p, &sz) || fs_write_file(p, "", 0)) { c_open(); notepad_open(p); } else notify(fs_error());
        }
    }
    else if (hit(x, y, 282, 6, 84, 16)) { c_path(p, ".txt"); notepad_open(p); c_cur = -1; c_n = 0; return; }
    else if (!c_n) c_open();                        /* после правки: щелчок — прочитать заново */
    else if (c_cur < 0) { c_all = 1; c_next(); }
    else if (!c_flip) c_flip = 1;
    else if (y >= ch_ - 40) c_answer(x > cw_ / 2);
    desk_redraw();
}
static int cards_key(int k)
{
    if (!c_n) c_open();
    else if (c_cur < 0) { if (k != '\n') return 0; c_all = 1; c_next(); }
    else if (k == ' ' || k == '\n') { if (!c_flip) c_flip = 1; else c_answer(1); }
    else if (c_flip && k == KEY_LEFT) c_answer(0);
    else if (c_flip && k == KEY_RIGHT) c_answer(1);
    else return 0;
    desk_redraw();
    return 1;
}

/* ================= подкасты ================= */
struct ep { char title[100], url[400]; };
#define EP ((struct ep *)(KBUF + 0x340000))         /* 64 КБ между буферами звука (radio.c) */
#define EPN 100
_Static_assert(sizeof(struct ep) * EPN <= 0x10000, "podcasts: list does not fit");
static int p_n, p_sel, p_top, p_mode, p_rows, pw_, ph_;  /* p_mode: 0 подписки, 1 найденные, 2 выпуски */
static char p_name[100], p_feed[400], p_msg[80], p_now[100];

static void subs_path(char *p) { home(p, ".podcasts"); }
static void subs_load(void)
{
    char p[80]; char *b = (char *)0x1B40000;
    subs_path(p); p_n = p_sel = p_top = 0; p_mode = 0;
    int n = fs_read_file(p, b, 40000);
    if (n < 0) n = 0;
    b[n] = 0;
    for (char *q = b; *q && p_n < EPN; ) {
        int a = 0, c = 0;
        while (*q && *q != '\t' && *q != '\n') { if (a < 99) EP[p_n].title[a++] = *q; q++; }
        if (*q == '\t') q++;
        while (*q && *q != '\n') { if (c < 399) EP[p_n].url[c++] = *q; q++; }
        if (*q) q++;
        EP[p_n].title[a] = 0; EP[p_n].url[c] = 0;
        if (c) p_n++;
    }
}
static int subscribed(int flip)                     /* подписан ли на p_feed; flip — подписаться или отписаться */
{
    char p[80]; char *b = (char *)0x1B40000;
    int l = strlen(p_feed), at = -1, e = 0;
    subs_path(p);
    int n = fs_read_file(p, b, 40000);
    if (n < 0) n = 0;
    for (int i = 0; i < n; i = e + 1) {
        int t = i;
        for (e = i; e < n && b[e] != '\n'; e++) if (b[e] == '\t') t = e + 1;
        if (e - t == l && !memcmp(b + t, p_feed, l)) { at = i; break; }
    }
    if (!flip) return at >= 0;
    if (at >= 0) { int k = e + 1 < n ? n - e - 1 : 0; for (int i = 0; i < k; i++) b[at + i] = b[e + 1 + i]; n = at + k; }
    else if (n + 520 < 40000) { ksprintf(b + n, "%s\t%s\n", p_name, p_feed); n += strlen(b + n); }
    if (!fs_write_file(p, b, n)) notify(fs_error());
    return at < 0;
}
static void say(const char *s) { ksprintf(p_msg, "%s", T(s)); desk_redraw(); desk_flush(); }
static const char *find(const char *a, const char *e, const char *w) { int l = strlen(w); for (; a + l <= e; a++) if (*a == *w && !memcmp(a, w, l)) return a; return 0; }
/* кусок ленты -> строка: &amp; и друзья, CDATA, \/ и \u0451 из JSON; text — перевести в наши буквы */
static void clean(const char *a, const char *e, char *o, int max, int text)
{
    char *u = X->u;
    int k = 0;
    if (e - a > 9 && !memcmp(a, "<![CDATA[", 9)) { a += 9; const char *z = find(a, e, "]]>"); if (z) e = z; }
    while (a < e && (*a == ' ' || *a == '\n' || *a == '\r' || *a == '\t')) a++;
    while (a < e && k < 596) {
        unsigned c = (u8)*a++;
        if (c == '\\' && a < e) {
            c = (u8)*a++;
            if (c == 'n' || c == 't' || c == 'r') c = ' ';
            if (c == 'u' && a + 4 <= e) { c = 0; for (int i = 0; i < 4; i++) { int h = *a++ | 32; c = c * 16 + (h > '9' ? h - 'a' + 10 : h - '0'); } if (c > 0xFFFF) c = '?'; }
            else { u[k++] = c; continue; }
        } else if (c == '&') {
            static const char *const en[5] = { "amp;", "lt;", "gt;", "quot;", "apos;" };
            int i;
            for (i = 0; i < 5; i++) { int l = strlen(en[i]); if (a + l <= e && !memcmp(a, en[i], l)) { a += l; c = "&<>\"'"[i]; break; } }
            if (i == 5 && *a == '#') { int hx = a[1] == 'x'; const char *q = a + 1 + hx; unsigned v = 0; while (q < e && *q != ';' && v < 0x10000) { int h = *q++ | 32; v = v * (hx ? 16 : 10) + (h > '9' ? h - 'a' + 10 : h - '0'); } if (q < e) { a = q + 1; c = v & 0xFFFF; } }
        } else { u[k++] = c < ' ' ? ' ' : c; continue; }
        if (c < 32) c = ' ';
        if (c < 0x80) u[k++] = c;
        else if (c < 0x800) { u[k++] = 0xC0 | c >> 6; u[k++] = 0x80 | (c & 63); }
        else { u[k++] = 0xE0 | c >> 12; u[k++] = 0x80 | (c >> 6 & 63); u[k++] = 0x80 | (c & 63); }
    }
    u[k] = 0;
    if (text) utf8_to_codes(u, o, max);
    else { if (k >= max) k = 0; memcpy(o, u, k); o[k] = 0; }
}
static void p_search(void)
{
    static char q[60];
    char u8q[180], url[400]; u8 *d;
    if (!desk_prompt("Find a podcast", q, 50) || !q[0]) return;
    say("Searching...");
    runix_to_utf8(q, u8q, sizeof(u8q));
    ksprintf(url, "https://itunes.apple.com/search?media=podcast&limit=40&term=");
    int k = strlen(url);
    for (const u8 *s = (const u8 *)u8q; *s && k < 390; s++) {
        if ((*s >= '0' && *s <= '9') || ((*s | 32) >= 'a' && (*s | 32) <= 'z')) url[k++] = *s;
        else { url[k++] = '%'; url[k++] = "0123456789ABCDEF"[*s >> 4]; url[k++] = "0123456789ABCDEF"[*s & 15]; }
    }
    url[k] = 0;
    int n = web_fetch_big(url, &d);
    if (n <= 0) { say("No answer. Is the internet on?"); return; }
    p_n = p_sel = p_top = 0; p_mode = 1;
    for (const char *a = (const char *)d, *e = a + n; p_n < EPN; ) {
        const char *c = find(a, e, "\"collectionName\":\""), *f, *z;
        if (!c) break;
        c += 18;
        for (z = c; z < e && *z != '"'; z++) if (*z == '\\') z++;
        const char *nx = find(z, e, "\"collectionName\":\"");
        clean(c, z, EP[p_n].title, 100, 1);
        a = z;
        if ((f = find(z, nx ? nx : e, "\"feedUrl\":\"")) == 0) continue;
        f += 11;
        for (z = f; z < e && *z != '"'; z++) ;
        clean(f, z, EP[p_n].url, 400, 0);
        if (EP[p_n].url[0]) p_n++;
    }
    say(p_n ? "" : "Nothing found");
}
static void p_episodes(int i)
{
    u8 *d;
    ksprintf(p_name, "%s", EP[i].title); ksprintf(p_feed, "%s", EP[i].url);
    say("Loading the list...");
    int n = web_fetch_big(p_feed, &d);
    if (n <= 0) { say("No answer. Is the internet on?"); return; }
    p_n = p_sel = p_top = 0; p_mode = 2;
    for (const char *a = (const char *)d, *e = a + n; p_n < EPN && (a = find(a, e, "<item")) != 0; ) {
        const char *z = find(a, e, "</item>"), *t, *q;
        if (!z) z = e;
        EP[p_n].title[0] = EP[p_n].url[0] = 0;
        if ((t = find(a, z, "<title")) != 0) { while (t < z && *t != '>') t++; if ((q = find(t, z, "</title>")) != 0) clean(t + 1, q, EP[p_n].title, 100, 1); }
        if ((t = find(a, z, "<enclosure")) != 0 && (t = find(t, z, "url=")) != 0) { char c = t[4]; t += 5; for (q = t; q < z && *q != c; q++) { } clean(t, q, EP[p_n].url, 400, 0); }
        if (EP[p_n].url[0]) p_n++;
        a = z;
    }
    say(p_n ? "" : "No sound in this podcast");
}
static void p_act(int i)
{
    if (i < 0 || i >= p_n) return;
    if (p_mode < 2) { p_episodes(i); return; }
    ksprintf(p_now, "%s", EP[i].title);
    p_msg[0] = 0;
    if (!pod_play(EP[i].url, 0)) { ksprintf(p_msg, "%s", T(pod_error())); p_now[0] = 0; }
}
static void pods_draw(int x, int y, int w, int h)
{
    pw_ = w; ph_ = h;
    char s[60]; u32 sec, all;
    int st = pod_state(&sec, &all);
    gfx_rect(x, y, w, h, WHITE);
    gfx_button(x + 8, y + 6, 110, 16, "Search", GREEN);
    gfx_button(x + 124, y + 6, 110, 16, "My podcasts", p_mode ? DARKGRAY : BLUE);
    if (p_mode == 2) gfx_button(x + w - 128, y + 6, 120, 16, subscribed(0) ? "Remove" : "Add to mine", subscribed(0) ? DARKGRAY : BLUE);
    if (p_msg[0]) gfx_text_fit(x + 8, y + 28, p_msg, RED, w - 16, 0);
    else gfx_text_fit(x + 8, y + 28, p_mode == 2 ? p_name : T(p_mode ? "Found:" : p_n ? "Click a podcast to see its episodes" : "Press Search and type a name"), DARKGRAY, w - 16, 0);
    p_rows = (h - 42 - 46) / 16;
    for (int r = 0; r < p_rows && p_top + r < p_n; r++) {
        int i = p_top + r, ry = y + 42 + r * 16;
        row_bg(x + 4, ry, w - 8, 15, i == p_sel);
        gfx_text_fit(x + 10, ry + 4, EP[i].title, BLACK, w - 24, 0);
    }
    if (p_n > p_rows) gfx_round(x + w - 5, y + 42 + p_top * (p_rows * 16 - 20) / (p_n - p_rows), 3, 20, 1, DARKGRAY);
    int by = y + h - 42;
    gfx_rect(x, by, w, 42, rgb_color(232, 236, 244));
    if (!st) { gfx_text_fit(x + 8, by + 16, T(pod_error()[0] ? pod_error() : "Nothing is playing"), DARKGRAY, w - 16, 1); return; }
    gfx_text_fit(x + 8, by + 4, p_now, BLACK, w - 16, 0);
    gfx_button(x + 8, by + 20, 34, 16, "-30", DARKGRAY);
    gfx_button(x + 46, by + 20, 80, 16, st == 3 ? "Play" : "Pause", st == 3 ? GREEN : BROWN);
    gfx_button(x + 130, by + 20, 34, 16, "+30", DARKGRAY);
    ksprintf(s, "%u:%02u / %u:%02u", sec / 60, sec % 60, all / 60, all % 60);
    if (st == 2) ksprintf(s, "%s", T("Loading..."));
    gfx_text(x + w - 8 - gfx_tw(s), by + 24, s, DARKGRAY);
    int bw = w - 172 - 130;
    if (bw > 20) { gfx_round(x + 172, by + 26, bw, 5, 2, LIGHTGRAY); if (all) gfx_round(x + 172, by + 26, sec >= all ? bw : (int)(sec * bw / all), 5, 2, BLUE); }
}
static void pods_click(int x, int y)
{
    u32 sec, all;
    int st = pod_state(&sec, &all), bw = pw_ - 172 - 130;
    if (hit(x, y, 8, 6, 110, 16)) p_search();
    else if (hit(x, y, 124, 6, 110, 16)) { p_msg[0] = 0; subs_load(); }
    else if (p_mode == 2 && hit(x, y, pw_ - 128, 6, 120, 16)) subscribed(1);
    else if (y >= ph_ - 42) {
        if (!st) return;
        if (hit(x, y, 8, ph_ - 22, 34, 16)) pod_seek(-30);
        else if (hit(x, y, 46, ph_ - 22, 80, 16)) pod_pause();
        else if (hit(x, y, 130, ph_ - 22, 34, 16)) pod_seek(30);
        else if (all && bw > 20 && x >= 172 && x < 172 + bw) pod_seek((int)((x - 172) * (all / bw)) - (int)sec);
    }
    else if (y >= 42 && (y - 42) / 16 < p_rows) { p_sel = p_top + (y - 42) / 16; p_act(p_sel); }
    desk_redraw();
}
static int pods_key(int k)
{
    if (k == KEY_UP && p_sel > 0) p_sel--;
    else if (k == KEY_DOWN && p_sel < p_n - 1) p_sel++;
    else if (k == '\n') p_act(p_sel);
    else if (k == ' ') pod_pause();
    else if (k == '\b' && p_mode) subs_load();
    else return 0;
    if (p_sel < p_top) p_top = p_sel;
    if (p_rows > 0 && p_sel >= p_top + p_rows) p_top = p_sel - p_rows + 1;
    desk_redraw();
    return 1;
}

/* окна: 12.. карточки, 16.. подкасты, 20.. время (рисовать, щелчок, клавиша — по порядку) */
long extras_op(int op, int *a)
{
    switch (op) {
    case 12: cards_open(); break;
    case 13: cards_draw(a[0], a[1], a[2], a[3]); break;
    case 14: cards_click(a[0], a[1]); break;
    case 15: return cards_key(a[0]);
    case 16: p_msg[0] = 0; subs_load(); break;
    case 17: pods_draw(a[0], a[1], a[2], a[3]); break;
    case 18: pods_click(a[0], a[1]); break;
    case 19: return pods_key(a[0]);
    case 21: time_draw(a[0], a[1], a[2], a[3]); break;
    case 22: time_click(a[0], a[1]); break;
    case 23: case 24: case 25: return uvc_win(op, a);
    }
    return 0;
}
