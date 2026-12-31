/* ============================================================
   usbdisk.c — файлы на USB-флешке (FAT12, FAT16, FAT32).
   В модуле /sys/ext.bin; секторы читает драйвер usb.c.

     usbdisk                 что за флешка и что в корне
     usbdisk ls ПАПКА        список (например usbdisk ls Photos)
     usbdisk get ФАЙЛ [КУДА] скопировать с флешки в Runix
     usbdisk put ФАЙЛ        скопировать из Runix на флешку (в корень)

   FAT устроена так: в начале "загрузочный сектор" с размерами,
   потом таблица FAT (для каждого кластера — номер следующего
   кластера файла), потом корневая папка и данные. Папка — список
   записей по 32 байта: имя 8.3, атрибуты, первый кластер, размер.
   Длинные имена (Windows) хранятся в отдельных записях перед
   обычной — по 13 букв в каждой.
   ============================================================ */
#include "runix.h"

#define BUF ((u8 *)0xC00000)            /* файл целиком (до 16 МБ): та же память, что у backup */
#define BUF_MAX 0xF00000

static u32 vol, spc, rsv, nfats, rootent, fatsz, total, rootclus, first_data, nclusters;
static int fat_type;
static u8 sec[512], fatsec[1024];
static u32 fat_cached = 0xFFFFFFFF;
static char label[12];
static const char *err;

static u16 w16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 w32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

/* Устройство: 0 — USB-флешка, 1 — раздел Data на жёстком диске (папка /data), 2 — карта SD (/sd, с 4.3) */
static int dev;
int sd_present(void); int sd_read(u32 lba, int n, void *b); int sd_write(u32 lba, int n, const void *b);
static int blk_read(u32 lba, int n, void *b)
{
    if (dev == 2) return sd_read(lba, n, b);
    if (dev == 0) return usb_disk_read(lba, n, b);
    return ata_read_n(lba, b, n);
}
static int blk_lazy;                                /* (4.7) данные большого файла: кэш сбросит запись таблицы и папки — она после них */
static int blk_write(u32 lba, int n, const void *b)
{
    if (dev == 2) return sd_write(lba, n, b);
    if (dev == 0) return usb_disk_write(lba, n, b);
    return ata_write_n(lba, b, n, !blk_lazy);      /* (4.7) кэш диска сбрасываем один раз, в конце */
}
static int dev_present(void) { return dev == 2 ? sd_present() : dev == 0 ? usb_disk_present() : data_partition(0, 0); }
static int mounted;
static void fresh(void) { static int gen; if (gen != usb_disk_gen) { gen = usb_disk_gen; if (dev == 0) mounted = 0; } }   /* (4.7) флешку сменили — осмотреть новую */
void fatfs_select(int d) { if (d != dev) { dev = d; mounted = 0; } }   /* fs.c: какое устройство дальше */
static int rd(u32 lba, void *b) { return blk_read(vol + lba, 1, b); }
static void forget(void);
static int wrs(u32 lba, const void *b) { forget(); return blk_write(vol + lba, 1, b); }

static struct { u32 first, k, c; } marks[64];
static u32 mount_at;                             /* когда флешку осматривали */
static u32 fsi;                                 /* сектор FSInfo, если его ещё не правили */
static int mount(void)
{
    mounted = 0;
    mount_at = timer_ticks();
    if (!dev_present()) { err = dev == 2 ? "no SD card in the card reader" : dev ? "no Data partition" : "no USB flash drive (lsusb shows the devices)"; return 0; }
    vol = 0;
    if (dev == 1) {                                 /* раздел Data: его начало — из таблицы разделов */
        u32 st;
        data_partition(&st, 0);
        vol = st;
        if (!rd(0, sec) || w16(sec + 11) != 512) { err = "the Data partition is not formatted"; return 0; }
        goto have_bpb;
    }
    if (!rd(0, sec)) { err = "can not read the flash drive"; return 0; }
    int bpb = w16(sec + 11) == 512 && sec[13] && (sec[0] == 0xEB || sec[0] == 0xE9);
    if (!bpb) {                                     /* таблица разделов: первый раздел */
        if (sec[510] != 0x55 || sec[511] != 0xAA) { err = "the flash drive is not formatted"; return 0; }
        u8 pt[64]; memcpy(pt, sec + 446, 64);          /* (4.1) первый раздел FAT (на флешке Runix первый — сама система, 0x7E) */
        int found = 0;
        for (int i = 0; i < 4 && !found; i++) {
            u8 t = pt[i * 16 + 4];
            if (!t || t == 0x7E || t == 0x7F || t == 0xEE) continue;
            vol = w32(pt + i * 16 + 8);
            if (rd(0, sec) && w16(sec + 11) == 512 && sec[13]) found = 1;
        }
        if (!found) { vol = 0; err = "unknown file system (FAT is needed)"; return 0; }
    }
have_bpb:
    spc = sec[13]; rsv = w16(sec + 14); nfats = sec[16]; rootent = w16(sec + 17);
    total = w16(sec + 19) ? w16(sec + 19) : w32(sec + 32);
    fatsz = w16(sec + 22) ? w16(sec + 22) : w32(sec + 36);
    rootclus = w32(sec + 44);
    u32 rootsecs = (rootent * 32 + 511) / 512;
    /* (4.5) числа — с чужой флешки: проверить, иначе деление на ноль или запись мимо */
    if (!spc || spc > 128 || (spc & (spc - 1)) || !nfats || nfats > 4 || !rsv || !fatsz || fatsz > 0x400000 || !total) { err = "the file system is damaged"; return 0; }
    first_data = rsv + nfats * fatsz + rootsecs;
    if (first_data + spc > total) { err = "the file system is damaged"; return 0; }
    nclusters = (total - first_data) / spc;
    fat_type = nclusters < 4085 ? 12 : nclusters < 65525 ? 16 : 32;
    u32 infat = fat_type == 12 ? fatsz * 1024 / 3 : fat_type == 16 ? fatsz * 256 : fatsz * 128;   /* на сколько кластеров хватает таблицы */
    if (infat < 3) { err = "the file system is damaged"; return 0; }
    if (nclusters > infat - 2) nclusters = infat - 2;
    if (fat_type == 32 && (rootclus < 2 || rootclus >= nclusters + 2)) { err = "the file system is damaged"; return 0; }
    fsi = fat_type == 32 && w16(sec + 48) < rsv ? w16(sec + 48) : 0;
    const u8 *lb = sec + (fat_type == 32 ? 71 : 43);
    memcpy(label, lb, 11); label[11] = 0;
    for (int i = 10; i >= 0 && label[i] == ' '; i--) label[i] = 0;
    fat_cached = 0xFFFFFFFF;
    memset(marks, 0, sizeof(marks));
    forget();
    mounted = 1;
    return 1;
}

static u32 clus_lba(u32 c) { return first_data + (c - 2) * spc; }

/* ---------- таблица FAT ---------- */
static int fat_lazy, fat_dirty;                 /* (4.6) большая запись: сектор таблицы — на диск один раз, а не на каждый кластер */
static int fat_flush(void)
{
    if (!fat_dirty) return 1;
    fat_dirty = 0;
    if (fsi) {                                           /* (4.6) счётчик свободных кластеров (FSInfo) устарел: «неизвестно» — другие системы посчитают сами */
        static u8 b[512]; u32 s = fsi; fsi = 0;
        if (rd(s, b) && b[0] == 'R' && b[1] == 'R' && b[2] == 'a' && b[3] == 'A' && b[484] == 'r' && b[485] == 'r') { memset(b + 488, 0xFF, 4); wrs(s, b); }
    }
    for (u32 f = 0; f < nfats; f++) {                    /* (4.5) за последний сектор таблицы не писать: там начало корневой папки */
        if (!wrs(rsv + f * fatsz + fat_cached, fatsec)) return 0;
        if (fat_type == 12 && fat_cached + 1 < fatsz && !wrs(rsv + f * fatsz + fat_cached + 1, fatsec + 512)) return 0;
    }
    return 1;
}
static int fat_load(u32 s)                      /* сектор FAT s (и следующий — для FAT12) */
{
    if (s == fat_cached) return 1;
    if (!fat_flush()) return 0;
    if (s >= fatsz || !rd(rsv + s, fatsec) || (s + 1 < fatsz && !rd(rsv + s + 1, fatsec + 512))) { fat_cached = 0xFFFFFFFF; return 0; }
    fat_cached = s;
    return 1;
}

static u32 fat_get(u32 c)
{
    if (c < 2 || c >= nclusters + 2) return 0x0FFFFFFF;      /* (4.5) такого кластера нет: цепочке конец */
    u32 off = fat_type == 12 ? c + c / 2 : fat_type == 16 ? c * 2 : c * 4;
    if (!fat_load(off / 512)) return 0x0FFFFFFF;
    const u8 *p = fatsec + off % 512;
    if (fat_type == 12) { u16 v = w16(p); return c & 1 ? v >> 4 : v & 0xFFF; }
    if (fat_type == 16) return w16(p);
    return w32(p) & 0x0FFFFFFF;
}

static int is_end(u32 c) { return c < 2 || c >= nclusters + 2; }   /* (4.5) и конец цепочки, и номер за краем диска */

/* (4.6) где в файле что лежит: каждый 1024-й кластер цепочки помним, чтобы в большом файле не идти с начала */
static u32 clus_at(u32 first, u32 n)
{
    u32 k = n / 1024, c = first, i = 0;
    for (; k; k--) if (marks[(first + k) % 64].first == first && marks[(first + k) % 64].k == k) { c = marks[(first + k) % 64].c; i = k * 1024; break; }
    for (; i < n && !is_end(c); ) {
        c = fat_get(c); i++;
        if (i % 1024 == 0 && !is_end(c)) { k = i / 1024; marks[(first + k) % 64].first = first; marks[(first + k) % 64].k = k; marks[(first + k) % 64].c = c; }
    }
    return c;
}

static int fat_set(u32 c, u32 v)                /* во все копии FAT */
{
    memset(marks, 0, sizeof(marks));
    if (c < 2 || c >= nclusters + 2) return 0;
    u32 off = fat_type == 12 ? c + c / 2 : fat_type == 16 ? c * 2 : c * 4;
    if (!fat_load(off / 512)) return 0;
    u8 *p = fatsec + off % 512;
    if (fat_type == 12) {
        u16 old = w16(p), nv = c & 1 ? (old & 0x000F) | (v << 4) : (old & 0xF000) | (v & 0xFFF);
        p[0] = nv; p[1] = nv >> 8;
    } else if (fat_type == 16) { p[0] = v; p[1] = v >> 8; }
    else { u32 o = w32(p) & 0xF0000000; v = (v & 0x0FFFFFFF) | o; p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
    fat_dirty = 1;
    if (!fat_lazy) return fat_flush();
    return 1;
}

static u32 alloc_from = 2;
static u32 fat_alloc(void)
{
    for (u32 k = 0; k < nclusters; k++) {
        u32 c = 2 + (alloc_from - 2 + k) % nclusters;
        if (fat_get(c) == 0) { alloc_from = c + 1; return c; }
    }
    return 0;
}

/* ---------- папки ---------- */
struct dent { char name[64]; u8 attr; u32 clus, size; u32 lba; int idx; };

/* Сектор номер i папки (cl — её первый кластер, 0 — корень FAT12/16). 0 — конец */
static u32 dir_sector(u32 cl, u32 i)
{
    if (!cl) { u32 rs = (rootent * 32 + 511) / 512; return i < rs ? rsv + nfats * fatsz + i : 0; }
    if (i > 65536 * 32 / 512) return 0;             /* (4.5) папка FAT — до 65536 записей: цепочка "по кругу" не бесконечна */
    if (is_end(cl)) return 0;
    u32 skip = i / spc;
    while (skip--) { cl = fat_get(cl); if (is_end(cl)) return 0; }
    return clus_lba(cl) + i % spc;
}

static void lfn_char(char *out, int pos, u16 ch)
{
    if (pos < 0 || pos >= 63) return;
    if (ch >= 0x410 && ch <= 0x44F) {                   /* кириллица -> наши коды */
        u32 cp = ch;
        out[pos] = (char)cyr_from_utf8(0xC0 | (cp >> 6), 0x80 | (cp & 0x3F));
    } else if (ch == 0x401 || ch == 0x451) out[pos] = (char)cyr_from_utf8(ch == 0x401 ? 0xD0 : 0xD1, ch == 0x401 ? 0x81 : 0x91);
    else out[pos] = ch >= 32 && ch < 127 ? (char)ch : '_';
}

/* Перебрать папку: cb(запись) для каждой; cb вернул 1 — стоп. */
static int dir_walk(u32 cl, int (*cb)(struct dent *), struct dent *e)
{
    char lfn[64];
    int have_lfn = 0;
    memset(lfn, 0, sizeof(lfn));
    for (u32 i = 0; ; i++) {
        u32 lba = dir_sector(cl, i);
        if (!lba || !rd(lba, sec)) return 0;
        for (int k = 0; k < 16; k++) {
            const u8 *d = sec + k * 32;
            if (d[0] == 0) return 0;                    /* дальше пусто */
            if (d[0] == 0xE5) { have_lfn = 0; continue; }
            if (d[11] == 0x0F) {                        /* часть длинного имени */
                int seq = (d[0] & 0x1F) - 1, base = seq * 13;
                if (d[0] & 0x40) { memset(lfn, 0, sizeof(lfn)); have_lfn = 1; }
                static const u8 offs[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                for (int j = 0; j < 13; j++) {
                    u16 ch = w16(d + offs[j]);
                    if (ch == 0 || ch == 0xFFFF) break;
                    lfn_char(lfn, base + j, ch);
                }
                continue;
            }
            if (d[11] & 0x08) { have_lfn = 0; continue; }   /* метка тома */
            if (have_lfn && lfn[0]) memcpy(e->name, lfn, 64);
            else {                                      /* имя 8.3 */
                int n = 0, lo_base = d[12] & 0x08, lo_ext = d[12] & 0x10;   /* флажки Windows: "маленькими буквами" */
                for (int j = 0; j < 8 && d[j] != ' '; j++) e->name[n++] = lo_base && d[j] >= 'A' && d[j] <= 'Z' ? d[j] + 32 : d[j];
                if (d[8] != ' ') { e->name[n++] = '.'; for (int j = 8; j < 11 && d[j] != ' '; j++) e->name[n++] = lo_ext && d[j] >= 'A' && d[j] <= 'Z' ? d[j] + 32 : d[j]; }
                e->name[n] = 0;
            }
            e->name[63] = 0;
            have_lfn = 0;
            memset(lfn, 0, sizeof(lfn));
            e->attr = d[11];
            e->clus = w16(d + 26) | (fat_type == 32 ? (u32)w16(d + 20) << 16 : 0);
            e->size = w32(d + 28);
            e->lba = lba; e->idx = k;
            if (!strcmp(e->name, ".") || !strcmp(e->name, "..")) continue;
            if (cb(e)) return 1;
            if (!rd(lba, sec)) return 0;                /* cb мог читать другие секторы */
        }
    }
}

static int same_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = (u8)*a, y = (u8)*b;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        int ia = cyr_index(x), ib = cyr_index(y);
        if (ia >= 0 && ib >= 0) { x = ia % 33; y = ib % 33; }
        if (x != y) return 0;
    }
    return *a == *b;
}

static const char *want;
static struct dent found;
static int find_cb(struct dent *e) { if (same_ci(e->name, want)) { found = *e; return 1; } return 0; }

/* Путь на флешке -> запись. dir_only: путь к папке (или пусто — корень) */
static int lookup(const char *path, struct dent *out)
{
    u32 cl = fat_type == 32 ? rootclus : 0;
    memset(out, 0, sizeof(*out));
    out->attr = 0x10; out->clus = cl;
    char part[64];
    while (*path == '/') path++;
    while (*path) {
        int n = 0;
        while (*path && *path != '/' && n < 63) part[n++] = *path++;
        part[n] = 0;
        while (*path == '/') path++;
        want = part;
        struct dent e;
        if (!(out->attr & 0x10) || !dir_walk(cl, find_cb, &e)) { err = "not found on the flash drive"; return 0; }
        *out = found;
        cl = found.clus;
        if (!cl && (found.attr & 0x10)) cl = fat_type == 32 ? rootclus : 0;
    }
    return 1;
}

static int nlisted;
static int list_cb(struct dent *e)
{
    if (e->attr & 0x02) return 0;                   /* скрытые */
    if (e->attr & 0x10) { shell_set_color(LIGHTBLUE); kprintf("  %s/\n", e->name); shell_set_color(0); }
    else {
        kprintf("  %s", e->name);
        for (int i = strlen(e->name); i < 30; i++) kprintf(" ");
        kprintf(" %u bytes\n", e->size);
    }
    nlisted++;
    return 0;
}

static void cmd_ls(const char *path)
{
    struct dent d;
    if (!lookup(path, &d)) { kprintf("usbdisk: %s\n", err); return; }
    if (!(d.attr & 0x10)) { kprintf("  %s  %u bytes\n", d.name, d.size); return; }
    nlisted = 0;
    struct dent e;
    dir_walk(d.clus ? d.clus : (fat_type == 32 ? rootclus : 0), list_cb, &e);
    if (!nlisted) kprintf("  (empty)\n");
}

static void cmd_getf(const char *path, const char *dest)
{
    struct dent d;
    if (!lookup(path, &d)) { kprintf("usbdisk: %s\n", err); return; }
    if (d.attr & 0x10) { kprintf("usbdisk: this is a folder\n"); return; }
    if (d.size > BUF_MAX) { kprintf("usbdisk: the file is bigger than 15 MB\n"); return; }
    u32 done = 0, c = d.clus;
    while (done < d.size && !is_end(c)) {           /* цепочка кластеров */
        u32 n = (d.size - done + 511) / 512;
        if (n > spc) n = spc;
        if (!blk_read(vol + clus_lba(c), n, BUF + done)) { kprintf("usbdisk: read error\n"); return; }
        done += n * 512;
        c = fat_get(c);
        if (done / 1024 % 256 == 0 && d.size > 262144) kprintf("\r  %u KB", done / 1024);
    }
    char name[32];
    if (!dest[0]) {                                 /* имя для Runix: до 23 букв, без странных знаков */
        int n = 0;
        for (const char *p = d.name; *p && n < 23; p++) name[n++] = (*p == ' ' || *p == '/') ? '_' : *p;
        name[n] = 0;
        dest = name;
    }
    if (done < d.size) { kprintf("\nusbdisk: the file is damaged\n"); return; }
    if (!fs_write_file(dest, BUF, d.size)) { kprintf("\nusbdisk: %s: %s\n", dest, fs_error()); return; }
    shell_set_color(LIGHTGREEN);
    kprintf("\rCopied %s -> %s (%u bytes)\n", d.name, dest, d.size);
    shell_set_color(0);
}

/* ============================================================
   Запись: файлы и папки в любом месте флешки, длинные имена.
   Длинное имя (не 8.3 или с маленькими/русскими буквами) пишется
   записями "LFN" перед обычной; обычная получает короткое имя
   вида NAME~1.TXT (так делает и Windows).
   ============================================================ */
static u32 root_cl(void) { return fat_type == 32 ? rootclus : 0; }

/* Короткое имя 8.3 из длинного: большими буквами, без запрещённых знаков */
static void make83(const char *name, u8 *out)
{
    memset(out, ' ', 11);
    const char *dot = 0;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (dot == name) dot = 0;
    int n = 0;
    for (const char *p = name; *p && p != dot && n < 8; p++) {
        int c = (u8)*p;
        if (c >= 'a' && c <= 'z') c -= 32;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') out[n++] = c;
    }
    if (!n) out[n++] = 'F';
    n = 0;
    if (dot) for (const char *p = dot + 1; *p && n < 3; p++) {
        int c = (u8)*p;
        if (c >= 'a' && c <= 'z') c -= 32;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[8 + n++] = c;
    }
}

/* Запись папки номер slot (32 байта): прочитать / записать */
static int slot_rw(u32 cl, u32 slot, u8 *ent, int write)
{
    u32 lba = dir_sector(cl, slot / 16);
    if (!lba || !rd(lba, sec)) return 0;
    if (!write) { memcpy(ent, sec + (slot % 16) * 32, 32); return 1; }
    memcpy(sec + (slot % 16) * 32, ent, 32);
    return wrs(lba, sec);
}

/* Наши буквы -> UCS-2 (для длинного имени) */
static u16 to_ucs2(u8 c)
{
    return letter_key(c) ? code_to_cp(c) : c;
}

static int needs_lfn(const char *n)
{
    int len = strlen(n), dot = -1, dots = 0;
    for (int i = 0; i < len; i++) {
        u8 c = n[i];
        if (c == '.') { dot = i; dots++; continue; }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 1;   /* маленькие, русские, пробелы */
    }
    if (dots > 1) return 1;
    if (dot < 0) return len > 8;
    return dot > 8 || len - dot - 1 > 3 || dot == 0;
}

static u8 lfn_sum(const u8 *s11)
{
    u8 sum = 0;
    for (int i = 0; i < 11; i++) sum = ((sum & 1) << 7) + (sum >> 1) + s11[i];
    return sum;
}

static int find83_in(u32 cl, const u8 *n11)       /* такое короткое имя уже есть в папке? */
{
    u8 e[32];
    for (u32 sl = 0; slot_rw(cl, sl, e, 0); sl++) {
        if (e[0] == 0) return 0;
        if (e[0] != 0xE5 && e[11] != 0x0F && !memcmp(e, n11, 11)) return 1;
    }
    return 0;
}

/* Найти подряд k свободных записей (или в конце); 0xFFFFFFFF — нет места */
static u32 free_slots(u32 cl, int k)
{
    u8 e[32];
    u32 run_start = 0;
    int run = 0;
    for (u32 sl = 0; ; sl++) {
        if (!slot_rw(cl, sl, e, 0)) break;
        if (e[0] == 0 || e[0] == 0xE5) {
            if (!run) run_start = sl;
            if (++run == k) return run_start;
            if (e[0] == 0) {                            /* дальше всё пусто — хватит, если влезет */
                u32 total_slots = cl ? 0xFFFFFFFF : rootent;
                if (run_start + k <= total_slots && dir_sector(cl, (run_start + k - 1) / 16)) return run_start;
                break;
            }
        } else run = 0;
    }
    if (!cl) return 0xFFFFFFFF;                         /* корень FAT12/16 не растёт */
    u32 last = cl;                                      /* папке — ещё один кластер */
    for (u32 n = 0; !is_end(fat_get(last)) && n < nclusters; n++) last = fat_get(last);
    if (!is_end(fat_get(last))) return 0xFFFFFFFF;
    u32 nc = fat_alloc();
    if (!nc) return 0xFFFFFFFF;
    fat_set(nc, 0x0FFFFFFF); fat_set(last, nc);
    memset(sec, 0, 512);
    for (u32 i = 0; i < spc; i++) wrs(clus_lba(nc) + i, sec);
    return free_slots(cl, k);
}

/* Новая запись name в папке cl: attr, первый кластер, размер */
static int add_entry(u32 cl, const char *name, u8 attr, u32 first, u32 size)
{
    u8 n11[11];
    make83(name, n11);
    int lfn = needs_lfn(name);
    if (lfn) {                                          /* короткое имя-заменитель NAME~1.EXT */
        int base = 0;
        while (base < 6 && n11[base] != ' ') base++;
        for (int k = 1; k < 100; k++) {
            u8 t[11];
            memcpy(t, n11, 11);
            int p = base;
            t[p++] = '~';
            if (k >= 10) t[p++] = '0' + k / 10;
            t[p++] = '0' + k % 10;
            if (!find83_in(cl, t)) { memcpy(n11, t, 11); break; }
        }
    } else if (find83_in(cl, n11)) { err = "this name already exists"; return 0; }
    int nl = strlen(name), parts = lfn ? (nl + 12) / 13 : 0;
    u32 slot = free_slots(cl, parts + 1);
    if (slot == 0xFFFFFFFF) { err = "the folder on the flash drive is full"; return 0; }
    u8 e[32], sum = lfn_sum(n11);
    static const u8 offs[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    for (int p = parts; p >= 1; p--) {                  /* части длинного имени: с последней */
        memset(e, 0, 32);
        e[0] = p | (p == parts ? 0x40 : 0);
        e[11] = 0x0F; e[13] = sum;
        for (int j = 0; j < 13; j++) {
            int ci = (p - 1) * 13 + j;
            u16 ch = ci < nl ? to_ucs2((u8)name[ci]) : ci == nl ? 0 : 0xFFFF;
            e[offs[j]] = ch; e[offs[j] + 1] = ch >> 8;
        }
        if (!slot_rw(cl, slot++, e, 1)) return 0;
    }
    memset(e, 0, 32);
    memcpy(e, n11, 11);
    e[11] = attr;
    struct datetime t;
    rtc_read(&t);
    u16 tm = t.hour << 11 | t.min << 5 | t.sec / 2, dt = (t.year - 1980) << 9 | t.month << 5 | t.day;
    e[14] = e[22] = tm; e[15] = e[23] = tm >> 8;
    e[16] = e[18] = e[24] = dt; e[17] = e[19] = e[25] = dt >> 8;
    e[20] = first >> 16; e[21] = first >> 24; e[26] = first; e[27] = first >> 8;
    e[28] = size; e[29] = size >> 8; e[30] = size >> 16; e[31] = size >> 24;
    return slot_rw(cl, slot, e, 1);
}

/* Убрать запись (и её длинное имя): по сектору и номеру из dent */
static void kill_entry(const struct dent *d)
{
    if (!rd(d->lba, sec)) return;
    sec[d->idx * 32] = 0xE5;
    for (int k = d->idx - 1; k >= 0 && sec[k * 32 + 11] == 0x0F && sec[k * 32] != 0xE5; k--) sec[k * 32] = 0xE5;
    wrs(d->lba, sec);
}

static void free_chain(u32 c)
{
    int was = fat_lazy;
    fat_lazy = 1;                                             /* (4.6) сектор таблицы — на диск один раз: большой файл стирался минутами */
    while (!is_end(c)) { u32 nx = fat_get(c); if (!nx || !fat_set(c, 0)) break; c = nx; }
    fat_lazy = was;
    if (!was) fat_flush();
}

/* Разделить путь: папка (где) и имя (последняя часть) */
static int split(const char *path, u32 *dircl, const char **name)
{
    static char dir[128];
    const char *slash = 0;
    for (const char *p = path; *p; p++) if (*p == '/') slash = p;
    *name = slash ? slash + 1 : path;
    int dl = slash ? slash - path : 0;
    if (dl > 120) { err = "path is too long"; return 0; }   /* (4.5) обрезанный путь — это другая папка */
    memcpy(dir, path, dl); dir[dl] = 0;
    struct dent d;
    if (!lookup(dir, &d)) return 0;
    if (!(d.attr & 0x10)) { err = "not a folder"; return 0; }
    *dircl = d.clus ? d.clus : root_cl();
    if (!**name) { err = "no name"; return 0; }
    return 1;
}

static int write_data(const u8 *data, u32 len, u32 *first)
{
    u32 prev = 0;
    *first = 0;
    for (u32 done = 0; done < len; done += spc * 512) {
        u32 c = fat_alloc();
        if (!c) { err = "the flash drive is full"; return 0; }
        fat_set(c, 0x0FFFFFFF);
        if (prev) fat_set(prev, c); else *first = c;
        prev = c;
        u32 n = (len - done + 511) / 512;
        if (n > spc) n = spc;
        static u8 tmp[512];
        for (u32 i = 0; i < n; i++) {                   /* по сектору: хвост последнего — нулями */
            u32 off = done + i * 512, part = len - off >= 512 ? 512 : len - off;
            memset(tmp, 0, 512);
            memcpy(tmp, data + off, part);
            if (!wrs(clus_lba(c) + i, tmp)) { err = "write error"; return 0; }
        }
    }
    return 1;
}

/* ---------- для fs.c: флешка как папка /usb ---------- */
int usbfs_mounted(void) { fresh(); return dev_present() && (mounted || mount()); }

static struct fs_item *li_items;
static int li_n, li_max;
static int li_cb(struct dent *e)
{
    if (e->attr & 0x02 || li_n >= li_max) return li_n >= li_max;
    struct fs_item *it = &li_items[li_n++];
    memset(it, 0, sizeof(*it));
    int n = 0;
    for (const char *p = e->name; *p && n < 47; p++) it->name[n++] = *p;        /* (4.6) было 23: файл с длинным именем не открывался */
    it->name[n] = 0;
    it->size = e->size;
    it->is_dir = (e->attr & 0x10) != 0;
    it->owner = 255;
    return 0;
}

int usbfs_list(const char *path, struct fs_item *items, int max)
{
    struct dent d;
    if (!mount() || !lookup(path, &d)) return -1;
    if (!(d.attr & 0x10)) return -1;
    li_items = items; li_n = 0; li_max = max;
    struct dent e;
    dir_walk(d.clus ? d.clus : root_cl(), li_cb, &e);
    return li_n;
}

int usbfs_stat(const char *path, u32 *size)
{
    struct dent d;
    if (!mount() || !lookup(path, &d)) return 0;
    if (size) *size = d.size;
    return (d.attr & 0x10) ? 2 : 1;
}

int usbfs_read(const char *path, void *buf, int max)
{
    struct dent d;
    if (!mount() || !lookup(path, &d) || (d.attr & 0x10)) return -1;
    if (max < 0 || d.size > (u32)max) { err = "file is too big"; return -1; }
    static u8 tmp[512];
    u32 done = 0, c = d.clus;
    while (done < d.size && !is_end(c)) {
        for (u32 i = 0; i < spc && done < d.size; i++) {
            if (!rd(clus_lba(c) + i, tmp)) return -1;
            u32 part = d.size - done > 512 ? 512 : d.size - done;
            memcpy((u8 *)buf + done, tmp, part);
            done += part;
        }
        c = fat_get(c);
    }
    if (done < d.size) { err = "the file is damaged"; return -1; }
    return d.size;
}

/* дописать в конец файла (create — новый, пустой): большие файлы из Store кусками (Freedoom 28 МБ) */
static char ap_path[128];
static int ap_dev;
static u32 ap_last, ap_size;
static int append1(const char *path, const void *buf, int len, int create);
int usbfs_append(const char *path, const void *buf, int len, int create)
{
    if (create == 2) {                                        /* (4.6) только узнать, есть ли len свободных байт */
        if (!mount()) return 0;
        u32 need = (u32)len / (spc * 512) + 1, room = 0;
        for (u32 k = 0; k < nclusters && room < need; k++) if (!fat_get(2 + (alloc_from - 2 + k) % nclusters)) room++;
        return room >= need;
    }
    int r = append1(path, buf, len, create), f = fat_flush();
    fat_lazy = 0;
    if (!f) { err = "write error"; ap_path[0] = 0; }
    return r && f;
}
static int append1(const char *path, const void *buf, int len, int create)
{
    if (!mount()) return 0;
    if (create) {
        if (!usbfs_write(path, "", 0)) return 0;              /* пустой файл (старый — прочь) */
        ksprintf(ap_path, "%s", path); ap_dev = dev; ap_last = 0; ap_size = 0;
    }
    struct dent d;
    if (!lookup(path, &d)) return 0;
    if (d.attr & 0x10) { err = "this is a folder"; return 0; }
    if (strcmp(ap_path, path) || ap_dev != dev || ap_size != d.size) {   /* (4.5) другой файл (или его меняли): найти его конец самим, а не писать в чужое место */
        u32 n = 0;
        ap_last = 0;
        for (u32 c = d.clus; !is_end(c) && n <= nclusters; c = fat_get(c)) { ap_last = c; n++; }
        if (n > nclusters || d.size > n * spc * 512 || (n && d.size + spc * 512 <= n * spc * 512)) { err = "the file is damaged"; ap_path[0] = 0; return 0; }
        ksprintf(ap_path, "%s", path); ap_dev = dev; ap_size = d.size;
    }
    const u8 *p = buf;
    u32 cb = spc * 512, done = 0;
    fat_lazy = 1;                                             /* таблицу допишет usbfs_append */
    while (done < (u32)len) {
        if (ap_size % cb == 0 && (u32)len - done >= cb) {     /* (4.6) целые кластеры: подряд идущие — одной командой, до 64 КБ */
            u32 c0 = 0, n = 0, c;
            while ((u32)len - done >= (n + 1) * cb && (n + 1) * cb <= 65536 && (c = fat_alloc()) != 0) {
                if (n && c != c0 + n) { alloc_from = c; break; }    /* дальше — уже в другом месте: в следующий раз */
                if (!fat_set(c, 0x0FFFFFFF) || (ap_last && !fat_set(ap_last, c))) { err = "write error"; return 0; }
                if (!ap_last) d.clus = c;
                if (!n) c0 = c;
                ap_last = c; n++;
            }
            if (!n) { err = "the disk is full"; return 0; }
            forget();
            blk_lazy = 1; int wok = blk_write(vol + clus_lba(c0), n * spc, p + done); blk_lazy = 0;
            if (!wok) { err = "write error"; return 0; }
            done += n * cb; ap_size += n * cb;
            continue;
        }
        u32 used = ap_size % cb;                              /* сколько занято в последнем кластере */
        if (!ap_last || used == 0) {                           /* нужен новый кластер */
            u32 c = fat_alloc();
            if (!c) { err = "the disk is full"; return 0; }
            fat_set(c, 0x0FFFFFFF);
            if (ap_last) fat_set(ap_last, c); else d.clus = c;
            ap_last = c; used = 0;
        }
        u32 sct = used / 512, off = used % 512;
        static u8 t[512];
        if (off && !rd(clus_lba(ap_last) + sct, t)) return 0;
        if (!off) memset(t, 0, 512);
        u32 part = 512 - off;
        if (part > (u32)len - done) part = len - done;
        memcpy(t + off, p + done, part);
        if (!wrs(clus_lba(ap_last) + sct, t)) { err = "write error"; return 0; }
        done += part; ap_size += part;
    }
    if (!fat_flush()) { err = "write error"; return 0; }       /* сначала таблица, потом размер файла */
    if (!rd(d.lba, sec)) return 0;                             /* запись в папке: первый кластер и размер */
    u8 *e = sec + d.idx * 32;
    e[20] = d.clus >> 16; e[21] = d.clus >> 24; e[26] = d.clus; e[27] = d.clus >> 8;
    e[28] = ap_size; e[29] = ap_size >> 8; e[30] = ap_size >> 16; e[31] = ap_size >> 24;
    return wrs(d.lba, sec);
}

/* кусок файла: с места off, len байт (Doom читает большие файлы по кусочкам) */
/* (4.6) где лежат последние прочитанные файлы: не искать их в папке перед каждым куском. Любая запись на диск — забыть */
static struct { char path[FS_PATH_MAX]; struct dent d; } seen[8];
static int seen_at;
static void forget(void) { for (int i = 0; i < 8; i++) seen[i].path[0] = 0; }
static int lookup_seen(const char *path, struct dent *d)
{
    for (int i = 0; i < 8; i++) if (seen[i].path[0] && !strcmp(seen[i].path, path)) { *d = seen[i].d; return 1; }
    if (!lookup(path, d)) return 0;
    if (strlen(path) < FS_PATH_MAX) { ksprintf(seen[seen_at].path, "%s", path); seen[seen_at].d = *d; seen_at = (seen_at + 1) % 8; }
    return 1;
}
int usbfs_read_at(const char *path, u32 off, void *buf, int len)
{
    struct dent d;
    fresh();
    if (!(mounted && timer_ticks() - mount_at < 3 * TIMER_HZ && dev_present()) && !mount()) return -1;   /* (4.6) подряд идущие куски — без нового осмотра флешки */
    if (!lookup_seen(path, &d)) return -1;
    if (d.attr & 0x10) return -1;
    if (off >= d.size) return 0;
    if ((u32)len > d.size - off) len = d.size - off;
    u32 cb = spc * 512, c = clus_at(d.clus, off / cb);
    u32 pos = off - off % cb;
    int done = 0;
    while (done < len && c >= 2 && !is_end(c)) {
        for (u32 i = 0; i < spc && done < len; i++, pos += 512) {
            if (pos + 512 <= off + done) continue;
            if (pos == off + done && len - done >= 1024) {             /* (4.6) целые секторы — одной командой, прямо на место */
                u32 n = (len - done) / 512;
                u32 at = vol + clus_lba(c) + i, k = spc - i;
                while (k < n) { u32 nx = fat_get(c); if (nx != c + 1 || is_end(nx)) break; c = nx; k += spc; }   /* следующие кластеры лежат подряд */
                if (n > k) n = k;
                if (!blk_read(at, n, (u8 *)buf + done)) return done ? done : -1;
                done += n * 512; i = (i + n - 1) % spc; pos += (n - 1) * 512;
                continue;
            }
            if (!rd(clus_lba(c) + i, sec)) return done ? done : -1;
            u32 from = off + done - pos, part = 512 - from;
            if (part > (u32)(len - done)) part = len - done;
            memcpy((u8 *)buf + done, sec + from, part);
            done += part;
        }
        c = fat_get(c);
    }
    return done;
}

int usbfs_write(const char *path, const void *buf, int len)
{
    u32 dircl, first;
    const char *name;
    if (!mount() || !split(path, &dircl, &name)) return 0;
    struct dent old;
    if (len < 0) return 0;
    ap_path[0] = 0;
    u32 need = ((u32)len + spc * 512 - 1) / (spc * 512), room = 0;   /* (4.5) хватит ли места — до того, как стирать старый файл */
    int was = lookup(path, &old);
    if (was && (old.attr & 0x10)) { err = "this is a folder"; return 0; }
    if (was) for (u32 c = old.clus; !is_end(c) && room < need; c = fat_get(c)) room++;
    for (u32 k = 0; k < nclusters && room < need; k++) if (!fat_get(2 + (alloc_from - 2 + k) % nclusters)) room++;
    if (room < need) { err = "the flash drive is full"; return 0; }
    if (was) {                                          /* такой файл есть — заменим */
        free_chain(old.clus);
        kill_entry(&old);
    }
    if (!write_data(buf, len, &first)) { free_chain(first); return 0; }
    return add_entry(dircl, name, 0x20, first, len);
}

int usbfs_mkdir(const char *path)
{
    u32 dircl;
    const char *name;
    struct dent d;
    if (!mount() || !split(path, &dircl, &name)) return 0;
    if (lookup(path, &d)) { err = "this name already exists"; return 0; }
    u32 c = fat_alloc();
    if (!c) { err = "the flash drive is full"; return 0; }
    fat_set(c, 0x0FFFFFFF);
    memset(sec, 0, 512);
    for (u32 i = 1; i < spc; i++) wrs(clus_lba(c) + i, sec);
    u8 *e = sec;                                        /* "." и ".." */
    memset(e, ' ', 11); e[0] = '.'; e[11] = 0x10; e[26] = c; e[27] = c >> 8; e[20] = c >> 16; e[21] = c >> 24;
    e = sec + 32;
    u32 pc = dircl == root_cl() ? 0 : dircl;
    memset(e, ' ', 11); e[0] = '.'; e[1] = '.'; e[11] = 0x10; e[26] = pc; e[27] = pc >> 8; e[20] = pc >> 16; e[21] = pc >> 24;
    struct datetime t;                              /* дата и у "." / ".." */
    rtc_read(&t);
    u16 tm = t.hour << 11 | t.min << 5 | t.sec / 2, dt = (t.year - 1980) << 9 | t.month << 5 | t.day;
    for (int k = 0; k < 2; k++) {
        u8 *q = sec + k * 32;
        q[14] = q[22] = tm; q[15] = q[23] = tm >> 8;
        q[16] = q[18] = q[24] = dt; q[17] = q[19] = q[25] = dt >> 8;
    }
    wrs(clus_lba(c), sec);
    return add_entry(dircl, name, 0x10, c, 0);
}

static int empty_cb(struct dent *e) { (void)e; return 1; }
int usbfs_remove(const char *path)
{
    struct dent d;
    if (!mount() || !lookup(path, &d) || !path[0]) return 0;
    if (d.attr & 0x10) {
        struct dent e;
        if (dir_walk(d.clus, empty_cb, &e)) { err = "folder is not empty"; return 0; }
    }
    struct dent keep = d;
    kill_entry(&keep);                          /* сначала имя, потом место: оборвётся — файла нет, а не «файл из чужих кусков» */
    free_chain(keep.clus);
    return 1;
}

const char *usbfs_error(void) { return err; }

static void cmd_put(const char *file)
{
    if (!file[0]) { kprintf("Usage: usbdisk put FILE\n"); return; }
    int len = fs_read_file(file, BUF, BUF_MAX);
    if (len < 0) { kprintf("usbdisk: %s: %s\n", file, fs_error()); return; }
    const char *base = file;
    for (const char *p = file; *p; p++) if (*p == '/') base = p + 1;
    if (!usbfs_write(base, BUF, len)) { kprintf("usbdisk: %s\n", err); return; }
    shell_set_color(LIGHTGREEN);
    kprintf("Copied %s -> flash drive: %s (%d bytes)\n", file, base, len);
    shell_set_color(0);
}

void cmd_usbdisk(char *arg)
{
    fatfs_select(0);
    if (!mount()) { kprintf("usbdisk: %s\n", err); return; }
    char *a2 = arg;
    while (*a2 && *a2 != ' ') a2++;
    if (*a2) *a2++ = 0;
    while (*a2 == ' ') a2++;
    if (!arg[0]) {
        kprintf("USB flash drive: %u MB, FAT%d, label \"%s\"\n", usb_disk_sectors() / 2048, fat_type, label);
        cmd_ls("");
        kprintf("Commands: usbdisk ls FOLDER | get FILE [NAME] | put FILE\n");
        return;
    }
    if (!strcmp(arg, "ls")) { cmd_ls(a2); return; }
    if (!strcmp(arg, "get")) {                      /* имя с пробелами — в кавычках: get "My file.txt" */
        char *src = a2, *dest;
        if (*src == '"') { src++; dest = src; while (*dest && *dest != '"') dest++; }
        else { dest = src; while (*dest && *dest != ' ') dest++; }
        if (*dest) *dest++ = 0;
        while (*dest == ' ' || *dest == '"') dest++;
        cmd_getf(src, dest);
        return;
    }
    if (!strcmp(arg, "ls") && a2[0] == '"') { a2++; int l = strlen(a2); if (l && a2[l - 1] == '"') a2[l - 1] = 0; }
    if (!strcmp(arg, "put")) { cmd_put(a2); return; }
    kprintf("Usage: usbdisk | usbdisk ls FOLDER | usbdisk get FILE [NAME] | usbdisk put FILE\n");
}
