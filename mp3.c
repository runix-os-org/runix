/* ============================================================
   mp3.c — MP3 для Проигрывателя (в модуле /sys/ext.bin).
   Файл целиком распаковываем (mp3dec.inc) в обычный звук:
   8 бит, моно — так его играет wav.c (Sound Blaster 16 / AC'97).
   Песня длиннее ~5 минут — частоту вдвое меньше, чтобы влезла в память.
   ============================================================ */
#include "runix.h"
#include "mp3dec.inc"

static struct mp3_state mst;

/* MP3 in (n байт) -> out (8 бит моно, 128 — тишина). Сколько отсчётов (0 — не MP3); *rate — частота */
int mp3_to_pcm8(const u8 *in, int n, u8 *out, int max, int *rate, void (*progress)(int pct))
{
    mp3_init(&mst);
    int pos = mp3_skip_id3(in, n), got = 0, ch = 1, r = 0, half = -1, frames = 0, lastpct = -1;
    static short pcm[2304];
    while (pos + 4 < n) {
        int sz = mp3_frame(&mst, in + pos, n - pos, pcm, &ch, &r, 1);
        if (!sz) { pos++; continue; }                     /* не кадр — ищем следующий */
        if (half < 0) {                                   /* по первому кадру: сколько всего отсчётов будет */
            u32 est = (u32)(n / sz + 1) * 1152;
            half = est > (u32)max || r > 44100;            /* Sound Blaster играет до 44.1 кГц */
            *rate = half ? r / 2 : r;
        }
        frames++;
        for (int i = 0; i < 1152; i += half ? 2 : 1) {
            int v = half ? (pcm[i] + pcm[i + 1]) / 2 : pcm[i];
            if (got >= max) return got;
            v = (v + 128) >> 8;                           /* 16 бит -> 8 бит (с округлением) */
            out[got++] = (u8)(v > 127 ? 255 : v < -128 ? 0 : v + 128);
        }
        pos += sz;
        int pct = (int)((u32)pos / (n / 100 + 1));
        if (progress && pct != lastpct && pct % 10 == 0) { lastpct = pct; progress(pct); }
    }
    return frames ? got : 0;
}
