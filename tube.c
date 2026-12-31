/* ============================================================
   tube.c — окно "YouTube" (модуль /sys/ext.bin).
   (4.4) Раньше здесь был поиск по PeerTube; теперь только YouTube:
   поиск и рубрики — страница результатов youtube.com (данные
   ytInitialData), превью — i.ytimg.com, а смотреть — настоящий
   встроенный плеер YouTube (www.youtube.com/embed/ID) в браузере:
   Runix сам проходит проверку и играет поток (web.c, video.c).

   Пиши слова — Enter — поиск. Стрелки — выбрать, Enter или
   щелчок — смотреть. Ctrl+Y — открыть на Mac. Esc — закрыть.
   ============================================================ */
#include "runix.h"

int code_to_cp(int code);                       /* cyr.c: наш код буквы -> Юникод */
const char *web_fetch_error(void);              /* web.c: почему не скачалось */

#define NRES 24
struct tres { char title[96], who[64], uuid[16], thumb[80]; int dur; char meta[40]; };
#define res ((struct tres *)0x6FA4000)                /* (4.1) 24 ролика: в свободной памяти — модулю не хватало места */
/* ---------- превью: задача "tubethumb" качает JPEG, рисование распаковывает (по одной) ----------
   Память — свободный промежуток 109..111 МБ: один буфер под JPEG (до 1 МБ: бывают большие)
   и готовые 64x36. Качаем по одной: скачали — ждём, пока окно распакует, потом следующую */
#define TH_RAW(i)  ((u8 *)0x6D00000)
#define TH_RAW_MAX 0x100000
#define TH_PIX(i)  ((u16 *)0x6F00000 + (i) * 96 * 54)   /* (4.3) 96x54: 24 штуки до 0x6F3CC00 (дальше — подписи видео 0x6F40000) */
#define TH_W 96
#define TH_H 54
static volatile int th_st[NRES], th_len[NRES], th_gen, th_running;   /* 0 нет, 1 качаем, 2 скачано, 3 готово, -1 не вышло */
int image_decode(const u8 *data, int len, u8 **rgb, int *w, int *h, const char **err);
static int nres, sel = -1, top;
static char query[64], last_q[64], status[100];
static int qlen, ww = 520, wh = 340;


/* ---------- JSON: строка -> наши коды букв ---------- */
static const char *jskip_ws(const char *p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }
/* строка JSON -> наши коды букв (для экрана) или UTF-8 (для адресов) */
static void jstr(const char *v, char *out, int max, int utf8)
{
    int n = 0;
    out[0] = 0;
    if (!v) return;
    v = jskip_ws(v);
    if (*v != '"') return;
    v++;
    while (*v && *v != '"' && n < max - 4) {
        unsigned cp = (u8)*v++;
        if (cp == '\\') {
            char e = *v++;
            if (e == 'n' || e == 't' || e == 'r') cp = utf8 == 2 && e == 'n' ? '\n' : ' ';   /* (4.4) 2 — наши коды, переносы строк оставить */
            else if (e == 'u') {
                cp = 0;
                for (int i = 0; i < 4 && *v; i++) { char c = *v++; cp = cp * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }
                if (cp >= 0xD800 && cp < 0xDC00) { cp = '?'; if (v[0] == '\\' && v[1] == 'u') v += 6; }   /* эмодзи — вопросом */
            } else cp = (u8)e;
        } else if (cp >= 0xC0) {                      /* UTF-8 -> Юникод */
            int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
            cp &= 0x3F >> more;
            while (more-- && (*v & 0xC0) == 0x80) cp = cp << 6 | (*v++ & 0x3F);
        }
        if (utf8 == 1) {
            if (cp < 0x80) out[n++] = cp;
            else if (cp < 0x800) { out[n++] = 0xC0 | cp >> 6; out[n++] = 0x80 | (cp & 63); }
            else { out[n++] = 0xE0 | cp >> 12; out[n++] = 0x80 | (cp >> 6 & 63); out[n++] = 0x80 | (cp & 63); }
        } else {
            int c = cp < 0x80 ? (int)cp : cp_to_code(cp);
            if (c <= 0 || (c == '?' && cp != '?')) { if (n && out[n - 1] != ' ') out[n++] = ' '; continue; }   /* (4.3) эмодзи и прочее — пропускаем */
            out[n++] = c;
        }
    }
    out[n] = 0;
}

static int th_fetch(const char *url, u8 *buf, int max)   /* https://хост/путь -> buf (свои переменные: задача отдельная) */
{
    char host[64], path[200];
    int sec = !memcmp(url, "https://", 8), i = sec ? 8 : !memcmp(url, "http://", 7) ? 7 : -1, h = 0;
    if (i < 0) return -1;
    while (url[i] && url[i] != '/' && url[i] != ':' && h < 63) host[h++] = url[i++];
    host[h] = 0;
    int port = sec ? 443 : 80;
    if (url[i] == ':') { port = 0; i++; while (url[i] >= '0' && url[i] <= '9') port = port * 10 + url[i++] - '0'; }
    ksprintf(path, "%s", url[i] ? url + i : "/");
    u32 ip = (host[0] >= '0' && host[0] <= '9') ? str_to_ip(host) : dns_lookup(host);
    if (!ip) return -1;
    return http_fetch_p(ip, port, host, path, buf, max, sec ? HTTP_TLS : 0, 0);
}
static void th_task(void)
{
    th_running = 1;
    int gen;
again:
    gen = th_gen;
    for (int i = 0; i < nres && gen == th_gen; i++) {
        if (th_st[i] || !res[i].thumb[0]) continue;
        th_st[i] = 1;
        int n = th_fetch(res[i].thumb, TH_RAW(i), TH_RAW_MAX);
        if (gen != th_gen) break;                     /* пока качали — новый поиск */
        if (n > 0) { th_len[i] = n; th_st[i] = 2; } else th_st[i] = -1;
        desk_redraw();
        for (int t = 0; t < 300 && th_st[i] == 2 && gen == th_gen; t++) sleep_ms(20);   /* ждём распаковку (буфер один) */
        if (th_st[i] == 2) th_st[i] = -1;
    }
    if (gen != th_gen) goto again;                    /* список сменился — превью нового */
    th_running = 0;
    task_exit();
}
static void th_decode_one(void)                   /* в окне (задача стола): одна картинка за раз */
{
    for (int i = 0; i < nres; i++) {
        if (th_st[i] != 2) continue;
        u8 *rgb; int w, h; const char *e;
        if (!image_decode(TH_RAW(i), th_len[i], &rgb, &w, &h, &e) || w < 1 || h < 1) { th_st[i] = -1; return; }
        u16 *d = TH_PIX(i);
        for (int y = 0; y < TH_H; y++)                /* заполнить TH_W x TH_H */
            for (int x = 0; x < TH_W; x++) {
                int sx = x * w / TH_W, sy = y * h / TH_H;
                const u8 *p = rgb + (sy * w + sx) * 3;
                d[y * TH_W + x] = rgb_dither(p[0], p[1], p[2], x, y);
            }
        th_st[i] = 3;
        desk_redraw();
        return;
    }
}
static void list_reset(void)
{
    nres = 0; sel = -1; top = 0;
    th_gen++;
    for (int i = 0; i < NRES; i++) th_st[i] = 0;
}

/* ---------- поиск ---------- */
/* ---------- поиск: страница результатов YouTube (данные ytInitialData), превью — i.ytimg.com ---------- */
/* из куска JSON после "videoRenderer": строка в "runs":[{"text":"..."}] или "simpleText":"..." после ключа key */
static void yt_text(const char *e, const char *end, const char *key, char *out, int max)
{
    out[0] = 0;
    const char *k = e;
    int kl = strlen(key);
    while (k < end && memcmp(k, key, kl)) k++;
    if (k >= end) return;
    const char *t = k;
    while (t < end && t < k + 400 && memcmp(t, "\"text\":", 7) && memcmp(t, "\"simpleText\":", 13)) t++;
    if (t >= end || t >= k + 400) return;
    t = *t == '"' && t[1] == 't' ? t + 7 : t + 13;
    jstr(t, out, max, 0);
}
/* (4.7) качает своя задача (окно не замирает), и не страницу в 1,5 МБ, а только сам список — тот же запрос,
   что делает youtube.com. Обрыв Wi-Fi — ещё две попытки. Разбирает ответ окно (yt_parse) */
static volatile int s_run, s_gen, s_len;
static char s_body[1400];
static char w_ver[32];                                /* версия сайта YouTube: берём из его страницы */
static int yt_host_fetch(const char *path, u8 *buf, int max, const char *post, int plen);
static const char *find_s(const char *p, const char *end, const char *w);
#define WBUF     ((u8 *)0x6E00000)                    /* 1 МБ свободной памяти (там раньше качались ролики PeerTube) */
#define WBUF_MAX 0xFA000
static void s_task(void)
{
    static char body[1400];
    int g;
again:
    g = s_gen;
    memcpy(body, s_body, sizeof(body));
    int n = -1;
    for (int k = 0; k < 3 && n <= 0 && g == s_gen; k++) {
        if (k) sleep_ms(1000);
        n = yt_host_fetch("/youtubei/v1/search?prettyPrint=false", WBUF, WBUF_MAX, body, strlen(body));
        if (n > 0 && !find_s((const char *)WBUF, (const char *)WBUF + n, "\"videoRenderer\":{\"videoId\":\"") && k < 2) n = -1;   /* пришла не вся */
    }
    irq_off();
    int same = g == s_gen;
    if (same) { s_len = n > 0 ? n : -1; s_run = 0; }
    irq_on();
    if (!same) goto again;
    desk_redraw();
    task_exit();
}
static void yt_search(void)
{
    char q[400]; int o = 0;
    for (const u8 *c = (const u8 *)query; *c && o < 380; c++) {      /* слова -> строка JSON */
        int cp = *c < 128 ? *c : code_to_cp(*c);
        if (cp < 32 || cp == '"' || cp == '\\' || cp > 126) { ksprintf(q + o, "\\u%04x", cp & 0xFFFF); o += 6; }
        else q[o++] = cp;
    }
    q[o] = 0;
    list_reset();
    memcpy(last_q, query, sizeof(query));
    irq_off();
    ksprintf_n(s_body, sizeof(s_body), "{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"%s\",\"hl\":\"%s\"}},\"query\":\"%s\"}",
             w_ver[0] ? w_ver : "2.20260101.00.00", lang_cur() == 1 ? "ru" : lang_cur() == 2 ? "uk" : "en", q);
    s_gen++; s_len = 0;
    int start = !s_run;
    s_run = 1;
    irq_on();
    ksprintf(status, "%s", T("Searching YouTube..."));
    if (start) task_create("tubesearch", s_task);
    desk_redraw();
}
static void yt_parse(void)                              /* в окне: ответ пришёл */
{
    int n = s_len;
    if (!n) return;
    s_len = 0;
    if (n < 0) { ksprintf(status, "%s %s", T("No answer from YouTube."), T("Press Enter to try again.")); return; }
    u8 *d = WBUF;
    d[n] = 0;
    const char *p = (const char *)d, *endp = (const char *)d + n;
    while (nres < NRES) {
        const char *v = p;
        while (v < endp - 20 && memcmp(v, "\"videoRenderer\":{\"videoId\":\"", 28)) v++;
        if (v >= endp - 20) break;
        const char *next = v + 28;
        while (next < endp - 20 && memcmp(next, "\"videoRenderer\":", 16)) next++;
        char id[16]; int k = 0;
        for (const char *c = v + 28; *c && *c != '"' && k < 15; c++) id[k++] = *c;
        id[k] = 0;
        int dup = 0;
        for (int i = 0; i < nres; i++) if (!strcmp(res[i].uuid, id)) dup = 1;
        if (k == 11 && !dup) {
            memset(&res[nres], 0, sizeof(res[0]));
            ksprintf(res[nres].uuid, "%s", id);
            yt_text(v, next, "\"title\":", res[nres].title, sizeof(res[nres].title));
            yt_text(v, next, "\"ownerText\":", res[nres].who, sizeof(res[nres].who));
            char len[16]; yt_text(v, next, "\"lengthText\":", len, sizeof(len));
            int dur = 0, part = 0;
            for (char *c = len; *c; c++) { if (*c >= '0' && *c <= '9') part = part * 10 + *c - '0'; else if (*c == ':') { dur = dur * 60 + part; part = 0; } }
            res[nres].dur = dur * 60 + part;
            char vc[24], pt[24];
            yt_text(v, next, "\"shortViewCountText\":", vc, sizeof(vc));
            yt_text(v, next, "\"publishedTimeText\":", pt, sizeof(pt));
            ksprintf(res[nres].meta, "%s%s%s", vc, vc[0] && pt[0] ? ", " : "", pt);
            ksprintf(res[nres].thumb, "https://i.ytimg.com/vi/%s/mqdefault.jpg", id);
            if (res[nres].title[0]) nres++;
        }
        p = next;
    }
    if (nres) { sel = 0; ksprintf(status, "%s", T("Enter - watch, Ctrl+Y - open on the Mac")); if (!th_running) task_create("tubethumb", th_task); }
    else ksprintf(status, "%s", T("Nothing found (or YouTube changed its page)."));
}
/* ---------- смотреть: встроенный плеер YouTube в браузере ---------- */
/* ---------- (4.4) страница ролика: описание, комментарии, «Следующее» ----------
   Ролик играет в браузере (настоящий встроенный плеер), а здесь — то, что под ним на youtube.com.
   Страницу ролика (первый мегабайт: там описание, ключ комментариев и похожие ролики) и комментарии
   (открытый запрос youtubei/v1/next) качает своя задача — окно не замирает. */
#define WDESC    ((char *)0x6F90000)                  /* описание: 8 КБ */
#define WCOM     ((char *)0x6F92000)                  /* комментарии: "автор\x01когда\x01текст\0" подряд, 24 КБ */
#define WCOM_MAX 0x6000
#define SRES     ((struct tres *)0x6F98000)           /* список поиска, пока смотрим страницу ролика */
#define HIST_FILE "/var/youtube-history.txt"
static int view;                                      /* 0 список (поиск), 1 страница ролика, 2 история */
static int wtab, wscroll, autonext = 1;               /* вкладка страницы: 0 описание, 1 комментарии, 2 следующее */
static char w_id[16], w_title[96], w_who[64], w_meta[64];
static volatile int w_state, w_ncom, w_gen;           /* w_state: 0 нет, 1 качаем, 2 готово, 3 без комментариев */
static int s_nres, s_sel, s_top;

static const char *find_s(const char *p, const char *end, const char *w)
{
    int l = strlen(w);
    for (; p + l <= end; p++) if (*p == *w && !memcmp(p, w, l)) return p;
    return 0;
}
static int yt_host_fetch(const char *path, u8 *buf, int max, const char *post, int plen)
{
    u32 ip = dns_lookup("www.youtube.com");
    if (!ip) return -1;
    if (post) return http_post_p(ip, 443, "www.youtube.com", path, post, plen, "application/json", buf, max, HTTP_TLS | HTTP_BIG | HTTP_TRUNC);
    return http_fetch_p(ip, 443, "www.youtube.com", path, buf, max, HTTP_TLS | HTTP_BIG | HTTP_TRUNC, 0);
}
static void watch_task(void)
{
    int gen = w_gen;
    char path[80];
    {                                                /* (4.6) сначала видео, описание (страница в 1 МБ) — когда оно пошло или через 12 с */
        extern int yt_autostart; int video_js(int op, int arg);
        for (int i = 0; i < 120 && gen == w_gen && (i < 15 || yt_autostart || !(video_js(0, 0) & 1)); i++) sleep_ms(100);
        if (gen != w_gen) goto out;
    }
    ksprintf(path, "/watch?v=%s&hl=%s", w_id, lang_cur() == 1 ? "ru" : lang_cur() == 2 ? "uk" : "en");
    int n = yt_host_fetch(path, WBUF, WBUF_MAX, 0, 0);
    if (gen != w_gen) goto out;
    if (n <= 0) { w_state = 3; ksprintf(WDESC, "%s", T("No answer from YouTube.")); goto out; }
    WBUF[n] = 0;
    const char *d = (const char *)WBUF, *end = d + n, *p;
    WDESC[0] = 0;
    if ((p = find_s(d, end, "\"shortDescription\":"))) jstr(p + 19, WDESC, 8000, 2);
    if ((p = find_s(d, end, "\"videoDetails\":"))) {
        const char *q;
        if (!w_title[0] && (q = find_s(p, end, "\"title\":"))) jstr(q + 8, w_title, sizeof(w_title), 0);
        if (!w_who[0] && (q = find_s(p, end, "\"author\":"))) jstr(q + 9, w_who, sizeof(w_who), 0);
        if ((q = find_s(p, end, "\"viewCount\":\""))) { char v[24]; jstr(q + 12, v, sizeof(v), 1); ksprintf(w_meta, "%s %s", v, T("views")); }
    }
    if ((p = find_s(d, end, "\"publishDate\":\""))) { char v[24]; jstr(p + 14, v, sizeof(v), 1); v[10] = 0; int l = strlen(w_meta); ksprintf(w_meta + l, "%s%s", l ? ", " : "", v); }
    w_ver[0] = 0;
    if ((p = find_s(d, end, "INNERTUBE_CONTEXT_CLIENT_VERSION\":"))) jstr(p + 34, w_ver, sizeof(w_ver), 1);
    char tok[400]; tok[0] = 0;
    const char *cs = find_s(d, end, "comment-item-section");
    if (cs) {
        const char *b = cs - 6000 > d ? cs - 6000 : d, *t = 0;
        for (const char *q = b; (q = find_s(q, cs, "\"continuationCommand\":{\"token\":")); q++) t = q;
        if (!t) t = find_s(cs, end, "\"continuationCommand\":{\"token\":");
        if (t) jstr(t + 31, tok, sizeof(tok), 1);
    }
    /* «Следующее»: lockupViewModel страницы -> res[] (превью качает tubethumb) */
    int nr = 0;
    struct tres *tmp = (struct tres *)(WBUF + WBUF_MAX + 0x1000);   /* 7 КБ за буфером страницы */
    for (p = find_s(d, end, "\"lockupViewModel\":{"); p && nr < NRES; ) {
        const char *nx = find_s(p + 19, end, "\"lockupViewModel\":{");
        const char *se = nx ? nx : end, *q;
        struct tres *r = &tmp[nr];
        memset(r, 0, sizeof(*r));
        if ((q = find_s(p, se, "\"contentId\":\""))) jstr(q + 12, r->uuid, sizeof(r->uuid), 1);
        if ((q = find_s(p, se, "\"lockupMetadataViewModel\":{\"title\":{\"content\":"))) jstr(q + 46, r->title, sizeof(r->title), 0);
        if ((q = find_s(p, se, "\"metadataParts\":[{\"text\":{\"content\":"))) jstr(q + 36, r->who, sizeof(r->who), 0);
        if (q && (q = find_s(q + 36, se, "\"metadataParts\":[{\"text\":{\"content\":"))) jstr(q + 36, r->meta, sizeof(r->meta), 0);
        if ((q = find_s(p, se, "\"thumbnailBadgeViewModel\":{\"text\":"))) {
            char len[16]; jstr(q + 35, len, sizeof(len), 1);
            int du = 0, part = 0;
            for (char *c = len; *c; c++) { if (*c >= '0' && *c <= '9') part = part * 10 + *c - '0'; else if (*c == ':') { du = du * 60 + part; part = 0; } }
            r->dur = du * 60 + part;
        }
        if (strlen(r->uuid) == 11 && r->title[0] && strcmp(r->uuid, w_id)) { ksprintf(r->thumb, "https://i.ytimg.com/vi/%s/mqdefault.jpg", r->uuid); nr++; }
        p = nx;
    }
    if (gen != w_gen) goto out;
    if (nr && view == 1) {
        th_gen++;                                       /* старые превью больше не нужны */
        for (int i = 0; i < NRES; i++) th_st[i] = 0;
        memcpy(res, tmp, sizeof(tmp[0]) * nr); nres = nr; sel = 0; top = 0;
        if (!th_running) task_create("tubethumb", th_task);
    }
    w_state = 2;
    desk_redraw();
    /* комментарии: тот же запрос, что делает youtube.com, когда листаешь вниз */
    w_ncom = 0;
    if (tok[0] && w_ver[0]) {
        static char body[700];
        ksprintf(body, "{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"%s\",\"hl\":\"%s\"}},\"continuation\":\"%s\"}", w_ver, lang_cur() == 1 ? "ru" : lang_cur() == 2 ? "uk" : "en", tok);
        n = yt_host_fetch("/youtubei/v1/next?prettyPrint=false", WBUF, WBUF_MAX, body, strlen(body));
        if (gen != w_gen) goto out;
        if (n > 0) {
            WBUF[n] = 0; d = (const char *)WBUF; end = d + n;
            int o = 0;
            for (p = find_s(d, end, "\"commentEntityPayload\":"); p && o < WCOM_MAX - 900 && w_ncom < 40; ) {
                const char *nx = find_s(p + 22, end, "\"commentEntityPayload\":"), *se = nx ? nx : end, *q;
                char a[48], t[700], when[32];
                a[0] = t[0] = when[0] = 0;
                if ((q = find_s(p, se, "\"content\":{\"content\":"))) jstr(q + 22, t, sizeof(t), 2);
                if ((q = find_s(p, se, "\"publishedTime\":"))) jstr(q + 16, when, sizeof(when), 0);
                if ((q = find_s(p, se, "\"displayName\":"))) jstr(q + 14, a, sizeof(a), 0);
                if (t[0]) { ksprintf(WCOM + o, "%s\1%s\1%s", a, when, t); o += strlen(WCOM + o) + 1; w_ncom++; }
                p = nx;
            }
            WCOM[o] = 0;
        }
    }
    if (!w_ncom) w_state = 3;
    desk_redraw();
out:
    task_exit();
}

/* история: "ID|название|канал|длина" — новые сверху, до 60 */
static void hist_add(const struct tres *r)
{
    char *t = (char *)WBUF, *o = (char *)WBUF + 0x20000;
    int n = fs_read_file(HIST_FILE, t, 0x1FFFF);
    if (n < 0) n = 0;
    t[n] = 0;
    ksprintf(o, "%s|%s|%s|%d\n", r->uuid, r->title, r->who, r->dur);
    int k = strlen(o), lines = 1;
    for (char *p = t; *p && lines < 60; ) {
        char *e = p; while (*e && *e != '\n') e++;
        if (memcmp(p, r->uuid, 11) && e > p) { memcpy(o + k, p, e - p); k += e - p; o[k++] = '\n'; lines++; }
        p = *e ? e + 1 : e;
    }
    o[k] = 0;
    fs_write_file(HIST_FILE, o, k);
}
static void show_history(void)
{
    char *t = (char *)WBUF;
    int n = fs_read_file(HIST_FILE, t, 0x1FFFF);
    list_reset();
    view = 2;
    if (n <= 0) { ksprintf(status, "%s", T("History is empty: watched videos appear here.")); return; }
    t[n] = 0;
    for (char *p = t; *p && nres < NRES; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char save = *e; *e = 0;
        struct tres *r = &res[nres];
        memset(r, 0, sizeof(*r));
        char *f[4] = { p, 0, 0, 0 }; int nf = 1;
        for (char *c = p; *c && nf < 4; c++) if (*c == '|') { *c = 0; f[nf++] = c + 1; }
        if (nf == 4 && strlen(f[0]) == 11) {
            ksprintf(r->uuid, "%s", f[0]); ksprintf(r->title, "%.95s", f[1]); ksprintf(r->who, "%.63s", f[2]);
            r->dur = atoi(f[3], 0); ksprintf(r->thumb, "https://i.ytimg.com/vi/%s/mqdefault.jpg", r->uuid);
            nres++;
        }
        *e = save;
        p = *e ? e + 1 : e;
    }
    sel = nres ? 0 : -1;
    ksprintf(status, "%s", T("History. Enter - watch, Tab - back to search"));
    if (nres && !th_running) task_create("tubethumb", th_task);
}

static void yt_open_id(const char *id)
{
    static char u[80];
    extern int yt_autostart;
    ksprintf(u, "!https://www.youtube.com/embed/%s", id);   /* (4.4) без autoplay: web.c сам ставит качество и пускает */
    web_set_url(u);                                  /* "!" — в окне браузера на столе */
    yt_autostart = 1;
    desk_open(APP_BROWSER);
}
/* смотреть ролик r: плеер в браузере, здесь — его страница */
static void yt_play(const struct tres *r0)
{
    static struct tres r;
    memcpy(&r, r0, sizeof(r));
    if (mem_total_mb() < 232) { ksprintf(status, "%s", T("The YouTube player needs 256 MB of memory. Ctrl+Y - open on the Mac")); return; }
    if (view == 0) { memcpy(SRES, res, sizeof(res[0]) * nres); s_nres = nres; s_sel = sel; s_top = top; }   /* чтобы вернуться к поиску */
    hist_add(&r);
    ksprintf(w_id, "%s", r.uuid); ksprintf(w_title, "%s", r.title); ksprintf(w_who, "%s", r.who); w_meta[0] = 0;
    WDESC[0] = 0; WCOM[0] = 0; w_ncom = 0; wscroll = 0;
    view = 1; wtab = 0; w_state = 1; w_gen++;
    ksprintf(status, "%s", T("Tab - description / comments / up next, A - autoplay, Backspace - back"));
    task_create("tubewatch", watch_task);
    desk_open(APP_TUBE);                              /* описание и комментарии — в окне YouTube, плеер поверх */
    yt_open_id(r.uuid);
}
static void yt_watch(int i) { if (i >= 0 && i < nres) yt_play(&res[i]); }
static void yt_back(void)                             /* со страницы ролика или истории — к поиску */
{
    w_gen++;
    list_reset();
    view = 0;
    if (s_nres) { memcpy(res, SRES, sizeof(res[0]) * s_nres); nres = s_nres; sel = s_sel; top = s_top; if (!th_running) task_create("tubethumb", th_task); }
    ksprintf(status, "%s", T("Enter - watch, Ctrl+Y - open on the Mac"));
}
/* (4.4) ролик в браузере кончился: следующий из «Следующее» (web.c спрашивает) */
int tube_next_id(char *out)
{
    if (!autonext || view != 1 || w_state < 2 || !nres) return 0;
    int i = 0;
    while (i < nres && !strcmp(res[i].uuid, w_id)) i++;
    if (i >= nres) return 0;
    struct tres r; memcpy(&r, &res[i], sizeof(r));
    yt_play(&r);
    ksprintf(out, "%s", r.uuid);
    return 1;
}
void cmd_youtube(char *a);

static int rows(void) { return (wh - 70) / 62; }
static void fit(char *s, int chars) { if ((int)strlen(s) > chars && chars > 3) { s[chars - 2] = '.'; s[chars - 1] = '.'; s[chars] = 0; } }

/* ---------- (4.3) раздел YouTube — в оформлении YouTube: шапка, поиск, рубрики, превью ---------- */
static const char *const chips[8] = { "Popular", "Music", "Gaming", "Minecraft", "Cartoons", "News", "Sports", "Science" };
static const char *const wchips[4] = { "< Back", "Description", "Comments", "Up next" };
static void ytb(int x, int y, const char *s, u16 c) { gfx_text(x, y, s, c); gfx_text(x + 1, y, s, c); }   /* жирно */
static const char *chip_name(int i) { return view == 1 ? T(wchips[i]) : view == 2 ? (i ? "" : T("< Back")) : T(chips[i]); }
static int nchips(void) { return view == 1 ? 4 : view == 2 ? 1 : 8; }
static int chip_x(int i) { int cx = 8; for (int k = 0; k < i; k++) cx += gfx_tw(chip_name(k)) + 22; return cx; }
static int chip_on(int i) { return view == 1 ? i == wtab + 1 : view == 2 ? 0 : !strcmp(query, T(i ? chips[i] : "popular videos today")); }

/* текст с переносом по словам в ширину cols букв; skip — сколько строк пропустить сверху. Возвращает строк всего */
static int wrap_text(int x, int y, int cols, const char *t, int skip, int maxl, u16 c, int bold)
{
    int line = 0;
    char b[200];
    for (const char *p = t; *p; ) {
        int n = 0, last_sp = -1;
        while (p[n] && p[n] != '\n' && n < cols && n < 190) { if (p[n] == ' ') last_sp = n; n++; }
        int cut = n;
        if (p[n] && p[n] != '\n' && n == cols && last_sp > 0) cut = last_sp;
        if (line >= skip && line - skip < maxl) {
            memcpy(b, p, cut); b[cut] = 0;
            if (bold) ytb(x, y + (line - skip) * 11, b, c); else gfx_text(x, y + (line - skip) * 11, b, c);
        }
        line++;
        p += cut;
        if (*p == ' ' || *p == '\n') p++;
    }
    return line;
}
static int page_lines;                                 /* сколько строк на вкладке (для прокрутки) */
static void watch_draw(int x, int y, int w, int h)
{
    u16 mid = rgb_color(96, 96, 96);
    int cols = (w - 24) / 8, ty = y + 56;
    int tl = wrap_text(x + 12, ty, cols, w_title, 0, 2, BLACK, 1);
    ty += (tl > 2 ? 2 : tl) * 11 + 3;
    char m[140]; ksprintf(m, "%s%s%s", w_who, w_meta[0] ? " - " : "", w_meta); fit(m, cols);
    gfx_text(x + 12, ty, m, mid);
    ty += 14;
    int area = (y + h - 16 - ty) / 11;
    if (area < 1) area = 1;
    if (wtab == 0) {
        if (w_state == 1 && !WDESC[0]) gfx_text(x + 12, ty, T("Loading..."), mid);
        else page_lines = wrap_text(x + 12, ty, cols, WDESC[0] ? WDESC : T("No description."), wscroll, area, BLACK, 0);
    } else if (wtab == 1) {
        if (w_state == 1 || (w_state == 2 && !w_ncom)) { gfx_text(x + 12, ty, T("Loading comments..."), mid); return; }
        if (!w_ncom) { gfx_text(x + 12, ty, T("No comments (or they are turned off)."), mid); return; }
        int line = 0;
        for (const char *c = WCOM; *c; c += strlen(c) + 1) {
            char a[100]; const char *s1 = c; int k = 0;
            while (*s1 && *s1 != 1 && k < 60) a[k++] = *s1++;
            a[k] = 0;
            const char *when = *s1 == 1 ? s1 + 1 : s1, *tx = when;
            while (*tx && *tx != 1) tx++;
            char hd[140]; ksprintf(hd, "%s  %.*s", a, (int)(tx - when), when); fit(hd, cols);
            if (line >= wscroll && line - wscroll < area) ytb(x + 12, ty + (line - wscroll) * 11, hd, mid);
            line++;
            int skip = wscroll > line ? wscroll - line : 0, shown = line >= wscroll ? line - wscroll : 0;
            int n = wrap_text(x + 12, ty + shown * 11, cols, *tx ? tx + 1 : "", skip, area - shown, BLACK, 0);
            line += n + 1;
        }
        page_lines = line;
    }
}
static void yt_draw(int x, int y, int w, int h)
{
    u16 grey = rgb_color(242, 242, 242), mid = rgb_color(96, 96, 96);
    gfx_rect(x, y, w, h, WHITE);
    gfx_rrect(x + 8, y + 8, 22, 15, 4, rgb_color(255, 0, 0));          /* логотип: красная кнопка с белым треугольником */
    for (int r = 0; r < 7; r++) gfx_rect(x + 16, y + 12 + r, r < 4 ? r + 1 : 7 - r, 1, WHITE);
    ytb(x + 34, y + 12, "YouTube", BLACK);
    int hw = gfx_tw(T("History")) + 14;
    int sx = x + 104, sw = w - 104 - 52 - hw - 6;
    gfx_rrect(sx, y + 6, sw + 40, 20, 9, rgb_color(204, 204, 204));     /* строка поиска с кнопкой-лупой */
    gfx_rrect(sx + 1, y + 7, sw - 1, 18, 8, WHITE);
    gfx_rect(sx + sw, y + 7, 39, 18, grey);
    gfx_disc(sx + sw + 18, y + 14, 4, mid); gfx_disc(sx + sw + 18, y + 14, 2, grey);
    gfx_line(sx + sw + 21, y + 17, sx + sw + 25, y + 21, mid);
    char q[80]; ksprintf(q, "%s_", query); fit(q, (sw - 16) / 8);
    gfx_text(sx + 10, y + 12, qlen ? q : T("Search"), qlen ? BLACK : rgb_color(140, 140, 140));
    gfx_rrect(x + w - hw - 6, y + 7, hw, 18, 8, view == 2 ? BLACK : grey);   /* (4.4) история */
    gfx_text(x + w - hw + 1, y + 12, T("History"), view == 2 ? WHITE : BLACK);
    for (int i = 0; i < nchips(); i++) {                               /* рубрики / вкладки страницы ролика */
        int cx = x + chip_x(i), tw = gfx_tw(chip_name(i)) + 16, on = chip_on(i);
        if (cx + tw > x + w) break;
        gfx_rrect(cx, y + 33, tw, 17, 6, on ? BLACK : grey);
        gfx_text(cx + 8, y + 38, chip_name(i), on ? WHITE : BLACK);
    }
    if (view == 1) {
        char a[40]; ksprintf(a, "%s: %s", T("Autoplay"), T(autonext ? "on" : "off"));
        int aw = gfx_tw(a) + 8, ax = x + chip_x(4);
        if (ax + aw < x + w) gfx_text(x + w - aw, y + 38, a, autonext ? rgb_color(204, 0, 0) : mid);
    }
    if (view == 1 && wtab != 2) { watch_draw(x, y, w, h); goto bar; }
    int r0 = y + 56, nrow = rows();
    if (sel >= 0 && sel < top) top = sel;
    if (sel >= top + nrow) top = sel - nrow + 1;
    if (!nres) gfx_text(x + 12, r0 + 10, view == 1 ? T(w_state == 1 ? "Loading..." : "Nothing here.") : T("Type words and press Enter, or pick a topic above."), mid);
    for (int i = 0; i < nrow && top + i < nres; i++) {
        int k = top + i, ry = r0 + i * 62, cols = (w - 130) / 8;
        if (k == sel) gfx_rrect(x + 4, ry - 3, w - 8, 60, 6, grey);
        if (th_st[k] == 3) gfx_blit16(TH_PIX(k), TH_W, TH_H, x + 8, ry, TH_W, TH_H);
        else gfx_rrect(x + 8, ry, TH_W, TH_H, 4, rgb_color(229, 229, 229));
        char t[100], d[16];
        int du = res[k].dur;
        if (!du) ksprintf(d, "LIVE");
        else if (du >= 3600) ksprintf(d, "%d:%d%d:%d%d", du / 3600, du / 60 % 60 / 10, du / 60 % 10, du % 60 / 10, du % 10);
        else ksprintf(d, "%d:%d%d", du / 60, du % 60 / 10, du % 10);
        int dw = gfx_tw(d) + 6;
        gfx_rrect(x + 8 + TH_W - dw - 2, ry + TH_H - 12, dw, 10, 2, du ? BLACK : rgb_color(204, 0, 0));
        gfx_text(x + 8 + TH_W - dw + 1, ry + TH_H - 11, d, WHITE);
        int tx = x + 16 + TH_W;
        ksprintf(t, "%s", res[k].title);
        int l = strlen(t);
        if (l > cols) {                                             /* название — в две строки */
            int cut = cols; while (cut > cols / 2 && t[cut] != ' ') cut--;
            if (t[cut] != ' ') cut = cols;
            char t2[100]; ksprintf(t2, "%s", t + cut + (t[cut] == ' ')); fit(t2, cols);
            t[cut] = 0;
            ytb(tx, ry + 2, t, BLACK); ytb(tx, ry + 12, t2, BLACK);
        } else ytb(tx, ry + 2, t, BLACK);
        ksprintf(t, "%s", res[k].who); fit(t, cols);
        gfx_text(tx, ry + 26, t, mid);
        ksprintf(t, "%s", res[k].meta); fit(t, cols);
        gfx_text(tx, ry + 37, t, mid);
    }
bar:
    gfx_rect(x, y + h - 13, w, 13, grey);
    char s[160]; ksprintf(s, "%s", status); fit(s, (w - 8) / 8);
    gfx_text(x + 4, y + h - 11, s, BLACK);
}
static void yt_run(const char *words)                     /* поиск по словам (наши коды) */
{
    if (!strcmp(words, T(chips[0]))) words = T("popular videos today");   /* «Популярное» — не песни с этим словом в названии */
    ksprintf(query, "%.63s", words); qlen = strlen(query);
    w_gen++; view = 0;
    yt_search();
}
/* (4.3) браузер открыл youtube.com — главная («Популярное») и /results?search_query=СЛОВА — здесь,
   быстро, без тяжёлой страницы. (4.4) /watch?v=ID, youtu.be/ID, /shorts/ID — сразу встроенный плеер.
   Чтобы открыть настоящую страницу в браузере — добавьте к адресу #page. */
int tube_youtube(const char *u)
{
    const char *p = u;
    if (!memcmp(p, "https://", 8)) p += 8; else if (!memcmp(p, "http://", 7)) p += 7; else return 0;
    for (const char *z = u; *z; z++) if (!memcmp(z, "#page", 5)) return 0;
    int be = !memcmp(p, "youtu.be/", 9);
    if (!be) {
        if (!memcmp(p, "www.", 4)) p += 4; else if (!memcmp(p, "m.", 2)) p += 2;
        if (memcmp(p, "youtube.com", 11) || (p[11] && p[11] != '/' && p[11] != '?')) return 0;
        p += 11;
    } else p += 8;
    char raw[128]; int k = 0;
    const char *a = 0;
    if (be) a = p + 1;
    else {
        if (!*p || !strcmp(p, "/") || p[1] == '?' || p[1] == '#') a = "";
        else if (!memcmp(p, "/results?", 9)) { for (const char *z = p; *z; z++) if (!memcmp(z, "search_query=", 13)) { a = z + 13; break; } if (!a) a = ""; }
        else if (!memcmp(p, "/watch?", 7)) { for (const char *z = p; *z; z++) if (!memcmp(z, "v=", 2) && (z[-1] == '?' || z[-1] == '&')) { a = z + 2; break; } }
        else if (!memcmp(p, "/shorts/", 8)) a = p + 8;
        if (!a) return 0;                                   /* каналы и прочее — как обычная страница */
    }
    for (; *a && *a != '&' && *a != '#' && *a != '?' && k < 120; a++) {
        if (*a == '+') raw[k++] = ' ';
        else if (*a == '%' && a[1] && a[2]) { int h1 = a[1] <= '9' ? a[1] - '0' : (a[1] | 32) - 'a' + 10, h2 = a[2] <= '9' ? a[2] - '0' : (a[2] | 32) - 'a' + 10; raw[k++] = (char)(h1 * 16 + h2); a += 2; }
        else raw[k++] = *a;
    }
    raw[k] = 0;
    int vid = be || !memcmp(p, "/watch?", 7) || !memcmp(p, "/shorts/", 8);
    if (vid) {                                          /* ролик: ID — 11 букв и цифр, - и _ */
        int ok = k == 11;
        for (int z = 0; z < k; z++) { char c = raw[z]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) ok = 0; }
        if (!ok) return 0;
        struct tres r; memset(&r, 0, sizeof(r)); ksprintf(r.uuid, "%s", raw);
        yt_play(&r);                                    /* страница ролика — в окне YouTube, плеер — в браузере */
        return 1;
    }
    char w[64]; utf8_to_codes(raw, w, sizeof(w));
    desk_open(APP_TUBE);
    list_reset();
    yt_run(w[0] ? w : T(chips[0]));
    return 1;
}

static void yt_run_first(void) { yt_run(T(chips[0])); }

/* ---------- окно ---------- */
void tube_open(void) { if (!nres && !last_q[0] && view == 0) yt_run_first(); }

void tube_draw(int x, int y, int w, int h)
{
    ww = w; wh = h;
    yt_parse();
    th_decode_one();
    yt_draw(x, y, w, h);
}

static void chip_click(int i)
{
    if (view == 1) { if (i == 0) yt_back(); else { wtab = i - 1; wscroll = 0; } return; }
    if (view == 2) { if (i == 0) yt_back(); return; }
    yt_run(T(chips[i]));
}
void tube_click(int x, int y)
{
    int hw = gfx_tw(T("History")) + 14;
    if (y < 30) {
        if (x >= ww - hw - 6) { if (view == 2) yt_back(); else show_history(); }   /* история */
        else if (x >= ww - 52 - hw - 6 && qlen) { w_gen++; view = 0; yt_search(); }   /* лупа */
    } else if (y < 52) {
        int done = 0;
        for (int i = 0; i < nchips(); i++) if (x >= chip_x(i) && x < chip_x(i) + gfx_tw(chip_name(i)) + 16) { chip_click(i); done = 1; break; }
        if (!done && view == 1 && x > ww - 140) autonext = !autonext;
    } else if (view != 1 || wtab == 2) {
        int i = top + (y - 56) / 62;
        if (i >= 0 && i < nres && i < top + rows()) { sel = i; yt_watch(i); }
    }
    desk_redraw();
}

int tube_key(int k)
{
    if (k == KEY_ESC) return 0;
    int page = view == 1 && wtab != 2;                  /* текст: описание или комментарии */
    if (k == '\n') {
        if (qlen && (strcmp(query, last_q) || (!nres && !s_run) || view != 0)) { w_gen++; view = 0; yt_search(); }
        else if (!page && sel >= 0) yt_watch(sel);
    } else if (k == '\t') {
        if (view == 1) { wtab = (wtab + 1) % 3; wscroll = 0; }
        else if (view == 2) yt_back();
        else show_history();
    }
    else if (page && (k == KEY_UP || k == KEY_DOWN || k == KEY_PGUP || k == KEY_PGDN)) {
        int st = k == KEY_PGUP || k == KEY_PGDN ? 10 : 1;
        wscroll += k == KEY_UP || k == KEY_PGUP ? -st : st;
        if (wscroll > page_lines - 3) wscroll = page_lines - 3;
        if (wscroll < 0) wscroll = 0;
    }
    else if (k == KEY_UP) { if (sel > 0) sel--; }
    else if (k == KEY_DOWN) { if (sel < nres - 1) sel++; }
    else if (k == KEY_PGUP) { sel -= rows(); if (sel < 0) sel = nres ? 0 : -1; }
    else if (k == KEY_PGDN) { sel += rows(); if (sel >= nres) sel = nres - 1; }
    else if (k == 25 && (view == 1 || (sel >= 0 && sel < nres))) {     /* Ctrl+Y — на Mac */
        char l[80]; ksprintf(l, "https://www.youtube.com/watch?v=%s", view == 1 ? w_id : res[sel].uuid); cmd_youtube(l);
        ksprintf(status, "%s", T("Opened on the Mac (if the Runix helper is running there)."));
    }
    else if (k == '\b' && !qlen && view != 0) yt_back();
    else if (k == '\b') { if (qlen) query[--qlen] = 0; }
    else if ((k == 'a' || k == 'A') && view == 1 && !qlen) autonext = !autonext;
    else if (((k >= ' ' && k < 127) || letter_key(k)) && qlen < (int)sizeof(query) - 1) { query[qlen++] = (char)k; query[qlen] = 0; }
    else return 0;
    desk_redraw();
    return 1;
}
