/* ============================================================
   cyr.c — кириллица.

   Шрифт BIOS знает только латиницу, поэтому буквы мы рисуем сами:
   33 заглавных глифа 8x8 нарисованы вручную, а строчные строятся при
   запуске: а е о р с у х — как латинские a e o p c y x (они такие же),
   остальные — уменьшенные заглавные (5 строк из 7).
   Коды у букв свободные, чтобы не мешать клавишам-стрелкам (0x80..0x9F)
   и рамкам таблицы CP437:
       А..Ё..Я  ->  0xA0..0xAF, 0xBD..0xC7, 0xCE..0xD3
       а..ё..я  ->  0xDE..0xF9, 0xFB..0xFF
   Эти же коды получает программа от русской раскладки клавиатуры
   (Ctrl+Пробел переключает EN/RU), а браузер переводит в них буквы
   страниц из UTF-8.
   ============================================================ */
#include "runix.h"

#define NCYR 33

/* А Б В Г Д Е Ё Ж З И Й К Л М Н О П Р С Т У Ф Х Ц Ч Ш Щ Ъ Ы Ь Э Ю Я */
static const u8 glyphs[NCYR][8] = {
    { 0x38, 0x6C, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0x00 },   /* А */
    { 0xFE, 0xC0, 0xC0, 0xFC, 0xC6, 0xC6, 0xFC, 0x00 },   /* Б */
    { 0xFC, 0xC6, 0xC6, 0xFC, 0xC6, 0xC6, 0xFC, 0x00 },   /* В */
    { 0xFE, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0x00 },   /* Г */
    { 0x7E, 0x66, 0x66, 0x66, 0x66, 0x66, 0xFE, 0xC6 },   /* Д */
    { 0xFE, 0xC0, 0xC0, 0xFC, 0xC0, 0xC0, 0xFE, 0x00 },   /* Е */
    { 0x6C, 0xFE, 0xC0, 0xC0, 0xFC, 0xC0, 0xC0, 0xFE },   /* Ё */
    { 0x92, 0x54, 0x38, 0xFE, 0x38, 0x54, 0x92, 0x00 },   /* Ж */
    { 0x7C, 0xC6, 0x06, 0x3C, 0x06, 0xC6, 0x7C, 0x00 },   /* З */
    { 0xC6, 0xCE, 0xD6, 0xD6, 0xE6, 0xC6, 0xC6, 0x00 },   /* И */
    { 0x44, 0x38, 0xC6, 0xCE, 0xDE, 0xE6, 0xC6, 0xC6 },   /* Й */
    { 0xC6, 0xCC, 0xD8, 0xF0, 0xD8, 0xCC, 0xC6, 0x00 },   /* К */
    { 0x3E, 0x66, 0x66, 0x66, 0x66, 0xC6, 0xC6, 0x00 },   /* Л */
    { 0xC6, 0xEE, 0xFE, 0xD6, 0xC6, 0xC6, 0xC6, 0x00 },   /* М */
    { 0xC6, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00 },   /* Н */
    { 0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00 },   /* О */
    { 0xFE, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x00 },   /* П */
    { 0xFC, 0xC6, 0xC6, 0xFC, 0xC0, 0xC0, 0xC0, 0x00 },   /* Р */
    { 0x7C, 0xC6, 0xC0, 0xC0, 0xC0, 0xC6, 0x7C, 0x00 },   /* С */
    { 0xFE, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00 },   /* Т */
    { 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0xC6, 0x7C, 0x00 },   /* У */
    { 0x10, 0x7C, 0xD6, 0xD6, 0xD6, 0x7C, 0x10, 0x00 },   /* Ф */
    { 0xC6, 0x6C, 0x38, 0x38, 0x38, 0x6C, 0xC6, 0x00 },   /* Х */
    { 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xFE, 0x06, 0x00 },   /* Ц */
    { 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0x06, 0x06, 0x00 },   /* Ч */
    { 0xD6, 0xD6, 0xD6, 0xD6, 0xD6, 0xD6, 0xFE, 0x00 },   /* Ш */
    { 0xD6, 0xD6, 0xD6, 0xD6, 0xD6, 0xFE, 0x06, 0x00 },   /* Щ */
    { 0xE0, 0x60, 0x60, 0x7C, 0x66, 0x66, 0x7C, 0x00 },   /* Ъ */
    { 0xC3, 0xC3, 0xC3, 0xFB, 0xCB, 0xCB, 0xFB, 0x00 },   /* Ы */
    { 0xC0, 0xC0, 0xC0, 0xFC, 0xC6, 0xC6, 0xFC, 0x00 },   /* Ь */
    { 0x7C, 0xC6, 0x06, 0x3E, 0x06, 0xC6, 0x7C, 0x00 },   /* Э */
    { 0x9C, 0xA2, 0xA2, 0xE2, 0xA2, 0xA2, 0x9C, 0x00 },   /* Ю */
    { 0x7E, 0xC6, 0xC6, 0x7E, 0x36, 0x66, 0xC6, 0x00 },   /* Я */
};

/* Номер буквы 0..32 -> код символа, и обратно (-1, если это не буква) */
int cyr_code(int idx)
{
    if (idx >= 33) { idx -= 33; return idx < 28 ? 0xDE + idx : 0xFB + (idx - 28); }   /* строчные */
    if (idx < 16) return 0xA0 + idx;
    if (idx < 27) return 0xBD + (idx - 16);
    return 0xCE + (idx - 27);
}

int cyr_index(int code)
{
    if (code >= 0xA0 && code <= 0xAF) return code - 0xA0;
    if (code >= 0xBD && code <= 0xC7) return 16 + code - 0xBD;
    if (code >= 0xCE && code <= 0xD3) return 27 + code - 0xCE;
    if (code >= 0xDE && code <= 0xF9) return 33 + code - 0xDE;
    if (code >= 0xFB && code <= 0xFF) return 33 + 28 + code - 0xFB;
    return -1;
}

/* Строчные буквы: строятся из заглавных при запуске (cyr_init) */
static u8 lower[NCYR][8];

static void ext_init(void);
void cyr_init(void)
{
    ext_init();
    static const char latin[NCYR] = { 'a', 0, 0, 0, 0, 'e', 'e', 0, 0, 0, 0, 0, 0, 0, 0, 'o', 0, 'p', 'c', 0, 'y', 0, 'x' };
    const u8 *bios = (const u8 *)FONT_ADDR;
    for (int i = 0; i < NCYR; i++) {
        u8 *d = lower[i];
        if (latin[i]) {
            memcpy(d, bios + latin[i] * 8, 8);
            if (i == 6) d[0] = 0x6C;                   /* ё — точки сверху */
            continue;
        }
        const u8 *u = glyphs[i];
        /* уменьшенная заглавная: строки 0,2,3,4,6 -> на место строк 2..6; хвост (строка 7) — как был */
        d[0] = 0; d[1] = 0;
        d[2] = u[0]; d[3] = u[2]; d[4] = u[3]; d[5] = u[4]; d[6] = u[6]; d[7] = u[7];
        if (i == 1) { d[0] = 0x3C; d[1] = 0x60; d[2] = 0xC0; d[3] = 0xFC; d[4] = 0xC6; d[5] = 0xC6; d[6] = 0x7C; d[7] = 0; }   /* б */
        if (i == 10) { d[0] = 0x44; d[1] = 0x38; }        /* й — с "шапочкой" */
        if (i == 4 || i == 23 || i == 26) d[7] = u[7] ? u[7] : 0x06;   /* д ц щ — с хвостиком */
    }
}

/* ---- Латиница с надстрочными знаками (немецкий, французский, испанский) и украинские і ї є.
   Для них у шрифта BIOS нет глифов: берём 30 свободных кодов и строим буквы из обычных
   (значок сверху — в строках 0..1; заглавные сдвигаем на строку вниз). */
#define NEXT 30
const u8 ext_code[NEXT] = { 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xC8, 0xC9,
                                   0xCA, 0xCB, 0xCC, 0xCD, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xFA };
u16 ext_cp[NEXT] = { 0xE4, 0xF6, 0xFC, 0xDF, 0xE9, 0xE8, 0xEA, 0xE0, 0xE2, 0xE7, 0xEE, 0xEF, 0xF4, 0xFB, 0xF9,
                                     0xE1, 0xED, 0xF3, 0xFA, 0xF1, 0xBF, 0xA1, 0xC4, 0xD6, 0xDC, 0xC9, 0x454, 0x404, 0xCF, 0xEB };
/* основа и значок: d diaeresis, a acute, g grave, c circumflex, t tilde, s cedilla, 0 — свой рисунок */
static const char ext_base[NEXT] = { 'a', 'o', 'u', 0, 'e', 'e', 'e', 'a', 'a', 'c', 'i', 'i', 'o', 'u', 'u',
                                     'a', 'i', 'o', 'u', 'n', 0, 0, 'A', 'O', 'U', 'E', 0, 0, 'I', 'e' };
static const char ext_acc[NEXT]  = { 'd', 'd', 'd', 0, 'a', 'g', 'c', 'g', 'c', 's', 'c', 'd', 'c', 'c', 'g',
                                     'a', 'a', 'a', 'a', 't', 0, 0, 'd', 'd', 'd', 'a', 0, 0, 'd', 'd' };
u8 ext_glyph[NEXT][8];                   /* (4.5) места букв меняет kbdlay.c: под выбранные раскладки */
#define ext ext_glyph

static void ext_init(void)
{
    const u8 *bios = (const u8 *)FONT_ADDR;
    static const u8 sz[8] = { 0x78, 0xCC, 0xCC, 0xF8, 0xCC, 0xC6, 0xCC, 0xC0 };          /* ß */
    static const u8 qi[8] = { 0x30, 0x00, 0x30, 0x60, 0xC0, 0xCC, 0x78, 0x00 };          /* ¿ */
    static const u8 ex[8] = { 0x30, 0x00, 0x30, 0x30, 0x78, 0x78, 0x30, 0x00 };          /* ¡ */
    static const u8 ye[8] = { 0x00, 0x00, 0x78, 0xCC, 0xF8, 0xCC, 0x78, 0x00 };          /* є */
    static const u8 YE[8] = { 0x7C, 0xC6, 0xC0, 0xF8, 0xC0, 0xC6, 0x7C, 0x00 };          /* Є */
    for (int i = 0; i < NEXT; i++) {
        u8 *d = ext[i];
        char b = ext_base[i];
        if (!b) {
            const u8 *g = ext_cp[i] == 0xDF ? sz : ext_cp[i] == 0xBF ? qi : ext_cp[i] == 0xA1 ? ex : ext_cp[i] == 0x454 ? ye : YE;
            memcpy(d, g, 8);
            continue;
        }
        if (b >= 'A' && b <= 'Z') {                 /* заглавная: на строку вниз, сверху знак */
            d[0] = 0;
            memcpy(d + 1, bios + b * 8, 7);
            d[0] = ext_acc[i] == 'a' ? 0x18 : 0x6C;
            continue;
        }
        memcpy(d, bios + b * 8, 8);
        if (b == 'i') d[0] = d[1] = 0;              /* у i своя точка: убираем, ставим знак */
        switch (ext_acc[i]) {
        case 'd': d[0] = 0x6C; d[1] = 0; break;
        case 'a': d[0] = 0x0C; d[1] = 0x18; break;
        case 'g': d[0] = 0x30; d[1] = 0x18; break;
        case 'c': d[0] = 0x18; d[1] = 0x66; break;
        case 't': d[0] = 0x76; d[1] = 0; break;
        case 's': d[7] = 0x18; break;
        }
    }
}

static int ext_index(u8 ch)
{
    if (ch < 0xB0) return -1;
    for (int i = 0; i < NEXT; i++) if (ext_code[i] == ch) return i;
    return -1;
}

/* Символ, которому нет места в наших кодах -> похожий (без значка) */
static int cp_near(unsigned cp)
{
    if (cp == 0xA0 || cp == 0x202F || (cp >= 0x2000 && cp <= 0x200A)) return ' ';                 /* (4.3) пробелы, тире, кавычки — на похожие */
    if (cp == 0x2010 || cp == 0x2011 || cp == 0x2012 || cp == 0x2013 || cp == 0x2014 || cp == 0x2015 || cp == 0x2212) return '-';
    if (cp == 0x2018 || cp == 0x2019 || cp == 0x201A || cp == 0x2032) return '\'';
    if (cp == 0x201C || cp == 0x201D || cp == 0x201E) return '"';
    if (cp == 0x2026 || cp == 0xB7 || cp == 0x2022) return '.';
    if (cp >= 0x100 && cp <= 0x17F) {               /* латиница с другими значками (польский, чешский, турецкий...) — без значка */
        static const char ext_a[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
        return ext_a[cp - 0x100];
    }
    if (cp == 0x218 || cp == 0x219) return cp == 0x218 ? 'S' : 's';   /* румынские ș ț */
    if (cp == 0x21A || cp == 0x21B) return cp == 0x21A ? 'T' : 't';
    if (cp >= 0x400 && cp <= 0x4FF) {
        static const struct { u16 a, b; } kz[] = {          /* белорусские и казахские буквы -> похожие русские */
            { 0x40E, 0x423 }, { 0x45E, 0x443 }, { 0x4D8, 0x410 }, { 0x4D9, 0x430 }, { 0x492, 0x413 }, { 0x493, 0x433 },
            { 0x49A, 0x41A }, { 0x49B, 0x43A }, { 0x4A2, 0x41D }, { 0x4A3, 0x43D }, { 0x4E8, 0x41E }, { 0x4E9, 0x43E },
            { 0x4B0, 0x423 }, { 0x4B1, 0x443 }, { 0x4AE, 0x423 }, { 0x4AF, 0x443 }, { 0x4BA, 0x425 }, { 0x4BB, 0x445 } };
        for (unsigned k = 0; k < sizeof(kz) / sizeof(kz[0]); k++) if (cp == kz[k].a) { cp = kz[k].b; break; }
        if (cp == 0x456) return 'i';                /* і */
        if (cp == 0x406) return 'I';                /* І */
        if (cp == 0x457) return cp_to_code(0xEF);   /* ї */
        if (cp == 0x407) return cp_to_code(0xCF);   /* Ї */
        if (cp == 0x454) cp = 0x435;                /* є */
        if (cp == 0x404) cp = 0x415;                /* Є */
        if (cp == 0x491) cp = 0x433;                /* ґ -> г */
        if (cp == 0x490) cp = 0x413;                /* Ґ -> Г */
        return cyr_from_utf8(cp < 0x440 ? 0xD0 : 0xD1, 0x80 | (cp & 0x3F));
    }
    if (cp >= 0xC0 && cp <= 0xFF) {                 /* остальные латинские — без значка */
        static const char plain[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
        char c = plain[cp - 0xC0];
        return c == '*' || c == '/' ? '?' : c;
    }
    if (cp == 0x2013 || cp == 0x2014) return '-';
    if (cp == 0x2019 || cp == 0x2018) return '\'';
    if (cp == 0xAB || cp == 0xBB || cp == 0x201C || cp == 0x201D) return '"';
    return '?';
}

/* Один символ Юникода -> наш код (кириллица, латиница с акцентами или обычный ASCII) */
int cp_to_code(unsigned cp)
{
    if (cp < 128) return (int)cp;
    for (int i = 0; i < NEXT; i++) if (ext_cp[i] == cp) return ext_code[i];
    return cp_near(cp);
}

/* Буква со значком (ä é ñ ...) -> такая же без значка: в шрифте текстового режима VGA
   на этих кодах — рамки и блоки (их рисуют консольные игры). Установщик ставит туда буквы: vga_ext_on */
int vga_ext_on;
int code_plain(int c)
{
    int i = ext_index((u8)c);
    if (i < 0 || vga_ext_on) return c & 255;
    int cp = ext_cp[i];
    return cp == 0xEF ? 'i' : cp == 0xCF ? 'I' : cp == 0xBF ? '?' : cp == 0xA1 ? '!' : cp_near(cp);
}

/* Наш код буквы -> символ Юникода (нужен шрифтам сайтов: в них буквы по Юникоду) */
int code_to_cp(int c)
{
    c &= 255;
    if (c == 1) return ' ';
    if (c == 7) return 0x2022;
    if (c >= 3 && c <= 6) return 0x2190 + c - 3;      /* (4.5) стрелки в браузере */
    if (c >= 14 && c <= 24) { static const u16 z[] = { 0xB1, 0xB0, 0x20AC, 0xA9, 0xAE, 0xD7, 0xF7, 0x2026, 0xB2, 0xB3, 0xBD }; return z[c - 14]; }
    if (c < 128) return c;
    int i = cyr_index(c);
    if (i >= 0) {
        int small = i >= 33, j = small ? i - 33 : i;
        int cp = j < 6 ? 0x410 + j : j == 6 ? 0x401 : 0x410 + j - 1;
        if (small) cp = cp == 0x401 ? 0x451 : cp + 0x20;
        return cp;
    }
    for (int k = 0; k < NEXT; k++) if (ext_code[k] == c) return ext_cp[k];
    return '?';
}

/* Строка UTF-8 -> наши коды (результат короче или равен входу) */
void utf8_to_codes(const char *in, char *out, int max)
{
    int k = 0;
    for (const u8 *q = (const u8 *)in; *q && k < max - 1; q++) {
        unsigned cp = *q;
        if (cp >= 0xC0 && cp < 0xE0 && q[1]) { cp = ((cp & 0x1F) << 6) | (q[1] & 0x3F); q++; }
        else if (cp >= 0xE0 && cp < 0xF0 && q[1] && q[2]) { cp = ((cp & 0x0F) << 12) | ((q[1] & 0x3F) << 6) | (q[2] & 0x3F); q += 2; }
        else if (cp >= 0x80) continue;
        out[k++] = (char)cp_to_code(cp);
    }
    out[k] = 0;
}

/* Глиф 8x8 для любого символа: латиница — из шрифта BIOS, кириллица и акценты — наши */
const u8 *glyph8(u8 ch)
{
    static const u8 half[8] = { 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF };
    static const u8 uhalf[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0 };
    if (ch == MAP_HALF) return half;                 /* нижняя половина клетки (карта мира) */
    if (ch == MAP_UHALF) return uhalf;               /* (3.3) верхняя половина */
    int i = cyr_index(ch);
    if (i >= 33) return lower[i - 33];
    if (i >= 0) return glyphs[i];
    i = ext_index(ch);
    if (i >= 0) return ext[i];
    return (const u8 *)FONT_ADDR + (ch >= 128 ? '?' : ch) * 8;
}

/* Загрузить буквы в шрифт текстового режима (8x16 из 8x8: строки дважды) */
const u8 *cyr_glyph(int idx) { return idx >= 33 ? lower[idx - 33] : glyphs[idx]; }

/* Два байта UTF-8 (0xD0/0xD1 и следующий) -> код нашей буквы, или '?' */
int cyr_from_utf8(int lead, int next)
{
    int cp = (lead == 0xD0 ? 0x400 : 0x440) + (next & 0x3F);
    int i;
    int small = 0;
    if (cp == 0x401) i = 6;                                      /* Ё */
    else if (cp == 0x451) { i = 6; small = 1; }                  /* ё */
    else {
        if (cp >= 0x430 && cp <= 0x44F) { cp -= 0x20; small = 1; }   /* строчные */
        if (cp < 0x410 || cp > 0x42F) return '?';
        i = cp - 0x410;
        if (i >= 6) i++;                                         /* после Е — Ё, потом Ж */
    }
    return cyr_code(i + (small ? 33 : 0));
}
