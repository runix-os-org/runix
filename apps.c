/* ============================================================
   apps.c — приложения RuniDesk: калькулятор, файлы, календарь,
   настройки, сведения о системе.

   У каждого приложения есть функции: draw (нарисовать
   содержимое окна в прямоугольнике x, y, w, h), click (щелчок;
   координаты — от левого верхнего угла содержимого), key...
   ============================================================ */
#include "runix.h"

/* Кнопка: прямоугольник и надпись по центру */
static void button(int x, int y, int w, int h, const char *s, u8 bg)
{
    gfx_button(x, y, w, h, s, bg);
}

static int inside(int px, int py, int x, int y, int w, int h)
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

/* ============================================================
   Файлы: содержимое текущей папки.
     один щелчок   — выделить файл или папку
     два щелчка    — открыть: папка — войти, .pic — в Paint,
                     .pak — извлечь, программа из /bin — в окне,
                     остальное — в редакторе
     Ctrl+C / Ctrl+V — скопировать файл и вставить в эту папку
     Delete        — в корзину
     PgUp / PgDn   — листать, если файлов много
   ============================================================ */
static struct fs_item items[64];
static int nitems;
static int sel = -1, scroll, vis_rows = 11;
static u32 last_click;
static char files_status[48];          /* строка внизу окна: что получилось */

static void files_scan(void)
{
    nitems = fs_ready() ? fs_list(".", items, 64) : -1;
    if (sel >= nitems) sel = -1;
    if (scroll >= nitems) scroll = 0;
}

static int has_up(void) { return strcmp(fs_cwd(), "/") != 0; }

static void item_path(int i, char *path)
{
    ksprintf(path, "%s/%s", has_up() ? fs_cwd() : "", items[i].name);
}

/* Какой файл под точкой (x, y окна Files). 1 — есть: path, is_dir */
int files_path_at(int x, int y, char *path, int *is_dir)
{
    (void)x;
    files_scan();
    int row = y >= 16 ? (y - 16) / 10 - (has_up() ? 1 : 0) : -1;
    if (row < 0 || row >= vis_rows || scroll + row >= nitems) return 0;
    item_path(scroll + row, path);
    *is_dir = items[scroll + row].is_dir;
    return 1;
}

void files_draw(int x, int y, int w, int h)
{
    files_scan();
    gfx_text(x + 6, y + 3, fs_cwd(), BLUE);
    if (nitems < 0) { gfx_text(x + 6, y + 16, "Disk is not available", RED); return; }
    if (files_status[0]) gfx_text(x + 6, y + h - 10, files_status, GREEN);
    else gfx_text(x + 6, y + h - 10, "2 clicks:open ^C ^V Del", DARKGRAY);
    vis_rows = (h - 28) / 10 - (has_up() ? 1 : 0);
    int row = 0;
    if (has_up()) gfx_text(x + 6, y + 16 + row++ * 10, "[..] up", DARKGRAY);
    for (int i = scroll; i < nitems && i < scroll + vis_rows; i++, row++) {
        char size[12];
        int ry = y + 16 + row * 10;
        if (i == sel) gfx_rect(x + 2, ry - 1, w - 4, 10, LIGHTCYAN);    /* выделение */
        if (items[i].owner & FS_WEB_BIT) desk_urchin_icon(x + 3, ry, 11, 8);   /* (4.3) скачан с http-сайта — морской ёж */
        else desk_file_icon(items[i].name, items[i].is_dir, x + 3, ry, 11, 8);   /* значок по типу файла */
        char nm[24];                                /* имя — не залезать на столбик размера */
        int fit = (w - (items[i].is_dir ? 20 : 70)) / 8;
        ksprintf(nm, "%s", items[i].name);
        if (fit > 0 && fit < 23 && (int)strlen(nm) > fit) { nm[fit - 1] = '~'; nm[fit] = 0; }
        if (items[i].is_dir) {
            gfx_text(x + 16, ry, nm, BLUE);
        } else {
            ksprintf(size, "%u", items[i].size);
            gfx_text(x + 16, ry, nm, BLACK);
            gfx_text(x + w - 46, ry, size, DARKGRAY);
        }
    }
    if (nitems > scroll + vis_rows) gfx_text(x + w - 62, y + 3, "PgDn..", DARKGRAY);
    if (in_trash(fs_cwd())) {                           /* в корзине — кнопка "Empty" */
        gfx_button(x + w - 50, y + h - 12, 46, 11, "Empty", RED);
    }
}

static void files_open_item(int i)
{
    char path[FS_PATH_MAX + 24];
    item_path(i, path);
    if (items[i].is_dir) { fs_chdir(items[i].name); sel = -1; scroll = 0; return; }
    if ((items[i].owner & FS_WEB_BIT) && !desk_ask("Warning", "This file came from an unsafe http site. Open it?", "OK", "Cancel", 1)) return;   /* (4.3) морской ёж */
    int l = strlen(items[i].name);
    if (l > 4 && (strcmp(items[i].name + l - 4, ".pic") == 0 || strcmp(items[i].name + l - 4, ".bmp") == 0 ||
                  strcmp(items[i].name + l - 4, ".png") == 0 || strcmp(items[i].name + l - 4, ".jpg") == 0 ||
                  strcmp(items[i].name + l - 4, ".gif") == 0 || strcmp(items[i].name + l - 4, ".avi") == 0 ||
                  strcmp(items[i].name + l - 4, ".mp4") == 0 || strcmp(items[i].name + l - 4, ".m4v") == 0 ||
                  strcmp(items[i].name + l - 4, ".mov") == 0 || (l > 5 && strcmp(items[i].name + l - 5, ".m3u8") == 0) ||
                  (l > 5 && strcmp(items[i].name + l - 5, ".jpeg") == 0))) {
        viewer_open(path);                          /* картинка — в окно Viewer */
        return;
    }
    if ((l > 6 && strcmp(items[i].name + l - 6, ".sheet") == 0) || (l > 5 && strcmp(items[i].name + l - 5, ".xlsx") == 0) ||
        (l > 4 && strcmp(items[i].name + l - 4, ".csv") == 0)) { sheet_open(path); return; }
    if ((l > 7 && strcmp(items[i].name + l - 7, ".slides") == 0) || (l > 3 && strcmp(items[i].name + l - 3, ".js") == 0) ||
        (l > 3 && strcmp(items[i].name + l - 3, ".sh") == 0)) { apps2_open_file(path); return; }   /* (4.1) Слайды, Код */   /* таблица (Excel, Numbers, CSV — с 3.0) */
    if ((l > 5 && strcmp(items[i].name + l - 5, ".html") == 0) || (l > 4 && strcmp(items[i].name + l - 4, ".htm") == 0)) {   /* страница — в браузер */
        char u[FS_PATH_MAX + 40];
        ksprintf(u, "file://%s", path);
        web_set_url(u);
        desk_open(APP_BROWSER);
        return;
    }
    if (l > 4 && strcmp(items[i].name + l - 4, ".pdf") == 0) { pdf_open(path); return; }       /* PDF — текстом в Reader */
    if (l > 4 && (strcmp(items[i].name + l - 4, ".wav") == 0 || strcmp(items[i].name + l - 4, ".mp3") == 0 || strcmp(items[i].name + l - 4, ".m4a") == 0 || strcmp(items[i].name + l - 4, ".m4b") == 0 || strcmp(items[i].name + l - 4, ".aac") == 0)) {     /* звук WAV / MP3 / M4A — в проигрыватель */
        if (wav_open(path)) wav_play();
        desk_open(APP_PLAYER);
        return;
    }
    if (l > 4 && strcmp(items[i].name + l - 4, ".mus") == 0) {     /* мелодия — в программу music */
        if (pwin_start("/bin/music", path) < 0) sound_fx(200, 150);
        return;
    }
    if (l > 4 && strcmp(items[i].name + l - 4, ".zip") == 0) {     /* (4.4) архив .zip — извлечь рядом */
        char dest[FS_PATH_MAX + 24];
        zip_default_dest(path, dest);
        ksprintf(files_status, "%s", T("Unpacking..."));
        desk_redraw(); desk_flush();
        int n = zip_extract(path, dest, 0, 0);
        if (n < 0) ksprintf(files_status, "Zip: %s", pak_error());
        else ksprintf(files_status, "%d %s", n, T("files unpacked into a folder"));
        files_scan();
        sound_fx(n < 0 ? 200 : 880, 60);
        return;
    }
    if (l > 4 && strcmp(items[i].name + l - 4, ".pak") == 0) {     /* архив — извлечь */
        char dest[FS_PATH_MAX + 24];
        pak_default_dest(path, dest);
        int n = pak_extract(path, dest, 0, 0);
        if (n < 0) ksprintf(files_status, "Extract: %s", pak_error());
        else ksprintf(files_status, "Extracted %d files", n);
        sound_fx(n < 0 ? 200 : 880, 60);
        return;
    }
    if (strcmp(fs_cwd(), "/bin") == 0 || (l > 4 && !strcmp(items[i].name + l - 4, ".rux"))) {   /* программа (и любой .rux) — запустить в окне */
        if (parental_blocked(items[i].name) || pwin_start(path, "") < 0) sound_fx(200, 150);
        return;
    }
    notepad_open(path);                 /* текст — в окно Блокнота (полноэкранный редактор: команда edit) */
}

void files_click(int x, int y)
{
    if (in_trash(fs_cwd()) && x >= 150 && y >= 148) {   /* кнопка Empty (правый нижний угол) */
        if (desk_confirm("Delete everything in the trash?")) {
            int n = trash_empty_all();
            if (n < 0) { ksprintf(files_status, "Can't: %s", fs_error()); files_status[30] = 0; }
            else ksprintf(files_status, "Trash emptied (%d)", n);
            sel = -1;
        }
        desk_redraw();
        return;
    }
    if (y < 14) return;
    int row = (y - 14) / 10;
    files_status[0] = 0;
    if (has_up()) {
        if (row == 0) { fs_chdir(".."); sel = -1; scroll = 0; desk_redraw(); return; }
        row--;
    }
    files_scan();
    int i = scroll + row;
    if (row >= vis_rows || i >= nitems) { sel = -1; desk_redraw(); return; }
    if (i == sel && timer_ticks() - last_click < TIMER_HZ * 6 / 10) {   /* второй щелчок подряд */
        last_click = 0;
        files_open_item(i);
    } else {
        sel = i;
        last_click = timer_ticks();
        u8 hd[260]; char path[FS_PATH_MAX + 2];        /* (4.5) .rux: что за программа — в строке внизу */
        ksprintf(path, "%s%s%s", fs_cwd(), fs_cwd()[1] ? "/" : "", items[i].name);
        if (rux_head(path, hd)) { hd[43] = hd[55] = hd[79] = 0; ksprintf_n(files_status, sizeof(files_status), "%s %s, %s, %d-bit", hd + 20, hd + 44, hd + 56, hd[6] & 2 ? 64 : 32); }
    }
    desk_redraw();
}

/* Открыть файл по имени (щелчок по значку на рабочем столе) */
void files_open_path(const char *dir, const char *name)
{
    if (!fs_chdir(dir)) return;
    files_scan();
    for (int i = 0; i < nitems; i++)
        if (strcmp(items[i].name, name) == 0) { files_open_item(i); return; }
}

int files_key(int k);

/* Правая кнопка в окне Files: меню. (x, y) — внутри окна, (sx, sy) — на экране */
void files_rclick(int x, int y, int sx, int sy)
{
    (void)x;
    int row = y >= 14 ? (y - 14) / 10 - (has_up() ? 1 : 0) : -1;
    files_scan();
    sel = (row >= 0 && row < vis_rows && scroll + row < nitems) ? scroll + row : -1;   /* выделить строку под указателем */
    static const char *menu[] = { "New folder", "New text file", "Copy", "Paste", "Rename", "Delete (to trash)", "Empty trash", "" };
    int is_pic = 0;
    if (sel >= 0) { int nl = strlen(items[sel].name); is_pic = nl > 4 && (strcmp(items[sel].name + nl - 4, ".pic") == 0 || strcmp(items[sel].name + nl - 4, ".bmp") == 0); }
    int nmenu = 6;
    menu[6] = in_trash(fs_cwd()) ? "Empty trash" : "Set as wallpaper";
    if (in_trash(fs_cwd()) || is_pic) nmenu = 7;
    int read_idx = -1, lnk_idx = -1;
    if (sel >= 0 && !items[sel].is_dir && !is_pic) { read_idx = nmenu; menu[nmenu++] = "Read text"; }
    static const char *menu2[12];
    for (int i = 0; i < nmenu; i++) menu2[i] = menu[i];
    if (sel >= 0) { lnk_idx = nmenu; menu2[nmenu++] = "Shortcut on desktop"; }
    int pack_idx = -1, unpack_idx = -1;                 /* архиватор */
    if (sel >= 0) {
        int nl = strlen(items[sel].name);
        if (!items[sel].is_dir && nl > 4 && (!strcmp(items[sel].name + nl - 4, ".pak") || !strcmp(items[sel].name + nl - 4, ".zip"))) { unpack_idx = nmenu; menu2[nmenu++] = "Unpack here"; }
        else { pack_idx = nmenu; menu2[nmenu++] = "Pack into .zip"; }   /* (4.4) zip — откроется на любом компьютере */
    }
    int r = desk_menu(menu2, nmenu, sx, sy);
    if (r >= 0 && (r == pack_idx || r == unpack_idx)) {
        char pth[FS_PATH_MAX + 24], ar[FS_PATH_MAX + 32];
        item_path(sel, pth);
        desk_flush();
        int nl = strlen(pth), zip = nl > 4 && !strcmp(pth + nl - 4, ".zip");
        if (r == pack_idx) {
            ksprintf(ar, "%s.zip", pth);
            int n = zip_create1(ar, pth);
            if (n < 0) ksprintf(files_status, "%s", pak_error());
            else ksprintf(files_status, "%s: %d %s", items[sel].name, n, T("files packed"));
        } else {
            if (zip) zip_default_dest(pth, ar); else pak_default_dest(pth, ar);
            int n = zip ? zip_extract(pth, ar, 0, 0) : pak_extract(pth, ar, 0, 0);
            if (n < 0) ksprintf(files_status, "%s", pak_error());
            else ksprintf(files_status, "%d %s", n, T("files unpacked into a folder"));
        }
        files_scan();
        desk_redraw();
        return;
    }
    if (r >= 0 && r == lnk_idx) {                       /* ярлык на столе */
        char pth[FS_PATH_MAX + 24], w[FS_PATH_MAX + 32];
        item_path(sel, pth);
        ksprintf(w, "file %s", pth);
        desk_make_shortcut(w, items[sel].name);
        return;
    }
    if (r >= 0 && r == read_idx) {                      /* открыть в Reader */
        char pth[FS_PATH_MAX + 24];
        item_path(sel, pth);
        reader_open(pth);
        return;
    }
    if (r == 6 && is_pic && !in_trash(fs_cwd())) {      /* картинка — на обои */
        char pth[FS_PATH_MAX + 24];
        item_path(sel, pth);
        desk_wallpaper_from(pth);
        return;
    }
    if (r == 6) {                                       /* очистить корзину */
        if (desk_confirm("Delete everything in the trash?")) {
            int n = trash_empty_all();
            if (n < 0) ksprintf(files_status, "Can't: %s", fs_error());
            else ksprintf(files_status, "Trash emptied (%d)", n);
            files_status[30] = 0;
            sel = -1;
        }
        desk_redraw();
        return;
    }
    char name[48], path[FS_PATH_MAX + 48];
    u32 sz;
    files_status[0] = 0;
    if (r == 0 || r == 1) {
        ksprintf(name, r == 0 ? "folder" : "note.txt");
        if (desk_prompt(r == 0 ? "New folder: name" : "New text file: name", name, 23)) {
            int ok = !fs_stat(name, &sz) && (r == 0 ? fs_mkdir(name) : fs_write_file(name, "", 0));
            if (ok) ksprintf(files_status, "Created %s", name);
            else { ksprintf(files_status, "Can't: %s", fs_stat(name, &sz) ? "name exists" : fs_error()); files_status[30] = 0; }
        }
    }
    if (r == 2) files_key(3);
    if (r == 3) files_key(22);
    if (r == 4 && sel >= 0) {
        memcpy(name, items[sel].name, 48);
        item_path(sel, path);
        if (desk_prompt("New name", name, 23)) {
            if (fs_rename(path, name)) ksprintf(files_status, "Renamed to %s", name);
            else { ksprintf(files_status, "Can't: %s", fs_error()); files_status[30] = 0; }
        }
    }
    if (r == 5) files_key(KEY_DELETE);
    desk_redraw();
}

int files_key(int k)
{
    char path[FS_PATH_MAX + 24];
    if (k == KEY_WHEEL_DOWN) { if (scroll + vis_rows < nitems) scroll++; desk_redraw(); return 1; }
    if (k == KEY_WHEEL_UP) { if (scroll) scroll--; desk_redraw(); return 1; }
    if (k == KEY_PGDN) { if (scroll + vis_rows < nitems) scroll += vis_rows; desk_redraw(); return 1; }
    if (k == KEY_PGUP) { scroll = scroll > vis_rows ? scroll - vis_rows : 0; desk_redraw(); return 1; }
    if (k == 22) {                                  /* Ctrl+V: вставить скопированный файл сюда */
        const char *src = clip_file();
        if (!src[0]) ksprintf(files_status, "Nothing to paste");
        else {
            const char *base = src;
            for (const char *q = src; *q; q++) if (*q == '/') base = q + 1;
            char name[40];
            u32 sz;
            ksprintf(name, "%s", base);
            ksprintf(path, "%s/%s", has_up() ? fs_cwd() : "", name);
            if (fs_stat(path, &sz)) {               /* такое имя уже есть */
                ksprintf(name, "copy_%s", base);
                name[23] = 0;
                ksprintf(path, "%s/%s", has_up() ? fs_cwd() : "", name);
            }
            if (file_copy(src, path)) ksprintf(files_status, "Pasted %s", name);
            else { ksprintf(files_status, "Paste: %s", fs_error()); files_status[30] = 0; }
        }
        desk_redraw();
        return 1;
    }
    if (sel < 0 || sel >= nitems) return 0;
    item_path(sel, path);
    if (k == 3) {                                   /* Ctrl+C */
        if (items[sel].is_dir) ksprintf(files_status, "Folders: use pack");
        else { clip_set_file(path); ksprintf(files_status, "Copied %s", items[sel].name); }
        desk_redraw();
        return 1;
    }
    if (k == KEY_DELETE) {
        int r = trash_put(path);
        if (r == 1) ksprintf(files_status, "To trash: %s", items[sel].name);
        else if (r == 2) ksprintf(files_status, "Deleted forever");
        else { ksprintf(files_status, "Del: %s", fs_error()); files_status[30] = 0; }
        sel = -1;
        sound_fx(r ? 660 : 200, 50);
        desk_redraw();
        return 1;
    }
    return 0;
}

/* ============================================================
   Календарь
   ============================================================ */
static int cal_month, cal_year;
static const char *month_names[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December"
};

static int days_in_month(int m, int y)
{
    static const int d[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[m - 1];
}

/* День недели (0 = понедельник), формула Сакамото */
static int weekday(int y, int m, int d)
{
    static const int t[12] = { 0,3,2,5,0,3,5,1,4,6,2,4 };
    if (m < 3) y--;
    int sunday0 = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
    return (sunday0 + 6) % 7;
}

/* ------------------------------------------------------------
   Календарь с напоминаниями. Файл /home/ИМЯ/reminders.txt,
   по строке "ГГГГ-ММ-ДД ЧЧ:ММ текст". Щелчок по дню — выбрать,
   Add (или Enter) — добавить напоминание, Del — удалить первое.
   В назначенную минуту рабочий стол покажет уведомление.
   ------------------------------------------------------------ */
static int cal_day;
#define REM_MAX 4096
static void rem_path(char *p)
{
    const char *u = user_name();
    if (u[0]) ksprintf(p, "/home/%s/reminders.txt", u); else ksprintf(p, "/home/reminders.txt");
}
static int rem_load(char *buf)
{
    char p[48];
    rem_path(p);
    int n = fs_read_file(p, buf, REM_MAX - 1);
    if (n < 0) n = 0;
    buf[n] = 0;
    return n;
}
static int rem_is_day(const char *line, int y, int m, int d)
{
    char k[12];
    ksprintf(k, "%04d-%02d-%02d", y, m, d);
    if (!memcmp(line, k, 10)) return 1;
    return !memcmp(line, "0000", 4) && !memcmp(line + 4, k + 4, 6);   /* (3.3) 0000 — каждый год (дни рождения) */
}
/* (3.3) записать напоминание (y = 0 — каждый год). Для Календаря и Руни. 1 — записано */
int reminder_add(int y, int m, int d, int hh, int mm, const char *text)
{
    static char buf[REM_MAX];
    int n = rem_load(buf);
    if (n > REM_MAX - 80) return 0;
    if (n && buf[n - 1] != '\n') buf[n++] = '\n';
    char t[48];
    int l = strlen(text);
    if (l > 46) l = 46;
    memcpy(t, text, l); t[l] = 0;
    for (int i = 0; i < l; i++) if (t[i] == '\n') t[i] = ' ';
    ksprintf(buf + n, "%04d-%02d-%02d %02d:%02d %s\n", y, m, d, hh, mm, t[0] ? t : "Reminder");
    char p[48];
    rem_path(p);
    return fs_write_file(p, buf, strlen(buf));
}

void cal_open(void)
{
    struct datetime t;
    rtc_read(&t);
    cal_month = t.month;
    cal_year = t.year;
    cal_day = t.day;
}

void cal_draw(int x, int y, int w, int h)
{
    struct datetime t;
    rtc_read(&t);
    if (!cal_day) cal_open();
    int cw = 206;
    button(x + 4, y + 2, 16, 12, "<", BLUE);
    button(x + cw - 20, y + 2, 16, 12, ">", BLUE);
    char title[24];
    ksprintf(title, "%s %d", T(month_names[cal_month - 1]), cal_year);
    gfx_text(x + (cw - gfx_tw(title)) / 2, y + 4, title, BLUE);
    static const char *wd[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
    for (int i = 0; i < 7; i++)
        gfx_text(x + 8 + i * 28, y + 20, wd[i], i >= 5 ? RED : DARKGRAY);
    static char buf[REM_MAX];
    rem_load(buf);
    int col = weekday(cal_year, cal_month, 1), row = 0;
    if (cal_day > days_in_month(cal_month, cal_year)) cal_day = days_in_month(cal_month, cal_year);
    for (int d = 1; d <= days_in_month(cal_month, cal_year); d++) {
        int dx = x + 8 + col * 28, dy = y + 34 + row * 16;
        if (d == t.day && cal_month == t.month && cal_year == t.year)
            gfx_rect(dx - 3, dy - 3, 22, 14, YELLOW);   /* сегодня */
        if (d == cal_day) gfx_frame(dx - 4, dy - 4, 24, 16, BLUE);   /* выбранный */
        char num[4];
        ksprintf(num, "%d", d);
        gfx_text(d < 10 ? dx + 8 : dx, dy, num, col >= 5 ? RED : BLACK);
        for (char *p = buf; *p; ) {                 /* есть напоминание — точка */
            if (rem_is_day(p, cal_year, cal_month, d)) { gfx_rect(dx + 7, dy + 9, 3, 2, RED); break; }
            while (*p && *p != '\n') p++;
            if (*p) p++;
        }
        if (++col == 7) { col = 0; row++; }
    }
    /* справа — напоминания выбранного дня */
    int rx = x + cw + 4, rw = w - cw - 8;
    gfx_rect(rx, y + 2, rw, h - 4, WHITE);
    char s[64];
    ksprintf(s, "%d %s", cal_day, T(month_names[cal_month - 1]));
    gfx_text(rx + 4, y + 5, s, BLUE);
    int k = 0;
    for (char *p = buf; *p; ) {
        char *e = p;
        while (*e && *e != '\n') e++;
        if (rem_is_day(p, cal_year, cal_month, cal_day) && k < 9) {
            int l = e - p - 11;
            if (l > 38) l = 38;
            if (l < 0) l = 0;
            memcpy(s, p + 11, l); s[l] = 0;
            if (gfx_tw(s) > rw - 8) s[(rw - 8) / 8] = 0;
            gfx_text(rx + 4, y + 18 + k * 11, s, memcmp(p, "0000", 4) ? BLACK : MAGENTA);   /* каждый год — малиновым */
            k++;
        }
        p = *e ? e + 1 : e;
    }
    if (!k) gfx_text(rx + 4, y + 18, T("No reminders"), DARKGRAY);
    button(rx + 4, y + h - 38, 134, 14, T("Birthday (every year)"), MAGENTA);
    button(rx + 4, y + h - 20, 64, 14, T("Add"), GREEN);
    if (k) button(rx + 74, y + h - 20, 64, 14, T("Del"), RED);
}

static void cal_add(void)
{
    char text[48] = "09:00 ";
    if (!desk_prompt("Reminder: time and text", text, 44)) return;
    int hh = 0, mm = 0;
    if (!(text[0] >= '0' && text[0] <= '2' && text[1] >= '0' && text[1] <= '9' && text[2] == ':' &&
          text[3] >= '0' && text[3] <= '5' && text[4] >= '0' && text[4] <= '9')) { notify("Write the time first, like 14:30 Dentist"); return; }
    hh = (text[0] - '0') * 10 + text[1] - '0'; mm = (text[3] - '0') * 10 + text[4] - '0';
    if (hh > 23) { notify("Write the time first, like 14:30 Dentist"); return; }
    const char *t = text + 5;
    while (*t == ' ') t++;
    if (reminder_add(cal_year, cal_month, cal_day, hh, mm, t)) notify("Reminder saved");
    else notify(fs_error());
}
/* (3.3) день рождения: каждый год в 9:00 */
static void cal_bday(void)
{
    char name[32] = "";
    if (!desk_prompt("Whose birthday?", name, 30) || !name[0]) return;
    char t[48];
    ksprintf(t, "%s: %s", T("Birthday"), name);
    if (reminder_add(0, cal_month, cal_day, 9, 0, t)) notify("Birthday saved: every year");
    else notify(fs_error());
}

static void cal_del(void)
{
    static char buf[REM_MAX], out[REM_MAX];
    rem_load(buf);
    int o = 0, done = 0;
    for (char *p = buf; *p; ) {
        char *e = p;
        while (*e && *e != '\n') e++;
        if (!done && rem_is_day(p, cal_year, cal_month, cal_day)) done = 1;
        else { memcpy(out + o, p, e - p); o += e - p; out[o++] = '\n'; }
        p = *e ? e + 1 : e;
    }
    char path[48];
    rem_path(path);
    fs_write_file(path, out, o);
}

void cal_click(int x, int y)
{
    int cw = 206, w = 360, h = 150;
    if (inside(x, y, 4, 2, 16, 12) && --cal_month == 0) { cal_month = 12; cal_year--; }
    if (inside(x, y, cw - 20, 2, 16, 12) && ++cal_month == 13) { cal_month = 1; cal_year++; }
    if (x < cw && y >= 30) {                        /* щелчок по дню */
        int col = (x - 4) / 28, row = (y - 30) / 16;
        int d = row * 7 + col - weekday(cal_year, cal_month, 1) + 1;
        if (col < 7 && d >= 1 && d <= days_in_month(cal_month, cal_year)) cal_day = d;
    }
    (void)w;
    if (inside(x, y, cw + 8, h - 20, 64, 14)) cal_add();
    if (inside(x, y, cw + 8, h - 38, 134, 14)) cal_bday();
    if (inside(x, y, cw + 78, h - 20, 64, 14)) cal_del();
    desk_redraw();
}

int cal_key(int k)
{
    int dim = days_in_month(cal_month, cal_year);
    if (k == KEY_RIGHT && cal_day < dim) cal_day++;
    else if (k == KEY_LEFT && cal_day > 1) cal_day--;
    else if (k == KEY_DOWN && cal_day + 7 <= dim) cal_day += 7;
    else if (k == KEY_UP && cal_day > 7) cal_day -= 7;
    else if (k == KEY_PGDN) { if (++cal_month == 13) { cal_month = 1; cal_year++; } }
    else if (k == KEY_PGUP) { if (--cal_month == 0) { cal_month = 12; cal_year--; } }
    else if (k == '\n' || k == 'a' || k == 'A') cal_add();
    else if (k == 'b' || k == 'B') cal_bday();
    else if (k == KEY_DELETE) cal_del();
    else return 0;
    desk_redraw();
    return 1;
}

/* Раз в минуту (desk.c): напоминания на эту минуту — уведомлением */
void cal_check_reminders(void)
{
    if (!fs_ready()) return;
    struct datetime t;
    rtc_read(&t);
    static char buf[REM_MAX];
    if (!rem_load(buf)) return;
    char k[20];
    ksprintf(k, "%04d-%02d-%02d %02d:%02d", t.year, t.month, t.day, t.hour, t.min);
    for (char *p = buf; *p; ) {
        char *e = p;
        while (*e && *e != '\n') e++;
        if (!memcmp(p, k, 16) || (!memcmp(p, "0000", 4) && !memcmp(p + 4, k + 4, 12))) {   /* (3.3) и ежегодные */
            char c = *e; *e = 0;
            static char msg[64];
            ksprintf(msg, "%s: %s", T("Reminder"), p + 17);
            msg[58] = 0;
            notify(msg);
            if (x2(100, 0, msg, 0) > 0) { *e = c; p = *e ? e + 1 : e; continue; }   /* (3.6) Руни говорит вслух — вместо мелодии */
            static const int tune[4] = { 784, 988, 1175, 1568 };
            const char *al = T("Alarm:");
            int rep = !memcmp(p + 17, al, strlen(al)) ? 4 : 1;    /* (3.3) будильник — звенит дольше */
            for (int r = 0; r < rep; r++) for (int i = 0; i < 4; i++) sound_fx(tune[i], 120);
            *e = c;
        }
        p = *e ? e + 1 : e;
    }
}

/* ============================================================
   Настройки: вкладки Экран, Звук, Система, Язык, О Runix.
   Всё сохраняется на диск (байты настроек в секторе 100).
   ============================================================ */
static u32 rs_arm;                                         /* (3.6) "С флешки" нажали один раз: когда */
static int restore_armed(void) { if (rs_arm && timer_ticks() - rs_arm > 5 * TIMER_HZ) rs_arm = 0; return rs_arm != 0; }
static u16 theme_swatch(int i)
{
    static const u8 c[4] = { LIGHTBLUE, GREEN, MAGENTA, LIGHTRED };
    if (i == 0) return rgb_color(41, 98, 255);                 /* Runix 3.0 */
    if (i == 8) return LIGHTBLUE;                              /* Классика */
    if (i == 9) return rgb_color(178, 216, 255);               /* (3.6) Светлая */
    if (i == 10) return rgb_color(fs_setting_get(SET_MYTHEME), fs_setting_get(SET_MYTHEME + 1), fs_setting_get(SET_MYTHEME + 2));   /* (4.1) своя */
    if (i == 11) return rgb_color(110, 140, 112);              /* (4.4) шалфей, песок, сланец */
    if (i == 12) return rgb_color(200, 168, 120);
    if (i == 13) return rgb_color(90, 108, 128);
    if (i < 4) return c[i];
    return i == 4 ? rgb_color(0, 128, 128) : i == 5 ? rgb_color(0, 128, 191) : i == 6 ? rgb_color(242, 115, 178) : rgb_color(102, 102, 115);
}
/* ------------------------------------------------------------
   Records: лучшие результаты всех игр (файлы /var/ИГРА.hi —
   по строке "очки имя", их пишут игры через hiscore_add).
   ------------------------------------------------------------ */
static int rec_top;
void rec_draw(int x, int y, int w, int h)
{
    static struct fs_item it[40];
    int n = fs_list("/var", it, 40), games = 0, row = 0;
    gfx_rect(x, y, w, h, WHITE);
    gfx_text(x + 6, y + 4, T("Best results of all games"), BLUE);
    int rows = (h - 30) / 10;
    for (int i = 0; i < n; i++) {
        int l = strlen(it[i].name);
        if (it[i].is_dir || l < 4 || strcmp(it[i].name + l - 3, ".hi")) continue;
        games++;
        char path[40], buf[200], name[24];
        ksprintf(path, "/var/%s", it[i].name);
        memcpy(name, it[i].name, l - 3); name[l - 3] = 0;
        if (name[0] >= 'a' && name[0] <= 'z') name[0] -= 32;
        int len = fs_read_file(path, buf, sizeof(buf) - 1);
        if (len < 0) len = 0;
        buf[len] = 0;
        if (row >= rec_top && row - rec_top < rows) gfx_text(x + 6, y + 20 + (row - rec_top) * 10, name, COLOR_ORANGE);
        row++;
        char *p = buf;
        for (int place = 1; *p && place <= 3; place++) {
            char *e = p;
            while (*e && *e != '\n') e++;
            char c = *e; *e = 0;
            if (row >= rec_top && row - rec_top < rows) {
                char s[48];
                ksprintf(s, "%d. %s", place, p);
                gfx_text(x + 22, y + 20 + (row - rec_top) * 10, s, place == 1 ? GREEN : BLACK);
            }
            row++;
            *e = c;
            p = *e ? e + 1 : e;
        }
    }
    if (!games) gfx_text(x + 6, y + 24, T("No records yet - play Snake, Tetris, Mines, Moles!"), DARKGRAY);
    else if (row > rows) gfx_text(x + 6, y + h - 10, T("Up/Down - scroll"), DARKGRAY);
}

int rec_key(int k)
{
    if (k == KEY_DOWN) rec_top++;
    else if (k == KEY_UP && rec_top > 0) rec_top--;
    else return 0;
    desk_redraw();
    return 1;
}

static const char *set_tabs[7] = { "Display", "Sound", "System", "Language", "About", "Panel", "Wi-Fi" };
static const int tab_order[7] = { 0, 5, 6, 1, 2, 3, 4 };  /* в каком порядке вкладки стоят */
static int set_tab, kbd_page;                  /* kbd_page — в "Языке" открыт список раскладок (kbdlay.c) */
void set_open_lang(void) { set_tab = 3; kbd_page = 1; desk_open(APP_SETTINGS); }
static int tab_pos(void) { for (int i = 0; i < 7; i++) if (tab_order[i] == set_tab) return i; return 0; }
void settings_wifi_tab(void)                        /* значок Wi-Fi на панели: Settings, вкладка Wi-Fi */
{
    set_tab = 6;
    if (wifi_count < 0) wifi_refresh();
}

static void onoff(int x, int y, int on) { gfx_switch(x, y, on); }

static void sys_lines(int x, int y);

/* ---------- поиск по настройкам: печатаешь "мышь", "обои"... — открывается
   нужная вкладка, строка подсвечена. Ищем в переводе надписи (на любом языке). */
static const struct { const char *key; u8 tab, y; } set_find[] = {
    { "Theme", 0, 4 }, { "Wallpaper", 0, 26 }, { "Dark windows", 0, 46 }, { "At night (20-7)", 0, 46 },
    { "Big font", 0, 64 }, { "Smooth letters", 0, 64 }, { "Display off", 0, 82 }, { "Animations", 0, 100 },
    { "Screen size", 0, 118 }, { "Scale", 0, 136 }, { "Login screen", 0, 154 }, { "Mouse speed", 0, 172 },
    { "Sound", 1, 4 }, { "Test sound", 1, 24 }, { "Click sound", 1, 44 },
    { "Backup now", 2, 117 }, { "Reopen windows at start", 2, 134 }, { "Interface language:", 3, 4 },
    { "Taskbar", 5, 4 }, { "Widgets on the desktop:", 5, 26 }, { "Avatar", 5, 26 }, { "Start with the desktop", 5, 160 },
    { "Wi-Fi", 6, 4 }, { "Internet:", 6, 104 }, { "Our own operating system", 4, 6 },
};
static char sq[20];
static int sq_n, hl_tab = -1, hl_y;
static int low(int c) { int i = cyr_index(c); if (i >= 0) return 1000 + i % 33; return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int has_word(const char *s, const char *q)       /* q внутри s (большие/маленькие — всё равно) */
{
    int ql = strlen(q);
    for (; *s; s++) {
        int k = 0;
        while (k < ql && s[k] && low((u8)s[k]) == low((u8)q[k])) k++;
        if (k == ql) return 1;
    }
    return 0;
}
static void set_search(void)
{
    hl_tab = -1;
    if (!sq_n) return;
    for (unsigned i = 0; i < sizeof(set_find) / sizeof(set_find[0]); i++)
        if (has_word(T(set_find[i].key), sq) || has_word(set_find[i].key, sq)) {
            set_tab = set_find[i].tab; hl_tab = set_tab; hl_y = set_find[i].y;
            return;
        }
}

static void mytheme_draw(int x, int ty);
void set_draw(int x, int y, int w, int h)
{
    if (hl_tab == set_tab) gfx_rect(x + 2, y + 24 + hl_y - 3, w - 4, 14, YELLOW);   /* найденная строка */
    if (sq_n) {
        char s[40];
        ksprintf(s, "%s: %s", T("Search"), sq);
        gfx_text(x + w - gfx_tw(s) - 6, y + h - 11, s, hl_tab >= 0 ? BLUE : RED);
    } else gfx_text(x + 6, y + h - 11, T("Type to search the settings"), DARKGRAY);
    for (int i = 0; i < 7; i++) {                           /* вкладки */
        int tx = x + 2 + i * 67, n = tab_order[i];
        gfx_round(tx, y + 2, 65, 14, 4, n == set_tab ? WHITE : DARKGRAY);
        const char *t = T(set_tabs[n]);
        gfx_text_fit(tx + 1, y + 5, t, n == set_tab ? BLUE : WHITE, 63, 1);
    }
    gfx_rect(x + 2, y + 16, w - 4, 1, WHITE);
    int ty = y + 24;
    if (set_tab == 3 && kbd_page) { kbd_op(KBD_DRAW, x, ty); return; }
    if (set_tab == 7) { mytheme_draw(x, ty); return; }      /* (4.1) своя тема */
    if (set_tab == 0) {                                     /* Экран */
        static const char *tnames[14] = { "Runix 3.0", "Forest", "Night", "Sunset", "Windows 95", "Ocean", "Candy", "Graphite", "Classic", "Light", "Mine", "Sage", "Sand", "Slate" };
        gfx_text_fit(x + 6, ty + 4, "Theme", BLACK, 110, 0);
        gfx_text(x + 344, ty + 6, T(tnames[desk_theme() % 14]), BLUE);
        for (int i = 0; i < 14; i++) {                      /* (4.4) 14 тем: квадратики по 16 */
            if (i == desk_theme()) gfx_rect(x + 118 + i * 16, ty, 16, 18, WHITE);
            gfx_rect(x + 119 + i * 16, ty + 2, 14, 14, theme_swatch(i));
        }
        gfx_text(x + 119 + 10 * 16 + 3, ty + 5, "*", WHITE);        /* (4.1) своя: щёлкни ещё раз — настроить */
        gfx_text_fit(x + 6, ty + 26, "Wallpaper", BLACK, 110, 0);
        button(x + 118, ty + 23, 14, 13, "<", BLUE);
        button(x + 252, ty + 23, 14, 13, ">", BLUE);
        gfx_text(x + 138, ty + 26, wall_names[desk_wallpaper()], BLUE);
        gfx_text_fit(x + 6, ty + 46, "Dark windows", BLACK, 110, 0);
        onoff(x + 118, ty + 43, fs_setting_get(SET_DARK));
        gfx_text(x + 200, ty + 46, T("At night (20-7)"), BLACK);
        onoff(x + 344, ty + 43, fs_setting_get(SET_NIGHT) == 1);
        gfx_text_fit(x + 6, ty + 64, "Big font", BLACK, 110, 0);
        onoff(x + 118, ty + 61, fs_setting_get(SET_BIGFONT));
        gfx_text(x + 200, ty + 64, T("Smooth letters"), BLACK);
        onoff(x + 344, ty + 61, !fs_setting_get(SET_SHARP));
        gfx_text_fit(x + 6, ty + 82, "Display off", BLACK, 110, 0);
        button(x + 118, ty + 79, 14, 13, "<", BLUE);
        button(x + 222, ty + 79, 14, 13, ">", BLUE);
        char d[16];
        if (display_off_minutes()) ksprintf(d, "%d min", display_off_minutes());
        else ksprintf(d, "%s", T("never"));
        gfx_text(x + 140, ty + 82, d, BLUE);
        gfx_text_fit(x + 6, ty + 100, "Animations", BLACK, 110, 0);
        onoff(x + 118, ty + 97, !fs_setting_get(SET_ANIM_OFF));
        gfx_text(x + 200, ty + 100, T("Brightness"), BLACK);               /* (с 3.0) */
        button(x + 300, ty + 97, 14, 13, "<", BLUE);
        button(x + 360, ty + 97, 14, 13, ">", BLUE);
        { char b[8]; ksprintf(b, "%d%%", brightness_get()); gfx_text(x + 320, ty + 100, b, BLUE); }
        gfx_text_fit(x + 6, ty + 118, "Screen size", BLACK, 110, 0);
        button(x + 118, ty + 115, 14, 13, "<", BLUE);
        button(x + 270, ty + 115, 14, 13, ">", BLUE);
        char m[40];
        if (fs_setting_get(SET_RES) == RES_AUTO) ksprintf(m, "%s %dx%d", T("Auto"), vga_cur_w(), vga_cur_h());
        else ksprintf(m, "%dx%d", vga_cur_w(), vga_cur_h());
        gfx_text(x + 136, ty + 118, m, BLUE);
        gfx_text_fit(x + 6, ty + 136, "Scale", BLACK, 110, 0);                   /* масштаб: окна и буквы на большом экране */
        button(x + 118, ty + 133, 14, 13, "<", BLUE);
        button(x + 222, ty + 133, 14, 13, ">", BLUE);
        int sc = fs_setting_get(SET_SCALE);
        if (sc > 5) sc = 0;
        if (sc) ksprintf(m, "%d%%", 75 + sc * 25);
        else ksprintf(m, "%s %d%%", T("Auto"), gfx_scale() * 100 / 256);
        gfx_text(x + 140, ty + 136, m, BLUE);
        gfx_text_fit(x + 6, ty + 154, "Login screen", BLACK, 110, 0);
        button(x + 118, ty + 151, 14, 13, "<", BLUE);
        button(x + 252, ty + 151, 14, 13, ">", BLUE);
        int lw = fs_setting_get(SET_LOCK_WALL);
        gfx_text(x + 138, ty + 154, lw == 0 ? T("as desktop") : lw == 1 ? T("plain") : lw - 2 < WALL_COUNT ? wall_names[lw - 2] : "?", BLUE);
        gfx_text_fit(x + 6, ty + 172, "Mouse speed", BLACK, 110, 0);             /* скорость указателя */
        button(x + 118, ty + 169, 14, 13, "<", BLUE);
        button(x + 222, ty + 169, 14, 13, ">", BLUE);
        if (fs_setting_get(SET_MOUSE_SPEED)) ksprintf(m, "%d%%", mouse_speed_pct());
        else ksprintf(m, "%s %d%%", T("Auto"), mouse_speed_pct());
        gfx_text(x + 140, ty + 172, m, BLUE);
    } else if (set_tab == 1) {                              /* Звук */
        gfx_text_fit(x + 6, ty + 4, "Sound", BLACK, 110, 0);
        onoff(x + 118, ty + 1, !fs_setting_get(SET_SOUND_OFF));
        gfx_text_fit(x + 6, ty + 24, "Test sound", BLACK, 110, 0);
        button(x + 118, ty + 21, 40, 13, ">", BLUE);
        char a[48];
        clock_alarm_text(a);                                   /* (4.4) ближайший из четырёх */
        gfx_text(x + 6, ty + 68, a, DARKGRAY);
        gfx_text_fit(x + 6, ty + 44, "Click sound", BLACK, 110, 0);                 /* щелчок при каждом изменении */
        onoff(x + 118, ty + 41, fs_setting_get(SET_CLICK_OFF) != 1);
        gfx_text(x + 6, ty + 84, T("Sound card:"), DARKGRAY);
        gfx_text(x + 136, ty + 84, sound_hda() ? "Intel HD Audio" : sound_card() ? "Sound Blaster 16" : T("PC speaker"), DARKGRAY);
    } else if (set_tab == 2) {                              /* Система */
        sys_lines(x, ty - 4);
        button(x + 6, ty + 114, 120, 14, T("Backup now"), GREEN);
        button(x + 132, ty + 114, 110, 14, T("To USB flash"), BLUE);                 /* (3.6) копия на флешку в один щелчок */
        button(x + 248, ty + 114, 120, 14, T("From USB flash"), restore_armed() ? RED : DARKGRAY);
        gfx_text_fit(x + 6, ty + 134, "Reopen windows at start", BLACK, 220, 0);
        onoff(x + 230, ty + 131, !fs_setting_get(SET_SESSION_OFF));
        { static const char *ub[3] = { "Off", "Every day", "Every week" };   /* (4.1) */
          int m = fs_setting_get(SET_USBBK) % 3;
          gfx_text_fit(x + 6, ty + 152, "Backup to USB flash", BLACK, 200, 0);
          button(x + 230, ty + 149, 14, 13, "<", BLUE);
          gfx_text(x + 250, ty + 152, T(ub[m]), m ? BLUE : DARKGRAY);
          button(x + 340, ty + 149, 14, 13, ">", BLUE); }
        gfx_text_fit(x + 6, ty + 170, "Lid closed - sleep", BLACK, 220, 0);          /* (4.4) */
        onoff(x + 230, ty + 167, fs_setting_get(SET_LID_OFF) != 1);
        if (touchpad_is_synaptics()) {
            gfx_text_fit(x + 6, ty + 188, "Touchpad: scroll, tap", BLACK, 220, 0);
            onoff(x + 230, ty + 185, fs_setting_get(SET_TOUCHPAD) != 2);
        }
    } else if (set_tab == 3) {                              /* Язык */
        gfx_text_fit(x + 6, ty + 4, "Interface language:", BLACK, 110, 0);
        for (int i = 0; i < LANG_N; i++) {
            char nm[48];
            lang_name(i, nm);
            button(x + 6 + (i % 5) * 72, ty + 18 + (i / 5) * 16, 70, 14, nm, lang_cur() == i ? BLUE : DARKGRAY);   /* 40 языков: 5 x 8 */
        }
        button(x + 6, ty + 149, 180, 14, T("Keyboard layouts"), BLUE);   /* (4.5) */
        gfx_text(x + 6, ty + 166, T("In the console: lang CODE (lang - the list)"), DARKGRAY);
    } else if (set_tab == 5) {                              /* Панель и виджеты */
        int top = fs_setting_get(SET_PANEL_TOP);
        gfx_text_fit(x + 6, ty + 4, "Taskbar", BLACK, 110, 0);
        static const char *sides[4] = { "At bottom", "On top", "At left", "At right" };
        for (int i = 0; i < 4; i++) button(x + 118 + i * 72, ty + 1, 70, 14, T(sides[i]), top == i ? BLUE : DARKGRAY);
        gfx_text_fit(x + 6, ty + 26, "Widgets on the desktop:", BLACK, 110, 0);
        static const char *wn[8] = { "Clock", "Calendar", "Note", "Computer", "Weather and money", "CPU", "News", "Bitcoin" };
        for (int i = 0; i < 8; i++) {
            gfx_text(x + 22, ty + 42 + i * 14, T(wn[i]), BLACK);
            onoff(x + 158, ty + 40 + i * 14, desk_widget_on(i));
        }
        if (SCREEN_W < 600) gfx_text(x + 6, ty + 154, T("Widgets need a bigger screen"), RED);
        gfx_text(x + 300, ty + 26, T("Avatar"), BLACK);
        gfx_rect(x + 299, ty + 39, 50, 50, BLACK);
        avatar_draw(user_avatar(), x + 300, ty + 40);
        button(x + 300, ty + 94, 22, 13, "<", BLUE);
        button(x + 327, ty + 94, 22, 13, ">", BLUE);
        gfx_text_fit(x + 6, ty + 160, "Start with the desktop", BLACK, 110, 0);
        onoff(x + 200, ty + 157, !fs_setting_get(SET_BOOT_CONSOLE));
    } else if (set_tab == 6) {                              /* Wi-Fi: все сети */
        wifiw_draw(x + 4, ty, w - 8, h - 30);
    } else {                                                /* О Runix */
        logo_draw(x + 10, ty + 2, 64);
        char v[64];
        ksprintf(v, "Runix %s \"%s\" (" RUNIX_SYMBOL ")", RUNIX_VERSION, T(RUNIX_ELEMENT));
        gfx_text(x + 90, ty + 6, v, BLUE);
        gfx_text(x + 90, ty + 22, T("Our own operating system"), BLACK);
        gfx_text(x + 90, ty + 34, T(RUNIX_BITS[0] == '6' ? "Kernel: C, 64-bit, x86-64" : "Kernel: C, 32-bit, x86"), BLACK);
        #ifdef DISTRO
        gfx_text(x + 90, ty + 46, "Based on Runix " RUNIX_BASE, BLACK);   /* эту строку в своей системе оставляем */
#else
        gfx_text(x + 90, ty + 46, T("Not Linux, not Windows"), BLACK);
#endif
        char rel[64];
        ksprintf(rel, "%s " RUNIX_DATE ", %s " RUNIX_AUTHOR, T("Released"), T("author"));
        gfx_text(x + 90, ty + 62, rel, DARKGRAY);
        gfx_text(x + 6, ty + 84, T("Console command: logo"), DARKGRAY);
    }
}

/* (4.1) своя тема: 4 цвета по R, G, B и тёмная/светлая панель */
static const char *my_rows[4] = { "Title", "Buttons", "Background top", "Background bottom" };
static void mytheme_draw(int x, int ty)
{
    gfx_text(x + 6, ty, T("My theme: click < > to change the colors"), BLACK);
    for (int r = 0; r < 4; r++) {
        int y = ty + 18 + r * 22, o = SET_MYTHEME + r * 3, mul = r < 2 ? 1 : 4;
        gfx_text_fit(x + 6, y + 3, my_rows[r], BLACK, 120, 0);
        gfx_rect(x + 128, y, 24, 14, rgb_color(fs_setting_get(o) * mul, fs_setting_get(o + 1) * mul, fs_setting_get(o + 2) * mul));
        gfx_frame(x + 128, y, 24, 14, BLACK);
        static const char *rgb = "RGB";
        for (int c = 0; c < 3; c++) {
            int bx = x + 162 + c * 80;
            char v[8]; ksprintf(v, "%c %d", rgb[c], fs_setting_get(o + c) * mul);
            button(bx, y, 14, 13, "<", BLUE);
            gfx_text(bx + 17, y + 3, v, c == 0 ? RED : c == 1 ? GREEN : BLUE);
            button(bx + 60, y, 14, 13, ">", BLUE);
        }
    }
    int y = ty + 18 + 4 * 22;
    gfx_text_fit(x + 6, y + 3, "Dark panel", BLACK, 120, 0);
    onoff(x + 128, y, fs_setting_get(SET_MYTHEME + 12) == 1);
    button(x + 6, y + 26, 70, 14, T("Back"), GREEN);
}
static void mytheme_click(int x, int y)
{
    for (int r = 0; r < 4; r++) {
        int ry = 18 + r * 22, o = SET_MYTHEME + r * 3, max = r < 2 ? 255 : 63, step = r < 2 ? 15 : 4;
        for (int c = 0; c < 3; c++) {
            int bx = 162 + c * 80, v = fs_setting_get(o + c);
            if (inside(x, y, bx, ry, 14, 13)) v -= step;
            else if (inside(x, y, bx + 60, ry, 14, 13)) v += step;
            else continue;
            if (v < 0) v = 0;
            if (v > max) v = max;
            fs_setting_set(o + c, v);
            desk_set_look(10, desk_wallpaper());            /* сразу видно: палитра фона, заголовки, кнопки */
            return;
        }
    }
    int ry = 18 + 4 * 22;
    if (inside(x, y, 128, ry, 40, 13)) { fs_setting_set(SET_MYTHEME + 12, fs_setting_get(SET_MYTHEME + 12) == 1 ? 0 : 1); desk_set_look(10, desk_wallpaper()); return; }
    if (inside(x, y, 6, ry + 26, 70, 14)) { set_tab = 0; desk_redraw(); }
}
void set_click(int x, int y)
{
    for (int i = 0; i < 7; i++)
        if (inside(x, y, 2 + i * 67, 2, 65, 14)) {
            set_tab = tab_order[i];
            if (set_tab == 6 && wifi_count < 0) { desk_redraw(); desk_flush(); wifi_refresh(); }   /* первый раз — спросить сети */
            desk_redraw();
            return;
        }
    if (set_tab == 6) { wifiw_click(x - 4, y - 24); return; }
    if (set_tab == 7) { mytheme_click(x, y - 24); return; }
    int ty = 24;
    if (set_tab == 0) {
        int t = desk_theme(), w = desk_wallpaper();
        for (int i = 0; i < 14; i++)
            if (inside(x, y, 119 + i * 16, ty + 2, 14, 14)) t = i;
        if (t == 10) {                                      /* (4.1) своя тема */
            int empty = 1;
            for (int k = 0; k < 12; k++) if (fs_setting_get(SET_MYTHEME + k)) empty = 0;
            if (empty) { static const u8 d[13] = { 41, 98, 255,  230, 76, 153,  5, 6, 24,  30, 16, 50,  1 };   /* для начала — как Runix 3.0 + розовые кнопки */
                         for (int k = 0; k < 13; k++) fs_setting_set(SET_MYTHEME + k, d[k]); }
            if (desk_theme() == 10) { set_tab = 7; desk_redraw(); return; }   /* уже выбрана — открыть настройку цветов */
        }
        if (inside(x, y, 118, ty + 23, 14, 13)) do w = (w + WALL_COUNT - 1) % WALL_COUNT; while (w == 2);   /* 3.1: обоев Ball больше нет */
        if (inside(x, y, 252, ty + 23, 14, 13)) do w = (w + 1) % WALL_COUNT; while (w == 2);
        if (t != desk_theme() || w != desk_wallpaper()) desk_set_look(t, w);
        if (inside(x, y, 300, ty + 97, 14, 13)) { brightness_set(brightness_get() - 10); desk_redraw(); }
        if (inside(x, y, 360, ty + 97, 14, 13)) { brightness_set(brightness_get() + 10); desk_redraw(); }
        int lw = fs_setting_get(SET_LOCK_WALL);
        if (inside(x, y, 118, ty + 151, 14, 13)) { do lw = (lw + WALL_COUNT + 1) % (WALL_COUNT + 2); while (lw == 4); fs_setting_set(SET_LOCK_WALL, lw); }
        { int ms = fs_setting_get(SET_MOUSE_SPEED) % 7;     /* скорость мыши: Авто, 50 ... 300% */
          if (inside(x, y, 118, ty + 169, 14, 13)) fs_setting_set(SET_MOUSE_SPEED, (ms + 6) % 7);
          if (inside(x, y, 222, ty + 169, 14, 13)) fs_setting_set(SET_MOUSE_SPEED, (ms + 1) % 7); }
        if (inside(x, y, 252, ty + 151, 14, 13)) { do lw = (lw + 1) % (WALL_COUNT + 2); while (lw == 4); fs_setting_set(SET_LOCK_WALL, lw); }
        if (inside(x, y, 118, ty + 43, 40, 13)) fs_setting_set(SET_DARK, !fs_setting_get(SET_DARK));
        if (inside(x, y, 344, ty + 43, 40, 13)) {
            int on = fs_setting_get(SET_NIGHT) != 1;
            fs_setting_set(SET_NIGHT, on);
            if (on) { struct datetime t; rtc_read(&t); fs_setting_set(SET_DARK, t.hour >= 20 || t.hour < 7); }   /* сразу как сейчас положено */
        }
        if (inside(x, y, 118, ty + 61, 40, 13)) {
            int was = fs_setting_get(SET_BIGFONT);
            fs_setting_set(SET_BIGFONT, !was);
            desk_bigfont_changed(was);
        }
        if (inside(x, y, 118, ty + 97, 40, 13)) fs_setting_set(SET_ANIM_OFF, !fs_setting_get(SET_ANIM_OFF));
        if (inside(x, y, 344, ty + 61, 40, 13)) { fs_setting_set(SET_SHARP, !fs_setting_get(SET_SHARP)); sysfont_load(); }
        if (vga_hires()) {                          /* размер экрана: Авто, 640x480 ... 1920x1200 (что можно) */
            int r = fs_setting_get(SET_RES), d = inside(x, y, 118, ty + 115, 14, 13) ? -1 : inside(x, y, 270, ty + 115, 14, 13) ? 1 : 0;
            if (d) {
                int list[RES_N + 1], n = 0, at = 0;
                list[n++] = RES_AUTO;
                for (int i = 0; i < RES_N; i++) if (vga_res_ok(i)) list[n++] = i;
                for (int i = 0; i < n; i++) if (list[i] == r) at = i;
                at = (at + d + n) % n;
                desk_set_res(list[at]);
            }
            int sc = fs_setting_get(SET_SCALE), ds = inside(x, y, 118, ty + 133, 14, 13) ? -1 : inside(x, y, 222, ty + 133, 14, 13) ? 1 : 0;
            if (sc > 5) sc = 0;
            if (ds) { fs_setting_set(SET_SCALE, (sc + ds + 6) % 6); desk_set_res(fs_setting_get(SET_RES)); }
        }
        /* выключение экрана: 1, 2, 5, 10, 15, 30, 60 минут или никогда (0) */
        static const int offs[8] = { 1, 2, 5, 10, 15, 30, 60, 0 };
        int k = 4;
        for (int i = 0; i < 8; i++) if (offs[i] == display_off_minutes()) k = i;
        if (inside(x, y, 118, ty + 79, 14, 13) && k > 0) k--;
        else if (inside(x, y, 222, ty + 79, 14, 13) && k < 7) k++;
        if (offs[k] != display_off_minutes())
            fs_setting_set(SET_DISPLAY_OFF, offs[k] == 0 ? 255 : offs[k] == 15 ? 0 : offs[k]);
    } else if (set_tab == 1) {
        if (inside(x, y, 118, ty + 1, 40, 13)) fs_setting_set(SET_SOUND_OFF, !fs_setting_get(SET_SOUND_OFF));
        if (inside(x, y, 118, ty + 41, 40, 13)) fs_setting_set(SET_CLICK_OFF, fs_setting_get(SET_CLICK_OFF) != 1);
        if (inside(x, y, 118, ty + 21, 40, 13)) {
            static const int tune[4] = { 523, 659, 784, 1047 };
            for (int i = 0; i < 4; i++) sound_fx(tune[i], 90);
        }
    } else if (set_tab == 2) {
        if (inside(x, y, 230, ty + 131, 40, 13)) fs_setting_set(SET_SESSION_OFF, !fs_setting_get(SET_SESSION_OFF));
        { int m = fs_setting_get(SET_USBBK) % 3;           /* (4.1) копия на флешку по расписанию */
          if (inside(x, y, 230, ty + 149, 14, 13)) { fs_setting_set(SET_USBBK, (m + 2) % 3); desk_redraw(); }
          if (inside(x, y, 340, ty + 149, 14, 13)) { fs_setting_set(SET_USBBK, (m + 1) % 3); desk_redraw(); } }
        if (inside(x, y, 230, ty + 167, 40, 13)) { fs_setting_set(SET_LID_OFF, fs_setting_get(SET_LID_OFF) != 1); desk_redraw(); }   /* (4.4) */
        if (touchpad_is_synaptics() && inside(x, y, 230, ty + 185, 40, 13)) { touchpad_switch(fs_setting_get(SET_TOUCHPAD) == 2); desk_redraw(); }
        if (inside(x, y, 132, ty + 114, 110, 14)) {
            char name[64];
            notify("Copying everything to the USB flash drive...");
            desk_flush();
            if (backup_to_usb(name)) { notify("Backup saved on the USB flash drive"); notify(name); }
            else notify(backup_error());
        }
        if (inside(x, y, 248, ty + 114, 120, 14)) {          /* восстановить: второй щелчок в течение 5 секунд */
            if (!restore_armed()) { rs_arm = timer_ticks() | 1; notify("Click again to restore files from the USB flash drive"); }
            else {
                rs_arm = 0;
                notify("Restoring from the USB flash drive...");
                desk_flush();
                int n = backup_restore_usb();
                if (n < 0) notify(backup_error());
                else { char m[64]; ksprintf(m, "%s: %d. %s", T("Restored files"), n, T("Reboot to finish")); notify(m); }
            }
        }
        if (inside(x, y, 6, ty + 114, 120, 14)) {
            char name[64];
            notify("Making a backup...");
            desk_flush();
            if (backup_make(name)) { notify("Backup saved"); notify(name); }
            else notify(backup_error());
        }
    } else if (set_tab == 5) {
        for (int i = 0; i < 4; i++) if (inside(x, y, 118 + i * 72, ty + 1, 70, 14)) fs_setting_set(SET_PANEL_TOP, i);
        desk_apply_panel();
        if (inside(x, y, 200, ty + 157, 40, 13)) fs_setting_set(SET_BOOT_CONSOLE, !fs_setting_get(SET_BOOT_CONSOLE));
        if (inside(x, y, 300, ty + 94, 22, 13)) user_set_avatar((user_avatar() + 8) % 9);
        if (inside(x, y, 327, ty + 94, 22, 13)) user_set_avatar((user_avatar() + 1) % 9);
        for (int i = 0; i < 8; i++)
            if (inside(x, y, 158, ty + 40 + i * 14, 40, 13)) {
                if (i == 7) { fs_setting_set(SET_WIDGETS2, fs_setting_get(SET_WIDGETS2) ^ 1); continue; }
                int v = fs_setting_get(SET_WIDGETS_OFF);
                if (v == 1) v = 14 | 32;            /* было "все выключены" — теперь по одному */
                v ^= i == 6 ? 128 : i == 5 ? 64 : i == 4 ? 32 : i == 3 ? 16 : 2 << i;
                fs_setting_set(SET_WIDGETS_OFF, v == 1 ? 0 : v);
            }
    } else if (set_tab == 3) {
        if (kbd_page) kbd_page = kbd_op(KBD_CLICK, x, y - ty);
        else if (inside(x, y, 6, ty + 149, 180, 14)) kbd_page = 1;
        else for (int i = 0; i < LANG_N; i++)
            if (inside(x, y, 6 + (i % 5) * 72, ty + 18 + (i / 5) * 16, 70, 14)) lang_set(i);
    }
    sound_click(880, 40);
    desk_redraw();
}

/* Стрелки влево/вправо листают вкладки */
int set_key(int k)
{
    int p = tab_pos();
    if (set_tab == 3 && kbd_page && kbd_op(KBD_TEST, k, 0)) { desk_redraw(); return 1; }
    if (k == KEY_LEFT && p > 0) set_tab = tab_order[p - 1];
    else if (k == KEY_RIGHT && p < 6) set_tab = tab_order[p + 1];
    else if (k >= '1' && k <= '7') set_tab = tab_order[k - '1'];
    else if (k == '\b') { if (sq_n) sq[--sq_n] = 0; set_search(); }
    else if (((k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z') || k == ' ' || k == '-' || letter_key(k)) && sq_n < 18) { sq[sq_n++] = k; sq[sq_n] = 0; set_search(); }
    else return 0;                                  /* остальное — столу (стрелки вверх/вниз — указатель) */
    if (set_tab == 6 && wifi_count < 0) { desk_redraw(); desk_flush(); wifi_refresh(); }   /* Wi-Fi: спросить сети */
    desk_redraw();
    return 1;
}

/* ============================================================
   Сведения о системе
   ============================================================ */
extern char __kernel_end[], __image_end[], __bss_start[];

static void cpu_name(char *vendor, char *brand)
{
    u32 r[4];
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(0));
    memcpy(vendor, &r[1], 4);           /* имя производителя: EBX, EDX, ECX */
    memcpy(vendor + 4, &r[3], 4);
    memcpy(vendor + 8, &r[2], 4);
    vendor[12] = 0;
    brand[0] = 0;
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(0x80000000));
    if (r[0] < 0x80000004) return;
    char raw[49];
    for (u32 k = 0; k < 3; k++) {       /* имя модели: три раза по 16 букв */
        __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(0x80000002 + k));
        memcpy(raw + k * 16, r, 16);
    }
    raw[48] = 0;
    char *o = brand;                    /* без "(R)", "(TM)" и лишних пробелов */
    for (char *p = raw; *p && o - brand < 34; p++) {
        if (*p == '(') { while (*p && *p != ')') p++; if (!*p) break; continue; }
        if (*p == ' ' && (o == brand || o[-1] == ' ')) continue;
        *o++ = *p;
    }
    *o = 0;
}

static void sys_lines(int x, int y)
{
    char vendor[13], brand[40], line[56], ip[20];
    cpu_name(vendor, brand);
    u32 s = timer_ticks() / TIMER_HZ;
    int ly = y + 4;
#define LINE(...) do { ksprintf(line, __VA_ARGS__); gfx_text(x + 6, ly, line, BLACK); ly += 11; } while (0)
    LINE("%s: %s, %d", T("Processor"), vendor, cpu_count());
    LINE("  %s", brand);
    LINE("%s: %u MB", T("Memory"), 1 + BOOT_MEM_KB / 1024);
    LINE("%s: %u KB + %u KB", T("Kernel"), ((u32)__image_end - 0x10000) / 1024, ((u32)__kernel_end - (u32)__bss_start) / 1024);
    LINE("%s: /sys/ext.bin %s", T("Module"), ext_loaded() ? "OK" : "-");
    LINE("%s: %dx%d, %d", T("Screen"), gfx_w, gfx_h, vga_safe ? 256 : 512);
    LINE("%s: %s", T("Mouse"), desk_mouse_ok() ? "PS/2" : "-");
    LINE("%s: RunixFS2, %u KB / %u KB", T("Disk"), fs_free_bytes() / 1024, fs_total_bytes() / 1024);
    ip_to_str(net_my_ip(), ip);
    LINE("%s: %s", T("Network"), ip);
    LINE("%s: %u h %u min %u s", T("Uptime"), s / 3600, s / 60 % 60, s % 60);
#undef LINE
}

void sys_draw(int x, int y, int w, int h)
{
    (void)w; (void)h;
    sys_lines(x, y);
}

/* ============================================================
   Wi-Fi: сети глазами компьютера-хозяина (в песочнице) или
   Wi-Fi-карты на шине PCI (на настоящем компьютере)
   ============================================================ */
void wifiw_draw(int x, int y, int w, int h)
{
    (void)h;
    if (wlan_ui(0, x, y, w) || !machine_is_virtual()) return;       /* настоящая карта (или wifi sim): wlan.c */
    {                                               /* как Runix выходит в интернет — видно всегда */
        char s[64], ips[16];
        u8 mac[6]; u32 ip = 0, gw, mask, dns;
        if (net_up()) { net_info(mac, &ip, &gw, &mask, &dns); ip_to_str(ip, ips); }
        gfx_text(x + 6, y + 104, T("Internet:"), BLACK);
        if (net_up()) { ksprintf(s, "%s, %s", T("works"), ips); gfx_text(x + 98, y + 104, s, GREEN); }
        else gfx_text(x + 98, y + 104, T("no network"), RED);
        gfx_text(x + 200, y + 122, T("Runix uses the Wi-Fi of the Mac"), DARKGRAY);
    }
    if (wifi_count < 0) {                           /* помощник на Mac не отвечает — подсказать */
        gfx_text(x + 6, y + 4, T("Wi-Fi networks of the Mac: unknown"), DARKGRAY);
        gfx_text(x + 6, y + 22, T("To see them, start the helper on the Mac:"), DARKGRAY);
        gfx_text(x + 22, y + 36, "cd ~/Runix/c && ./repo.sh", BLUE);
        gfx_text(x + 6, y + 54, T("then press Refresh."), DARKGRAY);
    }
    else if (wifi_connected) {
        gfx_text(x + 6, y + 4, "Host is on:", DARKGRAY);
        gfx_text(x + 14 + gfx_tw(T("Host is on:")), y + 4, wifi_current.ssid, GREEN);   /* сразу за подписью (по-русски она длиннее) */
        wifi_draw_bars(x + w - 22, y + 3, wifi_current.rssi, 1);
    } else gfx_text(x + 6, y + 4, "The host has no Wi-Fi", RED);
    for (int i = 0; i < wifi_count && i < 7; i++) {
        struct wifi_net *n = &wifi_nets[i];
        int yy = y + 18 + i * 11;
        int me = wifi_connected && strcmp(n->ssid, wifi_current.ssid) == 0;
        if (me) gfx_rect(x + 2, yy - 1, w - 4, 10, YELLOW);
        wifi_draw_bars(x + 6, yy, n->rssi, 1);
        if (n->secure) {                            /* замочек */
            gfx_rect(x + 22, yy + 3, 5, 4, DARKGRAY);
            gfx_frame(x + 23, yy + 1, 3, 3, DARKGRAY);
        }
        char name[22];
        int l = strlen(n->ssid);
        if (l > 21) l = 21;
        memcpy(name, n->ssid, l);
        name[l] = 0;
        gfx_text(x + 32, yy, name, BLACK);
    }
    gfx_button(x + 6, y + 120, 64, 12, "Refresh", BLUE);
    gfx_text(x + 78, y + 122, "via the host", DARKGRAY);
}

void wifiw_click(int x, int y)
{
    if (wlan_ui(1, x, y, 0) || !machine_is_virtual()) return;
    if (x >= 6 && x < 70 && y >= 120 && y < 132) {
        wifi_refresh();
        desk_redraw();
        return;
    }
    int i = (y - 17) / 11;                          /* щелчок по сети — подключить к ней Mac */
    if (y >= 17 && i >= 0 && i < wifi_count && i < 7) {
        struct wifi_net *n = &wifi_nets[i];
        char pw[64], msg[96];
        pw[0] = 0;
        if (n->secure && !desk_prompt("Wi-Fi password", pw, 60)) return;
        ksprintf(msg, "%s: %s...", T("Connecting the Mac to"), n->ssid);
        notify(msg);
        desk_redraw(); desk_flush();
        int ok = wifi_join(n->ssid, pw, msg);
        memset(pw, 0, sizeof(pw));
        if (ok) { ksprintf(msg, "%s: %s", T("Connected"), n->ssid); wifi_refresh(); }
        notify(msg);
        desk_redraw();
    }
}
