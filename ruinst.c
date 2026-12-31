/* ============================================================
   ruinst.c — менеджер пакетов Runix (как apt в Debian).

   Репозиторий — HTTP-сервер (у нас — папка repo/ на компьютере-
   хозяине, VirtualBox показывает его по адресу 10.0.2.2):
     /index.txt     список: по строке "имя|версия|описание"
     /ИМЯ.bin       сами программы
   Пакет — одна программа; ставится в /bin/ИМЯ.

   Что хранит Runix:
     /var/ruinst/available   последний скачанный список
     /var/ruinst/installed   что установлено: "имя|версия"

   ruinst update | list | search СЛОВО | show ИМЯ |
          install ИМЯ... | remove ИМЯ... | upgrade
   ============================================================ */
#include "runix.h"

#define REPO_PORT 8000
#define AVAILABLE "/var/ruinst/available"
#define INSTALLED "/var/ruinst/installed"
#define MAX_PKGS  256                 /* (3.3) было 64 — в репозитории уже больше */

struct pkg { char name[24], version[12], desc[60], file[40]; int src; };   /* src — из какого источника; file — пакет-файл данных (Freedoom...) */

/* ---------- источники пакетов ----------
   0 — ваш Mac (repo.sh, http://10.0.2.2:8000). Ещё можно добавить
   сайты в интернете, например папку на GitHub:
     ruinst source add https://raw.githubusercontent.com/ИМЯ/РЕПО/main
   Там должны лежать index.txt и ИМЯ.bin — как в папке repo/. */
#define SOURCES "/var/ruinst/sources"
#define MAX_SRC 6
static char srcs[MAX_SRC][120];
static int n_src;

#define TEXT_MAX  0x10000                /* списки пакетов — до 64 КБ текста */
static char *text = (char *)BIG(7);
static struct pkg *const avail = (struct pkg *)(BIG(7) + TEXT_MAX);              /* списки — в большой памяти: модулю тесно */
static struct pkg *const inst = (struct pkg *)(BIG(7) + TEXT_MAX) + MAX_PKGS;
static int n_avail, n_inst;
_Static_assert(TEXT_MAX + 2 * MAX_PKGS * sizeof(struct pkg) <= BIG_SIZE, "ruinst: списки не влезают в BIG(7)");

static u32 repo_ip(void) { return str_to_ip("10.0.2.2"); }

static void say_color(u8 c, const char *s) { shell_set_color(c); kprintf("%s", s); shell_set_color(0); }

/* Строки "a|b|c" -> массив пакетов */
static int parse(const char *src, int len, struct pkg *out)
{
    int n = 0, i = 0;
    while (i < len && n < MAX_PKGS) {
        struct pkg *p = &out[n];
        memset(p, 0, sizeof(*p));
        char sn[4] = { 0 }, f4[48] = { 0 };
        char *fields[5] = { p->name, p->version, p->desc, f4, sn };
        int sizes[5] = { 23, 11, 59, 47, 3 }, f = 0, k = 0;
        for (; i < len && src[i] != '\n'; i++) {
            if (src[i] == '|' && f < 4) { f++; k = 0; continue; }
            if (src[i] != '\r' && k < sizes[f]) fields[f][k++] = src[i];
        }
        i++;
        if (!memcmp(f4, "file=", 5)) ksprintf(p->file, "%s", f4 + 5);   /* "имя|версия|описание|file=ИМЯ|источник" */
        else memcpy(sn, f4, 3);                                          /* старый вид: "имя|версия|описание|источник" */
        p->src = sn[0] >= '0' && sn[0] <= '9' ? sn[0] - '0' : 0;
        if (p->name[0]) n++;
    }
    return n;
}

static void load_sources(void)
{
    n_src = 2;
    ksprintf(srcs[0], "http://10.0.2.2:%d", REPO_PORT);
    ksprintf(srcs[1], "https://runix-os.org/repo");                   /* общий репозиторий Runix в интернете */
    static char b[800];
    int n = fs_read_file(SOURCES, b, sizeof(b) - 1);
    if (n <= 0) return;
    b[n] = 0;
    for (char *p = b; *p && n_src < MAX_SRC; ) {
        char *e = p;
        while (*e && *e != '\n') e++;
        int l = e - p;
        if (l > 8 && l < 119) { memcpy(srcs[n_src], p, l); srcs[n_src][l] = 0; while (l && srcs[n_src][l - 1] == '/') srcs[n_src][--l] = 0; n_src++; }
        p = *e ? e + 1 : e;
    }
}

static void save_sources(void)
{
    static char b[800];
    int n = 0;
    for (int i = 1; i < n_src; i++) { ksprintf(b + n, "%s\n", srcs[i]); n += strlen(b + n); }
    u32 sz;
    if (!fs_stat("/var", &sz)) fs_mkdir("/var");
    if (!fs_stat("/var/ruinst", &sz)) fs_mkdir("/var/ruinst");
    fs_write_file(SOURCES, b, n);
}

/* Скачать файл name из источника s в buf: длина или код ошибки (<0) */
static int starts_with(const char *s, const char *w) { while (*w) if (*s++ != *w++) return 0; return 1; }
static int src_get(int s, const char *name, u8 *buf, int max)
{
    if (s == 0) { char p[48]; ksprintf(p, "/%s", name); return http_get(repo_ip(), REPO_PORT, p, buf, max); }
    char u[180];
    ksprintf(u, "%s/%s", srcs[s], name);
    u8 *d;
    int n = web_fetch_big(u, &d);
    if (n < 0) return -1;
    if (n > max) return -413;
    memcpy(buf, d, n);
    return n;
}

/* кусок файла из источника s (Range): и http, и https; байт или <0. Полный размер — в http_total */
static int src_range(int s, const char *name, u32 off, u8 *buf, int max)
{
    const char *u = srcs[s];
    int tls = !memcmp(u, "https://", 8), i = tls ? 8 : 7, h = 0, port = tls ? 443 : 80;
    char host[64], path[200], range[48];
    while (u[i] && u[i] != '/' && u[i] != ':' && h < 63) host[h++] = u[i++];
    host[h] = 0;
    if (u[i] == ':') { port = 0; i++; while (u[i] >= '0' && u[i] <= '9') port = port * 10 + u[i++] - '0'; }
    ksprintf(path, "%s/%s", u + i, name);
    u32 ip = (host[0] >= '0' && host[0] <= '9') ? str_to_ip(host) : dns_lookup(host);
    if (!ip) return -1;
    ksprintf(range, "bytes=%u-%u", off, off + max - 1);
    return http_fetch_range(ip, port, host, path, range, buf, max, HTTP_BIG | HTTP_TRUNC | (tls ? HTTP_TLS : 0));
}
/* весь файл в память (программы до 12 МБ) — кусками по 256 КБ */
#define BIGDL ((u8 *)0xC00000)
static int src_get_big(int s, const char *name, u8 *buf, int max)
{
    u32 off = 0, total = 0;
    for (;;) {
        int want = max - (int)off < 0x40000 ? max - (int)off : 0x40000;
        if (want <= 0) return -413;
        int n = src_range(s, name, off, buf + off, want);
        if (n <= 0) return off ? (int)off : (n ? n : -1);
        if (!total) total = http_total ? http_total : (u32)n;
        off += n;
        if (off >= total) return off;
    }
}


/* (с 3.3) Честно: хватит ли места на диске и памяти. 0 — не хватает (и сказали, сколько).
   dir — куда пишем: /data, /usb, /mac — свои диски, их место не считаем (запись сама скажет). */
static int room_for(const char *name, const char *dir, u32 bytes)
{
    if (dir && (starts_with(dir, "/data") || starts_with(dir, "/usb") || starts_with(dir, "/mac"))) return 1;
    u32 freeb = fs_free_bytes();
    if (bytes + 4096 <= freeb) return 1;
    kprintf("%s\n", Tt("   Free some space (ruinst remove NAME, trash empty) or install Runix on a hard disk."));
    shell_set_color(LIGHTRED);                          /* главное — последней строкой: её покажет и Магазин */
    kprintf(Tt("E: Not enough disk space for %s: needs %u KB, free %u KB."), name, (bytes + 1023) / 1024, freeb / 1024);
    kprintf("\n");
    shell_set_color(0);
    return 0;
}

/* "RAM 32 MB" в описании пакета — столько памяти ему нужно */
static int room_ram(struct pkg *p)
{
    const char *d = p->desc;
    for (; *d; d++) if (!memcmp(d, "RAM ", 4) && d[4] >= '0' && d[4] <= '9') break;
    if (!*d) return 1;
    u32 need = 0;
    for (d += 4; *d >= '0' && *d <= '9'; d++) need = need * 10 + (*d - '0');
    u32 have = BOOT_MEM_KB / 1024 + 1;
    if (need <= have) return 1;
    shell_set_color(LIGHTRED);
    kprintf(Tt("E: Not enough memory for %s: needs %u MB, this computer has %u MB."), p->name, need, have);
    kprintf("\n");
    shell_set_color(0);
    return 0;
}


/* ---------- (3.3) подписи: SHA256SUMS + SHA256SUMS.sig источника ----------
   Список хешей скачиваем при надобности и держим в памяти (на дискете места мало). */
#define SUMS     ((char *)(BIG(7) + 0x22000))
#define SUMS_MAX 0x7E00
static int sums_src = -1, sums_len, sums_state;
static int looks_like_sums(const char *b, int n)
{
    if (n < 67) return 0;
    for (int i = 0; i < 64; i++) { char c = b[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0; }
    return b[64] == ' ' && b[65] == ' ';
}
/* 1 — у источника подписанный список, и подпись верна; 0 — подписи нет; -1 — подпись НЕверна */
static int load_sums(int s)
{
    if (sums_src == s) return sums_state;
    sums_src = s; sums_len = 0; sums_state = 0;
    int n = src_get(s, "SHA256SUMS", (u8 *)SUMS, SUMS_MAX);
    if (n <= 0 || !looks_like_sums(SUMS, n)) return 0;
    static u8 sig[600];
    int sl = src_get(s, "SHA256SUMS.sig", sig, sizeof sig);
    if (sl <= 0 || !sign_check_store(SUMS, n, sig, sl)) { sums_state = -1; return -1; }
    sums_len = n; sums_state = 1;
    return 1;
}
static int ask_yes(const char *q)                       /* да / нет: на столе — окном, в консоли — y/n */
{
    if (vga_is_graphics()) return desk_confirm(q);
    if (vcs_mode()) { const char *yn[2] = { "No", "Yes" }; return vcs_choose(q, yn, 2, 0) == 1; }   /* (3.3) приставка: джойстиком */
    kprintf("%s (y/n) ", q);
    int k;
    do k = getkey(); while (k != 'y' && k != 'Y' && k != 'n' && k != 'N' && k != '\n' && k != KEY_ESC);
    kprintf("%s\n", k == 'y' || k == 'Y' ? "yes" : "no");
    return k == 'y' || k == 'Y';
}
/* можно ставить? (до скачивания). 1 — подписан или человек согласился */
static int sign_allow(const char *name, int s)
{
    int st = load_sums(s);
    if (st == 1) return 1;
    if (st < 0) {
        say_color(LIGHTRED, Tt("E: The signed list of this source is damaged or forged - not installing."));
        kprintf("\n");
        return 0;
    }
    char q[160];
    ksprintf(q, Tt("%s is NOT signed by Runix: nobody checked it. Install anyway?"), name);
    say_color(YELLOW, "W: ");
    return ask_yes(q);
}
/* файл совпал с подписанным списком? (подписи нет и человек согласился — тоже 1) */
static int sign_matches(const char *file, const u8 *data, int n)
{
    if (sums_state != 1) return 1;
    if (sign_file_ok(SUMS, sums_len, file, data, n)) { kprintf("%s\n", Tt("Signature: OK (signed by Runix).")); return 1; }
    say_color(LIGHTRED, Tt("E: The file does not match the signed list of Runix - someone may have changed it. Not installing."));
    kprintf("\n");
    return 0;
}

/* (4.7) Live CD: на диске в памяти нет места даже для списков — держим их рядом с Руни (runi.c RUNI_RAM), до выключения */
#define RAM_LIST(k) ((char *)0x3A00000 + RUNI_RAM_MAX + (k) * TEXT_MAX)
static int ram_list[2];                                 /* длина: 0 — доступные, 1 — установленные */
static int list_write(int k, int n)
{
    ram_list[k] = 0;
    if (fs_write_file(k ? INSTALLED : AVAILABLE, text, n)) return 1;
    if (!ramdisk_active() || n > TEXT_MAX) return 0;
    memcpy(RAM_LIST(k), text, n);
    ram_list[k] = n;
    return 1;
}
static int list_read(int k)
{
    if (!ram_list[k]) return fs_read_file(k ? INSTALLED : AVAILABLE, text, TEXT_MAX);
    memcpy(text, RAM_LIST(k), ram_list[k]);
    return ram_list[k];
}
static void load_lists(void)
{
    int len = list_read(0);
    n_avail = len > 0 ? parse(text, len, avail) : 0;
    len = list_read(1);
    n_inst = len > 0 ? parse(text, len, inst) : 0;
}

static int save_installed(void)
{
    int n = 0;
    for (int i = 0; i < n_inst; i++) {
        ksprintf(text + n, "%s|%s\n", inst[i].name, inst[i].version);
        n += strlen(text + n);
    }
    return list_write(1, n);
}

static struct pkg *find(struct pkg *list, int n, const char *name)
{
    for (int i = 0; i < n; i++) if (strcmp(list[i].name, name) == 0) return &list[i];
    return 0;
}

static int need_network(void)
{
    if (net_up() || net_init()) return 1;
    say_color(LIGHTRED, "E: No network.\n");
    return 0;
}

static void repo_error(int code)
{
    shell_set_color(LIGHTRED);
    if (code == -1) kprintf("%s\n", Tt("E: Can not reach the repository. Check the internet and try again."));
    else kprintf("E: The repository answered with error %d.\n", -code);
    shell_set_color(0);
}

/* ---------------- команды ---------------- */
static void update(void)
{
    if (!need_network()) return;
    load_sources();
    char *one = (char *)0xC00000 + 0xE00000;            /* 32 КБ (было 8 — почти кончилось): список пакетов (большая рабочая память; модулю тесно) */
    int n = 0, got = 0;
    for (int s = 0; s < n_src; s++) {
        if (s) kprintf("Get:%d %s/index.txt\n", s, srcs[s]);       /* 0 — сборка на Mac рядом (виртуальная машина): нет её — молчим */
        int m = src_get(s, "index.txt", (u8 *)one, 0x7FFF);
        if (m < 0) { if (s) say_color(LIGHTRED, "E: This source does not answer.\n"); continue; }
        {                                               /* (3.3) список подписан? */
            sums_src = -1;
            int st = load_sums(s);
            if (st < 0 || (st == 1 && !sign_file_ok(SUMS, sums_len, "index.txt", (u8 *)one, m))) {
                say_color(LIGHTRED, Tt("E: The list of this source is not signed correctly (forged or damaged) - skipping it."));
                kprintf("\n");
                continue;
            }
            if (st == 1) kprintf("    %s\n", Tt("signed by Runix: OK"));
            else if (s < 2) { say_color(YELLOW, "    "); say_color(YELLOW, Tt("not signed: installing will ask first")); kprintf("\n"); }
        }
        got++;
        for (int i = 0; i < m && n < TEXT_MAX - 200; ) {     /* каждой строке — номер источника */
            int e = i;
            while (e < m && one[e] != '\n') e++;
            int l = e - i;
            if (l > 0 && one[i + l - 1] == '\r') l--;
            if (l > 2) {
                int dup = 0;                                 /* такой пакет уже есть из прошлого источника? */
                int nl = 0;
                while (nl < l && one[i + nl] != '|') nl++;
                for (int q = 0; q + nl < n && !dup; q++)
                    if ((q == 0 || text[q - 1] == '\n') && !memcmp(text + q, one + i, nl) && text[q + nl] == '|') dup = 1;
                if (!dup) { memcpy(text + n, one + i, l); n += l; ksprintf(text + n, "|%d\n", s); n += strlen(text + n); }
            }
            i = e + 1;
        }
    }
    if (!got) { repo_error(-1); return; }
    u32 sz;
    if (!fs_stat("/var", &sz)) fs_mkdir("/var");
    if (!fs_stat("/var/ruinst", &sz)) fs_mkdir("/var/ruinst");
    if (!list_write(0, n)) { say_color(LIGHTRED, "E: Can not save the list.\n"); return; }
    kprintf("Reading package lists... Done\n");
    load_lists();
    int upgradable = 0;
    for (int i = 0; i < n_inst; i++) {
        struct pkg *a = find(avail, n_avail, inst[i].name);
        if (a && strcmp(a->version, inst[i].version) != 0) upgradable++;
    }
    kprintf("%d packages available", n_avail);
    if (upgradable) kprintf(", %d can be upgraded (ruinst upgrade)", upgradable);
    kprintf(".\n");
}

static int need_list(void)
{
    load_lists();
    if (n_avail) return 1;
    if ((net_up() || net_init()) && user_is_admin()) {   /* (4.7) списка ещё нет — скачать самим, а не просить об этом */
        update();
        load_lists();
        if (n_avail) return 1;
    }
    say_color(LIGHTRED, "E: No package list. Run: ruinst update\n");
    return 0;
}

static void print_pkg(struct pkg *p)
{
    struct pkg *i = find(inst, n_inst, p->name);
    say_color(LIGHTGREEN, p->name);
    kprintf("/%s", p->version);
    if (i) say_color(YELLOW, strcmp(i->version, p->version) ? " [installed, upgradable]" : " [installed]");
    kprintf("\n  %s\n", p->desc);
}

static void list(const char *word)
{
    if (!need_list()) return;
    int shown = 0;
    for (int i = 0; i < n_avail; i++) {
        if (word) {                                 /* search: слово в имени или описании */
            int hit = 0, wl = strlen(word);
            for (const char *s = avail[i].name; *s && !hit; s++) hit = !strncmp(s, word, wl);
            for (const char *s = avail[i].desc; *s && !hit; s++) hit = !strncmp(s, word, wl);
            if (!hit) continue;
        }
        print_pkg(&avail[i]);
        shown++;
    }
    if (!shown) kprintf("Nothing found.\n");
}

static void show(const char *name)
{
    if (!need_list()) return;
    struct pkg *p = find(avail, n_avail, name);
    if (!p) { kprintf("E: Unable to locate package %s\n", name); return; }
    struct pkg *i = find(inst, n_inst, name);
    kprintf("Package: %s\nVersion: %s\nInstalled: %s\nDescription: %s\nFile: /bin/%s\n",
            p->name, p->version, i ? i->version : "no", p->desc, p->name);
}

/* Большие браузеры (Firefox, Opera...) написаны для Linux, Windows и
   macOS: им нужны сотни мегабайт и тысячи функций чужой системы.
   Runix — своя система, поэтому вместо них — наш браузер. */
static void data_step(int pc) { kprintf(pc ? "\b\b\b%2d%%" : "%2d%%", pc); }
static int big_browser(const char *name, int ask)
{
    int bv = !strcmp(name, "brave") || !strcmp(name, "brave-browser");
    if (bv || !strcmp(name, "chrome") || !strcmp(name, "google-chrome")) {      /* (4.6) Chrome в Runix работает — если компьютер потянет */
        if (!ask) return 0;
        if (chrome_fit()) {
            if (!user_is_admin()) { say_color(LIGHTRED, Tt("E: Only the administrator can install programs.")); kprintf("\n"); return 1; }
            if (!need_network()) return 1;
            int dm = data_make(0, 0);                 /* (4.7) раздела Data нет, а на диске пропадает место — сделать */
            if (dm) {
                kprintf(Tt("Making the Data disk from the unused space: %d MB (folder /data)..."), dm); kprintf("\n");
                if (!data_make(1, data_step)) { kprintf("\n"); say_color(LIGHTRED, Tt("E: Disk error.")); kprintf("\n"); return 1; }
                kprintf("\b\b\b100%%\n");
            }
            x2(125, bv, 0, 0);
            return 1;
        }
        say_color(YELLOW, "N: ");
#ifdef __x86_64__
        kprintf(Tt("This browser needs %u MB of memory, this computer has %u MB. Runix Web (type web) works here."), CHROME_MB, (1024 + BOOT_MEM_KB) / 1024);
#else
        kprintf(Tt("This browser needs the 64-bit Runix. Runix Web (type web) works here."));
#endif
        kprintf("\n"); return 1;
    }
    static const char *names[] = { "firefox", "chromium", "opera", "edge", "safari", "yandex", "vivaldi", 0 };
    for (int i = 0; names[i]; i++) {
        if (strcmp(name, names[i])) continue;
        say_color(YELLOW, "N: ");
        kprintf("%s can not run on Runix: it is made for Linux, Windows and macOS\n"
                "   and needs hundreds of megabytes and thousands of their functions.\n"
                "   Runix has its own browser - Runix Web: type web, or open Browser\n"
                "   on the desktop. It can search (type words in the address bar),\n"
                "   open https sites, tabs, bookmarks, forms and downloads.\n", name);
        if (!ask) return 1;
        say_color(LIGHTGREEN, "   But Google works in our browser! ");
        kprintf("Open google.com in Runix Web now? (y/n) ");
        int k;
        do k = getkey(); while (k != 'y' && k != 'Y' && k != 'n' && k != 'N' && k != '\n' && k != KEY_ESC);
        if (k != 'y' && k != 'Y') { kprintf("no\n   Later: web google.com (or the Google link on the browser start page)\n"); return 1; }
        kprintf("yes\n");
        if (vga_is_graphics()) { web_set_url("!https://www.google.com/"); desk_open(APP_BROWSER); }   /* стол: окно браузера */
        else { web_set_url("https://www.google.com/"); web_browser(); }                            /* консоль: текстовый браузер */
        return 1;
    }
    return 0;
}

/* (с 3.0) полный перевод lang-XX: маленький файл -> /sys/XX.full */
static int lang_pkg(struct pkg *p, char *dst)
{
    if (memcmp(p->file, "lang-", 5) || strlen(p->file) < 7 || strlen(p->file) > 20) return 0;
    char code[8]; int k = 0;
    for (const char *q = p->file + 5; *q && *q != '.' && k < 7; q++) code[k++] = *q;
    code[k] = 0;
    ksprintf(dst, "/sys/%s.full", code);
    return 1;
}
static int install_file(struct pkg *p, int s)
{
    char ldst[32];
    if (!strcmp(p->file, "runi.net")) {                 /* (с 3.3) Руни: нейросеть -> /sys/runi.net */
        if (!user_is_admin()) { say_color(LIGHTRED, Tt("E: Only the administrator can install Runi.")); kprintf("\n"); return 0; }
        u8 *buf = BIGDL;
        const char *fn = "runi4.net";                   /* (4.7) 5760 нейронов; runi.net (40) — для Runix до 4.7 и старых источников */
        int n = 0;
        for (;;) {                                      /* кусками: сеть больше 256 КБ */
            int k = src_range(s, fn, n, buf + n, 0x40000), total = http_total;
            if (k <= 0) { if (k < 0 || !n) n = k; break; }
            n += k;
            if (k < 0x40000 || n + 0x40000 > RUNI_RAM_MAX || (total && n >= total)) break;
        }
        if (n <= 12 || memcmp(buf, "RXZ1", 4)) n = src_range(s, fn = p->file, 0, buf, 0x40000);
        if (n <= 12 || memcmp(buf, "RXZ1", 4)) { kprintf("\n"); repo_error(n > 0 ? -1 : n ? n : -1); return 0; }
        if (!sign_matches(fn, buf, n)) return 0;
        const char *was = runi_path(), *dst = 0;
        u32 sz, old = 0;
        if (was) fs_stat(was, &old);
        if ((u32)n + 4096 <= fs_free_bytes() + (was && was == runi_places[0] ? old : 0)) dst = runi_places[0];
        for (int i = 1; !dst && runi_places[i]; i++) {   /* системный диск тесен (дискета) — на другой диск */
            char top[8]; memcpy(top, runi_places[i], 5); top[top[4] == '/' ? 4 : 5] = 0;
            if (fs_stat(top, &sz) == 2) dst = runi_places[i];
        }
        if (!dst && runi_ram_put(buf, n)) {              /* (4.7) Live CD */
            kprintf(Tt("Get: %s -> memory (%d KB). This is a Live system: Runi works until you turn the computer off."), fn, (n + 1023) / 1024);
            kprintf("\n");
            return 1;
        }
        if (!dst) { room_for(p->name, "/sys", n > (int)old ? n - old : 0); return 0; }   /* больше некуда: честно сказать, сколько нужно */
        runi_ram_put(0, 0);
        if (was && was != dst) fs_remove(was);
        if (!fs_write_file(dst, buf, n)) { fs_remove(dst); say_color(LIGHTRED, Tt("E: Can not write the file (the disk is full?).")); kprintf("\n"); return 0; }
        kprintf("Get: %s -> %s (%d KB)\n", fn, dst, (n + 1023) / 1024);
        return 1;
    }
    if (!strcmp(p->file, "dict.rxz")) {                /* (4.1) словарь переводчика -> /sys/dict.rxz (или /data, /usb, /mac) */
        u8 *buf = BIGDL;
        u32 off = 0, total = 0;
        for (;;) {
            int n = src_range(s, p->file, off, buf + off, 0x40000);
            if (n <= 0) { kprintf("\n"); repo_error(n ? n : -1); return 0; }
            if (!total) total = http_total ? http_total : (u32)n;
            off += n;
            kprintf("\r  %u / %u KB ", off / 1024, total / 1024);
            if (off >= total || off > 0x300000) break;
        }
        kprintf("\n");
        if (off <= 12 || memcmp(buf, "RXZ1", 4)) { repo_error(-1); return 0; }
        if (!sign_matches(p->file, buf, off)) return 0;
        static const char *const where[] = { "/data/dict.rxz", "/usb/dict.rxz", "/mac/dict.rxz", 0 };
        const char *dst = 0;
        u32 sz, old = 0;
        if (fs_stat("/sys/dict.rxz", &old) != 1) old = 0;
        if (off + 4096 <= fs_free_bytes() + old) dst = "/sys/dict.rxz";
        for (int i = 0; !dst && where[i]; i++) { char top[8]; memcpy(top, where[i], 5); top[top[4] == '/' ? 4 : 5] = 0; if (fs_stat(top, &sz) == 2) dst = where[i]; }
        if (!dst) { room_for(p->name, "/sys", off > old ? off - old : 0); return 0; }
        if (!fs_write_file(dst, buf, off)) { fs_remove(dst); say_color(LIGHTRED, Tt("E: Can not write the file (the disk is full?).")); kprintf("\n"); return 0; }
        kprintf("Get: %s -> %s (%d KB)\n", p->file, dst, (off + 1023) / 1024);
        return 1;
    }
    if (lang_pkg(p, ldst)) {
        u8 *buf = BIGDL;
        int n = src_range(s, p->file, 0, buf, 0x40000);
        if (n <= 12 || memcmp(buf, "RXZ1", 4)) { kprintf("\n"); repo_error(n > 0 ? -1 : n ? n : -1); return 0; }
        if (!sign_matches(p->file, buf, n)) return 0;
        int u = user_is_admin();
        if (!u) { say_color(LIGHTRED, "E: Only the administrator can install translations.\n"); return 0; }
        if (!fs_write_file(ldst, buf, n)) { say_color(LIGHTRED, "E: Can not write the file.\n"); return 0; }
        kprintf("Get: %s -> %s (%d KB)\n", p->file, ldst, n / 1024);
        lang_reload();
        desk_redraw();
        return 1;
    }
    static const char *dirs[] = { "/data", "/usb", "/mac", 0 };
    u32 sz;
    const char *dir = 0;
    for (int i = 0; !dir && dirs[i]; i++) if (fs_stat(dirs[i], &sz) == 2) { dir = dirs[i]; break; }
    if (!dir) {
        say_color(LIGHTRED, "E: This is a big file: it needs a hard disk with a Data partition,\n   a flash drive (/usb) or the Mac shared folder (/mac).\n");
        return 0;
    }
    char dst[80];
    ksprintf(dst, "%s/%s", dir, p->file);
    if (!room_for(p->name, dir, 0)) return 0;
    kprintf("Get: %s/%s -> %s\n", srcs[s], p->file, dst);
    u8 *buf = BIGDL;
    u32 off = 0, total = 0;
    u8 want[32];
    int check = sums_state == 1;
    if (check && !sign_lookup(SUMS, sums_len, p->file, want)) { say_color(LIGHTRED, Tt("E: This file is not in the signed list of Runix - not installing.")); kprintf("\n"); return 0; }
    static struct sha256 hc;
    sha256_init(&hc);
    for (;;) {
        int n = src_range(s, p->file, off, buf, 0x40000);
        if (n <= 0) { kprintf("\n"); repo_error(n ? n : -1); return 0; }
        if (!total) total = http_total ? http_total : (u32)n;
        sha256_update(&hc, buf, n);
        int ok = fs_append(dst, buf, n, off == 0);
        if (!ok) { say_color(LIGHTRED, "\nE: Can not write the file.\n"); return 0; }
        off += n;
        kprintf("\r  %u / %u KB ", off / 1024, total / 1024);
        if (off >= total) break;
    }
    kprintf("\n");
    if (check) {
        u8 got[32];
        sha256_final(&hc, got);
        if (memcmp(got, want, 32)) { fs_remove(dst); say_color(LIGHTRED, Tt("E: The file does not match the signed list of Runix - someone may have changed it. Not installing.")); kprintf("\n"); return 0; }
        kprintf("%s\n", Tt("Signature: OK (signed by Runix)."));
    }
    return 1;
}

static int install_one(const char *name);
/* "Needs: ИМЯ" в описании — сначала поставить то, что нужно (Doom -> уровни Freedoom).
   Уже есть (стоит или файл лежит) — не качаем. */
static int install_needs(struct pkg *p, int depth)
{
    const char *d = p->desc;
    for (; *d; d++) if (!memcmp(d, "Needs: ", 7)) break;
    if (!*d || depth > 2) return 1;
    char nm[24]; int k = 0;
    for (d += 7; *d && *d != ' ' && *d != ',' && *d != ')' && k < 23; d++) nm[k++] = *d;
    nm[k] = 0;
    if (!k || find(inst, n_inst, nm)) return 1;
    struct pkg *q = find(avail, n_avail, nm);
    if (!q) return 1;
    if (q->file[0]) {
        static const char *dirs[] = { "/data", "/usb", "/mac", 0 };
        for (int i = 0; dirs[i]; i++) { char path[80]; u32 sz; ksprintf(path, "%s/%s", dirs[i], q->file); if (fs_stat(path, &sz) == 1) return 1; }
    }
    kprintf("%s needs %s: installing it too.\n", p->name, nm);
    return install_one(nm);
}
/* (4.7) пакет можно открыть: программа или Руни (словари, переводы и другие файлы данных — нет) */
static int can_open(struct pkg *p) { return !p->file[0] || !strcmp(p->file, "runi.net"); }
static void lnk_path(char *o, const char *name) { ksprintf(o, "%s/%s.lnk", desk_dir, !strcmp(name, "runi") ? "Runi" : name); }
static void shortcut(const char *name)              /* поставили в Магазине — значок на стол */
{
    char p[FS_PATH_MAX + 40], w[FS_PATH_MAX + 8], path[FS_PATH_MAX];
    u32 sz;
    lnk_path(p, name);
    if (!desk_dir[0] || fs_stat(p, &sz) == 1) return;
    if (!strcmp(name, "runi")) { desk_make_shortcut("app Runi", "Runi"); return; }
    if (!find_program(name, path)) return;
    ksprintf(w, "file %s", path);
    desk_make_shortcut(w, name);
}
static int install_one(const char *name)
{
    if (big_browser(name, 0)) return 0;
    struct pkg *p = find(avail, n_avail, name);
    if (!p) { kprintf("E: Unable to locate package %s\n", name); return 0; }
    if (!room_ram(p)) return 0;
    if (!install_needs(p, 0)) return 0;
    load_sources();
    int s = p->src < n_src ? p->src : 0;
    if (!sign_allow(name, s)) return 0;                 /* (3.3) подпись */
    if (p->file[0]) { if (!install_file(p, s)) return 0; }
    else {
        char file[48];
        ksprintf(file, "%s.bin", name);
        kprintf("Get: %s/%s ... ", srcs[s], file);
        int n = src_get_big(s, file, BIGDL, 0xB00000);   /* большие программы — до 11 МБ */
        if (n == -413) { kprintf("\n"); say_color(LIGHTRED, Tt("E: This program is too big for the memory of Runix (more than 11 MB).")); kprintf("\n"); return 0; }
        if (n < 0) { kprintf("\n"); repo_error(n); return 0; }
        kprintf("%d bytes\n", n);
        if (n > 0 && !sign_matches(file, BIGDL, n)) return 0;
        if (n < 8 || (memcmp(BIGDL, "RUNX", 4) && memcmp(BIGDL, "RXZ1", 4) && memcmp(BIGDL, "RXZB", 4) && memcmp(BIGDL, "RUNB", 4) && memcmp(BIGDL, "RUN6", 4) && memcmp(BIGDL, "RUB6", 4))) { say_color(LIGHTRED, "E: This is not a Runix program.\n"); return 0; }
#ifndef __x86_64__
        if (!memcmp(BIGDL, "RUN6", 4) || !memcmp(BIGDL, "RUB6", 4)) { say_color(LIGHTRED, "E: This is a 64-bit program: it needs Runix 64-bit.\n"); return 0; }
#endif
        {                                               /* (с 3.3) на дискету не влезет, а других дисков нет — сказать честно */
            u32 sz, old = 0;
            char path[64];
            int other = fs_stat("/data", &sz) == 2 || fs_stat("/usb", &sz) == 2 || fs_stat("/mac", &sz) == 2;
            ksprintf(path, "/bin/%s", name);
            if (fs_stat(path, &old) != 1) old = 0;
            if (!other && !room_for(name, "/bin", (u32)n > old ? n - old : 0)) return 0;
        }
        static const char *dirs[] = { "/bin", "/data/bin", "/usb/bin", "/mac/bin", 0 };   /* не влезет на дискету — на диск побольше */
        int done = 0;
        for (int i = 0; dirs[i] && !done; i++) {
            u32 sz;
            char path[64];
            if (i && fs_stat(dirs[i], &sz) != 2) {
                char top[16]; int k = 0; while (dirs[i][k] && (k == 0 || dirs[i][k] != '/')) { top[k] = dirs[i][k]; k++; } top[k] = 0;
                if (fs_stat(top, &sz) != 2 || !fs_mkdir(dirs[i])) continue;
            }
            ksprintf(path, "%s/%s", dirs[i], name);
            if (fs_write_file(path, BIGDL, n)) { done = 1; if (i) kprintf("(no room in /bin: put into %s)\n", dirs[i]); }
            else fs_remove(path);                           /* (с 3.1) не влезло — не оставлять пустой файл: он "заслонит" программу в /mac/bin */
        }
        if (!done) { say_color(LIGHTRED, "E: Can not write the file (the disk is full?).\n"); return 0; }
    }
    struct pkg *i = find(inst, n_inst, name);
    if (!i && n_inst < MAX_PKGS) i = &inst[n_inst++];
    if (i) { *i = *p; save_installed(); }
    kprintf("Setting up %s (%s) ... ", p->name, p->version);
    say_color(LIGHTGREEN, "Done\n");
    if (can_open(p) && !putch_capture) kprintf(Tt("To open it, type: %s"), p->name), kprintf("\n");
    return 1;
}

static void install(char *names)
{
    int one = 1;
    for (const char *q = names; *q; q++) if (*q == ' ') one = 0;
    if (one && big_browser(names, 1)) return;     /* ruinst install firefox — и без сети ответим */
    if (!user_is_admin()) { say_color(LIGHTRED, Tt("E: Only the administrator can install programs.")); kprintf("\n"); return; }   /* (3.3) */
    if (!need_list() || !need_network()) return;
    while (*names) {
        char *end = names;
        while (*end && *end != ' ') end++;
        char save = *end;
        *end = 0;
        if (names[0]) {
            struct pkg *i = find(inst, n_inst, names);
            struct pkg *a = find(avail, n_avail, names);
            if (i && !strcmp(names, "runi") && !runi_installed()) i = 0;   /* (4.7) была в памяти Live-флешки и пропала после выключения */
            if (i && a && strcmp(i->version, a->version) == 0)
                kprintf("%s is already the newest version (%s).\n", names, i->version);
            else install_one(names);
        }
        *end = save;
        names = *end ? end + 1 : end;
    }
}

static void remove(char *names)
{
    int bv = !strcmp(names, "brave");
    if (bv || !strcmp(names, "chrome")) {                 /* (4.6) */
        char p[FS_PATH_MAX];
        if (!user_is_admin()) { say_color(LIGHTRED, Tt("E: Only the administrator can install programs.")); kprintf("\n"); return; }
        if (lx_busy()) { say_color(LIGHTRED, "E: The browser is running. Close it first.\n"); return; }
        static const char *const marks[2][3] = { { "/data/chrome", "/usb/chrome", 0 }, { "/data/brave", "/usb/brave", 0 } }, *const in[] = { "chrome", "brave", "lib", "locales", "root", 0 };
        const char *const *mark = marks[bv];
        u32 z; const char *dir = 0;                 /* и недоставленный (или недостёртый) тоже */
        for (int i = 0; mark[i] && !dir; i++) for (int k = 0; in[k]; k++) { ksprintf(p, "%s/%s", mark[i], in[k]); if (fs_stat(p, &z)) { dir = mark[i]; break; } }
        if (!dir) { kprintf("Package %s is not installed.\n", names); return; }
        if (fs_rm_tree(dir)) { if (!browser_path(0)) fs_setting_set(SET_CHROME, 1); kprintf("Removing %s - ok\n", names); } else { say_color(LIGHTRED, fs_error()); kprintf("\n"); }
        return;
    }
    load_lists();
    while (*names) {
        char *end = names;
        while (*end && *end != ' ') end++;
        char save = *end;
        *end = 0;
        if (names[0]) {
            int k = -1;
            for (int i = 0; i < n_inst; i++) if (strcmp(inst[i].name, names) == 0) k = i;
            if (k < 0 && !strcmp(names, "runi") && runi_installed()) {   /* (4.7) Live CD: список не записался (места нет), а Руни есть */
                const char *rp;
                char path0[FS_PATH_MAX + 40];
                runi_ram_put(0, 0);
                for (int t = 0; t < 4 && (rp = runi_path()); t++) fs_remove(rp);
                lnk_path(path0, "runi"); if (desk_dir[0]) { fs_remove(path0); bg_dirty = 1; desk_redraw(); }
                kprintf("Removing runi ... Done\n");
            } else if (k < 0) kprintf("Package %s is not installed.\n", names);
            else {
                char path[FS_PATH_MAX], lp[FS_PATH_MAX + 40];
                u32 lsz;
                lnk_path(lp, names);
                if (desk_dir[0] && fs_stat(lp, &lsz) == 1) { fs_remove(lp); bg_dirty = 1; desk_redraw(); }
                struct pkg *av = find(avail, n_avail, names);
                char ldst[32];
                if (av && av->file[0] && lang_pkg(av, ldst)) { fs_remove(ldst); lang_reload(); desk_redraw(); }
                else if (av && !strcmp(av->file, "runi.net")) { const char *rp; runi_ram_put(0, 0); while ((rp = runi_path())) fs_remove(rp); }   /* (3.3) Руни — где бы ни лежала */
                else if (av && av->file[0]) {                     /* пакет-файл данных: где он лежит */
                    static const char *dirs[] = { "/data", "/usb", "/mac", 0 };
                    for (int d = 0; dirs[d]; d++) { ksprintf(path, "%s/%s", dirs[d], av->file); u32 sz; if (fs_stat(path, &sz) == 1) { fs_remove(path); break; } }
                } else if (find_program(names, path)) fs_remove(path);
                inst[k] = inst[--n_inst];
                save_installed();
                kprintf("Removing %s ... Done\n", names);
            }
        }
        *end = save;
        names = *end ? end + 1 : end;
    }
}

static void upgrade(void)
{
    if (!need_list() || !need_network()) return;
    int done = 0;
    for (int i = 0; i < n_inst; i++) {
        struct pkg *a = find(avail, n_avail, inst[i].name);
        if (a && strcmp(a->version, inst[i].version) != 0) {
            kprintf("Upgrading %s %s -> %s\n", inst[i].name, inst[i].version, a->version);
            char name[24];
            memcpy(name, inst[i].name, 24);
            if (install_one(name)) done++;
        }
    }
    kprintf("%d upgraded.\n", done);
}

static void sources_cmd(char *a)
{
    load_sources();
    if (!memcmp(a, "add ", 4)) {
        char *u = a + 4;
        while (*u == ' ') u++;
        if (!starts_with(u, "http://") && !starts_with(u, "https://")) { say_color(LIGHTRED, "E: The address must start with http:// or https://\n"); return; }
        if (n_src >= MAX_SRC) { say_color(LIGHTRED, "E: Too many sources.\n"); return; }
        int l = strlen(u);
        if (l > 118) l = 118;
        memcpy(srcs[n_src], u, l); srcs[n_src][l] = 0;
        while (l && srcs[n_src][l - 1] == '/') srcs[n_src][--l] = 0;
        n_src++;
        save_sources();
        kprintf("Added. Now run: ruinst update\n");
        return;
    }
    if (!memcmp(a, "remove ", 7)) {
        int ok, k = atoi(a + 7, &ok);
        if (k < 1 || k >= n_src) { say_color(LIGHTRED, "E: No such source (number 0 - your Mac - stays).\n"); return; }
        for (int i = k; i < n_src - 1; i++) memcpy(srcs[i], srcs[i + 1], sizeof(srcs[0]));
        n_src--;
        save_sources();
        kprintf("Removed. Run: ruinst update\n");
        return;
    }
    kprintf("Package sources:\n");
    for (int i = 0; i < n_src; i++) kprintf("  %d  %s%s\n", i, srcs[i], i ? "" : "   (your Mac: ./repo.sh)");
    kprintf("Add one:  ruinst source add https://raw.githubusercontent.com/NAME/REPO/main\n"
            "(the folder must have index.txt and NAME.bin files, like repo/ on the Mac)\n");
}

void cmd_ruinst(char *arg)
{
    char *rest = arg;                           /* "install life rain" */
    while (*rest && *rest != ' ') rest++;
    if (*rest) *rest++ = 0;
    while (*rest == ' ') rest++;
    if (!fs_ready()) { say_color(LIGHTRED, "E: Disk is not available.\n"); return; }

    if (strcmp(arg, "update") == 0) update();
    else if (strcmp(arg, "list") == 0) list(0);
    else if (strcmp(arg, "search") == 0 && rest[0]) list(rest);
    else if (strcmp(arg, "show") == 0 && rest[0]) show(rest);
    else if (strcmp(arg, "install") == 0 && rest[0]) install(rest);
    else if (strcmp(arg, "remove") == 0 && rest[0]) remove(rest);
    else if (strcmp(arg, "upgrade") == 0) upgrade();
    else if (strcmp(arg, "source") == 0) sources_cmd(rest);
    else {
        kprintf("ruinst - the Runix package manager\n");
        kprintf("  ruinst update           get the package list\n");
        kprintf("  ruinst list             all packages\n");
        kprintf("  ruinst search WORD      find packages\n");
        kprintf("  ruinst show NAME        about a package\n");
        kprintf("  ruinst install NAME...  download and install\n");
        kprintf("  ruinst remove NAME...   remove\n");
        kprintf("  ruinst upgrade          install newer versions\n");
        kprintf("  ruinst source           where packages come from (add URL, remove N)\n");
    }
}

/* ============================================================
   Окно Store ("магазин программ") — те же пакеты ruinst, но
   мышью: список, описание и кнопки Install / Remove / Run.
   Команды ruinst печатают в консоль; здесь их печать мы
   перехватываем (putch_capture) и показываем последнюю строку
   внизу окна.
   ============================================================ */
#define STORE_ROWS 12
static int st_sel, st_top, st_loaded;
static char st_msg[100] = "Press Refresh to get the list.";
static char st_line[64];
static int st_len;

static void st_capture(char c)
{
    if (c == '\n' || c == '\r') {
        if (st_len > 3) { st_line[st_len] = 0; memcpy(st_msg, st_line, st_len + 1); }
        st_len = 0;
    } else if (st_len < 44) st_line[st_len++] = c;
}

/* Выполнить действие ruinst, собирая его сообщения в st_msg */
static void st_begin(void) { st_len = 0; capture_task = task_current(); putch_capture = st_capture; }
static void st_end(void) { st_capture('\n'); putch_capture = 0; load_lists(); notify(st_msg); desk_redraw(); }

static void sbutton(int x, int y, int w, const char *s, u8 bg)
{
    gfx_button(x, y, w, 13, s, bg);
}

/* ---------- Магазин 2.0 (с 3.0): вкладки, поиск, "обновить всё", обновление Runix ---------- */
static int st_tab;                              /* 0 все, 1 установленные, 2 обновления */
static char st_find[16];                        /* поиск: набранные буквы */
static int st_view[MAX_PKGS], st_nview;
static int st_sys;                              /* есть Runix новее (update_check) */
static int st_w = 480;                          /* ширина окна (запомнили при рисовании) */
static char st_sysver[16];
static int is_update(struct pkg *p) { struct pkg *i = find(inst, n_inst, p->name); return i && strcmp(i->version, p->version); }
static int has_sub(const char *s, const char *f) { for (; *s; s++) { int k = 0; while (f[k] && (s[k] | 32) == (f[k] | 32)) k++; if (!f[k]) return 1; } return !f[0]; }
static void st_filter(void)
{
    st_nview = 0;
    /* (4.7) по порядку: имя совпало целиком, имя начинается так, слово есть в имени, слово есть в описании */
    for (int pass = 0; pass < 4; pass++)
    for (int k = 0; k < n_avail; k++) {
        struct pkg *p = &avail[k];
        if (st_tab == 1 && !find(inst, n_inst, p->name)) continue;
        if (st_tab == 2 && !is_update(p)) continue;
        int l = strlen(st_find), n = strlen(p->name), rank = 0;
        if (l) {
            char head[24];
            ksprintf(head, "%s", p->name);
            if (l < n) head[l] = 0;
            rank = l <= n && has_sub(head, st_find) ? l != n : has_sub(p->name, st_find) ? 2 : has_sub(p->desc, st_find) ? 3 : 4;
        }
        if (rank != pass) continue;
        st_view[st_nview++] = k;
    }
    if (st_sel >= st_nview) st_sel = st_nview ? st_nview - 1 : 0;
    if (st_top > st_sel) st_top = st_sel;
}
static int st_updates(void) { int n = 0; for (int k = 0; k < n_avail; k++) n += is_update(&avail[k]); return n; }
static int is_unix(const char *n)
{
    static const char *u[] = { "doom", "lua", "tcc", "frotz", "sqlite", "python", "kilo", "gnuchess", "quake", "wget", "irc", "webserve", "cpubench", 0 };
    for (int i = 0; u[i]; i++) if (!strcmp(u[i], n)) return 1;
    return 0;
}
static void st_icon(int x, int y, struct pkg *p)
{
    int data = p->file[0] != 0, ux = !data && is_unix(p->name);
    gfx_rect(x, y, 9, 9, data ? DARKGRAY : ux ? BLUE : GREEN);
    gfx_char(x + 1, y + 1, data ? 'D' : ux ? 'U' : '*', WHITE);
}

void store_draw(int x, int y, int w, int h)
{
    if (!st_loaded) { st_loaded = 1; load_lists(); if (n_avail) ksprintf(st_msg, "%d packages. Refresh - get new ones.", n_avail); }
    st_filter();
    st_w = w;
    sbutton(x + 4, y + 3, 64, "Refresh", BLUE);
    int nu = st_updates();
    char t[40];
    if (nu) { ksprintf(t, "%s (%d)", T("Update all"), nu); sbutton(x + 72, y + 3, 120, t, GREEN); }
    static const char *tabs[3] = { "All", "Installed", "Updates" };
    for (int i = 0; i < 3; i++) {
        int tx = x + w - 3 * 76 - 4 + i * 76;
        gfx_rect(tx, y + 3, 74, 13, i == st_tab ? WHITE : DARKGRAY);
        gfx_text_fit(tx + 2, y + 6, tabs[i], i == st_tab ? BLUE : WHITE, 70, 1);
    }
    int ly = y + 20;
    if (st_sys) {                                   /* полоса "есть Runix новее" */
        gfx_rect(x + 4, ly, w - 8, 13, rgb_color(41, 98, 255));
        ksprintf(t, "Runix %s", st_sysver);
        gfx_text(x + 8, ly + 3, t, WHITE);
        gfx_text(x + 8 + gfx_tw(t) + 8, ly + 3, T("is available - click to update the system"), WHITE);
        ly += 15;
    }
    if (st_find[0]) { ksprintf(t, "%s %s_", T("Search:"), st_find); gfx_text(x + 6, ly + 1, t, BLUE); ly += 11; }
    int rows = STORE_ROWS - (st_sys ? 2 : 0) - (st_find[0] ? 1 : 0);
    gfx_rect(x + 4, ly, w - 8, rows * 10 + 2, WHITE);
    for (int r = 0; r < rows && st_top + r < st_nview; r++) {
        struct pkg *p = &avail[st_view[st_top + r]], *i = find(inst, n_inst, p->name);
        int ry = ly + 1 + r * 10;
        if (st_top + r == st_sel) gfx_rect(x + 5, ry, w - 10, 10, LIGHTCYAN);
        st_icon(x + 7, ry, p);
        gfx_text(x + 20, ry + 1, p->name, BLACK);
        gfx_text(x + 108, ry + 1, p->version, DARKGRAY);
        if (i) gfx_text(x + 148, ry + 1, strcmp(i->version, p->version) ? T("update!") : T("installed"), strcmp(i->version, p->version) ? RED : GREEN);
        char d[40]; int dl = (w - 236) / 8; if (dl > 39) dl = 39; if (dl < 0) dl = 0;
        memcpy(d, p->desc, dl); d[dl] = 0;
        gfx_text(x + 228, ry + 1, d, DARKGRAY);
    }
    if (!st_nview) gfx_text(x + 10, ly + 6, st_find[0] ? T("Nothing found") : T("The list is empty. Click here to load it."), DARKGRAY);
    int by = ly + 4 + rows * 10;
    if (st_nview) {
        struct pkg *p = &avail[st_view[st_sel]], *i = find(inst, n_inst, p->name);
        char d[64];
        int dl = (w - 8) / 8; if (dl > 63) dl = 63;
        memcpy(d, p->desc, dl); d[dl] = 0;
        gfx_text(x + 4, by, d, BLACK);
        int fresh = i && !strcmp(i->version, p->version);
        if (!fresh) sbutton(x + 4, by + 13, 70, i ? T("Update") : T("Install"), GREEN);
        if (i) { sbutton(x + 80, by + 13, 60, T("Remove"), RED); if (can_open(p)) sbutton(x + (fresh ? 4 : 146), by + 13, 70, T("Open"), BLUE); }   /* (4.7) поставили — на месте "Установить" кнопка "Открыть" */
    }
    (void)h;
    gfx_text(x + 4, by + 30, st_msg, DARKGRAY);
    gfx_text(x + 4, by + 41, T("Type to search. Enter - install or open, Del - remove."), DARKGRAY);
}

static void st_run(const char *nm)
{
    char path[FS_PATH_MAX];
    if (!strcmp(nm, "runi")) { desk_open(APP_RUNI); return; }     /* (3.3) Руни — окно-чат */
    if (!find_program(nm, path) || pwin_start(path, "") < 0) ksprintf(st_msg, "Can not start %s.", nm);
}
static void st_upgrade_all(void)
{
    ksprintf(st_msg, "Updating...");
    desk_redraw(); desk_flush();
    st_begin();
    if (net_up() || net_init()) upgrade(); else kprintf("No network.\n");
    st_end();
}
static void st_install_selected(void);
static void st_refresh(void)
{
    ksprintf(st_msg, "%s", T("Asking the repository..."));
    desk_redraw(); desk_flush();
    st_begin(); update(); st_end();
    st_sys = update_check(st_sysver);                       /* есть Runix новее? */
    if (!n_avail) ksprintf(st_msg, "%s", T("No answer from the repository (network?)."));
    desk_redraw();
}
void store_click(int x, int y)
{
    int w = st_w;
    if ((y >= 3 && y < 16 && x >= 4 && x < 68) || (!n_avail && y >= 20)) { st_refresh(); return; }   /* список пуст — щелчок по нему тоже загружает */
    if (y >= 3 && y < 16 && x >= 72 && x < 192 && st_updates()) { st_upgrade_all(); return; }
    for (int i = 0; i < 3; i++)
        if (y >= 3 && y < 16 && x >= w - 3 * 76 - 4 + i * 76 && x < w - 3 * 76 - 4 + i * 76 + 74) { st_tab = i; st_sel = st_top = 0; desk_redraw(); return; }
    int ly = 20;
    if (st_sys) {
        if (y >= ly && y < ly + 13) { settings_update_tab(); return; }
        ly += 15;
    }
    if (st_find[0]) ly += 11;
    int rows = STORE_ROWS - (st_sys ? 2 : 0) - (st_find[0] ? 1 : 0);
    if (y >= ly && y < ly + rows * 10) {
        int r = st_top + (y - ly - 1) / 10;
        if (r < st_nview) {
            struct pkg *p = &avail[st_view[r]];
            if (r == st_sel && find(inst, n_inst, p->name) && can_open(p)) { st_run(p->name); return; }   /* второй щелчок — открыть */
            st_sel = r;
        }
        desk_redraw();
        return;
    }
    int by = ly + 4 + rows * 10;
    if (!st_nview || y < by + 13 || y >= by + 26) return;
    struct pkg *p = &avail[st_view[st_sel]], *i = find(inst, n_inst, p->name);
    char nm[24];
    memcpy(nm, p->name, 24);
    if (x >= 4 && x < 74 && (!i || strcmp(i->version, p->version))) {
        st_install_selected();
    } else if (i && x >= 4 && x < 74 && can_open(p)) st_run(nm);
    else if (i && x >= 80 && x < 140) { st_begin(); remove(nm); st_end(); }
    else if (i && x >= 146 && x < 216 && can_open(p)) st_run(nm);
}

static void st_install_selected(void)
{
    if (!st_nview) return;
    struct pkg *p = &avail[st_view[st_sel]];
    char nm[24];
    memcpy(nm, p->name, 24);
    ksprintf(st_msg, "Downloading %s...", nm);
    desk_redraw(); desk_flush();
    st_begin();
    int ok = 0, open = can_open(p);
    if (net_up() || net_init()) ok = install_one(nm); else kprintf("No network.\n");
    st_end();
    if (ok && open) { shortcut(nm); ksprintf(st_msg, "%s", T("Installed. Press Open, or use the icon on the desktop.")); desk_redraw(); }
}

int store_key(int k)
{
    if (!n_avail && (k == '\n' || (k > ' ' && k < 127))) {  /* (4.7) списка ещё нет — сначала загрузить его */
        st_refresh();
        if (k == '\n' || !n_avail) return 1;
    }
    st_filter();
    int rows = STORE_ROWS - (st_sys ? 2 : 0) - (st_find[0] ? 1 : 0);
    if (st_nview && k == KEY_DOWN) { if (st_sel < st_nview - 1) st_sel++; if (st_sel >= st_top + rows) st_top = st_sel - rows + 1; desk_redraw(); return 1; }
    if (st_nview && k == KEY_UP) { if (st_sel > 0) st_sel--; if (st_sel < st_top) st_top = st_sel; desk_redraw(); return 1; }
    if (st_nview && k == '\n') {
        struct pkg *p = &avail[st_view[st_sel]], *i = find(inst, n_inst, p->name);
        if (i && !strcmp(i->version, p->version) && can_open(p)) st_run(p->name); else st_install_selected();
        return 1;
    }
    if (st_nview && k == KEY_DELETE) { char nm[24]; memcpy(nm, avail[st_view[st_sel]].name, 24); st_begin(); remove(nm); st_end(); return 1; }
    if (k == KEY_PGDN && st_top + rows < st_nview) { st_top += rows; st_sel = st_top; desk_redraw(); return 1; }
    if (k == KEY_PGUP) { st_top = st_top > rows ? st_top - rows : 0; st_sel = st_top; desk_redraw(); return 1; }
    if (k == '\t') { st_tab = (st_tab + 1) % 3; st_sel = st_top = 0; desk_redraw(); return 1; }
    if (k == '\b' || k == KEY_ESC) { int l = strlen(st_find); if (!l) return 0; if (k == KEY_ESC) st_find[0] = 0; else st_find[l - 1] = 0; st_sel = st_top = 0; desk_redraw(); return 1; }
    if (k > ' ' && k < 127) { int l = strlen(st_find); if (l < 15) { st_find[l] = (char)k; st_find[l + 1] = 0; } st_sel = st_top = 0; desk_redraw(); return 1; }
    return 0;
}

/* ---------- (3.5) Runix Server: зеркало Магазина ----------
   Скачать из первого интернет-источника (обычно https://runix-os.org/repo) всё, что есть
   в его ПОДПИСАННОМ списке SHA256SUMS, в папку dir. Каждый файл проверяется по списку:
   подменённый — не сохраняем. Подпись Runix при этом не нужна серверу: другие компьютеры
   сами проверят тот же список и ту же подпись (секретного ключа на сервере нет).
   Ответ: сколько файлов скачано (или -1). */
static int strchr_c(const char *s, char c) { for (; *s; s++) if (*s == c) return 1; return 0; }
int ruinst_mirror(const char *dir)
{
    load_sources();
    int s = n_src > 1 ? 1 : -1;
    if (s < 0) { say_color(LIGHTRED, "E: No internet source. Add one: ruinst source add https://runix-os.org/repo\n"); return -1; }
    kprintf("Mirror of %s -> %s\n", srcs[s], dir);
    sums_src = -1;                                      /* скачать список заново */
    if (load_sums(s) != 1) { say_color(LIGHTRED, "E: The source has no correct signed list (SHA256SUMS) - not mirroring.\n"); return -1; }
    u32 sz;
    if (fs_stat(dir, &sz) != 2 && !fs_mkdir(dir)) { say_color(LIGHTRED, "E: Can not make the folder.\n"); return -1; }
    char *sums_copy = (char *)0x1C00000;                /* список — себе (за буфером скачивания: 0xC00000 + 15 МБ = 0x1B00000) */
    int sl = sums_len;
    memcpy(sums_copy, SUMS, sl);
    static u8 sig[600];
    int sgl = src_get(s, "SHA256SUMS.sig", sig, sizeof sig);
    int got = 0, skipped = 0, bad = 0, same = 0;
    char path[FS_PATH_MAX + 32];
    for (int i = 0; i + 66 < sl; ) {
        int e = i;
        while (e < sl && sums_copy[e] != '\n') e++;
        char name[48];
        int k = 0;
        for (int j = i + 66; j < e && k < 47; j++) if (sums_copy[j] != '\r') name[k++] = sums_copy[j];
        name[k] = 0;
        i = e + 1;
        if (!name[0] || strchr_c(name, '/')) continue;
        ksprintf(path, "%s/%s", dir, name);
        int n = src_get_big(s, name, BIGDL, 0xF00000);  /* до 15 МБ (Freedoom 28 МБ — пропускаем) */
        if (n == -413) { kprintf("  %s: too big, skipped\n", name); skipped++; continue; }
        if (n < 0) { kprintf("  %s: download failed\n", name); skipped++; continue; }
        if (!sign_file_ok(sums_copy, sl, name, BIGDL, n)) { say_color(LIGHTRED, "  "); kprintf("%s: does NOT match the signed list - not saved\n", name); bad++; continue; }
        if (fs_stat(path, &sz) == 1 && sz == (u32)n) same++;
        if (!fs_write_file(path, BIGDL, n)) { fs_remove(path); say_color(LIGHTRED, "E: The disk is full.\n"); break; }
        kprintf("  %s  %d KB\n", name, (n + 1023) / 1024);
        got++;
    }
    ksprintf(path, "%s/SHA256SUMS", dir);
    fs_write_file(path, sums_copy, sl);
    if (sgl > 0) { ksprintf(path, "%s/SHA256SUMS.sig", dir); fs_write_file(path, sig, sgl); }
    shell_set_color(bad ? LIGHTRED : LIGHTGREEN);
    kprintf("Mirror: %d files (%d unchanged), %d skipped, %d bad.\n", got, same, skipped, bad);
    shell_set_color(0);
    return got;
}
