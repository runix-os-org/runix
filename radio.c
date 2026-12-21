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
#define R_PCM_MAX 0x7F000

static const struct { const char *name, *host, *path; } st[] = {
    { "Radio Paradise (rock, pop)", "stream.radioparadise.com", "/mp3-128" },
    { "FIP (France: jazz, world)",  "icecast.radiofrance.fr",   "/fip-midfi.mp3" },
    { "France Culture (talk)",      "icecast.radiofrance.fr",   "/franceculture-midfi.mp3" },
};
#define NST ((int)(sizeof(st) / sizeof(st[0])))

static volatile int on, cur_st, ready[2], len[2], rate[2];
static int dl_task = -1, feed_task = -1;
static char status[64];

static void radio_dl(void)
{
    u32 ip = dns_lookup(st[cur_st].host);
    if (!ip) { ksprintf(status, "radio: can not find %s", st[cur_st].host); on = 0; task_exit(); }
    for (int k = 0; on; k ^= 1) {
        while (on && ready[k]) sleep_ms(50);          /* ждём, пока этот буфер доиграют */
        if (!on) break;
        int n = http_fetch_p(ip, 80, st[cur_st].host, st[cur_st].path, R_MP3, R_MP3_MAX, HTTP_TRUNC | HTTP_BIG, 0);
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
    int k = 0, pos = 0;
    u32 frac = 0;
    while (on) {
        int space = hda_stream_space();
        if (space < 512) { sleep_ms(10); continue; }
        int n = 0;
        while (n < 512) {
            short v = 0;
            if (ready[k]) {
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
    on = 0;
    sleep_ms(100);
}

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
    cur_st = n - 1;
    ready[0] = ready[1] = 0;
    on = 1;
    ksprintf(status, "radio: connecting...");
    dl_task = task_create("radio", radio_dl);
    feed_task = task_create("radiofeed", radio_feed);
    kprintf("Playing: %s (in the background; radio stop - stop).\n", st[cur_st].name);
}
