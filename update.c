/* ============================================================
   update.c — обновление Runix без флешки (Настройки > Обновление,
   команда update).

   Сборка (make.sh) кладёт свежие файлы и подписанный список
   manifest.txt в repo/update/ (64 бита — repo/update64/). Runix
   ищет их на Mac (http://mac:8000/, разработка) и на runix-os.org.

   (4.7) В два шага, чтобы система никогда не осталась наполовину новой:
     1. СКАЧАТЬ. Подпись списка верна — качаем файлы в /sys/new, каждый
        сверяем с SHA-256 из списка. Файлы, которые не изменились, не
        качаем. Пропал интернет — докачаем потом. Всё на месте —
        появляется файл /sys/new/ready.
     2. ПОСТАВИТЬ — при следующем включении (upd_boot), пока ничего
        ещё не работает. Старые файлы и ядро уезжают в /sys/prev,
        новые — на их места (это переименование, доли секунды), ядро —
        в свои секторы (400..699, 264..399, 1..99, 101..263), и ещё одна
        перезагрузка. Пропал свет посередине — продолжим с того же места.
   Из /sys/prev прошлую версию можно вернуть: кнопкой, командой
   update back или из меню восстановления (F8 при запуске).
   Строки в списке: "put КУДА ОТКУДА". Размеры и "что нового" — upd.txt.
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
static char upd_list[8192];            /* список файлов: ставим или возвращаем — одно за раз */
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

static char sver[16];                              /* что лежит на сайте */
static u32 sbuild;
static volatile int upd_busy;                      /* список сейчас читает другая задача (фоновая проверка или загрузка) */
static void upd_lock(void) { for (int i = 0; upd_busy && i < 300; i++) sleep_ms(50); upd_busy = 1; }   /* не дольше 15 с */

static void parse(void)
{
    sbuild = 0;
    ksprintf(sver, "?");
    for (char *p = manifest; *p; ) {
        if (!memcmp(p, "build ", 6)) { int ok; sbuild = (u32)atoi(p + 6, &ok); }
        if (!memcmp(p, "version ", 8)) { int k = 0; for (char *q = p + 8; *q && *q != '\n' && k < 15; q++) sver[k++] = *q; sver[k] = 0; }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}
static int get_list(void)
{
    u8 *d;
    int n = fetch_manifest(&d);
    if (n <= 0 || n >= (int)sizeof(manifest)) return 0;
    memcpy(manifest, d, n); manifest[n] = 0; manifest_len = n;
    parse();
    return 1;
}
static u32 num_file(const char *path)              /* число из маленького файла (0 — нет) */
{
    char t[16]; int ok, n = fs_read_at(path, 0, t, 15);
    if (n <= 0) return 0;
    t[n] = 0;
    for (int i = 0; i < n; i++) if (t[i] < '0' || t[i] > '9') t[i] = 0;
    return (u32)atoi(t, &ok);
}

/* Тихо спросить: есть ли сборка новее? 1 — да (версия — в ver) */
int update_check(char *ver)
{
    if (ramdisk_active() || upd_busy) return 0;
    upd_lock();
    int ok = get_list();
    upd_busy = 0;
    if (!ok) return 0;
    ksprintf(ver, "%s", sver);
    return sbuild > (u32)BUILD_ID;
}

/* (3.6) один файл именно этой сборки (модуль JavaScript, когда на дискете ему нет места):
   список подписан автором Runix, у файла верный SHA-256 — иначе -1 */
static u8 sig[512];
static int update_get_do(const char *name, u8 **out);
/* (4.7) большие модули лежат и на самой флешке Runix (пустое место между разделами, make_usb.sh), а после установки —
   в конце раздела EFI (install.c): без интернета и без скачивания. Блок: 0 — ath9.bin, 320 — ext2.bin; только от этой сборки */
static int local_get(const char *name, u8 **out)
{
    static u8 m[512];
    int js = !strcmp(name, "ext2.bin");
    if (!js && strcmp(name, "ath9.bin")) return -1;
    u8 *t = (u8 *)0x1980000;                         /* конец памяти загрузок: сюда достают только файлы больше 13 МБ */
    for (int from = 0; from < 5; from++) {           /* 0 - флешка, 1..4 - разделы диска */
        u32 at = MODS_USB;
        if (from) {                                 /* диск, на который установили */
            at = 0;
            if (ramdisk_active() || !fs_on_hard_disk() || !ata_read(0, m) || m[510] != 0x55 || m[511] != 0xAA) continue;
            u8 *p = m + 446 + (from - 1) * 16; u32 st, sz; memcpy(&st, p + 8, 4); memcpy(&sz, p + 12, 4);
            if (p[4] == 0xEF && sz == 2048) at = st + sz - MODS_SECT;
            else if (p[4] == 0x7F) at = st + sz;     /* рядом с другой системой: сразу за разделом Runix */
            if (!at) continue;
        } else if (!usb_disk_present()) continue;
        if (js) at += 320;
        if (!(from ? ata_read(at, t) : usb_disk_read(at, 1, t)) || memcmp(t, js ? "RJS2-BIN" : "RATH9BIN", 8)) continue;
        u32 len, id;
        memcpy(&len, t + 8, 4); memcpy(&id, t + 12, 4);
        if (id != (u32)BUILD_ID || len < 12 || len > (js ? MODS_SECT - 321 : 319) * 512u) continue;
        int ok = 1;
        for (u32 s = 0; ok && s < len; s += from ? 512 : 4096) ok = from ? ata_read(at + 1 + s / 512, t + s) : usb_disk_read(at + 1 + s / 512, 8, t + s);
        if (!ok) continue;
        klog(from ? "update: the module is taken from the disk" : "update: the module is taken from the flash drive");
        *out = t;
        return (int)len;
    }
    return -1;
}
int update_get(const char *name, u8 **out) { upd_lock(); int r = local_get(name, out); if (r < 0) r = update_get_do(name, out); upd_busy = 0; return r; }
static int update_get_do(const char *name, u8 **out)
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

/* ============================================================
   (4.7) Шаг 1: скачать в /sys/new
   ============================================================ */
#define UBUF ((u8 *)0xC00000)                      /* та же память, что у загрузок (web.c DL_BIG); при включении свободна */
#define UMAX 0x400000
#define UN 160                                     /* файлов в обновлении */
enum { U_NONE, U_OK, U_NEW, U_LOAD, U_READY, U_BAD };
static int ust;                                    /* что показывать в Настройках */
static char umsg[100];
static int ucon;                                   /* 1 — печатать в консоль (команда update) */
static u32 utotal, udone, ucur, udrawn;
static char uinfo[4096];                           /* upd.txt: размеры и "что нового" */

static int bad(const char *m) { ust = U_BAD; ksprintf_n(umsg, sizeof(umsg), "%s", m); if (ucon) kprintf("update: %s\n", m); return 0; }
static const char *base(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }

/* i-й файл списка: 1 — есть. После строк put — загрузчик и ядро (dst пустой) */
static int item(int i, char *dst, char *src)
{
    for (char *p = manifest; *p; ) {
        if (!memcmp(p, "put ", 4) && !i--) {
            int k = 0; p += 4;
            while (*p && *p != ' ' && *p != '\n' && k < FS_PATH_MAX - 1) dst[k++] = *p++;
            dst[k] = 0; k = 0;
            if (*p == ' ') p++;
            while (*p && *p != '\n' && k < 63) src[k++] = *p++;
            src[k] = 0;
            return 1;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    dst[0] = 0;
    if (i > 1) return 0;
    ksprintf(src, "%s", i ? "kernel4.bin" : "boot.bin");
    return 1;
}
static void at_new(char *o, const char *src) { ksprintf_n(o, FS_PATH_MAX, "/sys/new/%s", base(src)); }
static void at_prev(char *o, const char *dst) { ksprintf_n(o, FS_PATH_MAX, "/sys/prev/%s", base(dst)); }
static int is_file(const char *p) { u32 s; return fs_stat(p, &s) == 1; }
static int same(const char *path, const char *src)  /* файл на диске — тот самый, из списка? */
{
    if (!is_file(path)) return 0;
    int n = fs_read_file(path, UBUF, UMAX);
    return n > 0 && sign_file_ok(manifest, manifest_len, src, UBUF, n);
}
static void clear_dir(const char *dir)                   /* убрать папку с файлами */
{
    static struct fs_item it[UN + 8];
    int n = fs_list(dir, it, UN + 8);
    for (int i = 0; i < n; i++) { char p[FS_PATH_MAX]; ksprintf_n(p, sizeof(p), "%s/%s", dir, it[i].name); fs_remove(p); }
    if (n >= 0) fs_remove(dir);
}

static u32 size_of(const char *src)                 /* "size ИМЯ БАЙТ" из upd.txt */
{
    int l = strlen(src), ok;
    for (char *p = uinfo; *p; ) {
        if (!memcmp(p, "size ", 5) && !memcmp(p + 5, src, l) && p[5 + l] == ' ') {
            char t[12]; int k = 0;
            for (char *q = p + 6 + l; *q >= '0' && *q <= '9' && k < 11; q++) t[k++] = *q;
            t[k] = 0;
            return (u32)atoi(t, &ok);
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}

static void show(void)
{
    if (ucon) { kprintf("\r  %u / %u KB   ", (udone + ucur) / 1024, utotal / 1024); return; }
    desk_redraw(); desk_flush();
}
static void on_bytes(int n)
{
    ucur = n;
    if (timer_ticks() - udrawn < TIMER_HZ / 5) return;
    udrawn = timer_ticks();
    show();
}

/* список, подпись, "что нового". 1 — вышла новая версия */
static int look(void)
{
    if (ramdisk_active()) return bad("Runix runs from a flash drive. Install it on the disk first.");
    u8 *d;
    if (!get_list()) return bad("No answer from runix-os.org. Check the internet.");
    if (sbuild <= (u32)BUILD_ID) { ust = U_OK; return 0; }
    int sl = fetch("manifest.txt.sig", &d);
    if (sl <= 0 || sl > (int)sizeof(sig)) return bad("No answer from runix-os.org. Check the internet.");
    memcpy(sig, d, sl);
    if (!sign_check(manifest, manifest_len, sig, sl)) return bad("This update is not signed by the author of Runix. Not installing it.");
    uinfo[0] = 0;
    int n = fetch("upd.txt", &d);
    if (n > 0 && n < (int)sizeof(uinfo) && sign_file_ok(manifest, manifest_len, "upd.txt", d, n)) { memcpy(uinfo, d, n); uinfo[n] = 0; }
    ust = U_NEW;
    if (num_file("/sys/new/ready") == sbuild) ust = U_READY;   /* уже скачано: ждёт перезагрузки */
    return 1;
}

static int stage(void)
{
    static u8 need[UN];
    char dst[FS_PATH_MAX], src[64], p[FS_PATH_MAX];
    u8 *d;
    int cnt = 0;
    if (!user_is_admin()) return bad("Only an administrator can update Runix.");
    ust = U_LOAD; utotal = udone = ucur = 0; umsg[0] = 0;
    show();
    fs_mkdir("/sys/new");
    fs_remove("/sys/new/ready");
    for (int i = 0; item(i, dst, src); i++, cnt++) {
        if (i >= UN) return bad("The list of files is too long.");
        at_new(p, src);
        need[i] = !(dst[0] && same(dst, src)) && !same(p, src);
        if (need[i]) utotal += size_of(src);
        else if (dst[0] && same(dst, src)) fs_remove(p);
    }
    if (fs_free_bytes() < utotal + 1024 * 1024) return bad("Not enough free space on the disk.");
    for (int i = 0; i < cnt; i++) {
        if (!need[i]) continue;
        item(i, dst, src); at_new(p, src);
        int n = -1;
        for (int k = 0; k < 3 && n < 0; k++) {
            if (key_ready() && getkey() == 27) { ust = U_NEW; ksprintf(umsg, "Stopped. The next time it will go on from the same place."); return 0; }
            ucur = 0;
            http_progress = on_bytes;
            n = fetch(src, &d);
            http_progress = 0;
            if (n < 0) sleep_ms(1000);
        }
        if (n < 0) return bad("The internet is gone. The old system is fine, press the button again later.");
        if (!sign_file_ok(manifest, manifest_len, src, d, n)) return bad("A file was changed on the way. The old system is fine.");
        kernel_unlock = 1;
        int ok = fs_write_file(p, d, n);
        kernel_unlock = 0;
        if (!ok) return bad(fs_error());
        udone += n; ucur = 0;
        show();
    }
    char t[16];
    ksprintf(t, "%u", sbuild);
    if (!fs_write_file("/sys/new/manifest.txt", manifest, manifest_len) || !fs_write_file("/sys/new/manifest.sig", sig, 256)
        || !fs_write_file("/sys/new/ready", t, strlen(t))) return bad(fs_error());
    fs_remove("/etc/upd.skip");
    ust = U_READY;
    klog("update: downloaded, waiting for a restart");
    return 1;
}

/* ============================================================
   (4.7) Шаг 2: при включении, до всего остального
   ============================================================ */
static void say(const char *t)
{
    if (splash_active()) splash_step(T(t)); else kprintf("  %s\n", t);
    klog(t);
}
static void restart(void)                           /* сразу после включения: сохранять ещё нечего */
{
    fs_setting_set(SET_DIRTY, 0);
    irq_off();
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ;
    outb(0x64, 0xFE);
    for (;;) halt();
}
static int put_boot(const char *file)               /* загрузчик; подпись диска и таблица разделов — старые */
{
    static u8 b[512], old[512];
    if (fs_read_file(file, b, 512) != 512 || b[510] != 0x55 || b[511] != 0xAA || !disk_read(0, old)) return 0;
    memcpy(b + 440, old + 440, 70);
    return disk_write(0, b);
}
static int move(const char *from, const char *to)   /* файл — на место; владелец — система */
{
    if (!is_file(from)) return 1;
    if (is_file(to) && !fs_remove(to)) return 0;
    return fs_rename(from, to);
}

static int apply(void)
{
    char dst[FS_PATH_MAX], src[64], p[FS_PATH_MAX], q[FS_PATH_MAX];
    manifest_len = fs_read_file("/sys/new/manifest.txt", (u8 *)manifest, sizeof(manifest) - 1);
    int sl = fs_read_file("/sys/new/manifest.sig", sig, sizeof(sig));
    if (manifest_len <= 0 || sl <= 0) return 0;
    manifest[manifest_len] = 0;
    if (!sign_check(manifest, manifest_len, sig, sl)) return 0;
    parse();
    if (sbuild < (u32)BUILD_ID) return 0;
    if (sbuild > (u32)BUILD_ID) {
        for (int i = 0; item(i, dst, src); i++) {    /* всё на месте и целое? */
            at_new(p, src);
            if (!same(p, src) && !(dst[0] && same(dst, src))) return 0;
        }
        if (!is_file("/sys/new/going")) {            /* прошлая версия — в /sys/prev */
            char *const list = upd_list;
            ksprintf(list, "%s %u\n", RUNIX_VERSION, (u32)BUILD_ID);
            int n = strlen(list);
            clear_dir("/sys/prev");
            if (!fs_mkdir("/sys/prev")) return 0;
            for (int i = 0; item(i, dst, src); i++) {
                at_new(p, src);
                if (dst[0] && is_file(p) && n < (int)sizeof(upd_list) - FS_PATH_MAX - 4) { ksprintf_n(list + n, sizeof(upd_list) - n, "%c%s\n", is_file(dst) ? '+' : '-', dst); n += strlen(list + n); }
            }
            static u8 b[512];
            if (!disk_read(0, b) || !fs_write_file("/sys/prev/boot.bin", b, 512)) return 0;
            kguard_save("/sys/prev/kernel.bin");     /* нет подписи или места — просто не будет возврата */
            if (!fs_write_file("/sys/prev/list", list, n) || !fs_write_file("/sys/new/going", "1", 1)) return 0;
        }
        for (int last = 0; last < 2; last++)         /* модуль ядра — последним, сразу перед ядром */
            for (int i = 0; item(i, dst, src); i++) {
                if (!dst[0] || (strcmp(dst, "/sys/ext.bin") == 0) != last) continue;
                at_new(p, src); at_prev(q, dst);
                if (!is_file(p)) continue;
                if (is_file(dst) && !is_file(q) && !fs_rename(dst, q)) return -1;
                if (!move(p, dst)) return -1;
                fs_set_owner(dst, OWNER_SYSTEM);
            }
        if (!kguard_put("/sys/runix-kernel.sig", "/sys/new/kernel4.bin")) return -1;
        if (!put_boot("/sys/new/boot.bin")) return -1;
    }
    return 1;
}

static int undo(void)                                /* вернуть прошлую версию из /sys/prev */
{
    char *const list = upd_list;
    int n = fs_read_file("/sys/prev/list", (u8 *)list, sizeof(upd_list) - 1);
    if (n <= 0) return 0;
    list[n] = 0;
    const char *sg = is_file("/sys/prev/runix-kernel.sig") ? "/sys/prev/runix-kernel.sig" : "/sys/runix-kernel.sig";
    if (!kguard_good(sg, "/sys/prev/kernel.bin")) return 0;
    fs_mkdir("/sys/new");
    for (int last = 0; last < 2; last++)
        for (char *p = list; *p; ) {
            char l[FS_PATH_MAX + 2], q[FS_PATH_MAX];
            int k = 0;
            while (*p && *p != '\n') { if (k < FS_PATH_MAX) l[k++] = *p; p++; }
            l[k] = 0;
            if (*p) p++;
            if ((l[0] != '+' && l[0] != '-') || (strcmp(l + 1, "/sys/ext.bin") == 0) != last) continue;
            if (l[0] == '-') { fs_remove(l + 1); continue; }
            at_prev(q, l + 1);
            if (!is_file(q)) continue;               /* уже вернули (продолжаем после отключения света) */
            if (last && !move(l + 1, "/sys/new/ext.bin")) return -1;   /* пока ядро ещё новое, его модуль должен где-то лежать (ext.c) */
            if (!move(q, l + 1)) return -1;
        }
    if (!kguard_put("/sys/runix-kernel.sig", "/sys/prev/kernel.bin") || !put_boot("/sys/prev/boot.bin")) return -1;
    return 1;
}

static void upd_undo(void)
{
    say("Going back to the previous version...");
    u32 b = (u32)BUILD_ID;                           /* об этой сборке больше не напоминать */
    char t[16];
    ksprintf(t, "%u", b);
    kernel_unlock = 1;
    int r = undo();
    if (r > 0) { fs_write_file("/etc/upd.skip", t, strlen(t)); clear_dir("/sys/prev"); clear_dir("/sys/new"); }
    if (r >= 0) fs_remove("/etc/upd.back");
    kernel_unlock = 0;
    if (r > 0) restart();
    klog("update: can not go back - the saved version is damaged");
}

void upd_boot(void)
{
    if (ramdisk_active()) return;
    if (is_file("/etc/upd.back")) { upd_undo(); return; }
    if (!is_file("/sys/new/ready")) return;
    say("Installing the update...");
    kernel_unlock = 1;
    int r = apply();
    if (r > 0) { fs_write_file("/etc/upd.fresh", "1", 1); clear_dir("/sys/new"); }
    else if (!r) clear_dir("/sys/new");                   /* скачанное испорчено — старая система не тронута */
    kernel_unlock = 0;
    if (r > 0) restart();
    klog(r ? "update: disk error while installing" : "update: the downloaded files are damaged, nothing was changed");
}

static int can_back(char *ver)                       /* есть куда вернуться? ver — прошлая версия */
{
    char t[16];
    if (ramdisk_active() || !is_file("/sys/prev/kernel.bin")) return 0;
    int n = fs_read_at("/sys/prev/list", 0, t, 15), i = 0;
    for (; i < n && t[i] > ' '; i++) ver[i] = t[i];
    ver[i] = 0;
    return i > 0;
}

/* раз в день, фоном (стол, kbd_op KBD_UPD): 1 — показать "вышла новая версия" */
static int daily(void)
{
    char v[16];
    if (is_file("/etc/upd.fresh")) {
        char m[60];
        fs_remove("/etc/upd.fresh");
        ksprintf(m, "%s: Runix %s", T("The system is updated"), T(RUNIX_VERSION));
        notify(m);
    }
    if (is_file("/sys/new/ready")) return 0;
    if (!update_check(v) || upd_busy) return 0;
    upd_lock();                                      /* сразу проверить подпись и узнать, что нового: окно уже будет готово */
    int ok = look();
    upd_busy = 0;
    if (!ok) { ust = U_NONE; umsg[0] = 0; return 0; }
    return num_file("/etc/upd.skip") != sbuild;
}

/* ============================================================
   (4.7) Настройки > Обновление (apps.c): рисование и щелчки
   ============================================================ */
static u32 back_arm;                                 /* "вернуть" — вторым щелчком */
static int in_box(int x, int y, int bx, int by, int w) { return x >= bx && x < bx + w && y >= by && y < by + 15; }
static int news(int x, int y)                        /* "что нового" на языке системы */
{
    const char *tag = lang_is_ru() ? "ru " : "en ";
    int k = 0;
    for (char *p = uinfo; *p && k < 5; ) {
        if (!memcmp(p, tag, 3)) {
            char u[160], t[160]; int l = 0;
            for (char *q = p + 3; *q && *q != '\n' && l < 158; q++) u[l++] = *q;
            u[l] = 0;
            utf8_to_codes(u, t, sizeof(t));
            gfx_rect(x, y + k * 11 + 3, 3, 3, BLUE);
            gfx_text_fit(x + 8, y + k * 11, t, BLACK, 440, 0);
            k++;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return k;
}
static void upd_draw(int x, int y)
{
    char t[120], v[16];
    logo_draw(x + 10, y + 2, 64);
    ksprintf(t, "Runix %s \"%s\" (" RUNIX_SYMBOL ")", T(RUNIX_VERSION), T(RUNIX_ELEMENT));
    gfx_text(x + 90, y + 4, t, BLUE);
    gfx_text(x + 90, y + 18, T("Our own operating system"), BLACK);
    gfx_text(x + 90, y + 30, T(RUNIX_BITS[0] == '6' ? "Kernel: C, 64-bit, x86-64" : "Kernel: C, 32-bit, x86"), BLACK);
#ifdef DISTRO
    gfx_text(x + 90, y + 42, "Based on Runix " RUNIX_BASE, BLACK);   /* эту строку в своей системе оставляем */
#else
    gfx_text(x + 90, y + 42, T("Not Linux, not Windows"), BLACK);
#endif
    ksprintf(t, "%s " RUNIX_DATE ", %s " RUNIX_AUTHOR, T("Released"), T("author"));
    gfx_text(x + 90, y + 56, t, DARKGRAY);
    gfx_rect(x + 6, y + 74, 456, 1, DARKGRAY);

    if (ust == U_NONE && !ramdisk_active() && is_file("/sys/new/ready")) ust = U_READY;
    int live = ramdisk_active(), ly = y + 82;
    u16 c = BLACK;
    t[0] = 0;
    if (live) ksprintf(t, "%s", T("Runix runs from a flash drive. Install it on the disk first."));
    else if (ust == U_NONE) ksprintf(t, "%s", T("Updates come from runix-os.org, no flash drive needed."));
    else if (ust == U_OK) { ksprintf(t, "%s", T("You have the newest version.")); c = GREEN; }
    else if (ust == U_NEW) { ksprintf(t, "%s: Runix %s", T("New version"), T(sver)); c = BLUE; }
    else if (ust == U_LOAD) { ksprintf(t, "%s   (Esc - %s)", T("Downloading the update..."), T("stop")); c = BLUE; }
    else if (ust == U_READY) { ksprintf(t, "%s", T("Downloaded. It will be installed when the computer restarts.")); c = GREEN; }
    else { ksprintf_n(t, sizeof(t), "%s", T(umsg)); c = RED; }
    gfx_text_fit(x + 8, ly, t, c, 452, 0);
    if (live) return;
    if (ust == U_NEW || ust == U_LOAD || ust == U_READY) news(x + 10, ly + 15);
    if (ust == U_NEW && umsg[0]) gfx_text_fit(x + 8, ly + 72, T(umsg), DARKGRAY, 452, 0);
    if (ust == U_LOAD) {
        u32 got = udone + ucur, all = utotal ? utotal : 1;
        if (got > all) got = all;
        gfx_rect(x + 8, ly + 73, 330, 10, WHITE);
        gfx_frame(x + 8, ly + 73, 330, 10, DARKGRAY);
        gfx_rect(x + 10, ly + 75, (int)(got / 1024 * 326 / (all / 1024 + 1)), 6, BLUE);
        ksprintf(t, "%u / %u KB", got / 1024, utotal / 1024);
        gfx_text(x + 346, ly + 74, t, BLACK);
        return;
    }
    int by = ly + 88;
    if (ust == U_READY) {
        gfx_button(x + 8, by, 180, 15, T("Restart now"), GREEN);
        gfx_text_fit(x + 196, by + 4, T("or later"), DARKGRAY, 120, 0);
    } else if (ust == U_NEW) gfx_button(x + 8, by, 180, 15, T("Update"), GREEN);
    else gfx_button(x + 8, by, 180, 15, T("Check for updates"), BLUE);
    if (can_back(v)) {
        ksprintf(t, "%s %s", T(back_arm && timer_ticks() - back_arm < 8 * TIMER_HZ ? "Click again:" : "Go back to"), v);
        gfx_button(x + 322, by, 140, 15, t, DARKGRAY);
    }
}
static void upd_click(int x, int y)
{
    char v[16];
    int by = 82 + 88;
    if (ramdisk_active() || ust == U_LOAD) return;
    if (in_box(x, y, 8, by, 180)) {
        if (ust == U_READY) { lx_quit_wait(); reboot(); return; }
        int go = ust == U_NEW;
        umsg[0] = 0;
        upd_lock();
        if (go) stage();
        else {
            ust = U_BAD; ksprintf(umsg, "Looking for a new version...");
            desk_redraw(); desk_flush();
            if (look()) umsg[0] = 0;
        }
        upd_busy = 0;
    } else if (in_box(x, y, 322, by, 140) && can_back(v)) {
        if (!user_is_admin()) bad("Only an administrator can update Runix.");
        else if (!back_arm || timer_ticks() - back_arm >= 8 * TIMER_HZ) back_arm = timer_ticks() | 1;
        else if (fs_write_file("/etc/upd.back", "1", 1)) { lx_quit_wait(); reboot(); }
        else bad(fs_error());
    }
    desk_redraw();
}
int upd_op(int op, int *a)
{
    switch (op) {
    case 0: upd_draw(a[0], a[1]); return 0;
    case 1: upd_click(a[0], a[1]); return 0;
    case 2: return daily();
    case 5: { u32 z; return fs_stat("/data", &z) == 2 || fs_stat("/usb", &z) == 2 || data_make(0, 0); }   /* есть куда поставить Chrome? */
    case 3: { char v[16]; if (!can_back(v)) return 0; upd_undo(); return 0; }   /* меню восстановления */
    }
    return 0;
}

/* ---------- команда update ---------- */
void cmd_update(char *arg)
{
    char v[16];
    ucon = 1;
    if (!strcmp(arg, "back")) {
        if (!can_back(v)) kprintf("There is no previous version on the disk.\n");
        else if (!user_is_admin()) kprintf("Only an administrator can update Runix.\n");
        else {
            kprintf("Go back to Runix %s? The computer will restart (y/n) ", v);
            int k = getkey();
            kprintf("\n");
            if ((k == 'y' || k == 'Y') && fs_write_file("/etc/upd.back", "1", 1)) reboot();
        }
        ucon = 0;
        return;
    }
    kprintf("Looking for a new version of Runix...\n");
    upd_lock();
    int n = look();
    if (!n && ust == U_OK) { shell_set_color(LIGHTGREEN); kprintf("Runix is up to date (%s, build %u).\n", RUNIX_VERSION, (u32)BUILD_ID); shell_set_color(0); }
    if (n) {
        kprintf("Here:  Runix %s, build %u\nThere: Runix %s, build %u (%s)\n", RUNIX_VERSION, (u32)BUILD_ID, sver, sbuild, BASE);
        shell_set_color(LIGHTGREEN); kprintf("Signature: OK (signed by Runix).\n"); shell_set_color(0);
        if (!strcmp(arg, "check")) kprintf("A new version is ready: type update\n");
        else if (ust == U_READY || stage()) {
            kprintf("\nDownloaded. It will be installed when the computer restarts: type reboot\n");
        }
    }
    upd_busy = 0;
    ucon = 0;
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
