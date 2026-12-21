/* ============================================================
   maps.c — (4.1) "Карты": OpenStreetMap в окне.

   Карта мира разрезана на квадратики-"плитки" 256x256 точек. На
   масштабе z весь мир — 2^z x 2^z плиток; плитка z/x/y — картинка PNG
   с сервера tile.openstreetmap.org. Где мы смотрим — точка в
   "пикселях мира" на текущем масштабе (cx, cy). Широта и долгота ->
   пиксели — проекция Меркатора (как у всех онлайн-карт):
       x = (долгота + 180) / 360 * размер мира
       y = (1 - ln(tg(широта) + 1/cos(широта)) / пи) / 2 * размер мира
   Поиск места — сервис Nominatim (тоже OpenStreetMap): ответ JSON,
   берём "lat", "lon" и "display_name".
   Плитки (24 последних) — в памяти с 0x9D00000 (3 МБ, свободно у
   модуля JavaScript). Свои адреса серверов — в файле /etc/maps.txt:
   1-я строка — плитки ({z} {x} {y}), 2-я — поиск ({q}).
   Клавиши: стрелки — двигать, + и - — масштаб, S или / — найти место,
   щелчок — сюда центр, перетаскивание — двигать.
   Данные карты: (c) участники OpenStreetMap (надпись — внизу окна).
   ============================================================ */
#include "js.h"

#ifndef JS_HOST
f64 js_parse_num(const char *s, int len, int *used); f64 js_log(f64 x); f64 js_exp(f64 x); f64 js_atan2(f64 y, f64 x); f64 js_tan(f64 x); f64 js_cos(f64 x); f64 js_sqrt(f64 x);
#define PI 3.14159265358979323846
#define NT 22
#define TILE_MEM ((u16 *)0x9D00000)
static struct { int z, x, y, ok; u32 used; } tc[NT];
static u32 tick;
static int z = 3, inited;
static long long cx, cy;                        /* центр: пиксели мира на масштабе z */
static char place[96], status[96];
static char tile_url[200] = "https://tile.openstreetmap.org/{z}/{x}/{y}.png";
static char search_url[200] = "https://nominatim.openstreetmap.org/search?format=json&limit=1&q={q}";
static int win_w = 560, win_h = 330, drag_x = -1, drag_y;

static void load_cfg(void)
{
    char b[420];
    int n = fs_read_file("/etc/maps.txt", b, sizeof b - 1);
    if (n <= 0) return;
    b[n] = 0;
    char *l2 = b;
    while (*l2 && *l2 != '\n') l2++;
    if (*l2) *l2++ = 0;
    char *e = l2;
    while (*e && *e != '\n') e++;
    *e = 0;
    if (b[0]) ksprintf_n(tile_url, sizeof tile_url, "%s", b);
    if (l2[0]) ksprintf_n(search_url, sizeof search_url, "%s", l2);
}

static void to_world(f64 lat, f64 lon, int zz, long long *px, long long *py)
{
    f64 size = 256.0 * (1 << zz);
    if (lat > 85) lat = 85;
    if (lat < -85) lat = -85;
    f64 r = lat * PI / 180;
    *px = (long long)((lon + 180) / 360 * size);
    *py = (long long)((1 - js_log(js_tan(r) + 1 / js_cos(r)) / PI) / 2 * size);
}
static void to_latlon(long long px, long long py, int zz, f64 *lat, f64 *lon)
{
    f64 size = 256.0 * (1 << zz);
    *lon = px / size * 360 - 180;
    f64 n = PI - 2 * PI * py / size;
    f64 e = js_exp(n);
    *lat = 180 / PI * js_atan2((e - 1 / e) / 2, 1);   /* atan(sinh(n)) */
}

static void fill(char *out, int max, const char *tpl, const char *q, int zz, int x, int y)
{
    int o = 0;
    for (const char *p = tpl; *p && o < max - 12; p++) {
        if (p[0] == '{' && p[2] == '}' && (p[1] == 'z' || p[1] == 'x' || p[1] == 'y')) {
            ksprintf(out + o, "%d", p[1] == 'z' ? zz : p[1] == 'x' ? x : y);
            o += strlen(out + o); p += 2;
        } else if (p[0] == '{' && p[1] == 'q' && p[2] == '}') {   /* запрос: UTF-8 и %XX */
            static const char hx[] = "0123456789ABCDEF";
            for (const u8 *s = (const u8 *)q; *s && o < max - 8; s++) {
                int idx = cyr_index(*s), cp = -1;
                if (idx >= 0) { int small = idx >= 33, i = idx % 33; cp = i == 6 ? (small ? 0x451 : 0x401) : 0x410 + (i > 6 ? i - 1 : i) + (small ? 0x20 : 0); }
                if (cp >= 0) {
                    u8 b1 = 0xC0 | (cp >> 6), b2 = 0x80 | (cp & 0x3F);
                    out[o++] = '%'; out[o++] = hx[b1 >> 4]; out[o++] = hx[b1 & 15];
                    out[o++] = '%'; out[o++] = hx[b2 >> 4]; out[o++] = hx[b2 & 15];
                } else if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '.') out[o++] = *s;
                else if (*s == ' ') out[o++] = '+';
                else { out[o++] = '%'; out[o++] = hx[*s >> 4]; out[o++] = hx[*s & 15]; }
            }
            p += 2;
        } else out[o++] = *p;
    }
    out[o] = 0;
}

void maps_forget(void) { for (int i = 0; i < NT; i++) tc[i].ok = 0; }   /* (4.1) память плиток отдали 3D */
extern int web_fetch_big(const char *u, u8 **data);
static u16 *tile(int zz, int x, int y, int fetch)      /* плитка: из памяти или скачать */
{
    int n = 1 << zz;
    if (y < 0 || y >= n) return 0;
    x = ((x % n) + n) % n;                              /* мир по кругу: восток -> запад */
    int old = 0;
    for (int i = 0; i < NT; i++) {
        if (tc[i].ok && tc[i].z == zz && tc[i].x == x && tc[i].y == y) { tc[i].used = ++tick; return TILE_MEM + i * 65536; }
        if (tc[i].used < tc[old].used) old = i;
    }
    if (!fetch) return 0;
    char u[260];
    fill(u, sizeof u, tile_url, "", zz, x, y);
    u8 *d;
    int got = web_fetch_big(u, &d);
    tc[old].ok = 0;
    if (got <= 0) { ksprintf_n(status, sizeof status, "%s", T("No map: no network or the server did not answer")); return 0; }
    int w = 0, h = 0;
    const char *e = "";
    u16 *dst = TILE_MEM + old * 65536;
    if (!picture_decode(d, got, dst, 256, 256, &w, &h, &e) || w != 256 || h != 256) { ksprintf_n(status, sizeof status, "map tile: %s", e); return 0; }
    tc[old].z = zz; tc[old].x = x; tc[old].y = y; tc[old].ok = 1; tc[old].used = ++tick;
    status[0] = 0;
    return dst;
}

static void maps_init(void)
{
    if (inited) return;
    inited = 1;
    load_cfg();
    to_world(48, 20, z, &cx, &cy);                      /* для начала — Европа */
    ksprintf(place, "%s", T("Europe"));
}

static u16 part[256 * 256];
static int need[16][2], nneed, need_z;              /* каких плиток не хватило при рисовании — скачает таймер (op 82) */
static void draw_map(int x, int y, int w, int h)
{
    nneed = 0; need_z = z;
    long long left = cx - w / 2, top = cy - h / 2;
    int tx0 = (int)(left >= 0 ? left / 256 : (left - 255) / 256), ty0 = (int)(top >= 0 ? top / 256 : (top - 255) / 256);
    for (int ty = ty0; (long long)ty * 256 < top + h; ty++)
        for (int tx = tx0; (long long)tx * 256 < left + w; tx++) {
            long long sx = (long long)tx * 256 - left, sy = (long long)ty * 256 - top;
            int ax = sx < 0 ? 0 : (int)sx, ay = sy < 0 ? 0 : (int)sy;
            int bx = sx + 256 > w ? w : (int)(sx + 256), by = sy + 256 > h ? h : (int)(sy + 256);
            if (bx <= ax || by <= ay) continue;
            u16 *t = tile(z, tx, ty, 0);
            if (!t) {                                   /* нет в памяти: серый квадрат, скачаем по таймеру */
                int out = ty < 0 || ty >= (1 << z);
                gfx_rect(x + ax, y + ay, bx - ax, by - ay, out ? rgb_color(170, 211, 223) : LIGHTGRAY);
                if (!out) { gfx_text(x + ax + 4, y + ay + 4, T("Loading..."), DARKGRAY); if (nneed < 16) { need[nneed][0] = tx; need[nneed][1] = ty; nneed++; } }
                continue;
            }
            int pw = bx - ax, ph = by - ay, ox = ax - (int)sx, oy = ay - (int)sy;
            for (int j = 0; j < ph; j++) memcpy(part + j * pw, t + (oy + j) * 256 + ox, pw * 2);
            gfx_blit16(part, pw, ph, x + ax, y + ay, pw, ph);
        }
    gfx_rect(x + w / 2 - 6, y + h / 2, 13, 1, RED);    /* крестик — центр */
    gfx_rect(x + w / 2, y + h / 2 - 6, 1, 13, RED);
}

static void button(int x, int y, int w, const char *s, u16 c)
{
    gfx_rect(x, y, w, 14, c);
    gfx_text(x + (w - gfx_tw(s)) / 2, y + 3, s, WHITE);
}

static void maps_draw(int x, int y, int w, int h)
{
    maps_init();
    win_w = w; win_h = h;
    gfx_rect(x, y, w, 18, LIGHTGRAY);
    button(x + 2, y + 2, 70, T("Find"), BLUE);
    button(x + 76, y + 2, 20, "+", GREEN);
    button(x + 100, y + 2, 20, "-", GREEN);
    f64 lat, lon;
    to_latlon(cx, cy, z, &lat, &lon);
    char s[160];
    int la = (int)(lat * 1000), lo = (int)(lon * 1000);
    ksprintf(s, "%s%d.%03d, %s%d.%03d  z%d  %s", la < 0 ? "-" : "", (la < 0 ? -la : la) / 1000, (la < 0 ? -la : la) % 1000,
             lo < 0 ? "-" : "", (lo < 0 ? -lo : lo) / 1000, (lo < 0 ? -lo : lo) % 1000, z, place);
    gfx_text_fit(x + 126, y + 5, s, BLACK, w - 130, 0);
    draw_map(x, y + 18, w, h - 30);
    gfx_rect(x, y + h - 12, w, 12, WHITE);
    const char *c = T("(c) OpenStreetMap contributors");
    gfx_text(x + w - gfx_tw(c) - 4, y + h - 10, c, DARKGRAY);
    gfx_text_fit(x + 4, y + h - 10, status[0] ? status : T("Arrows - move, + - zoom, S - find"), status[0] ? RED : DARKGRAY, w - gfx_tw(c) - 16, 0);
}

static void zoom(int dz)
{
    int nz = z + dz;
    if (nz < 1 || nz > 18) return;
    if (dz > 0) { cx <<= 1; cy <<= 1; } else { cx >>= 1; cy >>= 1; }
    z = nz;
}

/* число из JSON: "lat":"47.0245" */
static int json_num(const char *b, const char *key, f64 *v)
{
    int kl = strlen(key);
    for (const char *p = b; *p; p++)
        if (*p == '"' && !memcmp(p + 1, key, kl) && p[1 + kl] == '"') {
            const char *q = p + 2 + kl;
            while (*q == ':' || *q == ' ' || *q == '"') q++;
            int used = 0;
            *v = js_parse_num(q, strlen(q) > 30 ? 30 : strlen(q), &used);
            return used > 0;
        }
    return 0;
}

static void find(void)
{
    static char q[80];
    if (!desk_prompt("Find a place (city, street, address)", q, 76) || !q[0]) return;
    char u[400];
    fill(u, sizeof u, search_url, q, 0, 0, 0);
    ksprintf(status, "%s", T("Searching..."));
    desk_redraw(); desk_flush();
    u8 *d;
    int n = web_fetch_big(u, &d);
    if (n <= 0) { ksprintf(status, "%s", T("No answer from the search")); return; }
    if (n > 60000) n = 60000;
    static char b[60001];
    memcpy(b, d, n); b[n] = 0;
    f64 lat, lon;
    if (!json_num(b, "lat", &lat) || !json_num(b, "lon", &lon)) { ksprintf(status, "%s: %s", T("Not found"), q); return; }
    z = 13;
    to_world(lat, lon, z, &cx, &cy);
    place[0] = 0;
    const char *dn = 0;                                 /* "display_name":"..." — первые слова */
    for (const char *p = b; *p; p++) if (!memcmp(p, "\"display_name\"", 14)) { dn = p + 14; break; }
    if (dn) {
        while (*dn == ':' || *dn == ' ' || *dn == '"') dn++;
        int k = 0;
        static char raw[200];
        while (dn[k] && dn[k] != '"' && k < 199) { raw[k] = dn[k]; k++; }
        raw[k] = 0;
        utf8_to_codes(raw, place, sizeof place);
    } else ksprintf(place, "%s", q);
    status[0] = 0;
}

static int maps_key(int k)
{
    int step = 96;
    if (k == KEY_LEFT) cx -= step;
    else if (k == KEY_RIGHT) cx += step;
    else if (k == KEY_UP) cy -= step;
    else if (k == KEY_DOWN) cy += step;
    else if (k == '+' || k == '=' || k == KEY_PGUP) zoom(1);
    else if (k == '-' || k == KEY_PGDN) zoom(-1);
    else if (k == 's' || k == 'S' || k == '/') find();
    else return 0;
    long long ws = 256LL << z;
    if (cy < 0) cy = 0;
    if (cy > ws) cy = ws;
    while (cx < 0) cx += ws;                            /* мир по кругу */
    while (cx >= ws) cx -= ws;
    desk_redraw();
    return 1;
}

static void maps_click(int x, int y)
{
    if (y < 18) {
        if (x >= 2 && x < 72) find();
        else if (x >= 76 && x < 96) zoom(1);
        else if (x >= 100 && x < 120) zoom(-1);
        desk_redraw();
        return;
    }
    drag_x = x; drag_y = y;                            /* по карте: тянуть мышью */
}
static void maps_drag(int x, int y)
{
    if (drag_x >= 0) { cx -= x - drag_x; cy -= y - drag_y; desk_redraw(); }
    drag_x = x; drag_y = y;
}

int maps_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 76: maps_init(); return 1;
    case 77: maps_draw(p[0], p[1], p[2], p[3]); return 1;
    case 78: maps_click(p[0], p[1]); return 1;
    case 79: return maps_key(n);
    case 80: maps_drag(p[0], p[1]); return 1;
    case 81: drag_x = -1; return 1;
    case 82: {                                          /* таймер стола: докачать плитки (по 3 за раз) */
        static int busy;
        if (busy || !nneed || need_z != z) return 0;
        busy = 1;
        int got = 0, k = nneed < 3 ? nneed : 3;
        for (int i = 0; i < k; i++) if (tile(need_z, need[i][0], need[i][1], 1)) got++;
        if (!got) nneed = 0;                            /* сервер молчит — не долбить его каждый раз */
        busy = 0;
        desk_redraw();
        return 1; }
    }
    return -1;
}
#else
int maps_op(int op, int n, char *buf) { (void)op; (void)n; (void)buf; return -1; }
#endif
