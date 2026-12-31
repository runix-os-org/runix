/* ============================================================
   server.c — Runix Server (с 3.5): Runix для компьютера, который
   стоит и работает сам, без человека за экраном.

   Флешка / диск с отметкой /server.on (./make_usb.sh server,
   ./make_iso.sh server). Тогда при загрузке:
     - рабочего стола нет — сразу консоль (меньше памяти, быстрее);
     - сами запускаются службы из /etc/server.conf:
         web on       веб-сервер (httpd): сайт из /www, файлы /www/files
         admin on     страница управления http://АДРЕС/admin (пароль администратора)
         store off    зеркало Магазина: http://АДРЕС/repo (server mirror — скачать)
         backup 03:00 резервная копия каждый день в это время (off — не делать)
         keep 7       сколько копий хранить
     - фоновая задача "server" сторожит: упал веб-сервер — поднимет,
       пропала сеть — переподключит, пришло время — сделает копию;
     - журнал /var/server.log: запуск, вход на страницу управления,
       копии, зеркало, перезапуски;
     - после выключения света меню загрузки ждёт 5 с, а не 20, и сервер
       поднимается сам.

   Команда server: server (состояние), server top (живой экран),
   server web|admin|store on|off, server backup 03:00|off|now,
   server keep 7, server mirror, server log.

   Страница управления — обычная веб-страница (Basic-вход по имени и
   паролю администратора Runix). С 4.3 есть и HTTPS (порт 443, tlss.c):
   https://АДРЕС/admin — пароль идёт зашифрованным.
   ============================================================ */
#include "runix.h"

#define CONF  "/etc/server.conf"
#define LOGF  "/var/server.log"
#define LOG_MAX 12000
/* память: KBUF 0x27A000..0x290000 свободна (голос кончается на 0x279000, звук — с 0x290000) */
#define PAGE     ((char *)(KBUF + 0x27A000))          /* страница управления: 48 КБ */
#define PAGE_MAX 0xC000
#define OUTBUF   ((char *)(KBUF + 0x286000))          /* вывод команды: 16 КБ */
#define OUT_MAX  0x4000
#define LOGBUF   ((char *)(KBUF + 0x28A000))          /* журнал: 12 КБ */
#define LOGQ     ((char (*)[256])(KBUF + 0x28D000))   /* очередь строк журнала: 16 x 256 (пишет только задача server) */
#define LOGQ_N   16
#define U8BUF    ((char *)(KBUF + 0x28E000))          /* вывод команды в UTF-8 для страницы: 4 КБ */
#define CMD_OUT  0x7F0                                 /* вывод команды со страницы — до 2 КБ (в UTF-8 — вдвое больше) */
#define BK_LIST  ((struct fs_item *)(KBUF + 0x28F000))   /* список /backups: 64 x 60 байт (модулю тесно) */
_Static_assert(0x28F000 + 64 * sizeof(struct fs_item) <= 0x290000, "server: список копий не влезает");
_Static_assert(0x28A000 + LOG_MAX + 200 <= 0x28D000, "server: журнал не влезает");

static struct { int web, admin, store, backup, bh, bm, keep; } cf;
/* (4.3) службы из Магазина: "service ИМЯ АРГУМЕНТЫ" — запускаются сами (в фоне) и поднимаются, если упали */
#define SVC_N 20                                       /* (4.3) было 8 */
static char svc[SVC_N][48];
static int svc_id[SVC_N] = { [0 ... SVC_N - 1] = -1 }, svc_n, svc_restarts[SVC_N];
static void svc_name(int i, char *nm);
static int task_id = -1, started;
static volatile int pending;                           /* дело для фоновой задачи (со страницы управления) */
enum { P_NONE, P_BACKUP, P_MIRROR, P_REBOOT };
static int last_backup_day = -1, net_was = 1, fails;
static u32 lock_until, last_net_try, last_watch;
static char store_dir[24];
static char last_result[120];

static int ru(void) { return lang_is_ru(); }
#define S(r, e) (ru() ? (r) : (e))

static void out(const char *utf8)                      /* UTF-8 — в консоль (русские буквы — коды Runix) */
{
    static char b[600];
    utf8_to_codes(utf8, b, sizeof b);
    kprintf("%s", b);
}

/* ---------- журнал ----------
   Писать на диск может только задача server (у неё права системы — fs_system_task):
   до входа по паролю "работает никто", и другим задачам писать некуда. Поэтому
   server_log лишь ставит строку в очередь, а задача server раз в секунду записывает. */
static volatile int q_head, q_tail;
static int conf_dirty;
void server_log(const char *msg)
{
    struct datetime t;
    rtc_read(&t);
    int n = (q_tail + 1) % LOGQ_N;
    if (n == q_head) return;                           /* очередь полна — строку теряем, лишь бы не ждать */
    ksprintf_n(LOGQ[q_tail], 256, "%04d-%02d-%02d %02d:%02d  %s\n", t.year, t.month, t.day, t.hour, t.min, msg);
    q_tail = n;
}
static void log_flush(void)                            /* только из задачи server */
{
    if (q_head == q_tail || !fs_ready()) return;
    { u32 sz; if (fs_stat("/var", &sz) != 2) fs_mkdir("/var"); }   /* на чистой системе /var ещё нет */
    int n = fs_read_file(LOGF, LOGBUF, LOG_MAX);
    if (n < 0) n = 0;
    while (q_head != q_tail) {
        const char *line = LOGQ[q_head];
        int ll = strlen(line);
        if (n + ll > LOG_MAX) {                        /* длинный — выкинуть старую половину */
            int cut = n / 2;
            while (cut < n && LOGBUF[cut - 1] != '\n') cut++;
            memmove(LOGBUF, LOGBUF + cut, n - cut);
            n -= cut;
        }
        memcpy(LOGBUF + n, line, ll);
        n += ll;
        q_head = (q_head + 1) % LOGQ_N;
    }
    fs_write_file(LOGF, LOGBUF, n);
}

/* ---------- настройки ---------- */
static void conf_write(void)                           /* только из задачи server */
{
    char b[300];
    ksprintf(b, "# Runix Server: on / off. Change with the command server (server help)\n"
                "web %s\nadmin %s\nstore %s\nbackup %s%02d:%02d\nkeep %d\n",
             cf.web ? "on" : "off", cf.admin ? "on" : "off", cf.store ? "on" : "off",
             cf.backup ? "" : "off ", cf.bh, cf.bm, cf.keep);
    static char b2[1400];
    int n = strlen(b);
    memcpy(b2, b, n);
    for (int i = 0; i < svc_n; i++) { ksprintf(b2 + n, "service %s\n", svc[i]); n += strlen(b2 + n); }
    fs_write_file(CONF, b2, n);
}
static void conf_save(void) { conf_dirty = 1; }        /* записать — задача server (за секунду) */
static int word_is(const char *p, const char *w) { int l = strlen(w); return !memcmp(p, w, l) && (p[l] == ' ' || p[l] == '\t'); }
static int on_off(const char *p) { while (*p == ' ' || *p == '\t') p++; return !memcmp(p, "on", 2); }
static int parse_time(const char *p, int *h, int *m)
{
    while (*p == ' ') p++;
    int a = 0, b = 0, k = 0;
    while (*p >= '0' && *p <= '9') { a = a * 10 + *p++ - '0'; k++; }
    if (!k || *p != ':') return 0;
    p++;
    k = 0;
    while (*p >= '0' && *p <= '9') { b = b * 10 + *p++ - '0'; k++; }
    if (!k || a > 23 || b > 59) return 0;
    *h = a; *m = b;
    return 1;
}
static void conf_load(void)
{
    cf.web = 1; cf.admin = 1; cf.store = 0; cf.backup = 1; cf.bh = 3; cf.bm = 0; cf.keep = 7; svc_n = 0;
    static char b[1500];
    int n = fs_read_file(CONF, b, sizeof b - 1);
    if (n <= 0) { conf_dirty = 1; return; }
    b[n] = 0;
    for (char *p = b; *p; ) {
        char *e = p;
        while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (word_is(p, "web")) cf.web = on_off(p + 3);
        else if (word_is(p, "admin")) cf.admin = on_off(p + 5);
        else if (word_is(p, "store")) cf.store = on_off(p + 5);
        else if (word_is(p, "backup")) { const char *q = p + 6; while (*q == ' ') q++; if (!memcmp(q, "off", 3)) cf.backup = 0; else cf.backup = parse_time(q, &cf.bh, &cf.bm); }
        else if (word_is(p, "service") && svc_n < SVC_N) { const char *q = p + 7; while (*q == ' ') q++; if (*q) { ksprintf(svc[svc_n], "%s", q); svc[svc_n][47] = 0; svc_n++; } }
        else if (word_is(p, "keep")) { int k = 0; for (const char *q = p + 4; *q; q++) if (*q >= '0' && *q <= '9') k = k * 10 + *q - '0'; if (k >= 1 && k <= 99) cf.keep = k; }
        *e = c;
        p = c ? e + 1 : e;
    }
}

/* где лежит зеркало Магазина: на разделе /data (он большой), иначе на системном диске */
const char *server_store_dir(void)
{
    if (!server_mode() || !cf.store) return 0;
    u32 sz;
    ksprintf(store_dir, "%s", fs_stat("/data", &sz) == 2 ? "/data/repo" : "/srv/repo");
    return store_dir;
}

/* ---------- резервные копии: сделать и оставить последние keep ---------- */
static void prune_backups(void)
{
    struct fs_item *it = BK_LIST;
    int n = fs_list("/backups", it, 64), k = 0;
    if (n <= 0) return;
    for (;;) {
        int paks = 0, old = -1;
        for (int i = 0; i < n; i++) {
            int l = strlen(it[i].name);
            if (it[i].is_dir || l < 5 || strcmp(it[i].name + l - 4, ".pak")) continue;
            paks++;
            if (old < 0 || strcmp(it[i].name, it[old].name) < 0) old = i;   /* имя — дата: меньше — старше */
        }
        if (paks <= cf.keep || old < 0) break;
        char p[80];
        ksprintf(p, "/backups/%s", it[old].name);
        fs_remove(p);
        it[old].is_dir = 1;                            /* больше не считать */
        k++;
    }
    if (k) { char m[60]; ksprintf(m, "old backups removed: %d", k); server_log(m); }
}

/* последняя непустая строка вывода — в журнал */
static void log_last_line(const char *what, const char *o, int n)
{
    int e = n;
    while (e > 0 && (o[e - 1] == '\n' || o[e - 1] == ' ')) e--;
    int b = e;
    while (b > 0 && o[b - 1] != '\n') b--;
    char m[160];
    int l = e - b > 120 ? 120 : e - b;
    char t[124];
    memcpy(t, o + b, l); t[l] = 0;
    ksprintf(m, "%s: %s", what, t);
    server_log(m);
    ksprintf(last_result, "%s", m);
}

static void do_backup(void)
{
    char cmd[16] = "backup";
    int n = shell_capture(cmd, OUTBUF, OUT_MAX - 1);
    int found = 0;                                      /* в журнал — строку "Saved ..." или ошибку (а не подсказку в конце) */
    for (char *p = OUTBUF; *p && !found; p++) if ((p == OUTBUF || p[-1] == '\n') && (!memcmp(p, "Saved ", 6) || !memcmp(p, "backup: ", 8))) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        char m[160]; ksprintf(m, "backup: %s", p);
        server_log(m);
        ksprintf(last_result, "%s", m);
        *e = c;
        found = 1;
    }
    if (!found) log_last_line("backup", OUTBUF, n);
    prune_backups();
}

static void do_mirror(void)
{
    const char *d = server_store_dir();
    if (!d) { server_log("mirror: the store service is off (server store on)"); return; }
    server_log("mirror: started");
    char cmd[48];
    ksprintf(cmd, "server mirror-now");
    int n = shell_capture(cmd, OUTBUF, OUT_MAX - 1);
    log_last_line("mirror", OUTBUF, n);
}

/* ---------- фоновая задача: сторож ---------- */
static u32 last_svc;
static void svc_name(int i, char *nm) { int k = 0; while (svc[i][k] && svc[i][k] != ' ' && k < 31) { nm[k] = svc[i][k]; k++; } nm[k] = 0; }
static void svc_watch(void)
{
    for (int i = 0; i < svc_n; i++) {
        char nm[32], path[FS_PATH_MAX], m[100], tn[17] = { 0 }; u32 tk;
        svc_name(i, nm);
        if (svc_id[i] >= 0 && task_alive(svc_id[i]) && task_get(svc_id[i], tn, &tk) && !strncmp(tn, nm, 15)) continue;   /* (4.3) номер мог достаться другой программе */
        if (svc_held(nm)) continue;                    /* (4.3) systemctl stop: не поднимать */
        const char *args = svc[i] + strlen(nm); while (*args == ' ') args++;
        if (!find_program(nm, path)) { if (svc_id[i] != -2) { ksprintf(m, "service %s: not installed (ruinst install %s)", nm, nm); server_log(m); } svc_id[i] = -2; continue; }
        int was = svc_id[i] >= 0;
        svc_id[i] = prog_start(path, args, -1);
        if (svc_id[i] >= 0) prog_service(svc_id[i]);
        if (was) svc_restarts[i]++;
        ksprintf(m, "service %s: %s", nm, svc_id[i] < 0 ? "can not start" : was ? "stopped - restarted" : "started");
        server_log(m);
    }
}
static void server_task(void)
{
    for (;;) {
        if (conf_dirty) { conf_dirty = 0; conf_write(); }
        log_flush();
        sleep_ms(1000);
        u32 now = timer_ticks();
        int p = pending;
        if (p) {
            pending = P_NONE;
            if (p == P_BACKUP) do_backup();
            if (p == P_MIRROR) do_mirror();
            if (p == P_REBOOT) { server_log("reboot (from the admin page)"); sleep_ms(500); reboot(); }
        }
        if (now - last_watch >= 10 * TIMER_HZ) {       /* веб-сервер упал — поднять */
            last_watch = now;
            if ((cf.web || cf.admin || cf.store) && !httpd_running() && !httpd_hand_stopped()) {
                if (httpd_start_quiet()) server_log("web server restarted by the watchdog");
            }
        }
        if (now - last_svc >= 10 * TIMER_HZ) { last_svc = now; svc_watch(); }
        int up = net_up();
        if (!up && now - last_net_try >= 60 * TIMER_HZ) {   /* сети нет — пробовать раз в минуту */
            last_net_try = now;
            if (net_was) { server_log("network lost - trying to reconnect"); net_was = 0; }
            if (net_init()) { server_log("network is back"); net_was = 1; }
        } else if (up && !net_was) { server_log("network is back"); net_was = 1; }
        if (cf.backup) {                               /* копия по расписанию */
            struct datetime t;
            rtc_read(&t);
            if (t.hour == cf.bh && t.min == cf.bm && t.day != last_backup_day) {
                last_backup_day = t.day;
                do_backup();
            }
        }
    }
}

/* ---------- состояние ---------- */
static void ip_now(char *ip)
{
    u8 mac[6]; u32 a, g, m, d;
    net_info(mac, &a, &g, &m, &d);
    if (net_up() && a) ip_to_str(a, ip); else ksprintf(ip, "%s", "-");
}
static void uptime_str(char *b)
{
    u32 s = timer_ticks() / TIMER_HZ;
    if (s >= 86400) ksprintf(b, "%u d %u h %u min", s / 86400, s / 3600 % 24, s / 60 % 60);
    else ksprintf(b, "%u h %u min %u s", s / 3600, s / 60 % 60, s % 60);
}
static int has_admin_password(void) { return users_admin_with_password(); }

static void print_status(void)
{
    char ip[20], up[40], b[300];
    ip_now(ip); uptime_str(up);
    set_color(LIGHTCYAN, BLACK);
    kprintf("Runix Server %s \"%s\" - ", RUNIX_VERSION, T(RUNIX_ELEMENT));   /* T() — уже коды Runix */
    ksprintf(b, S("адрес %s, работает %s\n", "address %s, up %s\n"), ip, up);
    out(b);
    { u32 m = mem_total_mb();                                  /* (4.3) память: сервер — до 512 ГБ и больше */
      if (m >= 2048) ksprintf(b, S("  память: %u ГБ\n", "  memory: %u GB\n"), (m + 512) / 1024); else ksprintf(b, S("  память: %u МБ\n", "  memory: %u MB\n"), m);
      out(b); }
    shell_set_color(0);
    const char *svc[3] = { S("веб-сайт /www       ", "web site /www       "), S("управление /admin   ", "admin page /admin   "), S("зеркало Магазина    ", "store mirror /repo  ") };
    int on[3] = { cf.web, cf.admin, cf.store };
    for (int i = 0; i < 3; i++) {
        out("  "); out(svc[i]);
        if (!on[i]) { shell_set_color(DARKGRAY); out(S("выключено\n", "off\n")); shell_set_color(0); continue; }
        int ok = httpd_running() && net_up();
        if (i == 1 && !has_admin_password()) ok = 0;
        shell_set_color(ok ? LIGHTGREEN : LIGHTRED);
        if (i == 1 && !has_admin_password()) out(S("ждёт пароль: задайте его командой passwd\n", "needs a password: set it with passwd\n"));
        else if (ok) {
            if (i == 2) { const char *d = server_store_dir(); u32 sz; ksprintf(b, S("работает (%s%s)\n", "running (%s%s)\n"), d, fs_stat(d, &sz) == 2 ? "" : S(", пусто: server mirror", ", empty: server mirror")); out(b); }
            else out(S("работает\n", "running\n"));
        }
        else out(S("не работает (нет сети?)\n", "not running (no network?)\n"));
        shell_set_color(0);
    }
    out("  "); out(S("резервные копии     ", "backups             "));
    if (cf.backup) { ksprintf(b, S("каждый день в %02d:%02d, храним %d\n", "every day at %02d:%02d, keep %d\n"), cf.bh, cf.bm, cf.keep); out(b); }
    else { shell_set_color(DARKGRAY); out(S("выключены\n", "off\n")); shell_set_color(0); }
    ksprintf(b, S("  запросов к сайту    %d,  свободно на диске %u КБ\n", "  web requests        %d,  free disk space %u KB\n"), httpd_served(), fs_free_bytes() / 1024);
    out(b);
    if (svc_n) {
        out("  "); out(S("службы              ", "services            "));
        for (int i = 0; i < svc_n; i++) { char nm[32]; svc_name(i, nm); int on = svc_id[i] >= 0 && task_alive(svc_id[i]); if (!on) shell_set_color(DARKGRAY); kprintf("%s%s ", nm, on ? "" : "(-)"); if (!on) shell_set_color(0); }
        out("\n");
    }
    if (last_result[0]) { out("  "); out(S("последнее дело: ", "last job: ")); out(last_result); out("\n"); }
}

/* при загрузке (до входа по паролю — kernel.c) и ещё раз после входа (shell.c): службы — один раз,
   а состояние — на экран каждый раз (вход по паролю очищает экран) */
void server_boot(void)
{
    if (!started) {
        started = 1;
        conf_load();
        /* (4.7) сервер не спит: ни заставки, ни гашения экрана, ни сна от крышки — даже если на нём открыли рабочий стол */
        static const u8 awake[3][2] = { { SET_SAVER, SAVER_OFF }, { SET_DISPLAY_OFF, 255 }, { SET_LID_OFF, 1 } };
        for (int i = 0; i < 3; i++) if (fs_setting_get(awake[i][0]) != awake[i][1]) fs_setting_set(awake[i][0], awake[i][1]);
        server_log(panic_last ? "Runix Server started again after a kernel panic - see /var/panic.txt" : "Runix Server started");
        if (cf.web || cf.admin || cf.store) {
            if (httpd_start_quiet()) server_log("web server started");
            else server_log("web server: no network yet - the watchdog will retry");
        }
        task_id = task_create("server", server_task);
        if (task_id >= 0) fs_system_task(task_id);      /* журнал, настройки, копии — с правами системы */
    } else if (!login_cleared) return;                 /* экран не очищали — всё уже видно */
    login_cleared = 0;
    /* (3.5) предупреждение: образ новый и не проверен (знак ⚠ — треугольник: в шрифте консоли его нет).
       Клавишу не ждём — у сервера может не быть человека рядом */
    set_color(YELLOW, BLACK);
    out("\n      /\\     ");
    set_color(LIGHTRED, BLACK);
    out(S("ВНИМАНИЕ: Runix Server - новый образ, он ПОЛНОСТЬЮ НЕ ПРОВЕРЕН.\n", "WARNING: Runix Server is a new image and is COMPLETELY UNTESTED.\n"));
    set_color(YELLOW, BLACK);
    out("     / ! \\   ");
    set_color(LIGHTGRAY, BLACK);
    out(S("В системе могут быть серьёзные ошибки и недостатки.\n", "The system may have serious bugs and shortcomings.\n"));
    set_color(YELLOW, BLACK);
    out("    /_____\\  ");
    set_color(LIGHTGRAY, BLACK);
    out(S("Не доверяйте ему важные данные и держите копии в другом месте.\n", "Do not trust it with important data; keep copies elsewhere.\n"));
    set_color(YELLOW, BLACK);
    out(S("\n  Это Runix Server: без рабочего стола, службы запускаются сами.\n\n",
          "\n  This is Runix Server: no desktop, services start by themselves.\n\n"));
    print_status();
    char ip[20], b[200];
    ip_now(ip);
    ksprintf(b, S("\n  Управлять с другого компьютера: https://%s/admin (зашифровано)\n  (вход: имя администратора или admin, и его пароль)\n  Здесь: server help\n\n",
                  "\n  Manage it from another computer: https://%s/admin (encrypted)\n  (sign in: the administrator's name or admin, and the password)\n  Here: server help\n\n"), ip);
    out(b);
}

/* ---------- страница управления ---------- */
static int b64v(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
static int b64_decode(const char *s, char *o, int max)
{
    int n = 0, acc = 0, bits = 0;
    for (; *s && *s != '\r' && *s != '\n'; s++) {
        int v = b64v(*s);
        if (v < 0) { if (*s == '=') break; continue; }
        acc = acc << 6 | v; bits += 6;
        if (bits >= 8) { bits -= 8; if (n < max - 1) o[n++] = (char)(acc >> bits & 0xFF); }
    }
    o[n] = 0;
    return n;
}

static char *pg; static int pl;
static void P(const char *s) { int l = strlen(s); if (pl + l < PAGE_MAX - 1) { memcpy(pg + pl, s, l); pl += l; } }
static void PE(const char *s, int n)                   /* с заменой < > & */
{
    for (int i = 0; i < n && s[i]; i++) {
        char c = s[i];
        if (c == '<') P("&lt;"); else if (c == '>') P("&gt;"); else if (c == '&') P("&amp;"); else if (c == '"') P("&quot;");
        else if (pl < PAGE_MAX - 2) pg[pl++] = c;
    }
}
static void Pf(const char *fmt, const char *a) { char b[300]; ksprintf(b, fmt, a); P(b); }

static const char *form_key(void)                     /* (4.5) случайный, новый после каждого включения */
{
    static char k[17];
    if (!k[0]) { u8 r[8]; random_bytes(r, 8); for (int i = 0; i < 8; i++) { k[i * 2] = "0123456789abcdef"[r[i] >> 4]; k[i * 2 + 1] = "0123456789abcdef"[r[i] & 15]; } }
    return k;
}
/* поле формы a=b&c=d (application/x-www-form-urlencoded) */
static int form_get(const char *body, int len, const char *name, char *out, int max)
{
    int l = strlen(name);
    for (int i = 0; i < len; ) {
        if (!memcmp(body + i, name, l) && body[i + l] == '=' && (i == 0 || body[i - 1] == '&')) {
            int k = 0;
            for (int j = i + l + 1; j < len && body[j] != '&' && k < max - 1; j++) {
                char c = body[j];
                if (c == '+') c = ' ';
                else if (c == '%' && j + 2 < len) {
                    int h = 0;
                    for (int q = 1; q <= 2; q++) { char d = body[j + q]; h = h * 16 + (d >= '0' && d <= '9' ? d - '0' : d >= 'a' && d <= 'f' ? d - 'a' + 10 : d >= 'A' && d <= 'F' ? d - 'A' + 10 : 0); }
                    c = (char)h; j += 2;
                }
                out[k++] = c;
            }
            out[k] = 0;
            return 1;
        }
        while (i < len && body[i] != '&') i++;
        i++;
    }
    out[0] = 0;
    return 0;
}

/* Команды, которые можно набрать на странице: только смотреть (сеть и ожидание клавиш — нельзя:
   веб-сервер сам держит сеть, а клавиатуры там нет) */
static int cmd_allowed(const char *c)
{
    static const char *ok[] = { "ls", "cat", "df", "mem", "ps", "date", "time", "uptime", "about", "whoami", "users",
                                "log", "hwinfo", "diskinfo", "server", "pwd", "cal", "echo", 0 };
    char w[16]; int k = 0;
    while (*c == ' ') c++;
    while (c[k] && c[k] != ' ' && k < 15) { w[k] = c[k]; k++; }
    w[k] = 0;
    for (const char *p = c; *p; p++) if (!memcmp(p, "shadow", 6)) return 0;   /* отпечатки паролей — не показывать по сети */
    for (const char *p = c; *p; p++) if (*p == '|' || *p == '>' || *p == '<' || *p == ';' || *p == '&' || *p == '$' || *p == '`') return 0;
    if (!strcmp(w, "server")) {                        /* server — только посмотреть */
        const char *a = c + 6; while (*a == ' ') a++;
        return !*a || !strcmp(a, "log") || !strcmp(a, "status") || !strcmp(a, "help");
    }
    for (int i = 0; ok[i]; i++) if (!strcmp(w, ok[i])) return 1;
    return 0;
}

static void page_head(void)
{
    P("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\">"
      "<title>Runix Server</title><style>body{font-family:sans-serif;background:#101828;color:#e8eefc;max-width:860px;margin:auto;padding:16px}"
      "h1{color:#7fd4ff}table{border-collapse:collapse}td{padding:3px 12px 3px 0}.on{color:#6f6}.off{color:#888}.bad{color:#f77}"
      "pre{background:#000;color:#cfc;padding:10px;overflow:auto;max-height:360px}button,input{font-size:15px;padding:5px 10px;margin:3px}"
      "form{display:inline}a{color:#7fd4ff}</style></head><body>");
}

static void send_page(void)
{
    char head[200];
    ksprintf(head, "HTTP/1.0 200 OK\r\nServer: Runix\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", pl);
    httpd_send_raw(head, pg, pl);
}

static void svc_row(const char *name, int on, int ok, const char *note)
{
    P("<tr><td>"); P(name); P("</td><td class=\"");
    P(!on ? "off" : ok ? "on" : "bad"); P("\">");
    P(!on ? S("выключено", "off") : ok ? S("работает", "running") : S("не работает", "not running"));
    if (note) { P(" "); P(note); }
    P("</td></tr>");
}

void server_admin_page(int post)
{
    pg = PAGE; pl = 0;
    if (!server_mode() || !cf.admin) { httpd_send(404, "Not Found", "text/plain", "No admin page here\n", 19); return; }
    if (!has_admin_password()) {
        page_head();
        P(S("<h1>Runix Server</h1><p>Страница управления выключена, пока у администратора нет пароля. На сервере наберите <b>passwd</b>.</p>",
            "<h1>Runix Server</h1><p>The admin page is off until the administrator has a password. On the server type <b>passwd</b>.</p>"));
        P("</body></html>");
        send_page();
        return;
    }
    /* (4.7) сервер в интернете: пароль открытым текстом не спрашиваем — только через HTTPS (своя сеть — как раньше) */
    u32 pi = tcp_peer_ip(); int p0 = pi & 255, p1 = pi >> 8 & 255;
    if (!httpd_secure() && !(p0 == 10 || p0 == 127 || (p0 == 192 && p1 == 168) || (p0 == 172 && (p1 & 0xF0) == 16) || (p0 == 169 && p1 == 254))) {
        const char *hh = httpd_header("Host");
        char host[80], b[260]; int n = 0;
        for (; hh && n < 79 && ((hh[n] >= '0' && hh[n] <= '9') || ((hh[n] | 32) >= 'a' && (hh[n] | 32) <= 'z') || hh[n] == '.' || hh[n] == '-'); n++) host[n] = hh[n];
        host[n] = 0;
        ksprintf(b, "HTTP/1.0 302 Found\r\nServer: Runix\r\nLocation: https://%s/admin\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", host);
        httpd_send_raw(b, "", 0);
        return;
    }
    u32 now = timer_ticks();
    if (lock_until && (int)(lock_until - now) > 0) {
        httpd_send(429, "Too Many Requests", "text/plain", "Too many wrong passwords. Wait 5 minutes.\n", 42);
        return;
    }
    char cred[100], user[24];
    const char *a = httpd_header("Authorization");
    int good = 0;
    if (a && !memcmp(a, "Basic ", 6)) {
        b64_decode(a + 6, cred, sizeof cred);
        int i = 0;
        while (cred[i] && cred[i] != ':' && i < 23) { user[i] = cred[i]; i++; }
        user[i] = 0;
        if (cred[i] == ':') good = users_check_admin(user, cred + i + 1);
        if (!good) {
            char m[80]; ksprintf(m, "admin page: WRONG password for \"%s\"", user); server_log(m);
            if (++fails >= 5) { fails = 0; lock_until = now + 300 * TIMER_HZ; server_log("admin page: locked for 5 minutes (5 wrong passwords)"); }
        }
    }
    if (!good) {
        httpd_send_raw("HTTP/1.0 401 Unauthorized\r\nServer: Runix\r\nWWW-Authenticate: Basic realm=\"Runix Server\", charset=\"UTF-8\"\r\nContent-Type: text/plain\r\nContent-Length: 30\r\nConnection: close\r\n\r\n",
                       "Runix Server: name + password\n", 30);
        return;
    }
    fails = 0;
    static char last_user[24];
    static u32 last_login;
    if (strcmp(last_user, user) || now - last_login > 600 * TIMER_HZ) {   /* в журнал — не каждый запрос */
        char m[80]; ksprintf(m, "admin page: %s signed in", user); server_log(m);
        ksprintf(last_user, "%s", user);
    }
    last_login = now;

    static char cmd_line[200];
    int ran = 0, cmd_n = 0;
    const char *msg = 0;
    if (post) {
        int bl;
        const char *body = httpd_body(&bl);
        char act[24];
        act[0] = 0;
        form_get(body, bl, "t", act, sizeof act);
        int mine = !strcmp(act, form_key());        /* (4.5) форма — с нашей страницы, а не с чужого сайта */
        act[0] = 0;
        if (mine) form_get(body, bl, "do", act, sizeof act);
        else { msg = S("Страница устарела — нажмите ещё раз.", "The page is out of date - press again."); server_log("admin page: a form without the page key was refused"); }
        if (!strcmp(act, "backup")) { pending = P_BACKUP; msg = S("Резервная копия началась — обновите страницу через минуту.", "Backup started - reload the page in a minute."); server_log("admin page: backup requested"); }
        else if (!strcmp(act, "mirror")) { pending = P_MIRROR; msg = S("Зеркало Магазина обновляется — это займёт несколько минут.", "Updating the store mirror - it takes a few minutes."); }
        else if (!strcmp(act, "reboot")) { pending = P_REBOOT; msg = S("Сервер перезагружается…", "The server is rebooting…"); }
        else if (!strcmp(act, "web_restart")) { msg = S("Сайт уже работает (вы же видите эту страницу).", "The site is running (you are looking at it)."); }
        else if (!strcmp(act, "store_on") || !strcmp(act, "store_off")) { cf.store = act[6] == 'o' && act[7] == 'n'; conf_save(); server_log(cf.store ? "store mirror: on" : "store mirror: off"); if (cf.store) pending = P_MIRROR; msg = S("Готово.", "Done."); }
        else if (!strcmp(act, "backup_on") || !strcmp(act, "backup_off")) { cf.backup = act[7] == 'o' && act[8] == 'n'; conf_save(); msg = S("Готово.", "Done."); }
        else if (!strcmp(act, "cmd")) {
            form_get(body, bl, "c", cmd_line, sizeof cmd_line);
            if (!cmd_allowed(cmd_line)) msg = S("Эту команду отсюда нельзя (можно: ls, cat, df, mem, ps, date, uptime, log, server…). Остальное — на самом сервере.",
                                                "This command is not allowed here (allowed: ls, cat, df, mem, ps, date, uptime, log, server…). Do the rest on the server itself.");
            else {
                char c2[200];
                char codes[200];
                ksprintf(c2, "%s", cmd_line);
                utf8_to_codes(c2, codes, sizeof codes);   /* русские имена файлов */
                cmd_n = shell_capture(codes, OUTBUF, CMD_OUT);
                ran = 1;
            }
        }
    }

    char ip[20], up[40], b[200];
    ip_now(ip); uptime_str(up);
    page_head();
    P("<h1>Runix Server</h1>");
    P(S("<p style=\"background:#5a1d1d;padding:8px\">⚠️ Runix Server — новый образ, он полностью не проверен. В нём могут быть серьёзные ошибки и недостатки: держите копии важных файлов в другом месте.</p>",
        "<p style=\"background:#5a1d1d;padding:8px\">⚠️ Runix Server is a new image and is completely untested. It may have serious bugs and shortcomings: keep copies of important files elsewhere.</p>"));
    ksprintf(b, "Runix %s %s · %s ", RUNIX_VERSION, RUNIX_BITS, ip); P("<p>"); P(b);
    P(S("· работает ", "· up ")); P(up); P("</p>");
    if (msg) { P("<p style=\"background:#234;padding:8px\">"); P(msg); P("</p>"); }
    P(S("<h2>Службы</h2>", "<h2>Services</h2>")); P("<table>");
    int net = net_up();
    svc_row(S("Сайт (/www)", "Web site (/www)"), cf.web, net && httpd_running(), 0);
    svc_row(S("Страница управления", "Admin page"), cf.admin, 1, 0);
    {
        const char *d = server_store_dir();
        u32 sz;
        char note[80] = "";
        if (d) ksprintf(note, "— http://%s/repo%s", ip, fs_stat(d, &sz) == 2 ? "" : S(" (ещё пусто)", " (empty yet)"));
        svc_row(S("Зеркало Магазина", "Store mirror"), cf.store, net && httpd_running(), note);
    }
    {
        char note[60];
        ksprintf(note, S("каждый день в %02d:%02d, храним %d", "every day at %02d:%02d, keep %d"), cf.bh, cf.bm, cf.keep);
        if (!cf.backup) note[0] = 0;
        svc_row(S("Резервные копии", "Backups"), cf.backup, 1, cf.backup ? note : 0);
    }
    P("</table>");
    ksprintf(b, S("<p>Запросов к сайту: %d · свободно на диске: %u КБ</p>", "<p>Web requests: %d · free disk space: %u KB</p>"), httpd_served(), fs_free_bytes() / 1024);
    P(b);
    if (last_result[0]) { P(S("<p>Последнее дело: ", "<p>Last job: ")); PE(last_result, 200); P("</p>"); }

    P(S("<h2>Действия</h2>", "<h2>Actions</h2>"));
    char f[160];                                    /* (4.5) t — секрет этой страницы: чужой сайт его не знает и нажать кнопку за вас не может */
    ksprintf(f, "<form method=\"post\" action=\"/admin\"><input type=\"hidden\" name=\"t\" value=\"%s\"><input type=\"hidden\" name=\"do\" value=\"%%s\">", form_key());
    Pf(f, "backup"); P(S("<button>Резервная копия сейчас</button></form>", "<button>Backup now</button></form>"));
    if (cf.store) { Pf(f, "mirror"); P(S("<button>Обновить зеркало Магазина</button></form>", "<button>Update the store mirror</button></form>")); Pf(f, "store_off"); P(S("<button>Выключить зеркало</button></form>", "<button>Turn the mirror off</button></form>")); }
    else { Pf(f, "store_on"); P(S("<button>Включить зеркало Магазина</button></form>", "<button>Turn the store mirror on</button></form>")); }
    Pf(f, cf.backup ? "backup_off" : "backup_on"); P(cf.backup ? S("<button>Выключить копии по расписанию</button></form>", "<button>Turn scheduled backups off</button></form>") : S("<button>Включить копии по расписанию</button></form>", "<button>Turn scheduled backups on</button></form>"));
    Pf(f, "reboot"); P(S("<button onclick=\"return confirm('Перезагрузить сервер?')\">Перезагрузить</button></form>", "<button onclick=\"return confirm('Reboot the server?')\">Reboot</button></form>"));

    P(S("<h2>Команда</h2>", "<h2>Command</h2>"));
    Pf("<form method=\"post\" action=\"/admin\"><input type=\"hidden\" name=\"t\" value=\"%s\">", form_key());
    P("<input type=\"hidden\" name=\"do\" value=\"cmd\"><input name=\"c\" size=\"40\" placeholder=\"ls /www\" value=\"");
    PE(cmd_line, sizeof cmd_line);
    P(S("\"><button>Выполнить</button></form>", "\"><button>Run</button></form>"));
    if (ran) {
        OUTBUF[cmd_n] = 0;                             /* вывод — коды Runix -> UTF-8 */
        runix_to_utf8(OUTBUF, U8BUF, 0x1000);
        P("<pre>"); PE(U8BUF, 0x1000); P("</pre>");
    }

    P(S("<h2>Журнал</h2><pre>", "<h2>Log</h2><pre>"));
    {
        int n = fs_read_file(LOGF, LOGBUF, LOG_MAX);
        if (n > 0) {
            int from = n, lines = 0;                   /* последние 25 строк, новые сверху */
            while (from > 0 && lines < 26) { from--; if (LOGBUF[from] == '\n') lines++; }
            if (LOGBUF[from] == '\n') from++;
            int e = n;
            while (e > from) {
                int s = e - 1;
                while (s > from && LOGBUF[s - 1] != '\n') s--;
                PE(LOGBUF + s, e - s);
                e = s;
            }
        }
    }
    P("</pre><p style=\"color:#888\">");
    P(S("Открывайте эту страницу по https:// — тогда пароль идёт зашифрованным. По http:// — только в своей домашней сети.",
        "Open this page with https:// - then the password is encrypted. With http:// - only on your home network."));
    P("</p></body></html>");
    send_page();
}

/* ---------- команда server ---------- */
void cmd_server(char *a)
{
    while (*a == ' ') a++;
    if (!server_mode()) {
        out(S("Это не Runix Server. Сервер — отдельный образ (runix-…-server), его можно скачать на сайте.\n"
              "А просто сайт можно запустить и здесь: httpd start\n",
              "This is not Runix Server. The server is a separate image (runix-…-server) on the website.\n"
              "You can still run a web site here: httpd start\n"));
        return;
    }
    if (!started) conf_load();
    if (!*a || !strcmp(a, "status")) { print_status(); return; }
    if (strcmp(a, "help") && strcmp(a, "log") && strcmp(a, "top") && !user_is_admin() && task_current() != task_id) {   /* менять — только администратор (или сама задача server) */
        out(S("Менять настройки сервера может только администратор.\n", "Only the administrator can change the server settings.\n"));
        return;
    }
    if (!strcmp(a, "help")) {
        out(S("server             — состояние\n"
              "server top         — живой экран (любая клавиша — выход)\n"
              "server web on|off  — сайт из /www\n"
              "server admin on|off — страница управления http://АДРЕС/admin\n"
              "server store on|off — зеркало Магазина http://АДРЕС/repo\n"
              "server mirror      — скачать / обновить зеркало (с runix-os.org)\n"
              "server backup 03:00|off|now — копии каждый день / выключить / сейчас\n"
              "server keep 7      — сколько копий хранить\n"
              "server log         — журнал\n"
              "server service     — службы из Магазина: запуск сами (add / remove)\n"
              "Другие компьютеры Runix: ruinst source add http://АДРЕС/repo\n",
              "server             - status\n"
              "server top         - live screen (any key - exit)\n"
              "server web on|off  - web site from /www\n"
              "server admin on|off - admin page http://ADDRESS/admin\n"
              "server store on|off - store mirror http://ADDRESS/repo\n"
              "server mirror      - download / update the mirror (from runix-os.org)\n"
              "server backup 03:00|off|now - backups every day / off / now\n"
              "server keep 7      - how many backups to keep\n"
              "server log         - the log\n"
              "server service     - Store services: start by themselves (add / remove)\n"
              "Other Runix computers: ruinst source add http://ADDRESS/repo\n"));
        return;
    }
    if (!strcmp(a, "log")) {
        for (int i = 0; i < 30 && q_head != q_tail; i++) sleep_ms(100);   /* дать задаче server дописать */
        int n = fs_read_file(LOGF, LOGBUF, LOG_MAX);
        if (n <= 0) { out(S("Журнал пуст.\n", "The log is empty.\n")); return; }
        int from = n, lines = 0;                       /* последние 20 строк */
        while (from > 0 && lines < 21) { from--; if (LOGBUF[from] == '\n') lines++; }
        if (LOGBUF[from] == '\n') from++;
        LOGBUF[n] = 0;
        kprintf("%s", LOGBUF + from);
        return;
    }
    if (!strcmp(a, "top")) {
        while (key_ready()) getkey();
        for (;;) {
            screen_clear();
            print_status();
            out(S("\n  (любая клавиша — выход)\n", "\n  (any key - exit)\n"));
            u32 end = timer_ticks() + 2 * TIMER_HZ;
            while (timer_ticks() < end && !key_ready()) sleep_ms(50);
            if (key_ready()) { getkey(); break; }
        }
        return;
    }
    if (!memcmp(a, "service", 7)) {                    /* (4.3) server service add ИМЯ [АРГУМЕНТЫ] | remove ИМЯ */
        const char *q = a + 7; while (*q == ' ') q++;
        int add = !memcmp(q, "add ", 4), del = !memcmp(q, "remove ", 7);
        if (!add && !del) {
            out(S("Службы (запускаются сами и поднимаются, если упали):\n", "Services (start by themselves and restart if they stop):\n"));
            for (int i = 0; i < svc_n; i++) kprintf("  %-30s %s (%d)\n", svc[i], svc_id[i] >= 0 && task_alive(svc_id[i]) ? "running" : "-", svc_restarts[i]);
            out(S("server service add ИМЯ [АРГУМЕНТЫ] — добавить (например: server service add cloud)\nserver service remove ИМЯ — убрать и остановить\n",
                  "server service add NAME [ARGS] - add (for example: server service add cloud)\nserver service remove NAME - remove and stop\n"));
            return;
        }
        q += add ? 4 : 7; while (*q == ' ') q++;
        char nm[32]; int k = 0; while (q[k] && q[k] != ' ' && k < 31) { nm[k] = q[k]; k++; } nm[k] = 0;
        if (!nm[0]) return;
        for (int i = 0; i < svc_n; i++) {
            char n2[32]; svc_name(i, n2);
            if (strcmp(n2, nm)) continue;
            if (add) { out(S("Уже есть.\n", "Already there.\n")); return; }
            if (svc_id[i] >= 0 && task_alive(svc_id[i])) task_kill(svc_id[i]);
            for (int j = i; j < svc_n - 1; j++) { memcpy(svc[j], svc[j + 1], 48); svc_id[j] = svc_id[j + 1]; svc_restarts[j] = svc_restarts[j + 1]; }
            svc_n--; svc_id[svc_n] = -1;
            conf_save();
            char m[60]; ksprintf(m, "service %s: removed", nm); server_log(m);
            out(S("Убрал и остановил.\n", "Removed and stopped.\n"));
            return;
        }
        if (del) { out(S("Такой службы нет.\n", "No such service.\n")); return; }
        char path[FS_PATH_MAX];
        if (!find_program(nm, path)) { kprintf("%s ruinst install %s\n", S("Не установлена. Сначала:", "Not installed. First:"), nm); return; }
        if (svc_n >= SVC_N) { out(S("Больше 20 служб нельзя.\n", "No more than 20 services.\n")); return; }
        ksprintf(svc[svc_n], "%s", q); svc[svc_n][47] = 0; svc_id[svc_n] = -1; svc_restarts[svc_n] = 0; svc_n++;
        conf_save();
        kprintf("%s %s\n", S("Добавил, запустится за 10 секунд:", "Added, starts within 10 seconds:"), nm);
        return;
    }
    int *flag = 0; const char *nm = 0;
    if (!memcmp(a, "web ", 4)) { flag = &cf.web; nm = "web"; a += 4; }
    else if (!memcmp(a, "admin ", 6)) { flag = &cf.admin; nm = "admin page"; a += 6; }
    else if (!memcmp(a, "store ", 6)) { flag = &cf.store; nm = "store mirror"; a += 6; }
    if (flag) {
        while (*a == ' ') a++;
        if (strcmp(a, "on") && strcmp(a, "off")) { out(S("Так: server web on  или  server web off\n", "Like this: server web on  or  server web off\n")); return; }
        *flag = !strcmp(a, "on");
        conf_save();
        char m[60]; ksprintf(m, "%s: %s", nm, a); server_log(m);
        if ((cf.web || cf.admin || cf.store) && !httpd_running()) httpd_start_quiet();
        if (flag == &cf.store && cf.store) {
            u32 sz;
            if (fs_stat(server_store_dir(), &sz) != 2) out(S("Зеркало пока пустое — скачайте его: server mirror\n", "The mirror is empty - download it: server mirror\n"));
        }
        print_status();
        return;
    }
    if (!memcmp(a, "backup", 6)) {
        const char *q = a + 6; while (*q == ' ') q++;
        if (!strcmp(q, "now")) { do_backup(); out(last_result); out("\n"); return; }
        if (!strcmp(q, "off")) { cf.backup = 0; conf_save(); server_log("scheduled backups: off"); out(S("Копии по расписанию выключены.\n", "Scheduled backups are off.\n")); return; }
        int h, m;
        if (!parse_time(q, &h, &m)) { out(S("Так: server backup 03:00  (или off, или now)\n", "Like this: server backup 03:00  (or off, or now)\n")); return; }
        cf.backup = 1; cf.bh = h; cf.bm = m; conf_save();
        char b[80]; ksprintf(b, S("Копия — каждый день в %02d:%02d.\n", "A backup every day at %02d:%02d.\n"), h, m); out(b);
        ksprintf(b, "scheduled backups: %02d:%02d", h, m); server_log(b);
        return;
    }
    if (!memcmp(a, "keep ", 5)) {
        int k = 0;
        for (const char *q = a + 5; *q; q++) if (*q >= '0' && *q <= '9') k = k * 10 + *q - '0';
        if (k < 1 || k > 99) { out(S("Так: server keep 7  (от 1 до 99)\n", "Like this: server keep 7  (1 to 99)\n")); return; }
        cf.keep = k; conf_save();
        prune_backups();
        out(S("Готово.\n", "Done.\n"));
        return;
    }
    if (!strcmp(a, "mirror") || !strcmp(a, "mirror-now")) {
        if (!cf.store) { cf.store = 1; conf_save(); server_log("store mirror: on"); }
        const char *d = server_store_dir();
        if (!strcmp(d, "/srv/repo")) { u32 sz; if (fs_stat("/srv", &sz) != 2) fs_mkdir("/srv"); }
        int n = ruinst_mirror(d);
        if (a[6] == 0) {                               /* набрали руками — подсказать и записать в журнал */
            char m[80]; ksprintf(m, "mirror: %d files into %s", n, d); server_log(m);
            if (n > 0) {
                char ip[20], b[200]; ip_now(ip);
                ksprintf(b, S("Другие компьютеры Runix: ruinst source add http://%s/repo\n", "Other Runix computers: ruinst source add http://%s/repo\n"), ip);
                out(b);
            }
        }
        return;
    }
    out(S("Не знаю такого. server help — список.\n", "Unknown. server help - the list.\n"));
}
