/* ============================================================
   webfont.inc — шрифты сайтов (@font-face): TrueType (.ttf) и WOFF.

   Буква в таком шрифте — не картинка, а контур: точки, соединённые
   прямыми и плавными дугами (кривые Безье). Чтобы нарисовать букву
   размером px, контур масштабируем, режем дуги на короткие отрезки и
   закрашиваем то, что внутри. Внутри — там, где контур обходит точку
   (правило "ненулевого обхода"). Каждую строку точек проверяем 4 раза
   (на 4 высотах) и учитываем, какую долю точки закрывает буква:
   получается мягкий край (сглаживание), его смешиваем с фоном.
   Готовые буквы хранятся в кэше. Память: 56..60 МБ (WEB_FONT_MEM).
   WOFF2 (сжатие Brotli) и шрифты с контурами CFF (.otf) не умеем —
   тогда текст рисуется встроенным шрифтом.
   ============================================================ */

int zlib_inflate(const u8 *src, int len, u8 *dst, int max);   /* image.c */
static int fetch_abs(const char *start, u8 *where, int max);   /* weblay.inc */

#ifndef FONT_MEM
#define FONT_MEM     WEB_FONT_MEM
#endif
#define FONT_DATA    (0x2C0000)                 /* сами файлы шрифтов (2,75 МБ) */
#define FONT_WORK    (FONT_MEM + FONT_DATA)     /* рабочие таблицы рисования букв (256 КБ) */
#define MAX_FACES    10

struct face {
    u16 fam; u8 bold, italic, state;            /* state: 0 не грузили, 1 готов, 2 не вышло */
    u8 latin;                                   /* unicode-range: 2 — все буквы, 1 — есть латиница, 0 — только другие (кириллица, греческий...) */
    short url;
    struct ttf_face t;                          /* таблицы шрифта (ttf.c) */
};
#define SYS_FACE     MAX_FACES                  /* faces[10], [11], [12] — системный шрифт Runix (обычный, жирный, моноширинный) */
static struct face faces[MAX_FACES + 3];
static int nfaces;
static u32 fmem_n;
static struct ttf_cache wcache;                 /* готовые буквы шрифтов сайтов */

static u32 be16(const u8 *p) { return p[0] << 8 | p[1]; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int bs16(const u8 *p) { return (short)(p[0] << 8 | p[1]); }

static void face_rule(const char *s, int len)
{
    if (nfaces >= MAX_FACES) return;
    char fam[64];
    int bold = 0, italic = 0, url = 0, i = 0, latin = 2;
    fam[0] = 0;
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == ';' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++;
        int ns = i;
        while (i < len && s[i] != ':' && s[i] != ';') i++;
        if (i >= len || s[i] != ':') break;
        int ne = i++;
        while (ne > ns && s[ne - 1] == ' ') ne--;
        while (i < len && s[i] == ' ') i++;
        int vs = i, depth = 0;
        char q = 0;
        while (i < len && (depth || q || s[i] != ';')) {
            if (q) { if (s[i] == q) q = 0; }
            else if (s[i] == '"' || s[i] == '\'') q = s[i];
            else if (s[i] == '(') depth++;
            else if (s[i] == ')' && depth) depth--;
            i++;
        }
        const char *v = s + vs;
        int vl = i - vs;
        if (ne - ns == 11 && starts_ci(s + ns, "font-family")) {
            int a = 0, b = vl;
            while (a < b && (v[a] == '"' || v[a] == '\'' || v[a] == ' ')) a++;
            while (b > a && (v[b - 1] == '"' || v[b - 1] == '\'' || v[b - 1] == ' ')) b--;
            if (b - a > 0 && b - a < 63) { for (int k = 0; k < b - a; k++) fam[k] = lower(v[a + k]); fam[b - a] = 0; }
        } else if (ne - ns == 11 && starts_ci(s + ns, "font-weight")) {
            int x = 0;
            const char *p = v;
            if (starts_ci(v, "bold")) bold = 1;
            else if (num100b(&p, v + vl, &x)) {
                bold = x >= 60000;
                while (p < v + vl && *p == ' ') p++;
                if (p < v + vl && *p >= '0' && *p <= '9') bold = 2;          /* "100 900" — переменный шрифт: любой */
            }
        } else if (ne - ns == 13 && starts_ci(s + ns, "unicode-range")) {   /* "U+0000-00FF, U+0131": есть ли латиница (буква A)? */
            latin = 0;
            for (const char *p = v; p < v + vl; p++) {
                if ((*p | 32) != 'u' || p[1] != '+') continue;
                p += 2;
                u32 a = 0, b;
                while (p < v + vl && hexd(*p) >= 0) a = a * 16 + hexd(*p++);
                b = a;
                if (p < v + vl && *p == '-') { p++; b = 0; while (p < v + vl && hexd(*p) >= 0) b = b * 16 + hexd(*p++); }
                if (a <= 0x41 && b >= 0x41) latin = 1;
            }
        } else if (ne - ns == 10 && starts_ci(s + ns, "font-style")) {
            if (starts_ci(v, "italic") || starts_ci(v, "oblique")) italic = 1;
        } else if (ne - ns == 3 && starts_ci(s + ns, "src")) {
            int best = 0;
            for (int a = 0; a < vl; ) {                    /* части через запятую: url(...) format(...) */
                int b = a, d = 0;
                while (b < vl && (d || v[b] != ',')) { if (v[b] == '(') d++; else if (v[b] == ')') d--; b++; }
                const char *u = 0;
                int ul = 0, rank = 0;
                for (int k = a; k + 4 < b; k++) if (starts_ci(v + k, "url(")) {
                    u = v + k;
                    int e = k;
                    while (e < b && v[e] != ')') e++;
                    ul = e + 1 - k;
                    break;
                }
                if (u) {
                    int woff2 = 0, woff = 0, ttf = 0;
                    for (int k = a; k + 4 <= b; k++) {
                        if (starts_ci(v + k, "woff2")) woff2 = 1;
                        else if (starts_ci(v + k, "woff")) woff = 1;
                        if (starts_ci(v + k, "truetype") || starts_ci(v + k, "opentype") || starts_ci(v + k, ".ttf")) ttf = 1;
                    }
                    rank = ttf ? 4 : woff2 ? 2 : woff ? 3 : 1;   /* TrueType проще всего; WOFF2 — нужен словарь Brotli */
                    if (rank > best) { int r = css_url(u, ul); if (r) { url = r; best = rank; } }
                }
                a = b + 1;
            }
        }
    }
    if (!fam[0] || !url) return;
    struct face *f = &faces[nfaces++];
    memset(f, 0, sizeof(*f));
    f->fam = intern(fam, strlen(fam));
    f->bold = bold; f->italic = italic; f->url = url; f->latin = latin;
}

/* font-family: "Open Sans", Arial, sans-serif -> до трёх имён (номера в словаре) */
static void put_families(const char *v, int imp)
{
    int ids[3] = { 0, 0, 0 }, n = 0;
    for (const char *p = v; *p && n < 3; ) {
        while (*p == ' ' || *p == ',' || *p == '"' || *p == '\'') p++;
        const char *a = p;
        while (*p && *p != ',') p++;
        const char *b = p;
        while (b > a && (b[-1] == ' ' || b[-1] == '"' || b[-1] == '\'')) b--;
        if (b - a > 0 && b - a < 63) { int id = intern_lc(a, b - a); if (id) ids[n++] = id; }
    }
    if (n) put_decl(P_FFAM, K_VAL, ids[0], ids[1], ids[2], imp);
}

/* ---------- файл шрифта -> таблицы ---------- */
/* ---------- WOFF2: таблицы сжаты одним потоком Brotli, а буквы (glyf/loca) ещё и переупакованы ---------- */
int brotli_decode(const u8 *in, int inlen, u8 *out, int outmax, const u8 *dict, u8 *work, int worksize);   /* brotli.c */
#ifndef BRO_DICT
#define BRO_DICT ((u8 *)0x4F00000)                  /* словарь Brotli (122 КБ), 79 МБ */
#endif
static int bro_dict_ok;
static int bro_dict_load(const u8 *keep, int kn)     /* keep — сам шрифт: лежит в памяти загрузок, докачка словаря его бы затёрла */
{
    if (bro_dict_ok) return bro_dict_ok > 0;
    bro_dict_ok = -1;
    if (!himem_ok()) return 0;
    if (fs_read_file("/sys/brotli.dic", (char *)BRO_DICT, 122784) == 122784) bro_dict_ok = 1;   /* старые системы: несжатый */
    else {                                          /* сейчас: сжатый zlib (/sys/brotli.dz), распаковать */
        u8 *z = BRO_DICT + 0x20000;                 /* 79.1..79.2 МБ — временно */
        int n = fs_read_file("/sys/brotli.dz", (char *)z, 0x18000);
#ifndef RICH_DEBUG
        if (n <= 0 && kn > 0 && kn < 0x200000) {    /* (4.6) на Live CD словарю нет места: скачать (подпись проверяет update_get) */
            u8 *d, *save = DL_BIG + 0x600000;
            memcpy(save, keep, kn);
            n = update_get("brotli.dz", &d);
            if (n > 0x18000) n = 0;
            if (n > 0) memcpy(z, d, n);
            memcpy((u8 *)keep, save, kn);
            if (n > 0 && fs_free_bytes() > (u32)n + 0x40000) fs_write_file("/sys/brotli.dz", (char *)z, n);
        }
#endif
        if (n > 0 && zlib_inflate(z, n, BRO_DICT, 122784) == 122784) bro_dict_ok = 1;
    }
    return bro_dict_ok > 0;
}
static u32 b128(const u8 **p, const u8 *e)
{
    u32 v = 0;
    for (int i = 0; i < 5 && *p < e; i++) { u8 c = *(*p)++; v = v << 7 | (c & 0x7f); if (!(c & 0x80)) break; }
    return v;
}
static int u255(const u8 **p, const u8 *e)
{
    if (*p >= e) return 0;
    int c = *(*p)++;
    if (c == 253) { if (*p + 2 > e) return 0; int v = (*p)[0] << 8 | (*p)[1]; *p += 2; return v; }
    if (c == 255) return *p < e ? 253 + *(*p)++ : 0;
    if (c == 254) return *p < e ? 506 + *(*p)++ : 0;
    return c;
}
static void put16(u8 *p, int v) { p[0] = v >> 8; p[1] = v; }
static void put32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static const char woff2_tags[] = "cmapheadhheahmtxmaxpnameOS/2postcvt fpgmglyflocaprepCFF VORGEBDTEBLCgasphdmxkernLTSHPCLTVDMXvheavmtxBASEGDEFGPOSGSUBEBSCJSTFMATHCBDTCBLCCOLRCPALSVG sbixacntavarbdatblocbslncvarfdscfeatfmtxfvargvarhstyjustlcarmortmorxopbdproptrakZapfSilfGlatGlocFeatSill";

/* переупакованные буквы -> обычные таблицы glyf и loca (в память шрифтов) */
static int woff2_glyf(struct face *f, const u8 *g, u32 gl)
{
    if (gl < 36) return 0;
    int ng = be16(g + 4);
    const u8 *end = g + gl, *s[7];
    u32 sz[7];
    const u8 *q = g + 36;
    for (int i = 0; i < 7; i++) { sz[i] = be32(g + 8 + i * 4); s[i] = q; q += sz[i]; if (q > end) return 0; }
    const u8 *nc_s = s[0], *np_s = s[1], *fl_s = s[2], *gs = s[3], *cs = s[4], *bb = s[5], *ins = s[6];
    const u8 *bbv = bb + ((ng + 31) >> 5) * 4;
    u32 lsz = (ng + 1) * 4;
    if (fmem_n + lsz + 16 > FONT_DATA - 0x5000) return 0;     /* (4.7) последние 20 КБ — черновики точек: переменным модуля тесно */
    u8 *loca = FONT_MEM + fmem_n;
    fmem_n += (lsz + 7) & ~7u;
    u8 *out = FONT_MEM + fmem_n, *o = out;
    u8 *lim = FONT_MEM + FONT_DATA - 0x5000;
    short *const xs = (short *)(void *)lim, *const ys = xs + 4096;
    u8 *const on = (u8 *)(ys + 4096);
    static u16 ends[512];
    for (int gi = 0; gi < ng; gi++) {
        put32(loca + gi * 4, o - out);
        if (nc_s + 2 > s[1]) return 0;
        int nc = bs16(nc_s); nc_s += 2;
        int hasbb = (bb[gi >> 3] >> (7 - (gi & 7))) & 1;
        if (nc == 0) continue;
        if (nc > 0) {
            if (nc > 512) return 0;
            int npt = 0;
            for (int c = 0; c < nc; c++) { npt += u255(&np_s, s[2]); ends[c] = npt - 1; }
            if (npt > 4096 || fl_s + npt > s[3]) return 0;
            int x = 0, y = 0, mnx = 32767, mny = 32767, mxx = -32768, mxy = -32768;
            for (int i = 0; i < npt; i++) {
                int fl = *fl_s++, f7 = fl & 0x7f, dx, dy;
                on[i] = !(fl & 0x80);
                const u8 *p = gs;
                int nb = f7 < 84 ? 1 : f7 < 120 ? 2 : f7 < 124 ? 3 : 4;
                if (gs + nb > s[4]) return 0;
                #define WS(fl, v) (((fl) & 1) ? (v) : -(v))
                if (f7 < 10) { dx = 0; dy = WS(f7, ((f7 & 14) << 7) + p[0]); }
                else if (f7 < 20) { dx = WS(f7, (((f7 - 10) & 14) << 7) + p[0]); dy = 0; }
                else if (f7 < 84) { int b0 = f7 - 20, b1 = p[0]; dx = WS(f7, 1 + (b0 & 0x30) + (b1 >> 4)); dy = WS(f7 >> 1, 1 + ((b0 & 0x0c) << 2) + (b1 & 0x0f)); }
                else if (f7 < 120) { int b0 = f7 - 84; dx = WS(f7, 1 + ((b0 / 12) << 8) + p[0]); dy = WS(f7 >> 1, 1 + (((b0 % 12) >> 2) << 8) + p[1]); }
                else if (f7 < 124) { int b2 = p[1]; dx = WS(f7, (p[0] << 4) + (b2 >> 4)); dy = WS(f7 >> 1, ((b2 & 0x0f) << 8) + p[2]); }
                else { dx = WS(f7, (p[0] << 8) + p[1]); dy = WS(f7 >> 1, (p[2] << 8) + p[3]); }
                #undef WS
                gs += nb;
                xs[i] = dx; ys[i] = dy;
                x += dx; y += dy;
                if (x < mnx) mnx = x; if (x > mxx) mxx = x;
                if (y < mny) mny = y; if (y > mxy) mxy = y;
            }
            int il = u255(&gs, s[4]);
            ins += il;
            if (hasbb) { mnx = bs16(bbv); mny = bs16(bbv + 2); mxx = bs16(bbv + 4); mxy = bs16(bbv + 6); bbv += 8; }
            if (o + 12 + nc * 2 + npt * 5 > lim) return 0;
            put16(o, nc); put16(o + 2, mnx); put16(o + 4, mny); put16(o + 6, mxx); put16(o + 8, mxy); o += 10;
            for (int c = 0; c < nc; c++) { put16(o, ends[c]); o += 2; }
            put16(o, 0); o += 2;                              /* инструкций нет */
            for (int i = 0; i < npt; i++) *o++ = on[i];        /* флаг: только "на контуре"; координаты — по 2 байта */
            for (int i = 0; i < npt; i++) { put16(o, xs[i]); o += 2; }
            for (int i = 0; i < npt; i++) { put16(o, ys[i]); o += 2; }
        } else {                                              /* составная: части как есть */
            if (!hasbb || o + 10 > lim) return 0;
            put16(o, -1); memcpy(o + 2, bbv, 8); bbv += 8; o += 10;
            const u8 *c0 = cs;
            int fl, instr = 0;
            do {
                if (cs + 4 > s[5]) return 0;
                fl = be16(cs);
                int len = 4 + ((fl & 1) ? 4 : 2) + ((fl & 8) ? 2 : (fl & 0x40) ? 4 : (fl & 0x80) ? 8 : 0);
                if (fl & 0x100) instr = 1;
                cs += len;
            } while (fl & 0x20);
            if (cs > s[5] || o + (cs - c0) > lim) return 0;
            memcpy(o, c0, cs - c0); o += cs - c0;
            if (instr) { int il = u255(&gs, s[4]); ins += il; }
        }
        if ((o - out) & 1) *o++ = 0;
    }
    put32(loca + ng * 4, o - out);
    u32 glen = o - out;
    fmem_n += (glen + 7) & ~7u;
    ttf_take(&f->t, 0x676C7966, out, glen);
    ttf_take(&f->t, 0x6C6F6361, loca, lsz);
    (void)ins;
    return 1;
}

static int woff2_parse(struct face *f, const u8 *d, int n)
{
    if (n < 48 || !bro_dict_load(d, n) || be32(d + 4) == 0x74746366) return 0;   /* без словаря или коллекция шрифтов */
    int nt = be16(d + 12);
    u32 comp = be32(d + 20);
    const u8 *p = d + 48, *e = d + n;
    struct { u32 tag, len; u8 tr; } tab[64];
    if (nt > 64) return 0;
    u32 total = 0;
    for (int i = 0; i < nt; i++) {
        if (p >= e) return 0;
        int fl = *p++, ti = fl & 63, ver = fl >> 6;
        u32 tag;
        if (ti == 63) { if (p + 4 > e) return 0; tag = be32(p); p += 4; }
        else tag = (u8)woff2_tags[ti * 4] << 24 | (u8)woff2_tags[ti * 4 + 1] << 16 | (u8)woff2_tags[ti * 4 + 2] << 8 | (u8)woff2_tags[ti * 4 + 3];
        u32 orig = b128(&p, e);
        int gl = tag == 0x676C7966 || tag == 0x6C6F6361;
        int tr = gl ? ver == 0 : ver != 0;
        u32 len = tr ? b128(&p, e) : orig;
        tab[i].tag = tag; tab[i].len = len; tab[i].tr = tr;
#ifdef RICH_DEBUG
        fprintf(stderr, "woff2 table %c%c%c%c orig=%u len=%u tr=%d ver=%d\n", tag >> 24, tag >> 16, tag >> 8, tag, orig, len, tr, ver);
#endif
        total += len;
    }
    if (p + comp > e || total > 0x400000) return 0;
    u8 *raw = DL_BIG + 0x200000;                              /* распакованное — во вторую часть памяти загрузок */
    int got = brotli_decode(p, comp, raw, 0x400000, BRO_DICT, DL_BIG + 0x600000, 0x400000);
    if (got < (int)total) return 0;
    const u8 *glyf = 0, *hmtx = 0;
    u32 glen = 0, hlen = 0;
    int glyf_tr = 0, hmtx_tr = 0;
    u32 off = 0;
    for (int i = 0; i < nt; i++) {
        const u8 *t = raw + off;
        u32 tag = tab[i].tag, len = tab[i].len;
        off += len;
        if (tag == 0x676C7966) { glyf = t; glen = len; glyf_tr = tab[i].tr; continue; }
        if (tag == 0x6C6F6361) { if (!tab[i].tr) { u8 *dst = FONT_MEM + fmem_n; if (fmem_n + len > FONT_DATA) return 0; memcpy(dst, t, len); ttf_take(&f->t, tag, dst, len); fmem_n += (len + 7) & ~7u; } continue; }
        if (tag == 0x686D7478) { hmtx = t; hlen = len; hmtx_tr = tab[i].tr; continue; }
        if (tag != 0x68656164 && tag != 0x636D6170 && tag != 0x68686561 && tag != 0x6D617870) continue;
        if (fmem_n + len + 8 > FONT_DATA) return 0;
        u8 *dst = FONT_MEM + fmem_n;
        memcpy(dst, t, len);
        ttf_take(&f->t, tag, dst, len);
        fmem_n += (len + 7) & ~7u;
    }
    if (!f->t.hhea || !f->t.head || !glyf || !hmtx) return 0;
    int nhm = be16(f->t.hhea + 34);
    if (hmtx_tr) {                                            /* ширины идут первыми — собираем обычную hmtx */
        if (1 + nhm * 2 > (int)hlen || fmem_n + nhm * 4 + 8 > FONT_DATA) return 0;
        u8 *dst = FONT_MEM + fmem_n;
        for (int i = 0; i < nhm; i++) { dst[i * 4] = hmtx[1 + i * 2]; dst[i * 4 + 1] = hmtx[2 + i * 2]; dst[i * 4 + 2] = dst[i * 4 + 3] = 0; }
        ttf_take(&f->t, 0x686D7478, dst, nhm * 4);
        fmem_n += (nhm * 4 + 7) & ~7u;
    } else {
        if (fmem_n + hlen + 8 > FONT_DATA) return 0;
        u8 *dst = FONT_MEM + fmem_n;
        memcpy(dst, hmtx, hlen);
        ttf_take(&f->t, 0x686D7478, dst, hlen);
        fmem_n += (hlen + 7) & ~7u;
    }
    if (glyf_tr) {
        if (!woff2_glyf(f, glyf, glen)) return 0;
        ((u8 *)f->t.head)[50] = 0; ((u8 *)f->t.head)[51] = 1;   /* loca — длинная (по 4 байта) */
    } else {
        if (fmem_n + glen + 8 > FONT_DATA) return 0;
        u8 *dst = FONT_MEM + fmem_n;
        memcpy(dst, glyf, glen);
        ttf_take(&f->t, 0x676C7966, dst, glen);
        fmem_n += (glen + 7) & ~7u;
    }
    return ttf_finish(&f->t);
}

/* файл шрифта -> таблицы. WOFF: таблицы сжаты zlib — распаковываем каждую в память шрифтов */
static int face_parse(struct face *f, const u8 *d, int n)
{
    if (n < 64) return 0;
    memset(&f->t, 0, sizeof(f->t));
    if (be32(d) == 0x774F4632) return woff2_parse(f, d, n);
    if (be32(d) == 0x774F4646) {
        int nt = be16(d + 12);
        if (44 + nt * 20 > n) return 0;
        for (int t = 0; t < nt; t++) {
            const u8 *e = d + 44 + t * 20;
            u32 tag = be32(e), off = be32(e + 4), comp = be32(e + 8), orig = be32(e + 12);
            if (tag != 0x68656164 && tag != 0x636D6170 && tag != 0x68686561 && tag != 0x686D7478 && tag != 0x6C6F6361 && tag != 0x676C7966 && tag != 0x6D617870) continue;
            if (off + comp > (u32)n || orig > 2000000 || fmem_n + orig + 8 > FONT_DATA) return 0;
            u8 *dst = FONT_MEM + fmem_n;
            if (comp < orig) { if (zlib_inflate(d + off, comp, dst, orig) != (int)orig) return 0; }
            else memcpy(dst, d + off, orig);
            ttf_take(&f->t, tag, dst, orig);
            fmem_n += (orig + 7) & ~7;
        }
        return ttf_finish(&f->t);
    }
    if (fmem_n + n + 8 > FONT_DATA) return 0;
    u8 *base = FONT_MEM + fmem_n;
    memcpy(base, d, n);
    fmem_n += (n + 7) & ~7;
    return ttf_parse(&f->t, base, n);
}

static int px_of(int px) { px = px * rich_zoom / 100; return px < 6 ? 6 : px > 120 ? 120 : px; }

/* ширины букв: для пары (шрифт, размер) — таблица на 256 наших кодов, в 1/64 точки */
static struct { u8 face, size; short adv[256]; } acache[8];
static int acache_n, acache_next;
static const short *adv_table(int fi, int px)
{
    for (int i = 0; i < acache_n; i++) if (acache[i].face == fi && acache[i].size == px) return acache[i].adv;
    int slot = acache_n < 8 ? acache_n++ : (acache_next++ & 7);
    const struct ttf_face *f = &faces[fi].t;
    acache[slot].face = fi; acache[slot].size = px;
    const struct ttf_face *sf = faces[SYS_FACE].state == 1 ? &faces[SYS_FACE].t : 0;
    for (int c = 0; c < 256; c++) {
        int gid = ttf_gid(f, code_to_cp(c));
        int v = !gid && sf && c != ' ' ? ttf_adv64(sf, px, ttf_gid(sf, code_to_cp(c))) : ttf_adv64(f, px, gid);   /* нет буквы — ширина из системного шрифта */
        acache[slot].adv[c] = v > 30000 ? 30000 : v;
    }
    return acache[slot].adv;
}

static void font_reset(void)
{
    nfaces = 0; fmem_n = 0; acache_n = 0;
    for (int b = 0; b < 3; b++) {                           /* системный шрифт — для сайтов без своего */
        const struct ttf_face *t = sysfont_face(b);
        faces[SYS_FACE + b].state = t ? 1 : 0;
        faces[SYS_FACE + b].bold = b == 1;
        if (t) faces[SYS_FACE + b].t = *t;
    }
    ttf_cache_init(&wcache, FONT_MEM + FONT_DATA, 0x400000 - FONT_DATA);
}

static const struct ttf_gent *glyph_get(int fi, int px, int code)
{
    if (fi < SYS_FACE && faces[SYS_FACE].state == 1 && !ttf_gid(&faces[fi].t, code_to_cp(code)))
        fi = SYS_FACE;                                     /* в шрифте сайта нет такой буквы — системная */
    return ttf_glyph(&wcache, &faces[fi].t, fi, px, 256, code_to_cp(code));   /* (4.6) шрифту нужен Юникод: русские буквы были кракозябрами */
}

static int text_w64(const struct style *st, const char *s, int n)
{
    if (!st->face) return n * st->gw * 64;
    const short *a = adv_table(st->face - 1, px_of(st->fpx));
    int w = 0;
    for (int i = 0; i < n; i++) w += a[(u8)s[i] == 1 ? ' ' : (u8)s[i]];
    return w;
}
static int ch_w64(const struct style *st, int ch)
{
    if (!st->face) return st->gw * 64;
    return adv_table(st->face - 1, px_of(st->fpx))[ch == 1 ? ' ' : ch & 255];
}

/* какие шрифты нужны странице: те, чьё имя есть в font-family; скачиваем и разбираем (до 6) */
static int fonts_pending;
static int fonts_load(void)
{
    if ((ramdisk_active() && !himem_ok()) || (1024 + BOOT_MEM_KB) * 1024 < 0x3C00000) { nfaces = 0; return 0; }   /* Live CD без верхней памяти или мало памяти */
    int loaded = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < nfaces && loaded < 6; i++) {
            struct face *f = &faces[i];
            if (f->state || (pass == 0) != (f->bold != 1) || f->italic) continue;
            if (!f->latin) {                                /* только кириллица/греческий: если есть такой же с латиницей — этот не нужен */
                int other = 0;
                for (int k = 0; k < nfaces; k++) if (k != i && faces[k].fam == f->fam && faces[k].bold == f->bold && faces[k].latin) other = 1;
                if (other) continue;
            }
            int used = 0;
            for (int d = 0; d < rd_n && !used; d++)
                if (rdecls[d].prop == P_FFAM && (rdecls[d].a == f->fam || rdecls[d].b == f->fam || rdecls[d].c == f->fam)) used = 1;
            if (!used) continue;
            ksprintf(gstatus, "Loading fonts %d ...", loaded + 1);
            desk_redraw();
            desk_flush();
            int n = fetch_abs(upool + f->url - 1, DL_BIG, 0x200000);          /* до 2 МБ — в память больших загрузок */
            f->state = n > 0 && face_parse(f, DL_BIG, n) ? 1 : 2;
            if (f->state == 1) loaded++;
        }
    gstatus[0] = 0;
    return loaded;
}

/* шрифт для стиля: первое имя из font-family, для которого есть загруженный @font-face */
static void pick_face(struct style *st)
{
    st->face = 0; st->fsyn = 0;
    for (int k = 0; k < 3 && st->ffam[k]; k++) {
        int best = -1, bs = -1;
        for (int i = 0; i < nfaces; i++) {
            struct face *f = &faces[i];
            if (f->state != 1 || f->fam != st->ffam[k]) continue;
            int sc = ((f->bold == 2 || (f->bold == 1) == (st->bold != 0)) ? 2 : 1) + (f->latin ? 2 : 0);
            if (sc > bs) { bs = sc; best = i; }
        }
        if (best >= 0) {
            st->face = best + 1;
            st->fsyn = st->bold && faces[best].bold == 0;   /* жирного шрифта нет — "наводим" обычный дважды */
            return;
        }
    }
    /* своего шрифта нет: текст — системным сглаженным шрифтом, код и моноширинное — моноширинным */
    if (!sysfont_on()) return;
    if (st->pre) { if (faces[SYS_FACE + 2].state == 1) st->face = SYS_FACE + 3; return; }
    for (int k = 0; k < 3 && st->ffam[k]; k++) {
        const char *nm = ipool + itab[st->ffam[k]].off;
        int l = itab[st->ffam[k]].len;
        if ((l >= 4 && !memcmp(nm, "mono", 4)) || (l >= 7 && !memcmp(nm, "courier", 7)) || (l >= 8 && !memcmp(nm, "consolas", 8)) ||
            (l >= 5 && !memcmp(nm, "menlo", 5)) || (l >= 6 && !memcmp(nm, "monaco", 6)) || (l >= 9 && !memcmp(nm, "monospace", 9)) ||
            (l >= 10 && !memcmp(nm, "sfmono", 6)) || (l >= 3 && !memcmp(nm, "ui-monospace", l < 12 ? l : 12))) {
            if (faces[SYS_FACE + 2].state == 1) st->face = SYS_FACE + 3;
            return;
        }
        if (l >= 3) break;                                  /* первое имя не моноширинное — дальше не смотрим */
    }
    int b = st->bold ? 1 : 0;
    if (faces[SYS_FACE + b].state == 1) st->face = SYS_FACE + b + 1;
}
