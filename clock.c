/* ============================================================
   clock.c — часы, точное время из интернета и будильник.

   Часы компьютера (RTC) идут сами, но понемногу спешат или
   отстают. Точное время берём у сервера времени (NTP, net.c):
   он отвечает временем по Гринвичу (UTC). Чтобы получить
   местное время, нужен часовой пояс. В первый раз вычисляем
   его сами: насколько часы компьютера отличаются от UTC
   (округляем до 15 минут), и запоминаем.

   Будильник — фоновая задача: раз в секунду смотрит на часы,
   а в нужную минуту играет мелодию (пока не нажмут Stop,
   но не дольше минуты). Звонит каждый день.

   Команды: clock, clock sync, clock tz +3, alarm 7:30,
            alarm off, alarm stop. Окно Clock на столе.
   ============================================================ */
#include "runix.h"

static volatile int ringing;
static const char *status = "";

/* ---------------- дата <-> секунды с 1970 года ---------------- */
static int leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

static u32 to_unix(const struct datetime *t)
{
    u32 days = 0;
    for (int y = 1970; y < t->year; y++) days += leap(y) ? 366 : 365;
    for (int m = 1; m < t->month; m++) days += mdays[m - 1] + (m == 2 && leap(t->year));
    days += t->day - 1;
    return days * 86400u + t->hour * 3600 + t->min * 60 + t->sec;
}

static void from_unix(u32 s, struct datetime *t)
{
    u32 days = s / 86400, rem = s % 86400;
    t->hour = rem / 3600; t->min = rem / 60 % 60; t->sec = rem % 60;
    int y = 1970;
    while (days >= (u32)(leap(y) ? 366 : 365)) { days -= leap(y) ? 366 : 365; y++; }
    int m = 1;
    while (days >= (u32)(mdays[m - 1] + (m == 2 && leap(y)))) { days -= mdays[m - 1] + (m == 2 && leap(y)); m++; }
    t->year = y; t->month = m; t->day = days + 1;
}

static int weekday(const struct datetime *t) { return (to_unix(t) / 86400 + 3) % 7; }   /* 0 — понедельник */
static const char *day_names[7] = { "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday" };

/* ---------------- часовой пояс ----------------
   SET_TZ — пояс (четверти часа + 64), SET_TZ_SET: 1 — вычислен сам,
   2 — выбран человеком (город или clock tz). SET_TZ_DST — летнее время. */
const struct city cities[] = {
#include "cities.inc"
};
const int city_count = sizeof(cities) / sizeof(cities[0]);

static int host_q = -999;                    /* пояс Mac, вычисленный при включении (VirtualBox) */
static int tz_quarters(void)
{
    int set = fs_setting_get(SET_TZ_SET);
    if (set == 2) return fs_setting_get(SET_TZ) - 64;
    if (host_q != -999) return host_q;
    return set == 1 ? fs_setting_get(SET_TZ) - 64 : 0;
}

/* день месяца: последнее воскресенье месяца m или n-е воскресенье */
static int sunday(int y, int m, int n)
{
    struct datetime t = { 0, 0, 0, 1, m, y };
    int first = 1 + (6 - weekday(&t) + 7) % 7;               /* weekday: 0 — понедельник, 6 — воскресенье */
    if (n > 0) return first + 7 * (n - 1);
    int dim = mdays[m - 1] + (m == 2 && leap(y)), d = first;
    while (d + 7 <= dim) d += 7;
    return d;
}
static u32 at(int y, int m, int d, int h) { struct datetime t = { 0, 0, h, d, m, y }; return to_unix(&t); }

/* Сейчас (utc) — летнее время? Европа: с последнего воскресенья марта до последнего
   воскресенья октября, 01:00 по Гринвичу. США: со 2-го воскресенья марта до 1-го ноября, 2:00 по местному. */
static int dst_rule(int rule, int q, u32 utc)
{
    if (!rule) return 0;
    struct datetime t;
    from_unix(utc, &t);
    int y = t.year;
    if (rule == 1) return utc >= at(y, 3, sunday(y, 3, 0), 1) && utc < at(y, 10, sunday(y, 10, 0), 1);
    int std = q * 900;
    if (rule == 3)                                   /* юг (Австралия, Новая Зеландия, Чили): с 1-го воскресенья октября по 1-е апреля */
        return utc >= at(y, 10, sunday(y, 10, 1), 2) - std || utc < at(y, 4, sunday(y, 4, 1), 2) - std;
    return utc >= at(y, 3, sunday(y, 3, 2), 2) - std && utc < at(y, 11, sunday(y, 11, 1), 2) - std - 3600;
}
static int dst_now(u32 utc)
{
    int rule = fs_setting_get(SET_TZ_SET) == 2 ? fs_setting_get(SET_TZ_DST) : 0;
    return dst_rule(rule, tz_quarters(), utc);
}
static int offset_now(u32 utc) { return tz_quarters() * 900 + (dst_now(utc) ? 3600 : 0); }
/* сейчас по UTC: часы компьютера идут по местному времени */
u32 clock_utc_now(void)
{
    struct datetime t; rtc_read(&t);
    u32 local = to_unix(&t);
    u32 utc = local - tz_quarters() * 900;
    if (dst_now(utc)) utc -= 3600;
    return utc;
}
int clock_city_offset(int c, u32 utc)
{
    if (c < 0 || c >= city_count) return 0;
    return cities[c].q * 900 + (dst_rule(cities[c].dst, cities[c].q, utc) ? 3600 : 0);
}

static void tz_text(char *s)
{
    int q = tz_quarters(), a = q < 0 ? -q : q;
    if (fs_setting_get(SET_TZ_SET) == 0 && host_q == -999) { ksprintf(s, "time zone: not set yet"); return; }
    int c = fs_setting_get(SET_CITY) - 1;
    char z[16];
    if (a % 4) ksprintf(z, "UTC%c%d:%02d", q < 0 ? '-' : '+', a / 4, a % 4 * 15);
    else ksprintf(z, "UTC%c%d", q < 0 ? '-' : '+', a / 4);
    if (c >= 0 && c < city_count && fs_setting_get(SET_TZ_SET) == 2) ksprintf(s, "%s, %s", cities[c].name, z);
    else ksprintf(s, "%s", z);
}

/* одинаковые слова (большие и маленькие латинские буквы — всё равно) */
static int same_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

int city_version;

/* Выбрать город: пояс, летнее время и город для погоды */
void clock_set_city(int c)
{
    if (c < 0 || c >= city_count) return;
    fs_setting_set(SET_TZ, cities[c].q + 64);
    fs_setting_set(SET_TZ_DST, cities[c].dst);
    fs_setting_set(SET_CITY, c + 1);
    fs_setting_set(SET_TZ_SET, 2);
    fs_write_file("/etc/weather.txt", cities[c].name, strlen(cities[c].name));
    city_version++;                             /* погода: перечитать город */
    clock_host_sync();
}

/* Время Mac (VirtualBox): в первый раз узнаём пояс Mac (часы VM при включении
   идут по местному времени Mac), потом просто ставим точное время — оно
   сбивается, например, когда машину "усыпили" и разбудили. */
void clock_host_sync(void)
{
    u32 utc;
    if (!vmm_host_time(&utc)) { static int said; if (!said) { said = 1; klog("Clock: no time from VirtualBox"); } return; }
    struct datetime now, t;
    rtc_read(&now);
    if (host_q == -999 && fs_setting_get(SET_TZ_SET) != 2) {
        int diff = (int)(to_unix(&now) - utc);
        int q = (diff + (diff >= 0 ? 450 : -450)) / 900;
        if (q >= -48 && q <= 56) host_q = q;
    }
    u32 local = utc + offset_now(utc);
    int d = (int)(to_unix(&now) - local);
    if (d > 1 || d < -1) {
        from_unix(local, &t);
        rtc_write(&t);
        char l[64]; ksprintf(l, "Clock: set to the Mac time (was %d s off)", d); klog(l);
    }
}

/* Сверить часы с интернетом. 1 — получилось; что вышло — в status */
static int sync(void)
{
    static char msg[60];
    status = msg;
    if (!net_up() && !net_init()) { ksprintf(msg, "No network."); return 0; }
    u32 ip = dns_lookup("pool.ntp.org");
    if (!ip) ip = dns_lookup("time.google.com");
    if (!ip) { ksprintf(msg, "Can not find a time server."); return 0; }
    u32 s1900;
    if (!net_ntp(ip, &s1900)) { ksprintf(msg, "The time server did not answer."); return 0; }
    u32 utc = s1900 - 2208988800u;               /* 1900 -> 1970 */
    struct datetime now;
    rtc_read(&now);
    int diff = (int)(to_unix(&now) - utc);        /* часы компьютера минус UTC */
    if (fs_setting_get(SET_TZ_SET) == 0) {        /* пояс ещё не знаем — вычислим (выбранный город не трогаем) */
        int q = (diff + (diff >= 0 ? 450 : -450)) / 900;
        if (q < -48) q = -48;
        if (q > 56) q = 56;
        fs_setting_set(SET_TZ, q + 64);
        fs_setting_set(SET_TZ_SET, 1);
    }
    u32 local = utc + offset_now(utc);
    int drift = (int)(to_unix(&now) - local);
    struct datetime t;
    from_unix(local, &t);
    rtc_write(&t);
    if (drift == 0) ksprintf(msg, "Synced: the clock was exact.");
    else ksprintf(msg, "Synced: the clock was %d s %s.", drift < 0 ? -drift : drift, drift < 0 ? "slow" : "fast");
    return 1;
}

int clock_sync(void) { int r = sync(); status = ""; return r; }      /* тихо: установка, погода на столе, сервер */
void clock_add(int min)                      /* (4.7) подвинуть часы руками (дата тоже перейдёт) */
{
    struct datetime t;
    rtc_read(&t);
    from_unix(to_unix(&t) + min * 60, &t);
    rtc_write(&t);
}
static const struct { u8 x, y; signed char min; const char *s; } adj[4] = { { 8, 5, 60, "+1h" }, { 8, 20, -60, "-1h" }, { 250, 5, 1, "+1m" }, { 250, 20, -1, "-1m" } };

/* ---------------- будильник ----------------
   (4.4) Четыре будильника: время, дни недели (ни одного — один раз),
   мелодия. Хранятся в /etc/alarms. "Отложить" — ещё раз через 5 минут. */
int clock_ringing(void) { return ringing; }
#define NAL 4
struct alarm { u8 on, h, m, days, tune; };
static struct alarm al[NAL];
static int al_loaded, snooze_min = -1, ring_tune, ring_alarm;
static const char *tune_names[4] = { "Bell", "Birds", "Calm", "Parade" };
static const short tunes[4][16] = {
    { 880, 0, 880, 0, 1175, 0, 880, 0 },                                            /* звонок (как раньше) */
    { 2093, 2349, 0, 2637, 2093, 0, 0, 0, 2349, 2637, 2794, 0, 0, 0, 0, 0 },          /* птички */
    { 523, 659, 784, 0, 659, 784, 1047, 0, 0, 0 },                                    /* спокойная */
    { 392, 392, 523, 0, 392, 523, 659, 0, 523, 659, 784, 784, 0, 0 },                 /* марш */
};
static const u8 tune_len[4] = { 8, 16, 10, 14 };
static void al_save(void)
{
    u8 b[4 + NAL * 5];
    memcpy(b, "RAL1", 4);
    memcpy(b + 4, al, sizeof al);
    fs_write_file("/etc/alarms", b, sizeof b);
}
static void al_load(void)
{
    if (al_loaded) return;
    u8 b[4 + NAL * 5];
    al_loaded = 1;
    if (fs_read_file("/etc/alarms", b, sizeof b) == (int)sizeof b && !memcmp(b, "RAL1", 4)) { memcpy(al, b + 4, sizeof al); return; }
    for (int i = 0; i < NAL; i++) { al[i].h = 7 + i; al[i].m = 0; al[i].days = 0x1F; }   /* по будням */
    al[0].on = fs_setting_get(SET_ALARM_ON) == 1;                  /* старый будильник (до 4.4) */
    al[0].h = fs_setting_get(SET_ALARM_H) % 24; al[0].m = fs_setting_get(SET_ALARM_M) % 60; al[0].days = 0x7F;
}
static int al_any(void) { al_load(); for (int i = 0; i < NAL; i++) if (al[i].on) return 1; return snooze_min >= 0; }
/* ближайший будильник — текстом ("Пн 07:30") */
void clock_alarm_text(char *s)
{
    struct datetime t;
    rtc_read(&t);
    al_load();
    int wd = weekday(&t), now = t.hour * 60 + t.min, best = 1 << 30;
    for (int i = 0; i < NAL; i++) {
        if (!al[i].on) continue;
        for (int d = 0; d < 8; d++) {
            int w = (wd + d) % 7, at = d * 1440 + al[i].h * 60 + al[i].m - now;
            if (at <= 0 || (al[i].days && !(al[i].days >> w & 1))) continue;
            if (at < best) { best = at; ksprintf(s, "%s: %s %02d:%02d", T("Alarm"), T(day_names[w]), al[i].h, al[i].m); }
            break;
        }
    }
    if (best == 1 << 30) ksprintf(s, "%s: %s", T("Alarm"), T("Off"));
}

/* ---------- секундомер и таймер ---------- */
static int clk_tab;                         /* вкладка: 0 часы, 1 секундомер, 2 таймер */
static int sw_run;                          /* секундомер идёт */
static u32 sw_start, sw_acc;                /* когда пустили; сколько тиков накоплено до паузы */
static u32 sw_laps[4];
static int sw_nlaps;
static volatile int tm_run;                 /* таймер идёт */
static volatile u32 tm_end;                 /* когда зазвонить (тик) */
static int tm_set = 300, tm_left;           /* на сколько секунд поставлен; остаток на паузе */
static int timer_rang;                      /* звонок — от таймера (не от будильника) */

static u32 sw_ticks(void) { return sw_acc + (sw_run ? timer_ticks() - sw_start : 0); }
static int tm_remaining(void)
{
    if (!tm_run) return tm_left;
    int r = (int)(tm_end - timer_ticks());
    return r > 0 ? (r + TIMER_HZ - 1) / TIMER_HZ : 0;
}
int clock_fast(void) { return sw_run || tm_run; }    /* окну часов нужна частая перерисовка */

static void ring(const char *msg)
{
    ringing = 1;
    notify(msg);
    if (!vga_is_graphics()) {
        set_color(YELLOW, BLACK);
        kprintf("\n*** %s ***  (type: alarm stop)\n", msg);
        set_color(LIGHTGRAY, BLACK);
    }
    desk_redraw();
    const short *tune = tunes[ring_tune & 3];
    int tl = tune_len[ring_tune & 3];
    for (int i = 0; ringing && i < 160; i++) {           /* до минуты */
        if (tune[i % tl]) sound_fx(tune[i % tl], 180); else sleep_ms(120);
        sleep_ms(200);
    }
    ringing = 0;
    timer_rang = 0;
    desk_redraw();
}

static void alarm_task(void)
{
    int rung_min = -1;
    for (;;) {
        sleep_ms(tm_run ? 100 : 1000);
        static u32 last_sync;
        if (timer_ticks() - last_sync >= 60 * TIMER_HZ) { last_sync = timer_ticks(); clock_host_sync(); }    /* раз в минуту (после "сна" машины часы отстают) */
        if (!vga_is_graphics() && power_button()) { kprintf("\nPower button: shutting down...\n"); sleep_ms(500); shutdown(); }
        if (tm_run && (int)(tm_end - timer_ticks()) <= 0) {     /* таймер дошёл до нуля */
            tm_run = 0; tm_left = 0; timer_rang = 1;
            ring("Timer: time is up!");
            continue;
        }
        if (!al_any()) { rung_min = -1; continue; }
        struct datetime t;
        rtc_read(&t);
        int now = t.hour * 60 + t.min, wd = weekday(&t), hit = -1;
        if (rung_min == now) continue;            /* в эту минуту уже звонили */
        if (snooze_min == now) { snooze_min = -1; hit = ring_alarm; }
        for (int i = 0; i < NAL && hit < 0; i++)
            if (al[i].on && al[i].h * 60 + al[i].m == now && (!al[i].days || (al[i].days >> wd & 1))) {
                hit = i;
                if (!al[i].days) { al[i].on = 0; al_save(); }   /* "один раз" */
            }
        if (hit < 0) continue;
        rung_min = now;
        ring_alarm = hit; ring_tune = al[hit].tune;
        char nm[40];
        ksprintf(nm, "ALARM %02d:%02d!", t.hour, t.min);
        ring(nm);
    }
}

void clock_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    clock_host_sync();                          /* в VirtualBox — точное время Mac */
    task_create("alarm", alarm_task);
}

/* ---------------- команды ---------------- */
void cmd_clock(char *arg)
{
    char tz[32];
    if (strcmp(arg, "sync") == 0) {
        kprintf("Asking a time server (pool.ntp.org)...\n");
        int ok = sync();
        shell_set_color(ok ? LIGHTGREEN : LIGHTRED);
        kprintf("%s\n", status);
        shell_set_color(0);
    } else if (memcmp(arg, "tz ", 3) == 0) {     /* clock tz +3   clock tz -5   clock tz +5:30 */
        const char *p = arg + 3;
        while (*p == ' ') p++;
        int neg = *p == '-';
        if (*p == '+' || *p == '-') p++;
        int h = 0, m = 0;
        while (*p >= '0' && *p <= '9') h = h * 10 + *p++ - '0';
        if (*p == ':') { p++; while (*p >= '0' && *p <= '9') m = m * 10 + *p++ - '0'; }
        int q = h * 4 + m / 15;
        if (h > 14 || m > 59) { kprintf("Usage: clock tz +3   (hours from UTC, like +5:30 or -8)\n"); return; }
        fs_setting_set(SET_TZ, (neg ? -q : q) + 64);
        fs_setting_set(SET_TZ_SET, 2);
        fs_setting_set(SET_TZ_DST, 0);
        fs_setting_set(SET_CITY, 0);
        clock_host_sync();
        kprintf("Time zone saved (no summer time). Or choose a city: clock city\n");
        return;
    } else if (!strcmp(arg, "city") || !memcmp(arg, "city ", 5)) {     /* clock city Kyiv */
        const char *p = arg[4] ? arg + 5 : "";
        while (*p == ' ') p++;
        for (int i = 0; *p && i < city_count; i++)
            if (same_ci(cities[i].name, p)) {
                clock_set_city(i);
                tz_text(tz);
                kprintf("City: %s (%s). Time zone: %s%s\n", cities[i].name, cities[i].country, tz, cities[i].dst ? ", with summer time" : "");
                return;
            }
        kprintf("Cities: ");
        for (int i = 0; i < city_count; i++) kprintf("%s%s", cities[i].name, i < city_count - 1 ? ", " : "\n");
        kprintf("Usage: clock city Kyiv\n");
        return;
    } else if (arg[0]) { kprintf("Usage: clock | clock sync | clock tz +3 | clock city Kyiv\n"); return; }
    struct datetime t;
    rtc_read(&t);
    tz_text(tz);
    kprintf("%s, %02d.%02d.%d   %02d:%02d:%02d   (%s)\n", day_names[weekday(&t)], t.day, t.month, t.year,
            t.hour, t.min, t.sec, tz);
    if (fs_setting_get(SET_ALARM_ON) == 1)
        kprintf("Alarm: %02d:%02d, every day\n", fs_setting_get(SET_ALARM_H), fs_setting_get(SET_ALARM_M));
    else kprintf("Alarm: off   (set it: alarm 7:30)\n");
}

void cmd_alarm(char *arg)
{
    if (strcmp(arg, "stop") == 0) { ringing = 0; kprintf("Alarm stopped.\n"); return; }
    al_load();
    if (strcmp(arg, "off") == 0) { ringing = 0; snooze_min = -1; for (int i = 0; i < NAL; i++) al[i].on = 0; al_save(); fs_setting_set(SET_ALARM_ON, 0); kprintf("Alarm is off.\n"); return; }
    const char *p = arg;
    int h = 0, m = 0, digits = 0;
    while (*p >= '0' && *p <= '9') { h = h * 10 + *p++ - '0'; digits++; }
    if (*p == ':' || *p == '.') { p++; while (*p >= '0' && *p <= '9') m = m * 10 + *p++ - '0'; }
    if (!digits || h > 23 || m > 59 || *p) { kprintf("Usage: alarm 7:30 | alarm off | alarm stop\n"); return; }
    fs_setting_set(SET_ALARM_H, h);
    fs_setting_set(SET_ALARM_M, m);
    fs_setting_set(SET_ALARM_ON, 1);
    al[0].on = 1; al[0].h = h; al[0].m = m; al[0].days = 0x7F; al_save();   /* (4.4) первый из четырёх */
    clock_start();
    kprintf("Alarm set for %02d:%02d (every day). alarm off - switch it off.\n", h, m);
}

/* ---------------- окно Clock ---------------- */
static void big_text(int x, int y, const char *s, int scale, u8 c)
{
    for (; *s; s++, x += 8 * scale) {
        const u8 *f = (const u8 *)FONT_ADDR + (u8)*s * 8;
        for (int j = 0; j < 8; j++)
            for (int i = 0; i < 8; i++)
                if (f[j] & (0x80 >> i)) gfx_rect(x + i * scale, y + j * scale, scale, scale, c);
    }
}

static void cbutton(int x, int y, int w, const char *s, u8 bg)
{
    gfx_rect(x, y, w, 13, bg);
    s = T(s);                                       /* по-русски длина другая — центруем перевод */
    gfx_text(x + (w - gfx_tw(s)) / 2, y + 3, s, WHITE);
}

static int in(int px, int py, int x, int y, int w, int h) { return px >= x && py >= y && px < x + w && py < y + h; }

static void ring_buttons(int x, int y)          /* (4.4) звонит: "Стоп" и "Отложить" */
{
    if (timer_rang) { cbutton(x + 6, y, 284, "TIMER!  Click here to stop", RED); return; }
    cbutton(x + 6, y, 140, "Stop", RED);
    cbutton(x + 150, y, 140, "Snooze 5 min", BLUE);
}
static void clock_main_draw(int x, int y, int w, int h)
{
    (void)h;
    struct datetime t;
    char s[48];
    rtc_read(&t);
    gfx_rect(x + 4, y + 3, w - 8, 32, BLACK);
    ksprintf(s, "%02d:%02d:%02d", t.hour, t.min, t.sec);
    big_text(x + (w - 8 * 24) / 2, y + 7, s, 3, ringing && t.sec % 2 ? LIGHTRED : LIGHTGREEN);
    for (int i = 0; i < 4; i++) cbutton(x + adj[i].x, y + adj[i].y, 40, adj[i].s, DARKGRAY);
    ksprintf(s, "%s, %02d.%02d.%d", day_names[weekday(&t)], t.day, t.month, t.year);
    gfx_text(x + 6, y + 40, s, BLACK);
    tz_text(s);
    gfx_text(x + 6, y + 51, s, DARKGRAY);
    cbutton(x + 190, y + 47, 100, "Sync time", BLUE);
    gfx_text(x + 6, y + 66, status, status[0] == 'S' ? GREEN : RED);
    if (!status[0]) cbutton(x + 190, y + 63, 100, "City", BLUE);
    /* будильник (4.4: все четыре — на вкладке "Будильники") */
    clock_alarm_text(s);
    gfx_text(x + 6, y + 84, s, BLACK);
    cbutton(x + 190, y + 81, 100, "Alarms", BLUE);
    if (ringing) ring_buttons(x, y + 99);
}

/* Кнопка "Город": меню стран, потом городов */
static void choose_city_menu(void)
{
    static const char *countries[48], *names[28];
    int nc = 0;
    for (int i = 0; i < city_count && nc < 48; i++) {
        int seen = 0;
        for (int k = 0; k < nc; k++) if (!strcmp(countries[k], cities[i].country)) seen = 1;
        if (!seen) countries[nc++] = cities[i].country;
    }
    int c = desk_menu(countries, nc, 40, 0);
    if (c < 0) return;
    int idx[28], n = 0;
    for (int i = 0; i < city_count && n < 28; i++)
        if (!strcmp(cities[i].country, countries[c])) { idx[n] = i; names[n++] = cities[i].name; }
    int k = n == 1 ? 0 : desk_menu(names, n, 60, 20);
    if (k < 0) return;
    clock_set_city(idx[k]);
    static char msg[48];
    ksprintf(msg, "%s: %s", T("City"), cities[idx[k]].name);
    notify(msg);
    desk_redraw(); desk_flush();
    weather_widget_refresh();                   /* погода — для нового города */
}

static void clock_main_click(int x, int y)
{
    for (int i = 0; i < 4; i++) if (in(x, y, adj[i].x, adj[i].y, 40, 13)) clock_add(adj[i].min);
    if (!status[0] && in(x, y, 190, 63, 100, 13)) { choose_city_menu(); desk_redraw(); return; }
    if (in(x, y, 190, 47, 100, 13)) {
        status = "Asking a time server...";
        desk_redraw(); desk_flush();
        sync();
    }
    if (in(x, y, 190, 81, 100, 13)) clk_tab = 3;
    desk_redraw();
}

static void fmt_time(char *s, u32 ticks)       /* мм:сс.сс */
{
    u32 cs = ticks * (100 / TIMER_HZ);
    ksprintf(s, "%02u:%02u.%02u", cs / 6000 % 100, cs / 100 % 60, cs % 100);
}

void clock_draw(int x, int y, int w, int h)
{
    static const char *tabs[4] = { "Clock", "Stopwatch", "Timer", "Alarms" };
    for (int i = 0; i < 4; i++) {
        int tx = x + 2 + i * 74;
        gfx_rect(tx, y + 2, 72, 13, i == clk_tab ? WHITE : DARKGRAY);
        const char *t = T(tabs[i]);
        gfx_text_fit(tx + 3 + (gfx_tw(t) < 66 ? (66 - gfx_tw(t)) / 2 : 0), y + 5, tabs[i], i == clk_tab ? BLUE : WHITE, 66, 0);
    }
    int cy = y + 18;
    char s[32];
    if (clk_tab == 0) { clock_main_draw(x, cy, w, h - 18); return; }
    if (ringing) ring_buttons(x, cy + 114);
    if (clk_tab == 3) {                                     /* (4.4) будильники */
        static const char *dn[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
        al_load();
        for (int i = 0; i < NAL; i++) {
            int ry = cy + 3 + i * 28;
            struct alarm *a = &al[i];
            cbutton(x + 4, ry, 28, a->on ? "On" : "Off", a->on ? GREEN : DARKGRAY);
            cbutton(x + 38, ry, 12, "<", BLUE);
            ksprintf(s, "%02d", a->h); gfx_text(x + 53, ry + 3, s, a->on ? BLUE : DARKGRAY);
            cbutton(x + 71, ry, 12, ">", BLUE);
            gfx_text(x + 85, ry + 3, ":", BLACK);
            cbutton(x + 92, ry, 12, "<", BLUE);
            ksprintf(s, "%02d", a->m); gfx_text(x + 107, ry + 3, s, a->on ? BLUE : DARKGRAY);
            cbutton(x + 125, ry, 12, ">", BLUE);
            cbutton(x + 150, ry, 12, "<", BLUE);
            gfx_text_fit(x + 166, ry + 3, tune_names[a->tune & 3], BLACK, 104, 0);
            cbutton(x + 276, ry, 12, ">", BLUE);
            for (int d = 0; d < 7; d++) cbutton(x + 38 + d * 26, ry + 14, 24, dn[d], a->days >> d & 1 ? BLUE : DARKGRAY);
            if (!a->days) gfx_text(x + 222, ry + 17, T("once"), DARKGRAY);
        }
        return;
    }
    gfx_rect(x + 4, cy + 3, w - 8, 32, BLACK);
    if (clk_tab == 1) {                                     /* секундомер */
        fmt_time(s, sw_ticks());
        big_text(x + (w - 8 * 24) / 2, cy + 7, s, 3, sw_run ? LIGHTGREEN : YELLOW);
        cbutton(x + 6, cy + 42, 70, sw_run ? "Stop" : "Start", sw_run ? RED : GREEN);
        cbutton(x + 82, cy + 42, 70, "Lap", BLUE);
        cbutton(x + 158, cy + 42, 70, "Reset", DARKGRAY);
        for (int i = 0; i < sw_nlaps; i++) {
            char l[40], t[16];
            fmt_time(t, sw_laps[i]);
            ksprintf(l, "%s %d:  %s", T("Lap"), i + 1, t);
            gfx_text(x + 10, cy + 62 + i * 10, l, BLACK);
        }
        if (!sw_nlaps) gfx_text(x + 6, cy + 64, T("Space - start/stop, L - lap"), DARKGRAY);
    } else {                                                /* таймер */
        int r = tm_run ? tm_remaining() : (tm_left ? tm_left : tm_set);
        ksprintf(s, "%02d:%02d", r / 60, r % 60);
        big_text(x + (w - 5 * 24) / 2, cy + 7, s, 3, tm_run ? LIGHTGREEN : r == 0 ? LIGHTRED : YELLOW);
        gfx_text(x + 6, cy + 45, T("Minutes"), BLACK);
        cbutton(x + 90, cy + 42, 14, "<", BLUE); cbutton(x + 108, cy + 42, 14, ">", BLUE);
        gfx_text(x + 6, cy + 61, T("Seconds"), BLACK);
        cbutton(x + 90, cy + 58, 14, "<", BLUE); cbutton(x + 108, cy + 58, 14, ">", BLUE);
        cbutton(x + 140, cy + 42, 88, tm_run ? "Pause" : "Start", tm_run ? RED : GREEN);
        cbutton(x + 140, cy + 58, 88, "Reset", DARKGRAY);
        if (!ringing) gfx_text(x + 6, cy + 80, T("Rings even if closed."), DARKGRAY);
    }
}

static void sw_toggle(void)
{
    if (sw_run) { sw_acc += timer_ticks() - sw_start; sw_run = 0; }
    else { sw_start = timer_ticks(); sw_run = 1; }
}
static void sw_lap(void)
{
    if (sw_nlaps == 4) { memmove(sw_laps, sw_laps + 1, 3 * sizeof(u32)); sw_nlaps = 3; }
    sw_laps[sw_nlaps++] = sw_ticks();
}
static void tm_toggle(void)
{
    if (tm_run) { tm_left = tm_remaining(); tm_run = 0; return; }
    int secs = tm_left ? tm_left : tm_set;
    if (secs <= 0) return;
    tm_end = timer_ticks() + secs * TIMER_HZ;
    tm_left = 0;
    tm_run = 1;
}

void clock_click(int x, int y)
{
    int cy = 18;
    if (ringing) {                                               /* любой щелчок — тише! */
        if (!timer_rang && in(x, y, 150, clk_tab == 0 ? cy + 99 : cy + 114, 140, 13)) {
            struct datetime t; rtc_read(&t);                     /* (4.4) отложить на 5 минут */
            snooze_min = (t.hour * 60 + t.min + 5) % 1440;
            notify(T("The alarm will ring again in 5 minutes."));
        }
        ringing = 0; desk_redraw(); return;
    }
    for (int i = 0; i < 4; i++)
        if (in(x, y, 2 + i * 74, 2, 72, 13)) { clk_tab = i; desk_redraw(); return; }
    if (clk_tab == 3) {                                          /* (4.4) будильники */
        al_load();
        for (int i = 0; i < NAL; i++) {
            int ry = cy + 3 + i * 28;
            struct alarm *a = &al[i];
            int ch = 1;
            if (in(x, y, 4, ry, 28, 13)) a->on = !a->on;
            else if (in(x, y, 38, ry, 12, 13)) a->h = (a->h + 23) % 24;
            else if (in(x, y, 71, ry, 12, 13)) a->h = (a->h + 1) % 24;
            else if (in(x, y, 92, ry, 12, 13)) a->m = (a->m + 55) % 60;      /* минуты — по пять */
            else if (in(x, y, 125, ry, 12, 13)) a->m = (a->m + 5) % 60;
            else if (in(x, y, 150, ry, 12, 13) || in(x, y, 276, ry, 12, 13)) {
                a->tune = (a->tune + (x > 200 ? 1 : 3)) & 3;
                const short *tn = tunes[a->tune];                        /* послушать начало */
                for (int k = 0; k < 4; k++) { if (tn[k]) sound_fx(tn[k], 150); sleep_ms(170); }
            } else if (y >= ry + 14 && y < ry + 27 && x >= 38 && x < 38 + 7 * 26) a->days ^= 1 << ((x - 38) / 26);
            else ch = 0;
            if (ch) { if (x >= 38 && x < 140 && y < ry + 13) a->on = 1; al_save(); clock_start(); desk_redraw(); return; }   /* время поменяли — значит, включить */
        }
        return;
    }
    if (clk_tab == 0) { clock_main_click(x, y - cy); return; }
    if (clk_tab == 1) {
        if (in(x, y, 6, cy + 42, 70, 13)) sw_toggle();
        if (in(x, y, 82, cy + 42, 70, 13)) sw_lap();
        if (in(x, y, 158, cy + 42, 70, 13)) { sw_run = 0; sw_acc = 0; sw_nlaps = 0; }
    } else {
        if (!tm_run && !tm_left) {                          /* ставить время — только пока стоит */
            if (in(x, y, 90, cy + 42, 14, 13) && tm_set >= 60) tm_set -= 60;
            if (in(x, y, 108, cy + 42, 14, 13) && tm_set < 99 * 60) tm_set += 60;
            if (in(x, y, 90, cy + 58, 14, 13) && tm_set >= 10) tm_set -= 10;
            if (in(x, y, 108, cy + 58, 14, 13) && tm_set < 99 * 60) tm_set += 10;
        }
        if (in(x, y, 140, cy + 42, 88, 13)) tm_toggle();
        if (in(x, y, 140, cy + 58, 88, 13)) { tm_run = 0; tm_left = 0; }
    }
    desk_redraw();
}

int clock_key(int k)
{
    if (!ringing) {
        if (k == '\t') { clk_tab = (clk_tab + 1) % 4; desk_redraw(); return 1; }    /* Tab — следующая вкладка */
        if (clk_tab == 1 && k == ' ') { sw_toggle(); desk_redraw(); return 1; }
        if (clk_tab == 1 && (k == 'l' || k == 'L')) { sw_lap(); desk_redraw(); return 1; }
        if (clk_tab == 1 && (k == 'r' || k == 'R')) { sw_run = 0; sw_acc = 0; sw_nlaps = 0; desk_redraw(); return 1; }
        if (clk_tab == 2 && k == ' ') { tm_toggle(); desk_redraw(); return 1; }
        if (clk_tab == 2 && (k == 'r' || k == 'R')) { tm_run = 0; tm_left = 0; desk_redraw(); return 1; }
        if (clk_tab == 2 && !tm_run && !tm_left && (k == '+' || k == '=')) { if (tm_set < 99 * 60) tm_set += 60; desk_redraw(); return 1; }
        if (clk_tab == 2 && !tm_run && !tm_left && k == '-') { if (tm_set >= 60) tm_set -= 60; desk_redraw(); return 1; }
        return 0;
    }
    ringing = 0;                                  /* любая клавиша останавливает звонок */
    desk_redraw();
    return 1;
}
