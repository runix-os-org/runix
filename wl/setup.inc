/* setup.inc — (4.7) "wifi driver": поставить закрытый драйвер Broadcom.
   Файл качает хозяин компьютера прямо с сайта Broadcom; в Runix его нет. Лицензия — из самого архива,
   сверяется SHA-256 (wl.c). Согласился — лежит на диске под именем WL_KEPT и дальше включается сам. */
#define WL_HOST "docs.broadcom.com"
#define WL_PATH "/docs-and-downloads/docs/linux_sta/" WL_FILE
#define GZ      ((u8 *)(WL_BASE + WL_MAX - 0x300000))    /* пока драйвер не включён, эта память свободна */
int wl_unpack(const u8 *gz, u32 n, int sha), wl_link(void);
const char *wl_license(u32 *n);
static const char *const wl_disk[] = { "/data", "/usb", 0 };
static int gz_from(const char *path)                /* файл с диска: 1 — прочитан весь */
{
    u32 z = 0, at = 0;
    if (fs_stat(path, &z) != 1 || z != WL_LEN) return 0;
    while (at < z) { u32 k = z - at > 0x40000 ? 0x40000 : z - at; if (fs_read_at(path, at, GZ + at, k) != (int)k) { ath_dbg("wl: %s can not be read", path); return 0; } at += k; }
    return 1;
}
static int deep_unpack(int op, int n, char *buf) { return wl_unpack(GZ, WL_LEN, 1); }
static int deep_link(int op, int n, char *buf) { return wl_link(); }
static int unpack(void) { return deep_call(deep_unpack, 0, 0, 0) > 0; }
static int kept(void)                               /* уже поставлен раньше — включить без вопросов */
{
    char p[60];
    for (int i = 0; wl_disk[i]; i++) { ksprintf(p, "%s/" WL_KEPT, wl_disk[i]); if (gz_from(p) && unpack() && deep_call(deep_link, 0, 0, 0) > 0) return 1; }
    return 0;
}
static int yes(const char *q)
{
    char a[16];
    kprintf("%s (yes/no): ", Tt(q)); shell_read_line(a, sizeof(a), 0);
    return !strcmp(a, "yes") || !strcmp(a, "y") || !strcmp(a, "да") || !strcmp(a, "Yes") || !strcmp(a, "Да");
}
static int no(const char *t) { shell_set_color(LIGHTRED); kprintf("%s\n", Tt(t)); shell_set_color(0); return -1; }
static int download(void)
{
    u32 got = 0; int bad = 0;
    kprintf("%s 0%%", Tt("Downloading..."));
    while (got < WL_LEN) {
        char r[48]; u32 n = WL_LEN - got > 0x80000 ? 0x80000 : WL_LEN - got;
        if (term_interrupted()) { kprintf("\n"); return no("Stopped."); }
        ksprintf(r, "bytes=%u-%u", got, got + n - 1);
        u32 ip = dns_lookup(WL_HOST);
        int k = ip ? http_fetch_range(ip, 443, WL_HOST, WL_PATH, r, GZ + got, (int)n, HTTP_BIG | HTTP_TLS) : -1;
        if (k != (int)n) { if (++bad > 5) { kprintf(" (%d)\n", k); return no("Can not download. This needs the internet through a cable or a phone (USB)."); } sleep_ms(1000 * bad); continue; }
        bad = 0; got += n; kprintf("\r%s %u%%", Tt("Downloading..."), got / (WL_LEN / 100 + 1) + (got == WL_LEN));
    }
    kprintf("\n");
    return 1;
}
static void show_license(void)                      /* по странице; q — хватит */
{
    u32 n = 0; const char *t = wl_license(&n); int col = 0, row = 0, W = 76, H = 18, z = putch_hook ? term_size() : 0; char a[8];
    if (z) { W = z & 0xFFFF; H = (z >> 16) - 2; if (W < 20) W = 20; if (H < 4) H = 4; }      /* окно Терминала бывает узким */
    for (u32 i = 0; i < n; i++) {
        u8 c = t[i];
        if (c == '\r') continue;
        if (c == '\t' || c == 0xA0) c = ' ';
        if (c >= 0x80) c = c == 0x92 ? '\'' : c == 0x93 || c == 0x94 ? '"' : '-';     /* кавычки и тире Windows */
        if (c == ' ') { int w = 1; while (i + w < n && (u8)t[i + w] > ' ') w++; if (col + w >= W) c = '\n'; }
        kprintf("%c", c);
        if (c != '\n') { col++; continue; }
        col = 0;
        if (++row % H == 0) { kprintf("%s ", Tt("Enter - more, q - to the question:")); shell_read_line(a, sizeof(a), 0); if (a[0] == 'q' || a[0] == 'Q') break; }
    }
    kprintf("\n");
}
/* 1 — драйвер загружен */
static int setup(void)
{
    char p[80]; int have = 0;
    if (wl_stage() == 1 || kept()) { kprintf("%s\n", Tt("The Broadcom driver is already installed.")); return 1; }
    if (!user_is_admin()) return no("Only the administrator can install drivers.");
    kprintf("%s\n", Tt("This Wi-Fi card works only with a driver made by Broadcom."));
    kprintf("%s\n", Tt("Runix does not contain it: the file is taken from Broadcom's own site."));
    kprintf("  https://" WL_HOST WL_PATH "\n");
    kprintf("%s\n", Tt("Size 2.9 MB. It is free, its code is closed."));
    kprintf("%s\n", Tt("Know before you agree: the driver is from 2015, Broadcom does not fix it any more,"));
    kprintf("%s\n", Tt("and it runs inside the kernel. Holes were found in it (CVE-2019-9501, CVE-2019-9502)."));
    kprintf("%s\n\n", Tt("If you do not need Wi-Fi, a cable is safer."));
    for (int i = 0; wl_disk[i] && !have; i++) { ksprintf(p, "%s/" WL_FILE, wl_disk[i]); if (gz_from(p)) { have = 1; kprintf("%s %s\n", Tt("The file is already here:"), p); } }
    if (!have) {
        if (!yes("Download it from Broadcom?")) {
            kprintf("  https://" WL_HOST WL_PATH "\n");
            kprintf("%s\n", Tt("No internet here? Download this file on another computer, put it on a USB drive and repeat: wifi driver"));
            return -1;
        }
        if (download() < 0) return -1;
    }
    if (!unpack()) return no("This is not the file Runix knows (the checksum is different). Nothing was installed.");
    kprintf("%s\n\n", Tt("The file is genuine. Now Broadcom's licence:"));
    show_license();
    if (!yes("Do you accept Broadcom's licence?")) return no("Not installed.");
    int saved = 0;
    for (int i = 0; wl_disk[i] && !saved; i++) {
        u32 at = 0, z;
        if (fs_stat(wl_disk[i], &z) != 2) continue;
        ksprintf(p, "%s/" WL_KEPT, wl_disk[i]);
        if (!fs_append(p, GZ, 0, 1)) continue;
        while (at < WL_LEN) { u32 k = WL_LEN - at > 0x40000 ? 0x40000 : WL_LEN - at; if (!fs_append(p, GZ + at, (int)k, 0)) break; at += k; }
        if (at == WL_LEN) saved = 1; else fs_remove(p);
    }
    if (saved) kprintf("%s %s\n", Tt("Saved:"), p); else kprintf("%s\n", Tt("No disk to save it on (/data or /usb): it works until the computer is turned off."));
    if (deep_call(deep_link, 0, 0, 0) <= 0) return no("The driver did not load. Details: wifi debug");
    return 1;
}
