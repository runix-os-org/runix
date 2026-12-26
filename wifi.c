/* ============================================================
   wifi.c — Wi-Fi и "где мы запущены".

   Внутри VirtualBox ("песочницы") у Runix нет Wi-Fi-карты:
   VirtualBox даёт гостю только проводную. Интернет при этом
   идёт через Wi-Fi компьютера-хозяина (Mac). Поэтому Wi-Fi мы
   показываем "глазами Mac": помощник tools/mac_helper.py на Mac
   отвечает на http://10.0.2.2:8000/wifi — к какой сети подключён
   Mac и какие сети он видит.

   На настоящем компьютере (не в песочнице) Runix ищет Wi-Fi-карту
   на шине PCI и честно говорит, что драйвера для неё пока нет.
   ============================================================ */
#include "runix.h"

struct wifi_net wifi_nets[WIFI_MAX];
int wifi_count = -1;                    /* -1 — ещё не узнавали */
struct wifi_net wifi_current;           /* сеть, к которой подключён Mac */
int wifi_connected;
static int task_started;

/* ------------------------------------------------------------
   Где мы: CPUID лист 1, бит 31 в ECX — "работаю под гипервизором"
   (так виртуальные машины честно говорят о себе). VirtualBox ещё
   и ставит свои устройства PCI с кодом производителя 0x80EE.
   ------------------------------------------------------------ */
int machine_is_virtualbox(void)
{
    return pci_find(0x80EE, 0xCAFE) >= 0 || pci_find(0x80EE, 0xBEEF) >= 0;
}

/* Бит "hypervisor" ставят не все виртуальные машины (VirtualBox 6.1
   для типа "Other" — нет), поэтому смотрим и на устройства PCI */
int machine_is_virtual(void)
{
    u32 a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    return ((c >> 31) & 1) || machine_is_virtualbox();
}

const char *machine_name(void)
{
    if (machine_is_virtualbox()) return "VirtualBox (a sandbox)";
    if (machine_is_virtual()) return "a virtual machine (a sandbox)";
    return "a real computer (not a sandbox)";
}

/* Сила сигнала в "палочках" 1..4 */
int wifi_bars(int rssi)
{
    return rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -75 ? 2 : 1;
}

/* ------------------------------------------------------------
   Спросить помощника на Mac. 1 — получилось.
   ------------------------------------------------------------ */
static void parse_line(char *line, struct wifi_net *n, int *is_current)
{
    char *f[5] = { 0 };
    int k = 0;
    f[k++] = line;
    for (char *p = line; *p && k < 5; p++) if (*p == '|') { *p = 0; f[k++] = p + 1; }
    memset(n, 0, sizeof(*n));
    *is_current = f[0] && strcmp(f[0], "current") == 0;
    if (f[1]) { int l = strlen(f[1]); memcpy(n->ssid, f[1], l < 31 ? l : 31); }
    if (f[2]) { int ok; n->rssi = atoi(f[2], &ok); }
    if (f[3]) { int ok; n->channel = atoi(f[3], &ok); }
    if (f[4]) n->secure = strcmp(f[4], "open") != 0;
}

int wifi_refresh(void)
{
    static char buf[2048];
    if (!machine_is_virtual()) return 0;
    if (!net_up() && !net_init()) return 0;
    int len = http_get(str_to_ip("10.0.2.2"), 8000, "/wifi", (u8 *)buf, sizeof(buf) - 1);
    if (len < 0) { wifi_count = -1; return 0; }        /* помощник на Mac не запущен */
    buf[len] = 0;
    int count = 0, connected = 0;
    struct wifi_net cur;
    memset(&cur, 0, sizeof(cur));
    for (char *line = buf; *line; ) {
        char *end = line;
        while (*end && *end != '\n') end++;
        int last = !*end;
        *end = 0;
        if (*line) {
            struct wifi_net n;
            int is_cur;
            parse_line(line, &n, &is_cur);
            if (is_cur) { cur = n; connected = 1; }
            else if (count < WIFI_MAX) wifi_nets[count++] = n;
        }
        if (last) break;
        line = end + 1;
    }
    wifi_current = cur;
    wifi_connected = connected;
    wifi_count = count;
    return 1;
}

/* Фоновая задача: обновлять раз в минуту (для значка на столе) */
static void wifi_task(void)
{
    if (!machine_is_virtual()) wlan_ui(2, 0, 0, 0);     /* настоящая карта: подключиться к запомненной сети (не возвращается) */
    for (;;) {
        wifi_refresh();
        desk_redraw();
        sleep_ms(60000);
    }
}

void wifi_start_background(void)
{
    if (task_started || safe_mode) return;
    task_started = 1;
    task_create("wifi", wifi_task);
}

/* Подключить Mac к сети ssid (просим помощника на Mac). 1 — получилось; иначе причина в msg */
int wifi_join(const char *ssid, const char *pw, char *msg)
{
    static char path[400];
    static const char hx[] = "0123456789ABCDEF";
    int n = 0;
    const char *parts[2] = { ssid, pw };
    for (int k = 0; k < 2; k++) {
        const char *pre = k ? "&pw=" : "/wifi/join?ssid=";
        while (*pre) path[n++] = *pre++;
        for (const u8 *p = (const u8 *)parts[k]; *p && n < 380; p++) {
            int cp = *p < 128 ? *p : code_to_cp(*p);
            u8 b[3]; int nb = 0;
            if (cp < 0x80) b[nb++] = cp;
            else if (cp < 0x800) { b[nb++] = 0xC0 | cp >> 6; b[nb++] = 0x80 | (cp & 63); }
            else { b[nb++] = 0xE0 | cp >> 12; b[nb++] = 0x80 | (cp >> 6 & 63); b[nb++] = 0x80 | (cp & 63); }
            for (int i = 0; i < nb; i++) {
                if ((b[i] >= 'a' && b[i] <= 'z') || (b[i] >= 'A' && b[i] <= 'Z') || (b[i] >= '0' && b[i] <= '9')) path[n++] = b[i];
                else { path[n++] = '%'; path[n++] = hx[b[i] >> 4]; path[n++] = hx[b[i] & 15]; }
            }
        }
    }
    path[n] = 0;
    static char ans[128];
    int len = http_get(str_to_ip("10.0.2.2"), 8000, path, (u8 *)ans, sizeof(ans) - 1);
    memset(path, 0, sizeof(path));                       /* пароль не оставляем в памяти */
    if (len < 0) { ksprintf(msg, "%s", T("The helper on the Mac is not running (./repo.sh)")); return 0; }
    ans[len] = 0;
    while (len && (ans[len - 1] == '\n' || ans[len - 1] == '\r')) ans[--len] = 0;
    if (!strcmp(ans, "ok")) return 1;
    ksprintf(msg, "Wi-Fi: %s", ans);
    return 0;
}

/* youtube [слова] — открыть YouTube (поиск или ссылку) в браузере Mac через помощника.
   Само видео YouTube в Runix не показать: H.264/VP9 и огромный JavaScript. */
void cmd_youtube(char *arg)
{
    char url[300], path[700];                       /* (4.3) на стеке: переменным ядра тесно */
    static const char hx[] = "0123456789ABCDEF";
    while (*arg == ' ') arg++;
    if (!memcmp(arg, "https://", 8)) ksprintf(url, "%s", arg);
    else {
        ksprintf(url, "https://www.youtube.com/%s", arg[0] ? "results?search_query=" : "");
        int n = strlen(url);
        for (const u8 *p = (const u8 *)arg; *p && n < 280; p++) {        /* слова поиска: + и %XX (UTF-8) */
            int cp = *p < 128 ? *p : code_to_cp(*p);
            u8 b[3]; int nb = 0;
            if (cp < 0x80) b[nb++] = cp;
            else if (cp < 0x800) { b[nb++] = 0xC0 | cp >> 6; b[nb++] = 0x80 | (cp & 63); }
            else { b[nb++] = 0xE0 | cp >> 12; b[nb++] = 0x80 | (cp >> 6 & 63); b[nb++] = 0x80 | (cp & 63); }
            for (int i = 0; i < nb; i++) {
                if (b[i] == ' ') url[n++] = '+';
                else if ((b[i] >= 'a' && b[i] <= 'z') || (b[i] >= 'A' && b[i] <= 'Z') || (b[i] >= '0' && b[i] <= '9')) url[n++] = b[i];
                else { url[n++] = '%'; url[n++] = hx[b[i] >> 4]; url[n++] = hx[b[i] & 15]; }
            }
        }
        url[n] = 0;
    }
    ksprintf(path, "/youtube?url=");
    int n = strlen(path);
    for (const u8 *p = (const u8 *)url; *p && n < 690; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')) path[n++] = *p;
        else { path[n++] = '%'; path[n++] = hx[*p >> 4]; path[n++] = hx[*p & 15]; }
    }
    path[n] = 0;
    static char ans[64];
    if (!net_up() && !net_init()) { kprintf("youtube: no network\n"); return; }
    int len = http_get(str_to_ip("10.0.2.2"), 8000, path, (u8 *)ans, sizeof(ans) - 1);
    if (len < 0) { kprintf("youtube: start the helper on the Mac: cd ~/Runix/c && ./repo.sh\n"); return; }
    ans[len] = 0;
    if (!memcmp(ans, "ok", 2)) kprintf("YouTube opened on the Mac: %s\n", url);
    else kprintf("youtube: %s\n", ans);
}

/* Wi-Fi-карты на шине PCI (для настоящего компьютера).
   Класс 0x0D — беспроводные; 0x02 подкласс 0x80 — "другая сетевая",
   так часто числятся Wi-Fi-карты. */
static const char *vendor_name(u16 v)
{
    switch (v) {
    case 0x8086: return "Intel";
    case 0x10EC: return "Realtek";
    case 0x14E4: return "Broadcom";
    case 0x168C: return "Qualcomm Atheros";
    case 0x14C3: return "MediaTek";
    case 0x1814: return "Ralink";
    }
    return "unknown maker";
}

int wifi_find_cards(void (*report)(u16 vendor, u16 device, const char *maker))
{
    int found = 0;
    for (int bus = 0; bus < 16; bus++)                  /* (4.4) ноутбучные карты — на мостах PCIe (шина 1..15) */
        for (int dev = 0; dev < 32; dev++) {
            outl(0xCF8, 0x80000000u | bus << 16 | dev << 11);
            u32 id = inl(0xCFC);
            if ((id & 0xFFFF) == 0xFFFF || !id) continue;
            outl(0xCF8, 0x80000000u | bus << 16 | dev << 11 | 8);
            u32 cls = inl(0xCFC) >> 16;                 /* класс и подкласс */
            /* Atheros (168C) часто называет себя "Ethernet" (0x0200), хотя это Wi-Fi */
            if ((cls >> 8) == 0x0D || cls == 0x0280 || ((id & 0xFFFF) == 0x168C && cls == 0x0200) || ath5k_known(id & 0xFFFF, id >> 16) || ath9k_known(id & 0xFFFF, id >> 16)) {
                found++;
                if (report) report(id & 0xFFFF, id >> 16, vendor_name(id & 0xFFFF));
            }
        }
    return found;
}

/* ------------------------------------------------------------
   (4.4) Модуль /sys/ath.bin — драйвер Wi-Fi Atheros (ath5k из iPXE).
   Грузится только когда нужен (wifi scan / connect на настоящем
   компьютере с картой Atheros). Лежит по адресу ATH_BASE (runix.h, 79 МБ),
   сжатый файл перед распаковкой — в ATH_BASE + 0x30000 (там потом буферы кадров).
   ------------------------------------------------------------ */
/* (4.4) карты, которые умеет /sys/ath.bin — тот же список, что ath5k_nics в ath/ath5k.c */
int ath5k_known(u32 ven, u32 dev)
{
    if ((ven == 0x10B7 || ven == 0xA727) && dev == 0x0013) return 1;   /* 3Com на чипе Atheros 5212 */
    if (ven != 0x168C) return 0;
    return dev == 0x0007 || dev == 0x0207 || dev == 0x1014 || (dev >= 0x0011 && dev <= 0x001D);
}
/* (4.5) карты для /sys/ath9.bin: 1 — Atheros (ath9/, ath9k; 0030 AR9300, 0032 AR9485), 2 — Realtek (rtl/, rtl818x) */
int ath9k_known(u32 ven, u32 dev)
{
    u32 id = ven << 16 | dev;
    if (id == 0x10EC8180 || id == 0x10EC8185 || id == 0x11863300 || id == 0x17996001 || id == 0x17996020 || id == 0x1799700F || id == 0x1799701F) return 2;
    return ven == 0x168C && (dev == 0x0023 || dev == 0x0024 || dev == 0x0027 || (dev >= 0x0029 && dev <= 0x002E) || dev == 0x0030 || dev == 0x0032);
}
static int (*ath_api)(int, int, char *);
/* (4.5) драйвер и ACPI — на стеке 128 КБ: 16 КБ стека задачи им мало (паника на Acer 5315) */
struct deep { int (*fn)(int, int, char *); int op, n; char *buf; };
static int deep_go(const char *a) { const struct deep *d = (const struct deep *)a; 
    unsigned long at = (unsigned long)__builtin_frame_address(0), was = (unsigned long)a;
    return d->fn(d->op | (at > was || was - at > 4096 ? DEEP : 0), d->n, d->buf);   /* DEEP — стек сменили: под нами почти 128 КБ */
}
int deep_call(int (*fn)(int, int, char *), int op, int n, char *buf)
{
    struct deep d = { fn, op, n, buf };
    return big_stack_run(deep_go, (const char *)&d);
}
int ath_call(int op, int n, char *buf)
{
    if (!ath_api) {
        static int tried;
        if (tried) return -1;
        tried = 1;
        if (!himem_ok()) { klog("wifi: /sys/ath.bin needs 96 MB of memory"); return -1; }
        u8 *tmp = (u8 *)(ATH_BASE + 0x30000);          /* там потом буферы кадров */
        int k = fs_read_file("/sys/ath.bin", tmp, 0x18000);
        if (k < 12 || memcmp(tmp, "RXZ1", 4)) { klog("wifi: no /sys/ath.bin (Atheros Wi-Fi driver)"); return -1; }
        u32 raw = tmp[4] | tmp[5] << 8 | tmp[6] << 16 | (u32)tmp[7] << 24;
        if (raw > ATH_MAX || inflate(tmp + 10, k - 10, (u8 *)ATH_BASE, ATH_MAX) != (int)raw) { klog("wifi: /sys/ath.bin is broken"); return -1; }
        const struct ext_header *h = (const struct ext_header *)ATH_BASE;
        if (h->magic != ATH_MAGIC || h->build_id != BUILD_ID) { klog("wifi: /sys/ath.bin is from another build"); return -1; }
        if (h->bss_start < ATH_BASE || h->bss_end > ATH_BASE + ATH_MAX) { klog("wifi: /sys/ath.bin is too big"); return -1; }
        memset((void *)h->bss_start, 0, h->bss_end - h->bss_start);
        paging_exec(ATH_BASE, ATH_MAX);
        ath_api = (int (*)(int, int, char *))(void *)h->api;
        klog("wifi: Atheros driver loaded (/sys/ath.bin)");
    }
    return deep_call(ath_api, op, n, buf);
}
/* (4.4) ACPI (батарея, клавиши Fn) — тоже в модуле ath.bin: ядру тесно */
int aml_battery(int *pct, int *charging)
{
    int r[2];
    if (ath_call(2, 0, (char *)r) <= 0) return 0;
    *pct = r[0]; *charging = r[1];
    return 1;
}
int aml_poll(void) { int d = 0; return ath_call(3, 0, (char *)&d) < 0 ? 0 : d; }
int aml_lid(void) { int d = -1; return ath_call(5, 0, (char *)&d) < 0 ? -1 : d; }   /* (4.4) крышка: 1 открыта, 0 закрыта, -1 нет */
void cmd_acpi(char *arg) { if (ath_call(4, 0, arg) < 0) kprintf("No /sys/ath.bin (hardware module) - ACPI is not available.\n"); }

/* ------------------------------------------------------------
   Команда wifi
   ------------------------------------------------------------ */
static void bars_text(int rssi)
{
    int b = wifi_bars(rssi);
    for (int i = 1; i <= 4; i++) putch(i <= b ? '#' : '.');
}

void cmd_wifi(char *arg)
{
    if (arg && *arg) { wlan_cmd(arg); return; }             /* (3.3) настоящий Wi-Fi: wlan.c в модуле */
    (void)arg;
    kprintf("Runix is running on %s.\n", machine_name());
    if (!machine_is_virtual()) {
        kprintf("Looking for Wi-Fi cards on the PCI bus...\n");
        wlan_cmd("cards");
        return;
    }
    kprintf("A sandbox has no Wi-Fi card of its own. The internet goes\n"
            "through the Wi-Fi of the host computer - here is what it sees:\n\n");
    if (!wifi_refresh()) {
        shell_set_color(LIGHTRED);
        kprintf("No answer from the helper. On the Mac run: ~/Runix/c/repo.sh\n");
        shell_set_color(0);
        return;
    }
    if (wifi_connected) {
        shell_set_color(LIGHTGREEN);
        kprintf("Connected: %s  [", wifi_current.ssid);
        bars_text(wifi_current.rssi);
        kprintf("]  %d dBm, channel %d\n\n", wifi_current.rssi, wifi_current.channel);
        shell_set_color(0);
    } else kprintf("The host is not connected to Wi-Fi.\n\n");
    kprintf("Networks around (%d):\n", wifi_count);
    for (int i = 0; i < wifi_count; i++) {
        struct wifi_net *n = &wifi_nets[i];
        int me = wifi_connected && strcmp(n->ssid, wifi_current.ssid) == 0;
        shell_set_color(me ? LIGHTGREEN : 0);
        kprintf("  [");
        bars_text(n->rssi);
        kprintf("] %s %s", n->secure ? "lock" : "open", n->ssid);
        for (int k = strlen(n->ssid); k < 24; k++) putch(' ');
        kprintf("%d dBm  ch %d\n", n->rssi, n->channel);
    }
    shell_set_color(0);
}
