/* ============================================================
   g3d.c — (4.1) свой 3D-движок и игра "Кристаллы 3D" (модуль ext2).

   Движок — всё на процессоре, как в играх 90-х:
     * мир — треугольники (коробки, пол, кристаллы);
     * камера: поворот (рыскание и наклон), перспектива;
     * отсечение у камеры (ближняя плоскость), отбрасывание
       задних граней;
     * заливка треугольников строками с z-буфером (1/z меняется
       по экрану линейно — так глубина точная);
     * свет — от солнца (яркость грани по нормали) и туман вдали.
   Картинка считается в половинном размере окна и растягивается.

   Игра: ходишь от первого лица по площадке с платформами,
   прыгаешь, собираешь 10 кристаллов на время.
   W/S или стрелки вверх/вниз — идти, стрелки влево/вправо — повернуть,
   A/D — шаг вбок, пробел — прыжок, PageUp/PageDown — смотреть вверх/вниз.

   Память: кадр и z-буфер — в 0x9D00000 (кэш плиток "Карт":
   на это время карта забывает свои плитки).
   ============================================================ */
#include "js.h"

#ifndef JS_HOST
#define RBUF  ((u16 *)0x9D00000)                 /* до 400x300 цветов */
#define ZBUF  ((float *)0x9D40000)               /* до 400x300 глубин (1/z) */
#define RMAX  (400 * 300)
void maps_forget(void);

typedef struct { float x, y, z; } v3;
static float fsin(float a) { return (float)js_sin(a); }
static float fcos(float a) { return (float)js_cos(a); }

/* ---------- мир ---------- */
#define MAXBOX 64
struct box { float x0, y0, z0, x1, y1, z1; u8 r, g, b; };
static struct box B[MAXBOX];
static int nbox;
#define NCRY 10
static struct { float x, y, z; int got; } CR[NCRY];
static int ngot;

/* ---------- кадр ---------- */
static u16 *cb; static float *zb;
static int RW = 280, RH = 180;
static float cam_x, cam_y, cam_z, yaw, pitch, cy_, sy_, cp_, sp_, focal;
static float fog_far = 38.0f;
static u8 sky_r = 120, sky_g = 170, sky_b = 230;

static v3 to_view(float x, float y, float z)        /* мир -> камера (z вперёд) */
{
    float dx = x - cam_x, dy = y - cam_y, dz = z - cam_z;
    float x1 = dx * cy_ - dz * sy_, z1 = dx * sy_ + dz * cy_;
    v3 r; r.x = x1; r.y = dy * cp_ - z1 * sp_; r.z = dy * sp_ + z1 * cp_;
    return r;
}
/* треугольник в экранных координатах: x, y — точки, w — 1/z */
struct sv { float x, y, w; };
static void raster(struct sv a, struct sv b, struct sv c, u16 col)
{
    if (a.y > b.y) { struct sv t = a; a = b; b = t; }
    if (a.y > c.y) { struct sv t = a; a = c; c = t; }
    if (b.y > c.y) { struct sv t = b; b = c; c = t; }
    if (c.y - a.y < 0.0001f) return;
    int y0 = (int)(a.y + 0.5f), y2 = (int)(c.y + 0.5f);
    if (y0 < 0) y0 = 0;
    if (y2 > RH) y2 = RH;
    for (int y = y0; y < y2; y++) {
        float fy = y + 0.5f;
        float t = (fy - a.y) / (c.y - a.y);
        float xa = a.x + (c.x - a.x) * t, wa = a.w + (c.w - a.w) * t, xb, wb;
        if (fy < b.y) { float u = (b.y - a.y) > 0.0001f ? (fy - a.y) / (b.y - a.y) : 0; xb = a.x + (b.x - a.x) * u; wb = a.w + (b.w - a.w) * u; }
        else { float u = (c.y - b.y) > 0.0001f ? (fy - b.y) / (c.y - b.y) : 0; xb = b.x + (c.x - b.x) * u; wb = b.w + (c.w - b.w) * u; }
        if (xa > xb) { float q = xa; xa = xb; xb = q; q = wa; wa = wb; wb = q; }
        int x0 = (int)(xa + 0.5f), x1 = (int)(xb + 0.5f);
        if (x0 < 0) x0 = 0;
        if (x1 > RW) x1 = RW;
        if (x1 <= x0) continue;
        float dw = (xb - xa) > 0.0001f ? (wb - wa) / (xb - xa) : 0, w = wa + (x0 + 0.5f - xa) * dw;
        u16 *p = cb + y * RW; float *z = zb + y * RW;
        for (int x = x0; x < x1; x++, w += dw) if (w > z[x]) { z[x] = w; p[x] = col; }
    }
}
/* многоугольник (до 8 точек после отсечения) в виде камеры -> экран */
static void poly(v3 *v, int n, u8 r, u8 g, u8 b)
{
    v3 o[8]; int m = 0;
    const float zn = 0.05f;
    for (int i = 0; i < n; i++) {                   /* отсечь всё, что ближе zn */
        v3 a = v[i], c = v[(i + 1) % n];
        if (a.z >= zn) o[m++] = a;
        if ((a.z >= zn) != (c.z >= zn) && m < 8) {
            float t = (zn - a.z) / (c.z - a.z);
            v3 q; q.x = a.x + (c.x - a.x) * t; q.y = a.y + (c.y - a.y) * t; q.z = zn; o[m++] = q;
        }
    }
    if (m < 3) return;
    float zs = 0;
    struct sv s[8];
    for (int i = 0; i < m; i++) {
        float iw = 1.0f / o[i].z;
        s[i].x = RW * 0.5f + o[i].x * focal * iw; s[i].y = RH * 0.5f - o[i].y * focal * iw; s[i].w = iw;
        zs += o[i].z;
    }
    float area = 0;                                 /* задняя грань (по часовой на экране) — не рисуем */
    for (int i = 0; i < m; i++) { int j = (i + 1) % m; area += s[i].x * s[j].y - s[j].x * s[i].y; }
    if (area >= 0) return;
    float f = zs / m / fog_far;                     /* туман */
    if (f > 1) f = 1;
    f = f * f;
    u16 col = rgb_color((int)(r + (sky_r - r) * f), (int)(g + (sky_g - g) * f), (int)(b + (sky_b - b) * f));
    for (int i = 1; i + 1 < m; i++) raster(s[0], s[i], s[i + 1], col);
}
/* четырёхугольник мира с нормалью n (свет от солнца) */
static void quad(v3 a, v3 b, v3 c, v3 d, v3 n, u8 r, u8 g, u8 bb)
{
    static const v3 sun = { 0.45f, 0.8f, 0.35f };
    float l = n.x * sun.x + n.y * sun.y + n.z * sun.z;
    float k = 0.45f + 0.55f * (l > 0 ? l : 0);
    v3 v[4] = { to_view(a.x, a.y, a.z), to_view(b.x, b.y, b.z), to_view(c.x, c.y, c.z), to_view(d.x, d.y, d.z) };
    if (v[0].z < 0.05f && v[1].z < 0.05f && v[2].z < 0.05f && v[3].z < 0.05f) return;
    poly(v, 4, (u8)(r * k), (u8)(g * k), (u8)(bb * k));
}
static v3 V(float x, float y, float z) { v3 r; r.x = x; r.y = y; r.z = z; return r; }
static void draw_box(const struct box *q)
{
    float a = q->x0, b = q->x1, c = q->y0, d = q->y1, e = q->z0, f = q->z1;
    quad(V(a, d, e), V(b, d, e), V(b, d, f), V(a, d, f), V(0, 1, 0), q->r, q->g, q->b);          /* верх */
    quad(V(a, c, f), V(b, c, f), V(b, c, e), V(a, c, e), V(0, -1, 0), q->r, q->g, q->b);         /* низ */
    quad(V(a, c, e), V(b, c, e), V(b, d, e), V(a, d, e), V(0, 0, -1), q->r, q->g, q->b);         /* перед (z0) */
    quad(V(b, c, f), V(a, c, f), V(a, d, f), V(b, d, f), V(0, 0, 1), q->r, q->g, q->b);
    quad(V(a, c, f), V(a, c, e), V(a, d, e), V(a, d, f), V(-1, 0, 0), q->r, q->g, q->b);
    quad(V(b, c, e), V(b, c, f), V(b, d, f), V(b, d, e), V(1, 0, 0), q->r, q->g, q->b);
}
static void draw_floor(void)                         /* пол — клетками 4x4 (для тумана и точности) */
{
    for (int i = -10; i < 10; i++)
        for (int j = -10; j < 10; j++) {
            float x = i * 4.0f, z = j * 4.0f;
            float dx = x + 2 - cam_x, dz = z + 2 - cam_z;
            if (dx * dx + dz * dz > (fog_far + 6) * (fog_far + 6)) continue;
            int ch = (i + j) & 1;
            quad(V(x, 0, z), V(x + 4, 0, z), V(x + 4, 0, z + 4), V(x, 0, z + 4), V(0, 1, 0), ch ? 96 : 84, ch ? 170 : 150, ch ? 92 : 80);
        }
}
static void draw_crystal(float x, float y, float z, float t)   /* восьмигранник, крутится */
{
    float r = 0.35f, h = 0.55f, ca = fcos(t), sa = fsin(t);
    v3 top = V(x, y + h, z), bot = V(x, y - h, z), m[4];
    for (int i = 0; i < 4; i++) {
        float ax = (i == 0 ? 1 : i == 2 ? -1 : 0), az = (i == 1 ? 1 : i == 3 ? -1 : 0);
        m[i] = V(x + (ax * ca - az * sa) * r, y, z + (ax * sa + az * ca) * r);
    }
    for (int i = 0; i < 4; i++) {
        v3 a = m[i], b = m[(i + 1) % 4];
        float nx = (a.x + b.x) * 0.5f - x, nz = (a.z + b.z) * 0.5f - z;
        v3 v1[3] = { to_view(top.x, top.y, top.z), to_view(b.x, b.y, b.z), to_view(a.x, a.y, a.z) };
        v3 v2[3] = { to_view(bot.x, bot.y, bot.z), to_view(a.x, a.y, a.z), to_view(b.x, b.y, b.z) };
        int k = 150 + (int)(100 * (nx * 0.6f + nz * 0.8f) / r);
        if (k > 255) k = 255;
        if (k < 60) k = 60;
        poly(v1, 3, (u8)(k * 3 / 5), (u8)k, 255);
        poly(v2, 3, (u8)(k * 2 / 5), (u8)(k * 4 / 5), 230);
    }
}

/* ---------- игра ---------- */
static float px, py, pz, vy;                         /* игрок: ноги */
static int on_ground, playing, won, best_ms, started;
static u32 t_start, t_last, t_win;
static const float EYE = 1.5f, RAD = 0.3f, HGT = 1.7f;
static u32 rnd_s = 12345;
static int rnd(int n) { rnd_s = rnd_s * 1103515245u + 12345u; return (int)((rnd_s >> 16) % (u32)n); }
static void add_box(float x0, float y0, float z0, float x1, float y1, float z1, int r, int g, int b)
{
    if (nbox >= MAXBOX) return;
    struct box *q = &B[nbox++];
    q->x0 = x0; q->y0 = y0; q->z0 = z0; q->x1 = x1; q->y1 = y1; q->z1 = z1; q->r = r; q->g = g; q->b = b;
}
static void make_level(void)
{
    nbox = 0;
    add_box(-40, 0, -40, 40, 3, -39, 150, 140, 130); add_box(-40, 0, 39, 40, 3, 40, 150, 140, 130);   /* стены вокруг */
    add_box(-40, 0, -39, -39, 3, 39, 150, 140, 130); add_box(39, 0, -39, 40, 3, 39, 150, 140, 130);
    static const u8 pal[6][3] = { { 200, 90, 70 }, { 220, 180, 70 }, { 90, 130, 210 }, { 170, 100, 190 }, { 230, 140, 60 }, { 110, 180, 180 } };
    for (int i = 0; i < 6; i++) {                                    /* лестницы из платформ к башням */
        float a = i * 1.047f, cx = fcos(a) * 20, cz = fsin(a) * 20;
        const u8 *c = pal[i];
        for (int s = 0; s < 4; s++) {
            float d = 8 + s * 3.2f, x = fcos(a) * d, z = fsin(a) * d, hgt = 0.9f + s * 0.9f;
            add_box(x - 1.2f, 0, z - 1.2f, x + 1.2f, hgt, z + 1.2f, c[0], c[1], c[2]);
        }
        add_box(cx - 2, 0, cz - 2, cx + 2, 4.6f, cz + 2, c[0] * 4 / 5, c[1] * 4 / 5, c[2] * 4 / 5);   /* башня */
    }
    add_box(-3, 0, -3, 3, 1.0f, 3, 200, 200, 210);                                   /* центр */
    add_box(-1.5f, 1.0f, -1.5f, 1.5f, 2.2f, 1.5f, 180, 180, 200);
    for (int i = 0; i < 10; i++) {                                    /* разбросанные ящики */
        float x = (float)(rnd(60) - 30), z = (float)(rnd(60) - 30);
        if (x * x + z * z < 49) continue;
        add_box(x - 1, 0, z - 1, x + 1, 0.8f + rnd(3) * 0.2f, z + 1, 160, 120, 80);   /* до 1.2: прыжок берёт 1.4 */
    }
    /* кристаллы: на башнях, на центре и на ящиках */
    int k = 0;
    for (int i = nbox - 1; i >= 4 && k < NCRY; i--) {
        struct box *q = &B[i];
        if (q->y1 < 1.6f && k >= 4 && rnd(3)) continue;
        CR[k].x = (q->x0 + q->x1) / 2; CR[k].z = (q->z0 + q->z1) / 2; CR[k].y = q->y1 + 0.9f; CR[k].got = 0;
        int dup = 0;
        for (int j = 0; j < k; j++) { float dx = CR[j].x - CR[k].x, dz = CR[j].z - CR[k].z; if (dx * dx + dz * dz < 4) dup = 1; }
        if (!dup) k++;
    }
    while (k < NCRY) { CR[k].x = (float)(rnd(60) - 30); CR[k].z = (float)(rnd(60) - 30); CR[k].y = 0.9f; CR[k].got = 0; k++; }
    ngot = 0;
}
static void new_game(void)
{
    rnd_s = timer_ticks() * 2654435761u + 7;
    make_level();
    px = 0; pz = -14; py = 0; vy = 0; yaw = 0; pitch = -0.08f;
    playing = 1; won = 0; started = 1;
    t_start = t_last = timer_ticks();
}
static int hits(float x, float y, float z)          /* игрок с ногами в (x,y,z) упирается в коробку? */
{
    for (int i = 0; i < nbox; i++) {
        struct box *q = &B[i];
        if (x + RAD > q->x0 && x - RAD < q->x1 && z + RAD > q->z0 && z - RAD < q->z1 && y + HGT > q->y0 && y < q->y1 - 0.01f) return i + 1;
    }
    return 0;
}
static float ground_at(float x, float y, float z)   /* высота опоры под ногами */
{
    float g = 0;
    for (int i = 0; i < nbox; i++) {
        struct box *q = &B[i];
        if (x + RAD > q->x0 && x - RAD < q->x1 && z + RAD > q->z0 && z - RAD < q->z1 && q->y1 <= y + 0.05f && q->y1 > g) g = q->y1;
    }
    return g;
}
static void step(float dt)
{
    float fw = 0, st = 0, turn = 0;
    if (kbd_held[128 + 0x48] || kbd_held[0x11]) fw += 1;
    if (kbd_held[128 + 0x50] || kbd_held[0x1F]) fw -= 1;
    if (kbd_held[0x1E]) st -= 1;
    if (kbd_held[0x20]) st += 1;
    if (kbd_held[128 + 0x4B] || kbd_held[0x10]) turn -= 1;
    if (kbd_held[128 + 0x4D] || kbd_held[0x12]) turn += 1;
    if (kbd_held[128 + 0x49]) pitch += 1.2f * dt;
    if (kbd_held[128 + 0x51]) pitch -= 1.2f * dt;
    if (pitch > 0.9f) pitch = 0.9f;
    if (pitch < -0.9f) pitch = -0.9f;
    yaw += turn * 2.2f * dt;
    float sp = 6.0f * dt, s = fsin(yaw), c = fcos(yaw);
    float mx = (fw * s + st * c) * sp, mz = (fw * c - st * s) * sp;
    /* шаг на невысокую ступеньку — сам */
    if (!hits(px + mx, py, pz)) px += mx;
    else if (on_ground && !hits(px + mx, py + 0.45f, pz)) { px += mx; py += 0.45f; }
    if (!hits(px, py, pz + mz)) pz += mz;
    else if (on_ground && !hits(px, py + 0.45f, pz + mz)) { pz += mz; py += 0.45f; }
    if (kbd_held[0x39] && on_ground) { vy = 7.5f; on_ground = 0; }
    vy -= 20.0f * dt;
    float ny = py + vy * dt, g = ground_at(px, py, pz);
    if (vy <= 0 && ny <= g) { ny = g; vy = 0; on_ground = 1; }
    else {
        on_ground = 0;
        if (vy > 0 && hits(px, ny, pz)) { vy = 0; ny = py; }
    }
    py = ny;
    for (int i = 0; i < NCRY; i++) {
        if (CR[i].got) continue;
        float dx = CR[i].x - px, dz = CR[i].z - pz, dy = CR[i].y - (py + 0.9f);
        if (dx * dx + dz * dz < 1.0f && dy * dy < 1.4f) { CR[i].got = 1; ngot++; sound_fx(880 + ngot * 60, 60); }
    }
    if (ngot == NCRY && !won) {
        won = 1; playing = 0; t_win = timer_ticks();
        int ms = (int)((t_win - t_start) * 1000u / TIMER_HZ);
        if (!best_ms || ms < best_ms) best_ms = ms;
        char line[64], old[200]; const char *u = user_name();
        int sec = ms / 1000, pts = sec < 999 ? 999 - sec : 1;
        ksprintf(line, "%d %s\n", pts, u[0] ? u : "player");
        int n = fs_read_file("/var/crystals.hi", old, sizeof old - 1); if (n < 0) n = 0; old[n] = 0;
        char out[260]; int o = 0, put = 0, lines = 0;
        for (char *p = old; *p && lines < 3; ) {        /* лучшие 3: по очкам */
            char *e = p; while (*e && *e != '\n') e++;
            int v = 0; for (char *q = p; *q >= '0' && *q <= '9'; q++) v = v * 10 + *q - '0';
            if (!put && pts > v) { int l = strlen(line); memcpy(out + o, line, l); o += l; put = 1; lines++; }
            if (lines < 3) { int l = e - p; memcpy(out + o, p, l); o += l; out[o++] = '\n'; lines++; }
            p = *e ? e + 1 : e;
        }
        if (!put && lines < 3) { int l = strlen(line); memcpy(out + o, line, l); o += l; }
        fs_write_file("/var/crystals.hi", out, o);
    }
}
static void render(void)
{
    cy_ = fcos(yaw); sy_ = -fsin(yaw);
    cp_ = fcos(pitch); sp_ = fsin(pitch);
    cam_x = px; cam_y = py + EYE; cam_z = pz;
    focal = RW * 0.62f;
    for (int y = 0; y < RH; y++) {                      /* небо — переход сверху вниз */
        u16 c = rgb_color(60 + 60 * y / RH, 110 + 60 * y / RH, 200 + 30 * y / RH);
        u16 *p = cb + y * RW; float *z = zb + y * RW;
        for (int x = 0; x < RW; x++) { p[x] = c; z[x] = 0; }
    }
    draw_floor();
    for (int i = 0; i < nbox; i++) {
        float dx = (B[i].x0 + B[i].x1) / 2 - cam_x, dz = (B[i].z0 + B[i].z1) / 2 - cam_z;
        if (dx * dx + dz * dz > (fog_far + 40) * (fog_far + 40)) continue;
        draw_box(&B[i]);
    }
    float t = (float)(timer_ticks() % (TIMER_HZ * 1000)) / TIMER_HZ;
    for (int i = 0; i < NCRY; i++) if (!CR[i].got) draw_crystal(CR[i].x, CR[i].y + 0.15f * fsin(t * 2 + i), CR[i].z, t * 1.8f + i);
}

/* ---------- окно ---------- */
static int win_w = 560, win_h = 380;
static void tm(char *s, int ms) { ksprintf(s, "%d:%d%d.%d", ms / 60000, ms / 10000 % 6, ms / 1000 % 10, ms / 100 % 10); }
static void g3_draw(int x, int y, int w, int h)
{
    win_w = w; win_h = h;
    int rw = w / 2, rh = h / 2;
    while (rw * rh > RMAX) { rw = rw * 7 / 8; rh = rh * 7 / 8; }
    RW = rw > 16 ? rw : 16; RH = rh > 16 ? rh : 16;
    cb = RBUF; zb = ZBUF;
    if (!started) {
        gfx_rect(x, y, w, h, rgb_color(30, 40, 70));
        gfx_text(x + w / 2 - gfx_tw(T("Crystals 3D")) / 2, y + 30, T("Crystals 3D"), rgb_color(150, 210, 255));
        static const char *help[] = { "Collect all 10 crystals as fast as you can!", "W / Up - forward, S / Down - back", "Left / Right - turn, A / D - step aside", "Space - jump, PageUp / PageDown - look up / down", "Enter - start", 0 };
        for (int i = 0; help[i]; i++) gfx_text(x + w / 2 - gfx_tw(T(help[i])) / 2, y + 70 + i * 18, T(help[i]), i == 4 ? YELLOW : WHITE);
        gfx_text_fit(x + 10, y + h - 20, T("Runix 3D engine: triangles, z-buffer, light and fog - all on the processor."), DARKGRAY, w - 20, 1);
        return;
    }
    render();
    gfx_blit16(cb, RW, RH, x, y, w, h);
    char s[80], a[20];
    int ms = (int)(((won ? t_win : timer_ticks()) - t_start) * 1000u / TIMER_HZ);
    tm(a, ms);
    ksprintf(s, "%s %d / %d   %s", T("Crystals:"), ngot, NCRY, a);
    gfx_rect(x + 6, y + 6, gfx_tw(s) + 10, 14, rgb_color(20, 30, 50));
    gfx_text(x + 11, y + 9, s, WHITE);
    gfx_rect(x + w / 2 - 3, y + h / 2, 7, 1, WHITE); gfx_rect(x + w / 2, y + h / 2 - 3, 1, 7, WHITE);   /* прицел */
    if (won) {
        char b[20]; tm(b, best_ms);
        ksprintf(s, "%s %s   (%s %s)", T("All crystals! Time:"), a, T("best"), b);
        gfx_rect(x + w / 2 - gfx_tw(s) / 2 - 10, y + h / 2 - 30, gfx_tw(s) + 20, 44, rgb_color(40, 140, 70));
        gfx_text(x + w / 2 - gfx_tw(s) / 2, y + h / 2 - 22, s, WHITE);
        gfx_text(x + w / 2 - gfx_tw(T("Enter - play again")) / 2, y + h / 2 - 2, T("Enter - play again"), WHITE);
    }
}
static int g3_key(int k)
{
    if (k == '\n' && (!started || won)) { maps_forget(); new_game(); desk_redraw(); return 1; }
    if (k == KEY_ESC && started) { started = 0; playing = 0; desk_redraw(); return 1; }
    if (started) return 1;                          /* клавиши — игре (идём по нажатым) */
    return 0;
}
static int g3_tick(void)
{
    if (!started || !playing) return 0;
    u32 now = timer_ticks();
    float dt = (float)(now - t_last) / TIMER_HZ;
    if (dt <= 0) return 1;
    if (dt > 0.1f) dt = 0.1f;
    t_last = now;
    step(dt);
    desk_redraw();
    return 1;
}
int g3d_op(int op, int n, char *buf)
{
    int *p = (int *)buf;
    switch (op) {
    case 110: started = 0; return 1;
    case 111: g3_draw(p[0], p[1], p[2], p[3]); return 1;
    case 112: return 1;
    case 113: return g3_key(n);
    case 114: return g3_tick();
    case 115: started = 0; playing = 0; return 1;
    }
    return -1;
}
#else
int g3d_op(int op, int n, char *buf) { (void)op; (void)n; (void)buf; return -1; }
#endif
