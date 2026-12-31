/* ============================================================
   notepad.c — "Блокнот": текстовый редактор в окне (в модуле).

   Текст — один массив байт, строки разделены '\n'. Курсор и
   начало выделения — номера байт в этом массиве. Окно показывает
   кусок текста с строки top и столбца left (длинные строки
   уезжают вбок, как в настоящих редакторах).
     мышь: щелчок — курсор, протянуть — выделить
     стрелки, Home, End, PgUp, PgDn; Shift+стрелки — выделять
     Ctrl+A — всё, Ctrl+C / Ctrl+X / Ctrl+V — буфер обмена
     Ctrl+Z — отменить, Ctrl+F — найти, Ctrl+S — сохранить
   Текст — до 64 КБ.
   ============================================================ */
#include "runix.h"

#define MAXT (64 * 1024)
static char *const buf_a = (char *)KB_NOTEPAD, *const buf_b = (char *)(KB_NOTEPAD + 0x10000);   /* MAXT байт каждый, в памяти 52 МБ */
static char *text = buf_a, *undo_text = buf_b;     /* отмена: просто меняем буферы местами */
static int len, undo_len, undo_cur, cur, anchor = -1, top, left, rows = 10, cols = 30, modified;
static char path[FS_PATH_MAX], status[60], findq[40];
static int gutter;                                  /* ширина полосы номеров строк (у кода) */
static int lh = 10;
extern int doc_lossy;
static int opened;                                  /* последнее открытие удалось (а не «отмена» у пароля) */
static int locked, lossy, win_w, win_h;           /* (4.7) документ под паролем; часть знаков не показать; размер окна */

static int sel_from(void) { return anchor < 0 ? cur : anchor < cur ? anchor : cur; }
static int sel_to(void)   { return anchor < 0 ? cur : anchor > cur ? anchor : cur; }
static int has_sel(void)  { return anchor >= 0 && anchor != cur; }

static int line_start(int p) { while (p > 0 && text[p - 1] != '\n') p--; return p; }
static int line_end(int p)   { while (p < len && text[p] != '\n') p++; return p; }
static int line_of(int p)    { int l = 0; for (int i = 0; i < p; i++) if (text[i] == '\n') l++; return l; }
static int pos_of_line(int l)
{
    int p = 0;
    while (l > 0 && p < len) { if (text[p] == '\n') l--; p++; }
    return p;
}

static void snapshot(void) { memcpy(undo_text, text, len); undo_len = len; undo_cur = cur; }

static void del_range(int a, int b)
{
    if (b <= a) return;
    memmove(text + a, text + b, len - b);
    len -= b - a;
    cur = a;
    modified = 1;
}

static void del_sel(void) { if (has_sel()) del_range(sel_from(), sel_to()); anchor = -1; }

static void insert(const char *s, int n)
{
    if (len + n > MAXT) { ksprintf(status, "%s", T("The text is too big (64 KB)")); n = MAXT - len; }
    memmove(text + cur + n, text + cur, len - cur);
    memcpy(text + cur, s, n);
    len += n; cur += n;
    modified = 1;
}

/* Курсор — в видимой части окна */
static void follow(void)
{
    int l = line_of(cur), c = cur - line_start(cur);
    if (l < top) top = l;
    if (l >= top + rows) top = l - rows + 1;
    if (c < left) left = c;
    if (c >= left + cols) left = c - cols + 1;
}

const char *notepad_path(void) { return modified || locked ? "" : path; }
static int store(void) { return locked ? doc_lock_write(path, text, len, 0) : doc_write(path, text, len); }

/* Автосохранение: через 10 секунд после правки текст сам ложится на диск.
   У файла с именем — в сам файл; у нового (без имени) — в черновик /var/draft.txt,
   и при следующем открытии пустого Блокнота он вернётся. */
#define DRAFT "/var/draft.txt"
static u32 last_auto, edit_since;
static void autosave(void)
{
    if (!modified) return;
    if (!edit_since) edit_since = timer_ticks();
    if (timer_ticks() - edit_since < 10 * TIMER_HZ || timer_ticks() - last_auto < 10 * TIMER_HZ) return;
    last_auto = timer_ticks();
    edit_since = 0;
    if (path[0] && !lossy) { if (store()) { modified = 0; ksprintf(status, "%s", T("Saved automatically")); } }
    else if (!locked && fs_write_file(DRAFT, text, len)) ksprintf(status, "%s", T("Draft saved"));
}   /* для сеанса: только сохранённый файл */

void notepad_open(const char *p)
{
    int un = -1;
    opened = 0;
    if (p && p[0] && doc_locked(p)) {                       /* (4.7) под паролем: спросить (старый текст в окне пока цел) */
        char pw[42]; pw[0] = 0;
        const char *q = "Password of the document";
        while (un < 0) {
            desk_prompt_hide = 1;
            int go = desk_prompt(q, pw, 40);
            desk_prompt_hide = 0;
            if (!go) { wipe(pw, sizeof pw); return; }
            un = doc_unlock(p, pw, undo_text, MAXT);
            wipe(pw, sizeof pw);
            q = "Wrong password, try again";
        }
        memcpy(text, undo_text, un);
    }
    len = 0; cur = 0; anchor = -1; top = left = 0; modified = 0; status[0] = 0; locked = un >= 0; lossy = 0;
    if (p && p[0]) {
        ksprintf(path, "%s", p);
        int n = locked ? un : doc_read(p, text, MAXT);     /* Word, LibreOffice, RTF, простой текст */
        lossy = doc_lossy;
        if (n >= 0) len = n;
        else { ksprintf(status, "%s", n == -1 ? fs_error() : T(n == -2 ? "Could not read this document" : n == -4 ? "The text is too big (64 KB)" : "This file is not a text")); path[0] = 0; }   /* имя забыть: не записать поверх */
        if (lossy) ksprintf(status, "%s", T("Some signs can not be shown"));
        for (int i = 0; i < len; i++) if (text[i] == '\r') text[i] = ' ';
    } else {
        path[0] = 0;
        int n = fs_read_file(DRAFT, text, MAXT);          /* прошлый несохранённый текст */
        if (n > 0) { len = n; modified = 1; ksprintf(status, "%s", T("Unsaved text restored")); }
    }
    opened = 1;
    edit_since = 0;
    snapshot();
    desk_open(APP_NOTEPAD);
    desk_redraw();
}

static void save(void)
{
    if (!path[0] || lossy) {                             /* часть знаков пропала бы — спросить имя, оригинал сам не трогаем */
        char n[FS_PATH_MAX];
        ksprintf(n, "%s", path[0] ? path : "note.txt");
        if (!desk_prompt("Save as (file name)", n, path[0] ? FS_PATH_MAX - 2 : 38)) return;
        lossy = 0;
        if (n[0] == '/') ksprintf(path, "%s", n);
        else ksprintf(path, "%s%s%s", fs_cwd(), strcmp(fs_cwd(), "/") ? "/" : "", n);
    }
    if (store()) { modified = 0; ksprintf(status, "%s", T("Saved")); u32 sz; if (fs_stat(DRAFT, &sz) == 1) fs_remove(DRAFT); }
    else ksprintf(status, "%s", fs_error());
}

/* (4.7) Ctrl+L или кнопка внизу: закрыть документ паролем, а закрытый — открыть насовсем */
static void lock_click(void)
{
    char a[42], b[42]; a[0] = b[0] = 0;
    if (locked) {
        if (!desk_confirm("Remove the password?")) return;
        locked = 0;
        if (store()) { modified = 0; ksprintf(status, "%s", T("The password is removed")); }
        else { locked = 1; ksprintf(status, "%s", fs_error()); }
        return;
    }
    if (!path[0] || lossy) save();
    if (!path[0] || lossy) return;
    desk_prompt_hide = 1;
    int go = desk_prompt("New password (do not forget it!)", a, 40) && desk_prompt("The same password again", b, 40);
    desk_prompt_hide = 0;
    if (go && strcmp(a, b)) ksprintf(status, "%s", T("The passwords are different"));
    else if (go) {
        if (doc_lock_write(path, text, len, a)) { u32 sz; locked = 1; modified = 0; ksprintf(status, "%s", T("Closed with a password")); if (fs_stat(DRAFT, &sz) == 1) fs_remove(DRAFT); }
        else ksprintf(status, "%s", fs_error());
    }
    wipe(a, sizeof a); wipe(b, sizeof b);
}

/* ------------------------------------------------------------
   Редактор кода: для файлов .c, .h и .bas — номера строк и
   подсветка: слова языка синим, строки "..." красным,
   комментарии зелёным, числа фиолетовым, #include коричневым.
   ------------------------------------------------------------ */
static int code_lang(void)                          /* 0 — текст, 1 — C, 2 — BASIC */
{
    int l = strlen(path);
    if (l > 2 && (!strcmp(path + l - 2, ".c") || !strcmp(path + l - 2, ".h"))) return 1;
    if (l > 4 && (!strcmp(path + l - 4, ".bas") || !strcmp(path + l - 4, ".BAS"))) return 2;
    return 0;
}
static const char *kw_c[] = { "int", "char", "void", "return", "if", "else", "for", "while", "do", "switch", "case",
    "break", "continue", "struct", "static", "const", "unsigned", "signed", "sizeof", "typedef", "enum", "default",
    "goto", "long", "short", "u8", "u16", "u32", "u64", "float", "double", "volatile", "extern", "inline", 0 };
static const char *kw_bas[] = { "PRINT", "INPUT", "IF", "THEN", "ELSE", "GOTO", "GOSUB", "RETURN", "FOR", "TO", "STEP",
    "NEXT", "LET", "END", "DIM", "WHILE", "WEND", "PLAY", "CLS", "COLOR", "BEEP", "RND", "AND", "OR", "NOT", "REM",
    "SLEEP", "LOCATE", "INKEY", "STOP", "DO", "LOOP", "UNTIL", 0 };
static int is_word(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$'; }
static u8 colors[512];
/* раскрасить строку [p, e); in_comment — внутри многострочного комментария (C) */
static void color_line(int p, int e, int lang, int *in_comment)
{
    int n = e - p > 511 ? 511 : e - p;
    for (int i = 0; i < n; ) {
        const char *t = text + p + i;
        if (*in_comment) {
            colors[i] = GREEN;
            if (t[0] == '*' && i + 1 < n && t[1] == '/') { colors[i + 1] = GREEN; i += 2; *in_comment = 0; continue; }
            i++; continue;
        }
        if ((lang == 1 && t[0] == '/' && i + 1 < n && t[1] == '/') || (lang == 2 && t[0] == '\'')) {
            while (i < n) colors[i++] = GREEN;
            break;
        }
        if (lang == 1 && t[0] == '/' && i + 1 < n && t[1] == '*') { *in_comment = 1; colors[i] = colors[i + 1] = GREEN; i += 2; continue; }
        if (lang == 1 && t[0] == '#') { while (i < n && text[p + i] != ' ') colors[i++] = BROWN; continue; }
        if (t[0] == '"' || (lang == 1 && t[0] == '\'')) {
            char q = t[0];
            colors[i++] = RED;
            while (i < n && text[p + i] != q) { if (text[p + i] == '\\' && i + 1 < n) colors[i++] = RED; colors[i++] = RED; }
            if (i < n) colors[i++] = RED;
            continue;
        }
        if (is_word((u8)t[0]) && (i == 0 || !is_word((u8)t[-1]))) {
            int l = 0;
            while (i + l < n && is_word((u8)t[l])) l++;
            u8 c = BLACK;
            if (t[0] >= '0' && t[0] <= '9') c = MAGENTA;
            else {
                const char **kw = lang == 1 ? kw_c : kw_bas;
                for (int k = 0; kw[k]; k++) {
                    int kl = strlen(kw[k]), ok = kl == l;
                    for (int j = 0; ok && j < l; j++) {
                        int a = (u8)t[j], b = (u8)kw[k][j];
                        if (lang == 2 && a >= 'a' && a <= 'z') a -= 32;   /* BASIC: print = PRINT */
                        if (a != b) ok = 0;
                    }
                    if (ok) { c = BLUE; break; }
                }
                if (lang == 2 && c == BLUE && l == 3 && (t[0] | 32) == 'r' && (t[1] | 32) == 'e' && (t[2] | 32) == 'm') {
                    while (i < n) colors[i++] = GREEN;      /* REM — комментарий до конца строки */
                    break;
                }
            }
            for (int j = 0; j < l; j++) colors[i + j] = c;
            i += l;
            continue;
        }
        colors[i++] = BLACK;
    }
}

static void notepad_draw_inner(int x, int y, int w, int h);
/* ---------- (с 3.1) оформление, как в Markdown: **жирный**, *курсив*, # заголовок ----------
   Только у документов (.docx .rtf .odt .md): метки видны бледно, текст — с оформлением.
   Ctrl+B — жирный, Ctrl+K — курсив, Ctrl+E — заголовок (у выделения или у курсора). */
static int rich(void)
{
    int l = strlen(path);
    static const char *ext[] = { ".docx", ".rtf", ".odt", ".md", 0 };
    for (int i = 0; ext[i]; i++) { int e = strlen(ext[i]); if (l > e && !strcmp(path + l - e, ext[i])) return 1; }
    return 0;
}
/* стили букв строки [p, e): бит 1 — жирный, 2 — курсив, 4 — заголовок, 8 — метка */
static void rich_line(int p, int e, u8 *st, int max)
{
    int b = 0, it = 0, head = 0, k = 0;
    if (e - p >= 2 && text[p] == '#') { head = 4; while (p + k < e && text[p + k] == '#' && k < max) st[k++] = 8; if (p + k < e && text[p + k] == ' ' && k < max) st[k++] = 8; }
    for (int i = p + k; i < e && i - p < max; i++) {
        int j = i - p;
        if (text[i] == '*' && i + 1 < e && text[i + 1] == '*') { st[j] = 8; if (j + 1 < max) st[j + 1] = 8; b ^= 1; i++; continue; }
        if (text[i] == '*') { st[j] = 8; it ^= 2; continue; }
        st[j] = b | it | head;
    }
}
static void rich_char(int px, int py, char ch, int s, int big)
{
    u8 c = s & 8 ? LIGHTGRAY : s & 4 ? BLUE : BLACK;
    if (s & 2) {                                    /* курсив: строки буквы сдвинуты, верх — правее */
        const u8 *g = glyph8((u8)ch);
        int hh = big ? 16 : 8;
        for (int r = 0; r < hh; r++) {
            u8 bits = g[big ? r / 2 : r];
            int sh = (hh - 1 - r) * 2 / hh;
            for (int col = 0; col < 8; col++) if (bits & (0x80 >> col)) { gfx_pixel(px + col + sh, py + r, c); if (s & 5) gfx_pixel(px + col + sh + 1, py + r, c); }
        }
        return;
    }
    if (big) gfx_char16(px, py, ch, c); else gfx_char(px, py, ch, c);
    if (s & 5) { if (big) gfx_char16(px + 1, py, ch, c); else gfx_char(px + 1, py, ch, c); }   /* жирный и заголовок: второй раз со сдвигом */
}
/* обернуть выделение (или вставить пару) метками m */
static void rich_wrap(const char *m)
{
    int ml = strlen(m);
    snapshot();
    if (has_sel()) {
        int a = sel_from(), b = sel_to();
        cur = b; insert(m, ml);
        cur = a; insert(m, ml);
        cur = b + 2 * ml; anchor = -1;
    } else { insert(m, ml); insert(m, ml); cur -= ml; }
}
static void rich_heading(void)
{
    snapshot();
    int ls = line_start(cur), c = cur;
    if (text[ls] == '#') { int n = 0; while (ls + n < len && (text[ls + n] == '#' || text[ls + n] == ' ') && n < 4) n++; del_range(ls, ls + n); cur = c - n < ls ? ls : c - n; }
    else { cur = ls; insert("# ", 2); cur = c + 2; }
}

void notepad_draw(int x, int y, int w, int h)
{
    sysfont_mono = 1;                           /* текст и код — моноширинным шрифтом */
    notepad_draw_inner(x, y, w, h);
    sysfont_mono = 0;
}
static void notepad_draw_inner(int x, int y, int w, int h)
{
    win_w = w; win_h = h;
    int big = fs_setting_get(SET_BIGFONT);
    int lang = code_lang(), gw = lang ? 32 : 0;     /* у кода — номера строк слева */
    gutter = gw;
    lh = big ? 17 : 10;
    cols = (w - 12 - gw) / 8; rows = (h - 14) / lh;
    if (rows < 1) rows = 1;
    follow();
    gfx_rect(x, y, w, h - 12, WHITE);
    if (gw) gfx_rect(x, y, gw - 2, h - 12, LIGHTGRAY);
    int p = pos_of_line(top), sf = sel_from(), st = sel_to(), sel = has_sel();
    int in_comment = 0;
    if (lang == 1)                                  /* не внутри ли комментария начало экрана? */
        for (int i = 0; i + 1 < p; i++) {
            if (!in_comment && text[i] == '/' && text[i + 1] == '*') { in_comment = 1; i++; }
            else if (in_comment && text[i] == '*' && text[i + 1] == '/') { in_comment = 0; i++; }
        }
    int rt = rich() && !lang;
    static u8 rst[512];
    for (int r = 0; r < rows && p <= len; r++) {
        int e = line_end(p);
        if (rt) { memset(rst, 0, sizeof(rst)); rich_line(p, e, rst, 512); }
        if (lang) {
            color_line(p, e, lang, &in_comment);
            char ln[8];
            ksprintf(ln, "%3d", top + r + 1);
            gfx_text(x + 2, y + 2 + r * lh, ln, DARKGRAY);
        }
        for (int c = left; c < left + cols; c++) {
            int i = p + c;
            int px = x + 4 + gw + (c - left) * 8, py = y + 2 + r * lh;
            u8 fg = lang && c < 511 ? colors[c] : BLACK;
            if (i < e && sel && i >= sf && i < st) gfx_rect(px, py - 1, 8, lh, LIGHTCYAN);
            int sm = i < e && !lang && !(rt && c < 512 && rst[c]) ? smile_at(text, i, e) : -1;
            if (sm >= 0) { smile_draw(px + 3, py + (big ? 3 : 0), sm, 1); if (i + 1 == cur) gfx_rect(px + 8, py - 1, 2, lh, RED); c++; }   /* (4.7) смайлик занимает две клетки */
            else if (i < e && (u8)text[i] > ' ') {
                if (rt && c < 512 && rst[c]) rich_char(px, py, text[i], rst[c], big);
                else if (big) gfx_char16(px, py, text[i], fg); else gfx_char(px, py, text[i], fg);
            }
            if (i == cur && i <= e) gfx_rect(px, py - 1, 2, lh, RED);        /* курсор */
        }
        if (e >= len) break;
        p = e + 1;
    }
    char s[100];
    const char *nm = path[0] ? path : T("(new text)");
    ksprintf(s, "%s%s  %s %d:%d  %s", modified ? "*" : "", nm, T("line"), line_of(cur) + 1, cur - line_start(cur) + 1, status[0] ? status : rt ? "^B bold ^K italic ^E heading ^S" : "^S ^F ^Z ^C ^V");
    if (!path[0] && status[0] && !len) ksprintf(s, "%s", status);        /* не открылось: причина целиком */
    s[w > 96 ? (w - 80) / 8 : 1] = 0;
    gfx_text(x + 4, y + h - 10, s, status[0] ? BLUE : DARKGRAY);
    gfx_button(x + w - 70, y + h - 12, 60, 12, T("Password"), locked ? GREEN : DARKGRAY);
}

/* Точка окна -> место в тексте */
static int point_to_pos(int x, int y)
{
    int l = top + (y - 2) / lh, c = left + (x - gutter - 4 + 4) / 8;
    if (l < 0) l = 0;
    int p = pos_of_line(l), e = line_end(p);
    if (c < 0) c = 0;
    return p + c > e ? e : p + c;
}

void notepad_click(int x, int y)
{
    if (y >= win_h - 12) { if (x >= win_w - 70 && x < win_w - 10) { lock_click(); desk_redraw(); } return; }
    cur = point_to_pos(x, y);
    anchor = cur;                                       /* начало возможного выделения мышью */
    status[0] = 0;
    desk_redraw();
}

void notepad_drag(int x, int y) { cur = point_to_pos(x, y); desk_redraw(); }

static void find_next(void)
{
    int n = strlen(findq);
    if (!n) return;
    for (int pass = 0; pass < 2; pass++)
        for (int i = pass ? 0 : cur + 1; i + n <= len; i++) {
            int k = 0;
            while (k < n) {
                int a = (u8)text[i + k], b = (u8)findq[k];
                if (a >= 'A' && a <= 'Z') a += 32;
                if (b >= 'A' && b <= 'Z') b += 32;
                if (a != b) break;
                k++;
            }
            if (k == n) { anchor = i; cur = i + n; return; }
        }
    ksprintf(status, "%s: %s", T("Not found"), findq);
}

int notepad_key(int k)
{
    int shift = k >= 0x90 && k <= 0x95;
    int base = shift ? k & ~0x10 : k;
    if (base >= KEY_UP && base <= KEY_END) {            /* движение */
        if (shift && anchor < 0) anchor = cur;
        if (!shift) anchor = -1;
        int col = cur - line_start(cur);
        if (base == KEY_LEFT && cur > 0) cur--;
        if (base == KEY_RIGHT && cur < len) cur++;
        if (base == KEY_HOME) cur = line_start(cur);
        if (base == KEY_END) cur = line_end(cur);
        if (base == KEY_UP && line_start(cur) > 0) { int p = line_start(line_start(cur) - 1); cur = p + col > line_end(p) ? line_end(p) : p + col; }
        if (base == KEY_DOWN && line_end(cur) < len) { int p = line_end(cur) + 1; cur = p + col > line_end(p) ? line_end(p) : p + col; }
        desk_redraw();
        return 1;
    }
    status[0] = 0;
    switch (k) {
    case KEY_PGDN: case KEY_PGUP: {
        int l = line_of(cur) + (k == KEY_PGDN ? rows - 1 : -(rows - 1));
        if (l < 0) l = 0;
        cur = pos_of_line(l); anchor = -1;
        break;
    }
    case 1: anchor = 0; cur = len; break;                                  /* Ctrl+A */
    case 3: if (has_sel()) clip_set(text + sel_from(), sel_to() - sel_from()); break;   /* Ctrl+C */
    case 24: if (has_sel()) { snapshot(); clip_set(text + sel_from(), sel_to() - sel_from()); del_sel(); } break;   /* Ctrl+X */
    case 22: { int n; const char *c = clip_text(&n); snapshot(); del_sel(); insert(c, n); break; }   /* Ctrl+V */
    case 26: {                                                              /* Ctrl+Z */
        char *t = text; text = undo_text; undo_text = t;
        int tl = len, tc = cur;
        len = undo_len; cur = undo_cur > undo_len ? undo_len : undo_cur;
        undo_len = tl; undo_cur = tc;
        anchor = -1; modified = 1;
        break;
    }
    case 28: if (opened) lock_click(); break;                               /* из меню Файлов */
    case 12: lock_click(); break;                                          /* Ctrl+L — пароль */
    case 19: save(); break;                                                 /* Ctrl+S */
    case 6: if (desk_prompt("Find", findq, 38)) find_next(); break;         /* Ctrl+F */
    case 7: find_next(); break;                                             /* Ctrl+G — дальше */
    case 2:  if (rich()) rich_wrap("**"); break;                            /* Ctrl+B — жирный (документы) */
    case 11: if (rich()) rich_wrap("*"); break;                             /* Ctrl+K — курсив */
    case 5:  if (rich()) rich_heading(); break;                             /* Ctrl+E — заголовок */
    case 16: {                                                              /* Ctrl+P — печать (с 3.1) */
        const char *nm = path[0] ? path : "note.txt";
        for (const char *q = path; *q; q++) if (*q == '/') nm = q + 1;
        ksprintf(status, "%s", print_job(text, len, 0, nm) ? T("Printing - see the Printer window") : T("Not printed"));
        break;
    }
    case '\b':
        snapshot();
        if (has_sel()) del_sel(); else if (cur > 0) del_range(cur - 1, cur);
        break;
    case KEY_DELETE:
        snapshot();
        if (has_sel()) del_sel(); else if (cur < len) del_range(cur, cur + 1);
        break;
    case '\n': {                                   /* Enter; в коде — с тем же отступом */
        snapshot(); del_sel();
        int ls = line_start(cur), ind = 0;
        while (code_lang() && ind < 40 && ls + ind < cur && text[ls + ind] == ' ') ind++;
        insert("\n", 1);
        for (int i = 0; i < ind; i++) insert(" ", 1);
        break;
    }
    case '\t': snapshot(); del_sel(); insert("    ", 4); break;
    default:
        if ((k >= ' ' && k < 127) || letter_key(k)) {
            static int typing_since;                    /* отмена — для куска набора, а не для каждой буквы */
            if (!typing_since || has_sel()) snapshot();
            typing_since = 1;
            del_sel();
            char c = (char)k;
            insert(&c, 1);
            if (k == ' ') typing_since = 0;
        } else return 0;
    }
    autosave();
    desk_redraw();
    return 1;
}

int notepad_ask_close(void) { return modified; }
void notepad_tick(void) { char was = status[0]; autosave(); if (status[0] != was) desk_redraw(); }   /* стол: раз в секунду */
