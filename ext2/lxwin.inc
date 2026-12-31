/* ============================================================
   lxwin.inc — окно Chrome на рабочем столе (часть lxbig.c).

   Chrome умеет работать без экрана и отдавать готовые кадры: каналы 3 и 4
   (--remote-debugging-pipe), сообщения — JSON, в конце каждого — байт 0.
   Мы — экран, мышь и клавиатура: кадр (JPEG) рисуем в окне Runix, щелчки,
   клавиши и адрес отправляем обратно. Полоска с кнопками — наша.

   Сообщения Chrome разбирает его же поток, когда пишет в канал 4 (cw_feed);
   рисует и ловит мышь задача стола (cw_op, номер 126).
   ============================================================ */
#define CW_BAR  (cw_bar())                       /* высота полоски с адресом */
#define CW_ACC  0x300000u                        /* самое длинное сообщение (кадр в base64) */
#define CW_JPG  0x200000u
#define CW_PIX  (1600 * 1000)
#define CW_TABS 8
struct cwtab { char tid[40], sid[40], url[200], title[80]; };
struct cwin {
    struct cwtab tab_[CW_TABS]; int in, id, ntab, cur, win;                  /* in — канал 3 (куда пишем команды) */
    u32 acc_n, skip; u8 *acc, *jpg; volatile u32 jn; int fsid;   /* jn — новый кадр ждёт стола */
    u16 *pix; int pw, ph;                        /* готовая картинка */
    int vw, vh, nw, nh; u32 nt;                  /* размер страницы: какой просили, какой нужен */
    int ox, oy, mx, my, down; u32 mt, ct; int cx, cy, clicks;
    int edit, all, elen; char e[200];            /* строка адреса (наши коды букв) */
    u32 t0, quit, ask, act, shot, shot2; int bye, frames;               /* ask — когда просили картинку (0 — уже пришла) */
    int pick, pnode, pn, psel, ptop; char psid[40], pdir[FS_PATH_MAX]; struct fs_item *pit;   /* выбор файла для сайта */
    char out[2600], s8[2000], s1[2000], a[700], b8[1100], j[2300], p[2340], n1[130], ad[200]; /* черновики: в модуле тесно */
};
static struct cwin *cw;
/* (4.7) сайт отдельным приложением (значки Gemini, ChatGPT, Claude): без полоски с адресом. Только пока это правда он: ушли на другой сайт
   (например, вход в аккаунт) — полоска появляется, человек видит, где он */
static const char *const cw_site[3] = { "https://gemini.google.com/", "https://chatgpt.com/", "https://claude.ai/" }, *const cw_an[3] = { "Gemini", "ChatGPT", "Claude" };
static u8 cw_app;                                /* 0 — просто браузер, иначе номер сайта + 1 */
static int cw_app_of(const char *args) { for (int i = 0; i < 3; i++) if (has(args, cw_site[i])) return i + 1; return 0; }
static int cw_site_i(const char *u) { for (int i = 0; i < 3; i++) if (!strncmp(u, cw_site[i], strlen(cw_site[i]))) return i + 1; return 0; }
static int cw_bar(void)                          /* открыты только сайты-приложения — полоски нет: переключают их значками */
{
    if (!cw_app || cw->edit || !cw->ntab) return 24;
    for (int i = 0; i < cw->ntab; i++) { const char *u = cw->tab_[i].url; if (!cw_site_i(u) && u[0] && strcmp(u, "about:blank")) return 24; }
    return 0;
}
static const char *cw_name(void)                 /* подпись окна — по открытому сайту */
{
    int k = cw->cur >= 0 && cw->cur < cw->ntab ? cw_site_i(cw->tab_[cw->cur].url) : 0;
    if (!k && cw->ntab < 2) k = cw_app;
    return k ? cw_an[k - 1] : !strcmp(base_of(exe), "brave") ? "Brave" : "Chrome";
}
static volatile int cw_in;                       /* стол сейчас внутри */

/* ---------- JSON: ровно столько, сколько нужно ---------- */
static const char *jfind(const char *p, const char *k) { int n = strlen(k); for (; p && *p; p++) if (*p == *k && !strncmp(p, k, n)) return p + n; return 0; }
static int hex4(const char *p) { int v = 0; for (int i = 0; i < 4; i++) { char c = p[i]; int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; if (d < 0) return -1; v = v * 16 + d; } return v; }
static int put8(char *o, u32 c) { if (c < 0x80) { o[0] = c; return 1; } if (c < 0x800) { o[0] = 0xC0 | c >> 6; o[1] = 0x80 | (c & 63); return 2; } o[0] = 0xE0 | c >> 12; o[1] = 0x80 | (c >> 6 & 63); o[2] = 0x80 | (c & 63); return 3; }
/* строка JSON с места p (после кавычки) -> UTF-8 */
static int jstr(const char *p, char *o, int max)
{
    int n = 0;
    while (p && *p && *p != '"' && n < max - 4) {
        if (*p != '\\') { o[n++] = *p++; continue; }
        p++;
        if (*p == 'u') { int c = hex4(p + 1); if (c < 0) break; p += 5; n += put8(o + n, c >= 0xD800 && c < 0xE000 ? '?' : (u32)c); continue; }
        if (!*p) break;
        o[n++] = *p == 'n' ? '\n' : *p == 't' ? '\t' : *p == 'r' ? '\r' : *p; p++;
    }
    o[n] = 0; return n;
}
static int jesc(const char *s, char *o, int max) /* UTF-8 -> внутрь кавычек */
{
    int n = 0;
    for (; *s && n < max - 7; s++) { u8 c = *s; if (c == '"' || c == '\\') { o[n++] = '\\'; o[n++] = c; } else if (c < 32) { ksprintf(o + n, "\\u%04x", c); n += 6; } else o[n++] = c; }
    o[n] = 0; return n;
}

#include "lxdaily.inc"

/* ---------- команды Chrome ---------- */
static void cw_send_id(int id, const char *sid, const char *method, const char *params)
{
    char *b = cw->out; enum { BN = sizeof(cw->out) };
    struct ob *o = &O[cw->in];
    U64 fl = irq_save();
    ksprintf_n(b, BN, "{\"id\":%d,%s%s%s\"method\":\"%s\",\"params\":{%s}}", id, sid ? "\"sessionId\":\"" : "", sid ? sid : "", sid ? "\"," : "", method, params);
    int n = strlen(b) + 1;
    if (n < BN - 1 && RING - (o->wr - o->rd) >= (u32)n) { ring_put(o, b, n); o->gen++; }
    irq_restore(fl);
    poke();
}
static void cw_send(const char *sid, const char *method, const char *params) { cw_send_id(++cw->id + 100, sid, method, params); }
static const char *cw_sid(void) { return cw->cur >= 0 && cw->cur < cw->ntab && cw->tab_[cw->cur].sid[0] ? cw->tab_[cw->cur].sid : 0; }
static void cw_page(const char *method, const char *params) { const char *s = cw_sid(); if (s) cw_send(s, method, params); }
static void cw_show(void)                        /* текущая вкладка: размер и кадры */
{
    char q[160];
    if (!cw_sid() || !cw->vw || cw->quit) return;
    cw->jn = 0;
    cw_send_id(8, cw_sid(), "Browser.getWindowForTarget", "");   /* в ответ — настоящий размер окна: иначе после перехода на другой сайт страница сплющена */
    ksprintf(q, "\"width\":%d,\"height\":%d,\"deviceScaleFactor\":1,\"mobile\":false", cw->vw, cw->vh);
    cw_page("Page.bringToFront", "");
    cw_page("Emulation.setDeviceMetricsOverride", q);
    ksprintf(q, "\"format\":\"jpeg\",\"quality\":85,\"maxWidth\":%d,\"maxHeight\":%d", cw->vw, cw->vh);
    cw_page("Page.stopScreencast", "");
    cw_page("Page.startScreencast", q);
    cw->ask = cw->shot = cw->shot2 = timer_ticks() | 1;
}
/* Окно закрыли. Cookie Chrome пишет на диск раз в 30 секунд, при выходе — не всегда: кто вошёл на сайт и сразу
   закрыл окно, остался бы без входа. Поэтому страницу убираем сразу, а Chrome просим выйти чуть позже. */
static void cw_quit(void)
{
    char q[80]; u32 now = timer_ticks();
    if (cw->quit) return;
    for (int i = 0; i < cw->ntab; i++) if (i != cw->cur) { ksprintf(q, "\"targetId\":\"%s\"", cw->tab_[i].tid); cw_send(0, "Target.closeTarget", q); }
    cw_page("Page.stopScreencast", ""); cw_page("Page.navigate", "\"url\":\"about:blank\"");
    cw->quit = now | 1; cw->bye = 0; cw->down = 0;
    cw_due = (cw->frames && cw->act && cw->act + 31 * TIMER_HZ > now ? cw->act + 31 * TIMER_HZ : now) | 1;
}
static void cw_later(void)                       /* из задач самого Chrome (вызовы ядра) */
{
    U64 fl = irq_save(); int b = cw_due && cw_on && !dying ? ++cw->bye : 0; cw_due = b == 1 ? (timer_ticks() + 40 * TIMER_HZ) | 1 : 0; irq_restore(fl);
    if (b == 1) cw_send(0, "Browser.close", "");
    else if (b == 2) { dying = 1; dcode = 0; poke(); }     /* сам не закрылся */
}
static int cw_back(const char *url)              /* браузер ещё не вышел, а его открывают снова: вернуть окно */
{
    U64 fl = irq_save(); int ok = cw->quit && !cw->bye; if (ok) cw_due = 0; irq_restore(fl);
    if (!ok || !cw_sid()) return 0;
    int w = pwin_ext_open(cw_name(), main_t); if (w < 0) { cw_due = timer_ticks() | 1; return 0; }
    cw->win = w; cw->pw = 0; cw->t0 = timer_ticks(); cw->act = cw->t0; cw->quit = 0;
    cw_page("Page.navigate", url); cw_show();
    return 1;
}

/* ---------- сообщения от Chrome ---------- */
static int cw_tab(const char *tid) { for (int i = 0; i < cw->ntab; i++) if (!strcmp(cw->tab_[i].tid, tid)) return i; return -1; }
static u32 un64(const char *p, u8 *o, u32 max)
{
    u32 n = 0, v = 0; int k = 0;
    for (; *p && *p != '"'; p++) {
        u8 c = *p; int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) continue;
        v = v << 6 | (u32)d;
        if (++k == 4) { if (n + 3 > max) return 0; o[n++] = v >> 16; o[n++] = v >> 8; o[n++] = v; k = 0; v = 0; }
    }
    if (k == 3 && n + 2 <= max) { o[n++] = v >> 10; o[n++] = v >> 2; } else if (k == 2 && n < max) o[n++] = v >> 4;
    return n;
}
static void cw_info(struct cwtab *t, const char *m) { if (!cw->quit) cw->act = timer_ticks(); const char *u = jfind(m, "\"url\":\""), *h = jfind(m, "\"title\":\""); if (u) jstr(u, t->url, sizeof(t->url)); if (h) jstr(h, t->title, sizeof(t->title)); desk_redraw(); }
static void cw_msg(const char *m)
{
    char id[40], q[260];
    if (!strncmp(m, "{\"id\":7,", 8)) {        /* ответ: выделенный текст */
        const char *v = jfind(m, "\"value\":\"");
        if (v && jstr(v, cw->s8, sizeof(cw->s8))) { utf8_to_codes(cw->s8, cw->s1, sizeof(cw->s1)); clip_set(cw->s1, strlen(cw->s1)); }
        return;
    }
    if (!strncmp(m, "{\"id\":8,", 8)) {
        const char *v = jfind(m, "\"windowId\":"); int n = 0; if (!v || !cw->vw) return;
        while (*v >= '0' && *v <= '9') n = n * 10 + *v++ - '0';
        ksprintf(q, "\"windowId\":%d,\"width\":%d,\"height\":%d", n, cw->vw, cw->vh); cw_send(0, "Browser.setContentsSize", q); cw_page("Emulation.clearDeviceMetricsOverride", "");   /* размер теперь настоящий, воображаемый не нужен */
        return;
    }
    if (!strncmp(m, "{\"id\":9,", 8)) {        /* снимок страницы после загрузки */
        const char *d = jfind(m, "\"data\":\""), *w = jfind(m, "\"sessionId\":\"");
        if (!d || !cw_sid() || (w && (jstr(w, id, sizeof(id)), strcmp(id, cw_sid())))) return;
        if (cw->jn) { cw->shot = timer_ticks() | 1; return; }
        u32 n = un64(d, cw->jpg, CW_JPG); if (!n) return;
        cw->fsid = -1; __asm__ volatile("" ::: "memory"); cw->jn = n; desk_redraw();
        return;
    }
    if (strncmp(m, "{\"method\":\"", 11)) return;
    m += 11;
    if (!strncmp(m, "Page.screencastFrame\"", 21)) {
        const char *d = jfind(m, "\"data\":\""), *e = d; if (!d) return;
        while (*e && *e != '"') e++;
        const char *s = jfind(e, "\"sessionId\":"); while (s && *s == '"') s = jfind(s, "\"sessionId\":");
        if (!s) return;
        int f = 0; while (*s >= '0' && *s <= '9') f = f * 10 + *s++ - '0';
        const char *who = jfind(s, "\"sessionId\":\"");
        if (!who || !cw_sid() || !(jstr(who, id, sizeof(id)), !strcmp(id, cw_sid()))) return;
        if (cw->jn) return;                      /* прошлый кадр ещё не показан: Chrome ждёт нашего "принято" */
        u32 n = un64(d, cw->jpg, CW_JPG);
        cw->fsid = f; __asm__ volatile("" ::: "memory"); cw->jn = n ? n : 1;
        desk_redraw();
        return;
    }
    if (!strncmp(m, "Page.loadEventFired\"", 20)) {     /* страница загрузилась: простая страница больше не меняется, и Chrome может не прислать кадр — попросим снимок */
        const char *w = jfind(m, "\"sessionId\":\"");
        if (w && cw_sid() && (jstr(w, id, sizeof(id)), !strcmp(id, cw_sid())) && !cw->quit) cw->shot = cw->shot2 = timer_ticks() | 1;
        return;
    }
    if (!strncmp(m, "Target.targetCreated\"", 21)) {
        const char *t = jfind(m, "\"targetId\":\"");
        if (!t || !jfind(m, "\"type\":\"page\"")) return;
        jstr(t, id, sizeof(id));
        ksprintf(q, "\"targetId\":\"%s\",\"flatten\":true", id); cw_send(0, "Target.attachToTarget", q);
        return;
    }
    if (!strncmp(m, "Target.attachedToTarget\"", 24)) {
        const char *s = jfind(m, "\"sessionId\":\""), *t = jfind(m, "\"targetId\":\"");
        if (!s || !t || !jfind(m, "\"type\":\"page\"") || cw->ntab >= CW_TABS) return;
        jstr(t, id, sizeof(id)); if (cw_tab(id) >= 0) return;
        struct cwtab *b = &cw->tab_[cw->ntab]; memset(b, 0, sizeof(*b));
        memcpy(b->tid, id, sizeof(id)); jstr(s, b->sid, sizeof(b->sid)); cw_info(b, m);
        cw->cur = cw->ntab++;
        cw_page("Page.enable", ""); cw_page("Page.setInterceptFileChooserDialog", "\"enabled\":true"); cw_show();
        return;
    }
    if (!strncmp(m, "Target.targetInfoChanged\"", 25)) { const char *t = jfind(m, "\"targetId\":\""); if (t) { jstr(t, id, sizeof(id)); int i = cw_tab(id); if (i >= 0) cw_info(&cw->tab_[i], m); } return; }
    if (!strncmp(m, "Target.targetDestroyed\"", 23)) {
        const char *t = jfind(m, "\"targetId\":\""); if (!t) return;
        jstr(t, id, sizeof(id)); int i = cw_tab(id); if (i < 0) return;
        U64 fl = irq_save(); for (int k = i; k < cw->ntab - 1; k++) cw->tab_[k] = cw->tab_[k + 1]; cw->ntab--; if (cw->cur >= i && cw->cur) cw->cur--; irq_restore(fl);
        if (cw->ntab) cw_show(); else if (!cw->quit) pwin_ext_bye(cw->win);
        desk_redraw(); return;
    }
    if (!strncmp(m, "Browser.downloadWillBegin\"", 26)) { dl_begin(m); return; }
    if (!strncmp(m, "Browser.downloadProgress\"", 25)) { dl_done(m); return; }
    if (!strncmp(m, "Page.fileChooserOpened\"", 23)) {   /* сайт просит файл — список в окне */
        const char *w = jfind(m, "\"sessionId\":\""), *b = jfind(m, "\"backendNodeId\":"); if (!w || !b) return;
        jstr(w, cw->psid, sizeof(cw->psid)); cw->pnode = 0; while (*b >= '0' && *b <= '9') cw->pnode = cw->pnode * 10 + *b++ - '0';
        cw->pick = 1; cw->pn = -1; desk_redraw(); return;
    }
    if (!strncmp(m, "Page.javascriptDialogOpening\"", 29)) {   /* alert — показать; на вопросы сайта отвечаем "нет" */
        const char *t = jfind(m, "\"message\":\""), *w = jfind(m, "\"sessionId\":\""); if (t) { jstr(t, q, 120); utf8_to_codes(q, cw->n1, sizeof(cw->n1)); notify(cw->n1); }
        if (w) { jstr(w, id, sizeof(id)); cw_send(id, "Page.handleJavaScriptDialog", jfind(m, "\"type\":\"alert\"") || jfind(m, "\"type\":\"beforeunload\"") ? "\"accept\":true" : "\"accept\":false"); }
    }
}
/* Chrome пишет в канал 4 (зовёт lwrite; пишет один поток) */
static void cw_feed(const u8 *b, U64 n)
{
    while (n && cw_on) {
        U64 k = 0; while (k < n && b[k]) k++;
        if (cw->acc_n + k < CW_ACC) { memcpy(cw->acc + cw->acc_n, b, k); cw->acc_n += k; } else cw->skip = 1;
        if (k == n) return;
        cw->acc[cw->acc_n] = 0;
        if (!cw->skip) cw_msg((char *)cw->acc);
        cw->acc_n = cw->skip = 0;
        b += k + 1; n -= k + 1;
    }
}

/* ---------- выбор файла (задача стола) ---------- */
#define PICK_MAX 300
#define PICK_H   16
static void pick_list(void)
{
    u32 z; char d[FS_PATH_MAX];
    if (!cw->pdir[0]) { dl_dir(d); ksprintf(cw->pdir, "%s", fs_stat(d, &z) == 2 ? d : "/"); }
    int n = fs_list(cw->pdir, cw->pit, PICK_MAX); if (n < 0) n = 0;
    cw->pn = n > PICK_MAX ? PICK_MAX : n; cw->psel = cw->ptop = 0;
}
static void pick_end(const char *path)           /* 0 — передумали */
{
    static char q[700], j[600]; cw->pick = 0;
    if (path) {
        int i = ngiven++ % 4; given[i].l[0] = 0; ksprintf(given[i].r, "%s", path); runix_to_utf8(path, q, 256); ksprintf(given[i].l, "%s", q);
        jesc(given[i].l, j, sizeof(j)); ksprintf_n(q, sizeof(q), "\"files\":[\"%s\"],\"backendNodeId\":%d", j, cw->pnode); cw_send(cw->psid, "DOM.setFileInputFiles", q);
    }
    desk_redraw();
}
static void pick_go(int i)                       /* строка 0 — на папку вверх */
{
    char p[FS_PATH_MAX * 2]; int root = !cw->pdir[1];
    if (i == 0) { int l = strlen(cw->pdir); while (l > 1 && cw->pdir[l - 1] != '/') l--; if (l > 1) l--; cw->pdir[l ? l : 1] = 0; pick_list(); desk_redraw(); return; }
    if (i < 1 || i > cw->pn) return;
    ksprintf(p, "%s/%s", root ? "" : cw->pdir, cw->pit[i - 1].name); if (strlen(p) >= FS_PATH_MAX) return;
    if (cw->pit[i - 1].is_dir) { ksprintf(cw->pdir, "%s", p); pick_list(); desk_redraw(); } else pick_end(p);
}
static void pick_draw(int x, int y, int w, int h)
{
    char s[80]; int rows = (h - 44) / PICK_H;
    if (cw->pn < 0) pick_list();
    if (rows < 1) return;
    if (cw->psel < cw->ptop) cw->ptop = cw->psel;
    if (cw->psel >= cw->ptop + rows) cw->ptop = cw->psel - rows + 1;
    gfx_rect(x, y, w, h, WHITE);
    gfx_text(x + 8, y + 6, T("Choose a file to send to the site"), BLACK); gfx_text_fit(x + 8, y + 22, cw->pdir, COLOR_GREY + 24, w - 100, 0);
    gfx_button(x + w - 84, y + 4, 76, 16, T("Cancel"), RED);
    for (int r = 0; r < rows && r + cw->ptop <= cw->pn; r++) {
        int i = r + cw->ptop, yy = y + 40 + r * PICK_H; struct fs_item *f = &cw->pit[i ? i - 1 : 0];
        if (i == cw->psel) gfx_rect(x + 4, yy, w - 8, PICK_H, rgb_color(190, 215, 250));
        gfx_text_fit(x + 10, yy + 4, i ? f->name : "..", i && !f->is_dir ? BLACK : BLUE, w - 110, 0);
        if (i && !f->is_dir) { ksprintf(s, "%u KB", (f->size + 1023) >> 10); gfx_text_fit(x + w - 90, yy + 4, s, COLOR_GREY + 24, 82, 0); }
    }
}
static void pick_click(int x, int y) { if (y < 22 && x >= cw->vw - 84) pick_end(0); else if (y >= 40) { cw->psel = cw->ptop + (y - 40) / PICK_H; if (cw->psel > cw->pn) cw->psel = cw->pn; pick_go(cw->psel); } }
static void pick_key(int k)
{
    if (k == KEY_ESC) { pick_end(0); return; }
    if (k == '\n' || k == '\r') { pick_go(cw->psel); return; }
    int d = k == KEY_UP ? -1 : k == KEY_DOWN ? 1 : k == KEY_WHEEL_UP ? -3 : k == KEY_WHEEL_DOWN ? 3 : 0;
    cw->psel += d; if (cw->psel > cw->pn) cw->psel = cw->pn; if (cw->psel < 0) cw->psel = 0;
    desk_redraw();
}

/* ---------- окно (задача стола) ---------- */
static void cw_go(void)                          /* Enter в строке адреса */
{
    static char u8s[600], u[1300]; int n = 0;
    runix_to_utf8(cw->e, u8s, sizeof(u8s));
    int dot = 0, sp = 0; for (char *p = cw->e; *p; p++) { dot |= *p == '.'; sp |= *p == ' '; }
    if (!u8s[0]) return;
    if (has(u8s, "://") || !strncmp(u8s, "about:", 6) || !strncmp(u8s, "chrome:", 7)) n = 0;
    else if (dot && !sp) { ksprintf(u, "https://"); n = 8; }
    else { ksprintf(u, "https://www.google.com/search?q="); n = strlen(u); for (char *p = u8s; *p && n < 1200; p++) { u8 c = *p; if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z')) u[n++] = c; else { ksprintf(u + n, "%%%02x", c); n += 3; } } u[n] = 0; u8s[0] = 0; }
    ksprintf_n(u + n, sizeof(u) - n, "%s", u8s);
    static char j[1400], q[1500]; jesc(u, j, sizeof(j)); ksprintf_n(q, sizeof(q), "\"url\":\"%s\"", j);
    cw->edit = 0; cw_page("Page.navigate", q);
}
static void cw_key(int k)
{
    char q[200], t[16]; k &= 0xFF;
    if (cw->pick) { pick_key(k); return; }
    if (k == 12) { cw->edit = cw->all = 1; cw->elen = 0; if (cw_sid()) { utf8_to_codes(cw->tab_[cw->cur].url, cw->e, sizeof(cw->e)); cw->elen = strlen(cw->e); } desk_redraw(); return; }   /* Ctrl+L */
    if (k == 20) { cw_send(0, "Target.createTarget", "\"url\":\"about:blank\""); return; }                                                                    /* Ctrl+T */
    if (k == 23 && cw->ntab < 2) { pwin_ext_bye(cw->win); return; }
    if (k == 23) { if (cw_sid()) { ksprintf(q, "\"targetId\":\"%s\"", cw->tab_[cw->cur].tid); cw_send(0, "Target.closeTarget", q); } return; }                 /* Ctrl+W */
    if (k == 18) { cw_page("Page.reload", ""); return; }                                                                                                      /* Ctrl+R */
    if (cw->edit) {
        if (k == '\n' || k == '\r') cw_go();
        else if (k == KEY_ESC) cw->edit = 0;
        else if (k == '\b' || k == KEY_DELETE) { if (cw->all) cw->elen = 0; else if (cw->elen) cw->elen--; cw->e[cw->elen] = 0; }
        else if (k == 22) { int n = 0; const char *c = clip_text(&n); if (cw->all) cw->elen = 0; for (int i = 0; c && i < n && c[i] != '\n' && cw->elen < 198; i++) cw->e[cw->elen++] = c[i]; cw->e[cw->elen] = 0; }
        else if (k >= 32 && (k < 0x80 || k >= 0xA0) && k != 127) { if (cw->all) cw->elen = 0; if (cw->elen < 198) cw->e[cw->elen++] = k; cw->e[cw->elen] = 0; }
        cw->all = 0; desk_redraw(); return;
    }
    if (k == KEY_WHEEL_UP || k == KEY_WHEEL_DOWN) { ksprintf(q, "\"type\":\"mouseWheel\",\"x\":%d,\"y\":%d,\"deltaX\":0,\"deltaY\":%d", cw->mx, cw->my, k == KEY_WHEEL_UP ? -120 : 120); cw_page("Input.dispatchMouseEvent", q); return; }
    if (k == 3 || k == 24) {                                /* Ctrl+C: спросить у страницы, что выделено */
        const char *s = cw_sid(); if (!s) return;
        char b[420]; ksprintf(b, "{\"id\":7,\"sessionId\":\"%s\",\"method\":\"Runtime.evaluate\",\"params\":{\"expression\":\"(()=>{let a=document.activeElement,s=String(getSelection());if(a&&a.type!='password'&&a.selectionEnd>a.selectionStart)s=a.value.slice(a.selectionStart,a.selectionEnd);%sreturn s.slice(0,1900)})()\"}}", s, k == 24 ? "document.execCommand('delete');" : "");
        U64 fl = irq_save(); struct ob *o = &O[cw->in]; if (RING - (o->wr - o->rd) > 500) ring_put(o, b, strlen(b) + 1); irq_restore(fl); poke(); return;
    }
    if (k == 22) {
        int n = 0; const char *c = clip_text(&n); if (!c || n <= 0) return;
        for (; n > 0; c += 690, n -= 690) { int n_ = n > 690 ? 690 : n; memcpy(cw->a, c, n_); cw->a[n_] = 0; runix_to_utf8(cw->a, cw->b8, sizeof(cw->b8)); jesc(cw->b8, cw->j, sizeof(cw->j)); ksprintf(cw->p, "\"text\":\"%s\"", cw->j); cw_page("Input.insertText", cw->p); } return;
    }
    if (k == 1) { cw_page("Input.dispatchKeyEvent", "\"type\":\"rawKeyDown\",\"modifiers\":2,\"windowsVirtualKeyCode\":65,\"code\":\"KeyA\",\"key\":\"a\",\"commands\":[\"selectAll\"]"); return; }
    static const struct { u8 k, vk; char n[11]; } sp[] = { { KEY_UP, 38, "ArrowUp" }, { KEY_DOWN, 40, "ArrowDown" }, { KEY_LEFT, 37, "ArrowLeft" }, { KEY_RIGHT, 39, "ArrowRight" }, { KEY_HOME, 36, "Home" }, { KEY_END, 35, "End" }, { KEY_DELETE, 46, "Delete" }, { KEY_PGUP, 33, "PageUp" }, { KEY_PGDN, 34, "PageDown" }, { KEY_ESC, 27, "Escape" }, { '\b', 8, "Backspace" }, { '\t', 9, "Tab" }, { '\n', 13, "Enter" } };
    for (u32 i = 0; i < sizeof(sp) / sizeof(sp[0]); i++) if (sp[i].k == k) {
        for (int up = 0; up < 2; up++) { ksprintf(q, "\"type\":\"%s\",\"windowsVirtualKeyCode\":%d,\"key\":\"%s\",\"code\":\"%s\"%s", up ? "keyUp" : k == '\n' ? "keyDown" : "rawKeyDown", sp[i].vk, sp[i].n, sp[i].n, k == '\n' && !up ? ",\"text\":\"\\r\"" : ""); cw_page("Input.dispatchKeyEvent", q); }
        return;
    }
    if (k < 32 || k == 127 || (k >= 0x80 && k < 0xA0)) return;
    int c = k < 128 ? k : code_to_cp(k); if (c <= 0) return;
    char r[5]; r[put8(r, (u32)c)] = 0; jesc(r, t, sizeof(t));
    int vk = c >= 'a' && c <= 'z' ? c - 32 : (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' ' ? c : 0;
    ksprintf(q, "\"type\":\"keyDown\",\"windowsVirtualKeyCode\":%d,\"text\":\"%s\",\"key\":\"%s\"", vk, t, t); cw_page("Input.dispatchKeyEvent", q);
    ksprintf(q, "\"type\":\"keyUp\",\"windowsVirtualKeyCode\":%d,\"key\":\"%s\"", vk, t); cw_page("Input.dispatchKeyEvent", q);
}
static void cw_mouse(const char *type, int btn)
{
    char q[160]; ksprintf(q, "\"type\":\"%s\",\"x\":%d,\"y\":%d,\"button\":\"%s\",\"buttons\":%d,\"clickCount\":%d", type, cw->mx, cw->my, btn ? "left" : "none", cw->down, btn ? cw->clicks : 0);
    cw_page("Input.dispatchMouseEvent", q);
}
static void cw_click(int x, int y)
{
    if (cw->pick && y >= CW_BAR) { pick_click(x, y - CW_BAR); return; }
    if (y >= CW_BAR) {
        cw->edit = 0; cw->mx = x; cw->my = y - CW_BAR;
        int dx = x - cw->cx, dy = cw->my - cw->cy;
        cw->clicks = timer_ticks() - cw->ct < TIMER_HZ * 2 / 5 && dx * dx + dy * dy < 25 && cw->clicks < 3 ? cw->clicks + 1 : 1;
        cw->ct = timer_ticks(); cw->cx = x; cw->cy = cw->my;
        cw_mouse("mouseMoved", 0); cw->down = 1; cw_mouse("mousePressed", 1);
    } else if (x < 26) cw_page("Runtime.evaluate", "\"expression\":\"history.back()\"");
    else if (x < 50) cw_page("Runtime.evaluate", "\"expression\":\"history.forward()\"");
    else if (x < 74) cw_page("Page.reload", "");
    else if (x >= cw->vw - 28) cw_key(20);
    else if (x >= cw->vw - 62) { if (cw->ntab > 1) { cw->cur = (cw->cur + 1) % cw->ntab; cw_show(); } }
    else cw_key(12);
    desk_redraw();
}
static void cw_draw(int x, int y, int w, int h)
{
    char s[120];
    cw->ox = x; cw->oy = y;
    { extern char pwin_title[][24]; const char *nm = cw_name(); if (cw->win >= 0 && strcmp(pwin_title[cw->win], nm)) { ksprintf_n(pwin_title[cw->win], 24, "%s", nm); desk_redraw(); } }
    if (w != cw->nw || h - CW_BAR != cw->nh) { cw->nw = w; cw->nh = h - CW_BAR; cw->nt = timer_ticks(); }
    int bar = CW_BAR; if (bar) {
    gfx_rect(x, y, w, CW_BAR, COLOR_GREY + 56);
    static const char *const bt[] = { "<", ">", "R" };
    for (int i = 0; i < 3; i++) { gfx_rrect(x + 3 + i * 24, y + 3, 21, CW_BAR - 6, 4, WHITE); gfx_text_fit(x + 3 + i * 24, y + 8, bt[i], COLOR_GREY + 16, 21, 1); }
    int aw = w - 74 - 66; if (aw < 20) aw = 20;
    gfx_rrect(x + 76, y + 3, aw, CW_BAR - 6, 4, WHITE);
    if (cw->edit) {
        int k = 0; while (cw->e[k] && gfx_tw(cw->e + k) > aw - 14) k++;
        if (cw->all) gfx_rect(x + 80, y + 6, gfx_tw(cw->e + k) + 2, 12, rgb_color(170, 205, 250));
        gfx_text(x + 81, y + 8, cw->e + k, BLACK);
        if (!cw->all) gfx_rect(x + 82 + gfx_tw(cw->e + k), y + 6, 1, 12, BLACK);
    } else if (cw->cur < cw->ntab) { utf8_to_codes(cw->tab_[cw->cur].url, cw->ad, sizeof(cw->ad)); gfx_text_fit(x + 81, y + 8, cw->ad, COLOR_GREY + 12, aw - 10, 0); }
    ksprintf(s, "%d/%d", cw->ntab ? cw->cur + 1 : 0, cw->ntab); gfx_text_fit(x + w - 62, y + 8, s, COLOR_GREY + 16, 32, 1);
    gfx_rrect(x + w - 27, y + 3, 24, CW_BAR - 6, 4, WHITE); gfx_text_fit(x + w - 27, y + 8, "+", COLOR_GREY + 16, 24, 1);
    }
    y += bar; h -= bar; if (h < 1) return;
    if (cw->pick) { pick_draw(x, y, w, h); return; }
    if (cw->pw) gfx_blit24(cw->pix, (u8 *)(cw->pix + CW_PIX), cw->pw, cw->ph, x, y, w, h);
    else {
        gfx_rect(x, y, w, h, WHITE);
        ksprintf(s, T("The browser is starting: %d s (usually about a minute)"), (timer_ticks() - cw->t0) / TIMER_HZ);
        gfx_text_fit(x, y + h / 2 - 4, s, COLOR_GREY + 20, w, 1);
    }
}
static void cw_tick(void)
{
    static u32 last;
    snd_idle(0);
    u32 now = timer_ticks();
    if (!cw->pw && now - last > TIMER_HZ) { last = now; desk_redraw(); }
    if (cw->quit) return;
    if (cw->nw > 0 && cw->nh > 0 && (cw->nw != cw->vw || cw->nh != cw->vh) && now - cw->nt > TIMER_HZ / 3) {
        cw->vw = cw->nw; cw->vh = cw->nh;
        while (cw->vw * cw->vh > CW_PIX) cw->vh--;
        cw_show();
    }
    if (cw->ask && !cw->quit && now - cw->ask > 3 * TIMER_HZ) {   /* страница нарисовалась раньше, чем начался показ, и больше не меняется: чуть сменить размер — нарисуется снова */
        char q[100]; ksprintf(q, "\"width\":%d,\"height\":%d,\"deviceScaleFactor\":1,\"mobile\":false", cw->vw, cw->vh - 1);
        cw_page("Emulation.setDeviceMetricsOverride", q); cw_show();
    }
    int due = cw->shot && now - cw->shot > TIMER_HZ / 3, due2 = cw->shot2 && now - cw->shot2 > 3 * TIMER_HZ;
    if (due || due2) { if (due) cw->shot = 0; if (due2) cw->shot2 = 0; if (cw_sid()) cw_send_id(9, cw_sid(), "Page.captureScreenshot", "\"format\":\"jpeg\",\"quality\":85"); }
    if (cw->jn) {
        u8 *rgb; int w = 0, h = 0; const char *er;
        if (cw->jn > 1 && image_decode(cw->jpg, cw->jn, &rgb, &w, &h, &er) && w > 0 && h > 0 && w * h <= CW_PIX) {
            u16 *o = cw->pix; u8 *e = (u8 *)(o + CW_PIX);
            for (int i = w * h; i > 0; i--, rgb += 3) { u32 c = gfx_c24(rgb[0], rgb[1], rgb[2]); *o++ = c; *e++ = c >> 16; }
            static u32 fix_t; static int fix_n; int d = h * cw->vw - cw->vh * w; if (d < 0) d = -d;   /* (4.7) вкладку показали снова, а страница другой высоты (была бы вытянута): сказать размер ещё раз */
            if (d * 40 / cw->vw < cw->vh) fix_n = 0;
            else if (fix_n < 4 && now - fix_t > TIMER_HZ) {
                char q[100]; fix_n++; fix_t = now; ksprintf(q, "\"width\":%d,\"height\":%d,\"deviceScaleFactor\":1,\"mobile\":false", cw->vw, cw->vh);
                cw_page("Emulation.setDeviceMetricsOverride", q); cw->shot = now | 1;
            }
            cw->pw = w; cw->ph = h; cw->ask = 0; if (!cw->frames++) { char m[60]; ksprintf(m, "linux: first picture in the window, %d s", (now - cw->t0) / TIMER_HZ); klog(m); }
        }
        char q[40]; ksprintf(q, "\"sessionId\":%d", cw->fsid);
        int ack = cw->fsid >= 0; cw->jn = 0; if (ack) cw_page("Page.screencastFrameAck", q);
        desk_redraw();
    }
    int mx, my, b; mouse_get(&mx, &my, &b); mx -= cw->ox; my -= cw->oy + CW_BAR;
    if (cw->down && !(b & 1)) { cw->mx = mx; cw->my = my; cw->down = 0; cw_mouse("mouseReleased", 1); return; }
    if ((mx != cw->mx || my != cw->my) && now - cw->mt >= TIMER_HZ / 20 && desk_top_app() == APP_PROG0 + cw->win && !cw->pick && (cw->down || (mx >= 0 && my >= 0 && mx < cw->vw && my < cw->vh))) {
        cw->mt = now; cw->mx = mx; cw->my = my; cw_mouse("mouseMoved", cw->down);
    }
}
/* 126: n — что: 0 рисовать, 1 щелчок, 2 клавиша, 3 каждый круг стола, 4 окно закрыли, 5 программу просят убить */
static int cw_op(int n, int *a)
{
    if (n == 9) return cw_on && snd_heard && timer_ticks() - snd_heard < 5 * TIMER_HZ ? 2 : 1;   /* играет видео или музыка: заставка не нужна */
    if (n == 8) return cw_on ? cw->quit ? 3 : 2 : 1;      /* есть ли окно; 3 — закрыто, но браузер ещё дописывает своё */
    if (n == 7) { if (!cw_on) return 0; static char u[300], j[700], q[760]; ksprintf_n(u, sizeof(u), "%s", (char *)a); jesc(u, j, sizeof(j)); ksprintf_n(q, sizeof(q), "\"url\":\"%s\"", j); int k = cw_site_i(u);
        if (cw->quit) cw_app = k;
        for (int i = 0; k && !cw->quit && i < cw->ntab; i++) if (cw_site_i(cw->tab_[i].url) == k) { cw->cur = i; cw_show(); desk_redraw(); return 1; }   /* уже открыт — показать его */
        if (cw->quit) return cw_back(q); cw_send(0, "Target.createTarget", q); return 1; }   /* сайт — в новой вкладке */
    if (n == 5) { if (!lx_on[main_t] || dying) return 0; cw_die = 1; dying = 1; dcode = 137; poke(); lx_stop(main_t); return 1; }
    if (n == 6) { if (!lx_on[main_t] || dying) return 0; dying = 1; dcode = -5; poke(); lx_stop(main_t); return 1; }   /* Ctrl+C */
    cw_in = 1; __sync_synchronize();
    if (cw_on) switch (n) {
    case 0: cw_draw(a[0], a[1], a[2], a[3]); break;
    case 1: cw_click(a[0], a[1]); break;
    case 2: cw_key(a[0]); break;
    case 3: cw_tick(); break;
    case 4: cw_quit(); break;
    }
    cw_in = 0;
    return 1;
}
static int cw_start(void)                        /* каналы 3 и 4 и память; 0 — не вышло */
{
    cw = pool_big(sizeof(*cw)); if (!cw) return 0;
    memset(cw, 0, sizeof(*cw));
    cw->acc = pool_big(CW_ACC); cw->jpg = pool_big(CW_JPG); cw->pix = pool_big(CW_PIX * 3); cw->in = ob_new(F_PIPE);
    if (!cw->acc || !cw->jpg || !cw->pix || !cw->in) return 0;
    O[cw->in].r = 1; O[cw->in].w = 1;
    fds[3].kind = F_PIPE; fds[3].obj = cw->in; fds[3].fl = 0;
    fds[4].kind = F_CDP; fds[4].wr = 1; fds[4].fl = 1;
    cw->t0 = timer_ticks(); cw->id = 0; cw_due = 0;
    cw->win = pwin_ext_open(cw_name(), main_t); if (cw->win < 0) return 0;
    cw_on = 1;
    cw->pit = pool_big(PICK_MAX * sizeof(struct fs_item)); if (!cw->pit) return 0;
    file_new(3, "/tmp/d", 0);
    cw_send(0, "Browser.setDownloadBehavior", "\"behavior\":\"allowAndName\",\"downloadPath\":\"/tmp/d\",\"eventsEnabled\":true");
    cw_send(0, "Target.setDiscoverTargets", "\"discover\":true");
    return 1;
}
static void cw_stop(int code) { if (!cw_on) return; int w = cw->win; cw_on = 0; cw_due = 0; __sync_synchronize(); while (cw_in) sleep_ms(1); pwin_ext_end(w, code); }
