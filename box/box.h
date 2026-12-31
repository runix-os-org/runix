/* box.h — «коробка»: разбор чужих файлов (картинки, письма, MP3, FLAC) вне ядра, в кольце 3.
   Общее для ядра (box.c) и начинки коробки (box/main.c). */
#ifndef BOX_H
#define BOX_H
#define BOX_CODE 0x1C01000u                     /* код коробки: внутри модуля, вторая страница (ext.ld), только чтение */
#define BOX_MEM  0x1BC0000u                     /* её переменные и стек: 27.75..28 МБ, перед каждым запуском — нули */
#define BOX_END  0x1C00000u
#define BOX_IN   ((u8 *)0x1BC1000)              /* (4.7) маленькие входные данные (кадр звука): 4 КБ */
#define BOX_PCM  ((short *)0x1BC2000)           /* готовый звук: 1024 пары */
enum { BOX_IMAGE = 1, BOX_GIF, BOX_MP3, BOX_FLAC, BOX_MIME, BOX_CRL, BOX_TEST, BOX_PDF, BOX_INFLATE, BOX_MP4, BOX_H264, BOX_AAC };
enum { V_OPEN, V_MEM, V_NAL, V_OUT, V_FLUSH };         /* BOX_H264: что сделать (arg) */
enum { M_PARSE, M_FRAG, M_MOOF, M_FIND };              /* BOX_MP4 */
enum { BEV_DONE = 1, BEV_FRAME, BEV_PCT, BEV_READ };   /* int 0x80 — единственная связь с ядром */
#include "../mp4.h"
#define MIME_ATT 16
struct mime_res {
    int text_len, natt;
    char from[96], to[96], subject[160], date[48];
    struct { char name[64]; u32 off, len; } att[MIME_ATT];
};
struct pcm_info { int rate, chans, bits; };
struct boxq {
    int op;
    u32 in, n, out, max;
    int arg, ok, w, h, len;
    u32 last;
    struct pcm_info pcm;
    char err[64];
    u32 mem2, mem2n;                /* ещё кусок памяти: таблицы MP4, вторая память H.264 */
    u32 done;                       /* H.264: какие кадры (номера) уже показаны */
    struct { int idx, w, h, st, cx, cy, pw, ph, oom; u32 y, u, v; } vid;
    union { struct mime_res mime; struct mp4 mp4; };
};
#define BQ ((struct boxq *)(unsigned long)BOX_MEM)

/* разборщики: в коробке — настоящие, в ядре — одноимённые обёртки из box.c (на ARM — сразу настоящие) */
int flac_to_pcm(int (*rd)(u32 off, void *buf, int n), u32 size, u8 *out, u32 max, struct pcm_info *pi, void (*progress)(int pct), const char **err);
int mime_parse(char *raw, int n, char *out, int max, struct mime_res *r);
int pdf_text(const u8 *in, int n, char *out, int max, int *parts, const char **err);
int box_inflate(const u8 *in, int n, u8 *out, int max);
int crl_parse(const char *js, int n, u8 *out, int max, u32 *last);
#endif
