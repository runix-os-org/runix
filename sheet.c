/* ============================================================
   sheet.c — "Таблица" (как Excel), в модуле /sys/ext.bin.

   Клетки A1..Z50. В клетке — число, текст или формула (начинается
   с "="): =A1+B2*2, =SUM(A1:A5), =AVG(B1:B9), =MIN(..), =MAX(..),
   (с 3.0) =AVERAGE(..), =COUNT(..), =IF(A1>10; 1; 0),
   а ещё всё, что умеет Калькулятор (sqrt, sin, ^ ...).
   Как считаем: в формуле заменяем ссылки на клетки и SUM(...) на
   числа, а получившееся выражение отдаём калькулятору (calc_eval).
     стрелки — ходить, Enter — изменить клетку, Del — стереть,
     Ctrl+S — сохранить (.sheet, и ещё .csv со значениями для Excel)
   ============================================================ */
#include "runix.h"

#define COLS 26
#define ROWS 50
#define CL 40
/* (4.7) в свободном конце KBUF, сразу за extras.c: переменным модуля тесно */
static char (*const cell)[COLS][CL] = (char (*)[COLS][CL])(KBUF + 0x3C2C00);
#define CELL_BYTES (ROWS * COLS * CL)
_Static_assert(0x3C2C00 + CELL_BYTES <= 0x3D0000, "sheet: memory");
static int cr, cc, top, left, vis_rows = 10, vis_cols = 6, modified;
static char path[FS_PATH_MAX], msg[60];
static int depth;

static int is_letter(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

/* Ссылка "B12" -> строка 11, столбец 1. Сколько букв заняла (0 — не ссылка) */
static int ref(const char *s, int *r, int *c)
{
    if (!is_letter(s[0]) || !(s[1] >= '0' && s[1] <= '9')) return 0;
    int n = 1, v = 0;
    while (s[n] >= '0' && s[n] <= '9' && n < 4) v = v * 10 + s[n++] - '0';
    if (v < 1 || v > ROWS) return 0;
    *c = up(s[0]) - 'A'; *r = v - 1;
    return n;
}

static int value(int r, int c, double *out);

/* Число -> текст (как в калькуляторе) */
static void num_text(double v, char *o)
{
    int neg = v < 0;
    if (neg) v = -v;
    if (v > 2000000000.0) { ksprintf(o, "%s#BIG", neg ? "-" : ""); return; }
    int ip = (int)v;
    int frac = (int)((v - ip) * 1000000 + 0.5);
    if (frac >= 1000000) { ip++; frac -= 1000000; }
    if (frac) {
        char f[8];
        ksprintf(f, "%06d", frac);
        int k = 5;
        while (k > 0 && f[k] == '0') f[k--] = 0;
        ksprintf(o, "%s%d.%s", neg ? "-" : "", ip, f);
    } else ksprintf(o, "%s%d", neg ? "-" : "", ip);
}

static int expand(const char *f, char *out, int max);
static int num_of(const char *s, double *out);
/* кусок формулы (len букв) -> число */
static int eval_part(const char *s, int len, double *v)
{
    char f[256], e[256], res[48];
    const char *err;
    if (len > 255) return 0;
    memcpy(f, s, len); f[len] = 0;
    if (depth > 20) return 0;
    depth++;
    expand(f, e, 256);
    int ok = calc_eval(e, res, &err);
    depth--;
    return ok && num_of(res, v);
}
/* (с 3.0) IF(условие; да; нет): p — на "IF(". Сколько букв занято; 0 — не вышло */
static int do_if(const char *p, double *v)
{
    const char *a = p + 3, *cm[2] = { 0, 0 };
    int d = 0, k = 0;
    const char *q = a;
    for (; *q; q++) {
        if (*q == '(') d++;
        else if (*q == ')') { if (!d) break; d--; }
        else if ((*q == ',' || *q == ';') && !d && k < 2) cm[k++] = q;
    }
    if (*q != ')' || k < 2) return 0;
    const char *op = 0; int ol = 0;                             /* сравнение в условии */
    for (const char *t = a; t < cm[0]; t++)
        if (*t == '<' || *t == '>' || *t == '=') { op = t; ol = (t[1] == '=' || (t[0] == '<' && t[1] == '>')) ? 2 : 1; break; }
    double x, y = 0;
    int yes;
    if (op) {
        if (!eval_part(a, op - a, &x) || !eval_part(op + ol, cm[0] - op - ol, &y)) return 0;
        yes = ol == 2 ? (op[0] == '<' && op[1] == '>' ? x != y : op[0] == '<' ? x <= y : x >= y)
                      : (op[0] == '<' ? x < y : op[0] == '>' ? x > y : x == y);
    } else { if (!eval_part(a, cm[0] - a, &x)) return 0; yes = x != 0; }
    if (!(yes ? eval_part(cm[0] + 1, cm[1] - cm[0] - 1, v) : eval_part(cm[1] + 1, q - cm[1] - 1, v))) return 0;
    return q + 1 - p;
}

/* Формулу -> выражение для калькулятора: ссылки и SUM(...) — числами */
static int expand(const char *f, char *out, int max)
{
    int n = 0;
    for (const char *p = f; *p && n < max - 40; ) {
        int fn = 0, nl = 4;
        if (!memcmp(p, "SUM(", 4) || !memcmp(p, "sum(", 4)) fn = 1;
        else if (!memcmp(p, "AVG(", 4) || !memcmp(p, "avg(", 4)) fn = 2;
        else if (!memcmp(p, "AVERAGE(", 8) || !memcmp(p, "average(", 8)) { fn = 2; nl = 8; }
        else if (!memcmp(p, "COUNT(", 6) || !memcmp(p, "count(", 6)) { fn = 5; nl = 6; }
        else if (!memcmp(p, "MIN(", 4) || !memcmp(p, "min(", 4)) fn = 3;
        else if (!memcmp(p, "MAX(", 4) || !memcmp(p, "max(", 4)) fn = 4;
        if ((!memcmp(p, "IF(", 3) || !memcmp(p, "if(", 3)) && (p == f || !is_letter(p[-1]))) {
            double v; int used = do_if(p, &v);
            if (used) { char t[40]; num_text(v, t); ksprintf(out + n, "(%s)", t); n = strlen(out); p += used; continue; }
        }
        int r1, c1, r2, c2, l1, l2;
        if (fn && (l1 = ref(p + nl, &r1, &c1)) && p[nl + l1] == ':' && (l2 = ref(p + nl + 1 + l1, &r2, &c2)) && p[nl + 1 + l1 + l2] == ')') {
            double acc = 0, v;
            int cnt = 0;
            for (int r = r1; r <= r2; r++)
                for (int c = c1; c <= c2; c++) {
                    if (!value(r, c, &v)) continue;
                    if (cnt == 0 && fn >= 3) acc = v;
                    else if (fn == 3) { if (v < acc) acc = v; }
                    else if (fn == 4) { if (v > acc) acc = v; }
                    else acc += v;
                    cnt++;
                }
            if (fn == 2 && cnt) acc /= cnt;
            if (fn == 5) acc = cnt;
            char t[40];
            num_text(acc, t);
            ksprintf(out + n, "(%s)", t);
            n = strlen(out);
            p += nl + 2 + l1 + l2;
            continue;
        }
        int r, c, l;
        if ((p == f || !is_letter(p[-1])) && (l = ref(p, &r, &c)) && !is_letter(p[l])) {
            double v = 0;
            if (!value(r, c, &v)) v = 0;            /* пустая клетка — 0 */
            char t[40];
            num_text(v, t);
            ksprintf(out + n, "(%s)", t);
            n = strlen(out);
            p += l;
            continue;
        }
        out[n++] = *p++;
        out[n] = 0;
    }
    out[n] = 0;
    return 1;
}

static int num_of(const char *s, double *out)
{
    int neg = 0; double v = 0, d = 0;
    const char *p = s;
    if (*p == '-') { neg = 1; p++; }
    if (!(*p >= '0' && *p <= '9')) return 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0';
    if (*p == '.') { p++; double k = 0.1; while (*p >= '0' && *p <= '9') { d += (*p++ - '0') * k; k /= 10; } }
    if (*p) return 0;
    *out = neg ? -(v + d) : v + d;
    return 1;
}
/* Значение клетки как число. 0 — не число (текст, пусто, ошибка) */
static int value(int r, int c, double *out)
{
    const char *s = cell[r][c];
    if (!s[0]) return 0;
    if (s[0] == '=') {
        if (depth > 20) return 0;               /* клетки ссылаются по кругу */
        depth++;
        static char ex[8][256];
        char *e = ex[depth % 8];
        expand(s + 1, e, 256);
        char res[48];
        const char *err;
        int ok = calc_eval(e, res, &err);
        depth--;
        if (!ok) return 0;
        s = res;
        int neg = 0; double v = 0, d = 0;
        const char *p = s;
        if (*p == '-') { neg = 1; p++; }
        while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0';
        if (*p == '.') { p++; double k = 0.1; while (*p >= '0' && *p <= '9') { d += (*p++ - '0') * k; k /= 10; } }
        if (*p == 'e' || *p == 'E') return 0;   /* очень большие — не трогаем */
        *out = neg ? -(v + d) : v + d;
        return 1;
    }
    const char *p = s;
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    if (!(*p >= '0' && *p <= '9')) return 0;
    double v = 0, d = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0';
    if (*p == '.' || *p == ',') { p++; double k = 0.1; while (*p >= '0' && *p <= '9') { d += (*p++ - '0') * k; k /= 10; } }
    if (*p) return 0;
    *out = neg ? -(v + d) : v + d;
    return 1;
}

/* Что показать в клетке */
static void shown(int r, int c, char *out)
{
    const char *s = cell[r][c];
    if (s[0] != '=') { ksprintf(out, "%s", s); return; }
    double v;
    if (value(r, c, &v)) num_text(v, out);
    else ksprintf(out, "#ERR");
}

static void sheet_set(int r, int c, const char *v) { if (r >= 0 && r < ROWS && c >= 0 && c < COLS) ksprintf(cell[r][c], "%s", v); }
static int csv_read(const char *p)                      /* CSV: запятые или точки с запятой, "кавычки" */
{
    char *buf = (char *)0xC00000;
    int n = fs_read_file(p, buf, 0x100000 - 1);
    if (n < 0) return -1;
    buf[n] = 0;
    char sep = ',';
    for (int i = 0; i < n && buf[i] != '\n'; i++) if (buf[i] == ';') { sep = ';'; break; }
    int r = 0, c = 0, k = 0, q = 0, cells = 0;
    char v[CL];
    for (int i = 0; i <= n; i++) {
        char ch = buf[i];
        if (q) { if (ch == '"' && buf[i + 1] == '"') { if (k < CL - 1) v[k++] = '"'; i++; } else if (ch == '"') q = 0; else if (ch && k < CL - 1) v[k++] = ch; continue; }
        if (ch == '"') { q = 1; continue; }
        if (ch == '\r') continue;
        if (ch == sep || ch == '\n' || !ch) {
            v[k] = 0;
            if (k) { sheet_set(r, c, v); cells++; }
            k = 0;
            if (ch == sep) c++; else { r++; c = 0; }
            continue;
        }
        if (k < CL - 1) v[k++] = ch;
    }
    return cells;
}

void sheet_open(const char *p)
{
    if (1024 + BOOT_MEM_KB < (KBUF + KBUF_SIZE) / 1024) { notify("This program needs 64 MB of memory"); return; }
    memset(cell, 0, CELL_BYTES);
    cr = cc = top = left = 0; modified = 0; msg[0] = 0;
    path[0] = 0;
    if (p && p[0]) {
        ksprintf(path, "%s", p);
        char *buf = (char *)0xC00000;                    /* рабочая память (12..28 МБ) */
        int pl = strlen(p);
        int xlsx = pl > 5 && !strcmp(p + pl - 5, ".xlsx"), csv = pl > 4 && !strcmp(p + pl - 4, ".csv");
        if (xlsx || csv) {                               /* (с 3.0) Excel / Numbers / CSV: прочитать, сохранять — в .sheet рядом */
            int got = xlsx ? office_read_xlsx(p, sheet_set) : csv_read(p);
            ksprintf(msg, "%s", got < 0 ? T("Could not read this file") : T("Imported. Ctrl+S saves .sheet and .csv"));
            ksprintf(path + pl - (xlsx ? 5 : 4), ".sheet");
            desk_open(APP_SHEET);
            desk_redraw();
            return;
        }
        int n = fs_read_file(p, buf, 0x100000 - 1);
        if (n > 0) {
            buf[n] = 0;
            for (char *q = buf; *q; ) {                  /* строки "B3<TAB>содержимое" */
                char *line = q;
                while (*q && *q != '\n') q++;
                if (*q) *q++ = 0;
                int r, c, l = ref(line, &r, &c);
                if (!l || line[l] != '\t') continue;
                ksprintf(cell[r][c], "%s", line + l + 1);
            }
        }
    }
    desk_open(APP_SHEET);
    desk_redraw();
}

static void print_sheet(void)                          /* (4.1) Ctrl+P: таблица -> CSV -> программа "Принтер" */
{
    char *csv = (char *)0xC20000;
    int m = 0, maxr = -1, maxc = 0;
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            if (cell[r][c][0]) { if (r > maxr) maxr = r; if (c > maxc) maxc = c; }
    for (int r = 0; r <= maxr; r++) {
        for (int c = 0; c <= maxc; c++) {
            char t[48];
            shown(r, c, t);
            if (c) csv[m++] = ',';
            int q = 0; for (char *z = t; *z; z++) if (*z == ',' || *z == '"') q = 1;
            if (q) { csv[m++] = '"'; for (char *z = t; *z; z++) if (*z != '"') csv[m++] = *z; csv[m++] = '"'; }
            else { ksprintf(csv + m, "%s", t); m += strlen(t); }
        }
        csv[m++] = '\n';
    }
    const char *nm = path[0] ? path : "table.sheet";
    for (const char *q = path; *q; q++) if (*q == '/') nm = q + 1;
    ksprintf(msg, "%s", print_job(csv, m, 1, nm) ? T("Printing - see the Printer window") : T("Not printed"));
}

static void save(void)
{
    if (!path[0]) {
        char n[40] = "table.sheet";
        if (!desk_prompt("Save as (file name)", n, 38)) return;
        if (n[0] == '/') ksprintf(path, "%s", n);
        else ksprintf(path, "%s%s%s", fs_cwd(), strcmp(fs_cwd(), "/") ? "/" : "", n);
    }
    char *buf = (char *)0xC00000, *csv = (char *)0xC20000;   /* рабочая память: файл и CSV */
    int n = 0, m = 0, maxr = 0, maxc = 0;
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            if (cell[r][c][0]) {
                ksprintf(buf + n, "%c%d\t%s\n", 'A' + c, r + 1, cell[r][c]);
                n = strlen(buf);
                if (r > maxr) maxr = r;
                if (c > maxc) maxc = c;
            }
    for (int r = 0; r <= maxr; r++) {                   /* CSV: значения, через запятую */
        for (int c = 0; c <= maxc; c++) {
            char t[48];
            shown(r, c, t);
            if (c) csv[m++] = ',';
            ksprintf(csv + m, "%s", t);
            m = strlen(csv);
        }
        csv[m++] = '\n'; csv[m] = 0;
    }
    if (!fs_write_file(path, buf, n)) { ksprintf(msg, "%s", fs_error()); return; }
    char cp[FS_PATH_MAX + 8];
    ksprintf(cp, "%s", path);
    int l = strlen(cp);
    if (l > 6 && !strcmp(cp + l - 6, ".sheet")) cp[l - 6] = 0;
    ksprintf(cp + strlen(cp), ".csv");
    fs_write_file(cp, csv, m);
    modified = 0;
    ksprintf(msg, "%s", T("Saved (and .csv for Excel)"));
}

void sheet_draw(int x, int y, int w, int h)
{
    const int CW = 72, RH = 11;
    vis_cols = (w - 28) / CW; vis_rows = (h - 30) / RH;
    if (vis_cols < 1) vis_cols = 1;
    if (vis_rows < 1) vis_rows = 1;
    if (cr < top) top = cr;
    if (cr >= top + vis_rows) top = cr - vis_rows + 1;
    if (cc < left) left = cc;
    if (cc >= left + vis_cols) left = cc - vis_cols + 1;
    /* строка формулы */
    char s[80];
    ksprintf(s, "%c%d: %s", 'A' + cc, cr + 1, cell[cr][cc]);
    s[(w - 8) / 8] = 0;
    gfx_rect(x, y, w, 12, WHITE);
    gfx_text(x + 4, y + 2, s, BLUE);
    int gy = y + 14;
    gfx_rect(x, gy, w, h - 26, WHITE);
    for (int c = 0; c < vis_cols && left + c < COLS; c++) {     /* заголовки столбцов */
        gfx_rect(x + 26 + c * CW, gy, CW - 1, RH - 1, left + c == cc ? LIGHTCYAN : LIGHTGRAY);
        char hd[2] = { (char)('A' + left + c), 0 };
        gfx_text(x + 26 + c * CW + CW / 2 - 4, gy + 1, hd, BLACK);
    }
    for (int r = 0; r < vis_rows && top + r < ROWS; r++) {
        int ry = gy + RH + r * RH, row = top + r;
        char rn[4];
        ksprintf(rn, "%d", row + 1);
        gfx_rect(x, ry, 25, RH - 1, row == cr ? LIGHTCYAN : LIGHTGRAY);
        gfx_text(x + 2, ry + 1, rn, BLACK);
        for (int c = 0; c < vis_cols && left + c < COLS; c++) {
            int col = left + c, cx = x + 26 + c * CW;
            if (row == cr && col == cc) gfx_rect(cx, ry, CW - 1, RH - 1, YELLOW);
            gfx_rect(cx + CW - 1, ry, 1, RH, LIGHTGRAY);
            char t[48];
            shown(row, col, t);
            double v;
            int isnum = value(row, col, &v);
            int len = strlen(t), fit = (CW - 4) / 8;
            if (len > fit) { t[fit] = 0; len = fit; }
            gfx_text(isnum ? cx + CW - 3 - len * 8 : cx + 2, ry + 1, t, cell[row][col][0] == '=' ? BLUE : BLACK);   /* числа — вправо */
        }
        gfx_rect(x, ry + RH - 1, w, 1, LIGHTGRAY);
    }
    char st[100];
    ksprintf(st, "%s%s  %s", modified ? "*" : "", path[0] ? path : T("(new table)"), msg[0] ? msg : "Enter edit  Del clear  ^S save");
    st[(w - 8) / 8] = 0;
    gfx_text(x + 4, y + h - 10, st, msg[0] ? BLUE : DARKGRAY);
}

static void edit_cell(int first)
{
    char v[CL];
    ksprintf(v, "%s", cell[cr][cc]);
    if (first) { v[0] = (char)first; v[1] = 0; }
    char t[16];
    ksprintf(t, "%c%d", 'A' + cc, cr + 1);
    if (desk_prompt(t, v, CL - 2)) { ksprintf(cell[cr][cc], "%s", v); modified = 1; if (cr < ROWS - 1) cr++; }
}

int sheet_key(int k)
{
    msg[0] = 0;
    if (k == KEY_UP && cr > 0) cr--;
    else if (k == KEY_DOWN && cr < ROWS - 1) cr++;
    else if (k == KEY_LEFT && cc > 0) cc--;
    else if ((k == KEY_RIGHT || k == '\t') && cc < COLS - 1) cc++;
    else if (k == KEY_PGDN) { cr += vis_rows; if (cr >= ROWS) cr = ROWS - 1; }
    else if (k == KEY_PGUP) { cr -= vis_rows; if (cr < 0) cr = 0; }
    else if (k == KEY_HOME) cc = 0;
    else if (k == '\n') edit_cell(0);
    else if (k == KEY_DELETE || k == '\b') { cell[cr][cc][0] = 0; modified = 1; }
    else if (k == 19) save();
    else if (k == 16) print_sheet();                   /* Ctrl+P */
    else if ((k > ' ' && k < 127) || letter_key(k)) edit_cell(k);   /* начали печатать — сразу правка */
    else return 0;
    desk_redraw();
    return 1;
}

void sheet_click(int x, int y)
{
    const int CW = 72, RH = 11;
    if (y >= 14 + RH && x >= 26) {
        int r = top + (y - 14 - RH) / RH, c = left + (x - 26) / CW;
        if (r < ROWS && c < COLS) { cr = r; cc = c; }
    }
    desk_redraw();
}

int sheet_modified(void) { return modified; }
