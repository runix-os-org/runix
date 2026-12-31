/* ============================================================
   x2.c — (3.6) всё новое в модуле /sys/ext2.bin, кроме JavaScript:
     op 30  фильтры картинки (Просмотр картинок): K контраст,
            N негатив, P сепия, O мягче, E резче;
     op 100 голос Руни: прочитать текст вслух (русский или английский);
     op 101 замолчать.
   Голос — синтез по формантам (как у старых говорящих компьютеров):
   буквы -> звуки (фонемы), у каждого звука свои резонансы рта
   (форманты F1..F3), голосовые связки — импульсы с частотой тона,
   шипящие — шум. Никаких записей голоса: весь голос — эта страница кода.
   ============================================================ */
#include "js.h"

/* ---------------- фильтры картинки ---------------- */
#define fbuf ((u16 *)0x1400000)                  /* (4.6) 20 МБ — рабочая память распаковщиков картинок (image.c): только на время фильтра */
static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void picture_filter(int f, u16 *img, int w, int h)
{
    if (w <= 0 || h <= 0 || w > 256 || h > 192) return;
    int n = w * h;
    if (f == 'o' || f == 'e') memcpy(fbuf, img, n * 2);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            u32 c = gfx_rgb(img[i]);
            int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
            if (f == 'k') { r = 128 + (r - 128) * 13 / 10; g = 128 + (g - 128) * 13 / 10; b = 128 + (b - 128) * 13 / 10; }
            else if (f == 'n') { r = 255 - r; g = 255 - g; b = 255 - b; }
            else if (f == 'p') { int v = (r * 3 + g * 6 + b) / 10; r = v + 40; g = v + 20; b = v - 20; }
            else {                                       /* 3x3: соседи */
                int sr = 0, sg = 0, sb = 0, k = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        u32 q = gfx_rgb(fbuf[yy * w + xx]);
                        sr += q >> 16 & 255; sg += q >> 8 & 255; sb += q & 255; k++;
                    }
                sr /= k; sg /= k; sb /= k;
                if (f == 'o') { r = sr; g = sg; b = sb; }
                else { r += (r - sr) * 3 / 2; g += (g - sg) * 3 / 2; b += (b - sb) * 3 / 2; }
            }
            img[i] = rgb_color(clamp(r), clamp(g), clamp(b));
        }
}

/* ---------------- голос ---------------- */
#define FS 11025
#define MAXS (FS * 29)                             /* до 29 секунд речи ((4.4) место для MediaSource) */
static u8 wav[44 + MAXS];
static short raw[MAXS];                            /* сначала — с запасом громкости, потом выровняем */
static int ns;                                     /* сколько отсчётов уже есть */

/* звук: f1..f3 — форманты (Гц), d — длительность (мс), v — голос 0..10, nz — шум 0..10, nf — частота шума,
   k: 0 обычный, 1 взрывной (смычка, потом взрыв шума), 2 дрожащий (р) */
struct ph { char c; u16 f1, f2, f3; u8 d10, v, nz; u16 nf; u8 k; };
static const struct ph P[] = {
    { 'a', 700, 1250, 2600, 12, 10, 0, 0, 0 }, { 'o', 520, 880, 2400, 12, 10, 0, 0, 0 },
    { 'u', 330, 780, 2300, 11, 9, 0, 0, 0 },  { 'i', 290, 2250, 2950, 11, 9, 0, 0, 0 },
    { 'e', 480, 1850, 2550, 11, 10, 0, 0, 0 }, { 'y', 340, 1500, 2400, 11, 9, 0, 0, 0 },   /* ы */
    { 'j', 280, 2200, 2900, 5, 7, 0, 0, 0 },  { 'w', 320, 700, 2300, 5, 7, 0, 0, 0 },
    { 'm', 260, 1100, 2300, 7, 6, 0, 0, 0 },  { 'n', 260, 1650, 2600, 7, 6, 0, 0, 0 },
    { 'l', 360, 1100, 2500, 7, 7, 0, 0, 0 },  { 'r', 450, 1300, 1750, 7, 7, 0, 0, 2 },
    { 'v', 300, 1100, 2400, 6, 5, 3, 3500, 0 }, { 'f', 400, 1200, 2400, 9, 0, 4, 4000, 0 },
    { 'z', 300, 1600, 2600, 7, 5, 5, 5000, 0 }, { 's', 400, 1600, 2600, 10, 0, 7, 5600, 0 },
    { 'Z', 300, 1500, 2400, 7, 5, 5, 2600, 0 }, { 'S', 400, 1500, 2400, 10, 0, 7, 2700, 0 },   /* ж ш */
    { 'h', 500, 1300, 2500, 8, 0, 5, 1600, 0 }, { 'C', 400, 1900, 2600, 10, 0, 7, 3200, 1 },  /* х, ч */
    { 'c', 400, 1600, 2600, 10, 0, 7, 5600, 1 },                                              /* ц */
    { 'b', 300, 900, 2300, 7, 6, 2, 800, 1 }, { 'd', 300, 1700, 2600, 7, 6, 3, 3500, 1 },
    { 'g', 300, 1600, 2300, 7, 6, 3, 1800, 1 }, { 'p', 400, 900, 2300, 8, 0, 4, 900, 1 },
    { 't', 400, 1700, 2600, 8, 0, 5, 4000, 1 }, { 'k', 400, 1600, 2300, 8, 0, 5, 2000, 1 },
    { ' ', 0, 0, 0, 10, 0, 0, 0, 0 }, { ',', 0, 0, 0, 16, 0, 0, 0, 0 }, { '.', 0, 0, 0, 30, 0, 0, 0, 0 },
};
static const struct ph *ph_of(char c) { for (u32 i = 0; i < sizeof P / sizeof P[0]; i++) if (P[i].c == c) return &P[i]; return 0; }
static int is_vowel(char c) { return c == 'a' || c == 'o' || c == 'u' || c == 'i' || c == 'e' || c == 'y'; }

/* резонатор (форманта): y = a*x + b*y1 + c*y2 */
struct res { f64 a, b, c, y1, y2; };
static void res_set(struct res *r, f64 f, f64 bw)
{
    f64 e = js_exp(-3.14159265 * bw / FS);
    r->c = -e * e;
    r->b = 2 * e * js_cos(2 * 3.14159265 * f / FS);
    r->a = 1 - r->b - r->c;
}
static f64 res_run(struct res *r, f64 x) { f64 y = r->a * x + r->b * r->y1 + r->c * r->y2; r->y2 = r->y1; r->y1 = y; return y; }

static char phs[4096];                             /* звуки подряд; '!' перед гласной — ударение длиннее (не используем) */
static int nph;
static void add(char c) { if (nph < (int)sizeof phs - 1) phs[nph++] = c; }

/* число -> слова */
static const char *const ru_1[20] = { "ноль", "один", "два", "три", "четыре", "пять", "шесть", "семь", "восемь", "девять", "десять",
    "одиннадцать", "двенадцать", "тринадцать", "четырнадцать", "пятнадцать", "шестнадцать", "семнадцать", "восемнадцать", "девятнадцать" };
static const char *const ru_10[10] = { "", "", "двадцать", "тридцать", "сорок", "пятьдесят", "шестьдесят", "семьдесят", "восемьдесят", "девяносто" };
static const char *const ru_100[10] = { "", "сто", "двести", "триста", "четыреста", "пятьсот", "шестьсот", "семьсот", "восемьсот", "девятьсот" };
static const char *const en_1[20] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
    "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen" };
static const char *const en_10[10] = { "", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety" };

static int cps[2048], ncp;                         /* текст в кодах Юникода */
static void put_cp(int c) { if (ncp < 2040) cps[ncp++] = c; }
static void put_utf8(const char *s)
{
    for (const u8 *p = (const u8 *)s; *p; ) {
        int c = *p++;
        if (c >= 0xC0 && (*p & 0xC0) == 0x80) { c = (c & 0x1F) << 6 | (*p++ & 0x3F); }
        put_cp(c);
    }
}
static void num_words(int v, int ru)
{
    if (v >= 1000) {
        int t = v / 1000;
        if (ru) {
            if (t == 1) put_utf8("тысяча");
            else { if (t % 10 == 2 && t % 100 != 12) { if (t > 10) num_words(t - 2, 1), put_cp(' '); put_utf8("две"); } else num_words(t, 1);
                   put_utf8(t % 10 >= 2 && t % 10 <= 4 && (t % 100 < 10 || t % 100 > 20) ? " тысячи" : " тысяч"); }
        } else { num_words(t, 0); put_utf8(" thousand"); }
        v %= 1000; if (!v) return; put_cp(' ');
    }
    if (v >= 100) {
        if (ru) put_utf8(ru_100[v / 100]); else { put_utf8(en_1[v / 100]); put_utf8(" hundred"); }
        v %= 100; if (!v) return; put_cp(' ');
    }
    if (v >= 20) { put_utf8(ru ? ru_10[v / 10] : en_10[v / 10]); v %= 10; if (!v) return; put_cp(' '); }
    put_utf8(ru ? ru_1[v] : en_1[v]);
}

/* русские буквы -> звуки: а б в г д е ж з и й к л м н о п р с т у ф х ц ч ш щ ъ ы ь э ю я */
static const char RU[33] = "abvgdeZzijklmnoprstufhcCSS_y_eua";
static int ru_vowel(int cp) { int c = cp == 0x451 ? 5 : cp - 0x430; return c >= 0 && c < 32 && is_vowel(RU[c]); }
static void ru_word(const int *w, int n)
{
    int last = n - 1;
    while (last > 0 && (w[last] == 0x44C || w[last] == 0x44A)) last--;     /* ь ъ в конце не считаются */
    for (int i = 0; i < n; i++) {
        int c = w[i] == 0x451 ? 32 : w[i] - 0x430;
        if (c < 0 || c > 32) continue;
        int after_v = i == 0 || w[i - 1] == 0x44C || w[i - 1] == 0x44A || ru_vowel(w[i - 1]);
        if (c == 5 || c == 30 || c == 31 || c == 32) {                       /* е ю я ё: после гласной — с "й" */
            if (after_v) add('j');
            add(c == 5 ? 'e' : c == 30 ? 'u' : c == 31 ? 'a' : 'o');
            continue;
        }
        char m = RU[c];
        if (m == '_') continue;
        if (i == last) {                                                     /* звонкие в конце слова — глухие */
            const char *v = "bvgdZz", *u = "pfktSs";
            for (int k = 0; v[k]; k++) if (m == v[k]) { m = u[k]; break; }
        }
        add(m);
    }
}

/* английские буквы -> звуки (грубые правила) */
static void en_word(const int *w0, int n)
{
    char w[64];
    if (n > 60) n = 60;
    for (int i = 0; i < n; i++) w[i] = (char)(w0[i] | 32);
    w[n] = 0;
    int magic = n > 2 && w[n - 1] == 'e' && !is_vowel(w[n - 2]) && is_vowel(w[n - 3]);   /* "make", "time" */
    if (magic) n--;
    for (int i = 0; i < n; i++) {
        char c = w[i], d = i + 1 < n ? w[i + 1] : 0;
        if (c == 't' && d == 'h') { add('d'); i++; continue; }
        if (c == 's' && d == 'h') { add('S'); i++; continue; }
        if (c == 'c' && d == 'h') { add('C'); i++; continue; }
        if (c == 'p' && d == 'h') { add('f'); i++; continue; }
        if (c == 'c' && d == 'k') { add('k'); i++; continue; }
        if (c == 'q') { add('k'); add('w'); if (d == 'u') i++; continue; }
        if ((c == 'e' && (d == 'e' || d == 'a')) || (c == 'i' && d == 'e')) { add('i'); i++; continue; }
        if (c == 'o' && d == 'o') { add('u'); i++; continue; }
        if (c == 'o' && (d == 'u' || d == 'w')) { add('a'); add('u'); i++; continue; }
        if ((c == 'a' && (d == 'i' || d == 'y')) || (c == 'e' && d == 'y')) { add('e'); add('j'); i++; continue; }
        if (c == 'o' && d == 'a') { add('o'); add('u'); i++; continue; }
        if (c == 'i' && d == 'g' && i + 2 < n && w[i + 2] == 'h') { add('a'); add('j'); i += 2; continue; }
        if (magic && i == n - 2 && is_vowel(c)) {                              /* долгая гласная перед немой e */
            if (c == 'a') { add('e'); add('j'); } else if (c == 'i' || c == 'y') { add('a'); add('j'); }
            else if (c == 'o') { add('o'); add('u'); } else if (c == 'u') { add('j'); add('u'); } else add('i');
            continue;
        }
        switch (c) {
        case 'a': add(d == 'r' ? 'a' : 'e'); break;
        case 'e': if (i != n - 1 || n < 3) add('e'); break;
        case 'i': add('i'); break;
        case 'o': add('o'); break;
        case 'u': add('a'); break;
        case 'y': add(i == 0 ? 'j' : 'i'); break;
        case 'c': add(d == 'e' || d == 'i' || d == 'y' ? 's' : 'k'); break;
        case 'g': add(d == 'e' || d == 'i' ? 'Z' : 'g'); break;
        case 'j': add('d'); add('Z'); break;
        case 'x': add('k'); add('s'); break;
        case 'w': add('w'); break;
        case 'h': if (i == 0 || is_vowel(d)) add('h'); break;
        case 's': add(i == n - 1 && i > 0 && !is_vowel(w[i - 1]) ? 'z' : 's'); break;
        default: if (c >= 'a' && c <= 'z' && ph_of(c)) add(c);
        }
        if (d == c) i++;                                                        /* двойные буквы — одна */
    }
}

static void text_to_phonemes(void)
{
    nph = 0;
    int ru = 0, la = 0;
    for (int i = 0; i < ncp; i++) { if (cps[i] >= 0x430 && cps[i] <= 0x451) ru++; else if ((cps[i] | 32) >= 'a' && (cps[i] | 32) <= 'z') la++; }
    for (int i = 0; i < ncp; ) {
        int c = cps[i];
        if (c >= 0x410 && c < 0x430) c += 0x20;                              /* заглавные -> строчные */
        if (c == 0x401) c = 0x451;
        cps[i] = c;
        if ((c >= 0x430 && c <= 0x451) || ((c | 32) >= 'a' && (c | 32) <= 'z')) {
            int s = i;
            while (i < ncp) {
                int d = cps[i];
                if (d >= 0x410 && d < 0x430) cps[i] = d + 0x20;
                if (d == 0x401) cps[i] = 0x451;
                d = cps[i];
                if (!((d >= 0x430 && d <= 0x451) || ((d | 32) >= 'a' && (d | 32) <= 'z') || d == '\'')) break;
                i++;
            }
            if (cps[s] >= 0x430) ru_word(cps + s, i - s); else en_word(cps + s, i - s);
            add(' ');
            continue;
        }
        if (c >= '0' && c <= '9') {                                          /* число — словами */
            int v = 0, k = 0;
            while (i < ncp && cps[i] >= '0' && cps[i] <= '9' && k < 7) { v = v * 10 + cps[i] - '0'; i++; k++; }
            int save = ncp;
            int start = ncp;
            num_words(v > 999999 ? 999999 : v, ru >= la);
            int end = ncp;
            for (int k2 = start; k2 < end; ) {                               /* слова числа — сразу в звуки */
                int s = k2;
                while (k2 < end && cps[k2] != ' ') k2++;
                if (cps[s] >= 0x430) ru_word(cps + s, k2 - s); else en_word(cps + s, k2 - s);
                add(' ');
                k2++;
            }
            ncp = save;
            continue;
        }
        if (c == ',' || c == ';' || c == ':' || c == '-') add(',');
        else if (c == '.' || c == '!' || c == '?' || c == '\n') add('.');
        i++;
    }
}

/* звуки -> отсчёты */
static void out(f64 v)
{
    if (ns >= MAXS) return;
    int s = (int)(v * 2000);
    raw[ns++] = (short)(s < -32767 ? -32767 : s > 32767 ? 32767 : s);
}
static void synth(int rate10, int pitch)
{
    static struct res r1, r2, r3, r4, rn;
    memset(&r1, 0, sizeof r1); memset(&r2, 0, sizeof r2); memset(&r3, 0, sizeof r3); memset(&r4, 0, sizeof r4); memset(&rn, 0, sizeof rn);
    res_set(&r4, 3500, 250);
    f64 f1 = 500, f2 = 1500, f3 = 2500, phase = 0, lp = 0;
    u32 rnd = 12345;
    int total = 0;
    for (int i = 0; i < nph; i++) total += ph_of(phs[i]) ? ph_of(phs[i])->d10 : 0;
    int done = 0;
    for (int i = 0; i < nph && ns < MAXS; i++) {
        const struct ph *p = ph_of(phs[i]);
        if (!p) continue;
        int len = p->d10 * 10 * FS / 1000 * 10 / rate10;
        if (is_vowel(p->c) && i + 1 < nph && (phs[i + 1] == ' ' || phs[i + 1] == '.' || phs[i + 1] == ',')) len = len * 13 / 10;   /* гласная в конце слова — длиннее */
        if (!p->f1) {                                  /* пауза */
            for (int k = 0; k < len; k++) out(0);
            done += p->d10;
            continue;
        }
        f64 t1 = p->f1, t2 = p->f2, t3 = p->f3;
        if (!p->v && i + 1 < nph) {                    /* глухой звук: рот уже готовится к следующей гласной */
            const struct ph *q = ph_of(phs[i + 1]);
            if (q && is_vowel(q->c) && p->c == 'h') { t1 = q->f1; t2 = q->f2; t3 = q->f3; }
        }
        res_set(&rn, p->nf ? p->nf : 2000, p->nf ? p->nf / 3 : 500);
        int close = p->k == 1 ? len * 6 / 10 : 0;     /* взрывной: сначала смычка (тишина) */
        for (int k = 0; k < len; k++) {
            if ((k & 63) == 0) {                       /* каждые 64 отсчёта: форманты плавно едут к цели */
                f1 += (t1 - f1) * 0.35; f2 += (t2 - f2) * 0.35; f3 += (t3 - f3) * 0.35;
                res_set(&r1, f1, 70); res_set(&r2, f2, 100); res_set(&r3, f3, 160);
            }
            f64 prog = (done + (f64)k / len * p->d10) / (total + 1);
            f64 f0 = pitch * (1.12 - 0.25 * prog);       /* тон к концу фразы опускается */
            phase += f0 / FS;
            f64 src = 0;
            if (phase >= 1) { phase -= 1; src = 1; }
            lp = lp * 0.75 + src;                       /* мягче, чем голый импульс */
            f64 amp = 1;
            if (k < 80) amp = k / 80.0;
            if (len - k < 80) amp = (len - k) / 80.0;
            if (p->k == 2) amp *= ((k / (FS / 26)) & 1) ? 0.55 : 1;   /* р: язык дрожит */
            f64 voice = p->v / 10.0 * lp, noise = 0;
            rnd = rnd * 1103515245 + 12345;
            f64 wn = ((int)(rnd >> 16 & 0x7FFF) - 16384) / 16384.0;
            if (k < close) { voice *= p->v ? 0.25 : 0; noise = 0; }
            else {
                f64 nz = p->nz / 10.0;
                if (p->k == 1 && k - close < FS / 60) nz = 1.0;          /* взрыв */
                noise = res_run(&rn, wn) * nz * 0.9;
            }
            f64 y = res_run(&r1, voice);
            y = res_run(&r2, y);
            y = res_run(&r3, y);
            y = res_run(&r4, y) * 6;
            out((y + noise) * amp);
        }
        done += p->d10;
    }
}

static void wav_header(int n)
{
    u8 *h = wav;
    memcpy(h, "RIFF", 4);
    u32 v = 36 + n; memcpy(h + 4, &v, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    v = 16; memcpy(h + 16, &v, 4);
    u16 s = 1; memcpy(h + 20, &s, 2); memcpy(h + 22, &s, 2);      /* PCM, моно */
    v = FS; memcpy(h + 24, &v, 4); memcpy(h + 28, &v, 4);         /* 8 бит: байт в секунду = частота */
    s = 1; memcpy(h + 32, &s, 2);
    s = 8; memcpy(h + 34, &s, 2);
    memcpy(h + 36, "data", 4);
    v = n; memcpy(h + 40, &v, 4);
}

/* текст (UTF-8 или наши коды букв) -> речь; 1 — говорит */
static int say(const char *t, int len)
{
    ncp = 0;
    if (len <= 0) len = strlen(t);
    int utf = 1;
    for (int i = 0; i < len; i++) if ((u8)t[i] >= 0x80) {
        u8 c = t[i];
        int l = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 0;
        if (!l || i + l > len) { utf = 0; break; }
        for (int k = 1; k < l; k++) if (((u8)t[i + k] & 0xC0) != 0x80) utf = 0;
        i += l - 1;
    }
    for (int i = 0; i < len && ncp < 2000; i++) {
        u8 c = t[i];
        if (c < 0x80) { put_cp(c); continue; }
        if (utf) {
            if ((c & 0xE0) == 0xC0) { put_cp((c & 0x1F) << 6 | (t[i + 1] & 0x3F)); i++; }
            else if ((c & 0xF0) == 0xE0) { put_cp((c & 0x0F) << 12 | (t[i + 1] & 0x3F) << 6 | (t[i + 2] & 0x3F)); i += 2; }
        } else put_cp(code_to_cp(c));
    }
    text_to_phonemes();
    ns = 0;
    synth(10, 125);
    static int hist[256];                          /* громкость: 99,7% отсчётов — до края, редкие пики мягко срезаем */
    memset(hist, 0, sizeof hist);
    for (int i = 0; i < ns; i++) { int a = raw[i] < 0 ? -raw[i] : raw[i]; hist[a >> 7]++; }
    int peak = 255, cnt = 0;
    while (peak > 1 && cnt + hist[peak] < ns / 330) cnt += hist[peak--];
    peak = (peak + 1) << 7;
    for (int i = 0; i < ns; i++) {
        int v = raw[i] * 110 / peak;
        if (v > 110) v = 110 + (v - 110) / 4;
        if (v < -110) v = -110 + (v + 110) / 4;
        wav[44 + i] = (u8)(128 + (v > 127 ? 127 : v < -127 ? -127 : v));
    }
    wav_header(ns);
    return wav_mem(wav, 44 + ns);
}

int x2_say(const char *t) { return say(t, 0); }

int x2_op(int op, int n, char *buf, const char *s)
{
    if (op == 30) { picture_filter(n, (u16 *)buf, (int)((unsigned long)s & 0xFFFF), (int)((unsigned long)s >> 16 & 0xFFFF)); desk_redraw(); return 1; }
    if (op == 125) { extern int chrome_install(int which); return chrome_install(n); }   /* (4.6) ruinst install chrome */
    if (op >= 120 && op < 127) { extern int lxbig_op(int, int, char *, const char *); return lxbig_op(op, n, buf, s); }   /* (4.6) большие программы Linux */
    if (op == 100) return say(buf, n);
    if (op == 101) { wav_mem(0, 0); return 1; }
    if (op >= 60 && op < 76) { extern int apps2_op(int, int, char *); return apps2_op(op, n, buf); }
    if (op >= 110 && op < 118) { extern int g3d_op(int, int, char *); return g3d_op(op, n, buf); }   /* (4.1) 3D: Кристаллы */
    if (op >= 102 && op < 110) { extern int duel_op(int, int, char *); return duel_op(op, n, buf); }   /* (4.1) Дуэль по сети */
    if (op >= 92 && op < 100) { extern int vedit_op(int, int, char *); return vedit_op(op, n, buf); }   /* (4.1) Видеоредактор */
    if (op >= 84 && op < 92) { extern int tr_op(int, int, char *); return tr_op(op, n, buf); }   /* (4.1) Переводчик */
    if (op >= 76 && op < 84) { extern int maps_op(int, int, char *); return maps_op(op, n, buf); }   /* (4.1) Карты */
    if (op >= 48 && op < 52) { extern int learn_op(int, int, char *); return learn_op(op, n, buf); }
    if (op >= 40 && op < 48) { extern int lan_op(int, int, char *); return lan_op(op, n, buf); }
    return -1;
}
