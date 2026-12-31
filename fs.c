/* ============================================================
   fs.c — файлы и папки.

   На диске две файловые системы:

   1. Сектор 100: подпись "RUNIXFS1" и настройки (имя, пароль,
      тема...). Когда-то (Runix v0.8) за ним, в 101..263, лежали
      файлы старой RunixFS. Теперь там — кусок ядра (boot.asm).

   2. RunixFS2 (новая) — с сектора 700. На дискете — около 1 МБ,
      на жёстком диске — растёт на весь диск (до 32 МБ).
      Устроена как FAT (её знают все флешки):
        700       подпись "RUNIXFS2"
        710       запасная копия сектора 700 (4.7)
        701..709  таблица FAT: по 2 байта на каждый сектор данных —
                  какой сектор файла следующий (0 — свободен,
                  0xFFFF — последний)
        712...    данные: "кластер" c = сектор 712 + c
      На жёстком диске таблица FAT большая (до 256 секторов), и её
      кладём в самый конец диска — где она лежит, записано в
      секторе 700 (байты 12..15 — сколько кластеров, 16..19 — где FAT).
      Файл — цепочка кластеров, поэтому он может быть большим
      и лежать в любых свободных местах.
      Папка — файл со списком записей по 32 байта:
        имя (24 байта), размер, первый кластер, тип (файл/папка).
      Корневая папка "/" начинается с кластера 0.
   ============================================================ */
#include "runix.h"

/* ---------------- слой "диск" ---------------- */
static int ready, use_ata;
static u32 disk_base;              /* (4.1) Runix рядом с другой системой: его сектор 0 — не в начале диска */
u32 fs_disk_base(void) { return disk_base; }

int disk_read(u32 lba, void *buf)
{
    if (ramdisk_active()) return ramdisk_read(lba, buf);          /* загрузились с CD — диск в памяти */
    return use_ata ? ata_read(disk_base + lba, buf) : floppy_read(lba, buf);
}
/* (4.5) замок ядра: сектора 0..699 (загрузчик и ядро, кроме 100 — настройки) и файлы ядра
   менять нельзя никому — только update и восстановление ядра (они ставят kernel_unlock) */
int kernel_unlock;
int disk_write(u32 lba, const void *buf)
{
    if (lba < 700 && lba != 100 && !kernel_unlock) return 0;
    if (ramdisk_active()) return ramdisk_write(lba, buf);
    return use_ata ? ata_write(disk_base + lba, buf) : floppy_write(lba, buf);
}
/* (4.5) содержимое файла: кэш диска сбрасываем один раз — после последнего сектора (last), а не после каждого.
   Таблицы пишутся потом обычным disk_write: к этому времени данные уже на пластинах */
static int disk_write_data(u32 lba, const void *buf, int last)
{
    if (last || !use_ata || ramdisk_active() || (lba < 700 && lba != 100)) return disk_write(lba, buf);
    return ata_write_fast(disk_base + lba, buf);
}
/* (4.1) где Runix на диске: раздел 7F; если он не с сектора 1 — Runix стоит рядом с другой системой
   и начинается с (начало раздела + 8) — там его сектор 0 (install, режим S). Проверка — подпись в секторе 100. */
static u8 super[512], sec[512];
static void find_base(void)
{
    u8 *m = super, *b = sec;                        /* (их ещё не читали: fs_init прочтёт после) */
    disk_base = 0;
    if (!ata_read(0, m) || m[510] != 0x55 || m[511] != 0xAA) return;
    for (int i = 0; i < 4; i++) {
        const u8 *p = m + 446 + i * 16;
        u32 st; memcpy(&st, p + 8, 4);
        if (p[4] != 0x7F || st <= 1) continue;
        if (ata_read(st + 8 + 100, b) && !memcmp(b, "RUNIXFS1", 8)) { disk_base = st + 8; return; }
    }
}

/* ---------------- RunixFS (старая) и настройки ---------------- */
#define FS1_SUPER 100
static const char sig1[8] = { 'R','U','N','I','X','F','S','1' };
static u8 super[512];             /* сектор 100: подпись + настройки */


int  fs_setting_get(int offset) { return ready ? super[offset] : 0; }
void fs_setting_set(int offset, int value)
{
    if (!ready) return;
    super[offset] = (u8)value;
    disk_write(FS1_SUPER, super);
}
u8  *fs_setting_ptr(int offset) { return &super[offset]; }
/* Настройки из резервной копии: всё, кроме подписи и флага "работает" */
void fs_settings_restore(const u8 *s)
{
    if (!ready) return;
    for (int i = 8; i < 512; i++) if (i != SET_DIRTY) super[i] = s[i];
    disk_write(FS1_SUPER, super);
}
void fs_settings_save(void) { if (ready) disk_write(FS1_SUPER, super); }
int  fs_on_hard_disk(void) { return use_ata; }

/* ---------------- RunixFS2 ---------------- */
#define FS2_SUPER    700
#define FS2_COPY     710                        /* (4.7) запасная копия заголовка: место между FAT и данными свободно */
#define FS2_FAT      701                        /* где FAT на дискете */
#define FS2_DATA     712
#define FLOPPY_CLUSTERS (2880 - FS2_DATA)       /* 2168 */
#define MAX_CLUSTERS 65534                      /* номер кластера — 2 байта */
#define END          0xFFFF
#define CLUSTERS     clusters
#define FAT_SECTORS  fat_secs
#define T_FILE       1
#define T_WFILE      4                          /* (4.3) файл, скачанный с http-сайта (морской ёж на значке); в остальном — как T_FILE */
#define IS_FILE(t)   ((t) == T_FILE || (t) == T_WFILE)
#define T_DIR        2
#define DIR_SECTORS  16                         /* папка — до 256 записей */

static const char sig2[8] = { 'R','U','N','I','X','F','S','2' };

struct entry {
    char name[24];
    u32  size;
    u16  first;
    u8   type;                  /* 0 — свободно, 1 — файл, 2 — папка */
    u8   owner;                 /* чей: 0 — системный, 1.. — пользователи, 255 — общий */
} __attribute__((packed));

/* ------------------------------------------------------------
   Права. Каждый файл и папка помнят хозяина (кто создал).
     читать можно всё;
     менять, удалять, переименовывать — только своё;
     создавать — в своих папках и в общих (255, например /tmp);
     администратор (главный пользователь) может всё.
   ------------------------------------------------------------ */
/* (4.3) у задачи может быть свой пользователь (вход по SSH — его права, а не того, кто за консолью) */
static struct fsu { int uid, admin; } fs_glob = { 1, 1 }, fs_tu[TASK_MAX];
static u8 fs_tset[TASK_MAX];
static struct fsu *TU(void) { int t = task_current(); return (t >= 0 && t < TASK_MAX && fs_tset[t]) ? &fs_tu[t] : &fs_glob; }
#define cur_uid (TU()->uid)
#define cur_admin (TU()->admin)
void fs_task_user(int t, int uid, int admin) { if (t < 0 || t >= TASK_MAX) return; if (uid < 0) fs_tset[t] = 0; else { fs_tu[t].uid = uid; fs_tu[t].admin = admin; fs_tset[t] = 1; } }
static int parent_owner;        /* хозяин папки, где лежит последняя часть пути */

void fs_set_user(int uid, int admin) { cur_uid = uid; cur_admin = admin; }

/* (3.5) системная задача (Runix Server: журнал, настройки, копии) — права системы, кто бы ни вошёл
   (и до входа по паролю, когда "работает никто"). Их назначает server.c */
static u32 sys_set;             /* (4.5) по биту на задачу: сервер и его службы; у новой задачи бит снят (fs_task_fresh) */
void fs_system_task(int task) { if (task >= 0 && task < TASK_MAX) sys_set |= 1u << task; }
void fs_task_fresh(int task) { if (task >= 0 && task < TASK_MAX) { sys_set &= ~(1u << task); fs_tset[task] = 0; } }   /* номер достался новой задаче — чужих прав ей не надо */
static int is_sys(void) { int t = task_current(); return t >= 0 && t < TASK_MAX && (sys_set >> t & 1) && !fs_tset[t]; }
static int is_admin(void) { return cur_admin || is_sys(); }
static int owner_now(void) { return is_sys() ? OWNER_SYSTEM : cur_uid; }

static int can_change(int owner) { return is_admin() || owner == cur_uid; }
static int can_create_here(void) { return is_admin() || parent_owner == cur_uid || parent_owner == OWNER_PUBLIC; }
static int abs_path(const char *path, char *out);
static int perm_w(const char *path) { char a[FS_PATH_MAX]; return abs_path(path, a) && perm_write_ok(a); }   /* (4.3) chmod: группа / остальные могут писать */

static int clusters = FLOPPY_CLUSTERS, fat_secs = 9;
static u32 fat_lba = FS2_FAT;
/* Секторов в кластере: на дискете и маленьком диске — 1 (512 байт).
   Номер кластера — 2 байта (до 65534), поэтому на диске больше
   32 МБ кластер больше: 2, 4... до 16 секторов (диск до 512 МБ).
   Записано в секторе 700 (байты 20..23). Папка занимает только
   первый сектор каждого своего кластера. */
static int spc = 1;
#define MAX_SPC 128                         /* (с 2.7) кластер до 64 КБ: диск до 4 ГБ */
static u32 cl_lba(u32 c) { return FS2_DATA + c * spc; }
static u16 fat[65536];
static u16 fat_disk[65536];             /* какой FAT лежит на диске сейчас */
static u8  sec[512];
static char cwd[FS_PATH_MAX] = "/";
static const char *err_text = "";

/* Загруженная папка: записи и из каких кластеров они */
static struct entry dir[DIR_SECTORS * 16];
static u16 dir_cl[DIR_SECTORS];
static int dir_n;

static int usb_err;                         /* последняя ошибка — от флешки (fs_error) */
const char *fs_error(void) { return usb_err == 1 ? usbfs_error() : usb_err == 2 ? macfs_error() : err_text; }
static int fail(const char *e) { err_text = e; return 0; }
static int klocked(const char *p)                  /* файл ядра (runix-kernel.*, ext.bin) или сама папка /sys */
{
    if (kernel_unlock) return 0;
    char a[FS_PATH_MAX];
    if (!abs_path(p, a)) return 0;                  /* (4.5) сверяем полный путь ("/sys/", "/tmp/../sys" — это тоже /sys); слишком длинный — точно не наш */
    const char *b = a;
    for (const char *q = a; *q; q++) if (*q == '/') b = q + 1;
    if (!strncmp(b, "runix-kernel.", 13) || !strcmp(b, "ext.bin") || !strcmp(a, "/sys") || !strncmp(a, "/sys/prev/", 10)) return !fail("the kernel files are locked");
    return 0;
}

/* ------------------------------------------------------------
   Журнал (с 3.0, только на жёстком диске). Одно изменение (записать
   файл, папку, удалить, переименовать) меняет секторы папок и FAT.
   Раньше они писались по одному: выключили свет посередине — папка
   и FAT не сходятся (потерянные или общие кластеры). Теперь:
     1. все эти секторы — сначала в файл /.journal;
     2. в его первый сектор — список "куда" и отметка "готово";
     3. потом — на свои места; 4. отметку стираем.
   При загрузке: отметка есть — дописать секторы из журнала (шаг 3).
   Где журнал — в секторе 700, байты 24..27.
   ------------------------------------------------------------ */
#define JN_SECS 63                      /* секторов данных в файле журнала */
#define JN_MAX  62                      /* (4.5) а записей "куда" в заголовок (512 байт) входит 62: 12 + 62 * 8 = 508 */
#define JN_MAGIC 0x4C4E4A52             /* "RJNL" */
static u32 jn_lba[JN_SECS + 1];         /* [0] — заголовок */
static int jn_on, tx_depth, tx_n;
static u32 tx_lba[JN_SECS];
static u8  tx_buf[JN_SECS][512];
static u8  jn_hdr[512];
static u32 jn_sum(const u8 *h) { u32 s = 0x1234; for (int i = 12; i < 512; i++) s = s * 31 + h[i]; return s; }
static int tx_flush(void)
{
    if (!tx_n) return 1;
    int ok = 1;
    for (int i = 0; i < tx_n; i++) ok &= disk_write_data(jn_lba[1 + i], tx_buf[i], i == tx_n - 1);   /* (4.7) кэш диска — один раз, после последнего */
    memset(jn_hdr, 0, 512);
    u32 m = JN_MAGIC, n = tx_n;
    for (int i = 0; i < tx_n; i++) { memcpy(jn_hdr + 12 + i * 8, &tx_lba[i], 4); memcpy(jn_hdr + 16 + i * 8, &jn_lba[1 + i], 4); }
    memcpy(jn_hdr + 4, &n, 4);
    u32 s = jn_sum(jn_hdr); memcpy(jn_hdr + 8, &s, 4);
    memcpy(jn_hdr, &m, 4);
    if (ok) ok = disk_write(jn_lba[0], jn_hdr);  /* готово: теперь изменение не потеряется */
    for (int i = 0; i < tx_n; i++) ok &= disk_write_data(tx_lba[i], tx_buf[i], i == tx_n - 1);
    memset(jn_hdr, 0, 512);
    if (ok) disk_write(jn_lba[0], jn_hdr);
    tx_n = 0;
    return ok;
}
/* секторы папок и FAT пишем через журнал (если он есть и идёт изменение) */
static int meta_write(u32 lba, const void *b)
{
    if (!jn_on || !tx_depth) return disk_write(lba, b);
    for (int i = 0; i < tx_n; i++) if (tx_lba[i] == lba) { memcpy(tx_buf[i], b, 512); return 1; }
    if (tx_n >= JN_MAX && !tx_flush()) return 0;   /* очень большое изменение — частями */
    tx_lba[tx_n] = lba; memcpy(tx_buf[tx_n], b, 512); tx_n++;
    return 1;
}
static int meta_read(u32 lba, void *b)              /* ещё не записанное — из журнала в памяти */
{
    for (int i = 0; i < tx_n; i++) if (tx_lba[i] == lba) { memcpy(b, tx_buf[i], 512); return 1; }
    return disk_read(lba, b);
}
static int fat_saved;                               /* (4.5) это изменение уже писало FAT */
static void tx_begin(void) { if (!tx_depth++) fat_saved = 0; }
static void fat_undo(void);
/* (4.5) ok = 0 — изменение не вышло (диск полон, ошибка): всё, что накопили, забыть, таблицу FAT — как была.
   Раньше недоделанное оставалось в памяти и попадало на диск со следующим файлом */
static int tx_end(int ok)
{
    if (--tx_depth > 0) return ok;
    tx_depth = 0;
    if (ok) return tx_flush();
    tx_n = 0;
    fat_undo();
    return 0;
}
static int find(const char *name);
static int walk_parent(const char *path, const char **last);
static int x_write_file(const char *path, const void *buf, int size);
static int x_stat(const char *path, u32 *size);
/* (4.7) Заголовок RunixFS2 — в двух местах: 700 и 710. Раньше один битый сектор 700 значил "диск новый",
   и Runix молча размечал его заново — все файлы пропадали. */
static int head_ok(const u8 *s)
{
    u32 n, lba, k;
    memcpy(&n, s + 12, 4); memcpy(&lba, s + 16, 4); memcpy(&k, s + 20, 4);
    return !memcmp(s, sig2, 8) && n <= MAX_CLUSTERS && k <= 256 && (n == 0 || lba > FS2_SUPER);
}
static int head_read(u8 *s) { return (disk_read(FS2_SUPER, s) && head_ok(s)) || (disk_read(FS2_COPY, s) && head_ok(s)); }
static int head_write(const u8 *s)
{
    int a = disk_write(FS2_SUPER, s), b = disk_write(FS2_COPY, s);
    return a || b;
}
static int all_zero(const u8 *s) { for (int i = 0; i < 512; i++) if (s[i]) return 0; return 1; }
/* журнал — файл /.journal (заголовок + JN_SECS секторов), его место — в секторе 700 */
static void jn_setup(void)
{
    u32 sz;
    const char *last;
    if (x_stat("/.journal", &sz) != 1 || sz != (JN_SECS + 1) * 512) {
        u8 *z = (u8 *)0xC00000;                     /* 12 МБ: при загрузке свободно (как в kguard.c) */
        memset(z, 0, (JN_SECS + 1) * 512);
        if (!x_write_file("/.journal", z, (JN_SECS + 1) * 512)) return;
    }
    if (!walk_parent("/.journal", &last)) return;
    int e = find(last);
    if (e < 0) return;
    int k = 0;
    for (u16 c = dir[e].first; c != END && c < CLUSTERS && k <= JN_SECS; c = fat[c])
        for (int j = 0; j < spc && k <= JN_SECS; j++) jn_lba[k++] = cl_lba(c) + j;
    if (k <= JN_SECS) return;
    if (!head_read(sec)) return;
    u32 old; memcpy(&old, sec + 24, 4);
    if (old != jn_lba[0]) { memcpy(sec + 24, &jn_lba[0], 4); head_write(sec); }
    jn_on = 1;
}
int fs_journal_on(void) { return jn_on; }

/* при загрузке: доиграть журнал (до чтения FAT) */
static void jn_replay(u32 hdr_lba)
{
    static u8 h[512], d[512];
    u32 m, n, s;
    if (!hdr_lba || !disk_read(hdr_lba, h)) return;
    memcpy(&m, h, 4); memcpy(&n, h + 4, 4); memcpy(&s, h + 8, 4);
    if (m != JN_MAGIC || n == 0 || n > JN_MAX || s != jn_sum(h)) return;
    for (u32 i = 0; i < n; i++) {
        u32 to, from;
        memcpy(&to, h + 12 + i * 8, 4); memcpy(&from, h + 16 + i * 8, 4);
        if (to <= FS2_SUPER || to >= fat_lba + fat_secs + (u32)clusters * spc + FS2_DATA) continue;   /* (4.5) не наше место */
        if (disk_read(from, d)) disk_write(to, d);
    }
    memset(h, 0, 512);
    disk_write(hdr_lba, h);
    char l[48]; ksprintf(l, "FS journal: finished %u unsaved sectors", n); klog(l);
}

/* Пишем только те секторы FAT, которые изменились */
static int save_fat(void)
{
    for (int i = 0; i < FAT_SECTORS; i++) {
        if (memcmp(fat + i * 256, fat_disk + i * 256, 512) == 0) continue;
        fat_saved = 1;
        if (!meta_write(fat_lba + i, (u8 *)fat + i * 512)) return 0;
        memcpy(fat_disk + i * 256, fat + i * 256, 512);
    }
    return 1;
}
static void fat_undo(void)                          /* FAT в памяти — снова такая, как на диске */
{
    if (fat_saved) for (int i = 0; i < FAT_SECTORS; i++) if (!disk_read(fat_lba + i, (u8 *)fat_disk + i * 512)) return;
    memcpy(fat, fat_disk, sizeof(fat));
    for (int c = CLUSTERS; c < 65536; c++) fat[c] = 0;
}
static int fat_room(u32 need)                       /* есть ли столько свободных кластеров */
{
    for (int c = 1; c < CLUSTERS && need; c++) if (fat[c] == 0) need--;
    return !need;
}
static u32 chain_len(u16 c) { u32 n = 0; while (c && c != END && c < CLUSTERS && n < (u32)CLUSTERS) { c = fat[c]; n++; } return n; }

static int next_free = 1;               /* откуда искать свободный */

static int alloc_cluster(void)
{
    for (int k = 0; k < CLUSTERS; k++) {
        int c = next_free + k;
        if (c >= CLUSTERS) c -= CLUSTERS - 1;   /* 0 — корневая папка */
        if (c >= 1 && fat[c] == 0) { fat[c] = END; next_free = c + 1 < CLUSTERS ? c + 1 : 1; return c; }
    }
    return -1;
}

static void free_chain(u16 c)
{
    while (c && c != END && c < CLUSTERS) { u16 next = fat[c]; fat[c] = 0; c = next; }   /* 0 — корневая папка: её не трогать */
}

static int load_dir(u16 first)
{
    dir_n = 0;
    memset(dir, 0, sizeof(dir));
    for (u16 c = first; c != END && c < CLUSTERS && dir_n < DIR_SECTORS; c = fat[c]) {
        if (!meta_read(cl_lba(c), (u8 *)dir + dir_n * 512)) return fail("disk error");
        dir_cl[dir_n++] = c;
    }
    return 1;
}

static int save_dir(void)
{
    for (int i = 0; i < dir_n; i++)
        if (!meta_write(cl_lba(dir_cl[i]), (u8 *)dir + i * 512)) return fail("disk error");
    return 1;
}

/* Длинные имена (с 2.7): больше 23 букв — первые 23 в записи (24-й байт = 1, метка),
   остальные (до 24) — в следующей записи с типом T_CONT. Всего до 47 букв. */
#define T_CONT 3
#define NAME_MAX_LEN 47
static void ent_name(int i, char *out)
{
    memcpy(out, dir[i].name, 23); out[23] = 0;
    if (dir[i].name[23] == 1 && i + 1 < dir_n * 16 && dir[i + 1].type == T_CONT) { memcpy(out + 23, dir[i + 1].name, 24); out[47] = 0; }
    else { memcpy(out, dir[i].name, 24); out[24] = 0; }
}
static int ent_slots(int i) { return dir[i].name[23] == 1 && i + 1 < dir_n * 16 && dir[i + 1].type == T_CONT ? 2 : 1; }
static void ent_clear(int i) { if (ent_slots(i) == 2) memset(&dir[i + 1], 0, sizeof(dir[i + 1])); dir[i].type = 0; }
static void ent_set_name(int i, const char *name)
{
    int l = strlen(name);
    memset(dir[i].name, 0, 24);
    if (l <= 23) { memcpy(dir[i].name, name, l); return; }
    memcpy(dir[i].name, name, 23); dir[i].name[23] = 1;
    memset(&dir[i + 1], 0, sizeof(dir[i + 1]));
    memcpy(dir[i + 1].name, name + 23, l - 23 > 24 ? 24 : l - 23);
    dir[i + 1].type = T_CONT;
}
static int find(const char *name)
{
    char nm[48];
    for (int i = 0; i < dir_n * 16; i++) {
        if (!dir[i].type || dir[i].type == T_CONT) continue;
        ent_name(i, nm);
        if (strcmp(nm, name) == 0) return i;
    }
    return -1;
}

/* Свободное место для записи в загруженной папке (если надо — растим) */
static int free_slot(void);
/* место под имя: одна запись или две подряд (длинное имя) */
static int name_slot(const char *name)
{
    if ((int)strlen(name) <= 23) return free_slot();
    for (int tries = 0; tries < 2; tries++) {
        for (int i = 0; i + 1 < dir_n * 16; i++) if (!dir[i].type && !dir[i + 1].type) return i;
        if (dir_n == DIR_SECTORS) return -1;
        int full = 1;                               /* растим папку: занимаем все свободные, потом новый сектор */
        for (int i = 0; i < dir_n * 16; i++) if (!dir[i].type) full = 0;
        if (!full) { int k = dir_n * 16; for (int i = 0; i < k; i++) if (!dir[i].type) { dir[i].type = 255; } int e = free_slot(); for (int i = 0; i < k; i++) if (dir[i].type == 255) dir[i].type = 0; if (e < 0) return -1; }
        else if (free_slot() < 0) return -1;
    }
    return -1;
}
static int free_slot(void)
{
    for (int i = 0; i < dir_n * 16; i++) if (!dir[i].type) return i;
    if (dir_n == DIR_SECTORS) return -1;
    int c = alloc_cluster();
    if (c < 0) return -1;
    fat[dir_cl[dir_n - 1]] = c;                 /* цепляем к концу папки */
    dir_cl[dir_n] = c;
    memset((u8 *)dir + dir_n * 512, 0, 512);
    dir_n++;
    return (dir_n - 1) * 16;
}

/* ------------------------------------------------------------
   Пути: "/docs/a.txt" (от корня) или "a.txt" (от текущей папки).
   Разбираем путь на части, учитывая "." и "..".
   ------------------------------------------------------------ */
#define MAX_PARTS 16
static char parts[MAX_PARTS][48];
static int  nparts;

static int split_path(const char *path)
{
    char full[FS_PATH_MAX * 2];
    int n = 0;
    if (path[0] != '/') {                       /* относительный — от cwd */
        for (const char *p = cwd; *p; p++) full[n++] = *p;
        full[n++] = '/';
    }
    if (strlen(path) >= sizeof(full) - n) return fail("path is too long");   /* (4.5) раньше конец молча отрезали */
    for (const char *p = path; *p; p++) full[n++] = *p;
    full[n] = 0;
    nparts = 0;
    for (char *p = full; *p; ) {
        while (*p == '/') p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != '/') p++;
        int len = p - start;
        if (len == 1 && start[0] == '.') continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') { if (nparts) nparts--; continue; }
        if (len > NAME_MAX_LEN) return fail("name is too long (47 characters max)");
        if (nparts == MAX_PARTS) return fail("path is too deep");
        memcpy(parts[nparts], start, len);
        parts[nparts][len] = 0;
        nparts++;
    }
    return 1;
}

/* Пройти по папкам до последней части пути. Загружает папку,
   где лежит последняя часть; *last — её имя ("" — это корень) */
static u16 walk_ban;                /* (4.5) x_rename: через эту папку идти нельзя (её саму переносим) */
static int walk_parent(const char *path, const char **last)
{
    if (!split_path(path)) return 0;
    if (!load_dir(0)) return 0;
    parent_owner = 0;                           /* "/" — системная */
    for (int i = 0; i < nparts - 1; i++) {
        int e = find(parts[i]);
        if (e < 0) return fail("folder not found");
        if (dir[e].type != T_DIR) return fail("not a folder");
        parent_owner = dir[e].owner;
        if (walk_ban && dir[e].first == walk_ban) return fail("a folder can not be moved into itself");
        if (!load_dir(dir[e].first)) return 0;
    }
    *last = nparts ? parts[nparts - 1] : "";
    return 1;
}

/* Первый кластер папки по пути (-1 — нет такой папки) */
static int dir_cluster(const char *path)
{
    const char *last;
    if (!walk_parent(path, &last)) return -1;
    if (!last[0]) return 0;
    int e = find(last);
    if (e < 0) { fail("folder not found"); return -1; }
    if (dir[e].type != T_DIR) { fail("not a folder"); return -1; }
    return dir[e].first;
}

static int name_ok(const char *name)
{
    if (!name[0]) return fail("empty name");
    for (const char *p = name; *p; p++)
        if ((u8)*p <= ' ' || *p == '/') return fail("bad name: no spaces or '/'");
    return 1;
}

/* ---------------- то, чем пользуются команды ---------------- */
int fs_ready(void) { return ready; }
const char *fs_cwd(void) { return cwd; }

static int x_list(const char *path, struct fs_item *items, int max)
{
    int c = dir_cluster(path);
    if (c < 0 || !load_dir(c)) return -1;
    int n = 0;
    for (int i = 0; i < dir_n * 16 && n < max; i++) {
        if (!dir[i].type || dir[i].type == T_CONT) continue;
        ent_name(i, items[n].name);
        if (c == 0 && !strcmp(items[n].name, ".journal")) continue;    /* журнал файловой системы — не показываем */
        items[n].size = dir[i].size;
        items[n].is_dir = dir[i].type == T_DIR;
        items[n].owner = dir[i].owner | (dir[i].type == T_WFILE ? FS_WEB_BIT : 0);   /* (4.3) морской ёж */
        n++;
    }
    return n;
}

/* Что это: 1 — файл, 2 — папка, 0 — нет такого. Размер — в *size */
static int x_stat(const char *path, u32 *size)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    if (!last[0]) { if (size) *size = 0; return T_DIR; }
    int e = find(last);
    if (e < 0) return 0;
    if (size) *size = dir[e].size;
    return dir[e].type == T_WFILE ? T_FILE : dir[e].type;
}

/* ------------------------------------------------------------
   (4.1) Шифрование домашней папки (homelock.c даёт ключ после входа).
   Файл внутри /home/ИМЯ/ шифруется по секторам, как в BitLocker и
   LUKS: AES-128-XTS, "номер сектора" — первый кластер файла и номер
   сектора внутри файла. Размер файлов не меняется. Имена файлов
   видны, содержимое без пароля — мусор. Ключ — только в памяти.
   ------------------------------------------------------------ */
struct hkey { char name[16]; u8 key[64]; int on; };   /* on — длина ключа: 64 (AES-256) или 32 (старые папки) */
static struct hkey hkeys[4];
static int hk_off;                                  /* 1 — не шифровать (перешифровка в homelock.c) */
int fs_home_key(const char *name, const u8 *key, int len)    /* key == 0 — забыть ключ */
{
    struct hkey *f = 0;
    for (int i = 0; i < 4; i++) if (hkeys[i].on && !strcmp(hkeys[i].name, name)) f = &hkeys[i];
    if (!key) { if (f) wipe(f, sizeof(*f)); home_xts(0, 0, 0, 0, 0); return 1; }
    if (!f) for (int i = 0; i < 4 && !f; i++) if (!hkeys[i].on) f = &hkeys[i];
    if (!f) return 0;
    ksprintf(f->name, "%s", name);
    memcpy(f->key, key, len);
    f->on = len;
    return 1;
}
void fs_home_key_pause(int off) { hk_off = off; }
static int hk_wipe;
void fs_home_wipe(int on) { hk_wipe = on; }          /* 1 — старое содержимое перезаписываемых файлов затирать нулями */
int fs_home_key_get(const char *name, u8 *out)
{
    for (int i = 0; i < 4; i++) if (hkeys[i].on && !strcmp(hkeys[i].name, name)) { memcpy(out, hkeys[i].key, 64); return hkeys[i].on; }
    return 0;
}
void fs_home_key_keep(const char *name)             /* вошёл другой — чужие ключи забыть */
{
    for (int i = 0; i < 4; i++) if (hkeys[i].on && strcmp(hkeys[i].name, name ? name : "")) { wipe(&hkeys[i], sizeof(hkeys[i])); home_xts(0, 0, 0, 0, 0); }
}
static struct hkey *hk_now(void)                    /* после walk_parent: файл в чьей-то зашифрованной папке? */
{
    if (hk_off || nparts < 3 || strcmp(parts[0], "home") || !strncmp(parts[nparts - 1], ".homekey", 8) || !strncmp(parts[nparts - 1], ".vault", 6)) return 0;
    for (int i = 0; i < 4; i++) if (hkeys[i].on && !strcmp(hkeys[i].name, parts[1])) return &hkeys[i];
    return 0;
}
static void xts(struct hkey *h, u16 first, u32 idx, u8 *d, int enc) { home_xts(h->key, first, idx, d, enc | (h->on == 64) << 1); }   /* AES — в модуле ext (homelock.c) */
int fs_home_crypt_path(const char *path)            /* 1 — этот путь шифруется сейчас */
{
    if (!split_path(path)) return 0;
    struct hkey *h = hk_now();
    return h ? (int)(h - hkeys) + 1 : 0;           /* какой ключ: у разных пользователей — разные */
}

static int x_read_file(const char *path, void *buf, int max)
{
    const char *last;
    if (!walk_parent(path, &last)) return -1;
    int e = find(last);
    if (e < 0) { fail("file not found"); return -1; }
    if (!IS_FILE(dir[e].type)) { fail("this is a folder"); return -1; }
    int size = dir[e].size, done = 0;
    if (size > max) { fail("file is too big"); return -1; }
    struct hkey *hk = hk_now();
    u16 first = dir[e].first;
    for (u16 c = dir[e].first; c && c != END && c < CLUSTERS && done < size; c = fat[c])
        for (int k = 0; k < spc && done < size; k++) {      /* секторы кластера по очереди */
            if (!disk_read(cl_lba(c) + k, sec)) { fail("disk error"); return -1; }
            if (hk) xts(hk, first, done / 512, sec, 0);
            int part = size - done > 512 ? 512 : size - done;
            memcpy((u8 *)buf + done, sec, part);
            done += part;
        }
    if (done < size) { fail("the file is damaged (fsck)"); return -1; }   /* (4.5) цепочка кончилась раньше файла */
    return size;
}

static void wipe_chain(u16 c)                       /* (4.1) homelock on: открытый текст не должен остаться в свободных секторах */
{
    memset(sec, 0, 512);
    for (u32 n = chain_len(c); n; n--, c = fat[c]) for (int k = 0; k < spc; k++) disk_write(cl_lba(c) + k, sec);
}
/* (4.6) прежние ключи и отпечатки паролей не оставлять в свободных секторах: старым паролем открылся бы и новый ключ */
static int is_secret(const char *n) { return !strncmp(n, ".homekey", 8) || !strncmp(n, ".vault", 6) || !strncmp(n, "shadow", 6); }
static int x_write_file(const char *path, const void *buf, int size)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    if (!name_ok(last)) return 0;
    int e = find(last);
    if (e >= 0 && dir[e].type == T_DIR) return fail("this is a folder");
    if (e >= 0 && !can_change(dir[e].owner) && !perm_w(path)) return fail("permission denied: the file is not yours");
    if (e < 0) {
        if (!can_create_here() && !perm_w(path)) return fail("permission denied: not your folder");
        e = name_slot(last);
        if (e < 0) return fail("folder or disk is full");
        memset(&dir[e], 0, sizeof(dir[e]));
        ent_set_name(e, last);
        dir[e].type = T_FILE;
        dir[e].first = END;
        dir[e].owner = owner_now();
    }
    /* (4.5) сначала — хватит ли места: раньше на полном диске старый файл пропадал, а новый не записывался.
       Свободного хватает — старое содержимое живёт, пока новое не записано целиком; впритык — пишем на его место */
    u16 old = dir[e].first;
    u32 need = ((u32)size + 512 * spc - 1) / (512 * spc), oldn = chain_len(old);
    if (size < 0) return fail("bad size");
    int keep = fat_room(need);
    if (!keep && (need <= oldn ? 0 : !fat_room(need - oldn))) return fail("disk is full");
    int sw = hk_wipe || is_secret(last);
    if (sw && !keep) wipe_chain(old);
    if (!keep) free_chain(old);
    u16 first = END, prev = END;
    struct hkey *hk = hk_now();
    for (int done = 0; done < size; ) {
        int c = alloc_cluster();
        if (c < 0) return fail("disk is full");
        if (prev == END) first = c; else fat[prev] = c;
        prev = c;
        for (int k = 0; k < spc && done < size; k++, done += 512) {
            memset(sec, 0, 512);
            memcpy(sec, (const u8 *)buf + done, size - done > 512 ? 512 : size - done);
            if (hk) xts(hk, first, done / 512, sec, 1);
            if (!disk_write_data(cl_lba(c) + k, sec, done + 512 >= size)) return fail("disk error");
        }
    }
    if (hk_wipe && keep) wipe_chain(old);
    u16 wc[16]; int wn = 0;                         /* пароли и ключи: затереть старое, только когда новое уже на месте */
    if (keep && sw && !hk_wipe) for (u16 c = old; c != END && c < CLUSTERS && wn < 16; c = fat[c]) wc[wn++] = c;
    if (keep) free_chain(old);
    dir[e].first = first;
    dir[e].size = size;
    if (!save_dir() || !save_fat()) return 0;
    if (wn) { memset(sec, 0, 512); for (int i = 0; i < wn; i++) for (int k = 0; k < spc; k++) disk_write(cl_lba(wc[i]) + k, sec); }
    return 1;
}

static int x_mkdir(const char *path)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    if (!last[0] || !name_ok(last)) return 0;
    if (find(last) >= 0) return fail("this name already exists");
    if (!can_create_here() && !perm_w(path)) return fail("permission denied: not your folder");
    int e = name_slot(last);
    if (e < 0) return fail("folder is full");
    int c = alloc_cluster();
    if (c < 0) return fail("disk is full");
    memset(sec, 0, 512);                        /* пустая папка */
    if (!disk_write(cl_lba(c), sec)) return fail("disk error");
    memset(&dir[e], 0, sizeof(dir[e]));
    ent_set_name(e, last);
    dir[e].type = T_DIR;
    dir[e].first = c;
    dir[e].owner = owner_now();
    return save_dir() && save_fat();
}

static struct entry ent_spare[DIR_SECTORS * 16];   /* (4.3) запасная копия папки (x_remove, migrate) */
static int x_remove(const char *path)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    if (!last[0]) return fail("can not remove the root folder");
    int e = find(last);
    if (e < 0) return fail("not found");
    if (!can_change(dir[e].owner) && !perm_w(path)) return fail("permission denied: it is not yours");
    u16 first = dir[e].first;
    if (dir[e].type == T_FILE && is_secret(last)) wipe_chain(first);
    if (dir[e].type == T_DIR) {                 /* папку — только пустую */
        struct entry *saved = ent_spare;          /* (4.3) общий с migrate: они не бывают одновременно */
        static u16 saved_cl[DIR_SECTORS];
        int saved_n = dir_n;
        memcpy(saved, dir, sizeof(dir)); memcpy(saved_cl, dir_cl, sizeof(dir_cl));
        if (!load_dir(first)) return 0;
        for (int i = 0; i < dir_n * 16; i++) if (dir[i].type && dir[i].type != T_CONT) return fail("folder is not empty");
        memcpy(dir, saved, sizeof(dir)); memcpy(dir_cl, saved_cl, sizeof(dir_cl));
        dir_n = saved_n;
    }
    ent_clear(e);
    free_chain(first);
    return save_dir() && save_fat();
}

/* Переименовать или перенести: fs_rename("a.txt", "b.txt"),
   fs_rename("a.txt", "docs") — если docs папка, файл переедет туда */
static int x_rename(const char *from, const char *to)
{
    const char *last;
    char name[48], oldname[48];
    if (!walk_parent(from, &last)) return 0;
    int e = find(last);
    if (!last[0] || e < 0) return fail("not found");
    if (!can_change(dir[e].owner) && !perm_w(from)) return fail("permission denied: it is not yours");
    struct entry moving = dir[e];
    ent_name(e, oldname);
    /* куда: в папку (сохранив имя) или новое имя */
    char target[FS_PATH_MAX * 2];
    u32 sz;
    if (strlen(to) + strlen(oldname) + 2 > sizeof(target)) return fail("path is too long");   /* (4.5) */
    if (x_stat(to, &sz) == T_DIR) {
        ksprintf(target, "%s/%s", to, oldname);
    } else {
        memcpy(target, to, strlen(to) + 1);
    }
    if (x_stat(target, &sz)) return fail("this name already exists");
    walk_ban = moving.type == T_DIR ? moving.first : 0;   /* папку в саму себя — нельзя: она стала бы недоступной */
    int w = walk_parent(target, &last);
    walk_ban = 0;
    if (!w || !name_ok(last)) return 0;
    if (!can_create_here() && !perm_w(target)) return fail("permission denied: not your folder");
    memcpy(name, last, strlen(last) + 1);
    int slot = name_slot(name);
    if (slot < 0) return fail("folder is full");
    dir[slot] = moving;
    ent_set_name(slot, name);
    if (!save_dir() || !save_fat()) return 0;
    if (!walk_parent(from, &last)) return 0;    /* старую запись — убрать */
    e = find(last);
    if (e >= 0) { ent_clear(e); return save_dir(); }
    return 1;
}

static int x_chdir(const char *path)
{
    if (dir_cluster(path) < 0) return 0;
    split_path(path);                           /* собираем новый путь */
    int n = 0;
    cwd[n++] = '/';
    for (int i = 0; i < nparts; i++) {
        int len = strlen(parts[i]);
        if (n + len + 2 >= FS_PATH_MAX) return fail("path is too long");
        if (i) cwd[n++] = '/';
        memcpy(cwd + n, parts[i], len);
        n += len;
    }
    cwd[n] = 0;
    return 1;
}

u32 fs_total_bytes(void) { return (u32)CLUSTERS * 512 * spc; }

u32 fs_free_bytes(void)
{
    u32 n = 0;
    for (int c = 1; c < CLUSTERS; c++) if (fat[c] == 0) n++;
    return n * 512 * spc;
}

/* ------------------------------------------------------------
   Запуск: настройки (сектор 100) и RunixFS2. Если RunixFS2 ещё
   нет — размечаем и переносим туда файлы из старой RunixFS.
   ------------------------------------------------------------ */
static const char readme[] =
    "Welcome to Runix!\n"
    "\n"
    "Files live in RunixFS2: folders and files up to 256 KB.\n"
    "Commands: ls, cd, pwd, mkdir, cat, edit, rm, mv, df\n"
    "Programs live in /bin: type their name to run them.\n"
    "  rain &              run a program in the background (ps, kill)\n"
    "  cat a.txt | wc      pipes;  ls > list.txt  write into a file\n"
    "  useradd, su, users  users; your home folder is /home/NAME\n"
    "  web example.com     the text web browser\n"
    "  pack, unpack        .pak archives\n"
    "  basic               the BASIC language (examples: /docs/basic)\n"
    "  get URL, web URL    download a file; browser with https\n"
    "  rm, trash, cp       delete to the trash, restore, copy\n"
    "  clock sync, alarm   exact time and the alarm clock\n"
    "  lock                lock the screen (if you have a password)\n"
    "  httpd start         web server: http://localhost:8080/ on the Mac\n"
    "  F1..F4 desktops, F5 move window, Ctrl+Space EN/RU, F10 right click\n"
    "  no mouse: hold right Alt + arrows move it, Enter = left, Space = right button\n"
    "In the editor: arrows move, Ctrl+S saves, Esc exits.\n";

/* ------------------------------------------------------------
   Разделы жёсткого диска (таблица в секторе 0, ставит install):
   7F — Runix, 82 — подкачка (swap), 06/0B/0C/0E — Data (FAT).
   ------------------------------------------------------------ */
static int parts_read;
static u32 part_runix_end, swap_start, swap_size, data_start, data_size;

static void read_parts(void)
{
    if (parts_read) return;
    parts_read = 1;
    static u8 m[512];
    if (!use_ata && !ata_sectors() && !ata_init()) return;
    if (!ata_read(0, m) || m[510] != 0x55 || m[511] != 0xAA) return;
    for (int i = 0; i < 4; i++) {
        const u8 *p = m + 446 + i * 16;
        u32 st, sz;
        memcpy(&st, p + 8, 4); memcpy(&sz, p + 12, 4);
        if (!sz) continue;
        if (p[4] == 0x7F) part_runix_end = st + sz;
        if (p[4] == 0x82) { swap_start = st; swap_size = sz; }
        if (p[4] == 0x06 || p[4] == 0x0B || p[4] == 0x0C || p[4] == 0x0E) { data_start = st; data_size = sz; }
    }
}
int data_partition(u32 *start, u32 *size) { read_parts(); if (start) *start = data_start; if (size) *size = data_size; return data_size != 0; }
void parts_reread(void) { parts_read = 0; }          /* (4.7) раздел Data только что сделали (install.c data_make) */
u32 swap_partition_mb(void) { read_parts(); return swap_size / 2048; }
/* Раздел подкачки, размеченный Runix (в первом секторе — "RUNIXSWAP"): 1 — есть */
int swap_partition(u32 *start, u32 *size)
{
    read_parts();
    if (!swap_size) return 0;
    static int checked = -1;
    if (checked < 0) { static u8 b[512]; checked = ata_read(swap_start, b) && !memcmp(b, "RUNIXSWAP", 9); }
    *start = swap_start; *size = swap_size;
    return checked;
}

/* Чтение заголовка RunixFS2: размер и где FAT */
static void read_layout(const u8 *s)
{
    u32 n, lba;
    memcpy(&n, s + 12, 4);
    memcpy(&lba, s + 16, 4);
    if (n == 0 || n > MAX_CLUSTERS) { n = FLOPPY_CLUSTERS; lba = FS2_FAT; }
    u32 k;
    memcpy(&k, s + 20, 4);
    spc = (k >= 1 && k <= MAX_SPC) ? (int)k : 1;
    clusters = n;
    fat_lba = lba;
    fat_secs = (n * 2 + 511) / 512;
}

/* Сколько кластеров по k секторов поместится в avail секторов
   (вместе с таблицей FAT в конце) */
static u32 fit_clusters(u32 avail, int k)
{
    u32 n = avail / k;
    if (n > MAX_CLUSTERS) n = MAX_CLUSTERS;
    while (n && n * k + (n * 2 + 511) / 512 > avail) n--;
    return n;
}

static void write_layout(void)
{
    u32 n = clusters, k = spc;
    if (!head_read(sec)) { memset(sec, 0, 512); memcpy(sec, sig2, 8); sec[8] = 1; }
    memcpy(sec + 12, &n, 4);
    memcpy(sec + 16, &fat_lba, 4);
    memcpy(sec + 20, &k, 4);
    head_write(sec);
}

/* ------------------------------------------------------------
   Переход на большие кластеры (диск больше 32 МБ). Номера
   кластеров меняют место на диске, поэтому все файлы сначала
   читаем в память (32..60 МБ — там пока нет программ),
   размечаем диск заново и записываем всё обратно.
   ------------------------------------------------------------ */
struct mig { char path[FS_PATH_MAX]; u32 size, off; u16 first; u8 type, owner; };
#define MIG_LIST ((struct mig *)0x2000000)
#define MIG_MAXN 4096
#define MIG_DATA ((u8 *)0x2000000 + MIG_MAXN * sizeof(struct mig))
#define MIG_END  ((u8 *)0x3C00000)

static int migrate(int k, u32 n)
{
    struct mig *m = MIG_LIST;
    int cnt = 0;
    u32 used = 0;
    struct entry *tmp = ent_spare;                  /* (4.3) общий с x_remove */
    /* 1. всё — в память. Очередь папок — это сам список m (тип 2) */
    int head = -1;                                  /* -1 — корень */
    for (;;) {
        u16 first = head < 0 ? 0 : m[head].first;
        const char *base = head < 0 ? "" : m[head].path;
        if (!load_dir(first)) return 0;
        int ne = dir_n * 16;
        memcpy(tmp, dir, ne * sizeof(struct entry));
        for (int i = 0; i < ne; i++) {
            if (!tmp[i].type || tmp[i].type == T_CONT) continue;
            if (cnt == MIG_MAXN) { kprintf("  too many files\n"); return 0; }
            struct mig *x = &m[cnt];
            char nm[48];
            memcpy(nm, tmp[i].name, 24); nm[24] = 0;
            if (tmp[i].name[23] == 1 && i + 1 < ne && tmp[i + 1].type == T_CONT) { nm[23] = 0; memcpy(nm + 23, tmp[i + 1].name, 24); nm[47] = 0; }   /* длинное имя */
            if (strlen(base) + strlen(nm) + 2 >= FS_PATH_MAX) continue;
            ksprintf(x->path, "%s/%s", base, nm);
            x->type = tmp[i].type; x->owner = tmp[i].owner; x->first = tmp[i].first;
            x->size = IS_FILE(x->type) ? tmp[i].size : 0;
            x->off = used;
            if (IS_FILE(x->type)) {
                if (MIG_DATA + used + x->size + 512 > MIG_END) { kprintf("  too much data to convert\n"); return 0; }
                u32 done = 0;
                for (u16 c = x->first; c != END && c < CLUSTERS && done < x->size; c = fat[c])
                    for (int q = 0; q < spc && done < x->size; q++, done += 512)
                        if (!disk_read(cl_lba(c) + q, MIG_DATA + used + done)) return 0;
                used += (x->size + 3) & ~3u;
            }
            cnt++;
        }
        do head++; while (head < cnt && m[head].type != T_DIR);
        if (head >= cnt) break;
    }
    kprintf("  %d files and folders, %u KB read into memory\n", cnt, used / 1024);
    /* 2. новая разметка */
    spc = k; clusters = n;
    fat_secs = (n * 2 + 511) / 512;
    fat_lba = FS2_DATA + n * k;
    memset(fat, 0, sizeof(fat));
    memset(fat_disk, 0xEE, sizeof(fat_disk));
    fat[0] = END;
    if (!save_fat()) return 0;
    memset(sec, 0, 512);
    disk_write(cl_lba(0), sec);
    write_layout();
    /* 3. всё обратно (папки идут раньше своих файлов) */
    int a = cur_admin, u = cur_uid;
    cur_admin = 1;
    for (int i = 0; i < cnt; i++) {
        cur_uid = m[i].owner;
        int ok = m[i].type == T_DIR ? x_mkdir(m[i].path) : x_write_file(m[i].path, MIG_DATA + m[i].off, m[i].size);
        if (!ok) kprintf("  can not restore %s: %s\n", m[i].path, err_text);
    }
    cur_admin = a; cur_uid = u;
    return 1;
}

/* На жёстком диске: растянуть RunixFS2 на весь диск.
   Если кластеры прежнего размера помещаются — данные остаются
   на местах, добавляются новые свободные кластеры, а FAT переезжает
   в конец диска (сначала новая FAT, потом заголовок).
   Если диск больше 32 МБ — переходим на кластеры побольше. */
static void fs_grow(void)
{
    if (!use_ata) return;
    read_parts();
    u32 total = part_runix_end ? part_runix_end - disk_base : ata_sectors();   /* только свой раздел, если диск размечен на несколько (от начала Runix) */
    if (total <= FS2_DATA + 16) return;
    u32 avail = total - FS2_DATA;
    int k = spc;
    while (k < MAX_SPC && avail / k > MAX_CLUSTERS + 256) k *= 2;
    if (k != spc) {
        u32 n = fit_clusters(avail, k);
        kprintf("The hard disk is %u MB: RunixFS2 switches to %d KB clusters...\n", total / 2048, k / 2);
        if (!migrate(k, n)) kprintf("  could not convert - staying with the old size\n");
        else kprintf("  done: %u MB for files\n", n * k / 2048);
        return;
    }
    u32 n = fit_clusters(avail, spc);
    if ((int)n <= clusters) return;
    kprintf("Growing RunixFS2 to fill the hard disk: %u KB -> %u KB...\n",
            (u32)clusters * spc / 2, n * spc / 2);
    int old = clusters;
    clusters = n;
    fat_secs = (n * 2 + 511) / 512;
    fat_lba = FS2_DATA + n * spc;
    for (int c = old; c < clusters; c++) fat[c] = 0;
    for (int i = 0; i < fat_secs; i++)
        if (!disk_write(fat_lba + i, (u8 *)fat + i * 512)) { kprintf("  disk error\n"); return; }
    memcpy(fat_disk, fat, sizeof(fat));
    write_layout();
}

/* Кто хозяин (для ls); -1 — нет такого */
static int x_owner(const char *path)
{
    const char *last;
    if (!walk_parent(path, &last)) return -1;
    if (!last[0]) return 0;
    int e = find(last);
    return e < 0 ? -1 : dir[e].owner;
}

/* Отдать файл или папку другому хозяину (только администратор) */
/* (4.3) морской ёж: пометить файл «скачан с http-сайта». Снять пометку нельзя (только удалить файл) */
static int x_web_mark(const char *path)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    int e = find(last);
    if (!last[0] || e < 0 || !IS_FILE(dir[e].type)) return fail("not found");
    if (dir[e].type == T_WFILE) return 1;
    dir[e].type = T_WFILE;
    return save_dir();
}
static int x_web_marked(const char *path)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    int e = find(last);
    return last[0] && e >= 0 && dir[e].type == T_WFILE;
}
static int x_set_owner(const char *path, int uid)
{
    const char *last;
    if (!cur_admin) return fail("permission denied: only the administrator can do this");
    if (!walk_parent(path, &last)) return 0;
    int e = find(last);
    if (!last[0] || e < 0) return fail("not found");
    dir[e].owner = uid;
    return save_dir();
}

int fs_init(void)
{
    ready = 0;
    use_ata = (BOOT_DRIVE & 0x80) != 0 && !ramdisk_active();   /* с флешки (Live USB) файлы — в памяти */
    if (use_ata) find_base();
    /* сектор настроек; на новом диске — создаём (как сделал бы v0.8) */
    if (!disk_read(FS1_SUPER, super)) return 0;
    if (memcmp(super, sig1, 8) != 0) {
        memset(super, 0, 512);
        memcpy(super, sig1, 8);
        super[SET_COLOR] = LIGHTGRAY;
        if (!disk_write(FS1_SUPER, super)) return 0;
    }
    /* RunixFS2 */
    int fresh = 0, got = disk_read(FS2_SUPER, sec);
    if (got && head_ok(sec)) {                  /* цел: копии ещё нет или она старая — обновить */
        static u8 cp[512];
        if (!disk_read(FS2_COPY, cp) || memcmp(cp, sec, 512)) disk_write(FS2_COPY, sec);
    } else {
        int zero = got && all_zero(sec);
        if (disk_read(FS2_COPY, sec) && head_ok(sec)) {
            disk_write(FS2_SUPER, sec);
            klog("Files: the RunixFS header was damaged - restored from the copy");
        } else {                                /* размечать можно только пустой диск: и заголовок, и начало FAT — нули */
            if (!zero || !disk_read(FS2_FAT, sec) || !all_zero(sec)) {
                klog("Files: the RunixFS header is damaged and there is no copy - nothing was erased");
                return 0;
            }
            fresh = 1;
        }
    }
    if (fresh) {
        memset(sec, 0, 512);
        memcpy(sec, sig2, 8);
        if (!head_write(sec)) return 0;
        clusters = FLOPPY_CLUSTERS; fat_secs = 9; fat_lba = FS2_FAT;
        memset(fat, 0, sizeof(fat));
        memset(fat_disk, 0xEE, sizeof(fat_disk));   /* "на диске неизвестно что" */
        fat[0] = END;                           /* корневая папка */
        if (!save_fat()) return 0;
        spc = 1;
        memset(sec, 0, 512);
        if (!disk_write(FS2_DATA, sec)) return 0;
    } else {
        read_layout(sec);
        if (use_ata) { u32 jh; memcpy(&jh, sec + 24, 4); jn_replay(jh); }   /* выключили посреди записи — доделать */
        memset(fat, 0, sizeof(fat));
        for (int i = 0; i < FAT_SECTORS; i++)
            if (!disk_read(fat_lba + i, (u8 *)fat + i * 512)) return 0;
        for (int c = CLUSTERS; c < 65536; c++) fat[c] = 0;  /* хвост последнего сектора */
        memcpy(fat_disk, fat, sizeof(fat));
    }
    ready = 1;
    fs_grow();
    if (!head_read(sec)) return 0;
    if (sec[8] != 1) {                          /* старые файлы ещё не переносили */
        u32 sz;
        if (!x_stat("/readme.txt", &sz)) x_write_file("/readme.txt", readme, strlen(readme));
        if (!x_stat("/docs", &sz)) x_mkdir("/docs");
        if (!x_stat("/bin", &sz)) x_mkdir("/bin");
        if (!head_read(sec)) return 0;
        sec[8] = 1;
        head_write(sec);
    }
    /* папки для пользователей (Runix 1.1) */
    u32 sz;
    int uid = cur_uid;
    cur_uid = OWNER_SYSTEM;                     /* эти папки — системные */
    if (!x_stat("/home", &sz)) x_mkdir("/home");
    if (!x_stat("/etc", &sz)) x_mkdir("/etc");
    if (!x_stat("/tmp", &sz) && x_mkdir("/tmp")) x_set_owner("/tmp", OWNER_PUBLIC);
    if (!x_stat("/trash", &sz)) x_mkdir("/trash");            /* корзина (trash.c) */
    if (x_stat("/bin/crash", &sz)) x_remove("/bin/crash");    /* "плохую" программу больше не держим */
    if (use_ata) jn_setup();
    cur_uid = uid;
    return 1;
}

/* ------------------------------------------------------------
   Проверка RunixFS2 (как fsck в Linux).
   Обходим все папки от корня и отмечаем каждый кластер, который
   принадлежит какому-нибудь файлу или папке. Цепочка с петлёй
   или со ссылкой за край — "сломанная". Кластер, помеченный в
   таблице FAT как занятый, но ничей, — "потерянный": при починке
   (repair) он освобождается.
   ------------------------------------------------------------ */
static int x_check(int repair, struct fs_check *r)
{
    static u8 owned_bits[65536 / 8];             /* (3.3) по биту на кластер: 8 КБ вместо 64 */
#define owned(c)    (owned_bits[(c) >> 3] >> ((c) & 7) & 1)
#define own_set(c)  (owned_bits[(c) >> 3] |= 1 << ((c) & 7))
    u8 *todo = (u8 *)ent_spare;                  /* (4.5) по биту на папку, которую ещё обойти (было: не больше 256 папок, файлы остальных --fix портил) */
    _Static_assert(sizeof(ent_spare) >= 65536 / 8, "x_check: todo");
    memset(r, 0, sizeof(*r));
    memset(owned_bits, 0, sizeof(owned_bits));
    if (!ready) return fail("disk is not available");
    memset(todo, 0, 65536 / 8);
    todo[0] = 1;                                /* начинаем с корня */
    r->dirs = 1;
    int dirbad = 0;
    for (int from = 0; ; ) {
        int at = -1;
        for (int k = 0; k < 65536 / 8 && at < 0; k++) { int b = (from + k) & 8191; if (todo[b]) for (int i = 0; i < 8; i++) if (todo[b] >> i & 1) { at = b * 8 + i; break; } }
        if (at < 0) break;
        from = at >> 3;
        todo[from] &= ~(1 << (at & 7));
        u16 first = at;
        int dup = 0;
        for (u16 c = first; c != END; c = fat[c]) {   /* кластеры самой папки */
            if (c >= CLUSTERS || owned(c)) { r->broken++; if (c == first) dup = 1; else dirbad = 1; break; }
            own_set(c);
        }
        if (dup) continue;                      /* эту папку уже обходили (или она — кусок чужого файла) */
        if (!load_dir(first)) return 0;
        for (int i = 0; i < dir_n * 16; i++) {
            if (!dir[i].type || dir[i].type == T_CONT) continue;   /* продолжение длинного имени — не файл */
            if (dir[i].type == T_DIR) {
                r->dirs++;
                { u16 q = dir[i].first; if (!q || q >= CLUSTERS) r->broken++; else if (todo[q >> 3] >> (q & 7) & 1) r->broken++; else todo[q >> 3] |= 1 << (q & 7); }
                continue;
            }
            r->files++;
            u32 need = (dir[i].size + 512 * spc - 1) / (512 * spc), got = 0;
            for (u16 c = dir[i].first; c != END && got <= need; c = fat[c], got++) {
                if (c >= CLUSTERS || owned(c)) { r->broken++; break; }
                own_set(c);
            }
            if (got < need) r->broken++;        /* цепочка короче размера файла */
        }
    }
    for (int c = 0; c < CLUSTERS; c++) {
        if (owned(c)) r->used++;
        else if (fat[c]) {
            r->lost++;
            if (repair && !dirbad) fat[c] = 0;   /* (4.5) сломана цепочка папки — "ничьи" куски могут быть её файлами: не трогать */
        }
    }
    if (repair && r->lost && !save_fat()) return 0;
    memset(ent_spare, 0, sizeof(ent_spare));
    return 1;
#undef owned
#undef own_set
}

/* ------------------------------------------------------------
   "Замок": файлами могут пользоваться несколько задач сразу
   (консоль и фоновые программы), а буферы (папка, FAT) у нас
   общие. Поэтому в файловую систему — строго по одному.
   Если хозяина замка убили (kill), замок забираем.
   ------------------------------------------------------------ */
static volatile int lock_owner = -1;

static void lock(void)
{
    for (;;) {
        irq_off();
        if (lock_owner < 0) { lock_owner = task_current(); irq_on(); return; }
        if (!task_alive(lock_owner)) {              /* (4.5) хозяина убили посреди работы: недоделанное — забыть */
            lock_owner = task_current(); irq_on();
            tx_depth = tx_n = 0; walk_ban = 0;
            fat_saved = 1; fat_undo();
            return;
        }
        irq_on();
        sleep_ms(2);
    }
}
static void unlock(void) { lock_owner = -1; }
/* (4.5) замок флешки, /data, карты SD и папки Mac: у их драйверов общие буферы, а две задачи работали сразу.
   Берёт ext_path (если путь — туда), отпускает сам компилятор при выходе из функции (EXT_LOCK). Та же задача — можно повторно */
static volatile int xl_owner = -1, xl_n;
static void xlock(void)
{
    int me_ = task_current();
    for (;;) {
        irq_off();
        if (xl_owner >= 0 && xl_owner != me_ && !task_alive(xl_owner)) { xl_owner = -1; xl_n = 0; }
        if (xl_owner < 0 || xl_owner == me_) { xl_owner = me_; xl_n++; irq_on(); return; }
        irq_on();
        sleep_ms(2);
    }
}
static void xunlock(void) { irq_off(); if (--xl_n <= 0) { xl_n = 0; xl_owner = -1; } irq_on(); }
static void xl_out(int *k) { if (*k) xunlock(); }
#define EXT_LOCK __attribute__((cleanup(xl_out)))
int fs_task_busy(int t) { return t >= 0 && (lock_owner == t || xl_owner == t); }   /* task_kill: сейчас убивать нельзя — подождать */
void fs_task_gone(int t) { if (t >= 0 && xl_owner == t) { xl_n = 0; xl_owner = -1; } if (lock_owner == t) lock_owner = TASK_ALL; }   /* (номер достанется другой; TASK_ALL — "убит") */

#define LOCKED(call) { lock(); int r_ = call; unlock(); return r_; }
#define LOCKED_TX(call) { lock(); tx_begin(); int r_ = tx_end(call); unlock(); return r_; }   /* изменение — через журнал */

/* ------------------------------------------------------------
   Флешка — папка /usb. Пути внутри неё обслуживает драйвер FAT
   (usbdisk.c в модуле), остальные — RunixFS2, как раньше.
   ------------------------------------------------------------ */

static int abs_path(const char *path, char *out)  /* полный путь без "." и ".."; (4.5) 0 — слишком длинный или глубокий (out — пустой) */
{
    int n = 0, np = 0, at[32];
    char o[FS_PATH_MAX];                            /* собираем здесь: out может быть самим cwd (4.7: и не трогаем его раньше времени — cd папка на флешке уходил в /папка) */
    for (int pass = path[0] == '/'; pass < 2; pass++) {   /* относительный — сначала cwd */
        const char *p = pass ? path : cwd;
        while (*p) {
            while (*p == '/') p++;
            const char *st = p;
            while (*p && *p != '/') p++;
            int l = p - st;
            if (!l || (l == 1 && st[0] == '.')) continue;
            if (l == 2 && st[0] == '.' && st[1] == '.') { if (np) n = at[--np]; continue; }
            if (np == 32 || n + l + 2 >= FS_PATH_MAX) { err_text = "path is too long"; if (out != cwd) out[0] = 0; return 0; }
            at[np++] = n;
            o[n++] = '/';
            memcpy(o + n, st, l); n += l;
        }
    }
    if (!n) o[n++] = '/';
    o[n] = 0;
    memcpy(out, o, n + 1);
    return 1;
}

int fs_abs(const char *path, char *out) { return abs_path(path, out); }   /* (4.5) для prog.c и linux.c: проверяем и открываем один и тот же полный путь */

/* path — на флешке (1) или в общей папке Mac (2)? Тогда в rest — путь внутри */
static int ext_path1(const char *path, char *rest)
{
    char a[FS_PATH_MAX];
    if (!abs_path(path, a)) return 0;
    if (memcmp(a, "/usb", 4) && memcmp(a, "/mac", 4) && memcmp(a, "/data", 5) && memcmp(a, "/sd", 3)) return 0;
    int kind = !memcmp(a, "/usb", 4) && (!a[4] || a[4] == '/') ? 1 :
               !memcmp(a, "/mac", 4) && (!a[4] || a[4] == '/') ? 2 :
               !memcmp(a, "/data", 5) && (!a[5] || a[5] == '/') ? 3 :
               !memcmp(a, "/sd", 3) && (!a[3] || a[3] == '/') ? 4 : 0;
    if (kind == 4) {                                /* (4.3) карта SD — тот же драйвер FAT */
        fatfs_select(2);
        if (!usbfs_mounted()) return 0;
        ksprintf(rest, "%s", a[3] ? a + 4 : "");
        usb_err = 1;
        return 3;
    }
    if (kind == 3) {                                /* раздел Data — тот же драйвер FAT */
        if (!data_partition(0, 0)) return 0;
        fatfs_select(1);
        if (!usbfs_mounted()) return 0;
        ksprintf(rest, "%s", a[5] ? a + 6 : "");
        usb_err = 1;
        return 1;
    }
    if (kind == 1) fatfs_select(0);
    if (kind == 1 && !usbfs_mounted()) return 0;
    if (kind == 2 && !macfs_available()) return 0;
    if (kind) { ksprintf(rest, "%s", a[4] ? a + 5 : ""); usb_err = kind; }
    return kind;
}
static int ext_path(const char *path, char *rest)   /* не 0 — замок xlock взят: переменную объявлять с EXT_LOCK */
{
    xlock();
    int k = ext_path1(path, rest);
    if (!k) xunlock();
    return k;
}
static int usb_path(const char *path, char *rest) { return ext_path(path, rest) != 0; }

/* (с 3.0) чужие домашние папки и /etc/shadow закрыты: читать их может
   только хозяин и администратор */
static char cur_home[16];
void fs_set_home(const char *name) { int l = strlen(name); if (l > 15) l = 15; memcpy(cur_home, name, l); cur_home[l] = 0; }
/* (4.5) секреты системы: ключи (SSH, HTTPS, сертификаты), коды с телефона, резервные копии (в них /etc/shadow
   и чужие папки), настройки с паролями — читает только администратор и службы */
static int secret_file(const char *a)
{
    static const char *const pre[] = { "/etc/shadow", "/etc/totp", "/backups", "/var/netbackup.conf", "/var/ddns.conf", "/var/twin.conf",
                                       "/var/ups.conf", "/var/alerts.conf", "/var/cloud.shares" };
    for (u32 i = 0; i < sizeof(pre) / sizeof(pre[0]); i++) if (!strncmp(a, pre[i], strlen(pre[i]))) return 1;
    if (strncmp(a, "/etc/", 5) && strncmp(a, "/var/", 5)) return 0;
    for (const char *q = a; *q; q++) if (!strncmp(q, ".key", 4) && (!q[4] || q[4] == '.')) return 1;
    return 0;
}
static int may_read(const char *path)
{
    if (is_admin()) return 1;
    char a[FS_PATH_MAX];
    if (!abs_path(path, a)) return 0;
    if (!strncmp(a, "/tmp/.", 6)) { u32 z; if (fs_stat(a, &z) && fs_owner(a) != cur_uid) { err_text = "permission denied: this is another user's temporary file"; return 0; } }   /* (4.5) вывод команд по ssh и др. */
    if (secret_file(a)) { err_text = "permission denied: only the administrator can read it"; return 0; }
    { int r = perm_read_ok(a, fs_owner(a)); if (r >= 0) { if (!r) err_text = "permission denied (chmod)"; return r; } }   /* (4.3) */
    int hp = !strncmp(a, "/home/", 6) ? 6 : !strncmp(a, "/var/mail/", 10) ? 10 : 0;   /* (4.5) и чужая почта */
    if (!hp || !a[hp]) return 1;
    const char *hm = cur_home;
    { int t = task_current(); if (t >= 0 && t < TASK_MAX && fs_tset[t]) hm = user_name(); }   /* (4.3) сессия по сети — её пользователь */
    int l = strlen(hm);
    if (l && !strncmp(a + hp, hm, l) && (!a[hp + l] || a[hp + l] == '/')) return 1;
    err_text = "permission denied: this is another user's home folder";
    return 0;
}

int fs_list(const char *path, struct fs_item *items, int max)
{
    char r[FS_PATH_MAX], a[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_ == 1 || k_ == 3) return usbfs_list(r, items, max); if (k_ == 2) return macfs_list(r, items, max); }
    usb_err = 0;
    if (!may_read(path)) return -1;
    lock(); int n = x_list(path, items, max); unlock();
    if (n >= 0 && abs_path(path, a) && !strcmp(a, "/")) {
        xlock();                /* в корне — папки usb (флешка) и mac (общая с Mac) */
        fatfs_select(2);
        if (n < max && usbfs_mounted()) { memset(&items[n], 0, sizeof(items[n])); ksprintf(items[n].name, "sd"); items[n].is_dir = 1; items[n].owner = OWNER_PUBLIC; n++; }   /* (4.3) карта SD */
        fatfs_select(0);
        if (n < max && usbfs_mounted()) { memset(&items[n], 0, sizeof(items[n])); ksprintf(items[n].name, "usb"); items[n].is_dir = 1; items[n].owner = OWNER_PUBLIC; n++; }
        if (n < max && data_partition(0, 0)) { memset(&items[n], 0, sizeof(items[n])); ksprintf(items[n].name, "data"); items[n].is_dir = 1; items[n].owner = OWNER_PUBLIC; n++; }
        if (n < max && macfs_available()) { memset(&items[n], 0, sizeof(items[n])); ksprintf(items[n].name, "mac"); items[n].is_dir = 1; items[n].owner = OWNER_PUBLIC; n++; }
        xunlock();
    }
    return n;
}
int fs_stat(const char *path, u32 *size)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_ == 1 || k_ == 3) return usbfs_stat(r, size); if (k_ == 2) return macfs_stat(r, size); }
    usb_err = 0;
    LOCKED(x_stat(path, size))
}
int fs_read_file(const char *path, void *buf, int max)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_ == 1 || k_ == 3) return usbfs_read(r, buf, max); if (k_ == 2) return macfs_read(r, buf, max); }
    usb_err = 0;
    if (!may_read(path)) return -1;
    LOCKED(x_read_file(path, buf, max))
}
static int x_read_at(const char *path, u32 off, void *buf, int len)
{
    const char *last;
    if (!walk_parent(path, &last)) return -1;
    int e = find(last);
    if (e < 0) { fail("file not found"); return -1; }
    if (!IS_FILE(dir[e].type)) { fail("this is a folder"); return -1; }
    u32 size = dir[e].size, cb = spc * 512;
    struct hkey *hk = hk_now();
    u16 first = dir[e].first;
    if (off >= size) return 0;
    if ((u32)len > size - off) len = size - off;
    u16 c = dir[e].first;
    for (u32 skip = off / cb; skip && c && c != END && c < CLUSTERS; skip--) c = fat[c];
    u32 pos = off - off % cb;
    int done = 0;
    for (; c && c != END && c < CLUSTERS && done < len; c = fat[c])
        for (int k = 0; k < spc && done < len; k++, pos += 512) {
            if (pos + 512 <= off + done) continue;
            if (!disk_read(cl_lba(c) + k, sec)) { fail("disk error"); return done ? done : -1; }
            if (hk) xts(hk, first, pos / 512, sec, 0);
            u32 from = off + done - pos, part = 512 - from;
            if (part > (u32)(len - done)) part = len - done;
            memcpy((u8 *)buf + done, sec + from, part);
            done += part;
        }
    return done;
}
/* дописать в конец файла (create — новый): для больших файлов на флешке, разделе Data и в общей папке Mac */
/* (4.3) дописать в конец файла на диске Runix: последний кластер дополнить, новые — добавить
   (большие файлы по SFTP, логи), не переписывая весь файл */
static int x_append(const char *path, const void *buf, int len)
{
    const char *last;
    if (!walk_parent(path, &last)) return 0;
    int e = find(last);
    if (e < 0 || !IS_FILE(dir[e].type)) return fail("no such file");
    if (!can_change(dir[e].owner) && !perm_w(path)) return fail("permission denied: the file is not yours");
    struct hkey *hk = hk_now();
    u32 csz = spc * 512, nclus = 0, pos = dir[e].size;
    u16 first = dir[e].first, lastc = END;
    for (u16 c = first; c && c != END && c < CLUSTERS && nclus < (u32)CLUSTERS; c = fat[c]) { lastc = c; nclus++; }
    if (pos > nclus * csz) return fail("file system error (fsck)");
    if (len < 0 || pos + (u32)len < pos) return fail("file is too big");
    if (pos + len > nclus * csz && !fat_room((pos + len - nclus * csz + csz - 1) / csz)) return fail("disk is full");   /* (4.5) сразу, а не посередине */
    for (int done = 0; done < len; ) {
        if (pos >= nclus * csz) {
            int c = alloc_cluster();
            if (c < 0) return fail("disk is full");
            if (lastc == END) { first = c; dir[e].first = c; } else fat[lastc] = c;
            lastc = c; nclus++;
            continue;
        }
        u32 in = pos - (nclus - 1) * csz, lba = cl_lba(lastc) + in / 512;
        int o = in % 512, n = 512 - o;
        if (n > len - done) n = len - done;
        if (o) { if (!disk_read(lba, sec)) return fail("disk error"); if (hk) xts(hk, first, pos / 512, sec, 0); }
        else memset(sec, 0, 512);
        memcpy(sec + o, (const u8 *)buf + done, n);
        if (hk) xts(hk, first, pos / 512, sec, 1);
        if (!disk_write_data(lba, sec, done + n >= len)) return fail("disk error");
        pos += n; done += n;
    }
    dir[e].size = pos;
    return save_dir() && save_fat();
}
static struct { char p[FS_PATH_MAX]; u32 off; } mo[4];   /* докуда дописали файлы в /mac */
static int mo_n;
int fs_append(const char *path, const void *buf, int len, int create)
{
    char r[FS_PATH_MAX];
    EXT_LOCK int k_ = ext_path(path, r);
    if (k_ == 1 || k_ == 3) return usbfs_append(r, buf, len, create);
    if (k_ == 2) {                                 /* (4.5) место — для каждого файла своё (было одно на всех: две программы портили файлы друг другу) */
        int i = 0;
        while (i < 4 && strcmp(mo[i].p, r)) i++;
        if (i == 4) { i = mo_n++ & 3; memcpy(mo[i].p, r, strlen(r) + 1); u32 z = 0; mo[i].off = !create && macfs_stat(r, &z) == 1 ? z : 0; }
        if (create) mo[i].off = 0;
        int ok = macfs_write_at(r, mo[i].off, buf, len, create);
        if (ok) mo[i].off += len; else mo[i].p[0] = 0;
        return ok;
    }
    if (create) return fs_write_file(path, buf, len);    /* (4.3) и на диске Runix */
    usb_err = 0;
    if (klocked(path)) return 0;
    LOCKED_TX(x_append(path, buf, len))
}
/* кусок файла с места off: и на диске Runix, и на флешке / разделе Data, и в общей папке Mac */
int fs_read_at(const char *path, u32 off, void *buf, int len)
{
    char r[FS_PATH_MAX];
    EXT_LOCK int k_ = ext_path(path, r);
    if (k_ == 1 || k_ == 3) return usbfs_read_at(r, off, buf, len);
    if (k_ == 2) {
        int n = macfs_read_at(r, off, buf, len);
        if (n >= 0) return n;
        u32 sz;                                                    /* общая папка VirtualBox ещё не готова (помощник на Mac) — прочитать весь файл */
        if (macfs_stat(r, &sz) != 1 || sz > 0xE00000) return -1;
        u8 *tmp = (u8 *)0xC00000;
        int got = macfs_read(r, tmp, 0xE00000);
        if (got < 0 || off >= (u32)got) return got < 0 ? -1 : 0;
        if ((u32)len > got - off) len = got - off;
        memcpy(buf, tmp + off, len);
        return len;
    }
    usb_err = 0;
    if (!may_read(path)) return -1;
    LOCKED(x_read_at(path, off, buf, len))
}
int fs_write_file(const char *path, const void *buf, int size)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_ == 1 || k_ == 3) return usbfs_write(r, buf, size); if (k_ == 2) { memset(mo, 0, sizeof(mo)); return macfs_write(r, buf, size); } }
    usb_err = 0;
    if (klocked(path)) return 0;
    LOCKED_TX(x_write_file(path, buf, size))
}
int fs_mkdir(const char *path)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_ == 1 || k_ == 3) return usbfs_mkdir(r); if (k_ == 2) return macfs_mkdir(r); }
    usb_err = 0;
    LOCKED_TX(x_mkdir(path))
}
int fs_remove(const char *path)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_ == 1 || k_ == 3) return usbfs_remove(r); if (k_ == 2) { memset(mo, 0, sizeof(mo)); return macfs_remove(r); } }
    usb_err = 0;
    if (klocked(path)) return 0;
    LOCKED_TX(x_remove(path))
}
int fs_rename(const char *from, const char *to)
{
    char r1[FS_PATH_MAX], r2[FS_PATH_MAX];
    EXT_LOCK int u1 = usb_path(from, r1);
    EXT_LOCK int u2 = usb_path(to, r2);
    int cross = 0;
    if (klocked(from) || klocked(to)) return 0;
    if (!u1 && !u2) {                               /* (4.1) в зашифрованную папку / из неё — переписать содержимое */
        char d2[FS_PATH_MAX * 2];
        u32 z;
        if (fs_stat(to, &z) == 2) { const char *b = from; for (const char *p = from; *p; p++) if (*p == '/') b = p + 1; ksprintf(d2, "%s/%s", to, b); }
        else ksprintf(d2, "%s", to);
        lock(); cross = fs_home_crypt_path(from) != fs_home_crypt_path(d2); unlock();
        if (cross && fs_stat(from, &z) == 2) { err_text = "folders can not be moved into or out of an encrypted home folder (move the files)"; usb_err = 0; return 0; }
    }
    if (!u1 && !u2 && !cross) { usb_err = 0; LOCKED_TX(x_rename(from, to)) }
    /* с флешки / на флешку: скопировать и удалить */
    u32 sz;
    int t = fs_stat(from, &sz);
    if (t == 0) { err_text = "file not found"; usb_err = 0; return 0; }
    if (t == 2) { err_text = "folders can not be moved to or from the flash drive (copy the files)"; usb_err = 0; return 0; }
    char dst[FS_PATH_MAX * 2];
    if (fs_stat(to, &sz) == 2) {                    /* в папку — с тем же именем */
        const char *b = from;
        for (const char *p = from; *p; p++) if (*p == '/') b = p + 1;
        ksprintf(dst, "%s/%s", to, b);
    } else ksprintf(dst, "%s", to);
    u8 *buf = (u8 *)0xC00000;                       /* 12..28 МБ: большая рабочая память */
    int n = fs_read_file(from, buf, 0xF00000);
    if (n < 0 || !fs_write_file(dst, buf, n)) return 0;
    return fs_remove(from);
}
int fs_chdir(const char *path)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r);
      if (k_) {
        if ((k_ == 2 ? macfs_stat(r, 0) : usbfs_stat(r, 0)) != 2) return 0;
        return abs_path(path, cwd);
      } }
    usb_err = 0;
    LOCKED(x_chdir(path))
}

int fs_check(int repair, struct fs_check *r)                   LOCKED(x_check(repair, r))
int fs_owner(const char *path)
{
    char r[FS_PATH_MAX];
    { EXT_LOCK int k_ = ext_path(path, r); if (k_) return OWNER_PUBLIC; }     /* на флешке всё общее */
    LOCKED(x_owner(path))
}
int fs_set_owner(const char *path, int uid)                    LOCKED(x_set_owner(path, uid))
int fs_web_mark(const char *path)   { char r[FS_PATH_MAX]; { EXT_LOCK int k_ = ext_path(path, r); if (k_) return 0; } LOCKED(x_web_mark(path)) }     /* флешка, /data, /mac — пометку хранить негде */
int fs_web_marked(const char *path) { char r[FS_PATH_MAX]; { EXT_LOCK int k_ = ext_path(path, r); if (k_) return 0; } LOCKED(x_web_marked(path)) }
