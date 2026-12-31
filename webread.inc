/* ============================================================
   webread.inc — три помощника браузера:
     V — режим чтения: из страницы берём только саму статью
         (абзацы, заголовки, картинки) и показываем её спокойно:
         крупные буквы, узкая колонка, без меню и рекламы.
     S — сохранить страницу целиком: файл .html и рядом папка
         имя_files с картинками, стилями и шрифтами. Такую страницу
         можно открыть без интернета (Files -> двойной щелчок).
     D — загрузки: что скачали в этот раз и что лежит в Downloads.
   ============================================================ */

static int rd_ends(const char *s, const char *e)
{
    int l = strlen(s), n = strlen(e);
    if (l < n) return 0;
    for (int i = 0; i < n; i++) if (lower(s[l - n + i]) != e[i]) return 0;
    return 1;
}

/* ---------------- загрузки ---------------- */
#define DLS_MAX 20
static struct { char name[28]; char path[FS_PATH_MAX + 40]; int kb; } dls[DLS_MAX];
static int ndls;

static void dl_note(const char *p, int bytes)
{
    if (ndls == DLS_MAX) { memmove(&dls[0], &dls[1], sizeof(dls[0]) * (DLS_MAX - 1)); ndls--; }
    const char *b = p;
    for (const char *q = p; *q; q++) if (*q == '/') b = q + 1;
    int n = 0;
    while (b[n] && n < 27) { dls[ndls].name[n] = b[n]; n++; }
    dls[ndls].name[n] = 0;
    n = 0;
    while (p[n] && n < (int)sizeof(dls[0].path) - 1) { dls[ndls].path[n] = p[n]; n++; }
    dls[ndls].path[n] = 0;
    dls[ndls].kb = (bytes + 1023) / 1024;
    ndls++;
}

static void downloads_page(void)
{
    static char html[12288];
    static struct fs_item it[64];
    char dir[FS_PATH_MAX];
    user_dir(dir, "Downloads");
    int k;
    ksprintf(html, "<title>Downloads</title><h1>Downloads</h1><h2>This time</h2><ul>");
    k = strlen(html);
    for (int i = ndls - 1; i >= 0 && k < 5000; i--) { ksprintf(html + k, "<li><a href=\"file://%s\">%s</a> - %d KB", dls[i].path, dls[i].name, dls[i].kb); k = strlen(html); }
    if (!ndls) { ksprintf(html + k, "<li>Nothing downloaded yet."); k = strlen(html); }
    ksprintf(html + k, "</ul><h2>Folder %s</h2><ul>", dir);
    k = strlen(html);
    int n = fs_list(dir, it, 64), shown = 0;
    for (int i = 0; i < n && k < 11000; i++) {
        if (it[i].is_dir) { ksprintf(html + k, "<li>%s/ (folder)", it[i].name); k = strlen(html); shown++; continue; }
        ksprintf(html + k, "<li><a href=\"file://%s/%s\">%s</a> - %d KB", dir, it[i].name, it[i].name, (int)((it[i].size + 1023) / 1024));
        k = strlen(html);
        shown++;
    }
    if (!shown) { ksprintf(html + k, "<li>The folder is empty."); k = strlen(html); }
    ksprintf(html + k, "</ul><p>Click a file to open it: a picture - in Viewer, a sound (WAV) - in Player, "
                       "a page (HTML) - here, a PDF - in Reader, text - in Notepad.</p>");
    k = strlen(html);
    reset_text();
    render_html(html, k);
}

/* file:// не страница: открыть подходящей программой. 1 — открыли */
static int gopen_local(const char *u)
{
    const char *p = u + 7;
    if (rd_ends(p, ".html") || rd_ends(p, ".htm") || rd_ends(p, ".txt")) return 0;   /* это покажет браузер */
    u32 sz;
    if (fs_stat(p, &sz) != 1) { notify("No such file"); return 1; }
    if (rd_ends(p, ".wav") || rd_ends(p, ".mp3")) { if (wav_open(p)) wav_play(); desk_open(APP_PLAYER); return 1; }
    if (rd_ends(p, ".pdf")) { pdf_open(p); return 1; }
    if (rd_ends(p, ".png") || rd_ends(p, ".jpg") || rd_ends(p, ".jpeg") || rd_ends(p, ".gif") || rd_ends(p, ".bmp") ||
        rd_ends(p, ".webp") || rd_ends(p, ".svg") || rd_ends(p, ".pic") || rd_ends(p, ".avi")) { viewer_open(p); return 1; }
    if (rd_ends(p, ".bas") || rd_ends(p, ".c") || rd_ends(p, ".md") || rd_ends(p, ".css") || rd_ends(p, ".js") || rd_ends(p, ".csv")) { notepad_open(p); return 1; }
    notify("Open this file from Files");
    return 1;
}

/* ---------------- режим чтения ---------------- */
#undef RD_BUF                                       /* в runix.h — текст Читалки, здесь — своя память */
#define RD_BUF ((char *)0x5E00000)                  /* 94..96 МБ */
#define RD_MAX 0x1F0000

static void rd_put(const char *s, int l) { if (l > 0 && rdr_n + l <= RD_MAX) { memcpy(rd_buf + rdr_n, s, l); rdr_n += l; } }
static void rd_s(const char *s) { rd_put(s, strlen(s)); }
static void rd_attr(const char *nm, const char *v)
{
    rd_s(" "); rd_s(nm); rd_s("=\"");
    for (; *v; v++) { if (*v == '"') rd_s("&quot;"); else if (*v == '<') rd_s("&lt;"); else rd_put(v, 1); }
    rd_s("\"");
}

static int name_has(int id, const char *w)
{
    if (!id) return 0;
    const char *s = ipool + itab[id].off;
    int l = itab[id].len, wl = strlen(w);
    for (int i = 0; i + wl <= l; i++) {
        int k = 0;
        while (k < wl && lower(s[i + k]) == w[k]) k++;
        if (k == wl) return 1;
    }
    return 0;
}
static const char *const rd_bad[] = { "nav", "menu", "share", "social", "comment", "related", "sidebar", "footer", "advert",
    "promo", "banner", "cookie", "newsletter", "subscribe", "breadcrumb", "editsection", "navbox", "noprint", "toolbar",
    "popup", "modal", "skip", "masthead", "widget", "sponsor", "catlinks", "printfooter", 0 };
/* мусор: меню, реклама, комментарии, спрятанное */
static int rd_junk(int n)
{
    struct node *nd = &rnd[n];
    for (int i = 0; rd_bad[i]; i++) {
        if (name_has(nd->id, rd_bad[i])) return 1;
        for (int k = 0; k < 5; k++) if (name_has(nd->cls[k], rd_bad[i])) return 1;
    }
    if (node_has_attr(n, "hidden", 6)) return 1;
    char a[80];
    node_attr(n, "aria-hidden", a, sizeof(a));
    if (starts_ci(a, "true")) return 1;
    node_attr(n, "style", a, sizeof(a));
    for (int q = 0; a[q]; q++) if (starts_ci(a + q, "display:none") || starts_ci(a + q, "display: none")) return 1;
    return 0;
}
static int rd_skip_tag(int t)
{
    return t == T_SCRIPT || t == T_STYLE || t == T_NAV || t == T_ASIDE || t == T_FOOTER || t == T_FORM || t == T_BUTTON ||
           t == T_INPUT || t == T_SELECT || t == T_TEXTAREA || t == T_SVG || t == T_IFRAME || t == T_HEAD || t == T_TEMPLATE ||
           t == T_DIALOG || t == T_MENU || t == T_OBJECT || t == T_EMBED || t == T_VIDEO || t == T_CANVAS ||
           t == T_MAP || t == T_TITLE || t == T_LABEL || t == T_OPTION || t == T_NOFRAMES || t == T_SOURCE;
}
static int rd_keep(int t)
{
    return t == T_P || (t >= T_H1 && t <= T_H6) || t == T_UL || t == T_OL || t == T_LI || t == T_BLOCKQUOTE || t == T_PRE ||
           t == T_CODE || t == T_A || t == T_IMG || t == T_B || t == T_STRONG || t == T_I || t == T_EM || t == T_TABLE ||
           t == T_TR || t == T_TD || t == T_TH || t == T_THEAD || t == T_TBODY || t == T_TFOOT || t == T_CAPTION || t == T_BR ||
           t == T_FIGURE || t == T_FIGCAPTION || t == T_DL || t == T_DT || t == T_DD || t == T_HR || t == T_SUP || t == T_SUB ||
           t == T_U || t == T_S || t == T_DEL || t == T_INS || t == T_KBD || t == T_SAMP || t == T_TT || t == T_Q || t == T_CITE ||
           t == T_SMALL || t == T_MARK || t == T_ABBR || t == T_VAR || t == T_DFN || t == T_TIME;
}
static int rd_block(int t)
{
    return t == T_DIV || t == T_SECTION || t == T_ARTICLE || t == T_MAIN || t == T_HEADER || t == T_CENTER || t == T_FIELDSET ||
           t == T_DETAILS || t == T_SUMMARY || t == T_ADDRESS || t == T_HGROUP || t == T_LEGEND;
}

/* перевод (клавиша L): tr_mode 2 — собрать текстовые узлы, 1 — писать переводы вместо текста */
static int tr_mode, tr_n, tr_by_mm;               /* tr_by_mm — переводил запасной MyMemory */
static int *tr_map;                                         /* узел -> смещение перевода в TR_POOL + 1 (0 — как было) */
#define TR_LIST  ((int *)0xD70000)                         /* текстовые узлы по порядку (до 16000) */
#define TR_POOL  ((char *)0xC00000)                        /* переводы подряд (до 1 МБ) */
#define TR_RESP  ((u8 *)0xD00000)                          /* ответ переводчика */
#define TR_POST  ((char *)0xD80000)                        /* запрос: q=... */
static void tr_text(int k)
{
    if (tr_mode == 2) { if (tr_n < 16000) TR_LIST[tr_n++] = k; rd_put(rsrc + rnd[k].off, rnd[k].len); return; }
    if (tr_mode == 1 && tr_map[k]) {
        for (const char *q = TR_POOL + tr_map[k] - 1; *q; q++) {
            if (*q == '<') rd_s("&lt;"); else if (*q == '&') rd_s("&amp;"); else rd_put(q, 1);
        }
        return;
    }
    rd_put(rsrc + rnd[k].off, rnd[k].len);
}

static void rd_walk(int n, int depth);
static void rd_elem(int k, int depth)
{
    int t = rnd[k].tag;
    char a[400];
    if (t == T_AUDIO) { media_src(k, a, sizeof(a)); if (a[0]) { rd_s("<p><audio controls"); rd_attr("src", a); rd_s("></audio></p>"); } return; }
    if (rd_keep(t)) {
        if (t == T_IMG) {
            node_attr(k, "src", a, sizeof(a));
            if (!a[0] || !memcmp(a, "data:", 5)) node_attr(k, "data-src", a, sizeof(a));
            if (!a[0]) node_attr(k, "data-lazy-src", a, sizeof(a));
            if (!a[0]) node_attr(k, "data-original", a, sizeof(a));
            if (!a[0] || !memcmp(a, "data:", 5)) return;           /* пустышка-заглушка */
        }
        rd_s("<"); rd_s(tag_name(t));
        if (t == T_IMG) {
            rd_attr("src", a);
            node_attr(k, "alt", a, sizeof(a)); if (a[0]) rd_attr("alt", a);
            node_attr(k, "width", a, sizeof(a)); if (a[0]) rd_attr("width", a);
        }
        if (t == T_A) { node_attr(k, "href", a, sizeof(a)); if (a[0] && !starts_ci(a, "javascript:")) rd_attr("href", a); }
        if (t == T_TD || t == T_TH) { node_attr(k, "colspan", a, sizeof(a)); if (a[0]) rd_attr("colspan", a); }
        if (t == T_OL) { node_attr(k, "start", a, sizeof(a)); if (a[0]) rd_attr("start", a); }
        rd_s(">");
        if (!is_void(t)) { rd_walk(k, depth + 1); rd_s("</"); rd_s(tag_name(t)); rd_s(">"); }
    } else if (rd_block(t)) { rd_s("<div>"); rd_walk(k, depth + 1); rd_s("</div>"); }
    else rd_walk(k, depth + 1);
}
static void rd_walk(int n, int depth)
{
    for (int k = rnd[n].first; k; k = rnd[k].next) {
        struct node *nd = &rnd[k];
        if (nd->flags & F_TEXT) { if (nd->flags & F_WSB) rd_s(" "); tr_text(k); continue; }
        if (depth > 60 || rd_skip_tag(nd->tag) || rd_junk(k)) continue;
        if (nd->flags & F_WSB) rd_s(" ");
        rd_elem(k, depth);
        if (nd->flags & F_WSA) rd_s(" ");
    }
}

/* сколько букв в тексте узла (и запятых — признак настоящих фраз) */
static int rd_text(int n, int *commas, int depth)
{
    int c = 0;
    for (int k = rnd[n].first; k; k = rnd[k].next) {
        if (rnd[k].flags & F_TEXT) {
            const char *s = rsrc + rnd[k].off;
            for (u32 i = 0; i < rnd[k].len; i++) { if ((u8)s[i] > ' ') c++; if (s[i] == ',') (*commas)++; }
        } else if (depth < 40) c += rd_text(k, commas, depth + 1);
    }
    return c;
}

static int rd_inside(int n, int top) { for (int a = n; a; a = rnd[a].parent) if (a == top) return 1; return 0; }

#define RD_CSS \
    "body{background:#ffffe5;color:#262626;margin:0}" \
    ".rd{max-width:680px;margin:0 auto;padding:18px 24px 40px 24px;font-size:18px;line-height:1.6}" \
    ".rd img{max-width:100%;display:block;margin:12px auto}" \
    ".rd a{color:#1b5e9e;text-decoration:none}" \
    ".rd pre{background:#e5e5cc;padding:10px;white-space:pre-wrap;font-size:14px;line-height:1.4}" \
    ".rd code{background:#e5e5cc}" \
    ".rd h1{font-size:30px;line-height:1.25;margin:10px 0 18px 0}.rd h2{font-size:24px}.rd h3{font-size:20px}" \
    ".rd table{border-collapse:collapse;margin:10px 0}.rd td,.rd th{border:1px solid #cccc99;padding:3px 6px;font-size:15px}" \
    ".rd blockquote{border-left:4px solid #cccc99;margin:12px 0;padding-left:14px;color:#555}" \
    ".rd figcaption{font-size:14px;color:#66664c;text-align:center}" \
    ".rd-src{color:#7f7f66;font-size:13px;border-bottom:1px solid #cccc99;padding-bottom:6px}"

static void rd_write(int best, int translate);
static int tr_translate(void);
static int reader_build(int translate)
{
    if (!himem_ok()) { notify("Reader mode needs 96 MB of memory"); return 0; }
    if (rsrc != (const char *)page || rn_n < 2) { notify("No article on this page"); return 0; }
    int *sc = (int *)(RD_BUF + RD_MAX);                     /* очки узлов: 32 КБ сразу за статьёй (94..96 МБ) */
    memset(sc, 0, sizeof(int) * rn_n);
    for (int n = 1; n < rn_n; n++) {                        /* каждый абзац даёт очки своему родителю (и деду — половину) */
        int t = rnd[n].tag;
        if (rnd[n].flags & F_TEXT || (t != T_P && t != T_PRE && t != T_BLOCKQUOTE)) continue;
        int commas = 0, l = rd_text(n, &commas, 0);
        if (l < 25) continue;
        int s = 1 + (commas > 10 ? 10 : commas) + (l / 100 > 3 ? 3 : l / 100);
        int p = rnd[n].parent;
        sc[p] += s * 2;
        if (rnd[p].parent) sc[rnd[p].parent] += s;
    }
    int best = 0, bs = 0;
    for (int n = 1; n < rn_n; n++) {
        if (!sc[n]) continue;
        int v = sc[n];
        if (rd_junk(n)) v /= 4;
        if (rnd[n].tag == T_ARTICLE || rnd[n].tag == T_MAIN) v += v / 4;
        if (v > bs) { bs = v; best = n; }
    }
    for (int up = 0; best && up < 3; up++) {                /* статья разбита на соседние разделы — взять их общего родителя */
        int p = rnd[best].parent, sib = 0;
        if (!p || p == rbody) break;
        for (int k = rnd[p].first; k; k = rnd[k].next) if (k != best && !(rnd[k].flags & F_TEXT) && !rd_junk(k)) sib += sc[k];
        if (sib * 2 < sc[best]) break;
        best = p;
    }
    if (bs < 8) {                                           /* мало абзацев: <article>, <main>, а то и вся страница */
        best = 0;
        for (int n = 1; n < rn_n && !best; n++) if (rnd[n].tag == T_ARTICLE) best = n;
        for (int n = 1; n < rn_n && !best; n++) if (rnd[n].tag == T_MAIN) best = n;
        if (!best) best = rbody;
    }
    if (!best) { notify("No article on this page"); return 0; }
    rd_buf = RD_BUF;
    if (translate) {                                        /* перевод: собрать текст, перевести, потом писать */
        tr_map = sc;
        tr_n = 0; tr_mode = 2;
        rd_write(best, 1);
        memset(tr_map, 0, sizeof(int) * rn_n);
        int ok = tr_translate();
        tr_mode = 1;
        if (!ok) { tr_mode = 0; return 0; }
    }
    rd_write(best, translate);
    tr_mode = 0;
    return rdr_n > 200;
}

static void rd_write(int best, int translate)
{
    rdr_n = 0;
    rd_s("<html><head>");
    {                                                       /* заголовок вкладки — как у страницы */
        const char *p = page;
        for (int i = 0; i + 7 < page_n && i < 60000; i++)
            if (p[i] == '<' && starts_ci(p + i + 1, "title")) {
                int a = i + 6;
                while (a < page_n && p[a] != '>') a++;
                int e = ++a;
                while (e < page_n && e - a < 300 && p[e] != '<') e++;
                rd_s("<title>"); rd_put(p + a, e - a); rd_s("</title>");
                break;
            }
    }
    rd_s("<style>" RD_CSS "</style></head><body><div class=\"rd\"><p class=\"rd-src\">");
    rd_s(host);
    rd_s(!translate ? " - reader mode. Press V to see the whole page.</p>" : tr_by_mm ? " - translated by MyMemory. Press L to see the original.</p>" : " - translated by Google Translate. Press L to see the original.</p>");
    for (int n = 1; n < rn_n; n++)                          /* заголовок статьи (если он вне неё) */
        if (rnd[n].tag == T_H1 && !(rnd[n].flags & F_TEXT)) { if (!rd_inside(n, best)) rd_elem(n, 0); break; }
    rd_walk(best, 0);
    rd_s("</div></body></html>");
}

static void gimages_again(void)                             /* новая раскладка: картинки — заново (из кэша, быстро) */
{
    if (fonts_pending) { fonts_pending = 0; if (fonts_load()) render_page(); }
    desk_redraw();
    desk_flush();
    if (img_seen) fetch_images(0);
}

static void greader_toggle_view(void);
static void greader_toggle(void)
{
    if (!greader) {
        if (!page_n || !memcmp(url, "about:", 6)) { notify("No article on this page"); return; }
        if (!reader_build(0)) return;
    }
    greader_toggle_view();
}
static void greader_toggle_view(void)
{
    greader = !greader;
    gui = 1;
    ghover = 0; rich_hover = 0;
    ghit_l = -1;
    memset(imgs, 0, sizeof(imgs));
    rich_dirty = 1;
    render_page();
    gtop = 0;
    gimages_again();
    gui = 0;
    gstatus[0] = 0;
    desk_redraw();
}

/* ---------------- перевод ----------------
   Текст статьи по кускам (до ~4 КБ) уходит в переводчик Google
   (translate.googleapis.com, без ключа), строки разделены "\n" —
   так перевод каждого кусочка текста возвращается на своё место. */
static int tr_put_ent(char *o, int n, int max, unsigned cp)  /* буква cp -> UTF-8 */
{
    if (n + 4 >= max) return n;
    if (cp < 0x80) o[n++] = cp;
    else if (cp < 0x800) { o[n++] = 0xC0 | cp >> 6; o[n++] = 0x80 | (cp & 63); }
    else { o[n++] = 0xE0 | cp >> 12; o[n++] = 0x80 | (cp >> 6 & 63); o[n++] = 0x80 | (cp & 63); }
    return n;
}
/* текст узла: &amp; и прочее -> буквы, пробелы и переводы строк -> один пробел */
static int tr_clean(int k, char *o, int max)
{
    const char *p = rsrc + rnd[k].off, *e = p + rnd[k].len;
    int n = 0, sp = 0, letters = 0;
    while (p < e && n < max - 5) {
        unsigned c = (u8)*p;
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') { sp = n > 0; p++; continue; }
        if (sp) { o[n++] = ' '; sp = 0; }
        if (c == '&') {
            const char *q = p + 1;
            unsigned cp = 0;
            if (*q == '#') { q++; int hx = *q == 'x' || *q == 'X'; if (hx) q++; while (q < e && *q != ';') { int d = hexd(*q); cp = hx ? cp * 16 + (d < 0 ? 0 : d) : cp * 10 + (*q - '0'); q++; } }
            else if (starts_ci(q, "amp;")) { cp = '&'; q += 3; } else if (starts_ci(q, "lt;")) { cp = '<'; q += 2; } else if (starts_ci(q, "gt;")) { cp = '>'; q += 2; }
            else if (starts_ci(q, "quot;")) { cp = '"'; q += 4; } else if (starts_ci(q, "nbsp;")) { cp = ' '; q += 4; } else if (starts_ci(q, "#39;")) { cp = '\''; q += 3; }
            if (cp && q < e && *q == ';' && cp < 0x10000) { n = tr_put_ent(o, n, max, cp); p = q + 1; continue; }
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0xC0) letters++;
        o[n++] = c; p++;
    }
    o[n] = 0;
    return letters >= 2 ? n : 0;                             /* без букв (числа, значки) — не переводим */
}
static int tr_url_put(char *o, int n, int max, const char *s, int l)   /* в запрос: %XX для всего, кроме букв и цифр */
{
    static const char hx[] = "0123456789ABCDEF";
    for (int i = 0; i < l && n < max - 4; i++) {
        u8 c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_') o[n++] = c;
        else if (c == ' ') o[n++] = '+';
        else { o[n++] = '%'; o[n++] = hx[c >> 4]; o[n++] = hx[c & 15]; }
    }
    o[n] = 0;
    return n;
}
/* ответ [[["перевод","оригинал",...],...],...]: все первые строки подряд -> out */
static int tr_parse(const u8 *d, int n, char *out, int max)
{
    int o = 0, i = 0;
    while (i < n && d[i] != '[') i++;
    i++;
    while (i < n && d[i] != '[') i++;
    i++;                                                      /* мы в списке кусков */
    while (i < n) {
        while (i < n && (d[i] == ' ' || d[i] == ',' || d[i] == '\n')) i++;
        if (i >= n || d[i] != '[') break;
        i++;
        if (d[i] == '"') {                                    /* перевод куска */
            i++;
            while (i < n && d[i] != '"') {
                if (d[i] == '\\' && i + 1 < n) {
                    i++;
                    char c = d[i];
                    if (c == 'n') { if (o < max - 1) out[o++] = '\n'; }
                    else if (c == 'u' && i + 4 < n) { unsigned cp = 0; for (int k = 1; k <= 4; k++) cp = cp * 16 + hexd(d[i + k]); o = tr_put_ent(out, o, max, cp); i += 4; }
                    else if (o < max - 1) out[o++] = c == 't' ? ' ' : c;
                    i++;
                    continue;
                }
                if (o < max - 1) out[o++] = d[i];
                i++;
            }
            i++;                                              /* закрывающая кавычка */
        }
        int depth = 1, q = 0;                                 /* до конца этого куска */
        while (i < n && depth) {
            if (q) { if (d[i] == '\\') i++; else if (d[i] == '"') q = 0; }
            else if (d[i] == '"') q = 1;
            else if (d[i] == '[') depth++;
            else if (d[i] == ']') depth--;
            i++;
        }
    }
    out[o] = 0;
    return o;
}
/* MyMemory: {"responseData":{"translatedText":"..."}} -> out */
static int tr_parse_mm(const u8 *d, int n, char *out, int max)
{
    int o = 0;
    for (int i = 0; i + 18 < n; i++) {
        if (memcmp(d + i, "\"translatedText\":\"", 18)) continue;
        i += 18;
        while (i < n && d[i] != '"') {
            if (d[i] == '\\' && i + 1 < n) {
                i++;
                char c = d[i];
                if (c == 'n') { if (o < max - 1) out[o++] = '\n'; }
                else if (c == 'u' && i + 4 < n) { unsigned cp = 0; for (int k = 1; k <= 4; k++) cp = cp * 16 + hexd(d[i + k]); o = tr_put_ent(out, o, max, cp); i += 4; }
                else if (o < max - 1) out[o++] = c;
                i++;
                continue;
            }
            if (o < max - 1) out[o++] = d[i];
            i++;
        }
        break;
    }
    out[o] = 0;
    return o;
}

static int tr_translate(void)
{
    static const char *codes[6] = { "en", "ru", "uk", "de", "fr", "es" };
    int lg = lang_cur();
    const char *tl = codes[lg >= 0 && lg < 6 ? lg : 0];
    int pool = 1, batches = 0, done = 0;
    char *seg = (char *)0xD90000, *tr = (char *)0xD92000;   /* кусок запроса и ответ — во временной памяти (до 0xD98000) */
    const int tr_max = 24000;
    u32 ip = dns_lookup("translate.googleapis.com");
    int mm = !ip, mm_chars = 0;                             /* mm — запасной переводчик MyMemory (5000 букв в день) */
    u32 ip2 = 0;
    int i = 0;
    while (i < tr_n && pool < 0xF0000) {
        int sn = 0, cnt = 0, start = i, lim = mm ? 380 : 4000;
        char *post = TR_POST;
        memcpy(post, "q=", 2);
        int pn = 2;
        int idx[400];
        while (i < tr_n && cnt < 400) {                     /* кусок запроса: строки до ~4 КБ */
            char one[2400];
            int l = tr_clean(TR_LIST[i], one, sizeof(one));
            if (l > lim) l = lim;
            if (l && sn + l + 1 > lim && cnt) break;
            if (l) { if (cnt) { seg[sn++] = '\n'; } memcpy(seg + sn, one, l); sn += l; idx[cnt++] = TR_LIST[i]; }
            i++;
        }
        if (!cnt) continue;
        pn = tr_url_put(post, pn, 60000, seg, sn);
        batches++;
        ksprintf(gstatus, "Translating... %d%%", i * 100 / (tr_n ? tr_n : 1));
        desk_redraw();
        desk_flush();
        int r, tn;
        if (!mm) {
            static char path2[80];
            ksprintf(path2, "/translate_a/single?client=gtx&sl=auto&tl=%s&dt=t", tl);
            http_post = post;
            r = http_fetch(ip, 443, "translate.googleapis.com", path2, TR_RESP, 0x60000, HTTP_TRUNC | HTTP_TLS);
            http_post = 0;
            if (r <= 0 || TR_RESP[0] != '[') { mm = 1; i = start; continue; }   /* Google не пускает ("Sorry...") — запасной */
            tn = tr_parse(TR_RESP, r, tr, tr_max);
        } else {
            if (mm_chars + sn > 5000) break;                  /* у бесплатного MyMemory — 5000 букв в день */
            if (!ip2) ip2 = dns_lookup("api.mymemory.translated.net");
            if (!ip2) break;
            static char path3[1400];
            int pl = 0;
            memcpy(path3, "/get?q=", 7); pl = 7;
            pl = tr_url_put(path3, pl, 1300, seg, sn);
            ksprintf(path3 + pl, "&langpair=Autodetect%%7C%s", tl);
            r = http_fetch(ip2, 443, "api.mymemory.translated.net", path3, TR_RESP, 0x10000, HTTP_TRUNC | HTTP_TLS);
            if (r <= 0) break;
            TR_RESP[r < 0x10000 ? r : 0xFFFF] = 0;
            int quota = 0;
            for (int q = 0; q + 20 < r; q++) if (!memcmp(TR_RESP + q, "\"quotaFinished\":true", 20)) quota = 1;
            if (quota) { notify("The free translator's daily limit is over"); break; }
            tn = tr_parse_mm(TR_RESP, r, tr, tr_max);
            mm_chars += sn;
        }
        int a = 0;
        for (int c = 0; c < cnt; c++) {                       /* строки перевода — по своим узлам */
            int b = a;
            while (b < tn && tr[b] != '\n') b++;
            if (a >= tn) break;
            int l = b - a;
            while (l > 0 && tr[a] == ' ') { a++; l--; }
            if (pool + l + 2 >= 0xF0000) break;
            memcpy(TR_POOL + pool, tr + a, l);
            TR_POOL[pool + l] = 0;
            tr_map[idx[c]] = pool + 1;
            pool += l + 1;
            a = b + 1;
            done++;
        }
        if (batches >= 40) break;                             /* длинная статья: переводим первые ~160 КБ */
    }
    gstatus[0] = 0;
    tr_by_mm = mm;
    if (!done) notify("The translator did not answer");
    else if (mm && i < tr_n) notify("Translated the beginning (free limit: 5000 letters a day)");
    return done > 0;
}

static void gtranslate_toggle(void)
{
    if (!greader) {
        if (!page_n || !memcmp(url, "about:", 6)) { notify("No article on this page"); return; }
        gui = 1;
        int ok = reader_build(1);
        gui = 0;
        if (!ok) { gstatus[0] = 0; desk_redraw(); return; }
    }
    greader_toggle_view();
}

/* ---------------- сохранить страницу целиком ---------------- */
#define SV_OUT    (DL_BIG)                          /* готовая страница: до 1 МБ */
#define SV_CSS    (DL_BIG + 0x100000)               /* переписанный CSS: до 1 МБ */
#define SV_TMP    (DL_BIG + 0x200000)               /* скачанный файл: до 12 МБ */
#define SV_TMPMAX 0xC00000
static int sv_n, sv_cn, sv_files, sv_fail;
static char sv_dir[FS_PATH_MAX + 40];               /* .../Downloads/имя_files */
static char sv_rel[40];                             /* имя_files/ — путь из страницы к папке */
static struct { u32 h; char nm[12]; } sv_map[96];
static int sv_nmap;

static u32 sv_hash(const char *s) { u32 h = 2166136261u; while (*s) h = (h ^ (u8)*s++) * 16777619u; return h; }
static void sv_out(const char *s, int l) { if (l > 0 && sv_n + l < 0x100000) { memcpy(SV_OUT + sv_n, s, l); sv_n += l; } }
static void sv_cout(const char *s, int l) { if (l > 0 && sv_cn + l < 0x100000) { memcpy(SV_CSS + sv_cn, s, l); sv_cn += l; } }
static void sv_outs(const char *s) { sv_out(s, strlen(s)); }

static void sv_deamp(const char *in, char *out, int max)        /* &amp; -> & */
{
    int n = 0;
    for (const char *q = in; *q && n < max - 1; q++) { if (*q == '&' && starts_ci(q, "&amp;")) { out[n++] = '&'; q += 4; } else out[n++] = *q; }
    out[n] = 0;
}

/* скачать адрес full и положить в папку; имя файла в папке (или 0) */
static const char *sv_fetch(const char *full)
{
    u32 h = sv_hash(full);
    for (int i = 0; i < sv_nmap; i++) if (sv_map[i].h == h) return sv_map[i].nm[0] ? sv_map[i].nm : 0;
    if (sv_nmap >= 96) return 0;
    int k = sv_nmap++;
    sv_map[k].h = h; sv_map[k].nm[0] = 0;
    ksprintf(gstatus, "Saving the page: file %d ...", k + 1);
    desk_redraw();
    desk_flush();
    int n = fetch_abs(full, SV_TMP, SV_TMPMAX);
    if (n <= 0) { sv_fail++; return 0; }
    const u8 *d = SV_TMP;
    const char *ext = 0;
    char kind = 'i';
    if (n > 4 && d[0] == 0x89 && d[1] == 'P') ext = "png";
    else if (n > 3 && d[0] == 0xFF && d[1] == 0xD8) ext = "jpg";
    else if (n > 4 && !memcmp(d, "GIF8", 4)) ext = "gif";
    else if (n > 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) ext = "webp";
    else if (n > 4 && !memcmp(d, "wOF2", 4)) { ext = "woff2"; kind = 'f'; }
    else if (n > 4 && !memcmp(d, "wOFF", 4)) { ext = "woff"; kind = 'f'; }
    else if (n > 4 && ((d[0] == 0 && d[1] == 1 && d[2] == 0 && d[3] == 0) || !memcmp(d, "OTTO", 4) || !memcmp(d, "true", 4))) { ext = "ttf"; kind = 'f'; }
    else if (n > 4 && picture_sniff(d, n)) ext = "svg";
    else ext = "bin";
    char nm[12], p[FS_PATH_MAX + 56];
    ksprintf(nm, "%c%d.%s", kind, k, ext);
    ksprintf(p, "%s/%s", sv_dir, nm);
    if (!fs_write_file(p, SV_TMP, n)) { sv_fail++; return 0; }
    sv_files++;
    memcpy(sv_map[k].nm, nm, 12);
    return sv_map[k].nm;
}

/* CSS: адреса url(...) -> скачанные файлы. base — адрес самого CSS, pre — путь к папке ("" — CSS лежит в ней) */
static void sv_css(const char *s, int len, const char *base, const char *pre, void (*out)(const char *, int))
{
    static char raw[700], full[760];
    int i = 0, from = 0;
    while (i + 4 < len) {
        if ((s[i] == 'u' || s[i] == 'U') && starts_ci(s + i, "url(")) {
            int a = i + 4, e = a;
            while (e < len && s[e] != ')') e++;
            if (e >= len) break;
            int qa = a, qe = e;
            while (qa < qe && (s[qa] == ' ' || s[qa] == '"' || s[qa] == '\'')) qa++;
            while (qe > qa && (s[qe - 1] == ' ' || s[qe - 1] == '"' || s[qe - 1] == '\'')) qe--;
            if (qe > qa && qe - qa < 690 && !starts_ci(s + qa, "data:") && s[qa] != '#') {
                memcpy(raw, s + qa, qe - qa); raw[qe - qa] = 0;
                url_join(base, raw, full, sizeof(full));
                const char *nm = sv_fetch(full);
                out(s + from, i - from);
                out("url(\"", 5);
                if (nm) { out(pre, strlen(pre)); out(nm, strlen(nm)); } else out(full, strlen(full));
                out("\")", 2);
                from = i = e + 1;
                continue;
            }
        }
        i++;
    }
    out(s + from, len - from);
}

/* тег s[i..end] (end — '>'): переписать без атрибутов из drop, вставив add сразу после имени */
static void sv_tag(const char *s, int i, int end, const char *const *drop, const char *add)
{
    int p = i + 1;
    while (p < end && (u8)s[p] > ' ' && s[p] != '/') p++;
    sv_out(s + i, p - i);
    if (add) sv_outs(add);
    while (p < end) {
        int a = p;
        while (p < end && (u8)s[p] <= ' ') p++;
        int ns = p;
        while (p < end && (u8)s[p] > ' ' && s[p] != '=') p++;
        int ne = p, q = p;
        while (q < end && (u8)s[q] <= ' ') q++;
        if (q < end && s[q] == '=') {
            q++;
            while (q < end && (u8)s[q] <= ' ') q++;
            if (q < end && (s[q] == '"' || s[q] == '\'')) { char c = s[q++]; while (q < end && s[q] != c) q++; if (q < end) q++; }
            else while (q < end && (u8)s[q] > ' ') q++;
            p = q;
        }
        int skip = 0;
        for (int d = 0; drop && drop[d]; d++) {
            int dl = strlen(drop[d]);
            if (ne - ns == dl) { int k = 0; while (k < dl && lower(s[ns + k]) == drop[d][k]) k++; if (k == dl) skip = 1; }
        }
        if (!skip) sv_out(s + a, p - a);
        if (p == a) p++;
    }
    sv_out(">", 1);
}

static void gsave_full(void)
{
    char dir[FS_PATH_MAX], name[32], base[20], out[FS_PATH_MAX + 40], msg[100];
    if (!page_n || !memcmp(url, "about:", 6) || !rsrc) { notify("Nothing to save"); return; }
    name_from_path(name);
    int bn = 0;
    for (int i = 0; name[i] && name[i] != '.' && bn < 14; i++) {
        char c = name[i];
        base[bn++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ? c : '_';
    }
    if (!bn) { memcpy(base, "page", 4); bn = 4; }
    if (bn == 5 && !memcmp(base, "index", 5) && host[0]) {          /* index.html — лучше назвать по сайту */
        bn = 0;
        for (int i = 0; host[i] && bn < 14; i++) base[bn++] = host[i] == '.' ? '_' : host[i];
    }
    base[bn] = 0;
    if (greader && bn < 12) { memcpy(base + bn, "_rd", 4); bn += 3; }
    user_dir(dir, "Downloads");
    u32 sz;
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    ksprintf(sv_rel, "%s_files/", base);
    ksprintf(sv_dir, "%s/%s_files", dir, base);
    if (fs_stat(sv_dir, &sz) != 2) fs_mkdir(sv_dir);
    sv_n = sv_nmap = sv_files = sv_fail = 0;
    gui = 1;
    const char *s = rsrc;
    int len = rsrc_len, from = 0, ncss = 0;
    static char a[700], full[760], add[200];
    static const char *const drop_img[] = { "src", "srcset", "data-src", "data-srcset", "data-lazy-src", "data-original", "loading", "sizes", 0 };
    static const char *const drop_href[] = { "href", 0 };
    static const char *const drop_srcset[] = { "srcset", "src", 0 };
    for (int i = 0; i < len; ) {
        if (s[i] != '<') { i++; continue; }
        if (starts_ci(s + i, "<!--")) { int e = i + 4; while (e + 2 < len && !(s[e] == '-' && s[e + 1] == '-' && s[e + 2] == '>')) e++; i = e + 3; continue; }
        int ns = i + 1, n = 0;
        char nm[12];
        while (n < 11 && ((s[ns + n] >= 'a' && s[ns + n] <= 'z') || (s[ns + n] >= 'A' && s[ns + n] <= 'Z') || (s[ns + n] >= '0' && s[ns + n] <= '9'))) { nm[n] = lower(s[ns + n]); n++; }
        nm[n] = 0;
        if (!n) { i++; continue; }
        int end = tag_end(s, i, len);
        if (end >= len) break;
        const char *tg = s + ns;
        int tl = end - ns;
        if (!strcmp(nm, "script") || !strcmp(nm, "style")) {          /* программу — выбросить; стиль — переписать адреса */
            int e = end + 1;
            while (e + 8 < len && !(s[e] == '<' && s[e + 1] == '/' && starts_ci(s + e + 2, nm))) e++;
            int ce = tag_end(s, e, len);
            sv_out(s + from, i - from);
            if (nm[1] == 't') { sv_out(s + i, end + 1 - i); sv_css(s + end + 1, e - end - 1, url, sv_rel, sv_out); sv_outs("</style>"); }
            from = i = ce + 1;
            continue;
        }
        if (!strcmp(nm, "base")) { sv_out(s + from, i - from); from = i = end + 1; continue; }
        if (!strcmp(nm, "link")) {
            char rel[60];
            attr_value(tg, tl, "rel", rel, sizeof(rel));
            int sheet = 0, junk = 0;
            for (int q = 0; rel[q]; q++) { if (starts_ci(rel + q, "stylesheet")) sheet = 1; if (starts_ci(rel + q, "preload") || starts_ci(rel + q, "prefetch") || starts_ci(rel + q, "modulepreload") || starts_ci(rel + q, "dns-prefetch") || starts_ci(rel + q, "preconnect")) junk = 1; }
            if (sheet) {
                attr_value(tg, tl, "href", a, sizeof(a));
                int cn = a[0] ? fetch_css(a) : -1;                     /* в WEB_IMG_FILE; полный адрес — в css_base */
                sv_out(s + from, i - from);
                if (cn > 0) {
                    static char cb[760];
                    ksprintf(cb, "%s", css_base);
                    sv_cn = 0;
                    sv_css((const char *)WEB_IMG_FILE, cn, cb, "", sv_cout);
                    char cp[FS_PATH_MAX + 56];
                    ksprintf(cp, "%s/s%d.css", sv_dir, ncss);
                    if (fs_write_file(cp, SV_CSS, sv_cn)) {
                        sv_files++;
                        ksprintf(add, "<link rel=\"stylesheet\" href=\"%ss%d.css\">", sv_rel, ncss);
                        sv_outs(add);
                    } else sv_fail++;
                    ncss++;
                } else sv_fail++;
                from = i = end + 1;
                continue;
            }
            if (junk) { sv_out(s + from, i - from); from = i = end + 1; continue; }
            i = end + 1;
            continue;
        }
        if (!strcmp(nm, "img") || (!strcmp(nm, "input") && (attr_value(tg, tl, "type", a, sizeof(a)), starts_ci(a, "image")))) {
            attr_value(tg, tl, "src", a, sizeof(a));
            if (!a[0] || !memcmp(a, "data:", 5)) attr_value(tg, tl, "data-src", a, sizeof(a));
            if (!a[0]) attr_value(tg, tl, "data-lazy-src", a, sizeof(a));
            if (!a[0]) attr_value(tg, tl, "data-original", a, sizeof(a));
            if (a[0] && memcmp(a, "data:", 5)) {
                static char clean[700];
                sv_deamp(a, clean, sizeof(clean));
                url_join(url, clean, full, sizeof(full));
                const char *f = sv_fetch(full);
                sv_out(s + from, i - from);
                if (f) ksprintf(add, " src=\"%s%s\"", sv_rel, f);
                else { add[0] = 0; if (strlen(full) < 190) ksprintf(add, " src=\"%s\"", full); }
                sv_tag(s, i, end, drop_img, add);
                from = i = end + 1;
                continue;
            }
        }
        if (!strcmp(nm, "source")) { sv_out(s + from, i - from); sv_tag(s, i, end, drop_srcset, 0); from = i = end + 1; continue; }
        if (!strcmp(nm, "a") || !strcmp(nm, "area")) {               /* ссылки — полные: из сохранённой страницы ведут в интернет */
            attr_value(tg, tl, "href", a, sizeof(a));
            if (a[0] && a[0] != '#' && !starts_ci(a, "javascript:") && !starts_ci(a, "mailto:") && !starts_ci(a, "http")) {
                url_join(url, a, full, sizeof(full));
                if (strlen(full) < 190) {
                    sv_out(s + from, i - from);
                    ksprintf(add, " href=\"%s\"", full);
                    sv_tag(s, i, end, drop_href, add);
                    from = i = end + 1;
                    continue;
                }
            }
        }
        i = end + 1;
    }
    sv_out(s + from, len - from);
    ksprintf(out, "%s/%s.html", dir, base);
    gui = 0;
    gstatus[0] = 0;
    if (fs_write_file(out, SV_OUT, sv_n)) {
        dl_note(out, sv_n);
        if (sv_fail) ksprintf(msg, "Saved %s.html + %d files (%d could not)", base, sv_files, sv_fail);
        else ksprintf(msg, "Saved %s.html + %d files", base, sv_files);
        notify(msg);
    } else { ksprintf(msg, "Can not save: %s", fs_error()); notify(msg); }
    desk_redraw();
}
