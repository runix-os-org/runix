/* ============================================================
   firewall.c — (4.3) свой брандмауэр: кому можно звонить на какой
   порт этого компьютера. Правила — /etc/firewall.conf, по строке:
       allow 8100 192.168.1.0/24     облако — только из дома
       deny  22   all                 SSH — никому
       allow all  all                 (последнее правило — для всех)
   Проверяются сверху вниз, первое подошедшее решает. Если у порта
   есть «allow», а адрес не подошёл ни к одному правилу — нельзя
   (одной строки «allow 8100 192.168.1.0/24» хватает). Нет правил
   для порта — (4.6) пускаем только из своей сети, а из интернета —
   лишь на сайт (80 и 443: его для того и включают). Открыть всем,
   как до 4.6: firewall allow all all. Команда firewall (shell.c).
   Проверка — в tcp.c, когда к нам звонят (SYN).
   ============================================================ */
#include "runix.h"

#define FW_CONF "/etc/firewall.conf"
#define FW_N 16
static struct { u16 port; u8 allow, any_port; u32 net, mask; } fw[FW_N];
static int fw_n, fw_loaded;
static u32 fw_drops, fw_ip; static u16 fw_port;   /* сколько не пустили; кого и куда — последний */
static char fwb[1024];                          /* файл правил (одна на всё: у 64-битного ядра тесно) */

static u32 ip_be(const char *s, int *ok)         /* "192.168.1.0" -> как в памяти (a.b.c.d) */
{
    u32 v = 0; int parts = 0;
    for (int i = 0; i < 4; i++) {
        int n = 0, k = 0;
        while (*s >= '0' && *s <= '9') { n = n * 10 + *s++ - '0'; k++; }
        if (!k || n > 255) { *ok = 0; return 0; }
        v |= (u32)n << (8 * i); parts++;
        if (i < 3) { if (*s != '.') { *ok = 0; return 0; } s++; }
    }
    *ok = parts == 4 && (*s == 0 || *s == '/' || *s == ' ');
    return v;
}
/* одна строка правила -> fw[fw_n]; 1 — разобрали */
static int fw_parse(const char *p)
{
    while (*p == ' ') p++;
    int allow;
    if (!memcmp(p, "allow ", 6)) { allow = 1; p += 6; } else if (!memcmp(p, "deny ", 5)) { allow = 0; p += 5; } else return 0;
    while (*p == ' ') p++;
    int any = 0; u32 port = 0;
    if (!memcmp(p, "all", 3)) { any = 1; p += 3; }
    else { int k = 0; while (*p >= '0' && *p <= '9') { port = port * 10 + *p++ - '0'; k++; } if (!k || port > 65535) return 0; }
    while (*p == ' ') p++;
    u32 net = 0, mask = 0;
    if (!memcmp(p, "all", 3) || !*p) { net = mask = 0; }
    else {
        int ok; net = ip_be(p, &ok);
        if (!ok) return 0;
        int bits = 32;
        while (*p && *p != '/' && *p != ' ') p++;
        if (*p == '/') { p++; bits = 0; while (*p >= '0' && *p <= '9') bits = bits * 10 + *p++ - '0'; if (bits > 32) return 0; }
        u32 m = bits ? 0xFFFFFFFFu << (32 - bits) : 0;            /* в обычном порядке -> как в памяти */
        mask = (m >> 24) | ((m >> 8) & 0xFF00) | ((m << 8) & 0xFF0000) | (m << 24);
        net &= mask;
    }
    if (fw_n >= FW_N) return 0;
    fw[fw_n].allow = (u8)allow; fw[fw_n].any_port = (u8)any; fw[fw_n].port = (u16)port; fw[fw_n].net = net; fw[fw_n].mask = mask;
    fw_n++;
    return 1;
}
void fw_load(void)
{
    char *b = fwb;
    fw_n = 0; fw_loaded = 1;
    int n = fs_ready() ? fs_read_file(FW_CONF, b, sizeof fwb - 1) : -1;
    if (n <= 0) return;
    b[n] = 0;
    for (char *p = b; *p; ) {
        char *e = p; while (*e && *e != '\n') e++;
        char c = *e; *e = 0;
        if (*p != '#') fw_parse(p);
        *e = c; p = c ? e + 1 : e;
    }
}
/* tcp.c: звонят с src на наш порт — пускать? */
int fw_allow(u32 src, u16 port)
{
    if ((src & 0xFF) == 127 || src == net_my_ip()) return 1;   /* (4.3) сам себе (обратный прокси) — всегда */
    if (!fw_loaded) fw_load();
    int listed = 0;                                   /* у порта есть «allow» — значит, остальным сюда нельзя */
    for (int i = 0; i < fw_n; i++) {
        if (!fw[i].any_port && fw[i].port != port) continue;
        if (fw[i].allow && !fw[i].any_port) listed = 1;
        if ((src & fw[i].mask) != fw[i].net) continue;
        if (!fw[i].allow) fw_drops++;
        return fw[i].allow;
    }
    if (!listed) {
        u8 mac[6]; u32 ip, gw, mask, dns; net_info(mac, &ip, &gw, &mask, &dns);
        if (port == 80 || port == 443 || (src & mask) == (ip & mask)) return 1;
        static u16 told[8]; static int nt; int k = 0; while (k < nt && told[k] != port) k++;      /* в журнал — один раз на порт */
        if (k == nt && nt < 8) { told[nt++] = port; char a[20], m[110]; ip_to_str(src, a); ksprintf(m, "firewall: %s is not from your network - port %u is closed for it (firewall allow %u all)", a, port, port); klog(m); }
    }
    fw_drops++; fw_ip = src; fw_port = port;
    return 0;
}

static void fw_show(void)
{
    for (int i = 0; i < fw_n; i++) {
        char a[24], port[8];
        if (fw[i].any_port) ksprintf(port, "all"); else ksprintf(port, "%u", fw[i].port);
        u32 m = fw[i].mask; int bits = 0; for (int k = 0; k < 32; k++) if (m >> k & 1) bits++;
        if (!m) ksprintf(a, "all"); else { char ip[20]; ip_to_str(fw[i].net, ip); ksprintf(a, "%s/%d", ip, bits); }
        kprintf("  %d. %s %s %s\n", i + 1, fw[i].allow ? "allow" : "deny ", port, a);
    }
    if (!fw_n || !fw[fw_n - 1].any_port || fw[fw_n - 1].mask) kprintf("%s\n", Tt("Other ports: your own network only; from the internet - only a site (80, 443)"));
    if (fw_drops) { kprintf("%s %u", Tt("Connections refused:"), fw_drops); if (fw_ip) { char a[20]; ip_to_str(fw_ip, a); kprintf(" (%s -> %u)", a, fw_port); } kprintf("\n"); }
}
void cmd_firewall(char *a)
{
    while (*a == ' ') a++;
    if (!fw_loaded) fw_load();
    if (!*a || !strcmp(a, "list")) {
        fw_show();
        kprintf("%s\n", Tt("firewall allow PORT FROM | deny PORT FROM | remove N | clear   (PORT: 8100 or all; FROM: 192.168.1.0/24, 10.0.0.5 or all)"));
        return;
    }
    if (!user_is_admin()) { kprintf("%s\n", Tt("Only the administrator can change the firewall.")); return; }
    char *b = fwb;
    int n = fs_read_file(FW_CONF, b, sizeof fwb - 200);
    if (n < 0) n = 0;
    b[n] = 0;
    if (!memcmp(a, "allow ", 6) || !memcmp(a, "deny ", 5)) {
        int was = fw_n;
        if (!fw_parse(a)) { kprintf("%s\n", Tt("Can not read this rule. Example: firewall allow 8100 192.168.1.0/24")); return; }
        fw_n = was;
        if (n && b[n - 1] != '\n') b[n++] = '\n';
        ksprintf(b + n, "%s\n", a); n += strlen(b + n);
    } else if (!memcmp(a, "remove ", 7)) {
        int ok, k = atoi(a + 7, &ok), idx = 0;
        if (!ok || k < 1) return;
        int o = 0;
        for (char *p = b; *p; ) {                              /* убрать k-е правило (комментарии оставить) */
            char *e = p; while (*e && *e != '\n') e++;
            int len = e - p + (*e ? 1 : 0);
            int rule = *p != '#' && (!memcmp(p, "allow ", 6) || !memcmp(p, "deny ", 5));
            if (rule) idx++;
            if (!(rule && idx == k)) { memmove(b + o, p, len); o += len; }
            p += len;
        }
        n = o;
    } else if (!strcmp(a, "clear")) n = 0;
    else { kprintf("%s\n", Tt("firewall allow PORT FROM | deny PORT FROM | remove N | clear")); return; }
    if (!fs_write_file(FW_CONF, b, n)) { kprintf("firewall: %s\n", fs_error()); return; }
    fw_load();                                          /* (перечитает в тот же fwb — b больше не нужен) */
    fw_show();
}
