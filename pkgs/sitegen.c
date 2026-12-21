/* ruinst: 1.1 | sitegen: ready-made sites - a blog, a wiki and a photo album from plain text files and pictures */
/* rxz */
/* ============================================================
   sitegen — (4.3) готовые сайты из простых файлов.

     sitegen blog      /www/blog:   каждая запись — файл
                       /www/blog/posts/ГГГГ-ММ-ДД-название.txt
                       (первая строка — заголовок, дальше текст;
                       пустая строка — новый абзац)
     sitegen wiki      /www/wiki:   страницы /www/wiki/pages/ИМЯ.txt,
                       [[Другая страница]] — ссылка на неё
     sitegen photos    /www/photos: все .jpg .png .gif .webp папки —
                       альбом с подписями из имени файла
     sitegen all       всё сразу
     sitegen watch     службой: пересобирать каждые 30 секунд,
                       если что-то поменялось

   Открыть: http://АДРЕС/blog/ , /wiki/ , /photos/ .
   Тексты — в UTF-8 (как пишут Блокнот и nano).
   ============================================================ */
#include "srv.h"

static char src[60000], outb[200000], lst[8000];
static int on;
static void o(const char *s) { int l = slen(s); if (on + l < (int)sizeof outb) { memcpy(outb + on, s, l); on += l; } }
static void oc(char c) { if (on < (int)sizeof outb - 1) outb[on++] = c; }
static void esc(const char *s, int l) { for (int i = 0; i < l; i++) { char c = s[i]; if (c == '<') o("&lt;"); else if (c == '>') o("&gt;"); else if (c == '&') o("&amp;"); else if (c == '"') o("&quot;"); else oc(c); } }
static const char *CSS = "<meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><style>"
    "body{font-family:Georgia,serif;max-width:760px;margin:auto;padding:20px;background:#fafaf7;color:#222;line-height:1.6}"
    "a{color:#1a5fb4}h1{font-family:sans-serif}nav{font-family:sans-serif;margin-bottom:20px}.d{color:#888;font-size:90%}"
    ".g{display:flex;flex-wrap:wrap;gap:10px}.g a{width:230px;text-decoration:none;color:#444;font-family:sans-serif;font-size:90%}"
    ".g img{width:230px;height:170px;object-fit:cover;border-radius:6px}article{margin-bottom:40px}</style>";
static void head(const char *title)
{
    on = 0;
    o("<!DOCTYPE html><html><head>"); o(CSS); o("<title>"); esc(title, slen(title)); o("</title></head><body>");
    o("<nav><a href=\"/\">Home</a> · <a href=\"/blog/\">Blog</a> · <a href=\"/wiki/\">Wiki</a> · <a href=\"/photos/\">Photos</a></nav>");
}
static void foot(void) { o("<p class=\"d\">Made with Runix sitegen</p></body></html>\n"); }
static int list_dir(const char *d, char names[][64], int max, const char *ext1, const char *ext2)
{
    int n = f_list(d, lst, sizeof lst - 1), k = 0;
    if (n < 0) return 0;
    lst[n] = 0;
    for (char *p = lst; *p && k < max; ) {
        char *e = p; while (*e && *e != '\n') e++;
        int l = e - p;
        if (l > 0 && l < 63 && p[l - 1] != '/') {
            char nm[64]; memcpy(nm, p, l); nm[l] = 0;
            if (ends(nm, ext1) || (ext2 && ends(nm, ext2))) scpy(names[k++], nm, 64);
        }
        p = *e ? e + 1 : e;
    }
    for (int i = 1; i < k; i++) for (int j = i; j > 0 && sncmp(names[j], names[j - 1], 64) > 0; j--) { char t[64]; scpy(t, names[j], 64); scpy(names[j], names[j - 1], 64); scpy(names[j - 1], t, 64); }   /* новые сверху */
    return k;
}
static void paragraphs(const char *s, int wiki)
{
    o("<p>");
    for (const char *p = s; *p; p++) {
        if (p[0] == '\n' && p[1] == '\n') { o("</p><p>"); while (p[1] == '\n') p++; continue; }
        if (*p == '\r') continue;
        if (wiki && p[0] == '[' && p[1] == '[') {
            const char *e = p + 2; while (*e && *e != ']' && *e != '\n') e++;
            if (e[0] == ']' && e[1] == ']') {
                o("<a href=\""); for (const char *q = p + 2; q < e; q++) oc(*q == ' ' ? '_' : *q); o(".html\">"); esc(p + 2, e - p - 2); o("</a>");
                p = e + 1; continue;
            }
        }
        if (*p == '\n') o("<br>"); else esc(p, 1);
    }
    o("</p>");
}
static int blog(void)
{
    static char names[200][64];
    f_mkdir("/www/blog"); f_mkdir("/www/blog/posts");
    int n = list_dir("/www/blog/posts", names, 200, ".txt", 0);
    if (!n) {
        const char *ex = "Hello from my Runix server!\nThis is the first post. Write new ones as text files in /www/blog/posts\nand type: sitegen blog\n";
        write_file("/www/blog/posts/2026-12-16-hello.txt", ex, slen(ex));
        n = list_dir("/www/blog/posts", names, 200, ".txt", 0);
    }
    head("Blog"); o("<h1>Blog</h1>");
    for (int i = 0; i < n; i++) {
        char path[96]; fmt(path, sizeof path, "/www/blog/posts/%s", names[i]);
        int l = read_file(path, src, sizeof src - 1); if (l < 0) continue; src[l] = 0;
        const char *body = src; while (*body && *body != '\n') body++;
        o("<article><h2>"); esc(src, body - src); o("</h2><div class=\"d\">"); esc(names[i], slen(names[i]) >= 10 ? 10 : slen(names[i])); o("</div>");
        paragraphs(*body ? body + 1 : body, 0); o("</article>");
    }
    foot();
    write_file("/www/blog/index.html", outb, on);
    return n;
}
static int wiki(void)
{
    static char names[200][64];
    f_mkdir("/www/wiki"); f_mkdir("/www/wiki/pages");
    int n = list_dir("/www/wiki/pages", names, 200, ".txt", 0);
    if (!n) {
        const char *ex = "Welcome to the wiki. Pages are text files in /www/wiki/pages.\nA link to another page: [[Server notes]]\n";
        write_file("/www/wiki/pages/Main_page.txt", ex, slen(ex));
        const char *ex2 = "Write here how the server is set up.\nBack to the [[Main page]].\n";
        write_file("/www/wiki/pages/Server_notes.txt", ex2, slen(ex2));
        n = list_dir("/www/wiki/pages", names, 200, ".txt", 0);
    }
    for (int i = 0; i < n; i++) {
        char path[96], title[64]; fmt(path, sizeof path, "/www/wiki/pages/%s", names[i]);
        int l = read_file(path, src, sizeof src - 1); if (l < 0) continue; src[l] = 0;
        scpy(title, names[i], sizeof title); title[slen(title) - 4] = 0;
        for (int k = 0; title[k]; k++) if (title[k] == '_') title[k] = ' ';
        head(title); o("<h1>"); esc(title, slen(title)); o("</h1>"); paragraphs(src, 1);
        o("<p class=\"d\"><a href=\"index.html\">All pages</a></p>"); foot();
        char op[96]; fmt(op, sizeof op, "/www/wiki/%s", names[i]); op[slen(op) - 4] = 0; scpy(op + slen(op), ".html", 6);
        write_file(op, outb, on);
    }
    head("Wiki"); o("<h1>Wiki</h1><ul>");
    for (int i = n - 1; i >= 0; i--) { char t[64]; scpy(t, names[i], 64); t[slen(t) - 4] = 0; o("<li><a href=\""); o(t); o(".html\">"); for (int k = 0; t[k]; k++) if (t[k] == '_') t[k] = ' '; esc(t, slen(t)); o("</a></li>"); }
    o("</ul>"); foot();
    write_file("/www/wiki/index.html", outb, on);
    return n;
}
static int photos(void)
{
    static char names[300][64];
    f_mkdir("/www/photos");
    int n = list_dir("/www/photos", names, 300, ".jpg", ".png");
    int m = list_dir("/www/photos", names + n, 300 - n, ".gif", ".webp"); n += m;
    m = list_dir("/www/photos", names + n, 300 - n, ".jpeg", ".JPG"); n += m;
    head("Photos"); o("<h1>Photos</h1>");
    if (!n) o("<p>Put pictures into /www/photos and type: sitegen photos</p>");
    o("<div class=\"g\">");
    for (int i = 0; i < n; i++) {
        char cap[64]; scpy(cap, names[i], 64);
        for (int k = slen(cap) - 1; k > 0; k--) if (cap[k] == '.') { cap[k] = 0; break; }
        for (int k = 0; cap[k]; k++) if (cap[k] == '_' || cap[k] == '-') cap[k] = ' ';
        o("<a href=\""); o(names[i]); o("\"><img loading=\"lazy\" src=\""); o(names[i]); o("\"><br>"); esc(cap, slen(cap)); o("</a>");
    }
    o("</div>"); foot();
    write_file("/www/photos/index.html", outb, on);
    return n;
}
static u32 stamp(void)                                 /* «что-то поменялось?» — сумма размеров и имён */
{
    u32 h = 0;
    const char *d[3] = { "/www/blog/posts", "/www/wiki/pages", "/www/photos" };
    for (int i = 0; i < 3; i++) { int n = f_list(d[i], lst, sizeof lst - 1); for (int k = 0; k < n; k++) h = h * 31 + (u8)lst[k];
        for (char *p = lst; n > 0 && p < lst + n; ) { char *e = p; while (e < lst + n && *e != '\n') e++; char nm[96]; int l = e - p; if (l > 0 && l < 60) { char t[64]; memcpy(t, p, l); t[l] = 0; fmt(nm, sizeof nm, "%s/%s", d[i], t); u32 sz; if (f_stat(nm, &sz) == 1) h = h * 31 + sz; } p = e + 1; } }
    return h;
}

int main(const char *args)
{
    char w[12]; next_word(args, w, sizeof w);
    char m[100];
    if (!sncmp(w, "blog", 5)) { fmt(m, sizeof m, T("Блог: %d записей -> /blog/\n", "Blog: %d posts -> /blog/\n"), blog()); puts(m); return 0; }
    if (!sncmp(w, "wiki", 5)) { fmt(m, sizeof m, T("Вики: %d страниц -> /wiki/\n", "Wiki: %d pages -> /wiki/\n"), wiki()); puts(m); return 0; }
    if (!sncmp(w, "photos", 7)) { fmt(m, sizeof m, T("Альбом: %d картинок -> /photos/\n", "Album: %d pictures -> /photos/\n"), photos()); puts(m); return 0; }
    if (!sncmp(w, "all", 4)) { blog(); wiki(); photos(); puts(T("Готово: /blog/ /wiki/ /photos/\n", "Done: /blog/ /wiki/ /photos/\n")); return 0; }
    if (!sncmp(w, "watch", 6)) {
        status_draw("sitegen", T("Пересобираю сайты, когда меняются файлы", "Rebuilding the sites when files change"));
        u32 last = 0;
        for (;;) {
            u32 h = stamp();
            if (h != last) { last = h; blog(); wiki(); photos(); status_add(T("пересобрал", "rebuilt")); }
            for (int i = 0; i < 30; i++) { sleep_ms(1000); if (!in_bg() && want_stop()) return 0; }
        }
    }
    puts(T("sitegen blog | wiki | photos | all | watch\n", "sitegen blog | wiki | photos | all | watch\n"));
    return 1;
}
