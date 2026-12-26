/* ============================================================
   update.c — команда update: новая версия Runix с вашего Mac.

   На Mac сборка (make.sh) кладёт свежие файлы в repo/update/ и
   список manifest.txt, а ./repo.sh раздаёт их по адресу
   http://mac:8000/update/. Команда update:
     1. читает manifest.txt — какая там сборка (build) и версия;
     2. если она новее нашей — спрашивает и скачивает файлы;
     3. файлы — на свои места, а ядро — прямо в его секторы
        диска (400..699, 264..399, 1..99, 101..263) — так его читает
        загрузчик; новый загрузчик — в сектор 0 (таблицу разделов
        жёсткого диска не трогаем).
   В списке файлов строки "put КУДА ОТКУДА". Старые Runix (до 1.7)
   понимали только "file" — они такой список пропустят и ничего не
   поменяют: их загрузчик не умеет читать большое ядро.
   Потом — перезагрузка. Ядро пишем последним: если что-то не
   скачалось, старая система остаётся целой.
   ============================================================ */
#include "runix.h"

int web_fetch(const char *u, u8 **data);
int web_fetch_big(const char *u, u8 **data);

#ifdef __x86_64__
#define UPD "update64/"
#else
#define UPD "update/"
#endif
/* (с 3.0) откуда: сначала Mac (разработка), потом сайт Runix */
static const char *const bases[2] = { "http://mac:8000/" UPD, DISTRO_UPDATE_URL UPD };
static int base_i;
#define BASE bases[base_i]
static char manifest[12288];   /* манифест ~5,5 КБ; (3.6) было 16 КБ — место модулю */
static int manifest_len;

static int fetch(const char *name, u8 **d)
{
    char u[200];
    ksprintf(u, "%s%s", BASE, name);
    return web_fetch_big(u, d);
}
/* найти, где лежит обновление: manifest.txt */
static int fetch_manifest(u8 **d)
{
    for (base_i = 0; base_i < (DISTRO_UPDATE_URL[0] ? 2 : 1); base_i++) {   /* своя система без UPDATE_URL: только свой Mac */
        int n = fetch("manifest.txt", d); if (n > 0) return n; }
    base_i = 0;
    return -1;
}

/* Тихо спросить Mac: есть ли сборка новее? 1 — да (версия — в ver) */
int update_check(char *ver)
{
    if (ramdisk_active()) return 0;
    u8 *d;
    int n = fetch_manifest(&d);
    if (n <= 0 || n >= (int)sizeof(manifest)) return 0;
    memcpy(manifest, d, n); manifest[n] = 0;
    u32 build = 0;
    ksprintf(ver, "?");
    for (char *p = manifest; *p; ) {
        if (!memcmp(p, "build ", 6)) { int ok; build = (u32)atoi(p + 6, &ok); }
        if (!memcmp(p, "version ", 8)) { int k = 0; for (char *q = p + 8; *q && *q != '\n' && k < 15; q++) ver[k++] = *q; ver[k] = 0; }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return build > (u32)BUILD_ID;
}

/* (3.6) один файл именно этой сборки (модуль JavaScript, когда на дискете ему нет места):
   список подписан автором Runix, у файла верный SHA-256 — иначе -1 */
static u8 sig[512];
int update_get(const char *name, u8 **out)
{
    u8 *d;
    int n = fetch_manifest(&d), ok;
    if (n <= 0 || n >= (int)sizeof(manifest)) return -1;
    memcpy(manifest, d, n); manifest[n] = 0; manifest_len = n;
    if (memcmp(manifest, "build ", 6) || (u32)atoi(manifest + 6, &ok) != (u32)BUILD_ID) return -1;
    int sl = fetch("manifest.txt.sig", &d);
    if (sl <= 0 || sl > (int)sizeof(sig)) return -1;
    memcpy(sig, d, sl);
    if (!sign_check(manifest, manifest_len, sig, sl)) return -1;
    n = fetch(name, &d);
    if (n <= 0 || !sign_file_ok(manifest, manifest_len, name, d, n)) return -1;
    *out = d;
    return n;
}

static void update_do(char *arg);
void cmd_update(char *arg)                          /* (4.5) сектора и файлы ядра открыты только на время обновления */
{
    kernel_unlock = 1;
    update_do(arg);
    kernel_unlock = 0;
}
static void update_do(char *arg)
{
    int check_only = !strcmp(arg, "check");
    if (ramdisk_active()) { kprintf("update: Runix runs from a CD (Live CD) - install it first (install).\n"); return; }
    kprintf("Looking for a new version of Runix (your Mac, then runix-os.org) ...\n");
    u8 *d;
    int n = fetch_manifest(&d);
    if (n <= 0 || n >= (int)sizeof(manifest)) { kprintf("update: no answer (network?). Developers: on the Mac run ./make.sh, then ./repo.sh\n"); return; }
    kprintf("Found: %s\n", BASE);
    memcpy(manifest, d, n); manifest[n] = 0;
    u32 build = 0;
    char ver[16] = "?";
    for (char *p = manifest; *p; ) {
        if (!memcmp(p, "build ", 6)) { int ok; build = (u32)atoi(p + 6, &ok); }
        if (!memcmp(p, "version ", 8)) { int k = 0; for (char *q = p + 8; *q && *q != '\n' && k < 15; q++) ver[k++] = *q; ver[k] = 0; }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    kprintf("Here:  Runix %s, build %u\nThere: Runix %s, build %u\n", RUNIX_VERSION, (u32)BUILD_ID, ver, build);
    if (build <= (u32)BUILD_ID) { shell_set_color(LIGHTGREEN); kprintf("Runix is up to date.\n"); shell_set_color(0); return; }
    if (check_only) { kprintf("A new version is ready: type update\n"); return; }
    /* (3.3) подпись: список файлов подписан автором Runix? Иначе — ничего не ставим */
    manifest_len = n;
    {
        u8 *sg;
        int sl = fetch("manifest.txt.sig", &sg);
        if (sl > 0 && sl <= (int)sizeof(sig)) memcpy(sig, sg, sl);
        if (sl <= 0 || sl > (int)sizeof(sig) || !sign_check(manifest, manifest_len, sig, sl)) {
            shell_set_color(LIGHTRED);
            kprintf("update: this update is NOT signed by Runix (or was changed on the way) - not installing it.\n");
            shell_set_color(0);
            return;
        }
        shell_set_color(LIGHTGREEN); kprintf("Signature: OK (signed by Runix).\n"); shell_set_color(0);
    }
    int k = 'y';                                    /* "update yes" (Магазин): уже согласились */
    if (strcmp(arg, "yes")) { kprintf("Install the new version? Files of the system will be replaced (y/n) "); k = getkey(); }
    kprintf("%c\n", k >= ' ' && k < 127 ? k : ' ');
    if (k != 'y' && k != 'Y') { kprintf("Nothing changed.\n"); return; }
    /* 1. файлы (модуль, перевод, программы...) */
    int files = 0;
    for (char *p = manifest; *p; ) {                /* (3.3) список не портим: по нему проверяем хеши */
        char line[200];
        int ll = 0;
        while (*p && *p != '\n') { if (ll < 199) line[ll++] = *p; p++; }
        line[ll] = 0;
        if (*p) p++;
        if (memcmp(line, "put ", 4)) continue;
        char *dst = line + 4, *src = dst;
        while (*src && *src != ' ') src++;
        if (!*src) continue;
        *src++ = 0;
        int len = fetch(src, &d);
        if (len < 0) { kprintf("update: can not download %s - stopped, the old system is fine\n", src); return; }
        if (!sign_file_ok(manifest, manifest_len, src, d, len)) { kprintf("update: %s does not match the signed list - stopped, the old system is fine\n", src); return; }
        if (!fs_write_file(dst, d, len)) { kprintf("update: %s: %s\n", dst, fs_error()); return; }
        kprintf("  %s (%d bytes)\n", dst, len);
        files++;
    }
    /* 2. ядро — в его секторы */
    static u8 sec[512], boot[512];
    int bl = fetch("boot.bin", &d);
    if (bl != 512 || d[510] != 0x55 || d[511] != 0xAA || !sign_file_ok(manifest, manifest_len, "boot.bin", d, bl)) { kprintf("update: boot.bin is wrong - kernel not changed\n"); return; }
    memcpy(boot, d, 512);
    int len = fetch("kernel4.bin", &d);             /* ядро из 4 кусков; старые Runix ищут kernel.bin — его нет, и они ничего не трогают */
    if (len < 10000 || len > 698 * 512) { kprintf("update: the kernel file is wrong (%d bytes) - kernel not changed\n", len); return; }
    if (!sign_file_ok(manifest, manifest_len, "kernel4.bin", d, len)) { kprintf("update: the kernel does not match the signed list - kernel not changed\n"); return; }
    int nsec = (len + 511) / 512;
    for (int i = 0; i < nsec; i++) {
        memset(sec, 0, 512);
        int part = len - i * 512 > 512 ? 512 : len - i * 512;
        memcpy(sec, d + i * 512, part);
        u32 lba = i < 300 ? 400 + i : i < 436 ? 264 + (i - 300) : i < 535 ? 1 + (i - 436) : 101 + (i - 535);   /* четыре куска, как в boot.asm */
        if (!disk_write(lba, sec)) { kprintf("update: disk error while writing the kernel!\n"); return; }
    }
    if (!disk_read(0, sec)) { kprintf("update: disk error\n"); return; }
    memcpy(boot + 440, sec + 440, 70);              /* подпись диска и таблица разделов — старые */
    if (!disk_write(0, boot)) { kprintf("update: disk error while writing the boot sector!\n"); return; }
    shell_set_color(LIGHTGREEN);
    kprintf("Updated: %d files and the kernel (%d KB). Type reboot to start Runix %s.\n", files, len / 1024, ver);
    shell_set_color(0);
    char l[60];
    ksprintf(l, "Updated to build %u", build);
    klog(l);
}

/* (4.5) после обновления в /bin лежат и старая "chess", и новая "chess.rux": старую — убрать (при загрузке) */
void rux_tidy(void)
{
    struct fs_item *it = (struct fs_item *)(BIG(13) + 0x10000);
    int n = fs_list("/bin", it, 600);
    for (int i = 0; i < n; i++) {
        int l = strlen(it[i].name);
        if (it[i].is_dir || l < 5 || strcmp(it[i].name + l - 4, ".rux")) continue;
        char p[FS_PATH_MAX]; u8 h[8]; u32 s;
        ksprintf(p, "/bin/%s", it[i].name);
        p[5 + l - 4] = 0;
        if (fs_stat(p, &s) == 1 && (fs_read_at(p, 0, h, 8) < 4 || memcmp(h, "RUX1", 4))) fs_remove(p);
    }
}
