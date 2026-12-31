/* ============================================================
   webcss.inc — первая часть "богатого" движка страниц (web.c его подключает).

   Что здесь: страница HTML -> дерево узлов, и CSS: правила из <style>,
   из внешних файлов <link rel=stylesheet> и из style="...".

   Как устроена страница на экране (см. weblay.inc и webdraw.inc):
     1. HTML разобран в дерево (узлы rnd[]).
     2. Для каждого узла считаем стиль: сначала встроенная "таблица
        браузера" (UA_CSS), потом правила сайта по силе селектора
        (id сильнее класса, класс сильнее тега), потом style="".
     3. Раскладываем блоки, строки текста, таблицы и flex-контейнеры
        в плоский список предметов (ritems[]): плашка с цветом и
        рамкой, слово, картинка.
     4. Рисуем предметы, которые попадают в окно.
   Размеры CSS берём как есть (1 px CSS = 1 точка экрана): буква шрифта
   8x16 — это обычный текст 16 px.
   ============================================================ */

#define RN_BIG   20000                  /* узлов дерева (с верхней памятью); (4.1) 8000 -> 20000: YouTube */
#define RR_BIG   5000                   /* правил CSS (селектор из списка "a, b" — два правила) */
#define RC_BIG   8000                   /* частей селекторов */
#define RD_BIG   16000                  /* объявлений "свойство: значение" */
#define IN_MAX   2400                   /* разных имён (классы, id) */
#define IPOOL    (48 * 1024)

/* ---------- имена тегов ---------- */
#define TAGS(X) X(NONE,"") X(UNK,"?") X(HTML,"html") X(BODY,"body") X(HEAD,"head") X(DIV,"div") X(SPAN,"span") X(P,"p") \
    X(A,"a") X(IMG,"img") X(BR,"br") X(HR,"hr") X(UL,"ul") X(OL,"ol") X(LI,"li") X(DL,"dl") X(DT,"dt") X(DD,"dd") \
    X(H1,"h1") X(H2,"h2") X(H3,"h3") X(H4,"h4") X(H5,"h5") X(H6,"h6") X(TABLE,"table") X(TR,"tr") X(TD,"td") X(TH,"th") \
    X(THEAD,"thead") X(TBODY,"tbody") X(TFOOT,"tfoot") X(CAPTION,"caption") X(COL,"col") X(COLGROUP,"colgroup") \
    X(FORM,"form") X(INPUT,"input") X(BUTTON,"button") X(SELECT,"select") X(OPTION,"option") X(OPTGROUP,"optgroup") \
    X(TEXTAREA,"textarea") X(LABEL,"label") X(PRE,"pre") X(B,"b") X(STRONG,"strong") X(I,"i") X(EM,"em") X(U,"u") \
    X(CODE,"code") X(FONT,"font") X(CENTER,"center") X(SCRIPT,"script") X(STYLE,"style") X(TITLE,"title") X(LINK,"link") \
    X(META,"meta") X(BASE,"base") X(NOSCRIPT,"noscript") X(SVG,"svg") X(BLOCKQUOTE,"blockquote") X(SMALL,"small") \
    X(BIG,"big") X(SUB,"sub") X(SUP,"sup") X(S,"s") X(STRIKE,"strike") X(DEL,"del") X(INS,"ins") X(MARK,"mark") \
    X(SECTION,"section") X(ARTICLE,"article") X(NAV,"nav") X(HEADER,"header") X(FOOTER,"footer") X(ASIDE,"aside") \
    X(MAIN,"main") X(FIGURE,"figure") X(FIGCAPTION,"figcaption") X(ADDRESS,"address") X(FIELDSET,"fieldset") \
    X(LEGEND,"legend") X(DETAILS,"details") X(SUMMARY,"summary") X(WBR,"wbr") X(SOURCE,"source") X(VIDEO,"video") \
    X(AUDIO,"audio") X(IFRAME,"iframe") X(OBJECT,"object") X(EMBED,"embed") X(CANVAS,"canvas") X(TEMPLATE,"template") \
    X(PICTURE,"picture") X(ABBR,"abbr") X(CITE,"cite") X(Q,"q") X(KBD,"kbd") X(SAMP,"samp") X(TT,"tt") X(VAR,"var") \
    X(DIALOG,"dialog") X(AREA,"area") X(MAP,"map") X(PARAM,"param") X(TRACK,"track") X(MENU,"menu") X(DIR,"dir") \
    X(HGROUP,"hgroup") X(DATALIST,"datalist") X(NOFRAMES,"noframes") X(DFN,"dfn") X(TIME,"time") X(BDI,"bdi") X(BDO,"bdo")
enum {
#define X(e, s) T_##e,
    TAGS(X)
#undef X
    T__COUNT
};
static const char *const tag_names[] = {
#define X(e, s) s,
    TAGS(X)
#undef X
};

static int tag_id(const char *s, int n)
{
    for (int i = 2; i < T__COUNT; i++)
        if ((int)strlen(tag_names[i]) == n && !memcmp(tag_names[i], s, n)) return i;
    return T_UNK;
}
/* (4.4) свои теги страницы (ytd-video-renderer, yt-icon...): номера T__COUNT..255 — для селекторов CSS.
   Ведут себя как неизвестный тег (строчный), но правила "ytd-app { ... }" к ним подходят */
#define CTAG_MAX (255 - T__COUNT)
#define CTAG_LEN 48
static char (*ctag_name)[CTAG_LEN];      /* в свободном хвосте больших таблиц (rich_mem_init); без верхней памяти — нет */
static int nctag, ctag_max;
static int tag_lookup(const char *s, int n, int add)     /* s — уже строчными */
{
    if (n <= 0) return T_UNK;
    if (n < 16) { int t = tag_id(s, n); if (t != T_UNK) return t; }
    if (n >= CTAG_LEN) return T_UNK;
    for (int i = 0; i < nctag; i++) if (!memcmp(ctag_name[i], s, n) && !ctag_name[i][n]) return T__COUNT + i;
    if (!add || nctag >= ctag_max) return T_UNK;
    memcpy(ctag_name[nctag], s, n); ctag_name[nctag][n] = 0;
    return T__COUNT + nctag++;
}
static const char *tag_name(int t) { return t >= T__COUNT ? (t - T__COUNT < nctag ? ctag_name[t - T__COUNT] : "x") : tag_names[t]; }
static int is_void(int t)
{
    return t == T_BR || t == T_HR || t == T_IMG || t == T_INPUT || t == T_META || t == T_LINK || t == T_BASE || t == T_COL ||
           t == T_WBR || t == T_SOURCE || t == T_AREA || t == T_PARAM || t == T_TRACK || t == T_EMBED;
}
static int is_inline_tag(int t)
{
    return t == T_A || t == T_SPAN || t == T_B || t == T_STRONG || t == T_I || t == T_EM || t == T_U || t == T_CODE || t == T_FONT ||
           t == T_SMALL || t == T_BIG || t == T_SUB || t == T_SUP || t == T_S || t == T_STRIKE || t == T_DEL || t == T_INS ||
           t == T_MARK || t == T_ABBR || t == T_CITE || t == T_Q || t == T_KBD || t == T_SAMP || t == T_TT || t == T_VAR ||
           t == T_LABEL || t == T_DFN || t == T_TIME || t == T_BDI || t == T_BDO || t == T_UNK || t >= T__COUNT;
}

/* ---------- словарь имён: класс/id -> число ---------- */
static char ipool[IPOOL];
static int ipool_n, in_n;
static struct { u16 off, next; u8 len; } itab[IN_MAX];
static u16 ihash[512];

static int intern(const char *s, int len)
{
    if (len <= 0 || len > 200) return 0;
    unsigned h = 5381;
    for (int i = 0; i < len; i++) h = h * 33 + (u8)s[i];
    for (int k = ihash[h & 511]; k; k = itab[k].next)
        if (itab[k].len == len && !memcmp(ipool + itab[k].off, s, len)) return k;
    if (in_n >= IN_MAX - 1 || ipool_n + len > IPOOL) return 0;
    int k = ++in_n;
    itab[k].off = ipool_n; itab[k].len = len; itab[k].next = ihash[h & 511];
    memcpy(ipool + ipool_n, s, len);
    ipool_n += len;
    ihash[h & 511] = k;
    return k;
}
static int rich_css_filter, rich_css_big, rich_rem = 16;                     /* (4.4) большие таблицы стилей: правила с классом/id, которых нет на странице, — пропускать */
static int intern_find(const char *s, int len)      /* (4.4) только найти: 0 — такого имени на странице нет */
{
    if (len <= 0 || len > 200) return 0;
    unsigned h = 5381;
    for (int i = 0; i < len; i++) h = h * 33 + (u8)s[i];
    for (int k = ihash[h & 511]; k; k = itab[k].next)
        if (itab[k].len == len && !memcmp(ipool + itab[k].off, s, len)) return k;
    return 0;
}
static int intern_lc(const char *s, int len)
{
    char b[64];
    if (len > 63) return 0;
    for (int i = 0; i < len; i++) b[i] = lower(s[i]);
    return rich_css_filter ? intern_find(b, len) : intern(b, len);   /* (4.4) фильтр: имя атрибута/значение — только если есть на странице */
}
static void attr_names_intern(const char *s, int n, int vals)     /* (4.4) имена атрибутов тега — в таблицу имён (для фильтра CSS) */
{
    int i = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '/')) i++;
        int a = i;
        while (i < n && s[i] != '=' && s[i] != ' ' && s[i] != '>' && s[i] != '/' && s[i] != '\t' && s[i] != '\n') i++;
        if (i > a && i - a < 40) { char b[40]; for (int k = a; k < i; k++) b[k - a] = lower(s[k]); intern(b, i - a); }
        else if (i == a) i++;
        if (i < n && s[i] == '=') {
            i++;
            char q = (i < n && (s[i] == '"' || s[i] == '\'')) ? s[i++] : 0;
            int va = i;
            while (i < n && (q ? s[i] != q : (s[i] != ' ' && s[i] != '>'))) i++;
            if (vals && i - va > 0 && i - va < 24) { char b[24]; for (int k = va; k < i; k++) b[k - va] = lower(s[k]); intern(b, i - va); }   /* короткие значения: [page-subtype=search] */
            if (q && i < n) i++;
        }
    }
}

/* ---------- дерево страницы ---------- */
#define F_TEXT 1                        /* узел — кусок текста */
#define F_WSB  2                        /* перед узлом был пробел/перевод строки */
#define F_WSA  4                        /* после последнего потомка был пробел */
#define F_RAW  8                        /* текст без & и тегов (простой текст) */
#define F_SHOW 16                       /* открыто щелчком (меню, collapse): как класс show/in/open; display:none — снимается */
#define F_CHECKED 32                    /* флажок отмечен (input checkbox) — для :checked */
#define F_OPEN 64                       /* <details> открыт */
struct node { u16 parent, first, next; u8 tag, flags; u16 cls[5], id; u32 off, len; u8 xdisp; };   /* xdisp: style.display из JavaScript (0 нет, 1 none, 2 block, 3 inline) */
static u16 show_ids[12];                /* классы "открытости": show, in, open, active... */
/* Большие таблицы: с верхней памятью — в 77..80 МБ (крупные), без неё — маленькие запасные здесь */
#ifndef RICH_TABLES
#define RICH_TABLES ((u8 *)0x4D00000)
#endif
#ifdef __x86_64__
#define RN_SMALL 1100                    /* (4.4) было 1200: модулю тесно */
#else
#define RN_SMALL 1000                    /* (4.4) 32 бита: модулю тесно (машины меньше 96 МБ) */
#endif
static struct node rnd_small[RN_SMALL];
static u16 rlast_small[RN_SMALL];
static struct node *rnd = rnd_small;
static u16 *rlast = rlast_small;
static int rn_max = RN_SMALL;
static int rn_n;
static const char *rsrc;                /* текст страницы, на который смотрят узлы */
static int rsrc_len;
static int rbody;                       /* узел <body> (0 — нет) */
static char rtitle[44];                 /* заголовок страницы (<title>) */
static struct { u32 off, len; } jsrc[8];  /* (с 3.0) встроенные <script> — для webjs.inc */
static int njsrc;

#define MAX_CSRC 40
static struct { u8 kind; u32 off, len; } csrc[MAX_CSRC];    /* kind 0 — <style>, 1 — <link> */
static int ncsrc;

/* где кончается тег: "<a href='>'>" — кавычки учитываем */
static int tag_end(const char *s, int i, int len)
{
    char q = 0;
    for (; i < len; i++) {
        char c = s[i];
        if (q) { if (c == q) q = 0; }
        else if (c == '"' || c == '\'') q = c;
        else if (c == '>') return i;
    }
    return len;
}

static int dom_add(int parent, int tag, int flags, u32 off, u32 len)
{
    if (rn_n >= rn_max) return 0;
    int k = rn_n++;
    struct node *nd = &rnd[k];
    memset(nd, 0, sizeof(*nd));
    nd->parent = parent; nd->tag = tag; nd->flags = flags; nd->off = off; nd->len = len;
    if (rlast[parent]) rnd[rlast[parent]].next = k; else rnd[parent].first = k;
    rlast[parent] = k;
    return k;
}

static void node_attr(int n, const char *name, char *out, int max)
{
    out[0] = 0;
    if (rnd[n].flags & F_TEXT) return;
    attr_value(rsrc + rnd[n].off, rnd[n].len, name, out, max);
}

/* тег, который закрывается сам при открытии другого (<p> перед <div>, <li> перед <li>...) */
static void auto_close(int tag, int *stack, int *sp)
{
    int from = -1;
    int block = tag == T_DIV || tag == T_UL || tag == T_OL || tag == T_TABLE || tag == T_FORM || tag == T_PRE || tag == T_P ||
                (tag >= T_H1 && tag <= T_H6) || tag == T_BLOCKQUOTE || tag == T_HR || tag == T_DL || tag == T_SECTION ||
                tag == T_ARTICLE || tag == T_NAV || tag == T_HEADER || tag == T_FOOTER || tag == T_ASIDE || tag == T_MAIN ||
                tag == T_FIGURE || tag == T_FIELDSET || tag == T_ADDRESS;
    if (block) {                                        /* закрыть открытый <p>, если между ними только обычные теги */
        for (int i = *sp - 1; i > 0; i--) {
            int t = rnd[stack[i]].tag;
            if (t == T_P) { from = i; break; }
            if (!is_inline_tag(t)) break;
        }
    } else if (tag == T_LI) {
        for (int i = *sp - 1; i > 0; i--) {
            int t = rnd[stack[i]].tag;
            if (t == T_LI) { from = i; break; }
            if (t == T_UL || t == T_OL || t == T_MENU || t == T_TABLE) break;
        }
    } else if (tag == T_DT || tag == T_DD) {
        for (int i = *sp - 1; i > 0; i--) {
            int t = rnd[stack[i]].tag;
            if (t == T_DT || t == T_DD) { from = i; break; }
            if (t == T_DL) break;
        }
    } else if (tag == T_TR || tag == T_TD || tag == T_TH || tag == T_THEAD || tag == T_TBODY || tag == T_TFOOT) {
        for (int i = *sp - 1; i > 0; i--) {
            int t = rnd[stack[i]].tag;
            int hit = 0;
            if (tag == T_TD || tag == T_TH) hit = t == T_TD || t == T_TH;
            else if (tag == T_TR) hit = t == T_TR || t == T_TD || t == T_TH;
            else hit = t == T_TR || t == T_TD || t == T_TH || t == T_THEAD || t == T_TBODY || t == T_TFOOT;
            if (hit) { from = i; if (tag == T_TR || tag >= T_THEAD) continue; break; }
            if (t == T_TABLE) break;
        }
    } else if (tag == T_OPTION || tag == T_OPTGROUP) {
        for (int i = *sp - 1; i > 0; i--) {
            int t = rnd[stack[i]].tag;
            if (t == T_OPTION) { from = i; break; }
            if (t == T_SELECT) break;
        }
    }
    if (from > 0) *sp = from;
}

/* атрибут без значения (<input checked>, <details open>) */
static int attr_has_word(const char *t, int len, const char *w)
{
    int wl = strlen(w);
    for (int i = 1; i + wl <= len; i++)
        if (t[i - 1] <= ' ' && starts_ci(t + i, w) && (i + wl == len || t[i + wl] <= ' ' || t[i + wl] == '=' || t[i + wl] == '/')) return 1;
    return 0;
}

/* (4.1) имя открытого неизвестного тега (a) совпадает с закрывающим (b, n букв)? Раньше </ytd-...> не закрывал ничего,
   и после первого скрытого такого элемента вся страница пряталась вместе с ним */
static int same_name(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) if (lower(a[i]) != lower(b[i])) return 0;
    char c = a[n];
    return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ':');
}
static void dom_parse(const char *s, int len, int plain)
{
    {
        static const char *const sh[12] = { "show", "in", "open", "is-open", "is-active", "active", "expanded", "visible", "toggled", "menu-open", "is-visible", "opened" };
        for (int i = 0; i < 12; i++) show_ids[i] = intern(sh[i], strlen(sh[i]));
    }
    int stack[256], sp = 1;                                 /* (4.1) 64 -> 256: у YouTube вложенность глубже */
    stack[0] = 0;
    rn_n = 1;
    memset(&rnd[0], 0, sizeof(rnd[0]));
    memset(rlast, 0, sizeof(rlast[0]) * rn_max);
    rnd[0].tag = T_HTML;
    rsrc = s; rsrc_len = len;
    rbody = 0; ncsrc = 0;
    rtitle[0] = 0;
    njsrc = 0;
    if (plain) {                                            /* простой текст: <pre> с одним куском текста */
        int pre = dom_add(0, T_PRE, 0, 0, 0);
        if (pre) dom_add(pre, T_NONE, F_TEXT | F_RAW, 0, len);
        return;
    }
    int ws_pending = 0;
    for (int i = 0; i < len && rn_n < rn_max - 2; ) {
        int top = stack[sp - 1];
        if (s[i] != '<' || !(lower(s[i + 1]) >= 'a' && lower(s[i + 1]) <= 'z') && s[i + 1] != '/' && s[i + 1] != '!' && s[i + 1] != '?') {
            int j = i + 1;                                  /* кусок текста до следующего тега */
            while (j < len && !(s[j] == '<' && ((lower(s[j + 1]) >= 'a' && lower(s[j + 1]) <= 'z') || s[j + 1] == '/' || s[j + 1] == '!' || s[j + 1] == '?'))) j++;
            int blank = 1;
            for (int q = i; q < j; q++) if (s[q] != ' ' && s[q] != '\n' && s[q] != '\r' && s[q] != '\t') { blank = 0; break; }
            if (blank) ws_pending = 1;
            else {
                int k = dom_add(top, T_NONE, F_TEXT | (ws_pending && i > 0 ? F_WSB : 0), i, j - i);
                (void)k;
                ws_pending = 0;
            }
            i = j;
            continue;
        }
        if (starts_ci(s + i, "<!--")) {
            i += 4;
            while (i < len && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++;
            i += 3;
            continue;
        }
        if (s[i + 1] == '!' || s[i + 1] == '?') { i = tag_end(s, i, len) + 1; continue; }
        int close = s[i + 1] == '/';
        int ns = i + 1 + close, n = 0;
        char nm[16];
        while (n < 15 && ((s[ns + n] >= 'a' && s[ns + n] <= 'z') || (s[ns + n] >= 'A' && s[ns + n] <= 'Z') || (s[ns + n] >= '0' && s[ns + n] <= '9'))) { nm[n] = lower(s[ns + n]); n++; }
        int fullname = n;                                   /* имя длиннее 15 букв — тег неизвестный */
        while (ns + fullname < len && ((s[ns + fullname] >= 'a' && s[ns + fullname] <= 'z') || (s[ns + fullname] >= 'A' && s[ns + fullname] <= 'Z') || (s[ns + fullname] >= '0' && s[ns + fullname] <= '9') || s[ns + fullname] == '-' || s[ns + fullname] == '_' || s[ns + fullname] == ':')) fullname++;
        int tag = fullname == n ? tag_id(nm, n) : T_UNK;
        if (tag == T_UNK && fullname > 0 && fullname < CTAG_LEN) {      /* (4.4) свой тег — свой номер */
            char fn[CTAG_LEN];
            for (int q = 0; q < fullname; q++) fn[q] = lower(s[ns + q]);
            tag = tag_lookup(fn, fullname, !close);
        }
        int end = tag_end(s, i, len);
        if (close) {
            for (int k = sp - 1; k > 0; k--)
                if (rnd[stack[k]].tag == tag && (tag != T_UNK || same_name(s + rnd[stack[k]].off, s + ns, fullname))) {   /* (4.1) и </ytd-app> */
                    if (ws_pending) rnd[stack[sp - 1]].flags |= F_WSA;
                    sp = k;
                    break;
                }
            ws_pending = 0;
            i = end + 1;
            continue;
        }
        i = end + 1;
        if (tag == T_SCRIPT || tag == T_STYLE || tag == T_TITLE || tag == T_TEXTAREA || tag == T_SVG ||
            tag == T_TEMPLATE || tag == T_IFRAME || tag == T_OBJECT) {   /* содержимое — как простой текст до закрывающего тега */
            int cs = i;
            while (i < len && !(s[i] == '<' && s[i + 1] == '/' && starts_ci(s + i + 2, tag_names[tag]))) i++;
            int ce = i;
            i = tag_end(s, i, len) + 1;
            if (tag == T_SCRIPT && njsrc < 8 && ce > cs) {
                char src[8];
                attr_value(s + ns, end - ns, "src", src, sizeof(src));
                if (!src[0]) { jsrc[njsrc].off = cs; jsrc[njsrc].len = ce - cs; njsrc++; }
            }
            if (tag == T_STYLE && ncsrc < MAX_CSRC) {
                char media[40];
                attr_value(s + ns, end - ns, "media", media, sizeof(media));
                int print = 0;
                for (int q = 0; media[q]; q++) if (starts_ci(media + q, "print")) print = 1;
                if (!print) { csrc[ncsrc].kind = 0; csrc[ncsrc].off = cs; csrc[ncsrc].len = ce - cs; ncsrc++; }
            } else if (tag == T_TITLE && !rtitle[0]) {
                char raw[80];
                int m = ce - cs < 79 ? ce - cs : 79;
                memcpy(raw, s + cs, m); raw[m] = 0;
                char cl[80]; int cn = 0, sp2 = 0;
                for (int q = 0; raw[q]; q++) { if (raw[q] == ' ' || raw[q] == '\n' || raw[q] == '\r' || raw[q] == '\t') { sp2 = 1; continue; } if (sp2 && cn) cl[cn++] = ' '; sp2 = 0; cl[cn++] = raw[q]; }
                cl[cn] = 0;
                utf8_to_codes(cl, rtitle, 40);
            } else if (tag == T_TEXTAREA) {
                auto_close(tag, stack, &sp);
                int k = dom_add(stack[sp - 1], T_TEXTAREA, 0, ns, end - ns);
                if (k && ce > cs) dom_add(k, T_NONE, F_TEXT, cs, ce - cs);
            } else if (tag == T_SVG || tag == T_IFRAME || tag == T_OBJECT) {
                dom_add(stack[sp - 1], tag, 0, ns, end - ns);
            }
            ws_pending = 0;
            continue;
        }
        if (tag == T_LINK && ncsrc < MAX_CSRC) {
            char rel[40], media[40];
            attr_value(s + ns, end - ns, "rel", rel, sizeof(rel));
            attr_value(s + ns, end - ns, "media", media, sizeof(media));
            int sheet = 0, print = 0;
            for (int q = 0; rel[q]; q++) if (starts_ci(rel + q, "stylesheet")) sheet = 1;
            for (int q = 0; media[q]; q++) if (starts_ci(media + q, "print")) print = 1;
            if (sheet && !print) { csrc[ncsrc].kind = 1; csrc[ncsrc].off = ns; csrc[ncsrc].len = end - ns; ncsrc++; }
            continue;
        }
        if (tag == T_META || tag == T_BASE) continue;
        auto_close(tag, stack, &sp);
        int parent = stack[sp - 1];
        int k = dom_add(parent, tag, ws_pending ? F_WSB : 0, ns, end - ns);
        ws_pending = 0;
        if (!k) break;
        if (tag == T_BODY && !rbody) rbody = k;
        if (tag == T_INPUT && attr_has_word(s + ns, end - ns, "checked")) rnd[k].flags |= F_CHECKED;
        if (tag == T_DETAILS && attr_has_word(s + ns, end - ns, "open")) rnd[k].flags |= F_OPEN;
        /* class="a b c" и id="x" -> числа */
        char buf[200];
        attr_value(s + ns, end - ns, "class", buf, sizeof(buf));
        int nc = 0;
        for (int q = 0; buf[q] && nc < 5; ) {
            while (buf[q] == ' ' || buf[q] == '\t' || buf[q] == '\n') q++;
            int a = q;
            while (buf[q] && buf[q] != ' ' && buf[q] != '\t' && buf[q] != '\n') q++;
            if (q > a) { int id = intern(buf + a, q - a); if (id) rnd[k].cls[nc++] = id; }
        }
        attr_value(s + ns, end - ns, "id", buf, sizeof(buf));
        if (buf[0]) rnd[k].id = intern(buf, strlen(buf));
        if (rich_css_big) attr_names_intern(s + ns, end - ns, tag >= T__COUNT || tag == T_HTML);
        if (!is_void(tag) && !(s[end - 1] == '/' && tag != T_UNK && 0) && sp < 255) stack[sp++] = k;
        else if (!is_void(tag) && s[end > 0 ? end - 1 : 0] == '/' ) { /* <div/> — пустой */ }
    }
}

/* ---------- числа, длины и цвета в CSS ---------- */
enum { K_NONE = 0, K_VAL, K_AUTO, K_INHERIT, K_TRANSP, K_CUR };
struct decl { u8 prop, kind; short a, b, c; };
typedef struct { short a, b, c; u8 kind; } len_t;      /* a — точки, b — проценты*100, c — em*100; kind: 0 не задано, 1 auto, 2 значение */

static int rich_w = 640;                /* ширина страницы для vw и @media */

static const char *memchr_c(const char *s, char c, int n) { for (int i = 0; i < n; i++) if (s[i] == c) return s + i; return 0; }
static const char *strstr_c(const char *s, const char *w) { int l = strlen(w); for (; *s; s++) if (!memcmp(s, w, l)) return s; return 0; }

/* число с дробью (две цифры после точки): "1.5" -> 150 */
static int num100b(const char **pp, const char *end, int *out)
{
    const char *p = *pp;
    int neg = 0, ip = 0, fp = 0, got = 0;
    if (p < end && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; }
    while (p < end && *p >= '0' && *p <= '9') { ip = ip * 10 + *p - '0'; if (ip > 100000) ip = 100000; p++; got = 1; }
    if (p < end && *p == '.') {
        p++;
        int d = 0;
        while (p < end && *p >= '0' && *p <= '9') { if (d == 0) fp += (*p - '0') * 10; else if (d == 1) fp += *p - '0'; d++; p++; got = 1; }
    }
    if (!got) return 0;
    *pp = p;
    int v = ip * 100 + fp;
    *out = neg ? -v : v;
    return 1;
}

struct c3 { int a, b, c, isnum, num; };
static int calc_expr(const char **pp, const char *end, struct c3 *r);

static void c3_scale(struct c3 *r, int num100v, int div)
{
    if (div) { r->a = r->a * 100 / (num100v ? num100v : 100); r->b = r->b * 100 / (num100v ? num100v : 100); r->c = r->c * 100 / (num100v ? num100v : 100); }
    else { r->a = r->a * num100v / 100; r->b = r->b * num100v / 100; r->c = r->c * num100v / 100; }
}

/* одно значение с единицей: "12px", "50%", "1.5em" -> c3 (a точки, b %*100, c em*100) */
static int calc_unit(const char **pp, const char *end, struct c3 *r)
{
    int v;
    const char *p = *pp;
    if (!num100b(&p, end, &v)) return 0;
    r->a = r->b = r->c = 0; r->isnum = 0; r->num = v;
    const char *u = p;
    while (p < end && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '%')) p++;
    int ul = p - u;
    char un[8];
    if (ul > 7) ul = 7;
    for (int i = 0; i < ul; i++) un[i] = lower(u[i]);
    un[ul] = 0;
    if (ul == 0) { r->isnum = 1; r->a = v / 100; }
    else if (!strcmp(un, "px")) r->a = v / 100;
    else if (!strcmp(un, "%")) r->b = v;
    else if (!strcmp(un, "em")) r->c = v;
    else if (!strcmp(un, "rem")) r->a = v * rich_rem / 100;   /* (4.4) от шрифта <html> (YouTube: 62.5% = 10px) */
    else if (!strcmp(un, "ex") || !strcmp(un, "ch")) r->c = v / 2;
    else if (!strcmp(un, "pt")) r->a = v * 4 / 300;
    else if (!strcmp(un, "pc")) r->a = v * 16 / 100;
    else if (!strcmp(un, "vw")) r->a = rich_w * v / 10000;
    else if (!strcmp(un, "vh")) r->a = 500 * v / 10000;
    else if (!strcmp(un, "vmin")) r->a = (rich_w < 500 ? rich_w : 500) * v / 10000;
    else if (!strcmp(un, "vmax")) r->a = (rich_w > 500 ? rich_w : 500) * v / 10000;
    else if (!strcmp(un, "cm")) r->a = v * 96 / 254 / 1;
    else if (!strcmp(un, "mm")) r->a = v * 96 / 2540;
    else if (!strcmp(un, "in")) r->a = v * 96 / 100;
    else if (!strcmp(un, "q")) r->a = v * 96 / 10160;
    else return 0;                                          /* deg, s, ms, fr... — не длина */
    *pp = p;
    return 1;
}
static void calc_skip(const char **pp, const char *end) { while (*pp < end && (**pp == ' ' || **pp == '\t' || **pp == '\n')) (*pp)++; }
static int calc_factor(const char **pp, const char *end, struct c3 *r)
{
    calc_skip(pp, end);
    if (*pp < end && **pp == '(') {
        (*pp)++;
        if (!calc_expr(pp, end, r)) return 0;
        calc_skip(pp, end);
        if (*pp < end && **pp == ')') (*pp)++;
        return 1;
    }
    if (*pp + 5 < end && starts_ci(*pp, "calc(")) { *pp += 4; return calc_factor(pp, end, r); }
    return calc_unit(pp, end, r);
}
static int calc_term(const char **pp, const char *end, struct c3 *r)
{
    if (!calc_factor(pp, end, r)) return 0;
    for (;;) {
        calc_skip(pp, end);
        if (*pp >= end || (**pp != '*' && **pp != '/')) return 1;
        int mul = **pp == '*';
        (*pp)++;
        struct c3 g;
        if (!calc_factor(pp, end, &g)) return 0;
        if (mul) {
            if (r->isnum) { int n = r->num; *r = g; c3_scale(r, n, 0); }
            else if (g.isnum) c3_scale(r, g.num, 0);
        } else if (g.isnum && g.num) c3_scale(r, g.num, 1);
    }
}
static int calc_expr(const char **pp, const char *end, struct c3 *r)
{
    if (!calc_term(pp, end, r)) return 0;
    for (;;) {
        calc_skip(pp, end);
        if (*pp >= end || (**pp != '+' && **pp != '-')) return 1;
        int sub = **pp == '-';
        (*pp)++;
        struct c3 g;
        if (!calc_term(pp, end, &g)) return 0;
        if (sub) { r->a -= g.a; r->b -= g.b; r->c -= g.c; } else { r->a += g.a; r->b += g.b; r->c += g.c; }
        r->isnum = 0;
    }
}
static int c3_approx(const struct c3 *r) { return r->a + r->b * 6 / 100 + r->c * 16 / 100; }   /* размер при ширине ~600: для min()/max() */

static short clamp16(int v) { return v > 30000 ? 30000 : v < -30000 ? -30000 : (short)v; }

/* значение длины (токен t длиной tl) -> d: kind K_VAL/K_AUTO */
static int css_len(const char *t, int tl, struct decl *d)
{
    d->a = d->b = d->c = 0;
    d->kind = K_VAL;
    if (tl == 4 && !memcmp(t, "auto", 4)) { d->kind = K_AUTO; return 1; }
    if (tl == 4 && !memcmp(t, "none", 4)) { d->kind = K_AUTO; return 1; }
    struct c3 r;
    const char *p = t, *end = t + tl;
    if (tl > 4 && (starts_ci(t, "min(") || starts_ci(t, "max(") || starts_ci(t, "clamp("))) {   /* min(a, b): берём подходящее */
        int clampf = starts_ci(t, "clamp("), mx = starts_ci(t, "max(");
        p = t + (clampf ? 6 : 4);
        struct c3 best, cur;
        int n = 0, any = 0;
        while (p < end) {
            calc_skip(&p, end);
            if (!calc_expr(&p, end, &cur)) return 0;
            if (clampf) { if (n == 1) { best = cur; any = 1; } }
            else if (!any || (mx ? c3_approx(&cur) > c3_approx(&best) : c3_approx(&cur) < c3_approx(&best))) { best = cur; any = 1; }
            n++;
            calc_skip(&p, end);
            if (p < end && *p == ',') p++; else break;
        }
        if (!any) return 0;
        d->a = clamp16(best.a); d->b = clamp16(best.b); d->c = clamp16(best.c);
        return 1;
    }
    if (!calc_expr(&p, end, &r)) return 0;
    calc_skip(&p, end);
    if (p < end && *p != ')') return 0;
    d->a = clamp16(r.a); d->b = clamp16(r.b); d->c = clamp16(r.c);
    if (r.isnum && r.num == 0) d->a = 0;
    return 1;
}

/* ---------- цвета ---------- */
static u16 pal_idx(int r, int g, int b) { return rgb_color(r, g, b); }   /* 2048 цветов (gfx.c) */

/* ---------- адреса в CSS: url(...) ----------
   Адрес в таблице стилей считается от адреса самой таблицы (css_base), а не страницы.
   Готовые полные адреса храним в upool; в объявлении — смещение + 1. */
static char css_base[760];
static char upool[24 * 1024];
static int upool_n;

static void ucat(char *out, int *n, int max, const char *s, int len)
{
    for (int i = 0; i < len && *n < max - 1; i++) out[(*n)++] = s[i];
    out[*n] = 0;
}

/* полный адрес из базы и (возможно, относительной) ссылки */
static void url_join(const char *base, const char *h, char *out, int max)
{
    int n = 0;
    out[0] = 0;
    if (starts_ci(h, "http://") || starts_ci(h, "https://")) { ucat(out, &n, max, h, strlen(h)); return; }
    const char *p = strstr_c(base, "://");
    if (!p) { ucat(out, &n, max, h, strlen(h)); return; }
    const char *hs = p + 3, *pe = hs;
    while (*pe && *pe != '/' && *pe != '?' && *pe != '#') pe++;
    if (h[0] == '/' && h[1] == '/') { ucat(out, &n, max, base, p - base + 1); ucat(out, &n, max, h, strlen(h)); return; }
    if (h[0] == '/') { ucat(out, &n, max, base, pe - base); ucat(out, &n, max, h, strlen(h)); return; }
    const char *q = pe, *last = 0;
    while (*q && *q != '?' && *q != '#') { if (*q == '/') last = q; q++; }
    if (last) ucat(out, &n, max, base, last + 1 - base);
    else { ucat(out, &n, max, base, pe - base); ucat(out, &n, max, "/", 1); }
    int root = pe - base;                                   /* дальше этой точки ../ не уходит */
    while (h[0] == '.' && h[1] == '/') h += 2;
    while (h[0] == '.' && h[1] == '.' && h[2] == '/') {
        h += 3;
        if (n > root + 1) { n--; while (n > root && out[n - 1] != '/') n--; out[n] = 0; }
    }
    ucat(out, &n, max, h, strlen(h));
}

/* "url(...)" -> полный адрес в upool; 0 — нет (или data:) */
static int css_url(const char *t, int tl)
{
    if (tl < 6 || !starts_ci(t, "url(")) return 0;
    const char *a = t + 4, *e = t + tl;
    while (e > a && (e[-1] == ')' || e[-1] == ' ')) e--;
    while (a < e && (*a == ' ' || *a == '"' || *a == '\'')) a++;
    while (e > a && (e[-1] == '"' || e[-1] == '\'' || e[-1] == ' ')) e--;
    if (e - a < 1 || e - a > 600 || starts_ci(a, "data:")) return 0;
    char rel[620], full[760];
    memcpy(rel, a, e - a); rel[e - a] = 0;
    url_join(css_base, rel, full, sizeof(full));
    int l = strlen(full);
    if (upool_n + l + 1 > (int)sizeof(upool)) return 0;
    int off = upool_n;
    memcpy(upool + off, full, l + 1);
    upool_n += l + 1;
    return off + 1;
}

static const struct { const char *n; u32 rgb; } cnames[] = {
    {"black",0x000000},{"white",0xffffff},{"red",0xff0000},{"green",0x008000},{"blue",0x0000ff},{"yellow",0xffff00},
    {"gray",0x808080},{"grey",0x808080},{"silver",0xc0c0c0},{"navy",0x000080},{"maroon",0x800000},{"purple",0x800080},
    {"teal",0x008080},{"olive",0x808000},{"lime",0x00ff00},{"aqua",0x00ffff},{"cyan",0x00ffff},{"fuchsia",0xff00ff},
    {"magenta",0xff00ff},{"orange",0xffa500},{"brown",0xa52a2a},{"pink",0xffc0cb},{"darkblue",0x00008b},{"darkred",0x8b0000},
    {"darkgreen",0x006400},{"lightgray",0xd3d3d3},{"lightgrey",0xd3d3d3},{"lightblue",0xadd8e6},{"lightgreen",0x90ee90},
    {"gold",0xffd700},{"violet",0xee82ee},{"darkgray",0xa9a9a9},{"darkgrey",0xa9a9a9},{"dimgray",0x696969},{"dimgrey",0x696969},
    {"whitesmoke",0xf5f5f5},{"gainsboro",0xdcdcdc},{"ivory",0xfffff0},{"beige",0xf5f5dc},{"coral",0xff7f50},{"crimson",0xdc143c},
    {"indigo",0x4b0082},{"khaki",0xf0e68c},{"lavender",0xe6e6fa},{"orangered",0xff4500},{"salmon",0xfa8072},{"skyblue",0x87ceeb},
    {"steelblue",0x4682b4},{"tan",0xd2b48c},{"tomato",0xff6347},{"turquoise",0x40e0d0},{"royalblue",0x4169e1},{"slategray",0x708090},
    {"slategrey",0x708090},{"firebrick",0xb22222},{"forestgreen",0x228b22},{"seagreen",0x2e8b57},{"dodgerblue",0x1e90ff},
    {"deepskyblue",0x00bfff},{"cornflowerblue",0x6495ed},{"midnightblue",0x191970},{"darkorange",0xff8c00},{"hotpink",0xff69b4},
    {"aliceblue",0xf0f8ff},{"mintcream",0xf5fffa},{"snow",0xfffafa},{"honeydew",0xf0fff0},{"azure",0xf0ffff},{"linen",0xfaf0e6},
    {"lightyellow",0xffffe0},{"lightpink",0xffb6c1},{"lightcyan",0xe0ffff},{"darkcyan",0x008b8b},{"darkviolet",0x9400d3},
    {"chocolate",0xd2691e},{"sienna",0xa0522d},{"peru",0xcd853f},{"wheat",0xf5deb3},{"goldenrod",0xdaa520},{"limegreen",0x32cd32},
    {"lightcoral",0xf08080},{"lightsalmon",0xffa07a},{"lightseagreen",0x20b2aa},{"lightskyblue",0x87cefa},{"lightsteelblue",0xb0c4de},
    {"mediumblue",0x0000cd},{"mediumpurple",0x9370db},{"orchid",0xda70d6},{"plum",0xdda0dd},{"rebeccapurple",0x663399},
    {"darkslategray",0x2f4f4f},{"darkslategrey",0x2f4f4f},{"darkolivegreen",0x556b2f},{"darkmagenta",0x8b008b},
    {"cadetblue",0x5f9ea0},{"palegreen",0x98fb98},{"springgreen",0x00ff7f},{"chartreuse",0x7fff00},{"yellowgreen",0x9acd32},
    {0,0}};

static int hsl_part(int p, int q, int t)                 /* t: 0..360 */
{
    t = (t % 360 + 360) % 360;
    if (t < 60) return p + (q - p) * t / 60;
    if (t < 180) return q;
    if (t < 240) return p + (q - p) * (240 - t) / 60;
    return p;
}

/* цвет-значение -> номер цвета палитры; *kind: K_VAL, K_TRANSP, K_CUR; -1 — не цвет */
static int css_alpha, css_nomix;          /* (4.4) прозрачность последнего цвета (0..100); nomix — не смешивать с белым (фон: смешаем при рисовании) */
static int css_col(const char *t, int tl, int *kind)
{
    *kind = K_VAL; css_alpha = 100;
    if (tl <= 0) return -1;
    int r = -1, g = 0, b = 0, alpha = 100;
    if (t[0] == '#') {
        int d[8], n = 0;
        while (n < 8 && n < tl - 1 && hexd(t[1 + n]) >= 0) { d[n] = hexd(t[1 + n]); n++; }
        if (n == 3 || n == 4) { r = d[0] * 17; g = d[1] * 17; b = d[2] * 17; if (n == 4) alpha = d[3] * 17 * 100 / 255; }
        else if (n == 6 || n == 8) { r = d[0] * 16 + d[1]; g = d[2] * 16 + d[3]; b = d[4] * 16 + d[5]; if (n == 8) alpha = (d[6] * 16 + d[7]) * 100 / 255; }
        else return -1;
    } else if (tl > 4 && (starts_ci(t, "rgb(") || starts_ci(t, "rgba(") || starts_ci(t, "hsl(") || starts_ci(t, "hsla("))) {
        int hsl = lower(t[0]) == 'h';
        const char *p = t + (t[3] == 'a' || t[4] == 'a' ? (hsl ? 5 : 5) : 4), *end = t + tl;
        if (starts_ci(t, "rgb(") || starts_ci(t, "hsl(")) p = t + 4;
        int v[4] = { 0, 0, 0, 100 }, pct[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; k++) {
            while (p < end && (*p == ' ' || *p == ',' || *p == '/')) p++;
            if (p >= end || *p == ')') break;
            int x;
            if (!num100b(&p, end, &x)) return -1;
            if (p < end && *p == '%') { pct[k] = 1; p++; }
            while (p < end && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) p++;     /* deg */
            v[k] = x;
        }
        if (hsl) {
            int h = v[0] / 100, s = pct[1] ? v[1] / 100 : v[1] / 100, l = pct[2] ? v[2] / 100 : v[2] / 100;
            int q2 = l < 50 ? l * (100 + s) / 100 : l + s - l * s / 100, p2 = 2 * l - q2;
            r = hsl_part(p2 * 255 / 100, q2 * 255 / 100, h + 120);
            g = hsl_part(p2 * 255 / 100, q2 * 255 / 100, h);
            b = hsl_part(p2 * 255 / 100, q2 * 255 / 100, h - 120);
        } else {
            r = pct[0] ? v[0] * 255 / 10000 : v[0] / 100;
            g = pct[1] ? v[1] * 255 / 10000 : v[1] / 100;
            b = pct[2] ? v[2] * 255 / 10000 : v[2] / 100;
        }
        alpha = pct[3] ? v[3] / 100 : v[3];                  /* 0..100 */
    } else {
        if (tl == 11 && starts_ci(t, "transparent")) { *kind = K_TRANSP; return 0; }
        if (tl == 12 && starts_ci(t, "currentcolor")) { *kind = K_CUR; return 0; }
        for (int k = 0; cnames[k].n; k++)
            if ((int)strlen(cnames[k].n) == tl && starts_ci(t, cnames[k].n)) { r = cnames[k].rgb >> 16; g = cnames[k].rgb >> 8 & 255; b = cnames[k].rgb & 255; break; }
        if (r < 0) return -1;
    }
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    if (alpha < 6) { *kind = K_TRANSP; return 0; }
    css_alpha = alpha;
    if (alpha < 100 && !css_nomix) { r = (r * alpha + 255 * (100 - alpha)) / 100; g = (g * alpha + 255 * (100 - alpha)) / 100; b = (b * alpha + 255 * (100 - alpha)) / 100; }
    return pal_idx(r, g, b);
}

/* ---------- свойства CSS ---------- */
enum {
    P_NONE, P_DISPLAY, P_COLOR, P_BG, P_FSIZE, P_FWEIGHT, P_TALIGN, P_TDECO, P_TTRANS, P_LH, P_WSPACE,
    P_MT, P_MR, P_MB, P_ML, P_PT, P_PR, P_PB, P_PL, P_WIDTH, P_MINW, P_MAXW, P_HEIGHT, P_MINH,
    P_BWT, P_BWR, P_BWB, P_BWL, P_BCOL, P_FLOAT, P_VIS, P_LSTYLE, P_FDIR, P_FWRAP, P_JUST, P_ALIGNI,
    P_GAP, P_GROW, P_BASIS, P_GRIDCOLS, P_BOXSZ, P_COLLAPSE, P_SPACING, P_VAR, P_POS, P_OVF, P_MAXH, P_LEFT, P_TOP, P_GSPAN, P_MASK, P_BG2, P_BGIMG, P_BGSIZE, P_BGREP, P_BGPOS, P_RAD, P_SHADOW, P_FFAM, P_BGCLIP, P_CLEAR,
    P_RIGHT, P_BOTTOM, P_Z, P_ORDER, P_ASELF, P_ASPECT, P_TOVF, P_ITAL, P_FADE, P_TRX, P_TRY, P_SHRINK, P_CONTENT, P_SRONLY, P_BSTYLE, P_LCLAMP   /* (4.4) */
};
enum { D_INLINE, D_BLOCK, D_LIST, D_IBLOCK, D_TABLE, D_ROWG, D_ROW, D_CELL, D_FLEX, D_IFLEX, D_GRID, D_CONTENTS, D_NONE };

/* переменные CSS: --имя: значение */
#define MAX_VARS 64
static struct { u16 name; short off; u8 len; } cvars[MAX_VARS];
static char cvpool[4096];
static int ncvars, cvpool_n;
static void set_var(const char *name, int nl, const char *v, int vl)
{
    int id = intern(name, nl);
    if (!id || vl > 200) return;
    for (int i = 0; i < ncvars; i++) if (cvars[i].name == id) {   /* уже есть: заменить, если влезает */
        if (vl <= cvars[i].len) { memcpy(cvpool + cvars[i].off, v, vl); cvars[i].len = vl; }
        return;
    }
    if (ncvars >= MAX_VARS || cvpool_n + vl > (int)sizeof(cvpool)) return;
    cvars[ncvars].name = id; cvars[ncvars].off = cvpool_n; cvars[ncvars].len = vl;
    memcpy(cvpool + cvpool_n, v, vl);
    cvpool_n += vl;
    ncvars++;
}

/* Переменные, найденные в правиле, ждут: они действуют, только если селектор правила подходит корню страницы
   (так "ночная" тема не перебьёт дневную) */
#define MAX_PEND 300
static struct { u16 name; short off; u8 len; } pend[MAX_PEND];
static char pvpool[16384];
static int npend, pvpool_n, var_mode;
static void pend_var(const char *name, int nl, const char *v, int vl)
{
    int id = intern(name, nl);
    if (!var_mode || !id || vl > 200 || npend >= MAX_PEND || pvpool_n + vl > (int)sizeof(pvpool)) return;
    pend[npend].name = id; pend[npend].off = pvpool_n; pend[npend].len = vl; npend++;
    memcpy(pvpool + pvpool_n, v, vl);
    pvpool_n += vl;
}

/* var(--x, запасное) -> подставляем значение (до 3 раз) */
static int subst_vars(const char *in, int il, char *out, int max)
{
    char cur[256], nxt[256];
    if (il > 255) il = 255;
    memcpy(cur, in, il); cur[il] = 0;
    for (int round = 0; round < 3; round++) {
        int found = 0, o = 0;
        for (int i = 0; cur[i]; ) {
            if (starts_ci(cur + i, "var(") ) {
                int depth = 1, j = i + 4, comma = -1;
                while (cur[j] && depth) { if (cur[j] == '(') depth++; else if (cur[j] == ')') depth--; else if (cur[j] == ',' && depth == 1 && comma < 0) comma = j; if (depth) j++; }
                int ne = comma >= 0 ? comma : j;
                int a = i + 4;
                while (cur[a] == ' ') a++;
                int b2 = ne;
                while (b2 > a && cur[b2 - 1] == ' ') b2--;
                int id = intern(cur + a, b2 - a), vo = -1, vl = 0;
                for (int k = 0; k < ncvars; k++) if (cvars[k].name == id) { vo = cvars[k].off; vl = cvars[k].len; }
                const char *src = 0;
                if (vo >= 0) src = cvpool + vo;
                else if (comma >= 0) { src = cur + comma + 1; while (*src == ' ') src++; vl = j - (src - cur); }
                if (src) for (int k = 0; k < vl && o < 254; k++) nxt[o++] = src[k];
                found = 1;
                i = cur[j] ? j + 1 : j;
            } else if (o < 254) nxt[o++] = cur[i++]; else i++;
        }
        nxt[o] = 0;
        memcpy(cur, nxt, o + 1);
        if (!found) break;
    }
    int n = 0;
    while (cur[n] && n < max - 1) { out[n] = cur[n]; n++; }
    out[n] = 0;
    return n;
}

/* значение делим на слова по пробелам (скобки не трогаем) */
static int css_tokens(char *v, char **tok, int *tl, int max)
{
    int n = 0;
    for (char *p = v; *p && n < max; ) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        char *a = p;
        int depth = 0;
        char q = 0;
        while (*p && (depth || q || (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r'))) {
            if (q) { if (*p == q) q = 0; }
            else if (*p == '"' || *p == '\'') q = *p;
            else if (*p == '(') depth++;
            else if (*p == ')' && depth) depth--;
            p++;
        }
        tok[n] = a; tl[n] = p - a; n++;
    }
    return n;
}

static int kw(const char *t, int tl, const char *w) { return (int)strlen(w) == tl && starts_ci(t, w); }
/* "-37px", "0", "12px" -> число точек; 1 — это такое число */
static int px_tok(const char *t, int l, int *v)
{
    int i = 0, neg = 0, x = 0;
    if (i < l && (t[i] == '-' || t[i] == '+')) { neg = t[i] == '-'; i++; }
    int d0 = i;
    while (i < l && t[i] >= '0' && t[i] <= '9') { x = x * 10 + t[i] - '0'; i++; }
    if (i == d0 || x > 30000) return 0;
    if (i < l && t[i] == '.') { i++; while (i < l && t[i] >= '0' && t[i] <= '9') i++; }
    if (!(i == l || (i + 2 == l && (t[i] == 'p' || t[i] == 'P') && (t[i + 1] == 'x' || t[i + 1] == 'X')))) return 0;
    if (i == l && x) return 0;                                  /* число без px — только 0 */
    *v = neg ? -x : x;
    return 1;
}

static void put_families(const char *v, int imp);   /* webfont.inc */
static struct decl *dcur;               /* куда складываем разобранные объявления */
static int dcount, dmax;
static void put_decl(int prop, int kind, int a, int b, int c, int imp)
{
    if (dcount >= dmax) return;
    struct decl *d = &dcur[dcount++];
    d->prop = prop; d->kind = kind | (imp ? 0x80 : 0); d->a = a; d->b = b; d->c = c;
}
static void put_len(int prop, const char *t, int tl, int imp, int allow_auto)
{
    struct decl d;
    if (!css_len(t, tl, &d)) return;
    if (d.kind == K_AUTO && !allow_auto) return;
    put_decl(prop, d.kind, d.a, d.b, d.c, imp);
}
static void put_color(int prop, const char *t, int tl, int imp)
{
    int kind;
    css_nomix = prop == P_BG;
    int c = css_col(t, tl, &kind);
    css_nomix = 0;
    if (c < 0) return;
    put_decl(prop, kind, c, prop == P_BG && css_alpha < 100 ? css_alpha : 0, 0, imp);
}
/* linear-gradient(...): первый и последний цвет и направление (1 — сверху вниз, 2 — слева направо) */
static int gradient(const char *t, int tl, int *c1, int *k1, int *c2, int *k2, int *dir)
{
    const char *p = memchr_c(t, '(', tl);
    if (!p) return 0;
    p++;
    const char *end = t + tl;
    int n = 0, swap = 0;
    *dir = 1;
    while (p < end) {
        while (p < end && (*p == ' ' || *p == ',')) p++;
        const char *a = p;
        int depth = 0;
        while (p < end && (depth || (*p != ',' && *p != ')'))) { if (*p == '(') depth++; else if (*p == ')') depth--; p++; }
        int l = p - a;
        const char *sp = a;
        while (sp < a + l && *sp != ' ') sp++;
        int kind, c = css_col(a, sp - a, &kind);
        if (c >= 0) { if (n == 0) { *c1 = c; *k1 = kind; } *c2 = c; *k2 = kind; n++; }
        else if (n == 0 && l > 0) {                       /* направление: "to right", "90deg" */
            if (starts_ci(a, "to ")) {
                const char *w = a + 3;
                if (starts_ci(w, "right")) *dir = 2; else if (starts_ci(w, "left")) { *dir = 2; swap = 1; }
                else if (starts_ci(w, "top")) swap = 1;
            } else {
                int x;
                const char *q = a;
                if (num100b(&q, a + l, &x) && starts_ci(q, "deg")) {
                    int d = ((x / 100) % 360 + 360) % 360;
                    if (d > 45 && d < 135) *dir = 2;
                    else if (d > 225 && d < 315) { *dir = 2; swap = 1; }
                    else if (d <= 45 || d >= 315) swap = 1;
                }
            }
        }
        if (p < end && *p == ')') break;
    }
    if (!n) return 0;
    if (swap) { int c = *c1, k = *k1; *c1 = *c2; *k1 = *k2; *c2 = c; *k2 = k; }
    return 1;
}
static int is_gradient(const char *t) { return starts_ci(t, "linear-gradient(") || starts_ci(t, "-webkit-linear-gradient(") || starts_ci(t, "radial-gradient(") || starts_ci(t, "repeating-linear-gradient(") || starts_ci(t, "-webkit-gradient("); }

static void put_border(int first, int last, char **tk, int *tl, int n, int imp)
{
    int width = 1, none = 0, col = -1, ckind = K_VAL;
    for (int i = 0; i < n; i++) {
        struct decl d;
        int kind;
        if (kw(tk[i], tl[i], "none") || kw(tk[i], tl[i], "hidden")) none = 1;
        else if (kw(tk[i], tl[i], "dashed") || kw(tk[i], tl[i], "dotted")) put_decl(P_BSTYLE, K_VAL, 1, 0, 0, imp);
        else if (kw(tk[i], tl[i], "solid") || kw(tk[i], tl[i], "double") ||
                 kw(tk[i], tl[i], "groove") || kw(tk[i], tl[i], "ridge") || kw(tk[i], tl[i], "inset") || kw(tk[i], tl[i], "outset")) {}
        else if (kw(tk[i], tl[i], "thin")) width = 1;
        else if (kw(tk[i], tl[i], "medium")) width = 2;
        else if (kw(tk[i], tl[i], "thick")) width = 4;
        else if (css_col(tk[i], tl[i], &kind) >= 0) { col = css_col(tk[i], tl[i], &kind); ckind = kind; }
        else if (css_len(tk[i], tl[i], &d) && d.kind == K_VAL) { width = d.a + d.c * 16 / 100; if (width <= 0 && (d.a || d.c)) width = 1; if (width <= 0 && d.a == 0 && d.b == 0 && d.c == 0) width = 0; }
    }
    if (none) width = 0;
    for (int s = first; s <= last; s++) put_decl(P_BWT + s, K_VAL, width, 0, 0, imp);
    if (col >= 0 && !none) put_decl(P_BCOL, ckind, col, 0, 0, imp);
}

/* четыре стороны: 1..4 значения -> верх, право, низ, лево */
static void sides(int first, char **tk, int *tl, int n, int imp, int allow_auto)
{
    static const int map[4][4] = { {0,0,0,0}, {0,0,0,0}, {0,1,0,1}, {0,1,2,1} };
    for (int s = 0; s < 4; s++) {
        int idx = n >= 4 ? s : map[n < 1 ? 0 : n - 1][s];
        if (n == 1) idx = 0;
        if (n == 2) idx = (s == 0 || s == 2) ? 0 : 1;
        if (n == 3) idx = s == 0 ? 0 : s == 2 ? 2 : 1;
        put_len(first + s, tk[idx], tl[idx], imp, allow_auto);
    }
}

/* одно объявление "имя: значение" */
static void css_prop(const char *name, int nl, char *v, int imp)
{
    char *tk[14];
    int tl[14];
    int n = css_tokens(v, tk, tl, 14);
    if (n == 0) return;
    char nm[28];
    if (nl > 27) return;
    for (int i = 0; i < nl; i++) nm[i] = lower(name[i]);
    nm[nl] = 0;
    char *v0 = tk[0]; int l0 = tl[0];
    if (kw(v0, l0, "inherit") && n == 1) {                    /* inherit для самых нужных */
        int p = !strcmp(nm, "color") ? P_COLOR : !strcmp(nm, "font-size") ? P_FSIZE : !strcmp(nm, "text-align") ? P_TALIGN :
                !strcmp(nm, "background-color") || !strcmp(nm, "background") ? P_BG : !strcmp(nm, "font-weight") ? P_FWEIGHT :
                !strcmp(nm, "display") ? P_DISPLAY : 0;
        if (p) put_decl(p, K_INHERIT, 0, 0, 0, imp);
        return;
    }
    if (!strcmp(nm, "display")) {
        int d = -1;
        if (kw(v0, l0, "none")) d = D_NONE;
        else if (kw(v0, l0, "block") || kw(v0, l0, "flow-root")) d = D_BLOCK;
        else if (kw(v0, l0, "inline")) d = D_INLINE;
        else if (kw(v0, l0, "inline-block")) d = D_IBLOCK;
        else if (kw(v0, l0, "list-item")) d = D_LIST;
        else if (kw(v0, l0, "table")) d = D_TABLE;
        else if (kw(v0, l0, "inline-table")) d = D_TABLE;
        else if (kw(v0, l0, "table-row")) d = D_ROW;
        else if (kw(v0, l0, "table-cell")) d = D_CELL;
        else if (kw(v0, l0, "table-row-group") || kw(v0, l0, "table-header-group") || kw(v0, l0, "table-footer-group")) d = D_ROWG;
        else if (kw(v0, l0, "flex")) d = D_FLEX;
        else if (kw(v0, l0, "inline-flex")) d = D_IFLEX;
        else if (kw(v0, l0, "grid")) d = D_GRID;
        else if (kw(v0, l0, "inline-grid")) d = D_GRID;
        else if (kw(v0, l0, "contents")) d = D_CONTENTS;
        else if (kw(v0, l0, "table-caption")) d = D_BLOCK;
        else if (kw(v0, l0, "table-column") || kw(v0, l0, "table-column-group")) d = D_NONE;
        if (d >= 0) put_decl(P_DISPLAY, K_VAL, d, 0, 0, imp);
    } else if (!strcmp(nm, "color")) put_color(P_COLOR, v0, l0, imp);
    else if (!strcmp(nm, "background-color")) put_color(P_BG, v0, l0, imp);
    else if (!strcmp(nm, "background") || !strcmp(nm, "background-image")) {
        int shorthand = !strcmp(nm, "background"), got_color = 0, got_img = 0, npx = 0, pxv[2] = { 0, 0 }, pv;
        if (n == 1 && kw(v0, l0, "none")) {
            if (shorthand) put_decl(P_BG, K_TRANSP, 0, 0, 0, imp);
            put_decl(P_BG2, K_VAL, 0, 0, 0, imp); put_decl(P_BGIMG, K_VAL, 0, 0, 0, imp);
            return;
        }
        for (int i = 0; i < n; i++) {
            int kind;
            char *t = tk[i]; int l = tl[i];
            if (!got_img && is_gradient(t)) {
                int c1, k1, c2, k2, dir;
                if (gradient(t, l, &c1, &k1, &c2, &k2, &dir)) {
                    if (k1 == K_TRANSP && k2 != K_TRANSP) { c1 = c2; k1 = k2; }
                    if (k2 == K_TRANSP) { c2 = c1; k2 = k1; }
                    if (k1 != K_TRANSP) {
                        put_decl(P_BG, k1, c1, 0, 0, imp);
                        put_decl(P_BG2, K_VAL, c2, c1 != c2 ? dir : 0, 0, imp);
                        got_color = got_img = 1;
                    }
                }
            } else if (!got_img && starts_ci(t, "url(")) {
                int u = css_url(t, l);
                if (u) { put_decl(P_BGIMG, K_VAL, u, 0, 0, imp); got_img = 1; }
            } else if (shorthand && !got_color && css_col(t, l, &kind) >= 0) { put_color(P_BG, t, l, imp); got_color = 1; }
            else if (shorthand && px_tok(t, l, &pv)) { if (npx < 2) pxv[npx++] = pv; }
            else if (shorthand) {
                if (kw(t, l, "no-repeat")) put_decl(P_BGREP, K_VAL, 1, 0, 0, imp);
                else if (kw(t, l, "repeat-x")) put_decl(P_BGREP, K_VAL, 2, 0, 0, imp);
                else if (kw(t, l, "repeat-y")) put_decl(P_BGREP, K_VAL, 3, 0, 0, imp);
                for (int q = 0; q + 5 <= l; q++) {
                    if (starts_ci(t + q, "cover")) put_decl(P_BGSIZE, K_VAL, 1, 0, 0, imp);
                    if (q + 7 <= l && starts_ci(t + q, "contain")) put_decl(P_BGSIZE, K_VAL, 2, 0, 0, imp);
                    if (q + 6 <= l && starts_ci(t + q, "center")) put_decl(P_BGPOS, K_VAL, 1, 0, 0, imp);
                }
            }
        }
        if (shorthand && npx) put_decl(P_BGPOS, K_VAL, 0, pxv[0], npx > 1 ? pxv[1] : 0, imp);   /* спрайт: картинка сдвинута */
        if (shorthand) {
            if (!got_img) { put_decl(P_BG2, K_VAL, 0, 0, 0, imp); put_decl(P_BGIMG, K_VAL, 0, 0, 0, imp); }
            if (!got_color && got_img) {}
            else if (!got_color) put_decl(P_BG, K_TRANSP, 0, 0, 0, imp);
        } else if (!got_img && n == 1 && kw(v0, l0, "none")) { put_decl(P_BG2, K_VAL, 0, 0, 0, imp); put_decl(P_BGIMG, K_VAL, 0, 0, 0, imp); }
    }
    else if (!strcmp(nm, "background-size")) put_decl(P_BGSIZE, K_VAL, kw(v0, l0, "cover") ? 1 : kw(v0, l0, "contain") ? 2 : (n == 1 && v0[l0 - 1] == '%' && v0[0] == '1' && l0 == 4) ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "background-repeat")) put_decl(P_BGREP, K_VAL, kw(v0, l0, "no-repeat") ? 1 : kw(v0, l0, "repeat-x") ? 2 : kw(v0, l0, "repeat-y") ? 3 : 0, 0, 0, imp);
    else if (!strcmp(nm, "background-position")) {
        int c = 0, npx = 0, pxv[2] = { 0, 0 }, pv;
        for (int i = 0; i < n; i++) {
            if (kw(tk[i], tl[i], "center") || kw(tk[i], tl[i], "50%")) c = 1;
            else if (px_tok(tk[i], tl[i], &pv) && npx < 2) pxv[npx++] = pv;
        }
        put_decl(P_BGPOS, K_VAL, c, c ? 0 : pxv[0], c ? 0 : pxv[1], imp);
    }
    else if (!strcmp(nm, "border-radius")) {
        struct decl d;
        if (css_len(v0, l0, &d) && d.kind == K_VAL) { int r = d.b >= 5000 ? 255 : d.a + d.c * 16 / 100 + d.b / 400; put_decl(P_RAD, K_VAL, r > 255 ? 255 : r < 0 ? 0 : r, 0, 0, imp); }
    }
    else if (!strcmp(nm, "box-shadow")) {
        int sh = 0, k = 0;
        if (!kw(v0, l0, "none"))
            for (int i = 0; i < n && k < 3; i++) {
                if (kw(tk[i], tl[i], "inset")) { sh = 0; break; }
                struct decl d;
                if ((tk[i][0] >= '0' && tk[i][0] <= '9') || tk[i][0] == '-' || tk[i][0] == '.') {
                    if (css_len(tk[i], tl[i], &d)) { int v = d.a < 0 ? -d.a : d.a; if (k == 2) v /= 3; if (v > sh) sh = v; k++; }
                } else if (k) break;
            }
        put_decl(P_SHADOW, K_VAL, sh > 10 ? 10 : sh, 0, 0, imp);
    }
    else if (!strcmp(nm, "font-size")) {
        static const struct { const char *n; short px; } kws[] = { {"xx-small",9},{"x-small",10},{"small",13},{"medium",16},{"large",18},{"x-large",24},{"xx-large",32},{"xxx-large",40},{0,0} };
        int done = 0;
        for (int k = 0; kws[k].n; k++) if (kw(v0, l0, kws[k].n)) { put_decl(P_FSIZE, K_VAL, kws[k].px, 0, 0, imp); done = 1; }
        if (!done && kw(v0, l0, "smaller")) { put_decl(P_FSIZE, K_VAL, 0, 8300, 0, imp); done = 1; }
        if (!done && kw(v0, l0, "larger")) { put_decl(P_FSIZE, K_VAL, 0, 12000, 0, imp); done = 1; }
        if (!done) put_len(P_FSIZE, v0, l0, imp, 0);
    }
    else if (!strcmp(nm, "font-family")) put_families(v, imp);
    else if (!strcmp(nm, "background-clip") || !strcmp(nm, "-webkit-background-clip")) put_decl(P_BGCLIP, K_VAL, kw(v0, l0, "text"), 0, 0, imp);
    else if (!strcmp(nm, "font-weight")) {
        int bold = kw(v0, l0, "bold") || kw(v0, l0, "bolder");
        if (v0[0] >= '0' && v0[0] <= '9') { int x = 0; const char *p = v0; num100b(&p, v0 + l0, &x); bold = x >= 60000; }
        put_decl(P_FWEIGHT, K_VAL, bold, 0, 0, imp);
    }
    else if (!strcmp(nm, "font")) {
        int bold = 0;
        for (int i = 0; i < n; i++) {
            if (kw(tk[i], tl[i], "bold") || kw(tk[i], tl[i], "bolder") || kw(tk[i], tl[i], "600") || kw(tk[i], tl[i], "700") || kw(tk[i], tl[i], "800") || kw(tk[i], tl[i], "900")) bold = 1;
            char *sl = tk[i];
            int sll = tl[i];
            for (int q = 0; q < tl[i]; q++) if (tk[i][q] == '/') { sll = q; break; }
            struct decl d;
            if ((tk[i][0] >= '0' && tk[i][0] <= '9') && css_len(sl, sll, &d) && (d.a || d.b || d.c)) {
                if (kw(tk[i], tl[i], "400") || kw(tk[i], tl[i], "500") || kw(tk[i], tl[i], "300") || kw(tk[i], tl[i], "100") || kw(tk[i], tl[i], "200")) continue;
                put_decl(P_FSIZE, K_VAL, d.a, d.b, d.c, imp);
                if (i + 1 < n) put_families(tk[i + 1], imp);       /* после размера — имена шрифтов */
                if (sll < tl[i]) { char *lh = tk[i] + sll + 1; int ll = tl[i] - sll - 1; struct decl e; if (css_len(lh, ll, &e)) { const char *pp = lh; int x; int plain = num100b(&pp, lh + ll, &x) && pp == lh + ll; put_decl(P_LH, K_VAL, plain ? x : -(e.a ? e.a : e.c * 16 / 100), 0, 0, imp); } }
                break;
            } else {
                static const char *sz[] = { "xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large", 0 };
                static const short szp[] = { 9, 10, 13, 16, 18, 24, 32 };
                for (int k = 0; sz[k]; k++) if (kw(tk[i], tl[i], sz[k])) { put_decl(P_FSIZE, K_VAL, szp[k], 0, 0, imp); i = n; break; }
            }
        }
        put_decl(P_FWEIGHT, K_VAL, bold, 0, 0, imp);
    }
    else if (!strcmp(nm, "text-align")) {
        int a = kw(v0, l0, "center") ? 1 : (kw(v0, l0, "right") || kw(v0, l0, "end")) ? 2 : kw(v0, l0, "-webkit-center") ? 3 : 0;
        if (kw(v0, l0, "justify") || kw(v0, l0, "left") || kw(v0, l0, "start") || a) put_decl(P_TALIGN, K_VAL, a, 0, 0, imp);
    }
    else if (!strcmp(nm, "text-decoration") || !strcmp(nm, "text-decoration-line")) {
        int deco = 0;
        for (int i = 0; i < n; i++) { if (kw(tk[i], tl[i], "underline")) deco |= 1; if (kw(tk[i], tl[i], "line-through")) deco |= 2; }
        put_decl(P_TDECO, K_VAL, deco, 0, 0, imp);
    }
    else if (!strcmp(nm, "text-transform")) put_decl(P_TTRANS, K_VAL, kw(v0, l0, "uppercase") ? 1 : kw(v0, l0, "lowercase") ? 2 : 0, 0, 0, imp);
    else if (!strcmp(nm, "line-height")) {
        struct decl d;
        if (kw(v0, l0, "normal")) put_decl(P_LH, K_VAL, 0, 0, 0, imp);
        else if (css_len(v0, l0, &d) && d.kind == K_VAL) {
            const char *pp = v0; int x;
            int plain = num100b(&pp, v0 + l0, &x) && pp == v0 + l0;
            if (plain) put_decl(P_LH, K_VAL, x, 0, 0, imp);               /* число — множитель (в сотых) */
            else put_decl(P_LH, K_VAL, -(d.a + d.b * 16 / 10000 + d.c * 16 / 100), 0, 0, imp);
        }
    }
    else if (!strcmp(nm, "white-space")) put_decl(P_WSPACE, K_VAL, kw(v0, l0, "pre") || kw(v0, l0, "pre-wrap") || kw(v0, l0, "pre-line") ? 1 : kw(v0, l0, "nowrap") ? 2 : 0, 0, 0, imp);
    else if (!strcmp(nm, "margin")) sides(P_MT, tk, tl, n, imp, 1);
    else if (!strcmp(nm, "padding")) sides(P_PT, tk, tl, n, imp, 0);
    else if (!strcmp(nm, "margin-top")) put_len(P_MT, v0, l0, imp, 1);
    else if (!strcmp(nm, "margin-right")) put_len(P_MR, v0, l0, imp, 1);
    else if (!strcmp(nm, "margin-bottom")) put_len(P_MB, v0, l0, imp, 1);
    else if (!strcmp(nm, "margin-left")) put_len(P_ML, v0, l0, imp, 1);
    else if (!strcmp(nm, "padding-top")) put_len(P_PT, v0, l0, imp, 0);
    else if (!strcmp(nm, "padding-right")) put_len(P_PR, v0, l0, imp, 0);
    else if (!strcmp(nm, "padding-bottom")) put_len(P_PB, v0, l0, imp, 0);
    else if (!strcmp(nm, "padding-left")) put_len(P_PL, v0, l0, imp, 0);
    else if (!strcmp(nm, "margin-inline-start") || !strcmp(nm, "margin-inline")) put_len(P_ML, v0, l0, imp, 1);
    else if (!strcmp(nm, "padding-inline-start") || !strcmp(nm, "padding-inline")) put_len(P_PL, v0, l0, imp, 0);
    else if (!strcmp(nm, "width")) put_len(P_WIDTH, v0, l0, imp, 1);
    else if (!strcmp(nm, "min-width")) put_len(P_MINW, v0, l0, imp, 1);
    else if (!strcmp(nm, "max-width")) put_len(P_MAXW, v0, l0, imp, 1);
    else if (!strcmp(nm, "height")) put_len(P_HEIGHT, v0, l0, imp, 1);
    else if (!strcmp(nm, "min-height")) put_len(P_MINH, v0, l0, imp, 1);
    else if (!strcmp(nm, "border")) put_border(0, 3, tk, tl, n, imp);
    else if (!strcmp(nm, "border-top")) put_border(0, 0, tk, tl, n, imp);
    else if (!strcmp(nm, "border-right")) put_border(1, 1, tk, tl, n, imp);
    else if (!strcmp(nm, "border-bottom")) put_border(2, 2, tk, tl, n, imp);
    else if (!strcmp(nm, "border-left")) put_border(3, 3, tk, tl, n, imp);
    else if (!strcmp(nm, "border-width")) {
        for (int s = 0; s < 4; s++) {
            int idx = n >= 4 ? s : n == 1 ? 0 : n == 2 ? ((s & 1) ? 1 : 0) : (s == 0 ? 0 : s == 2 ? 2 : 1);
            struct decl d;
            if (css_len(tk[idx], tl[idx], &d)) { int w = d.a + d.c * 16 / 100; if (w <= 0 && (d.a || d.c)) w = 1; put_decl(P_BWT + s, K_VAL, w, 0, 0, imp); }
        }
    }
    else if (!strcmp(nm, "border-color") || !strcmp(nm, "border-top-color") || !strcmp(nm, "border-bottom-color")) put_color(P_BCOL, v0, l0, imp);
    else if (!strcmp(nm, "border-style")) { if (kw(v0, l0, "none") || kw(v0, l0, "hidden")) for (int s = 0; s < 4; s++) put_decl(P_BWT + s, K_VAL, 0, 0, 0, imp); else put_decl(P_BSTYLE, K_VAL, kw(v0, l0, "dashed") || kw(v0, l0, "dotted"), 0, 0, imp); }
    else if (!strcmp(nm, "grid-column") || !strcmp(nm, "grid-column-end") || !strcmp(nm, "grid-column-start")) {
        /* "span 8", "1 / span 8", "1/span 8", "1 / -1", "2 / 5" — смотрим на сырую строку */
        int span = 0, nums[2] = { 0, 0 }, nn = 0;
        for (const char *p = v; *p; ) {
            if (starts_ci(p, "span")) { p += 4; while (*p == ' ') p++; int x; const char *q = p; if (num100b(&q, p + 6, &x)) span = x / 100; p = q; continue; }
            if ((*p >= '0' && *p <= '9') || *p == '-') { int x; const char *q = p; if (num100b(&q, p + 8, &x)) { if (nn < 2) nums[nn++] = x / 100; p = q; continue; } }
            p++;
        }
        if (!span && nn == 2) span = nums[1] < 0 ? 99 : nums[1] - nums[0];
        if (span > 0) put_decl(P_GSPAN, K_VAL, span > 99 ? 99 : span, 0, 0, imp);
    }
    else if (!strncmp(nm, "mask", 4) || !strncmp(nm, "-webkit-mask", 12)) { if (!kw(v0, l0, "none")) put_decl(P_MASK, K_VAL, 1, 0, 0, imp); }
    else if (!strcmp(nm, "position")) put_decl(P_POS, K_VAL, kw(v0, l0, "absolute") ? 1 : kw(v0, l0, "fixed") ? 2 : kw(v0, l0, "relative") ? 3 : kw(v0, l0, "sticky") || kw(v0, l0, "-webkit-sticky") ? 4 : 0, 0, 0, imp);   /* (4.4) relative, sticky */
    else if (!strcmp(nm, "overflow") || !strcmp(nm, "overflow-x") || !strcmp(nm, "overflow-y")) put_decl(P_OVF, K_VAL, kw(v0, l0, "visible") ? 0 : (kw(v0, l0, "hidden") || kw(v0, l0, "clip")) ? 2 : 1, 0, 0, imp);
    else if (!strcmp(nm, "max-height")) put_len(P_MAXH, v0, l0, imp, 1);
    else if (!strcmp(nm, "left")) put_len(P_LEFT, v0, l0, imp, 1);
    else if (!strcmp(nm, "right")) put_len(P_RIGHT, v0, l0, imp, 1);
    else if (!strcmp(nm, "top")) put_len(P_TOP, v0, l0, imp, 1);
    else if (!strcmp(nm, "bottom")) put_len(P_BOTTOM, v0, l0, imp, 1);
    else if (!strcmp(nm, "inset")) {                        /* (4.4) inset: 1..4 значения -> top right bottom left */
        static const u8 pr[4] = { P_TOP, P_RIGHT, P_BOTTOM, P_LEFT };
        for (int s = 0; s < 4 && n; s++) { int i = n == 1 ? 0 : n == 2 ? s % 2 : n == 3 ? (s == 3 ? 1 : s) : s; put_len(pr[s], tk[i], tl[i], imp, 1); }
    }
    else if (!strcmp(nm, "z-index")) { const char *pp = v0; int x; if (num100b(&pp, v0 + l0, &x)) put_decl(P_Z, K_VAL, x / 100 > 30000 ? 30000 : x / 100 < -30000 ? -30000 : x / 100, 0, 0, imp); }
    else if (!strcmp(nm, "order")) { const char *pp = v0; int x; if (num100b(&pp, v0 + l0, &x)) put_decl(P_ORDER, K_VAL, x / 100, 0, 0, imp); }
    else if (!strcmp(nm, "align-self")) put_decl(P_ASELF, K_VAL, kw(v0, l0, "center") ? 2 : (kw(v0, l0, "flex-end") || kw(v0, l0, "end")) ? 3 : (kw(v0, l0, "flex-start") || kw(v0, l0, "start")) ? 4 : kw(v0, l0, "stretch") ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "flex-shrink")) put_decl(P_SHRINK, K_VAL, v0[0] == '0' && (l0 == 1 || v0[1] != '.'), 0, 0, imp);
    else if (!strcmp(nm, "aspect-ratio")) {
        const char *pp = v0, *end = v0 + l0; int a, b = 100;
        if (num100b(&pp, end, &a)) {
            while (pp < end && (*pp == ' ' || *pp == '/')) pp++;
            if (pp < end) num100b(&pp, end, &b);
            if (a > 0 && b > 0) put_decl(P_ASPECT, K_VAL, a > 30000 ? 30000 : a, b > 30000 ? 30000 : b, 0, imp);
        } else if (kw(v0, l0, "auto")) put_decl(P_ASPECT, K_VAL, 0, 0, 0, imp);
    }
    else if (!strcmp(nm, "-webkit-line-clamp") || !strcmp(nm, "line-clamp")) { const char *q = v0; int x; put_decl(P_LCLAMP, K_VAL, num100b(&q, v0 + l0, &x) ? x / 100 : 0, 0, 0, imp); }   /* (4.4) N строк и «…» */
    else if (!strcmp(nm, "text-overflow")) put_decl(P_TOVF, K_VAL, kw(v0, l0, "ellipsis"), 0, 0, imp);
    else if (!strcmp(nm, "font-style")) put_decl(P_ITAL, K_VAL, kw(v0, l0, "italic") || kw(v0, l0, "oblique"), 0, 0, imp);
    else if (!strcmp(nm, "transform") || !strcmp(nm, "translate")) {   /* (4.4) только сдвиг: translate(x, y) / translateX / translateY */
        int tr = !strcmp(nm, "translate");
        if (kw(v0, l0, "none")) { put_decl(P_TRX, K_VAL, 0, 0, 0, imp); put_decl(P_TRY, K_VAL, 0, 0, 0, imp); }
        for (const char *p = v0, *end = v0 + l0; p < end; ) {
            int which = -1;
            if (tr && p == v0) which = 0;
            else if (starts_ci(p, "translatex(")) { which = 1; p += 11; }
            else if (starts_ci(p, "translatey(")) { which = 2; p += 11; }
            else if (starts_ci(p, "translate3d(")) { which = 0; p += 12; }
            else if (starts_ci(p, "translate(")) { which = 0; p += 10; }
            else { p++; continue; }
            for (int k = 0; k < 2; k++) {
                while (p < end && (*p == ' ' || *p == ',')) p++;
                const char *q = p; int dep = 0;
                while (q < end && (dep || (*q != ',' && *q != ')' && *q != ' '))) { if (*q == '(') dep++; if (*q == ')') dep--; q++; }
                if (q == p) break;
                int prop = which == 1 ? P_TRX : which == 2 ? P_TRY : k == 0 ? P_TRX : P_TRY;
                put_len(prop, p, q - p, imp, 0);
                p = q;
                if (which) break;
                if (p >= end || *p == ')') break;
            }
            while (p < end && *p != ')' && !tr) p++;
            if (tr) break;
        }
    }
    else if (!strcmp(nm, "content")) {                      /* (4.4) ::before / ::after: строка в кавычках (значки шрифтов — пропускаем) */
        int off = 0;
        if ((v0[0] == '"' || v0[0] == '\'') && l0 >= 2 && l0 < 120) {
            char b[120]; int k = 0, ok = 1;
            for (int i = 1; i < l0 - 1 && k < 110; i++) {
                u8 c = v0[i];
                if (c == '\\') { int cp = 0, h = 0; while (i + 1 < l0 - 1 && h < 6 && hexd(v0[i + 1]) >= 0) { cp = cp * 16 + hexd(v0[++i]); h++; }
                    if (!h) { if (i + 1 < l0 - 1) b[k++] = v0[++i]; continue; }
                    if (i + 1 < l0 - 1 && v0[i + 1] == ' ') i++;
                    if (cp >= 0xE000 && cp < 0xF900) { ok = 0; break; }
                    if (cp < 0x80) b[k++] = cp; else if (cp < 0x800) { b[k++] = 0xC0 | cp >> 6; b[k++] = 0x80 | (cp & 63); } else if (cp < 0x10000) { b[k++] = 0xE0 | cp >> 12; b[k++] = 0x80 | (cp >> 6 & 63); b[k++] = 0x80 | (cp & 63); } else ok = 0;
                    continue; }
                if (c == 0xEE || c == 0xEF) ok = 0;         /* U+E000..U+F8FF: значки шрифтов */
                b[k++] = c;
            }
            if (ok && k > 0 && upool_n + k + 1 <= (int)sizeof(upool)) { off = upool_n + 1; memcpy(upool + upool_n, b, k); upool[upool_n + k] = 0; upool_n += k + 1; }
        }
        put_decl(P_CONTENT, K_VAL, off, 0, 0, imp);
    }
    else if ((!strcmp(nm, "clip") && starts_ci(v0, "rect(")) || (!strcmp(nm, "clip-path") && (starts_ci(v0, "inset(50%") || starts_ci(v0, "inset(100%") || starts_ci(v0, "polygon(0 0, 0 0")))) put_decl(P_SRONLY, K_VAL, 1, 0, 0, imp);
    else if (!strcmp(nm, "clear")) put_decl(P_CLEAR, K_VAL, kw(v0, l0, "left") ? 1 : kw(v0, l0, "right") ? 2 : kw(v0, l0, "both") ? 3 : 0, 0, 0, imp);
    else if (!strcmp(nm, "float")) put_decl(P_FLOAT, K_VAL, kw(v0, l0, "left") ? 1 : kw(v0, l0, "right") ? 2 : 0, 0, 0, imp);
    else if (!strcmp(nm, "visibility")) put_decl(P_VIS, K_VAL, kw(v0, l0, "hidden") || kw(v0, l0, "collapse") ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "opacity")) { const char *pp = v0; int x; if (num100b(&pp, v0 + l0, &x)) { if (pp < v0 + l0 && *pp == '%') x /= 100; if (x < 8) put_decl(P_VIS, K_VAL, 1, 0, 0, imp); else put_decl(P_FADE, K_VAL, x > 100 ? 100 : x, 0, 0, imp); } }
    else if (!strcmp(nm, "list-style") || !strcmp(nm, "list-style-type")) {
        int t = -1;
        for (int i = 0; i < n; i++) {
            if (kw(tk[i], tl[i], "none")) t = 1;
            else if (kw(tk[i], tl[i], "disc")) t = 0;
            else if (kw(tk[i], tl[i], "circle")) t = 3;
            else if (kw(tk[i], tl[i], "square")) t = 4;
            else if (kw(tk[i], tl[i], "decimal") || kw(tk[i], tl[i], "decimal-leading-zero")) t = 2;
            else if (kw(tk[i], tl[i], "lower-alpha") || kw(tk[i], tl[i], "upper-alpha") || kw(tk[i], tl[i], "lower-roman") || kw(tk[i], tl[i], "upper-roman")) t = 2;
        }
        if (t >= 0) put_decl(P_LSTYLE, K_VAL, t, 0, 0, imp);
    }
    else if (!strcmp(nm, "flex-direction")) put_decl(P_FDIR, K_VAL, kw(v0, l0, "column") || kw(v0, l0, "column-reverse") ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "flex-wrap")) put_decl(P_FWRAP, K_VAL, kw(v0, l0, "wrap") || kw(v0, l0, "wrap-reverse") ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "flex-flow")) {
        for (int i = 0; i < n; i++) {
            if (kw(tk[i], tl[i], "column") || kw(tk[i], tl[i], "column-reverse")) put_decl(P_FDIR, K_VAL, 1, 0, 0, imp);
            if (kw(tk[i], tl[i], "row") || kw(tk[i], tl[i], "row-reverse")) put_decl(P_FDIR, K_VAL, 0, 0, 0, imp);
            if (kw(tk[i], tl[i], "wrap")) put_decl(P_FWRAP, K_VAL, 1, 0, 0, imp);
        }
    }
    else if (!strcmp(nm, "justify-content")) {
        int j = kw(v0, l0, "center") ? 1 : (kw(v0, l0, "flex-end") || kw(v0, l0, "end")) ? 2 : kw(v0, l0, "space-between") ? 3 : (kw(v0, l0, "space-around") || kw(v0, l0, "space-evenly")) ? 4 : 0;
        put_decl(P_JUST, K_VAL, j, 0, 0, imp);
    }
    else if (!strcmp(nm, "align-items")) put_decl(P_ALIGNI, K_VAL, kw(v0, l0, "center") ? 1 : (kw(v0, l0, "flex-end") || kw(v0, l0, "end")) ? 2 : (kw(v0, l0, "flex-start") || kw(v0, l0, "start")) ? 3 : 0, 0, 0, imp);
    else if (!strcmp(nm, "gap") || !strcmp(nm, "column-gap") || !strcmp(nm, "grid-gap") || !strcmp(nm, "grid-column-gap")) put_len(P_GAP, v0, l0, imp, 0);
    else if (!strcmp(nm, "flex-grow")) { const char *pp = v0; int x; if (num100b(&pp, v0 + l0, &x)) put_decl(P_GROW, K_VAL, x / 100, 0, 0, imp); }
    else if (!strcmp(nm, "flex-basis")) put_len(P_BASIS, v0, l0, imp, 1);
    else if (!strcmp(nm, "flex")) {
        if (kw(v0, l0, "none")) { put_decl(P_GROW, K_VAL, 0, 0, 0, imp); put_decl(P_SHRINK, K_VAL, 1, 0, 0, imp); put_len(P_BASIS, "auto", 4, imp, 1); }   /* none = 0 0 auto */
        else if (kw(v0, l0, "auto")) { put_decl(P_GROW, K_VAL, 1, 0, 0, imp); put_len(P_BASIS, "auto", 4, imp, 1); }
        else {
            const char *pp = v0; int x;
            if (num100b(&pp, v0 + l0, &x) && pp == v0 + l0) put_decl(P_GROW, K_VAL, x / 100, 0, 0, imp);
            if (n >= 2 && kw(tk[1], tl[1], "0")) put_decl(P_SHRINK, K_VAL, 1, 0, 0, imp);
            if (n >= 1) { const char *q = tk[0]; int g; if (num100b(&q, tk[0] + tl[0], &g) && q == tk[0] + tl[0]) put_decl(P_GROW, K_VAL, g / 100, 0, 0, imp); }
            if (n >= 3) put_len(P_BASIS, tk[2], tl[2], imp, 1);
            else if (n == 1 && !(v0[0] >= '0' && v0[0] <= '9')) put_len(P_BASIS, v0, l0, imp, 1);
        }
    }
    else if (!strcmp(nm, "grid-template-columns")) {
        int cols = 0, minpx = 0;
        if (starts_ci(v0, "repeat(")) {
            const char *p = v0 + 7, *end = v0 + l0;
            if (starts_ci(p, "auto-fit") || starts_ci(p, "auto-fill")) {
                cols = -1;
                const char *m = p;
                while (m < end && !starts_ci(m, "minmax(")) m++;
                if (m < end) { m += 7; struct decl d; const char *q = m; while (q < end && *q != ',') q++; if (css_len(m, q - m, &d)) minpx = d.a ? d.a : 100; }
                if (!minpx) minpx = 200;
            } else { int x; if (num100b(&p, end, &x)) cols = x / 100; }
        } else {
            for (int i = 0; i < n; i++) if (css_len(tk[i], tl[i], &(struct decl){0}) || kw(tk[i], tl[i], "auto") || (tl[i] >= 2 && tk[i][tl[i] - 1] == 'r' && tk[i][tl[i] - 2] == 'f') || starts_ci(tk[i], "minmax(")) cols++;
        }
        if (cols) put_decl(P_GRIDCOLS, K_VAL, cols, minpx, 0, imp);
    }
    else if (!strcmp(nm, "box-sizing")) put_decl(P_BOXSZ, K_VAL, kw(v0, l0, "border-box") ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "border-collapse")) put_decl(P_COLLAPSE, K_VAL, kw(v0, l0, "collapse") ? 1 : 0, 0, 0, imp);
    else if (!strcmp(nm, "border-spacing")) { struct decl d; if (css_len(v0, l0, &d) && d.kind == K_VAL) put_decl(P_SPACING, K_VAL, d.a, 0, 0, imp); }
}

/* ---------- разбор блока объявлений ---------- */
static int css_decls(const char *s, int len, struct decl *out, int max)
{
    dcur = out; dcount = 0; dmax = max;
    static char vbuf[300], v2[300];
    int i = 0;
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == ';' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++;
        if (i + 1 < len && s[i] == '/' && s[i + 1] == '*') { i += 2; while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++; i += 2; continue; }
        int ns = i;
        while (i < len && s[i] != ':' && s[i] != ';') i++;
        if (i >= len || s[i] != ':') break;
        int ne = i;
        while (ne > ns && (s[ne - 1] == ' ' || s[ne - 1] == '\n' || s[ne - 1] == '\t')) ne--;
        i++;
        int vs = i, depth = 0;
        char q = 0;
        while (i < len && (depth || q || s[i] != ';')) {
            if (q) { if (s[i] == q) q = 0; }
            else if (s[i] == '"' || s[i] == '\'') q = s[i];
            else if (s[i] == '(') depth++;
            else if (s[i] == ')' && depth) depth--;
            i++;
        }
        int ve = i;
        if (ve - vs > 280) continue;                         /* data: адреса и прочее длинное — пропускаем */
        int o = 0;
        for (int k = vs; k < ve && o < 299; k++) {           /* убираем комментарии */
            if (k + 1 < ve && s[k] == '/' && s[k + 1] == '*') { k += 2; while (k + 1 < ve && !(s[k] == '*' && s[k + 1] == '/')) k++; k++; continue; }
            vbuf[o++] = s[k];
        }
        while (o > 0 && (vbuf[o - 1] == ' ' || vbuf[o - 1] == '\n' || vbuf[o - 1] == '\t' || vbuf[o - 1] == '\r')) o--;
        vbuf[o] = 0;
        int imp = 0;
        if (o >= 10) {
            int b = o - 1;
            while (b > 0 && vbuf[b] != '!') b--;
            if (vbuf[b] == '!' && starts_ci(vbuf + b + 1, "important")) { imp = 1; o = b; while (o > 0 && vbuf[o - 1] == ' ') o--; vbuf[o] = 0; }
        }
        if (ne - ns >= 2 && s[ns] == '-' && s[ns + 1] == '-') {
            int vv = 0;
            while (vbuf[vv] == ' ') vv++;
            pend_var(s + ns, ne - ns, vbuf + vv, o - vv);
            continue;
        }
        if (strstr_c(vbuf, "var(")) { subst_vars(vbuf, o, v2, sizeof(v2)); css_prop(s + ns, ne - ns, v2, imp); }
        else css_prop(s + ns, ne - ns, vbuf, imp);
    }
    return dcount;
}
