/* ============================================================
   trash.c — корзина и копирование файлов.

   rm ИМЯ не стирает файл, а переносит в корзину — папку
   /trash/ИМЯ_ПОЛЬЗОВАТЕЛЯ. Перенос — это быстро: меняется только
   запись в папке, сами данные остаются на месте (fs_rename).
   Где файл лежал раньше, записано в файле .index:
       имя_в_корзине|откуда
   Команды:
     trash                 что лежит в корзине
     trash restore ИМЯ     вернуть на место
     trash empty           очистить (вот тут стирается навсегда)
     rm -f ИМЯ             стереть сразу, мимо корзины
     cp ОТКУДА КУДА        скопировать файл
   ============================================================ */
#include "runix.h"

static char index_text[4096];
static u8 *copy_buf = (u8 *)BIG(1);     /* (4.5) было BIG(10) — там же веб-сервер готовит ответы: в копию мог попасть чужой кусок */
static volatile int bl_own = -1;
void big_lock(void)
{
    for (;;) {
        irq_off();
        int o = bl_own, me = task_current();
        if (o < 0 || o == me || !task_alive(o)) { bl_own = me; irq_on(); return; }   /* хозяина могли убить */
        irq_on();
        sleep_ms(10);
    }
}
void big_unlock(void) { bl_own = -1; }

/* Папка корзины текущего пользователя (создаём, если её нет) */
static void trash_dir(char *out)
{
    const char *n = user_name();
    ksprintf(out, "/trash/%s", n[0] ? n : "admin");
    u32 sz;
    if (fs_stat(out, &sz) == 2) return;
    fs_set_user(user_uid(), 1);                     /* /trash — системная: создаём как администратор */
    if (!fs_stat("/trash", &sz)) fs_mkdir("/trash");
    if (fs_mkdir(out)) fs_set_owner(out, user_uid());
    fs_set_user(user_uid(), user_is_admin());
}

/* Где корзина текущего пользователя (для значка на столе) */
void trash_path(char *out) { trash_dir(out); }

/* Полный путь: "a.txt" в папке /docs -> "/docs/a.txt" */
static void full_path(const char *path, char *out)
{
    if (path[0] == '/') ksprintf(out, "%s", path);
    else ksprintf(out, "%s/%s", strcmp(fs_cwd(), "/") ? fs_cwd() : "", path);
}

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++) if (*p == '/' && p[1]) b = p + 1;
    return b;
}

static int load_index(const char *dir)
{
    char p[FS_PATH_MAX];
    ksprintf(p, "%s/.index", dir);
    int n = fs_read_file(p, index_text, sizeof(index_text) - 1);
    if (n < 0) n = 0;
    index_text[n] = 0;
    return n;
}

volatile int trash_version;                         /* меняется при каждом изменении корзины (значок на столе) */

/* Сколько всего лежит в корзине (кроме списка .index) */
int trash_count(void)
{
    char d[FS_PATH_MAX];
    trash_dir(d);
    struct fs_item it[16];
    int n = fs_list(d, it, 16), c = 0;
    for (int i = 0; i < n; i++) if (it[i].name[0] != '.') c++;
    return c;
}

static int save_index(const char *dir, int n)
{
    trash_version++;
    char p[FS_PATH_MAX];
    ksprintf(p, "%s/.index", dir);
    return fs_write_file(p, index_text, n);
}

/* В корзину. 1 — перенесли, 2 — стёрли насовсем (файл уже был в корзине), 0 — ошибка */
int trash_put(const char *path)
{
    char full[FS_PATH_MAX * 2], dir[FS_PATH_MAX], target[FS_PATH_MAX * 2], name[48];
    u32 sz;
    full_path(path, full);
    if (!fs_stat(full, &sz)) { fs_remove(full); return 0; }         /* нет такого: пусть fs скажет ошибку */
    if (memcmp(full, "/trash", 6) == 0) return fs_remove(full) ? 2 : 0;
    if (fs_owner(full) != user_uid() && !user_is_admin()) { fs_remove(full); return 0; }   /* чужое — отказ от fs */
    trash_dir(dir);
    const char *b = base_name(full);
    int bl = strlen(b);
    if (bl > 44) bl = 44;
    memcpy(name, b, bl); name[bl] = 0;
    for (int k = 0; k < 10; k++) {                  /* имя занято — добавим цифру */
        if (k) { name[bl] = '.'; name[bl + 1] = '0' + k; name[bl + 2] = 0; }
        ksprintf(target, "%s/%s", dir, name);
        if (!fs_stat(target, &sz)) break;
        if (k == 9) return 0;
    }
    if (!fs_rename(full, target)) return 0;
    int n = load_index(dir);
    if (n + (int)strlen(name) + (int)strlen(full) + 3 < (int)sizeof(index_text)) {
        ksprintf(index_text + n, "%s|%s|%u\n", name, full, clock_utc_now() / 86400);   /* (4.3) день — через 30 стираем */
        save_index(dir, n + strlen(index_text + n));
    }
    return 1;
}

/* Стереть папку со всем содержимым. (4.7) Список — по 4 имени: было по 32 на каждый уровень,
   и у глубокой папки (Chrome — 7 уровней) кончался стек задачи */
static int remove_tree(const char *path, int depth)
{
    u32 sz;
    if (fs_stat(path, &sz) == 2 && depth < 10) {
        struct fs_item items[4];
        int n;
        while ((n = fs_list(path, items, 4)) > 0)
            for (int i = 0; i < n; i++) {
                char p[FS_PATH_MAX * 2];
                ksprintf(p, "%s/%s", path, items[i].name);
                if (!remove_tree(p, depth + 1)) return 0;
            }
    }
    return fs_remove(path);
}

int fs_rm_tree(const char *path) { return remove_tree(path, 0); }

/* Очистить корзину текущего пользователя насовсем. Сколько стёрто, или -1 */
/* (4.3) вещи старше 30 дней — стереть насовсем (как в Windows/macOS). Вызывается при входе и из trash */
int trash_autoclean(void)
{
    char dir[FS_PATH_MAX], p[FS_PATH_MAX * 2];
    trash_dir(dir);
    int n = load_index(dir), gone = 0;
    u32 today = clock_utc_now() / 86400;
    if (today < 19000) return 0;                        /* часы не выставлены — не трогаем */
    for (char *line = index_text; *line; ) {
        char *end = line; while (*end && *end != '\n') end++;
        char *b1 = line; while (b1 < end && *b1 != '|') b1++;
        char *b2 = b1 < end ? b1 + 1 : end; while (b2 < end && *b2 != '|') b2++;
        u32 day = 0; int has = b2 < end;
        for (char *q = b2 + 1; has && q < end && *q >= '0' && *q <= '9'; q++) day = day * 10 + *q - '0';
        if (has && day && today > day + 30 && b1 - line < 48) {
            char name[48]; memcpy(name, line, b1 - line); name[b1 - line] = 0;
            ksprintf(p, "%s/%s", dir, name);
            remove_tree(p, 0); gone++;
            int rest = n - (end + (*end == '\n') - index_text);
            memmove(line, end + (*end == '\n'), rest + 1);
            n = strlen(index_text);
            continue;
        }
        line = *end ? end + 1 : end;
    }
    if (gone) save_index(dir, strlen(index_text));
    return gone;
}

int trash_empty_all(void)
{
    trash_version++;
    char dir[FS_PATH_MAX], p[FS_PATH_MAX * 2];
    struct fs_item items[32];
    int count = 0, k;
    trash_dir(dir);
    while ((k = fs_list(dir, items, 32)) > 0) {
        for (int i = 0; i < k; i++) {
            ksprintf(p, "%s/%s", dir, items[i].name);
            if (!remove_tree(p, 0)) return -1;
            if (strcmp(items[i].name, ".index") != 0) count++;
        }
    }
    return count;
}

/* Лежит ли path внутри корзины? (для окна Files) */
int in_trash(const char *path) { return memcmp(path, "/trash", 6) == 0 && (path[6] == 0 || path[6] == '/'); }

void cmd_trash(char *arg)
{
    char dir[FS_PATH_MAX], p[FS_PATH_MAX * 2];
    u32 sz;
    trash_dir(dir);
    int n = load_index(dir);
    if (strcmp(arg, "empty") == 0) {
        if (!shell_confirm("Delete everything in the trash forever?")) { kprintf("Cancelled. Nothing was deleted.\n"); return; }
        int count = trash_empty_all();
        if (count < 0) { shell_set_color(LIGHTRED); kprintf("trash: %s.\n", fs_error()); shell_set_color(0); return; }
        kprintf("The trash is empty now (%d items deleted forever).\n", count);
        return;
    }
    if (memcmp(arg, "restore ", 8) == 0) {
        const char *want = arg + 8;
        while (*want == ' ') want++;
        for (char *line = index_text; *line; ) {
            char *end = line;
            while (*end && *end != '\n') end++;
            char *bar = line;
            while (bar < end && *bar != '|') bar++;
            int nl = bar - line;
            if (bar < end && (int)strlen(want) == nl && memcmp(line, want, nl) == 0) {
                char orig[FS_PATH_MAX * 2];
                char *bar2 = bar + 1; while (bar2 < end && *bar2 != '|') bar2++;   /* (4.3) дальше — день */
                int ol = bar2 - bar - 1;
                memcpy(orig, bar + 1, ol); orig[ol] = 0;
                ksprintf(p, "%s/%s", dir, want);
                if (!fs_stat(p, &sz)) break;                   /* в списке есть, а файла нет */
                if (!fs_rename(p, orig)) { shell_set_color(LIGHTRED); kprintf("trash: can not restore: %s.\n", fs_error()); shell_set_color(0); return; }
                int rest = n - (end + (*end == '\n') - index_text);
                memmove(line, end + (*end == '\n'), rest + 1);
                save_index(dir, strlen(index_text));
                kprintf("Restored %s\n", orig);
                return;
            }
            line = *end ? end + 1 : end;
        }
        kprintf("No \"%s\" in the trash. Type: trash\n", want);
        return;
    }
    if (arg[0]) { kprintf("Usage: trash | trash restore NAME | trash empty\n"); return; }
    { int gone = trash_autoclean(); if (gone > 0) { kprintf("%d old items (over 30 days) were deleted forever.\n", gone); n = load_index(dir); } }
    int shown = 0;
    for (char *line = index_text; *line; ) {
        char *end = line;
        while (*end && *end != '\n') end++;
        char *bar = line;
        while (bar < end && *bar != '|') bar++;
        if (bar < end) {
            char name[40];
            int nl = bar - line;
            if (nl < 40) {
                memcpy(name, line, nl); name[nl] = 0;
                ksprintf(p, "%s/%s", dir, name);
                if (fs_stat(p, &sz)) {
                    if (!shown++) kprintf("In the trash (trash restore NAME brings it back):\n");
                    kprintf("  %s", name);
                    for (int k = nl; k < 24; k++) putch(' ');
                    char *bar2 = bar + 1; while (bar2 < end && *bar2 != '|') bar2++;
                    char save = *bar2; *bar2 = 0;
                    kprintf("from %s", bar + 1);
                    *bar2 = save;
                    if (bar2 < end) { u32 day = 0; for (char *q = bar2 + 1; q < end && *q >= '0' && *q <= '9'; q++) day = day * 10 + *q - '0';
                        u32 today = clock_utc_now() / 86400; int left = 30 - (int)(today - day); kprintf("  (%d d. left)", left < 0 ? 0 : left); }
                    kprintf("\n");
                }
            }
        }
        line = *end ? end + 1 : end;
    }
    if (!shown) kprintf("The trash is empty.\n");
    else kprintf("%d items. trash empty - delete them forever.\n", shown);
}

/* Скопировать файл. 1 — получилось (ошибка — в fs_error) */
int file_copy(const char *from, const char *to)
{
    u32 sz;
    char target[FS_PATH_MAX * 2];
    if (fs_stat(from, &sz) != 1) return 0;
    if (fs_stat(to, &sz) == 2) ksprintf(target, "%s/%s", strcmp(to, "/") ? to : "", base_name(from));   /* в папку */
    else ksprintf(target, "%s", to);
    big_lock();
    int n = fs_read_file(from, copy_buf, FILE_MAX), ok = n >= 0 && fs_write_file(target, copy_buf, n);
    big_unlock();
    if (!ok) return 0;
    if (fs_web_marked(from)) fs_web_mark(target);      /* (4.3) морской ёж переходит на копию */
    return 1;
}

void cmd_cp(char *arg)
{
    char *to = arg;
    while (*to && *to != ' ') to++;
    if (*to) *to++ = 0;
    while (*to == ' ') to++;
    if (!arg[0] || !to[0]) { kprintf("Usage: cp FROM TO   (TO can be a folder)\n"); return; }
    u32 sz;
    int t = fs_stat(arg, &sz);
    if (t == 2) { kprintf("cp: folders can not be copied yet (use pack).\n"); return; }
    if (t == 0) { shell_set_color(LIGHTRED); kprintf("cp: %s: not found.\n", arg); shell_set_color(0); return; }
    if (!admin_confirm(to)) return;
    if (file_copy(arg, to)) kprintf("Copied %s to %s (%u bytes).\n", arg, to, sz);
    else { shell_set_color(LIGHTRED); kprintf("cp: %s.\n", fs_error()); shell_set_color(0); }
}
