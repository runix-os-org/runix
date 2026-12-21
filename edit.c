/* ============================================================
   edit.c — текстовый редактор (команда edit ИМЯ).

   Весь файл лежит в массиве text одной строкой символов,
   строки разделены символом '\n'. pos — где курсор.
   Вставка буквы: сдвигаем хвост вправо и пишем букву.

   Экран: строка 0 — заголовок, 1..23 — текст, 24 — подсказка.
   Слева — номера строк. Для файлов .c и .h — подсветка: слова
   языка, строки в кавычках, числа и комментарии своим цветом.

   Клавиши:
     Shift+стрелки  выделить      Ctrl+A  выделить всё
     Ctrl+C копировать  Ctrl+X вырезать  Ctrl+V вставить
     Ctrl+F найти       Ctrl+G найти дальше
     Ctrl+S сохранить   Esc выход
   ============================================================ */
#include "runix.h"

#define TEXT_ROWS 23
#define GUTTER 5                         /* место под номера строк */
#define TEXT_COLS (80 - GUTTER)
#define BAR (BLACK | (LIGHTGRAY << 4))   /* чёрным на сером */

static char *text = (char *)BIG(2);
static int  len, pos, top, left, dirty;
static int  anchor = -1;                 /* другой край выделения (-1 — его нет) */
static int  is_code;
static char find_text[40];
static const char *message;

/* Начало строки, в которой стоит позиция p */
static int line_start(int p)
{
    while (p > 0 && text[p - 1] != '\n') p--;
    return p;
}

/* Конец строки (позиция '\n' или конец текста) */
static int line_end(int p)
{
    while (p < len && text[p] != '\n') p++;
    return p;
}

static void insert(char c)
{
    if (len >= FILE_MAX) { message = "File is full (256 KB)."; return; }
    memmove(text + pos + 1, text + pos, len - pos);
    text[pos++] = c;
    len++;
    dirty = 1;
}

static void delete_range(int a, int b)
{
    if (a < 0) a = 0;
    if (b > len) b = len;
    if (a >= b) return;
    memmove(text + a, text + b, len - b);
    len -= b - a;
    dirty = 1;
}

/* Выделение: от sel_a до sel_b (0 — выделения нет) */
static int selection(int *a, int *b)
{
    if (anchor < 0 || anchor == pos) return 0;
    *a = anchor < pos ? anchor : pos;
    *b = anchor < pos ? pos : anchor;
    return 1;
}

static int delete_selection(void)
{
    int a, b;
    if (!selection(&a, &b)) return 0;
    delete_range(a, b);
    pos = a;
    anchor = -1;
    return 1;
}

static void move_vertical(int down)
{
    int start = line_start(pos), column = pos - start;
    int target;
    if (down) {
        int end = line_end(pos);
        if (end >= len) return;             /* это последняя строка */
        target = end + 1;
    } else {
        if (start == 0) return;             /* это первая строка */
        target = line_start(start - 1);
    }
    int target_len = line_end(target) - target;
    pos = target + (column < target_len ? column : target_len);
}

/* Строка таблички: текст s с позиции x цветом attr */
static void bar_text(int x, int y, const char *s, u8 attr)
{
    while (*s && x < 80) screen_put(x++, y, *s++, attr);
}

/* ---------------- подсветка C ---------------- */
static int ident_char(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

static int keyword(const char *s, int n)
{
    static const char *words[] = { "int", "char", "void", "if", "else", "for", "while", "do", "return",
        "struct", "static", "const", "unsigned", "signed", "short", "long", "break", "continue", "switch",
        "case", "default", "sizeof", "typedef", "enum", "union", "extern", "volatile", "goto", "float",
        "double", "u8", "u16", "u32", "inline", 0 };
    for (int i = 0; words[i]; i++)
        if ((int)strlen(words[i]) == n && memcmp(words[i], s, n) == 0) return 1;
    return 0;
}

static void draw(const char *name)
{
    /* где курсор: строка и колонка */
    int line = 0, column = 0;
    for (int i = 0; i < pos; i++) {
        if (text[i] == '\n') { line++; column = 0; }
        else column++;
    }
    if (line < top) top = line;
    if (line >= top + TEXT_ROWS) top = line - TEXT_ROWS + 1;
    if (column < left) left = column;
    if (column >= left + TEXT_COLS) left = column - TEXT_COLS + 1;

    for (int y = 1; y <= TEXT_ROWS; y++) {
        for (int x = 0; x < 80; x++) screen_put(x, y, ' ', LIGHTGRAY);
        screen_put(GUTTER - 1, y, (char)0xB3, DARKGRAY);          /* черта │ */
    }
    int sa = -1, sb = -1;
    selection(&sa, &sb);

    /* один проход по тексту: считаем строки и состояние подсветки */
    int l = 0, c = 0;
    int block = 0, line_comment = 0, string = 0, kw_left = 0, num = 0, pre = 0;
    for (int i = 0; i <= len; i++) {
        if (c == 0 && l >= top && l < top + TEXT_ROWS) {           /* номер строки */
            char n[8];
            ksprintf(n, "%4d", l + 1);
            bar_text(0, l - top + 1, n, l == line ? WHITE : DARKGRAY);
        }
        if (i == len) break;
        char ch = text[i];
        if (ch == '\n') { l++; c = 0; line_comment = string = kw_left = num = pre = 0; if (l >= top + TEXT_ROWS) break; continue; }
        u8 color = LIGHTGRAY;
        if (is_code) {
            if (block) { color = GREEN; if (ch == '/' && i > 0 && text[i - 1] == '*' && block == 2) block = 0; else block = 2; }
            else if (line_comment) color = GREEN;
            else if (string) {
                color = LIGHTRED;
                if (ch == '\\' && i + 1 < len) string |= 0x100;       /* следующая буква — как есть */
                else if (string & 0x100) string &= 0xFF;
                else if (ch == (string & 0xFF)) string = 0;
            }
            else if (ch == '/' && i + 1 < len && text[i + 1] == '*') { block = 1; color = GREEN; }
            else if (ch == '/' && i + 1 < len && text[i + 1] == '/') { line_comment = 1; color = GREEN; }
            else if (ch == '"' || ch == '\'') { string = ch; color = LIGHTRED; }
            else if (pre) color = PINK;
            else if (ch == '#' && c == 0) { pre = 1; color = PINK; }
            else if (kw_left) { color = YELLOW; kw_left--; }
            else if (num && ident_char(ch)) color = LIGHTCYAN;
            else {
                num = 0;
                int word_start = ident_char(ch) && (i == 0 || !ident_char(text[i - 1]));
                if (word_start && ch >= '0' && ch <= '9') { num = 1; color = LIGHTCYAN; }
                else if (word_start) {
                    int n = 0;
                    while (i + n < len && ident_char(text[i + n])) n++;
                    if (keyword(text + i, n)) { color = YELLOW; kw_left = n - 1; }
                }
            }
        }
        if (i >= sa && i < sb) color = WHITE | (BLUE << 4);        /* выделение */
        if (l >= top && c >= left && c < left + TEXT_COLS)
            screen_put(GUTTER + c - left, l - top + 1, ch, color);
        c++;
    }

    /* заголовок и подсказка */
    for (int x = 0; x < 80; x++) { screen_put(x, 0, ' ', BAR); screen_put(x, 24, ' ', BAR); }
    bar_text(1, 0, "EDIT: ", BAR);
    bar_text(7, 0, name, BAR);
    if (dirty) bar_text(8 + strlen(name), 0, "(modified)", BAR);
    if (is_code) bar_text(70, 0, "C code", BAR);
    bar_text(1, 24, message ? message : "^S save ^F find ^G next ^C copy ^X cut ^V paste Esc", BAR);

    char info[40];
    ksprintf(info, "Ln %d Col %d", line + 1, column + 1);
    bar_text(66, 24, info, BAR);

    screen_cursor(GUTTER + column - left, line - top + 1);
}

static void save(const char *path)
{
    if (fs_write_file(path, text, len)) { dirty = 0; message = "Saved."; }
    else message = fs_error();
}

/* ---------------- поиск ---------------- */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static void find_next(void)
{
    int n = strlen(find_text);
    if (!n) { message = "Nothing to find: press Ctrl+F first."; return; }
    for (int step = 1; step <= len; step++) {               /* с места после курсора, по кругу */
        int i = (pos + step - (anchor >= 0 && anchor < pos ? n : 0) + len) % (len ? len : 1);
        if (i + n > len) continue;
        int k = 0;
        while (k < n && lower(text[i + k]) == lower(find_text[k])) k++;
        if (k == n) { anchor = i; pos = i + n; message = "Found. Ctrl+G - next."; return; }
    }
    message = "Not found.";
}

static void ask_find(const char *name)
{
    static char prompt[60];
    char t[40];
    int n = 0;
    t[0] = 0;
    for (;;) {
        ksprintf(prompt, "Find: %s_   (Enter - search, Esc - cancel)", t);
        message = prompt;
        draw(name);
        int k = getkey();
        if (k == KEY_ESC) { message = 0; return; }
        if (k == '\n') break;
        if (k == '\b') { if (n) t[--n] = 0; continue; }
        if (((k >= ' ' && k < 127) || cyr_index(k) >= 0) && n < 30) { t[n++] = k; t[n] = 0; }
    }
    if (n) memcpy(find_text, t, n + 1);
    find_next();
}

/* Открыть файл в редакторе (нет файла — начнём пустой) */
void edit_file(const char *path)
{
    const char *name = path;
    len = fs_read_file(path, text, FILE_MAX);
    if (len < 0) len = 0;
    pos = top = left = dirty = 0;
    anchor = -1;
    message = 0;
    int pl = strlen(path);
    is_code = pl > 2 && path[pl - 2] == '.' && (path[pl - 1] == 'c' || path[pl - 1] == 'h');

    for (;;) {
        draw(name);
        int k = getkey();
        message = 0;

        /* движение: с Shift — выделяет, без — снимает выделение */
        if (k >= KEY_UP && k <= (KEY_PGDN | KEY_SHIFT) && k != KEY_DELETE) {
            int shift = (k & KEY_SHIFT) != 0;
            k &= ~KEY_SHIFT;
            if (shift && anchor < 0) anchor = pos;
            if (!shift) anchor = -1;
            if (k == KEY_LEFT)  { if (pos > 0) pos--; }
            if (k == KEY_RIGHT) { if (pos < len) pos++; }
            if (k == KEY_UP)    move_vertical(0);
            if (k == KEY_DOWN)  move_vertical(1);
            if (k == KEY_HOME)  pos = line_start(pos);
            if (k == KEY_END)   pos = line_end(pos);
            if (k == KEY_PGUP)  for (int i = 0; i < TEXT_ROWS - 1; i++) move_vertical(0);
            if (k == KEY_PGDN)  for (int i = 0; i < TEXT_ROWS - 1; i++) move_vertical(1);
            continue;
        }
        if (k == KEY_WHEEL_UP || k == KEY_WHEEL_DOWN) {          /* колесо: три строки */
            for (int i = 0; i < 3; i++) move_vertical(k == KEY_WHEEL_DOWN);
            anchor = -1;
            continue;
        }
        if (k == KEY_ESC) {
            if (!dirty) break;
            message = "Save changes? (Y/N)";
            draw(name);
            int a = getkey();
            if (a == 'y' || a == 'Y') { save(path); break; }
            if (a == 'n' || a == 'N') break;
            message = 0;
        }
        else if (k == 19) save(path);                    /* Ctrl+S */
        else if (k == 6) ask_find(name);                 /* Ctrl+F */
        else if (k == 7) find_next();                    /* Ctrl+G */
        else if (k == 1) { anchor = 0; pos = len; }      /* Ctrl+A */
        else if (k == 3 || k == 24) {                    /* Ctrl+C, Ctrl+X */
            int a, b;
            if (!selection(&a, &b)) {                    /* нет выделения — вся строка */
                a = line_start(pos); b = line_end(pos);
                if (b < len) b++;
                anchor = a; pos = b;
            }
            clip_set(text + a, b - a);
            if (k == 24) { delete_selection(); message = "Cut."; }
            else message = "Copied.";
        }
        else if (k == 22) {                              /* Ctrl+V */
            int n;
            const char *c = clip_text(&n);
            delete_selection();
            for (int i = 0; i < n; i++) if (c[i] != '\r') insert(c[i]);
            if (!n) message = "The clipboard is empty.";
        }
        else if (k == '\n') { delete_selection(); insert('\n'); }
        else if (k == '\b') { if (!delete_selection() && pos > 0) { pos--; delete_range(pos, pos + 1); } }
        else if (k == KEY_DELETE) { if (!delete_selection()) delete_range(pos, pos + 1); }
        else if (k == '\t') { delete_selection(); for (int i = 0; i < 4; i++) insert(' '); }
        else if ((k >= ' ' && k < 127) || cyr_index(k) >= 0) { delete_selection(); insert((char)k); }
        if (k != 3 && k != 6 && k != 7 && k != 1) anchor = -1;
    }
    screen_clear();
}
