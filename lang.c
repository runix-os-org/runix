/* ============================================================
   lang.c — язык интерфейса: английский, русский, украинский, немецкий,
   французский или испанский.

   Везде, где рабочий стол рисует надпись, она проходит через T():
   если включён, например, немецкий, T("New folder") вернёт "Neuer Ordner".
   Переводы — в файлах /sys/ru.txt, uk.txt, de.txt, fr.txt, es.txt
   (из lang_ru.txt и т. д.), в UTF-8; при первом использовании они
   переводятся в наши коды букв (cyr.c).
   Переключить: Settings -> Language, или команда lang ru / uk / de / fr / es / en.
   ============================================================ */
#include "runix.h"

static const char *const codes[LANG_N] = { "en", "ru", "uk", "de", "fr", "es",
    "it", "pt", "pl", "nl", "tr", "cs", "sv", "ro", "hu", "id", "sw", "be", "bg", "kk",       /* (с 2.9) */
    "zh", "ja", "ko", "hi", "bn", "ar", "fa", "ur", "he", "el", "th", "vi", "ka", "hy", "am", "fi", "da", "nb", "hr", "sr" };   /* (с 3.0: Юникод) */
static const char *const names[LANG_N] = { "English", "Русский", "Українська", "Deutsch", "Français", "Español",
    "Italiano", "Português", "Polski", "Nederlands", "Türkçe", "Čeština", "Svenska", "Română", "Magyar",
    "Indonesia", "Kiswahili", "Беларуская", "Български", "Қазақша",
    "中文", "日本語", "한국어", "हिन्दी", "বাংলা", "العربية", "فارسی", "اردو", "עברית", "Ελληνικά",
    "ไทย", "Tiếng Việt", "ქართული", "Հայերեն", "አማርኛ", "Suomi", "Dansk", "Norsk", "Hrvatski", "Српски" };
static const char *const names_en[LANG_N] = { "English", "Russian", "Ukrainian", "German", "French", "Spanish",
    "Italian", "Portuguese", "Polish", "Dutch", "Turkish", "Czech", "Swedish", "Romanian", "Hungarian",
    "Indonesian", "Swahili", "Belarusian", "Bulgarian", "Kazakh",
    "Chinese", "Japanese", "Korean", "Hindi", "Bengali", "Arabic", "Persian", "Urdu", "Hebrew", "Greek",
    "Thai", "Vietnamese", "Georgian", "Armenian", "Amharic", "Finnish", "Danish", "Norwegian", "Croatian", "Serbian" };
/* название для текстового режима: родное, если его буквы есть в наших кодах, иначе английское */
void lang_name_text(int idx, char *out)
{
    if (idx < 0 || idx >= LANG_N) idx = 0;
    char t[48]; uni_from_utf8(names[idx], t, sizeof(t));
    if (uni_to_codes(t, out, 32)) return;
    ksprintf(out, "%s", names_en[idx]);
}
int lang_find(const char *code) { for (int i = 0; i < LANG_N; i++) if (!strcmp(codes[i], code)) return i; return -1; }

/* Словарь: файл /sys/КОД.txt (строки "английский<TAB>перевод" в UTF-8, его кладёт туда сборка).
   Читаем один раз для выбранного языка, переводы сразу переводим в наши коды букв. */
/* (4.3) было: 800 пар и черновик 64 КБ — а словарь вырос до 1100+ строк и 77 КБ: не загружался вовсе
   (весь интерфейс оставался английским). Теперь английскую строку не храним — только её отпечаток
   (хеш), а перевод — в pool (наши коды букв: русский — 1 байт на букву). */
#define MAX_PAIRS 2000
#define POOL (64 * 1024)
#define RAW_MAX 0x20000                            /* черновик в BIG(13): до 128 КБ (дальше там превью Галереи) */
static char pool[POOL];
static u32 en_h[MAX_PAIRS];
static u16 ru_o[MAX_PAIRS];
static int npairs, loaded, cur_lang = -1;
static u32 str_hash(const char *s) { u32 h = 2166136261u; while (*s) { h ^= (u8)*s++; h *= 16777619u; } return h; }

static void load_dict(void)
{
    loaded = 1;
    npairs = 0;
    char *raw = (char *)BIG(13);                   /* (3.3) черновик — в большой памяти (ядру 64 бит тесно) */
    char path[24];
    ksprintf(path, "/sys/%s.full", codes[cur_lang]);   /* (с 3.0) полный перевод из Магазина (пакет lang-XX) */
    int n = fs_ready() ? fs_read_file(path, pool, POOL - 1) : -1;
    if (n <= 0) {
        ksprintf(path, "/sys/%s.txt", codes[cur_lang]);
        n = fs_ready() ? fs_read_file(path, pool, POOL - 1) : -1;   /* (сначала в pool: файл может быть сжат) */
    }
    if (n <= 0) return;
    if (n >= 12 && !memcmp(pool, "RXZ1", 4)) {          /* сжатый (с 3.0): "RXZ1", размер, zlib */
        u32 sz = (u8)pool[4] | (u8)pool[5] << 8 | (u8)pool[6] << 16 | (u32)(u8)pool[7] << 24;
        if (sz > RAW_MAX - 1 || inflate((const u8 *)pool + 10, n - 10, (u8 *)raw, RAW_MAX - 1) != (int)sz) { klog("lang: the dictionary is too big or broken"); return; }
        n = sz;
    } else memcpy(raw, pool, n);
    raw[n] = 0;
    int used = 0;
    for (char *p = raw; *p && npairs < MAX_PAIRS; ) {
        char *line = p;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
        if (line[0] == '#') continue;
        char *tab = line;
        while (*tab && *tab != '\t') tab++;
        if (!*tab) continue;
        *tab = 0;
        int rl = strlen(tab + 1);
        if (used + rl + 3 > POOL) { klog("lang: the dictionary does not fit"); break; }
        en_h[npairs] = str_hash(line);
        ru_o[npairs] = (u16)used;
        uni_from_utf8(tab + 1, pool + used, rl + 2);    /* коды или метка + UTF-8 (китайский, арабский, ą ł...) */
        used += strlen(pool + used) + 1;
        npairs++;
    }
}

int lang_cur(void)
{
    if (cur_lang < 0) {
        if (!fs_ready()) return 0;                  /* диск ещё не готов — не запоминаем */
        int v = fs_setting_get(SET_LANG);
        cur_lang = v >= 0 && v < LANG_N ? v : 0;
    }
    return cur_lang;
}

int lang_is_ru(void) { return lang_cur() == 1; }
const char *lang_code(int idx) { return idx >= 0 && idx < LANG_N ? codes[idx] : "en"; }
void lang_name(int idx, char *out) { uni_from_utf8(names[idx >= 0 && idx < LANG_N ? idx : 0], out, 40); }

void lang_set(int idx)
{
    if (idx < 0 || idx >= LANG_N) idx = 0;
    cur_lang = idx;
    loaded = 0;
    npairs = 0;
    fs_setting_set(SET_LANG, idx);
    desk_redraw();
}

const char *T(const char *en)
{
    if (!en || !lang_cur()) return en;
    if (!loaded) load_dict();
    u32 h = str_hash(en);
    for (int i = 0; i < npairs; i++)
        if (en_h[i] == h) { const char *r = pool + ru_o[i]; return (u8)r[0] == UNI_MARK && !uni_ready() ? en : r; }   /* нет шрифта Юникода — по-английски */
    return en;
}

/* (с 3.0) T для текста буквами 8x8 (консоль, окно Terminal, заметка): перевод — только
   если все его буквы есть в нашей кодовой странице, иначе по-английски (не "???") */
const char *Tt(const char *en)
{
    const char *t = T(en);
    if ((u8)t[0] != UNI_MARK) return t;
    static char buf[4][256];
    static int k;
    char *o = buf[k++ & 3];
    return uni_to_codes(t, o, 256) ? o : en;
}

void cmd_lang(char *arg)
{
    if (arg[0]) {
        int found = -1;
        for (int i = 0; i < LANG_N; i++) if (strcmp(arg, codes[i]) == 0) found = i;
        if (found < 0) { kprintf("Usage: lang CODE, one of:"); for (int i = 0; i < LANG_N; i++) kprintf(" %s", codes[i]); kprintf("\n"); return; }
        lang_set(found);
    }
    kprintf("Interface language: %s (desktop windows and menus)\n", codes[lang_cur()]);
}

void lang_reload(void) { loaded = 0; }                 /* (с 3.0) поставили или убрали полный перевод */
