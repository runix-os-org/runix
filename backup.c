/* ============================================================
   backup.c — резервная копия: backup и restore.

     backup            сохранить все файлы и настройки в архив
                       /backups/ГГГГ-ММ-ДД_ЧЧММ.pak
     restore           показать, какие копии есть
     restore ИМЯ       вернуть файлы и настройки из копии

   Архив — обычный .pak (archive.c): его можно и посмотреть
   командой unpack -l. Внутри ещё файл ".settings" — сектор
   настроек (имя, пароль, тема, язык...).
   Копия собирается в памяти (до 16 МБ), а не в буфере 256 КБ,
   как у pack. Не копируем: /sys, /trash, /tmp, сами /backups и
   чужие диски /mac, /usb, /data.
   ============================================================ */
#include "runix.h"

#define BK_BUF ((u8 *)0xC00000)                 /* 12..28 МБ: та же память, что у распаковки картинок */
#define BK_MAX 0x1000000
#define BK_ROOM (BK_MAX - 0x10000)              /* собираем до этого места: последние 64 КБ — списки папок (4.7: раньше 30 КБ в ядре) */
#define BK_DEPTH 8
_Static_assert(sizeof(struct fs_item) * 64 * BK_DEPTH <= 0x10000, "backup: списки папок не влезают");
#define NAME_LEN 64
struct pak_head { char name[NAME_LEN]; u32 size; } __attribute__((packed));

static u32 bk_len, bk_count, bk_skipped;
static const char *bk_err;

static int put(const char *name, const void *data, u32 size)
{
    if (strlen(name) >= NAME_LEN) { bk_skipped++; return 1; }
    if (bk_len + sizeof(struct pak_head) + size > BK_ROOM) { bk_err = "the backup would be bigger than 16 MB"; return 0; }
    struct pak_head h;
    memset(&h, 0, sizeof(h));
    memcpy(h.name, name, strlen(name));
    h.size = size;
    memcpy(BK_BUF + bk_len, &h, sizeof(h));
    bk_len += sizeof(h);
    bk_count++;
    if (data != BK_BUF + bk_len) memcpy(BK_BUF + bk_len, data, size);
    bk_len += size;
    return 1;
}

static int skip_dir(const char *path)
{
    return !strcmp(path, "/sys") || !strcmp(path, "/trash") || !strcmp(path, "/tmp") || !strcmp(path, "/backups") ||
           !strcmp(path, "/mac") || !strcmp(path, "/usb") || !strcmp(path, "/data");   /* чужие диски: и не наши, и читаются через ту же память */
}

static int add_tree(const char *path, int depth)
{
    if (depth >= BK_DEPTH) return 1;                /* (4.7) было > 8: девятый список писался за край */
    struct fs_item (*const items)[64] = (void *)(BK_BUF + BK_ROOM);             /* по списку на каждый уровень вложенности */
    int n = fs_list(path, items[depth], 64);
    for (int i = 0; i < n; i++) {
        char p[FS_PATH_MAX + 32];
        ksprintf(p, "%s/%s", strcmp(path, "/") ? path : "", items[depth][i].name);
        if (items[depth][i].is_dir) {
            if (skip_dir(p)) continue;
            if (!add_tree(p, depth + 1)) return 0;
            continue;
        }
        if (bk_len + sizeof(struct pak_head) + items[depth][i].size > BK_ROOM) { bk_err = "the backup would be bigger than 16 MB"; return 0; }
        u8 *dst = BK_BUF + bk_len + sizeof(struct pak_head);
        int len = fs_read_file(p, dst, BK_ROOM - bk_len - sizeof(struct pak_head));
        if (len < 0) { bk_skipped++; continue; }
        if (!put(p + 1, dst, len)) return 0;        /* без "/" в начале */
    }
    return 1;
}

/* Сделать копию. 1 — получилось; name — куда записали */
int backup_make(char *name)
{
    struct datetime t;
    rtc_read(&t);
    static struct fs_item probe[4];
    fs_list("/", probe, 4);                         /* сначала: список корня спрашивает Mac (/mac) — через ту же память */
    bk_len = 8; bk_count = 0; bk_skipped = 0; bk_err = "";
    memcpy(BK_BUF, "RPAK", 4);
    if (!put(".settings", fs_setting_ptr(0), 512)) return 0;
    if (!add_tree("/", 0)) return 0;
    memcpy(BK_BUF + 4, &bk_count, 4);
    u32 sz;
    if (fs_stat("/backups", &sz) != 2 && !fs_mkdir("/backups")) { bk_err = fs_error(); return 0; }
    ksprintf(name, "/backups/%04d-%02d-%02d_%02d%02d.pak", t.year, t.month, t.day, t.hour, t.min);
    if (!fs_write_file(name, BK_BUF, bk_len)) { bk_err = fs_error(); fs_remove(name); return 0; }   /* (4.3) не оставлять пустой файл */
    return 1;
}

const char *backup_error(void) { return bk_err; }

/* Копия в папку на другом диске: dev = "/mac" (автокопия на Mac, раз в день — desk.c)
   или "/usb" (с 3.6: кнопка "На флешку" в Настройках). Файл — dev/Runix-backups/ДАТА.pak.
   1 — получилось, имя файла — в name */
static int backup_to(const char *dev, char *name)
{
    struct datetime t;
    rtc_read(&t);
    u32 sz;
    char dir[40];
    if (fs_stat(dev, &sz) != 2) { bk_err = dev[1] == 'u' ? "no USB flash drive" : "no shared folder /mac"; return 0; }
    static struct fs_item probe[4];
    fs_list("/", probe, 4);                         /* (3.6) как в backup_make: список корня (с /mac) — до BK_BUF, он в той же памяти */
    bk_len = 8; bk_count = 0; bk_skipped = 0; bk_err = "";
    memcpy(BK_BUF, "RPAK", 4);
    if (!put(".settings", fs_setting_ptr(0), 512)) return 0;
    if (!add_tree("/", 0)) return 0;
    memcpy(BK_BUF + 4, &bk_count, 4);
    ksprintf(dir, "%s/Runix-backups", dev);
    if (fs_stat(dir, &sz) != 2) fs_mkdir(dir);
    ksprintf(name, "%s/%04d-%02d-%02d_%02d%02d.pak", dir, t.year, t.month, t.day, t.hour, t.min);
    if (!fs_write_file(name, BK_BUF, bk_len)) { bk_err = fs_error(); fs_remove(name); return 0; }   /* (4.3) не оставлять пустой файл */
    return 1;
}
int backup_to_mac(char *name) { return backup_to("/mac", name); }
int backup_to_usb(char *name) { return backup_to("/usb", name); }

/* (4.1) Копия на флешку по расписанию (Настройки > Система): каждый день или каждую
   неделю — как только флешка вставлена. На флешке остаются 5 самых новых копий */
static int day_number(void)
{
    struct datetime t;
    rtc_read(&t);
    static const int before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    int y = t.year - 1;
    int m = t.month >= 1 && t.month <= 12 ? t.month : 1;
    int d = y * 365 + y / 4 - y / 100 + y / 400 + before[m - 1] + t.day;
    if (m > 2 && (t.year % 4 == 0 && (t.year % 100 || t.year % 400 == 0))) d++;
    return d;
}
static void usb_prune(int keep)
{
    struct fs_item *it = (struct fs_item *)0x1B60000;   /* временная память (ядру 64 бит тесно) */
    for (;;) {
        int n = fs_list("/usb/Runix-backups", it, 64), cnt = 0, old = -1;
        for (int i = 0; i < n; i++) {
            int l = strlen(it[i].name);
            if (it[i].is_dir || l < 5 || strcmp(it[i].name + l - 4, ".pak")) continue;
            cnt++;
            if (old < 0 || strcmp(it[i].name, it[old].name) < 0) old = i;
        }
        if (cnt <= keep || old < 0) return;
        char p[FS_PATH_MAX];
        ksprintf(p, "/usb/Runix-backups/%s", it[old].name);
        if (!fs_remove(p)) return;
    }
}
void backup_usb_tick(void)
{
    int mode = fs_setting_get(SET_USBBK);
    if (mode != 1 && mode != 2) return;
    u32 sz;
    if (fs_stat("/usb", &sz) != 2) return;          /* флешки нет — подождём */
    int now = day_number() & 255, last = fs_setting_get(SET_USBBK_DAY);
    if (fs_setting_get(SET_USBBK_DAY + 1) == 1 && ((now - last) & 255) < (mode == 1 ? 1 : 7)) return;
    char nm[80];
    notify("Copying everything to the USB flash drive...");
    if (!backup_to_usb(nm)) { notify(bk_err); fs_setting_set(SET_USBBK_DAY, now); fs_setting_set(SET_USBBK_DAY + 1, 1); return; }   /* не вышло — снова завтра, не каждую минуту */
    fs_setting_set(SET_USBBK_DAY, now);
    fs_setting_set(SET_USBBK_DAY + 1, 1);
    usb_prune(5);
    notify("Backup saved on the USB flash drive");
}

/* (3.6) самая новая копия на флешке: имена — даты, у новой имя "больше". 1 — нашли */
int backup_usb_latest(char *path)
{
    static struct fs_item it[64];
    int n = fs_list("/usb/Runix-backups", it, 64), best = -1;
    for (int i = 0; i < n; i++)
        if (!it[i].is_dir && strlen(it[i].name) > 4 && !strcmp(it[i].name + strlen(it[i].name) - 4, ".pak") && (best < 0 || strcmp(it[i].name, it[best].name) > 0)) best = i;
    if (best < 0) { bk_err = "no backups on the USB flash drive"; return 0; }
    ksprintf(path, "/usb/Runix-backups/%s", it[best].name);
    return 1;
}

void cmd_backup(char *arg)
{
    (void)arg;
    char name[64];
    kprintf("Making a backup of all files and settings...\n");
    if (!backup_make(name)) { shell_set_color(LIGHTRED); kprintf("backup: %s\n", bk_err); shell_set_color(0); return; }
    shell_set_color(LIGHTGREEN);
    kprintf("Saved %s: %u files, %u KB\n", name, bk_count - 1, bk_len / 1024);
    shell_set_color(0);
    if (bk_skipped) kprintf("(%u files skipped: name too long or unreadable)\n", bk_skipped);
    kprintf("To get the files back: restore %s\n", name + 9);
}

static void make_dirs(const char *path)
{
    char p[FS_PATH_MAX + NAME_LEN];
    int l = strlen(path);
    memcpy(p, path, l + 1);
    for (int i = 1; i < l; i++) {
        if (p[i] != '/') continue;
        p[i] = 0;
        u32 sz;
        if (!fs_stat(p, &sz)) fs_mkdir(p);
        p[i] = '/';
    }
}

static u32 rs_bad;
static int restore_buf(int len, int talk);
void cmd_restore(char *arg)
{
    if (!arg[0]) {
        struct fs_item items[32];
        int n = fs_list("/backups", items, 32);
        if (n <= 0) { kprintf("No backups yet. Make one with: backup\n"); return; }
        kprintf("Backups (in /backups):\n");
        for (int i = 0; i < n; i++) kprintf("  %s  (%u KB)\n", items[i].name, items[i].size / 1024);
        kprintf("To restore one: restore NAME\n");
        return;
    }
    char path[FS_PATH_MAX];
    if (arg[0] == '/') ksprintf(path, "%s", arg); else ksprintf(path, "/backups/%s", arg);
    int len = fs_read_file(path, BK_BUF, BK_MAX);
    if (len < 8 || memcmp(BK_BUF, "RPAK", 4) != 0) { kprintf("restore: %s\n", len < 0 ? fs_error() : "this is not a backup"); return; }
    kprintf("Restore files and settings from %s?\nFiles with the same names will be replaced. (y/n) ", path);
    int k = getkey();
    kprintf("%c\n", k >= ' ' && k < 127 ? k : ' ');
    if (k != 'y' && k != 'Y') { kprintf("Nothing changed.\n"); return; }
    int files = restore_buf(len, 1);
    if (files < 0) { kprintf("restore: the backup is broken\n"); return; }
    shell_set_color(LIGHTGREEN);
    kprintf("Restored %u files and the settings.\n", files);
    shell_set_color(0);
    if (rs_bad) kprintf("%u files could not be written.\n", rs_bad);
    kprintf("Reboot to use the restored settings (name, password, theme).\n");
}

/* вернуть файлы из копии в BK_BUF (len байт): число файлов или -1 */
static int restore_buf(int len, int talk)
{
    u32 count, files = 0, bad = 0;
    memcpy(&count, BK_BUF + 4, 4);
    int pos = 8;
    for (u32 i = 0; i < count; i++) {
        struct pak_head h;
        if (pos + (int)sizeof(h) > len) break;
        memcpy(&h, BK_BUF + pos, sizeof(h));
        pos += sizeof(h);
        h.name[NAME_LEN - 1] = 0;
        if ((int)h.size < 0 || pos + (int)h.size > len) return -1;
        int skip = !h.name[0] || h.name[0] == '/';
        for (int q = 0; h.name[q]; q++) if (h.name[q] == '.' && h.name[q + 1] == '.') skip = 1;
        if (!strcmp(h.name, ".settings") && h.size == 512) {
            fs_settings_restore(BK_BUF + pos);
        } else if (!skip) {
            char out[FS_PATH_MAX + NAME_LEN];
            ksprintf(out, "/%s", h.name);
            make_dirs(out);
            if (fs_write_file(out, BK_BUF + pos, h.size)) files++;
            else { bad++; if (talk) kprintf("  can not write %s: %s\n", out, fs_error()); }
        }
        pos += h.size;
    }
    rs_bad = bad;
    return files;
}

/* (3.6) кнопка "С флешки" в Настройках: самая новая копия. Число файлов или -1 (ошибка — backup_error) */
int backup_restore_usb(void)
{
    char path[FS_PATH_MAX];
    if (!backup_usb_latest(path)) return -1;
    int len = fs_read_file(path, BK_BUF, BK_MAX);
    if (len < 8 || memcmp(BK_BUF, "RPAK", 4)) { bk_err = "the backup on the USB flash drive is broken"; return -1; }
    int n = restore_buf(len, 0);
    if (n < 0) bk_err = "the backup on the USB flash drive is broken";
    return n;
}
