/* ============================================================
   radio.c — интернет-радио (MP3) через Intel HD Audio (модуль).

   Радио — бесконечный поток MP3. Берём его кусками по ~10 секунд:
   задача "radio" скачивает кусок (начало ответа сервера, HTTP_TRUNC),
   распаковывает MP3 (mp3.c) и кладёт в один из двух буферов, а задача
   "radiofeed" отдаёт готовый буфер звуковой карте (16 бит стерео
   48 кГц) и берёт следующий. Пока один кусок играет, качается другой.
   Между кусками бывают короткие щелчки — каждый кусок — новое
   соединение с сервером.

   Команды: radio — станции, radio 1 — включить, radio stop.
   Память — в 52 МБ (runix.h KBUF): сжатый кусок и два звуковых.
   ============================================================ */
#include "runix.h"

int mp3_to_pcm8(const u8 *in, int n, u8 *out, int max, int *rate, void (*progress)(int pct));

#define R_MP3  ((u8 *)(KBUF + 0x2A0000))       /* сжатый кусок, до 160 КБ (+4 КБ запаса) */
#define R_MP3_MAX 0x28000
#define R_PCM(k) ((u8 *)(KBUF + 0x2D0000 + (k) * 0x80000))   /* два буфера по 512 КБ: 8 бит моно */
#define R_PCM_MAX 0x70000                       /* хвосты по 64 КБ: первый занят списком подкастов (extras.c) */

static const struct { const char *name, *host, *path; } st[] = {
    { "Radio Paradise (rock, pop)", "stream.radioparadise.com", "/mp3-128" },
    { "FIP (France: jazz, world)",  "icecast.radiofrance.fr",   "/fip-midfi.mp3" },
    { "France Culture (talk)",      "icecast.radiofrance.fr",   "/franceculture-midfi.mp3" },
};
#define NST ((int)(sizeof(st) / sizeof(st[0])))

static volatile int on, cur_st, ready[2], len[2], rate[2];
static int dl_task = -1, feed_task = -1;
static char status[64];
static volatile int gen;                       /* номер запуска: задача прошлого запуска, вернувшись из сети, уходит */
static volatile int pod, paused, p_eof;        /* подкаст: файл по частям; пауза; файл кончился */
static volatile u32 at[2], now_sec;            /* с какой секунды каждый буфер; где играет */

static void radio_dl(void)
{
    int g = gen;
    u32 ip = dns_lookup(st[cur_st].host);
    if (!ip) { ksprintf(status, "radio: can not find %s", st[cur_st].host); on = 0; task_exit(); }
    for (int k = 0; on && g == gen; k ^= 1) {
        while (on && g == gen && ready[k]) sleep_ms(50);   /* ждём, пока этот буфер доиграют */
        if (!on || g != gen) break;
        int n = http_fetch_p(ip, 80, st[cur_st].host, st[cur_st].path, R_MP3, R_MP3_MAX, HTTP_TRUNC | HTTP_BIG, 0);
        if (g != gen) break;
        if (n <= 0) { ksprintf(status, "radio: no answer from the station"); sleep_ms(2000); continue; }
        int r = 0, m = mp3_to_pcm8(R_MP3, n, R_PCM(k), R_PCM_MAX, &r, 0);
        if (m <= 0 || r <= 0) { ksprintf(status, "radio: can not decode"); continue; }
        len[k] = m; rate[k] = r; ready[k] = 1;
        ksprintf(status, "radio: %s", st[cur_st].name);
    }
    task_exit();
}

static void radio_feed(void)
{
    static short tmp[512 * 2];
    hda_stream_start();
    int k = 0, pos = 0, g = gen;
    u32 frac = 0;
    while (on && g == gen) {
        if (pod && p_eof && !ready[0] && !ready[1]) { on = 0; break; }   /* выпуск кончился */
        if (pod && ready[k]) now_sec = at[k] + pos / rate[k];
        int space = hda_stream_space();
        if (space < 512) { sleep_ms(10); continue; }
        int n = 0;
        while (n < 512) {
            short v = 0;
            if (ready[k] && !paused) {
                v = (short)((R_PCM(k)[pos] - 128) << 8);
                frac += rate[k];
                while (frac >= 48000) { frac -= 48000; pos++; }
                if (pos >= len[k]) { ready[k] = 0; pos = 0; k ^= 1; }   /* кусок кончился — следующий */
            }
            tmp[n * 2] = v; tmp[n * 2 + 1] = v;
            n++;
        }
        hda_stream_write(tmp, n);
    }
    hda_stop();
    task_exit();
}

void radio_stop(void)
{
    on = 0; gen++;
    sleep_ms(100);
}

/* ---------- подкаст: тот же звук, но файл с известным концом, частями (Range) ---------- */
static char pu[400], p_host[64], p_path[400], p_range[48], p_loc[400];
static int p_port, p_tls;
static u32 p_ip, p_off, p_base, p_total, p_bps;   /* следующий байт; где начался звук; размер файла; байт в секунду */
static int p_split(const char *u)
{
    int h = 0;
    p_tls = !memcmp(u, "https://", 8);
    if (!p_tls && memcmp(u, "http://", 7)) return 0;
    u += 7 + p_tls;
    while (*u && *u != '/' && *u != ':' && *u != '?' && h < 63) p_host[h++] = *u++;
    p_host[h] = 0;
    p_port = p_tls ? 443 : 80;
    if (*u == ':') { p_port = 0; u++; while (*u >= '0' && *u <= '9') p_port = p_port * 10 + *u++ - '0'; }
    if (strlen(u) > 390) return 0;
    ksprintf(p_path, "%s%s", *u == '/' ? "" : "/", u);
    p_ip = dns_lookup(p_host);
    return p_ip != 0;
}
static int p_get(u32 a, int n)                    /* n байт с места a -> R_MP3; переадресации — за ними */
{
    ksprintf(p_range, "bytes=%u-%u", a, a + n - 1);
    for (int hop = 0; hop < 8; hop++) {
        p_loc[0] = 0; http_loc_full = p_loc; http_loc_max = sizeof(p_loc);
        int r = http_fetch_range(p_ip, p_port, p_host, p_path, p_range, R_MP3, R_MP3_MAX, HTTP_BIG | HTTP_TRUNC | (p_tls ? HTTP_TLS : 0));
        http_loc_full = 0;
        if (r > -400 && r <= -300 && p_loc[0]) {
            if (p_loc[0] == '/') ksprintf(p_path, "%s", p_loc);
            else if (!p_split(p_loc)) return -1;
            continue;
        }
        return r;
    }
    return -1;
}
/* заголовок кадра MP3: длина кадра или 0 */
static int p_frame(const u8 *p, int *smp, int *hz, int *bps)
{
    static const u8 b1[16] = { 0, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40, 0 }, b2[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 18, 20, 0 };   /* по 8 кбит/с */
    static const u16 fr[3] = { 44100, 48000, 32000 };
    int v = p[1] >> 3 & 3, k = p[2] >> 4, f = p[2] >> 2 & 3;
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0 || v == 1 || (p[1] >> 1 & 3) != 1 || !k || k == 15 || f == 3) return 0;
    *hz = fr[f] >> (v == 3 ? 0 : v == 2 ? 1 : 2);
    *bps = (v == 3 ? b1[k] : b2[k]) * 1000;
    *smp = v == 3 ? 1152 : 576;
    return *smp * *bps / *hz + (p[2] >> 1 & 1);
}
static void pod_dl(void)
{
    int g = gen, bad = 0;
    for (int k = 0; on && g == gen; ) {
        if (ready[k]) { sleep_ms(50); continue; }
        if (p_total && p_off >= p_total) { p_eof = 1; break; }
        int want = p_bps ? (int)p_bps * 9 + 4000 : 0x10000;
        int n = p_get(p_off, want > R_MP3_MAX ? R_MP3_MAX : want);
        if (g != gen || !on) break;
        if (n <= 0 || !http_total) {
            if (++bad < 4) { sleep_ms(1500); continue; }
            ksprintf(status, "%s", n > 0 ? "This site does not give a file in parts" : "The sound does not load");
            p_eof = 1; break;
        }
        bad = 0; p_total = http_total;
        const u8 *d = R_MP3;
        if (!p_off && n > 10 && !memcmp(d, "ID3", 3)) {      /* впереди обложка и подписи: перешагнуть, не скачивая */
            p_off = p_base = 10 + ((u32)(d[6] & 127) << 21 | (d[7] & 127) << 14 | (d[8] & 127) << 7 | (d[9] & 127));
            if (p_off < (u32)n) p_off = p_base;
            continue;
        }
        int s = 0, e, l, smp = 0, hz = 0, bps = 0, all = 0, l2;
        while (s + 4 < n && !((l = p_frame(d + s, &smp, &hz, &bps)) && (s + l + 4 > n || p_frame(d + s + l, &smp, &hz, &bps)))) s++;
        for (e = s; e + 4 < n && (l2 = p_frame(d + e, &smp, &hz, &bps)) && e + l2 <= n && all + smp <= R_PCM_MAX; e += l2) all += smp;
        if (e == s) { if (p_off + n >= p_total) { p_eof = 1; break; } p_off += n > 4 ? n - 4 : n; if (++bad > 3) { ksprintf(status, "This sound is not MP3"); p_eof = 1; break; } continue; }
        int r = 0, m = mp3_to_pcm8(d + s, e - s, R_PCM(k), R_PCM_MAX, &r, 0);
        if (g != gen) break;
        if (!p_bps) p_bps = (u32)(e - s) / ((u32)all * 10 / hz + 1) * 10;
        u32 t = p_bps && p_off > p_base ? (p_off - p_base) / p_bps : 0;
        p_off += e;
        if (m <= 0 || r <= 0) continue;
        len[k] = m; rate[k] = r; at[k] = t; ready[k] = 1;
        k ^= 1;
    }
    task_exit();
}
static void pod_start(u32 off, u32 base)
{
    radio_stop();
    ready[0] = ready[1] = 0; status[0] = 0; p_eof = 0; paused = 0;
    p_off = off; p_base = base;
    now_sec = p_bps && off > base ? (off - base) / p_bps : 0;
    pod = 1; on = 1;
    dl_task = task_create("podcast", pod_dl);
    feed_task = task_create("radiofeed", radio_feed);
    if (dl_task < 0 || feed_task < 0) { on = 0; gen++; }
}
int pod_play(const char *u, u32 from)
{
    status[0] = 0;
    if (!hda_present()) { ksprintf(status, "This needs the Intel HD Audio sound card"); return 0; }
    radio_stop();
    ksprintf(pu, "%s", u);
    if (!p_split(pu)) { ksprintf(status, "No answer. Is the internet on?"); return 0; }
    p_total = p_bps = 0;
    pod_start(from, 0);
    return on;
}
void pod_pause(void) { if (on && pod) paused = !paused; }
void pod_seek(int by)
{
    if (!on || !pod || !p_bps) return;
    int s = (int)now_sec + by;
    u32 to = p_base + (s > 0 ? (u32)s : 0) * p_bps;
    if (to + p_bps * 2 < p_total) pod_start(to < 1 ? 1 : to, p_base);
}
int pod_state(u32 *sec, u32 *all)
{
    *sec = now_sec; *all = p_bps && p_total > p_base ? (p_total - p_base) / p_bps : 0;
    return !on || !pod ? 0 : paused ? 3 : ready[0] || ready[1] ? 1 : 2;
}
const char *pod_error(void) { return on ? "" : status; }

void cmd_radio(char *a)
{
    while (*a == ' ') a++;
    if (!strcmp(a, "stop")) { radio_stop(); kprintf("Radio stopped.\n"); return; }
    int n = *a ? *a - '0' : 0;
    if (n < 1 || n > NST) {
        kprintf("Internet radio (MP3). Stations:\n");
        for (int i = 0; i < NST; i++) kprintf("  %d  %s\n", i + 1, st[i].name);
        kprintf("radio 1 - play,  radio stop - stop.  %s\n", status);
        return;
    }
    if (!hda_present()) { kprintf("radio: needs the Intel HD Audio sound card.\n"); return; }
    if (!net_up() && !net_init()) { kprintf("radio: no network.\n"); return; }
    if (on) radio_stop();
    cur_st = n - 1; pod = paused = 0;
    ready[0] = ready[1] = 0;
    on = 1;
    ksprintf(status, "radio: connecting...");
    dl_task = task_create("radio", radio_dl);
    feed_task = task_create("radiofeed", radio_feed);
    kprintf("Playing: %s (in the background; radio stop - stop).\n", st[cur_st].name);
}
