/* ============================================================
   weather.c — окно "Погода" (в модуле /sys/ext.bin).

   Спрашиваем у сайта wttr.in по HTTPS ответ в формате JSON:
     https://wttr.in/ГОРОД?format=j1&lang=ru
   и вынимаем из него нужные числа: температуру, ветер,
   влажность, описание и прогноз на 3 дня. JSON — это текст вида
   "temp_C":"5", поэтому ищем ключ и берём значение после него.
   Город хранится в /etc/weather.txt. Пустой город — wttr.in
   сам угадает место по адресу в интернете.
   ============================================================ */
#include "runix.h"

int web_fetch(const char *u, u8 **data);        /* web.c: скачать (до 256 КБ) */

static char city[40];
static int  loaded, failed, city_read;
static char err[60];
static char area[40], desc[48], temp[8], feels[8], hum[8], wind[8], wdir[8], press[8];
static int  code;
static struct { char date[12], max[6], min[6]; int code; } days[3];
static int  ndays;
static u32  when;
static int  busy;                               /* идёт загрузка: окно рисуется, но второй раз не грузим */

/* "ключ": значение — где начинается значение (или 0) */
static const char *jfind(const char *p, const char *end, const char *key)
{
    int kl = strlen(key);
    for (; p + kl + 3 < end; p++)
        if (p[0] == '"' && !memcmp(p + 1, key, kl) && p[kl + 1] == '"' && p[kl + 2] == ':') return p + kl + 3;
    return 0;
}

/* значение: "текст" или [{"value":"текст"}] */
static void jstr(const char *p, const char *end, char *out, int max)
{
    out[0] = 0;
    if (!p) return;
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t' || *p == '[' || *p == '{')) {
        if (*p == '{') { const char *v = jfind(p, end, "value"); if (!v) return; p = v; continue; }
        p++;
    }
    if (p >= end || *p != '"') return;
    p++;
    int n = 0;
    while (p < end && *p != '"' && n < max - 1) {
        u8 c = *p;
        if ((c == 0xD0 || c == 0xD1) && p + 1 < end) { out[n++] = (char)cyr_from_utf8(c, (u8)p[1]); p += 2; continue; }
        if (c >= 0x80) { p++; continue; }                   /* прочие значки (°, стрелки) — пропускаем */
        out[n++] = c; p++;
    }
    out[n] = 0;
}

static int jint(const char *p, const char *end)
{
    char s[12];
    jstr(p, end, s, sizeof(s));
    int ok;
    return atoi(s, &ok);
}

/* Наши буквы -> адрес: латиница как есть, кириллица -> %D0%9C... */
static void url_city(char *out)
{
    int n = 0;
    for (const u8 *p = (const u8 *)city; *p && n < 150; p++) {
        if (letter_key(*p)) {
            int cp = code_to_cp(*p);
            static const char hx[] = "0123456789ABCDEF";
            u8 b1 = 0xC0 | (cp >> 6), b2 = 0x80 | (cp & 0x3F);
            out[n++] = '%'; out[n++] = hx[b1 >> 4]; out[n++] = hx[b1 & 15];
            out[n++] = '%'; out[n++] = hx[b2 >> 4]; out[n++] = hx[b2 & 15];
        } else if (*p == ' ') out[n++] = '+';
        else if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-') out[n++] = *p;
    }
    out[n] = 0;
}

static void load_city(void)
{
    static int seen_version;
    if (seen_version != city_version) { seen_version = city_version; city_read = 0; loaded = 0; }   /* выбрали другой город */
    if (city_read) return;
    city_read = 1;
    int n = fs_read_file("/etc/weather.txt", city, sizeof(city) - 1);
    if (n < 0) n = 0;
    city[n] = 0;
    while (n && (city[n - 1] == '\n' || city[n - 1] == ' ')) city[--n] = 0;
}

static u32 sync_at;                                         /* когда снова сверить часы (0 — сейчас) */
static int deg10(const char *p, const char *end)            /* "50.433" -> 504, "-0.1" -> -1 */
{
    char s[14]; jstr(p, end, s, sizeof(s));
    int i = s[0] == '-', v = 0;
    for (; s[i] >= '0' && s[i] <= '9'; i++) v = v * 10 + s[i] - '0';
    v = v * 10 + (s[i] == '.' && s[i + 1] >= '0' && s[i + 1] <= '9' ? s[i + 1] - '0' : 0);
    return s[0] == '-' ? -v : v;
}
/* (4.7) город не выбирали: сайт погоды сам определил место — взять пояс ближайшего города */
static void zone_from_place(const char *na, const char *end)
{
    u32 utc;
    if (!na || city[0] || fs_setting_get(SET_TZ_SET) == 2 || vmm_host_time(&utc)) return;
    const char *la = jfind(na, end, "latitude"), *lo = jfind(na, end, "longitude");
    if (!la || !lo) return;
    int c = nearest_city(deg10(la, end), deg10(lo, end));
    fs_setting_set(SET_TZ, cities[c].q + 64);
    fs_setting_set(SET_TZ_DST, cities[c].dst);
    fs_setting_set(SET_CITY, c + 1);
    fs_setting_set(SET_TZ_SET, 2);
    sync_at = 0;
}

static void refresh(void)
{
    char c[160], u[220];
    url_city(c);
    ksprintf(u, "https://wttr.in/%s?format=j1&lang=%s", c, lang_is_ru() ? "ru" : "en");
    ksprintf(err, "Loading...");
    busy = 1;
    loaded = 0; failed = 0;
    desk_redraw(); desk_flush();
    u8 *d;
    int n = web_fetch(u, &d);
    busy = 0;
    loaded = 0; failed = 1;
    if (n <= 0) { ksprintf(err, "No answer from wttr.in"); return; }
    const char *s = (const char *)d, *end = s + n;
    const char *cur = jfind(s, end, "current_condition");
    if (!cur) { ksprintf(err, "Unknown city?"); return; }
    const char *wa = jfind(s, end, "weather");
    const char *ce = wa ? wa : end;
    jstr(jfind(cur, ce, "temp_C"), ce, temp, sizeof(temp));
    jstr(jfind(cur, ce, "FeelsLikeC"), ce, feels, sizeof(feels));
    jstr(jfind(cur, ce, "humidity"), ce, hum, sizeof(hum));
    jstr(jfind(cur, ce, "windspeedKmph"), ce, wind, sizeof(wind));
    jstr(jfind(cur, ce, "winddir16Point"), ce, wdir, sizeof(wdir));
    jstr(jfind(cur, ce, "pressure"), ce, press, sizeof(press));
    code = jint(jfind(cur, ce, "weatherCode"), ce);
    const char *dl = lang_is_ru() ? jfind(cur, ce, "lang_ru") : 0;
    jstr(dl ? dl : jfind(cur, ce, "weatherDesc"), ce, desc, sizeof(desc));
    const char *na = jfind(s, end, "nearest_area");
    jstr(na ? jfind(na, end, "areaName") : 0, end, area, sizeof(area));
    zone_from_place(na, end);
    ndays = 0;
    const char *p = wa;
    while (p && ndays < 3) {
        const char *dt = jfind(p, end, "date");
        if (!dt) break;
        const char *next = jfind(dt, end, "date");
        const char *de = next ? next : end;
        jstr(dt, de, days[ndays].date, sizeof(days[0].date));
        jstr(jfind(dt, de, "maxtempC"), de, days[ndays].max, sizeof(days[0].max));
        jstr(jfind(dt, de, "mintempC"), de, days[ndays].min, sizeof(days[0].min));
        const char *wc = dt;                       /* погода в полдень: 5-й час из 8 */
        for (int k = 0; k < 5 && wc; k++) { const char *f = jfind(wc, de, "weatherCode"); if (f) wc = f; else break; }
        days[ndays].code = wc ? jint(wc, de) : 113;
        ndays++;
        p = next ? next - 7 : end;                 /* следующий день: с его ключа "date" */
    }
    loaded = 1; failed = 0; err[0] = 0;
    when = timer_ticks();
}

/* Картинка погоды по коду wttr.in: солнце, облака, дождь, снег, гроза */
static void picture(int x, int y, int s, int c)
{
    int sun = c == 113 || c == 116, cloud = c != 113;
    int rain = (c >= 176 && c <= 185) || (c >= 263 && c <= 314) || (c >= 353 && c <= 359) || c == 386 || c == 389;
    int snow = c == 179 || c == 227 || c == 230 || (c >= 320 && c <= 350) || (c >= 362 && c <= 377) || c == 392 || c == 395;
    int storm = c == 200 || c >= 386;
    if (sun) { gfx_disc(x + s * 5 / 8, y + s * 3 / 8, s / 4, YELLOW); }
    if (cloud) {
        u8 cc = (rain || snow || storm) ? DARKGRAY : (c == 116 ? WHITE : LIGHTGRAY);
        gfx_disc(x + s * 3 / 8, y + s / 2, s / 5, cc);
        gfx_disc(x + s * 5 / 8, y + s * 7 / 16, s / 4, cc);
        gfx_rect(x + s / 5, y + s / 2, s * 3 / 5, s / 5, cc);
    }
    if (rain) for (int i = 0; i < 4; i++) gfx_line(x + s / 4 + i * s / 7, y + s * 3 / 4, x + s / 4 + i * s / 7 - 2, y + s * 7 / 8, LIGHTBLUE);
    if (snow) for (int i = 0; i < 4; i++) gfx_disc(x + s / 4 + i * s / 7, y + s * 13 / 16, 1, WHITE);
    if (storm) { gfx_line(x + s / 2, y + s * 2 / 3, x + s * 2 / 5, y + s * 7 / 8, YELLOW); gfx_line(x + s / 2 + 1, y + s * 2 / 3, x + s * 2 / 5 + 1, y + s * 7 / 8, YELLOW); }
}

/* ---------- виджет на столе: погода и курс валют ----------
   Стол зовёт weather_widget_refresh() раз в 30 минут (и по щелчку),
   а weather_widget_draw() — когда рисует виджеты. */
static char money[56];                 /* (3.4) две суммы по 24 + пробелы */
static const char *strstr_ci(const char *s, const char *w)    /* найти w в s (маленькие/большие латинские — всё равно) */
{
    int n = strlen(w);
    for (; *s; s++) {
        int k = 0;
        while (k < n && s[k] && (s[k] | 32) == (w[k] | 32)) k++;
        if (k == n) return s;
    }
    return 0;
}
static int wg_tried;
/* "92.345" -> 92345 (тысячные доли) */
static int milli(const char *p, const char *end)
{
    int v = 0, frac = 0, fd = 0;
    while (p < end && (*p == ' ' || *p == ':')) p++;
    while (p < end && *p >= '0' && *p <= '9') { v = v * 10 + *p++ - '0'; if (v > 2000000) return 0; }
    if (p < end && *p == '.') { p++; while (p < end && *p >= '0' && *p <= '9') { if (fd < 3) { frac = frac * 10 + *p - '0'; fd++; } p++; } }
    while (fd < 3) { frac *= 10; fd++; }
    return v * 1000 + frac;
}
static void put_money(char *o, const char *name, int m)        /* "USD 92.34" */
{
    ksprintf(o, "%s %d.%02d", name, m / 1000, m % 1000 / 10);
}
/* (4.7) Точное время само: как только появилась сеть, потом раз в 6 часов;
   сервер не ответил — снова через минуту. Зовёт рабочий стол. */
static int due(u32 at) { return !at || (int)(timer_ticks() - at) >= 0; }
static u32 in_sec(u32 s) { return (timer_ticks() + s * TIMER_HZ) | 1; }
static int time_auto(void)
{
    if (!net_up() || busy || net_busy() || !due(sync_at)) return 0;
    int ok = clock_sync();
    sync_at = in_sec(ok ? 6 * 3600u : 60u);
    return ok;
}
void extra_widgets_refresh(void); int extra_widgets_ok(void);
int clock_auto(void)
{
    static u32 wg_at, ex_at, up_at;
    if (!net_up()) { up_at = 0; return 0; }
    if (!up_at) { up_at = in_sec(2); if (!loaded) wg_at = 0; if (!extra_widgets_ok()) ex_at = 0; }   /* сеть появилась (Wi-Fi подключился сам) — сразу погода и новости */
    if (!due(up_at)) return 0;
    if (time_auto()) return 1;
    if (busy || net_busy()) return 0;
    if (desk_widget_on(4) && due(wg_at)) { weather_widget_refresh(); wg_at = in_sec(loaded ? 30 * 60 : 60); return 1; }   /* не вышло — через минуту снова */
    if ((desk_widget_on(6) || desk_widget_on(7)) && due(ex_at)) { extra_widgets_refresh(); ex_at = in_sec(extra_widgets_ok() ? 30 * 60 : 120); return 1; }
    return 0;
}
void weather_widget_refresh(void)
{
    if (busy || net_busy()) return;
    wg_tried = 1;
    load_city();
    refresh();
    u8 *d;
    int n = web_fetch("https://open.er-api.com/v6/latest/USD", &d);
    if (n <= 0) return;
    const char *s = (const char *)d, *end = s + n;
    const char *r = jfind(s, end, "rates");
    if (!r) return;
    int eur = milli(jfind(r, end, "EUR"), end), rub = milli(jfind(r, end, "RUB"), end), uah = milli(jfind(r, end, "UAH"), end), gbp = milli(jfind(r, end, "GBP"), end);
    int lg = lang_cur();
    char a[24], b[24];
    if ((lg == 1 && rub) || (lg == 2 && uah)) {                 /* по-русски — в рублях, по-украински — в гривнах */
        int x = lg == 1 ? rub : uah;
        put_money(a, "$", x);
        put_money(b, "EUR", eur ? x * 100 / eur * 10 : 0);
    } else {
        put_money(a, "EUR", eur ? 1000000 / eur : 0);     /* сколько долларов за евро и за фунт */
        put_money(b, "GBP", gbp ? 1000000 / gbp : 0);
    }
    ksprintf(money, "%s  %s", a, b);
    if (strlen(money) > 18) ksprintf(money, "%s %s", a, b);    /* в виджет влезает 18 букв */
}
/* не больше max букв (по 8 точек); не влезло — обрезаем с точкой на конце */
static void fit_text(char *o, const char *src, int max)
{
    if (max > 22) max = 22;
    if (max < 1) { o[0] = 0; return; }
    int n = 0;
    while (src[n] && n < max) { o[n] = src[n]; n++; }
    if (src[n] && n > 1) { n--; while (n > 1 && o[n - 1] == ' ') n--; o[n++] = '.'; }
    o[n] = 0;
}
int weather_widget_draw(int x, int y, int w)
{
    gfx_card(x, y, w, 50, "Weather and money");
    if (!loaded) {
        gfx_text(x + 4, y + 18, busy ? T("Loading...") : wg_tried ? T("No network?") : T("Click to load"), DARKGRAY);
        if (money[0]) gfx_text(x + 4, y + 38, money, BLUE);
        return 0;
    }
    picture(x + 2, y + 12, 26, code);
    char s[48];
    ksprintf(s, "%s%s C", temp[0] == '-' ? "" : "+", temp);
    gfx_text(x + 32, y + 14, s, BLACK);
    int ax = x + 32 + gfx_tw(s) + 6;
    char a[24], dd[24];
    fit_text(a, city[0] ? area : "", (x + w - 2 - ax) / 8);  /* (4.5) город не выбран — место угадано по адресу сети: на стол (снимки, видео) его не выводим */                       /* сколько букв влезает до края */
    gfx_text(ax, y + 14, a, DARKGRAY);
    fit_text(dd, desc, (w - 34) / 8);
    gfx_text(x + 32, y + 25, dd, DARKGRAY);
    if (money[0]) gfx_text(x + 4, y + 38, money, BLUE);
    return 1;
}

/* ---------- виджеты "Новости" (RSS BBC) и "Биткоин" (coingecko) ---------- */
int web_fetch_big(const char *u, u8 **data);
static char news[3][100], btc[40];
static int news_n, extra_tried;
void extra_widgets_refresh(void)
{
    if (busy || net_busy()) return;
    extra_tried = 1;
    u8 *d;
    const char *rss = lang_cur() == 1 || lang_cur() == 2 ? "https://feeds.bbci.co.uk/russian/rss.xml" : "https://feeds.bbci.co.uk/news/world/rss.xml";
    int n = web_fetch_big(rss, &d);                     /* лента ~40 КБ — в большой буфер */
    if (n <= 0) { sleep_ms(500); n = web_fetch_big(rss, &d); }   /* первый раз бывает неудачным — ещё раз */
    if (n > 0) {
        d[n] = 0;
        news_n = 0;
        const char *p = (const char *)d;
        int skip = 1;                                   /* первый <title> — название ленты */
        while (news_n < 3 && (p = (const char *)strstr_ci(p, "<title>")) != 0) {
            p += 7;
            if (!memcmp(p, "<![CDATA[", 9)) p += 9;
            char raw[200]; int k = 0;
            while (*p && *p != '<' && k < 199 && !(p[0] == ']' && p[1] == ']')) raw[k++] = *p++;
            raw[k] = 0;
            if (skip) { skip = 0; continue; }
            utf8_to_codes(raw, news[news_n], sizeof(news[0]));
            news_n++;
        }
    }
    n = web_fetch("https://api.coingecko.com/api/v3/simple/price?ids=bitcoin&vs_currencies=usd", &d);
    if (n > 0) {
        const char *s = (const char *)d, *end = s + n, *v = jfind(s, end, "usd");
        if (v) { int usd = milli(v, end) / 1000; ksprintf(btc, "BTC  $ %d", usd); }
    }
}
int extra_widgets_ok(void) { return news_n > 0; }
int extra_widget_draw(int k, int x, int y, int w)      /* k 6 — новости, 7 — биткоин */
{
    int h = k == 6 ? 64 : 34;
    gfx_card(x, y, w, h, k == 6 ? "News" : "Bitcoin");
    if (k == 7) { gfx_text(x + 4, y + 18, btc[0] ? btc : T(extra_tried ? "No network?" : "Loading..."), BLACK); return 1; }
    if (!news_n) { gfx_text(x + 4, y + 18, T(extra_tried ? "No network?" : "Loading..."), DARKGRAY); return 1; }
    int i = (timer_ticks() / (8 * TIMER_HZ)) % news_n;  /* каждые 8 секунд — следующая новость */
    const char *t = news[i];
    int cols = (w - 8) / 8, len = strlen(t);
    for (int r = 0; r < 4 && r * cols < len; r++) {   /* до 4 строк по ширине виджета */
        char line[40]; int m = 0;
        for (int c = 0; c < cols && r * cols + c < len && m < 39; c++) line[m++] = t[r * cols + c];
        line[m] = 0;
        gfx_text(x + 4, y + 14 + r * 11, line, BLACK);
    }
    return 1;
}

static void wbutton(int x, int y, int w, const char *s, u8 bg)
{
    gfx_rect(x, y, w, 13, bg);
    s = T(s);                                       /* по-русски длина другая — центруем перевод */
    gfx_text(x + (w - gfx_tw(s)) / 2, y + 3, s, WHITE);
}

void weather_draw(int x, int y, int w, int h)
{
    (void)h;
    load_city();
    if (!loaded && !failed && !busy) refresh();
    char s[80];
    ksprintf(s, "%s: %s", T("City"), city[0] ? city : T("(automatic)"));
    gfx_text(x + 6, y + 5, s, BLACK);
    wbutton(x + w - 132, y + 2, 64, T("City"), BLUE);
    wbutton(x + w - 64, y + 2, 60, T("Update"), GREEN);
    if (!loaded) { gfx_text(x + 6, y + 30, T(err), failed ? RED : DARKGRAY); return; }
    gfx_rect(x + 4, y + 20, w - 8, 76, 18);              /* тёмная плашка */
    picture(x + 8, y + 24, 64, code);
    char big[8]; int n = 0;
    for (const char *p = temp; *p && n < 5; p++) big[n++] = *p;
    big[n++] = 'C'; big[n] = 0;
    for (int i = 0; big[i]; i++)                         /* крупные цифры: буква в 3 раза */
        for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 8; xx++)
                if (glyph8((u8)big[i])[yy] & (0x80 >> xx)) gfx_rect(x + 80 + i * 24 + xx * 3, y + 28 + yy * 3, 3, 3, WHITE);
    gfx_text(x + 80, y + 58, desc, YELLOW);
    ksprintf(s, "%s %s  %s %s%%", T("Feels like"), feels, T("Humidity"), hum);
    gfx_text(x + 80, y + 70, s, LIGHTGRAY);
    ksprintf(s, "%s %s km/h %s  %s %s", T("Wind"), wind, wdir, T("Pressure"), press);
    gfx_text(x + 80, y + 82, s, LIGHTGRAY);
    if (area[0]) { ksprintf(s, "%s", area); gfx_text(x + w - 8 - gfx_tw(s), y + 24, s, LIGHTCYAN); }
    for (int i = 0; i < ndays; i++) {                    /* прогноз на 3 дня */
        int dx = x + 6 + i * ((w - 12) / 3), dy = y + 102;
        gfx_rect(dx, dy, (w - 12) / 3 - 4, 54, WHITE);
        gfx_text(dx + 4, dy + 3, days[i].date + 5, BLUE);       /* ММ-ДД */
        picture(dx + 4, dy + 12, 36, days[i].code);
        ksprintf(s, "%s..%s", days[i].min, days[i].max);
        gfx_text(dx + 44, dy + 26, s, BLACK);
    }
    u32 m = (timer_ticks() - when) / TIMER_HZ / 60;
    ksprintf(s, "wttr.in, %s %u %s", T("updated"), m, T("min ago"));
    gfx_text(x + 6, y + 160, s, DARKGRAY);
}

void weather_click(int x, int y)
{
    if (busy) return;
    (void)y;
    int w = 356;                                    /* ширина содержимого окна (360 - рамка) */
    if (y < 16 && x >= w - 132 && x < w - 68) {
        char c[40];
        ksprintf(c, "%s", city);
        if (desk_prompt("City (empty = automatic)", c, 38)) {} 
        ksprintf(city, "%s", c);
        fs_write_file("/etc/weather.txt", city, strlen(city));
        refresh();
    } else if (y < 16 && x >= w - 64) refresh();
    desk_redraw();
}

int weather_key(int k)
{
    if (busy) return 0;
    if (k == 'u' || k == 'U' || k == 'r' || k == 'R') { refresh(); desk_redraw(); return 1; }
    if (k == 'c' || k == 'C') { weather_click(256, 5); return 1; }
    return 0;
}
