/* ============================================================
   kbdlay.c — раскладки клавиатуры (4.5), часть модуля ext.bin.

   Раскладка — это буквы всех 48 клавиш по порядку: клавиша ` , ряд цифр,
   ряд Q, ряд A, клавиша \ , клавиша слева от Z (есть не везде), ряд Z.
   Выбрать можно несколько: Ctrl+Пробел листает их по кругу, щелчок по
   индикатору на панели открывает список. Английская есть всегда.

   Буквы со значками (і ї ą ř ş ...) живут в 30 свободных кодах (cyr.c):
   здесь эти места раздаются буквам выбранных раскладок.
   Выбор хранится в /etc/kbd.cfg: строка раскладок и строка с буквами
   30 мест — чтобы у буквы код оставался тем же после перезагрузки.
   ============================================================ */
#include "runix.h"
void tls_task_gone(int t);                       /* tls.c */

#define NEXT 30
extern const u8 ext_code[NEXT];
extern u16 ext_cp[NEXT];
extern u8 ext_glyph[NEXT][8];
extern int vga_ext_on, menu_sel0;
void vga_font_io(const u8 *codes, int n, u8 *buf, int write);

/* ´ ˋ ˆ ˜ ¨ ˇ ˝ ˛ ¸ ˚ ˘ ˙ — "мёртвые" клавиши: значок ляжет на следующую букву */
struct lay { const char *id, *name, *norm, *shft, *alt, *more; };    /* alt: пары "клавиша(US) буква" для AltGr; more — буквы, которые получаются из значков */
#define RUSH "!\"№;%:?*()_+ЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭ//ЯЧСМИТЬБЮ,"
static const struct lay lays[] = {
    { "en", "English", 0, 0, 0, 0 },
    { "ru", "Русский", "ё1234567890-=йцукенгшщзхъфывапролджэ\\\\ячсмитьбю.", "Ё" RUSH, 0, 0 },
    { "uk", "Українська", "'1234567890-=йцукенгшщзхїфівапролджє\\ґячсмитьбю.", "~!\"№;%:?*()_+ЙЦУКЕНГШЩЗХЇФІВАПРОЛДЖЄ/ҐЯЧСМИТЬБЮ,", "uґ", 0 },
    { "be", "Беларуская", "ё1234567890-=йцукенгшўзх'фывапролджэ\\\\ячсмітьбю.", "Ё!\"№;%:?*()_+ЙЦУКЕНГШЎЗХ'ФЫВАПРОЛДЖЭ//ЯЧСМІТЬБЮ,", 0, 0 },
    { "bg", "Български", "ч1234567890-=явертъуиопшщасдфгхйкл;'ююзьцжбнм,./", "Ч!@#$%^&*()_+ЯВЕРТЪУИОПШЩАСДФГХЙКЛ:\"ЮЮЗЬЦЖБНМ<>?", 0, 0 },
    { "kk", "Қазақша", "(\"әіңғ,.үұқөһйцукенгшщзхъфывапролджэ\\\\ячсмитьбю№", ")!ӘІҢҒ;:ҮҰҚӨҺЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭ//ЯЧСМИТЬБЮ?", "11223344556677889900--==", 0 },
    { "de", "Deutsch", "ˆ1234567890ß´qwertzuiopü+asdfghjklöä#<yxcvbnm,.-", "°!\"§$%&/()=?ˋQWERTZUIOPÜ*ASDFGHJKLÖÄ'>YXCVBNM;:_", "q@7{8[9]0}-\\]~<|", 0 },
    { "fr", "Français", "²&é\"'(-è_çà)=azertyuiopˆ$qsdfghjklmù*<wxcvbn,;:!", "~1234567890°+AZERTYUIOP¨£QSDFGHJKLM%µ>WXCVBN?./§", "2~3#4{5[6|7`8\\9^0@-]=}", "êâîôûëïüÿ" },
    { "es", "Español", "º1234567890'¡qwertyuiopˋ+asdfghjklñ´ç<zxcvbnm,.-", "ª!\"·$%&/()=?¿QWERTYUIOPˆ*ASDFGHJKLÑ¨Ç>ZXCVBNM;:_", "`\\1|2@3#4~[[]]'{\\}", "áéíóúü" },
    { "it", "Italiano", "\\1234567890'ìqwertyuiopè+asdfghjklòàù<zxcvbnm,.-", "|!\"£$%&/()=?^QWERTYUIOPé*ASDFGHJKLç°§>ZXCVBNM;:_", ";@'#[[]]={-}", 0 },
    { "pt", "Português", "\\1234567890'«qwertyuiop+´asdfghjklçº˜<zxcvbnm,.-", "|!\"#$%&/()=?»QWERTYUIOP*ˋASDFGHJKLÇªˆ>ZXCVBNM;:_", "2@7{8[9]0}", "áéíóúãõâêôà" },
    { "br", "Português (Brasil)", "'1234567890-=qwertyuiop´[asdfghjklç˜]\\zxcvbnm,.;", "\"!@#$%¨&*()_+QWERTYUIOPˋ{ASDFGHJKLÇˆ}|ZXCVBNM<>:", "q/w?", "áéíóúãõâêôà" },
    { "pl", "Polski", 0, 0, "aąeęoósśzżxźcćnńlł", 0 },
    { "cs", "Čeština", ";+ěščřžýáíé=´qwertzuiopú)asdfghjklů§\\\\yxcvbnm,.-", "°1234567890%ˇQWERTZUIOP/(ASDFGHJKL\"!'|YXCVBNM?:_", "2@v@x#c&f[g]b{n}w|;$,<.>", "ďťňó" },
    { "tr", "Türkçe", "\"1234567890*-qwertyuıopğüasdfghjklşi,<zxcvbnmöç.", "é!'ˆ+%&/()=?_QWERTYUIOPĞÜASDFGHJKLŞİ;>ZXCVBNMÖÇ:", "q@3#4$7{8[9]0}-\\=|]~\\`", 0 },
    { "sv", "Svenska / Suomi", "§1234567890+´qwertyuiopå¨asdfghjklöä'<zxcvbnm,.-", "½!\"#¤%&/()=?ˋQWERTYUIOPÅˆASDFGHJKLÖÄ*>ZXCVBNM;:_", "2@4$7{8[9]0}-\\]~<|", "é" },
    { "no", "Norsk", "|1234567890+\\qwertyuiopå¨asdfghjkløæ'<zxcvbnm,.-", "§!\"#¤%&/()=?ˋQWERTYUIOPÅˆASDFGHJKLØÆ*>ZXCVBNM;:_", "2@4$7{8[9]0}=´]~", "é" },
    { "da", "Dansk", "½1234567890+´qwertyuiopå¨asdfghjklæø'<zxcvbnm,.-", "§!\"#¤%&/()=?ˋQWERTYUIOPÅˆASDFGHJKLÆØ*>ZXCVBNM;:_", "2@4$7{8[9]0}=|]~<\\", "é" },
    { "hu", "Magyar", "0123456789öüóqwertzuiopőúasdfghjkléáűíyxcvbnm,.-", "§'\"+!%/=()ÖÜÓQWERTZUIOPŐÚASDFGHJKLÉÁŰÍYXCVBNM?:_", "q\\w|f[g]x#v@;$1~3^,;<<z>c&b{n}", 0 },
    { "ro", "Română", 0, 0, "aăqâiîsștț", 0 },
    { "hr", "Hrvatski / Srpski", "¸1234567890'+qwertzuiopšđasdfghjklčćž<yxcvbnm,.-", "¨!\"#$%&/()=?*QWERTZUIOPŠĐASDFGHJKLČĆŽ>YXCVBNM;:_", "1~3^v@f[g]b{n}q\\w|,<.>", 0 },
    { "in", "International", "ˋ1234567890-=qwertyuiop[]asdfghjkl;´\\\\zxcvbnm,./", "˜!@#$%ˆ&*()_+QWERTYUIOP{}ASDFGHJKL:¨||ZXCVBNM<>?", 0, "áéíóúñçäëïöüàè" },
};
#define NLAY ((int)(sizeof(lays) / sizeof(lays[0])))
#define KEYS 48
#define US "`1234567890-=qwertyuiop[]asdfghjkl;'\\<zxcvbnm,./"

/* значки: код, похожий знак ASCII, пары "буква — буква со значком" */
static const struct { u16 cp; char alone; const char *pairs; } dead[] = {
    { 0xB4, '\'', "aáeéiíoóuúyýcćnńsśzźrŕlĺ" }, { 0x2CB, '`', "aàeèiìoòuù" }, { 0x2C6, '^', "aâeêiîoôuû" }, { 0x2DC, '~', "aãnñoõ" },
    { 0xA8, '"', "aäeëiïoöuüyÿ" }, { 0x2C7, 0, "cčdďeěnňrřsštťzžlľ" }, { 0x2DD, 0, "oőuű" }, { 0x2DB, 0, "aąeę" }, { 0xB8, 0, "cçsş" },
    { 0x2DA, 0, "aåuů" }, { 0x2D8, 0, "aăgğуў" }, { 0x2D9, 0, "zżIİ" },
};
#define NDEAD ((int)(sizeof(dead) / sizeof(dead[0])))

#define MAXON 10
static u8 on[MAXON];                    /* выбранные раскладки (номера), первая — английская */
static volatile int non = 1, cur;
static volatile int wait_dead;          /* нажат значок: его номер + 1 */
static u16 def_cp[NEXT];
static u8 def_g[NEXT][8];
static int lost;                        /* каким буквам не хватило места */
static u32 age[NEXT];                   /* когда буква места нужна была в последний раз: старое место отдаётся новой букве */
static volatile int pending;            /* места поменялись прямо при нажатии: сохранить и перечитать словарь (kbd_sync) */

static unsigned next_cp(const char **p)
{
    const u8 *q = (const u8 *)*p;
    unsigned c = *q;
    if (c >= 0xE0) { c = (c & 15) << 12 | (q[1] & 63) << 6 | (q[2] & 63); *p += 3; }
    else if (c >= 0xC0) { c = (c & 31) << 6 | (q[1] & 63); *p += 2; }
    else *p += 1;
    return c;
}

static unsigned up(unsigned c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c == 0x131) return 'I';
    if (c == 0xFF) return 0x178;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c & 1 ? c : c - 1;
    if ((c >= 0x100 && c <= 0x17F) || (c >= 0x218 && c <= 0x21B) || (c >= 0x490 && c <= 0x4FF)) return c & ~1u;
    if (c >= 0x450 && c <= 0x45F) return c - 0x50;
    return c;
}
static int is_cyr33(unsigned c) { return (c >= 0x410 && c <= 0x44F) || c == 0x401 || c == 0x451; }

static int key_no(int sc)               /* скан-код -> номер клавиши 0..47 */
{
    if (sc == 0x29) return 0;
    if (sc >= 0x02 && sc <= 0x0D) return sc - 0x02 + 1;
    if (sc >= 0x10 && sc <= 0x1B) return sc - 0x10 + 13;
    if (sc >= 0x1E && sc <= 0x28) return sc - 0x1E + 25;
    if (sc == 0x2B) return 36;
    if (sc == 0x56) return 37;
    if (sc >= 0x2C && sc <= 0x35) return sc - 0x2C + 38;
    return -1;
}

/* буква клавиши i раскладки l: 0 — обычная, 1 — с Shift, 2 — с AltGr (0 — нет) */
static unsigned at(int l, int i, int kind)
{
    static const char us[] = US;
    const char *p = kind == 0 ? lays[l].norm : kind == 1 ? lays[l].shft : lays[l].alt;
    if (!p) return 0;
    if (kind == 2) {
        while (*p) { char k = *p++; unsigned c = next_cp(&p); if (us[i] == k) return c; }
        return 0;
    }
    unsigned c = 0;
    for (int k = 0; k <= i && *p; k++) c = next_cp(&p);
    return c;
}
static void build(void) {}

static void draw_glyph(unsigned cp, u8 *d);
static void kbd_sync(void);
/* Код для буквы или знака. Места нет — его получает буква, которую дольше всех не печатали (прямо в прерывании;
   сохранить и перечитать словарь — потом, kbd_sync) */
static int place(unsigned c)
{
    int code = cp_to_code(c);
    for (int i = 0; i < NEXT; i++) if (ext_code[i] == code && ext_cp[i] == c) { age[i] = timer_ticks() | 2; return code; }
    if (code != '?' && (unsigned)code_to_cp(code) == c) return code;          /* кириллица */
    int v = 0;
    for (int i = 1; i < NEXT; i++) if (age[i] < age[v]) v = i;
    u8 g[8];
    draw_glyph(c, g);
    ext_cp[v] = c; memcpy(ext_glyph[v], g, 8); age[v] = timer_ticks() | 2;
    pending = 1;
    return ext_code[v];
}

/* ---- Одно нажатие (зовёт прерывание клавиатуры): -1 — как на английской, 0 — ничего, иначе наш код ---- */
static int key(int a)
{
    int sc = a & 255, sh = a >> 8 & 1, caps = a >> 9 & 1, ctrl = a >> 10 & 1, alt = a >> 11 & 1, i = key_no(sc);
    if (sc == 0x39 && wait_dead) { int c = dead[wait_dead - 1].alone; wait_dead = 0; return c; }     /* значок и пробел — сам значок */
    if (i < 0) { wait_dead = 0; return -1; }
    unsigned c = 0;
    int l = on[cur];
    if (alt && at(l, i, 2)) { c = at(l, i, 2); if (sh ^ caps) c = up(c); }
    else {
        if (!at(l, i, 0)) return -1;
        unsigned n = at(l, i, 0), s = at(l, i, 1);
        if (caps && (s == 0x130 || (s == up(n) && s != n))) sh = !sh;
        else if (caps && !sh) n = up(n);
        c = sh ? s : n;
    }
    if (ctrl) { unsigned u = c | 32; return u >= 'a' && u <= 'z' && c < 128 ? (int)(u & 31) : -1; }   /* Ctrl+буква — по этой раскладке, если буква латинская */
    if (wait_dead) {
        const char *p = dead[wait_dead - 1].pairs;
        char al = dead[wait_dead - 1].alone;
        wait_dead = 0;
        int hit = 0;
        while (*p) {
            unsigned b = next_cp(&p), r = next_cp(&p);
            if (c == b) { c = r; hit = 1; break; }
            if (c == up(b) && c != b) { c = up(r); hit = 1; break; }
        }
        if (!hit && al) kbd_inject(al);
    }
    for (int d = 0; d < NDEAD; d++) if (dead[d].cp == c) { wait_dead = d + 1; return 0; }
    if (c < 128) return (int)c;
    return place(c);
}

/* ---- Рисунок 8x8 для буквы (мелкие шрифты и текстовый режим; на столе буквы — из DejaVu) ---- */
static void draw_glyph(unsigned cp, u8 *d)
{
    static const struct { u16 cp; u8 g[8]; } own[] = {
        { 0x142, { 0x70, 0x30, 0x38, 0x70, 0x30, 0x30, 0x78, 0x00 } }, { 0x141, { 0xF0, 0x60, 0x68, 0x70, 0xE2, 0x66, 0xFE, 0x00 } },   /* ł Ł */
        { 0x111, { 0x0C, 0x3E, 0x0C, 0x7C, 0xCC, 0xCC, 0x76, 0x00 } }, { 0x110, { 0x78, 0x6C, 0x66, 0xF6, 0x66, 0x6C, 0x78, 0x00 } },   /* đ Đ */
        { 0xF8,  { 0x00, 0x02, 0x7C, 0xCE, 0xD6, 0xE6, 0x7C, 0x80 } }, { 0xD8,  { 0x3A, 0x6C, 0xCE, 0xD6, 0xE6, 0x6C, 0xB8, 0x00 } },   /* ø Ø */
        { 0xE6,  { 0x00, 0x00, 0x6C, 0x1A, 0x7E, 0xD8, 0x6E, 0x00 } }, { 0xC6,  { 0x3E, 0x6C, 0xCC, 0xFE, 0xCC, 0xCC, 0xCE, 0x00 } },   /* æ Æ */
        { 0x4D9, { 0x00, 0x00, 0x78, 0x0C, 0xFC, 0xCC, 0x78, 0x00 } }, { 0x4D8, { 0x7C, 0xC6, 0x06, 0xFE, 0xC6, 0xC6, 0x7C, 0x00 } },   /* ә Ә */
        { 0x493, { 0x00, 0x00, 0x7E, 0x60, 0xF8, 0x60, 0x60, 0x00 } }, { 0x492, { 0x7E, 0x60, 0x60, 0xF8, 0x60, 0x60, 0x60, 0x00 } },   /* ғ Ғ */
        { 0x4E9, { 0x00, 0x00, 0x7C, 0xC6, 0xFE, 0xC6, 0x7C, 0x00 } }, { 0x4E8, { 0x7C, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0x7C, 0x00 } },   /* ө Ө */
        { 0x4B1, { 0x00, 0x00, 0x66, 0x66, 0x3C, 0x7E, 0x18, 0x18 } }, { 0x4B0, { 0x66, 0x66, 0x3C, 0x18, 0x7E, 0x18, 0x18, 0x00 } },   /* ұ Ұ */
        { 0x4AF, { 0x00, 0x00, 0x66, 0x66, 0x3C, 0x18, 0x18, 0x18 } }, { 0x4AE, { 0x66, 0x66, 0x3C, 0x18, 0x18, 0x18, 0x18, 0x00 } },   /* ү Ү */
        { 0x491, { 0x00, 0x06, 0x7E, 0x60, 0x60, 0x60, 0x60, 0x00 } }, { 0x490, { 0x06, 0x7E, 0x60, 0x60, 0x60, 0x60, 0x60, 0x00 } },   /* ґ Ґ */
        { 0x2116, { 0x88, 0xC8, 0xAB, 0x9D, 0x8B, 0x88, 0x8F, 0x00 } }, { 0x20AC, { 0x3C, 0x66, 0xF8, 0x60, 0xF8, 0x66, 0x3C, 0x00 } },  /* № € */
        { 0xA3,  { 0x38, 0x6C, 0x60, 0xF0, 0x60, 0x66, 0xFC, 0x00 } }, { 0xA7,  { 0x3C, 0x60, 0x3C, 0x66, 0x3C, 0x06, 0x3C, 0x00 } },   /* £ § */
        { 0xB0,  { 0x38, 0x6C, 0x38, 0x00, 0x00, 0x00, 0x00, 0x00 } }, { 0xB2,  { 0x70, 0x18, 0x30, 0x60, 0x78, 0x00, 0x00, 0x00 } },   /* ° ² */
        { 0xB5,  { 0x00, 0x00, 0x66, 0x66, 0x66, 0x7C, 0x60, 0xC0 } }, { 0xBD,  { 0xC4, 0x48, 0x50, 0x2C, 0x42, 0x84, 0x0E, 0x00 } },   /* µ ½ */
        { 0xAB,  { 0x00, 0x00, 0x33, 0x66, 0xCC, 0x66, 0x33, 0x00 } }, { 0xBB,  { 0x00, 0x00, 0xCC, 0x66, 0x33, 0x66, 0xCC, 0x00 } },   /* « » */
        { 0xA4,  { 0x00, 0xC6, 0x7C, 0x6C, 0x7C, 0xC6, 0x00, 0x00 } }, { 0xB7,  { 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00 } },   /* ¤ · */
        { 0xAA,  { 0x38, 0x0C, 0x3C, 0x6C, 0x36, 0x00, 0x7E, 0x00 } }, { 0xBA,  { 0x38, 0x6C, 0x6C, 0x6C, 0x38, 0x00, 0x7C, 0x00 } },   /* ª º */
    };
    static const struct { u16 cp, base; u8 tail; } like[] = {                      /* похожие буквы и хвостики */
        { 0x456, 'i', 0 }, { 0x406, 'I', 0 }, { 0x131, 'i', 1 }, { 0x4BB, 'h', 0 }, { 0x4BA, 'h', 0 },
        { 0x49B, 0x43A, 3 }, { 0x49A, 0x41A, 3 }, { 0x4A3, 0x43D, 3 }, { 0x4A2, 0x41D, 3 },
        { 0x219, 's', 0x18 }, { 0x218, 'S', 0x18 }, { 0x21B, 't', 0x18 }, { 0x21A, 'T', 0x18 },
    };
    static const u8 low[NDEAD][2] = { { 0x0C, 0x18 }, { 0x30, 0x18 }, { 0x18, 0x66 }, { 0x76, 0 }, { 0x6C, 0 }, { 0x66, 0x18 }, { 0x36, 0x6C }, { 0, 0 }, { 0, 0 }, { 0x18, 0x18 }, { 0x66, 0x3C }, { 0x18, 0 } };
    static const u8 cap[NDEAD] = { 0x18, 0x30, 0x3C, 0x76, 0x6C, 0x24, 0x36, 0, 0, 0x18, 0x3C, 0x18 };
    for (unsigned i = 0; i < sizeof(own) / sizeof(own[0]); i++) if (own[i].cp == cp) { memcpy(d, own[i].g, 8); return; }
    for (unsigned i = 0; i < sizeof(like) / sizeof(like[0]); i++) if (like[i].cp == cp) {
        memcpy(d, glyph8(cp_to_code(like[i].base)), 8);
        if (like[i].tail == 1) d[0] = d[1] = 0; else d[7] |= like[i].tail;
        return;
    }
    unsigned base = 0; int k = 0, big = 0;
    if (cp == 0x457) { base = 'i'; k = 4; }
    if (cp == 0x407) { base = 'I'; k = 4; big = 1; }
    for (int j = 0; j < NDEAD && !base; j++)
        for (const char *p = dead[j].pairs; *p; ) {
            unsigned b = next_cp(&p), r = next_cp(&p);
            if (r == cp) { base = b; k = j; big = b == 'I'; break; }
            if (up(r) == cp && r != cp) { base = up(b); k = j; big = 1; break; }
        }
    if (!base) { memcpy(d, glyph8('?'), 8); return; }
    const u8 *g = glyph8(cp_to_code(base));
    if (k == 7 || k == 8) { memcpy(d, g, 8); d[7] = k == 7 ? 0x06 : 0x18; return; }            /* ą ç ş: хвостик снизу */
    if (big) { memcpy(d + 1, g, 7); d[0] = cap[k]; return; }
    memcpy(d, g, 8);
    if (base == 'd' || base == 't' || base == 'l') { d[0] |= 0x03; d[1] |= 0x02; return; }      /* ď ť ľ — запятая справа */
    d[0] = low[k][0]; d[1] = low[k][1];
}

/* ---- Раздать 30 мест буквам выбранных раскладок ---- */
static void want(u16 *w, int *n, unsigned c)
{
    if (c < 0xA0 || is_cyr33(c)) return;
    if (up(c) == c && c != 0xDF && c != 0xBF && c != 0xA1) { int cap = 0; for (int k = 0; k < *n; k++) if (up(w[k]) == c) cap = 1; if (!cap && c != 0x130) return; }   /* знаки (§ £) места не получают */
    for (int i = 0; i < *n; i++) if (w[i] == c) return;
    if (*n < 120) w[(*n)++] = c;
}
static int slots(void)                  /* 1 — раздача поменялась */
{
    static u16 w[120];
    int n = 0;
    for (int k = 0; k < non; k++) {
        for (int i = 0; i < KEYS; i++) { want(w, &n, at(on[k], i, 0)); want(w, &n, at(on[k], i, 2)); unsigned s = at(on[k], i, 1); if (up(s) != s || s == 0xBF) want(w, &n, s); }
        for (const char *p = lays[on[k]].more; p && *p; ) want(w, &n, next_cp(&p));
    }
    int small = n;
    for (int i = 0; i < small; i++) want(w, &n, up(w[i]));
    for (int k = 0; k < non; k++) if (!strcmp(lays[on[k]].id, "tr")) want(w, &n, 0x130);
    lost = n > NEXT ? n - NEXT : 0;
    if (n > NEXT) n = NEXT;
    u16 map[NEXT]; u8 used[NEXT]; int changed = 0;
    for (int i = 0; i < NEXT; i++) { map[i] = ext_cp[i]; used[i] = 0; for (int k = 0; k < n; k++) if (w[k] == map[i]) used[i] = 1; }
    for (int k = 0; k < n; k++) {
        int have = 0, i;
        for (i = 0; i < NEXT; i++) if (map[i] == w[k]) have = 1;
        if (have) continue;
        for (i = NEXT - 1; i >= 0; i--) if (!used[i]) break;
        if (i < 0) break;
        map[i] = w[k]; used[i] = 1;
    }
    for (int i = 0; i < NEXT; i++) if (!used[i]) {           /* свободные места — прежним буквам (é à ñ ...) */
        int have = 0;
        for (int k = 0; k < NEXT; k++) if (k != i && map[k] == def_cp[i]) have = 1;
        if (!have) map[i] = def_cp[i];
    }
    for (int i = 0; i < NEXT; i++) if (age[i] < 2) age[i] = used[i];      /* буквы выбранных раскладок держатся дольше прочих */
    for (int i = 0; i < NEXT; i++) if (map[i] != ext_cp[i]) {
        changed = 1;
        int d = 0;
        while (d < NEXT && def_cp[d] != map[i]) d++;
        u8 g[8];
        if (d < NEXT) memcpy(g, def_g[d], 8); else draw_glyph(map[i], g);
        ext_cp[i] = map[i]; memcpy(ext_glyph[i], g, 8);
    }
    return changed;
}

static int find(const char *id, int n) { for (int i = 0; i < NLAY; i++) if (!strncmp(lays[i].id, id, 2) && n == 2) return i; return -1; }
static int is_on(int l) { for (int i = 0; i < non; i++) if (on[i] == l) return 1; return 0; }

static void load(void)
{
    static char b[400];
    memcpy(def_cp, ext_cp, sizeof(def_cp)); memcpy(def_g, ext_glyph, sizeof(def_g));
    int n = fs_read_file("/etc/kbd.cfg", b, sizeof(b) - 1);
    non = 1; on[0] = 0; cur = 0;
    if (n <= 0) { on[1] = 1; non = 2; build(); return; }      /* файла нет: EN и RU, как было раньше */
    b[n] = 0;
    char *p = b;
    while (*p && *p != '\n') {
        char *s = p;
        while (*p >= 'a' && *p <= 'z') p++;
        int l = find(s, (int)(p - s));
        if (l > 0 && !is_on(l) && non < MAXON) on[non++] = l;
        while (*p && *p != '\n' && !(*p >= 'a' && *p <= 'z')) p++;
    }
    if (*p) p++;
    for (int i = 0; i < NEXT; i++) {                            /* прежние места букв */
        unsigned v = 0; int k = 0;
        for (; k < 4; k++, p++) { char c = *p; if (c >= '0' && c <= '9') v = v * 16 + c - '0'; else if ((c | 32) >= 'a' && (c | 32) <= 'f') v = v * 16 + (c | 32) - 'a' + 10; else break; }
        if (k < 4 || v < 0xA0) break;
        if (v == ext_cp[i]) continue;
        ext_cp[i] = v;
        int d = 0;
        while (d < NEXT && def_cp[d] != v) d++;
        if (d < NEXT) memcpy(ext_glyph[i], def_g[d], 8); else draw_glyph(v, ext_glyph[i]);
    }
    build(); slots();
}

static void save(void)
{
    static char b[300];
    int o = 0;
    for (int i = 0; i < non; i++) { ksprintf_n(b + o, 8, i ? ",%s" : "%s", lays[on[i]].id); o += strlen(b + o); }
    b[o++] = '\n';
    for (int i = 0; i < NEXT; i++) { ksprintf_n(b + o, 8, "%04x", ext_cp[i]); o += 4; }
    fs_write_file("/etc/kbd.cfg", b, o);
}

static u8 old_font[NEXT * 32];
/* Буквы 30 мест — в шрифт текстового экрана VGA (установщик); 0 — вернуть рамки, которые там были */
void kbd_text_font(int want_on)
{
    static u8 f[NEXT * 32];
    if (screen_is_fb() || (!want_on && !vga_ext_on)) return;
    if (want_on) {
        if (!vga_ext_on) vga_font_io(ext_code, NEXT, old_font, 0);
        memset(f, 0, sizeof(f));
        for (int i = 0; i < NEXT; i++) for (int r = 0; r < 8; r++) f[i * 32 + r * 2] = f[i * 32 + r * 2 + 1] = ext_glyph[i][r];
        vga_font_io(ext_code, NEXT, f, 1);
    } else vga_font_io(ext_code, NEXT, old_font, 1);
    vga_ext_on = want_on;
}

static void toggle(int l)
{
    if (l <= 0) { cur = 0; wait_dead = 0; return; }             /* английская есть всегда */
    __asm__ volatile("cli");                                    /* клавиатура читает эти таблицы */
    wait_dead = 0;
    if (is_on(l)) {
        int i = 0;
        while (on[i] != l) i++;
        for (; i < non - 1; i++) on[i] = on[i + 1];
        non--; cur = 0;
    } else if (non < MAXON) { on[non] = l; non++; cur = non - 1; }
    build();
    __asm__ volatile("sti");
    if (slots()) { lang_reload(); desk_redraw(); if (vga_ext_on) kbd_text_font(1); }
    save();
}

/* ---- Список на экране: общий для установщика и Настроек ---- */
#define TEST_MAX 26
static char test[TEST_MAX + 1];
static int test_n;
static int test_key(int k)
{
    if (k == '\b') { if (test_n) test[--test_n] = 0; return 1; }
    if ((k >= ' ' && k < 127) || letter_key(k)) { if (test_n < TEST_MAX) { test[test_n++] = (char)k; test[test_n] = 0; } return 1; }
    return 0;
}
static const char *title(int l, char *out, int text)            /* "UK  Українська" нашими буквами */
{
    char u[60];
    ksprintf(u, "%c%c  %s", lays[l].id[0] - 32, lays[l].id[1] - 32, lays[l].name);
    uni_from_utf8(u, out, 60);
    if (text) { char t[60]; if (uni_to_codes(out, t, 60)) memcpy(out, t, 60); else ksprintf(out, "%c%c", lays[l].id[0] - 32, lays[l].id[1] - 32); }
    return out;
}

/* Шаг установщика: 1 — дальше, 0 — отмена */
int kbd_install_step(void)
{
    char t[60];
    int sel = 0;                                                /* (4.6) без режимов: буквы всегда печатаются в поле, стрелки выбирают язык, пробел — галочка */
    if (non <= 2 && fs_read_file("/etc/kbd.cfg", t, 4) <= 0) {  /* для начала: английская и язык установки */
        non = 1; cur = 0;
        int l = lang_cur() ? find(lang_code(lang_cur()), 2) : 0;
        if (!strcmp(lang_code(lang_cur()), "nb")) l = find("no", 2);
        if (!strcmp(lang_code(lang_cur()), "fi")) l = find("sv", 2);
        if (!strcmp(lang_code(lang_cur()), "sr")) l = find("hr", 2);
        build();
        if (l > 0) { toggle(l); sel = l; }
    }
    cur = 0;
    for (int i = 0; i < non; i++) if (on[i] == sel) cur = i;    /* подсвечен язык — на нём и печатаем */
    test_n = 0; test[0] = 0;
    for (;;) {
        install_page("Step 2 of 8: Keyboard layouts");
        install_text(4, 4, "Arrows - language, Space - tick, letters - test", 0x1F);
        for (int i = 0; i < NLAY; i++) {
            int x = 4 + i / 8 * 25, y = 6 + i % 8;
            u8 at = i == sel ? (WHITE | (GREEN << 4)) : (WHITE | (BLUE << 4));
            for (int k = 0; k < 24; k++) screen_put(x + k, y, ' ', at);
            screen_put(x + 1, y, '[', at); screen_put(x + 2, y, is_on(i) ? 'x' : ' ', at); screen_put(x + 3, y, ']', at);
            title(i, t, 1); t[19] = 0;
            install_text(x + 5, y, t, at);
        }
        install_text(4, 15, "Keyboard: Ctrl+Space switches layouts", WHITE | (BLUE << 4));
        install_text(4, 17, "Keyboard test:", YELLOW | (BLUE << 4));
        u8 ft = BLACK | (LIGHTGRAY << 4);
        for (int k = 0; k < TEST_MAX; k++) screen_put(6 + k, 19, k < test_n ? test[k] : ' ', ft);
        ksprintf(t, "%c%c  %d/%d ", lays[on[cur]].id[0] - 32, lays[on[cur]].id[1] - 32, test_n, TEST_MAX);
        install_text(8 + TEST_MAX, 19, t, YELLOW | (BLUE << 4));
        screen_cursor(6 + (test_n < TEST_MAX ? test_n : TEST_MAX - 1), 19); screen_cursor_visible(1);
        int k = getkey();
        kbd_sync();
        if (k == '\n' || k == KEY_ESC) { screen_cursor_visible(0); cur = 0; save(); return k == '\n'; }
        int was = sel;
        if (k == KEY_LANG) was = sel = on[cur];                 /* Ctrl+Пробел: подсветка идёт за раскладкой */
        else if (k == KEY_UP) { if (sel) sel--; }
        else if (k == KEY_DOWN) { if (sel < NLAY - 1) sel++; }
        else if (k == KEY_LEFT) { if (sel >= 8) sel -= 8; }
        else if (k == KEY_RIGHT) { if (sel + 8 < NLAY) sel += 8; }
        else if (k == ' ') toggle(sel);
        else test_key(k);
        if (sel != was) for (int i = 0; i < non; i++) if (on[i] == sel) { cur = i; wait_dead = 0; }   /* встали на отмеченный язык — поле печатает на нём */
    }
}

/* Настройки > Язык > Раскладки клавиатуры */
static void kset_btn(int x, int y, int w, const char *s, u16 bg) { gfx_round(x, y, w, 14, 4, bg); gfx_text_fit(x + 2, y + 3, s, WHITE, w - 4, 1); }
static void kset_draw(int x, int y)
{
    char t[60];
    kset_btn(x + 6, y + 2, 60, "<", BLUE);
    gfx_text(x + 74, y + 5, T("Keyboard layouts"), BLACK);
    for (int i = 0; i < NLAY; i++) kset_btn(x + 6 + i % 3 * 120, y + 21 + i / 3 * 16, 117, title(i, t, 0), is_on(i) ? BLUE : DARKGRAY);
    gfx_text_fit(x + 6, y + 156, T("Keyboard: Ctrl+Space switches layouts"), DARKGRAY, 350, 0);
    gfx_text_fit(x + 6, y + 173, T("Keyboard test:"), BLACK, 104, 0);
    gfx_rect(x + 112, y + 169, TEST_MAX * 8 + 6, 14, WHITE); gfx_frame(x + 112, y + 169, TEST_MAX * 8 + 6, 14, BLUE);
    gfx_text(x + 115, y + 172, test, BLACK);
    if (test_n < TEST_MAX) gfx_rect(x + 115 + test_n * 8, y + 171, 2, 10, BLUE);
    gfx_char(x + 332, y + 172, lays[on[cur]].id[0] - 32, BLUE); gfx_char(x + 340, y + 172, lays[on[cur]].id[1] - 32, BLUE);
}
static int kset_click(int x, int y)                              /* 0 — кнопка "назад" */
{
    if (y >= 2 && y < 16 && x >= 6 && x < 66) return 0;
    int c = (x - 6) / 120, r = (y - 21) / 16;
    if (x >= 6 && y >= 21 && c < 3 && r * 3 + c < NLAY) toggle(r * 3 + c);
    return 1;
}

/* Табличка по щелчку на индикаторе. 1 — просят добавить раскладку (открыть Настройки) */
static int popup(int x, int y)
{
    static char t[MAXON][60];
    const char *items[MAXON + 1];
    for (int i = 0; i < non; i++) items[i] = title(on[i], t[i], 0);
    items[non] = "Add a layout...";
    int n = non;
    menu_sel0 = cur;
    int k = desk_menu(items, n + 1, x, y);
    if (k >= 0 && k < n) { cur = k; wait_dead = 0; }
    return k == n;
}

static void kbd_sync(void)              /* места поменялись при нажатии: словарь, шрифт экрана установщика, файл */
{
    if (!pending) return;
    pending = 0;
    lang_reload();
    if (vga_ext_on) kbd_text_font(1);
    save();
}

long kbd_do(int op, long a, long b)
{
    static char id[3];
    switch (op) {
    case KBD_KEY:   return key((int)a);
    case KBD_NEXT:  wait_dead = 0; cur = (cur + 1) % non; return 0;
    case KBD_NAME:  kbd_sync(); id[0] = lays[on[cur]].id[0] - 32; id[1] = lays[on[cur]].id[1] - 32; return cur ? (long)id : 0;
    case KBD_LOAD:  ide_dma_init(); upd_boot(); load(); rux_tidy(); kguard_boot(); return 0;     /* при загрузке: и уборка старых программ (update.c), и проверка ядра (kguard.c) */
    case KBD_KRESTORE: return kguard_restore();
    case KBD_LXLOAD: return linux_load((const char *)a, (const char *)b);   /* (4.5) не раскладки: программы Linux (linux.c) */
    case KBD_LXSYS:  linux_sys((struct regs *)a); return 0;
    case KBD_RUXOK:  return rux_signed((const char *)a);
    case KBD_CAGEOK: return cage_ok((int)(b >> 1), (const char *)a, (int)(b & 1));
    case KBD_TASKGONE: box_gone((int)a); tls_task_gone((int)a); return 0;                       /* (4.5) задачу убили — её замок шифрования свободен */
    case KBD_CAGEDIR: return cage_dir((int)b, (char *)a);
    case KBD_RIGHT: return right_get((const char *)a, (int)b);                /* (4.6) права программ (rights.c) */
    case KBD_RIGHTSET: return right_set((const char *)a, (int)b);
    case KBD_WINOP: return win7_op((int)a, (int *)b);
    case KBD_DAILY: return crl_update(0);
    case KBD_PANEL: return a < IG_LIGHT && panel_fit((int)a) ? 1 : igpu_do((int)a, b);                                 /* (4.7) не раскладки: родной размер экрана (panelfit.c) */
    case KBD_RAID:  raid_cmd((char *)a); return 0;
    case KBD_GNOME: return gnome_op((int)a, b);
    case KBD_UPD:   return upd_op((int)a, (int *)b);                          /* (4.7) обновление (update.c) */
    case KBD_POPUP: return popup((int)a, (int)b);
    case KBD_DRAW:  kset_draw((int)a, (int)b); return 0;
    case KBD_CLICK: return kset_click((int)a, (int)b);
    case KBD_TEST:  { int r = test_key((int)a); kbd_sync(); return r; }
    }
    return 0;
}
