/* RUNIX-RIGHTS: var   (4.5) права в песочнице: tools/ruxsign.py -> /sys/rux.sig */
/* race — гонки в окне RuniDesk (вид из-за машины, дорога уходит вдаль).
   Как это нарисовано: экран ниже горизонта — это строки, и каждая строка
   — кусок дороги на своём расстоянии: чем ближе к горизонту, тем дальше
   и тем уже дорога ("перспектива"). Повороты — каждая следующая строка
   чуть сдвинута вбок, сдвиг растёт (получается изгиб).
   Машина едет сама. Влево/вправо (или A/D) — руль, вниз (S) — тормоз,
   вверх (W) — газ сильнее. На повороте машину сносит наружу; на траве —
   медленно. Обгоняй машины, не врезайся: 3 жизни. Q — выход.
   Рекорды — в /var/race.hi. */
#include "app.h"
RUNIX_WINDOW_APP;

#define W    304
#define H    116                    /* поле; ниже — строка подсказки */
#define HOR  40                     /* горизонт */
#define ROWS (H - HOR)              /* строк дороги */
#define Z0   60                     /* расстояние до нижней строки */
#define SEG  100                    /* длина куска трассы */
#define NSEG 512                    /* кусков в круге */
#define CARS 6
#define MAXSPD 46

static signed char curve[NSEG];     /* изгиб каждого куска: -3..3 */
static int pos, speed, plx;         /* где мы на трассе; скорость; место поперёк дороги (-256..256 — края) */
static int lives, score, over, crash_t, steer, steer_t, brake_t, boost_t, sky_x, passed;
static int car_z[CARS], car_x[CARS], car_c[CARS], car_v[CARS];
static int line_cx[H], line_hw[H];  /* середина и полуширина дороги в каждой строке */

static int seg_curve(int z) { return curve[(z / SEG) % NSEG]; }

static void make_track(void)
{
    int i = 0;
    while (i < NSEG) {
        int len = 10 + rnd(30), c = rnd(7) - 3;
        if (rnd(3) == 0) c = 0;                     /* прямые тоже нужны */
        for (int k = 0; k < len && i < NSEG; k++) curve[i++] = c;
    }
    for (int k = 0; k < 20; k++) curve[k] = 0;      /* старт — по прямой */
}

static void place_car(int i, int z)
{
    static const int lanes[3] = { -150, 0, 150 };
    static const int colors[5][3] = { { 220, 40, 40 }, { 40, 120, 230 }, { 250, 210, 40 }, { 40, 190, 80 }, { 230, 120, 220 } };
    int c = rnd(5);
    car_z[i] = z; car_x[i] = lanes[rnd(3)];
    car_c[i] = rgb(colors[c][0], colors[c][1], colors[c][2]);
    car_v[i] = 14 + rnd(12);                        /* они тоже едут, но медленнее нас */
}

static void reset(void)
{
    make_track();
    pos = 0; speed = 0; plx = 0; lives = 3; score = 0; over = 0; crash_t = 0; passed = 0;
    steer = 0; steer_t = 0; brake_t = 0; boost_t = 0;
    for (int i = 0; i < CARS; i++) place_car(i, 1500 + i * 900 + rnd(400));
}

static int num(char *s, int n, int v)
{
    int d[10], k = 0;
    do { d[k++] = v % 10; v /= 10; } while (v);
    while (k) s[n++] = '0' + d[--k];
    return n;
}
static int add(char *s, int n, const char *t) { while (*t) s[n++] = *t++; return n; }

/* машина: w — ширина в точках, (x, y) — середина низа */
static void draw_car(int x, int y, int w, int c)
{
    int h = w * 11 / 20;
    if (w < 4) { fill_rect(x - 1, y - 1, 2, 1, c); return; }
    fill_rect(x - w / 2, y - h * 6 / 10, w, h * 6 / 10, c);                    /* кузов */
    fill_rect(x - w * 3 / 10, y - h, w * 6 / 10, h * 4 / 10 + 1, c);           /* крыша */
    fill_rect(x - w * 2 / 10, y - h + h / 8, w * 4 / 10, h * 2 / 10 + 1, rgb(150, 210, 255));   /* заднее стекло */
    fill_rect(x - w / 2, y - h / 4, w / 6 + 1, h / 8 + 1, rgb(255, 40, 40));   /* фонари */
    fill_rect(x + w / 2 - w / 6 - 1, y - h / 4, w / 6 + 1, h / 8 + 1, rgb(255, 40, 40));
    fill_rect(x - w / 2, y, w / 5 + 1, h / 6 + 1, 0);                           /* колёса */
    fill_rect(x + w / 2 - w / 5 - 1, y, w / 5 + 1, h / 6 + 1, 0);
}

static void draw(void)
{
    for (int y = 0; y < HOR; y += 4) fill_rect(0, y, W, 4, rgb(60 + y * 3, 130 + y * 2, 255));   /* небо */
    fill_rect(230 - sky_x / 4 % 40, 8, 14, 14, rgb(255, 240, 120));                            /* солнце */
    for (int i = 0; i < 9; i++) {                                                             /* горы: сдвигаются на поворотах */
        int mx = ((i * 53 - sky_x / 8) % 360 + 360) % 360 - 30, mh = 8 + (i * 7) % 12;
        for (int k = 0; k < mh; k++) fill_rect(mx - k * 2, HOR - mh + k, k * 4 + 2, 1, rgb(90, 110 + k * 3, 150));
    }
    /* дорога: снизу вверх, сдвиг на повороте растёт как dx += изгиб */
    int x = 0, dx = 0;
    for (int y = H - 1; y > HOR; y--) {
        if (y <= HOR + 3) { fill_rect(0, y, W, 1, rgb(120, 170, 150)); line_cx[y] = W / 2; line_hw[y] = 0; continue; }   /* дымка у горизонта */
        int r = y - HOR, z = pos + Z0 * ROWS / r;
        dx += seg_curve(z);
        x += dx;
        int hw = r * 2 + 2;
        int cx = W / 2 + x / 64 - plx * hw / 256;
        line_cx[y] = cx; line_hw[y] = hw;
        int stripe = (z / 40) & 1;
        fill_rect(0, y, W, 1, stripe ? rgb(40, 170, 60) : rgb(30, 140, 50));                   /* трава */
        int rb = hw / 8 + 1;
        fill_rect(cx - hw - rb, y, rb, 1, stripe ? 15 : 12);                                  /* бордюр */
        fill_rect(cx + hw, y, rb, 1, stripe ? 15 : 12);
        fill_rect(cx - hw, y, hw * 2, 1, stripe ? grey(9) : grey(10));                         /* асфальт */
        if (stripe) { int lw = hw / 24 + 1; fill_rect(cx - hw / 3 - lw / 2, y, lw, 1, 15); fill_rect(cx + hw / 3 - lw / 2, y, lw, 1, 15); }   /* разметка */
    }
    /* машины соперников: сначала дальние */
    int order[CARS], n = 0;
    for (int i = 0; i < CARS; i++) { int d = car_z[i] - pos; if (d > Z0 && d < Z0 * ROWS) order[n++] = i; }
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++) if (car_z[order[b]] > car_z[order[a]]) { int t = order[a]; order[a] = order[b]; order[b] = t; }
    for (int k = 0; k < n; k++) {
        int i = order[k], r = Z0 * ROWS / (car_z[i] - pos), y = HOR + r;
        if (y <= HOR + 3 || y >= H) continue;
        draw_car(line_cx[y] + car_x[i] * line_hw[y] / 256, y, line_hw[y] * 2 * 46 / 256 + 2, car_c[i]);
    }
    /* наша машина */
    int shake = (plx > 256 || plx < -256) && speed ? (pos / 7) % 2 : 0;
    if (!over) {
        if (!crash_t || (crash_t / 3) % 2 == 0) draw_car(W / 2 + steer * 3, H - 3 - shake, 52, rgb(250, 250, 250));
    }
    char s[64];
    int m = 0;
    m = add(s, m, "Score "); m = num(s, m, score);
    m = add(s, m, "  "); m = num(s, m, speed * 5); m = add(s, m, " km/h  Lives ");
    s[m++] = '0' + lives; s[m] = 0;
    fill_rect(0, 0, m * 8 + 4, 10, rgb(0, 0, 80));
    draw_text(2, 1, s, 15);
    fill_rect(0, H, W, 12, grey(5));
    draw_text(4, H + 2, over ? "GAME OVER. Space: again" : "Left/Right steer, Down brake", 15);
    draw_text(W - 48, H + 2, "Q:quit", 7);
    if (over) { fill_rect(W / 2 - 66, 26, 132, 62, rgb(0, 0, 60)); hiscore_draw("/var/race.hi", W / 2 - 60, 30, 0); }
}

static void step(void)
{
    if (crash_t) { crash_t--; speed = 0; if (!crash_t && lives <= 0) { over = 1; hiscore_add("/var/race.hi", score); } return; }
    int offroad = plx > 256 || plx < -256;
    int top = offroad ? 14 : boost_t ? MAXSPD : MAXSPD - 8;
    if (brake_t) { speed -= 3; brake_t--; }
    else if (speed < top) speed += speed < 20 ? 2 : 1;
    if (speed > top) speed -= 2;
    if (speed < 0) speed = 0;
    if (boost_t) boost_t--;
    if (steer_t) { plx += steer * (12 + speed / 3); steer_t--; } else steer = 0;
    int c = seg_curve(pos + Z0 * 2);
    plx -= c * speed * speed / 300;                 /* на повороте сносит наружу */
    sky_x += c * speed / 4;
    if (plx > 420) plx = 420;
    if (plx < -420) plx = -420;
    if (offroad && speed > 10 && pos % 9 == 0) note(70, 15);   /* трясёт по траве */
    pos += speed;
    score += speed / 8;
    for (int i = 0; i < CARS; i++) {
        car_z[i] += car_v[i];
        int d = car_z[i] - pos;
        if (d < 0) {                                    /* обогнали */
            score += 50; passed++;
            place_car(i, pos + Z0 * ROWS + rnd(1500));
            note(900, 20);
        } else if (d < Z0 + 30 && d > Z0 - 30 + 0 && plx - car_x[i] < 110 && car_x[i] - plx < 110) {   /* врезались */
            lives--; crash_t = 30; speed = 0;
            play("T200 L16 O2 C <B <A <G");
            car_z[i] = pos + Z0 * ROWS + 800;
        }
    }
    if (speed && (pos / 600) % 2 == 0 && pos % 600 < speed) note(60 + speed * 3, 12);   /* рёв мотора */
}

int main(const char *args)
{
    (void)args;
    if (!in_window()) { puts("race works in a RuniDesk window: win race\n"); return 0; }
    rnd_seed = ticks();
    reset();
    for (;;) {
        while (key_ready()) {
            int k = getkey();
            if (k == 'q' || k == 'Q' || k == KEY_ESC) { music_stop(); return 0; }
            if (over) { if (k == ' ') reset(); continue; }
            if (k == KEY_LEFT || k == 'a' || k == 'A') { steer = -1; steer_t = 3; }
            if (k == KEY_RIGHT || k == 'd' || k == 'D') { steer = 1; steer_t = 3; }
            if (k == KEY_DOWN || k == 's' || k == 'S') brake_t = 4;
            if (k == KEY_UP || k == 'w' || k == 'W') boost_t = 40;
        }
        if (!over) step();
        draw();
        sleep_ms(30);
    }
}
