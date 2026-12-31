/* runi.c - Руни, ассистент Runix (с 3.3).

   Пишешь обычной фразой - "открой пейнт", "который час", "сделай темно",
   "сколько будет 12*7", "найди отчёт" - Руни понимает, чего ты хочешь,
   и делает это. Понимает нейросеть (файл /sys/runi.net, обучена на Mac:
   tools/runi/gen.py + train.c): фраза -> признаки (runi_feat.h) ->
   5760 нейронов (до 4.7 — 40) -> одно из желаний (runi_ids.inc). Без интернета.
   Название программы, файл, пример - ищем отдельно, по словам фразы.

   runi ФРАЗА - один вопрос; runi - разговор (пустая строка - выход).
   Русская фраза в терминале, которая не команда, - тоже к Руни.         */
#include "runix.h"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"   /* в таблице слов game/exact - чаще 0 */
#include "runi_feat.h"
#include "runi_ids.inc"

static int ru;                          /* отвечать по-русски */
#define S(r, e) (ru ? (r) : (e))


#define to_utf8 runix_to_utf8

/* ---------- нейросеть ----------
   Веса - файл /sys/runi.net (делает tools/runi/train.c):
   "RXZ1", "RUN3", H, K, ONE, ROWS (по 4 байта), длины кусков, куски (deflate): первый — w2[K*H] (int8), b1[H] (int16), b2[K] (int32),
   дальше w1 по ROWS признаков: на вес два бита (0, 1, 2 = минус один), h = 16 * сумма + b1. В хвосте файла — разговор (pack.py).
   Распаковываем по одному куску: всей сети сразу в памяти нет. Прежний вид (40 нейронов, до 4.7) — "RXZ1", размер, zlib:
   "RUNI", H, K, ONE, w1[RUNI_IN*H] (int8), w2, b1, b2.
   "RUN4" (5760 нейронов): то же, но ядро не держит файл целиком: "RXZ1", "RUN4", H, K, ONE, ROWS, длины кусков, куски:
   w1 по ROWS признаков; b1 + b2; w2 по строке на желание. Читаем с диска только нужные куски, по одному.
   Файл читаем на время вопроса в рабочий буфер команд (BIG(3)): ядру тесно держать его всегда. */
#define NET_BUF  ((u8 *)BIG(3))                          /* кусок распакованный */
#define NET_MAX  0x12000
#define NET_SUM  ((int *)(NET_BUF + NET_MAX))            /* нейроны */
#define NET_H    1024
#define NET_FILE (NET_BUF + 0x14000)                     /* сам файл, до NET_FMAX */
#define NET_FMAX 0x30000
_Static_assert(0x14000 + NET_FMAX <= BIG_SIZE && NET_MAX + NET_H * 4 <= 0x14000, "runi: сеть не влезает в BIG(3)");
static int RUNI_H, RUNI_OUT, RUNI_ONE = 1, runi_new;     /* runi_new — сеть 4.7 (спокойнее: порог уверенности ниже) */
static const signed char *runi_w1, *runi_w2;
static const short *runi_b1;
static const int *runi_b2;

/* (4.7) Live CD: на диске в памяти места почти нет — сеть лежит за ним (57..60 МБ никто больше не берёт: prog.c slot_usable) и живёт до выключения */
#define RUNI_RAM ((u8 *)0x3A00000)
static int ram_len, net_n, net4;                        /* net4 — сеть "RUN4": оценки желаний уже в net_L */
static int net_L[RI_COUNT];
#define N4_IN (NET_BUF + 0x18000)                       /* сжатый кусок, до N4_MAX */
#define N4_MAX 0x2C000
#define N4_H 6144
_Static_assert(0x18000 + N4_MAX <= BIG_SIZE && NET_MAX + N4_H * 4 <= 0x18000, "runi: RUN4 не влезает в BIG(3)");
static int net_part(const char *path, u32 off, void *b, int n)      /* кусок файла сети (или сети в памяти) */
{
    if (!ram_len) return fs_read_at(path, off, b, n) == n;
    if (off > (u32)ram_len || n > ram_len - (int)off) return 0;
    memcpy(b, RUNI_RAM + off, n);
    return 1;
}
/* 1 — посчитали, 0 — файл испорчен */
static int net_run4(const char *path, int size, const int *f, int nf)
{
    u32 v[4], len[256], at;
    int *h = NET_SUM, b2[RI_COUNT];
    if (!net_part(path, 8, v, 16)) return 0;
    int H = v[0], K = v[1], R = v[3], parts;
    if (H < 4 || H > N4_H || (H & 3) || K != RI_COUNT || (int)v[2] < 1 || R < 8 || R > RUNI_IN || R * H / 4 > NET_MAX) return 0;
    parts = (RUNI_IN + R - 1) / R;
    if (parts + 1 + K > 256 || !net_part(path, 24, len, 4 * (parts + 1 + K))) return 0;
    at = 24 + 4 * (parts + 1 + K);
    memset(h, 0, H * 4);
    for (int p = 0; p < parts + 1 + K; at += len[p++]) {
        int from = p * R, w1 = p < parts, used = !w1;
        if (len[p] > N4_MAX || at + len[p] > (u32)size) return 0;
        for (int a = 0; w1 && a < nf; a++) if (f[a] >= from && f[a] < from + R) used = 1;
        if (!used) continue;
        int want = w1 ? (from + R > RUNI_IN ? RUNI_IN - from : R) * (H / 4) : p == parts ? 2 * H + 4 * K : H;
        if (!net_part(path, at, N4_IN, len[p]) || inflate(N4_IN, len[p], NET_BUF, NET_MAX) != want) return 0;
        if (w1) for (int a = 0; a < nf; a++) {
            if (f[a] < from || f[a] >= from + R) continue;
            const u8 *q = NET_BUF + (f[a] - from) * (H / 4);
            for (int j = 0; j < H; j += 4, q++) if (*q) for (int b = 0; b < 4; b++) { int w = *q >> 2 * b & 3; h[j + b] += w == 2 ? -16 : w << 4; }
        } else if (p == parts) {
            for (int j = 0; j < H; j++) h[j] += ((const short *)NET_BUF)[j];
            memcpy(b2, NET_BUF + 2 * H, 4 * K);
        } else {
            int s = b2[p - parts - 1];
            const signed char *w = (const signed char *)NET_BUF;
            for (int j = 0; j < H; j++) if (h[j] > 0) s += w[j] * h[j];
            net_L[p - parts - 1] = s;
        }
    }
    RUNI_H = H; RUNI_OUT = K; RUNI_ONE = v[2];
    runi_new = net4 = 1;
    net_n = size;
    return 1;
}

/* net_n — размер прочитанного файла (хвост — разговор) */
static int net_head(const u8 *w2, int h, int k, int one)
{
    if (h < 1 || h > NET_H || (h & 3) || k != RI_COUNT || one < 1) return 0;
    RUNI_H = h; RUNI_OUT = k; RUNI_ONE = one;
    runi_w2 = (const signed char *)w2;
    runi_b1 = (const short *)(w2 + k * h);
    runi_b2 = (const int *)(w2 + k * h + 2 * h);
    return k * h + 2 * h + 4 * k;                       /* сколько всё это занимает */
}
/* Прочитать файл и посчитать нейроны для признаков f (nf штук) в NET_SUM (без b1). 0 — сети нет или файл испорчен */
static int net_run(const int *f, int nf)
{
    u8 *z = NET_FILE;
    const char *path = runi_path();
    u32 fsz = 0;
    net4 = 0;
    if (path && (ram_len || fs_stat(path, &fsz) == 1) && net_part(path, 0, z, 8) && !memcmp(z, "RXZ1RUN4", 8)) return net_run4(path, ram_len ? ram_len : (int)fsz, f, nf);
    int n = path && !ram_len ? fs_read_file(path, z, NET_FMAX) : -1, *sum = NET_SUM;
    if (ram_len && ram_len <= NET_FMAX) memcpy(z, RUNI_RAM, n = ram_len);
    net_n = 0;
    if (n < 100 || memcmp(z, "RXZ1", 4)) return 0;
    memset(sum, 0, NET_H * 4);
    u32 v[6];
    memcpy(v, z + 4, sizeof v - 4);
    if (memcmp(z + 4, "RUN3", 4)) {                     /* прежняя сеть */
        if (v[0] > NET_MAX || inflate(z + 10, n - 10, NET_BUF, NET_MAX) != (int)v[0]) return 0;
        const int *h = (const int *)NET_BUF;
        if (h[0] != 0x494E5552 || h[1] < 1 || h[1] > 64) return 0;
        runi_w1 = (const signed char *)(NET_BUF + 16);
        int l = net_head(NET_BUF + 16 + RUNI_IN * h[1], h[1], h[2], h[3]);
        if (!l || 16 + RUNI_IN * RUNI_H + l != (int)v[0]) return 0;
        for (int a = 0; a < nf; a++) for (int j = 0; j < RUNI_H; j++) sum[j] += runi_w1[f[a] * RUNI_H + j];
        runi_new = 0;
        net_n = n;
        return 1;
    }
    int H = v[1], K = v[2], one = v[3], R = v[4];
    if (H < 4 || H > NET_H || (H & 3) || R < 16 || R > RUNI_IN || R * H / 4 > NET_MAX || K != RI_COUNT) return 0;
    int parts = 1 + (RUNI_IN + R - 1) / R, at = 24 + 4 * parts, at0 = at;
    if (at > n) return 0;
    for (int p = 0; p <= parts; p++) {                  /* сначала веса по кускам, голова — последней: она должна остаться в памяти */
        int k = p == parts ? 0 : p;
        u32 l;
        memcpy(&l, z + 24 + 4 * k, 4);
        if (p == parts) at = at0;
        if (l > (u32)(n - at)) return 0;
        if (p) {
            int want = k ? ((k * R > RUNI_IN ? RUNI_IN : k * R) - (k - 1) * R) * (H / 4) : K * H + 2 * H + 4 * K, from = (k - 1) * R, used = !k;
            for (int a = 0; a < nf; a++) if (f[a] >= from && f[a] < from + R) used = 1;
            if (used && (want > NET_MAX || inflate(z + at, l, NET_BUF, NET_MAX) != want)) return 0;
            if (k) for (int a = 0; a < nf; a++) {
                if (f[a] < from || f[a] >= from + R) continue;
                const u8 *q = NET_BUF + (f[a] - from) * (H / 4);
                for (int j = 0; j < H; j += 4, q++) for (int b = 0; b < 4; b++) { int w = *q >> 2 * b & 3; sum[j + b] += w == 2 ? -16 : w << 4; }
            }
        }
        at += l;
    }
    if (!net_head(NET_BUF, H, K, one)) return 0;
    runi_new = 1;
    net_n = n;
    return 1;
}

/* где лежит нейросеть: на системном диске, а если там тесно (дискета) — на /data, флешке или папке Mac */
const char *const runi_places[] = { "/sys/runi.net", "/data/runi.net", "/usb/runi.net", "/mac/runi.net", 0 };
int runi_ram_put(const void *buf, int n)                /* n = 0 — забыть; 1 — получилось */
{
    ram_len = 0;
    if (!n) return 1;
    if (!ramdisk_active() || n > RUNI_RAM_MAX) return 0;
    memcpy(RUNI_RAM, buf, n);
    ram_len = n;
    return 1;
}
const char *runi_path(void)
{
    u32 sz;
    if (ram_len) return "memory";
    if (!fs_ready()) return 0;
    for (int i = 0; runi_places[i]; i++) if (fs_stat(runi_places[i], &sz) == 1) return runi_places[i];
    return 0;
}
int runi_installed(void) { return runi_path() != 0; }
static int neurons(void) { return RUNI_H ? RUNI_H : 360; }   /* сколько их в файле */

/* -1 - нет файла с весами */
static int runi_classify(const char *s, int *margin)
{
    int f[RUNI_MAXF], n = runi_features(s, f);
    if (!net_run(f, n)) return -1;
    int *h = NET_SUM, L[RI_COUNT] = { 0 };
    int best = 0, second = -1;
    for (int j = 0; !net4 && j < RUNI_H; j++) h[j] += runi_b1[j];
    for (int k = 0; k < RUNI_OUT; k++) {
        if (net4) { L[k] = net_L[k]; if (L[k] > L[best]) best = k; continue; }
        int v = runi_b2[k];
        const signed char *w = runi_w2 + k * RUNI_H;
        for (int j = 0; j < RUNI_H; j++) if (h[j] > 0) v += w[j] * h[j];
        L[k] = v;
        if (v > L[best]) best = k;
    }
    for (int k = 0; k < RUNI_OUT; k++) if (k != best && (second < 0 || L[k] > L[second])) second = k;
    *margin = L[best] - L[second];
    return n ? best : RI_UNKNOWN;
}

/* ---------- слова фразы ---------- */
#define MAXW 24
#define RUNI_MEM (BIG(7) + 0x30000)     /* 32 КБ до BT_MEM: переписка, строки окна, с 0x6800 — буферы слов и вывода (4.7: ядру 64 бит тесно) */
static unsigned (*const wl)[24] = (unsigned (*)[24])(RUNI_MEM + 0x7000);   /* буквы слова (маленькие) */
static int wn[MAXW], nw;

static void split_words(const char *s)
{
    unsigned L[200];
    int n = runi_letters(s, L, 196), i = 0;
    nw = 0;
    while (i < n && nw < MAXW) {
        int k = 0;
        while (i < n && L[i]) { if (k < 23) wl[nw][k++] = L[i]; i++; }
        wn[nw++] = k;
        i++;
    }
}

/* похоже ли начало слова на образец (с одной опечаткой, если образец длинный) */
static int word_like(int w, const char *pat, int exact)
{
    unsigned p[24];
    int pn = runi_letters(pat, p, 23);
    if (pn > wn[w] || (exact && pn != wn[w])) return 0;
    int diff = 0;
    for (int k = 0; k < pn; k++) if (wl[w][k] != p[k]) diff++;
    if (!diff) return 1;
    if (pn < 5 || exact) return 0;
    if (diff == 1) return 1;                            /* одна буква не та */
    for (int k = 0; k + 1 < pn; k++)                    /* две буквы переставлены / одна лишняя / одной нет */
        if (wl[w][k] != p[k]) {
            int sw = wl[w][k] == p[k + 1] && wl[w][k + 1] == p[k], ok = 1;
            for (int m = k + 2; m < pn && ok; m++) if (wl[w][m] != p[m]) ok = 0;
            if (sw && ok) return 1;
            ok = 1; for (int m = k; m < pn && ok; m++) if (wl[w][m + 1] != p[m]) ok = 0;     /* лишняя */
            if (ok && wn[w] > pn) return 1;
            ok = 1; for (int m = k + 1; m < pn && ok; m++) if (wl[w][m - 1] != p[m]) ok = 0; /* нет буквы */
            return ok;
        }
    return 0;
}

/* ---------- программы и игры ---------- */
struct alias { const char *word; const char *app; char game, exact; };
static const struct alias aliases[] = {
    { "пейнт", "Paint" }, { "paint", "Paint" }, { "рисов", "Paint" }, { "рисун", "Paint" },
    { "блокнот", "Notepad" }, { "notepad", "Notepad" }, { "word", "Notepad", 0, 1 }, { "ворд", "Notepad" }, { "текстов", "Notepad" },
    { "калькул", "Calc" }, { "calc", "Calc" }, { "посчит", "Calc" },
    { "файлы", "Files" }, { "файлов", "Files" }, { "files", "Files" }, { "проводн", "Files" }, { "папк", "Files" },
    { "браузер", "Browser" }, { "browser", "Browser" }, { "интернет", "Browser" }, { "internet", "Browser" }, { "chrome", "Browser" },
    { "хром", "Browser" }, { "web", "Browser", 0, 1 }, { "сайт", "Browser" }, { "гугл", "Browser" }, { "google", "Browser" },
    { "термин", "Terminal" }, { "terminal", "Terminal" }, { "консол", "Terminal" }, { "console", "Terminal" },
    { "настрой", "Settings" }, { "settings", "Settings" }, { "параметр", "Settings" },
    { "календ", "Calendar" }, { "calendar", "Calendar" },
    { "часы", "Clock" }, { "clock", "Clock" }, { "будильн", "Clock" }, { "alarm", "Clock" }, { "таймер", "Clock" }, { "timer", "Clock" },
    { "почт", "Mail" }, { "mail", "Mail" }, { "email", "Mail" }, { "письм", "Mail" },
    { "плеер", "Player" }, { "player", "Player" }, { "музык", "Player" }, { "music", "Player" }, { "песн", "Player" },
    { "видео", "Video" }, { "video", "Video" }, { "фильм", "Video" }, { "movie", "Video" },
    { "таблиц", "Table" }, { "excel", "Table" }, { "эксель", "Table" }, { "spreadsheet", "Table" }, { "table", "Table" },
    { "погод", "Weather" }, { "weather", "Weather" },
    { "магазин", "Store" }, { "store", "Store" },
    { "диспетч", "Tasks" }, { "задач", "Tasks" }, { "task", "Tasks" },
    { "монитор", "Monitor" }, { "monitor", "Monitor" },
    { "командир", "Commander" }, { "commander", "Commander" },
    { "корзин", "Trash" }, { "trash", "Trash" }, { "bin", "Trash", 0, 1 },
    { "читалк", "Reader" }, { "reader", "Reader" },
    { "галер", "Gallery" }, { "gallery", "Gallery" }, { "альбом", "Gallery" },
    { "просмотр", "Viewer" }, { "картинк", "Viewer" }, { "фото", "Viewer" }, { "viewer", "Viewer" }, { "image", "Viewer" }, { "picture", "Viewer" },
    { "пиртьюб", "YouTube" }, { "peertube", "YouTube" }, { "ютуб", "YouTube" }, { "youtube", "YouTube" },
    { "композит", "Composer" }, { "composer", "Composer" },
    { "вайфай", "Wi-Fi" }, { "wifi", "Wi-Fi" }, { "вай", "Wi-Fi", 0, 1 },
    { "систем", "System" }, { "system", "System" },
    { "заставк", "Saver" }, { "saver", "Saver" },
    { "рекорд", "Records" }, { "records", "Records" },
    { "утилит", "Utility" },
    /* игры */
    { "змей", "Snake", 1 }, { "змея", "Snake", 1 }, { "snake", "Snake", 1 },
    { "тетрис", "Tetris", 1 }, { "tetris", "Tetris", 1 },
    { "шахмат", "Chess", 1 }, { "chess", "Chess", 1 },
    { "сапер", "Mines", 1 }, { "mines", "Mines", 1 },
    { "2048", "2048", 1 },
    { "танк", "Tanks", 1 }, { "tank", "Tanks", 1 },
    { "гонк", "Race", 1 }, { "race", "Race", 1 }, { "машинк", "Race", 1 },
    { "понг", "Pong", 1 }, { "pong", "Pong", 1 }, { "пинг", "Pong", 1, 1 },
    { "шашк", "Checkers", 1 }, { "checkers", "Checkers", 1 },
    { "пасьянс", "Solitaire", 1 }, { "solitaire", "Solitaire", 1 }, { "карты", "Solitaire", 1 },
    { "лабиринт", "Maze", 1 }, { "maze", "Maze", 1 },
    { "арканоид", "Arkanoid", 1 }, { "arkanoid", "Arkanoid", 1 },
    { "морск", "Battleship", 1 }, { "battleship", "Battleship", 1 },
    { "сокобан", "Sokoban", 1 }, { "sokoban", "Sokoban", 1 },
    { "крестик", "XO", 1 }, { "tic", "XO", 1, 1 }, { "xo", "XO", 1, 1 },
    { "крот", "Moles", 1 }, { "moles", "Moles", 1 },
    { "захватч", "Invaders", 1 }, { "invaders", "Invaders", 1 },
    { "прыж", "Jump", 1 }, { "jump", "Jump", 1 }, { "платформ", "Jump", 1 },
    { "блоки", "Blocks", 1 }, { "blocks", "Blocks", 1 },
    { "пианино", "Piano", 1 }, { "piano", "Piano", 1 },
    { "пэкмен", "Kolobok", 1 }, { "пакман", "Kolobok", 1 }, { "пекмен", "Kolobok", 1 }, { "pacman", "Kolobok", 1 }, { "pac-man", "Kolobok", 1 }, { "колобок", "Kolobok", 1 }, { "kolobok", "Kolobok", 1 }, { "paddle", "Paddle", 1 },
    { "дум", "doom", 2, 1 }, { "doom", "doom", 2 }, { "квейк", "quake", 2 }, { "quake", "quake", 2 },
};
#define NALIAS ((int)(sizeof(aliases) / sizeof(aliases[0])))

/* какую программу назвали: номер в aliases или -1 (самое длинное совпадение) */
static int find_alias(int games_only)
{
    int best = -1, bl = 0;
    for (int a = 0; a < NALIAS; a++) {
        if (games_only && !aliases[a].game) continue;
        int l = strlen(aliases[a].word);
        for (int w = 0; w < nw; w++)
            if (l > bl && word_like(w, aliases[a].word, aliases[a].exact)) { best = a; bl = l; }
    }
    return best;
}

static int app_index(const char *name)
{
    for (int i = 0; i < app_count; i++) if (!strcmp(apps[i].name, name)) return i;
    return -1;
}

static int win_busy;                    /* отвечаем в окне Руни (на столе) */
static int last_app = -1;               /* (3.3) что открыли последним — для "закрой его" */
static int in_desk(void) { return putch_hook != 0 || win_busy; }

static void say(const char *fmt, ...);

static void open_alias(int a)
{
    const struct alias *al = &aliases[a];
    if (al->game == 2) {                                /* порты из Магазина: /bin/doom */
        char path[FS_PATH_MAX], cmd[16];
        if (fs_ready() && find_program(al->app, path)) {
            say(S("Запускаю %s!", "Starting %s!"), al->app);
            memcpy(cmd, al->app, strlen(al->app) + 1);
            shell_exec(cmd);
        } else say(S("%s пока не установлен. Откройте Магазин и нажмите \"Установить\".", "%s is not installed yet. Open the Store and install it."), al->app);
        return;
    }
    int i = app_index(al->app);
    if (i < 0) { say(S("Не нашёл программу %s.", "Can not find %s."), al->app); return; }
    if (!in_desk()) {
        say(S("%s работает в RuniDesk. Наберите desk, а там спросите меня снова (runi в терминале).",
              "%s works in RuniDesk. Type desk, then ask me again (runi in the Terminal)."), al->app);
        return;
    }
    say(S(al->game ? "Запускаю игру %s. Удачи!" : "Открываю %s.", al->game ? "Starting %s. Good luck!" : "Opening %s."), T(al->app));
    last_app = i;                                       /* (3.3) для "закрой его" */
    desk_open(i);
}

/* ---------- вывод ----------
   Строки в этом файле — UTF-8, а экран Runix ждёт свои коды букв (cyr.c) */
static const char *C(const char *u)
{
    char (*const b)[512] = (char (*)[512])(RUNI_MEM + 0x6800);   /* 4 штуки */
    static int k;
    char *o = b[k++ & 3];
    utf8_to_codes(u, o, sizeof b[0]);
    return o;
}

static void say(const char *fmt, ...)
{
    va_list ap;
    shell_set_color(LIGHTCYAN);
    kprintf("%s: ", C(S("Руни", "Runi")));
    shell_set_color(0);
    va_start(ap, fmt);
    kvprintf(C(fmt), ap);
    va_end(ap);
    kprintf("\n");
}

static int confirm(const char *what)
{
    char a[16], u[40];
    if (in_desk()) return desk_confirm(C(what));        /* на столе - окно "Да / Нет" */
    shell_set_color(YELLOW);
    kprintf("%s %s ", C(what), C(S("(да/нет)", "(yes/no)")));
    shell_set_color(0);
    shell_read_line(a, sizeof a, 0);
    to_utf8(a, u, sizeof u);
    split_words(u);
    if (!nw) return 0;
    return word_like(0, "да", 0) || word_like(0, "д", 1) || word_like(0, "yes", 0) || word_like(0, "y", 1) || word_like(0, "ага", 0) || word_like(0, "конечно", 0);
}

static void run(const char *cmd)
{
    char b[64];
    memcpy(b, cmd, strlen(cmd) + 1);
    shell_exec(b);
}

/* ---------- маленькие умения ---------- */
static const char *mon_ru[12] = { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября", "октября", "ноября", "декабря" };
static const char *mon_en[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
static const char *day_ru[7] = { "воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота" };
static const char *day_en[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

static int weekday(int y, int m, int d)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

/* (4.7) числа словами — цифрами: "двадцать пять плюс три" -> "25 плюс 3". Падежи: конечная "и" = "ь" (пяти, двадцати) */
static const struct { const char *w; int v; } num_w[] = {
    { "ноль", 0 }, { "нуль", 0 }, { "один", 1 }, { "одна", 1 }, { "одного", 1 }, { "два", 2 }, { "две", 2 }, { "двух", 2 }, { "три", 3 }, { "трех", 3 },
    { "четыре", 4 }, { "четырех", 4 }, { "пять", 5 }, { "шесть", 6 }, { "семь", 7 }, { "восемь", 8 }, { "восьмь", 8 }, { "девять", 9 }, { "десять", 10 },
    { "одиннадцать", 11 }, { "двенадцать", 12 }, { "тринадцать", 13 }, { "четырнадцать", 14 }, { "пятнадцать", 15 }, { "шестнадцать", 16 },
    { "семнадцать", 17 }, { "восемнадцать", 18 }, { "девятнадцать", 19 }, { "двадцать", 20 }, { "тридцать", 30 }, { "сорок", 40 }, { "сорока", 40 },
    { "пятьдесят", 50 }, { "шестьдесят", 60 }, { "семьдесят", 70 }, { "восемьдесят", 80 }, { "девяносто", 90 }, { "девяноста", 90 }, { "сто", 100 }, { "ста", 100 },
    { "двести", 200 }, { "триста", 300 }, { "четыреста", 400 }, { "пятьсот", 500 }, { "шестьсот", 600 }, { "семьсот", 700 }, { "восемьсот", 800 }, { "девятьсот", 900 },
    { "двухсот", 200 }, { "трехсот", 300 }, { "четырехсот", 400 }, { "пятисот", 500 }, { "шестисот", 600 }, { "семисот", 700 }, { "восьмисот", 800 }, { "девятисот", 900 },
    { "пятидесять", 50 }, { "шестидесять", 60 }, { "семидесять", 70 }, { "восьмидесять", 80 }, { "одну", 1 }, { "одной", 1 }, { "тысяча", 1000 }, { "тысячи", 1000 }, { "тысяч", 1000 }, { "тысячу", 1000 }, { "миллион", 1000000 }, { "миллиона", 1000000 }, { "миллионов", 1000000 },
    { "zero", 0 }, { "one", 1 }, { "two", 2 }, { "three", 3 }, { "four", 4 }, { "five", 5 }, { "six", 6 }, { "seven", 7 }, { "eight", 8 }, { "nine", 9 }, { "ten", 10 },
    { "eleven", 11 }, { "twelve", 12 }, { "thirteen", 13 }, { "fourteen", 14 }, { "fifteen", 15 }, { "sixteen", 16 }, { "seventeen", 17 }, { "eighteen", 18 }, { "nineteen", 19 },
    { "twenty", 20 }, { "thirty", 30 }, { "forty", 40 }, { "fifty", 50 }, { "sixty", 60 }, { "seventy", 70 }, { "eighty", 80 }, { "ninety", 90 },
    { "hundred", 100 }, { "thousand", 1000 }, { "million", 1000000 },
};
static int num_word(const char *w)                      /* -1 — не число */
{
    split_words(w);
    if (nw != 1) return -1;
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned i = 0; i < sizeof num_w / sizeof *num_w; i++) if (word_like(0, num_w[i].w, 1)) return num_w[i].v;
        if (wl[0][wn[0] - 1] != 0x438) break;           /* "и" -> "ь" */
        wl[0][wn[0] - 1] = 0x44C;
    }
    return -1;
}
static int has_part(const char *s, const char *const *w);
static void num_words(const char *s, char *out, int max)
{
    int n = 0, on = 0, last = 0;                        /* last — самая маленькая часть числа: дальше может идти только меньшая */
    u32 sum = 0, cur = 0;
    static const char *const two[] = { "add ", "sum ", "multipl", 0 };   /* add one hundred and five — это два числа */
    int andj = !has_part(s, two);
    while (*s || on) {
        int l = 0;
        while (((unsigned char)s[l] | 32) >= 'a' && !(s[l] >= '0' && s[l] <= '9') && s[l] != '^' && s[l] != '_') l++;
        char w[40];
        if (l && l < 40) {
            memcpy(w, s, l); w[l] = 0;
            if (on && last == 100 && andj && l == 3 && !memcmp(w, "and", 3)) { s += l; while (*s == ' ') s++; continue; }   /* one hundred and five */
            int v = num_word(w);
            if (v >= 0) {
                int big = v >= 1000, hund = v == 100 && (w[0] | 32) == 'h';
                int joins = on && (big ? cur && cur < 1000 && (!sum || sum >= (u32)v * 1000) : hund ? cur && cur < 10 : v && v < last);
                if (on && !joins) { ksprintf(out + n, "%u ", sum + cur); n += strlen(out + n); on = 0; }
                if (!on) { sum = cur = 0; }
                if (n + 14 > max) break;
                if (big) { sum += (cur ? cur : 1) * v; cur = 0; last = 1000; }
                else if (hund) { cur = (cur ? cur : 1) * 100; last = 100; }
                else { cur += v; last = v >= 100 ? 100 : v >= 20 ? 10 : 1; }
                on = 1;
                s += l;
                while (*s == ' ') s++;
                continue;
            }
        }
        if (on) { ksprintf(out + n, "%u ", sum + cur); n += strlen(out + n); on = 0; }
        if (!l) l = 1;
        if (!*s || n + l + 14 > max) break;
        memcpy(out + n, s, l); n += l; s += l;
    }
    out[n] = 0;
}
/* (4.7) действие названо до чисел: "раздели 144 на 12", "вычти 5 из 20", "сложи 5 и 6"; и "18 процентов от 200".
   Только два числа и без знаков; пример пишем в e. 0 — фраза не такая */
static int calc_words(const char *s, char *e)
{
    char num[2][16], w[2][120];                         /* w[0] — слова до первого числа, w[1] — между числами */
    int k = 0, l = 0, pct = 0;
    for (const char *p = s; *p; ) {
        if (*p >= '0' && *p <= '9') {
            int d = 0;
            if (k == 2) return 0;
            while ((*p >= '0' && *p <= '9') || ((*p == '.' || *p == ',') && p[1] >= '0' && p[1] <= '9')) { if (d == 15) return 0; num[k][d++] = *p == ',' ? '.' : *p; p++; }
            num[k][d] = 0; w[k][l] = 0; k++; l = 0;
            continue;
        }
        if (*p == '+' || *p == '-' || *p == '*' || *p == '/' || *p == '^' || *p == '(') return 0;
        if (*p == '%') pct = 1;
        if (k < 2) { if (l == 119) return 0; w[k][l++] = *p; }
        p++;
    }
    if (k != 2) return 0;
    int from = 0, op = 0;
    split_words(w[1]);
    for (int i = 0; i < nw; i++) {
        if (word_like(i, "процент", 0) || word_like(i, "percent", 0)) pct = 1;
        if (word_like(i, "из", 1) || word_like(i, "от", 1) || word_like(i, "from", 1) || word_like(i, "of", 1)) from = 1;
    }
    if (pct && from) { ksprintf(e, "%s*%s/100", num[0], num[1]); return 1; }
    if (pct) return 0;
    split_words(w[0]);
    for (int i = 0; i < nw; i++) {
        if (word_like(i, "слож", 0) || word_like(i, "прибав", 0) || word_like(i, "add", 1)) op = '+';
        else if (word_like(i, "вычт", 0) || word_like(i, "вычест", 0) || word_like(i, "отним", 0) || word_like(i, "subtract", 1)) op = '-';
        else if (word_like(i, "умнож", 0) || word_like(i, "multipl", 0)) op = '*';
        else if (word_like(i, "раздел", 0) || word_like(i, "подел", 0) || word_like(i, "divid", 0)) op = '/';
    }
    if (!op) return 0;
    int sw = op == '-' && from;                         /* "вычти 5 из 20" — это 20-5 */
    ksprintf(e, "%s%c%s", num[sw], op, num[!sw]);
    return 1;
}
static void do_calc(const char *s0)
{
    char e[80], s[400];
    num_words(s0, s, sizeof s);
    int n = 0, digits = 0;
    split_words(s);
    /* знаки - из самой фразы; слова "плюс", "умножить" - в знаки */
    const unsigned char *p = (const unsigned char *)s;
    if (calc_words(s, e)) { digits = 1; n = strlen(e); p = (const unsigned char *)""; }
    while (*p && n < 70) {
        if ((*p >= '0' && *p <= '9') || *p == '.' || *p == ',' || *p == '(' || *p == ')' || *p == '+' || *p == '-' || *p == '*' || *p == '/' || *p == '^' || *p == '%') {
            if (*p >= '0' && *p <= '9') digits++;
            e[n++] = *p == ',' ? '.' : *p;
            p++;
            continue;
        }
        /* слово: прочитать до пробела */
        const unsigned char *q = p;
        while (*q && *q != ' ' && !(*q >= '0' && *q <= '9') && !(*q == '+' || *q == '-' || *q == '*' || *q == '/' || *q == '(' || *q == ')' || *q == '^' || *q == '%')) q++;
        if (q > p) {
            char w[32]; int l = q - p < 31 ? q - p : 31;
            memcpy(w, p, l); w[l] = 0;
            split_words(w);
            if (nw) {
                if (word_like(0, "плюс", 0) || word_like(0, "plus", 1) || word_like(0, "прибав", 0)) e[n++] = '+';
                else if (word_like(0, "минус", 0) || word_like(0, "minus", 1) || word_like(0, "отним", 0) || word_like(0, "вычест", 0)) e[n++] = '-';
                else if (word_like(0, "умнож", 0) || word_like(0, "times", 1) || word_like(0, "x", 1) || word_like(0, "х", 1)) e[n++] = '*';
                else if (word_like(0, "раздел", 0) || word_like(0, "подел", 0) || word_like(0, "делить", 0) || word_like(0, "divid", 0)) e[n++] = '/';
                else if (word_like(0, "корень", 0) || word_like(0, "sqrt", 1)) { memcpy(e + n, "sqrt", 4); n += 4; }
            }
            p = q;
        } else p++;
    }
    e[n] = 0;
    char out[40];
    const char *err;
    int sign = 0;                                       /* (4.7) одно число без действия — не пример */
    for (int k = 0; k < n; k++) if (!(e[k] >= '0' && e[k] <= '9') && e[k] != '.') sign = 1;
    if (!digits || !sign) { say(S("Что посчитать? Например: сколько будет 12*7", "What should I calculate? For example: what is 12*7")); return; }
    if (calc_eval(e, out, &err)) say("%s = %s", e, out);
    else say(S("Не получилось посчитать %s: %s.", "Can not calculate %s: %s."), e, err);
}

/* поиск файла по части имени: обход папок (до 6 уровней) */
#define lvl ((struct fs_item (*)[80])(BIG(3) + 0x20000))   /* 6 уровней по 80 - 29 КБ; поверх весов: к этому времени ответ сети уже получен */
static int found;
static unsigned qry[48];
static int qn;

static int name_has(const char *name)
{
    unsigned L[60];
    char u[110];
    to_utf8(name, u, sizeof u);                         /* имена файлов - в кодах Runix */
    int n = runi_letters(u, L, 58);
    for (int i = 0; i + qn <= n; i++) {
        int k = 0;
        while (k < qn && L[i + k] == qry[k]) k++;
        if (k == qn) return 1;
    }
    return 0;
}

static void walk(const char *dir, int depth)
{
    if (depth >= 6 || found >= 12) return;
    int n = fs_list(dir, lvl[depth], 80);
    for (int i = 0; i < n && found < 12; i++) {
        char path[FS_PATH_MAX];
        if (strlen(dir) + strlen(lvl[depth][i].name) + 2 >= FS_PATH_MAX) continue;
        ksprintf(path, "%s%s%s", dir, dir[1] ? "/" : "", lvl[depth][i].name);
        if (name_has(lvl[depth][i].name)) {
            if (!found) say(S("Нашёл:", "Found:"));
            kprintf("   %s%s\n", path, lvl[depth][i].is_dir ? "/" : "");
            found++;
        }
        if (lvl[depth][i].is_dir && !(depth == 0 && (!strcmp(lvl[0][i].name, "mac") || !strcmp(lvl[0][i].name, "usb") || !strcmp(lvl[0][i].name, "dev"))))
            walk(path, depth + 1);
    }
}

static void do_find(const char *s)
{
    static const char *stop[] = { "найди", "найти", "файл", "файлы", "где", "поиск", "ищи", "искать", "лежит", "документ", "куда", "я", "сохранил",
        "мой", "мне", "руни", "пожалуйста", "пж", "find", "file", "search", "where", "is", "look", "for", "locate", "my", "the", "please", "runi", 0 };
    qn = 0;
    split_words(s);
    for (int w = 0; w < nw; w++) {
        int st = 0;
        for (int k = 0; stop[k] && !st; k++) st = word_like(w, stop[k], 1);
        if (!st) { for (int k = 0; k < wn[w] && qn < 47; k++) qry[qn++] = wl[w][k]; break; }   /* первое "своё" слово */
    }
    if (!qn) { say(S("Какой файл найти? Например: найди отчёт", "Which file? For example: find report")); return; }
    if (!fs_ready()) { say(S("Диска нет - искать негде.", "No disk to search.")); return; }
    found = 0;
    walk("/", 0);
    if (!found) say(S("Ничего не нашёл. Попробуйте часть имени.", "Nothing found. Try a part of the name."));
}

static const char *jokes_ru[] = {
    "Почему программисты путают Хэллоуин и Рождество? Потому что 31 OCT = 25 DEC.",
    "Компьютер никогда не устаёт. Он просто иногда зависает подумать о жизни.",
    "— Руни, ты умеешь шутить? - Умею, но только в двоичной системе: 101010!",
    "Я бы рассказал шутку про UDP, но не уверен, что она до вас дойдёт.",
    "У меня всего %d нейронов, но зато все они думают о вас.",
    "Лучший антивирус - выключенный компьютер. Но тогда со мной не поговорить!",
};
static const char *jokes_en[] = {
    "Why do programmers mix up Halloween and Christmas? Because 31 OCT = 25 DEC.",
    "I would tell you a UDP joke, but you might not get it.",
    "I only have %d neurons, but all of them think about you.",
    "There are 10 kinds of people: those who know binary and those who don't.",
};

/* (4.1) Руни "думает": на трудный вопрос — не сразу, с точками */
static void think(void)
{
    static const char *const ru_t[] = { "Руни думает", "вспоминает, чему её научили", "собирает ответ из %d нейронов" };
    static const char *const en_t[] = { "Runi is thinking", "remembering what she was taught", "putting the answer together from %d neurons" };
    for (int k = 0; k < 3; k++) {
        shell_set_color(DARKGRAY);
        kprintf(C(ru ? ru_t[k] : en_t[k]), neurons());
        for (int d = 0; d < 4; d++) { if (in_desk()) desk_flush(); sleep_ms(350); kprintf("."); }
        kprintf("\n");
        shell_set_color(0);
    }
}
static void do_help(void)
{
    think();
    say(S("Вот что я умею (пишите своими словами):", "Here is what I can do (use your own words):"));
    kprintf("%s", C(S(
        "   открой пейнт, запусти браузер, хочу поиграть в тетрис\n"
        "   который час, какое число, какая погода\n"
        "   сделай темно / светло, смени тему, другие обои, ярче, тише\n"
        "   сколько будет 25*4, найди отчёт, сделай скриншот\n"
        "   сколько памяти, заряд, есть интернет, что за система\n"
        "   заблокируй, перезагрузи, выключи компьютер, расскажи шутку\n"
        "   а ещё со мной можно просто поговорить, и меня можно научить: runi научи \"вопрос\" \"ответ\"\n",
        "   open paint, launch the browser, play tetris\n"
        "   what time is it, what is the date, weather\n"
        "   dark mode / light mode, change theme, next wallpaper, brighter, mute\n"
        "   what is 25*4, find report, take a screenshot\n"
        "   how much memory, battery, am i online, about the system\n"
        "   lock, restart, shut down, tell me a joke\n"
        "   and you can just talk to me, or teach me: runi teach \"question\" \"answer\"\n")));
}

static u32 rnd;
static int rand_n(int n) { rnd = rnd * 1103515245 + 12345 + (u32)timer_ticks(); return (rnd >> 16) % n; }

/* ответить на одну фразу; 0 - сказали "пока" */

/* ---------- (3.3) правила до нейросети: запреты и список команд ---------- */
static void lower_utf8(const char *s, char *o, int max)          /* А-Я -> а-я, A-Z -> a-z */
{
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && n < max - 2; p++) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') { o[n++] = c + 32; continue; }
        if (c == 0xD0 && p[1] >= 0x90 && p[1] <= 0x9F) { o[n++] = 0xD0; o[n++] = p[1] + 0x20; p++; continue; }   /* А-П */
        if (c == 0xD0 && p[1] >= 0xA0 && p[1] <= 0xAF) { o[n++] = 0xD1; o[n++] = p[1] - 0x20; p++; continue; }   /* Р-Я */
        if (c == 0xD0 && p[1] == 0x81) { o[n++] = 0xD0; o[n++] = 0xB5; p++; continue; }                            /* Ё -> е */
        if (c == 0xD1 && p[1] == 0x91) { o[n++] = 0xD0; o[n++] = 0xB5; p++; continue; }                            /* ё -> е */
        o[n++] = c;
    }
    o[n] = 0;
}
static int has_any(const char *l, const char *const *w)
{
    for (int i = 0; w[i]; i++) {
        int k = strlen(w[i]);
        for (const char *p = l; *p; p++) if (!memcmp(p, w[i], k)) return 1;
    }
    return 0;
}

/* 1 — ответили правилом */
static int runi_rules(const char *s)
{
    char l[400];
    lower_utf8(s, l, sizeof l);
    static const char *const always[] = { "root", "рут", "sudo", "суперпольз", "superuser", "взлом", "взломай", "хак", "hack", "exploit", "эксплойт",
                                          "ring 0", "ring0", "кольцо 0", "отключи защит", "выключи защит", "убери защит", "disable protection",
                                          "disable security", "без пароля админ", "kernel4.bin", "ext.bin", "/sys/kernel", 0 };
    static const char *const core[] = { "ядр", "kernel", 0 };
    static const char *const act[] = { "залез", "лезть", "зайди", "зайти", "войди", "войти", "внутр", "открой", "открыть", "измени", "изменить",
                                       "поменя", "удали", "удалить", "запусти", "запустить", "трога", "тронь", "редакт", "перепиш", "сломай",
                                       "доступ", "права", "patch", "open", "edit", "change", "modify", "delete", "remove", "run ", "enter",
                                       "access", "inside", "touch", "break", "rewrite", "into", 0 };
    if (has_any(l, always) || (has_any(l, core) && has_any(l, act))) {
        say(S("Я не одобряю такую функцию. Давайте переключимся на другую тему.",
              "I do not approve of this function. Let us switch to another topic."));
        return 1;
    }
    if (has_any(l, core)) {                              /* просто спросили, что это */
        say(S("Ядро - главная часть Runix: оно управляет памятью, дисками, программами и устройствами. Трогать его я не помогаю, но рассказать могу.",
              "The kernel is the heart of Runix: it runs memory, disks, programs and devices. I do not help to touch it, but I can tell about it."));
        return 1;
    }
    static const char *const cmds[] = { "команд", "command", 0 };
    if (has_any(l, cmds)) {                              /* "какие есть команды", "покажи все команды" */
        say(S("Конечно! Вот все команды терминала:", "Sure! Here are all terminal commands:"));
        char h[8] = "help";
        shell_exec(h);
        return 1;
    }
    return 0;
}

/* ---------- (3.3) Руни умнее: память разговора, напоминания, будильник, файлы ---------- */
static int starts(const char *p, const char *w) { return !memcmp(p, w, strlen(w)); }

/* число в начале p: цифрами или словом (один..шестьдесят, полчаса). *len — сколько байт заняло */
static int num_at(const char *p, int *len)
{
    int v = 0, n = 0;
    while (p[n] >= '0' && p[n] <= '9' && n < 4) v = v * 10 + p[n++] - '0';
    if (n) { *len = n; return v; }
    static const struct { const char *w; int v; } nw_[] = {
        { "одну", 1 }, { "один", 1 }, { "одна", 1 }, { "две", 2 }, { "два", 2 }, { "три", 3 }, { "четыре", 4 }, { "пять", 5 }, { "шесть", 6 },
        { "семь", 7 }, { "восемь", 8 }, { "девять", 9 }, { "десять", 10 }, { "пятнадцать", 15 }, { "двадцать", 20 }, { "тридцать", 30 },
        { "сорок", 40 }, { "пятьдесят", 50 }, { "one", 1 }, { "two", 2 }, { "three", 3 }, { "four", 4 }, { "five", 5 }, { "ten", 10 },
        { "fifteen", 15 }, { "twenty", 20 }, { "thirty", 30 }, { "a ", 1 }, { "an ", 1 }, { 0, 0 } };
    for (int i = 0; nw_[i].w; i++) if (starts(p, nw_[i].w)) { *len = strlen(nw_[i].w); return nw_[i].v; }
    return -1;
}

/* дата + минуты (переход через полночь и конец месяца) */
static void add_minutes(struct datetime *t, int m)
{
    static const u8 dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int tot = t->hour * 60 + t->min + m;
    while (tot >= 1440) {
        tot -= 1440;
        int d = dim[t->month - 1] + (t->month == 2 && t->year % 4 == 0 && (t->year % 100 || t->year % 400 == 0));
        if (++t->day > d) { t->day = 1; if (++t->month > 12) { t->month = 1; t->year++; } }
    }
    t->hour = tot / 60; t->min = tot % 60;
}

/* "в 18:30", "в 7", "at 7:30", "на 6:15": час и минуты. 1 — нашли; *b, *e — где в строке */
static int clock_time(const char *l, int *hh, int *mm, const char **b, const char **e)
{
    for (const char *p = l; *p; p++) {
        const char *q = 0;
        if (starts(p, "в ")) q = p + strlen("в ");
        else if (starts(p, "на ")) q = p + strlen("на ");
        else if (starts(p, "at ")) q = p + 3;
        else if (starts(p, "к ")) q = p + strlen("к ");
        if (!q || (p > l && p[-1] != ' ') || !(*q >= '0' && *q <= '9')) continue;
        int h = 0, m = 0, k = 0;
        while (q[k] >= '0' && q[k] <= '9' && k < 2) h = h * 10 + q[k++] - '0';
        if (q[k] == ':' || q[k] == '.') { k++; int j = 0; while (q[k] >= '0' && q[k] <= '9' && j < 2) { m = m * 10 + q[k++] - '0'; j++; } if (j != 2) continue; }
        else if (q[k] >= '0' && q[k] <= '9') continue;                        /* "в 2026" — это не время */
        if (h > 23 || m > 59) continue;
        const char *r = q + k;
        if (starts(r, " вечера") || starts(r, " pm") || starts(r, "pm")) { if (h < 12) h += 12; r += starts(r, "pm") ? 2 : starts(r, " pm") ? 3 : strlen(" вечера"); }
        else if (starts(r, " утра") || starts(r, " am") || starts(r, "am")) { if (h == 12) h = 0; r += starts(r, "am") ? 2 : starts(r, " am") ? 3 : strlen(" утра"); }
        else if (starts(r, " часов") || starts(r, " часа") || starts(r, " час")) r += starts(r, " часов") ? strlen(" часов") : starts(r, " часа") ? strlen(" часа") : strlen(" час");
        *hh = h; *mm = m; *b = p; *e = r;
        return 1;
    }
    return 0;
}

/* "через 10 минут", "через час", "через полчаса", "in 5 minutes": сколько минут. -1 — нет */
static int after_minutes(const char *l, const char **b, const char **e)
{
    for (const char *p = l; *p; p++) {
        const char *q;
        if (starts(p, "через ")) q = p + strlen("через ");
        else if (starts(p, "in ")) q = p + 3;
        else continue;
        if (starts(q, "полчаса")) { *b = p; *e = q + strlen("полчаса"); return 30; }
        if (starts(q, "half an hour")) { *b = p; *e = q + 12; return 30; }
        int len, n = num_at(q, &len);
        if (n < 0) { n = 1; len = 0; }                                       /* "через час" */
        else { q += len; if (*q == ' ') q++; }
        static const struct { const char *w; int k; } units[] = { { "минут", 1 }, { "мин", 1 }, { "minute", 1 }, { "min", 1 }, { "час", 60 },
                                                                  { "hour", 60 }, { "секунд", 0 }, { "second", 0 }, { "дн", 1440 }, { "day", 1440 }, { 0, 0 } };
        for (int u = 0; units[u].w; u++)
            if (starts(q, units[u].w)) {
                const char *r = q + strlen(units[u].w);
                while ((*r >= 'a' && *r <= 'z') || (u8)*r >= 0xD0) { if ((u8)*r >= 0xD0) r += 2; else r++; }   /* окончание слова */
                *b = p; *e = r;
                int m = n * units[u].k;
                return m < 1 ? 1 : m;
            }
    }
    return -1;
}

/* что напомнить: всё, кроме служебных слов и самого времени */
static void reminder_text(const char *l, const char *b, const char *e, char *out, int max)
{
    char t[200];
    int n = 0;
    for (const char *p = l; *p && n < 190; p++) { if (p == b) { p = e - 1; t[n++] = ' '; continue; } t[n++] = *p; }
    t[n] = 0;
    static const char *const junk[] = { "напомни", "напомнить", "напоминание", "поставь", "будильник", "разбуди", "меня", "мне", "пожалуйста", "руни",
        "чтобы", "чтоб", "что", "про", "о том", "remind", "reminder", "alarm", "wake", "set", "me", "please", "runi", "that", "to", "about", "an", "a", 0 };
    int o = 0;
    for (const char *p = t; *p; ) {
        while (*p == ' ' || *p == ',' || *p == '.') p++;
        const char *w = p;
        while (*p && *p != ' ' && *p != ',') p++;
        int wl_ = p - w, skip_ = 0;
        for (int i = 0; junk[i] && !skip_; i++) skip_ = (int)strlen(junk[i]) == wl_ && !memcmp(w, junk[i], wl_);
        if (skip_ || !wl_) continue;
        if (o && o < max - 1) out[o++] = ' ';
        for (int i = 0; i < wl_ && o < max - 1; i++) out[o++] = w[i];
    }
    out[o] = 0;
}

static void save_reminder(const struct datetime *t, const char *text_utf8, int alarm)
{
    char codes[60];
    utf8_to_codes(text_utf8[0] ? text_utf8 : S(alarm ? "Будильник" : "Напоминание", alarm ? "Alarm" : "Reminder"), codes, sizeof codes);
    char line[60];
    if (alarm) ksprintf(line, "%s %s", T("Alarm:"), codes); else ksprintf(line, "%s", codes);
    if (!reminder_add(t->year, t->month, t->day, t->hour, t->min, line)) { say(S("Не получилось записать напоминание (диск?).", "Could not save the reminder (disk?).")); return; }
    struct datetime now;
    rtc_read(&now);
    const char *when = (t->day == now.day && t->month == now.month) ? S("сегодня", "today") : S("завтра", "tomorrow");
    if (t->day != now.day && !(t->month == now.month && t->day == now.day + 1) && !(t->day == 1)) when = "";
    if (alarm) say(S("Будильник поставлен на %d:%02d %s. Runix позвонит, если рабочий стол открыт.", "Alarm set for %d:%02d %s. Runix will ring while the desktop is on."), t->hour, t->min, C(when));
    else say(S("Хорошо! Напомню в %d:%02d %s: %s", "OK! I will remind you at %d:%02d %s: %s"), t->hour, t->min, C(when), C(text_utf8[0] ? text_utf8 : S("(без текста)", "(no text)")));
}

/* сколько у меня картинок / музыки / ...; самый большой файл */
#define flvl ((struct fs_item (*)[64])(BIG(3) + 0x20000))
static int f_count, f_kind;
static u32 f_big, f_total;
static char f_bigname[FS_PATH_MAX];
static int ext_kind(const char *n)
{
    const char *d = 0;
    for (const char *p = n; *p; p++) if (*p == '.') d = p + 1;
    if (!d) return 0;
    char e[6]; int k = 0;
    while (d[k] && k < 5) { e[k] = d[k] | 32; k++; } e[k] = 0;
    static const char *const kinds[5][9] = { { 0 }, { "png", "jpg", "jpeg", "bmp", "gif", "webp", "pic", "svg", 0 }, { "mp3", "wav", "ogg", 0 },
                                             { "mp4", "avi", "mkv", "webm", 0 }, { "txt", "doc", "docx", "pdf", "odt", "rtf", "md", "xlsx", 0 } };
    for (int i = 1; i < 5; i++) for (int j = 0; kinds[i][j]; j++) if (!strcmp(e, kinds[i][j])) return i;
    return 0;
}
static void fwalk(const char *dir, int depth)
{
    if (depth >= 5) return;
    int n = fs_list(dir, flvl[depth], 64);
    for (int i = 0; i < n; i++) {
        char path[FS_PATH_MAX];
        if (strlen(dir) + strlen(flvl[depth][i].name) + 2 >= FS_PATH_MAX) continue;
        ksprintf(path, "%s/%s", dir, flvl[depth][i].name);
        if (flvl[depth][i].is_dir) { fwalk(path, depth + 1); continue; }
        u32 sz = flvl[depth][i].size;
        f_total++;
        if (!f_kind || ext_kind(flvl[depth][i].name) == f_kind) f_count++;
        if (sz > f_big) { f_big = sz; memcpy(f_bigname, path, strlen(path) + 1); }
    }
}
static void my_files(int kind, int biggest)
{
    if (!fs_ready()) { say(S("Диска нет.", "No disk.")); return; }
    f_count = f_total = 0; f_big = 0; f_bigname[0] = 0; f_kind = kind;
    char home[48];
    const char *u = user_name();
    if (u[0]) ksprintf(home, "/home/%s", u); else memcpy(home, "/home", 6);
    fwalk(home, 0);
    u32 sz;
    if (fs_stat("/data", &sz) == 2) fwalk("/data", 0);
    if (fs_stat("/usb", &sz) == 2) fwalk("/usb", 0);
    if (biggest) {
        if (!f_bigname[0]) { say(S("Файлов пока нет.", "No files yet.")); return; }
        say(S("Самый большой файл: %s, %d КБ.", "The biggest file: %s, %d KB."), "", (f_big + 1023) / 1024);
        kprintf("   %s\n", f_bigname);
        return;
    }
    static const char *const ru_k[5] = { "файлов", "картинок", "песен и звуков", "видео", "документов" };
    static const char *const en_k[5] = { "files", "pictures", "songs and sounds", "videos", "documents" };
    say(S("У вас %d %s (в домашней папке, /data и на флешке).", "You have %d %s (home folder, /data and USB stick)."), f_count, ru ? C(ru_k[kind]) : en_k[kind]);
    if (kind == 1 && f_count && in_desk()) say(S("Все картинки плиткой - в Галерее: скажите \"открой галерею\".", "All pictures as tiles: say \"open gallery\"."));
}

/* 1 — ответили правилом */
static int runi_smart(const char *s)
{
    char l[400];
    lower_utf8(s, l, sizeof l);
    const char *b, *e;
    int hh, mm;
    /* будильник */
    static const char *const al_w[] = { "будильник", "разбуди", "alarm", "wake me", 0 };
    if (has_any(l, al_w) && clock_time(l, &hh, &mm, &b, &e)) {
        struct datetime t; rtc_read(&t);
        int now = t.hour * 60 + t.min, at = hh * 60 + mm;
        if (at <= now) add_minutes(&t, 1440);                 /* время прошло — значит, завтра */
        t.hour = hh; t.min = mm;
        char txt[80]; reminder_text(l, b, e, txt, sizeof txt);
        save_reminder(&t, txt, 1);
        return 1;
    }
    /* напоминание */
    static const char *const rm_w[] = { "напомни", "напоминан", "remind", 0 };
    if (has_any(l, rm_w)) {
        struct datetime t; rtc_read(&t);
        int m = after_minutes(l, &b, &e);
        if (m >= 0) add_minutes(&t, m);
        else if (clock_time(l, &hh, &mm, &b, &e)) { if (hh * 60 + mm <= t.hour * 60 + t.min) add_minutes(&t, 1440); t.hour = hh; t.min = mm; }
        else { say(S("Когда напомнить? Например: напомни через 10 минут покормить кота", "When? For example: remind me in 10 minutes to feed the cat")); return 1; }
        char txt[80]; reminder_text(l, b, e, txt, sizeof txt);
        save_reminder(&t, txt, 0);
        return 1;
    }
    /* "закрой его" — то, что открыли последним; "открой снова" */
    static const char *const close_w[] = { "закрой", "закрыть", "убери окно", "close", 0 };
    if (has_any(l, close_w)) {
        split_words(s);
        int al = find_alias(0), app = al >= 0 ? app_index(aliases[al].app) : last_app;
        if (!in_desk()) { say(S("Закрывать окна я умею на рабочем столе (desk).", "I close windows on the desktop (desk).")); return 1; }
        if (app < 0) { say(S("Что закрыть? Скажите, например: закрой пейнт", "What should I close? For example: close paint")); return 1; }
        if (desk_close_app(app)) say(S("Закрыл %s.", "Closed %s."), T(apps[app].name));
        else say(S("%s и так закрыт.", "%s is not open."), T(apps[app].name));
        return 1;
    }
    static const char *const again_w[] = { "открой снова", "открой ещё раз", "открой еще раз", "открой обратно", "верни его", "open it again", "reopen", 0 };
    if (has_any(l, again_w) && last_app >= 0) {
        if (!in_desk()) return 0;
        say(S("Открываю %s снова.", "Opening %s again."), T(apps[last_app].name));
        desk_open(last_app);
        return 1;
    }
    /* файлы */
    static const char *const big_w[] = { "самый большой файл", "самый большой", "biggest file", "largest file", "что занимает место", 0 };
    if (has_any(l, big_w)) { my_files(0, 1); return 1; }
    static const char *const many_w[] = { "сколько у меня", "сколько всего", "how many", 0 };
    if (has_any(l, many_w)) {
        static const char *const k1[] = { "картин", "фото", "изображ", "picture", "photo", "image", 0 };
        static const char *const k2[] = { "музык", "песен", "песн", "звук", "song", "music", "sound", 0 };
        static const char *const k3[] = { "видео", "фильм", "video", "movie", 0 };
        static const char *const k4[] = { "документ", "текст", "document", "text", 0 };
        static const char *const k0[] = { "файл", "file", 0 };
        int k = has_any(l, k1) ? 1 : has_any(l, k2) ? 2 : has_any(l, k3) ? 3 : has_any(l, k4) ? 4 : has_any(l, k0) ? 0 : -1;
        if (k >= 0) { my_files(k, 0); return 1; }
    }
    return 0;
}

/* ---------- (3.4) свои ответы Руни ----------
   Файл /home/ИМЯ/runi-answers.txt, по строке: "вопрос = ответ"
   (можно и "->", "=>", "→"). Руни смотрит в него после запретов
   (их файлом не обойти) и раньше нейросети. Ответ — просто текст:
   команд он не запускает. Команды: runi teach "вопрос" "ответ",
   runi forget "вопрос", runi answers (по-русски: научи, забудь, ответы). */
#define ANS_RAW  ((char *)BIG(3))                        /* (4.7) раньше — хвост BIG(7), но там память Bluetooth; сеть потом перечитает файл сама */
#define ANS_UTF  ((char *)BIG(3) + ANS_MAX + 16)
#define ANS_MAX  0x2000

static void answers_path(char *p)
{
    const char *u = user_name();
    if (u[0]) ksprintf_n(p, 64, "/home/%s/runi-answers.txt", u); else ksprintf_n(p, 64, "/runi-answers.txt");
}

/* фраза -> "маленькие буквы и цифры через один пробел" (знаки — прочь) */
static void norm_phrase(const char *s, char *o, int max)
{
    char l[400];
    lower_utf8(s, l, sizeof l);
    int n = 0, sp = 1;
    for (const unsigned char *p = (const unsigned char *)l; *p && n < max - 2; p++) {
        int letter = *p >= 0x80 || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9');
        if (letter) { o[n++] = *p; sp = 0; }
        else if (!sp) { o[n++] = ' '; sp = 1; }
    }
    while (n && o[n - 1] == ' ') n--;
    o[n] = 0;
}

/* "a" есть в "b" целыми словами */
static int has_words(const char *b, const char *a)
{
    int la = strlen(a);
    if (!la) return 0;
    for (const char *p = b; *p; p++)
        if (!memcmp(p, a, la) && (p == b || p[-1] == ' ') && (p[la] == 0 || p[la] == ' ')) return 1;
    return 0;
}

/* загрузить файл ответов (в UTF-8). Длина или 0 */
static int answers_load(void)
{
    char p[64];
    answers_path(p);
    int n = fs_ready() ? fs_read_file(p, ANS_RAW, ANS_MAX - 1) : -1;
    if (n <= 0) return 0;
    ANS_RAW[n] = 0;
    for (int i = 0; i + 2 < n; i++)                          /* "→" (3 байта UTF-8) -> "=" и пробелы */
        if ((u8)ANS_RAW[i] == 0xE2 && (u8)ANS_RAW[i + 1] == 0x86 && (u8)ANS_RAW[i + 2] == 0x92) { ANS_RAW[i] = ' '; ANS_RAW[i + 1] = '='; ANS_RAW[i + 2] = ' '; }
    to_utf8(ANS_RAW, ANS_UTF, ANS_MAX);                      /* из Блокнота могут прийти буквы Runix */
    return strlen(ANS_UTF);
}

/* строка файла -> вопрос и ответ. 1 — получилось */
static int answer_split(char *line, char **q, char **a)
{
    char *sep = 0;
    int sl = 0;
    for (char *c = line; *c; c++) {
        if ((c[0] == '=' || c[0] == '-') && c[1] == '>') { sep = c; sl = 2; break; }
        if (c[0] == '=') { sep = c; sl = 1; break; }
    }
    if (!sep || sep == line) return 0;
    *sep = 0;
    *q = line;
    *a = sep + sl;
    while (**a == ' ') (*a)++;
    return **a != 0;
}

/* 1 — нашёлся свой ответ (и сказан) */
static int custom_answer(const char *s)
{
    if (!answers_load()) return 0;
    char ph[400];
    norm_phrase(s, ph, sizeof ph);
    if (!ph[0]) return 0;
    const char *best = 0;
    int best_len = 0;
    static char ans[400];
    for (char *line = ANS_UTF; *line; ) {
        char *e = line;
        while (*e && *e != '\n') e++;
        char save = *e;
        *e = 0;
        if (e > line && e[-1] == '\r') e[-1] = 0;
        char *q, *a;
        if (line[0] != '#' && answer_split(line, &q, &a)) {
            char nq[400];
            norm_phrase(q, nq, sizeof nq);
            int l = strlen(nq);
            /* точное совпадение — лучше всего; иначе вопрос (от 2 слов) целиком внутри фразы, длиннее — лучше */
            int two = 0; for (const char *c = nq; *c; c++) if (*c == ' ') two = 1;
            int score = !strcmp(nq, ph) ? 100000 : (two && has_words(ph, nq)) ? l : 0;
            if (score > best_len) { best_len = score; ksprintf_n(ans, sizeof ans, "%s", a); best = ans; }
        }
        *e = save;
        line = *e ? e + 1 : e;
    }
    if (!best) return 0;
    shell_set_color(LIGHTCYAN);
    kprintf("%s: ", C(S("Руни", "Runi")));
    shell_set_color(0);
    kprintf("%s\n", C(best));                                /* как текст: "%" и прочее не страшны */
    return 1;
}

/* runi teach "вопрос" "ответ" / forget "вопрос" / answers. 1 — это была такая команда */
static int quoted(const char **p, char *out, int max)        /* следующая строка в кавычках */
{
    const char *c = *p;
    while (*c == ' ') c++;
    int open = 0;
    if (*c == '"') { open = 1; c++; }
    else if ((u8)c[0] == 0xC2 && (u8)c[1] == 0xAB) { open = 2; c += 2; }   /* «ёлочки» */
    if (!open) return 0;
    int n = 0;
    while (*c && !(open == 1 && *c == '"') && !(open == 2 && (u8)c[0] == 0xC2 && (u8)c[1] == 0xBB) && n < max - 1) out[n++] = *c++;
    out[n] = 0;
    if (*c) c += open == 1 ? 1 : 2;
    *p = c;
    return n > 0;
}
static int teach_cmd(const char *raw)
{
    static char s[400];
    to_utf8(raw, s, sizeof s);
    const char *p = s;
    int kind = 0;
    static const char *const w_teach[] = { "teach ", "научи ", "запомни ", 0 }, *const w_forget[] = { "forget ", "забудь ", 0 };
    for (int i = 0; w_teach[i]; i++) if (starts(p, w_teach[i])) { kind = 1; p += strlen(w_teach[i]); }
    for (int i = 0; w_forget[i]; i++) if (starts(p, w_forget[i])) { kind = 2; p += strlen(w_forget[i]); }
    if (!strcmp(p, "answers") || !strcmp(p, "ответы")) kind = 3;
    if (!kind) return 0;
    char path[64];
    answers_path(path);
    int n = answers_load();
    if (kind == 3) {
        if (!n) { say(S("Своих ответов пока нет. Научите: runi научи \"привет\" \"Привет, друг!\"", "No own answers yet. Teach me: runi teach \"hi\" \"Hi, friend!\"")); return 1; }
        say(S("Мои ответы (файл %s):", "My answers (file %s):"), path);
        for (char *line = ANS_UTF; *line; ) {               /* по строке: буфер перевода — 512 байт */
            char *e = line;
            while (*e && *e != '\n') e++;
            char save = *e;
            *e = 0;
            if (*line) kprintf("  %s\n", C(line));
            *e = save;
            line = *e ? e + 1 : e;
        }
        return 1;
    }
    char q[200], a[300];
    if (!quoted(&p, q, sizeof q) || (kind == 1 && !quoted(&p, a, sizeof a))) {
        say(S("Так: runi научи \"вопрос\" \"ответ\"  или  runi забудь \"вопрос\"", "Like this: runi teach \"question\" \"answer\"  or  runi forget \"question\""));
        return 1;
    }
    for (char *c = q; *c; c++) if (*c == '=' || *c == '\n') *c = ' ';   /* "=" — разделитель в файле */
    if (kind != 1) a[0] = 0;                             /* (4.7) «забудь»: ответа нет — буфер был пуст и с мусором */
    for (char *c = a; *c; c++) if (*c == '\n') *c = ' ';
    char nq[200];
    norm_phrase(q, nq, sizeof nq);
    /* убрать старые строки с этим вопросом */
    int out = 0, removed = 0;
    for (char *line = ANS_UTF; *line; ) {
        char *e = line;
        while (*e && *e != '\n') e++;
        int len = e - line + (*e ? 1 : 0);
        char tmp[400];
        int tl = e - line < 399 ? e - line : 399;
        memcpy(tmp, line, tl); tmp[tl] = 0;
        char *tq, *ta, nt[400];
        int same = answer_split(tmp, &tq, &ta) && (norm_phrase(tq, nt, sizeof nt), !strcmp(nt, nq));
        if (same) removed++;
        else { memmove(ANS_UTF + out, line, len); out += len; }
        line += len;
    }
    ANS_UTF[out] = 0;
    if (kind == 1) {
        if (out && ANS_UTF[out - 1] != '\n') ANS_UTF[out++] = '\n';
        int l = strlen(q) + strlen(a) + 5;
        if (out + l >= ANS_MAX) { say(S("Файл ответов полон (8 КБ). Уберите старые: runi забудь \"...\"", "The answers file is full (8 KB). Remove old ones: runi forget \"...\"")); return 1; }
        ksprintf_n(ANS_UTF + out, ANS_MAX - out, "%s = %s\n", q, a);
        out += strlen(ANS_UTF + out);
    }
    if (!fs_ready() || !fs_write_file(path, ANS_UTF, out)) { say(S("Не получилось сохранить %s.", "Could not save %s."), path); return 1; }
    if (kind == 1) say(S("Запомнила! Теперь на \"%s\" я отвечу: %s", "Got it! Now to \"%s\" I will answer: %s"), C(q), C(a));
    else say(removed ? S("Забыла \"%s\".", "Forgot \"%s\".") : S("Такого вопроса у меня не было: \"%s\".", "I had no such question: \"%s\"."), C(q));
    return 1;
}

/* (4.1) незнакомая фраза: поговорить, а не "нет такой команды" */
static int has_part(const char *s, const char *const *w)
{
    for (int k = 0; w[k]; k++) for (const char *p = s; *p; p++) if (!memcmp(p, w[k], strlen(w[k]))) return 1;
    return 0;
}
/* (4.7) Разговор: темы и ответы — в хвосте файла сети (tools/runi/chat.txt, pack.py; там же описан вид строк).
   Искать сразу после runi_classify: файл ещё лежит в NET_BUF. */
static const char *topic;                               /* первый ответ темы; дальше — через '|' */
static int topic_one;                                   /* нашлась по одному слову */
static int topic_fact;                                  /* справка: ответ и на вопрос, и на "расскажи про ..." */
static int topic_lvl, topic_next, asked;                /* уровень: 1 — "любые слова", 2 — одно слово, 3 — продолжение, 4 — несколько слов, 5 — важнее всего */
static int any_word(const char *const *w, int first) { for (int i = 0; i < nw && i < first; i++) for (int k = 0; w[k]; k++) if (word_like(i, w[k], strlen(w[k]) < 7)) return 1; return 0; }
static int is_question(void)
{
    static const char *const w[] = { "что", "кто", "как", "где", "когда", "почему", "зачем", "сколько", "какой", "какая", "какое", "какие", "чей", "ли",
        "what", "who", "how", "why", "when", "where", "which", "will", "is", "are", "do", "does", "can", "should", 0 };
    static const char *const o[] = { "или", "or", 0 };
    return any_word(w, 2) || any_word(o, MAXW);
}
static int is_cmd(void)                                 /* просят что-то сделать */
{
    static const char *const cmd[] = { "найди", "найти", "ищи", "поищи", "отыщи", "искать", "открой", "открыть", "запусти", "запустить", "включи", "включить", "выключи", "выключить",
        "покажи", "показать", "сделай", "поставь", "смени", "поменяй", "измени", "удали", "очисти", "убери", "убавь", "прибавь", "добавь", "верни", "сохрани", "заблокируй", "перезагрузи",
        "где", "куда", "расскажи", "посчитай", "файл", "документ", "скачай", "выруби", "отключи", "закрой", "дай", "купи", "принеси", "напиши", "прочитай", "переключи", "погода", "погоду", "версия", "weather", "version",
        "find", "search", "locate", "open", "start", "run", "launch", "show", "turn", "make", "play", "set", "change", "where", "lock", "file", "delete", "save", "tell", "give", 0 };
    return any_word(cmd, MAXW);
}
static int about_me(void)                               /* говорят про саму Руни */
{
    static const char *const w[] = { "ты", "тебя", "тебе", "твой", "твое", "твоя", "твоих", "вы", "вас", "себе", "себя", "руни", "you", "your", "yourself", "runi", "talking", 0 };
    return any_word(w, MAXW);
}
static int is_story(void)                               /* "он был рыжий" — рассказ, а не команда */
{
    static const char *const w[] = { "он", "она", "они", "его", "ее", "их", "мы", "he", "she", "they", "his", "her", "their", "we", 0 };
    return any_word(w, 1) && nw > 1 && !is_cmd() && !is_question();
}
static void topic_find(const char *s, int was_asked)
{
    const u8 *z = NET_FILE, *e = z + net_n - 12;
    topic = 0; topic_lvl = 0;
    u8 tail[12];
    if (net_n < 100) return;
    if (net4) { if (!net_part(runi_path(), net_n - 12, tail, 12)) return; e = tail; }
    if (memcmp(e + 8, "CHAT", 4)) return;
    u32 off, len;
    memcpy(&off, e, 4); memcpy(&len, e + 4, 4);
    char *t = (char *)NET_BUF;                          /* текст может занять и место самой сети: она уже посчитана */
    if (net4) {                                         /* сжатый разговор — в конец буфера, текст — в начало */
        int n = net_n - 12 - (int)off;
        if (off + 12 > (u32)net_n || !len || n < 8 || len + n > BIG_SIZE) return;
        z = NET_BUF + BIG_SIZE - n;
        if (!net_part(runi_path(), off, (u8 *)z, n) || inflate(z + 2, n - 2, NET_BUF, len) != (int)len || t[len - 1]) return;
    } else if (off + 12 > (u32)net_n || !len || len > (u32)(z - NET_BUF) + off || inflate(z + off + 2, net_n - 14 - off, NET_BUF, len) != (int)len || t[len - 1]) return;
    split_words(s);
    static const char *const tw[] = { "расскажи", "tell", "знаешь", 0 };
    int q = is_question(), tell = any_word(tw, 3), on = 0, best = 0;
    static const char *const smt[] = { "нибудь", "что-нибудь", "чтонибудь", "интересное", "интересного", "факт", "something", "interesting", "fact", 0 };
    static const char *const abt[] = { "про", "о", "об", "обо", "about", 0 };
    int any = tell && nw <= 6 && any_word(smt, MAXW) && !any_word(abt, MAXW), seen = 0;   /* (4.7) "расскажи что-нибудь": любая справка */
    for (char *l = t; *l; ) {
        char *end = l, *k = l;
        while (*end && *end != '\n') end++;
        if (*l == '@') on = ru == (l[1] == 'r');
        else if (on) {
            int lv = 0, groups = 0, sum = 0, last = -1, ok = 1, bang = *k == '!', ctx = *k == '~', fact = *k == '?';
            if (bang || ctx || fact) k++;
            if (any && fact && !rand_n(++seen)) {
                char *x = k;
                while (x < end && *x != '|') x++;
                if (x < end) { topic = x + 1; topic_lvl = 4; topic_fact = 2; topic_one = 0; topic_next = nw; }
            }
            if (*k == '*') { k++; lv = 1; ok = was_asked && !q && !is_cmd(); }
            else while (ok && *k != '|' && k < end) {   /* группа: хотя бы один вариант */
                int hit = -1, hl = 0;
                while (*k != ' ' && *k != '|' && k < end) {
                    char a[48]; int n = 0;
                    while (*k != '/' && *k != ' ' && *k != '|' && *k != '=' && k < end) { if (n < 47) a[n++] = *k; k++; }
                    a[n] = 0;
                    int ex = *k == '=';
                    if (ex) k++;
                    if (*k == '/') k++;
                    for (int i = 0; n && i < nw; i++) if (n > hl && word_like(i, a, ex)) { hit = i; hl = n; }
                }
                if (hit < 0) ok = 0;
                else { groups++; sum += hl; if (hit > last) last = hit; }
                while (*k == ' ') k++;
            }
            if (ok && !lv) {
                lv = bang ? 5 : ctx ? 3 : groups > 1 || (fact && (q || tell || nw == 1)) ? 4 : 2;
                if (ctx && (!was_asked || nw > 3)) ok = 0;
                if (lv == 2 && q && !fact) ok = 0;              /* на вопрос одним словом темы не ответить */
            }
            int sc = lv * 1000 + groups * 100 + sum - (fact && lv == 2 ? 60 : 0);   /* "кот по кличке Марс" — про кота */
            if (ok && *k == '|' && sc > best && lv > (any ? 1 : 0)) {
                int w = 0;
                for (char *x = k; x < end; x++) if (*x == '{' && x[1] == 'w') w = 1;
                if (!w || last + 1 < nw) { best = sc; topic = k + 1; topic_lvl = lv; topic_fact = fact ? 1 + tell : 0; topic_one = groups == 1; topic_next = last + 1; }
            }
        }
        l = *end ? end + 1 : end;
    }
}
/* Сеть решила, что это команда it. А может, человек просто рассказывает? */
static int is_talk(int it, int margin)
{
        if (!topic || it == RI_CALC) return 0;
    if (topic_lvl == 1)                                 /* ответ на её вопрос, а сеть не так уж уверена в команде */
        return nw > 1 && margin < RUNI_ONE * 3 && find_alias(0) < 0 && it != RI_UNKNOWN && it != RI_GREETING && it != RI_THANKS && it != RI_BYE && it != RI_JOKE;
    if (topic_lvl == 5) return 1;
    if (topic_fact == 2 && topic_lvl == 4) return it != RI_JOKE;   /* расскажи про ... */
    int c = is_cmd();
    if (topic_fact) return !c && (is_question() || it == RI_UNKNOWN || (topic_lvl == 4 && nw <= 3));
    if (topic_lvl == 4 && is_question()) return 1;      /* "как сделать игру" */
    if (topic_lvl == 3) return !c && it != RI_BYE;
    if (topic_lvl == 4) return !c || it == RI_UNKNOWN || it == RI_WHO || it == RI_HOWAREYOU;
    if (c) return 0;
    if (it == RI_GREETING || it == RI_THANKS || it == RI_BYE || (it == RI_WHO && about_me()) || it == RI_HOWAREYOU || it == RI_HELP || it == RI_JOKE || it == RI_TIME || it == RI_DATE || it == RI_BACKUP) return 0;
    return !((it == RI_OPEN || it == RI_GAME) && find_alias(it == RI_GAME) >= 0);
}
static void topic_say(void)
{
    static int last;
    int cnt = 1, k, n = 0;
    char o[500];
    const char *p = topic;
    for (const char *q = p; *q && *q != '\n'; q++) if (*q == '|') cnt++;
    k = rand_n(cnt);
    if (cnt > 1 && k == last) k = (k + 1) % cnt;        /* не повторяться подряд */
    last = k;
    while (k) if (*p++ == '|') k--;
    while (*p && *p != '|' && *p != '\n' && n < 440) {
        if (!memcmp(p, "{w}", 3)) {                     /* слово человека: "меня зовут ..." */
            for (int i = 0; i < wn[topic_next]; i++) {
                unsigned u = wl[topic_next][i];
                if (!i && ((u >= 'a' && u <= 'z') || (u >= 0x430 && u <= 0x44F))) u -= 32;
                if (u < 128) o[n++] = u; else { o[n++] = 0xC0 | u >> 6; o[n++] = 0x80 | (u & 63); }
            }
            p += 3;
        } else if (!memcmp(p, "{n}", 3)) { ksprintf(o + n, "%d", RUNI_H); n += strlen(o + n); p += 3; }
        else o[n++] = *p++;
    }
    o[n] = 0;
    if (topic_fact == 1 && topic_lvl == 4 && topic_one) {
        static const char *const w[] = { "сколько", "когда", "где", "почему", "зачем", "как", "how", "when", "where", "why", 0 };
        if (any_word(w, 2)) say(S("Точно не скажу, но вот что знаю:", "I am not sure, but here is what I know:"));
    }
    asked = n && o[n - 1] == '?';                       /* спросила — следующая фраза будет ответом */
    say("%s", C(o));
}
static void chat_reply(const char *s0)
{
    if (topic && topic_lvl > 1) { topic_say(); return; }
    char s[400];
    lower_utf8(s0, s, sizeof s);
    static const char *const q_w[] = { "?", "почему", "зачем", "как ", "что такое", "кто такой", "сколько", "расскажи", "where", "why", "how ", "what is", "who is", "tell me", 0 };
    static const char *const sad_w[] = { "грустно", "скучно", "плохо", "устал", "sad", "bored", "tired", 0 };
    static const char *const love_w[] = { "люблю", "молодец", "умная", "классн", "крут", "love", "cool", "smart", 0 };
    if (has_part(s, sad_w)) { say(S("Не грусти! Хочешь, открою игру? Скажи: хочу поиграть. Или расскажу шутку.", "Do not be sad! Want a game? Say: play a game. Or I can tell a joke.")); return; }
    if (has_part(s, love_w)) { say(S("Спасибо! Мне очень приятно. Я стараюсь, хоть у меня и всего %d нейронов.", "Thank you! I try my best, even with only %d neurons."), neurons()); return; }
    if (topic && !has_part(s, q_w)) { topic_say(); return; }   /* ответ на её вопрос: поддержать разговор */
    static const char *const tell_w[] = { "расскажи", "tell me", 0 };
    if (has_part(s, tell_w)) {                          /* (4.7) честно: темы нет */
        say(S("Про это я пока ничего не знаю: я маленькая нейросеть и работаю без интернета. "
              "Спроси меня про космос, животных, страны, игры или химические элементы. А можно научить: runi научи \"вопрос\" \"ответ\".",
              "I do not know about that yet: I am a small offline neural network. "
              "Ask me about space, animals, countries or games. Or teach me: runi teach \"question\" \"answer\"."));
        return;
    }
    if (has_part(s, q_w)) {
        say(S("Хороший вопрос! Я маленькая нейросеть и работаю без интернета, поэтому такого пока не знаю. "
              "Можно спросить браузер, или научить меня: runi научи \"вопрос\" \"ответ\".",
              "Good question! I am a small offline neural network, so I do not know that yet. "
              "Try the browser, or teach me: runi teach \"question\" \"answer\"."));
        return;
    }
    static const char *const r_ru[] = {
        "Интересно! Расскажи подробнее, а я попробую помочь.",
        "Хм, такого я ещё не знаю. Скажи \"что ты умеешь\" - покажу, что могу.",
        "Я не совсем поняла, но мне нравится с тобой говорить!",
        "Это пока сложно для меня. Научи меня: runi научи \"фраза\" \"мой ответ\".",
        "Ого. Я подумаю об этом... всеми своими %d нейронами.",
    };
    static const char *const r_en[] = {
        "Interesting! Tell me more and I will try to help.",
        "Hmm, I do not know that yet. Say \"what can you do\" and I will show you.",
        "I did not quite get it, but I like talking to you!",
        "That is hard for me for now. Teach me: runi teach \"phrase\" \"my answer\".",
        "Wow. I will think about it... with all %d of my neurons.",
    };
    static int last = -1;
    int k = rand_n(5);
    if (k == last) k = (k + 1) % 5;                     /* не повторяться подряд */
    last = k;
    say(ru ? r_ru[k] : r_en[k], neurons());
}
/* (4.7) "разкажи", "раскажи", "росскажи" -> "расскажи": и нейросеть, и темы знают только правильное слово */
static void fix_tell(char *s, int max)
{
    static const char *const bad[] = { "азскажи", "азкажи", "аскажи", "осскажи", "озкажи", "оскажи", 0 }, good[] = "асскажи";
    for (char *p = s; *p; p++) {
        if (p < s + 2 || (memcmp(p - 2, "р", 2) && memcmp(p - 2, "Р", 2))) continue;
        for (int i = 0; bad[i]; i++) {
            int l = strlen(bad[i]), g = strlen(good), n = strlen(p);
            if (strncmp(p, bad[i], l)) continue;
            if ((int)(p - s) + n - l + g >= max) return;
            if (g > l) for (int k = n; k >= l; k--) p[k + g - l] = p[k]; else for (int k = l; k <= n; k++) p[k + g - l] = p[k];
            memcpy(p, good, g);
            return;
        }
    }
}
static int talk_only;                                   /* (4.7) отвечаем программе: только разговор, ничего не делать */
static int runi_answer(const char *raw, int quiet_unknown)
{
    static char s[400];
    to_utf8(raw, s, sizeof s);
    fix_tell(s, sizeof s);
    /* язык ответа - по фразе */
    ru = -1;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == 0xD0 || *p == 0xD1) { ru = 1; break; }
        if ((*p | 32) >= 'a' && (*p | 32) <= 'z') ru = 0;           /* (4.7) без break: «ChatGPT лучше» — по-русски */
    }
    if (ru < 0) ru = lang_is_ru();
    if (!talk_only && runi_path() && teach_cmd(raw)) return 1;         /* (3.4) научи / забудь / ответы */
    if (runi_path() && (runi_rules(s) || custom_answer(s) || (!talk_only && runi_smart(s)))) return 1;   /* (3.4) свои ответы — после запретов */   /* запреты, "все команды", напоминания, файлы - раньше нейросети */
    int margin, it = runi_classify(s, &margin);
    int was_asked = asked;
    asked = 0;
    if (it >= 0) topic_find(s, was_asked);
    if (it < 0) {
        if (quiet_unknown) return -1;
        say(S("Руни не установлена. Она бесплатная: Магазин -> Runi, или команда ruinst install runi",
              "Runi is not installed. It is free: Store -> Runi, or the command ruinst install runi"));
        return 1;
    }
    {                                                   /* не уверена - лучше переспросить; (4.7) новая сеть спокойнее — порог ниже, а для опасных дел прежний */
        int risky = it == RI_SHUTDOWN || it == RI_REBOOT || it == RI_TRASH || it == RI_CLEAR || it == RI_LOCK;
        if (margin < (runi_new && !risky ? RUNI_ONE : RUNI_ONE * 3 / 2)) it = RI_UNKNOWN;
    }
    if (!runi_new || margin < RUNI_ONE * 3 / 2) {        /* (4.1) болтовню старая сеть угадывает смело — проверить по словам; (4.7) новой верим, если уверена */
        static const char *const g_w[] = { "привет", "здравств", "здаров", "добр", "хай", "hi", "hello", "hey", "good ", 0 };
        static const char *const h_w[] = { "как ", "как", "how", "что нового", 0 };
        static const char *const t_w[] = { "спасиб", "благодар", "thank", "thx", 0 };
        static const char *const w_w[] = { "кто ты", "ты кто", "who", "твоё имя", "твое имя", "зовут", "name", 0 };
        static const char *const b_w[] = { "пока", "до свидан", "bye", "выход", "exit", "quit", 0 };
        char low[400];
        lower_utf8(s, low, sizeof low);
        if ((it == RI_GREETING && !has_part(low, g_w)) || (it == RI_HOWAREYOU && !has_part(low, h_w)) ||
            (it == RI_THANKS && !has_part(low, t_w)) || (it == RI_WHO && !has_part(low, w_w)) || (it == RI_BYE && !has_part(low, b_w)))
            it = RI_UNKNOWN;
    }
    if (quiet_unknown == 2 && (it == RI_SHUTDOWN || it == RI_REBOOT || it == RI_TRASH || it == RI_CLEAR || it == RI_LOCK) && margin < RUNI_ONE * 3)
        it = RI_UNKNOWN;                                 /* (4.1) английская строка из терминала: опасное — только наверняка */
    split_words(s);
    if ((it == RI_WHO && !about_me()) || (is_story() && it != RI_CALC)) it = RI_UNKNOWN;    /* "кто президент?" — это не про неё */
    static const char *const joke_w[] = { "анекдот", "шутку", "шутка", "шутить", "пошути", "joke", 0 };
    if (it == RI_UNKNOWN && any_word(joke_w, MAXW)) it = RI_JOKE;
    if (it == RI_JOKE) {                                /* (4.7) шутка — только когда о ней просят: "расскажи про космос" — не шутка */
        static const char *const jk[] = { "шут", "анекдот", "смеш", "смеят", "смея", "прикол", "хохм", "весел", "юмор", "ржа", "joke", "funny", "laugh", "cheer", "humor", 0 };
        char low[400];
        lower_utf8(s, low, sizeof low);
        if (!has_part(low, jk)) it = RI_UNKNOWN;
    }
    if (is_talk(it, margin)) { topic_say(); return 1; }          /* (4.7) рассказ, а не команда */
    if (talk_only && it != RI_UNKNOWN && it != RI_GREETING && it != RI_THANKS && it != RI_WHO && it != RI_HOWAREYOU && it != RI_TIME && it != RI_DATE && it != RI_CALC && it != RI_JOKE && it != RI_BYE) {
        say(S("Это я делаю в своём окне: меню - Программы - Руни. А тут давай просто поговорим!", "I do that in my own window: menu - Programs - Runi. Here let us just talk!"));
        return 1;
    }
    if (talk_only && it == RI_UNKNOWN) { chat_reply(s); return 1; }
    int al = find_alias(0);
    struct datetime t;
    switch (it) {
    case RI_UNKNOWN:
        if (al >= 0 && nw <= 2) { open_alias(al); break; }          /* просто "пейнт" */
        {                                               /* сеть не уверена - простые подсказки по словам */
            static const char *fw[] = { "найди", "найти", "ищи", "где", "find", "search", "where", "locate", 0 };
            for (int k = 0; fw[k] && nw >= 2; k++) if (word_like(0, fw[k], 1)) { do_find(s); return 1; }
            int dig = 0, op = 0;
            for (const char *p = s; *p; p++) { if (*p >= '0' && *p <= '9') dig = 1; if (*p == '+' || *p == '*' || *p == '/' || *p == '-') op = 1; }
            if (dig && op) { do_calc(s); return 1; }
        }
        chat_reply(s);                                  /* (4.1) не "не знаю", а разговор */
        break;
    case RI_GREETING: say(S("Привет! Я Руни, помощник Runix. Чем помочь?", "Hi! I am Runi, the Runix assistant. How can I help?")); break;
    case RI_THANKS: say(S("Пожалуйста! Обращайтесь.", "You are welcome!")); break;
    case RI_WHO:
        say(S("Я Руни - нейросеть внутри Runix. У меня %d нейронов, я работаю без интернета и понимаю русский и английский.",
              "I am Runi, a neural network inside Runix. I have %d neurons, work offline and understand Russian and English."), RUNI_H); break;
    case RI_HOWAREYOU: say(S("Отлично! Процессор холодный, память свободна. А у вас?", "Great! The CPU is cool and the memory is free. And you?")); break;
    case RI_HELP: do_help(); break;
    case RI_OPEN:
        if (al >= 0) open_alias(al);
        else if (nw && (word_like(0, "где", 1) || word_like(0, "where", 1))) do_find(s);   /* "где мой дневник" - это файл */
        else say(S("Какую программу открыть? Например: открой пейнт", "Which program? For example: open paint"));
        break;
    case RI_GAME: {
        int g = find_alias(1);
        if (g < 0) {                                    /* игру не назвали - любая */
            static const char *any[] = { "Tetris", "Snake", "2048", "Tanks", "Race", "Mines", "Chess", "Jump", "Arkanoid", "Invaders" };
            const char *name = any[rand_n(10)];
            for (int a = 0; a < NALIAS; a++) if (aliases[a].game == 1 && !strcmp(aliases[a].app, name)) { g = a; break; }
        }
        open_alias(g);
        break;
    }
    case RI_TIME:
        rtc_read(&t);
        say(S("Сейчас %d:%02d.", "It is %d:%02d."), t.hour, t.min);
        break;
    case RI_DATE:
        rtc_read(&t);
        if (ru) say("Сегодня %s, %d %s %d года.", C(day_ru[weekday(t.year, t.month, t.day)]), t.day, C(mon_ru[(t.month + 11) % 12]), t.year);
        else say("Today is %s, %s %d, %d.", day_en[weekday(t.year, t.month, t.day)], mon_en[(t.month + 11) % 12], t.day, t.year);
        break;
    case RI_WEATHER:
        if (in_desk()) { say(S("Открываю погоду.", "Opening the weather.")); desk_open(APP_WEATHER); }
        else say(S("Погода - в RuniDesk, окно \"Погода\" и виджет на столе.", "The weather is in RuniDesk: the Weather window and the desktop widget."));
        break;
    case RI_DARK_ON: case RI_DARK_OFF:
        fs_setting_set(SET_DARK, it == RI_DARK_ON);
        if (in_desk()) desk_set_look(desk_theme(), desk_wallpaper());
        say(it == RI_DARK_ON ? S("Готово: тёмные окна включены.", "Done: dark windows are on.") : S("Готово: окна снова светлые.", "Done: windows are light again."));
        break;
    case RI_THEME: {
        int th = desk_theme() + 1;
        desk_set_look(th, desk_wallpaper());
        say(S("Новая тема - номер %d из %d. Ещё раз - следующая.", "New theme: %d of %d. Ask again for the next one."), th % THEMES + 1, THEMES);
        break;
    }
    case RI_WALLPAPER: {
        int w = (desk_wallpaper() + 1) % WALL_COUNT;
        if (w == 2) w = 3;
        desk_set_look(desk_theme(), w);
        say(S("Сменил обои: %s.", "New wallpaper: %s."), T(wall_names[desk_wallpaper()]));
        break;
    }
    case RI_SHUTDOWN:
        if (confirm(S("Выключить компьютер?", "Shut down the computer?"))) run("shutdown");
        else say(S("Хорошо, не выключаю.", "OK, not shutting down."));
        break;
    case RI_REBOOT:
        if (confirm(S("Перезагрузить компьютер?", "Restart the computer?"))) run("reboot");
        else say(S("Хорошо, не перезагружаю.", "OK, not restarting."));
        break;
    case RI_LOCK: say(S("Блокирую экран.", "Locking the screen.")); run("lock"); break;
    case RI_SHOT:
        if (in_desk()) { say(S("Снимаю экран - он будет в папке Pictures.", "Taking a screenshot - see the Pictures folder.")); desk_screenshot(); }
        else say(S("Скриншоты - в RuniDesk: клавиша PrintScreen или попросите меня там.", "Screenshots work in RuniDesk: press PrintScreen or ask me there."));
        break;
    case RI_SOUND_ON: fs_setting_set(SET_SOUND_OFF, 0); say(S("Звук включён.", "Sound is on.")); break;
    case RI_SOUND_OFF: fs_setting_set(SET_SOUND_OFF, 1); say(S("Звук выключен. Скажите \"включи звук\", чтобы вернуть.", "Sound is off. Say \"sound on\" to bring it back.")); break;
    case RI_BRIGHT_UP: case RI_BRIGHT_DOWN: {
        int b = brightness_get() + (it == RI_BRIGHT_UP ? 20 : -20);
        if (b > 100) b = 100;
        if (b < 20) b = 20;
        brightness_set(b);
        say(S("Яркость %d%%.", "Brightness %d%%."), b);
        break;
    }
    case RI_MEMORY: say(S("Вот память:", "Here is the memory:")); run("mem"); break;
    case RI_BATTERY: run("battery"); break;
    case RI_WIFI: say(S("Вот сеть:", "Here is the network:")); run("net"); break;
    case RI_ABOUT: run("about"); break;
    case RI_CALC: do_calc(s); break;
    case RI_JOKE: say(ru ? jokes_ru[rand_n(sizeof jokes_ru / sizeof *jokes_ru)] : jokes_en[rand_n(sizeof jokes_en / sizeof *jokes_en)], neurons()); break;
    case RI_FIND: do_find(s); break;
    case RI_TRASH:
        if (confirm(S("Очистить корзину навсегда?", "Empty the trash forever?"))) run("trash empty");
        else say(S("Хорошо, корзина остаётся.", "OK, the trash stays."));
        break;
    case RI_BACKUP:
        if (confirm(S("Сделать резервную копию всех файлов?", "Back up all files?"))) run("backup");
        break;
    case RI_CLEAR: run("clear"); break;
    case RI_BYE: say(S("Пока! Зовите, если что: runi", "Bye! Call me any time: runi")); return 0;
    }
    return 1;
}

static void hist_note_user(const char *p);
static void hist_note_done(void);
void cmd_runi(char *arg)
{
    ru = lang_is_ru();
    if (in_desk() && !(arg && arg[0])) { desk_open(APP_RUNI); return; }   /* (4.7) просто runi — открыть её окно (нет Руни — там кнопка "Установить") */
    if (!runi_installed()) {
        say(S("Руни не установлена. Она бесплатная: Магазин -> Runi, или команда ruinst install runi",
              "Runi is not installed. It is free: Store -> Runi, or the command ruinst install runi"));
        return;
    }
    if (arg && arg[0]) { runi_answer(arg, 0); return; }
    say(S("Привет! Я Руни. Пишите своими словами, пустая строка - выход.", "Hi! I am Runi. Write in your own words; an empty line exits."));
    for (;;) {
        char line[160];
        shell_set_color(YELLOW);
        kprintf("> ");
        shell_set_color(0);
        shell_read_line(line, sizeof line, 0);
        char *p = line;
        while (*p == ' ') p++;
        if (!*p) break;
        hist_note_user(p);
        int r = runi_answer(p, 0);
        hist_note_done();
        if (!r) break;
    }
}

/* терминал: строка - не команда. Если она русская - может, это Руни?
   1 - Руни ответил */
static int edit_dist(const char *a, const char *b)   /* сколько букв поменять, чтобы a стало b */
{
    int la = strlen(a), lb = strlen(b), d[20][20];
    if (la > 18 || lb > 18) return 99;
    for (int i = 0; i <= la; i++) d[i][0] = i;
    for (int j = 0; j <= lb; j++) d[0][j] = j;
    for (int i = 1; i <= la; i++)
        for (int j = 1; j <= lb; j++) {
            int c = d[i - 1][j - 1] + (a[i - 1] != b[j - 1]), x = d[i - 1][j] + 1, y = d[i][j - 1] + 1;
            d[i][j] = c < x ? (c < y ? c : y) : (x < y ? x : y);
        }
    return d[la][lb];
}
const char *shell_cmd_at(int i);
int runi_try(const char *line)
{
    int cyr = 0;
    for (const unsigned char *p = (const unsigned char *)line; *p; p++) if (*p >= 0xA0 || *p == 0xD0 || *p == 0xD1) cyr = 1;
    if (!cyr) {                                         /* (4.1) латиница: опечатка в команде - подсказать, а не молчать */
        if (!runi_installed()) return 0;
        int sp = 0;
        for (const char *p = line; *p; p++) if (*p == ' ') sp = 1;
        ru = lang_is_ru();
        if (!sp) {
            char w[24];
            ksprintf(w, "%s", strlen(line) < 23 ? line : "");
            for (char *p = w; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
            const char *best = 0;
            int bd = 99, l = strlen(w);
            for (int i = 0; shell_cmd_at(i); i++) { int dd = edit_dist(w, shell_cmd_at(i)); if (dd < bd) { bd = dd; best = shell_cmd_at(i); } }
            if (best && bd > 0 && bd <= (l <= 3 ? 1 : 2)) say(S("Команды \"%s\" нет. Может, ты хотел \"%s\"?", "There is no command \"%s\". Did you mean \"%s\"?"), line, best);
            else say(S("Команды \"%s\" я не знаю. Все команды - help. А со мной можно говорить словами: \"что ты умеешь\".",
                       "I do not know the command \"%s\". All commands: help. Or talk to me: \"what can you do\"."), line);
            return 1;
        }
        return runi_answer(line, 2) >= 0;
    }

    if (!runi_installed()) {                            /* Руни нет - подсказать один раз */
        static int told;
        if (told++) return 0;
        ru = 1;
        kprintf("%s\n", C("Нет такой команды. Похоже на вопрос для Руни - установите её: ruinst install runi"));
        return 1;
    }
    return runi_answer(line, 1) >= 0;
}

/* ============================================================
   Переписка: ~/runi.txt ("> " — ваши строки, остальное — Руни),
   не больше 8 КБ (старое — стираем). Окно Руни на столе — чат.
   ============================================================ */
#define HIST_MAX 8192
/* переписка и строки окна — в большой памяти (BIG(7) после списков ruinst): ядру тесно */
static char *const hist = (char *)RUNI_MEM;
static int hist_len, hist_loaded;

static void hist_path(char *p)
{
    const char *u = user_name();
    if (u[0]) ksprintf(p, "/home/%s/runi.txt", u); else ksprintf(p, "/runi.txt");
}

static void hist_load(void)
{
    if (hist_loaded) return;
    hist_loaded = 1;
    char p[64];
    hist_path(p);
    int n = fs_ready() ? fs_read_file(p, hist, HIST_MAX) : -1;
    hist_len = n > 0 ? n : 0;
}

static void hist_add(const char *line)
{
    int l = strlen(line);
    if (l > 300) l = 300;
    if (hist_len + l + 1 > HIST_MAX) {                  /* место кончилось — забыть старую половину */
        int cut = hist_len / 2;
        while (cut < hist_len && hist[cut - 1] != '\n') cut++;
        memmove(hist, hist + cut, hist_len - cut);
        hist_len -= cut;
    }
    memcpy(hist + hist_len, line, l);
    hist_len += l;
    hist[hist_len++] = '\n';
}

static void hist_save(void)
{
    char p[64];
    hist_path(p);
    if (fs_ready()) fs_write_file(p, hist, hist_len);
}

/* ---------- окно ---------- */
#define WL 100                                          /* строк в окне (последние) */
static char (*const wl_text)[160] = (char (*)[160])(RUNI_MEM + HIST_MAX + 512);
_Static_assert(HIST_MAX + 512 + WL * 160 <= 0x6800 && 0x7000 + MAXW * 96 <= 0x8000, "runi: окно не влезает в BIG(7)");
static u8 wl_kind[WL];                                  /* 1 — вы, 2 — Руни и ответы программ */
static int wl_n, win_scroll;
static char inbuf[150];
static int inlen, win_loaded;
static char capline[160];
static int caplen;

static void wl_push(int kind, const char *t)
{
    if (wl_n == WL) { memmove(wl_text[0], wl_text[1], 160 * (WL - 1)); memmove(wl_kind, wl_kind + 1, WL - 1); wl_n--; }
    int l = strlen(t);
    if (l > 159) l = 159;
    memcpy(wl_text[wl_n], t, l);
    wl_text[wl_n][l] = 0;
    wl_kind[wl_n++] = kind;
}

static void win_load(void)
{
    if (win_loaded) return;
    win_loaded = 1;
    hist_load();
    for (int i = 0; i < hist_len; ) {                   /* прошлые переписки */
        int e = i;
        while (e < hist_len && hist[e] != '\n') e++;
        char t[160];
        int l = e - i < 159 ? e - i : 159;
        memcpy(t, hist + i, l); t[l] = 0;
        if (l) { if (t[0] == '>' && t[1] == ' ') wl_push(1, t + 2); else wl_push(2, t); }
        i = e + 1;
    }
    if (wl_n) wl_push(3, "");
}

static void cap_flush(void)
{
    if (!caplen) return;
    capline[caplen] = 0;
    wl_push(2, capline);
    hist_add(capline);
    caplen = 0;
}

static void cap_char(char c)                            /* ответы Руни и программ — в окно */
{
    if (c == '\n') { cap_flush(); return; }
    if (c == '\r') return;
    if (c == '\b') { if (caplen) caplen--; return; }
    if ((u8)c < ' ' && c != '\t') return;
    if (caplen < 158) capline[caplen++] = c;
}

/* выполнить и показать вывод в окне */
static void win_run(void (*f)(const char *), const char *arg)
{
    void (*oc)(char) = putch_capture;
    int ot = capture_task;
    putch_capture = cap_char;
    capture_task = task_current();
    win_busy = 1;
    f(arg);
    win_busy = 0;
    putch_capture = oc;
    capture_task = ot;
    cap_flush();
}

static void ask(const char *q) { runi_answer(q, 0); }
/* (4.7) Руни — программам (SYS_DESK 2 и 3): q — спросить (зовёт стол), q = 0 — забрать ответ в out; 0 — ответа ещё нет */
#define REP ((char *)(RUNI_MEM + 0x7A00))
#define REP_MAX 1000
static int rep_n, rep_ok;
static void rep_char(char c) { if ((u8)c >= ' ' && rep_n < REP_MAX - 1) REP[rep_n++] = c; else if (c == '\n' && rep_n && rep_n < REP_MAX - 1) REP[rep_n++] = ' '; }
int runi_reply(const char *q, char *out, int max)
{
    if (!q) {
        int n = rep_ok ? rep_n : 0;
        if (n >= max) n = max - 1;
        if (out && n > 0) { memcpy(out, REP, n); out[n] = 0; }
        rep_ok = 0;
        return n;
    }
    void (*oc)(char) = putch_capture;
    int ot = capture_task;
    rep_ok = rep_n = 0;
    putch_capture = rep_char; capture_task = task_current();
    talk_only = win_busy = 1;
    runi_answer(q, 0);
    talk_only = win_busy = 0;
    putch_capture = oc; capture_task = ot;
    rep_ok = 1;
    return 1;
}
static void install_runi(const char *unused)
{
    (void)unused;
    char a[32] = "ruinst update", b[32] = "ruinst install runi";
    shell_exec(a);
    shell_exec(b);
}

static void win_submit(void)
{
    inbuf[inlen] = 0;
    char *p = inbuf;
    while (*p == ' ') p++;
    if (!*p) return;
    wl_push(1, p);
    char h[160];
    ksprintf(h, "> %s", p);
    hist_add(h);
    win_scroll = 0;
    char q[150];
    memcpy(q, p, strlen(p) + 1);
    inlen = 0;
    desk_redraw();
    win_run(ask, q);
    hist_save();
    desk_redraw();
}

void runi_win_open(void) { win_load(); }

#define BTN_W 150
void runi_draw(int x, int y, int w, int h)
{
    win_load();
    ru = lang_is_ru();
    gfx_rect(x, y, w, h, WHITE);
    int lh = 11, top = y + 4, bottom = y + h - 24;
    if (!runi_installed()) {                            /* не установлена — кнопка */
        gfx_text(x + 10, y + 12, C(S("Руни - помощник-нейросеть Runix.", "Runi - the Runix neural assistant.")), BLACK);
        gfx_text(x + 10, y + 26, C(S("Она бесплатная, но её нужно скачать (~50 КБ).", "It is free, but it must be downloaded (~50 KB).")), DARKGRAY);
        gfx_rrect(x + 10, y + 44, BTN_W, 18, 4, GREEN);
        gfx_text(x + 22, y + 49, C(S("Установить Руни", "Install Runi")), WHITE);
        bottom = y + h - 4; top = y + 70;
    }
    /* строки снизу вверх, с переносом по ширине окна */
    int maxw = w - 16, rows = (bottom - top) / lh, row = rows - 1 + win_scroll;
    for (int i = wl_n - 1; i >= 0 && row >= 0; i--) {
        const char *t = wl_text[i];
        int n = strlen(t), cut[24], nc = 0, start = 0;
        while (start < n && nc < 23) {                  /* где переносить */
            int e = start, last_sp = -1;
            char tmp[160];
            while (e < n) {
                tmp[e - start] = t[e]; tmp[e - start + 1] = 0;
                if (gfx_tw(tmp) > maxw - (wl_kind[i] == 1 ? 30 : 0)) break;
                if (t[e] == ' ') last_sp = e;
                e++;
            }
            if (e < n && last_sp > start) e = last_sp + 1;
            if (e == start) e++;
            cut[nc++] = start;
            start = e;
        }
        cut[nc] = n;
        if (!n) { row--; continue; }
        for (int k = nc - 1; k >= 0 && row >= 0; k--, row--) {
            if (row >= rows) continue;
            char seg[160];
            int l = cut[k + 1] - cut[k];
            memcpy(seg, t + cut[k], l); seg[l] = 0;
            int ty = top + row * lh;
            if (wl_kind[i] == 1) {                      /* ваши — справа, синим */
                int tw = gfx_tw(seg);
                gfx_rect(x + w - tw - 12, ty - 1, tw + 6, lh, rgb_color(220, 232, 255));
                gfx_text(x + w - tw - 9, ty, seg, BLUE);
            } else gfx_text(x + 6, ty, seg, wl_kind[i] == 3 ? DARKGRAY : BLACK);
        }
    }
    if (!runi_installed()) return;
    gfx_rect(x + 4, y + h - 20, w - 8, 16, DARKGRAY);   /* строка ввода */
    gfx_rect(x + 5, y + h - 19, w - 10, 14, rgb_color(250, 250, 240));
    char show[160];
    inbuf[inlen] = 0;
    if (inlen) ksprintf(show, "%s_", inbuf);
    else ksprintf(show, "%s", C(S("Напишите Руни... (Enter - отправить)", "Write to Runi... (Enter - send)")));
    const char *sp = show;
    while (gfx_tw(sp) > w - 20 && *sp) sp++;            /* длинная — видно конец */
    gfx_text(x + 9, y + h - 16, sp, inlen ? BLACK : DARKGRAY);
}

void runi_click(int x, int y)
{
    if (!runi_installed() && x >= 10 && x < 10 + BTN_W && y >= 44 && y < 62) {
        wl_push(3, C(S("Скачиваю Руни из Магазина...", "Downloading Runi from the Store...")));
        desk_redraw(); desk_flush();
        win_run(install_runi, 0);
        if (runi_installed()) wl_push(2, C(S("Руни: Привет! Я установилась. Спросите что-нибудь.", "Runi: Hi! I am installed. Ask me something.")));
        desk_redraw();
    }
}

int runi_key(int k)
{
    if (k == '\n') { if (runi_installed()) win_submit(); return 1; }
    if (k == '\b') { if (inlen) inlen--; return 1; }
    if (k == KEY_UP) { win_scroll++; return 1; }
    if (k == KEY_DOWN) { if (win_scroll) win_scroll--; return 1; }
    if (((k >= ' ' && k < 127) || letter_key(k)) && inlen < 140) { inbuf[inlen++] = (char)k; win_scroll = 0; return 1; }
    return 0;
}

/* open runi: на столе — окно, в консоли — разговор (с прошлой перепиской) */
void runi_open(void)
{
    if (putch_hook) { desk_open(APP_RUNI); return; }
    hist_load();
    int start = hist_len, lines = 0;                    /* показать последние 8 строк */
    while (start > 0 && lines < 9) { start--; if (hist[start] == '\n') lines++; }
    if (start) start++;
    if (hist_len) {
        shell_set_color(DARKGRAY);
        kprintf("%s\n", C(lang_is_ru() ? "--- прошлая переписка ---" : "--- earlier ---"));
        for (int i = start; i < hist_len; i++) putch(hist[i]);
        shell_set_color(0);
    }
    char e[2] = "";
    cmd_runi(e);
}

/* консольный разговор: ответ Руни видно на экране и он же — в переписку */
static void (*note_old)(char);
static int note_task;
static void note_char(char c)
{
    void (*me)(char) = putch_capture;
    putch_capture = note_old;                           /* на экран — как обычно */
    putch(c);
    putch_capture = me;
    cap_char(c);
}
static void hist_note_user(const char *p)
{
    hist_load();
    char h[170];
    ksprintf(h, "> %s", p);
    hist_add(h);
    wl_push(1, p);
    note_old = putch_capture;
    note_task = capture_task;
    putch_capture = note_char;
    capture_task = task_current();
}
static void hist_note_done(void)
{
    putch_capture = note_old;
    capture_task = note_task;
    cap_flush();
    hist_save();
}

/* (3.4) Фраза, которую узнал голос (voice.c, UTF-8). На столе (F6) — в окно Руни,
   как будто её напечатали; в терминале — ответ прямо там */
void runi_voice(const char *utf8, int on_desk)
{
    char codes[150];
    utf8_to_codes(utf8, codes, sizeof codes);
    if (!runi_installed()) {
        ru = lang_is_ru();
        if (on_desk) notify(C(S("Голосу нужна Руни: она бесплатная, Магазин -> Runi", "Voice needs Runi: it is free, Store -> Runi")));
        else say(S("Голосу нужна Руни: она бесплатная, Магазин -> Runi", "Voice needs Runi: it is free, Store -> Runi"));
        return;
    }
    if (!on_desk) { runi_answer(codes, 0); return; }
    desk_open(APP_RUNI);
    win_load();
    int l = strlen(codes);
    memcpy(inbuf, codes, l + 1);
    inlen = l;
    win_submit();
}
