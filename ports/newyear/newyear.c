/* ============================================================
   newyear — (4.7) «Новый год»: отсчёт часов, минут и секунд,
   разговор с Руни, а в 00:00 — поздравление, мелодия и салют.
   Меню > Программы > Новый год.

   Руни отвечает и без установки (brain.inc — всё о празднике), а если
   поставлена из Магазина, на остальное отвечает её нейросеть (rx_desk 2, 3).
   Переписка хранится в /home/ИМЯ/newyear.txt, а копия — на /data или /usb:
   Live-система свой диск при выключении забывает.
   newyear test — проверить: полночь через 15 секунд.
   ============================================================ */
#include "rui.h"
#include <time.h>
#include <math.h>
#include "brain.inc"

#define PI 3.14159265f
static u8 bg[UW * UH];                                   /* небо, снег и ёлка — рисуем один раз */
static u8 near_c[32 * 32 * 32];                          /* цвет (5 бит на краску) -> номер в палитре */
static u8 dim[256];                                      /* тот же цвет темнее — подложка разговора */
static int hour_off;                                     /* test: сдвиг часов, сек */
static unsigned seed = 2027;
static int rnd(int n) { seed = seed * 1103515245 + 12345; return (int)((seed >> 16 & 0x7FFF) * (unsigned)n >> 15); }
static int col(int r, int g, int b) { return near_c[(r < 0 ? 0 : r > 255 ? 255 : r) >> 3 << 10 | (g < 0 ? 0 : g > 255 ? 255 : g) >> 3 << 5 | (b < 0 ? 0 : b > 255 ? 255 : b) >> 3]; }

/* ---------- палитра и рисование ---------- */
static void palette(void)
{
    for (int i = 0; i < 40; i++) {                       /* вместо серых — ночные синие, от чёрного до белого */
        int t = i * 255 / 39;
        ui_pal[(216 + i) * 3] = t * t / 255;
        ui_pal[(216 + i) * 3 + 1] = t * (128 + t / 2) / 255;
        ui_pal[(216 + i) * 3 + 2] = 28 + t * 227 / 255;
    }
    for (int r = 0; r < 32; r++) for (int g = 0; g < 32; g++) for (int b = 0; b < 32; b++) {
        int R = r * 255 / 31, G = g * 255 / 31, B = b * 255 / 31, best = 1 << 30, k = 0;
        for (int i = 0; i < 256; i++) {
            int dr = R - ui_pal[i * 3], dg = G - ui_pal[i * 3 + 1], db = B - ui_pal[i * 3 + 2], d = dr * dr * 3 + dg * dg * 5 + db * db * 2;
            if (d < best) { best = d; k = i; }
        }
        near_c[r << 10 | g << 5 | b] = k;
    }
    for (int i = 0; i < 256; i++) dim[i] = col(ui_pal[i * 3] / 5, ui_pal[i * 3 + 1] / 4, ui_pal[i * 3 + 2] * 2 / 5 + 16);
}
static int mix(int bgc, int c, int a)
{
    const u8 *p = ui_pal + bgc * 3, *q = ui_pal + c * 3;
    return col(p[0] + (q[0] - p[0]) * a / 255, p[1] + (q[1] - p[1]) * a / 255, p[2] + (q[2] - p[2]) * a / 255);
}
static int text(int x, int y, int font, int px, int c, const char *s)      /* как ui_text, но со смесью по нашей палитре */
{
    int x64 = x * 64, base = y + ui_asc(px);
    if (!ui_fonts_ok) return x;
    for (; *s; s++) {
        const struct ttf_gent *g = ttf_glyph(&ui_cache, &ui_font[font], font, px, 256, code_to_cp((u8)*s));
        if (g && g->w) {
            const u8 *bm = ui_cache.pool + g->off;
            int gx = (x64 + 32) / 64 + g->left;
            for (int j = 0; j < g->h; j++) for (int k = 0, yy = base + g->top + j; k < g->w; k++) {
                int a = bm[j * g->w + k], xx = gx + k;
                if (a && xx >= ui_cx0 && xx < ui_cx1 && yy >= ui_cy0 && yy < ui_cy1) { u8 *p = &ui_fb[yy * UW + xx]; *p = a > 240 ? c : mix(*p, c, a); }
            }
        }
        x64 += ui_adv64(font, px, (u8)*s);
    }
    return (x64 + 63) / 64;
}
static void text_c(int cx, int y, int font, int px, int c, const char *s) { text(cx - ui_text_w(font, px, s, -1) / 2, y, font, px, c, s); }
static void text_glow(int cx, int y, int font, int px, int c, const char *s)       /* с тенью: читается поверх салюта */
{
    int x = cx - ui_text_w(font, px, s, -1) / 2, d = col(10, 10, 50);
    text(x + 2, y + 2, font, px, d, s); text(x - 1, y + 1, font, px, d, s); text(x, y, font, px, c, s);
}
static void disc(int cx, int cy, int r, int c) { for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) if (x * x + y * y <= r * r + r / 2) ui_px(cx + x, cy + y, c); }

#define TREE_X 556
#define TREE_B 432
#define LIGHTS 40
static struct { short x, y; u8 c; } light[LIGHTS];
static int half_at(int y)                                /* половина ширины ёлки на высоте y от верхушки (0..230) */
{
    int t = y < 70 ? y * 34 / 70 : y < 145 ? 16 + (y - 70) * 38 / 75 : 30 + (y - 145) * 44 / 85;
    return t;
}
static void scenery(void)
{
    static const u8 bay[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    for (int y = 0; y < UH; y++) for (int x = 0; x < UW; x++) {
        int t = y * 200 / UH + bay[(y & 3) << 2 | (x & 3)] - 8;
        ui_fb[y * UW + x] = col(6 + t * t / 900, 8 + t / 4, 38 + t / 2);
    }
    for (int i = 0; i < 130; i++) { int b = 90 + rnd(160); ui_px(rnd(UW), rnd(300), col(b, b, b + 20)); }
    disc(590, 48, 20, col(255, 250, 215)); disc(581, 43, 18, ui_fb[48 * UW + 500]);          /* месяц */
    for (int x = 0; x < UW; x++) {                       /* холмы и домики */
        int h1 = 392 + (int)(14 * sinf(x * 0.012f) + 7 * sinf(x * 0.031f + 1)), h2 = 428 + (int)(9 * sinf(x * 0.016f + 2));
        for (int y = h1; y < UH; y++) ui_px(x, y, y < h2 ? col(96, 116, 172) : col(176 + (y - h2) / 2, 192 + (y - h2) / 2, 232));
        ui_px(x, h1, col(150, 170, 215)); ui_px(x, h2, col(240, 245, 255));
    }
    for (int y = 0; y < 230; y++) {                      /* ёлка: три яруса со снегом по краям */
        int w = half_at(y), yy = TREE_B - 236 + y;
        for (int x = -w; x <= w; x++) {
            int g = 70 + (x + w) * 50 / (2 * w + 1) + rnd(26) - y / 8;
            ui_px(TREE_X + x, yy, col(10, g, 44));
        }
        int edge = (y > 58 && y < 70) || (y > 133 && y < 145) || y > 218;
        if (edge) for (int x = -w; x <= w; x++) if (rnd(12) < 7) ui_px(TREE_X + x, yy, col(225, 235, 255));
    }
    ui_fill(TREE_X - 8, TREE_B - 6, 16, 18, col(92, 56, 30));
    for (int i = 0; i < 3; i++) {                        /* подарки */
        static const u8 c[3][3] = { { 220, 40, 60 }, { 40, 110, 230 }, { 160, 60, 200 } };
        int x = TREE_X - 62 + i * 45, y = TREE_B - 6 + (i & 1) * 6;
        ui_fill(x, y, 32, 24, col(c[i][0], c[i][1], c[i][2])); ui_fill(x + 14, y, 4, 24, col(255, 220, 90)); ui_fill(x, y + 9, 32, 4, col(255, 220, 90));
        disc(x + 12, y - 3, 3, col(255, 220, 90)); disc(x + 20, y - 3, 3, col(255, 220, 90));
    }
    for (int i = 0; i < LIGHTS; i++) {
        int y = 22 + i * 205 / LIGHTS, w = half_at(y) - 5;
        light[i].x = TREE_X + (w > 0 ? (int)(w * sinf(i * 2.4f)) : 0); light[i].y = TREE_B - 236 + y; light[i].c = i % 5;
    }
    memcpy(bg, ui_fb, sizeof bg);
}
static void star(int cx, int cy, int r, int c)
{
    for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) {
        float a = (float)atan2(x, -y), d = sqrtf(x * x + y * y), k = a * 5 / (2 * PI) + 10.5f; k -= (int)k; k = fabsf(k - 0.5f) * 2;
        if (d <= r * (1 - 0.58f * (1 - k))) ui_px(cx + x, cy + y, c);
    }
}

/* ---------- снег ---------- */
#define FLAKES 150
static struct { float x, y, v; u8 s; } fl[FLAKES];
static void snow(float dt, unsigned ms)
{
    int w = col(255, 255, 255), g = col(170, 190, 230);
    for (int i = 0; i < FLAKES; i++) {
        fl[i].y += fl[i].v * dt; fl[i].x += sinf(ms * 0.0008f + i) * 12 * dt;
        if (fl[i].y > UH) { fl[i].y = -3; fl[i].x = rnd(UW); }
        int x = (int)fl[i].x, y = (int)fl[i].y;
        if (fl[i].s) ui_fill(x, y, 2, 2, w); else ui_px(x, y, g);
    }
}

/* ---------- салют ---------- */
#define PARTS 2600
static struct part { float x, y, vx, vy, life, max; u8 r, g, b, kind; } pt[PARTS];      /* kind: 0 нет, 1 искра, 2 ракета, 3 мерцает */
static int pt_next, booms;                               /* booms — сколько раз хлопнуть (звук) */
static struct part *spark(void) { pt_next = (pt_next + 1) % PARTS; for (int i = 0; i < PARTS && pt[pt_next].kind == 2; i++) pt_next = (pt_next + 1) % PARTS; return &pt[pt_next]; }
static void rocket(void)
{
    struct part *p = spark();
    p->x = 60 + rnd(520); p->y = 440; p->vx = rnd(60) - 30; p->vy = -(300 + rnd(90)); p->life = p->max = 1.0f + rnd(40) / 100.0f; p->kind = 2;
}
static void burst(float x, float y)
{
    static const u8 C[8][3] = { { 255, 70, 70 }, { 90, 255, 110 }, { 90, 160, 255 }, { 255, 215, 80 }, { 255, 110, 240 }, { 110, 255, 250 }, { 255, 150, 50 }, { 255, 255, 255 } };
    const u8 *a = C[rnd(8)], *b = C[rnd(8)];
    int kind = rnd(5) ? rnd(3) : 3, n = kind == 1 ? 90 : kind == 3 ? 110 : 190;
    for (int i = 0; i < n; i++) {
        struct part *p = spark();
        float an = i * 2 * PI / n + rnd(100) * 0.001f, v = kind == 1 ? 150 + rnd(12) : kind == 2 ? (i & 1 ? 170 : 85) + rnd(14) : sqrtf(rnd(1000) / 1000.0f) * 200;
        if (kind == 3) { float t = i * 2 * PI / n; an = 0; p->vx = 8.2f * 16 * powf(sinf(t), 3) * 0.95f; p->vy = -8.2f * (13 * cosf(t) - 5 * cosf(2 * t) - 2 * cosf(3 * t) - cosf(4 * t)) * 0.95f; }   /* сердце */
        else { p->vx = cosf(an) * v; p->vy = sinf(an) * v; }
        const u8 *c = i & 1 ? a : b;
        p->x = x; p->y = y; p->r = c[0]; p->g = c[1]; p->b = c[2];
        p->life = p->max = 1.3f + rnd(80) / 100.0f; p->kind = rnd(4) ? 1 : 3;
    }
    booms++;
}
static void fireworks(float dt)
{
    for (int i = 0; i < PARTS; i++) {
        struct part *p = &pt[i];
        if (!p->kind) continue;
        p->life -= dt; p->x += p->vx * dt; p->y += p->vy * dt;
        if (p->kind == 2) {
            p->vy += 210 * dt;
            ui_fill((int)p->x, (int)p->y, 2, 3, col(255, 240, 180));
            for (int k = 1; k < 7; k++) ui_px((int)(p->x - p->vx * k * 0.008f) + rnd(2), (int)(p->y + k * 3), col(255 - k * 25, 190 - k * 24, 60));
            if (p->life <= 0 || p->vy > -30) { float x = p->x, y = p->y; p->kind = 0; burst(x, y); }
            continue;
        }
        if (p->life <= 0) { p->kind = 0; continue; }
        float k = 1 - 1.5f * dt; p->vx *= k; p->vy = p->vy * k + 45 * dt;
        float f = p->life / p->max; if (f > 0.75f) f = 1; else f = f / 0.75f;
        if (p->kind == 3 && f < 0.6f && rnd(2)) continue;
        for (int t = 3; t >= 0; t--) {                   /* хвост: тусклее и позади */
            int x = (int)(p->x - p->vx * t * 0.022f), y = (int)(p->y - p->vy * t * 0.022f);
            if (x < 0 || y < 0 || x >= UW - 1 || y >= UH - 1) continue;
            int c = col(p->r, p->g, p->b), al = (int)(255 * f * (1 - t * 0.24f));
            u8 *q = &ui_fb[y * UW + x];
            q[0] = mix(q[0], c, al);
            if (t < 3) { q[1] = mix(q[1], c, al * 3 / 4); q[UW] = mix(q[UW], c, al * 3 / 4); if (!t) q[UW + 1] = mix(q[UW + 1], c, al); }
        }
    }
}

/* ---------- звук: колокольчики и хлопки, 48 кГц; без HD Audio — простые ноты ---------- */
#define RATE 48000
#define VOICES 14
static struct { float ph, step, a, d; int noise; float lp; } vo[VOICES];
static int vo_next, pcm = -2, mute;                      /* pcm: 1 — HD Audio, 0 — ноты */
static float sint[1024];
static short out[2400 * 2];
static void bell(float f, float a, float sec) { int i = vo_next = (vo_next + 1) % VOICES; vo[i].ph = 0; vo[i].step = f * 1024 / RATE; vo[i].a = a; vo[i].d = powf(0.001f, 1.0f / (sec * RATE)); vo[i].noise = 0; }
static void boom(void) { int i = vo_next = (vo_next + 1) % VOICES; vo[i].a = 0.30f + rnd(20) / 100.0f; vo[i].d = powf(0.001f, 1.0f / (0.7f * RATE)); vo[i].noise = 1; vo[i].lp = 0; }
/* "Jingle Bells" (Джеймс Пирпонт, 1857): нота (0 — до), длина в восьмых */
static const signed char song[][2] = {
    {4,2},{4,2},{4,4},{4,2},{4,2},{4,4},{4,2},{7,2},{0,3},{2,1},{4,8}, {5,2},{5,2},{5,3},{5,1},{5,2},{4,2},{4,2},{4,1},{4,1},{4,2},{2,2},{2,2},{4,2},{2,4},{7,4},
    {4,2},{4,2},{4,4},{4,2},{4,2},{4,4},{4,2},{7,2},{0,3},{2,1},{4,8}, {5,2},{5,2},{5,3},{5,1},{5,2},{4,2},{4,2},{4,1},{4,1},{7,2},{7,2},{5,2},{2,2},{0,8} };
#define SONG ((int)(sizeof song / sizeof *song))
static int song_i = SONG, song_left, song_rep;
static void song_go(int times) { song_i = 0; song_left = 0; song_rep = times - 1; }
static void chime(void) { if (mute) return; if (pcm > 0) { bell(294, 0.30f, 2.6f); bell(294 * 2.4f, 0.12f, 1.6f); bell(147, 0.22f, 3); } else rx_note(294, 400); }
static void sound(void)
{
    if (pcm == -2) { pcm = rx_pcm(0, 0) >= 0; for (int i = 0; i < 1024; i++) sint[i] = sinf(i * 2 * PI / 1024); }
    if (mute) { booms = 0; song_i = SONG; for (int i = 0; i < VOICES; i++) vo[i].a = 0; }
    if (!pcm) {                                          /* ноты: очередь ведёт ядро */
        booms = 0;
        while (song_i < SONG) { int f = (int)(523 * powf(2, song[song_i][0] / 12.0f)); if (!rx_note(f, song[song_i][1] * 130)) break; if (++song_i == SONG && song_rep > 0) { song_rep--; song_i = 0; } }
        return;
    }
    for (; booms > 0; booms--) boom();
    for (int round = 0; round < 6; round++) {
        int can = rx_pcm(0, 0);
        if (can < 0) { pcm = 0; return; }
        int any = song_i < SONG;
        for (int i = 0; i < VOICES; i++) if (vo[i].a > 0.001f) any = 1;
        if (!any || can < 128) return;
        if (can > 2400) can = 2400;
        for (int s = 0; s < can; s++) {
            if (song_i < SONG && --song_left <= 0) {
                float f = 523.25f * powf(2, song[song_i][0] / 12.0f);
                bell(f, 0.22f, 1.4f); bell(f * 2, 0.10f, 0.9f); bell(f * 3.01f, 0.05f, 0.5f);
                song_left = song[song_i][1] * RATE * 13 / 100;
                if (++song_i == SONG && song_rep > 0) { song_rep--; song_i = 0; }
            }
            float v = 0;
            for (int i = 0; i < VOICES; i++) {
                if (vo[i].a < 0.0005f) continue;
                if (vo[i].noise) { vo[i].lp += ((rnd(2000) - 1000) / 1000.0f - vo[i].lp) * 0.06f; v += vo[i].lp * vo[i].a * 3; }
                else { v += sint[(int)vo[i].ph & 1023] * vo[i].a; vo[i].ph += vo[i].step; if (vo[i].ph >= 1024) vo[i].ph -= 1024; }
                vo[i].a *= vo[i].d;
            }
            v = v > 0.95f ? 0.95f : v < -0.95f ? -0.95f : v;
            out[s * 2] = out[s * 2 + 1] = (short)(v * 30000);
        }
        rx_pcm(out, can);
    }
}

/* ---------- часы ---------- */
static int now_y, now_m, now_d, now_h, now_mi, now_s, party;     /* party — 1 января: праздник */
static int left_d, left_h, left_m, left_s; static long left;
static void clock_read(void)
{
    time_t t = time(0) + hour_off;
    struct tm *q = gmtime(&t);
    now_y = q->tm_year + 1900; now_m = q->tm_mon; now_d = q->tm_mday; now_h = q->tm_hour; now_mi = q->tm_min; now_s = q->tm_sec;
    party = now_m == 0 && now_d == 1;
    struct tm n; memset(&n, 0, sizeof n); n.tm_year = q->tm_year + 1; n.tm_mday = 1;
    left = (long)(mktime(&n) - t);
    left_d = left / 86400; left_h = left / 3600 % 24; left_m = left / 60 % 60; left_s = left % 60;
}
static const char *plural(int n, const char *a, const char *b, const char *c) { n %= 100; if (n > 10 && n < 20) return c; n %= 10; return n == 1 ? a : n > 1 && n < 5 ? b : c; }
static void left_text(char *o, int max)                  /* "9 часов 12 минут 5 секунд" (UTF-8) */
{
    int k = 0; o[0] = 0;
    if (left_d) k += snprintf(o + k, max - k, "%d %s ", left_d, plural(left_d, "день", "дня", "дней"));
    if (left_h) k += snprintf(o + k, max - k, "%d %s ", left_h, plural(left_h, "час", "часа", "часов"));
    if (left_m) k += snprintf(o + k, max - k, "%d %s ", left_m, plural(left_m, "минута", "минуты", "минут"));
    snprintf(o + k, max - k, "%d %s", left_s, plural(left_s, "секунда", "секунды", "секунд"));
}

/* ---------- переписка ---------- */
#define MSGS 200
#define MLEN 460
static struct { u8 me; char t[MLEN]; } msg[MSGS];        /* коды Runix */
static int nmsg, scroll_up, dirty_lay = 1;
static char user[16], name[40];                          /* name — как назвался человек */
static char wish[200];                                   /* желание — напомнить в полночь */
static const char *saved_at = "";
static char p_home[64];
static void paths(void) { rx_user(user); if (user[0]) snprintf(p_home, sizeof p_home, "/home/%s/newyear.txt", user); else strcpy(p_home, "/newyear.txt"); }
static void add(int me, const char *codes)
{
    if (nmsg == MSGS) { memmove(msg, msg + 1, sizeof msg[0] * (MSGS - 1)); nmsg--; }
    msg[nmsg].me = me; strncpy(msg[nmsg].t, codes, MLEN - 1); msg[nmsg].t[MLEN - 1] = 0; nmsg++;
    scroll_up = 0; dirty_lay = 1;
}
static int write_to(const char *path)
{
    FILE *f = fopen(path, "wb");
    static char u[MLEN * 3];
    if (!f) return 0;
    int ok = fprintf(f, "RUNI-NY 1\nN %s\nW %s\n", name, wish) > 0;
    for (int i = 0; i < nmsg; i++) { ui_to_utf8(msg[i].t, -1, u, sizeof u); if (fprintf(f, "%c %s\n", msg[i].me ? '>' : '<', u) < 0) ok = 0; }
    if (fclose(f)) ok = 0;
    return ok;
}
static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static void save(void)
{
    if (hour_off) return;                                /* проверку не сохраняем */
    int a = write_to(p_home), b = 0;
    if (is_dir("/data")) b = write_to("/data/newyear.txt") ? 1 : 0;
    if (!b && is_dir("/usb")) b = write_to("/usb/newyear.txt") ? 2 : 0;
    saved_at = b == 1 ? "Переписка сохранена на диск" : b == 2 ? "Переписка сохранена на флешку" : a ? "Переписка сохранена" : "Сохранить переписку не получилось";
}
static int load(const char *path)
{
    FILE *f = fopen(path, "rb");
    static char l[MLEN * 3]; char o[MLEN];
    if (!f) return 0;
    if (!fgets(l, sizeof l, f) || strncmp(l, "RUNI-NY 1", 9)) { fclose(f); return 0; }
    while (fgets(l, sizeof l, f)) {
        int n = strlen(l); while (n && (l[n - 1] == '\n' || l[n - 1] == '\r')) l[--n] = 0;
        if (n < 2) continue;
        if (l[0] == 'N') { strncpy(name, l + 2, sizeof name - 1); continue; }
        if (l[0] == 'W') { strncpy(wish, l + 2, sizeof wish - 1); continue; }
        ui_from_utf8(l + 2, o, sizeof o); add(l[0] == '>', o);
    }
    fclose(f);
    return 1;
}
static void say8(const char *u) { static char o[MLEN]; ui_from_utf8(u, o, sizeof o); add(0, o); }

/* ---------- понимание слов ---------- */
#define WMAX 40
static unsigned short W[WMAX][24]; static int WL[WMAX], nw;
static unsigned next_cp(const char **s)
{
    const u8 *p = (const u8 *)*s; unsigned c = *p++;
    if (c >= 0xC0 && c < 0xE0 && *p) c = (c & 31) << 6 | (*p++ & 63); else if (c >= 0xE0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    if ((c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42F)) c += 32;
    if (c == 0x401 || c == 0x451) c = 0x435;
    *s = (const char *)p;
    return c;
}
static void words(const char *s)
{
    nw = 0; int n = 0;
    while (*s) {
        unsigned c = next_cp(&s);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 0x430 && c <= 0x45F)) { if (nw < WMAX && n < 23) W[nw][n++] = c; }
        else if (n) { WL[nw++] = n; n = 0; }
        if (nw == WMAX) return;
    }
    if (n) WL[nw++] = n;
}
/* слово i похоже на k (n букв)? ex — целиком. Одна ошибка прощается в словах от 5 букв */
static int like(int i, const unsigned short *k, int n, int ex)
{
    int l = WL[i];
    if (l < n - 1 || (ex && l > n + 1)) return 0;
    if (l >= n && (!ex || l == n) && !memcmp(W[i], k, n * 2)) return 2;
    if (n < 5) return 0;
    int a = 0; while (a < n && a < l && W[i][a] == k[a]) a++;
    if (!a || a >= n - 1) return 0;                                    /* первая буква должна совпасть, а окончание — не опечатка */
    for (int v = 0; v < 3; v++) {                        /* буква не та; лишняя; пропущена */
        int x = a + (v != 2), y = a + (v != 1);
        while (x < l && y < n && W[i][x] == k[y]) { x++; y++; }
        if (y >= n && (!ex || x >= l)) return 1;
    }
    return 0;
}
/* подходит ли ключ; сила (сумма длин найденного) или 0 */
static int match(const char *k)
{
    int sum = 0;
    if (*k == '^') { if (nw > 2) return 0; k++; }
    while (*k && *k != '|') {
        int best = 0;
        while (*k && *k != ' ' && *k != '|') {
            unsigned short a[24]; int n = 0;
            while (*k && *k != '/' && *k != ' ' && *k != '|' && *k != '=') { unsigned c = next_cp(&k); if (n < 24) a[n++] = c; }
            int ex = *k == '='; if (ex) k++;
            if (*k == '/') k++;
            for (int i = 0; i < nw; i++) { int m = like(i, a, n, ex); if (m && n * 2 + m > best) best = n * 2 + m; }
        }
        if (!best) return 0;
        sum += best + 6;
        while (*k == ' ') k++;
    }
    return sum;
}
static const char *pick(const char *const *a) { static int last = -1; int n = 0, k; while (a[n]) n++; k = rnd(n); if (k == last) k = (k + 1) % n; last = k; return a[k]; }

static int riddle = -1;                                  /* загаданная загадка */
static int wait_wish;
static unsigned salute_until;                            /* салют по просьбе */
static void field(const char *s, int n, char *o, int max) { while (n && *s) if (*s++ == '|') n--; int k = 0; while (*s && *s != '|' && k < max - 1) o[k++] = *s++; o[k] = 0; }
/* ЙЦУКЕН, набранный на английской раскладке: "ghbdtn" -> "привет" */
static int relayout(const char *s, char *o, int max)
{
    static const char en[] = "qwertyuiop[]asdfghjkl;'zxcvbnm,.`";
    static const char *const ru[] = { "й","ц","у","к","е","н","г","ш","щ","з","х","ъ","ф","ы","в","а","п","р","о","л","д","ж","э","я","ч","с","м","и","т","ь","б","ю","ё" };
    int k = 0;
    for (; *s && k < max - 3; s++) {
        if ((u8)*s >= 0x80) return 0;
        int c = *s >= 'A' && *s <= 'Z' ? *s + 32 : *s; const char *p = strchr(en, c);
        if (p) { strcpy(o + k, ru[p - en]); k += 2; } else o[k++] = *s;
    }
    o[k] = 0;
    return 1;
}
static const char *brain_find(int *score)
{
    const char *best = 0; int bs = 0;
    for (int i = 0; BRAIN[i]; i++) { int s = match(BRAIN[i]); if (s > bs) { bs = s; best = BRAIN[i]; } }
    *score = bs;
    return best;
}
/* похоже на случайные буквы: "ывапролд", "фыва", "ьъ", слово без гласных */
static int gibberish(void)
{
    if (nw < 1 || nw > 3) return 0;
    for (int i = 0; i < nw; i++) {
        const unsigned short *w = W[i]; int n = WL[i], run = 0, big = 0, vow = 0;
        if (n < 4 || w[0] < 0x430) continue;
        if (w[0] == 0x44A || w[0] == 0x44B || w[0] == 0x44C) return 1;                                  /* ъ ы ь в начале */
        if ((w[0] == 0x444 && w[1] == 0x44B && w[2] == 0x432) || (w[0] == 0x439 && w[1] == 0x446)) return 1;   /* фыв, йц */
        for (int k = 0; k < n; k++) {
            int v = 0; for (const char *g = "аеёиоуыэюя"; *g; ) if (next_cp(&g) == w[k]) v = 1;
            if (v) { run = 0; vow = 1; } else if (++run > big) big = run;
        }
        if (!vow || big >= 6) return 1;
    }
    return 0;
}
#include "planet.inc"
/* слово начинается с ругательства (опечатки здесь не ищем, чтобы не обидеть нормальные слова) */
static int rude(int i)
{
    static const char *const R[] = { "хуй", "хуе", "хуё", "хуи", "хуя", "нахуй", "похуй", "пизд", "бляд", "блят", "ебан", "ёбан", "ебат", "ебал", "ебуч", "сука", "суки", "мудак", "мудил", "гандон", "залуп", "пидор", "пидар", "шлюх", "жопа", "жопу", "говно", "fuck", "shit", 0 };
    for (int r = 0; R[r]; r++) {
        int n = 0; const char *s = R[r];
        while (*s && n < WL[i] && next_cp(&s) == W[i][n]) n++;
        const char *z = R[r]; int l = 0; while (*z) { next_cp(&z); l++; }
        if (n == l && !*s) return 1;
    }
    static const char *const E[] = { "минет", "минета", "минету", "минетом", 0 };           /* только слово целиком: Минетт - настоящее имя */
    for (int r = 0; E[r]; r++) {
        int n = 0; const char *s = E[r];
        while (*s && n < WL[i] && next_cp(&s) == W[i][n]) n++;
        const char *z = E[r]; int l = 0; while (*z) { next_cp(&z); l++; }
        if (n == l && n == WL[i]) return 1;
    }
    return 0;
}
/* "2+2", "сколько будет 12*7": одно действие с целыми; длинные примеры считает Руни */
static int sum(const char *q, char *o, int max)
{
    const char *s = q; while (*s && !(*s >= '0' && *s <= '9')) s++;
    long long a = 0, b = 0; int n = 0; if (!*s) return 0;
    while (*s >= '0' && *s <= '9' && n++ < 9) a = a * 10 + *s++ - '0';
    while (*s == ' ') s++;
    int op = *s; if (!op || !strchr("+-*/:", op)) return 0; s++;
    while (*s == ' ') s++;
    if (*s < '0' || *s > '9') return 0;
    n = 0; while (*s >= '0' && *s <= '9' && n++ < 9) b = b * 10 + *s++ - '0';
    while (*s == ' ' || *s == '=' || *s == '?') s++;
    if (*s) return 0;
    if (op == '/' || op == ':') {
        if (!b) { snprintf(o, max, "На ноль делить нельзя, даже в Новый год!"); return 1; }
        if (a % b) { snprintf(o, max, "Получится %d и остаток %d.", (int)(a / b), (int)(a % b)); return 1; }
        a /= b;
    } else a = op == '+' ? a + b : op == '-' ? a - b : a * b;
    char d[24]; int k = 23, neg = a < 0; if (neg) a = -a;
    d[k] = 0; do { d[--k] = '0' + a % 10; a /= 10; } while (a);
    if (neg) d[--k] = '-';
    snprintf(o, max, "Получится %s!", d + k); return 1;
}
static int rps;                                          /* играем в камень-ножницы-бумагу */
static void rps_go(char *o, int max)
{
    static const char *const N[] = { "камень", "ножницы", "бумага" };
    int me = rnd(3), you = match("камень=") ? 0 : match("ножницы=") ? 1 : 2;
    snprintf(o, max, "У меня %s! %s Ещё раз? Напиши: камень, ножницы или бумага.", N[me], me == you ? "Ничья." : (you + 1) % 3 == me ? "Победа твоя!" : "Я победила!");
}
/* ответ на фразу (UTF-8) — в o. 1 — ответили, 0 — это не о празднике */
static int brain(const char *q, char *o, int max)
{
    char t[300]; int sc;
    words(q);
    if (wait_wish) {
        wait_wish = 0;
        if (nw && !(nw == 1 && match("нет=/неа="))) { strncpy(wish, q, sizeof wish - 1); snprintf(o, max, "Записала! Никому не скажу, а ровно в полночь напомню. Пусть сбудется!"); return 1; }
    }
    for (int i = 0; i < nw; i++) if (rude(i)) {
        if (match("меня= зовут=") || match("мое=/моё= имя=")) snprintf(o, max, "Ха! Хитро, но такое имя огромными буквами под салют я не напишу. %s%s", name[0] ? "Останешься: " : "Как тебя зовут по-настоящему?", name);
        else snprintf(o, max, "%s", rnd(2) ? "Ой, у снеговика от таких слов уши отвалились! Давай по-доброму." : "Такие слова Дед Мороз записывает в отдельный блокнот. Осторожно!");
        return 1;
    }
    if (sum(q, o, max)) return 1;
    if (rps && nw == 1 && match("камень=/ножницы=/бумага=")) { rps_go(o, max); return 1; }
    if (riddle < 0 && !nw && strchr(q, '.')) { snprintf(o, max, "Многозначительное молчание... Можно и помолчать: снег красивый."); return 1; }
    if (riddle < 0 && gibberish()) { snprintf(o, max, "%s", rnd(2) ? "Это на языке снежинок? Переведи, пожалуйста!" : "Кажется, по клавишам прошёлся кот! Мяу и с наступающим."); return 1; }
    if (riddle < 0 && nw == 1 && match("84=")) { snprintf(o, max, "Верно, 12*7 = 84! Пятёрка тебе в новый год."); return 1; }
    if (riddle >= 0 && nw) {
        char ans[80], word[60]; field(RIDDLES[riddle], 1, ans, sizeof ans); field(RIDDLES[riddle], 2, word, sizeof word);
        if (match(ans)) { snprintf(o, max, "Верно, это %s! Ещё одну? Напиши: загадка.", word); riddle = -1; return 1; }
        if (match("сдаюсь=/ответ=/подскажи=/подсказк") || match("не= знаю=")) { snprintf(o, max, "Это %s! Не беда, следующую точно отгадаешь. Напиши: загадка.", word); riddle = -1; return 1; }
        if (nw <= 2 && !match("загадк/другую=/ещё=/еще=") && !(nw == 2 && brain_find(&sc)) && !match("привет/здравст/спасибо=/выключ/руникс=/runix=/салют/скучно=/грустно=/камень=/ножницы=/бумага=")) { snprintf(o, max, "Не угадано! Подумай ещё или напиши: сдаюсь."); int s2; const char *b = brain_find(&s2); b = b ? strchr(b, '|') : 0; if (!b || b[1] != '#') return 1; }
    }
    if (last_planet && riddle < 0 && nw <= 2 && match("другую=/еще=/ещё=") && !match("загадк/шутк/анекдот/факт/салют")) { planet(last_planet, -1, o, max); return 1; }
    if (match("другую=/еще=/ещё=") && nw <= 2) { static const char r[] = "загадай загадку"; words(r); }
    const char *b = brain_find(&sc);
    if (!b) return 0;
    int n = 0; for (const char *p = b; *p; p++) n += *p == '|';
    static int turn; field(b, 1 + (n > 1 ? turn++ % n : 0), t, sizeof t);
    if (t[0] != '#') { snprintf(o, max, "%s", t); return 1; }
    if (!strcmp(t, "#riddle")) { static int r0 = -1; int c = 0; while (RIDDLES[c]) c++; if (r0 < 0) r0 = rnd(c); riddle = r0++ % c; last_planet = 0; char z[260]; field(RIDDLES[riddle], 0, z, sizeof z); snprintf(o, max, "Слушай загадку! %s", z); }
    else if (!strcmp(t, "#rps")) { if (nw == 1) rps_go(o, max); else snprintf(o, max, "Играем! Напиши одно слово: камень, ножницы или бумага."); rps = 1; }
    else if (!strcmp(t, "#coin")) snprintf(o, max, "Подбрасываю... %s!", rnd(2) ? "Орёл" : "Решка");
    else if (!strcmp(t, "#dice")) snprintf(o, max, "Кубик катится... Выпало %d!", 1 + rnd(6));
    else if (!strcmp(t, "#num")) snprintf(o, max, "Пусть будет %d!", 1 + rnd(100));
    else if (!strcmp(t, "#nexty")) snprintf(o, max, "Следующий год - %d-й!", now_y + 1);
    else if (!strcmp(t, "#tomorrow")) { if (party || left >= 86400) return 0; snprintf(o, max, "Завтра 1 января: уже %d год!", now_y + 1); }
    else if (!strcmp(t, "#star")) star_make(o, max);
    else if (!strcmp(t, "#planet")) planet_ask(o, max);
    else if (!strcmp(t, "#giveup")) snprintf(o, max, "Я ничего не загадывала! Хочешь? Напиши: загадка.");
    else if (!strcmp(t, "#wish")) { wait_wish = 1; snprintf(o, max, "Самое время загадать желание! Напиши его мне - я сохраню и напомню в полночь."); }
    else if (!strcmp(t, "#wishnow")) { strncpy(wish, q, sizeof wish - 1); snprintf(o, max, "Записала это как желание! Напомню ровно в полночь. Пусть сбудется!"); }
    else if (!strcmp(t, "#fortune")) snprintf(o, max, "%s", pick(FORTUNES));
    else if (!strcmp(t, "#toast")) snprintf(o, max, "%s", pick(TOASTS));
    else if (!strcmp(t, "#joke")) snprintf(o, max, "%s", pick(JOKES));
    else if (!strcmp(t, "#fact")) snprintf(o, max, "%s", pick(FACTS));
    else if (!strcmp(t, "#time")) snprintf(o, max, "Сейчас %d:%02d.", now_h, now_mi);
    else if (!strcmp(t, "#salute")) { salute_until = rx_ms() + 12000; snprintf(o, max, "Запускаю пробный салют! А главный - ровно в полночь."); }
    else if (!strcmp(t, "#left")) { char l[120]; left_text(l, sizeof l); if (party) snprintf(o, max, "Он уже наступил! С Новым %d годом!", now_y); else snprintf(o, max, "До Нового %d года осталось: %s.", now_y + 1, l); }
    else if (!strcmp(t, "#name")) {
        int at = -1; for (int i = 0; i + 1 < nw; i++) if (like(i, (const unsigned short[]){ 0x437, 0x43E, 0x432, 0x443, 0x442 }, 5, 1)) at = i + 1;
        if (at < 0) return 0;
        int k = 0; for (int i = 0; i < WL[at] && k < 36; i++) { unsigned c = W[at][i]; if (!i && c >= 0x430 && c <= 0x44F) c -= 32; if (!i && c >= 'a' && c <= 'z') c -= 32; if (c < 128) name[k++] = c; else { name[k++] = 0xC0 | c >> 6; name[k++] = 0x80 | (c & 63); } }
        name[k] = 0;
        if (match("минетт=/минетта=")) snprintf(o, max, "Очень приятно, %s! Красивое французское имя, похоже на \"кошечка\". В полночь поздравлю тебя по имени.", name);
        else snprintf(o, max, "Очень приятно, %s! В полночь поздравлю тебя по имени.", name);
    }
    return 1;
}

/* английские буквы без гласных — человек забыл сменить язык */
static int looks_wrong(const char *s)
{
    int run = 0, bad = 0, any = 0;
    for (;; s++) {
        int c = (u8)*s | 32;
        if (c >= 'a' && c <= 'z') { run = strchr("aeiouy", c) ? 0 : run + 1; any = 1; if (run >= 4) bad = 1; } else run = 0;
        if (*s == ';' || *s == '[' || *s == ']') bad = 1;
        if (!*s) return any && bad;
    }
}

/* ---------- вопрос и ответ ---------- */
static char inp[200]; static int ilen;
static char pend[MLEN * 3]; static unsigned pend_at;     /* ответ, который Руни "печатает" */
static int net_wait; static unsigned net_until;          /* ждём нейросеть */
static int net_ok = 1;                                   /* Руни установлена */
static void later(const char *u) { strncpy(pend, u, sizeof pend - 1); pend_at = rx_ms() + 450 + rnd(500); }
static void send(void)
{
    static char q[700], o[MLEN * 3], alt[500];
    while (ilen && inp[ilen - 1] == ' ') inp[--ilen] = 0;
    if (!ilen || pend_at || net_wait) return;
    char *in = inp; while (*in == ' ') in++;
    add(1, in);
    ui_to_utf8(in, -1, q, sizeof q);
    int sc;
    words(q);
    if (!brain_find(&sc) && relayout(q, alt, sizeof alt)) { words(alt); if (riddle >= 0 || brain_find(&sc) || looks_wrong(q)) { strcpy(q, alt); ui_from_utf8(q, inp, sizeof inp); in = inp; strcpy(msg[nmsg - 1].t, inp); dirty_lay = 1; } }   /* забыли сменить язык */
    int done = brain(q, o, sizeof o);
    if (done) later(o);
    else {
        int r = net_ok ? rx_desk(2, in) : -1;
        if (r == 0) { net_wait = 1; net_until = rx_ms() + 8000; }
        else { if (r != -3) net_ok = 0; later(pick(DUNNO)); }
    }
    ilen = 0; inp[0] = 0;
    save();
}
static void answers(void)
{
    static char o[1004];
    if (net_wait) {
        int n = rx_desk(3, o);
        if (n > 0) {
            o[n < 1000 ? n : 999] = 0;
            char *p = strstr(o, ": "); if (p && p - o < 6) p += 2; else p = o;        /* без "Руни: " */
            int l = strlen(p); while (l && p[l - 1] == ' ') p[--l] = 0;
            net_wait = 0; add(0, l ? p : "..."); save();
        } else if ((int)(rx_ms() - net_until) > 0) { net_wait = 0; later(pick(DUNNO)); }
    }
    if (pend_at && (int)(rx_ms() - pend_at) >= 0) { pend_at = 0; say8(pend); save(); }
}

/* ---------- окно ---------- */
#define PX 14
#define PY 176
#define PW 450
#define PH 232
#define LH 17
static struct { short m, from, n; } line[1600]; static int nline;
static void layout(void)
{
    nline = 0; dirty_lay = 0;
    for (int m = 0; m < nmsg; m++) {
        const char *s = msg[m].t; int i = 0, len = strlen(s);
        while (i < len && nline < 1590) {
            int e = i, sp = -1, w = 0;
            while (e < len && s[e] != '\t') { w += ui_adv64(F_REG, 14, (u8)s[e]); if (w / 64 > PW - 96) break; if (s[e] == ' ') sp = e; e++; }
            if (e < len && s[e] != '\t' && sp > i) e = sp;
            line[nline].m = m; line[nline].from = i; line[nline++].n = e - i;
            i = e; if (s[i] == '\t') i++; else while (s[i] == ' ') i++;
        }
        line[nline].m = -1; line[nline++].n = 0;
    }
}
static int bub_me, bub_ru, c_white, c_dim, c_gold;
static int hide_chat;                                    /* весь экран — салюту */
static void face(int x, int y, unsigned ms)              /* Руни: синий шар с жёлтым кольцом, в колпаке */
{
    disc(x, y, 11, col(43, 92, 230)); disc(x - 3, y - 4, 3, col(110, 150, 250));
    int blink = ms % 4200 < 140;
    ui_fill(x - 5, y - 1, 3, blink ? 1 : 4, c_white); ui_fill(x + 3, y - 1, 3, blink ? 1 : 4, c_white);
    ui_fill(x - 3, y + 6, 7, 1, c_white); ui_px(x - 4, y + 5, c_white); ui_px(x + 4, y + 5, c_white);
    for (int i = 0; i < 10; i++) ui_fill(x - 8 + i * 8 / 10, y - 9 - i, 16 - i * 16 / 10, 1, col(220, 30, 50));
    ui_fill(x - 10, y - 10, 20, 3, c_white); disc(x + 1, y - 20, 2, c_white);
}
static void chat(unsigned ms)
{
    if (dirty_lay) layout();
    for (int y = PY; y < PY + PH + 38; y++) for (int x = PX; x < PX + PW; x++) { u8 *p = &ui_fb[y * UW + x]; *p = dim[*p]; }
    ui_rect(PX, PY, PW, PH + 38, col(80, 110, 190));
    ui_fill(PX, PY + PH, PW, 1, col(80, 110, 190));
    ui_clip(PX + 1, PY + 1, PW - 2, PH - 2);
    int rows = (PH - 12) / LH, busy = pend_at || net_wait, tot = nline + (busy ? 1 : 0), top = tot - rows;
    int maxup = top > 0 ? top : 0; if (scroll_up > maxup) scroll_up = maxup;
    top = maxup - scroll_up;
    for (int i = top - 30 < 0 ? 0 : top - 30; i < nline && i < top + rows + 1; i++) {       /* подложки сообщений */
        int m = line[i].m; if (m < 0 || (i && line[i - 1].m == m)) continue;
        int e = i, w = 0; for (; e < nline && line[e].m == m; e++) { int k = ui_text_w(F_REG, 14, msg[m].t + line[e].from, line[e].n); if (k > w) w = k; }
        int y = PY + 8 + (i - top) * LH, x = msg[m].me ? PX + PW - w - 24 : PX + 38, h = (e - i) * LH + 8;
        ui_round(x - 8, y - 4, w + 16, h, msg[m].me ? bub_me : bub_ru);
        if (!msg[m].me) face(PX + 17, y + 14, ms);
        for (int k = i; k < e; k++) { char t[MLEN]; memcpy(t, msg[m].t + line[k].from, line[k].n); t[line[k].n] = 0; text(x, y - 1 + (k - i) * LH, F_REG, 14, c_white, t); }
    }
    if (busy && !scroll_up) { char d[40]; snprintf(d, sizeof d, "%s%s", ui_tr("Руни печатает"), ms / 300 % 4 == 0 ? "" : ms / 300 % 4 == 1 ? "." : ms / 300 % 4 == 2 ? ".." : "..."); text(PX + 38, PY + 6 + (nline - top) * LH, F_REG, 13, c_dim, d); }
    ui_noclip();
    ui_clip(PX + 8, PY + PH + 2, PW - 92, 34);
    if (!ilen) text(PX + 14, PY + PH + 10, F_REG, 14, c_dim, ui_tr("Напишите Руни... (Ctrl+Пробел - язык)"));
    int sw = ui_text_w(F_REG, 15, inp, ilen), off = sw > PW - 116 ? sw - (PW - 116) : 0, ex = text(PX + 14 - off, PY + PH + 9, F_REG, 15, c_white, inp);
    if (ms / 500 % 2) ui_fill(ilen ? ex + 1 : PX + 11, PY + PH + 9, 2, 19, c_gold);
    ui_noclip();
    ui_round(PX + PW - 78, PY + PH + 6, 70, 26, col(43, 92, 230)); text_c(PX + PW - 43, PY + PH + 11, F_BOLD, 13, c_white, ui_tr("Ответить"));
}
static void small_btn(int x, int w, const char *s) { int h = ui_over && ui_in(x, UH - 30, w, 24, ui_mx, ui_my); ui_round(x, UH - 30, w, 24, h ? col(60, 90, 180) : col(24, 40, 100)); text_c(x + w / 2, UH - 26, F_REG, 13, c_white, s); }
static void clock_draw(unsigned ms, int show)
{
    char b[80];
    if (party || show) {
        int y = hide_chat ? 120 : 40;
        snprintf(b, sizeof b, "%d", party ? now_y : now_y + 1);
        text_glow(UW / 2 - (hide_chat ? 0 : 60), y - 24, F_BOLD, 34, c_white, ui_tr("С Новым годом!"));
        text_glow(UW / 2 - (hide_chat ? 0 : 60), y + 14, F_BOLD, 92, ms / 400 % 2 ? c_gold : col(255, 170, 60), b);
        if (hide_chat && name[0]) { char n[60]; ui_from_utf8(name, n, sizeof n); text_glow(UW / 2, y + 122, F_BOLD, 26, c_white, n); }
        return;
    }
    snprintf(b, sizeof b, "%s %d %s", ui_tr("До Нового"), now_y + 1, ui_tr("года осталось"));
    text_c(248, 14, F_BOLD, 20, c_white, b);
    int v[4] = { left_d, left_h, left_m, left_s }, n = left_d ? 4 : 3, w = left_d ? 104 : 124, x = 248 - n * w / 2 + 5;
    static const char *const nm[4][3] = { { "день", "дня", "дней" }, { "час", "часа", "часов" }, { "минута", "минуты", "минут" }, { "секунда", "секунды", "секунд" } };
    for (int i = 4 - n; i < 4; i++, x += w) {
        ui_round(x, 46, w - 10, 84, col(20, 34, 92)); ui_rect(x + 2, 47, w - 14, 82, col(80, 110, 190)); ui_fill(x + 4, 87, w - 18, 1, col(12, 20, 60));
        snprintf(b, sizeof b, "%02d", v[i]);
        text_c(x + w / 2 - 5, 54, F_BOLD, left_d ? 48 : 58, i == 3 ? c_gold : c_white, b);
        text_c(x + w / 2 - 5, 134, F_REG, 15, col(190, 205, 245), ui_tr(plural(v[i], nm[i][0], nm[i][1], nm[i][2])));
    }
    if (left <= 10) { snprintf(b, sizeof b, "%ld", left); disc(UW / 2, 240, 92, col(20, 34, 92)); text_glow(UW / 2, 160, F_BOLD, left == 10 ? 110 : 130, c_gold, b); }
}

int main(int argc, char **argv)
{
    ui_init(); ui_ru = 1; palette();
    clock_read();
    if (argc > 1 && !strcmp(argv[1], "test")) { hour_off = party ? -(int)(time(0) % 86400) - 15 : left - 15; clock_read(); }
    seed ^= rx_ms() * 7919 + now_s;
    bub_me = col(30, 90, 170); bub_ru = col(52, 48, 120); c_white = col(255, 255, 255); c_dim = col(140, 155, 200); c_gold = col(255, 215, 80);
    scenery();
    for (int i = 0; i < FLAKES; i++) { fl[i].x = rnd(UW); fl[i].y = rnd(UH); fl[i].v = 18 + rnd(38); fl[i].s = fl[i].v > 38; }
    paths();
    if (!hour_off && !load(p_home) && !load("/data/newyear.txt")) load("/usb/newyear.txt");
    if (name[0]) { words(name); for (int i = 0; i < nw; i++) if (rude(i)) { name[0] = 0; break; } }     /* грубое имя из старой переписки */
    char o[MLEN * 2], l[120];
    left_text(l, sizeof l);
    if (party) { snprintf(o, sizeof o, "С Новым %d годом%s%s! Салют в твою честь!", now_y, name[0] ? ", " : "", name); salute_until = rx_ms() + 30000; song_go(1); }
    else snprintf(o, sizeof o, nmsg ? "С возвращением%s%s! До Нового года: %s. Наша переписка на месте!" : "Привет%s%s! Я Руни. До Нового года: %s. Поболтаем, пока ждём? Могу загадать загадку, пошутить или предсказать будущее!", name[0] ? ", " : "", name, l);
    say8(o); save();
    unsigned last = rx_ms(), next_rocket = 0, show_until = 0; int was_party = party, was_left = left;
    for (;;) {
        unsigned ms = rx_ms(); float dt = (ms - last) / 1000.0f; last = ms; if (dt > 0.1f) dt = 0.1f;
        static unsigned awake; if (!awake || ms - awake > 5000) { awake = ms | 1; rx_desk(4, ""); }      /* без заставки */
        clock_read();
        if (!was_party && party) {                       /* 00:00 */
            hide_chat = 1; show_until = ms + 45000; salute_until = ms + 180000; song_go(3); chime();
            for (int i = 0; i < 5; i++) rocket();
            snprintf(o, sizeof o, "УРА! С Новым %d годом%s%s! Здоровья, радости, верных друзей и смелых идей!", now_y, name[0] ? ", " : "", name); say8(o);
            if (wish[0]) { snprintf(o, sizeof o, "Напоминаю твоё желание: %s. Пусть сбудется!", wish); say8(o); }
            save(); rx_desk(0, ui_tr("С Новым годом!"));
        } else if (!party && left != was_left && left <= 10 && left > 0) chime();
        was_party = party; was_left = left;
        if (hide_chat && show_until && (int)(ms - show_until) > 0) { hide_chat = 0; show_until = 0; }
        int fire = salute_until && (int)(salute_until - ms) > 0;
        if (fire && (int)(ms - next_rocket) >= 0) { rocket(); if (hide_chat && rnd(2)) rocket(); next_rocket = ms + (hide_chat ? 200 : 480) + rnd(360); }
        answers();

        memcpy(ui_fb, bg, sizeof bg);
        static const u8 LC[5][3] = { { 255, 60, 60 }, { 255, 220, 70 }, { 80, 230, 110 }, { 90, 160, 255 }, { 255, 110, 230 } };
        fireworks(dt);
        for (int i = 0; i < LIGHTS; i++) { int on = (ms / 350 + light[i].c) % 5 < 3; const u8 *c = LC[light[i].c]; disc(light[i].x, light[i].y, on ? 3 : 2, on ? col(c[0], c[1], c[2]) : col(c[0] / 3, c[1] / 3, c[2] / 3)); if (on) ui_px(light[i].x - 1, light[i].y - 1, c_white); }
        star(TREE_X, TREE_B - 240, 13 + (ms / 500 & 1), c_gold);
        snow(dt, ms);
        if (!hide_chat) chat(ms);
        clock_draw(ms, 0);
        if (!hide_chat) {
            small_btn(PX + 268, 86, ui_tr("Салют!")); small_btn(PX + 360, 90, mute ? ui_tr("Звук: нет") : ui_tr("Звук: да"));
            text(PX, UH - 25, F_REG, 12, col(30, 50, 110), ui_tr(saved_at));
        }
        sound();
        ui_show();
        for (;;) {
            struct ui_ev e;
            if (!ui_poll(&e)) break;
            if (hide_chat) { if (e.type != EV_NONE) { hide_chat = 0; show_until = 0; } if (e.type == EV_KEY && e.key == 27) goto end; continue; }
            if (e.type == EV_CLICK) {
                if (ui_in(PX + PW - 78, PY + PH + 6, 70, 26, e.x, e.y)) send();
                else if (ui_in(PX + 268, UH - 30, 86, 24, e.x, e.y)) salute_until = rx_ms() + 12000;
                else if (ui_in(PX + 360, UH - 30, 90, 24, e.x, e.y)) mute = !mute;
            } else if (e.type == EV_KEY) {
                int k = e.key;
                if (k == 27) goto end;
                if (k == '\n' || k == '\r') send();
                else if (k == '\b') { if (ilen) inp[--ilen] = 0; }
                else if (k == K_PGUP || k == K_UP) scroll_up += k == K_UP ? 1 : 8;
                else if (k == K_WHUP) scroll_up += 3;
                else if (k == K_PGDN || k == K_DOWN || k == K_WHDN) { scroll_up -= k == K_DOWN ? 1 : k == K_WHDN ? 3 : 8; if (scroll_up < 0) scroll_up = 0; }
                else if (((k >= 32 && k < 127) || (k >= 0xA0 && k <= 0xFF)) && ilen < (int)sizeof inp - 2) { inp[ilen++] = k; inp[ilen] = 0; }
            }
        }
        int spent = rx_ms() - ms; rx_sleep(spent < 40 ? 40 - spent : 5);
    }
end:
    save();
    return 0;
}
