/* ============================================================
   calc.c — научный калькулятор: дробные числа, скобки, степень,
   функции и число π. Один "двигатель" для окна Calc и команды
   calc в консоли.

     выражение = слагаемое { (+|-) слагаемое }
     слагаемое = унарное { (*|/|%) унарное }
     унарное   = -унарное | степень
     степень   = атом [ ^ унарное ]                 (2^3^2 = 2^9, -8^2 = -64)
     атом      = число | pi | e | ans | имя( выражение ) | ( выражение )

   Числа — вещественные ("double", сопроцессор x87). Функции:
   sin cos tan atan ln log exp sqrt abs (углы — в градусах или
   радианах, переключатель deg/rad). ans — прошлый ответ.
   Синус, логарифм и остальное считают сами команды сопроцессора
   (fsin, fyl2x...) — отдельной математической библиотеки у нас нет.
   ============================================================ */
#include "runix.h"

static const char *p;        /* где мы сейчас в строке */
static const char *error;    /* текст ошибки или 0 */
static int degrees = 1;      /* 1 — углы в градусах */
static double last_answer;

static double expr(void);

/* ---------------- математика на сопроцессоре ---------------- */
static const double PI = 3.14159265358979323846, E_NUM = 2.71828182845904523536;

static double f_sqrt(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
static double f_sin(double x) { double r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static double f_cos(double x) { double r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
static double f_atan(double x) { double r; __asm__("fld1; fpatan" : "=t"(r) : "0"(x) : "st(1)"); return r; }
/* log2(x) = fyl2x; ln(x) = log2(x) * ln(2) */
static double f_ln(double x) { double r; __asm__("fldln2; fxch; fyl2x" : "=t"(r) : "0"(x) : "st(1)"); return r; }
static double f_log10(double x) { double r; __asm__("fldlg2; fxch; fyl2x" : "=t"(r) : "0"(x) : "st(1)"); return r; }
/* 2^x: целая часть — fscale, дробная — f2xm1 */
static double f_exp2(double x)
{
    double r;
    __asm__("fld %%st(0); frndint; fsubr %%st(0), %%st(1); fxch; f2xm1; fld1; faddp; fscale; fstp %%st(1)"
            : "=t"(r) : "0"(x) : "st(1)");
    return r;
}
static double f_exp(double x) { return f_exp2(x * 1.44269504088896340736); }
static double f_abs(double x) { return x < 0 ? -x : x; }
static double f_floor(double x)
{
    unsigned short cw_old, cw_new;
    double r;
    __asm__ volatile("fnstcw %0" : "=m"(cw_old));
    cw_new = (cw_old & 0xF3FF) | 0x0400;                 /* округлять вниз */
    __asm__ volatile("fldcw %1; frndint; fldcw %2" : "=t"(r) : "m"(cw_new), "m"(cw_old), "0"(x));
    return r;
}

static double f_pow(double a, double b)
{
    if (b == 0) return 1;
    if (a == 0) return 0;
    if (b == f_floor(b) && f_abs(b) < 1000) {            /* целая степень: умножаем (точно, и для отрицательных a) */
        double r = 1, base = a;
        long n = (long)f_abs(b);
        while (n) { if (n & 1) r *= base; base *= base; n >>= 1; }
        return b < 0 ? 1 / r : r;
    }
    if (a < 0) { if (!error) error = "negative number to a fractional power"; return 0; }
    return f_exp(b * f_ln(a));
}

/* ---------------- разбор ---------------- */
static void skip_spaces(void) { while (*p == ' ') p++; }

static int match(const char *w)
{
    const char *q = p;
    while (*w) { if ((*q | 32) != *w) return 0; q++; w++; }
    if ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z')) return 0;
    p = q;
    return 1;
}

static double atom(void)
{
    skip_spaces();
    if (*p == '(') {
        p++;
        double v = expr();
        skip_spaces();
        if (*p != ')') { if (!error) error = "missing )"; return 0; }
        p++;
        return v;
    }
    if ((*p >= '0' && *p <= '9') || *p == '.') {
        double v = 0;
        while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
        if (*p == '.') {
            p++;
            double scale = 0.1;
            while (*p >= '0' && *p <= '9') { v += (*p++ - '0') * scale; scale /= 10; }
        }
        return v;
    }
    if (match("pi")) return PI;
    if (match("ans")) return last_answer;
    if (match("e") ) return E_NUM;
    static const char *names[] = { "sin", "cos", "tan", "atan", "ln", "log", "exp", "sqrt", "abs", 0 };
    for (int f = 0; names[f]; f++) {
        if (!match(names[f])) continue;
        skip_spaces();
        if (*p != '(') { if (!error) error = "( is expected after a function"; return 0; }
        p++;
        double x = expr();
        skip_spaces();
        if (*p != ')') { if (!error) error = "missing )"; return 0; }
        p++;
        double k = degrees ? PI / 180 : 1;
        switch (f) {
        case 0: return f_sin(x * k);
        case 1: return f_cos(x * k);
        case 2: { double c = f_cos(x * k); if (f_abs(c) < 1e-12) { if (!error) error = "tan is not defined here"; return 0; } return f_sin(x * k) / c; }
        case 3: return f_atan(x) / k;
        case 4: if (x <= 0) { if (!error) error = "ln needs a positive number"; return 0; } return f_ln(x);
        case 5: if (x <= 0) { if (!error) error = "log needs a positive number"; return 0; } return f_log10(x);
        case 6: return f_exp(x);
        case 7: if (x < 0) { if (!error) error = "sqrt of a negative number"; return 0; } return f_sqrt(x);
        case 8: return f_abs(x);
        }
    }
    if (!error) error = "a number is expected";
    return 0;
}

static double power(void);

static double unary(void)
{
    skip_spaces();
    if (*p == '-') { p++; return -unary(); }
    if (*p == '+') { p++; return unary(); }
    return power();
}

/* Степень сильнее унарного минуса: -8^2 = -(8^2) = -64; 2^-2 = 0.25 */
static double power(void)
{
    double v = atom();
    skip_spaces();
    if (*p == '^') { p++; return f_pow(v, unary()); }          /* вправо: 2^3^2 = 2^(3^2) */
    return v;
}

static double term(void)
{
    double v = unary();
    for (;;) {
        skip_spaces();
        char op = *p;
        if (op != '*' && op != '/' && op != '%') return v;
        p++;
        double r = unary();
        if (op == '*') v *= r;
        else if (r == 0) { if (!error) error = "division by zero"; return 0; }
        else if (op == '/') v /= r;
        else v = v - r * f_floor(v / r);                       /* остаток */
    }
}

static double expr(void)
{
    double v = term();
    for (;;) {
        skip_spaces();
        if (*p == '+') { p++; v += term(); }
        else if (*p == '-') { p++; v -= term(); }
        else return v;
    }
}

/* ---------------- число -> текст ---------------- */
/* 10 значащих цифр, хвостовые нули убираем; очень большие и очень
   маленькие числа — вида 1.5e20. Цифры берём по одной: целая часть,
   остаток умножаем на 10 — и так 10 раз. */
static void format(double v, char *out)
{
    char *o = out;
    if (v != v) { memcpy(out, "Error", 6); return; }          /* NaN */
    if (v < 0) { *o++ = '-'; v = -v; }
    if (v > 1e300) { memcpy(o, "Infinity", 9); return; }
    if (v == 0) { o[0] = '0'; o[1] = 0; return; }
    int exp10 = 0;
    while (v >= 10) { v /= 10; exp10++; }
    while (v < 1) { v *= 10; exp10--; }                        /* теперь 1 <= v < 10 */
    v += 5e-10;                                                /* округление до 10 цифр */
    if (v >= 10) { v /= 10; exp10++; }
    char digits[12];
    for (int i = 0; i < 10; i++) { int d = (int)v; digits[i] = '0' + d; v = (v - d) * 10; }
    int nd = 10;
    while (nd > 1 && digits[nd - 1] == '0') nd--;
    if (exp10 >= 0 && exp10 <= 9) {                            /* обычная запись */
        for (int i = 0; i < nd || i <= exp10; i++) {
            if (i == exp10 + 1) *o++ = '.';
            *o++ = i < nd ? digits[i] : '0';
        }
        *o = 0;
    } else if (exp10 < 0 && exp10 >= -5) {                      /* 0.00123 */
        *o++ = '0'; *o++ = '.';
        for (int i = 1; i < -exp10; i++) *o++ = '0';
        for (int i = 0; i < nd; i++) *o++ = digits[i];
        *o = 0;
    } else {                                                    /* 1.5e20 */
        *o++ = digits[0];
        if (nd > 1) { *o++ = '.'; for (int i = 1; i < nd; i++) *o++ = digits[i]; }
        ksprintf(o, "e%d", exp10);
    }
}

/* Посчитать строку s. 1 — получилось (текст ответа в out, хотя бы 32 байта),
   0 — ошибка (текст в *err) */
int calc_eval(const char *s, char *out, const char **err)
{
    p = s;
    error = 0;
    double v = expr();
    skip_spaces();
    if (!error && *p) error = "unexpected character";
    if (error) { *err = error; return 0; }
    last_answer = v;
    format(v, out);
    return 1;
}

void calc_set_degrees(int on) { degrees = on; }
int  calc_get_degrees(void) { return degrees; }

/* ============================================================
   Окно Calc: кнопки собирают строку-выражение, "=" считает.
   Клавиатура: цифры, + - * / % ^ ( ) . и буквы функций; Enter — "=",
   Backspace — стереть, Esc закрывает окно.
   ============================================================ */
static char buf[41];
static char hist[2][41];            /* предыдущие примеры: выражение и ответ */
static int  fresh;                  /* на экране ответ: цифра начнёт новое выражение */
static const char *err_msg;

static const char *labels[6][5] = {
    { "sin", "cos", "tan", "C", "<" },
    { "ln", "log", "sqr", "(", ")" },
    { "7", "8", "9", "/", "^" },
    { "4", "5", "6", "*", "%" },
    { "1", "2", "3", "-", "pi" },
    { "0", ".", "ans", "+", "=" },
};
static const char *inserts[6][5] = {
    { "sin(", "cos(", "tan(", "C", "<" },
    { "ln(", "log(", "sqrt(", "(", ")" },
    { "7", "8", "9", "/", "^" },
    { "4", "5", "6", "*", "%" },
    { "1", "2", "3", "-", "pi" },
    { "0", ".", "ans", "+", "=" },
};

static void press(const char *k)
{
    int n = strlen(buf);
    err_msg = 0;
    if (strcmp(k, "C") == 0) { buf[0] = 0; fresh = 0; return; }
    if (strcmp(k, "<") == 0) { if (n) buf[n - 1] = 0; fresh = 0; return; }
    if (strcmp(k, "=") == 0) {
        char out[40];
        const char *e;
        if (!n) return;
        if (calc_eval(buf, out, &e)) {
            memcpy(hist[1], hist[0], 41);                       /* что считали и что получилось */
            ksprintf(hist[0], "%s = %s", buf, out);
            hist[0][40] = 0;
            ksprintf(buf, "%s", out);
            fresh = 1;
        } else err_msg = e;
        return;
    }
    if (fresh) {                                                 /* после ответа цифра или функция — заново, знак — продолжаем */
        char c = k[0];
        if ((c >= '0' && c <= '9') || c == '.' || c == '(' || (c >= 'a' && c <= 'z')) buf[0] = 0;
        fresh = 0;
        n = strlen(buf);
    }
    int l = strlen(k);
    if (n + l <= 40) { memcpy(buf + n, k, l + 1); }
}

static void cbutton(int x, int y, int w, int h, const char *s, u8 bg)
{
    gfx_button(x, y, w, h, s, bg);
}

void calc_draw(int x, int y, int w, int h)
{
    (void)h;
    gfx_rect(x + 4, y + 3, w - 8, 36, BLACK);
    char hh[24];                                                  /* прошлый пример — сколько влезет, до метки deg */
    int hl = (w - 56) / 8;
    if (hl > 23) hl = 23;
    if (hl < 0) hl = 0;                                           /* (3.6) узкое окно: (w - 56) / 8 < 0 — иначе memcpy на 4 ГБ */
    memcpy(hh, hist[0], hl); hh[hl] = 0;
    gfx_text(x + 8, y + 5, hh, DARKGRAY);
    int n = strlen(buf), vis = (w - 24) / 8;
    const char *s = n > vis ? buf + n - vis : buf;                /* длинное — виден конец */
    gfx_text(x + w - 8 - gfx_tw(s), y + 22, buf[0] ? s : "0", err_msg ? RED : LIGHTGREEN);
    if (err_msg) gfx_text(x + 8, y + 14, err_msg, RED);
    gfx_text(x + w - 36, y + 5, degrees ? "deg" : "rad", YELLOW);
    for (int r = 0; r < 6; r++)
        for (int c = 0; c < 5; c++) {
            const char *l = labels[r][c];
            u8 col = strcmp(l, "C") == 0 ? RED : strcmp(l, "=") == 0 ? GREEN :
                     (l[0] >= 'a' && l[0] <= 'z' && strcmp(l, "pi") && strcmp(l, "ans")) ? BLUE : DARKGRAY;
            if (r == 0 && c == 4) col = BROWN;
            cbutton(x + 6 + c * 38, y + 44 + r * 26, 34, 22, l, col);
        }
}

void calc_click(int x, int y)
{
    if (y >= 3 && y < 16 && x >= 168) { degrees = !degrees; desk_redraw(); return; }   /* deg / rad */
    for (int r = 0; r < 6; r++)
        for (int c = 0; c < 5; c++)
            if (x >= 6 + c * 38 && x < 6 + c * 38 + 34 && y >= 44 + r * 26 && y < 44 + r * 26 + 22) {
                sound_fx(698, 30);
                press(inserts[r][c]);
                desk_redraw();
                return;
            }
}

int calc_key(int k)
{
    char one[2] = { (char)k, 0 };
    if ((k >= '0' && k <= '9') || k == '+' || k == '-' || k == '*' || k == '/' || k == '%' || k == '^' ||
        k == '(' || k == ')' || k == '.' || (k >= 'a' && k <= 'z') || k == ',') {
        press(k == ',' ? "." : one);
    } else if (k == '=' || k == '\n') press("=");
    else if (k == '\b') press("<");
    else if (k == 'C') press("C");
    else return 0;
    desk_redraw();
    return 1;
}
