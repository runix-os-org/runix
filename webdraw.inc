/* ============================================================
   webdraw.inc — рисование страницы, щелчки по ней и поиск текста.
   Окно страницы: px, py — левый верх, pw x ph — размер;
   scroll — на сколько страница прокручена вниз.
   ============================================================ */

static int clx0, cly0, clx1, cly1;      /* в эту рамку рисуем (окно страницы) */
static int dark_page;
static int rich_hover;                  /* ссылка под мышью: её слова подчёркнуты */                   /* страница без своего оформления в тёмном окне */

static int gnight;
static u16 dmap(u16 c);                      /* ночной режим (клавиша K): любая страница — тёмная */
/* светлота наоборот, оттенок тот же: белое -> чёрное, синее остаётся синим. text — буквы: не темнее середины */
static u16 night(u16 c, int text)
{
    if (c == 0xFFFF) return c;
    u32 rgb = gfx_rgb(c);
    int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int sh = 255 - mx - mn;
    r += sh; g += sh; b += sh;
    if (!text) { r = r * 7 / 8; g = g * 7 / 8; b = b * 7 / 8; }        /* фон — чуть глубже чёрного */
    else {
        int l = (r * 3 + g * 6 + b) / 10;
        if (l < 170) { int k = 170 - l; r += (255 - r) * k / 255; g += (255 - g) * k / 255; b += (255 - b) * k / 255; }
    }
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return rgb_color(r, g, b);
}
static u16 dmap_text(u16 c) { return dark_page == 2 ? night(c, 1) : dmap(c); }

static u16 dmap(u16 c)
{
    if (dark_page == 2) return night(c, 0);
    if (!dark_page) return c;
    if (c == BLACK) return 29;
    if (c == WHITE) return 18;
    u32 rgb = gfx_rgb(c);
    int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
    if (b > r + g + 60) return LIGHTBLUE;
    return c;
}

static void crect(int x, int y, int w, int h, u16 c)
{
    int x1 = x + w, y1 = y + h;
    if (x < clx0) x = clx0;
    if (y < cly0) y = cly0;
    if (x1 > clx1) x1 = clx1;
    if (y1 > cly1) y1 = cly1;
    if (x1 > x && y1 > y) gfx_rect(x, y, x1 - x, y1 - y, c);
}

/* буквы, залитые переходом или картинкой (background-clip:text): цвет точки (xx, yy) слова it, нарисованного в (x, y) */
static const struct item *fill_it;
static int fill_x, fill_y;
static u16 text_fill(int xx, int yy, u16 col)
{
    const struct item *it = fill_it;
    if (!it) return col;
    if (it->fl & 64) {
        int k = it->c2;
        if (k >= MAX_IMGS || imgs[k].h <= 0 || !imgs[k].pix) return col;
        int iw = imgs[k].w, ih = imgs[k].h, rx = (xx - fill_x) % iw, ry = (yy - fill_y) % ih;
        if (rx < 0) rx += iw;
        if (ry < 0) ry += ih;
        return imgs[k].pix[ry * iw + rx];
    }
    u32 a = gfx_rgb(it->c1), b = gfx_rgb(it->c2);
    int t = it->fl & 16 ? (yy - fill_y) * 256 / (it->gh ? it->gh : 1) : (xx - fill_x) * 256 / (it->w ? it->w : 1);
    if (t < 0) t = 0;
    if (t > 256) t = 256;
    return rgb_dither((a >> 16 & 255) + ((int)(b >> 16 & 255) - (int)(a >> 16 & 255)) * t / 256,
                      (a >> 8 & 255) + ((int)(b >> 8 & 255) - (int)(a >> 8 & 255)) * t / 256,
                      (a & 255) + ((int)(b & 255) - (int)(a & 255)) * t / 256, xx, yy);
}

static void draw_glyph(int x, int y, int ch, int gw, int gh, u16 col)
{
    if (x + gw <= clx0 || x >= clx1 || y + gh <= cly0 || y >= cly1) return;
    const u8 *g16 = 0, *g8 = 0;
    static const u8 arrows[4][8] = { { 0x00,0x20,0x60,0xFE,0x60,0x20,0x00,0 }, { 0x10,0x38,0x7C,0x10,0x10,0x10,0x10,0 },
                                     { 0x00,0x08,0x0C,0xFE,0x0C,0x08,0x00,0 }, { 0x10,0x10,0x10,0x10,0x7C,0x38,0x10,0 } };
    if (ch >= 14 && ch <= 24) ch = "+oEcRx/.23/"[ch - 14];    /* в растровом шрифте этих знаков нет — похожие */
    if (ch >= 3 && ch <= 6) g8 = arrows[ch - 3];            /* (4.5) стрелки: растрового рисунка у них не было */
    else if (gw == 8 && gh == 16 && (ch < 128 || cyr_index(ch) >= 0)) g16 = vga_font16(ch);
    else g8 = glyph8(ch);
    for (int j = 0; j < gh; j++) {
        int yy = y + j;
        if (yy < cly0 || yy >= cly1) continue;
        u8 bits = g16 ? g16[j] : g8[j * 8 / gh];
        if (!bits) continue;
        for (int i = 0; i < gw; i++) {
            int xx = x + i;
            if (xx < clx0 || xx >= clx1) continue;
            int sb = g16 ? i : i * 8 / gw;
            if (bits & (0x80 >> sb)) gfx_pixel(xx, yy, fill_it ? text_fill(xx, yy, col) : col);
        }
    }
}

static void draw_picture(int x, int y, int w, int h, int idx)
{
    const u16 *pix = img_pix(idx);
    int iw = imgs[idx].w, ih = imgs[idx].h;
    int j0 = cly0 - y > 0 ? cly0 - y : 0, j1 = cly1 - y < h ? cly1 - y : h;
    int i0 = clx0 - x > 0 ? clx0 - x : 0, i1 = clx1 - x < w ? clx1 - x : w;
    for (int j = j0; j < j1; j++) {
        const u16 *row = pix + (j * ih / h) * iw;
        if (iw == w) for (int i = i0; i < i1; i++) gfx_pixel(x + i, y + j, row[i]);
        else for (int i = i0; i < i1; i++) gfx_pixel(x + i, y + j, row[i * iw / w]);
    }
}

/* Заливка плашки: сплошной цвет или переход c1 -> c2 (gdir 1 сверху вниз, 2 слева направо),
   углы скруглены радиусом rad. Переход рисуем с подмешиванием — без полос. */
static void box_fill(int x, int y, int w, int h, int rad, u16 c1, u16 c2, int gdir)
{
    if (w <= 0 || h <= 0) return;
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    u32 a = gfx_rgb(c1), b = gfx_rgb(c2);
    int ar = a >> 16 & 255, ag = a >> 8 & 255, ab = a & 255, br = b >> 16 & 255, bg = b >> 8 & 255, bb = b & 255;
    int j0 = cly0 - y > 0 ? cly0 - y : 0, j1 = cly1 - y < h ? cly1 - y : h;
    for (int j = j0; j < j1; j++) {
        int yy = y + j, in = 0;
        if (rad) {
            int dy = j < rad ? rad - j : (j >= h - rad ? j - (h - rad) + 1 : 0);
            if (dy) in = rad - isqrt(rad * rad - dy * dy);
        }
        int x0 = x + in, x1 = x + w - in;
        if (!gdir) { crect(x0, yy, x1 - x0, 1, c1); continue; }
        if (x0 < clx0) x0 = clx0;
        if (x1 > clx1) x1 = clx1;
        if (gdir == 1) {
            int t = j * 256 / h;
            int r = ar + (br - ar) * t / 256, g = ag + (bg - ag) * t / 256, bl = ab + (bb - ab) * t / 256;
            for (int xx = x0; xx < x1; xx++) gfx_pixel(xx, yy, rgb_dither(r, g, bl, xx, yy));
        } else {
            for (int xx = x0; xx < x1; xx++) {
                int t = (xx - x) * 256 / w;
                gfx_pixel(xx, yy, rgb_dither(ar + (br - ar) * t / 256, ag + (bg - ag) * t / 256, ab + (bb - ab) * t / 256, xx, yy));
            }
        }
    }
}

/* Фоновая картинка в плашке: mode — размер (0 как есть, 1 cover, 2 contain) | повтор << 2 (0 да, 1 нет, 2 по x, 3 по y) | по центру << 4 */
static void draw_bgimg(int x, int y, int w, int h, int idx, int mode, int dx, int dy)
{
    if (idx < 0 || idx >= MAX_IMGS || imgs[idx].h <= 0 || !imgs[idx].pix || w <= 0 || h <= 0) return;
    const u16 *pix = img_pix(idx);
    int iw = imgs[idx].w, ih = imgs[idx].h;
    int size = mode & 3, rep = mode >> 2 & 3, center = mode >> 4 & 1;
    int sw = iw, sh = ih;
    if (size == 1 || size == 2) {                           /* cover / contain: масштаб в 1/256 */
        int sx = w * 256 / iw, sy = h * 256 / ih;
        int sc = size == 1 ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy);
        sw = iw * sc / 256; sh = ih * sc / 256;
        if (sw < 1) sw = 1;
        if (sh < 1) sh = 1;
        center = 1;
        if (size == 1) rep = 1;
    }
    int ox = x + (center ? (w - sw) / 2 : dx), oy = y + (center ? (h - sh) / 2 : dy);
    int cx0 = x > clx0 ? x : clx0, cy0 = y > cly0 ? y : cly0;
    int cx1 = x + w < clx1 ? x + w : clx1, cy1 = y + h < cly1 ? y + h : cly1;
    int tilex = rep == 0 || rep == 2, tiley = rep == 0 || rep == 3;
    for (int yy = cy0; yy < cy1; yy++) {
        int ry = yy - oy;
        if (tiley) { ry %= sh; if (ry < 0) ry += sh; }
        else if (ry < 0 || ry >= sh) continue;
        const u16 *row = pix + (sh == ih ? ry : ry * ih / sh) * iw;
        for (int xx = cx0; xx < cx1; xx++) {
            int rx = xx - ox;
            if (tilex) { rx %= sw; if (rx < 0) rx += sw; }
            else if (rx < 0 || rx >= sw) continue;
            gfx_pixel(xx, yy, row[sw == iw ? rx : rx * iw / sw]);
        }
    }
}

/* цвет тени: фон страницы, затемнённый на четверть */
static u16 shadow_color(void)
{
    u32 c = gfx_rgb(canvas_bg);
    return rgb_color((c >> 16 & 255) * 3 / 4, (c >> 8 & 255) * 3 / 4, (c & 255) * 3 / 4);
}

/* (4.4) полупрозрачная плашка (rgba, opacity): смешать с тем, что уже нарисовано */
static void box_blend(int x, int y, int w, int h, int rad, u16 c, int a)
{
    if (w <= 0 || h <= 0) return;
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    for (int j = 0; j < h; j++) {
        int yy = y + j, in = 0;
        if (yy < cly0 || yy >= cly1) continue;
        if (rad) { int dy = j < rad ? rad - j : (j >= h - rad ? j - (h - rad) + 1 : 0); if (dy) in = rad - isqrt(rad * rad - dy * dy); }
        int x0 = x + in, x1 = x + w - in;
        if (x0 < clx0) x0 = clx0;
        if (x1 > clx1) x1 = clx1;
        for (int xx = x0; xx < x1; xx++) gfx_blend(xx, yy, c, a);
    }
}
/* (4.4) рамка пунктиром: отрезки по 4 точки через 3 */
static void dash_rect(int x, int y, int w, int h, int horiz, u16 c)
{
    if (horiz) for (int k = 0; k < w; k += 7) crect(x + k, y, w - k < 4 ? w - k : 4, h, c);
    else for (int k = 0; k < h; k += 7) crect(x, y + k, w, h - k < 4 ? h - k : 4, c);
}
static void draw_box(struct item *it, int x, int y)
{
    int bt = it->off & 255, br = it->off >> 8 & 255, bb = it->off >> 16 & 255, bl = it->off >> 24 & 255;
    int gdir = it->fl & 16 ? 1 : it->fl & 32 ? 2 : 0;
    int rad = it->rad == 255 ? 1000 : it->rad;
    u16 bc = dmap(it->c2);
    if (it->sh) box_fill(x + it->sh / 2, y + it->sh, it->w, it->h, rad, shadow_color(), 0, 0);
    int bmax = bt > br ? bt : br;
    if (bb > bmax) bmax = bb;
    if (bl > bmax) bmax = bl;
    if (rad && bmax && it->c1 != 0xFFFF) {                 /* скруглённая рамка: внешняя плашка цвета рамки, внутри — фон */
        box_fill(x, y, it->w, it->h, rad, bc, 0, 0);
        box_fill(x + bl, y + bt, it->w - bl - br, it->h - bt - bb, rad > bmax ? rad - bmax : 0, dmap(it->c1), dark_page == 2 ? night(it->len, 0) : it->len, gdir);
    } else {
        if (it->c1 != 0xFFFF && it->face && !gdir) box_blend(x, y, it->w, it->h, rad, dmap(it->c1), it->face);
        else if (it->c1 != 0xFFFF) box_fill(x, y, it->w, it->h, rad, dmap(it->c1), dark_page == 2 ? night(it->len, 0) : it->len, gdir);
        if (it->gw) draw_bgimg(x + bl, y + bt, it->w - bl - br, it->h - bt - bb, it->gw - 1, it->gh, it->bx, it->by);
        if (it->fl & 128) {
            if (bt) dash_rect(x, y, it->w, bt, 1, bc);
            if (bb) dash_rect(x, y + it->h - bb, it->w, bb, 1, bc);
            if (bl) dash_rect(x, y, bl, it->h, 0, bc);
            if (br) dash_rect(x + it->w - br, y, br, it->h, 0, bc);
            return;
        }
        if (bt) crect(x + (rad ? rad / 2 : 0), y, it->w - (rad ? rad : 0), bt, bc);
        if (bb) crect(x + (rad ? rad / 2 : 0), y + it->h - bb, it->w - (rad ? rad : 0), bb, bc);
        if (bl) crect(x, y + (rad ? rad / 2 : 0), bl, it->h - (rad ? rad : 0), bc);
        if (br) crect(x + it->w - br, y + (rad ? rad / 2 : 0), br, it->h - (rad ? rad : 0), bc);
        return;
    }
    if (it->gw) draw_bgimg(x + bl, y + bt, it->w - bl - br, it->h - bt - bb, it->gw - 1, it->gh, it->bx, it->by);
}

/* слово шрифтом сайта: буквы с мягкими краями, ширина каждой — своя */
/* то же на увеличенном экране: буквы сразу настоящего размера (px * масштаб) — чёткие */
static void draw_face_text_scaled(const struct item *it, int x, int y, const char *t, u16 col, int sc)
{
    int fi = it->face - 1, px = it->rad * sc / 256;
    const struct ttf_face *f = &faces[fi].t;
    int S = ttf_scale(f, px);
    int asc = ttf_fs(f->asc, S) >> 6, desc = -ttf_fs(f->desc, S) >> 6;
    int base = y * sc / 256 + (it->gh * sc / 256 - (asc + desc)) / 2 + asc;
    int c0 = clx0 * sc / 256, c1 = clx1 * sc / 256, r0 = cly0 * sc / 256, r1 = cly1 * sc / 256, x0 = x * sc / 256;
    const short *adv = adv_table(fi, px);
    int pen = 0;
    for (int k = 0; k < it->len; k++) {
        int ch = (u8)t[k];
        if (ch != ' ') {
            const struct ttf_gent *g = glyph_get(fi, px, ch);
            if (g && g->w) {
                const u8 *bm = wcache.pool + g->off;
                int gx = x0 + (pen >> 6) + g->left, gy = base + g->top;
                for (int j = 0; j < g->h; j++) {
                    int yy = gy + j;
                    if (yy < r0 || yy >= r1) continue;
                    for (int i = 0; i < g->w; i++) {
                        int a = bm[j * g->w + i], xx = gx + i;
                        if (!a || xx < c0 || xx >= c1) continue;
                        u16 cc = fill_it ? text_fill(xx * 256 / sc, yy * 256 / sc, col) : col;
                        gfx_blend_phys(xx, yy, cc, a);
                        if ((it->fl & 1) && xx + 1 < c1) gfx_blend_phys(xx + 1, yy, cc, a);
                    }
                }
            }
        }
        pen += adv[ch];
    }
}

static void draw_face_text(const struct item *it, int x, int y, const char *t, u16 col)
{
    if (gfx_scaled()) { draw_face_text_scaled(it, x, y, t, col, gfx_scale()); return; }
    int fi = it->face - 1, px = it->rad;
    const struct ttf_face *f = &faces[fi].t;
    int S = ttf_scale(f, px);
    int asc = ttf_fs(f->asc, S) >> 6, desc = -ttf_fs(f->desc, S) >> 6;
    int base = y + (it->gh - (asc + desc)) / 2 + asc;
    const short *adv = adv_table(fi, px);
    int pen = 0;
    for (int k = 0; k < it->len; k++) {
        int ch = (u8)t[k];
        if (ch != ' ') {
            const struct ttf_gent *g = glyph_get(fi, px, ch);
            if (g && g->w) {
                const u8 *bm = wcache.pool + g->off;
                int gx = x + (pen >> 6) + g->left, gy = base + g->top;
                if (gx < clx1 && gx + g->w + 1 > clx0 && gy < cly1 && gy + g->h > cly0)
                    for (int j = 0; j < g->h; j++) {
                        int yy = gy + j;
                        if (yy < cly0 || yy >= cly1) continue;
                        for (int i = 0; i < g->w; i++) {
                            int a = bm[j * g->w + i], xx = gx + i;
                            if (!a || xx < clx0 || xx >= clx1) continue;
                            u16 cc = fill_it ? text_fill(xx, yy, col) : col;
                            gfx_blend(xx, yy, cc, a);
                            if ((it->fl & 1) && xx + 1 < clx1) gfx_blend(xx + 1, yy, cc, a);
                        }
                    }
            }
        }
        pen += adv[ch];
    }
}

static int vid_shown;                                       /* встроенное видео сейчас на экране */
static int ov_on, ov_x, ov_y, ov_w, ov_h;                    /* (4.4) видео поверх страницы: где (от угла страницы) */
static void rich_draw(int px, int py, int pw, int ph, int scroll)
{
    vid_shown = 0; ov_on = 0;
    clx0 = px; cly0 = py; clx1 = px + pw; cly1 = py + ph;
    int was_dark = gfx_dark_get();
    dark_page = gnight ? 2 : was_dark && !rich_author && !canvas_set;
    gfx_dark(0);
    crect(px, py, pw, ph, dmap(canvas_bg));
    int ch = rich_h > ph ? rich_h : ph;
    if (canvas_gdir) box_fill(px, py - scroll, pw, ch, 0, dmap(canvas_bg), dark_page == 2 ? night(canvas_bg2, 0) : canvas_bg2, canvas_gdir);   /* переход на всю страницу */
    if (canvas_img >= 0) draw_bgimg(px, py - scroll, pw, ch, canvas_img, canvas_mode, 0, 0);           /* текстура страницы */
    int csp = 0, cst[16][4], ox0 = clx0, oy0 = cly0, ox1 = clx1, oy1 = cly1;
    for (int i = 0; i < ri_n; i++) {
        struct item *it = &ritems[i];
        int y = it->y - scroll + py, x = it->x + px;
        if (it->type == IT_CLIP) {                          /* (4.4) overflow: hidden */
            if (csp < 16) { cst[csp][0] = clx0; cst[csp][1] = cly0; cst[csp][2] = clx1; cst[csp][3] = cly1; }
            csp++;
            if (x > clx0) clx0 = x; if (y > cly0) cly0 = y; if (x + it->w < clx1) clx1 = x + it->w; if (y + it->h < cly1) cly1 = y + it->h;
            if (clx1 < clx0) clx1 = clx0; if (cly1 < cly0) cly1 = cly0;
            continue;
        }
        if (it->type == IT_CLIPEND) { if (csp > 0 && --csp < 16) { clx0 = cst[csp][0]; cly0 = cst[csp][1]; clx1 = cst[csp][2]; cly1 = cst[csp][3]; } continue; }
        if (it->fl & 8) continue;
        if (y + (it->type == IT_TEXT ? it->gh : it->h) + it->sh < cly0 || y >= cly1) continue;
        if (it->type == IT_BOX) {
            draw_box(it, x, y);
        } else if (it->type == IT_TEXT) {
            u16 col = dmap_text(it->c1);
            const char *t = RTEXT + it->off;
            int gw = it->gw, gh = it->gh;
            if (i == ghit_l) crect(x + ghit_c * gw, y, ghit_n * gw, gh, YELLOW);
            if (x >= clx1 || x + it->w <= clx0) continue;
            fill_it = it->fl & 112 ? it : 0; fill_x = x; fill_y = y;
            if (it->fl & 128) {                             /* (4.4) курсив: строки букв полосами, верх — правее */
                int s0 = cly0, s1 = cly1, band = gh >= 24 ? 4 : 3;
                u8 f = it->fl; it->fl &= ~128;
                for (int j = 0; j < gh; j += band) {
                    cly0 = y + j > s0 ? y + j : s0; cly1 = y + j + band < s1 ? y + j + band : s1;
                    if (cly0 >= cly1) continue;
                    int sx = (gh - j) / 5;
                    if (it->face && faces[it->face - 1].state == 1 && faces[it->face - 1].t.upem > 0) { fill_x = x + sx; draw_face_text(it, x + sx, y, t, col); }
                    else for (int k = 0; k < it->len; k++) { if (t[k] == ' ') continue; draw_glyph(x + sx + k * gw, y, (u8)t[k], gw, gh, col); if (f & 1) draw_glyph(x + sx + k * gw + 1, y, (u8)t[k], gw, gh, col); }
                }
                cly0 = s0; cly1 = s1; it->fl = f; fill_it = 0;
                goto deco;
            }
            if (it->face && faces[it->face - 1].state == 1 && faces[it->face - 1].t.upem > 0) { draw_face_text(it, x, y, t, col); fill_it = 0; goto deco; }
            /* шрифт сайта ещё не загружен или уже сброшен (идёт загрузка новой страницы) — рисуем системными буквами */
            for (int k = 0; k < it->len; k++) {
                int cx = x + k * gw;
                if (cx + gw <= clx0) continue;
                if (cx >= clx1) break;
                if (t[k] == ' ') continue;
                draw_glyph(cx, y, (u8)t[k], gw, gh, col);
                if (it->fl & 1) draw_glyph(cx + 1, y, (u8)t[k], gw, gh, col);
            }
            fill_it = 0;
        deco:
            if ((it->fl & 2) || (it->link && it->link == rich_hover)) crect(x, y + gh, it->w, gh >= 32 ? 2 : 1, col);
            if (it->fl & 4) crect(x, y + gh / 2, it->w, 1, col);
        } else if (it->type == IT_VID) {
            const char *vu = it->link && it->link <= nlinks ? links[it->link - 1] : "";
            if (y >= cly0 && y + it->h <= cly1 && x + it->w <= clx1 && video_inline_is(vu)) { video_draw(x, y, it->w, it->h); vid_shown = 1; }   /* играет здесь */
            else {
                int idx = (int)it->c2 - 1;
                if (idx >= 0 && idx < MAX_IMGS && imgs[idx].h > 0 && imgs[idx].pix) draw_picture(x, y, it->w, it->h - 24, idx);
                else crect(x, y, it->w, it->h - 24, rgb_color(0, 0, 0));
                crect(x, y + it->h - 24, it->w, 24, rgb_color(30, 30, 40));
                int cx = x + it->w / 2, cy = y + (it->h - 24) / 2;      /* кружок с треугольником "пуск" */
                for (int dy = -18; dy <= 18; dy++) for (int dx = -18; dx <= 18; dx++)
                    if (dx * dx + dy * dy <= 324 && cx + dx >= clx0 && cx + dx < clx1 && cy + dy >= cly0 && cy + dy < cly1) gfx_pixel(cx + dx, cy + dy, rgb_color(240, 50, 50));
                for (int k = 0; k < 14; k++) crect(cx - 5 + k, cy - 10 + k * 10 / 14, 1, 20 - k * 20 / 14 > 0 ? 20 - k * 20 / 14 : 1, rgb_color(255, 255, 255));
                const char *b = vu;
                for (const char *q = vu; *q && *q != '?'; q++) if (*q == '/') b = q + 1;
                for (int k = 0; b[k] && b[k] != '?' && (k + 2) * 8 < it->w; k++) if (y + it->h - 16 >= cly0 && y + it->h - 8 < cly1) draw_glyph(x + 8 + k * 8, y + it->h - 16, (u8)b[k], 8, 8, rgb_color(255, 255, 255));
            }
        } else if (it->type == IT_IMG) {
            int idx = (int)it->c2 - 1;
            if (idx >= 0 && idx < MAX_IMGS && imgs[idx].h > 0 && imgs[idx].pix) draw_picture(x, y, it->w, it->h, idx);
            else {
                crect(x, y, it->w, it->h, dmap(LIGHTGRAY));
                crect(x, y, it->w, 1, DARKGRAY); crect(x, y + it->h - 1, it->w, 1, DARKGRAY);
                crect(x, y, 1, it->h, DARKGRAY); crect(x + it->w - 1, y, 1, it->h, DARKGRAY);
                const char *t = RTEXT + it->off;
                int n = it->len;
                for (int k = 0; k < n && (k + 1) * 8 + 8 < it->w && it->h >= 12; k++) draw_glyph(x + 4 + k * 8, y + 4, (u8)t[k], 8, 8, dmap(BLACK));
            }
        }
    }
    clx0 = ox0; cly0 = oy0; clx1 = ox1; cly1 = oy1;
    /* (4.4) видео страницы (MediaSource) играет, а места ему в раскладке нет (плеер YouTube строит
       себя на CSS, который Runix не повторяет) — рисуем поверх страницы посередине, 16:9 */
    if (!vid_shown && video_inline_mse_on()) {
        int seen = 0;
        for (int i = 0; i < ri_n && !seen; i++)
            if (ritems[i].type == IT_VID && ritems[i].link && ritems[i].link <= nlinks && video_inline_is(links[ritems[i].link - 1])) seen = 1;
        if (!seen) {
            int vw = pw, vh = pw * 9 / 16;
            if (vh > ph) { vh = ph; vw = ph * 16 / 9; }
            int vx = px + (pw - vw) / 2, vy = py + (ph - vh) / 2;
            crect(px, py, pw, ph, rgb_color(0, 0, 0));
            video_draw(vx, vy, vw, vh); vid_shown = 1;
            ov_on = 1; ov_x = vx - px; ov_y = vy - py; ov_w = vw; ov_h = vh;
            if (yt_cc && yt_cap[0]) {                   /* (4.4) субтитры YouTube — внизу картинки, до двух строк */
                int cols = (vw - 24) / 8, l = strlen(yt_cap), lines = l > cols ? 2 : 1;
                char a[120], b[120]; int cut = l;
                if (lines == 2) { cut = cols < l ? cols : l; while (cut > cols / 2 && yt_cap[cut] != ' ') cut--; if (yt_cap[cut] != ' ') cut = cols < l ? cols : l; }
                ksprintf(a, "%.*s", cut < 119 ? cut : 119, yt_cap);
                ksprintf(b, "%.*s", cols < 119 ? cols : 119, yt_cap + cut + (yt_cap[cut] == ' '));
                int by = vy + vh - 26 - lines * 12;
                for (int n = 0; n < lines; n++) {
                    const char *s = n ? b : a; int tw = gfx_tw(s);
                    gfx_rect(vx + (vw - tw) / 2 - 4, by + n * 12 - 1, tw + 8, 12, rgb_color(8, 8, 8));
                    gfx_text(vx + (vw - tw) / 2, by + n * 12 + 1, s, rgb_color(255, 255, 255));
                }
            }
        }
    } else if (yt_embed_page()) {
        /* (4.4) встроенный плеер YouTube до пуска: его кнопки — на CSS, которого Runix не рисует.
           Своя заставка: название и красная кнопка; щелчок, пробел или K — playVideo() самого плеера */
        crect(px, py, pw, ph, rgb_color(0, 0, 0));
        int cx = px + pw / 2, cy = py + ph / 2;
        for (int dy = -24; dy <= 24; dy++) for (int dx = -34; dx <= 34; dx++) {
            int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            if ((ax <= 26 || ay <= 16 || (ax - 26) * (ax - 26) + (ay - 16) * (ay - 16) <= 64) && cx + dx >= clx0 && cx + dx < clx1 && cy + dy >= cly0 && cy + dy < cly1)
                gfx_pixel(cx + dx, cy + dy, rgb_color(255, 0, 51));
        }
        for (int k = 0; k < 18; k++) crect(cx - 7 + k, cy - 12 + k * 12 / 18, 1, 24 - k * 24 / 18 > 0 ? 24 - k * 24 / 18 : 1, rgb_color(255, 255, 255));
        if (title[0]) gfx_text(px + 12, py + 12, title, rgb_color(255, 255, 255));
        gfx_text(cx - 13 * 8 / 2 - 40, cy + 40, T(yt_starting ? "Starting..." : "Click or press Space to play"), rgb_color(200, 200, 200));
    }
    gfx_dark(was_dark);
}

/* что под точкой страницы: номер ссылки (>0), картинка для просмотра (<0) или 0 */
static int rich_hit(int x, int y)
{
    for (int i = ri_n - 1; i >= 0; i--) {
        struct item *it = &ritems[i];
        if (it->fl & 8) continue;
        int h = it->type == IT_TEXT ? it->gh : it->h;
        if (x < it->x || x >= it->x + it->w || y < it->y || y >= it->y + h) continue;
        if (it->type == IT_IMG) {
            if (it->link) return it->link;
            int idx = (int)it->c2 - 1;
            if (idx >= 0 && idx < MAX_IMGS && imgs[idx].h > 0) return -(idx + 1);
        } else if (it->link) return it->link;
    }
    return 0;
}

/* поиск слова: с места (item, chr) вперёд; 1 — нашли */
static int rich_find(const char *needle, int from_item, int from_chr, int *item, int *chr)
{
    int n = strlen(needle);
    if (!n) return 0;
    for (int i = from_item < 0 ? 0 : from_item; i < ri_n; i++) {
        struct item *it = &ritems[i];
        if (it->type != IT_TEXT) continue;
        const char *t = RTEXT + it->off;
        for (int c = i == from_item ? from_chr : 0; c + n <= it->len; c++) {
            int k = 0;
            while (k < n && lower(t[c + k]) == lower(needle[k])) k++;
            if (k == n) { *item = i; *chr = c; return 1; }
        }
    }
    return 0;
}

/* Показать страницу из s (HTML или простой текст) */
static void rich_render(const char *s, int len, int plain)
{
    u32 t0 = timer_ticks(), t1 = t0;
    if (rich_dirty || s != rsrc || len != rsrc_len) {
        rich_dirty = 0;
        rich_load(s, len, plain, s == (const char *)page);
        t1 = timer_ticks();
    }
    rich_layout(gwidth - 17);
    (void)t0; (void)t1;
    memcpy(title, rtitle, 44);
}

/* Та же страница, другая ширина окна (или крупность букв): без нового разбора и без скачивания */
static void rich_relayout(void)
{
    nlinks = 0; img_seen = 0; field_seen = form_seen = 0; cur_form = -1; gal_n = 0;
    rich_layout(gwidth - 17);
}
