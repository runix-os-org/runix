/* ============================================================
   parental.c — родительский контроль (Runix 3.3).

   Для обычного (не администратора) пользователя администратор задаёт:
     parent ИМЯ time 60        — не больше 60 минут в день (0 — без предела)
     parent ИМЯ hours 8-21     — входить можно только с 8:00 до 21:00
     parent ИМЯ block doom     — запретить программу (или окно стола: Browser)
     parent ИМЯ unblock doom   — разрешить снова
     parent ИМЯ off            — убрать все ограничения
     parent                    — показать, что задано и сколько сегодня потрачено
   Правила — в /etc/parental (системный файл: менять может только
   администратор), потраченные минуты — в /var/parental.use.
   Минуты считаются, пока работает рабочий стол или вводятся команды:
   раз в минуту parental_tick(). Время вышло — Runix выходит из
   пользователя, и до завтра (или до разрешённого часа) он не войдёт.
   ============================================================ */
#include "runix.h"

#define RULES "/etc/parental"
#define USE   "/var/parental.use"
#define NR 8
struct prule { char user[16]; int minutes, from, to; char block[96]; };   /* from/to: часы, -1 — весь день */
static struct prule R[NR];
static int nr;

static int rd_num(const char **p) { int v = 0, any = 0; while (**p >= '0' && **p <= '9') { v = v * 10 + *(*p)++ - '0'; any = 1; } return any ? v : -1; }
static void skip(const char **p) { while (**p == ' ') (*p)++; }
static void word(const char **p, char *out, int max) { int n = 0; skip(p); while (**p && **p != ' ' && **p != '\n') { if (n < max - 1) out[n++] = **p; (*p)++; } out[n] = 0; }

static int save(void);
/* "ИМЯ минуты с по запреты" ("-" — нет запретов) */
static void load(void)
{
    static char t[1024];
    nr = 0;
    int n = fs_ready() ? fs_read_file(RULES, t, sizeof t - 1) : -1;
    if (n < 0 && fs_ready() && kids_mode()) {            /* (3.6) Runix Kids: сразу 2 часа в день, с 7 до 21 — всем, кроме родителя */
        static int seeded;
        if (!seeded) { seeded = 1; memset(&R[0], 0, sizeof R[0]); ksprintf(R[0].user, "*"); R[0].minutes = 120; R[0].from = 7; R[0].to = 21; nr = 1; save(); }
        return;
    }
    if (n <= 0) return;
    t[n] = 0;
    for (const char *p = t; *p && nr < NR; ) {
        struct prule *r = &R[nr];
        memset(r, 0, sizeof *r);
        word(&p, r->user, 16);
        skip(&p); r->minutes = rd_num(&p);
        skip(&p); if (*p == '-' && p[1] == '1') { p += 2; r->from = -1; } else r->from = rd_num(&p);
        skip(&p); if (*p == '-' && p[1] == '1') { p += 2; r->to = -1; } else r->to = rd_num(&p);
        word(&p, r->block, 96);
        if (!strcmp(r->block, "-")) r->block[0] = 0;
        if (r->user[0] && r->minutes >= 0) nr++;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}
static int save(void)
{
    static char t[1024];
    int n = 0;
    for (int i = 0; i < nr; i++) {
        struct prule *r = &R[i];
        if (!r->minutes && r->from < 0 && !r->block[0]) continue;     /* ничего не ограничено — строка не нужна */
        ksprintf(t + n, "%s %d %d %d %s\n", r->user, r->minutes, r->from, r->to, r->block[0] ? r->block : "-");
        n += strlen(t + n);
    }
    int was = user_is_admin();
    fs_set_user(user_uid(), 1);
    int ok = fs_write_file(RULES, t, n);
    if (ok) fs_set_owner(RULES, OWNER_SYSTEM);
    fs_set_user(user_uid(), was);
    return ok;
}
static struct prule *rule_of(const char *user)
{
    struct prule *star = 0;
    for (int i = 0; i < nr; i++) { if (!strcmp(R[i].user, user)) return &R[i]; if (!strcmp(R[i].user, "*")) star = &R[i]; }
    return star && !users_is_admin_name(user) ? star : 0;   /* (3.6) "*" — все, кроме администратора (родителя) */
}

/* сколько минут сегодня уже потрачено (файл: "ИМЯ ГГГГ-ММ-ДД минуты") */
static char use_buf[512];
static void today(char *d) { struct datetime t; rtc_read(&t); ksprintf(d, "%04d-%02d-%02d", t.year, t.month, t.day); }
static int used_get(const char *user)
{
    char d[12]; today(d);
    int n = fs_ready() ? fs_read_file(USE, use_buf, sizeof use_buf - 1) : -1;
    if (n <= 0) return 0;
    use_buf[n] = 0;
    int ul = strlen(user);
    for (const char *p = use_buf; *p; ) {
        if (!memcmp(p, user, ul) && p[ul] == ' ' && !memcmp(p + ul + 1, d, 10)) { const char *q = p + ul + 12; int m = rd_num(&q); return m > 0 ? m : 0; }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}
static void used_set(const char *user, int m)
{
    char d[12]; today(d);
    static char out[512];
    int n = fs_ready() ? fs_read_file(USE, use_buf, sizeof use_buf - 1) : -1;
    if (n < 0) n = 0;
    use_buf[n] = 0;
    int o = 0, ul = strlen(user);
    for (const char *p = use_buf; *p; ) {
        const char *e = p;
        while (*e && *e != '\n') e++;
        int mine = !memcmp(p, user, ul) && p[ul] == ' ';
        int fresh = e - p > ul + 11 && !memcmp(p + ul + 1, d, 10);
        if (!mine && fresh && o + (e - p) + 1 < (int)sizeof out - 40) { memcpy(out + o, p, e - p); o += e - p; out[o++] = '\n'; }   /* чужие за сегодня — оставить, старые дни — выбросить */
        p = *e ? e + 1 : e;
    }
    ksprintf(out + o, "%s %s %d\n", user, d, m);
    o += strlen(out + o);
    int was = user_is_admin();
    fs_set_user(user_uid(), 1);
    if (fs_write_file(USE, out, o)) fs_set_owner(USE, OWNER_SYSTEM);
    fs_set_user(user_uid(), was);
}

/* можно ли этому пользователю войти сейчас. why — причина (для экрана входа) */
int parental_login_ok(const char *user, const char **why)
{
    load();
    struct prule *r = rule_of(user);
    if (!r) return 1;
    struct datetime t; rtc_read(&t);
    if (r->from >= 0 && r->to >= 0 && (t.hour < r->from || t.hour >= r->to)) { *why = "Parents allow the computer only at other hours."; return 0; }
    if (r->minutes > 0 && used_get(user) >= r->minutes) { *why = "Today's computer time is over. See you tomorrow!"; return 0; }
    return 1;
}

/* запрещена ли программа или окно стола (имя без /bin, без учёта больших букв) */
int parental_blocked(const char *name)
{
    if (user_is_admin() || !fs_ready()) return 0;
    load();
    struct prule *r = rule_of(user_name());
    if (!r || !r->block[0]) return 0;
    const char *b = name;
    for (const char *p = name; *p; p++) if (*p == '/') b = p + 1;
    int l = strlen(b);
    if (l > 4 && !strcmp(b + l - 4, ".rux")) l -= 4;     /* (4.5) chess.rux — та же chess */
    for (const char *p = r->block; *p; ) {
        const char *e = p;
        while (*e && *e != ',') e++;
        if (e - p == l) {
            int same = 1;
            for (int i = 0; i < l && same; i++) { char x = p[i], y = b[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; same = x == y; }
            if (same) return 1;
        }
        p = *e ? e + 1 : e;
    }
    return 0;
}

/* раз в секунду (стол) или перед командой (консоль). 1 — время вышло, пора выйти */
static int last_min = -1, warned;
int parental_tick(void)
{
    if (user_is_admin() || !fs_ready()) return 0;
    struct datetime t; rtc_read(&t);
    int now = t.hour * 60 + t.min;
    if (now == last_min) return 0;
    int delta = last_min < 0 ? 0 : now - last_min;
    if (delta < 0) delta = 1;                              /* полночь */
    if (delta > 10) delta = 1;                             /* компьютер спал — не считать */
    last_min = now;
    load();
    struct prule *r = rule_of(user_name());
    if (!r) return 0;
    const char *why;
    if (r->minutes > 0 && delta) {
        int u = used_get(user_name()) + delta;
        used_set(user_name(), u);
        int left = r->minutes - u;
        if (left == 5 && !warned) {
            warned = 1;
            notify(T("5 minutes of computer time left"));
            sound_fx(660, 200);
        }
    }
    return !parental_login_ok(user_name(), &why);
}
void parental_reset(void) { last_min = -1; warned = 0; }

/* экран "время вышло" (стол и консоль) */
void parental_time_up(void)
{
    const char *why = "Today's computer time is over. See you tomorrow!";
    parental_login_ok(user_name(), &why);
    klog("Parental control: time is over, logged out");
    if (vga_is_graphics()) {
        int W = SCREEN_W, H = SCREEN_H;
        gfx_rect(0, 0, W, H, rgb_color(30, 30, 70));
        gfx_text((W - gfx_tw(T("Time is up"))) / 2, H / 2 - 20, T("Time is up"), YELLOW);
        gfx_text((W - gfx_tw(T(why))) / 2, H / 2, T(why), WHITE);
        gfx_show();
        sound_note(523, 200); sound_note(392, 300);
        sleep_ms(5000);
        return;
    }
    set_color(YELLOW, BLACK);
    kprintf("\n%s\n%s\n", Tt("Time is up"), Tt(why));
    shell_set_color(0);
    sleep_ms(3000);
}

static void show(void)
{
    load();
    if (!nr) { kprintf("%s\n", Tt("No limits are set. Example: parent kid time 60")); return; }
    for (int i = 0; i < nr; i++) {
        struct prule *r = &R[i];
        kprintf("%s: ", r->user);
        if (r->minutes) kprintf(Tt("%d min a day (today used %d), "), r->minutes, used_get(r->user));
        else kprintf("%s, ", Tt("no daily limit"));
        if (r->from >= 0) kprintf(Tt("from %d:00 to %d:00, "), r->from, r->to); else kprintf("%s, ", Tt("any hour"));
        kprintf("%s %s\n", Tt("blocked:"), r->block[0] ? r->block : "-");
    }
}

/* parent ИМЯ time|hours|block|unblock|off ЗНАЧЕНИЕ */
void cmd_parent(char *arg)
{
    if (!user_is_admin()) { set_color(LIGHTRED, BLACK); kprintf("%s\n", Tt("Only the administrator (a parent) can change this.")); shell_set_color(0); return; }
    const char *p = arg;
    char who[16], what[12], val[64];
    word(&p, who, 16); word(&p, what, 12); skip(&p);
    int n = 0; while (*p && n < 63) val[n++] = *p++; val[n] = 0;
    if (!who[0]) { show(); return; }
    if (!users_exists(who) || !strcmp(who, "guest")) { set_color(LIGHTRED, BLACK); kprintf("%s\n", Tt("No such user (see users).")); shell_set_color(0); return; }
    if (users_is_admin_name(who)) { set_color(LIGHTRED, BLACK); kprintf("%s\n", Tt("The administrator has no limits.")); shell_set_color(0); return; }
    load();
    struct prule *r = rule_of(who);
    if (!r) {
        if (nr >= NR) { kprintf("Too many users with limits.\n"); return; }
        r = &R[nr++];
        memset(r, 0, sizeof *r);
        memcpy(r->user, who, strlen(who) + 1);
        r->from = r->to = -1;
    }
    const char *v = val;
    if (!strcmp(what, "time")) { int m = rd_num(&v); if (m < 0 || m > 1440) { kprintf("Usage: parent %s time MINUTES (0 - no limit)\n", who); return; } r->minutes = m; }
    else if (!strcmp(what, "hours")) {
        if (!strcmp(val, "any")) r->from = r->to = -1;
        else {
            int a = rd_num(&v); if (*v == '-') v++; int b = rd_num(&v);
            if (a < 0 || b < 0 || a > 23 || b > 24 || a >= b) { kprintf("Usage: parent %s hours 8-21   (or: hours any)\n", who); return; }
            r->from = a; r->to = b;
        }
    }
    else if (!strcmp(what, "block") || !strcmp(what, "unblock")) {
        int bad = !val[0];
        for (const char *q = val; *q; q++) if (*q == ',' || *q == ' ') bad = 1;
        if (bad) { kprintf("Usage: parent %s %s PROGRAM\n", who, what); return; }
        static char nb[96];
        int o = 0, had = 0;
        for (const char *q = r->block; *q; ) {           /* убрать, если уже есть */
            const char *e = q; while (*e && *e != ',') e++;
            int same = (int)strlen(val) == e - q && !memcmp(q, val, e - q);
            if (same) had = 1;
            else if (o + (e - q) + 2 < 96) { if (o) nb[o++] = ','; memcpy(nb + o, q, e - q); o += e - q; }
            q = *e ? e + 1 : e;
        }
        if (what[0] == 'b' && o + (int)strlen(val) + 2 < 96) { if (o) nb[o++] = ','; memcpy(nb + o, val, strlen(val)); o += strlen(val); }
        nb[o] = 0;
        memcpy(r->block, nb, o + 1);
        (void)had;
    }
    else if (!strcmp(what, "off")) { r->minutes = 0; r->from = r->to = -1; r->block[0] = 0; }
    else { kprintf("Usage: parent NAME time 60 | hours 8-21 | block PROGRAM | unblock PROGRAM | off\n"); return; }
    if (!save()) { set_color(LIGHTRED, BLACK); kprintf("Can not write %s.\n", RULES); shell_set_color(0); return; }
    set_color(LIGHTGREEN, BLACK);
    kprintf("%s\n", Tt("Saved."));
    shell_set_color(0);
    show();
}
