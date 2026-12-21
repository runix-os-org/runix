/* ============================================================
   debsrv.c — (4.3) Runix Server «как Debian»: права на файлы,
   группы, sudo, статический адрес сети, остановленные службы.

   Права. У каждого файла в Runix есть хозяин (chown). Поверх этого
   — режим, как в Linux: три цифры (хозяин, группа, остальные),
   r = 4, w = 2 (x не нужен):
       chmod 770 /srv/family     хозяин и группа — всё, остальным — ничего
       chgrp family /srv/family  группа папки
   Записи — в /etc/perms («РЕЖИМ ГРУППА ПУТЬ»), действуют на папку и
   всё внутри. Группы — /etc/group, как в Debian («имя:x:номер:a,b»):
       groupadd family, groupdel family,
       usermod -aG family petya, gpasswd -d petya family,
       groups [ИМЯ], id [ИМЯ]
   Группа sudo: её участники могут  sudo КОМАНДА  (спросит их пароль).

   Сеть: ipconf (показать), ipconf static 192.168.1.50/24 gw 192.168.1.1
   dns 1.1.1.1, ipconf dhcp. Записано в /etc/network.conf.

   Таблицы — в верхней памяти (HI_TASK_MEM + 3 МБ), нужно 128 МБ.
   ============================================================ */
#include "runix.h"

#define PERMS "/etc/perms"
#define GROUPF "/etc/group"
#define PERM_N 48
#define GRP_N 24
struct perm { char path[80]; u16 mode; char group[16]; };
struct grp { char name[16]; int gid; char members[160]; };
#define PT ((struct perm *)(HI_TASK_MEM + 0x310000))
#define GT ((struct grp *)(HI_TASK_MEM + 0x310000 + PERM_N * sizeof(struct perm)))
static int pn, gn, loaded;
static int mem_ok(void) { return task_limit() > 16; }
#define TXT ((char *)(HI_TASK_MEM + 0x330000))       /* 4 КБ: текст /etc/perms и /etc/group */
static void scat(char *d, const char *s) { d += strlen(d); while ((*d++ = *s++)) ; }

static void wr_err(const char *m) { set_color(LIGHTRED, BLACK); kprintf("%s\n", m); shell_set_color(0); }
static const char *skip(const char *p) { while (*p == ' ') p++; return p; }
static const char *word(const char *p, char *w, int max)
{
    p = skip(p);
    int i = 0;
    while (*p && *p != ' ' && *p != '\n' && i < max - 1) w[i++] = *p++;
    w[i] = 0;
    while (*p && *p != ' ' && *p != '\n') p++;
    return p;
}

void perm_load(void)
{
    if (!mem_ok() || !fs_ready()) return;
    char *b = TXT; const int bsz = 4096;
    pn = gn = 0;
    int n = fs_read_file(PERMS, b, bsz - 1);
    if (n > 0) {
        b[n] = 0;
        for (const char *p = b; *p && pn < PERM_N; ) {
            char m[8];
            struct perm *e = &PT[pn];
            const char *q = word(p, m, sizeof m);
            q = word(q, e->group, sizeof e->group);
            q = word(q, e->path, sizeof e->path);
            if (m[0] >= '0' && m[0] <= '7' && e->path[0] == '/') { e->mode = (m[0] - '0') << 6 | (m[1] - '0') << 3 | (m[2] - '0'); pn++; }
            while (*q && *q != '\n') q++;
            p = *q ? q + 1 : q;
        }
    }
    n = fs_read_file(GROUPF, b, bsz - 1);
    if (n > 0) {
        b[n] = 0;
        for (char *p = b; *p && gn < GRP_N; ) {
            char *e = p; while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            struct grp *g = &GT[gn];
            char *f[4] = { p, 0, 0, 0 }; int k = 1;
            for (char *s = p; *s && k < 4; s++) if (*s == ':') { *s = 0; f[k++] = s + 1; }
            if (k == 4 && f[0][0]) {
                ksprintf(g->name, "%s", f[0]); g->name[15] = 0;
                g->gid = 0; for (char *s = f[2]; *s >= '0' && *s <= '9'; s++) g->gid = g->gid * 10 + *s - '0';
                int l = strlen(f[3]); if (l > 159) l = 159; memcpy(g->members, f[3], l); g->members[l] = 0;
                gn++;
            }
            *e = c; p = c ? e + 1 : e;
        }
    }
    if (!gn) { ksprintf(GT[0].name, "sudo"); GT[0].gid = 27; GT[0].members[0] = 0; gn = 1; }   /* как в Debian */
    loaded = 1;
}
static int save_perms(void)
{
    char *b = TXT; int n = 0;
    for (int i = 0; i < pn; i++) { ksprintf(b + n, "%d%d%d %s %s\n", PT[i].mode >> 6 & 7, PT[i].mode >> 3 & 7, PT[i].mode & 7, PT[i].group[0] ? PT[i].group : "-", PT[i].path); n += strlen(b + n); }
    return fs_write_file(PERMS, b, n) >= 0;
}
static int save_groups(void)
{
    char *b = TXT; int n = 0;
    for (int i = 0; i < gn; i++) { ksprintf(b + n, "%s:x:%d:%s\n", GT[i].name, GT[i].gid, GT[i].members); n += strlen(b + n); }
    return fs_write_file(GROUPF, b, n) >= 0;
}
static struct grp *grp_find(const char *name) { for (int i = 0; i < gn; i++) if (!strcmp(GT[i].name, name)) return &GT[i]; return 0; }
int perm_member(const char *user, const char *group)
{
    if (!loaded || !user[0]) return 0;
    struct grp *g = grp_find(group);
    if (!g) return 0;
    int l = strlen(user);
    for (const char *p = g->members; *p; ) {
        if (!memcmp(p, user, l) && (p[l] == ',' || !p[l])) return 1;
        while (*p && *p != ',') p++;
        if (*p) p++;
    }
    return 0;
}
static struct perm *perm_find(const char *a)            /* самая точная запись: сам путь или папка над ним */
{
    struct perm *best = 0; int bl = -1;
    for (int i = 0; i < pn; i++) {
        int l = strlen(PT[i].path);
        if (l > 1 && PT[i].path[l - 1] == '/') l--;
        if (memcmp(a, PT[i].path, l) || (a[l] && a[l] != '/' && l > 1)) continue;
        if (l > bl) { bl = l; best = &PT[i]; }
    }
    return best;
}
/* можно ли записать (a — полный путь): по группе или «остальным» (хозяина проверяет fs.c) */
int perm_write_ok(const char *a)
{
    if (!loaded) return 0;
    struct perm *e = perm_find(a);
    if (!e) return 0;
    if ((e->mode & 2)) return 1;
    return (e->mode >> 3 & 2) && perm_member(user_name(), e->group);
}
/* можно ли читать: -1 — записи нет (как раньше), 0 — нельзя, 1 — можно */
int perm_read_ok(const char *a, int owner)
{
    if (!loaded) return -1;
    struct perm *e = perm_find(a);
    if (!e) return -1;
    if (owner == user_uid()) return (e->mode >> 6 & 4) != 0;
    if ((e->mode >> 3 & 4) && perm_member(user_name(), e->group)) return 1;
    return (e->mode & 4) != 0;
}
static int need_tables(void)
{
    if (!mem_ok()) { wr_err("Permissions and groups need 128 MB of memory or more."); return 0; }
    if (!loaded) perm_load();
    return 1;
}

static void full_path(const char *p, char *out)          /* относительный путь -> полный */
{
    if (p[0] == '/') { ksprintf(out, "%s", p); }
    else { ksprintf(out, "%s/%s", fs_cwd(), p); }
    int l = strlen(out); if (l > 1 && out[l - 1] == '/') out[l - 1] = 0;
}

/* chmod 750 ПУТЬ */
void cmd_chmod(char *arg)
{
    if (!need_tables()) return;
    char m[8], p[FS_PATH_MAX], a[FS_PATH_MAX];
    const char *q = word(arg, m, sizeof m); word(q, p, sizeof p);
    if (strlen(m) != 3 || m[0] < '0' || m[0] > '7' || m[1] < '0' || m[1] > '7' || m[2] < '0' || m[2] > '7' || !p[0]) { kprintf("Usage: chmod 750 PATH   (owner, group, others: r=4 w=2)\n"); return; }
    full_path(p, a);
    u32 sz;
    if (!fs_stat(a, &sz)) { wr_err("chmod: no such file or folder."); return; }
    if (!user_is_admin() && fs_owner(a) != user_uid()) { wr_err("chmod: it is not yours."); return; }
    if (strlen(a) >= 80) { wr_err("chmod: the path is too long."); return; }
    struct perm *e = 0;
    for (int i = 0; i < pn; i++) if (!strcmp(PT[i].path, a)) e = &PT[i];
    if (!e) { if (pn >= PERM_N) { wr_err("chmod: too many entries in /etc/perms."); return; } e = &PT[pn++]; memset(e, 0, sizeof *e); ksprintf(e->path, "%s", a); }
    e->mode = (m[0] - '0') << 6 | (m[1] - '0') << 3 | (m[2] - '0');
    if (!save_perms()) { wr_err("chmod: can not write /etc/perms."); return; }
    kprintf("%s: %s\n", a, m);
}
/* chgrp ГРУППА ПУТЬ */
void cmd_chgrp(char *arg)
{
    if (!need_tables()) return;
    char g[16], p[FS_PATH_MAX], a[FS_PATH_MAX];
    const char *q = word(arg, g, sizeof g); word(q, p, sizeof p);
    if (!g[0] || !p[0]) { kprintf("Usage: chgrp GROUP PATH\n"); return; }
    if (!grp_find(g)) { wr_err("chgrp: no such group (groupadd NAME)."); return; }
    full_path(p, a);
    u32 sz;
    if (!fs_stat(a, &sz)) { wr_err("chgrp: no such file or folder."); return; }
    if (!user_is_admin() && fs_owner(a) != user_uid()) { wr_err("chgrp: it is not yours."); return; }
    struct perm *e = 0;
    for (int i = 0; i < pn; i++) if (!strcmp(PT[i].path, a)) e = &PT[i];
    if (!e) { if (pn >= PERM_N) { wr_err("chgrp: too many entries."); return; } e = &PT[pn++]; memset(e, 0, sizeof *e); ksprintf(e->path, "%s", a); e->mode = 0755; }
    ksprintf(e->group, "%s", g);
    save_perms();
    kprintf("%s: group %s\n", a, g);
}
static int admin_only(void) { if (user_is_admin()) return 1; wr_err("Only the administrator can do this (or: sudo ...)."); return 0; }
void cmd_groupadd(char *arg)
{
    if (!need_tables() || !admin_only()) return;
    char g[16]; word(arg, g, sizeof g);
    if (!g[0]) { kprintf("Usage: groupadd NAME\n"); return; }
    if (grp_find(g)) { wr_err("groupadd: the group already exists."); return; }
    if (gn >= GRP_N) { wr_err("groupadd: too many groups."); return; }
    int gid = 1000; for (int i = 0; i < gn; i++) if (GT[i].gid >= gid) gid = GT[i].gid + 1;
    struct grp *e = &GT[gn++]; memset(e, 0, sizeof *e); ksprintf(e->name, "%s", g); e->gid = gid;
    save_groups();
    kprintf("Group %s (%d) added.\n", g, gid);
}
void cmd_groupdel(char *arg)
{
    if (!need_tables() || !admin_only()) return;
    char g[16]; word(arg, g, sizeof g);
    struct grp *e = grp_find(g);
    if (!e) { wr_err("groupdel: no such group."); return; }
    if (!strcmp(g, "sudo")) { wr_err("groupdel: the sudo group stays."); return; }
    int i = e - GT; memmove(&GT[i], &GT[i + 1], (gn - i - 1) * sizeof *e); gn--;
    save_groups();
    kprintf("Group %s removed.\n", g);
}
static void member_set(const char *user, const char *group, int add)
{
    struct grp *e = grp_find(group);
    if (!e) { wr_err("No such group (groupadd NAME)."); return; }
    if (add && perm_member(user, group)) { kprintf("%s is already in %s.\n", user, group); return; }
    if (add) {
        if (strlen(e->members) + strlen(user) + 2 >= sizeof e->members) { wr_err("The group is full."); return; }
        if (e->members[0]) scat(e->members, ",");
        scat(e->members, user);
    } else {
        char out[160] = ""; int l = strlen(user);
        for (const char *p = e->members; *p; ) {
            const char *s = p; while (*p && *p != ',') p++;
            if (!(p - s == l && !memcmp(s, user, l))) { if (out[0]) scat(out, ","); int k = strlen(out); memcpy(out + k, s, p - s); out[k + (p - s)] = 0; }
            if (*p) p++;
        }
        ksprintf(e->members, "%s", out);
    }
    save_groups();
    kprintf(add ? "%s added to %s.\n" : "%s removed from %s.\n", user, group);
}
/* usermod -aG ГРУППА ИМЯ ; gpasswd -d ИМЯ ГРУППА */
void cmd_usermod(char *arg)
{
    if (!need_tables() || !admin_only()) return;
    char f[8], g[16], u[16];
    const char *q = word(arg, f, sizeof f); q = word(q, g, sizeof g); word(q, u, sizeof u);
    if (strcmp(f, "-aG") || !g[0] || !u[0]) { kprintf("Usage: usermod -aG GROUP USER\n"); return; }
    if (!user_exists(u)) { wr_err("No such user (see users)."); return; }
    member_set(u, g, 1);
}
void cmd_gpasswd(char *arg)
{
    if (!need_tables() || !admin_only()) return;
    char f[8], u[16], g[16];
    const char *q = word(arg, f, sizeof f); q = word(q, u, sizeof u); word(q, g, sizeof g);
    if (!strcmp(f, "-a") && u[0] && g[0]) { member_set(u, g, 1); return; }
    if (!strcmp(f, "-d") && u[0] && g[0]) { member_set(u, g, 0); return; }
    kprintf("Usage: gpasswd -a USER GROUP | gpasswd -d USER GROUP\n");
}
void cmd_groups(char *arg)
{
    if (!need_tables()) return;
    char u[16]; word(arg, u, sizeof u);
    if (!u[0]) ksprintf(u, "%s", user_name()[0] ? user_name() : "admin");
    kprintf("%s :", u);
    for (int i = 0; i < gn; i++) if (perm_member(u, GT[i].name)) kprintf(" %s", GT[i].name);
    kprintf("\n");
}
void cmd_id(char *arg)
{
    if (!need_tables()) return;
    char u[16]; word(arg, u, sizeof u);
    int self = !u[0];
    if (self) ksprintf(u, "%s", user_name()[0] ? user_name() : "admin");
    kprintf("uid=%d(%s)%s groups=", self ? user_uid() : user_uid_of(u), u, self && user_is_admin() ? " admin" : "");
    int k = 0;
    for (int i = 0; i < gn; i++) if (perm_member(u, GT[i].name)) kprintf("%s%d(%s)", k++ ? "," : "", GT[i].gid, GT[i].name);
    kprintf("\n");
}
/* sudo КОМАНДА: администратору — сразу; группе sudo — после своего пароля (на 5 минут) */
static u32 sudo_until; static int sudo_uid = -1;
void cmd_sudo(char *arg)
{
    arg = (char *)skip(arg);
    if (!*arg) { kprintf("Usage: sudo COMMAND\n"); return; }
    if (user_is_admin()) { shell_exec(arg); return; }
    if (!need_tables()) return;
    if (!perm_member(user_name(), "sudo")) { wr_err("You are not in the sudo group. This will be reported."); klog("sudo: refused"); return; }
    if (sudo_uid != user_uid() || timer_ticks() > sudo_until) {
        char pw[32];
        kprintf("[sudo] password for %s: ", user_name());
        shell_read_line(pw, 30, 1);
        if (!user_check_password(pw)) { memset(pw, 0, sizeof pw); wr_err("Sorry, try again."); klog("sudo: wrong password"); return; }
        memset(pw, 0, sizeof pw);
        sudo_uid = user_uid(); sudo_until = timer_ticks() + 300 * TIMER_HZ;
    }
    { char l[100]; ksprintf(l, "sudo: %s ran %.60s", user_name(), arg); klog(l); }
    user_sudo(1);
    shell_exec(arg);
    user_sudo(0);
}

/* ---------- остановленные службы (systemctl stop) ---------- */
int svc_held(const char *name)
{
    char b[400];
    int n = fs_read_file("/var/svc.hold", b, sizeof b - 1);
    if (n <= 0) return 0;
    b[n] = 0;
    int l = strlen(name);
    for (const char *p = b; *p; ) {
        if (!memcmp(p, name, l) && (p[l] == '\n' || !p[l] || p[l] == ' ')) return 1;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}

/* ---------- статический адрес ---------- */
#define NETF "/etc/network.conf"
static int ip_parse(const char *s, u32 *ip, int *bits)
{
    u32 v = 0; int part = 0, k = 0, x = 0;
    for (;; s++) {
        if (*s >= '0' && *s <= '9') { x = x * 10 + *s - '0'; k++; if (x > 255) return 0; continue; }
        if (!k) return 0;
        v |= (u32)x << (part * 8); part++; x = 0; k = 0;
        if (*s == '.' && part < 4) continue;
        break;
    }
    if (part != 4) return 0;
    *ip = v;
    if (bits) { *bits = -1; if (*s == '/') { int b = 0; s++; while (*s >= '0' && *s <= '9') b = b * 10 + *s++ - '0'; if (b < 1 || b > 32) return 0; *bits = b; } }
    return 1;
}
static u32 mask_of(int bits) { u32 m = bits >= 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> bits); return (m >> 24) | ((m >> 8) & 0xFF00) | ((m << 8) & 0xFF0000) | (m << 24); }
int net_static_get(u32 *ip, u32 *mask, u32 *gw, u32 *dns)    /* net.c: 1 — адрес задан руками */
{
    char b[200];
    int n = fs_ready() ? fs_read_file(NETF, b, sizeof b - 1) : -1;
    if (n <= 0) return 0;
    b[n] = 0;
    char w[5][24]; const char *p = b;
    for (int i = 0; i < 5; i++) p = word(p, w[i], 24);
    int bits;
    if (strcmp(w[0], "static") || !ip_parse(w[1], ip, &bits) || !ip_parse(w[3], gw, 0) || !ip_parse(w[4], dns, 0)) return 0;
    *mask = mask_of(bits < 0 ? 24 : bits);
    { u32 m; if (ip_parse(w[2], &m, 0)) *mask = m; }
    return 1;
}
static void ip_str4(u32 ip, char *o) { ksprintf(o, "%d.%d.%d.%d", ip & 255, ip >> 8 & 255, ip >> 16 & 255, ip >> 24); }
void cmd_ipconf(char *arg)
{
    char w[7][24]; const char *p = arg;
    for (int i = 0; i < 7; i++) p = word(p, w[i], 24);
    if (!w[0][0]) {
        u32 ip, m, g, d; char a[20], b[20], c[20], e[20];
        int st = net_static_get(&ip, &m, &g, &d);
        { u8 mac[6]; net_info(mac, &ip, &g, &m, &d); }
        ip_str4(ip, a); ip_str4(m, b); ip_str4(g, c); ip_str4(d, e);
        kprintf("%s\n  address %s  mask %s\n  gateway %s  dns %s\n", st ? "static (ipconf dhcp - automatic)" : "automatic (DHCP)", a, b, c, e);
        ipv6_info();
        return;
    }
    if (!user_is_admin()) { wr_err("Only the administrator can change the network (or: sudo ipconf ...)."); return; }
    if (!strcmp(w[0], "dhcp")) { fs_remove(NETF); kprintf("Automatic address (DHCP). Takes effect after a reboot (or: net restart).\n"); return; }
    u32 ip, gw, dns = 0; int bits;
    if (!strcmp(w[0], "static") && ip_parse(w[1], &ip, &bits) && !strcmp(w[2], "gw") && ip_parse(w[3], &gw, 0) && (!w[4][0] || (!strcmp(w[4], "dns") && ip_parse(w[5], &dns, 0)))) {
        char a[20], m[20], g[20], d[20], b[120];
        ip_str4(ip, a); ip_str4(mask_of(bits < 0 ? 24 : bits), m); ip_str4(gw, g); ip_str4(dns ? dns : gw, d);
        ksprintf(b, "static %s %s %s %s\n", a, m, g, d);
        if (fs_write_file(NETF, b, strlen(b)) < 0) { wr_err("Can not write /etc/network.conf."); return; }
        kprintf("Saved: %s mask %s gateway %s dns %s. Takes effect after a reboot (or: net restart).\n", a, m, g, d);
        return;
    }
    kprintf("Usage: ipconf                      - show\n"
            "       ipconf static 192.168.1.50/24 gw 192.168.1.1 dns 1.1.1.1\n"
            "       ipconf dhcp                 - automatic again\n");
}

/* ---------- обратный прокси ----------
   /etc/proxy.conf: «ИМЯ ПОРТ» в строке, например
       cloud.myhome.duckdns.org 8100
       cal.myhome.duckdns.org   5232
   Запрос на это имя (порт 80 или 443) веб-сервер передаёт службе на
   этом порту (127.0.0.1) и возвращает ответ. Так снаружи открыт один
   порт 443 (HTTPS), а внутри — сколько угодно служб.
   Команда: proxy add ИМЯ ПОРТ | proxy del ИМЯ | proxy */
#define PROXYF "/etc/proxy.conf"
int proxy_port(const char *hp)
{
    if (!hp) return 0;
    char h[64]; int k = 0;
    while (*hp > ' ' && *hp != ':' && *hp != '/' && k < 63) { char c = *hp++; h[k++] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
    h[k] = 0;
    if (!k) return 0;
    char b[1024];
    int n = fs_read_file(PROXYF, b, sizeof b - 1);
    if (n <= 0) return 0;
    b[n] = 0;
    for (const char *p = b; *p; ) {
        char name[64], port[8];
        const char *q = word(p, name, sizeof name); q = word(q, port, sizeof port);
        if (!strcmp(name, h)) { int v = 0; for (const char *s = port; *s >= '0' && *s <= '9'; s++) v = v * 10 + *s - '0'; return v > 0 && v < 65536 ? v : 0; }
        while (*q && *q != '\n') q++;
        p = *q ? q + 1 : q;
    }
    return 0;
}
void proxy_pass(int port, char *req, int len, int (*w)(const void *, int), int secure)
{
    u32 client = tcp_peer_ip();
    tcp_aux(1);
    if (!tcp_connect(0x0100007F, port)) {                  /* 127.0.0.1 */
        tcp_aux(0);
        static const char e[] = "HTTP/1.0 502 Bad Gateway\r\nContent-Type: text/plain\r\nContent-Length: 34\r\n\r\nThe service behind it is not up.\n";
        w(e, sizeof e - 1);
        return;
    }
    char *eol = req; while (eol < req + len && *eol != '\n') eol++;
    if (eol < req + len) eol++;
    char *v = eol - 1; while (v > req && *v != 'H') v--;     /* «HTTP/1.1» -> «HTTP/1.0»: служба закроет соединение после ответа */
    if (v > req && !memcmp(v, "HTTP/1.1", 8)) v[7] = '0';
    char xf[96];
    ksprintf(xf, "X-Forwarded-For: %d.%d.%d.%d\r\nX-Forwarded-Proto: %s\r\n", client & 255, client >> 8 & 255, client >> 16 & 255, client >> 24, secure ? "https" : "http");
    int ok = tcp_write(req, eol - req) && tcp_write(xf, strlen(xf)) && tcp_write(eol, req + len - eol);
    u8 *buf = (u8 *)(HI_TASK_MEM + 0x331000);       /* 4 КБ (прокси — только при 128 МБ и больше) */
    if (!mem_ok()) { tcp_close(); tcp_aux(0); return; }
    u32 idle = timer_ticks();
    while (ok) {
        int n = tcp_read(buf, 4096, 500);
        if (n < 0) break;
        if (!n) { if (timer_ticks() - idle > 30 * TIMER_HZ) break; continue; }
        idle = timer_ticks();
        tcp_aux(0);
        int r = w(buf, n);
        tcp_aux(1);
        if (r < 0 || r == 0) break;
    }
    tcp_close();
    tcp_aux(0);
}
void cmd_proxy(char *arg)
{
    char a[8], h[64], p[8];
    const char *q = word(arg, a, sizeof a); q = word(q, h, sizeof h); word(q, p, sizeof p);
    char b[1024], o[1100];
    int n = fs_read_file(PROXYF, b, sizeof b - 1); if (n < 0) n = 0; b[n] = 0;
    if (!a[0]) { kprintf("%s", n ? b : "No proxy names yet: proxy add cloud.example.org 8100\n"); return; }
    if (!user_is_admin()) { wr_err("Only the administrator (or: sudo proxy ...)."); return; }
    for (char *s = h; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32;
    if ((strcmp(a, "add") && strcmp(a, "del")) || !h[0] || (!strcmp(a, "add") && !p[0])) { kprintf("Usage: proxy add NAME PORT | proxy del NAME | proxy\n"); return; }
    int k = 0, l = strlen(h);
    for (const char *s = b; *s; ) {                       /* все строки, кроме этого имени */
        const char *e = s; while (*e && *e != '\n') e++;
        if (!(e - s > l && !memcmp(s, h, l) && s[l] == ' ') && e > s && k + (e - s) + 2 < (int)sizeof o) { memcpy(o + k, s, e - s); k += e - s; o[k++] = '\n'; }
        s = *e ? e + 1 : e;
    }
    if (!strcmp(a, "add")) { if (k + l + 10 >= (int)sizeof o) { wr_err("proxy: too many names."); return; } ksprintf(o + k, "%s %s\n", h, p); k += strlen(o + k); }
    if (fs_write_file(PROXYF, o, k) < 0) { wr_err("proxy: can not write /etc/proxy.conf."); return; }
    kprintf("%s\n", !strcmp(a, "add") ? "Added. Open http(s)://NAME - it goes to that port." : "Removed.");
}

/* ---------- время: timedatectl ---------- */
static u32 last_sync_tick; static int last_sync_ok = -1;
void cmd_timedatectl(char *arg)
{
    arg = (char *)skip(arg);
    if (!strcmp(arg, "sync") || !strcmp(arg, "set-ntp") || !strncmp(arg, "set-ntp ", 8)) {
        last_sync_ok = clock_sync(); last_sync_tick = timer_ticks();
        kprintf("%s\n", last_sync_ok ? "Synchronized with pool.ntp.org." : "The time server did not answer.");
        if (last_sync_ok) klog("timedatectl: clock synchronized (NTP)");
        return;
    }
    struct datetime t; rtc_read(&t);
    int tz = (int)fs_setting_get(SET_TZ) - 64;
    kprintf("               Local time: %04d-%02d-%02d %02d:%02d:%02d\n", t.year, t.month, t.day, t.hour, t.min, t.sec);
    kprintf("                Time zone: UTC%c%d:%02d\n", tz < 0 ? '-' : '+', (tz < 0 ? -tz : tz) / 4, (tz < 0 ? -tz : tz) % 4 * 15);
    kprintf("System clock synchronized: %s\n", last_sync_ok == 1 ? "yes" : last_sync_ok == 0 ? "no (last try failed)" : "not yet this boot (timedatectl sync)");
    if (last_sync_ok >= 0) kprintf("            Last sync try: %u min ago\n", (timer_ticks() - last_sync_tick) / TIMER_HZ / 60);
    kprintf("              NTP service: %s\n", "the unattended service syncs every 6 hours");
}

/* ---------- (4.3) коды с телефона: TOTP (Google Authenticator, Aegis, FreeOTP) ----------
   /etc/totp: «ИМЯ СЕКРЕТ_BASE32». Включено — при входе после пароля спросит 6 цифр.
   По сети (страница управления, SSH, почта, облако) — пароль и сразу код слитно:
   «мойпароль123456». totp on — включить себе, totp off — выключить, totp — состояние. */
#define TOTPF "/etc/totp"
/* SHA-1 и HMAC здесь свои: те, что в модуле (crypto.c), ядру не видны */
static u32 rol(u32 x, int c) { return x << c | x >> (32 - c); }
static void s1_block(u32 h[5], const u8 *b)
{
    u32 w[80], a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) w[i] = (u32)b[4 * i] << 24 | b[4 * i + 1] << 16 | b[4 * i + 2] << 8 | b[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        u32 f = i < 20 ? (bb & c) | (~bb & d) : i < 40 ? bb ^ c ^ d : i < 60 ? (bb & c) | (bb & d) | (c & d) : bb ^ c ^ d;
        u32 k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
        u32 t = rol(a, 5) + f + e + k + w[i]; e = d; d = c; c = rol(bb, 30); bb = a; a = t;
    }
    h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e;
}
static void k_sha1(const u8 *d, int n, u8 out[20])
{
    u32 h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    u8 blk[64]; int i = 0;
    for (; i + 64 <= n; i += 64) s1_block(h, d + i);
    int r = n - i; memcpy(blk, d + i, r); blk[r++] = 0x80;
    if (r > 56) { memset(blk + r, 0, 64 - r); s1_block(h, blk); r = 0; }
    memset(blk + r, 0, 56 - r);
    u32 bits = (u32)n * 8; blk[56] = blk[57] = blk[58] = 0; blk[59] = n >> 29; blk[60] = bits >> 24; blk[61] = bits >> 16; blk[62] = bits >> 8; blk[63] = bits;
    s1_block(h, blk);
    for (int j = 0; j < 5; j++) { out[4 * j] = h[j] >> 24; out[4 * j + 1] = h[j] >> 16; out[4 * j + 2] = h[j] >> 8; out[4 * j + 3] = h[j]; }
}
static void k_hmac_sha1(const u8 *key, int kl, const u8 *m, int n, u8 out[20])
{
    u8 k[64], b[64 + 64], ih[20];
    memset(k, 0, 64); memcpy(k, key, kl > 64 ? 64 : kl);
    for (int i = 0; i < 64; i++) b[i] = k[i] ^ 0x36;
    memcpy(b + 64, m, n > 64 ? 64 : n);
    k_sha1(b, 64 + (n > 64 ? 64 : n), ih);
    for (int i = 0; i < 64; i++) b[i] = k[i] ^ 0x5C;
    memcpy(b + 64, ih, 20);
    k_sha1(b, 84, out);
}
static void k_random(u8 *o, int n) { u32 a[10] = { (u32)(unsigned long)o, (u32)n }; if (crypto_op(0, a) != 1) for (int i = 0; i < n; i++) o[i] = (u8)(timer_ticks() * 2654435761u >> (i % 24)) ^ (u8)i; }
static const char B32[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
static int b32_dec(const char *s, u8 *o, int max)
{
    u32 buf = 0; int bits = 0, n = 0;
    for (; *s && n < max; s++) {
        const char *p = 0; for (int i = 0; i < 32; i++) if (B32[i] == *s) p = B32 + i;
        if (!p) continue;
        buf = buf << 5 | (u32)(p - B32); bits += 5;
        if (bits >= 8) { o[n++] = buf >> (bits - 8); bits -= 8; }
    }
    return n;
}
static int totp_secret(const char *user, u8 *key)            /* длина ключа или 0 — не включено */
{
    char b[1024];
    int n = fs_read_file(TOTPF, b, sizeof b - 1);
    if (n <= 0) return 0;
    b[n] = 0;
    int l = strlen(user);
    for (char *p = b; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        if (!memcmp(p, user, l) && p[l] == ' ') { char c = *e; *e = 0; int k = b32_dec(p + l + 1, key, 32); *e = c; return k; }
        p = *e ? e + 1 : e;
    }
    return 0;
}
static u32 totp_at(const u8 *key, int kl, u32 step)
{
    u8 msg[8] = { 0, 0, 0, 0, step >> 24, step >> 16, step >> 8, step }, h[20];
    k_hmac_sha1(key, kl, msg, 8, h);
    int o = h[19] & 15;
    return ((u32)(h[o] & 0x7F) << 24 | h[o + 1] << 16 | h[o + 2] << 8 | h[o + 3]) % 1000000;
}
static u32 totp_used[4];                                      /* код нельзя ввести дважды (подсмотрели) */
static int totp_code_ok(const u8 *key, int kl, const char *code)
{
    u32 c = 0; int k = 0;
    for (; code[k] >= '0' && code[k] <= '9'; k++) c = c * 10 + code[k] - '0';
    if (k != 6 || code[k]) return 0;
    u32 step = clock_utc_now() / 30;
    for (int d = -1; d <= 1; d++) if (totp_at(key, kl, step + d) == c) {
        u32 tag = (step + d) ^ c;
        for (int i = 0; i < 4; i++) if (totp_used[i] == tag) return 0;
        totp_used[step % 4] = tag;
        return 1;
    }
    return 0;
}
int totp_on(const char *user) { u8 k[32]; return totp_secret(user[0] ? user : "admin", k) > 0; }
int totp_check(const char *user, const char *code) { u8 k[32]; int kl = totp_secret(user[0] ? user : "admin", k); return !kl || totp_code_ok(k, kl, code); }
/* пароль по сети: «пароль» + 6 цифр слитно. 1 — код верный (или не включён); pass укорачивается */
int totp_split(const char *user, char *pass)
{
    if (!totp_on(user)) return 1;
    int l = strlen(pass);
    if (l < 6) return 0;
    int ok = totp_check(user, pass + l - 6);
    pass[l - 6] = 0;
    return ok;
}
static int totp_write(const char *user, const char *sec)       /* sec = 0 — убрать */
{
    char b[1024], o[1100]; int k = 0, l = strlen(user);
    int n = fs_read_file(TOTPF, b, sizeof b - 1); if (n < 0) n = 0; b[n] = 0;
    for (const char *p = b; *p; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        if (!(e - p > l && !memcmp(p, user, l) && p[l] == ' ') && e > p && k + (e - p) + 2 < 1000) { memcpy(o + k, p, e - p); k += e - p; o[k++] = '\n'; }
        p = *e ? e + 1 : e;
    }
    if (sec) { ksprintf(o + k, "%s %s\n", user, sec); k += strlen(o + k); }
    user_sudo(1);                                               /* /etc пишет система */
    int r = fs_write_file(TOTPF, o, k) >= 0;
    user_sudo(0);
    return r;
}
/* включить: новый секрет, показать, проверить код. 1 — включено */
int totp_setup(const char *user)
{
    u8 key[20]; char sec[40]; k_random(key, 20);
    for (int i = 0; i < 32; i++) { int bit = i * 5; int v = ((key[bit / 8] << 8 | (bit / 8 + 1 < 20 ? key[bit / 8 + 1] : 0)) >> (11 - bit % 8)) & 31; sec[i] = B32[v]; }
    sec[32] = 0;
    kprintf("\nIn the phone app (Google Authenticator, Aegis, FreeOTP): + , \"Enter a setup key\":\n");
    kprintf("  account: Runix %s\n  key:     ", user);
    set_color(YELLOW, BLACK);
    for (int i = 0; i < 32; i++) { kprintf("%c", sec[i]); if (i % 4 == 3 && i < 31) kprintf(" "); }
    shell_set_color(0);
    kprintf("\n  (time based, 6 digits, 30 seconds)\n");
    for (int t = 0; t < 3; t++) {
        char c[12];
        kprintf("Type the 6 digits the app shows now (empty - cancel): ");
        shell_read_line(c, 10, 0);
        if (!c[0]) { kprintf("Cancelled: codes stay off.\n"); return 0; }
        if (totp_code_ok(key, 20, c)) {
            if (!totp_write(user, sec)) { kprintf("Can not write /etc/totp.\n"); return 0; }
            set_color(LIGHTGREEN, BLACK); kprintf("Codes are on. Logging in now asks the password, then the code.\n"); shell_set_color(0);
            kprintf("Over the network (admin page, SSH, mail) type the password and the code together: password123456\n");
            klog("totp: turned on");
            return 1;
        }
        kprintf("Wrong code (is the clock right? timedatectl). Again.\n");
    }
    return 0;
}
void cmd_totp(char *arg)
{
    arg = (char *)skip(arg);
    const char *u = user_name()[0] ? user_name() : "admin";
    if (!strcmp(arg, "on")) { if (totp_on(u)) kprintf("Already on (totp off - remove).\n"); else totp_setup(u); return; }
    if (!strcmp(arg, "off")) {
        if (!totp_on(u)) { kprintf("Codes are off.\n"); return; }
        char c[12]; kprintf("Code from the app: "); shell_read_line(c, 10, 0);
        if (!totp_check(u, c)) { wr_err("Wrong code."); return; }
        totp_write(u, 0); kprintf("Codes are off.\n"); klog("totp: turned off");
        return;
    }
    kprintf("Codes from the phone (TOTP) for %s: %s\n  totp on - turn on, totp off - turn off\n", u, totp_on(u) ? "ON" : "off");
}

/* ---------- (4.3) https: какой сертификат у веб-сервера; поставить новый (Let's Encrypt) ---------- */
int https_reload;                                           /* tlss перечитает ключ и сертификат */
void cmd_https(char *arg)
{
    arg = (char *)skip(arg);
    if (!memcmp(arg, "use ", 4)) {                          /* https use КЛЮЧ СЕРТИФИКАТ — от пакета acme */
        if (!user_is_admin()) { wr_err("Only the administrator."); return; }
        char k[FS_PATH_MAX], c[FS_PATH_MAX]; const char *p = skip(arg + 4); int i = 0;
        while (*p > ' ' && i < FS_PATH_MAX - 1) k[i++] = *p++; k[i] = 0; p = skip(p); i = 0;
        while (*p > ' ' && i < FS_PATH_MAX - 1) c[i++] = *p++; c[i] = 0;
        if (!mem_ok()) { wr_err("Needs 128 MB of memory or more."); return; }
        u8 *b = (u8 *)(HI_TASK_MEM + 0x334000); u8 d[32];   /* 8 КБ: 0x334000..0x336000 */
        int kl = fs_read_file(k, d, 32), cl = fs_read_file(c, b, 0x2000);
        if (kl != 32 || cl < 100 || cl >= 0x2000 || b[0] != 0x30) { wr_err("Bad key or certificate file."); return; }
        user_sudo(1);
        int ok = fs_write_file("/etc/https.key", d, 32) >= 0 && fs_write_file("/etc/https.crt", b, cl) >= 0;
        user_sudo(0);
        memset(d, 0, 32);
        if (!ok) { wr_err("Can not write /etc."); return; }
        https_reload = 1;
        klog("https: new certificate installed");
        kprintf("HTTPS: new certificate is on (%d bytes).\n", cl);
        return;
    }
    if (!strcmp(arg, "self")) {                             /* вернуть свой сертификат */
        if (!user_is_admin()) { wr_err("Only the administrator."); return; }
        user_sudo(1); fs_remove("/etc/https.key"); fs_remove("/etc/https.crt"); fs_remove("/var/acme/cert.info"); user_sudo(0);
        https_reload = 1; kprintf("HTTPS: back to the own certificate (made at the next connection).\n");
        return;
    }
    u32 sz = 0, sz2; int t = fs_stat("/etc/https.crt", &sz);
    kprintf("HTTPS certificate: %s", t == 1 ? "" : "not made yet\n");
    if (t == 1) kprintf("/etc/https.crt, %d bytes%s\n", sz, fs_stat("/var/acme/cert.info", &sz2) == 1 ? " (from acme: Let's Encrypt)" : " (own, self-signed)");
    kprintf("  https use KEY CRT - install (the acme package does it), https self - own certificate again\n");
}
