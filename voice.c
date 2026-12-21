/* ============================================================
   voice.c — голосовые команды (с 3.4 «Селен»).

   Как это работает (без интернета и без «больших» нейросетей):
   1. Вы учите Runix: каждую из 20 команд говорите два раза.
      Runix запоминает «отпечаток» каждой записи.
   2. Отпечаток: звук режется на кусочки по 23 мс (с шагом 11,6 мс),
      для каждого кусочка — быстрое преобразование Фурье и сила звука
      в 18 полосах частот «по-человечески» (мел-шкала, как слышит ухо),
      в логарифме. Потом из каждой полосы вычитается её среднее —
      так не важно, громко вы говорите или тихо.
   3. Узнавание: новую запись сравниваем со всеми отпечатками
      «эластично» (DTW — растягивая время: можно сказать быстрее
      или медленнее). Ближайший отпечаток — это команда. Если он
      далеко или почти так же близко к другой команде — Runix
      честно говорит «не понял».
   Узнаёт тот голос, которым учили. Лучше — в тишине.

   Распознаватель (до строки «---- Runix ----») собирается и на Mac
   для проверки: cc -DVOICE_HOST -O2 voice.c tools/voice_test.c
   ============================================================ */
#ifdef VOICE_HOST
#include <string.h>
typedef unsigned char u8; typedef unsigned int u32;
#else
#include "runix.h"
#endif
#include "voice_tab.h"
static int v_sin(int k) { return v_cos[k <= V_N / 4 ? V_N / 4 - k : k - V_N / 4]; }   /* sin = cos(k - N/4), k: 0..127 */
static int v_ham(int i) { return 17694 - (15073 * (i < V_N / 2 ? v_cos[i] : -v_cos[i - V_N / 2])) / 32767; }   /* 0,54 - 0,46 cos */

#define V_HOP   128                     /* шаг кусочков (11,6 мс) */
#define VF_MAX  200                     /* кусочков в одной команде (2,3 с) */
#define VF_SCAN 400                     /* кусочков в записи, где ищем речь (4,6 с) */

typedef signed char vfeat[V_NB];

#ifdef VOICE_HOST
static int v_raw_mem[VF_MAX][V_NB];
#define V_RAW v_raw_mem
#else
/* большие буферы — в KBUF (переменным модуля тесно): 0x24F000..0x290000 свободно с 3.3 */
#define V_TPL_OFF  0x250000                                   /* отпечатки: 20 команд x 2 (144 КБ) */
#define V_RAW      ((int (*)[V_NB])(KBUF + 0x274000))         /* 14,4 КБ */
#define V_X        ((vfeat *)(KBUF + 0x278000))               /* новая запись: 3,6 КБ */
#endif

/* 16 * log2(x), примерно (дробная часть — 4 бита) */
static int ilog(u32 x)
{
    if (!x) return 0;
    int m = 31;
    while (!(x >> m)) m--;
    u32 frac = m >= 4 ? (x >> (m - 4)) & 15 : (x << (4 - m)) & 15;
    return m * 16 + (int)frac;
}

/* FFT на 256 точек (целые числа, каждый шаг делит на 2 — не переполнится) */
static void fft(int *re, int *im)
{
    for (int i = 1, j = 0; i < V_N; i++) {              /* перестановка "наоборот по битам" */
        int bit = V_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) { int t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= V_N; len <<= 1) {
        int half = len >> 1, step = V_N / len;
        for (int i = 0; i < V_N; i += len)
            for (int j = 0; j < half; j++) {
                int wr = v_cos[j * step], wi = -v_sin(j * step);
                int *ar = re + i + j, *ai = im + i + j, *br = ar + half, *bi = ai + half;
                int tr = (*br * wr - *bi * wi) >> 15, ti = (*br * wi + *bi * wr) >> 15;
                *br = (*ar - tr) >> 1; *bi = (*ai - ti) >> 1;
                *ar = (*ar + tr) >> 1; *ai = (*ai + ti) >> 1;
            }
    }
}

/* Где в записи речь: по силе звука кусочков. 1 — нашли, *s..*e — кусочки */
static int find_speech(const u8 *pcm, int n, int dc, int *s, int *e)
{
    static int lg[VF_SCAN];
    int F = n >= V_N ? (n - V_N) / V_HOP + 1 : 0;
    if (F > VF_SCAN) F = VF_SCAN;
    if (F < 8) return 0;
    int hist[512];
    for (int i = 0; i < 512; i++) hist[i] = 0;
    for (int f = 0; f < F; f++) {
        u32 en = 0;
        const u8 *p = pcm + f * V_HOP;
        for (int i = 0; i < V_N; i++) { int v = p[i] - dc; en += (u32)(v * v); }
        lg[f] = ilog(en + 1);
        hist[lg[f] < 511 ? lg[f] : 511]++;
    }
    int noise = 0, cnt = 0;                             /* тишина — 10% самых тихих кусочков */
    while (noise < 511 && cnt + hist[noise] < F / 10 + 1) cnt += hist[noise++];
    int top = 0;
    for (int f = 0; f < F; f++) if (lg[f] > top) top = lg[f];
    int thr = noise + 40;                               /* в ~5,6 раза громче тишины */
    if (thr < top - 120) thr = top - 120;               /* и не тише 1/180 самого громкого */
    if (thr < ilog(256 * 4 * 4)) thr = ilog(256 * 4 * 4);   /* совсем тихо — это не речь */
    if (top < thr + 16) return 0;
    int a = -1, b = -1;
    for (int f = 0; f + 2 < F; f++) if (lg[f] > thr && lg[f + 1] > thr && lg[f + 2] > thr) { a = f; break; }
    for (int f = F - 1; f >= 2; f--) if (lg[f] > thr && lg[f - 1] > thr && lg[f - 2] > thr) { b = f; break; }
    if (a < 0 || b - a < 8) return 0;
    a = a > 3 ? a - 3 : 0;                              /* чуть захватить края (тихие звуки "с", "ф") */
    b = b + 3 < F ? b + 3 : F - 1;
    if (b - a + 1 > VF_MAX) b = a + VF_MAX - 1;
    *s = a; *e = b;
    return 1;
}

/* Отпечаток записи (8 бит без знака, 11025 Гц). Кусочков или 0 — речи нет */
int voice_features(const u8 *pcm, int n, vfeat *out)
{
    long sum = 0;
    for (int i = 0; i < n; i++) sum += pcm[i];
    int dc = n ? (int)(sum / n) : 128;
    int s, e;
    if (!find_speech(pcm, n, dc, &s, &e)) return 0;
    int (*raw)[V_NB] = V_RAW;
    static int re[V_N], im[V_N];
    int F = e - s + 1;
    for (int f = 0; f < F; f++) {
        const u8 *p = pcm + (s + f) * V_HOP;
        int prev = p[0] - dc;
        for (int i = 0; i < V_N; i++) {
            int x = p[i] - dc;
            int y = (x * 128 - prev * 121);                 /* подъём высоких (0,95): x*128 - prev*121.6 */
            prev = x;
            re[i] = (y * v_ham(i)) >> 15;
            im[i] = 0;
        }
        fft(re, im);
        u32 pw[V_N / 2];
        for (int k = 0; k < V_N / 2; k++) pw[k] = ((u32)(re[k] * re[k]) + (u32)(im[k] * im[k])) >> 2;
        const u8 *w = v_bw;
        for (int b = 0; b < V_NB; b++) {
            u32 acc = 0;
            for (int k = 0; k < v_bcnt[b]; k++) acc += (pw[v_bfirst[b] + k] >> 8) * w[k];
            w += v_bcnt[b];
            raw[f][b] = ilog(acc + 1);
        }
    }
    for (int b = 0; b < V_NB; b++) {                    /* вычесть среднее: громкость не важна */
        int m = 0;
        for (int f = 0; f < F; f++) m += raw[f][b];
        m /= F;
        for (int f = 0; f < F; f++) {
            int v = (raw[f][b] - m) / 2;
            out[f][b] = (signed char)(v > 127 ? 127 : v < -127 ? -127 : v);
        }
    }
    int k = 0;                                          /* оставить каждый второй кусочек: файл голоса вдвое меньше,  */
    for (int f = 0; f < F; f += 2, k++)                 /* а узнаёт так же (проверено на Mac: tools/voice_test.c) */
        for (int b = 0; b < V_NB; b++) out[k][b] = out[f][b];
    return k;
}

/* Насколько две записи непохожи (DTW, меньше — похожее) */
int voice_dist(const vfeat *a, int na, const vfeat *b, int nb)
{
    if (na < 1 || nb < 1 || na > 2 * nb + 10 || nb > 2 * na + 10) return 1 << 30;
    static int row0[VF_MAX + 1], row1[VF_MAX + 1];
    int *prev = row0, *cur = row1;
    const int INF = 1 << 30;
    prev[0] = 0;
    for (int j = 1; j <= nb; j++) prev[j] = INF;
    for (int i = 1; i <= na; i++) {
        cur[0] = INF;
        for (int j = 1; j <= nb; j++) {
            int d = 0;
            for (int k = 0; k < V_NB; k++) { int t = a[i - 1][k] - b[j - 1][k]; d += t < 0 ? -t : t; }
            int m = prev[j - 1];
            if (prev[j] < m) m = prev[j];
            if (cur[j - 1] < m) m = cur[j - 1];
            cur[j] = m >= INF ? INF : m + d;
        }
        int *t = prev; prev = cur; cur = t;
    }
    return prev[nb] >= INF ? INF : prev[nb] / (na + nb);
}

#ifndef VOICE_HOST
/* ---- Runix ---- */
#define NCMD 20
#define V_PHR 100                                     /* фраза в UTF-8: русская буква — 2 байта */
struct vtpl { char phr[V_PHR]; u8 n[2]; vfeat f[2][VF_MAX]; };   /* фраза (UTF-8) и два отпечатка */
struct vfile { char magic[4]; struct vtpl c[NCMD]; };            /* файл voice.dat — как в памяти */
#define V_DATA ((struct vfile *)(KBUF + V_TPL_OFF))
#define V_TPL  (V_DATA->c)
_Static_assert(V_TPL_OFF + sizeof(struct vfile) <= 0x274000, "voice: отпечатки не влезают");
#define V_WAVBUF ((u8 *)0xD00000)                     /* только для проверки: voice test/file ФАЙЛ.wav */

static const char *const v_default[NCMD] = {
    "открой музыку", "открой файлы", "открой терминал", "открой браузер", "открой галерею",
    "открой календарь", "открой блокнот", "открой рисование", "который час", "какое сегодня число",
    "закрой его", "открой видео", "открой магазин", "открой настройки", "сколько у меня картинок",
    "поставь будильник через пять минут", "открой шахматы", "что нового", "привет", "что ты умеешь" };
static const char *const v_default_en[NCMD] = {                 /* интерфейс не русский — английские фразы (Руни понимает оба) */
    "open music", "open files", "open terminal", "open browser", "open gallery",
    "open calendar", "open notepad", "open paint", "what time is it", "what is the date",
    "close it", "open video", "open store", "open settings", "how many pictures do i have",
    "set an alarm in five minutes", "open chess", "what is new", "hello", "what can you do" };
#define v_phr(c) (V_TPL[c].phr)
static int v_loaded;

static int ru_ui(void) { return lang_is_ru(); }
static void out(const char *ru, const char *en)       /* текст (UTF-8) — в терминал */
{
    static char b[400];
    utf8_to_codes(ru_ui() ? ru : en, b, sizeof b);
    kprintf("%s", b);
}
static void out_phrase(int c)
{
    static char b[200];
    utf8_to_codes(v_phr(c), b, sizeof b);
    kprintf("%s", b);
}

/* где лежит голос: 0 — дома, 1 — на разделе /data (если дома — на дискете — не хватило места) */
static void v_path(char *p, int where)
{
    const char *u = user_name();
    if (where) ksprintf_n(p, 64, "/data/voice-%s.dat", u[0] ? u : "all");
    else if (u[0]) ksprintf_n(p, 64, "/home/%s/voice.dat", u);
    else ksprintf_n(p, 64, "/voice.dat");
}

/* Плотный вид (файл voice.dat): "RVO4", потом на команду: фраза (V_PHR), n0, n1, отпечатки (n0+n1)*18.
   Он лежит в КОНЦЕ области V_DATA (sz байт) — разложить вперёд по местам: место записи
   никогда не обгоняет место чтения, так что хватает той же памяти */
static void v_expand(u32 sz)
{
    u8 *end = (u8 *)V_DATA + sizeof(struct vfile);
    int ok = sz >= 4 && sz <= sizeof(struct vfile) && !memcmp(end - sz, "RVO4", 4);
    u8 *rd = end - sz + 4;
    for (int c = 0; c < NCMD; c++) {
        struct vtpl *t = &V_TPL[c];
        if (ok && rd + V_PHR + 2 <= end) {
            int n0 = rd[V_PHR], n1 = rd[V_PHR + 1];
            if (n0 <= VF_MAX && n1 <= VF_MAX && rd + V_PHR + 2 + (n0 + n1) * V_NB <= end) {
                u8 *f1 = rd + V_PHR + 2 + n0 * V_NB;
                memmove(t->phr, rd, V_PHR); t->phr[V_PHR - 1] = 0;
                t->n[0] = n0; t->n[1] = n1;
                memmove(t->f[0], rd + V_PHR + 2, n0 * V_NB);
                memmove(t->f[1], f1, n1 * V_NB);
                rd = f1 + n1 * V_NB;
                continue;
            }
        }
        ok = 0;                                         /* нет данных или они битые — команда по умолчанию */
        ksprintf_n(t->phr, V_PHR, "%s", (lang_is_ru() ? v_default : v_default_en)[c]);
        t->n[0] = t->n[1] = 0;
    }
    memcpy(V_DATA->magic, "RVO4", 4);
}

/* прочитать отпечатки (один раз за вход в систему: имя пользователя могло смениться) */
static char v_user[32];
static void v_load(void)
{
    const char *u = user_name();
    if (v_loaded && !strcmp(u, v_user)) return;
    ksprintf_n(v_user, sizeof v_user, "%s", u);
    v_loaded = 1;
    char p[64];
    u32 sz = 0;
    u8 *end = (u8 *)V_DATA + sizeof(struct vfile);
    for (int where = 0; where < 2; where++) {
        v_path(p, where);
        sz = 0;
        if (fs_ready() && fs_stat(p, &sz) == 1 && sz >= 4 && sz <= sizeof(struct vfile) && fs_read_file(p, end - sz, sz) == (int)sz) break;
        sz = 0;
    }
    v_expand(sz);
}

static int v_save(void)
{
    u8 *base = (u8 *)V_DATA, *w = base + 4;             /* уплотнить на месте (вперёд: запись не обгоняет чтение) */
    for (int c = 0; c < NCMD; c++) {
        struct vtpl *t = &V_TPL[c];
        int n0 = t->n[0], n1 = t->n[1];
        memmove(w, t->phr, V_PHR);
        w[V_PHR] = n0; w[V_PHR + 1] = n1;
        memmove(w + V_PHR + 2, t->f[0], n0 * V_NB);
        memmove(w + V_PHR + 2 + n0 * V_NB, t->f[1], n1 * V_NB);
        w += V_PHR + 2 + (n0 + n1) * V_NB;
    }
    u32 len = w - base;
    char p[64], q[64];
    v_path(p, 0); v_path(q, 1);
    int ok = 0;
    if (fs_ready()) {
        if (fs_write_file(p, base, len)) { ok = 1; fs_remove(q); }
        else {                                          /* дома нет места — на /data (жёсткий диск) */
            fs_remove(p);
            ok = fs_write_file(q, base, len) ? 2 : 0;
        }
    }
    memmove(base + sizeof(struct vfile) - len, base, len);   /* и разложить обратно (получилось записать или нет) */
    v_expand(len);
    return ok;
}
static void v_saved(int ok)                           /* сказать, куда сохранили (или что не вышло) */
{
    if (ok == 1) out("Сохранено.\n", "Saved.\n");
    else if (ok == 2) out("Сохранено на /data (дома не хватило места).\n", "Saved to /data (no room in home).\n");
    else out("Не получилось сохранить: нет места на диске. Голос забудется после перезагрузки.\n",
             "Could not save: the disk is full. The voice will be forgotten after a restart.\n");
}
static int v_trained(void) { int k = 0; for (int c = 0; c < NCMD; c++) if (V_TPL[c].n[0] && V_TPL[c].n[1]) k++; return k; }

/* Послушать микрофон ~2,5 с. Кусочков отпечатка (в out) или 0. *why: 1 — нет звуковой карты, 2 — тишина, 3 — Esc */
static int v_listen(vfeat *outf, int *why)
{
    *why = 0;
    sound_fx(880, 80);
    sleep_ms(120);
    if (!wav_listen_start()) { *why = 1; return 0; }
    u32 end = timer_ticks() + TIMER_HZ * 5 / 2;
    while (timer_ticks() < end) {
        wav_listen_poll();
        if (key_ready() && getkey() == KEY_ESC) { int n; wav_listen_stop(&n); *why = 3; return 0; }
        sleep_ms(30);
    }
    int n;
    const u8 *pcm = wav_listen_stop(&n);
    sound_fx(660, 50);
    int f = voice_features(pcm, n, outf);
    if (!f) *why = 2;
    return f;
}

/* Какая команда. -1 — не уверены. *score — насколько близко (для отладки) */
static int v_match(const vfeat *x, int nx, int *best_out, int *second_out)
{
    int per[NCMD];
    for (int c = 0; c < NCMD; c++) {
        per[c] = 1 << 30;
        for (int r = 0; r < 2; r++) if (V_TPL[c].n[r]) { int d = voice_dist(x, nx, (const vfeat *)V_TPL[c].f[r], V_TPL[c].n[r]); if (d < per[c]) per[c] = d; }
    }
    int best = 1 << 30, bc = -1, second = 1 << 30;
    for (int c = 0; c < NCMD; c++) { if (per[c] < best) { second = best; best = per[c]; bc = c; } else if (per[c] < second) second = per[c]; }
    /* порог — по самому хозяину: насколько похожи его два повтора одной команды (медиана * 3) */
    int intra[NCMD], k = 0;
    for (int c = 0; c < NCMD; c++) if (V_TPL[c].n[0] && V_TPL[c].n[1]) intra[k++] = voice_dist((const vfeat *)V_TPL[c].f[0], V_TPL[c].n[0], (const vfeat *)V_TPL[c].f[1], V_TPL[c].n[1]);
    for (int i = 0; i < k; i++) for (int j = i + 1; j < k; j++) if (intra[j] < intra[i]) { int t = intra[i]; intra[i] = intra[j]; intra[j] = t; }
    int thr = k ? intra[k / 2] * 3 : 150;
    if (thr < 60) thr = 60;
    if (thr > 220) thr = 220;
    *best_out = best; *second_out = second;
    if (bc < 0 || best >= thr || (long)second * 100 < (long)best * 140) return -1;
    return bc;
}

/* выучить команду c (два повтора). 1 — да, 0 — нет, -1 — Esc */
static int v_learn_one(int c)
{
    for (int r = 0; r < 2; r++) {
        for (int tries = 0; ; tries++) {
            out("\n  Скажите: «", "\n  Say: \"");
            set_color(YELLOW, BLACK); out_phrase(c); set_color(LIGHTGRAY, BLACK);
            out(r ? "» ещё раз" : "»", r ? "\" once more" : "\"");
            out("  (Enter — начать, Esc — хватит)\n", "  (Enter - start, Esc - stop)\n");
            int k;
            while ((k = getkey()) != '\n' && k != KEY_ESC) {}
            if (k == KEY_ESC) return -1;
            out("  Говорите после сигнала...\n", "  Speak after the beep...\n");
            int why, f = v_listen(V_X, &why);
            if (why == 1) { out("  Нет звуковой карты или микрофона.\n", "  No sound card or microphone.\n"); return -1; }
            if (why == 3) return -1;
            if (!f) { out("  Я ничего не услышал. Говорите погромче и поближе к микрофону.\n", "  I heard nothing. Speak louder and closer to the microphone.\n"); if (tries < 3) continue; return 0; }
            if (r == 1) {                               /* второй повтор должен быть похож на первый */
                int d = voice_dist(V_X, f, (const vfeat *)V_TPL[c].f[0], V_TPL[c].n[0]);
                if (d > 220 && tries < 2) { out("  Совсем не похоже на первый раз — давайте ещё.\n", "  Not like the first time - once more.\n"); continue; }
            }
            V_TPL[c].n[r] = f;
            memcpy(V_TPL[c].f[r], V_X, f * V_NB);
            out("  Запомнил.\n", "  Got it.\n");
            break;
        }
    }
    return 1;
}

/* WAV-файл (8 или 16 бит, моно, 11025 Гц) -> 8 бит в буфер записи. Отсчётов или 0 */
static int v_load_wav(const char *path, const u8 **pcm)
{
    u8 *b = V_WAVBUF;
    int n = fs_read_file(path, b, 0x80000);
    if (n < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return 0;
    int bits = 8, ch = 1, rate = 0, at = 12, data = 0, len = 0;
    while (at + 8 <= n) {
        int sz = b[at + 4] | b[at + 5] << 8 | b[at + 6] << 16 | b[at + 7] << 24;
        if (!memcmp(b + at, "fmt ", 4)) { ch = b[at + 10]; rate = b[at + 12] | b[at + 13] << 8; bits = b[at + 22]; }
        if (!memcmp(b + at, "data", 4)) { data = at + 8; len = sz; break; }
        if (sz < 0) return 0;
        at += 8 + sz;
    }
    if (!data || ch != 1 || rate < 11000 || rate > 11100 || (bits != 8 && bits != 16)) return 0;
    if (data + len > n) len = n - data;
    u8 *o = b + 0x80000;
    int k = 0;
    for (int i = 0; i < 2205; i++) o[k++] = 128;                    /* 0,2 с тишины до и после — как у микрофона */
    if (bits == 8) for (int i = 0; i < len; i++) o[k++] = b[data + i];
    else for (int i = 0; i + 1 < len; i += 2) o[k++] = (u8)((short)(b[data + i] | b[data + i + 1] << 8) / 256 + 128);
    for (int i = 0; i < 2205; i++) o[k++] = 128;
    *pcm = o;
    return k;
}

static void v_do(int c)                               /* узнали — выполнить (через Руни) */
{
    out("Понял: «", "Understood: \"");
    set_color(YELLOW, BLACK); out_phrase(c); set_color(LIGHTGRAY, BLACK);
    out("»\n", "\"\n");
    runi_voice(v_phr(c), 0);
}

void cmd_voice(char *a)
{
    v_load();
    while (*a == ' ') a++;
    if (!strcmp(a, "list") || !strcmp(a, "help") || !strcmp(a, "?")) {
        out("Голосовые команды (выучено ", "Voice commands (learned ");
        kprintf("%d/%d):\n", v_trained(), NCMD);
        for (int c = 0; c < NCMD; c++) {
            kprintf("%3d. ", c + 1);
            out_phrase(c);
            if (V_TPL[c].n[0] && V_TPL[c].n[1]) out("  [выучено]\n", "  [learned]\n"); else out("\n", "\n");
        }
        out("voice — сказать команду (на рабочем столе — клавиша F6)\n"
            "voice learn — научить все,  voice learn 5 — только пятую\n"
            "voice set 5 открой пейнт — поменять фразу,  voice forget — забыть голос\n",
            "voice - say a command (on the desktop: the F6 key)\n"
            "voice learn - teach all,  voice learn 5 - only the 5th\n"
            "voice set 5 open paint - change a phrase,  voice forget - forget the voice\n");
        return;
    }
    if (!memcmp(a, "learn", 5)) {
        int one = 0;
        for (const char *p = a + 5; *p; p++) if (*p >= '0' && *p <= '9') one = one * 10 + *p - '0';
        if (one > NCMD) one = 0;
        out("Учим голос. Говорите обычным голосом, как будете говорить потом. Лучше — в тишине.\n",
            "Teaching the voice. Speak normally, the way you will later. Quiet room is best.\n");
        int done = 0;
        for (int c = one ? one - 1 : 0; c < (one ? one : NCMD); c++) {
            int r = v_learn_one(c);
            if (r < 0) break;
            done += r;
        }
        if (done) v_saved(v_save());
        if (done) { out("Выучено команд: ", "Commands learned: "); kprintf("%d/%d\n", v_trained(), NCMD); }
        return;
    }
    if (!memcmp(a, "set ", 4)) {
        const char *p = a + 4;
        int c = 0;
        while (*p >= '0' && *p <= '9') c = c * 10 + *p++ - '0';
        while (*p == ' ') p++;
        if (c < 1 || c > NCMD || !*p) { out("Так: voice set 5 открой пейнт\n", "Like this: voice set 5 open paint\n"); return; }
        runix_to_utf8(p, v_phr(c - 1), V_PHR);
        V_TPL[c - 1].n[0] = V_TPL[c - 1].n[1] = 0;
        v_saved(v_save());
        out("Фраза поменялась. Научите её: voice learn ", "Phrase changed. Teach it: voice learn ");
        kprintf("%d\n", c);
        return;
    }
    if (!strcmp(a, "forget")) {
        char p[64];
        v_path(p, 0); fs_remove(p);
        v_path(p, 1); fs_remove(p);
        v_loaded = 0;
        out("Голос забыт.\n", "The voice is forgotten.\n");
        return;
    }
    /* для проверки: voice file 5 a /home/x.wav (выучить из файла), voice test /home/x.wav */
    if (!memcmp(a, "file ", 5)) {
        const char *p = a + 5;
        int c = 0;
        while (*p >= '0' && *p <= '9') c = c * 10 + *p++ - '0';
        while (*p == ' ') p++;
        int r = *p == 'b' ? 1 : 0;
        while (*p && *p != ' ') p++;
        while (*p == ' ') p++;
        const u8 *pcm;
        int n = v_load_wav(p, &pcm), f = n ? voice_features(pcm, n, V_X) : 0;
        if (c < 1 || c > NCMD || !f) { out("Нужен WAV: моно, 11025 Гц, 8 или 16 бит — и в нём речь.\n", "Need a WAV: mono, 11025 Hz, 8 or 16 bit - with speech.\n"); return; }
        V_TPL[c - 1].n[r] = f;
        memcpy(V_TPL[c - 1].f[r], V_X, f * V_NB);
        out("Выучено из файла. ", "Learned from the file. ");
        v_saved(v_save());
        return;
    }
    int nx, why = 0;
    if (!memcmp(a, "test ", 5)) {
        const char *pcm;
        int n = v_load_wav(a + 5, (const u8 **)&pcm);
        nx = n ? voice_features((const u8 *)pcm, n, V_X) : 0;
        if (!nx) { out("Нужен WAV: моно, 11025 Гц, 8 или 16 бит — и в нём речь.\n", "Need a WAV: mono, 11025 Hz, 8 or 16 bit - with speech.\n"); return; }
    } else {
        if (v_trained() < 2) { out("Сначала научите меня своему голосу: voice learn\n", "First teach me your voice: voice learn\n"); return; }
        out("Говорите после сигнала...\n", "Speak after the beep...\n");
        nx = v_listen(V_X, &why);
        if (why == 1) { out("Нет звуковой карты или микрофона.\n", "No sound card or microphone.\n"); return; }
        if (!nx) { if (why != 3) out("Я ничего не услышал.\n", "I heard nothing.\n"); return; }
    }
    int best, second, c = v_match(V_X, nx, &best, &second);
    if (c < 0) { out("Не понял. Скажите ещё раз, чётко (или voice learn — поучить ещё).\n", "Did not understand. Say it again clearly (or voice learn).\n"); return; }
    v_do(c);
}

/* F6 на рабочем столе: послушать и выполнить. Ответ — уведомлением и в окне Руни */
void voice_hotkey(void)
{
    v_load();
    if (v_trained() < 2) { notify(T("First teach me your voice: in Terminal - voice learn")); return; }
    int why, nx = v_listen(V_X, &why);
    if (why == 1) { notify(T("No sound card or microphone.")); return; }
    if (!nx) { if (why != 3) notify(T("I heard nothing. Press F6 and speak.")); return; }
    int best, second, c = v_match(V_X, nx, &best, &second);
    if (c < 0) { notify(T("Did not understand. Press F6 and say it again.")); return; }
    runi_voice(v_phr(c), 1);
}
#endif
