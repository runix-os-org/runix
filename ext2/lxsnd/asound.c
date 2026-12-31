/* ============================================================
   asound.c — libasound.so.2 для Chrome в Runix (4.6).
   Вместо большой библиотеки ALSA: одна звуковая карта "default",
   только вывод. Звук (48000 Гц, стерео, 16 бит) пишем в /dev/runix-snd
   (ext2/lxdaily.inc); чтение оттуда отвечает, сколько кадров ещё не сыграно.
   Собирает ext2/lxsnd/build.sh -> lxsnd.inc (готовый файл внутри ext2.bin).
   ============================================================ */
typedef unsigned int u32; typedef long s64; typedef unsigned long u64;
void *malloc(u64);
#define EXP __attribute__((visibility("default")))
static s64 sys(s64 n, s64 a, s64 b, s64 c) { s64 r; __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory"); return r; }

#define BUF 9600                                 /* 0.2 с: столько держим впереди */
#define PERIOD 480
struct pcm { int fd, fmt, ch, rate, run; u32 frac; };
static struct pcm P; static int busy;
static char *dup(const char *s) { int n = 0; while (s[n]) n++; char *p = malloc(n + 1); if (p) for (int i = 0; i <= n; i++) p[i] = s[i]; return p; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int bytes(int f) { return f == 2 ? 2 : f == 10 || f == 14 ? 4 : 0; }

EXP int snd_card_next(int *c) { *c = *c < 0 ? 0 : -1; return 0; }
static void *hints[2] = { (void *)"default", 0 };
EXP int snd_device_name_hint(int card, const char *iface, void ***h) { (void)card; if (!same(iface, "pcm")) return -2; *h = hints; return 0; }
EXP int snd_device_name_free_hint(void **h) { (void)h; return 0; }
EXP char *snd_device_name_get_hint(const void *h, const char *id) { (void)h; return same(id, "NAME") ? dup("default") : same(id, "DESC") ? dup("Runix sound card") : same(id, "IOID") ? dup("Output") : 0; }
EXP const char *snd_strerror(int e) { (void)e; return "sound error"; }

EXP int snd_pcm_open(struct pcm **p, const char *name, int stream, int mode)
{
    (void)name; (void)mode;
    if (stream) return -2;                       /* микрофона нет */
    if (__sync_lock_test_and_set(&busy, 1)) return -16;
    s64 fd = sys(2, (s64)"/dev/runix-snd", 1, 0); if (fd < 0) { busy = 0; return (int)fd; }
    P.fd = (int)fd; P.fmt = 2; P.ch = 2; P.rate = 48000; P.run = 0; P.frac = 0; *p = &P; return 0;
}
EXP int snd_pcm_close(struct pcm *p) { sys(3, p->fd, 0, 0); busy = 0; return 0; }
EXP int snd_pcm_set_params(struct pcm *p, int fmt, int acc, u32 ch, u32 rate, int soft, u32 lat)
{
    (void)soft; (void)lat;
    if (!bytes(fmt) || acc != 3 || !ch || ch > 8 || rate < 8000 || rate > 192000) return -22;
    p->fmt = fmt; p->ch = ch; p->rate = rate; p->frac = 0; return 0;
}
static s64 queued(struct pcm *p) { u32 q = 0; sys(0, p->fd, (s64)&q, 4); return (s64)q * p->rate / 48000; }
static s64 size(struct pcm *p) { return (s64)BUF * p->rate / 48000; }
EXP int snd_pcm_get_params(struct pcm *p, u64 *b, u64 *per) { *b = size(p); *per = (u64)PERIOD * p->rate / 48000; return 0; }
EXP s64 snd_pcm_avail_update(struct pcm *p) { s64 a = size(p) - queued(p); return a < 0 ? 0 : a; }
EXP int snd_pcm_delay(struct pcm *p, s64 *d) { *d = queued(p); return 0; }
EXP int snd_pcm_state(struct pcm *p) { return p->run ? 3 : 2; }
EXP int snd_pcm_start(struct pcm *p) { p->run = 1; return 0; }
EXP int snd_pcm_prepare(struct pcm *p) { p->run = 0; return 0; }
EXP int snd_pcm_drop(struct pcm *p) { p->run = 0; return 0; }
EXP int snd_pcm_drain(struct pcm *p) { p->run = 0; return 0; }
EXP int snd_pcm_resume(struct pcm *p) { (void)p; return 0; }
EXP int snd_pcm_recover(struct pcm *p, int e, int s) { (void)p; (void)s; return e == -11 ? e : 0; }
EXP const char *snd_pcm_name(struct pcm *p) { (void)p; return "default"; }
EXP s64 snd_pcm_format_size(int f, u64 n) { int b = bytes(f); return b ? (s64)(b * n) : -22; }
static int one(const void *b, int f, s64 i)
{
    if (f == 2) return ((const short *)b)[i];
    if (f == 10) return ((const int *)b)[i] >> 16;
    float x = ((const float *)b)[i] * 32767.0f; return x > 32767.0f ? 32767 : x < -32768.0f ? -32768 : (int)x;
}
EXP s64 snd_pcm_writei(struct pcm *p, const void *b, u64 n)
{
    s64 a = snd_pcm_avail_update(p); short o[512]; int k = 0;
    if (!a) return -11;
    if ((s64)n > a) n = a;
    for (u64 i = 0; i < n; i++) {
        int l = one(b, p->fmt, i * p->ch), r = p->ch > 1 ? one(b, p->fmt, i * p->ch + 1) : l;
        for (p->frac += 48000; p->frac >= (u32)p->rate; p->frac -= p->rate) { o[k++] = l; o[k++] = r; if (k == 512) { sys(1, p->fd, (s64)o, k * 2); k = 0; } }   /* другая частота — повторить или пропустить кадр */
    }
    if (k) sys(1, p->fd, (s64)o, k * 2);
    p->run = 1; return n;
}
/* остальное (микшер, MIDI, запись) — "такого нет" */
#include "stubs.h"
