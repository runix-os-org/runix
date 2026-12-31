/* ============================================================
   uni.c — Юникод в интерфейсе (с 3.0).

   Буквы Runix — 8-битные коды (латиница, кириллица, немного
   букв со значками). Всё остальное (китайский, арабский, хинди,
   греческий, польские ą ł ...) хранится в строке как UTF-8 после
   байта-метки UNI_MARK (0x02): gfx_text, увидев метку, отдаёт
   остаток сюда.

   Шрифт — маленький кусок GNU Unifont (OFL): /sys/uni.fnt, только
   буквы из переводов (tools/mkfont.py). Растровый 16x16: в крупных
   надписях — как есть, в обычных (строка 8 точек) — уменьшен до 12
   точек со сглаживанием.

   Арабский и фарси: буквы меняют форму (отдельно / в начале / в
   середине / в конце слова) — берём формы из таблицы uni_ar.inc,
   и строка пишется справа налево. Хинди и бенгали: гласная "ि"
   стоит перед согласной. Значки (огласовки, матры) рисуются поверх
   прошлой буквы.
   ============================================================ */
#include "runix.h"
#include "uni_ar.inc"

#define UNI_MEM  ((u8 *)0x4CC0000)             /* 256 КБ в конце памяти системного шрифта (sysfont.c) */
#define UNI_MAX  0x40000
#define ENT 36
static int uni_n = -1;                         /* -1 — ещё не грузили, 0 — шрифта нет */
static const u8 *uni_tab;

static int uni_load(void)
{
    if (uni_n >= 0) return uni_n > 0;
    uni_n = 0;
    if (!himem_ok() || !fs_ready()) { uni_n = -1; return 0; }
    u8 *tmp = UNI_MEM + UNI_MAX / 2;            /* сжатый файл — во вторую половину, распаковываем в первую */
    int n = fs_read_file("/sys/uni.fnt", (char *)tmp, UNI_MAX / 2);
    if (n < 8) return 0;
    if (!memcmp(tmp, "RXZ1", 4)) {
        u32 raw = tmp[4] | tmp[5] << 8 | tmp[6] << 16 | (u32)tmp[7] << 24;
        if (raw > UNI_MAX / 2 || inflate(tmp + 10, n - 10, UNI_MEM, UNI_MAX / 2) != (int)raw) return 0;
    } else { if (n > UNI_MAX) return 0; memcpy(UNI_MEM, tmp, n); }
    if (memcmp(UNI_MEM, "RUF1", 4)) return 0;
    uni_tab = UNI_MEM + 8;
    uni_n = UNI_MEM[4] | UNI_MEM[5] << 8 | UNI_MEM[6] << 16;
    return uni_n > 0;
}
int uni_ready(void) { return uni_load(); }

/* запись буквы cp (или 0) */
static const u8 *uni_find(unsigned cp)
{
    if (!uni_load()) return 0;
    int lo = 0, hi = uni_n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        const u8 *e = uni_tab + m * ENT;
        unsigned c = e[0] | e[1] << 8;
        if (c == cp) return e;
        if (c < cp) lo = m + 1; else hi = m - 1;
    }
    return 0;
}

/* UTF-8 -> коды Юникода */
int utf8_decode(const char *s, unsigned *out, int max)
{
    int n = 0;
    const u8 *p = (const u8 *)s;
    while (*p && n < max) {
        unsigned c = *p;
        if (c < 0x80) { p++; }
        else if (c >= 0xC0 && c < 0xE0 && p[1]) { c = (c & 0x1F) << 6 | (p[1] & 0x3F); p += 2; }
        else if (c >= 0xE0 && c < 0xF0 && p[1] && p[2]) { c = (c & 0x0F) << 12 | (p[1] & 0x3F) << 6 | (p[2] & 0x3F); p += 3; }
        else if (c >= 0xF0 && p[1] && p[2] && p[3]) { c = '?'; p += 4; }
        else { c = '?'; p++; }
        out[n++] = c;
    }
    return n;
}

static int is_rtl(unsigned c) { return (c >= 0x590 && c <= 0x8FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF); }
static int is_mark(unsigned c) { const u8 *e = uni_find(c); return e && (e[2] & 2); }
static const unsigned short *ar_entry(unsigned c)
{
    for (unsigned i = 0; i < sizeof(ar_forms) / sizeof(ar_forms[0]); i++) if (ar_forms[i][0] == c) return ar_forms[i];
    return 0;
}
/* соединяется ли буква со следующей (у неё есть начальная форма) */
static int joins_next(unsigned c) { const unsigned short *f = ar_entry(c); return f && f[3]; }
static int joins_prev(unsigned c) { const unsigned short *f = ar_entry(c); return f && f[2]; }

/* Подготовка: формы арабских букв, лам-алиф, "ि" перед согласной, порядок справа налево */
static int shape(unsigned *c, int n)
{
    /* арабские формы */
    for (int i = 0; i < n; i++) {
        const unsigned short *f = ar_entry(c[i]);
        if (!f) continue;
        int p = i - 1; while (p >= 0 && is_mark(c[p])) p--;
        int q = i + 1; while (q < n && is_mark(c[q])) q++;
        if (c[i] == 0x644 && q < n) {                       /* лам + алиф -> одна буква */
            for (unsigned k = 0; k < sizeof(ar_lamalef) / sizeof(ar_lamalef[0]); k++)
                if (ar_lamalef[k][0] == c[q]) {
                    int prev = p >= 0 && joins_next(c[p]) && ar_entry(c[p]);
                    c[i] = prev ? ar_lamalef[k][2] : ar_lamalef[k][1];
                    for (int j = q; j < n - 1; j++) c[j] = c[j + 1];
                    n--;
                    goto next;
                }
        }
        {
            int prev = p >= 0 && joins_next(c[p]) && joins_prev(c[i]);
            int nxt = q < n && joins_next(c[i]) && joins_prev(c[q]);
            unsigned form = prev && nxt ? f[4] : prev ? f[2] : nxt ? f[3] : f[1];
            if (form) c[i] = form;
        }
next:;
    }
    /* хинди (0x93F) и бенгали (0x9BF): гласная "и" — перед согласной */
    for (int i = 1; i < n; i++)
        if (c[i] == 0x93F || c[i] == 0x9BF) { unsigned t = c[i]; c[i] = c[i - 1]; c[i - 1] = t; }
    /* справа налево: если в строке есть арабские/еврейские буквы — переворачиваем,
       а куски слева-направо (цифры, латиница) возвращаем обратно */
    int rtl = 0;
    for (int i = 0; i < n; i++) if (is_rtl(c[i])) { rtl = 1; break; }
    if (rtl) {
        for (int i = 0, j = n - 1; i < j; i++, j--) { unsigned t = c[i]; c[i] = c[j]; c[j] = t; }
        for (int i = 0; i < n; ) {
            if (is_rtl(c[i]) || c[i] == ' ' || is_mark(c[i])) { i++; continue; }
            int j = i; while (j < n && !is_rtl(c[j]) && !is_mark(c[j]) && (c[j] != ' ' || (j + 1 < n && !is_rtl(c[j + 1])))) j++;
            for (int a = i, b = j - 1; a < b; a++, b--) { unsigned t = c[a]; c[a] = c[b]; c[b] = t; }
            i = j;
        }
        /* значки после переворота стоят перед буквой — ставим после */
        for (int i = 0; i + 1 < n; i++) if (is_mark(c[i]) && !is_mark(c[i + 1])) { unsigned t = c[i]; c[i] = c[i + 1]; c[i + 1] = t; i++; }
    }
    return n;
}

/* одна буква Unifont: big — 16 строк как есть, иначе уменьшенная до 12 */
static void draw_glyph(int x, int y, const u8 *e, u16 col, int big)
{
    int w = e[2] & 1 ? 16 : 8;
    const u8 *b = e + 4;
    if (big) {
        for (int r = 0; r < 16; r++)
            for (int i = 0; i < w; i++)
                if (w == 16 ? (b[r * 2 + i / 8] >> (7 - i % 8)) & 1 : (b[r] >> (7 - i)) & 1) gfx_blend(x + i, y + r, col, 255);
        return;
    }
    int tw = w * 3 / 4;
    for (int r = 0; r < 12; r++)
        for (int i = 0; i < tw; i++) {
            int a = 0;
            for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++) {
                    int sy = (r * 4 + dy * 2) / 3, sx = (i * 4 + dx * 2) / 3;
                    if (sy > 15 || sx >= w) continue;
                    if (w == 16 ? (b[sy * 2 + sx / 8] >> (7 - sx % 8)) & 1 : (b[sy] >> (7 - sx)) & 1) a++;
                }
            if (a) gfx_blend(x + i, y - 2 + r, col, a >= 2 ? 255 : 150);   /* тонкие линии (черта хинди) — плотнее */
        }
}

/* буква совпадает с нашим кодом (латиница, кириллица...) — её рисует обычный шрифт */
static int same_code(unsigned cp) { int k = cp_to_code(cp); return k != '?' && (unsigned)code_to_cp(k) == cp; }

/* Текст в UTF-8 (то, что после метки). Возвращает ширину в точках */
static int measure;                                         /* 1 — только посчитать ширину (uni_width) */
int uni_text(int x, int y, const char *s, u16 col, int big)
{
    static unsigned c[300];
    int n = utf8_decode(s, c, 300);
    if (uni_load()) n = shape(c, n);
    int x0 = x, last_w = 8;
    for (int i = 0; i < n; i++) {
        unsigned cp = c[i];
        if (cp >= 0x200B && cp <= 0x200F) continue;          /* невидимые знаки (персидский "не соединять" и т.п.) */
        if (cp < 0x80 || same_code(cp)) {
            char k = cp < 0x80 ? (char)cp : (char)cp_to_code(cp);
            if (!measure) { if (big) gfx_char16(x, y, k, col); else gfx_char(x, y, k, col); }
            x += 8; last_w = 8;
            continue;
        }
        const u8 *e = uni_find(cp);
        if (!e) e = uni_find(0x25A1);                       /* квадратик: такой буквы в шрифте нет */
        if (!e) { if (!measure) { if (big) gfx_char16(x, y, '?', col); else gfx_char(x, y, '?', col); } x += 8; continue; }
        int w = e[2] & 1 ? 16 : 8, adv = big ? w : w == 16 ? 12 : 8;
        if (!big && ((cp >= 0x600 && cp <= 0x6FF) || (cp >= 0x900 && cp <= 0xDFF) || (cp >= 0xFB50 && cp <= 0xFEFF))) adv = w * 3 / 4;   /* слитное письмо (хинди, арабский): без зазоров */
        if (cp == 0x93F || cp == 0x9BF) adv = big ? 4 : 3;   /* "ि": следующая буква — под его крючок */
        if (e[2] & 2) {                                     /* значок — поверх прошлой буквы */
            int off = (signed char)e[3];
            if (!measure) draw_glyph(x + (big ? off : off * 3 / 4) + (big ? 0 : (last_w == 16 ? 0 : 0)), y, e, col, big);
            continue;
        }
        if (!measure) draw_glyph(x, y, e, col, big);
        x += adv; last_w = w;
    }
    return x - x0;
}

/* Перевод в UTF-8 -> наша строка: если все буквы есть в наших кодах — коды, иначе метка + UTF-8 */
void uni_from_utf8(const char *in, char *out, int max)
{
    static unsigned c[400];
    int n = utf8_decode(in, c, 400), ok = 1;
    for (int i = 0; i < n; i++) if (c[i] >= 0x80 && !same_code(c[i])) { ok = 0; break; }
    if (ok) { utf8_to_codes(in, out, max); return; }
    int l = strlen(in);
    if (l > max - 2) l = max - 2;
    out[0] = UNI_MARK;
    memcpy(out + 1, in, l);
    out[l + 1] = 0;
}

/* Для текстового режима (установщик, консоль): буквы, которых нет в наших кодах,
   становятся похожими латинскими/кириллическими или '?'. 1 — получилось без '?' */
int uni_to_codes(const char *s, char *out, int max)
{
    if ((u8)s[0] != UNI_MARK) { int l = strlen(s); if (l > max - 1) l = max - 1; memcpy(out, s, l); out[l] = 0; return 1; }
    utf8_to_codes(s + 1, out, max);
    static unsigned c[400];
    int n = utf8_decode(s + 1, c, 400);
    for (int i = 0; i < n; i++) if (c[i] >= 0x80 && cp_to_code(c[i]) == '?') return 0;
    return 1;
}

/* (с 3.0) ширина надписи в точках: для UNI-строки — по буквам, иначе 8 на букву */
int uni_width(const char *s, int big) { measure = 1; int w = uni_text(0, 0, s, 0, big); measure = 0; return w; }
int gfx_tw(const char *s) { return s && (u8)s[0] == UNI_MARK ? uni_width(s + 1, 0) : (int)strlen(s) * 8; }

/* ---------- буквы терминала -> UTF-8 ----------
   Клавиатура Runix даёт русские буквы своими кодами (cyr.c: 0xA0..0xFF),
   а фразы в скриптах - в UTF-8. Нейросеть учили на UTF-8. */
static int valid_utf8(const unsigned char *p)
{
    for (; *p; p++) {
        if (*p < 0x80) continue;
        if (*p >= 0xC2 && *p < 0xE0 && (p[1] & 0xC0) == 0x80) { p++; continue; }
        return 0;
    }
    return 1;
}

int text_is_utf8(const char *s, int n)                 /* (4.7) весь текст — правильный UTF-8, и не одна латиница */
{
    int many = 0;
    for (int i = 0; i < n; i++) {
        u8 c = s[i];
        if (c < 0x80) continue;
        int k = c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 0;
        if (!k) return 0;
        while (k--) { if (++i >= n) return many; if (((u8)s[i] & 0xC0) != 0x80) return 0; }
        many = 1;
    }
    return many;
}

void runix_to_utf8(const char *in, char *out, int max)   /* (3.3) общая: и users.c */
{
    const unsigned char *p = (const unsigned char *)in;
    int n = 0, utf = valid_utf8(p);
    for (; *p && n < max - 3; p++) {
        if (utf || !letter_key(*p)) { out[n++] = *p; continue; }
        unsigned cp = code_to_cp(*p);
        out[n++] = 0xC0 | (cp >> 6);
        out[n++] = 0x80 | (cp & 63);
    }
    out[n] = 0;
}

#ifndef __x86_64__
char web_arena[48 * 1024] __attribute__((aligned(8)));       /* (4.5) браузер (weblay.inc): временные массивы таблиц и flex */
#endif
