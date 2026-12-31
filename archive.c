/* ============================================================
   archive.c — архивы .pak: много файлов в одном (как .zip,
   только без сжатия).

     pack ИМЯ.pak ФАЙЛ_ИЛИ_ПАПКА...   собрать
     unpack ИМЯ.pak [ПАПКА]           извлечь (по умолчанию —
                                      в папку с именем архива)
     unpack -l ИМЯ.pak                только показать, что внутри
   В RuniDesk: щелчок по файлу .pak в окне Files — извлечь.

   Устройство файла:
     "RPAK", число файлов (4 байта), потом для каждого:
       путь внутри архива (64 байта), размер (4 байта), данные.
     Папки записываются как пути вида "docs/a.txt".
   ============================================================ */
#include "runix.h"

#define NAME_LEN 64
struct pak_head { char name[NAME_LEN]; u32 size; } __attribute__((packed));

static u8 *pak = (u8 *)BIG(0);      /* сам архив */
static int pak_len, pak_count;
static u8 *file = (u8 *)BIG(1);
static const char *pak_err;

/* Добавить файл или папку (с вложенными) в архив */
static int add(const char *path, const char *inner, int depth, int verbose)
{
    u32 size;
    int type = fs_stat(path, &size);
    if (type == 0) { pak_err = "not found"; return 0; }
    if (type == 2) {                                    /* папка — всё, что в ней */
        if (depth > 4) { pak_err = "folders are too deep"; return 0; }
        /* (4.5) списки имён — в запасе за буферами архива (по 16 КБ): на стеке 6 вложенных папок не помещались */
        struct fs_item *items = (struct fs_item *)(BIG(depth / 3) + FILE_MAX + depth % 3 * 0x1500);
        int n = fs_list(path, items, 0x1500 / (int)sizeof(*items));
        if (n >= 0x1500 / (int)sizeof(*items)) { pak_err = "too many files in one folder"; return 0; }
        for (int i = 0; i < n; i++) {
            if (strlen(path) + strlen(items[i].name) + 2 > FS_PATH_MAX || strlen(inner) + strlen(items[i].name) + 2 > NAME_LEN) { pak_err = "a name is too long"; return 0; }
            char p[FS_PATH_MAX + 32], in[NAME_LEN + 32];
            ksprintf(p, "%s/%s", strcmp(path, "/") ? path : "", items[i].name);
            ksprintf(in, "%s%s%s", inner, inner[0] ? "/" : "", items[i].name);
            if (!add(p, in, depth + 1, verbose)) return 0;
        }
        return 1;
    }
    if (strlen(inner) >= NAME_LEN) { pak_err = "a name is too long"; return 0; }
    int len = fs_read_file(path, file, FILE_MAX);
    if (len < 0) { pak_err = "can not read a file"; return 0; }
    if (pak_len + (int)sizeof(struct pak_head) + len > FILE_MAX) { pak_err = "the archive would be bigger than 256 KB"; return 0; }
    struct pak_head h;
    memset(&h, 0, sizeof(h));
    memcpy(h.name, inner, strlen(inner));
    h.size = len;
    memcpy(pak + pak_len, &h, sizeof(h));
    memcpy(pak + pak_len + sizeof(h), file, len);
    pak_len += sizeof(h) + len;
    pak_count++;
    if (verbose) kprintf("  + %s (%d bytes)\n", inner, len);
    return 1;
}

/* Последняя часть пути: "/docs/a.txt" -> "a.txt" */
static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++) if (*p == '/' && p[1]) b = p + 1;
    return b;
}

static void cmd_pack0(char *arg)
{
    char *words[12];
    int n = 0;
    for (char *p = arg; *p && n < 12; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        words[n++] = p;
        while (*p && *p != ' ') p++;
    }
    if (n < 2) { kprintf("Usage: pack NAME.pak FILE_OR_FOLDER...\n   example: pack docs.pak /docs readme.txt\n"); return; }
    pak_len = 8; pak_count = 0;
    memcpy(pak, "RPAK", 4);
    for (int i = 1; i < n; i++) {
        char name[NAME_LEN];
        const char *b = base_name(words[i]);
        int l = strlen(b);
        if (l && b[l - 1] == '/') l--;
        if (l >= NAME_LEN) l = NAME_LEN - 1;
        memcpy(name, b, l); name[l] = 0;
        if (strcmp(words[i], "/") == 0) name[0] = 0;
        if (!add(words[i], name, 0, 1)) { set_color(LIGHTRED, BLACK); kprintf("pack: %s: %s.\n", words[i], pak_err); shell_set_color(0); return; }
    }
    memcpy(pak + 4, &pak_count, 4);
    if (!fs_write_file(words[0], pak, pak_len)) { set_color(LIGHTRED, BLACK); kprintf("pack: %s.\n", fs_error()); shell_set_color(0); return; }
    set_color(LIGHTGREEN, BLACK);
    kprintf("Packed %d files into %s (%d bytes).\n", pak_count, words[0], pak_len);
    shell_set_color(0);
}

void cmd_pack(char *arg) { big_lock(); cmd_pack0(arg); big_unlock(); }

/* Упаковать один файл или папку (для Files): число файлов или -1 */
static int pak_create0(const char *archive, const char *path)
{
    pak_len = 8; pak_count = 0;
    memcpy(pak, "RPAK", 4);
    char name[NAME_LEN];
    const char *b = base_name(path);
    int l = strlen(b);
    if (l >= NAME_LEN) l = NAME_LEN - 1;
    memcpy(name, b, l); name[l] = 0;
    if (!add(path, name, 0, 0)) return -1;
    memcpy(pak + 4, &pak_count, 4);
    if (!fs_write_file(archive, pak, pak_len)) { pak_err = fs_error(); return -1; }
    return pak_count;
}

/* Создать папки на пути к файлу: "out/docs/a.txt" -> out, out/docs */
static void make_dirs(const char *path)
{
    char p[FS_PATH_MAX + 170];
    ksprintf(p, "%s", path);
    int l = strlen(p);
    for (int i = 1; i < l; i++) {
        if (p[i] != '/') continue;
        p[i] = 0;
        u32 sz;
        if (!fs_stat(p, &sz)) fs_mkdir(p);
        p[i] = '/';
    }
}

/* Извлечь архив в папку dest. Число файлов или -1 (ошибка в pak_err) */
static int pak_extract0(const char *archive, const char *dest, int list_only, int verbose)
{
    int len = fs_read_file(archive, pak, FILE_MAX);
    if (len < 8 || memcmp(pak, "RPAK", 4) != 0) { pak_err = len < 0 ? "can not read the archive" : "this is not a .pak archive"; return -1; }
    u32 count;
    memcpy(&count, pak + 4, 4);
    u32 sz;
    if (!list_only && !fs_stat(dest, &sz) && !fs_mkdir(dest)) { pak_err = fs_error(); return -1; }
    int pos = 8, done = 0;
    for (u32 i = 0; i < count; i++) {
        struct pak_head h;
        if (pos + (int)sizeof(h) > len) break;
        memcpy(&h, pak + pos, sizeof(h));
        pos += sizeof(h);
        h.name[NAME_LEN - 1] = 0;
        if (h.size > (u32)(len - pos)) { pak_err = "the archive is broken"; return -1; }
        int bad = h.name[0] == '/' || !h.name[0];          /* не даём выйти из папки ("../") */
        for (int k = 0; h.name[k]; k++) if (h.name[k] == '.' && h.name[k + 1] == '.') bad = 1;
        if (bad) { pos += h.size; continue; }
        if (list_only) kprintf("  %s  (%u bytes)\n", h.name, h.size);
        else {
            char out[FS_PATH_MAX + NAME_LEN];
            ksprintf(out, "%s/%s", strcmp(dest, "/") ? dest : "", h.name);
            make_dirs(out);
            if (!fs_write_file(out, pak + pos, h.size)) { pak_err = fs_error(); return -1; }
            if (verbose) kprintf("  extracted %s\n", out);
        }
        pos += h.size;
        done++;
    }
    return done;
}

/* (4.5) буферы архива — общие с копированием файлов (trash.c): по очереди */
int pak_create(const char *archive, const char *path) { big_lock(); int r = pak_create0(archive, path); big_unlock(); return r; }
int pak_extract(const char *archive, const char *dest, int list_only, int verbose) { big_lock(); int r = pak_extract0(archive, dest, list_only, verbose); big_unlock(); return r; }

/* Папка по умолчанию: "docs.pak" -> "docs" (рядом с архивом) */
void pak_default_dest(const char *archive, char *dest)    /* dest — FS_PATH_MAX */
{
    int l = strlen(archive);
    if (l > FS_PATH_MAX - 8) l = FS_PATH_MAX - 8;           /* (4.5) длинный путь не влезал в dest */
    memcpy(dest, archive, l); dest[l] = 0;
    if (l > 4 && strcmp(dest + l - 4, ".pak") == 0) dest[l - 4] = 0;
    else { memcpy(dest + l, "_files", 7); }
}

void cmd_unpack(char *arg)
{
    int list = 0;
    if (arg[0] == '-' && arg[1] == 'l' && arg[2] == ' ') { list = 1; arg += 3; while (*arg == ' ') arg++; }
    char *dest = arg;
    while (*dest && *dest != ' ') dest++;
    if (*dest) *dest++ = 0;
    while (*dest == ' ') dest++;
    if (!arg[0]) { kprintf("Usage: unpack NAME.pak [FOLDER]    unpack -l NAME.pak - only list\n"); return; }
    char def[FS_PATH_MAX];
    if (!dest[0]) { pak_default_dest(arg, def); dest = def; }
    if (list) kprintf("Inside %s:\n", arg);
    int n = pak_extract(arg, dest, list, 1);
    if (n < 0) { set_color(LIGHTRED, BLACK); kprintf("unpack: %s.\n", pak_err); shell_set_color(0); return; }
    set_color(LIGHTGREEN, BLACK);
    if (list) kprintf("%d files.\n", n);
    else kprintf("Extracted %d files into %s\n", n, dest);
    shell_set_color(0);
}

const char *pak_error(void) { return pak_err; }

/* ============================================================
   (4.4) Архивы .zip — как у всех: Windows, macOS, Linux, телефоны.
     zip ИМЯ.zip ФАЙЛ_ИЛИ_ПАПКА...   собрать (сжатие deflate, как в PNG)
     unzip ИМЯ.zip [ПАПКА]           извлечь;  unzip -l ИМЯ.zip — список
   В Files: щелчок по .zip — извлечь рядом; правая кнопка — «Упаковать в .zip».
   Память — та же, что у окна Видео (80..88 МБ): видео на это время
   останавливается. Один файл в архиве — до 3 МБ, весь архив — до 4 МБ
   (при сборке; извлекать можно архивы любой величины).
   ============================================================ */
#define ZA     ((u8 *)0x5000000)                /* список файлов архива (при сборке — весь архив) */
#define ZA_MAX 0x400000
#define ZC     ((u8 *)0x5100000)                /* сжатые данные одного файла (при извлечении) */
#define ZC_MAX 0x300000
#define ZF     ((u8 *)0x5400000)                /* один файл целиком */
#define ZF_MAX 0x300000
struct zent { u32 crc, csz, usz, off; u16 meth, nl; char name[112]; };
#define ZENT   ((struct zent *)0x5700000)       /* 32 КБ: 240 записей */
#define ZENT_MAX 240
u32 zip_crc32(const u8 *p, int n);
int box_inflate(const u8 *in, int n, u8 *out, int max);   /* (4.7) распаковка — вне ядра (box.c) */
int deflate_to(const u8 *in, int n, u8 *out, int max);
void video_release(void);
static int zn, zlen, zskip;
int zip_skipped(void) { return zskip; }

static u32 r16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 r32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static void w16(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; }
static void w32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
int web_bg_busy(void);
static int zip_mem(void)
{
    if (!himem_ok()) { pak_err = "zip needs 96 MB of memory"; return 0; }
    if (web_bg_busy()) { pak_err = "wait: a download is running"; return 0; }
    video_release();
    return 1;
}

int zip_extract(const char *archive, const char *dest, int list_only, int verbose)
{
    zskip = 0;
    if (!zip_mem()) return -1;
    u32 fsz;
    if (fs_stat(archive, &fsz) != 1 || fsz < 22) { pak_err = "can not read the archive"; return -1; }
    u32 tl = fsz < 0x10016 ? fsz : 0x10016;              /* конец файла: там оглавление (EOCD) */
    if (fs_read_at(archive, fsz - tl, ZA, tl) != (int)tl) { pak_err = "can not read the archive"; return -1; }
    int e = -1;
    for (int i = tl - 22; i >= 0; i--) if (r32(ZA + i) == 0x06054b50) { e = i; break; }
    if (e < 0) { pak_err = "this is not a .zip archive"; return -1; }
    u32 cnt = r16(ZA + e + 10), cds = r32(ZA + e + 12), cdo = r32(ZA + e + 16);
    if (cds > 0x100000 || cdo > fsz || cds > fsz - cdo || fs_read_at(archive, cdo, ZA, cds) != (int)cds) { pak_err = "the archive is broken"; return -1; }
    u32 sz;
    if (!list_only && !fs_stat(dest, &sz) && !fs_mkdir(dest)) { pak_err = fs_error(); return -1; }
    u32 p = 0;
    int done = 0;
    for (u32 i = 0; i < cnt && p + 46 <= cds; i++) {
        const u8 *c = ZA + p;
        if (r32(c) != 0x02014b50) break;
        u32 fl = r16(c + 8), meth = r16(c + 10), crc = r32(c + 16), csz = r32(c + 20), usz = r32(c + 24);
        u32 nl = r16(c + 28), loff = r32(c + 42);
        char raw[160], name[160];
        int n = nl < 159 ? nl : 159;
        memcpy(raw, c + 46, n); raw[n] = 0;
        p += 46 + nl + r16(c + 30) + r16(c + 32);
        if (fl & 0x800) utf8_to_codes(raw, name, sizeof name);       /* имя в UTF-8 -> наши буквы */
        else memcpy(name, raw, n + 1);
        for (int k = 0; name[k]; k++) if (name[k] == '\\') name[k] = '/';
        int bad = name[0] == '/' || !name[0];                          /* не даём выйти из папки ("../") */
        for (int k = 0; name[k]; k++) if (name[k] == '.' && name[k + 1] == '.') bad = 1;
        if (bad) continue;
        int l = strlen(name), dir = name[l - 1] == '/';
        if (list_only) { if (!dir) kprintf("  %s  (%u bytes)\n", name, usz); done += !dir; continue; }
        char out[FS_PATH_MAX + 160];
        ksprintf(out, "%s/%s", strcmp(dest, "/") ? dest : "", name);
        make_dirs(out);
        if (dir) { out[strlen(out) - 1] = 0; if (!fs_stat(out, &sz)) fs_mkdir(out); continue; }
        if ((fl & 1) || (meth != 0 && meth != 8) || usz > ZF_MAX || csz > ZC_MAX) { zskip++; if (verbose) kprintf("  skipped %s (%s)\n", name, fl & 1 ? "password" : usz > ZF_MAX ? "bigger than 3 MB" : "unknown packing"); continue; }
        u8 lh[30];
        if (fs_read_at(archive, loff, lh, 30) != 30 || r32(lh) != 0x04034b50) { pak_err = "the archive is broken"; return -1; }
        u32 at = loff + 30 + r16(lh + 26) + r16(lh + 28);
        if (meth == 0) { if (usz && fs_read_at(archive, at, ZF, usz) != (int)usz) { pak_err = "the archive is broken"; return -1; } }
        else {
            if (csz && fs_read_at(archive, at, ZC, csz) != (int)csz) { pak_err = "the archive is broken"; return -1; }
            if (usz && box_inflate(ZC, csz, ZF, usz) != (int)usz) { pak_err = "the archive is broken"; return -1; }
        }
        if (zip_crc32(ZF, usz) != crc) { pak_err = "the archive is broken (CRC)"; return -1; }
        if (!fs_write_file(out, ZF, usz)) { pak_err = fs_error(); return -1; }
        if (verbose) kprintf("  extracted %s\n", out);
        done++;
    }
    return done;
}

static int zadd(const char *path, const char *inner, int depth)
{
    u32 size;
    int type = fs_stat(path, &size);
    if (type == 0) { pak_err = "not found"; return 0; }
    if (type == 2) {
        if (depth > 5) { pak_err = "folders are too deep"; return 0; }
        struct fs_item *items = (struct fs_item *)(0x5710000 + depth * 0x8000);   /* (4.5) на каждый уровень — 500 имён в памяти архива: на стеке вложенные папки не помещались */
        int n = fs_list(path, items, 500);
        for (int i = 0; i < n; i++) {
            char p[FS_PATH_MAX + 60], in[FS_PATH_MAX + 60];
            ksprintf(p, "%s/%s", strcmp(path, "/") ? path : "", items[i].name);
            ksprintf(in, "%s%s%s", inner, inner[0] ? "/" : "", items[i].name);
            if (!zadd(p, in, depth + 1)) return 0;
        }
        return 1;
    }
    if (size > ZF_MAX) { zskip++; return 1; }
    if (zn >= ZENT_MAX) { pak_err = "too many files (240 at most)"; return 0; }
    struct zent *e = &ZENT[zn];
    runix_to_utf8(inner, e->name, sizeof e->name);
    e->nl = strlen(e->name);
    if (e->nl > sizeof e->name - 3) { pak_err = "a name is too long"; return 0; }   /* (4.5) обрезанные имена стали бы одинаковыми */
    int len = fs_read_file(path, ZF, ZF_MAX);
    if (len < 0) { pak_err = "can not read a file"; return 0; }
    u8 *h = ZA + zlen, *dp = h + 30 + e->nl;
    int room = ZA_MAX - 0x10000 - (zlen + 30 + e->nl);    /* 64 КБ — оглавлению */
    if (room < 0) { pak_err = "the archive would be bigger than 4 MB"; return 0; }
    int c = len > 64 ? deflate_to(ZF, len, dp, room) : -1;
    e->meth = 8;
    if (c < 0 || c >= len) {                             /* не сжалось (JPEG, MP3...) — как есть */
        if (len > room) { pak_err = "the archive would be bigger than 4 MB"; return 0; }
        memcpy(dp, ZF, len); c = len; e->meth = 0;
    }
    e->crc = zip_crc32(ZF, len); e->usz = len; e->csz = c; e->off = zlen;
    memset(h, 0, 30);
    w32(h, 0x04034b50); w16(h + 4, 20); w16(h + 6, 0x800); w16(h + 8, e->meth);
    w16(h + 12, 0x5A21);                                  /* дата: 1.1.2025 */
    w32(h + 14, e->crc); w32(h + 18, c); w32(h + 22, len); w16(h + 26, e->nl);
    memcpy(h + 30, e->name, e->nl);
    zlen += 30 + e->nl + c;
    zn++;
    return 1;
}

int zip_create(const char *archive, const char **paths, int np)
{
    zskip = 0;
    if (!zip_mem()) return -1;
    zn = zlen = 0;
    for (int i = 0; i < np; i++) {
        const char *b = base_name(paths[i]);
        char name[FS_PATH_MAX];
        int l = strlen(b);
        if (l && b[l - 1] == '/') l--;
        if (l >= (int)sizeof name) { pak_err = "a name is too long"; return -1; }
        memcpy(name, b, l); name[l] = 0;
        if (!strcmp(paths[i], "/")) name[0] = 0;
        if (!zadd(paths[i], name, 0)) return -1;
    }
    u32 cdo = zlen;
    for (int i = 0; i < zn; i++) {                         /* оглавление */
        struct zent *e = &ZENT[i];
        u8 *c = ZA + zlen;
        memset(c, 0, 46);
        w32(c, 0x02014b50); w16(c + 4, 20); w16(c + 6, 20); w16(c + 8, 0x800); w16(c + 10, e->meth);
        w16(c + 14, 0x5A21); w32(c + 16, e->crc); w32(c + 20, e->csz); w32(c + 24, e->usz);
        w16(c + 28, e->nl); w32(c + 42, e->off);
        memcpy(c + 46, e->name, e->nl);
        zlen += 46 + e->nl;
    }
    u8 *q = ZA + zlen;
    memset(q, 0, 22);
    w32(q, 0x06054b50); w16(q + 8, zn); w16(q + 10, zn); w32(q + 12, zlen - cdo); w32(q + 16, cdo);
    zlen += 22;
    if (!fs_write_file(archive, ZA, zlen)) { pak_err = fs_error(); return -1; }
    return zn;
}

static void zip_words(char *arg, char **w, int *n, int max)
{
    *n = 0;
    for (char *p = arg; *p && *n < max; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        w[(*n)++] = p;
        while (*p && *p != ' ') p++;
    }
}
void cmd_zip(char *arg)
{
    char *w[12]; int n;
    zip_words(arg, w, &n, 12);
    if (n < 2) { kprintf("Usage: zip NAME.zip FILE_OR_FOLDER...\n   example: zip photos.zip /docs/pictures\n"); return; }
    int r = zip_create(w[0], (const char **)(w + 1), n - 1);
    if (r < 0) { set_color(LIGHTRED, BLACK); kprintf("zip: %s.\n", pak_err); shell_set_color(0); return; }
    set_color(LIGHTGREEN, BLACK);
    kprintf("Packed %d files into %s (%d bytes).\n", r, w[0], zlen);
    shell_set_color(0);
    if (zskip) kprintf("%d files were bigger than 3 MB - not packed.\n", zskip);
}
void zip_default_dest(const char *archive, char *dest)    /* dest — FS_PATH_MAX */
{
    int l = strlen(archive);
    if (l > FS_PATH_MAX - 8) l = FS_PATH_MAX - 8;
    memcpy(dest, archive, l); dest[l] = 0;
    if (l > 4 && !strcmp(dest + l - 4, ".zip")) dest[l - 4] = 0;
    else memcpy(dest + l, "_files", 7);
}
void cmd_unzip(char *arg)
{
    char *w[3]; int n, list = 0;
    zip_words(arg, w, &n, 3);
    if (n && !strcmp(w[0], "-l")) { list = 1; for (int i = 1; i < n; i++) w[i - 1] = w[i]; n--; }
    if (!n) { kprintf("Usage: unzip NAME.zip [FOLDER]    unzip -l NAME.zip - only list\n"); return; }
    char def[FS_PATH_MAX];
    const char *dest = n > 1 ? w[1] : (zip_default_dest(w[0], def), def);
    if (list) kprintf("Inside %s:\n", w[0]);
    int r = zip_extract(w[0], dest, list, 1);
    if (r < 0) { set_color(LIGHTRED, BLACK); kprintf("unzip: %s.\n", pak_err); shell_set_color(0); return; }
    set_color(LIGHTGREEN, BLACK);
    if (list) kprintf("%d files.\n", r);
    else kprintf("Extracted %d files into %s\n", r, dest);
    shell_set_color(0);
    if (zskip) kprintf("%d files skipped.\n", zskip);
}
int zip_create1(const char *archive, const char *path) { return zip_create(archive, &path, 1); }
