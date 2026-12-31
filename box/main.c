/* ============================================================
   box/main.c — начинка «коробки». Работает в кольце 3, у неё нет
   ни файлов, ни сети, ни памяти ядра: только входной файл (читать),
   рабочая память картинок 12..28 МБ и один вызов int 0x80 — "готово",
   "кадр", "проценты", "дай кусок файла". Если вредный файл собьёт
   разборщик с пути, пострадает только коробка.
   ============================================================ */
#include "runix.h"
#include "box/box.h"
#include "h264.h"
#include "aac.h"

const unsigned long __stack_chk_guard = 0x5AFEB0C5u;
static long ev(long n, long a, long b, long c)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
void __stack_chk_fail(void) { for (;;) *(volatile int *)0 = 0; }

void *memcpy(void *d, const void *s, u32 n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(*(unsigned long[]){ n }) : : "memory"); return r; }
void *memset(void *d, int c, u32 n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(*(unsigned long[]){ n }) : "a"(c) : "memory"); return r; }
void *memmove(void *d, const void *s, u32 n)
{
    if ((u8 *)d <= (const u8 *)s || (u8 *)d >= (const u8 *)s + n) return memcpy(d, s, n);
    for (u8 *a = (u8 *)d; n--; ) a[n] = ((const u8 *)s)[n];
    return d;
}
int memcmp(const void *a, const void *b, u32 n) { const u8 *x = a, *y = b; for (; n--; x++, y++) if (*x != *y) return *x - *y; return 0; }
int strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
int isqrt(int n) { int r = 0; for (int b = 1 << 15; b; b >>= 1) if ((long long)(r + b) * (r + b) <= n) r += b; return r; }
int isin(int deg)                               /* sin * 256: ряд Тейлора в целых числах (1/65536) */
{
    deg %= 360; if (deg < 0) deg += 360;
    int sg = 1;
    if (deg >= 180) { deg -= 180; sg = -1; }
    if (deg > 90) deg = 180 - deg;
    int x = deg * 205887 / 180, x2 = (int)((long long)x * x >> 16), t = x, s = x;
    for (int k = 2; k < 9; k += 2) { t = -(int)((long long)t * x2 >> 16) / (k * (k + 1)); s += t; }
    return sg * ((s + 128) >> 8);
}
int icos(int deg) { return isin(deg + 90); }

int mp3_to_pcm8(const u8 *in, int n, u8 *out, int max, int *rate, void (*progress)(int pct));
static int on_frame(const u8 *rgb, int w, int h, int delay) { (void)rgb; return (int)ev(BEV_FRAME, w, h, delay); }
static void on_pct(int p) { ev(BEV_PCT, p, 0, 0); }
static int on_read(u32 off, void *buf, int n) { return (int)ev(BEV_READ, off, (long)buf, n); }

static void test(int k)                         /* проверка самой коробки: каждая попытка должна её остановить */
{
    volatile u32 *p = 0;
    if (k == 0) p = (u32 *)0x100000;            /* память ядра */
    if (k == 1) p = (u32 *)0x3400000;           /* буферы ядра */
    if (k == 2) p = (u32 *)BOX_CODE;            /* свой же код */
    if (k == 3) for (;;) ;                      /* зависнуть */
    if (k == 4) __asm__ volatile("cli");        /* команда только для ядра */
    if (k == 5) __asm__ volatile("inb $0x64, %%al" : : : "eax");   /* устройства */
    if (p) *p = 0x90909090;
}

/* (4.7) видео: состояние декодера живёт между вызовами (своё отделение коробки, см. box.c) */
static struct h264_frame *held[8];
static const char *video(struct boxq *q)
{
    struct h264 *d = (struct h264 *)(unsigned long)q->out;
    for (int i = 0; i < 8; i++) if (q->done >> i & 1 && held[i]) { h264_done(d, held[i]); held[i] = 0; }
    q->ok = 1; q->vid.idx = -1;
    if (q->arg == V_OPEN) { if (!h264_open(d, q->max)) { q->ok = -1; return "out of memory"; } }
    if (q->arg == V_MEM) h264_add_mem(d, (void *)(unsigned long)q->mem2, q->mem2n);
    if (q->arg == V_NAL) q->ok = h264_nal(d, (const u8 *)(unsigned long)q->in, q->n);
    if (q->arg == V_FLUSH) h264_flush(d);
    if (q->arg == V_OUT) for (int i = 0; i < 8; i++) if (!held[i]) {
        struct h264_frame *f = held[i] = h264_out(d);
        if (f) { q->vid.idx = i; q->vid.y = (u32)(unsigned long)f->y; q->vid.u = (u32)(unsigned long)f->u; q->vid.v = (u32)(unsigned long)f->v; }
        break;
    }
    h264_size(d, &q->vid.w, &q->vid.h, &q->vid.st, &q->vid.cx, &q->vid.cy);
    q->vid.pw = q->vid.ph = 0;
    h264_peek_size(d, &q->vid.pw, &q->vid.ph);
    q->vid.oom = h264_oom(d);
    return h264_error(d);
}
static struct aac snd;
static const char *sound(struct boxq *q)
{
    const u8 *in = (const u8 *)(unsigned long)q->in;
    if (!q->arg) { q->ok = aac_init(&snd, in, q->n); q->pcm.rate = snd.rate; q->pcm.chans = snd.chans; }
    else q->ok = aac_decode(&snd, in, q->n, BOX_PCM);
    return snd.err;
}
static const char *movie(struct boxq *q)
{
    const u8 *in = (const u8 *)(unsigned long)q->in;
    void *mem = (void *)(unsigned long)q->mem2;
    if (q->arg == M_PARSE) q->ok = mp4_parse(&q->mp4, in, q->n, mem, q->mem2n);
    if (q->arg == M_FRAG) q->ok = mp4_frag_tables(&q->mp4, q->w, q->h, mem, q->mem2n);
    if (q->arg == M_MOOF) q->ok = mp4_parse_moof(&q->mp4, in, q->n, q->last);
    if (q->arg == M_FIND) { unsigned o = 0, s = 0; q->ok = mp4_find_moov(in, q->n, &o, &s); q->w = (int)o; q->h = (int)s; }
    return q->mp4.err;
}

__attribute__((section(".entry"))) void box_start(void)
{
    struct boxq *q = BQ;
    const char *e = 0;
    u8 *rgb = 0;
    const u8 *in = (const u8 *)(unsigned long)q->in;
    u8 *out = (u8 *)(unsigned long)q->out;
    switch (q->op) {
    case BOX_IMAGE: q->ok = image_decode(in, q->n, &rgb, &q->w, &q->h, &e); break;
    case BOX_GIF:   q->ok = image_gif_frames(in, q->n, on_frame, &e); break;
    case BOX_MP3:   q->ok = mp3_to_pcm8(in, q->n, out, q->max, &q->pcm.rate, q->arg ? on_pct : 0); break;
    case BOX_FLAC:  q->ok = flac_to_pcm(on_read, q->n, out, q->max, &q->pcm, on_pct, &e); break;
    case BOX_MIME:  q->ok = mime_parse((char *)(unsigned long)q->in, q->n, (char *)out, q->max, &q->mime); break;
    case BOX_CRL:   q->ok = crl_parse((const char *)in, q->n, out, q->max, &q->last); break;
    case BOX_PDF:   q->ok = pdf_text(in, q->n, (char *)out, q->max, &q->w, &e); break;
    case BOX_INFLATE: q->ok = inflate(in, q->n, out, q->max); break;
    case BOX_H264:  e = video(q); break;
    case BOX_AAC:   e = sound(q); break;
    case BOX_MP4:   e = movie(q); break;
    case BOX_TEST:  test(q->arg); q->ok = 1; break;
    }
    if (e) { int i = 0; for (; e[i] && i < 63; i++) q->err[i] = e[i]; q->err[i] = 0; }
    for (;;) ev(BEV_DONE, 0, 0, 0);
}
