/* ============================================================
   mp3dec.inc — распаковщик MP3 (MPEG-1 Layer III, ISO/IEC 11172-3).

   MP3 — это кадры по 1152 отсчёта (два "гранула" по 576). В кадре:
     заголовок (частота, битрейт, моно/стерео),
     служебная часть (где что лежит, какие таблицы),
     главные данные — могут начинаться в прошлых кадрах ("резерв битов").
   Шаги для каждого гранула и канала:
     1. масштабные множители (громкость полос частот);
     2. коды Хаффмана -> целые числа 576 частот;
     3. обратно в силу звука: |x|^(4/3) * 2^(усиление/4);
     4. стерео: середина/разность (M/S) и "направление" (intensity);
     5. короткие окна — переставить; сгладить стыки полос (antialias);
     6. IMDCT: частоты -> 18 отсчётов на каждую из 32 полос (с наложением);
     7. полифазный синтез: 32 полосы -> обычные отсчёты звука.
   Всё на float (сопроцессор x87). Таблицы — mp3_tab.inc.
   Этот файл не знает про Runix: его же собирает проверка на Mac.
   ============================================================ */
#include "mp3_tab.inc"

static const u16 mp3_sfl[3][23] = {                /* границы полос (длинные окна): 44.1, 48, 32 кГц */
    { 0, 4, 8, 12, 16, 20, 24, 30, 36, 44, 52, 62, 74, 90, 110, 134, 162, 196, 238, 288, 342, 418, 576 },
    { 0, 4, 8, 12, 16, 20, 24, 30, 36, 42, 50, 60, 72, 88, 106, 128, 156, 190, 230, 276, 330, 384, 576 },
    { 0, 4, 8, 12, 16, 20, 24, 30, 36, 44, 54, 66, 82, 102, 126, 156, 194, 240, 296, 364, 448, 550, 576 } };
static const u8 mp3_sfs[3][14] = {                 /* короткие окна (умножить на 3) */
    { 0, 4, 8, 12, 16, 22, 30, 40, 52, 66, 84, 106, 136, 192 },
    { 0, 4, 8, 12, 16, 22, 28, 38, 50, 64, 80, 100, 126, 192 },
    { 0, 4, 8, 12, 16, 22, 30, 42, 58, 78, 104, 138, 180, 192 } };
static const u8 mp3_slen[16][2] = { {0,0},{0,1},{0,2},{0,3},{3,0},{1,1},{1,2},{1,3},{2,1},{2,2},{2,3},{3,1},{3,2},{3,3},{4,2},{4,3} };
static const u8 mp3_pretab[22] = { 0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2,0 };
static const u16 mp3_kbps[15] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
static const u16 mp3_rates[3] = { 44100, 48000, 32000 };

struct mp3_gr {
    int part23, bigv, gain, sfc, wsf, bt, mixed, tsel[3], sbg[3], r0, r1, pre, sfscale, c1tab;
};
struct mp3_state {
    u8 md[4096]; int md_len;                       /* резерв главных данных */
    const u8 *bp; int bitpos, bitend;              /* чтение битов */
    struct mp3_gr gr[2][2];
    int scfsi[2][4], mdb;
    u8 sfl[2][22], sfs[2][13][3];                  /* масштабные множители (длинные / короткие) */
    float xr[2][576];
    float ov[2][32][18];                           /* хвосты IMDCT для наложения */
    float v[2][1024]; int voff[2];                 /* очередь синтеза */
    float p43[1024];
    int ready;
};

static float mp3_cbrt(float x)                     /* кубический корень (x > 0): Ньютон */
{
    float y = x > 1 ? x / 3 : x;
    if (y < 1) y = 1;
    for (int i = 0; i < 40; i++) { float ny = (2 * y + x / (y * y)) / 3; if (ny == y) break; y = ny; }
    return y;
}
static float mp3_pow43(struct mp3_state *s, int n) { return n < 1024 ? s->p43[n] : (float)n * mp3_cbrt((float)n); }
static float mp3_exp2q(int q)                      /* 2^(q/4) */
{
    static const float fr[4] = { 1.0f, 1.189207115f, 1.414213562f, 1.681792831f };
    int ip = q >> 2;                               /* сдвиг вниз (и для отрицательных) */
    float v = fr[q & 3];
    while (ip > 0) { v *= 2; ip--; }
    while (ip < 0) { v *= 0.5f; ip++; }
    return v;
}

static void mp3_init(struct mp3_state *s)
{
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < 1024; i++) s->p43[i] = (float)i * mp3_cbrt((float)i);
    s->ready = 1;
}

static u32 mp3_bits(struct mp3_state *s, int n)    /* n бит из главных данных */
{
    u32 v = 0;
    while (n-- > 0) {
        int b = s->bitpos < s->bitend ? (s->bp[s->bitpos >> 3] >> (7 - (s->bitpos & 7))) & 1 : 0;
        s->bitpos++;
        v = v << 1 | b;
    }
    return v;
}

/* код Хаффмана по таблице-дереву (как в эталонном декодере ISO): x, y */
static int mp3_hdec(struct mp3_state *s, int tab, int *x, int *y)
{
    int len = mp3_htab[tab].len;
    if (!len) { *x = *y = 0; return 1; }
    const u16 *t = mp3_huff + mp3_htab[tab].off;
    int point = 0;
    for (int guard = 0; guard < 64; guard++) {
        if ((t[point] & 0xFF00) == 0) { *x = (t[point] >> 4) & 15; *y = t[point] & 15; return 1; }
        if (mp3_bits(s, 1)) { while ((t[point] & 0xFF) >= 250) point += t[point] & 0xFF; point += t[point] & 0xFF; }
        else { while ((t[point] >> 8) >= 250) point += t[point] >> 8; point += t[point] >> 8; }
        if (point >= len) break;
    }
    *x = *y = 0;
    return 0;
}

/* масштабные множители одного канала */
static void mp3_scalefac(struct mp3_state *s, int g, int ch)
{
    struct mp3_gr *G = &s->gr[g][ch];
    int s1 = mp3_slen[G->sfc][0], s2 = mp3_slen[G->sfc][1];
    if (G->wsf && G->bt == 2) {
        if (G->mixed) {
            for (int b = 0; b < 8; b++) s->sfl[ch][b] = mp3_bits(s, s1);
            for (int b = 3; b < 12; b++) for (int w = 0; w < 3; w++) s->sfs[ch][b][w] = mp3_bits(s, b < 6 ? s1 : s2);
        } else
            for (int b = 0; b < 12; b++) for (int w = 0; w < 3; w++) s->sfs[ch][b][w] = mp3_bits(s, b < 6 ? s1 : s2);
        for (int w = 0; w < 3; w++) s->sfs[ch][12][w] = 0;
        return;
    }
    static const u8 band[5] = { 0, 6, 11, 16, 21 };
    for (int k = 0; k < 4; k++) {
        if (g == 1 && s->scfsi[ch][k]) continue;      /* как в первом грануле */
        for (int b = band[k]; b < band[k + 1]; b++) s->sfl[ch][b] = mp3_bits(s, k < 2 ? s1 : s2);
    }
    s->sfl[ch][21] = 0;
}

/* Хаффман: 576 целых -> сразу в силу звука (xr) */
static void mp3_huffman(struct mp3_state *s, int g, int ch, int sr, int part2_start)
{
    struct mp3_gr *G = &s->gr[g][ch];
    int end = part2_start + G->part23;
    int is[576];
    int r1, r2;
    if (G->wsf && G->bt == 2) { r1 = 36; r2 = 576; }
    else { r1 = mp3_sfl[sr][G->r0 + 1 > 22 ? 22 : G->r0 + 1]; int k = G->r0 + G->r1 + 2; r2 = mp3_sfl[sr][k > 22 ? 22 : k]; }
    int i = 0, big = G->bigv * 2;
    if (big > 576) big = 576;
    for (; i < big; i += 2) {
        int tab = G->tsel[i < r1 ? 0 : i < r2 ? 1 : 2], x, y, lin = mp3_htab[tab].lin;
        mp3_hdec(s, tab, &x, &y);
        if (lin && x == 15) x += mp3_bits(s, lin);
        if (x && mp3_bits(s, 1)) x = -x;
        if (lin && y == 15) y += mp3_bits(s, lin);
        if (y && mp3_bits(s, 1)) y = -y;
        is[i] = x; is[i + 1] = y;
    }
    int tab = G->c1tab ? 33 : 32;                  /* четвёрки 0/1 до конца данных */
    while (i + 4 <= 576 && s->bitpos < end) {
        int x, y;
        mp3_hdec(s, tab, &x, &y);
        int val = y, q[4];
        q[0] = (val >> 3) & 1; q[1] = (val >> 2) & 1; q[2] = (val >> 1) & 1; q[3] = val & 1;
        for (int k = 0; k < 4; k++) if (q[k] && mp3_bits(s, 1)) q[k] = -1;
        if (s->bitpos > end) break;                /* залезли за конец — эта четвёрка лишняя */
        for (int k = 0; k < 4; k++) is[i + k] = q[k];
        i += 4;
    }
    for (; i < 576; i++) is[i] = 0;
    s->bitpos = end;                               /* дальше — данные следующего канала */
    /* в силу звука */
    float *xr = s->xr[ch];
    int sm = G->sfscale ? 4 : 2;                   /* множитель масштаба — в четвертях степени двойки */
    int sfb = 0, next = mp3_sfl[sr][1];
    if (G->wsf && G->bt == 2) {
        int lim = G->mixed ? 36 : 0;
        for (int k = 0; k < lim; k++) {            /* смешанное: первые 36 — длинные */
            if (k == next) { sfb++; next = mp3_sfl[sr][sfb + 1]; }
            int q = G->gain - 210 - sm * (s->sfl[ch][sfb] + (G->pre ? mp3_pretab[sfb] : 0));
            int a = is[k] < 0 ? -is[k] : is[k];
            xr[k] = a ? (is[k] < 0 ? -1 : 1) * mp3_pow43(s, a) * mp3_exp2q(q) : 0;
        }
        for (int b = G->mixed ? 3 : 0; b < 13; b++) {
            int w0 = mp3_sfs[sr][b], wd = mp3_sfs[sr][b + 1] - w0;
            for (int w = 0; w < 3; w++) {
                int q = G->gain - 210 - 8 * G->sbg[w] - sm * s->sfs[ch][b][w];
                float m = mp3_exp2q(q);
                for (int j = 0; j < wd; j++) {
                    int k = w0 * 3 + w * wd + j;
                    if (k >= 576) break;
                    int a = is[k] < 0 ? -is[k] : is[k];
                    xr[k] = a ? (is[k] < 0 ? -1 : 1) * mp3_pow43(s, a) * m : 0;
                }
            }
        }
    } else {
        for (int k = 0; k < 576; k++) {
            if (k == next) { sfb++; next = mp3_sfl[sr][sfb + 1]; }
            int a = is[k] < 0 ? -is[k] : is[k];
            if (!a) { xr[k] = 0; continue; }
            int q = G->gain - 210 - sm * (s->sfl[ch][sfb > 21 ? 21 : sfb] + (G->pre ? mp3_pretab[sfb > 21 ? 21 : sfb] : 0));
            xr[k] = (is[k] < 0 ? -1 : 1) * mp3_pow43(s, a) * mp3_exp2q(q);
        }
    }
}

/* стерео: M/S и intensity (только для длинных окон — у коротких оставляем как есть) */
static void mp3_stereo(struct mp3_state *s, int g, int sr, int modeext)
{
    float *l = s->xr[0], *r = s->xr[1];
    int ms = modeext & 2, isx = modeext & 1;
    int is_start = 576;
    struct mp3_gr *G = &s->gr[g][1];
    if (isx && !(G->wsf && G->bt == 2)) {
        int last = 575;                            /* выше последней ненулевой частоты правого — intensity */
        while (last >= 0 && r[last] == 0) last--;
        int sfb = 0;
        while (sfb < 21 && mp3_sfl[sr][sfb] <= last) sfb++;
        is_start = mp3_sfl[sr][sfb];
        for (int b = sfb; b < 21; b++) {
            int pos = s->sfl[1][b];
            if (pos >= 7) {                         /* 7 — нет направления: обычный M/S */
                if (ms) for (int k = mp3_sfl[sr][b]; k < mp3_sfl[sr][b + 1]; k++) { float m = l[k], d = r[k]; l[k] = (m + d) * 0.70710678f; r[k] = (m - d) * 0.70710678f; }
                continue;
            }
            float t = mp3_isr[pos], kl = pos == 6 ? 1 : t / (1 + t), kr = pos == 6 ? 0 : 1 / (1 + t);   /* 6 — всё влево */
            for (int k = mp3_sfl[sr][b]; k < mp3_sfl[sr][b + 1]; k++) { float v = l[k]; l[k] = v * kl; r[k] = v * kr; }
        }
    }
    if (ms) for (int k = 0; k < is_start; k++) { float m = l[k], d = r[k]; l[k] = (m + d) * 0.70710678f; r[k] = (m - d) * 0.70710678f; }
}

/* короткие окна: из "окно за окном" -> "три окна вперемешку" (так их ждёт IMDCT) */
static void mp3_reorder(struct mp3_state *s, int ch, int sr, int mixed)
{
    float tmp[576], *xr = s->xr[ch];
    for (int b = mixed ? 3 : 0; b < 13; b++) {
        int w0 = mp3_sfs[sr][b], wd = mp3_sfs[sr][b + 1] - w0;
        for (int w = 0; w < 3; w++) for (int j = 0; j < wd; j++) tmp[w0 * 3 + j * 3 + w] = xr[w0 * 3 + w * wd + j];
    }
    int from = mixed ? 36 : 0;
    memcpy(xr + from, tmp + from, (576 - from) * sizeof(float));
}

static void mp3_antialias(struct mp3_state *s, int ch, int sbmax)
{
    float *xr = s->xr[ch];
    for (int sb = 1; sb < sbmax; sb++)
        for (int i = 0; i < 8; i++) {
            int lo = 18 * sb - 1 - i, hi = 18 * sb + i;
            float a = xr[lo], b = xr[hi];
            xr[lo] = a * mp3_cs[i] - b * mp3_ca[i];
            xr[hi] = b * mp3_cs[i] + a * mp3_ca[i];
        }
}

/* IMDCT с наложением: xr (576 частот) -> xr (32 полосы по 18 отсчётов по времени) */
static void mp3_imdct(struct mp3_state *s, int ch, int bt, int mixed)
{
    float *xr = s->xr[ch];
    for (int sb = 0; sb < 32; sb++) {
        int t = (mixed && sb < 2) ? 0 : bt;
        float z[36], *X = xr + sb * 18;
        if (t != 2) {
            for (int i = 0; i < 36; i++) {
                float a = 0;
                for (int k = 0; k < 18; k++) a += X[k] * mp3_c36[i][k];
                z[i] = a * mp3_win[t][i];
            }
        } else {
            for (int i = 0; i < 36; i++) z[i] = 0;
            for (int w = 0; w < 3; w++)
                for (int i = 0; i < 12; i++) {
                    float a = 0;
                    for (int k = 0; k < 6; k++) a += X[3 * k + w] * mp3_c12[i][k];
                    z[6 + 6 * w + i] += a * mp3_win[2][i];
                }
        }
        for (int i = 0; i < 18; i++) { X[i] = z[i] + s->ov[ch][sb][i]; s->ov[ch][sb][i] = z[i + 18]; }
        if (sb & 1) for (int i = 1; i < 18; i += 2) X[i] = -X[i];   /* нечётные полосы: перевернуть частоты */
    }
}

/* синтез: 18 раз по 32 полосы -> 576 отсчётов в out (через шаг step) */
static void mp3_synth(struct mp3_state *s, int ch, short *out, int step)
{
    float *xr = s->xr[ch], *V = s->v[ch];
    for (int t = 0; t < 18; t++) {
        s->voff[ch] = (s->voff[ch] - 64) & 1023;
        float *v = V + s->voff[ch];
        float S[32];
        for (int k = 0; k < 32; k++) S[k] = xr[k * 18 + t];
        for (int i = 0; i < 64; i++) {
            float a = 0;
            for (int k = 0; k < 32; k++) a += mp3_syn[i][k] * S[k];
            v[i] = a;
        }
        for (int j = 0; j < 32; j++) {
            float a = 0;
            for (int i = 0; i < 8; i++) {
                a += V[(s->voff[ch] + i * 128 + j) & 1023] * mp3_dwin[i * 64 + j];
                a += V[(s->voff[ch] + i * 128 + 96 + j) & 1023] * mp3_dwin[i * 64 + 32 + j];
            }
            int smp = (int)(a * 32768.0f);
            out[(t * 32 + j) * step] = smp > 32767 ? 32767 : smp < -32768 ? -32768 : smp;
        }
    }
}

/* Один кадр по адресу f (n байт до конца файла). Отсчёты (1152 на канал, по очереди L R) -> pcm.
   Длина кадра в байтах или 0 (не кадр). *chans, *rate — что вышло.
   mono — свести в один канал (до синтеза: так вдвое быстрее). */
static int mp3_frame(struct mp3_state *s, const u8 *f, int n, short *pcm, int *chans, int *rate, int mono)
{
    if (n < 4 || f[0] != 0xFF || (f[1] & 0xFE) != 0xFA) return 0;      /* MPEG-1, Layer III */
    int crc = !(f[1] & 1), bri = f[2] >> 4, sri = (f[2] >> 2) & 3, pad = (f[2] >> 1) & 1;
    int mode = f[3] >> 6, modeext = (f[3] >> 4) & 3;
    if (bri == 0 || bri == 15 || sri == 3) return 0;
    int size = 144000 * mp3_kbps[bri] / mp3_rates[sri] + pad;
    if (size > n || size < 21) return 0;
    int nch = mode == 3 ? 1 : 2, si = nch == 1 ? 17 : 32;
    const u8 *p = f + 4 + (crc ? 2 : 0);
    /* служебная часть */
    s->bp = p; s->bitpos = 0; s->bitend = si * 8;
    s->mdb = mp3_bits(s, 9);
    mp3_bits(s, nch == 1 ? 5 : 3);
    for (int c = 0; c < nch; c++) for (int k = 0; k < 4; k++) s->scfsi[c][k] = mp3_bits(s, 1);
    for (int g = 0; g < 2; g++)
        for (int c = 0; c < nch; c++) {
            struct mp3_gr *G = &s->gr[g][c];
            G->part23 = mp3_bits(s, 12); G->bigv = mp3_bits(s, 9); G->gain = mp3_bits(s, 8); G->sfc = mp3_bits(s, 4);
            G->wsf = mp3_bits(s, 1);
            if (G->wsf) {
                G->bt = mp3_bits(s, 2); G->mixed = mp3_bits(s, 1);
                for (int k = 0; k < 2; k++) G->tsel[k] = mp3_bits(s, 5);
                G->tsel[2] = 0;
                for (int k = 0; k < 3; k++) G->sbg[k] = mp3_bits(s, 3);
                G->r0 = (G->bt == 2 && !G->mixed) ? 8 : 7;
                G->r1 = 20 - G->r0;
            } else {
                G->bt = 0; G->mixed = 0;
                for (int k = 0; k < 3; k++) G->tsel[k] = mp3_bits(s, 5);
                G->sbg[0] = G->sbg[1] = G->sbg[2] = 0;
                G->r0 = mp3_bits(s, 4); G->r1 = mp3_bits(s, 3);
            }
            G->pre = mp3_bits(s, 1); G->sfscale = mp3_bits(s, 1); G->c1tab = mp3_bits(s, 1);
        }
    /* главные данные: в резерв */
    const u8 *md = p + si;
    int mdl = f + size - md;
    if (mdl < 0) return size;
    if (s->md_len + mdl > (int)sizeof(s->md)) {    /* оставить хвост (не больше 511 байт назад нужно) */
        int keep = 1024 < s->md_len ? 1024 : s->md_len;
        memmove(s->md, s->md + s->md_len - keep, keep);
        s->md_len = keep;
    }
    int start = s->md_len - s->mdb;
    memcpy(s->md + s->md_len, md, mdl);
    s->md_len += mdl;
    int och = mono ? 1 : nch;
    *chans = och; *rate = mp3_rates[sri];
    if (start < 0) { memset(pcm, 0, 1152 * och * sizeof(short)); return size; }   /* нет начала данных (начало файла) */
    s->bp = s->md; s->bitpos = start * 8; s->bitend = s->md_len * 8;
    for (int g = 0; g < 2; g++) {
        for (int c = 0; c < nch; c++) {
            int p2 = s->bitpos;
            mp3_scalefac(s, g, c);
            mp3_huffman(s, g, c, sri, p2);
        }
        if (nch == 2 && mode == 1) mp3_stereo(s, g, sri, modeext);
        for (int c = 0; c < nch; c++) {
            struct mp3_gr *G = &s->gr[g][c];
            if (G->wsf && G->bt == 2) { mp3_reorder(s, c, sri, G->mixed); mp3_antialias(s, c, G->mixed ? 2 : 0); }
            else mp3_antialias(s, c, 32);
            mp3_imdct(s, c, G->wsf ? G->bt : 0, G->wsf && G->mixed);
            if (och == nch) mp3_synth(s, c, pcm + g * 576 * nch + c, nch);
        }
        if (och != nch) {                          /* в моно: среднее двух каналов, синтез один раз */
            for (int k = 0; k < 576; k++) s->xr[0][k] = (s->xr[0][k] + s->xr[1][k]) * 0.5f;
            mp3_synth(s, 0, pcm + g * 576, 1);
        }
    }
    return size;
}

/* начало звука: пропустить метку ID3v2 */
static int mp3_skip_id3(const u8 *d, int n)
{
    if (n > 10 && d[0] == 'I' && d[1] == 'D' && d[2] == '3')
        return 10 + ((d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127)) + (d[5] & 0x10 ? 10 : 0);
    return 0;
}
