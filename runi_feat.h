/* runi_feat.h — как Руни (ассистент, runi.c) превращает фразу в признаки
   для нейросети. Этот же файл берёт обучалка на Mac (tools/runi/train.c),
   поэтому нейросеть в Runix видит текст ровно так же, как при обучении.

   Фраза -> буквы (UTF-8 -> номера, маленькие, ё=е) -> слова -> для каждого
   слова: само слово, его начало (5 букв — "открой", "открыть" похожи)
   и тройки букв " от", "отк", ... Каждый признак -> номер 0..RUNI_IN-1
   (хеш). Опечатка портит 2-3 тройки из многих, поэтому Руни её прощает. */
#ifndef RUNI_FEAT_H
#define RUNI_FEAT_H

#ifndef RUNI_IN
#define RUNI_IN   1536       /* сколько разных признаков (больше — точнее, но файл весов толще) */
#endif
#define RUNI_MAXF 160        /* признаков в одной фразе — не больше */

/* одна буква: маленькая, ё -> е; не буква и не цифра — 0 */
static unsigned runi_low(unsigned c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return c;
    if (c >= 0x410 && c <= 0x42F) return c + 32;       /* А..Я */
    if (c >= 0x430 && c <= 0x44F) return c;
    if (c == 0x401 || c == 0x451) return 0x435;        /* Ё ё -> е */
    if (c >= 0x400 && c <= 0x4FF) return c | 0x50;     /* і ї є ... — как есть */
    return 0;
}

/* UTF-8 -> номера букв; пробелы между словами — 0 */
static int runi_letters(const char *s, unsigned *out, int max)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < max) {
        unsigned c = *p++;
        if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) c = ((c & 31) << 6) | (*p++ & 63);
        else if (c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        else if (c >= 0x80) continue;
        c = runi_low(c);
        if (!c && (!n || !out[n - 1])) continue;       /* несколько пробелов — один */
        out[n++] = c;
    }
    while (n && !out[n - 1]) n--;
    return n;
}

static unsigned runi_hash(unsigned h, unsigned c) { return (h ^ c) * 16777619u; }

/* признаки фразы -> f[] (номера, без повторов); сколько */
static int runi_features(const char *s, int *f)
{
    unsigned L[200];
    int n = runi_letters(s, L, 196), nf = 0;
    int i = 0;
    while (i < n && nf < RUNI_MAXF - 12) {
        int e = i;
        while (e < n && L[e]) e++;
        int len = e - i;
        unsigned hw = 2166136261u, hp = 2166136261u + 7;
        for (int k = 0; k < len; k++) { hw = runi_hash(hw, L[i + k]); if (k < 5) hp = runi_hash(hp, L[i + k]); }
        int cand[64], nc = 0;
        cand[nc++] = hw % RUNI_IN;                     /* слово целиком */
        if (len >= 4) cand[nc++] = runi_hash(hp, 99) % RUNI_IN;   /* начало слова */
        for (int k = -1; k + 2 <= len && nc < 60; k++) { /* тройки букв, с краями слова */
            unsigned a = k < 0 ? '^' : L[i + k], b = L[i + k + 1], c = k + 2 < len ? L[i + k + 2] : '$';
            unsigned h = runi_hash(runi_hash(runi_hash(2166136261u + 3, a), b), c);
            cand[nc++] = h % RUNI_IN;
        }
        for (int a = 0; a < nc && nf < RUNI_MAXF; a++) {
            int dup = 0;
            for (int b = 0; b < nf; b++) if (f[b] == cand[a]) { dup = 1; break; }
            if (!dup) f[nf++] = cand[a];
        }
        i = e + 1;
    }
    return nf;
}

#endif
