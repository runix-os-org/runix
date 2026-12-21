/* ============================================================
   weblay.inc — раскладка страницы: из дерева и стилей получается
   плоский список предметов (ritems[]), который потом рисуется.

   Предмет — плашка (цвет фона и рамка), слово (кусок текста одним
   цветом и размером) или картинка. Список в порядке рисования:
   сначала плашка блока, потом всё, что внутри.

   Блоки идут друг под другом. Внутри блока текст и "строчные"
   элементы (ссылки, <b>, <img>, кнопки) складываются в строки
   (struct ictx — текущая строка). Таблицы, flex и grid — отдельно.
   ============================================================ */

#define RI_BIG   20000                  /* предметов на странице (с верхней памятью); (4.1) 10000 -> 20000 */
#ifdef __x86_64__
#define RI_SMALL 2500
#else
#define RI_SMALL 2000                    /* (4.4) 32 бита: модулю тесно (это только для машин меньше 96 МБ) */
#endif
#define RTEXT    ((char *)BIG(8) + usb_low)       /* буквы всех слов подряд; usb_low — (4.4) сколько в начале занял USB */
#define RT_SIZE  ((int)(BIG_SIZE - 64 - usb_low))
#define IT_BOX   1
#define IT_TEXT  2
#define IT_IMG   3
#define IT_VID   4                       /* <video>: экран, щелчок — играет прямо на странице (c2 — номер ссылки) */
#define IT_CLIP  5                       /* (4.4) overflow: hidden — дальше рисуем только в этой рамке */
#define IT_CLIPEND 6                     /* (4.4) конец рамки */
struct item { int y; short x, w, h; u16 c1, c2, link; u32 off; u16 len; u8 type, fl, gw, gh, rad, sh, face; short bx, by; };
/* у слова (IT_TEXT) с шрифтом сайта: face — номер шрифта + 1, rad — размер в точках */
/* у плашки (IT_BOX): c1 фон (0xFFFF — нет), c2 цвет рамки, off — толщины рамки, len — второй цвет перехода,
   fl 16/32 — переход сверху вниз / слева направо, gw — фоновая картинка (номер + 1), gh — как её класть,
   rad — скругление углов, sh — тень */
#ifdef __x86_64__
#define ritems_small ((struct item *)0x6FE0000)     /* 64 бита: модулю тесно — в свободную память (111.9 МБ, 90 КБ) */
#else
static struct item ritems_small[RI_SMALL + 1];
#endif
static struct item *ritems = ritems_small;   /* последний — запасной, если предметов слишком много */
static int ri_max = RI_SMALL;
static int ri_n, rt_n, upool_base;
static int rn_link;                     /* номер ссылки, внутри которой мы сейчас */
static int g_mbx;                       /* нижний отступ последнего ребёнка (схлопывается с отступом блока) */
static int rn_form = -1;                /* номер формы, внутри которой мы сейчас */
static int ab_depth;                    /* (4.4) внутри absolute */
static int mk_kind, mk_num;             /* маркер списка для следующего блока */
struct ictx;
static void pseudo_part(int n, const struct style *st, struct ictx *c, int which);

#ifdef RICH_DEBUG
static int g_cur_node;                  /* только для отладки на Mac (tools/rich): чей это предмет */
static u16 dbg_node[RI_BIG + 1];
#endif
static int add_item(int type, int x, int y, int w, int h)
{
    int k = ri_n < ri_max ? ri_n++ : ri_max;
#ifdef RICH_DEBUG
    dbg_node[k] = g_cur_node;
#endif
    struct item *it = &ritems[k];
    memset(it, 0, sizeof(*it));
    it->type = type; it->x = x > 30000 ? 30000 : x < -30000 ? -30000 : x; it->y = y; it->w = w > 30000 ? 30000 : w < 0 ? 0 : w; it->h = h; it->link = rn_link;
    return k;
}
static void shift_range(int a, int b, int dx, int dy)
{
    for (int i = a; i < b && i < ri_max; i++) { ritems[i].x += dx; ritems[i].y += dy; }
}

/* ---------- память-"арена" для временных массивов (таблицы, flex) ---------- */
#define ARENA_SIZE (48 * 1024)
#ifdef __x86_64__
static char arena[ARENA_SIZE] __attribute__((aligned(8)));
#else
#define arena web_arena                    /* (4.5) в переменных ядра (uni.c): модулю тесно */
#endif
static int ar_n;
static void *ar_alloc(int n)
{
    n = (n + 7) & ~7;
    if (ar_n + n > ARENA_SIZE) return 0;
    void *p = arena + ar_n;
    ar_n += n;
    return p;
}

/* ---------- символы текста: & -> буква, UTF-8 -> наш код ---------- */
static const struct { const char *n; u16 cp; } ents[] = {
    {"amp;",'&'},{"lt;",'<'},{"gt;",'>'},{"quot;",'"'},{"apos;",'\''},{"nbsp;",0xA0},{"copy;",0xA9},{"reg;",0xAE},{"trade;",0x2122},
    {"hellip;",0x2026},{"mdash;",0x2014},{"ndash;",0x2013},{"laquo;",0xAB},{"raquo;",0xBB},{"lsquo;",0x2018},{"rsquo;",0x2019},
    {"ldquo;",0x201C},{"rdquo;",0x201D},{"middot;",0xB7},{"bull;",0x2022},{"times;",0xD7},{"divide;",0xF7},{"euro;",0x20AC},
    {"pound;",'L'},{"yen;",'Y'},{"cent;",'c'},{"sect;",'S'},{"deg;",0xB0},{"plusmn;",0xB1},{"larr;",0x2190},{"rarr;",0x2192},
    {"uarr;",0x2191},{"darr;",0x2193},{"auml;",0xE4},{"ouml;",0xF6},{"uuml;",0xFC},{"Auml;",0xC4},{"Ouml;",0xD6},{"Uuml;",0xDC},
    {"szlig;",0xDF},{"eacute;",0xE9},{"egrave;",0xE8},{"ecirc;",0xEA},{"agrave;",0xE0},{"acirc;",0xE2},{"ccedil;",0xE7},
    {"iuml;",0xEF},{"icirc;",0xEE},{"ocirc;",0xF4},{"ucirc;",0xFB},{"ugrave;",0xF9},{"aacute;",0xE1},{"iacute;",0xED},
    {"oacute;",0xF3},{"uacute;",0xFA},{"ntilde;",0xF1},{"Eacute;",0xC9},{"iexcl;",0xA1},{"iquest;",0xBF},{"ensp;",0x20},
    {"emsp;",0x20},{"thinsp;",0x20},{"zwnj;",0},{"zwj;",0},{"shy;",0},{0,0}};

/* код буквы для показа (0 — пропустить) */
static int page_code(int cp)
{
    switch (cp) {
    case 0xA0: return 1;                                    /* неразрывный пробел */
    case 0x200B: case 0x200C: case 0x200D: case 0xFEFF: case 0xAD: return 0;
    case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0x2018: case 0x2019: return '\'';
    case 0x201C: case 0x201D: case 0x201E: return '"';
    case 0x2026: return 21;                                 /* (4.5) 14..24 — знаки, которые есть в системном шрифте (code_to_cp) */
    case 0x2022: case 0xB7: case 0x25CF: return 7;
    case 0xB1: return 14;                                   /* раньше ± был «+», а ° — «o»: терялся смысл */
    case 0xB0: return 15;
    case 0x20AC: return 16;
    case 0xA9: return 17;
    case 0xAE: return 18;
    case 0x2122: return 'T';
    case 0xD7: return 19;
    case 0xF7: return 20;
    case 0xB2: return 22;
    case 0xB3: return 23;
    case 0xBD: return 24;
    case 0x2039: return '<';
    case 0x203A: return '>';
    case 0x2190: return 3;                                  /* (4.5) стрелки — свои рисунки (draw_arrow), раньше были < > ^ v */
    case 0x2191: return 4;
    case 0x2192: return 5;
    case 0x2193: return 6;
    case 0x2009: case 0x2002: case 0x2003: return ' ';
    }
    return cp_to_code(cp);
}

/* следующая буква текста: ' ' — пробел, '\n' — перевод строки, 0 — ничего */
static int rc_char(const char **pp, const char *end, int raw)
{
    const u8 *p = (const u8 *)*pp;
    unsigned c = *p++;
    if (c == '&' && !raw) {
        const char *s = (const char *)p;
        if (s < end && *s == '#') {
            int v = 0, i = 1, hex = s[1] == 'x' || s[1] == 'X';
            if (hex) i++;
            for (; s + i < end && s[i] != ';' && i < 10; i++) {
                int d = hexd(s[i]);
                if (hex ? d < 0 : (s[i] < '0' || s[i] > '9')) break;
                v = hex ? v * 16 + d : v * 10 + s[i] - '0';
            }
            if (s + i < end && s[i] == ';') { *pp = s + i + 1; int k = page_code(v); return k == 1 ? 1 : k; }
        } else {
            for (int k = 0; ents[k].n; k++) {
                int l = strlen(ents[k].n);
                if (s + l <= end && !memcmp(s, ents[k].n, l)) { *pp = s + l; int cp = ents[k].cp; if (!cp) return 0; return page_code(cp); }
            }
        }
        *pp = (const char *)p;
        return '&';
    }
    if (c >= 0xC0 && c < 0xF8 && !raw || (c >= 0xC0 && c < 0xF8)) {         /* UTF-8 */
        unsigned cp = c;
        int more = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        cp &= c < 0xE0 ? 0x1F : c < 0xF0 ? 0x0F : 0x07;
        for (int i = 0; i < more; i++) {
            if ((const char *)p >= end || (*p & 0xC0) != 0x80) break;
            cp = (cp << 6) | (*p++ & 0x3F);
        }
        *pp = (const char *)p;
        return page_code(cp);
    }
    *pp = (const char *)p;
    if (c == '\r') return 0;
    if (c == '\n') return '\n';
    if (c == '\t' || c == ' ' || c == '\f') return ' ';
    if (c < 32 || c >= 128) return 0;
    return c;
}

/* ---------- связь с остальным браузером: ссылки, формы, картинки ---------- */
static int rlink(const char *href)
{
    if (!href[0] || href[0] == '#' || starts_ci(href, "javascript:") || nlinks >= MAX_LINKS) return 0;
    memcpy(links[nlinks], href, sizeof(links[0]) - 1);
    links[nlinks][sizeof(links[0]) - 1] = 0;
    link_img[nlinks] = 0;
    return ++nlinks;
}

/* адрес звука/видео: src или первый <source> (WAV — лучше всего) */
static void media_src(int n, char *out, int max)
{
    node_attr(n, "src", out, max);
    if (out[0]) return;
    char ty[40];
    for (int k = rnd[n].first; k; k = rnd[k].next) {
        if (rnd[k].tag != T_SOURCE) continue;
        node_attr(k, "type", ty, sizeof(ty));
        if (!out[0] || starts_ci(ty, "audio/wav") || starts_ci(ty, "audio/x-wav")) node_attr(k, "src", out, max);
    }
}

/* ссылка <a href> или переключатель (меню, <details>, флажок, onclick): номер ссылки или 0 */
static int rn_tognode;
static int rlink_node(int n)
{
    int t = rnd[n].tag;
    char href[160];
    href[0] = 0;
    if (t == T_A) { node_attr(n, "href", href, sizeof(href)); int id = href[0] ? rlink(href) : 0; if (id) return id; }
    if (nlinks >= MAX_LINKS || (rnd[n].flags & F_TEXT)) return 0;
    if (!is_toggler(n) && !(t == T_A && starts_ci(href, "javascript:"))) return 0;
    ksprintf(links[nlinks], "#tog%d", n);
    link_img[nlinks] = 4;
    rn_tognode = n;
    return ++nlinks;
}

/* фоновая картинка (полный адрес): номер в imgs[] или -1 */
static int rbg(const char *full)
{
    for (int k = 0; k < img_seen; k++) if (!strcmp(imgs[k].src, full)) return k;
    if (img_seen >= MAX_IMGS || strlen(full) >= sizeof(imgs[0].src)) return -1;
    int k = img_seen++;
    if (strcmp(imgs[k].src, full)) { imgs[k].h = 0; imgs[k].w = 0; imgs[k].pix = 0; imgs[k].nfr = 0; }
    ksprintf(imgs[k].src, "%s", full);
    return k;
}

static int rimg(const char *src)
{
    if (!src[0] || !memcmp(src, "data:", 5)) return -1;
    int l = strlen(src);
    if (l > 4 && starts_ci(src + l - 5, ".avif")) return -1;           /* .ico теперь умеем (web.c ico_decode) */
    char full[760];
    url_join(url, src, full, sizeof(full));
    if (gal_n < GAL_MAX) { const char *g = strlen(full) < sizeof(gal_src[0]) ? full : src; memcpy(gal_src[gal_n], g, sizeof(gal_src[0]) - 1); gal_src[gal_n][sizeof(gal_src[0]) - 1] = 0; gal_n++; }
    return rbg(full);
}

/* ---------- мерки: сколько места нужно тексту и блокам ---------- */
struct meas { int mode, cur, best, sp; };
static void m_flush(struct meas *m) { if (m->cur > m->best) m->best = m->cur; m->cur = 0; m->sp = 0; }

static void m_text(struct meas *m, const struct style *st, int n)
{
    const char *p = rsrc + rnd[n].off, *end = p + rnd[n].len;
    int raw = rnd[n].flags & F_RAW, ww = 0, wl = 0;           /* ww — ширина слова в 1/64 точки */
    int pre = st->pre, spw = ch_w64(st, ' ') >> 6;
    while (p < end) {
        int ch = rc_char(&p, end, raw);
        if (!ch) continue;
        if (ch == '\n' && pre) { m->cur += ww >> 6; ww = wl = 0; m_flush(m); continue; }
        if ((ch == ' ' || ch == '\n') && !pre) {
            if (wl) {
                int w = (ww + 63) >> 6;
                if (m->mode == 0 || st->nowrap) { if (m->sp && m->cur > 0) m->cur += spw; m->cur += w; if (m->mode) { if (m->cur > m->best) m->best = m->cur; } }
                else if (w > m->best) m->best = w;
                m->sp = 0;
                ww = wl = 0;
            }
            m->sp = 1;
            continue;
        }
        ww += ch_w64(st, ch); wl++;
    }
    if (wl) {
        int w = (ww + 63) >> 6;
        if (m->mode == 0 || st->nowrap) { if (m->sp && m->cur > 0) m->cur += spw; m->cur += w; if (m->mode) { if (m->cur > m->best) m->best = m->cur; } }
        else if (w > m->best) m->best = w;
        m->sp = 0;
    }
}

/* у display:table бывают настоящие строки (tr), а бывает просто блок (у figure в Википедии) */
static int table_has_rows(int n)
{
    for (int c = rnd[n].first; c; c = rnd[c].next) {
        int t = rnd[c].tag;
        if (t == T_TR || t == T_THEAD || t == T_TBODY || t == T_TFOOT) return 1;
    }
    return 0;
}

static int measure_outer(int k, const struct style *cs, int mode, int depth);
static int measure_content(int k, const struct style *cs, int mode, int depth);

static const char *strchr_c(const char *s, char c);
static int img_dims(int n, const struct style *st, int availw, int *dw, int *dh, int *idx);
static int ctl_dims(int n, const struct style *st, int *cw, int *ch);

static int is_block_display(int d) { return d == D_BLOCK || d == D_LIST || d == D_TABLE || d == D_ROW || d == D_ROWG || d == D_CELL || d == D_FLEX || d == D_GRID; }

static void m_children(int parent, const struct style *pst, struct meas *m, int depth)
{
    for (int k = rnd[parent].first; k; k = rnd[k].next) {
        if (rnd[k].flags & F_WSB) m->sp = 1;
        if (rnd[k].flags & F_TEXT) { m_text(m, pst, k); continue; }
        struct style cs;
        compute_style(k, pst, &cs);
        if (cs.display == D_NONE) continue;
        int t = rnd[k].tag;
        if (t == T_BR) { m_flush(m); continue; }
        int w = 0, atom = 0;
        if (t == T_IMG) { int dw, dh, ix; img_dims(k, &cs, 100000, &dw, &dh, &ix); w = dw; atom = 1; }
        else if (t == T_INPUT || t == T_TEXTAREA || t == T_SELECT || t == T_AUDIO || t == T_VIDEO) { int cw, ch; ctl_dims(k, &cs, &cw, &ch); w = cw + rl(&cs.p[1], 0, cs.fpx) + rl(&cs.p[3], 0, cs.fpx) + cs.bw[1] + cs.bw[3]; atom = 1; }
        else if (cs.display == D_CONTENTS) { m_children(k, &cs, m, depth + 1); continue; }
        else if (is_block_display(cs.display)) {
            int mode = m->mode;
            if (pst->display == D_TABLE && (t == T_FIGCAPTION || t == T_CAPTION)) mode = 1;   /* подпись таблицы/рисунка не расширяет его — переносится */
            m_flush(m); w = measure_outer(k, &cs, mode, depth + 1); if (w > m->best) m->best = w; continue;
        }
        else if (cs.display == D_IBLOCK || cs.display == D_IFLEX) { w = measure_outer(k, &cs, m->mode, depth + 1); atom = 1; }
        else { m_children(k, &cs, m, depth + 1); continue; }
        if (atom) {
            if (m->mode == 0) { if (m->sp && m->cur > 0) m->cur += pst->gw; m->cur += w; }
            else if (w > m->best) m->best = w;
            m->sp = 0;
        }
    }
}

static int measure_children(int parent, const struct style *st, int mode, int depth)
{
    struct meas m = { mode, 0, 0, 0 };
    if (depth > 7) return mode ? 48 : 200;
    m_children(parent, st, &m, depth);
    m_flush(&m);
    return m.best;
}

/* таблица: самая широкая строка из ячеек */
static int measure_table(int n, const struct style *tst, int mode, int depth)
{
    int best = 0;
    int sp = tst->coll ? 0 : tst->spacing;
    for (int g = rnd[n].first; g; g = rnd[g].next) {
        if (rnd[g].flags & F_TEXT) continue;
        struct style gs;
        compute_style(g, tst, &gs);
        if (gs.display == D_NONE) continue;
        int rowsfrom = g, single = 0;
        if (gs.display == D_ROW) single = 1;
        for (int r = single ? g : rnd[g].first; r; r = single ? 0 : rnd[r].next) {
            if (rnd[r].flags & F_TEXT) continue;
            struct style rs;
            if (single) rs = gs; else compute_style(r, &gs, &rs);
            if (rs.display != D_ROW) continue;
            int sum = sp;
            for (int c = rnd[r].first; c; c = rnd[c].next) {
                if (rnd[c].flags & F_TEXT) continue;
                struct style cs;
                compute_style(c, &rs, &cs);
                if (cs.display == D_NONE) continue;
                int w = measure_outer(c, &cs, mode, depth + 1);
                char sbuf[12];
                node_attr(c, "colspan", sbuf, sizeof(sbuf));
                (void)sbuf;
                sum += w + sp;
            }
            if (sum > best) best = sum;
        }
        (void)rowsfrom;
    }
    return best;
}

static int measure_content(int k, const struct style *cs, int mode, int depth)
{
    if (depth > 7) return mode ? 48 : 200;
    if ((cs->display == D_TABLE || rnd[k].tag == T_TABLE) && table_has_rows(k)) return measure_table(k, cs, mode, depth);
    if (cs->display == D_FLEX || cs->display == D_IFLEX || cs->display == D_GRID) {
        int sum = 0, mx = 0, cnt = 0;
        for (int c = rnd[k].first; c; c = rnd[c].next) {
            int w;
            if (rnd[c].flags & F_TEXT) { struct meas m = { mode, 0, 0, 0 }; m_text(&m, cs, c); m_flush(&m); w = m.best; }
            else {
                struct style is;
                compute_style(c, cs, &is);
                if (is.display == D_NONE) continue;
                w = measure_outer(c, &is, mode, depth + 1);
            }
            sum += w; cnt++;
            if (w > mx) mx = w;
        }
        if (cs->display == D_GRID) {
            int cols = cs->gcols > 0 ? cs->gcols : 1;
            if (cs->gcols < 0) cols = cnt;
            if (mode == 0) return mx * (cnt < cols ? cnt : cols) + cs->gap * (cols - 1);
            return mx;
        }
        if (cs->fdir == 1) return mx;
        return mode == 0 ? sum + cs->gap * (cnt > 1 ? cnt - 1 : 0) : mx;
    }
    return measure_children(k, cs, mode, depth);
}

static int measure_outer(int k, const struct style *cs, int mode, int depth)
{
    int em = cs->fpx;
    int pl = rl(&cs->p[3], 0, em), pr = rl(&cs->p[1], 0, em);
    int extra = pl + pr + cs->bw[1] + cs->bw[3];
    int ml = cs->m[3].kind == 2 ? rl(&cs->m[3], 0, em) : 0, mr = cs->m[1].kind == 2 ? rl(&cs->m[1], 0, em) : 0;
    int inner;
    if (cs->w.kind == 2 && cs->w.b == 0) { int v = rl(&cs->w, 0, em); return (cs->bsz ? v : v + extra) + ml + mr; }
    inner = measure_content(k, cs, mode, depth) + extra;
    if (cs->maxw.kind == 2 && cs->maxw.b == 0) { int v = rl(&cs->maxw, 0, em); v = cs->bsz ? v : v + extra; if (inner > v) inner = v; }
    if (cs->minw.kind == 2 && cs->minw.b == 0) { int v = rl(&cs->minw, 0, em); v = cs->bsz ? v : v + extra; if (inner < v) inner = v; }
    return inner + ml + mr;
}

/* ---------- строки текста ---------- */
struct ictx {
    int bx0, bw;                        /* место блока целиком */
    int x0, w;                          /* где лежит строка: левый край и ширина (короче, если рядом картинка с обтеканием) */
    int y;                              /* верх текущей строки (или низ последнего блока) */
    int x;                              /* сколько уже занято в строке */
    int lh;                             /* высота строки (0 — пустая) */
    int first;                          /* первый предмет строки */
    int space;                          /* перед следующим словом нужен пробел */
    int pmb;                            /* отступ снизу у прошлого блока */
    int align;
    int lasttext;
    int nat;
    short at_a[24], at_b[24], at_h[24]; /* "неразрывные" предметы строки: от-до и высота */
};

/* ---------- обтекание (float) ----------
   Плавающий блок прижат к левому или правому краю; пока он не кончился по высоте,
   строки рядом с ним короче. Список — на всю страницу (в координатах страницы). */
#define MAX_FL 48
static struct { int x0, x1, y0, y1; u8 side; } flts[MAX_FL];
static int nfl;

/* строка с верхом в c->y: сколько места свободно от плавающих блоков */
static void line_setup(struct ictx *c)
{
    for (int tries = 0; tries < 8; tries++) {
        int l = c->bx0, r = c->bx0 + c->bw, lowest = -1;
        for (int i = 0; i < nfl; i++) {
            if (flts[i].y0 > c->y || c->y >= flts[i].y1 || flts[i].x1 <= c->bx0 || flts[i].x0 >= c->bx0 + c->bw) continue;
            if (flts[i].side == 1 && flts[i].x1 > l) l = flts[i].x1;
            if (flts[i].side == 2 && flts[i].x0 < r) r = flts[i].x0;
            if (lowest < 0 || flts[i].y1 < lowest) lowest = flts[i].y1;
        }
        if (r - l >= 60 || lowest < 0 || r - l >= c->bw) { c->x0 = l; c->w = r - l; return; }
        c->y = lowest;                                      /* слишком узко — строка ниже плавающего блока */
    }
    c->x0 = c->bx0; c->w = c->bw;
}
static int floats_bottom(int side, int y)                   /* для clear: ниже каких плавающих опуститься */
{
    for (int i = 0; i < nfl; i++) if ((flts[i].side & side) && flts[i].y1 > y) y = flts[i].y1;
    return y;
}

static void iinit(struct ictx *c, int x0, int w, int y, int align)
{
    c->bx0 = c->x0 = x0; c->bw = c->w = w; c->y = y; c->x = 0; c->lh = 0; c->first = ri_n; c->space = 0; c->pmb = 0;
    c->align = align; c->lasttext = -1; c->nat = 0;
    if (nfl) line_setup(c);
}

static void iflush(struct ictx *c)
{
    if (c->lh == 0) { c->x = 0; c->space = 0; c->nat = 0; c->lasttext = -1; c->first = ri_n; return; }
    int lh = c->lh, ai = 0;
    for (int i = c->first; i < ri_n && i < ri_max; ) {
        if (ai < c->nat && c->at_a[ai] == i) {
            int dy = (lh - c->at_h[ai]) / 2;
            if (dy > 0) shift_range(i, c->at_b[ai], 0, dy);
            i = c->at_b[ai] > i ? c->at_b[ai] : i + 1;
            ai++;
            continue;
        }
        struct item *it = &ritems[i];
        if (it->type == IT_TEXT) it->y += (lh - it->h) / 2;
        else if (it->type == IT_IMG) it->y += lh - it->h;
        i++;
    }
    int dx = 0;
    if (c->align == 1 || c->align == 3) dx = (c->w - c->x) / 2;
    else if (c->align == 2) dx = c->w - c->x;
    if (dx > 0) shift_range(c->first, ri_n, dx, 0);
    c->y += lh;
    c->x = 0; c->lh = 0; c->first = ri_n; c->space = 0; c->nat = 0; c->lasttext = -1;
    if (nfl) line_setup(c);
}

static void line_begin(struct ictx *c)                      /* первая вещь в строке: сдвинуть вниз на отступ прошлого блока */
{
    if (c->lh == 0 && c->pmb) { c->y += c->pmb; c->pmb = 0; if (nfl && c->x == 0) line_setup(c); }
}

static void add_chunk(struct ictx *c, const struct style *st, const char *wb, int wl, int spw)
{
    if (rt_n + wl + 2 > RT_SIZE) return;
    int fl = (st->bold && (!st->face || st->fsyn) ? 1 : 0) | (st->deco & 1 ? 2 : 0) | (st->deco & 2 ? 4 : 0) | (st->vis ? 8 : 0) | (st->ital ? 128 : 0);
    int px = st->face ? px_of(st->fpx) : 0;
    line_begin(c);
    struct item *it = (c->lasttext >= 0 && c->lasttext == ri_n - 1) ? &ritems[c->lasttext] : 0;
    if (it && it->fl == fl && it->c1 == st->color && !st->tfill && it->face == st->face && it->rad == px && (st->face || it->gw == st->gw) &&
        it->gh == st->gh && it->link == rn_link && it->off + it->len == (u32)rt_n && it->len + wl + 1 < 60000) {
        if (spw) { RTEXT[rt_n++] = ' '; it->len++; }
        for (int i = 0; i < wl; i++) RTEXT[rt_n++] = wb[i] == 1 ? ' ' : wb[i];
        it->len += wl;
        it->w = (text_w64(st, RTEXT + it->off, it->len) + 63) >> 6;
        c->x = it->x - c->x0 + it->w;
    } else {
        if (spw) c->x += spw;
        int w = (text_w64(st, wb, wl) + 63) >> 6;
        int k = add_item(IT_TEXT, c->x0 + c->x, c->y, w, st->gh);
        it = &ritems[k];
        it->c1 = st->color; it->fl = fl; it->gh = st->gh; it->off = rt_n; it->len = wl;
        it->face = st->face; it->rad = px;
        if (st->tfill) { it->c1 = st->tfill == 3 ? st->color : st->tc1; it->c2 = st->tc2; it->fl |= st->tfill == 1 ? 16 : st->tfill == 2 ? 32 : 64; }
        it->gw = st->face ? (wl ? (w + wl / 2) / wl : 8) : st->gw;   /* у шрифта сайта буквы разной ширины: gw — средняя (для подсветки поиска) */
        if (!it->gw) it->gw = 1;
        for (int i = 0; i < wl; i++) RTEXT[rt_n++] = wb[i] == 1 ? ' ' : wb[i];
        c->x += w;
        c->lasttext = k;
    }
    if (st->lhpx > c->lh) c->lh = st->lhpx;
}

static void add_word(struct ictx *c, const struct style *st, const char *wb, int wl)
{
    int nowrap = st->nowrap || st->pre;
    int sp = ch_w64(st, ' ') >> 6;
    int spw = (c->space && c->x > 0) ? (sp ? sp : 1) : 0;
    int ww = (text_w64(st, wb, wl) + 63) >> 6;
    c->space = 0;
    if (!nowrap && c->x > 0 && c->x + spw + ww > c->w) { iflush(c); spw = 0; }
    if (!nowrap && ww > c->w) {                              /* слово длиннее строки — ломаем по буквам */
        for (int i = 0; i < wl; ) {
            if (c->x > 0) iflush(c);
            int k = 0, w64 = 0;
            while (i + k < wl && (k == 0 || w64 + ch_w64(st, (u8)wb[i + k]) <= c->w * 64)) { w64 += ch_w64(st, (u8)wb[i + k]); k++; }
            add_chunk(c, st, wb + i, k, 0);
            i += k;
        }
        return;
    }
    add_chunk(c, st, wb, wl, spw);
}

static int upcase(int ch)
{
    if (ch >= 'a' && ch <= 'z') return ch - 32;
    int i = cyr_index(ch);
    if (i >= 33) return cyr_code(i - 33);
    return ch;
}
static int lowcase(int ch)
{
    if (ch >= 'A' && ch <= 'Z') return ch + 32;
    int i = cyr_index(ch);
    if (i >= 0 && i < 33) return cyr_code(i + 33);
    return ch;
}

static void layout_chars(struct ictx *c, const struct style *st, const char *p, const char *end, int raw);
static void layout_text(struct ictx *c, const struct style *st, int n)
{
    layout_chars(c, st, rsrc + rnd[n].off, rsrc + rnd[n].off + rnd[n].len, rnd[n].flags & F_RAW);
}
static void layout_chars(struct ictx *c, const struct style *st, const char *p, const char *end, int raw)
{
    int wl = 0;
    char wb[100];
    while (p < end) {
        int ch = rc_char(&p, end, raw);
        if (!ch) continue;
        if (st->pre) {
            if (ch == '\n') {
                if (wl) { add_word(c, st, wb, wl); wl = 0; }
                if (c->lh == 0) { line_begin(c); c->lh = st->lhpx; }
                iflush(c);
                continue;
            }
        } else if (ch == ' ' || ch == '\n') {
            if (wl) { add_word(c, st, wb, wl); wl = 0; }
            c->space = 1;
            continue;
        }
        if (st->upper == 1) ch = upcase(ch); else if (st->upper == 2) ch = lowcase(ch);
        wb[wl++] = ch;
        if (wl == 100) { add_word(c, st, wb, wl); wl = 0; c->space = 0; }
    }
    if (wl) add_word(c, st, wb, wl);
}

/* ---------- формы ---------- */
static int rich_form(int n)
{
    if (form_seen >= MAX_FORMS) return -1;
    int k = form_seen++;
    if (k >= nforms) {
        char m[8];
        node_attr(n, "action", forms[k].action, sizeof(forms[k].action));
        node_attr(n, "method", m, sizeof(m));
        forms[k].post = (m[0] | 32) == 'p';
        nforms = k + 1;
    }
    return k;
}

/* поле/кнопка: как зарегистрировать (тип: 0 текст, 1 пароль, 2 скрытое, 3 кнопка, -1 просто нарисовать) */
static int input_type(int n)
{
    char ty[16];
    node_attr(n, "type", ty, sizeof(ty));
    for (int q = 0; ty[q]; q++) ty[q] = lower(ty[q]);
    if (rnd[n].tag == T_TEXTAREA) return 0;
    if (rnd[n].tag == T_BUTTON || rnd[n].tag == T_AUDIO || rnd[n].tag == T_VIDEO) return 3;
    if (rnd[n].tag == T_SELECT) return -1;
    if (!strcmp(ty, "hidden")) return 2;
    if (!strcmp(ty, "password")) return 1;
    if (!strcmp(ty, "submit") || !strcmp(ty, "button") || !strcmp(ty, "reset") || !strcmp(ty, "image")) return 3;
    if (!ty[0] || !strcmp(ty, "text") || !strcmp(ty, "search") || !strcmp(ty, "email") || !strcmp(ty, "url") || !strcmp(ty, "number") || !strcmp(ty, "tel")) return 0;
    return -1;
}

/* регистрируем поле в fields[]; возвращает номер ссылки (0 — не интерактивное) и номер поля */
static int rich_field(int n, int type, int *fk)
{
    char nm[32], val[64];
    *fk = -1;
    if ((rn_form < 0 && !js2_live) || type < 0 || field_seen >= MAX_FIELDS || nlinks >= MAX_LINKS) return 0;
    node_attr(n, "name", nm, sizeof(nm));
    node_attr(n, "value", val, sizeof(val));
    int k = field_seen++;
    if (k >= nfields) {
        fields[k].form = rn_form; fields[k].type = type;
        ksprintf(fields[k].name, "%s", nm);
        ksprintf(fields[k].value, "%s", val);
        if (type == 3 && !val[0]) ksprintf(fields[k].value, "Send");
        nfields = k + 1;
    }
    *fk = k;
    if (type == 2) return 0;
    ksprintf(links[nlinks], "#field%d", k);
    link_img[nlinks] = type == 3 ? 3 : 2;
    return ++nlinks;
}

/* текст, который показывает поле; ph — серый запасной текст */
static int ctl_text(int n, int fk, char *out, int max, int *gray)
{
    char ty[16], val[400], ph[60];
    int type = input_type(n), l = 0;
    *gray = 0;
    if (rnd[n].tag == T_AUDIO || rnd[n].tag == T_VIDEO) {    /* звук / видео: кнопка "играть" (видео — скачать) */
        char s[160];
        media_src(n, s, sizeof(s));
        const char *b = s;
        for (const char *q = s; *q && *q != '?'; q++) if (*q == '/') b = q + 1;
        int k = 0;
        while (b[k] && b[k] != '?' && k < 30) k++;
        ksprintf(out, "%s ", rnd[n].tag == T_AUDIO ? "> Play sound:" : "Video (download):");
        l = strlen(out);
        for (int i = 0; i < k && l < max - 1; i++) out[l++] = b[i];
        out[l] = 0;
        return l;
    }
    node_attr(n, "type", ty, sizeof(ty));
    for (int q = 0; ty[q]; q++) ty[q] = lower(ty[q]);
    if (rnd[n].tag == T_SELECT) {
        int pick = 0;
        for (int o = rnd[n].first; o; o = rnd[o].next) {
            int c = o;
            if (rnd[o].tag == T_OPTGROUP) c = rnd[o].first;
            for (; c; c = rnd[c].next) {
                if (rnd[c].tag != T_OPTION) continue;
                if (!pick || node_has_attr(c, "selected", 8)) {
                    pick = 1;
                    l = 0;
                    for (int t = rnd[c].first; t; t = rnd[t].next)
                        if (rnd[t].flags & F_TEXT) {
                            const char *p = rsrc + rnd[t].off, *e = p + rnd[t].len;
                            while (p < e && l < max - 3) { int ch = rc_char(&p, e, 0); if (ch == 1 || ch == '\n') ch = ' '; if (ch && !(ch == ' ' && (l == 0 || out[l - 1] == ' '))) out[l++] = ch; }
                        }
                    if (node_has_attr(c, "selected", 8)) goto sel_done;
                }
            }
        }
sel_done:
        while (l > 0 && out[l - 1] == ' ') l--;
        out[l++] = ' '; out[l++] = 'v'; out[l] = 0;
        return l;
    }
    if (rnd[n].tag == T_TEXTAREA) {
        for (int t = rnd[n].first; t; t = rnd[t].next)
            if (rnd[t].flags & F_TEXT) {
                const char *p = rsrc + rnd[t].off, *e = p + rnd[t].len;
                while (p < e && l < max - 1) { int ch = rc_char(&p, e, 0); if (ch == '\n' || ch == 1) ch = ' '; if (ch) out[l++] = ch; }
            }
        out[l] = 0;
        return l;
    }
    if (fk >= 0 && type != 3) ksprintf(val, "%s", fields[fk].value);
    else node_attr(n, "value", val, sizeof(val));
    if (type == 3) {
        node_attr(n, "value", val, sizeof(val));            /* надпись кнопки — целиком из атрибута (там бывают &#1055;...) */
        if (!val[0] && fk >= 0) ksprintf(val, "%s", fields[fk].value);
        if (!val[0] && !strcmp(ty, "reset")) ksprintf(val, "Reset");
        else if (!val[0] && rnd[n].tag == T_INPUT) ksprintf(val, "Send");
    }
    if (type == 1) { l = strlen(val); if (l > max - 1) l = max - 1; for (int i = 0; i < l; i++) out[i] = '*'; out[l] = 0; return l; }
    if (!strcmp(ty, "checkbox") || !strcmp(ty, "radio")) { out[0] = (rnd[n].flags & F_CHECKED) ? 'x' : 0; out[1] = 0; return out[0] ? 1 : 0; }
    if (!val[0] && type == 0) {
        node_attr(n, "placeholder", ph, sizeof(ph));
        if (ph[0]) { l = 0; const char *p = ph, *e = ph + strlen(ph); while (p < e && l < max - 1) { int ch = rc_char(&p, e, 0); if (ch) out[l++] = ch == 1 ? ' ' : ch; } out[l] = 0; *gray = 1; return l; }
    }
    {
        const char *p = val, *e = val + strlen(val);
        int raw = fk >= 0 && type != 3;                     /* набранное в поле — как есть; из атрибута value — &#1055; -> буква */
        while (p < e && l < max - 1) { int ch = rc_char(&p, e, raw); if (ch) out[l++] = ch == 1 ? ' ' : ch; }
    }
    out[l] = 0;
    return l;
}

/* размеры содержимого поля */
static int ctl_dims(int n, const struct style *st, int *cw, int *ch)
{
    char ty[16], a[16];
    node_attr(n, "type", ty, sizeof(ty));
    for (int q = 0; ty[q]; q++) ty[q] = lower(ty[q]);
    int gw = st->gw, lh = st->lhpx;
    if (st->w.kind == 2 && st->w.b == 0) { *cw = rl(&st->w, 0, st->fpx); if (!st->bsz) {} else *cw -= rl(&st->p[1], 0, st->fpx) + rl(&st->p[3], 0, st->fpx) + st->bw[1] + st->bw[3]; if (*cw < 0) *cw = 0; }
    else *cw = -1;
    *ch = lh;
    if (rnd[n].tag == T_TEXTAREA) {
        node_attr(n, "cols", a, sizeof(a));
        node_attr(n, "rows", ty, sizeof(ty));
        if (*cw < 0) *cw = (a[0] ? atoi_s(a) : 20) * gw;
        *ch = (ty[0] && atoi_s(ty) > 0 ? atoi_s(ty) : 3) * lh;
        return 1;
    }
    if (rnd[n].tag == T_SELECT) {
        if (*cw < 0) { char t[100]; int gray; int l = ctl_text(n, -1, t, sizeof(t), &gray); *cw = (l < 8 ? 8 : l) * gw; }
        return 1;
    }
    if (!strcmp(ty, "checkbox") || !strcmp(ty, "radio")) { if (*cw < 0) *cw = 12; *ch = 12; return 1; }
    if (rnd[n].tag == T_AUDIO || rnd[n].tag == T_VIDEO) { if (*cw < 0) { char t[100]; int gray; int l = ctl_text(n, -1, t, sizeof(t), &gray); *cw = l * gw; } return 1; }
    int type = input_type(n);
    if (*cw < 0) {
        if (type == 3) { char t[100]; int gray; int l = ctl_text(n, -1, t, sizeof(t), &gray); *cw = l * gw; }
        else { node_attr(n, "size", a, sizeof(a)); int sz = a[0] ? atoi_s(a) : 20; if (sz < 3) sz = 3; if (sz > 80) sz = 80; *cw = sz * gw; }
    }
    return 1;
}

/* ---------- картинки ---------- */
static int img_dims(int n, const struct style *st, int availw, int *dw, int *dh, int *idx)
{
    char a[160];
    *idx = -1;
    int nw = 0, nh = 0;
    node_attr(n, "src", a, sizeof(a));
    if (!a[0] || !memcmp(a, "data:", 5)) {
        node_attr(n, "data-src", a, sizeof(a));
        if (!a[0]) node_attr(n, "data-lazy-src", a, sizeof(a));
        if (!a[0]) node_attr(n, "data-original", a, sizeof(a));
        if (!a[0]) { node_attr(n, "srcset", a, sizeof(a)); for (int i = 0; a[i]; i++) if (a[i] == ' ' || a[i] == ',') { a[i] = 0; break; } }
    }
    int known = 0;
    char full[760];
    url_join(url, a, full, sizeof(full));
    for (int k = 0; k < MAX_IMGS; k++) if (a[0] && !strcmp(imgs[k].src, full)) { *idx = k; if (imgs[k].h > 0) { nw = imgs[k].w; nh = imgs[k].h; known = 1; } break; }
    char wa[16], ha[16];
    node_attr(n, "width", wa, sizeof(wa));
    node_attr(n, "height", ha, sizeof(ha));
    int aw = 0, ah = 0;
    if (wa[0]) { if (strchr_c(wa, '%')) aw = availw * atoi_s(wa) / 100; else aw = atoi_s(wa); }
    if (ha[0] && !strchr_c(ha, '%')) ah = atoi_s(ha);
    int w = 0, h = 0;
    if (st->w.kind == 2) w = rl(&st->w, availw, st->fpx);
    else if (aw) w = aw;
    if (st->h.kind == 2 && st->h.b == 0) h = rl(&st->h, 0, st->fpx);
    else if (ah) h = ah;
    if (st->maxw.kind == 2) { int m = rl(&st->maxw, availw, st->fpx); if (w && w > m) w = m; if (!w && known && nw > m) w = m; }
    if (!w && !h && known) { w = nw; h = nh; }
    else if (w && !h) h = known ? w * nh / nw : (ah ? ah : w * 3 / 4);
    else if (!w && h) w = known ? h * nw / nh : h * 4 / 3;
    if (w > 0 && h > 0 && known && !st->w.kind && !wa[0] && !ha[0]) {}
    *dw = w; *dh = h;
    return known;
}

static const char *strchr_c(const char *s, char c) { for (; *s; s++) if (*s == c) return s; return 0; }

static void layout_img(struct ictx *c, const struct style *st, int n)
{
    int dw, dh, idx;
    char a[160], alt[80];
    int known = img_dims(n, st, c->w, &dw, &dh, &idx);
    node_attr(n, "alt", alt, sizeof(alt));
    int src_ok = 0;
    node_attr(n, "src", a, sizeof(a));
    if (!a[0] || !memcmp(a, "data:", 5)) { node_attr(n, "data-src", a, sizeof(a)); if (!a[0]) node_attr(n, "data-lazy-src", a, sizeof(a)); if (!a[0]) node_attr(n, "data-original", a, sizeof(a)); }
    if (!a[0]) { node_attr(n, "srcset", a, sizeof(a)); for (int i = 0; a[i]; i++) if (a[i] == ' ' || a[i] == ',') { a[i] = 0; break; } }
    if (a[0]) src_ok = 1;
    if (src_ok && !(dw > 0 && dw <= 2 && dh > 0 && dh <= 2)) {
        int k = rimg(a);
        if (k >= 0) { idx = k; if (imgs[k].h > 0 && !known) { img_dims(n, st, c->w, &dw, &dh, &idx); known = 1; } }
        else if (!(dw > 0)) idx = -1;
    }
    if (dw <= 0 || dh <= 0) {                                /* размер неизвестен и картинки нет: показываем alt */
        if (alt[0]) {
            struct style as = *st;
            as.color = 8;
            char wb[100]; int wl = 0;
            wb[wl++] = '[';
            const char *p = alt, *e = alt + strlen(alt);
            while (p < e && wl < 90) { int ch = rc_char(&p, e, 0); if (ch == ' ' || ch == '\n') { if (wl > 1) { wb[wl++] = ' '; } continue; } if (ch) wb[wl++] = ch == 1 ? ' ' : ch; }
            wb[wl++] = ']';
            add_word(c, &as, wb, wl);
        }
        return;
    }
    if (dw > c->w && c->w > 0) { dh = dh * c->w / dw; dw = c->w; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int spw = (c->space && c->x > 0) ? st->gw : 0;
    if (c->x > 0 && c->x + spw + dw > c->w) { iflush(c); spw = 0; }
    line_begin(c);
    c->x += spw;
    int k = add_item(IT_IMG, c->x0 + c->x, c->y, dw, dh);
    ritems[k].c2 = idx >= 0 ? idx + 1 : 0;                  /* какая картинка (номер + 1) */
    ritems[k].fl = st->vis ? 8 : 0;
    if (!known && alt[0] && rt_n + 60 < RT_SIZE) {          /* пока не загружена — серая плашка с alt-текстом */
        ritems[k].off = rt_n;
        const char *p = alt, *e = alt + strlen(alt);
        int cnt = 0;
        while (p < e && cnt < 40) { int ch = rc_char(&p, e, 0); if (ch == '\n' || ch == 1) ch = ' '; if (ch) { RTEXT[rt_n++] = ch; cnt++; } }
        ritems[k].len = cnt;
    }
    c->x += dw;
    c->lh = c->lh > dh ? c->lh : dh;
    c->lasttext = -1;
    c->space = 0;
}

/* ---------- блоки ---------- */
static int layout_box(int n, struct style *st, int x, int availw, int y, int force_w, int *obi);
static int layout_flow(int n, struct style *st, int cx, int cw, int cy);
static void walk_children(int parent, const struct style *pst, struct ictx *c);

/* один неразрывный предмет строки (кнопка, inline-block, поле) */
static void atomic_box(int n, struct style *st, struct ictx *c)
{
    int em = st->fpx;
    int ml = rl(&st->m[3], c->w, em), mr = rl(&st->m[1], c->w, em), mt = rl(&st->m[0], c->w, em), mb = rl(&st->m[2], c->w, em);
    int pl = rl(&st->p[3], c->w, em), pr = rl(&st->p[1], c->w, em);
    int extra = pl + pr + st->bw[1] + st->bw[3];
    int ow;
    int tag = rnd[n].tag;
    if (tag == T_INPUT || tag == T_TEXTAREA || tag == T_SELECT || tag == T_AUDIO || tag == T_VIDEO) {
        int cw, ch;
        ctl_dims(n, st, &cw, &ch);
        ow = cw + extra;
    } else if (st->w.kind == 2) { int v = rl(&st->w, c->w, em); ow = st->bsz ? v : v + extra; }
    else {
        ow = measure_content(n, st, 0, 0) + extra;
        if (ow > c->w - ml - mr) ow = c->w - ml - mr;
    }
    if (st->maxw.kind == 2) { int v = rl(&st->maxw, c->w, em); v = st->bsz ? v : v + extra; if (ow > v) ow = v; }
    if (st->minw.kind == 2) { int v = rl(&st->minw, c->w, em); v = st->bsz ? v : v + extra; if (ow < v) ow = v; }
    if (ow < extra) ow = extra;
    int total = ow + ml + mr;
    int spw = (c->space && c->x > 0) ? st->gw : 0;
    if (c->x > 0 && c->x + spw + total > c->w && !st->nowrap) { iflush(c); spw = 0; }
    line_begin(c);
    int bx0 = c->x + spw;
    int a = ri_n, bi;
    int bottom = layout_box(n, st, c->x0 + bx0, total, c->y + mt, ow, &bi);
    int h = bottom - c->y + mb;
    c->x = bx0 + total;
    if (c->nat < 24) { c->at_a[c->nat] = a; c->at_b[c->nat] = ri_n; c->at_h[c->nat] = h; c->nat++; }
    if (h > c->lh) c->lh = h;
    c->lasttext = -1;
    c->space = 0;
}

/* блок внутри потока: над ним — перенос строки, между блоками отступы схлопываются */
static void block_in_flow(int n, struct style *st, struct ictx *c)
{
    iflush(c);
    int em = st->fpx;
    int mt = rl(&st->m[0], c->bw, em);
    int gap = c->pmb > mt ? c->pmb : mt;
    int bi;
    if (st->clr) { int y2 = floats_bottom(st->clr, c->y + gap); if (y2 > c->y + gap) { c->y = y2; gap = 0; c->pmb = 0; } }
    /* таблица, flex, grid — целиком рядом с плавающим блоком; обычный блок — во всю ширину (его строки сами обтекают) */
    int bfc = st->display == D_TABLE || st->display == D_FLEX || st->display == D_GRID || st->ovf;
    int x0 = c->bx0, w = c->bw;
    if (bfc && nfl) { int sy = c->y; c->y += gap; line_setup(c); x0 = c->x0; w = c->w; gap = c->y - sy; c->y = sy; }
    int bottom = layout_box(n, st, x0, w, c->y + gap, -1, &bi);
    int mb = rl(&st->m[2], c->bw, em);
    c->y = bottom;
    c->pmb = mb > g_mbx ? mb : g_mbx;
    c->first = ri_n; c->lasttext = -1; c->nat = 0;
    if (nfl) line_setup(c);
}

/* плавающий блок (float: left/right) */
static void float_box(int n, struct style *st, struct ictx *c)
{
    if (c->x > 0 || c->lh) iflush(c);
    if (c->pmb) { c->y += c->pmb; c->pmb = 0; }
    if (st->clr) c->y = floats_bottom(st->clr, c->y);
    line_setup(c);
    int em = st->fpx;
    int ml = rl(&st->m[3], c->bw, em), mr = rl(&st->m[1], c->bw, em), mt = rl(&st->m[0], c->bw, em), mb = rl(&st->m[2], c->bw, em);
    int extra = rl(&st->p[3], c->bw, em) + rl(&st->p[1], c->bw, em) + st->bw[1] + st->bw[3];
    int ow, tag = rnd[n].tag;
    if (tag == T_IMG) {                                     /* картинка: её размер */
        int dw, dh, ix;
        img_dims(n, st, c->w, &dw, &dh, &ix);
        ow = dw > 0 ? dw : 100;
    } else if (st->w.kind == 2) { int v = rl(&st->w, c->bw, em); ow = st->bsz ? v : v + extra; }
    else ow = measure_content(n, st, 0, 0) + extra;
    if (st->maxw.kind == 2) { int v = rl(&st->maxw, c->bw, em); v = st->bsz ? v : v + extra; if (ow > v) ow = v; }
    if (ow > c->w - ml - mr) ow = c->w - ml - mr;
    if (ow < extra) ow = extra;
    int total = ow + ml + mr;
    int x = st->flt == 2 ? c->x0 + c->w - total : c->x0;
    int bottom;
    if (tag == T_IMG) {
        struct ictx ic;
        iinit(&ic, x + ml, ow, c->y + mt, 0);
        int save = nfl; nfl = 0;                            /* сама картинка не обтекает себя */
        layout_img(&ic, st, n);
        iflush(&ic);
        nfl = save;
        bottom = ic.y;
    } else {
        int bi, save = nfl;
        nfl = 0;
        bottom = layout_box(n, st, x, total, c->y + mt, ow, &bi);
        nfl = save;
    }
    if (nfl < MAX_FL) { flts[nfl].x0 = x; flts[nfl].x1 = x + total; flts[nfl].y0 = c->y; flts[nfl].y1 = bottom + mb; flts[nfl].side = st->flt == 2 ? 2 : 1; nfl++; }
    c->first = ri_n; c->lasttext = -1; c->nat = 0;
    line_setup(c);
}

/* ---------- (4.4) position: absolute и порядок рисования ----------
   Блок с position (не static) — "рамка" для своих absolute-потомков (cbs[]). absolute раскладываем
   сразу (место по left/top/right от рамки; bottom и растяжение top+bottom — когда рамка готова).
   Позиционированные (absolute, relative, sticky) рисуются поверх обычных: в конце рамки их предметы
   переносим в конец списка — по z-index, при равных — в порядке страницы. */
#define CB_MAX 40
#define AB_MAX 160
static struct { int x, y, w, hdef, rec0; } cbs[CB_MAX];
static struct { int a, b, bi, ty, by, bot, top, z, absb, node; } abr[AB_MAX];
static int ncb, nab;

static void abs_box(int n, struct style *st, int sx, int sy)
{
    int ci = ncb - 1;
    if (ci < 0) return;
    int cx = cbs[ci].x, cy = cbs[ci].y, cw = cbs[ci].w, ch = cbs[ci].hdef, em = st->fpx;
    const len_t *o = st->ofs;
    int hasT = o[0].kind == 2, hasR = o[1].kind == 2, hasB = o[2].kind == 2, hasL = o[3].kind == 2;
    int T = rl(&o[0], ch, em), R = rl(&o[1], cw, em), B = rl(&o[2], ch, em), Lf = rl(&o[3], cw, em);
    int ml = rl(&st->m[3], cw, em), mr = rl(&st->m[1], cw, em), mt = rl(&st->m[0], cw, em);
    int extra = rl(&st->p[1], cw, em) + rl(&st->p[3], cw, em) + st->bw[1] + st->bw[3];
    int ow;
    if (st->w.kind == 2) { int v = rl(&st->w, cw, em); ow = st->bsz ? v : v + extra; }
    else if (hasL && hasR) ow = cw - Lf - R - ml - mr;
    else {
        ow = measure_content(n, st, 0, 0) + extra;
        int cap = cw - (hasL ? Lf : 0) - (hasR ? R : 0) - ml - mr;
        if (cap >= 60 && ow > cap) ow = cap;
    }
    if (st->maxw.kind == 2) { int v = rl(&st->maxw, cw, em); v = st->bsz ? v : v + extra; if (ow > v) ow = v; }
    if (st->minw.kind == 2) { int v = rl(&st->minw, cw, em); v = st->bsz ? v : v + extra; if (ow < v) ow = v; }
    if (ow < extra) ow = extra;
    if (ow > 4000) ow = 4000;
    int x = hasL ? cx + Lf : hasR ? cx + cw - R - ow - ml - mr : sx;
    int y = hasT ? cy + T : sy;
    int a = ri_n, bi;
    int save_mbx = g_mbx, save_mk = mk_kind, save_nfl = nfl;
    static struct { int x0, x1, y0, y1; u8 side; } fsave[MAX_FL];
    int fsv = 0;
    if (nfl && !ab_depth) { memcpy(fsave, flts, sizeof(flts[0]) * nfl); fsv = 1; }
    nfl = 0; mk_kind = 0; ab_depth++;
    int bottom = layout_box(n, st, x, ow + ml + mr, y + mt, ow, &bi);
    ab_depth--;
    if (fsv) memcpy(flts, fsave, sizeof(flts[0]) * save_nfl);
    nfl = save_nfl; g_mbx = save_mbx; mk_kind = save_mk;
    if (nab < AB_MAX) {
        abr[nab].a = a; abr[nab].b = ri_n; abr[nab].bi = bi; abr[nab].z = st->z; abr[nab].absb = 1; abr[nab].node = n;
        abr[nab].ty = y + mt; abr[nab].by = bottom;
        abr[nab].top = hasT ? T : -1; abr[nab].bot = hasB ? B : -1;
        if (hasT && hasB && st->h.kind != 2 && bi < 0) abr[nab].bot = -1;
        if (!(hasT && hasB && st->h.kind != 2)) abr[nab].top = hasT ? -2 : -1;   /* -2: верх задан, тянуть не надо */
        nab++;
    }
}
static void ab_reverse(int a, int b) { for (b--; a < b; a++, b--) { struct item t = ritems[a]; ritems[a] = ritems[b]; ritems[b] = t; } }
static void ab_rotate(int a, int m, int b) { ab_reverse(a, m); ab_reverse(m, b); ab_reverse(a, b); }   /* [a,m)[m,b) -> [m,b)[a,m) */
/* рамка ci готова: высота h — дотянуть bottom, растянуть top+bottom, позиционированное — наверх */
static void cb_finish(int ci, int h, int s0)
{
    int r0 = cbs[ci].rec0, any_abs = 0, cy = cbs[ci].y;
    for (int r = r0; r < nab; r++) {
        if (!abr[r].absb) continue;
        any_abs = 1;
        if (abr[r].top == -1 && abr[r].bot >= 0) {            /* только bottom: прижать к низу рамки */
            int dy = cy + h - abr[r].bot - abr[r].by;
#ifdef RICH_DEBUG
            if (getenv("DBGAB")) fprintf(stderr, "AB bottom shift [%d,%d) dy=%d\n", abr[r].a, abr[r].b, dy);
#endif
            if (dy) shift_range(abr[r].a, abr[r].b, 0, dy);
        } else if (abr[r].top >= 0 && abr[r].bot >= 0 && abr[r].bi >= 0) {   /* top и bottom: растянуть */
            int want = cy + h - abr[r].bot - abr[r].ty;
            if (want > ritems[abr[r].bi].h && want < 4000) ritems[abr[r].bi].h = want;
        }
    }
    if (!any_abs) { int z = 0; for (int r = r0; r < nab; r++) z |= abr[r].z; if (!z) { nab = r0; return; } }   /* только relative без z-index — порядок и так верный */
#ifdef RICH_DEBUG
    if (getenv("DBGNOMOVE")) { nab = r0; return; }
#endif
    /* порядок: по z (меньше — раньше), при равных — как на странице; z < 0 — остаются на месте */
    for (int pass = 0; pass < nab - r0; pass++) {
        int best = -1;
        for (int r = r0; r < nab; r++) if (abr[r].z >= 0 && abr[r].absb != 2 && (best < 0 || abr[r].z < abr[best].z)) best = r;
        if (best < 0) break;
        int a = abr[best].a, b = abr[best].b, len = b - a;
        abr[best].absb = 2;
        if (len <= 0 || a < s0 || b > ri_n) continue;
        { int d = 0; for (int i = s0; i < a; i++) d += ritems[i].type == IT_CLIP ? 1 : ritems[i].type == IT_CLIPEND ? -1 : 0; if (d > 0) continue; }   /* внутри overflow: hidden — остаётся в рамке */
#ifdef RICH_DEBUG
        if (getenv("DBGAB")) fprintf(stderr, "AB move %s [%d,%d) z=%d frame s0=%d end=%d\n", nodedesc(abr[best].node), a, b, abr[best].z, s0, ri_n);
#endif
        ab_rotate(a, b, ri_n);
        for (int r = r0; r < nab; r++) if (r != best && abr[r].a >= b) { abr[r].a -= len; abr[r].b -= len; }
        abr[best].a = ri_n - len; abr[best].b = ri_n;
    }
    nab = r0;
}

static int list_counter(int n)
{
    int k = 0;
    int p = rnd[n].parent;
    for (int s = rnd[p].first; s; s = rnd[s].next) {
        if (rnd[s].tag == T_LI) k++;
        if (s == n) break;
    }
    char a[12];
    node_attr(p, "start", a, sizeof(a));
    return k + (a[0] ? atoi_s(a) - 1 : 0);
}

static void walk_element(int n, const struct style *pst, struct ictx *c)
{
    struct style cs;
    compute_style(n, pst, &cs);
    if (cs.display == D_NONE) return;
    int t = rnd[n].tag;
    int save_link = rn_link, save_form = rn_form;
    if (cs.display == D_CONTENTS) { walk_children(n, &cs, c); return; }
    if (t == T_BR) { line_begin(c); if (c->lh == 0) c->lh = cs.lhpx; iflush(c); return; }
    { int id = rlink_node(n); if (id) rn_link = id; }
    if (t == T_FORM) rn_form = rich_form(n);
    if (t == T_AUDIO || t == T_VIDEO) {                     /* <audio controls> / <video>: кнопка-ссылка на файл */
        char s[160];
        if (t == T_AUDIO && !node_has_attr(n, "controls", 8)) return;
        media_src(n, s, sizeof(s));
        if (!s[0]) return;
        int id = rlink(s);
        if (id) { link_img[id - 1] = t == T_AUDIO ? 5 : 6; rn_link = id; rn_tognode = n; }
        if (t == T_VIDEO && id) {               /* видео — экран прямо на странице */
            char wa[16], ha[16];
            node_attr(n, "width", wa, sizeof(wa)); node_attr(n, "height", ha, sizeof(ha));
            int vw = 0, vh = 0;
            if (cs.w.kind == 2) vw = rl(&cs.w, c->w, cs.fpx); else if (wa[0] && !strchr_c(wa, '%')) vw = atoi_s(wa); else if (wa[0]) vw = c->w * atoi_s(wa) / 100;
            if (cs.h.kind == 2 && cs.h.b == 0) vh = rl(&cs.h, 0, cs.fpx); else if (ha[0] && !strchr_c(ha, '%')) vh = atoi_s(ha);
            if (cs.maxw.kind == 2) { int m = rl(&cs.maxw, c->w, cs.fpx); if (vw > m || !vw) vw = m; }
            if (vw <= 0) vw = 480;
            if (vw > c->w && c->w > 0) { if (vh) vh = vh * c->w / vw; vw = c->w; }
            if (vh <= 0) vh = vw * 9 / 16;
            if (vw < 120) { vh = vh * 120 / vw; vw = 120; }
            if (vh < 90) vh = 90;
            vh += 24;                                       /* полоса управления */
            int spw = (c->space && c->x > 0) ? cs.gw : 0;
            if (c->x > 0 && c->x + spw + vw > c->w) { iflush(c); spw = 0; }
            line_begin(c);
            c->x += spw;
            int k = add_item(IT_VID, c->x0 + c->x, c->y, vw, vh);
            ritems[k].link = id;
            ritems[k].c2 = 0;
            char po[160];                                   /* poster — картинка до пуска */
            node_attr(n, "poster", po, sizeof(po));
            if (po[0]) { int pk = rimg(po); if (pk >= 0) ritems[k].c2 = pk + 1; }
            c->x += vw;
            if (vh > c->lh) c->lh = vh;
            c->lasttext = -1;
            c->space = 0;
            rn_link = save_link;
            return;
        }
        if (cs.display == D_INLINE || cs.display == D_BLOCK) cs.display = D_IBLOCK;
        atomic_box(n, &cs, c);
        rn_link = save_link;
        return;
    }
    if (t == T_IMG) { if (cs.flt) float_box(n, &cs, c); else layout_img(c, &cs, n); rn_link = save_link; return; }
    if (t == T_INPUT || t == T_BUTTON || t == T_TEXTAREA || t == T_SELECT) {
        int type = input_type(n), fk;
        if (type == 2) { rich_field(n, 2, &fk); return; }
        int id = rich_field(n, type, &fk);
        if (id) rn_link = id;
        if (t == T_BUTTON && type == 3) {}
        if (cs.display == D_INLINE) cs.display = D_IBLOCK;
    }
    if (cs.ib_auto && cs.display == D_IBLOCK) {            /* (4.4) строчный с фоном, а внутри блоки — остаётся строчным (иначе сжимается до текста) */
        for (int k = rnd[n].first; k; k = rnd[k].next) {
            if (rnd[k].flags & F_TEXT) continue;
            struct style ks; compute_style(k, &cs, &ks);
            if (is_block_display(ks.display) && !ks.flt && ks.pos != 1) { cs.display = D_INLINE; break; }
        }
    }
    if (cs.pos == 1) {                                      /* (4.4) position: absolute — вне потока */
        line_begin(c);
        abs_box(n, &cs, c->x0 + c->x, c->y);
        rn_link = save_link; rn_form = save_form;
        return;
    }
    int block = is_block_display(cs.display) && !cs.flt;
    if (cs.display == D_LIST) { mk_kind = cs.lstyle == 1 ? 0 : cs.lstyle == 2 ? 2 : 1 + (cs.lstyle == 3 ? 1 : 0) + (cs.lstyle == 4 ? 2 : 0); mk_num = list_counter(n); }
    else mk_kind = 0;
    if (block) block_in_flow(n, &cs, c);
    else if (cs.flt) float_box(n, &cs, c);
    else if (cs.display == D_IBLOCK || cs.display == D_IFLEX) atomic_box(n, &cs, c);
    else {                                                  /* строчный: боковые отступы margin (меню из ссылок) */
        int em = cs.fpx;
        int ml = cs.m[3].kind == 2 ? rl(&cs.m[3], c->w, em) : 0, mr = cs.m[1].kind == 2 ? rl(&cs.m[1], c->w, em) : 0;
        if (ml > 0 && ml < 120) c->x += ml;
        int a0 = ri_n;
        if (rich_pe) pseudo_part(n, &cs, c, 1);
        walk_children(n, &cs, c);
        if (rich_pe) pseudo_part(n, &cs, c, 2);
        if (cs.pos == 3 && a0 < ri_n) {                     /* (4.4) строчный relative: сдвиг */
            int dx = cs.ofs[3].kind == 2 ? rl(&cs.ofs[3], c->w, cs.fpx) : cs.ofs[1].kind == 2 ? -rl(&cs.ofs[1], c->w, cs.fpx) : 0;
            int dy = cs.ofs[0].kind == 2 ? rl(&cs.ofs[0], 0, cs.fpx) : cs.ofs[2].kind == 2 ? -rl(&cs.ofs[2], 0, cs.fpx) : 0;
            if (dx || dy) shift_range(a0, ri_n, dx, dy);
        }
        if (mr > 0 && mr < 120) c->x += mr;
    }
    mk_kind = 0;
    rn_link = save_link; rn_form = save_form;
}

static void walk_children(int parent, const struct style *pst, struct ictx *c)
{
    for (int k = rnd[parent].first; k; k = rnd[k].next) {
        if (rnd[k].flags & F_WSB) c->space = 1;
        if (rnd[k].flags & F_TEXT) { if (rnd[parent].tag == T_DETAILS && !(rnd[parent].flags & F_OPEN)) continue; layout_text(c, pst, k); }
        else walk_element(k, pst, c);
        if (!(rnd[k].flags & F_TEXT) && (rnd[k].flags & F_WSA)) c->space = 1;
    }
}

/* (4.4) ::before / ::after: строка content строчным словом своего стиля */
static void pseudo_part(int n, const struct style *st, struct ictx *c, int which)
{
    struct style ps;
    if (!compute_pseudo(n, st, which, &ps)) return;
    const char *s = upool + ps.content - 1;
    if (is_block_display(ps.display)) iflush(c);
    layout_chars(c, &ps, s, s + strlen(s), 1);
    if (is_block_display(ps.display)) iflush(c);
}
static int layout_flow(int n, struct style *st, int cx, int cw, int cy)
{
    struct ictx c;
    iinit(&c, cx, cw, cy, st->align);
    if (rich_pe) pseudo_part(n, st, &c, 1);
    walk_children(n, st, &c);
    if (rich_pe) pseudo_part(n, st, &c, 2);
    iflush(&c);
    g_mbx = c.pmb;
    return c.y;
}

/* поля ввода: рамка уже нарисована блоком, внутри — текст */
static int layout_control(int n, struct style *st, int cx, int cw, int cy)
{
    char t[100];
    int gray;
    int fk = -1;
    int type = input_type(n);
    if (rn_link) {
        char *l = links[rn_link - 1];
        if (!memcmp(l, "#field", 6)) fk = atoi_s(l + 6);
    }
    int l = ctl_text(n, fk, t, sizeof(t), &gray);
    int ch = 0, w0;
    ctl_dims(n, st, &w0, &ch);
    g_mbx = 0;
    if (l == 0) return cy + ch;
    struct ictx c;
    iinit(&c, cx, cw, cy, type == 3 ? st->align : 0);
    struct style ts = *st;
    if (gray) ts.color = 8;
    ts.nowrap = 1;
    add_word(&c, &ts, t, l > 99 ? 99 : l);
    iflush(&c);
    g_mbx = 0;
    return c.y > cy + ch ? c.y : cy + ch;
}

/* ---------- таблицы ---------- */
#define TB_ROWS  250
#define TB_CELLS 700
#define TB_COLS  40
struct tcell { u16 node; u8 col, span; short mn, mx; };
struct trow { u16 node, group; u16 c0, nc; };

static int layout_table(int n, struct style *tst, int cx, int cw, int cy)
{
    int mark = ar_n;
    struct trow *rows = ar_alloc(sizeof(struct trow) * TB_ROWS);
    struct tcell *cells = ar_alloc(sizeof(struct tcell) * TB_CELLS);
    if (!rows || !cells) { ar_n = mark; return layout_flow(n, tst, cx, cw, cy); }
    int nrows = 0, ncells = 0, ncols = 0;
    int sp = tst->coll ? 0 : tst->spacing;
    int colmn[TB_COLS], colmx[TB_COLS];
    for (int i = 0; i < TB_COLS; i++) colmn[i] = colmx[i] = 0;
    int y = cy;
    /* 1. строки и ячейки */
    for (int g = rnd[n].first; g; g = rnd[g].next) {
        if (rnd[g].flags & F_TEXT) continue;
        struct style gs;
        compute_style(g, tst, &gs);
        if (gs.display == D_NONE) continue;
        int single = gs.display == D_ROW;
        if (!single && gs.display != D_ROWG) {
            if (rnd[g].tag == T_CAPTION || gs.display == D_BLOCK) {      /* подпись таблицы — блок сверху */
                struct ictx c;
                iinit(&c, cx, cw, y, 0);
                block_in_flow(g, &gs, &c);
                y = c.y + c.pmb;
            }
            continue;
        }
        for (int r = single ? g : rnd[g].first; r; r = single ? 0 : rnd[r].next) {
            if (rnd[r].flags & F_TEXT) continue;
            struct style rs;
            if (single) rs = gs; else compute_style(r, &gs, &rs);
            if (rs.display != D_ROW || nrows >= TB_ROWS) continue;
            struct trow *row = &rows[nrows++];
            row->node = r; row->group = single ? 0 : g; row->c0 = ncells; row->nc = 0;
            int col = 0;
            for (int ce = rnd[r].first; ce; ce = rnd[ce].next) {
                if (rnd[ce].flags & F_TEXT) continue;
                struct style cs;
                compute_style(ce, &rs, &cs);
                if (cs.display == D_NONE || ncells >= TB_CELLS) continue;
                struct tcell *tc = &cells[ncells++];
                char a[12];
                node_attr(ce, "colspan", a, sizeof(a));
                int span = a[0] ? atoi_s(a) : 1;
                if (span < 1) span = 1;
                if (span > 12) span = 12;
                tc->node = ce; tc->col = col; tc->span = span;
                int em = cs.fpx;
                int extra = rl(&cs.p[1], cw, em) + rl(&cs.p[3], cw, em) + cs.bw[1] + cs.bw[3];
                tc->mn = measure_children(ce, &cs, 1, 1) + extra;
                tc->mx = measure_children(ce, &cs, 0, 1) + extra;
                if (cs.w.kind == 2) {
                    int v = rl(&cs.w, cw, em);
                    v = cs.bsz ? v : v + extra;
                    if (cs.w.b == 0 || v > 0) { tc->mx = v; if (tc->mn > v) tc->mn = v; }
                }
                if (tc->mx < tc->mn) tc->mx = tc->mn;
                if (col + span <= TB_COLS) {
                    if (span == 1) {
                        if (tc->mn > colmn[col]) colmn[col] = tc->mn;
                        if (tc->mx > colmx[col]) colmx[col] = tc->mx;
                    }
                }
                col += span;
                row->nc++;
            }
            if (col > ncols) ncols = col > TB_COLS ? TB_COLS : col;
        }
    }
    /* ячейки на несколько столбцов: добавляем недостающую ширину поровну */
    for (int i = 0; i < ncells; i++) {
        struct tcell *tc = &cells[i];
        if (tc->span < 2 || tc->col + tc->span > TB_COLS) continue;
        int smn = 0, smx = 0;
        for (int k = 0; k < tc->span; k++) { smn += colmn[tc->col + k]; smx += colmx[tc->col + k]; }
        if (tc->mn > smn) { int add = (tc->mn - smn) / tc->span; for (int k = 0; k < tc->span; k++) colmn[tc->col + k] += add; }
        if (tc->mx > smx) { int add = (tc->mx - smx) / tc->span; for (int k = 0; k < tc->span; k++) colmx[tc->col + k] += add; }
    }
    if (ncols == 0) { ar_n = mark; g_mbx = 0; return y; }
    /* 2. ширины столбцов */
    int avail = cw - (ncols + 1) * sp;
    if (avail < ncols * 4) avail = ncols * 4;
    int smn = 0, smx = 0, colw[TB_COLS];
    for (int i = 0; i < ncols; i++) { smn += colmn[i]; smx += colmx[i]; }
    if (smx <= avail) {
        int extra = avail - smx;
        for (int i = 0; i < ncols; i++) colw[i] = colmx[i] + (smx > 0 ? extra * colmx[i] / smx : extra / ncols);
    } else if (smn <= avail) {
        for (int i = 0; i < ncols; i++) colw[i] = colmn[i] + (smx > smn ? (avail - smn) * (colmx[i] - colmn[i]) / (smx - smn) : 0);
    } else {
        for (int i = 0; i < ncols; i++) { colw[i] = smn > 0 ? avail * colmn[i] / smn : avail / ncols; if (colw[i] < 4) colw[i] = 4; }
    }
    int colx[TB_COLS + 1];
    colx[0] = sp;
    for (int i = 0; i < ncols; i++) colx[i + 1] = colx[i] + colw[i] + sp;
    /* 3. раскладываем строки */
    y += sp;
    for (int ri = 0; ri < nrows; ri++) {
        struct trow *row = &rows[ri];
        struct style gs, rs;
        const struct style *gp = tst;
        if (row->group) { compute_style(row->group, tst, &gs); gp = &gs; }
        compute_style(row->node, gp, &rs);
        int rbi = -1;
        if (rs.bgset || rs.bw[0] || rs.bw[1] || rs.bw[2] || rs.bw[3]) {
            rbi = add_item(IT_BOX, cx, y, colx[ncols], 0);
            ritems[rbi].c1 = rs.bgset ? rs.bg : 0xFFFF; ritems[rbi].c2 = rs.bcol;
            ritems[rbi].off = rs.bw[0] | rs.bw[1] << 8 | rs.bw[2] << 16 | rs.bw[3] << 24;
            ritems[rbi].fl = rs.vis ? 8 : 0;
        }
        int rowh = 0, bis[24], nb = 0;
        for (int k = 0; k < row->nc; k++) {
            struct tcell *tc = &cells[row->c0 + k];
            struct style cs;
            compute_style(tc->node, &rs, &cs);
            int c1 = tc->col, c2 = tc->col + tc->span;
            if (c2 > ncols) c2 = ncols;
            if (c1 >= ncols) continue;
            int x = cx + colx[c1], w = colx[c2] - sp - colx[c1];
            int bi;
#ifdef RICH_DEBUG
            if (getenv("DBG")) fprintf(stderr, "CELL %s col=%d span=%d x=%d w=%d y=%d mn=%d mx=%d display=%d\n", nodedesc(tc->node), tc->col, tc->span, x, w, y, tc->mn, tc->mx, cs.display);
#endif
            int bottom = layout_box(tc->node, &cs, x, w, y, w, &bi);
            if (bottom - y > rowh) rowh = bottom - y;
            if (nb < 24) bis[nb++] = bi;
        }
        for (int k = 0; k < nb; k++) if (bis[k] >= 0) ritems[bis[k]].h = rowh;
        if (rbi >= 0) ritems[rbi].h = rowh;
        y += rowh + sp;
    }
    ar_n = mark;
    g_mbx = 0;
    return y;
}

/* ---------- flex ---------- */
#define FX_MAX 40
struct fitem { u16 node; u8 anon, grow, aself, shr0; short outer, ml, mr, order; int bi, a, b, h; };

static int layout_flex(int n, struct style *st, int cx, int cw, int cy)
{
    int mark = ar_n;
    struct fitem *it = ar_alloc(sizeof(struct fitem) * FX_MAX);
    if (!it) { ar_n = mark; return layout_flow(n, st, cx, cw, cy); }
    int ni = 0;
    int gap = st->gap;
    for (int k = rnd[n].first; k && ni < FX_MAX; k = rnd[k].next) {
        struct fitem *f = &it[ni];
        f->node = k; f->anon = 0; f->grow = 0; f->aself = 0; f->shr0 = 0; f->order = 0;
        if (rnd[k].flags & F_TEXT) {
            struct meas m = { 0, 0, 0, 0 };
            m_text(&m, st, k);
            m_flush(&m);
            if (m.best == 0) continue;
            f->anon = 1; f->outer = m.best + 1; f->ml = f->mr = 0;
            ni++;
            continue;
        }
        struct style cs;
        compute_style(k, st, &cs);
        if (cs.display == D_NONE) continue;
        if (cs.pos == 1) { int sl = rn_link; { int id = rlink_node(k); if (id) rn_link = id; } abs_box(k, &cs, cx, cy); rn_link = sl; continue; }   /* (4.4) absolute — не элемент ряда */
        f->aself = cs.aself; f->shr0 = cs.shrink0; f->order = cs.order;
        int em = cs.fpx;
        int ml = rl(&cs.m[3], cw, em), mr = rl(&cs.m[1], cw, em);
        int extra = rl(&cs.p[1], cw, em) + rl(&cs.p[3], cw, em) + cs.bw[1] + cs.bw[3];
        int ow;
        if (cs.basis.kind == 2) { int v = rl(&cs.basis, cw, em); ow = cs.bsz ? v : v + extra; }
        else if (cs.w.kind == 2) { int v = rl(&cs.w, cw, em); ow = cs.bsz ? v : v + extra; }
        else ow = measure_content(k, &cs, 0, 1) + extra;
        if (cs.maxw.kind == 2) { int v = rl(&cs.maxw, cw, em); v = cs.bsz ? v : v + extra; if (ow > v) ow = v; }
        if (cs.minw.kind == 2) { int v = rl(&cs.minw, cw, em); v = cs.bsz ? v : v + extra; if (ow < v) ow = v; }
        if (ow < extra) ow = extra;
        f->outer = ow + ml + mr; f->ml = ml; f->mr = mr; f->grow = cs.grow > 255 ? 255 : cs.grow < 0 ? 0 : cs.grow;
        ni++;
    }
    for (int a = 1; a < ni; a++) {                          /* (4.4) order: устойчивая сортировка вставками */
        if (it[a].order >= it[a - 1].order) continue;
        struct fitem t = it[a]; int b = a;
        while (b > 0 && it[b - 1].order > t.order) { it[b] = it[b - 1]; b--; }
        it[b] = t;
    }
    int y = cy;
    int i = 0;
    while (i < ni) {
        int j = i, sum = 0;
        while (j < ni) {                                    /* сколько элементов влезет в строку */
            int add = it[j].outer + (j > i ? gap : 0);
            if (st->fwrap && j > i && sum + add > cw) break;
            sum += add; j++;
        }
        int cnt = j - i;
        int free = cw - sum, growsum = 0;
        for (int k = i; k < j; k++) growsum += it[k].grow;
        int start = 0, extra_gap = 0;
        if (free > 0 && growsum > 0) {
            int given = 0, lastg = -1;
            for (int k = i; k < j; k++) if (it[k].grow) { int a = free * it[k].grow / growsum; it[k].outer += a; given += a; lastg = k; }
            if (lastg >= 0) it[lastg].outer += free - given;
        } else if (free < 0 && !st->fwrap) {
            int tot = sum - gap * (cnt - 1);
            for (int k = i; k < j; k++) if (it[k].shr0) tot -= it[k].outer;
            for (int k = i; k < j; k++) { if (it[k].shr0) continue; int a = tot > 0 ? free * it[k].outer / tot : 0; it[k].outer += a; if (it[k].outer < 8 + it[k].ml + it[k].mr) it[k].outer = 8 + it[k].ml + it[k].mr; }
        } else if (free > 0) {
            if (st->just == 1) start = free / 2;
            else if (st->just == 2) start = free;
            else if (st->just == 3 && cnt > 1) extra_gap = free / (cnt - 1);
            else if (st->just == 4 && cnt > 0) { extra_gap = free / cnt; start = extra_gap / 2; }
        }
        int x = cx + start, lineh = 0;
        for (int k = i; k < j; k++) {
            struct fitem *f = &it[k];
            f->a = ri_n;
            if (f->anon) {
                struct ictx c;
                iinit(&c, x, f->outer, y, 0);
                layout_text(&c, st, f->node);
                iflush(&c);
                f->bi = -1;
                f->h = c.y - y;
            } else {
                struct style cs;
                compute_style(f->node, st, &cs);
                int em = cs.fpx;
                int mt = rl(&cs.m[0], cw, em), mb = rl(&cs.m[2], cw, em);
                int sl = rn_link, sf = rn_form;
                int t = rnd[f->node].tag;
                { int id = rlink_node(f->node); if (id) rn_link = id; }
                if (t == T_FORM) rn_form = rich_form(f->node);
                if (t == T_IMG) {
                    struct ictx c;
                    iinit(&c, x + f->ml, f->outer - f->ml - f->mr, y + mt, 0);
                    layout_img(&c, &cs, f->node);
                    iflush(&c);
                    f->bi = -1;
                    f->h = c.y - y + mb;
                } else {
                    if (t == T_INPUT || t == T_BUTTON || t == T_TEXTAREA || t == T_SELECT) { int fk; int id = rich_field(f->node, input_type(f->node), &fk); if (id) rn_link = id; }
                    if (cs.display == D_LIST) { mk_kind = cs.lstyle == 1 ? 0 : 1; mk_num = list_counter(f->node); }
                    int bi;
                    int bottom = layout_box(f->node, &cs, x, f->outer, y + mt, f->outer - f->ml - f->mr, &bi);
                    mk_kind = 0;
                    f->bi = bi;
                    f->h = bottom + mb - y;
                }
                rn_link = sl; rn_form = sf;
            }
            f->b = ri_n;
            if (f->h > lineh) lineh = f->h;
            x += f->outer + gap + extra_gap;
        }
        for (int k = i; k < j; k++) {
            struct fitem *f = &it[k];
            int al = f->aself ? (f->aself == 1 ? 0 : f->aself == 2 ? 1 : f->aself == 3 ? 2 : 3) : st->alni;   /* (4.4) align-self */
            if (al == 1) { shift_range(f->a, f->b, 0, (lineh - f->h) / 2); continue; }
            if (al == 2) { shift_range(f->a, f->b, 0, lineh - f->h); continue; }
            if (al == 3) continue;
            if (f->bi >= 0 && st->alni == 0) {
                struct style cs;
                compute_style(f->node, st, &cs);
                int mt = rl(&cs.m[0], cw, cs.fpx), mb = rl(&cs.m[2], cw, cs.fpx);
                if (cs.h.kind != 2 || cs.h.b) ritems[f->bi].h = lineh - mt - mb;
            } else if (st->alni == 1) shift_range(f->a, f->b, 0, (lineh - f->h) / 2);
            else if (st->alni == 2) shift_range(f->a, f->b, 0, lineh - f->h);
        }
        y += lineh + (j < ni ? (st->gap > 0 ? st->gap : 0) : 0);
        i = j;
    }
    ar_n = mark;
    g_mbx = 0;
    return y;
}

/* ---------- grid ---------- */
static int layout_grid(int n, struct style *st, int cx, int cw, int cy)
{
    int cols = st->gcols > 0 ? st->gcols : 1;
    int gap = st->gap;
    if (st->gcols < 0) { cols = (cw + gap) / (st->gmin + gap); if (cols < 1) cols = 1; }
    if (cols > 24) cols = 24;
    int ocols = cols;
    int colw = (cw - gap * (cols - 1)) / cols;
    if (cols >= 4 && colw < 160) {                           /* много колонок и у элементов нет span: это "адаптивная" сетка — берём колонки по ~160 точек */
        int items = 0, spans = 0;
        for (int k = rnd[n].first; k && items < 60; k = rnd[k].next) {
            if (rnd[k].flags & F_TEXT) continue;
            struct style cs2;
            compute_style(k, st, &cs2);
            if (cs2.display == D_NONE) continue;
            items++;
            if (cs2.gspan > 1) spans++;
        }
        if (!spans && items > 0) {
            int c2 = (cw + gap) / (160 + gap);
            if (c2 < 1) c2 = 1;
            if (c2 > items) c2 = items;
            if (c2 < cols) { cols = ocols = c2; colw = (cw - gap * (cols - 1)) / cols; }
        }
    }
    if (colw < 40 && cols > 1) {                            /* колонки уже 40 точек: на таком экране сайт показал бы меньше колонок */
        cols = (cw + gap) / (40 + gap);
        if (cols < 1) cols = 1;
        colw = (cw - gap * (cols - 1)) / cols;
    }
    if (colw < 8) colw = 8;
    int y = cy, col = 0, rowh = 0, rowy = cy, cnt = 0, any = 0;
    int bis[24], bmb[24], nb = 0;
    for (int k = rnd[n].first; k; k = rnd[k].next) {
        if (cnt++ > 150) break;
        struct style cs;
        int span = 1;
        if (!(rnd[k].flags & F_TEXT)) {
            compute_style(k, st, &cs);
            if (cs.display == D_NONE) continue;
            if (cs.pos == 1) { abs_box(k, &cs, cx, y); continue; }   /* (4.4) */
            if (cs.gspan) span = (cs.gspan * cols + ocols - 1) / ocols;
            if (span > cols) span = cols;
            if (span < 1) span = 1;
        } else {
            struct meas m = { 0, 0, 0, 0 };
            m_text(&m, st, k);
            m_flush(&m);
            if (m.best == 0) continue;
        }
        if (col + span > cols && col > 0) {                 /* не влезло в строку — на следующую */
            for (int i = 0; i < nb; i++) if (bis[i] >= 0 && rowh > bmb[i]) ritems[bis[i]].h = rowh - bmb[i];
            nb = 0;
            rowy += rowh + gap; rowh = 0; col = 0;
        }
        int x = cx + col * (colw + gap), w = span * colw + (span - 1) * gap;
        int bottom, bi = -1, mb = 0;
        if (rnd[k].flags & F_TEXT) {
            struct ictx c;
            iinit(&c, x, w, rowy, 0);
            layout_text(&c, st, k);
            iflush(&c);
            bottom = c.y;
        } else {
            int em = cs.fpx;
            int mt = rl(&cs.m[0], cw, em);
            mb = rl(&cs.m[2], cw, em);
            int ml = rl(&cs.m[3], cw, em), mr = rl(&cs.m[1], cw, em);
            int sl = rn_link, sf = rn_form, t = rnd[k].tag;
            { int id = rlink_node(k); if (id) rn_link = id; }
            if (t == T_FORM) rn_form = rich_form(k);
            if (t == T_INPUT || t == T_BUTTON || t == T_TEXTAREA || t == T_SELECT) { int fk; int id = rich_field(k, input_type(k), &fk); if (id) rn_link = id; }
            if (cs.display == D_CONTENTS) {                 /* display:contents — дети сами становятся ячейками: упрощённо кладём как блок */
                struct ictx c;
                iinit(&c, x, w, rowy, 0);
                walk_children(k, &cs, &c);
                iflush(&c);
                bottom = c.y;
            } else if (t == T_IMG) {
                struct ictx c;
                iinit(&c, x, w, rowy + mt, 0);
                layout_img(&c, &cs, k);
                iflush(&c);
                bottom = c.y;
            } else {
                if (cs.display == D_LIST) { mk_kind = cs.lstyle == 1 ? 0 : 1; mk_num = list_counter(k); }
                bottom = layout_box(k, &cs, x, w, rowy + mt, w - ml - mr, &bi);
                mk_kind = 0;
            }
            rn_link = sl; rn_form = sf;
            bottom += mb;
        }
        any = 1;
        if (bottom - rowy > rowh) rowh = bottom - rowy;
        if (nb < 24) { bis[nb] = bi; bmb[nb] = mb; nb++; }
        col += span;
        if (col >= cols) {
            for (int i = 0; i < nb; i++) if (bis[i] >= 0 && rowh > bmb[i]) ritems[bis[i]].h = rowh - bmb[i];
            nb = 0;
            rowy += rowh + gap; rowh = 0; col = 0;
        }
    }
    for (int i = 0; i < nb; i++) if (bis[i] >= 0 && rowh > bmb[i]) ritems[bis[i]].h = rowh - bmb[i];
    y = col > 0 ? rowy + rowh : (any ? rowy - gap : cy);
    g_mbx = 0;
    return y;
}

static int layout_content(int n, struct style *st, int cx, int cw, int cy)
{
    int t = rnd[n].tag;
    if (t == T_INPUT || t == T_SELECT || t == T_TEXTAREA || t == T_AUDIO || t == T_VIDEO) return layout_control(n, st, cx, cw, cy);
    if ((st->display == D_TABLE || rnd[n].tag == T_TABLE) && table_has_rows(n)) return layout_table(n, st, cx, cw, cy);
    if ((st->display == D_FLEX || st->display == D_IFLEX) && st->fdir == 0) return layout_flex(n, st, cx, cw, cy);
    if (st->display == D_GRID) return layout_grid(n, st, cx, cw, cy);
    return layout_flow(n, st, cx, cw, cy);
}

static int g_depth;

/* Блок: рамка, фон, отступы, содержимое. y — верх рамки. Возвращает низ рамки */
static int layout_box(int n, struct style *st, int x, int availw, int y, int force_w, int *obi)
{
    int s_start = ri_n;
    int mkk = mk_kind, mkn = mk_num;
    mk_kind = 0;
#ifdef RICH_DEBUG
    int save_node = g_cur_node;
    g_cur_node = n;
#endif
    int em = st->fpx;
#ifdef RICH_DEBUG
    if (getenv("DBG") && rnd[n].tag == T_TABLE) fprintf(stderr, "TABLE %s display=%d w.kind=%d w=%d/%d float=%d rows=%d\n", nodedesc(n), st->display, st->w.kind, st->w.a, st->w.b, st->flt, table_has_rows(n));
#endif
    int ml = rl(&st->m[3], availw, em), mr = rl(&st->m[1], availw, em);
    int pl = rl(&st->p[3], availw, em), pr = rl(&st->p[1], availw, em), pt = rl(&st->p[0], availw, em), pb = rl(&st->p[2], availw, em);
    if (pl < 0) pl = 0; if (pr < 0) pr = 0; if (pt < 0) pt = 0; if (pb < 0) pb = 0;
    int bl = st->bw[3], br = st->bw[1], bt = st->bw[0], bb = st->bw[2];
    int extra = pl + pr + bl + br;
    int ow;
    if (force_w >= 0) ow = force_w;
    else {
        if (st->w.kind == 2) { int v = rl(&st->w, availw, em); ow = st->bsz ? v : v + extra; }
        else ow = availw - ml - mr;
        if (st->display == D_TABLE && st->w.kind != 2) {          /* таблица без ширины — по содержимому */
            int mw = (table_has_rows(n) ? measure_table(n, st, 0, 0) : measure_children(n, st, 0, 0)) + extra;
            if (mw < ow) ow = mw;
        }
        if (st->maxw.kind == 2) { int v = rl(&st->maxw, availw, em); v = st->bsz ? v : v + extra; if (ow > v) ow = v; }
        if (st->minw.kind == 2) { int v = rl(&st->minw, availw, em); v = st->bsz ? v : v + extra; if (ow < v) ow = v; }
    }
    if (ow < extra) ow = extra;
#ifdef RICH_DEBUG
    if (getenv("DBGW")) fprintf(stderr, "LB %s x=%d y=%d avail=%d force=%d ow=%d disp=%d\n", nodedesc(n), x, y, availw, force_w, ow, st->display);
#endif
    int bx = x + ml;
    if (force_w < 0) {
        int fr = availw - ow - ml - mr;
        if (fr > 0) { if (st->m[3].kind == 1 && st->m[1].kind == 1) bx += fr / 2; else if (st->m[3].kind == 1) bx += fr; }
    }
    int cx = bx + bl + pl, cw = ow - extra;
    if (cw < 0) cw = 0;
#ifdef RICH_DEBUG
    if (getenv("DBGBOX") && strstr(nodedesc(n), getenv("DBGBOX"))) fprintf(stderr, "LB %s avail=%d force=%d ow=%d cw=%d x=%d y=%d disp=%d\n", nodedesc(n), availw, force_w, ow, cw, bx, y, st->display);
#endif
    int tag = rnd[n].tag;
    int hasbg = st->bgset, img = -1;
    if (st->bgimg) img = rbg(upool + st->bgimg - 1);
    if (tag == T_HTML || tag == T_BODY || n == 0) {             /* фон html/body — фон всей страницы */
        if (st->bgset || img >= 0) {
            if (st->bgset) { canvas_bg = st->bg; canvas_bg2 = st->bg2; canvas_gdir = st->gdir;
                if (st->bga) { u32 c = gfx_rgb(st->bg); int f = st->bga; canvas_bg = rgb_color(((c >> 16 & 255) * f + 255 * (100 - f)) / 100, ((c >> 8 & 255) * f + 255 * (100 - f)) / 100, ((c & 255) * f + 255 * (100 - f)) / 100); } }
            if (img >= 0) { canvas_img = img; canvas_mode = st->bgsize | st->bgrep << 2 | st->bgpos << 4; }
            canvas_set = 1;
        }
        hasbg = 0; img = -1;
    }
    int bi = -1;
    if (hasbg || img >= 0 || bl || br || bt || bb || st->shadow || (rn_link && (tag == T_A || rn_tognode == n))) {
        bi = add_item(IT_BOX, bx, y, ow, 0);
        struct item *b2 = &ritems[bi];
        b2->c1 = hasbg ? st->bg : 0xFFFF; b2->c2 = st->bcol;
        b2->off = bt | br << 8 | bb << 16 | bl << 24;
        b2->fl = (st->vis ? 8 : 0) | (hasbg && st->gdir == 1 ? 16 : 0) | (hasbg && st->gdir == 2 ? 32 : 0);
        b2->len = st->bg2;
        b2->gw = img >= 0 ? img + 1 : 0;
        b2->gh = st->bgsize | st->bgrep << 2 | st->bgpos << 4;
        b2->bx = st->bgx; b2->by = st->bgy;
        b2->rad = st->rad; b2->sh = st->shadow;
        if (hasbg && st->bga) b2->face = st->bga * 255 / 100;   /* (4.4) полупрозрачный фон: смешаем при рисовании */
        if (st->bstyle) b2->fl |= 128;                          /* (4.4) рамка пунктиром */
    }
    int cy = y + bt + pt;
    if (mkk) {                                                /* маркер списка */
        char mb2[12];
        int ml2 = 0;
        if (mkk == 2) { ksprintf(mb2, "%d.", mkn); ml2 = strlen(mb2); }
        else { mb2[0] = mkk == 2 ? '1' : mkk == 3 ? 'o' : mkk == 4 ? '-' : 7; mb2[1] = 0; ml2 = 1; }
        if (rt_n + ml2 + 2 < RT_SIZE) {
            int k = add_item(IT_TEXT, cx - ml2 * st->gw - 6, cy + (st->lhpx - st->gh) / 2, ml2 * st->gw, st->gh);
            ritems[k].c1 = st->color; ritems[k].gw = st->gw; ritems[k].gh = st->gh; ritems[k].off = rt_n; ritems[k].len = ml2;
            ritems[k].fl = st->vis ? 8 : 0;
            for (int i = 0; i < ml2; i++) RTEXT[rt_n++] = mb2[i];
        }
    }
    int bottom, pushed = 0, c_start = ri_n, clip_i = -1;
    if (st->ovf == 2 && tag != T_HTML && tag != T_BODY && n) { clip_i = add_item(IT_CLIP, bx, y, ow, 0); ritems[clip_i].fl = 8; ritems[clip_i].link = 0; }
    if ((st->pos || n == 0) && ncb < CB_MAX) {             /* (4.4) рамка для absolute-потомков */
        cbs[ncb].x = bx + bl; cbs[ncb].y = y + bt; cbs[ncb].w = ow - bl - br; cbs[ncb].rec0 = nab;
        cbs[ncb].hdef = st->h.kind == 2 && st->h.b == 0 ? rl(&st->h, 0, em) : 0;
        ncb++; pushed = 1;
    }
    int here;                                               /* (4.5) стек кончается — глубже не идём (раньше была паника) */
    if (g_depth > 30 || (big_stack_lo && (unsigned long)&here < big_stack_lo + 12 * 1024)) bottom = cy;
    else { g_depth++; bottom = layout_content(n, st, cx, cw, cy); g_depth--; }
    int trail = g_mbx;
    g_mbx = 0;
    if (pb > 0 || bb > 0) { bottom += trail; trail = 0; }
    bottom += pb + bb;
    int mh = 0;
    if (st->minh.kind == 2 && st->minh.b == 0) mh = rl(&st->minh, 0, em);
    if (st->h.kind == 2 && st->h.b == 0) { int v = rl(&st->h, 0, em); if (v > mh) mh = v; }
    if (st->arw > 0 && st->arh > 0 && st->h.kind != 2) { int v = ow * st->arh / st->arw; if (v > mh) mh = st->bsz ? v : v - pt - pb - bt - bb; }   /* (4.4) aspect-ratio */
    if (mh > 700 && !st->arw) mh = 700;
    if (mh > 4000) mh = 4000;
    if (mh > 0 && !st->bsz) mh += pt + pb + bt + bb;
    if (bottom - y < mh) bottom = y + mh;
    if (st->ovf == 2) {                                       /* (4.4) overflow: hidden — что вылезло, не видно; text-overflow: ellipsis */
        int fixh = mh;
        if (st->maxh.kind == 2 && st->maxh.b == 0) { int v = rl(&st->maxh, 0, em) + (st->bsz ? 0 : pt + pb + bt + bb); if (!fixh || v < fixh) fixh = v; }
        if (fixh > 0 && bottom - y > fixh) bottom = y + fixh;
        int L0 = bx, R0 = bx + ow - br, B0 = bottom;
        for (int i = c_start; i < ri_n && i < ri_max; i++) {
            struct item *it = &ritems[i];
            int ih = it->type == IT_TEXT ? it->gh : it->h;
            if (it->x >= R0 || it->x + it->w <= L0 || (fixh > 0 && it->y >= B0) || it->y + ih <= y) { it->fl |= 8; continue; }
            if (it->type == IT_TEXT && it->x + it->w > R0 && st->tovf && it->gw > 0) {
                int keep = (R0 - it->x) / it->gw - 3;
                if (keep < 0) keep = 0;
                if (keep + 3 <= (int)it->len) { for (int k = 0; k < 3; k++) RTEXT[it->off + keep + k] = '.'; it->len = keep + 3; it->w = it->len * it->gw; }
            }
        }
    }
    if (bi >= 0) ritems[bi].h = bottom - y;
    if (clip_i >= 0 && clip_i < ri_max) {
        struct item *ct = &ritems[clip_i];
        ct->x = bx + bl; ct->y = y + bt; ct->w = ow - bl - br > 0 ? ow - bl - br : 0; ct->h = bottom - y - bt - bb > 0 ? bottom - y - bt - bb : 0;
        int k = add_item(IT_CLIPEND, bx, y, 0, 0); ritems[k].fl = 8; ritems[k].link = 0;
    }
    if (pushed) { ncb--; cb_finish(ncb, bottom - y - bt - bb, c_start); }
    if (st->pos == 3 || st->trx.kind == 2 || st->try_.kind == 2) {   /* (4.4) relative и transform: translate — сдвиг готового */
        int dx = 0, dy = 0;
        if (st->pos == 3) {
            dx = st->ofs[3].kind == 2 ? rl(&st->ofs[3], availw, em) : st->ofs[1].kind == 2 ? -rl(&st->ofs[1], availw, em) : 0;
            dy = st->ofs[0].kind == 2 ? rl(&st->ofs[0], 0, em) : st->ofs[2].kind == 2 ? -rl(&st->ofs[2], 0, em) : 0;
        }
        if (st->trx.kind == 2) dx += rl(&st->trx, ow, em);
        if (st->try_.kind == 2) dy += rl(&st->try_, bottom - y, em);
        if (dx > 2000) dx = 2000; if (dx < -2000) dx = -2000; if (dy > 2000) dy = 2000; if (dy < -2000) dy = -2000;
#ifdef RICH_DEBUG
        if (getenv("DBGAB") && (dx || dy)) fprintf(stderr, "AB rel/translate %s dx=%d dy=%d [%d,%d)\n", nodedesc(n), dx, dy, s_start, ri_n);
#endif
        if (dx || dy) shift_range(s_start, ri_n, dx, dy);
    }
    if ((st->pos == 3 || st->pos == 4) && ncb > 0 && nab < AB_MAX && n) {   /* позиционированное — рисовать поверх обычного */
        abr[nab].a = s_start; abr[nab].b = ri_n; abr[nab].bi = -1; abr[nab].node = n; abr[nab].z = st->z; abr[nab].absb = 0; abr[nab].top = abr[nab].bot = -1;
        nab++;
    }
    g_mbx = trail;
    *obi = bi;
#ifdef RICH_DEBUG
    g_cur_node = save_node;
#endif
    return bottom;
}

/* Разложить всю страницу в ширину width */
static void rich_layout_run(int width);
static int rich_layout_go(const char *w) { rich_layout_run((int)(unsigned long)w); return 0; }
static void rich_layout(int width) { big_stack_run(rich_layout_go, (const char *)(unsigned long)width); }
static void rich_layout_run(int width)
{
    if (width < 80) width = 80;
    rich_w = width;
    ri_n = 0; rt_n = 0; rn_link = 0; ar_n = 0; g_depth = 0; g_mbx = 0; mk_kind = 0; ncb = 0; nab = 0; ab_depth = 0;
    canvas_set = 0; canvas_bg = WHITE; canvas_gdir = 0; canvas_img = -1;
    nfl = 0;
    upool_n = upool_base;                                   /* адреса из style="" при каждой раскладке — заново */
    rn_form = -1;
    struct style st0;
    compute_style(0, 0, &st0);
    st0.display = D_BLOCK;
    if (!rbody) { for (int s = 0; s < 4; s++) { st0.p[s].kind = 2; st0.p[s].a = 8; st0.p[s].b = st0.p[s].c = 0; } }
    int bi;
    int bottom = layout_box(0, &st0, 0, width, 0, -1, &bi);
    for (int i = 0; i < ri_n; i++) {                        /* плавающие колонки и вылезающее за края — тоже прокручиваются */
        const struct item *it = &ritems[i];
        if (it->fl & 8) continue;
        int b = it->y + (it->type == IT_TEXT ? it->gh : it->h);
        if (b > bottom && b < bottom + 200000) bottom = b;
    }
    rich_h = bottom + 8;
}

/* Скачать таблицу стилей. Адреса у них бывают длинными (у Википедии — больше 500 букв), а у страниц
   в web.c адрес хранится в 200 байтах — поэтому здесь свой разбор адреса и прямой вызов http_fetch. */
static int fetch_abs(const char *start, u8 *where, int max)
{
    static char full[760], path2[720];
    char host2[64];
    if (starts_ci(start, "file://")) {                         /* файл с диска (сохранённая страница) */
        char fp[FS_PATH_MAX + 40];
        int l = 0;
        for (const char *q = start + 7; *q && *q != '?' && *q != '#' && l < (int)sizeof(fp) - 1; q++) fp[l++] = *q;
        fp[l] = 0;
        return fs_read_file(fp, where, max);
    }
    if (ad_blocked(start)) return -404;                        /* (4.3) реклама — не качаем */
    if (wc_mode != 2) { int c = wc_get(start, where, max, 0, 0); if (c > 0) return c; }   /* уже скачивали — из кэша */
    ksprintf(full, "%s", start);
    for (int hop = 0; hop < 3; hop++) {
        int sec = starts_ci(full, "https://");
        if (!sec && !starts_ci(full, "http://")) return -1;
        const char *u = full + (sec ? 8 : 7);
        int hn = 0, pt = sec ? 443 : 80;
        while (*u && *u != '/' && *u != ':' && hn < 63) host2[hn++] = *u++;
        host2[hn] = 0;
        if (*u == ':') { u++; pt = 0; while (*u >= '0' && *u <= '9') pt = pt * 10 + *u++ - '0'; }
        int pn = 0;
        if (*u != '/') path2[pn++] = '/';
        while (*u && *u != '#' && pn < 718) path2[pn++] = *u++;
        path2[pn] = 0;
        u32 ip;
        if (!strcmp(host2, "mac") || !strcmp(host2, "localhost")) ip = str_to_ip("10.0.2.2");
        else if (host2[0] >= '0' && host2[0] <= '9') ip = str_to_ip(host2);
        else ip = dns_lookup(host2);
        if (!ip) return -1;
        int scert = tls_cert_ok;
        http_post = 0;
        int r = http_fetch(ip, pt, host2, path2, where, max, (max > FILE_MAX ? HTTP_BIG : HTTP_TRUNC) | (sec ? HTTP_TLS : 0));
        tls_cert_ok = scert;
        if ((r == -301 || r == -302 || r == -303 || r == -307 || r == -308) && http_location[0]) {
            static char nxt[760];
            url_join(full, http_location, nxt, sizeof(nxt));
            ksprintf(full, "%s", nxt);
            continue;
        }
        if (r > 0) wc_put(start, full, 0, where, r);
        return r;
    }
    return -1;
}

/* (4.4) большие таблицы стилей (до 8 МБ) — в свободной памяти 132..148 МБ (её отдаёт JavaScript, если памяти от 232 МБ),
   с кэшем: страница со скриптами разбирается заново после каждого изменения — качать не каждый раз */
#define CSS_CACHE ((u8 *)0x8400000)
#define CSS_CACHE_SIZE 0x1000000
static struct { char u[200]; u32 off, len; } cssc[6];
static int ncssc; static u32 cssc_top;
static int fetch_css(const char *raw);
static int fetch_css_big(const char *raw, const u8 **out)
{
    *out = WEB_IMG_FILE;
    if (mem_total_mb() < 232 || !js2_live) return fetch_css(raw);
    static char h[700];
    int n = 0;
    for (const char *q = raw; *q && n < 699; q++) { if (*q == '&' && starts_ci(q, "&amp;")) { h[n++] = '&'; q += 4; } else h[n++] = *q; }
    h[n] = 0;
    url_join(url, h, css_base, sizeof(css_base));
    for (int i = 0; i < ncssc; i++) if (!strncmp(cssc[i].u, css_base, sizeof(cssc[i].u) - 1)) { *out = CSS_CACHE + cssc[i].off; return cssc[i].len; }
    u8 *d;
    n = web_fetch_big(css_base, &d);
    if (n <= 0) return n;
    if (n > 0x800000) n = 0x800000;
    if (cssc_top + n > CSS_CACHE_SIZE || ncssc >= 6) { ncssc = 0; cssc_top = 0; }   /* полон — с начала */
    memcpy(CSS_CACHE + cssc_top, d, n);
    ksprintf(cssc[ncssc].u, "%.199s", css_base); cssc[ncssc].off = cssc_top; cssc[ncssc].len = n;
    *out = CSS_CACHE + cssc_top;
    cssc_top += (n + 15) & ~15u; ncssc++;
    return n;
}
/* Скачать таблицу стилей (адрес — как в <link href>): в WEB_IMG_FILE. css_base — её полный адрес */
static int fetch_css(const char *raw)
{
    static char h[700];
    int n = 0;
    for (const char *q = raw; *q && n < 699; q++) {            /* &amp; -> & */
        if (*q == '&' && starts_ci(q, "&amp;")) { h[n++] = '&'; q += 4; }
        else h[n++] = *q;
    }
    h[n] = 0;
    url_join(url, h, css_base, sizeof(css_base));
    return fetch_abs(css_base, WEB_IMG_FILE, FILE_MAX);
}

/* где лежат большие таблицы */
static void rich_mem_init(void)
{
    if (himem_ok()) {
        u8 *p = RICH_TABLES;
        rnd = (struct node *)p; p += sizeof(struct node) * RN_BIG;
        rlast = (u16 *)p; p += 2 * RN_BIG;
        rcomps = (struct comp *)p; p += sizeof(struct comp) * RC_BIG;
        rrules = (struct rule *)p; p += sizeof(struct rule) * RR_BIG;
        rdecls = (struct decl *)p; p += sizeof(struct decl) * RD_BIG;
        rsort = (u16 *)p; p += 2 * RR_BIG;
        p = (u8 *)(((unsigned long)p + 15) & ~15UL);
        ritems = (struct item *)p;
        ctag_name = (char (*)[CTAG_LEN])(RICH_TABLES + 0x1C0000); ctag_max = CTAG_MAX;   /* (4.4) после ritems (1,78 МБ), до словаря Brotli */
        rn_max = RN_BIG; rc_max = RC_BIG; rr_max = RR_BIG; rd_max = RD_BIG; ri_max = RI_BIG;
    } else {
        rnd = rnd_small; rlast = rlast_small; rcomps = rcomps_small; rrules = rrules_small; rdecls = rdecls_small; rsort = rsort_small; ritems = ritems_small;
        ctag_max = 0;
        rn_max = RN_SMALL; rc_max = RC_SMALL; rr_max = RR_SMALL; rd_max = RD_SMALL; ri_max = RI_SMALL;
    }
}

/* Разобрать страницу заново (новая страница): дерево + таблицы стилей (в т.ч. скачать внешние) */
static void rich_load(const char *s, int len, int plain, int net)
{
    rich_mem_init();
    in_n = 0; ipool_n = 0;
    memset(ihash, 0, sizeof(ihash));
    rc_n = rr_n = rd_n = 0; ncvars = 0; cvpool_n = 0; rich_author = 0;
    nctag = 0; rich_css_filter = 0; rich_css_big = js2_live;    /* (4.4) страница скриптов: имена атрибутов — в таблицу (фильтр CSS) */
    font_reset();
    dom_parse(s, len, plain);
    { static const char *const st[] = { "show", "in", "open", "active", "collapse", "collapsed", "expanded", "selected", "hidden" };
      for (int q = 0; q < 9; q++) intern(st[q], strlen(st[q])); }   /* классы, которые ставит щелчок, — не отбрасывать */
    rich_rem = 16;
    { int r = root_node(); char a[200]; node_attr(r, "style", a, sizeof(a));   /* (4.4) <html style="font-size: 62.5%"> — для rem */
      for (char *q = a; *q; q++) if (starts_ci(q, "font-size:")) {
          q += 10; while (*q == ' ') q++;
          int v = 0, fr = 0, fd = 1; while (*q >= '0' && *q <= '9') v = v * 10 + *q++ - '0';
          if (*q == '.') { q++; while (*q >= '0' && *q <= '9') { if (fd < 100) { fr = fr * 10 + *q - '0'; fd *= 10; } q++; } }
          int x100 = v * 100 + fr * 100 / fd;
          int px = *q == '%' ? 16 * x100 / 10000 : (q[0] == 'p' && q[1] == 'x') ? x100 / 100 : 0;
          if (px >= 6 && px <= 40) rich_rem = px;
          break;
      } }
    css_parse(UA_CSS, sizeof(UA_CSS) - 1, 0, 65535, 0, 0);
    int sheets = 0;
    upool_n = 0;
    for (int i = 0; i < ncsrc; i++) {
        ksprintf(css_base, "%s", url);                      /* url(...) в <style> — от адреса страницы */
        if (csrc[i].kind == 0) { rich_css_filter = js2_live; css_parse(s + csrc[i].off, csrc[i].len, 0, 65535, 1, 0); rich_css_filter = 0; continue; }
        if (!net || sheets >= 8) continue;                  /* (4.4) было 4: у YouTube их больше */
        char href[700];
        attr_value(s + csrc[i].off, csrc[i].len, "href", href, sizeof(href));
        if (!href[0] || !memcmp(href, "data:", 5) || 0) continue;
        sheets++;
        ksprintf(gstatus, "Loading styles %d ...", sheets);
        desk_redraw();
        desk_flush();
        const u8 *cd = WEB_IMG_FILE;
        int n = fetch_css_big(href, &cd);
        rich_css_filter = n > 131072 || js2_live;           /* (4.4) большая (YouTube — 3,9 МБ): только правила для этой страницы */
        if (n > 0) css_parse((const char *)cd, n, 0, 65535, 1, 0);
        rich_css_filter = 0;
    }
    gstatus[0] = 0;
    rules_sort();
    fonts_pending = net;                                    /* шрифты сайта (@font-face) скачаем после первого показа страницы */
    ksprintf(css_base, "%s", url);                          /* style="..." — от адреса страницы */
    upool_base = upool_n;
    js_load();                                              /* (с 3.0) <script>: функции, простые команды, onload */
}
