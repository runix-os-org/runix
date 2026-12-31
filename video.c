/* ============================================================
   video.c — окно "Видео" (модуль /sys/ext.bin): ролики MP4.
   Картинка — свой декодер H.264 (h264.c), звук — свой AAC (aac.c),
   контейнер — mp4.c. Внизу: пауза, полоса перемотки (щелчок —
   перейти туда), время, кнопка "во весь экран".
   Клавиши: пробел — пауза, стрелки — 5 секунд назад/вперёд,
   PgUp/PgDn — минута, цифры 0..9 — к 0%..90%,
   F — во весь экран, Home — в начало.
   (4.4) Файлы больше 7.5 МБ (флешка, диск) читаются кусками, как из сети.

   Видео из интернета (video_open_url, ссылки .mp4 в браузере, команда
   video АДРЕС) идёт по сети кусками по 512 КБ (HTTP Range): задача
   "vidnet" качает куски вперёд от места, где сейчас смотрят, старые
   выбрасывает. Не успела — "Загрузка...", часы видео стоят.

   Память:
     VID_MEM  80..87.5 МБ  — файл целиком (до 7.5 МБ) или 13 кусков из сети,
                             место для ответа сервера и кадр на стыке кусков;
     VPIX     87.5..88 МБ  — готовый кадр в цветах экрана (до 640x400);
     112..124 МБ           — таблицы кадров (1 МБ), декодер (10.5 МБ), таблица цветов.
   Пока идёт фоновая загрузка браузера (та же память), видео ждёт.
   ============================================================ */
#include "runix.h"
#include "h264.h"
#include "mp4.h"
#include "aac.h"

#define VID_MEM   ((u8 *)0x5000000)
#define VID_MAX   0x780000
#define VPIX_S    ((u16 *)0x5780000)                 /* кадр до 640x400 */
#define VPIX_SMAX (640 * 400)
/* видео больше 480p: на время берём память браузера (шрифты и картинки сайтов, 64..76 МБ) */
#define XMEM      ((u8 *)0x4000000)                  /* декодеру ещё 10 МБ */
#define XMEM_SIZE 0xA00000
#define VPIX_B    ((u16 *)0x4A00000)                 /* кадр до 1280x720 (2 МБ) */
#define VPIX_BMAX (1280 * 720)
static u16 *VPIX = VPIX_S;
static int VPIX_MAX = VPIX_SMAX, big;               /* big: память браузера у нас */
void web_mem_lend(int on);                           /* web.c */
#define MP4_TAB   ((u8 *)0x7000000)                  /* таблицы кадров: 1 МБ (9 байт на кадр — минут на 25) */
#define MP4_TAB_SIZE 0xE0000                        /* таблицы кадров; последние 128 КБ — фрагменты HLS двух источников */
#define SEG_MAX   3072                                /* фрагментов у источника (по 4 с — 3.4 часа) */
#define MP4_DEC   ((u8 *)0x7100000)                  /* декодер: 10.5 МБ */
#define MP4_DEC_SIZE 0xA80000
#define CH        0x80000                            /* кусок файла из сети: 512 КБ */
#define NCH       13                                 /* кусков в памяти */
#define STAGE     ((u8 *)0x5680000)                  /* сюда приходит ответ сервера (кусок + заголовки) */
#define VTMP      ((u8 *)0x5701000)                  /* кадр видео на стыке двух кусков */
#define VTMP_MAX  0x7B000
#define ATMP      ((u8 *)0x577C000)                  /* звуковой кадр на стыке кусков: 16 КБ */
#define YUV_LUT   ((u16 *)0x7B80000)                 /* YUV -> цвет экрана, 4 узора по 64К: 512 КБ */

int web_bg_busy(void);
static struct mp4 mp4;
static struct h264 *dec;
static char name[FS_PATH_MAX], err[80], warn[200];   /* warn — показать окно-предупреждение (не хватает памяти) */
static int loaded, vn, vcur = -1, paused, pause_at, fw, fh;   /* кадров, показан, пауза, размер кадра */
static int next_s, out_n, us_per;                     /* следующий кадр для декодера, сколько показано, мкс на кадр */
static u32 t0;
static int lut_ok, win_w = 560, win_h = 360;

/* ---------- цвета: таблица YUV (BT.601) -> один из 2048 цветов, с узором 2x2 ---------- */
static void make_lut(void)
{
    if (lut_ok) return;
    static const int px[4] = { 0, 1, 0, 1 }, py[4] = { 0, 0, 1, 1 };
    for (int ph = 0; ph < 4; ph++)
        for (int y = 0; y < 64; y++)
            for (int u = 0; u < 32; u++)
                for (int v = 0; v < 32; v++) {
                    int Y = 298 * ((y << 2) + (rgb16_on ? 0 : 2) - 16), U = (u << 3) + (rgb16_on ? 1 : 4) - 128, V = (v << 3) + (rgb16_on ? 1 : 4) - 128;   /* (4.0) порог — в show() */
                    int r = (Y + 409 * V + 128) >> 8, g = (Y - 100 * U - 208 * V + 128) >> 8, b = (Y + 516 * U + 128) >> 8;
                    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
                    YUV_LUT[ph << 16 | y << 10 | u << 5 | v] = rgb_dither(r, g, b, px[ph], py[ph]);
                }
    lut_ok = 1;
}
static void show(struct h264_frame *f)                /* кадр YUV -> VPIX (fw x fh) */
{
    int w, h, st, cx, cy;
    h264_size(dec, &w, &h, &st, &cx, &cy);
    static const u8 thr[2][2] = { { 0, 2 }, { 3, 1 } }; /* (4.0) порог 2x2 до округления: в среднем — точный оттенок, без полос */
    for (int y = 0; y < fh; y++) {
        int sy = cy + (fh == h ? y : y * h / fh);
        const hu8 *Y = f->y + sy * st, *U = f->u + (sy >> 1) * (st >> 1), *V = f->v + (sy >> 1) * (st >> 1);
        const u16 *l0 = YUV_LUT + ((y & 1) << 17), *l1 = l0 + (1 << 16);
        u16 *d = VPIX + y * fw;
        if (rgb16_on) {
            const u8 *tr = thr[y & 1];
            for (int x = 0; x < fw; x++) {
                int sx = fw == w ? cx + x : cx + x * w / fw, t = tr[x & 1];
                int yy = Y[sx] + t, uu = U[sx >> 1] + t * 2, vv = V[sx >> 1] + t * 2;
                if (yy > 255) yy = 255;
                if (uu > 255) uu = 255;
                if (vv > 255) vv = 255;
                d[x] = l0[(yy >> 2) << 10 | (uu >> 3) << 5 | vv >> 3];
            }
            continue;
        }
        if (fw == w) for (int x = 0; x < fw; x++) {
            int sx = cx + x;
            d[x] = (x & 1 ? l1 : l0)[(Y[sx] >> 2) << 10 | (U[sx >> 1] >> 3) << 5 | V[sx >> 1] >> 3];
        } else for (int x = 0; x < fw; x++) {
            int sx = cx + x * w / fw;
            d[x] = (x & 1 ? l1 : l0)[(Y[sx] >> 2) << 10 | (U[sx >> 1] >> 3) << 5 | V[sx >> 1] >> 3];
        }
    }
}

/* ---------- источники: файл целиком в памяти или сеть кусками ----------
   Источник 0 — файл с картинкой (обычно и со звуком). Источник 1 — отдельный файл
   звука (PeerTube: #EXT-X-MEDIA:TYPE=AUDIO, в видеофайле звука нет). У каждого свой
   сервер, свои ячейки кусков в памяти и свои фрагменты HLS. */
struct src {
    char host[64], path[400];
    int local;                                        /* файл в общей папке Mac: читаем кусками с диска */
    u16 port;
    int tls;
    u32 ip, fsize;
    int s0, ns;                                       /* его ячейки кусков: s0..s0+ns-1 */
    int nseg;
    u32 *seg_off, *seg_len, *seg_ms;
    u8 *seg_done;
    struct mp4 *m;                                    /* в какие таблицы класть кадры из его moof */
};
static struct src SRC[2], *U = &SRC[0];              /* U — с каким сейчас говорим */
static struct mp4 mp4a;                               /* отдельный файл звука */
static int net_mode, split;                           /* split: звук из источника 1 */
#define AT (split ? &mp4a.a : &mp4.a)                 /* дорожка звука */
#define ASRC (split ? &SRC[1] : &SRC[0])
static volatile int slot_ch[NCH], net_on, net_running, net_err;
static volatile u32 need_v, need_a;                    /* что сейчас нужно видео и звуку (смещение в своём файле) */
static volatile int buffering;
static int hls;                                       /* HLS (PeerTube): фрагментированный MP4 по плейлисту */
static volatile int need_vi = -1, need_ai = -1;       /* HLS: какие кадры нужны, а в таблице их ещё нет */
static volatile u32 drawn;                            /* когда видео рисовали последний раз */
static int buf_at;
/* (4.4) MSE (Media Source Extensions): ролик кусочками от скрипта страницы.
   Кольцо 0 — видео (или видео+звук), кольцо 1 — отдельный звук. Смещения — сквозные
   (сколько байт пришло с начала), в кольце лежат последние mse_cap байт. */
static int mse, mse_want, mse_eos, mse_ok[2], mse_top[2];
static u32 mse_len[2], mse_scan[2], mse_dur;
static u8 *const mse_base[2] = { (u8 *)0x5000000, (u8 *)0x5600000 };
static const u32 mse_cap[2] = { 0x600000, 0x80000 };
#define MSE_SCR ((u8 *)0x70E0000)                     /* разбор moov (в MSE таблицы HLS не нужны) */
#define MSE_VCAP 58000
#define MSE_ACAP 43500
static void mse_copy(int k, u32 off, u32 len, u8 *dst)
{
    u32 r = off % mse_cap[k], a = mse_cap[k] - r;
    if (a >= len) memcpy(dst, mse_base[k] + r, len);
    else { memcpy(dst, mse_base[k] + r, a); memcpy(dst + a, mse_base[k], len - a); }
}

static void src_init(int two)                         /* ячейки кусков и места под фрагменты */
{
    for (int k = 0; k < 2; k++) {
        struct src *S = &SRC[k];
        S->nseg = 0;
        S->seg_off = (u32 *)(0x70E0000 + k * 0x10000); S->seg_len = S->seg_off + SEG_MAX;
        S->seg_ms = S->seg_len + SEG_MAX; S->seg_done = (u8 *)(S->seg_ms + SEG_MAX);
    }
    SRC[0].m = &mp4; SRC[1].m = &mp4a;
    SRC[0].s0 = 0; SRC[0].ns = two ? NCH - 2 : NCH;
    SRC[1].s0 = NCH - 2; SRC[1].ns = 2;
    for (int i = 0; i < NCH; i++) slot_ch[i] = -1;
}

static u32 be32v(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int url_split(const char *u)                  /* http(s)://хост[:порт]/путь (или /mac/путь) -> U */
{
    U->local = 0;
    if (u[0] == '/') {                                /* большой файл в общей папке Mac: тот же путь, что сеть */
        if (memcmp(u, "/mac/", 5)) {                  /* (4.4) большой файл на флешке или диске: тоже кусками */
            u32 fz;
            if (fs_stat(u, &fz) != 1 || !fz) return 0;
            ksprintf(U->path, "%s", u);
            U->local = 2; U->fsize = fz; U->ip = 1;
            return 1;
        }
        int sz = macfs_size(u + 4);                   /* длинные имена в списке папки обрезаны — спрашиваем сам файл */
        if (sz <= 0) return 0;
        ksprintf(U->path, "%s", u + 4);
        U->local = 1; U->fsize = sz; U->ip = 1;
        return 1;
    }
    int sec = !memcmp(u, "https://", 8), i = sec ? 8 : !memcmp(u, "http://", 7) ? 7 : -1;
    if (i < 0) return 0;
    int h = 0;
    while (u[i] && u[i] != '/' && u[i] != ':' && h < 63) U->host[h++] = u[i++];
    U->host[h] = 0;
    U->port = sec ? 443 : 80;
    if (u[i] == ':') { U->port = 0; i++; while (u[i] >= '0' && u[i] <= '9') U->port = U->port * 10 + (u[i++] - '0'); }
    ksprintf(U->path, "%s", u[i] ? u + i : "/");
    U->tls = sec;
    if (!strcmp(U->host, "mac") || !strcmp(U->host, "host")) U->ip = str_to_ip("10.0.2.2");   /* компьютер-хозяин */
    else if (U->host[0] >= '0' && U->host[0] <= '9') U->ip = str_to_ip(U->host);              /* адрес цифрами */
    else U->ip = dns_lookup(U->host);
    return U->ip != 0;
}
/* часть файла [a, b] источника U -> buf; переадресации (archive.org и др.) — за ними */
static int net_get(u32 a, u32 b, u8 *buf, int max)
{
    if (U->local) {                                   /* с диска (общая папка) */
        if (a >= U->fsize) return -416;
        int n = (int)(b - a + 1);
        if ((u32)n > U->fsize - a) n = U->fsize - a;
        if (n > max) n = max;
        int r = U->local == 2 ? fs_read_at(U->path, a, buf, n) : macfs_read_at(U->path, a, buf, n);
        http_total = U->fsize;
        return r > 0 ? r : -1;
    }
    static char range[48];
    ksprintf(range, "bytes=%u-%u", a, b);
    for (int hop = 0; hop < 6; hop++) {
        int r = http_fetch_range(U->ip, U->port, U->host, U->path, range, buf, max, HTTP_BIG | HTTP_TRUNC | (U->tls ? HTTP_TLS : 0));
        if (r > -400 && r <= -300 && http_location[0]) {
            static char loc[400];
            if (http_location[0] == '/') ksprintf(loc, "%s://%s%s", U->tls ? "https" : "http", U->host, http_location);
            else ksprintf(loc, "%s", http_location);
            if (!url_split(loc)) return -1;
            continue;
        }
        return r;
    }
    return -1;
}
static const u8 *chunk_ptr(struct src *S, int c)
{
    for (int i = S->s0; i < S->s0 + S->ns; i++) if (slot_ch[i] == c) return VID_MEM + i * CH;
    return 0;
}
/* данные файла источника S [off, off+len): указатель или 0 (ещё не скачано) */
static const u8 *data_at(struct src *S, u32 off, u32 len, u8 *tmp, int tmax)
{
    if (off + len < off) return 0;                      /* (4.5) место и размер — из файла: сумма не должна переполниться */
    if (mse) {
        int k = S == &SRC[1];
        if (!len || off + len > mse_len[k] || mse_len[k] - off > mse_cap[k]) return 0;   /* ещё не пришло / уже затёрто */
        if (off % mse_cap[k] + len <= mse_cap[k]) return mse_base[k] + off % mse_cap[k];
        if (len > (u32)tmax) return 0;
        mse_copy(k, off, len, tmp);
        return tmp;
    }
    if (!net_mode) return VID_MEM + off;
    if (!len) return 0;
    int c0 = off / CH, c1 = (off + len - 1) / CH;
    const u8 *p = chunk_ptr(S, c0);
    if (!p) return 0;
    if (c0 == c1) return p + off % CH;
    if (len > (u32)tmax) return 0;
    for (int c = c0; c <= c1; c++) if (!chunk_ptr(S, c)) return 0;
    u32 done = 0;
    for (int c = c0; c <= c1; c++) {
        u32 from = c == c0 ? off % CH : 0, n = CH - from;
        if (n > len - done) n = len - done;
        memcpy(tmp + done, chunk_ptr(S, c) + from, n);
        done += n;
    }
    return tmp;
}

/* ---------- HLS: таблицы кадров заполняются по фрагментам ---------- */
static u32 v_ms(int i) { return (u32)i * (u32)(us_per / 10) / 100; }                 /* время кадра видео */
static u32 a_ms(int i) { return AT->timescale ? (u32)i * 10240u / (AT->timescale / 100) : 0; }   /* время кадра звука (по 1024) */
static int seg_of_ms(struct src *S, u32 ms)
{
    int lo = 0, hi = S->nseg - 1;
    while (lo < hi) { int m = (lo + hi + 1) / 2; if (S->seg_ms[m] <= ms) lo = m; else hi = m - 1; }
    return lo;
}
/* (4.6) MSE: кадр i пришёл и ещё лежит в кольце */
static int mse_have(int audio, int i)
{
    struct mp4_track *T = audio ? AT : &mp4.v;
    int k = audio && split;
    return i >= 0 && i < mse_top[audio] && T->size[i] && mse_len[k] - T->off[i] <= mse_cap[k];
}
/* кадр i дорожки: 1 — известен, 0 — фрагмент ещё не разобран (просим), -1 — дыра (пропустить) */
static int known(int audio, int i)
{
    struct mp4_track *T = audio ? AT : &mp4.v;
    struct src *S = audio ? ASRC : &SRC[0];
    if (mse) {                                       /* (4.6) маленькая дыра — мимо; большая (перемотали) или уже затёртое — ждать страницу */
        if (mse_have(audio, i)) return 1;
        for (int k = i + 1; k < i + 16 && k < mse_top[audio]; k++) if (mse_have(audio, k)) return -1;
        return 0;
    }
    if (!hls || T->size[i]) return 1;
    int sg = seg_of_ms(S, audio ? a_ms(i) : v_ms(i));
    if (S->seg_done[sg]) return -1;
    if (audio) { need_ai = i; need_a = S->seg_off[sg]; } else { need_vi = i; need_v = S->seg_off[sg]; }
    return 0;
}
/* разобрать moof фрагмента sg источника S (из скачанных кусков или маленьким запросом) */
static int parse_seg(struct src *S, int sg)
{
    u32 off = S->seg_off[sg], len = S->seg_len[sg] < 0x10000 ? S->seg_len[sg] : 0x10000;
    const u8 *p = data_at(S, off, len, STAGE, CH);
    U = S;
    if (!p) { int r = net_get(off, off + len - 1, STAGE, CH); if (r < (int)len) return -1; p = STAGE; }
    u32 o = 0;
    while (o + 8 <= len && memcmp(p + o + 4, "moof", 4)) { u32 bs = be32v(p + o); if (bs < 8) return -1; o += bs; }   /* sidx — мимо */
    if (o + 8 > len) return -1;
    u32 ms = be32v(p + o);
    if (o + ms > len) {                               /* moof больше 64 КБ: взять целиком */
        if (ms > CH) return -1;
        int r = net_get(off + o, off + o + ms - 1, STAGE, CH);
        if (r < (int)ms || mp4_parse_moof(S->m, STAGE, ms, off + o) < 0) return -1;
    } else if (mp4_parse_moof(S->m, p + o, len - o, off + o) < 0) return -1;
    S->seg_done[sg] = 1;
    if (S == &SRC[0] && sg == S->nseg - 1 && mp4.v.frag_first && (int)mp4.v.frag_first < vn) vn = mp4.v.frag_first;   /* последний: точное число кадров */
    return 0;
}

/* скачать следующий нужный кусок источника S (want — с какого куска нужно). 1 — скачал, 0 — нечего, -1 — ошибка */
static int fetch_ahead(struct src *S, u32 need)
{
    int want = need / CH, total = (S->fsize + CH - 1) / CH;
    for (int k = want; k < want + S->ns - 1 + (S->ns == 2) && k < total && net_on; k++) {
        if (chunk_ptr(S, k)) continue;
        int s = -1;
        for (int i = S->s0; i < S->s0 + S->ns && s < 0; i++) if (slot_ch[i] < 0) s = i;
        for (int i = S->s0; i < S->s0 + S->ns && s < 0; i++) if (slot_ch[i] < want - 1 || slot_ch[i] > want + S->ns - 2) s = i;
        if (s < 0 && S->ns == 2) for (int i = S->s0; i < S->s0 + S->ns && s < 0; i++) if (slot_ch[i] < want) s = i;   /* звук: старый кусок — вон */
        if (s < 0) return 0;
        slot_ch[s] = -1;
        u32 a = (u32)k * CH, b = a + CH - 1;
        if (b >= S->fsize) b = S->fsize - 1;
        U = S;
        int r = net_get(a, b, STAGE, CH);
        if (r <= 0) { net_err = r ? r : -1; return -1; }
        net_err = 0;
        memcpy(VID_MEM + s * CH, STAGE, r);
        slot_ch[s] = k;
        if (hls)                                      /* фрагменты, что начались в этом куске, — сразу в таблицу */
            for (int sg = 0; sg < S->nseg; sg++)
                if (!S->seg_done[sg] && S->seg_off[sg] >= a && S->seg_off[sg] + 0x10000 <= a + (u32)r) parse_seg(S, sg);
        return 1;
    }
    return 0;
}
/* задача "vidnet": сначала таблицы (HLS), потом куски вперёд от нужного места */
static void net_task(void)
{
    net_running = 1;
    while (net_on && timer_ticks() - drawn < 30 * TIMER_HZ) {   /* окно не рисуют 30 с — уснуть */
        if (hls) {                                    /* нужные кадры ещё не в таблице: разобрать их фрагмент */
            int did = 0;
            for (int k = 0; k < 2 && !did; k++) {
                int i = k ? need_ai : need_vi;
                if (i < 0) continue;
                struct mp4_track *T = k ? AT : &mp4.v;
                struct src *S = k ? ASRC : &SRC[0];
                if (i >= T->cap || T->size[i]) { if (k) need_ai = -1; else need_vi = -1; continue; }
                int sg = seg_of_ms(S, k ? a_ms(i) : v_ms(i));
                if (S->seg_done[sg]) { if (k) need_ai = -1; else need_vi = -1; continue; }
                if (parse_seg(S, sg) < 0) { net_err = -1; sleep_ms(1000); }
                did = 1;
            }
            if (did) continue;
        }
        int r;
        if (split) {                                  /* звук — маленький, но без него тишина: сначала он */
            r = fetch_ahead(&SRC[1], need_a);
            if (r == 0) r = fetch_ahead(&SRC[0], need_v);
        } else {
            u32 nv = need_v, na = need_a;
            r = fetch_ahead(&SRC[0], na && na < nv ? na : nv);
        }
        if (r < 0) sleep_ms(1000);
        else if (r == 0) sleep_ms(30);
    }
    net_running = 0;
    task_exit();
}
static void net_stop(void)
{
    net_on = 0;
    for (int i = 0; i < 300 && net_running; i++) sleep_ms(20);   /* дождаться конца куска */
    net_mode = 0;
}

/* ---------- декодер ---------- */
static void feed_cfg(void)                           /* SPS и PPS из avcC */
{
    const u8 *c = mp4.v.cfg;
    int o = 6, n = c[5] & 31;
    for (int i = 0; i < n && o + 2 < mp4.v.cfg_len; i++) { int l = c[o] << 8 | c[o + 1]; h264_nal(dec, c + o + 2, l); o += 2 + l; }
    n = c[o++];
    for (int i = 0; i < n && o + 2 < mp4.v.cfg_len; i++) { int l = c[o] << 8 | c[o + 1]; h264_nal(dec, c + o + 2, l); o += 2 + l; }
}
static int in_page, page_req;                             /* играет прямо на странице браузера; просили — на странице */
static char inl_key[200];
static void restart(int from)                         /* декодер заново с ключевого кадра не позже from */
{
    while (from > 0 && !mp4.v.key[from] && (mse ? mse_have(0, from - 1) : !hls || mp4.v.size[from - 1])) from--;
    need_v = mp4.v.off[from];
    dec = h264_open(MP4_DEC, MP4_DEC_SIZE);
    feed_cfg();
    int sw, sh;
    if (h264_peek_size(dec, &sw, &sh) && sw * sh > 640 * 496 && himem_ok() && !prog_big_busy()) {   /* (память браузера может держать большая программа — тогда 720p не выйдет) */   /* больше 480p: память браузера */
        if (!big) {
            if (page_req) { page_req = 0; desk_open(APP_VIDEO); }   /* на странице не поместится: память браузера нужна видео — в окно */
            web_mem_lend(1); big = 1;
        }
        h264_add_mem(dec, XMEM, XMEM_SIZE);
        VPIX = VPIX_B; VPIX_MAX = VPIX_BMAX;
    }
    next_s = from; out_n = from;
}
/* довести декодер до кадра f (по порядку показа); не больше 8 кадров за раз, чтобы стол не замирал.
   -1 — нужного куска файла ещё нет (сеть) */
static int go_to(int f)
{
    int miss = 0;
    if (f < out_n - 1 || f > out_n + 90) {              /* назад или далеко вперёд: с ключевого кадра */
        if (known(0, f) == 0) return -1;              /* HLS: фрагмент ещё не разобран */
        int kf = f;                                   /* (4.6) вперёд — только если ключевой кадр ближе, чем мы уже дошли (иначе начинали бы с него вечно) */
        while (kf > 0 && !mp4.v.key[kf] && (mse ? mse_have(0, kf - 1) : !hls || mp4.v.size[kf - 1])) kf--;
        if (f < out_n - 1 || kf > next_s) restart(f);
    }
    for (int budget = 8; budget > 0 && out_n <= f; ) {
        struct h264_frame *fr = h264_out(dec);
        if (fr) {
            if (out_n == f || budget == 1) show(fr);
            h264_done(dec, fr);
            out_n++;
            continue;
        }
        if (next_s >= mp4.v.n) {
            h264_flush(dec);
            if (!(fr = h264_out(dec))) { out_n = f + 1; break; }
            show(fr); h264_done(dec, fr); out_n++;
            continue;
        }
        int kn = known(0, next_s);
        if (kn == 0) { miss = 1; break; }
        if (kn < 0) { next_s++; continue; }           /* дыра между фрагментами */
        need_v = mp4.v.off[next_s];
        const u8 *p = data_at(&SRC[0], mp4.v.off[next_s], mp4.v.size[next_s], VTMP, VTMP_MAX), *e;
        if (!p) { miss = 1; break; }
        e = p + mp4.v.size[next_s];
        if (f - out_n > 3) {                          /* отстаём: кадр, на который никто не ссылается, — пропустить */
            int ref = 0, slices = 0;
            for (const u8 *q = p; q + mp4.v.nal_len < e; ) {
                u32 l = 0;
                for (int k = 0; k < mp4.v.nal_len; k++) l = l << 8 | q[k];
                q += mp4.v.nal_len;
                int t = q[0] & 31;
                if (t == 1 || t == 5) { slices++; if (q[0] & 0x60) ref = 1; }
                if (l > (u32)(e - q)) break;
                q += l;
            }
            if (slices && !ref) { next_s++; out_n++; budget--; continue; }
        }
        while (p + mp4.v.nal_len <= e) {
            u32 l = 0;
            for (int k = 0; k < mp4.v.nal_len; k++) l = l << 8 | *p++;
            if (l > (u32)(e - p)) break;
            if (h264_nal(dec, p, l) < 0) break;
            p += l;
        }
        next_s++;
        budget--;
    }
    vcur = out_n - 1;
    return miss ? -1 : 0;
}

static void pos_save(void);
/* ---------- звук (AAC): своя задача, Intel HD Audio 48 кГц ----------
   Видео идёт по часам, звук — с того же места; пауза и перемотка запускают
   звук заново с нужного кадра. Окно закрыли (видео не рисуют) — звук замолкает. */
static struct aac aac_st;
static int now_ms(void);
static volatile int snd_on, snd_from = -1;
static void snd_task(void)
{
    static short pcm[2 * 1026], out[2 * 1100];
    int fr = 0, have = 0, pos = 0;
    u32 frac = 0;
    hda_stream_start();
    while (snd_on && timer_ticks() - drawn < TIMER_HZ) {
        if (snd_from >= 0) {
            fr = snd_from; snd_from = -1; have = 0; pos = 0; frac = 0;
            aac_init(&aac_st, AT->cfg, AT->cfg_len);
        }
        if (paused || buffering) { sleep_ms(20); continue; }
        if (hda_stream_space() < 16384 - 64 - 4800) { sleep_ms(5); continue; }   /* в карте не больше 0.1 с */
        int n = 0;
        while (n < 1100) {                            /* 48 кГц из частоты ролика: линейно между точками */
            if (pos + 1 >= have) {
                int keep = have ? 1 : 0;
                if (keep) { pcm[0] = pcm[(have - 1) * 2]; pcm[1] = pcm[(have - 1) * 2 + 1]; pos -= have - 1; }
                if (fr >= AT->n) { have = 0; break; }   /* звук кончился */
                int kn = known(1, fr);
                if (kn < 0) { fr++; continue; }
                if (kn == 0) {
                    if (mse && AT->timescale) { int c = (int)((u32)(now_ms() / 10) * (AT->timescale / 100) / 1024); if (c > fr) fr = c; }   /* (4.6) звука нет, а часы идут — не отставать */
                    if (keep) { have = 1; pos = 0; } break;
                }
                need_a = AT->off[fr];
                const u8 *ap = data_at(ASRC, AT->off[fr], AT->size[fr], ATMP, 16384);
                if (!ap) { if (keep) { have = 1; pos = 0; } break; }   /* кусок ещё не скачан — подождать */
                int got = aac_decode(&aac_st, ap, AT->size[fr], pcm + keep * 2);
                fr++;
                if (got <= 0) { have = 0; pos = 0; break; }
                have = got + keep;
                continue;
            }
            const short *p = pcm + pos * 2;
            int f = frac >> 4;
            out[n * 2] = (short)((p[0] * (4096 - f) + p[2] * f) >> 12);
            out[n * 2 + 1] = (short)((p[1] * (4096 - f) + p[3] * f) >> 12);
            n++;
            frac += (u32)aac_st.rate * 65536u / 48000u;
            pos += frac >> 16; frac &= 0xFFFF;
        }
        if (n) hda_stream_write(out, n); else sleep_ms(20);
    }
    hda_stop();
    snd_on = 0;
    task_exit();
}
static void sound_at(int ms)                          /* звук с этого места (мс от начала) */
{
    if (!AT->n || !aac_st.ok || !hda_present()) return;
    int f = (int)((u32)(ms / 1000) * (u32)aac_st.rate / 1024 + (u32)(ms % 1000) * (u32)aac_st.rate / 1024000);
    snd_from = f < AT->n ? f : AT->n;
    need_a = snd_from < AT->n && AT->size[snd_from] ? AT->off[snd_from] : 0;
    if (hls && snd_from < AT->n) known(1, snd_from);
    drawn = timer_ticks();
    if (!snd_on) { snd_on = 1; task_create("vidsound", snd_task); }
}

/* ---------- время ---------- */
static int total_ms(void) { return (int)((u32)vn * (u32)(us_per / 100) / 10); }
static int now_ms(void)
{
    if (buffering) return buf_at;
    int ms = paused ? pause_at : (int)((timer_ticks() - t0) * (1000 / TIMER_HZ));
    int t = total_ms();
    if (ms >= t && mse && !mse_eos) { if (!paused) t0 = timer_ticks() - (u32)t / (1000 / TIMER_HZ); return t; }   /* MSE: страница ещё не прислала — ждём на месте */
    if (ms >= t) { ms = t; if (!paused) { paused = 1; pause_at = t; } }   /* ролик кончился: стоп в конце */
    return ms;
}
static void seek(int ms)
{
    int t = total_ms();
    if (ms < 0) ms = 0;
    if (ms > t) ms = t;
    if (buffering) buf_at = ms;
    else if (paused) pause_at = ms; else t0 = timer_ticks() - (u32)ms / (1000 / TIMER_HZ);
    if (!paused && !buffering) sound_at(ms);
    int f = (int)((u32)(ms / 10) * 10000 / (u32)us_per);
    if (f >= vn) f = vn - 1;
    if (mse && f >= 0 && known(0, f) == 0) {             /* (4.6) этого места ещё нет: ждём, пока плеер страницы его пришлёт */
        if (!buffering) { buffering = 1; buf_at = ms; }
        vcur = -1; out_n = 1 << 29;                    /* декодер — заново, с ключевого кадра */
        need_v = mse_scan[0]; need_a = mse_scan[split ? 1 : 0];   /* старое можно затирать */
        snd_from = AT->n;
    } else if (f >= 0 && f < vn) { if (known(0, f) > 0) need_v = mp4.v.off[f]; }   /* сеть: сразу качать оттуда */
    desk_redraw();
}
static void toggle_pause(void)
{
    if (paused) {
        int at = pause_at >= total_ms() ? 0 : pause_at;   /* в конце — сначала */
        paused = 0;
        t0 = timer_ticks() - (u32)at / (1000 / TIMER_HZ);
        sound_at(at);
    } else { pause_at = now_ms(); paused = 1; pos_save(); }
    desk_redraw();
}

/* ---------- подписи (WebVTT): "00:01:02.500 --> 00:01:05.000", дальше строки текста ---------- */
struct cue { u32 a, b; char t[120]; };
#define CUES ((struct cue *)0x6F40000)               /* 256 КБ: до 2000 подписей */
#define CUE_MAX 2000
static int ncue, subs_on = 1, cue_last;
static char subs_pending[300];
void video_set_subs(const char *url) { ksprintf(subs_pending, "%s", url ? url : ""); }
static u32 vtt_time(const char **p)                    /* [чч:]мм:сс.ммм -> мс */
{
    u32 v[3] = { 0, 0, 0 }; int n = 0;
    const char *q = *p;
    while (n < 3) {
        u32 x = 0; int d = 0;
        while (*q >= '0' && *q <= '9') { x = x * 10 + (*q++ - '0'); d++; }
        if (!d) break;
        v[n++] = x;
        if (*q == ':') q++; else break;
    }
    u32 ms = 0;
    if (*q == '.' || *q == ',') { q++; int d = 0; while (*q >= '0' && *q <= '9') { if (d < 3) ms = ms * 10 + (*q - '0'); d++; q++; } while (d < 3) { ms *= 10; d++; } }
    *p = q;
    u32 s = n == 3 ? v[0] * 3600 + v[1] * 60 + v[2] : n == 2 ? v[0] * 60 + v[1] : v[0];
    return s * 1000 + ms;
}
static void load_subs(const char *url)
{
    ncue = 0; cue_last = 0;
    u8 *d;
    int n = web_fetch_big(url, &d);
    if (n <= 0) return;
    d[n] = 0;
    for (const char *p = (const char *)d; *p && ncue < CUE_MAX; ) {
        const char *e = p; while (*e && *e != '\n') e++;
        const char *arrow = 0;
        for (const char *q = p; q + 3 < e; q++) if (q[0] == '-' && q[1] == '-' && q[2] == '>') { arrow = q; break; }
        if (!arrow) { p = *e ? e + 1 : e; continue; }
        struct cue *c = &CUES[ncue];
        const char *q = p;
        c->a = vtt_time(&q);
        q = arrow + 3; while (*q == ' ') q++;
        c->b = vtt_time(&q);
        static char raw[400];
        int k = 0, tag = 0;
        p = *e ? e + 1 : e;
        while (*p && *p != '\n' && *p != '\r') {       /* строки текста до пустой */
            const char *le = p; while (*le && *le != '\n') le++;
            if (k && k < 398) raw[k++] = '\n';
            for (const char *x = p; x < le && k < 398; x++) {
                if (*x == '<') tag = 1; else if (*x == '>') tag = 0;   /* <i>, <c.color> — мимо */
                else if (!tag && *x != '\r') raw[k++] = *x;
            }
            p = *le ? le + 1 : le;
        }
        raw[k] = 0;
        utf8_to_codes(raw, c->t, sizeof(c->t));
        if (c->t[0] && c->b > c->a) ncue++;
    }
}
static void draw_subs(int x, int y, int w, int h, int ms)
{
    if (!subs_on || !ncue) return;
    int i = cue_last < ncue ? cue_last : 0;
    if (CUES[i].a > (u32)ms) i = 0;
    while (i < ncue && CUES[i].b <= (u32)ms) i++;
    cue_last = i;
    if (i >= ncue || CUES[i].a > (u32)ms) return;
    const char *t = CUES[i].t;
    static char lines[4][100];
    int nl = 0, cols = (w - 16) / 8;
    if (cols > 99) cols = 99;
    while (*t && nl < 4) {                             /* по строкам подписи, длинные — по словам */
        int n = 0; while (t[n] && t[n] != '\n') n++;
        int cut = n <= cols ? n : cols;
        if (n > cols) { while (cut > 0 && t[cut] != ' ') cut--; if (!cut) cut = cols; }
        memcpy(lines[nl], t, cut); lines[nl][cut] = 0; nl++;
        t += cut; while (*t == ' ' || *t == '\n') t++;
    }
    for (int k = 0; k < nl; k++) {
        int l = gfx_tw(lines[k]), ly = y + h - 8 - (nl - k) * 12;
        gfx_rect(x + (w - l) / 2 - 4, ly - 2, l + 8, 12, BLACK);
        gfx_text(x + (w - l) / 2, ly, lines[k], WHITE);
    }
}

/* ---------- где остановились: /var/video-pos.txt, строки "мс|адрес" (последние 30) ---------- */
static char cur_key[300];
static u32 notice_until;
static char notice[100];
#define POS_T ((char *)0x6F80000)                   /* 12 КБ: текст файла (свободная память после подписей) */
#define POS_O ((char *)0x6F84000)
static int pos_load(const char *key)
{
    char *t = POS_T;
    int n = fs_read_file("/var/video-pos.txt", t, 12000 - 1);
    if (n <= 0) return 0;
    t[n] = 0;
    int kl = strlen(key);
    for (char *p = t; *p; ) {
        char *bar = p; while (*bar && *bar != '|' && *bar != '\n') bar++;
        char *e = bar; while (*e && *e != '\n') e++;
        if (*bar == '|' && e - bar - 1 == kl && !memcmp(bar + 1, key, kl)) { int ms = 0; for (char *q = p; q < bar; q++) ms = ms * 10 + (*q - '0'); return ms; }
        p = *e ? e + 1 : e;
    }
    return 0;
}
static int total_ms(void);
static int now_ms(void);
static void pos_save(void)
{
    if (!loaded || !cur_key[0] || !vn) return;
    int ms = now_ms(), tot = total_ms();
    char *t = POS_T, *o = POS_O;
    int n = fs_read_file("/var/video-pos.txt", t, 12000 - 1);
    if (n < 0) n = 0;
    t[n] = 0;
    int on = 0, lines = 1, kl = strlen(cur_key);
    if (ms > 15000 && ms < tot - 15000) { ksprintf(o, "%d|%s\n", ms, cur_key); on = strlen(o); }   /* почти в начале или в конце — не помнить */
    for (char *p = t; *p && lines < 30; ) {
        char *bar = p; while (*bar && *bar != '|' && *bar != '\n') bar++;
        char *e = bar; while (*e && *e != '\n') e++;
        int same = *bar == '|' && e - bar - 1 == kl && !memcmp(bar + 1, cur_key, kl);
        if (!same && e > p && on + (e - p) + 2 < 12400) { memcpy(o + on, p, e - p); on += e - p; o[on++] = '\n'; lines++; }
        p = *e ? e + 1 : e;
    }
    fs_write_file("/var/video-pos.txt", o, on);
}
static void tm(char *s, int ms);
static void seek(int ms);
static void resume(const char *key)                 /* открыли — продолжить, где остановились */
{
    ksprintf(cur_key, "%s", (int)strlen(key) < (int)sizeof(cur_key) - 1 ? key : "");
    if (!loaded) return;
    int ms = pos_load(cur_key);
    if (ms <= 0 || ms >= total_ms() - 5000) return;
    seek(ms);
    char a[16];
    tm(a, ms);
    ksprintf(notice, "%s %s  (Home - %s)", T("Continuing from"), a, T("from the start"));
    notice_until = timer_ticks() + 6 * TIMER_HZ;
}

/* ---------- не хватает памяти: текст для окна-предупреждения ---------- */
static void mem_warn(int what, int a)
{
    if (what == 0) {                                  /* в компьютере мало памяти */
        ksprintf(err, "%s", T("Video needs 96 MB of memory."));
        ksprintf(warn, "%s %u MB. %s", T("Video needs 96 MB of memory, this computer has"), 1 + BOOT_MEM_KB / 1024,
                 T("In VirtualBox: Settings - System - Base Memory: 128 MB or more."));
    } else if (what == 1) {                           /* кадр слишком большой для памяти декодера */
        int w, h, st, cx, cy;
        h264_size(dec, &w, &h, &st, &cx, &cy);
        ksprintf(err, "%s", T("Not enough memory for this video."));
        ksprintf(warn, "%s (%dx%d). %s", T("Not enough memory for this video"), w, h, T("Runix plays videos up to 720p: choose a smaller size."));
    } else {                                          /* таблицы кадров не помещаются */
        ksprintf(err, "%s", T("The video is too long."));
        if (a) ksprintf(warn, "%s (%d %s). %s", T("Not enough memory: the video is too long"), a / 60, T("min"), T("Runix can play videos up to about 25 minutes."));
        else ksprintf(warn, "%s. %s", T("Not enough memory: the video is too long"), T("Runix can play videos up to about 25 minutes."));
    }
}
static void show_warn(void) { if (warn[0]) { desk_warn("Not enough memory", warn); warn[0] = 0; } }

/* ---------- открыть ---------- */
int video_mem_gen;                                   /* (4.1) Видеоредактор: окно "Видео" брало свою память */
static void stop_all(void);
void video_release(void) { if (loaded || net_running) stop_all(); }   /* (4.4) архиватору нужна эта память */
static void stop_all(void)
{
    video_mem_gen++;
    in_page = 0;
    pos_save();                                       /* запомнить, где остановились */
    snd_on = 0;
    if (big) { big = 0; web_mem_lend(0); VPIX = VPIX_S; VPIX_MAX = VPIX_SMAX; }   /* память — браузеру */
    if (net_mode || net_running) net_stop();
    loaded = 0; vn = 0; vcur = -1; err[0] = 0; buffering = 0; need_v = need_a = 0;
    hls = 0; split = 0; need_vi = need_ai = -1;
    mse = mse_want = mse_eos = 0; mse_dur = 0;
    memset(&mp4a, 0, sizeof(mp4a));
    U = &SRC[0];
}
/* таблицы уже разобраны (mp4): проверить, узнать размер кадра, пустить */
static int start_play(u32 avail)
{
    if (mp4.v.kind != 'v' || memcmp(mp4.v.codec, "avc1", 4) || !mp4.v.cfg_len) { ksprintf(err, "%s", T("Runix plays only H.264 (avc1) MP4 videos.")); return 0; }
    if (!hls) {
        for (int i = 0; i < mp4.v.n; i++) if (mp4.v.off[i] > avail || mp4.v.size[i] > avail - mp4.v.off[i]) { mp4.v.n = i; break; }   /* файл обрезан */
        for (int i = 0; i < AT->n; i++) if (AT->off[i] > avail || AT->size[i] > avail - AT->off[i]) { AT->n = i; break; }
        if (!mp4.v.n) { ksprintf(err, "%s", T("MP4: no video frames.")); return 0; }
        u32 per = mp4.v.duration / mp4.v.n, ts = mp4.v.timescale ? mp4.v.timescale : 1;
        us_per = ts >= 1000 ? per * 1000 / (ts / 1000) : per * 1000000 / ts;
        if (us_per < 5000 || us_per > 1000000) us_per = 33333;
    }
    make_lut();
    fw = fh = 0;
    restart(0);
    for (int i = 0; i < 600 && vcur < 0; i++) {        /* первый кадр (по сети — подождать, до 30 с) */
        if (go_to(0) < 0) { if (net_err || mse) break; sleep_ms(50); }
        else if (vcur < 0 && next_s >= mp4.v.n) break;
    }
    int w, h, st, cx, cy;
    h264_size(dec, &w, &h, &st, &cx, &cy);
    if (h264_oom(dec)) { mem_warn(1, 0); return 0; }   /* кадр не поместился в память декодера */
    if (!w) {
        if (net_mode) ksprintf(err, "%s %d", T("Can not download the video:"), net_err);
        else ksprintf(err, "H.264: %s", h264_error(dec)[0] ? h264_error(dec) : "can not decode");
        return 0;
    }
    fw = w; fh = h;
    int lw = big ? 1280 : 640, lh = big ? 720 : 400;
    if (fw > lw) { fh = fh * lw / fw; fw = lw; }      /* больше, чем помещается, — уменьшить */
    if (fh > lh) { fw = fw * lh / fh; fh = lh; }
    restart(0);
    for (int i = 0; i < 600 && vcur < 0; i++) if (go_to(0) < 0) { if (mse) break; sleep_ms(50); }
    if (!hls) vn = mp4.v.n;
    loaded = 1;
    paused = 0; t0 = timer_ticks();
    aac_st.ok = 0;
    if (AT->kind == 'a' && !memcmp(AT->codec, "mp4a", 4) && AT->cfg_len && aac_init(&aac_st, AT->cfg, AT->cfg_len) == 0) sound_at(0);
    return 1;
}
static int load(const char *path)
{
    stop_all();
    if (!himem_ok()) { mem_warn(0, 0); return 0; }
    if (web_bg_busy()) { ksprintf(err, "%s", T("Wait: a download is running.")); return 0; }
    int n = fs_read_file(path, (char *)VID_MEM, VID_MAX);
    if (n < 16) { ksprintf(err, "%s", T("Can not read the file.")); return 0; }
    if (mp4_parse(&mp4, VID_MEM, n, MP4_TAB, MP4_TAB_SIZE) < 0) {
        if (!strcmp(mp4.err, "out of memory")) mem_warn(2, 0); else ksprintf(err, "MP4: %s", mp4.err);
        return 0;
    }
    return start_play(n);
}
/* по сети: начало файла, найти moov (в начале или в конце), разобрать, качать кусками */
static int get_text_into(struct src *S, const char *url)   /* текст плейлиста источника S -> STAGE */
{
    U = S;
    if (!url_split(url)) return -1;
    int r = net_get(0, 0x3FFFE, STAGE, 0x3FFFF);
    if (r <= 0) return r ? r : -1;
    STAGE[r] = 0;
    return r;
}
static int load_url(const char *url)
{
    stop_all();
    if (!himem_ok()) { mem_warn(0, 0); return 0; }
    if (web_bg_busy()) { ksprintf(err, "%s", T("Wait: a download is running.")); return 0; }
    if (!net_up() && !net_init()) { ksprintf(err, "%s", T("No network.")); return 0; }
    src_init(0);
    U = &SRC[0];
    if (!url_split(url)) { ksprintf(err, "%s", T("Can not find the server.")); return 0; }
    int r = net_get(0, CH - 1, VID_MEM, CH);
    if (r <= 0) { ksprintf(err, "%s %d", T("Can not download the video:"), r); return 0; }
    u32 fsize = SRC[0].fsize = http_total;
    if (!fsize) {                                      /* сервер не умеет части: только маленький файл целиком */
        if (r >= CH) { ksprintf(err, "%s", T("The server can not send parts of the file.")); return 0; }
        if (mp4_parse(&mp4, VID_MEM, r, MP4_TAB, MP4_TAB_SIZE) < 0) { ksprintf(err, "MP4: %s", mp4.err); return 0; }
        return start_play(r);
    }
    u32 mo = 0, ms = 0;
    const u8 *mbuf = VID_MEM;
    u32 mlen = r;
    if (!mp4_find_moov(VID_MEM, r, &mo, &ms) || mo + ms > (u32)r) {
        for (int k = 0; k < 6 && !ms; k++) {              /* moov дальше: смотрим заголовки коробок */
            if (mo + 16 > fsize) break;
            int g = net_get(mo, mo + 15, STAGE, 16);
            if (g < 8) break;
            u32 sz = be32v(STAGE);
            if (sz == 1 && g >= 16) sz = be32v(STAGE + 12);
            if (!memcmp(STAGE + 4, "moov", 4)) ms = sz;
            else if (sz < 8) break;
            else mo += sz;
        }
        if (!ms) { ksprintf(err, "%s", T("MP4: no moov (not a streamable video).")); return 0; }
        if (ms > VID_MAX - 0x1000) { mem_warn(2, 0); return 0; }
        int g = net_get(mo, mo + ms - 1, VID_MEM, VID_MAX - 0x1000);
        if (g < (int)ms) { ksprintf(err, "%s %d", T("Can not download the video:"), g); return 0; }
        mlen = ms;
    }
    if (mp4_parse(&mp4, mbuf, mlen, MP4_TAB, MP4_TAB_SIZE) < 0) {
        if (!strcmp(mp4.err, "out of memory")) mem_warn(2, 0); else ksprintf(err, "MP4: %s", mp4.err);
        return 0;
    }
    src_init(0);                                      /* память кусков: дальше VID_MEM — под куски */
    net_mode = 1; net_err = 0;
    need_v = mp4.v.n ? mp4.v.off[0] : 0;
    drawn = timer_ticks();
    net_on = 1;
    task_create("vidnet", net_task);
    return start_play(fsize);
}
/* ---------- HLS: плейлист .m3u8 (PeerTube) ---------- */
static char pl_url[400];
/* ссылка из плейлиста -> полный адрес. (3.4) cap — размер out: длинное обрезается, а не портит память */
static void resolve_n(const char *base, const char *ref, char *out, unsigned long cap)
{
    if (cap == (unsigned long)-1) cap = 400;
    if (!memcmp(ref, "http://", 7) || !memcmp(ref, "https://", 8)) { ksprintf_n(out, cap, "%s", ref); return; }
    unsigned long slash = 0, hostend = 0;
    for (int i = 0; base[i] && base[i] != '?'; i++) if (base[i] == '/') { slash = i; if (!hostend && i > 8) hostend = i; }
    if (slash + 2 > cap) { out[0] = 0; return; }
    if (ref[0] == '/') { ksprintf_n(out, cap, "%s", base); unsigned long e = hostend ? hostend : slash; if (e < cap) out[e] = 0; ksprintf_n(out + strlen(out), cap - strlen(out), "%s", ref); return; }
    memcpy(out, base, slash + 1); out[slash + 1] = 0;
    ksprintf_n(out + slash + 1, cap - slash - 1, "%s", ref);
}
#define resolve(base, ref, out) resolve_n((base), (ref), (out), __builtin_object_size((out), 1))
static const char *find_str(const char *h, const char *n)   /* подстрока (в ядре нет strstr) */
{
    int l = strlen(n);
    for (; *h; h++) if (!memcmp(h, n, l)) return h;
    return 0;
}
static const char *line_next(const char *p) { while (*p && *p != '\n') p++; return *p ? p + 1 : p; }
static int starts(const char *p, const char *w) { while (*w) if (*p++ != *w++) return 0; return 1; }
static u32 num(const char **p) { u32 v = 0; while (**p >= '0' && **p <= '9') v = v * 10 + (*(*p)++ - '0'); return v; }
/* скачать текст плейлиста в STAGE */
static int get_text(const char *url)
{
    U = &SRC[0];
    if (!url_split(url)) return -1;
    int r = net_get(0, 0x3FFFE, STAGE, 0x3FFFF);
    if (r <= 0) return r ? r : -1;
    STAGE[r] = 0;
    return r;
}
/* плейлист разрешения: карта (moov) и фрагменты "длина@смещение" одного файла -> источник S.
   Сколько мс всего; 0 — не вышло */
static u32 media_playlist(struct src *S, const char *base, const char *t, char *file, u32 *map_off, u32 *map_len)
{
    u32 acc = 0, cur = 0, next_off = 0;
    file[0] = 0; *map_off = *map_len = 0;
    S->nseg = 0;
    for (const char *p = t; *p; p = line_next(p)) {
        if (starts(p, "#EXT-X-MAP:")) {
            const char *u = find_str(p, "URI=\""), *b = find_str(p, "BYTERANGE=\"");
            if (u) { u += 5; int k = 0; static char m[400]; while (*u && *u != '"' && k < 399) m[k++] = *u++; m[k] = 0; resolve(base, m, file); }
            if (b) { b += 11; *map_len = num(&b); if (*b == '@') { b++; *map_off = num(&b); } }
        } else if (starts(p, "#EXTINF:")) {
            const char *q = p + 8;
            u32 sec = num(&q), ms = 0;
            if (*q == '.') { q++; int d = 0; while (*q >= '0' && *q <= '9') { if (d < 3) ms = ms * 10 + (*q - '0'); d++; q++; } while (d < 3) { ms *= 10; d++; } }
            cur = sec * 1000 + ms;
        } else if (starts(p, "#EXT-X-BYTERANGE:")) {
            const char *q = p + 17;
            u32 len = num(&q), off = next_off;
            if (*q == '@') { q++; off = num(&q); }
            if (S->nseg < SEG_MAX) { S->seg_off[S->nseg] = off; S->seg_len[S->nseg] = len; S->seg_ms[S->nseg] = acc; S->seg_done[S->nseg] = 0; S->nseg++; }
            acc += cur; next_off = off + len;
        }
    }
    if (!S->nseg || !file[0] || !*map_len) return 0;
    return acc;
}
/* открыть файл источника S: карту (ftyp + moov) -> m. 1 — получилось */
static int open_source(struct src *S, const char *file, u32 map_off, u32 map_len, struct mp4 *m, u8 *mem, int memsize)
{
    U = S;
    if (!url_split(file)) { ksprintf(err, "%s", T("Can not find the server.")); return 0; }
    int r = net_get(map_off, map_off + map_len - 1, VID_MEM, CH);
    if (r < (int)map_len) { ksprintf(err, "%s %d", T("Can not download the video:"), r); return 0; }
    S->fsize = http_total ? http_total : S->seg_off[S->nseg - 1] + S->seg_len[S->nseg - 1];
    if (mp4_parse(m, VID_MEM, map_len, mem, memsize) < 0) { ksprintf(err, "MP4: %s", m->err); return 0; }
    return 1;
}
static int load_hls(const char *url)
{
    stop_all();
    if (!himem_ok()) { mem_warn(0, 0); return 0; }
    if (web_bg_busy()) { ksprintf(err, "%s", T("Wait: a download is running.")); return 0; }
    if (!net_up() && !net_init()) { ksprintf(err, "%s", T("No network.")); return 0; }
    src_init(0);
    U = &SRC[0];
    ksprintf(pl_url, "%s", url);
    int r = get_text(pl_url);
    if (r <= 0) { ksprintf(err, "%s %d", T("Can not download the video:"), r); return 0; }
    const char *t = (const char *)STAGE;
    static char audio_url[400];
    audio_url[0] = 0;
    if (find_str(t, "#EXT-X-STREAM-INF")) {             /* главный плейлист: выбрать разрешение, найти отдельный звук */
        static char best[400], uri[400];
        int bh = -1, bad = 1 << 30;
        best[0] = 0;
        for (const char *p = t; *p; p = line_next(p)) {
            if (starts(p, "#EXT-X-MEDIA:") && find_str(p, "TYPE=AUDIO") < line_next(p) && find_str(p, "TYPE=AUDIO")) {
                const char *u = find_str(p, "URI=\"");
                if (u && u < line_next(p) && !audio_url[0]) { u += 5; int k = 0; while (*u && *u != '"' && k < 399) uri[k++] = *u++; uri[k] = 0; resolve(pl_url, uri, audio_url); }
                continue;
            }
            if (!starts(p, "#EXT-X-STREAM-INF")) continue;
            const char *rs = find_str(p, "RESOLUTION="), *e = line_next(p);
            int h = 0;
            if (rs && rs < e) { rs += 11; num(&rs); if (*rs == 'x') { rs++; h = num(&rs); } }
            int k = 0;
            while (*e && *e != '\n' && *e != '\r' && k < 399) uri[k++] = *e++;
            uri[k] = 0;
            int top = 480;                              /* 720p — тяжело; лучше 480, если есть */
            int score = h == 0 ? 1 << 29 : h <= top ? top - h : h <= 720 ? 500 + h : 2000 + h;   /* 0x0 — только звук: не брать */
            if (k && (bh < 0 || score < bad)) { bad = score; bh = h; resolve(pl_url, uri, best); }
        }
        if (!best[0]) { ksprintf(err, "%s", T("MP4: no video frames.")); return 0; }
        ksprintf(pl_url, "%s", best);
        r = get_text(pl_url);
        if (r <= 0) { ksprintf(err, "%s %d", T("Can not download the video:"), r); return 0; }
        t = (const char *)STAGE;
    }
    static char file[400];
    u32 map_off, map_len;
    u32 tot = media_playlist(&SRC[0], pl_url, t, file, &map_off, &map_len);
    if (!tot) { ksprintf(err, "%s", T("This video format is not supported yet.")); return 0; }
    if (!open_source(&SRC[0], file, map_off, map_len, &mp4, MP4_TAB, MP4_TAB_SIZE)) return 0;
    if (mp4.v.kind != 'v') { ksprintf(err, "%s", T("MP4: no video frames.")); return 0; }
    if (!mp4.a.kind && audio_url[0]) {                 /* в видеофайле звука нет — он отдельно */
        static char afile[400];
        u32 aoff, alen;
        src_init(1);
        int ar = get_text_into(&SRC[1], audio_url);
        if (ar > 0 && media_playlist(&SRC[1], audio_url, (const char *)STAGE, afile, &aoff, &alen) &&
            open_source(&SRC[1], afile, aoff, alen, &mp4a, MP4_TAB, MP4_TAB_SIZE) && mp4a.a.kind == 'a') split = 1;
        else { src_init(0); SRC[1].nseg = 0; err[0] = 0; }   /* звук не открылся — видео без звука */
    }
    net_mode = 1; net_err = 0; hls = 1;
    mp4.v.cap = mp4.a.cap = 0; mp4a.a.cap = 0;         /* первый фрагмент: узнать длительность кадра */
    if (parse_seg(&SRC[0], 0) < 0 || !mp4.v.frag_dur || !mp4.v.timescale) { ksprintf(err, "%s", T("This video format is not supported yet.")); return 0; }
    SRC[0].seg_done[0] = 0;
    us_per = (int)((u32)mp4.v.frag_dur * 1000000u / mp4.v.timescale);
    if (us_per < 5000 || us_per > 1000000) { ksprintf(err, "%s", T("This video format is not supported yet.")); return 0; }
    int vcap = (int)(tot / 1000 * mp4.v.timescale / mp4.v.frag_dur + (tot % 1000) * mp4.v.timescale / 1000 / mp4.v.frag_dur) + 64;
    int acap = AT->kind ? (int)(tot / 1000 * AT->timescale / 1024 + (tot % 1000) * AT->timescale / 1024000) + 64 : 0;
    if ((vcap + acap) * 9 + 64 > MP4_TAB_SIZE) { mem_warn(2, (int)(tot / 1000)); return 0; }
    if (split) {                                      /* таблицы: видео, за ним звук */
        int vbytes = (vcap * 9 + 64 + 15) & ~15;
        if (mp4_frag_tables(&mp4, vcap, 0, MP4_TAB, vbytes) < 0 || mp4_frag_tables(&mp4a, 0, acap, MP4_TAB + vbytes, MP4_TAB_SIZE - vbytes) < 0) { mem_warn(2, (int)(tot / 1000)); return 0; }
    } else if (mp4_frag_tables(&mp4, vcap, acap, MP4_TAB, MP4_TAB_SIZE) < 0) { mem_warn(2, (int)(tot / 1000)); return 0; }
    vn = (int)((u32)tot * 100u / (u32)(us_per / 10));
    if (vn > vcap) vn = vcap;
    if (parse_seg(&SRC[0], 0) < 0) { ksprintf(err, "%s", T("This video format is not supported yet.")); return 0; }
    need_v = SRC[0].seg_off[0];
    need_a = split ? SRC[1].seg_off[0] : 0;
    drawn = timer_ticks();
    net_on = 1;
    task_create("vidnet", net_task);
    return start_play(SRC[0].fsize);
}

void video_give_back(void)                          /* браузер забирает память: видео останавливается */
{
    if (!big) { web_mem_lend(0); return; }
    stop_all();
    ksprintf(err, "%s", T("The video was stopped: the browser needs its memory."));
}

void video_open(const char *path)
{
    int l = strlen(path);
    if (l >= FS_PATH_MAX) return;
    u32 fz;
    if (!memcmp(path, "/mac/", 5) || (l > 5 && !memcmp(path + l - 5, ".m3u8", 5)) ||
        (fs_stat(path, &fz) == 1 && fz > VID_MAX)) { video_open_url(path); return; }   /* общая папка Mac и (4.4) большие файлы: кусками, сколько угодно большой */
    memcpy(name, path, l + 1);
    ncue = 0;
    load(path);
    resume(path);
    desk_open(APP_VIDEO);
    desk_redraw();
    show_warn();
}
static void toggle_pause(void);
static void open_url2(const char *url, int window);
void video_open_url(const char *url) { open_url2(url, 1); }
static void mse_check(void);
static const char *find_str(const char *h, const char *n);
void video_open_inline(const char *url, const char *key)
{
    if (mse && find_str(url, "blob:")) {             /* (4.4) MSE: кусочки уже приходят от страницы */
        ksprintf(inl_key, "%s", (int)strlen(key) < 199 ? key : "");
        in_page = 1; mse_want = 1;
        if (!loaded) { ksprintf(err, "%s", T("Loading...")); mse_check(); }
        else if (paused) toggle_pause();
        return;
    }
    stop_all();
    page_req = 1;
    ksprintf(inl_key, "%s", (int)strlen(key) < 199 ? key : "");
    open_url2(url, 0);                                /* большое (720p) — само уйдёт в окно Видео (page_req = 0) */
    in_page = page_req; page_req = 0;
    if (!in_page) inl_key[0] = 0;
    if (loaded && paused) toggle_pause();
}
int video_inline_is(const char *key) { return (in_page || page_req) && inl_key[0] && !strcmp(key, inl_key) ? (loaded ? 2 : 1) : 0; }   /* 2 — играет, 1 — не загрузилось (текст ошибки) */
void video_inline_stop(void) { if (in_page || inl_key[0]) { if (in_page) stop_all(); in_page = 0; inl_key[0] = 0; } }
int video_inline_mse_on(void) { return mse && in_page && inl_key[0] && !memcmp(inl_key, "blob:", 5); }   /* (4.4) видео страницы из MediaSource */
int video_inline_on(void) { return in_page && loaded && (!paused || buffering) && web_vid_visible(); }
static void open_url2(const char *url, int window)
{
    static char u0[400];
    ksprintf(u0, "%s", url); url = u0;                 /* адрес может лежать в чужом буфере */
    const char *b = url;
    for (const char *p = url; *p; p++) if (*p == '/') b = p + 1;   /* в заголовке — имя файла */
    ksprintf(name, "%s", strlen(b) < FS_PATH_MAX - 1 ? b : "video");
    if (window) desk_open(APP_VIDEO);
    err[0] = 0;
    ksprintf(err, "%s", T("Loading..."));
    desk_redraw();
    desk_flush();
    int l = 0;
    while (url[l] && url[l] != '?') l++;
    int ok = l > 5 && !memcmp(url + l - 5, ".m3u8", 5) ? load_hls(url) : load_url(url);
    ncue = 0;
    if (ok && subs_pending[0]) load_subs(subs_pending);   /* подписи (PeerTube) */
    subs_pending[0] = 0;
    if (ok) resume(url);
    desk_redraw();
    show_warn();
}
int video_animating(void) { return loaded && (!paused || buffering); }

/* ---------- (4.4) MSE: что прислала страница ---------- */
static int mse_init(int k, const u8 *b, u32 len)          /* init-сегмент (ftyp + moov) кольца k */
{
    if (mse_ok[k]) return 0;                              /* повтор (смена качества) — оставляем первый */
    struct mp4 *m = k ? &mp4a : &mp4;
    if (mp4_parse(m, b, len, MSE_SCR, 0x20000) < 0) return -1;
    if (k == 0) {
        if (m->v.kind != 'v' || memcmp(m->v.codec, "avc1", 4)) return -1;
        if (mp4_frag_tables(m, MSE_VCAP, m->a.kind ? MSE_ACAP : 0, MP4_TAB, MP4_TAB_SIZE) < 0) return -1;
    } else {
        if (m->a.kind != 'a') return -1;
        m->v.kind = 0;
        if (mp4_frag_tables(m, 0, MSE_ACAP, MP4_TAB + 0x80000, MP4_TAB_SIZE - 0x80000) < 0) return -1;
        split = 1;
        if (loaded && AT->cfg_len && aac_init(&aac_st, AT->cfg, AT->cfg_len) == 0 && !paused) sound_at(now_ms());   /* звук пришёл, когда уже играет */
    }
    mse_ok[k] = 1;
    return 0;
}
static void mse_check(void)
{
    if (!mse || !mse_ok[0] || !mp4.v.frag_dur || !mp4.v.timescale) return;
    if (!us_per) {
        us_per = (int)((u32)mp4.v.frag_dur * 1000000u / mp4.v.timescale);
        if (us_per < 5000 || us_per > 1000000) us_per = 33333;
    }
    int dv = mse_dur ? (int)((u32)(mse_dur / 10) * 10000u / (u32)us_per) : 0;
    vn = mse_eos || dv < mse_top[0] ? mse_top[0] : dv;
    if (vn > mp4.v.cap) vn = mp4.v.cap;
    if (mse_want && !loaded && mse_top[0] > 0) {
        page_req = in_page;
        if (start_play(0)) { err[0] = 0; ksprintf(name, "%s", "MediaSource"); klog("video: the page video starts"); }
        if (in_page && !page_req) inl_key[0] = 0;          /* большое — ушло в окно Видео */
        in_page = page_req; page_req = 0;
        desk_redraw();
    }
}
/* кусочек от SourceBuffer k: 0 — принят, -1 — не MP4 / не H.264, -2 — кольцо полно (QuotaExceededError) */
int video_mse_append(int k, const u8 *d, u32 n)
{
    if (!mse || k < 0 || k > 1) return -1;
    if (!n) return 0;
    if (mse_eos) { mse_eos = 0; if (mse_ok[0]) mp4.v.n = mp4.v.cap; if (AT->kind) AT->n = AT->cap; }   /* после endOfStream прислали ещё */
    u32 low = loaded ? mse_scan[k] : 0;                    /* ещё не играет — начало не затирать */
    if (loaded && !snd_on && AT->kind && AT->timescale) {   /* звук не играет (нет звуковой карты): он "прослушан" по часам */
        int f = (int)((u32)(now_ms() / 10) * (AT->timescale / 100) / 1024);
        if (f >= AT->cap) f = AT->cap - 1;
        while (f > 0 && !AT->size[f]) f--;
        if (AT->size[f]) need_a = AT->off[f];
    }
    if (loaded) {                                         /* что ещё нужно декодеру — не затирать */
        u32 nd = k ? need_a : need_v;
        if (!k && !split && AT->kind && need_a < nd) nd = need_a;
        u32 back = k ? 0x10000 : 0x80000;                 /* (4.6) и немного назад — для стрелки влево */
        nd = nd > back ? nd - back : 0;
        if (nd < low) low = nd;
    }
    if (mse_len[k] + n - low > mse_cap[k]) return -2;
    u32 r = mse_len[k] % mse_cap[k], a = mse_cap[k] - r;
    if (a >= n) memcpy(mse_base[k] + r, d, n);
    else { memcpy(mse_base[k] + r, d, a); memcpy(mse_base[k], d + a, n - a); }
    mse_len[k] += n;
    while (mse_scan[k] + 8 <= mse_len[k]) {               /* целые коробки верхнего уровня */
        u8 h[16];
        mse_copy(k, mse_scan[k], 8, h);
        u32 sz = be32v(h);
        if (sz == 1) {
            if (mse_scan[k] + 16 > mse_len[k]) break;
            mse_copy(k, mse_scan[k], 16, h);
            if (be32v(h + 8)) return -1;
            sz = be32v(h + 12);
        }
        if (sz < 8) return -1;
        if (mse_scan[k] + sz > mse_len[k]) break;          /* коробка пришла не вся */
        int moov = !memcmp(h + 4, "moov", 4), moof = !memcmp(h + 4, "moof", 4);
        if (moov || moof) {
            if (sz > CH) return -1;
            mse_copy(k, mse_scan[k], sz, STAGE);
            if (moov && mse_init(k, STAGE, sz) < 0) return -1;
            if (moof) {
                struct mp4 *m = k ? &mp4a : &mp4;
                if (!mse_ok[k] || mp4_parse_moof(m, STAGE, sz, mse_scan[k]) < 0) return -1;
                if (!k && (int)mp4.v.frag_first > mse_top[0]) mse_top[0] = mp4.v.frag_first;
                if ((k || !split) && (int)AT->frag_first > mse_top[1]) mse_top[1] = AT->frag_first;
            }
        }
        mse_scan[k] += sz;
    }
    mse_check();
    return 0;
}
static int seek_req = -1, rem_from, user_to = -1;
static int mse_ms(int a, int i) { return a ? (int)a_ms(i) : (int)((u32)i * (u32)(us_per / 10) / 100); }
/* окно и страница: op — что сделать или узнать */
int video_js(int op, int arg)
{
    switch (op) {
    case 0: { int t = loaded ? total_ms() : 0, nm = loaded ? now_ms() : 0;
              return (loaded ? 1 : 0) | (paused ? 2 : 0) | (buffering ? 4 : 0) | (loaded && paused && nm >= t && (!mse || mse_eos) ? 8 : 0) | (mse ? 16 : 0) | (mse_want ? 32 : 0); }
    case 1: return loaded ? now_ms() : 0;
    case 2: return loaded ? total_ms() : mse_dur;
    case 3: if (loaded && paused) toggle_pause(); return 0;
    case 4: if (loaded && !paused) toggle_pause(); return 0;
    case 5:
        if (loaded && buffering && user_to >= 0 && (arg > user_to + 3000 || arg < user_to - 3000)) {   /* плеер страницы вернулся сам: сервер этого места не дал */
            ksprintf(notice, "%s", T("The site did not send this part of the video")); notice_until = timer_ticks() + 5 * TIMER_HZ; user_to = -1;
        }
        if (loaded) seek(arg);
        return 0;
    case 15: { int r = seek_req; seek_req = -1; return r; }   /* (4.6) перемотали в окне видео: сказать плееру страницы (-1 — нет) */
    case 16: rem_from = arg; return 0;                    /* SourceBuffer.remove(начало, конец), мс: сначала начало */
    case 17: case 18: {
        int a = op == 18;
        struct mp4_track *T2 = a ? AT : &mp4.v;
        if (!mse || !mse_ok[a && split]) return 0;
        for (int i = 0; i < mse_top[a] && i < T2->cap; i++) { int m = mse_ms(a, i); if (m >= arg) break; if (m >= rem_from) T2->size[i] = 0; }
        return 0;
    }
    case 6: return fw ? fw : mp4.v.width;
    case 7: return fh ? fh : mp4.v.height;
    case 10:                                              /* MediaSource открыли (video.src = blob:) */
        stop_all();
        if (!himem_ok()) return 0;
        mse = 1; hls = 1; net_mode = 0; us_per = 0; seek_req = -1;
        memset(&mp4, 0, sizeof(mp4)); memset(&mp4a, 0, sizeof(mp4a));
        mse_ok[0] = mse_ok[1] = 0; mse_top[0] = mse_top[1] = 0;
        mse_len[0] = mse_len[1] = mse_scan[0] = mse_scan[1] = 0;
        src_init(0);
        return 1;
    case 11:                                              /* endOfStream: дальше кадров не будет — декодер дожимает свои */
        if (mse) { mse_eos = 1; if (mse_ok[0]) mp4.v.n = mse_top[0]; if (AT->kind) AT->n = mse_top[1]; mse_check(); }
        return 0;
    case 12: if (mse) { mse_dur = arg > 0 ? arg : 0; mse_check(); } return 0;
    case 13: case 14: {                                    /* что лежит в SourceBuffer (arg & 1): конец / начало куска номер arg >> 1, мс; -1 — нет */
        int a = arg & 1, no = arg >> 1, beg = -1, last = -1;
        if (!mse || !us_per || !mse_ok[a && split]) return -1;
        for (int i = 0; i < mse_top[a]; i++) {            /* (4.6) дыры до 15 кадров — не дыры */
            if (!mse_have(a, i)) continue;
            if (last < 0 || i - last > 15) { if (last >= 0 && no-- == 0) break; beg = i; }
            last = i;
        }
        if (last < 0 || no > 0) return -1;
        return mse_ms(a, op == 13 ? last + 1 : beg);
    }
    }
    return 0;
}
void video_closed(void) { stop_all(); }               /* окно закрыли: запомнить место, остановить звук и сеть */

/* ---------- окно ---------- */
#define BAR 24
static void tm(char *s, int ms) { int sec = ms / 1000; ksprintf(s, "%d:%d%d", sec / 60, sec % 60 / 10, sec % 10); }
void video_draw(int x, int y, int w, int h)
{
    win_w = w; win_h = h;
    gfx_rect(x, y, w, h - BAR, BLACK);
    if (!loaded) {
        gfx_text(x + 10, y + 12, err[0] ? err : T("Open an MP4 video in Files."), err[0] ? LIGHTRED : WHITE);
        gfx_rect(x, y + h - BAR, w, BAR, DARKGRAY);
        return;
    }
    drawn = timer_ticks();
    if (net_mode && !net_running && net_on) task_create("vidnet", net_task);   /* окно долго не рисовали — загрузка уснула */
    int ms = now_ms();
    int f = (int)((u32)(ms / 10) * 10000 / (u32)us_per);
    if (f >= vn) f = vn - 1;
    if (f != vcur && go_to(f) < 0 && vcur < f && !buffering) { buffering = 1; buf_at = ms; }   /* сеть не успела — ждём */
    if (buffering) {
        int bf = (int)((u32)(buf_at / 10) * 10000 / (u32)us_per);
        if (bf >= vn) bf = vn - 1;
        int af = mse && AT->n && AT->timescale && aac_st.ok ? (int)((u32)(buf_at / 10) * (AT->timescale / 100) / 1024) : -1;   /* (4.6) и звук этого места тоже пришёл */
        static u32 aw;                                    /* видео есть, звука нет: ждём его не больше 1,5 с */
        if (vcur < bf) aw = timer_ticks();
        if (vcur >= bf && (af < 0 || af >= AT->n || known(1, af) || timer_ticks() - aw > 150)) { buffering = 0; t0 = timer_ticks() - (u32)buf_at / (1000 / TIMER_HZ); if (!paused) sound_at(buf_at); }
    }
    /* картинка: вписать с сохранением пропорций */
    int aw = w, ah = h - BAR, dw = aw, dh = aw * fh / fw;
    if (dh > ah) { dh = ah; dw = ah * fw / fh; }
    gfx_blit16(VPIX, fw, fh, x + (aw - dw) / 2, y + (ah - dh) / 2, dw, dh);
    draw_subs(x, y, w, h - BAR, ms);
    if (notice[0] && timer_ticks() < notice_until) {
        int l = gfx_tw(notice);
        gfx_rrect(x + 8, y + 8, l + 12, 16, 4, rgb_color(20, 20, 30));
        gfx_text(x + 14, y + 12, notice, WHITE);
    }
    static u32 bs;                                      /* (4.6) с какого времени ждём */
    if (!buffering) bs = timer_ticks();
    if (buffering) {                                    /* сеть не успевает */
        const char *t = net_err ? T("Network error, trying again...") : mse && timer_ticks() - bs > 10 * TIMER_HZ ? T("The site did not send this part of the video") : T("Loading...");
        int l = gfx_tw(t);
        gfx_rrect(x + (w - l) / 2 - 8, y + (h - BAR) / 2 - 10, l + 16, 20, 4, rgb_color(20, 20, 30));
        gfx_text(x + (w - l) / 2, y + (h - BAR) / 2 - 4, t, WHITE);
    }
    /* полоса управления */
    int by = y + h - BAR;
    gfx_rect(x, by, w, BAR, rgb_color(30, 30, 40));
    gfx_rrect(x + 4, by + 4, 26, 16, 3, rgb_color(60, 110, 230));
    if (paused) { for (int i = 0; i < 6; i++) gfx_rect(x + 14 + i, by + 7 + i / 2, 1, 10 - (i / 2) * 2, WHITE); }   /* треугольник "пуск" */
    else { gfx_rect(x + 12, by + 7, 3, 10, WHITE); gfx_rect(x + 19, by + 7, 3, 10, WHITE); }
    char s[40], a[16], b[16];
    tm(a, ms); tm(b, total_ms());
    ksprintf(s, "%s / %s", a, b);
    int tw = gfx_tw(s);
    int sx = x + 38, sw = w - 38 - tw - 88;
    if (sw > 20) {
        gfx_rrect(sx, by + 10, sw, 4, 2, rgb_color(80, 80, 90));
        int done = total_ms() ? (int)((u32)sw * (u32)(ms / 10) / (u32)(total_ms() / 10 ? total_ms() / 10 : 1)) : 0;
        if (done > sw) done = sw;
        gfx_rrect(sx, by + 10, done, 4, 2, rgb_color(240, 60, 60));
        gfx_disc(sx + done, by + 12, 4, WHITE);
    }
    gfx_text(x + w - tw - 70, by + 8, s, WHITE);
    gfx_rrect(x + w - 60, by + 4, 26, 16, 3, rgb_color(70, 70, 80));          /* картинка в картинке: рамка и в углу окошко */
    gfx_frame(x + w - 55, by + 7, 16, 10, WHITE); gfx_rect(x + w - 47, by + 11, 7, 5, WHITE);
    gfx_rrect(x + w - 30, by + 4, 26, 16, 3, rgb_color(70, 70, 80));          /* во весь экран: рамка из уголков */
    gfx_rect(x + w - 25, by + 7, 5, 1, WHITE); gfx_rect(x + w - 25, by + 7, 1, 4, WHITE);
    gfx_rect(x + w - 14, by + 7, 5, 1, WHITE); gfx_rect(x + w - 10, by + 7, 1, 4, WHITE);
    gfx_rect(x + w - 25, by + 16, 5, 1, WHITE); gfx_rect(x + w - 25, by + 13, 1, 4, WHITE);
    gfx_rect(x + w - 14, by + 16, 5, 1, WHITE); gfx_rect(x + w - 10, by + 13, 1, 4, WHITE);
}
static void useek(int ms) { seek(ms); if (mse) seek_req = user_to = now_ms(); }   /* (4.6) перемотал человек: плеер страницы должен докачать */
void video_click(int x, int y)
{
    if (!loaded) return;
    if (y < win_h - BAR) { toggle_pause(); return; }       /* щелчок по картинке — пауза */
    if (x < 34) { toggle_pause(); return; }
    if (x > win_w - 34) {                                     /* во весь экран; со страницы — в окно Видео */
        if (in_page) { in_page = 0; inl_key[0] = 0; desk_open(APP_VIDEO); }
        desk_maximize_top(); desk_redraw(); return;
    }
    if (x > win_w - 64 && x <= win_w - 34) { desk_pip(1); in_page = 0; inl_key[0] = 0; return; }   /* картинка в картинке */
    char s[40], a[16], b[16];
    tm(a, now_ms()); tm(b, total_ms());
    ksprintf(s, "%s / %s", a, b);
    int sx = 38, sw = win_w - 38 - gfx_tw(s) - 88;
    if (sw > 20 && x >= sx - 4 && x <= sx + sw + 4) {
        int px = x - sx; if (px < 0) px = 0; if (px > sw) px = sw;
        useek((int)((u32)(total_ms() / 10) * (u32)px / (u32)sw) * 10);
    }
}
int video_key(int k)
{
    if (!loaded) return 0;
    if (k == ' ') { toggle_pause(); return 1; }
    if (k == KEY_LEFT) { useek(now_ms() - 5000); return 1; }
    if (k == KEY_RIGHT) { useek(now_ms() + 5000); return 1; }
    if (k == KEY_HOME) { useek(0); notice_until = 0; return 1; }
    if (k == KEY_PGUP) { useek(now_ms() - 60000); return 1; }     /* (4.4) минута назад / вперёд */
    if (k == KEY_PGDN) { useek(now_ms() + 60000); return 1; }
    if (k >= '0' && k <= '9') { useek(total_ms() / 10 * (k - '0')); return 1; }   /* 0..9 — к 0%..90% */
    if (k == 'f' || k == 'F') { desk_maximize_top(); desk_redraw(); return 1; }
    if (k == 'c' || k == 'C') { subs_on = !subs_on; desk_redraw(); return 1; }   /* подписи вкл/выкл */
    if ((k == 'p' || k == 'P') && loaded) { desk_pip(1); in_page = 0; inl_key[0] = 0; return 1; }   /* картинка в картинке (со страницы — тоже) */
    return 0;
}
